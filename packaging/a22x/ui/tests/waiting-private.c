/* SPDX-License-Identifier: GPL-3.0-or-later
 * Private GTK event driver. No dial target, only buttons of a displayed
 * synthetic call on the same unique owner as the private replay. */
#include "calls-application.h"
#include "calls-call-window.h"
#include "calls-manager.h"
#include "calls-call-record-row.h"
#include "calls-ui-call-data.h"
#include <cui-call-display.h>
#include <stdio.h>
#include <string.h>

static CallsApplication *application;
static CallsCallRecord *missed;

#include "calls-private-bus.h"

static CallsCallWindow *
call_window (void)
{
  GList *windows = gtk_application_get_windows (GTK_APPLICATION (application));

  for (GList *it = windows; it; it = it->next)
    if (CALLS_IS_CALL_WINDOW (it->data))
      return it->data;
  return NULL;
}


static gboolean
command (GIOChannel *io, GIOCondition condition, gpointer unused)
{
  g_autofree char *text = NULL;
  CallsCallWindow *window = call_window ();
  GtkWidget *current = NULL, *other = NULL;
  CuiCall *call;
  GAction *context;
  g_autoptr (GVariant) value = NULL;
  const char *mode, *hint;
  gboolean route, keep;

  if (g_io_channel_read_line (io, &text, NULL, NULL, NULL) != G_IO_STATUS_NORMAL ||
      text[0] == 'q') {
    g_application_quit (G_APPLICATION (application));
    return G_SOURCE_REMOVE;
  }

  if (text[0] == 'n') {
    g_autoptr (GList) calls = calls_manager_get_calls (calls_manager_get_default ());
    guint live = 0;

    for (GList *it = calls; it; it = it->next)
      live += cui_call_get_state (CUI_CALL (it->data)) != CUI_CALL_STATE_DISCONNECTED;
    printf ("@count %u %u\n", live,
            g_list_model_get_n_items (calls_manager_get_origins (calls_manager_get_default ())));
    goto done;
  }

  if (window) {
    GtkStack *stack = GTK_STACK (gtk_widget_get_template_child (GTK_WIDGET (window),
                                  CALLS_TYPE_CALL_WINDOW, "call_stack"));
    current = gtk_stack_get_visible_child (stack);
    other = GTK_WIDGET (gtk_widget_get_template_child (GTK_WIDGET (window),
                        CALLS_TYPE_CALL_WINDOW, "other_call"));
  }
  if (text[0] == 'i') {
    if (missed) {
      g_autoptr (CallsCallRecordRow) row = g_object_ref_sink (calls_call_record_row_new (missed));

      if (gtk_widget_activate_action (GTK_WIDGET (row), "row-history.new-sms", NULL))
        puts ("@history");
      else
        puts ("@disabled");
    } else {
      puts ("@none");
    }
    goto done;
  }
  if (text[0] == 'm' || text[0] == 'j') {
    GtkWidget *reply = window ? GTK_WIDGET (gtk_widget_get_template_child (GTK_WIDGET (window),
                                           CALLS_TYPE_CALL_WINDOW, "reply_sms")) : NULL;

    if (reply && gtk_widget_get_visible (reply) && gtk_widget_is_sensitive (reply)) {
      if (text[0] == 'm')
        g_signal_emit_by_name (reply, "clicked");
      puts ("@reply");
    } else {
      puts ("@disabled");
    }
    goto done;
  }
  if (!current || !CUI_IS_CALL_DISPLAY (current) ||
      !(call = cui_call_display_get_call (CUI_CALL_DISPLAY (current))) ||
      !(context = g_object_get_data (G_OBJECT (call), "calls-a22x-context"))) {
    puts ("@empty");
    goto done;
  }
#define CHILD(id) GTK_WIDGET (gtk_widget_get_template_child (current, CUI_TYPE_CALL_DISPLAY, id))
#define USABLE(w) (gtk_widget_get_visible (w) && gtk_widget_is_sensitive (w))
  if (text[0] == 'k') {
    CallsCallRecord *record = g_object_get_data (G_OBJECT (call), "calls-call-record");

    g_set_object (&missed, record);
    puts (record ? "@captured" : "@none");
    goto done;
  }
  value = g_action_get_state (context);
  g_variant_get (value, "(&s&sbb&o)", &mode, &hint, &route, &keep, NULL);
  if (text[0] == 's') {
    GtkLabel *line = GTK_LABEL (CHILD ("line_context"));
    GtkButton *wait = GTK_BUTTON (CHILD ("answer_waiting"));
    const char *label = gtk_label_get_text (line);
    const char *wait_label = gtk_label_get_text (GTK_LABEL (gtk_button_get_child (wait)));

    double elapsed = -1;

    /* Reading a duration must not invoke a setter for a different GType. */
    g_object_get (call, "active-time", &elapsed, NULL);
    g_assert_cmpfloat (elapsed, >=, 0);
    g_assert_cmpstr (label, ==, hint);
    if (g_str_equal (mode, "wait")) {
      g_assert_nonnull (strstr (label, "Call waiting on this line"));
      g_assert_cmpstr (wait_label, ==, "Hold and answer");
    }
    if (g_str_equal (mode, "other") && cui_call_get_state (call) == CUI_CALL_STATE_INCOMING)
      g_assert_nonnull (strstr (label, "Another line is busy"));
    if (g_str_equal (mode, "swap"))
      g_assert_cmpstr (gtk_label_get_text (GTK_LABEL (CHILD ("hold_label"))), ==, "Swap");
    printf ("@view %s %d %d %d %d %d %d %d %d %d %d %d\n", mode,
            strstr (label, "SIM 1") ? 1 : strstr (label, "SIM 2") ? 2 : 0,
            USABLE (CHILD ("answer")), USABLE (GTK_WIDGET (wait)),
            USABLE (CHILD ("hold")), USABLE (other), route, keep,
            USABLE (CHILD ("mute")), USABLE (CHILD ("speaker")),
            gtk_widget_get_visible (CHILD ("controls")),
            gtk_widget_get_sensitive (current));
  } else if (!private_replay ()) {
    puts ("@refused");
  } else if (text[0] == 'u') {
    cui_call_accept (call); /* Unqualified accept cannot imply hold. */
    puts ("@plain");
  } else {
    GtkWidget *button = text[0] == 'w' ? CHILD ("answer_waiting") :
                        text[0] == 'a' ? CHILD ("answer") :
                        text[0] == 'h' ? CHILD ("hang_up") :
                        text[0] == 't' ? CHILD ("hold") :
                        text[0] == 'v' ? other : NULL;

    if (!button || !USABLE (button)) {
      puts ("@disabled");
    } else {
      g_signal_emit_by_name (button, "clicked");
      puts ("@clicked");
    }
  }
done:
  fflush (stdout);
  return G_SOURCE_CONTINUE;
}


static gboolean
ready (gpointer unused)
{
  g_autoptr (GIOChannel) input = g_io_channel_unix_new (0);

  if (!call_window ())
    return G_SOURCE_CONTINUE;
  g_io_add_watch (input, G_IO_IN | G_IO_HUP, command, NULL);
  puts ("@ready");
  fflush (stdout);
  return G_SOURCE_REMOVE;
}


int
main (int argc, char **argv)
{
  g_autoptr (GSettings) settings = NULL;
  const char *plugins[] = { "mm", NULL };
  char *args[] = { "waiting-private", "--gapplication-service", NULL };
  int result;

  if (!private_replay () || g_strcmp0 (g_getenv ("GSETTINGS_BACKEND"), "memory"))
    return 77;

  settings = g_settings_new ("org.gnome.Calls");
  g_settings_set_strv (settings, "autoload-plugins", plugins);
  application = calls_application_new ();
  g_timeout_add (20, ready, NULL);
  result = g_application_run (G_APPLICATION (application), 2, args);
  g_clear_object (&missed);
  g_object_unref (application);
  return result;
}
