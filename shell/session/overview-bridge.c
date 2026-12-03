/* SPDX-License-Identifier: MIT */
#include <gdk/gdkwayland.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <wayland-client.h>

#include "mainline-overview-v1.client.h"

struct overview_bridge {
	struct wl_registry *registry;
	struct mainline_overview_v1 *manager;
	struct mainline_overview_view_v1 *view;
	struct wl_surface *surface;
	uint32_t name;
};

struct overview_geometry {
	uint32_t id;
	int32_t x, y, width, height;
};

static void global_added(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	struct overview_bridge *bridge = data;
	(void)version;
	if (!bridge->manager && strcmp(interface, mainline_overview_v1_interface.name) == 0) {
		bridge->manager = wl_registry_bind(registry, name, &mainline_overview_v1_interface, 1);
		bridge->name = name;
	}
}

void overview_bridge_clear(struct overview_bridge *bridge) {
	if (bridge->view) {
		mainline_overview_view_v1_destroy(bridge->view);
	}
	bridge->view = NULL;
	bridge->surface = NULL;
}

static void global_removed(void *data, struct wl_registry *registry, uint32_t name) {
	struct overview_bridge *bridge = data;
	(void)registry;
	if (bridge->manager && bridge->name == name) {
		overview_bridge_clear(bridge);
		mainline_overview_v1_destroy(bridge->manager);
		bridge->manager = NULL;
	}
}

static const struct wl_registry_listener registry_listener = {
	.global = global_added,
	.global_remove = global_removed,
};

struct overview_bridge *overview_bridge_new(void) {
	GdkDisplay *display = gdk_display_get_default();
	if (!GDK_IS_WAYLAND_DISPLAY(display)) {
		return NULL;
	}
	struct wl_display *connection = gdk_wayland_display_get_wl_display(display);
	struct overview_bridge *bridge = g_new0(struct overview_bridge, 1);
	/* GDK owns this connection and dispatches its default queue. */
	bridge->registry = wl_display_get_registry(connection);
	if (!bridge->registry) {
		g_free(bridge);
		return NULL;
	}
	wl_registry_add_listener(bridge->registry, &registry_listener, bridge);
	wl_display_flush(connection);
	return bridge;
}

bool overview_bridge_ready(struct overview_bridge *bridge) {
	return bridge->manager != NULL;
}

bool overview_bridge_update(struct overview_bridge *bridge, GdkWindow *window,
		const struct overview_geometry *slots, size_t count) {
	if (!bridge->manager || !GDK_IS_WAYLAND_WINDOW(window)) {
		return false;
	}
	struct wl_surface *surface = gdk_wayland_window_get_wl_surface(window);
	if (!surface) {
		return false;
	}
	if (surface != bridge->surface) {
		overview_bridge_clear(bridge);
		bridge->view = mainline_overview_v1_get_view(bridge->manager, surface);
		bridge->surface = surface;
	}
	if (!bridge->view) {
		return false;
	}
	for (size_t i = 0; i < count; i++) {
		mainline_overview_view_v1_set_slot(bridge->view, slots[i].id,
			slots[i].x, slots[i].y, slots[i].width, slots[i].height);
	}
	mainline_overview_view_v1_commit(bridge->view);
	return true;
}

void overview_bridge_free(struct overview_bridge *bridge) {
	overview_bridge_clear(bridge);
	if (bridge->manager) {
		mainline_overview_v1_destroy(bridge->manager);
	}
	wl_registry_destroy(bridge->registry);
	g_free(bridge);
}
