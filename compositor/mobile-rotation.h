/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_ROTATION_H
#define MAINLINE_MOBILE_ROTATION_H

/* Keep an upright, fitted preview during the configure/commit handshake. Its
 * matte covers the whole output and the snapshot has no input targets. */
#define MOBILE_ROTATION_LIMIT_MS 2000

static void mobile_rotation_finish(struct mainline_output *output){
	if (output->rotation_timer) {
		wl_event_source_remove(output->rotation_timer);
		output->rotation_timer = NULL;
	}
	if (!output->rotation_cover) {
		return;
	}
	wlr_scene_node_destroy(&output->rotation_cover->node);
	output->rotation_cover = NULL;
	output->rotation_snapshot = NULL;
	output->rotation_source = NULL;
	if (!output->server->locked) {
		output->server->pointer_rebase = true;
	}
}

static int mobile_rotation_timeout(void *data){
	struct mainline_output *output = data;
	struct mainline_server *server = output->server;
	wl_event_source_remove(output->rotation_timer);
	output->rotation_timer = NULL;
	wlr_scene_node_destroy(&output->rotation_snapshot->node);
	output->rotation_snapshot = NULL;
	/* Release the old buffer and let other clients take input while this layer
	 * is unresponsive. Leave the matte behind them until the layer catches up. */
	wlr_scene_node_reparent(&output->rotation_cover->node, server->layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND]);
	arrange_all(server);
	if (server->seat->keyboard_state.focused_surface == output->rotation_source) {
		wlr_seat_keyboard_notify_clear_focus(server->seat);
		focus_next(server);
	}
	server->pointer_rebase = true;
	return 0;
}

static bool mobile_rotation_layer_commit(struct mainline_layer *layer, bool unmapped){
	struct mainline_output *output = find_output(layer->server, layer->surface->output);
	if (!output || output->rotation_source != layer->surface->surface) {
		return false;
	}
	struct wlr_surface *source = layer->surface->surface;
	const struct wlr_surface_state *state = &source->current;
	bool buffer_portrait = (state->buffer_width < state->buffer_height) ^ (state->transform & 1);
	bool ready = state->width == output->rotation_width && state->height == output->rotation_height &&
		state->buffer_width != state->buffer_height && buffer_portrait == (state->width < state->height);
	if (output->server->trace_rotation) {
		struct timespec now;
		clock_gettime(CLOCK_MONOTONIC, &now);
		fprintf(stderr, "rotation layer output=%s seq=%u configure=%u surface=%dx%d buffer=%dx%d ready=%d at=%lld.%09ld\n",
			output->wlr_output->name, state->seq, layer->surface->current.configure_serial,
			state->width, state->height, state->buffer_width, state->buffer_height,
			ready, (long long)now.tv_sec, now.tv_nsec);
	}
	if (unmapped || layer->surface->current.layer != ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY ||
			layer->surface->current.exclusive_zone != -1 || ready) {
		mobile_rotation_finish(output);
		return true;
	}
	return false;
}

static bool mobile_rotation_preserves_mode(const struct wlr_output *handle,
		const struct wlr_output_state *state){
	if ((state->committed & WLR_OUTPUT_STATE_SCALE) && state->scale != handle->scale) {
		return false;
	}
	if (!(state->committed & WLR_OUTPUT_STATE_MODE)) {
		return true;
	}
	if (state->mode_type == WLR_OUTPUT_STATE_MODE_FIXED) {
		return state->mode == handle->current_mode;
	}
	return state->custom_mode.width == handle->width &&
		state->custom_mode.height == handle->height && state->custom_mode.refresh == handle->refresh;
}

static bool mobile_rotation_owns_touches(struct wlr_seat *seat, struct wlr_surface *source) {
	struct wlr_touch_point *point;
	wl_list_for_each(point, &seat->touch_state.touch_points, link) {
		if (point->surface != source) {
			return false;
		}
	}
	return true;
}

static void mobile_rotation_cancel_touches(struct mainline_output *output) {
	if (!output || !output->rotation_source) {
		return;
	}
	struct mainline_server *server = output->server;
	if (wlr_seat_touch_has_grab(server->seat) || !mobile_rotation_owns_touches(server->seat, output->rotation_source)) {
		return;
	}
	struct wlr_seat_client *client = NULL;
	struct wlr_touch_point *point;
	wl_list_for_each(point, &server->seat->touch_state.touch_points, link) {
		server->contacts[point->touch_id].device = NULL;
		client = point->client;
	}
	if (client) {
		/* The old coordinates only belong to the previous orientation. */
		wlr_seat_touch_notify_cancel(server->seat, client);
	}
}

static void mobile_rotation_start(struct mainline_output *output,
		const struct wlr_output_state *state){
	struct mainline_server *server = output->server;
	struct wlr_output *handle = output->wlr_output;
	if (!server->mobile) {
		return;
	}
	enum wl_output_transform target = state->committed & WLR_OUTPUT_STATE_TRANSFORM ?
		state->transform : handle->transform;
	bool preserves_mode = state->enabled && mobile_rotation_preserves_mode(handle, state);
	bool swaps_axes = (handle->transform ^ target) & 1;
	/* A request for 270 while the 90-degree configure is pending still needs
	 * the same landscape preview. Keep its original expiry. */
	if (output->rotation_cover && preserves_mode && !swaps_axes && target <= WL_OUTPUT_TRANSFORM_270) {
		return;
	}
	mobile_rotation_finish(output);
	if (!preserves_mode || !swaps_axes || server->locked || wl_list_length(&server->outputs) != 1 ||
			handle->transform > WL_OUTPUT_TRANSFORM_270 || target > WL_OUTPUT_TRANSFORM_270 ||
			wlr_seat_pointer_has_grab(server->seat) || wlr_seat_touch_has_grab(server->seat)) {
		return;
	}
	struct wlr_box old;
	wlr_output_layout_get_box(server->output_layout, handle, &old);
	if (old.width <= 0 || old.height <= 0 || old.width == old.height) {
		return;
	}
	struct mainline_layer *layer;
	wl_list_for_each_reverse(layer, &server->layers, link) {
		struct wlr_layer_surface_v1 *role = layer->surface;
		struct wlr_surface *source = role->surface;
		if (role->output != handle || !source->mapped || !source->buffer ||
				role->current.layer != ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY ||
				role->current.exclusive_zone != -1 || strcmp(role->namespace, "mainline-shell") != 0 ||
				source->current.width != old.width || source->current.height != old.height ||
				!mobile_rotation_owns_touches(server->seat, source)) {
			continue;
		}
		struct wlr_shm_attributes shm;
		if (!source->buffer->source || !wlr_buffer_get_shm(source->buffer->source, &shm) ||
				shm.format != DRM_FORMAT_XRGB8888) {
			return;
		}
		output->rotation_cover = wlr_scene_tree_create(server->layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY]);
		if (!output->rotation_cover) {
			return;
		}
		const float matte[4] = {0.17f, 0.20f, 0.26f, 1.0f};
		if (!wlr_scene_rect_create(output->rotation_cover, old.height, old.width, matte) ||
				!(output->rotation_snapshot = wlr_scene_buffer_create(output->rotation_cover, &source->buffer->base))) {
			mobile_rotation_finish(output);
			return;
		}
		output->rotation_source = source;
		output->rotation_width = old.height;
		output->rotation_height = old.width;
		output->rotation_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->wl_display),
			mobile_rotation_timeout, output);
		if (!output->rotation_timer || wl_event_source_timer_update(output->rotation_timer, MOBILE_ROTATION_LIMIT_MS) < 0) {
			mobile_rotation_finish(output);
			return;
		}
		struct wlr_fbox sample;
		wlr_surface_get_buffer_source_box(source, &sample);
		wlr_scene_buffer_set_source_box(output->rotation_snapshot, &sample);
		int width = old.height, height = old.width;
		if (old.width < old.height) {
			width = old.width * height / old.height;
		} else {
			height = old.height * width / old.width;
		}
		wlr_scene_buffer_set_dest_size(output->rotation_snapshot, width, height);
		wlr_scene_buffer_set_transform(output->rotation_snapshot, source->current.transform);
		wlr_scene_node_set_position(&output->rotation_cover->node, old.x, old.y);
		wlr_scene_node_set_position(&output->rotation_snapshot->node,
			(old.height - width) / 2, (old.width - height) / 2);
		wlr_seat_pointer_notify_clear_focus(server->seat);
		return;
	}
}
#endif
