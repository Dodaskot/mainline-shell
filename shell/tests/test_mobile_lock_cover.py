#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the shared locker cover in GTK against a private D-Bus."""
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
from private_bus import isolated_environ


def wait_for(predicate, seconds=4, *, details=None):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        while GLib.MainContext.default().pending():
            GLib.MainContext.default().iteration(False)
        if predicate():
            return
        time.sleep(.01)
    suffix = f" ({details()})" if details else ""
    raise AssertionError(f"GTK lock fixture did not reach the expected state{suffix}")


def find(widget, name):
    if widget.get_name() == name:
        return widget
    if isinstance(widget, Gtk.Container):
        for child in widget.get_children():
            match = find(child, name)
            if match:
                return match
    return None


def check_failure_label(builder, expected):
    warning = builder.get_object("warning-label")
    error = builder.get_object("error-label")
    assert not error.get_visible() and not warning.get_visible()
    error.set_text("Login failed")  # The generic text set when gtklock rejects authentication.
    assert error.get_visible() and error.get_text() == expected, (error.get_text(), expected)
    assert error.get_accessible().get_name() == expected
    error.set_text("PAM diagnostic fixture")
    assert error.get_visible() and error.get_text() == "PAM diagnostic fixture"
    error.set_text("")
    assert not error.get_visible()
    warning.set_text("Login failed")
    assert warning.get_text() == "Login failed"
    warning.set_text("Caps Lock is on")
    assert warning.get_visible() and warning.get_text() == "Caps Lock is on"
    warning.set_text("")
    assert not warning.get_visible()


def exercise(module, expect_status, desktop=False, ukrainian=False, size=None, daylight=False):
    layout = Path(__file__).resolve().parents[1] / "session/lock.ui"
    builder = Gtk.Builder.new_from_file(str(layout))
    window = Gtk.Window()
    width, height = size or ((2560, 1440) if desktop else (540, 960))
    window.set_default_size(width, height)
    window.add(builder.get_object("window-box"))
    entry = builder.get_object("input-field")
    clock = builder.get_object("clock-label")
    clock.set_text("12:34")
    builder.get_object("date-label").set_text("Friday, 4 December")
    ctypes.CDLL(str(module)).on_window_create(None, None)
    window.show_all()

    cover = find(window, "desktop-lock-cover" if desktop else "mobile-lock-cover")
    assert cover.get_mapped() and not entry.get_mapped() and not entry.get_can_focus()
    large = find(window, "mobile-lock-clock")
    mini = find(window, "mobile-lock-mini-clock")
    assert large.get_text() == "12:34" and not mini.get_visible()
    date = find(window, "mobile-lock-date").get_text()
    assert str(GLib.DateTime.new_now_local().get_day_of_month()) in date
    assert any("А" <= letter <= "я" for letter in date) == ukrainian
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
    button = find(window, "mobile-lock-open")
    if desktop:
        prompt = "Введіть пароль" if ukrainian else "Enter password"
        assert button.get_accessible().get_name() == prompt
        submitted = []
        entry.connect("activate", lambda *_: submitted.append(True))
        enter = Gdk.Event.new(Gdk.EventType.KEY_PRESS)
        enter.keyval = Gdk.KEY_Return
        assert window.emit("key-press-event", enter)
        assert not submitted and not entry.get_text()
    else:
        button.clicked()
    wait_for(entry.get_mapped)
    assert entry.get_can_focus() and mini.get_visible() and not cover.get_mapped()
    check_failure_label(builder, "Не вдалося увійти" if ukrainian else "Login failed")
    entry.set_text("fixture")
    assert not entry.get_visibility()
    event = Gdk.Event.new(Gdk.EventType.KEY_PRESS)
    event.keyval = Gdk.KEY_Escape
    assert window.emit("key-press-event", event)
    assert not entry.get_text() and cover.get_mapped() and not mini.get_visible()
    if desktop:
        button.clicked()
        wait_for(entry.get_mapped)
        assert not submitted and not entry.get_text()
    if daylight:
        grid = builder.get_object("body-grid")
        unlock = builder.get_object("unlock-button")
        keyboard = find(window, "keyboard-toggle")
        account = find(window, "desktop-lock-account")
        heading = find(window, "desktop-lock-auth-clock")
        calendar = find(window, "desktop-lock-auth-date")
        wait_for(lambda: entry.get_allocated_height() >= 40 and heading.get_mapped())
        assert window.get_style_context().has_class("mainline-daylight-lock")
        assert grid.get_style_context().has_class("desktop-lock-card")
        assert account is not None and account.get_children()[1].get_text() == GLib.get_user_name()
        assert heading.get_text() == "12:35" and calendar.get_text() == date
        assert grid.get_child_at(0, 5) == unlock and grid.get_child_at(1, 5) == keyboard
        assert entry.get_placeholder_text() == ("Пароль" if ukrainian else "Password")
        assert entry.is_focus() and keyboard.get_can_focus()
        measurements = [widget.get_allocated_height() for widget in (entry, unlock, keyboard)]
        assert all(abs(length - 40) <= 1 for length in measurements), (size, measurements)
        assert grid.get_allocated_width() <= 420, grid.get_allocated_width()
        keyboard.set_active(True)
        assert grid.get_child_at(0, 6).get_reveal_child()
        keyboard.set_active(False)
    if expect_status:
        wait_for(lambda: not wifi.get_visible() and not battery.get_visible(), seconds=10)
        assert bt.get_visible() and bt.get_icon_name().icon_name == "bluetooth-disabled-symbolic"
    window.destroy()


def exercise_pin_pad(window, builder, entry, toggle, ukrainian):
    """Recovery's digit pad: keys type into the masked entry, Cancel becomes Delete, Keyboard swaps in the keys."""
    pad = find(window, "lock-pin-pad")
    side = find(window, "lock-pin-side")
    cancel, title = ("Скасувати", "Введіть пароль") if ukrainian else ("Cancel", "Enter password")
    assert pad.get_mapped() and not toggle.get_visible()
    assert find(window, "mobile-lock-title").get_text() == title
    assert side.get_label() == cancel and side.get_accessible().get_name() == cancel
    assert find(window, "lock-pin-keyboard").get_accessible().get_name() == toggle.get_label()
    assert find(window, "mobile-lock-back").get_accessible().get_name() == ("Назад" if ukrainian else "Back")
    keys = {child.get_label(): child for child in pad.get_children() if child.get_label()}
    assert set("0123456789") <= set(keys)
    unlock = builder.get_object("unlock-button")
    assert not unlock.get_style_context().has_class("ready")
    for digit in "205":
        keys[digit].clicked()
    assert entry.get_text() == "205" and not entry.get_visibility() and entry.is_focus()
    assert unlock.get_style_context().has_class("ready")
    assert side.get_label() == "⌫" and side.get_accessible().get_name() == "Backspace"
    side.clicked()
    assert entry.get_text() == "20"
    entry.set_text("")
    assert side.get_label() == cancel and not unlock.get_style_context().has_class("ready")
    find(window, "lock-pin-keyboard").clicked()
    wait_for(lambda: toggle.get_active() and toggle.get_visible() and not pad.get_visible())
    assert toggle.get_label() == "123"
    toggle.set_active(False)
    wait_for(lambda: pad.get_visible() and not toggle.get_visible())
    assert toggle.get_label() == ("Клавіатура" if ukrainian else "Keyboard")


def exercise_mobile_keyboard_rotation(module, ukrainian):
    layout = Path(__file__).resolve().parents[1] / "session/lock.ui"
    builder = Gtk.Builder.new_from_file(str(layout))
    window = Gtk.Window()
    window.set_default_size(320, 640)
    window.add(builder.get_object("window-box"))
    ctypes.CDLL(str(module)).on_window_create(None, None)
    window.show_all()

    entry = builder.get_object("input-field")
    unlock = builder.get_object("unlock-button")
    scroll = builder.get_object("lock-scroll")
    toggle = find(window, "keyboard-toggle")
    panel = find(window, "mobile-lock-keyboard")
    assert panel.get_parent() == scroll.get_parent()
    assert toggle.get_label() == ("Клавіатура" if ukrainian else "Keyboard")
    find(window, "mobile-lock-open").clicked()
    wait_for(entry.get_mapped)
    assert entry.is_focus() and not entry.get_visibility()
    exercise_pin_pad(window, builder, entry, toggle, ukrainian)

    submitted = []
    entry.connect("activate", lambda *_: submitted.append(True))
    toggle.set_active(True)
    wait_for(panel.get_child_revealed)
    actions = find(window, "lock-key-actions")
    enter = next(action for action in actions.get_children() if action.get_label() == "↵")
    enter.clicked()
    assert submitted == [True]
    entry.set_text("fixtureЖ")
    entry.select_region(2, 5)

    def fully_visible(widget):
        position = widget.translate_coordinates(scroll, 0, 0)
        height = widget.get_allocated_height()
        # Touch targets: the pills are 48 px; Recovery's password field is taller, never shorter.
        size_ok = height >= 48 if widget is entry else height == 48
        return position and size_ok and 0 <= position[1] <= scroll.get_allocated_height() - height

    def geometry_details():
        controls = "; ".join(f"{widget.get_name()}={widget.translate_coordinates(scroll, 0, 0)} "
                             f"{widget.get_allocated_width()}×{widget.get_allocated_height()}"
                             for widget in (entry, unlock, toggle))
        scroll_height = scroll.get_allocated_height()
        scroll_offset = scroll.get_vadjustment().get_value()
        return (f"requested={width}×{height}, allocated={window.get_size()}, scale={window.get_scale_factor()}, "
                f"language={'uk' if ukrainian else 'en'}, module={module.name}, "
                f"viewport={scroll_height}, scroll={scroll_offset}, keypad={panel.get_allocated_height()}, {controls}, "
                f"classes={window.get_style_context().list_classes()}, min={window.get_preferred_height()}")

    for width, height in ((320, 640), (640, 320), (320, 640)):
        # A session-lock surface always takes the output's size. This decorated test window keeps a
        # size forced by the previous orientation's minimum, so ask again, as each configure would.
        def rotated():
            if window.get_size() != (width, height):
                window.resize(width, height)
                return False
            return all(fully_visible(widget) for widget in (entry, unlock, toggle))
        wait_for(rotated, details=geometry_details)
        assert entry.get_text() == "fixtureЖ" and entry.get_selection_bounds() == (2, 5)
        assert toggle.get_active() and entry.is_focus() and not entry.get_visibility()

    escape = Gdk.Event.new(Gdk.EventType.KEY_PRESS)
    escape.keyval = Gdk.KEY_Escape
    assert window.emit("key-press-event", escape)
    assert not entry.get_text() and not toggle.get_active() and not panel.get_reveal_child()
    window.destroy()


if __name__ == "__main__":
    if sys.argv[1:2] != ["--private"]:
        with tempfile.TemporaryDirectory(prefix="mainline-lock-status-") as runtime:
            # GTK draws on a private headless compositor from the same stage, never on the
            # display of the session the test was started from.
            env = dict(isolated_environ(), XDG_RUNTIME_DIR=runtime, GIO_USE_VFS="local",
                       WLR_BACKENDS="headless", WLR_HEADLESS_OUTPUTS="1", WLR_RENDERER="pixman")
            compositor = Path(sys.argv[1]).resolve().parent / "mainline-compositor"
            with open(Path(runtime) / "compositor.log", "wb") as log:
                server = subprocess.Popen([compositor, "--headless-test"], env=env, stdout=log,
                                          stderr=subprocess.STDOUT)
            try:
                socket = None
                for _ in range(100):
                    socket = next((p.name for p in Path(runtime).glob("wayland-*") if p.is_socket()), None)
                    if socket or server.poll() is not None:
                        break
                    time.sleep(.1)
                if not socket:
                    sys.exit(f"private compositor did not start: {(Path(runtime) / 'compositor.log').read_text()}")
                env.update(WAYLAND_DISPLAY=socket, GDK_BACKEND="wayland")
                for key in ("WLR_BACKENDS", "WLR_HEADLESS_OUTPUTS", "WLR_RENDERER"):
                    env.pop(key)
                code = subprocess.call(["dbus-run-session", "--", sys.executable, "-B", __file__,
                                        "--private", *sys.argv[1:]], env=env)
            finally:
                server.terminate()
                server.wait(timeout=10)
            sys.exit(code)
    os.environ.update(MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_SESSION_PROFILE="mobile",
                      MAINLINE_SHELL_ANDROID_PREVIEW="0", MAINLINE_SHELL_LOCK_LANGUAGE="0",
                      MAINLINE_SHELL_LOCK_REDUCED_MOTION="1",
                      DBUS_SYSTEM_BUS_ADDRESS=os.environ["DBUS_SESSION_BUS_ADDRESS"])
    providers = register_providers()
    for i, argument in enumerate(sys.argv[2:]):
        exercise(Path(argument).resolve(), expect_status=i == 0)
    os.environ.update(MAINLINE_SHELL_LOCK_LANGUAGE="1")
    for argument in sys.argv[2:]:
        exercise(Path(argument).resolve(), expect_status=False, ukrainian=True)
    os.environ.pop("MAINLINE_SHELL_SESSION_PROFILE")
    os.environ["MAINLINE_SHELL_DESKTOP"] = "1"
    for language in ("0", "1"):
        os.environ["MAINLINE_SHELL_LOCK_LANGUAGE"] = language
        for argument in sys.argv[2:]:
            exercise(Path(argument).resolve(), expect_status=False, desktop=True, ukrainian=language == "1")
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from locker import gtk_lock_css
    css = Gtk.CssProvider()
    daylight_colors = ("f7f4fd", "fefdff", "1c1c2e", "4a41e4", "ffffff")
    css.load_from_data(gtk_lock_css(daylight_colors, daylight=True).encode())
    Gtk.StyleContext.add_provider_for_screen(Gdk.Screen.get_default(), css, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
    os.environ["MAINLINE_SHELL_DAYLIGHT_LOCK"] = "1"
    for language in ("0", "1"):
        os.environ["MAINLINE_SHELL_LOCK_LANGUAGE"] = language
        for argument in sys.argv[2:]:
            for size in ((2560, 1440), (1080, 1920), (720, 480)):
                exercise(Path(argument).resolve(), expect_status=False, desktop=True, size=size,
                         daylight=True, ukrainian=language == "1")
    os.environ.pop("MAINLINE_SHELL_DESKTOP")
    os.environ["MAINLINE_SHELL_SESSION_PROFILE"] = "mobile"
    css.load_from_data(gtk_lock_css(daylight_colors, daylight=True, mobile=True).encode())
    for language in ("0", "1"):
        os.environ["MAINLINE_SHELL_LOCK_LANGUAGE"] = language
        for argument in sys.argv[2:]:
            exercise_mobile_keyboard_rotation(Path(argument).resolve(), ukrainian=language == "1")
    providers.close_sync()
    print("PASS desktop/mobile cover, Daylight geometry, rotated mobile keypad, masked entry, and locker errors (EN/UA)")
