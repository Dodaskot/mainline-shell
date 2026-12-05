# SPDX-License-Identifier: MIT
"""Receive the page engine's files privately, then publish completed files into XDG Downloads.

Chromium (web_session.py) writes each download under its GUID into one private staging
directory inside Downloads (Browser.setDownloadBehavior allowAndName). Only a finished
regular file leaves it, renamed without replacing anything into the user's Downloads; a
canceled or interrupted one is removed. Nothing is ever written outside that folder.
"""
from contextlib import ExitStack
import fcntl
import os
from pathlib import Path
import re
import stat
import unicodedata
import uuid

from files import no_replace

DIRECTORY = os.O_DIRECTORY | os.O_CLOEXEC | os.O_RDONLY | os.O_NOFOLLOW
STAGE = re.compile(r'^\.mainline-browser-part-[0-9a-f]{32}$')
GUID = re.compile(r'^[0-9A-Za-z-]{8,64}$')
MAX_ACTIVE = 64


def name_for(suggested):
    raw = unicodedata.normalize('NFC', (suggested or '').replace('\\', '/').rsplit('/', 1)[-1])
    raw = ''.join(c if c.isprintable() else '_' for c in raw).strip(' .') or 'download'
    return raw.encode()[:190].decode('utf-8', 'ignore') or 'download'


def downloads_directory(environ=None, home=None):
    """XDG_DOWNLOAD_DIR from user-dirs.dirs, as GLib reads it; ~/Downloads otherwise."""
    environ = os.environ if environ is None else environ
    home = Path(home or Path.home())
    config = Path(environ.get('XDG_CONFIG_HOME') or home / '.config')
    try:
        for line in (config / 'user-dirs.dirs').read_text(encoding='utf-8').splitlines():
            match = re.fullmatch(r'\s*XDG_DOWNLOAD_DIR\s*=\s*"(.*)"\s*', line)
            if match:
                value = match[1].replace('$HOME', str(home))
                if value.startswith('/') and Path(value) != home:
                    return Path(value)
    except (OSError, UnicodeDecodeError):
        pass
    return home / 'Downloads'


def cleanup(parent, fd, stage):
    # Only regular files the engine wrote; an unrecognized entry keeps the directory.
    for name in os.listdir(fd):
        try:
            if stat.S_ISREG(os.stat(name, dir_fd=fd, follow_symlinks=False).st_mode):
                os.unlink(name, dir_fd=fd)
        except OSError:
            pass
    try:
        os.rmdir(stage, dir_fd=parent)
    except OSError:
        pass


class Stage:
    """The private directory the engine downloads into, locked for this session."""

    def __init__(self, path):
        self.name = '.mainline-browser-part-' + uuid.uuid4().hex
        path.mkdir(mode=0o700, parents=True, exist_ok=True)
        with ExitStack() as undo:
            self.parent = os.open(path, DIRECTORY)
            undo.callback(os.close, self.parent)
            fcntl.flock(self.parent, fcntl.LOCK_EX)
            os.mkdir(self.name, 0o700, dir_fd=self.parent)
            undo.callback(os.rmdir, self.name, dir_fd=self.parent)
            self.fd = os.open(self.name, DIRECTORY, dir_fd=self.parent)
            undo.callback(os.close, self.fd)
            fcntl.flock(self.fd, fcntl.LOCK_EX)
            self.path = str(path / self.name)
            fcntl.flock(self.parent, fcntl.LOCK_UN)
            undo.pop_all()  # close() owns both descriptors and the staging directory.

    def publish(self, part, suggested):
        fd = os.open(part, os.O_RDONLY | os.O_NOFOLLOW | os.O_CLOEXEC, dir_fd=self.fd)
        try:
            if not stat.S_ISREG(os.fstat(fd).st_mode):
                raise ValueError('The completed download is not a regular file')
            os.fsync(fd)
        finally:
            os.close(fd)
        base = Path(name_for(suggested))
        for n in range(10000):
            candidate = base.name if not n else f'{base.stem} ({n}){base.suffix}'
            try:
                no_replace(self.fd, part, self.parent, candidate)
            except FileExistsError:
                continue
            os.fsync(self.parent)
            return candidate
        raise FileExistsError('No available filename for this download')

    def discard(self, part):
        try:
            os.unlink(part, dir_fd=self.fd)
        except OSError:
            pass

    def close(self):
        try:
            cleanup(self.parent, self.fd, self.name)
        finally:
            os.close(self.fd)
            os.close(self.parent)


class Downloads:
    """The engine's download events (Browser.downloadWillBegin / downloadProgress) as the renderer's
    P (progress), Y (a finished file's name) and S (a note) messages."""

    def __init__(self, send, path=None):
        self.send = send
        self.path = Path(path or downloads_directory()).resolve()
        self.stage = None
        self.active = {}  # guid -> [suggested name, percent or None]
        self.last = None
        self.clean_interrupted()

    def directory(self):
        """Where the engine writes; made on first use."""
        if self.stage is None:
            self.stage = Stage(self.path)
        return self.stage.path

    def clean_interrupted(self):
        try:
            parent = os.open(self.path, DIRECTORY)
        except OSError:
            return
        try:
            try:
                fcntl.flock(parent, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                return
            for name in os.listdir(parent):
                if not STAGE.fullmatch(name):
                    continue
                try:
                    fd = os.open(name, DIRECTORY, dir_fd=parent)
                except OSError:
                    continue
                try:
                    st = os.fstat(fd)
                    if st.st_uid == os.geteuid() and stat.S_IMODE(st.st_mode) == 0o700:
                        fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                        cleanup(parent, fd, name)
                except OSError:
                    pass
                finally:
                    os.close(fd)
        finally:
            os.close(parent)

    def progress(self):
        values = [value for _, value in self.active.values()]
        if not values:
            value = ''
        elif None in values:
            value = '-'
        else:
            value = str(min(values))
        if value != self.last:
            self.send('P' + value)
            self.last = value

    def begin(self, guid, suggested):
        if not isinstance(guid, str) or not GUID.fullmatch(guid) or guid in self.active or len(self.active) >= MAX_ACTIVE:
            return
        self.active[guid] = [str(suggested or '')[:400], None]
        self.progress()

    def advance(self, guid, received, total):
        if guid not in self.active:
            return
        valid = isinstance(total, (int, float)) and isinstance(received, (int, float)) and total > 0
        self.active[guid][1] = min(100, max(0, int(received * 100 // total))) if valid else None
        self.progress()

    def finish(self, guid, completed):
        if guid not in self.active:
            return
        suggested, _ = self.active.pop(guid)
        self.progress()
        if not completed:
            if self.stage:
                self.stage.discard(guid)
            self.send('SDownload canceled')
            return
        try:
            name = self.stage.publish(guid, suggested)
        except (AttributeError, OSError, ValueError):
            if self.stage:
                self.stage.discard(guid)
            self.send('SCould not save the download')
        else:
            self.send('Y' + name)
            self.send('SDownloads')

    def close(self):
        self.active.clear()
        if self.stage is not None:
            stage, self.stage = self.stage, None
            stage.close()
