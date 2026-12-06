#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise live display choices and rotation drafts through the native panel editor’s accessible controls."""
import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import select
import subprocess
import time

from private_bus import start_private_test
from test_motion_wayland import process
from test_native_bindings import build_input
from test_sway_session import wait_for


PRIMARY, PORTRAIT = 'HEADLESS-2', 'HEADLESS-1'


def run_test(stage, out):
    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, GLib

    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    settings = Path(os.environ['XDG_CONFIG_HOME']) / 'mainline-shell'
    settings.mkdir(parents=True, mode=0o700)
    (settings / 'settings.json').write_text('{"theme":"graphite","language":0,"animation":5}')
    lib = stage / 'lib/mainline-shell'
    env = dict(os.environ, GDK_BACKEND='wayland', WLR_HEADLESS_OUTPUTS='2', MAINLINE_SHELL_LIBDIR=str(lib),
               MAINLINE_SHELL_DESKTOP='1', MAINLINE_SHELL_DIRECT='1', MAINLINE_SHELL_SESSION='1',
               GTK_USE_PORTAL='0', LC_ALL='C.UTF-8', LANGUAGE='en',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system')
    env.pop('MAINLINE_SHELL_SESSION_PROFILE', None)
    out.mkdir(parents=True, exist_ok=True)
    subprocess.run(['gdbus', 'call', '--session', '--dest', 'org.a11y.Bus', '--object-path', '/org/a11y/bus',
                    '--method', 'org.freedesktop.DBus.Properties.Set', 'org.a11y.Status', 'IsEnabled', '<true>'],
                   stdout=subprocess.DEVNULL, check=True, timeout=4)
    Atspi.init()
    root = Atspi.get_desktop(0)

    def find(node, predicate):
        if node is None:
            return None
        try:
            node.clear_cache()
            if predicate(node):
                return node
            for index in range(node.get_child_count()):
                item = find(node.get_child_at_index(index), predicate)
                if item:
                    return item
        except GLib.Error:
            pass
        return None

    def visible(name):
        while GLib.MainContext.default().iteration(False):
            pass
        return find(root, lambda node: node.get_name() == name
                    and (name != "Display" or node.get_description())
                    and node.get_state_set().contains(Atspi.StateType.SHOWING))

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib / 'mainline-compositor', '--headless-test'],
                                                 env, out / 'compositor.log'))
        env['WAYLAND_DISPLAY'] = wait_for(lambda: next((path.name for path in runtime.glob('wayland-*')
                                                       if path.is_socket()), None), 'private Wayland', compositor)

        def run(*args):
            return subprocess.check_output(args, env=env, timeout=4)

        def state():
            return json.loads(run(lib / 'mainline-desktop-control', 'state'))

        run('wlr-randr', '--output', PRIMARY, '--custom-mode', '1280x720@60Hz', '--pos', '0,0',
            '--output', PORTRAIT, '--off')
        chrome = stack.enter_context(process([lib / 'native-session-start'], env, out / 'chrome.log'))
        foot = stack.enter_context(process(['foot', '-a', 'qa.rotation-hotplug', 'sleep', '60'],
                                          env, out / 'foot.log'))
        wait_for(lambda: any(window['app'] == 'qa.rotation-hotplug' for window in state()['windows']),
                 'real Foot client on primary output', foot)
        keyboard = stack.enter_context(subprocess.Popen([build_input(runtime)], env=env, stdin=subprocess.PIPE,
                                                        stdout=subprocess.PIPE, text=True, bufsize=1))
        stack.callback(keyboard.terminate)
        assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ready'

        def key(code, mods=0):
            for command in (f'm {mods} 0', f'k {code} 1', f'k {code} 0', 'm 0 0'):
                keyboard.stdin.write(command + '\n')
                keyboard.stdin.flush()
                assert select.select([keyboard.stdout], [], [], 4)[0] and keyboard.stdout.readline().strip() == 'ok'

        def button(name):
            return wait_for(lambda: visible(name), name, chrome)

        def selected(name):
            node = button(name)
            node.clear_cache()
            return node.get_description()

        def click(name):
            action = button(name).get_action_iface()
            assert action and action.do_action(0), name

        def choose(name, value):
            click(name)
            click(value)
            wait_for(lambda: selected(name) == value, f"{name} selects {value}", chrome)

        def inspect(name, expected):
            click("Display")
            button(PRIMARY)
            def intended_outputs():
                choices = [output for output in (PRIMARY, PORTRAIT) if visible(output)]
                return choices if choices == expected else None

            choices = wait_for(intended_outputs, "updated display menu", chrome)
            run("grim", "-o", PRIMARY, out / (name + ".png"))
            # Choosing the already-selected display returns to the editor without changing the draft.
            click(PRIMARY)
            button("Display")
            return choices

        def active(output):
            return next((entry for entry in state()["outputs"] if entry["name"] == output and entry.get("active")), None)

        rotation = "Display rotation"
        time.sleep(.5)
        key(51, 64)  # Super+Comma opens Configure panel in the native session.
        first = inspect("01-one-output", [PRIMARY])
        assert first == [PRIMARY] and selected(rotation) == "Normal"
        choose(rotation, "180°")
        run("wlr-randr", "--output", PORTRAIT, "--on", "--custom-mode", "1600x900@60Hz", "--scale", "1.25",
            "--transform", "90", "--pos", "1280,0")
        wait_for(lambda: active(PORTRAIT), "new portrait output active", compositor)
        during = inspect("02-editor-after-hotplug", [PRIMARY, PORTRAIT])
        assert set(during) == {PRIMARY, PORTRAIT}
        local_draft = (selected("Display"), selected(rotation))
        assert local_draft == (PRIMARY, "180°"), local_draft

        choose("Display", PORTRAIT)
        assert selected(rotation) == "90°"
        choose(rotation, "180°")
        run("wlr-randr", "--output", PRIMARY, "--transform", "180")
        wait_for(lambda: active(PRIMARY)["transform"] == "180", "unrelated display rotates", compositor)
        time.sleep(.18)
        remote_draft = (selected("Display"), selected(rotation))
        assert remote_draft == (PORTRAIT, "180°"), remote_draft
        run("wlr-randr", "--output", PORTRAIT, "--transform", "270")
        wait_for(lambda: selected(rotation) == "270°", "external rotation replaces the old draft", chrome)
        externally_updated = (selected("Display"), selected(rotation))
        assert externally_updated == (PORTRAIT, "270°"), externally_updated
        choose(rotation, "Normal")
        run("wlr-randr", "--output", PORTRAIT, "--off")
        wait_for(lambda: not active(PORTRAIT), "portrait disabled", compositor)
        wait_for(lambda: selected("Display") == PRIMARY, "disconnected output removed from the editor", chrome)
        fallback = (selected("Display"), selected(rotation))
        assert fallback == (PRIMARY, "180°"), fallback
        assert inspect("03-editor-after-disconnect", [PRIMARY]) == [PRIMARY]
        report = {"initial": first, "after_hotplug": during, "unchanged_local_draft": local_draft,
                  "unchanged_selected_remote_draft": remote_draft, "externally_updated": externally_updated,
                  "fallback_after_disconnect": fallback}
        (out / "result.json").write_text(json.dumps(report, indent=2) + "\n")
        print(json.dumps(report))


if __name__ == '__main__':
    start_private_test()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--artifacts', type=Path, required=True)
    args = parser.parse_args()
    run_test(args.stage.resolve(), args.artifacts.resolve())
