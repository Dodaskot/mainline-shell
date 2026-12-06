#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
[ "$#" = 4 ] || { echo "Usage: $0 ARCH SIGNED_PACKAGE TRUSTED_KEYRING OUTPUT_ISO" >&2; exit 2; }
arch=$1
package=$(realpath "$2")
keyring=$(realpath "$3")
case "$arch:${package##*/}" in
    x86_64:mainline-shell-desktop-*-x86_64.pkg.tar.zst) ;;
    arm64:mainline-shell-mobile-native_*_arm64.deb) ;;
    *) echo "Invalid package for $arch" >&2; exit 2 ;;
esac
out=$(realpath -m "$4")
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
gpgv --keyring "$keyring" "$package.sig" "$package"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cp "$package" "$package.sig" "$keyring" "$here/install-guest.sh" "$here/report-boot.sh" "$work/"
(
    cd "$work"
    sha256sum "${package##*/}" > PACKAGE.SHA256
    printf 'instance-id: mainline-shell-preview-%s\nlocal-hostname: mainline-preview\n' "$arch" > meta-data
    cat > user-data <<'USER_DATA'
#cloud-config
users: []
ssh_pwauth: false
disable_root: true
runcmd:
  - [mkdir, -p, /run/mainline-seed]
  - [mount, -oro, LABEL=cidata, /run/mainline-seed]
  - [sh, /run/mainline-seed/install-guest.sh]
USER_DATA
    xorriso -as mkisofs -quiet -volid cidata -joliet -rock -output "$out" ./
)
