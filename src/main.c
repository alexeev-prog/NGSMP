#define _GNU_SOURCE

#include <errno.h>
#include <glob.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "cava.h"
#include "cmdparser.h"
#include "config.h"
#include "equalizer.h"
#include "file_utils.h"
#include "player.h"
#include "playlist.h"
#include "ui.h"

#define NGSMP_VERSION "2.0"

Playlist playlist;
pthread_t audio_thread;
pthread_t playback_thread;
int audio_thread_running = 1;
int playback_thread_running = 0;
int playback_thread_active = 0;
time_t playback_start_time = 0;
time_t last_draw_time = 0;
time_t last_timer_update = 0;
char music_directory[TRACK_PATH_MAX];
char custom_cover_path[TRACK_COVER_MAX] = "";
ConverterMode cover_mode = CONVERTER_MODE_BLOCKS;
pthread_mutex_t draw_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t audio_mutex = PTHREAD_MUTEX_INITIALIZER;
snd_pcm_t* pcm_handle = NULL;
mpg123_handle* mp3_handle = NULL;
struct termios original_termios;
volatile sig_atomic_t resize_flag = 0;
static volatile sig_atomic_t quit_flag = 0;

static long long monotonic_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000);
}

static void cleanup_temp_files(void) {
    const char* temp_dir = getenv("TMPDIR");
    if (temp_dir == NULL || temp_dir[0] == '\0') {
        temp_dir = "/tmp";
    }

    char pattern[512];
    int written = snprintf(pattern, sizeof(pattern), "%s/ngsmp_cover_%d_*", temp_dir, (int)getpid());
    if (written <= 0 || (size_t)written >= sizeof(pattern)) {
        return;
    }

    glob_t globbuf;
    if (glob(pattern, 0, NULL, &globbuf) == 0) {
        for (size_t i = 0; i < globbuf.gl_pathc; i++) {
            remove(globbuf.gl_pathv[i]);
        }
        globfree(&globbuf);
    }
}

static void handle_resize(int sig) {
    (void)sig;
    resize_flag = 1;
}

static void handle_terminate(int sig) {
    (void)sig;
    quit_flag = 1;
    audio_thread_running = 0;
}

void* audio_thread_function(void* arg) {
    (void)arg;

    long long last_progress = 0;
    long long last_visualizer = 0;

    while (audio_thread_running && !quit_flag) {
        ui_resize_tick();

        if (playlist.count > 0) {
            if (!playback_thread_running && playlist.playing) {
                auto_next_track();
            }

            long long now = monotonic_ms();

            if (now - last_progress >= UI_PROGRESS_MS) {
                draw_progress_only();
                last_progress = now;
            }

            if (visualizer_enabled && now - last_visualizer >= VISUALIZER_FRAME_MS) {
                draw_visualizer_only();
                last_visualizer = now;
            }
        }

        msleep(10);
    }

    return NULL;
}

static int parse_repeat_mode(const char* value, PlaybackMode* mode) {
    if (strcmp(value, "normal") == 0 || strcmp(value, "off") == 0) {
        *mode = PLAYBACK_MODE_NORMAL;
    } else if (strcmp(value, "one") == 0 || strcmp(value, "repeat-one") == 0) {
        *mode = PLAYBACK_MODE_REPEAT_ONE;
    } else if (strcmp(value, "all") == 0 || strcmp(value, "repeat-all") == 0) {
        *mode = PLAYBACK_MODE_REPEAT_ALL;
    } else if (strcmp(value, "shuffle") == 0) {
        *mode = PLAYBACK_MODE_SHUFFLE;
    } else {
        return -1;
    }
    return 0;
}

static int parse_int(const char* value, long* result) {
    char* end = NULL;
    errno = 0;
    long parsed = strtol(value, &end, 10);

    if (errno != 0 || end == value || *end != '\0') {
        return -1;
    }

    *result = parsed;
    return 0;
}

static void resolve_initial_accent(void) {
    char cover[COVER_PATH_MAX];
    cover[0] = '\0';

    if (playlist.count > 0) {
        Track* track = &playlist.tracks[0];
        if (track->has_embedded_cover && track->cover_path[0] != '\0'
            && is_supported_image_file(track->cover_path))
        {
            snprintf(cover, sizeof(cover), "%s", track->cover_path);
        }
    }

    if (cover[0] == '\0' && custom_cover_path[0] != '\0') {
        snprintf(cover, sizeof(cover), "%s", custom_cover_path);
    }

    if (cover[0] == '\0') {
        char* found = find_cover_image(music_directory);
        if (found != NULL) {
            snprintf(cover, sizeof(cover), "%s", found);
        }
    }

    if (cover[0] != '\0') {
        update_accent_color_from_cover(cover);
    } else {
        accent_r = 128;
        accent_g = 170;
        accent_b = 255;
    }
}

int main(int argc, char* argv[]) {
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);

    int help_flag = 0;
    int version_flag = 0;
    int only_cover_flag = 0;
    int fast_load_flag = 1;
    int full_load_flag = 0;
    int autoplay_flag = 0;
    int no_cava_flag = 0;
    int no_animations_flag = 0;
    int no_gradient_flag = 0;
    int devices_flag = 0;

    const char* cover_path = NULL;
    const char* volume_str = NULL;
    const char* cover_mode_str = "blocks";
    const char* repeat_str = NULL;
    const char* cava_bars_str = NULL;
    const char* cava_fps_str = NULL;

    struct CommandOption options[] = {
        {"Show this help message and exit", "help", 'h', 0, NULL, &help_flag},
        {"Show version and exit", "version", 'V', 0, NULL, &version_flag},
        {"Custom cover image path", "cover", 'c', 1, NULL, &cover_path},
        {"Initial volume (0-100)", "volume", 'v', 1, NULL, &volume_str},
        {"Cover rendering mode: ascii or blocks", "cover-mode", 'm', 1, "blocks", &cover_mode_str},
        {"Ignore embedded covers, use only cover files", "only-cover", 'o', 0, NULL, &only_cover_flag},
        {"Load metadata on demand instead of up front (default)", "fast", 'f', 0, NULL, &fast_load_flag},
        {"Load all metadata up front", "full", 0, 0, NULL, &full_load_flag},
        {"Start playback immediately", "play", 'a', 0, NULL, &autoplay_flag},
        {"Initial mode: normal|one|all|shuffle", "repeat", 'r', 1, "normal", &repeat_str},
        {"Disable the cava visualizer", "no-cava", 0, 0, NULL, &no_cava_flag},
        {"Number of visualizer bars", "cava-bars", 0, 1, NULL, &cava_bars_str},
        {"Visualizer frame rate", "cava-fps", 0, 1, NULL, &cava_fps_str},
        {"Disable UI animations", "no-animations", 0, 0, NULL, &no_animations_flag},
        {"Disable gradient colors", "no-gradient", 0, 0, NULL, &no_gradient_flag},
        {"List audio devices and exit", "devices", 0, 0, NULL, &devices_flag},
    };

    struct CLIMetadata meta = {
        .prog_name = "ngsmp",
        .description = "NGSMP - Next Generation Swag Music Player",
        .usage_args = "<music_directory>",
        .options = options,
        .options_count = sizeof(options) / sizeof(options[0]),
    };

    int positional = parse_options(argc, argv, options, meta.options_count);

    if (positional < 0) {
        return 1;
    }

    if (help_flag) {
        print_help(&meta);
        return 0;
    }

    if (version_flag) {
        printf("NGSMP %s\n", NGSMP_VERSION);
        return 0;
    }

    if (devices_flag) {
        list_audio_devices();
        return 0;
    }

    if (positional >= argc) {
        fprintf(stderr, "Error: music directory is required\n\n");
        print_help(&meta);
        return 1;
    }

    struct stat dir_stat;
    if (stat(argv[positional], &dir_stat) != 0 || !S_ISDIR(dir_stat.st_mode)) {
        fprintf(stderr, "Error: not a directory: %s\n", argv[positional]);
        return 1;
    }

    if (volume_str != NULL) {
        long volume = 0;
        if (parse_int(volume_str, &volume) != 0 || volume < MIN_VOLUME || volume > MAX_VOLUME) {
            fprintf(stderr, "Error: volume must be between 0 and 100\n");
            return 1;
        }
        current_volume = (int)volume;
        volume_before_mute = current_volume;
    }

    if (repeat_str != NULL) {
        PlaybackMode mode;
        if (parse_repeat_mode(repeat_str, &mode) != 0) {
            fprintf(stderr, "Error: unknown repeat mode '%s'\n", repeat_str);
            return 1;
        }
        playback_mode = mode;
    }

    if (cover_mode_str != NULL) {
        if (strcmp(cover_mode_str, "ascii") == 0) {
            cover_mode = CONVERTER_MODE_ASCII;
        } else if (strcmp(cover_mode_str, "blocks") == 0) {
            cover_mode = CONVERTER_MODE_BLOCKS;
        } else {
            fprintf(stderr, "Warning: unknown cover mode '%s', using 'blocks'\n", cover_mode_str);
            cover_mode = CONVERTER_MODE_BLOCKS;
        }
    }

    if (cava_bars_str != NULL) {
        long bars = 0;
        if (parse_int(cava_bars_str, &bars) == 0) {
            if (bars < 1) {
                bars = 1;
            }
            if (bars > VISUALIZER_MAX_BARS) {
                bars = VISUALIZER_MAX_BARS;
            }
            visualizer_bars = (int)bars;
        }
    }

    if (cava_fps_str != NULL) {
        long fps = 0;
        if (parse_int(cava_fps_str, &fps) == 0) {
            if (fps < 10) {
                fps = 10;
            }
            if (fps > 120) {
                fps = 120;
            }
            visualizer_fps = (int)fps;
        }
    }

    if (full_load_flag) {
        fast_load_flag = 0;
    }

    only_cover = only_cover_flag;
    fast_mode = fast_load_flag;
    animations_enabled = no_animations_flag ? 0 : 1;
    gradient_enabled = no_gradient_flag ? 0 : 1;
    cava_enabled = no_cava_flag ? 0 : 1;
    visualizer_enabled = 1;

    if (cover_path != NULL) {
        snprintf(custom_cover_path, sizeof(custom_cover_path), "%s", cover_path);
    }

    snprintf(music_directory, sizeof(music_directory), "%s", argv[positional]);

    atexit(cleanup_temp_files);

    struct sigaction action;
    memset(&action, 0, sizeof(action));
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    action.sa_handler = handle_resize;
    sigaction(SIGWINCH, &action, NULL);
    action.sa_handler = handle_terminate;
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);

    srand((unsigned int)time(NULL));

    update_terminal_size();

    if (TERM_WIDTH < MIN_WIDTH || TERM_HEIGHT < MIN_HEIGHT) {
        printf("Terminal too small. Minimum: %dx%d, current: %dx%d\n",
               MIN_WIDTH,
               MIN_HEIGHT,
               TERM_WIDTH,
               TERM_HEIGHT);
        return 1;
    }

    printf("NGSMP %s\n", NGSMP_VERSION);
    printf("Starting audio system...\n");

    if (init_audio_system() != 0) {
        fprintf(stderr, "Failed to initialize the audio system\n");
        return 1;
    }

    eq_init();
    init_cover_cache();

    printf("Loading playlist from %s...\n", music_directory);
    load_playlist(music_directory, fast_mode);

    if (playlist.count == 0) {
        fprintf(stderr, "No playable tracks found in %s\n", music_directory);
        cleanup_audio_system();
        cleanup_cover_cache();
        free(playlist.tracks);
        return 1;
    }

    prepare_track(0);
    resolve_initial_accent();

    if (visualizer_enabled && cava_enabled) {
        if (cava_start(visualizer_bars, visualizer_fps) == 0) {
            printf("cava visualizer: %d bars @ %d fps\n", visualizer_bars, visualizer_fps);
        } else {
            printf("cava unavailable - using built-in visualizer\n");
        }
    }

    printf("Loaded %d tracks | volume %d%% | mode %s | covers %s\n",
           playlist.count,
           current_volume,
           playback_mode == PLAYBACK_MODE_REPEAT_ONE
               ? "repeat-one"
               : (playback_mode == PLAYBACK_MODE_REPEAT_ALL
                      ? "repeat-all"
                      : (playback_mode == PLAYBACK_MODE_SHUFFLE ? "shuffle" : "normal")),
           only_cover ? "external only" : "embedded+external");

    enable_raw_mode();

    if (pthread_create(&audio_thread, NULL, audio_thread_function, NULL) != 0) {
        fprintf(stderr, "Failed to create the audio thread\n");
        disable_raw_mode();
        cleanup_audio_system();
        cleanup_cover_cache();
        free(playlist.tracks);
        return 1;
    }

    draw_interface();

    if (autoplay_flag) {
        start_playback();
        draw_interface();
    }

    while (audio_thread_running && !quit_flag) {
        handle_input();
        ui_resize_tick();
        msleep(10);
    }

    audio_thread_running = 0;
    quit_flag = 1;
    stop_playback();
    pthread_join(audio_thread, NULL);

    cava_stop();
    cleanup_audio_system();
    cleanup_cover_cache();
    disable_raw_mode();
    clear_screen();
    printf("NGSMP closed.\n");

    free(playlist.tracks);
    playlist.tracks = NULL;

    return 0;
}
