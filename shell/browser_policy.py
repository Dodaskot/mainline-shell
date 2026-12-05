# SPDX-License-Identifier: MIT
"""HTTP address handling and the native Linux WebKit sandbox startup check."""
import os
from pathlib import Path
import re
import subprocess
import sys
from urllib.parse import quote_plus, urlsplit


def address(text):
    text = text.strip()
    if not text or len(text) > 2048 or any(ord(c) < 32 for c in text):
        raise ValueError('Enter an address or search')
    # A bracketed IPv6 destination without a scheme belongs in the address
    # handler too. Sending a local address and its path to a search leaks both.
    if (re.match(r'^\[[0-9a-fA-F.]*:', text) or
            re.fullmatch(r'(?:localhost|[\w-]+(?:\.[\w-]+)+)(?::\d+)?(?:[/?#][^\s]*)?', text)):
        text = 'https://' + text
    parts = urlsplit(text)
    if parts.scheme in ('http', 'https'):
        authority = parts.netloc
        if (not parts.hostname or parts.username is not None or any(c.isspace() for c in authority) or
                (authority.startswith('[') and not re.fullmatch(r'\[[^\]]+\](?::[0-9]+)?', authority))):
            raise ValueError('Enter an HTTP or HTTPS address')
        # urlsplit defers validation of nonnumeric and out-of-range ports.
        _ = parts.port
        return text
    if parts.scheme:
        raise ValueError('Enter an HTTP or HTTPS address')
    return 'https://www.google.com/search?q=' + quote_plus(text)


SANDBOX_OVERRIDE = 'WEBKIT_DISABLE_SANDBOX_THIS_IS_DANGEROUS'


def sandbox_probe():
    """Start the namespaces WebKit's sandbox needs. Returns (exit status or None, stderr lines)."""
    # WebKit's D-Bus proxy needs these namespaces even before the first page
    # loads. Bubblewrap creates its user namespace implicitly when required,
    # just as it does when WebKit starts the proxy.
    args = ['/usr/bin/bwrap', '--unshare-uts', '--unshare-pid', '--unshare-ipc',
            '--die-with-parent', '--ro-bind', '/', '/', '--dev', '/dev',
            '--proc', '/proc', '--tmpfs', '/tmp', '--chdir', '/', '--clearenv',
            '--', '/usr/bin/true']
    try:
        result = subprocess.run(args, env=dict(os.environ, LC_ALL='C'),
                                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                stderr=subprocess.PIPE, timeout=4, check=False)
    except FileNotFoundError:
        return None, [b'bwrap: not installed']
    except (OSError, subprocess.TimeoutExpired) as error:
        return None, [f'bwrap: {error}'.encode()]
    return result.returncode, result.stderr.splitlines()


def sandbox_permission_denied():
    if Path('/.flatpak-info').exists():
        return False
    status, lines = sandbox_probe()
    if status is None or status == 0:
        return False
    setup = (b'bwrap: Creating new namespace failed:', b'bwrap: unshare user ns:',
             b'bwrap: unshare pid ns:', b'bwrap: setting up uid map:',
             b'bwrap: setting up gid map:', b'bwrap: Failed to make / slave:',
             b'bwrap: Failed to mount tmpfs:', b'bwrap: setting up newroot bind:',
             b"bwrap: Can't mount proc on ", b"bwrap: Can't mount devpts on ")
    return any(line.startswith((b'bwrap: No permissions to create a new namespace',
                                b'bwrap: No permissions to create new namespace')) or
               (line.startswith(setup) and line.endswith((b'Permission denied', b'Operation not permitted')))
               for line in lines)


def tracer(status=Path('/proc/self/status'), proc=Path('/proc')):
    """The command name of the process that traces this one, '' when none does."""
    try:
        fields = dict(line.split(':', 1) for line in status.read_text().splitlines() if ':' in line)
        pid = int(fields.get('TracerPid', '0'))
        return (proc / str(pid) / 'comm').read_text().strip() if pid > 0 else ''
    except (OSError, ValueError):
        return ''


def sandbox_impossible(environ=None):
    """Why WebKit's sandbox cannot exist here, or '' where it can or must.

    The Android preview runs the shell as a PRoot guest inside the Termux app
    (shell/preview/termux.sh). PRoot is a ptrace path translator, not a kernel
    container: its guest has no user namespaces and no working bubblewrap, so
    WebKit's sandbox launcher and its xdg-dbus-proxy exit before the first page
    ("Failed to fully launch dbus-proxy: Child process exited with code 1").
    There the Browser may run WebKit without that sandbox, and only there:

    - the session must be the Android preview (termux.sh sets the variable),
    - the kernel must report PRoot as this process's tracer (a variable alone
      proves nothing), and
    - the namespaces must really fail to start, so a guest that gains them
      keeps the sandbox.

    The risk, stated plainly: web content then runs in processes that hold the
    preview user's whole guest (its files, its session bus), not in WebKit's
    empty namespaces. A compromised page process is contained only by Android's
    own application sandbox around Termux. Every other system keeps the
    sandbox, and one whose policy refuses it still gets no Browser (exit 78).
    """
    environ = os.environ if environ is None else environ
    if environ.get('MAINLINE_SHELL_ANDROID_PREVIEW') != '1' or tracer() != 'proot':
        return ''
    status, lines = sandbox_probe()
    if status == 0:
        return ''
    detail = next((line.decode(errors='replace').strip() for line in lines if line.strip()), f'bwrap exited with {status}')
    return f'PRoot guest of the Android preview without user namespaces ({detail})'


def sandbox_policy(environ=None):
    """Apply the startup decision to ENVIRON: 'sandboxed', 'unsandboxed-preview' or 'denied'."""
    environ = os.environ if environ is None else environ
    reason = sandbox_impossible(environ)
    if reason:
        environ[SANDBOX_OVERRIDE] = '1'
        print(f'Mainline Browser: WebKit sandbox and xdg-dbus-proxy are OFF: {reason}. '
              'Pages run with the rights of this preview user.', file=sys.stderr, flush=True)
        return 'unsandboxed-preview'
    # An inherited override never weakens an ordinary system.
    if environ.pop(SANDBOX_OVERRIDE, None) is not None:
        print(f'Mainline Browser: ignoring {SANDBOX_OVERRIDE}: the WebKit sandbox stays on.',
              file=sys.stderr, flush=True)
    return 'denied' if sandbox_permission_denied() else 'sandboxed'
