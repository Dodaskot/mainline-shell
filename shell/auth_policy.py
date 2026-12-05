# SPDX-License-Identifier: MIT
"""Require an administrator-installed PAM service before using native authentication."""
import os
from pathlib import Path
import stat
import sys

PAM_POLICY = Path("/etc/pam.d/mainline-shell")
MAX_POLICY_BYTES = 64 * 1024


class PolicyError(RuntimeError):
    pass


def read_system_pam_policy():
    """Read only the fixed, root-owned system policy; never install or override it."""
    try:
        for directory in (PAM_POLICY.parent.parent, PAM_POLICY.parent):
            details = directory.lstat()
            if not stat.S_ISDIR(details.st_mode) or details.st_uid != 0 or details.st_mode & 0o022:
                raise PolicyError(f"Untrusted PAM policy directory: {directory}")
        fd = os.open(PAM_POLICY, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK | os.O_CLOEXEC)
        with os.fdopen(fd, "rb") as stream:
            details = os.fstat(stream.fileno())
            if not stat.S_ISREG(details.st_mode) or details.st_uid != 0 or details.st_mode & 0o022:
                raise PolicyError("The Mainline PAM policy must be a root-owned regular file.")
            policy = stream.read(MAX_POLICY_BYTES + 1)
    except OSError as error:
        raise PolicyError("Install the signed Mainline Shell system package to configure PAM first.") from error
    if not policy.strip() or len(policy) > MAX_POLICY_BYTES:
        raise PolicyError("The system Mainline PAM policy is empty or too large.")
    return policy


if __name__ == "__main__":
    try:
        read_system_pam_policy()
    except PolicyError as error:
        print(f"Mainline Shell: {error}", file=sys.stderr)
        sys.exit(1)
