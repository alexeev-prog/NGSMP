#ifndef CONFIG_H
#define CONFIG_H

#include "ansi_converter.h"
#define MIN_WIDTH 80
#define MIN_HEIGHT 24
#define DEFAULT_LEFT_RATIO 0.45f
#define ALSA_BUFFER_SIZE 4096
#define ALSA_PERIOD_SIZE 1024
#define SAMPLE_RATE 44100
#define CHANNELS 2
#define FORMAT SND_PCM_FORMAT_S16_LE

#define MAX_ANSI_BUFFER 300000
#define MAX_LINE_LENGTH 16384

#define VOLUME_STEP 5
#define MIN_VOLUME 0
#define MAX_VOLUME 100
#define DEFAULT_VOLUME 70

#define PLAYLIST_VISIBLE_ROWS 15

#define CROSSFADE_DURATION 2000
#define FADE_IN_DURATION 500
#define FADE_OUT_DURATION 500

#define FAST_LOAD 1
#define FULL_LOAD 0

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

void update_terminal_size();

#endif
