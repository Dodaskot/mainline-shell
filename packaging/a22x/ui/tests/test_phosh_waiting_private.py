#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Calls ObjectManager and Phosh GTK3 controls on a synthetic, UNIX-only private bus."""
import argparse
import contextlib
import os
from pathlib import Path
import resource
import subprocess
import sys
import tempfile
import uuid

import dbus
import dbus.service
from gi.repository import Gio

from test_frontends_private import isolated_worker, profile, verify_worker
from test_calls_phosh_private import compile_client
import test_waiting_private as waiting

HERE = Path(__file__).resolve().parent
CALLS = "org.gnome.Calls"
ROOT = "/org/gnome/Calls"
CALL = CALLS + ".Call"


class Notices(waiting.Notifications):
    @dbus.service.method(waiting.NOTIFY, in_signature="susssasa{sv}i", out_signature="u")
    def Notify(self, app, replaces, icon, summary, body, actions, hints, timeout):
        title = str(summary)
        if hints.get("category") == "call.unanswered" and title.startswith("Missed call"):
            self.service.missed.append(1 if "SIM 1" in title else 2 if "SIM 2" in title else 0)
        else:
            self.service.unwanted.append("unexpected notification")
        return waiting.U(len(self.service.missed))


class Audio(waiting.Audio):
    @dbus.service.method(waiting.SESSION, in_signature="u", out_signature="b", sender_keyword="sender")
    def SelectMode(self, mode, sender=None):
        if sender != self.service.bus.get_name_owner(CALLS):
            self.service.unwanted.append("duplicate sound route from shell")
        return super().SelectMode(mode)


class Service(waiting.Service):
    def __init__(self, fixture, *, desktop=True):
        self.missed = []
        super().__init__(fixture, desktop=desktop)
        props = self.audio.props
        self.audio.remove_from_connection()
        self.audio = Audio(self, "/org/mobian_project/CallAudio", props)
        self.notifications.remove_from_connection()
        self.notifications = Notices(self, "/org/freedesktop/Notifications", {})


class Phosh(waiting.Client):
    def expect(self, count, line, mode, *, decline=None):
        answer = int(mode == "ring")
        hold = int(mode == "wait")
        incoming = int(mode not in ("live", "none"))
        if decline is None:
            decline = int(mode in ("ring", "wait", "other", "busy"))
        want = f"view {count} {incoming} {line} {mode} {answer} {hold} {decline}"
        seen = []

        def match():
            row = self.ask("s")
            if seen[-1:] != [row]:
                seen.append(row)
            return row == want

        try:
            waiting.until(match, 9)
        except TimeoutError:
            raise AssertionError((want, seen[-3:])) from None

    def keep(self):
        assert self.ask("k") == "kept"


@contextlib.contextmanager
def client(binary, service, build=None):
    with tempfile.TemporaryDirectory() as home:
        env = profile(service.fixture.environment, Path(home))
        env.update(G_DEBUG="fatal-criticals", LC_ALL="C.UTF-8")
        if build is not None:
            env.update(CALLS_RECORD_DIR=home + "/history", GSETTINGS_SCHEMA_DIR=str(build / "data"),
                       CALLS_PLUGIN_DIR=str(build / "plugins"))
        with subprocess.Popen([binary], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              bufsize=0) as p:
            try:
                shell = (Phosh if build is None else waiting.Client)(p, service)
                assert shell.ask() == "ready"
                yield shell
                p.stdin.write(b"q\n")
                p.stdin.flush()
                waiting.until(lambda: p.poll() is not None)
                assert p.returncode == 0
            finally:
                if p.poll() is None:
                    p.kill()


def capture(service, mode):
    bus = service.fixture.bus
    owner = bus.get_name_owner(CALLS)
    obj = bus.get_object(owner, ROOT, introspect=False)
    objects = dbus.Interface(obj, waiting.OM).GetManagedObjects(timeout=2)
    incoming = [(p, v[CALL]) for p, v in objects.items() if CALL in v and v[CALL]["State"] == 5]
    assert len(incoming) == 1
    path, state = incoming[0]
    shown, revision = state["Hints"]["a22x-review"]
    assert str(shown) == mode
    assert uuid.UUID(str(revision)).version == 4
    return dbus.Interface(bus.get_object(owner, path, introspect=False), CALL), str(shown), str(revision)


def blocked(saved, answer=True, *, forged=None):
    call, mode, revision = saved
    try:
        call.RespondToIncoming(forged or mode, revision, answer, timeout=2)
    except dbus.DBusException as error:
        assert error.get_dbus_name().endswith(f".Code{int(Gio.IOErrorEnum.BUSY)}")
    else:
        raise AssertionError("a stale or unsuitable action was accepted")


def end(line, leg):
    leg.report(waiting.ENDED)
    line.drop(leg)


def check(fixture, build, binary, phosh):
    with waiting.session(fixture, build, binary, Service) as (c, service, one, two), \
            client(phosh, service) as h:
        h.expect(0, 0, "none")
        print("PASS unextended Calls keeps its UI, malformed or revoked hints fail closed", flush=True)
        print("PASS normalized line labels and review changes notify separately, row stays current", flush=True)
        print("PASS lock-screen notification hides SMS, callback controls and private body through updates", flush=True)
        active = one.add(1, waiting.ACTIVE)
        h.expect(1, 1, "live")
        c.view("single", line=1, route=1)
        second = one.add(2, waiting.WAIT)
        h.expect(2, 1, "wait")
        c.view("wait", line=1, wait=1)
        c.blocked_remote_request("Accept")
        outdated = capture(service, "wait")
        one.change(waiting.VOICE, A22xCallManagement=False)
        waiting.until(lambda: h.ask("b") == "buttons 0 1")
        blocked(outdated)
        one.change(waiting.VOICE, A22xCallManagement=True)
        waiting.until(lambda: h.ask("b") == "buttons 1 1")
        blocked(outdated)
        c.quiet([])
        print("PASS retained panel follows review revocation and renewal without polling fresh UI", flush=True)
        saved = capture(service, "wait")
        blocked(saved, forged="ring")
        c.quiet([])
        print("PASS Phosh row, line, waiting and explicit Hold and answer match Calls", flush=True)
        h.click("a", "accept", second)
        h.expect(2, 1, "pending")
        c.blocked_remote_request("Hangup")
        blocked(saved)
        blocked(saved, False)
        active.report(waiting.HELD)
        second.report(waiting.ACTIVE)
        h.expect(2, 1, "live")
        c.quiet([("accept", second.path)])
        assert service.modes and 0 not in service.modes, service.modes
        print("PASS double tap dispatches one targeted Accept without releasing or changing audio", flush=True)
        end(one, active)
        h.expect(1, 1, "live")
        end(one, second)
        h.expect(0, 0, "none")
        assert not service.missed
        print("PASS held peer removal preserves the conversation, answered leg is not missed", flush=True)

    with waiting.session(fixture, build, binary, Service) as (c, service, one, two), \
            client(phosh, service) as h:
        active = one.add(3, waiting.ACTIVE)
        h.expect(1, 1, "live")
        other = two.add(4, waiting.RING)
        h.expect(2, 2, "other")
        c.view("other", line=2, wait=0, answer=0)
        disabled = capture(service, "other")
        blocked(disabled)
        blocked(disabled, forged="wait")
        h.keep()
        c.quiet([])
        end(one, active)
        h.expect(1, 2, "ring")
        blocked(disabled, False)
        assert h.ask("D") == "clicked"
        c.quiet([])
        print("PASS other line busy cannot answer or drop a peer, old Decline is stale", flush=True)
        h.click("a", "accept", other)
        other.report(waiting.ACTIVE)
        h.expect(1, 2, "live")
        end(two, other)
        h.expect(0, 0, "none")
        assert not service.missed
        print("PASS surviving second SIM requires a fresh ordinary Answer", flush=True)
    with waiting.session(fixture, build, binary, Service) as (c, service, one, two), \
            client(phosh, service) as h:
        active = one.add(5, waiting.ACTIVE)
        h.expect(1, 1, "live")
        waiting_leg = one.add(6, waiting.WAIT)
        h.expect(2, 1, "wait")
        stale = capture(service, "wait")
        h.keep()
        one.publish(active)
        h.expect(2, 1, "checking")
        blocked(stale)
        blocked(stale, False)
        one.publish(active, waiting_leg)
        h.expect(2, 1, "wait")
        blocked(stale)
        blocked(stale, False)
        assert h.ask("A") == "clicked"
        assert h.ask("D") == "clicked"
        c.quiet([])
        print("PASS vanished and restored peer invalidates both stored controls and remote revision", flush=True)
        one.change(waiting.VOICE, A22xCallManagement=False)
        h.expect(2, 1, "busy")
        blocked(capture(service, "busy"))
        one.change(waiting.VOICE, A22xCallManagement=True)
        h.expect(2, 1, "wait")
        c.quiet([])
        print("PASS unconfirmed hold support never offers Hold and answer", flush=True)
        h.click("d", "hangup", waiting_leg)
        h.expect(2, 1, "pending")
        end(one, waiting_leg)
        h.expect(1, 1, "live")
        c.view("single", line=1, route=1)
        c.quiet([("hangup", waiting_leg.path)])
        assert service.modes == [1], service.modes
        print("PASS explicit Decline targets waiting only and restores surviving conversation", flush=True)
        assert not service.missed, "explicit Decline produced a missed-call notification"
        print("PASS explicit Decline does not produce a false missed call", flush=True)
        end(one, active)
        h.expect(0, 0, "none")

    with waiting.session(fixture, build, binary, Service) as (c, service, one, two), \
            client(phosh, service) as h:
        for i, line in enumerate((one, two), 1):
            incoming = line.add(i, waiting.RING)
            h.expect(1, i, "ring")
            end(line, incoming)
            h.expect(0, 0, "none")
            waiting.until(lambda: len(service.missed) == i, 4)
            c.quiet([])
            assert service.missed == [1, 2][:i]
        print("PASS standard desktop missed-call category and correct line on both SIMs", flush=True)


    with waiting.session(fixture, build, binary, Service) as (c, service, one, two), \
            client(phosh, service) as h:
        active = one.add(7, waiting.ACTIVE)
        second = one.add(8, waiting.WAIT)
        h.expect(2, 1, "wait")
        c.view("wait", line=1, wait=1)
        saved = capture(service, "wait")
        h.keep()
        c.click("w", "accept", second)
        h.expect(2, 1, "pending")
        assert h.ask("D") == "clicked"
        blocked(saved, False)
        c.quiet([("accept", second.path)])
        print("PASS action in Calls consumes the shell decision without a second command", flush=True)
        active.report(waiting.HELD)
        second.report(waiting.ACTIVE)
        h.expect(2, 1, "live")
        end(one, active)
        end(one, second)
        h.expect(0, 0, "none")
        assert not service.missed

        incoming = two.add(9, waiting.RING)
        h.expect(1, 2, "ring")
        c.view("ring", line=2, answer=1)
        c.click("h", "hangup", incoming)
        h.expect(1, 2, "pending")
        end(two, incoming)
        h.expect(0, 0, "none")
        assert not service.missed
        print("PASS explicit Decline in Calls consumes both controls without a missed alert", flush=True)

    with waiting.session(fixture, build, binary, Service) as (c, service, one, two), \
            client(phosh, service) as h:
        incoming = two.add(10, waiting.RING)
        original = incoming.action

        def fail(name, destination):
            original(name, destination)
            raise dbus.exceptions.DBusException("synthetic negative acknowledgement")

        incoming.action = fail
        h.expect(1, 2, "ring")
        stale = capture(service, "ring")
        h.click("d", "hangup", incoming)
        h.expect(1, 2, "ring")
        blocked(stale)
        end(two, incoming)
        h.expect(0, 0, "none")
        waiting.until(lambda: len(service.missed) == 1, 4)
        assert service.missed == [2]
        c.quiet([("hangup", incoming.path)])
        print("PASS failed Decline restores choices, no retry and no hidden missed notification", flush=True)

    with waiting.session(fixture, build, binary, Service) as (c, service, one, two), \
            client(phosh, service) as h:
        incoming = two.add(11, waiting.RING)
        h.expect(1, 2, "ring")
        h.keep()
        for name in (waiting.MM, waiting.TEST):
            service.bus.release_name(name)
        replacement = Service(service.fixture, desktop=False)
        try:
            h.expect(0, 0, "none")
            replacement.lines[1].add(11, waiting.RING)
            h.expect(1, 2, "ring")
            assert h.ask("A") == "clicked"
            assert h.ask("D") == "clicked"
            c.quiet([])
            assert not replacement.operations and not replacement.unwanted
            print("PASS stale shell controls cannot reach a new MM owner reusing a path", flush=True)
        finally:
            replacement.close()

    with fixture(start=False) as f:
        assert not f.bus.name_has_owner(CALLS)
        service = Service(f)
        try:
            with client(phosh, service) as h:
                h.expect(0, 0, "none")
                with client(binary, service, build) as c:
                    c.count(0)
                    first = service.lines[0].add(13, waiting.RING)
                    h.expect(1, 1, "ring")
                    h.keep()
                h.expect(0, 0, "none")
                end(service.lines[0], first)
                with client(binary, service, build) as c:
                    c.count(0)
                    service.lines[1].add(14, waiting.RING)
                    h.expect(1, 2, "ring")
                    assert h.ask("A") == "clicked"
                    assert h.ask("D") == "clicked"
                    c.quiet([])
                    print("PASS shell survives Calls restart and rejects old buttons on a reused path", flush=True)
        finally:
            service.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("calls_build", type=Path)
    parser.add_argument("phosh_build", type=Path)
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
        phosh = compile_client(args.phosh_build.resolve(), "phosh", Path(tmp), client_source=HERE / "phosh-waiting-private.c")
        check(fixture, build, binary, phosh)


if __name__ == "__main__":
    main()
