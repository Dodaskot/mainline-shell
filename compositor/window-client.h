/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_WINDOW_CLIENT_H
#define MAINLINE_WINDOW_CLIENT_H

static const char *window_title(struct mainline_toplevel *window) {
	const char *title = window->xdg_toplevel ? window->xdg_toplevel->title : NULL;
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		title = window->x11->title;
		return title && g_utf8_validate(title, -1, NULL) ? title : "";
	}
#endif
	return title ? title : "";
}

static const char *window_app_id(struct mainline_toplevel *window) {
	const char *app = window->xdg_toplevel ? window->xdg_toplevel->app_id : NULL;
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		app = window->x11->class;
		return app && g_utf8_validate(app, -1, NULL) ? app : "";
	}
#endif
	return app ? app : "";
}

static pid_t window_pid(struct mainline_toplevel *window) {
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		return window->x11->pid;
	}
#endif
	pid_t pid = 0;
	wl_client_get_credentials(wl_resource_get_client(window->surface->resource), &pid, NULL, NULL);
	return pid;
}

static struct wlr_box window_geometry(const struct mainline_toplevel *window) {
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		return (struct wlr_box){.width = window->surface->current.width,
			.height = window->surface->current.height};
	}
#endif
	return window->xdg_toplevel->base->geometry;
}

static struct wlr_box window_requested_geometry(const struct mainline_toplevel *window) {
	struct wlr_box geometry = window_geometry(window);
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		geometry.width = window->x11->width;
		geometry.height = window->x11->height;
		return geometry;
	}
#endif
	const struct wlr_xdg_toplevel_configure *scheduled = &window->xdg_toplevel->scheduled;
	if (scheduled->width > 0) {
		geometry.width = scheduled->width;
	}
	if (scheduled->height > 0) {
		geometry.height = scheduled->height;
	}
	return geometry;
}

static struct wlr_box window_size_limits(const struct mainline_toplevel *window, bool maximum) {
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		const xcb_size_hints_t *hints = window->x11->size_hints;
		if (hints && maximum && (hints->flags & XCB_ICCCM_SIZE_HINT_P_MAX_SIZE)) {
			return (struct wlr_box){.width = hints->max_width, .height = hints->max_height};
		}
		if (hints && !maximum && (hints->flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE)) {
			return (struct wlr_box){.width = hints->min_width, .height = hints->min_height};
		}
		return (struct wlr_box){0};
	}
#endif
	const struct wlr_xdg_toplevel_state *limits = &window->xdg_toplevel->current;
	return maximum ? (struct wlr_box){.width = limits->max_width, .height = limits->max_height}
		: (struct wlr_box){.width = limits->min_width, .height = limits->min_height};
}

static bool window_initialized(const struct mainline_toplevel *window) {
	return window->xdg_toplevel ? window->xdg_toplevel->base->initialized : window->surface != NULL;
}

#ifdef MAINLINE_HAS_XWAYLAND
static int xwayland_coordinate(int offset) {
	return offset < INT16_MIN ? INT16_MIN : offset > INT16_MAX ? INT16_MAX : offset;
}

static void xwayland_configure(struct mainline_toplevel *window, int width, int height) {
	int x, y;
	wlr_scene_node_coords(&window->scene_tree->node, &x, &y);
	x = xwayland_coordinate(x);
	y = xwayland_coordinate(y);
	if ((window->x11->x != x || window->x11->y != y) && window->surface &&
			window->server->seat->pointer_state.focused_surface == window->surface) {
		window->server->pointer_rebase = true;
	}
	wlr_xwayland_surface_configure(window->x11, x, y,
		width < 1 ? 1 : width > UINT16_MAX ? UINT16_MAX : width,
		height < 1 ? 1 : height > UINT16_MAX ? UINT16_MAX : height);
}
#endif

static void window_set_position(struct mainline_toplevel *window, int x, int y) {
	wlr_scene_node_set_position(&window->scene_tree->node, x, y);
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11 && (window->x11->x != xwayland_coordinate(x) || window->x11->y != xwayland_coordinate(y))) {
		xwayland_configure(window, window->x11->width, window->x11->height);
		xwayland_reposition_popups(window);
	}
#endif
}

static uint32_t window_set_size(struct mainline_toplevel *window, int width, int height) {
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		xwayland_configure(window, width, height);
		return 0;
	}
#endif
	return wlr_xdg_toplevel_set_size(window->xdg_toplevel, width, height);
}

static void window_set_activated(struct mainline_toplevel *window, bool active) {
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		wlr_xwayland_surface_activate(window->x11, active);
		if (active) {
			wlr_xwayland_surface_restack(window->x11, NULL, XCB_STACK_MODE_ABOVE);
		}
		return;
	}
#endif
	wlr_xdg_toplevel_set_activated(window->xdg_toplevel, active);
}

static void window_apply_state(struct mainline_toplevel *window) {
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		wlr_xwayland_surface_set_fullscreen(window->x11, window->fullscreen);
		wlr_xwayland_surface_set_maximized(window->x11, window->maximized, window->maximized);
		return;
	}
#endif
	wlr_xdg_toplevel_set_maximized(window->xdg_toplevel, window->maximized);
	wlr_xdg_toplevel_set_fullscreen(window->xdg_toplevel, window->fullscreen);
}

static void window_send_close(struct mainline_toplevel *window) {
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		wlr_xwayland_surface_close(window->x11);
		return;
	}
#endif
	wlr_xdg_toplevel_send_close(window->xdg_toplevel);
}

#endif
