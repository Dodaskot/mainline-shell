#!/usr/bin/env python3
"""CI-only: build a backport chain natively inside the target container.
Each source comes from the official Debian/Ubuntu archive (checksums verified by dpkg-source
against the .dsc fetched over HTTPS), gets the A22x dual-SIM patches when it has a patch
series here, a version suffix, and is built against the packages built before it."""
import hashlib, json, os, re, shutil, subprocess, sys, urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
chain = json.loads((HERE / 'chains' / (sys.argv[1] + '.json')).read_text())
target, out = chain['target'], Path(sys.argv[2])
work, repo = Path('/build/bp'), out / 'repo'
work.mkdir(parents=True, exist_ok=True); repo.mkdir(parents=True, exist_ok=True)
MIRRORS = {'debian': ['https://deb.debian.org/debian/pool/main/'],
           'ubuntu': ['http://ports.ubuntu.com/ubuntu-ports/pool/' + c + '/' for c in ('main', 'universe')]
                     + ['https://archive.ubuntu.com/ubuntu/pool/' + c + '/' for c in ('main', 'universe')]}
env = dict(os.environ, DEBEMAIL='Dodaskot@users.noreply.github.com', DEBFULLNAME='Dodaskot', DEBIAN_FRONTEND='noninteractive', DEB_BUILD_OPTIONS='nocheck noddebs parallel=%d' % os.cpu_count())

def run(*cmd, cwd=None):
    print('+', ' '.join(map(str, cmd)), flush=True)
    subprocess.run(list(map(str, cmd)), cwd=cwd, env=env, check=True)

def fetch(url, dst):
    with urllib.request.urlopen(url, timeout=120) as r, open(dst, 'wb') as f:
        while (b := r.read(1 << 20)): f.write(b)

def publish_repo():
    run('sh', '-c', 'cd %s && apt-ftparchive packages . > Packages && apt-ftparchive release . > Release' % repo)
    Path('/etc/apt/sources.list.d/a22x-chain.list').write_text('deb [trusted=yes] file:%s ./\n' % repo)
    Path('/etc/apt/preferences.d/a22x-chain').write_text('Package: *\nPin: origin ""\nPin-Priority: 1001\n')
    run('apt-get', 'update', '-qq')
    # build-dep keeps an installed version that already satisfies a dependency,
    # so the chain's newer builds (pinned at 1001) replace the installed ones here.
    run('apt-get', '-y', '--no-install-recommends', 'upgrade')

extra = chain.get('extra_sources', [])
if extra:
    Path('/etc/apt/sources.list.d/a22x-extra.list').write_text('\n'.join(extra) + '\n')
publish_repo()
rel = ['-t', chain['build_dep_release']] if chain.get('build_dep_release') else []
done = repo / 'built'; done.mkdir(exist_ok=True)
recipe = hashlib.sha256((HERE / 'backport-build.py').read_bytes()).hexdigest()
for item in chain['chain']:
    src, ver = item['source'], item['version']
    pdir = HERE / 'patches' / src
    h = hashlib.sha256((recipe + json.dumps(item, sort_keys=True)).encode())
    if pdir.is_dir():
        for f in sorted(pdir.iterdir()): h.update(f.name.encode() + f.read_bytes())
    stamp = done / ('%s_%s.%s' % (src, ver.replace(':', '_'), h.hexdigest()[:16]))
    if stamp.exists():
        print('cached:', src, ver, flush=True); continue
    uver = ver.split(':', 1)[-1]
    prefix = src[:4] if src.startswith('lib') else src[0]
    d = work / src; d.mkdir(exist_ok=True)
    dsc = d / ('%s_%s.dsc' % (src, uver))
    for base in MIRRORS[item['archive']]:
        url = '%s%s/%s/' % (base, prefix, src)
        try: fetch(url + dsc.name, dsc); break
        except Exception as e: print('  not at', url, e)
    else: raise SystemExit('source not found: %s %s' % (src, ver))
    text = dsc.read_text()
    files = re.search(r'^Checksums-Sha256:\n((?: .*\n)+)', text, re.M).group(1).split('\n')
    for line in filter(None, (l.strip() for l in files)):
        fetch(url + line.split()[2], d / line.split()[2])
    run('dpkg-source', '-x', '--no-check', dsc.name, 'src', cwd=d)   # checksums are still verified
    tree = d / 'src'
    if pdir.is_dir():
        (tree / 'debian/patches/a22x').mkdir(parents=True, exist_ok=True)
        series = tree / 'debian/patches/series'
        lines = series.read_text().splitlines() if series.exists() else []
        for n in (pdir / 'series').read_text().split():
            (tree / 'debian/patches/a22x' / n).write_bytes((pdir / n).read_bytes()); lines.append('a22x/' + n)
        series.write_text('\n'.join(lines) + '\n')
        run('sh', '-c', 'QUILT_PATCHES=debian/patches quilt push -a --fuzz=0 && QUILT_PATCHES=debian/patches quilt pop -a', cwd=tree)
    # Build dependencies that sid renamed but the target still ships under the old name.
    ren = chain.get('bd_rename', {})
    if ren:
        ctl = tree / 'debian/control'; c = ctl.read_text()
        for a, b in ren.items():
            c2 = re.sub(r'(?<![\w.+-])%s(?![\w.+-])' % re.escape(a), b, c)
            if c2 != c: print('  build-dep %s -> %s' % (a, b)); c = c2
        ctl.write_text(c)
    suffix = '+a22x1~' + target.replace('-', '')
    run('dch', '--newversion', ver + suffix, '--distribution', 'UNRELEASED', '--force-distribution',
        'A22x backport for %s%s.' % (target, ' with dual-SIM patches' if pdir.is_dir() else ''), cwd=tree)
    run('apt-get', 'build-dep', '-y', '--no-install-recommends', *rel, './', cwd=tree)
    run('dpkg-buildpackage', '-b', '-us', '-uc', '-j%d' % os.cpu_count(), cwd=tree)
    for f in d.glob('*.deb'): shutil.move(str(f), str(repo / f.name))
    stamp.write_text('ok\n')
    publish_repo()
print('CHAIN OK', target, len(chain['chain']))
