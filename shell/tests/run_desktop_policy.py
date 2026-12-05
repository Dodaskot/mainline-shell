#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile shared C policy in a temporary directory, then exercise real PTY JSON.

Requires the same compiler/Wayland/xkbcommon development packages as the shell.
Never connects to a compositor, opens a device, launches a login shell, or writes
into the source/build directories. All test files and processes are isolated.
"""
from __future__ import annotations
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
UI = ROOT / 'ui'


def run(arguments, **kwargs):
    subprocess.run([str(value) for value in arguments], check=True, **kwargs)


def clipboard_test(binary, build, env):
    config = build / 'sway-clipboard.conf'
    config.write_text('output * mode 540x960\nseat seat0 fallback true\n')
    env = dict(env, WLR_BACKENDS='headless', WLR_RENDERER='pixman', WLR_LIBINPUT_NO_DEVICES='1')
    for key in ('WAYLAND_DISPLAY', 'SWAYSOCK', 'DISPLAY'):
        env.pop(key, None)
    with subprocess.Popen(['sway', '-c', config], env=env, stderr=subprocess.DEVNULL) as sway:
        try:
            for _ in range(150):
                sockets = [p for p in Path(env['XDG_RUNTIME_DIR']).glob('wayland-*') if p.is_socket()]
                if sockets:
                    break
                if sway.poll() is not None:
                    raise RuntimeError('Isolated clipboard compositor stopped')
                time.sleep(.04)
            env['WAYLAND_DISPLAY'] = sockets[0].name
            run([binary, '--clipboard', 'copy'], env=env)
            assert subprocess.check_output(['wl-paste', '-n'], env=env, timeout=5).decode() == 'З оболонки\n'
            for data, case in [('Інший клієнт\n', 'paste'), ('pending', 'leave'), ('x' * 65537, 'oversize')]:
                run(['wl-copy', '--type', 'text/plain;charset=utf-8'], env=env, input=data.encode(), timeout=6)
                run([binary, '--clipboard', case], env=env, timeout=8)
            print('PASS Wayland clipboard Unicode copy/paste, pending navigation and editor size limit')
        finally:
            sway.terminate()


def photo_folder_test(binary, build, env):
    """Files' viewer walks all 60 pictures of a folder whose first batch holds only 34 of them."""
    from PIL import Image
    home = build / 'photo-home'
    camera = home / 'Camera'
    camera.mkdir(parents=True)
    newest = int(time.time()) - 3600
    for number in range(1, 61):
        picture = camera / f'IMG{number:04d}.jpg'
        Image.new('RGB', (48, 64), ((number * 37) % 256, (number * 91) % 256, 160)).save(picture, quality=85)
        # IMG0001 is the oldest; a minute and a few nanoseconds between neighbours.
        stamp = (newest - (60 - number) * 60) * 1_000_000_000 + number
        os.utime(picture, ns=(stamp, stamp))
    for number in range(30):
        (camera / f'a-note-{number:02d}.txt').write_text('not a picture\n')
    (camera / 'zz-folder.jpg').mkdir()             # a folder named as a picture is not one
    (camera / 'zz-link.jpg').symlink_to('IMG0001.jpg')  # nor is a link to one
    run([binary, '--photo-folder'], env=dict(env, HOME=str(home)))
    print('PASS Files -> 60 JPEGs beside 30 other files -> the viewer lists all 60 newest first and stops at both ends')


def main():
    if os.geteuid() == 0:
        raise SystemExit('Run the real desktop-service tests as an ordinary user')
    with tempfile.TemporaryDirectory(prefix='mainline-desktop-policy-') as name:
        build = Path(name)
        binary = build / 'test-desktop-policy'
        # Assertions and behavior matter here; use O0 to avoid optimizing the
        # entire shared renderer for several minutes merely to test its policy.
        run(['make', '-C', UI, f'MS_WL={build}',
             'CFLAGS=-O0 -Wall -Wextra -Werror -Wno-format-truncation', binary])
        if '--glass' in sys.argv:
            helper = build / 'glass-gpu'
            run([*shlex.split(os.environ.get('CC', 'cc')), '-std=c11', '-O2', '-DMAINLINE_SHELL',
                 UI / 'gpu/glass_gpu.c', '-o', helper, '-ldl', '-lm'])
            run([binary, '--glass', helper])
            return 0
        run([binary, '--typography'])
        # The same shaping with the Mainline Luma face the stage installs.
        run([binary, '--typography'], env=dict(os.environ, MAINLINE_MATERIAL_ASSETS=str(UI / 'materials')))
        if '--typography' in sys.argv:
            return 0
        run([sys.executable, '-B', ROOT / 'shell/tests/test_browser_policy.py', binary])
        if '--browser' in sys.argv:
            return 0
        settings = build / 'config'
        settings.mkdir(mode=0o700)
        run([binary, settings])
        run([sys.executable, "-B", ROOT / "shell/tests/test_radios.py", binary])
        home = build / 'home'
        runtime = build / 'runtime'
        home.mkdir(mode=0o700)
        runtime.mkdir(mode=0o700)
        (home / 'source-folder').mkdir()
        (home / 'source-folder/inside.txt').write_text('inside')
        (home / 'sample.ppm').write_bytes(b'P6\n2 1\n255\n' + bytes.fromhex('ff00000000ff'))
        (home / 'sample.a22xtheme').write_text(json.dumps({
            'format': 1, 'code': 'sample', 'name': 'Sample', 'colors': {
                'bg': '#101214', 'panel': '#1c1f24', 'text': '#f5f5f5', 'muted': '#b0b6c0',
                'accent': '#ffaa44', 'on_accent': '#201000'}}))
        isolated = dict(os.environ, HOME=str(home), XDG_CONFIG_HOME=str(settings),
                        XDG_DATA_HOME=str(build/'xdg-data'), XDG_RUNTIME_DIR=str(runtime), MAINLINE_SHELL_LIBDIR=str(ROOT / 'shell'),
                        DBUS_SYSTEM_BUS_ADDRESS='unix:path=' + str(runtime / 'absent'))
        editor_home = build / 'editor-home'
        (editor_home / 'source-folder').mkdir(parents=True)
        (editor_home / 'source.txt').write_text('original\n')
        (editor_home / 'collision.txt').write_text('untouched\n')
        run([binary, '--save-as'], env=dict(isolated, HOME=str(editor_home)))
        assert (editor_home / 'source.txt').read_text() == 'original\n'
        assert (editor_home / 'collision.txt').read_text() == 'untouched\n'
        assert (editor_home / 'source-folder/копія.txt').read_text() == 'оновлено\n'
        assert (editor_home / 'read-only-copy.txt').read_text() == 'з іншого тому\n'
        if '--save-as' in sys.argv:
            return 0
        run([binary, '--archives'], env=isolated)
        run([sys.executable, '-B', ROOT / 'shell/tests/test_archives.py'])
        run([sys.executable, '-B', ROOT / 'shell/tests/test_trash.py'])
        run([binary, '--photo-theme'], env=isolated)
        photo_folder_test(binary, build, isolated)
        if '--photo-folder' in sys.argv:
            return 0
        if '--player' in sys.argv:
            run(['make', '-C', UI, 'mainline-shell-player'])
            from PIL import Image
            with Image.open(home / 'sample.ppm') as image:
                image.save(home / 'sample.webp', lossless=True)
                image.save(home / 'sample.tiff')
            run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', 'testsrc2=size=96x64:rate=15',
                 '-t', '12', '-c:v', 'ffv1', home / 'demo.mkv'])
            (home / 'replacement').write_bytes(b'changed path')
            run(['dbus-run-session', '--', binary, '--player'], env=dict(isolated,
                MAINLINE_SHELL_TEST_MPRIS_PROBE=str(ROOT / 'shell/tests/check_local_player.py'),
                MAINLINE_SHELL_PLAYER=str(UI / 'mainline-shell-player')))
        if '--clipboard' in sys.argv:
            clipboard_test(binary, build, isolated)
        environment = dict(os.environ, MAINLINE_SHELL_TEST_PARSER=str(binary))
        run([sys.executable, '-B', ROOT / 'shell/tests/test_services.py'], env=environment)
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
