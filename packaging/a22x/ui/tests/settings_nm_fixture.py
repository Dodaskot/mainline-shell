# SPDX-License-Identifier: GPL-3.0-or-later
"""Private, in-memory NetworkManager profile fixture for Settings. Never creates a real device."""

import copy
import uuid

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop

NM = "org.freedesktop.NetworkManager"
NROOT = "/org/freedesktop/NetworkManager"
SET = NM + ".Settings"
CON = SET + ".Connection"
OM = "org.freedesktop.DBus.ObjectManager"
PROPS = "org.freedesktop.DBus.Properties"
P = dbus.ObjectPath
U = dbus.UInt32
T = dbus.UInt64
B = dbus.Boolean
S = dbus.String


def paths(*entries):
    return dbus.Array([P(p) for p in entries], signature="o")


class Profile(dbus.service.Object):
    def __init__(self, parent, slot, number, *, sim=None, unique=True):
        self.parent = parent
        self.slot = slot
        self.number = number
        self.version = 1
        self.pending = None
        self.delay = False
        self.failure = False
        self.path = NROOT + "/Settings/" + str(number)
        self.settings = {
            "connection": {
                "type": "gsm",
                "uuid": str(uuid.uuid4()),
                "id": "Synthetic profile " + str(number),
                "autoconnect": B(False),
            },
            "gsm": {"home-only": B(True), "apn": "synthetic.invalid"},
            "ipv4": {"method": "auto", "route-metric": dbus.Int64(1040)},
            "ipv6": {"method": "auto", "route-metric": dbus.Int64(1040)},
        }
        if unique:
            self.settings["gsm"]["device-id"] = "fixture-line-" + str(slot)
        if sim:
            self.settings["gsm"]["sim-id"] = sim
        self.original = copy.deepcopy(self.settings)
        super().__init__(parent.name, self.path)

    def props(self):
        return {
            CON: {"Unsaved": B(False), "Flags": U(0), "Filename": "", "VersionId": T(self.version)}
        }

    @dbus.service.method(
        CON, in_signature="", out_signature="a{sa{sv}}", async_callbacks=("ok", "error")
    )
    def GetSettings(self, ok, error):
        if self.delay:
            self.delay = False
            self.pending = ok
            return
        ok(self.settings)

    def release(self):
        assert self.pending
        ok = self.pending
        self.pending = None
        ok(self.settings)

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, interface, updated, invalidated):
        pass

    @dbus.service.signal(CON, signature="")
    def Updated(self):
        pass

    @dbus.service.method(CON, in_signature="a{sa{sv}}ua{sv}", out_signature="a{sv}")
    def Update2(self, settings, flags, args):
        self.parent.writes.append((self.number, settings, flags, args))
        if self.failure or int(args.get("version-id", 0)) != self.version:
            raise dbus.exceptions.DBusException(
                "Synthetic version mismatch", name=CON + ".VersionMismatch"
            )
        self.settings = settings
        self.version += 1
        self.PropertiesChanged(CON, {"VersionId": T(self.version)}, [])
        self.Updated()
        return {}


class Device(dbus.service.Object):
    def __init__(self, parent, number, udi, profile):
        self.parent = parent
        self.number = number
        self.udi = udi
        self.state = 30
        self.available = True
        self.profile = profile
        # Further profiles bound to the same SIM, such as a provider wizard one
        self.extra = []
        self.path = NROOT + "/Devices/" + str(number)
        super().__init__(parent.name, self.path)

    def props(self):
        return {
            NM + ".Device": {
                "Udi": S(self.udi),
                "DeviceType": U(8),
                "Interface": S("fake" + str(self.number)),
                "State": U(self.state),
                "StateReason": dbus.Struct((U(self.state), U(0)), signature="uu"),
                "Managed": B(True),
                "Real": B(True),
                "AvailableConnections": (
                    paths(self.profile.path, *[p.path for p in self.extra])
                    if self.available
                    else paths()
                ),
                "ActiveConnection": P("/"),
                "Driver": "fixture",
                "Capabilities": U(1),
            },
            NM + ".Device.Modem": {
                "ModemCapabilities": U(8),
                "CurrentCapabilities": U(8),
                "DeviceId": S("fixture-" + str(self.number)),
                "OperatorCode": "",
                "Apn": "",
            },
        }

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, interface, updated, invalidated):
        pass

    def change_available(self, value):
        self.available = value
        iface = NM + ".Device"
        self.PropertiesChanged(
            iface, {"AvailableConnections": self.props()[iface]["AvailableConnections"]}, []
        )

    def change_state(self, value):
        self.state = value
        iface = NM + ".Device"
        values = self.props()[iface]
        self.PropertiesChanged(iface, {k: values[k] for k in ("State", "StateReason")}, [])

    @dbus.service.method(NM + ".Device", in_signature="", out_signature="")
    def Disconnect(self):
        self.parent.disconnections.append(self.number)


class Manager(dbus.service.Object):
    def __init__(self, parent):
        self.parent = parent
        super().__init__(parent.name, NROOT)

    def props(self):
        return {
            NM: {
                "Version": "1.58.1",
                "State": U(20),
                "NetworkingEnabled": B(True),
                "WwanEnabled": B(True),
                "WwanHardwareEnabled": B(True),
                "Devices": paths(*(d.path for d in self.parent.devices)),
                "AllDevices": paths(*(d.path for d in self.parent.devices)),
                "ActiveConnections": paths(),
                "PrimaryConnection": P("/"),
                "PrimaryConnectionType": "",
                "ActivatingConnection": P("/"),
                "Connectivity": U(1),
            }
        }

    @dbus.service.method(NM, in_signature="", out_signature="a{ss}")
    def GetPermissions(self):
        return {}

    @dbus.service.method(NM, in_signature="ooo", out_signature="o")
    def ActivateConnection(self, connection, device, specific):
        self.parent.activations.append((connection, device, specific))
        raise dbus.exceptions.DBusException("No real network", name=NM + ".NotAuthorized")


class Settings(dbus.service.Object):
    def __init__(self, parent):
        self.parent = parent
        super().__init__(parent.name, NROOT + "/Settings")

    def props(self):
        return {
            SET: {
                "Connections": paths(*(p.path for p in self.parent.profiles)),
                "CanModify": B(True),
                "Hostname": "",
            }
        }

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, interface, updated, invalidated):
        pass


class Network(dbus.service.Object):
    def __init__(self, f):
        if f.environment["DBUS_SYSTEM_BUS_ADDRESS"] != f.address or not f.address.startswith(
            "unix:path=/tmp/a22x-v5-bus-"
        ):
            raise RuntimeError("private bus only")
        self.bus = dbus.bus.BusConnection(f.address, mainloop=DBusGMainLoop())
        self.name = dbus.service.BusName(NM, bus=self.bus, do_not_queue=True)
        self.requests = []
        self.bus.add_message_filter(self.observe)
        self.writes = []
        self.activations = []
        self.disconnections = []
        self.devices = []
        self.profiles = []
        super().__init__(self.name, "/org/freedesktop")
        self.manager = Manager(self)
        self.settings = Settings(self)

    def observe(self, _bus, message):
        if message.get_type() == dbus.lowlevel.MESSAGE_TYPE_METHOD_CALL:
            self.requests.append(message.get_member())
        return dbus.lowlevel.HANDLER_RESULT_NOT_YET_HANDLED

    @dbus.service.method(OM, in_signature="", out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return {
            NROOT: self.manager.props(),
            NROOT + "/Settings": self.settings.props(),
            **{p.path: p.props() for p in self.profiles},
            **{d.path: d.props() for d in self.devices},
        }

    @dbus.service.signal(OM, signature="oa{sa{sv}}")
    def InterfacesAdded(self, path, interfaces):
        pass

    @dbus.service.signal(OM, signature="oas")
    def InterfacesRemoved(self, path, interfaces):
        pass

    def device(self, udi, profile):
        device = Device(self, len(self.devices) + 1, udi, profile)
        self.devices.append(device)
        return device

    def add(self, slot, **kwargs):
        p = Profile(self, slot, len(self.profiles) + 1, **kwargs)
        self.profiles.append(p)
        self.InterfacesAdded(p.path, p.props())
        self.settings.PropertiesChanged(SET, self.settings.props()[SET], [])
        return p

    def remove(self, p):
        self.profiles.remove(p)
        self.InterfacesRemoved(p.path, [CON])
        self.settings.PropertiesChanged(SET, self.settings.props()[SET], [])
        p.remove_from_connection()
