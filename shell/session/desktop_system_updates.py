#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Refresh the shared Home update count using the native distro backend."""

from dataclasses import dataclass
import fcntl
import json
import os
from pathlib import Path
import platform
import re
import shlex
import subprocess
import sys
import tempfile
import threading
import time


@dataclass(frozen=True)
class Backend:
    kind: str
    tool: str
    checker: str = ""


def executable(name):
    path = Path("/usr/bin") / name
    return str(path) if path.is_file() and os.access(path, os.X_OK) else ""


def packagekit():
    import gi
    gi.require_version("PackageKitGlib", "1.0")
    from gi.repository import Gio, GLib, PackageKitGlib
    return Gio, GLib, PackageKitGlib


def backend():
    try:
        release = platform.freedesktop_os_release()
    except OSError:
        release = {}
    family = {release.get("ID", ""), *release.get("ID_LIKE", "").split()}
    if family & {"arch", "archarm", "manjaro", "archlinuxarm"} and (tool := executable("pacman")):
        return Backend("pacman", tool, executable("checkupdates"))
    if family & {"debian", "ubuntu", "mobian"} and (tool := executable("apt-get")):
        return Backend("APT", tool)
    if family & {"fedora", "rhel", "centos"} and (tool := executable("dnf5") or executable("dnf")):
        return Backend("DNF", tool)
    if tool := executable("pkcon"):
        try:
            packagekit()
        except (ImportError, ValueError):
            return None
        return Backend("PackageKit", tool)
    return None


def query(argv, codes=(0,), extra_env=None):
    env = dict(os.environ, LC_ALL="C", LANG="C", LANGUAGE="C")
    if extra_env:
        env.update(extra_env)
    completed = subprocess.run(argv, env=env, stdin=subprocess.DEVNULL, capture_output=True,
                               text=True, errors="replace", timeout=60)
    if completed.returncode not in codes:
        details = completed.stderr.strip() or completed.stdout.strip()
        raise ValueError(details.splitlines()[-1] if details else f"{Path(argv[0]).name} exited with {completed.returncode}.")
    return completed


def packagekit_count():
    Gio, GLib, pk = packagekit()
    client = pk.Client.new()
    client.set_interactive(False)
    cancellable = Gio.Cancellable.new()
    timeout = threading.Timer(60, cancellable.cancel)
    timeout.daemon = True
    timeout.start()
    try:
        results = client.get_updates(1 << int(pk.FilterEnum.NONE), cancellable, None, None)
    except GLib.Error as error:
        raise ValueError(error.message) from error
    finally:
        timeout.cancel()
    if failure := results.get_error_code():
        raise ValueError(failure.get_details())
    if results.get_exit_code() != pk.ExitEnum.SUCCESS:
        raise ValueError("PackageKit did not finish checking for updates.")
    return len({(package.get_name(), package.get_arch()) for package in results.get_package_array()
                if package.get_info() != pk.InfoEnum.BLOCKED})


def pending(backend):
    if backend.kind == "pacman":
        if backend.checker:
            with tempfile.TemporaryDirectory(prefix="mainline-checkupdates-") as temporary:
                output = query([backend.checker, "--nocolor"], (0, 2), {"CHECKUPDATES_DB": temporary})
            if output.returncode == 2:
                return 0
        else:
            output = query([backend.tool, "-Qu", "--color", "never"], (0, 1))
            if output.returncode == 1 and (output.stderr.strip() or output.stdout.strip()):
                raise ValueError(output.stderr.strip() or "pacman did not finish checking for updates.")
        updates = set()
        for line in output.stdout.splitlines():
            if not line.strip():
                continue
            match = re.fullmatch(r"(\S+) \S+ -> \S+( \[ignored\])?", line.strip())
            if not match:
                raise ValueError("Could not read the pacman update list.")
            if not match[2]:
                updates.add(match[1])
        return len(updates)
    if backend.kind == "APT":
        output = query([backend.tool, "--simulate", "dist-upgrade"])
        if match := re.search(r"^(\d+) upgraded,", output.stdout, re.MULTILINE):
            return int(match[1])
        raise ValueError("Could not read the APT upgrade summary.")
    if backend.kind == "DNF":
        output = query([backend.tool, "--quiet", "repoquery", "--upgrades", "--queryformat", "%{name}.%{arch}"])
        names = {line.strip() for line in output.stdout.splitlines() if line.strip()}
        if any(not re.fullmatch(r"[A-Za-z0-9+_.-]+\.[A-Za-z0-9_]+", name) for name in names):
            raise ValueError("Could not read the DNF upgrade list.")
        return len(names)
    return packagekit_count()


def commands(backend):
    if backend.kind == "PackageKit":
        return [[backend.tool, "refresh"], [backend.tool, "update"]]
    administrator = []
    if os.geteuid() and not (command := executable("sudo") or executable("doas")):
        return []
    if os.geteuid():
        administrator = [command]
    if backend.kind == "pacman":
        return [[*administrator, backend.tool, "-Syu"]]
    if backend.kind == "APT":
        return [[*administrator, backend.tool, "update"], [*administrator, backend.tool, "dist-upgrade"]]
    return [[*administrator, backend.tool, "--refresh", "upgrade"]]


def check():
    manager = backend()
    if manager is None:
        return {"state": "unsupported"}
    state = {"state": "ready", "manager": manager.kind, "can_install": bool(commands(manager)),
             "cached": manager.kind == "APT" or (manager.kind == "pacman" and not manager.checker)}
    try:
        state["count"] = pending(manager)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        state.update(state="error", error=str(error)[:350])
    return state


def run_in_terminal():
    if not sys.stdin.isatty() or not sys.stdout.isatty():
        return 2
    manager = backend()
    steps = commands(manager) if manager else []
    if not steps:
        print("No supported package manager or administrator tool is available.")
        return 1
    print(f"System update ({manager.kind})")
    for step in steps:
        print(f"  {shlex.join(step)}")
    try:
        if input("Press Enter to continue, or type anything to cancel: "):
            return 0
        for step in steps:
            status = subprocess.run(step, check=False).returncode
            if status:
                print(f"Package manager exited with status {status}.")
                return status
        print("System update finished.")
        return 0
    except (KeyboardInterrupt, EOFError):
        return 130
    except OSError as error:
        print(f"Could not run the package manager: {error}")
        return 1


def refresh(directory):
    directory.mkdir(mode=0o700, parents=True, exist_ok=True)
    target = directory / "system-updates.json"
    with (directory / "system-updates.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        try:
            cached = json.loads(target.read_text())
            state = cached["state"]
            ttl = 120 if state == "error" else 1800
            age = time.time() - cached["checked_at"]
            count = cached.get("count")
            valid = state in ("unsupported", "error") or (state == "ready" and type(count) is int and count >= 0)
            if valid and 0 <= age < ttl:
                return cached
        except (OSError, ValueError, TypeError, KeyError, AttributeError):
            pass
        result = dict(check(), checked_at=int(time.time()))
        with tempfile.NamedTemporaryFile(mode="w", dir=directory, delete=False) as receipt:
            path = Path(receipt.name)
            try:
                json.dump(result, receipt)
                receipt.flush()
                path.replace(target)
            finally:
                path.unlink(missing_ok=True)
        return result


if __name__ == "__main__":
    if sys.argv[1:] == ["-i"]:
        sys.exit(run_in_terminal())
    if sys.argv[1:] != ["--refresh"]:
        sys.exit(2)
    cache = Path(os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache")
    if not cache.is_absolute():
        cache = Path.home() / ".cache"
    print(json.dumps(refresh(cache / "mainline-shell")))
