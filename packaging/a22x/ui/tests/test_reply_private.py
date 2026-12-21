# SPDX-License-Identifier: GPL-3.0-or-later
"""Calls to Chatty, a draft only, with private session and system buses."""
import argparse
import contextlib
import json
import os
from pathlib import Path
import resource
import shlex
import shutil
import subprocess
import sys
import tempfile
import time

import dbus
import dbus.service

import test_waiting_private as waiting
import test_voicemail_private as mail
from test_calls_phosh_private import compile_client
from test_frontends_private import isolated_worker, profile, verify_worker
from test_waiting_private import CALL, MM, MODEM, ROOT, TEST, VOICE, O, U, session, until

HERE = Path(__file__).resolve().parent
MSG = MM + ".Modem.Messaging"
CHATTY, CALLS = "sm.puri.Chatty", "org.gnome.Calls"
REPLY, REPLY_PATH = CHATTY + ".CallReply1", "/sm/puri/Chatty/CallReply"
ALERTS = "org.gtk.Notifications"


def address(index):
    return "+" + "4" * 2 + "7" * 9 + str(index + 6)


class Notices(waiting.Object):
    @dbus.service.method(ALERTS, in_signature="ssa{sv}", out_signature="")
    def AddNotification(self, app, token, info):
        if app != CALLS:
            return
        assert not any(address(i)[1:] in token for i in [1, 2])
        for item in info.get("buttons", []):
            if item.get("action") == "app.reply-via-sms":
                assert item.get("target") == token
                self.service.tokens.append(str(token))

    @dbus.service.method(ALERTS, in_signature="ss", out_signature="")
    def RemoveNotification(self, app, token):
        pass


class Line(mail.Line):
    @dbus.service.method(MSG, in_signature="", out_signature="ao")
    def List(self):
        return []

    @dbus.service.method(MSG, in_signature="a{sv}", out_signature="o")
    def Create(self, data):
        self.service.unwanted.append("SMS creation")
        raise dbus.exceptions.DBusException("disabled")

    def incoming(self, index, state=waiting.RING, *, sender=1):
        call = self.add(index, state)
        call.props[CALL]["Number"] = address(sender) if sender else ""
        return call


class Service(mail.Service):
    line_type = Line

    def __init__(self, f, *, desktop=True):
        self.tokens = []
        super().__init__(f, desktop=desktop)
        for line in self.lines:
            line.props[MSG] = {"Messages": dbus.Array([], signature="o")}
        self.notices = Notices(self, "/org/gtk/Notifications", {})
        if desktop:
            assert self.bus.request_name(ALERTS, dbus.bus.NAME_FLAG_DO_NOT_QUEUE) == 1


def chatty_binary(build, out):
    entry = next(command for command in json.loads((build / "compile_commands.json").read_text())
                 if command["file"].endswith("/src/main.c"))
    cmd = shlex.split(entry["command"])
    obj = out / "reply-chatty-private.o"
    cmd[cmd.index(entry["file"])] = str(HERE / "reply-chatty-private.c")
    cmd[cmd.index("-o") + 1] = str(obj)
    for flag in ("-MT", "-MF"):
        if flag in cmd:
            cmd[cmd.index(flag) + 1] = str(obj if flag == "-MT" else obj.with_suffix(".d"))
    subprocess.run(cmd, check=True, cwd=build)
    lines = subprocess.check_output(["ninja", "-t", "commands", "src/chatty"],
                                    cwd=build, text=True).splitlines()
    link = shlex.split(lines[-1])
    link[link.index(entry["output"])] = str(obj)
    binary = out / "reply-chatty-private"
    link[link.index("-o") + 1] = str(binary)
    subprocess.run(link, check=True, cwd=build)
    return binary


def schemas(calls, chatty, out):
    for build, name in [(calls, CALLS), (chatty, CHATTY)]:
        rows = json.loads((build / "compile_commands.json").read_text())
        entry = next(i for i in rows if i["file"].endswith("/src/main.c"))
        src = (build / entry["file"]).resolve().parents[1]
        shutil.copyfile(src / "data" / (name + ".gschema.xml"), out / (name + ".gschema.xml"))
    subprocess.run(["glib-compile-schemas", "--strict", out], check=True)


def state(client, expected, command="s"):
    seen = []

    def match():
        answer = client.ask(command)
        if seen[-1:] != [answer]:
            seen.append(answer)
        return answer == expected
    try:
        until(match, 6)
    except TimeoutError:
        raise AssertionError((expected, seen[-4:])) from None


@contextlib.contextmanager
def chatty_client(service, binary, schema):
    with tempfile.TemporaryDirectory() as home:
        env = profile(service.fixture.environment, Path(home))
        env.update(G_DEBUG="fatal-criticals", LC_ALL="C.UTF-8", GSETTINGS_SCHEMA_DIR=str(schema))
        with subprocess.Popen([binary], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              cwd=home, bufsize=0) as p:
            try:
                c = waiting.Client(p, service)
                assert c.ask() == "ready"
                yield c
                p.stdin.write(b"q\n")
                p.stdin.flush()
                until(lambda: p.poll() is not None, 6)
                assert p.returncode == 0
            finally:
                if p.poll() is None:
                    p.kill()


def quiet(c, s):
    c.quiet([])
    assert not s.created and not s.starts and not s.unwanted


def finish(c, line, leg, remaining=0):
    leg.report(waiting.ENDED)
    line.drop(leg)
    c.count(remaining)


def notice(service, token):
    bus = service.fixture.bus
    bus.call_blocking(bus.get_name_owner(CALLS), "/org/gnome/Calls", "org.gtk.Actions", "Activate",
                      "sava{sv}", ("reply-via-sms", [dbus.String(token, variant_level=1)], {}),
                      timeout=2)


def refuse_untrusted(service):
    bus = service.fixture.bus
    result = bus.call_blocking(bus.get_name_owner(CHATTY), REPLY_PATH, REPLY, "OpenDraft",
                               "ss", ("v1:" + "a" * 64, address(1)), timeout=1)
    assert not result


def check(fixture, calls, binary, chatty, schema):
    with session(fixture, calls, binary, Service) as (c, service, one, two):
        with chatty_client(service, chatty, schema) as h:
            state(h, "routes 2 2 1", "r")
            assert h.ask("s") == "empty"
            print("PASS two verified Chatty routes and an empty composer", flush=True)
            refuse_untrusted(service)
            assert h.ask("s") == "empty"
            print("PASS unrelated session client cannot open a draft", flush=True)

            incoming = two.incoming(1)
            c.count(1)
            state(c, "captured", "k")
            state(c, "reply", "j")
            assert c.ask("m") == "reply"
            state(h, "draft 1 2 1 1 0")
            quiet(c, service)
            print("PASS incoming on second SIM opens only a matching blank draft", flush=True)
            assert h.ask("da") == "edited"
            before = service.maps
            assert c.ask("m") == "reply"
            until(lambda: service.maps >= before + 2, 4)
            quiet(c, service)
            state(h, "draft 1 2 1 1 1")
            print("PASS opening the existing composer preserves active typing", flush=True)

            finish(c, two, incoming)
            until(lambda: len(service.tokens) == 1, 4)
            missed = service.tokens[0]
            print("PASS missed-call notification and reply action share an opaque token", flush=True)
            conflict = one.incoming(8)
            c.count(1)
            state(c, "reply", "j")
            before = service.maps
            assert c.ask("m") == "reply"
            until(lambda: service.maps >= before + 2, 4)
            quiet(c, service)
            state(h, "draft 1 2 1 1 1")
            finish(c, one, conflict)
            print("PASS conflicting one-shot choice and existing typed draft remain intact", flush=True)
            other = one.incoming(2, sender=2)
            c.count(1)
            state(c, "reply", "j")
            assert c.ask("m") == "reply"
            state(h, "draft 2 1 1 1 0")
            assert h.ask("db") == "edited"
            assert h.ask("b1") == "guard"
            before = service.maps
            notice(service, missed)
            until(lambda: service.maps >= before + 2, 5)
            quiet(c, service)
            state(h, "draft 2 1 1 1 2")
            assert h.ask("b0") == "guard"
            print("PASS reply does not discard unsent attachments on a different chat", flush=True)
            notice(service, missed)
            state(h, "draft 1 2 1 1 1")
            quiet(c, service)
            assert c.ask("m") == "reply"
            state(h, "draft 2 1 1 1 2")
            print("PASS missed action restores the selected SIM and both independent drafts", flush=True)
            assert c.ask("i") == "history"
            state(h, "draft 1 2 1 1 1")
            quiet(c, service)
            assert c.ask("m") == "reply"
            state(h, "draft 2 1 1 1 2")
            quiet(c, service)
            print("PASS actual incoming history row reopens just the original line", flush=True)

            finish(c, one, other)
            blocked = one.incoming(3, sender=0)
            c.count(1)
            assert c.ask("m") == "disabled"
            finish(c, one, blocked)
            quiet(c, service)
            print("PASS withheld caller never has an SMS address or action", flush=True)

            # A missed notification must not select a replacement card.
            service.epochs[1] += 1
            old = service.queries
            service.root.Changed()
            until(lambda: service.queries > old, 5)
            state(h, "routes 2 2 1", "r")
            quiet(c, service)
            before = service.maps
            notice(service, missed)
            assert c.ask("i") == "history"
            quiet(c, service)
            assert service.maps == before
            state(h, "draft 2 1 1 1 2")
            print("PASS stale missed notification stays inert after same-path SIM replacement", flush=True)

            service.epochs[0] += 1
            service.root.Changed()
            state(h, "draft 2 0 0 0 2")
            quiet(c, service)
            print("PASS replacement removes the verified choice but keeps edited text", flush=True)

    with session(fixture, calls, binary, Service) as (c, service, one, two):
        incoming = one.incoming(1)
        c.count(1)
        state(c, "reply", "j")
        before = service.maps
        assert c.ask("m") == "reply"
        for _ in range(3):
            quiet(c, service)
        assert not service.fixture.bus.name_has_owner(CHATTY)
        assert service.maps == before
        print("PASS missing desktop service never launches a generic SMS URI or acts on a call", flush=True)
        with chatty_client(service, chatty, schema) as h:
            state(h, "routes 2 2 1", "r")
            assert h.ask("s") == "empty"
            service.delay_map = True
            assert c.ask("m") == "reply"
            until(lambda: len(service.held_maps) == 1, 4)
            assert c.ask("m") == "reply"
            quiet(c, service)
            assert len(service.held_maps) == 1
            finish(c, one, incoming)
            service.delay_map = False
            service.held_maps.pop()()
            quiet(c, service)
            assert h.ask("s") == "empty"
            print("PASS a retired call cancels an outstanding check and repeated clicks coalesce", flush=True)

            service.flags[1] = 1
            service.root.Changed()
            state(h, "routes 1 1 1", "r")
            disabled = two.incoming(2)
            c.count(1)
            assert c.ask("m") == "disabled"
            service.flags[1] = 3
            service.root.Changed()
            state(h, "routes 2 2 1", "r")
            state(c, "reply", "j")
            quiet(c, service)
            service.flags[1] = 1
            service.root.Changed()
            state(c, "disabled", "j")
            service.flags[1] = 3
            service.root.Changed()
            state(c, "reply", "j")
            finish(c, two, disabled)
            print("PASS voice-only line cannot start SMS and live permission restores the action", flush=True)

            active = two.add(3, waiting.ACTIVE, incoming=False)
            c.count(1)
            assert c.ask("m") == "disabled"
            waiting_leg = two.incoming(4, waiting.WAIT)
            c.count(2)
            state(c, "reply", "j")
            assert c.ask("m") == "reply"
            state(h, "draft 1 2 1 1 0")
            quiet(c, service)
            finish(c, two, waiting_leg, 1)
            finish(c, two, active)
            print("PASS WAITING opens a matching draft without holding or answering", flush=True)

            pending = one.incoming(5, sender=2)
            c.count(1)
            state(c, "reply", "j")
            service.delay_map = True
            assert c.ask("m") == "reply"
            until(lambda: len(service.held_maps) == 1, 4)
            service.held_maps.pop()()
            until(lambda: len(service.held_maps) == 1, 4)
            service.delay_map = False
            service.epochs[0] += 1
            service.root.Changed()
            state(h, "routes 2 2 1", "r")
            quiet(c, service)
            service.held_maps.pop()()
            quiet(c, service)
            state(h, "draft 1 2 1 1 0")
            print("PASS stale Chatty verification cannot redirect a pending draft to a new SIM", flush=True)

    with session(fixture, calls, binary, Service) as (c, service, one, two):
        with chatty_client(service, chatty, schema) as h:
            state(h, "routes 2 2 1", "r")
            service.epochs[1] += 1
            incoming = two.incoming(1)
            c.count(1)
            state(c, "reply", "j")
            before = service.maps
            assert c.ask("m") == "reply"
            until(lambda: service.maps > before, 3)
            quiet(c, service)
            assert h.ask("s") == "empty"
            print("PASS fresh check detects unsignalled card replacement", flush=True)

    with session(fixture, calls, binary, Service) as (c, service, one, two):
        with chatty_client(service, chatty, schema) as h:
            state(h, "routes 2 2 1", "r")
            two.change(MODEM, PrimarySimSlot=U(1))
            service.root.Changed()
            state(h, "routes 1 1 1", "r")
            blocked = two.incoming(1)
            quiet(c, service)
            assert c.ask("m") == "disabled"
            assert h.ask("s") == "empty"
            print("PASS contradictory primary slot never opens a reply", flush=True)

    with session(fixture, calls, binary, Service) as (c, service, one, two):
        with chatty_client(service, chatty, schema) as h:
            state(h, "routes 2 2 1", "r")
            two.incoming(1)
            c.count(1)
            state(c, "reply", "j")
            service.delay_map = True
            assert c.ask("m") == "reply"
            until(lambda: len(service.held_maps) == 1, 4)
            service.held_maps.pop()()
            until(lambda: len(service.held_maps) == 1, 4)
            for name in (MM, TEST):
                service.bus.release_name(name)
            replacement = Service(service.fixture, desktop=False)
            try:
                until(lambda: replacement.maps >= 2, 4)
                service.held_maps.pop()()
                quiet(c, service)
                assert h.ask("s") == "empty"
                assert not replacement.unwanted and not replacement.created and not replacement.starts
                print("PASS changed MM owner fences the in-flight Chatty request", flush=True)
            finally:
                replacement.close()

    with session(fixture, calls, binary, Service) as (c, service, one, two):
        with chatty_client(service, chatty, schema) as h:
            state(h, "routes 2 2 1", "r")
            previous = service.fixture.bus.get_name_owner(CHATTY)
            one.incoming(1)
            c.count(1)
            state(c, "reply", "j")
            service.delay_map = True
            assert c.ask("m") == "reply"
            until(lambda: len(service.held_maps) == 1, 4)
        service.delay_map = False
        service.held_maps.pop()()
        with chatty_client(service, chatty, schema) as again:
            state(again, "routes 2 2 1", "r")
            assert service.fixture.bus.get_name_owner(CHATTY) != previous
            quiet(c, service)
            assert again.ask("s") == "empty"
            print("PASS a new Chatty owner never inherits a click pending verification", flush=True)



def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("calls_build", type=Path)
    parser.add_argument("chatty_build", type=Path)
    parser.add_argument("native", type=Path)
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if not __debug__ or os.geteuid() == 0:
        parser.error("requires an unprivileged user and enabled assertions")
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    if not args.worker:
        with tempfile.TemporaryDirectory() as tmp, tempfile.TemporaryFile() as trace:
            saved = os.dup(2)
            try:
                os.dup2(trace.fileno(), 2)
                isolated_worker(Path(tmp), Path(__file__).resolve())
            finally:
                os.dup2(saved, 2)
                os.close(saved)
                trace.seek(0)
                data = trace.read()
                assert all(address(i)[1:].encode() not in data for i in [1, 2])
                sys.stderr.buffer.write(data)
            print("PASS application diagnostics omit both synthetic addresses", flush=True)
        return
    verify_worker()
    sys.path.insert(0, str(args.native.resolve() / "tests"))
    from private_fixture import fixture
    calls, chatty = args.calls_build.resolve(), args.chatty_build.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp)
        schemas(calls, chatty, out)
        dialer = compile_client(calls, "calls", out, client_source=HERE / "waiting-private.c")
        messages = chatty_binary(chatty, out)
        check(fixture, calls, dialer, messages, out)


if __name__ == "__main__":
    main()
