#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Chromium's sandbox decision (web_session.sandbox_policy) and explicit, isolated GIO URI dispatch."""
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

SHELL = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SHELL))
from web_session import (address, engine_arguments, namespaces_available, sandbox_impossible, sandbox_policy,
                         setuid_helper, tracer)


def check_probe(root):
    """The namespace probe answers for this very process, and the setuid helper must really be setuid root."""
    assert namespaces_available() in (True, False)
    plain = root / 'chrome-sandbox'
    plain.write_text('')
    plain.chmod(0o755)
    assert setuid_helper((str(plain), str(root / 'absent'))) is None
    # Chromium's arguments: the PC keeps site isolation, the phone keeps the Recovery's choice; the sandbox
    # is never switched off by an argument unless the decision says so; host rules only from the test hook.
    desktop = engine_arguments('/chromium', '/p', '/c', False, environ={})
    phone = engine_arguments('/chromium', '/p', '/c', True, environ={})
    assert not any('site-isolation' in a or 'site-per-process' in a or 'IsolateOrigins' in a for a in desktop), desktop
    assert '--disable-site-isolation-trials' in phone
    assert '--no-sandbox' not in desktop + phone
    assert '--no-sandbox' in engine_arguments('/chromium', '/p', '/c', True, sandboxed=False, environ={})
    assert not any(a.startswith('--host-resolver-rules') for a in desktop)
    rules = engine_arguments('/chromium', '/p', '/c', False, environ={
        'MAINLINE_SHELL_BROWSER_HOST_RULES': 'MAP * ~NOTFOUND, EXCLUDE 127.0.0.1'})
    assert '--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1' in rules
    hostile = engine_arguments('/chromium', '/p', '/c', False, environ={
        'MAINLINE_SHELL_BROWSER_HOST_RULES': 'x --no-sandbox'})
    assert not any(a.startswith('--host-resolver-rules') for a in hostile) and '--no-sandbox' not in hostile
    assert '--remote-debugging-pipe' in desktop and '--remote-debugging-port' not in ' '.join(desktop)
    assert desktop[-1] == '--user-data-dir=/p'
    return 9


def check_preview(root):
    """Chromium loses its sandbox only in the Android preview's PRoot guest, where no namespace starts."""
    status = root / 'status'
    proc = root / 'proc'
    for pid, name in ((4321, 'proot'), (77, 'strace')):
        (proc / str(pid)).mkdir(parents=True)
        (proc / str(pid) / 'comm').write_text(name + '\n')
    status.write_text('Name:\tpython3\nTracerPid:\t4321\nUid:\t1000\t1000\n')
    assert tracer(status, proc) == 'proot'
    status.write_text('Name:\tpython3\nTracerPid:\t77\n')
    assert tracer(status, proc) == 'strace'
    status.write_text('Name:\tpython3\nTracerPid:\t0\n')
    assert tracer(status, proc) == ''
    status.write_text('Name:\tpython3\nTracerPid:\t999\n')   # the tracer's name cannot be read
    assert tracer(status, proc) == ''
    assert tracer(root / 'absent', proc) == ''

    preview = {'MAINLINE_SHELL_ANDROID_PREVIEW': '1'}
    # (environment, tracer, user namespaces, setuid helper, expected decision)
    scenarios = [
        (preview, 'proot', False, None, 'unsandboxed-preview'),
        (preview, 'proot', False, '/usr/lib/chromium/chrome-sandbox', 'unsandboxed-preview'),
        (preview, 'proot', True, None, 'sandboxed'),          # a guest with namespaces keeps the sandbox
        (preview, '', False, None, 'denied'),                 # the variable alone proves nothing
        (preview, '', False, '/helper', 'sandboxed'),
        (preview, 'strace', False, None, 'denied'),           # another tracer is not PRoot
        ({}, 'proot', False, None, 'denied'),                 # PRoot outside the preview session
        ({'MAINLINE_SHELL_ANDROID_PREVIEW': '0'}, 'proot', False, None, 'denied'),
        ({}, '', True, None, 'sandboxed'),
        ({}, '', False, '/helper', 'sandboxed'),              # Chromium's own setuid sandbox
        ({}, '', False, None, 'denied'),                      # an ordinary system's refusal stays a refusal
    ]
    for environment, traced_by, namespaces, helper, expected in scenarios:
        log = io.StringIO()
        decision = sandbox_policy(dict(environment), namespaces=lambda: namespaces, helper=lambda: helper,
                                  traced=lambda: traced_by, log=log)
        assert decision == expected, (environment, traced_by, namespaces, helper, decision)
        written = log.getvalue()
        if expected == 'unsandboxed-preview':
            # Stated in the log, with the reason.
            assert 'sandbox is OFF' in written and 'PRoot' in written, written
        elif expected == 'denied':
            assert 'sandbox cannot start' in written, written
        else:
            assert not written, written
    assert sandbox_impossible(preview, namespaces=lambda: False, traced=lambda: 'proot')
    assert sandbox_impossible({}, namespaces=lambda: False, traced=lambda: 'proot') == ''
    # Unpatched, on the system this test runs on: only a real PRoot tracer can switch the sandbox off.
    assert sandbox_impossible(dict(os.environ, MAINLINE_SHELL_ANDROID_PREVIEW='1')) == '' or tracer() == 'proot'
    return len(scenarios)


def check_dispatch(root, binary):
    assert address('browser search') == 'https://www.google.com/search?q=browser+search'
    assert address('example.test/page') == 'https://example.test/page'
    for local in ('[::1]', '[fd00::7]:8443/private?q=1#heading', '[fe80::1%25wlan0]/status'):
        assert address(local) == 'https://' + local
    assert address('[release notes]') == 'https://www.google.com/search?q=%5Brelease+notes%5D'
    for name in ('runtime', 'config', 'home', 'empty', 'cache'):
        (root/name).mkdir(mode=0o700)
    apps = root/'data/applications'
    apps.mkdir(parents=True)
    env = dict(os.environ, HOME=str(root/'home'), XDG_RUNTIME_DIR=str(root/'runtime'),
               XDG_CONFIG_HOME=str(root/'config'), XDG_CONFIG_DIRS=str(root/'empty'),
               XDG_DATA_HOME=str(root/'data'), XDG_DATA_DIRS=str(root/'empty'),
               XDG_CACHE_HOME=str(root/'cache'), MAINLINE_SHELL_LIBDIR=str(SHELL),
               MAINLINE_SHELL_SESSION='0', DBUS_SESSION_BUS_ADDRESS='unix:path='+str(root/'no-bus'))
    env.pop('MAINLINE_SHELL_HELPER', None)
    def request(text):
        proc = subprocess.run([sys.executable, '-B', SHELL/'desktop.py', 'open-browser', '--', text],
                              env=env, capture_output=True, text=True, timeout=8)
        return json.loads(proc.stdout)
    assert request('file:///etc/hosts')['error']['code'] == 'INVALID_ADDRESS'
    for invalid in ('[::1', '[::1]extra', '[::1]:65536', 'http://[::1]:bad',
                    'https://example.test:99999', 'https://bad host.example/'):
        assert request(invalid)['error']['code'] == 'INVALID_ADDRESS', invalid
    assert request('https://user:secret@example.test/')['error']['code'] == 'INVALID_ADDRESS'
    assert request('https://example.test/')['error']['code'] == 'APP_UNAVAILABLE'

    receipt = root/'handler-argv.json'
    receiver = root/'receiver.py'
    receiver.write_text("import json, pathlib, sys\npathlib.Path(sys.argv[1]).write_text(json.dumps(sys.argv[2:]))")
    (apps/'org.test.Browser.desktop').write_text(
        f'[Desktop Entry]\nType=Application\nName=Test Browser\nExec={sys.executable} {receiver} {receipt} %u\n'
        'MimeType=x-scheme-handler/http;x-scheme-handler/https;\n')
    (root/'config/mimeapps.list').write_text('[Default Applications]\nx-scheme-handler/https=org.test.Browser.desktop;\n')
    local = '[fd00::7]:8443/a?x=1&y=two'
    expected = 'https://' + local
    if binary:
        blocked = root/'blocked.py'
        blocked.write_text('raise SystemExit(78)\n')
        subprocess.run([binary, '--browser-fallback', blocked], check=True, env=env, timeout=20)
    else:
        response = request(local)
        assert response['ok'] and response['app_id'] == 'org.test.Browser.desktop', response
    deadline = time.monotonic()+5
    while not receipt.exists() and time.monotonic()<deadline:
        time.sleep(.02)
    assert json.loads(receipt.read_text()) == [expected]


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(prefix='mainline-browser-probe-') as name:
        cases = check_probe(Path(name))
    with tempfile.TemporaryDirectory(prefix='mainline-browser-preview-') as name:
        preview_cases = check_preview(Path(name))
    with tempfile.TemporaryDirectory(prefix='mainline-browser-policy-') as name:
        check_dispatch(Path(name), sys.argv[1] if len(sys.argv)>1 else None)
    print(json.dumps({'sandbox_probe_cases': cases, 'preview_sandbox_cases': preview_cases,
                      'gio_uri_readback': True, 'invalid_uri_rejected': True,
                      'missing_handler_reported': True, 'c_fallback_button': len(sys.argv)>1}))
