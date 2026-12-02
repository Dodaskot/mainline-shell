#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
[ "$#" -eq 1 ] || { echo "Usage: $0 DOWNLOAD_DIRECTORY" >&2; exit 2; }
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
mkdir -p "$1"
cd "$1"
while read -r digest source; do
    name=${source##*/}
    if [ ! -f "$name" ]; then
        curl --fail --location --silent --show-error --retry 2 \
            "https://deb.debian.org/debian/$source" --output "$name.part"
        printf '%s  %s\n' "$digest" "$name.part" | sha256sum --check --status
        mv "$name.part" "$name"
    fi
    printf '%s  %s\n' "$digest" "$name" | sha256sum --check
done < "$here/sources.sha256"
