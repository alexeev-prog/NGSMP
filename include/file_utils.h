#ifndef FILE_UTILS_H
#define FILE_UTILS_H

#include <time.h>

#include "ansi_converter.h"

#define COVER_PATH_MAX 512
#define COVER_CACHE_ENTRIES 8
#define ACCENT_CACHE_ENTRIES 16

typedef struct {
    char path[COVER_PATH_MAX];
    int mode;
    int width;
    int height;
    char* art;
    unsigned char r;
    unsigned char g;
    unsigned char b;
    time_t last_used;
    int used;
} CoverCacheEntry;

typedef struct {
    char path[COVER_PATH_MAX];
    unsigned char r;
    unsigned char g;
    unsigned char b;
    time_t last_used;
    int used;
} AccentCacheEntry;

int check_tiv_available();
int is_supported_image_file(const char* path);
char* find_cover_image(const char* directory);
char* render_image_to_ansi(const char* image_path, ConverterMode mode);
char* render_image_to_ansi_sized(
    const char* image_path, ConverterMode mode, int width, int height);
char* get_cached_cover(const char* cover_path,
                       ConverterMode mode,
                       int width,
                       int height,
                       unsigned char* r,
                       unsigned char* g,
                       unsigned char* b);
int get_cover_accent(const char* cover_path, unsigned char* r, unsigned char* g, unsigned char* b);
int count_visible_chars(const char* str);
void init_cover_cache();
void cleanup_cover_cache();

#endif
