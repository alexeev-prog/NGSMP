#ifndef AUDIO_H
#define AUDIO_H

#include "player.h"

int init_audio_system();
void cleanup_audio_system();
void list_audio_devices();
int play_wav_file(const char* filename);
int play_mp3_file(const char* filename);
void stop_playback();
void* playback_thread_function(void* arg);
float calculate_fade_factor(int elapsed, int duration, int fade_type);

void audio_set_start_position(int seconds);
void seek_to_position(int seconds);
int start_playback_thread(void);

#endif
