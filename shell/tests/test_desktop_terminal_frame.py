#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify Terminal frame clipping and PTY geometry on an isolated Wayland output."""

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


TERMINAL_FIXTURE = """
import json
from pathlib import Path
import sys

from desktop_terminal import Terminal
from gi.repository import GLib, Gtk

work = Path(sys.argv[1])
app = Terminal(str(work))
app.shell = str(work / "pty")

def metrics():
    if not app.term or not app.window.get_mapped():
        return True
    header = app.window.get_titlebar()
    buttons = [
        [child.get_allocated_width(), child.get_allocated_height()]
        for child in header.get_children()
        if child.get_style_context().has_class("ml-caption-button")
    ]
    output = work / "widgets"
    temporary = output.with_suffix(".tmp")
    temporary.write_text(json.dumps({
        "caption": header.get_allocated_height(),
        "caption_text": [child.get_text() for child in header.get_children()
                         if isinstance(child, Gtk.Label) and child.get_visible()],
        "buttons": buttons,
        "cell": [app.term.get_char_width(), app.term.get_char_height()],
        "grid": [app.term.get_column_count(), app.term.get_row_count()],
    }))
    temporary.replace(output)
    return True

GLib.timeout_add(70, metrics)
sys.exit(app.run(["mainline-terminal"]))
"""

PTY_FIXTURE = """#!/usr/bin/env python3
import os
from pathlib import Path
import signal
import time

changed = True

def resize(*_):
    global changed
    changed = True

def dimensions():
    p = Path(os.environ["MAINLINE_PTY_PROOF"])
    temporary = p.with_suffix(".tmp")
    columns, rows = os.get_terminal_size(0)
    temporary.write_text(f"{columns} {rows}")
    temporary.replace(p)

print(f"{chr(27)}]0;Live PTY title{chr(7)}", end="")
print("VTE frame probe: live PTY", flush=True)
signal.signal(signal.SIGWINCH, resize)
while True:
    if changed:
        changed = False
        dimensions()
    time.sleep(.025)
"""

BACKGROUND_FIXTURE = """
from pathlib import Path
import sys

import gi
gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
gi.require_version("GtkLayerShell", "0.1")
from gi.repository import Gdk, GLib, Gtk, GtkLayerShell as Layer

source = Path(sys.argv[1])
output = Gdk.Display.get_default().get_monitor(0)
window = Gtk.Window(decorated=False)
Layer.init_for_window(window)
Layer.set_namespace(window, "terminal-frame-background")
Layer.set_monitor(window, output)
Layer.set_layer(window, Layer.Layer.BACKGROUND)
for edge in (Layer.Edge.TOP, Layer.Edge.BOTTOM, Layer.Edge.LEFT, Layer.Edge.RIGHT):
    Layer.set_anchor(window, edge, True)
Layer.set_exclusive_zone(window, 0)
contents = Gtk.DrawingArea()
window.add(contents)
last = None
paint = Gdk.RGBA()

def background(_widget, context):
    context.set_source_rgba(paint.red, paint.green, paint.blue, paint.alpha)
    context.paint()
    return False

contents.connect("draw", background)

def update():
    global last
    colour = source.read_text().strip()
    if colour != last:
        assert paint.parse(colour)
        contents.queue_draw()
        last = colour
    return True

update()
GLib.timeout_add(50, update)
window.show_all()
Gtk.main()
"""


def exercise(stage, artifacts, mode, scale, theme):
    lib = stage / "lib/mainline-shell"
    artifacts.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="vte-frame-", dir=os.environ["XDG_RUNTIME_DIR"]) as private, ExitStack() as stack:
        runtime = Path(private)
        config = runtime / "config" / "mainline-shell"
        config.mkdir(parents=True)
        (config / "settings.json").write_text(json.dumps({"theme": theme, "effects": 2, "animation": 5}))
        pty = runtime / "pty"
        pty.write_text(PTY_FIXTURE)
        pty.chmod(0o700)
        colour = runtime / "background"
        colour.write_text("#172c53")
        proof = runtime / "pty-size"
        widgets = runtime / "widgets"
        env = dict(os.environ, XDG_RUNTIME_DIR=private, HOME=private, XDG_CONFIG_HOME=str(config.parent),
                   XDG_CACHE_HOME=str(runtime / "cache"), XDG_DATA_HOME=str(runtime / "data"),
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
                   MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_PTY_PROOF=str(proof),
                   PYTHONPATH=str(lib), WLR_HEADLESS_OUTPUTS="1", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
                   PYTHONFAULTHANDLER="1", LC_ALL="C.UTF-8", LANGUAGE="en")
        env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((s.name for s in runtime.glob("wayland-*") if s.is_socket()), None),
                                          "private output", server)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        control = lib / "mainline-desktop-control"
        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{mode}@60Hz", "--scale", str(scale))
        stack.enter_context(process([sys.executable, "-B", "-c", BACKGROUND_FIXTURE, colour],
                                    env, artifacts / "background.log"))
        terminal = stack.enter_context(process([sys.executable, "-B", "-c", TERMINAL_FIXTURE, runtime],
                                               env, artifacts / "terminal.log"))

        def window():
            return next((entry for entry in json.loads(run(control, "state"))["windows"]
                         if entry["pid"] == terminal.pid and entry["rect"]["width"] > 0), None)

        def capture(name):
            path = artifacts / f"{name}.png"
            run("grim", "-s", "1", path)
            with Image.open(path) as frame:
                return frame.convert("RGB")

        def synchronized_metrics(condition):
            if widgets.is_file() and proof.is_file():
                state = json.loads(widgets.read_text())
                if condition(state) and state["grid"] == list(map(int, proof.read_text().split())):
                    return state
            return None

        floating = wait_for(window, "visible VTE terminal", terminal)
        wait_for(lambda: window()["title"] == "Live PTY title", "real OSC title in Wayland metadata", terminal)
        before = wait_for(lambda: synchronized_metrics(lambda state: len(state["buttons"]) == 3),
                          "initial grid allocated and reflected in PTY", terminal)
        expected_a, expected_b = (23, 44, 83), (169, 99, 65)
        first = wait_for(lambda: frame if (frame := capture("floating-navy")).getpixel((2, 2)) == expected_a else None,
                         "composited first backdrop", terminal)
        replacement = colour.with_suffix(".tmp")
        replacement.write_text("#a96341")
        replacement.replace(colour)
        second = wait_for(lambda: frame if (frame := capture("floating-copper")).getpixel((2, 2)) == expected_b else None,
                          "composited replacement backdrop", terminal)
        box = floating["rect"]
        corner = (box["x"] + 1, box["y"] + 1)
        center = (box["x"] + box["width"] // 2, box["y"] + box["height"] // 2)

        def delta(point):
            a, b = first.getpixel(point), second.getpixel(point)
            return max(abs(one - two) for one, two in zip(a, b))

        def corner_to_backdrop(frame, rect):
            corner = frame.getpixel((rect["x"] + 2, rect["y"] + 2))
            edge = frame.getpixel((rect["x"] + 30, rect["y"] + 2))
            assert max(abs(value - reference) for value, reference in zip(edge, expected_b)) > 40, edge
            return max(abs(value - reference) for value, reference in zip(corner, expected_b))

        left, top = box["x"] + 2, box["y"] + 2
        right, bottom = box["x"] + box["width"] - 3, box["y"] + box["height"] - 3
        corner_deltas = [delta(point) for point in ((left, top), (right, top), (left, bottom), (right, bottom))]
        assert min(corner_deltas) > 70, ("all floating corners reveal the backdrop", corner_deltas)
        if theme == "daylight":
            assert 12 < delta(center) < 90, ("glass body follows the changing backdrop", delta(center))
        else:
            assert delta(center) <= 2, ("dark terminal keeps its body color", delta(center))
        assert first.getpixel(center) != expected_a and second.getpixel(center) != expected_b

        run(control, "window", str(floating["id"]), "maximize")
        wait_for(lambda: window()["rect"]["height"] > box["height"], "maximized terminal", terminal)
        maximized = wait_for(lambda: synchronized_metrics(
            lambda state: all(a > b for a, b in zip(state["grid"], before["grid"]))),
            "maximized terminal gets more PTY rows and columns", terminal)
        maximized_corner = corner_to_backdrop(capture("maximized"), window()["rect"])
        run(control, "window", str(floating["id"]), "maximize")
        wait_for(lambda: window()["rect"] == box, "restored terminal geometry", terminal)
        restored = wait_for(lambda: synchronized_metrics(lambda state: state["grid"] == before["grid"]),
                            "restored initial PTY size", terminal)
        capture("restored")
        run(control, "window", str(floating["id"]), "snap-left")
        wait_for(lambda: window()["snap"] == "left", "snapped terminal", terminal)
        snapped = wait_for(lambda: synchronized_metrics(lambda state: state["grid"] != before["grid"]),
                           "snapped terminal reports its new PTY size", terminal)
        snapped_corner = corner_to_backdrop(capture("snapped"), window()["rect"])
        if theme == "daylight":
            assert max(maximized_corner, snapped_corner) < 30, (maximized_corner, snapped_corner)
        for state in (before, maximized, restored, snapped):
            assert state["caption"] == 48 and state["buttons"] == [[40, 40]] * 3, state
            assert state["caption_text"] == ["Terminal"], state
            assert state["cell"] == before["cell"], state
        assert "Theme parsing error" not in (artifacts / "terminal.log").read_text()

    evidence = {"output": mode, "scale": scale, "theme": theme, "floating": before, "maximized": maximized,
                "restored": restored, "snapped": snapped, "corner_delta": delta(corner), "glass_body_delta": delta(center),
                "floating_corner_deltas": corner_deltas,
                "corner_error_from_backdrop": {"maximized": maximized_corner, "snapped": snapped_corner}}
    (artifacts / "result.json").write_text(json.dumps(evidence, indent=2) + "\n")
    print(json.dumps(evidence))


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", required=True, type=Path)
    parser.add_argument("--artifacts", required=True, type=Path)
    parser.add_argument("--mode", default="2560x1440")
    parser.add_argument("--scale", default=1.0, type=float)
    parser.add_argument("--theme", choices=("daylight", "aurora", "graphite", "amoled"), default="daylight")
    args = parser.parse_args()
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.mode, args.scale, args.theme)
