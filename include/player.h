#ifndef PLAYER_H
#define PLAYER_H

#include <alloca.h>
#include <alsa/asoundlib.h>
#include <dirent.h>
#include <mpg123.h>
#include <pthread.h>
#include <sndfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <taglib/tag_c.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "config.h"

#define ALSA_BUFFER_SIZE 8192
#define ALSA_PERIOD_SIZE 1024
#define SAMPLE_RATE 44100
#define CHANNELS 2
#define FORMAT SND_PCM_FORMAT_S16_LE

#define TRACK_PATH_MAX 1024
#define TRACK_COVER_MAX 512

typedef struct {
    char filename[TRACK_PATH_MAX];
    char title[256];
    char author[256];
    char album[256];
    char genre[64];
    int year;
    int track_number;
    int duration;
    int time_remaining;
    int file_type;
    long file_size;
    char file_size_str[16];
    char modified_date[32];
    char codec_info[32];
    char cover_path[TRACK_COVER_MAX];
    int has_embedded_cover;
    int cover_extracted;
    int metadata_loaded;
} Track;

typedef struct {
    Track* tracks;
    int count;
    int current;
    int playing;
    int position;
    int last_drawn_track;
} Playlist;

extern struct termios original_termios;
extern Playlist playlist;
extern pthread_t audio_thread;
extern pthread_t playback_thread;
extern int audio_thread_running;
extern int playback_thread_running;
extern int playback_thread_active;
extern time_t playback_start_time;
extern time_t last_draw_time;
extern time_t last_timer_update;
extern char music_directory[TRACK_PATH_MAX];
extern char custom_cover_path[TRACK_COVER_MAX];
extern pthread_mutex_t draw_mutex;
extern pthread_mutex_t audio_mutex;
extern snd_pcm_t* pcm_handle;
extern mpg123_handle* mp3_handle;

void msleep(int milliseconds);
void enable_raw_mode();
void disable_raw_mode();
void clear_screen();
void set_cursor_position(int row, int col);
void update_terminal_size();
void change_volume(int delta);

#endif
