#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
cd /run/mainline-seed
serial=/dev/ttyS0
case $(uname -m) in
    aarch64) serial=/dev/ttyAMA0 ;;
    x86_64) ;;
    *) exit 2 ;;
esac
exec >>"$serial" 2>&1
trap 'rc=$?; echo "MS7 PROVISION EXIT=$rc"' EXIT
sha256sum --check PACKAGE.SHA256
case "$(uname -m)" in
    x86_64)
        # Keep Arch on a single fully upgraded package set.
        pacman -Syu --noconfirm --needed archlinux-keyring
        pkg=$(set -- mainline-shell-desktop-*.pkg.tar.zst; printf '%s' "$1")
        keyring=$(set -- *.gpg; printf '%s' "$1")
        gpgv --keyring "$PWD/$keyring" "$pkg.sig" "$pkg"
        # The detached project signature was validated with the supplied key.
        install -D -m644 "$pkg" "/var/lib/mainline-preview/$pkg"
        pacman -U --noconfirm "/var/lib/mainline-preview/$pkg"
        pacman -Scc --noconfirm
        ;;
    aarch64)
        export DEBIAN_FRONTEND=noninteractive
        apt-get -o Acquire::Retries=3 update
        apt-get -y install gpgv
        pkg=$(set -- mainline-shell-mobile-native_*.deb; printf '%s' "$1")
        keyring=$(set -- *.gpg; printf '%s' "$1")
        gpgv --keyring "$PWD/$keyring" "$pkg.sig" "$pkg"
        apt-get -y install "./$pkg"
        install -D -m644 "$pkg" "/var/lib/mainline-preview/$pkg"
        apt-get clean
        rm -f /var/lib/apt/lists/*_Packages*
        ;;
esac
install -m644 "$pkg.sig" "$keyring" PACKAGE.SHA256 /var/lib/mainline-preview/
chown root:root /var/lib/mainline-preview/*
useradd --create-home --shell /bin/bash preview
install -d /etc/systemd/system/getty@tty1.service.d /usr/local/lib/mainline-preview
cat > /etc/systemd/system/getty@tty1.service.d/autologin.conf <<'GETTY'
[Service]
ExecStart=
ExecStart=-/sbin/agetty --autologin preview --noclear %I $TERM
GETTY
cat > /home/preview/.bash_profile <<'PROFILE'
if [ "$(tty)" = /dev/tty1 ]; then
    export WLR_RENDERER=pixman GALLIUM_DRIVER=llvmpipe LIBGL_ALWAYS_SOFTWARE=1
    case "$(uname -m)" in
        x86_64) set -- /usr/bin/mainline-shell-session --desktop ;;
        aarch64) set -- /usr/bin/mainline-shell-mobile-native ;;
    esac
    exec "$@" >"$HOME/session.log" 2>&1
fi
PROFILE
chown preview:preview /home/preview/.bash_profile
install -m755 report-boot.sh /usr/local/lib/mainline-preview/report-boot
cat > /etc/systemd/system/mainline-preview-proof.service <<'SERVICE'
[Unit]
Description=Record Mainline preview boot provenance on the VM serial console
After=systemd-user-sessions.service
[Service]
Type=oneshot
ExecStart=/usr/local/lib/mainline-preview/report-boot
[Install]
WantedBy=multi-user.target
SERVICE
systemctl enable getty@tty1.service mainline-preview-proof.service
systemctl disable ssh.service ssh.socket sshd.service sshd.socket 2>/dev/null || :
systemctl mask ssh.service ssh.socket sshd.service sshd.socket
touch /etc/cloud/cloud-init.disabled
systemctl set-default graphical.target
echo "MS7 PROVISION COMPLETE"
systemctl --no-block poweroff
