#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "cmdparser.h"
#include "config.h"
#include "file_utils.h"
#include "player.h"
#include "playlist.h"
#include "ui.h"

Playlist playlist;
pthread_t audio_thread;
pthread_t playback_thread;
int audio_thread_running = 1;
int playback_thread_running = 0;
time_t playback_start_time = 0;
time_t last_draw_time = 0;
time_t last_timer_update = 0;
char music_directory[512];
char custom_cover_path[512] = "";
ConverterMode cover_mode = CONVERTER_MODE_BLOCKS;
pthread_mutex_t draw_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t audio_mutex = PTHREAD_MUTEX_INITIALIZER;
snd_pcm_t* pcm_handle = NULL;
mpg123_handle* mp3_handle = NULL;
struct termios original_termios;
volatile sig_atomic_t resize_flag = 0;

void handle_resize(int sig) {
    (void)sig;
    resize_flag = 1;
}

void* audio_thread_function(void* arg) {
    (void)arg;
    time_t last_update_time = time(NULL);

    while (audio_thread_running) {
        if (resize_flag) {
            resize_flag = 0;
            draw_interface();
        }

        if (playlist.count == 0) {
            msleep(100);
            continue;
        }

        if (!playback_thread_running && playlist.playing) {
            auto_next_track();
        }

        if (playlist.playing && playback_thread_running && playlist.current < playlist.count) {
            time_t current_time = time(NULL);

            if (current_time != last_update_time) {
                playlist.position = current_time - playback_start_time;
                last_update_time = current_time;

                Track* current_track = &playlist.tracks[playlist.current];
                if (current_track->duration > playlist.position) {
                    current_track->time_remaining = current_track->duration - playlist.position;
                } else {
                    current_track->time_remaining = 0;
                }

                if (current_time != last_timer_update) {
                    draw_timer_only();
                }

                if (playlist.position >= current_track->duration - 2) {
                    auto_next_track();
                }
            }
        }

        msleep(50);
    }

    return NULL;
}

int main(int argc, char* argv[]) {
    int help_flag = 0;
    int only_cover_flag = 0;
    const char* cover_path = NULL;
    const char* volume_str = NULL;
    const char* cover_mode_str = "blocks";

    struct CommandOption options[5] = {
        {"Show this help message", "help", 'h', 0, NULL, &help_flag},
        {"Specify custom cover image path", "cover", 'c', 1, NULL, &cover_path},
        {"Set default volume (0-100)", "volume", 'v', 1, NULL, &volume_str},
        {"Cover rendering mode: ascii, blocks (default)", "cover-mode", 'm', 1, "blocks", &cover_mode_str},
        {"Use only cover files, ignore embedded covers in tracks",
         "only-cover",
         'o',
         0,
         NULL,
         &only_cover_flag}};

    struct CLIMetadata meta = {.prog_name = argv[0],
                               .description = "NGSMP - NextGeneration Swag Music Player",
                               .usage_args = "[OPTIONS] <music_directory>",
                               .options = options,
                               .options_count = sizeof(options) / sizeof(options[0])};

    int pos_index = parse_options(argc, argv, meta.options, meta.options_count);

    if (pos_index < 0) {
        return 1;
    }

    if (help_flag) {
        print_help(&meta);
        return 0;
    }

    if (pos_index >= argc) {
        fprintf(stderr, "Error: Music directory is required\n");
        print_help(&meta);
        return 1;
    }

    if (cover_path) {
        strncpy(custom_cover_path, cover_path, sizeof(custom_cover_path) - 1);
        custom_cover_path[sizeof(custom_cover_path) - 1] = '\0';
    }

    if (volume_str) {
        int volume_arg = atoi(volume_str);
        if (volume_arg < 0 || volume_arg > 100) {
            fprintf(stderr, "Error: Volume must be between 0 and 100\n");
            return 1;
        }
        current_volume = volume_arg;
        volume_before_mute = current_volume;
    }

    if (cover_mode_str) {
        if (strcmp(cover_mode_str, "ascii") == 0) {
            cover_mode = CONVERTER_MODE_ASCII;
        } else if (strcmp(cover_mode_str, "blocks") == 0) {
            cover_mode = CONVERTER_MODE_BLOCKS;
        } else {
            fprintf(stderr, "Warning: Unknown cover mode '%s', using 'blocks'\n", cover_mode_str);
            cover_mode = CONVERTER_MODE_BLOCKS;
        }
    }

    only_cover = only_cover_flag;

    signal(SIGWINCH, handle_resize);

    if (pthread_mutex_init(&draw_mutex, NULL) != 0 || pthread_mutex_init(&audio_mutex, NULL) != 0) {
        printf("Mutex init failed\n");
        return 1;
    }

    strncpy(music_directory, argv[pos_index], sizeof(music_directory) - 1);
    music_directory[sizeof(music_directory) - 1] = '\0';

    update_terminal_size();

    if (TERM_WIDTH < MIN_WIDTH || TERM_HEIGHT < MIN_HEIGHT) {
        printf("Terminal too small. Minimum: %dx%d, Current: %dx%d\n",
               MIN_WIDTH,
               MIN_HEIGHT,
               TERM_WIDTH,
               TERM_HEIGHT);
        return 1;
    }

    printf("Initializing audio system...\n");
    if (init_audio_system() != 0) {
        printf("Failed to initialize audio system\n");
        return 1;
    }

    enable_raw_mode();

    printf("Loading playlist...\n");
    load_playlist(argv[pos_index]);

    if (playlist.count == 0) {
        printf("No tracks loaded. Exiting.\n");
        disable_raw_mode();
        return 1;
    }

    if (pthread_create(&audio_thread, NULL, audio_thread_function, NULL) != 0) {
        printf("Failed to create audio thread\n");
        disable_raw_mode();
        return 1;
    }

    printf("NextGeneration-SwagMusicPlayer started. Loaded %d tracks.\n", playlist.count);
    printf("Volume: %d%%\n", current_volume);
    printf("Cover mode: ");
    switch (cover_mode) {
        case CONVERTER_MODE_ASCII:
            printf("ASCII\n");
            break;
        case CONVERTER_MODE_BLOCKS:
            printf("Blocks\n");
            break;
        default:
            printf("Unknown (%d)\n", cover_mode);
            break;
    }
    printf("Embedded covers: %s\n", only_cover ? "disabled" : "enabled");
    printf("Press any key to continue...");
    getchar();

    draw_interface();

    while (audio_thread_running) {
        handle_input();

        if (resize_flag) {
            resize_flag = 0;
            draw_interface();
        }

        msleep(50);
    }

    pthread_join(audio_thread, NULL);
    if (playback_thread_running) {
        playback_thread_running = 0;
        pthread_join(playback_thread, NULL);
    }

    disable_raw_mode();
    cleanup_audio_system();

    if (playlist.tracks) {
        free(playlist.tracks);
    }

    pthread_mutex_destroy(&draw_mutex);
    pthread_mutex_destroy(&audio_mutex);

    clear_screen();
    printf("NGSMP closed. Thank you for using!\n");

    return 0;
}
