/* SPDX-License-Identifier: GPL-3.0-or-later
 * Observe only role, line and presence of a known fake draft. */
#include "config.h"
#include <adwaita.h>
#include <gtksourceview/gtksource.h>
#include "chatty-application.h"
#include "chatty-log.h"
#include "chatty-manager.h"
#include "chatty-main-view.h"
#include "chatty-window.h"
#include "chatty-chat-page.h"
#include "chatty-message-bar.h"
#include "chatty-mm-account-private.h"
#include "calls-private-bus.h"
#include <stdio.h>

static ChattyApplication *application;

static GtkWidget *
composer (ChattyChat **chat)
{
  GList *windows = gtk_application_get_windows (GTK_APPLICATION (application));

  for (GList *it = windows; it; it = it->next) {
    GtkWidget *view, *page;

    if (!CHATTY_IS_WINDOW (it->data))
      continue;
    view = GTK_WIDGET (gtk_widget_get_template_child (it->data, CHATTY_TYPE_WINDOW, "main_view"));
    page = GTK_WIDGET (gtk_widget_get_template_child (view, CHATTY_TYPE_MAIN_VIEW, "chat_page"));
    *chat = chatty_chat_page_get_chat (CHATTY_CHAT_PAGE (page));
    if (*chat)
      return GTK_WIDGET (gtk_widget_get_template_child (page, CHATTY_TYPE_CHAT_PAGE, "message_bar"));
  }
  return NULL;
}


static gboolean
command (GIOChannel *io, GIOCondition condition, gpointer unused)
{
  g_autofree char *text = NULL;
  ChattyChat *chat = NULL;
  GtkWidget *bar = composer (&chat);
  ChattyAccount *account = chatty_manager_get_mm_account (chatty_manager_get_default ());
  gboolean ask = FALSE;
  g_autoptr(GPtrArray) routes = chatty_mm_account_routes (CHATTY_MM_ACCOUNT (account), FALSE, &ask);

  if (g_io_channel_read_line (io, &text, NULL, NULL, NULL) != G_IO_STATUS_NORMAL || text[0] == 'q') {
    g_application_quit (G_APPLICATION (application));
    return G_SOURCE_REMOVE;
  }
  if (text[0] == 'r') {
    guint verified = 0;

    for (guint i = 0; i < routes->len; i++)
      verified += chatty_mm_route_verified (g_ptr_array_index (routes, i));
    printf ("@routes %u %u %u\n", routes->len, verified,
            chatty_account_get_status (account) == CHATTY_CONNECTED);
  } else if (!bar) {
    puts ("@empty");
  } else {
    GtkTextBuffer *buffer = GTK_TEXT_BUFFER (gtk_widget_get_template_child (bar, CHATTY_TYPE_MESSAGE_BAR,
                                                                          "message_buffer"));
    GtkWidget *send = GTK_WIDGET (gtk_widget_get_template_child (bar, CHATTY_TYPE_MESSAGE_BAR,
                                                                "send_message_button"));
    GtkWidget *button = gtk_widget_get_prev_sibling (send);
    const char *label = gtk_menu_button_get_label (GTK_MENU_BUTTON (button));
    const char *name = chatty_chat_get_chat_name (chat);
    const char *key = g_object_get_data (G_OBJECT (chat), "mm-call-reply-key");
    const char *once = g_object_get_data (G_OBJECT (chat), "mm-sms-line");
    g_autofree char *draft = NULL;
    guint slot = 0, match = 0;

    if (text[0] == 'd') {
      gtk_text_buffer_set_text (buffer, text[1] == 'a' ? "keep" : "other", -1);
      puts ("@edited");
      goto done;
    }
    if (text[0] == 'b') {
      g_object_set_data (G_OBJECT (chat), "draft-attachments", GINT_TO_POINTER (text[1] == '1'));
      puts ("@guard");
      goto done;
    }

    g_object_get (buffer, "text", &draft, NULL);
    if (gtk_widget_get_visible (button) && label)
      slot = strstr (label, "SIM 1") ? 1 : strstr (label, "SIM 2") ? 2 : 0;
    for (guint i = 0; i < routes->len; i++) {
      ChattyMmRoute *route = g_ptr_array_index (routes, i);

      if (chatty_mm_route_matches_reply (route, key) &&
          !g_strcmp0 (chatty_mm_route_selection (route), once))
        match++;
    }
    printf ("@draft %d %u %u %u %d\n",
            g_str_has_suffix (name, "7") ? 1 : g_str_has_suffix (name, "8") ? 2 : 0,
            slot, match, !!gtk_widget_has_css_class (button, "accent"),
            !*draft ? 0 : g_str_equal (draft, "keep") ? 1 : g_str_equal (draft, "other") ? 2 : -1);
  }
done:
  fflush (stdout);
  return G_SOURCE_CONTINUE;
}


static gboolean
ready (gpointer unused)
{
  g_autoptr(GIOChannel) input = g_io_channel_unix_new (0);

  g_io_add_watch (input, G_IO_IN | G_IO_HUP, command, NULL);
  puts ("@ready");
  fflush (stdout);
  return G_SOURCE_REMOVE;
}


int
main (int argc, char **argv)
{
  char *args[] = { "reply-chatty-private", "--gapplication-service", NULL };
  int result;

  if (!private_replay () || g_strcmp0 (g_getenv ("GSETTINGS_BACKEND"), "memory"))
    return 77;
  gtk_init ();
  adw_init ();
  g_set_prgname (CHATTY_APP_ID);
  chatty_log_init ();
  gtk_source_init ();
  application = chatty_application_new ();
  g_timeout_add (25, ready, NULL);
  result = g_application_run (G_APPLICATION (application), 2, args);
  g_object_unref (application);
  return result;
}
