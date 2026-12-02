/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_BINDINGS_INPUT_H
#define MAINLINE_BINDINGS_INPUT_H

static struct mainline_output *binding_output(struct mainline_server *server, const char *target,
		struct mainline_output *current) {
	static const char *const names[] = {"left", "right", "up", "down"};
	static const enum wlr_direction directions[] = {WLR_DIRECTION_LEFT, WLR_DIRECTION_RIGHT,
		WLR_DIRECTION_UP, WLR_DIRECTION_DOWN};
	int direction = binding_option(target, names, 4);
	if (direction < 0) {
		return named_output(server, target);
	}
	if (!current) {
		return NULL;
	}
	struct wlr_box area;
	wlr_output_layout_get_box(server->output_layout, current->wlr_output, &area);
	struct wlr_output *next = wlr_output_layout_adjacent_output(server->output_layout,
		directions[direction], current->wlr_output, area.x + area.width / 2., area.y + area.height / 2.);
	return find_output(server, next);
}

static void binding_focus_adjacent(struct mainline_server *server, const char *direction,
		struct mainline_output *origin) {
	struct mainline_output *output = binding_output(server, direction, origin);
	if (workspace_available(output)) {
		workspace_focus_output(output);
	}
}

static void binding_focus(struct mainline_server *server, const char *target) {
	struct mainline_toplevel *current = server->focused, *candidate, *selected = NULL;
	int64_t score = INT64_MAX;
	static const char *const directions[] = {"left", "right", "up", "down", "next", "prev"};
	int direction = binding_option(target, directions, 6);
	if (!workspace_window_visible(current)) {
		struct mainline_output *origin = preferred_output(server);
		if (direction < 4 && origin && !workspace_front_window(origin)) {
			binding_focus_adjacent(server, target, origin);
		} else {
			focus_next(server);
		}
		return;
	}
	wl_list_for_each(candidate, &server->toplevels, link) {
		if (candidate == current || !workspace_window_visible(candidate) ||
				(candidate->output != current->output && direction < 4)) {
			continue;
		}
		int64_t distance;
		if (direction >= 4) {
			/* IDs supply a stable cycling order when focus changes the stacking order. */
			int64_t delta = (int64_t)candidate->id - current->id;
			if (direction == 5) {
				delta = -delta;
			}
			distance = delta > 0 ? delta : delta + ((int64_t)UINT32_MAX + 1);
		} else {
			const struct wlr_box *a = &current->xdg_toplevel->base->geometry;
			const struct wlr_box *b = &candidate->xdg_toplevel->base->geometry;
			int64_t dx = (int64_t)candidate->scene_tree->node.x - current->scene_tree->node.x +
				((int64_t)b->width - a->width) / 2;
			int64_t dy = (int64_t)candidate->scene_tree->node.y - current->scene_tree->node.y +
				((int64_t)b->height - a->height) / 2;
			int64_t forward = direction < 2 ? dx : dy;
			if (direction == 0 || direction == 2) {
				forward = -forward;
			}
			if (forward <= 0) {
				continue;
			}
			distance = forward + 2 * llabs(direction < 2 ? dy : dx);
		}
		if (distance < score || (distance == score && selected && candidate->id < selected->id)) {
			selected = candidate;
			score = distance;
		}
	}
	if (selected) {
		focus_toplevel(selected);
	} else if (direction < 4) {
		/* Keep local navigation first, then use the real layout at the output edge. */
		binding_focus_adjacent(server, target, current->output);
	}
}

static void binding_move_output(struct mainline_toplevel *window, struct mainline_output *output) {
	if (!workspace_window_visible(window) || !output || output == window->output) {
		return;
	}
	struct mainline_server *server = window->server;
	assign_output(window, output);
	if (!window->snap) {
		center_window(window);
		if (window->maximized || window->fullscreen) {
			window->restored.x = window->scene_tree->node.x;
			window->restored.y = window->scene_tree->node.y;
		}
	}
	server->active_output = output;
	arrange_all(server);
	desktop_changed(server);
}

static int binding_clamp(int64_t value, int lower, int upper) {
	return value < lower || upper < lower ? lower : value > upper ? upper : (int)value;
}

static void binding_move(struct mainline_toplevel *window, const struct binding_action *action) {
	if (!workspace_window_visible(window) || window_is_placed(window)) {
		return;
	}
	clear_parked_window(window);
	window->restore_pending = false;
	if (action->op == BIND_CENTER) {
		center_window(window);
	} else {
		const struct wlr_box *area = &window->output->usable;
		const struct wlr_box *geometry = &window->xdg_toplevel->base->geometry;
		struct wlr_scene_node *node = &window->scene_tree->node;
		int dx = 0, dy = 0;
		switch (action->target[0]) {
		case 'l': dx = -action->amount; break;
		case 'r': dx = action->amount; break;
		case 'u': dy = -action->amount; break;
		case 'd': dy = action->amount; break;
		}
		/* Keep a window reachable even when its own size exceeds usable space. */
		wlr_scene_node_set_position(node,
			binding_clamp((int64_t)node->x + dx, area->x,
				area->x + area->width - (geometry->width < 32 ? geometry->width : 32)),
			binding_clamp((int64_t)node->y + dy, area->y,
				area->y + area->height - (geometry->height < 32 ? geometry->height : 32)));
		window_decoration_keep_visible(window);
	}
	desktop_changed(window->server);
}

static void binding_resize(struct mainline_toplevel *window, const struct binding_action *action) {
	if (!workspace_window_visible(window) || window_is_placed(window)) {
		return;
	}
	clear_parked_window(window);
	struct wlr_xdg_toplevel *toplevel = window->xdg_toplevel;
	const struct wlr_box *geometry = &toplevel->base->geometry;
	int width = toplevel->scheduled.width > 0 ? toplevel->scheduled.width : geometry->width;
	int height = toplevel->scheduled.height > 0 ? toplevel->scheduled.height : geometry->height;
	bool horizontal = action->target[0] == 'w';
	int minimum = horizontal ? toplevel->current.min_width : toplevel->current.min_height;
	int maximum = horizontal ? toplevel->current.max_width : toplevel->current.max_height;
	int *dimension = horizontal ? &width : &height;
	*dimension = binding_clamp((int64_t)*dimension + action->amount, minimum > 0 ? minimum : 1,
		maximum > 0 ? maximum : 32768);
	wlr_xdg_toplevel_set_size(toplevel, width, height);
}

static void binding_run(struct mainline_server *server, const struct native_binding *binding) {
	for (size_t n = 0; n < binding->count; n++) {
		const struct binding_action *action = &binding->actions[n];
		struct mainline_toplevel *window = server->focused;
		struct mainline_output *output;
		switch (action->op) {
		case BIND_FOCUS:
			binding_focus(server, action->target);
			break;
		case BIND_FOCUS_OUTPUT:
			output = binding_output(server, action->target, preferred_output(server));
			if (!output) {
				break;
			}
			server->active_output = output;
			struct mainline_toplevel *other;
			wl_list_for_each(other, &server->toplevels, link) {
				if (other->output == output && workspace_window_visible(other)) {
					focus_toplevel(other);
					break;
				}
			}
			desktop_changed(server);
			break;
		case BIND_MOVE_OUTPUT:
			if (window) {
				binding_move_output(window, binding_output(server, action->target, window->output));
			}
			break;
		case BIND_WORKSPACE:
			workspace_select(preferred_output(server), (uint32_t)action->amount);
			break;
		case BIND_MOVE_WORKSPACE:
			workspace_move_window(window, (uint32_t)action->amount);
			break;
		case BIND_CENTER:
		case BIND_MOVE:
			binding_move(window, action);
			break;
		case BIND_RESIZE:
			binding_resize(window, action);
			break;
		case BIND_FULLSCREEN:
			if (workspace_window_visible(window)) {
				bool enable = action->target[0] == 't' ? !window->fullscreen : action->target[0] == 'e';
				window_state(window, window->maximized, enable, NULL);
			}
			break;
		case BIND_SNAP:
			snap_window(window, !strcmp(action->target, "left") ? WINDOW_SNAP_LEFT :
				!strcmp(action->target, "right") ? WINDOW_SNAP_RIGHT : WINDOW_FLOATING);
			break;
		case BIND_KILL:
			if (workspace_window_visible(window)) {
				request_window_close(window);
			}
			break;
		case BIND_MODE:
			snprintf(server->binding_mode, sizeof(server->binding_mode), "%s", action->target);
			break;
		case BIND_SHELL:
			if (strcmp(action->target, "window-menu") == 0) {
				shortcut_window_menu(window);
			} else {
				send_shortcut(server, action->target);
			}
			break;
		case BIND_EXEC: {
			pid_t child = fork();
			if (child == 0) {
				reset_child_signals();
				execvp(action->argv[0], action->argv);
				_exit(127);
			}
			if (child < 0) {
				wlr_log(WLR_ERROR, "Could not start Mainline keyboard shortcut");
			}
			break;
		}
		case BIND_NOP:
			break;
		}
	}
}

static void update_inhibitors(struct mainline_server *server) {
	struct wlr_keyboard_shortcuts_inhibitor_v1 *inhibitor;
	wl_list_for_each(inhibitor, &server->inhibitors->inhibitors, link) {
		bool active = !server->locked && inhibitor->seat == server->seat &&
			inhibitor->surface == server->seat->keyboard_state.focused_surface;
		if (active && !inhibitor->active) {
			wlr_keyboard_shortcuts_inhibitor_v1_activate(inhibitor);
		} else if (!active && inhibitor->active) {
			wlr_keyboard_shortcuts_inhibitor_v1_deactivate(inhibitor);
		}
	}
}

static void keyboard_inhibitor_added(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, new_inhibitor);
	update_inhibitors(server);
}

static void keyboard_focus_changed(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, keyboard_focus_change);
	update_inhibitors(server);
	struct wlr_seat_keyboard_focus_change_event *event = data;
	window_decoration_focus(event->old_surface);
	window_decoration_focus(event->new_surface);
}

static bool keyboard_inhibited(const struct mainline_server *server) {
	struct wlr_keyboard_shortcuts_inhibitor_v1 *inhibitor;
	wl_list_for_each(inhibitor, &server->inhibitors->inhibitors, link) {
		if (inhibitor->active && inhibitor->seat == server->seat) {
			return true;
		}
	}
	return false;
}

static bool binding_symbol_in(uint32_t key, const xkb_keysym_t *symbols, int count) {
	for (int n = 0; n < count; n++) {
		if (key == xkb_keysym_to_lower(symbols[n])) {
			return true;
		}
	}
	return false;
}

static uint16_t binding_select(const struct mainline_keyboard *keyboard, uint32_t key,
		bool release, bool inhibited) {
	struct mainline_server *server = keyboard->server;
	struct binding_profile *profile = server->bindings;
	if (!profile || !profile->count) {
		return 0;
	}
	struct wlr_keyboard *wlr = keyboard->wlr_keyboard;
	struct xkb_state *state = wlr->xkb_state;
	uint32_t modifiers = wlr_keyboard_get_modifiers(wlr);
	uint32_t group = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);
	const xkb_keysym_t *base, *shifted, *raw, *translated;
	int nbase = xkb_keymap_key_get_syms_by_level(wlr->keymap, key, 0, 0, &base);
	int nshifted = xkb_keymap_key_get_syms_by_level(wlr->keymap, key, 0, 1, &shifted);
	int nraw = xkb_keymap_key_get_syms_by_level(wlr->keymap, key, group, 0, &raw);
	int ntranslated = xkb_state_key_get_syms(state, key, &translated);
	xkb_mod_index_t shift = xkb_keymap_mod_get_index(wlr->keymap, XKB_MOD_NAME_SHIFT);
	bool shift_consumed = shift != XKB_MOD_INVALID &&
		xkb_state_mod_index_is_consumed2(state, key, shift, XKB_CONSUMED_MODE_XKB) > 0;
	if ((modifiers & ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2)) == WLR_MODIFIER_CTRL &&
			strcmp(server->binding_mode, "default") == 0 &&
			(binding_symbol_in(XKB_KEY_c, base, nbase) || binding_symbol_in(XKB_KEY_v, base, nbase) ||
			binding_symbol_in(XKB_KEY_w, base, nbase))) {
		return 0;
	}
	uint16_t selected = 0;
	int priority = -1;
	for (size_t n = 0; n < profile->count; n++) {
		const struct native_binding *binding = &profile->entries[n];
		if (strcmp(binding->mode, server->binding_mode) || (binding->group && binding->group != group + 1) ||
				(inhibited && !binding->inhibited) || binding->release != release ||
				(*binding->device && (!keyboard->identifier || strcmp(binding->device, keyboard->identifier)))) {
			continue;
		}
		uint32_t keep = binding->modifiers | ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2);
		uint32_t wanted = modifiers & keep;
		bool match = false;
		bool exact = binding->modifiers == wanted;
		if (binding->kind == BIND_KEYCODE) {
			match = exact && key == binding->key;
		} else if (binding->kind == BIND_PHYSICAL_SYMBOL) {
			match = exact && (binding_symbol_in(binding->key, base, nbase) ||
				((modifiers & WLR_MODIFIER_SHIFT) && binding_symbol_in(binding->key, shifted, nshifted)));
		} else {
			match = exact && (binding_symbol_in(binding->key, raw, nraw) ||
				binding_symbol_in(binding->key, translated, ntranslated));
			if (!match && shift_consumed) {
				match = binding->modifiers == (wanted & ~WLR_MODIFIER_SHIFT) &&
					binding_symbol_in(binding->key, translated, ntranslated);
			}
		}
		int rank = (*binding->device ? 8 : 0) + (binding->group ? 4 : 0) +
			(binding->inhibited == inhibited ? 2 : 0) + (exact ? 1 : 0);
		if (match && rank >= priority) {
			priority = rank;
			selected = (uint16_t)(n + 1);
		}
	}
	return selected;
}

static void binding_stop_repeat(struct mainline_keyboard *keyboard) {
	if (keyboard->repeat) {
		wl_event_source_remove(keyboard->repeat);
		keyboard->repeat = NULL;
	}
}

static int binding_repeat(void *data) {
	struct mainline_keyboard *keyboard = data;
	struct mainline_server *server = keyboard->server;
	if (server->locked || !keyboard->wlr_keyboard->xkb_state ||
			binding_select(keyboard, keyboard->repeat_code + 8, false, keyboard_inhibited(server)) != keyboard->repeat_entry ||
			keyboard->wlr_keyboard->repeat_info.rate <= 0) {
		binding_stop_repeat(keyboard);
		return 0;
	}
	binding_run(server, &server->bindings->entries[keyboard->repeat_entry - 1]);
	int interval = 1000 / keyboard->wlr_keyboard->repeat_info.rate;
	wl_event_source_timer_update(keyboard->repeat, interval > 0 ? interval : 1);
	return 0;
}

static bool binding_key(struct mainline_keyboard *keyboard, const struct wlr_keyboard_key_event *event) {
	struct mainline_server *server = keyboard->server;
	uint32_t code = event->keycode;
	if (code >= KEY_CNT || !keyboard->wlr_keyboard->xkb_state) {
		return false;
	}
	if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED) {
		if (keyboard->repeat && keyboard->repeat_code == code) {
			binding_stop_repeat(keyboard);
		}
		uint16_t index = keyboard->release_binding[code];
		keyboard->release_binding[code] = 0;
		if (index && !server->locked) {
			const struct native_binding *binding = &server->bindings->entries[index - 1];
			if (strcmp(server->binding_mode, binding->mode) == 0 &&
					(binding->inhibited || !keyboard_inhibited(server))) {
				binding_run(server, binding);
			}
		}
		return false;
	}
	if (server->locked) {
		return false;
	}
	if (keyboard->reserved[code]) {
		return true;
	}
	bool inhibited = keyboard_inhibited(server);
	uint16_t index = binding_select(keyboard, code + 8, false, inhibited);
	keyboard->release_binding[code] = binding_select(keyboard, code + 8, true, inhibited);
	if (index || keyboard->release_binding[code]) {
		keyboard->reserved[code] = true;
		binding_stop_repeat(keyboard);
		if (index) {
			const struct native_binding *binding = &server->bindings->entries[index - 1];
			binding_run(server, binding);
			if (binding->repeat && keyboard->wlr_keyboard->repeat_info.rate > 0) {
				keyboard->repeat_code = code;
				keyboard->repeat_entry = index;
				keyboard->repeat = wl_event_loop_add_timer(wl_display_get_event_loop(server->wl_display),
					binding_repeat, keyboard);
				if (keyboard->repeat) {
					int delay = keyboard->wlr_keyboard->repeat_info.delay;
					wl_event_source_timer_update(keyboard->repeat, delay > 0 ? delay : 1);
				}
			}
		}
		return true;
	}
	if (!inhibited && code == KEY_ESC && strcmp(server->binding_mode, "default")) {
		strcpy(server->binding_mode, "default");
		keyboard->reserved[code] = true;
		return true;
	}
	return false;
}

static void binding_cancel(struct mainline_server *server) {
	strcpy(server->binding_mode, "default");
	struct mainline_keyboard *keyboard;
	wl_list_for_each(keyboard, &server->keyboards, link) {
		binding_stop_repeat(keyboard);
		memset(keyboard->release_binding, 0, sizeof(keyboard->release_binding));
	}
}

static void binding_configure(struct mainline_server *server, int fd, bool apply,
		char *error, size_t error_size) {
	if (server->locked || server->mobile) {
		snprintf(error, error_size, "Unlock the Mainline desktop session before managing bindings");
		return;
	}
	size_t size;
	char *bytes = binding_profile_read(fd, &size);
	if (!bytes) {
		snprintf(error, error_size, "Expected a regular key profile of at most 1 MiB");
		return;
	}
	struct binding_profile *profile = binding_profile_parse(bytes, size, error, error_size);
	if (!profile && !*error) {
		snprintf(error, error_size, "Could not validate the key profile");
	}
	if (profile && apply) {
		char *path = binding_profile_path();
		if (path && binding_profile_write(path, bytes, size)) {
			binding_cancel(server);
			binding_profile_free(server->bindings);
			server->bindings = profile;
			profile = NULL;
			desktop_changed(server);
		} else {
			snprintf(error, error_size, "Could not save the key profile");
		}
		free(path);
	}
	binding_profile_free(profile);
	free(bytes);
}

static void binding_load(struct mainline_server *server) {
	strcpy(server->binding_mode, "default");
	if (server->mobile) {
		return;
	}
	char *path = binding_profile_path();
	int fd = path ? open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK) : -1;
	free(path);
	if (fd < 0) {
		return;
	}
	struct stat info;
	size_t size;
	char *data = fstat(fd, &info) == 0 && info.st_uid == geteuid() && !(info.st_mode & 0022) ?
		binding_profile_read(fd, &size) : NULL;
	close(fd);
	char error[160] = "Invalid saved profile";
	if (data) {
		server->bindings = binding_profile_parse(data, size, error, sizeof(error));
		free(data);
	}
	if (!server->bindings) {
		wlr_log(WLR_ERROR, "Mainline keyboard profile: %s", error);
	}
}

#endif
