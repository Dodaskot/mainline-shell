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
    if (line[0] == 'd') {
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
    network = nm_client_new (NULL, &error);
    g_assert_no_error (error);
    cc_object_storage_add_object (CC_OBJECT_MMMANAGER, manager);
    cc_object_storage_add_object (CC_OBJECT_NMCLIENT, network);
    panel = g_object_ref_sink (g_object_new (CC_TYPE_WWAN_PANEL, NULL));
    loop = g_main_loop_new (NULL, FALSE);
    input = g_io_channel_unix_new (0);
    g_io_add_watch (input, G_IO_IN | G_IO_HUP, command, NULL);
    puts ("@ready");
    fflush (stdout);
    g_main_loop_run (loop);
    g_clear_object (&panel);
    cc_object_storage_destroy ();
    g_main_loop_unref (loop);
    test_lock_done ();
    return 0;
}
