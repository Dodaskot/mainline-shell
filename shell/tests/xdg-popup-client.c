/* SPDX-License-Identifier: MIT */
/* Test client for positioner operations inaccessible through GTK's API. */
#define _GNU_SOURCE
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client.h"
#include "xdg-decoration-client.h"
#include "wlr-layer-shell-client.h"

static struct wl_display *display;
static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct xdg_wm_base *wm;
static struct zxdg_decoration_manager_v1 *decorations;
static struct zwlr_layer_shell_v1 *layer_shell;
static struct wl_output *layer_output;
static const char *target_output;

struct view {
	struct wl_surface *surface;
	struct xdg_surface *xdg;
	struct xdg_popup *popup;
	const char *label;
	int x, y, width, height;
	uint32_t color;
};

static struct view parent = {.label = "parent", .width = 560, .height = 310, .color = 0xff314c59};
static struct view menu = {.label = "menu", .width = 170, .height = 112, .color = 0xffdb2359};
static struct view child = {.label = "nested", .width = 122, .height = 90, .color = 0xff22c869};
static struct zwlr_layer_surface_v1 *layer;

static void output_name(void *data, struct wl_output *output, const char *name) {
	if (target_output && !strcmp(name, target_output)) layer_output = output;
}

static void output_geometry(void *data, struct wl_output *output, int32_t x, int32_t y,
		int32_t width, int32_t height, int32_t subpixel, const char *make, const char *model,
		int32_t transform) {}
static void output_mode(void *data, struct wl_output *output, uint32_t flags,
		int32_t width, int32_t height, int32_t refresh) {}
static void output_done(void *data, struct wl_output *output) {}
static void output_scale(void *data, struct wl_output *output, int32_t scale) {}
static void output_description(void *data, struct wl_output *output, const char *description) {}

static const struct wl_output_listener output_events = {
	.geometry = output_geometry, .mode = output_mode, .done = output_done, .scale = output_scale,
	.name = output_name, .description = output_description,
};

static void global(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	if (!strcmp(interface, "wl_compositor")) compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 4);
	else if (!strcmp(interface, "wl_shm")) shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	else if (!strcmp(interface, "xdg_wm_base")) wm = wl_registry_bind(registry, name, &xdg_wm_base_interface, version < 3 ? version : 3);
	else if (!strcmp(interface, "zxdg_decoration_manager_v1"))
		decorations = wl_registry_bind(registry, name, &zxdg_decoration_manager_v1_interface, 1);
	else if (!strcmp(interface, "zwlr_layer_shell_v1"))
		layer_shell = wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, 1);
	else if (target_output && !strcmp(interface, "wl_output") && version >= 4) {
		struct wl_output *output = wl_registry_bind(registry, name, &wl_output_interface, 4);
		wl_output_add_listener(output, &output_events, NULL);
	}
}

static void global_remove(void *data, struct wl_registry *registry, uint32_t name) {}
static const struct wl_registry_listener registry_events = {.global = global, .global_remove = global_remove};

static void ping(void *data, struct xdg_wm_base *base, uint32_t serial) { xdg_wm_base_pong(base, serial); }
static const struct xdg_wm_base_listener wm_events = {.ping = ping};

static void release(void *data, struct wl_buffer *buffer) { wl_buffer_destroy(buffer); }
static const struct wl_buffer_listener buffer_events = {.release = release};

static void paint(const struct view *view) {
	int count = view->width * view->height;
	int size = count * 4;
	int fd = memfd_create("mainline-popup-fixture", MFD_CLOEXEC);
	if (fd < 0 || ftruncate(fd, size) < 0) exit(1);
	uint32_t *pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (pixels == MAP_FAILED) exit(1);
	for (int pos = 0; pos < count; ++pos) pixels[pos] = view->color;
	struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, size);
	struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, view->width, view->height,
		view->width * 4, WL_SHM_FORMAT_XRGB8888);
	wl_buffer_add_listener(buffer, &buffer_events, NULL);
	wl_shm_pool_destroy(pool);
	munmap(pixels, size);
	close(fd);
	if (view->xdg) xdg_surface_set_window_geometry(view->xdg, 0, 0, view->width, view->height);
	wl_surface_attach(view->surface, buffer, 0, 0);
	wl_surface_damage_buffer(view->surface, 0, 0, view->width, view->height);
	wl_surface_commit(view->surface);
	printf("commit %s %d %d %d %d\n", view->label, view->x, view->y, view->width, view->height);
}

static void surface_configure(void *data, struct xdg_surface *surface, uint32_t serial) {
	xdg_surface_ack_configure(surface, serial);
	paint(data);
}
static const struct xdg_surface_listener surface_events = {.configure = surface_configure};

static void toplevel_configure(void *data, struct xdg_toplevel *toplevel, int32_t width,
		int32_t height, struct wl_array *states) {
	if (width > 0) parent.width = width;
	if (height > 0) parent.height = height;
}
static void toplevel_close(void *data, struct xdg_toplevel *toplevel) { exit(0); }
static const struct xdg_toplevel_listener toplevel_events = {
	.configure = toplevel_configure, .close = toplevel_close,
};

static void decoration_configure(void *data, struct zxdg_toplevel_decoration_v1 *decoration, uint32_t mode) {}
static const struct zxdg_toplevel_decoration_v1_listener decoration_events = {.configure = decoration_configure};

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *surface, uint32_t serial,
		uint32_t width, uint32_t height) {
	parent.width = width;
	parent.height = height;
	zwlr_layer_surface_v1_ack_configure(surface, serial);
	paint(&parent);
}
static void layer_closed(void *data, struct zwlr_layer_surface_v1 *surface) { puts("closed layer"); }
static const struct zwlr_layer_surface_v1_listener layer_events = {
	.configure = layer_configure, .closed = layer_closed,
};

static void popup_configure(void *data, struct xdg_popup *popup, int32_t x, int32_t y, int32_t width,
		int32_t height) {
	struct view *view = data;
	view->x = x; view->y = y; view->width = width; view->height = height;
}
static void popup_done(void *data, struct xdg_popup *popup) {
	printf("done %s\n", ((struct view *)data)->label);
}
static void popup_repositioned(void *data, struct xdg_popup *popup, uint32_t token) {
	printf("repositioned %s %u\n", ((struct view *)data)->label, token);
}
static const struct xdg_popup_listener popup_events = {
	.configure = popup_configure, .popup_done = popup_done, .repositioned = popup_repositioned,
};

static struct xdg_positioner *positioner(const struct view *view, int x, int y) {
	struct xdg_positioner *pos = xdg_wm_base_create_positioner(wm);
	xdg_positioner_set_size(pos, view->width, view->height);
	xdg_positioner_set_anchor_rect(pos, x, y, 4, 4);
	xdg_positioner_set_anchor(pos, XDG_POSITIONER_ANCHOR_BOTTOM_RIGHT);
	xdg_positioner_set_gravity(pos, XDG_POSITIONER_GRAVITY_BOTTOM_RIGHT);
	xdg_positioner_set_constraint_adjustment(pos, XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_X |
		XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_FLIP_Y | XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_X |
		XDG_POSITIONER_CONSTRAINT_ADJUSTMENT_SLIDE_Y);
	return pos;
}

static void attach_xdg(struct view *view) {
	view->surface = wl_compositor_create_surface(compositor);
	view->xdg = xdg_wm_base_get_xdg_surface(wm, view->surface);
	xdg_surface_add_listener(view->xdg, &surface_events, view);
}

static void open_popup(struct view *view, struct view *owner, int x, int y) {
	struct xdg_positioner *pos = positioner(view, x, y);
	attach_xdg(view);
	view->popup = xdg_surface_get_popup(view->xdg, owner->xdg, pos);
	xdg_popup_add_listener(view->popup, &popup_events, view);
	if (owner == &parent && layer) zwlr_layer_surface_v1_get_popup(layer, view->popup);
	xdg_positioner_destroy(pos);
	wl_surface_commit(view->surface);
}

static void close_popup(struct view *view) {
	if (!view->popup) return;
	xdg_popup_destroy(view->popup);
	xdg_surface_destroy(view->xdg);
	wl_surface_destroy(view->surface);
	view->popup = NULL;
}

static void command(const char *line) {
	int x, y;
	if (sscanf(line, "open %d %d", &x, &y) == 2 && !menu.popup) {
		open_popup(&menu, &parent, x, y);
	} else if (sscanf(line, "nested %d %d", &x, &y) == 2 && menu.popup && !child.popup) {
		open_popup(&child, &menu, x, y);
	} else if (sscanf(line, "shift %d %d", &x, &y) == 2 && menu.popup && !child.popup) {
		struct xdg_positioner *pos = positioner(&menu, x, y);
		xdg_popup_reposition(menu.popup, pos, 41);
		xdg_positioner_destroy(pos);
	} else if (!strcmp(line, "reset\n")) {
		close_popup(&child);
		close_popup(&menu);
		puts("reset");
	} else {
		exit(2);
	}
}

int main(int argc, char **argv) {
	if (argc > 2) return 2;
	target_output = argc == 2 ? argv[1] : NULL;
	setvbuf(stdout, NULL, _IOLBF, 0);
	display = wl_display_connect(NULL);
	if (!display) return 1;
	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &registry_events, NULL);
	if (wl_display_roundtrip(display) < 0 || wl_display_roundtrip(display) < 0 ||
			!compositor || !shm || !wm || xdg_wm_base_get_version(wm) < 3) return 1;
	xdg_wm_base_add_listener(wm, &wm_events, NULL);
	if (target_output) {
		if (!layer_shell || !layer_output) return 1;
		parent.surface = wl_compositor_create_surface(compositor);
		layer = zwlr_layer_shell_v1_get_layer_surface(layer_shell, parent.surface, layer_output,
			ZWLR_LAYER_SHELL_V1_LAYER_TOP, "qa-xdg-edge");
		zwlr_layer_surface_v1_add_listener(layer, &layer_events, NULL);
		zwlr_layer_surface_v1_set_size(layer, 65, 36);
		zwlr_layer_surface_v1_set_anchor(layer, ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
			ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
	} else {
		if (!decorations) return 1;
		attach_xdg(&parent);
		struct xdg_toplevel *toplevel = xdg_surface_get_toplevel(parent.xdg);
		xdg_toplevel_add_listener(toplevel, &toplevel_events, NULL);
		xdg_toplevel_set_title(toplevel, "Mainline XDG protocol fixture");
		xdg_toplevel_set_app_id(toplevel, "mainline.test.xdg-popup");
		struct zxdg_toplevel_decoration_v1 *decoration =
			zxdg_decoration_manager_v1_get_toplevel_decoration(decorations, toplevel);
		zxdg_toplevel_decoration_v1_add_listener(decoration, &decoration_events, NULL);
		zxdg_toplevel_decoration_v1_set_mode(decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	}
	wl_surface_commit(parent.surface);
	struct pollfd fds[] = {{wl_display_get_fd(display), POLLIN, 0}, {STDIN_FILENO, POLLIN, 0}};
	while (wl_display_dispatch_pending(display) >= 0 && wl_display_flush(display) >= 0) {
		if (poll(fds, 2, -1) < 0) return 1;
		if (fds[0].revents && wl_display_dispatch(display) < 0) return 1;
		if (fds[1].revents) {
			char line[128];
			if (!fgets(line, sizeof(line), stdin)) return 0;
			command(line);
		}
	}
	return 1;
}
