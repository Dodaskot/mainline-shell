/* SPDX-License-Identifier: MIT
 * Mainline Soft Glass icons and the Mainline Luma font: process-local assets.
 * PNGs are drawn at their own physical size; nothing is resampled here. A box
 * without a shipped size that fills 90% of it keeps the caller's vector. Callers own placement
 * and hit testing. Adapted from the Mainline Soft Glass 0.1 integration addon.
 */
#ifndef MAINLINE_MATERIAL_ASSETS_H
#define MAINLINE_MATERIAL_ASSETS_H

#include <cairo.h>
#include <dirent.h>
#include <fontconfig/fontconfig.h>
#include <limits.h>
#include <pango/pangocairo.h>
#include <pango/pangofc-fontmap.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum {
    ML_MATERIAL_MAX_PX = 512,
    ML_MATERIAL_MAX_PNG_BYTES = 4 * 1024 * 1024,
    ML_MATERIAL_MAX_FONT_BYTES = 16 * 1024 * 1024,
    ML_MATERIAL_CACHE_ITEMS = 256,
    ML_MATERIAL_CACHE_BYTES = 16 * 1024 * 1024,
};

typedef struct {
    char *key;
    uint32_t hash;
    const uint8_t *rgba; /* Straight-alpha RGBA, compatible with canvas_rgba(). */
    int size;
    uint64_t touched;
    bool canonical;
} MlMaterialIcon;

typedef struct {
    MlMaterialIcon icons[ML_MATERIAL_CACHE_ITEMS];
    size_t bytes;
    uint64_t clock;
} MlMaterialCache;

static inline bool ml_material_directory(const char *path)
{
    struct stat status;
    return path && path[0] == '/' && !stat(path, &status) && S_ISDIR(status.st_mode);
}

/* The installed pack: MAINLINE_MATERIAL_ASSETS (absolute; "off" disables it),
 * else materials/ beside the Shell's library directory or beside this binary
 * (a staged or source tree), else the packaged /usr location. */
static inline const char *ml_material_root(void)
{
    static bool resolved;
    static char root[PATH_MAX];
    if (resolved) return root[0] ? root : NULL;
    resolved = true;
    const char *forced = getenv("MAINLINE_MATERIAL_ASSETS");
    if (forced && *forced) {
        if (forced[0] == '/' && strlen(forced) < sizeof(root) && ml_material_directory(forced))
            snprintf(root, sizeof(root), "%s", forced);
        return root[0] ? root : NULL;
    }
    char candidate[PATH_MAX];
    const char *lib = getenv("MAINLINE_SHELL_LIBDIR");
    if (lib && lib[0] == '/' && snprintf(candidate, sizeof(candidate), "%s/materials", lib) < (int)sizeof(candidate) &&
        ml_material_directory(candidate)) {
        snprintf(root, sizeof(root), "%s", candidate);
        return root;
    }
    char self[PATH_MAX];
    ssize_t length = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (length > 0) {
        self[length] = 0;
        char *slash = strrchr(self, '/');
        if (slash) {
            *slash = 0;
            if (snprintf(candidate, sizeof(candidate), "%s/materials", self) < (int)sizeof(candidate) &&
                ml_material_directory(candidate)) {
                snprintf(root, sizeof(root), "%s", candidate);
                return root;
            }
            if (snprintf(candidate, sizeof(candidate), "%s/../ui/materials", self) < (int)sizeof(candidate) &&
                ml_material_directory(candidate)) {
                snprintf(root, sizeof(root), "%s", candidate);
                return root;
            }
        }
    }
    if (ml_material_directory("/usr/lib/mainline-shell/materials"))
        snprintf(root, sizeof(root), "%s", "/usr/lib/mainline-shell/materials");
    return root[0] ? root : NULL;
}

static inline bool ml_material_name(const char *name)
{
    if (!name || !*name || strlen(name) > 95) return false;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '_')) return false;
    return true;
}

typedef struct { const uint8_t *bytes; size_t length, offset; } MlPngReader;
static inline cairo_status_t ml_material_png_read(void *closure, unsigned char *out, unsigned count)
{
    MlPngReader *reader = closure;
    if (count > reader->length - reader->offset) return CAIRO_STATUS_READ_ERROR;
    memcpy(out, reader->bytes + reader->offset, count);
    reader->offset += count;
    return CAIRO_STATUS_SUCCESS;
}

static inline uint32_t ml_material_be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static inline uint32_t ml_material_hash(const char *text)
{
    uint32_t hash = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) hash = (hash ^ *p) * 16777619u;
    return hash;
}

/* A missing or unsuitable asset returns NULL so the existing vector stays live.
 * The cache owns the returned icon; consume it before another cache mutation.
 * This cache is intended for the renderer's single drawing thread.
 */
static inline const MlMaterialIcon *ml_material_icon_variant(MlMaterialCache *cache,
        const char *root, const char *name, int physical_px, bool compact)
{
    if (!cache || !root || root[0] != '/' || strlen(root) > 2048 ||
        !ml_material_name(name) || physical_px < 1 || physical_px > ML_MATERIAL_MAX_PX) return NULL;
    char path[2304];
    int length = snprintf(path, sizeof(path), "%s/icons/%spng/%d/%s.png", root,
                          compact ? "compact/" : "", physical_px, name);
    if (length < 0 || (size_t)length >= sizeof(path)) return NULL;
    const uint32_t hash = ml_material_hash(path);
    for (unsigned i = 0; i < ML_MATERIAL_CACHE_ITEMS; ++i) {
        MlMaterialIcon *icon = &cache->icons[i];
        if (icon->key && icon->hash == hash && !strcmp(icon->key, path)) {
            icon->touched = ++cache->clock;
            return icon->rgba ? icon : NULL; /* Negative hits are bounded too. */
        }
    }
    unsigned slot = 0;
    for (unsigned i = 0; i < ML_MATERIAL_CACHE_ITEMS; ++i) {
        if (!cache->icons[i].key) { slot = i; break; }
        if (cache->icons[i].touched < cache->icons[slot].touched) slot = i;
    }
    MlMaterialIcon *target = &cache->icons[slot];
    if (target->rgba) cache->bytes -= (size_t)target->size * target->size * 4;
    free(target->key); free((void *)target->rgba);
    *target = (MlMaterialIcon){ .key = strdup(path), .hash = hash, .size = physical_px, .touched = ++cache->clock };
    if (!target->key) return NULL;
    FILE *file = fopen(path, "rb");
    if (!file) return NULL;
    struct stat status;
    if (fstat(fileno(file), &status) || !S_ISREG(status.st_mode) || status.st_size < 33 ||
        status.st_size > ML_MATERIAL_MAX_PNG_BYTES) { fclose(file); return NULL; }
    uint8_t header[33];
    bool valid = fread(header, 1, sizeof(header), file) == sizeof(header) &&
        !memcmp(header, "\x89PNG\r\n\x1a\n", 8) && ml_material_be32(header + 8) == 13 &&
        !memcmp(header + 12, "IHDR", 4) && ml_material_be32(header + 16) == (uint32_t)physical_px &&
        ml_material_be32(header + 20) == (uint32_t)physical_px && header[24] == 8 &&
        (header[25] == 6 || header[25] == 2);
    if (!valid) { fclose(file); return NULL; }
    uint8_t *encoded = malloc((size_t)status.st_size);
    if (!encoded) { fclose(file); return NULL; }
    memcpy(encoded, header, sizeof(header));
    size_t remaining = (size_t)status.st_size - sizeof(header);
    valid = fread(encoded + sizeof(header), 1, remaining, file) == remaining;
    fclose(file);
    if (!valid) { free(encoded); return NULL; }
    MlPngReader reader = { encoded, (size_t)status.st_size, 0 };
    cairo_surface_t *surface = cairo_image_surface_create_from_png_stream(ml_material_png_read, &reader);
    free(encoded);
    if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS ||
        cairo_image_surface_get_width(surface) != physical_px || cairo_image_surface_get_height(surface) != physical_px) {
        cairo_surface_destroy(surface); return NULL;
    }
    cairo_format_t format = cairo_image_surface_get_format(surface);
    if (format != CAIRO_FORMAT_ARGB32 && format != CAIRO_FORMAT_RGB24) { cairo_surface_destroy(surface); return NULL; }
    const size_t bytes = (size_t)physical_px * physical_px * 4;
    while (cache->bytes + bytes > ML_MATERIAL_CACHE_BYTES) {
        int oldest = -1;
        for (unsigned i = 0; i < ML_MATERIAL_CACHE_ITEMS; ++i)
            if (i != slot && cache->icons[i].rgba && (oldest < 0 || cache->icons[i].touched < cache->icons[oldest].touched)) oldest = (int)i;
        if (oldest < 0) { cairo_surface_destroy(surface); return NULL; }
        MlMaterialIcon *old = &cache->icons[oldest];
        cache->bytes -= (size_t)old->size * old->size * 4;
        free(old->key); free((void *)old->rgba); *old = (MlMaterialIcon){0};
    }
    uint8_t *rgba = malloc(bytes);
    if (!rgba) { cairo_surface_destroy(surface); return NULL; }
    cairo_surface_flush(surface);
    const uint8_t *data = cairo_image_surface_get_data(surface);
    int stride = cairo_image_surface_get_stride(surface);
    for (int y = 0; y < physical_px; ++y) {
        const uint32_t *source = (const uint32_t *)(data + (size_t)y * stride);
        for (int x = 0; x < physical_px; ++x) {
            uint32_t pixel = source[x];
            unsigned alpha = format == CAIRO_FORMAT_RGB24 ? 255 : pixel >> 24;
            uint8_t *out = rgba + ((size_t)y * physical_px + x) * 4;
            out[3] = (uint8_t)alpha;
            for (unsigned channel = 0; channel < 3; ++channel) {
                unsigned value = (pixel >> (16 - 8 * channel)) & 255;
                unsigned straight = alpha ? (value * 255 + alpha / 2) / alpha : 0;
                out[channel] = (uint8_t)(straight > 255 ? 255 : straight);
            }
        }
    }
    cairo_surface_destroy(surface);
    target->rgba = rgba; cache->bytes += bytes;
    return target;
}

/* The largest shipped size of a variant that fits PHYSICAL_PX without scaling
 * and fills at least 90% of it (the artwork is then centred), or 0. The
 * installed subset carries fewer sizes than the 43 of the full pack. */
/* As ml_material_fit, using no shipped size above MAX_PX. */
static inline int ml_material_fit_max(const char *root, bool compact, int physical_px, int max_px);
static inline int ml_material_fit(const char *root, bool compact, int physical_px)
{
    return ml_material_fit_max(root, compact, physical_px, ML_MATERIAL_MAX_PX);
}
static inline int ml_material_fit_max(const char *root, bool compact, int physical_px, int max_px)
{
    static bool scanned[2];
    static uint8_t sizes[2][ML_MATERIAL_MAX_PX + 1];
    const int variant = compact ? 1 : 0;
    if (!scanned[variant] && root) {
        scanned[variant] = true;
        char path[PATH_MAX];
        if (snprintf(path, sizeof(path), "%s/icons/%spng", root, compact ? "compact/" : "") < (int)sizeof(path)) {
            DIR *directory = opendir(path);
            for (struct dirent *entry; directory && (entry = readdir(directory));) {
                char *end = NULL;
                long value = strtol(entry->d_name, &end, 10);
                if (end != entry->d_name && !*end && value >= 1 && value <= ML_MATERIAL_MAX_PX) sizes[variant][value] = 1;
            }
            if (directory) closedir(directory);
        }
    }
    if (max_px > ML_MATERIAL_MAX_PX) max_px = ML_MATERIAL_MAX_PX;
    for (int size = physical_px < max_px ? physical_px : max_px;
         size > 0 && size * 10 >= physical_px * 9; --size)
        if (sizes[variant][size]) return size;
    return 0;
}

/* This changes only this process's Fontconfig configuration. It does not
 * install a font, change the desktop preference, or touch a terminal profile.
 * Register before creating/caching Pango layouts.
 */
static inline bool ml_material_register_font(const char *absolute_path)
{
    struct stat status;
    if (!absolute_path || absolute_path[0] != '/' || stat(absolute_path, &status) ||
        !S_ISREG(status.st_mode) || status.st_size < 12 || status.st_size > ML_MATERIAL_MAX_FONT_BYTES) return false;
    FcConfig *config = FcConfigGetCurrent();
    if (!config || !FcConfigAppFontAddFile(config, (const FcChar8 *)absolute_path)) return false;
    PangoFontMap *font_map = pango_cairo_font_map_get_default();
    if (PANGO_IS_FC_FONT_MAP(font_map)) pango_fc_font_map_config_changed(PANGO_FC_FONT_MAP(font_map));
    return true;
}

/* A restrained ceramic edge from a normal outline mask. The opaque readable
 * face keeps the requested semantic ink. This is not a COLR renderer.
 */
static inline uint32_t ml_material_ceramic_ink(const uint8_t *alpha, int stride, int height,
                                             int x, int y, uint32_t ink)
{
    int coverage = alpha[(size_t)y * stride + x];
    int above = y > 0 ? alpha[(size_t)(y - 1) * stride + x] : 0;
    int below = y + 1 < height ? alpha[(size_t)(y + 1) * stride + x] : 0;
    int edge = (coverage - above) - (coverage - below);
    int light = edge > 0 ? edge / 6 : edge / 9;
    uint32_t result = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        int value = ((ink >> shift) & 255) + light;
        if (value < 0) value = 0;
        if (value > 255) value = 255;
        result |= (uint32_t)value << shift;
    }
    return result;
}

#endif
