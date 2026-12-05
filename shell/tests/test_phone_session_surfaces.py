#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Capture actual external-app OSK and banner at the compositor's native density."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

from gi.repository import Gio, GLib
from PIL import Image, ImageChops
from test_motion_wayland import process
from test_sway_session import VirtualPointer, wait_for


def descendants(pid):
    children = {}
    for item in Path("/proc").iterdir():
        if not item.name.isdigit():
            continue
        try:
            parent = int(next(line.split()[1] for line in (item/"status").read_text().splitlines()
                              if line.startswith("PPid:")))
            children.setdefault(parent, []).append(int(item.name))
        except (OSError, StopIteration, ValueError):
            continue
    todo, rows = [pid], []
    while todo:
        pid = todo.pop()
        todo.extend(children.get(pid, []))
        item = Path("/proc")/str(pid)
        try:
            command = (item/"cmdline").read_bytes().replace(b"\0", b" ").decode(errors="replace").strip()
            maps = (item/"maps").read_text(errors="replace")
        except OSError:
            continue
        libs = sorted({line.split()[-1] for line in maps.splitlines()
                       if any(name in line for name in ("libgtk-3", "libgtk-4", "libgdk-3", "libgtk-layer-shell"))})
        rows.append(dict(pid=pid, command=command, gtk=libs))
    return rows


def exercise(stage, out, scale, legacy):
    out.mkdir(parents=True, exist_ok=True)
    lib = stage/"lib/mainline-shell"
    with tempfile.TemporaryDirectory(prefix="ml04.", dir="/tmp") as name, ExitStack() as stack:
        root = Path(name)
        env = os.environ.copy()
        for key in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "SWAYSOCK", "AT_SPI_BUS_ADDRESS",
                    "DBUS_SESSION_BUS_ADDRESS", "PIPEWIRE_REMOTE", "PULSE_SERVER", "NO_AT_BRIDGE"):
            env.pop(key, None)
        for key in ("HOME", "XDG_RUNTIME_DIR", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME"):
            directory = root/key.lower()
            directory.mkdir(mode=0o700)
            env[key] = str(directory)
        env.update(MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_MOBILE_SCALE="2",
                   MAINLINE_SHELL_CANVAS_DENSITY=str(scale),
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={root}/no-system-bus", GIO_USE_VFS="local",
                   LANG="C.UTF-8", LC_ALL="C.UTF-8")
        config = Path(env["XDG_CONFIG_HOME"])/"mainline-shell"
        config.mkdir()
        (config/"settings.json").write_text(json.dumps(dict(theme="daylight", effects=2, language=0)))
        session = stack.enter_context(process([stage/"bin/mainline-shell-mobile", "--headless-test"],
                                              env, out/"session.log"))
        runtime = Path(env["XDG_RUNTIME_DIR"])
        display = wait_for(lambda: next((p for p in runtime.glob("ml-mobile.*/wayland-*") if p.is_socket()), None),
                           "private Wayland display", session)
        env.update(XDG_RUNTIME_DIR=str(display.parent), WAYLAND_DISPLAY=display.name)
        pidfile = display.parent/"mainline-shell/shell.pid"
        renderer = wait_for(lambda: int(pidfile.read_text()) if pidfile.exists() else None,
                            "renderer PID", session)
        renv = dict(item.split(b"=", 1) for item in Path(f"/proc/{renderer}/environ").read_bytes().split(b"\0")
                    if b"=" in item)
        env["DBUS_SESSION_BUS_ADDRESS"] = os.fsdecode(renv[b"DBUS_SESSION_BUS_ADDRESS"])
        endpoint = os.fsdecode(renv[b"MAINLINE_SHELL_NOTIFICATIONS_SOCKET"])
        mobile = os.fsdecode(renv[b"MAINLINE_SHELL_MOBILE_CONTROL"])
        def state():
            return json.loads(subprocess.check_output([lib/"mainline-desktop-control","state"], env=env, timeout=4))
        output = state()["outputs"][0]
        width,height = 360,640
        subprocess.run(["wlr-randr","--output",output["name"],"--custom-mode",
                        f"{round(width*scale)}x{round(height*scale)}@60Hz","--transform","normal","--scale",str(scale)],
                       env=env, check=True, timeout=5)
        wait_for(lambda: (head:=state()["outputs"][0])["scale"] == scale and
                 (head["rect"]["width"], head["rect"]["height"]) == (width,height),
                 "exact output scale and dimensions",session)
        def window():
            return next((w for w in state()["windows"] if w["app"]=="org.mainline.SurfaceFixture"), None)
        # Native Wayland terminal fixture, no GTK in the process audit.
        stack.enter_context(process(["foot","-a","org.mainline.SurfaceFixture","-T","Surface quality fixture",
                                     sys.executable,"-u","-c","import sys; print('External application\\nNative session surface test\\n0123456789 ABCDEFGHIJKLM'); sys.stdin.read()"],
                                    env,out/"foot.log"))
        wait_for(lambda: (w:=window()) and w["focused"] and w["rect"]["height"] < height,
                 "external app above the single bottom bar",session)
        time.sleep(.35)
        before = window()["rect"].copy()
        def capture(name):
            path = out/(name+".png")
            subprocess.run(["grim",path],env=env,check=True,timeout=4)
            with Image.open(path) as frame:
                assert frame.size == (round(width*scale),round(height*scale)), frame.size
                return frame.convert("RGB")
        capture("external-before")
        with socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM) as sender:
            sender.connect(mobile);sender.send(b"keyboard-toggle")
        wait_for(lambda: (w:=window()) and w["rect"]["height"] < before["height"]-60,
                 "keyboard reserves only its key area",session)
        time.sleep(.5)
        key_rect=window()["rect"].copy()
        osk=capture("external-osk")
        bus = Gio.DBusConnection.new_for_address_sync(env["DBUS_SESSION_BUS_ADDRESS"],
                   Gio.DBusConnectionFlags.AUTHENTICATION_CLIENT|Gio.DBusConnectionFlags.MESSAGE_BUS_CONNECTION,None,None)
        service="org.freedesktop.Notifications"; path="/org/freedesktop/Notifications"
        wait_for(lambda: Path(endpoint).is_socket(),"notification daemon",session)
        received=[]
        bus.signal_subscribe(None,service,"ActionInvoked",path,None,Gio.DBusSignalFlags.NONE,
                             lambda *_args: received.append(_args[-1].unpack()))
        args=GLib.Variant("(susssasa{sv}i)",("Surface fixture",0,"","A new notification",
                           "Readable text above an external application.",["open","Open fixture"],{},0))
        ident=bus.call_sync(service,path,service,"Notify",args,None,Gio.DBusCallFlags.NO_AUTO_START,4000,None).unpack()[0]
        def snapshot():
            with socket.socket(socket.AF_UNIX,socket.SOCK_SEQPACKET) as peer:
                peer.settimeout(4);peer.connect(endpoint);return json.loads(peer.recv(65536))
        wait_for(lambda: snapshot()["banner"]==ident,"banner published",session)
        def presented():
            frame=capture("external-banner-with-osk")
            diff=ImageChops.difference(osk,frame).crop((0,0,frame.width,round(210*scale)))
            return sum(max(pixel)>35 for pixel in diff.get_flattened_data())>1000*scale*scale
        wait_for(presented,"visible notification above external app",session)
        assert window()["rect"]==key_rect,"banner changed work area"
        rows=descendants(session.pid)
        (out/"processes.json").write_text(json.dumps(rows,indent=2))
        if not legacy:
            assert any("mainline-shell-keyboard" in row["command"] for row in rows),rows
            assert any("--banners" in row["command"] for row in rows),rows
            assert not any(row["gtk"] for row in rows),rows
            pointer=VirtualPointer(root,env);stack.callback(pointer.close)
            pointer.send(f"move {width//2} 173 {width} {height}")
            pointer.send("press");pointer.send("release")
            def invoked():
                while GLib.MainContext.default().iteration(False):pass
                return (ident,"open") in received
            wait_for(invoked,"banner action reaches external sender",session)
            wait_for(lambda: not snapshot()["banner"],"invoked banner closes",session)
        else:
            bus.call_sync(service,path,service,"CloseNotification",GLib.Variant("(u)",(ident,)),None,
                          Gio.DBusCallFlags.NO_AUTO_START,4000,None)
        with socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM) as sender:
            sender.connect(mobile);sender.send(b"keyboard-hide")
        wait_for(lambda: window()["rect"]==before,"same external app geometry after hide",session)
        receipt=dict(scale=scale,frame=[round(width*scale),round(height*scale)],before=before,
                     keyboard=key_rect,process_count=len(rows),gtk_processes=sum(bool(r["gtk"]) for r in rows),
                     native_banner_action=not legacy,legacy=legacy)
        (out/"receipt.json").write_text(json.dumps(receipt,indent=2)+"\n")
        print(json.dumps(receipt))


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage",type=Path,required=True)
    parser.add_argument("--results",type=Path,required=True)
    parser.add_argument("--scale",type=float,choices=(1.5,2.0),required=True)
    parser.add_argument("--legacy",action="store_true")
    args=parser.parse_args()
    exercise(args.stage.resolve(),args.results.resolve(),args.scale,args.legacy)
