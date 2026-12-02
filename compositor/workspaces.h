/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_WORKSPACES_H
#define MAINLINE_WORKSPACES_H

static bool workspace_available(const struct mainline_output *output) {
	return output && output->wlr_output->enabled && output->workspaces[0].windows;
}

static void workspace_finish_output(struct mainline_output *output) {
	for (size_t n = 0; n < MAINLINE_WORKSPACE_COUNT; n++) {
		struct mainline_workspace *workspace = &output->workspaces[n];
		if (workspace->windows) {
			wlr_scene_node_destroy(&workspace->windows->node);
		}
		if (workspace->fullscreen) {
			wlr_scene_node_destroy(&workspace->fullscreen->node);
		}
		*workspace = (struct mainline_workspace){0};
	}
}

static void workspace_init_output(struct mainline_output *output) {
	struct mainline_server *server = output->server;
	if (server->mobile) {
		return;
	}
	for (size_t n = 0; n < MAINLINE_WORKSPACE_COUNT; n++) {
		struct mainline_workspace *workspace = &output->workspaces[n];
		workspace->windows = wlr_scene_tree_create(server->app_tree);
		workspace->fullscreen = wlr_scene_tree_create(server->fullscreen_tree);
		if (!workspace->windows || !workspace->fullscreen) {
			wlr_log(WLR_ERROR, "Could not create workspaces for %s", output->wlr_output->name);
			workspace_finish_output(output);
			return;
		}
		wlr_scene_node_set_enabled(&workspace->windows->node, n == 0);
		wlr_scene_node_set_enabled(&workspace->fullscreen->node, n == 0);
	}
}

static bool workspace_on_active(const struct mainline_toplevel *window) {
	const struct mainline_output *output = window->output;
	return output && output->wlr_output->enabled &&
		(!output->workspaces[0].windows || window->workspace == output->active_workspace);
}

static bool workspace_window_visible(const struct mainline_toplevel *window) {
	return window && workspace_on_active(window) && !window->minimized &&
		window->xdg_toplevel->base->surface->mapped;
}

static struct mainline_toplevel *workspace_front_window(const struct mainline_output *output) {
	struct mainline_toplevel *window;
	wl_list_for_each(window, &output->server->toplevels, link) {
		if (window->output == output && workspace_window_visible(window)) {
			return window;
		}
	}
	return NULL;
}

static void workspace_place_window(struct mainline_toplevel *window) {
	struct mainline_server *server = window->server;
	/* Mobile keeps all apps in focus order under the navigation and keyboard layers. */
	struct wlr_scene_tree *parent = window->fullscreen && !server->mobile
		? server->fullscreen_tree : server->app_tree;
	if (window->output && window->output->workspaces[0].windows) {
		struct mainline_workspace *workspace = &window->output->workspaces[window->workspace];
		parent = window->fullscreen ? workspace->fullscreen : workspace->windows;
	}
	if (window->scene_tree->node.parent != parent) {
		wlr_scene_node_reparent(&window->scene_tree->node, parent);
	}
}

static void workspace_sync_pointer(struct mainline_output *output) {
	struct mainline_server *server = output->server;
	if (server->caption_press && server->caption_press->output == output &&
			!workspace_window_visible(server->caption_press)) {
		window_decoration_cancel(server->caption_press);
	}
	if (server->caption_hover && server->caption_hover->output == output &&
			!workspace_window_visible(server->caption_hover)) {
		window_decoration_hover(server, NULL, CAPTION_TARGET_NONE);
	}
	if (server->grabbed_toplevel && server->grabbed_toplevel->output == output &&
			!workspace_window_visible(server->grabbed_toplevel)) {
		reset_cursor_mode(server);
	}
	if (server->cursor_mode == MAINLINE_CURSOR_PASSTHROUGH &&
			wlr_output_layout_output_at(server->output_layout, server->cursor->x, server->cursor->y) == output->wlr_output) {
		process_cursor_motion(server, 0);
	}
}

static void workspace_set_active(struct mainline_output *output, uint32_t index) {
	if (index == output->active_workspace) {
		return;
	}
	struct mainline_workspace *before = &output->workspaces[output->active_workspace];
	struct mainline_workspace *after = &output->workspaces[index];
	output->active_workspace = index;
	wlr_scene_node_set_enabled(&before->windows->node, false);
	wlr_scene_node_set_enabled(&before->fullscreen->node, false);
	wlr_scene_node_set_enabled(&after->windows->node, true);
	wlr_scene_node_set_enabled(&after->fullscreen->node, true);
	arrange_layers(output);
	workspace_sync_pointer(output);
	desktop_changed(output->server);
}

static void workspace_reveal(struct mainline_toplevel *window) {
	if (!window->server->locked && workspace_available(window->output)) {
		workspace_set_active(window->output, window->workspace);
	}
}

static void workspace_focus_output(struct mainline_output *output) {
	struct mainline_server *server = output->server;
	if (server->locked) {
		return;
	}
	server->active_output = output;
	struct mainline_toplevel *candidate = workspace_front_window(output);
	if (candidate) {
		focus_toplevel(candidate);
	} else {
		if (server->focused) {
			wlr_xdg_toplevel_set_activated(server->focused->xdg_toplevel, false);
			if (server->focused->foreign) {
				wlr_foreign_toplevel_handle_v1_set_activated(server->focused->foreign, false);
			}
			server->focused = NULL;
		}
		wlr_seat_keyboard_notify_clear_focus(server->seat);
	}
	desktop_changed(server);
}

static bool workspace_select(struct mainline_output *output, uint32_t number) {
	if (!workspace_available(output) || output->server->locked || number == 0 || number > MAINLINE_WORKSPACE_COUNT) {
		return false;
	}
	workspace_set_active(output, number - 1);
	workspace_focus_output(output);
	return true;
}

static bool workspace_move_window(struct mainline_toplevel *window, uint32_t number) {
	if (!window || window->server->locked || !workspace_available(window->output) ||
			!window->xdg_toplevel->base->surface->mapped || number == 0 || number > MAINLINE_WORKSPACE_COUNT) {
		return false;
	}
	if (window->workspace == number - 1) {
		return true;
	}
	struct mainline_output *output = window->output;
	clear_parked_window(window);
	window->workspace = number - 1;
	workspace_place_window(window);
	arrange_layers(output);
	workspace_sync_pointer(output);
	if (window == window->server->focused && !workspace_window_visible(window)) {
		workspace_focus_output(output);
	}
	desktop_changed(window->server);
	return true;
}

#endif
