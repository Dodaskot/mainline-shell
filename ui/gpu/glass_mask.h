/* SPDX-License-Identifier: MIT */
#ifndef A22X_GLASS_MASK_H
#define A22X_GLASS_MASK_H
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

/* R: signed distance in device pixels (positive inside). G: exact coverage.
   The one-pixel transparent gutter also gives contours touching the SVG
   viewport a finite distance on its inner and outer sides. */
enum { GG_MASK_GUTTER = 1, GG_MASK_MAX = 512 };
typedef struct {
    uint64_t serial;
    int size;
    const _Float16 *pixels;
} GgMask;

/* Squared Euclidean distance along one line. The lower envelope consists
   of parabolas centred on samples with a finite distance in the other axis. */
static void gg_mask_distance_line(const float *input, int count, float *output,
                                  int *sites, float *intersection)
{
    int last = -1;
    for (int q = 0; q < count; q++) {
        if (!isfinite(input[q])) continue;
        float start = -INFINITY;
        while (last >= 0) {
            int p = sites[last];
            start = .5f * (input[q] - input[p]) / (q - p) + .5f * (q + p);
            if (start > intersection[last]) break;
            last--;
        }
        ++last;
        sites[last] = q;
        intersection[last] = last ? start : -INFINITY;
    }
    if (last < 0) {
        for (int q = 0; q < count; q++) output[q] = INFINITY;
        return;
    }
    int best = 0;
    for (int q = 0; q < count; q++) {
        while (best < last && intersection[best + 1] < q) best++;
        int delta = q - sites[best];
        output[q] = input[sites[best]] + (float)(delta * delta);
    }
}

static void gg_mask_distance(const uint8_t *alpha, int stride, int size, bool inside,
                             float *field, float *work, int *sites)
{
    float *line = work + size, *edges = line + size;
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            bool within = x > 0 && y > 0 && x < size - 1 && y < size - 1;
            bool solid = within && alpha[(size_t)(y - 1) * stride + x - 1] >= 128;
            work[x] = inside == solid ? 0.f : INFINITY;
        }
        gg_mask_distance_line(work, size, field + (size_t)y * size, sites, edges);
    }
    for (int x = 0; x < size; x++) {
        for (int y = 0; y < size; y++) work[y] = field[(size_t)y * size + x];
        gg_mask_distance_line(work, size, line, sites, edges);
        for (int y = 0; y < size; y++) field[(size_t)y * size + x] = line[y];
    }
}

static inline _Float16 *gg_mask_from_alpha(const uint8_t *alpha, int stride, int pixels)
{
    if (!alpha || pixels < 1 || pixels > GG_MASK_MAX || stride < pixels) return NULL;
    int size = pixels + 2 * GG_MASK_GUTTER;
    size_t area = (size_t)size * size;
    float *fields = malloc((2 * area + 3 * (size_t)size) * sizeof(*fields));
    int *sites = malloc((size_t)size * sizeof(*sites));
    _Float16 *rg = malloc(area * 2 * sizeof(*rg));
    if (!fields || !sites || !rg) {
        free(fields);
        free(sites);
        free(rg);
        return NULL;
    }
    float *to_inside = fields, *to_outside = fields + area, *work = fields + 2 * area;
    gg_mask_distance(alpha, stride, size, true, to_inside, work, sites);
    gg_mask_distance(alpha, stride, size, false, to_outside, work, sites);
    for (int y = 0; y < size; y++) {
        for (int x = 0; x < size; x++) {
            size_t i = (size_t)y * size + x;
            unsigned a = x && y && x < size - 1 && y < size - 1 ?
                alpha[(size_t)(y - 1) * stride + x - 1] : 0;
            float coverage = a / 255.f;
            float d = a >= 128 ? sqrtf(to_outside[i]) - .5f :
                                 .5f - sqrtf(to_inside[i]);
            if (a && a < 255) d = coverage - .5f;
            rg[2 * i] = (_Float16)fmaxf(d, -size);
            rg[2 * i + 1] = (_Float16)coverage;
        }
    }
    free(sites);
    free(fields);
    return rg;
}
#endif
