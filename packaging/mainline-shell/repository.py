#!/usr/bin/env python3
"""Build a signed repository from a build manifest or a direct session package."""
# SPDX-License-Identifier: MIT
import argparse
import gzip
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


def native_metadata(package, fmt):
    if fmt == 'pacman':
        info = subprocess.check_output(['bsdtar', '-xOf', package, '.PKGINFO'], text=True)
        fields = dict(line.split(' = ', 1) for line in info.splitlines() if ' = ' in line)
        name, version, arch = (fields.get(field, '') for field in ('pkgname', 'pkgver', 'arch'))
        if (name, arch) == ('mainline-shell-desktop', 'x86_64'):
            suffix = package.name[package.name.index('.pkg.tar.'):]
            if version and package.name == f'{name}-{version}-{arch}{suffix}':
                return 'archlinux-desktop-amd64', name, version, arch
    elif fmt == 'apt':
        info = subprocess.check_output(['dpkg-deb', '--field', package], text=True)
        fields = dict(line.split(': ', 1) for line in info.splitlines() if line and not line[0].isspace() and ': ' in line)
        name, version, arch = (fields.get(field, '') for field in ('Package', 'Version', 'Architecture'))
        if (name, arch) == ('mainline-shell-mobile-native', 'arm64'):
            if version and package.name == f'{name}_{version}_{arch}.deb':
                return 'debian-13-mobile-arm64', name, version, 'aarch64'
    raise ValueError('Expected the direct Arch x86_64 desktop or Debian ARM64 mobile package with its original name.')


def generate(manifest, destination, fingerprint):
    data = json.loads(manifest.read_text())
    if data['schema'] != 'mainline-shell.packages.v1':
        raise ValueError('Unrecognized build manifest.')
    generate_packages(manifest.parent, data['packages'], destination, fingerprint)


def generate_native(package, destination, fingerprint, expected_hash):
    if not re.fullmatch(r'[A-Fa-f0-9]{64}', expected_hash):
        raise ValueError('Provide the complete SHA-256 from the tested package build.')
    entries = [{'file': package.name, 'sha256': expected_hash.lower()}]
    generate_packages(package.parent, entries, destination, fingerprint, native=True)


def generate_packages(source, entries, destination, fingerprint, *, native=False):
    if not re.fullmatch(r'(?:[A-Fa-f0-9]{40}|[A-Fa-f0-9]{64})', fingerprint):
        raise ValueError('Provide the full OpenPGP signing key fingerprint.')
    if destination.exists():
        raise FileExistsError(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as tmp:
        repo = Path(tmp) / 'repository'
        repo.mkdir(mode=0o755)
        packages = []
        formats = set()
        for entry in entries:
            name = entry['file']
            if Path(name).name != name or name.startswith('.'):
                raise ValueError('Invalid native package filename.')
            src = source / name
            if src.is_symlink() or not src.is_file():
                raise ValueError('Expected regular package file: ' + name)
            copy = repo / name
            shutil.copyfile(src, copy)
            with copy.open('rb') as stream:
                if hashlib.file_digest(stream, 'sha256').hexdigest() != entry['sha256']:
                    raise ValueError('Package differs from build manifest: ' + name)
            if name.endswith('.deb'):
                formats.add('apt')
            elif name.endswith('.rpm'):
                formats.add('dnf')
            elif name.endswith(('.pkg.tar.zst', '.pkg.tar.gz', '.pkg.tar.xz')):
                formats.add('pacman')
            else:
                raise ValueError('Unknown package format: ' + name)
            packages.append(name)
        if len(formats) != 1 or len(packages) != len(set(packages)):
            raise ValueError('Expected a nonempty manifest for one target and format.')
        fmt = formats.pop()
        repo_name = 'mainline-shell'
        origin = 'Mainline Shell'
        if native:
            package = repo / packages[0]
            target, name, version, architecture = native_metadata(package, fmt)
            receipt = {'schema': 'mainline-shell.packages.v1', 'target': target, 'version': version,
                       'architecture': architecture, 'signing_fingerprint': fingerprint.upper(),
                       'packages': [dict(entries[0], name=name, bytes=package.stat().st_size)]}
            (repo / 'packages.json').write_text(json.dumps(receipt, indent=2) + '\n')
            if fmt == 'pacman':
                repo_name = name
            else:
                origin = 'Mainline Shell Mobile Native'

        def run(*args, capture=False):
            return subprocess.run(args, cwd=repo, check=True, stdout=subprocess.PIPE if capture else None).stdout
        gpg = ('gpg', '--batch', '--local-user', fingerprint)
        key = run('gpg', '--batch', '--armor', '--export', fingerprint, capture=True)
        if not key:
            raise ValueError('Signing key is absent.')
        (repo / 'mainline-shell.asc').write_bytes(key)
        if fmt == 'pacman':
            for package in packages:
                run(*gpg, '--detach-sign', package)
            run('repo-add', '--sign', '--key', fingerprint, f'{repo_name}.db.tar.gz', *packages)
            if native:
                # Static HTTP hosts must serve the aliases as database bytes.
                for database in ('db', 'files'):
                    for signature in ('', '.sig'):
                        alias = repo / f'{repo_name}.{database}{signature}'
                        if alias.is_symlink():
                            alias.unlink()
                        if not alias.exists():
                            shutil.copyfile(repo / f'{repo_name}.{database}.tar.gz{signature}', alias)
        elif fmt == 'apt':
            index = run('apt-ftparchive', 'packages', '.', capture=True)
            (repo / 'Packages').write_bytes(index)
            (repo / 'Packages.gz').write_bytes(gzip.compress(index, mtime=0))
            release = run('apt-ftparchive', '-o', f'APT::FTPArchive::Release::Origin={origin}',
                          'release', '.', capture=True)
            (repo / 'Release').write_bytes(release)
            run(*gpg, '--clearsign', '--output', 'InRelease', 'Release')
            run(*gpg, '--armor', '--detach-sign', '--output', 'Release.gpg', 'Release')
        else:
            for package in packages:
                run('rpmsign', '--define', '_openpgp_sign gpg', '--define',
                    '_openpgp_sign_id ' + fingerprint, '--addsign', package)
            run('createrepo_c', '.')
            run(*gpg, '--armor', '--detach-sign', 'repodata/repomd.xml')
        repo.rename(destination)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path, help='build manifest, or an exact direct session package with --package-sha256')
    parser.add_argument('destination', type=Path, help='new directory for this repository snapshot')
    parser.add_argument('fingerprint')
    parser.add_argument('--package-sha256', help='checksum from the verified direct session build')
    options = parser.parse_args()
    if options.package_sha256 is not None:
        generate_native(options.source.absolute(), options.destination.resolve(), options.fingerprint, options.package_sha256)
    else:
        generate(options.source.resolve(), options.destination.resolve(), options.fingerprint)
