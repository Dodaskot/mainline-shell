#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise private compositor-owned overview previews in a headless native session."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import sys
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for


OUTPUT = "HEADLESS-2"
TITLE = "Mainline Overview Preview Test"
PALETTE = ("#e71c4a", "#18e98e")
PAINTER = """
import gi
import signal
gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, GLib, Gtk
window = Gtk.Window(title="Mainline Overview Preview Test")
window.set_decorated(False)
canvas = Gtk.DrawingArea()
canvas.set_size_request(800, 400)
window.add(canvas)
palette = ["#e71c4a", "#18e98e"]
phase = 0

def repaint(*args):
    global phase
    phase = 1 - phase
    canvas.queue_draw()
    return GLib.SOURCE_CONTINUE

def draw(widget, cr):
    color = Gdk.RGBA()
    color.parse(palette[phase])
    Gdk.cairo_set_source_rgba(cr, color)
    cr.paint()

canvas.connect("draw", draw)
window.connect("destroy", Gtk.main_quit)
GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, repaint)
window.show_all()
Gtk.main()
"""


def color_bounds(frame, color):
    reference = tuple(bytes.fromhex(color[1:]))
    errors = ImageChops.difference(frame, Image.new("RGB", frame.size, reference)).split()
    mask = Image.new("L", frame.size, 255)
    for channel in errors:
        mask = ImageChops.darker(mask, channel.point(lambda value: 255 if value < 7 else 0))
    return mask.getbbox()


def exercise(artifacts, stage, renderer):
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    settings.mkdir(parents=True, mode=0o700)
    (settings / "settings.json").write_text('{"theme":"daylight","language":0,"animation":"off"}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DESKTOP="1",
               WLR_HEADLESS_OUTPUTS="2", WLR_RENDERER=renderer, GDK_BACKEND="wayland")
    result = {}
    with ExitStack() as stack:
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test", "--",
                                              lib / "native-session-start"], env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland socket", server)

        def run(*argv, **options):
            return subprocess.check_output(argv, env=env, timeout=5, **options)

        control = lib / "mainline-desktop-control"

        def state():
            return json.loads(run(control, "state"))

        def window():
            return next((entry for entry in state()["windows"] if entry["title"] == TITLE), None)

        def capture(output=OUTPUT):
            from io import BytesIO
            with Image.open(BytesIO(run("grim", "-o", output, "-"))) as image:
                return image.convert("RGB")

        def key(code, mods=0):
            events = f"m {mods} 0\nk {code} 1\nk {code} 0\nm 0 0\n"
            assert run(keyboard, input=events.encode()).count(b"ok") == 4

        def wait_color(name, color):
            def check():
                frame = capture()
                box = color_bounds(frame, color)
                if box:
                    frame.save(artifacts / f"{name}.png")
                return box
            return wait_for(check, name, server, timeout=8)

        def native_panels():
            # Restrict inspection to the headless compositor's own descendants.
            # A working image alone cannot distinguish the old GDK bridge.
            stack = [server.pid]
            panels = {}
            while stack:
                pid = stack.pop()
                proc = Path("/proc") / str(pid)
                try:
                    stack.extend(int(pid) for pid in (proc / f"task/{pid}/children").read_text().split())
                    argv = (proc / "cmdline").read_bytes().split(b"\0")
                    if b"--chrome" not in argv or not (proc / "exe").samefile(lib / "mainline-shell"):
                        continue
                    libs = (proc / "maps").read_text()
                    assert "libgtk-" not in libs and "mainline-overview-bridge" not in libs
                    panels[argv[argv.index(b"--chrome") + 1].decode()] = pid
                except (FileNotFoundError, ProcessLookupError):
                    continue
            return panels if set(panels) == {"HEADLESS-1", "HEADLESS-2"} else None

        result["panel_pids"] = wait_for(native_panels, "one native renderer per output", server)
        assert not (lib / "mainline-overview-bridge.so").exists()
        result["external_registry_filtered"] = b"mainline_overview_v1" not in run("wayland-info")
        assert result["external_registry_filtered"]
        run("wlr-randr", "--output", OUTPUT, "--custom-mode", "2560x1440@60Hz", "--pos", "0,0",
            "--output", "HEADLESS-1", "--custom-mode", "1920x1080@60Hz", "--transform", "90", "--pos", "2560,0")
        run(control, "focus-output", OUTPUT)
        keyboard = build_input(runtime)
        painter = stack.enter_context(process([sys.executable, "-c", PAINTER], env, artifacts / "painter.log"))
        identifier = str(wait_for(window, TITLE, painter)["id"])
        result["source_bounds"] = wait_color("qhd-source", PALETTE[0])
        run(control, "window", identifier, "minimize")
        wait_for(lambda: window()["hidden"], "source minimized", server)
        assert not color_bounds(capture(), PALETTE[0]), "minimized content leaked outside overview"
        time.sleep(.5)
        key(15, 64)  # Super+Tab
        first = result["minimized_bounds"] = wait_color("qhd-overview-minimized", PALETTE[0])
        width, height = first[2] - first[0], first[3] - first[1]
        assert 60 < height <= 120 and width == height * 2, first
        from signal import SIGUSR1
        painter.send_signal(SIGUSR1)
        result["repainted_bounds"] = wait_color("qhd-overview-repainted", PALETTE[1])
        assert first == result["repainted_bounds"]
        assert capture().size == (2560, 1440)
        assert window()["hidden"], "source restored while thumbnail animated"

        run(control, "window", identifier, "move", "HEADLESS-1")
        # Switch directly while the old overview is still mapped. A second
        # process now owns the next overview, so neither client may be evicted
        # from its Wayland connection while its old view is being destroyed.
        run(control, "focus-output", "HEADLESS-1")
        key(15, 64)
        def portrait_preview():
            frame = capture("HEADLESS-1")
            if color_bounds(frame, PALETTE[1]):
                frame.save(artifacts / "portrait-overview.png")
                return frame
        portrait = wait_for(portrait_preview, "portrait output preview", server, timeout=6)
        assert portrait.size == (1080, 1920)
        assert native_panels() == result["panel_pids"], "panel restarted during an overview switch"
        assert not color_bounds(capture(), PALETTE[1]), "old display retained the preview"
        result["switched_without_dismiss"] = True
        run("wlr-randr", "--output", "HEADLESS-1", "--off")
        wait_for(lambda: not color_bounds(capture(), PALETTE[1]), "preview cleared on output removal", server)
        result["removed_output_cleared"] = True

        run(control, "focus-output", OUTPUT)
        key(15, 64)
        wait_color("qhd-overview-before-lock", PALETTE[1])
        with process([lib / "mainline-shell","--wayland","--lock"], dict(env, WAYLAND_DEBUG="client"), artifacts / "locker.log") as locker:
            wait_for(lambda: ".locked()" in (artifacts / "locker.log").read_text(),
                     "ext-session-lock acknowledgement", locker)
            for color in PALETTE:
                assert not color_bounds(capture(), color), "thumbnail visible on lock"
            capture().save(artifacts / "qhd-locked.png")
            locker.kill()
        painter.send_signal(SIGUSR1)
        time.sleep(.15)
        fail_closed = capture()
        assert fail_closed.getextrema() == ((0, 0), (0, 0), (0, 0))
        fail_closed.save(artifacts / "qhd-locked-fail-closed.png")
        result["locked_visible_pixels"] = False
        result["lock_crash_extrema"] = fail_closed.getextrema()
    (artifacts / "results.json").write_text(json.dumps(result, indent=2) + "\n")
    print(f"PASS QHD native {renderer} preview, hidden source repaint, portrait output removal and session lock")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--renderer", choices=("pixman", "gles2"), default="pixman")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.artifacts.resolve(), args.stage.resolve(), args.renderer)
