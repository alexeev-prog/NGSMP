#ifndef PLAYLIST_H
#define PLAYLIST_H

#include "player.h"

void load_playlist(const char* directory, int fast_mode);
void get_audio_info(const char* filename, Track* track, int fast_mode);
int get_audio_duration(const char* filename);
void next_track();
void prev_track();
void toggle_pause();
void start_playback();
void auto_next_track();
void seek_relative(int delta_seconds);
void seek_to(int seconds);
void go_to_track(int index);
void move_track_cursor(int delta);
void finish_track_navigation(void);
void prepare_track(int index);
void ensure_track_metadata(int index);
int save_track_metadata(
    int index, const char* title, const char* artist, const char* album, const char* genre, int year);
int extract_embedded_cover(const char* filename, char* cover_path);

#endif
