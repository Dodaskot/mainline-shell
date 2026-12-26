# SPDX-License-Identifier: GPL-3.0-or-later
"""Voicemail indicators and explicit session-only access on private synthetic lines."""

import argparse
import os
from pathlib import Path
import resource
import sys
import tempfile
import time

import dbus
import dbus.service

import test_waiting_private as waiting
from test_calls_phosh_private import compile_client
from test_frontends_private import isolated_worker, verify_worker
from test_waiting_private import CALL, MM, MODEM, ROOT, TEST, VOICE, O, U, session, until

HERE = Path(__file__).resolve().parent
AUTH = "org.a22x.ModemAuthority1"


class Authority(waiting.Root):
    def live(self, destination):
        assert destination == self.service.bus.get_unique_name()

    @dbus.service.method(AUTH, in_signature="", out_signature="ua{o(outu)}",
                         async_callbacks=("done", "error"), destination_keyword="destination")
    def GetMobileLines(self, done, error, destination=None):
        self.live(destination)
        s = self.service
        s.maps += 1
        snapshot = {
            O(line.path): (line.props[MODEM]["Sim"], U(i + 1), dbus.UInt64(s.epochs[i]), U(s.flags[i]))
            for i, line in enumerate(s.lines)
        }
        if s.flip and s.maps % 2:
            snapshot = dict(reversed(list(snapshot.items())))
        if s.delay_map:
            s.held_maps.append(lambda: done(U(1), snapshot))
            return
        done(U(1), snapshot)

    @dbus.service.signal(AUTH, signature="")
    def Changed(self):
        pass

    @dbus.service.method(AUTH, in_signature="", out_signature="ua{o(outbbi)}",
                         async_callbacks=("done", "error"), destination_keyword="destination")
    def GetVoicemail(self, done, error, destination=None):
        self.live(destination)
        s = self.service
        s.queries += 1
        if s.unsupported:
            error(dbus.exceptions.DBusException("No extension",
                  name="org.freedesktop.DBus.Error.UnknownMethod"))
            return
        snapshot = {}
        for i, line in enumerate(s.lines):
            if s.statuses[i] is None:
                continue
            known, waiting_now, count = s.statuses[i]
            modem, sim = line.path, line.props[MODEM]["Sim"]
            slot, epoch = i + 1, s.epochs[i]
            if i == 1:
                if s.bad == "modem":
                    modem = ROOT + "/Modem/Other"
                if s.bad == "sim":
                    sim = s.lines[0].props[MODEM]["Sim"]
                if s.bad == "slot":
                    slot = 1
                if s.bad == "epoch":
                    epoch += 1
            snapshot[O(modem)] = (O(sim), U(slot), dbus.UInt64(epoch), known, waiting_now,
                                  dbus.Int32(count))
        version = U(2 if s.bad == "version" else 1)
        if s.delay:
            s.held.append(lambda: done(version, snapshot))
            return
        done(version, snapshot)

    @dbus.service.signal(AUTH, signature="")
    def VoicemailChanged(self):
        pass


class DialLeg(waiting.Call):
    @dbus.service.method(CALL, in_signature="", out_signature="", destination_keyword="destination")
    def Start(self, destination=None):
        assert destination == self.service.bus.get_unique_name()
        self.service.starts.append(self.line)


class Line(waiting.Voice):
    @dbus.service.method(VOICE, in_signature="a{sv}", out_signature="o",
                         destination_keyword="destination")
    def CreateCall(self, data, destination=None):
        assert destination == self.service.bus.get_unique_name()
        s = self.service
        if data.get("number") != "4" * 8:
            s.unwanted.append("unexpected address")
        position = s.lines.index(self) + 1
        s.created.append(position)
        path = ROOT + "/Call/Draft" + str(len(s.created))
        call = DialLeg(s, path, {
            CALL: dict(Direction=dbus.Int32(2), State=dbus.Int32(0), StateReason=dbus.Int32(0),
                       Number="", A22xCanHold=False, Multiparty=False)
        })
        call.line = position
        return O(path)


class Service(waiting.Service):
    root_type = Authority
    line_type = Line

    def __init__(self, f, **kw):
        self.epochs = [31, 47]
        self.flags = [3, 3]
        self.statuses = [(False, False, -1), (True, True, 3)]
        self.queries, self.maps = 0, 0
        self.created, self.starts, self.held, self.held_maps = [], [], [], []
        self.unsupported = self.delay = self.delay_map = self.flip = False
        self.bad = None
        super().__init__(f, **kw)
        sim = self.objects[self.lines[0].props[MODEM]["Sim"]]
        sim.props[waiting.SIM]["EmergencyNumbers"] = dbus.Array(["5" * 8], signature="s")


def state(c, expected):
    history = []

    def match():
        answer = c.ask("s")
        if history[-1:] != [answer]:
            history.append(answer)
        return answer == "mail " + expected

    try:
        until(match, 5)
    except TimeoutError:
        raise AssertionError((expected, history[-4:])) from None


def update(c, s, expected):
    old = s.queries
    s.root.VoicemailChanged()
    until(lambda: s.queries > old, 3)
    state(c, expected)


def save(c, line, expected):
    assert c.ask(f"e{line}") == "clicked"
    until(lambda: c.ask("s").startswith("mail 1 1 "), 3)
    assert c.ask("iv") == "entry 1"
    assert c.ask("a") == "response"
    state(c, expected)


NUMBER = "4" * 8


class NumberAuthority(Authority):
    """A service that keeps the number of each card itself."""

    @dbus.service.method(AUTH, in_signature="", out_signature="uta{o(outssb)}",
                         async_callbacks=("done", "error"), destination_keyword="destination")
    def GetMailboxes(self, done, error, destination=None):
        self.live(destination)
        s = self.service
        s.number_reads += 1
        if s.numbers_fail:
            error(dbus.exceptions.DBusException("No", name=MM + ".Error.Core.Failed"))
            return
        done(U(1), dbus.UInt64(1), {
            O(line.path): (O(line.props[MODEM]["Sim"]), U(i + 1),
                           dbus.UInt64(s.epochs[i] + s.number_skew), *s.numbers[i], True)
            for i, line in enumerate(s.lines)
        })

    @dbus.service.signal(AUTH, signature="")
    def MailboxesChanged(self):
        pass


class SettingsApp(waiting.Object):
    """Records what Calls asks of Settings. Nothing is opened."""

    @dbus.service.method("org.freedesktop.Application", in_signature="sava{sv}", out_signature="")
    def ActivateAction(self, name, parameter, platform):
        panel, arguments = parameter[0]
        self.service.opened.append((str(name), str(panel), [str(a) for a in arguments]))


class NumberService(Service):
    root_type = NumberAuthority

    def __init__(self, f, **kw):
        self.numbers = [("none", ""), ("card", NUMBER)]
        self.number_reads, self.number_skew, self.numbers_fail = 0, 0, False
        self.opened = []
        super().__init__(f, **kw)
        self.settings = None

    def offer_settings(self):
        self.settings = SettingsApp(self, "/org/gnome/Settings", {})
        self.bus.request_name("org.gnome.Settings")


def renumber(c, s, expected):
    old = s.number_reads
    s.root.MailboxesChanged()
    until(lambda: s.number_reads > old, 3)
    state(c, expected)


def check_numbers(fixture, build, binary):
    with session(fixture, build, binary, NumberService) as (c, service, one, two):
        state(c, "1 0 0 unknown-none/0 several/1")
        c.quiet([])
        assert service.number_reads == 1
        assert not service.created and not service.starts
        print("PASS number of the card is ready, opening the view dials nothing", flush=True)
        assert c.ask("l1") == "disabled"
        c.quiet([])
        assert not service.created
        print("PASS line without a number cannot be called, whatever its indication", flush=True)

        assert c.ask("l2") == "clicked"
        until(lambda: service.starts == [2], 4)
        c.quiet([])
        assert service.created == service.starts == [2] and not service.unwanted
        print("PASS one press is exactly one call intent on that line", flush=True)

        service.numbers[0] = ("unknown", "")
        renumber(c, service, "1 0 0 unknown-unread/0 several/1")
        service.statuses[0] = (True, True, 1)
        update(c, service, "1 0 1 one-unread/0 several/1")
        service.numbers = [("manual", NUMBER), ("none", "")]
        renumber(c, service, "1 0 1 one/1 several-none/0")
        print("PASS missing and unread numbers differ, each number stays with its line", flush=True)

        for bad in ("5" * 8, "*#", "44", "4,4", "112"):
            service.numbers[0] = ("card", bad)
            renumber(c, service, "1 0 1 one/0 several-none/0")
            assert c.ask("l1") == "disabled"
        print("PASS emergency, service and incomplete numbers are never callable", flush=True)

        service.numbers = [("manual", NUMBER), ("provider", NUMBER)]
        renumber(c, service, "1 0 1 one/1 several/1")
        service.number_skew = 1
        renumber(c, service, "1 0 1 one-unread/0 several-unread/0")
        service.number_skew, service.numbers_fail = 0, True
        renumber(c, service, "1 0 1 one-unread/0 several-unread/0")
        service.numbers_fail = False
        renumber(c, service, "1 0 1 one/1 several/1")
        assert service.created == service.starts == [2]
        print("PASS numbers of another epoch or a failed read arm no line", flush=True)

        service.delay_map = True
        assert c.ask("l1") == "clicked"
        until(lambda: len(service.held_maps) == 1, 3)
        service.numbers[0] = ("none", "")
        renumber(c, service, "1 0 1 one-none/0 several/0")
        service.delay_map = False
        service.held_maps.pop()()
        state(c, "1 0 1 one-none/0 several/1")
        c.quiet([])
        assert service.created == service.starts == [2]
        print("PASS number removed during the check cancels the press", flush=True)

        # Settings is absent: nothing happens except a message.
        assert c.ask("e1") == "clicked"
        c.quiet([])
        state(c, "1 0 1 one-none/0 several/1")
        service.offer_settings()
        for line in (1, 2):
            assert c.ask(f"e{line}") == "clicked"
            until(lambda: len(service.opened) == line, 4)
        c.quiet([])
        assert service.opened == [
            ("launch-panel", "wwan",
             ["show-voicemail", service.lines[i].path, str(service.epochs[i])]) for i in (0, 1)
        ]
        state(c, "1 0 1 one-none/0 several/1")
        # The rows look the same before and after. Wait for the new reading.
        reads = service.number_reads
        service.epochs[0] += 1
        service.root.Changed()
        until(lambda: service.number_reads > reads, 5)
        c.quiet([])
        state(c, "1 0 1 one-none/0 several/1")
        assert c.ask("e1") == "clicked"
        until(lambda: len(service.opened) == 3, 4)
        assert service.opened[2][2] == ["show-voicemail", service.lines[0].path, str(service.epochs[0])]
        assert service.created == service.starts == [2] and not service.unwanted
        print("PASS edit opens Settings for exactly that line and epoch, without a call", flush=True)


class Standard(Service):
    def __init__(self, f, **kw):
        super().__init__(f, **kw)
        self.unsupported = True


def check(fixture, build, binary):
    with session(fixture, build, binary, Service) as (c, service, one, two):
        state(c, "1 0 0 unknown/0 several/0")
        c.quiet([])
        assert service.queries == 1, service.queries
        print("PASS one pinned read for both lines, unknown MWI remains unknown", flush=True)
        assert c.ask("e2") == "clicked"
        state(c, "1 1 0 unknown/0 several/0")
        for key in ("is", "ib", "ip", "id", "im", "ie"):
            assert c.ask(key) == "entry 0"
        assert c.ask("a") == "disabled"
        assert c.ask("iv") == "entry 1"
        assert c.ask("a") == "response"
        state(c, "1 0 0 unknown/0 several/1")
        assert not service.created and not service.starts
        print("PASS masked session setting rejects emergency on other SIM and never dials on save", flush=True)
        assert c.ask("l2") == "clicked"
        until(lambda: service.starts == [2], 4)
        assert service.created == [2]
        print("PASS one explicit access on the selected line only", flush=True)
        assert not service.unwanted
        assert c.ask("e2") == "clicked"
        state(c, "1 1 0 unknown/0 several/1")
        assert c.ask("r") == "response"
        state(c, "1 0 0 unknown/0 several/0")
        assert c.ask("l2") == "disabled"
        assert service.created == service.starts == [2]
        print("PASS explicit removal disarms the line", flush=True)

        service.statuses = [(True, False, 0), (True, True, -1)]
        update(c, service, "1 0 0 empty/0 new/0")
        service.statuses = [(True, True, 1), (True, True, 255)]
        update(c, service, "1 0 1 one/0 many/0")
        service.statuses[0] = None
        update(c, service, "1 0 0 absent many/0")
        assert c.ask("l1") == "disabled"
        print("PASS explicit zero, unknown count, saturated count and partial maps", flush=True)

        service.statuses[0] = (False, False, -1)
        for key in ("epoch", "modem", "sim", "slot", "version"):
            service.bad = key
            update(c, service, "0 0 0 absent absent")
            c.quiet([])
            state(c, "0 0 0 absent absent")
            assert c.ask("e2") == "disabled"
        service.bad = None
        for row in ((True, True, 0), (True, True, 256), (True, False, -1),
                    (False, False, 0), (True, False, 1), (False, True, -1), (True, True, -2)):
            service.statuses[1] = row
            update(c, service, "0 0 0 absent absent")
            c.quiet([])
            state(c, "0 0 0 absent absent")
        assert service.created == service.starts == [2]
        print("PASS reject inconsistent versions, owner map, epoch and MWI counts", flush=True)

        service.statuses[1] = (True, True, 1)
        update(c, service, "1 0 0 unknown/0 one/0")
        reads = service.queries
        service.delay = True
        service.root.VoicemailChanged()
        until(lambda: len(service.held) == 1, 3)
        state(c, "0 0 0 absent absent")
        service.statuses[1] = (True, False, 0)
        for _ in range(8):
            service.root.VoicemailChanged()
        c.quiet([])
        assert service.queries == reads + 1
        service.delay = False
        service.held.pop()()
        state(c, "1 0 0 unknown/0 empty/0")
        assert service.queries == reads + 2
        print("PASS delayed result discarded, burst coalesced to one new snapshot", flush=True)

        service.delay = True
        service.root.VoicemailChanged()
        until(lambda: len(service.held) == 1, 3)
        deadline = time.monotonic() + 1.4
        while time.monotonic() < deadline:
            c.quiet([])
        service.delay = False
        service.held.pop()()
        c.quiet([])
        state(c, "0 0 0 absent absent")
        assert service.queries == reads + 3
        update(c, service, "1 0 0 unknown/0 empty/0")
        assert service.queries == reads + 4
        print("PASS timeout hides unavailable state until the next real signal", flush=True)

        old = service.queries
        malformed = dbus.lowlevel.SignalMessage(ROOT, AUTH, "VoicemailChanged")
        malformed.append(U(1), signature="u")
        service.bus.send_message(malformed)
        c.quiet([])
        assert service.queries == old
        spoof = dbus.bus.BusConnection(service.fixture.address)
        try:
            spoof.send_message(dbus.lowlevel.SignalMessage(ROOT, AUTH, "VoicemailChanged"))
            c.quiet([])
            assert service.queries == old
        finally:
            spoof.close()
        print("PASS ignore untrusted signal and remain idle with no polling", flush=True)

    with session(fixture, build, binary, Service) as (c, service, one, two):
        state(c, "1 0 0 unknown/0 several/0")
        save(c, 2, "1 0 0 unknown/0 several/1")
        service.delay_map = True
        assert c.ask("l2") == "clicked"
        until(lambda: len(service.held_maps) == 1, 3)
        assert c.ask("l2") == "disabled"
        assert c.ask("x") == "closed"
        service.delay_map = False
        service.held_maps.pop()()
        state(c, "1 0 0 unknown/0 several/1")
        assert not service.created and not service.starts
        print("PASS closing the window revokes a pending click and rejects double taps", flush=True)

        service.delay_map = True
        assert c.ask("l2") == "clicked"
        until(lambda: len(service.held_maps) == 1, 3)
        service.statuses[0] = (True, True, 1)
        service.root.VoicemailChanged()
        state(c, "1 0 1 one/0 several/0")
        service.delay_map = False
        service.held_maps.pop()()
        state(c, "1 0 1 one/0 several/1")
        assert not service.created and not service.starts
        print("PASS an MWI revision during dial verification never issues a stale call", flush=True)

        assert c.ask("e2") == "clicked"
        state(c, "1 1 1 one/0 several/1")
        assert c.ask("iv") == "entry 1"
        service.epochs[1] += 1
        service.root.Changed()
        state(c, "1 0 1 one/0 several/0")
        assert c.ask("a") == "inactive"
        assert c.ask("l2") == "disabled"
        assert not service.created and not service.starts
        print("PASS replacement at the same path closes the editor and drops the address", flush=True)

        save(c, 2, "1 0 1 one/0 several/1")
        service.epochs[1] += 1
        assert c.ask("l2") == "clicked"
        c.quiet([])
        assert not service.created and not service.starts
        service.root.Changed()
        state(c, "1 0 1 one/0 several/0")
        assert not service.created and not service.starts
        print("PASS fresh check detects unsignalled epoch changes with no fallback", flush=True)

        save(c, 1, "1 0 1 one/1 several/0")
        service.flags[0] = 2
        service.root.Changed()
        state(c, "1 0 1 one/0 several/0")
        assert c.ask("l1") == "disabled"
        service.flags[0] = 3
        service.flip = True
        service.root.Changed()
        state(c, "1 0 1 one/1 several/0")
        assert not service.created and not service.starts
        print("PASS current voice permission required, map order independent", flush=True)

        active = two.add(1, waiting.ACTIVE)
        c.count(1)
        state(c, "1 0 1 one/0 several/0")
        assert c.ask("l1") == "disabled"
        active.report(waiting.ENDED)
        two.drop(active)
        c.count(0)
        state(c, "1 0 1 one/1 several/0")
        assert not service.created and not service.starts
        print("PASS no mailbox dial while either SIM has an active call", flush=True)

        service.delay_map = True
        assert c.ask("l1") == "clicked"
        until(lambda: len(service.held_maps) == 1, 3)
        for name in (MM, TEST):
            service.bus.release_name(name)
        replacement = Service(service.fixture, desktop=False)
        try:
            state(c, "1 0 0 unknown/0 several/0")
            service.held_maps.pop()()
            c.quiet([])
            assert not service.created and not service.starts
            assert not replacement.created and not replacement.starts
            assert not replacement.unwanted
            print("PASS owner replacement cancels an in-flight check and clears session data", flush=True)
        finally:
            replacement.close()

    with session(fixture, build, binary, Standard) as (c, service, one, two):
        until(lambda: service.queries > 0, 3)
        c.quiet([])
        state(c, "0 0 0 absent absent")
        assert c.ask("l2") == "disabled"
        assert service.queries == 1
        assert not service.created and not service.starts
        print("PASS absent mailbox extension hides optional UI without polling", flush=True)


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
        binary = compile_client(build, "calls", Path(tmp), client_source=HERE / "voicemail-private.c")
        check(fixture, build, binary)
        check_numbers(fixture, build, binary)


if __name__ == "__main__":
    main()
