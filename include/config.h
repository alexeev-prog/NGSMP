#ifndef CONFIG_H
#define CONFIG_H

#include "ansi_converter.h"

#define MIN_WIDTH 80
#define MIN_HEIGHT 24
#define DEFAULT_LEFT_RATIO 0.45f

#define ALSA_BUFFER_SIZE 8192
#define ALSA_PERIOD_SIZE 1024
#define SAMPLE_RATE 44100
#define CHANNELS 2
#define FORMAT SND_PCM_FORMAT_S16_LE

#define MAX_ANSI_BUFFER 600000
#define MAX_LINE_LENGTH 16384

#define VOLUME_STEP 5
#define FINE_VOLUME_STEP 1
#define SEEK_STEP_SECONDS 5
#define MIN_VOLUME 0
#define MAX_VOLUME 100
#define DEFAULT_VOLUME 60

#define PLAYLIST_VISIBLE_ROWS 15

#define FADE_IN_DURATION 450
#define FADE_OUT_DURATION 650

#define FAST_LOAD 1
#define FULL_LOAD 0

#define VISUALIZER_HEIGHT 5
#define VISUALIZER_MAX_BARS 128
#define VISUALIZER_DEFAULT_BARS 48
#define VISUALIZER_DEFAULT_FPS 60
#define VISUALIZER_RANGE 100
#define VISUALIZER_FRAME_MS 33

#define UI_ANIMATION_MS 33
#define RESIZE_DEBOUNCE_MS 90
#define NAV_SETTLE_MS 150
#define UI_PROGRESS_MS 50

#define ACCENT_ROTATION 0.09f
#define ACCENT_LERP 0.25f

typedef enum
{
    PLAYBACK_MODE_NORMAL,
    PLAYBACK_MODE_REPEAT_ONE,
    PLAYBACK_MODE_REPEAT_ALL,
    PLAYBACK_MODE_SHUFFLE
} PlaybackMode;

extern int TERM_WIDTH;
extern int TERM_HEIGHT;
extern int LEFT_WIDTH;
extern int RIGHT_WIDTH;
extern int IMAGE_WIDTH;
extern int IMAGE_HEIGHT;
extern int IMAGE_X;
extern int IMAGE_Y;
extern int current_volume;
extern int volume_before_mute;
extern int is_muted;
extern int playlist_offset;
extern PlaybackMode playback_mode;
extern unsigned char accent_r;
extern unsigned char accent_g;
extern unsigned char accent_b;
extern int only_cover;
extern int fast_mode;
extern ConverterMode cover_mode;
extern int visualizer_enabled;
extern int cava_enabled;
extern int visualizer_bars;
extern int visualizer_fps;
extern int gradient_enabled;
extern int animations_enabled;
extern int help_visible;

void update_terminal_size();

#endif
