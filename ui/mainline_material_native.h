/* SPDX-License-Identifier: MIT
 * Mainline Soft Glass icons and Mainline Luma text in the native renderer.
 * Included after App, the native canvas and the text_fonts helpers.
 *
 * Icons: canonical outlines are rastered at the final physical size. For
 * older material packs, the glass PNG of the glyph's physical size replaces the vector glyph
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
 * The PC session tints the glass (2026-12-04, the PC renders 00-24 and their
 * DESIGN-NOTES: «consistent violet outline» icons): each pixel keeps the pack's
 * alpha and its glass shading, its light relative to the artwork's mean light,
 * and takes its hue from the theme's accent, the ink the renders paint every
 * icon in (Daylight's violet, Graphite's orange, Aurora's teal). Darker glass
 * shades the accent, the highlights lift it towards white. A muted ink keeps
 * its quieter level. The phone keeps the pack's colours, as its reference does.
 * MAINLINE_MATERIAL_TINT=0 shows the pack's colours on the PC too.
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
#include "icon_glass_geometry.h"
#include "icon_optical_motion.h"

/* The same exact-size raster cache as applications' XDG vector art. */
static const uint8_t *icon_raster(const char *path,int size);
static FILE *mainline_material_trace(void);

static GgIcons *ml_glass_icon_recording;
static int mainline_app_lens_shape=APP_LENS_CONTINUOUS;

typedef struct {
    const void *surface;
    Rect mark;
    char name[GG_ICON_NAME];
    IconOpticalMotion motion;
} MlOpticalTrack;

static MlOpticalTrack ml_optical_tracks[32];
static const void *ml_optical_surface;
static Rect ml_optical_key;
static Rect ml_optical_hit;
static bool ml_optical_active;

static void mainline_optical_begin(const void *surface,Rect key)
{
    ml_optical_surface=surface;
    ml_optical_key=key;
    ml_optical_hit=(Rect){0};
    ml_optical_active=false;
}

static bool mainline_optical_end(void)
{
    ml_optical_surface=NULL;
    ml_optical_key=ml_optical_hit=(Rect){0};
    return ml_optical_active;
}

static void mainline_optical_forget(const void *surface)
{
    for(unsigned n=0;n<G_N_ELEMENTS(ml_optical_tracks);n++)
        if(ml_optical_tracks[n].surface==surface)ml_optical_tracks[n]=(MlOpticalTrack){0};
}

static MlOpticalTrack *mainline_optical_track(App *a,const char *name,Rect mark,bool hovered,bool pressed)
{
    if(!ml_optical_surface)return NULL;
    MlOpticalTrack *oldest=&ml_optical_tracks[0],*match=NULL;
    for(unsigned n=0;n<G_N_ELEMENTS(ml_optical_tracks);n++){
        MlOpticalTrack *track=&ml_optical_tracks[n];
        if(track->surface==ml_optical_surface&&
           !memcmp(&track->mark,&mark,sizeof(mark))&&!strcmp(track->name,name)){
            match=track;
            break;
        }
        if(track->motion.updated<oldest->motion.updated)oldest=track;
    }
    if(!match){
        if(!hovered&&!pressed)return NULL;
        match=oldest;
        *match=(MlOpticalTrack){.surface=ml_optical_surface,.mark=mark};
        snprintf(match->name,sizeof(match->name),"%s",name);
    }
    bool active=icon_optical_motion(&match->motion,hovered,pressed,a->now,a->animation!=ANIM_OFF);
    ml_optical_active|=active;
    if(!active&&!hovered&&!pressed)match->surface=NULL;
    return match;
}

static void mainline_optical_trace(const GgIcon *icon,uint64_t time,float hover,float contact)
{
    static bool initialized;
    static FILE *trace;
    if(!initialized){
        const char *path=getenv("MAINLINE_ICON_MOTION_TRACE");
        if(path&&*path)trace=fopen(path,"a");
        initialized=true;
    }
    if(trace){
        fprintf(trace,"%s %" PRIu64 " %.5f %.5f %d %d %u\n",
                icon->name,time,hover,contact,icon->x,icon->y,icon->size);
        fflush(trace);
    }
}

static bool mainline_record_glass_icon(App *a, const char *name, Rect mark, unsigned level)
{
    GgIcons *icons=ml_glass_icon_recording;
    if (!icons || !gg_mode || ui_effects != FX_MAX || gg_matte_page() || !level ||
        icons->count == GG_ICON_INSTANCES || !name || strlen(name) >= GG_ICON_NAME ||
        w7_on() || !ml_icon_geometry(name, nx(mark.w))) return false;
    int cx = mark.x + mark.w / 2, cy = mark.y + mark.h / 2;
    bool pressed = a->pointer_down && a->pressed_action &&
                   (inside(a->pressed_rect, cx, cy) || (a->preview && !a->pressed_rect.w &&
                   a->button_count && a->buttons[a->button_count-1].action==a->pressed_action &&
                   inside(a->buttons[a->button_count-1].r,cx,cy)));
    if(pressed&&a->mouse_shown&&!inside(a->pressed_rect,a->mouse_x,a->mouse_y))pressed=false;
    pressed|=ml_optical_key.w&&inside(ml_optical_key,cx,cy);
    Rect hit=ml_optical_hit.w?ml_optical_hit:mark;
    bool hovered=!desktop_pane_static&&a->mouse_shown&&inside(hit,a->mouse_x,a->mouse_y);
    MlOpticalTrack *track=mainline_optical_track(a,name,mark,hovered,pressed);
    float hover=track?CLAMP(track->motion.hover.value,0.f,1.f):(float)hovered;
    float contact=track?CLAMP(track->motion.contact.value,0.f,1.f):(float)pressed;
    int size=nx(mark.w),shrink=0,shift=0;
    if(a->animation!=ANIM_OFF&&contact>0.f){
        shrink=(int)lroundf(.02f*size*contact);
        shift=(int)lroundf(1.5f*canvas_unit*contact);
        if(shrink&&!ml_icon_geometry(name,size-shrink))shrink=0;
    }
    Bounds clip=canvas_bounds(a);
    GgIcon *icon = &icons->items[icons->count++];
    *icon = (GgIcon){
        .x = nx(mark.x)+shrink/2, .y = nx(mark.y)+shrink/2+shift, .size = size-shrink,
        .clip = {clip.x0,clip.y0,clip.x1,clip.y1},
        .depth = (1.f+.18f*hover)*(1.f-.33f*contact),
        .lift = (1.f+.23f*hover)*(1.f-.48f*contact),
        .level = level,
    };
    snprintf(icon->name, sizeof(icon->name), "%s", name);
    if(track)mainline_optical_trace(icon,a->now,hover,contact);
    FILE *trace=mainline_material_trace();
    if(trace)fprintf(trace,"%s %u %u masked GG\n",name,icon->size,icon->size);
    return true;
}

static void mainline_app_lens(App *a,Rect box,int shape)
{
    if(shape==APP_LENS_SYMBOL||box.w<=0)return;
    const char *name=app_lens_ids[shape];
    if((ml_glass_icon_recording!=&gg_page_icons||gg.masked_lenses)&&
       mainline_record_glass_icon(a,name,box,255))return;
    int size=nx(box.w),left=nx(box.x),top=nx(box.y);
    const MlIconGeometry *geometry=ml_icon_geometry(name,size);
    if(!geometry)return;
    fx_over(a,box);
    Bounds clip=canvas_bounds(a);
    const _Float16 *field=geometry->layers[0].mask.pixels;
    int pitch=size+2*GG_MASK_GUTTER;
    float angle=glass_live.azimuth*(3.14159265f/180.f);
    float lx=sinf(angle),ly=-cosf(angle),half=.5f*size;
    bool light=fx_light();
    uint32_t base=light?0xf9fbffu:PANEL;
    for(int y=MAX(0,clip.y0-top);y<MIN(size,clip.y1-top);y++){
        uint32_t *row=a->pixels+(size_t)(top+y)*NW;
        const _Float16 *line=field+2*((size_t)(y+GG_MASK_GUTTER)*pitch+GG_MASK_GUTTER);
        for(int x=MAX(0,clip.x0-left);x<MIN(size,clip.x1-left);x++){
            float coverage=line[2*x+1];
            if(coverage<=0.f)continue;
            float edge=fmaxf(0.f,1.f-(float)line[2*x]/fmaxf(2.f,.065f*size));
            float lit=fmaxf(0.f,((x+.5f-half)*lx+(y+.5f-half)*ly)/half);
            unsigned alpha=(unsigned)lroundf(coverage*((light?32.f:44.f)+edge*(22.f+50.f*lit)));
            row[left+x]=canvas_blend(row[left+x],base,alpha);
        }
    }
}

static void mainline_app_lens_focus(App *a,Rect box,unsigned shape)
{
    int left=nx(box.x),top=nx(box.y),size=nx(box.w),margin=nx(4);
    if(size<1||margin<1)return;
    float half=.5f*size;
    Bounds clip=canvas_bounds(a);
    for(int y=MAX(-margin,clip.y0-top);y<MIN(size+margin,clip.y1-top);y++){
        uint32_t *row=a->pixels+(size_t)(top+y)*NW;
        for(int x=MAX(-margin,clip.x0-left);x<MIN(size+margin,clip.x1-left);x++){
            float distance=half*app_lens_distance((int)shape,(x+.5f-half)/half,(y+.5f-half)/half);
            if(distance<0.f&&distance>-(float)margin){
                uint32_t ink=distance<-.5f*margin?0x101010u:0xffffffu;
                row[left+x]=ink;
            }
        }
    }
}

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

/* The PC tint's hue (see the header), or 0 for the pack's own colours. */
static uint32_t mainline_material_tint(void)
{
    static int state = -1;
    if (state < 0) {
        const char *value = getenv("MAINLINE_MATERIAL_TINT"), *profile = getenv("MAINLINE_SHELL_SESSION_PROFILE");
        state = !(value && !strcmp(value, "0")) && !(profile && !strcmp(profile, "mobile"));
    }
    return state && desktop_pc_window() ? ORANGE | 0xff000000u : 0;
}

/* The glass shading of one pixel on the tint's hue: the pixel's light over the artwork's mean light. */
static uint32_t mainline_material_tinted(unsigned red, unsigned green, unsigned blue, unsigned mean, uint32_t tint)
{
    unsigned light = (red * 54u + green * 183u + blue * 19u) >> 8;
    unsigned out[3] = {tint >> 16 & 255u, tint >> 8 & 255u, tint & 255u};
    if (light <= mean) {
        for (int c = 0; c < 3; c++) out[c] = out[c] * light / mean;
    } else {
        /* Highlights: up to 60% of the way to white at 1.67x the mean light and above. */
        unsigned lift = MIN(255u, (light - mean) * 255u * 3u / (mean * 2u)) * 60u / 100u;
        for (int c = 0; c < 3; c++) out[c] += (255u - out[c]) * lift / 255u;
    }
    return out[0] << 16 | out[1] << 8 | out[2];
}

static void mainline_material_blit(uint32_t *pixels, int stride, Bounds b, int x0, int y0,
                                    const MlMaterialIcon *asset, unsigned level, bool optical,uint32_t cover)
{
    const int size = asset->size;
    const uint32_t tint = asset->canonical ? 0 : mainline_material_tint();
    const uint8_t *deepen = asset->canonical || tint ? NULL : mainline_material_deepen();
    unsigned mean = 0;
    if (tint) {
        /* The artwork's mean light over its solid pixels: the level its body is shaded at. */
        uint64_t sum = 0, count = 0;
        for (int i = 0; i < size * size; i++) {
            const uint8_t *s = asset->rgba + (size_t)i * 4u;
            if (s[3] < 128) continue;
            sum += (s[0] * 54u + s[1] * 183u + s[2] * 19u) >> 8;
            count++;
        }
        mean = count ? (unsigned)MAX(1u, sum / count) : 128u;
    }
    bool previous = optical_symbols;
    optical_symbols = true;  /* The artwork belongs to its pane, as vector symbols do. */
    for (int y = 0; y < size; y++) {
        int py = y0 + y;
        if (py < b.y0 || py >= b.y1) continue;
        uint32_t *row = pixels + (size_t)py * stride;
        const uint8_t *s = asset->rgba + (size_t)y * (size_t)size * 4u;
        for (int x = 0; x < size; x++, s += 4) {
            int px = x0 + x;
            if (px < b.x0 || px >= b.x1 || !s[3]) continue;
            unsigned alpha = s[3], red = s[0], green = s[1], blue = s[2];
            if (deepen) { red = deepen[red]; green = deepen[green]; blue = deepen[blue]; }
            if (tint) {
                uint32_t shaded = mainline_material_tinted(red, green, blue, mean, tint);
                red = shaded >> 16 & 255u; green = shaded >> 8 & 255u; blue = shaded & 255u;
                alpha = alpha * level / 255u;
                if (!alpha) continue;
            } else if (level < 255) {
                unsigned grey = (red * 54u + green * 183u + blue * 19u) >> 8;
                red = (red + grey * 2u) / 3u; green = (green + grey * 2u) / 3u; blue = (blue + grey * 2u) / 3u;
                alpha = alpha * level / 255u;
                if (!alpha) continue;
            }
            uint32_t color = red << 16 | green << 8 | blue;
            if(cover){
                unsigned strength=(ui_effects==FX_MAX?42u:26u)+(unsigned)(size-y)*12u/(unsigned)size;
                color=mix_rgb(color,cover,strength);
            }
            uint32_t painted = alpha == 255 ? color : canvas_blend(row[px], color, alpha);
            if (optical) canvas_symbol_pixel(pixels, px, py, painted);
            else row[px] = painted;
        }
    }
    optical_symbols = previous;
}

/* The glass artwork NAME in the vector glyph's box (x, y, size in canvas points). */
static const MlMaterialIcon *mainline_material_icon(const char *name, int logical_size, int physical_size,
                                                    int maximum, bool exact)
{
    const char *root = ml_material_root();
    if (!root || !name || w7_on()) return NULL;
    if (ml_material_name(name) && physical_size > 0 && physical_size <= ML_MATERIAL_MAX_PX) {
        const char *canonical = !strcmp(name, "gtk-compass") ? "browser" : name;
        char path[PATH_MAX];
        int length = snprintf(path, sizeof(path), "%s/icons/scalable/svg/%s.svg", root, canonical);
        const uint8_t *rgba = length > 0 && (size_t)length < sizeof(path) ?
            icon_raster(path, physical_size) : NULL;
        if (rgba) {
            static MlMaterialIcon view;
            view = (MlMaterialIcon){.rgba = rgba, .size = physical_size, .canonical = true};
            FILE *trace = mainline_material_trace();
            if (trace) fprintf(trace, "%s %d %d canonical hit\n", canonical, physical_size, physical_size);
            return &view;
        }
        /* Older installed or user-supplied material packs may contain the compass. */
        if (!strcmp(canonical, "browser")) return NULL;
    }
    static MlMaterialCache cache;
    bool compact = mainline_material_compact(logical_size);
    int fit = ml_material_fit_max(root, compact, physical_size, maximum);
    const MlMaterialIcon *asset = NULL;
    for (;;) {
        while (fit && (!exact || fit == physical_size)) {
            asset = ml_material_icon_variant(&cache, root, name, fit, compact);
            if (asset || exact) break;
            /* Some sizes are shipped only for a few glyphs. Keep searching for
               a fitting asset for this name before falling back to vectors. */
            fit = ml_material_fit_max(root, compact, physical_size, fit - 1);
        }
        if (asset || compact) break;
        compact = true;
        fit = ml_material_fit_max(root, compact, physical_size, maximum);
    }
    FILE *trace = mainline_material_trace();
    if (trace) fprintf(trace, "%s %d %d %s %s\n", name, physical_size, fit, compact ? "compact" : "clear", asset ? "hit" : "miss");
    return asset;
}

static bool mainline_material_draw_symbol(App *a, const char *name, int x, int y, int size, uint32_t ink,bool state)
{
    unsigned level = mainline_material_level(ink);
    if (!level) return false;
    Rect mark={x,y,size,size};
    if (mainline_record_glass_icon(a,name,mark,level)) return true;
    const int box = nx(size);
    /* The 1.5x canvas keeps the sizes it was tuned with (up to 66 px); 72 and 80 px are for the 2x canvas. */
    const int largest = canvas_scale == CANVAS_SCALE_REFERENCE ? 66 : ML_MATERIAL_MAX_PX;
    const MlMaterialIcon *asset = mainline_material_icon(name, size, box, largest, false);
    if (!asset) return false;
    uint32_t cover=glass_max_gpu()?0:glass_icon_cover_tint(a,mark);
    mainline_material_blit(a->pixels, NW, canvas_bounds(a), nx(x) + (box - asset->size) / 2,
                           nx(y) + (box - asset->size) / 2, asset, level, true,cover);
    glass_art_under(a,mark,state);
    return true;
}

static bool mainline_material_draw_named(App *a, const char *name, int x, int y, int size, uint32_t ink)
{
    return mainline_material_draw_symbol(a,name,x,y,size,ink,false);
}

static bool mainline_material_draw_icon(App *a, int id, int x, int y, int size, uint32_t ink)
{
    bool state=id==ICON_CHEVRON||id==ICON_CHECK||id==ICON_CLOSE||id==ICON_BACK;
    return mainline_material_draw_symbol(a,mainline_material_icon_name(id),x,y,size,ink,state);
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
