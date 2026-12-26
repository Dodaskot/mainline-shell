/* SPDX-License-Identifier: GPL-3.0-or-later
 * GTK3 client of a real Calls ObjectManager on a guarded private bus.
 * Do not print addresses, D-Bus paths, labels or revision values. */
#include "call.h"
#include "call-notification.h"
#include "calls-manager.h"
#include "notifications/notification-content.h"
#include <gio/gdesktopappinfo.h>
#include "secondary-lock.h"
#include "calls-private-bus.h"
#include <cui-call-display.h>
#include <cui-main.h>
#include <gtk/gtk.h>
#include <handy.h>
#include <stdio.h>
#include <string.h>

static GMainLoop *loop;
static PhoshCallsManager *manager;
static CuiCallDisplay *display;
static GtkWidget *review, *previous;
static PhoshCall *observed;
static gulong review_changed;

static GtkButton *
find_button (GtkWidget *box, gboolean answer)
{
  g_autoptr (GList) children = NULL;

  if (!box)
    return NULL;
  children = gtk_container_get_children (GTK_CONTAINER (box));
  for (GList *it = children; it; it = it->next) {
    if (GTK_IS_BUTTON (it->data)) {
      const char *label = gtk_button_get_label (GTK_BUTTON (it->data));

      if (answer != g_str_equal (label, "Decline"))
        return GTK_BUTTON (it->data);
    }
  }
  return NULL;
}


static void
drop_widget (GtkWidget *item)
{
  gtk_widget_destroy (item);
  g_object_unref (item);
}


/* Match the lock screen. Object removal and updated Hints arrive as
 * separate messages. Keep the saved stale panel deliberately detached. */
static void
on_review_changed (PhoshCall *call, CuiCallDisplay *owner)
{
  const char *path = phosh_calls_manager_get_active_call_handle (manager);
  GtkWidget *panel;

  if (observed != call || !path || phosh_calls_manager_get_call (manager, path) != call)
    return;

  g_clear_pointer (&review, drop_widget);
  panel = phosh_call_notification_create_review (call);
  if (panel) {
    review = g_object_ref_sink (panel);
    gtk_widget_show (review);
  }
}


static void
refresh (void)
{
  const char *path = phosh_calls_manager_get_active_call_handle (manager);
  PhoshCall *call = path ? phosh_calls_manager_get_call (manager, path) : NULL;
  g_autoptr (GVariant) value = call ? phosh_call_dup_review (call) : NULL;
  g_autofree char *line = call ? phosh_call_dup_origin_label (call) : NULL;
  guint count = g_list_model_get_n_items (G_LIST_MODEL (manager));
  const char *mode = call ? "live" : "none";
  GtkButton *answer, *decline;

  if (observed != call) {
    g_clear_signal_handler (&review_changed, observed);
    g_set_object (&observed, call);
    if (observed)
      review_changed = g_signal_connect_object (observed, "review-changed",
                                                 G_CALLBACK (on_review_changed), display, 0);
  }
  g_clear_pointer (&review, drop_widget);
  if (value) {
    g_autoptr (GList) children = NULL;
    g_autoptr (PhoshCall) from_row = NULL;
    GtkWidget *row;
    GtkLabel *detail, *state;

    g_variant_get_child (value, 0, "&s", &mode);
    review = g_object_ref_sink (phosh_call_notification_create_review (call));
    gtk_widget_show (review);
    children = gtk_container_get_children (GTK_CONTAINER (review));
    row = GTK_WIDGET (children->data);
    g_object_get (row, "call", &from_row, NULL);
    g_assert_true (from_row == call);
    detail = GTK_LABEL (gtk_widget_get_template_child (row, PHOSH_TYPE_CALL_NOTIFICATION, "caller_detail"));
    state = GTK_LABEL (gtk_widget_get_template_child (row, PHOSH_TYPE_CALL_NOTIFICATION, "call_state"));
    g_assert_true (line && g_str_has_prefix (gtk_label_get_text (detail), line));
    if (g_str_equal (mode, "wait"))
      g_assert_true (g_str_equal (gtk_label_get_text (state), "Call waiting"));
    if (g_str_equal (mode, "other"))
      g_assert_true (g_str_equal (gtk_label_get_text (state), "Another line is busy"));
  }
  cui_call_display_set_call (display, call && !value ? CUI_CALL (call) : NULL);
  answer = find_button (review, TRUE);
  decline = find_button (review, FALSE);
  if (answer)
    g_assert_true (gtk_widget_get_visible (GTK_WIDGET (answer)) &&
                   gtk_widget_is_sensitive (GTK_WIDGET (answer)));
  if (decline)
    g_assert_true (gtk_widget_get_visible (GTK_WIDGET (decline)) &&
                   gtk_widget_is_sensitive (GTK_WIDGET (decline)));
  printf ("@view %u %d %d %s %d %d %d\n", count,
          phosh_calls_manager_has_incoming_call (manager),
          line && strstr (line, "SIM 1") ? 1 : line && strstr (line, "SIM 2") ? 2 : 0,
          mode, answer && g_str_equal (gtk_button_get_label (answer), "Answer"),
          answer && g_str_equal (gtk_button_get_label (answer), "Hold and answer"), !!decline);
}


static gboolean
command (GIOChannel *channel, GIOCondition condition, gpointer unused)
{
  g_autofree char *text = NULL;

  if (g_io_channel_read_line (channel, &text, NULL, NULL, NULL) != G_IO_STATUS_NORMAL ||
      text[0] == 'q') {
    g_main_loop_quit (loop);
    return G_SOURCE_REMOVE;
  }
  if (text[0] == 's') {
    refresh ();
  } else if (text[0] == 'b') {
    /* Inspect the retained panel, without reading or rebuilding a new one. */
    printf ("@buttons %d %d\n", !!find_button (review, TRUE), !!find_button (review, FALSE));
  } else if (text[0] == 'k') {
    g_clear_pointer (&previous, drop_widget);
    previous = g_steal_pointer (&review);
    g_assert_nonnull (previous);
    puts ("@kept");
  } else if (strchr ("aAdD", text[0])) {
    GtkWidget *box = g_ascii_isupper (text[0]) ? previous : review;
    GtkButton *button = find_button (box, g_ascii_tolower (text[0]) == 'a');

    g_assert_nonnull (button);
    gtk_button_clicked (button);
    gtk_button_clicked (button);
    puts ("@clicked");
  } else {
    puts ("@unknown");
  }
  fflush (stdout);
  return G_SOURCE_CONTINUE;
}


static void
on_label_notify (PhoshCall *call, GParamSpec *pspec, guint *counter)
{
  (*counter)++;
}


static void
on_review_signal (PhoshCall *call, guint *counter)
{
  (*counter)++;
}


static void
set_hints (PhoshDBusCallsCall *proxy, const char *label, const char *mode, const char *revision)
{
  GVariantDict dict;

  g_variant_dict_init (&dict, NULL);
  if (label)
    g_variant_dict_insert (&dict, "origin-label", "s", label);
  if (mode)
    g_variant_dict_insert (&dict, "a22x-review", "(ss)", mode, revision);
  phosh_dbus_calls_call_set_hints (proxy, g_variant_dict_end (&dict));
}


static void
test_hint_changes (void)
{
  g_autoptr (PhoshDBusCallsCall) proxy = phosh_dbus_calls_call_skeleton_new ();
  g_autoptr (PhoshCall) call = NULL;
  g_autoptr (GtkWidget) row = NULL;
  g_autofree char *revision = g_uuid_string_random ();
  g_autofree char *next = g_uuid_string_random ();
  guint labels = 0, reviews = 0;
  GtkLabel *state, *line;

  phosh_dbus_calls_call_set_state (proxy, CUI_CALL_STATE_INCOMING);
  phosh_dbus_calls_call_set_inbound (proxy, TRUE);
  set_hints (proxy, "Alpha", "ring", revision);
  call = phosh_call_new (proxy);
  row = g_object_ref_sink (GTK_WIDGET (phosh_call_notification_new (call)));
  state = GTK_LABEL (gtk_widget_get_template_child (row, PHOSH_TYPE_CALL_NOTIFICATION, "call_state"));
  line = GTK_LABEL (gtk_widget_get_template_child (row, PHOSH_TYPE_CALL_NOTIFICATION, "caller_detail"));
  g_assert_true (g_str_equal (gtk_label_get_text (line), "Alpha"));
  g_signal_connect (call, "notify::origin-label", G_CALLBACK (on_label_notify), &labels);
  g_signal_connect (call, "review-changed", G_CALLBACK (on_review_signal), &reviews);

  set_hints (proxy, " Alpha\t", "ring", revision);
  g_assert_cmpuint (labels, ==, 0);
  g_assert_cmpuint (reviews, ==, 0);

  set_hints (proxy, "Alpha", "wait", revision);
  g_assert_cmpuint (labels, ==, 0);
  g_assert_cmpuint (reviews, ==, 1);
  g_assert_true (g_str_equal (gtk_label_get_text (state), "Call waiting"));

  set_hints (proxy, "Alpha", "wait", next);
  g_assert_cmpuint (labels, ==, 0);
  g_assert_cmpuint (reviews, ==, 2);

  set_hints (proxy, "Beta", "wait", next);
  g_assert_cmpuint (labels, ==, 1);
  g_assert_cmpuint (reviews, ==, 2);
  g_assert_true (g_str_equal (gtk_label_get_text (line), "Beta"));

  set_hints (proxy, NULL, NULL, NULL);
  g_assert_cmpuint (labels, ==, 2);
  g_assert_cmpuint (reviews, ==, 3);
  g_assert_true (g_str_equal (gtk_label_get_text (state), "Waiting for call status"));
  g_assert_true (g_str_equal (gtk_label_get_text (line), ""));
  g_signal_handlers_disconnect_by_data (call, &labels);
  g_signal_handlers_disconnect_by_data (call, &reviews);
  gtk_widget_destroy (row);
}


static void
test_locked_notices (void)
{
  const char *filters[] = { "X-Phosh-Lockscreen-Actions", NULL };
  const char *actions[] = { "app.reply-via-sms", "Reply", "app.dial-tel", "Call back", NULL };
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autoptr (GKeyFile) keyfile = g_key_file_new ();
  g_autoptr (GDesktopAppInfo) info = NULL;

  /* This desktop entry has no lock-screen action opt-in, like Calls. */
  g_key_file_set_string (keyfile, "Desktop Entry", "Type", "Application");
  g_key_file_set_string (keyfile, "Desktop Entry", "Name", "Fixture");
  g_key_file_set_string (keyfile, "Desktop Entry", "Exec", "/usr/bin/false");
  info = g_desktop_app_info_new_from_keyfile (keyfile);
  g_assert_nonnull (info);
  for (guint i = 0; i < 4; i++) {
    gboolean unlocked = i & 1;
    g_autoptr (PhoshNotification) notice =
      phosh_notification_new (1, "Fixture", (i & 2) ? G_APP_INFO (info) : NULL,
                              "Missed call", "Synthetic body", NULL, NULL,
                              PHOSH_NOTIFICATION_URGENCY_NORMAL, (GStrv) actions,
                              FALSE, FALSE, "call.unanswered", NULL, now);
    g_autoptr (GtkWidget) content = g_object_ref_sink (
      phosh_notification_content_new (notice, unlocked, unlocked ? NULL : filters));
    GtkWidget *body = GTK_WIDGET (gtk_widget_get_template_child (content,
                                   PHOSH_TYPE_NOTIFICATION_CONTENT, "lbl_body"));
    GtkWidget *buttons = GTK_WIDGET (gtk_widget_get_template_child (content,
                                      PHOSH_TYPE_NOTIFICATION_CONTENT, "box_actions"));
    g_autoptr (GList) children = gtk_container_get_children (GTK_CONTAINER (buttons));

    g_assert_cmpuint (g_list_length (children), ==, 2);
    g_assert_cmpint (gtk_widget_get_visible (body), ==, unlocked);
    g_assert_cmpint (gtk_widget_get_visible (buttons), ==, unlocked);
    g_object_set (notice, "body", "Replacement", NULL);
    g_assert_cmpint (gtk_widget_get_visible (body), ==, unlocked);
    g_assert_cmpint (gtk_widget_get_visible (buttons), ==, unlocked);
    gtk_widget_destroy (content);
  }
}


static void
test_compatibility (void)
{
  g_autoptr (PhoshDBusCallsCall) proxy = phosh_dbus_calls_call_skeleton_new ();
  g_autoptr (PhoshCall) call = NULL;
  g_autoptr (GtkWidget) box = NULL;
  GVariantDict dict;

  phosh_dbus_calls_call_set_state (proxy, CUI_CALL_STATE_INCOMING);
  phosh_dbus_calls_call_set_inbound (proxy, TRUE);
  call = phosh_call_new (proxy);
  g_assert_null (phosh_call_notification_create_review (call));
  g_variant_dict_init (&dict, NULL);
  g_variant_dict_insert (&dict, "a22x-review", "s", "wait");
  phosh_dbus_calls_call_set_hints (proxy, g_variant_dict_end (&dict));
  box = g_object_ref_sink (phosh_call_notification_create_review (call));
  g_assert_null (find_button (box, TRUE));
  g_assert_null (find_button (box, FALSE));
  gtk_widget_destroy (box);
  g_clear_object (&box);
  g_variant_dict_init (&dict, NULL);
  phosh_dbus_calls_call_set_hints (proxy, g_variant_dict_end (&dict));
  box = g_object_ref_sink (phosh_call_notification_create_review (call));
  g_assert_null (find_button (box, TRUE));
  g_assert_null (find_button (box, FALSE));
  gtk_widget_destroy (box);
  g_clear_object (&box);
  g_object_run_dispose (G_OBJECT (call));
  g_object_run_dispose (G_OBJECT (call));
}


int
main (int argc, char **argv)
{
  g_autoptr (GIOChannel) input = NULL;

  if (!private_replay () || g_strcmp0 (g_getenv ("GSETTINGS_BACKEND"), "memory"))
    return 77;

  test_lock_init ();
  gtk_init (&argc, &argv);
  hdy_init ();
  cui_init (TRUE);
  test_compatibility ();
  test_locked_notices ();
  test_hint_changes ();
  loop = g_main_loop_new (NULL, FALSE);
  manager = phosh_calls_manager_new ();
  display = g_object_ref_sink (cui_call_display_new (NULL));
  input = g_io_channel_unix_new (0);
  g_io_add_watch (input, G_IO_IN | G_IO_HUP, command, NULL);
  puts ("@ready");
  fflush (stdout);
  g_main_loop_run (loop);
  g_clear_signal_handler (&review_changed, observed);
  g_clear_object (&observed);
  g_clear_pointer (&previous, drop_widget);
  g_clear_pointer (&review, drop_widget);
  gtk_widget_destroy (GTK_WIDGET (display));
  g_clear_object (&display);
  g_clear_object (&manager);
  g_main_loop_unref (loop);
  cui_uninit ();
  test_lock_done ();
  return 0;
}
