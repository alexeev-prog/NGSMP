#include "config.h"

#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

int TERM_WIDTH = 168;
int TERM_HEIGHT = 39;
int LEFT_WIDTH = 84;
int RIGHT_WIDTH = 84;
int IMAGE_WIDTH = 72;
int IMAGE_HEIGHT = 21;
int IMAGE_X = 6;
int IMAGE_Y = 8;
int current_volume = DEFAULT_VOLUME;
int volume_before_mute = DEFAULT_VOLUME;
int is_muted = 0;
int playlist_offset = 0;
PlaybackMode playback_mode = PLAYBACK_MODE_NORMAL;
int only_cover = 0;
int fast_mode = 0;
int visualizer_enabled = 1;
int cava_enabled = 1;
int visualizer_bars = VISUALIZER_DEFAULT_BARS;
int visualizer_fps = VISUALIZER_DEFAULT_FPS;
int gradient_enabled = 1;
int animations_enabled = 1;
int help_visible = 0;

unsigned char accent_r = 128;
unsigned char accent_g = 170;
unsigned char accent_b = 255;

void update_terminal_size() {
    struct winsize w;

    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &w) == 0) {
        if (w.ws_col > 0) {
            TERM_WIDTH = w.ws_col;
        }
        if (w.ws_row > 0) {
            TERM_HEIGHT = w.ws_row;
        }
    }

    LEFT_WIDTH = (int)(TERM_WIDTH * DEFAULT_LEFT_RATIO);
    if (LEFT_WIDTH < 40) {
        LEFT_WIDTH = 40;
    }
    if (LEFT_WIDTH > TERM_WIDTH - 20) {
        LEFT_WIDTH = TERM_WIDTH - 20;
    }
    if (LEFT_WIDTH < 10) {
        LEFT_WIDTH = 10;
    }

    RIGHT_WIDTH = TERM_WIDTH - LEFT_WIDTH - 1;
    if (RIGHT_WIDTH < 1) {
        RIGHT_WIDTH = 1;
    }

    IMAGE_WIDTH = LEFT_WIDTH - 8;
    if (IMAGE_WIDTH > 70) {
        IMAGE_WIDTH = 70;
    }
    if (IMAGE_WIDTH < 24) {
        IMAGE_WIDTH = 24;
    }

    IMAGE_HEIGHT = IMAGE_WIDTH / 2;
    int max_image_height = TERM_HEIGHT - 4;
    if (visualizer_enabled && max_image_height > VISUALIZER_HEIGHT) {
        max_image_height -= VISUALIZER_HEIGHT;
    }
    if (IMAGE_HEIGHT > max_image_height) {
        IMAGE_HEIGHT = max_image_height;
    }
    if (IMAGE_HEIGHT < 8) {
        IMAGE_HEIGHT = 8;
    }
}
