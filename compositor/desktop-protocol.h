/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_PROTOCOL_H
#define MAINLINE_DESKTOP_PROTOCOL_H

static void emit_desktop_changed(void *data) {
	struct mainline_server *server = data;
	server->desktop_update = NULL;
	struct wl_resource *client;
	wl_resource_for_each(client, &server->desktop_clients) {
		mainline_desktop_v1_send_changed(client);
	}
}

static void desktop_changed(struct mainline_server *server) {
	if (!server->desktop_update && !wl_list_empty(&server->desktop_clients)) {
		server->desktop_update = wl_event_loop_add_idle(wl_display_get_event_loop(server->wl_display),
			emit_desktop_changed, server);
	}
}

static bool send_shortcut(struct mainline_server *server, const char *action) {
	return send_shortcut_to(server, preferred_output(server), action);
}

static bool send_shortcut_to(struct mainline_server *server, struct mainline_output *output, const char *action) {
	if (server->locked) {
		return false;
	}
	if (!output || wl_list_empty(&server->desktop_clients)) {
		return false;
	}
	struct wl_resource *client;
	wl_resource_for_each(client, &server->desktop_clients) {
		mainline_desktop_v1_send_shortcut(client, output->wlr_output->name, action);
	}
	return true;
}

static bool send_window_menu(struct mainline_toplevel *window, int x, int y) {
	if (!window || window->server->locked || window->server->mobile || !workspace_window_visible(window)) {
		return false;
	}
	bool delivered = false;
	struct wl_resource *client;
	wl_resource_for_each(client, &window->server->desktop_clients) {
		if (wl_resource_get_version(client) >= MAINLINE_DESKTOP_V1_WINDOW_MENU_SINCE_VERSION) {
			mainline_desktop_v1_send_window_menu(client, window->output->wlr_output->name, window->id, x, y);
			delivered = true;
		}
	}
	return delivered;
}

static bool shortcut_window_menu(struct mainline_toplevel *window) {
	if (!window) {
		return false;
	}
	const struct wlr_scene_node *node = &window->scene_tree->node;
	return send_window_menu(window, node->x + 8, node->y + 4);
}

static struct mainline_output *named_output(struct mainline_server *server, const char *name) {
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->wlr_output->enabled && strcmp(output->wlr_output->name, name) == 0) {
			return output;
		}
	}
	return NULL;
}

static void desktop_destroy(struct wl_client *client, struct wl_resource *resource) {
	wl_resource_destroy(resource);
}

static const char *string_or_empty(const char *text) {
	return text ? text : "";
}

static void desktop_get_state(struct wl_client *client, struct wl_resource *resource) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	struct mainline_output *output;
	struct mainline_output *focused = preferred_output(server);
	wl_list_for_each(output, &server->outputs, link) {
		struct wlr_output *handle = output->wlr_output;
		struct wlr_box area;
		wlr_output_layout_get_box(server->output_layout, handle, &area);
		mainline_desktop_v1_send_output(resource, handle->name, string_or_empty(handle->make),
			string_or_empty(handle->model), string_or_empty(handle->serial), area.x, area.y, area.width, area.height,
			handle->width, handle->height, handle->refresh, wl_fixed_from_double(handle->scale),
			handle->transform, handle->enabled, output == focused);
	}
	if (server->locked) {
		mainline_desktop_v1_send_done(resource);
		return;
	}

	struct mainline_toplevel *window;
	bool has_workspaces = wl_resource_get_version(resource) >= MAINLINE_DESKTOP_V1_WORKSPACE_SINCE_VERSION;
	bool has_snap = wl_resource_get_version(resource) >= MAINLINE_DESKTOP_V1_WINDOW_STATE_SNAP_LEFT_SINCE_VERSION;
	if (has_workspaces) {
		wl_list_for_each(output, &server->outputs, link) {
			if (!workspace_available(output)) {
				continue;
			}
			uint32_t counts[MAINLINE_WORKSPACE_COUNT] = {0};
			wl_list_for_each(window, &server->toplevels, link) {
				if (window->output == output) {
					counts[window->workspace]++;
				}
			}
			for (uint32_t n = 0; n < MAINLINE_WORKSPACE_COUNT; n++) {
				mainline_desktop_v1_send_workspace(resource, output->wlr_output->name,
					n + 1, n == output->active_workspace, counts[n]);
			}
		}
	}
	wl_list_for_each(window, &server->toplevels, link) {
		if (!has_workspaces && workspace_available(window->output) && !workspace_on_active(window)) {
			continue;
		}
		struct wlr_box geometry = window_geometry(window);
		struct wlr_scene_node *node = &window->scene_tree->node;
		uint32_t flags = (window == server->focused ? MAINLINE_DESKTOP_V1_WINDOW_STATE_FOCUSED : 0)
			| (window->maximized ? MAINLINE_DESKTOP_V1_WINDOW_STATE_MAXIMIZED : 0)
			| (window->fullscreen ? MAINLINE_DESKTOP_V1_WINDOW_STATE_FULLSCREEN : 0)
			| (window->minimized ? MAINLINE_DESKTOP_V1_WINDOW_STATE_MINIMIZED : 0);
		if (has_snap) {
			if (window->snap == WINDOW_SNAP_LEFT) {
				flags |= MAINLINE_DESKTOP_V1_WINDOW_STATE_SNAP_LEFT;
			} else if (window->snap == WINDOW_SNAP_RIGHT) {
				flags |= MAINLINE_DESKTOP_V1_WINDOW_STATE_SNAP_RIGHT;
			}
		}
		pid_t pid = window_pid(window);
		mainline_desktop_v1_send_window(resource, window->id, pid, window_title(window),
			window_app_id(window), window->output ? window->output->wlr_output->name : "",
			flags, node->x, node->y, geometry.width, geometry.height);
		if (has_workspaces && workspace_available(window->output)) {
			mainline_desktop_v1_send_window_workspace(resource, window->id,
				window->workspace + 1, workspace_on_active(window));
		}
	}
	mainline_desktop_v1_send_done(resource);
}

static void desktop_focus_output(struct wl_client *client, struct wl_resource *resource, const char *name) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	struct mainline_output *output = server->locked ? NULL : named_output(server, name);
	if (output) {
		server->active_output = output;
		desktop_changed(server);
	}
	mainline_desktop_v1_send_result(resource, output != NULL);
}

static void desktop_manage_window(struct wl_client *client, struct wl_resource *resource,
		uint32_t id, uint32_t action, const char *output_name) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	if (server->locked) {
		mainline_desktop_v1_send_result(resource, 0);
		return;
	}
	struct mainline_toplevel *window;
	bool success = false;
	wl_list_for_each(window, &server->toplevels, link) {
		if (window->id != id) {
			continue;
		}
		success = true;
		switch (action) {
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_FOCUS:
			focus_toplevel(window);
			break;
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_CLOSE:
			request_window_close(window);
			break;
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_MINIMIZE:
			set_window_minimized(window, true);
			break;
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_MAXIMIZE:
			window_state(window, !window->maximized, window->fullscreen, NULL);
			break;
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_FULLSCREEN:
			window_state(window, window->maximized, !window->fullscreen, NULL);
			break;
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_LEFT:
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_RIGHT:
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_UNSNAP:
			success = wl_resource_get_version(resource) >= MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_LEFT_SINCE_VERSION
				&& snap_window(window, action == MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_LEFT ? WINDOW_SNAP_LEFT :
					action == MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_RIGHT ? WINDOW_SNAP_RIGHT : WINDOW_FLOATING);
			break;
		case MAINLINE_DESKTOP_V1_WINDOW_ACTION_MOVE_TO_OUTPUT: {
			struct mainline_output *output = named_output(server, output_name);
			if (!output) {
				success = false;
				break;
			}
			move_window_to_output(window, output);
			break;
		}
		default:
			success = false;
		}
		break;
	}
	mainline_desktop_v1_send_result(resource, success);
}

static void desktop_configure_bindings(struct wl_client *client, struct wl_resource *resource, int32_t fd, uint32_t apply) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	char error[192] = "";
	binding_configure(server, fd, apply != 0, error, sizeof(error));
	close(fd);
	mainline_desktop_v1_send_bindings_result(resource, !*error, error);
}

static void desktop_select_workspace(struct wl_client *client, struct wl_resource *resource,
		const char *name, uint32_t number) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	mainline_desktop_v1_send_result(resource, workspace_select(named_output(server, name), number));
}

static void desktop_move_to_workspace(struct wl_client *client, struct wl_resource *resource,
		uint32_t id, uint32_t number) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (window->id == id) {
			mainline_desktop_v1_send_result(resource, workspace_move_window(window, number));
			return;
		}
	}
	mainline_desktop_v1_send_result(resource, 0);
}

static void desktop_reload_decoration_theme(struct wl_client *client, struct wl_resource *resource) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	if (!server->mobile) {
		window_decoration_reload_theme(server);
	}
	mainline_desktop_v1_send_result(resource, !server->mobile);
}

static void desktop_logout(struct wl_client *client, struct wl_resource *resource) {
	struct mainline_server *server = wl_resource_get_user_data(resource);
	bool available = !server->mobile && !server->locked;
	mainline_desktop_v1_send_result(resource, available);
	if (available) {
		wl_client_flush(client);
		stop_compositor(server);
	}
}

static void desktop_set_dock_anchor(struct wl_client *client,struct wl_resource *resource,
		uint32_t id,struct wl_resource *dock,int x,int y,int width,int height) {
	struct mainline_server *server=wl_resource_get_user_data(resource);
	if(server->locked||server->mobile||wl_resource_get_client(dock)!=client||
			!client_is_shell_program(client,"mainline-shell")||
			x<0||x>8192||y<0||y>8192||width<1||width>128||height<1||height>128) {
		return;
	}
	struct wlr_surface *surface=wlr_surface_from_resource(dock);
	struct wlr_layer_surface_v1 *layer=wlr_layer_surface_v1_try_from_wlr_surface(surface);
	if(!layer||(strcmp(layer->namespace,"mainline-handle")&&strcmp(layer->namespace,"mainline-dock")))return;
	struct mainline_toplevel *window;
	wl_list_for_each(window,&server->toplevels,link) {
		if(window->id==id&&window->output&&window->output->wlr_output==layer->output) {
			window_dock_anchor_set(window,surface,(struct wlr_box){x,y,width,height});
			return;
		}
	}
}

static const struct mainline_desktop_v1_interface desktop_impl = {
	.destroy = desktop_destroy,
	.get_state = desktop_get_state,
	.focus_output = desktop_focus_output,
	.manage_window = desktop_manage_window,
	.configure_bindings = desktop_configure_bindings,
	.select_workspace = desktop_select_workspace,
	.move_to_workspace = desktop_move_to_workspace,
	.reload_decoration_theme = desktop_reload_decoration_theme,
	.logout = desktop_logout,
	.set_dock_anchor = desktop_set_dock_anchor,
};

static void desktop_resource_destroy(struct wl_resource *resource) {
	wl_list_remove(wl_resource_get_link(resource));
}

static void bind_desktop(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
	uid_t uid;
	wl_client_get_credentials(client, NULL, &uid, NULL);
	if (uid != geteuid()) {
		wl_client_post_implementation_error(client, "Mainline desk actions belong to the desktop user");
		return;
	}
	struct mainline_server *server = data;
	struct wl_resource *resource = wl_resource_create(client, &mainline_desktop_v1_interface, version, id);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_list_insert(&server->desktop_clients, wl_resource_get_link(resource));
	wl_resource_set_implementation(resource, &desktop_impl, server, desktop_resource_destroy);
}

#endif
