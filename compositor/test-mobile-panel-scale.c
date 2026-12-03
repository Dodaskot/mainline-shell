/* SPDX-License-Identifier: CC0-1.0 */
#include <assert.h>

#include "mobile-panel-scale.h"

int main(void) {
	/* A22x DSI-1 reports 68x152 mm. A missing size uses the pixel fallback. */
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 1080, 2408, 68, 152) == 2);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 1080, 2408, 0, 0) == 2);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 2408, 1080, 68, 152) == 2);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 1080, 2408, 53, 118) == 2);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 1080, 2408, 12, 12) == 2);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 1080, 2408, 110, 110) == 2);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 0, 0, 65, 145) == 0);

	/* Default logical width tracks the mode even without reported dimensions. */
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 720, 1600, 0, 0) == 1);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DSI, 1440, 3200, 0, 0) == 3);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DPI, 800, 480, 105, 63) == 1);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_SPI, 600, 800, 0, 0) == 1);

	/* Internal large displays use credible mm. External ports stay at their default. */
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_eDP, 3840, 2160, 294, 165) == 2);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_eDP, 2560, 1600, 0, 0) == 0);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_LVDS, 1280, 800, 303, 189) == 1);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_HDMIA, 3840, 2160, 294, 165) == 0);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_DisplayPort, 1080, 2408, 0, 0) == 0);
	assert(mobile_panel_scale(DRM_MODE_CONNECTOR_Unknown, 1080, 2408, 0, 0) == 0);
}
