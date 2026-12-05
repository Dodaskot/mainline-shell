#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check focus, rendered foreground and panels with real Wayland windows."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import select
import subprocess
import sys

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import ROOT, VirtualPointer, wait_for


LEFT, RIGHT = "HEADLESS-2", "HEADLESS-1"
WIDTH, HEIGHT = 1280, 720
COLORS = {"Alpha": (52, 70, 127), "Beta": (76, 127, 54), "Gamma": (130, 59, 86)}


def client(title):
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    from gi.repository import Gdk, Gtk

    window = Gtk.Window(title=title)
    window.set_default_size(420, 230)
    drawing = Gtk.DrawingArea()
    drawing.add_events(Gdk.EventMask.BUTTON_PRESS_MASK)

    def paint(widget, cr):
        cr.set_source_rgb(*(channel / 255 for channel in COLORS[title]))
        cr.paint()
        return False

    drawing.connect("draw", paint)
    drawing.connect("button-press-event", lambda *_: print("pointer press", flush=True) or False)
    window.connect("key-press-event", lambda _, event: print(f"key {Gdk.keyval_name(event.keyval)}", flush=True) or False)
    window.connect("window-state-event", lambda _, event: print(
        f"fullscreen {bool(event.new_window_state & Gdk.WindowState.FULLSCREEN)}", flush=True) or False)
    window.add(drawing)
    window.show_all()
    Gtk.main()


def exercise(artifacts, compositor, chrome):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"graphite","language":0,"animation":"off"}')
    (settings / "desktop.json").write_text('{"panel_defaults":{"height":46,"handle":28,"dock_mode":"gesture"}}')
    control = compositor.with_name("mainline-desktop-control")
    env = dict(os.environ, GDK_BACKEND="wayland", WLR_HEADLESS_OUTPUTS="2", MAINLINE_SHELL_LIBDIR=str(control.parent),
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_DIRECT="1", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)
    with ExitStack() as stack:
        server = stack.enter_context(process([compositor, "--headless-test"], env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", server)

        def run(*args, environment=env):
            return subprocess.check_output(args, env=environment, timeout=4)

        run("wlr-randr", "--output", LEFT, "--custom-mode", "1280x720@60Hz", "--pos", "0,0",
            "--output", RIGHT, "--custom-mode", "1280x720@60Hz", "--pos", "1280,0")
        desktop = stack.enter_context(process([sys.executable, "-B", chrome], env, artifacts / "desktop.log"))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ready"
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def accessible(name):
            while GLib.MainContext.default().iteration(False):
                pass

            def visit(node):
                try:
                    node.clear_cache()
                    if node.get_name() == name:
                        return node
                    for index in range(node.get_child_count()):
                        if (child := node.get_child_at_index(index)) and (found := visit(child)):
                            return found
                except GLib.Error:
                    return None

            return visit(root)

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 3)[0] and keyboard.stdout.readline().strip() == "ok"

        def state():
            return json.loads(run(control, "state"))

        def window(title):
            return next((entry for entry in state()["windows"] if entry["title"] == title), None)

        def manage(title, action):
            run(control, "window", str(window(title)["id"]), action)

        def open_client(title, output):
            run(control, "focus-output", output)
            log = artifacts / f"{title.lower()}.log"
            stack.enter_context(process([sys.executable, "-B", __file__, "--client", title], env, log))
            wait_for(lambda: (entry := window(title)) and entry["focused"] and entry["output"] == output,
                     f"{title} focused on {output}", server)
            return log

        def gtk_fullscreen():
            # Run the same parser from the tree or installed stage as the GTK panel process.
            module_paths = os.pathsep.join(map(str, (chrome.parent, chrome.parent.parent)))
            cmd = "import json; from desktop_state import WaylandDesktop; print(json.dumps(sorted(WaylandDesktop().snapshot()[3])))"
            return json.loads(run(sys.executable, "-B", "-c", cmd, environment=dict(env, PYTHONPATH=module_paths)))

        def capture(output, name):
            path = artifacts / (name + ".png")
            run("grim", "-o", output, path)
            with Image.open(path) as image:
                return image.convert("RGB")

        def panel_pixels(image):
            return [image.getpixel((4, 8)), image.getpixel((WIDTH // 2, HEIGHT - 14))]

        wait_for(lambda: accessible("Open dock"), "real GTK desktop panels", desktop)
        beta_log = open_client("Beta", LEFT)
        alpha_log = open_client("Alpha", LEFT)
        alpha_floating = window("Alpha")["rect"]
        manage("Alpha", "fullscreen")
        wait_for(lambda: window("Alpha")["fullscreen"] and window("Alpha")["rect"]["width"] == WIDTH,
                 "Alpha commits fullscreen size", server)
        def fullscreen_with_handle():
            image = capture(LEFT, "01-alpha-fullscreen")
            top, bottom = panel_pixels(image)
            return image if top == COLORS["Alpha"] and bottom != COLORS["Alpha"] else None

        alpha = wait_for(fullscreen_with_handle, "fullscreen covers the top panel and leaves the dock handle visible", server)
        assert gtk_fullscreen() == [LEFT]

        open_client("Gamma", RIGHT)
        neighbor_state = state()
        still_alpha = capture(LEFT, "02-gamma-focus-left")
        gamma = capture(RIGHT, "02-gamma-focus-right")
        assert panel_pixels(still_alpha) == panel_pixels(alpha) and gtk_fullscreen() == [LEFT]
        assert all(pixel != COLORS["Gamma"] for pixel in panel_pixels(gamma))

        manage("Alpha", "focus")
        beta = window("Beta")["rect"]
        center = (beta["x"] + beta["width"] // 2, beta["y"] + beta["height"] // 2)
        pointer.send(f"move {center[0]} {center[1]} {2 * WIDTH} {HEIGHT}")
        key(15, 64)  # Super+Tab over fullscreen.
        widget = wait_for(lambda: accessible("Focus Beta"), "native overview activation for Beta", desktop)
        actions = widget.get_action_iface()
        assert actions and actions.do_action(0)
        wait_for(lambda: window("Beta")["focused"] and not accessible("Window overview"),
                 "overview focuses Beta and dismisses", desktop)
        key(48)  # b
        wait_for(lambda: "key b" in beta_log.read_text().splitlines(), "actual keyboard input arrives at Beta", server)
        beta_frame = capture(LEFT, "03-beta-focused")
        beta_fullscreen = gtk_fullscreen()
        beta_state = state()
        # No pointer movement after activating Beta. The old fullscreen client
        # held this position before switching from the overview.
        pointer.send("press")
        pointer.send("release")
        try:
            pointer_on_beta = wait_for(lambda: "pointer press" in beta_log.read_text().splitlines(),
                                       "stationary pointer input to Beta", server, timeout=.8)
        except RuntimeError:
            pointer_on_beta = False

        manage("Alpha", "focus")
        restored = capture(LEFT, "04-alpha-restored")
        alpha_fullscreen = gtk_fullscreen()
        assert window("Alpha")["fullscreen"] and window("Alpha")["focused"]
        alpha_events = [event for event in alpha_log.read_text().splitlines() if event.startswith("fullscreen ")]
        assert "fullscreen True" in alpha_events, alpha_events
        assert "fullscreen False" not in alpha_events[alpha_events.index("fullscreen True"):], alpha_events

        manage("Beta", "focus")
        manage("Beta", "minimize")
        after_minimize = capture(LEFT, "05-alpha-after-beta-minimize")
        assert gtk_fullscreen() == [LEFT] and panel_pixels(after_minimize) == panel_pixels(alpha)

        def pose(transform, width, height):
            run("wlr-randr", "--output", LEFT, "--transform", transform)
            wait_for(lambda: (rect := window("Alpha")["rect"])["width"] == width and rect["height"] == height,
                     f"fullscreen {transform} commits", server)

        def leave_fullscreen():
            manage("Alpha", "fullscreen")
            return wait_for(lambda: entry if not (entry := window("Alpha"))["fullscreen"] and
                            entry["rect"]["width"] == alpha_floating["width"] else None,
                            "floating configure commits after rotation", server)

        narrow_right = HEIGHT - alpha_floating["width"]
        assert 0 < narrow_right < alpha_floating["x"], alpha_floating
        pose("90", HEIGHT, WIDTH)
        capture(LEFT, "06-alpha-fullscreen-portrait")
        pose("normal", WIDTH, HEIGHT)
        returned = leave_fullscreen()
        capture(LEFT, "07-alpha-floating-landscape")
        assert returned["rect"] == alpha_floating, (alpha_floating, returned["rect"])

        manage("Alpha", "fullscreen")
        wait_for(lambda: window("Alpha")["rect"]["width"] == WIDTH, "fullscreen commits again", server)
        pose("90", HEIGHT, WIDTH)
        clamped = leave_fullscreen()
        portrait = capture(LEFT, "08-alpha-floating-portrait")
        assert clamped["rect"]["x"] == narrow_right, clamped
        assert portrait.getpixel((narrow_right + 40, clamped["rect"]["y"] + 80)) == COLORS["Alpha"]

        checks = {"beta_pixels": beta_frame.getpixel(center) == COLORS["Beta"],
                  "beta_panels_visible": all(pixel != COLORS["Alpha"] for pixel in panel_pixels(beta_frame)),
                  "gtk_foreground_fullscreen_set": beta_fullscreen == [] and alpha_fullscreen == [LEFT],
                  "stationary_pointer_delivered_to_beta": pointer_on_beta,
                  "returned_alpha_covers_top_panel_with_dock_handle": panel_pixels(restored) == panel_pixels(alpha)}
        receipt = {"scope": "private native headless Wayland, native overview and real GTK XDG clients",
                   "checks": checks, "beta_state": beta_state, "neighbor_state": neighbor_state,
                   "gtk_fullscreen_by_focus": {"Beta": beta_fullscreen, "Alpha": alpha_fullscreen},
                   "beta_center_rgb": beta_frame.getpixel(center), "beta_panel_rgb": panel_pixels(beta_frame),
                   "alpha_events": alpha_events, "beta_keyboard": True,
                   "fullscreen_restore_after_rotation": {"original": alpha_floating, "landscape": returned["rect"],
                                                         "portrait": clamped["rect"]}}
        (artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
        assert all(checks.values()), checks
        print("PASS foreground fullscreen, restored panels, real keyboard and stationary pointer, neighboring output")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--client"]:
        client(sys.argv[2])
        sys.exit()
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compositor", type=Path, default=ROOT / "compositor/mainline-compositor")
    parser.add_argument("--chrome", type=Path, default=ROOT / "shell/session/desktop_chrome.py")
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.artifacts.resolve(), args.compositor.resolve(), args.chrome.resolve())
