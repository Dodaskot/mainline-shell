#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Freedesktop notification service for the dedicated Mainline Shell session."""
import json
import os
from pathlib import Path
import signal
import socket
import stat
import subprocess
import sys
import time

from gi.repository import Gio, GLib
from common import atomic_json, private_directory, runtime_directory

NAME = 'org.freedesktop.Notifications'
PATH = '/org/freedesktop/Notifications'
LIMIT = 64
PAGE = 4
XML = '''<node><interface name="org.freedesktop.Notifications">
<method name="GetCapabilities"><arg type="as" direction="out"/></method>
<method name="GetServerInformation"><arg type="s" direction="out"/><arg type="s" direction="out"/>
<arg type="s" direction="out"/><arg type="s" direction="out"/></method>
<method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/>
<arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="as" direction="in"/>
<arg type="a{sv}" direction="in"/><arg type="i" direction="in"/><arg type="u" direction="out"/></method>
<method name="CloseNotification"><arg type="u" direction="in"/></method>
<signal name="NotificationClosed"><arg type="u"/><arg type="u"/></signal>
<signal name="ActionInvoked"><arg type="u"/><arg type="s"/></signal>
</interface></node>'''


class NativeNoticeSurface:
    """One renderer process and a private, revision-bound action channel."""

    def __init__(self):
        self.identifier = self.child = self.peer = None
        self.watch = 0

    def hide(self, identifier=None):
        if identifier is not None and identifier != self.identifier:
            return
        if self.watch:
            GLib.source_remove(self.watch)
            self.watch = 0
        if self.peer:
            self.peer.close()
            self.peer = None
        if self.child:
            try:
                self.child.terminate()
                self.child.wait(timeout=0.25)
            except subprocess.TimeoutExpired:
                self.child.kill()
                self.child.wait()
            self.child = None
        self.identifier = None

    def show(self, row, dismiss, invoke):
        self.hide()
        if not (os.environ.get('WAYLAND_DISPLAY') or os.environ.get('WAYLAND_SOCKET')):
            return
        renderer = Path(os.environ.get('MAINLINE_SHELL_LIBDIR', '/usr/lib/mainline-shell')) / 'mainline-shell'
        try:
            peer, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
            with child:
                peer.sendall(json.dumps(row, ensure_ascii=False).encode())
                process = subprocess.Popen([str(renderer), '--banners', str(child.fileno())],
                                           pass_fds=(child.fileno(),))
        except OSError as error:
            if 'peer' in locals():
                peer.close()
            print('Notification surface:', error, file=sys.stderr)
            return
        self.peer, self.child, self.identifier = peer, process, row['id']
        peer.setblocking(False)

        def received(_fd, _condition):
            try:
                packet = peer.recv(64)
            except BlockingIOError:
                return True
            except OSError:
                packet = b''
            if not packet:
                self.watch = 0
                self.hide()
                return False
            if packet == b'dismiss':
                dismiss(row['id'], 2)
            elif packet == b'action' and row.get('actions'):
                invoke(row['id'], row['actions'][0][0])
            return self.peer is peer

        self.watch = GLib.io_add_watch(peer.fileno(), GLib.PRIORITY_DEFAULT,
                                       GLib.IO_IN | GLib.IO_HUP | GLib.IO_ERR, received)


class Notifications:
    def __init__(self, bus, state, banner):
        self.bus, self.state, self.banner = bus, state, banner
        self.rows, self.active, self.clients, self.watches = [], {}, {}, {}
        self.dnd = False
        self.last_id = 0
        self.revision = 0
        try:
            stored = json.loads(state.read_text())
            self.dnd = bool(stored['dnd'])
            self.last_id = int(stored['last_id']) & 0xffffffff
            for row in stored['history'][:LIMIT]:
                if (isinstance(row.get('id'), int) and row['id'] > 0 and
                    all(isinstance(row.get(k), str) for k in ('app','summary','body','time'))):
                    self.rows.append({k: row[k] for k in ('id','app','summary','body','time')})
        except (OSError, ValueError, TypeError, KeyError, AttributeError):
            pass

    def signal(self, destination, name, signature, *values):
        self.bus.emit_signal(destination, PATH, NAME, name, GLib.Variant(signature, values))

    def publish(self):
        try:
            history = [{k: row[k] for k in ('id','app','summary','body','time')}
                       for row in self.rows if not row.get('transient')]
            atomic_json(self.state, dict(dnd=self.dnd, last_id=self.last_id, history=history))
        except OSError as error:
            print('Notification history:', error, file=sys.stderr)
        for client in list(self.clients):
            self.send(client)

    def deactivate(self, identifier, reason):
        live = self.active.pop(identifier, None)
        if live is None:
            return
        if live['timer']:
            GLib.source_remove(live['timer'])
        self.banner.hide(identifier)
        self.signal(live['sender'], 'NotificationClosed', '(uu)', identifier, reason)

    def close(self, identifier, reason):
        self.deactivate(identifier, reason)
        for row in self.rows[:]:
            if row['id'] == identifier:
                row.pop('actions', None)
                if row.get('transient') or reason == 3:
                    self.rows.remove(row)
        self.publish()

    def expired(self, identifier):
        self.active[identifier]['timer'] = 0
        self.close(identifier, 1)
        return False

    def invoke(self, identifier, key):
        row = next((r for r in self.rows if r['id'] == identifier), None)
        if row and identifier in self.active and key in dict(row.get('actions', [])):
            self.signal(self.active[identifier]['sender'], 'ActionInvoked', '(us)', identifier, key)
            if not self.active[identifier]['resident']:
                self.close(identifier, 2)

    def notify(self, params, sender):
        app, replace, summary, body, raw_actions, hints, timeout = params
        if replace:
            identifier = replace
            timer = self.active.get(identifier, {}).get('timer')
            if timer:
                GLib.source_remove(timer)
            self.rows = [row for row in self.rows if row['id'] != identifier]
        else:
            ids = {row['id'] for row in self.rows}
            self.last_id = self.last_id % 0xffffffff + 1
            while self.last_id in ids:
                self.last_id = self.last_id % 0xffffffff + 1
            identifier = self.last_id
        actions = [[key, label[:64]] for key, label in zip(raw_actions[:12:2], raw_actions[1:12:2])
                   if key and len(key) <= 128]
        self.revision += 1
        row = dict(id=identifier, revision=self.revision, app=(app or 'Application')[:96], summary=summary[:192],
                   body=body[:768], actions=actions, time=time.strftime('%x %H:%M'),
                   transient=bool(hints.get('transient', False)))
        self.rows.insert(0, row)
        if len(self.rows) > LIMIT:
            self.deactivate(self.rows.pop()['id'], 4)
        if timeout < 0:
            timeout = 0 if hints.get('urgency') == 2 else 6000
        timer = GLib.timeout_add(timeout, self.expired, identifier) if timeout else 0
        self.active[identifier] = dict(timer=timer, sender=sender, resident=bool(hints.get('resident')))
        if not self.dnd:
            self.banner.show(row, self.close, self.invoke)
        self.publish()
        return identifier

    def method(self, bus, sender, path, interface, method, params, invocation):
        if method == 'GetCapabilities':
            result = GLib.Variant('(as)', (['actions', 'body'],))
        elif method == 'GetServerInformation':
            result = GLib.Variant('(ssss)', ('Mainline Shell', 'Dodaskot', '0.1', '1.2'))
        elif method == 'Notify':
            # Avoid materializing image-data hints into Python byte lists.
            hints = {}
            hint_dict = params.get_child_value(6)
            for key, typ in (('urgency','y'), ('transient','b'), ('resident','b')):
                value = hint_dict.lookup_value(key, GLib.VariantType(typ))
                if value is not None:
                    hints[key] = value.unpack()
            action_list = params.get_child_value(5)
            actions = [action_list.get_child_value(i).get_string() for i in range(min(12, action_list.n_children()))]
            app, replace, summary, body, timeout = (params.get_child_value(i).unpack() for i in (0,1,3,4,7))
            result = GLib.Variant('(u)', (self.notify((app, replace, summary, body, actions, hints, timeout), sender),))
        elif method == 'CloseNotification':
            identifier, = params.unpack()
            if identifier not in self.active:
                invocation.return_dbus_error('org.freedesktop.DBus.Error.InvalidArgs', 'Unknown active notification')
                return
            self.close(identifier, 3)
            result = GLib.Variant('()', ())
        invocation.return_value(result)

    def send(self, client):
        page = min(self.clients[client], max(0, (len(self.rows)-1)//PAGE))
        self.clients[client] = page
        end = (page + 1) * PAGE
        state = dict(dnd=self.dnd, page=page, total=len(self.rows), banner=self.banner.identifier,
                     older=end < len(self.rows), rows=self.rows[page * PAGE:end])
        try:
            client.send(json.dumps(state, ensure_ascii=False).encode())
        except OSError:
            self.drop(client)

    def drop(self, client):
        self.clients.pop(client, None)
        watch = self.watches.pop(client, None)
        if watch:
            GLib.source_remove(watch)
        client.close()
        return False

    def read(self, client):
        try:
            command = client.recv(128).decode('ascii').split()
            if not command:
                return self.drop(client)
            if len(command) == 2 and command[0] == 'page' and command[1].isdigit():
                self.clients[client] = min(int(command[1]), LIMIT)
                self.send(client)
            elif command in (['dnd','0'], ['dnd','1']):
                self.dnd = command[1] == '1'
                if self.dnd:
                    self.banner.hide()
                self.publish()
            elif command == ['clear']:
                for row in self.rows:
                    self.deactivate(row['id'], 2)
                self.rows.clear()
                self.publish()
            elif len(command) == 4 and command[0] == 'action' and all(v.isdigit() for v in command[1:]):
                identifier, index, revision = map(int, command[1:])
                row = next((r for r in self.rows if r['id'] == identifier and r.get('revision') == revision), None)
                if row and index < len(row.get('actions', [])):
                    self.invoke(identifier, row['actions'][index][0])
            elif len(command) == 2 and command[0]=='remove' and command[1].isdigit():
                identifier = int(command[1])
                self.deactivate(identifier, 2)
                self.rows = [r for r in self.rows if r['id'] != identifier]
                self.publish()
            else:
                return self.drop(client)
        except (OSError, UnicodeError):
            return self.drop(client)
        return client in self.clients

    def accept(self, listener):
        client, _ = listener.accept()
        client.setblocking(False)
        self.clients[client] = 0
        self.watches[client] = GLib.io_add_watch(client.fileno(), GLib.PRIORITY_DEFAULT,
                                                 GLib.IO_IN | GLib.IO_HUP, lambda *_: self.read(client))
        self.send(client)
        return True


def main():
    if os.environ.get('MAINLINE_SHELL_SESSION') != '1':
        raise SystemExit('Notifications require a dedicated Mainline Shell session')
    runtime = runtime_directory()
    endpoint = Path(os.environ['MAINLINE_SHELL_NOTIFICATIONS_SOCKET'])
    if endpoint.parent != runtime:
        raise SystemExit('Expected a private session notification socket')
    state_root = (Path(os.environ.get('XDG_STATE_HOME') or Path.home()/'.local/state')/'mainline-shell')
    nested = os.environ.get('MAINLINE_SHELL_NESTED') == '1'
    state = endpoint.with_suffix('.json') if nested else private_directory(state_root)/'notifications.json'
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    result = bus.call_sync('org.freedesktop.DBus', '/org/freedesktop/DBus', 'org.freedesktop.DBus',
                           'RequestName', GLib.Variant('(su)', (NAME, 4)), None, Gio.DBusCallFlags.NONE, 3000, None)
    if result.unpack() != (1,):
        raise SystemExit('Another notification provider owns this session bus')
    service = Notifications(bus, state, NativeNoticeSurface())
    info = Gio.DBusNodeInfo.new_for_xml(XML)
    bus.register_object(PATH, info.interfaces[0], service.method, None, None)
    loop = GLib.MainLoop()
    try:
        from gi.repository import GLibUnix
        install_signal = GLibUnix.signal_add
    except (ImportError, AttributeError):  # Older GLib exposes these functions in GLib itself.
        install_signal = GLib.unix_signal_add
    for sig in (signal.SIGTERM, signal.SIGINT):
        install_signal(GLib.PRIORITY_DEFAULT, sig, lambda *_: (loop.quit(), False)[1])
    with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as listener:
        # A previous renderer session can leave a stale socket after an
        # unclean logout and PID reuse. Never remove an active endpoint.
        if endpoint.exists():
            st = endpoint.lstat()
            if not stat.S_ISSOCK(st.st_mode) or st.st_uid != os.getuid():
                raise SystemExit('Unexpected notification socket path')
            with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as probe:
                try:
                    probe.connect(str(endpoint))
                except ConnectionRefusedError:
                    endpoint.unlink()
                else:
                    raise SystemExit('The session notification socket is already active')
        listener.bind(str(endpoint))
        listener.listen(4)
        GLib.io_add_watch(listener.fileno(), GLib.PRIORITY_DEFAULT, GLib.IO_IN, lambda *_: service.accept(listener))
        try:
            loop.run()
        finally:
            service.banner.hide()
            endpoint.unlink(missing_ok=True)
            if nested:
                state.unlink(missing_ok=True)


if __name__ == '__main__':
    main()
