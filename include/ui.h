#ifndef UI_H
#define UI_H

#include <stddef.h>

#include "file_utils.h"
#include "player.h"

void draw_interface(void);
void ui_resize_tick(void);
void ui_begin_navigation(void);
void draw_navigation_update(void);
void draw_progress_only(void);
void draw_visualizer_only(void);
void draw_playlist_only(void);
void draw_volume_only(void);
void draw_status_only(void);
void display_left_panel(void);
void update_playlist_offset(void);
void clear_line_from(int row, int col);
void update_accent_color_from_cover(const char* cover_path);
void handle_input(void);
int read_key(void);
void format_time(int seconds, char* buffer, size_t size);
char* format_duration(int seconds);
void toggle_mute(void);
void change_volume(int delta);
void cycle_playback_mode(void);
void msleep(int milliseconds);
void enable_raw_mode(void);
void disable_raw_mode(void);
void clear_screen(void);
void set_cursor_position(int row, int col);

#endif
