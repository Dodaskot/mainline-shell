#!/bin/sh
# SPDX-License-Identifier: MIT
# Add the direct mobile login to a mobile Shell stage.
set -eu
[ "$#" -ge 2 ] || { echo "usage: stage-mobile.sh DESTDIR PREFIX [COMPOSITOR_BUILD_DIR]" >&2; exit 2; }
dest=$1
prefix=$2
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../.." && pwd)
compositor=${3:-$root/compositor}
[ -x "$compositor/mainline-compositor" ] && [ -f "$compositor/LICENSE.tinywl" ] || {
    echo "Build the Mainline compositor before staging the mobile session." >&2
    exit 1
}
sh "$here/stage.sh" "$dest" "$prefix" mobile-direct
lib="$dest$prefix/lib/mainline-shell"
install -m755 "$compositor/mainline-compositor" "$root/shell/session/mobile-session-start" "$lib/"
install -Dm755 "$root/shell/session/mainline-shell-mobile" "$dest$prefix/bin/mainline-shell-mobile"
install -Dm644 "$root/shell/session/mainline-shell-mobile.desktop" "$dest$prefix/share/wayland-sessions/mainline-shell-mobile.desktop"
install -m644 "$compositor/LICENSE.tinywl" "$dest$prefix/share/licenses/mainline-shell/LICENSE.tinywl"
if [ "$prefix" != /usr ]; then
    python3 - "$dest$prefix/bin/mainline-shell-mobile" "$prefix" <<'PY'
from pathlib import Path
import sys

path = Path(sys.argv[1])
path.write_text(path.read_text().replace("/usr/lib/mainline-shell", sys.argv[2] + "/lib/mainline-shell"))
PY
fi
