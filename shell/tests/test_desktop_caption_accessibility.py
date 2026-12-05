#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the compositor's real caption nodes over a private AT-SPI bus."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import select
import subprocess
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for
from test_window_geometry_motion import pixel_bounds


MANAGER = "Mainline Window Manager"
SSD, CSD = "AT-SPI server caption", "AT-SPI client caption"
LANDSCAPE, PORTRAIT = "HEADLESS-2", "HEADLESS-1"
ORIGIN = 1280
CAPTION_HEIGHT, BUTTON_HEIGHT, BUTTON_WIDTH = 38, 26, 32
BUTTON_OFFSETS = (111, 75, 39)


def run_test(stage, out, baseline):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    out.mkdir(parents=True, exist_ok=True)
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text('{"language":0,"theme":"graphite","animation":5}')
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, GDK_BACKEND="wayland", WLR_HEADLESS_OUTPUTS="2", MAINLINE_SHELL_LIBDIR=str(lib),
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_SESSION="1",
               GTK_USE_PORTAL="0", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)

    def application(name):
        while GLib.MainContext.default().iteration(False):
            pass
        root.clear_cache()
        for i in range(root.get_child_count()):
            if (child := root.get_child_at_index(i)) and child.get_name() == name:
                child.clear_cache()
                return child
        return None

    def titlebar():
        manager = application(MANAGER)
        if manager and manager.get_child_count() == 1:
            child = manager.get_child_at_index(0)
            if child:
                child.clear_cache()
                return child
        return None

    def buttons():
        bar = titlebar()
        if bar is None:
            return {}
        controls = [bar.get_child_at_index(index) for index in range(bar.get_child_count())]
        for child in controls:
            child.clear_cache()
        return {child.get_name(): child for child in controls}

    def focused():
        return [name for name, button in buttons().items() if button.get_state_set().contains(Atspi.StateType.FOCUSED)]

    def bounds(node):
        rect = node.get_component_iface().get_extents(Atspi.CoordType.SCREEN)
        return rect.x, rect.y, rect.width, rect.height

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                 env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                       if path.is_socket()), None), "private Wayland", compositor)

        def run(*request):
            return subprocess.check_output(request, env=env, timeout=4)

        def window(title):
            state = json.loads(run(lib / "mainline-desktop-control", "state"))
            return next((row for row in state["windows"] if row["title"] == title), None)

        run("wlr-randr", "--output", LANDSCAPE, "--custom-mode", "1280x720@60Hz", "--pos", "0,0",
            "--output", PORTRAIT, "--custom-mode", "1600x900@60Hz", "--scale", "1.25", "--transform", "90",
            "--pos", f"{ORIGIN},0")
        (out / "outputs.json").write_bytes(run("wlr-randr", "--json"))
        run(lib / "mainline-desktop-control", "focus-output", PORTRAIT)
        chrome = stack.enter_context(process([lib / "native-session-start"], env, out / "chrome.log"))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        terminal_input = runtime / "ssd-pty"

        def foot(title, decoration, destination):
            return stack.enter_context(process([
                "foot", "-a", "qa.caption.a11y", "-T", title, "-o", f"csd.preferred={decoration}",
                "-w", "520x330", "-o", "colors-dark.background=65c2dc", "-o", "main.pad=0x0",
                "sh", "-c", 'stty -icanon -echo min 1; exec cat > "$1"', "caption-test", destination],
                dict(env, WAYLAND_DEBUG="client"), out / (decoration + "-wayland.log")))

        def decoration_configured(decoration, mode):
            trace = (out / (decoration + "-wayland.log")).read_text()
            return any(line.rstrip().endswith(f".configure({mode})") and "zxdg_toplevel_decoration_v1#" in line
                       for line in trace.splitlines())

        ssd = foot(SSD, "server", terminal_input)
        wait_for(lambda: (entry := window(SSD)) and entry["focused"], "focused real Foot SSD", ssd)
        wait_for(terminal_input.exists, "running original Foot PTY", ssd)
        panel_names = [f"Mainline Shell panel — {PORTRAIT}"]
        if baseline:
            panel_names.append("desktop_chrome.py")
        wait_for(lambda: any(application(name) is not None for name in panel_names),
                 "portrait panel registers on private AT-SPI", chrome)
        time.sleep(.25)  # Allow the topbar and dock reservations to settle.
        original = window(SSD)
        assert original["output"] == PORTRAIT
        assert decoration_configured("server", 2)

        def send(command):
            keyboard.stdin.write(command + "\n")
            keyboard.stdin.flush()
            assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def key(code):
            send(f"k {code} 1")
            send(f"k {code} 0")

        def screenshot(name):
            path = out / (name + ".png")
            run("grim", "-s", "1", "-o", PORTRAIT, path)
            with Image.open(path) as source:
                return source.convert("L")

        applications = [root.get_child_at_index(i).get_name() for i in range(root.get_child_count())]
        report = {"applications": applications, "window": original}
        if baseline:
            assert application(MANAGER) is None, applications
            screenshot("ssd-no-direct-provider")
            (out / "result.json").write_text(json.dumps(report, indent=2) + "\n")
            return

        bar = wait_for(titlebar, "Mainline Window Manager publishes the focused SSD titlebar", compositor)
        assert bar.get_role() == Atspi.Role.TITLE_BAR and bar.get_name() == SSD
        controls = buttons()
        assert list(controls) == ["Minimize", "Maximize", "Close window"], list(controls)
        assert all(child.get_role() == Atspi.Role.PUSH_BUTTON for child in controls.values())
        r = original["rect"]
        actual = bounds(bar)
        screenshot("00-caption-at-rest")
        with Image.open(out / "00-caption-at-rest.png") as screen:
            painted = pixel_bounds(screen.convert("RGB"))
        (out / "geometry-check.json").write_text(json.dumps({
            "logical": r, "accessible": actual, "painted_content": painted,
        }, indent=2) + "\n")
        expected = (r["x"], r["y"] - CAPTION_HEIGHT, r["width"], CAPTION_HEIGHT)
        assert actual == expected, (actual, expected)
        expected_content = (r["x"] - ORIGIN, r["y"], r["x"] - ORIGIN + r["width"], r["y"] + r["height"])
        assert painted and all(abs(a - b) <= 1 for a, b in zip(painted, expected_content)), (painted, expected_content)
        geometry = {name: bounds(child) for name, child in controls.items()}
        for (name, actual), offset in zip(geometry.items(), BUTTON_OFFSETS):
            expected = (r["x"] + r["width"] - offset, r["y"] - 32, BUTTON_WIDTH, BUTTON_HEIGHT)
            assert actual == expected, (name, actual, expected)
        report["titlebar_bounds"] = bounds(bar)
        report["buttons"] = geometry
        assert focused() == []
        maximize = controls["Maximize"].get_action_iface()
        assert maximize.get_n_actions() == 1 and maximize.do_action(0)
        wait_for(lambda: window(SSD)["maximized"] and "Restore" in buttons(), "direct AT-SPI maximize", compositor)
        assert window(SSD)["id"] == original["id"] and window(SSD)["focused"] and focused() == []
        key(30)  # a, plain app input after AT-SPI DoAction; no caption focus was grabbed.
        wait_for(lambda: terminal_input.read_bytes() == b"a", "DoAction leaves input in Foot", ssd)
        assert buttons()["Restore"].get_action_iface().do_action(0)
        wait_for(lambda: window(SSD)["rect"] == original["rect"] and "Maximize" in buttons(), "restore original bounds", compositor)

        x, y, w, h = geometry["Minimize"]
        crop = (x - ORIGIN, y, x + w - ORIGIN, y + h)
        plain = screenshot("01-unfocused-caption").crop(crop)
        assert buttons()["Minimize"].get_component_iface().grab_focus()
        wait_for(lambda: focused() == ["Minimize"], "AT-SPI focuses the actual caption control", compositor)
        time.sleep(.12)
        outline = screenshot("02-visible-caption-focus").crop(crop)
        mask = ImageChops.subtract(outline, plain).point(lambda value: 255 if value > 45 else 0)
        focus_pixels = mask.histogram()[255]
        assert focus_pixels >= 20, focus_pixels
        key(106)  # Right
        wait_for(lambda: focused() == ["Maximize"], "Right moves focus to Maximize", compositor)
        send("k 42 1")  # actual Shift press as well as a modifier update
        send("m 1 0")
        key(15)
        send("k 42 0")
        send("m 0 0")
        wait_for(lambda: focused() == ["Minimize"], "Shift+Tab cycles backward", compositor)
        key(15)  # Tab cycles forward.
        wait_for(lambda: focused() == ["Maximize"], "Tab cycles forward", compositor)
        key(28)
        wait_for(lambda: window(SSD)["maximized"], "Enter activates the focused Maximize button", compositor)
        assert window(SSD)["id"] == original["id"]
        assert terminal_input.read_bytes() == b"a"
        key(1)
        wait_for(lambda: not focused(), "Escape clears caption focus", compositor)
        key(48)
        wait_for(lambda: terminal_input.read_bytes() == b"ab", "Escape returns input to the original Foot PTY", ssd)
        assert buttons()["Restore"].get_action_iface().do_action(0)
        wait_for(lambda: window(SSD)["rect"] == original["rect"], "restore original Foot again", compositor)

        csd = foot(CSD, "client", runtime / "csd-pty")
        client = wait_for(lambda: window(CSD), "client-decorated Wayland Foot", csd)
        run(lib / "mainline-desktop-control", "window", str(client["id"]), "move", LANDSCAPE)
        run(lib / "mainline-desktop-control", "window", str(original["id"]), "focus")
        wait_for(lambda: "Minimize" in buttons(), "SSD titlebar returns when focused", compositor)
        assert buttons()["Minimize"].get_component_iface().grab_focus()
        wait_for(lambda: focused() == ["Minimize"], "SSD caption focus before switching output", compositor)
        time.sleep(.12)
        armed = screenshot("03-before-csd-focus").crop(crop)
        run(lib / "mainline-desktop-control", "window", str(client["id"]), "focus")
        wait_for(lambda: window(CSD)["focused"] and not titlebar(), "no direct caption for CSD client", compositor)
        manager = application(MANAGER)
        assert manager is not None and manager.get_child_count() == 0
        assert window(CSD)["output"] == LANDSCAPE
        assert decoration_configured("client", 1)
        time.sleep(.12)
        cleared = screenshot("04-after-csd-focus").crop(crop)
        cleared_mask = ImageChops.subtract(armed, cleared).point(lambda value: 255 if value > 45 else 0)
        removed = ImageChops.multiply(mask, cleared_mask).histogram()[255]
        assert removed >= focus_pixels * .75, (removed, focus_pixels)

        run(lib / "mainline-desktop-control", "window", str(original["id"]), "focus")
        stale = wait_for(lambda: buttons().get("Minimize"), "focused SSD controls before minimize", compositor)
        assert stale.get_action_iface().do_action(0)
        wait_for(lambda: window(SSD)["hidden"] and not titlebar(), "direct Minimize hides the titlebar", compositor)
        try:
            stale.clear_cache()
            if stale.get_state_set().contains(Atspi.StateType.DEFUNCT):
                retired = "defunct"
            else:
                action = stale.get_action_iface()
                assert action is None or not action.do_action(0), "retired caption button remained actionable"
                retired = "declined"
        except GLib.Error:
            # The bridge can unregister the removed object entirely.
            assert application(MANAGER) is not None
            retired = "unexported"
        run(lib / "mainline-desktop-control", "window", str(original["id"]), "focus")
        wait_for(lambda: not window(SSD)["hidden"] and "Close window" in buttons(),
                 "same SSD can be recovered after direct Minimize", compositor)
        assert window(SSD)["id"] == original["id"]
        assert buttons()["Close window"].get_action_iface().do_action(0)
        wait_for(lambda: not window(SSD) and not titlebar(), "direct Close removes only the SSD client", compositor)
        assert window(CSD)["id"] == client["id"]
        report.update(outline_changed_pixels=focus_pixels, outline_cleared_pixels=removed,
                      terminal_after_actions=terminal_input.read_text(), csd_output=LANDSCAPE,
                      csd_direct_caption_children=manager.get_child_count(), retired_button=retired,
                      recovered_same_id=True, surviving_csd_id=client["id"])
        (out / "result.json").write_text(json.dumps(report, indent=2) + "\n")
        print(json.dumps(report))


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--baseline", action="store_true", help="expect no compositor AT-SPI application")
    args = parser.parse_args()
    run_test(args.stage.resolve(), args.artifacts.resolve(), args.baseline)
