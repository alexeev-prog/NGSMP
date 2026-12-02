#include "ui.h"

#include <ctype.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>

#include "audio.h"
#include "cava.h"
#include "config.h"
#include "equalizer.h"
#include "playlist.h"

extern char custom_cover_path[TRACK_COVER_MAX];
extern volatile sig_atomic_t resize_flag;

typedef enum
{
    POPUP_NONE = 0,
    POPUP_SOUND,
    POPUP_METADATA
} PopupMode;

static PopupMode popup_mode = POPUP_NONE;
static int sound_section = 0;
static int sound_band = 4;
static int sound_preset_cursor = 0;
static int popup_box_left = 0;
static int popup_content_width = 0;

#define META_FIELDS 5
#define META_TEXT_WIDTH 46

static int meta_field = 0;
static char meta_values[META_FIELDS][256];
static int meta_cursor[META_FIELDS];
static int meta_error = 0;
static int meta_track_index = -1;
static const char* const meta_labels[META_FIELDS] = {"Title", "Artist", "Album", "Genre", "Year"};

enum
{
    KEY_UP = 1001,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT,
    KEY_HOME,
    KEY_END,
    KEY_PGUP,
    KEY_PGDN,
    KEY_DELETE,
    KEY_MOUSE_EVENT
};

static int scrub_active = 0;
static int scrub_target = 0;
static int scrub_track = -1;
static int playlist_manual_scroll = 0;
static int lazy_metadata_pending = 0;
static int resize_pending = 0;
static long long resize_deadline_ms = 0;
static long long last_secondary_refresh = 0;
static int nav_active = 0;
static long long nav_deadline_ms = 0;
static long long last_nav_draw_ms = 0;
static int mouse_x = 0;
static int mouse_y = 0;
static int mouse_button = 0;
static int mouse_pressed = 0;

static int last_term_width = -1;
static int last_term_height = -1;

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000);
}

static void set_fg(unsigned char r, unsigned char g, unsigned char b) {
    printf("\033[38;2;%d;%d;%dm", r, g, b);
}

static void reset_color(void) {
    printf("\033[0m");
}

static void set_fg_dim(void) {
    printf("\033[38;2;120;124;140m");
}

static void print_dim(const char* text) {
    set_fg_dim();
    printf("%s", text);
    reset_color();
}

static void print_accent(const char* text) {
    set_fg(accent_r, accent_g, accent_b);
    printf("%s", text);
    reset_color();
}

static ColorRGB adjusted_accent(void) {
    static ColorRGB cached;
    static unsigned char cached_r = 0;
    static unsigned char cached_g = 0;
    static unsigned char cached_b = 0;
    static int cache_valid = 0;

    if (cache_valid && cached_r == accent_r && cached_g == accent_g && cached_b == accent_b) {
        return cached;
    }

    float r = accent_r / 255.0f;
    float g = accent_g / 255.0f;
    float b = accent_b / 255.0f;

    float max = fmaxf(fmaxf(r, g), b);
    float min = fminf(fminf(r, g), b);
    float delta = max - min;
    float l = (max + min) * 0.5f;
    float s = 0.0f;
    float h = 0.0f;

    if (delta > 0.0001f) {
        s = delta / (1.0f - fabsf(2.0f * l - 1.0f));
        if (s > 1.0f) {
            s = 1.0f;
        }

        if (max == r) {
            h = fmodf((g - b) / delta, 6.0f);
        } else if (max == g) {
            h = (b - r) / delta + 2.0f;
        } else {
            h = (r - g) / delta + 4.0f;
        }
        h /= 6.0f;
        if (h < 0.0f) {
            h += 1.0f;
        }
    }

    if (l < 0.30f) {
        l = 0.58f;
        s = fmaxf(s, 0.45f);
    } else if (l > 0.82f) {
        l = 0.80f;
    } else {
        s = fmaxf(s * 1.08f, 0.42f);
    }
    s = fminf(s, 0.95f);

    float chroma = (1.0f - fabsf(2.0f * l - 1.0f)) * s;
    float h_prime = h * 6.0f;
    float x = chroma * (1.0f - fabsf(fmodf(h_prime, 2.0f) - 1.0f));

    float r1 = 0.0f;
    float g1 = 0.0f;
    float b1 = 0.0f;

    if (h_prime < 1.0f) {
        r1 = chroma;
        g1 = x;
    } else if (h_prime < 2.0f) {
        r1 = x;
        g1 = chroma;
    } else if (h_prime < 3.0f) {
        g1 = chroma;
        b1 = x;
    } else if (h_prime < 4.0f) {
        g1 = x;
        b1 = chroma;
    } else if (h_prime < 5.0f) {
        r1 = x;
        b1 = chroma;
    } else {
        r1 = chroma;
        b1 = x;
    }

    float m = l - chroma * 0.5f;

    ColorRGB color;
    color.r = (unsigned char)(fminf(fmaxf((r1 + m) * 255.0f, 0.0f), 255.0f));
    color.g = (unsigned char)(fminf(fmaxf((g1 + m) * 255.0f, 0.0f), 255.0f));
    color.b = (unsigned char)(fminf(fmaxf((b1 + m) * 255.0f, 0.0f), 255.0f));

    float luminance = 0.2126f * color.r + 0.7152f * color.g + 0.0722f * color.b;
    if (luminance < 55.0f && luminance > 0.1f) {
        float scale = 55.0f / luminance;
        float nr = color.r * scale;
        float ng = color.g * scale;
        float nb = color.b * scale;
        float peak = fmaxf(fmaxf(nr, ng), nb);

        if (peak > 255.0f) {
            float norm = 255.0f / peak;
            nr *= norm;
            ng *= norm;
            nb *= norm;
        }

        color.r = (unsigned char)nr;
        color.g = (unsigned char)ng;
        color.b = (unsigned char)nb;
    }

    cached = color;
    cached_r = accent_r;
    cached_g = accent_g;
    cached_b = accent_b;
    cache_valid = 1;

    return color;
}

static ColorRGB rotate_color(ColorRGB color, float shift) {
    float r = color.r / 255.0f;
    float g = color.g / 255.0f;
    float b = color.b / 255.0f;

    float max = fmaxf(fmaxf(r, g), b);
    float min = fminf(fminf(r, g), b);
    float delta = max - min;
    float h = 0.0f;
    float s = max > 0.0001f ? delta / max : 0.0f;
    float v = max;

    if (delta > 0.0001f) {
        if (max == r) {
            h = fmodf((g - b) / delta, 6.0f);
        } else if (max == g) {
            h = (b - r) / delta + 2.0f;
        } else {
            h = (r - g) / delta + 4.0f;
        }
        h /= 6.0f;
    }

    h += shift;
    if (h >= 1.0f) {
        h -= 1.0f;
    }
    if (h < 0.0f) {
        h += 1.0f;
    }

    s = fminf(0.95f, fmaxf(0.42f, s));
    v = fminf(1.0f, fmaxf(0.62f, v * 1.05f));

    float chroma = v * s;
    float h_prime = h * 6.0f;
    float x = chroma * (1.0f - fabsf(fmodf(h_prime, 2.0f) - 1.0f));

    float r1 = 0.0f;
    float g1 = 0.0f;
    float b1 = 0.0f;

    if (h_prime < 1.0f) {
        r1 = chroma;
        g1 = x;
    } else if (h_prime < 2.0f) {
        r1 = x;
        g1 = chroma;
    } else if (h_prime < 3.0f) {
        g1 = chroma;
        b1 = x;
    } else if (h_prime < 4.0f) {
        g1 = x;
        b1 = chroma;
    } else if (h_prime < 5.0f) {
        r1 = x;
        b1 = chroma;
    } else {
        r1 = chroma;
        b1 = x;
    }

    float m = v - chroma;

    ColorRGB result;
    result.r = (unsigned char)(fminf(fmaxf((r1 + m) * 255.0f, 0.0f), 255.0f));
    result.g = (unsigned char)(fminf(fmaxf((g1 + m) * 255.0f, 0.0f), 255.0f));
    result.b = (unsigned char)(fminf(fmaxf((b1 + m) * 255.0f, 0.0f), 255.0f));
    return result;
}

static ColorRGB gradient_color(float t) {
    static ColorRGB lut[65];
    static unsigned char lut_r = 0;
    static unsigned char lut_g = 0;
    static unsigned char lut_b = 0;
    static int lut_valid = 0;

    ColorRGB first = adjusted_accent();

    if (!gradient_enabled) {
        return first;
    }

    if (!lut_valid || lut_r != accent_r || lut_g != accent_g || lut_b != accent_b) {
        ColorRGB second = rotate_color(first, 0.14f);

        for (int i = 0; i < 65; i++) {
            float position = (float)i / 64.0f;
            lut[i].r = (unsigned char)(first.r + (second.r - first.r) * position);
            lut[i].g = (unsigned char)(first.g + (second.g - first.g) * position);
            lut[i].b = (unsigned char)(first.b + (second.b - first.b) * position);
        }

        lut_r = accent_r;
        lut_g = accent_g;
        lut_b = accent_b;
        lut_valid = 1;
    }

    if (t < 0.0f) {
        t = 0.0f;
    }
    if (t > 1.0f) {
        t = 1.0f;
    }

    int index = (int)(t * 64.0f + 0.5f);
    if (index < 0) {
        index = 0;
    }
    if (index > 64) {
        index = 64;
    }
    return lut[index];
}

static int utf8_seq_len(const char* text) {
    unsigned char first = (unsigned char)text[0];

    if (first < 0x80) {
        return 1;
    }
    if ((first >> 5) == 0x06) {
        return 2;
    }
    if ((first >> 4) == 0x0E) {
        return 3;
    }
    if ((first >> 3) == 0x1E) {
        return 4;
    }
    return 1;
}

static void print_gradient_text(const char* text, float start_t, float end_t) {
    size_t length = strlen(text);
    if (length == 0) {
        return;
    }

    size_t index = 0;
    int visible = 0;
    int total = count_visible_chars(text);
    if (total <= 0) {
        total = 1;
    }

    while (index < length) {
        int seq = utf8_seq_len(text + index);
        float t = start_t + (end_t - start_t) * ((float)visible / (float)total);
        ColorRGB color = gradient_color(t);

        set_fg(color.r, color.g, color.b);
        fwrite(text + index, 1, (size_t)seq, stdout);

        index += (size_t)seq;
        visible++;
    }
    reset_color();
}

static void print_clipped(const char* text, int max_width) {
    if (text == NULL || max_width <= 0) {
        return;
    }

    int visible = 0;
    const char* cursor = text;

    while (*cursor != '\0' && visible < max_width) {
        int seq = utf8_seq_len(cursor);
        int has_more = cursor[seq] != '\0';

        if (has_more && visible + 1 >= max_width) {
            printf("…");
            return;
        }

        fwrite(cursor, 1, (size_t)seq, stdout);
        cursor += seq;
        visible++;
    }
}

static void print_marquee(const char* text, int max_width, float start_t, float end_t) {
    if (text == NULL || max_width <= 0) {
        return;
    }

    const char* offsets[512];
    int count = 0;
    const char* cursor = text;

    while (*cursor != '\0' && count < 512) {
        offsets[count++] = cursor;
        cursor += utf8_seq_len(cursor);
    }

    if (count <= max_width) {
        print_gradient_text(text, start_t, end_t);
        return;
    }

    int gap = 4;
    int cycle = count + gap;
    int position = (int)((now_ms() / 80) % cycle);

    for (int i = 0; i < max_width; i++) {
        int source = (position + i) % cycle;
        ColorRGB color = gradient_color(start_t + (end_t - start_t) * ((float)i / (float)max_width));
        set_fg(color.r, color.g, color.b);

        if (source < count) {
            int seq = utf8_seq_len(offsets[source]);
            fwrite(offsets[source], 1, (size_t)seq, stdout);
        } else {
            printf(" ");
        }
    }
    reset_color();
}

static const char* playback_mode_name(void) {
    switch (playback_mode) {
        case PLAYBACK_MODE_REPEAT_ONE:
            return "REPEAT 1";
        case PLAYBACK_MODE_REPEAT_ALL:
            return "REPEAT ALL";
        case PLAYBACK_MODE_SHUFFLE:
            return "SHUFFLE";
        case PLAYBACK_MODE_NORMAL:
        default:
            return "NORMAL";
    }
}

void format_time(int seconds, char* buffer, size_t size) {
    if (seconds < 0) {
        seconds = 0;
    }

    int hours = seconds / 3600;
    int minutes = (seconds % 3600) / 60;
    int secs = seconds % 60;

    if (hours > 0) {
        snprintf(buffer, size, "%d:%02d:%02d", hours, minutes, secs);
    } else {
        snprintf(buffer, size, "%d:%02d", minutes, secs);
    }
}

char* format_duration(int seconds) {
    static char buffer[16];
    format_time(seconds, buffer, sizeof(buffer));
    return buffer;
}

void set_cursor_position(int row, int col) {
    if (row < 0) {
        row = 0;
    }
    if (col < 0) {
        col = 0;
    }
    printf("\033[%d;%dH", row + 1, col + 1);
}

void clear_line_from(int row, int col) {
    set_cursor_position(row, col);
    printf("\033[K");
}

void clear_screen(void) {
    printf("\033[2J\033[H");
}

static void draw_separator(int row) {
    int width = RIGHT_WIDTH - 2;
    if (width < 1) {
        width = 1;
    }

    set_cursor_position(row, LEFT_WIDTH + 1);

    for (int i = 0; i < width; i++) {
        ColorRGB color = gradient_color((float)i / (float)width);
        set_fg(color.r, color.g, color.b);
        printf("─");
    }
    reset_color();
}

static void draw_center_line(void) {
    for (int y = 0; y < TERM_HEIGHT; y++) {
        ColorRGB color = gradient_color((float)y / (float)(TERM_HEIGHT > 1 ? TERM_HEIGHT - 1 : 1));
        set_cursor_position(y, LEFT_WIDTH);
        set_fg(color.r, color.g, color.b);
        printf("│");
    }
    reset_color();
}

static void draw_header(void) {
    if (TERM_HEIGHT < 3) {
        return;
    }

    set_cursor_position(0, LEFT_WIDTH + 1);
    printf("\033[K ");
    print_gradient_text("NGSMP", 0.0f, 0.55f);
    if (RIGHT_WIDTH >= 48) {
        printf(" ");
        set_fg_dim();
        print_clipped("Next Generation Swag Music Player", RIGHT_WIDTH - 12);
        reset_color();
    }

    char clock[16];
    time_t current = time(NULL);
    struct tm* tm_info = localtime(&current);
    if (tm_info != NULL && TERM_WIDTH > LEFT_WIDTH + 52) {
        strftime(clock, sizeof(clock), "%H:%M", tm_info);
        set_cursor_position(0, TERM_WIDTH - 6);
        print_accent(clock);
    }

    draw_separator(1);
}

static void draw_bar_inline(int width, float fraction) {
    static const char* const blocks[9] = {" ", "▏", "▎", "▍", "▌", "▋", "▊", "▉", "█"};

    if (width < 1) {
        width = 1;
    }
    if (fraction < 0.0f) {
        fraction = 0.0f;
    }
    if (fraction > 1.0f) {
        fraction = 1.0f;
    }

    int total_eighths = (int)(fraction * width * 8.0f + 0.5f);
    if (total_eighths > width * 8) {
        total_eighths = width * 8;
    }

    set_fg_dim();
    printf("[");
    reset_color();

    for (int i = 0; i < width; i++) {
        int eighths = total_eighths - i * 8;
        if (eighths < 0) {
            eighths = 0;
        }
        if (eighths > 8) {
            eighths = 8;
        }

        if (eighths == 0) {
            printf("\033[38;2;64;68;82m░\033[0m");
        } else {
            ColorRGB color = gradient_color(width > 1 ? (float)i / (float)(width - 1) : 0.0f);
            set_fg(color.r, color.g, color.b);
            printf("%s", blocks[eighths]);
        }
    }

    reset_color();
    set_fg_dim();
    printf("]");
    reset_color();
}

static void draw_volume_display(void) {
    if (TERM_HEIGHT < 8) {
        return;
    }

    int bar_width = RIGHT_WIDTH - 40;
    if (bar_width < 6) {
        bar_width = 6;
    }
    if (bar_width > 20) {
        bar_width = 20;
    }

    set_cursor_position(2, LEFT_WIDTH + 1);
    printf("\033[K");
    print_accent(" Volume ");
    if (is_muted) {
        printf("\033[38;2;150;150;160mMUTED\033[0m ");
    } else {
        printf("%3d%% ", current_volume);
    }

    draw_bar_inline(bar_width, (float)(is_muted ? 0 : current_volume) / (float)MAX_VOLUME);

    printf("  ");
    print_accent("Mode ");
    printf("%s", playback_mode_name());
}

static void draw_track_info(void) {
    if (TERM_HEIGHT < 8) {
        return;
    }

    if (playlist.count == 0 || playlist.current < 0 || playlist.current >= playlist.count) {
        set_cursor_position(3, LEFT_WIDTH + 1);
        printf("\033[K");
        print_dim(" No track loaded");
        return;
    }

    ensure_track_metadata(playlist.current);
    Track* track = &playlist.tracks[playlist.current];
    int value_width = RIGHT_WIDTH - 12;
    if (value_width < 8) {
        value_width = 8;
    }

    set_cursor_position(3, LEFT_WIDTH + 1);
    printf("\033[K");
    print_accent(" Author  ");
    print_clipped(track->author, value_width);

    set_cursor_position(4, LEFT_WIDTH + 1);
    printf("\033[K");
    print_accent(" Title   ");
    if (animations_enabled && count_visible_chars(track->title) > value_width) {
        print_marquee(track->title, value_width, 0.05f, 0.55f);
    } else {
        print_gradient_text(track->title, 0.05f, 0.55f);
    }

    set_cursor_position(5, LEFT_WIDTH + 1);
    printf("\033[K");
    print_accent(" Album   ");
    print_clipped(track->album, value_width);

    char duration[16];
    format_time(track->duration, duration, sizeof(duration));

    char info[256];
    if (RIGHT_WIDTH >= 52) {
        snprintf(info,
                 sizeof(info),
                 "%s | %s | %s | %s",
                 track->codec_info,
                 track->file_size_str,
                 duration,
                 track->modified_date);
    } else {
        snprintf(info, sizeof(info), "%s | %s | %s", track->codec_info, track->file_size_str, duration);
    }

    set_cursor_position(6, LEFT_WIDTH + 1);
    printf("\033[K");
    print_accent(" Info    ");
    print_clipped(info, RIGHT_WIDTH - 12);
}

static void draw_progress_bar(void) {
    if (playlist.count == 0 || playlist.current < 0 || playlist.current >= playlist.count) {
        return;
    }
    if (TERM_HEIGHT < 10) {
        return;
    }

    ensure_track_metadata(playlist.current);
    Track* track = &playlist.tracks[playlist.current];

    int bar_width = RIGHT_WIDTH - 24;
    if (bar_width < 10) {
        bar_width = 10;
    }
    if (bar_width > 60) {
        bar_width = 60;
    }

    if (scrub_active && scrub_track != playlist.current) {
        scrub_active = 0;
    }

    int duration = track->duration;
    int shown_position = scrub_active ? scrub_target : playlist.position;

    if (shown_position < 0) {
        shown_position = 0;
    }
    if (duration > 0 && shown_position > duration) {
        shown_position = duration;
    }

    float progress = 0.0f;
    if (duration > 0) {
        progress = (float)shown_position / (float)duration;
    }

    set_cursor_position(7, LEFT_WIDTH + 1);
    printf("\033[K ");

    draw_bar_inline(bar_width, progress);

    char elapsed[16];
    char total[16];
    format_time(shown_position, elapsed, sizeof(elapsed));
    format_time(duration, total, sizeof(total));

    printf(" %s / %s", elapsed, total);

    if (scrub_active) {
        print_accent(" SEEK");
    } else if (duration > 0) {
        printf(" %3d%%", (int)(progress * 100.0f));
    }
}

static int playlist_visible_rows(void) {
    int rows = TERM_HEIGHT - 13;
    if (rows < 1) {
        rows = 1;
    }
    return rows;
}

void update_playlist_offset(void) {
    if (playlist.count == 0) {
        playlist_offset = 0;
        return;
    }

    int visible = playlist_visible_rows();

    if (playlist_offset > playlist.current) {
        playlist_offset = playlist.current;
    }
    if (playlist.current >= playlist_offset + visible) {
        playlist_offset = playlist.current - visible + 1;
    }
    if (playlist_offset < 0) {
        playlist_offset = 0;
    }
    if (playlist_offset > playlist.count - visible) {
        playlist_offset = playlist.count - visible;
    }
    if (playlist_offset < 0) {
        playlist_offset = 0;
    }
}

static void draw_playlist(void) {
    if (TERM_HEIGHT < 12) {
        return;
    }

    int separator_y = 8;
    int header_y = 9;
    int first_row = 10;
    int last_row = TERM_HEIGHT - 4;

    if (last_row < first_row) {
        return;
    }

    for (int y = separator_y; y <= last_row; y++) {
        set_cursor_position(y, LEFT_WIDTH + 1);
        printf("\033[K");
    }

    draw_separator(separator_y);

    int rows = last_row - first_row + 1;

    static int last_seen_current = -1;
    if (playlist.current != last_seen_current) {
        last_seen_current = playlist.current;
        playlist_manual_scroll = 0;
    }

    if (!playlist_manual_scroll) {
        update_playlist_offset();
    } else {
        int max_offset = playlist.count - rows;
        if (max_offset < 0) {
            max_offset = 0;
        }
        if (playlist_offset > max_offset) {
            playlist_offset = max_offset;
        }
        if (playlist_offset < 0) {
            playlist_offset = 0;
        }
    }

    if (fast_mode && !nav_active) {
        int budget = 16;

        for (int i = 0; i < rows && budget > 0; i++) {
            int index = playlist_offset + i;
            if (index >= playlist.count) {
                break;
            }
            if (!playlist.tracks[index].metadata_loaded) {
                ensure_track_metadata(index);
                budget--;
            }
        }

        lazy_metadata_pending = 0;
        for (int i = 0; i < rows; i++) {
            int index = playlist_offset + i;
            if (index >= playlist.count) {
                break;
            }
            if (!playlist.tracks[index].metadata_loaded) {
                lazy_metadata_pending = 1;
                break;
            }
        }
    } else {
        lazy_metadata_pending = 0;
    }

    int visible_end = playlist_offset + rows;
    if (visible_end > playlist.count) {
        visible_end = playlist.count;
    }

    set_cursor_position(header_y, LEFT_WIDTH + 1);
    print_accent(" Playlist ");
    printf("(%d-%d of %d)", playlist.count > 0 ? playlist_offset + 1 : 0, visible_end, playlist.count);

    for (int i = 0; i < rows; i++) {
        int index = playlist_offset + i;
        if (index >= playlist.count) {
            break;
        }

        int y = first_row + i;
        Track* track = &playlist.tracks[index];
        int is_current = (index == playlist.current);

        set_cursor_position(y, LEFT_WIDTH + 1);

        if (is_current) {
            ColorRGB color = adjusted_accent();
            set_fg(color.r, color.g, color.b);
            printf(" ▶ ");
        } else {
            printf("   ");
        }

        printf("%2d. ", index + 1);

        if (track->duration > 0) {
            printf("%5s ", format_duration(track->duration));
        } else {
            printf(" --:-- ");
        }

        if (is_current) {
            ColorRGB color = adjusted_accent();
            set_fg(color.r, color.g, color.b);
            printf("\033[1m");
            print_clipped(track->title, RIGHT_WIDTH - 18);
            printf("\033[0m");
        } else {
            printf("\033[38;2;185;188;200m");
            print_clipped(track->title, RIGHT_WIDTH - 18);
            reset_color();
        }
    }
}

static void draw_status_line(void) {
    if (TERM_HEIGHT < 5) {
        return;
    }

    int y = TERM_HEIGHT - 2;
    set_cursor_position(y, LEFT_WIDTH + 1);
    printf("\033[K");

    static const char* const spinner[] = {"⣾", "⣽", "⣻", "⢿", "⡿", "⣟", "⣯", "⣷"};

    const char* glyph = playlist.playing ? spinner[(now_ms() / 80) % 8] : "⏸";
    print_accent(glyph);

    char status[256];

    if (is_muted) {
        snprintf(status,
                 sizeof(status),
                 " %s  Track %d/%d  MUTED  %s",
                 playlist.playing ? "Playing" : "Paused",
                 playlist.count > 0 ? playlist.current + 1 : 0,
                 playlist.count,
                 playback_mode_name());
    } else {
        snprintf(status,
                 sizeof(status),
                 " %s  Track %d/%d  Vol %d%%  %s",
                 playlist.playing ? "Playing" : "Paused",
                 playlist.count > 0 ? playlist.current + 1 : 0,
                 playlist.count,
                 current_volume,
                 playback_mode_name());
    }

    printf("\033[38;2;200;204;216m");
    print_clipped(status, RIGHT_WIDTH - 2);
    reset_color();
}

static void draw_footer(void) {
    if (TERM_HEIGHT < 5) {
        return;
    }

    draw_separator(TERM_HEIGHT - 3);
    draw_status_line();

    set_cursor_position(TERM_HEIGHT - 1, LEFT_WIDTH + 1);
    printf("\033[K");

    const char* keys = help_visible ? " ?:Close help   V:Visualizer   Q:Quit "
                                    : " Space:Play  ←/→:Track  ↑/↓:Vol  ,/.:Seek  M:Mute  C:Mode  S:Shuffle  "
                                      "E:Sound  I:Edit  Tab:Seek  V:Vis  ?:Help  Q:Quit ";

    set_fg_dim();
    print_clipped(keys, RIGHT_WIDTH - 2);
    reset_color();
}

static int resolve_cover_path(char* buffer, size_t size) {
    buffer[0] = '\0';

    if (playlist.count > 0 && playlist.current >= 0 && playlist.current < playlist.count) {
        Track* track = &playlist.tracks[playlist.current];
        if (track->has_embedded_cover && track->cover_path[0] != '\0'
            && is_supported_image_file(track->cover_path))
        {
            snprintf(buffer, size, "%s", track->cover_path);
            return 1;
        }
    }

    if (custom_cover_path[0] != '\0' && is_supported_image_file(custom_cover_path)) {
        snprintf(buffer, size, "%s", custom_cover_path);
        return 1;
    }

    char* found = find_cover_image(music_directory);
    if (found != NULL && is_supported_image_file(found)) {
        snprintf(buffer, size, "%s", found);
        return 1;
    }

    return 0;
}

void display_left_panel(void) {
    if (LEFT_WIDTH < 10 || TERM_HEIGHT < 10) {
        return;
    }

    for (int y = 0; y < TERM_HEIGHT; y++) {
        set_cursor_position(y, 0);
        printf("\033[K");
    }

    for (int y = 0; y < TERM_HEIGHT; y++) {
        ColorRGB color = gradient_color((float)y / (float)(TERM_HEIGHT > 1 ? TERM_HEIGHT - 1 : 1));
        set_cursor_position(y, 0);
        set_fg(color.r, color.g, color.b);
        printf("│");
    }
    reset_color();

    int visualizer_rows = visualizer_enabled ? VISUALIZER_HEIGHT : 0;
    int art_area = TERM_HEIGHT - visualizer_rows;
    if (art_area < 6) {
        art_area = 6;
    }

    if (!nav_active && playlist.count > 0 && playlist.current >= 0 && playlist.current < playlist.count) {
        Track* current_track = &playlist.tracks[playlist.current];
        if (!only_cover && !current_track->cover_extracted) {
            current_track->has_embedded_cover =
                extract_embedded_cover(current_track->filename, current_track->cover_path);
            current_track->cover_extracted = 1;
        }
    }

    char cover_path[COVER_PATH_MAX];
    if (!resolve_cover_path(cover_path, sizeof(cover_path))) {
        int message_y = art_area / 2;
        int message_x = (LEFT_WIDTH - 12) / 2;
        if (message_x < 1) {
            message_x = 1;
        }
        set_cursor_position(message_y, message_x);
        print_dim("No album art");
        return;
    }

    unsigned char cover_r = 0;
    unsigned char cover_g = 0;
    unsigned char cover_b = 0;
    if (get_cover_accent(cover_path, &cover_r, &cover_g, &cover_b)) {
        accent_r = cover_r;
        accent_g = cover_g;
        accent_b = cover_b;
    }

    int image_width = LEFT_WIDTH - 6;
    if (image_width > 70) {
        image_width = 70;
    }
    if (image_width < 12) {
        image_width = 12;
    }

    int image_height = image_width / 2;
    if (image_height > art_area - 2) {
        image_height = art_area - 2;
        image_width = image_height * 2;
    }
    if (image_height < 5) {
        image_height = 5;
        image_width = 10;
    }

    char* art = get_cached_cover(cover_path, cover_mode, image_width, image_height, NULL, NULL, NULL);

    if (art == NULL) {
        int message_y = art_area / 2;
        int message_x = (LEFT_WIDTH - 12) / 2;
        if (message_x < 1) {
            message_x = 1;
        }
        set_cursor_position(message_y, message_x);
        print_dim("Cover error");
        return;
    }

    int start_y = (art_area - image_height) / 2;
    if (start_y < 1) {
        start_y = 1;
    }

    int start_x = (LEFT_WIDTH - image_width) / 2;
    if (start_x < 1) {
        start_x = 1;
    }

    if (start_y > 0 && start_y + image_height < art_area && start_x > 1
        && start_x + image_width < LEFT_WIDTH - 1)
    {
        int frame_top = start_y - 1;
        int frame_bottom = start_y + image_height;
        int frame_left = start_x - 1;
        int frame_right = start_x + image_width;

        for (int i = 0; i <= image_width + 1; i++) {
            ColorRGB color = gradient_color((float)i / (float)(image_width + 1));
            set_fg(color.r, color.g, color.b);

            set_cursor_position(frame_top, frame_left + i);
            if (i == 0) {
                printf("╭");
            } else if (i == image_width + 1) {
                printf("╮");
            } else {
                printf("─");
            }

            set_cursor_position(frame_bottom, frame_left + i);
            if (i == 0) {
                printf("╰");
            } else if (i == image_width + 1) {
                printf("╯");
            } else {
                printf("─");
            }
        }

        int frame_height = frame_bottom - frame_top;
        for (int y = frame_top + 1; y < frame_bottom; y++) {
            ColorRGB color = gradient_color((float)(y - frame_top) / (float)frame_height);
            set_fg(color.r, color.g, color.b);
            set_cursor_position(y, frame_left);
            printf("│");
            set_cursor_position(y, frame_right);
            printf("│");
        }

        reset_color();
    }

    const char* cursor = art;
    char line_buffer[16384];

    for (int line = 0; line < image_height; line++) {
        const char* line_end = strchr(cursor, '\n');
        size_t length = line_end ? (size_t)(line_end - cursor) : strlen(cursor);

        if (length >= sizeof(line_buffer)) {
            length = sizeof(line_buffer) - 1;
        }

        memcpy(line_buffer, cursor, length);
        line_buffer[length] = '\0';

        set_cursor_position(start_y + line, start_x);
        fputs(line_buffer, stdout);
        reset_color();

        if (line_end == NULL) {
            break;
        }
        cursor = line_end + 1;
    }
}

static void draw_visualizer(void) {
    if (!visualizer_enabled || TERM_HEIGHT < MIN_HEIGHT || TERM_WIDTH < MIN_WIDTH || LEFT_WIDTH < 12) {
        return;
    }

    int base_y = TERM_HEIGHT - VISUALIZER_HEIGHT;
    if (base_y < 1 || base_y + VISUALIZER_HEIGHT > TERM_HEIGHT) {
        return;
    }

    int max_columns = TERM_WIDTH - 2;
    int columns = LEFT_WIDTH - 2;
    if (columns > max_columns) {
        columns = max_columns;
    }
    if (columns < 8) {
        return;
    }

    int bars = visualizer_bars;
    if (bars < 1) {
        bars = 1;
    }
    if (bars > VISUALIZER_MAX_BARS) {
        bars = VISUALIZER_MAX_BARS;
    }

    float levels[VISUALIZER_MAX_BARS];
    memset(levels, 0, sizeof(levels));

    int available = 0;
    if (cava_is_running()) {
        available = cava_snapshot(levels, bars);
    }

    static const char* const vblocks[8] = {"▁", "▂", "▃", "▄", "▅", "▆", "▇", "█"};
    double seconds = (double)now_ms() / 1000.0;

    for (int x = 0; x < columns; x++) {
        int from = x * bars / columns;
        int to = (x + 1) * bars / columns;
        if (to <= from) {
            to = from + 1;
        }
        if (to > bars) {
            to = bars;
        }

        float level = 0.0f;

        if (available > 0) {
            int limit = to < available ? to : available;
            int count = 0;
            for (int b = from; b < limit; b++) {
                level += levels[b];
                count++;
            }
            if (count > 0) {
                level /= (float)count;
            }
        } else if (animations_enabled) {
            double sum = 0.0;
            int count = 0;
            for (int b = from; b < to; b++) {
                sum += 0.38 + 0.26 * sin(seconds * 1.9 + b * 0.55) + 0.18 * sin(seconds * 3.7 + b * 0.17)
                    + 0.12 * sin(seconds * 0.8 + b * 0.07);
                count++;
            }
            if (count > 0) {
                level = (float)(sum / count);
            }
        }

        if (level < 0.0f) {
            level = 0.0f;
        }
        if (level > 1.0f) {
            level = 1.0f;
        }

        int total = (int)(level * VISUALIZER_HEIGHT * 8.0f);

        ColorRGB color = gradient_color(columns > 1 ? (float)x / (float)(columns - 1) : 0.0f);
        int color_active = 0;

        for (int row = 0; row < VISUALIZER_HEIGHT; row++) {
            int from_bottom = VISUALIZER_HEIGHT - 1 - row;
            int eighths = total - from_bottom * 8;

            set_cursor_position(base_y + row, 1 + x);

            if (eighths <= 0) {
                printf(" ");
                continue;
            }
            if (eighths > 8) {
                eighths = 8;
            }

            if (!color_active) {
                set_fg(color.r, color.g, color.b);
                color_active = 1;
            }
            printf("%s", vblocks[eighths - 1]);
        }

        if (color_active) {
            reset_color();
        }
    }
}

static void draw_help_overlay(void) {
    static const char* const lines[] = {
        "Keyboard shortcuts",
        " Space    play / pause",
        " ←/→      prev / next",
        " ↑/↓      volume ±5%",
        " + / -    volume ±1%",
        " , / .    seek ∓5 s",
        " Tab      seek / scrub",
        " Mouse    wheel / click",
        " I        edit metadata",
        " Home/End first / last",
        " M        mute",
        " C        playback mode",
        " E        sound settings",
        " S        shuffle",
        " V        cava visualizer",
        " T        gradient theme",
        " ? or H   close help",
        " Q        quit",
    };

    int line_count = (int)(sizeof(lines) / sizeof(lines[0]));
    int box_width = 52;
    if (box_width > RIGHT_WIDTH - 4) {
        box_width = RIGHT_WIDTH - 4;
    }

    int box_height = line_count + 2;
    int top = 2;
    if (top + box_height > TERM_HEIGHT - 4) {
        top = TERM_HEIGHT - 4 - box_height;
    }
    if (top < 2) {
        top = 2;
    }

    int left = LEFT_WIDTH + 3;
    if (left + box_width > TERM_WIDTH - 1) {
        left = TERM_WIDTH - 1 - box_width;
    }
    if (box_width < 20 || left < LEFT_WIDTH + 1 || box_height < 5) {
        return;
    }

    for (int r = top; r < top + box_height; r++) {
        set_cursor_position(r, LEFT_WIDTH + 1);
        printf("\033[K");
    }

    ColorRGB border = adjusted_accent();

    set_cursor_position(top, left);
    set_fg(border.r, border.g, border.b);
    printf("╔");
    for (int i = 0; i < box_width - 2; i++) {
        printf("═");
    }
    printf("╗");
    reset_color();

    for (int i = 0; i < line_count; i++) {
        set_cursor_position(top + 1 + i, left);
        set_fg(border.r, border.g, border.b);
        printf("║");
        reset_color();

        const char* line = lines[i];
        int visible = count_visible_chars(line);
        int inner_width = box_width - 2;
        if (visible > inner_width) {
            print_clipped(line, inner_width);
            visible = inner_width;
        } else {
            if (i == 0) {
                print_gradient_text(line, 0.0f, 0.5f);
            } else {
                printf("%s", line);
            }
        }
        for (int pad = 0; pad < inner_width - visible; pad++) {
            printf(" ");
        }

        set_fg(border.r, border.g, border.b);
        printf("║");
        reset_color();
    }

    set_cursor_position(top + 1 + line_count, left);
    set_fg(border.r, border.g, border.b);
    printf("╚");
    for (int i = 0; i < box_width - 2; i++) {
        printf("═");
    }
    printf("╝");
    reset_color();
}

static void popup_row_start(int row) {
    set_cursor_position(row, popup_box_left);
    ColorRGB border = adjusted_accent();
    set_fg(border.r, border.g, border.b);
    printf("║");
    reset_color();
}

static void popup_row_finish(int used) {
    if (used < popup_content_width) {
        printf("%*s", popup_content_width - used, "");
    }

    ColorRGB border = adjusted_accent();
    set_fg(border.r, border.g, border.b);
    printf("║");
    reset_color();
}

static void popup_border(int row, int is_top) {
    set_cursor_position(row, popup_box_left);

    ColorRGB border = adjusted_accent();
    set_fg(border.r, border.g, border.b);
    printf(is_top ? "╔" : "╚");

    for (int i = 0; i < popup_content_width; i++) {
        ColorRGB color = gradient_color((float)i / (float)popup_content_width);
        set_fg(color.r, color.g, color.b);
        printf("═");
    }

    set_fg(border.r, border.g, border.b);
    printf(is_top ? "╗" : "╝");
    reset_color();
}

static void draw_bipolar_bar(float gain, int width) {
    int center = width / 2;
    int filled = (int)(fabsf(gain) / EQ_MAX_GAIN * (float)center + 0.5f);

    for (int i = 0; i < width; i++) {
        if (i == center) {
            printf("\033[38;2;150;154;170m│\033[0m");
        } else if (gain > 0.0f && i > center && i <= center + filled) {
            ColorRGB color = gradient_color((float)(i - center) / (float)center);
            set_fg(color.r, color.g, color.b);
            printf("█");
        } else if (gain < 0.0f && i < center && i >= center - filled) {
            set_fg(95, 150, 245);
            printf("█");
        } else {
            printf("\033[38;2;64;68;82m░\033[0m");
        }
    }
    reset_color();
}

static void draw_sound_popup(void) {
    int box_width = 64;
    int box_height = 21;

    if (box_width > TERM_WIDTH - 4) {
        box_width = TERM_WIDTH - 4;
    }
    if (box_height > TERM_HEIGHT - 2) {
        box_height = TERM_HEIGHT - 2;
    }
    if (box_width < 40 || box_height < 10) {
        return;
    }

    popup_box_left = (TERM_WIDTH - box_width) / 2;
    if (popup_box_left < 0) {
        popup_box_left = 0;
    }
    popup_content_width = box_width - 2;

    int top = (TERM_HEIGHT - box_height) / 2;
    if (top < 0) {
        top = 0;
    }

    for (int row = top; row < top + box_height; row++) {
        set_cursor_position(row, 0);
        printf("\033[K");
    }

    popup_border(top, 1);
    int row = top + 1;

    popup_row_start(row);
    int used = 1;
    printf(" ");
    print_gradient_text("SOUND SETTINGS", 0.0f, 0.55f);
    used += 14;
    int pad = popup_content_width - used - 9;
    if (pad > 0) {
        printf("%*s", pad, "");
        used += pad;
    }
    print_dim("E close  ");
    used += 9;
    popup_row_finish(used);
    row++;

    popup_row_start(row);
    popup_row_finish(0);
    row++;

    int preset = eq_preset_index();
    const char* preset_name = eq_preset_name(preset);

    popup_row_start(row);
    used = 1;
    printf(" ");
    if (sound_section == 0) {
        print_accent("Preset:");
    } else {
        printf("Preset:");
    }
    used += 7;
    printf("  ‹ ");
    used += 4;
    if (preset < 0) {
        print_dim("Custom");
        used += 6;
    } else {
        print_gradient_text(preset_name, 0.0f, 0.6f);
        used += count_visible_chars(preset_name);
    }
    printf(" ›");
    used += 2;
    popup_row_finish(used);
    row++;

    popup_row_start(row);
    popup_row_finish(0);
    row++;

    float gains[EQ_BANDS];
    eq_get_gains(gains, EQ_BANDS);

    for (int band = 0; band < EQ_BANDS; band++) {
        int selected = (sound_section == 1 && band == sound_band);

        popup_row_start(row);
        used = 1;

        if (selected) {
            print_accent("▶");
        } else {
            printf(" ");
        }

        printf("%4s ", eq_band_label(band));
        used += 5;

        draw_bipolar_bar(gains[band], 25);
        used += 25;

        char gain_text[16];
        snprintf(gain_text, sizeof(gain_text), " %+4.0f dB", gains[band]);
        if (selected) {
            print_accent(gain_text);
        } else {
            printf("%s", gain_text);
        }
        used += 8;

        popup_row_finish(used);
        row++;
    }

    popup_row_start(row);
    popup_row_finish(0);
    row++;

    int volume_bar_width = 20;
    popup_row_start(row);
    used = 1;
    printf(" ");
    if (sound_section == 2) {
        print_accent("Volume  ");
    } else {
        printf("Volume  ");
    }
    used += 8;
    draw_bar_inline(volume_bar_width, (float)(is_muted ? 0 : current_volume) / (float)MAX_VOLUME);
    used += volume_bar_width + 2;
    printf(" %3d%%", current_volume);
    used += 5;
    printf("    EQ: ");
    used += 8;
    if (eq_is_enabled()) {
        print_accent("ON");
    } else {
        print_dim("OFF");
    }
    used += 2;
    popup_row_finish(used);
    row++;

    popup_row_start(row);
    popup_row_finish(0);
    row++;

    popup_row_start(row);
    const char* hint_one = " Tab section   ←/→ select   ↑/↓ adjust   X on/off";
    print_dim(hint_one);
    popup_row_finish(count_visible_chars(hint_one));
    row++;

    popup_row_start(row);
    const char* hint_two = " 0 flat        M mute       E/Esc close";
    print_dim(hint_two);
    popup_row_finish(count_visible_chars(hint_two));

    popup_border(top + box_height - 1, 0);
}

static void open_sound_popup(void) {
    popup_mode = POPUP_SOUND;
    help_visible = 0;
    scrub_active = 0;
    sound_section = 0;
    sound_band = 4;

    int preset = eq_preset_index();
    sound_preset_cursor = preset >= 0 ? preset : 0;

    draw_interface();
}

static int handle_sound_popup_key(int key) {
    switch (key) {
        case 27:
        case 'e':
        case 'E':
            popup_mode = POPUP_NONE;
            draw_interface();
            return 1;

        case '\t':
            sound_section = (sound_section + 1) % 3;
            draw_interface();
            return 1;

        case 'x':
        case 'X':
            eq_set_enabled(!eq_is_enabled());
            draw_interface();
            return 1;

        case '0':
            sound_preset_cursor = 0;
            eq_apply_preset(0);
            draw_interface();
            return 1;

        case 'q':
        case 'Q':
            popup_mode = POPUP_NONE;
            draw_interface();
            return 1;

        case 'm':
        case 'M':
            toggle_mute();
            draw_interface();
            return 1;

        default:
            break;
    }

    if (sound_section == 0) {
        int count = eq_preset_count();

        if (key == KEY_LEFT || key == KEY_DOWN) {
            sound_preset_cursor = (sound_preset_cursor + count - 1) % count;
            eq_apply_preset(sound_preset_cursor);
            draw_interface();
        } else if (key == KEY_RIGHT || key == KEY_UP) {
            sound_preset_cursor = (sound_preset_cursor + 1) % count;
            eq_apply_preset(sound_preset_cursor);
            draw_interface();
        }
    } else if (sound_section == 1) {
        if (key == KEY_LEFT) {
            sound_band = (sound_band + EQ_BANDS - 1) % EQ_BANDS;
            draw_interface();
        } else if (key == KEY_RIGHT) {
            sound_band = (sound_band + 1) % EQ_BANDS;
            draw_interface();
        } else if (key == KEY_UP || key == KEY_DOWN || key == KEY_PGUP || key == KEY_PGDN) {
            float delta =
                (key == KEY_PGUP) ? 3.0f : ((key == KEY_PGDN) ? -3.0f : ((key == KEY_UP) ? 1.0f : -1.0f));
            eq_set_band_gain(sound_band, eq_get_band_gain(sound_band) + delta);
            draw_interface();
        }
    } else {
        if (key == KEY_UP || key == KEY_RIGHT || key == KEY_PGUP) {
            change_volume(key == KEY_PGUP ? VOLUME_STEP * 2 : VOLUME_STEP);
            draw_interface();
        } else if (key == KEY_DOWN || key == KEY_LEFT || key == KEY_PGDN) {
            change_volume(key == KEY_PGDN ? -VOLUME_STEP * 2 : -VOLUME_STEP);
            draw_interface();
        }
    }

    return 1;
}

static int utf8_char_count(const char* text) {
    int count = 0;
    const char* cursor = text;

    while (*cursor != '\0') {
        cursor += utf8_seq_len(cursor);
        count++;
    }
    return count;
}

static void meta_copy_limited(char* destination, size_t size, const char* source, int max_chars) {
    int copied = 0;
    size_t written = 0;
    const char* cursor = source != NULL ? source : "";

    while (*cursor != '\0' && copied < max_chars) {
        int seq = utf8_seq_len(cursor);
        if (written + (size_t)seq >= size) {
            break;
        }
        memcpy(destination + written, cursor, (size_t)seq);
        written += (size_t)seq;
        cursor += seq;
        copied++;
    }

    destination[written] = '\0';
}

static int meta_field_width(int field) {
    return field == 4 ? 4 : META_TEXT_WIDTH;
}

static void draw_meta_value_field(int row, int field) {
    int width = meta_field_width(field);
    int selected = (field == meta_field);
    const char* value = meta_values[field];
    int cursor = meta_cursor[field];

    popup_row_start(row);
    int used = 1;
    printf(" ");

    char label[16];
    snprintf(label, sizeof(label), "%-8s", meta_labels[field]);
    if (selected) {
        print_accent(label);
    } else {
        print_dim(label);
    }
    used += 8;

    if (selected) {
        print_accent("[");
    } else {
        printf("[");
    }
    used++;

    int byte = 0;
    int printed = 0;

    while (value[byte] != '\0' && printed < width) {
        int seq = utf8_seq_len(value + byte);

        if (selected && byte == cursor) {
            printf("\033[7m");
            fwrite(value + byte, 1, (size_t)seq, stdout);
            printf("\033[0m");
        } else {
            fwrite(value + byte, 1, (size_t)seq, stdout);
        }

        byte += seq;
        printed++;
    }

    if (selected && cursor == (int)strlen(value) && printed < width) {
        printf("\033[7m \033[0m");
        printed++;
    }

    while (printed < width) {
        printf(" ");
        printed++;
    }

    if (selected) {
        print_accent("]");
    } else {
        printf("]");
    }
    used++;

    used += width;
    popup_row_finish(used);
}

static void draw_metadata_popup(void) {
    int box_width = 64;
    int box_height = 14;

    if (box_width > TERM_WIDTH - 4) {
        box_width = TERM_WIDTH - 4;
    }
    if (box_height > TERM_HEIGHT - 2) {
        box_height = TERM_HEIGHT - 2;
    }
    if (box_width < 40 || box_height < 8) {
        return;
    }

    popup_box_left = (TERM_WIDTH - box_width) / 2;
    if (popup_box_left < 0) {
        popup_box_left = 0;
    }
    popup_content_width = box_width - 2;

    int top = (TERM_HEIGHT - box_height) / 2;
    if (top < 0) {
        top = 0;
    }

    for (int row = top; row < top + box_height; row++) {
        set_cursor_position(row, 0);
        printf("\033[K");
    }

    if (meta_track_index < 0 || meta_track_index >= playlist.count) {
        return;
    }

    popup_border(top, 1);

    int row = top + 1;
    popup_row_start(row);
    int used = 1;
    printf(" ");
    print_gradient_text("TRACK METADATA", 0.0f, 0.55f);
    used += 14;
    int pad = popup_content_width - used - 12;
    if (pad > 0) {
        printf("%*s", pad, "");
        used += pad;
    }
    print_dim("Enter save  ");
    used += 12;
    popup_row_finish(used);
    row++;

    popup_row_start(row);
    popup_row_finish(0);
    row++;

    for (int field = 0; field < META_FIELDS; field++) {
        draw_meta_value_field(row, field);
        row++;
    }

    popup_row_start(row);
    popup_row_finish(0);
    row++;

    const char* basename = strrchr(playlist.tracks[meta_track_index].filename, '/');
    basename = basename != NULL ? basename + 1 : playlist.tracks[meta_track_index].filename;

    popup_row_start(row);
    used = 1;
    printf(" ");
    print_accent("File: ");
    used += 6;
    int room = popup_content_width - used;
    int name_length = count_visible_chars(basename);
    if (name_length > room) {
        name_length = room;
    }
    print_clipped(basename, name_length);
    used += name_length;
    popup_row_finish(used);
    row++;

    popup_row_start(row);
    popup_row_finish(0);
    row++;

    popup_row_start(row);
    const char* hint_one = " ←/→ cursor   ↑/↓ field   Tab next";
    print_dim(hint_one);
    popup_row_finish(count_visible_chars(hint_one));
    row++;

    popup_row_start(row);
    if (meta_error) {
        const char* error_text = " Save failed - check file and permissions";
        print_accent(error_text);
        popup_row_finish(count_visible_chars(error_text));
    } else {
        const char* hint_two = " Esc cancel    Enter save";
        print_dim(hint_two);
        popup_row_finish(count_visible_chars(hint_two));
    }

    popup_border(top + box_height - 1, 0);
}

static void open_metadata_popup(void) {
    if (playlist.count == 0 || playlist.current < 0 || playlist.current >= playlist.count) {
        return;
    }

    ensure_track_metadata(playlist.current);
    meta_track_index = playlist.current;
    Track* track = &playlist.tracks[meta_track_index];

    meta_copy_limited(meta_values[0], sizeof(meta_values[0]), track->title, META_TEXT_WIDTH);
    meta_copy_limited(meta_values[1], sizeof(meta_values[1]), track->author, META_TEXT_WIDTH);
    meta_copy_limited(meta_values[2], sizeof(meta_values[2]), track->album, META_TEXT_WIDTH);
    meta_copy_limited(meta_values[3], sizeof(meta_values[3]), track->genre, META_TEXT_WIDTH);

    char year_text[16];
    if (track->year > 0) {
        snprintf(year_text, sizeof(year_text), "%d", track->year);
    } else {
        year_text[0] = '\0';
    }
    meta_copy_limited(meta_values[4], sizeof(meta_values[4]), year_text, 4);

    for (int field = 0; field < META_FIELDS; field++) {
        meta_cursor[field] = (int)strlen(meta_values[field]);
    }

    meta_field = 0;
    meta_error = 0;
    popup_mode = POPUP_METADATA;
    help_visible = 0;
    scrub_active = 0;
    draw_interface();
}

static int handle_metadata_popup_key(int key) {
    int field = meta_field;
    char* value = meta_values[field];
    int length = (int)strlen(value);
    int width = meta_field_width(field);

    switch (key) {
        case 27:
            popup_mode = POPUP_NONE;
            meta_track_index = -1;
            draw_interface();
            return 1;

        case '\t':
        case KEY_DOWN:
            meta_field = (field + 1) % META_FIELDS;
            meta_cursor[meta_field] = (int)strlen(meta_values[meta_field]);
            draw_interface();
            return 1;

        case KEY_UP:
            meta_field = (field + META_FIELDS - 1) % META_FIELDS;
            meta_cursor[meta_field] = (int)strlen(meta_values[meta_field]);
            draw_interface();
            return 1;

        case KEY_LEFT: {
            int cursor = meta_cursor[field];
            if (cursor > 0) {
                cursor--;
                while (cursor > 0 && ((unsigned char)value[cursor] & 0xC0) == 0x80) {
                    cursor--;
                }
            }
            meta_cursor[field] = cursor;
            draw_interface();
            return 1;
        }

        case KEY_RIGHT: {
            int cursor = meta_cursor[field];
            if (cursor < length) {
                cursor++;
                while (cursor < length && ((unsigned char)value[cursor] & 0xC0) == 0x80) {
                    cursor++;
                }
            }
            meta_cursor[field] = cursor;
            draw_interface();
            return 1;
        }

        case KEY_HOME:
            meta_cursor[field] = 0;
            draw_interface();
            return 1;

        case KEY_END:
            meta_cursor[field] = length;
            draw_interface();
            return 1;

        case 8:
        case 127: {
            int cursor = meta_cursor[field];
            if (cursor > 0) {
                int start = cursor - 1;
                while (start > 0 && ((unsigned char)value[start] & 0xC0) == 0x80) {
                    start--;
                }
                memmove(value + start, value + cursor, (size_t)(length - cursor + 1));
                meta_cursor[field] = start;
                meta_error = 0;
                draw_interface();
            }
            return 1;
        }

        case KEY_DELETE: {
            int cursor = meta_cursor[field];
            if (cursor < length) {
                int end = cursor + 1;
                while (end < length && ((unsigned char)value[end] & 0xC0) == 0x80) {
                    end++;
                }
                memmove(value + cursor, value + end, (size_t)(length - end + 1));
                meta_error = 0;
                draw_interface();
            }
            return 1;
        }

        case '\r':
        case '\n': {
            int year = atoi(meta_values[4]);
            int result = meta_track_index >= 0
                ? save_track_metadata(
                      meta_track_index, meta_values[0], meta_values[1], meta_values[2], meta_values[3], year)
                : -1;
            if (result == 0) {
                popup_mode = POPUP_NONE;
                meta_track_index = -1;
                draw_interface();
            } else {
                meta_error = 1;
                draw_interface();
            }
            return 1;
        }

        default:
            break;
    }

    if (key >= 32 && key <= 255) {
        if (field == 4 && !isdigit((unsigned char)key)) {
            return 1;
        }
        if (utf8_char_count(value) >= width) {
            return 1;
        }

        int cursor = meta_cursor[field];
        if (length + 1 >= (int)sizeof(meta_values[field])) {
            return 1;
        }

        memmove(value + cursor + 1, value + cursor, (size_t)(length - cursor + 1));
        value[cursor] = (char)key;
        meta_cursor[field] = cursor + 1;
        meta_error = 0;
        draw_interface();
    }

    return 1;
}

static int handle_popup_key(int key) {
    if (popup_mode == POPUP_SOUND) {
        return handle_sound_popup_key(key);
    }
    if (popup_mode == POPUP_METADATA) {
        return handle_metadata_popup_key(key);
    }
    return 0;
}

static void schedule_resize_redraw(void) {
    if (resize_pending) {
        return;
    }
    resize_pending = 1;
    resize_deadline_ms = now_ms() + RESIZE_DEBOUNCE_MS;
}

static int layout_is_current(void) {
    update_terminal_size();

    if (TERM_WIDTH != last_term_width || TERM_HEIGHT != last_term_height) {
        schedule_resize_redraw();
        return 0;
    }

    if (TERM_WIDTH < MIN_WIDTH || TERM_HEIGHT < MIN_HEIGHT) {
        return 0;
    }

    return 1;
}

void ui_resize_tick(void) {
    long long now = now_ms();

    if (resize_flag) {
        resize_flag = 0;
        resize_pending = 1;
        resize_deadline_ms = now + RESIZE_DEBOUNCE_MS;
    }

    if (resize_pending && now >= resize_deadline_ms) {
        resize_pending = 0;
        draw_interface();
    }

    if (nav_active && now >= nav_deadline_ms && !resize_pending) {
        nav_active = 0;
        finish_track_navigation();
        draw_interface();
    }
}

void ui_begin_navigation(void) {
    nav_active = 1;
    nav_deadline_ms = now_ms() + NAV_SETTLE_MS;
}

void draw_navigation_update(void) {
    pthread_mutex_lock(&draw_mutex);

    if (!layout_is_current() || resize_pending) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    if (help_visible || popup_mode != POPUP_NONE) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    long long now = now_ms();
    if (now - last_nav_draw_ms < 30) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }
    last_nav_draw_ms = now;

    if (TERM_WIDTH >= MIN_WIDTH && TERM_HEIGHT >= MIN_HEIGHT) {
        printf("\033[?25l");
        draw_track_info();
        draw_progress_bar();
        draw_playlist();
        draw_status_line();
        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void draw_interface(void) {
    pthread_mutex_lock(&draw_mutex);

    update_terminal_size();

    if (TERM_WIDTH < MIN_WIDTH || TERM_HEIGHT < MIN_HEIGHT) {
        clear_screen();
        print_accent("Terminal too small. Minimum: ");
        printf("%dx%d\n", MIN_WIDTH, MIN_HEIGHT);
        print_accent("Current: ");
        printf("%dx%d\n", TERM_WIDTH, TERM_HEIGHT);
        fflush(stdout);
        last_term_width = TERM_WIDTH;
        last_term_height = TERM_HEIGHT;
        resize_pending = 0;
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    if (TERM_WIDTH != last_term_width || TERM_HEIGHT != last_term_height) {
        clear_screen();
        last_term_width = TERM_WIDTH;
        last_term_height = TERM_HEIGHT;
    }

    printf("\033[?25l");

    display_left_panel();
    if (visualizer_enabled) {
        draw_visualizer();
    }

    draw_center_line();
    draw_header();
    draw_volume_display();
    draw_track_info();
    draw_progress_bar();
    draw_playlist();
    draw_footer();

    if (help_visible) {
        draw_help_overlay();
    }

    if (popup_mode == POPUP_SOUND) {
        draw_sound_popup();
    } else if (popup_mode == POPUP_METADATA) {
        draw_metadata_popup();
    }

    printf("\033[0m");
    fflush(stdout);

    last_term_width = TERM_WIDTH;
    last_term_height = TERM_HEIGHT;

    last_draw_time = time(NULL);
    last_timer_update = time(NULL);
    resize_pending = 0;

    pthread_mutex_unlock(&draw_mutex);
}

void draw_progress_only(void) {
    pthread_mutex_lock(&draw_mutex);

    if (!layout_is_current() || resize_pending) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    if (help_visible || popup_mode != POPUP_NONE) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    if (TERM_WIDTH >= MIN_WIDTH && TERM_HEIGHT >= MIN_HEIGHT) {
        draw_progress_bar();

        long long now = now_ms();

        if (animations_enabled && now - last_secondary_refresh >= 100) {
            draw_status_line();
            draw_track_info();
            last_secondary_refresh = now;
        }

        if (lazy_metadata_pending && playlist.count > 0) {
            static long long last_metadata_refresh = 0;
            if (now - last_metadata_refresh >= 150) {
                last_metadata_refresh = now;
                draw_playlist();
            }
        }

        last_timer_update = time(NULL);
        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void draw_visualizer_only(void) {
    pthread_mutex_lock(&draw_mutex);

    if (!layout_is_current() || resize_pending) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    if (popup_mode == POPUP_NONE && TERM_WIDTH >= MIN_WIDTH && TERM_HEIGHT >= MIN_HEIGHT) {
        draw_visualizer();
        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void draw_playlist_only(void) {
    pthread_mutex_lock(&draw_mutex);

    if (!layout_is_current() || resize_pending) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    if (!help_visible && popup_mode == POPUP_NONE && TERM_WIDTH >= MIN_WIDTH && TERM_HEIGHT >= MIN_HEIGHT) {
        draw_playlist();
        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void draw_volume_only(void) {
    pthread_mutex_lock(&draw_mutex);

    if (!layout_is_current() || resize_pending) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    if (!help_visible && popup_mode == POPUP_NONE && TERM_WIDTH >= MIN_WIDTH && TERM_HEIGHT >= MIN_HEIGHT) {
        draw_volume_display();
        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void draw_status_only(void) {
    pthread_mutex_lock(&draw_mutex);

    if (!layout_is_current() || resize_pending) {
        pthread_mutex_unlock(&draw_mutex);
        return;
    }

    if (TERM_WIDTH >= MIN_WIDTH && TERM_HEIGHT >= MIN_HEIGHT) {
        draw_status_line();
        fflush(stdout);
    }

    pthread_mutex_unlock(&draw_mutex);
}

void update_accent_color_from_cover(const char* cover_path) {
    unsigned char r = 0;
    unsigned char g = 0;
    unsigned char b = 0;

    if (cover_path != NULL && get_cover_accent(cover_path, &r, &g, &b)) {
        accent_r = r;
        accent_g = g;
        accent_b = b;
        return;
    }

    accent_r = 128;
    accent_g = 170;
    accent_b = 255;
}

void toggle_mute(void) {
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

void cycle_playback_mode(void) {
    playback_mode = (PlaybackMode)((playback_mode + 1) % 4);
    draw_volume_only();
    draw_status_only();
}

static void toggle_shuffle(void) {
    if (playback_mode == PLAYBACK_MODE_SHUFFLE) {
        playback_mode = PLAYBACK_MODE_NORMAL;
    } else {
        playback_mode = PLAYBACK_MODE_SHUFFLE;
        srand((unsigned int)time(NULL));
    }

    draw_volume_only();
    draw_status_only();
}

static void toggle_visualizer(void) {
    visualizer_enabled = !visualizer_enabled;

    if (visualizer_enabled) {
        if (cava_enabled && !cava_is_running()) {
            cava_start(visualizer_bars, visualizer_fps);
        }
    } else {
        cava_stop();
    }

    update_terminal_size();
    draw_interface();
}

static void begin_scrub(void) {
    if (playlist.count == 0 || playlist.current < 0 || playlist.current >= playlist.count) {
        return;
    }

    ensure_track_metadata(playlist.current);
    scrub_active = 1;
    scrub_track = playlist.current;
    scrub_target = playlist.position;
    draw_progress_only();
}

static int handle_scrub_key(int key) {
    if (playlist.count == 0 || playlist.current < 0 || playlist.current >= playlist.count) {
        scrub_active = 0;
        draw_progress_only();
        return 1;
    }

    Track* track = &playlist.tracks[playlist.current];
    int duration = track->duration;
    int maximum = duration > 0 ? duration - 1 : 0;

    switch (key) {
        case 27:
            scrub_active = 0;
            draw_progress_only();
            return 1;

        case '\t':
        case '\r':
        case '\n':
        case ' ': {
            int target = scrub_target;
            scrub_active = 0;
            seek_to(target);
            return 1;
        }

        case KEY_LEFT:
        case ',':
            scrub_target -= SEEK_STEP_SECONDS;
            break;

        case KEY_RIGHT:
        case '.':
            scrub_target += SEEK_STEP_SECONDS;
            break;

        case KEY_PGDN:
            scrub_target -= 30;
            break;

        case KEY_PGUP:
            scrub_target += 30;
            break;

        case KEY_HOME:
            scrub_target = 0;
            break;

        case KEY_END:
            scrub_target = maximum;
            break;

        default:
            return 1;
    }

    if (scrub_target < 0) {
        scrub_target = 0;
    }
    if (scrub_target > maximum) {
        scrub_target = maximum;
    }

    draw_progress_only();
    return 1;
}

static void handle_mouse_event(void) {
    if (help_visible || popup_mode != POPUP_NONE) {
        return;
    }

    int x = mouse_x - 1;
    int y = mouse_y - 1;

    if (x < 0 || y < 0 || x >= TERM_WIDTH || y >= TERM_HEIGHT) {
        return;
    }

    if (mouse_button == 64 || mouse_button == 65) {
        int direction = (mouse_button == 64) ? 1 : -1;

        if (y == 7 && x > LEFT_WIDTH) {
            scrub_active = 0;
            seek_relative(direction * SEEK_STEP_SECONDS);
            return;
        }

        if (y >= 10 && y <= TERM_HEIGHT - 4) {
            int rows = playlist_visible_rows();
            int max_offset = playlist.count - rows;
            if (max_offset < 0) {
                max_offset = 0;
            }

            int new_offset = playlist_offset - direction * 3;
            if (new_offset < 0) {
                new_offset = 0;
            }
            if (new_offset > max_offset) {
                new_offset = max_offset;
            }

            if (new_offset != playlist_offset) {
                playlist_offset = new_offset;
                playlist_manual_scroll = 1;
                draw_playlist_only();
            }
            return;
        }

        change_volume(direction * VOLUME_STEP);
        return;
    }

    if (!mouse_pressed || (mouse_button & 3) != 0) {
        return;
    }

    if (y == 7 && x > LEFT_WIDTH) {
        ensure_track_metadata(playlist.current);

        Track* track = &playlist.tracks[playlist.current];
        int duration = track->duration;
        if (duration <= 0) {
            return;
        }

        int bar_width = RIGHT_WIDTH - 24;
        if (bar_width < 10) {
            bar_width = 10;
        }
        if (bar_width > 60) {
            bar_width = 60;
        }

        int bar_start = LEFT_WIDTH + 3;
        if (x < bar_start || x >= bar_start + bar_width) {
            return;
        }

        int relative = x - bar_start;
        int target = (int)(((float)relative + 0.5f) / (float)bar_width * (float)duration);
        if (target >= duration) {
            target = duration - 1;
        }
        if (target < 0) {
            target = 0;
        }

        scrub_active = 0;
        seek_to(target);
        return;
    }

    if (y >= 10 && y <= TERM_HEIGHT - 4) {
        int index = playlist_offset + (y - 10);
        if (index >= 0 && index < playlist.count) {
            go_to_track(index);
        }
    }
}

static int read_key_with_timeout(int timeout_us) {
    struct timeval tv;
    fd_set fds;

    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    tv.tv_sec = timeout_us / 1000000;
    tv.tv_usec = timeout_us % 1000000;

    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) <= 0) {
        return -1;
    }

    unsigned char first = 0;
    if (read(STDIN_FILENO, &first, 1) != 1) {
        return -1;
    }

    if (first != '\033') {
        return first;
    }

    FD_ZERO(&fds);
    FD_SET(STDIN_FILENO, &fds);
    tv.tv_sec = 0;
    tv.tv_usec = (timeout_us > 0) ? 30000 : 3000;

    if (select(STDIN_FILENO + 1, &fds, NULL, NULL, &tv) <= 0) {
        return 27;
    }

    unsigned char seq[2];
    if (read(STDIN_FILENO, &seq[0], 1) != 1) {
        return 27;
    }
    if (seq[0] != '[') {
        return 27;
    }
    if (read(STDIN_FILENO, &seq[1], 1) != 1) {
        return 27;
    }

    if (seq[1] == '<') {
        char buffer[64];
        int length = 0;
        char tail = 0;

        while (length < (int)sizeof(buffer) - 1) {
            if (read(STDIN_FILENO, &tail, 1) != 1) {
                break;
            }
            if (tail == 'M' || tail == 'm') {
                buffer[length] = '\0';
                mouse_pressed = (tail == 'M');

                int button = 0;
                int column = 0;
                int row = 0;
                if (sscanf(buffer, "%d;%d;%d", &button, &column, &row) == 3) {
                    mouse_button = button;
                    mouse_x = column;
                    mouse_y = row;
                    return KEY_MOUSE_EVENT;
                }
                return -1;
            }
            buffer[length++] = tail;
        }
        return -1;
    }

    switch (seq[1]) {
        case 'A':
            return KEY_UP;
        case 'B':
            return KEY_DOWN;
        case 'C':
            return KEY_RIGHT;
        case 'D':
            return KEY_LEFT;
        case 'H':
            return KEY_HOME;
        case 'F':
            return KEY_END;
        default:
            break;
    }

    if (seq[1] >= '0' && seq[1] <= '9') {
        unsigned char tail = 0;
        if (read(STDIN_FILENO, &tail, 1) == 1 && tail == '~') {
            switch (seq[1]) {
                case '1':
                case '7':
                    return KEY_HOME;
                case '3':
                    return KEY_DELETE;
                case '4':
                case '8':
                    return KEY_END;
                case '5':
                    return KEY_PGUP;
                case '6':
                    return KEY_PGDN;
                default:
                    return -1;
            }
        }
    }

    return -1;
}

int read_key(void) {
    return read_key_with_timeout(50000);
}

static int read_key_available(void) {
    return read_key_with_timeout(0);
}

static void handle_action_key(int key) {
    switch (key) {
        case 'n':
            next_track();
            break;

        case 'p':
            prev_track();
            break;

        case '+':
        case '=':
            change_volume(FINE_VOLUME_STEP);
            break;

        case '-':
        case '_':
            change_volume(-FINE_VOLUME_STEP);
            break;

        case '<':
        case ',':
            seek_relative(-SEEK_STEP_SECONDS);
            break;

        case '>':
        case '.':
            seek_relative(SEEK_STEP_SECONDS);
            break;

        case '\t':
            if (!help_visible) {
                begin_scrub();
            }
            break;

        case ' ':
        case '\r':
        case '\n':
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

        case 'e':
        case 'E':
            open_sound_popup();
            break;

        case 'i':
        case 'I':
            open_metadata_popup();
            break;

        case 's':
        case 'S':
            toggle_shuffle();
            break;

        case 'v':
        case 'V':
            toggle_visualizer();
            break;

        case 't':
        case 'T':
            gradient_enabled = !gradient_enabled;
            draw_interface();
            break;

        case '?':
        case 'h':
            scrub_active = 0;
            help_visible = !help_visible;
            draw_interface();
            break;

        case KEY_HOME:
        case 'g':
            go_to_track(0);
            break;

        case KEY_END:
        case 'G':
            go_to_track(playlist.count - 1);
            break;

        case 'r':
            update_terminal_size();
            draw_interface();
            break;

        case 'q':
        case 'Q':
            audio_thread_running = 0;
            playlist.playing = 0;
            stop_playback();
            break;

        default:
            break;
    }
}

void handle_input(void) {
    if (popup_mode != POPUP_NONE) {
        int key = read_key();
        if (key >= 0) {
            handle_popup_key(key);
        }
        return;
    }

    if (scrub_active) {
        int key = read_key();
        if (key >= 0) {
            handle_scrub_key(key);
        }
        return;
    }

    int nav_steps = 0;
    int volume_delta = 0;
    int processed = 0;
    int key;

    while (processed < 64 && (key = read_key_available()) >= 0) {
        processed++;

        if (key == KEY_MOUSE_EVENT) {
            if (nav_steps != 0) {
                move_track_cursor(nav_steps);
                nav_steps = 0;
            }
            if (volume_delta != 0) {
                change_volume(volume_delta);
                volume_delta = 0;
            }
            handle_mouse_event();
            continue;
        }

        switch (key) {
            case KEY_LEFT:
                nav_steps--;
                continue;

            case KEY_RIGHT:
                nav_steps++;
                continue;

            case KEY_UP:
                volume_delta += VOLUME_STEP;
                continue;

            case KEY_DOWN:
                volume_delta -= VOLUME_STEP;
                continue;

            case KEY_PGUP:
                volume_delta += VOLUME_STEP * 2;
                continue;

            case KEY_PGDN:
                volume_delta -= VOLUME_STEP * 2;
                continue;

            default:
                break;
        }

        if (nav_steps != 0) {
            move_track_cursor(nav_steps);
            nav_steps = 0;
        }
        if (volume_delta != 0) {
            change_volume(volume_delta);
            volume_delta = 0;
        }

        handle_action_key(key);

        if (popup_mode != POPUP_NONE || scrub_active || !audio_thread_running) {
            break;
        }
    }

    if (nav_steps != 0) {
        move_track_cursor(nav_steps);
    }
    if (volume_delta != 0) {
        change_volume(volume_delta);
    }
}

void msleep(int milliseconds) {
    struct timespec ts;
    ts.tv_sec = milliseconds / 1000;
    ts.tv_nsec = (long)(milliseconds % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

void enable_raw_mode(void) {
    struct termios raw;
    tcgetattr(STDIN_FILENO, &original_termios);
    raw = original_termios;
    raw.c_lflag &= ~(ECHO | ICANON);
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
    printf("\033[?25l\033[?1000h\033[?1006h");
    fflush(stdout);
}

void disable_raw_mode(void) {
    printf("\033[?1000l\033[?1006l\033[0m\033[?25h");
    fflush(stdout);
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &original_termios);
}
