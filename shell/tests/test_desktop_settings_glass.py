#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the PC Settings window in Wayland: the category grid of a small window, the category
column beside a page once one is chosen, the window that grows to fit its pages, and the actions of
Light and glass, Theme, System information and Power."""
import argparse
from contextlib import ExitStack, closing
import json
import os
from pathlib import Path
import re
import select
import subprocess
import time

from PIL import Image, ImageChops, ImageStat

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import VirtualPointer, wait_for


GROUPS = ("Connections", "Appearance", "Screen", "Input and navigation", "Sound", "System and session")
THEMES = ("Graphite", "Daylight", "Aurora", "AMOLED")
MODES = {
    "qhd": ("2560x1440", "normal", "1", (2560, 1440)),
    "portrait": ("1920x1080", "90", "1.25", (864, 1536)),
}


def exercise(stage, output, mode, gpu, system_only, presets_only, procedural):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"]) / "mainline-shell"
    config.mkdir(parents=True, mode=0o700)
    (config / "settings.json").write_text(json.dumps({"theme": "daylight", "language": 0, "animation": 5,
                                                      "effects": 2, "glass_gpu": gpu,
                                                      "glass_style": 1, "glass_dispersion": 100}))
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               MAINLINE_SHELL_GPU=str(lib / "glass_gpu") if gpu else "0", WLR_HEADLESS_OUTPUTS="1",
               LC_ALL="C.UTF-8", LANGUAGE="en", GDK_BACKEND="wayland", GTK_USE_PORTAL="0",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", PATH=f"{stage / 'bin'}:{os.environ['PATH']}")
    env.pop("MAINLINE_SHELL_SESSION_PROFILE", None)
    env.pop("WAYLAND_DEBUG", None)
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                    "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    registry = Atspi.get_desktop(0)
    physical, transform, scale, size = MODES[mode]
    settings_env = dict(env, WAYLAND_DEBUG="client")
    if procedural:
        settings_env["MAINLINE_MATERIAL_TRACE"] = str(output / "material.log")
    if system_only and mode == "portrait":
        settings_env["MAINLINE_SHELL_SIZE"] = "360x400"

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((path.name for path in runtime.glob("wayland-*")
                                                        if path.is_socket()), None), "private Wayland", compositor)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=6)

        def control(*args):
            return run(lib / "mainline-desktop-control", *args)

        def window():
            return next((entry for entry in json.loads(control("state"))["windows"]
                         if entry["app"] == "org.dodaskot.MainlineShell.Settings" and entry["rect"]["width"]), None)

        run("wlr-randr", "--output", "HEADLESS-1", "--custom-mode", physical + "@60Hz", "--transform", transform,
            "--scale", scale, "--pos", "0,0")
        pointer = stack.enter_context(closing(VirtualPointer(runtime, env)))
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ready"
        client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "settings"],
                                             settings_env | {"WAYLAND_DISPLAY": env["WAYLAND_DISPLAY"]}, output / "settings.log"))

        def children(node):
            node.clear_cache()
            return [item for index in range(node.get_child_count()) if (item := node.get_child_at_index(index))]

        def nodes():
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                for app in children(registry):
                    if app.get_process_id() == client.pid:
                        return {node.get_name(): node for frame in children(app) for node in children(frame)}
            except GLib.Error:
                pass
            return {}

        def page_description():
            try:
                for app in children(registry):
                    if app.get_process_id() == client.pid:
                        frame = next(iter(children(app)), None)
                        return frame.get_description() if frame else ""
            except GLib.Error:
                pass
            return ""

        def visible(name):
            node = nodes().get(name)
            if not node:
                return None
            box = node.get_extents(Atspi.CoordType.WINDOW)
            return (box.x, box.y, box.width, box.height) if box.width > 0 and box.height > 0 else None

        def geometry(names):
            return {name: wait_for(lambda: visible(name), name, client) for name in names}

        def move_to(name):
            x, y, w, h = geometry((name,))[name]
            bounds = window()["rect"]
            pointer.send(f"move {bounds['x'] + x + w // 2} {bounds['y'] + y + h // 2} {size[0]} {size[1]}")

        def click(name):
            move_to(name)
            pointer.send("press")
            pointer.send("release")

        def key(code, mods=0):
            for command in (f"m {mods} 0", f"k {code} 1", f"k {code} 0", "m 0 0"):
                keyboard.stdin.write(command + "\n")
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == "ok"

        def focused(name):
            node = nodes().get(name)
            return node and node.get_state_set().contains(Atspi.StateType.FOCUSED)

        def checked(name):
            node = nodes().get(name)
            return node and node.get_state_set().contains(Atspi.StateType.CHECKED)

        def enabled(name):
            node = nodes().get(name)
            return node and node.get_state_set().contains(Atspi.StateType.ENABLED)

        def capture(name):
            path = output / (name + ".png")
            run("grim", "-s", "1", "-l", "1", "-o", "HEADLESS-1", path)
            return path

        def gpu_presented():
            started, marker, painted = (output / "settings.log").read_text().partition("glass on the GPU:")
            surface = re.search(r"\.get_xdg_surface\([^,]+, (wl_surface#\d+)\)", started)
            # Warm-up can still present two CPU frames after the helper hello.
            return bool(surface and marker and painted.count(surface[1] + ".commit()") >= 3 and
                        "CPU material fallback" not in painted)

        def verify_light_and_glass(compact=False):
            prefs = config / "settings.json"
            previous_back = None
            if not compact:
                geometry(("Light and glass", "Back"))
                previous_back = nodes()["Back"]
            click("Light and glass")
            # A client may still hold the previous page's Back during the transition.
            if previous_back:
                previous = previous_back.get_extents(Atspi.CoordType.WINDOW)
                previous_size = (previous.width, previous.height)
                assert previous_size == (40, 40) or max(previous_size) <= 0, (previous.x, previous.y, *previous_size)
            wait_for(lambda: checked("Maximum"), "Light and glass page", client)
            # The shell has one glass: the retired Realistic glass / Rainbow choice is gone.
            assert visible("Realistic glass") is None
            assert all(visible(label) is None for label in ("Rainbow", "Rainbow amount", "Rainbow −", "Rainbow +"))
            options = ("Back", "Off", "Balanced", "Maximum")
            option_layout = geometry(options)
            assert option_layout["Back"][2] == 40 and {box[3] for box in option_layout.values()} == {40}, option_layout
            assert checked("Maximum")
            capture("light-and-glass-compact" if compact else "light-and-glass-qhd")
            if compact:
                # The last group starts below the initial viewport, and Tab reveals it.
                assert visible("Reset light and glass") is None
                click("Light direction +")
                wait_for(lambda: json.loads(prefs.read_text()).get("glass_light") == 330, "compact light change", client)
                for name in options:
                    key(15)
                    wait_for(lambda: focused(name), f"compact Light and glass Tab on {name}", client)
                for name in ("Light direction −", "Light direction +", "Light height −", "Light height +",
                             "Light strength −", "Light strength +",
                             "Reflection on the glass", "Refraction", "Glass on the GPU", "Reset light and glass"):
                    if name == "Glass on the GPU" and not gpu:
                        continue
                    key(15)
                    wait_for(lambda: focused(name), f"compact Light and glass Tab on {name}", client)
                assert visible("Reset light and glass")[3] == 40
                capture("light-and-glass-compact-keyboard-scroll")
                key(28)
                wait_for(lambda: not enabled("Reset light and glass"), "compact reset", client)
            else:
                click("Balanced")
                wait_for(lambda: checked("Balanced"), "balanced material quality", client)
                capture("light-and-glass-balanced")
                for label in ("Light direction", "Light height", "Light strength"):
                    assert visible(label + " −")[3] == visible(label + " +")[3] == 40
                    click(label + " +")
                wait_for(lambda: all(json.loads(prefs.read_text()).get(key) == value for key, value in
                         {"glass_light": 330, "glass_height": 50, "glass_power": 110, "effects": 1}.items()),
                         "saved light and glass parameters", client)
                assert {"glass_style", "glass_dispersion"}.isdisjoint(json.loads(prefs.read_text()))
                motion = nodes()["Light follows the phone"]
                assert motion.get_role() == Atspi.Role.TOGGLE_BUTTON
                assert not enabled("Light follows the phone")
                assert checked("Reflection on the glass")
                assert checked("Refraction")
                click("Refraction")
                wait_for(lambda: not checked("Refraction") and checked("Reflection on the glass"),
                         "refraction disabled independently", client)
                wait_for(lambda: json.loads(prefs.read_text()).get("glass_refraction") is False,
                         "saved refraction preference", client)
                click("Reflection on the glass")
                wait_for(lambda: not checked("Reflection on the glass"), "reflection disabled", client)
                click("Reset light and glass")
                wait_for(lambda: checked("Reflection on the glass") and checked("Refraction"),
                         "restored material", client)
                wait_for(lambda: all(json.loads(prefs.read_text()).get(key) == value for key, value in
                         {"glass_light": 315, "glass_height": 45, "glass_power": 100,
                          "glass_mirror": True, "glass_refraction": True}.items()),
                         "saved reset light and glass parameters", client)
                click("Maximum")
                wait_for(lambda: checked("Maximum"), "restored maximum quality", client)
                assert checked("Continuous corners")
                for label, saved_shape in (("Square", "square"), ("Circle", "circle"),
                                           ("Symbol only", "symbol"), ("Continuous corners", "continuous")):
                    click(label)
                    wait_for(lambda: checked(label)
                             and json.loads(prefs.read_text()).get("app_icon_shape") == f"app-lens-{saved_shape}",
                             f"selected and saved {label} app icon shape", client)
                capture("app-icon-shapes")
            click("Back")
            wait_for(lambda: visible("Light and glass"), "back to Appearance", client)
            return option_layout

        def spectrum(image, boxes):
            bound = window()["rect"]
            with Image.open(image) as capture_image:
                samples = {}
                for name, (x, y, width, height) in boxes.items():
                    left = bound["x"] + x + width - 58
                    top = bound["y"] + y + height // 2 - 8
                    body = capture_image.crop((left, top, left + 14, top + 16)).convert("RGB")
                    samples[name] = tuple(round(channel) for channel in ImageStat.Stat(body).mean)
                return samples

        def settled():
            first = window()["rect"]
            time.sleep(.3)
            return first if window()["rect"] == first else None

        original = wait_for(window, "Settings toplevel", client)
        if procedural:
            click("Maximize")
            wait_for(lambda: window()["maximized"] and visible("Restore size"), "maximized Settings", client)
            click("Appearance")
            click("Animations")
            x, y, _, height = geometry(("Slide",))["Slide"]
            layout = window()["rect"]
            x += layout["x"] + 14
            y += layout["y"] + (height - 44) // 2
            region = (x, y, x + 44, y + 44)
            if gpu:
                wait_for(lambda: re.search(r"^animation-slide-1100 \d+ \d+ masked GG$",
                                           (output / "material.log").read_text(), re.M),
                         "the standing Slide mask uses shared glass", client)
            capture("animation-gallery")
            click("Slide")
            frames = []
            started = time.monotonic()
            for index in range(10):
                if index:
                    time.sleep(.045)
                path = capture(f"slide-{index:02}")
                with Image.open(path) as image:
                    frames.append(image.convert("RGB").crop(region).tobytes())
            time.sleep(max(0., 1.25 - (time.monotonic() - started)))
            capture("slide-settled")
            distinct = len(set(frames))
            assert distinct >= 3, distinct
            poses = []
            if gpu:
                trace = (output / "material.log").read_text()
                poses = sorted({int(pose) for pose in re.findall(r"^animation-slide-(\d+) \d+ \d+ masked GG$", trace, re.M)})
                assert 1100 in poses and len(poses) >= 5 and min(poses) < 275, poses
            (output / "procedural.json").write_text(json.dumps({
                "surface": "Settings / Appearance / Animations", "gpu": gpu, "region": region,
                "distinct_presented_regions": distinct, "shared_glass_frame_times_ms": poses
            }, indent=2) + "\n")
            return

        if presets_only:
            click("Maximize")
            wait_for(lambda: window()["maximized"] and visible("Restore size"), "maximized Settings", client)
            click("Appearance")
            click("Light and glass")
            wait_for(lambda: checked("Maximum"), "Light and glass page", client)
            if gpu:
                wait_for(lambda: "glass on the GPU:" in (output / "settings.log").read_text(), "GPU helper", client)
                move_to("Light direction +")
                wait_for(gpu_presented, "presented GPU glass", client)

            roles = {"header-button": "Back", "stepper": "Light direction +", "toggle": "Reflection on the glass"}
            frame = window()["rect"]
            layout = geometry(roles.values())
            prefs = config / "settings.json"

            def sample(preset, label):
                pointer.send(f"move 0 0 {size[0]} {size[1]}")
                previous = None

                def painted():
                    nonlocal previous
                    assert window()["rect"] == frame and geometry(roles.values()) == layout
                    with Image.open(capture("preset-" + label)) as image:
                        assert image.size == size
                        crops = {}
                        for role, name in roles.items():
                            x, y, w, h = layout[name]
                            left, top = frame["x"] + x, frame["y"] + y
                            assert 0 <= left < left + w <= size[0] and 0 <= top < top + h <= size[1]
                            crops[role] = image.crop((left, top, left + w, top + h)).convert("RGB")
                    unchanged = previous and all(
                        not ImageChops.difference(crops[role], previous[role]).getbbox() for role in roles
                    )
                    previous = crops
                    return crops if unchanged else None

                wait_for(lambda: checked(preset) and json.loads(prefs.read_text())["effects"] ==
                         ("Off", "Balanced", "Maximum").index(preset), preset + " saved", client)
                crops = wait_for(painted, preset + " stable crops", client)
                for role, image in crops.items():
                    image.save(output / f"preset-{label}-{role}.png")
                return crops

            captures = {}
            for preset, label in (("Balanced", "balanced"), ("Off", "off"), ("Maximum", "maximum"),
                                  ("Balanced", "balanced-repeat")):
                click(preset)
                captures[label] = sample(preset, label)

            def pixel_delta(first, second, role):
                diff = ImageChops.difference(captures[first][role], captures[second][role])
                histogram = diff.convert("L").histogram()
                return {"mean_rgb_delta": round(sum(ImageStat.Stat(diff).mean) / 3, 3),
                        "pixels_with_luma_delta_at_least_4": sum(histogram[4:])}

            pairs = (("off", "balanced"), ("balanced", "maximum"), ("balanced", "balanced-repeat"))
            comparisons = {role: {f"{a}/{b}": pixel_delta(a, b, role) for a, b in pairs} for role in roles}
            receipt = {"output_px": size, "scale": scale, "window": frame, "roles": roles,
                       "logical_bounds": layout, "comparisons": comparisons}
            (output / "preset-crops.json").write_text(json.dumps(receipt, indent=2) + "\n")
            metric = "pixels_with_luma_delta_at_least_4"
            for role, measured in comparisons.items():
                repeat = measured["balanced/balanced-repeat"][metric]
                for a, b in pairs[:2]:
                    assert measured[f"{a}/{b}"][metric] > repeat, (role, measured)
            return

        if system_only:
            for name in ("Search settings", *GROUPS):
                key(15)
                wait_for(lambda: focused(name), name, client)
            key(28)
            geometry(("System information",))
            category = wait_for(settled, "the window fitted to System and session", client)
            click("System information")
            panel = "2560 × 1440" if mode == "qhd" else "1080 × 1920"
            def verify_system():
                description = page_description()
                return all(value in description for value in (panel, "Wayland surface", os.uname().release))
            wait_for(verify_system, "live display geometry and kernel version", client)
            # A floating window grows to fit the page it opened (Animations: Off jumps at once).
            fitted = wait_for(settled, "the window fitted to System information", client)
            if mode == "qhd":
                assert fitted["width"] > original["rect"]["width"] and fitted["height"] > original["rect"]["height"], \
                    (original["rect"], fitted)
            size_before = f"{fitted['width']} × {fitted['height']}"
            wait_for(lambda: size_before in page_description(), "the fitted surface size in the facts", client)
            facts = page_description()
            assert ("100%" if mode == "qhd" else "125%") in facts, facts
            capture("system-floating")
            click("Maximize")
            wait_for(lambda: window()["maximized"] and size_before not in page_description(), "live resized surface", client)
            capture("system-maximized")
            click("Restore size")
            wait_for(lambda: window()["rect"] == fitted, "restored System window", client)
            if mode == "portrait":
                key(109)  # Page Down reveals the compact Storage button.
            click("Storage")
            wait_for(lambda: visible("Open in Files"), "scrolled to the storage card", client)
            storage = geometry(("Open in Files", "Refresh volumes"))
            assert {item[3] for item in storage.values()} == {40}, storage
            click("Refresh volumes")
            capture("system-storage")
            click("Open in Files")
            wait_for(lambda: any(entry["app"] == "org.dodaskot.MainlineShell.Files" for entry in
                                 json.loads(control("state"))["windows"]), "real Files toplevel", client)
            control("window", str(original["id"]), "focus")
            click("Back")  # System information returns to System and session.
            # AT-SPI exposes the controls before the compositor commits the smaller window.
            # Wait for its previous size before translating Power's coordinates to the output.
            wait_for(lambda: (rect := window()["rect"])["width"] == category["width"] and
                     rect["height"] == category["height"],
                     "restored System and session size", client)
            click("Power")
            names = ("Lock session", "Suspend", "Log out", "Restart", "Power off")
            power = geometry(names)
            key(109)  # Reveal the complete last row when the viewport clips it.
            power["Cancel"] = wait_for(lambda: (box := visible("Cancel")) and box[3] == 48 and box,
                                       "full-size Cancel after scrolling", client)
            # Session actions are 48 lp tinted tiles (reference 23); confirmation keys stay 40 lp.
            assert {item[3] for item in power.values()} == {48}, power
            assert not any(enabled(name) for name in ("Suspend", "Restart", "Power off"))
            wait_for(lambda: enabled("Log out"), "logout from only the test compositor", client)
            capture("power")
            click("Log out")
            wait_for(lambda: "Log out of this session?" in page_description(), "logout confirmation", client)
            confirmation = geometry(("Cancel", "Confirm"))
            assert {item[3] for item in confirmation.values()} == {40}, confirmation
            capture("power-confirm")
            click("Cancel")
            wait_for(lambda: visible("Log out"), "reopened Power after cancelling", client)
            key(109)  # The compact window scrolls to the last session action again.
            click("Cancel")
            wait_for(lambda: visible("Power"), "back to Settings", client)
            receipt = {"mode": mode, "window": original["rect"], "facts": facts, "storage": storage,
                       "power": power, "confirmation": confirmation, "logout_cancelled": True}
            (output / "result.json").write_text(json.dumps(receipt, indent=2) + "\n")
            print(json.dumps(receipt), flush=True)
            return

        wide = geometry(GROUPS)
        assert {box[2:] for box in wide.values()} == {(288, 60)}, wide
        assert [wide[group][0] for group in GROUPS] == [wide[GROUPS[0]][0], wide[GROUPS[1]][0]] * 3, wide
        assert len({wide[group][1] for group in GROUPS}) == 3, wide
        if gpu:
            wait_for(lambda: "glass on the GPU:" in (output / "settings.log").read_text(), "GPU helper", client)
            move_to("Search settings")
            wait_for(gpu_presented, "presented GPU glass", client)
        palette = spectrum(capture("floating"), wide)
        assert len(set(palette.values())) == 6, palette
        assert palette["Screen"][0] > palette["Connections"][0] + 8, palette
        assert palette["Sound"][1] > palette["Sound"][0] + 8, palette
        assert palette["System and session"][0] > palette["System and session"][1] + 8, palette
        assert geometry(("Search settings",))["Search settings"][3] == 40

        click("Maximize")
        wait_for(lambda: window()["maximized"] and visible("Restore size"), "maximized Settings", client)
        expanded = geometry(GROUPS)
        assert {box[2:] for box in expanded.values()} == {(288, 60)}, expanded
        assert geometry(("Search settings",))["Search settings"][3] == 40
        capture("maximized")
        control("window", str(original["id"]), "maximize")
        wait_for(lambda: window()["rect"] == original["rect"], "restored Settings", client)

        # Resize this same window via the compositor's snap command. The
        # portrait output's half-width fits one column at the same size.
        if mode == "portrait":
            control("window", str(original["id"]), "snap-left")
            wait_for(lambda: window()["snap"] == "left", "snapped Settings", client)
            compact = geometry(GROUPS)
            assert {box[2:] for box in compact.values()} == {(288, 60)}, compact
            assert len({box[0] for box in compact.values()}) == 1, compact
            assert [compact[name][1] for name in GROUPS] == sorted(box[1] for box in compact.values()), compact
            capture("snapped")
            control("window", str(original["id"]), "unsnap")
            wait_for(lambda: window()["rect"] == original["rect"], "unsnapped Settings", client)
        else:
            compact = None

        key(33, 4)  # Ctrl+F
        wait_for(lambda: focused("Search settings"), "keyboard-focused Settings search", client)
        for code in (31, 24, 22, 49, 32, 57, 50, 23, 45):  # sound mix
            key(code)
        wait_for(lambda: visible("Sound mixer") and not visible("System information"), "real filtered sound result", client)
        capture("search-result")
        key(1)
        wait_for(lambda: visible("Connections") and not visible("Sound mixer"), "cleared search", client)
        small = window()["rect"]
        click("Screen")
        # The category opens beside the column of categories; a floating window grows to fit it.
        split = geometry(("Displays", "Back", "System and session"))
        if mode == "qhd":
            wait_for(lambda: window()["rect"]["width"] > small["width"], "Settings grown for Screen", client)
        capture("screen-split")
        click("Back")
        geometry(GROUPS)
        if mode == "qhd":
            wait_for(lambda: window()["rect"]["width"] == small["width"] and
                     window()["rect"]["height"] == small["height"], "Settings shrunk back to the grid", client)

        theme_layout = glass_layout = None
        if mode == "qhd":
            click("Maximize")
            wait_for(lambda: window()["maximized"] and visible("Restore size"), "maximized Settings", client)
            click("Appearance")
            glass_layout = verify_light_and_glass()
            click("Theme")
            theme_layout = geometry(THEMES)
            assert {box[3] for box in theme_layout.values()} == {148}, theme_layout
            assert len({box[0] for box in theme_layout.values()}) == 2, theme_layout
            assert checked("Daylight") and not enabled("Apply")
            capture("themes-daylight")
            click("Aurora")
            wait_for(lambda: checked("Aurora") and enabled("Apply"), "staged Aurora selection", client)
            prefs = config / "settings.json"
            assert json.loads(prefs.read_text())["theme"] == "daylight"
            click("Apply")
            wait_for(lambda: json.loads(prefs.read_text())["theme"] == "aurora", "applied Aurora", client)
            capture("themes-aurora")
            click("Undo")
            wait_for(lambda: json.loads(prefs.read_text())["theme"] == "daylight", "restored Daylight", client)
            assert checked("Daylight")
            click("Create theme")
            wait_for(lambda: visible("Colors") and visible("Tiles"), "theme editor opened", client)

        compact_focus = None
        if mode == "portrait":
            click("Close window")
            wait_for(lambda: window() is None, "closed Settings", compositor)
            client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "settings"],
                dict(env, MAINLINE_SHELL_SIZE="360x400"), output / "compact-settings.log"))
            compact_window = wait_for(window, "compact Settings", client)
            assert compact_window["rect"]["width"] == 360 and compact_window["rect"]["height"] == 400
            geometry(("Search settings", "Connections"))
            assert not visible("System and session")
            for name in ("Search settings", *GROUPS):
                key(15)
                wait_for(lambda: focused(name), f"Tab focus on {name}", client)
            compact_focus = geometry(("System and session",))["System and session"]
            assert compact_focus[2:] == (288, 60), compact_focus
            capture("compact-keyboard-scroll")
            key(33, 4)
            wait_for(lambda: focused("Search settings"), "compact Appearance search", client)
            for code in (34, 38, 30, 31, 31):  # glass
                key(code)
            capture("light-and-glass-compact-search")
            glass_layout = verify_light_and_glass(compact=True)
            key(1)  # Escape clears the Appearance search.
            key(33, 4)  # Ctrl+F
            wait_for(lambda: focused("Search settings"), "compact Settings search", client)
            for code in (20, 35, 18, 50, 18):  # theme
                key(code)
            click("Theme")
            wait_for(lambda: visible("Graphite"), "compact Themes", client)
            for name in ("Back", *THEMES, "Create theme", "Import theme", "Edit current theme"):
                key(15)
                wait_for(lambda: focused(name), f"compact Themes Tab on {name}", client)
            assert visible("Edit current theme")[3] == 40
            capture("themes-compact-keyboard-scroll")

        result = {"mode": mode, "window": original["rect"], "wide": wide, "maximized": expanded,
                  "snapped": compact, "compact_tab_focus": compact_focus, "palette_rgb": palette,
                  "search_route": True, "category_back": True, "split": split, "themes": theme_layout, "glass": glass_layout}
        (output / "result.json").write_text(json.dumps(result, indent=2) + "\n")
        print(json.dumps(result), flush=True)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--mode", choices=MODES, default="qhd")
    parser.add_argument("--gpu", action="store_true")
    task = parser.add_mutually_exclusive_group()
    task.add_argument("--system", action="store_true", help="Test the System information and Power pages")
    task.add_argument("--preset-crops", action="store_true", help="Compare fixed-scale crops after clicking the glass presets")
    task.add_argument("--procedural", action="store_true", help="Capture live procedural icons in the animation gallery")
    args = parser.parse_args()
    if args.preset_crops and args.mode != "qhd":
        parser.error("--preset-crops uses QHD at 100% scale for pixel-aligned A/B captures")
    if args.procedural and args.mode != "qhd":
        parser.error("--procedural uses fixed QHD geometry for pixel-aligned captures")
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve(), args.mode, args.gpu, args.system, args.preset_crops,
             args.procedural)
