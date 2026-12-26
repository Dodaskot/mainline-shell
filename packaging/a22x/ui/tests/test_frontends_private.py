# SPDX-License-Identifier: GPL-3.0-or-later
"""Run real Calls and Chatty executables against isolated, synthetic origins."""

import argparse
import contextlib
import errno
import os
import re
import resource
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
CALLS = "org.gnome.Calls"
CHATTY = "sm.puri.Chatty"
LINES = [(1, 8), (2, 14)]


def profile(env, home):
    return dict(
        env,
        HOME=str(home),
        XDG_RUNTIME_DIR=str(home),
        XDG_CONFIG_HOME=str(home / "config"),
        XDG_CACHE_HOME=str(home / "cache"),
        XDG_DATA_HOME=str(home / "data"),
        XDG_STATE_HOME=str(home / "state"),
        GSETTINGS_BACKEND="memory",
        GIO_USE_VFS="local",
        NO_AT_BRIDGE="1",
        GTK_A11Y="none",
        GSK_RENDERER="cairo",
        GDK_BACKEND="x11",
        PULSE_SERVER="unix:" + str(home / "unused"),
        PIPEWIRE_REMOTE="unused",
        FOLKS_BACKENDS_ALLOWED="key-file",
        FOLKS_PRIMARY_STORE="key-file",
    )


def isolated_worker(home, entry_point=Path(__file__).resolve()):
    # Keep only build dependencies and paths. Never inherit desktop bus addresses,
    # user settings, Wayland/X11 connections, network proxies or account profiles.
    allowed = (
        "PATH",
        "LD_LIBRARY_PATH",
        "PKG_CONFIG_PATH",
        "C_INCLUDE_PATH",
        "CPLUS_INCLUDE_PATH",
        "LIBRARY_PATH",
        "XDG_DATA_DIRS",
        "FOLKS_BACKEND_PATH",
        "TMPDIR",
        "LANG",
    )
    env = profile({k: os.environ[k] for k in allowed if k in os.environ}, home)
    env.update(
        DBUS_SYSTEM_BUS_ADDRESS="unix:path=" + str(home / "unused"),
        DBUS_SESSION_BUS_ADDRESS="unix:path=" + str(home / "unused"),
    )
    guard = home / "unix-only"
    subprocess.run(
        [
            "cc",
            "-std=c17",
            "-Wall",
            "-Wextra",
            "-Werror",
            HERE / "unix-only.c",
            "-lseccomp",
            "-o",
            guard,
        ],
        check=True,
        env=env,
    )
    subprocess.run(
        [
            guard,
            "xvfb-run",
            "-a",
            "-s",
            "-screen 0 1280x720x24 -extension GLX -nolisten tcp",
            sys.executable,
            "-B",
            entry_point,
            "--worker",
            *sys.argv[1:],
        ],
        check=True,
        env=env,
        stdin=subprocess.DEVNULL,
    )


def verify_worker():
    if not os.environ.get("DISPLAY", "").startswith(":") or "XAUTHORITY" not in os.environ:
        raise RuntimeError("expected private Xvfb")
    for family in [socket.AF_INET, socket.AF_INET6]:
        try:
            sock = socket.socket(family)
        except OSError as exc:
            if exc.errno != errno.EPERM:
                raise
        else:
            sock.close()
            raise RuntimeError("expected UNIX-only process")


def wait_for(check, proc, timeout=12):
    until = time.monotonic() + timeout
    while time.monotonic() < until:
        if proc.poll() is not None:
            raise RuntimeError(f"client exited early ({proc.returncode})")
        result = check()
        if result:
            return result
        time.sleep(0.025)
    raise TimeoutError(check)


@contextlib.contextmanager
def client(f, service, build, args):
    with tempfile.TemporaryDirectory() as directory:
        home = Path(directory)
        env = profile(f.environment, home)
        env["GSETTINGS_SCHEMA_DIR"] = str(build / "data")
        exe = "chatty"
        if service == CALLS:
            exe = "gnome-calls"
            env.update(
                CALLS_PLUGIN_DIR=str(build / "plugins"), CALLS_RECORD_DIR=str(home / "records")
            )
            if args.calls_library_path:
                env["LD_LIBRARY_PATH"] = args.calls_library_path
            if args.mm_only:
                env["GSETTINGS_BACKEND"] = "keyfile"
                subprocess.run(
                    ["gsettings", "set", CALLS, "autoload-plugins", "['mm']"],
                    check=True,
                    env=env,
                    cwd=home,
                )
        with subprocess.Popen(
            [build / "src" / exe, "--gapplication-service"], env=env, cwd=home
        ) as proc:
            try:
                wait_for(lambda: f.bus.name_has_owner(service), proc)
                yield proc, home
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(5)
                    except subprocess.TimeoutExpired:
                        proc.kill()


def sim_label(f, om, slot):
    """Two lines without a reported slot read "SIM n" in natural object order."""
    mm = "org.freedesktop.ModemManager1"
    objects = f.bus.call_blocking(mm, "/org/freedesktop/ModemManager1", om, "GetManagedObjects", "", ())
    modems = {p: i[mm + ".Modem"]["Model"] for p, i in objects.items() if mm + ".Modem" in i}

    def natural(path):
        return [int(t) if t.isdigit() else t for t in re.split(r"(\d+)", str(path))]

    ranked = sorted(modems, key=natural)
    if len(ranked) < 2:
        return f"Line {slot}"
    return "SIM %d" % (1 + next(i for i, p in enumerate(ranked) if modems[p] == f"Line {slot}"))


def check_calls(f, args, om, call_interface):
    with client(f, CALLS, args.calls, args) as (proc, _):

        def calls(timeout=5):
            objects = f.bus.call_blocking(
                CALLS, "/org/gnome/Calls", om, "GetManagedObjects", "", (), timeout=timeout
            )
            return [
                ifaces[CALLS + ".Call"] for ifaces in objects.values() if CALLS + ".Call" in ifaces
            ]

        # A cold startup with no IP or desktop services can exceed 5 seconds.
        assert not calls(timeout=45)
        for slot, gen in LINES:
            call = f.test("IncomingCall", "ytts", slot, gen, slot, "+15555550199")
            active = wait_for(lambda: calls(timeout=45), proc, timeout=50)
            assert len(active) == 1
            assert active[0]["Hints"]["origin-label"] == sim_label(f, om, slot)
            assert tuple(f.test("Stats")) == (slot - 1, 0)
            f.expect(slot, gen, "hangup")
            f.mm(call, call_interface, "Hangup")
            wait_for(lambda: not calls(), proc)
            assert tuple(f.test("Stats")) == (slot, 0)
            print("PASS gnome-calls origin, incoming and removal on line", slot, flush=True)


def check_chatty(f, args):
    with client(f, CHATTY, args.chatty, args) as (proc, home):

        def rows():
            for path in home.rglob("chatty-history.db"):
                try:
                    with contextlib.closing(
                        sqlite3.connect(path.as_uri() + "?mode=ro", uri=True)
                    ) as db:
                        return db.execute(
                            "SELECT line_id, label FROM chatty_sms_lines_v1 ORDER BY message_id"
                        ).fetchall()
                except sqlite3.OperationalError:
                    # SQLite schema creation can overlap with the first delivery.
                    continue
            return []

        for slot, gen in LINES:
            f.test("IncomingSms", "yttss", slot, gen, 1, "+15555550199", "synthetic")
            wait_for(lambda: len(rows()) == slot, proc)
        data = rows()
        assert len({key for key, _ in data}) == 2
        # Two lines read "SIM 1" and "SIM 2" (no operator in the fixture),
        # never the modem model, and need no local tag to differ.
        assert sorted(label for _, label in data) == ["SIM 1", "SIM 2"], data
        assert all("fixture-line-" not in label and key[:8] not in label for key, label in data)
        assert tuple(f.test("Stats")) == (0, 0)
        wait_for(lambda: tuple(f.test("SmsCounts")) == (0, 0, 2), proc)
        print(
            "PASS chatty identical sender and body, distinct lines, no send, exact deletes",
            flush=True,
        )


def check_xmpp(f, args):
    from test_chatty_private import compile_client

    with tempfile.TemporaryDirectory() as directory:
        home = Path(directory)
        test = compile_client(args.chatty, home, source="chatty-purple-private.c")
        env = profile(f.environment, home)
        env.update(
            G_TEST_BUILDDIR=directory,
            G_TEST_SRCDIR=directory,
            GSETTINGS_SCHEMA_DIR=str(args.chatty / "data"),
        )
        subprocess.run([test, args.xmpp_plugins], check=True, cwd=home, env=env, timeout=30)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "native", type=Path, help="native checkout including tests/private_fixture.py"
    )
    parser.add_argument("--program", type=Path, help="override the fixture replay executable")
    parser.add_argument("--calls", type=Path, help="Calls Meson build")
    parser.add_argument("--chatty", type=Path, help="Chatty Meson build")
    parser.add_argument(
        "--calls-library-path", help="optional LD_LIBRARY_PATH for a separate Calls SDK"
    )
    parser.add_argument(
        "--mm-only", action="store_true", help="set only mm in a fresh Calls keyfile"
    )
    parser.add_argument(
        "--xmpp-plugins", type=Path, help="test offline XMPP with these purple plugins"
    )
    parser.add_argument(
        "--xmpp-only", action="store_true", help="skip SMS when checking legacy Chatty"
    )
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if not (args.chatty or args.calls) or (args.xmpp_plugins and not args.chatty):
        parser.error("provide a Meson build for each selected client")
    if args.xmpp_only and not args.xmpp_plugins:
        parser.error("--xmpp-only needs --xmpp-plugins")
    if not __debug__ or os.geteuid() == 0:
        parser.error("use an unprivileged user and enable assertions")
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    if not args.worker:
        with tempfile.TemporaryDirectory() as directory:
            isolated_worker(Path(directory))
        return
    verify_worker()
    sys.path.insert(0, str(args.native.resolve() / "tests"))
    from private_fixture import CALL, MM, OM, TEST, fixture

    for key in ["program", "chatty", "calls", "xmpp_plugins"]:
        if value := getattr(args, key):
            setattr(args, key, value.resolve(strict=True))
    for mode in ["calls", "chatty", "xmpp_plugins"]:
        if not getattr(args, mode) or (mode == "chatty" and args.xmpp_only):
            continue
        with fixture(**({"program": args.program} if args.program else {})) as f:
            assert (
                f.environment["DBUS_SYSTEM_BUS_ADDRESS"]
                == f.environment["DBUS_SESSION_BUS_ADDRESS"]
                == f.address
            )
            assert f.address.startswith("unix:path=/tmp/a22x-v5-bus-")
            assert f.bus.get_name_owner(MM) == f.bus.get_name_owner(TEST)
            f.line(1, 8, "home")
            f.line(2, 14, "roaming")
            assert tuple(f.test("Stats")) == (0, 0)
            assert tuple(f.test("SmsCounts")) == (0, 0, 0)
            if mode == "calls":
                check_calls(f, args, OM, CALL)
            elif mode == "chatty":
                check_chatty(f, args)
            else:
                check_xmpp(f, args)


if __name__ == "__main__":
    main()
