/* SPDX-License-Identifier: MIT */
#include <fcntl.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <json-c/json.h>
#include <wayland-client.h>

#include "mainline-desktop-v1.client.h"

struct client {
	struct mainline_desktop_v1 *desktop;
	struct json_object *outputs, *windows, *workspaces, *last_window;
	uint32_t last_window_id;
	bool done, success, watching, panels, pending, again, unlocked;
};

#define STRING(object, key, value) json_object_object_add(object, key, json_object_new_string(value))
#define INTEGER(object, key, value) json_object_object_add(object, key, json_object_new_int64(value))
#define BOOLEAN(object, key, value) json_object_object_add(object, key, json_object_new_boolean(value))

static struct json_object *rectangle(int32_t x, int32_t y, int32_t width, int32_t height) {
	struct json_object *object = json_object_new_object();
	INTEGER(object, "x", x);
	INTEGER(object, "y", y);
	INTEGER(object, "width", width);
	INTEGER(object, "height", height);
	return object;
}

static void output_event(void *data, struct mainline_desktop_v1 *desktop, const char *name,
		const char *make, const char *model, const char *serial, int32_t x, int32_t y,
		int32_t width, int32_t height, int32_t mode_w, int32_t mode_h, int32_t refresh,
		wl_fixed_t scale, uint32_t transform, uint32_t active, uint32_t focused) {
	struct client *client = data;
	static const char *transforms[] = {"normal", "90", "180", "270", "flipped", "flipped-90", "flipped-180", "flipped-270"};
	struct json_object *output = json_object_new_object();
	STRING(output, "name", name);
	STRING(output, "make", make);
	STRING(output, "model", model);
	STRING(output, "serial", serial);
	STRING(output, "transform", transform < 8 ? transforms[transform] : "normal");
	BOOLEAN(output, "active", active);
	BOOLEAN(output, "focused", focused);
	json_object_object_add(output, "scale", json_object_new_double(wl_fixed_to_double(scale)));
	json_object_object_add(output, "rect", rectangle(x, y, width, height));
	struct json_object *mode = json_object_new_object();
	INTEGER(mode, "width", mode_w);
	INTEGER(mode, "height", mode_h);
	INTEGER(mode, "refresh", refresh);
	json_object_object_add(output, "current_mode", mode);
	json_object_array_add(client->outputs, output);
}

static void window_event(void *data, struct mainline_desktop_v1 *desktop, uint32_t id, int32_t pid,
		const char *title, const char *app_id, const char *output_name, uint32_t state,
		int32_t x, int32_t y, int32_t width, int32_t height) {
	struct client *client = data;
	if (client->panels) return; /* Window contents go straight to each C renderer. */
	struct json_object *window = json_object_new_object();
	INTEGER(window, "id", id);
	INTEGER(window, "pid", pid);
	STRING(window, "title", title);
	STRING(window, "app", app_id);
	STRING(window, "output", output_name);
	BOOLEAN(window, "focused", state & MAINLINE_DESKTOP_V1_WINDOW_STATE_FOCUSED);
	BOOLEAN(window, "maximized", state & MAINLINE_DESKTOP_V1_WINDOW_STATE_MAXIMIZED);
	BOOLEAN(window, "fullscreen", state & MAINLINE_DESKTOP_V1_WINDOW_STATE_FULLSCREEN);
	BOOLEAN(window, "hidden", state & MAINLINE_DESKTOP_V1_WINDOW_STATE_MINIMIZED);
	STRING(window, "snap", state & MAINLINE_DESKTOP_V1_WINDOW_STATE_SNAP_LEFT ? "left" :
		state & MAINLINE_DESKTOP_V1_WINDOW_STATE_SNAP_RIGHT ? "right" : "");
	json_object_object_add(window, "rect", rectangle(x, y, width, height));
	json_object_array_add(client->windows, window);
	client->last_window = window;
	client->last_window_id = id;
}

static void done_event(void *data, struct mainline_desktop_v1 *desktop) {
	struct client *client = data;
	client->done = true;
	if (!client->panels) return;

	struct json_object *message = json_object_new_object();
	json_object_object_add(message, "outputs", client->outputs);
	BOOLEAN(message, "locked", !client->unlocked &&
		mainline_desktop_v1_get_version(desktop) >= MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_LEFT_SINCE_VERSION);
	puts(json_object_to_json_string_ext(message, JSON_C_TO_STRING_PLAIN));
	fflush(stdout);
	json_object_put(message);
	client->outputs = json_object_new_array();
	client->unlocked = false;
	client->pending = client->again;
	client->again = false;
	if (client->pending) mainline_desktop_v1_get_state(desktop);
}

static void changed_event(void *data, struct mainline_desktop_v1 *desktop) {
	struct client *client = data;
	if (client->panels) {
		if (client->pending) {
			client->again = true;
		} else {
			client->pending = true;
			mainline_desktop_v1_get_state(desktop);
		}
	} else if (client->watching) {
		puts("{\"change\":\"desktop\"}");
		fflush(stdout);
	}
}

static void result_event(void *data, struct mainline_desktop_v1 *desktop, uint32_t success) {
	struct client *client = data;
	client->done = true;
	client->success = success;
}

static void shortcut_event(void *data, struct mainline_desktop_v1 *desktop,
		const char *output, const char *action) {
	struct client *client = data;
	if (client->watching) {
		struct json_object *message = json_object_new_object();
		STRING(message, "action", action);
		STRING(message, "output", output);
		puts(json_object_to_json_string_ext(message, JSON_C_TO_STRING_PLAIN));
		fflush(stdout);
		json_object_put(message);
	}
}

static void window_menu_event(void *data, struct mainline_desktop_v1 *desktop,
		const char *output, uint32_t id, int32_t x, int32_t y) {
	struct client *client = data;
	if (client->watching) {
		struct json_object *message = json_object_new_object();
		STRING(message, "action", "window-menu");
		STRING(message, "output", output);
		INTEGER(message, "id", id);
		INTEGER(message, "x", x);
		INTEGER(message, "y", y);
		puts(json_object_to_json_string_ext(message, JSON_C_TO_STRING_PLAIN));
		fflush(stdout);
		json_object_put(message);
	}
}

static void bindings_result_event(void *data, struct mainline_desktop_v1 *desktop,
		uint32_t success, const char *error) {
	result_event(data, desktop, success);
	if (!success) {
		fprintf(stderr, "%s\n", error);
	}
}

static void workspace_event(void *data, struct mainline_desktop_v1 *desktop, const char *output,
		uint32_t number, uint32_t active, uint32_t window_count) {
	struct client *client = data;
	if (client->panels) {
		client->unlocked = true;
		return;
	}
	struct json_object *workspace = json_object_new_object();
	STRING(workspace, "output", output);
	INTEGER(workspace, "num", number);
	BOOLEAN(workspace, "visible", active);
	INTEGER(workspace, "windows", window_count);
	json_object_array_add(client->workspaces, workspace);
}

static void window_workspace_event(void *data, struct mainline_desktop_v1 *desktop,
		uint32_t id, uint32_t number, uint32_t active) {
	struct client *client = data;
	if (client->last_window && id == client->last_window_id) {
		INTEGER(client->last_window, "workspace", number);
		BOOLEAN(client->last_window, "workspace_active", active);
	}
}

static const struct mainline_desktop_v1_listener desktop_listener = {
	.output = output_event, .window = window_event, .done = done_event,
	.changed = changed_event, .result = result_event, .shortcut = shortcut_event,
	.bindings_result = bindings_result_event,
	.workspace = workspace_event, .window_workspace = window_workspace_event,
	.window_menu = window_menu_event,
};

static void registry_global(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	struct client *client = data;
	if (strcmp(interface, mainline_desktop_v1_interface.name) == 0) {
		uint32_t supported = (uint32_t)mainline_desktop_v1_interface.version;
		client->desktop = wl_registry_bind(registry, name, &mainline_desktop_v1_interface,
			version < supported ? version : supported);
		mainline_desktop_v1_add_listener(client->desktop, &desktop_listener, client);
	}
}

static void registry_remove(void *data, struct wl_registry *registry, uint32_t name) {
}

static const struct wl_registry_listener registry_listener = {registry_global, registry_remove};

static int window_action(const char *action) {
	static const char *const names[] = {"focus", "close", "minimize", "maximize", "move", "fullscreen",
		"snap-left", "snap-right", "unsnap"};
	for (int n = 0; n < (int)(sizeof(names) / sizeof(*names)); n++) {
		if (strcmp(action, names[n]) == 0) {
			return n;
		}
	}
	return -1;
}

static bool positive_uint(const char *text, uint32_t *value) {
	if (*text < '0' || *text > '9') {
		return false;
	}
	char *end;
	errno = 0;
	unsigned long parsed = strtoul(text, &end, 10);
	if (errno || *end || !parsed || parsed > UINT32_MAX) {
		return false;
	}
	*value = (uint32_t)parsed;
	return true;
}

int main(int argc, char **argv) {
	if (argc < 2) {
		fprintf(stderr, "Usage: %s state | watch | watch-panels | focus-output NAME | window ID ACTION [OUTPUT] | workspace OUTPUT NUMBER | move-workspace ID NUMBER | check-bindings FILE | apply-bindings FILE | reload-decoration-theme | logout\n", argv[0]);
		return 2;
	}
	struct client client = {0};
	struct wl_display *display = wl_display_connect(NULL);
	if (!display) {
		perror("Wayland display");
		return 1;
	}
	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &registry_listener, &client);
	int status = 1;
	if (wl_display_roundtrip(display) < 0 || !client.desktop) {
		fprintf(stderr, "This display has no Mainline desktop protocol\n");
		goto finish;
	}
	bool has_snap = mainline_desktop_v1_get_version(client.desktop) >= MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_LEFT_SINCE_VERSION;

	if (strcmp(argv[1], "state") == 0 && argc == 2) {
		struct json_object *state = json_object_new_object();
		client.outputs = json_object_new_array();
		client.windows = json_object_new_array();
		client.workspaces = json_object_new_array();
		json_object_object_add(state, "outputs", client.outputs);
		json_object_object_add(state, "windows", client.windows);
		json_object_object_add(state, "workspaces", client.workspaces);
		BOOLEAN(state, "snap_supported", has_snap);
		mainline_desktop_v1_get_state(client.desktop);
		if (wl_display_roundtrip(display) >= 0 && client.done) {
			puts(json_object_to_json_string_ext(state, JSON_C_TO_STRING_PLAIN));
			status = 0;
		}
		json_object_put(state);
	} else if (argc == 2 && (!strcmp(argv[1], "watch") || !strcmp(argv[1], "watch-panels"))) {
		client.watching = true;
		client.panels = !strcmp(argv[1], "watch-panels");
		if (client.panels) {
			client.pending = true;
			client.outputs = json_object_new_array();
			mainline_desktop_v1_get_state(client.desktop);
		}
		while (wl_display_dispatch(display) >= 0) {
		}
		status = 0;
	} else if (strcmp(argv[1], "reload-decoration-theme") == 0 && argc == 2) {
		status = 0;
		if (mainline_desktop_v1_get_version(client.desktop) >= MAINLINE_DESKTOP_V1_RELOAD_DECORATION_THEME_SINCE_VERSION) {
			mainline_desktop_v1_reload_decoration_theme(client.desktop);
			status = wl_display_roundtrip(display) >= 0 && client.success ? 0 : 1;
		}
	} else if (strcmp(argv[1], "logout") == 0 && argc == 2) {
		if (mainline_desktop_v1_get_version(client.desktop) < MAINLINE_DESKTOP_V1_LOGOUT_SINCE_VERSION) {
			fprintf(stderr, "This compositor cannot end the desktop session\n");
			goto finish;
		}
		mainline_desktop_v1_logout(client.desktop);
		while (!client.done && wl_display_dispatch(display) >= 0) {
		}
		status = client.success ? 0 : 1;
	} else if (strcmp(argv[1], "focus-output") == 0 && argc == 3) {
		mainline_desktop_v1_focus_output(client.desktop, argv[2]);
		status = wl_display_roundtrip(display) >= 0 && client.success ? 0 : 1;
	} else if (strcmp(argv[1], "window") == 0 && (argc == 4 || argc == 5)) {
		uint32_t id;
		int action = window_action(argv[3]);
		if (!positive_uint(argv[2], &id) || action < 0 ||
				(!has_snap && action >= MAINLINE_DESKTOP_V1_WINDOW_ACTION_SNAP_LEFT)) {
			status = 2;
		} else {
			mainline_desktop_v1_manage_window(client.desktop, id, (uint32_t)action, argc == 5 ? argv[4] : "");
			status = wl_display_roundtrip(display) >= 0 && client.success ? 0 : 1;
		}
	} else if (argc == 4 && (strcmp(argv[1], "workspace") == 0 || strcmp(argv[1], "move-workspace") == 0)) {
		uint32_t number, id;
		bool move = strcmp(argv[1], "move-workspace") == 0;
		if (mainline_desktop_v1_get_version(client.desktop) < MAINLINE_DESKTOP_V1_SELECT_WORKSPACE_SINCE_VERSION ||
				!positive_uint(argv[3], &number) || (move && !positive_uint(argv[2], &id))) {
			status = 2;
		} else {
			if (move) {
				mainline_desktop_v1_move_to_workspace(client.desktop, id, number);
			} else {
				mainline_desktop_v1_select_workspace(client.desktop, argv[2], number);
			}
			status = wl_display_roundtrip(display) >= 0 && client.success ? 0 : 1;
		}
	} else if (argc == 3 && (strcmp(argv[1], "check-bindings") == 0 || strcmp(argv[1], "apply-bindings") == 0)) {
		if (mainline_desktop_v1_get_version(client.desktop) < MAINLINE_DESKTOP_V1_CONFIGURE_BINDINGS_SINCE_VERSION) {
			fprintf(stderr, "This compositor cannot apply native key profiles\n");
			goto finish;
		}
		int fd = open(argv[2], O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
		if (fd < 0) {
			perror("Key profile");
			goto finish;
		}
		mainline_desktop_v1_configure_bindings(client.desktop, fd, strcmp(argv[1], "apply-bindings") == 0);
		close(fd);
		status = wl_display_roundtrip(display) >= 0 && client.success ? 0 : 1;
	} else {
		status = 2;
	}

finish:
	if (client.panels) json_object_put(client.outputs);
	if (client.desktop) {
		mainline_desktop_v1_destroy(client.desktop);
	}
	wl_registry_destroy(registry);
	wl_display_disconnect(display);
	return status;
}
