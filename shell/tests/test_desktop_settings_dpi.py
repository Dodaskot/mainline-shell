#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify Settings text at the same final DPI on mixed and uniform outputs."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess

from private_bus import start_private_test
from test_desktop_fractional_scale import committed_buffers, foreground_samples
from test_motion_wayland import process
from test_sway_session import wait_for


SETTINGS = "org.dodaskot.MainlineShell.Settings"
LABELS = ("Search settings", "Appearance", "Connections", "Screen", "Sound",
          "Input and navigation", "System and session")


def exercise(stage, out, reference, gpu, theme, ceramic):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text(json.dumps({
        "theme": theme, "language": 0, "animation": 5, "glass_motion": False,
    }))
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0", WLR_HEADLESS_OUTPUTS="2",
               LC_ALL="C.UTF-8", LANGUAGE="en", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    uniform = reference is not None
    with ExitStack() as stack:
        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=5)

        run("gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
            "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>")
        Atspi.init()
        root = Atspi.get_desktop(0)
        server = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"], env,
                                              out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", server)
        right, left = "HEADLESS-1", "HEADLESS-2"
        left_scale, right_x = ("2", "1280") if uniform else ("1", "2560")
        run("wlr-randr", "--output", left, "--custom-mode", "2560x1440@60Hz", "--scale", left_scale, "--pos", "0,0",
            "--output", right, "--custom-mode", "2560x1920@60Hz", "--scale", "2", "--transform", "90",
            "--pos", right_x + ",0")
        control = lib / "mainline-desktop-control"
        run(control, "focus-output", right if uniform else left)
        trace = out / "settings-wayland.log"
        material_trace = out / "settings-material.log"
        client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "settings"],
                                             dict(env, WAYLAND_DEBUG="client", MAINLINE_SHELL_SIZE="680x430",
                                                  MAINLINE_MATERIAL_TRACE=str(material_trace),
                                                  MAINLINE_MATERIAL_TEXT="ceramic" if ceramic else "normal"), trace))

        def children(node):
            node.clear_cache()
            return [child for index in range(node.get_child_count()) if (child := node.get_child_at_index(index))]

        def bounds():
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(root):
                    if app.get_process_id() != client.pid:
                        continue
                    for frame in children(app):
                        found = {}
                        for node in children(frame):
                            name = node.get_name()
                            if name not in LABELS:
                                continue
                            r = node.get_extents(Atspi.CoordType.WINDOW)
                            if r.width > 0 and r.height > 0:
                                found[name] = [r.x, r.y, r.width, r.height]
                        if all(name in found for name in LABELS):
                            return found
            except GLib.Error:
                return None

        def state():
            return json.loads(run(control, "state"))

        def sample(output, scale):
            def settled():
                view = next((w for w in state()["windows"] if w["app"] == SETTINGS and w["output"] == output), None)
                if not view:
                    return None
                log = trace.read_text()
                frames = committed_buffers(log)
                if not frames or (gpu and ("glass on the GPU:" not in log or len(frames) < 3)):
                    return None
                buffer = frames[-1]
                if buffer["preferred_scale"] != round(scale * 120):
                    return None
                logical = (view["rect"]["width"], view["rect"]["height"])
                if logical != (680, 430) or buffer["shm"] != tuple(int(extent * scale + 0.5) for extent in logical):
                    return None
                controls = bounds()
                return (view, buffer, controls) if controls else None

            view, buffer, controls = wait_for(settled, f"Settings on {output}, scale {scale}", client, timeout=16)
            assert controls["Search settings"][2:] == [588, 40], controls
            assert all(controls[name][2:] == [288, 60] for name in LABELS[1:]), controls
            return {"window": view, "buffer": buffer, "controls": controls}

        phases = {}
        if not uniform:
            phases["100"] = sample(left, 1)
            window_id = str(phases["100"]["window"]["id"])
            run("wlr-randr", "--output", right, "--scale", "1.25")
            run(control, "window", window_id, "move", right)
            phases["125"] = sample(right, 1.25)
            run("wlr-randr", "--output", right, "--scale", "1.5")
            phases["150"] = sample(right, 1.5)
            run("wlr-randr", "--output", right, "--scale", "2")
        phases["200"] = sample(right, 2)
        final = phases["200"]
        view, controls = final["window"], final["controls"]
        assert all(sample["controls"] == controls for sample in phases.values()), phases
        output = next(o for o in state()["outputs"] if o["name"] == right)
        screenshot = out / "settings.png"
        run("grim", "-l", "1", "-o", right, screenshot)
        regions = {}
        for name, (x, y, w, h) in controls.items():
            label_start = 38 if name == "Search settings" else 56
            regions[name] = (2 * (x + label_start), 2 * (y + h // 2 - 12),
                             2 * (x + (170 if name == "Search settings" else 252)), 2 * (y + h // 2 + 12))
        expected_ink = {(2 * (x + (44 if name == "Search settings" else 60)), 2 * y, 2 * h): name
                        for name, (x, y, _, h) in controls.items()}
        ink = {}
        ink_scales = set()
        for line in material_trace.read_text().splitlines():
            if line.startswith("settings-foreground "):
                _, x, y, width, height, scale, face, digest = line.split()
                ink_scales.add(float(scale))
                if float(scale) != 2:
                    continue
                name = expected_ink.get((int(x), int(y), int(height)))
                if name:
                    ink[name] = {"rect": list(map(int, (x, y, width, height))), "face": face, "sha256": digest}
        assert {int(phase) / 100 for phase in phases} <= ink_scales, ink_scales
        assert set(ink) == set(LABELS) and all(part["face"] == ("ceramic" if ceramic else "normal")
                                               for part in ink.values()), ink
        return {"gpu": gpu, "theme": theme, "ceramic": ceramic, "output": output, "phases": phases,
                "controls": controls, "regions": regions, "ink": ink, "ink_scales": sorted(ink_scales)}


def painted_samples(result, image):
    return foreground_samples(image, result["phases"]["200"]["window"]["rect"], result["output"]["rect"],
                              result["regions"], light_ink=result["theme"] != "daylight", coverage=0.8)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--reference", type=Path, help="result.json from the mixed-output run")
    parser.add_argument("--gpu", action="store_true")
    parser.add_argument("--ceramic", action="store_true")
    parser.add_argument("--theme", choices=("daylight", "graphite", "aurora", "amoled"), default="daylight")
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    receipt = args.artifacts / "result.json"
    result = exercise(args.stage.resolve(), args.artifacts.resolve(), args.reference,
                      args.gpu, args.theme, args.ceramic)
    samples = painted_samples(result, args.artifacts / "settings.png")
    if args.reference:
        reference = json.loads(args.reference.read_text())
        previous = painted_samples(reference, args.reference.with_name("settings.png"))
        # Live glass changes a few marginal pixels around glyphs. Compare spatial overlap
        # in the actual capture and require the generated full-resolution masks to match exactly.
        overlap = {name: sum(a & b for a, b in zip(mask, previous[name])) /
                   sum(a | b for a, b in zip(mask, previous[name])) for name, mask in samples.items()}
        result["painted_overlap"] = overlap
        assert min(overlap.values()) >= (0.90 if args.gpu else 1.0), overlap
        for key in ("theme", "gpu", "ceramic", "controls", "ink"):
            assert result[key] == reference[key], (key, result[key], reference[key])
    receipt.write_text(json.dumps(result, indent=2) + "\n")
