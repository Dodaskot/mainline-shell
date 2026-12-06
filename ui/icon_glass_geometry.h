/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_ICON_GLASS_GEOMETRY_H
#define MAINLINE_ICON_GLASS_GEOMETRY_H
#include <librsvg/rsvg.h>
#include "app_lens_shape.h"
#include "font_data.h"
#include "clock_font.h"
#include "gpu/glass_mask.h"
#include "gpu/glass_gpu_proto.h"

enum { ML_ICON_LAYERS = 8, ML_ICON_GEOMETRIES = 48, ML_ICON_GEOMETRY_BYTES = 16 * 1024 * 1024 };
enum { ML_CLOCK_MARK_HEIGHT = 192, ML_CLOCK_DIGIT_ADVANCE = 166, ML_CLOCK_COLON_ADVANCE = 78 };

typedef struct {
    GgMask mask;
    uint32_t pigment;
    float height, opacity;
} MlIconLayer;

typedef struct {
    char name[96];
    int size, count;
    uint64_t used;
    MlIconLayer layers[ML_ICON_LAYERS];
} MlIconGeometry;

static MlIconGeometry ml_icon_geometries[ML_ICON_GEOMETRIES];
static size_t ml_icon_geometry_bytes;
static uint64_t ml_icon_geometry_clock, ml_icon_mask_serial;

static bool ml_icon_geometry_json(const char *path, Json *json, JsonToken *tokens, int capacity)
{
    struct stat status;
    if (stat(path, &status) || !S_ISREG(status.st_mode) ||
        status.st_size < 1 || status.st_size > 256 * 1024) return false;
    char *source = NULL;
    if (!g_file_get_contents(path, &source, NULL, NULL)) return false;
    if (json_parse(json, source, tokens, capacity) > 0) return true;
    g_free(source);
    return false;
}

static float ml_icon_geometry_number(const Json *json, int object, const char *key)
{
    int token = json_get(json, object, key);
    if (token < 0 || json->tokens[token].type != J_PRIMITIVE) return NAN;
    const JsonToken *value = &json->tokens[token];
    char *end = NULL;
    double number = g_ascii_strtod(json->text + value->start, &end);
    return end == json->text + value->end && isfinite(number) ? (float)number : NAN;
}

static bool ml_icon_pigment(const char *root, char *name, size_t capacity, uint32_t *rgb)
{
    static Json palette;
    static JsonToken tokens[8192];
    static bool attempted;
    if (*name != '#') {
        if (!attempted) {
            attempted = true;
            char path[PATH_MAX];
            int n = snprintf(path, sizeof(path), "%s/icons/scalable/index.json", root);
            if (n <= 0 || (size_t)n >= sizeof(path) ||
                !ml_icon_geometry_json(path, &palette, tokens, G_N_ELEMENTS(tokens)))
                palette = (Json){0};
        }
        int colors = json_get(&palette, 0, "palette");
        int pigment = json_get(&palette, colors, name);
        if (json_string(&palette, pigment, name, capacity) <= 0) return false;
    }
    if (strlen(name) != 7 || *name != '#') return false;
    for (int i = 1; i < 7; i++) if (!g_ascii_isxdigit(name[i])) return false;
    *rgb = (uint32_t)strtoul(name + 1, NULL, 16);
    return true;
}

static _Float16 *ml_icon_mask_raster(const char *fragment, int size)
{
    char *svg = g_strdup_printf("<svg xmlns=\"http://www.w3.org/2000/svg\" "
                               "viewBox=\"0 0 48 48\">%s</svg>", fragment);
    if (!svg) return NULL;
    RsvgHandle *handle = rsvg_handle_new_from_data((const uint8_t *)svg, strlen(svg), NULL);
    g_free(svg);
    if (!handle) return NULL;
    cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_A8, size, size);
    cairo_t *cr = cairo_create(surface);
    RsvgRectangle viewport = {0, 0, size, size};
    bool rendered = rsvg_handle_render_document(handle, cr, &viewport, NULL);
    cairo_destroy(cr);
    cairo_surface_flush(surface);
    _Float16 *field = NULL;
    if (rendered && cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS)
        field = gg_mask_from_alpha(cairo_image_surface_get_data(surface),
                                   cairo_image_surface_get_stride(surface), size);
    cairo_surface_destroy(surface);
    g_object_unref(handle);
    return field;
}

static int ml_clock_glyph(const char *name)
{
    if(strncmp(name,"clock-mark-",11))return -1;
    const char *part=name+11;
    if(!strcmp(part,"colon"))return 10;
    return part[0]>='0'&&part[0]<='9'&&!part[1]?part[0]-'0':-1;
}

static _Float16 *ml_clock_raster(int digit,int size)
{
    const Glyph *glyph=&clock_glyphs[digit];
    cairo_surface_t *source=cairo_image_surface_create(CAIRO_FORMAT_A8,glyph->w,glyph->h);
    if(cairo_surface_status(source)!=CAIRO_STATUS_SUCCESS){cairo_surface_destroy(source);return NULL;}
    uint8_t *alpha=cairo_image_surface_get_data(source);
    int stride=cairo_image_surface_get_stride(source);
    for(int y=0;y<glyph->h;y++)
        memcpy(alpha+(size_t)y*stride,clock_font_alpha+glyph->off+(size_t)y*glyph->w,glyph->w);
    cairo_surface_mark_dirty(source);
    cairo_surface_t *target=cairo_image_surface_create(CAIRO_FORMAT_A8,size,size);
    cairo_t *cr=cairo_create(target);
    double scale=(double)size/ML_CLOCK_MARK_HEIGHT;
    int advance=digit==10?ML_CLOCK_COLON_ADVANCE:ML_CLOCK_DIGIT_ADVANCE;
    cairo_scale(cr,scale,scale);
    cairo_set_source_surface(cr,source,(advance-glyph->w)*.5,glyph->y-52);
    cairo_pattern_set_filter(cairo_get_source(cr),CAIRO_FILTER_BEST);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(target);
    _Float16 *field=NULL;
    if(cairo_surface_status(target)==CAIRO_STATUS_SUCCESS)
        field=gg_mask_from_alpha(cairo_image_surface_get_data(target),cairo_image_surface_get_stride(target),size);
    cairo_surface_destroy(target);
    cairo_surface_destroy(source);
    return field;
}

static _Float16 *ml_app_lens_raster(int shape,int size)
{
    uint8_t *alpha=malloc((size_t)size*size);
    if(!alpha)return NULL;
    float half=size*.5f;
    for(int y=0;y<size;y++){
        for(int x=0;x<size;x++){
            float distance=half*app_lens_distance(shape,(x+.5f-half)/half,(y+.5f-half)/half);
            alpha[(size_t)y*size+x]=(uint8_t)lroundf(255.f*fminf(1.f,fmaxf(0.f,distance+.5f)));
        }
    }
    _Float16 *field=gg_mask_from_alpha(alpha,size,size);
    free(alpha);
    return field;
}

static size_t ml_icon_geometry_size(const MlIconGeometry *geometry)
{
    size_t edge = geometry->size + 2 * GG_MASK_GUTTER;
    return (size_t)geometry->count * edge * edge * 2 * sizeof(_Float16);
}

static void ml_icon_geometry_clear(MlIconGeometry *geometry)
{
    for (int i = 0; i < geometry->count; i++)
        free((void *)geometry->layers[i].mask.pixels);
    *geometry = (MlIconGeometry){0};
}

static const Json *ml_icon_procedural_geometry(const char *root,const char *name,int *array)
{
    if(strncmp(name,"animation-",10)&&strcmp(name,"browser-tab-count"))return NULL;
    static Json catalog;
    static JsonToken tokens[16384];
    static bool attempted;
    if(!attempted){
        attempted=true;
        char path[PATH_MAX];
        int length=snprintf(path,sizeof(path),"%s/icons/scalable/procedural/runtime-states.json",root);
        if(length<=0||(size_t)length>=sizeof(path)||
           !ml_icon_geometry_json(path,&catalog,tokens,G_N_ELEMENTS(tokens)))
            catalog=(Json){0};
    }
    int states=json_get(&catalog,0,"states");
    *array=json_get(&catalog,states,name);
    return &catalog;
}

static void ml_icon_geometry_load(MlIconGeometry *geometry, const char *name, int size)
{
    const char *root = ml_material_root();
    geometry->size = size;
    snprintf(geometry->name, sizeof(geometry->name), "%s", name);
    int lens=app_lens_shape(name);
    if(lens>=0){
        if(lens==APP_LENS_SYMBOL)return;
        _Float16 *field=ml_app_lens_raster(lens,size);
        if(field){
            geometry->count=1;
            geometry->layers[0]=(MlIconLayer){
                .mask={++ml_icon_mask_serial,size,field},.pigment=0xeaf0ffu,.height=.36f,.opacity=1.f,
            };
        }
        return;
    }
    int clock=ml_clock_glyph(name);
    if(clock>=0){
        _Float16 *field=ml_clock_raster(clock,size);
        if(field){
            geometry->count=1;
            geometry->layers[0]=(MlIconLayer){
                .mask={++ml_icon_mask_serial,size,field},.pigment=0x202534u,.height=1.28f,.opacity=.96f,
            };
        }
        return;
    }
    if (!root) return;
    Json file={0};
    JsonToken local_tokens[256];
    int array=-1;
    const Json *json=ml_icon_procedural_geometry(root,name,&array);
    if(!json){
        char path[PATH_MAX];
        int length=snprintf(path,sizeof(path),"%s/icons/scalable/geometry/%s.json",root,name);
        if(length<=0||(size_t)length>=sizeof(path)||
           !ml_icon_geometry_json(path,&file,local_tokens,G_N_ELEMENTS(local_tokens)))return;
        json=&file;
        array=json_get(json,0,"layers");
    }
    const JsonToken *tokens=json->tokens;
    if (array >= 0 && tokens[array].type == J_ARRAY) {
        for (int token = array + 1; token < json->count && tokens[token].parent == array;
             token = json_next(json, token)) {
            char pigment[32], fragment[4096];
            MlIconLayer layer = {
                .height = ml_icon_geometry_number(json, token, "height"),
                .opacity = ml_icon_geometry_number(json, token, "opacity"),
            };
            if (geometry->count == ML_ICON_LAYERS || !(layer.height > 0 && layer.height <= 3) ||
                !(layer.opacity >= 0 && layer.opacity <= 1) ||
                json_string(json, json_get(json, token, "pigment"), pigment, sizeof(pigment)) <= 0 ||
                !ml_icon_pigment(root, pigment, sizeof(pigment), &layer.pigment) ||
                json_string(json, json_get(json, token, "mask"), fragment, sizeof(fragment)) <= 0) {
                ml_icon_geometry_clear(geometry);
                break;
            }
            if (layer.opacity == 0) continue;
            _Float16 *field = ml_icon_mask_raster(fragment, size);
            if (!field) {
                ml_icon_geometry_clear(geometry);
                break;
            }
            layer.mask = (GgMask){++ml_icon_mask_serial, size, field};
            geometry->layers[geometry->count++] = layer;
        }
    }
    g_free((char *)file.text);
    if (!geometry->size) {
        geometry->size = size;
        snprintf(geometry->name, sizeof(geometry->name), "%s", name);
    }
}

static unsigned ml_icon_oldest_geometry(void)
{
    unsigned oldest = 0;
    for (unsigned i = 1; i < ML_ICON_GEOMETRIES; i++)
        if (ml_icon_geometries[i].used < ml_icon_geometries[oldest].used) oldest = i;
    return oldest;
}

static const MlIconGeometry *ml_icon_geometry(const char *name, int size)
{
    if (!ml_material_name(name) || size < 1 || size > GG_MASK_MAX) return NULL;
    if (!strcmp(name, "gtk-compass")) name = "browser";
    for (unsigned i = 0; i < ML_ICON_GEOMETRIES; i++) {
        MlIconGeometry *geometry = &ml_icon_geometries[i];
        if (geometry->size != size || strcmp(geometry->name, name)) continue;
        geometry->used = ++ml_icon_geometry_clock;
        return geometry->count ? geometry : NULL;
    }
    MlIconGeometry loaded = {0};
    ml_icon_geometry_load(&loaded, name, size);
    size_t bytes = ml_icon_geometry_size(&loaded);
    while (ml_icon_geometry_bytes + bytes > ML_ICON_GEOMETRY_BYTES) {
        MlIconGeometry *victim = NULL;
        for (unsigned i = 0; i < ML_ICON_GEOMETRIES; i++) {
            MlIconGeometry *geometry = &ml_icon_geometries[i];
            if (geometry->count && (!victim || geometry->used < victim->used))
                victim = geometry;
        }
        ml_icon_geometry_bytes -= ml_icon_geometry_size(victim);
        ml_icon_geometry_clear(victim);
    }
    unsigned slot = ml_icon_oldest_geometry();
    ml_icon_geometry_bytes -= ml_icon_geometry_size(&ml_icon_geometries[slot]);
    ml_icon_geometry_clear(&ml_icon_geometries[slot]);
    loaded.used = ++ml_icon_geometry_clock;
    ml_icon_geometry_bytes += bytes;
    ml_icon_geometries[slot] = loaded;
    return loaded.count ? &ml_icon_geometries[slot] : NULL;
}
static inline GgPane ml_icon_geometry_pane(const GgIcon *icon, const MlIconLayer *layer)
{
    float color[3];
    for (int c = 0; c < 3; c++) color[c] = (float)((layer->pigment >> (16 - 8 * c)) & 255) / 255.f;
    float gray = .2126f * color[0] + .7152f * color[1] + .0722f * color[2];
    if (icon->level < 255)
        for (int c = 0; c < 3; c++) color[c] = .34f * color[c] + .66f * gray;
    GgPane pane={
        .box = {icon->x, icon->y, icon->x + icon->size, icon->y + icon->size},
        .clip = {icon->clip[0], icon->clip[1], icon->clip[2], icon->clip[3]},
        .bevel = fminf(4.f, fmaxf(.75f, icon->size * .045f)),
        .thick = layer->height * icon->depth,
        .kind = layer->opacity * icon->level / 255.f,
        .tint = {color[0], color[1], color[2], .84f},
        .glow = {color[0], color[1], color[2], fminf(3.f, icon->size * .036f) * icon->lift},
        .body = .72f, .band = .30f, .rim = .38f, .hot = .36f,
    };
    if(ml_clock_glyph(icon->name)>=0){
        pane.body=.51f;
        pane.tint[3]=.56f;
        pane.band=.23f;
        pane.rim=.24f;
        pane.hot=.18f;
        pane.glow[3]*=.72f;
    }
    int lens=app_lens_shape(icon->name);
    if(lens>=0&&lens<APP_LENS_SYMBOL){
        pane.body=.075f;
        pane.tint[3]=.22f;
        pane.band=.23f;
        pane.rim=.44f;
        pane.hot=.25f;
        pane.bevel=fmaxf(2.f,icon->size*.16f);
        if(lens==APP_LENS_CIRCLE){
            pane.radius=-1.f; /* The masked program uses a spherical cap. */
            pane.bevel=icon->size*.5f;
        }
    }
    return pane;
}
#endif
