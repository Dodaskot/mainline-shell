/* SPDX-License-Identifier: GPL-3.0-or-later */
#undef G_DISABLE_ASSERT
#include <gtk/gtk.h>
#include "dummy-call.h"

#define IFACE "org.a22x.AudioCheck"
#define MODEM "/org/freedesktop/ModemManager1/Modem/42"
#define CALL "/org/freedesktop/ModemManager1/Call/7"

static GDBusConnection *bus;
static GtkToggleButton *route;
static GtkToggleButton *speaker;
static GtkToggleButton *mute;
static GtkLabel *label;
static guint bt_count;
static guint speaker_count;
static guint mute_count;

static void
drain (void)
{
  gint64 deadline = g_get_monotonic_time () + 140 * G_TIME_SPAN_MILLISECOND;
  do {
    while (g_main_context_iteration (NULL, FALSE));
    g_usleep (1000);
  } while (g_get_monotonic_time () < deadline);
}

static char *
step (const char *action)
{
  g_autoptr (GVariant) value = NULL;
  g_autoptr (GError) error = NULL;
  char *owner;

  drain ();
  value = g_dbus_connection_call_sync (bus, IFACE, "/org/a22x/AudioCheck", IFACE,
                                       "Step", g_variant_new ("(s)", action),
                                       G_VARIANT_TYPE ("(suuu)"), G_DBUS_CALL_FLAGS_NO_AUTO_START,
                                       3000, NULL, &error);
  g_assert_no_error (error);
  g_variant_get (value, "(suuu)", &owner, &bt_count, &speaker_count, &mute_count);
  drain ();
  g_print ("STEP %s label=%s sensitive=%d,%d,%d counts=%u,%u,%u\n", action,
           gtk_label_get_text (label), gtk_widget_is_sensitive (GTK_WIDGET (route)),
           gtk_widget_is_sensitive (GTK_WIDGET (speaker)), gtk_widget_is_sensitive (GTK_WIDGET (mute)),
           bt_count, speaker_count, mute_count);
  return owner;
}

static void
click (GtkToggleButton *button)
{
  if (gtk_widget_is_sensitive (GTK_WIDGET (button)))
    gtk_toggle_button_set_active (button, !gtk_toggle_button_get_active (button));
}

static gdouble
test_duration (CuiCall *self)
{
  return 1.0;
}

static CuiDummyCall *
make_call (const char *owner)
{
  CuiDummyCall *call = cui_dummy_call_new ();

  /* The upstream dummy lacks an active timer. Only change that test class. */
  CUI_CALL_GET_IFACE (call)->get_active_time = test_duration;
  if (owner)
    g_object_set_data_full (G_OBJECT (call), "calls-a22x-audio",
                            g_variant_ref_sink (g_variant_new ("(soo)", owner, MODEM, CALL)),
                            (GDestroyNotify) g_variant_unref);
  cui_dummy_call_set_state (call, CUI_CALL_STATE_ACTIVE);
  return call;
}

int
main (int argc, char **argv)
{
  CuiCallDisplay *display;
  g_autoptr (GError) error = NULL;
  g_autofree char *owner = NULL;
  g_autoptr (CuiDummyCall) normal = NULL;
  g_autoptr (CuiDummyCall) call = NULL;
  g_autoptr (CuiDummyCall) replacement = NULL;
  const char *address = g_getenv ("DBUS_SYSTEM_BUS_ADDRESS");

  g_assert_nonnull (address);
  g_assert_true (g_str_has_prefix (address, "unix:path=/tmp/a22x-v5-bus-"));
  g_assert_cmpstr (address, ==, g_getenv ("DBUS_SESSION_BUS_ADDRESS"));
  bus = g_bus_get_sync (G_BUS_TYPE_SYSTEM, NULL, &error);
  g_assert_no_error (error);
  gtk_init ();
  cui_init (TRUE);
  display = cui_call_display_new (NULL);
  g_object_ref_sink (display);
#define CHILD(name) gtk_widget_get_template_child (GTK_WIDGET (display), CUI_TYPE_CALL_DISPLAY, name)
  route = GTK_TOGGLE_BUTTON (CHILD ("audio_route"));
  speaker = GTK_TOGGLE_BUTTON (CHILD ("speaker"));
  mute = GTK_TOGGLE_BUTTON (CHILD ("mute"));
  label = GTK_LABEL (CHILD ("audio_route_label"));
  g_assert_true (GTK_IS_TOGGLE_BUTTON (route));
  normal = make_call (NULL);
  cui_call_display_set_call (display, CUI_CALL (normal));
  owner = step ("generic");
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  call = make_call (owner);
  cui_call_display_set_call (display, CUI_CALL (call));
  g_free (step ("partial"));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (speaker)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  g_free (step ("no-bt"));
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (speaker)));
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  g_free (step ("ready"));
  g_free (step ("invalidated"));
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (speaker)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  g_free (step ("ready"));
  cui_dummy_call_set_state (call, CUI_CALL_STATE_HELD);
  g_free (step ("inspect"));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (speaker)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  cui_dummy_call_set_state (call, CUI_CALL_STATE_ACTIVE);
  g_free (step ("inspect"));
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  click (route);
  g_free (step ("inspect"));
  g_assert_cmpuint (bt_count, ==, 1);
  g_assert_false (gtk_toggle_button_get_active (route));
  g_free (step ("connected"));
  g_assert_true (gtk_toggle_button_get_active (route));
  g_free (step ("blocked"));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  click (route);
  g_free (step ("multiple"));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  click (route);
  g_free (step ("single"));
  g_assert_cmpuint (bt_count, ==, 1);
  click (speaker);
  click (mute);
  g_free (step ("inspect"));
  g_assert_cmpuint (speaker_count, ==, 1);
  g_assert_cmpuint (mute_count, ==, 1);
  g_free (step ("delay-mute"));
  click (mute);
  g_free (step ("inspect"));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  click (mute);
  g_free (step ("refuse-mute"));
  g_assert_cmpuint (mute_count, ==, 2);
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  g_assert_true (gtk_toggle_button_get_active (mute));
  g_free (step ("removed"));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (speaker)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  g_free (step ("single"));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (speaker)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  replacement = make_call (owner);
  cui_call_display_set_call (display, CUI_CALL (replacement));
  g_free (step ("inspect"));
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (speaker)));
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  g_free (step ("replace"));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  click (route);
  click (speaker);
  click (mute);
  g_free (step ("stale"));
  g_assert_cmpuint (bt_count, ==, 1);
  g_assert_cmpuint (speaker_count, ==, 1);
  g_assert_cmpuint (mute_count, ==, 2);
  cui_call_display_set_call (display, CUI_CALL (normal));
  g_free (step ("generic"));
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (speaker)));
  g_assert_true (gtk_widget_is_sensitive (GTK_WIDGET (mute)));
  g_assert_false (gtk_widget_is_sensitive (GTK_WIDGET (route)));
  click (speaker);
  click (mute);
  g_free (step ("check-relay"));
  g_assert_cmpuint (speaker_count, ==, 2);
  g_assert_cmpuint (mute_count, ==, 3);
  cui_call_display_set_call (display, NULL);
  g_object_unref (display);
  cui_uninit ();
  g_object_unref (bus);
  g_print ("PASS no stale route operations\n");
  return 0;
}
