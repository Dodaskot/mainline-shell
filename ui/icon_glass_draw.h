/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_ICON_GLASS_DRAW_H
#define MAINLINE_ICON_GLASS_DRAW_H
#include "gpu/glass_gpu.h"
#include "icon_glass_geometry.h"

static bool ml_icon_glass_draw(Gg *gpu, const GgIcons *icons)
{
    if (icons->count > GG_ICON_INSTANCES) return false;
    for (unsigned i = 0; i < icons->count; i++) {
        const GgIcon *icon = &icons->items[i];
        if (!memchr(icon->name, 0, sizeof(icon->name)) || icon->level > 255 ||
            !(icon->depth > 0 && icon->depth <= 2) ||
            !(icon->lift > 0 && icon->lift <= 2)) return false;
        const MlIconGeometry *geometry = ml_icon_geometry(icon->name, icon->size);
        if (!geometry) return false;
        bool clock = ml_clock_glyph(icon->name) >= 0;
        for (int k = 0; k < geometry->count; k++) {
            const MlIconLayer *layer = &geometry->layers[k];
            if (!gg_mask_draw(gpu, &layer->mask, ml_icon_geometry_pane(icon, layer), clock))
                return false;
        }
    }
    return true;
}
#endif
