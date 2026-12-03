/* SPDX-License-Identifier: CC0-1.0 */
#ifndef MAINLINE_MOBILE_PANEL_SCALE_H
#define MAINLINE_MOBILE_PANEL_SCALE_H

#include <stdbool.h>
#include <stdint.h>
#include <xf86drmMode.h>

/* Zero leaves the backend scale alone. The mode stays at its native timing. */
static inline int mobile_panel_scale(uint32_t connector, int width, int height,
		uint32_t mm_width, uint32_t mm_height) {
	bool embedded = connector == DRM_MODE_CONNECTOR_DSI ||
		connector == DRM_MODE_CONNECTOR_DPI || connector == DRM_MODE_CONNECTOR_SPI;
	if (!embedded && connector != DRM_MODE_CONNECTOR_eDP && connector != DRM_MODE_CONNECTOR_LVDS) {
		return 0;
	}
	if (width <= 0 || height <= 0) {
		return 0;
	}

	int short_pixels = width < height ? width : height;
	int long_pixels = width > height ? width : height;
	uint32_t short_mm = mm_width < mm_height ? mm_width : mm_height;
	uint32_t long_mm = mm_width > mm_height ? mm_width : mm_height;
	int scale;
	/* Reject placeholder sizes and an aspect ratio inconsistent with the mode.
	 * Sort dimensions independently because panel geometry can be rotated. */
	double pixel_shape = (double)long_pixels * short_mm;
	double physical_shape = (double)short_pixels * long_mm;
	if (short_mm >= 40 && long_mm <= 500 &&
			pixel_shape >= .8 * physical_shape && pixel_shape <= 1.25 * physical_shape) {
		const double logical_dpi = 170;
		scale = (int)(short_pixels * 25.4 / (short_mm * logical_dpi) + .5);
	} else if (embedded) {
		/* Embedded panel drivers may give us pixels and zero millimetres. */
		const int logical_short = 480;
		scale = (int)(((int64_t)short_pixels + logical_short / 2) / logical_short);
	} else {
		return 0;
	}

	/* Keep enough logical width for the mobile layout at integer scales. */
	int viewport_limit = short_pixels / 400;
	if (scale > viewport_limit) {
		scale = viewport_limit;
	}
	if (scale > 4) {
		scale = 4;
	}
	return scale > 1 ? scale : 1;
}

#endif
