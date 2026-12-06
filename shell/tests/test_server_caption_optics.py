#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify server decoration glyphs in the actual GLES Wayland composition."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import tempfile
import time

from PIL import Image, ImageChops

from test_desktop_decoration import build_client
from test_motion_wayland import process
from test_sway_session import ROOT, VirtualPointer, wait_for


def exercise(artifacts, compositor, render_node):
    log = artifacts / "compositor.log"
    minimize_pattern = re.compile(r"caption glass gtk-caption-minimize (\d+)x\d+ scale=([\d.]+)"
                                  r" transform=(\d+) hover=([\d.]+) contact=([\d.]+)")
    with tempfile.TemporaryDirectory(prefix="ml-cap-") as directory, ExitStack() as stack:
        runtime = Path(directory)
        settings = runtime / "mainline-shell/settings.json"
        settings.parent.mkdir()
        prefs = {"theme": "daylight", "effects": 2, "animation": 1, "glass_gpu": True}

        def update(**values):
            prefs.update(values)
            tmp = settings.with_suffix(".tmp")
            tmp.write_text(json.dumps(prefs))
            tmp.replace(settings)

        update()
        env = dict(os.environ, HOME=directory, XDG_CONFIG_HOME=directory, XDG_RUNTIME_DIR=directory,
                   WLR_HEADLESS_OUTPUTS="1", WLR_RENDERER="gles2", WLR_RENDER_DRM_DEVICE=str(render_node),
                   MAINLINE_SHELL_GPU="1", MAINLINE_SCENE_GLASS="1", MAINLINE_TRACE_CAPTION_GLASS="1",
                   MAINLINE_MATERIAL_ASSETS=str(ROOT / "ui/materials"), NO_AT_BRIDGE="1")
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "DBUS_SESSION_BUS_ADDRESS",
                    "MAINLINE_SHELL_SESSION_PROFILE", "MAINLINE_TEST_RESTRICT_SCREENSHOT"):
            env.pop(key, None)
        fixture = build_client(runtime)
        server = stack.enter_context(process([compositor, "--headless-test"], env, log))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private display", server)
        control = compositor.with_name("mainline-desktop-control")

        def run(*cmd):
            return subprocess.check_output(cmd, env=env, timeout=6)

        def state():
            return json.loads(run(control, "state"))

        def window(identity):
            return next((row for row in state()["windows"] if row["app"] == identity), None)

        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "1200x900@60Hz", "--scale", "1.25")
        pattern = stack.enter_context(process([fixture, "--stripes", "maximized"], env, artifacts / "backing.log"))
        wait_for(lambda: window("org.example.GlassFixture"), "real striped lower window", pattern)
        app = "org.mainline.CaptionOptics"
        stack.enter_context(process(["foot", "-o", "csd.preferred=server", "-w", "480x320",
                                     "-a", app, "sleep", "180"], env, artifacts / "foot.log"))
        wait_for(lambda: window(app), "server-decorated window", server)
        wait_for(lambda: "Live server caption icons via shared Recovery glass" in log.read_text(),
                 "shared shader in the actual compositor render pass", server)
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def caption_center():
            rect = window(app)["rect"]
            return rect["x"] + rect["width"] - 95, rect["y"] - 19

        def move(x, y):
            rect = state()["outputs"][0]["rect"]
            pointer.send(f"move {x} {y} {rect['width']} {rect['height']}")

        def capture(name, center=None):
            x, y = center or caption_center()
            path = artifacts / f"{name}.png"
            run("grim", "-g", f"{x - 13},{y - 13} 26x26", "-l", "0", path)
            with Image.open(path) as image:
                return image.convert("RGB")

        def changed(before, after):
            image = ImageChops.difference(before, after)
            red, green, blue = image.split()
            return image.width * image.height - ImageChops.lighter(ImageChops.lighter(red, green), blue).histogram()[0]

        def series(phase):
            images = []
            started = time.monotonic()
            for i in range(12):
                shot = f"{phase}-{i:02}"
                image = capture(shot)
                images.append((shot + ".png", time.monotonic() - started, image.tobytes()))
            return images

        def repaint_same_backing():
            time.sleep(.26)
            for _ in range(2):
                pattern.send_signal(signal.SIGUSR1)
                time.sleep(.18)

        def pose():
            matches = minimize_pattern.findall(log.read_text())
            return tuple(map(float, matches[-1])) if matches else (0, 0, 0, 0, 0)

        time.sleep(.36)
        rest = capture("daylight-rest")
        x, y = caption_center()
        move(x, y)
        hover_series = series("hover")
        wait_for(lambda: pose()[3] > .95, "animated hover reached full light", server)
        hover = capture("daylight-hover")
        pointer.send("press")
        press_series = series("press")
        wait_for(lambda: pose()[4] > .95, "animated contact reached full compression", server)
        down = capture("daylight-pressed")
        move(x - 45, y + 56)
        pointer.send("release")
        release_series = series("release")
        wait_for(lambda: pose()[3:] == (0, 0), "contact and hover returned to rest", server)
        released = capture("daylight-released")
        assert not window(app)["hidden"]
        counts = {"hover": changed(rest, hover), "press": changed(hover, down),
                  "release": changed(rest, released)}
        assert counts["hover"] > 15 and counts["press"] > 15 and counts["release"] == 0, counts
        sequences = [hover_series, press_series, release_series]
        unique = [len({sample[2] for sample in sequence}) for sequence in sequences]
        assert all(count >= 3 for count in unique), unique
        (artifacts / "capture-times.json").write_text(json.dumps([
            [{"file": name, "elapsed_s": time_s} for name, time_s, _ in seq] for seq in sequences
        ], indent=2) + "\n")
        poses = re.findall(r"caption glass gtk-caption-minimize .* hover=([\d.]+) contact=([\d.]+)",
                           log.read_text())
        assert len({float(v) for v, _ in poses if 0 < float(v) < 1}) >= 3, poses
        assert len({float(v) for _, v in poses if 0 < float(v) < 1}) >= 3, poses

        pattern.send_signal(signal.SIGUSR1)
        time.sleep(.30)
        repaint = capture("daylight-real-backing-repaint")
        counts["lower_scene"] = changed(released, repaint)
        assert counts["lower_scene"] > 60, counts

        for theme in ("aurora", "amoled"):
            update(theme=theme, glass_light=45, glass_mirror=True)
            repaint_same_backing()
            current = capture(f"{theme}-light-45")
            update(glass_light=270)
            repaint_same_backing()
            turned = capture(f"{theme}-light-270")
            counts[f"{theme}_light"] = changed(current, turned)
            assert counts[f"{theme}_light"] > 10, counts

        update(animation=5, glass_mirror=False)
        repaint_same_backing()
        reflections = capture("amoled-reflections-off")
        counts["reflections_off"] = changed(turned, reflections)
        assert counts["reflections_off"] > 10, counts
        initial = len(log.read_text())
        move(*caption_center())
        wait_for(lambda: pose()[3] == 1, "reduced motion applies hover immediately", server)
        reduced = [float(entry[3]) for entry in minimize_pattern.findall(log.read_text()[initial:])]
        assert reduced and all(value in (0, 1) for value in reduced), reduced
        x, y = caption_center()
        move(x + 36, y)
        pointer.send("press")
        pointer.send("release")
        wait_for(lambda: window(app)["maximized"], "the optical maximize key still activates", server)
        wait_for(lambda: "caption glass gtk-caption-restore" in log.read_text(), "canonical Restore mask", server)
        x, y = caption_center()
        capture("amoled-restore-key", (x + 36, y))
        move(x + 36, y)
        pointer.send("press")
        pointer.send("release")
        wait_for(lambda: not window(app)["maximized"], "the optical restore key still activates", server)
        run("wlr-randr", "--output", "HEADLESS-1", "--transform", "90", "--scale", "1.5")
        wait_for(lambda: pose()[1:3] == (1.5, 1), "rotated fractional output uses the same masks", server)
        capture("amoled-rotated-150")
        assert "Server caption optics unavailable" not in log.read_text()
        return {"renderer": str(render_node), "changed_pixels": counts,
                "hover_contact_recorded": True, "distinct_captures": unique, "rotated_scale": pose()[1:3],
                "exact_source_glyphs": ["minimize", "maximize", "restore", "close"]}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--compositor", type=Path, default=ROOT / "compositor/mainline-compositor")
    parser.add_argument("--drm-device", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    result = exercise(args.artifacts.resolve(), args.compositor.resolve(), args.drm_device)
    (args.artifacts / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
