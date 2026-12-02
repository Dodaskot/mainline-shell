/* SPDX-License-Identifier: MIT */
#include <gio/gio.h>

enum LockBluetooth { BT_UNKNOWN, BT_OFF, BT_ON, BT_CONNECTED };

typedef struct {
    enum LockBluetooth bluetooth;
    gboolean wifi, charging;
    int strength, percent;
} LockStatus;

typedef struct {
    GtkWidget *bluetooth, *wifi, *battery, *battery_icon, *percent;
    guint timer;
    gboolean pending;
} LockStatusWidgets;

static GVariant *lock_bus_call(GDBusConnection *bus, const char *service, const char *path,
                               const char *interface, const char *method, GVariant *parameters,
                               const char *reply_type, gboolean activate) {
    return g_dbus_connection_call_sync(bus, service, path, interface, method, parameters,
                G_VARIANT_TYPE(reply_type), activate ? G_DBUS_CALL_FLAGS_NONE : G_DBUS_CALL_FLAGS_NO_AUTO_START,
                750, NULL, NULL);
}

static GVariant *lock_properties(GDBusConnection *bus, const char *service, const char *path,
                                 const char *interface) {
    g_autoptr(GVariant) reply = lock_bus_call(bus, service, path, "org.freedesktop.DBus.Properties",
                           "GetAll", g_variant_new("(s)", interface), "(a{sv})", FALSE);
    return reply ? g_variant_get_child_value(reply, 0) : NULL;
}

static void lock_read_wifi(GDBusConnection *bus, LockStatus *state) {
    const char *service = "org.freedesktop.NetworkManager";
    g_autoptr(GVariant) manager = lock_properties(bus, service, "/org/freedesktop/NetworkManager", service);
    if (!manager) return;
    g_autoptr(GVariant) connections = g_variant_lookup_value(manager, "ActiveConnections", G_VARIANT_TYPE("ao"));
    if (!connections) return;
    GVariantIter iter;
    const char *path;
    g_variant_iter_init(&iter, connections);
    while (g_variant_iter_next(&iter, "&o", &path)) {
        g_autoptr(GVariant) props =
            lock_properties(bus, service, path, "org.freedesktop.NetworkManager.Connection.Active");
        const char *type, *ap;
        guint status;
        if (!props || !g_variant_lookup(props, "Type", "&s", &type) ||
            strcmp(type, "802-11-wireless") || !g_variant_lookup(props, "State", "u", &status) || status != 2 ||
            !g_variant_lookup(props, "SpecificObject", "&o", &ap) || !strcmp(ap, "/"))
            continue;
        state->wifi = TRUE;
        g_autoptr(GVariant) point =
            lock_properties(bus, service, ap, "org.freedesktop.NetworkManager.AccessPoint");
        guint8 strength;
        if (point && g_variant_lookup(point, "Strength", "y", &strength) && strength <= 100)
            state->strength = strength;
        return;
    }
}

static void lock_read_bluetooth(GDBusConnection *bus, LockStatus *state) {
    g_autoptr(GVariant) reply = lock_bus_call(bus, "org.bluez", "/", "org.freedesktop.DBus.ObjectManager",
                             "GetManagedObjects", NULL, "(a{oa{sa{sv}}})", FALSE);
    if (!reply) return;
    g_autoptr(GVariant) objects = g_variant_get_child_value(reply, 0);
    g_autoptr(GHashTable) powered = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GVariantIter iter;
    GVariant *interfaces;
    const char *path;
    g_variant_iter_init(&iter, objects);
    while (g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path, &interfaces)) {
        g_autoptr(GVariant) adapter = g_variant_lookup_value(interfaces, "org.bluez.Adapter1",
                                                            G_VARIANT_TYPE_VARDICT);
        g_variant_unref(interfaces);
        gboolean enabled;
        if (!adapter || !g_variant_lookup(adapter, "Powered", "b", &enabled)) continue;
        state->bluetooth = BT_OFF;
        if (enabled) g_hash_table_add(powered, g_strdup(path));
    }
    if (g_hash_table_size(powered) == 0) return;
    state->bluetooth = BT_ON;
    g_variant_iter_init(&iter, objects);
    while (g_variant_iter_next(&iter, "{&o@a{sa{sv}}}", &path, &interfaces)) {
        g_autoptr(GVariant) device = g_variant_lookup_value(interfaces, "org.bluez.Device1",
                                                           G_VARIANT_TYPE_VARDICT);
        g_variant_unref(interfaces);
        gboolean connected;
        const char *adapter;
        if (device && g_variant_lookup(device, "Connected", "b", &connected) && connected &&
            g_variant_lookup(device, "Adapter", "&o", &adapter) && g_hash_table_contains(powered, adapter)) {
            state->bluetooth = BT_CONNECTED;
            return;
        }
    }
}

static void lock_read_battery(GDBusConnection *bus, LockStatus *state) {
    const char *service = "org.freedesktop.UPower", *path;
    g_autoptr(GVariant) reply = lock_bus_call(bus, service, "/org/freedesktop/UPower", service,
                             "GetDisplayDevice", NULL, "(o)", TRUE);
    if (!reply) return;
    g_variant_get(reply, "(&o)", &path);
    g_autoptr(GVariant) props = lock_properties(bus, service, path, "org.freedesktop.UPower.Device");
    gboolean present;
    guint type, charge;
    double percent;
    if (props && g_variant_lookup(props, "IsPresent", "b", &present) && present &&
        g_variant_lookup(props, "Type", "u", &type) && (type == 2 || type == 3) &&
        g_variant_lookup(props, "Percentage", "d", &percent) && percent >= 0 && percent <= 100) {
        state->percent = (int)(percent + 0.5);
        state->charging = g_variant_lookup(props, "State", "u", &charge) && charge == 1;
    }
}

static void lock_status_worker(GTask *task, gpointer source, gpointer data, GCancellable *cancel) {
    (void)source;
    (void)data;
    (void)cancel;
    LockStatus *state = g_new0(LockStatus, 1);
    state->percent = state->strength = -1;
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (bus) {
        lock_read_wifi(bus, state);
        lock_read_bluetooth(bus, state);
        lock_read_battery(bus, state);
    }
    g_task_return_pointer(task, state, g_free);
}

static void lock_status_complete(GObject *source, GAsyncResult *result, gpointer data) {
    (void)data;
    g_autofree LockStatus *state = g_task_propagate_pointer(G_TASK(result), NULL);
    LockStatusWidgets *widgets = g_object_get_data(source, "mainline-lock-status");
    if (!widgets) return;
    widgets->pending = FALSE;
    if (!state) return;
    const char *bt_icons[] = { NULL, "bluetooth-disabled-symbolic", "bluetooth-disconnected-symbolic",
                              "bluetooth-active-symbolic" };
    const char *wifi = state->strength < 0 ? "network-wireless-connected-symbolic" :
                       state->strength == 0 ? "network-wireless-signal-none-symbolic" :
                       state->strength < 30 ? "network-wireless-signal-weak-symbolic" :
                       state->strength < 55 ? "network-wireless-signal-ok-symbolic" :
                       state->strength < 80 ? "network-wireless-signal-good-symbolic" :
                                              "network-wireless-signal-excellent-symbolic";
    gtk_image_set_from_icon_name(GTK_IMAGE(widgets->bluetooth), bt_icons[state->bluetooth], GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_visible(widgets->bluetooth, state->bluetooth != BT_UNKNOWN);
    GtkStyleContext *bt_style = gtk_widget_get_style_context(widgets->bluetooth);
    if (state->bluetooth == BT_CONNECTED) gtk_style_context_add_class(bt_style, "connected");
    else gtk_style_context_remove_class(bt_style, "connected");
    gtk_image_set_from_icon_name(GTK_IMAGE(widgets->wifi), wifi, GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_visible(widgets->wifi, state->wifi);
    if (state->percent >= 0) {
        char icon[64], label[8];
        int level = (state->percent / 10) * 10;
        if (state->charging && level == 100)
            g_strlcpy(icon, "battery-level-100-charged-symbolic", sizeof(icon));
        else
            g_snprintf(icon, sizeof(icon), "battery-level-%d%s-symbolic", level, state->charging ? "-charging" : "");
        gtk_image_set_from_icon_name(GTK_IMAGE(widgets->battery_icon), icon, GTK_ICON_SIZE_BUTTON);
        g_snprintf(label, sizeof(label), "%d%%", state->percent);
        gtk_label_set_text(GTK_LABEL(widgets->percent), label);
    }
    gtk_widget_set_visible(widgets->battery, state->percent >= 0);
}

static gboolean refresh_lock_status(gpointer data) {
    LockStatusWidgets *widgets = g_object_get_data(G_OBJECT(data), "mainline-lock-status");
    if (widgets->pending) return G_SOURCE_CONTINUE;
    widgets->pending = TRUE;
    g_autoptr(GTask) task = g_task_new(data, NULL, lock_status_complete, NULL);
    g_task_run_in_thread(task, lock_status_worker);
    return G_SOURCE_CONTINUE;
}

static void destroy_lock_status(GtkWidget *bar, gpointer data) {
    LockStatusWidgets *widgets = data;
    g_source_remove(widgets->timer);
    g_object_set_data(G_OBJECT(bar), "mainline-lock-status", NULL);
    g_free(widgets);
}

static gboolean draw_lock_mark(GtkWidget *widget, cairo_t *cr, gpointer data) {
    (void)data;
    GdkRGBA ink;
    gtk_style_context_get_color(gtk_widget_get_style_context(widget), gtk_widget_get_state_flags(widget), &ink);
    gdk_cairo_set_source_rgba(cr, &ink);
    cairo_set_line_width(cr, 1.5);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, 10, 3);
    cairo_line_to(cr, 18, 7);
    cairo_line_to(cr, 10, 11);
    cairo_line_to(cr, 2, 7);
    cairo_close_path(cr);
    for (int y = 11; y <= 15; y += 4) {
        cairo_move_to(cr, 2, y);
        cairo_line_to(cr, 10, y + 4);
        cairo_line_to(cr, 18, y);
    }
    cairo_stroke(cr);
    return FALSE;
}

static GtkWidget *lock_status_icon(const char *name) {
    GtkWidget *icon = gtk_image_new();
    gtk_widget_set_name(icon, name);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 18);
    return icon;
}

static GtkWidget *lock_status_bar(GtkWidget *clock, GtkWidget **compact_clock) {
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_name(bar, "mobile-lock-status");
    gtk_widget_set_size_request(bar, -1, 38);
    gtk_widget_set_margin_start(bar, 14);
    gtk_widget_set_margin_end(bar, 14);
    GtkWidget *mark = gtk_drawing_area_new();
    gtk_widget_set_name(mark, "mobile-lock-mark");
    gtk_widget_set_size_request(mark, 20, 20);
    gtk_widget_set_valign(mark, GTK_ALIGN_CENTER);
    g_signal_connect(mark, "draw", G_CALLBACK(draw_lock_mark), NULL);
    gtk_box_pack_start(GTK_BOX(bar), mark, FALSE, FALSE, 0);
    *compact_clock = gtk_label_new(NULL);
    gtk_widget_set_name(*compact_clock, "mobile-lock-mini-clock");
    g_object_bind_property(clock, "label", *compact_clock, "label", G_BINDING_SYNC_CREATE);
    gtk_widget_set_no_show_all(*compact_clock, TRUE);
    gtk_box_pack_start(GTK_BOX(bar), *compact_clock, FALSE, FALSE, 0);

    LockStatusWidgets *widgets = g_new0(LockStatusWidgets, 1);
    widgets->bluetooth = lock_status_icon("mobile-lock-bluetooth");
    widgets->wifi = lock_status_icon("mobile-lock-wifi");
    widgets->battery = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_name(widgets->battery, "mobile-lock-battery");
    widgets->battery_icon = lock_status_icon("mobile-lock-battery-icon");
    widgets->percent = gtk_label_new(NULL);
    gtk_box_pack_start(GTK_BOX(widgets->battery), widgets->battery_icon, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(widgets->battery), widgets->percent, FALSE, FALSE, 0);
    gtk_widget_show_all(widgets->battery);
    gtk_widget_hide(widgets->battery);
    gtk_widget_set_no_show_all(widgets->battery, TRUE);
    gtk_widget_set_no_show_all(widgets->wifi, TRUE);
    gtk_widget_set_no_show_all(widgets->bluetooth, TRUE);
    gtk_box_pack_end(GTK_BOX(bar), widgets->battery, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bar), widgets->wifi, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(bar), widgets->bluetooth, FALSE, FALSE, 0);
    g_object_set_data(G_OBJECT(bar), "mainline-lock-status", widgets);
    widgets->timer = g_timeout_add_seconds(8, refresh_lock_status, bar);
    g_signal_connect(bar, "destroy", G_CALLBACK(destroy_lock_status), widgets);
    refresh_lock_status(bar);
    return bar;
}
