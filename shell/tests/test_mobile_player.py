#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive the installed mobile Player and measure the decoded picture after rotation."""
import argparse
import csv
import io
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import signal
import subprocess
import tempfile
import time

import gi
from PIL import Image, ImageChops

import ocr_text
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for

gi.require_version("Atspi", "2.0")
from gi.repository import Atspi, GLib


def make_media(home, work, idle_seconds=6):
    (home / "Audio").mkdir()
    (home / "Clips").mkdir()
    (home / "Pictures").mkdir()
    (home / "Other").mkdir()
    Image.new("RGB", (2880, 1920), (32, 180, 90)).save(home / "Pictures/Frame.png")
    Image.new("RGB", (3000, 2000), (32, 180, 90)).save(home / "Other/Large.webp")
    alsa = work / "alsa.conf"
    alsa.write_text("pcm.!default { type null }\n")
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "sine=frequency=440:duration=20",
                    str(home / "Audio/Tone.wav")], check=True, timeout=15)
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=red:s=320x180:r=8:d=12",
                    "-f", "lavfi", "-i", f"color=blue:s=320x180:r=8:d={2 * idle_seconds}", "-filter_complex",
                    "[0:v][1:v]concat=n=2:v=1:a=0[v]", "-map", "[v]", "-c:v", "mpeg4",
                    "-g", "8", str(home / "Clips/Clip.mp4")], check=True, timeout=20)
    return alsa


def exercise(stage, control, result, pip_only=False, startup_timeout=12, fullscreen_scale=False, cpu=False,
             photo_scale=False, idle_video=None, idle_seconds=6):
    with tempfile.TemporaryDirectory(prefix="mlp.") as name, ExitStack() as stack:
        work = Path(name)
        env = os.environ.copy()
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "DBUS_SESSION_BUS_ADDRESS"):
            env.pop(key, None)
        for key in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME"):
            directory = work / ("run" if key == "XDG_RUNTIME_DIR" else key.lower())
            directory.mkdir(mode=0o700)
            env[key] = str(directory)
        home = Path(env["HOME"])
        settings = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
        settings.mkdir(mode=0o700)
        (settings / "settings.json").write_text(json.dumps({"theme": "daylight", "effects": 2, "language": 0}))
        env.update(MAINLINE_SHELL_LIBDIR=str(stage / "lib/mainline-shell"), MAINLINE_SHELL_MOBILE_SCALE="2",
                   LANG="C.UTF-8", LC_ALL="C.UTF-8", GIO_USE_VFS="local", ALSA_CONFIG_PATH=str(make_media(home, work, idle_seconds)),
                   PULSE_SERVER=f"unix:{work}/absent-pulse", DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={work}/absent-system")
        if idle_video:
            env["MAINLINE_TEST_IDLE_SECONDS"] = str(idle_seconds)
        if fullscreen_scale or photo_scale or idle_video:
            env.update(MAINLINE_SHELL_PROFILE="1", WAYLAND_DEBUG="client")
        if cpu:
            env["MAINLINE_SHELL_GPU"] = "0"
        session = stack.enter_context(process([stage / "bin/mainline-shell-mobile", "--headless-test"], env,
                                              result / "session.log"))
        if fullscreen_scale or photo_scale or idle_video:
            env.pop("WAYLAND_DEBUG")
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((path for path in runtime.glob("ml-mobile.*/wayland-*") if path.is_socket()), None),
                           "private mobile Wayland display", session, timeout=startup_timeout)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        state_dir = display.parent / "mainline-shell"
        renderer = wait_for(lambda: int((state_dir / "shell.pid").read_text()) if (state_dir / "shell.pid").exists() else None,
                            "mobile renderer", session, timeout=startup_timeout)
        prefix = b"DBUS_SESSION_BUS_ADDRESS="
        address = next(value[len(prefix):] for value in Path(f"/proc/{renderer}/environ").read_bytes().split(b"\0")
                       if value.startswith(prefix))
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = os.fsdecode(address)
        os.environ.pop("AT_SPI_BUS_ADDRESS", None)
        Atspi.init()
        stack.callback(Atspi.exit)

        def run(*command):
            return subprocess.check_output(command, env=env, timeout=8)

        def output():
            return json.loads(run(control, "state"))["outputs"][0]

        def pose(transform, expected):
            modes = stage / "lib/mainline-shell/mainline-shell-output-modes"
            run(modes, "--transform", output()["name"], transform)
            wait_for(lambda: (output()["rect"]["width"], output()["rect"]["height"]) == expected,
                     f"viewport {expected}", session)

        pose("90", (360, 640))
        pointer = VirtualPointer(work, env)
        stack.callback(pointer.close)

        def children(node):
            node.clear_cache()
            for index in range(node.get_child_count()):
                child = node.get_child_at_index(index)
                if child is not None:
                    yield child

        def nodes(name, frame=None):
            """Every visible accessible item called name: [x, y, width, height, sensitive]."""
            while GLib.MainContext.default().iteration(False):
                pass
            found = []
            try:
                for app in children(Atspi.get_desktop(0)):
                    if app.get_process_id() != renderer:
                        continue
                    for branch in children(app):
                        if frame and branch.get_name() != frame:
                            continue
                        for item in children(branch):
                            if item.get_name() == name:
                                rect = item.get_extents(Atspi.CoordType.WINDOW)
                                if rect.width and rect.height:
                                    found.append([rect.x, rect.y, rect.width, rect.height, item.get_state_set().contains(
                                        Atspi.StateType.SENSITIVE)])
            except GLib.Error:
                return []
            return found

        def node(name, frame=None):
            return next(iter(nodes(name, frame)), None)

        def target(name, frame=None):
            return wait_for(lambda: node(name, frame), f"visible {name}", session)

        def move(x, y):
            bounds = output()["rect"]
            pointer.send(f"move {x} {y} {bounds['width']} {bounds['height']}")

        def tap(x, y):
            move(x, y)
            pointer.send("press")
            pointer.send("release")

        def click(name, frame=None):
            x, y, w, h, active = target(name, frame)
            assert active, (name, x, y, w, h)
            tap(x+w//2, y+h//2)
            time.sleep(.28)

        def screen(label):
            path = result / (label + ".png")
            run("grim", path)
            (result / (label + ".json")).write_text(json.dumps(output(), indent=2))
            return path

        trace = result / "session.log"

        def density_presentation(offset, scale):
            with trace.open("rb") as log:
                log.seek(offset)
                events = log.read().decode(errors="replace")
            frames = re.findall(r"^shell-profile presented frame=(\d+) ", events, re.M)
            if not frames:
                return None
            frame = int(frames[-1])
            glass = re.search(rf"^shell-profile glass frame={frame} .* canvas_scale={round(120 * scale)} ",
                              events, re.M)
            return (frame, bool(glass)) if cpu or glass else None

        def word(label, name, band=None):
            path = screen(label)
            tsv = subprocess.check_output(["tesseract", path, "stdout", "--psm", "11", "tsv"], text=True,
                                          env=dict(env, OMP_THREAD_LIMIT="1"), stderr=subprocess.DEVNULL, timeout=10)
            bounds = output()["rect"]
            with Image.open(path) as frame:
                for box in csv.DictReader(io.StringIO(tsv), delimiter="\t"):
                    if not ocr_text.matches(box["text"] or "", name):
                        continue
                    x = round((int(box["left"])+int(box["width"])/2)*bounds["width"]/frame.width)
                    y = round((int(box["top"])+int(box["height"])/2)*bounds["height"]/frame.height)
                    if band is None or band[0] <= y <= band[1]:
                        return x, y
            return None

        def home_volume():
            # The Files volume list labels each row with the volume name. Home is also the name
            # of the navigation button at the bottom; the volume row is the 48 lp one in the list.
            for x, y, w, h, active in nodes("Home"):
                if 105 <= y + h // 2 <= 440 and h == 48 and active:
                    return x + w // 2, y + h // 2
            return None

        def folder(name):
            try:
                wait_for(lambda: node(name), name, session, timeout=3)
            except RuntimeError:
                volume = wait_for(home_volume, "Home volume", session)
                screen("files-volumes")
                tap(*volume)
            click(name)

        def fit(label, channel, mask_bands=True):
            path = screen(label)
            with Image.open(path) as frame:
                red, green, blue = frame.convert("RGB").split()
                # Media test solids dominate one channel. Glass and UI colors do not.
                dominant, others = (red, (green, blue)) if channel == "red" else (
                    (green, (red, blue)) if channel == "green" else (blue, (red, green)))
                amount = 100 if channel != "green" else 60
                mask = ImageChops.multiply(*(ImageChops.subtract(dominant, other).point(
                    lambda value: 255 if value > amount else 0) for other in others))
                # Exclude two narrow status/transport bands where app icons use accent colors.
                if mask_bands:
                    mask.paste(0, (0, 0, mask.width, 138 if label.startswith("full") else 2*154))
                    mask.paste(0, (0, mask.height-125, mask.width, mask.height))
                box = mask.getbbox()
                if not box or box[2]-box[0]<180:
                    return None
                return box

        def controls():
            items = {name: target(name)[:4] for name in ("Music", "Video", "Photos")}
            assert all(width >= 48 and height == 48 for _, _, width, height in items.values()), items
            assert not node("Windows", "Media player"), "Player leaf duplicated global navigation"
            return items

        def home_folder(name):
            os.kill(renderer, signal.SIGUSR2)
            click("Files", "Home")
            folder(name)

        if idle_video:
            timeout = idle_seconds
            home_folder("Clips")
            click("Clip.mp4")
            if idle_video == "fullscreen-pause":
                click("Full screen")
                pose("0", (640, 360))
                target("Exit full screen")
            output_name = output()["name"]

            def locked():
                command = [control, "focus-output", output_name]
                return subprocess.run(command, env=env, stdout=subprocess.DEVNULL,
                                      stderr=subprocess.DEVNULL, timeout=3).returncode != 0

            def inhibitor_pairs():
                events = trace.read_text(errors="replace")
                acquired = re.findall(r"-> zwp_idle_inhibit_manager_v1[#@]\d+\.create_inhibitor\(", events)
                released = re.findall(r"-> zwp_idle_inhibitor_v1[#@]\d+\.destroy\(", events)
                return len(acquired), len(released)

            def picture(name, channel):
                with Image.open(screen(name)) as frame:
                    red, green, blue = frame.convert("RGB").split()
                    color, other = (red, blue) if channel == "red" else (blue, red)
                    mask = ImageChops.multiply(color.point(lambda x: 255 if x > 220 else 0),
                                              ImageChops.multiply(green.point(lambda x: 255 if x < 20 else 0),
                                                                  other.point(lambda x: 255 if x < 20 else 0)))
                    return mask.histogram()[255] > frame.width * frame.height * .15

            wait_for(lambda: picture("video-playing-red", "red"), "decoded video before the idle deadline", session)
            warm = time.monotonic()
            wait_for(lambda: inhibitor_pairs()[0], "visible video requested idle inhibition", session)
            while time.monotonic() - warm < 2 * timeout + .5:
                assert not locked(), "session locked during active video playback"
                time.sleep(.25)
            assert picture("video-playing-blue", "blue"), "the video did not progress without input"
            played_for = time.monotonic() - warm
            acq, rel = inhibitor_pairs()
            assert acq == rel + 1, (acq, rel)

            action_at = time.monotonic()
            if idle_video == "pause":
                click("Pause")
                target("Play")
            elif idle_video == "fullscreen-pause":
                if node("Show controls"):
                    click("Show controls")
                click("Pause")
            elif idle_video == "close":
                click("Back", "Media player")
                click("Close video")
            elif idle_video == "decoder-crash":
                children = Path(f"/proc/{renderer}/task/{renderer}/children").read_text().split()
                player = (stage / "lib/mainline-shell/mainline-shell-player").resolve()
                matching = [int(pid) for pid in children if Path(f"/proc/{pid}/exe").resolve() == player]
                assert len(matching) == 1, children
                pid = os.pidfd_open(matching[0])
                try:
                    signal.pidfd_send_signal(pid, signal.SIGKILL)
                finally:
                    os.close(pid)
            elif idle_video == "manual-lock":
                stack.enter_context(process([stage / "lib/mainline-shell/mainline-shell", "--wayland", "--lock"],
                                            env, result / "manual-lock.log"))

            if idle_video != "manual-lock":
                wait_for(lambda: inhibitor_pairs()[1] > rel, "player released its idle inhibitor", session, timeout=18)
                released_at = time.monotonic()
                assert not locked(), "release did not start a fresh idle timeout"
                wait_for(locked, "regular timeout after video stopped", session, timeout=timeout + 3)
                action_at = released_at
                assert time.monotonic() - action_at >= timeout - .5
            else:
                wait_for(locked, "explicit lock while playing", session, timeout=3)
            lock_after = time.monotonic() - action_at
            screen("locked")
            return {"case": idle_video, "idle_seconds": timeout, "played_without_input_s": played_for,
                    "decoded_red_then_blue": True, "calls": inhibitor_pairs(), "locked": True,
                    "lock_after_release_or_manual_request_s": lock_after}

        if photo_scale:
            home_folder("Pictures")
            click("Frame.png")
            wait_for(lambda: (entry := node("Photo info")) and entry[-1], "completed photo decode", session)
            pose("0", (640, 360))
            names = ("Back", "Photo info", "Rotate photo", "Zoom photo")
            phases = []

            def change_scale(percentage):
                scale = percentage / 100
                size = (round(800 * scale), round(360 * scale))
                offset = trace.stat().st_size
                run("wlr-randr", "--output", output()["name"], "--scale", str(scale),
                    "--custom-mode", f"{size[0]}x{size[1]}@60Hz")
                wait_for(lambda: (output()["rect"]["width"], output()["rect"]["height"]) == (800, 360),
                         "fixed logical photo viewport", session)

                frame, _ = wait_for(lambda: density_presentation(offset, scale),
                                    f"presented photo at {percentage}%", session)
                return scale, size, frame

            def painted_photo(label, scale, size, expected):
                with Image.open(screen(label)) as captured:
                    if captured.size != size:
                        return None
                    picture = captured.convert("RGB")
                    row = picture.crop((0, picture.height // 2, picture.width, picture.height // 2 + 1))
                    red, green, blue = row.split()
                    mask = ImageChops.multiply(*(ImageChops.subtract(green, other).point(
                        lambda value: 255 if value > 65 else 0) for other in (red, blue)))
                    box = mask.getbbox()
                    if not box or any(abs(actual - logical * scale) > 2 * scale
                                      for actual, logical in zip((box[0], box[2]), expected)):
                        return None
                    black = [row.getpixel((round(x * scale), 0)) for x in (24, 776)]
                    if expected[0] and black != [(0, 0, 0)] * 2:
                        return None
                    return [box[0], box[2]]

            for percentage in (200, 125, 150, 100, 200):
                scale, size, frame = change_scale(percentage)
                layout = {name: target(name)[:4] for name in names}
                if phases:
                    assert layout == phases[0]["controls_lp"], (percentage, layout, phases[0]["controls_lp"])
                assert all(w == 48 and h == 48 for _, _, w, h in layout.values()), layout
                label = f"photo-density-{len(phases)}-{percentage}"
                bounds = wait_for(lambda: painted_photo(label, scale, size, (130, 670)),
                                  "decoded image fitted to the same viewport", session)
                phases.append({"percentage": percentage, "size_px": size, "photo_row_px": bounds,
                               "controls_lp": layout, "frame": frame})
                (result / "photo-density-receipt.json").write_text(json.dumps(phases, indent=2) + "\n")

            scale, size, _ = change_scale(125)
            click("Zoom photo")
            target("Fit photo")
            assert wait_for(lambda: painted_photo("photo-zoom-125", scale, size, (0, 800)),
                            "zoomed image fills the fractional viewport", session)
            scale, size, _ = change_scale(150)
            target("Fit photo")
            wait_for(lambda: painted_photo("photo-zoom-150", scale, size, (0, 800)),
                     "zoom kept after changing DPI", session)
            click("Fit photo")
            wait_for(lambda: painted_photo("photo-fit-again", scale, size, (130, 670)),
                     "fit restored after zooming", session)
            click("Rotate photo")
            rotated = wait_for(lambda: painted_photo("photo-rotated-150", scale, size, (280, 520)),
                               "rotated photo retained at fractional DPI", session)
            click("Photo info")
            target("Close info")
            assert target("Set as background")[-1]
            wait_for(lambda: word("photo-info-150", "2880") and word("photo-info-150", "1920"),
                     "original dimensions after rotating the photo", session)
            click("Close info")
            click("Back")
            target("Frame.png", "Files")
            screen("photo-returned-files")
            return {"photo_scale": phases, "zoom_survived_scale_change": True, "rotated_row_px": rotated,
                    "returned_to_files": True, "cpu_requested": cpu}

        wait_for(lambda: node("Search applications", "Home") or node("Player", "Home"),
                 "ready Home content", session, timeout=startup_timeout)
        for _ in range(5):
            if (entry := node("Player", "Home")) and entry[-1]:
                break
            move(180, 445)
            pointer.send("scroll 56")
            wait_for(lambda: node("Player", "Home"), "Player revealed below the resources", session, timeout=1.5)
        click("Player", "Home")
        portrait = controls()
        assert not target("Play")[-1], "empty Music has a working playback control"
        screen("music-empty")
        run("wlr-randr", "--output", output()["name"], "--custom-mode", "1280x640", "--scale", "2")
        pose("90", (320, 640))
        try:
            wait_for(lambda: (entry := node("Photos")) and entry[3] == 48 and entry[0]+entry[2] <= 320,
                     "reflowed compact tabs", session)
        except RuntimeError as error:
            screen("failed-compact")
            raise RuntimeError(f"{error}; output={output()}, tabs={node('Photos')}") from error
        compact = controls()
        screen("music-compact-320")
        run("wlr-randr", "--output", output()["name"], "--custom-mode", "1280x720", "--scale", "2")
        pose("90", (360, 640))
        wait_for(lambda: (entry := node("Photos")) and entry[3] == 48 and entry[0]+entry[2] > 320,
                 "larger portrait tabs", session)
        controls()
        move(160, 555)
        pointer.send("scroll 42")
        time.sleep(.55)
        click("Add files")
        folder("Audio")
        click("Tone.wav")
        controls()
        screen("music-current")

        home_folder("Clips")
        click("Clip.mp4")
        wait_for(lambda: fit("video-first-frame", "red"), "decoded red video", session)
        if pip_only:
            click("Back", "Media player")
            pip_controls = ("Return to Player", "Close video", "Pause", "Resize video")
            files = {name: target(name, "Files")[:4] for name in (*pip_controls, "Folder actions", "New folder")}
            assert all(files[name][2:4] == [48, 48] for name in (*pip_controls, "Folder actions")), files
            assert files["New folder"][2] >= 48 and files["New folder"][3] == 48, files
            card_bottom = files["Resize video"][1]+files["Resize video"][3]
            assert card_bottom < files["New folder"][1], files
            screen("pip-files")
            click("Pause", "Files")
            target("Play", "Files")
            seek = target("Playback position", "Files")
            tap(seek[0]+seek[2]*4//5, seek[1]+seek[3]//2)
            wait_for(lambda: fit("pip-files-paused-seek", "blue", False), "paused PiP seek into blue video", session)
            resize = target("Resize video", "Files")
            x, y = resize[0]+24, resize[1]+24
            move(x, y)
            pointer.send("press")
            move(x-32, y+1)
            time.sleep(.15)
            pointer.send("release")
            wait_for(lambda: (current := node("Playback position", "Files")) and current[2] > seek[2]+12,
                     "PiP resize expanded its slider", session)
            screen("pip-resized")
            move_target = target("Return to Player", "Files")
            x, y = move_target[0]-22, move_target[1]+24
            move(x, y)
            pointer.send("press")
            move(max(20,x-115), max(78,y-46))
            time.sleep(.15)
            pointer.send("release")
            moved = wait_for(lambda: (current := node("Close video", "Files")) and
                             current[0]+35 < files["Close video"][0] and current,
                             "PiP snapped left after drag", session)
            screen("pip-moved")
            click("Home", "Files")
            target("Close video", "Home")
            screen("pip-home")
            click("Apps", "Home")
            target("Close video", "Applications")
            screen("pip-apps")
            pose("0", (640, 360))
            wide = {name: target(name, "Applications")[:4] for name in ("Close video", "Return to Player",
                                                                       "Play", "Resize video", "Home")}
            assert all(wide[name][2:4] == [48,48] for name in wide if name != "Home"), wide
            assert wide["Resize video"][1]+48 < wide["Home"][1], wide
            screen("pip-apps-landscape")
            click("Return to Player", "Applications")
            controls()
            assert not node("Exit full screen", "Media player")
            wait_for(lambda: fit("pip-returned-player", "blue", False), "same paused movie returned to Player", session)
            move(126, 276)
            pointer.send("scroll 50")
            time.sleep(.55)
            assert target("Play", "Media player")[-1]
            click("Play", "Media player")
            target("Pause", "Media player")
            click("Back", "Media player")
            click("Close video")
            wait_for(lambda: not node("Return to Player"), "PiP closed", session)
            screen("pip-closed")
            return {"files": files, "left_after_drag": moved[:4], "landscape": wide,
                    "paused_seek_and_return": True, "resized": True, "closed": True}
        click("Pause")
        seek = target("Playback position")
        tap(seek[0]+seek[2]*4//5, seek[1]+seek[3]//2)
        wait_for(lambda: fit("video-paused-sought", "blue"), "paused seek into decoded blue video", session)
        click("Full screen")
        pose("0", (640, 360))
        box = wait_for(lambda: (region := fit("full-landscape", "blue")) and region[0] in range(0, 5)
                       and region[2] in range(1275, 1281) and region, "rotated fullscreen video filled the picture",
                       session)
        assert target("Exit full screen")[2:4] == [48, 48]
        run("wlr-randr", "--output", output()["name"], "--custom-mode", "1600x720", "--scale", "2")
        wait_for(lambda: output()["rect"]["width"] == 800, "wide fullscreen", session)
        wide_box = wait_for(lambda: (region := fit("full-wide-letterbox", "blue")) and
                            abs(region[0]-160) < 5 and abs(region[2]-1440) < 5 and region,
                            "paused blue frame fitted in 20:9", session)
        with Image.open(result / "full-wide-letterbox.png") as picture:
            assert picture.convert("RGB").getpixel((80, 350)) == (0, 0, 0)
            assert picture.convert("RGB").getpixel((1480, 350)) == (0, 0, 0)
        if not node("Exit full screen"):
            tap(400, 180)
        assert target("Exit full screen")[2:4] == [48, 48]
        if fullscreen_scale:
            phases = []
            initial_controls = None
            names = ("Exit full screen", "Play", "Playback position")

            def fullscreen_controls():
                layout = {name: node(name) for name in names}
                if all(value and value[-1] for value in layout.values()):
                    return {name: value[:4] for name, value in layout.items()}
                if (show := node("Show controls")) and show[-1]:
                    x, y, width, height, _ = show
                    tap(x + width // 2, y + height // 2)
                    move(8, 8)
                return None

            for percentage in (200, 125, 150, 100, 200):
                scale = percentage / 100
                size = (round(800 * scale), round(360 * scale))
                offset = 0 if not phases else trace.stat().st_size
                run("wlr-randr", "--output", output()["name"], "--scale", str(scale),
                    "--custom-mode", f"{size[0]}x{size[1]}@60Hz")
                wait_for(lambda: (output()["rect"]["width"], output()["rect"]["height"]) == (800, 360),
                         "fixed logical fullscreen size", session)

                def painted_frame():
                    layout = fullscreen_controls()
                    if not layout:
                        return None
                    frame = density_presentation(offset, scale)
                    if not frame:
                        return None
                    frame_id, gpu = frame
                    label = f"density-{len(phases)}-{percentage}"
                    region = fit(label, "blue", False)
                    with Image.open(result / f"{label}.png") as picture:
                        if picture.size != size or not region:
                            return None
                        image = picture.convert("RGB")
                        marks = [image.getpixel((round(x * scale), round(180 * scale))) for x in (40, 400, 760)]
                        if marks[0] != (0, 0, 0) or marks[2] != (0, 0, 0):
                            return None
                        if marks[1][2] - max(marks[1][:2]) <= 100:
                            return None
                        if abs(region[0] - 80 * scale) > 4 or abs(region[2] - 720 * scale) > 4:
                            return None
                        for name in ("Exit full screen", "Play"):
                            x, y, w, h = layout[name]
                            control = image.getpixel((round((x + w / 4) * scale), round((y + h / 4) * scale)))
                            if max(control[:2]) < 70:
                                return None
                    return {"percentage": percentage, "size_px": size, "video_bounds_px": region,
                            "samples_rgb": marks, "controls_lp": layout, "frame": frame_id, "gpu": gpu}

                phase = wait_for(painted_frame, f"presented paused movie at {percentage}%", session, timeout=15)
                layout = phase["controls_lp"]
                if initial_controls is None:
                    initial_controls = layout
                assert layout == initial_controls, (percentage, layout, initial_controls)
                assert layout["Exit full screen"][2:4] == layout["Play"][2:4] == [48, 48], layout
                phases.append(phase)
                (result / "density-receipt.json").write_text(json.dumps(phases, indent=2) + "\n")
            layout = wait_for(fullscreen_controls, "fullscreen controls for restore", session)
            x, y, w, h = layout["Exit full screen"]
            tap(x + w // 2, y + h // 2)
            controls()
            wait_for(lambda: fit("density-restored-player", "blue"),
                     "same paused movie after exiting fullscreen", session)
            move(180, 275)
            pointer.send("scroll 50")
            wait_for(lambda: (entry := node("Play", "Media player")) and entry[-1],
                     "paused Play button after scrolling the restored Player", session)
            screen("density-restored-transport")
            return {"fullscreen_scale": phases, "restored_paused": True, "cpu_requested": cpu}
        click("Exit full screen")
        run("wlr-randr", "--output", output()["name"], "--custom-mode", "1280x720", "--scale", "2")
        wait_for(lambda: output()["rect"]["width"] == 640, "regular landscape", session)
        landscape = controls()
        assert target("Clip.mp4")[0] > output()["rect"]["width"]//2, "wide queue not at the right"
        screen("video-landscape-player")
        pose("90", (360, 640))
        wait_for(lambda: (entry := node("Photos")) and entry[0]+entry[2] <= 360,
                 "portrait tabs committed after return", session)
        wait_for(lambda: fit("video-portrait-restored", "blue"), "same paused video back in portrait", session)
        move(160, 550)
        pointer.send("scroll 42")
        time.sleep(.55)
        click("Remove from queue")
        screen("video-queue-removed")
        assert not node("Clip.mp4", "Media player"), "clip removal did not update Player"

        home_folder("Pictures")
        click("Actions for Frame.png")
        click("Properties")
        screen("photo-file-actions")
        click("Add to the player")
        os.kill(renderer, signal.SIGUSR2)
        click("Player", "Home")
        click("Photos")
        photo = wait_for(lambda: fit("photo-portrait", "green"), "decoded queued photo", session)
        assert 1.46 < (photo[2]-photo[0])/(photo[3]-photo[1]) < 1.54, photo
        pose("0", (640, 360))
        controls()
        def toggle_photo_chrome(x, y):
            time.sleep(.36)  # Keep a single tap separate from the viewer's double-tap zoom.
            tap(x, y)

        screen("photo-landscape")
        click("Open photo")
        landscape_photo_controls = {name: target(name)[:4] for name in
                                    ("Back", "Photo info", "Rotate photo", "Zoom photo")}
        assert all(w == 48 and h == 48 for _, _, w, h in landscape_photo_controls.values()), landscape_photo_controls
        click("Zoom photo")
        target("Fit photo")
        click("Fit photo")
        toggle_photo_chrome(315, 180)
        wait_for(lambda: node("Show photo controls"), "image without chrome", session)
        viewer_landscape = wait_for(lambda: fit("viewer-full-landscape", "green", False),
                                    "native landscape full photo", session)
        rw, rh = viewer_landscape[2]-viewer_landscape[0], viewer_landscape[3]-viewer_landscape[1]
        assert abs(rw/rh-1.5) < .02 and rh > 700, viewer_landscape
        run("wlr-randr", "--output", output()["name"], "--custom-mode", "1600x720", "--scale", "2")
        wait_for(lambda: output()["rect"]["width"] == 800, "wide viewer", session)

        def wide_photo():
            bounds = fit("viewer-full-wide", "green", False)
            return bounds if bounds and abs(bounds[0]-260) < 6 and abs(bounds[2]-1340) < 6 else None
        viewer_wide = wait_for(wide_photo, "same photo fitted into wide viewer", session)
        toggle_photo_chrome(395, 180)
        assert target("Back")[2:4] == [48, 48]
        click("Photo info")
        expected = wait_for(lambda: word("viewer-wide-info", "2880"), "original PNG dimensions", session)
        assert expected[0] > output()["rect"]["width"]//2
        click("Rotate photo")
        move(700, 239)
        pointer.send("scroll 30")
        wait_for(lambda: word("viewer-wide-rotated", "Portrait"), "rotated photo orientation", session, timeout=16)
        run("wlr-randr", "--output", output()["name"], "--custom-mode", "1280x720", "--scale", "2")
        pose("90", (360, 640))
        target("Close info")
        assert target("Set as background")[-1], "wallpaper action missing from photo metadata"
        screen("viewer-portrait-info-kept")
        click("Close info")
        toggle_photo_chrome(170, 321)
        wait_for(lambda: node("Show photo controls"), "portrait photo without chrome", session)
        rotated = wait_for(lambda: fit("viewer-portrait-rotated", "green", False), "rotated photo in portrait", session)
        rw, rh = rotated[2]-rotated[0], rotated[3]-rotated[1]
        assert abs(rw/rh-2/3) < .02, rotated
        toggle_photo_chrome(173, 322)
        click("Back")
        controls()
        target("Open photo")

        home_folder("Other")
        click("Large.webp")
        wait_for(lambda: (entry := node("Photo info")) and entry[-1], "completed WebP decode", session)
        click("Photo info")
        wait_for(lambda: word("viewer-ffmpeg-info", "3000"), "original WebP dimensions", session)
        click("Back")
        target("Large.webp")
        return {"viewer_landscape": viewer_landscape, "viewer_wide": viewer_wide,
                "viewer_portrait_rotated": rotated, "png_original_width": 2880, "webp_original_width": 3000,
                "viewer_photo_toolbar": landscape_photo_controls, "compact": compact,
                "portrait": portrait, "landscape": landscape, "fullscreen_blue_box": box, "wide_black_letterbox": wide_box,
                "photo_box": photo, "seek_held_across_rotation": True, "queue_removed": True}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--desktop-control", type=Path, required=True)
    parser.add_argument("--results", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--pip-only", action="store_true", help="Exercise playback and picture-in-picture placement")
    mode.add_argument("--fullscreen-scale", action="store_true", help="Change DPI with a paused fullscreen video")
    mode.add_argument("--photo-scale", action="store_true", help="Change DPI while viewing, zooming and rotating a photo")
    mode.add_argument("--idle-video", choices=("pause", "fullscreen-pause", "end", "close", "decoder-crash", "manual-lock"),
                      help="Keep playing past two idle deadlines, then verify the terminal condition")
    parser.add_argument("--idle-seconds", type=int, choices=(6, 30, 60), default=6,
                        help="Set the isolated idle timer for the video regression")
    parser.add_argument("--cpu", action="store_true", help="Disable the GPU glass helper")
    parser.add_argument("--startup-timeout", type=float, default=12, help="Seconds to allow for the first UI frame")
    args = parser.parse_args()
    args.results.mkdir(parents=True, exist_ok=True)
    report = exercise(args.stage.resolve(), args.desktop_control.resolve(), args.results.resolve(), args.pip_only,
                      args.startup_timeout, args.fullscreen_scale, args.cpu, args.photo_scale, args.idle_video,
                      args.idle_seconds)
    (args.results / "receipt.json").write_text(json.dumps(report, indent=2) + "\n")
    if args.idle_video:
        print(f"PASS native mobile Player idle inhibition and {args.idle_video}")
    elif args.fullscreen_scale:
        print("PASS native mobile Player fullscreen DPI, letterbox and paused restore")
    elif args.photo_scale:
        print("PASS native mobile Photo viewer DPI, fit, zoom and rotation")
    elif args.pip_only:
        print("PASS native mobile PiP")
    else:
        print("PASS native mobile Player, touch metrics, paused seek and rotation")
