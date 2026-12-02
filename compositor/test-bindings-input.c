/* SPDX-License-Identifier: MIT */
/* Test-only virtual keyboard for the isolated compositor. */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "virtual-keyboard-unstable-v1.client.h"

static struct zwp_virtual_keyboard_manager_v1 *manager;
static struct wl_seat *seat;

static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
	if (strcmp(interface, wl_seat_interface.name) == 0) {
		seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
	} else if (strcmp(interface, zwp_virtual_keyboard_manager_v1_interface.name) == 0) {
		manager = wl_registry_bind(registry, name, &zwp_virtual_keyboard_manager_v1_interface, 1);
	}
}

static void remove_global(void *data, struct wl_registry *registry, uint32_t name) {
}

static const struct wl_registry_listener listener = {global, remove_global};

int main(void) {
	struct wl_display *display = wl_display_connect(NULL);
	if (!display) {
		return 1;
	}
	struct wl_registry *registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &listener, NULL);
	if (wl_display_roundtrip(display) < 0 || !seat || !manager) {
		return 1;
	}
	struct zwp_virtual_keyboard_v1 *keyboard =
		zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(manager, seat);
	struct xkb_context *context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
	struct xkb_rule_names rules = {.layout = "us,ua"};
	struct xkb_keymap *keymap = xkb_keymap_new_from_names(context, &rules, XKB_KEYMAP_COMPILE_NO_FLAGS);
	if (!keymap) {
		return 1;
	}
	char *text = xkb_keymap_get_as_string(keymap, XKB_KEYMAP_FORMAT_TEXT_V1);
	int fd = memfd_create("mainline-binding-test-keymap", MFD_CLOEXEC);
	size_t size = strlen(text) + 1;
	if (fd < 0 || write(fd, text, size) != (ssize_t)size) {
		return 1;
	}
	zwp_virtual_keyboard_v1_keymap(keyboard, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, size);
	close(fd);
	free(text);
	if (wl_display_roundtrip(display) < 0) {
		return 1;
	}
	puts("ready");
	fflush(stdout);
	char line[128];
	while (fgets(line, sizeof(line), stdin)) {
		char command;
		unsigned int a, b;
		if (sscanf(line, "%c %u %u", &command, &a, &b) != 3) {
			return 2;
		}
		if (command == 'm') {
			static const char *const names[] = {"Shift", "Lock", "Control", "Mod1", "Mod2", "Mod3", "Mod4", "Mod5"};
			uint32_t mask = 0;
			for (unsigned int n = 0; n < 8; n++) {
				xkb_mod_index_t index = xkb_keymap_mod_get_index(keymap, names[n]);
				if ((a & (1u << n)) && index < 32) {
					mask |= 1u << index;
				}
			}
			zwp_virtual_keyboard_v1_modifiers(keyboard, mask, 0, 0, b);
		} else if (command == 'k') {
			struct timespec now;
			clock_gettime(CLOCK_MONOTONIC, &now);
			uint32_t time = (uint32_t)((uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000);
			zwp_virtual_keyboard_v1_key(keyboard, time, a, b);
		} else {
			return 2;
		}
		if (wl_display_roundtrip(display) < 0) {
			return 1;
		}
		puts("ok");
		fflush(stdout);
	}
	zwp_virtual_keyboard_v1_destroy(keyboard);
	wl_display_roundtrip(display);
	wl_registry_destroy(registry);
	wl_display_disconnect(display);
	xkb_keymap_unref(keymap);
	xkb_context_unref(context);
	return 0;
}
