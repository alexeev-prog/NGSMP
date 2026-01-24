#define _GNU_SOURCE
#include "playlist.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <taglib/tag_c.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "ui.h"

static void format_file_size(long size, char* buffer, size_t buf_size) {
    if (size < 1024) {
        snprintf(buffer, buf_size, "%ld B", size);
    } else if (size < 1024 * 1024) {
        snprintf(buffer, buf_size, "%.1f KB", size / 1024.0);
    } else if (size < 1024 * 1024 * 1024) {
        snprintf(buffer, buf_size, "%.1f MB", size / (1024.0 * 1024.0));
    } else {
        snprintf(buffer, buf_size, "%.1f GB", size / (1024.0 * 1024.0 * 1024.0));
    }
}

static void format_date(time_t mtime, char* buffer, size_t buf_size) {
    struct tm* tm_info = localtime(&mtime);
    strftime(buffer, buf_size, "%Y-%m-%d %H:%M", tm_info);
}

int extract_embedded_cover(const char* filename, char* cover_path) {
    if (!filename || !cover_path) {
        return 0;
    }

    const char* ext = strrchr(filename, '.');
    if (!ext || strcasecmp(ext, ".mp3") != 0) {
        return 0;
    }

    char temp_path[64];
    static int counter = 0;
    snprintf(temp_path, sizeof(temp_path), "/tmp/ngsmp_cover_%d_%d.jpg", getpid(), counter++);

    char command[1024];
    snprintf(command,
             sizeof(command),
             "ffmpeg -loglevel quiet -i \"%s\" -an -vcodec copy \"%s\" 2>/dev/null",
             filename,
             temp_path);

    system(command);

    struct stat st;
    if (stat(temp_path, &st) == 0 && st.st_size > 1000) {
        strncpy(cover_path, temp_path, 511);
        cover_path[511] = '\0';
        return 1;
    } else {
        if (access(temp_path, F_OK) == 0) {
            remove(temp_path);
        }
        return 0;
    }
}

static void load_track_metadata(const char* filename, Track* track) {
    struct stat file_stat;
    if (stat(filename, &file_stat) == 0) {
        track->file_size = file_stat.st_size;
        format_file_size(track->file_size, track->file_size_str, sizeof(track->file_size_str));
        format_date(file_stat.st_mtime, track->modified_date, sizeof(track->modified_date));
    } else {
        track->file_size = 0;
        strcpy(track->file_size_str, "Unknown");
        strcpy(track->modified_date, "Unknown");
    }

    const char* ext = strrchr(filename, '.');
    if (ext) {
        if (strcasecmp(ext, ".mp3") == 0) {
            track->file_type = 1;
            TagLib_File* file = taglib_file_new(filename);
            if (file != NULL) {
                const TagLib_Tag* tag = taglib_file_tag(file);
                if (tag != NULL) {
                    const char* title = taglib_tag_title(tag);
                    const char* artist = taglib_tag_artist(tag);
                    const char* album = taglib_tag_album(tag);

                    if (title != NULL && strlen(title) > 0) {
                        strncpy(track->title, title, sizeof(track->title) - 1);
                        track->title[sizeof(track->title) - 1] = '\0';
                    } else {
                        const char* basename = strrchr(filename, '/');
                        basename = basename ? basename + 1 : filename;
                        strncpy(track->title, basename, sizeof(track->title) - 1);
                        track->title[sizeof(track->title) - 1] = '\0';
                        char* dot = strrchr(track->title, '.');
                        if (dot) {
                            *dot = '\0';
                        }
                    }

                    if (artist != NULL && strlen(artist) > 0) {
                        strncpy(track->author, artist, sizeof(track->author) - 1);
                        track->author[sizeof(track->author) - 1] = '\0';
                    } else {
                        strncpy(track->author, "Unknown", sizeof(track->author) - 1);
                    }

                    if (album != NULL && strlen(album) > 0) {
                        strncpy(track->album, album, sizeof(track->album) - 1);
                        track->album[sizeof(track->album) - 1] = '\0';
                    } else {
                        strncpy(track->album, "Unknown", sizeof(track->album) - 1);
                    }

                    taglib_tag_free_strings();
                }

                const TagLib_AudioProperties* properties = taglib_file_audioproperties(file);
                if (properties != NULL) {
                    track->duration = taglib_audioproperties_length(properties);
                    int bitrate = taglib_audioproperties_bitrate(properties);
                    snprintf(track->codec_info, sizeof(track->codec_info), "MP3 %dkbps", bitrate);
                }
                taglib_file_free(file);
            } else {
                snprintf(track->codec_info, sizeof(track->codec_info), "MP3");
                const char* basename = strrchr(filename, '/');
                basename = basename ? basename + 1 : filename;
                strncpy(track->title, basename, sizeof(track->title) - 1);
                track->title[sizeof(track->title) - 1] = '\0';
                char* dot = strrchr(track->title, '.');
                if (dot) {
                    *dot = '\0';
                }
                strncpy(track->author, "Unknown", sizeof(track->author) - 1);
                strncpy(track->album, "Unknown", sizeof(track->album) - 1);
            }
        } else if (strcasecmp(ext, ".wav") == 0) {
            track->file_type = 0;
            SF_INFO sfinfo;
            memset(&sfinfo, 0, sizeof(sfinfo));
            SNDFILE* sndfile = sf_open(filename, SFM_READ, &sfinfo);
            if (sndfile) {
                if (sfinfo.format & SF_FORMAT_FLOAT) {
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV Float");
                } else if (sfinfo.format & SF_FORMAT_PCM_16) {
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV 16-bit");
                } else if (sfinfo.format & SF_FORMAT_PCM_24) {
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV 24-bit");
                } else if (sfinfo.format & SF_FORMAT_PCM_32) {
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV 32-bit");
                } else {
                    snprintf(track->codec_info, sizeof(track->codec_info), "WAV");
                }

                const char* basename = strrchr(filename, '/');
                basename = basename ? basename + 1 : filename;
                strncpy(track->title, basename, sizeof(track->title) - 1);
                track->title[sizeof(track->title) - 1] = '\0';
                char* dot = strrchr(track->title, '.');
                if (dot) {
                    *dot = '\0';
                }

                strncpy(track->author, "Unknown", sizeof(track->author) - 1);
                strncpy(track->album, "Unknown", sizeof(track->album) - 1);

                double duration_d = (double)sfinfo.frames / sfinfo.samplerate;
                track->duration = (int)(duration_d + 0.5);

                sf_close(sndfile);
            } else {
                snprintf(track->codec_info, sizeof(track->codec_info), "WAV");
                const char* basename = strrchr(filename, '/');
                basename = basename ? basename + 1 : filename;
                strncpy(track->title, basename, sizeof(track->title) - 1);
                track->title[sizeof(track->title) - 1] = '\0';
                char* dot = strrchr(track->title, '.');
                if (dot) {
                    *dot = '\0';
                }
                strncpy(track->author, "Unknown", sizeof(track->author) - 1);
                strncpy(track->album, "Unknown", sizeof(track->album) - 1);
            }
        }
    }

    track->time_remaining = track->duration;
    track->has_embedded_cover = 0;
    track->cover_extracted = 0;
    track->cover_path[0] = '\0';
}

void load_playlist(const char* directory, int fast_mode) {
    DIR* dir;
    struct dirent* entry;
    int track_count = 0;

    dir = opendir(directory);
    if (dir == NULL) {
        return;
    }

    while ((entry = readdir(dir)) != NULL) {
        const char* ext = strrchr(entry->d_name, '.');
        if (ext && (strcasecmp(ext, ".mp3") == 0 || strcasecmp(ext, ".wav") == 0)) {
            track_count++;
        }
    }
    closedir(dir);

    if (track_count == 0) {
        printf("No audio files found\n");
        exit(1);
    }

    playlist.tracks = malloc(track_count * sizeof(Track));
    if (playlist.tracks == NULL) {
        exit(1);
    }
    playlist.count = 0;

    dir = opendir(directory);
    while ((entry = readdir(dir)) != NULL) {
        const char* ext = strrchr(entry->d_name, '.');
        if (ext && (strcasecmp(ext, ".mp3") == 0 || strcasecmp(ext, ".wav") == 0)) {
            char fullpath[1024];
            snprintf(fullpath, sizeof(fullpath), "%s/%s", directory, entry->d_name);

            if (playlist.count < track_count) {
                Track* track = &playlist.tracks[playlist.count];
                strncpy(track->filename, fullpath, sizeof(track->filename) - 1);
                track->filename[sizeof(track->filename) - 1] = '\0';

                load_track_metadata(fullpath, track);

                playlist.count++;

                if (playlist.count % 20 == 0) {
                    printf("Loaded %d tracks...\n", playlist.count);
                }
            }
        }
    }
    closedir(dir);

    playlist.current = 0;
    playlist.playing = 0;
    playlist.position = 0;
}

void get_audio_info(const char* filename, Track* track, int extract_now) {
    if (!track->cover_extracted && !only_cover && extract_now) {
        track->has_embedded_cover = extract_embedded_cover(filename, track->cover_path);
        track->cover_extracted = 1;
    }

    const char* ext = strrchr(filename, '.');
    if (ext && strcasecmp(ext, ".mp3") == 0) {
        TagLib_File* file = taglib_file_new(filename);
        if (file != NULL) {
            const TagLib_Tag* tag = taglib_file_tag(file);
            if (tag != NULL) {
                const char* title = taglib_tag_title(tag);
                const char* artist = taglib_tag_artist(tag);
                const char* album = taglib_tag_album(tag);

                if (title != NULL && strlen(title) > 0) {
                    strncpy(track->title, title, sizeof(track->title) - 1);
                    track->title[sizeof(track->title) - 1] = '\0';
                }

                if (artist != NULL && strlen(artist) > 0) {
                    strncpy(track->author, artist, sizeof(track->author) - 1);
                    track->author[sizeof(track->author) - 1] = '\0';
                }

                if (album != NULL && strlen(album) > 0) {
                    strncpy(track->album, album, sizeof(track->album) - 1);
                    track->album[sizeof(track->album) - 1] = '\0';
                }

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
    } else if (ext && strcasecmp(ext, ".wav") == 0) {
        SF_INFO sfinfo;
        memset(&sfinfo, 0, sizeof(sfinfo));
        SNDFILE* sndfile = sf_open(filename, SFM_READ, &sfinfo);
        if (sndfile) {
            if (sfinfo.format & SF_FORMAT_FLOAT) {
                snprintf(track->codec_info, sizeof(track->codec_info), "WAV Float");
            } else if (sfinfo.format & SF_FORMAT_PCM_16) {
                snprintf(track->codec_info, sizeof(track->codec_info), "WAV 16-bit");
            } else if (sfinfo.format & SF_FORMAT_PCM_24) {
                snprintf(track->codec_info, sizeof(track->codec_info), "WAV 24-bit");
            } else if (sfinfo.format & SF_FORMAT_PCM_32) {
                snprintf(track->codec_info, sizeof(track->codec_info), "WAV 32-bit");
            }

            double duration_d = (double)sfinfo.frames / sfinfo.samplerate;
            track->duration = (int)(duration_d + 0.5);

            sf_close(sndfile);
        }
    }

    if (track->duration <= 0) {
        track->duration = get_audio_duration(filename);
    }

    track->time_remaining = track->duration;
}

int get_audio_duration(const char* filename) {
    TagLib_File* file = taglib_file_new(filename);
    if (file != NULL) {
        const TagLib_AudioProperties* properties = taglib_file_audioproperties(file);
        if (properties != NULL) {
            int duration = taglib_audioproperties_length(properties);
            taglib_file_free(file);
            if (duration > 0) {
                return duration;
            }
        }
        taglib_file_free(file);
    }

    SF_INFO sfinfo;
    memset(&sfinfo, 0, sizeof(sfinfo));
    SNDFILE* sndfile = sf_open(filename, SFM_READ, &sfinfo);
    if (sndfile) {
        double duration_d = (double)sfinfo.frames / sfinfo.samplerate;
        sf_close(sndfile);
        return (int)(duration_d + 0.5);
    }

    mpg123_handle* mh = mpg123_new(NULL, NULL);
    if (mh && mpg123_open(mh, filename) == MPG123_OK) {
        off_t length;
        mpg123_seek(mh, 0, SEEK_END);
        length = mpg123_tell(mh);
        mpg123_seek(mh, 0, SEEK_SET);

        long rate;
        int channels, encoding;
        mpg123_getformat(mh, &rate, &channels, &encoding);

        double duration_d = 0.0;
        if (rate > 0) {
            duration_d = (double)length / rate;
        }

        mpg123_close(mh);
        mpg123_delete(mh);
        return (int)(duration_d + 0.5);
    }

    if (mh) {
        mpg123_delete(mh);
    }

    return 180;
}

void shuffle_playlist() {
    if (playlist.count <= 1) {
        return;
    }

    srand(time(NULL));
    for (int i = playlist.count - 1; i > 0; i--) {
        int j = rand() % (i + 1);
        Track temp = playlist.tracks[i];
        playlist.tracks[i] = playlist.tracks[j];
        playlist.tracks[j] = temp;
    }

    playlist.current = 0;
    draw_interface();
}

void next_track() {
    if (playlist.count == 0) {
        return;
    }

    stop_playback();
    msleep(50);

    if (playback_mode == PLAYBACK_MODE_SHUFFLE) {
        playlist.current = rand() % playlist.count;
    } else if (playlist.current < playlist.count - 1) {
        playlist.current++;
    } else if (playback_mode == PLAYBACK_MODE_REPEAT_ALL) {
        playlist.current = 0;
    } else {
        return;
    }

    playlist.position = 0;

    if (playlist.current < playlist.count) {
        Track* current_track = &playlist.tracks[playlist.current];

        if (!current_track->cover_extracted && !only_cover) {
            current_track->has_embedded_cover =
                extract_embedded_cover(current_track->filename, current_track->cover_path);
            current_track->cover_extracted = 1;
        }

        current_track->time_remaining = current_track->duration;
    }

    playlist.playing = 0;

    update_playlist_offset();
    display_left_panel();
    draw_interface();
}

void prev_track() {
    if (playlist.count == 0) {
        return;
    }

    stop_playback();
    msleep(50);

    if (playlist.current > 0) {
        playlist.current--;
        playlist.position = 0;

        if (playlist.current < playlist.count) {
            Track* current_track = &playlist.tracks[playlist.current];

            if (!current_track->cover_extracted && !only_cover) {
                current_track->has_embedded_cover =
                    extract_embedded_cover(current_track->filename, current_track->cover_path);
                current_track->cover_extracted = 1;
            }

            current_track->time_remaining = current_track->duration;
        }
        playlist.playing = 0;

        update_playlist_offset();
        display_left_panel();
        draw_interface();
    }
}

void toggle_pause() {
    if (playback_thread_running) {
        playlist.playing = !playlist.playing;
        draw_interface();
    } else if (playlist.count > 0) {
        playlist.playing = 1;
        start_playback();
        draw_interface();
    }
}

void start_playback() {
    if (playlist.count == 0 || playlist.current >= playlist.count) {
        return;
    }

    stop_playback();
    msleep(50);

    Track* current_track = &playlist.tracks[playlist.current];

    if (!current_track->cover_extracted && !only_cover) {
        current_track->has_embedded_cover =
            extract_embedded_cover(current_track->filename, current_track->cover_path);
        current_track->cover_extracted = 1;
    }

    playback_thread_running = 1;

    if (pthread_create(&playback_thread, NULL, playback_thread_function, (void*)current_track->filename) != 0)
    {
        playback_thread_running = 0;
        return;
    }

    playlist.playing = 1;
    playlist.position = 0;
    playback_start_time = time(NULL);
    current_track->time_remaining = current_track->duration;
}

void auto_next_track() {
    if (playlist.count == 0) {
        return;
    }

    stop_playback();
    msleep(50);

    draw_interface();

    if (playback_mode == PLAYBACK_MODE_REPEAT_ONE) {
        playlist.position = 0;
        if (playlist.playing) {
            start_playback();
        }
    } else if (playback_mode == PLAYBACK_MODE_SHUFFLE) {
        playlist.current = rand() % playlist.count;
        playlist.position = 0;
        if (playlist.playing) {
            start_playback();
        }
        display_left_panel();
    } else if (playlist.current < playlist.count - 1) {
        playlist.current++;
        playlist.position = 0;
        if (playlist.playing) {
            start_playback();
        }
        display_left_panel();
    } else if (playback_mode == PLAYBACK_MODE_REPEAT_ALL) {
        playlist.current = 0;
        playlist.position = 0;
        if (playlist.playing) {
            start_playback();
        }
        display_left_panel();
    } else {
        playlist.playing = 0;
        playlist.position = 0;
        stop_playback();
        draw_status_only();
    }
}
