#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#include "ansi_converter.h"

#include <math.h>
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
    img.data = stbi_load(filename, &img.width, &img.height, &img.channels, 0);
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

ColorRGB converter_find_accent_color(ConverterImage* img) {
    ColorRGB accent = {0};
    if (!img->data || img->width == 0 || img->height == 0) {
        return accent;
    }

    float max_saturation = 0.0f;
    int total_pixels = img->width * img->height;

    for (int i = 0; i < total_pixels * img->channels; i += img->channels) {
        unsigned char r = img->data[i];
        unsigned char g = img->data[i + 1];
        unsigned char b = img->data[i + 2];

        unsigned char max = (r > g) ? ((r > b) ? r : b) : ((g > b) ? g : b);
        unsigned char min = (r < g) ? ((r < b) ? r : b) : ((g < b) ? g : b);

        if (max == 0) {
            continue;
        }

        float saturation = (float)(max - min) / max;

        if (saturation > max_saturation && saturation > 0.3f) {
            max_saturation = saturation;
            accent.r = r;
            accent.g = g;
            accent.b = b;
        }
    }

    if (max_saturation < 0.3f) {
        unsigned long long sum_r = 0, sum_g = 0, sum_b = 0;

        for (int i = 0; i < total_pixels * img->channels; i += img->channels) {
            sum_r += img->data[i];
            sum_g += img->data[i + 1];
            sum_b += img->data[i + 2];
        }

        accent.r = sum_r / total_pixels;
        accent.g = sum_g / total_pixels;
        accent.b = sum_b / total_pixels;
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

static void calculate_output_dimensions(ConverterConfig* cfg,
                                        ConverterImage* img,
                                        int* out_width,
                                        int* out_height) {
    int term_width, term_height;
    get_terminal_size(&term_width, &term_height);

    float aspect_ratio = (float)img->width / img->height;

    *out_width = term_width;
    *out_height = term_height;

    if (cfg->use_custom_width) {
        *out_width = cfg->target_width;

        if (!cfg->use_custom_height) {
            *out_height = (int)(*out_width / aspect_ratio / 2);
        }
    }

    if (cfg->use_custom_height) {
        *out_height = cfg->target_height;

        if (!cfg->use_custom_width) {
            *out_width = (int)(*out_height * aspect_ratio * 2);
        }
    }

    if (cfg->use_custom_width && cfg->use_custom_height) {
        *out_width = cfg->target_width;
        *out_height = cfg->target_height;
    }

    int max_term_height = term_height;
    if (cfg->show_accent) {
        max_term_height -= 3;
    }

    if (!cfg->use_custom_width && *out_width > term_width) {
        *out_width = term_width;
    }

    if (!cfg->use_custom_height && *out_height > max_term_height) {
        *out_height = max_term_height;

        if (!cfg->use_custom_width) {
            *out_width = (int)(*out_height * aspect_ratio * 2);
            if (*out_width > term_width) {
                *out_width = term_width;
            }
        }
    }

    if (*out_width < 10) {
        *out_width = 10;
    }
    if (*out_height < 5) {
        *out_height = 5;
    }

    if (*out_height < 2) {
        *out_height = 2;
    }
}

static int safe_snprintf(char* str, size_t size, const char* format, ...) {
    va_list args;
    va_start(args, format);
    int result = vsnprintf(str, size, format, args);
    va_end(args);

    if (result < 0 || (size_t)result >= size) {
        return -1;
    }
    return result;
}

static void render_blocks_to_buffer(ConverterImage* img,
                                    ConverterConfig* cfg,
                                    int out_width,
                                    int out_height,
                                    char** buffer,
                                    int* buffer_len) {
    float scale_x = (float)img->width / out_width;
    float scale_y = (float)img->height / (out_height * 2);

    *buffer_len = 0;
    int capacity = out_width * out_height * 40 + 1000;
    *buffer = malloc(capacity);
    if (!*buffer) {
        return;
    }

    for (int y = 0; y < out_height; y++) {
        for (int x = 0; x < out_width; x++) {
            int src_x = (int)(x * scale_x);
            int src_y_top = (int)(y * 2 * scale_y);
            int src_y_bottom = (int)((y * 2 + 1) * scale_y);

            if (src_x >= img->width) {
                src_x = img->width - 1;
            }
            if (src_y_top >= img->height) {
                src_y_top = img->height - 1;
            }
            if (src_y_bottom >= img->height) {
                src_y_bottom = img->height - 1;
            }

            unsigned char r_top = get_pixel(img, src_x, src_y_top, 0);
            unsigned char g_top = get_pixel(img, src_x, src_y_top, 1);
            unsigned char b_top = get_pixel(img, src_x, src_y_top, 2);

            unsigned char r_bottom = get_pixel(img, src_x, src_y_bottom, 0);
            unsigned char g_bottom = get_pixel(img, src_x, src_y_bottom, 1);
            unsigned char b_bottom = get_pixel(img, src_x, src_y_bottom, 2);

            if (cfg->use_color) {
                int written = safe_snprintf(*buffer + *buffer_len,
                                            capacity - *buffer_len,
                                            "\033[48;2;%d;%d;%dm\033[38;2;%d;%d;%dm▄\033[0m",
                                            r_top,
                                            g_top,
                                            b_top,
                                            r_bottom,
                                            g_bottom,
                                            b_bottom);
                if (written < 0) {
                    break;
                }
                *buffer_len += written;
            } else {
                float lum_top = calculate_luminance(r_top, g_top, b_top);
                float lum_bottom = calculate_luminance(r_bottom, g_bottom, b_bottom);

                const char* block_chars = " ░▒▓█";
                int char_idx;

                float avg_lum = (lum_top + lum_bottom) / 2.0f;

                if (avg_lum > 220) {
                    char_idx = 0;
                } else if (avg_lum > 170) {
                    char_idx = 1;
                } else if (avg_lum > 120) {
                    char_idx = 2;
                } else if (avg_lum > 70) {
                    char_idx = 3;
                } else {
                    char_idx = 4;
                }

                int written =
                    safe_snprintf(*buffer + *buffer_len, capacity - *buffer_len, "%c", block_chars[char_idx]);
                if (written < 0) {
                    break;
                }
                *buffer_len += written;
            }
        }
        if (*buffer_len + 2 < capacity) {
            if (y < out_height - 1) {
                (*buffer)[(*buffer_len)++] = '\n';
            }
            (*buffer)[*buffer_len] = '\0';
        }
    }
}

static void render_ascii_to_buffer(ConverterImage* img,
                                   ConverterConfig* cfg,
                                   int out_width,
                                   int out_height,
                                   char** buffer,
                                   int* buffer_len) {
    float scale_x = (float)img->width / out_width;
    float scale_y = (float)img->height / out_height;

    *buffer_len = 0;
    int capacity = out_width * out_height * 40 + 1000;
    *buffer = malloc(capacity);
    if (!*buffer) {
        return;
    }

    for (int y = 0; y < out_height; y++) {
        for (int x = 0; x < out_width; x++) {
            int src_x = (int)(x * scale_x);
            int src_y = (int)(y * scale_y);

            if (src_x >= img->width) {
                src_x = img->width - 1;
            }
            if (src_y >= img->height) {
                src_y = img->height - 1;
            }

            unsigned char r = get_pixel(img, src_x, src_y, 0);
            unsigned char g = get_pixel(img, src_x, src_y, 1);
            unsigned char b = get_pixel(img, src_x, src_y, 2);

            float lum = calculate_luminance(r, g, b);
            char ch = get_ascii_char(lum);

            if (cfg->use_color) {
                int written = safe_snprintf(*buffer + *buffer_len,
                                            capacity - *buffer_len,
                                            "\033[38;2;%d;%d;%dm%c\033[0m",
                                            r,
                                            g,
                                            b,
                                            ch);
                if (written < 0) {
                    break;
                }
                *buffer_len += written;
            } else {
                int written = safe_snprintf(*buffer + *buffer_len, capacity - *buffer_len, "%c", ch);
                if (written < 0) {
                    break;
                }
                *buffer_len += written;
            }
        }
        if (*buffer_len + 2 < capacity) {
            if (y < out_height - 1) {
                (*buffer)[(*buffer_len)++] = '\n';
            }
            (*buffer)[*buffer_len] = '\0';
        }
    }
}

ConverterResult converter_render_image(ConverterImage* img, ConverterConfig* cfg) {
    ConverterResult result = {0};

    if (!img->data) {
        strcpy(result.error_message, "Изображение не загружено");
        return result;
    }

    if (img->channels < 3) {
        strcpy(result.error_message, "Изображение должно быть RGB или RGBA");
        return result;
    }

    result.accent_color = converter_find_accent_color(img);

    int out_width, out_height;
    calculate_output_dimensions(cfg, img, &out_width, &out_height);

    result.output_width = out_width;
    result.output_height = out_height;

    char* buffer = NULL;
    int buffer_len = 0;

    switch (cfg->mode) {
        case CONVERTER_MODE_BLOCKS:
            render_blocks_to_buffer(img, cfg, out_width, out_height, &buffer, &buffer_len);
            break;
        case CONVERTER_MODE_ASCII:
            render_ascii_to_buffer(img, cfg, out_width, out_height, &buffer, &buffer_len);
            break;
    }

    if (buffer && buffer_len > 0 && buffer_len < MAX_ANSI_BUFFER - 1) {
        buffer[buffer_len] = '\0';
        result.ansi_output = buffer;
        result.success = 1;
    } else {
        if (buffer) {
            free(buffer);
        }
        strcpy(result.error_message, "Ошибка рендеринга: буфер переполнен");
        result.success = 0;
    }

    return result;
}

void converter_free_result(ConverterResult* result) {
    if (result->ansi_output) {
        free(result->ansi_output);
        result->ansi_output = NULL;
    }
    memset(result, 0, sizeof(ConverterResult));
}
