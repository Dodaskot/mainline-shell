/* SPDX-License-Identifier: GPL-3.0-or-later
 * Private GTK driver. No command takes a telephone number. */
#include "calls-application.h"
#include "calls-manager.h"
#include "calls-new-call-box.h"
#include "calls-private-bus.h"
#include "calls-ui-call-data.h"
#include <stdio.h>

static CallsApplication *app;
static CallsNewCallBox *box;
static GtkListBox *mailbox;
static AdwExpanderRow *group;


static GtkWidget *
find_widget (GtkWidget *root, GType type, const char *icon, guint slot)
{
  if (g_type_is_a (G_OBJECT_TYPE (root), type)) {
    if (icon && !g_strcmp0 (gtk_button_get_icon_name (GTK_BUTTON (root)), icon))
      return root;
    if (slot) {
      const char *label = adw_preferences_row_get_title (ADW_PREFERENCES_ROW (root));

      if (label && strstr (label, slot == 1 ? "SIM 1" : "SIM 2"))
        return root;
    } else if (!icon) {
      return root;
    }
  }
  for (GtkWidget *w = gtk_widget_get_first_child (root); w; w = gtk_widget_get_next_sibling (w)) {
    GtkWidget *found = find_widget (w, type, icon, slot);
    if (found)
      return found;
  }
  return NULL;
}


static AdwAlertDialog *
dialog (void)
{
  GtkRoot *root = gtk_widget_get_root (GTK_WIDGET (box));
  AdwDialog *d = adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (root));

  return ADW_IS_ALERT_DIALOG (d) ? ADW_ALERT_DIALOG (d) : NULL;
}


static const char *
indication (const char *s)
{
  if (!g_strcmp0 (s, "Voicemail status unavailable")) return "unknown";
  if (!g_strcmp0 (s, "No new voicemail")) return "empty";
  if (!g_strcmp0 (s, "New voicemail")) return "new";
  if (!g_strcmp0 (s, "1 new voicemail message")) return "one";
  if (!g_strcmp0 (s, "3 new voicemail messages")) return "several";
  if (!g_strcmp0 (s, "255+ new voicemail messages")) return "many";
  return "unexpected";
}


/* The indication, then what is said about a missing number, if anything. */
static char *
status (GtkWidget *row)
{
  g_auto (GStrv) parts = g_strsplit (adw_action_row_get_subtitle (ADW_ACTION_ROW (row)), " · ", 2);
  const char *number = !parts[1] ? "" : !strcmp (parts[1], "No number") ? "-none" :
                       !strcmp (parts[1], "Number not known") ? "-unread" : "-unexpected";

  return g_strconcat (indication (parts[0]), number, NULL);
}


static GtkWidget *
row_at (guint slot)
{
  if (!gtk_widget_get_visible (GTK_WIDGET (mailbox)))
    return NULL;
  return find_widget (GTK_WIDGET (group), ADW_TYPE_ACTION_ROW, NULL, slot);
}


static gboolean
command (GIOChannel *io, GIOCondition condition, gpointer unused)
{
  g_autofree char *text = NULL;
  AdwAlertDialog *d = dialog ();

  if (g_io_channel_read_line (io, &text, NULL, NULL, NULL) != G_IO_STATUS_NORMAL ||
      text[0] == 'q') {
    g_application_quit (G_APPLICATION (app));
    return G_SOURCE_REMOVE;
  }

  if (text[0] == 'n') {
    g_autoptr (GList) calls = calls_manager_get_calls (calls_manager_get_default ());

    printf ("@count %u %u\n", g_list_length (calls),
            g_list_model_get_n_items (calls_manager_get_origins (calls_manager_get_default ())));
  } else if (text[0] == 's') {
    const char *title = adw_expander_row_get_subtitle (group);

    printf ("@mail %d %d %d", gtk_widget_get_visible (GTK_WIDGET (mailbox)),
            !!d, !g_strcmp0 (title, "New voicemail on both lines"));
    for (guint i = 1; i <= 2; i++) {
      GtkWidget *row = row_at (i);
      if (!row || !gtk_widget_get_visible (row)) {
        printf (" absent");
      } else {
        GtkWidget *button = find_widget (row, GTK_TYPE_BUTTON, "call-start-symbolic", 0);
        g_autofree char *shown = status (row);

        g_assert_nonnull (button);
        printf (" %s/%d", shown, gtk_widget_get_sensitive (button));
      }
    }
    puts ("");
  } else if (!private_replay ()) {
    puts ("@blocked");
  } else if (text[0] == 'e' || text[0] == 'l') {
    GtkWidget *row = row_at (text[1] == '1' ? 1 : 2);
    GtkWidget *button = row && gtk_widget_get_visible (row) ?
        find_widget (row, GTK_TYPE_BUTTON,
                     text[0] == 'e' ? "document-edit-symbolic" : "call-start-symbolic", 0) : NULL;
    if (button && gtk_widget_is_sensitive (button)) {
      adw_expander_row_set_expanded (group, TRUE);
      g_signal_emit_by_name (button, "clicked");
      puts ("@clicked");
    } else {
      puts ("@disabled");
    }
  } else if (text[0] == 'x') {
    g_signal_emit_by_name (app, "main-window-closed");
    puts ("@closed");
  } else if (text[0] == 'i' && d) {
    GtkWidget *entry = adw_alert_dialog_get_extra_child (d);
    g_autofree char *target = g_strnfill (text[1] == 'm' ? 16 : 8, text[1] == 'e' ? '5' : '4');

    g_assert_true (GTK_IS_PASSWORD_ENTRY (entry));
    gtk_editable_set_text (GTK_EDITABLE (entry),
                           text[1] == 's' ? "*#" : text[1] == 'p' ? "tel:" :
                           text[1] == 'b' ? "abc" : text[1] == 'd' ? "4,4" : target);
    printf ("@entry %d\n", adw_alert_dialog_get_response_enabled (d, "save"));
  } else if (d && (text[0] == 'r' || text[0] == 'c' || text[0] == 'a')) {
    const char *id = text[0] == 'r' ? "remove" : text[0] == 'a' ? "save" : "cancel";

    if (adw_alert_dialog_has_response (d, id) && adw_alert_dialog_get_response_enabled (d, id)) {
      g_object_ref (d);
      g_signal_emit_by_name (d, "response", id);
      g_assert_cmpuint (gtk_editable_get_text (GTK_EDITABLE (adw_alert_dialog_get_extra_child (d)))[0],
                        ==, 0);
      adw_dialog_force_close (ADW_DIALOG (d));
      g_object_unref (d);
      puts ("@response");
    } else {
      puts ("@disabled");
    }
  } else {
    puts ("@inactive");
  }
  fflush (stdout);
  return G_SOURCE_CONTINUE;
}


static gboolean
ready (gpointer unused)
{
  GList *windows = gtk_application_get_windows (GTK_APPLICATION (app));
  g_autoptr (GIOChannel) input = g_io_channel_unix_new (0);

  for (GList *w = windows; !box && w; w = w->next)
    box = CALLS_NEW_CALL_BOX (find_widget (w->data, CALLS_TYPE_NEW_CALL_BOX, NULL, 0));
  if (!box)
    return G_SOURCE_CONTINUE;
  gtk_window_present (GTK_WINDOW (gtk_widget_get_root (GTK_WIDGET (box))));
  mailbox = GTK_LIST_BOX (gtk_widget_get_template_child (GTK_WIDGET (box), CALLS_TYPE_NEW_CALL_BOX,
                          "mailbox"));
  group = ADW_EXPANDER_ROW (gtk_widget_get_template_child (GTK_WIDGET (box), CALLS_TYPE_NEW_CALL_BOX,
                            "mail_group"));
  g_assert_nonnull (mailbox);
  g_assert_nonnull (group);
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
  char *args[] = { "mail-private", "--gapplication-service", NULL };
  int result;

  if (!private_replay () || g_strcmp0 (g_getenv ("GSETTINGS_BACKEND"), "memory"))
    return 77;
  settings = g_settings_new ("org.gnome.Calls");
  g_settings_set_strv (settings, "autoload-plugins", plugins);
  app = calls_application_new ();
  g_timeout_add (20, ready, NULL);
  result = g_application_run (G_APPLICATION (app), 2, args);
  g_object_unref (app);
  return result;
}
