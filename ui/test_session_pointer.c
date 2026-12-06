/* SPDX-License-Identifier: MIT
 * Drive inputs through a virtual Wayland pointer on the test compositor.
 */
#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <linux/input-event-codes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <wayland-client.h>
#include "virtual-pointer-client.h"

static struct zwlr_virtual_pointer_manager_v1 *manager;

static void global(void *unused, struct wl_registry *registry, uint32_t name,
                   const char *interface, uint32_t version) {
    (void)unused;
    (void)version;
    if (strcmp(interface, zwlr_virtual_pointer_manager_v1_interface.name) == 0) {
        manager = wl_registry_bind(registry, name, &zwlr_virtual_pointer_manager_v1_interface, 1);
    }
}

static void removed(void *unused, struct wl_registry *registry, uint32_t name) {
    (void)unused;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener listener = {.global = global, .global_remove = removed};

int main(void) {
    struct wl_display *display = wl_display_connect(NULL);
    if (!display) return 1;
    struct wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &listener, NULL);
    if (wl_display_roundtrip(display) < 0 || !manager) return 1;
    struct zwlr_virtual_pointer_v1 *pointer =
        zwlr_virtual_pointer_manager_v1_create_virtual_pointer(manager, NULL);
    if (!pointer || wl_display_roundtrip(display) < 0) return 1;
    setvbuf(stdout, NULL, _IOLBF, 0);
    puts("ready");
    char line[128];
    while (fgets(line, sizeof(line), stdin)) {
        struct timespec time;
        clock_gettime(CLOCK_MONOTONIC, &time);
        uint32_t ms = (uint32_t)(time.tv_sec * 1000ULL + time.tv_nsec / 1000000);
        const char *command = line;
        int prefix = 0;
        if (sscanf(line, "time %" SCNu32 " %n", &ms, &prefix) == 1 && prefix > 0) {
            command = line + prefix;
        }
        unsigned x, y, width, height;
        int scroll;
        if (sscanf(command, "move %u %u %u %u", &x, &y, &width, &height) == 4 &&
            x < width && y < height) {
            zwlr_virtual_pointer_v1_motion_absolute(pointer, ms, x, y, width, height);
        } else if (sscanf(command, "scroll %d", &scroll) == 1) {
            zwlr_virtual_pointer_v1_axis_source(pointer, WL_POINTER_AXIS_SOURCE_WHEEL);
            zwlr_virtual_pointer_v1_axis(pointer, ms, WL_POINTER_AXIS_VERTICAL_SCROLL, wl_fixed_from_int(scroll));
        } else if (strcmp(command, "press\n") == 0 || strcmp(command, "release\n") == 0 ||
                   strcmp(command, "right-press\n") == 0 || strcmp(command, "right-release\n") == 0 ||
                   strcmp(command, "back-press\n") == 0 || strcmp(command, "back-release\n") == 0) {
            uint32_t button = BTN_LEFT;
            const char *action = command;
            if (strncmp(command, "right-", 6) == 0) {
                button = BTN_RIGHT;
                action = command + 6;
            } else if (strncmp(command, "back-", 5) == 0) {
                button = BTN_SIDE;
                action = command + 5;
            }
            uint32_t state = action[0] == 'p' ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED;
            zwlr_virtual_pointer_v1_button(pointer, ms, button, state);
        } else {
            return 2;
        }
        zwlr_virtual_pointer_v1_frame(pointer);
        if (wl_display_roundtrip(display) < 0) return 1;
        puts("ok");
    }
    zwlr_virtual_pointer_v1_destroy(pointer);
    zwlr_virtual_pointer_manager_v1_destroy(manager);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return 0;
}
