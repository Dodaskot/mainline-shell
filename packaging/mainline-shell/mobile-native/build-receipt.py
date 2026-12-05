#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bind the packaged AArch64 application files to a clean source revision."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess

ARTIFACTS = (
    'mainline-shell', 'mainline-shell-keyboard', 'mainline-shell-output-modes', 'mainline-shell-audio',
    'mainline-shell-player', 'mainline-shell-glass-gpu', 'mainline-lock-keyboard.so',
    'mainline-lock-keyboard-4.so', 'mainline-compositor', 'xdg-shell.xml',
    'presentation-time.xml', 'fractional-scale-v1.xml', 'viewporter.xml',
)


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def revision(root):
    manifest = root / 'SOURCE_MANIFEST.json'
    if manifest.is_file():
        data = json.loads(manifest.read_text())
        for path, checksum in data['files'].items():
            if digest(root / path) != checksum:
                raise SystemExit(f'Source differs from the release manifest: {path}')
        return data['base_commit'], int(data['source_date_epoch'])
    changes = subprocess.check_output(['git', 'status', '--porcelain', '--untracked-files=no'], cwd=root)
    if changes:
        raise SystemExit('Commit tracked source changes before building or packaging.')
    commit, epoch = subprocess.check_output(['git', 'show', '-s', '--format=%H %ct', 'HEAD'],
                                            cwd=root, text=True).split()
    return commit, int(epoch)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('source', 'record', 'verify'))
    parser.add_argument('source', type=Path)
    parser.add_argument('artifacts', type=Path, nargs='?')
    args = parser.parse_args()
    commit, epoch = revision(args.source)
    if args.action == 'source':
        print(commit, epoch)
        return
    if args.artifacts is None:
        parser.error('record and verify require an artifacts directory')
    receipt = args.artifacts / 'build-receipt.json'
    expected = {'schema': 'mainline-shell.mobile-native.build.v1', 'source_commit': commit,
                'source_date_epoch': epoch, 'artifacts': {name: digest(args.artifacts / name) for name in ARTIFACTS}}
    if args.action == 'record':
        receipt.write_text(json.dumps(expected, indent=2, sort_keys=True) + '\n')
    elif json.loads(receipt.read_text()) != expected:
        raise SystemExit('Mobile build receipt does not match the source revision and binaries.')
    print(commit, epoch)


if __name__ == '__main__':
    main()
