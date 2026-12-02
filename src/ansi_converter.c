#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include "ansi_converter.h"

#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "stb_image.h"

#ifdef _WIN32
#    include <windows.h>
#    define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#else
#    include <sys/ioctl.h>
#    include <unistd.h>
#endif

static const char ascii_gradient[] = " .:-=+*#%@";
static const int ascii_gradient_len = 10;
static float render_gain = 1.0f;

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} TextBuffer;

void converter_init_terminal(void) {
#ifdef _WIN32
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD dwMode = 0;
    GetConsoleMode(hOut, &dwMode);
    dwMode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
    SetConsoleMode(hOut, dwMode);
#endif
}

static void get_terminal_size(int* width, int* height) {
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi);
    *width = csbi.srWindow.Right - csbi.srWindow.Left + 1;
    *height = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
#else
    struct winsize w;
    ioctl(STDOUT_FILENO, TIOCGWINSZ, &w);
    *width = w.ws_col;
    *height = w.ws_row;
#endif

    if (*width < 40) {
        *width = 80;
    }
    if (*height < 20) {
        *height = 24;
    }
}

ConverterImage converter_load_image(const char* filename) {
    ConverterImage img = {0};
    img.data = stbi_load(filename, &img.width, &img.height, &img.channels, 4);
    if (img.data != NULL) {
        img.channels = 4;
    }
    return img;
}

void converter_free_image(ConverterImage* img) {
    if (img->data) {
        stbi_image_free(img->data);
        img->data = NULL;
    }
}

static float calculate_luminance(unsigned char r, unsigned char g, unsigned char b) {
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

static void rgb_to_hsv(float r, float g, float b, float* h, float* s, float* v) {
    float max = fmaxf(fmaxf(r, g), b);
    float min = fminf(fminf(r, g), b);
    float delta = max - min;

    *v = max;
    *s = max > 0.0001f ? delta / max : 0.0f;

    if (delta < 0.0001f) {
        *h = 0.0f;
        return;
    }

    if (max == r) {
        *h = fmodf((g - b) / delta, 6.0f);
    } else if (max == g) {
        *h = (b - r) / delta + 2.0f;
    } else {
        *h = (r - g) / delta + 4.0f;
    }

    *h /= 6.0f;
    if (*h < 0.0f) {
        *h += 1.0f;
    }
}

ColorRGB converter_find_accent_color(ConverterImage* img) {
    ColorRGB accent = {0};
    if (img->data == NULL || img->width == 0 || img->height == 0) {
        return accent;
    }

    enum
    {
        HUE_BUCKETS = 36
    };

    double bucket_weight[HUE_BUCKETS];
    double bucket_r[HUE_BUCKETS];
    double bucket_g[HUE_BUCKETS];
    double bucket_b[HUE_BUCKETS];

    memset(bucket_weight, 0, sizeof(bucket_weight));
    memset(bucket_r, 0, sizeof(bucket_r));
    memset(bucket_g, 0, sizeof(bucket_g));
    memset(bucket_b, 0, sizeof(bucket_b));

    long total_pixels = (long)img->width * img->height;
    int step = (int)sqrt((double)total_pixels / 4096.0);
    if (step < 1) {
        step = 1;
    }

    double fallback_r = 0.0;
    double fallback_g = 0.0;
    double fallback_b = 0.0;
    long fallback_count = 0;

    for (int y = 0; y < img->height; y += step) {
        for (int x = 0; x < img->width; x += step) {
            long index = ((long)y * img->width + x) * img->channels;
            unsigned char r = img->data[index];
            unsigned char g = img->data[index + 1];
            unsigned char b = img->data[index + 2];
            unsigned char a = img->data[index + 3];

            if (a < 128) {
                continue;
            }

            fallback_r += r;
            fallback_g += g;
            fallback_b += b;
            fallback_count++;

            float rf = r / 255.0f;
            float gf = g / 255.0f;
            float bf = b / 255.0f;
            float h, s, v;
            rgb_to_hsv(rf, gf, bf, &h, &s, &v);

            if (v < 0.06f || v > 0.97f || s < 0.16f) {
                continue;
            }

            int bucket = (int)(h * HUE_BUCKETS);
            if (bucket < 0) {
                bucket = 0;
            }
            if (bucket >= HUE_BUCKETS) {
                bucket = HUE_BUCKETS - 1;
            }

            double weight = (double)s * (0.4 + v);
            bucket_weight[bucket] += weight;
            bucket_r[bucket] += r * weight;
            bucket_g[bucket] += g * weight;
            bucket_b[bucket] += b * weight;
        }
    }

    int best_bucket = -1;
    double best_weight = 0.0;

    for (int i = 0; i < HUE_BUCKETS; i++) {
        if (bucket_weight[i] > best_weight) {
            best_weight = bucket_weight[i];
            best_bucket = i;
        }
    }

    if (best_bucket >= 0 && best_weight > 0.0) {
        accent.r = (unsigned char)(bucket_r[best_bucket] / best_weight);
        accent.g = (unsigned char)(bucket_g[best_bucket] / best_weight);
        accent.b = (unsigned char)(bucket_b[best_bucket] / best_weight);
        return accent;
    }

    if (fallback_count > 0) {
        accent.r = (unsigned char)(fallback_r / fallback_count);
        accent.g = (unsigned char)(fallback_g / fallback_count);
        accent.b = (unsigned char)(fallback_b / fallback_count);
    }

    return accent;
}

static char get_ascii_char(float luminance) {
    int idx = (int)(luminance * (ascii_gradient_len - 1) / 255.0f);
    idx = idx < 0 ? 0 : (idx >= ascii_gradient_len ? ascii_gradient_len - 1 : idx);
    return ascii_gradient[idx];
}

static unsigned char get_pixel(ConverterImage* img, int x, int y, int channel) {
    if (x < 0 || x >= img->width || y < 0 || y >= img->height) {
        return 0;
    }
    int idx = (y * img->width + x) * img->channels + channel;
    return img->data[idx];
}

static void sample_box(ConverterImage* img,
                       float x0,
                       float y0,
                       float x1,
                       float y1,
                       unsigned char* out_r,
                       unsigned char* out_g,
                       unsigned char* out_b) {
    int left = (int)floorf(x0);
    int top = (int)floorf(y0);
    int right = (int)ceilf(x1) - 1;
    int bottom = (int)ceilf(y1) - 1;

    if (left < 0) {
        left = 0;
    }
    if (top < 0) {
        top = 0;
    }
    if (right >= img->width) {
        right = img->width - 1;
    }
    if (bottom >= img->height) {
        bottom = img->height - 1;
    }
    if (right < left) {
        right = left;
    }
    if (bottom < top) {
        bottom = top;
    }

    int steps_x = right - left + 1;
    int steps_y = bottom - top + 1;
    if (steps_x > 4) {
        steps_x = 4;
    }
    if (steps_y > 4) {
        steps_y = 4;
    }

    long sum_r = 0;
    long sum_g = 0;
    long sum_b = 0;
    long samples = 0;

    for (int sy = 0; sy < steps_y; sy++) {
        int py = (steps_y == 1) ? top : top + (bottom - top) * sy / (steps_y - 1);
        for (int sx = 0; sx < steps_x; sx++) {
            int px = (steps_x == 1) ? left : left + (right - left) * sx / (steps_x - 1);

            sum_r += get_pixel(img, px, py, 0);
            sum_g += get_pixel(img, px, py, 1);
            sum_b += get_pixel(img, px, py, 2);
            samples++;
        }
    }

    if (samples == 0) {
        *out_r = 0;
        *out_g = 0;
        *out_b = 0;
        return;
    }

    double average_r = (double)sum_r / (double)samples * (double)render_gain;
    double average_g = (double)sum_g / (double)samples * (double)render_gain;
    double average_b = (double)sum_b / (double)samples * (double)render_gain;

    if (average_r > 255.0) {
        average_r = 255.0;
    }
    if (average_g > 255.0) {
        average_g = 255.0;
    }
    if (average_b > 255.0) {
        average_b = 255.0;
    }

    *out_r = (unsigned char)average_r;
    *out_g = (unsigned char)average_g;
    *out_b = (unsigned char)average_b;
}

static void calculate_output_dimensions(ConverterConfig* cfg,
                                        ConverterImage* img,
                                        int* out_width,
                                        int* out_height) {
    int term_width, term_height;
    get_terminal_size(&term_width, &term_height);

    *out_width = cfg->use_custom_width ? cfg->target_width : term_width;
    *out_height = cfg->use_custom_height ? cfg->target_height : term_height;

    if (!cfg->use_custom_width && !cfg->use_custom_height) {
        float aspect = (float)img->width / (float)img->height;
        *out_height = term_height;
        *out_width = (int)(*out_height * aspect * 2.0f);
        if (*out_width > term_width) {
            *out_width = term_width;
            *out_height = (int)((float)*out_width / aspect / 2.0f);
        }
    }

    if (*out_width > term_width) {
        *out_width = term_width;
    }
    if (*out_height > term_height) {
        *out_height = term_height;
    }

    if (*out_width < 8) {
        *out_width = 8;
    }
    if (*out_height < 4) {
        *out_height = 4;
    }
}

static int text_appendf(TextBuffer* tb, const char* format, ...) {
    if (tb->len + 1 >= tb->cap) {
        return -1;
    }

    va_list args;
    va_start(args, format);
    int written = vsnprintf(tb->data + tb->len, tb->cap - tb->len, format, args);
    va_end(args);

    if (written < 0 || (size_t)written >= tb->cap - tb->len) {
        return -1;
    }

    tb->len += (size_t)written;
    return 0;
}

static void compute_source_crop(
    ConverterImage* img, int out_width, int out_height, float* cx, float* cy, float* cw, float* ch) {
    float target_aspect = (float)out_width / (float)(out_height * 2);
    float image_aspect = (float)img->width / (float)img->height;

    if (image_aspect > target_aspect) {
        *ch = (float)img->height;
        *cw = (float)img->height * target_aspect;
        *cx = ((float)img->width - *cw) * 0.5f;
        *cy = 0.0f;
    } else {
        *cw = (float)img->width;
        *ch = (float)img->width / target_aspect;
        *cx = 0.0f;
        *cy = ((float)img->height - *ch) * 0.5f;
    }
}

static int render_blocks(
    ConverterImage* img, ConverterConfig* cfg, int out_width, int out_height, TextBuffer* tb) {
    float crop_x, crop_y, crop_w, crop_h;
    compute_source_crop(img, out_width, out_height, &crop_x, &crop_y, &crop_w, &crop_h);

    float cell_w = crop_w / (float)out_width;
    float cell_h = crop_h / (float)(out_height * 2);

    for (int y = 0; y < out_height; y++) {
        for (int x = 0; x < out_width; x++) {
            float x0 = crop_x + x * cell_w;
            float x1 = x0 + cell_w;
            float top0 = crop_y + (y * 2) * cell_h;
            float top1 = top0 + cell_h;
            float bottom0 = top1;
            float bottom1 = bottom0 + cell_h;

            unsigned char rt, gt, bt;
            unsigned char rb, gb, bb;
            sample_box(img, x0, top0, x1, top1, &rt, &gt, &bt);
            sample_box(img, x0, bottom0, x1, bottom1, &rb, &gb, &bb);

            if (cfg->use_color) {
                if (text_appendf(tb, "\033[48;2;%d;%d;%dm\033[38;2;%d;%d;%dm▄\033[0m", rb, gb, bb, rt, gt, bt)
                    < 0)
                {
                    return -1;
                }
            } else {
                float lum = calculate_luminance((rt + rb) / 2, (gt + gb) / 2, (bt + bb) / 2);
                const char* ramp = " .:-=+*#%@";
                int idx = (int)(lum * 9.0f / 255.0f);
                if (idx < 0) {
                    idx = 0;
                }
                if (idx > 9) {
                    idx = 9;
                }
                if (text_appendf(tb, "%c", ramp[idx]) < 0) {
                    return -1;
                }
            }
        }

        if (y < out_height - 1) {
            if (text_appendf(tb, "\n") < 0) {
                return -1;
            }
        }
    }

    return 0;
}

static int render_ascii(
    ConverterImage* img, ConverterConfig* cfg, int out_width, int out_height, TextBuffer* tb) {
    float crop_x, crop_y, crop_w, crop_h;
    compute_source_crop(img, out_width, out_height, &crop_x, &crop_y, &crop_w, &crop_h);

    float cell_w = crop_w / (float)out_width;
    float cell_h = crop_h / (float)out_height;

    for (int y = 0; y < out_height; y++) {
        for (int x = 0; x < out_width; x++) {
            float x0 = crop_x + x * cell_w;
            float x1 = x0 + cell_w;
            float y0 = crop_y + y * cell_h;
            float y1 = y0 + cell_h;

            unsigned char r, g, b;
            sample_box(img, x0, y0, x1, y1, &r, &g, &b);

            float lum = calculate_luminance(r, g, b);
            char ch = get_ascii_char(lum);

            if (cfg->use_color) {
                if (text_appendf(tb, "\033[38;2;%d;%d;%dm%c\033[0m", r, g, b, ch) < 0) {
                    return -1;
                }
            } else {
                if (text_appendf(tb, "%c", ch) < 0) {
                    return -1;
                }
            }
        }

        if (y < out_height - 1) {
            if (text_appendf(tb, "\n") < 0) {
                return -1;
            }
        }
    }

    return 0;
}

static void compute_render_gain(ConverterImage* img) {
    render_gain = 1.0f;

    long total = (long)img->width * img->height;
    if (total <= 0) {
        return;
    }

    int step = (int)sqrt((double)total / 2048.0);
    if (step < 1) {
        step = 1;
    }

    double sum = 0.0;
    long count = 0;

    for (int y = 0; y < img->height; y += step) {
        for (int x = 0; x < img->width; x += step) {
            long index = ((long)y * img->width + x) * img->channels;
            if (img->channels >= 4 && img->data[index + 3] < 128) {
                continue;
            }

            sum += 0.2126 * img->data[index] + 0.7152 * img->data[index + 1] + 0.0722 * img->data[index + 2];
            count++;
        }
    }

    if (count == 0) {
        return;
    }

    double average = sum / (double)count;
    if (average > 1.0 && average < 85.0) {
        render_gain = (float)(85.0 / average);
        if (render_gain > 1.45f) {
            render_gain = 1.45f;
        }
    }
}

ConverterResult converter_render_image(ConverterImage* img, ConverterConfig* cfg) {
    ConverterResult result = {0};

    if (img->data == NULL) {
        snprintf(result.error_message, sizeof(result.error_message), "Изображение не загружено");
        return result;
    }

    if (img->channels < 3) {
        snprintf(result.error_message, sizeof(result.error_message), "Изображение должно быть RGB или RGBA");
        return result;
    }

    result.accent_color = converter_find_accent_color(img);
    compute_render_gain(img);

    int out_width = 0;
    int out_height = 0;
    calculate_output_dimensions(cfg, img, &out_width, &out_height);

    result.output_width = out_width;
    result.output_height = out_height;

    size_t capacity = (size_t)out_width * (size_t)out_height * 64 + 4096;
    if (capacity > MAX_ANSI_BUFFER) {
        capacity = MAX_ANSI_BUFFER;
    }

    TextBuffer tb;
    tb.data = malloc(capacity);
    tb.len = 0;
    tb.cap = capacity;

    if (tb.data == NULL) {
        snprintf(result.error_message, sizeof(result.error_message), "Недостаточно памяти");
        return result;
    }
    tb.data[0] = '\0';

    int status;
    switch (cfg->mode) {
        case CONVERTER_MODE_ASCII:
            status = render_ascii(img, cfg, out_width, out_height, &tb);
            break;
        case CONVERTER_MODE_BLOCKS:
        default:
            status = render_blocks(img, cfg, out_width, out_height, &tb);
            break;
    }

    if (status != 0) {
        free(tb.data);
        snprintf(result.error_message, sizeof(result.error_message), "Буфер рендеринга переполнен");
        return result;
    }

    result.ansi_output = tb.data;
    result.success = 1;
    return result;
}

void converter_free_result(ConverterResult* result) {
    if (result->ansi_output) {
        free(result->ansi_output);
        result->ansi_output = NULL;
    }
    memset(result, 0, sizeof(ConverterResult));
}
