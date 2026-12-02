#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive the compositor's caption through genuine Wayland clients."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
import subprocess
import sys
import tempfile
import time

from PIL import Image, ImageChops

from test_motion_wayland import process
from test_sway_session import ROOT, VirtualPointer, wait_for


FRAME_HEIGHT = 38
TOP = 26
BOTTOM = 12


def build_client(runtime):
    protocols = Path(subprocess.check_output(
        ["pkg-config", "--variable=pkgdatadir", "wayland-protocols"], text=True).strip())
    code = []
    for name, xml in (("xdg-shell", "stable/xdg-shell/xdg-shell.xml"),
                      ("xdg-decoration", "unstable/xdg-decoration/xdg-decoration-unstable-v1.xml")):
        subprocess.run(["wayland-scanner", "client-header", protocols / xml, runtime / f"{name}-client.h"], check=True)
        code.append(runtime / f"{name}.c")
        subprocess.run(["wayland-scanner", "private-code", protocols / xml, code[-1]], check=True)
    binary = runtime / "decoration-client"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                    "-I", runtime, Path(__file__).with_name("desktop-decoration-client.c"), *code,
                    "-lwayland-client", "-o", binary], check=True)
    return binary


def reserved_panels(x):
    import gi

    gi.require_version("Gdk", "3.0")
    gi.require_version("Gtk", "3.0")
    gi.require_version("GtkLayerShell", "0.1")
    from gi.repository import Gdk, Gtk, GtkLayerShell as Layer

    display = Gdk.Display.get_default()
    monitor, = (display.get_monitor(i) for i in range(display.get_n_monitors())
                if display.get_monitor(i).get_geometry().x == x)
    panels = []
    provider = Gtk.CssProvider()
    provider.load_from_data(b"window { background-color: #354f69; }")
    for edge, height in ((Layer.Edge.TOP, TOP), (Layer.Edge.BOTTOM, BOTTOM)):
        panel = Gtk.Window()
        panel.get_style_context().add_provider(provider, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        panel.set_size_request(1, height)
        Layer.init_for_window(panel)
        Layer.set_namespace(panel, "mainline-test-caption-reserve")
        Layer.set_monitor(panel, monitor)
        Layer.set_layer(panel, Layer.Layer.TOP)
        for anchor in (Layer.Edge.LEFT, Layer.Edge.RIGHT, edge):
            Layer.set_anchor(panel, anchor, True)
        Layer.set_exclusive_zone(panel, height)
        panel.show_all()
        panels.append(panel)
    display.sync()
    print("ready", flush=True)
    Gtk.main()


def exercise(artifacts, compositor):
    with tempfile.TemporaryDirectory(prefix="mainline-caption-") as directory, ExitStack() as stack:
        runtime = Path(directory)
        settings = runtime / "mainline-shell"
        settings.mkdir()
        (settings / "settings.json").write_text('{"theme":"graphite","animation":"off","language":0}')
        env = dict(os.environ, HOME=directory, XDG_CONFIG_HOME=directory, XDG_RUNTIME_DIR=directory,
                   WLR_HEADLESS_OUTPUTS="2", GDK_BACKEND="wayland", NO_AT_BRIDGE="1")
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "I3SOCK",
                    "DBUS_SESSION_BUS_ADDRESS", "MAINLINE_SHELL_SESSION_PROFILE",
                    "MAINLINE_TEST_RESTRICT_SCREENSHOT"):
            env.pop(key, None)
        server = stack.enter_context(process([compositor, "--headless-test"], env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private socket", server)
        control = compositor.with_name("mainline-desktop-control")

        def command(*args):
            return subprocess.check_output(args, env=env, text=True, timeout=4).strip()

        def state():
            return json.loads(command(control, "state"))

        command("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1600x1000@60Hz",
                "--scale", "1.25", "--pos", "1280,0")
        panes = {output["name"]: output["rect"] for output in state()["outputs"]}
        width = max(r["x"] + r["width"] for r in panes.values())
        height = max(r["y"] + r["height"] for r in panes.values())
        first = "HEADLESS-2"
        second = "HEADLESS-1"
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def move(x, y):
            pointer.send(f"move {int(x)} {int(y)} {width} {height}")

        def click(x, y):
            move(x, y)
            pointer.send("press")
            pointer.send("release")

        def capture(output, name):
            path = artifacts / (name + ".png")
            command("grim", "-o", output, path)
            with Image.open(path) as source:
                return source.convert("RGB")

        def bounds(image):
            return ImageChops.difference(Image.new("RGB", image.size, image.getpixel((1, 1))), image).getbbox()

        def app_window(app):
            return next((window for window in state()["windows"] if window["app"] == app), None)

        def until(predicate, description):
            return wait_for(predicate, description, server)

        def terminal(mode, output):
            log = artifacts / f"foot-{mode}.log"
            app = f"mainline.test.{mode}"
            command(control, "focus-output", output)
            stack.enter_context(process(
                ["foot", "-o", f"csd.preferred={mode}", "-o", "main.initial-window-size-pixels=640x380",
                 "--title", f"Foot {mode.title()} Decoration", "--app-id", app, "/usr/bin/sleep", "300"],
                dict(env, WAYLAND_DEBUG="client"), log))
            until(lambda: app_window(app), f"Foot {mode} window")
            return app, log

        ssd, ssd_log = terminal("server", first)
        csd, csd_log = terminal("client", second)

        def read(window):
            return app_window(window)["rect"]

        # Bounding boxes must match one compositor caption for SSD and one
        # client caption within the xdg content geometry for CSD.
        r = read(ssd)
        ssd_image = capture(first, "foot-ssd")
        assert bounds(ssd_image) == (r["x"], r["y"] - FRAME_HEIGHT,
                                     r["x"] + r["width"], r["y"] + r["height"]), (bounds(ssd_image), r)
        r_client = read(csd)
        csd_image = capture(second, "foot-csd")
        scale = 1.25
        left, top, right, bottom = bounds(csd_image)
        assert abs(top - r_client["y"] * scale) <= 1, (bounds(csd_image), r_client)
        assert abs(left - (r_client["x"] - panes[second]["x"]) * scale) <= 1, (bounds(csd_image), r_client)
        for mode, log in ((2, ssd_log), (1, csd_log)):
            assert re.search(rf"zxdg_toplevel_decoration_v1#\d+\.configure\({mode}\)", log.read_text())

        def target(offset, rect=None):
            r = rect or read(ssd)
            return r["x"] + r["width"] - offset, r["y"] - FRAME_HEIGHT // 2

        # Cancellation preserves the app, and a client content press remains
        # bound to the client even when released on a compositor control.
        move(*target(23))
        pointer.send("press")
        pressed = capture(first, "ssd-close-pressed")
        move(r["x"] + 20, r["y"] + 50)
        pointer.send("release")
        assert app_window(ssd), "drag-out closed the app"
        assert not re.search(r"wl_pointer#\d+\.button\(", ssd_log.read_text())
        click(r["x"] + 30, r["y"] + 70)
        until(lambda: len(re.findall(r"wl_pointer#\d+\.button\(", ssd_log.read_text())) >= 2,
              "client content pointer press and release")
        move(r["x"] + 30, r["y"] + 70)
        pointer.send("press")
        move(*target(23))
        pointer.send("release")
        assert app_window(ssd), "client implicit grab activated the server close button"
        until(lambda: len(re.findall(r"wl_pointer#\d+\.button\(", ssd_log.read_text())) >= 4,
              "implicit-grab client release")
        move(*target(23))
        hovered = capture(first, "ssd-close-hover")
        assert ImageChops.difference(pressed, hovered).getbbox(), "pressed and hover have identical pixels"
        time.sleep(.62)
        tooltip = capture(first, "ssd-close-tooltip")
        assert ImageChops.difference(hovered, tooltip).getbbox(), "tooltip didn't appear"
        move(r["x"] + 20, r["y"] + 50)

        # The top grip can resize, and the rest of the caption moves the
        # client with the caption and transfers its output ownership.
        move(r["x"] + r["width"] - 4, r["y"] - FRAME_HEIGHT + 2)
        pointer.send("press")
        move(r["x"] + r["width"] + 76, r["y"] - FRAME_HEIGHT - 54)
        pointer.send("release")
        until(lambda: read(ssd)["width"] > r["width"] and read(ssd)["height"] > r["height"], "caption corner resize")
        before = read(ssd)
        move(before["x"] + 100, before["y"] - FRAME_HEIGHT // 2)
        pointer.send("press")
        move(panes[second]["x"] + 150, 125)
        pointer.send("release")
        until(lambda: app_window(ssd)["output"] == second, "caption move across outputs")

        # Return to the output with known top and bottom reservations and test
        # both expanded states. Maximized content begins below the titlebar.
        command(control, "window", str(app_window(ssd)["id"]), "move", first)
        panel_log = artifacts / "panels.log"
        stack.enter_context(process([sys.executable, "-B", __file__, "--panels", str(panes[first]["x"])], env, panel_log))
        until(lambda: "ready" in panel_log.read_text().splitlines(), "real top and bottom layer surfaces")
        until(lambda: capture(first, "ssd-panels").getpixel((1, 1)) == (53, 79, 105), "mapped reserved panel")
        original = dict(read(ssd))
        click(*target(59))
        until(lambda: app_window(ssd)["maximized"] and read(ssd)["y"] == TOP + FRAME_HEIGHT,
              "caption maximize within layer reservations")
        expected = panes[first]["height"] - TOP - BOTTOM - FRAME_HEIGHT
        until(lambda: re.search(rf"xdg_toplevel#\d+\.configure\({panes[first]['width']}, {expected},",
                               ssd_log.read_text()), "maximized client configure minus caption and reserved panels")
        maximized = capture(first, "ssd-maximized")
        assert maximized.getpixel((5, 1)) == (53, 79, 105)
        assert maximized.getpixel((5, TOP + 5)) != (53, 79, 105)
        assert maximized.getpixel((5, maximized.height - 1)) == (53, 79, 105)

        window_id = str(app_window(ssd)["id"])
        command(control, "window", window_id, "fullscreen")
        until(lambda: app_window(ssd)["fullscreen"] and read(ssd)["y"] == 0, "fullscreen uses the whole output")
        until(lambda: read(ssd)["height"] == panes[first]["height"], "fullscreen client size")
        fullscreen = capture(first, "ssd-fullscreen")
        assert fullscreen.getpixel((5, 1)) == fullscreen.getpixel((5, TOP + 5)), "fullscreen unexpectedly contains caption"
        assert fullscreen.getpixel((5, 1)) != (53, 79, 105), "fullscreen unexpectedly contains top panel"
        command(control, "window", window_id, "fullscreen")
        until(lambda: not app_window(ssd)["fullscreen"] and read(ssd)["y"] == TOP + FRAME_HEIGHT,
              "fullscreen exit restores maximized caption")
        click(*target(59))
        until(lambda: not app_window(ssd)["maximized"] and
              (read(ssd)["x"], read(ssd)["y"]) == (original["x"], original["y"]) and
              read(ssd)["width"] < panes[first]["width"], "restore floating client geometry")
        assert re.search(rf"xdg_toplevel#\d+\.configure\({original['width']}, {original['height']},",
                         ssd_log.read_text()), "compositor didn't request the original floating size"

        # A compositor press can't survive hiding and revealing the workspace.
        move(*target(23))
        pointer.send("press")
        command(control, "workspace", first, "2")
        command(control, "workspace", first, "1")
        pointer.send("release")
        assert app_window(ssd), "workspace switch preserved the close press"
        click(*target(95))
        until(lambda: app_window(ssd)["hidden"], "caption minimize")
        command(control, "window", window_id, "focus")
        until(lambda: not app_window(ssd)["hidden"], "desktop restore")
        click(*target(23))
        until(lambda: not app_window(ssd) and app_window(csd), "caption closes only the SSD app")
        assert re.search(r"xdg_toplevel#\d+\.close\(", ssd_log.read_text())
        print("PASS real Foot SSD/CSD modes, mouse press/hover/tooltip, client implicit grab, resize, move, "
              "maximize/restore with reservations, fullscreen, workspace cancellation, minimize and close")

        # Delay acknowledgement and then the surface commit independently.
        # The protocol fixture also paints a known strip for its own CSD.
        command(control, "focus-output", first)
        client_log = stack.enter_context((artifacts / "fixture.log").open("w"))
        with subprocess.Popen([build_client(runtime)], env=dict(env, WAYLAND_DEBUG="client"),
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=client_log,
                              text=True, bufsize=1) as client:
            def fixture(action=None, mode=None, size=None):
                if action:
                    client.stdin.write(action + "\n")
                    client.stdin.flush()
                assert select.select([client.stdout], [], [], 4)[0], action
                state_line = client.stdout.readline().strip()
                match = re.fullmatch(r"mode=(\d+) size=(\d+)x(\d+) serial=(\d+)", state_line)
                assert match, state_line
                m, w, h, serial = map(int, match.groups())
                print(f"{action or 'initial'} {state_line}")
                assert mode is None or m == mode, (action, state_line)
                assert size is None or (w, h) == size, (action, state_line)
                return serial

            def fixture_frame(name, expect):
                r = read(app)
                surface = capture(first, f"fixture-{name}")
                x = r["x"] + r["width"] // 2
                pixel = surface.getpixel((x, r["y"] - 10))
                client_pixel = surface.getpixel((x, r["y"] + 5))
                title = "SSD" if expect else "CSD"
                assert client_pixel == ((230, 222, 240) if expect else (35, 100, 135)), (name, title, client_pixel)
                assert (pixel != (0, 0, 0)) == expect, (name, title, pixel, r)

            app = "mainline.test.decoration-fixture"
            assert fixture(mode=1)
            fixture("ack")
            fixture("paint")
            until(lambda: app_window(app), "default CSD maps")
            fixture_frame("default-csd", False)
            assert fixture("server", mode=2)
            fixture_frame("requested-ssd", False)
            fixture("ack")
            fixture_frame("acknowledged-ssd", False)
            fixture("paint")
            fixture_frame("committed-ssd", True)

            assert fixture("unset", mode=1)
            fixture_frame("requested-csd", True)
            fixture("ack")
            fixture("paint")
            fixture_frame("committed-csd", False)
            assert fixture("client", mode=1)
            fixture("ack")
            fixture("paint")
            fixture_frame("explicit-csd", False)
            command(control, "window", str(app_window(app)["id"]), "maximize")
            panel_size = (panes[first]["width"], panes[first]["height"] - TOP - BOTTOM)
            frame_size = (panel_size[0], panel_size[1] - FRAME_HEIGHT)
            assert fixture("sync", mode=1, size=panel_size)
            fixture("ack")
            fixture("paint")
            assert read(app)["y"] == TOP and read(app)["height"] == panel_size[1]
            assert fixture("server", mode=2, size=frame_size)
            fixture("ack")
            assert read(app)["y"] == TOP
            fixture("paint")
            assert read(app)["y"] == TOP + FRAME_HEIGHT and read(app)["height"] == frame_size[1]
            fixture_frame("maximized-ssd", True)
            fixture("destroy", mode=1)
            fixture_frame("destroyed-awaiting-commit", True)
            assert fixture("paint", size=panel_size)
            assert read(app)["y"] == TOP
            fixture("ack")
            fixture("paint")
            assert read(app)["height"] == panel_size[1]
            image = capture(first, "fixture-destroyed-and-committed")
            assert image.getpixel((panel_size[0] // 2, TOP + 5)) == (35, 100, 135)
            client.stdin.close()
            assert client.wait(timeout=4) == 0
        print("PASS xdg-decoration default CSD, set/unset, ack/commit ordering, maximized resize, object destruction")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", type=Path)
    parser.add_argument("--compositor", type=Path, default=ROOT / "compositor/mainline-compositor")
    parser.add_argument("--panels", type=int)
    args = parser.parse_args()
    if args.panels is not None:
        reserved_panels(args.panels)
    elif args.artifacts:
        args.artifacts.mkdir(parents=True, exist_ok=True)
        exercise(args.artifacts.resolve(), args.compositor.resolve())
    else:
        parser.error("--artifacts is required")
