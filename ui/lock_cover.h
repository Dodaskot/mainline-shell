/* SPDX-License-Identifier: MIT */
#include "lock_status.h"
#include "font_data.h"
#include "clock_font.h"

typedef struct {
    GtkWidget *pages, *view, *entry, *body, *button, *summary, *status_clock, *keyboard_toggle;
    gboolean mobile;
    int lift;
} LockCover;

static gboolean draw_lock_clock(GtkWidget *widget, cairo_t *cr, gpointer data) {
    (void)data;
    const char *time = gtk_label_get_text(GTK_LABEL(widget));
    if (!*time || time[strspn(time, "0123456789:")]) return FALSE;
    double advance = 0;
    for (const char *c = time; *c; c++)
        advance += clock_glyphs[*c == ':' ? 10 : *c - '0'].advance / 64.0;
    int width = gtk_widget_get_allocated_width(widget);
    int height = gtk_widget_get_allocated_height(widget);
    double scale = MIN((width - 8) / advance, (double)height / CLOCK_GLYPH_HEIGHT);
    if (scale <= 0) return TRUE;

    GdkRGBA ink;
    gtk_style_context_get_color(gtk_widget_get_style_context(widget), gtk_widget_get_state_flags(widget), &ink);
    cairo_save(cr);
    gdk_cairo_set_source_rgba(cr, &ink);
    cairo_translate(cr, (width - advance * scale) / 2, (height - CLOCK_GLYPH_HEIGHT * scale) / 2);
    cairo_scale(cr, scale, scale);
    double pen = 0;
    for (const char *c = time; *c; c++) {
        const Glyph *glyph = &clock_glyphs[*c == ':' ? 10 : *c - '0'];
        cairo_surface_t *mask = cairo_image_surface_create(CAIRO_FORMAT_A8, glyph->w, glyph->h);
        if (cairo_surface_status(mask) == CAIRO_STATUS_SUCCESS) {
            unsigned char *pixels = cairo_image_surface_get_data(mask);
            int stride = cairo_image_surface_get_stride(mask);
            for (int y = 0; y < glyph->h; y++)
                memcpy(pixels + y * stride, clock_font_alpha + glyph->off + y * glyph->w, glyph->w);
            cairo_surface_mark_dirty(mask);
            cairo_mask_surface(cr, mask, pen + glyph->x, glyph->y);
        }
        cairo_surface_destroy(mask);
        pen += glyph->advance / 64.0;
    }
    cairo_restore(cr);
    return TRUE;
}

static gboolean draw_cover_symbol(GtkWidget *widget, cairo_t *cr, gpointer data) {
    GdkRGBA ink;
    gtk_style_context_get_color(gtk_widget_get_style_context(widget), gtk_widget_get_state_flags(widget), &ink);
    gdk_cairo_set_source_rgba(cr, &ink);
    int width = gtk_widget_get_allocated_width(widget), height = gtk_widget_get_allocated_height(widget);
    double size = MIN(width, height);
    if (size <= 0) return FALSE;
    cairo_save(cr);
    cairo_translate(cr, (width - size) / 2, (height - size) / 2);
    cairo_scale(cr, size / 48, size / 48);
    cairo_set_line_width(cr, 2.8);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    if (GPOINTER_TO_INT(data) == 2) {
        cairo_move_to(cr, 29, 12);
        cairo_line_to(cr, 17, 24);
        cairo_line_to(cr, 29, 36);
    } else if (data) {
        cairo_move_to(cr, 9, 31);
        cairo_line_to(cr, 24, 16);
        cairo_line_to(cr, 39, 31);
    } else {
        cairo_rectangle(cr, 10, 22, 28, 20);
        cairo_move_to(cr, 14, 22);
        cairo_arc(cr, 24, 17, 10, G_PI, 2 * G_PI);
        cairo_line_to(cr, 34, 22);
    }
    cairo_stroke(cr);
    cairo_restore(cr);
    return FALSE;
}

static gboolean cover_moves(GtkWidget *widget) {
    gboolean enabled = FALSE;
    g_object_get(gtk_widget_get_settings(widget), "gtk-enable-animations", &enabled, NULL);
    return enabled && g_strcmp0(g_getenv("MAINLINE_SHELL_LOCK_REDUCED_MOTION"), "1") != 0;
}

static gboolean daylight_desktop_lock(void) {
    return g_strcmp0(g_getenv("MAINLINE_SHELL_DAYLIGHT_LOCK"), "1") == 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_DIRECT"), "1") == 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_DESKTOP"), "1") == 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_SESSION_PROFILE"), "mobile") != 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_ANDROID_PREVIEW"), "1") != 0;
}

/* The PC session's lock in either theme: an account card over the backdrop. */
static gboolean desktop_lock(void) {
    return g_strcmp0(g_getenv("MAINLINE_SHELL_DIRECT"), "1") == 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_DESKTOP"), "1") == 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_SESSION_PROFILE"), "mobile") != 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_ANDROID_PREVIEW"), "1") != 0;
}

static gboolean direct_mobile_lock(void) {
    return g_strcmp0(g_getenv("MAINLINE_SHELL_DIRECT"), "1") == 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_SESSION_PROFILE"), "mobile") == 0 &&
           g_strcmp0(g_getenv("MAINLINE_SHELL_ANDROID_PREVIEW"), "1") != 0;
}

static void update_cover_date(GtkLabel *clock, GParamSpec *property, gpointer data) {
    (void)clock;
    (void)property;
    GtkLabel *calendar = data;
    const struct LockLabels *labels = g_object_get_data(G_OBJECT(calendar), "lock-calendar-labels");
    g_autoptr(GDateTime) now = g_date_time_new_now_local();
    if (!now) return;
    g_autofree char *date = g_strdup_printf(labels->date_format,
        labels->weekdays[g_date_time_get_day_of_week(now) - 1], g_date_time_get_day_of_month(now),
        labels->months[g_date_time_get_month(now) - 1]);
    gtk_label_set_text(calendar, date);
}

static void open_lock_entry(GtkButton *button, gpointer data) {
    (void)button;
    LockCover *cover = data;
    gtk_stack_set_transition_duration(GTK_STACK(cover->pages), cover_moves(cover->pages) ? 180 : 0);
    gtk_stack_set_transition_type(GTK_STACK(cover->pages), GTK_STACK_TRANSITION_TYPE_SLIDE_UP);
    gtk_stack_set_visible_child_name(GTK_STACK(cover->pages), "authentication");
    gtk_widget_show(cover->status_clock);
    gtk_widget_set_can_focus(cover->entry, TRUE);
    gtk_revealer_set_transition_duration(GTK_REVEALER(cover->body), cover_moves(cover->pages) ? 180 : 0);
    gtk_revealer_set_reveal_child(GTK_REVEALER(cover->body), TRUE);
    gtk_entry_grab_focus_without_selecting(GTK_ENTRY(cover->entry));
}

static void position_cover(LockCover *cover, int height) {
    if (cover->mobile)
        gtk_widget_set_margin_top(cover->summary, MAX(0, height / 10 - cover->lift));
    else
        gtk_widget_set_margin_bottom(cover->summary, cover->lift);
    gtk_widget_set_margin_bottom(cover->button, 18 + cover->lift / 6);
}

static void lock_cover_drag_update(GtkGestureDrag *drag, double x, double y, gpointer data) {
    (void)drag;
    LockCover *cover = data;
    if (cover_moves(cover->pages)) {
        cover->lift = x > y && x < -y ? (int)MIN(96, -y * .75) : 0;
        position_cover(cover, gtk_widget_get_allocated_height(cover->view));
    }
}

static void reset_cover_drag(GtkGesture *gesture, GdkEventSequence *sequence, gpointer data) {
    (void)gesture;
    (void)sequence;
    LockCover *cover = data;
    cover->lift = 0;
    position_cover(cover, gtk_widget_get_allocated_height(cover->view));
}

static void lock_cover_drag(GtkGestureDrag *drag, double x, double y, gpointer data) {
    reset_cover_drag(GTK_GESTURE(drag), NULL, data);
    if (y <= -44 && x > y && x < -y)
        open_lock_entry(NULL, data);
}

/* Back to the clock: whatever was typed is dropped, never kept for the next visit. */
static gboolean close_lock_entry(LockCover *cover) {
    if (!gtk_widget_is_sensitive(cover->entry))
        return FALSE;
    GtkEntry *entry = GTK_ENTRY(cover->entry);
    gtk_entry_set_text(entry, "");
    gtk_entry_set_visibility(entry, FALSE);
    gtk_entry_set_icon_from_icon_name(entry, GTK_ENTRY_ICON_SECONDARY, "view-reveal-symbolic");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cover->keyboard_toggle), FALSE);
    gtk_widget_set_can_focus(cover->entry, FALSE);
    gtk_widget_hide(cover->status_clock);
    gtk_stack_set_transition_type(GTK_STACK(cover->pages), GTK_STACK_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_stack_set_visible_child_name(GTK_STACK(cover->pages), "cover");
    gtk_widget_grab_focus(cover->button);
    return TRUE;
}

static void close_lock_entry_clicked(GtkButton *button, gpointer data) {
    (void)button;
    close_lock_entry(data);
}

static gboolean lock_cover_key(GtkWidget *window, GdkEventKey *event, gpointer data) {
    (void)window;
    LockCover *cover = g_object_get_data(G_OBJECT(data), "mainline-lock-cover");
    if (g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(cover->pages)), "authentication")) {
        if (event->keyval != GDK_KEY_Return && event->keyval != GDK_KEY_KP_Enter &&
            event->keyval != GDK_KEY_space && event->keyval != GDK_KEY_Up)
            return FALSE;
        open_lock_entry(NULL, cover);
        return TRUE;
    }
    return event->keyval == GDK_KEY_Escape && close_lock_entry(cover);
}

static void lock_cover_size(GtkWidget *widget, GtkAllocation *size, gpointer data) {
    position_cover(data, size->height);
    GtkStyleContext *style = gtk_widget_get_style_context(widget);
    LockCover *cover = data;
    /* A turned phone keeps the cover inside its short side: an oversized lock surface is fatal. */
    gboolean compact = size->width < 400 || size->height < 470 ||
                       (cover->mobile && size->width > size->height && size->height < 640);
    if (compact == gtk_style_context_has_class(style, "compact-cover"))
        return;
    if (compact) gtk_style_context_add_class(style, "compact-cover");
    else gtk_style_context_remove_class(style, "compact-cover");
}

static void add_desktop_lock_heading(GtkWidget *info, GtkWidget *clock, const struct LockLabels *labels) {
    GtkWidget *heading = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *mark = gtk_drawing_area_new();
    gtk_widget_set_name(mark, "desktop-lock-auth-mark");
    gtk_widget_set_size_request(mark, 28, 28);
    g_signal_connect(mark, "draw", G_CALLBACK(draw_cover_symbol), NULL);
    gtk_box_pack_start(GTK_BOX(heading), mark, FALSE, FALSE, 0);

    GtkWidget *digits = gtk_label_new(NULL);
    gtk_widget_set_name(digits, "desktop-lock-auth-clock");
    g_object_bind_property(clock, "label", digits, "label", G_BINDING_SYNC_CREATE);
    gtk_box_pack_start(GTK_BOX(heading), digits, FALSE, FALSE, 0);

    GtkWidget *date = gtk_label_new(NULL);
    gtk_widget_set_name(date, "desktop-lock-auth-date");
    gtk_label_set_line_wrap(GTK_LABEL(date), TRUE);
    gtk_label_set_justify(GTK_LABEL(date), GTK_JUSTIFY_CENTER);
    g_object_set_data(G_OBJECT(date), "lock-calendar-labels", (gpointer)labels);
    g_signal_connect_object(clock, "notify::label", G_CALLBACK(update_cover_date), date, 0);
    update_cover_date(GTK_LABEL(clock), NULL, date);
    gtk_box_pack_start(GTK_BOX(heading), date, FALSE, FALSE, 0);

    GtkBox *content = GTK_BOX(gtk_widget_get_parent(info));
    gtk_box_set_spacing(content, 22);
    gtk_box_pack_start(content, heading, FALSE, FALSE, 0);
    gtk_box_reorder_child(content, heading, 0);
}

static void reveal_mobile_lock_field(GtkWidget *scroll, GtkAllocation *allocation, GtkWidget *entry) {
    /* A resized viewport may hide an already focused entry. Scroll once per
     * height change, and let the user navigate the rest of the form normally. */
    if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(scroll), "lock-viewport-height")) == allocation->height)
        return;
    g_object_set_data(G_OBJECT(scroll), "lock-viewport-height", GINT_TO_POINTER(allocation->height));
    if (!gtk_widget_get_mapped(entry)) return;
    GtkWidget *viewport = gtk_bin_get_child(GTK_BIN(scroll));
    int x, y;
    if (!viewport || !gtk_widget_translate_coordinates(entry, viewport, 0, 0, &x, &y)) return;

    GtkAdjustment *vertical = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll));
    double top = gtk_adjustment_get_value(vertical) + y;
    double bottom = top + gtk_widget_get_allocated_height(entry);
    GtkWidget *unlock = named_child(gtk_widget_get_parent(entry), "unlock-button");
    int button_y;
    if (unlock && gtk_widget_translate_coordinates(unlock, viewport, 0, 0, &x, &button_y)) {
        int through_button = button_y - y + gtk_widget_get_allocated_height(unlock);
        if (through_button <= gtk_adjustment_get_page_size(vertical))
            bottom = top + through_button;
    }
    gtk_adjustment_clamp_page(vertical, top, bottom);
}

static LockCover *add_lock_cover(GtkWidget *window, GtkWidget *entry, GtkWidget *grid,
                                 GtkWidget *keyboard_toggle, GtkWidget *keys,
                                 const struct LockLabels *labels) {
    gboolean mobile = g_strcmp0(g_getenv("MAINLINE_SHELL_SESSION_PROFILE"), "mobile") == 0;
    gboolean desktop = g_strcmp0(g_getenv("MAINLINE_SHELL_DESKTOP"), "1") == 0;
    if (g_strcmp0(g_getenv("MAINLINE_SHELL_DIRECT"), "1") != 0 ||
        (!mobile && !desktop) ||
        g_strcmp0(g_getenv("MAINLINE_SHELL_ANDROID_PREVIEW"), "1") == 0)
        return NULL;
    GtkWidget *root = named_child(window, "window-box");
    GtkWidget *scroll = named_child(window, "lock-scroll");
    GtkWidget *info = named_child(window, "info-box");
    GtkWidget *clock = named_child(window, "clock-label");
    GtkWidget *body = gtk_widget_get_parent(grid);
    if (!GTK_IS_BOX(root) || !GTK_IS_SCROLLED_WINDOW(scroll) || gtk_widget_get_parent(scroll) != root ||
        !GTK_IS_BOX(info) || !GTK_IS_LABEL(clock) || !GTK_IS_REVEALER(body))
        return NULL;

    LockCover *cover = g_new0(LockCover, 1);
    cover->mobile = mobile;
    cover->entry = entry;
    cover->body = body;
    cover->keyboard_toggle = keyboard_toggle;
    cover->pages = gtk_stack_new();
    gtk_stack_set_homogeneous(GTK_STACK(cover->pages), FALSE);
    g_object_set_data_full(G_OBJECT(cover->pages), "mainline-lock-cover", cover, g_free);

    gtk_orientable_set_orientation(GTK_ORIENTABLE(root), GTK_ORIENTATION_VERTICAL);
    g_object_ref(scroll);
    gtk_container_remove(GTK_CONTAINER(root), scroll);
    gboolean mobile_daylight = mobile && g_strcmp0(g_getenv("MAINLINE_SHELL_DAYLIGHT_LOCK"), "1") == 0;
    if (mobile) {
        GtkStyleContext *style = gtk_widget_get_style_context(window);
        gtk_style_context_add_class(style, "mainline-mobile-lock");
        if (mobile_daylight) gtk_style_context_add_class(style, "mainline-mobile-daylight-lock");
        GtkWidget *authentication = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        /* As on the Recovery password page: a round back button returns to the clock. */
        GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_name(header, "mobile-lock-header");
        GtkWidget *back = gtk_button_new();
        gtk_widget_set_name(back, "mobile-lock-back");
        atk_object_set_name(gtk_widget_get_accessible(back), labels->back);
        gtk_widget_set_tooltip_text(back, labels->back);
        GtkWidget *arrow = gtk_drawing_area_new();
        gtk_widget_set_size_request(arrow, 26, 26);
        g_signal_connect(arrow, "draw", G_CALLBACK(draw_cover_symbol), GINT_TO_POINTER(2));
        gtk_container_add(GTK_CONTAINER(back), arrow);
        g_signal_connect(back, "clicked", G_CALLBACK(close_lock_entry_clicked), cover);
        gtk_box_pack_start(GTK_BOX(header), back, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(authentication), header, FALSE, FALSE, 0);
        gtk_widget_show_all(header);
        /* The previous output's centering margins must not become the lock
         * surface's minimum width while the compositor rotates a display. */
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_EXTERNAL, GTK_POLICY_AUTOMATIC);
        g_signal_connect_object(scroll, "size-allocate", G_CALLBACK(reveal_mobile_lock_field), entry,
                                G_CONNECT_AFTER);
        gtk_box_pack_start(GTK_BOX(authentication), scroll, TRUE, TRUE, 0);
        g_object_ref(keys);
        gtk_container_remove(GTK_CONTAINER(grid), keys);
        gtk_widget_set_margin_start(keys, 8);
        gtk_widget_set_margin_end(keys, 8);
        gtk_box_pack_end(GTK_BOX(authentication), keys, FALSE, FALSE, 0);
        g_object_unref(keys);
        gtk_stack_add_named(GTK_STACK(cover->pages), authentication, "authentication");
        gtk_widget_show(authentication);
        GtkStyleContext *form = gtk_widget_get_style_context(grid);
        gtk_style_context_add_class(form, "mainline-lock-auth");
        gtk_style_context_add_class(form, "mobile-lock-card");
    } else {
        gtk_stack_add_named(GTK_STACK(cover->pages), scroll, "authentication");
    }
    g_object_unref(scroll);
    gtk_widget_set_no_show_all(info, TRUE);
    gtk_widget_hide(info);
    gboolean daylight = daylight_desktop_lock();
    if (desktop_lock()) {
        GtkStyleContext *style = gtk_widget_get_style_context(window);
        gtk_style_context_add_class(style, "mainline-desktop-lock");
        if (daylight) gtk_style_context_add_class(style, "mainline-daylight-lock");
        GdkSeat *seat = gdk_display_get_default_seat(gtk_widget_get_display(window));
        if (seat && (gdk_seat_get_capabilities(seat) & GDK_SEAT_CAPABILITY_TOUCH))
            gtk_style_context_add_class(style, "desktop-lock-touch");
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
        add_desktop_lock_heading(info, clock, labels);
    }

    GtkWidget *status = lock_status_bar(clock, &cover->status_clock);
    gtk_box_pack_start(GTK_BOX(root), status, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), cover->pages, TRUE, TRUE, 0);

    GtkWidget *view = gtk_grid_new();
    cover->view = view;
    gtk_widget_set_name(view, mobile ? "mobile-lock-cover" : "desktop-lock-cover");
    if (!mobile) gtk_style_context_add_class(gtk_widget_get_style_context(view), "desktop-cover");
    gtk_grid_set_row_homogeneous(GTK_GRID(view), TRUE);
    GtkWidget *summary = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    cover->summary = summary;
    gtk_widget_set_hexpand(summary, TRUE);
    gtk_widget_set_valign(summary, mobile ? GTK_ALIGN_START : GTK_ALIGN_CENTER);
    gtk_grid_attach(GTK_GRID(view), summary, 0, 0, 1, 2);

    GtkWidget *icon = gtk_drawing_area_new();
    gtk_widget_set_name(icon, "lock-cover-mark");
    gtk_widget_set_size_request(icon, 34, 34);
    g_signal_connect(icon, "draw", G_CALLBACK(draw_cover_symbol), NULL);
    gtk_box_pack_start(GTK_BOX(summary), icon, FALSE, FALSE, 0);
    GtkWidget *digits = gtk_label_new(NULL);
    gtk_widget_set_name(digits, "mobile-lock-clock");
    g_object_bind_property(clock, "label", digits, "label", G_BINDING_SYNC_CREATE);
    if (!daylight) g_signal_connect(digits, "draw", G_CALLBACK(draw_lock_clock), NULL);
    if (mobile) {
        /* Recovery's cover: the time rests on a soft, blurred tint below the lock. */
        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_set_name(card, "mobile-lock-clock-card");
        gtk_style_context_add_class(gtk_widget_get_style_context(card), "mobile-lock-clock-card");
        gtk_widget_set_halign(card, GTK_ALIGN_FILL);
        gtk_box_pack_start(GTK_BOX(card), digits, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(summary), card, FALSE, FALSE, 0);
    } else {
        gtk_box_pack_start(GTK_BOX(summary), digits, FALSE, FALSE, 0);
    }
    GtkWidget *calendar = gtk_label_new(NULL);
    gtk_widget_set_name(calendar, "mobile-lock-date");
    gtk_label_set_line_wrap(GTK_LABEL(calendar), TRUE);
    gtk_label_set_justify(GTK_LABEL(calendar), GTK_JUSTIFY_CENTER);
    if (mobile) gtk_label_set_max_width_chars(GTK_LABEL(calendar), 30);
    g_object_set_data(G_OBJECT(calendar), "lock-calendar-labels", (gpointer)labels);
    g_signal_connect_object(clock, "notify::label", G_CALLBACK(update_cover_date), calendar, 0);
    update_cover_date(GTK_LABEL(clock), NULL, calendar);
    gtk_box_pack_start(GTK_BOX(summary), calendar, FALSE, FALSE, 0);

    const char *prompt = mobile ? labels->swipe : labels->enter_password;
    cover->button = gtk_button_new();
    gtk_widget_set_name(cover->button, "mobile-lock-open");
    atk_object_set_name(gtk_widget_get_accessible(cover->button), prompt);
    GtkWidget *button_content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    GtkWidget *chevron = gtk_drawing_area_new();
    gtk_widget_set_size_request(chevron, mobile ? 38 : 24, mobile ? 32 : 20);
    g_signal_connect(chevron, "draw", G_CALLBACK(draw_cover_symbol), GINT_TO_POINTER(1));
    gtk_box_pack_start(GTK_BOX(button_content), chevron, FALSE, FALSE, 0);
    GtkWidget *hint = gtk_label_new(prompt);
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_justify(GTK_LABEL(hint), GTK_JUSTIFY_CENTER);
    gtk_box_pack_start(GTK_BOX(button_content), hint, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(cover->button), button_content);
    gtk_widget_set_halign(cover->button, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(cover->button, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(cover->button, 18);
    gtk_grid_attach(GTK_GRID(view), cover->button, 0, 2, 1, 1);
    g_signal_connect(cover->button, "clicked", G_CALLBACK(open_lock_entry), cover);

    GtkWidget *cover_input = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(cover_input), FALSE);
    gtk_container_add(GTK_CONTAINER(cover_input), view);
    GtkGesture *swipe = gtk_gesture_drag_new(cover_input);
    g_signal_connect(swipe, "cancel", G_CALLBACK(reset_cover_drag), cover);
    g_signal_connect(swipe, "drag-update", G_CALLBACK(lock_cover_drag_update), cover);
    g_signal_connect(swipe, "drag-end", G_CALLBACK(lock_cover_drag), cover);
    g_object_set_data_full(G_OBJECT(cover_input), "mainline-lock-swipe", swipe, g_object_unref);
    g_signal_connect(view, "size-allocate", G_CALLBACK(lock_cover_size), cover);
    g_signal_connect_object(window, "key-press-event", G_CALLBACK(lock_cover_key), cover->pages, 0);

    gtk_stack_add_named(GTK_STACK(cover->pages), cover_input, "cover");
    gtk_widget_show(cover_input);
    gtk_stack_set_visible_child(GTK_STACK(cover->pages), cover_input);
    gtk_widget_set_can_focus(entry, FALSE);
    return cover;
}
