#include "../include/file_utils.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "../include/ansi_converter.h"
#include "../include/config.h"

int check_tiv_available() {
    return 0;
}

char* find_cover_image(const char* directory) {
    static char cover_path[512];
    const char* filenames[] = {"cover",
                               "Cover",
                               "COVER",
                               "album",
                               "Album",
                               "ALBUM",
                               "folder",
                               "Folder",
                               "FOLDER",
                               "front",
                               "Front",
                               "FRONT",
                               "art",
                               "Art",
                               "ART",
                               NULL};

    const char* extensions[] = {".png", ".jpg", ".jpeg", ".gif", ".bmp", ".webp", NULL};

    for (int f = 0; filenames[f] != NULL; f++) {
        for (int i = 0; extensions[i] != NULL; i++) {
            snprintf(cover_path, sizeof(cover_path), "%s/%s%s", directory, filenames[f], extensions[i]);
            if (access(cover_path, F_OK) == 0) {
                return cover_path;
            }
        }
    }

    DIR* dir = opendir(directory);
    if (dir) {
        struct dirent* entry;
        while ((entry = readdir(dir)) != NULL) {
            const char* name = entry->d_name;
            const char* ext = strrchr(name, '.');

            if (ext
                && (strcasecmp(ext, ".png") == 0 || strcasecmp(ext, ".jpg") == 0
                    || strcasecmp(ext, ".jpeg") == 0 || strcasecmp(ext, ".gif") == 0
                    || strcasecmp(ext, ".bmp") == 0 || strcasecmp(ext, ".webp") == 0))
            {
                if (strstr(name, "cover") || strstr(name, "Cover") || strstr(name, "album")
                    || strstr(name, "Album") || strstr(name, "folder") || strstr(name, "Folder"))
                {
                    snprintf(cover_path, sizeof(cover_path), "%s/%s", directory, name);
                    closedir(dir);
                    return cover_path;
                }
            }
        }
        closedir(dir);
    }

    return NULL;
}

char* render_image_to_ansi(const char* image_path, ConverterMode mode) {
    static char* buffer = NULL;

    if (image_path == NULL) {
        return NULL;
    }

    if (access(image_path, F_OK) != 0) {
        return NULL;
    }

    ConverterImage img = converter_load_image(image_path);
    if (!img.data) {
        return NULL;
    }

    ConverterConfig cfg = {.mode = mode,
                           .use_color = 1,
                           .show_accent = 1,
                           .braille_dither = 1,
                           .target_width = IMAGE_WIDTH,
                           .target_height = IMAGE_HEIGHT,
                           .use_custom_width = 1,
                           .use_custom_height = 1};

    ConverterResult result = converter_render_image(&img, &cfg);
    converter_free_image(&img);

    if (!result.success || result.ansi_output == NULL) {
        converter_free_result(&result);
        return NULL;
    }

    size_t output_len = strlen(result.ansi_output);
    if (output_len >= MAX_ANSI_BUFFER) {
        converter_free_result(&result);
        return NULL;
    }

    if (buffer == NULL) {
        buffer = malloc(MAX_ANSI_BUFFER);
        if (!buffer) {
            converter_free_result(&result);
            return NULL;
        }
    }

    strncpy(buffer, result.ansi_output, MAX_ANSI_BUFFER - 1);
    buffer[MAX_ANSI_BUFFER - 1] = '\0';

    accent_r = result.accent_color.r;
    accent_g = result.accent_color.g;
    accent_b = result.accent_color.b;

    converter_free_result(&result);

    return buffer;
}
