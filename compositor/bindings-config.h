/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_BINDINGS_CONFIG_H
#define MAINLINE_BINDINGS_CONFIG_H

#define BIND_PROFILE_LIMIT (1024 * 1024)
#define BIND_MODE_LIMIT 128

enum binding_key_kind { BIND_SYMBOL, BIND_KEYCODE, BIND_PHYSICAL_SYMBOL };
enum binding_operation {
	BIND_NOP, BIND_FOCUS, BIND_FOCUS_OUTPUT, BIND_MOVE_OUTPUT, BIND_MOVE,
	BIND_CENTER, BIND_RESIZE, BIND_FULLSCREEN, BIND_KILL, BIND_MODE, BIND_SHELL, BIND_EXEC,
	BIND_WORKSPACE, BIND_MOVE_WORKSPACE, BIND_SNAP,
};

struct binding_action {
	enum binding_operation op;
	const char *target;
	int amount;
	char **argv;
};

struct native_binding {
	enum binding_key_kind kind;
	uint32_t key, modifiers, group;
	bool release, repeat, inhibited;
	const char *device, *mode, *label;
	struct binding_action *actions;
	size_t count;
};

struct binding_profile {
	struct json_object *json;
	struct native_binding *entries;
	size_t count;
};

static struct json_object *binding_field(struct json_object *object, const char *field, enum json_type type) {
	struct json_object *value;
	return json_object_object_get_ex(object, field, &value) && json_object_is_type(value, type) ? value : NULL;
}

static const char *binding_text(struct json_object *object, const char *field, size_t limit, bool empty) {
	struct json_object *value = binding_field(object, field, json_type_string);
	if (!value) {
		return NULL;
	}
	const char *text = json_object_get_string(value);
	size_t length = json_object_get_string_len(value);
	if (length >= limit || (length == 0 && !empty) || strlen(text) != length) {
		return NULL;
	}
	for (size_t n = 0; n < length; n++) {
		if ((unsigned char)text[n] < 32) {
			return NULL;
		}
	}
	return text;
}

static bool binding_number(struct json_object *object, const char *field, int min, int max, int *out) {
	struct json_object *value = binding_field(object, field, json_type_int);
	int64_t number = value ? json_object_get_int64(value) : (int64_t)min - 1;
	if (number < min || number > max) {
		return false;
	}
	*out = (int)number;
	return true;
}

static bool binding_bool(struct json_object *object, const char *field, bool *out) {
	struct json_object *value = binding_field(object, field, json_type_boolean);
	if (!value) {
		return false;
	}
	*out = json_object_get_boolean(value);
	return true;
}

static int binding_option(const char *text, const char *const *options, size_t count) {
	for (size_t i = 0; text && i < count; i++) {
		if (strcmp(text, options[i]) == 0) {
			return (int)i;
		}
	}
	return -1;
}

static bool binding_output_name(const char *name) {
	return name && strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") == strlen(name);
}

static bool binding_action_parse(struct json_object *object, struct binding_action *action) {
	static const char *const operations[] = {"nop", "focus", "focus-output", "move-output", "move",
		"center", "resize", "fullscreen", "kill", "mode", "shell", "exec", "workspace", "move-workspace", "snap"};
	static const char *const focus_directions[] = {"left", "right", "up", "down", "next", "prev"};
	static const char *const axes[] = {"width", "height"};
	static const char *const switches[] = {"toggle", "enable", "disable"};
	static const char *const snaps[] = {"restore", "left", "right"};
	static const char *const panels[] = {"launcher", "dock", "overview", "quick", "settings", "terminal", "bindings", "window-menu"};
	int op = binding_option(binding_text(object, "op", 32, false), operations,
		sizeof(operations) / sizeof(*operations));
	if (op < 0) {
		return false;
	}
	action->op = op;
	action->target = binding_text(object, "target", BIND_MODE_LIMIT, false);
	switch (action->op) {
	case BIND_FOCUS:
		return binding_option(action->target, focus_directions, 6) >= 0;
	case BIND_FOCUS_OUTPUT:
	case BIND_MOVE_OUTPUT:
		return binding_output_name(action->target);
	case BIND_MOVE:
		return binding_option(action->target, focus_directions, 4) >= 0 &&
			binding_number(object, "amount", 1, 4096, &action->amount);
	case BIND_RESIZE:
		return binding_option(action->target, axes, 2) >= 0 &&
			binding_number(object, "amount", -4096, 4096, &action->amount) && action->amount;
	case BIND_FULLSCREEN:
		return binding_option(action->target, switches, 3) >= 0;
	case BIND_SNAP:
		return binding_option(action->target, snaps, 3) >= 0;
	case BIND_WORKSPACE:
	case BIND_MOVE_WORKSPACE:
		return binding_number(object, "amount", 1, MAINLINE_WORKSPACE_COUNT, &action->amount);
	case BIND_MODE:
		return action->target != NULL;
	case BIND_SHELL:
		return binding_option(action->target, panels, sizeof(panels) / sizeof(*panels)) >= 0;
	case BIND_EXEC: {
		struct json_object *args = binding_field(object, "argv", json_type_array);
		size_t count = args ? json_object_array_length(args) : 0;
		if (count < 1 || count > 32 || !(action->argv = calloc(count + 1, sizeof(*action->argv)))) {
			return false;
		}
		for (size_t n = 0; n < count; n++) {
			struct json_object *arg = json_object_array_get_idx(args, n);
			if (!json_object_is_type(arg, json_type_string)) {
				return false;
			}
			const char *text = json_object_get_string(arg);
			size_t length = json_object_get_string_len(arg);
			if ((!n && !length) || length >= 4096 || strlen(text) != length) {
				return false;
			}
			action->argv[n] = (char *)text;
		}
		return true;
	}
	case BIND_NOP:
	case BIND_KILL:
	case BIND_CENTER:
		return true;
	}
	return false;
}

static bool binding_normal_client_key(const struct native_binding *binding) {
	if (strcmp(binding->mode, "default") != 0 || binding->modifiers != WLR_MODIFIER_CTRL) {
		return false;
	}
	if (binding->kind == BIND_KEYCODE) {
		return binding->key == KEY_C + 8 || binding->key == KEY_V + 8 || binding->key == KEY_W + 8;
	}
	return binding->key == XKB_KEY_c || binding->key == XKB_KEY_v || binding->key == XKB_KEY_w;
}

static const char *binding_parse(struct json_object *object, struct native_binding *binding) {
	static const char *const kinds[] = {"symbol", "code", "physical-symbol"};
	int kind = binding_option(binding_text(object, "kind", 24, false), kinds, 3);
	int modifiers, group;
	if (kind < 0 || !binding_number(object, "mods", 0, 255, &modifiers) ||
			!binding_number(object, "group", 0, 4, &group) ||
			!binding_bool(object, "release", &binding->release) ||
			!binding_bool(object, "repeat", &binding->repeat) ||
			!binding_bool(object, "inhibited", &binding->inhibited)) {
		return "Invalid binding type, modifiers, group or flags";
	}
	binding->kind = kind;
	binding->modifiers = modifiers;
	binding->group = group;
	binding->mode = binding_text(object, "mode", BIND_MODE_LIMIT, false);
	binding->label = binding_text(object, "label", 256, false);
	binding->device = binding_text(object, "device", 256, true);
	if (!binding->mode || !binding->label || !binding->device) {
		return "Invalid binding mode, label or input device";
	}
	if (kind == BIND_KEYCODE) {
		int code;
		if (!binding_number(object, "key", 8, KEY_MAX + 8, &code)) {
			return "Invalid XKB keycode";
		}
		binding->key = code;
	} else {
		const char *symbol = binding_text(object, "key", 128, false);
		binding->key = symbol ? xkb_keysym_to_lower(xkb_keysym_from_name(symbol, XKB_KEYSYM_CASE_INSENSITIVE)) : XKB_KEY_NoSymbol;
		if (binding->key == XKB_KEY_NoSymbol) {
			return "Unknown XKB keysym";
		}
	}
	if (binding_normal_client_key(binding)) {
		return "Ctrl+C, Ctrl+V and Ctrl+W in the default mode belong to the application";
	}

	struct json_object *actions = binding_field(object, "actions", json_type_array);
	size_t count = actions ? json_object_array_length(actions) : 0;
	if (count < 1 || count > 16 || !(binding->actions = calloc(count, sizeof(*binding->actions)))) {
		return "A binding requires 1–16 native actions";
	}
	binding->count = count;
	for (size_t n = 0; n < count; n++) {
		if (!binding_action_parse(json_object_array_get_idx(actions, n), &binding->actions[n])) {
			return "Unsupported or malformed native action";
		}
	}
	return NULL;
}

static void binding_profile_free(struct binding_profile *profile) {
	if (!profile) {
		return;
	}
	for (size_t n = 0; n < profile->count; n++) {
		struct native_binding *binding = &profile->entries[n];
		for (size_t k = 0; k < binding->count; k++) {
			free(binding->actions[k].argv);
		}
		free(binding->actions);
	}
	free(profile->entries);
	json_object_put(profile->json);
	free(profile);
}

static bool binding_mode_exists(const struct binding_profile *profile, const char *mode) {
	for (size_t n = 0; n < profile->count; n++) {
		if (strcmp(profile->entries[n].mode, mode) == 0) {
			return true;
		}
	}
	return strcmp(mode, "default") == 0;
}

static struct binding_profile *binding_profile_parse(const char *data, size_t size, char *error, size_t error_size) {
	struct json_tokener *parser = json_tokener_new();
	if (!parser) {
		return NULL;
	}
	json_tokener_set_flags(parser, JSON_TOKENER_STRICT | JSON_TOKENER_VALIDATE_UTF8);
	struct json_object *json = json_tokener_parse_ex(parser, data, (int)size);
	bool parsed = json_tokener_get_error(parser) == json_tokener_success;
	json_tokener_free(parser);
	int schema;
	struct json_object *list = binding_field(json, "bindings", json_type_array);
	size_t count = list ? json_object_array_length(list) : 0;
	if (!parsed || !list || count > 512 || !binding_number(json, "schema", 1, 1, &schema) ||
			!binding_field(json, "text", json_type_string)) {
		json_object_put(json);
		snprintf(error, error_size, "Invalid Mainline key profile");
		return NULL;
	}
	struct binding_profile *profile = calloc(1, sizeof(*profile));
	if (!profile) {
		json_object_put(json);
		return NULL;
	}
	profile->json = json;
	profile->entries = calloc(count ? count : 1, sizeof(*profile->entries));
	if (!profile->entries) {
		binding_profile_free(profile);
		return NULL;
	}
	profile->count = count;
	for (size_t n = 0; n < count; n++) {
		const char *reason = binding_parse(json_object_array_get_idx(list, n), &profile->entries[n]);
		if (reason) {
			snprintf(error, error_size, "Binding %zu: %s", n + 1, reason);
			binding_profile_free(profile);
			return NULL;
		}
	}
	for (size_t n = 0; n < count; n++) {
		struct native_binding *binding = &profile->entries[n];
		for (size_t k = 0; k < binding->count; k++) {
			struct binding_action *action = &binding->actions[k];
			if (action->op == BIND_MODE && !binding_mode_exists(profile, action->target)) {
				snprintf(error, error_size, "Binding %zu: its target mode has no bindings", n + 1);
				binding_profile_free(profile);
				return NULL;
			}
		}
	}
	return profile;
}

static char *binding_profile_read(int fd, size_t *length) {
	struct stat stat;
	if (fstat(fd, &stat) != 0 || !S_ISREG(stat.st_mode) || stat.st_size <= 0 || stat.st_size > BIND_PROFILE_LIMIT) {
		return NULL;
	}
	char *data = malloc((size_t)stat.st_size);
	if (!data) {
		return NULL;
	}
	*length = 0;
	while (*length < (size_t)stat.st_size) {
		ssize_t got = pread(fd, data + *length, (size_t)stat.st_size - *length, (off_t)*length);
		if (got < 0 && errno == EINTR) {
			continue;
		}
		if (got <= 0) {
			free(data);
			return NULL;
		}
		*length += (size_t)got;
	}
	return data;
}

static char *binding_profile_path(void) {
	const char *base = getenv("XDG_CONFIG_HOME");
	const char *subdirectory = "";
	if (!base || base[0] != '/') {
		base = getenv("HOME");
		subdirectory = "/.config";
	}
	if (!base || base[0] != '/') {
		return NULL;
	}
	const char leaf[] = "/mainline-shell/desktop-native-keys.json";
	size_t length = strlen(base) + strlen(subdirectory) + sizeof(leaf);
	char *path = malloc(length);
	if (path) {
		snprintf(path, length, "%s%s%s", base, subdirectory, leaf);
	}
	return path;
}

static bool binding_profile_write(char *path, const char *data, size_t size) {
	/* This is the explicitly applied profile, with mode 0600 from mkstemp. */
	for (char *slash = strchr(path + 1, '/'); slash; slash = strchr(slash + 1, '/')) {
		*slash = '\0';
		int created = mkdir(path, 0700);
		*slash = '/';
		if (created != 0 && errno != EEXIST) {
			return false;
		}
	}
	static const char suffix[] = ".XXXXXX";
	size_t length = strlen(path) + sizeof(suffix);
	char *temporary = malloc(length);
	if (!temporary) {
		return false;
	}
	snprintf(temporary, length, "%s%s", path, suffix);
	int fd = mkstemp(temporary);
	bool written = false;
	if (fd >= 0) {
		size_t offset = 0;
		while (offset < size) {
			ssize_t bytes = write(fd, data + offset, size - offset);
			if (bytes < 0 && errno == EINTR) {
				continue;
			}
			if (bytes <= 0) {
				break;
			}
			offset += (size_t)bytes;
		}
		bool synced = offset == size && fsync(fd) == 0;
		written = close(fd) == 0 && synced && rename(temporary, path) == 0;
		if (!written) {
			unlink(temporary);
		}
	}
	free(temporary);
	return written;
}

#endif
