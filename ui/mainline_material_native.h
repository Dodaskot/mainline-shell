/* SPDX-License-Identifier: MIT
 * Mainline Soft Glass icons and Mainline Luma text in the native renderer.
 * Included after App, the native canvas and the text_fonts helpers.
 *
 * Icons: the glass PNG of the glyph's physical size replaces the vector glyph
 * (or the largest shipped size that still fills 90% of the box, centred, never
 * scaled); without one the vector stays. The optical variant follows the theme
 * and the logical size, never the output DPI. The compact glass is used on
 * every theme: on the light Daylight panes the clear glass measures about
 * 1.5:1, the compact 3:1 and more; on Graphite, Aurora and AMOLED both measure
 * 4.5:1 and more, so the installed subset carries the compact glass only. A
 * full pack given in MAINLINE_MATERIAL_ASSETS adds the clear glass above 24 lp
 * on the dark themes, as the pack recommends. On light themes the glass is
 * drawn deepened (each colour channel to the power 1.6; alpha, highlights and
 * shapes unchanged): the pack's compact glass measured 2.0-2.2:1 on Daylight's
 * top panel and 2.2-3.0:1 on its panes, the deepened glass 3.2:1 and 4.4:1+.
 * MAINLINE_MATERIAL_DEEPEN=0 shows the pack's colours. Semantic inks stay meaningful:
 * the accent and text inks take the artwork, a muted ink a quieter grey glass,
 * and danger, inverted (on accent) or other state colours keep the vector.
 *
 * Text: Mainline Luma is registered for this process only and every UI label
 * goes through the Pango path, so measuring, shaping, wrapping, the caret, the
 * selection and painting share one layout. Monospace routes are unchanged.
 * MAINLINE_MATERIAL_ASSETS=off restores the built-in atlases and vectors.
 */
#ifndef MAINLINE_MATERIAL_NATIVE_H
#define MAINLINE_MATERIAL_NATIVE_H

#include "mainline_material_assets.h"
#include "mainline_material_icons.h"

static const char *mainline_material_font(void)
{
    static bool loaded;
    static const char *family;
    if (!loaded) {
        loaded = true;
        const char *root = ml_material_root();
        const char *normal = getenv("MAINLINE_MATERIAL_FONT_NORMAL");
        const char *semibold = getenv("MAINLINE_MATERIAL_FONT_SEMIBOLD");
        char regular_path[PATH_MAX], semibold_path[PATH_MAX];
        if (!normal && root && snprintf(regular_path, sizeof(regular_path), "%s/fonts/MainlineLuma-Regular.ttf", root) <
            (int)sizeof(regular_path)) normal = regular_path;
        if (!semibold && root && snprintf(semibold_path, sizeof(semibold_path), "%s/fonts/MainlineLuma-Semibold.ttf", root) <
            (int)sizeof(semibold_path)) semibold = semibold_path;
        if (normal && ml_material_register_font(normal)) {
            if (semibold) (void)ml_material_register_font(semibold);
            const char *requested = getenv("MAINLINE_MATERIAL_FONT_FAMILY");
            family = requested && *requested ? requested : "Mainline Luma";
        }
    }
    /* Windows 7's look keeps its own private face. */
    return family && !w7_on() ? family : NULL;
}

/* The denser compact glass, or the clear glass (see the header). */
static bool mainline_material_compact(int logical_size)
{
    return fx_light() || logical_size <= 24;
}

/* 255 draws the glass as is, a lower level a quieter desaturated glass, and 0
 * keeps the vector glyph in its own colour. */
static unsigned mainline_material_level(uint32_t ink)
{
    if (ink == ORANGE || ink == TEXT) return 255;
    if (ink == MUTED) return 150;
    /* The tiles' lively type colours (pictures, music...) are decoration, not a state. */
    for (int tone = 0; tone < 6; tone++)
        if (ink == ui_theme->tile_ink[tone]) return 255;
    return 0;
}

static FILE *mainline_material_trace(void)
{
    static bool opened;
    static FILE *trace;
    if (!opened) {
        opened = true;
        const char *path = getenv("MAINLINE_MATERIAL_TRACE");
        if (path && path[0] == '/') trace = fopen(path, "a");
        if (trace) setvbuf(trace, NULL, _IOLBF, 0);
    }
    return trace;
}

/* The legibility floor on light themes (see the header): channel^1.6 as a table. */
static const uint8_t *mainline_material_deepen(void)
{
    static int state = -1;
    static uint8_t table[256];
    if (state < 0) {
        const char *value = getenv("MAINLINE_MATERIAL_DEEPEN");
        state = !(value && !strcmp(value, "0"));
        for (int i = 0; i < 256; i++) table[i] = (uint8_t)lrintf(255.f * powf((float)i / 255.f, 1.6f));
    }
    return state && fx_light() ? table : NULL;
}

static void mainline_material_blit(App *a, int x0, int y0, const MlMaterialIcon *asset, unsigned level)
{
    Bounds b = canvas_bounds(a);
    const int size = asset->size;
    const uint8_t *deepen = mainline_material_deepen();
    bool previous = optical_symbols;
    optical_symbols = true;  /* The artwork belongs to its pane, as vector symbols do. */
    for (int y = 0; y < size; y++) {
        int py = y0 + y;
        if (py < b.y0 || py >= b.y1) continue;
        uint32_t *row = a->pixels + (size_t)py * NW;
        const uint8_t *s = asset->rgba + (size_t)y * (size_t)size * 4u;
        for (int x = 0; x < size; x++, s += 4) {
            int px = x0 + x;
            if (px < b.x0 || px >= b.x1 || !s[3]) continue;
            unsigned alpha = s[3], red = s[0], green = s[1], blue = s[2];
            if (deepen) { red = deepen[red]; green = deepen[green]; blue = deepen[blue]; }
            if (level < 255) {
                unsigned grey = (red * 54u + green * 183u + blue * 19u) >> 8;
                red = (red + grey * 2u) / 3u; green = (green + grey * 2u) / 3u; blue = (blue + grey * 2u) / 3u;
                alpha = alpha * level / 255u;
                if (!alpha) continue;
            }
            uint32_t color = red << 16 | green << 8 | blue;
            canvas_symbol_pixel(a->pixels, px, py, alpha == 255 ? color : canvas_blend(row[px], color, alpha));
        }
    }
    optical_symbols = previous;
}

/* The glass artwork NAME in the vector glyph's box (x, y, size in canvas points). */
static bool mainline_material_draw_named(App *a, const char *name, int x, int y, int size, uint32_t ink)
{
    unsigned level = mainline_material_level(ink);
    const char *root = ml_material_root();
    if (!level || !root || !name || w7_on()) return false;
    static MlMaterialCache cache;
    const int box = nx(size);
    /* The 1.5x canvas keeps the sizes it was tuned with (up to 66 px); 72 and 80 px are for the 2x canvas. */
    const int largest = canvas_half == 3 ? 66 : ML_MATERIAL_MAX_PX;
    bool compact = mainline_material_compact(size);
    int fit = ml_material_fit_max(root, compact, box, largest);
    if (!fit && !compact) fit = ml_material_fit_max(root, compact = true, box, largest);
    const MlMaterialIcon *asset = fit ? ml_material_icon_variant(&cache, root, name, fit, compact) : NULL;
    FILE *trace = mainline_material_trace();
    if (trace) fprintf(trace, "%s %d %d %s %s\n", name, box, fit, compact ? "compact" : "clear", asset ? "hit" : "miss");
    if (!asset) return false;
    mainline_material_blit(a, nx(x) + (box - fit) / 2, nx(y) + (box - fit) / 2, asset, level);
    return true;
}

static bool mainline_material_draw_icon(App *a, int id, int x, int y, int size, uint32_t ink)
{
    return mainline_material_draw_named(a, mainline_material_icon_name(id), x, y, size, ink);
}

/* MAINLINE_MATERIAL_TEXT=ceramic: a restrained ceramic edge on the Luma mask. */
static bool mainline_material_ceramic(int font)
{
    static int mode = -1;
    if (mode < 0) {
        const char *value = getenv("MAINLINE_MATERIAL_TEXT");
        mode = value && !strcmp(value, "ceramic");
    }
    /* Fonts 4/5 remain the terminal/monospaced routes. */
    return mode && font != 4 && font != 5 && mainline_material_font();
}

static void mainline_material_text_mask(App *a, int x, int y, int stride, int height,
                                        const uint8_t *alpha, uint32_t ink)
{
    Bounds bounds = canvas_bounds(a);
    int left = x > bounds.x0 ? x : bounds.x0;
    int right = x + stride < bounds.x1 ? x + stride : bounds.x1;
    int top = y > bounds.y0 ? y : bounds.y0;
    int end = y + height < bounds.y1 ? y + height : bounds.y1;
    if (left >= right) return;
    for (int py = top; py < end; ++py) {
        if (a->pixels == optical_canvas) optical_span_add(py, left, right);
        for (int px = left; px < right; ++px) {
            unsigned coverage = alpha[(size_t)(py - y) * stride + px - x];
            if (!coverage) continue;
            uint32_t color = ml_material_ceramic_ink(alpha, stride, height, px - x, py - y, ink);
            uint32_t *pixel = &a->pixels[(size_t)py * NW + px];
            CanvasInk *record = &optical_ink[py][px];
            if (a->pixels == optical_canvas && !optical_ink_matches(record, *pixel)) {
                record->base = *pixel;
                record->room_base = *pixel;
            }
            *pixel = canvas_blend(*pixel, color, coverage);
            if (a->pixels == optical_canvas) record->painted = 0x1000000u | (*pixel & 0xffffffu);
        }
    }
}

#endif
