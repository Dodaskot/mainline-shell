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

/* A row or button of the page of one SIM. */
static GtkWidget *
page_part (GtkWidget *page, const char *name)
{
    return GTK_WIDGET (gtk_widget_get_template_child (page, CC_TYPE_WWAN_DEVICE_PAGE, name));
}

/* Return a bit mask, never raw profile data or subscriber details. */
static guint
test_label (CcWwanDevice *device, const char *label, gboolean same)
{
    const char *model = cc_wwan_device_get_model (device);
    guint index = g_strcmp0 (model, "Line 1") == 0 ? 1 : 2;
    guint slot = layout == '2' ? 3 - index : index;

    const char *second = same ? "SIM 2 · Дім" : "SIM 2 · Робота";

    if (g_strcmp0 (label, slot == 1 ? "SIM 1 · Дім" : second) == 0)
        return 1u << (slot - 1);
    if (label && (strstr (label, "Дім") || strstr (label, "Робота") ||
                  strstr (label, "🔵") || strstr (label, "🟢")))
        return 4; /* A style was applied to the wrong line. */
    return 0;
}

static void
test_editor_command (char cmd, char slot)
{
    AdwDialog *visible = adw_window_get_visible_dialog (ADW_WINDOW (test_window));
    LineEditor *edit = visible ? g_object_get_data (G_OBJECT (visible), "line-editor") : NULL;
    guint shown = 0; /* pages which offer the name and colour of their SIM */

    for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (panel->devices_stack)); child;
         child = gtk_widget_get_next_sibling (child))
        shown += gtk_widget_get_visible (page_part (child, "style_row"));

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

        for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (panel->devices_stack)); child;
             child = gtk_widget_get_next_sibling (child)) {
            CcWwanDevice *device = cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child));
            GtkStackPage *page = gtk_stack_get_page (panel->devices_stack, child);
            pages |= test_label (device, gtk_stack_page_get_title (page), stored == 3);
        }
        /* The switcher shows the name of each page, and SIM 1 before SIM 2
         * whatever the order in which the pages were made. */
        {
            guint last = 0;

            for (guint i = 0; i < adw_toggle_group_get_n_toggles (panel->devices_switcher); i++) {
                AdwToggle *toggle = adw_toggle_group_get_toggle (panel->devices_switcher, i);
                GtkWidget *child = gtk_stack_get_child_by_name (panel->devices_stack, adw_toggle_get_name (toggle));
                guint number;

                g_assert_nonnull (child);
                number = line_mapped_slot (panel, cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child)), NULL);
                /* A contradictory map has no order. */
                g_assert_true (!line_pair (panel, NULL, FALSE) || number > last);
                last = MAX (last, number);
                choices |= test_label (cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child)),
                                       adw_toggle_get_description (toggle), stored == 3);
            }
            g_assert_cmpuint (adw_toggle_group_get_n_toggles (panel->devices_switcher), ==,
                              g_list_model_get_n_items (G_LIST_MODEL (panel->devices)));
        }
        printf ("@editor %u %u %d %d %d %u %u %u\n",
                g_list_model_get_n_items (G_LIST_MODEL (panel->devices)), shown, edit != NULL,
                edit && adw_alert_dialog_get_response_enabled (edit->dialog, "save"),
                edit && gtk_widget_get_visible (edit->hint), stored, pages, choices);
        return;
    }
    if (cmd == '+') {
        GtkWidget *line = NULL;

        for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (panel->devices_stack)); child;
             child = gtk_widget_get_next_sibling (child))
            if (line_mapped_slot (panel, cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child)), NULL) ==
                    (guint) (slot - '0') && gtk_widget_get_visible (page_part (child, "style_row")))
                line = child;
        shown = line != NULL;
        if (line) {
            gtk_stack_set_visible_child (panel->devices_stack, line);
            adw_action_row_activate (ADW_ACTION_ROW (page_part (line, "style_row")));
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
    } else {
        guint i = edit->what;

        g_assert_nonnull (strchr ("nixz=", cmd));
        g_assert_cmpuint (i, <, 2);
        g_assert_null (edit->names[1 - i]); /* one SIM, never the other one */
        gtk_editable_set_text (GTK_EDITABLE (edit->names[i]), cmd == 'z' ? "" : cmd == 'i' ? "<bad>" : cmd == 'x' ? "Зміна"
                               : cmd == '=' || !i ? "  Дім  " : "Робота");
        adw_combo_row_set_selected (edit->colors[i], cmd == 'z' ? 0 : cmd == '=' ? 1 : cmd == 'n' ? i + 1 : 4);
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

/* What the page says about the internet of this SIM, as a fixed token. */
static const char *
test_data_words (GtkWidget *page)
{
    GtkWidget *row = page_part (page, "data_move_row");
    const char *text;

    if (!gtk_widget_get_visible (row))
        return gtk_widget_get_visible (page_part (page, "data_enable_row")) ? "here" : "hidden";
    text = adw_action_row_get_subtitle (ADW_ACTION_ROW (row));
    if (!g_strcmp0 (text, _("The change was not saved. Try again.")))
        return "refused";
    if (!g_strcmp0 (text, _("Switching…")))
        return "moving";
    return "other";
}


static void
shot_labels (GtkWidget *w, GString *cut)
{
    if (GTK_IS_LABEL (w) && gtk_widget_get_mapped (w) && gtk_widget_get_width (w) > 0 &&
        pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (w))) &&
        strlen (gtk_label_get_text (GTK_LABEL (w))) <= 14)
        g_string_append_printf (cut, "[%s]", gtk_label_get_text (GTK_LABEL (w)));
    for (GtkWidget *c = gtk_widget_get_first_child (w); c; c = gtk_widget_get_next_sibling (c))
        shot_labels (c, cut);
}

/* N<L|D><0|1><path>: opaque snapshot of the real panel. 1 = user names and long operators. */
static void
test_shot (const char *line)
{
    gboolean dark = line[1] == 'D', stress = line[2] == '1';
    GtkWidget *content = adw_window_get_content (ADW_WINDOW (test_window));
    GtkSnapshot *snap = gtk_snapshot_new ();
    GdkPaintable *paintable;
    GskRenderNode *node;
    GskRenderer *renderer = gsk_cairo_renderer_new ();
    GdkTexture *texture;
    GdkRGBA bg = dark ? (GdkRGBA){ 0.14, 0.14, 0.14, 1 } : (GdkRGBA){ 0.98, 0.98, 0.98, 1 };
    GString *cut = g_string_new (NULL);
    const char *words;
    int width, height;

    adw_style_manager_set_color_scheme (adw_style_manager_get_default (),
                                        dark ? ADW_COLOR_SCHEME_FORCE_DARK : ADW_COLOR_SCHEME_FORCE_LIGHT);
    if (stress && panel->line_styles) {
        g_settings_set_string (panel->line_styles, "sim1-name", "My own SIM name 20ch");
        g_settings_set_uint (panel->line_styles, "sim1-color", 1);
        g_settings_set_uint (panel->line_styles, "sim2-color", 2);
    }
    for (guint i = 0; i < 12; i++) {
        for (guint k = 0; k < 200; k++)
            g_main_context_iteration (NULL, FALSE);
        g_usleep (20000);
    }
    for (guint k = 0; k < 400; k++)
        g_main_context_iteration (NULL, FALSE);
    width = gtk_widget_get_width (content);
    height = gtk_widget_get_height (content);
    shot_labels (content, cut);
    words = test_data_words (gtk_stack_get_visible_child (panel->devices_stack));
    gtk_snapshot_append_color (snap, &bg, &GRAPHENE_RECT_INIT (0, 0, width, height));
    paintable = gtk_widget_paintable_new (content);
    gdk_paintable_snapshot (paintable, snap, width, height);
    node = gtk_snapshot_free_to_node (snap);
    g_assert_true (gsk_renderer_realize (renderer, gtk_native_get_surface (gtk_widget_get_native (content)), NULL));
    texture = gsk_renderer_render_texture (renderer, node, &GRAPHENE_RECT_INIT (0, 0, width, height));
    g_assert_true (gdk_texture_save_to_png (texture, line + 3));
    printf ("@shot width=%d window=%d words=%s cut=%s\n", width, gtk_widget_get_width (test_window),
            words, cut->str);
    g_object_unref (texture);
    gsk_render_node_unref (node);
    gsk_renderer_unrealize (renderer);
    g_object_unref (renderer);
    g_object_unref (paintable);
    g_string_free (cut, TRUE);
}

/* A continuously ready normal-priority source emulates repeated input.
 * Keep it running across the negotiation while yielding CPU to the broker. */
static guint busy_id;
static guint busy_ticks;
static GWeakRef retired_cancel;

static gboolean
busy_tick (gpointer unused)
{
    busy_ticks++;
    g_usleep (2000);
    return G_SOURCE_CONTINUE;
}

/* Release the only panel reference and keep running the main context.
 * Observing finalization of the cancellable also covers outstanding reads. */
static void
drop_policy_panel (gboolean before_dispatch)
{
    CcWwanDataPolicy *policy = g_rc_box_acquire (panel->data_policy);
    guint id = panel->data_policy_id;
    GWeakRef weak;

    g_assert_null (test_window);
    g_assert_cmpint (id != 0, ==, before_dispatch);
    g_assert_true (cc_wwan_policy_live (policy));
    g_assert_false (cc_wwan_policy_enabled (policy));
    g_weak_ref_init (&weak, panel);
    g_weak_ref_init (&retired_cancel, policy->cancel);
    g_clear_object (&panel);
    g_assert_null (g_weak_ref_get (&weak));
    g_weak_ref_clear (&weak);
    if (id)
        g_assert_null (g_main_context_find_source_by_id (NULL, id));
    g_assert_true (g_cancellable_is_cancelled (policy->cancel));
    cc_wwan_policy_unref (policy);
}

static GtkWidget *
page_of (char line)
{
    g_autofree char *model = g_strdup_printf ("Line %c", line);

    for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (panel->devices_stack)); child;
         child = gtk_widget_get_next_sibling (child))
        if (!g_strcmp0 (cc_wwan_device_get_model (cc_wwan_device_page_get_device (CC_WWAN_DEVICE_PAGE (child))), model))
            return child;
    return NULL;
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
        test_editor_command (line[1], line[2]);
    } else if (test_window && line[0] == 'P') {
        test_layout (panel->mm_manager, line[1]);
        puts ("@layout");
    } else
#endif
    if (line[0] == 'V' && (line[1] == '1' || line[1] == '2')) {
        /* the page of a SIM, in front */
        GtkWidget *page = page_of (line[1]);

        if (page)
            gtk_stack_set_visible_child (panel->devices_stack, page);
        printf ("@%s\n", page ? test_data_words (page) : "missing");
    } else if (line[0] == 'X') {
        drop_policy_panel (FALSE);
        puts ("@disposed");
    } else if (line[0] == 'Z') {
        g_autoptr(GObject) cancel = g_weak_ref_get (&retired_cancel);

        g_assert_null (panel);
        puts (cancel ? "@draining" : "@released");
    } else if (line[0] == 'B') {
        g_assert_nonnull (g_main_context_find_source_by_id (NULL, busy_id));
        printf ("@ticks %u\n", busy_ticks);
    } else if (line[0] == 'Y') {
        puts (cc_wwan_policy_enabled (panel->data_policy) ? "@verified" :
              cc_wwan_policy_live (panel->data_policy) ? "@waiting" : "@legacy");
    } else if (test_window && line[0] == 'N') {
        test_shot (g_strchomp (line));
    } else if (line[0] == 'd') {
        /* the button on the page of a SIM */
        GtkWidget *page = page_of (line[1]);

        if (!page || !gtk_widget_get_visible (page_part (page, "data_move_row")) ||
            !gtk_widget_get_sensitive (page_part (page, "data_move_button")))
            puts ("@unavailable");
        else {
            g_signal_emit_by_name (page_part (page, "data_move_button"), "activated");
            puts (panel->data_trouble == CC_WWAN_DATA_FINE ? "@selected" : "@refused");
        }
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
                && gtk_widget_get_visible (GTK_WIDGET (widget)) && gtk_widget_is_sensitive (GTK_WIDGET (widget))) {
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
        printf (" %d:%s", g_list_model_get_n_items (G_LIST_MODEL (panel->data_devices)) > 1,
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
        gtk_window_set_default_size (GTK_WINDOW (test_window), g_getenv ("A22X_UI_WIDTH") ? atoi (g_getenv ("A22X_UI_WIDTH")) : g_getenv ("A22X_UI_NARROW") ? 320 : 390, 700);
        adw_navigation_page_set_title (ADW_NAVIGATION_PAGE (panel), "WWAN");
        adw_navigation_view_add (ADW_NAVIGATION_VIEW (nav), ADW_NAVIGATION_PAGE (panel));
        adw_window_set_content (ADW_WINDOW (test_window), nav);
        gtk_window_present (GTK_WINDOW (test_window));
    }
    loop = g_main_loop_new (NULL, FALSE);
    input = g_io_channel_unix_new (0);
    g_io_add_watch (input, G_IO_IN | G_IO_HUP, command, NULL);
    if (g_getenv ("A22X_UI_CLOSE_BEFORE_POLICY"))
        drop_policy_panel (TRUE);
    if (g_getenv ("A22X_UI_BUSY_POLICY"))
        busy_id = g_idle_add_full (G_PRIORITY_DEFAULT, busy_tick, NULL, NULL);
    puts ("@ready");
    fflush (stdout);
    g_main_loop_run (loop);
    g_clear_handle_id (&busy_id, g_source_remove);
    if (!panel)
        g_weak_ref_clear (&retired_cancel);
    if (test_window)
        gtk_window_destroy (GTK_WINDOW (test_window));
    g_clear_object (&panel);
    cc_object_storage_destroy ();
    g_main_loop_unref (loop);
    test_lock_done ();
    return 0;
}
