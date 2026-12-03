/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_CAPTION_ACCESSIBILITY_H
#define MAINLINE_CAPTION_ACCESSIBILITY_H

#ifdef MAINLINE_HAS_CAPTION_ACCESSIBILITY
#include <atk/atk.h>
#include <atk-bridge.h>
#include <glib-unix.h>

typedef struct {
	AtkObject object;
	struct mainline_server *server;
	uint32_t window;
	enum caption_target target;
	enum caption_target keyboard_focus;
	AtkObject *children[3];
	int child_count;
	bool maximized;
} CaptionAccessible;

typedef struct {
	AtkObjectClass parent;
} CaptionAccessibleClass;

static void caption_accessible_actions(AtkActionIface *iface);
static void caption_accessible_component(AtkComponentIface *iface);
G_DEFINE_TYPE_WITH_CODE(CaptionAccessible, caption_accessible, ATK_TYPE_OBJECT,
	G_IMPLEMENT_INTERFACE(ATK_TYPE_ACTION, caption_accessible_actions)
	G_IMPLEMENT_INTERFACE(ATK_TYPE_COMPONENT, caption_accessible_component))

static CaptionAccessible *caption_a11y_root;

static struct mainline_toplevel *caption_a11y_window(struct mainline_server *server) {
	struct mainline_toplevel *window = server->focused;
	if (server->locked || !workspace_window_visible(window) || !window->caption ||
			!window->caption->node.enabled || !window_decoration_height(window) ||
			caption_button_width(window_geometry_shown(window).width) <= 4) {
		return NULL;
	}
	return window;
}

static struct mainline_toplevel *caption_a11y_target(CaptionAccessible *node) {
	struct mainline_toplevel *window = node->server ? caption_a11y_window(node->server) : NULL;
	return window && window->id == node->window ? window : NULL;
}

static CaptionAccessible *caption_a11y_frame(void) {
	return caption_a11y_root ? (CaptionAccessible *)caption_a11y_root->children[0] : NULL;
}

static void caption_a11y_set_focus(CaptionAccessible *frame, enum caption_target target) {
	enum caption_target previous = frame->keyboard_focus;
	if (previous == target) {
		return;
	}
	frame->keyboard_focus = target;
	if (previous >= CAPTION_TARGET_MINIMIZE) {
		atk_object_notify_state_change(frame->children[previous - CAPTION_TARGET_MINIMIZE], ATK_STATE_FOCUSED, FALSE);
	}
	if (target >= CAPTION_TARGET_MINIMIZE) {
		atk_object_notify_state_change(frame->children[target - CAPTION_TARGET_MINIMIZE], ATK_STATE_FOCUSED, TRUE);
	}
	struct mainline_toplevel *window = caption_a11y_target(frame);
	if (window) {
		window_decoration_draw(window, false);
	}
}

static int caption_a11y_count(AtkObject *object) {
	return ((CaptionAccessible *)object)->child_count;
}

static AtkObject *caption_a11y_ref_child(AtkObject *object, int index) {
	CaptionAccessible *node = (CaptionAccessible *)object;
	return index >= 0 && index < node->child_count ? g_object_ref(node->children[index]) : NULL;
}

static int caption_a11y_index(AtkObject *object) {
	CaptionAccessible *parent = (CaptionAccessible *)atk_object_get_parent(object);
	if (parent) {
		for (int i = 0; i < parent->child_count; i++) {
			if (parent->children[i] == object) {
				return i;
			}
		}
	}
	return -1;
}

static AtkStateSet *caption_a11y_states(AtkObject *object) {
	CaptionAccessible *node = (CaptionAccessible *)object;
	AtkStateSet *states = atk_state_set_new();
	if (!node->server || (node->window && !caption_a11y_target(node))) {
		atk_state_set_add_state(states, ATK_STATE_DEFUNCT);
		return states;
	}
	if (node->window) {
		atk_state_set_add_state(states, ATK_STATE_VISIBLE);
		atk_state_set_add_state(states, ATK_STATE_SHOWING);
		atk_state_set_add_state(states, ATK_STATE_ENABLED);
		atk_state_set_add_state(states, ATK_STATE_SENSITIVE);
		if (node->target >= CAPTION_TARGET_MINIMIZE) {
			CaptionAccessible *frame = caption_a11y_frame();
			atk_state_set_add_state(states, ATK_STATE_FOCUSABLE);
			if (frame && node->target == frame->keyboard_focus) {
				atk_state_set_add_state(states, ATK_STATE_FOCUSED);
			}
		}
	}
	return states;
}

static void caption_accessible_class_init(CaptionAccessibleClass *klass) {
	AtkObjectClass *object = ATK_OBJECT_CLASS(klass);
	object->get_n_children = caption_a11y_count;
	object->ref_child = caption_a11y_ref_child;
	object->get_index_in_parent = caption_a11y_index;
	object->ref_state_set = caption_a11y_states;
}

static void caption_accessible_init(CaptionAccessible *node) {
	(void)node;
}

static int caption_a11y_action_count(AtkAction *action) {
	return ((CaptionAccessible *)action)->target >= CAPTION_TARGET_MINIMIZE ? 1 : 0;
}

static const char *caption_a11y_action_name(AtkAction *action, int index) {
	return index == 0 && caption_a11y_action_count(action) ? "click" : NULL;
}

static gboolean caption_a11y_action(AtkAction *action, int index) {
	CaptionAccessible *node = (CaptionAccessible *)action;
	struct mainline_toplevel *window = caption_a11y_target(node);
	return index == 0 && window && caption_activate(window, node->target);
}

static void caption_accessible_actions(AtkActionIface *iface) {
	iface->get_n_actions = caption_a11y_action_count;
	iface->get_name = caption_a11y_action_name;
	iface->do_action = caption_a11y_action;
}

static void caption_a11y_extents(AtkComponent *component, int *x, int *y, int *width, int *height, AtkCoordType coord) {
	CaptionAccessible *node = (CaptionAccessible *)component;
	struct mainline_toplevel *window = caption_a11y_target(node);
	*x = *y = *width = *height = 0;
	if (!window) {
		return;
	}
	struct wlr_box shown = window_geometry_shown(window);
	*x = coord == ATK_XY_SCREEN ? shown.x : 0;
	*y = coord == ATK_XY_SCREEN ? shown.y - CAPTION_HEIGHT : 0;
	*width = shown.width;
	*height = CAPTION_HEIGHT;
	if (node->target >= CAPTION_TARGET_MINIMIZE) {
		*x += (int)floor(caption_button_x(shown.width, node->target));
		*y += (CAPTION_HEIGHT - CAPTION_BUTTON_HEIGHT) / 2;
		*width = (int)ceil(caption_button_width(shown.width));
		*height = CAPTION_BUTTON_HEIGHT;
	}
}

static AtkLayer caption_a11y_layer(AtkComponent *component) {
	return ATK_LAYER_WINDOW;
}

static gboolean caption_a11y_grab_focus(AtkComponent *component) {
	CaptionAccessible *node = (CaptionAccessible *)component;
	struct mainline_toplevel *window = caption_a11y_target(node);
	if (!window || node->target < CAPTION_TARGET_MINIMIZE || keyboard_inhibited(window->server)) {
		return FALSE;
	}
	focus_toplevel(window);
	caption_a11y_set_focus(caption_a11y_frame(), node->target);
	return TRUE;
}

static void caption_accessible_component(AtkComponentIface *iface) {
	iface->get_extents = caption_a11y_extents;
	iface->get_layer = caption_a11y_layer;
	iface->grab_focus = caption_a11y_grab_focus;
}

static CaptionAccessible *caption_a11y_node(struct mainline_server *server, uint32_t window,
		AtkRole role, enum caption_target target, const char *name) {
	CaptionAccessible *node = g_object_new(caption_accessible_get_type(), NULL);
	node->server = server;
	node->window = window;
	node->target = target;
	atk_object_set_role(ATK_OBJECT(node), role);
	atk_object_set_name(ATK_OBJECT(node), name);
	return node;
}

static void caption_a11y_add(CaptionAccessible *parent, CaptionAccessible *child) {
	int index = parent->child_count++;
	parent->children[index] = ATK_OBJECT(child);
	atk_object_set_parent(ATK_OBJECT(child), ATK_OBJECT(parent));
	g_signal_emit_by_name(parent, "children-changed::add", index, child, NULL);
}

static void caption_a11y_remove_children(CaptionAccessible *node) {
	while (node->child_count > 0) {
		int index = --node->child_count;
		CaptionAccessible *child = (CaptionAccessible *)node->children[index];
		caption_a11y_remove_children(child);
		child->server = NULL;
		atk_object_notify_state_change(ATK_OBJECT(child), ATK_STATE_DEFUNCT, TRUE);
		atk_object_set_parent(ATK_OBJECT(child), NULL);
		g_signal_emit_by_name(node, "children-changed::remove", index, child, NULL);
		g_clear_object(&node->children[index]);
	}
}

static void caption_a11y_refresh(struct mainline_server *server) {
	struct mainline_toplevel *window = caption_a11y_window(server);
	CaptionAccessible *frame = caption_a11y_frame();
	if (frame && (!window || window->id != frame->window)) {
		caption_a11y_set_focus(frame, CAPTION_TARGET_NONE);
		caption_a11y_remove_children(caption_a11y_root);
		frame = NULL;
	}
	if (!window) {
		return;
	}
	if (!frame) {
		frame = caption_a11y_node(server, window->id, ATK_ROLE_TITLE_BAR, CAPTION_TARGET_NONE, window_title(window));
		frame->maximized = window->maximized;
		for (enum caption_target target = CAPTION_TARGET_MINIMIZE; target <= CAPTION_TARGET_CLOSE; target++) {
			caption_a11y_add(frame, caption_a11y_node(server, window->id, ATK_ROLE_PUSH_BUTTON,
				target, caption_tooltip_label(window, target)));
		}
		caption_a11y_add(caption_a11y_root, frame);
	} else if (g_strcmp0(atk_object_get_name(ATK_OBJECT(frame)), window_title(window))) {
		atk_object_set_name(ATK_OBJECT(frame), window_title(window));
	}
	if (server->seat->keyboard_state.focused_surface != window->surface) {
		caption_a11y_set_focus(frame, CAPTION_TARGET_NONE);
	}
	AtkObject *maximize = frame->children[CAPTION_TARGET_MAXIMIZE - CAPTION_TARGET_MINIMIZE];
	if (frame->maximized != window->maximized) {
		frame->maximized = window->maximized;
		atk_object_set_name(maximize, caption_tooltip_label(window, CAPTION_TARGET_MAXIMIZE));
	}
}

static AtkObject *caption_a11y_application(void) {
	return ATK_OBJECT(caption_a11y_root);
}

static const char *caption_a11y_toolkit(void) {
	return "Mainline Shell";
}

static gboolean caption_a11y_wake_wayland(gint fd, GIOCondition condition, gpointer data) {
	if (condition & (G_IO_ERR | G_IO_HUP | G_IO_NVAL)) {
		stop_compositor(data);
	}
	return G_SOURCE_CONTINUE;
}
#endif

static enum caption_target caption_accessibility_focused(const struct mainline_toplevel *window) {
#ifdef MAINLINE_HAS_CAPTION_ACCESSIBILITY
	CaptionAccessible *frame = caption_a11y_frame();
	if (frame && frame->window == window->id && window->server->focused == window &&
			window->server->seat->keyboard_state.focused_surface == window->surface) {
		return frame->keyboard_focus;
	}
#endif
	return CAPTION_TARGET_NONE;
}

static void caption_accessibility_clear_focus(struct mainline_server *server) {
#ifdef MAINLINE_HAS_CAPTION_ACCESSIBILITY
	CaptionAccessible *frame = caption_a11y_frame();
	if (frame && frame->server == server) {
		caption_a11y_set_focus(frame, CAPTION_TARGET_NONE);
	}
#endif
}

static bool caption_accessibility_key(struct mainline_keyboard *keyboard, uint32_t code, uint32_t modifiers) {
#ifdef MAINLINE_HAS_CAPTION_ACCESSIBILITY
	CaptionAccessible *frame = caption_a11y_frame();
	if (!frame || frame->keyboard_focus < CAPTION_TARGET_MINIMIZE) {
		return false;
	}
	if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) {
		return false;
	}
	struct mainline_toplevel *window = caption_a11y_target(frame);
	struct mainline_server *server = keyboard->server;
	if (!window || server->seat->keyboard_state.focused_surface != window->surface || keyboard_inhibited(server)) {
		caption_accessibility_clear_focus(server);
		return false;
	}
	modifiers &= ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2);
	enum caption_target next = frame->keyboard_focus;
	if (code == KEY_TAB && modifiers == WLR_MODIFIER_SHIFT) {
		next--;
	} else if (modifiers) {
		caption_accessibility_clear_focus(server);
		return false;
	} else if (code == KEY_TAB || code == KEY_RIGHT) {
		next++;
	} else if (code == KEY_LEFT) {
		next--;
	} else if (code == KEY_ESC) {
		next = CAPTION_TARGET_NONE;
	} else if (code == KEY_ENTER || code == KEY_KPENTER || code == KEY_SPACE) {
		keyboard->reserved[code] = true;
		return caption_activate(window, next);
	} else {
		caption_accessibility_clear_focus(server);
		return false;
	}
	if (next == CAPTION_TARGET_CLOSE + 1) {
		next = CAPTION_TARGET_MINIMIZE;
	} else if (next == CAPTION_TARGET_MINIMIZE - 1) {
		next = CAPTION_TARGET_CLOSE;
	}
	keyboard->reserved[code] = true;
	caption_a11y_set_focus(frame, next);
	return true;
#else
	return false;
#endif
}

static bool caption_accessibility_run(struct mainline_server *server) {
#ifdef MAINLINE_HAS_CAPTION_ACCESSIBILITY
	if (server->mobile || !getenv("DBUS_SESSION_BUS_ADDRESS") ||
			g_strcmp0(getenv("NO_AT_BRIDGE"), "1") == 0) {
		return false;
	}
	caption_a11y_root = caption_a11y_node(server, 0, ATK_ROLE_APPLICATION, CAPTION_TARGET_NONE, "Mainline Window Manager");
	AtkUtilClass *util = g_type_class_ref(ATK_TYPE_UTIL);
	util->get_root = caption_a11y_application;
	util->get_toolkit_name = caption_a11y_toolkit;
	g_type_class_unref(util);
	if (atk_bridge_adaptor_init(NULL, NULL) != 0) {
		g_clear_object(&caption_a11y_root);
		return false;
	}
	/* Wake on either Wayland or the accessibility bus. Keep access to the
	 * scene and all window actions on the compositor's event-loop thread. */
	struct wl_event_loop *loop = wl_display_get_event_loop(server->wl_display);
	guint source = g_unix_fd_add(wl_event_loop_get_fd(loop), G_IO_IN, caption_a11y_wake_wayland, server);
	while (!server->terminate_requested) {
		if (wl_event_loop_dispatch(loop, 0) < 0 && errno != EINTR) {
			break;
		}
		wl_display_flush_clients(server->wl_display);
		caption_a11y_refresh(server);
		if (!server->terminate_requested) {
			g_main_context_iteration(NULL, TRUE);
		}
	}
	g_source_remove(source);
	caption_a11y_remove_children(caption_a11y_root);
	atk_bridge_adaptor_cleanup();
	g_clear_object(&caption_a11y_root);
	return true;
#else
	return false;
#endif
}

#endif
