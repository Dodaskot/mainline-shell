/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mobile-line-authority.h"
#include "a22x-line-style.h"

static GVariant *
fixture (guint version, const char *path, const char *sim, guint slot,
         guint64 epoch, guint flags, gboolean third)
{
  GVariantBuilder entries;

  g_variant_builder_init (&entries, G_VARIANT_TYPE ("a{o(outu)}"));
  g_variant_builder_add (&entries, "{o(outu)}", LINE_MM_ROOT "/Modem/blue",
                         LINE_MM_ROOT "/SIM/work", 2u, (guint64) 99, 3u);
  g_variant_builder_add (&entries, "{o(outu)}", path, sim, slot, epoch, flags);
  if (third)
    g_variant_builder_add (&entries, "{o(outu)}", LINE_MM_ROOT "/Modem/green",
                           LINE_MM_ROOT "/SIM/other", 3u, (guint64) 64, 1u);
  return g_variant_ref_sink (g_variant_new ("(ua{o(outu)})", version, &entries));
}

#define PRIMARY LINE_MM_ROOT "/Modem/orange"
#define CARD LINE_MM_ROOT "/SIM/home"

static void
test_normal (void)
{
  for (guint flags = 0; flags <= 3; flags++) {
    g_autoptr (GVariant) body = fixture (1, PRIMARY, CARD, 1, G_MAXUINT64, flags, FALSE);
    g_autoptr (GVariant) valid = line_snapshot (body);
    const char *sim;
    guint slot, mask;
    guint64 epoch;

    g_assert_nonnull (valid);
    g_assert_true (g_variant_lookup (valid, PRIMARY, "(&outu)", &sim, &slot, &epoch, &mask));
    g_assert_cmpstr (sim, ==, CARD);
    g_assert_cmpuint (slot, ==, 1);
    g_assert_cmpuint (epoch, ==, G_MAXUINT64);
    g_assert_cmpuint (mask, ==, flags);
  }
}

static void
test_malformed (void)
{
  g_autoptr (GVariant) wrong_type = g_variant_ref_sink (g_variant_new ("(u)", 1u));
  g_autoptr (GVariant) extra = g_variant_ref_sink (g_variant_new ("(ua{o(outu)}a{o(utb)})", 1u, NULL, NULL));
  GVariant *inputs[] = {
    fixture (0, PRIMARY, CARD, 1, 3, 3, FALSE),
    fixture (2, PRIMARY, CARD, 1, 3, 3, FALSE),
    fixture (1, PRIMARY, CARD, 0, 3, 3, FALSE),
    fixture (1, PRIMARY, CARD, 2, 3, 3, FALSE),
    fixture (1, PRIMARY, CARD, 3, 3, 3, FALSE),
    fixture (1, PRIMARY, CARD, 1, 0, 3, FALSE),
    fixture (1, PRIMARY, CARD, 1, 3, 4, FALSE),
    fixture (1, PRIMARY, CARD, 1, 3, 0x80000000u, FALSE),
    fixture (1, PRIMARY, CARD, 1, 3, 3, TRUE),
    fixture (1, LINE_MM_ROOT "/Modem/blue", CARD, 1, 3, 3, FALSE),
    fixture (1, PRIMARY, LINE_MM_ROOT "/SIM/work", 1, 3, 3, FALSE),
    fixture (1, PRIMARY, LINE_MM_ROOT "/SIM/home/child", 1, 3, 3, FALSE),
    fixture (1, LINE_MM_ROOT "/Modem/blue/child", CARD, 1, 3, 3, FALSE),
    fixture (1, "/", CARD, 1, 3, 3, FALSE),
    fixture (1, PRIMARY, "/", 1, 3, 3, FALSE)
  };

  g_assert_null (line_snapshot (NULL));
  g_assert_null (line_snapshot (wrong_type));
  g_assert_null (line_snapshot (extra));
  for (guint i = 0; i < G_N_ELEMENTS (inputs); i++) {
    g_assert_null (line_snapshot (inputs[i]));
    g_variant_unref (inputs[i]);
  }
}

static void
denied (gboolean current, gpointer data)
{
  g_assert_false (current);
  (*(guint *) data)++;
}

static void
test_absent (void)
{
  guint calls = 0;

  g_assert_false (line_authority_live (NULL, NULL));
  g_assert_null (line_authority_key (NULL, NULL, LINE_VOICE));
  g_assert_null (line_authority_key (NULL, NULL, LINE_SMS));
  line_authority_read (NULL, denied, &calls);
  g_assert_cmpuint (calls, ==, 1);
}

static void
test_schema (void)
{
  g_autoptr (GSettings) settings = a22x_line_styles ();
  g_autofree char *voice = NULL, *sms = NULL;

  g_assert_false (line_defaults_supported (NULL));
  if (g_getenv ("TEST_OLD_SCHEMA")) {
    g_assert_false (line_defaults_supported (settings));
    return;
  }
  g_assert_true (line_defaults_supported (settings));
  voice = g_settings_get_string (settings, LINE_DEFAULT_VOICE);
  sms = g_settings_get_string (settings, LINE_DEFAULT_SMS);
  g_assert_cmpstr (voice, ==, LINE_ASK);
  g_assert_cmpstr (sms, ==, LINE_ASK);
  g_assert_null (g_settings_get_user_value (settings, LINE_DEFAULT_VOICE));
  g_assert_null (g_settings_get_user_value (settings, LINE_DEFAULT_SMS));
}

/* Each instance starts its own GTestDBus and uses its explicit address.
 * Normal system and session bus discovery is never used. */
typedef struct {
  guint reads, events, callbacks;
  gboolean current, hold, deny;
  guint flags;
  guint64 epoch;
  GDBusMethodInvocation *held;
} Probe;

#define AWAIT(condition) G_STMT_START {                     \
  gint64 deadline = g_get_monotonic_time () + 3000000;     \
  while (!(condition) && g_get_monotonic_time () < deadline) { \
    g_main_context_iteration (NULL, FALSE);                \
    g_usleep (1000);                                        \
  }                                                        \
  g_assert_true (condition);                               \
} G_STMT_END

static const char xml[] =
  "<node><interface name='" LINE_AUTH_IFACE "'>"
  "<method name='GetMobileLines'>"
  "<arg direction='out' type='u'/>"
  "<arg direction='out' type='a{o(outu)}'/>"
  "</method><signal name='Changed'/></interface></node>";

static void
reply (GDBusMethodInvocation *invocation, Probe *probe)
{
  g_autoptr (GVariant) value = fixture (1, PRIMARY, CARD, 1, probe->epoch, probe->flags, FALSE);

  g_dbus_method_invocation_return_value (invocation, value);
}

static void
handle (GDBusConnection *bus, const char *sender, const char *path, const char *interface,
        const char *method, GVariant *parameters, GDBusMethodInvocation *invocation, gpointer data)
{
  Probe *probe = data;
  GDBusMessage *message = g_dbus_method_invocation_get_message (invocation);

  g_assert_cmpstr (method, ==, "GetMobileLines");
  g_assert_true (g_variant_is_of_type (parameters, G_VARIANT_TYPE_UNIT));
  g_assert_true (g_str_equal (g_dbus_message_get_destination (message),
                              g_dbus_connection_get_unique_name (bus)));
  g_assert_true ((g_dbus_message_get_flags (message) & G_DBUS_MESSAGE_FLAGS_NO_AUTO_START) != 0);
  probe->reads++;
  if (probe->hold) {
    g_assert_null (probe->held);
    probe->held = invocation;
  } else if (probe->deny) {
    g_dbus_method_invocation_return_dbus_error (invocation, "org.freedesktop.DBus.Error.AccessDenied",
                                               "Synthetic denial");
  } else {
    reply (invocation, probe);
  }
}

static const GDBusInterfaceVTable vtable = { .method_call = handle };

static void
notify (GObject *object)
{
  Probe *probe = g_object_get_data (object, "probe");

  probe->events++;
}

static void
checked (gboolean current, gpointer data)
{
  Probe *probe = data;

  probe->callbacks++;
  probe->current = current;
}

static GDBusConnection *
connect_private (GTestDBus *test)
{
  g_autoptr (GError) error = NULL;
  GDBusConnection *bus = g_dbus_connection_new_for_address_sync (
    g_test_dbus_get_bus_address (test),
    G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT | G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION,
    NULL, NULL, &error);

  g_assert_no_error (error);
  g_dbus_connection_set_exit_on_close (bus, FALSE);
  return bus;
}

static void
own_name (GDBusConnection *server, gboolean own)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) result = g_dbus_connection_call_sync (
    server, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
    own ? "RequestName" : "ReleaseName",
    own ? g_variant_new ("(su)", LINE_MM_NAME, 4u) : g_variant_new ("(s)", LINE_MM_NAME),
    G_VARIANT_TYPE ("(u)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 2000, NULL, &error);
  guint status;

  g_assert_no_error (error);
  g_variant_get (result, "(u)", &status);
  g_assert_cmpuint (status, ==, 1);
}

static void
signal_changed (GDBusConnection *server)
{
  g_autoptr (GError) error = NULL;

  g_assert_true (g_dbus_connection_emit_signal (server, NULL, LINE_MM_ROOT, LINE_AUTH_IFACE,
                                               "Changed", NULL, &error));
  g_assert_no_error (error);
}

static GDBusProxy *
modem_proxy (GDBusConnection *client)
{
  g_autoptr (GError) error = NULL;
  GDBusProxy *modem = g_dbus_proxy_new_sync (
    client, G_DBUS_PROXY_FLAGS_DO_NOT_LOAD_PROPERTIES | G_DBUS_PROXY_FLAGS_DO_NOT_CONNECT_SIGNALS |
            G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START,
    NULL, LINE_MM_NAME, PRIMARY, LINE_MM_NAME ".Modem", NULL, &error);

  g_assert_no_error (error);
  g_dbus_proxy_set_cached_property (modem, "PrimarySimSlot", g_variant_new_uint32 (1));
  g_dbus_proxy_set_cached_property (modem, "SimSlots", g_variant_new_objv ((const char *[]){ CARD, "/" }, 2));
  g_dbus_proxy_set_cached_property (modem, "Sim", g_variant_new_object_path (CARD));
  return modem;
}

static char *
exercise_owner (GTestDBus *test, GDBusConnection *client, gboolean extended, char **name)
{
  Probe probe = { .flags = 3, .epoch = 7 };
  g_autoptr (GObject) target = g_object_new (G_TYPE_OBJECT, NULL);
  g_autoptr (GDBusConnection) server = connect_private (test);
  g_autoptr (GDBusProxy) proxy = NULL;
  g_autoptr (GError) error = NULL;
  g_autoptr (GDBusNodeInfo) node = g_dbus_node_info_new_for_xml (xml, &error);
  g_autofree char *sms = NULL, *voice = NULL;
  LineAuthority *auth;
  guint id;

  g_assert_no_error (error);
  id = g_dbus_connection_register_object (server, LINE_MM_ROOT, node->interfaces[0],
                                          &vtable, &probe, NULL, &error);
  g_assert_no_error (error);
  own_name (server, TRUE);
  if (name)
    *name = g_strdup (g_dbus_connection_get_unique_name (server));
  proxy = modem_proxy (client);
  g_object_set_data (target, "probe", &probe);
  auth = line_authority_new (target, proxy, notify);
  g_assert_nonnull (auth);
  AWAIT (!auth->pending);
  g_assert_cmpuint (probe.reads, ==, 1);
  g_assert_cmpuint (probe.events, ==, 1);
  voice = line_authority_key (auth, proxy, LINE_VOICE);
  sms = line_authority_key (auth, proxy, LINE_SMS);
  g_assert_nonnull (voice);
  g_assert_nonnull (sms);
  g_assert_true (g_str_has_prefix (voice, "v1:") && strlen (voice) == 67);
  g_assert_false (g_str_equal (voice, sms));

  if (extended) {
    g_autofree char *fresh = NULL;
    guint reads;
    guint64 revision;

    g_dbus_proxy_set_cached_property (proxy, "PrimarySimSlot", g_variant_new_uint32 (2));
    g_assert_null (line_authority_key (auth, proxy, LINE_VOICE));
    g_dbus_proxy_set_cached_property (proxy, "PrimarySimSlot", g_variant_new_uint32 (1));
    g_dbus_proxy_set_cached_property (proxy, "SimSlots", g_variant_new_objv ((const char *[]){ CARD, CARD }, 2));
    g_assert_null (line_authority_key (auth, proxy, LINE_VOICE));
    g_dbus_proxy_set_cached_property (proxy, "SimSlots", g_variant_new_objv ((const char *[]){ CARD, "/" }, 2));
    g_dbus_proxy_set_cached_property (proxy, "Sim", g_variant_new_object_path ("/"));
    g_assert_null (line_authority_key (auth, proxy, LINE_VOICE));
    g_dbus_proxy_set_cached_property (proxy, "Sim", g_variant_new_object_path (CARD));

    probe.epoch++;
    line_authority_read (auth, checked, &probe);
    AWAIT (probe.callbacks == 1);
    g_assert_true (probe.current);
    fresh = line_authority_key (auth, proxy, LINE_VOICE);
    g_assert_nonnull (fresh);
    g_assert_false (g_str_equal (fresh, voice));

    revision = auth->revision;
    probe.flags = LINE_SMS;
    signal_changed (server);
    AWAIT (auth->revision > revision && !auth->pending);
    g_assert_null (line_authority_key (auth, proxy, LINE_VOICE));
    g_clear_pointer (&fresh, g_free);
    fresh = line_authority_key (auth, proxy, LINE_SMS);
    g_assert_nonnull (fresh);

    revision = auth->revision;
    probe.deny = TRUE;
    signal_changed (server);
    AWAIT (auth->revision > revision && !auth->pending);
    g_assert_null (line_authority_key (auth, proxy, LINE_SMS));

    probe.deny = FALSE;
    g_assert_true (g_dbus_connection_unregister_object (server, id));
    revision = auth->revision;
    signal_changed (server);
    AWAIT (auth->revision > revision && !auth->pending);
    g_assert_null (line_authority_key (auth, proxy, LINE_SMS));
    g_assert_null (auth->lines);
    id = g_dbus_connection_register_object (server, LINE_MM_ROOT, node->interfaces[0],
                                            &vtable, &probe, NULL, &error);
    g_assert_no_error (error);

    probe.flags = 3;
    probe.hold = TRUE;
    signal_changed (server);
    AWAIT (probe.held != NULL);
    reads = probe.reads;
    revision = auth->revision;
    signal_changed (server);
    signal_changed (server);
    AWAIT (auth->revision == revision + 2);
    g_assert_cmpuint (probe.reads, ==, reads);
    probe.hold = FALSE;
    reply (g_steal_pointer (&probe.held), &probe);
    AWAIT (!auth->pending);
    g_assert_cmpuint (probe.reads, ==, reads + 1);
    g_assert_nonnull (auth->lines);

    probe.hold = TRUE;
    line_authority_read (auth, checked, &probe);
    AWAIT (probe.held != NULL);
  }

  own_name (server, FALSE);
  AWAIT (auth->closed);
  g_assert_null (line_authority_key (auth, proxy, LINE_VOICE));
  if (extended) {
    AWAIT (probe.callbacks == 2);
    g_assert_false (probe.current);
    reply (g_steal_pointer (&probe.held), &probe);
  }
  line_authority_free (auth);
  g_assert_true (g_dbus_connection_unregister_object (server, id));
  g_assert_true (g_dbus_connection_close_sync (server, NULL, NULL));
  return g_steal_pointer (&voice);
}

static char *
exercise_bus (gboolean extended, char **name)
{
  g_autoptr (GTestDBus) test = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_autoptr (GDBusConnection) client = NULL;
  g_autofree char *key = NULL;

  g_test_dbus_up (test);
  client = connect_private (test);
  key = exercise_owner (test, client, extended, name);
  if (extended) {
    g_autofree char *replacement = exercise_owner (test, client, FALSE, NULL);

    g_assert_false (g_str_equal (replacement, key));
  }
  g_assert_true (g_dbus_connection_close_sync (client, NULL, NULL));
  g_clear_object (&client);
  g_test_dbus_down (test);
  return g_steal_pointer (&key);
}

static void
test_epoch (void)
{
  g_autofree char *first_owner = NULL, *next_owner = NULL;
  g_autofree char *current = exercise_bus (TRUE, &first_owner);
  g_autofree char *replacement = exercise_bus (FALSE, &next_owner);

  /* The new daemon recycled the owner name. Its bus GUID must prevent
   * the original key from becoming a choice on that new bus. */
  g_assert_true (g_str_equal (first_owner, next_owner));
  g_assert_false (g_str_equal (current, replacement));
}

int
main (int argc, char **argv)
{
  g_test_init (&argc, &argv, NULL);
  g_test_add_func ("/authority/normal", test_normal);
  g_test_add_func ("/authority/malformed", test_malformed);
  g_test_add_func ("/authority/absent", test_absent);
  g_test_add_func ("/authority/schema", test_schema);
  if (!g_getenv ("TEST_OLD_SCHEMA"))
    g_test_add_func ("/authority/private-bus", test_epoch);
  return g_test_run ();
}
