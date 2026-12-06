/* SPDX-License-Identifier: MIT
 * Shape whole runs with the session's Fontconfig fonts when the atlas lacks
 * a character. Pango handles script shaping, bidi and grapheme boundaries.
 */
#include <pango/pangocairo.h>

static bool desktop_system_text(const char *s)
{
    /* Mainline Luma: every UI label is shaped and painted from one Pango layout. The atlases hold
       1.5x canvas glyphs only, so a denser canvas shapes every label too (native_canvas.h). */
    if (mainline_material_font() || canvas_scale != CANVAS_SCALE_REFERENCE) return true;
    while (*s) {
        uint32_t cp = utf8_next(&s);
        if (cp < 127) continue;
        if (g_unichar_combining_class(cp)) return true;
        int lo = 0, hi = EXTRA_GLYPHS;
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if (extra_codepoints[mid] < cp) lo = mid + 1;
            else hi = mid;
        }
        if (lo == EXTRA_GLYPHS || extra_codepoints[lo] != cp) return true;
    }
    return false;
}

typedef struct {
    char *text;
    int font, width, max_lines, spacing;
    int material, semantic, baseline;
    double heavy;  /* the round outline's width in raster pixels, 0 for the face as drawn */
    double pixels_per_unit;
    bool strong, fractional_positions;
    uint32_t hash;
    bool center;
    PangoLayout *layout;
    int measured, lines;
    cairo_surface_t *mask;
} DesktopText;

enum { DESKTOP_FONT_BODY = 6, DESKTOP_FONT_SECONDARY, DESKTOP_FONT_TITLE,
       MOBILE_FONT_BODY, MOBILE_FONT_SECONDARY,
       /* the phone's Home (2026-12-04, the owner's reference): the clock card's time and date, section
          headings, a favourite's name and the navigation's labels, all bold */
       MOBILE_FONT_HERO, MOBILE_FONT_HERO_DATE, MOBILE_FONT_SECTION, MOBILE_FONT_TILE, MOBILE_FONT_LABEL_BOLD,
       /* a PC window's name in its caption: the renders' display title, about 1.3 times the body (20 lp against
          15; render 05 measures 1.4, render 01 1.3), bold as the title role */
       DESKTOP_FONT_CAPTION };

/* The phone Home's bold roles (the owner's reference is heavier than Luma's Semibold, its heaviest face): the
   outline is filled and stroked round, a native-pixel width about 3.5% of the size, so the face's shapes stay. */
static double desktop_text_heavy(int font)
{
    switch (font) {
    case MOBILE_FONT_HERO: return 5.0;
    case MOBILE_FONT_HERO_DATE: return 1.2;
    case MOBILE_FONT_SECTION: return 1.4;
    case MOBILE_FONT_TILE: return 1.1;
    case MOBILE_FONT_LABEL_BOLD: return 0.7;
    default: return 0;
    }
}

/* The PC renders' headings are bold (about 700: window titles, page and section headings, the Settings
   tiles' names) and Luma stops at Semibold. A PC window strengthens them as the phone Home does: the
   title role always, other labels while desktop_text_strong is set. The outline is 3.5% of a heading's
   pixel size on the canvas (2.4% of a body-sized name's), so it follows the canvas density; body text keeps
   the face as drawn. */
static bool desktop_text_strong;
static bool desktop_text_strong_use(bool on){bool old=desktop_text_strong;desktop_text_strong=on;return old;}
static bool desktop_text_pc_strong(int font, bool material)
{
    return material && desktop_pc_window() && (font == DESKTOP_FONT_TITLE || font == DESKTOP_FONT_CAPTION || desktop_text_strong);
}

static DesktopText *desktop_layout_with_metrics(const char *s, int font, int width, int max_lines,
                                                int spacing, bool center, double pixels_per_unit,
                                                bool fractional_positions)
{
    /* With Mainline Luma every label of a frame comes here: keep a frame's worth. */
    const char *family = mainline_material_font();
    const int material = family && font != 4 && font != 5;
    const int semantic = material ? text_font_selected(font) : -1;
    const bool strong = desktop_text_pc_strong(font, material);
    const uint32_t hash = g_str_hash(s) ^ (uint32_t)(font * 131 + max_lines * 31 + width * 7 + spacing * 3 + center + semantic * 977 +
                                                     strong * 7919);
    static DesktopText cache[512];
    static unsigned cursor;
    static PangoContext *contexts[2];
    for (size_t i = 0; i < G_N_ELEMENTS(cache); i++) {
        DesktopText *item = &cache[i];
        if (item->text && item->hash == hash && item->material == material && item->semantic == semantic &&
            item->strong == strong && item->pixels_per_unit == pixels_per_unit &&
            item->fractional_positions == fractional_positions &&
            item->font == font && item->width == width && item->max_lines == max_lines &&
            item->spacing == spacing && item->center == center && strcmp(item->text, s) == 0) return item;
    }
    DesktopText *item = &cache[cursor++ % G_N_ELEMENTS(cache)];
    if (item->layout) g_object_unref(item->layout);
    g_free(item->text);
    if (item->mask) cairo_surface_destroy(item->mask);
    *item = (DesktopText){ .font = font, .width = width, .max_lines = max_lines, .spacing = spacing, .center = center,
                           .material = material, .semantic = semantic, .hash = hash, .pixels_per_unit = pixels_per_unit,
                           .fractional_positions = fractional_positions };
    size_t bytes = strnlen(s, 8192);
    /* A line cannot occupy more than this on our canvas. Bound shaping work
       for long file previews and clipboard content. */
    if (bytes == 8192)
        while (bytes && ((unsigned char)s[bytes] & 0xc0) == 0x80) bytes--;
    item->text = g_utf8_make_valid(s, (gssize)bytes);
    PangoContext **context = &contexts[fractional_positions];
    if (!*context) {
        *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
        if (fractional_positions) pango_context_set_round_glyph_positions(*context, FALSE);
    }
    item->layout = pango_layout_new(*context);
    PangoFontDescription *desc = pango_font_description_new();
    static const double size[] = {30, 39, 51, 75, 32, 32, 22.5, 19.5, 25.5, 24, 21, 141, 33, 39, 33, 24, 30};
    static const int weight[] = {400, 500, 600, 700, 400, 700, 500, 400, 600, 500, 400, 700, 700, 700, 700, 600, 600};
    static const int baseline[] = {29, 38, 48, 71, 29, 29, 22, 19, 25, 23, 20, 132, 31, 37, 31, 23, 29};
    /* A scoped glass role keeps its own size, weight and baseline in Luma. */
    /* Sizes and baselines are 1.5x canvas pixels; a denser canvas scales them (native_canvas.h). */
    double pixels = semantic >= 0 ? glass_font_size_eighths[semantic] / 8.0 : size[font];
    item->baseline = semantic >= 0 ? glass_font_baseline[semantic] : baseline[font];
    const double ratio = pixels_per_unit / 1.5;
    item->baseline = (int)lround(item->baseline * ratio);
    pango_font_description_set_family(desc, font == 4 || font == 5 ? "monospace" : material ? family : "sans-serif");
    item->strong = strong;
    /* Body-sized names take a lighter outline: at 3.5% their counters closed (OCR read Screen as Seresn). */
    item->heavy = strong ? (font == DESKTOP_FONT_TITLE || font == DESKTOP_FONT_CAPTION || pixels >= 25 ? .035 : .024) * pixels * ratio :
                  desktop_text_heavy(font);
    int font_weight = semantic >= 0 ? glass_font_weight[semantic] : weight[font];
    /* Luma has Regular and Semibold. Its Regular draws 14-17% less ink than the Adwaita Sans it
       replaces, and under 40 canvas px its stems alias away when a window projects the canvas
       down (to 0.4x, its single-storey a reads as o); its Semibold carries the old Regular and
       Medium weight (measured), so it sets every label but large Regular display text. */
    if (material) font_weight = font_weight >= 500 || pixels < 40 ? 600 : 400;
    pango_font_description_set_weight(desc, (PangoWeight)font_weight);
    pango_font_description_set_absolute_size(desc, pixels * ratio * PANGO_SCALE);
    pango_layout_set_font_description(item->layout, desc);
    pango_font_description_free(desc);
    pango_layout_set_text(item->layout, item->text, -1);
    if (width >= 0) {
        const double raster_width = width * pixels_per_unit;
        pango_layout_set_width(item->layout, fractional_positions ? (int)lround(raster_width * PANGO_SCALE) :
                               (int)lround(raster_width) * PANGO_SCALE);
        pango_layout_set_wrap(item->layout, PANGO_WRAP_WORD_CHAR);
        pango_layout_set_ellipsize(item->layout, PANGO_ELLIPSIZE_END);
        pango_layout_set_height(item->layout, -max_lines);
    }
    pango_layout_set_single_paragraph_mode(item->layout, max_lines == 1);
    pango_layout_set_alignment(item->layout, center ? PANGO_ALIGN_CENTER : PANGO_ALIGN_LEFT);
    pango_layout_get_pixel_size(item->layout, &item->measured, NULL);
    item->lines = MIN(pango_layout_get_line_count(item->layout), max_lines);
    return item;
}

static DesktopText *desktop_layout_scaled(const char *s, int font, int width, int max_lines,
                                          int spacing, bool center, double pixels_per_unit)
{
    return desktop_layout_with_metrics(s, font, width, max_lines, spacing, center, pixels_per_unit, false);
}

static DesktopText *desktop_layout(const char *s, int font, int width, int max_lines, int spacing, bool center)
{
    return desktop_layout_scaled(s, font, width, max_lines, spacing, center, canvas_unit);
}

static cairo_surface_t *desktop_layout_mask(DesktopText *item)
{
    /* The raster uses the same native-pixel baselines and line spacing as the
       surrounding atlas. Its A8 rows feed the existing glass ink compositor. */
    if (!item->mask) {
        int width = MIN(item->width >= 0 ? (int)lround(item->width * item->pixels_per_unit) :
                        item->measured + 4, CANVAS_MAX_WIDTH);
        int height = item->lines * item->spacing;
        /* A line box tighter than the face cut the tails off its last line: a caption's 26 lp title in a
           30 lp line lost the bottom of the g in «Light and glass» (2026-12-04, the owner's phone). The
           mask holds the ink below the last baseline; no line moves. */
        if (item->lines > 0 && height > 0) {
            PangoRectangle ink;
            pango_layout_line_get_pixel_extents(pango_layout_get_line_readonly(item->layout, item->lines - 1), &ink, NULL);
            int below = ink.y + ink.height + (int)ceil(item->heavy / 2) + 1;
            height = MAX(height, item->baseline + (item->lines - 1) * item->spacing + below);
        }
        height = MIN(height, CANVAS_MAX_HEIGHT);
        if (width < 1 || height < 1) return NULL;
        item->mask = cairo_image_surface_create(CAIRO_FORMAT_A8, width, height);
        cairo_t *cr = cairo_create(item->mask);
        cairo_set_source_rgba(cr, 1, 1, 1, 1);
        PangoLayoutIter *iter = pango_layout_get_iter(item->layout);
        for (int line = 0; line < item->lines; line++) {
            PangoRectangle logical;
            pango_layout_iter_get_line_extents(iter, NULL, &logical);
            cairo_move_to(cr, (double)logical.x / PANGO_SCALE, item->baseline + line * item->spacing);
            double heavy = item->heavy;
            if (heavy > 0) {
                pango_cairo_layout_line_path(cr, pango_layout_iter_get_line_readonly(iter));
                cairo_set_line_width(cr, heavy);
                cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
                cairo_fill_preserve(cr);
                cairo_stroke(cr);
            } else pango_cairo_show_layout_line(cr, pango_layout_iter_get_line_readonly(iter));
            if (!pango_layout_iter_next_line(iter)) break;
        }
        pango_layout_iter_free(iter);
        cairo_destroy(cr);
        cairo_surface_flush(item->mask);
    }
    return cairo_surface_status(item->mask) == CAIRO_STATUS_SUCCESS ? item->mask : NULL;
}

static void desktop_paint_layout(App *a, int px, int py, uint32_t color, DesktopText *item)
{
    if (!desktop_layout_mask(item)) return;
    if (item->material && mainline_material_ceramic(item->font))
        mainline_material_text_mask(a, px, py, cairo_image_surface_get_stride(item->mask),
                                    cairo_image_surface_get_height(item->mask), cairo_image_surface_get_data(item->mask), color);
    else
        canvas_text_mask(a->pixels, canvas_bounds(a), px, py, cairo_image_surface_get_stride(item->mask),
                         cairo_image_surface_get_height(item->mask), cairo_image_surface_get_data(item->mask), color);
}

static void desktop_paint_raster_text(uint32_t *pixels,int pitch,Bounds clip,int x0,int y0,
                                      int width,uint32_t ink,DesktopText *item,bool ceramic)
{
    cairo_surface_t *mask=desktop_layout_mask(item);
    if(!mask)return;
    const uint8_t *alpha=cairo_image_surface_get_data(mask);
    int stride=cairo_image_surface_get_stride(mask),height=cairo_image_surface_get_height(mask);
    width=MIN(width,cairo_image_surface_get_width(mask));
    for(int y=MAX(y0,clip.y0);y<MIN(y0+height,clip.y1);y++)for(int x=MAX(x0,clip.x0);x<MIN(x0+width,clip.x1);x++){
        int mx=x-x0,my=y-y0;
        unsigned coverage=alpha[(size_t)my*stride+mx];
        if(!coverage)continue;
        uint32_t color=ceramic?ml_material_ceramic_ink(alpha,stride,height,mx,my,ink):ink;
        uint32_t *target=pixels+(size_t)y*pitch+x;
        *target=canvas_blend(*target,color,coverage);
    }
}

static DesktopText *desktop_single_line(const char *s, int font, int width)
{
    static const int height[] = {28, 36, 46, 64, 28, 28, 18, 16, 21, 20, 18};
    _Static_assert(G_N_ELEMENTS(height) == MOBILE_FONT_SECONDARY + 1, "single-line heights must cover all fonts");
    return desktop_layout(s, font, width, 1, nx(height[font]), false);
}

static PangoLayout *desktop_literal_path_layout(const char *path, int font, int width)
{
    PangoLayout *layout = pango_layout_copy(desktop_single_line(path, font, -1)->layout);
    PangoAttrList *attributes = pango_attr_list_new();
    pango_attr_list_insert(attributes, pango_attr_insert_hyphens_new(FALSE));
    pango_layout_set_attributes(layout, attributes);
    pango_attr_list_unref(attributes);
    pango_layout_set_single_paragraph_mode(layout, FALSE);
    pango_layout_set_auto_dir(layout, FALSE);
    pango_layout_set_width(layout, nx(width) * PANGO_SCALE);
    pango_layout_set_wrap(layout, PANGO_WRAP_CHAR);
    return layout;
}

/* The last window-logical point a reflow layout mapped to the canvas. Pages
 * that stretch a column of the canvas read exact positions from it. */
static double desktop_logical_pointer_x=-1,desktop_logical_pointer_y=-1;

/* Editor text: the canvas atlas, the phone's monospace or the PC's sans serif. */
enum { DESKTOP_EDITOR_ATLAS, DESKTOP_EDITOR_MOBILE, DESKTOP_EDITOR_PC };

typedef struct {
    PangoLayoutLine *line;
    int x;
} DesktopEditorLine;

typedef struct DesktopEditor {
    PangoLayout *layout;
    GArray *lines;
    double pixels_per_unit;
} DesktopEditor;

/* Preserve original UTF-8 byte offsets for clipboard, cursor and hit testing.
 * A single layout shapes the editable document when the text or width changes.
 */
static bool desktop_editor_prepare(App *a, const char *s, int width,int mode)
{
    bool mobile=mode==DESKTOP_EDITOR_MOBILE;
    if (a->desktop_editor) {
        g_array_unref(a->desktop_editor->lines);
        g_object_unref(a->desktop_editor->layout);
        g_clear_pointer(&a->desktop_editor, g_free);
    }
    if ((mode==DESKTOP_EDITOR_ATLAS&&!desktop_system_text(s)) || !g_utf8_validate(s, -1, NULL)) return false;
    DesktopEditor *editor = g_new0(DesktopEditor, 1);
    a->desktop_editor = editor;
    editor->pixels_per_unit = canvas_unit;
    if (mode == DESKTOP_EDITOR_PC) {
        /* Wrap, select and position the PC document in logical pixels. A change
           of the shared canvas density must not move any of these positions. */
        PangoContext *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
        pango_context_set_round_glyph_positions(context, FALSE);
        editor->layout = pango_layout_new(context);
        g_object_unref(context);
        editor->pixels_per_unit = 1.;
        PangoFontDescription *font = pango_font_description_new();
        pango_font_description_set_family(font, "sans-serif");
        pango_font_description_set_absolute_size(font, 17 * PANGO_SCALE);
        pango_layout_set_font_description(editor->layout, font);
        pango_font_description_free(font);
    } else editor->layout = pango_layout_copy(desktop_single_line("", 0, -1)->layout);
    if(mobile){
        PangoFontDescription *font=pango_font_description_new();
        pango_font_description_set_family(font,"monospace");
        pango_font_description_set_absolute_size(font,nx(16)*PANGO_SCALE);
        pango_layout_set_font_description(editor->layout,font);
        pango_font_description_free(font);
    }
    pango_layout_set_single_paragraph_mode(editor->layout, FALSE);
    pango_layout_set_ellipsize(editor->layout, PANGO_ELLIPSIZE_NONE);
    pango_layout_set_wrap(editor->layout, PANGO_WRAP_WORD_CHAR);
    int pango_width = mode == DESKTOP_EDITOR_PC ? width : nx(width);
    pango_layout_set_width(editor->layout, pango_width * PANGO_SCALE);
    pango_layout_set_text(editor->layout, s, -1);
    editor->lines = g_array_new(FALSE, FALSE, sizeof(DesktopEditorLine));
    PangoLayoutIter *iter = pango_layout_get_iter(editor->layout);
    do {
        PangoRectangle logical;
        pango_layout_iter_get_line_extents(iter, NULL, &logical);
        DesktopEditorLine row = {pango_layout_iter_get_line_readonly(iter), logical.x};
        g_array_append_val(editor->lines, row);
        a->text_rows[a->text_row_count++] = (uint32_t)row.line->start_index;
    } while (pango_layout_iter_next_line(iter));
    pango_layout_iter_free(iter);
    return true;
}

static int desktop_editor_x(App *a, int index)
{
    PangoRectangle strong;
    pango_layout_get_cursor_pos(a->desktop_editor->layout, index, &strong, NULL);
    if(a->desktop_editor->pixels_per_unit==1.)return PANGO_PIXELS(strong.x);
    return canvas_units_round(PANGO_PIXELS(strong.x));
}

static size_t desktop_editor_position(App *a, const char *s, int row, int x)
{
    DesktopEditorLine *line = &g_array_index(a->desktop_editor->lines, DesktopEditorLine, row);
    int index, trailing;
    int position = a->desktop_editor->pixels_per_unit == 1. ? x : nx(x);
    pango_layout_line_x_to_index(line->line, position * PANGO_SCALE - line->x, &index, &trailing);
    return (size_t)(g_utf8_offset_to_pointer(s + index, trailing) - s);
}

static void desktop_editor_paint(App *a, Rect box, unsigned first, size_t scroll,bool mobile)
{
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_A8, nx(box.w), nx(box.h));
    cairo_t *cr = cairo_create(surface);
    cairo_set_source_rgba(cr, 1, 1, 1, 1);
    size_t start=0,end=0;
    if(mobile)mobile_text_range(a,&start,&end);
    for (unsigned index = first; index < a->text_row_count; index++) {
        int y = (int)((int64_t)index * TEXT_ROW_HEIGHT - (int64_t)scroll);
        if (y >= box.h) break;
        DesktopEditorLine *row = &g_array_index(a->desktop_editor->lines, DesktopEditorLine, index);
        size_t line_start=(size_t)row->line->start_index;
        size_t line_end=line_start+(size_t)row->line->length;
        if(start<end&&line_start<end&&start<line_end){
            int *ranges=NULL,count=0;
            pango_layout_line_get_x_ranges(row->line,(int)MAX(start,line_start),(int)MIN(end,line_end),&ranges,&count);
            for(int n=0;n<count;n++){
                int left=canvas_units_round(PANGO_PIXELS(ranges[2*n])),right=canvas_units_round(PANGO_PIXELS(ranges[2*n+1]));
                veil(a,(Rect){box.x+left,box.y+y,MAX(1,right-left),TEXT_ROW_HEIGHT},3,ORANGE,75);
            }
            g_free(ranges);
        }
        cairo_save(cr);
        cairo_translate(cr, 0, nx(y) + canvas_px(29));
        double scale = canvas_unit / a->desktop_editor->pixels_per_unit;
        cairo_scale(cr, scale, scale);
        cairo_move_to(cr, (double)row->x / PANGO_SCALE, 0);
        pango_cairo_show_layout_line(cr, row->line);
        cairo_restore(cr);
    }
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    if (cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS)
        canvas_text_mask(a->pixels, canvas_bounds(a), nx(box.x), nx(box.y), cairo_image_surface_get_stride(surface),
                         cairo_image_surface_get_height(surface), cairo_image_surface_get_data(surface), TEXT);
    cairo_surface_destroy(surface);
}
