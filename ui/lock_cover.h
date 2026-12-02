/* SPDX-License-Identifier: MIT */
#include "lock_status.h"

typedef struct {
    GtkWidget *pages, *entry, *body, *button, *status_clock, *keyboard_toggle;
} MobileLockCover;

static void open_lock_entry(GtkButton *button, gpointer data) {
    (void)button;
    MobileLockCover *cover = data;
    gtk_stack_set_visible_child_name(GTK_STACK(cover->pages), "authentication");
    gtk_widget_show(cover->status_clock);
    gtk_widget_set_can_focus(cover->entry, TRUE);
    gtk_revealer_set_reveal_child(GTK_REVEALER(cover->body), TRUE);
    gtk_entry_grab_focus_without_selecting(GTK_ENTRY(cover->entry));
}

static void lock_cover_drag(GtkGestureDrag *drag, double x, double y, gpointer data) {
    (void)drag;
    if (y <= -44 && x > y && x < -y)
        open_lock_entry(NULL, data);
}

static gboolean lock_cover_escape(GtkWidget *window, GdkEventKey *event, gpointer data) {
    (void)window;
    MobileLockCover *cover = g_object_get_data(G_OBJECT(data), "mainline-mobile-cover");
    if (event->keyval != GDK_KEY_Escape ||
        g_strcmp0(gtk_stack_get_visible_child_name(GTK_STACK(cover->pages)), "authentication") ||
        !gtk_widget_is_sensitive(cover->entry))
        return FALSE;
    GtkEntry *entry = GTK_ENTRY(cover->entry);
    gtk_entry_set_text(entry, "");
    gtk_entry_set_visibility(entry, FALSE);
    gtk_entry_set_icon_from_icon_name(entry, GTK_ENTRY_ICON_SECONDARY, "view-reveal-symbolic");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(cover->keyboard_toggle), FALSE);
    gtk_widget_set_can_focus(cover->entry, FALSE);
    gtk_widget_hide(cover->status_clock);
    gtk_stack_set_visible_child_name(GTK_STACK(cover->pages), "cover");
    gtk_widget_grab_focus(cover->button);
    return TRUE;
}

static void lock_cover_size(GtkWidget *widget, GtkAllocation *size, gpointer data) {
    (void)data;
    GtkStyleContext *style = gtk_widget_get_style_context(widget);
    gboolean compact = size->width < 400 || size->height < 470;
    if (compact == gtk_style_context_has_class(style, "compact-cover"))
        return;
    if (compact) gtk_style_context_add_class(style, "compact-cover");
    else gtk_style_context_remove_class(style, "compact-cover");
}

static void add_mobile_cover(GtkWidget *window, GtkWidget *entry, GtkWidget *grid,
                             GtkWidget *keyboard_toggle, const struct LockLabels *labels) {
    if (g_strcmp0(g_getenv("MAINLINE_SHELL_DIRECT"), "1") != 0 ||
        g_strcmp0(g_getenv("MAINLINE_SHELL_SESSION_PROFILE"), "mobile") != 0 ||
        g_strcmp0(g_getenv("MAINLINE_SHELL_ANDROID_PREVIEW"), "1") == 0)
        return;
    GtkWidget *root = named_child(window, "window-box");
    GtkWidget *scroll = named_child(window, "lock-scroll");
    GtkWidget *info = named_child(window, "info-box");
    GtkWidget *clock = named_child(window, "clock-label");
    GtkWidget *date = named_child(window, "date-label");
    GtkWidget *body = gtk_widget_get_parent(grid);
    if (!GTK_IS_BOX(root) || !GTK_IS_SCROLLED_WINDOW(scroll) || gtk_widget_get_parent(scroll) != root ||
        !GTK_IS_BOX(info) || !GTK_IS_LABEL(clock) || !GTK_IS_LABEL(date) || !GTK_IS_REVEALER(body))
        return;

    MobileLockCover *cover = g_new0(MobileLockCover, 1);
    cover->entry = entry;
    cover->body = body;
    cover->keyboard_toggle = keyboard_toggle;
    cover->pages = gtk_stack_new();
    gtk_stack_set_homogeneous(GTK_STACK(cover->pages), FALSE);
    g_object_set_data_full(G_OBJECT(cover->pages), "mainline-mobile-cover", cover, g_free);

    gtk_orientable_set_orientation(GTK_ORIENTABLE(root), GTK_ORIENTATION_VERTICAL);
    g_object_ref(scroll);
    gtk_container_remove(GTK_CONTAINER(root), scroll);
    gtk_stack_add_named(GTK_STACK(cover->pages), scroll, "authentication");
    g_object_unref(scroll);
    gtk_widget_set_no_show_all(info, TRUE);
    gtk_widget_hide(info);

    GtkWidget *status = lock_status_bar(clock, &cover->status_clock);
    gtk_box_pack_start(GTK_BOX(root), status, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), cover->pages, TRUE, TRUE, 0);

    GtkWidget *view = gtk_grid_new();
    gtk_widget_set_name(view, "mobile-lock-cover");
    gtk_grid_set_row_homogeneous(GTK_GRID(view), TRUE);
    GtkWidget *summary = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_hexpand(summary, TRUE);
    gtk_widget_set_valign(summary, GTK_ALIGN_CENTER);
    gtk_grid_attach(GTK_GRID(view), summary, 0, 0, 1, 2);

    GtkWidget *icon = gtk_image_new_from_icon_name("changes-prevent-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 26);
    gtk_box_pack_start(GTK_BOX(summary), icon, FALSE, FALSE, 0);
    GtkWidget *digits = gtk_label_new(NULL);
    gtk_widget_set_name(digits, "mobile-lock-clock");
    g_object_bind_property(clock, "label", digits, "label", G_BINDING_SYNC_CREATE);
    gtk_box_pack_start(GTK_BOX(summary), digits, FALSE, FALSE, 0);
    GtkWidget *calendar = gtk_label_new(NULL);
    gtk_widget_set_name(calendar, "mobile-lock-date");
    gtk_label_set_line_wrap(GTK_LABEL(calendar), TRUE);
    gtk_label_set_justify(GTK_LABEL(calendar), GTK_JUSTIFY_CENTER);
    g_object_bind_property(date, "label", calendar, "label", G_BINDING_SYNC_CREATE);
    gtk_box_pack_start(GTK_BOX(summary), calendar, FALSE, FALSE, 0);

    cover->button = gtk_button_new_with_label(labels->swipe);
    gtk_widget_set_name(cover->button, "mobile-lock-open");
    gtk_widget_set_halign(cover->button, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(cover->button, GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(cover->button, 18);
    gtk_grid_attach(GTK_GRID(view), cover->button, 0, 2, 1, 1);
    g_signal_connect(cover->button, "clicked", G_CALLBACK(open_lock_entry), cover);

    GtkWidget *cover_input = gtk_event_box_new();
    gtk_event_box_set_visible_window(GTK_EVENT_BOX(cover_input), FALSE);
    gtk_container_add(GTK_CONTAINER(cover_input), view);
    GtkGesture *swipe = gtk_gesture_drag_new(cover_input);
    g_signal_connect(swipe, "drag-end", G_CALLBACK(lock_cover_drag), cover);
    g_object_set_data_full(G_OBJECT(cover_input), "mainline-lock-swipe", swipe, g_object_unref);
    g_signal_connect(view, "size-allocate", G_CALLBACK(lock_cover_size), NULL);
    g_signal_connect_object(window, "key-press-event", G_CALLBACK(lock_cover_escape), cover->pages, 0);

    gtk_stack_add_named(GTK_STACK(cover->pages), cover_input, "cover");
    gtk_widget_show(cover_input);
    gtk_stack_set_visible_child(GTK_STACK(cover->pages), cover_input);
    gtk_widget_set_can_focus(entry, FALSE);
}
