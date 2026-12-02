#include "../include/file_utils.h"

#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "../include/ansi_converter.h"
#include "../include/config.h"

static CoverCacheEntry cover_cache[COVER_CACHE_ENTRIES];
static AccentCacheEntry accent_cache[ACCENT_CACHE_ENTRIES];
static pthread_mutex_t cover_mutex = PTHREAD_MUTEX_INITIALIZER;

static const char* const cover_names[] = {"cover", "album", "folder", "front", "art", "artwork", NULL};

static const char* const image_extensions[] = {
    ".jpg", ".jpeg", ".png", ".webp", ".bmp", ".gif", ".JPG", ".JPEG", ".PNG", ".WEBP", ".BMP", ".GIF", NULL};

int is_supported_image_file(const char* path) {
    if (path == NULL || path[0] == '\0') {
        return 0;
    }

    FILE* file = fopen(path, "rb");
    if (file == NULL) {
        return 0;
    }

    unsigned char header[12];
    size_t length = fread(header, 1, sizeof(header), file);
    fclose(file);

    if (length < 4) {
        return 0;
    }

    if (header[0] == 0xFF && header[1] == 0xD8 && header[2] == 0xFF) {
        return 1;
    }
    if (length >= 8 && header[0] == 0x89 && header[1] == 'P' && header[2] == 'N' && header[3] == 'G') {
        return 1;
    }
    if (header[0] == 'G' && header[1] == 'I' && header[2] == 'F' && header[3] == '8') {
        return 1;
    }
    if (header[0] == 'B' && header[1] == 'M') {
        return 1;
    }
    if (length >= 12 && memcmp(header, "RIFF", 4) == 0 && memcmp(header + 8, "WEBP", 4) == 0) {
        return 1;
    }

    return 0;
}

int check_tiv_available() {
    return 0;
}

void init_cover_cache() {
    pthread_mutex_lock(&cover_mutex);
    memset(cover_cache, 0, sizeof(cover_cache));
    memset(accent_cache, 0, sizeof(accent_cache));
    pthread_mutex_unlock(&cover_mutex);
}

void cleanup_cover_cache() {
    pthread_mutex_lock(&cover_mutex);

    for (int i = 0; i < COVER_CACHE_ENTRIES; i++) {
        free(cover_cache[i].art);
        cover_cache[i].art = NULL;
        cover_cache[i].used = 0;
    }
    memset(accent_cache, 0, sizeof(accent_cache));

    pthread_mutex_unlock(&cover_mutex);
}

static int is_image_extension(const char* ext) {
    if (ext == NULL) {
        return 0;
    }
    for (int i = 0; image_extensions[i] != NULL; i++) {
        if (strcasecmp(ext, image_extensions[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int base_name_matches(const char* filename) {
    char base[256];
    snprintf(base, sizeof(base), "%s", filename);

    char* dot = strrchr(base, '.');
    if (dot != NULL) {
        *dot = '\0';
    }

    for (int i = 0; cover_names[i] != NULL; i++) {
        if (strcasecmp(base, cover_names[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

char* find_cover_image(const char* directory) {
    static char cover_path[COVER_PATH_MAX];

    if (directory == NULL) {
        return NULL;
    }

    for (int name_index = 0; cover_names[name_index] != NULL; name_index++) {
        for (int ext_index = 0; image_extensions[ext_index] != NULL; ext_index++) {
            int written = snprintf(cover_path,
                                   sizeof(cover_path),
                                   "%s/%s%s",
                                   directory,
                                   cover_names[name_index],
                                   image_extensions[ext_index]);
            if (written > 0 && (size_t)written < sizeof(cover_path) && access(cover_path, F_OK) == 0) {
                return cover_path;
            }
        }
    }

    DIR* dir = opendir(directory);
    if (dir == NULL) {
        return NULL;
    }

    struct dirent* entry;
    int have_named = 0;

    while ((entry = readdir(dir)) != NULL) {
        const char* ext = strrchr(entry->d_name, '.');
        if (!is_image_extension(ext)) {
            continue;
        }
        if (base_name_matches(entry->d_name)) {
            snprintf(cover_path, sizeof(cover_path), "%s/%s", directory, entry->d_name);
            have_named = 1;
            break;
        }
    }

    if (!have_named) {
        rewinddir(dir);
        while ((entry = readdir(dir)) != NULL) {
            const char* ext = strrchr(entry->d_name, '.');
            if (!is_image_extension(ext)) {
                continue;
            }
            snprintf(cover_path, sizeof(cover_path), "%s/%s", directory, entry->d_name);
            have_named = 1;
            break;
        }
    }

    closedir(dir);
    return have_named ? cover_path : NULL;
}

int count_visible_chars(const char* str) {
    if (str == NULL) {
        return 0;
    }

    int count = 0;
    const unsigned char* cursor = (const unsigned char*)str;

    while (*cursor != '\0') {
        if (*cursor == '\033') {
            cursor++;
            if (*cursor == '[') {
                cursor++;
                while (*cursor != '\0' && !(*cursor >= '@' && *cursor <= '~')) {
                    cursor++;
                }
                if (*cursor != '\0') {
                    cursor++;
                }
            }
            continue;
        }

        if ((*cursor & 0xC0) != 0x80) {
            count++;
        }
        cursor++;
    }

    return count;
}

static char* render_uncached(const char* cover_path,
                             ConverterMode mode,
                             int width,
                             int height,
                             unsigned char* out_r,
                             unsigned char* out_g,
                             unsigned char* out_b) {
    ConverterImage image = converter_load_image(cover_path);
    if (image.data == NULL) {
        return NULL;
    }

    ConverterConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.mode = mode;
    cfg.use_color = 1;
    cfg.show_accent = 1;
    cfg.target_width = width;
    cfg.target_height = height;
    cfg.use_custom_width = 1;
    cfg.use_custom_height = 1;

    ConverterResult result = converter_render_image(&image, &cfg);
    converter_free_image(&image);

    if (!result.success || result.ansi_output == NULL) {
        converter_free_result(&result);
        return NULL;
    }

    *out_r = result.accent_color.r;
    *out_g = result.accent_color.g;
    *out_b = result.accent_color.b;

    char* art = result.ansi_output;
    result.ansi_output = NULL;
    converter_free_result(&result);

    return art;
}

static void accent_cache_put(
    const char* path, unsigned char r, unsigned char g, unsigned char b, time_t now) {
    int slot = -1;
    int oldest = 0;

    for (int i = 0; i < ACCENT_CACHE_ENTRIES; i++) {
        if (accent_cache[i].used && strcmp(accent_cache[i].path, path) == 0) {
            accent_cache[i].r = r;
            accent_cache[i].g = g;
            accent_cache[i].b = b;
            accent_cache[i].last_used = now;
            return;
        }
        if (!accent_cache[i].used) {
            slot = i;
            break;
        }
        if (accent_cache[i].last_used < accent_cache[oldest].last_used) {
            oldest = i;
        }
    }

    if (slot < 0) {
        slot = oldest;
    }

    snprintf(accent_cache[slot].path, sizeof(accent_cache[slot].path), "%s", path);
    accent_cache[slot].r = r;
    accent_cache[slot].g = g;
    accent_cache[slot].b = b;
    accent_cache[slot].last_used = now;
    accent_cache[slot].used = 1;
}

char* get_cached_cover(const char* cover_path,
                       ConverterMode mode,
                       int width,
                       int height,
                       unsigned char* r,
                       unsigned char* g,
                       unsigned char* b) {
    if (cover_path == NULL || cover_path[0] == '\0') {
        return NULL;
    }

    if (width < 8) {
        width = 8;
    }
    if (height < 4) {
        height = 4;
    }

    time_t now = time(NULL);

    pthread_mutex_lock(&cover_mutex);

    for (int i = 0; i < COVER_CACHE_ENTRIES; i++) {
        CoverCacheEntry* entry = &cover_cache[i];
        if (entry->used && entry->mode == (int)mode && entry->width == width && entry->height == height
            && strcmp(entry->path, cover_path) == 0)
        {
            entry->last_used = now;
            if (r != NULL) {
                *r = entry->r;
            }
            if (g != NULL) {
                *g = entry->g;
            }
            if (b != NULL) {
                *b = entry->b;
            }
            char* art = entry->art;
            pthread_mutex_unlock(&cover_mutex);
            return art;
        }
    }

    int slot = -1;
    int oldest = 0;

    for (int i = 0; i < COVER_CACHE_ENTRIES; i++) {
        if (!cover_cache[i].used) {
            slot = i;
            break;
        }
        if (cover_cache[i].last_used < cover_cache[oldest].last_used) {
            oldest = i;
        }
    }
    if (slot < 0) {
        slot = oldest;
    }

    unsigned char accent_r = 0;
    unsigned char accent_g = 0;
    unsigned char accent_b = 0;

    char* art = render_uncached(cover_path, mode, width, height, &accent_r, &accent_g, &accent_b);
    if (art == NULL) {
        pthread_mutex_unlock(&cover_mutex);
        return NULL;
    }

    CoverCacheEntry* entry = &cover_cache[slot];
    free(entry->art);
    entry->art = art;
    snprintf(entry->path, sizeof(entry->path), "%s", cover_path);
    entry->mode = (int)mode;
    entry->width = width;
    entry->height = height;
    entry->r = accent_r;
    entry->g = accent_g;
    entry->b = accent_b;
    entry->last_used = now;
    entry->used = 1;

    accent_cache_put(cover_path, accent_r, accent_g, accent_b, now);

    if (r != NULL) {
        *r = accent_r;
    }
    if (g != NULL) {
        *g = accent_g;
    }
    if (b != NULL) {
        *b = accent_b;
    }

    pthread_mutex_unlock(&cover_mutex);
    return art;
}

int get_cover_accent(const char* cover_path, unsigned char* r, unsigned char* g, unsigned char* b) {
    if (cover_path == NULL || cover_path[0] == '\0') {
        return 0;
    }

    time_t now = time(NULL);

    pthread_mutex_lock(&cover_mutex);

    for (int i = 0; i < ACCENT_CACHE_ENTRIES; i++) {
        if (accent_cache[i].used && strcmp(accent_cache[i].path, cover_path) == 0) {
            accent_cache[i].last_used = now;
            if (r != NULL) {
                *r = accent_cache[i].r;
            }
            if (g != NULL) {
                *g = accent_cache[i].g;
            }
            if (b != NULL) {
                *b = accent_cache[i].b;
            }
            pthread_mutex_unlock(&cover_mutex);
            return 1;
        }
    }

    ConverterImage image = converter_load_image(cover_path);
    if (image.data == NULL) {
        pthread_mutex_unlock(&cover_mutex);
        return 0;
    }

    ColorRGB accent = converter_find_accent_color(&image);
    converter_free_image(&image);

    if (accent.r == 0 && accent.g == 0 && accent.b == 0) {
        pthread_mutex_unlock(&cover_mutex);
        return 0;
    }

    accent_cache_put(cover_path, accent.r, accent.g, accent.b, now);

    if (r != NULL) {
        *r = accent.r;
    }
    if (g != NULL) {
        *g = accent.g;
    }
    if (b != NULL) {
        *b = accent.b;
    }

    pthread_mutex_unlock(&cover_mutex);
    return 1;
}

char* render_image_to_ansi_sized(const char* image_path, ConverterMode mode, int width, int height) {
    return get_cached_cover(image_path, mode, width, height, NULL, NULL, NULL);
}

char* render_image_to_ansi(const char* image_path, ConverterMode mode) {
    return render_image_to_ansi_sized(image_path, mode, IMAGE_WIDTH, IMAGE_HEIGHT);
}
