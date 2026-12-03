#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Transfer UTF-8 data with a visible drag icon across two Wayland outputs."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import subprocess
import sys
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


SOURCE, TARGET = "Drag source", "Drop target"
LEFT, RIGHT = "HEADLESS-2", "HEADLESS-1"
TEXT = "Привіт із Mainline Shell"
DROP_EVENT = "drop-received: "


def client(title):
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    from gi.repository import Gdk, GdkPixbuf, Gtk

    window = Gtk.Window(title=title)
    window.set_default_size(360, 240)
    area = Gtk.EventBox()
    area.add(Gtk.Label(label=title))
    window.add(area)
    targets = [Gtk.TargetEntry.new("text/plain;charset=utf-8", 0, 0)]
    if title == SOURCE:
        area.connect("button-press-event", lambda *_args: print("drag-press", flush=True) or False)
        area.drag_source_set(Gdk.ModifierType.BUTTON1_MASK, targets, Gdk.DragAction.COPY)
        icon = GdkPixbuf.Pixbuf.new(GdkPixbuf.Colorspace.RGB, True, 8, 48, 34)
        icon.fill(0xFF00D1FF)

        def begin(_widget, context):
            Gtk.drag_set_icon_pixbuf(context, icon, 7, 5)
            print("drag-begin", flush=True)

        area.connect("drag-begin", begin)
        area.connect("drag-data-get", lambda _widget, _context, selection, *_args: selection.set_text(TEXT, -1))
        area.connect("drag-end", lambda *_args: print("drag-end", flush=True))
    else:
        area.drag_dest_set(Gtk.DestDefaults.ALL, targets, Gdk.DragAction.COPY)
        area.connect("drag-data-received", lambda _widget, _context, _x, _y, selection, *_args:
                     print(DROP_EVENT + json.dumps(selection.get_text(), ensure_ascii=False), flush=True))
    window.show_all()
    Gtk.main()


def exercise(artifacts, compositor, baseline):
    artifacts.mkdir(parents=True, exist_ok=True)
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    controller = compositor.with_name("mainline-desktop-control")
    env = dict(os.environ, GDK_BACKEND="wayland", WLR_HEADLESS_OUTPUTS="2", GTK_USE_PORTAL="0")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)

    def run(*argv):
        return subprocess.check_output(argv, env=env, timeout=5)

    def windows():
        state = json.loads(run(controller, "state"))
        return {window["title"]: window for window in state["windows"]}

    def capture(name):
        path = artifacts / f"{name}.png"
        run("grim", "-g", "0,0 2000x850", "-s", "1", path)
        with Image.open(path) as image:
            red, green, blue = image.convert("RGB").split()
            marker = ImageChops.multiply(red.point(lambda value: 255 if value > 240 else 0),
                                         green.point(lambda value: 255 if value < 20 else 0))
            return ImageChops.multiply(marker, blue.point(lambda value: 255 if 190 < value < 225 else 0)).getbbox()

    with ExitStack() as stack:
        server = stack.enter_context(process([compositor, "--headless-test"], env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                       if path.is_socket()), None), "private Wayland", server)
        run("wlr-randr", "--output", LEFT, "--custom-mode", "1280x720@60Hz", "--pos", "0,0",
            "--output", RIGHT, "--custom-mode", "1600x900@60Hz", "--transform", "90", "--scale", "1.25",
            "--pos", "1280,0")
        (artifacts / "outputs.json").write_bytes(run("wlr-randr", "--json"))
        source_log, target_log = artifacts / "source.log", artifacts / "target.log"
        for title, output, log in ((TARGET, RIGHT, target_log), (SOURCE, LEFT, source_log)):
            fixture = stack.enter_context(process([sys.executable, "-B", __file__, "--fixture", title], env, log))
            opened = wait_for(lambda: windows().get(title), title, fixture)
            run(controller, "window", str(opened["id"]), "move", output)
            wait_for(lambda: windows().get(title, {}).get("output") == output, title + " placement", fixture)

        def center(title):
            rect = windows()[title]["rect"]
            return rect["x"] + rect["width"] // 2, rect["y"] + rect["height"] // 2

        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def drops():
            return [json.loads(line.removeprefix(DROP_EVENT)) for line in target_log.read_text().splitlines()
                    if line.startswith(DROP_EVENT)]

        def move(point):
            pointer.send(f"move {point[0]} {point[1]} 2000 1280")
            time.sleep(.04)

        start, end = center(SOURCE), center(TARGET)
        left_position = (start[0] + 30, start[1] + 20)

        def begin_drag(number):
            move(start)
            pointer.send("press")
            wait_for(lambda: source_log.read_text().splitlines().count("drag-press") == number,
                     "client receives the press", server)
            move(left_position)
            wait_for(lambda: source_log.read_text().splitlines().count("drag-begin") == number,
                     "client starts drag", server)

        def expect_icon(name, point):
            if baseline:
                assert capture(name) is None
                return None

            def at_pointer():
                bounds = capture(name)
                if bounds and abs(bounds[0] - point[0] + 7) <= 3 and abs(bounds[1] - point[1] + 5) <= 3:
                    return bounds

            bounds = wait_for(at_pointer, f"drag icon at {point}", server)
            assert bounds[2] - bounds[0] >= 46 and bounds[3] - bounds[1] >= 32, bounds
            return bounds

        assert capture("01-idle") is None
        begin_drag(1)
        left_icon = expect_icon("02-drag-source", left_position)
        move(end)
        right_icon = expect_icon("03-drag-target", end)
        pointer.send("release")
        received = wait_for(drops, "actual drop to target client", server)
        assert received == [TEXT], received
        wait_for(lambda: "drag-end" in source_log.read_text(), "source ends drag", server)
        wait_for(lambda: capture("04-released") is None, "no icon after drop", server)
        begin_drag(2)
        blank = (80, 80)
        move(blank)
        expect_icon("05-over-background", blank)
        pointer.send("release")
        wait_for(lambda: source_log.read_text().splitlines().count("drag-end") == 2, "cancelled drag ends", server)
        wait_for(lambda: capture("06-cancelled") is None, "no icon after cancelled drag", server)
        assert drops() == received
        result = {"baseline": baseline, "left_icon": left_icon, "right_icon": right_icon,
                  "left_position": left_position, "right_position": end, "received": TEXT,
                  "outside_release_cancelled": True}
        (artifacts / "result.json").write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
        print(json.dumps(result, ensure_ascii=False))


if __name__ == "__main__":
    if sys.argv[1:2] == ["--fixture"]:
        client(sys.argv[2])
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--artifacts", required=True, type=Path)
        parser.add_argument("--compositor", required=True, type=Path)
        parser.add_argument("--baseline", action="store_true", help="expect a working drop with an invisible icon")
        args = parser.parse_args()
        exercise(args.artifacts.resolve(), args.compositor.resolve(), args.baseline)
