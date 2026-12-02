// SPDX-License-Identifier: MIT
// Read output-management snapshots or change one property of an active head.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-client.h>
#include "output-management-client.h"

struct mode {
    int width, height, refresh;
    bool preferred;
    struct zwlr_output_mode_v1 *proxy;
    struct head *head;
    struct mode *next;
};

struct head {
    char *name;
    struct zwlr_output_head_v1 *proxy;
    bool enabled;
    int transform;
    struct mode *modes;
    struct snapshot *snapshot;
    struct head *next;
};

struct snapshot {
    struct zwlr_output_manager_v1 *manager;
    struct head *heads;
    uint32_t serial;
    bool done, finished;
};

static void mode_size(void *data, struct zwlr_output_mode_v1 *proxy, int32_t w, int32_t h) {
    (void)proxy;
    struct mode *mode = data;
    mode->width = w;
    mode->height = h;
}

static void mode_refresh(void *data, struct zwlr_output_mode_v1 *proxy, int32_t refresh) {
    (void)proxy;
    ((struct mode *)data)->refresh = refresh;
}

static void mode_preferred(void *data, struct zwlr_output_mode_v1 *proxy) {
    (void)proxy;
    ((struct mode *)data)->preferred = true;
}

static void mode_finished(void *data, struct zwlr_output_mode_v1 *proxy) {
    struct mode *mode = data;
    struct mode **entry = &mode->head->modes;
    while (*entry != mode) entry = &(*entry)->next;
    *entry = mode->next;
    zwlr_output_mode_v1_destroy(proxy);
    free(mode);
}

static const struct zwlr_output_mode_v1_listener mode_listener = {
    .size = mode_size, .refresh = mode_refresh, .preferred = mode_preferred, .finished = mode_finished
};

static void release_head(struct head *head) {
    while (head->modes) {
        struct mode *mode = head->modes;
        head->modes = mode->next;
        zwlr_output_mode_v1_destroy(mode->proxy);
        free(mode);
    }
    zwlr_output_head_v1_destroy(head->proxy);
    free(head->name);
    free(head);
}

// Properties outside the change are inherited from the current configuration.
static int head_event(const void *impl, void *target, uint32_t opcode,
                      const struct wl_message *event, union wl_argument *args) {
    (void)impl;
    (void)opcode;
    struct head *head = wl_proxy_get_user_data(target);
    if (!strcmp(event->name, "name")) {
        free(head->name);
        head->name = strdup(args[0].s);
        if (!head->name) exit(EXIT_FAILURE);
    } else if (!strcmp(event->name, "mode")) {
        struct mode *mode = calloc(1, sizeof(*mode));
        if (!mode) exit(EXIT_FAILURE);
        mode->head = head;
        mode->proxy = (struct zwlr_output_mode_v1 *)args[0].o;
        mode->next = head->modes;
        head->modes = mode;
        zwlr_output_mode_v1_add_listener(mode->proxy, &mode_listener, mode);
    } else if (!strcmp(event->name, "enabled")) {
        head->enabled = args[0].i != 0;
    } else if (!strcmp(event->name, "transform")) {
        head->transform = args[0].i;
    } else if (!strcmp(event->name, "finished")) {
        struct head **entry = &head->snapshot->heads;
        while (*entry != head) entry = &(*entry)->next;
        *entry = head->next;
        release_head(head);
    }
    return 0;
}

static void add_head(void *data, struct zwlr_output_manager_v1 *manager, struct zwlr_output_head_v1 *proxy) {
    (void)manager;
    struct snapshot *snapshot = data;
    struct head *head = calloc(1, sizeof(*head));
    if (!head) exit(EXIT_FAILURE);
    head->proxy = proxy;
    head->snapshot = snapshot;
    head->next = snapshot->heads;
    snapshot->heads = head;
    wl_proxy_add_dispatcher((struct wl_proxy *)proxy, head_event, NULL, head);
}

static void snapshot_done(void *data, struct zwlr_output_manager_v1 *manager, uint32_t serial) {
    (void)manager;
    struct snapshot *snapshot = data;
    snapshot->serial = serial;
    snapshot->done = true;
}

static void manager_finished(void *data, struct zwlr_output_manager_v1 *manager) {
    (void)manager;
    ((struct snapshot *)data)->finished = true;
}

static const struct zwlr_output_manager_v1_listener manager_listener = {
    .head = add_head, .done = snapshot_done, .finished = manager_finished
};

static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version) {
    (void)version;
    struct snapshot *snapshot = data;
    if (!snapshot->manager && !strcmp(interface, zwlr_output_manager_v1_interface.name)) {
        snapshot->manager = wl_registry_bind(registry, name, &zwlr_output_manager_v1_interface, 1);
        zwlr_output_manager_v1_add_listener(snapshot->manager, &manager_listener, snapshot);
    }
}

static void global_removed(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data;
    (void)registry;
    (void)name;
}

static void print_preferred(const struct snapshot *snapshot) {
    for (struct head *head = snapshot->heads; head; head = head->next) {
        if (!head->name || strpbrk(head->name, "\t\r\n")) continue;
        for (struct mode *mode = head->modes; mode; mode = mode->next) {
            if (mode->preferred && mode->width > 0 && mode->height > 0) {
                printf("%s\t%d\t%d\t%d\n", head->name, mode->width, mode->height, mode->refresh);
                break;
            }
        }
    }
}

static void print_transforms(const struct snapshot *snapshot) {
    // Print one line per complete snapshot, with two fields per active head.
    const char *separator = "";
    for (struct head *head = snapshot->heads; head; head = head->next) {
        if (!head->enabled || !head->name || strpbrk(head->name, "\t\r\n")) continue;
        printf("%s%s\t%d", separator, head->name, head->transform);
        separator = "\t";
    }
    putchar('\n');
    fflush(stdout);
}

enum result { WAITING, ACCEPTED, REJECTED };

static void configuration_succeeded(void *data, struct zwlr_output_configuration_v1 *configuration) {
    (void)configuration;
    *(enum result *)data = ACCEPTED;
}

static void configuration_rejected(void *data, struct zwlr_output_configuration_v1 *configuration) {
    (void)configuration;
    *(enum result *)data = REJECTED;
}

static const struct zwlr_output_configuration_v1_listener configuration_listener = {
    .succeeded = configuration_succeeded, .failed = configuration_rejected, .cancelled = configuration_rejected,
};

static int configure(struct wl_display *display, struct snapshot *snapshot, const char *name, int value) {
    const struct head *selected = NULL;
    for (struct head *head = snapshot->heads; head; head = head->next) {
        if (!head->enabled || (name && (!head->name || strcmp(name, head->name)))) continue;
        if (selected) {
            fputs("More than one active output matches.\n", stderr);
            return 1;
        }
        selected = head;
    }
    if (!selected) {
        fputs("No matching active output.\n", stderr);
        return 1;
    }
    struct zwlr_output_configuration_v1 *configuration =
        zwlr_output_manager_v1_create_configuration(snapshot->manager, snapshot->serial);
    enum result result = WAITING;
    zwlr_output_configuration_v1_add_listener(configuration, &configuration_listener, &result);
    for (struct head *head = snapshot->heads; head; head = head->next) {
        if (!head->enabled) {
            zwlr_output_configuration_v1_disable_head(configuration, head->proxy);
            continue;
        }
        struct zwlr_output_configuration_head_v1 *item =
            zwlr_output_configuration_v1_enable_head(configuration, head->proxy);
        if (head != selected) continue;
        if (name) zwlr_output_configuration_head_v1_set_transform(item, value);
        else zwlr_output_configuration_head_v1_set_scale(item, wl_fixed_from_int(value));
    }
    zwlr_output_configuration_v1_apply(configuration);
    while (result == WAITING && wl_display_dispatch(display) >= 0) {}
    zwlr_output_configuration_v1_destroy(configuration);
    if (result == ACCEPTED) return 0;
    fputs("The compositor could not apply the output change.\n", stderr);
    return 1;
}

int main(int argc, char **argv) {
    bool watch = argc == 2 && !strcmp(argv[1], "--watch");
    const char *name = NULL;
    long value = 0;
    char *end = NULL;
    if (argc == 3 && !strcmp(argv[1], "--scale")) {
        value = strtol(argv[2], &end, 10);
        if (!*argv[2] || *end || value < 1 || value > 4) goto usage;
    } else if (argc == 4 && !strcmp(argv[1], "--transform")) {
        name = argv[2];
        value = strtol(argv[3], &end, 10);
        if (!*argv[3] || *end || value < 0 || value > 270 || value % 90) goto usage;
        value /= 90;
    } else if (argc != 1 && !watch) {
        goto usage;
    }

    struct wl_display *display = wl_display_connect(NULL);
    if (!display) return 1;
    struct snapshot snapshot = {0};
    struct wl_registry *registry = wl_display_get_registry(display);
    const struct wl_registry_listener listener = {.global = global, .global_remove = global_removed};
    wl_registry_add_listener(registry, &listener, &snapshot);
    int status = 1;
    if (wl_display_roundtrip(display) < 0 || !snapshot.manager) goto disconnect;
    while (!snapshot.finished) {
        if (snapshot.done) {
            if (!watch) {
                if (end) status = configure(display, &snapshot, name, (int)value);
                else {
                    print_preferred(&snapshot);
                    status = 0;
                }
                break;
            }
            print_transforms(&snapshot);
            snapshot.done = false;
        }
        if (wl_display_dispatch(display) < 0) break;
    }
disconnect:
    while (snapshot.heads) {
        struct head *head = snapshot.heads;
        snapshot.heads = head->next;
        release_head(head);
    }
    wl_display_disconnect(display);
    return status;
usage:
    fputs("Usage: mainline-shell-output-modes [--watch | --scale 1..4 | --transform OUTPUT DEGREES]\n", stderr);
    return 2;
}
