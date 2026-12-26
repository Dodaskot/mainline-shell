#!/bin/bash
# ARM_ROOT=/sysroot run.sh ...: the program is for aarch64 and runs in qemu with the libraries of that root
# run.sh A22X_ALARM T2_POWERD CLOCKS_SCHEMA [NAME...]: run.py in a box with a session bus of its own
H=$(dirname "$(readlink -f "$0")"); a=$(realpath "$1") p=$(realpath "$2") c=$(realpath "$3"); shift 3; q=(--ro-bind "$a" /b/a22x-alarm)
[ -z "${ARM_ROOT:-}" ] || { W=$(mktemp); printf '#!/bin/sh\nexec /usr/bin/qemu-aarch64 -L /k /b/arm\n' > "$W"; chmod 755 "$W"; q=(--ro-bind "$a" /b/arm --ro-bind "$W" /b/a22x-alarm --ro-bind "$ARM_ROOT" /k); }
exec bwrap --unshare-all --die-with-parent --ro-bind /usr /usr --symlink usr/bin /bin --symlink usr/lib /lib --symlink usr/lib /lib64 --ro-bind /etc /etc --proc /proc --dev /dev --tmpfs /tmp --tmpfs /run --ro-bind "$H/.." /al "${q[@]}" --ro-bind "$p" /b/t2 --ro-bind "$c" /b/org.gnome.clocks.gschema.xml \
 --setenv CLOCKS_SCHEMA /b/org.gnome.clocks.gschema.xml --setenv PATH /usr/bin --unsetenv DBUS_SESSION_BUS_ADDRESS --setenv XDG_RUNTIME_DIR /run --dir /tmp/home --setenv HOME /tmp/home --setenv XDG_CONFIG_HOME /tmp/home/config --setenv LC_ALL C.UTF-8 --setenv GVFS_DISABLE_FUSE 1 dbus-run-session -- python3 -B /al/bench/run.py /b/a22x-alarm /b/t2 "$@"
