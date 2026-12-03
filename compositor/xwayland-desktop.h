/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_XWAYLAND_DESKTOP_H
#define MAINLINE_XWAYLAND_DESKTOP_H

#ifdef MAINLINE_HAS_XWAYLAND

struct mainline_xwayland_window {
	struct mainline_toplevel window;
	struct wl_listener associate, dissociate, configure, activate, geometry, scene_destroy;
	bool managed;
};

static struct mainline_toplevel *xwayland_parent(struct mainline_toplevel *window) {
	struct wlr_xwayland_surface *parent = window->x11->parent;
	struct mainline_xwayland_window *entry = parent ? parent->data : NULL;
	return entry && entry->managed && entry->window.surface->mapped
		? &entry->window : NULL;
}

static void xwayland_position_popup(struct mainline_toplevel *window) {
	int parent_x = 0, parent_y = 0;
	wlr_scene_node_coords(&window->scene_tree->node.parent->node, &parent_x, &parent_y);
	wlr_scene_node_set_position(&window->scene_tree->node, window->x11->x - parent_x, window->x11->y - parent_y);
}

static void xwayland_reposition_popup(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
	struct wlr_scene_surface *scene = wlr_scene_surface_try_from_buffer(buffer);
	struct wlr_xwayland_surface *popup = scene ? wlr_xwayland_surface_try_from_wlr_surface(scene->surface) : NULL;
	if (!popup || !popup->override_redirect || !popup->data) {
		return;
	}
	struct mainline_xwayland_window *entry = popup->data;
	if (!entry->window.scene_tree) {
		return;
	}
	wlr_scene_node_coords(&entry->window.scene_tree->node, &x, &y);
	if (popup->x != xwayland_coordinate(x) || popup->y != xwayland_coordinate(y)) {
		xwayland_configure(&entry->window, popup->width, popup->height);
	}
}

static void xwayland_reposition_popups(struct mainline_toplevel *window) {
	/* Attached popups move with their scene parent. Keep their X coordinates
	 * at the same origin for button events and client-positioned submenus. */
	wlr_scene_node_for_each_buffer(&window->scene_tree->node, xwayland_reposition_popup, NULL);
}

static void xwayland_mapped(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, map);
	struct wlr_xwayland_surface *x11 = window->x11;
	struct mainline_xwayland_window *entry = x11->data;
	if (!window->scene_tree) {
		return;
	}
	entry->managed = !x11->override_redirect;
	struct mainline_toplevel *parent = xwayland_parent(window);
	if (!entry->managed) {
		window->scene_tree->node.data = NULL;
		if (!parent) {
			struct mainline_toplevel *focused = window->server->focused;
			if (focused && focused->x11 && x11->pid > 0 && x11->pid == focused->x11->pid) {
				parent = focused;
			}
		}
		if (parent) {
			window_geometry_stop(parent);
		}
		wlr_scene_node_reparent(&window->scene_tree->node,
			parent ? parent->scene_tree : window->server->xwayland_popups);
		xwayland_position_popup(window);
		return;
	}
	window->scene_tree->node.data = window;
	window->server_decoration = x11->decorations == WLR_XWAYLAND_SURFACE_DECORATIONS_ALL;
	window->minimized = window->fullscreen = window->maximized = false;
	wlr_scene_node_set_enabled(&window->scene_tree->node, true);
	map_toplevel(window, parent ? parent->output : NULL, x11->maximized_horz && x11->maximized_vert, x11->fullscreen);
	window_decoration_draw(window, false);
}

static void xwayland_unmapped(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, unmap);
	struct mainline_xwayland_window *entry = window->x11->data;
	if (entry->managed) {
		entry->managed = false;
		unmap_toplevel(window);
	}
}

static void xwayland_committed(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, commit);
	struct mainline_xwayland_window *entry = window->x11->data;
	if (entry->managed && window->scene_tree && window->surface->mapped) {
		window_geometry_x11_commit(window);
		window_decoration_draw(window, false);
	}
}

static void xwayland_scene_destroyed(struct wl_listener *listener, void *data) {
	struct mainline_xwayland_window *entry = wl_container_of(listener, entry, scene_destroy);
	entry->window.caption = NULL;
	window_geometry_stop(&entry->window);
	wl_list_remove(&entry->scene_destroy.link);
	entry->window.scene_tree = NULL;
}

static void xwayland_associate(struct wl_listener *listener, void *data) {
	struct mainline_xwayland_window *entry = wl_container_of(listener, entry, associate);
	struct mainline_toplevel *window = &entry->window;
	window->surface = window->x11->surface;
	/* The exiting client's buffers are available until the scene unmaps. */
	window->unmap.notify = xwayland_unmapped;
	wl_signal_add(&window->surface->events.unmap, &window->unmap);
	window->scene_tree = wlr_scene_tree_create(window->x11->override_redirect
		? window->server->xwayland_popups : window->server->app_tree);
	if (!window->scene_tree || !wlr_scene_subsurface_tree_create(window->scene_tree, window->surface)) {
		wl_list_remove(&window->unmap.link);
		if (window->scene_tree) {
			wlr_scene_node_destroy(&window->scene_tree->node);
			window->scene_tree = NULL;
		}
		return;
	}
	entry->scene_destroy.notify = xwayland_scene_destroyed;
	wl_signal_add(&window->scene_tree->node.events.destroy, &entry->scene_destroy);
	window->map.notify = xwayland_mapped;
	wl_signal_add(&window->surface->events.map, &window->map);
	window->commit.notify = xwayland_committed;
	wl_signal_add(&window->surface->events.commit, &window->commit);
}

static void xwayland_dissociate(struct wl_listener *listener, void *data) {
	struct mainline_xwayland_window *entry = wl_container_of(listener, entry, dissociate);
	struct mainline_toplevel *window = &entry->window;
	if (window->map.notify) {
		wl_list_remove(&window->map.link);
		wl_list_remove(&window->unmap.link);
		wl_list_remove(&window->commit.link);
		window->map.notify = NULL;
	}
	window_transition_finish(window->closing);
	window->caption = NULL;
	if (window->scene_tree) {
		wlr_scene_node_destroy(&window->scene_tree->node);
	}
	window->surface = NULL;
}

static void xwayland_destroyed(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, destroy);
	struct mainline_xwayland_window *entry = window->x11->data;
	window_geometry_stop(window);
	struct wl_listener *listeners[] = {
		&entry->associate, &entry->dissociate, &entry->configure, &entry->activate, &entry->geometry,
		&window->destroy, &window->request_maximize, &window->request_fullscreen, &window->request_minimize,
		&window->request_move, &window->request_resize, &window->set_title, &window->set_app_id,
	};
	for (size_t i = 0; i < sizeof(listeners) / sizeof(*listeners); ++i) {
		wl_list_remove(&listeners[i]->link);
	}
	clear_parked_window(window);
	window->x11->data = NULL;
	free(entry);
}

static bool xwayland_managed(const struct mainline_toplevel *window) {
	const struct mainline_xwayland_window *entry = window->x11->data;
	return entry->managed && !window->server->locked;
}

static void xwayland_request_configure(struct wl_listener *listener, void *data) {
	struct mainline_xwayland_window *entry = wl_container_of(listener, entry, configure);
	struct mainline_toplevel *window = &entry->window;
	const struct wlr_xwayland_surface_configure_event *event = data;
	if (!window->surface || !window->surface->mapped || !entry->managed) {
		wlr_xwayland_surface_configure(window->x11, event->x, event->y, event->width, event->height);
	} else if (window->scene_tree) {
		if (window_is_placed(window)) {
			/* The current mode owns the placement, even when the app requests another size. */
			xwayland_configure(window, window->x11->width, window->x11->height);
		} else {
			if (event->width != window->x11->width || event->height != window->x11->height) {
				window_geometry_stop(window);
			}
			xwayland_configure(window, event->width, event->height);
		}
	}
}

static void xwayland_set_geometry(struct wl_listener *listener, void *data) {
	struct mainline_xwayland_window *entry = wl_container_of(listener, entry, geometry);
	if (entry->window.scene_tree && !entry->managed && entry->window.x11->override_redirect) {
		xwayland_position_popup(&entry->window);
	}
}

static void xwayland_request_activate(struct wl_listener *listener, void *data) {
	struct mainline_xwayland_window *entry = wl_container_of(listener, entry, activate);
	/* Focus follows compositor input. A background X11 request cannot raise itself. */
	if (xwayland_managed(&entry->window) && entry->window.server->focused == &entry->window) {
		focus_toplevel(&entry->window);
	}
}

static void xwayland_request_fullscreen(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, request_fullscreen);
	if (xwayland_managed(window)) {
		window_state(window, window->maximized, window->x11->fullscreen, NULL);
	}
}

static void xwayland_request_maximize(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, request_maximize);
	if (xwayland_managed(window)) {
		window_state(window, window->x11->maximized_horz && window->x11->maximized_vert, window->fullscreen, NULL);
	}
}

static void xwayland_request_minimize(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, request_minimize);
	const struct wlr_xwayland_minimize_event *event = data;
	if (xwayland_managed(window)) {
		set_window_minimized(window, event->minimize);
	}
}

static bool xwayland_can_grab(struct mainline_toplevel *window) {
	struct wlr_seat *seat = window->server->seat;
	return xwayland_managed(window) && seat->pointer_state.button_count > 0 &&
		seat->pointer_state.focused_surface && wlr_surface_get_root_surface(seat->pointer_state.focused_surface) == window->surface;
}

static void xwayland_request_move(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, request_move);
	if (xwayland_can_grab(window)) {
		begin_interactive(window, MAINLINE_CURSOR_MOVE, 0);
	}
}

static void xwayland_request_resize(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, request_resize);
	const struct wlr_xwayland_resize_event *event = data;
	if (xwayland_can_grab(window)) {
		begin_interactive(window, MAINLINE_CURSOR_RESIZE, event->edges);
	}
}

static void server_new_xwayland_surface(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, new_xwayland_surface);
	struct wlr_xwayland_surface *surface = data;
	struct mainline_xwayland_window *entry = calloc(1, sizeof(*entry));
	if (!entry) {
		return;
	}
	struct mainline_toplevel *window = &entry->window;
	window->server = server;
	window->x11 = surface;
	window->id = ++server->next_window_id;
	surface->data = entry;
	struct {
		struct wl_signal *signal;
		struct wl_listener *listener;
		wl_notify_func_t notify;
	} handlers[] = {
		{&surface->events.associate, &entry->associate, xwayland_associate},
		{&surface->events.dissociate, &entry->dissociate, xwayland_dissociate},
		{&surface->events.request_configure, &entry->configure, xwayland_request_configure},
		{&surface->events.request_activate, &entry->activate, xwayland_request_activate},
		{&surface->events.set_geometry, &entry->geometry, xwayland_set_geometry},
		{&surface->events.destroy, &window->destroy, xwayland_destroyed},
		{&surface->events.request_fullscreen, &window->request_fullscreen, xwayland_request_fullscreen},
		{&surface->events.request_maximize, &window->request_maximize, xwayland_request_maximize},
		{&surface->events.request_minimize, &window->request_minimize, xwayland_request_minimize},
		{&surface->events.request_move, &window->request_move, xwayland_request_move},
		{&surface->events.request_resize, &window->request_resize, xwayland_request_resize},
		{&surface->events.set_title, &window->set_title, toplevel_title_changed},
		{&surface->events.set_class, &window->set_app_id, toplevel_app_id_changed},
	};
	for (size_t i = 0; i < sizeof(handlers) / sizeof(*handlers); ++i) {
		handlers[i].listener->notify = handlers[i].notify;
		wl_signal_add(handlers[i].signal, handlers[i].listener);
	}
}

static char *create_xauthority(const char *display) {
	static const char filename[] = "/mainline-xauth.XXXXXX";
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	char cookie[16];
	if (!runtime || runtime[0] != '/' || display[0] != ':' ||
			getrandom(cookie, sizeof(cookie), 0) != sizeof(cookie)) {
		return NULL;
	}
	char *path = malloc(strlen(runtime) + sizeof(filename));
	if (!path) {
		return NULL;
	}
	strcpy(path, runtime);
	strcat(path, filename);
	int fd = mkstemp(path);
	if (fd < 0) {
		free(path);
		return NULL;
	}
	FILE *file = fdopen(fd, "wb");
	char method[] = "MIT-MAGIC-COOKIE-1";
	Xauth entry = {.family = FamilyWild, .address = "", .number_length = strlen(display + 1),
		.number = (char *)display + 1, .name_length = sizeof(method) - 1, .name = method,
		.data_length = sizeof(cookie), .data = cookie};
	if (!file) {
		close(fd);
	} else {
		bool written = XauWriteAuth(file, &entry) != 0;
		if (fclose(file) == 0 && written) {
			return path;
		}
	}
	unlink(path);
	free(path);
	return NULL;
}

static void start_xwayland(struct mainline_server *server, struct wlr_compositor *compositor) {
	const char *enabled = getenv("MAINLINE_SHELL_XWAYLAND");
	const char *library = getenv("MAINLINE_SHELL_LIBDIR");
	if (server->mobile || !library || library[0] != '/' ||
			(enabled ? strcmp(enabled, "1") != 0 : server->testing || !server->session) ||
			access("/usr/bin/Xwayland", X_OK) != 0) {
		return;
	}
	char launcher[4096];
	if (snprintf(launcher, sizeof(launcher), "%s/mainline-xwayland-launch", library) >= (int)sizeof(launcher) ||
			access(launcher, X_OK) != 0 || setenv("WLR_XWAYLAND", launcher, true) < 0) {
		return;
	}
	server->xwayland = wlr_xwayland_create(server->wl_display, compositor, true);
	if (!server->xwayland) {
		wlr_log(WLR_ERROR, "Could not start Xwayland");
		return;
	}
	server->xauthority = create_xauthority(server->xwayland->display_name);
	server->xwayland_popups = wlr_scene_tree_create(server->layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY]);
	if (server->xwayland_popups && server->desktop_dock_tree) {
		wlr_scene_node_place_below(&server->xwayland_popups->node, &server->desktop_dock_tree->node);
	}
	if (!server->xauthority || !server->xwayland_popups ||
			setenv("MAINLINE_SHELL_XAUTHORITY", server->xauthority, true) < 0 ||
			setenv("XAUTHORITY", server->xauthority, true) < 0 ||
			setenv("DISPLAY", server->xwayland->display_name, true) < 0) {
		wlr_log(WLR_ERROR, "Could not configure authenticated Xwayland");
		wlr_xwayland_destroy(server->xwayland);
		server->xwayland = NULL;
		unsetenv("DISPLAY");
		unsetenv("XAUTHORITY");
		unsetenv("MAINLINE_SHELL_XAUTHORITY");
		return;
	}
	server->new_xwayland_surface.notify = server_new_xwayland_surface;
	wl_signal_add(&server->xwayland->events.new_surface, &server->new_xwayland_surface);
	wlr_xwayland_set_seat(server->xwayland, server->seat);
}

static void finish_xwayland(struct mainline_server *server) {
	if (server->xwayland) {
		wl_list_remove(&server->new_xwayland_surface.link);
		wlr_xwayland_destroy(server->xwayland);
		server->xwayland = NULL;
	}
	if (server->xauthority) {
		unlink(server->xauthority);
		free(server->xauthority);
	}
}

static void xwayland_update_seat(struct mainline_server *server) {
	if (server->xwayland) {
		wlr_xwayland_set_seat(server->xwayland, server->locked ? NULL : server->seat);
	}
}

#else

static void start_xwayland(struct mainline_server *server, struct wlr_compositor *compositor) {}
static void finish_xwayland(struct mainline_server *server) {}
static void xwayland_update_seat(struct mainline_server *server) {}

#endif
#endif
