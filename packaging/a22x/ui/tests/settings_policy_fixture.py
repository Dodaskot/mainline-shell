# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the actual panel on a second private bus with scripted policy replies."""
import contextlib
import copy
import select
import tempfile
import time

import dbus
from dbus import lowlevel as ll

from private_fixture import MM, MODEM, MROOT, OM, PROPS, TEST, fixture
from settings_nm_fixture import CON, T, Network

AUTHORITY = "org.a22x.ModemAuthority1"
METHOD = "GetDataPreferencePolicy"


class Owner:
    """Expose the synthetic MM snapshot, varying only the policy response."""

    def __init__(self, f, source):
        assert f.address != source.address
        assert f.environment["DBUS_SYSTEM_BUS_ADDRESS"] == f.address
        assert f.address.startswith("unix:path=/tmp/a22x-")
        self.bus = dbus.bus.BusConnection(f.address)
        self.source = source
        self.replies = []
        self.pending = []
        self.errors = []
        self.calls = 0
        self.filter = self.dispatch
        self.bus.add_message_filter(self.filter)

    def acquire(self):
        for name in (MM, TEST):
            assert self.bus.request_name(name, dbus.bus.NAME_FLAG_DO_NOT_QUEUE) == 1

    def release(self):
        for name in (MM, TEST):
            assert self.bus.release_name(name) == 1

    def finish(self):
        self.bus.remove_message_filter(self.filter)
        del self.filter
        self.bus.close()
        assert not self.pending and not self.replies
        assert not self.errors, self.errors

    def schedule(self, *replies):
        assert not self.errors and not self.replies and not self.pending
        self.replies.extend(replies)
        self.calls = 0

    def send(self, call, kind):
        if kind in ("missing", "denied"):
            code = "UnknownMethod" if kind == "missing" else "AccessDenied"
            reply = ll.ErrorMessage(call, "org.freedesktop.DBus.Error." + code, "Unavailable")
        else:
            reply = ll.MethodReturnMessage(call)
            if kind != "empty":
                signature, args = {
                    "yes": ("u", [1]),
                    "zero": ("u", [0]),
                    "future": ("u", [2]),
                    "maximum": ("u", [0xFFFFFFFF]),
                    "signed": ("i", [1]),
                    "string": ("s", ["1"]),
                    "variant": ("v", [dbus.UInt32(1)]),
                    "extra": ("uu", [1, 1]),
                }[kind]
                reply.append(*args, signature=signature)
        self.bus.send_message(reply)

    def late(self):
        self.send(self.pending.pop(0), "yes")

    def dispatch(self, bus, call):
        if call.get_type() != ll.MESSAGE_TYPE_METHOD_CALL:
            return ll.HANDLER_RESULT_NOT_YET_HANDLED
        iface, member = call.get_interface(), call.get_member()
        try:
            if (iface, member) == (AUTHORITY, METHOD):
                assert call.get_destination() == self.bus.get_unique_name()
                assert call.get_path() == MROOT and not call.get_auto_start()
                assert not call.get_signature() and not call.get_args_list()
                self.calls += 1
                kind = self.replies.pop(0)
                if kind == "hold":
                    self.pending.append(call)
                else:
                    self.send(call, kind)
            elif call.get_path() in ("/org/a22x/LineServices/1", "/org/a22x/LineServices/2"):
                # The one question of the call services entry. This owner does
                # not have the object, like every service before it.
                assert (iface, member) == (PROPS, "GetAll") and not call.get_auto_start()
                assert call.get_destination() == self.bus.get_unique_name()
                assert call.get_args_list() == ["org.a22x.LineServices1"]
                self.bus.send_message(ll.ErrorMessage(
                    call, "org.freedesktop.DBus.Error.UnknownObject", "Unavailable"))
            elif call.get_path() == "/org/a22x/MobileData":
                # The rules for the data of the other SIM: asked once for each
                # owner of the name, and not known to an older service.
                assert (iface, member) == (PROPS, "GetAll") and not call.get_auto_start()
                assert call.get_destination() == self.bus.get_unique_name()
                assert call.get_args_list() == ["org.a22x.MobileData1"]
                self.bus.send_message(ll.ErrorMessage(
                    call, "org.freedesktop.DBus.Error.UnknownObject", "Unavailable"))
            elif iface == AUTHORITY and member in ("GetLineStatus", "GetWifiCalling", "GetFlightMode"):
                # The state of the lines. This owner does not know the methods,
                # like every service before it, and the panel must stay quiet.
                assert call.get_destination() == self.bus.get_unique_name()
                assert call.get_path() == MROOT and not call.get_auto_start()
                assert not call.get_args_list()
                self.bus.send_message(ll.ErrorMessage(
                    call, "org.freedesktop.DBus.Error.UnknownMethod", "Unavailable"))
            else:
                # Read only the pre-existing synthetic snapshot on its isolated
                # bus. Never forward writes, service-control or arbitrary calls.
                assert (iface, member) in {
                    (OM, "GetManagedObjects"), (PROPS, "Get"), (PROPS, "GetAll"),
                    (AUTHORITY, "GetMobileLines"),
                }
                assert call.get_path() == MROOT or call.get_path().startswith(MROOT + "/")
                src = ll.MethodCallMessage(MM, call.get_path(), iface, member)
                src.set_auto_start(False)
                src.append(*call.get_args_list(), signature=str(call.get_signature()))
                try:
                    result = self.source.bus.send_message_with_reply_and_block(src, 3)
                except dbus.DBusException as error:
                    reply = ll.ErrorMessage(call, error.get_dbus_name(), "Unavailable")
                else:
                    reply = ll.MethodReturnMessage(call)
                    reply.append(*result.get_args_list(), signature=str(result.get_signature()))
                self.bus.send_message(reply)
        except Exception as error:
            self.errors.append((iface, member, type(error).__name__))
            self.bus.send_message(ll.ErrorMessage(call, "org.freedesktop.DBus.Error.Failed", "Test failed"))
        return ll.HANDLER_RESULT_HANDLED


def exercise_policy(program, client, wait):
    with fixture(program=program, start=False) as source, fixture(program=program, start=False) as f:
        source.command.append("--synthetic-subscriptions")
        source.start()
        source.line(1, 8, "home")
        source.line(2, 14, "roaming")
        objects = source.mm(MROOT, OM, "GetManagedObjects")
        network = Network(f)
        first, second = [network.add(slot) for slot in (1, 2)]
        for slot, profile in enumerate((first, second), 1):
            modem = next(path for path, obj in objects.items()
                         if MODEM in obj and obj[MODEM]["Model"] == f"Line {slot}")
            profile.settings["connection"]["autoconnect"] = True
            for key in ("ipv4", "ipv6"):
                profile.settings[key]["route-metric"] = type(profile.settings[key]["route-metric"])(
                    1040 if slot == 1 else 1050)
            network.device(modem, profile)
        second.settings.pop("ipv4")
        baseline = [copy.deepcopy(p.settings) for p in network.profiles]
        a, b = Owner(f, source), Owner(f, source)
        a.acquire()
        f.environment["A22X_UI_PROFILE_WINDOW"] = "1"

        def quiet():
            assert not a.errors and not b.errors, (a.errors, b.errors)
            assert not network.writes and not network.activations and not network.disconnections
            assert not any(method == "Update2" for method in network.requests)
            assert all(p.settings == s for p, s in zip(network.profiles, baseline, strict=True))

        def status(ui, result):
            wait(lambda: ui.ask("Y") == result)
            if result == "verified":
                row = ui.snap()
                assert row.startswith("state 2 2 device-settings 1:Line 1|"), row.partition("|")[0]
            else:
                row = ui.snap()
                assert row.startswith("state 2 1 device-settings 0:Line 1|"), row.partition("|")[0]
                assert ui.ask("d1") == ui.ask("d2") == "unavailable"

        @contextlib.contextmanager
        def panel(*replies):
            a.schedule(*replies)
            with tempfile.TemporaryDirectory() as home, client(f, home) as ui:
                yield ui
            assert not a.errors and not b.errors, (a.errors, b.errors)
            assert a.calls == len(replies) and not a.replies

        # No navigation window may retain the panel in these lifecycle tests.
        window = f.environment.pop("A22X_UI_PROFILE_WINDOW")
        try:
            f.environment["A22X_UI_CLOSE_BEFORE_POLICY"] = "1"
            with panel() as ui:
                wait(lambda: ui.ask("Z") == "released")
            del f.environment["A22X_UI_CLOSE_BEFORE_POLICY"]
            quiet()
            print("PASS policy startup panel gone before dispatch sends no request", flush=True)

            with panel("hold") as ui:
                wait(lambda: a.pending)
                assert ui.ask("Y") == "waiting"
                assert ui.ask("X") == "disposed"
                a.late()
                wait(lambda: ui.ask("Z") == "released")
            quiet()
            print("PASS policy startup disposal drains pending read and ignores late success", flush=True)

            # The original deadline applies to negotiation. Keep delivering
            # normal-priority events for six more seconds after it succeeds.
            f.environment["A22X_UI_BUSY_POLICY"] = "1"
            for reply, expected in (("yes", "verified"), ("missing", "legacy")):
                with panel(reply) as ui:
                    start = time.monotonic()
                    try:
                        wait(lambda: ui.ask("Y") == expected)
                    except TimeoutError:
                        print("FAIL policy startup", ui.ask("Y"), "calls", a.calls, ui.ask("B"), flush=True)
                        raise
                    assert time.monotonic() - start < 5
                    assert a.calls == 1
                    end = time.monotonic() + 6
                    ticks = 0
                    while time.monotonic() < end:
                        select.select([], [], [], 0.04)
                        kind, count = ui.ask("B").split()
                        assert kind == "ticks" and int(count) > ticks
                        ticks = int(count)
                        assert ui.ask("Y") == expected
                        quiet()
                    assert ticks >= 32
                quiet()
                print("PASS policy startup under sustained normal-priority events", expected, flush=True)
            del f.environment["A22X_UI_BUSY_POLICY"]
        finally:
            f.environment["A22X_UI_PROFILE_WINDOW"] = window

        with panel("hold") as ui:
            wait(lambda: a.pending)
            status(ui, "waiting")
            status(ui, "legacy")
            a.late()
            status(ui, "legacy")
        quiet()
        print("PASS runtime policy timeout and late success stay read-only", flush=True)

        with panel("hold") as ui:
            wait(lambda: a.pending)
            assert ui.ask("Y") == "waiting"
        a.late()
        quiet()
        print("PASS runtime policy panel disposal while awaiting approval", flush=True)

        with panel("hold", "yes") as ui:
            wait(lambda: a.pending)
            assert ui.ask("Y") == "waiting"
            b.schedule("missing")
            a.release()
            b.acquire()
            wait(lambda: b.calls == 1)
            status(ui, "legacy")
            a.late()
            status(ui, "legacy")
            b.release()
            a.acquire()
            wait(lambda: a.calls == 2)
            status(ui, "verified")
        quiet()
        print("PASS runtime policy late old-owner reply ignored and reacquisition renegotiated", flush=True)

        with panel("yes", "denied") as ui:
            status(ui, "verified")
            assert ui.ask("d2") == "selected"
            status(ui, "legacy")
        quiet()
        print("PASS runtime policy revoked before promotion prevents all writes", flush=True)

        with panel("yes", "hold") as ui:
            status(ui, "verified")
            assert ui.ask("d2") == "selected"
            wait(lambda: a.pending)
            second.version += 1
            second.PropertiesChanged(CON, {"VersionId": T(second.version)}, [])
            second.Updated()
            status(ui, "verified")
            a.late()
            status(ui, "verified")
        quiet()
        print("PASS runtime policy reply cannot authorize an obsolete NM profile revision", flush=True)

        with panel("yes", "hold", "yes") as ui:
            status(ui, "verified")
            assert ui.ask("d2") == "selected"
            wait(lambda: a.pending)
            b.schedule("yes")
            a.release()
            b.acquire()
            wait(lambda: b.calls == 1)
            status(ui, "verified")
            a.late()
            status(ui, "verified")
            b.release()
            a.acquire()
            wait(lambda: a.calls == 3)
            status(ui, "verified")
        quiet()
        print("PASS runtime policy new valid owner cannot resume the previous owner's change", flush=True)

        second.settings["connection"]["autoconnect"] = False
        with panel("yes", "zero") as ui:
            status(ui, "verified")
            assert ui.ask("d2") == "selected"
            status(ui, "legacy")
        second.settings["connection"]["autoconnect"] = True
        quiet()
        print("PASS runtime policy rechecked before a line which is off is turned on", flush=True)

        for reply in ("missing", "denied", "empty", "zero", "future", "maximum",
                      "signed", "string", "variant", "extra"):
            with panel(reply) as ui:
                status(ui, "legacy")
            quiet()
            print("PASS runtime policy rejected", reply, "without writes", flush=True)

        with panel("yes", "yes", "future") as ui:
            status(ui, "verified")
            assert ui.ask("d2") == "selected"
            status(ui, "legacy")
        assert [n for n, *_ in network.writes] == [second.number]
        assert network.requests.count("Update2") == 1
        assert not network.activations and not network.disconnections
        assert first.settings == baseline[0]
        expected = copy.deepcopy(baseline[1])
        expected["ipv6"].update({"route-metric": 1040, "dns-priority": 115})
        assert second.settings == expected
        print("PASS runtime policy loss after promotion blocks demotion, retry and compensation", flush=True)
        a.release()
        a.finish()
        b.finish()
        network.bus.close()
        assert tuple(source.test("Stats")) == (0, 0)
        assert tuple(source.test("SmsCounts")) == (0, 0, 0)
