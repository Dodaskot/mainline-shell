#!/bin/bash
# build-arm.sh OUT: a22x-alarm for the phone (aarch64, glibc and libdbus of Arch Linux ARM), offline, at fixed paths. Run through slot.sh.
set -euo pipefail
S=$(cd "$(dirname "$0")" && pwd) O=$(realpath -m "$1"); mkdir -p "$O/target"
M=${MUSL_TRY:?a directory with sysroot/bin/rustc} K=${ARM_SYSROOT:?an Arch Linux ARM root with glibc and libdbus}
bwrap --unshare-all --clearenv --die-with-parent --ro-bind /usr /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64 --dev /dev --proc /proc --tmpfs /tmp \
 --ro-bind "$S" /src --bind "$O/target" /target --ro-bind "$M" /m --ro-bind "$K" /k --tmpfs /cargo --ro-bind "$HOME/.cargo/registry" /cargo/registry --setenv CARGO_HOME /cargo --setenv PATH /usr/bin --setenv HOME /tmp \
 --setenv CARGO_NET_OFFLINE true --setenv CARGO_INCREMENTAL 0 --setenv CARGO_TARGET_DIR /target --setenv RUSTC /m/sysroot/bin/rustc --setenv PKG_CONFIG_ALLOW_CROSS 1 --setenv PKG_CONFIG_LIBDIR /k/usr/lib/pkgconfig --setenv PKG_CONFIG_SYSROOT_DIR /k \
 --setenv CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_LINKER aarch64-linux-gnu-gcc --setenv CARGO_TARGET_AARCH64_UNKNOWN_LINUX_GNU_RUSTFLAGS "-C link-arg=--sysroot=/k -C link-arg=-Wl,--build-id=none" \
 --chdir /src cargo build -j2 --release --locked --target aarch64-unknown-linux-gnu
install -m 755 "$O/target/aarch64-unknown-linux-gnu/release/a22x-alarm" "$O/a22x-alarm"; sha256sum "$O/a22x-alarm"
