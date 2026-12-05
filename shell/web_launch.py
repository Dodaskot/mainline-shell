#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Start the Mainline Shell browser's Chromium session for the renderer (ui/web_ui.h, web_start).

The Recovery's web_launch.py mounts a verified engine into a private namespace and drops to an
unprivileged user. In a user session the system's Chromium is already installed and the user is
already unprivileged, so this launcher keeps only what still applies: never as root, a private
umask, a profile only this user can read, Chromium's sandbox decided before the engine starts
(web_session.sandbox_policy), and the renderer's descriptors (fd 0 control, fd 5 frames, fd 6
frame messages) handed to web_session.run unchanged.
"""
import os
from pathlib import Path
import sys

LIBRARY = Path(__file__).resolve().parent
if str(LIBRARY) not in sys.path:
    sys.path.insert(0, str(LIBRARY))

# The renderer relies on this status for "The system denied browser sandbox setup".
SANDBOX_DENIED = 78


def data_home():
    value = os.environ.get('XDG_DATA_HOME', '')
    return Path(value) if value.startswith('/') else Path.home() / '.local/share'


def cache_home():
    value = os.environ.get('XDG_CACHE_HOME', '')
    return Path(value) if value.startswith('/') else Path.home() / '.cache'


def compositor_program():
    configured = os.environ.get('MAINLINE_SHELL_LIBDIR', '')
    # Installed beside this file; in a source tree it is built in ui/.
    for base in ((Path(configured),) if configured.startswith('/') else ()) + (LIBRARY, LIBRARY.parent / 'ui'):
        program = base / 'mainline-web-compositor'
        if os.access(program, os.X_OK):
            return str(program)
    return None


def main(argv):
    os.umask(0o077)
    if os.geteuid() == 0:
        sys.stderr.write('Mainline Browser: run the browser in a user session\n')
        return 1
    from browser_downloads import Downloads
    from browser_history import History
    from common import private_directory, ShellError
    import web_session

    mobile = '--mobile' in argv
    policy = web_session.sandbox_policy()
    if policy == 'denied':
        return SANDBOX_DENIED
    engine = web_session.engine_path()
    compositor = compositor_program()
    if engine is None or compositor is None:
        missing = 'Chromium' if engine is None else 'the browser compositor'
        try:
            os.write(0, f'SInstall {missing} to browse'.encode())
        except OSError:
            pass
        sys.stderr.write(f'Mainline Browser: {missing} is not installed\n')
        return 1
    try:
        profile = private_directory(data_home() / 'mainline-shell' / 'browser')
        engine_profile = private_directory(profile / 'chromium')
        cache = private_directory(cache_home() / 'mainline-shell' / 'browser')
    except (OSError, ShellError) as error:
        sys.stderr.write(f'Mainline Browser: {error}\n')
        return 1
    history = History(profile)
    downloads = Downloads(lambda message: os.write(0, message.encode()[:2080]))
    if policy != 'sandboxed':
        os.write(0, b'SThe browser sandbox is off in the Android preview')
    try:
        return web_session.run(engine, compositor, str(engine_profile), str(cache), mobile=mobile,
                               sandboxed=policy == 'sandboxed', history=history, downloads=downloads)
    finally:
        downloads.close()


if __name__ == '__main__':
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, RuntimeError, ValueError, KeyError) as exc:
        try:
            os.write(0, b'S' + str(exc).encode()[:96])
        except OSError:
            pass
        sys.stderr.write(f'Mainline Browser: {exc}\n')
        sys.exit(1)
