/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_WINDOW_TRANSITIONS_H
#define MAINLINE_WINDOW_TRANSITIONS_H

#include <limits.h>
#include <wlr/types/wlr_buffer.h>

enum {
    WINDOW_MOTION_DEFAULT_MS = 180,
    WINDOW_MOTION_MAX_MS = 450,
    WINDOW_MOTION_TICK_MS = 12,
    WINDOW_CLOSE_GRACE_MS = 240,
    WINDOW_MOTION_MAX_JOBS = 24,
    WINDOW_SNAPSHOT_MAX_BUFFERS = 32,
    WINDOW_SNAPSHOT_MAX_PIXELS = 8 * 1024 * 1024,
};

struct window_dock_motion;

struct window_transition {
    struct wl_list link;
    struct wlr_scene_tree *tree;
    struct window_transition **slot;
    struct wl_listener tree_destroy;
    uint64_t started;
    unsigned duration;
    float from, to, opacity;
    bool snapshot, awaiting_unmap;
    struct window_dock_motion *dock;
};

static void window_dock_motion_tick(struct window_transition *transition,double progress);

/* A cubic path joins the rendered geometry and its current velocity to an
 * endpoint at rest. The same path is used when a retained buffer heads to the dock. */
static struct wlr_box window_motion_sample(struct wlr_box from,struct wlr_box to,unsigned duration,
        const double initial_velocity[4],double velocity[4],double progress) {
    double square=progress*progress;
    double ease=square*(3-2*progress);
    double tangent=progress*(1-progress)*(1-progress);
    double ease_rate=6*progress*(1-progress)/duration;
    double tangent_rate=(1-progress)*(1-3*progress);
    const int origin[]={from.x,from.y,from.width,from.height};
    const int target[]={to.x,to.y,to.width,to.height};
    int next[4];
    for (size_t i=0; i<4; i++) {
        double delta=(double)target[i]-origin[i];
        double initial=initial_velocity[i];
        next[i]=(int)lround(origin[i]+delta*ease+initial*duration*tangent);
        velocity[i]=delta*ease_rate+initial*tangent_rate;
    }
    return (struct wlr_box){next[0],next[1],next[2]>0?next[2]:1,next[3]>0?next[3]:1};
}

static uint64_t window_motion_clock(void) {
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (uint64_t)time.tv_sec * 1000 + time.tv_nsec / 1000000;
}

static bool window_config_path(char path[PATH_MAX], const char *file) {
    const char *base = getenv("XDG_CONFIG_HOME"), *suffix = "";
    if (!base || base[0] != '/') {
        base = getenv("HOME");
        suffix = "/.config";
    }
    if (!base || base[0] != '/') {
        return false;
    }
    int length = snprintf(path, PATH_MAX, "%s%s/mainline-shell/%s", base, suffix, file);
    return length >= 0 && length < PATH_MAX;
}

static json_object *window_motion_config(const char *file) {
    char path[PATH_MAX];
    if (!window_config_path(path, file)) {
        return NULL;
    }
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        return NULL;
    }
    size_t length;
    char *bytes = binding_profile_read(fd, &length);
    close(fd);
    if (!bytes) {
        return NULL;
    }
    json_tokener *parser = json_tokener_new();
    json_object *value = parser ? json_tokener_parse_ex(parser, bytes, (int)length) : NULL;
    if (parser) {
        json_tokener_free(parser);
    }
    free(bytes);
    return value;
}

static unsigned window_motion_duration(const struct mainline_toplevel *window) {
    const struct mainline_server *server = window->server;
    if (server->mobile || !server->transition_timer || server->locked || window->fullscreen) {
        return 0;
    }
    json_object *preferences = window_motion_config("settings.json"), *value;
    bool off = json_object_object_get_ex(preferences, "animation", &value) &&
        ((json_object_is_type(value, json_type_string) && strcmp(json_object_get_string(value), "off") == 0) ||
         (json_object_is_type(value, json_type_int) && json_object_get_int(value) == 5));
    json_object_put(preferences);
    if (off) {
        return 0;
    }
    unsigned duration = WINDOW_MOTION_DEFAULT_MS;
    json_object *desktop = window_motion_config("desktop.json"), *defaults;
    if (json_object_object_get_ex(desktop, "panel_defaults", &defaults) &&
            json_object_object_get_ex(defaults, "motion_ms", &value) &&
            (json_object_is_type(value, json_type_int) || json_object_is_type(value, json_type_double))) {
        double milliseconds = json_object_get_double(value);
        if (milliseconds >= 0 && milliseconds <= WINDOW_MOTION_MAX_MS) {
            duration = (unsigned)(milliseconds + .5);
        }
    }
    json_object_put(desktop);
    return duration;
}

static void window_tree_opacity(struct wlr_scene_node *node, float opacity) {
    if (node->type == WLR_SCENE_NODE_BUFFER) {
        wlr_scene_buffer_set_opacity(wlr_scene_buffer_from_node(node), opacity);
    } else if (node->type == WLR_SCENE_NODE_TREE) {
        struct wlr_scene_tree *tree = wl_container_of(node, tree, node);
        struct wlr_scene_node *child;
        wl_list_for_each(child, &tree->children, link) {
            window_tree_opacity(child, opacity);
        }
    }
}

static void window_transition_finish(struct window_transition *transition) {
    if (!transition) {
        return;
    }
    if (transition->slot) {
        *transition->slot = NULL;
    }
    wl_list_remove(&transition->link);
    wl_list_remove(&transition->tree_destroy.link);
    if (transition->tree) {
        if (transition->snapshot) {
            wlr_scene_node_destroy(&transition->tree->node);
        } else {
            window_tree_opacity(&transition->tree->node, 1);
        }
    }
    free(transition->dock);
    free(transition);
}

static void window_transition_tree_destroy(struct wl_listener *listener, void *data) {
    struct window_transition *transition = wl_container_of(listener, transition, tree_destroy);
    transition->tree = NULL;
    window_transition_finish(transition);
}

static int window_transition_tick(void *data) {
    struct mainline_server *server = data;
    uint64_t now = window_motion_clock();
    struct window_transition *transition, *next;
    wl_list_for_each_safe(transition, next, &server->transitions, link) {
        uint64_t elapsed = now - transition->started;
        if (elapsed >= transition->duration) {
            window_transition_finish(transition);
        } else if (!transition->awaiting_unmap) {
            float t = (float)elapsed / (float)transition->duration;
            if (transition->dock) {
                window_dock_motion_tick(transition,t);
            }
            float eased = t * t * (3.f - 2.f * t);
            transition->opacity = transition->from + (transition->to - transition->from) * eased;
            window_tree_opacity(&transition->tree->node, transition->opacity);
        }
    }
    window_geometry_tick(server, now);
    if (caption_motion_tick(server, now) || !wl_list_empty(&server->transitions) || !wl_list_empty(&server->geometry_motions)) {
        wl_event_source_timer_update(server->transition_timer, WINDOW_MOTION_TICK_MS);
    }
    return 0;
}

static struct window_transition *window_transition_start(struct mainline_server *server,
        struct window_transition **slot, struct wlr_scene_tree *tree, bool snapshot,
        bool awaiting_unmap, unsigned duration, float from, float to) {
    struct window_transition *transition = calloc(1, sizeof(*transition));
    if (!transition) {
        if (snapshot) {
            wlr_scene_node_destroy(&tree->node);
        }
        return NULL;
    }
    transition->tree = tree;
    transition->slot = slot;
    if (slot) {
        *slot = transition;
    }
    transition->snapshot = snapshot;
    transition->awaiting_unmap = awaiting_unmap;
    transition->duration = duration;
    transition->started = window_motion_clock();
    transition->from = transition->opacity = from;
    transition->to = to;
    /* A workspace can destroy its scene, including snapshots, when an output is removed. */
    transition->tree_destroy.notify = window_transition_tree_destroy;
    wl_signal_add(&tree->node.events.destroy, &transition->tree_destroy);
    bool schedule = wl_list_empty(&server->transitions);
    wl_list_insert(&server->transitions, &transition->link);
    window_tree_opacity(&tree->node, from);
    if (schedule) {
        wl_event_source_timer_update(server->transition_timer, WINDOW_MOTION_TICK_MS);
    }
    return transition;
}

struct window_snapshot {
    struct wlr_scene_tree *tree;
    struct wlr_scene_buffer *glass_marker;
    struct wlr_scene_buffer *caption, *caption_marker;
    struct wlr_buffer *caption_image;
    uint64_t pixels;
    unsigned buffers;
    bool unsupported;
};

static bool snapshot_accepts_input(struct wlr_scene_buffer *buffer, double *sx, double *sy) {
    return false;
}

static void snapshot_buffer(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
    struct window_snapshot *snapshot = data;
    if (snapshot->unsupported || !buffer->buffer || buffer == snapshot->glass_marker || buffer == snapshot->caption_marker) {
        return;
    }
    struct wlr_client_buffer *client = wlr_client_buffer_get(buffer->buffer);
    struct wlr_buffer *producer = client ? client->source : buffer->buffer;
    struct wlr_shm_attributes shm;
    struct wlr_dmabuf_attributes dmabuf;
    uint64_t pixels = (uint64_t)buffer->buffer->width * (uint64_t)buffer->buffer->height;
    /* Scene nodes retain client and immutable caption buffers until the
     * transition ends. Mainline advertises implicit DMA-BUF sync only. */
    bool supported = producer && (window_decoration_owns_buffer(producer) ||
        wlr_buffer_get_shm(producer, &shm) || wlr_buffer_get_dmabuf(producer, &dmabuf));
    if (!supported ||
            snapshot->buffers >= WINDOW_SNAPSHOT_MAX_BUFFERS ||
            pixels > WINDOW_SNAPSHOT_MAX_PIXELS - snapshot->pixels) {
        snapshot->unsupported = true;
        return;
    }
    struct wlr_buffer *image = buffer == snapshot->caption && snapshot->caption_image ? snapshot->caption_image : buffer->buffer;
    struct wlr_scene_buffer *copy = wlr_scene_buffer_create(snapshot->tree, image);
    if (!copy) {
        snapshot->unsupported = true;
        return;
    }
    snapshot->buffers++;
    snapshot->pixels += pixels;
    copy->point_accepts_input = snapshot_accepts_input;
    wlr_scene_node_set_position(&copy->node, x, y);
    wlr_scene_buffer_set_source_box(copy, &buffer->src_box);
    wlr_scene_buffer_set_dest_size(copy, buffer->dst_width, buffer->dst_height);
    wlr_scene_buffer_set_transform(copy, buffer->transform);
    wlr_scene_buffer_set_filter_mode(copy, buffer->filter_mode);
    wlr_scene_buffer_set_transfer_function(copy, buffer->transfer_function);
    wlr_scene_buffer_set_primaries(copy, buffer->primaries);
    wlr_scene_buffer_set_color_encoding(copy, buffer->color_encoding);
    wlr_scene_buffer_set_color_range(copy, buffer->color_range);
}

static struct wlr_scene_tree *window_snapshot_create(struct mainline_toplevel *window) {
    struct wlr_scene_node *live = &window->scene_tree->node;
    int x, y;
    if (!wlr_scene_node_coords(&live->parent->node, &x, &y)) {
        return NULL;
    }
    struct window_snapshot snapshot = {
        .tree = wlr_scene_tree_create(live->parent), .glass_marker = window->glass.marker,
        .caption = window->caption,
#ifdef MAINLINE_HAS_GLASS_BACKDROP
        .caption_marker = window->caption_marker,
#endif
    };
    if (!snapshot.tree) {
        return NULL;
    }
    wlr_scene_node_set_enabled(&snapshot.tree->node, false);
    wlr_scene_node_place_above(&snapshot.tree->node, live);
    wlr_scene_node_set_position(&snapshot.tree->node, -x, -y);
    snapshot.caption_image = window_caption_snapshot(window);
    wlr_scene_node_for_each_buffer(live, snapshot_buffer, &snapshot);
    if (snapshot.caption_image) wlr_buffer_drop(snapshot.caption_image);
    if (snapshot.unsupported || !snapshot.buffers) {
        wlr_scene_node_destroy(&snapshot.tree->node);
        return NULL;
    }
    return snapshot.tree;
}

static void window_animate_map(struct mainline_toplevel *window) {
    struct mainline_server *server = window->server;
    unsigned duration = window_motion_duration(window);
    float opacity = window->transition ? window->transition->opacity : 0.f;
    window_transition_finish(window->transition);
    if (!duration || wl_list_length(&server->transitions) >= WINDOW_MOTION_MAX_JOBS) {
        return;
    }
    window_transition_start(server, &window->transition, window->scene_tree, false, false, duration, opacity, 1.f);
}

static void window_animate_focus(struct mainline_toplevel *window, const struct mainline_toplevel *previous) {
    struct mainline_server *server = window->server;
    if (!previous || previous == window || previous->minimized || previous->fullscreen ||
            previous->output != window->output || previous->workspace != window->workspace ||
            window->transition || wl_list_length(&server->transitions) >= WINDOW_MOTION_MAX_JOBS) {
        return;
    }
    struct wlr_box from = window_geometry_shown(previous), to = window_geometry_shown(window), overlap;
    if (!wlr_box_intersection(&overlap, &from, &to)) return;
    unsigned duration = window_motion_duration(window);
    if (duration) {
        window_transition_start(server, &window->transition, window->scene_tree,
            false, false, duration, .72f, 1.f);
    }
}

static void request_window_close(struct mainline_toplevel *window) {
    if (window->closing) {
        return;
    }
    if (!window->minimized && window_motion_duration(window) &&
            wl_list_length(&window->server->transitions) < WINDOW_MOTION_MAX_JOBS) {
        struct wlr_scene_tree *tree = window_visibility_snapshot(window);
        if (tree) {
            float opacity = window->transition ? window->transition->opacity : 1.f;
            window_transition_start(window->server, &window->closing, tree, true, true,
                WINDOW_CLOSE_GRACE_MS, opacity, 0.f);
        }
    }
    window_send_close(window);
}

static void window_transition_unmap(struct mainline_toplevel *window) {
    float opacity = window->transition ? window->transition->opacity : 1.f;
    window_transition_finish(window->transition);
    unsigned duration = window_motion_duration(window);
    if (!duration || window->minimized) {
        window_transition_finish(window->closing);
        return;
    }
    struct window_transition *transition = window->closing;
    if (!transition) {
        struct mainline_server *server = window->server;
        if (wl_list_length(&server->transitions) >= WINDOW_MOTION_MAX_JOBS) {
            return;
        }
        struct wlr_scene_tree *tree = window_visibility_snapshot(window);
        if (tree && window_transition_start(server, NULL, tree, true, false, duration, opacity, 0.f)) {
            wlr_scene_node_set_enabled(&tree->node, true);
        }
        return;
    }
    uint64_t now = window_motion_clock();
    if (now - transition->started >= WINDOW_CLOSE_GRACE_MS) {
        window_transition_finish(transition);
        return;
    }
    window->closing = NULL;
    transition->slot = NULL;
    transition->started = now;
    transition->duration = duration;
    transition->awaiting_unmap = false;
    wlr_scene_node_set_enabled(&transition->tree->node, true);
}

static void window_transitions_reset(struct mainline_server *server) {
    window_geometry_reset(server);
    struct window_transition *transition, *next;
    wl_list_for_each_safe(transition, next, &server->transitions, link) {
        window_transition_finish(transition);
    }
    if (server->transition_timer) {
        wl_event_source_timer_update(server->transition_timer, 0);
    }
}

static void window_transitions_prepare_frame(struct mainline_server *server) {
    /* A client can commit newly attached subsurfaces between timer ticks. */
    struct window_transition *transition;
    wl_list_for_each(transition, &server->transitions, link) {
        if (!transition->snapshot) {
            window_tree_opacity(&transition->tree->node, transition->opacity);
        }
    }
}

#endif
