/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <gio/gio.h>
#include <string.h>

static GVariant *
owner (GDBusConnection *bus,
       const char      *name)
{
  return g_dbus_connection_call_sync (bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                                      "org.freedesktop.DBus", "GetNameOwner",
                                      g_variant_new ("(s)", name), G_VARIANT_TYPE ("(s)"),
                                      G_DBUS_CALL_FLAGS_NO_AUTO_START, 1000, NULL, NULL);
}

static gboolean
private_replay (void)
{
  const char *address = g_getenv ("DBUS_SYSTEM_BUS_ADDRESS");
  g_autoptr (GDBusConnection) bus = NULL;
  g_autoptr (GVariant) replay = NULL;
  g_autoptr (GVariant) mm = NULL;

  if (!address || !g_str_has_prefix (address, "unix:path=/tmp/a22x-v5-bus-") ||
      !g_str_has_suffix (address, "/bus") || strpbrk (address, ";,%") ||
      g_strcmp0 (address, g_getenv ("DBUS_SESSION_BUS_ADDRESS")) != 0)
    return FALSE;
  bus = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, NULL);
  if (!bus)
    return FALSE;
  replay = owner (bus, "org.a22x.Replay1");
  mm = owner (bus, "org.freedesktop.ModemManager1");
  return replay && mm && g_variant_equal (replay, mm);
}
