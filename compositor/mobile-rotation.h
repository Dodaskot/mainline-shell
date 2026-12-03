/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_ROTATION_H
#define MAINLINE_MOBILE_ROTATION_H

/* One old layer buffer remains visible during the configure/commit handshake.
 * It is placed at the same physical orientation, without an animation.
 * It stays until the Shell commits a buffer of another size or unmaps: a slow
 * renderer would otherwise show its old portrait buffer unrotated beside a
 * black band. A client that never answers releases it after the limit. */
#define MOBILE_ROTATION_TIMEOUT_MS 160
#define MOBILE_ROTATION_LIMIT_MS 2000

static void mobile_rotation_finish(struct mainline_output *output){
	if (output->rotation_timer) {
		wl_event_source_remove(output->rotation_timer);
		output->rotation_timer = NULL;
	}
	if (!output->rotation_snapshot) {
		return;
	}
	wlr_scene_node_destroy(&output->rotation_snapshot->node);
	output->rotation_snapshot = NULL;
	output->rotation_source = NULL;
	if (!output->server->locked) {
		output->server->pointer_rebase = true;
	}
}

static bool mobile_rotation_awaits_commit(const struct mainline_output *output){
	const struct wlr_surface *source = output->rotation_source;
	/* rotation_width/height are the new logical size; the old one is swapped. */
	return source && source->mapped && source->current.width == output->rotation_height &&
		source->current.height == output->rotation_width;
}

static int mobile_rotation_timeout(void *data){
	struct mainline_output *output = data;
	output->rotation_waited_ms += MOBILE_ROTATION_TIMEOUT_MS;
	if (output->rotation_waited_ms < MOBILE_ROTATION_LIMIT_MS && mobile_rotation_awaits_commit(output) &&
			wl_event_source_timer_update(output->rotation_timer, MOBILE_ROTATION_TIMEOUT_MS) == 0) {
		return 0;
	}
	mobile_rotation_finish(output);
	return 0;
}

static void mobile_rotation_layer_commit(struct mainline_layer *layer, bool unmapped){
	struct mainline_output *output = find_output(layer->server, layer->surface->output);
	if (!output || output->rotation_source != layer->surface->surface) {
		return;
	}
	if (unmapped || layer->surface->current.layer != ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY ||
			!mobile_rotation_awaits_commit(output)) {
		mobile_rotation_finish(output);
	}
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

static void mobile_rotation_start(struct mainline_output *output,
		const struct wlr_output_state *state){
	struct mainline_server *server = output->server;
	struct wlr_output *handle = output->wlr_output;
	if (!server->mobile || server->locked || wl_list_length(&server->outputs) != 1 ||
			wlr_seat_pointer_has_grab(server->seat) || wlr_seat_touch_num_points(server->seat) ||
			!(state->committed & WLR_OUTPUT_STATE_TRANSFORM) || !state->enabled ||
			handle->transform > WL_OUTPUT_TRANSFORM_270 || state->transform > WL_OUTPUT_TRANSFORM_270 ||
			!((handle->transform ^ state->transform) & 1) || !mobile_rotation_preserves_mode(handle, state)) {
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
				source->current.width != old.width || source->current.height != old.height) {
			continue;
		}
		struct wlr_shm_attributes shm;
		if (!source->buffer->source || !wlr_buffer_get_shm(source->buffer->source, &shm) ||
				shm.format != DRM_FORMAT_XRGB8888) {
			return;
		}
		output->rotation_snapshot = wlr_scene_buffer_create(server->layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY],
			&source->buffer->base);
		if (!output->rotation_snapshot) {
			return;
		}
		output->rotation_source = source;
		output->rotation_width = old.height;
		output->rotation_height = old.width;
		output->rotation_waited_ms = 0;
		output->rotation_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->wl_display),
			mobile_rotation_timeout, output);
		if (!output->rotation_timer || wl_event_source_timer_update(output->rotation_timer, MOBILE_ROTATION_TIMEOUT_MS) < 0) {
			mobile_rotation_finish(output);
			return;
		}
		struct wlr_fbox sample;
		wlr_surface_get_buffer_source_box(source, &sample);
		wlr_scene_buffer_set_source_box(output->rotation_snapshot, &sample);
		wlr_scene_buffer_set_dest_size(output->rotation_snapshot, old.height, old.width);
		enum wl_output_transform local = wlr_output_transform_compose(
			wlr_output_transform_invert(handle->transform), state->transform);
		wlr_scene_buffer_set_transform(output->rotation_snapshot,
			wlr_output_transform_compose(source->current.transform, local));
		wlr_scene_node_set_position(&output->rotation_snapshot->node, old.x, old.y);
		wlr_seat_pointer_notify_clear_focus(server->seat);
		return;
	}
}
#endif
