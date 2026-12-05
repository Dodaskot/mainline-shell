#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Native session lock: isolated outputs and a compile-time-only PAM fixture."""
import argparse
import contextlib
import json
import os
from pathlib import Path
import select
import shutil
import signal
import socket
import subprocess
import tempfile
import time

from PIL import Image, ImageChops
from private_bus import start_private_test
from test_native_bindings import build_input
from test_sway_session import ROOT, wait_for

PAM_MODULE = r'''
#include <security/pam_modules.h>
#include <security/pam_ext.h>
#include <string.h>
PAM_EXTERN int pam_sm_authenticate(pam_handle_t *p, int flags, int argc, const char **argv){
    (void)flags;(void)argc;(void)argv;
    const char *secret=NULL;
    if(pam_info(p,"Fixture authentication message")!=PAM_SUCCESS)return PAM_AUTH_ERR;
    int rc=pam_get_authtok(p,PAM_AUTHTOK,&secret,"Fixture password:");
    return rc==PAM_SUCCESS&&secret&&!strcmp(secret,"1234")?PAM_SUCCESS:PAM_AUTH_ERR;
}
PAM_EXTERN int pam_sm_setcred(pam_handle_t *p,int f,int c,const char **v){(void)p;(void)f;(void)c;(void)v;return PAM_SUCCESS;}
PAM_EXTERN int pam_sm_acct_mgmt(pam_handle_t *p,int f,int c,const char **v){(void)p;(void)f;(void)c;(void)v;return PAM_SUCCESS;}
'''

@contextlib.contextmanager
def process(args, env, log, **kwargs):
    with log.open("wb") as stream:
        child = subprocess.Popen([str(x) for x in args], env=env, stdout=stream, stderr=stream, **kwargs)
        try:
            yield child
        finally:
            if child.poll() is None:
                child.terminate()
                try:
                    child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()

def compile_fixture(lib, fixture):
    fixture.mkdir()
    module = fixture / "fixture.c"
    module.write_text(PAM_MODULE)
    shared = fixture / "fixture.so"
    subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared", module, "-lpam", "-o", shared], check=True)
    (fixture / "mainline-shell").write_text(f"auth required {shared}\naccount required {shared}\n")
    subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-O2",
                    f'-DMAINLINE_PAM_TEST_CONFDIR="{fixture}"', ROOT / "ui/unlock_pam.c",
                    "-lpam", "-o", lib / "mainline-shell-unlock"], check=True)

def helper_test(lib, password):
    a, b = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    # The helper contract reserves fd 3; avoid relying on Python's internal fd allocation.
    with a, b:
        env = dict(os.environ)
        p = subprocess.Popen(["/bin/sh", "-c", 'exec 3<&"$1"; exec "$2"', "fixture", str(b.fileno()),
                              str(lib / "mainline-shell-unlock")],
                             pass_fds=(b.fileno(),), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=env)
        b.close()
        a.settimeout(4)
        messages = []
        while True:
            data = a.recv(1025)
            if not data:
                break
            messages.append(data[:1])
            if data[:1] == b"P":
                a.send(b"R" + password)
        rc = p.wait(timeout=4)
        return rc, messages

def exercise(out, binary, compositor):
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    env = dict(os.environ, DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system",
               WLR_HEADLESS_OUTPUTS="2", WLR_RENDERER="pixman", WLR_LIBINPUT_NO_DEVICES="1",
               MAINLINE_SHELL_GPU="0", MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_DESKTOP="1",
               MAINLINE_SHELL_SESSION_PROFILE="desktop", MAINLINE_SHELL_NESTED="1")
    env.pop("WAYLAND_DEBUG", None)
    with tempfile.TemporaryDirectory(prefix="mainline-lock-fixture-") as tmp:
        base = Path(tmp)
        lib = base / "lib"
        lib.mkdir()
        shutil.copy2(binary, lib / "mainline-shell")
        (lib / "materials").symlink_to(ROOT / "ui/materials")
        compile_fixture(lib, base / "pam")
        assert helper_test(lib, b"0000")[0] == 1
        assert helper_test(lib, b"1234")[0] == 0
        env["MAINLINE_SHELL_LIBDIR"] = str(lib)
        config = Path(env["XDG_CONFIG_HOME"]) / "mainline-shell"
        config.mkdir(parents=True, exist_ok=True)
        (config / "settings.json").write_text(json.dumps({"theme": "daylight", "effects": 0, "language": 0}))
        with process([compositor, "--headless-test"], env, out / "compositor.log") as server:
            env["WAYLAND_DISPLAY"] = wait_for(lambda: next((s.name for s in runtime.glob("wayland-*") if s.is_socket()), None), "private display", server)
            for name, mode, scale in (("HEADLESS-1","1200x900@60Hz","1.5"),("HEADLESS-2","1080x2408@60Hz","2")):
                subprocess.run(["wlr-randr","--output",name,"--custom-mode",mode,"--scale",scale], env=env, check=True, timeout=5)
            control = compositor.with_name("mainline-desktop-control")
            def can_focus():
                return subprocess.run([control,"focus-output","HEADLESS-1"], env=env, stdout=subprocess.DEVNULL,
                                      stderr=subprocess.DEVNULL, timeout=3).returncode == 0
            assert can_focus(), "unlocked session must accept desktop focus"
            def capture(name, output="HEADLESS-1"):
                target = out / (name+".png")
                subprocess.run(["grim","-o",output,target],env=env,check=True,timeout=5)
                return target
            keyboard = build_input(base)
            input_process = subprocess.Popen([keyboard], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                             text=True, env=env)
            assert input_process.stdout.readline().strip() == "ready"
            def keys(*codes):
                for code in codes:
                    for state in (1, 0):
                        input_process.stdin.write(f"k {code} {state}\n")
                        input_process.stdin.flush()
                        assert input_process.stdout.readline().strip() == "ok"
                    time.sleep(.08)
            before=capture("before-1.5")
            capture("before-2","HEADLESS-2")
            def start_lock(tag):
                read, write = os.pipe()
                log = (out / (tag+".log")).open("wb")
                p = subprocess.Popen([lib/"mainline-shell","--wayland","--lock"],env=dict(env,MAINLINE_LOCK_READY_FD=str(write)),
                                     pass_fds=(write,),stdout=log,stderr=log)
                log.close()
                os.close(write)
                try:
                    assert select.select([read],[],[],10)[0] and os.read(read,1)==b"L", "lock acknowledgement missing"
                finally:
                    os.close(read)
                return p
            locker=start_lock("lock")
            try:
                assert not can_focus()
                time.sleep(.8)
                cover=capture("cover-1.5")
                capture("cover-2","HEADLESS-2")
                with Image.open(before) as a, Image.open(cover) as b:
                    assert ImageChops.difference(a.convert("RGB"),b.convert("RGB")).getbbox()
                keys(28)
                time.sleep(.8)
                capture("prompt-1.5")
                capture("prompt-2","HEADLESS-2")
                keys(11,11,11,11,28)
                time.sleep(2)
                assert locker.poll() is None and not can_focus(), "wrong password unlocked the session"
                capture("denied-1.5")
                # Kill the child after the next PAM prompt. It must not unlock.
                children=wait_for(lambda: Path(f"/proc/{locker.pid}/task/{locker.pid}/children").read_text().split(), "PAM child", server)
                os.kill(int(children[0]),signal.SIGKILL)
                time.sleep(1.8)
                assert locker.poll() is None and not can_focus(), "helper death unlocked the session"
                # Crash the renderer itself; the compositor retains lock state.
                locker.kill();locker.wait(timeout=5)
                assert not can_focus(), "client death unlocked the session"
                capture("orphan-1.5")
                locker=start_lock("replacement")
                time.sleep(.5)
                keys(28)
                time.sleep(.8)
                keys(2,3,4,5)
                time.sleep(.5)
                capture("typed-1.5")
                keys(28)
                assert locker.wait(timeout=10)==0, "correct password did not unlock"
                wait_for(can_focus,"desktop focus restored after authentication",server)
                capture("unlocked-1.5")
                (out/"result.json").write_text(json.dumps({"wrong": "locked", "helper_crash": "locked", "client_crash": "locked",
                    "correct":"unlocked","outputs":["1.5x landscape","2x portrait"],"pam_fixture":"compile-time private configuration"},indent=2)+"\n")
            finally:
                if locker.poll() is None:
                    locker.kill();locker.wait(timeout=5)
                input_process.stdin.close()
                input_process.wait(timeout=5)
        # The idle timeout is internal to the compositor, not an external
        # daemon. Only the headless test option can shorten it to three seconds.
        env["MAINLINE_TEST_IDLE_SECONDS"] = "3"
        with process([compositor, "--headless-test"], env, out / "idle-compositor.log") as server:
            env["WAYLAND_DISPLAY"] = wait_for(lambda: next((s.name for s in runtime.glob("wayland-*") if s.is_socket()), None), "idle display", server)
            assert can_focus()
            wait_for(lambda: not can_focus(), "idle initiated session lock", server, timeout=9)
            time.sleep(2)
            def black():
                with Image.open(capture("idle-black")) as image:
                    return image.convert("RGB").getextrema() == ((0,0),(0,0),(0,0))
            assert black(), "idle did not blank the secure scene"
            inp = subprocess.Popen([keyboard],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,env=env)
            try:
                assert inp.stdout.readline().strip() == "ready"
                def key(code):
                    for state in (1,0):
                        inp.stdin.write(f"k {code} {state}\n")
                        inp.stdin.flush()
                        assert inp.stdout.readline().strip()=="ok"
                key(28)
                def visible():
                    with Image.open(capture("idle-wake")) as frame:
                        return frame.convert("RGB").getextrema() != ((0,0),(0,0),(0,0))
                wait_for(visible,"wake revealed lock cover",server)
                assert not can_focus(), "wake unlocked session"
                key(28);time.sleep(.8)
                for code in (2,3,4,5,28):key(code)
                wait_for(can_focus,"correct password after idle wake",server,timeout=7)
            finally:
                inp.stdin.close();inp.wait(timeout=5)
        result=json.loads((out/"result.json").read_text())
        result["idle"]="locked, black, wake still locked, correct PAM unlock"
        (out/"result.json").write_text(json.dumps(result,indent=2)+"\n")
    print("PASS private PAM success/failure, native two-output lock, helper and renderer crash fail closed")

if __name__ == "__main__":
    start_private_test()
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--artifacts",type=Path,required=True)
    parser.add_argument("--binary",type=Path,default=ROOT/"ui/mainline-shell")
    parser.add_argument("--compositor",type=Path,default=ROOT/"compositor/mainline-compositor")
    args=parser.parse_args()
    args.artifacts.mkdir(parents=True,exist_ok=True)
    exercise(args.artifacts.resolve(),args.binary.resolve(),args.compositor.resolve())
