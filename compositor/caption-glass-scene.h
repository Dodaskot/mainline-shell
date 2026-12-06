/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_CAPTION_GLASS_SCENE_H
#define MAINLINE_CAPTION_GLASS_SCENE_H

#ifdef MAINLINE_HAS_GLASS_BACKDROP
static bool caption_clip(const struct mainline_toplevel *window, const struct wlr_scene_output *scene,
		struct wlr_box *frame, struct wlr_box *clip) {
	struct wlr_scene_buffer *caption = window->caption;
	if (!window->caption_marker || !caption ||
			!wlr_scene_node_coords(&caption->node, &frame->x, &frame->y)) return false;
	struct wlr_output *output = scene->output;
	float scale = output->scale;
	int x = frame->x - scene->x, y = frame->y - scene->y;
	frame->x = (int)lroundf(x * scale);
	frame->y = (int)lroundf(y * scale);
	frame->width = (int)lroundf((x + caption->dst_width) * scale) - frame->x;
	frame->height = (int)lroundf((y + caption->dst_height) * scale) - frame->y;
	int width, height;
	wlr_output_transformed_resolution(output, &width, &height);
	wlr_box_transform(clip, frame, wlr_output_transform_invert(output->transform), width, height);
	const struct wlr_box bounds = {.width = output->width, .height = output->height};
	return wlr_box_intersection(clip, clip, &bounds);
}

static void caption_mark_gpu_failure(struct mainline_server *server);

static void caption_glass_sample(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, caption_sample);
	struct mainline_server *server = window->server;
	const struct wlr_scene_output_sample_event *event = data;
	struct wlr_scene_output *scene = event->output;
	if (server->locked || !server->caption_gpu || scene != server->glass_output || event->direct_scanout ||
			window->caption->opacity < .01f) return;
	struct wlr_box frame, clip;
	if (!caption_clip(window, scene, &frame, &clip)) return;
	struct wlr_output *output = scene->output;
	int width, height;
	wlr_output_transformed_resolution(output, &width, &height);
	enum wl_output_transform inverse = wlr_output_transform_invert(output->transform);
	struct wlr_box origin = {0}, x = {.x = 1}, y = {.y = 1};
	wlr_box_transform(&origin, &origin, output->transform, output->width, output->height);
	wlr_box_transform(&x, &x, output->transform, output->width, output->height);
	wlr_box_transform(&y, &y, output->transform, output->width, output->height);
	float basis[4] = {x.x - origin.x, x.y - origin.y, y.x - origin.x, y.y - origin.y};

	const struct caption_visual *visual = &window->caption_visual;
	double sx = (double)frame.width / visual->width;
	double sy = (double)frame.height / CAPTION_HEIGHT;
	double button = caption_button_width(visual->width), glyph = fmin(22, button);
	const char *names[] = {"gtk-caption-minimize",
		visual->maximized ? "gtk-caption-restore" : "gtk-caption-maximize", "gtk-caption-close"};
	GgIcon icons[3] = {0};
	for (int i = 0; i < 3; i++) {
		enum caption_target target = CAPTION_TARGET_MINIMIZE + i;
		const IconOpticalMotion *motion = &window->caption_motion[i];
		float hover = motion->hover.value, contact = motion->contact.value;
		int size = (int)lround(glyph * fmin(sx, sy) * (1 - .02 * contact));
		double cx = frame.x + (caption_button_x(visual->width, target) + button * .5) * sx;
		double cy = frame.y + (CAPTION_HEIGHT * .5 + 1.5 * contact) * sy;
		struct wlr_box mark = {(int)lround(cx - size * .5), (int)lround(cy - size * .5), size, size};
		wlr_box_transform(&mark, &mark, inverse, width, height);
		icons[i] = (GgIcon){.x = mark.x, .y = mark.y, .size = size,
			.clip = {clip.x, clip.y, clip.x + clip.width, clip.y + clip.height},
			.depth = (1.f + .18f * hover) * (1.f - .33f * contact),
			.lift = (1.f + .23f * hover) * (1.f - .48f * contact),
			.level = visual->focused || hover > .01f ? 255 : 220};
		snprintf(icons[i].name, sizeof(icons[i].name), "%s", names[i]);
	}
	uint32_t glass = window->caption_colors.glass;
	bool bright = ((glass >> 16 & 255) * 299 + (glass >> 8 & 255) * 587 + (glass & 255) * 114) > 140000;
	if (!caption_glass_draw(output->width, output->height, icons, 3,
			&server->caption_light, bright, window->caption->opacity, basis)) {
		caption_mark_gpu_failure(server);
		return;
	}
	if (!server->caption_gpu_reported) {
		server->caption_gpu_reported = true;
		wlr_log(WLR_INFO, "Live server caption icons via shared Recovery glass");
	}
	if (server->testing && getenv("MAINLINE_TRACE_CAPTION_GLASS")) {
		for (int i = 0; i < 3; i++) {
			wlr_log(WLR_INFO, "caption glass %s %dx%d scale=%.2f transform=%d hover=%.4f contact=%.4f",
				icons[i].name, icons[i].size, icons[i].size, output->scale, output->transform,
				window->caption_motion[i].hover.value, window->caption_motion[i].contact.value);
		}
	}
}

static bool caption_marker_input(struct wlr_scene_buffer *buffer, double *x, double *y) {
	return false;
}

static void caption_marker_destroyed(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, caption_marker_destroy);
	wl_list_remove(&window->caption_sample.link);
	wl_list_remove(&window->caption_marker_destroy.link);
	window->caption_marker = NULL;
}

static void caption_marker_remove(struct mainline_toplevel *window) {
	if (window->caption_marker) wlr_scene_node_destroy(&window->caption_marker->node);
	memset(window->caption_motion, 0, sizeof(window->caption_motion));
}

static bool caption_motion_step(struct mainline_toplevel *window, uint64_t now) {
	const struct caption_visual *visual = &window->caption_visual;
	bool active = false;
	for (int i = 0; i < 3; i++) {
		enum caption_target target = CAPTION_TARGET_MINIMIZE + i;
		bool hover = visual->hovered == target, pressed = hover && visual->pressed == target;
		active |= icon_optical_motion(&window->caption_motion[i], hover || visual->keyboard_focus == target,
			pressed, now, window->server->caption_light.animate);
	}
	return active;
}

static void caption_gpu_repaint(void *data) {
	struct mainline_server *server = data;
	server->caption_retry = NULL;
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		window_decoration_draw(window, true);
	}
}

static void caption_schedule_repaint(struct mainline_server *server) {
	if (!server->caption_retry) {
		server->caption_retry = wl_event_loop_add_idle(wl_display_get_event_loop(server->wl_display),
			caption_gpu_repaint, server);
	}
}

static void caption_mark_gpu_failure(struct mainline_server *server) {
	server->caption_gpu = false;
	wlr_log(WLR_ERROR, "Server caption optics unavailable; restoring source SVG icons");
	caption_schedule_repaint(server);
}

static void caption_marker_update(struct mainline_toplevel *window) {
	struct mainline_server *server = window->server;
	if (!window->caption_visual.optics) {
		caption_marker_remove(window);
		return;
	}
	if (!window->caption_marker) {
		window->caption_marker = wlr_scene_buffer_create(window->scene_tree, server->glass_marker_buffer);
		if (!window->caption_marker) {
			caption_mark_gpu_failure(server);
			return;
		}
		window->caption_marker->point_accepts_input = caption_marker_input;
		window->caption_sample.notify = caption_glass_sample;
		window->caption_marker_destroy.notify = caption_marker_destroyed;
		wl_signal_add(&window->caption_marker->events.output_sample, &window->caption_sample);
		wl_signal_add(&window->caption_marker->node.events.destroy, &window->caption_marker_destroy);
		wlr_scene_node_place_above(&window->caption_marker->node, &window->caption->node);
	}
	wlr_scene_node_set_position(&window->caption_marker->node, window->caption->node.x, window->caption->node.y);
	wlr_scene_buffer_set_dest_size(window->caption_marker, window->caption->dst_width, window->caption->dst_height);
	if (caption_motion_step(window, window_motion_clock()) && server->transition_timer) {
		wl_event_source_timer_update(server->transition_timer, WINDOW_MOTION_TICK_MS);
	}
}

static void caption_configure_optics(struct mainline_server *server, json_object *config) {
	struct caption_glass_light light = {.azimuth = 315, .elevation = 45, .power = 1,
		.flags = GG_SOFT_SURFACE, .animate = true};
	json_object *value;
	if (json_object_object_get_ex(config, "theme", &value) && json_object_is_type(value, json_type_string)) {
		snprintf(light.theme, sizeof(light.theme), "%s", json_object_get_string(value));
	}
	if (json_object_object_get_ex(config, "effects", &value)) {
		light.enabled = json_object_is_type(value, json_type_int) && json_object_get_int(value) == 2;
	}
	const char *gpu = getenv("MAINLINE_SHELL_GPU");
	if ((gpu && !strcmp(gpu, "0")) ||
			(json_object_object_get_ex(config, "glass_gpu", &value) && !json_object_get_boolean(value))) {
		light.enabled = false;
	}
	if (json_object_object_get_ex(config, "animation", &value)) {
		if (json_object_is_type(value, json_type_int)) light.animate = json_object_get_int(value) != 5;
		else if (json_object_is_type(value, json_type_string)) light.animate = strcmp(json_object_get_string(value), "off") != 0;
	}
	if (json_object_object_get_ex(config, "glass_mirror", &value) && !json_object_get_boolean(value)) light.flags |= GG_NO_SURFACE_REFLECTIONS;
	if (json_object_object_get_ex(config, "glass_refraction", &value) && !json_object_get_boolean(value)) light.flags |= GG_NO_REFRACTION;
	if (json_object_object_get_ex(config, "glass_light", &value)) light.azimuth = json_object_get_int(value) % 360;
	if (json_object_object_get_ex(config, "glass_height", &value)) light.elevation = fminf(75, fmaxf(15, json_object_get_int(value)));
	if (json_object_object_get_ex(config, "glass_power", &value)) light.power = .01f * fminf(200, fmaxf(0, json_object_get_int(value)));
	bool changed = light.enabled != server->caption_light.enabled ||
		light.flags != server->caption_light.flags || light.animate != server->caption_light.animate ||
		light.azimuth != server->caption_light.azimuth || light.elevation != server->caption_light.elevation ||
		light.power != server->caption_light.power || strcmp(light.theme, server->caption_light.theme);
	server->caption_light = light;
	if (light.enabled && !server->caption_gpu_attempted && server->glass_marker_buffer && !server->mobile) {
		server->caption_gpu_attempted = true;
		server->caption_gpu = caption_glass_start(server->renderer);
	}
	if (server->caption_gpu && changed && !wl_list_empty(&server->toplevels)) caption_schedule_repaint(server);
}

static bool caption_motion_tick(struct mainline_server *server, uint64_t now) {
	if (!server->caption_gpu || server->locked) return false;
	bool active = false;
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (!window->caption_marker || window->minimized || window->fullscreen) continue;
		IconOpticalMotion previous[3];
		memcpy(previous, window->caption_motion, sizeof(previous));
		active |= caption_motion_step(window, now);
		bool changed = false;
		for (int i = 0; i < 3; i++) {
			changed |= previous[i].hover.value != window->caption_motion[i].hover.value ||
				previous[i].contact.value != window->caption_motion[i].contact.value;
		}
		if (!changed) continue;
		struct mainline_output *output;
		wl_list_for_each(output, &server->outputs, link) {
			if (!output->wlr_output->enabled) continue;
			struct wlr_scene_output *scene = wlr_scene_get_scene_output(server->scene, output->wlr_output);
			struct wlr_box frame, clip;
			if (scene && caption_clip(window, scene, &frame, &clip)) {
				wlr_damage_ring_add_box(&scene->damage_ring, &clip);
				wlr_output_schedule_frame(output->wlr_output);
			}
		}
	}
	return active;
}
#else
static bool caption_motion_tick(struct mainline_server *server, uint64_t now) { return false; }
#endif

#endif
