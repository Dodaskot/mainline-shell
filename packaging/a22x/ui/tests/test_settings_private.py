# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a real Settings WWAN panel and exercise it against private MM and NM services."""

import argparse
import contextlib
import os
import re
import select
import shlex
import subprocess
import sys
import tempfile
import time
from pathlib import Path

root = Path(__file__).resolve().parent


def compile_panel(src, out, *, editor=False):
    version = re.search(r"version\s*:\s*'([0-9.]+)'", (src / "meson.build").read_text())[1]
    variant = version.split(".")[0]
    if variant not in ("48", "50", "51"):
        raise ValueError(f"Unsupported panel {version}")
    bp = shlex.split(os.environ.get("BLUEPRINT_COMPILER", "blueprint-compiler"))
    ww = src / "panels/wwan"
    common = src / "panels/common"
    ui = out / "ui"
    ui.mkdir(exist_ok=True, parents=True)

    def run(*a):
        return subprocess.run(a, check=True)

    (out / "config.h").write_text(f'''#define GETTEXT_PACKAGE "gnome-control-center-2.0"
    #define PACKAGE_VERSION "{version}"
    #define VERSION "{version}"
    #define HAVE_NETWORK_MANAGER 1
    #define BUILD_NETWORK 1
    #define BUILD_WWAN 1
    #define HAVE_WWAN 1
    ''')
    if (src / "shell/cc-panel.blp").exists():
        run(*bp, "batch-compile", ui, src / "shell", src / "shell/cc-panel.blp")
    for path, name in ((ww, "wwan"), (common, "common")):
        blps = sorted(path.glob("*.blp")) if path == ww else list(path.glob("cc-list-row.blp"))
        if blps:
            run(*bp, "batch-compile", ui, path, *blps)
        xml = path / (name + ".gresource.xml")
        if name == "common":
            xml = out / "common.gresource.xml"
            xml.write_text(
                '<gresources><gresource prefix="/org/gnome/control-center/common"><file>cc-list-row.ui</file></gresource><gresource prefix="/org/gnome/Settings/gtk"><file>cc-panel.ui</file></gresource></gresources>'
            )
        for ext, mode in (("c", "source"), ("h", "header")):
            target = out / ("cc-" + name + "-resources." + ext)
            run(
                "glib-compile-resources",
                "--sourcedir=" + str(ui),
                "--sourcedir=" + str(path),
                "--sourcedir=" + str(src / "shell"),
                "--generate-" + mode,
                "--c-name",
                "cc_" + name,
                "--target=" + str(target),
                xml,
            )
    pc = "gtk4 libadwaita-1 libnm libnma-gtk4 mm-glib gcr-4 polkit-gobject-1 gio-unix-2.0".split()

    def pkg(prop):
        return shlex.split(subprocess.check_output(["pkg-config", prop, *pc], text=True))

    flags = '-std=gnu11 -O1 -g -fPIC -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -Wno-strict-aliasing -Wno-missing-field-initializers -Wcast-align -Wmissing-declarations -Wmissing-prototypes -Wnested-externs -Wno-deprecated-declarations -Werror=implicit-function-declaration -Werror=incompatible-pointer-types -Werror=int-conversion -Werror=return-type -Werror=format-security -DHAVE_CONFIG_H -DG_LOG_DOMAIN="cc-wwan-panel" -DPANEL_ID="wwan" -DGNOMELOCALEDIR="/usr/share/locale"'.split()
    flags.extend("-I" + str(p) for p in (out, src, src / "shell", common, ww))
    flags.extend(pkg("--cflags"))
    if variant != "51":
        flags.append("-DOLDER_SHELL")
    if editor:
        flags.append("-DTEST_SIM_EDITOR")
    objects = []
    sources = [
        *sorted(ww.glob("*.c")),
        *sorted(out.glob("*resources.c")),
        common / "cc-list-row.c",
        *common.glob("cc-flight-watch.c"),
        src / "shell/cc-object-storage.c",
        src / "shell/cc-panel.c",
        src / "shell/cc-log.c",
    ]
    if variant != "51":
        sources.append(src / "shell/cc-shell.c")
    sources.remove(ww / "cc-wwan-panel.c")
    sources.append(root / "settings-client.c")

    for c in sources:
        o = out / (c.stem + ".o")
        cmd = [
            flag
            for flag in flags
            if c.name != "cc-object-storage.c" or not flag.startswith("-DG_LOG_DOMAIN=")
        ]
        run("cc", *cmd, "-c", c, "-o", o)
        objects.append(o)
    run("cc", "-Wl,--gc-sections", *objects, *pkg("--libs"), "-o", out / "settings-client")


def exercise(build, native, program, *, line_schema=None, editor_only=False, dual_family=False):
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(native / "tests"))
    from gi.repository import GLib
    from private_fixture import MM, MODEM, MROOT, OM, PROGRAM, TEST, fixture

    from settings_nm_fixture import Network

    program = program or PROGRAM

    def tick():
        loop = GLib.MainContext.default()
        while loop.pending():
            loop.iteration(False)

    class Client:
        def __init__(self, process):
            self.process = process

        def ask(self, line=None):
            p = self.process
            if line:
                p.stdin.write(line.encode() + b"\n")
                p.stdin.flush()
            deadline = time.monotonic() + 40
            while time.monotonic() < deadline:
                tick()
                if not select.select([p.stdout], [], [], 0.003)[0]:
                    continue
                reply = p.stdout.readline()
                if not reply:
                    raise RuntimeError(("stopped", p.poll()))
                if reply.startswith(b"@"):
                    return reply.decode().strip()[1:]
            raise TimeoutError("no client reply")

        def snap(self):
            for i in range(16):
                row = self.ask("s")
                select.select([], [], [], 0.012)
            print(row, flush=True)
            return row

    @contextlib.contextmanager
    def client(f, home):
        assert (
            f.environment["DBUS_SYSTEM_BUS_ADDRESS"]
            == f.environment["DBUS_SESSION_BUS_ADDRESS"]
            == f.address
        )
        assert f.bus.get_name_owner(MM) == f.bus.get_name_owner(TEST)
        env = dict(
            f.environment,
            HOME=home,
            XDG_CONFIG_HOME=home + "/config",
            XDG_CACHE_HOME=home + "/cache",
            XDG_DATA_HOME=home + "/data",
            XDG_RUNTIME_DIR=home,
            PULSE_SERVER="unix:" + home + "/no-pulse",
            PIPEWIRE_REMOTE="no-pipewire",
            GSETTINGS_BACKEND="memory",
            GTK_A11Y="none",
            GSK_RENDERER="cairo",
            GDK_BACKEND="x11",
            G_DEBUG="fatal-criticals",
            GIO_USE_VFS="local",
            NO_AT_BRIDGE="1",
        )
        env.pop("WAYLAND_DISPLAY", None)
        with subprocess.Popen(
            [build / "settings-client"],
            env=env,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            bufsize=0,
        ) as p:
            c = Client(p)
            try:
                assert c.ask() == "ready"
                yield c
                p.stdin.write(b"q\n")
                p.stdin.flush()
                assert p.wait(4) == 0
            finally:
                if p.poll() is None:
                    p.terminate()
                    try:
                        p.wait(2)
                    except subprocess.TimeoutExpired:
                        p.kill()

    def wait(condition):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            tick()
            if condition():
                return
            select.select([], [], [], 0.003)
        raise TimeoutError("profile did not respond")

    def exercise_editor(f):
        """Use physical slot paths on local MM proxies; keep all NM state read-only."""
        import copy

        network = Network(f)
        f.line(2, 14, "roaming")
        f.line(1, 8, "home")
        objects = f.mm(MROOT, OM, "GetManagedObjects")
        profiles = []
        for slot in (1, 2):
            path = next(p for p, iface in objects.items()
                        if MODEM in iface and iface[MODEM]["Model"] == f"Line {slot}")
            profile = network.add(slot, sim="fixture-subscription-" + ("A" if slot == 1 else "B"))
            profile.settings["connection"]["autoconnect"] = True
            for ip in ("ipv4", "ipv6"):
                profile.settings[ip]["route-metric"] = type(profile.settings[ip]["route-metric"])(
                    1040 if slot == 1 else 1050
                )
            network.device(path, profile)
            profiles.append((profile, copy.deepcopy(profile.settings)))

        def read_only():
            tick()
            assert not network.writes and not network.activations and not network.disconnections
            assert all(p.settings == snapshot for p, snapshot in profiles)
            assert set(network.requests) <= {
                "GetManagedObjects", "GetSettings", "GetPermissions", "GetAll", "Get", "Introspect",
            }
            assert tuple(f.test("Stats")) == (0, 0)
            assert tuple(f.test("SmsCounts")) == (0, 0, 0)

        f.environment["A22X_UI_SYNTHETIC_SLOTS"] = "1"
        f.environment["GSETTINGS_SCHEMA_DIR"] = str(line_schema)
        f.environment["LC_ALL"] = "C.UTF-8"
        f.environment["LANGUAGE"] = "C"
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            def snapshot():
                fields = ui.ask("T?").split()
                assert fields[0] == "editor"
                return tuple(map(int, fields[1:]))

            def state(*want):
                # Device count, pages with the row, open dialog, save enabled, error
                # hint, saved style state, matching pages, matching switcher.
                deadline = time.monotonic() + 6
                while time.monotonic() < deadline:
                    current = snapshot()
                    if all(expected is None or value == expected
                           for value, expected in zip(current, want)):
                        read_only()
                        return
                    select.select([], [], [], 0.02)
                raise AssertionError(("editor", current, want))

            def open_dialog(slot=1):
                assert ui.ask(f"T+{slot}") == "activated"
                state(2, 2, 1, 0, 0)

            def both(command):
                for slot in (1, 2):
                    open_dialog(slot)
                    edit(command)
                    edit("s")

            def edit(command):
                assert ui.ask("T" + command) == "done"

            def layout(token):
                assert ui.ask("P" + token) == "layout"

            state(2, 2, 0, 0, 0, 0, 0, 0)
            open_dialog()
            edit("i")
            state(2, 2, 1, 0, 1, 0, 0, 0)
            edit("s")  # Even a forced save cannot partially commit a rejected name.
            state(2, 2, 0, 0, 0, 0, 0, 0)
            open_dialog()
            edit("n")
            state(2, 2, 1, 1, 0, 0, 0, 0)
            edit("c")
            state(2, 2, 0, 0, 0, 0, 0, 0)
            print("PASS editor invalid name and cancel keep all four keys unchanged", flush=True)

            open_dialog()
            edit("n")
            edit("s")
            state(2, 2, 0, 0, 0, 2, 1, 1)  # only this SIM
            open_dialog(2)
            edit("n")
            edit("s")
            state(2, 2, 0, 0, 0, 1, 3, 3)
            print("PASS editor both names and colours, trim, pages and switcher, one SIM at a time", flush=True)
            layout("2")
            state(2, 2, 0, 0, 0, 1, 3, 3)
            print("PASS editor reversed physical slots override discovery and model order", flush=True)

            for token, description in (
                ("0", "no slot properties"),
                ("3", "single-slot legacy map"),
                ("4", "two modems claim the same primary"),
                ("5", "primary points away from the active SIM"),
                ("6", "active SIM path occurs twice"),
                ("7", "partial slot information"),
                ("8", "legacy model labels only"),
                ("9", "missing primary"),
                ("B", "primary out of range"),
            ):
                layout(token)
                state(2, 0, 0, 0, 0, 1, 0, 0)
                assert ui.ask("T+1") == ui.ask("T+2") == "hidden"
                if token in {"4", "5", "6", "7", "9", "B"}:
                    assert ui.ask("d1") == ui.ask("d2") == "unavailable"
                    read_only()
                print("PASS editor hidden, no personalisation for", description, flush=True)

            layout("1")
            state(2, 2, 0, 0, 0, 1, 3, 3)
            open_dialog()
            edit("x")
            layout("A")  # Local cache changed before the notification.
            edit("s")
            state(2, None, 0, 0, 0, 1)
            print("PASS editor checks the current cached paths before a save", flush=True)

            layout("1")
            state(2, 2, 0, 0, 0, 1, 3, 3)
            open_dialog(2)
            edit("x")
            f.line(2, 15, "absent")
            state(1, None, 1)
            edit("s")
            state(1, None, 0, 0, 0, 1)
            print("PASS editor lost line cannot commit an open edit", flush=True)

            f.line(2, 16, "home")
            state(2)
            layout("1")
            state(2, 2, 0, 0, 0, 1, 3, 3)
            open_dialog(2)
            edit("x")
            f.line(2, 17, "absent")
            state(1, None, 1)
            f.line(2, 18, "home")
            state(2)
            layout("1")
            state(2, 2, 1)
            edit("s")
            state(2, 2, 0, 0, 0, 1, 3, 3)
            print("PASS editor same paths and slots after hotplug reject a stale dialog", flush=True)

            layout("6")
            state(2, 0, 0, 0, 0, 1, 0, 0)
            assert ui.ask("d1") == ui.ask("d2") == "unavailable"
            f.line(2, 19, "absent")
            state(1, None, 0, 0, 0, 1)
            f.line(2, 20, "home")
            state(2)
            layout("1")
            state(2, 2, 0, 0, 0, 1, 3, 3)
            print("PASS a SIM of unknown place offers no choice, before and after a removal", flush=True)

            both("=")
            state(2, 2, 0, 0, 0, 3, 3, 3)
            print("PASS editor equal names and colours keep distinct numeric slots", flush=True)

            both("z")
            state(2, 2, 0, 0, 0, 0, 0, 0)
        read_only()
        assert {"GetManagedObjects", "GetSettings"} <= set(network.requests)
        print("PASS editor reset, NM and MM read-only throughout", flush=True)
        network.bus.close()

    from settings_policy_fixture import exercise_policy
    if not editor_only:
        exercise_policy(program, client, wait)

    if line_schema:
        with fixture(program=program, start=False) as f:
            f.command.append("--synthetic-subscriptions")
            f.start()
            exercise_editor(f)
        if editor_only:
            return

    def exercise_roaming(f):
        network = Network(f)
        first = network.add(1)
        second = network.add(2)
        network.add(0, unique=False)
        network.add(1, sim="different-subscription")
        f.line(1, 8, "home")
        f.line(2, 14, "roaming")

        def assert_row(ui, expected):
            row = ui.snap()
            assert sorted(row.split("|")[1:]) == sorted(expected), row
            assert ("device-settings" in row) == bool(expected), row
            assert row.startswith("state " + str(len(expected)) + " 0 "), row
            assert " 0:-" in row

        a = "Line 1:1:1:Line 1:1:0:settings-view"
        b = "Line 2:1:1:Line 2:1:0:settings-view"
        enabled = "Line 2:1:1:Line 2:1:1:settings-view"
        locked = "Line 1:1:2:Line 1:0:0:sim-lock-view"
        blocked = "Line 1:1:1:Line 1:0:0:settings-view"
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            assert ui.ask("L") == "labels"
            print("PASS SIM numbers from older service models")
            # Without SIM slots, operator names or a "SIM n" model, the
            # replay lines keep their unique model names.
            assert_row(ui, [a, b])
            assert ui.ask("d2") == "unavailable" and not network.writes
            print("PASS reverse discovery, no implicit data profile")
            assert ui.ask("2") == "toggled"
            assert_row(ui, [a, enabled])
            assert len(network.writes) == 1
            number, settings, flags, args = network.writes[0]
            assert number == 2 and int(flags) == 65 and int(args["version-id"]) == 1
            assert not settings["gsm"]["home-only"]
            assert first.original == first.settings
            expected = second.original
            expected["gsm"]["home-only"] = False
            assert settings == expected
            print("PASS roaming changes one bound profile and only gsm.home-only")
            f.line(1, 9, "pin")
            assert_row(ui, [locked, enabled])
            assert ui.ask("1") == "unavailable"
            f.line(2, 15, "absent")
            assert_row(ui, [locked])
            f.line(1, 10, "searching")
            assert_row(ui, [a])
            f.line(2, 16, "home")
            assert_row(ui, [a, enabled])
            assert len(network.writes) == 1
            print("PASS PIN and hotplug never write or leave a stale loading page")
            duplicate = network.add(1)
            assert_row(ui, [blocked, enabled])
            assert ui.ask("1") == "unavailable"
            network.remove(duplicate)
            assert_row(ui, [a, enabled])
            print("PASS ambiguous profiles disabled, unbound and mismatched profiles ignored")
            first.failure = True
            assert ui.ask("1") == "toggled"
            assert_row(ui, [a, enabled])
            assert len(network.writes) == 2 and first.settings["gsm"]["home-only"]
            first.failure = False
            print("PASS failed Update2 resets visible state without retry")
            first.delay = True
            assert ui.ask("1") == "toggled"
            wait(lambda: first.pending)
            f.line(1, 11, "absent")
            assert_row(ui, [enabled])
            f.line(1, 12, "home")
            first.release()
            assert_row(ui, [a, enabled])
            assert len(network.writes) == 2
            print("PASS stale GetSettings after reuse of MM paths cannot write")
            second.delay = True
            assert ui.ask("2") == "toggled"
            wait(lambda: second.pending)
            f.shutdown()
            assert_row(ui, [])
            f.start()
            f.line(2, 14, "roaming")
            second.release()
            assert_row(ui, [enabled])
            assert (
                len(network.writes) == 2 and not network.activations and not network.disconnections
            )
            print("PASS service replacement retires pending work and refreshes proxy ownership")
        network.bus.close()

    def exercise_startup(f, known):
        """Both NM profiles request autoconnect before MM registration."""
        network = Network(f)
        f.line(1, 8, "searching")
        f.line(2, 14, "searching")
        objects = f.mm(MROOT, OM, "GetManagedObjects")
        devices = {}
        for slot in (1, 2):
            modem = next(
                path
                for path, iface in objects.items()
                if MODEM in iface and iface[MODEM]["Model"] == f"Line {slot}"
            )
            sim = "fixture-subscription-" + ("A" if slot == 1 else "B")
            profile = network.add(slot, sim=sim if known else None)
            profile.settings["connection"]["autoconnect"] = True
            devices[slot] = network.device(modem, profile)
            devices[slot].state = 20  # NM_DEVICE_STATE_UNAVAILABLE
        devices[2].available = False
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            for states in (
                (20, 20),
                (30, 20),
                (30, 30),
                (40, 30),
                (120, 30),
                (30, 30),
                (30, 40),
                (30, 100),
            ):
                for slot, state in enumerate(states, 1):
                    if devices[slot].state != state:
                        if state == 30:
                            f.line(slot, 8 if slot == 1 else 14, "home")
                        devices[slot].change_state(state)
                if states == (40, 30):
                    devices[2].change_available(True)
                row = ui.snap()
                count = sum(d.state > 20 and d.available and known for d in devices.values())
                assert row.startswith(f"state 2 {count} device-settings "), row
                assert not network.writes and not network.activations and not network.disconnections
        methods = set(network.requests)
        assert {"GetManagedObjects", "GetSettings"} <= methods, methods
        assert methods <= {
            "GetManagedObjects",
            "GetSettings",
            "GetPermissions",
            "GetAll",
            "Get",
            "Introspect",
        }, methods
        assert tuple(f.test("Stats")) == (0, 0)
        print(
            "PASS early autoconnect profiles, registration and failed first activation, read-only panel",
            "identified" if known else "anonymous",
            sorted(methods),
            flush=True,
        )
        network.bus.close()

    def exercise_data(f):
        network = Network(f)
        f.line(1, 8, "home")
        f.line(2, 14, "roaming")
        objects = f.mm(MROOT, OM, "GetManagedObjects")
        profiles = {}
        devices = {}
        for slot in (1, 2):
            modem = next(
                path
                for path, iface in objects.items()
                if MODEM in iface and iface[MODEM]["Model"] == f"Line {slot}"
            )
            profile = network.add(slot, sim="fixture-subscription-" + ("A" if slot == 1 else "B"))
            profiles[slot] = profile
            profile.settings["connection"]["autoconnect"] = True
            for ip in ("ipv4", "ipv6"):
                profile.settings[ip]["route-metric"] = type(profile.settings[ip]["route-metric"])(
                    1040 if slot == 1 else 1050
                )
            devices[slot] = network.device(modem, profile)
        import copy

        originals = {n: copy.deepcopy(p.settings) for n, p in profiles.items()}

        def view(ui, n, chosen):
            row = ui.snap()
            assert row.startswith(f"state 2 {n} device-settings {int(n > 1)}:{chosen}|"), row

        for locks, count, line in (("35", 2, 1), ("53", 2, 1), ("23", 1, 2), ("54", 1, 1)):
            f.environment["A22X_UI_SYNTHETIC_LOCKS"] = locks
            with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
                view(ui, count, "-" if locks == "23" else f"Line {line}")
                assert not network.writes and not network.activations and not network.disconnections
            print("PASS local SIM lock states", locks, "available data profiles", count)
        del f.environment["A22X_UI_SYNTHETIC_LOCKS"]

        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "Line 1")
            f.line(1, 9, "pin")
            view(ui, 1, "-")
            assert ui.ask("d2") == "unavailable"
            f.line(1, 10, "home")
            view(ui, 2, "Line 1")
            assert not network.writes and not network.activations and not network.disconnections
            print("PASS silent rebuild with two identified subscriptions, PIN and reappearance")
            profiles[2].failure = True
            assert ui.ask("d2") == "selected"
            view(ui, 2, "Line 1")
            assert len(network.writes) == 1 and network.writes[-1][0] == 2
            assert profiles[1].settings == originals[1] and profiles[2].settings == originals[2]
            print("PASS rejected promotion never demotes the current data preference")
            profiles[2].failure = False
            profiles[2].delay = True
            assert ui.ask("d2") == "selected"
            wait(lambda: profiles[2].pending)
            f.line(2, 15, "pin")
            view(ui, 1, "Line 1")
            f.line(2, 16, "roaming")
            profiles[2].release()
            view(ui, 2, "Line 1")
            assert len(network.writes) == 1
            print("PASS SIM replacement while reading data profiles makes no stale Update2")
            assert ui.ask("d2") == "selected"
            view(ui, 2, "Line 2")
            assert [x[0] for x in network.writes] == [2, 2, 1]
            for n, settings, flags, args in network.writes[1:]:
                assert int(flags) == 65 and int(args["version-id"]) == 1
                old = copy.deepcopy(originals[n])
                for ip in ("ipv4", "ipv6"):
                    old[ip]["route-metric"] = 1040 if n == 2 else 1050
                    old[ip]["dns-priority"] = 115 if n == 2 else 120
                assert old == settings, (n, old, settings)
            assert not network.activations and not network.disconnections
            print(
                "PASS explicit data preference changes only IPv4/IPv6 metrics and DNS, no activation"
            )
            profiles[2].failure = True
            assert ui.ask("d1") == "selected"
            view(ui, 2, "-")
            assert [x[0] for x in network.writes] == [2, 2, 1, 1, 2]
            assert list(profiles[i].settings["ipv4"]["route-metric"] for i in (1, 2)) == [
                1040,
                1040,
            ]
            print("PASS partial save leaves tied priority unselected and does not retry")
            profiles[2].failure = False
            assert ui.ask("d1") == "selected"
            view(ui, 2, "Line 1")
            assert [x[0] for x in network.writes] == [2, 2, 1, 1, 2, 1, 2]
            assert not network.activations and not network.disconnections
            print("PASS explicit reselection resolves tie, no implicit handover")
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "Line 1")
            assert (
                len(network.writes) == 7 and not network.activations and not network.disconnections
            )
            print("PASS new Settings process restores preference from saved NM profiles")
        # A second profile bound to SIM 2, like a provider wizard profile that
        # never connected, carries a stale high preference. The used profile
        # must be chosen and the wizard one demoted and switched off.
        wizard = network.add(2, sim="fixture-subscription-B")
        for ip in ("ipv4", "ipv6"):
            wizard.settings[ip]["route-metric"] = type(wizard.settings[ip]["route-metric"])(1040)
        from settings_nm_fixture import T

        # Both connect automatically and the wizard profile comes first. Only
        # the timestamp of the profile that carried data can pick it.
        wizard.settings["connection"]["autoconnect"] = True
        profiles[2].settings["connection"]["timestamp"] = T(1797000000)
        profiles[2].version += 1
        devices[2].profile = wizard
        devices[2].extra.append(profiles[2])
        devices[2].change_available(True)
        writes = len(network.writes)
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "-")
            assert ui.ask("d2") == "selected"
            view(ui, 2, "Line 2")
            written = {x[0]: x[1] for x in network.writes[writes:]}
            assert set(written) == {profiles[2].number, profiles[1].number, wizard.number}, written
            for ip in ("ipv4", "ipv6"):
                assert profiles[2].settings[ip]["route-metric"] == 1040
                assert profiles[1].settings[ip]["route-metric"] == 1050
                assert wizard.settings[ip]["route-metric"] == 1050
            # One SIM, one profile in use. Nothing is deleted.
            assert not wizard.settings["connection"]["autoconnect"] and wizard in network.profiles
            assert profiles[2].settings["connection"]["autoconnect"]
            assert not network.activations and not network.disconnections
            print("PASS used profile of a SIM chosen over a wizard profile, which is demoted and switched off")
        network.bus.close()

    def exercise_phone_profiles(f):
        """The profile set of the phone: the working SIM 2 profile has no
        gsm.sim-id and is active; a bound wizard profile never connected."""
        network = Network(f)
        f.line(1, 8, "home")
        f.line(2, 14, "home")
        objects = f.mm(MROOT, OM, "GetManagedObjects")
        modems = {
            slot: next(
                path
                for path, iface in objects.items()
                if MODEM in iface and iface[MODEM]["Model"] == f"Line {slot}"
            )
            for slot in (1, 2)
        }
        from settings_nm_fixture import T

        def profile(name, slot, sim, autoconnect, metric, used=0):
            p = network.add(slot, sim=sim, unique=False)
            p.settings["connection"]["id"] = name
            p.settings["connection"]["autoconnect"] = autoconnect
            if used:
                p.settings["connection"]["timestamp"] = T(used)
            for ip in ("ipv4", "ipv6"):
                p.settings[ip]["route-metric"] = type(p.settings[ip]["route-metric"])(metric)
            p.original = copy.deepcopy(p.settings)
            return p

        import copy

        congstar = profile("Congstar Internet", 2, "fixture-subscription-B", False, 1040)
        hyper = profile("HyperActive", 1, "fixture-subscription-A", True, 1050, 1797000000)
        working = profile("Mobile internet SIM2", 2, None, True, 1040, 1797000500)
        other = profile("Mobile internet", 1, None, True, 1050, 1796000000)
        wizard = profile("Provider wizard", 1, None, False, 1050)
        working.settings["gsm"]["device-id"] = "fixture-line-2"
        working.original = copy.deepcopy(working.settings)
        shared = [working, other, wizard]
        first = network.device(modems[1], hyper)
        first.extra.extend(shared)
        # The wizard profile bound to SIM 2 is listed first on its modem.
        second = network.device(modems[2], congstar)
        second.extra.extend(shared)
        # A real active device must notify a transition to DISCONNECTED.
        # Keeping state 30 with an ActiveConnection can leave the row on
        # and make two "toggle" commands issue two disconnects.
        second.state = 100  # NM_DEVICE_STATE_ACTIVATED
        network.activate(second, working)
        f.environment["A22X_UI_PROFILE_WINDOW"] = "1"

        def view(ui, n, chosen):
            row = ui.snap()
            assert row.startswith(f"state 2 {n} device-settings {int(n > 1)}:{chosen}|"), row

        def untouched(*profiles):
            for p in profiles:
                assert p.settings == p.original, (p.settings["connection"]["id"], p.settings)

        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "Line 2")
            assert not network.writes
            assert ui.ask("d1") == "selected"
            view(ui, 2, "Line 1")
            assert ui.ask("d2") == "selected"
            view(ui, 2, "Line 2")
            changed = {n for n, *_ in network.writes}
            assert changed <= {working.number, hyper.number, congstar.number}, changed
            for ip in ("ipv4", "ipv6"):
                assert working.settings[ip]["route-metric"] == 1040
                assert hyper.settings[ip]["route-metric"] == 1050
                assert congstar.settings[ip]["route-metric"] == 1050
            for p in (working, hyper, congstar):
                assert p.settings["connection"]["autoconnect"] == p.original["connection"]["autoconnect"]
            untouched(other, wizard)
            assert not network.activations and not network.disconnections
            print("PASS data line choice uses the active device-bound SIM 2 profile, wizard demoted")
            # A policy changed externally must survive a later, unrelated
            # data toggle. Update both the remote version and libnm cache.
            from settings_nm_fixture import CON
            working.settings["gsm"]["home-only"] = False
            working.version += 1
            working.PropertiesChanged(CON, {"VersionId": T(working.version)}, [])
            working.Updated()
            view(ui, 2, "Line 2")
            writes = len(network.writes)
            assert ui.ask("D2") == "data"
            wait(lambda: network.disconnections)
            # Wait for the client's view of NM, not just the method call
            # on our fake service. The SIM stays the chosen one, switched off.
            wait(lambda: not working.settings["connection"].get("autoconnect", True))
            view(ui, 2, "Line 2")
            assert network.disconnections == [second.number]
            assert ui.ask("V2") == "here"
            assert len(network.writes) == writes + 1 and not network.activations
            assert ui.ask("D2") == "data"
            wait(lambda: network.activations)
            assert network.disconnections == [second.number]
            assert network.activations == [(working.path, second.path, "/")]
            assert [n for n, *_ in network.writes[writes:]] == [working.number, working.number]
            # libnm may omit the default true value in the wire format.
            assert working.settings["connection"].get("autoconnect", True)
            assert all(not update["gsm"].get("home-only", False) for _, update, *_ in network.writes[writes:])
            print("PASS data toggles preserve an externally updated roaming policy")
            assert congstar.settings["connection"]["autoconnect"] == congstar.original["connection"]["autoconnect"]
            assert hyper.settings["connection"]["autoconnect"] == hyper.original["connection"]["autoconnect"]
            untouched(other, wizard)
            print("PASS SIM 2 data switch acts only on its working profile and only on SIM 2")
        network.bus.close()

    def exercise_bound_data(f):
        """Profile selection uses modem/subscription bindings, never profile names or recency alone."""
        import copy
        from settings_nm_fixture import T

        network = Network(f)
        f.line(1, 8, "home")
        f.line(2, 14, "roaming")
        objects = f.mm(MROOT, OM, "GetManagedObjects")

        def make(slot, metric):
            profile = network.add(slot)
            profile.settings["connection"]["autoconnect"] = True
            for family in ("ipv4", "ipv6"):
                ip = profile.settings[family]
                ip["route-metric"] = type(ip["route-metric"])(metric)
            return profile

        first = make(1, 1040)
        second = make(2, 1050)
        second.settings["gsm"]["home-only"] = False
        devices = []
        for slot, profile in enumerate((first, second), 1):
            modem = next(path for path, obj in objects.items()
                         if MODEM in obj and obj[MODEM]["Model"] == f"Line {slot}")
            devices.append(network.device(modem, profile))
        # An available profile may be unrelated to the current subscription.
        foreign, mismatched, bare, wrong_port = [make(2, 1040) for _ in range(4)]
        foreign.settings["gsm"]["device-id"] = "fixture-other-device"
        mismatched.settings["gsm"]["sim-id"] = "fixture-subscription-A"
        bare.settings["gsm"].pop("device-id")
        bare.settings["connection"]["timestamp"] = T(999)
        wrong_port.settings["connection"]["interface-name"] = "unrelated0"
        for device in devices:
            device.extra.extend((foreign, mismatched, bare, wrong_port))
        original = [copy.deepcopy(p.settings) for p in network.profiles]

        def restore():
            assert not network.activations and not network.disconnections
            for p, prev in zip(network.profiles, original, strict=True):
                p.settings = copy.deepcopy(prev)
                p.version += 1
            network.writes.clear()

        def view(ui, n, chosen):
            row = ui.snap()
            assert row.startswith(f"state 2 {n} device-settings {int(n > 1)}:{chosen}|"), row

        def expect_preference(*families, event=None):
            with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
                view(ui, 2, "Line 1")
                assert not network.writes
                assert ui.ask("d2") == "selected"
                view(ui, 2, "Line 2")
                assert [n for n, *_ in network.writes] == [second.number, first.number]
                for n, updated, flags, options in network.writes:
                    assert int(flags) == 65 and int(options["version-id"]) == network.profiles[n - 1].version - 1
                    expected = copy.deepcopy(before[n - 1])
                    for family in families[n - 1]:
                        expected[family].update({"route-metric": 1040 if n == 2 else 1050,
                                                 "dns-priority": 115 if n == 2 else 120})
                    assert updated == expected
                    if event:
                        # Emit only anonymous family policy, never any profile or SIM keys.
                        def state(settings, family):
                            ip = settings.get(family, {})
                            method = ip.get("method", "absent")
                            assert method in ("auto", "disabled", "absent")
                            return (method, int(ip.get("route-metric", -2)), int(ip.get("never-default", False)),
                                    int(ip.get("dns-priority", 0)))
                        for family in ("ipv4", "ipv6"):
                            print("IP_EVENT", event, "target" if n == 2 else "former", family,
                                  *state(before[n - 1], family), *state(updated, family), sep="\t", flush=True)
                assert all(p.settings == s for p, s in zip(network.profiles[2:], original[2:], strict=True))
                assert not network.activations and not network.disconnections
            with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
                view(ui, 2, "Line 2")
                assert len(network.writes) == 2
            restore()

        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            wait(lambda: ui.ask("Y") == ("verified" if dual_family else "legacy"))
            view(ui, 2, "Line 1")
            assert not network.writes and not network.activations and not network.disconnections
        print("PASS runtime data preference policy confirmed by the private MM owner" if dual_family else
              "PASS runtime data preference policy falls back on a private MM without the method")

        before = copy.deepcopy(original)
        expect_preference(("ipv4", "ipv6"), ("ipv4", "ipv6"))
        print("PASS device-only bindings 1040/1050, fresh process, unrelated profiles and roaming unchanged")
        shots = Path("/lab/shots")
        if shots.is_dir():
            # The real panel at 360 px, opaque background, light and dark: the two line buttons,
            # the chosen data line under its heading, short values uncut, nothing past the edge.
            f.environment["A22X_UI_PROFILE_WINDOW"] = "1"
            f.environment["A22X_UI_WIDTH"] = "360"

            def shot(ui, name, theme, stress):
                reply = ui.ask(f"N{theme}{stress}{shots}/{name}-{theme}{stress}.png")
                got = dict(re.findall(r"(\w+)=(\S*)", reply))
                assert int(got["width"]) <= 360 and int(got["window"]) <= 360, reply
                assert not re.search(r"cut=\S", reply), reply
                return got

            f.environment["A22X_UI_SYNTHETIC_SLOTS"] = "1"
            schema = f.environment.get("GSETTINGS_SCHEMA_DIR")
            f.environment["GSETTINGS_SCHEMA_DIR"] = str(line_schema)
            with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
                print("SHOT state", re.sub(r"[0-9]{5,}", "N", ui.snap()), flush=True)
                assert ui.ask("V1") == "here"
                assert {shot(ui, "sim1-data", theme, stress)["words"] for stress in "01" for theme in "LD"} == {"here"}
                assert ui.ask("V2") == "other"
                assert shot(ui, "sim2-other", "L", "1")["words"] == "other"
                assert ui.ask("d2") == "selected"
                time.sleep(1)
                assert {shot(ui, "sim2-data", theme, "1")["words"] for theme in "LD"} == {"here"}
                assert len(network.writes) == 2
            del f.environment["A22X_UI_SYNTHETIC_SLOTS"]
            if schema is None:
                del f.environment["GSETTINGS_SCHEMA_DIR"]
            else:
                f.environment["GSETTINGS_SCHEMA_DIR"] = schema
            restore()
            del f.environment["A22X_UI_WIDTH"]
            del f.environment["A22X_UI_PROFILE_WINDOW"]
            print("PASS real panel at 360 px: snapshots, each SIM says where the internet goes, short values uncut")
        for p in (first, second):
            # A disabled high was accepted before the two-family contract.
            # Its own rejection test below covers that exact legacy fixture.
            p.settings["ipv6"]["method"] = "disabled"
            p.settings["ipv6"]["route-metric"] = second.settings["ipv6"]["route-metric"]
            p.settings["ipv6"]["dns-priority"] = 73
        before = [copy.deepcopy(p.settings) for p in network.profiles]
        expect_preference(("ipv4",), ("ipv4",))
        print("PASS disabled IPv6 remains unchanged when choosing an IPv4 data line")

        def reject(label, count=1, chosen="-"):
            with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
                view(ui, count, chosen)
                assert ui.ask("d1") == "unavailable"
                assert ui.ask("d2") == "unavailable"
                view(ui, count, chosen)
                assert not network.writes and not network.activations and not network.disconnections
            print("PASS no data write for", label, flush=True)

        def choose(label, before, after):
            """Nothing is written without the user, and one press settles it."""
            saved = [copy.deepcopy(p.settings) for p in network.profiles]
            with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
                view(ui, 2, before)
                assert not network.writes
                assert ui.ask("d" + after[-1]) == "selected"
                view(ui, 2, after)
                assert not network.activations and not network.disconnections
            for p, old in zip(network.profiles, saved, strict=True):
                p.settings = old
                p.version += 1
            network.writes.clear()
            print("PASS one press settles", label, flush=True)

        first.settings["gsm"].pop("device-id")
        first.settings["connection"]["timestamp"] = T(100)
        reject("unbound recent profile and sole remaining low metric")
        restore()
        first.settings["gsm"].pop("device-id")
        first.settings["connection"]["interface-name"] = "fake1"
        reject("port without GSM binding")
        restore()
        first.settings["gsm"]["sim-id"] = "fixture-subscription-B"
        reject("conflicting modem and SIM bindings")
        restore()
        first.settings["connection"]["interface-name"] = "wrong0"
        reject("conflicting interface binding")
        restore()
        for ip in ("ipv4", "ipv6"):
            metric = first.settings[ip]["route-metric"]
            first.settings[ip]["route-metric"] = type(metric)(1039)
        choose("nearby route metric is not preferred", "-", "Line 1")
        restore()
        first.settings["ipv6"]["route-metric"] = second.settings["ipv6"]["route-metric"]
        choose("disagreeing IPv4 and IPv6 priorities", "-", "Line 1")
        restore()
        first.settings["ipv4"]["method"] = "disabled"
        choose("IPv6 only with stale high metric in disabled IPv4", "-", "Line 1")
        for family in ("ipv4", "ipv6"):
            second.settings[family]["route-metric"] = first.settings[family]["route-metric"]
        choose("two preferred SIMs, one of them with a stale high in a family which is off", "Line 2", "Line 1")
        restore()
        # Keep the original refusal when the installed service may read only IPv4.
        first.settings.pop("ipv4")
        if dual_family:
            before = [copy.deepcopy(p.settings) for p in network.profiles]
            expect_preference(("ipv6",), ("ipv4", "ipv6"), event="demote-v6")
            print("PASS IPv6 without any IPv4 settings demoted with a matched service")
        else:
            reject("IPv6 without any IPv4 settings")
            restore()

        second.settings["ipv4"]["method"] = "disabled"
        second.settings["ipv4"]["dns-priority"] = 73
        first.settings.pop("ipv6")
        if dual_family:
            before = [copy.deepcopy(p.settings) for p in network.profiles]
            expect_preference(("ipv4",), ("ipv6",), event="promote-v6")
            print("PASS IPv6 promotion preserves disabled IPv4 and does not add IPv6 to an IPv4 profile")
        else:
            reject("legacy service cannot promote IPv6 with inactive IPv4")
            restore()

        for profile in (first, second):
            profile.settings["ipv6"]["method"] = "disabled"
        choose("stale high in disabled IPv6, even next to an active high in IPv4", "-", "Line 1")
        restore()

        # An invalid second profile must not make an otherwise high first
        # profile look like the user's selected preference.
        for change, label in [
            ({"never-default": True}, "no default route for one family"),
            ({"method": "link-local"}, "local-only method"),
            ({"method": "shared"}, "shared method"),
            ({"method": None}, "missing method on a present family"),
        ]:
            for key, value in change.items():
                if value is None:
                    second.settings["ipv6"].pop(key)
                else:
                    second.settings["ipv6"][key] = value
            reject(label, chosen="Line 1")
            restore()
        second.settings["ipv6"].pop("route-metric")
        choose("missing active metric", "Line 1", "Line 2")
        restore()
        second.settings.pop("ipv4")
        second.settings["ipv6"]["method"] = "ignore"
        reject("no family available for data", chosen="Line 1")
        restore()

        # The page follows live profile changes. A profile which cannot carry
        # data offers no choice; the user is not asked to repair it.
        from settings_nm_fixture import CON

        def publish(profile):
            profile.version += 1
            profile.PropertiesChanged(CON, {"VersionId": T(profile.version)}, [])
            profile.Updated()

        f.environment["A22X_UI_PROFILE_WINDOW"] = "1"
        f.environment["A22X_UI_NARROW"] = "1"
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "Line 1")
            second.settings["ipv6"]["never-default"] = True
            publish(second)
            view(ui, 1, "Line 1")
            assert ui.ask("d1") == ui.ask("d2") == "unavailable"
            second.settings = copy.deepcopy(original[1])
            second.settings.pop("ipv4")
            publish(second)
            view(ui, 2 if dual_family else 1, "Line 1")
            print("PASS a default route and IPv6-only profiles follow the installed policy", flush=True)
            second.settings = copy.deepcopy(original[1])
            publish(second)
            view(ui, 2, "Line 1")
            assert ui.ask("V2") == "other"
            assert not network.writes and not network.activations and not network.disconnections
            assert all(p.settings == s for p, s in zip(network.profiles, original, strict=True))
            print("PASS a restored profile offers the choice again without writing", flush=True)
        del f.environment["A22X_UI_NARROW"]
        del f.environment["A22X_UI_PROFILE_WINDOW"]
        restore()

        # A line which is off can be chosen. When the other profile becomes
        # unusable, nothing is turned on beside it.
        second.settings["connection"]["autoconnect"] = False
        f.environment["A22X_UI_PROFILE_WINDOW"] = "1"
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "Line 1")
            assert ui.ask("V2") == "other"
            first.settings["ipv6"]["never-default"] = True
            publish(first)
            view(ui, 1, "-")
            for _ in range(2):
                assert ui.ask("d2") == "unavailable"
                assert ui.ask("D2") == "data"
                view(ui, 1, "-")
                assert not network.writes and not network.activations and not network.disconnections
        del f.environment["A22X_UI_PROFILE_WINDOW"]
        restore()
        print("PASS an unusable peer blocks a direct activation")

        # Validate the raw reply before libnm can replace invalid values
        # by defaults. Include a changed default policy on an inactive family.
        second.settings["ipv6"]["method"] = "disabled"
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "Line 1")
            for key, value in [
                ("never-default", True), ("never-default", "false"),
                ("route-metric", 1050), ("dns-priority", "120"), ("method", 1),
            ]:
                saved = copy.deepcopy(second.settings)
                second.delay = True
                assert ui.ask("d2") == "selected"
                wait(lambda: second.pending)
                second.settings["ipv6"][key] = value
                second.release()
                view(ui, 2, "Line 1")
                assert not network.writes and not network.activations and not network.disconnections
                second.settings = saved
        restore()
        print("PASS fresh GetSettings rejects changed policy or wrong wire types on an inactive family")

        devices[0].state = 100
        network.activate(devices[0], bare)
        choose("an active profile which is bound to no SIM", "Line 1", "Line 2")
        devices[0].active = None
        devices[0].state = 30
        for active in network.actives:
            active.remove_from_connection()
        network.actives.clear()
        devices[1].state = 100
        network.activate(devices[1], first)
        reject("profile active on another device")
        devices[1].active = None
        devices[1].state = 30
        for active in network.actives:
            active.remove_from_connection()
        network.actives.clear()
        duplicate = make(1, 1040)
        reject("a hidden bound profile influencing the service")
        devices[0].extra.append(duplicate)
        choose("two equally eligible bound profiles", "Line 1", "Line 2")
        first.settings["connection"]["timestamp"] = T(100)
        duplicate.settings["connection"]["timestamp"] = T(100)
        choose("two bound profiles with the same last use", "Line 1", "Line 2")
        duplicate.settings["connection"]["timestamp"] = T(101)
        choose("two used profiles", "Line 1", "Line 2")
        # An older profile of the same SIM that is switched off must neither hide the
        # line nor keep the first priority: the choice demotes it, and no write
        # enables, disables or deletes anything.
        duplicate.settings["connection"]["autoconnect"] = False
        saved_duplicate = copy.deepcopy(duplicate.settings)
        saved_first = copy.deepcopy(first.settings)
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "Line 1")
            assert ui.ask("d2") == "selected"
            view(ui, 2, "Line 2")
            assert [n for n, *_ in network.writes] == [second.number, first.number, duplicate.number]
            updated = {n: settings for n, settings, *_ in network.writes}
            for family in ("ipv4", "ipv6"):
                assert int(updated[duplicate.number][family]["route-metric"]) == 1050
                assert int(updated[duplicate.number][family]["dns-priority"]) == 120
                assert int(updated[first.number][family]["route-metric"]) == 1050
            assert updated[duplicate.number]["connection"]["autoconnect"] == saved_duplicate["connection"]["autoconnect"]
            assert updated[duplicate.number]["connection"]["uuid"] == saved_duplicate["connection"]["uuid"]
            assert updated[first.number]["connection"]["autoconnect"] == saved_first["connection"]["autoconnect"]
            assert not network.activations and not network.disconnections
        print("PASS disabled older profile of the same SIM neither hides the line nor keeps the first priority")
        network.writes.clear()
        for p_ in (first, second, duplicate):
            p_.version += 1
        duplicate.settings = saved_duplicate
        first.settings = saved_first
        devices[0].extra.remove(duplicate)
        network.remove(duplicate)
        restore()

        # The last read is normally skipped for writes. Even this profile
        # can become stale while the promoted one is already prepared.
        for ip in ("ipv4", "ipv6"):
            first.settings[ip]["route-metric"] = second.settings[ip]["route-metric"]
            first.settings[ip]["dns-priority"] = 120
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "-")
            first.delay = True
            assert ui.ask("d2") == "selected"
            wait(lambda: first.pending)
            first.settings["connection"]["interface-name"] = "rebound0"
            first.release()
            view(ui, 2, "-")
            assert not network.writes
        restore()
        print("PASS stale last GetSettings of an already low profile aborts before promotion")

        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 2, "Line 1")
            second.delay = True
            assert ui.ask("d2") == "selected"
            wait(lambda: second.pending)
            duplicate = make(1, 1040)
            # The one which appears wins: it was used last.
            duplicate.settings["connection"]["timestamp"] = T(200)
            devices[0].extra.append(duplicate)
            devices[0].change_available(True)
            view(ui, 2, "Line 1")
            second.release()
            view(ui, 2, "Line 1")
            assert not network.writes
        devices[0].extra.remove(duplicate)
        network.remove(duplicate)
        restore()
        print("PASS another profile of a SIM appearing during preflight aborts before any write")
        # A single profile is not a choice between lines. Keep this
        # screen quiet even if that profile has an invalid default route.
        for device in devices:
            device.extra.clear()
        devices[1].change_available(False)
        for profile in reversed(network.profiles[1:]):
            network.remove(profile)
        assert network.profiles == [first]
        with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
            view(ui, 1, "Line 1")
            assert ui.ask("d1") == ui.ask("d2") == "unavailable"
            first.settings["ipv6"]["never-default"] = True
            publish(first)
            view(ui, 0, "-")
            assert ui.ask("d1") == ui.ask("d2") == "unavailable"
            assert not network.writes and not network.activations and not network.disconnections
        print("PASS single profile with two modems never offers a choice", flush=True)
        assert tuple(f.test("Stats")) == (0, 0)
        assert tuple(f.test("SmsCounts")) == (0, 0, 0)
        network.bus.close()

    with fixture(program=program, start=False) as f:
        f.command.append("--synthetic-subscriptions")
        f.start()
        exercise_bound_data(f)

    for known in (False, True):
        with fixture(program=program, start=False) as f:
            if known:
                f.command.append("--synthetic-subscriptions")
            f.start()
            exercise_startup(f, known)
    with fixture(program=program) as f:
        exercise_roaming(f)
    with fixture(program=program, start=False) as f:
        f.command.append("--synthetic-subscriptions")
        f.start()
        exercise_data(f)
    with fixture(program=program, start=False) as f:
        f.command.append("--synthetic-subscriptions")
        f.start()
        exercise_phone_profiles(f)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="patched GNOME Control Center source tree")
    parser.add_argument(
        "native", type=Path, help="native source tree providing tests/private_fixture.py"
    )
    parser.add_argument(
        "--program", type=Path, help="opt-in replay binary with synthetic subscriptions"
    )
    parser.add_argument("--line-schema", type=Path, help="directory with compiled MobileLines test schema")
    parser.add_argument("--editor-only", action="store_true", help="run only the SIM editor scenarios")
    parser.add_argument("--dual-family", action="store_true", help="expect the replay service to confirm data preference policy version 1")
    args = parser.parse_args()
    if args.editor_only and not args.line_schema:
        parser.error("--editor-only needs --line-schema")
    if args.line_schema and not (args.line_schema / "gschemas.compiled").is_file():
        parser.error("compiled test schema missing")
    if not __debug__:
        raise RuntimeError("Run without -O so test assertions remain active")
    with tempfile.TemporaryDirectory() as output:
        build = Path(output)
        compile_panel(args.source.resolve(), build, editor=bool(args.line_schema))
        exercise(build, args.native.resolve(), args.program.resolve() if args.program else None,
                 line_schema=args.line_schema.resolve() if args.line_schema else None, editor_only=args.editor_only,
                 dual_family=args.dual_family)


if __name__ == "__main__":
    main()
