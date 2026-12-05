/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_OVERVIEW_PREVIEW_H
#define MAINLINE_OVERVIEW_PREVIEW_H

#include "mainline-overview-v1.server.h"

enum { OVERVIEW_SLOTS = 12, OVERVIEW_FRAME_MS = 34, OVERVIEW_MAX_PIXELS = 32 * 1024 * 1024 };

struct overview_slot {
	struct wlr_box box;
	uint32_t id;
};

struct overview_image {
	struct wlr_scene_buffer *scene;
	struct overview_slot slot;
	uint32_t sequence;
};

struct overview_view {
	struct mainline_server *server;
	struct wlr_layer_surface_v1 *surface;
	struct wl_resource *resource;
	struct wlr_scene_tree *tree;
	struct wl_listener tree_destroy, surface_destroy, map, unmap;
	struct overview_slot pending[OVERVIEW_SLOTS];
	size_t pending_count;
	struct overview_image images[OVERVIEW_SLOTS];
};

/* Only the mapped overview owns the compositor preview tree. Other outputs may
 * already have requested their own view while the old popup is being dismissed. */
static void overview_clear(struct overview_view *view) {
	if (view->tree) {
		wlr_scene_node_destroy(&view->tree->node);
	}
	view->pending_count = 0;
	memset(view->images, 0, sizeof(view->images));
	if (view->server->overview == view) {
		wl_event_source_timer_update(view->server->overview_timer, 0);
	}
}

static void overview_reset(struct mainline_server *server) {
	if (server->overview) {
		overview_clear(server->overview);
	}
}

static void overview_tree_destroy(struct wl_listener *listener, void *data) {
	struct overview_view *view = wl_container_of(listener, view, tree_destroy);
	wl_list_remove(&view->tree_destroy.link);
	view->tree = NULL;
	for (size_t i = 0; i < OVERVIEW_SLOTS; i++) {
		view->images[i].scene = NULL;
	}
}

static void overview_surface_destroy(struct wl_listener *listener, void *data) {
	struct overview_view *view = wl_container_of(listener, view, surface_destroy);
	overview_clear(view);
	if (view->server->overview == view) {
		view->server->overview = NULL;
	}
	wl_list_remove(&view->map.link);
	wl_list_remove(&view->unmap.link);
	view->surface = NULL;
	wl_list_remove(&view->surface_destroy.link);
}

static bool overview_layer_ready(struct overview_view *view) {
	struct wlr_layer_surface_v1 *surface = view->surface;
	return !view->server->locked && surface && surface->data && surface->surface->mapped &&
		surface->output && surface->output->enabled;
}

static struct mainline_toplevel *overview_window(struct mainline_server *server, uint32_t id) {
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (window->id == id && window->surface && window->surface->mapped &&
				(!window->output || window->output->wlr_output->enabled)) {
			return window;
		}
	}
	return NULL;
}

static void overview_drop_image(struct overview_image *image) {
	if (image->scene) {
		wlr_scene_node_destroy(&image->scene->node);
		image->scene = NULL;
	}
}

static void overview_drop_window(struct mainline_toplevel *window) {
	struct overview_view *view = window->server->overview;
	if (!view) {
		return;
	}
	for (size_t i = 0; i < OVERVIEW_SLOTS; i++) {
		if (view->images[i].slot.id == window->id) {
			overview_drop_image(&view->images[i]);
			view->images[i].slot.id = 0;
		}
	}
}

static void overview_output_removed(struct mainline_server *server, struct wlr_output *output) {
	struct overview_view *view = server->overview;
	if (!view) {
		return;
	}
	if (view->surface && view->surface->output == output) {
		overview_reset(server);
		return;
	}
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (window->output && window->output->wlr_output == output) {
			overview_drop_window(window);
		}
	}
}

static bool overview_update_image(struct overview_view *view, struct overview_image *image) {
	struct wlr_surface *target = view->surface->surface;
	const struct wlr_box *slot = &image->slot.box;
	struct mainline_toplevel *window = overview_window(view->server, image->slot.id);
	struct wlr_surface *source = window ? window->surface : NULL;
	struct wlr_buffer *buffer = source && source->buffer ? &source->buffer->base : NULL;
	if (!buffer || (uint64_t)buffer->width * (uint64_t)buffer->height > OVERVIEW_MAX_PIXELS ||
			slot->x >= target->current.width || slot->width > target->current.width - slot->x ||
			slot->y >= target->current.height || slot->height > target->current.height - slot->y ||
			source->current.width <= 0 || source->current.height <= 0) {
		overview_drop_image(image);
		return false;
	}
	if (image->scene && image->scene->buffer == buffer && image->sequence == source->current.seq) {
		return true;
	}
	if (!image->scene) {
		image->scene = wlr_scene_buffer_create(view->tree, NULL);
		if (!image->scene) {
			return false;
		}
		image->scene->point_accepts_input = snapshot_accepts_input;
		wlr_scene_buffer_set_filter_mode(image->scene, WLR_SCALE_FILTER_BILINEAR);
	}
	double scale_x = (double)slot->width / source->current.width;
	double scale_y = (double)slot->height / source->current.height;
	double scale = scale_x < scale_y ? scale_x : scale_y;
	int width = (int)(source->current.width * scale + .5);
	int height = (int)(source->current.height * scale + .5);
	struct wlr_fbox crop;
	wlr_surface_get_buffer_source_box(source, &crop);
	wlr_scene_node_set_position(&image->scene->node,
		slot->x + (slot->width - width) / 2, slot->y + (slot->height - height) / 2);
	wlr_scene_buffer_set_source_box(image->scene, &crop);
	wlr_scene_buffer_set_dest_size(image->scene, width > 0 ? width : 1, height > 0 ? height : 1);
	wlr_scene_buffer_set_transform(image->scene, source->current.transform);
	wlr_scene_buffer_set_buffer(image->scene, buffer);
	image->sequence = source->current.seq;
	return true;
}

static bool overview_ensure_tree(struct overview_view *view) {
	if (view->tree) {
		return true;
	}
	struct mainline_layer *layer = view->surface->data;
	struct wlr_scene_tree *parent = layer->scene->tree;
	struct wlr_scene_node *node, *base = NULL;
	wl_list_for_each(node, &parent->children, link) {
		if (!layer->glass.marker || node != &layer->glass.marker->node) {
			base = node;
			break;
		}
	}
	view->tree = wlr_scene_tree_create(parent);
	if (!view->tree) {
		return false;
	}
	if (base) {
		/* The renderer paints the cards beneath the live client buffers. */
		wlr_scene_node_place_above(&view->tree->node, base);
	}
	view->tree_destroy.notify = overview_tree_destroy;
	wl_signal_add(&view->tree->node.events.destroy, &view->tree_destroy);
	return true;
}

static int overview_tick(void *data) {
	struct mainline_server *server = data;
	struct overview_view *view = server->overview;
	if (!view || !overview_layer_ready(view)) {
		return 0;
	}
	bool active = false;
	for (size_t i = 0; i < OVERVIEW_SLOTS; i++) {
		if (!view->images[i].slot.id) {
			continue;
		}
		if (!overview_ensure_tree(view)) {
			return 0;
		}
		overview_update_image(view, &view->images[i]);
		active = true;
	}
	if (active) {
		wl_event_source_timer_update(server->overview_timer, OVERVIEW_FRAME_MS);
	}
	return 0;
}

static void overview_map(struct wl_listener *listener, void *data) {
	struct overview_view *view = wl_container_of(listener, view, map);
	struct mainline_server *server = view->server;
	if (server->overview != view) {
		overview_reset(server);
		server->overview = view;
	}
	overview_tick(server);
}

static void overview_unmap(struct wl_listener *listener, void *data) {
	struct overview_view *view = wl_container_of(listener, view, unmap);
	overview_clear(view);
	if (view->server->overview == view) {
		view->server->overview = NULL;
	}
}

static void overview_frame_done(struct mainline_output *output, const struct timespec *now) {
	struct overview_view *view = output->server->overview;
	if (!view || !view->tree || !overview_layer_ready(view) ||
			view->surface->output != output->wlr_output) {
		return;
	}
	for (size_t i = 0; i < OVERVIEW_SLOTS; i++) {
		struct overview_image *image = &view->images[i];
		if (!image->scene || !image->scene->primary_output) {
			continue;
		}
		struct mainline_toplevel *window = overview_window(output->server, image->slot.id);
		if (window && (window->minimized || wl_list_empty(&window->surface->current_outputs))) {
			wlr_surface_send_frame_done(window->surface, now);
		}
	}
}

static void overview_destroy_resource(struct wl_resource *resource) {
	struct overview_view *view = wl_resource_get_user_data(resource);
	if (view->tree) {
		wlr_scene_node_destroy(&view->tree->node);
	}
	if (view->surface) {
		wl_list_remove(&view->map.link);
		wl_list_remove(&view->unmap.link);
		wl_list_remove(&view->surface_destroy.link);
	}
	if (view->server->overview == view) {
		view->server->overview = NULL;
	}
	free(view);
}

static void overview_destroy_request(struct wl_client *client, struct wl_resource *resource) {
	wl_resource_destroy(resource);
}

static void overview_set_slot(struct wl_client *client, struct wl_resource *resource,
		uint32_t id, int x, int y, int width, int height) {
	struct overview_view *view = wl_resource_get_user_data(resource);
	if (view->server->locked || !view->surface || !id || x < 0 || y < 0 || width < 1 || height < 1 ||
			view->pending_count >= OVERVIEW_SLOTS) {
		return;
	}
	for (size_t i = 0; i < view->pending_count; i++) {
		if (view->pending[i].id == id) {
			return;
		}
	}
	view->pending[view->pending_count++] = (struct overview_slot){.id = id, .box = {x, y, width, height}};
}

static void overview_commit(struct wl_client *client, struct wl_resource *resource) {
	struct overview_view *view = wl_resource_get_user_data(resource);
	size_t count = view->pending_count;
	view->pending_count = 0;
	if (view->server->locked || !view->surface || !count) {
		overview_clear(view);
		return;
	}
	for (size_t i = 0; i < OVERVIEW_SLOTS; i++) {
		struct overview_image *image = &view->images[i];
		struct overview_slot slot = i < count ? view->pending[i] : (struct overview_slot){0};
		if (slot.id != image->slot.id || !wlr_box_equal(&slot.box, &image->slot.box)) {
			overview_drop_image(image);
			image->slot = slot;
		}
	}
	if (view == view->server->overview) {
		overview_tick(view->server);
	}
}

static const struct mainline_overview_view_v1_interface overview_view_impl = {
	.destroy = overview_destroy_request,
	.set_slot = overview_set_slot,
	.commit = overview_commit,
};

static void overview_get_view(struct wl_client *client, struct wl_resource *resource,
		uint32_t id, struct wl_resource *surface_resource) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	struct wlr_surface *wlr_surface = wlr_surface_from_resource(surface_resource);
	struct wlr_layer_surface_v1 *surface = wlr_layer_surface_v1_try_from_wlr_surface(wlr_surface);
	if (!client_is_shell_program(client, "mainline-shell") || wl_resource_get_client(surface_resource) != client ||
			!surface || strcmp(surface->namespace, "mainline-overview") != 0) {
		wl_resource_post_error(resource, WL_DISPLAY_ERROR_INVALID_OBJECT, "overview surface is unavailable");
		return;
	}
	struct overview_view *view = calloc(1, sizeof(*view));
	if (!view) {
		wl_resource_post_no_memory(resource);
		return;
	}
	view->resource = wl_resource_create(client, &mainline_overview_view_v1_interface, 1, id);
	if (!view->resource) {
		free(view);
		wl_resource_post_no_memory(resource);
		return;
	}
	view->server = server;
	view->surface = surface;
	view->surface_destroy.notify = overview_surface_destroy;
	wl_signal_add(&surface->events.destroy, &view->surface_destroy);
	view->map.notify = overview_map;
	view->unmap.notify = overview_unmap;
	wl_signal_add(&wlr_surface->events.map, &view->map);
	wl_signal_add(&wlr_surface->events.unmap, &view->unmap);
	if (wlr_surface->mapped) {
		overview_map(&view->map, NULL);
	}
	wl_resource_set_implementation(view->resource, &overview_view_impl, view, overview_destroy_resource);
}

static const struct mainline_overview_v1_interface overview_impl = {
	.destroy = overview_destroy_request,
	.get_view = overview_get_view,
};

static void overview_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
	struct mainline_server *server = data;
	if (!client_is_shell_program(client, "mainline-shell")) {
		wl_client_post_implementation_error(client, "overview capability is private");
		return;
	}
	struct wl_resource *resource = wl_resource_create(client, &mainline_overview_v1_interface, 1, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &overview_impl, server, NULL);
}

#endif
