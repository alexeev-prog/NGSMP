#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <unistd.h>

#include "audio.h"
#include "config.h"
#include "playlist.h"

extern char custom_cover_path[512];

extern unsigned char accent_r;
extern unsigned char accent_g;
extern unsigned char accent_b;

static char* get_play_indicator() {
    return playlist.playing ? "▶" : "⏸";
}

void update_accent_color_from_cover(const char* cover_path) {
    if (!cover_path || cover_path[0] == '\0') {
        accent_r = 255;
        accent_g = 255;
        accent_b = 255;
        return;
    }

    ConverterImage img = converter_load_image(cover_path);
    if (!img.data) {
        accent_r = 255;
        accent_g = 255;
        accent_b = 255;
        return;
    }

    ColorRGB accent = converter_find_accent_color(&img);
    converter_free_image(&img);

    accent_r = accent.r;
    accent_g = accent.g;
    accent_b = accent.b;
}

static void adjust_and_set_accent_color() {
    float r = accent_r / 255.0f;
    float g = accent_g / 255.0f;
    float b = accent_b / 255.0f;

    float max = fmaxf(fmaxf(r, g), b);
    float min = fminf(fminf(r, g), b);
    float delta = max - min;

    float h = 0.0f, s = 0.0f, l = (max + min) * 0.5f;

    if (delta > 0.0001f) {
        s = delta / (1.0f - fabsf(2.0f * l - 1.0f));

        if (fabsf(max - r) < 0.0001f) {
            h = (g - b) / delta;
            if (g < b) {
                h += 6.0f;
            }
        } else if (fabsf(max - g) < 0.0001f) {
            h = (b - r) / delta + 2.0f;
        } else {
            h = (r - g) / delta + 4.0f;
        }
        h /= 6.0f;
    }

    float target_lightness = l < 0.4f ? 0.6f : fminf(l * 1.15f, 0.85f);

    if (l < 0.4f) {
        float boost = target_lightness / l;
        l = l * boost;
        s = fminf(s * 0.95f, 0.9f);
    } else if (l > 0.85f) {
        l = 0.85f;
        s = fmaxf(s * 0.9f, 0.3f);
    } else {
        s = fmaxf(s * 1.05f, 0.4f);
    }

    s = fminf(s, 0.95f);
    l = fminf(l, 0.95f);

    float chroma = (1.0f - fabsf(2.0f * l - 1.0f)) * s;
    float h_prime = h * 6.0f;
    float x = chroma * (1.0f - fabsf(fmodf(h_prime, 2.0f) - 1.0f));

    float r1 = 0.0f, g1 = 0.0f, b1 = 0.0f;

    if (h_prime < 1.0f) {
        r1 = chroma;
        g1 = x;
        b1 = 0.0f;
    } else if (h_prime < 2.0f) {
        r1 = x;
        g1 = chroma;
        b1 = 0.0f;
    } else if (h_prime < 3.0f) {
        r1 = 0.0f;
        g1 = chroma;
        b1 = x;
    } else if (h_prime < 4.0f) {
        r1 = 0.0f;
        g1 = x;
        b1 = chroma;
    } else if (h_prime < 5.0f) {
        r1 = x;
        g1 = 0.0f;
        b1 = chroma;
    } else {
        r1 = chroma;
        g1 = 0.0f;
        b1 = x;
    }

    float m = l - chroma * 0.5f;
    r1 += m;
    g1 += m;
    b1 += m;

    unsigned char final_r = (unsigned char)(fminf(fmaxf(r1 * 255.0f, 0.0f), 255.0f));
    unsigned char final_g = (unsigned char)(fminf(fmaxf(g1 * 255.0f, 0.0f), 255.0f));
    unsigned char final_b = (unsigned char)(fminf(fmaxf(b1 * 255.0f, 0.0f), 255.0f));

    float final_luminance = 0.2126f * final_r + 0.7152f * final_g + 0.0722f * final_b;
    if (final_luminance < 48.0f) {
        float scale = 48.0f / final_luminance;
        float nr = final_r * scale;
        float ng = final_g * scale;
        float nb = final_b * scale;

        float maxc = fmaxf(fmaxf(nr, ng), nb);
        if (maxc > 255.0f) {
            float normalize = 255.0f / maxc;
            nr *= normalize;
            ng *= normalize;
            nb *= normalize;
        }

        final_r = (unsigned char)nr;
        final_g = (unsigned char)ng;
        final_b = (unsigned char)nb;
    }

    printf("\033[38;2;%d;%d;%dm", final_r, final_g, final_b);
}

static void print_accent_text(const char* text) {
    adjust_and_set_accent_color();
    printf("%s\033[0m", text);
}

static void reset_color() {
    printf("\033[0m");
}

void clear_line_from(int row, int col) {
    set_cursor_position(row, col);
    printf("\033[K");
}

void draw_center_line() {
    for (int i = 0; i < TERM_HEIGHT; i++) {
        set_cursor_position(i, LEFT_WIDTH);
        adjust_and_set_accent_color();
        printf("│");
        reset_color();
    }
}

void draw_header() {
    if (TERM_HEIGHT < 3) {
        return;
    }

    set_cursor_position(0, LEFT_WIDTH + 1);
    print_accent_text(" NGSMP - Next Generation SwagMusicPlayer");

    set_cursor_position(1, LEFT_WIDTH + 1);
    adjust_and_set_accent_color();
    for (int i = 0; i < RIGHT_WIDTH - 2; i++) {
        printf("─");
    }
    reset_color();
}

void update_playlist_offset() {
    if (playlist.count == 0) {
        return;
    }

    int max_visible = TERM_HEIGHT - 14;
    if (max_visible < 1) {
        max_visible = 1;
    }

    if (playlist_offset > playlist.current) {
        playlist_offset = playlist.current;
    }

    if (playlist.current >= playlist_offset + max_visible) {
        playlist_offset = playlist.current - max_visible + 1;
    }

    if (playlist_offset < 0) {
        playlist_offset = 0;
    }

    if (playlist_offset > playlist.count - max_visible) {
        playlist_offset = playlist.count - max_visible;
        if (playlist_offset < 0) {
            playlist_offset = 0;
        }
    }
}

void draw_volume_display() {
    if (TERM_HEIGHT < 8) {
        return;
    }

    int bar_width = 20;
    if (RIGHT_WIDTH < 30) {
        bar_width = RIGHT_WIDTH - 10;
    }

    set_cursor_position(2, LEFT_WIDTH + 1);

    if (is_muted) {
        print_accent_text(" Volume: ");
        printf("\033[90mMUTED\033[0m ");
    } else {
        print_accent_text(" Volume: ");
        printf("%3d%% ", current_volume);
    }

    const char* mode_str = "";
    switch (playback_mode) {
        case PLAYBACK_MODE_NORMAL:
            mode_str = "NORMAL";
            break;
        case PLAYBACK_MODE_REPEAT_ONE:
            mode_str = "REPEAT ONE";
            break;
        case PLAYBACK_MODE_REPEAT_ALL:
            mode_str = "REPEAT ALL";
            break;
        case PLAYBACK_MODE_SHUFFLE:
            mode_str = "SHUFFLE";
            break;
    }

    print_accent_text(" Mode: ");
    printf("%s", mode_str);

    int filled = (current_volume * bar_width) / MAX_VOLUME;

    set_cursor_position(2, LEFT_WIDTH + 15);
    adjust_and_set_accent_color();
    printf("[");
    reset_color();

    for (int i = 0; i < bar_width; i++) {
        if (i < filled && !is_muted) {
            adjust_and_set_accent_color();
            printf("█");
            reset_color();
        } else {
            printf("░");
        }
    }

    adjust_and_set_accent_color();
    printf("]");
    reset_color();
}

void draw_footer() {
    if (TERM_HEIGHT < 5) {
        return;
    }

    int footer_y = TERM_HEIGHT - 3;

    set_cursor_position(footer_y, LEFT_WIDTH + 1);
    adjust_and_set_accent_color();
    for (int i = 0; i < RIGHT_WIDTH - 2; i++) {
        printf("─");
    }
    reset_color();

    set_cursor_position(footer_y + 1, LEFT_WIDTH + 1);
    clear_line_from(footer_y + 1, LEFT_WIDTH + 1);

    char* play_indicator = get_play_indicator();

    if (is_muted) {
        print_accent_text(" ");
        printf("%s | Tracks: %d/%d | \033[90mMUTED\033[0m | Mode: ",
               play_indicator,
               playlist.current + 1,
               playlist.count);
    } else {
        print_accent_text(" ");
        printf("%s | Tracks: %d/%d | Vol: %d%% | Mode: ",
               play_indicator,
               playlist.current + 1,
               playlist.count,
               current_volume);
    }

    switch (playback_mode) {
        case PLAYBACK_MODE_NORMAL:
            printf("NORMAL");
            break;
        case PLAYBACK_MODE_REPEAT_ONE:
            printf("REPEAT ONE");
            break;
        case PLAYBACK_MODE_REPEAT_ALL:
            printf("REPEAT ALL");
            break;
        case PLAYBACK_MODE_SHUFFLE:
            printf("SHUFFLE");
            break;
    }

    set_cursor_position(footer_y + 2, LEFT_WIDTH + 1);
    print_accent_text(" ←/→:Nav ↑/↓:Vol SPACE:Play/Pause M:Mute C:Cycle S:Shuffle q:Quit ");
}

void draw_progress_bar() {
    if (playlist.count == 0 || playlist.current >= playlist.count) {
        return;
    }
    if (TERM_HEIGHT < 10) {
        return;
    }

    Track* current = &playlist.tracks[playlist.current];
    int bar_width = RIGHT_WIDTH - 20;
    if (bar_width < 20) {
        bar_width = 20;
    }

    set_cursor_position(7, LEFT_WIDTH + 1);
    clear_line_from(7, LEFT_WIDTH + 1);

    if (current->duration > 0) {
        float progress = (float)playlist.position / current->duration;
        if (progress > 1.0f) {
            progress = 1.0f;
        }
        if (progress < 0.0f) {
            progress = 0.0f;
        }

        int filled = (int)(progress * bar_width);

        adjust_and_set_accent_color();
        printf("[");
        reset_color();

        for (int i = 0; i < bar_width; i++) {
            if (i < filled) {
                adjust_and_set_accent_color();
                printf("█");
                reset_color();
            } else {
                printf("░");
            }
        }

        adjust_and_set_accent_color();
        printf("] ");
        reset_color();

        char elapsed[16], total[16];
        format_time(playlist.position, elapsed, sizeof(elapsed));
        format_time(current->duration, total, sizeof(total));

        printf("%s / %s", elapsed, total);
    } else {
        adjust_and_set_accent_color();
        printf("[");
        reset_color();
        for (int i = 0; i < bar_width; i++) {
            printf("░");
        }
        adjust_and_set_accent_color();
        printf("] --:-- / --:--");
        reset_color();
    }
}

void draw_track_info() {
    if (TERM_HEIGHT < 8) {
        return;
    }

    if (playlist.count > 0 && playlist.current < playlist.count) {
        Track* current = &playlist.tracks[playlist.current];

        set_cursor_position(3, LEFT_WIDTH + 1);
        clear_line_from(3, LEFT_WIDTH + 1);
        print_accent_text(" Author: ");
        printf("%s", current->author);

        set_cursor_position(4, LEFT_WIDTH + 1);
        clear_line_from(4, LEFT_WIDTH + 1);
        print_accent_text(" Title:  ");
        printf("%s", current->title);

        set_cursor_position(5, LEFT_WIDTH + 1);
        clear_line_from(5, LEFT_WIDTH + 1);
        print_accent_text(" Album:  ");
        printf("%s", current->album);

        set_cursor_position(6, LEFT_WIDTH + 1);
        clear_line_from(6, LEFT_WIDTH + 1);
        print_accent_text(" Info:   ");
        printf("%s | %s | %s | Modified: %s",
               current->codec_info,
               current->file_size_str,
               format_duration(current->duration),
               current->modified_date);
    } else {
        set_cursor_position(3, LEFT_WIDTH + 1);
        clear_line_from(3, LEFT_WIDTH + 1);
        print_accent_text(" No track loaded");
    }
}

void draw_playlist() {
    if (TERM_HEIGHT < 12) {
        return;
    }

    int start_y = 9;
    int available_height = TERM_HEIGHT - start_y - 4;
    if (available_height < 3) {
        return;
    }

    set_cursor_position(start_y - 1, LEFT_WIDTH + 1);
    adjust_and_set_accent_color();
    for (int i = 0; i < RIGHT_WIDTH - 2; i++) {
        printf("─");
    }
    reset_color();

    set_cursor_position(start_y, LEFT_WIDTH + 1);
    clear_line_from(start_y, LEFT_WIDTH + 1);
    print_accent_text(" Playlist (");
    printf("%d-%d of %d",
           playlist_offset + 1,
           (playlist_offset + available_height - 1 < playlist.count) ? playlist_offset + available_height - 1
                                                                     : playlist.count,
           playlist.count);
    print_accent_text(")");

    update_playlist_offset();

    int max_tracks = available_height - 1;
    if (max_tracks > playlist.count - playlist_offset) {
        max_tracks = playlist.count - playlist_offset;
    }

    for (int i = 0; i < max_tracks; i++) {
        int y = start_y + 1 + i;
        if (y >= TERM_HEIGHT - 3) {
            break;
        }

        set_cursor_position(y, LEFT_WIDTH + 1);
        clear_line_from(y, LEFT_WIDTH + 1);

        int track_index = playlist_offset + i;
        if (track_index >= playlist.count) {
            break;
        }

        char track_display[RIGHT_WIDTH - 6];
        strncpy(track_display, playlist.tracks[track_index].title, sizeof(track_display) - 1);
        track_display[sizeof(track_display) - 1] = '\0';

        int max_len = RIGHT_WIDTH - 8;
        if (strlen(track_display) > (size_t)max_len) {
            track_display[max_len - 3] = '.';
            track_display[max_len - 2] = '.';
            track_display[max_len - 1] = '.';
            track_display[max_len] = '\0';
        }

        if (track_index == playlist.current) {
            adjust_and_set_accent_color();
            printf(" ▶ %2d. %s", track_index + 1, track_display);
            reset_color();
        } else {
            printf("   %2d. %s", track_index + 1, track_display);
        }
    }

    for (int i = max_tracks; i < available_height - 1; i++) {
        int y = start_y + 1 + i;
        if (y < TERM_HEIGHT - 3) {
            set_cursor_position(y, LEFT_WIDTH + 1);
            clear_line_from(y, LEFT_WIDTH + 1);
        }
    }
}

void draw_interface() {
    pthread_mutex_lock(&draw_mutex);

    update_terminal_size();

    if (TERM_WIDTH < MIN_WIDTH || TERM_HEIGHT < MIN_HEIGHT) {
        clear_screen();
        print_accent_text("Terminal too small. Minimum: ");
        printf("%dx%d\n", MIN_WIDTH, MIN_HEIGHT);
        print_accent_text("Current: ");
        printf("%dx%d\n", TERM_WIDTH, TERM_HEIGHT);
        fflush(stdout);
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    clear_screen();

    draw_center_line();
    display_left_panel();

    draw_header();
    draw_volume_display();
    draw_track_info();
    draw_progress_bar();
    draw_playlist();
    draw_footer();

    fflush(stdout);
    last_draw_time = time(NULL);
    last_timer_update = time(NULL);

    pthread_mutex_unlock(&draw_mutex);
}

void display_left_panel() {
    if (LEFT_WIDTH < 10 || TERM_HEIGHT < 10) {
        return;
    }

    for (int y = 0; y < TERM_HEIGHT; y++) {
        set_cursor_position(y, 0);
        for (int x = 0; x < LEFT_WIDTH; x++) {
            printf(" ");
        }
    }

    for (int y = 0; y < TERM_HEIGHT; y++) {
        set_cursor_position(y, 0);
        adjust_and_set_accent_color();
        printf("│");
        reset_color();
    }

    char* cover_path = NULL;

    if (playlist.count > 0 && playlist.current < playlist.count) {
        Track* current_track = &playlist.tracks[playlist.current];

        if (current_track->has_embedded_cover) {
            struct stat st;
            if (stat(current_track->cover_path, &st) == 0 && st.st_size > 1000) {
                cover_path = current_track->cover_path;
            }
        }
    }

    if (cover_path == NULL && custom_cover_path[0] != '\0') {
        struct stat st;
        if (stat(custom_cover_path, &st) == 0 && st.st_size > 1000) {
            cover_path = custom_cover_path;
        }
    }

    if (cover_path == NULL) {
        cover_path = find_cover_image(music_directory);
    }

    if (cover_path == NULL) {
        int msg_y = TERM_HEIGHT / 2;
        int msg_x = (LEFT_WIDTH - 11) / 2;
        if (msg_y >= 0 && msg_y < TERM_HEIGHT && msg_x >= 0 && msg_x + 11 < LEFT_WIDTH) {
            set_cursor_position(msg_y, msg_x);
            adjust_and_set_accent_color();
            printf("No album art");
            reset_color();
        }
        return;
    }

    struct stat st;
    if (stat(cover_path, &st) != 0 || st.st_size < 1000) {
        int msg_y = TERM_HEIGHT / 2;
        int msg_x = (LEFT_WIDTH - 15) / 2;
        if (msg_y >= 0 && msg_y < TERM_HEIGHT && msg_x >= 0 && msg_x + 15 < LEFT_WIDTH) {
            set_cursor_position(msg_y, msg_x);
            adjust_and_set_accent_color();
            printf("Cover not found");
            reset_color();
        }
        return;
    }

    char* ansi_art = render_image_to_ansi(cover_path, cover_mode);
    if (ansi_art == NULL) {
        int msg_y = TERM_HEIGHT / 2;
        int msg_x = (LEFT_WIDTH - 12) / 2;
        if (msg_y >= 0 && msg_y < TERM_HEIGHT && msg_x >= 0 && msg_x + 12 < LEFT_WIDTH) {
            set_cursor_position(msg_y, msg_x);
            adjust_and_set_accent_color();
            printf("Error loading");
            reset_color();
        }
        return;
    }

    int start_y = (TERM_HEIGHT - IMAGE_HEIGHT) / 2;
    if (start_y < 1) {
        start_y = 1;
    }

    int start_x = (LEFT_WIDTH - IMAGE_WIDTH) / 2;
    if (start_x < 1) {
        start_x = 1;
    }

    printf("\033[0m");

    char* line_start = ansi_art;
    int line_num = 0;
    int lines_printed = 0;

    while (*line_start && line_num < IMAGE_HEIGHT && (start_y + line_num) < TERM_HEIGHT) {
        char* line_end = strchr(line_start, '\n');
        if (line_end) {
            *line_end = '\0';
        }

        int line_len = strlen(line_start);
        if (line_len > 0) {
            set_cursor_position(start_y + line_num, start_x);
            printf("%s", line_start);
            lines_printed++;
        }

        line_num++;

        if (line_end) {
            line_start = line_end + 1;
        } else {
            break;
        }
    }

    // Заполняем оставшиеся строки пробелами
    for (int i = lines_printed; i < IMAGE_HEIGHT && (start_y + i) < TERM_HEIGHT; i++) {
        set_cursor_position(start_y + i, start_x);
        printf("%*s", IMAGE_WIDTH, " ");
    }

    printf("\033[0m");
}

void draw_timer_only() {
    pthread_mutex_lock(&draw_mutex);

    if (playlist.count > 0 && playlist.current < playlist.count && TERM_HEIGHT >= 10) {
        draw_progress_bar();
        fflush(stdout);
        last_timer_update = time(NULL);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void draw_status_only() {
    pthread_mutex_lock(&draw_mutex);

    if (TERM_HEIGHT >= 5) {
        int footer_y = TERM_HEIGHT - 3;
        set_cursor_position(footer_y + 1, LEFT_WIDTH + 1);
        clear_line_from(footer_y + 1, LEFT_WIDTH + 1);

        char* play_indicator = get_play_indicator();

        if (is_muted) {
            print_accent_text(" ");
            printf("%s | Tracks: %d/%d | \033[90mMUTED\033[0m | Mode: ",
                   play_indicator,
                   playlist.current + 1,
                   playlist.count);
        } else {
            print_accent_text(" ");
            printf("%s | Tracks: %d/%d | Vol: %d%% | Mode: ",
                   play_indicator,
                   playlist.current + 1,
                   playlist.count,
                   current_volume);
        }

        switch (playback_mode) {
            case PLAYBACK_MODE_NORMAL:
                printf("NORMAL");
                break;
            case PLAYBACK_MODE_REPEAT_ONE:
                printf("REPEAT ONE");
                break;
            case PLAYBACK_MODE_REPEAT_ALL:
                printf("REPEAT ALL");
                break;
            case PLAYBACK_MODE_SHUFFLE:
                printf("SHUFFLE");
                break;
        }

        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void draw_volume_only() {
    pthread_mutex_lock(&draw_mutex);

    if (TERM_HEIGHT >= 8) {
        draw_volume_display();
        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void draw_track_list_only() {
    pthread_mutex_lock(&draw_mutex);

    if (playlist.count > 0 && TERM_HEIGHT >= 12) {
        update_playlist_offset();
        draw_playlist();
        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void format_time(int seconds, char* buffer, size_t size) {
    if (seconds < 0) {
        seconds = 0;
    }
    int minutes = seconds / 60;
    int secs = seconds % 60;
    snprintf(buffer, size, "%d:%02d", minutes, secs);
}

char* format_duration(int seconds) {
    static char buffer[16];
    format_time(seconds, buffer, sizeof(buffer));
    return buffer;
}

int read_key() {
    struct timeval tv;
    fd_set fds;

    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    tv.tv_sec = 0;
    tv.tv_usec = 50000;

    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) > 0) {
        char c;
        int nread = read(STDIN_FILENO, &c, 1);
        if (nread == 1) {
            if (c == '\033') {
                char seq[3];
                if (read(STDIN_FILENO, &seq[0], 1) != 1) {
                    return '\033';
                }
                if (read(STDIN_FILENO, &seq[1], 1) != 1) {
                    return '\033';
                }

                if (seq[0] == '[') {
                    switch (seq[1]) {
                        case 'A':
                            return 'U';
                        case 'B':
                            return 'D';
                        case 'C':
                            return 'R';
                        case 'D':
                            return 'L';
                    }
                }
            }
            return c;
        }
    }

    return -1;
}

void toggle_mute() {
    if (is_muted) {
        current_volume = volume_before_mute;
        is_muted = 0;
    } else {
        volume_before_mute = current_volume;
        current_volume = 0;
        is_muted = 1;
    }
    draw_volume_only();
    draw_status_only();
}

void change_volume(int delta) {
    if (is_muted) {
        is_muted = 0;
        current_volume = volume_before_mute;
    }

    int new_volume = current_volume + delta;
    if (new_volume < MIN_VOLUME) {
        new_volume = MIN_VOLUME;
    }
    if (new_volume > MAX_VOLUME) {
        new_volume = MAX_VOLUME;
    }

    if (new_volume != current_volume) {
        current_volume = new_volume;
        volume_before_mute = current_volume;
        draw_volume_only();
        draw_status_only();
    }
}

void cycle_playback_mode() {
    playback_mode = (playback_mode + 1) % 4;
    draw_volume_only();
    draw_status_only();
}

void handle_input() {
    int key = read_key();

    switch (key) {
        case 'R':
        case 'n':
            next_track();
            break;

        case 'L':
        case 'p':
            prev_track();
            break;

        case 'U':
            change_volume(VOLUME_STEP);
            break;

        case 'D':
            change_volume(-VOLUME_STEP);
            break;

        case ' ':
            toggle_pause();
            break;

        case 'm':
        case 'M':
            toggle_mute();
            break;

        case 'c':
        case 'C':
            cycle_playback_mode();
            break;

        case 's':
        case 'S':
            if (playback_mode != PLAYBACK_MODE_SHUFFLE) {
                playback_mode = PLAYBACK_MODE_SHUFFLE;
                shuffle_playlist();
            } else {
                playback_mode = PLAYBACK_MODE_NORMAL;
            }
            draw_volume_only();
            draw_status_only();
            break;

        case 'q':
            audio_thread_running = 0;
            playlist.playing = 0;
            msleep(200);
            stop_playback();
            break;

        case 'r':
            update_terminal_size();
            draw_interface();
            break;
    }
}

void msleep(int milliseconds) {
    struct timespec ts;
    ts.tv_sec = milliseconds / 1000;
    ts.tv_nsec = (milliseconds % 1000) * 1000000;
    nanosleep(&ts, NULL);
}

void enable_raw_mode() {
    struct termios raw;
    tcgetattr(STDIN_FILENO, &original_termios);
    raw = original_termios;
    raw.c_lflag &= ~(ECHO | ICANON);
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
}

void disable_raw_mode() {
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &original_termios);
}

void clear_screen() {
    printf("\033[2J\033[H");
}

void set_cursor_position(int row, int col) {
    printf("\033[%d;%dH", row + 1, col + 1);
}
