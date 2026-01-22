#ifndef FILE_UTILS_H
#define FILE_UTILS_H

#include "ansi_converter.h"

int check_tiv_available();
char* find_cover_image(const char* directory);
char* render_image_to_ansi(const char* image_path, ConverterMode mode);
int count_visible_chars(const char* str);

#endif
