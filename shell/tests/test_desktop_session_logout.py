#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Open Settings in a private native Desktop and exercise logout confirmation."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


OUTPUT = "HEADLESS-1"
SETTINGS_APP = "org.dodaskot.MainlineShell.Settings"
UKRAINIAN = {
    "Settings": "Налаштування",
    "System and session": "Система й сеанс",
    "Power": "Живлення",
    "Log out": "Вийти із сеансу",
    "Power action": "Дія живлення",
    "Log out of this session?": "Вийти із цього сеансу?",
    "Save your work in open applications before continuing.":
        "Перш ніж продовжити, збережіть роботу у відкритих програмах.",
    "Cancel": "Скасувати",
    "Confirm": "Підтвердити",
}


def exercise(stage, out, language, expect_disabled):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    prefs = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    prefs.parent.mkdir(parents=True)
    prefs.write_text(json.dumps({"language": int(language == "uk"), "theme": "graphite", "animation": "off"}))
    env = dict(os.environ, PATH=f"{stage / 'bin'}:{os.environ['PATH']}",
               XDG_CURRENT_DESKTOP="Mainline", XDG_SESSION_DESKTOP="mainline-shell",
               XDG_SESSION_TYPE="wayland", LC_ALL="C.UTF-8", LANGUAGE=language, GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
               WLR_RENDERER="pixman", WLR_HEADLESS_OUTPUTS="1", WLR_LIBINPUT_NO_DEVICES="1",
               MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_SESSION="1", MAINLINE_SHELL_NESTED="0",
               MAINLINE_SHELL_GPU="0")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    env.pop("MAINLINE_SHELL_HELPER", None)
    assert "SWAYSOCK" not in env and "WAYLAND_DISPLAY" not in env, "Expected a private runtime"

    def localized(text):
        return UKRAINIAN[text] if language == "uk" else text

    def run(*cmd):
        return subprocess.check_output(cmd, env=env, timeout=5)

    def state():
        return json.loads(run(lib / "mainline-desktop-control", "state"))

    def settings_window():
        return next((row for row in state()["windows"] if row["app"] == SETTINGS_APP), None)

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test", "--",
                                                  lib / "native-session-start"], env, out / "compositor.log"))
        socket = wait_for(lambda: next((path for path in runtime.glob("wayland-*") if path.is_socket()), None),
                          "private Mainline Wayland display", compositor)
        env["WAYLAND_DISPLAY"] = socket.name
        run("wlr-randr", "--output", OUTPUT, "--custom-mode", "1280x900@60Hz")
        settings = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "settings"],
                                                env, out / "settings.log"))
        window = wait_for(settings_window, "native Desktop Settings window", settings)
        Atspi.init()
        desktop = Atspi.get_desktop(0)

        def named(parent, name, role):
            try:
                parent.clear_cache()
                for index in range(parent.get_child_count()):
                    child = parent.get_child_at_index(index)
                    if child and child.get_name() == name and child.get_role() == role:
                        return child
            except GLib.Error:
                pass
            return None

        def page(title):
            while GLib.MainContext.default().iteration(False):
                pass
            app = named(desktop, "Mainline Shell", Atspi.Role.APPLICATION)
            return app and named(app, localized(title), Atspi.Role.FRAME)

        def button(title, label, enabled=False):
            frame = page(title)
            node = frame and named(frame, localized(label), Atspi.Role.PUSH_BUTTON)
            if node and (not enabled or node.get_state_set().contains(Atspi.StateType.SENSITIVE)):
                return node
            return None

        def click(title, label):
            route = f"{localized(title)} → {localized(label)}"
            node = wait_for(lambda: button(title, label, enabled=True), f"enabled {route}", settings, timeout=6)
            assert node.do_action(0), label

        def capture(tag, previous=None):
            sampled = None

            def settled_frame():
                nonlocal sampled
                frame = run("grim", "-o", OUTPUT, "-")
                settled = frame != previous and frame == sampled
                sampled = frame
                return frame if settled else None

            image = wait_for(settled_frame, f"settled {tag}", compositor, timeout=4)
            (out / (tag + ".png")).write_bytes(image)
            return image

        wait_for(lambda: page("Settings"), "Settings", settings)
        initial = capture("01-settings")
        click("Settings", "System and session")
        wait_for(lambda: page("System and session"), "System and session", settings)
        session_page = capture("02-system-session", initial)
        click("System and session", "Power")
        wait_for(lambda: page("Power"), localized("Power"), settings)
        power_page = capture("03-power", session_page)
        evidence = {"compositor_pid": compositor.pid, "settings_window_id": window["id"],
                    "output": OUTPUT, "sway_socket": False, "language": language,
                    "legacy_disabled_expected": expect_disabled}
        (out / "before-logout.json").write_text(json.dumps(evidence, indent=2) + "\n")

        def capture_confirmation(tag, previous):
            frame = wait_for(lambda: page("Power action"), localized("Power action"), settings)
            image = capture(tag, previous)
            frame.clear_cache()
            description = frame.get_description()
            expected = "\n".join(localized(text) for text in (
                "Log out of this session?", "Save your work in open applications before continuing.",
            ))
            assert description == expected, (description, expected)
            evidence["confirmation_description"] = description.splitlines()
            return image

        if expect_disabled:
            logout = wait_for(lambda: button("Power", "Log out"), localized("Log out"), settings)
            assert not logout.get_state_set().contains(Atspi.StateType.SENSITIVE)
            dispatched = logout.do_action(0)
            # AT-SPI may acknowledge dispatch to a disabled control. The
            # application must keep its Power page and private session alive.
            deadline = time.monotonic() + 1
            while time.monotonic() < deadline:
                assert page("Power") and button("Power", "Log out", enabled=True) is None
                assert compositor.poll() is None and socket.is_socket()
                time.sleep(.08)
            assert settings_window()["id"] == window["id"]
            capture("04-disabled-activation")
            evidence.update(logout_enabled=False, accessibility_dispatch=dispatched,
                            compositor_after_attempt="running")
        else:
            click("Power", "Log out")
            first_confirmation = capture_confirmation("04-logout-confirmation", power_page)
            assert compositor.poll() is None and socket.is_socket()
            click("Power action", "Cancel")
            wait_for(lambda: page("Power"), "Power after cancellation", settings)
            canceled = capture("05-logout-canceled", first_confirmation)
            assert compositor.poll() is None and socket.is_socket()
            assert settings_window()["id"] == window["id"]
            click("Power", "Log out")
            capture_confirmation("06-logout-reopened", canceled)
            assert compositor.poll() is None and socket.is_socket()
            click("Power action", "Confirm")
            assert compositor.wait(timeout=10) == 0, compositor.returncode
            assert not socket.exists(), socket
            evidence.update(logout_enabled=True, compositor_after_cancel="running",
                            settings_window_retained=True, compositor_exit_status=0, socket_removed=True)

        (out / "result.json").write_text(json.dumps(evidence, ensure_ascii=False, indent=2) + "\n")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True, help="Extracted or staged usr directory.")
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--language", choices=("en", "uk"), default="en")
    parser.add_argument("--expect-disabled", action="store_true", help="Run the legacy negative control.")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    (args.artifacts / "result.json").unlink(missing_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.language, args.expect_disabled)
