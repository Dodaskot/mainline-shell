#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Browser startup denial and explicit, isolated GIO URI dispatch."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from unittest.mock import patch

SHELL = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SHELL))
from browser_policy import (SANDBOX_OVERRIDE, address, sandbox_impossible, sandbox_permission_denied,
                            sandbox_policy, tracer)


def check_probe():
    scenarios = [
        (False, 1, b'bwrap: setting up uid map: Permission denied', True),
        (False, 1, b'bwrap: Creating new namespace failed: Operation not permitted', True),
        (False, 1, b'bwrap: No permissions to create new namespace', True),
        (False, 1, b'bwrap: No permissions to create a new namespace, likely because the kernel does not allow '
                   b'non-privileged user namespaces.', True),
        (False, 1, b"bwrap: Can't mount proc on /newroot/proc: Operation not permitted", True),
        (False, 1, b"bwrap: Can't open source /usr: Permission denied", False),
        (False, 1, b'bwrap: Creating new namespace failed: No space left on device', False),
        (False, -6, b'Failed to fully launch dbus-proxy: Child process exited with code 1', False),
        (False, 1, b'bwrap: execvp /usr/bin/true: Permission denied', False),
        (False, 0, b'', False),
        (False, 1, b'bwrap: execvp /usr/bin/true: No such file or directory', False),
        (True, 1, b'bwrap: setting up uid map: Permission denied', False),
    ]
    for flatpak, code, error, expected in scenarios:
        result = subprocess.CompletedProcess([], code, stderr=error)
        with patch('browser_policy.Path.exists', return_value=flatpak), \
             patch('browser_policy.subprocess.run', return_value=result) as run:
            assert sandbox_permission_denied() == expected
            if not flatpak:
                argv = run.call_args.args[0]
                assert argv[0] == '/usr/bin/bwrap' and argv[-2:] == ['--', '/usr/bin/true']
                assert {'--unshare-uts', '--unshare-pid', '--unshare-ipc', '--proc', '--dev'} <= set(argv)
                assert '--unshare-user' not in argv and '--unshare-all' not in argv
            else:
                run.assert_not_called()
    return len(scenarios)


def check_preview(root):
    """WebKit loses its sandbox only in the Android preview's PRoot guest, where no namespace starts."""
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

    refused = subprocess.CompletedProcess([], 1, stderr=b'bwrap: Creating new namespace failed: Invalid argument\n')
    denied = subprocess.CompletedProcess([], 1, stderr=b'bwrap: setting up uid map: Permission denied\n')
    works = subprocess.CompletedProcess([], 0, stderr=b'')
    preview = {'MAINLINE_SHELL_ANDROID_PREVIEW': '1'}
    # (environment, tracer, bwrap result or error, expected decision)
    scenarios = [
        (preview, 'proot', refused, 'unsandboxed-preview'),
        (preview, 'proot', denied, 'unsandboxed-preview'),
        (preview, 'proot', FileNotFoundError('bwrap'), 'unsandboxed-preview'),
        (preview, 'proot', works, 'sandboxed'),              # a guest with namespaces keeps the sandbox
        (preview, '', refused, 'sandboxed'),                 # the variable alone proves nothing
        (preview, '', denied, 'denied'),
        (preview, 'strace', refused, 'sandboxed'),           # another tracer is not PRoot
        ({}, 'proot', refused, 'sandboxed'),                 # PRoot outside the preview session
        ({'MAINLINE_SHELL_ANDROID_PREVIEW': '0'}, 'proot', denied, 'denied'),
        ({}, '', works, 'sandboxed'),
        ({}, '', denied, 'denied'),                          # an ordinary system's refusal stays a refusal
        ({SANDBOX_OVERRIDE: '1'}, '', works, 'sandboxed'),   # an inherited override is dropped
        ({SANDBOX_OVERRIDE: '1'}, '', denied, 'denied'),
    ]
    for environment, traced_by, outcome, expected in scenarios:
        environ = dict(environment)
        run = {'side_effect': outcome} if isinstance(outcome, Exception) else {'return_value': outcome}
        with patch('browser_policy.Path.exists', return_value=False), \
             patch('browser_policy.tracer', return_value=traced_by), \
             patch('browser_policy.subprocess.run', **run), \
             patch('browser_policy.sys.stderr') as log:
            decision = sandbox_policy(environ)
            written = ''.join(call.args[0] for call in log.write.call_args_list)
        assert decision == expected, (environment, traced_by, outcome, decision)
        if expected == 'unsandboxed-preview':
            # Stated in the log, with the reason the probe gave.
            assert environ[SANDBOX_OVERRIDE] == '1'
            assert 'sandbox and xdg-dbus-proxy are OFF' in written and 'PRoot' in written, written
        else:
            assert SANDBOX_OVERRIDE not in environ, (environment, environ)
            assert ('ignoring' in written) == (SANDBOX_OVERRIDE in environment), written
    with patch('browser_policy.tracer', return_value='proot'), \
         patch('browser_policy.subprocess.run', return_value=refused):
        assert 'Invalid argument' in sandbox_impossible(preview)
        assert sandbox_impossible({}) == ''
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
    cases = check_probe()
    with tempfile.TemporaryDirectory(prefix='mainline-browser-preview-') as name:
        preview_cases = check_preview(Path(name))
    with tempfile.TemporaryDirectory(prefix='mainline-browser-policy-') as name:
        check_dispatch(Path(name), sys.argv[1] if len(sys.argv)>1 else None)
    print(json.dumps({'sandbox_probe_cases': cases, 'preview_sandbox_cases': preview_cases,
                      'gio_uri_readback': True, 'invalid_uri_rejected': True,
                      'missing_handler_reported': True, 'c_fallback_button': len(sys.argv)>1}))
