#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Measure live lower-surface blur with native renderer and fallback controls."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import signal
import statistics
import subprocess
import sys
import time

from PIL import Image, ImageChops, ImageStat

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


OUTPUT = "HEADLESS-1"
PATTERN_APP = "org.example.GlassFixture"
COLORS = (((.04, .18, .64), (.92, .08, .1)), ((.08, .8, .14), (.85, .7, .07)))


def fixture(maximize=True):
    from test_desktop_decoration import build_client
    client = build_client(Path(os.environ["XDG_RUNTIME_DIR"]))
    os.execl(client, client, "--stripes", "maximized" if maximize else "floating")


def contrast(frame, x, y, width):
    pixels = [frame.getpixel((column, y))[0] for column in range(x, x + width)]
    return statistics.mean(abs(right - left) for left, right in zip(pixels, pixels[1:]))

def crop_delta(first, second, box):
    return max(ImageStat.Stat(ImageChops.difference(first.crop(box), second.crop(box))).mean)


def exercise(stage, output, transform, scale, method, drm_device, compare, lock, mode, theme="daylight",
             chrome_panes=False):
    output.mkdir(parents=True, exist_ok=True)
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    (home / "Documents").mkdir(parents=True)
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(mode=0o700, parents=True)
    settings = {"theme": theme, "language": 0, "animation": 5, "effects": 2, "glass_motion": False}
    if method == "effects-off":
        settings["effects"] = 0
    elif method == "imported-theme":
        settings["theme"] = "private-aero-test"
    (config / "settings.json").write_text(json.dumps(settings))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1",
               MAINLINE_SHELL_DESKTOP="1", MAINLINE_SHELL_GPU="0", WLR_HEADLESS_OUTPUTS="1",
               WLR_RENDERER="pixman" if method == "pixman" else "gles2", GDK_BACKEND="wayland",
               GTK_USE_PORTAL="0", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", SHELL="/bin/bash",
               MAINLINE_SCENE_GLASS="0" if method == "no-blur" else "1")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    if drm_device:
        env["WLR_RENDER_DRM_DEVICE"] = str(drm_device)
    baseline = json.loads(compare.read_text()) if compare else None
    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", compositor)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=8)

        def control(*args):
            return run(lib / "mainline-desktop-control", *args)

        def window_state(app_id):
            return next((entry for entry in json.loads(control("state"))["windows"]
                         if entry["app"] == app_id and entry["rect"]["width"] > 0), None)

        def geometry(app_id):
            window = window_state(app_id)
            return window["rect"] if window else None

        def capture(name):
            path = output / f"{name}.png"
            run("grim", "-s", "1", "-l", "1", "-o", OUTPUT, path)
            with Image.open(path) as frame:
                return frame.convert("RGB")

        run("wlr-randr", "--output", OUTPUT, "--custom-mode", mode, "--transform", transform,
            "--scale", scale, "--pos", "0,0")
        pattern = stack.enter_context(process([sys.executable, __file__, "--fixture"], env, output / "fixture.log"))
        wait_for(lambda: geometry(PATTERN_APP), "striped Wayland client", pattern)
        time.sleep(.45)
        pattern_frame = capture("fixture")
        results = {}
        for page in ("files", "settings", "terminal", "home"):
            args = [stage / "bin/mainline-shell", "--desktop-page", page]
            with process(args, dict(env, MAINLINE_SHELL_SIZE="640x480"), output / f"{page}.log") as client:
                app_id = "org.dodaskot.MainlineShell"
                if page != "home":
                    app_id += "." + page.title()
                rect = wait_for(lambda: geometry(app_id), app_id, client)
                time.sleep(.45)
                first = capture(f"{page}-a")
                x, y, width, height = (rect[k] for k in ("x", "y", "width", "height"))
                x += 50
                y += height - (8 if page == "home" else 31)
                measure = min(width - 100, 160)
                raw_contrast = contrast(pattern_frame, x, y, measure)
                assert raw_contrast > 10, (page, "fixture pattern", raw_contrast)
                results[page] = {"geometry": rect, "probe": [x, y, measure],
                                 "raw_contrast": raw_contrast, "fx_contrast": contrast(first, x, y, measure)}
                outside = (x, y - height - 24)
                if outside[1] > 4:
                    assert first.getpixel(outside) == pattern_frame.getpixel(outside), (page, outside)
                pattern.send_signal(signal.SIGUSR1)
                time.sleep(.45)
                second = capture(f"{page}-b")
                results[page]["background_color_delta"] = max(abs(a - b) for a, b in zip(
                    first.getpixel((x + 25, y)), second.getpixel((x + 25, y))))
                if method in {"gles2", "pixman", "no-blur"}:
                    assert results[page]["background_color_delta"] >= 12, (page, results[page])
                if baseline and method == "gles2":
                    plain = baseline["results"][page]["fx_contrast"]
                    assert results[page]["fx_contrast"] < plain * 0.7, (page, results[page], plain)
                if chrome_panes and page == "settings":
                    assert width == 640, rect
                    # The empty inside of Connections and the minimize key, clear of their ink and glints.
                    left, top = rect["x"], rect["y"]
                    probes = {"connections_tile": (left+380, top+142, left+424, top+148),
                              "caption_key": (left+520, top+15, left+527, top+19)}
                    for role, box in probes.items():
                        delta = crop_delta(first, second, box)
                        assert delta >= 16, (role, delta, box)
                        results[page][role] = {"box": box, "background_color_delta": delta}
                pattern.send_signal(signal.SIGUSR1)
                time.sleep(.45)
                if page != "files" or method not in {"gles2", "pixman", "no-blur"}:
                    continue

                state = window_state(app_id)
                window_id = str(state["id"])
                output_rect = next(item["rect"] for item in json.loads(control("state"))["outputs"]
                                   if item["name"] == OUTPUT)
                control("window", window_id, "maximize")
                wait_for(lambda: (current := window_state(app_id)) and current["maximized"]
                         and current["rect"] == output_rect, "Files maximized on the test output", client)
                time.sleep(.45)
                first = capture("files-maximized-a")
                x, y = output_rect["x"] + 50, output_rect["y"] + output_rect["height"] - 31
                raw_contrast = contrast(pattern_frame, x, y, 160)
                assert raw_contrast > 10, ("maximized fixture pattern", raw_contrast)
                pattern.send_signal(signal.SIGUSR1)
                time.sleep(.45)
                second = capture("files-maximized-b")
                delta = max(abs(a - b) for a, b in zip(first.getpixel((x + 25, y)), second.getpixel((x + 25, y))))
                assert delta >= 12, ("maximized Files sees lower scene updates", delta)
                sample = {"geometry": output_rect, "probe": [x, y, 160], "raw_contrast": raw_contrast,
                          "fx_contrast": contrast(first, x, y, 160), "background_color_delta": delta}
                if baseline and method == "gles2" and (plain_sample := baseline["results"].get("files_maximized")):
                    plain = plain_sample["fx_contrast"]
                    assert sample["fx_contrast"] < plain * 0.7, ("maximized Files live blur", sample, plain)
                control("window", window_id, "maximize")
                wait_for(lambda: (current := window_state(app_id)) and not current["maximized"]
                         and current["rect"] == rect, "Files restored to the original floating rectangle", client)
                sample["restored_geometry"] = rect
                results["files_maximized"] = sample
                pattern.send_signal(signal.SIGUSR1)
                time.sleep(.45)
        if chrome_panes:
            pattern.terminate()
            pattern.wait(timeout=5)
            paper = config / "wallpaper.png"
            colors = ((18, 54, 117), (220, 92, 40))
            probe = (360, 20, 480, 28)

            def set_paper(color):
                temporary = paper.with_name("next-wallpaper.png")
                Image.new("RGB", (64, 64), color).save(temporary)
                temporary.replace(paper)

            set_paper(colors[0])
            chrome = stack.enter_context(process([sys.executable, "-B", lib / "desktop_chrome.py"],
                                                 env, output / "chrome.log"))

            def chrome_frame(label, color):
                shot = capture(label)
                return shot if shot.getpixel((450, 64)) == color and shot.getpixel((450, 24)) != color else None

            first = wait_for(lambda: chrome_frame("topbar-a", colors[0]), "top bar over first wallpaper", chrome)
            set_paper(colors[1])
            second = wait_for(lambda: chrome_frame("topbar-b", colors[1]), "top bar over second wallpaper", chrome)
            delta = crop_delta(first, second, probe)
            assert delta >= 16, (probe, delta)
            results["topbar"] = {"box": probe, "background_color_delta": delta}

        locked = {}
        if lock:
            args = [stage / "bin/mainline-shell", "--desktop-page", "terminal"]
            with process(args, env, output / "lock-terminal.log") as terminal:
                wait_for(lambda: geometry("org.dodaskot.MainlineShell.Terminal"), "terminal before lock", terminal)
                time.sleep(.65)
                before_lock = capture("before-lock")
                assert any(high > 0 for low, high in before_lock.getextrema())
                with process([lib / "mainline-shell","--wayland","--lock"], env, output / "locker.log") as locker:
                    time.sleep(.7)
                    if locker.poll() is not None:
                        raise AssertionError(("locker exited", locker.returncode))
                    capture("locked")
                    locker.kill()
                    locker.wait(3)
                def black():
                    frame = capture("locker-killed")
                    return frame if frame.getextrema() == ((0, 0), (0, 0), (0, 0)) else None
                wait_for(black, "all output pixels black after a real ext-session-lock client crashes", compositor)
                pattern.send_signal(signal.SIGUSR1)
                time.sleep(.3)
                final = capture("while-locked-lower-client-repaint")
                assert final.getextrema() == ((0, 0), (0, 0), (0, 0))
                locked = {"crash_output_extrema": final.getextrema()}
        result = {"size": pattern_frame.size, "transform": transform, "scale": float(scale), "theme": theme,
                  "method": method, "results": results, "lock": locked}
        compositor_log = (output / "compositor.log").read_text()
        result["gles2_filter_drawn"] = "Live scene glass via GLES2" in compositor_log
        assert result["gles2_filter_drawn"] == (method == "gles2"), compositor_log
        (output / "result.json").write_text(json.dumps(result, indent=2) + "\n")


if __name__ == "__main__":
    if sys.argv[1:] == ["--fixture"]:
        fixture()
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("stage", type=Path)
        parser.add_argument("output", type=Path)
        parser.add_argument("transform", choices=("normal", "90", "270"))
        parser.add_argument("scale")
        parser.add_argument("method", choices=("gles2", "no-blur", "pixman", "effects-off", "imported-theme"))
        parser.add_argument("--drm-device", type=Path)
        parser.add_argument("--compare", type=Path, help="Result from an equal-scale plain-alpha run")
        flags = parser.add_mutually_exclusive_group()
        flags.add_argument("--lock", action="store_true", help="Test failed locker coverage with the native session locker")
        flags.add_argument("--chrome-panes", action="store_true", help="Measure the Settings tiles, caption keys and top bar")
        parser.add_argument("--theme", choices=("daylight", "graphite", "aurora", "amoled"), default="daylight")
        parser.add_argument("--mode", default="1600x1200@60Hz", help="Physical headless output mode for the test")
        args = parser.parse_args()
        if args.chrome_panes and (args.scale != "1" or args.transform != "normal" or args.method != "gles2"):
            parser.error("--chrome-panes uses a native, unrotated 100% GLES2 scene")
        exercise(args.stage.resolve(), args.output.resolve(), args.transform, args.scale, args.method,
                 args.drm_device, args.compare, args.lock, args.mode, args.theme, args.chrome_panes)
