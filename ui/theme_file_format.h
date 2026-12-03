/* SPDX-License-Identifier: MIT */
#ifndef A22X_THEME_FILE_FORMAT_H
#define A22X_THEME_FILE_FORMAT_H

#include <stdint.h>

#define THEME_FILE_MAGIC "A22XTHM1"
#define THEME_FLAG_UI 1u
#define THEME_FLAG_TERMINAL 2u
#define THEME_FLAG_BENTO 4u
#define THEME_FLAG_LIGHT 8u
#define THEME_FLAG_AERO 16u
#define THEME_FLAG_PICTURES 32u

enum theme_file_color {
    THEME_FILE_PANEL = 1,
    THEME_FILE_PANEL2 = 2,
    THEME_FILE_EDGE = 4,
    THEME_FILE_TEXT = 5,
    THEME_FILE_ACCENT = 7,
};

typedef struct {
    char magic[8];
    uint32_t flags;
    uint32_t colors[25], tile_fill[6], tile_ink[6], terminal_bg, terminal_fg, palette[16];
    uint32_t surface_alpha, edge_alpha, shadow_strength, preview_top, preview_bottom;
    uint32_t image_w, image_h, thumb_w, thumb_h;
    char code[24], name[48], note[80];
} ThemeFileHeader;

_Static_assert(sizeof(ThemeFileHeader) == 420, "the layout is shared with HEADER in theme_codec.py");

#endif
