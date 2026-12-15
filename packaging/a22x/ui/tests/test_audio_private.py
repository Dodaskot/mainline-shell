# SPDX-License-Identifier: GPL-3.0-or-later
"""Check A22x CallAudio controls and generic fallback on a private D-Bus."""

import argparse
import json
import os
import resource
import shlex
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib
from test_frontends_private import isolated_worker, profile, verify_worker

HERE = Path(__file__).resolve().parent
MM = "org.freedesktop.ModemManager1"
ROOT = "/org/freedesktop/ModemManager1"
MODEM = ROOT + "/Modem/42"
VOICE = MM + ".Modem.Voice"
CALL = ROOT + "/Call/7"
OTHER = ROOT + "/Call/11"
PROPS = "org.freedesktop.DBus.Properties"
AUDIO = "org.a22x.CallAudio"
CONTROL = "org.a22x.AudioCheck"
CA = "org.mobian_project.CallAudio"


class Object(dbus.service.Object):
    def __init__(self, bus, path, iface):
        super().__init__(bus, path)
        self.iface = iface
        self.properties = {}

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return self.properties if iface == self.iface else {}

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, key):
        return self.properties[key]

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changes, invalid):
        pass

    def update(self, **changes):
        self.properties.update(changes)
        self.PropertiesChanged(self.iface, changes, [])


class Audio(Object):
    def __init__(self, bus, counts):
        super().__init__(bus, ROOT, AUDIO)
        self.counts = counts
        self.destinations = []
        self.delay = False
        self.reply = None
        self.properties = dict(Speaker=False, BluetoothRequested=False, BluetoothBlocked=False)

    @dbus.service.method(AUDIO, in_signature="b", out_signature="b", destination_keyword="target")
    def SetBluetooth(self, on, target=None):
        self.destinations.append(target)
        self.counts[0] += 1
        self.update(BluetoothRequested=on)
        return True

    @dbus.service.method(AUDIO, in_signature="b", out_signature="b", destination_keyword="target")
    def SetSpeaker(self, on, target=None):
        self.destinations.append(target)
        self.counts[1] += 1
        self.update(Speaker=on)
        return True

    @dbus.service.method(
        AUDIO,
        in_signature="b",
        out_signature="b",
        destination_keyword="target",
        async_callbacks=("done", "error"),
    )
    def SetMute(self, on, done, error, target=None):
        self.destinations.append(target)
        self.counts[2] += 1
        if self.delay:
            self.reply = done
            return
        self.update(Mute=on)
        done(True)


class Manager:
    def __init__(self, address, counts):
        self.bus = dbus.bus.BusConnection(address, mainloop=DBusGMainLoop())
        self.audio = Audio(self.bus, counts)
        self.voice = Object(self.bus, MODEM, VOICE)
        self.voice.properties = {"Calls": dbus.Array([CALL], signature="o")}
        assert (
            self.bus.request_name(MM, dbus.bus.NAME_FLAG_DO_NOT_QUEUE)
            == dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER
        )

    def close(self):
        self.bus.release_name(MM)
        self.bus.close()


class Controller(dbus.service.Object):
    def __init__(self, f):
        self.control = dbus.bus.BusConnection(f.address, mainloop=DBusGMainLoop())
        super().__init__(self.control, "/org/a22x/AudioCheck")
        self.counts = [0, 0, 0]
        self.address = f.address
        self.manager = Manager(self.address, self.counts)
        assert (
            self.control.request_name(CONTROL, dbus.bus.NAME_FLAG_DO_NOT_QUEUE)
            == dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER
        )

    @dbus.service.method(CONTROL, in_signature="s", out_signature="suuu")
    def Step(self, action):
        a = self.manager.audio
        v = self.manager.voice
        if action == "no-bt":
            a.update(Mute=False)
        elif action == "ready":
            a.update(BluetoothActive=False)
        elif action == "invalidated":
            a.properties.pop("BluetoothActive")
            a.PropertiesChanged(AUDIO, {}, ["BluetoothActive"])
        elif action == "delay-mute":
            a.delay = True
        elif action == "refuse-mute":
            assert a.reply is not None
            a.reply(False)
            a.reply = None
            a.delay = False
        elif action == "removed":
            v.update(Calls=dbus.Array([OTHER], signature="o"))
        elif action == "check-relay":
            assert a.destinations == [MM, MM], a.destinations
        elif action == "connected":
            a.update(BluetoothActive=True)
        elif action == "blocked":
            a.update(BluetoothBlocked=True)
        elif action == "multiple":
            a.update(BluetoothBlocked=False, BluetoothRequested=False, BluetoothActive=False)
            v.update(Calls=dbus.Array([CALL, OTHER], signature="o"))
        elif action == "single":
            v.update(Calls=dbus.Array([CALL], signature="o"))
        elif action == "replace":
            assert a.destinations == [self.manager.bus.get_unique_name()] * 4, a.destinations
            self.manager.close()
            self.manager = Manager(self.address, self.counts)
            self.manager.audio.update(Mute=False, BluetoothActive=False)
        else:
            assert action in ["generic", "partial", "inspect", "stale"]
        return self.manager.bus.get_unique_name(), *self.counts


def finish(p):
    if p.poll() is None:
        p.terminate()
        try:
            p.wait(4)
        except subprocess.TimeoutExpired:
            p.kill()


def compile_client(build, out):

    entry = next(
        i
        for i in json.loads((build / "compile_commands.json").read_text())
        if i["file"].endswith("/tests/test-application.c")
    )
    tests = (build / entry["file"]).resolve().parents[1] / "subprojects/libcall-ui/tests"
    objects = []
    for source in (HERE / "audio-private.c", tests / "dummy-call.c"):
        cmd = shlex.split(entry["command"])
        obj = out / (source.stem + ".o")
        objects.append(str(obj))
        cmd[cmd.index(entry["file"])] = str(source)
        cmd[cmd.index("-o") + 1] = str(obj)
        for flag in ("-MT", "-MF"):
            if flag in cmd:
                cmd[cmd.index(flag) + 1] = str(obj if flag == "-MT" else obj.with_suffix(".d"))
        cmd += ["-I" + str(tests)]
        subprocess.run(cmd, cwd=build, check=True)
    link = shlex.split(
        subprocess.check_output(
            ["ninja", "-t", "commands", "tests/application"], cwd=build, text=True
        ).splitlines()[-1]
    )
    index = link.index(entry["output"])
    link[index : index + 1] = objects
    link[link.index("-o") + 1] = str(out / "audio-private")
    subprocess.run(link, cwd=build, check=True)
    return out / "audio-private"


def check(fixture, binary):
    with tempfile.TemporaryDirectory() as h, fixture(start=False) as f:
        home = Path(h)
        assert (
            f.environment["DBUS_SYSTEM_BUS_ADDRESS"]
            == f.environment["DBUS_SESSION_BUS_ADDRESS"]
            == f.address
        )
        assert (
            f.address.startswith("unix:path=/tmp/a22x-v5-bus-")
            and not f.bus.name_has_owner(MM)
            and not f.bus.name_has_owner(CA)
        )
        ctrl = Controller(f)
        env = profile(f.environment, home)
        env.update(G_DEBUG="fatal-criticals", LC_ALL="C.UTF-8")
        relay = HERE.parents[1] / "modem-userspace/root-usr/lib/a22x/lib/a22x-modem/a22x-callaudio"
        with subprocess.Popen([sys.executable, "-B", relay], env=env, cwd=home) as p:
            try:
                deadline = time.monotonic() + 10
                while not f.bus.name_has_owner(CA):
                    assert time.monotonic() < deadline and p.poll() is None
                    time.sleep(0.025)
                with subprocess.Popen([binary], env=env, cwd=home) as test:
                    try:
                        loop = GLib.MainLoop()
                        end = time.monotonic() + 40

                        def poll():
                            if (
                                test.poll() is not None
                                or time.monotonic() > end
                                or p.poll() is not None
                            ):
                                loop.quit()
                                return False
                            return True

                        GLib.timeout_add(25, poll)
                        loop.run()
                        assert test.poll() == 0, test.poll()
                    finally:
                        finish(test)
            finally:
                finish(p)
                ctrl.manager.close()
                ctrl.control.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "calls_build", type=Path, help="Calls Meson build with series.a22x and tests/application"
    )
    parser.add_argument("native", type=Path, help="Native checkout with tests/private_fixture.py")
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if not __debug__ or os.geteuid() == 0:
        parser.error("use an unprivileged user and enable assertions")
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    if not args.worker:
        with tempfile.TemporaryDirectory() as tmp:
            isolated_worker(Path(tmp), Path(__file__).resolve())
        return
    verify_worker()
    DBusGMainLoop(set_as_default=True)
    sys.path.insert(0, str(args.native.resolve() / "tests"))
    from private_fixture import fixture

    with tempfile.TemporaryDirectory() as tmp:
        binary = compile_client(args.calls_build.resolve(), Path(tmp))
        check(fixture, binary)


if __name__ == "__main__":
    main()
