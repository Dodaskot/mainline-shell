#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Find the focused window's accessible actions through native launcher search."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess
import tempfile
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


OUTPUTS = ("HEADLESS-2", "HEADLESS-1")
TITLES = ("Audit Local Terminal", "Audit Other Terminal")


def exercise(stage, out, ukrainian):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    out.mkdir(parents=True, exist_ok=True)
    if ukrainian:
        invoking, adjacent = reversed(OUTPUTS)
        query = "Дії з вікном"
        result_name = f"Дії з вікном «{TITLES[0]}»"
        minimize = f"Згорнути «{TITLES[0]}»"
    else:
        invoking, adjacent = OUTPUTS
        query = "Window actions"
        result_name = f"Window actions for {TITLES[0]}"
        minimize = f"Minimize {TITLES[0]}"
    lib = stage / "lib/mainline-shell"
    root = Atspi.get_desktop(0)

    def find(node, condition):
        if node is None:
            return None
        try:
            node.clear_cache()
            if node.get_state_set().contains(Atspi.StateType.SHOWING) and condition(node):
                return node
            for i in range(node.get_child_count()):
                if match := find(node.get_child_at_index(i), condition):
                    return match
        except GLib.Error:
            pass
        return None

    def chrome_item(condition, output=invoking):
        while GLib.MainContext.default().iteration(False):
            pass
        for i in range(root.get_child_count()):
            app = root.get_child_at_index(i)
            if app and app.get_name() == f"Mainline Shell panel — {output}":
                return find(app, condition)
        return None

    def named(name, state=None):
        return chrome_item(lambda node: node.get_name() == name and
                           (state is None or node.get_state_set().contains(state)))

    def matching_result(name):
        # The native search keeps keyboard focus in the editable entry. Enter
        # must launch the first matching card, verified below against the live
        # target window and its neighbor on the other output.
        return chrome_item(lambda node: node.get_name() == name and
                           node.get_role() == Atspi.Role.LIST_ITEM and
                           node.get_state_set().contains(Atspi.StateType.SELECTED)) is not None

    with tempfile.TemporaryDirectory(prefix="launcher-window-", dir=os.environ["XDG_RUNTIME_DIR"]) as private, ExitStack() as stack:
        runtime = Path(private)
        config = runtime / "config/mainline-shell"
        config.mkdir(parents=True, mode=0o700)
        (config / "settings.json").write_text(json.dumps({"language": int(ukrainian), "theme": "graphite", "animation": 5}))
        # A minute rollover must not change a screenshot of an otherwise idle monitor.
        (config / "desktop.json").write_text(json.dumps({"panel_defaults": {"left": [], "hidden": ["clock"]}}))
        data = runtime / "data"
        applications = data / "applications"
        applications.mkdir(parents=True)
        env = dict(os.environ, XDG_RUNTIME_DIR=private, XDG_CONFIG_HOME=str(config.parent), XDG_DATA_HOME=str(data), GDK_BACKEND="wayland",
                   MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
                   MAINLINE_SHELL_SESSION="1", WLR_HEADLESS_OUTPUTS="2", GTK_USE_PORTAL="0", LC_ALL="C.UTF-8",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
        env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                 env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                       if path.is_socket()), None), "private Wayland", compositor)

        def run(*request):
            return subprocess.check_output(request, env=env, timeout=4)

        def windows():
            return json.loads(run(lib / "mainline-desktop-control", "state"))["windows"]

        def window(title):
            return next((row for row in windows() if row["title"] == title), None)

        run("wlr-randr", "--output", OUTPUTS[0], "--custom-mode", "1280x720@60Hz", "--pos", "0,0",
            "--output", OUTPUTS[1], "--custom-mode", "1280x720@60Hz", "--pos", "1280,0")
        chrome_log = out / "chrome.log"
        # A stale built-in result should leave evidence without opening another app.
        attempted_app = runtime / "unexpected-app"
        fixture_bin = runtime / "bin"
        fixture_bin.mkdir()
        launcher = fixture_bin / "mainline-shell"
        launcher.write_text('#!/bin/sh\nprintf "%s\\n" "$*" > "$MAINLINE_QA_UNEXPECTED_APP"\n')
        launcher.chmod(0o700)
        chrome_env = dict(env, WAYLAND_DEBUG="client", PATH=f"{fixture_bin}:{env['PATH']}",
                          MAINLINE_QA_UNEXPECTED_APP=str(attempted_app))
        chrome = stack.enter_context(process([lib / "native-session-start"], chrome_env, chrome_log))
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        markers = [runtime / "input-local", runtime / "input-other"]
        decoration = "client" if ukrainian else "server"
        local_trace = out / "input-local.log"
        for title, output, marker in zip(TITLES, (invoking, adjacent), markers):
            preferred = decoration if title == TITLES[0] else "server"
            foot = stack.enter_context(process([
                "foot", "-a", "qa.launcher.actions", "-T", title, "-o", f"csd.preferred={preferred}", "sh", "-c",
                'stty -icanon -echo min 1; exec cat > "$1"', "qa", marker],
                dict(env, WAYLAND_DEBUG="client"), out / (marker.name + ".log")))
            opened = wait_for(lambda: window(title), title, foot)
            run(lib / "mainline-desktop-control", "window", str(opened["id"]), "move", output)
            wait_for(marker.exists, title + " PTY", foot)
        local, other = (window(title) for title in TITLES)
        assert local["output"] == invoking and other["output"] == adjacent
        run(lib / "mainline-desktop-control", "window", str(local["id"]), "focus")
        pointer.send(f"move {1280 * OUTPUTS.index(adjacent) + 60} 240 2560 720")

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def capture(output, name):
            png = out / (name + ".png")
            run("grim", "-o", output, png)
            with Image.open(png) as source:
                return source.convert("RGB")

        def action_failure_evidence():
            state = json.dumps(windows(), ensure_ascii=False)
            print(f"Windows at launcher action failure: {state}", flush=True)
            lines = chrome_log.read_text(errors="replace").splitlines()
            diagnostics = [line for line in lines if not line.startswith("[")]
            trace = [line for line in lines if line.startswith("[") and any(
                marker in line for marker in ("wl_keyboard#", "mainline-window-menu", "mainline-launcher"))]
            print("\n".join(diagnostics[-60:]), flush=True)
            print("\n".join(trace[-45:]), flush=True)
            capture(invoking, "failed-invoking-output")
            capture(adjacent, "failed-adjacent-output")

        def open_actions(*, immediate=False):
            key(57, 64)  # Super+Space
            search = wait_for(lambda: chrome_item(lambda node: node.get_state_set().contains(Atspi.StateType.FOCUSED)
                                                  and node.get_editable_text_iface() is not None), "launcher search", chrome)
            assert search.get_editable_text_iface().set_text_contents(query)
            if not immediate:
                wait_for(lambda: matching_result(result_name), "current query window card", chrome)
                assert not named(result_name.replace(TITLES[0], TITLES[1]))
                capture(invoking, "search-result")
                key(108)
                wait_for(lambda: named(result_name, Atspi.StateType.FOCUSED), "Down focuses the selected card", chrome)
            # The fast path sends Enter before another accessibility call or a capture.
            key(28)  # Enter activates the selected command.

            def window_menu():
                if attempted_app.exists() and (command := attempted_app.read_text().strip()):
                    raise RuntimeError(f"Launcher started an unexpected built-in app: {command}")
                return named(minimize)

            try:
                wait_for(window_menu, "visible named window action", chrome)
            except RuntimeError:
                action_failure_evidence()
                raise

        time.sleep(.45)
        mode = 1 if ukrainian else 2
        assert any(line.rstrip().endswith(f".configure({mode})") and "zxdg_toplevel_decoration_v1#" in line
                   for line in local_trace.read_text().splitlines())
        key(57, 64)
        search_name = "Пошук програм і дій" if ukrainian else "Search apps and actions"
        first, second = ("Файли", "Браузер") if ukrainian else ("Files", "Browser")
        wait_for(lambda: named(search_name, Atspi.StateType.FOCUSED), "new launcher entry", chrome)
        key(108)
        wait_for(lambda: named(first, Atspi.StateType.FOCUSED), "Down focuses the first result", chrome)
        key(106)
        wait_for(lambda: named(second, Atspi.StateType.FOCUSED) and matching_result(second),
                 "Right changes the selected and focused card", chrome)
        key(103)
        wait_for(lambda: named(search_name, Atspi.StateType.FOCUSED), "Up returns to the search entry", chrome)
        key(1)
        wait_for(lambda: not named(search_name), "closed launcher", chrome)

        # Install a harmless desktop entry after the coordinator and both renderers started.
        app_id, app_name = "org.example.MainlineProbe.desktop", "Isolated Mainline Probe"
        launched = runtime / "fixture-started"
        (applications / app_id).write_text(
            f"[Desktop Entry]\nType=Application\nName={app_name}\nExec=/usr/bin/touch {launched}\n")
        key(57, 64)
        entry = wait_for(lambda: named(search_name, Atspi.StateType.FOCUSED), "editable launcher", chrome)
        assert entry.get_editable_text_iface().set_text_contents(app_name)
        wait_for(lambda: matching_result(app_name), "live GIO application catalog", chrome)
        key(108)
        wait_for(lambda: named(app_name, Atspi.StateType.FOCUSED), "new application card focus", chrome)
        key(68, 1)
        pin_name = "Закріпити в доці" if ukrainian else "Pin to dock"
        pin = wait_for(lambda: named(pin_name), "application card context menu", chrome)
        assert pin.get_action_iface().do_action(0)
        profile = config / "desktop.json"
        wait_for(lambda: profile.exists() and app_id in json.loads(profile.read_text()).get("pins", []),
                 "persist application pin in the private profile", chrome)
        app = wait_for(lambda: named(app_name), "catalog after pinning", chrome)
        assert app.get_action_iface().do_action(0)
        wait_for(launched.exists, "GIO executed the selected desktop entry", chrome)
        wait_for(lambda: not named(search_name), "launcher closes after execution", chrome)
        # Pins are a shared profile. Sample after the neighboring output
        # has actually drawn the pin, then compare every pixel of that output.
        wait_for(lambda: chrome_item(lambda node: node.get_name() == app_name, adjacent),
                 "pinned entry painted on the neighboring dock", chrome)
        adjacent_before = capture(adjacent, "adjacent-before")
        open_actions()
        reported_focus = named(minimize, Atspi.StateType.FOCUSED) is not None
        capture(invoking, "window-actions")
        adjacent_after = capture(adjacent, "adjacent-after")
        assert ImageChops.difference(adjacent_before, adjacent_after).getbbox() is None
        key(108)  # Down moves from the initially focused Minimize to Maximize.
        key(28)
        try:
            wait_for(lambda: window(TITLES[0])["maximized"] and not named(minimize),
                     "Down and Enter maximize the named local client", compositor)
        except RuntimeError:
            action_failure_evidence()
            raise
        assert not window(TITLES[1])["maximized"]
        run(lib / "mainline-desktop-control", "window", str(local["id"]), "maximize")
        wait_for(lambda: not window(TITLES[0])["maximized"], "original client restored", compositor)
        open_actions(immediate=True)
        key(1)
        wait_for(lambda: not named(minimize), "menu dismissed", chrome)
        key(30)  # 'a' must reach the original focused terminal.
        wait_for(lambda: markers[0].read_bytes() == b"a", "original Foot PTY receives input", compositor)
        assert markers[1].read_bytes() == b""
        final = window(TITLES[0])
        assert final["id"] == local["id"] and final["focused"] and final["output"] == invoking
        report = {"query": query, "result": result_name, "client_decoration": decoration,
                  "invoking_output": invoking, "adjacent_output": adjacent, "window_id": final["id"],
                  "initial_action": minimize, "atspi_reported_initial_focus": reported_focus,
                  "keyboard_maximized_local_window": True, "original_terminal_input": "a",
                  "immediate_enter_opened_window_actions": True,
                  "installed_pinned_launched_desktop_entry": app_id,
                  "adjacent_pixels_equal": True}
        (out / "result.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n")
        print(json.dumps(report, ensure_ascii=False))


if __name__ == "__main__":
    start_private_test()
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi

    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    for language, ukrainian in (("en", False), ("uk", True)):
        exercise(args.stage.resolve(), args.artifacts.resolve() / language, ukrainian)
