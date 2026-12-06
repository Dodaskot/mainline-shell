/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_SCENE_GLASS_H
#define MAINLINE_SCENE_GLASS_H

#ifdef MAINLINE_HAS_GLASS_BACKDROP
#include "../ui/desktop_geometry.h"

#include <math.h>
#include <wlr/util/transform.h>

struct scene_glass_sample {
	struct wlr_box frame, visible, prefix;
	float radius, blur, bevel;
};

/* The ARGB marker is the first child of the window tree. wlroots samples it
 * after drawing the lower part of the stack and before drawing the window.
 * It paints no pixels of its own and never participates in input. */
static bool scene_glass_marker_input(struct wlr_scene_buffer *buffer, double *x, double *y) {
	return false;
}

static bool scene_glass_geometry(struct scene_glass_view *view,
		struct wlr_scene_output *scene, struct scene_glass_sample *sample) {
	struct wlr_scene_buffer *marker = view->marker;
	if (marker->opacity < 0.01f || (view->window && view->window->fullscreen) ||
			!wlr_scene_node_coords(&marker->node, &sample->frame.x, &sample->frame.y)) {
		return false;
	}
	struct wlr_output *output = scene->output;
	struct wlr_box *frame = &sample->frame;
	frame->x -= scene->x;
	frame->y -= scene->y;
	const float scale = output->scale;
	frame->width = (int)roundf((frame->x + marker->dst_width) * scale) - (int)roundf(frame->x * scale);
	frame->height = (int)roundf((frame->y + marker->dst_height) * scale) - (int)roundf(frame->y * scale);
	frame->x = (int)roundf(frame->x * scale);
	frame->y = (int)roundf(frame->y * scale);
	int width, height;
	wlr_output_transformed_resolution(output, &width, &height);
	wlr_box_transform(frame, frame, wlr_output_transform_invert(output->transform), width, height);
	const struct wlr_box bounds = {.width = output->width, .height = output->height};
	if (!wlr_box_intersection(&sample->visible, frame, &bounds)) {
		return false;
	}
	sample->radius = fminf(view->radius * scale,
		fminf(frame->width, frame->height) * .5f);
	sample->blur = 6.0f * scale;
	sample->bevel = 11.0f * scale;
	/* Cover both filter taps and the maximum displacement at the rim. */
	/* the quarter-size passes reach about 6 blur units; keep that much of the backdrop */
	int padding = (int)ceilf(6.f * sample->blur + .29f * sample->bevel) + 4;
	const struct wlr_box region = {
		.x = sample->visible.x - padding, .y = sample->visible.y - padding,
		.width = sample->visible.width + 2 * padding,
		.height = sample->visible.height + 2 * padding,
	};
	wlr_box_intersection(&sample->prefix, &region, &bounds);
	return sample->prefix.width <= 4096 && sample->prefix.height <= 4096 &&
		(int64_t)sample->prefix.width * sample->prefix.height <= 3840 * 2160;
}

static void scene_glass_sample(struct wl_listener *listener, void *data) {
	struct scene_glass_view *view = wl_container_of(listener, view, sample);
	struct mainline_server *server = view->server;
	const struct wlr_scene_output_sample_event *event = data;
	struct scene_glass_sample sample;
	if (server->locked || event->direct_scanout || event->output != server->glass_output ||
			!scene_glass_geometry(view, event->output, &sample)) {
		return;
	}
	bool painted = glass_gles_draw(&server->glass, server->renderer,
		&sample.frame, &sample.visible, &sample.prefix, sample.radius,
		sample.blur, sample.bevel, view->marker->opacity);
	if (!server->glass.reported) {
		wlr_log(WLR_INFO, "%s", painted ? "Live scene glass via GLES2" : "Live scene glass unavailable in this renderer");
		server->glass.reported = true;
	}
}

static void scene_glass_marker_destroy(struct wl_listener *listener, void *data) {
	struct scene_glass_view *view = wl_container_of(listener, view, destroy);
	wl_list_remove(&view->destroy.link);
	wl_list_remove(&view->sample.link);
	wl_list_remove(&view->link);
	view->marker = NULL;
}

static void scene_glass_remove(struct scene_glass_view *view) {
	if (view->marker) {
		wlr_scene_node_destroy(&view->marker->node);
	}
}

static void scene_glass_update_visibility(struct scene_glass_view *view) {
	bool active = view->dock ? view->server->dock_glass_active : view->server->glass_active;
	struct wlr_scene_buffer *marker = view->marker;
	wlr_scene_node_set_enabled(&marker->node, active && marker->dst_width > 0 && marker->dst_height > 0);
}

static void scene_glass_set(struct scene_glass_view *view, struct mainline_server *server,
		struct wlr_scene_tree *parent, float radius, int width, int height) {
	if (!view->marker) {
		view->marker = wlr_scene_buffer_create(parent, server->glass_marker_buffer);
		if (!view->marker) {
			return;
		}
		view->server = server;
		view->marker->point_accepts_input = scene_glass_marker_input;
		view->sample.notify = scene_glass_sample;
		view->destroy.notify = scene_glass_marker_destroy;
		wl_signal_add(&view->marker->events.output_sample, &view->sample);
		wl_signal_add(&view->marker->node.events.destroy, &view->destroy);
		wl_list_insert(&server->glass_views, &view->link);
		wlr_scene_node_lower_to_bottom(&view->marker->node);
	}
	view->radius = radius;
	wlr_scene_buffer_set_dest_size(view->marker, width, height);
	scene_glass_update_visibility(view);
}

static void scene_glass_window(struct mainline_toplevel *window) {
	struct mainline_server *server = window->server;
	if (server->mobile || !server->glass_marker_buffer || !window->xdg_toplevel || !window->surface->mapped) {
		return;
	}
	if (!window->glass.marker) {
		const char *id = window_app_id(window);
		const bool native = !strcmp(id, "org.dodaskot.MainlineShell") ||
			!strcmp(id, "org.dodaskot.MainlineShell.Files") ||
			!strcmp(id, "org.dodaskot.MainlineShell.Browser") ||
			!strcmp(id, "org.dodaskot.MainlineShell.Settings") ||
			!strcmp(id, "org.dodaskot.MainlineShell.Player") ||
			!strcmp(id, "org.dodaskot.MainlineShell.Terminal");
		if (!native || !client_is_shell_program(wl_resource_get_client(window->surface->resource),
				"mainline-shell")) {
			return;
		}
	}
	const struct wlr_box geometry = window_geometry(window);
	window->glass.window = window;
	scene_glass_set(&window->glass, server, window->scene_tree, DESKTOP_FRAME_RADIUS_LP,
		geometry.width, geometry.height);
}

/* These GTK layer-shell roles identify shape only. The client cannot access
 * the backdrop texture and this does not change focus, input or capture. */
static void scene_glass_layer(struct mainline_layer *layer) {
	struct wlr_layer_surface_v1 *surface = layer->surface;
	struct wlr_surface *root = surface->surface;
	if (!layer->server->glass_marker_buffer || !root->mapped) {
		return;
	}
	static const struct { const char *role; float radius; int minimum_height; } bodies[] = {
		{"mainline-topbar", 22, 1}, {"mainline-handle", 26, 60},
		{"mainline-quick", 26, 1}, {"mainline-notifications", 26, 1},
		{"mainline-wifi", 26, 1}, {"mainline-bluetooth", 26, 1},
		{"mainline-audio", 26, 1}, {"mainline-home", 26, 1}, {"mainline-launcher", 26, 1},
		{"mainline-overview", 26, 1}, {"mainline-window-menu", 16, 1},
		{"mainline-notification-banner", 26, 1},
		{"mainline-power", 26, 1}, {"mainline-updates", 26, 1},
		{"mainline-editor", 26, 1}, {"mainline-bindings", 26, 1},
		{"mainline-desktop-menu", 16, 1}, {"mainline-dock-menu", 16, 1}, {"mainline-widgets-menu", 16, 1},
		{"mainline-dock-tooltip", 12, 1},
	};
	const char *role = surface->namespace;
	if (!role) {
		return;
	}
	if (layer->server->mobile) {
		if (!strcmp(role, "mainline-dock-tooltip") && root->current.height == 30 &&
				client_is_shell_program(wl_resource_get_client(root->resource), "mainline-shell")) {
			scene_glass_set(&layer->glass, layer->server, layer->scene->tree, 12,
				root->current.width, root->current.height);
			return;
		}
		/* The mobile input region contains the dock's body and its separate
		 * bottom gesture edge. Sample only the actual dock rectangle. */
		if (!strcmp(role, "mainline-shell") &&
				client_is_shell_program(wl_resource_get_client(root->resource), "mainline-shell")) {
			int count = 0;
			const pixman_box32_t *rects = pixman_region32_rectangles(&root->input_region, &count);
			for (int i = 0; root->current.height <= 140 && i < count; i++) {
				int width = rects[i].x2 - rects[i].x1, height = rects[i].y2 - rects[i].y1;
				if (width > 0 && height >= 40) {
					layer->glass.dock = true;
					scene_glass_set(&layer->glass, layer->server, layer->scene->tree, 24, width, height);
					if (layer->glass.marker) {
						wlr_scene_node_set_position(&layer->glass.marker->node, rects[i].x1, rects[i].y1);
					}
					return;
				}
			}
			scene_glass_remove(&layer->glass);
		}
		return;
	}
	layer->glass.dock = !strcmp(role, "mainline-handle") || !strcmp(role, "mainline-dock");
	if (!strcmp(role, "mainline-dock")) {
		/* The gesture surface also contains clear space below the dock. Its
		 * committed input area identifies the settled body after the morph. */
		const pixman_box32_t *box = pixman_region32_extents(&root->input_region);
		int width = box->x2 - box->x1, height = box->y2 - box->y1;
		if (width > 0 && height >= 40) {
			scene_glass_set(&layer->glass, layer->server, layer->scene->tree, 26, width, height);
			if (layer->glass.marker) {
				wlr_scene_node_set_position(&layer->glass.marker->node, box->x1, box->y1);
			}
		} else {
			scene_glass_remove(&layer->glass);
		}
		return;
	}
	for (size_t i = 0; i < sizeof(bodies) / sizeof(*bodies); ++i) {
		if (!strcmp(role, bodies[i].role)) {
			/* The same name is also used by the thin gesture handle. */
			if (root->current.height < bodies[i].minimum_height) {
				scene_glass_remove(&layer->glass);
				return;
			}
			float radius = !strcmp(role, "mainline-topbar") ? root->current.height * .5f : bodies[i].radius;
			scene_glass_set(&layer->glass, layer->server, layer->scene->tree, radius,
				root->current.width, root->current.height);
			return;
		}
	}
}

static void scene_glass_refresh(struct mainline_server *server) {
	uint64_t now = window_motion_clock();
	if (now < server->glass_check_after) {
		return;
	}
	server->glass_check_after = now + 250;
	char path[PATH_MAX];
	struct stat settings;
	bool present = window_config_path(path, "settings.json") && lstat(path, &settings) == 0 &&
		S_ISREG(settings.st_mode);
	if (present == server->glass_have_settings && (!present ||
			(settings.st_dev == server->glass_settings.st_dev && settings.st_ino == server->glass_settings.st_ino &&
			settings.st_mtim.tv_sec == server->glass_settings.st_mtim.tv_sec &&
			settings.st_mtim.tv_nsec == server->glass_settings.st_mtim.tv_nsec &&
			settings.st_size == server->glass_settings.st_size))) {
		return;
	}
	server->glass_have_settings = present;
	bool active = false, dock_active = true;
	if (present) {
		server->glass_settings = settings;
		json_object *config = window_motion_config("settings.json"), *theme, *effects;
		dock_active = !json_object_object_get_ex(config, "effects", &effects) ||
			!json_object_is_type(effects, json_type_int) || json_object_get_int(effects) != 0;
		/* Balanced and Maximum frost the chrome in every theme; Minimal keeps it solid. */
		(void)theme;
		active = dock_active;
		caption_configure_optics(server, config);
		json_object_put(config);
	} else {
		caption_configure_optics(server, NULL);
	}
	if (active == server->glass_active && dock_active == server->dock_glass_active) {
		return;
	}
	server->glass_active = active;
	server->dock_glass_active = dock_active;
	struct scene_glass_view *view;
	wl_list_for_each(view, &server->glass_views, link) {
		scene_glass_update_visibility(view);
	}
}

static struct wlr_scene *scene_glass_create(struct mainline_server *server) {
	wl_list_init(&server->glass_views);
	const char *option = getenv("MAINLINE_SCENE_GLASS");
	if (!wlr_renderer_is_gles2(server->renderer) ||
			(option && !strcmp(option, "0")) ||
			!wlr_gles2_renderer_check_ext(server->renderer, "GL_OES_vertex_array_object")) {
		return wlr_scene_create();
	}
	struct caption_buffer *marker = caption_buffer_create(1, 1);
	if (!marker) {
		return wlr_scene_create();
	}
	/* Keep all lower layers available to the filter's sampling kernel, even
	 * where an opaque node later in the same frame covers a neighboring pixel.
	 * wlroots 0.20 reads this scene option once at creation. */
	const char *key = "WLR_SCENE_DISABLE_VISIBILITY";
	const char *previous = getenv(key);
	char *saved = previous ? strdup(previous) : NULL;
	bool set = (!previous || saved) && setenv(key, "1", true) == 0;
	struct wlr_scene *scene = wlr_scene_create();
	if (set) {
		if (saved) {
			setenv(key, saved, true);
		} else {
			unsetenv(key);
		}
	}
	free(saved);
	if (set && scene) {
		/* Keep the transparent backing buffer available to geometry animations. */
		server->glass_marker_buffer = wlr_buffer_lock(&marker->base);
		server->dock_glass_active = true;
		scene_glass_refresh(server);
	}
	wlr_buffer_drop(&marker->base);
	return scene;
}

static void scene_glass_finish(struct mainline_server *server) {
	if (server->caption_gpu_attempted) caption_glass_stop(server->renderer);
	wlr_buffer_unlock(server->glass_marker_buffer);
}

static bool scene_glass_available(const struct mainline_server *server) {
	return server->glass_marker_buffer != NULL;
}

static bool scene_glass_commit(struct mainline_output *output, struct wlr_scene_output *scene) {
	struct mainline_server *server = output->server;
	if (server->locked || !server->glass_marker_buffer) {
		return wlr_scene_output_commit(scene, NULL);
	}
	scene_glass_refresh(server);
	bool frosted = !server->glass.unavailable && (server->glass_active || server->dock_glass_active);
	bool captions = server->caption_gpu && server->caption_light.enabled;
	if ((!frosted && !captions) || !wlr_scene_output_needs_frame(scene)) {
		return wlr_scene_output_commit(scene, NULL);
	}
	pixman_region32_t repaint;
	pixman_region32_init(&repaint);
	if (frosted) {
		struct scene_glass_view *view;
		wl_list_for_each(view, &server->glass_views, link) {
			struct scene_glass_sample sample;
			if (scene_glass_geometry(view, scene, &sample)) {
				const struct wlr_box *box = &sample.prefix;
				pixman_region32_union_rect(&repaint, &repaint, box->x, box->y, box->width, box->height);
			}
		}
	}
	if (captions) {
		struct mainline_toplevel *window;
		wl_list_for_each(window, &server->toplevels, link) {
			struct wlr_box frame, clip;
			if (caption_clip(window, scene, &frame, &clip)) {
				pixman_region32_union_rect(&repaint, &repaint, clip.x, clip.y, clip.width, clip.height);
			}
		}
	}
	if (!pixman_region32_not_empty(&repaint)) {
		pixman_region32_fini(&repaint);
		return wlr_scene_output_commit(scene, NULL);
	}
	/* A swapchain buffer can contain an older final scene. Refresh the padded
	 * sampling areas in this draw, so the marker never samples stale windows
	 * or cursors. This joins an existing frame and does not request another. */
	wlr_damage_ring_add(&scene->damage_ring, &repaint);
	server->glass_output = scene;
	struct wlr_output_state state;
	wlr_output_state_init(&state);
	bool ok = wlr_scene_output_build_state(scene, &state, NULL);
	server->glass_output = NULL;
	if (ok) {
		pixman_region32_union(&repaint, &repaint, &state.damage);
		wlr_output_state_set_damage(&state, &repaint);
		ok = wlr_output_commit_state(output->wlr_output, &state);
	}
	if (!ok) {
		wlr_damage_ring_add_whole(&scene->damage_ring);
	}
	wlr_output_state_finish(&state);
	pixman_region32_fini(&repaint);
	return ok;
}
#else
static struct wlr_scene *scene_glass_create(struct mainline_server *server) {
	return wlr_scene_create();
}
static void scene_glass_finish(struct mainline_server *server) {}
static bool scene_glass_available(const struct mainline_server *server) { return false; }
static void scene_glass_window(struct mainline_toplevel *window) {}
static void scene_glass_layer(struct mainline_layer *layer) {}
static void scene_glass_remove(struct scene_glass_view *view) {}
static bool scene_glass_commit(struct mainline_output *output, struct wlr_scene_output *scene) {
	return wlr_scene_output_commit(scene, NULL);
}
#endif

#endif
