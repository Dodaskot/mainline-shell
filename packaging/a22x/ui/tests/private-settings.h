/* SPDX-License-Identifier: GPL-3.0-or-later
 * Explicitly scope the optional file-backed test to a marked temporary home. */
#pragma once
#include <gio/gio.h>

static gboolean
private_settings (void)
{
  const char *home = g_getenv ("HOME");
  const char *backend = g_getenv ("GSETTINGS_BACKEND");
  g_autofree char *config = NULL;
  g_autofree char *marker = NULL;

  if (g_strcmp0 (backend, "memory") == 0)
    return TRUE;
  if (!home || !g_path_is_absolute (home) || g_strcmp0 (backend, "keyfile") ||
      g_strcmp0 (home, g_getenv ("XDG_RUNTIME_DIR")))
    return FALSE;
  config = g_build_filename (home, "config", NULL);
  marker = g_build_filename (home, ".private-subscriptions", NULL);
  return g_strcmp0 (config, g_get_user_config_dir ()) == 0 &&
         g_file_test (marker, G_FILE_TEST_IS_REGULAR);
}
