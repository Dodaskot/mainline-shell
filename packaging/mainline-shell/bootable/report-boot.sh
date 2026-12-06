#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
arch=$(uname -m)
case "$arch" in
    x86_64)
        serial=/dev/ttyS0
        source=/usr/share/mainline-shell/source.rev
        package=$(pacman -Q mainline-shell-desktop)
        lib=/usr/lib/mainline-shell
        renderer_pattern="^$lib/mainline-shell --wayland --shell-helper $lib/desktop.py --chrome "
        ;;
    aarch64)
        serial=/dev/ttyAMA0
        source=/usr/share/doc/mainline-shell-mobile-native/source.rev
        package=$(dpkg-query -W mainline-shell-mobile-native)
        lib=/usr/lib/mainline-shell-mobile-native
        renderer_pattern="^$lib/mainline-shell --wayland --shell"
        ;;
esac
exec >>"$serial" 2>&1
echo "MS7 BOOT BEGIN"
test -d /sys/firmware/efi
echo "efi_bits=$(cat /sys/firmware/efi/fw_platform_size)"
echo "guest=$(uname -srm)"
sed -n '/^PRETTY_NAME=/p' /etc/os-release
findmnt --noheadings --output SOURCE,FSTYPE,OPTIONS /
echo "package=$package"
echo "source_sha=$(cat "$source")"
(cd /var/lib/mainline-preview && sha256sum -c PACKAGE.SHA256)
attempt=0
while [ "$attempt" -lt 100 ]; do
    if compositor=$(pgrep -u preview -f "^$lib/mainline-compositor ") &&
       renderer=$(pgrep -u preview -f "$renderer_pattern"); then
        echo "compositor_pids=$compositor"
        echo "renderer_pids=$renderer"
        echo "MS7 BOOT PASS"
        exit 0
    fi
    attempt=$((attempt + 1))
    sleep 2
done
cat /home/preview/session.log
echo "MS7 BOOT FAILED"
exit 1
