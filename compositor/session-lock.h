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
	server->idle_blanked = server->idle_requested = false;
	mainline_idle_activity(server);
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
	wlr_scene_node_set_enabled(&server->lock_surfaces->node, !server->idle_blanked);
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
	int length = snprintf(helper, sizeof(helper), "%s/mainline-shell", library ? library : "/usr/lib/mainline-shell");
	if (length < 0 || (size_t)length >= sizeof(helper) || helper[0] != '/') {
		wlr_log(WLR_ERROR, "Invalid path to the session locker helper");
		return;
	}
	pid_t child = fork();
	if (child < 0) {
		wlr_log(WLR_ERROR, "Could not start the session locker");
	} else if (!child) {
		reset_child_signals();
		execl(helper, helper, "--wayland", "--lock", (void *)NULL);
		perror("Mainline session locker");
		_exit(127);
	} else {
		server->locker_pid = child;
	}
}

/* Keep the compositor's black security plane mapped while blanked. Do not
 * disable a wl_output here: that would remove lock surfaces and could expose
 * newly added outputs during resume. Hardware DPMS is a separate backend job. */
static uint64_t mainline_idle_now(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}

struct idle_visible {
	struct wlr_idle_inhibit_manager_v1 *manager;
	bool found;
};

static void idle_check_buffer(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
	struct idle_visible *visible = data;
	if (visible->found || !buffer->primary_output) return;
	struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);
	if (!scene_surface) return;
	struct wlr_idle_inhibitor_v1 *inhibitor;
	wl_list_for_each(inhibitor, &visible->manager->inhibitors, link) {
		if (inhibitor->surface == scene_surface->surface) {
			visible->found = true;
			return;
		}
	}
}

static void mainline_idle_update_inhibition(struct mainline_server *server) {
	bool found = false;
	bool check = !server->locked && !wl_list_empty(&server->idle_inhibit->inhibitors);
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		struct idle_visible visible = { .manager = server->idle_inhibit };
		if (check && output->wlr_output->enabled) {
			struct wlr_scene_output *scene = wlr_scene_get_scene_output(server->scene, output->wlr_output);
			if (scene) wlr_scene_output_for_each_buffer(scene, idle_check_buffer, &visible);
		}
		parent_idle_output(output, visible.found);
		found |= visible.found;
		if (found && !server->parent_idle_manager) break;
	}
	if (found == server->idle_inhibited) return;
	server->idle_inhibited = found;
	wlr_idle_notifier_v1_set_inhibited(server->idle_notifier, found);
	/* Start a fresh timeout when the last visible inhibitor stops. */
	server->idle_last = mainline_idle_now();
}

static unsigned mainline_idle_seconds(struct mainline_server *server) {
	if (server->testing) {
		const char *v = getenv("MAINLINE_TEST_IDLE_SECONDS");
		long n = v ? strtol(v, NULL, 10) : 0;
		return n > 0 && n <= 60 ? (unsigned)n : 0;
	}
	const char *config = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
	char path[PATH_MAX];
	int n = config && *config ? snprintf(path,sizeof(path),"%s/mainline-shell/settings.json",config) :
		snprintf(path,sizeof(path),"%s/.config/mainline-shell/settings.json",home ? home : "");
	static const unsigned seconds[] = {30,60,120,300,600,0};
	unsigned index = 2;
	if (n > 0 && (size_t)n < sizeof(path)) {
		struct json_object *root = json_object_from_file(path), *value;
		if (root) {
			if (json_object_object_get_ex(root,"timeout",&value) && json_object_is_type(value,json_type_int)) {
				int i = json_object_get_int(value);
				if (i >= 0 && i < 6) index = (unsigned)i;
			}
			json_object_put(root);
		}
	}
	return seconds[index];
}
static void mainline_idle_blank(struct mainline_server *server,bool blank) {
	if (!server->locked || blank == server->idle_blanked) return;
	server->idle_blanked = blank;
	wlr_scene_node_set_enabled(&server->lock_surfaces->node,!blank);
	struct mainline_output *output;
	wl_list_for_each(output,&server->outputs,link) wlr_output_schedule_frame(output->wlr_output);
	if (blank) wlr_seat_pointer_notify_clear_focus(server->seat);
	else process_cursor_motion(server,0);
}
static bool mainline_idle_activity(struct mainline_server *server) {
	wlr_idle_notifier_v1_notify_activity(server->idle_notifier,server->seat);
	if (!server->idle_timer) return false;
	bool waking = server->idle_blanked;
	server->idle_last = mainline_idle_now();
	server->idle_requested = false;
	mainline_idle_blank(server,false);
	if (server->locked && !server->lock) launch_locker(server);
	wl_event_source_timer_update(server->idle_timer,1000);
	return waking;
}
static int mainline_idle_tick(void *data) {
	struct mainline_server *server = data;
	mainline_idle_update_inhibition(server);
	unsigned seconds = mainline_idle_seconds(server);
	if (!server->idle_inhibited && seconds && mainline_idle_now()-server->idle_last >= (uint64_t)seconds*1000) {
		server->idle_requested = true;
		if (!server->lock) launch_locker(server);
		/* Blank only after the compositor has presented the black plane. */
		if (server->lock && server->lock->acknowledged) mainline_idle_blank(server,true);
	}
	wl_event_source_timer_update(server->idle_timer,1000);
	return 0;
}
#endif
