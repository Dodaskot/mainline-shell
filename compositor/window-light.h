/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_WINDOW_LIGHT_H
#define MAINLINE_WINDOW_LIGHT_H

#include "mainline-window-light-v1.server.h"

enum {
    WINDOW_LIGHT_POLICY_MS = 125,
    WINDOW_LIGHT_MIN_SETTLE_MS = 100,
    WINDOW_LIGHT_MAX_SETTLE_MS = 450,
};

struct window_light_feedback {
    struct wl_list link;
    struct wl_listener destroy_window;
    struct wl_resource *resource;
    struct mainline_toplevel *window;
    double x, y;
    int width, height;
    bool positioned;
    uint64_t moved_at, checked_at, expires_at;
    unsigned settle_ms;
};

static bool window_light_app(const char *id) {
    return id &&
        (!strcmp(id, "org.dodaskot.MainlineShell.Files") ||
         !strcmp(id, "org.dodaskot.MainlineShell.Browser") ||
         !strcmp(id, "org.dodaskot.MainlineShell.Player") ||
         !strcmp(id, "org.dodaskot.MainlineShell.Settings"));
}

static void window_light_detach(struct window_light_feedback *feedback) {
    if (!feedback->window) {
        return;
    }
    wl_list_remove(&feedback->destroy_window.link);
    wl_list_remove(&feedback->link);
    feedback->window = NULL;
}

static void window_light_window_destroyed(struct wl_listener *listener, void *data) {
    struct window_light_feedback *feedback = wl_container_of(listener, feedback, destroy_window);
    window_light_detach(feedback);
}

static void window_light_resource_destroyed(struct wl_resource *resource) {
    struct window_light_feedback *feedback = wl_resource_get_user_data(resource);
    if (feedback) {
        window_light_detach(feedback);
        free(feedback);
    }
}

static void window_light_destroy(struct wl_client *client, struct wl_resource *resource) {
    wl_resource_destroy(resource);
}

static const struct mainline_window_light_feedback_v1_interface window_light_feedback_impl = {
    .destroy = window_light_destroy,
};

static void window_light_get_feedback(struct wl_client *client, struct wl_resource *manager,
        uint32_t id, struct wl_resource *surface_resource) {
    struct wl_resource *resource = wl_resource_create(client, &mainline_window_light_feedback_v1_interface, 1, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &window_light_feedback_impl, NULL, window_light_resource_destroyed);
    if (wl_resource_get_client(surface_resource) != client ||
            !client_is_shell_program(client, "mainline-shell")) {
        return;
    }
    struct wlr_surface *surface = wlr_surface_from_resource(surface_resource);
    struct wlr_xdg_toplevel *xdg = wlr_xdg_toplevel_try_from_wlr_surface(surface);
    if (!xdg || !xdg->base->data || !window_light_app(xdg->app_id)) {
        return;
    }
    struct wlr_scene_tree *tree = xdg->base->data;
    struct mainline_toplevel *window = tree->node.data;
    struct mainline_server *server = wl_resource_get_user_data(manager);
    struct window_light_feedback *item;
    wl_list_for_each(item, &server->window_light_feedbacks, link) {
        if (item->window == window) {
            return;
        }
    }
    struct window_light_feedback *feedback = calloc(1, sizeof(*feedback));
    if (!feedback) {
        wl_client_post_no_memory(client);
        return;
    }
    feedback->resource = resource;
    feedback->window = window;
    feedback->destroy_window.notify = window_light_window_destroyed;
    wl_signal_add(&xdg->events.destroy, &feedback->destroy_window);
    wl_list_insert(&server->window_light_feedbacks, &feedback->link);
    wl_resource_set_user_data(resource, feedback);
}

static const struct mainline_window_light_manager_v1_interface window_light_manager_impl = {
    .destroy = window_light_destroy,
    .get_feedback = window_light_get_feedback,
};

static void window_light_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id) {
    struct wl_resource *resource = wl_resource_create(client, &mainline_window_light_manager_v1_interface, 1, id);
    if (!resource) {
        wl_client_post_no_memory(client);
        return;
    }
    wl_resource_set_implementation(resource, &window_light_manager_impl, data, NULL);
}

static void window_light_init(struct mainline_server *server) {
    wl_list_init(&server->window_light_feedbacks);
    if (!server->mobile) {
        server->window_light_global = wl_global_create(server->wl_display,
            &mainline_window_light_manager_v1_interface, 1, server, window_light_bind);
    }
}

static wl_fixed_t window_light_limit(double value, double limit) {
    return wl_fixed_from_double(value > limit ? limit : value < -limit ? -limit : value);
}

static void window_light_reset(struct window_light_feedback *feedback, uint64_t now) {
    if (now < feedback->expires_at) {
        mainline_window_light_feedback_v1_send_reset(feedback->resource);
    }
    feedback->expires_at = 0;
}

static void window_light_sample(struct mainline_server *server) {
    if (wl_list_empty(&server->window_light_feedbacks)) {
        return;
    }
    uint64_t now = window_motion_clock();
    struct window_light_feedback *feedback;
    wl_list_for_each(feedback, &server->window_light_feedbacks, link) {
        struct mainline_toplevel *window = feedback->window;
        struct wlr_xdg_toplevel *xdg = window->xdg_toplevel;
        int x, y;
        if (server->locked || window->minimized || window->fullscreen ||
                !xdg->base->surface->mapped || !window_light_app(xdg->app_id) ||
                !wlr_scene_node_coords(&window->scene_tree->node, &x, &y)) {
            feedback->positioned = false;
            window_light_reset(feedback, now);
            continue;
        }
        struct wlr_box shown = window_geometry_shown(window);
        double center_x = shown.x + shown.width / 2.0;
        double center_y = shown.y + shown.height / 2.0;
        /* A centered resize changes the extent of the glass even when its
         * center stays fixed. Include part of the edge's displacement. */
        double dx = center_x - feedback->x + (shown.width - feedback->width) * .25;
        double dy = center_y - feedback->y + (shown.height - feedback->height) * .25;
        feedback->x = center_x;
        feedback->y = center_y;
        feedback->width = shown.width;
        feedback->height = shown.height;
        if (!feedback->positioned) {
            feedback->positioned = true;
            feedback->moved_at = 0;
            continue;
        }
        if (dx == 0 && dy == 0) {
            continue;
        }

        struct wlr_output *output = wlr_output_layout_output_at(server->output_layout, center_x, center_y);
        if (!output && window->output) {
            output = window->output->wlr_output;
        }
        if (!output) {
            continue;
        }
        struct wlr_box area;
        wlr_output_layout_get_box(server->output_layout, output, &area);
        if (area.width <= 0 || area.height <= 0) {
            continue;
        }

        /* Recheck the shared transition preferences when a move starts and
         * periodically during long moves. Idle frames never read settings. */
        uint64_t interval = now - feedback->moved_at;
        if (interval >= WINDOW_LIGHT_POLICY_MS || now - feedback->checked_at >= WINDOW_LIGHT_POLICY_MS) {
            unsigned duration = window_motion_duration(window);
            feedback->checked_at = now;
            unsigned settle = duration ? duration + 72 : 0;
            if (settle && settle < WINDOW_LIGHT_MIN_SETTLE_MS) settle = WINDOW_LIGHT_MIN_SETTLE_MS;
            if (settle > WINDOW_LIGHT_MAX_SETTLE_MS) settle = WINDOW_LIGHT_MAX_SETTLE_MS;
            feedback->settle_ms = settle;
        }
        feedback->moved_at = now;
        if (!feedback->settle_ms) {
            window_light_reset(feedback, now);
            continue;
        }
        /* A lone displacement after idle should have a bounded impulse as
         * well. Continuous samples use the elapsed frame interval. */
        double speed = 1000.0 / (interval < 8 ? 8 : interval > 50 ? 50 : interval);
        mainline_window_light_feedback_v1_send_motion(feedback->resource,
            window_light_limit(2 * (center_x - area.x) / area.width - 1, 1),
            window_light_limit(2 * (center_y - area.y) / area.height - 1, 1),
            window_light_limit(speed * dx / area.width, 4),
            window_light_limit(speed * dy / area.height, 4), feedback->settle_ms);
        feedback->expires_at = now + feedback->settle_ms;
    }
}

#endif
