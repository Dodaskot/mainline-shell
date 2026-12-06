#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Use real Wayland panel input, a private D-Bus service and a private PipeWire graph."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import wave

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


ROOT = Path(__file__).resolve().parents[2]
COMP = ROOT / "compositor"
sys.path.insert(0, str(ROOT / "shell"))
sys.path.insert(0, str(ROOT / "shell/session"))


def run(artifacts, compositor_dir=COMP, theme="graphite", mixed=False):
    from controls import Controls
    from test_radios import ADAPTER, BLUEZ, HCI
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib
    from PIL import Image, ImageChops

    artifacts.mkdir(parents=True, exist_ok=True)
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"])
    if compositor_dir == COMP:
        from run_desktop_preview import source_desktop_stage
        compositor_dir = source_desktop_stage(runtime) / "lib/mainline-shell"
    os.environ.update(DBUS_SYSTEM_BUS_ADDRESS=os.environ["DBUS_SESSION_BUS_ADDRESS"],
                      MAINLINE_SHELL_LIBDIR=str(compositor_dir), MAINLINE_SHELL_DESKTOP="1", WLR_HEADLESS_OUTPUTS="2",
                      MAINLINE_TRACE_INPUT="1", MAINLINE_TEST_DENSE_SCAN="1", GDK_BACKEND="wayland", GTK_USE_PORTAL="0")
    for key in ("PIPEWIRE_REMOTE", "PIPEWIRE_CONFIG_DIR", "PIPEWIRE_CONFIG_NAME", "PIPEWIRE_RUNTIME_DIR",
                "PULSE_SERVER", "MAINLINE_SHELL_SESSION_PROFILE"):
        os.environ.pop(key, None)
    (config / "mainline-shell").mkdir(parents=True, mode=0o700)
    (config / "mainline-shell/settings.json").write_text(json.dumps({"language": 0, "theme": theme, "animation": "off"}))
    pipeconf = config / "pipewire/pipewire.conf.d"
    pipeconf.mkdir(parents=True)
    outputs = [
        """{ factory = adapter args = { factory.name = support.null-audio-sink
        node.name = "fixture-%(key)s" node.description = "%(name)s"
        media.class = Audio/Sink audio.position = [ FL FR ] } }""" % {"key": key, "name": name}
        for key, name in (("primary", "Fixture Speakers"), ("second", "Fixture Headphones"))
    ]
    (pipeconf / "90-fixture.conf").write_text("context.objects = [\n" + "\n".join(outputs) + "\n]\n")
    stream_file = runtime / "fixture.wav"
    with wave.open(str(stream_file), "wb") as stream:
        stream.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
        stream.writeframes(bytes(48_000 * 2 * 90))
    snapshots = {}
    with ExitStack() as stack:
        env = os.environ.copy()
        stack.enter_context(process([sys.executable, "-B", ROOT / "shell/tests/test_radios.py", "service"],
                                    env, artifacts / "radio.log"))
        pipe = stack.enter_context(process(["pipewire"], env, artifacts / "pipewire.log"))
        wait_for((runtime / "pipewire-0").is_socket, "private PipeWire socket", pipe)
        stack.enter_context(process(["wireplumber", "--profile", "policy"], env, artifacts / "wireplumber.log"))
        audio = Controls().audio
        wait_for(lambda: len(audio.inventory()[0]) == 2, "two private playback sinks", pipe)
        def select_speakers():
            target = next((node for node in audio.inventory()[0] if node["name"] == "Fixture Speakers"), None)
            if target is None:
                return False
            # PipeWire can advertise the adapters before WirePlumber can set defaults.
            try:
                audio.change(["output", target["id"], target["serial"]])
            except subprocess.CalledProcessError as error:
                if error.returncode not in (1, 3):
                    raise
                return False
            return any(node["id"] == target["id"] and node["serial"] == target["serial"] and node["selected"]
                       for node in audio.inventory()[0])
        wait_for(select_speakers, "private WirePlumber default is Fixture Speakers", pipe)
        for app in ("Fixture Player", "Second Fixture"):
            stack.enter_context(process(["pw-play", "--target=fixture-primary", "-P", f'{{ application.name = "{app}" }}',
                                         stream_file], env, artifacts / (app.lower().replace(" ", "-") + ".log")))
        wait_for(lambda: len(audio.snapshot()["rows"]) == 2, "two working playback apps in the private graph", pipe)

        subprocess.run(["gdbus", "call", "--session", "--dest", "org.a11y.Bus", "--object-path", "/org/a11y/bus",
                        "--method", "org.freedesktop.DBus.Properties.Set", "org.a11y.Status", "IsEnabled", "<true>"],
                       env=env, check=True, stdout=subprocess.DEVNULL, timeout=5)
        Atspi.init()
        root = Atspi.get_desktop(0)
        compositor = stack.enter_context(process([compositor_dir / "mainline-compositor", "--headless-test", "--",
                                                   compositor_dir / "native-session-start"], env, artifacts / "session.log"))
        path = wait_for(lambda: next((p for p in runtime.glob("wayland-*") if p.is_socket()), None), "Wayland socket", compositor)
        env["WAYLAND_DISPLAY"] = str(path)

        if mixed:
            subprocess.run(["wlr-randr", "--output", "HEADLESS-2", "--custom-mode", "2560x1440@60Hz",
                            "--scale", "1", "--pos", "0,0", "--output", "HEADLESS-1", "--custom-mode", "1920x1080@60Hz",
                            "--transform", "270", "--scale", "1.5", "--pos", "2560,0"], env=env, check=True, timeout=5)
        outputs = json.loads(subprocess.check_output([compositor_dir / "mainline-desktop-control", "state"], env=env))["outputs"]
        layouts = sorted(outputs, key=lambda item: item["rect"]["x"])
        left, right = [row["name"] for row in layouts]
        width = max(v["rect"]["x"] + v["rect"]["width"] for v in layouts)
        height = max(v["rect"]["y"] + v["rect"]["height"] for v in layouts)
        pointer = VirtualPointer(runtime, env)
        stack.callback(pointer.close)

        heads = {head["name"]: head["rect"] for head in layouts}

        def children(node):
            if node is None:
                return []
            node.clear_cache()
            return [c for i in range(node.get_child_count()) if (c := node.get_child_at_index(i))]

        def find(output, frame=None, name=None, prefix=False):
            while GLib.MainContext.default().iteration(False):
                pass
            try:
                app = next((a for a in children(root) if a.get_name() == f"Mainline Shell panel — {output}"), None)
                parent = next((f for f in children(app) if f.get_name() == frame), None)
                if name is None:
                    return parent
                return next((c for c in children(parent) if (c.get_name().startswith(name) if prefix else c.get_name() == name)), None)
            except GLib.Error:
                return None

        def visible(output, frame, name=None, prefix=False):
            return wait_for(lambda: find(output, frame, name, prefix), f"{output}: {frame} / {name}", compositor)

        def size(node):
            return node.get_extents(Atspi.CoordType.WINDOW)

        def point(output, frame, node):
            box = size(node)
            head = heads[output]
            if frame == "Top panel":
                x, y = head["x"] + 4, head["y"] + 4
            else:
                pane = size(visible(output, frame))
                x = head["x"] + head["width"] - pane.width - 8
                y = head["y"] + size(visible(output, "Top panel")).height + 12
            return x + box.x + box.width // 2, y + box.y + box.height // 2

        def click(output, frame, name, prefix=False):
            node = visible(output, frame, name, prefix)
            x, y = point(output, frame, node)
            pointer.send(f"move {x} {y} {width} {height}")
            pointer.send("press")
            pointer.send("release")

        def action(output, frame, name):
            def enabled():
                node = find(output, frame, name)
                return node if node and node.get_state_set().contains(Atspi.StateType.ENABLED) else None
            node = wait_for(enabled, f"{output}: active {frame} / {name}", compositor)
            assert node.get_action_iface().do_action(0), name

        def observe(predicate, message):
            return wait_for(predicate, message, compositor)

        def record(name, output, frame):
            path = artifacts / (name + ".png")
            subprocess.run(["grim", "-s", "1", "-o", output, path], env=env, check=True, timeout=5)
            bounds = size(visible(output, frame))
            snapshots[name] = {"output": output, "panel_size": [bounds.width, bounds.height],
                               "file": path.name, "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
            return path

        for title in ("Wi-Fi", "Bluetooth", "Volume"):
            visible(left, "Top panel", title, True)
        click(left, "Top panel", "Wi-Fi", True)
        visible(left, "Wi-Fi", "Connect · Private")
        assert not find(right, "Wi-Fi") and not Controls().wifi()["connected"]
        small = observe(lambda: (h := size(visible(left, "Wi-Fi")).height) < 290 and h, "compact Wi-Fi")
        record("wifi", left, "Wi-Fi")
        action(left, "Wi-Fi", "Connect · Private")
        entry = visible(left, "Wi-Fi", "Wi-Fi password")
        observe(lambda: size(visible(left, "Wi-Fi")).height > small, "expanded Wi-Fi card")
        network = size(visible(left, "Wi-Fi", "Collapse password form · Private"))
        assert network.y + network.height <= size(entry).y, "prompt must open beneath its network"

        def password_pixels(path):
            field = visible(left, "Wi-Fi", "Wi-Fi password")
            box, head = size(field), heads[left]
            cx, cy = point(left, "Wi-Fi", field)
            x, y = cx - head["x"] - box.width // 2, cy - head["y"] - box.height // 2
            with Image.open(path) as im:
                return im.convert("RGB").crop((x + 36, y + 4, x + box.width - 10, y + box.height - 4))
        placeholder = password_pixels(record("wifi-password-empty", left, "Wi-Fi"))
        assert entry.get_editable_text_iface().set_text_contents("test-key-only")
        assert "test-key-only" not in Atspi.Text.get_text(entry, 0, -1)
        hidden_pixels = password_pixels(record("wifi-password", left, "Wi-Fi"))
        assert ImageChops.difference(placeholder, hidden_pixels).getbbox(), "typed text did not draw masking characters"
        click(left, "Wi-Fi", "Show password")
        visible(left, "Wi-Fi", "Hide password")
        shown = password_pixels(record("wifi-revealed", left, "Wi-Fi"))
        assert ImageChops.difference(hidden_pixels, shown).getbbox(), "reveal did not change the rendered field"
        assert size(visible(left, "Wi-Fi", "Hide password")).height >= 40
        click(left, "Wi-Fi", "Hide password")
        visible(left, "Wi-Fi", "Show password")
        click(left, "Wi-Fi", "Collapse password form · Private")
        observe(lambda: not find(left, "Wi-Fi", "Wi-Fi password"), "form collapses from the same network")
        click(left, "Wi-Fi", "Connect · Private")
        entry = visible(left, "Wi-Fi", "Wi-Fi password")
        assert entry.get_editable_text_iface().set_text_contents("test-key-only")
        action(left, "Wi-Fi", "Connect")
        visible(left, "Wi-Fi", "Disconnect · Private")
        assert Controls().wifi()["ssid"] == "Private"
        action(left, "Wi-Fi", "Scan")
        visible(left, "Wi-Fi", "Connect · Fixture network 01")
        pane = visible(left, "Wi-Fi")
        assert 350 <= size(pane).height < 550
        assert not find(left, "Wi-Fi", "Connect · Fixture network 31")
        x, y = point(left, "Wi-Fi", visible(left, "Wi-Fi", "Connect · Fixture network 01"))
        pointer.send(f"move {x} {y} {width} {height}")
        for _ in range(52):
            pointer.send("scroll 15")
            if find(left, "Wi-Fi", "Connect · Fixture network 31"):
                break
        visible(left, "Wi-Fi", "Connect · Fixture network 31")
        record("bounded-list", left, "Wi-Fi")

        click(right, "Top panel", "Bluetooth", True)
        visible(right, "Bluetooth", "Pair · Mouse")
        observe(lambda: not find(left, "Wi-Fi"), "previous output dismisses its popup")
        record("bluetooth", right, "Bluetooth")
        field = visible(right, "Bluetooth", "Search for devices")
        assert field.get_editable_text_iface().set_text_contents("unmatched")
        visible(right, "Bluetooth", "No matching devices")
        assert not find(right, "Bluetooth", "Pair · Mouse")
        record("bluetooth-filter-empty", right, "Bluetooth")
        assert field.get_editable_text_iface().set_text_contents("mOuSe")
        visible(right, "Bluetooth", "Pair · Mouse")
        assert not find(right, "Bluetooth", "No matching devices")
        for name in ("Search for devices", "Scan"):
            assert size(visible(right, "Bluetooth", name)).height >= 40
        action(right, "Bluetooth", "Scan")
        visible(right, "Bluetooth", "Stop")
        def discovering():
            return Controls().call(BLUEZ, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects")[0][HCI][ADAPTER]["Discovering"]
        assert discovering()
        record("bluetooth-scanning", right, "Bluetooth")
        action(right, "Bluetooth", "Stop")
        observe(lambda: not discovering(), "Bluetooth discovery stopped")
        action(right, "Bluetooth", "Pair · Mouse")
        visible(right, "Bluetooth", "Confirm")
        record("bluetooth-pair", right, "Bluetooth")
        action(right, "Bluetooth", "Confirm")
        action(right, "Bluetooth", "Connect · Mouse")
        visible(right, "Bluetooth", "Disconnect · Mouse")
        mouse = Controls().bluez.details()["rows"][0]
        assert mouse["name"] == "Mouse" and mouse["paired"] and mouse["connected"]

        click(left, "Top panel", "Volume", True)
        for name in ("Fixture Speakers", "Fixture Headphones"):
            visible(left, "Audio", name)
        observe(lambda: not find(right, "Bluetooth"), "audio takes popup ownership")
        graph = audio.snapshot()
        assert {o["name"] for o in graph["outputs"]} == {"Fixture Speakers", "Fixture Headphones"}
        new_output = next(item for item in graph["outputs"] if not item["selected"])
        action(left, "Audio", new_output["name"])
        actual = observe(lambda: next((v for v in audio.inventory()[0] if v["id"] == new_output["id"] and v["selected"]), None),
                         "live audio output changed")
        assert actual["serial"] == new_output["serial"]
        app, second = graph["rows"]
        assert (app["name"], second["name"]) == ("Fixture Player", "Second Fixture")
        master = Controls().sound()
        assert visible(left, "Audio", "Output volume").get_value_iface().get_current_value() == master["percent"]

        def stream_state():
            return next(row for row in audio.snapshot()["rows"] if row["id"] == app["id"])
        pane = size(visible(left, "Audio"))
        for stream in (app, second):
            label = stream["name"]
            level = size(visible(left, "Audio", label))
            mute = size(visible(left, "Audio", f"Mute · {label}"))
            assert level.height == 46 and mute.height == 40, "stream controls must fit without clipping"
            assert level.y <= mute.y < level.y + level.height and level.x + level.width <= mute.x
            assert mute.y + mute.height <= pane.height and level.y + level.height <= pane.height
        slider = visible(left, "Audio", app["name"]).get_value_iface()
        assert slider.set_current_value(37)
        observe(lambda: stream_state()["percent"] == 37, "real stream volume changed")
        observe(lambda: visible(left, "Audio", app["name"]).get_value_iface().get_current_value() == 37, "slider reports changed volume")
        assert Controls().sound() == master
        assert next(row for row in audio.snapshot()["rows"] if row["id"] == second["id"]) == second
        try:
            audio.change(["stream", app["id"], str(int(app["serial"]) + 1), "50"])
        except ValueError:
            pass
        else:
            raise AssertionError("A stale audio client identity was accepted")
        record("audio", left, "Audio")
        action(left, "Audio", "Mute · Fixture Player")
        observe(lambda: stream_state()["muted"], "real stream mute")
        assert Controls().sound() == master
        assert next(row for row in audio.snapshot()["rows"] if row["id"] == second["id"]) == second
        action(left, "Audio", "Unmute · Fixture Player")
        observe(lambda: not stream_state()["muted"] and stream_state()["percent"] == 37, "unmute restores stream volume")
        pointer.send(f"move 30 300 {width} {height}")
        pointer.send("press")
        pointer.send("release")
        observe(lambda: not find(left, "Audio"), "outside press dismisses audio")
        click(left, "Top panel", "Volume", True)
        visible(left, "Audio")
        click(left, "Top panel", "Volume", True)
        observe(lambda: not find(left, "Audio"), "second status click closes the same popup")
        assert not discovering()

        click(left, "Top panel", "Quick settings", True)
        link = visible(left, "Quick settings", "Wi-Fi")
        assert link.get_description() == "Private", link.get_description()
        assert visible(left, "Quick settings", "Volume").get_value_iface().get_current_value() == Controls().sound()["percent"]
        assert size(visible(left, "Quick settings")).height >= 220
        record("quick", left, "Quick settings")
        click(left, "Quick settings", "Wi-Fi")
        visible(left, "Wi-Fi", "Disconnect · Private")
        assert Controls().wifi()["enabled"] and Controls().wifi()["connected"]

    manifest = ROOT / "SOURCE_MANIFEST.json"
    if manifest.is_file():
        commit = json.loads(manifest.read_text())["base_commit"]
        tracked_diff = None
    else:
        commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        tracked_diff = subprocess.check_output(["git", "status", "--porcelain"], cwd=ROOT, text=True).strip()
    receipt = {"source_commit": commit, "tracked_diff": tracked_diff,
               "renderer_sha256": hashlib.sha256((compositor_dir / "mainline-shell").read_bytes()).hexdigest(),
               "theme": theme, "outputs": outputs, "wayland_pointer_status_clicks": ["wifi", "bluetooth", "volume", "quick"],
               "private_dbus": ["Wi-Fi masked/revealed input and WPA join",
                                "Bluetooth discovery/stop, filter, pair/connect and cleanup"],
               "private_pipewire": ["two audio sinks", "select default", "app volume 37%", "app mute and unmute",
                                    "master and the second app unchanged", "reject a stale audio stream"],
               "screenshots": snapshots}
    (artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print("PASS native status clicks, bounded detail panels, radio actions, audio routing and application volume")


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", type=Path, required=True)
    parser.add_argument("--compositor-dir", type=Path, default=COMP)
    parser.add_argument("--theme", choices=("daylight", "graphite"), default="graphite")
    parser.add_argument("--mixed", action="store_true", help="Use QHD and a rotated 1.5× display")
    args = parser.parse_args()
    run(args.artifacts, args.compositor_dir.resolve(), args.theme, args.mixed)
