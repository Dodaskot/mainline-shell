/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_CAPTION_GLASS_H
#define MAINLINE_CAPTION_GLASS_H

#include "../ui/gpu/glass_gpu_proto.h"
#include <stdbool.h>
#include <stddef.h>

struct wlr_renderer;

struct caption_glass_light {
	char theme[32];
	float azimuth, elevation, power;
	uint32_t flags;
	bool enabled, animate;
};

bool caption_glass_start(struct wlr_renderer *renderer);
void caption_glass_stop(struct wlr_renderer *renderer);
bool caption_glass_draw(int width, int height, const GgIcon *icons, size_t count,
	const struct caption_glass_light *light, bool bright, float opacity,
	const float basis[4]);

#endif
