/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include <assert.h>
#include "json_min.h"
#include "mainline_material_assets.h"
#include "icon_glass_geometry.h"
#include "gpu/glass_gpu.h"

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
    for (int i = 0; i < sign->count; i++) {
        const MlIconLayer *layer = &sign->layers[i];
        uint32_t rgb = layer->pigment;
        GgPane pane = {
            .box = {LEFT, LEFT, LEFT + ICON, LEFT + ICON},
            .clip = {0, 0, SIZE, SIZE},
            .bevel = 4, .thick = layer->height * height, .kind = layer->opacity,
            .tint = {(rgb >> 16) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, .84f},
            .body = .72f, .band = .30f, .rim = .38f, .hot = .36f,
        };
        memcpy(pane.glow, pane.tint, 3 * sizeof(float));
        pane.glow[3] = lift * 3.f;
        assert(gg_mask_draw(gpu, &layer->mask, pane));
    }
    assert(gg_out(gpu, output));
    assert(gg_glGetError() == 0);
    unsigned changed = 0;
    for (int i = 0; i < SIZE * SIZE; i++) changed += output[i] != rest[i];
    assert(output[0] == scene[0]);
    assert(output[(LEFT + 79) * SIZE + LEFT + 33] ==
           scene[(LEFT + 79) * SIZE + LEFT + 33]); /* Open space between the columns. */
    return changed;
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
    gg_stop(&gpu);
    return 0;
}
