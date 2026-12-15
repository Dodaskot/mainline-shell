# SPDX-License-Identifier: GPL-3.0-or-later
"""Cross-client restart checks using one temporary, file-backed GSettings profile."""

import configparser
import contextlib
import re
import select
import subprocess
import tempfile
import time
from pathlib import Path

from test_chatty_private import compile_client


def check_preferences(client, fixture, program, chatty_build, output):
    chatty = compile_client(chatty_build, output)
    with fixture(program=program, start=False) as f, tempfile.TemporaryDirectory() as home:
        root = Path(home)
        (root / ".private-subscriptions").touch(mode=0o600)
        profile = root / "config/glib-2.0/settings/keyfile"

        def settings():
            settings = configparser.ConfigParser(interpolation=None)
            settings.read_string(profile.read_text())
            digests = tuple(
                settings.get(section, key, fallback="").strip("'")
                for section, key in (
                    ("org/gnome/Calls", "preferred-voice-line"),
                    ("sm/puri/Chatty", "preferred-sms-line"),
                )
            )
            for digest in digests:
                assert not digest or re.fullmatch("[0-9a-f]{64}", digest)
            for path in (profile, root / "private.db"):
                if path.exists():
                    content = path.read_bytes()
                    assert (
                        b"fixture-subscription-" not in content and b"fixture-line-" not in content
                    )
            return digests

        def start(slots, known=True):
            f.shutdown()
            flag = "--synthetic-subscriptions"
            if flag in f.command:
                f.command.remove(flag)
            if known:
                f.command.append(flag)
            f.start()
            for slot in slots:
                f.line(slot, 8 if slot == 1 else 14, "home" if slot == 1 else "roaming")

        def quiet():
            assert tuple(f.test("Stats")) == (0, 0)
            assert tuple(f.test("SmsCounts")) == (0, 0, 0)

        def sms_environment():
            assert (
                f.environment["DBUS_SESSION_BUS_ADDRESS"]
                == f.environment["DBUS_SYSTEM_BUS_ADDRESS"]
                == f.address
            )
            return dict(
                f.environment,
                HOME=home,
                XDG_RUNTIME_DIR=home,
                GSETTINGS_SCHEMA_DIR=str(chatty_build / "data"),
                XDG_CONFIG_HOME=home + "/config",
                XDG_CACHE_HOME=home + "/cache",
                XDG_DATA_HOME=home + "/data",
                GSETTINGS_BACKEND="keyfile",
                GTK_A11Y="none",
                GIO_USE_VFS="local",
                G_DEBUG="fatal-criticals",
            )

        def sms(check, database=home):
            subprocess.run([chatty, database, check], env=sms_environment(), check=True, timeout=15)
            if not check.startswith("error-"):
                quiet()

        def calls(expected, new=None, only=None, saved=1, anonymous=False):
            with client(f, home, backend="keyfile") as app:
                app.state(1 if only else 2, only or 3, expected, int(bool(expected)), saved, 0)
                if new is not None:
                    if new:
                        assert app.ask(str(new)) == "select 1"
                    assert app.ask("p" if new else "x") == "preference"
                    app.state(2, 3, new, int(bool(new)), int(bool(new) and not anonymous), 0)
                if only:
                    assert app.ask("d") == "dial"
                    for _ in range(10):
                        assert app.snapshot()[5] == 0
            quiet()

        # Synthetic cache overrides exercise the UI only. Both real replay
        # lines stay registered, including when a primary lock is injected.
        start((1, 2), known=False)
        for locks, mask in (("11", 3), ("35", 3), ("53", 3), ("23", 2), ("54", 1), ("24", 0)):
            f.environment["A22X_UI_SYNTHETIC_LOCKS"] = locks
            expected = sorted(f"5:0:{i}" if mask & (1 << i) else "1:0:0" for i in range(2))
            with client(f, home) as voice, client(f, home, "phosh") as phosh:
                voice.state(2, mask)
                deadline = time.monotonic() + 5
                while time.monotonic() < deadline:
                    rows = phosh.ask("s").split()[2:]
                    visible = sorted(":".join(row.split(":")[:3]) for row in rows)
                    if visible == expected:
                        primary = int(rows[0].startswith("5:"))
                        if phosh.ask("u") == f"unlocked {primary}":
                            break
                    time.sleep(0.02)
                else:
                    raise AssertionError((locks, expected, rows))
            sms({0: "00-", 1: "anon-101", 2: "anon-102", 3: "20-"}[mask])
            print("PASS local SIM lock states", locks, "available voice/SMS mask", mask, flush=True)
        del f.environment["A22X_UI_SYNTHETIC_LOCKS"]

        start((1, 2))
        calls(0, 2, saved=0)
        sms("201")
        voice2, sms1 = settings()
        assert voice2 and sms1 and voice2 != sms1
        print("PASS independent persistent defaults for voice 2 and SMS 1", flush=True)

        start((2, 1))
        sms("21-")
        calls(2)
        assert settings() == (voice2, sms1)
        print("PASS swapped discovery order, restarted MM owner and both applications", flush=True)

        start((1,))
        calls(0, only=1)
        start((2,))
        sms("10-")
        assert settings() == (voice2, sms1)
        print("PASS missing saved SIM does not select the only remaining line", flush=True)

        start((1, 2), known=False)
        calls(0)
        sms("20-")
        assert settings() == (voice2, sms1)
        print("PASS same paths without subscriber IDs cannot reclaim saved preferences", flush=True)

        start((1, 2))
        calls(2, 1)
        assert settings()[1] == sms1
        sms("212")
        voice1, sms2 = settings()
        assert len({voice1, voice2, sms1, sms2}) == 4 and voice1 and sms2
        start((2, 1))
        calls(1)
        sms("22-")
        assert settings() == (voice1, sms2)
        print("PASS independent defaults reversed and restored with no raw identifiers", flush=True)

        calls(1, 0)
        assert settings() == ("", sms2)
        sms("220")
        calls(0, saved=0)
        sms("20-")
        assert settings() == ("", "")
        print("PASS clearing and reopening both preferences, no calls or messages sent", flush=True)

        for slot in (1, 2):
            start((1, 2), known=False)
            calls(0, slot, saved=0, anonymous=True)
            sms("anon-20" + str(3 - slot))
            assert settings() == ("", "")
            start((2, 1), known=False)
            calls(0, saved=0)
            sms("20-")
            assert settings() == ("", "")
            print(
                "PASS blank subscriber and operator IDs, session-only voice",
                slot,
                "SMS",
                3 - slot,
                "neither restored on restart",
                flush=True,
            )

        @contextlib.contextmanager
        def busy_sms(slot):
            """Keep the original Chatty queue alive while the voice call ends."""
            with (
                tempfile.TemporaryDirectory(dir=root) as db,
                subprocess.Popen(
                    [chatty, db, f"error-busy-{slot}"],
                    env=sms_environment(),
                    stdin=subprocess.PIPE,
                    stdout=subprocess.PIPE,
                    bufsize=0,
                ) as child,
            ):
                try:
                    deadline = time.monotonic() + 10
                    while True:
                        timeout = max(0, deadline - time.monotonic())
                        assert select.select([child.stdout], [], [], timeout)[0], "no SMS refusal"
                        line = child.stdout.readline()
                        assert line, "Chatty stopped before receiving the refusal"
                        if line == b"@busy\n":
                            break
                    yield
                    assert child.poll() is None
                    child.communicate(b"q", timeout=5)
                    assert child.returncode == 0
                finally:
                    if child.poll() is None:
                        child.kill()
                        child.wait(3)

        from private_fixture import CALL, MODEM, MROOT, MSG, OM, VOICE

        # A shared radio may refuse another call or SMS. A client must not
        # choose the busy line instead, retry on hangup, or impair the call
        # that already owns the radio. Check with each line as its owner.
        for active in (1, 2):
            start((2, 1), known=False)
            selected = 3 - active
            generations = {1: 8, 2: 14}
            modems = {
                obj[MODEM]["Model"]: path
                for path, obj in f.mm(MROOT, OM, "GetManagedObjects").items()
                if MODEM in obj
            }
            first, second = modems[f"Line {active}"], modems[f"Line {selected}"]
            for service in ("sms", "voice"):
                f.test("SetDefault", "sy", service, active)
            with client(f, home, backend="keyfile") as app:
                app.state(2, 3, 0)
                assert app.ask(str(selected)) == "select 1"
                app.state(2, 3, selected)
                path = f.test(
                    "IncomingCall", "ytts", active, generations[active], 41, "+15555550199"
                )
                app.state(2, 3, selected, 0, 0, 1, 5, active)
                f.expect(active, generations[active], "answer")
                assert app.ask("a") == "accept"
                app.state(2, 3, selected, 0, 0, 1, 1, active)
                f.take()
                assert app.ask("e") == "observing"
                assert app.ask("d") == "dial"
                deadline = time.monotonic() + 5
                while app.ask("n") != "errors 1":
                    assert time.monotonic() < deadline, "missing refusal on the selected line"
                    time.sleep(0.02)

                with busy_sms(selected):
                    assert f.get(path, CALL, "State") == 4
                    assert list(f.mm(first, VOICE, "ListCalls")) == [path]
                    assert not f.mm(second, VOICE, "ListCalls")
                    assert not f.mm(first, MSG, "List")
                    assert tuple(f.test("Stats")) == (1, 0)
                    assert tuple(f.test("VoiceCounts")) == (1, 0, 0)
                    assert tuple(f.test("SmsCounts")) == (1, 1, 0)
                    f.expect(active, generations[active], "hangup")
                    assert app.ask("h") == "hang"
                    app.state(2, 3, selected, 0, 0, 0)
                    for _ in range(12):
                        assert app.snapshot()[5] == 0
                        time.sleep(0.02)
                assert tuple(f.test("Stats")) == (2, 0)
                assert tuple(f.test("VoiceCounts"))[:2] == (1, 0)
                assert tuple(f.test("SmsCounts")) == (1, 1, 0)
                assert app.ask("n") == "errors 1"
                events = f.take()
                assert [
                    p for p, iface, name, _, _ in events if iface == MSG and name == "Added"
                ] == [second]
                assert not any(
                    iface == VOICE and name == "CallAdded" for _, iface, name, _, _ in events
                )
                f.expect(selected, generations[selected], "dial")
                assert app.ask("d") == "dial"
                app.state(2, 3, selected, 0, 0, 1, 3, selected)
                assert not f.mm(first, VOICE, "ListCalls")
                assert len(f.mm(second, VOICE, "ListCalls")) == 1
                f.expect(selected, generations[selected], "hangup")
                assert app.ask("h") == "hang"
                app.state(2, 3, selected, 0, 0, 0)
                assert tuple(f.test("Stats")) == (4, 0)
                assert tuple(f.test("VoiceCounts"))[:2] == (2, 1)
                print(
                    "PASS shared radio with call on",
                    active,
                    "refuses dial and SMS on",
                    selected,
                    "without fallback or retries, next explicit dial works",
                    flush=True,
                )

        for result in ("reject", "unknown", "unsupported"):
            for slot in (1, 2):
                start((2, 1), known=False)
                modems = {
                    obj[MODEM]["Model"]: path
                    for path, obj in f.mm(MROOT, OM, "GetManagedObjects").items()
                    if MODEM in obj
                }
                f.test("SetDefault", "sy", "sms", 3 - slot)
                if result != "unsupported":
                    f.expect(slot, 8 if slot == 1 else 14, "send", result)
                f.take()
                with tempfile.TemporaryDirectory(dir=root) as db:
                    sms("error-" + str(slot), db)
                added = [p for p, iface, name, _, _ in f.take() if iface == MSG and name == "Added"]
                assert added == [modems[f"Line {slot}"]], added
                admitted, pending = f.test("Stats")
                assert admitted == int(result != "unsupported")
                assert bool(pending) == (result == "unknown")
                if pending:
                    f.test("Resolve", "ts", pending, "reject")
                assert tuple(f.test("SmsCounts")) == (1, 1, 0)
                assert not f.mm(modems[f"Line {3 - slot}"], MSG, "List")
                print(
                    "PASS one Chatty failure notice, original anonymous line",
                    slot,
                    result,
                    "Create=1 Send=1 Delete=0",
                    flush=True,
                )
