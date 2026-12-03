# SPDX-License-Identifier: MIT
"""HTTP address handling and the native Linux WebKit sandbox startup check."""
import os
from pathlib import Path
import re
import subprocess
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


def sandbox_permission_denied():
    if Path('/.flatpak-info').exists():
        return False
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
    except (OSError, subprocess.TimeoutExpired):
        return False
    if result.returncode == 0:
        return False
    setup = (b'bwrap: Creating new namespace failed:', b'bwrap: unshare user ns:',
             b'bwrap: unshare pid ns:', b'bwrap: setting up uid map:',
             b'bwrap: setting up gid map:', b'bwrap: Failed to make / slave:',
             b'bwrap: Failed to mount tmpfs:', b'bwrap: setting up newroot bind:',
             b"bwrap: Can't mount proc on ", b"bwrap: Can't mount devpts on ")
    return any(line.startswith((b'bwrap: No permissions to create a new namespace',
                                b'bwrap: No permissions to create new namespace')) or
               (line.startswith(setup) and line.endswith((b'Permission denied', b'Operation not permitted')))
               for line in result.stderr.splitlines())
