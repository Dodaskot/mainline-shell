// SPDX-License-Identifier: MIT
// Read output-management snapshots or atomically configure active heads.
#include <stdbool.h>
#include <errno.h>
#include <math.h>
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
    char *name, *make, *model, *serial;
    struct zwlr_output_head_v1 *proxy;
    bool enabled;
    int transform, x, y;
    wl_fixed_t scale;
    struct mode *modes, *current;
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
    if (mode->head->current == mode) mode->head->current = NULL;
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
    free(head->make);
    free(head->model);
    free(head->serial);
    free(head);
}

// Properties outside the change are inherited from the current configuration.
static int head_event(const void *impl, void *target, uint32_t opcode,
                      const struct wl_message *event, union wl_argument *args) {
    (void)impl;
    (void)opcode;
    struct head *head = wl_proxy_get_user_data(target);
    char **attribute = !strcmp(event->name, "name") ? &head->name :
        !strcmp(event->name, "make") ? &head->make : !strcmp(event->name, "model") ? &head->model :
        !strcmp(event->name, "serial_number") ? &head->serial : NULL;
    if (attribute) {
        free(*attribute);
        *attribute = strdup(args[0].s);
        if (!*attribute) exit(EXIT_FAILURE);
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
    } else if (!strcmp(event->name, "current_mode")) {
        head->current = wl_proxy_get_user_data((struct wl_proxy *)args[0].o);
    } else if (!strcmp(event->name, "position")) {
        head->x = args[0].i;
        head->y = args[1].i;
    } else if (!strcmp(event->name, "scale")) {
        head->scale = args[0].f;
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
    head->scale = wl_fixed_from_int(1);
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
    struct snapshot *snapshot = data;
    if (!snapshot->manager && !strcmp(interface, zwlr_output_manager_v1_interface.name)) {
        snapshot->manager = wl_registry_bind(registry, name, &zwlr_output_manager_v1_interface, version < 2 ? version : 2);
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

static const char *table_value(const char *text) {
    return text && !strpbrk(text, "\t\r\n") ? text : "";
}

static void print_heads(const struct snapshot *snapshot) {
    for (const struct head *head = snapshot->heads; head; head = head->next) {
        if (!head->enabled || !*table_value(head->name)) continue;
        const struct mode *current = head->current;
        printf("head\t%s\t%s\t%s\t%s\t%d\t%d\t%d\t%.8g\t%d\t%d\t%d\n", head->name,
               table_value(head->make), table_value(head->model), table_value(head->serial),
               head->x, head->y, head->transform, wl_fixed_to_double(head->scale),
               current ? current->width : 0, current ? current->height : 0, current ? current->refresh : 0);
        for (const struct mode *mode = head->modes; mode; mode = mode->next) {
            if (mode->width > 0 && mode->height > 0)
                printf("mode\t%s\t%d\t%d\t%d\t%d\n", head->name, mode->width, mode->height, mode->refresh, mode->preferred);
        }
    }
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

enum setting { READ_PREFERRED, READ_HEADS, WATCH, APPLY };

struct change {
    const char *name;
    struct head *head;
    const struct mode *mode;
    bool set_mode, set_scale, set_transform, set_position;
    int dimensions[3], transform, x, y;
    wl_fixed_t scale;
};

static int configure(struct wl_display *display, struct snapshot *snapshot,
                     struct change *changes, size_t count) {
    // Resolve and validate the entire transaction before sending any changes.
    for (size_t i = 0; i < count; i++) {
        struct change *change = &changes[i];
        for (struct head *head = snapshot->heads; head; head = head->next) {
            if (!head->enabled || (change->name && (!head->name || strcmp(change->name, head->name)))) continue;
            if (change->head) {
                fputs("More than one active output matches.\n", stderr);
                return 1;
            }
            change->head = head;
        }
        if (!change->head) {
            fputs("No matching active output.\n", stderr);
            return 1;
        }
        for (size_t j = 0; j < i; j++) {
            if (changes[j].head == change->head) {
                fputs("Duplicate output in transaction.\n", stderr);
                return 1;
            }
        }
        if (change->set_mode) {
            for (const struct mode *mode = change->head->modes; mode; mode = mode->next) {
                if (mode->width == change->dimensions[0] && mode->height == change->dimensions[1] &&
                    mode->refresh == change->dimensions[2]) {
                    change->mode = mode;
                    break;
                }
            }
            if (!change->mode) {
                fputs("The output no longer advertises this display mode.\n", stderr);
                return 1;
            }
        }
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
        for (size_t i = 0; i < count; i++) {
            struct change *change = &changes[i];
            if (change->head != head) continue;
            if (change->set_mode) zwlr_output_configuration_head_v1_set_mode(item, change->mode->proxy);
            if (change->set_scale) zwlr_output_configuration_head_v1_set_scale(item, change->scale);
            if (change->set_transform) zwlr_output_configuration_head_v1_set_transform(item, change->transform);
            if (change->set_position) zwlr_output_configuration_head_v1_set_position(item, change->x, change->y);
        }
    }
    zwlr_output_configuration_v1_apply(configuration);
    while (result == WAITING && wl_display_dispatch(display) >= 0) {}
    zwlr_output_configuration_v1_destroy(configuration);
    if (result == ACCEPTED) return 0;
    fputs("The compositor could not apply the output change.\n", stderr);
    return 1;
}

static bool integer(const char *text, int min, int max, int *out) {
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (!*text || *end || errno || value < min || value > max) return false;
    *out = (int)value;
    return true;
}

static bool scale_value(const char *text, wl_fixed_t *out) {
    char *end;
    double value = strtod(text, &end);
    if (!*text || *end || !isfinite(value) || value < .5 || value > 4) return false;
    *out = wl_fixed_from_double(value);
    return true;
}

static bool mode_value(char **args, struct change *change) {
    for (int i = 0; i < 3; i++)
        if (!integer(args[i], i < 2, INT32_MAX, &change->dimensions[i])) return false;
    change->set_mode = true;
    return true;
}

int main(int argc, char **argv) {
    enum setting setting = READ_PREFERRED;
    struct change changes[argc];
    memset(changes, 0, sizeof(changes));
    size_t count = 0;
    struct change *change = changes;
    if (argc == 3 && !strcmp(argv[1], "--scale")) {
        int value;
        if (!integer(argv[2], 1, 4, &value)) goto usage;
        setting = APPLY;
        count = 1;
        change->set_scale = true;
        change->scale = wl_fixed_from_int(value);
    } else if (argc == 4 && !strcmp(argv[1], "--transform")) {
        int degrees;
        if (!integer(argv[3], 0, 270, &degrees) || degrees % 90) goto usage;
        setting = APPLY;
        count = 1;
        change->name = argv[2];
        change->set_transform = true;
        change->transform = degrees / 90;
    } else if (argc == 4 && !strcmp(argv[1], "--set-scale")) {
        if (!scale_value(argv[3], &change->scale)) goto usage;
        setting = APPLY;
        count = 1;
        change->name = argv[2];
        change->set_scale = true;
    } else if (argc == 6 && !strcmp(argv[1], "--set-mode")) {
        if (!mode_value(argv + 3, change)) goto usage;
        setting = APPLY;
        count = 1;
        change->name = argv[2];
    } else if (argc >= 4 && !strcmp(argv[1], "--apply")) {
        setting = APPLY;
        for (int i = 2; i < argc;) {
            const char *option = argv[i++];
            if (!strcmp(option, "--output") && i < argc) {
                change = &changes[count++];
                change->name = argv[i++];
            } else if (!count) goto usage;
            else if (!strcmp(option, "--mode") && i + 2 < argc && !change->set_mode) {
                if (!mode_value(argv + i, change)) goto usage;
                i += 3;
            } else if (!strcmp(option, "--scale") && i < argc && !change->set_scale) {
                if (!scale_value(argv[i++], &change->scale)) goto usage;
                change->set_scale = true;
            } else if (!strcmp(option, "--transform") && i < argc && !change->set_transform) {
                if (!integer(argv[i++], 0, 7, &change->transform)) goto usage;
                change->set_transform = true;
            } else if (!strcmp(option, "--position") && i + 1 < argc && !change->set_position) {
                if (!integer(argv[i++], INT32_MIN, INT32_MAX, &change->x) ||
                    !integer(argv[i++], INT32_MIN, INT32_MAX, &change->y)) goto usage;
                change->set_position = true;
            } else goto usage;
        }
        for (size_t i = 0; i < count; i++)
            if (!*changes[i].name || !(changes[i].set_mode || changes[i].set_scale ||
                changes[i].set_transform || changes[i].set_position)) goto usage;
    } else if (argc == 2 && !strcmp(argv[1], "--watch")) {
        setting = WATCH;
    } else if (argc == 2 && !strcmp(argv[1], "--list")) {
        setting = READ_HEADS;
    } else if (argc != 1) {
        goto usage;
    }

    struct wl_display *display = wl_display_connect(NULL);
    if (!display) return 1;
    struct snapshot snapshot = {0};
    struct wl_registry *registry = wl_display_get_registry(display);
    const struct wl_registry_listener listener = {.global = global, .global_remove = global_removed};
    wl_registry_add_listener(registry, &listener, &snapshot);
    int status = 1;
    if (wl_display_roundtrip(display) < 0 || !snapshot.manager) {
        fputs("The Wayland compositor did not publish output management.\n", stderr);
        goto disconnect;
    }
    while (!snapshot.finished) {
        if (snapshot.done) {
            if (setting != WATCH) {
                if (setting == APPLY) status = configure(display, &snapshot, changes, count);
                else {
                    if (setting == READ_HEADS) print_heads(&snapshot);
                    else print_preferred(&snapshot);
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
    fputs("Usage: mainline-shell-output-modes [--list | --watch | --scale 1..4 | --transform OUTPUT DEGREES |\n"
          "                                   --set-scale OUTPUT SCALE | --set-mode OUTPUT WIDTH HEIGHT MILLHZ |\n"
          "                                   --apply --output OUTPUT [--mode W H MHZ] [--scale S] [--transform 0..7] [--position X Y] ...]\n", stderr);
    return 2;
}
