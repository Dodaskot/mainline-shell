#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the wallpaper picker and compare the native Daylight desktop across restart."""
import argparse
from contextlib import contextmanager, ExitStack, closing
import hashlib
import json
import os
from pathlib import Path
import select
import subprocess
import time

from PIL import Image, ImageChops, ImageDraw, ImageStat
from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for

WIDTH, HEIGHT = 2560, 1440
PHOTO = "00-wallpaper.png"
FIXTURE = ("Projects", "Reference.txt", PHOTO)


def measure(before, after, box):
    with Image.open(before) as first, Image.open(after) as second:
        delta = ImageChops.difference(first.crop(box).convert("RGB"), second.crop(box).convert("RGB"))
    return round(sum(ImageStat.Stat(delta).mean) / 3, 5)


def qualify(stage, output, report_only):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    results = {}
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    (home / FIXTURE[0]).mkdir()
    (home / FIXTURE[1]).write_text("Same file list for every Daylight capture.\n")
    image = Image.new("RGB", (640, 360), (13, 135, 174))
    draw = ImageDraw.Draw(image)
    draw.rectangle((490, 0, 639, 359), fill=(242, 165, 19))
    draw.rectangle((0, 315, 639, 359), fill=(59, 66, 165))
    image.save(home / PHOTO)
    output.mkdir(parents=True, exist_ok=True)
    settings = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell/settings.json"
    settings.parent.mkdir(mode=0o700, parents=True)
    settings.write_text(json.dumps({"theme":"daylight", "language":0, "animation":5, "effects":2,
                                    "glass_gpu":True, "glass_motion":False}))
    (settings.parent / "desktop.json").write_text(json.dumps({"panel_defaults":{"height":38, "dock_mode":"always"}}))
    lib = stage / "lib/mainline-shell"
    base_env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_GPU=str(lib / "glass_gpu"),
                    MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1", WLR_HEADLESS_OUTPUTS="1",
                    LC_ALL="C.UTF-8", LANGUAGE="en", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
                    DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", PIPEWIRE_RUNTIME_DIR=str(runtime),
                    MAINLINE_SHELL_IIO_ROOT=str(runtime / "absent-iio"),
                    # Settings opens the picker as "mainline-shell --desktop-page files": the staged one.
                    PATH=f"{stage / 'bin'}:{os.environ['PATH']}")
    base_env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)

    def children(node):
        node.clear_cache()
        return [node.get_child_at_index(i) for i in range(node.get_child_count())]

    def items(app_pid):
        while GLib.MainContext.default().iteration(False):
            pass
        for app in children(root):
            try:
                if app is None or app.get_process_id() != app_pid:
                    continue
                nodes = [node for frame in children(app) for node in children(frame) if node]
                result = {}
                for node in nodes:
                    name = node.get_name()
                    if name not in result or node.get_extents(Atspi.CoordType.WINDOW).width > result[name].get_extents(Atspi.CoordType.WINDOW).width:
                        result[name] = node
                return result
            except GLib.Error:
                pass
        return {}

    @contextmanager
    def session(label):
        env = dict(base_env)
        with ExitStack() as stack:
            compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                      env, output / f"{label}-compositor.log"))
            env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                            if path.is_socket()), None), "private Wayland", compositor)
            def run(*command):
                return subprocess.check_output(command, env=env, timeout=8)
            def state():
                return json.loads(run(lib / "mainline-desktop-control", "state"))
            run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", "2560x1440@60Hz", "--scale", "1", "--pos", "0,0")
            wait_for(lambda: any(node["rect"]["width"] == WIDTH and node["rect"]["height"] == HEIGHT and node["scale"] == 1
                                 for node in state()["outputs"]), "QHD output", compositor)
            stack.enter_context(process([lib / "native-session-start"], env, output / f"{label}-chrome.log"))
            pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
            keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                            stdout=subprocess.PIPE, text=True, bufsize=1))
            stack.callback(keyboard.terminate)
            assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
            def key(code):
                for value in (1, 0):
                    keyboard.stdin.write(f"k {code} {value}\n")
                    keyboard.stdin.flush()
                    assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"
            def click(x, y):
                pointer.send(f"move {x} {y} {WIDTH} {HEIGHT}")
                pointer.send("press")
                pointer.send("release")
            def capture(name):
                path = output / f"{name}.png"
                run("grim", "-l", "1", "-o", "HEADLESS-1", path)
                with Image.open(path) as frame:
                    assert frame.size == (WIDTH, HEIGHT), frame.size
                return path
            def window(kind):
                return next((entry for entry in state()["windows"] if entry["app"] == f"org.dodaskot.MainlineShell.{kind}"
                             and entry["rect"]["width"] > 0), None)
            def focus_settings(client):
                entry = window("Settings")
                assert entry and entry["pid"] == client.pid
                run(lib / "mainline-desktop-control", "window", str(entry["id"]), "focus")
                wait_for(lambda: (current := window("Settings")) and current["id"] == entry["id"]
                         and current["focused"], "Settings foreground for the screenshot", client)
            def click_item(client, kind, name):
                def chosen():
                    node = items(client.pid).get(name)
                    entry = window(kind)
                    if node is None or entry is None:
                        return None
                    rect = entry["rect"]
                    try:
                        box = node.get_extents(Atspi.CoordType.WINDOW)
                        # The generic canvas may register before the native layout commits.
                        if (min(box.width, box.height) > 0 and box.y >= 48 and box.x >= 0
                                and box.x + box.width <= rect["width"] and box.y + box.height <= rect["height"]):
                            return box, rect
                    except GLib.Error:
                        return None
                try:
                    box, rect = wait_for(chosen, name, client)
                except RuntimeError:
                    capture(f"{label}-unresolved")
                    print("available", list(items(client.pid)), flush=True)
                    raise
                print(f"click {name} {box.x} {box.y} {box.width} {box.height}", flush=True)
                click(rect["x"] + box.x + box.width // 2, rect["y"] + box.y + box.height // 2)
            def launch(page, name=None):
                return process([stage / "bin/mainline-shell", "--desktop-page", page],
                               dict(env, MAINLINE_SHELL_SIZE="1160x776"), output / f"{name or label}-{page}.log")
            def scene(prefix):
                def presented_desktop():
                    frame_path = capture(f"{prefix}-desktop-dock")
                    with Image.open(frame_path) as frame:
                        reference = frame.convert("RGB").crop((100, 110, 650, 400))
                        # The bundled Daylight wallpaper has spatial detail in this
                        # region. A uniform compositor startup frame has none.
                        return frame_path if max(ImageStat.Stat(reference).stddev) > 5 else None

                if prefix == "a-default":
                    desktop = wait_for(presented_desktop, "painted Daylight wallpaper", compositor)
                else:
                    desktop = capture(f"{prefix}-desktop-dock")
                with launch("files", prefix) as files:
                    def listed_rows():
                        rows = [name for name in items(files.pid) if name in FIXTURE]
                        return rows if len(rows) == len(FIXTURE) else None
                    try:
                        row_names = wait_for(listed_rows, "identical Files fixture", files)
                    except RuntimeError:
                        capture("files-unresolved")
                        print("files observed", list(items(files.pid)), flush=True)
                        raise
                    data = {"rows": row_names, "rect": window("Files")["rect"]}
                    def gpu_active():
                        log = (output / f"{prefix}-files.log").read_text()
                        return "glass on the GPU:" in log and "CPU material fallback" not in log
                    wait_for(gpu_active, "actual Files GPU renderer", files)
                    time.sleep(.65)
                    combined = capture(f"{prefix}-files-dock")
                    row = items(files.pid)["Reference.txt"].get_extents(Atspi.CoordType.WINDOW)
                    x, y = data["rect"]["x"] + row.x, data["rect"]["y"] + row.y
                    with Image.open(combined) as frame:
                        column = frame.crop((x, y, x + row.width // 3, y + row.height)).convert("L")
                    histogram = column.histogram()
                    data["readable_file_ink"] = sum(histogram[:96]) > 25 and sum(histogram[150:]) > 100
                    click(WIDTH - 31, 20)
                    time.sleep(.6)
                    panel = capture(f"{prefix}-files-dock-panel")
                    delta = measure(panel, combined, (WIDTH-370, 48, WIDTH-10, 455))
                    assert delta > 4, delta
                    data["panel_vs_closed_rgb_mean"] = delta
                    results[prefix] = data
                    key(1)
                return desktop, combined, panel
            def spawned(kind):
                """A Files window that Settings started itself: its pid stands in for a launched client."""
                entry = wait_for(lambda: window(kind), f"{kind} window opened by Settings", compositor)
                class Spawned:
                    pid = entry["pid"]
                    def poll(self):
                        return None if any(item["pid"] == entry["pid"] for item in state()["windows"]) else 0
                return Spawned()
            time.sleep(.9)
            yield scene, launch, click_item, key, capture, spawned, focus_settings

    with session("first") as (scene, launch, pick, key, capture, spawned, focus_settings):
        initial = scene("a-default")
        initial_prefs = json.loads(settings.read_text())
        (output / "settings-before.json").write_text(json.dumps(initial_prefs, indent=2))
        with launch("settings") as client:
            pick(client, "Settings", "Appearance")
            # Appearance → Wallpaper shows the picture; Choose a photo opens the picker.
            pick(client, "Settings", "Wallpaper")
            pick(client, "Settings", "Choose a photo")
            # The PC picks the photo in its own Files window, opened in Pictures or else Home.
            picker = spawned("Files")
            wait_for(lambda: PHOTO in items(picker.pid), "photo in the picker's Files window", picker)
            capture("picker-files")
            print("wallpaper files", list(items(picker.pid)), flush=True)
            pick(picker, "Files", PHOTO)
            time.sleep(.5)
            if "Set as background" not in items(picker.pid):
                key(28)
            wait_for(lambda: "Set as background" in items(picker.pid), "opened photo with Set as background", picker)
            time.sleep(.6)
            print("photo items", list(items(picker.pid)), flush=True)
            capture("picker-opened")
            pick(picker, "Files", "Set as background")
            wait_for(lambda: (settings.parent / "wallpaper.png").exists() or json.loads(settings.read_text()).get("theme") != "daylight",
                     "persisted wallpaper save", client)
            if not report_only:
                # The separate Files picker may return to its folder after applying the image.
                wait_for(lambda: picker.poll() is not None or "Search in folder" in items(picker.pid),
                         "the photo chooser finished applying the wallpaper", client)

                def wallpaper_controls():
                    controls = items(client.pid)
                    names = ("Choose a photo", "Use theme wallpaper")
                    try:
                        if all(name in controls and controls[name].get_state_set().contains(Atspi.StateType.SHOWING)
                               for name in names):
                            return list(names)
                    except GLib.Error:
                        pass
                    return None

                results["wallpaper_controls_after_apply"] = wait_for(
                    wallpaper_controls, "Wallpaper page after Set as background", client)
            time.sleep(1.3)
            if not report_only:
                focus_settings(client)
                capture("returned-to-wallpaper")
        changed = scene("b-reopened")
    wallpaper = settings.parent / "wallpaper.png"
    with session("restart") as (scene, launch, pick, key, capture, *_):
        restarted = scene("c-restarted")
        final_prefs = json.loads(settings.read_text())
        (output / "settings-after.json").write_text(json.dumps(final_prefs, indent=2))
        if wallpaper.exists():
            results["wallpaper_sha256"] = hashlib.sha256(wallpaper.read_bytes()).hexdigest()
        if not report_only:
            with launch("settings", "reset") as client:
                pick(client, "Settings", "Appearance")
                pick(client, "Settings", "Wallpaper")
                capture("reset-control")
                pick(client, "Settings", "Use theme wallpaper")
                wait_for(lambda: not wallpaper.exists(), "restored theme wallpaper", client)
                time.sleep(1.3)
            restored = scene("d-restored")
    if not report_only:
        with session("reset-restart") as (scene, *_):
            clean_restart = scene("e-restored-restart")
        results["restore_wall_rgb_mean"] = measure(initial[0], restored[0], (100, 110, 650, 400))
        results["restore_restart_rgb_mean"] = measure(initial[0], clean_restart[0], (100, 110, 650, 400))
        results["settings_after_reset_identical"] = initial_prefs == json.loads(settings.read_text())
    results["setting_changes"] = {key: [initial_prefs.get(key), final_prefs.get(key)]
                                  for key in initial_prefs.keys() | final_prefs.keys() if initial_prefs.get(key) != final_prefs.get(key)}
    results["wall_change_rgb_mean"] = measure(initial[0], changed[0], (100, 110, 650, 400))
    results["restart_wall_rgb_mean"] = measure(changed[0], restarted[0], (100, 110, 650, 400))
    results["files_material_rgb_mean"] = measure(initial[1], restarted[1], (880, 400, 1530, 915))
    results["mode"] = {"width": WIDTH, "height": HEIGHT, "scale":1}
    (output / "result.json").write_text(json.dumps(results, indent=2) + "\n")
    print(json.dumps(results, indent=2), flush=True)
    if not report_only:
        assert final_prefs["theme"] == initial_prefs["theme"] == "daylight"
        assert final_prefs["effects"] == initial_prefs["effects"] == 2
        assert final_prefs["glass_gpu"] == initial_prefs["glass_gpu"] == True
        assert final_prefs["notification_palette"] == initial_prefs["notification_palette"]
        assert "wallpaper_sha256" in results
        assert results["wall_change_rgb_mean"] > 20 and results["restart_wall_rgb_mean"] < .1
        assert results["restore_wall_rgb_mean"] < .1 and results["restore_restart_rgb_mean"] < .1
        assert results["settings_after_reset_identical"]
        baseline = results["a-default"]
        for phase in ("b-reopened", "c-restarted", "d-restored", "e-restored-restart"):
            assert results[phase]["rows"] == baseline["rows"] and results[phase]["rect"] == baseline["rect"], phase
            assert results[phase]["readable_file_ink"], phase


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--report-only", action="store_true", help="capture an older package that fails the expectation")
    args = parser.parse_args()
    qualify(args.stage.resolve(), args.artifacts.resolve(), args.report_only)
