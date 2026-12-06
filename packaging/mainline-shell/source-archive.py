#!/usr/bin/env python3
"""Make a deterministic, explicitly scoped source archive of the desktop port."""
# SPDX-License-Identifier: MIT
from __future__ import annotations
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import subprocess
import tarfile

ROOT = Path(__file__).resolve().parents[2]

def selected(name: str) -> bool:
    p = Path(name)
    if any(part.startswith('.') for part in p.parts):
        return name in ('.gitattributes', '.gitignore', '.github/workflows/mainline-shell.yml',
                        '.github/workflows/native-desktop.yml', 'packaging/mainline-shell/aur/.SRCINFO')
    if name in ('archive_members.py', 'file_types.py', 'media/a22x_media.c', 'LICENSE', 'README.md', 'Makefile', 'terminal.py', 'theme_codec.py', 'operation_lock.py', 'keys/archlinuxarm.asc'):
        return True
    if name.startswith('packaging/mainline-shell/'):
        return name.removeprefix('packaging/mainline-shell/') in {
            'VERSION', 'README.md', 'THIRD_PARTY.md', 'stage.sh', 'stage-mobile.sh', 'source-archive.py',
            'build-package.sh', 'container-build.sh', 'repository.py', 'collect-release.py', 'targets.json', 'PKGBUILD.in', 'mainline-shell.spec',
            'channel/verify.yml', 'channel/consume.sh', 'channel/previous.py', 'channel/stage.sh',
            'aur/PKGBUILD', 'aur/.SRCINFO', 'aur-kit.py', 'debian/control', 'debian/rules',
            'debian/changelog', 'debian/copyright', 'debian/source/format',
            'desktop/PKGBUILD.in', 'desktop/build-arch.sh',
            'pam/mainline-shell',
            'bootable/README.md', 'bootable/make-seed.sh', 'bootable/install-guest.sh',
            'bootable/boot-vm.sh', 'bootable/report-boot.sh',
            'mobile-native/README.md', 'mobile-native/control.in', 'mobile-native/sources.sha256',
            'mobile-native/fetch-sources.sh', 'mobile-native/build-private.sh', 'mobile-native/build-deb.sh',
            'mobile-native/build-shell.sh', 'mobile-native/build-receipt.py',
        }
    if name in ('shell/preview/android_gravity.c', 'shell/tests/desktop-decoration-client.c',
                'shell/tests/xdg-popup-client.c', 'shell/tests/xwayland-geometry-client.c'):
        return True
    if p.parts[:2] == ('shell', 'greeter'):
        return name.removeprefix('shell/greeter/') in {
            'Main.qml', 'Tones.qml', 'Surface.qml', 'LoginButton.qml', 'Backdrop.qml', 'PinPad.qml',
            'SignInIcon.qml', 'LockCover.qml', 'StatusRow.qml',
            'TouchKeyboard.qml', 'metadata.desktop', 'theme.conf',
            'providers/CMakeLists.txt', 'providers/HardwareStatus.qml',
            'providers/StatusProvider.cpp', 'providers/backend/qmldir',
        }
    if name == 'shell/tests/tst_greeter.qml':
        return True
    if name.startswith('shell/'):
        return '__pycache__' not in p.parts and (p.suffix in ('.py', '.md', '.json', '.sh') or p.parts[1] == 'session')
    if name.startswith('docs/mainline-shell'):
        return p.suffix in ('.md', '.json')
    if p.parts[:2] == ('docs', 'screenshots') and len(p.parts) == 3:
        return p.suffix == '.png'
    if name.startswith('tests/'):
        return p.name.startswith(('test_mainline_shell', 'test_desktop_shell')) and p.suffix == '.py'
    if p.parts[:2] == ('ui', 'i18n') and len(p.parts) == 3:
        return p.suffix == '.po' or p.name == 'messages.txt'
    if p.parts[0] == 'compositor' and len(p.parts) == 2:
        return p.suffix in ('.c', '.h', '.xml') or p.name in ('Makefile', 'LICENSE.tinywl')
    if name.startswith('ui/wayland-protocols/'):
        return p.suffix == '.xml' or p.name.startswith(('LICENSE', 'COPYING'))
    if len(p.parts) == 2 and p.parts[0] == 'ui':
        return p.name not in ('font_w7.h', 'app_icons_data.h') and (p.suffix in ('.c', '.h') or p.name in ('Makefile', 'LICENSE', 'LICENSE.fonts', 'wayland_smoke.py') or p.name.endswith('provenance.json'))
    if len(p.parts) == 3 and p.parts[:2] == ('ui', 'gpu'):
        return p.suffix in ('.c', '.h')
    # The Mainline Soft Glass icons and Mainline Luma faces the stage installs, with their licences.
    if p.parts[:2] == ('ui', 'materials'):
        if p.parts[2:4] == ('icons', 'scalable'):
            return p.suffix in ('.svg', '.json', '.md', '.py') or p.name == 'LICENSE'
        return p.suffix in ('.png', '.ttf', '.json', '.txt') or p.name == 'LICENSE.icons'
    # Preserve the font/icon provenance generators, without importing their host assets.
    return name in ('ui/tools/generate_app_icons.py', 'ui/tools/generate_native_fonts.py', 'ui/tools/generate_glass_fonts.py', 'ui/tools/generate_i18n.py',
                    'ui/tools/make_material_icon_map.py', 'ui/tools/import_material_pack.py',
                    'ui/tools/make_browser_portal.py', 'ui/tools/generate_procedural_icons.py')

def git(*args: str) -> bytes:
    return subprocess.check_output(['git', *args], cwd=ROOT)


def archive(output: Path) -> Path:
    commit = git('rev-parse', 'HEAD').decode().strip()
    version = git('show', commit + ':packaging/mainline-shell/VERSION').decode().strip()
    entries = {}
    for entry in git('ls-tree', '-rz', commit).decode().split('\0'):
        if not entry:
            continue
        metadata, name = entry.split('\t', 1)
        if not selected(name):
            continue
        mode, kind, oid = metadata.split()
        if kind != 'blob' or mode not in ('100644', '100755'):
            raise SystemExit('Source must be a regular tracked file: ' + name)
        entries[name] = (mode, oid)
    for needed in ('Makefile', 'ui/recovery_ui.c', 'ui/wayland_backend.h',
                   'shell/desktop.py', 'terminal.py', 'operation_lock.py',
                   'shell/tests/test_desktop_decoration.py', 'shell/tests/desktop-decoration-client.c',
                   'shell/tests/test_desktop_xdg_popup.py', 'shell/tests/xdg-popup-client.c',
                   'shell/tests/test_desktop_session_logout.py',
                   'ui/materials/icon-manifest.json', 'ui/materials/material-provenance.json',
                   'ui/materials/fonts/MainlineLuma-Regular.ttf', 'ui/materials/fonts/LICENSE.txt',
                   'ui/materials/LICENSE.icons', 'shell/session/desktop_material.py',
                   'shell/tests/test_xwayland_geometry_motion.py', 'shell/tests/xwayland-geometry-client.c'):
        if needed not in entries:
            raise SystemExit('Missing required desktop source: ' + needed)

    epoch = int(os.environ.get('SOURCE_DATE_EPOCH') or git('log', '-1', '--format=%ct', commit))
    directory = 'mainline-shell-' + version
    output.mkdir(parents=True, exist_ok=True)
    target = output / (directory + '.tar.xz')
    manifest = {'schema': 'mainline-shell.sources.v1', 'version': version,
                'base_commit': commit, 'source_date_epoch': epoch, 'files': {}}
    with tarfile.open(target, 'w:xz', format=tarfile.PAX_FORMAT) as tar:
        for name, (mode, oid) in sorted(entries.items()):
            data = git('cat-file', 'blob', oid)
            info = tarfile.TarInfo(directory + '/' + name)
            info.size, info.mtime, info.uid, info.gid = len(data), epoch, 0, 0
            info.uname = info.gname = 'root'
            info.mode = int(mode[-3:], 8)
            tar.addfile(info, io.BytesIO(data))
            manifest['files'][name] = hashlib.sha256(data).hexdigest()
        data = (json.dumps(manifest, sort_keys=True, indent=2) + '\n').encode()
        info = tarfile.TarInfo(directory + '/SOURCE_MANIFEST.json')
        info.size, info.mtime, info.mode = len(data), epoch, 0o644
        info.uname = info.gname = 'root'
        tar.addfile(info, io.BytesIO(data))
    print(target)
    return target

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    archive(parser.parse_args().output.resolve())
