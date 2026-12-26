#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Run build and install in separate disposable aarch64 systems.
set -euo pipefail

if [[ ${A22X_BUILD_CONTAINER:-} != 1 || ! -f /.dockerenv ||
      $(id -u) != 0 || $(uname -m) != aarch64 ]]; then
    echo "Only a disposable arm64 build container is supported" >&2
    exit 2
fi

# shellcheck source=/dev/null
source /etc/os-release
target=${1:?target}
mode=${2:?build or install}
here=/src/packaging/a22x/ui/rpm-pacman
export LC_ALL=C.UTF-8
case "$target:$ID:${VERSION_ID:-}" in
    fedora-45:fedora:45) family=rpm ;;
    archlinuxarm:archarm:*|archlinuxarm:arch:*) family=pacman ;;
    *) echo "Unexpected container release" >&2; exit 2 ;;
esac
[[ "$mode" == build || "$mode" == install ]] || exit 2

prepare_arch() {
    # libalpm applies its Landlock rules before setting no_new_privs.
    # Require the stricter process attribute from container startup.
    if ! grep -Eq '^NoNewPrivs:[[:space:]]+1$' /proc/self/status; then
        echo "Start the Arch UI container with no-new-privileges=true" >&2
        exit 2
    fi
    pacman-key --init
    pacman-key --populate archlinuxarm
    pacman -Syu --noconfirm --needed "$@"
}

build() {
    if [[ $family == rpm ]]; then
        dnf -y install rpm-build redhat-rpm-config dnf5-plugins cpio patch python3 \
            shadow-utils util-linux ca-certificates fedora-gpg-keys
        rpmkeys --import /usr/share/pki/rpm-gpg/RPM-GPG-KEY-fedora-45-primary
    else
        # The spelling backends: enchant warns about each one it cannot load, and a warning ends a test of Chatty.
        prepare_arch base-devel python ca-certificates xorg-xauth aspell hspell hunspell libvoikko nuspell
        # gtk_test_init() explicitly selects en_US.UTF-8. The minimal Arch
        # image has locale sources in glibc but no generated US locale.
        localedef -i en_US -f UTF-8 en_US.UTF-8
        [[ $(LC_ALL=en_US.UTF-8 locale charmap) == UTF-8 ]]
    fi
    useradd --create-home builder
    install -d -o builder -g builder /build /home/builder/run
    chmod 0700 /home/builder/run
    runuser -u builder -- python3 -B "$here/native_ui.py" "$target" /build
    if [[ $family == rpm ]]; then
        dnf -y builddep /build/*/SPECS/*.spec
    else
        mapfile -t dependencies < /build/dependencies
        pacman -S --noconfirm --needed "${dependencies[@]}"
    fi
    mkdir /out/repo
    for app in gnome-calls chatty phoc phosh gnome-control-center; do
        # Arch Linux ARM has phoc 0.59 itself.
        [[ -d /build/$app ]] || { [[ $app == phoc && $family == pacman ]]; continue; }
        cd "/build/$app"
        run=(runuser -u builder -- env XDG_RUNTIME_DIR=/home/builder/run)
        if [[ $family == rpm ]]; then
            "${run[@]}" rpmbuild -bb --define "_topdir $PWD" SPECS/*.spec
            for file in RPMS/*/*.rpm; do
                name=$(rpm -qp --qf '%{NAME}' "$file")
                case "$name" in
                    calls|chatty|phoc|phosh|libphosh|gnome-control-center|gnome-control-center-filesystem)
                        cp "$file" /out/repo/ ;;
                esac
            done
        else
            "${run[@]}" makepkg --noconfirm
            for file in ./*.pkg.tar.*; do
                [[ "$file" != *.sig ]] || continue
                name=$(pacman -Qqp "$file")
                case "$name" in
                    gnome-calls|chatty|phosh|gnome-control-center|gnome-keybindings)
                        cp "$file" /out/repo/ ;;
                esac
            done
        fi
    done
    if [[ $family == rpm ]]; then
        bash "$here/../extras.sh" "$target" /out/repo "$(sed -n 's/^REVISION = //p' "$here/native_ui.py")"
    fi
    cd /out/repo
    if [[ $family == rpm ]]; then
        rpm -qp --qf '%{NAME} %{VERSION}-%{RELEASE} %{ARCH}\n' ./*.rpm | sort > ../install.list
    else
        pacman -Qp ./*.pkg.tar.* | sort > ../install.list
    fi
    sha256sum ./* ../install.list > SHA256SUMS
    cat ../install.list
}

install_and_verify() {
    cd /artifacts/repo
    sha256sum -c SHA256SUMS
    if [[ $family == rpm ]]; then
        names=(calls chatty phoc phosh libphosh gnome-control-center gnome-control-center-filesystem
               a22x-wifi-voice a22x-alarm a22x-pipewire-bluez5)
        dnf -y --setopt=install_weak_deps=False install ./*.rpm phosh-mobile-settings \
            xdg-desktop-portal-gtk xdg-desktop-portal-wlr
        dnf check
        rpm -q --qf '%{NAME} %{VERSION}-%{RELEASE} %{ARCH}\n' "${names[@]}" | sort > /tmp/installed
        if grep -Ev '^[a-z0-9-]+ [0-9.]+-[0-9]+\.fc45\.a22x11 (aarch64|noarch)$' /tmp/installed; then
            exit 1
        fi
        files=(rpm -ql)
    else
        names=(gnome-calls chatty phosh gnome-control-center gnome-keybindings)
        prepare_arch phosh-mobile-settings stevia qrcodegen-cmake xdg-desktop-portal-phosh
        pacman -U --noconfirm ./*.pkg.tar.*
        pacman -Dk
        pacman -Q "${names[@]}" | sort > /tmp/installed
        if grep -Ev '^[a-z-]+ [0-9.]+-[0-9]+\.11$' /tmp/installed; then
            exit 1
        fi
        files=(pacman -Qql)
    fi
    [[ $(cat /tmp/installed) == $(cat ../install.list) ]]
    for package in "${names[0]}" chatty phosh gnome-control-center phosh-mobile-settings; do
        "${files[@]}" "$package" > /tmp/files
        count=0
        while IFS= read -r path; do
            case "$path" in
                /usr/bin/*|/usr/lib/*|/usr/lib64/*|/usr/libexec/*) ;;
                *) continue ;;
            esac
            [[ -f $path && -x $path ]] || continue
            [[ $(od -An -tx1 -N4 "$path" | tr -d ' ') == 7f454c46 ]] || continue
            ldd "$path" > /tmp/linked
            if grep 'not found' /tmp/linked; then exit 1; fi
            count=$((count + 1))
        done < /tmp/files
        [[ $count -gt 0 ]] || { echo "No checked ELF for $package" >&2; exit 1; }
        echo "Checked $count ELF files for $package"
    done
    [[ -s /usr/lib/calls/plugins/provider/mm/libmm.so ||
       -s /usr/lib64/calls/plugins/provider/mm/libmm.so ]]
    for name in org.gnome.Calls sm.puri.Chatty; do
        [[ -s /usr/share/dbus-1/services/$name.service ]]
        [[ -s /usr/share/applications/$name.desktop ]]
    done
    # Chatty ships the SIM contacts helper and starts it with the session.
    helper=$("${files[@]}" chatty | grep -E '/chatty-sim-contacts$')
    [[ -x $helper ]]
    grep -Fx "Exec=$helper" /etc/xdg/autostart/sm.puri.Chatty-sim-contacts.desktop
    [[ -s /usr/share/xdg-desktop-portal/portals/phosh-shell.portal ]]
    [[ -s /usr/share/xdg-desktop-portal/phosh-portals.conf ]]
    glib-compile-schemas --strict --dry-run /usr/share/glib-2.0/schemas
    export GSETTINGS_BACKEND=memory
    gsettings list-keys org.gnome.Calls | grep -Fx preferred-voice-line
    gsettings list-keys sm.puri.Chatty | grep -Fx preferred-sms-line
    echo "UI native install OK $target"
}

if [[ $mode == build ]]; then build; else install_and_verify; fi
