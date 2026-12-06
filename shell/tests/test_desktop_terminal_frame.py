#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify the renderer Terminal window's frame, glass and PTY geometry on an isolated Wayland output."""

import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from PIL import Image

from private_bus import start_private_test
from test_desktop_fractional_scale import committed_buffers, foreground_samples
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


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
print("Terminal frame probe: live PTY", flush=True)
if os.environ.get("MAINLINE_PTY_DENSITY"):
    print("Unicode: Київ • café", flush=True)
    print("┌────┐ ╞════╡", flush=True)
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


def exercise(stage, artifacts, mode, scale, theme, density=False, reference=None, density_gpu=False,
             transfer=False):
    lib = stage / "lib/mainline-shell"
    artifacts.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="term-frame-", dir=os.environ["XDG_RUNTIME_DIR"]) as private, ExitStack() as stack:
        runtime = Path(private)
        config = runtime / "config" / "mainline-shell"
        config.mkdir(parents=True)
        settings = {"theme": theme, "effects": 2, "animation": 5}
        if density:
            settings.update(glass_gpu=density_gpu, glass_motion=False)
        (config / "settings.json").write_text(json.dumps(settings))
        pty = runtime / "pty"
        pty.write_text(PTY_FIXTURE)
        pty.chmod(0o700)
        colour = runtime / "background"
        colour.write_text("#172c53")
        proof = runtime / "pty-size"
        env = dict(os.environ, XDG_RUNTIME_DIR=private, HOME=private, XDG_CONFIG_HOME=str(config.parent),
                   XDG_CACHE_HOME=str(runtime / "cache"), XDG_DATA_HOME=str(runtime / "data"),
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
                   MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_PTY_PROOF=str(proof),
                   PYTHONPATH=str(lib), WLR_HEADLESS_OUTPUTS="2" if density else "1", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
                   PYTHONFAULTHANDLER="1", LC_ALL="C.UTF-8", LANGUAGE="en")
        if density:
            env.update(MAINLINE_PTY_DENSITY="1", MAINLINE_SHELL_SIZE="880x700")
            env.update(MAINLINE_SHELL_GPU=str(lib / 'glass_gpu') if density_gpu else '0', MAINLINE_SHELL_PROFILE='1')
        env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                             env, artifacts / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((s.name for s in runtime.glob("wayland-*") if s.is_socket()), None),
                                          "private output", server)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        control = lib / "mainline-desktop-control"
        if density:
            run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1920x2560@60Hz", "--scale", "2", "--pos", "0,0",
                "--output", "HEADLESS-2", "--custom-mode", "2560x1440@60Hz", "--scale", "2" if reference else "1",
                "--pos", "960,0")
            run(control, "focus-output", "HEADLESS-1")
        else:
            run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", f"{mode}@60Hz", "--scale", str(scale))
            stack.enter_context(process([sys.executable, "-B", "-c", BACKGROUND_FIXTURE, colour],
                                        env, artifacts / "background.log"))
        terminal_env = dict(env, SHELL=str(pty))
        if density:
            terminal_env['WAYLAND_DEBUG'] = 'client'
        terminal = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "terminal",
                                                "--directory", runtime], terminal_env,
                                               artifacts / "terminal.log"))

        def window():
            return next((entry for entry in json.loads(run(control, "state"))["windows"]
                         if entry["pid"] == terminal.pid and entry["rect"]["width"] > 0), None)

        def capture(name, output_name="HEADLESS-1"):
            path = artifacts / f"{name}.png"
            options = ("-o", output_name) if density else ("-s", "1")
            run("grim", *options, path)
            with Image.open(path) as frame:
                return frame.convert("RGB")

        def synchronized_metrics(condition):
            """The PTY's size as the shell's program reads it (columns, rows), once CONDITION holds."""
            if proof.is_file():
                state = {"grid": list(map(int, proof.read_text().split()))}
                if condition(state):
                    return state
            return None

        floating = wait_for(window, "visible Terminal window", terminal)
        assert floating["app"] == "org.dodaskot.MainlineShell.Terminal", floating
        wait_for(lambda: window()["title"] == "Live PTY title", "real OSC title in Wayland metadata", terminal)
        before = wait_for(lambda: synchronized_metrics(lambda state: state["grid"][0] >= 60 and state["grid"][1] >= 18),
                          "initial grid allocated and reflected in PTY", terminal)
        if density:
            def presented_grid(numerator=240, after=0):
                trace = (artifacts / "terminal.log").read_text()
                painted = set(re.findall(r'^shell-profile terminal frame=(\d+) ', trace, re.M))
                if density_gpu:
                    painted.intersection_update(re.findall(r'^shell-profile glass frame=(\d+) ', trace, re.M))
                presented = painted.intersection(re.findall(r'^shell-profile presented frame=(\d+) ', trace, re.M))
                frames = committed_buffers(trace)
                if len(frames) <= after or str(len(frames)) not in presented:
                    return None
                desired = (880 * numerator // 120, 700 * numerator // 120)
                if frames and frames[-1] == {'preferred_scale': numerator, 'shm': desired,
                                              'buffer_scale': 1, 'destination': (880, 700)}:
                    return frames[-1]

            buffer = wait_for(presented_grid, "200% Terminal buffer", terminal)
            entry = window()
            assert entry['output'] == 'HEADLESS-1'
            bounds = json.loads(run(control, "state"))["outputs"]
            output = next(o["rect"] for o in bounds if o["name"] == "HEADLESS-1")
            rect = entry["rect"]
            width = max(o['rect']['x']+o['rect']['width'] for o in bounds)
            height = max(o['rect']['y']+o['rect']['height'] for o in bounds)
            pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

            def move(x, y):
                pointer.send(f'move {rect["x"]+x} {rect["y"]+y} {width} {height}')

            def commits():
                return len(committed_buffers((artifacts / "terminal.log").read_text()))

            def click_and_paint(x, y, prefix=''):
                move(x, y)
                count = commits()
                pointer.send(prefix+'press')
                pointer.send(prefix+'release')
                wait_for(lambda: commits() > count, 'Terminal submits a frame after pointer input', terminal)

            capture('terminal-ink')
            menu_x, menu_y = 64, 168
            regions = {'Caption': [110, 22, 370, 78], 'Terminal icon': [32, 20, 88, 76],
                       'PTY grid': [40, 112, 755, 249],
                       'New window': [2*v for v in (menu_x+17, menu_y+130, menu_x+180, menu_y+159)]}

            def painted_menu(name, output_name, display_scale):
                capture(name, output_name)
                area = [round(edge * display_scale / 2) for edge in regions['New window']]
                try:
                    return foreground_samples(artifacts / f'{name}.png', rect, output,
                                              {'New window': area}, light_ink=theme != 'daylight',
                                              coverage=.70, output_scale=display_scale)
                except AssertionError:
                    return None

            def zoom_cycle(label, target, display_scale):
                def menu_visible(suffix):
                    return painted_menu(f'{label}-{suffix}', target, display_scale)

                click_and_paint(menu_x, menu_y, 'right-')
                wait_for(lambda: menu_visible('menu'), f'visible New window row in {label} context menu', terminal)
                # The PTY may report a different geometry before the final-scale frame appears.
                normal = synchronized_metrics(lambda state: state['grid'][0] >= 60 and state['grid'][1] >= 18)
                assert normal, (label, 'PTY geometry after the final-scale frame')
                click_and_paint(menu_x+100, menu_y+6+4*40+20)  # Larger text.
                larger = wait_for(lambda: synchronized_metrics(lambda state: state['grid'][0] < normal['grid'][0]),
                                  f'{label} context menu zooms the PTY', terminal)
                wait_for(lambda: not menu_visible('after-zoom'), f'zoom closes the painted {label} menu', terminal)
                click_and_paint(menu_x, menu_y, 'right-')
                wait_for(lambda: menu_visible('menu-after-zoom'), f'{label} context menu visibly reopens', terminal)
                click_and_paint(menu_x+100, menu_y+6+6*40+20)  # Normal size.
                try:
                    wait_for(lambda: synchronized_metrics(lambda state: state['grid'] == normal['grid']),
                             f'zoom reset restores the {label} PTY', terminal)
                except RuntimeError as error:
                    capture(f'{label}-zoom-reset-timeout', target)
                    raise AssertionError('PTY size after reset', normal, larger, proof.read_text()) from error
                return {'grid': normal['grid'], 'zoomed_grid': larger['grid']}

            evidence = {'window': rect, 'output': output, 'buffer': buffer, 'regions': regions,
                        'theme': theme, 'gpu': density_gpu, **zoom_cycle('terminal', 'HEADLESS-1', 2)}
            if transfer:
                window_id = str(entry['id'])
                other = 'HEADLESS-2'
                primary = 'HEADLESS-1'
                evidence['transfer'] = {}
                phases = ((other, 150, ('wlr-randr', '--output', other, '--scale', '1.25'),
                           (control, 'window', window_id, 'move', other)),
                          (other, 180, ('wlr-randr', '--output', other, '--scale', '1.5')),
                          (other, 120, ('wlr-randr', '--output', other, '--scale', '1')),
                          (primary, 240, ('wlr-randr', '--output', other, '--off')))
                for target, numerator, *commands in phases:
                    label = str(numerator * 100 // 120)
                    recorded = commits()
                    for command in commands:
                        run(*command)
                    entry = wait_for(lambda: (current := window()) and current['output'] == target and current,
                                     f'Terminal moved to {target}', terminal)
                    assert str(entry['id']) == window_id and entry['title'] == 'Live PTY title'
                    buffer = wait_for(lambda: presented_grid(numerator, recorded),
                                      f'{label}% Terminal buffer presented', terminal)
                    rect = entry['rect']
                    bounds = [o for o in json.loads(run(control, 'state'))['outputs'] if o['active']]
                    output = next(o['rect'] for o in bounds if o['name'] == target)
                    width = max(o['rect']['x']+o['rect']['width'] for o in bounds)
                    height = max(o['rect']['y']+o['rect']['height'] for o in bounds)
                    capture(f'{label}-ink', target)
                    evidence['transfer'][label] = {'window': rect, 'output': output, 'buffer': buffer,
                                                   'output_name': target, 'active_outputs': [o['name'] for o in bounds],
                                                   **zoom_cycle(label, target, numerator / 120)}
                restored = evidence['transfer']['200']
                assert restored['active_outputs'] == [primary] and restored['grid'] == evidence['grid']
                run('wlr-randr', '--output', other, '--on', '--custom-mode', '2560x1440@60Hz',
                    '--scale', '1.25', '--pos', '960,0')
                evidence['active_after_reconnect'] = [o['name'] for o in json.loads(run(control, 'state'))['outputs']
                                                      if o['active']]
                assert set(evidence['active_after_reconnect']) == {primary, other}
                present = window()
                assert str(present['id']) == window_id and present['title'] == 'Live PTY title'
                high_canvas = 'canvas density 2.0x (outputs)' in (artifacts / 'terminal.log').read_text()
                assert high_canvas == bool(reference), 'test requires different initial canvas densities'
            if reference:
                earlier = json.loads(reference.read_text())
                assert (evidence['theme'], evidence['gpu']) == (earlier['theme'], earlier['gpu'])
                assert evidence['grid'] == earlier['grid'] and evidence['zoomed_grid'] == earlier['zoomed_grid']
                assert regions == earlier['regions']
                def compared_ink(label, state, peer, display_scale):
                    assert all(state['window'][axis] - state['output'][axis] ==
                               peer['window'][axis] - peer['output'][axis] for axis in ('x', 'y'))
                    scores = {}
                    for role, bounds in regions.items():
                        area = [round(edge * display_scale / 2) for edge in bounds]
                        shot = f'{label}-menu.png' if role == 'New window' else f'{label}-ink.png'
                        a, b = [foreground_samples(path, receipt['window'], receipt['output'], {role: area},
                                                   light_ink=theme != 'daylight', coverage=.70,
                                                   output_scale=display_scale)[role]
                                for path, receipt in ((artifacts / shot, state), (reference.with_name(shot), peer))]
                        scores[role] = sum(x & y for x, y in zip(a, b)) / sum(x | y for x, y in zip(a, b))
                    return scores

                evidence['painted_overlap'] = compared_ink('terminal', evidence, earlier, 2)
                if transfer:
                    for label, phase in evidence['transfer'].items():
                        peer = earlier['transfer'][label]
                        assert phase['grid'] == peer['grid'] and phase['zoomed_grid'] == peer['zoomed_grid']
                        assert json.dumps(phase['buffer'], sort_keys=True) == json.dumps(peer['buffer'], sort_keys=True)
                        phase['painted_overlap'] = compared_ink(label, phase, peer, int(label) / 100)
            (artifacts / 'result.json').write_text(json.dumps(evidence, indent=2)+'\n')
            if reference:
                assert min(evidence['painted_overlap'].values()) >= .94, evidence['painted_overlap']
                assert all(min(phase['painted_overlap'].values()) >= .94
                           for phase in evidence.get('transfer', {}).values()), evidence['transfer']
            return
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
        assert "desktop_terminal" not in (artifacts / "terminal.log").read_text()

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
    parser.add_argument("--density", action="store_true", help="Capture Terminal at 2× with a mixed-scale second output")
    parser.add_argument("--density-reference", type=Path, help="Compare uniform 2× outputs to a mixed-scale result.json")
    parser.add_argument("--density-gpu", action="store_true", help="Verify a presented GPU glass frame in the density test")
    parser.add_argument("--density-transfer", action="store_true", help="Move the same Terminal across outputs at four scales")
    args = parser.parse_args()
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.mode, args.scale, args.theme,
             args.density or args.density_gpu or args.density_transfer or bool(args.density_reference),
             args.density_reference, args.density_gpu, args.density_transfer)
