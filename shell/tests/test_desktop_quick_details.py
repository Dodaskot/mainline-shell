#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Use real Wayland panel input, a private D-Bus service and a private PipeWire graph."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import time
import wave

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


ROOT = Path(__file__).resolve().parents[2]
COMP = ROOT / "compositor"
sys.path.insert(0, str(ROOT / "shell"))
sys.path.insert(0, str(ROOT / "shell/session"))


def probe(endpoint):
    from desktop_chrome import Desktop, GLib, Gtk, Layer

    desktop = Desktop()
    server = socket.socket(socket.AF_UNIX)
    server.bind(endpoint)
    server.listen(1)

    def request(command, output=None, value=None):
        if command == "state":
            return {name: {"kind": bar.popup_kind, "size": list(bar.popup.get_size()) if bar.popup else None,
                           "anchor_output": Layer.get_monitor(bar.popup) == bar.monitor if bar.popup else None,
                           "wifi": "wifi" in bar.status and bool(bar.status["wifi"].get_children()),
                           "bluetooth": "bluetooth" in bar.status and bool(bar.status["bluetooth"].get_children()),
                           "volume": "volume" in bar.status and bool(bar.status["volume"].get_children()),
                           "details": bar.details.previous if bar.details else None,
                           "viewport": bar.details.scroller.get_allocated_height() if bar.details else 0,
                           "content": bar.details.body.get_preferred_size()[1].height if bar.details else 0}
                    for name, bar in desktop.bars.items()}
        bar = desktop.bars[output]
        if command == "indicator":
            widget = bar.status[value].get_children()[0]
            x, y = widget.translate_coordinates(bar.top, 0, 0)
            rect = bar.output["rect"]
            return [x + rect["x"] + widget.get_allocated_width() // 2, y + rect["y"] + widget.get_allocated_height() // 2]
        if command == "quick-controls":
            if bar.popup_kind != "quick" or not bar.quick_body.get_mapped():
                return None
            scroll = bar.quick_scroller.get_vadjustment()
            return {"radios": {key: {"detail": text.get_text(), "enabled": switch.get_active()}
                               for key, (text, switch, _, _) in bar.quick_radios.items()},
                    "sliders": {key: int(slider.get_value()) for key, (_, slider, _, _) in bar.quick_sliders.items()},
                    "viewport": scroll.get_page_size(), "content": scroll.get_upper()}
        if command == "quick-detail-point":
            text = bar.quick_radios[value][0]
            detail = text.get_ancestor(Gtk.Button)
            x, y = detail.translate_coordinates(bar.popup, 0, 0)
            rect = bar.output["rect"]
            return (rect["x"] + rect["width"] - bar.popup.get_allocated_width() - 8 + x
                    + detail.get_allocated_width() // 2,
                    rect["y"] + Layer.get_margin(bar.popup, Layer.Edge.TOP) + y + detail.get_allocated_height() // 2)
        details = bar.details
        if command == "detail-point":
            widget = details.items[value]
            x, y = widget.translate_coordinates(bar.popup, 0, 0)
            rect = bar.output["rect"]
            return (rect["x"] + rect["width"] - bar.popup.get_allocated_width() - 8 + x
                    + widget.get_allocated_width() // 2,
                    rect["y"] + Layer.get_margin(bar.popup, Layer.Edge.TOP) + y + widget.get_allocated_height() // 2)
        if command == "password-visible":
            return details.password_entry is not None and details.password_entry.get_visibility()
        if command == "password-open":
            return details.password_entry is not None
        if command == "filter":
            details.items["device-filter"].set_text(value)
            return {"visible": [card.get_visible() for card, _ in details.device_rows],
                    "empty": details.no_matching_devices.get_visible()}
        if command == "dimensions":
            return {name: details.items[name].get_allocated_height() for name in value}
        if command == "item":
            details.items[value].clicked()
        elif command == "password":
            entry = details.password_entry
            assert not entry.get_visibility()
            assert details.prompt.get_parent() == details.network_cards[details.prompt_target]
            entry.set_text(value)
            entry.emit("activate")
        elif command == "confirm":
            details.items["pair-confirm"].clicked()
        elif command == "output":
            assert details.items["output"].set_active_id(value)
        elif command == "app-volume":
            key, amount = value
            details.items[tuple(key)].set_value(amount)
        elif command == "app-mute":
            details.items["mute", *value].clicked()
        elif command == "long-list":
            current, page = details.previous
            network = page["rows"][0]
            rows = [{**network, "target": str(n), "ssid": f"Fixture network {n}", "connected": n == 0}
                    for n in range(32)]
            details.refresh({"wifi": current, "radio_page": dict(page, rows=rows)})
        elif command == "overflow":
            adjustment = details.scroller.get_vadjustment()
            return adjustment.get_upper() > adjustment.get_page_size()
        else:
            raise ValueError(f"Unknown test action {command}")
        return True

    def connection(_server, _condition):
        peer, _ = server.accept()
        with peer:
            try:
                reply = {"result": request(*json.load(peer.makefile()))}
            except Exception as error:
                reply = {"error": repr(error)}
            peer.sendall(json.dumps(reply).encode())
        return True

    GLib.io_add_watch(server, GLib.PRIORITY_DEFAULT, GLib.IO_IN, connection)
    Gtk.main()


def run(artifacts, compositor_dir=COMP, theme="graphite", mixed=False):
    from controls import Controls
    from test_radios import ADDRESS, ADAPTER, BLUEZ, HCI

    artifacts.mkdir(parents=True, exist_ok=True)
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    config = Path(os.environ["XDG_CONFIG_HOME"])
    os.environ.update(DBUS_SYSTEM_BUS_ADDRESS=os.environ["DBUS_SESSION_BUS_ADDRESS"],
                      MAINLINE_SHELL_LIBDIR=str(compositor_dir), WLR_HEADLESS_OUTPUTS="2",
                      MAINLINE_TRACE_INPUT="1", GDK_BACKEND="wayland", NO_AT_BRIDGE="1", GSK_RENDERER="cairo")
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
        initial = audio.snapshot()["outputs"][0]
        audio.change(["output", initial["id"], initial["serial"]])
        for app in ("Fixture Player", "Second Fixture"):
            stack.enter_context(process(["pw-play", "--target=fixture-primary", "-P", f'{{ application.name = "{app}" }}',
                                         stream_file], env, artifacts / (app.lower().replace(" ", "-") + ".log")))
        wait_for(lambda: len(audio.snapshot()["rows"]) == 2, "two working playback apps in the private graph", pipe)

        endpoint = runtime / "detail-probe.sock"
        log = artifacts / "session.log"
        compositor = stack.enter_context(process([compositor_dir / "mainline-compositor", "--headless-test", "--", sys.executable,
                                                 "-B", __file__, "--probe", endpoint], env, log))
        try:
            path = wait_for(lambda: next((p for p in runtime.glob("wayland-*") if p.is_socket()), None), "Wayland socket", compositor)
            env["WAYLAND_DISPLAY"] = str(path)
            wait_for(endpoint.is_socket, "GTK test bridge", compositor)
        except RuntimeError as error:
            raise RuntimeError(f"Native Quick Settings probe failed\n{log.read_text()}") from error

        def ask(*args):
            with socket.socket(socket.AF_UNIX) as peer:
                peer.settimeout(4)
                peer.connect(str(endpoint))
                peer.sendall(json.dumps(args).encode() + b"\n")
                peer.shutdown(socket.SHUT_WR)
                result = json.load(peer.makefile())
            assert "error" not in result, result
            return result["result"]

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

        def click(output, name, command="indicator"):
            x, y = ask(command, output, name)
            pointer.send(f"move {x} {y} {width} {height}")
            if command == "detail-point":
                time.sleep(.10)
            pointer.send("press")
            if command == "detail-point":
                time.sleep(.05)
            pointer.send("release")

        def panel(output, kind):
            state = ask("state")[output]
            return state if state["kind"] == kind and state["details"] and state["details"][1] else None

        def record(name, output, state):
            path = artifacts / (name + ".png")
            subprocess.run(["grim", "-s", "1", "-o", output, path], env=env, check=True, timeout=4)
            snapshots[name] = {"output": output, "panel_size": state["size"],
                               "file": path.name, "sha256": hashlib.sha256(path.read_bytes()).hexdigest()}

        wait_for(lambda: len(ask("state")) == 2 and all(ask("state")[left][name] for name in ("wifi", "bluetooth", "volume")),
                 "three live status indicators", compositor)
        click(left, "wifi")
        def fitted(output, kind):
            state = panel(output, kind)
            return state if state and state["content"] > 0 and state["viewport"] >= state["content"] else None

        wifi = wait_for(lambda: fitted(left, "wifi"), "visible content-sized Wi-Fi panel from status click", compositor)
        assert wifi["anchor_output"] and not ask("state")[right]["kind"]
        assert wifi["size"][1] < 290
        network = wifi["details"][1]["rows"][0]
        assert network["ssid"] == "Private" and not network["connected"]
        record("wifi", left, wifi)
        ask("item", left, network["target"])
        wait_for(lambda: ask("state")[left]["size"][1] > wifi["size"][1], "inline Wi-Fi prompt expands its card", compositor)
        record("wifi-password", left, ask("state")[left])
        assert not ask("password-visible", left)
        click(left, "password-reveal", "detail-point")
        wait_for(lambda: ask("password-visible", left), "Wi-Fi password reveal through pointer", compositor)
        time.sleep(.32)  # A separate click, outside the GTK double-click interval.
        click(left, "password-reveal", "detail-point")
        wait_for(lambda: not ask("password-visible", left), "Wi-Fi password mask restored", compositor)
        assert ask("dimensions", left, ["password-reveal"])["password-reveal"] == 40
        click(left, network["target"], "detail-point")
        wait_for(lambda: not ask("password-open", left), "inline Wi-Fi form collapses from its card", compositor)
        time.sleep(.32)
        click(left, network["target"], "detail-point")
        wait_for(lambda: ask("password-open", left), "inline Wi-Fi form reopens from its card", compositor)
        ask("password", left, "test-key-only")
        wait_for(lambda: panel(left, "wifi")["details"][1]["rows"][0]["connected"], "secured Wi-Fi join on private bus", compositor)
        ask("long-list", left)
        wait_for(lambda: ask("overflow", left) and ask("state")[left]["viewport"] >= 350,
                 "bounded long wireless list fills the viewport", compositor)
        overflow = ask("state")[left]
        assert overflow["size"][1] < 550
        record("bounded-list", left, overflow)

        click(right, "bluetooth")
        bt = wait_for(lambda: fitted(right, "bluetooth"), "visible Bluetooth list on the neighboring output", compositor)
        assert bt["anchor_output"] and not ask("state")[left]["kind"]
        assert bt["details"][1]["rows"][0]["name"] == "Mouse"
        record("bluetooth", right, bt)
        click(right, "device-filter", "detail-point")
        assert ask("filter", right, "unmatched") == {"visible": [False], "empty": True}
        record("bluetooth-filter-empty", right, ask("state")[right])
        assert ask("filter", right, "mOuSe") == {"visible": [True], "empty": False}
        assert ask("dimensions", right, ["device-filter", "search"]) == {"device-filter": 40, "search": 40}
        ask("item", right, "search")
        wait_for(lambda: panel(right, "bluetooth")["details"][1]["scanning"], "Bluetooth discovery on private bus", compositor)
        record("bluetooth-scanning", right, ask("state")[right])
        ask("item", right, "search")
        wait_for(lambda: not panel(right, "bluetooth")["details"][1]["scanning"], "stop Bluetooth discovery", compositor)
        ask("item", right, ADDRESS)
        wait_for(lambda: panel(right, "bluetooth")["details"][1]["prompt"], "Bluetooth agent confirmation", compositor)
        record("bluetooth-pair", right, ask("state")[right])
        ask("confirm", right)
        wait_for(lambda: panel(right, "bluetooth")["details"][1]["rows"][0]["paired"], "Bluetooth pairing confirmed", compositor)
        ask("item", right, ADDRESS)
        wait_for(lambda: panel(right, "bluetooth")["details"][1]["rows"][0]["connected"], "Bluetooth connected", compositor)

        click(left, "volume")
        sound = wait_for(lambda: fitted(left, "audio"), "visible audio controls from volume status click", compositor)
        assert sound["anchor_output"] and not ask("state")[right]["kind"]
        graph = sound["details"][1]
        assert {o["name"] for o in graph["outputs"]} == {"Fixture Speakers", "Fixture Headphones"}
        new_output = next(item for item in graph["outputs"] if not item["selected"])
        ask("output", left, f'{new_output["id"]}:{new_output["serial"]}')
        actual = wait_for(lambda: next((v for v in audio.inventory()[0] if v["id"] == new_output["id"] and v["selected"]), None),
                          "live audio output changed", pipe)
        assert actual["serial"] == new_output["serial"]
        sound = wait_for(lambda: fitted(left, "audio"), "audio panel still active", compositor)
        app = sound["details"][1]["rows"][0]
        assert app["name"] == "Fixture Player"
        master = Controls().sound()
        second = sound["details"][1]["rows"][1]
        assert second["name"] == "Second Fixture"
        ask("app-volume", left, [[app["id"], app["serial"]], 37])
        wait_for(lambda: any(v["id"] == app["id"] and v["percent"] == 37 for v in audio.snapshot()["rows"]),
                 "real app volume changed", pipe)
        assert Controls().sound() == master
        assert next(row for row in audio.snapshot()["rows"] if row["name"] == second["name"]) == second
        try:
            audio.change(["stream", app["id"], str(int(app["serial"]) + 1), "50"])
        except ValueError:
            pass
        else:
            raise AssertionError("A stale audio client identity was accepted")
        sound = wait_for(lambda: (state := fitted(left, "audio")) and state["details"][1]["rows"][0]["percent"] == 37 and state,
                         "the visible slider reflects real playback volume", compositor)
        record("audio", left, sound)
        ask("app-mute", left, [app["id"], app["serial"]])
        wait_for(lambda: any(v["id"] == app["id"] and v["muted"] for v in audio.snapshot()["rows"]),
                 "per-application mute changed the real stream", pipe)
        wait_for(lambda: panel(left, "audio")["details"][1]["rows"][0]["muted"], "muted state appears in Audio", compositor)
        assert Controls().sound() == master
        assert next(row for row in audio.snapshot()["rows"] if row["name"] == second["name"]) == second
        ask("app-mute", left, [app["id"], app["serial"]])
        wait_for(lambda: any(v["id"] == app["id"] and not v["muted"] and v["percent"] == 37
                             for v in audio.snapshot()["rows"]), "unmute preserves playback volume", pipe)
        pointer.send(f"move 30 300 {width} {height}")
        pointer.send("press")
        pointer.send("release")
        wait_for(lambda: not ask("state")[left]["kind"], "outside desktop click dismisses audio", compositor)
        click(left, "volume")
        wait_for(lambda: panel(left, "audio"), "audio reopens", compositor)
        click(left, "volume")
        wait_for(lambda: not ask("state")[left]["kind"], "same status click closes audio", compositor)
        objects = Controls().call(BLUEZ, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects")[0]
        assert not objects[HCI][ADAPTER]["Discovering"]
        click(left, "panel")
        quick = wait_for(lambda: ask("quick-controls", left), "original quick settings remain available", compositor)
        assert quick["radios"]["wifi"] == {"detail": "Private", "enabled": True}
        assert quick["sliders"]["volume"] == Controls().sound()["percent"]
        assert quick["viewport"] >= quick["content"] >= 220, quick
        record("quick", left, ask("state")[left])
        x, y = ask("quick-detail-point", left, "wifi")
        pointer.send(f"move {x} {y} {width} {height}")
        pointer.send("press")
        pointer.send("release")
        from_quick = wait_for(lambda: fitted(left, "wifi"), "Wi-Fi tile opens details without toggling the radio", compositor)
        assert from_quick["details"][0]["enabled"] and from_quick["details"][1]["rows"][0]["connected"]

    manifest = ROOT / "SOURCE_MANIFEST.json"
    if manifest.is_file():
        commit = json.loads(manifest.read_text())["base_commit"]
        tracked_diff = None
    else:
        commit = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        tracked_diff = subprocess.check_output(["git", "status", "--porcelain"], cwd=ROOT, text=True).strip()
    receipt = {"source_commit": commit, "tracked_diff": tracked_diff,
               "theme": theme, "outputs": outputs, "wayland_pointer_status_clicks": ["wifi", "bluetooth", "volume", "quick"],
               "private_dbus": ["Wi-Fi masked/revealed input and WPA join",
                                "Bluetooth discovery/stop, filter, pair/connect and cleanup"],
               "private_pipewire": ["two audio sinks", "select default", "app volume 37%", "app mute and unmute",
                                    "master and the second app unchanged", "reject a stale audio stream"],
               "screenshots": snapshots}
    (artifacts / "receipt.json").write_text(json.dumps(receipt, indent=2) + "\n")
    print("PASS native status clicks, bounded detail panels, radio actions, audio routing and application volume")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--probe"]:
        probe(sys.argv[2])
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--artifacts", type=Path, required=True)
        parser.add_argument("--compositor-dir", type=Path, default=COMP)
        parser.add_argument("--theme", choices=("daylight", "graphite"), default="graphite")
        parser.add_argument("--mixed", action="store_true", help="Use QHD and a rotated 1.5× display")
        args = parser.parse_args()
        run(args.artifacts, args.compositor_dir.resolve(), args.theme, args.mixed)
