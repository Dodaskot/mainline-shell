#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mainline-shell --chrome OUTPUT on a private headless compositor: output-local surfaces of one renderer process
(wallpaper, panel, dock and its shadow), each a frame in AT-SPI under "Mainline Shell panel — OUTPUT", input routed to
the surface under the pointer (a workspace key, a dock item), the shell's own protocols bound (mainline_desktop_v1,
and mainline_overview_v1 admitted by the executable's inode), and no process started for data.

  test_chrome_surfaces.py --stage STAGE_USR --artifacts DIR
"""
import argparse
import io
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import subprocess
import time

from PIL import Image, ImageChops

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for

OUTPUT = "HEADLESS-1"
APP = f"Mainline Shell panel — {OUTPUT}"
LOGICAL = (1280, 720)


def check_dock_materials(config, dock_size, env, out, chrome):
    # Compare only the dock. Neither the minute in the panel nor the background can
    # make a material look different. Restore the first mode and require its exact pixels.
    settings = config / "settings.json"
    original = json.loads(settings.read_text())

    def crop(image):
        scale = image.width / LOGICAL[0]
        width, height = dock_size
        x = (LOGICAL[0] - width) // 2
        y = LOGICAL[1] - height - 10
        return image.convert("RGB").crop(tuple(round(n * scale) for n in (x, y, x + width, y + height)))

    def current():
        ppm = subprocess.check_output(["grim", "-o", OUTPUT, "-t", "ppm", "-"], env=env, timeout=8)
        with Image.open(io.BytesIO(ppm)) as image:
            return crop(image)

    with Image.open(out / "chrome.png") as image:
        maximum = crop(image)
    log = (out / "chrome.log").read_text()
    fallback = "using CPU material" in log
    if fallback:
        # Missing EGL is expected on some builders; shader, draw and allocation failures are regressions.
        assert not os.environ.get("MAINLINE_TEST_REQUIRE_SURFACE_GLASS"), log
        assert any(message in log for message in ("no EGL display", "no GLES 3 context", "no EGL/GLES library")), log
    else:
        assert "Recovery surface glass on " in log, log
    # Off remains visibly distinct even on CPU-only builders.
    effects = 0 if fallback else 1
    settings.write_text(json.dumps(dict(original, effects=effects)))

    def switched():
        pixels = current()
        diff = ImageChops.difference(maximum, pixels).convert("L")
        return pixels if sum(diff.histogram()[9:]) > maximum.width * maximum.height // 20 else None

    other = wait_for(switched, "dock material change", chrome)
    maximum.save(out / "dock-maximum.png")
    other.save(out / ("dock-off.png" if fallback else "dock-balanced.png"))
    settings.write_text(json.dumps(original))
    wait_for(lambda: not ImageChops.difference(maximum, current()).getbbox(), "restored dock pixels", chrome)
    return "cpu-fallback" if fallback else "recovery-gles"


def run_test(stage, out):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    out.mkdir(parents=True, exist_ok=True)
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700, exist_ok=True)
    (config / "settings.json").write_text('{"language":0,"theme":"daylight","animation":5,"effects":2}')
    apps = Path(os.environ["XDG_DATA_HOME"]) / "applications"
    apps.mkdir(parents=True, exist_ok=True)
    marker = runtime / "external-launched"
    (apps / "probe.desktop").write_text("[Desktop Entry]\nType=Application\nName=External probe\n"
                                       f"Exec=touch {marker}\nIcon=application-x-executable\n")
    (config / "desktop.json").write_text('{"pins":["files","settings","probe.desktop"]}')
    lib = stage / "lib/mainline-shell"
    env = dict(os.environ, WLR_HEADLESS_OUTPUTS="1", MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DESKTOP="1",
               MAINLINE_SHELL_DIRECT="1", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    desktop = Atspi.get_desktop(0)

    def application():
        while GLib.MainContext.default().iteration(False):
            pass
        desktop.clear_cache()
        for i in range(desktop.get_child_count()):
            child = desktop.get_child_at_index(i)
            if child and child.get_name() == APP:
                child.clear_cache()
                return child
        return None

    def frames():
        app = application()
        if not app:
            return {}
        result = {}
        for i in range(app.get_child_count()):
            frame = app.get_child_at_index(i)
            frame.clear_cache()
            buttons = {}
            for k in range(frame.get_child_count()):
                node = frame.get_child_at_index(k)
                node.clear_cache()
                rect = node.get_extents(Atspi.CoordType.WINDOW)
                buttons[node.get_name()] = {"role": node.get_role_name(), "rect": [rect.x, rect.y, rect.width, rect.height]}
            rect = frame.get_extents(Atspi.CoordType.WINDOW)
            result[frame.get_name()] = {"role": frame.get_role_name(), "size": [rect.width, rect.height], "buttons": buttons}
        return result

    receipt = {}
    with ExitStack() as stack:
        # a shell entry point makes the compositor offer mainline_overview_v1 (its private overview global)
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test", "sleep", "600"], env,
                                                 out / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "private Wayland", compositor)
        subprocess.run(["wlr-randr", "--output", OUTPUT, "--custom-mode", "1920x1080@60Hz", "--scale", "1.5"],
                       env=env, check=True, timeout=5)
        control = lambda *argv: subprocess.check_output([lib / "mainline-desktop-control", *argv], env=env, timeout=6,
                                                        text=True)
        chrome = stack.enter_context(process([stage / "bin/mainline-shell", "--chrome", OUTPUT], env, out / "chrome.log"))
        found = wait_for(lambda: (f := frames()) and "Top panel" in f and "Dock" in f and
                         len(f["Top panel"]["buttons"]) >= 3 and f, "panel and dock controls in AT-SPI", chrome)
        receipt["frames"] = found
        log = (out / "chrome.log").read_text()
        receipt["log"] = log
        assert "mode --chrome HEADLESS-1 surfaces=4" in log, log
        assert {"Wallpaper", "Dock shadow"} <= found.keys(), found
        assert "desktop=available" in log and "overview=available" in log, log
        top, dock = found["Top panel"], found["Dock"]
        assert top["role"] == "frame" and dock["role"] == "frame", found
        assert top["size"] == [LOGICAL[0] - 8, 42], top
        assert [name for name in top["buttons"] if name.startswith("Workspace ")] == ["Workspace 1 · Windows 0 · Active", "Workspace 2 · Windows 0",
                                            "Workspace 3 · Windows 0"], top["buttons"]
        assert any(node["role"] == "label" for node in top["buttons"].values()), top["buttons"]
        assert {"Power", "Notifications", "Quick settings"} <= top["buttons"].keys(), top["buttons"]
        assert list(dock["buttons"]) == ["Search apps (Super+Space)", "Home", "Apps", "Files", "Settings",
                                        "External probe", "Windows (Super+Tab)"], dock["buttons"]
        # the processes this renderer started: none
        children = subprocess.run(["pgrep", "-P", str(chrome.pid)], capture_output=True, text=True).stdout.split()
        assert not children, children
        subprocess.run(["grim", "-o", OUTPUT, out / "chrome.png"], env=env, check=True, timeout=8)
        receipt["material"] = check_dock_materials(config, dock["size"], env, out, chrome)

        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))

        def click(x, y):
            pointer.send(f"move {x} {y} {LOGICAL[0]} {LOGICAL[1]}")
            time.sleep(.15)
            pointer.send("press")
            pointer.send("release")

        # A physical click in the same panel control toggles an open sheet in place.
        qx, qy, qw, qh = top["buttons"]["Quick settings"]["rect"]
        quick = (4 + qx + qw // 2, 4 + qy + qh // 2)
        click(*quick)
        wait_for(lambda: "Quick settings" in frames(), "panel opens Quick settings", chrome)
        click(*quick)
        wait_for(lambda: "Quick settings" not in frames(), "second panel click dismisses Quick settings", chrome)

        def active_workspace():
            state = json.loads(control("state"))
            return next((w["num"] for w in state.get("workspaces", []) if w.get("output") == OUTPUT and w.get("visible")),
                        None)
        receipt["state_before"] = json.loads(control("state"))
        # the top panel sits 4 lp from the output's edges: a workspace key's window extents move by that margin
        x, y, w, h = top["buttons"]["Workspace 2 · Windows 0"]["rect"]
        click(4 + x + w // 2, 4 + y + h // 2)
        wait_for(lambda: active_workspace() == 2, "a click on the top panel selects workspace 2", chrome)
        wait_for(lambda: "Workspace 2 · Windows 0 · Active" in frames().get("Top panel", {}).get("buttons", {}),
                 "the panel follows mainline_desktop_v1", chrome)
        # The pointer is still over the workspace button. The compositor must have a visible cursor there.
        cursor_corner = (4 + x + w // 2, 4 + y + h // 2)
        crops = []
        for show_cursor in (False, True):
            path = out / ("with-cursor.png" if show_cursor else "without-cursor.png")
            subprocess.run(["grim", "-o", OUTPUT, *(["-c"] if show_cursor else []), path], env=env,
                           check=True, timeout=8)
            with Image.open(path) as image:
                scale = image.width / LOGICAL[0]
                px, py = (round(value * scale) for value in cursor_corner)
                crops.append(image.convert("RGB").crop((px - 4, py - 4, px + 40, py + 40)))
        assert ImageChops.difference(*crops).getbbox(), "no visible cursor over the workspace button"
        # the dock: centred at the bottom, 10 lp above the edge
        dock_size = frames()["Dock"]["size"]
        left, bottom = (LOGICAL[0] - dock_size[0]) // 2, LOGICAL[1] - 10 - dock_size[1]
        x, y, w, h = frames()["Dock"]["buttons"]["External probe"]["rect"]
        click(left + x + w // 2, bottom + y + h // 2)
        x, y, w, h = frames()["Dock"]["buttons"]["Settings"]["rect"]
        click(left + x + w // 2, bottom + y + h // 2)
        settings = wait_for(lambda: next((w for w in json.loads(control("state")).get("windows", [])
                                          if w.get("app") == "org.dodaskot.MainlineShell.Settings"), None),
                            "a click on the dock opens Settings", chrome)
        receipt["settings_window"] = settings
        time.sleep(1)
        subprocess.run(["grim", "-o", OUTPUT, out / "chrome-settings.png"], env=env, check=True, timeout=8)
        receipt["frames_after"] = frames()
        assert not marker.exists(), "the chrome example launched an external desktop entry"
        control("window", str(settings["id"]), "maximize")
        top_edge = 4 + top["size"][1]
        work_area = {"x": 0, "y": top_edge, "width": LOGICAL[0], "height": bottom - top_edge}

        def fills_work_area():
            windows = json.loads(control("state"))["windows"]
            return any(w["id"] == settings["id"] and w["maximized"] and w["rect"] == work_area
                       for w in windows)

        wait_for(fills_work_area, "Settings to fill the space between panel and dock", chrome)
        receipt["maximized_rect"] = work_area
    (out / "receipt.json").write_text(json.dumps(receipt, indent=2, ensure_ascii=False, default=str))
    print("chrome surfaces: PASS")


def main():
    start_private_test()
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    run_test(args.stage.resolve(), args.artifacts.resolve())


if __name__ == "__main__":
    main()
