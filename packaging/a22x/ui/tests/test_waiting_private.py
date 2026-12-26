# SPDX-License-Identifier: GPL-3.0-or-later
"""Run Calls with synthetic MM objects, a private audio spy and no dial target."""

import argparse
import contextlib
import os
from pathlib import Path
import resource
import select
import subprocess
import sys
import tempfile
import time

import dbus
import dbus.service
from gi.repository import GLib, Gio

from test_calls_phosh_private import compile_client
from test_frontends_private import isolated_worker, profile, verify_worker

MM = "org.freedesktop.ModemManager1"
ROOT = "/org/freedesktop/ModemManager1"
MODEM = MM + ".Modem"
VOICE = MODEM + ".Voice"
REG = MODEM + ".Modem3gpp"
SIM = MM + ".Sim"
CALL = MM + ".Call"
AUDIO = "org.a22x.CallAudio"
SESSION = "org.mobian_project.CallAudio"
OM = "org.freedesktop.DBus.ObjectManager"
PROPS = "org.freedesktop.DBus.Properties"
TEST = "org.a22x.Replay1"
FEEDBACK = "org.sigxcpu.Feedback"
NOTIFY = "org.freedesktop.Notifications"
U = dbus.UInt32
O = dbus.ObjectPath
RING, ACTIVE, HELD, WAIT, ENDED = range(3, 8)
REASON_ACCEPTED, REASON_TERMINATED = 3, 4  # MMCallStateReason
HERE = Path(__file__).resolve().parent


class Object(dbus.service.Object):
    def __init__(self, service, path, props):
        super().__init__(service.bus, path)
        self.service, self.path, self.props = service, path, props
        service.objects[path] = self

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, name):
        return self.props.get(name, {})

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, name, key):
        return self.props[name][key]

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, name, changes, invalidated):
        pass

    def change(self, name, **updates):
        self.props[name].update(updates)
        self.PropertiesChanged(name, updates, [])


class Root(Object):
    @dbus.service.method(OM, in_signature="", out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return {p: obj.props for p, obj in self.service.objects.items() if p.startswith(ROOT + "/")}

    @dbus.service.method(AUDIO, in_signature="b", out_signature="b")
    def SetMute(self, value):
        self.service.unwanted.append("mute")
        return False

    @dbus.service.method(AUDIO, in_signature="b", out_signature="b")
    def SetSpeaker(self, value):
        self.service.unwanted.append("speaker")
        return False

    @dbus.service.method(AUDIO, in_signature="b", out_signature="b")
    def SetBluetooth(self, value):
        self.service.unwanted.append("bluetooth")
        return False


class Audio(Object):
    @dbus.service.method(SESSION, in_signature="u", out_signature="b")
    def SelectMode(self, mode):
        self.service.modes.append(int(mode))
        self.change(SESSION, AudioMode=U(mode))
        return True

    @dbus.service.method(SESSION, in_signature="b", out_signature="b")
    def EnableSpeaker(self, value):
        self.service.unwanted.append("session speaker")
        return False

    @dbus.service.method(SESSION, in_signature="b", out_signature="b")
    def MuteMic(self, value):
        self.service.unwanted.append("session mute")
        return False


class Notifications(Object):
    @dbus.service.method(NOTIFY, in_signature="susssasa{sv}i", out_signature="u")
    def Notify(self, app, replaces, icon, summary, body, actions, hints, timeout):
        return U(1)

    @dbus.service.method(NOTIFY, in_signature="u", out_signature="")
    def CloseNotification(self, notification):
        pass


class Feedback(Object):
    next_id = 1

    @dbus.service.method(FEEDBACK, in_signature="ssa{sv}i", out_signature="u")
    def TriggerFeedback(self, app, event, hints, timeout):
        self.next_id += 1
        if event == "phone-incoming-call":
            self.service.rings.append(str(hints.get("profile", "full")))
        return self.next_id

    @dbus.service.method(FEEDBACK, in_signature="u", out_signature="")
    def EndFeedback(self, event):
        GLib.idle_add(self.FeedbackEnded, event, 0)

    @dbus.service.signal(FEEDBACK, signature="uu")
    def FeedbackEnded(self, event, reason):
        pass


class Voice(Object):
    @dbus.service.signal(VOICE, signature="o")
    def CallAdded(self, path):
        pass

    @dbus.service.signal(VOICE, signature="o")
    def CallDeleted(self, path):
        pass

    @dbus.service.method(VOICE, in_signature="o", out_signature="")
    def DeleteCall(self, path):
        self.service.deletes.append(path)

    @dbus.service.method(VOICE, in_signature="", out_signature="")
    def HoldAndAccept(self):
        self.service.unwanted.append("generic swap")

    @dbus.service.method(VOICE, in_signature="", out_signature="")
    def HangupAndAccept(self):
        self.service.unwanted.append("replace")

    @dbus.service.method(VOICE, in_signature="", out_signature="")
    def HangupAll(self):
        self.service.unwanted.append("hangup all")

    @dbus.service.method(VOICE, in_signature="b", out_signature="")
    def CallWaitingSetup(self, flag):
        self.service.unwanted.append("network policy")

    def publish(self, *legs):
        self.change(VOICE, Calls=dbus.Array([leg.path for leg in legs], signature="o"))

    def add(self, index, state, *, incoming=True, publish=True):
        leg = Call(self.service, ROOT + "/Call/" + str(index), {
            CALL: dict(Direction=dbus.Int32(1 if incoming else 2), State=dbus.Int32(state), StateReason=dbus.Int32(2),
                       Number="", A22xCanHold=False, Multiparty=False)
        })
        if publish:
            paths = [*self.props[VOICE]["Calls"], leg.path]
            self.change(VOICE, Calls=dbus.Array(paths, signature="o"))
        self.CallAdded(leg.path)
        return leg

    def drop(self, leg):
        self.change(VOICE, Calls=dbus.Array([p for p in self.props[VOICE]["Calls"] if p != leg.path],
                                          signature="o"))
        self.CallDeleted(leg.path)


class Call(Object):
    @dbus.service.signal(CALL, signature="iiu")
    def StateChanged(self, old, new, reason):
        pass

    def report(self, state, hold=False, *, reverse=False):
        old = self.props[CALL]["State"]
        reason = REASON_TERMINATED if state == ENDED else REASON_ACCEPTED
        if reverse:
            self.StateChanged(old, state, reason)
        self.change(CALL, State=dbus.Int32(state), StateReason=dbus.Int32(reason), A22xCanHold=hold)
        if not reverse:
            self.StateChanged(old, state, reason)

    def action(self, name, destination):
        assert destination == self.service.bus.get_unique_name()
        self.service.operations.append((name, self.path))

    @dbus.service.method(CALL, in_signature="", out_signature="", destination_keyword="target")
    def Accept(self, target=None):
        self.action("accept", target)

    @dbus.service.method(CALL, in_signature="", out_signature="", destination_keyword="target")
    def Hangup(self, target=None):
        self.action("hangup", target)

    @dbus.service.method(CALL, in_signature="b", out_signature="", destination_keyword="target")
    def A22xSetHeld(self, held, target=None):
        self.action("hold" if held else "resume", target)


class Service:
    root_type = Root
    line_type = Voice

    def __init__(self, f, *, desktop=True):
        self.fixture = f
        self.bus = dbus.bus.BusConnection(f.address)
        self.objects, self.lines = {}, []
        self.unwanted, self.deletes, self.operations, self.modes = [], [], [], []
        self.rings = []
        self.notifications = Notifications(self, "/org/freedesktop/Notifications", {})
        self.feedback = Feedback(self, "/org/sigxcpu/Feedback", {FEEDBACK: dict(Profile="full")})
        self.root = self.root_type(self, ROOT, {
            AUDIO: dict(Speaker=False, Mute=False, BluetoothRequested=False,
                        BluetoothActive=False, BluetoothBlocked=False)
        })
        self.audio = Audio(self, "/org/mobian_project/CallAudio", {
            SESSION: dict(AudioMode=U(0), SpeakerState=U(0), MicState=U(1))
        })
        sims = [O(ROOT + "/SIM/" + str(i)) for i in (1, 2)]
        for index, sim in enumerate(sims, 1):
            Object(self, sim, {SIM: dict(Active=True, OperatorName="")})
            self.lines.append(self.line_type(self, ROOT + "/Modem/" + str(index), {
                MODEM: dict(
                    Model="Line " + str(index), Plugin="a22x", State=dbus.Int32(8), Sim=sim,
                    SimSlots=dbus.Array(sims, signature="o"), PrimarySimSlot=U(index),
                    UnlockRequired=U(1), CurrentCapabilities=U(4), PowerState=U(3),
                ),
                REG: dict(RegistrationState=U(1), OperatorName=""),
                VOICE: dict(Calls=dbus.Array([], signature="o"), A22xCallManagement=True,
                            EmergencyOnly=False),
            }))
        names = (MM, TEST, SESSION, FEEDBACK, NOTIFY) if desktop else (MM, TEST)
        for name in names:
            assert (self.bus.request_name(name, dbus.bus.NAME_FLAG_DO_NOT_QUEUE)
                    == dbus.bus.REQUEST_NAME_REPLY_PRIMARY_OWNER)
            assert f.bus.get_name_owner(name) == self.bus.get_unique_name()

    def close(self):
        self.bus.close()


def pump():
    context = GLib.MainContext.default()
    for _ in range(128):
        if not context.pending():
            break
        context.iteration(False)


def until(fn, timeout=35):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        pump()
        if result := fn():
            return result
        time.sleep(0.008)
    raise TimeoutError("synthetic event did not arrive")


class Client:
    def __init__(self, process, service):
        self.p, self.s = process, service

    def ask(self, command=None):
        if command:
            self.p.stdin.write((command + "\n").encode())
            self.p.stdin.flush()

        def read():
            if self.p.poll() is not None:
                raise RuntimeError(("GTK client exited", self.p.poll()))
            if select.select([self.p.stdout], [], [], 0.008)[0]:
                line = self.p.stdout.readline()
                if line.startswith(b"@"):
                    return line[1:].decode().strip()
            return None

        return until(read)

    def view(self, mode, **fields):
        names = "line answer wait hold other route keep mute speaker controls sensitive".split()
        history = []

        def match():
            row = self.ask("s")
            if history[-1:] != [row]:
                history.append(row)
            values = row.split()
            if values[:2] != ["view", mode]:
                return False
            parsed = dict(zip(names, map(int, values[2:]), strict=True))
            return all(parsed[key] == expected for key, expected in fields.items())

        try:
            until(match, 5)
        except TimeoutError:
            raise AssertionError((mode, fields, history[-4:])) from None

    def count(self, live):
        until(lambda: self.ask("n") == f"count {live} 2")

    def quiet(self, expected):
        for _ in range(6):
            self.ask("n")
            pump()
            time.sleep(0.012)
        assert not self.s.unwanted, self.s.unwanted
        assert self.s.operations == expected, [item[0] for item in self.s.operations]

    def blocked_remote_request(self, method):
        bus = self.s.fixture.bus
        owner = bus.get_name_owner("org.gnome.Calls")
        root = bus.get_object(owner, "/org/gnome/Calls", introspect=False)
        objects = dbus.Interface(root, OM).GetManagedObjects(timeout=2)
        iface = "org.gnome.Calls.Call"
        incoming = [path for path, obj in objects.items() if iface in obj and obj[iface]["State"] == 5]
        assert len(incoming) == 1
        call = dbus.Interface(bus.get_object(owner, incoming[0], introspect=False), iface)
        try:
            getattr(call, method)(timeout=2)
        except dbus.DBusException as error:
            code = Gio.IOErrorEnum.BUSY if method == "Accept" else Gio.IOErrorEnum.CLOSED
            assert error.get_dbus_name().endswith(f".Code{int(code)}"), error.get_dbus_name()
        else:
            raise AssertionError("an unqualified remote operation was accepted")

    def click(self, button, name, leg):
        expected = [*self.s.operations, (name, leg.path)]
        assert self.ask(button) == "clicked"
        until(lambda: len(self.s.operations) >= len(expected))
        self.quiet(expected)


@contextlib.contextmanager
def session(fixture, build, binary, service_type=Service):
    with fixture(start=False) as f, tempfile.TemporaryDirectory() as home:
        assert f.address.startswith("unix:path=/tmp/a22x-v5-bus-")
        assert f.environment["DBUS_SYSTEM_BUS_ADDRESS"] == f.environment["DBUS_SESSION_BUS_ADDRESS"] == f.address
        assert not any(f.bus.name_has_owner(name) for name in (MM, TEST, SESSION, FEEDBACK, NOTIFY))
        service = service_type(f)
        env = profile(f.environment, Path(home))
        env.update(G_DEBUG="fatal-criticals", LC_ALL="C.UTF-8", CALLS_RECORD_DIR=home + "/history",
                   GSETTINGS_SCHEMA_DIR=str(build / "data"), CALLS_PLUGIN_DIR=str(build / "plugins"))
        try:
            with subprocess.Popen([binary], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  bufsize=0) as p:
                try:
                    c = Client(p, service)
                    assert c.ask() == "ready"
                    c.count(0)
                    yield c, service, *service.lines
                    assert not service.unwanted
                    p.stdin.write(b"q\n")
                    p.stdin.flush()
                    until(lambda: p.poll() is not None)
                    assert p.returncode == 0
                finally:
                    if p.poll() is None:
                        p.kill()
        finally:
            service.close()


def check(fixture, build, binary):
    with session(fixture, build, binary) as (c, service, one, two):
        active = one.add(10, ACTIVE)
        c.view("single", line=1, route=1)
        waiting = one.add(11, WAIT)
        c.view("wait", line=1, wait=1)
        waiting.report(RING)
        c.view("busy", answer=0, wait=0)
        active.report(ENDED)
        one.drop(active)
        c.view("ring", answer=1, wait=0, route=0)
        c.quiet([])
        waiting.report(ENDED)
        one.drop(waiting)
        c.count(0)
        c.quiet([])
        assert service.modes == [1, 0], service.modes
        print("PASS unanswered surviving call does not leave call audio engaged", flush=True)

    with session(fixture, build, binary) as (c, service, one, two):
        active = one.add(1, ACTIVE)
        c.view("single", line=1, route=1, mute=1, speaker=1, other=0, wait=0)
        c.count(1)
        c.quiet([])
        assert service.modes == [1], service.modes
        print("PASS one active call acquires audio, no invented waiting leg", flush=True)

        waiting = one.add(2, WAIT)
        c.view("wait", line=1, route=0, answer=0, wait=1, other=1, keep=1)
        c.count(2)
        assert c.ask("u") == "plain"
        assert c.ask("a") == "disabled"
        c.blocked_remote_request("Accept")
        c.quiet([])
        print("PASS same line needs explicit Hold and answer", flush=True)

        assert service.rings == ["quiet"], service.rings
        assert c.ask("v") == "clicked"
        c.view("busy", line=1, route=1, wait=0, hold=0, other=1, mute=1, speaker=1)
        assert c.ask("t") == "disabled"
        assert c.ask("v") == "clicked"
        c.view("wait", line=1, route=0, answer=0, wait=1, other=1)
        c.quiet([])
        print("PASS quiet feedback and page navigation do not command the network", flush=True)

        c.click("w", "accept", waiting)
        c.view("wait", wait=0, route=0)
        assert c.ask("w") == "disabled"
        c.quiet([("accept", waiting.path)])
        print("PASS one pinned per-call Accept, no optimistic activation or implicit retry", flush=True)

        waiting.report(ACTIVE, True, reverse=True)
        c.view("busy", line=1, route=0, hold=0, mute=0, speaker=0)
        active.report(HELD, True)
        c.view("swap", line=1, route=1, hold=1, mute=1, speaker=1, other=1)
        assert 0 not in service.modes
        print("PASS reversed reports and overlap grant controls only after convergence", flush=True)
        assert c.ask("v") == "clicked"
        c.view("swap", line=1, route=0, hold=1, mute=0, speaker=0)
        c.click("t", "resume", active)
        c.view("swap", route=0, hold=1)
        waiting.report(HELD, True)
        active.report(ACTIVE, True)
        c.view("swap", route=1, mute=1, hold=1)
        c.click("t", "hold", active)
        c.view("swap", route=1, hold=1)
        active.report(HELD, True)
        waiting.report(ACTIVE, True)
        c.view("swap", route=1, hold=1)
        c.quiet([("accept", waiting.path), ("resume", active.path), ("hold", active.path)])
        assert 0 not in service.modes
        print("PASS explicit hold and resume target the displayed leg, follow confirmed swap", flush=True)

        active.report(ENDED)
        one.drop(active)
        c.view("single", route=1, other=0, hold=1)
        c.count(1)
        assert 0 not in service.modes
        waiting.report(ENDED)
        c.count(0)
        until(lambda: service.modes[-1:] == [0], 4)
        one.drop(waiting)
        c.quiet([("accept", waiting.path), ("resume", active.path), ("hold", active.path)])
        assert service.modes.count(0) == 1
        print("PASS ending held page preserves audio, last active leg releases it once", flush=True)

    with session(fixture, build, binary) as (c, service, one, two):
        active = one.add(3, ACTIVE)
        c.view("single", line=1, route=1)
        incoming = two.add(4, RING)
        c.view("other", line=2, route=0, answer=0, wait=0, hold=0, other=1, keep=1)
        assert c.ask("u") == "plain"
        assert c.ask("w") == "disabled" and c.ask("a") == "disabled"
        incoming.report(WAIT)
        c.view("other", line=2, answer=0, wait=0)
        incoming.report(RING)
        c.view("other", line=2, answer=0, wait=0)
        assert c.ask("v") == "clicked"
        c.view("other", line=1, route=1, other=1, mute=1)
        assert c.ask("v") == "clicked"
        c.view("other", line=2, route=0)
        c.quiet([])
        assert service.modes == [1], service.modes
        assert service.rings == ["quiet"]
        print("PASS different modems never offer a same-line swap or take audio on arrival", flush=True)

        c.click("h", "hangup", incoming)
        incoming.report(ENDED)
        two.drop(incoming)
        c.count(1)
        c.view("single", line=1, route=1, mute=1, other=0)
        assert service.modes == [1]
        print("PASS explicit decline addresses only the incoming object and restores current call", flush=True)

        incoming = two.add(5, RING)
        c.view("other", line=2, answer=0, wait=0)
        active.report(ENDED)
        one.drop(active)
        c.count(1)
        c.view("ring", line=2, route=0, answer=1, wait=0, other=0)
        c.quiet([("hangup", ROOT + "/Call/4")])
        c.click("a", "accept", incoming)
        incoming.report(ACTIVE)
        c.view("single", line=2, route=1, mute=1, speaker=1)
        print("PASS surviving second line requires a fresh explicit ordinary answer", flush=True)

        overlap = one.add(6, ACTIVE)
        c.view("other", line=1, route=0, mute=0, speaker=0, keep=1)
        resets = service.modes.count(0)
        incoming.report(ENDED)
        two.drop(incoming)
        c.view("single", line=1, route=1, mute=1, speaker=1)
        c.quiet([("hangup", ROOT + "/Call/4"), ("accept", incoming.path)])
        assert service.modes.count(0) == resets
        print("PASS no default audio reset while another modem has an active call", flush=True)

    with session(fixture, build, binary) as (c, service, one, two):
        active = one.add(7, ACTIVE)
        c.view("single", route=1)
        incoming = one.add(8, RING)
        c.view("busy", answer=0, wait=0, route=0)
        assert c.ask("u") == "plain"
        incoming.report(WAIT)
        c.view("wait", answer=0, wait=1)
        one.change(VOICE, A22xCallManagement=False)
        c.view("busy", answer=0, wait=0)
        one.change(VOICE, A22xCallManagement=True)
        c.view("wait", wait=1)
        active.change(CALL, A22xCanHold=True)
        assert c.ask("v") == "clicked"
        c.view("busy", route=1, hold=0)
        assert c.ask("t") == "disabled"
        assert c.ask("v") == "clicked"
        c.view("wait", route=0)
        c.quiet([])
        print("PASS ringing is not waiting, capability loss and stale hold flags fail closed", flush=True)

        one.publish(active)
        c.view("checking", wait=0, answer=0)
        assert c.ask("u") == "plain"
        assert c.ask("w") == "disabled" and c.ask("h") == "disabled"
        c.blocked_remote_request("Hangup")
        c.blocked_remote_request("Accept")
        one.publish(active, incoming)
        c.view("wait", wait=1)
        one.drop(incoming)
        c.view("single", other=0, route=1)
        c.count(1)
        incoming.report(ACTIVE)
        c.quiet([])
        c.count(1)
        assert not service.deletes
        print("PASS roster loss disarms actions, CallDeleted without terminal signal retires the leg", flush=True)

        waiting = one.add(9, WAIT)
        c.view("wait", line=1, wait=1)
        for name in (MM, TEST):
            service.bus.release_name(name)
        replacement = Service(service.fixture, desktop=False)
        try:
            c.count(0)
            replacement.lines[0].add(7, ACTIVE)
            c.view("single", line=1, route=1)
            c.count(1)
            waiting.report(ACTIVE)
            c.quiet([])
            c.count(1)
            assert not service.deletes and not replacement.deletes
            assert not replacement.operations and not replacement.unwanted
            print("PASS owner replacement and reused object path cannot operate retired calls", flush=True)
        finally:
            replacement.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("calls_build", type=Path)
    parser.add_argument("native", type=Path)
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if not __debug__ or os.geteuid() == 0:
        parser.error("requires an unprivileged user and enabled assertions")
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    if not args.worker:
        with tempfile.TemporaryDirectory() as tmp:
            isolated_worker(Path(tmp), Path(__file__).resolve())
        return
    verify_worker()
    sys.path.insert(0, str(args.native.resolve() / "tests"))
    from private_fixture import fixture

    build = args.calls_build.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        binary = compile_client(build, "calls", Path(tmp), client_source=HERE / "waiting-private.c")
        check(fixture, build, binary)


if __name__ == "__main__":
    main()
