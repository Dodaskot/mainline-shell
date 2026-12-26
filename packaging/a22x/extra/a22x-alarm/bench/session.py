#!/usr/bin/env python3
"""Stand-ins on the session bus: the shell's notifications, Clocks, the call state. Driven by lines on stdin, tells on stdout (JSON)."""
import json, sys, threading
import dbus, dbus.service, dbus.mainloop.glib
from gi.repository import GLib
dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
def say(**k): print(json.dumps(k), flush=True)
class Shell(dbus.service.Object):
    n = 0
    @dbus.service.method("org.freedesktop.Notifications", in_signature="susssasa{sv}i", out_signature="u")
    def Notify(self, app, old, icon, title, body, actions, hints, timeout):
        Shell.n = int(old) or Shell.n + 1
        say(what="notify", id=Shell.n, old=int(old), title=str(title), body=str(body), actions=[str(a) for a in actions], hints={str(k): (int(v) if isinstance(v, (dbus.Byte, dbus.Boolean)) else str(v)) for k, v in hints.items()}, timeout=int(timeout))
        return dbus.UInt32(Shell.n)
    @dbus.service.method("org.freedesktop.Notifications", in_signature="u")
    def CloseNotification(self, n): say(what="close", id=int(n)); self.NotificationClosed(n, 3)
    @dbus.service.signal("org.freedesktop.Notifications", signature="us")
    def ActionInvoked(self, n, key): pass
    @dbus.service.signal("org.freedesktop.Notifications", signature="uu")
    def NotificationClosed(self, n, why): pass
class Clocks(dbus.service.Object):
    @dbus.service.method("org.freedesktop.Application", in_signature="sava{sv}")
    def ActivateAction(self, name, args, data): say(what="clocks", action=str(name), id=str(args[0]))
class Audio(dbus.service.Object):
    mode = 0
    @dbus.service.method("org.freedesktop.DBus.Properties", in_signature="ss", out_signature="v")
    def Get(self, i, p): return dbus.UInt32(Audio.mode)
bus = dbus.SessionBus(); names = {}
objects = {"shell": (Shell, "org.freedesktop.Notifications", "/org/freedesktop/Notifications"), "clocks": (Clocks, "org.gnome.clocks", "/org/gnome/clocks"), "audio": (Audio, "org.mobian_project.CallAudio", "/org/mobian_project/CallAudio")}
made = {k: c(bus, p) for k, (c, _, p) in objects.items()}
def order(line):
    w = line.split()
    if w[0] == "own": names[w[1]] = dbus.service.BusName(objects[w[1]][1], bus)
    elif w[0] == "drop": bus.release_name(objects[w[1]][1]); names.pop(w[1], None)
    elif w[0] == "press": made["shell"].ActionInvoked(dbus.UInt32(Shell.n), w[1])
    elif w[0] == "sweep": made["shell"].NotificationClosed(dbus.UInt32(Shell.n), dbus.UInt32(2))
    elif w[0] == "call": Audio.mode = int(w[1])
    say(what="done", line=line.strip())
def read():
    for line in sys.stdin: GLib.idle_add(lambda l=line: order(l) and False)
    GLib.idle_add(loop.quit)
loop = GLib.MainLoop(); threading.Thread(target=read, daemon=True).start(); say(what="ready"); loop.run()
