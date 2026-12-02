# SPDX-License-Identifier: MIT
"""Give the private desktop bus its own portal permission databases."""

from configparser import ConfigParser, Error
import os
from pathlib import Path
import shlex


STORE_SERVICES = (
    "org.freedesktop.impl.portal.PermissionStore",
    "org.freedesktop.portal.Documents",
)


def service_command(name):
    data_dirs = (os.environ.get("XDG_DATA_DIRS") or "/usr/local/share:/usr/share").split(":")
    data_home = os.environ.get("XDG_DATA_HOME") or str(Path.home() / ".local/share")
    for location in (data_home, *data_dirs, "/usr/share"):
        path = Path(location)
        if not path.is_absolute():
            continue
        source = path / "dbus-1/services" / f"{name}.service"
        try:
            config = ConfigParser(interpolation=None)
            with source.open() as service:
                config.read_file(service)
            entry = config["D-BUS Service"]
            if entry.get("Name") == name:
                command = shlex.split(entry.get("Exec", ""))
                if command:
                    return command
        except (OSError, Error, KeyError, ValueError):
            continue
    return None


def configure(runtime):
    storage = runtime / "portal-data"
    services = runtime / "dbus-1/services"
    services.mkdir(mode=0o700, parents=True)
    storage.mkdir(mode=0o700)
    for name in STORE_SERVICES:
        command = service_command(name)
        if command:
            launch = shlex.join(["/usr/bin/env", f"XDG_DATA_HOME={storage}", *command])
            (services / f"{name}.service").write_text(f"[D-BUS Service]\nName={name}\nExec={launch}\n")


if __name__ == "__main__":
    configure(Path(os.environ["XDG_RUNTIME_DIR"]))
