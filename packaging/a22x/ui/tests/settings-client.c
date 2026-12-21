/* SPDX-License-Identifier: GPL-3.0-or-later
 * Private Settings panel client for the opt-in MM replay test.
 * Only the enclosing navigation window is replaced. */
#include "cc-wwan-panel.c"
#include <stdio.h>
#include <string.h>
#ifndef OLDER_SHELL
#include "shell/cc-window.h"
#endif
#include "cc-list-row.h"
#include "secondary-lock.h"

#ifndef OLDER_SHELL
GType
cc_window_get_type (void)
{
    return ADW_TYPE_APPLICATION_WINDOW;
}
AdwNavigationView *
cc_window_get_navigation_view (CcWindow *window)
{
    g_assert_not_reached ();
}

#endif
static GMainLoop *loop;
static CcWwanPanel *panel;
static GtkWidget *test_window;

#ifdef TEST_SIM_EDITOR
/* Run only after main has verified the two private bus addresses and the
 * replay owner. Change cached topology on the test process's proxies only.
 * Never set a SIM identifier, a subscriber property or an NM setting. */
static char layout;

static void
test_layout (MMManager *manager, char mode)
{
    g_autolist(GDBusObject) objects = g_dbus_object_manager_get_objects (G_DBUS_OBJECT_MANAGER (manager));
    guint seen = 0;

    g_assert_nonnull (strchr ("0123456789AB", mode));
    for (GList *l = objects; l; l = l->next) {
        MMModem *modem = MM_IS_OBJECT (l->data) ? mm_object_peek_modem (l->data) : NULL;
        const char *map[] = { "/", "/", NULL };
        const char *invalidated[] = { NULL };
        const char *sim;
        guint index, primary, count = 2;
        g_autofree char *model = NULL;
        g_autoptr(GVariant) slots = NULL;
        g_autoptr(GVariant) changed = NULL;
        GVariantBuilder delta;

        if (!modem)
            continue;
        index = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (modem), "test-index"));
        if (!index) {
            const char *label = mm_modem_get_model (modem);
            g_assert_true (g_strcmp0 (label, "Line 1") == 0 || g_strcmp0 (label, "Line 2") == 0);
            index = g_str_equal (label, "Line 1") ? 1 : 2;
            g_object_set_data (G_OBJECT (modem), "test-index", GUINT_TO_POINTER (index));
        }
        seen |= 1u << (index - 1);
        sim = mm_modem_get_sim_path (modem);
        g_assert_true (sim && !g_str_equal (sim, "/"));
        model = g_strdup_printf (mode == '8' ? "Legacy SIM %u" : "Line %u", index);
        primary = mode == '2' ? 3 - index : index;
        if (mode == '3' || mode == '8' || (mode == '7' && index == 2)) {
            primary = 1;
            count = 1; /* A legacy service does not identify a physical slot. */
        } else if (mode == '4') {
            primary = 1; /* Conflicting positions across modems. */
        }
        map[primary - 1] = sim;
        if (mode == '0') {
            primary = 0;
            count = 0;
        } else if (index == 2) {
            if (mode == '5' || mode == 'A') {
                map[0] = sim;
                map[1] = "/"; /* The primary slot does not contain Sim. */
            } else if (mode == '6') {
                map[0] = sim; /* Ambiguous mapping within a modem. */
            } else if (mode == '9') {
                primary = 0;
            } else if (mode == 'B') {
                primary = 3;
            }
        }
        slots = g_variant_ref_sink (g_variant_new_objv (map, count));
        g_dbus_proxy_set_cached_property (G_DBUS_PROXY (modem), "Model", g_variant_new_string (model));
        g_dbus_proxy_set_cached_property (G_DBUS_PROXY (modem), "PrimarySimSlot", g_variant_new_uint32 (primary));
        g_dbus_proxy_set_cached_property (G_DBUS_PROXY (modem), "SimSlots", count ? slots : NULL);
        if (!panel || mode == 'A')
            continue; /* Save must also validate the current cache before a redraw. */
        g_variant_builder_init (&delta, G_VARIANT_TYPE_VARDICT);
        g_variant_builder_add (&delta, "{sv}", "PrimarySimSlot", g_variant_new_uint32 (primary));
        g_variant_builder_add (&delta, "{sv}", "SimSlots", slots);
        changed = g_variant_ref_sink (g_variant_builder_end (&delta));
        /* Local proxy changes are not forwarded from the bus. Notify
         * both the generated proxy cache and the real panel observer. */
        g_signal_emit_by_name (modem, "g-properties-changed", changed, invalidated);
        g_signal_emit_by_name (manager, "interface-proxy-properties-changed",
                               l->data, modem, changed, invalidated);
    }
    g_assert_cmpuint (seen, ==, 3);
    layout = mode;
}

/* Return a bit mask, never raw profile data or subscriber details. */
static guint
test_label (CcWwanDevice *device, const char *label, gboolean same)
{
    const char *model = cc_wwan_device_get_model (device);
    guint index = g_strcmp0 (model, "Line 1") == 0 ? 1 : 2;
    guint slot = layout == '2' ? 3 - index : index;

    const char *second = same ? "🔵 SIM 2 · Дім" : "🟢 SIM 2 · Робота";

    if (g_strcmp0 (label, slot == 1 ? "🔵 SIM 1 · Дім" : second) == 0)
        return 1u << (slot - 1);
    if (label && (strstr (label, "Дім") || strstr (label, "Робота") ||
                  strstr (label, "🔵") || strstr (label, "🟢")))
        return 4; /* A style was applied to the wrong line. */
    return 0;
}

static void
test_editor_command (char cmd)
{
    AdwDialog *visible = adw_window_get_visible_dialog (ADW_WINDOW (test_window));
    LineEditor *edit = visible ? g_object_get_data (G_OBJECT (visible), "line-editor") : NULL;
    gboolean shown = panel->line_manager && gtk_widget_get_visible (panel->line_manager) &&
                     gtk_widget_get_mapped (panel->line_manager);

    if (cmd == '?') {
        g_autoptr(GSettings) prefs = a22x_line_styles ();
        g_autofree char *name1 = g_settings_get_string (prefs, "sim1-name");
        g_autofree char *name2 = g_settings_get_string (prefs, "sim2-name");
        guint first = g_settings_get_uint (prefs, "sim1-color");
        guint second = g_settings_get_uint (prefs, "sim2-color");
        guint stored = !*name1 && !*name2 && !first && !second ? 0 :
            g_str_equal (name1, "Дім") && g_str_equal (name2, "Робота") && first == 1 && second == 2 ? 1 :
            g_str_equal (name1, "Дім") && g_str_equal (name2, "Дім") && first == 1 && second == 1 ? 3 : 2;
        guint pages = 0, choices = 0;
        GListModel *rows = adw_combo_row_get_model (ADW_COMBO_ROW (panel->data_list_row));

        for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (panel->devices_stack)); child;
             child = gtk_widget_get_next_sibling (child)) {
            CcWwanDevice *device = cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child));
            GtkStackPage *page = gtk_stack_get_page (panel->devices_stack, child);
            pages |= test_label (device, gtk_stack_page_get_title (page), stored == 3);
        }
        for (guint i = 0; i < g_list_model_get_n_items (rows); i++) {
            g_autoptr(GObject) item = g_list_model_get_item (rows, i);
            CcWwanDevice *device = g_object_get_data (item, "device");
            if (device)
                choices |= test_label (device, gtk_string_object_get_string (GTK_STRING_OBJECT (item)), stored == 3);
        }
        printf ("@editor %u %d %d %d %d %u %u %u\n",
                g_list_model_get_n_items (G_LIST_MODEL (panel->devices)), shown, edit != NULL,
                edit && adw_alert_dialog_get_response_enabled (edit->dialog, "save"),
                edit && gtk_widget_get_visible (edit->hint), stored, pages, choices);
        return;
    }
    if (cmd == '+') {
        if (shown) {
            GtkListBoxRow *row = gtk_list_box_get_row_at_index (GTK_LIST_BOX (panel->line_manager), 0);
            g_assert_true (ADW_IS_ACTION_ROW (row));
            adw_action_row_activate (ADW_ACTION_ROW (row));
        }
        puts (shown ? "@activated" : "@hidden");
        return;
    }
    g_assert_nonnull (edit);
    if (cmd == 's' || cmd == 'c') {
        g_object_ref (visible);
        g_signal_emit_by_name (visible, "response", cmd == 's' ? "save" : "cancel");
        adw_dialog_force_close (visible);
        g_object_unref (visible);
    } else if (cmd == '=') {
        for (guint i = 0; i < 2; i++) {
            gtk_editable_set_text (GTK_EDITABLE (edit->names[i]), "Дім");
            adw_combo_row_set_selected (edit->colors[i], 1);
        }
    } else {
        g_assert_nonnull (strchr ("nixz", cmd));
        gtk_editable_set_text (GTK_EDITABLE (edit->names[0]), cmd == 'n' ? "  Дім  " : cmd == 'z' ? "" : "Зміна");
        gtk_editable_set_text (GTK_EDITABLE (edit->names[1]), cmd == 'i' ? "<bad>" : cmd == 'z' ? "" : "Робота");
        adw_combo_row_set_selected (edit->colors[0], cmd == 'z' ? 0 : cmd == 'n' ? 1 : 4);
        adw_combo_row_set_selected (edit->colors[1], cmd == 'z' ? 0 : 2);
    }
    puts ("@done");
}
#endif

static GVariant *
owner (GDBusConnection *bus, const char *name)
{
    return g_dbus_connection_call_sync (bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                        "GetNameOwner", g_variant_new ("(s)", name), G_VARIANT_TYPE ("(s)"),
                                        G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, NULL, NULL);
}

static gboolean
command (GIOChannel *channel, GIOCondition condition, gpointer unused)
{
    g_autofree char *line = NULL;
    if (g_io_channel_read_line (channel, &line, NULL, NULL, NULL) != G_IO_STATUS_NORMAL || line[0] == 'q') {
        g_main_loop_quit (loop);
        return G_SOURCE_REMOVE;
    }
#ifdef TEST_SIM_EDITOR
    if (test_window && line[0] == 'T') {
        test_editor_command (line[1]);
    } else if (test_window && line[0] == 'P') {
        test_layout (panel->mm_manager, line[1]);
        puts ("@layout");
    } else
#endif
    if (test_window && line[0] == 'W') {
        AdwDialog *visible = adw_window_get_visible_dialog (ADW_WINDOW (test_window));

        if (!visible) {
            puts ("@closed");
        } else {
            CcWwanDevice *device = g_object_get_data (G_OBJECT (visible), "device");

            g_assert_true (ADW_IS_ALERT_DIALOG (visible));
            g_assert_true (CC_IS_WWAN_DEVICE (device));
            g_assert_cmpstr (cc_wwan_device_get_model (device), ==, "Line 2");
            g_assert_true (adw_alert_dialog_get_response_enabled (ADW_ALERT_DIALOG (visible), "switch"));
            g_assert_true (adw_alert_dialog_get_response_enabled (ADW_ALERT_DIALOG (visible), "cancel"));
            if (line[1] == '?') {
                puts ("@confirm");
            } else {
                g_assert_true (line[1] == '+' || line[1] == '-');
                g_object_ref (visible);
                g_signal_emit_by_name (visible, "response", line[1] == '+' ? "switch" : "cancel");
                adw_dialog_force_close (visible);
                g_object_unref (visible);
                puts ("@responded");
            }
        }
    } else if (line[0] == 'd') {
        gboolean done = FALSE;
        g_autofree char *model = g_strdup_printf ("Line %c", line[1]);
        GListModel *rows = adw_combo_row_get_model (panel->data_list_row);
        for (guint i = 0; i < g_list_model_get_n_items (rows); i++) {
            g_autoptr(GObject) row = g_list_model_get_item (rows, i);
            CcWwanDevice *device = g_object_get_data (row, "device");
            if (device && g_strcmp0 (cc_wwan_device_get_model (device), model) == 0
                && gtk_widget_get_visible (GTK_WIDGET (panel->data_sim_select_listbox))) {
                adw_combo_row_set_selected (panel->data_list_row, i);
                done = TRUE;
                break;
            }
        }
        puts (done ? "@selected" : "@unavailable");
    } else if (line[0] == '1' || line[0] == '2') {
        gboolean done = FALSE;
        g_autofree char *model = g_strdup_printf ("Line %c", line[0]);
        for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (panel->devices_stack)); child;
             child = gtk_widget_get_next_sibling (child)) {
            CcWwanDevice *device = cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child));
            GObject *widget = gtk_widget_get_template_child (child, CC_TYPE_WWAN_DEVICE_PAGE, "data_roaming_row");
            AdwSwitchRow *toggle = ADW_SWITCH_ROW (widget);
            if (g_strcmp0 (cc_wwan_device_get_model (device), model) == 0
                && gtk_widget_is_sensitive (GTK_WIDGET (widget))) {
                adw_switch_row_set_active (toggle, !adw_switch_row_get_active (toggle));
                done = TRUE;
                break;
            }
        }
        puts (done ? "@toggled" : "@unavailable");
    } else if (line[0] == 'D' && (line[1] == '1' || line[1] == '2')) {
        /* The mobile data switch of a SIM page */
        gboolean done = FALSE;
        g_autofree char *model = g_strdup_printf ("Line %c", line[1]);
        for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (panel->devices_stack)); child;
             child = gtk_widget_get_next_sibling (child)) {
            CcWwanDevice *device = cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child));
            GObject *widget = gtk_widget_get_template_child (child, CC_TYPE_WWAN_DEVICE_PAGE, "data_enable_row");
            if (g_strcmp0 (cc_wwan_device_get_model (device), model) == 0
                && gtk_widget_is_sensitive (GTK_WIDGET (widget))) {
                adw_switch_row_set_active (ADW_SWITCH_ROW (widget), !adw_switch_row_get_active (ADW_SWITCH_ROW (widget)));
                done = TRUE;
                break;
            }
        }
        puts (done ? "@data" : "@unavailable");
    } else if (line[0] == 's') {
        printf ("@state %u %u %s", g_list_model_get_n_items (G_LIST_MODEL (panel->devices)),
                g_list_model_get_n_items (G_LIST_MODEL (panel->data_devices)),
                gtk_stack_get_visible_child_name (panel->main_stack));
        printf (" %d:%s", gtk_widget_get_visible (GTK_WIDGET (panel->data_sim_select_listbox)),
                panel->data_device ? cc_wwan_device_get_model (panel->data_device) : "-");
        for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (panel->devices_stack)); child;
             child = gtk_widget_get_next_sibling (child)) {
            CcWwanDevice *device = cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child));
            GtkStackPage *page = gtk_stack_get_page (panel->devices_stack, child);
            const char *label = gtk_stack_page_get_title (page);
            printf ("|%s:%d:%d:%s", cc_wwan_device_get_model (device), cc_wwan_device_has_sim (device),
                    cc_wwan_device_get_lock (device), label ? label : "");
            GObject *widget = gtk_widget_get_template_child (child, CC_TYPE_WWAN_DEVICE_PAGE, "data_roaming_row");
            GObject *main = gtk_widget_get_template_child (child, CC_TYPE_WWAN_DEVICE_PAGE, "main_stack");
            printf (":%d:%d:%s", gtk_widget_is_sensitive (GTK_WIDGET (widget)),
                    adw_switch_row_get_active (ADW_SWITCH_ROW (widget)),
                    gtk_stack_get_visible_child_name (GTK_STACK (main)));
        }
        puts ("");
    } else if (line[0] == 'L') {
        /* Older services name the second subscription in the model. */
        gboolean ok = line_slot_from_model ("MT6833 · SIM 2") == 2 && line_slot_from_model ("SIM1") == 1
                      && line_slot_from_model ("Line 2") == 0 && line_slot_from_model ("MT6833") == 0
                      && line_slot_from_model ("Modem SIM 12") == 0 && line_slot_from_model ("ESIM 2") == 0
                      && line_slot_from_model (NULL) == 0;
        puts (ok ? "@labels" : "@bad-labels");
    } else {
        puts ("@unsupported");
    }
    fflush (stdout);
    return G_SOURCE_CONTINUE;
}

int
main (void)
{
    const char *address = g_getenv ("DBUS_SYSTEM_BUS_ADDRESS");
    gboolean show_window = g_getenv ("A22X_UI_PROFILE_WINDOW") != NULL;
    g_autoptr (GDBusConnection) bus = NULL;
    g_autoptr (GVariant) replay = NULL;
    g_autoptr (GVariant) mm = NULL;
    g_autoptr (GError) error = NULL;
    g_autoptr (MMManager) manager = NULL;
    g_autoptr (NMClient) network = NULL;
    g_autoptr (GIOChannel) input = NULL;
    if (!address || !g_str_has_prefix (address, "unix:path=/tmp/a22x-v5-bus-") || !g_str_has_suffix (address, "/bus")
        || strpbrk (address, ";,%") || g_strcmp0 (address, g_getenv ("DBUS_SESSION_BUS_ADDRESS")) != 0
        || g_strcmp0 (g_getenv ("GSETTINGS_BACKEND"), "memory") != 0)
        return 77;
    bus = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, &error);
    g_assert_no_error (error);
    mm = owner (bus, "org.freedesktop.ModemManager1");
    replay = owner (bus, "org.a22x.Replay1");
    if (!mm || !replay || !g_variant_equal (mm, replay))
        return 77;
    test_lock_init ();
    adw_init ();
    g_type_ensure (CC_TYPE_LIST_ROW);
    cc_object_storage_initialize ();
    manager = mm_manager_new_sync (bus, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START, NULL, &error);
    g_assert_no_error (error);
#ifdef TEST_SIM_EDITOR
    if (g_getenv ("A22X_UI_SYNTHETIC_SLOTS"))
        test_layout (manager, '1');
#endif
    network = nm_client_new (NULL, &error);
    g_assert_no_error (error);
    cc_object_storage_add_object (CC_OBJECT_MMMANAGER, manager);
    cc_object_storage_add_object (CC_OBJECT_NMCLIENT, network);
    panel = g_object_ref_sink (g_object_new (CC_TYPE_WWAN_PANEL, NULL));
#ifdef TEST_SIM_EDITOR
    if (g_getenv ("A22X_UI_SYNTHETIC_SLOTS")) {
        g_assert_nonnull (panel->line_styles);
        show_window = TRUE;
    }
#endif
    if (show_window) {
        GtkWidget *nav = adw_navigation_view_new ();

        test_window = adw_window_new ();
        gtk_window_set_default_size (GTK_WINDOW (test_window), 390, 700);
        adw_navigation_page_set_title (ADW_NAVIGATION_PAGE (panel), "WWAN");
        adw_navigation_view_add (ADW_NAVIGATION_VIEW (nav), ADW_NAVIGATION_PAGE (panel));
        adw_window_set_content (ADW_WINDOW (test_window), nav);
        gtk_window_present (GTK_WINDOW (test_window));
    }
    loop = g_main_loop_new (NULL, FALSE);
    input = g_io_channel_unix_new (0);
    g_io_add_watch (input, G_IO_IN | G_IO_HUP, command, NULL);
    puts ("@ready");
    fflush (stdout);
    g_main_loop_run (loop);
    if (test_window)
        gtk_window_destroy (GTK_WINDOW (test_window));
    g_clear_object (&panel);
    cc_object_storage_destroy ();
    g_main_loop_unref (loop);
    test_lock_done ();
    return 0;
}
