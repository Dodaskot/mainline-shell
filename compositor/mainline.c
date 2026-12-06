/* SPDX-License-Identifier: CC0-1.0 */
/* Based on the wlroots 0.20.2 TinyWL example. See LICENSE.tinywl. */
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <json-c/json.h>
#include <libinput.h>
#include <drm_fourcc.h>
#include <png.h>
#include <limits.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <sys/wait.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/drm.h>
#include <wlr/backend/libinput.h>
#include <wlr/backend/session.h>
#include <wlr/backend/wayland.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/render/wlr_texture.h>
#include <wlr/types/wlr_buffer.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_keyboard_shortcuts_inhibit_v1.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_output_management_v1.h>
#include <wlr/types/wlr_output_swapchain_manager.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_touch.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/util/box.h>
#include <wlr/util/log.h>
#include <wlr/util/transform.h>
#include <xf86drmMode.h>
#include <xkbcommon/xkbcommon.h>
#ifdef MAINLINE_HAS_GLASS_BACKDROP
#include "caption-glass.h"
#include "scene-glass-gles.h"
#endif
#include "../ui/icon_optical_motion.h"
#ifdef MAINLINE_HAS_XWAYLAND
#include <X11/Xauth.h>
#include <glib.h>
#include <sys/random.h>
#include <wlr/xwayland/shell.h>
#include <wlr/xwayland.h>
#endif
#include "mainline-desktop-v1.server.h"
#include "mobile-panel-scale.h"

enum { MAINLINE_WORKSPACE_COUNT = 10 };

#include "bindings-config.h"

enum mainline_cursor_mode {
	MAINLINE_CURSOR_PASSTHROUGH,
	MAINLINE_CURSOR_MOVE,
	MAINLINE_CURSOR_RESIZE,
};

enum window_snap { WINDOW_FLOATING, WINDOW_SNAP_LEFT, WINDOW_SNAP_RIGHT };

enum caption_target {
	CAPTION_TARGET_NONE,
	CAPTION_TARGET_MOVE,
	CAPTION_TARGET_RESIZE_NW,
	CAPTION_TARGET_RESIZE_N,
	CAPTION_TARGET_RESIZE_NE,
	CAPTION_TARGET_MINIMIZE,
	CAPTION_TARGET_MAXIMIZE,
	CAPTION_TARGET_CLOSE,
};

struct caption_visual {
	int width, scale;
	bool focused, maximized, optics;
	enum caption_target hovered, pressed, keyboard_focus;
};

struct caption_palette {
	uint32_t text, accent, glass, shade, rim, translucent;
};

struct mainline_contact {
	struct wlr_touch *device;
	int32_t device_id;
	double x, y;
	double scale_x, scale_y;
	double layout_x, layout_y;
};

struct scene_glass_view {
	struct wlr_scene_buffer *marker;
#ifdef MAINLINE_HAS_GLASS_BACKDROP
	struct mainline_server *server;
	struct mainline_toplevel *window;
	struct wl_listener sample, destroy;
	struct wl_list link;
	float radius;
	bool dock;
#endif
};

struct mainline_server {
	struct wl_display *wl_display;
	struct wlr_backend *backend;
	struct wlr_session *session;
	struct wlr_renderer *renderer;
	struct wlr_allocator *allocator;
	struct wlr_scene *scene;
#ifdef MAINLINE_HAS_GLASS_BACKDROP
	struct glass_gles glass;
	struct wlr_buffer *glass_marker_buffer;
	struct wlr_scene_output *glass_output;
	struct wl_list glass_views;
	struct stat glass_settings;
	uint64_t glass_check_after;
	bool glass_have_settings, glass_active, dock_glass_active;
	bool caption_gpu, caption_gpu_attempted, caption_gpu_reported;
	struct caption_glass_light caption_light;
	struct wl_event_source *caption_retry;
#endif
	struct wlr_scene_output_layout *scene_layout;
	struct wlr_scene_tree *app_tree;
	struct wlr_scene_tree *fullscreen_tree;
	struct wlr_scene_tree *desktop_dock_tree;
	struct wlr_scene_tree *drag_icons, *drag_icon;
	struct wlr_scene_tree *lock_backgrounds, *lock_surfaces;
	struct mainline_lock *lock;
	struct wl_listener new_lock;
	bool locked;
	struct wlr_scene_tree *layer_tree[4];
	struct wl_listener new_layer_surface;
	struct wl_list layers;

	struct wlr_xdg_shell *xdg_shell;
#ifdef MAINLINE_HAS_XWAYLAND
	struct wlr_xwayland *xwayland;
	struct wlr_scene_tree *xwayland_popups;
	struct wl_listener new_xwayland_surface;
	char *xauthority;
#endif
	struct wl_listener new_xdg_toplevel;
	struct wl_listener new_xdg_popup;
	struct wl_listener new_decoration;
	struct mainline_toplevel *caption_hover, *caption_press;
	enum caption_target caption_hover_target, caption_press_target;
	struct wlr_input_device *caption_input;
	uint32_t caption_button;
	struct wl_listener caption_input_destroy;
	struct wl_event_source *caption_tooltip_timer;
	struct wlr_scene_buffer *caption_tooltip;
	struct wl_list toplevels;
	struct wl_list transitions;
	struct wl_list geometry_motions;
	struct wl_event_source *transition_timer;
	struct wl_list window_light_feedbacks;
	struct wl_global *window_light_global;
	struct wlr_foreign_toplevel_manager_v1 *foreign;
	struct mainline_toplevel *focused;

	struct wlr_cursor *cursor;
	struct wlr_xcursor_manager *cursor_mgr;
	struct wl_listener cursor_motion;
	struct wl_listener cursor_motion_absolute;
	struct wl_listener cursor_button;
	struct wl_listener cursor_axis;
	struct wl_listener cursor_frame;
	bool pointer_rebase;
	struct wl_listener touch_down, touch_up, touch_motion, touch_cancel, touch_frame;
	struct mainline_contact contacts[32];
	unsigned int touch_devices;
	struct wl_listener virtual_pointer, virtual_keyboard;
	struct wlr_virtual_keyboard_manager_v1 *virtual_keyboard_manager;
	bool testing;

	struct wlr_seat *seat;
	struct wlr_idle_notifier_v1 *idle_notifier;
	struct wlr_idle_inhibit_manager_v1 *idle_inhibit;
	struct wlr_backend *parent_idle_backend;
	struct wl_registry *parent_idle_registry;
	struct zwp_idle_inhibit_manager_v1 *parent_idle_manager;
	struct wl_listener parent_idle_destroy;
	uint32_t parent_idle_name;
	struct wl_event_source *idle_timer;
	uint64_t idle_last;
	bool idle_blanked, idle_requested, idle_inhibited;
	struct wl_listener new_input;
	struct wl_listener request_cursor;
	struct wl_listener pointer_focus_change;
	struct wl_listener request_set_selection;
	struct wl_listener request_primary_selection;
	struct wl_listener request_start_drag;
	struct wl_listener start_drag, drag_icon_destroy;
	struct wl_list keyboards;
	struct wlr_keyboard_shortcuts_inhibit_manager_v1 *inhibitors;
	struct wl_listener new_inhibitor, keyboard_focus_change;
	struct binding_profile *bindings;
	char binding_mode[BIND_MODE_LIMIT];
	enum mainline_cursor_mode cursor_mode;
	struct mainline_toplevel *grabbed_toplevel;
	double grab_x, grab_y;
	double pointer_origin_x, pointer_origin_y;
	double pointer_scale_x, pointer_scale_y;
	struct wlr_box grab_geobox;
	uint32_t resize_edges;

	struct wlr_output_layout *output_layout;
	struct wlr_output_manager_v1 *output_manager;
	struct wl_listener output_apply, output_test;
	struct wl_event_source *layout_update;
	struct wl_event_source *desktop_update;
	struct wl_list desktop_clients;
	struct wl_global *overview_global;
	struct wl_event_source *overview_timer;
	struct overview_view *overview;
	struct wl_list preview_hidden_surfaces;
	struct mainline_output *active_output;
	uint32_t next_window_id;
	struct wl_list outputs;
	struct wl_listener new_output;
	pid_t shell_pid;
	pid_t locker_pid;
	struct mainline_output *screenshot_output;
	struct wlr_screencopy_manager_v1 *screencopy;
	bool restrict_capture;
	int shell_status;
	bool mobile, power_button_lock;
	int mobile_scale;
	bool trace_input, trace_rotation;
	bool terminate_requested;
};

struct mainline_workspace {
	struct wlr_scene_tree *windows, *fullscreen;
};

struct mainline_output {
	struct wl_list link;
	struct mainline_server *server;
	struct wlr_output *wlr_output;
	struct zwp_idle_inhibitor_v1 *parent_inhibitor;
	struct wl_listener frame;
	struct wl_listener present;
	struct wl_listener screenshot_commit;
	struct wl_listener request_state;
	struct wl_listener destroy;
	struct wl_listener drm_change;
	struct wlr_box usable;
	struct mainline_workspace workspaces[MAINLINE_WORKSPACE_COUNT];
	uint32_t active_workspace;
	struct wlr_scene_rect *lock_background;
	struct wlr_scene_tree *rotation_cover;
	struct wlr_scene_buffer *rotation_snapshot;
	struct wlr_surface *rotation_source;
	struct wl_event_source *rotation_timer;
	int rotation_width, rotation_height;
	bool lock_presented;
	uint32_t lock_commit;
};

struct mainline_toplevel {
	struct wl_list link;
	struct mainline_server *server;
	struct wlr_xdg_toplevel *xdg_toplevel;
#ifdef MAINLINE_HAS_XWAYLAND
	struct wlr_xwayland_surface *x11;
#endif
	struct wlr_surface *surface;
	struct wlr_scene_tree *scene_tree;
	struct wlr_xdg_toplevel_decoration_v1 *decoration;
	struct wl_listener decoration_mode, decoration_destroy;
	struct wlr_scene_buffer *caption;
#ifdef MAINLINE_HAS_GLASS_BACKDROP
	struct wlr_scene_buffer *caption_marker;
	struct wl_listener caption_sample, caption_marker_destroy;
	IconOpticalMotion caption_motion[3];
#endif
	struct scene_glass_view glass;
	struct caption_visual caption_visual;
	struct caption_palette caption_colors;
	bool server_decoration;
	struct window_transition *transition, *closing;
	struct window_geometry_motion *geometry_motion;
	struct wlr_surface *dock_anchor_surface;
	struct wlr_box dock_anchor;
	struct wl_listener dock_anchor_destroy;
	struct mainline_output *output;
	uint32_t workspace;
	uint32_t id;
	struct wlr_box restored, pending_geometry;
	uint32_t restore_serial;
	uint32_t commit_serial; /* configure acked by the previous commit */
	int committed_width, committed_height;
	bool restore_pending;
	struct parked_window *parked;
	bool maximized, fullscreen, minimized, focused_before;
	enum window_snap snap;
	struct wlr_foreign_toplevel_handle_v1 *foreign;
	struct wl_listener foreign_activate, foreign_minimize, foreign_maximize, foreign_fullscreen, foreign_close;
	struct wl_listener set_title, set_app_id;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener commit;
	struct wl_listener destroy;
	struct wl_listener request_move;
	struct wl_listener request_menu;
	struct wl_listener request_resize;
	struct wl_listener request_maximize;
	struct wl_listener request_fullscreen;
	struct wl_listener request_minimize;
};

struct mainline_popup {
	struct mainline_server *server;
	struct wlr_xdg_popup *xdg_popup;
	struct wl_listener commit;
	struct wl_listener reposition;
	struct wl_listener destroy;
};

struct mainline_layer {
	struct wl_list link;
	struct mainline_server *server;
	struct wlr_layer_surface_v1 *surface;
	struct wlr_scene_layer_surface_v1 *scene;
	struct scene_glass_view glass;
	struct wl_listener commit;
	struct wl_listener map;
	struct wl_listener unmap;
	struct wl_listener destroy;
};

struct mainline_keyboard {
	struct wl_list link;
	struct mainline_server *server;
	struct wlr_keyboard *wlr_keyboard;
	bool reserved[KEY_CNT];
	uint16_t release_binding[KEY_CNT], repeat_entry;
	uint32_t repeat_code;
	struct wl_event_source *repeat;
	char *identifier;
	bool power_down;
	uint32_t power_down_time;

	struct wl_listener modifiers;
	struct wl_listener key;
	struct wl_listener destroy;
};

static void set_window_minimized(struct mainline_toplevel *toplevel, bool minimized);
static void focus_toplevel(struct mainline_toplevel *toplevel);
static void focus_next(struct mainline_server *server);
static struct mainline_output *preferred_output(struct mainline_server *server);
static bool workspace_available(const struct mainline_output *output);
static bool workspace_window_visible(const struct mainline_toplevel *window);
static struct mainline_toplevel *workspace_front_window(const struct mainline_output *output);
static void workspace_sync_pointer(struct mainline_output *output);
static void workspace_init_output(struct mainline_output *output);
static void workspace_finish_output(struct mainline_output *output);
static void workspace_place_window(struct mainline_toplevel *window);
static void workspace_reveal(struct mainline_toplevel *window);
static void workspace_focus_output(struct mainline_output *output);
static void workspace_set_active(struct mainline_output *output, uint32_t index);
static bool workspace_select(struct mainline_output *output, uint32_t number);
static bool workspace_move_window(struct mainline_toplevel *window, uint32_t number);
static void clear_parked_window(struct mainline_toplevel *window);
static void assign_output(struct mainline_toplevel *toplevel, struct mainline_output *output);
static bool arrange_layers(struct mainline_output *output);
static void arrange_all(struct mainline_server *server);
static void update_window_layout(struct mainline_toplevel *window);
static bool apply_window_state(struct mainline_toplevel *window, bool maximized, bool fullscreen,
		enum window_snap snap, struct mainline_output *output);
static void window_state(struct mainline_toplevel *window, bool maximized, bool fullscreen, struct mainline_output *output);
#ifdef MAINLINE_HAS_XWAYLAND
static void xwayland_reposition_popups(struct mainline_toplevel *window);
#endif
static bool snap_window(struct mainline_toplevel *window, enum window_snap snap);
static void begin_interactive(struct mainline_toplevel *window, enum mainline_cursor_mode mode, uint32_t edges);
static bool window_decoration_owns_buffer(const struct wlr_buffer *buffer);
static struct mainline_output *find_output(struct mainline_server *server, struct wlr_output *handle);
static void focus_layer(struct mainline_layer *layer);
static void desktop_changed(struct mainline_server *server);
static bool send_shortcut(struct mainline_server *server, const char *action);
static bool send_shortcut_to(struct mainline_server *server, struct mainline_output *output, const char *action);
static void dismiss_popup_on_press(struct mainline_server *server,
	struct wlr_surface *keyboard_surface, struct wlr_surface *surface);
static bool send_window_menu(struct mainline_toplevel *window, int x, int y);
static bool shortcut_window_menu(struct mainline_toplevel *window);
static void focus_lock_surface(struct mainline_server *server, struct wlr_surface *surface);
static void arrange_lock(struct mainline_output *output);
static void finish_lock_if_presented(struct mainline_server *server);
static void launch_locker(struct mainline_server *server);
static bool mainline_idle_activity(struct mainline_server *server);
static void mainline_idle_update_inhibition(struct mainline_server *server);
static int mainline_idle_tick(void *data);
static void capture_output(struct mainline_server *server);
static bool binding_key(struct mainline_keyboard *keyboard, const struct wlr_keyboard_key_event *event);
static bool keyboard_inhibited(const struct mainline_server *server);
static void binding_stop_repeat(struct mainline_keyboard *keyboard);
static void binding_cancel(struct mainline_server *server);
static void binding_configure(struct mainline_server *server, int fd, bool apply, char *error, size_t error_size);
static bool client_is_shell_program(const struct wl_client *client, const char *program);
static void window_geometry_tick(struct mainline_server *server, uint64_t now);
static void window_geometry_reset(struct mainline_server *server);
static struct wlr_box window_geometry_shown(const struct mainline_toplevel *window);
static struct wlr_scene_tree *window_visibility_snapshot(struct mainline_toplevel *window);
static void window_decoration_draw_at(struct mainline_toplevel *window, bool refresh, int width);
static struct wlr_buffer *window_caption_snapshot(struct mainline_toplevel *window);
static bool caption_motion_tick(struct mainline_server *server, uint64_t now);
#ifdef MAINLINE_HAS_GLASS_BACKDROP
static void caption_marker_update(struct mainline_toplevel *window);
static void caption_marker_remove(struct mainline_toplevel *window);
#endif
static void stop_compositor(struct mainline_server *server);
static enum caption_target caption_accessibility_focused(const struct mainline_toplevel *window);

#include "window-client.h"
#include "window-transitions.h"
#include "window-geometry-motion.h"
#include "window-dock-motion.h"
#include "window-light.h"
#include "window-decoration.h"
#include "caption-glass-scene.h"
#include "idle-parent-wayland.h"
#include "caption-accessibility.h"
#include "scene-glass.h"
#include "overview-preview.h"
#include "mobile-rotation.h"

static bool window_is_placed(const struct mainline_toplevel *window) {
	return window->maximized || window->fullscreen || window->snap != WINDOW_FLOATING;
}

static void reset_child_signals(void) {
	sigset_t signals;
	sigemptyset(&signals);
	sigprocmask(SIG_SETMASK, &signals, NULL);
}

static void set_input_capabilities(struct mainline_server *server) {
	uint32_t caps = WL_SEAT_CAPABILITY_POINTER;
	if (!wl_list_empty(&server->keyboards)) {
		caps |= WL_SEAT_CAPABILITY_KEYBOARD;
	}
	if (server->touch_devices) {
		caps |= WL_SEAT_CAPABILITY_TOUCH;
	}
	wlr_seat_set_capabilities(server->seat, caps);
}

static void focus_keyboard(struct mainline_server *server, struct wlr_surface *surface) {
	struct wlr_keyboard *wlr = wlr_seat_get_keyboard(server->seat);
	if (!wlr) {
		/* Keep the target when the OSK adds a keyboard to a touch-only seat. */
		wlr_seat_keyboard_notify_enter(server->seat, surface, NULL, 0, NULL);
		return;
	}
	uint32_t keycodes[WLR_KEYBOARD_KEYS_CAP];
	size_t count = 0;
	struct mainline_keyboard *keyboard;
	wl_list_for_each(keyboard, &server->keyboards, link) {
		if (keyboard->wlr_keyboard == wlr) {
			break;
		}
	}
	for (size_t n = 0; n < wlr->num_keycodes; n++) {
		uint32_t code = wlr->keycodes[n];
		if (&keyboard->link == &server->keyboards || code >= KEY_CNT || !keyboard->reserved[code]) {
			keycodes[count++] = code;
		}
	}
	wlr_seat_keyboard_notify_enter(server->seat, surface, keycodes, count, &wlr->modifiers);
}

static void focus_toplevel(struct mainline_toplevel *toplevel) {

	if (toplevel == NULL) {
		return;
	}
	struct mainline_server *server = toplevel->server;
	if (server->locked) {
		return;
	}
	workspace_reveal(toplevel);
	bool restoring = toplevel->minimized;
	if (restoring) {
		set_window_minimized(toplevel, false);
	}
	struct wlr_seat *seat = server->seat;
	struct wlr_surface *prev_surface = seat->keyboard_state.focused_surface;
	struct wlr_surface *surface = toplevel->surface;
	if (server->focused == toplevel && prev_surface == surface) {

		return;
	}
	struct mainline_toplevel *previous = server->focused;
	if (previous && previous != toplevel) {
		window_set_activated(previous, false);
		if (previous->foreign) {
			wlr_foreign_toplevel_handle_v1_set_activated(previous->foreign, false);
		}
	}
	server->focused = toplevel;
	server->active_output = toplevel->output;

	wlr_scene_node_raise_to_top(&toplevel->scene_tree->node);
	if (toplevel->focused_before && !restoring) window_animate_focus(toplevel, previous);
	toplevel->focused_before = true;
	wl_list_remove(&toplevel->link);
	wl_list_insert(&server->toplevels, &toplevel->link);

	window_set_activated(toplevel, true);
	if (toplevel->foreign) {
		wlr_foreign_toplevel_handle_v1_set_activated(toplevel->foreign, true);
	}

	focus_keyboard(server, surface);
	if (!server->mobile && toplevel->output && arrange_layers(toplevel->output)) {
		workspace_sync_pointer(toplevel->output);
	}
	desktop_changed(server);
}

static void keyboard_handle_modifiers(
		struct wl_listener *listener, void *data) {

	struct mainline_keyboard *keyboard =
		wl_container_of(listener, keyboard, modifiers);

	wlr_seat_set_keyboard(keyboard->server->seat, keyboard->wlr_keyboard);

	wlr_seat_keyboard_notify_modifiers(keyboard->server->seat,
		&keyboard->wlr_keyboard->modifiers);
}

static bool handle_keybinding(struct mainline_server *server, xkb_keysym_t sym, uint32_t modifiers) {
	if (modifiers & ~(WLR_MODIFIER_LOGO | WLR_MODIFIER_SHIFT | WLR_MODIFIER_CAPS)) {
		return false;
	}
	if (!server->mobile && sym >= XKB_KEY_0 && sym <= XKB_KEY_9) {
		uint32_t number = sym == XKB_KEY_0 ? MAINLINE_WORKSPACE_COUNT : sym - XKB_KEY_0;
		return modifiers & WLR_MODIFIER_SHIFT ? workspace_move_window(server->focused, number) :
			workspace_select(preferred_output(server), number);
	}
	switch (sym) {
	case XKB_KEY_space: return send_shortcut(server, "launcher");
	case XKB_KEY_d: return send_shortcut(server, "dock");
	case XKB_KEY_p: return send_shortcut(server, "quick");
	case XKB_KEY_comma: return send_shortcut(server, "settings");
	case XKB_KEY_Return: return send_shortcut(server, "terminal");
	case XKB_KEY_Left:
	case XKB_KEY_Right:
	case XKB_KEY_Down:
		if (modifiers & WLR_MODIFIER_SHIFT) {
			return false;
		}
		return snap_window(server->focused, sym == XKB_KEY_Left ? WINDOW_SNAP_LEFT :
			sym == XKB_KEY_Right ? WINDOW_SNAP_RIGHT : WINDOW_FLOATING);
	case XKB_KEY_Print:
		if (!server->mobile) {
			capture_output(server);
			return true;
		}
		return false;
	case XKB_KEY_l:
		launch_locker(server);
		return true;
	case XKB_KEY_q:
	case XKB_KEY_Q:
		if ((modifiers & WLR_MODIFIER_SHIFT) && server->focused) {
			request_window_close(server->focused);
			return true;
		}
		return false;
	case XKB_KEY_Tab:
		if (send_shortcut(server, "overview")) {
			return true;
		}
		struct mainline_toplevel *next_toplevel;
		wl_list_for_each_reverse(next_toplevel, &server->toplevels, link) {
			if (next_toplevel != server->focused && workspace_window_visible(next_toplevel)) {
				focus_toplevel(next_toplevel);
				break;
			}
		}
		break;
	default:
		return false;
	}
	return true;
}

static bool keyboard_switch_vt(const struct mainline_keyboard *keyboard,
		uint32_t key, uint32_t modifiers) {
	const struct mainline_server *server = keyboard->server;
	struct wlr_keyboard *wlr = keyboard->wlr_keyboard;
	if (server->mobile || server->testing || !server->session || !server->session->active ||
			!wlr_input_device_is_libinput(&wlr->base) ||
			modifiers != (WLR_MODIFIER_CTRL | WLR_MODIFIER_ALT)) {
		return false;
	}
	unsigned vt;
	if (key >= KEY_F1 && key <= KEY_F10) {
		vt = key - KEY_F1 + 1;
	} else if (key >= KEY_F11 && key <= KEY_F12) {
		vt = key - KEY_F11 + 11;
	} else {
		return false;
	}
	/* With the Alt+Shift group toggle, a held Shift can be absent from XKB's modifier mask. */
	for (size_t i = 0; i < wlr->num_keycodes; i++) {
		if (wlr->keycodes[i] == KEY_LEFTSHIFT || wlr->keycodes[i] == KEY_RIGHTSHIFT) {
			return false;
		}
	}
	return wlr_session_change_vt(server->session, vt);
}

static void keyboard_handle_key(
		struct wl_listener *listener, void *data) {

	struct mainline_keyboard *keyboard =
		wl_container_of(listener, keyboard, key);
	bool waking = mainline_idle_activity(keyboard->server);
	struct mainline_server *server = keyboard->server;
	struct wlr_keyboard_key_event *event = data;
	struct wlr_seat *seat = server->seat;
	if (waking) {
		if (event->keycode < KEY_CNT && event->state == WL_KEYBOARD_KEY_STATE_PRESSED)
			keyboard->reserved[event->keycode] = true;
		return;
	}
	if (server->power_button_lock && event->keycode == KEY_POWER) {
		if (event->state == WL_KEYBOARD_KEY_STATE_PRESSED && !keyboard->power_down) {
			keyboard->power_down = true;
			keyboard->power_down_time = event->time_msec;
		} else if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED && keyboard->power_down) {
			keyboard->power_down = false;
			if (event->time_msec - keyboard->power_down_time < 700) {
				launch_locker(server);
			}
		}
		return;
	}

	uint32_t keycode = event->keycode + 8;

	uint32_t modifiers = wlr_keyboard_get_modifiers(keyboard->wlr_keyboard);
	bool handled = event->state == WL_KEYBOARD_KEY_STATE_PRESSED &&
		caption_accessibility_key(keyboard, event->keycode, modifiers);
	if (!handled) {
		handled = binding_key(keyboard, event);
	}
	if (event->state == WL_KEYBOARD_KEY_STATE_RELEASED && event->keycode < KEY_CNT) {
		handled = keyboard->reserved[event->keycode];
		keyboard->reserved[event->keycode] = false;
	} else if (!handled && !server->locked && !keyboard_inhibited(server) &&
			strcmp(server->binding_mode, "default") == 0 && keyboard->wlr_keyboard->keymap) {
		uint32_t shortcut_modifiers = modifiers & ~(WLR_MODIFIER_CAPS | WLR_MODIFIER_MOD2);
		if (keyboard_switch_vt(keyboard, event->keycode, shortcut_modifiers)) {
			handled = true;
		} else if (event->keycode == KEY_SPACE && shortcut_modifiers == WLR_MODIFIER_ALT) {
			handled = shortcut_window_menu(server->focused);
		} else if (modifiers & WLR_MODIFIER_LOGO) {
			const xkb_keysym_t *syms;
			int nsyms = xkb_keymap_key_get_syms_by_level(keyboard->wlr_keyboard->keymap, keycode, 0, 0, &syms);
			for (int i = 0; i < nsyms && !handled; i++) {
				handled = handle_keybinding(server, syms[i], modifiers);
			}
		}
		if (event->keycode < KEY_CNT) {
			keyboard->reserved[event->keycode] = handled;
		}
	}

	if (!handled) {

		wlr_seat_set_keyboard(seat, keyboard->wlr_keyboard);
		wlr_seat_keyboard_notify_key(seat, event->time_msec,
			event->keycode, event->state);
	}
}

static void keyboard_handle_destroy(struct wl_listener *listener, void *data) {

	struct mainline_keyboard *keyboard =
		wl_container_of(listener, keyboard, destroy);
	wl_list_remove(&keyboard->modifiers.link);
	wl_list_remove(&keyboard->key.link);
	wl_list_remove(&keyboard->destroy.link);
	wl_list_remove(&keyboard->link);
	set_input_capabilities(keyboard->server);
	binding_stop_repeat(keyboard);
	free(keyboard->identifier);
	free(keyboard);
}

static char *keyboard_identifier(struct wlr_input_device *device) {
	if (!wlr_input_device_is_libinput(device) || !device->name) {
		return NULL;
	}
	struct libinput_device *handle = wlr_libinput_get_device_handle(device);
	unsigned int vendor = libinput_device_get_id_vendor(handle);
	unsigned int product = libinput_device_get_id_product(handle);
	size_t size = strlen(device->name) + 32;
	char *identifier = malloc(size);
	if (identifier) {
		snprintf(identifier, size, "%u:%u:%s", vendor, product, device->name);
		for (char *p = identifier; *p; p++) {
			if (isspace((unsigned char)*p)) {
				*p = '_';
			}
		}
	}
	return identifier;
}

static void server_new_keyboard(struct mainline_server *server,
		struct wlr_input_device *device) {
	struct wlr_keyboard *wlr_keyboard = wlr_keyboard_from_input_device(device);

	struct mainline_keyboard *keyboard = calloc(1, sizeof(*keyboard));
	if (!keyboard) {
		return;
	}
	keyboard->server = server;
	keyboard->wlr_keyboard = wlr_keyboard;
	keyboard->identifier = keyboard_identifier(device);

	struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	struct xkb_rule_names names = {.layout = "us,ua", .options = "grp:alt_shift_toggle"};
	struct xkb_keymap *keymap = xkb_keymap_new_from_names(context, &names,
		XKB_KEYMAP_COMPILE_NO_FLAGS);

	wlr_keyboard_set_keymap(wlr_keyboard, keymap);
	xkb_keymap_unref(keymap);
	xkb_context_unref(context);
	wlr_keyboard_set_repeat_info(wlr_keyboard, 25, 600);

	keyboard->modifiers.notify = keyboard_handle_modifiers;
	wl_signal_add(&wlr_keyboard->events.modifiers, &keyboard->modifiers);
	keyboard->key.notify = keyboard_handle_key;
	wl_signal_add(&wlr_keyboard->events.key, &keyboard->key);
	keyboard->destroy.notify = keyboard_handle_destroy;
	wl_signal_add(&device->events.destroy, &keyboard->destroy);

	wlr_seat_set_keyboard(server->seat, keyboard->wlr_keyboard);

	wl_list_insert(&server->keyboards, &keyboard->link);
}

static void server_new_pointer(struct mainline_server *server,
		struct wlr_input_device *device) {

	wlr_cursor_attach_input_device(server->cursor, device);
}

struct mainline_touch_device {
	struct mainline_server *server;
	struct wlr_touch *touch;
	struct wl_listener destroy;
};

static void remove_touch_device(struct wl_listener *listener, void *data) {
	struct mainline_touch_device *device = wl_container_of(listener, device, destroy);
	struct mainline_server *server = device->server;
	for (int n = 0; n < 32; n++) {
		if (server->contacts[n].device == device->touch) {
			struct wlr_touch_point *point = wlr_seat_touch_get_point(server->seat, n);
			if (point) {
				wlr_seat_touch_notify_cancel(server->seat, point->client);
			}
			server->contacts[n].device = NULL;
		}
	}
	server->touch_devices--;
	set_input_capabilities(server);
	wl_list_remove(&device->destroy.link);
	free(device);
}

static void add_touch_device(struct mainline_server *server, struct wlr_input_device *base) {
	struct mainline_touch_device *device = calloc(1, sizeof(*device));
	if (!device) {
		return;
	}
	device->server = server;
	device->touch = wlr_touch_from_input_device(base);
	device->destroy.notify = remove_touch_device;
	wl_signal_add(&base->events.destroy, &device->destroy);
	server->touch_devices++;
	wlr_cursor_attach_input_device(server->cursor, base);
}

static void server_new_input(struct wl_listener *listener, void *data) {

	struct mainline_server *server =
		wl_container_of(listener, server, new_input);
	struct wlr_input_device *device = data;
	switch (device->type) {
	case WLR_INPUT_DEVICE_KEYBOARD:
		server_new_keyboard(server, device);
		break;
	case WLR_INPUT_DEVICE_POINTER:
		server_new_pointer(server, device);
		break;
	case WLR_INPUT_DEVICE_TOUCH:
		add_touch_device(server, device);
		break;
	default:
		break;
	}

	set_input_capabilities(server);
}

static void add_virtual_pointer(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, virtual_pointer);
	struct wlr_virtual_pointer_v1_new_pointer_event *event = data;
	if (event->suggested_seat && event->suggested_seat != server->seat) {
		return;
	}
	server_new_input(&server->new_input, &event->new_pointer->pointer.base);
	if (event->suggested_output) {
		wlr_cursor_map_input_to_output(server->cursor, &event->new_pointer->pointer.base, event->suggested_output);
	}
}

static void add_virtual_keyboard(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, virtual_keyboard);
	struct wlr_virtual_keyboard_v1 *keyboard = data;
	if (keyboard->seat == server->seat) {
		server_new_input(&server->new_input, &keyboard->keyboard.base);
	}
}

static bool client_is_shell_program(const struct wl_client *client, const char *program) {
	const char *library = getenv("MAINLINE_SHELL_LIBDIR");
	if (!library || library[0] != '/') {
		return false;
	}
	char allowed[4096];
	if (snprintf(allowed, sizeof(allowed), "%s/%s", library, program) >= (int)sizeof(allowed)) {
		return false;
	}
	pid_t pid;
	uid_t uid;
	wl_client_get_credentials((struct wl_client *)client, &pid, &uid, NULL);
	if (uid != geteuid() || pid <= 0) {
		return false;
	}
	char process[64];
	snprintf(process, sizeof(process), "/proc/%ld/exe", (long)pid);
	struct stat executable, reference;
	return stat(process, &executable) == 0 && stat(allowed, &reference) == 0 &&
		executable.st_dev == reference.st_dev && executable.st_ino == reference.st_ino;
}

static bool allow_global(const struct wl_client *client, const struct wl_global *global, void *data) {
	const struct mainline_server *server = data;
#ifdef MAINLINE_HAS_XWAYLAND
	if (server->xwayland && global == server->xwayland->shell_v1->global) {
		return client == server->xwayland->server->client;
	}
#endif
	if (global == server->window_light_global || global == server->overview_global) {
		return client_is_shell_program(client, "mainline-shell");
	}
	if (server->restrict_capture && server->screencopy && global == server->screencopy->global) {
		/* The native shortcut needs no screencopy client exemption. */
		return false;
	}
	if (!server->testing && server->virtual_keyboard_manager && global == server->virtual_keyboard_manager->global) {
		return client_is_shell_program(client, "mainline-shell-keyboard");
	}
	return true;
}

static void seat_request_cursor(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(
			listener, server, request_cursor);

	struct wlr_seat_pointer_request_set_cursor_event *event = data;
	struct wlr_seat_client *focused_client =
		server->seat->pointer_state.focused_client;

	if (focused_client == event->seat_client) {

		wlr_cursor_set_surface(server->cursor, event->surface,
				event->hotspot_x, event->hotspot_y);
	}
}

static void seat_pointer_focus_change(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(
			listener, server, pointer_focus_change);

	struct wlr_seat_pointer_focus_change_event *event = data;
	if (event->new_surface == NULL) {
		wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
	}
}

static void seat_request_set_selection(struct wl_listener *listener, void *data) {

	struct mainline_server *server = wl_container_of(
			listener, server, request_set_selection);
	struct wlr_seat_request_set_selection_event *event = data;
	if (!server->locked) {
		wlr_seat_set_selection(server->seat, event->source, event->serial);
	}
}

static void seat_primary_selection(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, request_primary_selection);
	struct wlr_seat_request_set_primary_selection_event *event = data;
	if (!server->locked) {
		wlr_seat_set_primary_selection(server->seat, event->source, event->serial);
	}
}

static void seat_request_start_drag(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, request_start_drag);
	struct wlr_seat_request_start_drag_event *event = data;
	struct wlr_touch_point *point;
	if (!server->locked && wlr_seat_validate_pointer_grab_serial(server->seat, event->origin, event->serial)) {
		wlr_seat_start_pointer_drag(server->seat, event->drag, event->serial);
	} else if (!server->locked && event->drag->source &&
			wlr_seat_validate_touch_grab_serial(server->seat, event->origin, event->serial, &point)) {
		wlr_seat_start_touch_drag(server->seat, event->drag, event->serial, point);
	} else if (event->drag->source) {
		wlr_data_source_destroy(event->drag->source);
	}
}

static void drag_icon_destroyed(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, drag_icon_destroy);
	wl_list_remove(&server->drag_icon_destroy.link);
	server->drag_icon = NULL;
}

static void position_drag_icon(struct mainline_server *server, double x, double y) {
	if (server->drag_icon) {
		wlr_scene_node_set_position(&server->drag_icon->node, (int)x, (int)y);
	}
}

static void seat_start_drag(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, start_drag);
	struct wlr_drag *drag = data;
	if (!server->drag_icons || !drag->icon || drag->grab_type == WLR_DRAG_GRAB_KEYBOARD) {
		return;
	}
	double x = server->cursor->x, y = server->cursor->y;
	if (drag->grab_type == WLR_DRAG_GRAB_KEYBOARD_TOUCH) {
		int slot = drag->grab_touch_id;
		if (slot < 0 || slot >= (int)(sizeof(server->contacts) / sizeof(server->contacts[0])) ||
				!server->contacts[slot].device) {
			return;
		}
		x = server->contacts[slot].layout_x;
		y = server->contacts[slot].layout_y;
	}
	server->drag_icon = wlr_scene_drag_icon_create(server->drag_icons, drag->icon);
	if (!server->drag_icon) {
		return;
	}
	server->drag_icon_destroy.notify = drag_icon_destroyed;
	wl_signal_add(&server->drag_icon->node.events.destroy, &server->drag_icon_destroy);
	position_drag_icon(server, x, y);
}

static struct mainline_toplevel *desktop_toplevel_at(
		struct mainline_server *server, double lx, double ly,
		struct wlr_surface **surface, double *sx, double *sy, struct window_geometry_mapping *scale) {

	if (server->mobile && !server->locked) {
		struct mainline_output *output = find_output(server,
			wlr_output_layout_output_at(server->output_layout, lx, ly));
		if (output && output->rotation_snapshot) {
			if (scale) {
				*scale = (struct window_geometry_mapping){.x = 1, .y = 1};
			}
			return NULL;
		}
	}
	struct wlr_scene_node *node = window_geometry_node_at(server, lx, ly, sx, sy, scale);
	if (node == NULL || node->type != WLR_SCENE_NODE_BUFFER) {
		return NULL;
	}
	struct wlr_scene_buffer *scene_buffer = wlr_scene_buffer_from_node(node);
	struct wlr_scene_surface *scene_surface =
		wlr_scene_surface_try_from_buffer(scene_buffer);
	if (!scene_surface) {
		return NULL;
	}

	*surface = scene_surface->surface;

	struct wlr_scene_tree *tree = node->parent;
	while (tree != NULL && tree->node.data == NULL) {
		tree = tree->node.parent;
	}
	return tree ? tree->node.data : NULL;
}

static int locate_contact(struct mainline_server *server, struct wlr_touch *touch, int32_t id) {
	for (int n = 0; n < 32; n++) {
		if (server->contacts[n].device == touch && server->contacts[n].device_id == id) {
			return n;
		}
	}
	return -1;
}

static void touch_absolute_to_layout_coords(struct mainline_server *server,
		struct wlr_input_device *device, double x, double y, double *lx, double *ly) {
	/* Nested Wayland touch arrives normalized in the parent surface axes.
	 * A single output makes the mapping to that surface unambiguous. */
	struct wl_list *outputs = &server->output_layout->outputs;
	if (wlr_input_device_is_wl(device) && wl_list_length(outputs) == 1) {
		struct wlr_output_layout_output *entry = wl_container_of(outputs->next, entry, link);
		if (entry->output->enabled && wlr_output_is_wl(entry->output)) {
			struct wlr_fbox point = { .x = x, .y = y };
			wlr_fbox_transform(&point, &point, entry->output->transform, 1, 1);
			x = point.x;
			y = point.y;
		}
	}
	wlr_cursor_absolute_to_layout_coords(server->cursor, device, x, y, lx, ly);
}

static void touch_down(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, touch_down);
	if (mainline_idle_activity(server)) return;
	struct wlr_touch_down_event *event = data;
	int slot = 0;
	while (slot < 32 && server->contacts[slot].device) {
		slot++;
	}
	if (slot == 32) {
		return;
	}
	double x, y, sx, sy;
	touch_absolute_to_layout_coords(server, &event->touch->base, event->x, event->y, &x, &y);
	struct wlr_surface *surface = NULL;
	struct window_geometry_mapping scale;
	struct mainline_toplevel *window = desktop_toplevel_at(server, x, y, &surface, &sx, &sy, &scale);
	/* Later contacts belong to the in-progress gesture or touch grab. */
	if (!wlr_seat_touch_num_points(server->seat) && !wlr_seat_touch_has_grab(server->seat)) {
		dismiss_popup_on_press(server, server->seat->keyboard_state.focused_surface, surface);
	}
	if (!surface || !wlr_seat_touch_notify_down(server->seat, surface, event->time_msec, slot, sx, sy)) {
		return;
	}
	server->contacts[slot] = (struct mainline_contact){
		.device = event->touch, .device_id = event->touch_id,
		.x = x - sx / scale.x, .y = y - sy / scale.y, .scale_x = scale.x, .scale_y = scale.y,
		.layout_x = x, .layout_y = y,
	};
	if (window) {
		focus_toplevel(window);
	} else if (server->locked) {
		focus_lock_surface(server, surface);
	}
}

static void touch_motion(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, touch_motion);
	mainline_idle_activity(server);
	struct wlr_touch_motion_event *event = data;
	int slot = locate_contact(server, event->touch, event->touch_id);
	if (slot >= 0) {
		double x, y;
		touch_absolute_to_layout_coords(server, &event->touch->base, event->x, event->y, &x, &y);
		struct mainline_contact *contact = &server->contacts[slot];
		contact->layout_x = x;
		contact->layout_y = y;
		double sx = (x - contact->x) * contact->scale_x, sy = (y - contact->y) * contact->scale_y;
		if (server->seat->drag && server->seat->drag->grab_type == WLR_DRAG_GRAB_KEYBOARD_TOUCH &&
				server->seat->drag->grab_touch_id == slot) {
			position_drag_icon(server, x, y);
			struct wlr_surface *target = NULL;
			desktop_toplevel_at(server, x, y, &target, &sx, &sy, NULL);
			if (target) {
				wlr_seat_touch_point_focus(server->seat, target, event->time_msec, slot, sx, sy);
			} else {
				wlr_seat_touch_point_clear_focus(server->seat, event->time_msec, slot);
				return;
			}
		}
		wlr_seat_touch_notify_motion(server->seat, event->time_msec, slot, sx, sy);
	}
}

static void touch_up(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, touch_up);
	mainline_idle_activity(server);
	struct wlr_touch_up_event *event = data;
	int slot = locate_contact(server, event->touch, event->touch_id);
	if (slot >= 0) {
		wlr_seat_touch_notify_up(server->seat, event->time_msec, slot);
		server->contacts[slot].device = NULL;
	}
}

static void touch_cancel(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, touch_cancel);
	struct wlr_touch_cancel_event *event = data;
	int slot = locate_contact(server, event->touch, event->touch_id);
	if (slot >= 0) {
		struct wlr_touch_point *point = wlr_seat_touch_get_point(server->seat, slot);
		if (point) {
			wlr_seat_touch_notify_cancel(server->seat, point->client);
		}
		server->contacts[slot].device = NULL;
	}
}

static void touch_frame(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, touch_frame);
	wlr_seat_touch_notify_frame(server->seat);
}

#ifdef MAINLINE_TEST_ROTATION_TOUCH
#include "rotation-touch-fixture.h"
#endif

static void reset_cursor_mode(struct mainline_server *server) {

	if (server->cursor_mode == MAINLINE_CURSOR_RESIZE && server->grabbed_toplevel &&
			server->grabbed_toplevel->xdg_toplevel) {
		wlr_xdg_toplevel_set_resizing(server->grabbed_toplevel->xdg_toplevel, false);
	}
	if (server->caption_press) {
		window_decoration_cancel(server->caption_press);
	}
	window_decoration_hover(server, NULL, CAPTION_TARGET_NONE);
	server->cursor_mode = MAINLINE_CURSOR_PASSTHROUGH;
	server->grabbed_toplevel = NULL;
}

static void process_cursor_move(struct mainline_server *server) {

	struct mainline_toplevel *toplevel = server->grabbed_toplevel;
	if (toplevel->snap) {
		const struct wlr_scene_node *node = &toplevel->scene_tree->node;
		double dx = server->cursor->x - node->x - server->grab_x;
		double dy = server->cursor->y - node->y - server->grab_y;
		if (dx * dx + dy * dy < 16 || !snap_window(toplevel, WINDOW_FLOATING)) {
			return;
		}
		int width = window_geometry(toplevel).width;
		double alignment = width > 0 ? server->grab_x / width : 0.5;
		server->grab_x = alignment * window_requested_geometry(toplevel).width;
		toplevel->restore_pending = false;
	}
	clear_parked_window(toplevel);
	window_set_position(toplevel,
		server->cursor->x - server->grab_x,
		server->cursor->y - server->grab_y);
}

static int resize_dimension(int requested, int minimum, int maximum) {
	int lower = minimum > 0 ? minimum : 1;
	int upper = maximum >= lower ? maximum : INT_MAX;
	return requested < lower ? lower : requested > upper ? upper : requested;
}

static void process_cursor_resize(struct mainline_server *server) {

	struct mainline_toplevel *toplevel = server->grabbed_toplevel;
	clear_parked_window(toplevel);
	double border_x = server->cursor->x - server->grab_x;
	double border_y = server->cursor->y - server->grab_y;
	int new_left = server->grab_geobox.x;
	int new_right = server->grab_geobox.x + server->grab_geobox.width;
	int new_top = server->grab_geobox.y;
	int new_bottom = server->grab_geobox.y + server->grab_geobox.height;

	if (server->resize_edges & WLR_EDGE_TOP) {
		new_top = border_y;
	} else if (server->resize_edges & WLR_EDGE_BOTTOM) {
		new_bottom = border_y;
	}
	if (server->resize_edges & WLR_EDGE_LEFT) {
		new_left = border_x;
	} else if (server->resize_edges & WLR_EDGE_RIGHT) {
		new_right = border_x;
	}

	struct wlr_box minimum = window_size_limits(toplevel, false);
	struct wlr_box maximum = window_size_limits(toplevel, true);
	int new_width = new_right - new_left;
	int new_height = new_bottom - new_top;
	if (server->resize_edges & (WLR_EDGE_LEFT | WLR_EDGE_RIGHT)) {
		new_width = resize_dimension(new_width, minimum.width, maximum.width);
	}
	if (server->resize_edges & (WLR_EDGE_TOP | WLR_EDGE_BOTTOM)) {
		new_height = resize_dimension(new_height, minimum.height, maximum.height);
	}
	if (server->resize_edges & WLR_EDGE_LEFT) {
		new_left = new_right - new_width;
	}
	if (server->resize_edges & WLR_EDGE_TOP) {
		new_top = new_bottom - new_height;
	}
	struct wlr_box geometry = window_geometry(toplevel);
	window_set_position(toplevel,
		new_left - geometry.x, new_top - geometry.y);

	window_set_size(toplevel, new_width, new_height);
}

static void process_cursor_motion(struct mainline_server *server, uint32_t time) {

	if (server->seat->drag && server->seat->drag->grab_type == WLR_DRAG_GRAB_KEYBOARD_POINTER) {
		position_drag_icon(server, server->cursor->x, server->cursor->y);
	}

	if (server->cursor_mode == MAINLINE_CURSOR_MOVE) {
		process_cursor_move(server);
		return;
	} else if (server->cursor_mode == MAINLINE_CURSOR_RESIZE) {
		process_cursor_resize(server);
		return;
	}

	double sx, sy;
	struct wlr_seat *seat = server->seat;
	if (server->caption_press && !workspace_window_visible(server->caption_press)) {
		window_decoration_cancel(server->caption_press);
	}
	/* Wayland keeps the recipient of a press until the last button is released.
	 * In particular, a drag can start on a panel and end over a window. */
	if (seat->pointer_state.button_count && !wlr_seat_pointer_has_grab(seat)) {
		if (seat->pointer_state.focused_surface) {
			wlr_seat_pointer_notify_motion(seat, time,
				(server->cursor->x - server->pointer_origin_x) * server->pointer_scale_x,
				(server->cursor->y - server->pointer_origin_y) * server->pointer_scale_y);
		}
		return;
	}
	bool rebase = server->pointer_rebase;
	server->pointer_rebase = false;
	enum caption_target target;
	struct mainline_toplevel *caption = NULL;
	if (!wlr_seat_pointer_has_grab(seat)) {
		caption = window_decoration_at(server, &target);
	}
	if (!caption || (server->caption_input && caption != server->caption_press)) {
		caption = NULL;
		target = CAPTION_TARGET_NONE;
	}
	window_decoration_hover(server, caption, target);
	if (caption || server->caption_input) {
		wlr_seat_pointer_notify_clear_focus(seat);
		wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, window_decoration_cursor(target));
		return;
	}
	struct wlr_surface *surface = NULL;
	struct window_geometry_mapping scale;
	struct mainline_toplevel *toplevel = desktop_toplevel_at(server,
			server->cursor->x, server->cursor->y, &surface, &sx, &sy, &scale);
	server->pointer_scale_x = scale.x;
	server->pointer_scale_y = scale.y;
	if (!toplevel) {

		wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr, "default");
	}
	if (surface) {
		if (rebase && seat->pointer_state.focused_surface == surface && !wlr_seat_pointer_has_grab(seat)) {
			/* Xwayland converts local motion using the new X root origin.
			 * Resend even when the pointer lands on the same local pixel. */
			wlr_seat_pointer_warp(seat, sx + 1, sy);
		}
		wlr_seat_pointer_notify_enter(seat, surface, sx, sy);
		wlr_seat_pointer_notify_motion(seat, time, sx, sy);
	} else {
		wlr_seat_pointer_notify_clear_focus(seat);
	}
}

static void server_cursor_motion(struct wl_listener *listener, void *data) {

	struct mainline_server *server =
		wl_container_of(listener, server, cursor_motion);
	struct wlr_pointer_motion_event *event = data;
	mainline_idle_activity(server);

	/* A mobile parent Wayland pointer already supplies the position through
	 * motion_absolute. Its relative-pointer event describes the same move. */
	if (server->mobile && wlr_input_device_is_wl(&event->pointer->base)) {
		return;
	}
	wlr_cursor_move(server->cursor, &event->pointer->base,
			event->delta_x, event->delta_y);
	process_cursor_motion(server, event->time_msec);
}

static void server_cursor_motion_absolute(
		struct wl_listener *listener, void *data) {

	struct mainline_server *server =
		wl_container_of(listener, server, cursor_motion_absolute);
	struct wlr_pointer_motion_absolute_event *event = data;
	mainline_idle_activity(server);
	wlr_cursor_warp_absolute(server->cursor, &event->pointer->base, event->x,
		event->y);
	process_cursor_motion(server, event->time_msec);
}

static void finish_cursor_interaction(struct mainline_server *server, uint32_t time) {
	if (server->grabbed_toplevel && !server->grabbed_toplevel->snap) {
		struct wlr_output *under = wlr_output_layout_output_at(server->output_layout, server->cursor->x, server->cursor->y);
		struct mainline_output *output = find_output(server, under);
		if (output) {
			struct mainline_output *previous = server->grabbed_toplevel->output;
			assign_output(server->grabbed_toplevel, output);
			window_decoration_keep_visible(server->grabbed_toplevel);
			if (!server->mobile && previous != output) {
				if (previous) {
					arrange_layers(previous);
				}
				arrange_layers(output);
			}
		}
	}
	reset_cursor_mode(server);
	process_cursor_motion(server, time);
}

static void dismiss_popup_on_press(struct mainline_server *server,
		struct wlr_surface *keyboard_surface, struct wlr_surface *surface) {
	if (server->mobile || server->locked || !keyboard_surface || wlr_seat_pointer_has_grab(server->seat)) {
		return;
	}
	struct wlr_layer_surface_v1 *from = wlr_layer_surface_v1_try_from_wlr_surface(
		wlr_surface_get_root_surface(keyboard_surface));
	struct wlr_layer_surface_v1 *to = surface ? wlr_layer_surface_v1_try_from_wlr_surface(
		wlr_surface_get_root_surface(surface)) : NULL;
	bool shell_control = from && to && to->output == from->output &&
		wl_resource_get_client(to->resource) == wl_resource_get_client(from->resource) &&
		to->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_TOP &&
		strncmp(to->namespace, "mainline-", 9) == 0;
	if (from && from != to && !shell_control &&
			from->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY &&
			strncmp(from->namespace, "mainline-", 9) == 0) {
		struct wlr_xdg_surface *xdg = surface ? wlr_xdg_surface_try_from_wlr_surface(
			wlr_surface_get_root_surface(surface)) : NULL;
		if (!xdg || xdg->role != WLR_XDG_SURFACE_ROLE_POPUP ||
				wl_resource_get_client(xdg->resource) != wl_resource_get_client(from->resource)) {
			send_shortcut_to(server, find_output(server, from->output), "dismiss-popup");
		}
	}
}

static void caption_pointer_device_destroyed(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, caption_input_destroy);
	wl_list_remove(&server->caption_input_destroy.link);
	server->caption_input = NULL;
	reset_cursor_mode(server);
	process_cursor_motion(server, 0);
}

static bool caption_pointer_button(struct mainline_server *server,
		const struct wlr_pointer_button_event *event) {
	enum caption_target target;
	if (server->caption_input) {
		if (&event->pointer->base != server->caption_input ||
				event->button != server->caption_button || event->state != WL_POINTER_BUTTON_STATE_RELEASED) {
			return true;
		}
		struct mainline_toplevel *window = server->caption_press;
		enum caption_target pressed = server->caption_press_target;
		struct mainline_toplevel *under = window_decoration_at(server, &target);
		wl_list_remove(&server->caption_input_destroy.link);
		server->caption_input = NULL;
		if (window) {
			window_decoration_cancel(window);
		}
		if (window && under == window && event->button == BTN_RIGHT) {
			send_window_menu(window, server->cursor->x, server->cursor->y);
		} else if (window && under == window && pressed == target) {
			caption_activate(window, pressed);
		}
		finish_cursor_interaction(server, event->time_msec);
		return true;
	}
	if (event->state != WL_POINTER_BUTTON_STATE_PRESSED ||
			server->seat->pointer_state.button_count || wlr_seat_pointer_has_grab(server->seat)) {
		return false;
	}
	struct mainline_toplevel *window = window_decoration_at(server, &target);
	if (!window) {
		return false;
	}
	wlr_seat_pointer_notify_clear_focus(server->seat);
	if (event->button != BTN_LEFT && event->button != BTN_RIGHT) {
		return true;
	}
	dismiss_popup_on_press(server, server->seat->keyboard_state.focused_surface, NULL);
	focus_toplevel(window);
	server->caption_input = &event->pointer->base;
	server->caption_button = event->button;
	server->caption_input_destroy.notify = caption_pointer_device_destroyed;
	wl_signal_add(&server->caption_input->events.destroy, &server->caption_input_destroy);
	server->caption_press = window;
	if (event->button == BTN_RIGHT) {
		return true;
	}
	window_decoration_hover(server, window, target);
	server->caption_press_target = target;
	window_decoration_clear_tooltip(server);
	window_decoration_draw(window, false);
	switch (target) {
	case CAPTION_TARGET_MOVE:
		if (!window->maximized) {
			begin_interactive(window, MAINLINE_CURSOR_MOVE, 0);
		}
		break;
	case CAPTION_TARGET_RESIZE_NW:
		begin_interactive(window, MAINLINE_CURSOR_RESIZE, WLR_EDGE_TOP | WLR_EDGE_LEFT);
		break;
	case CAPTION_TARGET_RESIZE_N:
		begin_interactive(window, MAINLINE_CURSOR_RESIZE, WLR_EDGE_TOP);
		break;
	case CAPTION_TARGET_RESIZE_NE:
		begin_interactive(window, MAINLINE_CURSOR_RESIZE, WLR_EDGE_TOP | WLR_EDGE_RIGHT);
		break;
	default:
		break;
	}
	return true;
}

static void server_cursor_button(struct wl_listener *listener, void *data) {

	struct mainline_server *server =
		wl_container_of(listener, server, cursor_button);
	struct wlr_pointer_button_event *event = data;
	if (mainline_idle_activity(server)) return;
	if (event->state == WL_POINTER_BUTTON_STATE_PRESSED) {
		caption_accessibility_clear_focus(server);
	}
	if (caption_pointer_button(server, event)) {
		return;
	}
	struct wlr_seat_pointer_state *pointer = &server->seat->pointer_state;
	bool was_held = pointer->button_count > 0;
	if (!was_held && event->state == WL_POINTER_BUTTON_STATE_PRESSED) {
		if ((server->pointer_rebase || !wl_list_empty(&server->geometry_motions)) &&
				!wlr_seat_pointer_has_grab(server->seat)) {
			process_cursor_motion(server, event->time_msec);
			wlr_seat_pointer_notify_frame(server->seat);
		}
		server->pointer_origin_x = server->cursor->x - pointer->sx / server->pointer_scale_x;
		server->pointer_origin_y = server->cursor->y - pointer->sy / server->pointer_scale_y;
	}
	if (server->trace_input) {
		struct wlr_surface *focused = pointer->focused_surface;
		struct wlr_layer_surface_v1 *layer = focused ? wlr_layer_surface_v1_try_from_wlr_surface(wlr_surface_get_root_surface(focused)) : NULL;
		wlr_log(WLR_INFO, "pointer %.1f, %.1f %s on %s", server->cursor->x, server->cursor->y,
			event->state == WL_POINTER_BUTTON_STATE_PRESSED ? "pressed" : "released",
			layer ? layer->namespace : focused ? "application" : "empty layout");
	}

	struct wlr_surface *keyboard_surface = server->seat->keyboard_state.focused_surface;
	wlr_seat_pointer_notify_button(server->seat,
			event->time_msec, event->button, event->state);
	if (event->state == WL_POINTER_BUTTON_STATE_RELEASED) {
		if (pointer->button_count) {
			return;
		}
		finish_cursor_interaction(server, event->time_msec);
	} else if (!was_held) {
		struct wlr_output *under = wlr_output_layout_output_at(server->output_layout, server->cursor->x, server->cursor->y);
		struct mainline_output *target = find_output(server, under);
		if (target && target != server->active_output) {
			server->active_output = target;
			desktop_changed(server);
		}
		double sx, sy;
		struct wlr_surface *surface = NULL;
		struct mainline_toplevel *toplevel = desktop_toplevel_at(server,
				server->cursor->x, server->cursor->y, &surface, &sx, &sy, NULL);
		dismiss_popup_on_press(server, keyboard_surface, surface);
		if (toplevel) {
			focus_toplevel(toplevel);
		} else if (server->locked) {
			focus_lock_surface(server, surface);
		} else if (surface) {
			struct wlr_layer_surface_v1 *layer = wlr_layer_surface_v1_try_from_wlr_surface(wlr_surface_get_root_surface(surface));
			if (layer && layer->current.keyboard_interactive) {
				focus_layer(layer->data);
			}
		}
	}
}

static void server_cursor_axis(struct wl_listener *listener, void *data) {

	struct mainline_server *server =
		wl_container_of(listener, server, cursor_axis);
	struct wlr_pointer_axis_event *event = data;
	mainline_idle_activity(server);

	wlr_seat_pointer_notify_axis(server->seat,
			event->time_msec, event->orientation, event->delta,
			event->delta_discrete, event->source, event->relative_direction);
}

static void server_cursor_frame(struct wl_listener *listener, void *data) {

	struct mainline_server *server =
		wl_container_of(listener, server, cursor_frame);

	wlr_seat_pointer_notify_frame(server->seat);
}

static struct mainline_output *find_output(struct mainline_server *server, struct wlr_output *handle) {
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (output->wlr_output == handle) {
			return output;
		}
	}
	return NULL;
}

static struct mainline_output *preferred_output(struct mainline_server *server) {
	if (server->active_output && server->active_output->wlr_output->enabled) {
		return server->active_output;
	}
	if (server->focused && server->focused->output && server->focused->output->wlr_output->enabled) {
		return server->focused->output;
	}
	struct wlr_output *under = wlr_output_layout_output_at(server->output_layout, server->cursor->x, server->cursor->y);
	struct mainline_output *output = find_output(server, under);
	if (!output) {
		struct mainline_output *candidate;
		wl_list_for_each(candidate, &server->outputs, link) {
			if (candidate->wlr_output->enabled) {
				return candidate;
			}
		}
	}
	return output;
}

#include "screenshot.h"

static void translate_box_origin(struct wlr_box *window, const struct wlr_box *previous,
		const struct wlr_box *area) {
	if (previous->width > 0 && previous->height > 0 && area->width > 0 && area->height > 0) {
		window->x += area->x - previous->x;
		window->y += area->y - previous->y;
	}
}

static void relocate_box(struct wlr_box *window, const struct wlr_box *previous,
		const struct wlr_box *area) {
	if (previous->width <= 0 || previous->height <= 0 || area->width <= 0 || area->height <= 0) {
		return;
	}
	int max_x = area->width > window->width ? area->width - window->width : 0;
	int max_y = area->height > window->height ? area->height - window->height : 0;
	int x = window->x - previous->x;
	int y = window->y - previous->y;
	window->x = area->x + (x < 0 ? 0 : x > max_x ? max_x : x);
	window->y = area->y + (y < 0 ? 0 : y > max_y ? max_y : y);
}

static void relocate_window_box(const struct mainline_toplevel *window, struct wlr_box *geometry,
		const struct wlr_box *previous, const struct wlr_box *area) {
	int title = window_decoration_height(window);
	geometry->y -= title;
	geometry->height += title;
	relocate_box(geometry, previous, area);
	geometry->height -= title;
	geometry->y += title;
}

static void attach_output(struct mainline_toplevel *toplevel, struct mainline_output *output) {
	if (toplevel->output == output) {
		return;
	}
	window_geometry_stop(toplevel);
	toplevel->restore_pending = false;
	if (toplevel->foreign && toplevel->output) {
		wlr_foreign_toplevel_handle_v1_output_leave(toplevel->foreign, toplevel->output->wlr_output);
	}
	window_decoration_cancel(toplevel);
	if (toplevel->output && output && toplevel->restored.width > 0) {
		if (toplevel->server->mobile) {
			relocate_window_box(toplevel, &toplevel->restored, &toplevel->output->usable, &output->usable);
		} else {
			/* Keep the saved anchor relative to the workarea until the window returns to floating. */
			translate_box_origin(&toplevel->restored, &toplevel->output->usable, &output->usable);
		}
	}
	toplevel->output = output;
	toplevel->workspace = output ? output->active_workspace : 0;
	workspace_place_window(toplevel);
	window_decoration_draw(toplevel, false);
	if (toplevel->foreign && output) {
		wlr_foreign_toplevel_handle_v1_output_enter(toplevel->foreign, output->wlr_output);
	}
	desktop_changed(toplevel->server);
}

static void assign_output(struct mainline_toplevel *toplevel, struct mainline_output *output) {
	if (toplevel->output != output) {
		clear_parked_window(toplevel);
	}
	attach_output(toplevel, output);
}

static struct wlr_box snap_area(const struct mainline_output *output, enum window_snap snap) {
	struct wlr_box area = output->usable;
	int left_width = area.width / 2;
	if (snap == WINDOW_SNAP_LEFT) {
		area.width = left_width;
	} else {
		area.x += left_width;
		area.width -= left_width;
	}
	return area;
}

static bool fits_snap_area(const struct mainline_toplevel *window, const struct wlr_box *area) {
	/* xdg-shell allows ignoring this hint, but some clients commit their minimum. */
	struct wlr_box limits = window_size_limits(window, false);
	int height = area->height - window_decoration_configure_height(window);
	return area->width > 0 && height > 0 && area->width >= limits.width && height >= limits.height;
}

static void update_window_layout(struct mainline_toplevel *toplevel) {
	struct mainline_output *output = toplevel->output;
	if (!output || !window_is_placed(toplevel)) {
		return;
	}
	struct wlr_box area = output->usable;
	if (toplevel->fullscreen) {
		/* Mobile keeps fullscreen state while making room for the visible
		 * navigation and input panels. Desktop fullscreen still owns its output. */
		if (!toplevel->server->mobile) {
			wlr_output_layout_get_box(toplevel->server->output_layout, output->wlr_output, &area);
		}
	} else if (!toplevel->maximized && toplevel->snap) {
		if (area.width <= 0 || area.height <= 0) {
			return;
		}
		area = snap_area(output, toplevel->snap);
		if (!fits_snap_area(toplevel, &area)) {
			/* Panel reservations, the output or a client minimum may have changed. */
			apply_window_state(toplevel, false, false, WINDOW_FLOATING, NULL);
			desktop_changed(toplevel->server);
			return;
		}
	}
	if (area.width <= 0 || area.height <= 0) {
		return;
	}
	int frame = toplevel->fullscreen ? 0 : window_decoration_height(toplevel);
	int configure_frame = toplevel->fullscreen ? 0 : window_decoration_configure_height(toplevel);
	if (configure_frame >= area.height) {
		configure_frame = 0;
	}
	area.y += frame;
	area.height -= configure_frame;
	struct wlr_box next = window_requested_geometry(toplevel);
	bool size_changed = next.width != area.width || next.height != area.height;
	struct wlr_scene_node *node = &toplevel->scene_tree->node;
	struct wlr_box current = window_geometry(toplevel);
	current.x = node->x;
	current.y = node->y;
	if (toplevel->xdg_toplevel && toplevel->surface->mapped &&
			(node->x != area.x || node->y != area.y) &&
			(current.width > area.width || current.height > area.height) &&
			wlr_output_layout_intersects(toplevel->server->output_layout, NULL, &current)) {
		/* Keep the old buffer at its original position while shrinking it
		 * into a smaller placed area, for example when leaving fullscreen
		 * for a right snap beside a differently scaled display. A buffer
		 * off the layout cannot receive the frame callback needed to resize. */
		if (!toplevel->restore_pending || size_changed) {
			toplevel->restore_serial = window_set_size(toplevel, area.width, area.height);
		}
		toplevel->pending_geometry = area;
		toplevel->restore_pending = true;
		return;
	}
	toplevel->restore_pending = false;
	window_set_position(toplevel, area.x, area.y);
	if (size_changed) {
		window_set_size(toplevel, area.width, area.height);
	}
}

static void center_window(struct mainline_toplevel *toplevel) {
	if (!toplevel->output) {
		return;
	}
	const struct wlr_box *area = &toplevel->output->usable;
	toplevel->restore_pending = false;
	struct wlr_box geometry = window_geometry(toplevel);
	int title = window_decoration_height(toplevel);
	int dx = (area->width - geometry.width) / 2;
	int dy = (area->height - geometry.height - title) / 2;
	window_set_position(toplevel,
		area->x + (dx > 0 ? dx : 0), area->y + title + (dy > 0 ? dy : 0));
}

static bool arrange_layers(struct mainline_output *output) {
	struct wlr_box full;
	struct mainline_server *server = output->server;
	wlr_output_layout_get_box(server->output_layout, output->wlr_output, &full);
	if (output->rotation_cover) {
		wlr_scene_node_set_position(&output->rotation_cover->node, full.x, full.y);
	}
	struct wlr_box usable = full;
	const struct mainline_toplevel *front = workspace_front_window(output);
	bool fullscreen = front && front->fullscreen;
	for (int pass = server->mobile ? 0 : 1; pass < 3; pass++) {
		struct mainline_layer *layer;
		wl_list_for_each(layer, &server->layers, link) {
			struct wlr_layer_surface_v1 *surface = layer->surface;
			bool exclusive = surface->current.exclusive_zone > 0;
			/* The phone shell's bar keeps the lower edge of the output: it is laid out
			 * first, and the input keys stand on it, never under it or beside a second bar. */
			bool mobile_bar = exclusive && server->mobile &&
				strcmp(surface->namespace, "mainline-shell") == 0;
			int layer_pass = mobile_bar ? 0 : exclusive ? 1 : 2;
			if (surface->output != output->wlr_output || !surface->initialized ||
					layer_pass != pass) {
				continue;
			}
			bool dock = server->desktop_dock_tree && surface->namespace &&
				strcmp(surface->namespace, "mainline-handle") == 0 &&
				surface->current.layer >= ZWLR_LAYER_SHELL_V1_LAYER_TOP;
			struct wlr_scene_tree *tree = dock ? server->desktop_dock_tree :
				server->layer_tree[surface->current.layer];
			if (layer->scene->tree->node.parent != tree) {
				wlr_scene_node_reparent(&layer->scene->tree->node, tree);
			}
			if (surface->surface->mapped) {
				wlr_scene_layer_surface_v1_configure(layer->scene, &full, &usable);
				if (server->mobile && !strcmp(surface->namespace, "mainline-keyboard")) {
					wlr_scene_node_raise_to_top(&layer->scene->tree->node);
				}
				/* The dock's scene tree floats over fullscreen as well. Keep the
				 * window at the full output size, and hide the other top panels. */
				bool hide = fullscreen && !server->mobile && !dock &&
					surface->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_TOP;
				bool stale_rotation = output->rotation_source == surface->surface && !output->rotation_snapshot;
				wlr_scene_node_set_enabled(&layer->scene->tree->node, !hide && !stale_rotation);
			} else if (surface->initial_commit) {
				struct wlr_box provisional = usable;
				wlr_scene_layer_surface_v1_configure(layer->scene, &full, &provisional);
			}
		}
	}
	struct wlr_box previous = output->usable;
	bool changed = !wlr_box_equal(&previous, &usable);
	output->usable = usable;
	arrange_lock(output);
	bool visibility_changed = false;
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (window->output == output) {
			if (!server->mobile) {
				/* Keep the XDG fullscreen state while its scene is parked behind another window. */
				struct wlr_scene_node *node = &window->scene_tree->node;
				bool enabled = !window->minimized && (!window->fullscreen || window == front);
				visibility_changed |= node->enabled != enabled;
				wlr_scene_node_set_enabled(node, enabled);
			}
			if (changed && window != server->grabbed_toplevel) {
				window_geometry_stop(window);
				bool placed = window_is_placed(window);
				if (placed && !server->mobile) {
					translate_box_origin(&window->restored, &previous, &usable);
				} else if (placed || window->restore_pending) {
					relocate_window_box(window, &window->restored, &previous, &usable);
					if (!placed) {
						window->pending_geometry.x = window->restored.x;
						window->pending_geometry.y = window->restored.y;
					}
				} else {
					struct wlr_scene_node *node = &window->scene_tree->node;
					struct wlr_box box = window_geometry(window);
					box.x = node->x;
					box.y = node->y;
					relocate_window_box(window, &box, &previous, &usable);
					window_set_position(window, box.x, box.y);
				}
			}
			update_window_layout(window);
			window_decoration_draw(window, false);
		}
	}
	return visibility_changed;
}

static void arrange_all(struct mainline_server *server) {
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		arrange_layers(output);
	}
}

static void move_window_to_output(struct mainline_toplevel *window, struct mainline_output *output) {
	if (window->output == output) {
		return;
	}
	struct mainline_server *server = window->server;
	bool animate = !server->mobile && !window->fullscreen && workspace_window_visible(window);
	struct wlr_box from = animate ? window_geometry_shown(window) : (struct wlr_box){0};
	assign_output(window, output);
	if (!window_is_placed(window)) {
		center_window(window);
	}
	if (server->focused == window) {
		server->active_output = output;
	}
	arrange_all(server);
	if (animate) {
		window_geometry_begin(window, from, true);
	}
	desktop_changed(server);
}

#include "output-recovery.h"

static void focus_layer(struct mainline_layer *layer) {
	if (!layer || layer->server->locked) {
		return;
	}
	if (!layer->server->mobile && !wlr_output_layout_get(layer->server->output_layout, layer->surface->output)) {
		return;
	}
	focus_keyboard(layer->server, layer->surface->surface);
}

static bool clear_lost_layer_keyboard(struct mainline_server *server, struct wlr_output *removed) {
	if (server->mobile || server->locked) {
		return false;
	}
	struct wlr_surface *focused = server->seat->keyboard_state.focused_surface;
	struct wlr_layer_surface_v1 *layer = focused ?
		wlr_layer_surface_v1_try_from_wlr_surface(wlr_surface_get_root_surface(focused)) : NULL;
	if (!layer || (layer->output != removed && wlr_output_layout_get(server->output_layout, layer->output))) {
		return false;
	}
	wlr_seat_keyboard_notify_clear_focus(server->seat);
	return true;
}

static void layer_commit(struct wl_listener *listener, void *data) {
	(void)data;
	struct mainline_layer *layer = wl_container_of(listener, layer, commit);
	bool rotated = mobile_rotation_layer_commit(layer, false);
	scene_glass_layer(layer);
	if (rotated || layer->surface->initial_commit || layer->surface->current.committed) {
		arrange_all(layer->server);
	}
	if (layer->surface->surface->mapped &&
			((rotated && !layer->server->seat->keyboard_state.focused_surface) ||
			(layer->surface->current.committed & WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY))) {
		if (layer->surface->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
			focus_layer(layer);
		} else if (layer->server->seat->keyboard_state.focused_surface == layer->surface->surface) {
			focus_next(layer->server);
		}
	}
}

static bool desktop_shell_popup(const struct wlr_layer_surface_v1 *surface) {
	return surface->current.layer == ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY &&
		surface->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE &&
		strncmp(surface->namespace, "mainline-", 9) == 0 &&
		client_is_shell_program(wl_resource_get_client(surface->resource), "mainline-shell");
}

static void layer_map(struct wl_listener *listener, void *data) {
	(void)data;
	struct mainline_layer *layer = wl_container_of(listener, layer, map);
	scene_glass_layer(layer);
	if (!layer->server->mobile && desktop_shell_popup(layer->surface)) {
		struct mainline_layer *other, *tmp;
		wl_list_for_each_safe(other, tmp, &layer->server->layers, link) {
			if (other != layer && other->surface->surface->mapped && desktop_shell_popup(other->surface)) {
				wlr_layer_surface_v1_destroy(other->surface);
			}
		}
	}
	arrange_all(layer->server);
	if (layer->surface->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
		focus_layer(layer);
	}
}

static void layer_unmap(struct wl_listener *listener, void *data) {
	(void)data;
	struct mainline_layer *layer = wl_container_of(listener, layer, unmap);
	mobile_rotation_layer_commit(layer, true);
	scene_glass_remove(&layer->glass);
	struct mainline_server *server = layer->server;
	arrange_all(server);
	if (server->seat->keyboard_state.focused_surface == layer->surface->surface) {
		wlr_seat_keyboard_notify_clear_focus(server->seat);
		focus_next(server);
	}
}

static void layer_destroy(struct wl_listener *listener, void *data) {
	(void)data;
	struct mainline_layer *layer = wl_container_of(listener, layer, destroy);
	mobile_rotation_layer_commit(layer, true);
	scene_glass_remove(&layer->glass);
	wl_list_remove(&layer->commit.link);
	wl_list_remove(&layer->map.link);
	wl_list_remove(&layer->unmap.link);
	wl_list_remove(&layer->destroy.link);
	wl_list_remove(&layer->link);
	free(layer);
}

static void create_layer(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, new_layer_surface);
	struct wlr_layer_surface_v1 *surface = data;
	if (!surface->output) {
		surface->output = wlr_output_layout_output_at(server->output_layout, server->cursor->x, server->cursor->y);
		if (!surface->output && !wl_list_empty(&server->outputs)) {
			struct mainline_output *first = wl_container_of(server->outputs.next, first, link);
			surface->output = first->wlr_output;
		}
	}
	if (!find_output(server, surface->output)) {
		wlr_layer_surface_v1_destroy(surface);
		return;
	}
	struct mainline_layer *layer = calloc(1, sizeof(*layer));
	if (!layer) {
		wl_resource_post_no_memory(surface->resource);
		return;
	}
	layer->server = server;
	layer->surface = surface;
	layer->scene = wlr_scene_layer_surface_v1_create(server->layer_tree[surface->pending.layer], surface);
	if (!layer->scene) {
		free(layer);
		wl_resource_post_no_memory(surface->resource);
		return;
	}
	surface->data = layer;
	wl_list_insert(server->layers.prev, &layer->link);
	layer->commit.notify = layer_commit;
	wl_signal_add(&surface->surface->events.commit, &layer->commit);
	layer->map.notify = layer_map;
	wl_signal_add(&surface->surface->events.map, &layer->map);
	layer->unmap.notify = layer_unmap;
	wl_signal_add(&surface->surface->events.unmap, &layer->unmap);
	layer->destroy.notify = layer_destroy;
	wl_signal_add(&surface->events.destroy, &layer->destroy);
	if (surface->initialized) {
		arrange_all(server);
	}
}

static void output_frame(struct wl_listener *listener, void *data) {

	struct mainline_output *output = wl_container_of(listener, output, frame);
	struct wlr_scene *scene = output->server->scene;

	struct wlr_scene_output *scene_output = wlr_scene_get_scene_output(
		scene, output->wlr_output);
	if (scene_output == NULL || !output->wlr_output->enabled) {
		return;
	}

	if (output->server->locked && !output->lock_presented) {
		output->lock_commit = output->wlr_output->commit_seq + 1;
	}
	window_transitions_prepare_frame(output->server);
	struct window_geometry_frame geometry = {.count = 0};
	window_geometry_prepare(output->server, output, &geometry, true);
	bool committed = scene_glass_commit(output, scene_output);
	mainline_idle_update_inhibition(output->server);

	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	wlr_scene_output_send_frame_done(scene_output, &now);
	/* The retained buffer can occlude the surface that must commit its replacement. */
	if (output->rotation_source) {
		wlr_surface_send_frame_done(output->rotation_source, &now);
	}
	if (committed) {
		overview_frame_done(output, &now);
	}
	window_geometry_restore(&geometry, 0);
	if (committed && window_geometry_frame_committed(output)) {
		process_cursor_motion(output->server, (uint32_t)window_motion_clock());
		wlr_seat_pointer_notify_frame(output->server->seat);
	} else if (!committed) {
		window_geometry_restore_captions(output);
	}
	window_light_sample(output->server);
}

static void output_present(struct wl_listener *listener, void *data) {
	struct mainline_output *output = wl_container_of(listener, output, present);
	const struct wlr_output_event_present *event = data;
	if (output->server->trace_rotation && event->presented) {
		fprintf(stderr, "rotation present output=%s commit=%u at=%lld.%09ld\n",
			output->wlr_output->name, event->commit_seq, (long long)event->when.tv_sec, event->when.tv_nsec);
	}
	if (output->server->locked && !output->lock_presented && event->presented && event->commit_seq == output->lock_commit) {
		output->lock_presented = true;
		finish_lock_if_presented(output->server);
	}
}

static void publish_layout(void *data) {
	struct mainline_server *server = data;
	server->layout_update = NULL;
	arrange_all(server);
	if (restore_parked_windows(server)) {
		arrange_all(server);
	}
	struct wlr_output_configuration_v1 *config = wlr_output_configuration_v1_create();
	if (!config) {
		return;
	}
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		struct wlr_output_configuration_head_v1 *head = wlr_output_configuration_head_v1_create(config, output->wlr_output);
		if (!head) {
			wlr_output_configuration_v1_destroy(config);
			return;
		}
		struct wlr_output_layout_output *item = wlr_output_layout_get(server->output_layout, output->wlr_output);
		if (item) {
			head->state.x = item->x;
			head->state.y = item->y;
		}
	}
	wlr_output_manager_v1_set_configuration(server->output_manager, config);
	desktop_changed(server);
}

static void queue_layout(struct mainline_server *server) {
	if (!server->layout_update) {
		server->layout_update = wl_event_loop_add_idle(wl_display_get_event_loop(server->wl_display), publish_layout, server);
	}
}

static void output_drm_change(struct wl_listener *listener, void *data) {
	struct mainline_output *output = wl_container_of(listener, output, drm_change);
	const struct wlr_device_change_event *event = data;
	if (event->type != WLR_DEVICE_HOTPLUG || !output->server->session->active) {
		return;
	}
	struct wlr_output *handle = output->wlr_output;
	uint32_t id = wlr_drm_connector_get_id(handle);
	if (event->hotplug.connector_id && event->hotplug.connector_id != id) {
		return;
	}
	drmModeConnector *connector = drmModeGetConnectorCurrent(wlr_backend_get_drm_fd(handle->backend), id);
	if (!connector) {
		return;
	}
	bool added = false;
	if (connector->connection == DRM_MODE_CONNECTED) {
		for (int i = 0; i < connector->count_modes; ++i) {
			drmModeModeInfo info = connector->modes[i];
			if (!(info.type & DRM_MODE_TYPE_PREFERRED) || (info.flags & DRM_MODE_FLAG_INTERLACE)) {
				continue;
			}
			bool known = false;
			struct wlr_output_mode *mode;
			wl_list_for_each(mode, &handle->modes, link) {
				drmModeModeInfo existing = *wlr_drm_mode_get_info(mode);
				existing.type = info.type;
				if (memcmp(&existing, &info, sizeof(info)) == 0) {
					known = true;
					break;
				}
			}
			if (!known) {
				/* wlroots 0.20 loads the list on connect. Publish the exact
				 * kernel timing when the preferred mode changes in place. */
				info.type = DRM_MODE_TYPE_USERDEF;
				added |= wlr_drm_connector_add_mode(handle, &info) != NULL;
			}
		}
	}
	drmModeFreeConnector(connector);
	if (added) {
		/* Complete the output-manager batch even when only the mode list changed. */
		output->server->output_manager->current_configuration_dirty = true;
		queue_layout(output->server);
	}
}

static void watch_output_drm(struct mainline_output *output) {
	wl_list_init(&output->drm_change.link);
	struct wlr_session *session = output->server->session;
	struct wlr_output *handle = output->wlr_output;
	if (!session || output->server->mobile || !wlr_output_is_drm(handle)) {
		return;
	}
	int fd = wlr_backend_get_drm_fd(handle->backend);
	struct wlr_device *device;
	wl_list_for_each(device, &session->devices, link) {
		if (device->fd == fd) {
			output->drm_change.notify = output_drm_change;
			wl_signal_add(&device->events.change, &output->drm_change);
			return;
		}
	}
}

static void update_outputs(struct mainline_server *server, struct wlr_output_configuration_v1 *config, bool apply) {
	if (server->locked) {
		wlr_output_configuration_v1_send_failed(config);
		wlr_output_configuration_v1_destroy(config);
		return;
	}
	size_t count = 0;
	struct wlr_backend_output_state *states = wlr_output_configuration_v1_build_state(config, &count);
	/* KMS must test with framebuffers sized for the requested modes. */
	struct wlr_output_swapchain_manager swapchains;
	wlr_output_swapchain_manager_init(&swapchains, server->backend);
	bool ok = states && count && wlr_output_swapchain_manager_prepare(&swapchains, states, count);
	if (apply && ok) {
		for (size_t i = 0; i < count && ok; ++i) {
			struct wlr_backend_output_state *state = &states[i];
			struct mainline_output *output = find_output(server, state->output);
			if (output) {
				mobile_rotation_start(output, &state->base);
			}
			if (!state->base.enabled) {
				continue;
			}
			struct wlr_scene_output *scene = wlr_scene_get_scene_output(server->scene, state->output);
			struct wlr_scene_output_state_options options = {
				.swapchain = wlr_output_swapchain_manager_get_swapchain(&swapchains, state->output),
			};
			ok = scene && options.swapchain && wlr_scene_output_build_state(scene, &state->base, &options);
		}
		ok = ok && wlr_backend_commit(server->backend, states, count);
		if (ok) {
			wlr_output_swapchain_manager_apply(&swapchains);
			struct wlr_output_configuration_head_v1 *item;
			wl_list_for_each(item, &config->heads, link) {
				struct wlr_output *output = item->state.output;
				if (item->state.enabled) {
					if (server->mobile) {
						mobile_rotation_cancel_touches(find_output(server, output));
					}
					bool fresh = wlr_output_layout_get(server->output_layout, output) == NULL;
					struct wlr_output_layout_output *entry = wlr_output_layout_add(server->output_layout, output, item->state.x, item->state.y);
					struct wlr_scene_output *scene = wlr_scene_get_scene_output(server->scene, output);
					if (fresh && entry && scene) {
						wlr_scene_output_layout_add_output(server->scene_layout, entry, scene);
					}
				} else {
					overview_output_removed(server, output);
					wlr_output_layout_remove(server->output_layout, output);
				}
			}
			struct mainline_toplevel *window;
			struct mainline_output *fallback = preferred_output(server);
			wl_list_for_each(window, &server->toplevels, link) {
				if (!window->output || !window->output->wlr_output->enabled) {
					evacuate_window(window, fallback);
				}
			}
			server->active_output = fallback;
			/* A client can take another keyboard event before layer-shell
			 * clients have processed the removed output and unmapped. */
			if (clear_lost_layer_keyboard(server, NULL) && fallback) {
				focus_next(server);
			}
			queue_layout(server);
		}
	}
	if (ok) {
		wlr_output_configuration_v1_send_succeeded(config);
	} else {
		if (apply) {
			struct mainline_output *output;
			wl_list_for_each(output, &server->outputs, link) {
				mobile_rotation_finish(output);
			}
			if (server->mobile) {
				queue_layout(server);
			}
		}
		wlr_output_configuration_v1_send_failed(config);
	}
	if (states) {
		for (size_t i = 0; i < count; i++) {
			wlr_output_state_finish(&states[i].base);
		}
		free(states);
	}
	wlr_output_swapchain_manager_finish(&swapchains);
	wlr_output_configuration_v1_destroy(config);
}

static void output_configuration_apply(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, output_apply);
	update_outputs(server, data, true);
}

static void output_configuration_test(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, output_test);
	update_outputs(server, data, false);
}

static void output_request_state(struct wl_listener *listener, void *data) {

	struct mainline_output *output = wl_container_of(listener, output, request_state);
	const struct wlr_output_event_request_state *event = data;
	mobile_rotation_finish(output);
	if (wlr_output_commit_state(output->wlr_output, event->state)) {
		if (!output->wlr_output->enabled) {
			overview_output_removed(output->server, output->wlr_output);
		}
		queue_layout(output->server);
	}
}

static void output_destroy(struct wl_listener *listener, void *data) {
	struct mainline_output *output = wl_container_of(listener, output, destroy);
	struct mainline_server *server = output->server;
	parent_idle_output(output, false);
	if (server->screenshot_output == output) cancel_screenshot(server);
	mobile_rotation_finish(output);
	overview_output_removed(server, output->wlr_output);
	/* wlroots releases output add-ons after this signal. Stop scene updates
	 * from entering the dying output as windows and layers are relocated. */
	wlr_scene_output_destroy(wlr_scene_get_scene_output(server->scene, output->wlr_output));
	window_geometry_output_removed(output);
	struct mainline_output *fallback = NULL, *candidate;
	wl_list_for_each(candidate, &server->outputs, link) {
		if (candidate != output && candidate->wlr_output->enabled &&
				(!fallback || candidate == server->active_output)) {
			fallback = candidate;
		}
	}
	if (server->active_output == output) {
		server->active_output = fallback;
	}
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (window->output == output) {
			evacuate_window(window, fallback);
		}
	}
	bool refocus = clear_lost_layer_keyboard(server, output->wlr_output);
	struct mainline_layer *layer, *next;
	wl_list_for_each_safe(layer, next, &output->server->layers, link) {
		if (layer->surface->output == output->wlr_output) {
			wlr_layer_surface_v1_destroy(layer->surface);
		}
	}

	wl_list_remove(&output->frame.link);
	wl_list_remove(&output->present.link);
	wl_list_remove(&output->screenshot_commit.link);
	wl_list_remove(&output->request_state.link);
	wl_list_remove(&output->drm_change.link);
	wl_list_remove(&output->destroy.link);
	wl_list_remove(&output->link);
	if (output->lock_background) {
		wlr_scene_node_destroy(&output->lock_background->node);
	}
	workspace_finish_output(output);
	free(output);
	if (refocus && fallback) {
		focus_next(server);
	}
	finish_lock_if_presented(server);
	queue_layout(server);
}

static int initial_output_scale(struct mainline_server *server, struct wlr_output *output,
		const struct wlr_output_mode *mode) {
	if (server->mobile_scale) {
		return server->mobile_scale;
	}
	if (!server->mobile || !mode || !wlr_output_is_drm(output)) {
		return 0;
	}
	int fd = wlr_backend_get_drm_fd(output->backend);
	drmModeConnector *connector = drmModeGetConnectorCurrent(fd, wlr_drm_connector_get_id(output));
	if (!connector) {
		return 0;
	}
	uint32_t mm_width = connector->mmWidth;
	uint32_t mm_height = connector->mmHeight;
	if (output->phys_width > 0 && output->phys_height > 0) {
		mm_width = output->phys_width;
		mm_height = output->phys_height;
	}
	int scale = mobile_panel_scale(connector->connector_type, mode->width, mode->height, mm_width, mm_height);
	drmModeFreeConnector(connector);
	if (scale) {
		wlr_log(WLR_INFO, "Mobile panel %s %dx%d px, %ux%u mm: initial scale %d",
			output->name, mode->width, mode->height, mm_width, mm_height, scale);
	}
	return scale;
}

static void server_new_output(struct wl_listener *listener, void *data) {

	struct mainline_server *server =
		wl_container_of(listener, server, new_output);
	struct wlr_output *wlr_output = data;

	wlr_output_init_render(wlr_output, server->allocator, server->renderer);

	struct wlr_output_state state;
	wlr_output_state_init(&state);
	wlr_output_state_set_enabled(&state, true);
	/* A connector can be recreated while the session is locked. The first
	 * configuration of the replacement must already use the mobile scale. */
	struct wlr_output_mode *mode = wlr_output_preferred_mode(wlr_output);
	int scale = initial_output_scale(server, wlr_output, mode);
	if (scale) {
		wlr_output_state_set_scale(&state, scale);
	}
	if (mode != NULL) {
		wlr_output_state_set_mode(&state, mode);
	}
	/* The Android preview runs inside a size-constrained parent Wayland window. */
	const char *parent_size = getenv("MAINLINE_SHELL_MOBILE_PARENT_SIZE");
	if (server->mobile && parent_size && wlr_output_is_wl(wlr_output)) {
		int width, height;
		char trailing;
		if (sscanf(parent_size, "%5dx%5d%c", &width, &height, &trailing) == 2 &&
			width > 0 && width <= 8192 && height > 0 && height <= 8192 &&
			width * height <= 16 * 1024 * 1024) {
			wlr_output_state_set_custom_mode(&state, width, height, 0);
		}
	}

	bool enabled = wlr_output_commit_state(wlr_output, &state);
	wlr_output_state_finish(&state);
	if (!enabled) {
		wlr_log(WLR_ERROR, "Could not enable %s", wlr_output->name);
		return;
	}

	struct mainline_output *output = calloc(1, sizeof(*output));
	output->wlr_output = wlr_output;
	output->server = server;
	workspace_init_output(output);

	output->frame.notify = output_frame;
	wl_signal_add(&wlr_output->events.frame, &output->frame);
	output->present.notify = output_present;
	wl_signal_add(&wlr_output->events.present, &output->present);
	output->screenshot_commit.notify = screenshot_commit;
	wl_signal_add(&wlr_output->events.commit, &output->screenshot_commit);

	output->request_state.notify = output_request_state;
	wl_signal_add(&wlr_output->events.request_state, &output->request_state);

	output->destroy.notify = output_destroy;
	wl_signal_add(&wlr_output->events.destroy, &output->destroy);
	watch_output_drm(output);

	wl_list_insert(&server->outputs, &output->link);
	parent_idle_attach(output);

	struct wlr_output_layout_output *l_output = wlr_output_layout_add_auto(server->output_layout,
		wlr_output);
	struct wlr_scene_output *scene_output = wlr_scene_output_create(server->scene, wlr_output);
	wlr_scene_output_layout_add_output(server->scene_layout, l_output, scene_output);
	arrange_lock(output);
	queue_layout(server);
}

static void focus_next(struct mainline_server *server) {
	if (server->locked) {
		return;
	}
	/* Keep the keyboard in mapped exclusive panels while their window actions run. */
	struct wlr_surface *focused = server->seat->keyboard_state.focused_surface;
	struct wlr_layer_surface_v1 *layer = focused ? wlr_layer_surface_v1_try_from_wlr_surface(focused) : NULL;
	if (layer && focused->mapped &&
			layer->current.keyboard_interactive == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE) {
		return;
	}
	struct mainline_output *output = preferred_output(server);
	if (workspace_available(output)) {
		workspace_focus_output(output);
		return;
	}
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (!window->minimized) {
			focus_toplevel(window);
			return;
		}
	}
	wlr_seat_keyboard_notify_clear_focus(server->seat);
}

static void set_window_minimized(struct mainline_toplevel *toplevel, bool minimized) {
	bool transition = !toplevel->server->mobile && toplevel->minimized != minimized;
	if (minimized) {
		window_decoration_cancel(toplevel);
		if (toplevel->server->grabbed_toplevel == toplevel) {
			reset_cursor_mode(toplevel->server);
		}
	}
	if (transition && minimized) {
		window_animate_dock(toplevel, false);
		window_geometry_stop(toplevel);
	}
	toplevel->minimized = minimized;
#ifdef MAINLINE_HAS_XWAYLAND
	if (toplevel->x11) {
		wlr_xwayland_surface_set_minimized(toplevel->x11, minimized);
	}
#endif
	wlr_scene_node_set_enabled(&toplevel->scene_tree->node, !minimized);
	if (transition && !minimized) {
		window_animate_dock(toplevel, true);
	}
	if (toplevel->foreign) {
		wlr_foreign_toplevel_handle_v1_set_minimized(toplevel->foreign, minimized);
	}
	if (minimized && toplevel->server->focused == toplevel) {
		window_set_activated(toplevel, false);
		if (toplevel->foreign) {
			wlr_foreign_toplevel_handle_v1_set_activated(toplevel->foreign, false);
		}
		toplevel->server->focused = NULL;
		focus_next(toplevel->server);
	}
	if (minimized && toplevel->transition && toplevel->transition->dock) {
		/* The next focused window may already cover the original bounds.
		 * Keep the retiring picture visible above the workspace until it reaches the dock. */
		wlr_scene_node_raise_to_top(&toplevel->transition->tree->node);
	}
	arrange_all(toplevel->server);
	desktop_changed(toplevel->server);
}

static bool apply_window_state(struct mainline_toplevel *toplevel, bool maximized, bool fullscreen,
		enum window_snap snap, struct mainline_output *output) {
	if (!window_initialized(toplevel)) {
		return false;
	}
	struct wlr_box geometry = window_geometry(toplevel);
	struct wlr_scene_node *node = &toplevel->scene_tree->node;
	bool was_placed = window_is_placed(toplevel);
	bool was_snapped = toplevel->snap != WINDOW_FLOATING;
	bool placed = maximized || fullscreen || snap;
	if (!was_placed && placed) {
		if (!toplevel->restore_pending) {
			toplevel->restored = (struct wlr_box){node->x, node->y, geometry.width, geometry.height};
		}
		toplevel->restore_pending = false;
	}
	if (output) {
		assign_output(toplevel, output);
	}
	window_decoration_cancel(toplevel);
	if (placed && toplevel->server->grabbed_toplevel == toplevel) {
		reset_cursor_mode(toplevel->server);
	}
	toplevel->maximized = maximized;
	toplevel->fullscreen = fullscreen;
	toplevel->snap = snap;
	if (fullscreen) {
		window_transition_finish(toplevel->transition);
		window_geometry_stop(toplevel);
	}
	window_apply_state(toplevel);
	if (toplevel->xdg_toplevel && (was_snapped || snap)) {
		uint32_t edges = snap && !maximized && !fullscreen ?
			WLR_EDGE_TOP | WLR_EDGE_BOTTOM | WLR_EDGE_LEFT | WLR_EDGE_RIGHT : 0;
		wlr_xdg_toplevel_set_tiled(toplevel->xdg_toplevel, edges);
	}
	if (toplevel->foreign) {
		wlr_foreign_toplevel_handle_v1_set_maximized(toplevel->foreign, maximized);
		wlr_foreign_toplevel_handle_v1_set_fullscreen(toplevel->foreign, fullscreen);
	}
	workspace_place_window(toplevel);
	if (was_placed && !placed) {
		struct wlr_box restore = toplevel->restored;
		if (toplevel->output) {
			const struct wlr_box *area = &toplevel->output->usable;
			if (area->width > 0 && restore.width > area->width) {
				restore.width = area->width;
			}
			int available = area->height - window_decoration_height(toplevel);
			if (available > 0 && restore.height > available) {
				restore.height = available;
			}
			relocate_window_box(toplevel, &restore, area, area);
		}
		uint32_t serial = window_set_size(toplevel, restore.width, restore.height);
		if (toplevel->xdg_toplevel) {
			/* Keep the expanded buffer on its output until the floating
			 * configure commits. Moving it sooner can enter a differently scaled output. */
			toplevel->restored = restore;
			toplevel->pending_geometry = restore;
			toplevel->restore_serial = serial;
			toplevel->restore_pending = true;
		} else {
			window_set_position(toplevel, restore.x, restore.y);
		}
	}
	return true;
}

static void window_state(struct mainline_toplevel *window, bool maximized, bool fullscreen,
		struct mainline_output *output) {
	bool animate = !window->server->mobile && !fullscreen && !window->fullscreen &&
		window->maximized != maximized && (!output || output == window->output);
	struct wlr_box from = animate ? window_geometry_shown(window) : (struct wlr_box){0};
	if (apply_window_state(window, maximized, fullscreen, window->snap, output)) {
		arrange_all(window->server);
		if (animate) {
			window_geometry_begin(window, from, false);
		}
		desktop_changed(window->server);
	}
}

static bool snap_window(struct mainline_toplevel *window, enum window_snap snap) {
	if (!window || window->server->mobile || !workspace_window_visible(window) ||
			(!snap && !window->snap)) {
		return false;
	}
	if (snap) {
		const struct wlr_box area = snap_area(window->output, snap);
		if (!fits_snap_area(window, &area)) {
			return false;
		}
	}
	if (window->snap != snap || window->maximized || window->fullscreen) {
		bool animate = !window->fullscreen;
		struct wlr_box from = window_geometry_shown(window);
		clear_parked_window(window);
		apply_window_state(window, false, false, snap, NULL);
		arrange_all(window->server);
		if (animate) {
			window_geometry_begin(window, from, false);
		}
		desktop_changed(window->server);
	}
	return true;
}

static void foreign_activate(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, foreign_activate);
	struct wlr_foreign_toplevel_handle_v1_activated_event *event = data;
	if (event->seat == window->server->seat) {
		focus_toplevel(window);
	}
}

static void foreign_minimize(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, foreign_minimize);
	struct wlr_foreign_toplevel_handle_v1_minimized_event *event = data;
	if (!window->server->locked) {
		set_window_minimized(window, event->minimized);
	}
}

static void foreign_maximize(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, foreign_maximize);
	struct wlr_foreign_toplevel_handle_v1_maximized_event *event = data;
	if (!window->server->locked) {
		window_state(window, event->maximized, window->fullscreen, NULL);
	}
}

static void foreign_fullscreen(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, foreign_fullscreen);
	struct wlr_foreign_toplevel_handle_v1_fullscreen_event *event = data;
	if (!window->server->locked) {
		window_state(window, window->maximized, event->fullscreen, find_output(window->server, event->output));
	}
}

static void foreign_close(struct wl_listener *listener, void *data) {
	(void)data;
	struct mainline_toplevel *window = wl_container_of(listener, window, foreign_close);
	if (!window->server->locked) {
		request_window_close(window);
	}
}

static void toplevel_title_changed(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, set_title);
	window_decoration_draw(window, true);
	if (window->foreign) {
		wlr_foreign_toplevel_handle_v1_set_title(window->foreign, window_title(window));
	}
	desktop_changed(window->server);
}

static void toplevel_app_id_changed(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, set_app_id);
	scene_glass_window(window);
	if (window->foreign) {
		wlr_foreign_toplevel_handle_v1_set_app_id(window->foreign, window_app_id(window));
	}
	desktop_changed(window->server);
}

static void export_window(struct mainline_toplevel *window) {
	window->foreign = wlr_foreign_toplevel_handle_v1_create(window->server->foreign);
	if (!window->foreign) {
		return;
	}
	struct wlr_foreign_toplevel_handle_v1 *handle = window->foreign;
	toplevel_title_changed(&window->set_title, NULL);
	toplevel_app_id_changed(&window->set_app_id, NULL);
	if (window->output) {
		wlr_foreign_toplevel_handle_v1_output_enter(handle, window->output->wlr_output);
	}
	window->foreign_activate.notify = foreign_activate;
	wl_signal_add(&handle->events.request_activate, &window->foreign_activate);
	window->foreign_minimize.notify = foreign_minimize;
	wl_signal_add(&handle->events.request_minimize, &window->foreign_minimize);
	window->foreign_maximize.notify = foreign_maximize;
	wl_signal_add(&handle->events.request_maximize, &window->foreign_maximize);
	window->foreign_fullscreen.notify = foreign_fullscreen;
	wl_signal_add(&handle->events.request_fullscreen, &window->foreign_fullscreen);
	window->foreign_close.notify = foreign_close;
	wl_signal_add(&handle->events.request_close, &window->foreign_close);
}

static void map_toplevel(struct mainline_toplevel *toplevel, struct mainline_output *output,
		bool maximize, bool fullscreen) {
	if (!output) {
		output = preferred_output(toplevel->server);
	}
	assign_output(toplevel, output);
	center_window(toplevel);
	wl_list_insert(&toplevel->server->toplevels, &toplevel->link);
	export_window(toplevel);
	if (fullscreen || maximize) {
		window_state(toplevel, maximize, fullscreen, output);
	}
	focus_toplevel(toplevel);
	if (!toplevel->server->mobile && !toplevel->transition) {
		window_animate_map(toplevel);
	}
}

static void xdg_toplevel_map(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *toplevel = wl_container_of(listener, toplevel, map);
	window_decoration_sync_mode(toplevel);
	const struct wlr_xdg_toplevel_requested *requested = &toplevel->xdg_toplevel->requested;
	bool maximize = requested->maximized || (toplevel->server->mobile && !toplevel->xdg_toplevel->parent);
	map_toplevel(toplevel, find_output(toplevel->server, requested->fullscreen_output), maximize, requested->fullscreen);
	scene_glass_window(toplevel);
}

static void unmap_toplevel(struct mainline_toplevel *toplevel) {
	overview_drop_window(toplevel);
	scene_glass_remove(&toplevel->glass);
	window_transition_unmap(toplevel);
	window_geometry_stop(toplevel);
	toplevel->restore_pending = false;
	toplevel->snap = WINDOW_FLOATING;
	window_decoration_cancel(toplevel);
	window_decoration_draw(toplevel, false);

	if (toplevel == toplevel->server->grabbed_toplevel) {
		reset_cursor_mode(toplevel->server);
	}

	wl_list_remove(&toplevel->link);
	window_dock_anchor_clear(toplevel);
	if (toplevel->foreign) {
		wl_list_remove(&toplevel->foreign_activate.link);
		wl_list_remove(&toplevel->foreign_minimize.link);
		wl_list_remove(&toplevel->foreign_maximize.link);
		wl_list_remove(&toplevel->foreign_fullscreen.link);
		wl_list_remove(&toplevel->foreign_close.link);
		wlr_foreign_toplevel_handle_v1_destroy(toplevel->foreign);
		toplevel->foreign = NULL;
	}
	assign_output(toplevel, NULL);
	if (toplevel->server->focused == toplevel) {
		toplevel->server->focused = NULL;
		focus_next(toplevel->server);
	}
	arrange_all(toplevel->server);
	desktop_changed(toplevel->server);
}

static void toplevel_unmapped(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *toplevel = wl_container_of(listener, toplevel, unmap);
	unmap_toplevel(toplevel);
}

static void xdg_toplevel_commit(struct wl_listener *listener, void *data) {

	struct mainline_toplevel *toplevel = wl_container_of(listener, toplevel, commit);
	struct wlr_box geometry = window_geometry(toplevel);
	bool resized = toplevel->committed_width > 0 && toplevel->committed_height > 0 &&
		(geometry.width != toplevel->committed_width || geometry.height != toplevel->committed_height);
	int previous_width = toplevel->committed_width, previous_height = toplevel->committed_height;
	toplevel->committed_width = geometry.width;
	toplevel->committed_height = geometry.height;

	uint32_t serial = toplevel->xdg_toplevel->base->current.configure_serial;
	bool acked_configure = serial != toplevel->commit_serial;
	toplevel->commit_serial = serial;
	if (toplevel->restore_pending && (uint32_t)(serial - toplevel->restore_serial) <= INT32_MAX) {
		toplevel->restore_pending = false;
		window_set_position(toplevel, toplevel->pending_geometry.x, toplevel->pending_geometry.y);
		desktop_changed(toplevel->server);
		/* The restored size is the client's again: later configures (focus, activation)
		 * must not keep sending the size of the restore. A newer layout keeps its size. */
		if (!toplevel->maximized && !toplevel->fullscreen && !toplevel->snap) {
			wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel, 0, 0);
		}
	}
	bool decoration_changed = window_decoration_sync_mode(toplevel);
	if (decoration_changed) {
		window_decoration_cancel(toplevel);
	}
	/* Toolkits can round a floating window to a different size after a
	 * scale change. Apply the workarea to the committed geometry as well. */
	if ((decoration_changed || (resized && !toplevel->server->mobile)) &&
			toplevel->output && !window_is_placed(toplevel) && !toplevel->restore_pending &&
			toplevel != toplevel->server->grabbed_toplevel) {
		const struct wlr_box *area = &toplevel->output->usable;
		struct wlr_scene_node *node = &toplevel->scene_tree->node;
		geometry.x = node->x;
		geometry.y = node->y;
		/* A Mainline window that resizes itself (Settings growing with its page) keeps its
		 * centre, so it grows and shrinks evenly instead of from its top-left corner. */
		const char *app_id = toplevel->xdg_toplevel->app_id;
		if (resized && !decoration_changed && !acked_configure && toplevel->xdg_toplevel->current.width == 0 &&
				toplevel->xdg_toplevel->current.height == 0 && app_id &&
				strncmp(app_id, "org.dodaskot.MainlineShell", 26) == 0) {
			geometry.x += (previous_width - geometry.width) / 2;
			geometry.y += (previous_height - geometry.height) / 2;
		}
		relocate_window_box(toplevel, &geometry, area, area);
		if (geometry.x != node->x || geometry.y != node->y) {
			window_set_position(toplevel, geometry.x, geometry.y);
			desktop_changed(toplevel->server);
		}
	}
	if (decoration_changed) {
		update_window_layout(toplevel);
	} else if (toplevel->snap && !toplevel->maximized && !toplevel->fullscreen && toplevel->output) {
		/* Content commits only affect placement when the client outgrows its half. */
		struct wlr_box area = snap_area(toplevel->output, toplevel->snap);
		if (!fits_snap_area(toplevel, &area)) {
			update_window_layout(toplevel);
		}
	}
	window_decoration_draw(toplevel, false);
	window_geometry_commit(toplevel, serial);
	if (toplevel->glass.marker) {
		scene_glass_window(toplevel);
	}
	if (toplevel->xdg_toplevel->base->initial_commit) {
		window_decoration_configure(toplevel);
		struct mainline_output *output = preferred_output(toplevel->server);
		if (!toplevel->server->mobile && output && output->usable.width > 0) {
			int height = output->usable.height - window_decoration_configure_height(toplevel);
			if (height > 0) {
				wlr_xdg_toplevel_set_bounds(toplevel->xdg_toplevel, output->usable.width, height);
			}
		}
		wlr_xdg_toplevel_set_size(toplevel->xdg_toplevel, 0, 0);
	}
}

static void xdg_toplevel_destroy(struct wl_listener *listener, void *data) {

	struct mainline_toplevel *toplevel = wl_container_of(listener, toplevel, destroy);
	scene_glass_remove(&toplevel->glass);
	window_geometry_stop(toplevel);
	window_transition_finish(toplevel->transition);
	window_transition_finish(toplevel->closing);
	window_decoration_cancel(toplevel);
	window_decoration_protocol_detach(toplevel);
	if (toplevel->caption) {
		wlr_scene_node_destroy(&toplevel->caption->node);
	}
	toplevel->scene_tree->node.data = NULL;

	wl_list_remove(&toplevel->map.link);
	wl_list_remove(&toplevel->unmap.link);
	wl_list_remove(&toplevel->commit.link);
	wl_list_remove(&toplevel->destroy.link);
	wl_list_remove(&toplevel->request_move.link);
	wl_list_remove(&toplevel->request_menu.link);
	wl_list_remove(&toplevel->request_resize.link);
	wl_list_remove(&toplevel->request_maximize.link);
	wl_list_remove(&toplevel->request_fullscreen.link);
	wl_list_remove(&toplevel->request_minimize.link);
	wl_list_remove(&toplevel->set_title.link);
	wl_list_remove(&toplevel->set_app_id.link);

	clear_parked_window(toplevel);
	free(toplevel);
}

static void begin_interactive(struct mainline_toplevel *toplevel,
		enum mainline_cursor_mode mode, uint32_t edges) {

	struct mainline_server *server = toplevel->server;
	if (server->locked) {
		return;
	}
	if (toplevel->snap && mode == MAINLINE_CURSOR_RESIZE) {
		return;
	}
	struct window_geometry_motion *motion = toplevel->geometry_motion;
	struct wlr_box drawn = {0};
	if (motion && motion->transfer && !window_is_placed(toplevel)) {
		struct mainline_output *under = window_geometry_output_at(server, server->cursor->x, server->cursor->y);
		const struct window_geometry_view *view = window_geometry_view(motion, under);
		if (view) {
			drawn = view->shown;
		}
	}
	window_geometry_stop(toplevel);
	if (drawn.width > 0) {
		/* Start a direct drag where the user picked up the moving window. */
		window_set_position(toplevel, drawn.x, drawn.y);
	}

	server->grabbed_toplevel = toplevel;
	toplevel->restore_pending = false;
	server->cursor_mode = mode;

	if (mode == MAINLINE_CURSOR_MOVE) {
		server->grab_x = server->cursor->x - toplevel->scene_tree->node.x;
		server->grab_y = server->cursor->y - toplevel->scene_tree->node.y;
	} else {
		struct wlr_box geometry = window_geometry(toplevel);

		double border_x = (toplevel->scene_tree->node.x + geometry.x) +
			((edges & WLR_EDGE_RIGHT) ? geometry.width : 0);
		double border_y = (toplevel->scene_tree->node.y + geometry.y) +
			((edges & WLR_EDGE_BOTTOM) ? geometry.height : 0);
		server->grab_x = server->cursor->x - border_x;
		server->grab_y = server->cursor->y - border_y;

		server->grab_geobox = geometry;
		server->grab_geobox.x += toplevel->scene_tree->node.x;
		server->grab_geobox.y += toplevel->scene_tree->node.y;

		server->resize_edges = edges;
		if (toplevel->xdg_toplevel) {
			wlr_xdg_toplevel_set_resizing(toplevel->xdg_toplevel, true);
		}
	}
}

static void xdg_toplevel_request_move(
		struct wl_listener *listener, void *data) {

	struct mainline_toplevel *toplevel = wl_container_of(listener, toplevel, request_move);
	struct wlr_xdg_toplevel_move_event *event = data;
	if (!toplevel->fullscreen && !toplevel->maximized && wlr_seat_validate_pointer_grab_serial(
			toplevel->server->seat, toplevel->xdg_toplevel->base->surface, event->serial)) {
		begin_interactive(toplevel, MAINLINE_CURSOR_MOVE, 0);
	}
}

static void xdg_toplevel_request_menu(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, request_menu);
	struct wlr_xdg_toplevel_show_window_menu_event *event = data;
	struct wlr_seat *seat = window->server->seat;
	struct wlr_surface *focused = seat->pointer_state.focused_surface;
	if (!event->seat || event->seat->seat != seat || !focused ||
			wlr_surface_get_root_surface(focused) != window->xdg_toplevel->base->surface ||
			!wlr_seat_client_validate_event_serial(event->seat, event->serial)) {
		return;
	}
	int x, y;
	const struct wlr_surface_state *surface = &window->xdg_toplevel->base->surface->current;
	if (event->x < 0 || event->y < 0 || event->x >= surface->width || event->y >= surface->height) {
		return;
	}
	if (wlr_scene_node_coords(&window->scene_tree->node, &x, &y)) {
		const struct wlr_box *geometry = &window->xdg_toplevel->base->geometry;
		send_window_menu(window, x - geometry->x + event->x, y - geometry->y + event->y);
	}
}

static void xdg_toplevel_request_resize(
		struct wl_listener *listener, void *data) {

	struct wlr_xdg_toplevel_resize_event *event = data;
	struct mainline_toplevel *toplevel = wl_container_of(listener, toplevel, request_resize);
	if (event->edges && event->seat && event->seat->seat == toplevel->server->seat &&
			!window_is_placed(toplevel) && wlr_seat_validate_pointer_grab_serial(
			toplevel->server->seat, toplevel->xdg_toplevel->base->surface, event->serial)) {
		begin_interactive(toplevel, MAINLINE_CURSOR_RESIZE, event->edges);
	}
}

static void xdg_toplevel_request_maximize(
		struct wl_listener *listener, void *data) {

	struct mainline_toplevel *toplevel =
		wl_container_of(listener, toplevel, request_maximize);
	window_state(toplevel, toplevel->xdg_toplevel->requested.maximized, toplevel->fullscreen, NULL);
}

static void xdg_toplevel_request_fullscreen(
		struct wl_listener *listener, void *data) {

	struct mainline_toplevel *toplevel =
		wl_container_of(listener, toplevel, request_fullscreen);
	struct wlr_xdg_toplevel_requested *requested = &toplevel->xdg_toplevel->requested;
	window_state(toplevel, toplevel->maximized, requested->fullscreen, find_output(toplevel->server, requested->fullscreen_output));
}

static void xdg_toplevel_request_minimize(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *toplevel = wl_container_of(listener, toplevel, request_minimize);
	if (toplevel->xdg_toplevel->base->surface->mapped) {
		set_window_minimized(toplevel, true);
	}
}

static void server_new_xdg_toplevel(struct wl_listener *listener, void *data) {

	struct mainline_server *server = wl_container_of(listener, server, new_xdg_toplevel);
	struct wlr_xdg_toplevel *xdg_toplevel = data;

	struct mainline_toplevel *toplevel = calloc(1, sizeof(*toplevel));
	if (!toplevel) {
		wl_resource_post_no_memory(xdg_toplevel->resource);
		return;
	}
	toplevel->server = server;
	toplevel->id = ++server->next_window_id;
	toplevel->xdg_toplevel = xdg_toplevel;
	toplevel->surface = xdg_toplevel->base->surface;
	/* Capture the exiting client while its scene buffers are still visible. */
	toplevel->unmap.notify = toplevel_unmapped;
	wl_signal_add(&toplevel->surface->events.unmap, &toplevel->unmap);
	toplevel->scene_tree =
		wlr_scene_xdg_surface_create(server->app_tree, xdg_toplevel->base);
	if (!toplevel->scene_tree) {
		wl_list_remove(&toplevel->unmap.link);
		wl_resource_post_no_memory(xdg_toplevel->resource);
		free(toplevel);
		return;
	}
	toplevel->scene_tree->node.data = toplevel;
	xdg_toplevel->base->data = toplevel->scene_tree;

	toplevel->map.notify = xdg_toplevel_map;
	wl_signal_add(&xdg_toplevel->base->surface->events.map, &toplevel->map);
	toplevel->commit.notify = xdg_toplevel_commit;
	wl_signal_add(&xdg_toplevel->base->surface->events.commit, &toplevel->commit);

	toplevel->destroy.notify = xdg_toplevel_destroy;
	wl_signal_add(&xdg_toplevel->events.destroy, &toplevel->destroy);

	toplevel->request_move.notify = xdg_toplevel_request_move;
	wl_signal_add(&xdg_toplevel->events.request_move, &toplevel->request_move);
	toplevel->request_menu.notify = xdg_toplevel_request_menu;
	wl_signal_add(&xdg_toplevel->events.request_show_window_menu, &toplevel->request_menu);
	toplevel->request_resize.notify = xdg_toplevel_request_resize;
	wl_signal_add(&xdg_toplevel->events.request_resize, &toplevel->request_resize);
	toplevel->request_maximize.notify = xdg_toplevel_request_maximize;
	wl_signal_add(&xdg_toplevel->events.request_maximize, &toplevel->request_maximize);
	toplevel->request_fullscreen.notify = xdg_toplevel_request_fullscreen;
	wl_signal_add(&xdg_toplevel->events.request_fullscreen, &toplevel->request_fullscreen);
	toplevel->request_minimize.notify = xdg_toplevel_request_minimize;
	wl_signal_add(&xdg_toplevel->events.request_minimize, &toplevel->request_minimize);
	toplevel->set_title.notify = toplevel_title_changed;
	wl_signal_add(&xdg_toplevel->events.set_title, &toplevel->set_title);
	toplevel->set_app_id.notify = toplevel_app_id_changed;
	wl_signal_add(&xdg_toplevel->events.set_app_id, &toplevel->set_app_id);
}

/* Keep menus and tooltips on the output of the surface they belong to. Without it a
 * popup anchored near the bottom or right edge (the dock's menus and tooltips) opened
 * beyond the output. The box is in the root surface's space: a toplevel's window
 * geometry or a layer surface. */
static void popup_unconstrain(struct mainline_popup *popup) {
	struct wlr_xdg_popup *xdg_popup = popup->xdg_popup;
	struct wlr_surface *root = xdg_popup->parent;
	while (root) {
		struct wlr_xdg_surface *xdg = wlr_xdg_surface_try_from_wlr_surface(root);
		if (!xdg || xdg->role != WLR_XDG_SURFACE_ROLE_POPUP || !xdg->popup || !xdg->popup->parent) {
			break;
		}
		root = xdg->popup->parent;
	}
	if (!root) {
		return;
	}
	struct wlr_xdg_surface *xdg_root = wlr_xdg_surface_try_from_wlr_surface(root);
	struct wlr_layer_surface_v1 *layer_root = wlr_layer_surface_v1_try_from_wlr_surface(root);
	struct mainline_layer *layer = layer_root ? layer_root->data : NULL;
	struct wlr_scene_tree *tree = xdg_root ? xdg_root->data : layer ? layer->scene->tree : NULL;
	int lx, ly;
	if (!tree || !wlr_scene_node_coords(&tree->node, &lx, &ly)) {
		return;
	}
	int px = lx, py = ly;
	struct wlr_xdg_surface *xdg_parent = xdg_popup->parent ? wlr_xdg_surface_try_from_wlr_surface(xdg_popup->parent) : NULL;
	if (xdg_parent && xdg_parent->data) {
		wlr_scene_node_coords(&((struct wlr_scene_tree *)xdg_parent->data)->node, &px, &py);
	}
	struct wlr_output_layout *layout = popup->server->output_layout;
	struct wlr_output *output = wlr_output_layout_output_at(layout, px, py);
	if (!output && layer_root) {
		output = layer_root->output;
	}
	if (!output) {
		return;
	}
	struct wlr_box area;
	wlr_output_layout_get_box(layout, output, &area);
	struct wlr_box box = {area.x - lx, area.y - ly, area.width, area.height};
	wlr_xdg_popup_unconstrain_from_box(xdg_popup, &box);
}

static void xdg_popup_reposition(struct wl_listener *listener, void *data) {
	struct mainline_popup *popup = wl_container_of(listener, popup, reposition);
	popup_unconstrain(popup);
}

static void xdg_popup_commit(struct wl_listener *listener, void *data) {
	struct mainline_popup *popup = wl_container_of(listener, popup, commit);
	struct wlr_xdg_popup *xdg_popup = popup->xdg_popup;
	if (!xdg_popup->base->initial_commit) {
		return;
	}
	if (xdg_popup->base->data) {
		popup_unconstrain(popup);
		wlr_xdg_surface_schedule_configure(xdg_popup->base);
		return;
	}
	/* Layer-shell clients attach their parent after creating the XDG popup. */
	struct wlr_surface *surface = xdg_popup->parent;
	struct wlr_scene_tree *parent_tree = NULL;
	if (surface) {
		struct wlr_xdg_surface *parent = wlr_xdg_surface_try_from_wlr_surface(surface);
		struct wlr_layer_surface_v1 *layer_shell = wlr_layer_surface_v1_try_from_wlr_surface(surface);
		struct mainline_layer *layer = layer_shell ? layer_shell->data : NULL;
		parent_tree = parent ? parent->data : layer ? layer->scene->tree : NULL;
	}
	if (!parent_tree) {
		wlr_xdg_popup_destroy(xdg_popup);
		return;
	}
	xdg_popup->base->data = wlr_scene_xdg_surface_create(parent_tree, xdg_popup->base);
	if (!xdg_popup->base->data) {
		wl_resource_post_no_memory(xdg_popup->resource);
		return;
	}
	popup_unconstrain(popup);
	wlr_xdg_surface_schedule_configure(xdg_popup->base);
}

static void xdg_popup_destroy(struct wl_listener *listener, void *data) {

	struct mainline_popup *popup = wl_container_of(listener, popup, destroy);

	wl_list_remove(&popup->commit.link);
	wl_list_remove(&popup->reposition.link);
	wl_list_remove(&popup->destroy.link);

	free(popup);
}

static void server_new_xdg_popup(struct wl_listener *listener, void *data) {
	struct wlr_xdg_popup *xdg_popup = data;
	struct mainline_popup *popup = calloc(1, sizeof(*popup));
	if (!popup) {
		wl_resource_post_no_memory(xdg_popup->resource);
		return;
	}
	popup->xdg_popup = xdg_popup;
	popup->server = wl_container_of(listener, popup->server, new_xdg_popup);

	popup->commit.notify = xdg_popup_commit;
	wl_signal_add(&xdg_popup->base->surface->events.commit, &popup->commit);

	popup->reposition.notify = xdg_popup_reposition;
	wl_signal_add(&xdg_popup->events.reposition, &popup->reposition);
	popup->destroy.notify = xdg_popup_destroy;
	wl_signal_add(&xdg_popup->events.destroy, &popup->destroy);
}

#include "workspaces.h"
#include "xwayland-desktop.h"
#include "session-lock.h"
#include "desktop-protocol.h"
#include "bindings-input.h"

static void stop_compositor(struct mainline_server *server) {
	server->terminate_requested = true;
	wl_display_terminate(server->wl_display);
}

static int terminate_display(int sig, void *data) {
	(void)sig;
	stop_compositor(data);
	return 0;
}

static int child_exit(int sig, void *data) {
	(void)sig;
	struct mainline_server *server = data;
	pid_t exited;
	int status;
	while ((exited = waitpid(-1, &status, WNOHANG)) > 0) {
		if (exited == server->shell_pid) {
			server->shell_pid = 0;
			server->shell_status = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
			stop_compositor(server);
		} else if (exited == server->locker_pid) {
			server->locker_pid = 0;
				}
	}
	return 0;
}

int main(int argc, char *argv[]) {
	wlr_log_init(WLR_INFO, NULL);
	static const struct option options[] = {
		{"headless-test", no_argument, NULL, 't'},
		{"help", no_argument, NULL, 'h'},
		{0},
	};
	bool testing = false;
	int c;
	while ((c = getopt_long(argc, argv, "+th", options, NULL)) != -1) {
		if (c == 't') {
			testing = true;
		} else {
			printf("Usage: %s [--headless-test] [-- PROGRAM ARGUMENTS...]\n", argv[0]);
			return c == 'h' ? 0 : 2;
		}
	}
	if (geteuid() == 0) {
		fprintf(stderr, "Mainline's Wayland compositor must run as your desktop user.\n");
		return 2;
	}
	if (testing) {
		setenv("WLR_BACKENDS", "headless", true);
		setenv("WLR_RENDERER", "pixman", false);
	}

	struct mainline_server server = {0};
	server.testing = testing;
	server.restrict_capture = !testing || getenv("MAINLINE_TEST_RESTRICT_SCREENSHOT") != NULL;
	const char *profile = getenv("MAINLINE_SHELL_SESSION_PROFILE");
	server.mobile = profile && strcmp(profile, "mobile") == 0;
	const char *scale = getenv("MAINLINE_SHELL_MOBILE_SCALE");
	if (server.mobile && scale && *scale) {
		char *end;
		long value = strtol(scale, &end, 10);
		if (*end || value < 1 || value > 4) {
			fputs("MAINLINE_SHELL_MOBILE_SCALE must be an integer from 1 to 4.\n", stderr);
			return 2;
		}
		server.mobile_scale = (int)value;
	}
	const char *power = getenv("MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK");
	server.power_button_lock = server.mobile && power && strcmp(power, "1") == 0;
	server.trace_input = testing && getenv("MAINLINE_TRACE_INPUT") != NULL;
	server.trace_rotation = testing && server.mobile && getenv("MAINLINE_TEST_ROTATION_TRACE") != NULL;
	server.wl_display = wl_display_create();
	if (!server.wl_display) {
		return 1;
	}
	struct wl_event_loop *event_loop = wl_display_get_event_loop(server.wl_display);
	wl_list_init(&server.desktop_clients);
	wl_display_set_global_filter(server.wl_display, allow_global, &server);
	if (!wl_global_create(server.wl_display, &mainline_desktop_v1_interface,
			mainline_desktop_v1_interface.version, &server, bind_desktop)) {
		wl_display_destroy(server.wl_display);
		return 1;
	}
	server.backend = wlr_backend_autocreate(event_loop, &server.session);
	if (server.backend == NULL) {
		wlr_log(WLR_ERROR, "failed to create wlr_backend");
		return 1;
	}

	server.renderer = wlr_renderer_autocreate(server.backend);
	if (server.renderer == NULL) {
		wlr_log(WLR_ERROR, "failed to create wlr_renderer");
		return 1;
	}

	wlr_renderer_init_wl_display(server.renderer, server.wl_display);

	server.allocator = wlr_allocator_autocreate(server.backend,
		server.renderer);
	if (server.allocator == NULL) {
		wlr_log(WLR_ERROR, "failed to create wlr_allocator");
		return 1;
	}

	struct wlr_compositor *compositor = wlr_compositor_create(server.wl_display, 5, server.renderer);
	if (!compositor) {
		return 1;
	}
	wlr_subcompositor_create(server.wl_display);
	wlr_data_device_manager_create(server.wl_display);
	wlr_primary_selection_v1_device_manager_create(server.wl_display);
	wlr_viewporter_create(server.wl_display);
	wlr_fractional_scale_manager_v1_create(server.wl_display, 1);
	/* Scene surfaces attach feedback to the output that sampled them. */
	wlr_presentation_create(server.wl_display, server.backend, 1);
	server.idle_notifier = wlr_idle_notifier_v1_create(server.wl_display);
	server.idle_inhibit = wlr_idle_inhibit_v1_create(server.wl_display);
	if (!server.idle_notifier || !server.idle_inhibit) {
		return 1;
	}
	if (testing || !server.mobile) {
		server.screencopy = wlr_screencopy_manager_v1_create(server.wl_display);
	}

	server.output_layout = wlr_output_layout_create(server.wl_display);
	wlr_xdg_output_manager_v1_create(server.wl_display, server.output_layout);
	server.output_manager = wlr_output_manager_v1_create(server.wl_display);
	server.output_apply.notify = output_configuration_apply;
	wl_signal_add(&server.output_manager->events.apply, &server.output_apply);
	server.output_test.notify = output_configuration_test;
	wl_signal_add(&server.output_manager->events.test, &server.output_test);

	wl_list_init(&server.outputs);
	wl_list_init(&server.toplevels);
	server.new_output.notify = server_new_output;
	wl_signal_add(&server.backend->events.new_output, &server.new_output);

	server.scene = scene_glass_create(&server);
	if (!server.scene) {
		return 1;
	}
	server.scene_layout = wlr_scene_attach_output_layout(server.scene, server.output_layout);
	server.layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND] = wlr_scene_tree_create(&server.scene->tree);
	server.layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM] = wlr_scene_tree_create(&server.scene->tree);
	server.app_tree = wlr_scene_tree_create(&server.scene->tree);
	if (!server.mobile) {
		server.layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_TOP] = wlr_scene_tree_create(&server.scene->tree);
	}
	server.fullscreen_tree = wlr_scene_tree_create(&server.scene->tree);
	if (server.mobile) {
		server.layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_TOP] = wlr_scene_tree_create(&server.scene->tree);
	}
	server.layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY] = wlr_scene_tree_create(&server.scene->tree);
	if (!server.mobile) {
		/* Keep the dock above application surfaces and below shell popovers.
		 * Its layer-shell role still determines focus and the output workarea. */
		server.desktop_dock_tree = wlr_scene_tree_create(server.layer_tree[ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY]);
		if (!server.desktop_dock_tree) {
			return 1;
		}
	}
	server.drag_icons = wlr_scene_tree_create(&server.scene->tree);
	server.lock_backgrounds = wlr_scene_tree_create(&server.scene->tree);
	server.lock_surfaces = wlr_scene_tree_create(&server.scene->tree);
	struct wlr_session_lock_manager_v1 *lock_manager = wlr_session_lock_manager_v1_create(server.wl_display);
	server.new_lock.notify = new_lock;
	wl_signal_add(&lock_manager->events.new_lock, &server.new_lock);
	wl_list_init(&server.layers);
	struct wlr_layer_shell_v1 *layer_shell = wlr_layer_shell_v1_create(server.wl_display, 4);
	server.new_layer_surface.notify = create_layer;
	wl_signal_add(&layer_shell->events.new_surface, &server.new_layer_surface);

	wl_list_init(&server.preview_hidden_surfaces);
	wl_list_init(&server.transitions);
	wl_list_init(&server.geometry_motions);
	if (!server.mobile) {
		server.transition_timer = wl_event_loop_add_timer(event_loop, window_transition_tick, &server);
	}
	window_light_init(&server);
	server.foreign = wlr_foreign_toplevel_manager_v1_create(server.wl_display);
	server.xdg_shell = wlr_xdg_shell_create(server.wl_display, 4);
	server.new_xdg_toplevel.notify = server_new_xdg_toplevel;
	wl_signal_add(&server.xdg_shell->events.new_toplevel, &server.new_xdg_toplevel);
	server.new_xdg_popup.notify = server_new_xdg_popup;
	wl_signal_add(&server.xdg_shell->events.new_popup, &server.new_xdg_popup);
	window_decoration_init(&server);

	server.cursor = wlr_cursor_create();
	wlr_cursor_attach_output_layout(server.cursor, server.output_layout);

	server.cursor_mgr = wlr_xcursor_manager_create(NULL, 24);

	server.cursor_mode = MAINLINE_CURSOR_PASSTHROUGH;
	server.pointer_scale_x = server.pointer_scale_y = 1;
	server.cursor_motion.notify = server_cursor_motion;
	wl_signal_add(&server.cursor->events.motion, &server.cursor_motion);
	server.cursor_motion_absolute.notify = server_cursor_motion_absolute;
	wl_signal_add(&server.cursor->events.motion_absolute,
			&server.cursor_motion_absolute);
	server.cursor_button.notify = server_cursor_button;
	wl_signal_add(&server.cursor->events.button, &server.cursor_button);
	server.cursor_axis.notify = server_cursor_axis;
	wl_signal_add(&server.cursor->events.axis, &server.cursor_axis);
	server.cursor_frame.notify = server_cursor_frame;
	wl_signal_add(&server.cursor->events.frame, &server.cursor_frame);
	server.touch_down.notify = touch_down;
	wl_signal_add(&server.cursor->events.touch_down, &server.touch_down);
	server.touch_up.notify = touch_up;
	wl_signal_add(&server.cursor->events.touch_up, &server.touch_up);
	server.touch_motion.notify = touch_motion;
	wl_signal_add(&server.cursor->events.touch_motion, &server.touch_motion);
	server.touch_cancel.notify = touch_cancel;
	wl_signal_add(&server.cursor->events.touch_cancel, &server.touch_cancel);
	server.touch_frame.notify = touch_frame;
	wl_signal_add(&server.cursor->events.touch_frame, &server.touch_frame);

	wl_list_init(&server.keyboards);
	binding_load(&server);
	server.new_input.notify = server_new_input;
	wl_signal_add(&server.backend->events.new_input, &server.new_input);
	server.seat = wlr_seat_create(server.wl_display, "seat0");
	server.inhibitors = wlr_keyboard_shortcuts_inhibit_v1_create(server.wl_display);
	if (!server.inhibitors) {
		return 1;
	}
	server.new_inhibitor.notify = keyboard_inhibitor_added;
	wl_signal_add(&server.inhibitors->events.new_inhibitor, &server.new_inhibitor);
	server.keyboard_focus_change.notify = keyboard_focus_changed;
	wl_signal_add(&server.seat->keyboard_state.events.focus_change, &server.keyboard_focus_change);
	server.request_cursor.notify = seat_request_cursor;
	wl_signal_add(&server.seat->events.request_set_cursor,
			&server.request_cursor);
	server.pointer_focus_change.notify = seat_pointer_focus_change;
	wl_signal_add(&server.seat->pointer_state.events.focus_change,
			&server.pointer_focus_change);
	server.request_set_selection.notify = seat_request_set_selection;
	wl_signal_add(&server.seat->events.request_set_selection,
			&server.request_set_selection);
	server.request_primary_selection.notify = seat_primary_selection;
	wl_signal_add(&server.seat->events.request_set_primary_selection, &server.request_primary_selection);
	server.request_start_drag.notify = seat_request_start_drag;
	wl_signal_add(&server.seat->events.request_start_drag, &server.request_start_drag);
	server.start_drag.notify = seat_start_drag;
	wl_signal_add(&server.seat->events.start_drag, &server.start_drag);
	if (testing) {
		struct wlr_virtual_pointer_manager_v1 *pointers = wlr_virtual_pointer_manager_v1_create(server.wl_display);
		server.virtual_pointer.notify = add_virtual_pointer;
		wl_signal_add(&pointers->events.new_virtual_pointer, &server.virtual_pointer);
	}
	if (server.mobile || testing) {
		server.virtual_keyboard_manager = wlr_virtual_keyboard_manager_v1_create(server.wl_display);
		server.virtual_keyboard.notify = add_virtual_keyboard;
		wl_signal_add(&server.virtual_keyboard_manager->events.new_virtual_keyboard, &server.virtual_keyboard);
	}

	const char *socket = wl_display_add_socket_auto(server.wl_display);
	if (!socket) {
		wlr_backend_destroy(server.backend);
		return 1;
	}

	if (!wlr_backend_start(server.backend)) {
		wlr_backend_destroy(server.backend);
		wl_display_destroy(server.wl_display);
		return 1;
	}

	wl_event_loop_add_signal(event_loop, SIGTERM, terminate_display, &server);
	wl_event_loop_add_signal(event_loop, SIGINT, terminate_display, &server);
	wl_event_loop_add_signal(event_loop, SIGCHLD, child_exit, &server);
	setenv("WAYLAND_DISPLAY", socket, true);
	setenv("XDG_SESSION_TYPE", "wayland", true);
	setenv("XDG_CURRENT_DESKTOP", "Mainline", true);
	setenv("MAINLINE_SHELL_SESSION", "1", true);
	setenv("MAINLINE_SHELL_DIRECT", "1", true);
	unsetenv("SWAYSOCK");
	unsetenv("I3SOCK");
	unsetenv("DISPLAY");
#ifdef MAINLINE_TEST_ROTATION_TOUCH
	rotation_touch_fixture_init(&server, event_loop);
#endif
	start_xwayland(&server, compositor);
	server.overview_timer = wl_event_loop_add_timer(event_loop, overview_tick, &server);
	if (server.overview_timer) {
		server.overview_global = wl_global_create(server.wl_display,
			&mainline_overview_v1_interface, 2, &server, overview_bind);
		if (server.overview_global) {
			wl_global_create(server.wl_display, &mainline_preview_privacy_v1_interface,
				1, &server, overview_privacy_bind);
		}
	}
	if (optind < argc) {
		server.shell_pid = fork();
		if (server.shell_pid == 0) {
			reset_child_signals();
			if (!server.mobile && !scene_glass_available(&server)) {
				/* Nothing frosts the stack behind a window: the Shell paints solid bodies. */
				setenv("MAINLINE_SCENE_GLASS", "0", true);
			}
			execvp(argv[optind], &argv[optind]);
			perror(argv[optind]);
			_exit(127);
		}
		if (server.shell_pid < 0) {
			perror("fork");
			return 1;
		}
	}

	if ((!testing && (!getenv("MAINLINE_SHELL_ANDROID_PREVIEW") || strcmp(getenv("MAINLINE_SHELL_ANDROID_PREVIEW"),"1"))) ||
			(testing && getenv("MAINLINE_TEST_IDLE_SECONDS"))) {
		server.idle_timer = wl_event_loop_add_timer(event_loop, mainline_idle_tick, &server);
		if (server.idle_timer) mainline_idle_activity(&server);
	}
	wlr_log(WLR_INFO, "Mainline compositor ready on WAYLAND_DISPLAY=%s", socket);
	if (!caption_accessibility_run(&server)) {
		wl_display_run(server.wl_display);
	}

	if (server.idle_timer) wl_event_source_remove(server.idle_timer);
	cancel_screenshot(&server);
	finish_xwayland(&server);
	wl_display_destroy_clients(server.wl_display);
	if (server.overview_timer) {
		wl_event_source_remove(server.overview_timer);
	}
	window_transitions_reset(&server);
	if (server.transition_timer) {
		wl_event_source_remove(server.transition_timer);
	}
	if (server.shell_pid > 0) {
		kill(server.shell_pid, SIGTERM);
	}

	wl_list_remove(&server.new_xdg_toplevel.link);
	wl_list_remove(&server.new_xdg_popup.link);
	if (server.new_decoration.notify) {
		wl_list_remove(&server.new_decoration.link);
	}
	if (server.caption_tooltip_timer) {
		wl_event_source_remove(server.caption_tooltip_timer);
	}
#ifdef MAINLINE_HAS_GLASS_BACKDROP
	if (server.caption_retry) wl_event_source_remove(server.caption_retry);
#endif
	wl_list_remove(&server.new_layer_surface.link);
	wl_list_remove(&server.new_lock.link);

	wl_list_remove(&server.cursor_motion.link);
	wl_list_remove(&server.cursor_motion_absolute.link);
	wl_list_remove(&server.cursor_button.link);
	wl_list_remove(&server.cursor_axis.link);
	wl_list_remove(&server.cursor_frame.link);
	wl_list_remove(&server.touch_down.link);
	wl_list_remove(&server.touch_up.link);
	wl_list_remove(&server.touch_motion.link);
	wl_list_remove(&server.touch_cancel.link);
	wl_list_remove(&server.touch_frame.link);

	wl_list_remove(&server.new_input.link);
	wl_list_remove(&server.request_cursor.link);
	wl_list_remove(&server.pointer_focus_change.link);
	wl_list_remove(&server.request_set_selection.link);
	wl_list_remove(&server.request_primary_selection.link);
	wl_list_remove(&server.request_start_drag.link);
	wl_list_remove(&server.start_drag.link);
	wl_list_remove(&server.new_inhibitor.link);
	wl_list_remove(&server.keyboard_focus_change.link);
	if (testing) {
		wl_list_remove(&server.virtual_pointer.link);
	}
	if (server.virtual_keyboard_manager) {
		wl_list_remove(&server.virtual_keyboard.link);
	}

	wl_list_remove(&server.new_output.link);
	wl_list_remove(&server.output_apply.link);
	wl_list_remove(&server.output_test.link);

	wlr_backend_destroy(server.backend);
	binding_profile_free(server.bindings);
	wlr_scene_node_destroy(&server.scene->tree.node);
	scene_glass_finish(&server);
	wlr_xcursor_manager_destroy(server.cursor_mgr);
	wlr_cursor_destroy(server.cursor);
	wlr_allocator_destroy(server.allocator);
	wlr_renderer_destroy(server.renderer);
	wl_display_destroy(server.wl_display);
	return server.shell_status;
}
