#ifndef FILE_UTILS_H
#define FILE_UTILS_H

#include <time.h>

#include "ansi_converter.h"

typedef struct {
    char cover_path[512];
    char* ansi_art;
    unsigned char accent_r;
    unsigned char accent_g;
    unsigned char accent_b;
    time_t last_used;
} CoverCacheEntry;

int check_tiv_available();
char* find_cover_image(const char* directory);
char* render_image_to_ansi(const char* image_path, ConverterMode mode);
int count_visible_chars(const char* str);
void init_cover_cache();
void cleanup_cover_cache();
char* get_cached_cover(
    const char* cover_path, ConverterMode mode, unsigned char* r, unsigned char* g, unsigned char* b);

#endif
