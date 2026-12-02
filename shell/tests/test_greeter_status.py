#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the installed greeter status plug-in on an isolated synthetic D-Bus."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from gi.repository import Gio, GLib

ROOT = Path(__file__).resolve().parents[2]
NETWORK = "org.freedesktop.NetworkManager"
NMPATH = "/org/freedesktop/NetworkManager"
CONNECTION = NMPATH + "/ActiveConnection/1"
ACCESS_POINT = NMPATH + "/AccessPoint/1"
BLUEZ = "org.bluez"
ADAPTER = "/org/bluez/hci0"
POWER = "org.freedesktop.UPower"
UPATH = "/org/freedesktop/UPower"
BATTERY = UPATH + "/devices/DisplayDevice"
V = GLib.Variant

QML_TEST = """import QtQuick
import QtTest
import "theme" as Greeter

TestCase {
    name: "SyntheticGreeterStatusBus"
    when: windowShown
    Greeter.Main {
        id: greeter
        useSystemStatus: true
    }

    function test_live_provider_changes() {
        tryVerify(() => greeter.systemStatus.batteryPercent === 73)
        compare(greeter.systemStatus.batteryCharging, true)
        compare(greeter.systemStatus.bluetooth, "connected")
        compare(greeter.systemStatus.wifiConnected, true)
        compare(greeter.systemStatus.wifiStrength, 86)
        tryVerify(() => greeter.systemStatus.bluetooth === "off"
                        && greeter.systemStatus.wifiConnected === undefined
                        && greeter.systemStatus.batteryPercent === undefined, 7500)
    }
}
"""


def register_providers():
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    powered = True
    properties = {
        (NMPATH, NETWORK): {"ActiveConnections": V("ao", [CONNECTION])},
        (CONNECTION, NETWORK + ".Connection.Active"): {
            "Type": V("s", "802-11-wireless"), "State": V("u", 2),
            "SpecificObject": V("o", ACCESS_POINT),
        },
        (ACCESS_POINT, NETWORK + ".AccessPoint"): {"Strength": V("y", 86)},
        (BATTERY, POWER + ".Device"): {
            "Type": V("u", 2), "IsPresent": V("b", True), "Percentage": V("d", 72.6), "State": V("u", 1),
        },
    }

    def disappear():
        nonlocal powered
        powered = False
        properties[NMPATH, NETWORK]["ActiveConnections"] = V("ao", [])
        properties[BATTERY, POWER + ".Device"]["IsPresent"] = V("b", False)
        return GLib.SOURCE_REMOVE

    def method(_bus, _sender, _path, _interface, name, _params, invocation):
        if name == "GetDisplayDevice":
            if powered:
                GLib.timeout_add(1000, disappear)
            invocation.return_value(V("(o)", (BATTERY,)))
        elif name == "GetManagedObjects":
            objects = {
                ADAPTER: {BLUEZ + ".Adapter1": {"Powered": V("b", powered)}},
                ADAPTER + "/dev_09_02_03_04_05_06": {
                    BLUEZ + ".Device1": {"Adapter": V("o", ADAPTER), "Connected": V("b", powered)}
                },
            }
            invocation.return_value(V("(a{oa{sa{sv}}})", (objects,)))

    def read(_bus, _sender, path, interface, name):
        return properties[path, interface][name]

    def register(path, interface, body):
        info = Gio.DBusNodeInfo.new_for_xml(f'<node><interface name="{interface}">{body}</interface></node>')
        bus.register_object(path, info.interfaces[0], method, read, None)

    for (path, interface), values in properties.items():
        register(path, interface, "".join(
            f'<property name="{name}" type="{value.get_type_string()}" access="read"/>'
            for name, value in values.items()
        ))
    register(UPATH, POWER, '<method name="GetDisplayDevice"><arg type="o" direction="out"/></method>')
    register("/", "org.freedesktop.DBus.ObjectManager",
             '<method name="GetManagedObjects"><arg type="a{oa{sa{sv}}}" direction="out"/></method>')
    for service in (POWER, BLUEZ, NETWORK):
        reply = bus.call_sync("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                              "RequestName", V("(su)", (service, 0)), None, Gio.DBusCallFlags.NONE, 1500)
        assert reply.unpack() == (1,)
    return bus


def main(qmltestrunner):
    with tempfile.TemporaryDirectory(prefix="mainline-greeter-status-") as directory:
        work = Path(directory)
        theme = work / "theme"
        theme.mkdir()
        for file in (ROOT / "shell" / "greeter").glob("*.qml"):
            shutil.copyfile(file, theme / file.name)
        build = work / "build"
        subprocess.run(["cmake", "-S", ROOT / "shell" / "greeter" / "providers", "-B", build,
                        "-DCMAKE_BUILD_TYPE=Release"], check=True)
        subprocess.run(["cmake", "--build", build], check=True)
        subprocess.run(["cmake", "--install", build, "--prefix", theme], check=True)
        test = work / "tst_status.qml"
        test.write_text(QML_TEST)
        bus = register_providers()
        loop = GLib.MainLoop()
        env = dict(os.environ, DBUS_SYSTEM_BUS_ADDRESS=os.environ["DBUS_SESSION_BUS_ADDRESS"],
                   QT_QPA_PLATFORM="minimal", QT_QUICK_CONTROLS_STYLE="Basic", LC_ALL="C")
        with subprocess.Popen([qmltestrunner, "-input", test], env=env) as process:
            def poll():
                if process.poll() is None:
                    return GLib.SOURCE_CONTINUE
                loop.quit()
                return GLib.SOURCE_REMOVE

            GLib.timeout_add(50, poll)
            loop.run()
            bus.close_sync()
            return process.returncode


if __name__ == "__main__":
    if sys.argv[1:2] != ["--private"]:
        sys.exit(subprocess.call(["dbus-run-session", "--", sys.executable, "-B", __file__,
                                  "--private", *sys.argv[1:]]))
    sys.exit(main(sys.argv[2]))
