# SPDX-License-Identifier: MIT
"""Verify native Arch Desktop packages and select a user install for the next login."""

from contextlib import contextmanager
from dataclasses import dataclass
import fcntl
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import shutil
import stat
import subprocess
import tarfile
import tempfile
import time
from urllib.parse import urlsplit
from urllib.request import build_opener, HTTPRedirectHandler

from auth_policy import MAX_POLICY_BYTES, PolicyError, read_system_pam_policy


PACKAGE = "mainline-shell-desktop"
ARCH = "x86_64"
DEFAULT_SOURCE = "https://raw.githubusercontent.com/Dodaskot/mainline-shell/mainline-shell-packages/archlinux-desktop-amd64"
DATABASE = f"{PACKAGE}.db"
VERSION_FILE = "package-version"
VERSION = re.compile(r"(?:[0-9]+:)?[A-Za-z0-9][A-Za-z0-9_.+]*-[0-9]+(?:\.[0-9]+)*\Z")
DIGEST = re.compile(r"[a-fA-F0-9]{64}\Z")
SIGNATURE_LIMIT = 64 * 1024
DATABASE_LIMIT = 16 * 1024 * 1024
PACKAGE_LIMIT = 256 * 1024 * 1024
PAYLOAD_LIMIT = 512 * 1024 * 1024
METADATA_LIMIT = 256 * 1024
ENTRY_LIMIT = 20000
PAM_MEMBER = PurePosixPath("etc/pam.d/mainline-shell")
UNLOCK_MEMBER = PurePosixPath("usr/lib/mainline-shell/mainline-shell-unlock")
REQUIRED_EXECUTABLES = (
    "usr/bin/mainline-shell", "usr/bin/mainline-shell-session",
    "usr/lib/mainline-shell/mainline-shell", "usr/lib/mainline-shell/mainline-compositor",
    "usr/lib/mainline-shell/native-session-start",
)


class UpdateError(RuntimeError):
    """The signed channel or the user installation cannot complete an update."""


@dataclass(frozen=True)
class Channel:
    source: str
    keyring: Path
    local: Path | None


@dataclass(frozen=True)
class Candidate:
    version: str
    filename: str
    digest: str
    size: int


def _version(value):
    return value if VERSION.fullmatch(value) and len(value) <= 120 else ""


def _read_version(path):
    try:
        value = path.read_text(encoding="utf-8").strip()
    except FileNotFoundError:
        return ""
    if not _version(value):
        raise UpdateError(f"Invalid package version marker: {path}")
    return value


def _config_path():
    config = os.environ.get("XDG_CONFIG_HOME")
    base = Path(config) if config and Path(config).is_absolute() else Path.home() / ".config"
    return base / "mainline-shell" / "desktop-update.json"


def _install_root():
    return Path.home() / ".local" / "share" / "mainline-shell-installs"


def _is_https(url):
    parts = urlsplit(url)
    return parts.scheme == "https" and bool(parts.hostname) and parts.username is None and parts.password is None


def _channel():
    config = _config_path()
    try:
        settings = json.loads(config.read_text(encoding="utf-8"))
    except FileNotFoundError:
        try:
            release = platform.freedesktop_os_release()
        except OSError:
            return None
        family = {release.get("ID", ""), *release.get("ID_LIKE", "").split()}
        keyring = Path(__file__).with_name("desktop-update-keyring.gpg")
        if platform.machine() == ARCH and family & {"arch", "archarm", "manjaro", "archlinuxarm"} and keyring.is_file():
            return Channel(DEFAULT_SOURCE, keyring, None)
        return None
    if not isinstance(settings, dict) or not all(isinstance(settings.get(key), str) and settings[key]
                                                 for key in ("source", "keyring")):
        raise UpdateError(f"Set source and keyring in {config}.")
    source = settings["source"]
    keyring = Path(settings["keyring"]).expanduser()
    if not keyring.is_absolute() or not keyring.is_file():
        raise UpdateError(f"The pinned update keyring must be an existing absolute file: {keyring}")
    local = Path(source).expanduser()
    if local.is_absolute():
        if not local.is_dir():
            raise UpdateError(f"The update directory does not exist: {local}")
        return Channel(str(local), keyring, local)
    url = urlsplit(source)
    if not _is_https(source) or url.query or url.fragment:
        raise UpdateError("Set the update source to an absolute directory or an HTTPS repository URL.")
    return Channel(source.rstrip("/"), keyring, None)


class _HTTPSRedirect(HTTPRedirectHandler):
    def redirect_request(self, request, response, code, message, headers, new_url):
        if not _is_https(new_url):
            raise UpdateError("The update server redirected to an insecure URL.")
        return super().redirect_request(request, response, code, message, headers, new_url)


def _download(channel, name, target, limit):
    destination = target / name
    try:
        if channel.local:
            descriptor = os.open(channel.local / name, os.O_RDONLY | os.O_NONBLOCK)
            source = os.fdopen(descriptor, "rb")
        else:
            source = build_opener(_HTTPSRedirect()).open(f"{channel.source}/{name}", timeout=15)
        with source, destination.open("xb") as output:
            if channel.local and not stat.S_ISREG(os.fstat(source.fileno()).st_mode):
                raise UpdateError(f"The update asset is not a regular file: {name}")
            maximum_time = time.monotonic() + 180
            count = 0
            while chunk := source.read1(128 * 1024):
                count += len(chunk)
                if count > limit or time.monotonic() > maximum_time:
                    raise UpdateError(f"Update asset exceeded its size or time limit: {name}")
                output.write(chunk)
    except OSError as error:
        raise UpdateError(f"Could not read update asset {name}: {error}") from error
    return destination


def _verify_signature(path, signature, keyring, temporary):
    home = temporary / "gnupg"
    home.mkdir(mode=0o700, exist_ok=True)
    result = subprocess.run(["/usr/bin/gpgv", "--homedir", home, "--keyring", keyring, signature, path],
                            capture_output=True, text=True, timeout=15)
    if result.returncode:
        detail = result.stderr.strip().splitlines()
        raise UpdateError(f"Signature verification failed for {path.name}: {detail[-1] if detail else 'gpgv failed'}")


def _fields(text):
    fields = {}
    for block in text.strip().split("\n\n"):
        key, separator, value = block.partition("\n")
        if not separator or key in fields:
            raise UpdateError("Invalid signed Arch repository metadata.")
        fields[key] = value
    return fields


def _candidate(channel, temporary):
    database = _download(channel, DATABASE, temporary, DATABASE_LIMIT)
    signature = _download(channel, DATABASE + ".sig", temporary, SIGNATURE_LIMIT)
    _verify_signature(database, signature, channel.keyring, temporary)
    candidate = None
    total = 0
    with tarfile.open(database, mode="r|*") as archive:
        for count, member in enumerate(archive, 1):
            total += member.size
            if count > ENTRY_LIMIT or total > DATABASE_LIMIT:
                raise UpdateError("The signed Arch repository database is too large.")
            if not member.isfile() or not member.name.removeprefix("./").startswith(PACKAGE + "-") \
                    or PurePosixPath(member.name).name != "desc":
                continue
            if member.size > METADATA_LIMIT:
                raise UpdateError("The signed Arch package description is too large.")
            with archive.extractfile(member) as description:
                fields = _fields(description.read().decode("utf-8"))
            if fields.get("%NAME%") != PACKAGE or fields.get("%ARCH%") != ARCH:
                continue
            version = _version(fields.get("%VERSION%", ""))
            digest = fields.get("%SHA256SUM%", "")
            filename = fields.get("%FILENAME%", "")
            size = fields.get("%CSIZE%", "")
            # pacman preserves the epoch in metadata and omits it from the filename.
            filename_version = version.rsplit(":", 1)[-1]
            if (not version or not DIGEST.fullmatch(digest) or
                    filename != f"{PACKAGE}-{filename_version}-{ARCH}.pkg.tar.zst" or
                    not re.fullmatch(r"[0-9]{1,9}", size) or not 0 < int(size) <= PACKAGE_LIMIT):
                raise UpdateError("Invalid signed metadata for the native Arch Desktop package.")
            if candidate:
                raise UpdateError("The signed repository has more than one native Arch Desktop candidate.")
            candidate = Candidate(version, filename, digest.lower(), int(size))
    if not candidate:
        raise UpdateError(f"The signed repository does not contain {PACKAGE} for {ARCH}.")
    return candidate


def _version_from_directory(directory):
    version = _version(directory.name.removesuffix(f"-{ARCH}")) if directory.name.endswith(f"-{ARCH}") else ""
    if version:
        marker = _read_version(directory / VERSION_FILE)
        if marker and marker != version:
            raise UpdateError(f"The package version marker does not match {directory.name}.")
    return version


def _selected_version(root):
    selected = root / "current"
    try:
        target = PurePosixPath(os.readlink(selected))
    except FileNotFoundError:
        return ""
    except OSError as error:
        raise UpdateError(f"The update selector is not a readable symlink: {selected}") from error
    if len(target.parts) != 1 or target.is_absolute() or target.name == "..":
        raise UpdateError("The update selector must point to a version directory within the user installation.")
    directory = root / target.name
    if directory.is_symlink() or not directory.is_dir() or not (version := _version_from_directory(directory)):
        raise UpdateError(f"The selected user installation is invalid: {directory}")
    return version


def _running_version(root):
    lib = Path(os.environ.get("MAINLINE_SHELL_LIBDIR") or Path(__file__).parent).resolve()
    if lib == Path("/usr/lib/mainline-shell"):
        result = subprocess.run(["/usr/bin/pacman", "-Q", PACKAGE], capture_output=True, text=True, timeout=5)
        if result.returncode == 0 and result.stdout.startswith(PACKAGE + " "):
            return _version(result.stdout.split(maxsplit=1)[1].strip())
    prefix = lib.parent.parent
    if version := _read_version(prefix / "share" / "mainline-shell" / VERSION_FILE):
        return version
    if lib.name == "mainline-shell" and prefix.name == "usr" and prefix.parent.parent == root.resolve():
        if version := _version_from_directory(prefix.parent):
            return version
    if version := _version(os.environ.get("MAINLINE_SHELL_PACKAGE_VERSION", "")):
        return version
    packaging = Path(__file__).resolve().parents[2] / "packaging" / "mainline-shell"
    try:
        base = (packaging / "VERSION").read_text(encoding="utf-8").strip()
        build = (packaging / "desktop" / "PKGBUILD.in").read_text(encoding="utf-8")
    except FileNotFoundError:
        return ""
    release = re.search(r"^pkgrel=([0-9]+(?:\.[0-9]+)*)$", build, re.MULTILINE)
    return _version(f"{base}-{release[1]}") if release else ""


def _newer(version, reference):
    if not version or version == reference:
        return False
    if not reference:
        return True
    result = subprocess.run(["/usr/bin/vercmp", version, reference], capture_output=True, text=True,
                            timeout=5, check=True)
    return int(result.stdout) > 0


def _status(channel, root, candidate=None):
    running = _running_version(root)
    selected = _selected_version(root)
    installed = selected if _newer(selected, running) else running or selected
    latest = candidate.version if candidate else ""
    state = "unconfigured"
    if channel:
        state = "current"
        if _newer(latest, installed) and _newer(latest, running):
            state = "available"
        elif _newer(selected, running):
            state = "pending"
    return {"state": state, "running": running, "installed": installed, "latest": latest,
            "source": channel.source if channel else ""}


def _member_path(name):
    if name.startswith("/") or ".." in name.split("/") or "\0" in name:
        raise UpdateError(f"Unsafe path in the signed update archive: {name}")
    path = PurePosixPath(name)
    if not path.parts:
        return None
    return path


def _package_info(contents, candidate):
    expected = {"pkgname": PACKAGE, "pkgver": candidate.version, "arch": ARCH}
    metadata = {}
    dependencies = []
    for line in contents.splitlines():
        key, separator, value = line.partition(" = ")
        if separator and key in expected:
            if key in metadata:
                raise UpdateError(f"The signed package repeats the {key} field.")
            metadata[key] = value
        elif separator and key == "depend":
            if not re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_.+@-]*(?:(?:[<>]=?|=)[A-Za-z0-9:.+_~-]+)?", value):
                raise UpdateError(f"Invalid dependency in signed Arch package: {value}")
            dependencies.append(value)
    if metadata != expected:
        raise UpdateError("The signed package name, architecture or version differs from the signed database.")
    return dependencies


def _check_dependencies(dependencies):
    if not dependencies:
        return
    result = subprocess.run(["/usr/bin/pacman", "-T", "--", *dependencies], capture_output=True, text=True, timeout=15)
    if result.returncode == 127 and result.stdout.strip():
        raise UpdateError(f"Install the missing Arch dependencies first: {', '.join(result.stdout.splitlines())}")
    if result.returncode:
        raise UpdateError(f"Could not check Arch package dependencies: {result.stderr.strip()}")


@contextmanager
def _package_archive(package):
    # zstd is a Desktop package dependency and also works on Python 3.11–3.13.
    decoder = subprocess.Popen(["/usr/bin/zstd", "-dqc", "--", package], stdout=subprocess.PIPE,
                               stderr=subprocess.DEVNULL)
    try:
        with tarfile.open(fileobj=decoder.stdout, mode="r|") as archive:
            yield archive
        # A corrupt compressed footer can surface only after tar has reached its end.
        trailing = 0
        while data := decoder.stdout.read(64 * 1024):
            trailing += len(data)
            if trailing > 1024 * 1024 or any(data):
                raise UpdateError("Unexpected trailing data in the signed update archive.")
        if decoder.wait(timeout=10):
            raise UpdateError("Could not decompress the signed Arch update package.")
    finally:
        decoder.stdout.close()
        if decoder.poll() is None:
            decoder.kill()
            decoder.wait()


def _extract(package, stage, candidate):
    paths = set()
    symlinks = []
    hardlinks = []
    info = None
    pam_policy = None
    total = 0
    with _package_archive(package) as archive:
        for count, member in enumerate(archive, 1):
            total += member.size
            if count > ENTRY_LIMIT or total > PAYLOAD_LIMIT:
                raise UpdateError("The signed Arch package expands beyond the update limits.")
            relative = _member_path(member.name)
            if relative is None and member.isdir():
                continue
            if relative in paths or relative is None:
                raise UpdateError(f"Duplicate path in the signed update archive: {member.name}")
            paths.add(relative)
            if relative.parts[0] != "usr":
                # A profile update cannot install a system PAM policy. Recognize
                # only this exact packaged file and compare it with the installed
                # administrator-owned policy; never extract anything into /etc.
                if relative in (PurePosixPath("etc"), PurePosixPath("etc/pam.d")) and member.isdir():
                    continue
                if relative == PAM_MEMBER and member.isfile() and 0 < member.size <= MAX_POLICY_BYTES:
                    with archive.extractfile(member) as stream:
                        pam_policy = stream.read()
                    continue
                metadata = {".BUILDINFO", ".MTREE", ".PKGINFO", ".INSTALL", ".CHANGELOG"}
                if str(relative) not in metadata or not member.isfile() or member.size > METADATA_LIMIT:
                    raise UpdateError(f"Unexpected path outside usr in the signed update archive: {relative}")
                if relative.name == ".PKGINFO":
                    with archive.extractfile(member) as stream:
                        info = stream.read().decode("utf-8")
                continue
            destination = stage / relative
            destination.parent.mkdir(mode=0o755, parents=True, exist_ok=True)
            if member.isdir():
                destination.mkdir(mode=0o755, exist_ok=True)
            elif member.isfile():
                with archive.extractfile(member) as source, destination.open("xb") as output:
                    shutil.copyfileobj(source, output, length=128 * 1024)
                    os.fchmod(output.fileno(), 0o644 | member.mode & 0o111)
                    output.flush()
                    os.fsync(output.fileno())
            elif len(relative.parts) > 1 and member.issym() and member.linkname and not member.linkname.startswith("/"):
                symlinks.append((destination, member.linkname))
            elif len(relative.parts) > 1 and member.islnk():
                target = _member_path(member.linkname)
                if not target or target.parts[0] != "usr":
                    raise UpdateError(f"Unsafe hard link in the signed update: {relative}")
                hardlinks.append((destination, stage / target))
            else:
                raise UpdateError(f"Unsupported file type in the signed update: {relative}")
    if info is None:
        raise UpdateError("The signed Arch package has no .PKGINFO record.")
    _check_dependencies(_package_info(info, candidate))
    if UNLOCK_MEMBER in paths or pam_policy is not None:
        if pam_policy is None or UNLOCK_MEMBER not in paths:
            raise UpdateError("The signed native lock package has an incomplete PAM policy or helper.")
        try:
            installed_policy = read_system_pam_policy()
        except PolicyError as error:
            raise UpdateError(str(error)) from error
        if installed_policy != pam_policy:
            raise UpdateError("The system PAM policy differs from the signed package. "
                              "Install or review the signed system package with your administrator first.")
        helper = stage / UNLOCK_MEMBER
        if not helper.is_file() or not os.access(helper, os.X_OK):
            raise UpdateError("The signed native lock package is missing its executable PAM helper.")
    for destination, source in hardlinks:
        if not source.is_file():
            raise UpdateError(f"Hard link target is not a packaged regular file: {source.relative_to(stage)}")
        os.link(source, destination)
    for destination, source in symlinks:
        destination.symlink_to(source)
    usr = (stage / "usr").resolve()
    for destination, _ in symlinks:
        try:
            inside = destination.resolve().is_relative_to(usr)
        except (OSError, RuntimeError) as error:
            raise UpdateError(f"Invalid symlink inside usr: {destination.relative_to(stage)}") from error
        if not inside:
            raise UpdateError(f"Symlink escapes usr: {destination.relative_to(stage)}")
    for name in REQUIRED_EXECUTABLES:
        path = stage / name
        if not path.is_file() or not os.access(path, os.X_OK):
            raise UpdateError(f"The signed update is missing an executable: {name}")
    packaged_version = _read_version(stage / "usr" / "share" / "mainline-shell" / VERSION_FILE)
    if packaged_version and packaged_version != candidate.version:
        raise UpdateError("The staged version marker disagrees with the verified Arch package version.")
    return info


def _sync_directory(path):
    descriptor = os.open(path, os.O_DIRECTORY | os.O_RDONLY)
    try:
        os.fsync(descriptor)
    finally:
        os.close(descriptor)


def _write_marker(path, value):
    with path.open("x", encoding="utf-8") as marker:
        marker.write(value + "\n")
        marker.flush()
        os.fsync(marker.fileno())


@contextmanager
def _install_lock(root):
    root.mkdir(mode=0o700, parents=True, exist_ok=True)
    details = root.lstat()
    if not stat.S_ISDIR(details.st_mode) or details.st_uid != os.getuid() or details.st_mode & 0o022:
        raise UpdateError(f"The update directory must be owned and writable only by your user: {root}")
    lock = os.open(root / ".desktop-update.lock", os.O_CREAT | os.O_RDWR | os.O_NOFOLLOW | os.O_NONBLOCK, 0o600)
    try:
        details = os.fstat(lock)
        if not stat.S_ISREG(details.st_mode) or details.st_uid != os.getuid() or details.st_mode & 0o022:
            raise UpdateError("The desktop update lock is not your private regular file.")
        fcntl.flock(lock, fcntl.LOCK_EX)
        yield
    finally:
        os.close(lock)


def _publish(root, temporary, stage, candidate, info):
    destination = root / f"{candidate.version}-{ARCH}"
    if destination.exists() or destination.is_symlink():
        # A retry can reuse a tree placed before an interrupted selector swap.
        receipt = destination / ".verified-package-sha256"
        if (destination.is_symlink() or not receipt.is_file() or
                _read_version(destination / VERSION_FILE) != candidate.version or
                receipt.read_text(encoding="utf-8").strip() != candidate.digest):
            raise UpdateError(f"A different user installation already exists for {candidate.version}.")
    else:
        _write_marker(stage / ".PKGINFO", info.rstrip("\n"))
        _write_marker(stage / VERSION_FILE, candidate.version)
        _write_marker(stage / "package.sha256", f"{candidate.digest}  {candidate.filename}")
        _write_marker(stage / ".verified-package-sha256", candidate.digest)
        for directory, _, _ in os.walk(stage, topdown=False):
            _sync_directory(directory)
        stage.rename(destination)
        _sync_directory(root)
    link = temporary / "current"
    link.symlink_to(destination.name, target_is_directory=True)
    os.replace(link, root / "current")
    _sync_directory(root)


def _check_architecture():
    if platform.system() != "Linux" or platform.machine() != ARCH:
        raise UpdateError(f"This update channel requires Arch Linux on {ARCH}.")


def check():
    """Read signed release metadata and report the active, running and latest versions."""
    try:
        channel = _channel()
        root = _install_root()
        if not channel:
            return _status(None, root)
        _check_architecture()
        with tempfile.TemporaryDirectory(prefix="mainline-update-") as temporary:
            return _status(channel, root, _candidate(channel, Path(temporary)))
    except (OSError, ValueError, tarfile.TarError, subprocess.SubprocessError) as error:
        raise UpdateError(f"Could not check the desktop update: {error}") from error


def install(expected_version=None):
    """Verify, extract and activate a signed update for the next login without sudo."""
    try:
        channel = _channel()
        root = _install_root()
        if not channel:
            return _status(None, root)
        _check_architecture()
        with _install_lock(root), tempfile.TemporaryDirectory(prefix=".desktop-update-", dir=root) as work:
            temporary = Path(work)
            candidate = _candidate(channel, temporary)
            result = _status(channel, root, candidate)
            if expected_version is not None and candidate.version != expected_version:
                raise UpdateError("The signed channel changed after your update check. Check again before installing.")
            if result["state"] != "available":
                return result
            package = _download(channel, candidate.filename, temporary, candidate.size)
            with package.open("rb") as stream:
                digest = hashlib.file_digest(stream, "sha256").hexdigest()
            if package.stat().st_size != candidate.size or digest != candidate.digest:
                raise UpdateError(f"The package does not match the signed repository checksum: {candidate.filename}")
            signature = _download(channel, candidate.filename + ".sig", temporary, SIGNATURE_LIMIT)
            _verify_signature(package, signature, channel.keyring, temporary)
            stage = temporary / "stage"
            stage.mkdir(mode=0o700)
            info = _extract(package, stage, candidate)
            _publish(root, temporary, stage, candidate, info)
            return _status(channel, root, candidate)
    except (OSError, ValueError, tarfile.TarError, subprocess.SubprocessError) as error:
        raise UpdateError(f"Could not install the desktop update: {error}") from error
