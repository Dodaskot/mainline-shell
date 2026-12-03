#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check localized German Files controls and literal filenames in a Wayland session."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import subprocess

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


NAMES = ("Home folder", "Search in folder", "By name")


def exercise(stage, output):
    import gi
    gi.require_version("Atspi", "2.0")
    from gi.repository import Atspi, GLib

    lib = stage / "lib/mainline-shell"
    runtime = Path(os.environ["XDG_RUNTIME_DIR"])
    home = runtime / "home"
    home.mkdir()
    for name in NAMES:
        (home / name).write_text(f"Literal filename fixture: {name}\n")
    config = runtime / "config/mainline-shell"
    config.mkdir(parents=True)
    (config / "settings.json").write_text(json.dumps({"theme": "daylight", "language": 2, "animation": 5}))
    env = dict(os.environ, HOME=str(home), MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_GPU="0",
               MAINLINE_SHELL_DIRECT="1", MAINLINE_SHELL_HELPER=str(lib / "desktop.py"),
               MAINLINE_SHELL_SIZE="1120x690", WLR_HEADLESS_OUTPUTS="1", LC_ALL="C.UTF-8", LANGUAGE="en",
               DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={runtime}/absent-system", GTK_USE_PORTAL="0")

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / "mainline-compositor", "--headless-test"],
                                                  env, output / "compositor.log"))
        env["WAYLAND_DISPLAY"] = wait_for(lambda: next((p.name for p in runtime.glob("wayland-*") if p.is_socket()), None),
                                          "native Files output", compositor)
        client = stack.enter_context(process([stage / "bin/mainline-shell", "--desktop-page", "files"],
                                             env, output / "files.log"))
        Atspi.init()
        registry = Atspi.get_desktop(0)

        def children(node):
            try:
                node.clear_cache()
                return [child for index in range(node.get_child_count()) if (child := node.get_child_at_index(index))]
            except GLib.Error:
                return []

        def nodes():
            while GLib.MainContext.default().iteration(False):
                pass
            for app in children(registry):
                for frame in children(app):
                    if frame.get_name() == "Dateien":
                        return {node.get_name(): node for node in children(frame)
                                if node.get_state_set().contains(Atspi.StateType.SHOWING)}
            return {}

        def matching(*names):
            found = nodes()
            return found if all(name in found for name in names) else None

        def capture(filename):
            subprocess.run(["grim", "-l", "1", output / filename], env=env, check=True, timeout=5)

        rows = wait_for(lambda: matching(*NAMES), "literal English filenames", client)
        assert all(rows[name].get_extents(Atspi.CoordType.WINDOW).width > 0 for name in NAMES)
        capture("files.png")
        initial = wait_for(lambda: matching(*NAMES, "Persönlicher Ordner", "Im Ordner suchen"),
                           "German Home and search alongside literal filenames", client)
        sort = initial.get("Sortieren nach") or initial.get("Sort by")
        assert sort and sort.do_action(0), "Open the Files sort menu"
        menu = wait_for(lambda: matching("Nach Name"), "German alphabetical sort option", client)
        assert "By name" not in menu
        capture("sort.png")
        assert menu["Nach Name"].do_action(0)
        wait_for(lambda: matching(*NAMES, "Persönlicher Ordner", "Im Ordner suchen"),
                 "literal filenames after choosing the sort order", client)
        for name in NAMES:
            assert (home / name).read_text() == f"Literal filename fixture: {name}\n"
        result = {"toolbar": ["Persönlicher Ordner", "Im Ordner suchen"],
                  "sort_option": "Nach Name", "literal_filenames": list(NAMES)}
        (output / "result.json").write_text(json.dumps(result, indent=2, ensure_ascii=False) + "\n")
        print(json.dumps(result, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stage", type=Path, required=True)
    parser.add_argument("--artifacts", type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
