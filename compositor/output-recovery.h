/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_OUTPUT_RECOVERY_H
#define MAINLINE_OUTPUT_RECOVERY_H

#include <strings.h>

struct parked_window {
	char *connector, *make, *model, *serial;
	bool connector_bound;
	uint32_t workspace, active_workspace;
	struct wlr_box area, geometry;
};

static void clear_parked_window(struct mainline_toplevel *window) {
	struct parked_window *parked = window->parked;
	if (!parked) {
		return;
	}
	free(parked->connector);
	free(parked->make);
	free(parked->model);
	free(parked->serial);
	free(parked);
	window->parked = NULL;
}

static const char *output_identity_field(const char *text) {
	return !text || !strcasecmp(text, "unknown") || !strcasecmp(text, "none") ||
		!strcasecmp(text, "unspecified") || !strcmp(text, "0") ||
		!strcasecmp(text, "0x00000000") ? "" : text;
}

static bool matching_output(const struct parked_window *parked, const struct wlr_output *output) {
	return !strcmp(parked->make, output_identity_field(output->make)) &&
		!strcmp(parked->model, output_identity_field(output->model)) &&
		!strcmp(parked->serial, output_identity_field(output->serial));
}

static bool output_identity_ambiguous(struct mainline_server *server,
		const struct parked_window *parked, const struct wlr_output *output) {
	struct mainline_output *other;
	wl_list_for_each(other, &server->outputs, link) {
		if (other->wlr_output != output && matching_output(parked, other->wlr_output)) {
			return true;
		}
	}
	return false;
}

static void remember_window_output(struct mainline_toplevel *window) {
	struct mainline_output *home = window->output;
	if (!home || home->server->mobile || window->parked) {
		return;
	}
	struct parked_window *parked = calloc(1, sizeof(*parked));
	if (!parked) {
		return;
	}
	window->parked = parked;
	struct wlr_output *output = home->wlr_output;
	parked->connector = strdup(output->name);
	parked->make = strdup(output_identity_field(output->make));
	parked->model = strdup(output_identity_field(output->model));
	parked->serial = strdup(output_identity_field(output->serial));
	if (!parked->connector || !parked->make || !parked->model || !parked->serial) {
		clear_parked_window(window);
		return;
	}
	parked->connector_bound = (!*parked->make && !*parked->model && !*parked->serial) ||
		output_identity_ambiguous(home->server, parked, output);
	parked->workspace = window->workspace;
	parked->active_workspace = home->active_workspace;
	parked->area = home->usable;
	parked->geometry = window->restored;
	if (!window->maximized && !window->fullscreen) {
		parked->geometry = window->xdg_toplevel->base->geometry;
		parked->geometry.x = window->scene_tree->node.x;
		parked->geometry.y = window->scene_tree->node.y;
	}
}

static void fit_parked_window(struct mainline_toplevel *window, const struct wlr_box *previous,
		struct wlr_box geometry) {
	const struct wlr_box *area = &window->output->usable;
	if (area->width <= 0 || area->height <= 0) {
		return;
	}
	relocate_window_box(window, &geometry, previous, area);
	if (window->maximized || window->fullscreen) {
		window->restored = geometry;
		update_window_layout(window);
		return;
	}
	if (geometry.width > area->width) {
		geometry.width = area->width;
	}
	int available = area->height - window_decoration_height(window);
	if (available > 0 && geometry.height > available) {
		geometry.height = available;
	}
	const struct wlr_box *current = &window->xdg_toplevel->base->geometry;
	if (geometry.width > 0 && geometry.height > 0 &&
			(geometry.width != current->width || geometry.height != current->height)) {
		wlr_xdg_toplevel_set_size(window->xdg_toplevel, geometry.width, geometry.height);
	}
	wlr_scene_node_set_position(&window->scene_tree->node, geometry.x, geometry.y);
}

static void evacuate_window(struct mainline_toplevel *window, struct mainline_output *fallback) {
	if (window->output == fallback) {
		return;
	}
	remember_window_output(window);
	if (window->server->grabbed_toplevel == window) {
		reset_cursor_mode(window->server);
	}
	attach_output(window, fallback);
	if (fallback && window->parked) {
		fit_parked_window(window, &window->parked->area, window->parked->geometry);
	} else {
		center_window(window);
		update_window_layout(window);
	}
}

static bool restore_parked_windows(struct mainline_server *server) {
	bool restored = false;
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (!output->wlr_output->enabled || output->usable.width <= 0 || output->usable.height <= 0) {
			continue;
		}
		bool occupied = false;
		struct mainline_toplevel *window;
		wl_list_for_each(window, &server->toplevels, link) {
			occupied |= window->output == output;
		}
		wl_list_for_each(window, &server->toplevels, link) {
			struct parked_window *parked = window->parked;
			if (!parked || !matching_output(parked, output->wlr_output)) {
				continue;
			}
			if (strcmp(parked->connector, output->wlr_output->name) &&
					(parked->connector_bound || output_identity_ambiguous(server, parked, output->wlr_output))) {
				continue;
			}
			attach_output(window, output);
			window->workspace = parked->workspace;
			workspace_place_window(window);
			if (workspace_available(output) && (window == server->focused || !occupied)) {
				workspace_set_active(output, window == server->focused ?
					window->workspace : parked->active_workspace);
			}
			if (window == server->focused) {
				server->active_output = output;
			}
			fit_parked_window(window, &parked->area, parked->geometry);
			clear_parked_window(window);
			occupied = restored = true;
		}
	}
	struct mainline_output *fallback = preferred_output(server);
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (!window->output && fallback) {
			evacuate_window(window, fallback);
			restored = true;
		}
	}
	return restored;
}

#endif
