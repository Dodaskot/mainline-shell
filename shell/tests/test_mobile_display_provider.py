#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Drive native Mobile Display settings with no Sway IPC and real output commits."""
import argparse
from contextlib import ExitStack
import hashlib
import json
import os
from pathlib import Path
import subprocess

from PIL import Image

from private_bus import start_private_test
from test_motion_wayland import process
from test_sway_session import wait_for


def exercise(stage, artifacts):
    import gi
    gi.require_version('Atspi', '2.0')
    from gi.repository import Atspi, GLib

    lib = stage/'lib/mainline-shell'
    runtime = Path(os.environ['XDG_RUNTIME_DIR'])
    preferences = Path(os.environ['XDG_CONFIG_HOME'])/'mainline-shell'
    preferences.mkdir(mode=0o700, parents=True)
    (preferences/'settings.json').write_text('{"language":0,"theme":"daylight","animation":5}')
    env = dict(os.environ, MAINLINE_SHELL_LIBDIR=str(lib), MAINLINE_SHELL_DIRECT='1',
               MAINLINE_SHELL_SESSION_PROFILE='mobile', MAINLINE_SHELL_GPU='0', MAINLINE_SHELL_MOBILE_SCALE='2',
               DBUS_SYSTEM_BUS_ADDRESS=f'unix:path={runtime}/absent-system', WLR_HEADLESS_OUTPUTS='1')
    for key in ('WAYLAND_DISPLAY', 'WAYLAND_SOCKET', 'DISPLAY', 'SWAYSOCK'):
        env.pop(key, None)
    Atspi.init()

    with ExitStack() as stack:
        compositor = stack.enter_context(process([lib/'mainline-compositor', '--headless-test'],
                                                 env, artifacts/'compositor.log'))
        env['WAYLAND_DISPLAY'] = wait_for(lambda: next((p.name for p in runtime.glob('wayland-*') if p.is_socket()), None),
                                          'native mobile Wayland', compositor)

        def run(*command):
            return subprocess.check_output(command, env=env, text=True, timeout=5)

        run('wlr-randr', '--output', 'HEADLESS-1', '--custom-mode', '1080x2408@60Hz', '--scale', '2')
        client = stack.enter_context(process([stage/'bin/mainline-shell', '--shell'], env, artifacts/'renderer.log'))

        def children(node):
            try:
                node.clear_cache()
                return [child for n in range(node.get_child_count()) if (child := node.get_child_at_index(n))]
            except GLib.Error:
                return []

        def page(title):
            while GLib.MainContext.default().iteration(False):
                pass
            for app in children(Atspi.get_desktop(0)):
                if app.get_process_id() == client.pid:
                    return next((frame for frame in children(app) if frame.get_name() == title), None)
            return None

        def node(title, label, enabled=True):
            frame = page(title)
            if not frame:
                return None
            return next((item for item in children(frame) if item.get_name() == label and
                         (not enabled or item.get_state_set().contains(Atspi.StateType.ENABLED))), None)

        def press(title, label):
            item = wait_for(lambda: node(title, label), label, client)
            assert item.do_action(0), label

        def action_height(label):
            item = wait_for(lambda: node('Display settings', label, enabled=False), label, client)
            limits = item.get_extents(Atspi.CoordType.WINDOW)
            return limits.height

        def description(needle):
            def check():
                frame = page('Display settings')
                text = frame.get_description() if frame else ''
                return text if needle in (text or '') else None
            return wait_for(check, needle, client)

        def snapshot():
            result = run(lib/'mainline-shell-output-modes', '--list')
            row, = [line.split('\t') for line in result.splitlines() if line.startswith('head\t')]
            assert row[1] == 'HEADLESS-1', row
            return {'scale': float(row[8]), 'mode': tuple(map(int, row[9:12]))}

        def capture(name):
            image = artifacts/(name + '.png')
            run('grim', '-o', 'HEADLESS-1', image)
            with Image.open(image) as frame:
                middle = frame.width // 2
                edge = frame.convert('RGB').crop((middle-24, frame.height-56, middle+24, frame.height-4))
                assert sum(max(color) < 150 for color in edge.getdata()) > 120, 'gesture handle left the bottom edge'
                return {'sha256': hashlib.sha256(image.read_bytes()).hexdigest(), 'physical_size': frame.size}

        press('Home', 'Apps')  # Home has no Settings key: Settings opens from its tile in Apps.
        press('Applications', 'Settings')
        press('Settings', 'Screen')
        press('Screen', 'Display settings')
        reading = description('200.00%')
        assert 'HEADLESS-1' in reading and '1080 × 2408' in reading and '540 × 1204' in reading, reading
        assert not any(node('Display settings', label, enabled=False) for label in ('Home', 'Apps', 'Windows', 'Panel'))
        assert action_height('Smaller scale') == 48
        screenshots = {'opened': capture('opened')}

        press('Display settings', 'Smaller scale')
        wait_for(lambda: snapshot()['scale'] == 1.75, 'live 175% scale', client)
        wait_for(lambda: node('Display settings', 'Revert'), 'confirmation controls', client)
        assert action_height('Revert') == action_height('Keep change') == 48
        screenshots['confirm'] = capture('confirm')
        press('Display settings', 'Revert')
        description('Previous display setting restored')
        assert snapshot()['scale'] == 2
        assert not (preferences/'displays.json').exists()

        press('Display settings', 'Smaller scale')
        press('Display settings', 'Keep change')
        description('Display setting saved')
        saved = json.loads((preferences/'displays.json').read_text())
        assert len(saved) == 1 and next(iter(saved.values()))['scale'] == 1.75
        press('Display settings', 'Larger scale')
        wait_for(lambda: snapshot()['scale'] == 2, 'second live preview', client)
        press('Display settings', 'Back')
        wait_for(lambda: snapshot()['scale'] == 1.75, 'revert preview when opening another page', client)

        press('Screen', 'Display settings')
        run(lib/'mainline-shell-output-modes', '--transform', 'HEADLESS-1', '90')
        rotated = description('Logical size 1376 × 617')
        assert action_height('Smaller scale') == 48
        screenshots['rotated'] = capture('rotated')
        # grim derives its frame from logical coverage rounded back to
        # physical pixels. Verify the advertised mode independently below.
        assert all(abs(a-b) <= 1 for a,b in zip(screenshots['rotated']['physical_size'], (2408, 1080)))
        assert snapshot()['mode'][:2] == (1080, 2408)
        result = {'provider': 'native Wayland output management', 'initial': reading, 'rotated': rotated,
                  'persisted_scale': 1.75, 'reverted_explicitly': True, 'reverted_on_close': True,
                  'action_height_lp': 48,
                  'screenshots': screenshots}
        (artifacts/'result.json').write_text(json.dumps(result, indent=2, ensure_ascii=False)+'\n')
        print(json.dumps(result, ensure_ascii=False))


if __name__ == '__main__':
    start_private_test(LC_ALL='C.UTF-8')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stage', type=Path, required=True)
    parser.add_argument('--artifacts', type=Path, required=True)
    args = parser.parse_args()
    args.artifacts.mkdir(parents=True, exist_ok=True)
    exercise(args.stage.resolve(), args.artifacts.resolve())
