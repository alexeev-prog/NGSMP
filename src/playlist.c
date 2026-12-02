#define _GNU_SOURCE
#include "playlist.h"

#include <ctype.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <taglib/tag_c.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "file_utils.h"
#include "ui.h"

static int nav_resume_playing = 0;

static void format_file_size(long size, char* buffer, size_t buf_size) {
    if (size < 0) {
        size = 0;
    }

    if (size < 1024) {
        snprintf(buffer, buf_size, "%ld B", size);
    } else if (size < 1024 * 1024) {
        snprintf(buffer, buf_size, "%.1f KB", size / 1024.0);
    } else if (size < 1024L * 1024L * 1024L) {
        snprintf(buffer, buf_size, "%.1f MB", size / (1024.0 * 1024.0));
    } else {
        snprintf(buffer, buf_size, "%.1f GB", size / (1024.0 * 1024.0 * 1024.0));
    }
}

static void format_date(time_t mtime, char* buffer, size_t buf_size) {
    struct tm* tm_info = localtime(&mtime);
    if (tm_info == NULL) {
        snprintf(buffer, buf_size, "Unknown");
        return;
    }
    strftime(buffer, buf_size, "%Y-%m-%d %H:%M", tm_info);
}

static void set_basename_title(const char* filename, Track* track) {
    const char* basename = strrchr(filename, '/');
    basename = basename ? basename + 1 : filename;

    snprintf(track->title, sizeof(track->title), "%.*s", (int)sizeof(track->title) - 1, basename);
    char* dot = strrchr(track->title, '.');
    if (dot != NULL && dot != track->title) {
        *dot = '\0';
    }
}

int extract_embedded_cover(const char* filename, char* cover_path) {
    if (filename == NULL || cover_path == NULL) {
        return 0;
    }

    const char* ext = strrchr(filename, '.');
    if (ext == NULL || strcasecmp(ext, ".mp3") != 0) {
        return 0;
    }

    const char* temp_dir = getenv("TMPDIR");
    if (temp_dir == NULL || temp_dir[0] == '\0') {
        temp_dir = "/tmp";
    }

    static int counter = 0;
    char temp_path[512];
    int written = snprintf(
        temp_path, sizeof(temp_path), "%s/ngsmp_cover_%d_%d.jpg", temp_dir, (int)getpid(), counter++);
    if (written <= 0 || (size_t)written >= sizeof(temp_path)) {
        return 0;
    }

    pid_t child = fork();
    if (child == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            if (devnull != STDERR_FILENO) {
                close(devnull);
            }
        }

        execlp("ffmpeg",
               "ffmpeg",
               "-loglevel",
               "quiet",
               "-y",
               "-i",
               filename,
               "-an",
               "-c:v",
               "mjpeg",
               "-q:v",
               "3",
               "-frames:v",
               "1",
               temp_path,
               (char*)NULL);
        _exit(127);
    }

    if (child < 0) {
        return 0;
    }

    int status = 0;
    if (waitpid(child, &status, 0) < 0) {
        return 0;
    }

    struct stat st;
    if (stat(temp_path, &st) == 0 && st.st_size > 0 && is_supported_image_file(temp_path)) {
        strncpy(cover_path, temp_path, TRACK_COVER_MAX - 1);
        cover_path[TRACK_COVER_MAX - 1] = '\0';
        return 1;
    }

    if (access(temp_path, F_OK) == 0) {
        remove(temp_path);
    }
    return 0;
}

static void fill_basic_info(const char* filename, Track* track) {
    track->genre[0] = '\0';
    track->year = 0;
    track->track_number = 0;

    struct stat file_stat;
    if (stat(filename, &file_stat) == 0) {
        track->file_size = file_stat.st_size;
        format_file_size(track->file_size, track->file_size_str, sizeof(track->file_size_str));
        format_date(file_stat.st_mtime, track->modified_date, sizeof(track->modified_date));
    } else {
        track->file_size = 0;
        snprintf(track->file_size_str, sizeof(track->file_size_str), "Unknown");
        snprintf(track->modified_date, sizeof(track->modified_date), "Unknown");
    }

    const char* ext = strrchr(filename, '.');
    if (ext != NULL && strcasecmp(ext, ".mp3") == 0) {
        track->file_type = 1;
        snprintf(track->codec_info, sizeof(track->codec_info), "MP3");
    } else {
        track->file_type = 0;
        snprintf(track->codec_info, sizeof(track->codec_info), "WAV");
    }

    set_basename_title(filename, track);

    if (track->author[0] == '\0') {
        snprintf(track->author, sizeof(track->author), "Unknown");
    }
    if (track->album[0] == '\0') {
        snprintf(track->album, sizeof(track->album), "Unknown");
    }
}

static void fill_full_metadata(const char* filename, Track* track) {
    track->genre[0] = '\0';
    track->year = 0;
    track->track_number = 0;

    const char* ext = strrchr(filename, '.');

    if (ext != NULL && strcasecmp(ext, ".mp3") == 0) {
        TagLib_File* file = taglib_file_new(filename);
        if (file != NULL) {
            const TagLib_Tag* tag = taglib_file_tag(file);
            if (tag != NULL) {
                const char* title = taglib_tag_title(tag);
                const char* artist = taglib_tag_artist(tag);
                const char* album = taglib_tag_album(tag);

                if (title != NULL && title[0] != '\0') {
                    snprintf(track->title, sizeof(track->title), "%s", title);
                }
                if (artist != NULL && artist[0] != '\0') {
                    snprintf(track->author, sizeof(track->author), "%s", artist);
                }
                if (album != NULL && album[0] != '\0') {
                    snprintf(track->album, sizeof(track->album), "%s", album);
                }

                const char* genre = taglib_tag_genre(tag);
                if (genre != NULL && genre[0] != '\0') {
                    snprintf(track->genre, sizeof(track->genre), "%s", genre);
                }
                track->year = (int)taglib_tag_year(tag);
                track->track_number = (int)taglib_tag_track(tag);

                taglib_tag_free_strings();
            }

            const TagLib_AudioProperties* properties = taglib_file_audioproperties(file);
            if (properties != NULL) {
                track->duration = taglib_audioproperties_length(properties);
                int bitrate = taglib_audioproperties_bitrate(properties);
                if (bitrate > 0) {
                    snprintf(track->codec_info, sizeof(track->codec_info), "MP3 %dkbps", bitrate);
                }
            }

            taglib_file_free(file);
        }
    } else if (ext != NULL && strcasecmp(ext, ".wav") == 0) {
        TagLib_File* tag_file = taglib_file_new(filename);
        if (tag_file != NULL) {
            const TagLib_Tag* tag = taglib_file_tag(tag_file);
            if (tag != NULL) {
                const char* title = taglib_tag_title(tag);
                const char* artist = taglib_tag_artist(tag);
                const char* album = taglib_tag_album(tag);
                const char* genre = taglib_tag_genre(tag);

                if (title != NULL && title[0] != '\0') {
                    snprintf(track->title, sizeof(track->title), "%s", title);
                }
                if (artist != NULL && artist[0] != '\0') {
                    snprintf(track->author, sizeof(track->author), "%s", artist);
                }
                if (album != NULL && album[0] != '\0') {
                    snprintf(track->album, sizeof(track->album), "%s", album);
                }
                if (genre != NULL && genre[0] != '\0') {
                    snprintf(track->genre, sizeof(track->genre), "%s", genre);
                }
                track->year = (int)taglib_tag_year(tag);
                track->track_number = (int)taglib_tag_track(tag);

                taglib_tag_free_strings();
            }
            taglib_file_free(tag_file);
        }

        SF_INFO sfinfo;
        memset(&sfinfo, 0, sizeof(sfinfo));
        SNDFILE* sndfile = sf_open(filename, SFM_READ, &sfinfo);

        if (sndfile != NULL) {
            switch (sfinfo.format & SF_FORMAT_SUBMASK) {
                case SF_FORMAT_FLOAT:
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV Float");
                    break;
                case SF_FORMAT_PCM_16:
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV 16-bit");
                    break;
                case SF_FORMAT_PCM_24:
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV 24-bit");
                    break;
                case SF_FORMAT_PCM_32:
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV 32-bit");
                    break;
                default:
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV");
                    break;
            }

            if (sfinfo.samplerate > 0) {
                double duration = (double)sfinfo.frames / sfinfo.samplerate;
                track->duration = (int)(duration + 0.5);
            }

            sf_close(sndfile);
        }
    }

    if (track->duration <= 0) {
        track->duration = get_audio_duration(filename);
    }

    track->time_remaining = track->duration;
    track->metadata_loaded = 1;
}

static void load_track_metadata(const char* filename, Track* track) {
    fill_basic_info(filename, track);

    if (fast_mode) {
        track->duration = 0;
        track->time_remaining = 0;
        track->metadata_loaded = 0;
    } else {
        fill_full_metadata(filename, track);
    }

    track->has_embedded_cover = 0;
    track->cover_extracted = 0;
    track->cover_path[0] = '\0';
}

void ensure_track_metadata(int index) {
    if (index < 0 || index >= playlist.count) {
        return;
    }

    Track* track = &playlist.tracks[index];
    if (track->metadata_loaded) {
        return;
    }

    fill_full_metadata(track->filename, track);
}

static int natural_compare(const char* a, const char* b) {
    while (*a != '\0' && *b != '\0') {
        if (isdigit((unsigned char)*a) && isdigit((unsigned char)*b)) {
            char* end_a = NULL;
            char* end_b = NULL;
            long value_a = strtol(a, &end_a, 10);
            long value_b = strtol(b, &end_b, 10);

            if (value_a != value_b) {
                return value_a < value_b ? -1 : 1;
            }

            a = end_a;
            b = end_b;
            continue;
        }

        int char_a = tolower((unsigned char)*a);
        int char_b = tolower((unsigned char)*b);

        if (char_a != char_b) {
            return char_a < char_b ? -1 : 1;
        }

        a++;
        b++;
    }

    if (*a != '\0') {
        return 1;
    }
    if (*b != '\0') {
        return -1;
    }
    return 0;
}

static int compare_tracks(const void* a, const void* b) {
    const Track* track_a = (const Track*)a;
    const Track* track_b = (const Track*)b;
    return natural_compare(track_a->filename, track_b->filename);
}

void load_playlist(const char* directory, int fast_load_flag) {
    (void)fast_load_flag;

    DIR* dir = opendir(directory);
    if (dir == NULL) {
        return;
    }

    int track_count = 0;
    struct dirent* entry;

    while ((entry = readdir(dir)) != NULL) {
        const char* ext = strrchr(entry->d_name, '.');
        if (ext != NULL && (strcasecmp(ext, ".mp3") == 0 || strcasecmp(ext, ".wav") == 0)) {
            track_count++;
        }
    }
    closedir(dir);

    if (track_count == 0) {
        printf("No audio files found\n");
        return;
    }

    playlist.tracks = calloc((size_t)track_count, sizeof(Track));
    if (playlist.tracks == NULL) {
        return;
    }
    playlist.count = 0;

    dir = opendir(directory);
    if (dir == NULL) {
        free(playlist.tracks);
        playlist.tracks = NULL;
        return;
    }

    while ((entry = readdir(dir)) != NULL && playlist.count < track_count) {
        const char* ext = strrchr(entry->d_name, '.');
        if (ext == NULL || (strcasecmp(ext, ".mp3") != 0 && strcasecmp(ext, ".wav") != 0)) {
            continue;
        }

        char fullpath[TRACK_PATH_MAX];
        int written = snprintf(fullpath, sizeof(fullpath), "%s/%s", directory, entry->d_name);
        if (written <= 0 || (size_t)written >= sizeof(fullpath)) {
            continue;
        }

        Track* track = &playlist.tracks[playlist.count];
        snprintf(track->filename, sizeof(track->filename), "%s", fullpath);

        load_track_metadata(fullpath, track);
        playlist.count++;

        if (playlist.count % 20 == 0) {
            printf("Loaded %d tracks...\n", playlist.count);
        }
    }
    closedir(dir);

    qsort(playlist.tracks, (size_t)playlist.count, sizeof(Track), compare_tracks);

    playlist.current = 0;
    playlist.playing = 0;
    playlist.position = 0;
    playlist.last_drawn_track = -1;
}

int save_track_metadata(
    int index, const char* title, const char* artist, const char* album, const char* genre, int year) {
    if (index < 0 || index >= playlist.count) {
        return -1;
    }

    Track* track = &playlist.tracks[index];
    TagLib_File* file = taglib_file_new(track->filename);
    if (file == NULL) {
        return -1;
    }

    TagLib_Tag* tag = taglib_file_tag(file);
    if (tag == NULL) {
        taglib_file_free(file);
        return -2;
    }

    taglib_tag_set_title(tag, title != NULL ? title : "");
    taglib_tag_set_artist(tag, artist != NULL ? artist : "");
    taglib_tag_set_album(tag, album != NULL ? album : "");
    taglib_tag_set_genre(tag, genre != NULL ? genre : "");
    taglib_tag_set_year(tag, year > 0 ? (unsigned int)year : 0);

    BOOL saved = taglib_file_save(file);
    taglib_file_free(file);

    if (!saved) {
        return -3;
    }

    track->metadata_loaded = 0;
    fill_full_metadata(track->filename, track);
    return 0;
}

void get_audio_info(const char* filename, Track* track, int extract_now) {
    if (!track->cover_extracted && !only_cover && extract_now) {
        track->has_embedded_cover = extract_embedded_cover(filename, track->cover_path);
        track->cover_extracted = 1;
    }

    fill_full_metadata(filename, track);
}

int get_audio_duration(const char* filename) {
    TagLib_File* file = taglib_file_new(filename);
    if (file != NULL) {
        const TagLib_AudioProperties* properties = taglib_file_audioproperties(file);
        int duration = 0;

        if (properties != NULL) {
            duration = taglib_audioproperties_length(properties);
        }

        taglib_file_free(file);

        if (duration > 0) {
            return duration;
        }
    }

    SF_INFO sfinfo;
    memset(&sfinfo, 0, sizeof(sfinfo));
    SNDFILE* sndfile = sf_open(filename, SFM_READ, &sfinfo);
    if (sndfile != NULL) {
        double duration = sfinfo.samplerate > 0 ? (double)sfinfo.frames / sfinfo.samplerate : 0.0;
        sf_close(sndfile);
        if (duration > 0.0) {
            return (int)(duration + 0.5);
        }
    }

    mpg123_handle* mh = mpg123_new(NULL, NULL);
    if (mh != NULL && mpg123_open(mh, filename) == MPG123_OK) {
        long rate = 0;
        int channels = 0;
        int encoding = 0;

        mpg123_getformat(mh, &rate, &channels, &encoding);
        off_t length = mpg123_length(mh);

        mpg123_close(mh);
        mpg123_delete(mh);

        if (rate > 0 && length > 0) {
            return (int)((double)length / (double)rate + 0.5);
        }
        return 0;
    }

    if (mh != NULL) {
        mpg123_delete(mh);
    }

    return 0;
}

void prepare_track(int index) {
    if (index < 0 || index >= playlist.count) {
        return;
    }

    ensure_track_metadata(index);

    Track* track = &playlist.tracks[index];
    track->time_remaining = track->duration;
}

void move_track_cursor(int delta) {
    if (playlist.count == 0 || delta == 0) {
        return;
    }

    int target = playlist.current + delta;
    if (target < 0) {
        target = 0;
    }
    if (target >= playlist.count) {
        target = playlist.count - 1;
    }
    if (target == playlist.current) {
        return;
    }

    int was_playing = playlist.playing;

    if (playback_thread_running || playlist.playing) {
        stop_playback();
    }
    if (was_playing) {
        nav_resume_playing = 1;
    }

    playlist.current = target;
    playlist.position = 0;

    prepare_track(target);

    ui_begin_navigation();
    update_playlist_offset();
    draw_navigation_update();
}

void finish_track_navigation(void) {
    if (nav_resume_playing) {
        nav_resume_playing = 0;
        start_playback();
    }
}

void start_playback(void) {
    nav_resume_playing = 0;

    if (playlist.count == 0 || playlist.current < 0 || playlist.current >= playlist.count) {
        return;
    }

    prepare_track(playlist.current);

    int duration = playlist.tracks[playlist.current].duration;
    int resume = playlist.position;

    if (resume < 0) {
        resume = 0;
    }
    if (duration > 0 && resume >= duration) {
        resume = 0;
    }

    stop_playback();

    audio_set_start_position(resume);
    playlist.position = resume;
    playlist.playing = 1;
    playback_start_time = time(NULL);

    if (start_playback_thread() != 0) {
        playlist.playing = 0;
    }
}

void next_track() {
    nav_resume_playing = 0;

    if (playlist.count == 0) {
        return;
    }

    int resume_playing = playlist.playing;
    stop_playback();

    if (playback_mode == PLAYBACK_MODE_SHUFFLE) {
        int next = playlist.current;
        if (playlist.count > 1) {
            while (next == playlist.current) {
                next = rand() % playlist.count;
            }
        }
        playlist.current = next;
    } else if (playlist.current < playlist.count - 1) {
        playlist.current++;
    } else if (playback_mode == PLAYBACK_MODE_REPEAT_ALL) {
        playlist.current = 0;
    } else {
        playlist.playing = 0;
        playlist.position = playlist.tracks[playlist.current].duration;
        draw_interface();
        return;
    }

    playlist.position = 0;
    prepare_track(playlist.current);

    if (resume_playing) {
        start_playback();
    }

    ui_begin_navigation();
    update_playlist_offset();
    draw_navigation_update();
}

void prev_track() {
    nav_resume_playing = 0;

    if (playlist.count == 0) {
        return;
    }

    int resume_playing = playlist.playing;

    if (resume_playing && playlist.position > 3) {
        playlist.position = 0;
        start_playback();
        draw_interface();
        return;
    }

    stop_playback();

    if (playlist.current > 0) {
        playlist.current--;
    } else if (playback_mode == PLAYBACK_MODE_REPEAT_ALL) {
        playlist.current = playlist.count - 1;
    } else {
        playlist.playing = 0;
        playlist.position = 0;
        draw_interface();
        return;
    }

    playlist.position = 0;
    prepare_track(playlist.current);

    if (resume_playing) {
        start_playback();
    }

    ui_begin_navigation();
    update_playlist_offset();
    draw_navigation_update();
}

void toggle_pause() {
    nav_resume_playing = 0;

    if (playlist.count == 0) {
        return;
    }

    if (playback_thread_running) {
        playlist.playing = !playlist.playing;
    } else {
        start_playback();
    }

    draw_interface();
}

void seek_to(int seconds) {
    if (playlist.count == 0 || playlist.current < 0 || playlist.current >= playlist.count) {
        return;
    }

    ensure_track_metadata(playlist.current);

    Track* track = &playlist.tracks[playlist.current];
    int duration = track->duration;
    int target = seconds;

    if (target < 0) {
        target = 0;
    }
    if (duration > 0 && target >= duration) {
        target = duration - 1;
    }
    if (target < 0) {
        target = 0;
    }

    playlist.position = target;
    track->time_remaining = duration > target ? duration - target : 0;

    if (playback_thread_running) {
        seek_to_position(target);
    }

    draw_progress_only();
}

void seek_relative(int delta_seconds) {
    seek_to(playlist.position + delta_seconds);
}

void go_to_track(int index) {
    nav_resume_playing = 0;

    if (playlist.count == 0) {
        return;
    }

    if (index < 0) {
        index = 0;
    }
    if (index >= playlist.count) {
        index = playlist.count - 1;
    }

    if (index == playlist.current) {
        if (!playback_thread_running) {
            start_playback();
            draw_interface();
        }
        return;
    }

    int resume_playing = playlist.playing;
    stop_playback();

    playlist.current = index;
    playlist.position = 0;
    prepare_track(index);

    if (resume_playing) {
        start_playback();
    }

    ui_begin_navigation();
    update_playlist_offset();
    draw_navigation_update();
}

void auto_next_track() {
    nav_resume_playing = 0;

    if (playlist.count == 0) {
        return;
    }

    static long long last_advance = 0;
    struct timespec timestamp;

    clock_gettime(CLOCK_MONOTONIC, &timestamp);
    long long now = (long long)timestamp.tv_sec * 1000LL + (long long)(timestamp.tv_nsec / 1000000LL);

    if (now - last_advance < 300) {
        return;
    }
    last_advance = now;

    int resume_playing = playlist.playing;
    stop_playback();

    switch (playback_mode) {
        case PLAYBACK_MODE_REPEAT_ONE:
            playlist.position = 0;
            prepare_track(playlist.current);
            break;

        case PLAYBACK_MODE_SHUFFLE: {
            int next = playlist.current;
            if (playlist.count > 1) {
                while (next == playlist.current) {
                    next = rand() % playlist.count;
                }
            }
            playlist.current = next;
            playlist.position = 0;
            prepare_track(playlist.current);
            break;
        }

        case PLAYBACK_MODE_REPEAT_ALL:
            playlist.current = (playlist.current + 1) % playlist.count;
            playlist.position = 0;
            prepare_track(playlist.current);
            break;

        case PLAYBACK_MODE_NORMAL:
        default:
            if (playlist.current < playlist.count - 1) {
                playlist.current++;
                playlist.position = 0;
                prepare_track(playlist.current);
            } else {
                playlist.playing = 0;
                playlist.position = playlist.tracks[playlist.current].duration;
                draw_interface();
                return;
            }
            break;
    }

    update_playlist_offset();

    if (resume_playing) {
        start_playback();
    }

    ui_begin_navigation();
    draw_navigation_update();
}
