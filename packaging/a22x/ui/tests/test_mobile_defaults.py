#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check already patched source trees. Never connect to a real bus or modem."""
import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import xml.etree.ElementTree as ET


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("calls", type=Path)
    parser.add_argument("chatty", type=Path)
    parser.add_argument("settings", type=Path, nargs="+")
    args = parser.parse_args()
    pairs = [
        (args.calls / "src", args.calls / "plugins/provider/mm"),
        (args.chatty / "src/mm", args.chatty / "src/mm"),
    ] + [(p / "panels/wwan", p / "panels/wwan") for p in args.settings]
    with tempfile.TemporaryDirectory(prefix="mobile-defaults-") as folder:
        tmp = Path(folder)
        for i, name in enumerate(("mobile-line-authority.h", "a22x-line-style.h")):
            copies = {(pair[i] / name).read_bytes() for pair in pairs}
            if len(copies) != 1:
                raise RuntimeError(f"inconsistent copies of {name}")
            (tmp / name).write_bytes(copies.pop())
        print(f"PASS identical line helpers in {len(pairs)} source trees", flush=True)
        schema = "org.gnome.Calls.gschema.xml"
        shutil.copyfile(args.calls / "data" / schema, tmp / schema)
        empty = tmp / "empty"
        empty.mkdir()
        (empty / schema).write_text("<schemalist/>\n")
        old = tmp / "legacy"
        old.mkdir()
        root = ET.parse(tmp / schema)
        line = root.find("./schema[@id='org.gnome.Calls.MobileLines']")
        for key in ("voice-default", "sms-default"):
            line.remove(line.find(f"key[@name='{key}']"))
        root.write(old / schema, encoding="utf-8", xml_declaration=True)
        for directory in (tmp, old, empty):
            subprocess.run(["glib-compile-schemas", "--strict", directory], check=True)

        flags = subprocess.check_output(
            ["pkg-config", "--cflags", "--libs", "gio-2.0"], text=True
        )
        binary = tmp / "check"
        subprocess.run(
            [
                "cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                "-I", tmp, Path(__file__).with_name("mobile-defaults.c"), "-o", binary,
                *shlex.split(flags),
            ],
            check=True,
        )
        env = dict(
            os.environ,
            HOME=folder, XDG_RUNTIME_DIR=folder, XDG_CONFIG_HOME=folder,
            XDG_CACHE_HOME=folder, XDG_DATA_HOME=folder, XDG_DATA_DIRS=folder,
            DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={tmp}/no-system-bus",
            DBUS_SESSION_BUS_ADDRESS=f"unix:path={tmp}/no-session-bus",
            GIO_USE_VFS="local", GSETTINGS_BACKEND="memory", G_DEBUG="fatal-criticals",
        )
        env.pop("TEST_OLD_SCHEMA", None)
        for name, directory in (("current", tmp), ("legacy", old), ("absent", empty)):
            env["GSETTINGS_SCHEMA_DIR"] = str(directory)
            if directory != tmp:
                env["TEST_OLD_SCHEMA"] = "1"
            result = subprocess.run(
                [binary], check=True, env=env, text=True, stdout=subprocess.PIPE, timeout=30
            )
            count = sum(row.startswith("ok ") for row in result.stdout.splitlines())
            print(f"PASS {name} schema, {count} private checks", flush=True)


if __name__ == "__main__":
    main()
