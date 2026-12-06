/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <assert.h>
#include "json_min.h"
#include "mainline_material_assets.h"
#include "icon_glass_geometry.h"
#include "gpu/glass_gpu.h"
#include "gpu/glass_themes.h"
#include "icon_glass_draw.h"

enum { SIZE = 144, ICON = 96, LEFT = (SIZE - ICON) / 2 };
static uint32_t scene[SIZE * SIZE], output[SIZE * SIZE], rest[SIZE * SIZE];

static void check_atlas(const char *root)
{
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/icons/scalable/index.json", root);
    Json index;
    JsonToken tokens[8192];
    assert(ml_icon_geometry_json(path, &index, tokens, G_N_ELEMENTS(tokens)));
    int rows = json_get(&index, 0, "icons"), count = 0, layers = 0;
    assert(rows >= 0);
    for (int i = rows + 1; i < index.count && tokens[i].parent == rows; i = json_next(&index, i)) {
        char name[96];
        assert(json_string(&index, json_get(&index, i, "name"), name, sizeof(name)) > 0);
        const MlIconGeometry *geometry = ml_icon_geometry(name, 24);
        if (!geometry) fprintf(stderr, "missing geometry for %s\n", name);
        assert(geometry && geometry->count > 0);
        for (int k = 0; k < geometry->count; k++) {
            const MlIconLayer *layer = &geometry->layers[k];
            assert(layer->mask.size == 24 && layer->mask.serial > 0 && layer->mask.pixels);
            assert(layer->height > 0 && layer->opacity > 0);
        }
        count++;
        layers += geometry->count;
    }
    g_free((char *)index.text);
    assert(count == 183 && layers > count);
    printf("%d canonical geometries, %d pigment layers\n", count, layers);
    static const char *const modes[]={"zoom","blur","slide","fade","dissolve","off"};
    for(unsigned mode=0;mode<G_N_ELEMENTS(modes);mode++){
        for(int elapsed=0;elapsed<=1100;elapsed+=25){
            char name[GG_ICON_NAME];
            snprintf(name,sizeof(name),"animation-%s-%d",modes[mode],elapsed);
            const MlIconGeometry *geometry=ml_icon_geometry(name,24);
            assert(geometry&&geometry->count>=2);
        }
    }
    const MlIconGeometry *counter=ml_icon_geometry("browser-tab-count",24);
    assert(counter&&counter->count==2);
    puts("270 animation states and the browser counter use their supplied layers");
    for (int digit = 0; digit < 11; digit++) {
        char name[GG_ICON_NAME];
        if (digit == 10) strcpy(name, "clock-mark-colon");
        else snprintf(name, sizeof(name), "clock-mark-%d", digit);
        const MlIconGeometry *geometry = ml_icon_geometry(name, 70);
        assert(geometry && geometry->count == 1);
        const GgMask *mask = &geometry->layers[0].mask;
        size_t pitch = mask->size + 2 * GG_MASK_GUTTER, covered = 0;
        for (size_t i = 0; i < pitch * pitch; i++)
            if (mask->pixels[2 * i + 1] > .5f) covered++;
        assert(covered > 10 && covered < pitch * pitch / 2);
    }
}

static void save(const char *folder, const char *name)
{
    if (!folder || !*folder) return;
    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s.ppm", folder, name);
    FILE *file = fopen(path, "wb");
    assert(file);
    fprintf(file, "P6\n%d %d\n255\n", SIZE, SIZE);
    for (int i = 0; i < SIZE * SIZE; i++) {
        uint32_t color = output[i];
        uint8_t rgb[3] = {color >> 16, color >> 8, color};
        assert(fwrite(rgb, sizeof(rgb), 1, file) == 1);
    }
    assert(fclose(file) == 0);
}

static unsigned frame(Gg *gpu, const MlIconGeometry *sign, int background, float light,
                      float height, float lift, bool reflections)
{
    for (int y = 0; y < SIZE; y++) {
        for (int x = 0; x < SIZE; x++) {
            const uint32_t base[] = {0xd2e5e0, 0x282e41, 0x12161a};
            const uint32_t stripe[] = {0x5c707f, 0xa78461, 0x647180};
            scene[y * SIZE + x] = abs(x - y / 2 - 22 - background * 8) < 3 ?
                stripe[background] : base[background];
        }
    }
    GgLook material = gg_look_default;
    material.dispersion = .15f;
    gg_upload(gpu, scene, scene, scene);
    gpu->no_surface_reflections = !reflections;
    gg_draw(gpu, &material, light, 35, .85f);
    GgIcon icon = {.x=LEFT,.y=LEFT,.clip={0,0,SIZE,SIZE},.size=ICON,.level=255,.depth=height,.lift=lift};
    snprintf(icon.name,sizeof(icon.name),"%s",sign->name);
    for (int i = 0; i < sign->count; i++) {
        const MlIconLayer *layer = &sign->layers[i];
        assert(gg_mask_draw(gpu,&layer->mask,ml_icon_geometry_pane(&icon,layer),ml_clock_glyph(icon.name)>=0));
    }
    assert(gg_out(gpu, output));
    assert(gg_glGetError() == 0);
    unsigned changed = 0;
    for (int i = 0; i < SIZE * SIZE; i++) changed += output[i] != rest[i];
    assert(output[0] == scene[0]);
    if(!strcmp(sign->name,"browser"))
        assert(output[(LEFT + 79) * SIZE + LEFT + 33] ==
               scene[(LEFT + 79) * SIZE + LEFT + 33]); /* Open space between the columns. */
    return changed;
}

static void check_app_lenses(Gg *gpu,const char *folder)
{
    unsigned coverage[APP_LENS_SYMBOL]={0};
    for(int shape=0;shape<APP_LENS_SYMBOL;shape++){
        const char *name=app_lens_ids[shape];
        const MlIconGeometry *lens=ml_icon_geometry(name,ICON);
        assert(lens&&lens->count==1);
        const GgMask *mask=&lens->layers[0].mask;
        size_t pitch=mask->size+2*GG_MASK_GUTTER;
        for(size_t i=0;i<pitch*pitch;i++)coverage[shape]+=mask->pixels[2*i+1]>.5f;
        frame(gpu,lens,0,-35,1.f,1.f,true);
        save(folder,name);
        size_t center=(size_t)(LEFT+ICON/2)*SIZE+LEFT+ICON/2;
        assert(output[center]!=scene[center]);
        size_t corner=(size_t)(LEFT+3)*SIZE+LEFT+3;
        if(shape==APP_LENS_SQUARE)assert(output[corner]!=scene[corner]);
        if(shape==APP_LENS_CIRCLE)assert(output[corner]==scene[corner]);
    }
    assert(coverage[APP_LENS_SQUARE]>coverage[APP_LENS_CONTINUOUS]&&
           coverage[APP_LENS_CONTINUOUS]>coverage[APP_LENS_CIRCLE]);
    assert(!ml_icon_geometry(app_lens_ids[APP_LENS_SYMBOL],ICON));
    printf("App lenses at %d pixels · square %u · continuous %u · circle %u · symbol only 0\n",
           ICON,coverage[APP_LENS_SQUARE],coverage[APP_LENS_CONTINUOUS],coverage[APP_LENS_CIRCLE]);
}

static float contrast(uint32_t first,uint32_t second)
{
    float a=gg_stroke_luminance(first)+.05f,b=gg_stroke_luminance(second)+.05f;
    return fmaxf(a,b)/fminf(a,b);
}

static void check_clock_contrast(Gg *gpu,const char *folder)
{
    for(unsigned gray=0;gray<256;gray++){
        uint32_t backing=gray*0x010101u,ink=0x202534u;
        uint32_t glass=gg_stroke_contrast(backing,ink,1.f);
        assert(contrast(backing,glass)>=3.f && gg_stroke_contrast(backing,ink,0.f)==ink);
    }

    static const char *themes[]={"daylight","graphite","aurora","amoled"};
    static const uint32_t backing[]={0xeee9f4,0x353439,0x424461,0x14141c};
    static const uint32_t stripe[]={0x98a3b6,0x666778,0x6a6279,0x4c4460};
    for(unsigned theme=0;theme<G_N_ELEMENTS(themes);theme++){
        for(int size=50;size<=100;size*=2){
            int origin=(SIZE-size)/2;
            const MlIconGeometry *clock=ml_icon_geometry("clock-mark-8",size);
            assert(clock&&clock->count==1);
            const GgMask *mask=&clock->layers[0].mask;
            const int pitch=size+2*GG_MASK_GUTTER;
            GgIcons icons={.count=1,.items={{.name="clock-mark-8",.x=origin,.y=origin,
                .clip={0,0,SIZE,SIZE},.size=size,.level=255,.depth=1.f,.lift=1.f}}};
            GgLook material=gg_theme_material(themes[theme],theme==0,theme==3)->look;
            float minimum=100.f;
            unsigned motion=0;
            for(int step=0;step<3;step++){
                for(int y=0;y<SIZE;y++)for(int x=0;x<SIZE;x++)
                    scene[y*SIZE+x]=abs(x-y/4-SIZE/3)<5?stripe[theme]:backing[theme];
                gg_upload(gpu,scene,scene,scene);
                gpu->no_surface_reflections=step==2;
                gg_draw(gpu,&material,step==1?130.f:-35.f,step==1?57.f:35.f,.85f);
                assert(ml_icon_glass_draw(gpu,&icons) && gg_out(gpu,output));
                for(int y=0;y<size;y++)for(int x=0;x<size;x++){
                    size_t mask_index=(size_t)(y+GG_MASK_GUTTER)*pitch+x+GG_MASK_GUTTER;
                    if(mask->pixels[2*mask_index+1]<.99f)continue;
                    size_t pixel=(size_t)(y+origin)*SIZE+x+origin;
                    minimum=fminf(minimum,contrast(scene[pixel],output[pixel]));
                    if(step==1)motion+=output[pixel]!=rest[pixel];
                }
                if(!step)memcpy(rest,output,sizeof(rest));
                char label[64];
                snprintf(label,sizeof(label),"clock-%s-%d-%d",themes[theme],size,step);
                save(folder,label);
            }
            printf("Clock %s %d px contrast %.2f:1, %u stroke pixels changed with light\n",
                   themes[theme],size,minimum,motion);
            assert(minimum>=3.f && motion>5);
        }
    }
}

int main(int argc, char **argv)
{
    assert(argc <= 2);
    const char *root = ml_material_root();
    assert(root);
    check_atlas(root);
    const MlIconGeometry *sign = ml_icon_geometry("browser", ICON);
    assert(sign && sign->count == 3 && sign->layers[0].pigment == 0x4ccbb5 &&
           sign->layers[1].pigment == 0xeeaa3a && sign->layers[2].pigment == 0x007b83);
    assert(ml_icon_geometry("gtk-compass", ICON) == sign);
    static Gg gpu;
    assert(gg_start(&gpu, SIZE, SIZE));
    assert(gg_mask_setup(&gpu));
    gg_panes(&gpu, NULL, 0, 1.f);
    const char *folder = argc == 2 ? argv[1] : NULL;
    frame(&gpu, sign, 0, -35, 1.f, 1.f, true);
    save(folder, "rest");
    memcpy(rest, output, sizeof(rest));
    unsigned hover = frame(&gpu, sign, 0, -35, 1.18f, 1.23f, true);
    save(folder, "hover");
    unsigned press = frame(&gpu, sign, 0, -35, .67f, .52f, true);
    save(folder, "press");
    unsigned release = frame(&gpu, sign, 0, -35, 1.f, 1.f, true);
    save(folder, "release");
    unsigned light = frame(&gpu, sign, 0, 130, 1.f, 1.f, true);
    save(folder, "turned-light");
    unsigned reflection = frame(&gpu, sign, 0, -35, 1.f, 1.f, false);
    save(folder, "reflections-off");
    frame(&gpu, sign, 1, -35, 1.f, 1.f, true);
    save(folder, "changed-backing");
    frame(&gpu, sign, 2, -35, 1.f, 1.f, true);
    save(folder, "dark-backing");
    assert(hover > 100 && press > 100 && release == 0 && light > 100 && reflection > 100);
    printf("%s: hover=%u press=%u release=%u turned-light=%u reflections-off=%u changed pixels\n",
           gpu.renderer, hover, press, release, light, reflection);
    const MlIconGeometry *clock=ml_icon_geometry("clock-mark-8",ICON);
    assert(clock&&clock->count==1);
    frame(&gpu,clock,0,-35,1.f,1.f,true);
    save(folder,"clock-light-backing");
    memcpy(rest,output,sizeof(rest));
    frame(&gpu,clock,2,-35,1.f,1.f,true);
    save(folder,"clock-dark-backing");
    unsigned transmitted=0;
    for(int y=0;y<ICON;y++)for(int x=0;x<ICON;x++){
        size_t local=(size_t)(y+1)*(ICON+2)+x+1, screen=(size_t)(LEFT+y)*SIZE+LEFT+x;
        if(clock->layers[0].mask.pixels[2*local+1]>.95f&&output[screen]!=rest[screen])transmitted++;
    }
    assert(transmitted>100);
    printf("Clock backing changed %u fully covered pixels\n",transmitted);
    check_clock_contrast(&gpu,folder);
    check_app_lenses(&gpu,folder);
    gg_stop(&gpu);
    return 0;
}
