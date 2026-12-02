#include "audio.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "equalizer.h"

typedef enum
{
    FADE_IN = 1,
    FADE_OUT = 2
} FadeType;

static pthread_mutex_t seek_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t control_mutex = PTHREAD_MUTEX_INITIALIZER;

static int pending_seek = -1;
static int playback_start_seconds = 0;
static float volume_smooth = 1.0f;

static int set_pcm_params(unsigned int rate, unsigned int channels) {
    if (pcm_handle == NULL) {
        return -1;
    }

    snd_pcm_drop(pcm_handle);

    snd_pcm_hw_params_t* hw_params;
    snd_pcm_hw_params_alloca(&hw_params);

    if (snd_pcm_hw_params_any(pcm_handle, hw_params) < 0) {
        return -1;
    }
    if (snd_pcm_hw_params_set_access(pcm_handle, hw_params, SND_PCM_ACCESS_RW_INTERLEAVED) < 0) {
        return -1;
    }
    if (snd_pcm_hw_params_set_format(pcm_handle, hw_params, FORMAT) < 0) {
        return -1;
    }

    unsigned int actual_rate = rate;
    if (snd_pcm_hw_params_set_rate_near(pcm_handle, hw_params, &actual_rate, 0) < 0) {
        return -1;
    }

    if (channels < 1) {
        channels = 1;
    }
    if (snd_pcm_hw_params_set_channels(pcm_handle, hw_params, channels) < 0) {
        channels = (channels == 1) ? 2 : 1;
        if (snd_pcm_hw_params_set_channels(pcm_handle, hw_params, channels) < 0) {
            return -1;
        }
    }

    snd_pcm_uframes_t buffer_size = ALSA_BUFFER_SIZE;
    snd_pcm_uframes_t period_size = ALSA_PERIOD_SIZE;

    snd_pcm_hw_params_set_buffer_size_near(pcm_handle, hw_params, &buffer_size);
    snd_pcm_hw_params_set_period_size_near(pcm_handle, hw_params, &period_size, 0);

    if (snd_pcm_hw_params(pcm_handle, hw_params) < 0) {
        return -1;
    }

    return snd_pcm_prepare(pcm_handle) < 0 ? -1 : 0;
}

static int pcm_write_all(const short* data, snd_pcm_uframes_t frames, int channels) {
    const short* cursor = data;
    snd_pcm_uframes_t remaining = frames;

    while (remaining > 0 && playback_thread_running) {
        snd_pcm_sframes_t written = snd_pcm_writei(pcm_handle, cursor, remaining);

        if (written == -EPIPE) {
            snd_pcm_prepare(pcm_handle);
            continue;
        }
        if (written == -ESTRPIPE) {
            while (snd_pcm_resume(pcm_handle) == -EAGAIN && playback_thread_running) {
                msleep(10);
            }
            snd_pcm_prepare(pcm_handle);
            continue;
        }
        if (written == -EAGAIN) {
            snd_pcm_wait(pcm_handle, 100);
            continue;
        }
        if (written < 0) {
            return -1;
        }
        if (written == 0) {
            continue;
        }

        cursor += (size_t)written * (size_t)channels;
        remaining -= (snd_pcm_uframes_t)written;
    }

    return 0;
}

static void publish_position(long long position, long long total, int duration) {
    if (duration <= 0) {
        return;
    }

    int seconds = 0;
    if (total > 0) {
        double ratio = (double)position / (double)total;
        if (ratio < 0.0) {
            ratio = 0.0;
        }
        if (ratio > 1.0) {
            ratio = 1.0;
        }
        seconds = (int)(ratio * (double)duration + 0.5);
    }

    if (seconds < 0) {
        seconds = 0;
    }
    if (seconds > duration) {
        seconds = duration;
    }

    pthread_mutex_lock(&audio_mutex);
    if (playlist.current >= 0 && playlist.current < playlist.count) {
        Track* track = &playlist.tracks[playlist.current];
        playlist.position = seconds;
        track->time_remaining = duration - seconds;
        if (track->time_remaining < 0) {
            track->time_remaining = 0;
        }
    }
    pthread_mutex_unlock(&audio_mutex);
}

static int take_seek_request(void) {
    int value;
    pthread_mutex_lock(&seek_mutex);
    value = pending_seek;
    pending_seek = -1;
    pthread_mutex_unlock(&seek_mutex);
    return value;
}

void seek_to_position(int seconds) {
    if (seconds < 0) {
        seconds = 0;
    }

    pthread_mutex_lock(&seek_mutex);
    pending_seek = seconds;
    pthread_mutex_unlock(&seek_mutex);
}

void audio_set_start_position(int seconds) {
    if (seconds < 0) {
        seconds = 0;
    }
    playback_start_seconds = seconds;
}

static void apply_gain(short* buffer,
                       long frames,
                       int channels,
                       long long position,
                       long long total,
                       long long fade_in_frames,
                       long long fade_out_frames) {
    float target = is_muted ? 0.0f : (float)current_volume / (float)MAX_VOLUME;

    volume_smooth += (target - volume_smooth) * 0.35f;
    if (fabsf(target - volume_smooth) < 0.002f) {
        volume_smooth = target;
    }

    float base_gain = volume_smooth;

    for (long i = 0; i < frames; i++) {
        float gain = base_gain;
        long long pos = position + i;

        if (fade_in_frames > 0 && pos < fade_in_frames) {
            gain *= (float)pos / (float)fade_in_frames;
        }
        if (fade_out_frames > 0 && total > 0) {
            long long remaining = total - pos;
            if (remaining < fade_out_frames && remaining > 0) {
                gain *= (float)remaining / (float)fade_out_frames;
            }
        }

        if (gain >= 0.999f) {
            continue;
        }

        for (int ch = 0; ch < channels; ch++) {
            long index = i * channels + ch;
            float sample = (float)buffer[index] * gain;

            if (sample > 32767.0f) {
                sample = 32767.0f;
            }
            if (sample < -32768.0f) {
                sample = -32768.0f;
            }

            buffer[index] = (short)sample;
        }
    }
}

static void convert_channels(
    const short* input, short* output, long frames, int src_channels, int dst_channels) {
    if (src_channels == dst_channels) {
        memcpy(output, input, (size_t)frames * (size_t)dst_channels * sizeof(short));
        return;
    }

    for (long i = 0; i < frames; i++) {
        const short* frame = input + i * src_channels;

        if (dst_channels == 1) {
            int sum = 0;
            for (int ch = 0; ch < src_channels; ch++) {
                sum += frame[ch];
            }
            output[i] = (short)(sum / src_channels);
            continue;
        }

        if (dst_channels == 2) {
            if (src_channels == 1) {
                output[i * 2] = frame[0];
                output[i * 2 + 1] = frame[0];
            } else {
                int left = 0;
                int right = 0;
                int left_count = 0;
                int right_count = 0;

                for (int ch = 0; ch < src_channels; ch++) {
                    if ((ch % 2) == 0) {
                        left += frame[ch];
                        left_count++;
                    } else {
                        right += frame[ch];
                        right_count++;
                    }
                }

                output[i * 2] = (short)(left_count > 0 ? left / left_count : 0);
                output[i * 2 + 1] = (short)(right_count > 0 ? right / right_count : 0);
            }
        }
    }
}

float calculate_fade_factor(int elapsed, int duration, int fade_type) {
    if (duration <= 0) {
        return 1.0f;
    }

    float progress = (float)elapsed / (float)duration;
    if (progress < 0.0f) {
        progress = 0.0f;
    }
    if (progress > 1.0f) {
        progress = 1.0f;
    }

    switch (fade_type) {
        case FADE_IN:
            return progress;
        case FADE_OUT:
            return 1.0f - progress;
        default:
            return 1.0f;
    }
}

int init_audio_system() {
    int err;
    mpg123_init();

    const char* devices[] = {"default", "pipewire", "pulse", "plughw:0,0", "hw:0,0", NULL};

    for (int i = 0; devices[i] != NULL; i++) {
        err = snd_pcm_open(&pcm_handle, devices[i], SND_PCM_STREAM_PLAYBACK, 0);
        if (err == 0) {
            break;
        }
    }

    if (pcm_handle == NULL) {
        list_audio_devices();
        return -1;
    }

    if (set_pcm_params(SAMPLE_RATE, CHANNELS) != 0) {
        snd_pcm_close(pcm_handle);
        pcm_handle = NULL;
        return -1;
    }

    volume_smooth = (float)current_volume / (float)MAX_VOLUME;
    return 0;
}

void cleanup_audio_system() {
    if (pcm_handle) {
        snd_pcm_drop(pcm_handle);
        snd_pcm_close(pcm_handle);
        pcm_handle = NULL;
    }

    if (mp3_handle) {
        mpg123_close(mp3_handle);
        mpg123_delete(mp3_handle);
        mp3_handle = NULL;
    }

    mpg123_exit();
}

void list_audio_devices() {
    printf("Available audio devices:\n");
    const char* devices[] = {"default", "pipewire", "pulse", "plughw:0,0", "hw:0,0", NULL};

    for (int i = 0; devices[i] != NULL; i++) {
        snd_pcm_t* test_handle;
        int err = snd_pcm_open(&test_handle, devices[i], SND_PCM_STREAM_PLAYBACK, 0);
        if (err == 0) {
            printf("  ✓ %s\n", devices[i]);
            snd_pcm_close(test_handle);
        } else {
            printf("  ✗ %s (%s)\n", devices[i], snd_strerror(err));
        }
    }
}

int play_wav_file(const char* filename) {
    SF_INFO info;
    memset(&info, 0, sizeof(info));

    SNDFILE* file = sf_open(filename, SFM_READ, &info);
    if (file == NULL) {
        return -1;
    }

    unsigned int rate = info.samplerate > 0 ? (unsigned int)info.samplerate : SAMPLE_RATE;
    int src_channels = info.channels > 0 ? info.channels : 1;
    int dst_channels = 2;

    if (set_pcm_params(rate, (unsigned int)dst_channels) != 0) {
        sf_close(file);
        return -1;
    }

    eq_set_sample_rate((int)rate, dst_channels);

    int duration = 0;
    pthread_mutex_lock(&audio_mutex);
    if (playlist.current >= 0 && playlist.current < playlist.count) {
        duration = playlist.tracks[playlist.current].duration;
    }
    pthread_mutex_unlock(&audio_mutex);

    long long total_frames = (long long)info.frames;
    long long position = (long long)playback_start_seconds * (long long)rate;

    if (position > total_frames) {
        position = total_frames;
    }
    if (position > 0 && sf_seek(file, (sf_count_t)position, SEEK_SET) < 0) {
        position = 0;
    }

    const int chunk_frames = ALSA_PERIOD_SIZE;
    short* raw = malloc((size_t)chunk_frames * (size_t)src_channels * sizeof(short));
    short* output = (src_channels != dst_channels)
        ? malloc((size_t)chunk_frames * (size_t)dst_channels * sizeof(short))
        : raw;

    if (raw == NULL || output == NULL) {
        free(raw);
        if (output != raw) {
            free(output);
        }
        sf_close(file);
        return -1;
    }

    long long fade_in_frames = (long long)rate * FADE_IN_DURATION / 1000;
    long long fade_out_frames = (long long)rate * FADE_OUT_DURATION / 1000;

    publish_position(position, total_frames, duration);

    while (playback_thread_running) {
        if (!playlist.playing) {
            msleep(20);
            continue;
        }

        int seek_target = take_seek_request();
        if (seek_target >= 0) {
            long long target = (long long)seek_target * (long long)rate;
            if (target >= total_frames && total_frames > 0) {
                target = total_frames - 1;
            }
            if (sf_seek(file, (sf_count_t)target, SEEK_SET) >= 0) {
                position = target;
            }
            snd_pcm_drop(pcm_handle);
            snd_pcm_prepare(pcm_handle);
            eq_reset();
            publish_position(position, total_frames, duration);
            continue;
        }

        sf_count_t read_frames = sf_readf_short(file, raw, chunk_frames);
        if (read_frames <= 0) {
            break;
        }

        convert_channels(raw, output, (long)read_frames, src_channels, dst_channels);
        eq_apply(output, (long)read_frames, dst_channels);
        apply_gain(
            output, (long)read_frames, dst_channels, position, total_frames, fade_in_frames, fade_out_frames);

        if (pcm_write_all(output, (snd_pcm_uframes_t)read_frames, dst_channels) != 0) {
            break;
        }

        position += read_frames;
        publish_position(position, total_frames, duration);
    }

    if (output != raw) {
        free(output);
    }
    free(raw);
    sf_close(file);
    return 0;
}

int play_mp3_file(const char* filename) {
    mpg123_handle* mh = mpg123_new(NULL, NULL);
    if (mh == NULL) {
        return -1;
    }

    if (mpg123_open(mh, filename) != MPG123_OK) {
        mpg123_delete(mh);
        return -1;
    }

    long rate = 0;
    int channels = 0;
    int encoding = 0;

    if (mpg123_getformat(mh, &rate, &channels, &encoding) != MPG123_OK) {
        mpg123_close(mh);
        mpg123_delete(mh);
        return -1;
    }

    mpg123_format_none(mh);
    if (mpg123_format(mh, rate, 2, MPG123_ENC_SIGNED_16) != MPG123_OK) {
        mpg123_format(mh, rate, channels, MPG123_ENC_SIGNED_16);
    }

    if (mpg123_getformat(mh, &rate, &channels, &encoding) != MPG123_OK) {
        mpg123_close(mh);
        mpg123_delete(mh);
        return -1;
    }

    if (rate <= 0) {
        rate = SAMPLE_RATE;
    }
    if (channels < 1) {
        channels = 2;
    }

    if (set_pcm_params((unsigned int)rate, (unsigned int)CHANNELS) != 0) {
        mpg123_close(mh);
        mpg123_delete(mh);
        return -1;
    }

    eq_set_sample_rate((int)rate, CHANNELS);

    int duration = 0;
    pthread_mutex_lock(&audio_mutex);
    if (playlist.current >= 0 && playlist.current < playlist.count) {
        duration = playlist.tracks[playlist.current].duration;
    }
    pthread_mutex_unlock(&audio_mutex);

    long long total_frames = mpg123_length(mh);
    long long position = (long long)playback_start_seconds * (long long)rate;

    if (total_frames > 0 && position > total_frames) {
        position = total_frames;
    }
    if (position > 0) {
        off_t result = mpg123_seek(mh, (off_t)position, SEEK_SET);
        if (result < 0) {
            position = 0;
        } else {
            position = (long long)result;
        }
    }

    size_t buffer_size = mpg123_outblock(mh);
    if (buffer_size < 4096) {
        buffer_size = 4096;
    }

    unsigned char* buffer = malloc(buffer_size);
    short* converted = malloc(buffer_size * 2 + 64);

    if (buffer == NULL || converted == NULL) {
        free(buffer);
        free(converted);
        mpg123_close(mh);
        mpg123_delete(mh);
        return -1;
    }

    long long fade_in_frames = (long long)rate * FADE_IN_DURATION / 1000;
    long long fade_out_frames = (long long)rate * FADE_OUT_DURATION / 1000;

    publish_position(position, total_frames, duration);

    while (playback_thread_running) {
        if (!playlist.playing) {
            msleep(20);
            continue;
        }

        int seek_target = take_seek_request();
        if (seek_target >= 0) {
            long long target = (long long)seek_target * (long long)rate;
            if (total_frames > 0 && target >= total_frames) {
                target = total_frames - 1;
            }
            if (target < 0) {
                target = 0;
            }
            off_t result = mpg123_seek(mh, (off_t)target, SEEK_SET);
            if (result >= 0) {
                position = (long long)result;
            }
            snd_pcm_drop(pcm_handle);
            snd_pcm_prepare(pcm_handle);
            eq_reset();
            publish_position(position, total_frames, duration);
            continue;
        }

        size_t done = 0;
        int read_result = mpg123_read(mh, buffer, buffer_size, &done);

        if (read_result == MPG123_DONE) {
            break;
        }
        if (read_result == MPG123_NEW_FORMAT) {
            mpg123_getformat(mh, &rate, &channels, &encoding);
            continue;
        }
        if (read_result != MPG123_OK && read_result != MPG123_NEED_MORE) {
            break;
        }
        if (done == 0) {
            if (read_result == MPG123_NEED_MORE) {
                msleep(5);
            }
            continue;
        }

        long frames = (long)(done / ((size_t)channels * sizeof(short)));
        if (frames <= 0) {
            continue;
        }

        short* samples = (short*)buffer;
        if (channels != 2) {
            convert_channels((short*)buffer, converted, frames, channels, 2);
            samples = converted;
        }

        eq_apply(samples, frames, 2);
        apply_gain(samples, frames, 2, position, total_frames, fade_in_frames, fade_out_frames);

        if (pcm_write_all(samples, (snd_pcm_uframes_t)frames, 2) != 0) {
            break;
        }

        position += frames;
        publish_position(position, total_frames, duration);
    }

    free(buffer);
    free(converted);
    mpg123_close(mh);
    mpg123_delete(mh);
    return 0;
}

int start_playback_thread(void) {
    pthread_mutex_lock(&control_mutex);

    playback_thread_running = 1;

    if (pthread_create(&playback_thread, NULL, playback_thread_function, NULL) != 0) {
        playback_thread_running = 0;
        playback_thread_active = 0;
        pthread_mutex_unlock(&control_mutex);
        return -1;
    }

    playback_thread_active = 1;
    pthread_mutex_unlock(&control_mutex);
    return 0;
}

void stop_playback(void) {
    pthread_mutex_lock(&control_mutex);

    playback_thread_running = 0;
    playlist.playing = 0;

    if (pcm_handle) {
        snd_pcm_drop(pcm_handle);
    }

    if (playback_thread_active) {
        pthread_join(playback_thread, NULL);
        playback_thread_active = 0;
    }

    pthread_mutex_unlock(&control_mutex);
}

void* playback_thread_function(void* arg) {
    (void)arg;

    if (playlist.count == 0 || playlist.current < 0 || playlist.current >= playlist.count) {
        playback_thread_running = 0;
        return NULL;
    }

    Track* track = &playlist.tracks[playlist.current];
    int duration = track->duration;

    volume_smooth = is_muted ? 0.0f : (float)current_volume / (float)MAX_VOLUME;

    if (track->file_type == 1) {
        play_mp3_file(track->filename);
    } else {
        play_wav_file(track->filename);
    }

    int finished_naturally = playback_thread_running;

    if (finished_naturally && duration > 0) {
        publish_position(duration, duration, duration);
    }

    playback_thread_running = 0;
    mp3_handle = NULL;
    return NULL;
}
