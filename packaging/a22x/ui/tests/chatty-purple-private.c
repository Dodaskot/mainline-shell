/* SPDX-License-Identifier: GPL-3.0-or-later */
#undef G_DISABLE_ASSERT
#include <glib.h>
#include "purple-init.h"
#include "chatty-pp-account.h"

int
main (int argc, char **argv)
{
  ChattyPpAccount *account;
  PurpleAccount *purple;
  PurplePlugin *plugin;
  g_autofree char *plugin_path = NULL;
  const char *home;
  const char *bus;

  g_test_init (&argc, &argv, NULL);
  g_assert_cmpint (argc, ==, 2);
  home = g_getenv ("HOME");
  g_assert_nonnull (home);
  g_assert_cmpstr (home, ==, g_test_get_dir (G_TEST_BUILT));
  g_assert_cmpstr (home, ==, g_getenv ("XDG_RUNTIME_DIR"));
  bus = g_getenv ("DBUS_SYSTEM_BUS_ADDRESS");
  g_assert_nonnull (bus);
  g_assert_true (g_str_has_prefix (bus, "unix:path=/tmp/a22x-v5-bus-"));
  g_assert_cmpstr (bus, ==, g_getenv ("DBUS_SESSION_BUS_ADDRESS"));

  purple_plugins_add_search_path (argv[1]);
  test_purple_init ();
  plugin = purple_find_prpl ("prpl-jabber");
  g_assert_nonnull (plugin);
  g_assert_true (purple_plugin_is_loaded (plugin));
  plugin_path = g_build_filename (argv[1], "libxmpp.so", NULL);
  g_assert_cmpstr (plugin->path, ==, plugin_path);
  account = chatty_pp_account_new (CHATTY_PROTOCOL_XMPP, "sandbox@example.invalid", NULL, FALSE);
  g_assert_true (CHATTY_IS_PP_ACCOUNT (account));
  g_assert_cmpstr (chatty_account_get_protocol_name (CHATTY_ACCOUNT (account)), ==, "XMPP");
  purple = chatty_pp_account_get_account (account);
  g_assert_nonnull (purple);
  g_assert_cmpstr (purple_account_get_protocol_id (purple), ==, "prpl-jabber");
  g_assert_true (purple_account_is_disconnected (purple));
  g_object_unref (account);
  account = chatty_pp_account_new_purple (purple, FALSE);
  g_assert_true (CHATTY_IS_PP_ACCOUNT (account));
  g_assert_cmpstr (chatty_account_get_protocol_name (CHATTY_ACCOUNT (account)), ==, "XMPP");
  g_assert_true (purple_account_is_disconnected (purple));
  g_object_unref (account);
  purple_account_destroy (purple);
  purple_core_quit ();
  g_print ("PASS XMPP plugin and disconnected Chatty/libpurple account round trip\n");
  return 0;
}
