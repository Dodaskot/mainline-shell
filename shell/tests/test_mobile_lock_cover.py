#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Use a GTK window and a private synthetic D-Bus to exercise the mobile locker module."""
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import gi
gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, GLib, Gtk
from test_greeter_status import register_providers


def wait_for(predicate, seconds=4):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        while GLib.MainContext.default().pending():
            GLib.MainContext.default().iteration(False)
        if predicate():
            return
        time.sleep(.01)
    raise AssertionError("GTK lock fixture did not reach the expected state")


def find(widget, name):
    if widget.get_name() == name:
        return widget
    if isinstance(widget, Gtk.Container):
        for child in widget.get_children():
            match = find(child, name)
            if match:
                return match
    return None


def exercise(module, expect_status):
    layout = Path(__file__).resolve().parents[1] / "session/lock.ui"
    builder = Gtk.Builder.new_from_file(str(layout))
    window = Gtk.Window()
    window.set_default_size(540, 960)
    window.add(builder.get_object("window-box"))
    entry = builder.get_object("input-field")
    clock = builder.get_object("clock-label")
    clock.set_text("12:34")
    builder.get_object("date-label").set_text("Friday, 4 December")
    ctypes.CDLL(str(module)).on_window_create(None, None)
    window.show_all()

    cover = find(window, "mobile-lock-cover")
    assert cover.get_mapped() and not entry.get_mapped() and not entry.get_can_focus()
    large = find(window, "mobile-lock-clock")
    mini = find(window, "mobile-lock-mini-clock")
    assert large.get_text() == "12:34" and not mini.get_visible()
    clock.set_text("12:35")
    assert large.get_text() == "12:35"
    wifi = find(window, "mobile-lock-wifi")
    bt = find(window, "mobile-lock-bluetooth")
    battery = find(window, "mobile-lock-battery")
    assert not wifi.get_visible() and not bt.get_visible() and not battery.get_visible()
    if expect_status:
        wait_for(lambda: wifi.get_visible() and bt.get_visible() and battery.get_visible())
        assert wifi.get_icon_name().icon_name == "network-wireless-signal-excellent-symbolic"
        assert bt.get_icon_name().icon_name == "bluetooth-active-symbolic"
        assert battery.get_children()[1].get_text() == "73%"
        assert find(window, "mobile-lock-battery-icon").get_icon_name().icon_name == "battery-level-70-charging-symbolic"
    find(window, "mobile-lock-open").clicked()
    wait_for(entry.get_mapped)
    assert entry.get_can_focus() and mini.get_visible() and not cover.get_mapped()
    entry.set_text("fixture")
    assert not entry.get_visibility()
    event = Gdk.Event.new(Gdk.EventType.KEY_PRESS)
    event.keyval = Gdk.KEY_Escape
    assert window.emit("key-press-event", event)
    assert not entry.get_text() and cover.get_mapped() and not mini.get_visible()
    if expect_status:
        wait_for(lambda: not wifi.get_visible() and not battery.get_visible(), seconds=10)
        assert bt.get_visible() and bt.get_icon_name().icon_name == "bluetooth-disabled-symbolic"
    window.destroy()


if __name__ == "__main__":
    if sys.argv[1:2] != ["--private"]:
        with tempfile.TemporaryDirectory(prefix="mainline-lock-status-") as runtime:
            sys.exit(subprocess.call(["dbus-run-session", "--", sys.executable, "-B", __file__,
                                      "--private", *sys.argv[1:]],
                                     env=dict(os.environ, XDG_RUNTIME_DIR=runtime, GIO_USE_VFS="local")))
    os.environ.update(MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_SESSION_PROFILE="mobile",
                      MAINLINE_SHELL_ANDROID_PREVIEW="0", MAINLINE_SHELL_LOCK_LANGUAGE="0",
                      DBUS_SYSTEM_BUS_ADDRESS=os.environ["DBUS_SESSION_BUS_ADDRESS"])
    providers = register_providers()
    for i, argument in enumerate(sys.argv[2:]):
        exercise(Path(argument).resolve(), expect_status=i == 0)
    providers.close_sync()
    print("GTK mobile lock cover, real status bindings on synthetic D-Bus, clock and PAM-entry presentation passed")
