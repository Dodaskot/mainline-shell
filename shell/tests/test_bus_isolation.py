#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""An outer AT-SPI bus must survive a headless test and a nested Mainline login."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from urllib.parse import unquote

from gi.repository import Gio
from private_bus import install_a11y_service, private_bus, start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


def bus_state():
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    address, = bus.call_sync("org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress",
                             None, None, Gio.DBusCallFlags.NONE, 5000, None).unpack()
    connection = Gio.DBusConnection.new_for_address_sync(
        address, Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT | Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION)
    connection.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus.Peer",
                         "Ping", None, None, Gio.DBusCallFlags.NONE, 3000, None)
    assert address.startswith("unix:path="), address
    path = Path(unquote(address.removeprefix("unix:path=").split(",")[0]))
    assert path.is_socket() and Path(os.environ["XDG_RUNTIME_DIR"]) in path.parents, path
    return dict(address=address, inode=path.stat().st_ino, guid=connection.get_guid(),
                session_guid=bus.get_guid())


def child(output, outer_runtime):
    assert os.environ["XDG_RUNTIME_DIR"] != outer_runtime
    assert "AT_SPI_BUS_ADDRESS" not in os.environ
    output.write_text(json.dumps(bus_state()))


def renderer_bus(endpoint):
    # Read only the private session address published to this fixture's renderer.
    try:
        renderer = int((endpoint.parent / "mainline-shell/shell.pid").read_text())
        fields = Path(f"/proc/{renderer}/environ").read_bytes().split(b"\0")
    except (OSError, ValueError):
        return None
    own_runtime = b"XDG_RUNTIME_DIR=" + os.fsencode(endpoint.parent)
    if own_runtime not in fields:
        return None
    assert not any(field.startswith(b"AT_SPI_BUS_ADDRESS=") for field in fields)
    prefix = b"DBUS_SESSION_BUS_ADDRESS="
    return next((os.fsdecode(field[len(prefix):]) for field in fields if field.startswith(prefix)), None)


def wayland_socket(runtime):
    return next((path for path in runtime.glob("wayland-*") if path.is_socket()), None)


def exercise(stage, out):
    out.mkdir(parents=True, exist_ok=True)
    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    original = bus_state()
    script = Path(__file__).resolve()
    test_file = runtime / "test-bus.json"
    assert private_bus([sys.executable, "-B", script, "--probe", test_file, runtime]) == 0
    test_bus = json.loads(test_file.read_text())
    assert bus_state() == original

    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), WLR_RENDERER="pixman",
               WLR_HEADLESS_OUTPUTS="1", DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system")
    with process([lib / "mainline-compositor", "--headless-test"], env, out / "outer.log") as outer:
        parent = wait_for(lambda: wayland_socket(runtime), "outer Mainline Wayland display", outer)
        outer_wayland_inode = parent.stat().st_ino
        data = runtime / "nested-data"
        install_a11y_service(data / "dbus-1/services")
        env.update(WAYLAND_DISPLAY=parent.name, WLR_BACKENDS="wayland",
                   XDG_DATA_HOME=str(data), AT_SPI_BUS_ADDRESS=original["address"])
        with process([stage / "bin/mainline-shell-mobile"], env, out / "nested.log") as session:
            endpoint = wait_for(lambda: next((path for path in runtime.glob("ml-mobile.*/wayland-*")
                                             if path.is_socket()), None), "nested Mainline Wayland display", session)
            address = wait_for(lambda: renderer_bus(endpoint), "nested renderer session bus", session)
            probe_env = dict(env, WAYLAND_DISPLAY=endpoint.name, XDG_RUNTIME_DIR=str(endpoint.parent),
                             DBUS_SESSION_BUS_ADDRESS=address)
            del probe_env["AT_SPI_BUS_ADDRESS"]
            display = subprocess.check_output(["wayland-info"], env=probe_env, text=True, timeout=5)
            outputs = re.findall(r"name:\s*'(WL-[^']+)'", display)
            assert outputs, display
            nested_file = endpoint.parent / "nested-bus.json"
            subprocess.run([sys.executable, "-B", script, "--probe", nested_file, runtime],
                           env=probe_env, check=True, timeout=15)
            nested = json.loads(nested_file.read_text())
            nested["output"] = outputs[0]

            session.terminate()
            assert session.wait(timeout=12) == 130
            assert not endpoint.parent.exists(), endpoint.parent

        assert outer.poll() is None and parent.stat().st_ino == outer_wayland_inode
        assert bus_state() == original

    for key in ("guid", "session_guid"):
        assert len({original[key], test_bus[key], nested[key]}) == 3, (key, original, test_bus, nested)
    assert bus_state() == original
    result = dict(outer=original, test=test_bus, nested=nested, outer_ping_after_exit=True)
    (out / "receipt.json").write_text(json.dumps(result, indent=2) + "\n")
    print(json.dumps(result))


if __name__ == "__main__":
    if sys.argv[1:2] == ["--probe"]:
        child(Path(sys.argv[2]), sys.argv[3])
    else:
        start_private_test()
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("--stage", required=True, type=Path, help="Native mobile stage prefix (the usr directory)")
        parser.add_argument("--artifacts", required=True, type=Path)
        args = parser.parse_args()
        exercise(args.stage.resolve(), args.artifacts.resolve())
