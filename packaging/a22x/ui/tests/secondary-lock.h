/* SPDX-License-Identifier: GPL-3.0-or-later
 * Replay1 does not expose PIN2 states. Exercise the client by setting
 * UnlockRequired on its two local synthetic proxies before discovery.
 * This changes neither the D-Bus service nor any SIM state. */
#pragma once
#include <gio/gio.h>
#include <string.h>

static int seen_locks;
static char test_locks[3];

static gboolean
test_secondary_lock (GSignalInvocationHint *hint,
                     guint                  n_values,
                     const GValue          *values,
                     gpointer               unused)
{
  GDBusObject *object = g_value_get_object (&values[1]);
  g_autoptr (GDBusInterface) iface =
    g_dbus_object_get_interface (object, "org.freedesktop.ModemManager1.Modem");
  g_autoptr (GVariant) model = NULL;
  GDBusProxy *modem;
  const char *label;
  guint index;

  if (!G_IS_DBUS_PROXY (iface))
    return TRUE;
  modem = G_DBUS_PROXY (iface);
  model = g_dbus_proxy_get_cached_property (modem, "Model");
  g_assert_nonnull (model);
  label = g_variant_get_string (model, NULL);
  g_assert_true (g_str_equal (label, "Line 1") || g_str_equal (label, "Line 2"));
  index = g_str_equal (label, "Line 1") ? 0 : 1;
  g_dbus_proxy_set_cached_property (modem, "UnlockRequired",
                                    g_variant_new_uint32 (test_locks[index] - '0'));
  g_atomic_int_or (&seen_locks, 1 << index);
  return TRUE;
}

static void
test_lock_init (void)
{
  const char *input = g_getenv ("A22X_UI_SYNTHETIC_LOCKS");

  if (input) {
    gpointer iface = g_type_default_interface_ref (G_TYPE_DBUS_OBJECT_MANAGER);
    guint id = g_signal_lookup ("object-added", G_TYPE_DBUS_OBJECT_MANAGER);

    g_assert_true (g_str_has_prefix (g_getenv ("DBUS_SYSTEM_BUS_ADDRESS"),
                                     "unix:path=/tmp/a22x-v5-bus-"));
    g_assert_cmpuint (strlen (input), ==, 2);
    g_assert_cmpuint (strspn (input, "12345"), ==, 2);
    g_strlcpy (test_locks, input, sizeof test_locks);
    g_signal_add_emission_hook (id, 0, test_secondary_lock, NULL, NULL);
    g_type_default_interface_unref (iface);
  }
}

static void
test_lock_done (void)
{
  if (*test_locks)
    g_assert_cmpint (g_atomic_int_get (&seen_locks), ==, 3);
}
