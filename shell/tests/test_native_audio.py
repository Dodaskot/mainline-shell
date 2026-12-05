#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise native audio controls against a completely private PipeWire graph."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "shell"))
from audio_controls import AudioControls
from test_motion_wayland import process
from test_sway_session import wait_for


def exercise(artifacts):
    artifacts.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="mainline-audio-") as directory, ExitStack() as stack:
        root = Path(directory)
        runtime = root / "runtime"
        runtime.mkdir(mode=0o700)
        config = root / "config"
        conf = config / "pipewire/pipewire.conf.d"
        conf.mkdir(parents=True)
        for key in ("PIPEWIRE_REMOTE", "PIPEWIRE_CONFIG_DIR", "PIPEWIRE_CONFIG_NAME", "PULSE_SERVER",
                    "DBUS_SESSION_BUS_ADDRESS", "WAYLAND_DISPLAY", "DISPLAY", "SWAYSOCK"):
            os.environ.pop(key, None)
        os.environ.update(HOME=directory, XDG_RUNTIME_DIR=str(runtime), XDG_CONFIG_HOME=str(config),
                          XDG_DATA_HOME=str(root / "data"), XDG_CACHE_HOME=str(root / "cache"),
                          PIPEWIRE_RUNTIME_DIR=str(runtime), DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={root}/no-system-bus",
                          MAINLINE_SHELL_LIBDIR=str(ROOT / "ui"))
        (conf / "90-fixture.conf").write_text("context.objects = [\n" + "\n".join(
            '{ factory = adapter args = { factory.name = support.null-audio-sink '
            f'node.name = "fixture-{key}" node.description = "{name}" '
            'media.class = Audio/Sink audio.position = [ FL FR ] } }'
            for key, name in (("primary", "Fixture Speakers"), ("second", "Fixture Headphones"))) + "\n]\n")
        session_bus = root / "bus"
        env = os.environ.copy()
        bus = stack.enter_context(process(["dbus-daemon", "--session", "--nofork", f"--address=unix:path={session_bus}"],
                                          env, artifacts / "bus.log"))
        wait_for(session_bus.is_socket, "private D-Bus", bus)
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = f"unix:path={session_bus}"
        env = os.environ.copy()
        pipe = stack.enter_context(process(["pipewire"], env, artifacts / "pipewire.log"))
        wait_for((runtime / "pipewire-0").is_socket, "private PipeWire", pipe)
        stack.enter_context(process(["wireplumber", "--profile", "policy"], env, artifacts / "wireplumber.log"))
        audio = AudioControls()

        def state():
            try:
                return audio.snapshot()
            except (ValueError, OSError, subprocess.SubprocessError):
                return {"sound": None, "rows": [], "outputs": []}

        wait_for(lambda: len(state()["outputs"]) == 2 and state()["sound"], "two native sinks", pipe)
        start = state()
        next_sink = next(o for o in start["outputs"] if not o["selected"])
        audio.change(["output", next_sink["id"], next_sink["serial"]])
        wait_for(lambda: any(o["selected"] and o["id"] == next_sink["id"] for o in state()["outputs"]), "default sink change", pipe)
        audio.set_master(25)
        wait_for(lambda: state()["sound"] and state()["sound"]["percent"] == 25, "master volume", pipe)
        # Compare with the independently installed reference tool, tests only.
        ref = subprocess.check_output(["wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"], env=env, text=True)
        assert ref.startswith("Volume: 0.25"), ref
        audio.mute_master(True)
        wait_for(lambda: state()["sound"]["muted"], "master mute", pipe)
        audio.mute_master(False)
        wait_for(lambda: state()["sound"] == {"percent": 25, "muted": False}, "master unmute", pipe)

        sample = root / "sample.wav"
        with wave.open(str(sample), "wb") as file:
            file.setparams((1, 2, 48000, 0, "NONE", "not compressed"))
            file.writeframes(bytes(48_000 * 2 * 60))
        for name in ("Fixture Player", "Second Fixture"):
            stack.enter_context(process(["pw-play", "--target=fixture-primary", "-P", f'{{ application.name = "{name}" }}', sample],
                                        env, artifacts / (name + ".log")))
        wait_for(lambda: len(state()["rows"]) == 2, "two playback streams", pipe)
        first, second = state()["rows"]
        master = state()["sound"]
        audio.change(["stream", first["id"], first["serial"], "37"])
        wait_for(lambda: any(r["id"] == first["id"] and r["percent"] == 37 for r in state()["rows"]), "per-app volume", pipe)
        assert state()["sound"] == master
        assert state()["rows"][1] == second
        try:
            audio.change(["stream", first["id"], str(int(first["serial"]) + 1), "50"])
        except ValueError:
            pass
        else:
            raise AssertionError("Stale serial accepted")
        audio.change(["mute", first["id"], first["serial"], "1"])
        wait_for(lambda: state()["rows"][0]["muted"], "per-app mute", pipe)
        audio.change(["mute", first["id"], first["serial"], "0"])
        wait_for(lambda: state()["rows"][0]["percent"] == 37 and not state()["rows"][0]["muted"], "per-app unmute", pipe)
        assert state()["rows"][1] == second
        assert state()["sound"] == master
        (artifacts / "snapshot.json").write_text(json.dumps(state(), indent=2))
        print("PASS output selection, master volume/mute, isolated per-app volume/mute, stale serial rejected")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts", type=Path, required=True)
    exercise(parser.parse_args().artifacts)
