#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
[ "$#" -ge 1 ] || { echo "Usage: $0 ABSOLUTE_BUILD_DIRECTORY [MAKEPKG_OPTIONS]" >&2; exit 2; }
case "$1" in /*) ;; *) echo "Use an absolute build directory." >&2; exit 2 ;; esac
directory=$1
shift
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
version=$(cat "$here/../VERSION")
install -d "$directory"
archive=$(python3 "$here/../source-archive.py" "$directory")
digest=$(sha256sum "$archive")
sed -e "s/@VERSION@/$version/g" -e "s/@SOURCE_SHA256@/${digest%% *}/g" "$here/PKGBUILD.in" > "$directory/PKGBUILD"
cd "$directory"
exec makepkg --noconfirm "$@"
