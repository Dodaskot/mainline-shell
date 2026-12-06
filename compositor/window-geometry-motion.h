/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_WINDOW_GEOMETRY_MOTION_H
#define MAINLINE_WINDOW_GEOMETRY_MOTION_H

enum {
    WINDOW_GEOMETRY_MAX_WINDOWS = 8,
    WINDOW_GEOMETRY_MAX_BUFFERS = 32,
    WINDOW_GEOMETRY_COMMIT_GRACE_MS = 240,
};

struct window_geometry_view {
    struct mainline_output *output;
    struct wlr_box shown;
};

struct window_geometry_motion {
    struct wl_list link;
    struct mainline_toplevel *window;
    struct mainline_output *output;
    struct wlr_box from, target, shown, next;
    double initial_velocity[4], velocity[4]; /* x, y, width and height in logical pixels per ms */
    uint64_t started, paused;
    unsigned duration;
    uint32_t serial;
    bool finishing, transfer, awaiting_x11_commit;
    size_t view_count;
    struct window_geometry_view views[];
};

struct window_geometry_buffer {
    struct wlr_scene_buffer *buffer;
    int x, y, width, height;
    double scale_x, scale_y;
    void *data;
    wlr_scene_buffer_point_accepts_input_func_t accepts_input;
    struct wl_list output_updates;
    bool quiet_output_updates;
};

struct window_geometry_frame {
    struct window_geometry_buffer buffers[WINDOW_GEOMETRY_MAX_WINDOWS * WINDOW_GEOMETRY_MAX_BUFFERS];
    size_t count;
};

struct window_geometry_mapping {
    double x, y;
};

static void window_geometry_stop(struct mainline_toplevel *window) {
    struct window_geometry_motion *motion = window->geometry_motion;
    if (!motion) {
        return;
    }
    window->geometry_motion = NULL;
    wl_list_remove(&motion->link);
    if (motion->transfer) {
        for (size_t i = 0; i < motion->view_count; i++) {
            struct mainline_output *output = motion->views[i].output;
            if (output && output->wlr_output->enabled) {
                wlr_output_schedule_frame(output->wlr_output);
            }
        }
    }
    free(motion);
    if (window->caption) {
        window_decoration_draw_at(window, false, 0);
    }
}

static void window_geometry_output_removed(struct mainline_output *output) {
    struct window_geometry_motion *motion, *next;
    wl_list_for_each_safe(motion, next, &output->server->geometry_motions, link) {
        for (size_t i = 0; i < motion->view_count; i++) {
            if (motion->views[i].output == output) {
                motion->views[i].output = NULL;
                window_geometry_stop(motion->window);
                break;
            }
        }
    }
}

static void window_geometry_reset(struct mainline_server *server) {
    struct window_geometry_motion *motion, *next;
    wl_list_for_each_safe(motion, next, &server->geometry_motions, link) {
        window_geometry_stop(motion->window);
    }
}

static struct wlr_box window_geometry_positioned(const struct mainline_toplevel *window) {
    struct wlr_box box = window_geometry(window);
    wlr_scene_node_coords(&window->scene_tree->node, &box.x, &box.y);
    return box;
}

static struct wlr_box window_geometry_shown(const struct mainline_toplevel *window) {
    return window->geometry_motion ? window->geometry_motion->shown : window_geometry_positioned(window);
}

static bool window_geometry_has_contact(struct mainline_server *server) {
    return server->caption_press || server->seat->pointer_state.button_count ||
        wlr_seat_touch_num_points(server->seat) != 0;
}

static struct window_geometry_view *window_geometry_view(struct window_geometry_motion *motion,
        const struct mainline_output *output) {
    for (size_t i = 0; i < motion->view_count; i++) {
        if (motion->views[i].output == output) {
            return &motion->views[i];
        }
    }
    return NULL;
}

static struct mainline_output *window_geometry_output_at(struct mainline_server *server, double x, double y) {
    return find_output(server, wlr_output_layout_output_at(server->output_layout, x, y));
}

static void window_geometry_schedule(struct window_geometry_motion *motion) {
    for (size_t i = 0; i < motion->view_count; i++) {
        struct window_geometry_view *view = &motion->views[i];
        if (view->output->wlr_output->enabled &&
                (motion->finishing || !wlr_box_equal(&view->shown, &motion->next))) {
            wlr_output_schedule_frame(view->output->wlr_output);
        }
    }
}

#ifdef MAINLINE_HAS_XWAYLAND
static void geometry_check_x11_popup(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
    struct wlr_scene_surface *scene = wlr_scene_surface_try_from_buffer(buffer);
    if (scene) {
        struct wlr_xwayland_surface *x11 = wlr_xwayland_surface_try_from_wlr_surface(
            wlr_surface_get_root_surface(scene->surface));
        if (x11 && x11->override_redirect) {
            *(bool *)data = true;
        }
    }
}
#endif

static void window_geometry_begin(struct mainline_toplevel *window, struct wlr_box from, bool transfer) {
    double velocity[4]={0};
    if (window->geometry_motion && !window->geometry_motion->finishing) {
        memcpy(velocity, window->geometry_motion->velocity, sizeof(velocity));
    }
    window_geometry_stop(window);
    struct mainline_server *server = window->server;
    if (!window_initialized(window) || !workspace_window_visible(window) || !window->output ||
            from.width <= 0 || from.height <= 0 ||
            wl_list_length(&server->geometry_motions) >= WINDOW_GEOMETRY_MAX_WINDOWS) {
        return;
    }
    unsigned duration = window_motion_duration(window);
    if (!duration || window_geometry_has_contact(server)) {
        return;
    }
#ifdef MAINLINE_HAS_XWAYLAND
    if (window->x11) {
        bool popup = false;
        wlr_scene_node_for_each_buffer(&window->scene_tree->node, geometry_check_x11_popup, &popup);
        if (popup) {
            return;
        }
    }
#endif
    struct wlr_box target = window_requested_geometry(window);
    if (window->restore_pending) {
        int x, y;
        wlr_scene_node_coords(&window->scene_tree->node.parent->node, &x, &y);
        target.x = x + window->pending_geometry.x;
        target.y = y + window->pending_geometry.y;
    } else {
        wlr_scene_node_coords(&window->scene_tree->node, &target.x, &target.y);
    }
    if (wlr_box_equal(&from, &target) || target.width <= 0 || target.height <= 0) {
        return;
    }
    size_t capacity = transfer ? (size_t)wl_list_length(&server->outputs) : 1;
    struct window_geometry_motion *motion = calloc(1, sizeof(*motion) + capacity * sizeof(motion->views[0]));
    if (!motion) {
        return;
    }
    window_transition_finish(window->transition);
    struct wlr_box committed = window_geometry_positioned(window);
    bool size_pending = committed.width != target.width || committed.height != target.height;
    *motion = (struct window_geometry_motion){
        .window = window, .output = window->output, .from = from, .target = target,
        .shown = from, .next = from, .started = window_motion_clock(), .duration = duration,
        .serial = window->xdg_toplevel && (!transfer || size_pending)
            ? window->xdg_toplevel->base->scheduled_serial : 0,
        .transfer = transfer,
        .awaiting_x11_commit = !window->xdg_toplevel && size_pending,
    };
    memcpy(motion->initial_velocity, velocity, sizeof(velocity));
    memcpy(motion->velocity, velocity, sizeof(velocity));
    struct mainline_output *output;
    wl_list_for_each(output, &server->outputs, link) {
        if (transfer || output == window->output) {
            motion->views[motion->view_count++] = (struct window_geometry_view){output, from};
        }
    }
    window->geometry_motion = motion;
    wl_list_insert(&server->geometry_motions, &motion->link);
    wlr_output_schedule_frame(window->output->wlr_output);
    wl_event_source_timer_update(server->transition_timer, WINDOW_MOTION_TICK_MS);
}

static struct wlr_box window_geometry_sample(struct window_geometry_motion *motion, double progress) {
    double square=progress*progress;
    double ease=square*(3-2*progress);
    double tangent=progress*(1-progress)*(1-progress);
    double ease_rate=6*progress*(1-progress)/motion->duration;
    double tangent_rate=(1-progress)*(1-3*progress);
    const struct wlr_box from=motion->from, to=motion->target;
    const int origin[]={from.x,from.y,from.width,from.height};
    const int target[]={to.x,to.y,to.width,to.height};
    int next[4];
    for (size_t i=0; i<4; i++) {
        double delta=(double)target[i]-origin[i];
        double velocity=motion->initial_velocity[i];
        next[i]=(int)lround(origin[i]+delta*ease+velocity*motion->duration*tangent);
        motion->velocity[i]=delta*ease_rate+velocity*tangent_rate;
    }
    return (struct wlr_box){next[0],next[1],next[2]>0?next[2]:1,next[3]>0?next[3]:1};
}

static void window_geometry_tick(struct mainline_server *server, uint64_t now) {
    const bool held = window_geometry_has_contact(server);
    struct window_geometry_motion *motion, *next;
    wl_list_for_each_safe(motion, next, &server->geometry_motions, link) {
        struct mainline_toplevel *window = motion->window;
        if (window->output != motion->output || !workspace_window_visible(window) ||
                window->fullscreen || server->locked) {
            window_geometry_stop(window);
            continue;
        }
        if (held || window->closing) {
            if (!motion->paused) {
                motion->paused = now;
            }
            continue;
        }
        if (motion->paused) {
            motion->started += now - motion->paused;
            motion->paused = 0;
        }
        uint64_t elapsed = now - motion->started;
        if (elapsed >= motion->duration) {
            memset(motion->velocity, 0, sizeof(motion->velocity));
            bool awaiting_commit = motion->serial || motion->awaiting_x11_commit;
            if (!awaiting_commit || elapsed >= motion->duration + WINDOW_GEOMETRY_COMMIT_GRACE_MS) {
                motion->next = window_geometry_positioned(window);
                motion->finishing = true;
                window_geometry_schedule(motion);
            } else if (!wlr_box_equal(&motion->next, &motion->target)) {
                motion->next = motion->target;
                window_geometry_schedule(motion);
            }
            continue;
        }
        double progress = (double)elapsed / motion->duration;
        struct wlr_box box = window_geometry_sample(motion, progress);
        if (!wlr_box_equal(&box, &motion->next)) {
            motion->next = box;
            window_geometry_schedule(motion);
        }
    }
}

static void window_geometry_commit(struct mainline_toplevel *window, uint32_t serial) {
    struct window_geometry_motion *motion = window->geometry_motion;
    if (!motion || !motion->serial || (uint32_t)(serial - motion->serial) > INT32_MAX) {
        return;
    }
    motion->serial = 0;
    struct wlr_box target = window_geometry_positioned(window);
    if (!wlr_box_equal(&target, &motion->target)) {
        /* Clients can round the requested size or choose a smaller one. */
        uint64_t now = window_motion_clock();
        uint64_t elapsed = now - motion->started;
        motion->duration = elapsed + WINDOW_MOTION_TICK_MS < motion->duration
            ? motion->duration - elapsed : WINDOW_MOTION_DEFAULT_MS / 2;
        motion->started = now;
        if (motion->paused) {
            motion->paused = now;
        }
        motion->from = motion->shown;
        motion->next = motion->shown;
        memcpy(motion->initial_velocity, motion->velocity, sizeof(motion->initial_velocity));
        motion->target = target;
        motion->finishing = false;
    }
}

#ifdef MAINLINE_HAS_XWAYLAND
static void window_geometry_x11_commit(struct mainline_toplevel *window) {
    struct window_geometry_motion *motion = window->geometry_motion;
    if (motion && motion->awaiting_x11_commit) {
        /* ConfigureNotify reports X server geometry. The Wayland buffer
         * commit supplies the logical surface size used for rendering. */
        struct wlr_box committed = window_geometry(window);
        if (committed.width == motion->target.width && committed.height == motion->target.height) {
            motion->awaiting_x11_commit = false;
        }
    }
}
#endif

static bool geometry_buffer_accepts_input(struct wlr_scene_buffer *buffer, double *sx, double *sy) {
    struct window_geometry_buffer *saved = buffer->node.data;
    *sx *= saved->scale_x;
    *sy *= saved->scale_y;
    if (!saved->accepts_input) {
        return true;
    }
    buffer->node.data = saved->data;
    bool accepts = saved->accepts_input(buffer, sx, sy);
    buffer->node.data = saved;
    return accepts;
}

struct geometry_buffer_transform {
    struct window_geometry_frame *frame;
    struct mainline_toplevel *window;
    struct wlr_box committed, view;
    int parent_x, parent_y;
    size_t start;
    bool overflow, quiet_output_updates;
};

static void window_geometry_buffer_transform(struct wlr_scene_buffer *buffer, int x, int y, void *data) {
    struct geometry_buffer_transform *transform = data;
    if (!buffer->buffer) {
        return;
    }
    struct window_geometry_frame *frame = transform->frame;
    if (frame->count - transform->start >= WINDOW_GEOMETRY_MAX_BUFFERS) {
        transform->overflow = true;
        return;
    }
    int width = buffer->dst_width, height = buffer->dst_height;
    if (!width || !height) {
        if (buffer->transform & 1) {
            width = buffer->buffer->height;
            height = buffer->buffer->width;
        } else {
            width = buffer->buffer->width;
            height = buffer->buffer->height;
        }
    }
    if (width <= 0 || height <= 0) {
        return;
    }
    const struct wlr_box committed = transform->committed, view = transform->view;
    bool caption = buffer == transform->window->caption;
    double scale_x = (double)view.width / (caption ? width : committed.width);
    double scale_y = caption ? 1 : (double)view.height / committed.height;
    double absolute_x = (double)x + transform->parent_x, absolute_y = (double)y + transform->parent_y;
    double dx = absolute_x - committed.x, dy = absolute_y - committed.y;
    double left = round(dx * scale_x), top = round(dy * scale_y);
    double dest_width = fmax(1, round((dx + width) * scale_x) - left);
    double dest_height = fmax(1, round((dy + height) * scale_y) - top);
    double node_x = buffer->node.x + (double)view.x + left - absolute_x;
    double node_y = buffer->node.y + (double)view.y + top - absolute_y;
    if (node_x < INT_MIN || node_x > INT_MAX || node_y < INT_MIN || node_y > INT_MAX ||
            dest_width > INT_MAX || dest_height > INT_MAX) {
        transform->overflow = true;
        return;
    }

    struct window_geometry_buffer *saved = &frame->buffers[frame->count++];
    *saved = (struct window_geometry_buffer){
        .buffer = buffer, .x = buffer->node.x, .y = buffer->node.y,
        .width = buffer->dst_width, .height = buffer->dst_height,
        .scale_x = (double)width / dest_width, .scale_y = (double)height / dest_height,
        .data = buffer->node.data, .accepts_input = buffer->point_accepts_input,
        .quiet_output_updates = transform->quiet_output_updates,
    };
    if (saved->quiet_output_updates) {
        /* Scene setters recompute output membership synchronously. Keep the
         * surface's canonical enter/leave and preferred scale while drawing
         * or hit-testing a transient placement. Frame callbacks still use
         * the output actually drawing the scene buffer. */
        struct wl_list *listeners = &buffer->events.outputs_update.listener_list;
        wl_list_init(&saved->output_updates);
        wl_list_insert_list(&saved->output_updates, listeners);
        wl_list_init(listeners);
    }
    buffer->node.data = saved;
    buffer->point_accepts_input = geometry_buffer_accepts_input;
    wlr_scene_node_set_position(&buffer->node, (int)node_x, (int)node_y);
    wlr_scene_buffer_set_dest_size(buffer, (int)dest_width, (int)dest_height);
}

static void window_geometry_restore(struct window_geometry_frame *frame, size_t count) {
    while (frame->count > count) {
        struct window_geometry_buffer *saved = &frame->buffers[--frame->count];
        struct wlr_scene_buffer *buffer = saved->buffer;
        buffer->node.data = saved->data;
        buffer->point_accepts_input = saved->accepts_input;
        wlr_scene_node_set_position(&buffer->node, saved->x, saved->y);
        wlr_scene_buffer_set_dest_size(buffer, saved->width, saved->height);
        if (saved->quiet_output_updates) {
            wl_list_insert_list(&buffer->events.outputs_update.listener_list, &saved->output_updates);
        }
    }
}

static bool window_geometry_transform_window(struct mainline_toplevel *window, struct wlr_box view,
        struct window_geometry_frame *frame) {
    struct geometry_buffer_transform transform = {
        .frame = frame, .window = window, .start = frame->count,
        .view = view, .committed = window_geometry_positioned(window),
        .quiet_output_updates = window->geometry_motion && window->geometry_motion->transfer,
    };
    if (transform.committed.width <= 0 || transform.committed.height <= 0 ||
            (wlr_box_equal(&transform.view, &transform.committed) &&
            (!window->caption || window->caption->dst_width == view.width))) {
        return true;
    }
    wlr_scene_node_coords(&window->scene_tree->node.parent->node, &transform.parent_x, &transform.parent_y);
    wlr_scene_node_for_each_buffer(&window->scene_tree->node, window_geometry_buffer_transform, &transform);
    if (transform.overflow) {
        window_geometry_restore(frame, transform.start);
        return false;
    }
    return true;
}

static struct wlr_scene_tree *window_visibility_snapshot(struct mainline_toplevel *window) {
    if (!window->geometry_motion) {
        return window_snapshot_create(window);
    }
    struct window_geometry_frame frame = {.count = 0};
    window_geometry_transform_window(window, window->geometry_motion->shown, &frame);
    struct wlr_scene_tree *snapshot = window_snapshot_create(window);
    window_geometry_restore(&frame, 0);
    return snapshot;
}

/* Keep logical scene positions, size negotiations and layout events independent
 * of the view used to render a frame or resolve input against that frame. */
static void window_geometry_prepare(struct mainline_server *server, struct mainline_output *output,
        struct window_geometry_frame *frame, bool render) {
    if (wl_list_empty(&server->geometry_motions)) {
        return;
    }
    struct window_geometry_motion *motion, *next;
    const bool advance = render && !window_geometry_has_contact(server);
    wl_list_for_each_safe(motion, next, &server->geometry_motions, link) {
        struct mainline_toplevel *window = motion->window;
        if (!workspace_window_visible(window)) {
            continue;
        }
        const struct window_geometry_view *presented = window_geometry_view(motion, output);
        bool update = advance && presented && !window->closing;
        struct wlr_box view = update ? motion->next : presented ? presented->shown : motion->shown;
        if (render && window->caption) {
            /* Repaint the title and vector controls at the displayed width. */
            window_decoration_draw_at(window, false, view.width);
        }
        if (!window_geometry_transform_window(window, view, frame)) {
            window_geometry_stop(window);
        }
    }
}

static void window_geometry_restore_captions(struct mainline_output *output) {
    struct window_geometry_motion *motion;
    wl_list_for_each(motion, &output->server->geometry_motions, link) {
        const struct window_geometry_view *view = window_geometry_view(motion, output);
        if (view && motion->window->caption) {
            window_decoration_draw_at(motion->window, false, view->shown.width);
        }
    }
}

static bool window_geometry_frame_committed(struct mainline_output *output) {
    struct mainline_server *server = output->server;
    if (wl_list_empty(&server->geometry_motions) || window_geometry_has_contact(server)) {
        return false;
    }
    bool changed = false;
    struct window_geometry_motion *motion, *next;
    wl_list_for_each_safe(motion, next, &server->geometry_motions, link) {
        struct window_geometry_view *view = window_geometry_view(motion, output);
        if (!view || !workspace_window_visible(motion->window) || motion->window->closing) {
            continue;
        }
        changed |= !wlr_box_equal(&motion->next, &view->shown);
        view->shown = motion->next;
        motion->shown = motion->next;
        bool settled = motion->finishing;
        for (size_t i = 0; settled && i < motion->view_count; i++) {
            const struct window_geometry_view *other = &motion->views[i];
            settled = !other->output->wlr_output->enabled || wlr_box_equal(&other->shown, &motion->next);
        }
        if (settled) {
            window_geometry_stop(motion->window);
        }
    }
    return changed;
}

static struct wlr_scene_node *scene_input_node_at(struct mainline_server *server,
        double x, double y, double *sx, double *sy) {
    if (!server->drag_icon) {
        return wlr_scene_node_at(&server->scene->tree.node, x, y, sx, sy);
    }
    /* A drag icon's subsurfaces can have input regions. Keep its entire tree
       outside hit testing without disabling and damaging it on every motion. */
    struct wlr_scene_node *layer;
    wl_list_for_each_reverse(layer, &server->scene->tree.children, link) {
        if (layer != &server->drag_icons->node) {
            struct wlr_scene_node *node = wlr_scene_node_at(layer, x, y, sx, sy);
            if (node) {
                return node;
            }
        }
    }
    return NULL;
}

static struct wlr_scene_node *window_geometry_node_at(struct mainline_server *server,
        double x, double y, double *sx, double *sy, struct window_geometry_mapping *scale) {
    if (scale) {
        *scale = (struct window_geometry_mapping){1, 1};
    }
    if (wl_list_empty(&server->geometry_motions)) {
        return scene_input_node_at(server, x, y, sx, sy);
    }
    struct window_geometry_frame frame = {.count = 0};
    window_geometry_prepare(server, window_geometry_output_at(server, x, y), &frame, false);
    struct wlr_scene_node *node = scene_input_node_at(server, x, y, sx, sy);
    if (scale && node && node->type == WLR_SCENE_NODE_BUFFER &&
            wlr_scene_buffer_from_node(node)->point_accepts_input == geometry_buffer_accepts_input) {
        const struct window_geometry_buffer *saved = node->data;
        *scale = (struct window_geometry_mapping){saved->scale_x, saved->scale_y};
    }
    window_geometry_restore(&frame, 0);
    return node;
}

#endif
