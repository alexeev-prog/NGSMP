#ifndef ANSI_CONVERTER_H
#define ANSI_CONVERTER_H

#include <stdio.h>

typedef enum
{
    CONVERTER_MODE_BLOCKS,
    CONVERTER_MODE_ASCII
} ConverterMode;

typedef struct {
    unsigned char r, g, b;
} ColorRGB;

typedef struct {
    int width;
    int height;
    int channels;
    unsigned char* data;
} ConverterImage;

typedef struct {
    ConverterMode mode;
    int use_color;
    int show_accent;
    int braille_dither;
    int target_width;
    int target_height;
    int use_custom_width;
    int use_custom_height;
} ConverterConfig;

typedef struct {
    ColorRGB accent_color;
    char* ansi_output;
    int output_width;
    int output_height;
    int success;
    char error_message[256];
} ConverterResult;

void converter_init_terminal(void);
ConverterImage converter_load_image(const char* filename);
void converter_free_image(ConverterImage* img);
ColorRGB converter_find_accent_color(ConverterImage* img);
ConverterResult converter_render_image(ConverterImage* img, ConverterConfig* cfg);
void converter_free_result(ConverterResult* result);

#endif
