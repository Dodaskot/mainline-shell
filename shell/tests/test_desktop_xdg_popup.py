#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare XDG popup configures with eight painted rows at real output edges."""

import argparse
from contextlib import ExitStack, closing, contextmanager
import json
import os
from pathlib import Path
import re
import subprocess
import sys

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import ROOT, VirtualPointer, wait_for


OUTPUTS = ("HEADLESS-1", "HEADLESS-2", "HEADLESS-3")
TITLE = "Mainline XDG edge fixture"
COLORS = ((210, 24, 43), (18, 123, 80), (27, 70, 212), (160, 76, 195),
          (207, 97, 16), (12, 144, 158), (183, 41, 126), (117, 132, 20))
CONFIGURE = re.compile(r"xdg_popup[#@](\d+)\.configure\((-?\d+), (-?\d+), (\d+), (\d+)\)")
LAYOUT = re.compile(r"painted (\d+) (\d+) (\d+) (\d+) (\d+) (\d+)")
PROFILES = {
    "integer": ((1, 1, 1), ((0, 0), (1080, 240), (3640, 0))),
    "fractional": ((1.25, 1, 1.5), ((0, 0), (864, 80), (3424, 0))),
}


def fixture():
    import gi

    gi.require_version("Gdk", "3.0")
    gi.require_version("Gtk", "3.0")
    from gi.repository import Gdk, Gtk

    window = Gtk.Window(title=TITLE)
    window.set_default_size(420, 240)
    content = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
    content.pack_start(Gtk.Label(label="Synthetic XDG popup probe"), True, True, 0)
    button = Gtk.Button(label="QA edge menu")
    button.set_halign(Gtk.Align.END)
    button.set_size_request(180, 52)
    content.pack_end(button, False, False, 0)
    window.add(content)

    menu = Gtk.Menu()

    def draw_marker(widget, cairo, color):
        cairo.set_source_rgb(*(channel / 255 for channel in color))
        cairo.rectangle(0, 0, widget.get_allocated_width(), widget.get_allocated_height())
        cairo.fill()

    for index, color in enumerate(COLORS):
        row = Gtk.Box(spacing=8)
        marker = Gtk.DrawingArea()
        marker.set_size_request(12, 12)
        marker.set_valign(Gtk.Align.CENTER)
        marker.connect("draw", draw_marker, color)
        row.pack_start(marker, False, False, 0)
        row.pack_start(Gtk.Label(label=f"QA synthetic item {index} — abcdefghijklmnop"), False, False, 0)
        item = Gtk.MenuItem()
        item.add(row)
        menu.append(item)
    menu.show_all()

    def open_menu(widget, event):
        menu.popup_at_widget(widget, Gdk.Gravity.SOUTH_EAST, Gdk.Gravity.NORTH_WEST, event)
        return True

    def draw(window, cairo):
        allocation = button.get_allocation()
        print("painted", window.get_allocated_width(), window.get_allocated_height(),
              allocation.x, allocation.y, allocation.width, allocation.height, flush=True)

    button.connect("button-press-event", open_menu)
    window.connect_after("draw", draw)
    window.show_all()
    Gtk.main()


def fits(rect, output):
    x, y, w, h = rect
    return (output["x"] <= x and output["y"] <= y
            and x + w <= output["x"] + output["width"] and y + h <= output["y"] + output["height"])


def painted_rows(path, rect, output):
    x, y, w, h = rect
    box = output["rect"]
    with Image.open(path) as screen:
        sx, sy = screen.width / box["width"], screen.height / box["height"]
        region = screen.convert("RGB").crop((round((x - box["x"]) * sx), round((y - box["y"]) * sy),
                                             round((x + w - box["x"]) * sx), round((y + h - box["y"]) * sy)))
        pixels = dict((pixel, count) for count, pixel in region.getcolors(region.width * region.height))
    return [pixels.get(color, 0) for color in COLORS]


def build_protocol_client(runtime):
    protocols = Path(subprocess.check_output(
        ["pkg-config", "--variable=pkgdatadir", "wayland-protocols"], text=True).strip())
    code = []
    for name, xml in (("xdg-shell", protocols / "stable/xdg-shell/xdg-shell.xml"),
                      ("xdg-decoration", protocols / "unstable/xdg-decoration/xdg-decoration-unstable-v1.xml"),
                      ("wlr-layer-shell", ROOT / "ui/wayland-protocols/wlr-layer-shell-unstable-v1.xml")):
        subprocess.run(["wayland-scanner", "client-header", xml, runtime / f"{name}-client.h"], check=True)
        code.append(runtime / f"{name}.c")
        subprocess.run(["wayland-scanner", "private-code", xml, code[-1]], check=True)
    binary = runtime / "xdg-popup-fixture"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                    "-I", runtime, Path(__file__).with_name("xdg-popup-client.c"), *code,
                    "-lwayland-client", "-o", binary], check=True)
    return binary


@contextmanager
def protocol_client(binary, env, log, *args):
    with log.open("wb") as stream:
        child = subprocess.Popen([binary, *args], env=dict(env, WAYLAND_DEBUG="client"),
                                 stdin=subprocess.PIPE, stdout=stream, stderr=stream, text=True)
        try:
            yield child
        finally:
            child.stdin.close()
            try:
                child.wait(timeout=2)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait(timeout=2)


def color_box(path, color, output):
    with Image.open(path) as source:
        screen = source.convert("RGB")
    red, green, blue = ImageChops.difference(screen, Image.new("RGB", screen.size, color)).split()
    mask = ImageChops.lighter(ImageChops.lighter(red, green), blue).point([255] + [0] * 255)
    if not (box := mask.getbbox()):
        return None
    bounds = output["rect"]
    x, y = round(box[0] * bounds["width"] / screen.width), round(box[1] * bounds["height"] / screen.height)
    right, bottom = round(box[2] * bounds["width"] / screen.width), round(box[3] * bounds["height"] / screen.height)
    return [bounds["x"] + x, bounds["y"] + y, right - x, bottom - y]


def protocol_cases(case, runtime, env, out, displays, state, run, control, pointer, extent):
    binary = build_protocol_client(runtime)
    layer_color, menu_color, nested_color = (49, 76, 89), (219, 35, 89), (34, 200, 105)
    left, center, right = OUTPUTS
    data = {}

    def snapshot(label, output, color):
        image = out / f"{label}-{output}.png"
        run("grim", "-l", "1", "-o", output, image)
        return color_box(image, color, displays[output])

    def send(client, instruction):
        client.stdin.write(instruction + "\n")
        client.stdin.flush()

    def committed(log, name):
        pattern = rf"^commit {name} (-?\d+) (-?\d+) (\d+) (\d+)$"
        matches = re.findall(pattern, log, re.MULTILINE)
        return tuple(map(int, matches[-1])) if matches else None

    def window():
        return next((w for w in state()["windows"] if w["app"] == "mainline.test.xdg-popup"
                     and w["rect"]["width"]), None)

    def check_popup(client, log, label, parent, output, color, name="menu", offset=0):
        local = wait_for(lambda: committed(log.read_bytes()[offset:].decode(), name),
                         f"{label} acknowledged and committed", client)
        absolute = [parent[0] + local[0], parent[1] + local[1], *local[2:]]
        data[label] = {"output": output, "configure": local, "absolute": absolute, "painted": None}
        assert fits(absolute, displays[output]["rect"]), data[label]

        def exact_frame():
            observed = snapshot(label, output, color)
            data[label]["painted"] = observed
            if observed and all(abs(one - two) <= 1 for one, two in zip(absolute, observed)):
                return observed

        return wait_for(exact_frame, f"{label} painted at the configured bounds on {output}", client, timeout=4)

    def clear_popups(client, log):
        offset = log.stat().st_size
        send(client, "reset")
        wait_for(lambda: b"\nreset\n" in log.read_bytes()[offset:], "closed original popup hierarchy", client)
        return log.stat().st_size

    try:
        if case == "layer":
            log = out / "layer.log"
            with protocol_client(binary, env, log, right) as client:
                parent = wait_for(lambda: snapshot("layer-parent", right, layer_color), "painted layer", client)
                send(client, f"open {parent[2] - 4} {parent[3] - 4}")
                check_popup(client, log, "layer-popup", parent, right, menu_color)
            return

        control("focus-output", right if case == "transitions" else left)
        log = out / "protocol.log"
        with protocol_client(binary, env, log) as client:
            view = wait_for(window, "mapped XDG fixture", client)
            if case == "spanning":
                rect = view["rect"]
                edge = displays[center]["rect"]["x"]
                target_x = edge - rect["width"] // 2
                grab_x, grab_y = rect["x"] + 120, rect["y"] - 19
                pointer.send(f"move {grab_x} {grab_y} {extent[0]} {extent[1]}")
                pointer.send("press")
                pointer.send(f"move {target_x + 120} {grab_y + 410 - rect['y']} {extent[0]} {extent[1]}")
                pointer.send("release")
                view = wait_for(lambda: w if (w := window()) and abs(w["rect"]["x"] - target_x) <= 1 else None,
                                "one fixture spanning the left and center outputs", client)
                part = wait_for(lambda: snapshot("spanning-parent", center, layer_color),
                                "painted parent on the far side of the seam", client)
                parent = [view["rect"]["x"], part[1], view["rect"]["width"], part[3]]
                assert parent[0] < edge < parent[0] + parent[2], parent
                send(client, f"open 60 {parent[3] - 4}")
                check_popup(client, log, "spanning-left-anchor", parent, left, menu_color)
                offset = clear_popups(client, log)
                send(client, f"open {parent[2] - 4} {parent[3] - 4}")
                local = wait_for(lambda: committed(log.read_bytes()[offset:].decode(), "menu"),
                                 "spanning anchor configure", client)
                absolute = [parent[0] + local[0], parent[1] + local[1], *local[2:]]
                detected = {name: snapshot("spanning-popup", name, menu_color) for name in (left, center)}
                anchor = [parent[0] + parent[2] - 4, parent[1] + parent[3] - 4, 4, 4]
                assert fits(anchor, displays[center]["rect"]), anchor
                data["spanning"] = {"parent": parent, "anchor_rect": anchor, "anchor_output": center,
                                    "absolute": absolute, "painted": detected}
                assert fits(absolute, displays[center]["rect"]) and detected[center], data["spanning"]
                assert detected[center] == absolute and not detected[left], data["spanning"]
                return

            control("window", str(view["id"]), "maximize")
            wait_for(lambda: (current := window()) and current["maximized"] and current["output"] == right,
                     "maximized protocol fixture", client)
            area = displays[right]["rect"]

            def painted_parent():
                box = snapshot("parent", right, layer_color)
                return box if box and box[2] == area["width"] and box[3] >= area["height"] - 50 else None

            parent = wait_for(painted_parent, "committed and painted maximized parent", client)
            send(client, "open 48 48")
            original = check_popup(client, log, "initial", parent, right, menu_color)
            offset = log.stat().st_size
            send(client, f"shift {parent[2] - 4} {parent[3] - 4}")
            wait_for(lambda: "repositioned menu 41" in log.read_text(), "reposition token", client)
            moved = check_popup(client, log, "repositioned", parent, right, menu_color, offset=offset)
            assert moved != original, (original, moved)
            send(client, f"nested {moved[2] - 4} {moved[3] - 4}")
            check_popup(client, log, "nested", moved, right, nested_color, name="nested")
            run("wlr-randr", "--output", right, "--off")
            wait_for(lambda: (replacement := window()) and replacement["output"] != right,
                     "parent evacuated from disabled output", client)
            fallback = window()["output"]
            replacement = wait_for(lambda: snapshot("after-disable-parent", fallback, layer_color),
                                   "painted parent on the fallback output", client)
            observed = {name: {output: snapshot(f"after-disable-{name}", output, color)
                               for output in (left, center)}
                        for name, color in (("menu", menu_color), ("nested", nested_color))}
            data["output-disable"] = {"fallback": fallback, "painted": observed,
                                      "popup_done": [line for line in log.read_text().splitlines()
                                                     if line.startswith("done ")]}
            for popup, by_output in observed.items():
                size = data["repositioned" if popup == "menu" else "nested"]["painted"][2:]
                if any(by_output.values()):
                    assert by_output[fallback] and by_output[fallback][2:] == size, data["output-disable"]
                    assert all(bounds is None for name, bounds in by_output.items() if name != fallback), observed
            offset = clear_popups(client, log)
            send(client, f"open {replacement[2] - 4} {replacement[3] - 4}")
            check_popup(client, log, "reopened-after-disable", replacement, fallback, menu_color, offset=offset)
    finally:
        (out / "receipt.json").write_text(json.dumps(data, indent=2) + "\n")


def run_test(stage, out, profile, protocol):
    out.mkdir(parents=True, exist_ok=True)
    libdir = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text('{"theme":"daylight","animation":"off"}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(libdir), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", WLR_HEADLESS_OUTPUTS="3", WLR_RENDERER="pixman",
               GDK_BACKEND="wayland", NO_AT_BRIDGE="1", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    scales, positions = PROFILES[profile]
    with ExitStack() as stack:
        compositor = stack.enter_context(process([libdir / "mainline-compositor", "--headless-test"],
                                                  env, out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()),
                                                        None), "private Wayland", compositor)

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=6)

        def control(*cmd):
            return run(libdir / "mainline-desktop-control", *cmd)

        def state():
            return json.loads(control("state"))

        command = ["wlr-randr"]
        for output, mode, transform, scale, (x, y) in zip(
                OUTPUTS, ("1920x1080", "2560x1440", "1920x1080"), ("90", "normal", "270"), scales, positions):
            command.extend(("--output", output, "--custom-mode", mode + "@60Hz", "--transform", transform,
                            "--scale", str(scale), "--pos", f"{x},{y}"))
        run(*command)
        displays = {display["name"]: display for display in state()["outputs"]}
        width = max(r["rect"]["x"] + r["rect"]["width"] for r in displays.values())
        height = max(r["rect"]["y"] + r["rect"]["height"] for r in displays.values())
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        if protocol:
            protocol_cases(protocol, runtime, env, out, displays, state, run, control, pointer, (width, height))
            print(f"PASS XDG protocol: {protocol} ({profile})")
            return

        def window():
            return next((w for w in state()["windows"] if w["title"] == TITLE and w["rect"]["width"]), None)

        result = []
        for output in OUTPUTS:
            control("focus-output", output)
            log = out / f"{output}-client.log"
            with process([sys.executable, "-B", __file__, "--fixture"],
                         dict(env, WAYLAND_DEBUG="client"), log) as app:
                view = wait_for(window, "fixture window", app)
                if view["output"] != output:
                    control("window", str(view["id"]), "move", output)
                control("window", str(view["id"]), "maximize")
                display = displays[output]

                def committed_layout():
                    current = window()
                    if not current or not current["maximized"] or current["rect"] != display["rect"]:
                        return None
                    rect = current["rect"]
                    trace = log.read_text()
                    locations = [tuple(map(int, row)) for row in LAYOUT.findall(trace)]
                    surface = re.search(r"\.get_xdg_surface\(new id (xdg_surface[#@]\d+), (wl_surface[#@]\d+)\)", trace)
                    if not surface or not locations or locations[-1][:2] != (rect["width"], rect["height"]):
                        return None
                    geometry = f"{surface[1]}.set_window_geometry(0, 0, {rect['width']}, {rect['height']})"
                    committed_at = trace.find(geometry)
                    if committed_at >= 0 and f"{surface[2]}.commit()" in trace[committed_at:]:
                        return rect, locations[-1][2:]

                rect, (bx, by, bw, bh) = wait_for(committed_layout, f"{output} committed maximized fixture", app)
                run("grim", "-l", "1", "-o", output, out / f"{output}-before.png")
                x, y = rect["x"] + bx + bw // 2, rect["y"] + by + bh // 2
                offset = log.stat().st_size
                pointer.send(f"move {x} {y} {width} {height}")
                wait_for(lambda: re.search(rb"wl_pointer[#@]\d+\.(enter|motion)\(",
                                           log.read_bytes()[offset:]), f"{output} pointer focus", app)
                pointer.send("press")
                pointer.send("release")

                def configured():
                    configs = CONFIGURE.findall(log.read_text())
                    return tuple(map(int, configs[-1][1:])) if configs else None

                local = wait_for(configured, f"{output} popup configure", app)
                absolute = (rect["x"] + local[0], rect["y"] + local[1], *local[2:])
                contained = fits(absolute, display["rect"])
                image = out / f"{output}-menu.png"
                rows = []

                def capture():
                    nonlocal rows
                    run("grim", "-l", "1", "-o", output, image)
                    rows = painted_rows(image, absolute, display)
                    return len(rows) == len(COLORS) and all(count >= 20 for count in rows)

                if contained:
                    try:
                        wait_for(capture, f"{output} all eight menu rows visible", app, timeout=4)
                    except RuntimeError as error:
                        if app.poll() is not None:
                            raise
                        print(error, file=sys.stderr)
                else:
                    run("grim", "-l", "1", "-o", output, image)
                result.append({"output": display, "parent": rect, "click": [x, y],
                               "configure": local, "absolute": absolute, "within_output": contained,
                               "painted_row_marker_pixels": rows})

        (out / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
        assert all(r["within_output"] and len(r["painted_row_marker_pixels"]) == len(COLORS)
                   and all(n >= 20 for n in r["painted_row_marker_pixels"]) for r in result), result
    print(f"PASS {profile}: all eight popup rows visible on each of the three outputs")


if __name__ == "__main__":
    if sys.argv[1:] == ["--fixture"]:
        fixture()
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--stage", type=Path, required=True)
        parser.add_argument("--artifacts", type=Path, required=True)
        parser.add_argument("--profile", choices=PROFILES, default="integer")
        parser.add_argument("--protocol", choices=("transitions", "layer", "spanning"),
                            help="run an XDG protocol fixture; spanning probes the output of the anchor")
        args = parser.parse_args()
        run_test(args.stage.resolve(), args.artifacts.resolve(), args.profile, args.protocol)
