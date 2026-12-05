/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_SESSION_LOCK_H
#define MAINLINE_SESSION_LOCK_H

struct mainline_lock {
	struct mainline_server *server;
	struct wlr_session_lock_v1 *handle;
	struct wl_listener new_surface, unlock, destroy;
	bool acknowledged;
};

struct mainline_lock_surface {
	struct mainline_server *server;
	struct wlr_session_lock_surface_v1 *handle;
	struct wlr_scene_tree *tree;
	struct wl_listener map, destroy;
};

static void focus_lock_surface(struct mainline_server *server, struct wlr_surface *surface) {
	if (!server->locked || !surface || !wlr_session_lock_surface_v1_try_from_wlr_surface(wlr_surface_get_root_surface(surface))) {
		return;
	}
	focus_keyboard(server, surface);
}

static void arrange_lock_surface(struct mainline_lock_surface *surface, const struct wlr_box *area) {
	wlr_scene_node_set_position(&surface->tree->node, area->x, area->y);
	if (surface->handle->pending.width != (uint32_t)area->width ||
			surface->handle->pending.height != (uint32_t)area->height) {
		wlr_session_lock_surface_v1_configure(surface->handle, area->width, area->height);
	}
}

static void arrange_lock(struct mainline_output *output) {
	struct mainline_server *server = output->server;
	if (!server->locked || !output->wlr_output->enabled) {
		if (output->lock_background) {
			wlr_scene_node_set_enabled(&output->lock_background->node, false);
		}
		return;
	}
	struct wlr_box area;
	wlr_output_layout_get_box(server->output_layout, output->wlr_output, &area);
	if (area.width <= 0 || area.height <= 0) {
		return;
	}
	static const float black[4] = {0, 0, 0, 1};
	if (!output->lock_background) {
		output->lock_background = wlr_scene_rect_create(server->lock_backgrounds, area.width, area.height, black);
		if (!output->lock_background) {
			// A lock cannot leave any desktop frame exposed on allocation failure.
			stop_compositor(server);
			return;
		}
	}
	struct wlr_scene_rect *background = output->lock_background;
	wlr_scene_rect_set_size(background, area.width, area.height);
	wlr_scene_node_set_position(&background->node, area.x, area.y);
	wlr_scene_node_set_enabled(&background->node, true);
	if (server->lock) {
		struct wlr_session_lock_surface_v1 *surface;
		wl_list_for_each(surface, &server->lock->handle->surfaces, link) {
			if (surface->output == output->wlr_output && surface->data) {
				arrange_lock_surface(surface->data, &area);
			}
		}
	}
}

static void finish_lock_if_presented(struct mainline_server *server) {
	if (!server->lock || server->lock->acknowledged) {
		return;
	}
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->wlr_output->enabled && !output->lock_presented) {
			return;
		}
	}
	wlr_session_lock_v1_send_locked(server->lock->handle);
	server->lock->acknowledged = true;
}

static void on_lock_surface_map(struct wl_listener *listener, void *data) {
	struct mainline_lock_surface *surface = wl_container_of(listener, surface, map);
	struct mainline_output *selected = preferred_output(surface->server);
	if (!surface->server->seat->keyboard_state.focused_surface ||
			(selected && selected->wlr_output == surface->handle->output)) {
		focus_lock_surface(surface->server, surface->handle->surface);
	}
}

static void on_lock_surface_destroy(struct wl_listener *listener, void *data) {
	struct mainline_lock_surface *surface = wl_container_of(listener, surface, destroy);
	wl_list_remove(&surface->map.link);
	wl_list_remove(&surface->destroy.link);
	free(surface);
}

static void on_new_lock_surface(struct wl_listener *listener, void *data) {
	struct mainline_lock *lock = wl_container_of(listener, lock, new_surface);
	struct wlr_session_lock_surface_v1 *handle = data;
	struct mainline_output *output = find_output(lock->server, handle->output);
	if (!output || !output->wlr_output->enabled) {
		return;
	}
	struct mainline_lock_surface *surface = calloc(1, sizeof(*surface));
	if (!surface) {
		wl_resource_post_no_memory(handle->resource);
		return;
	}
	surface->server = lock->server;
	surface->handle = handle;
	surface->tree = wlr_scene_subsurface_tree_create(lock->server->lock_surfaces, handle->surface);
	if (!surface->tree) {
		free(surface);
		wl_resource_post_no_memory(handle->resource);
		return;
	}
	handle->data = surface;
	surface->map.notify = on_lock_surface_map;
	wl_signal_add(&handle->surface->events.map, &surface->map);
	surface->destroy.notify = on_lock_surface_destroy;
	wl_signal_add(&handle->events.destroy, &surface->destroy);
	arrange_lock(output);
}

static void on_unlock(struct wl_listener *listener, void *data) {
	struct mainline_lock *lock = wl_container_of(listener, lock, unlock);
	struct mainline_server *server = lock->server;
	server->locked = false;
	xwayland_update_seat(server);
	wlr_scene_node_set_enabled(&server->lock_backgrounds->node, false);
	wlr_scene_node_set_enabled(&server->lock_surfaces->node, false);
	wlr_seat_keyboard_notify_clear_focus(server->seat);
	focus_next(server);
	process_cursor_motion(server, 0);
	desktop_changed(server);
}

static void on_lock_destroy(struct wl_listener *listener, void *data) {
	struct mainline_lock *lock = wl_container_of(listener, lock, destroy);
	lock->server->lock = NULL;
	wl_list_remove(&lock->new_surface.link);
	wl_list_remove(&lock->unlock.link);
	wl_list_remove(&lock->destroy.link);
	free(lock);
}

static void new_lock(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, new_lock);
	struct wlr_session_lock_v1 *handle = data;
	if (server->lock || ((server->locked || !server->testing) &&
			!client_is_shell_program(wl_resource_get_client(handle->resource), "mainline-shell"))) {
		wlr_session_lock_v1_destroy(handle);
		return;
	}
	struct mainline_lock *lock = calloc(1, sizeof(*lock));
	if (!lock) {
		wl_resource_post_no_memory(handle->resource);
		return;
	}
	lock->server = server;
	lock->handle = handle;
	server->lock = lock;
	lock->new_surface.notify = on_new_lock_surface;
	wl_signal_add(&handle->events.new_surface, &lock->new_surface);
	lock->unlock.notify = on_unlock;
	wl_signal_add(&handle->events.unlock, &lock->unlock);
	lock->destroy.notify = on_lock_destroy;
	wl_signal_add(&handle->events.destroy, &lock->destroy);

	bool already_locked = server->locked;
	cancel_screenshot(server);
	server->locked = true;
	overview_reset(server);
	xwayland_update_seat(server);
	window_transitions_reset(server);
	binding_cancel(server);
	desktop_changed(server);
	wlr_scene_node_set_enabled(&server->lock_backgrounds->node, true);
	wlr_scene_node_set_enabled(&server->lock_surfaces->node, true);
	reset_cursor_mode(server);
	wlr_seat_pointer_end_grab(server->seat);
	wlr_seat_keyboard_end_grab(server->seat);
	wlr_seat_touch_end_grab(server->seat);
	for (int n = 0; n < 32; n++) {
		struct wlr_touch_point *point = wlr_seat_touch_get_point(server->seat, n);
		if (point) {
			wlr_seat_touch_notify_cancel(server->seat, point->client);
		}
		server->contacts[n].device = NULL;
	}
	wlr_seat_pointer_notify_clear_focus(server->seat);
	wlr_seat_keyboard_notify_clear_focus(server->seat);
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		mobile_rotation_finish(output);
		if (!already_locked) {
			output->lock_presented = false;
		}
		arrange_lock(output);
		wlr_output_schedule_frame(output->wlr_output);
	}
	finish_lock_if_presented(server);
}

static void launch_locker(struct mainline_server *server) {
	if (server->lock || server->locker_pid > 0) {
		return;
	}
	const char *library = getenv("MAINLINE_SHELL_LIBDIR");
	char helper[PATH_MAX];
	int length = snprintf(helper, sizeof(helper), "%s/desktop.py", library ? library : "/usr/lib/mainline-shell");
	if (length < 0 || (size_t)length >= sizeof(helper) || helper[0] != '/') {
		wlr_log(WLR_ERROR, "Invalid path to the session locker helper");
		return;
	}
	pid_t child = fork();
	if (child < 0) {
		wlr_log(WLR_ERROR, "Could not start the session locker");
	} else if (!child) {
		reset_child_signals();
		execlp("python3", "python3", "-B", helper, "lock", (void *)NULL);
		perror("Mainline session locker");
		_exit(127);
	} else {
		server->locker_pid = child;
	}
}

#endif
