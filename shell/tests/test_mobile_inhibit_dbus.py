#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Verify the actual logind Unix-FD call against an isolated D-Bus service."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from gi.repository import Gio, GLib
from private_bus import start_private_test

NAME = "org.freedesktop.login1"
OBJECT = "/org/freedesktop/login1"
INTERFACE = NAME+".Manager"
XML = f"""<node><interface name="{INTERFACE}"><method name="Inhibit">
<arg type="s" direction="in"/><arg type="s" direction="in"/>
<arg type="s" direction="in"/><arg type="s" direction="in"/>
<arg type="h" direction="out"/></method></interface></node>"""


def fixture(root):
    bus = Gio.bus_get_sync(Gio.BusType.SESSION)
    result = bus.call_sync("org.freedesktop.DBus","/org/freedesktop/DBus","org.freedesktop.DBus",
                           "RequestName",GLib.Variant("(su)",(NAME,4)),None,
                           Gio.DBusCallFlags.NONE,3000,None)
    assert result.unpack()==(1,)
    def method(_bus,_sender,_path,_interface,_name,params,invocation):
        (root/"arguments.json").write_text(json.dumps(params.unpack()))
        if (root/"deny").exists():
            invocation.return_dbus_error("org.freedesktop.DBus.Error.AccessDenied","fixture refused")
            return
        read,write=os.pipe()
        fds=Gio.UnixFDList.new()
        index=fds.append(write)
        os.close(write)
        invocation.return_value_with_unix_fd_list(GLib.Variant("(h)",(index,)),fds)
        def released(*_):
            assert os.read(read,1)==b""
            os.close(read)
            (root/"released").touch()
            return False
        GLib.io_add_watch(read,GLib.PRIORITY_DEFAULT,GLib.IO_HUP|GLib.IO_IN,released)
    node=Gio.DBusNodeInfo.new_for_xml(XML)
    bus.register_object(OBJECT,node.interfaces[0],method,None,None)
    (root/"ready").touch()
    GLib.MainLoop().run()


def wait_file(path, child):
    deadline=time.monotonic()+8
    while time.monotonic()<deadline:
        if path.exists():return
        assert child.poll() is None, (path,child.returncode)
        time.sleep(.025)
    raise AssertionError(f"timeout: {path}")


def run():
    with tempfile.TemporaryDirectory(prefix="ml-inhibit.") as name:
        root=Path(name)
        server=subprocess.Popen([sys.executable,"-B",__file__,"--fixture",str(root)])
        try:
            wait_file(root/"ready",server)
            env=dict(os.environ,DBUS_SYSTEM_BUS_ADDRESS=os.environ["DBUS_SESSION_BUS_ADDRESS"])
            helper=Path(__file__).resolve().parents[1]/"session/mobile_inhibit.py"
            script=("import os,sys,time; from pathlib import Path; p=Path(sys.argv[1]); "
                    "assert os.environ['MAINLINE_SHELL_MOBILE_POWER_BUTTON_LOCK']=='1'; "
                    "(p/'running').touch(); "
                    "exec('while not (p/\"finish\").exists(): time.sleep(.02)'); sys.exit(17)")
            cmd=[sys.executable,"-B",str(helper),sys.executable,"-c",script,str(root)]
            child=subprocess.Popen(cmd,env=env)
            try:
                wait_file(root/"running",child)
                args=json.loads((root/"arguments.json").read_text())
                assert args[0]=="handle-power-key" and args[1]=="Mainline Shell" and args[3]=="block",args
                assert not (root/"released").exists(),"inhibitor dropped while child is alive"
                (root/"finish").touch()
                assert child.wait(timeout=5)==17
                wait_file(root/"released",server)
            finally:
                if child.poll() is None:
                    child.terminate();child.wait(timeout=5)
            (root/"running").unlink()
            (root/"deny").touch()
            refused=subprocess.run(cmd,env=env,capture_output=True,timeout=5)
            assert refused.returncode==1 and not (root/"running").exists(),refused
        finally:
            server.terminate()
            server.wait(timeout=5)
    print("PASS actual private D-Bus Inhibit signature, Unix FD transfer, lifetime and denial")


if __name__=="__main__":
    if sys.argv[1:2]==["--fixture"]:
        fixture(Path(sys.argv[2]))
    else:
        start_private_test()
        run()
