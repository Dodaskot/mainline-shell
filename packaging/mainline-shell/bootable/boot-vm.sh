#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
[ "$#" = 3 ] || [ "$#" = 4 ] || {
    echo "Usage: $0 ARCH QCOW2 NEW_RUN_DIRECTORY [PRIVATE_PROVISIONING_SEED]" >&2
    exit 2
}
arch=$1
disk=$(realpath "$2")
run=$(realpath -m "$3")
seed=${4:-}
mkdir -p "$run"
case $arch in
    x86_64)
        firmware=${OVMF_DIR:-/usr/share/edk2/x64}
        cp "$firmware/OVMF_VARS.4m.fd" "$run/vars.fd"
        set -- qemu-system-x86_64 -machine q35,accel=kvm:tcg -cpu max -vga none \
            -drive "if=pflash,unit=0,format=raw,readonly=on,file=$firmware/OVMF_CODE.4m.fd"
        ;;
    arm64)
        firmware=${AAVMF_DIR:-/usr/share/AAVMF}
        cp "$firmware/AAVMF_VARS.fd" "$run/vars.fd"
        set -- qemu-system-aarch64 -machine virt,gic-version=3 -cpu max \
            -drive "if=pflash,unit=0,format=raw,readonly=on,file=$firmware/AAVMF_CODE.fd"
        ;;
    *) echo "Unsupported guest architecture: $arch" >&2; exit 2 ;;
esac
set -- "$@" -m "${VM_RAM:-4096}" -smp "${VM_CPUS:-4}" \
    -drive "if=pflash,unit=1,format=raw,file=$run/vars.fd" \
    -device virtio-gpu-pci -device qemu-xhci -device usb-kbd -device usb-tablet \
    -drive "if=none,id=os,format=qcow2,file=$disk" -device virtio-blk-pci,drive=os,bootindex=1 \
    -display "${VM_DISPLAY:-gtk}" -serial "file:$run/serial.log" -monitor none \
    -qmp "unix:$run/qmp.sock,server=on,wait=off"
if [ -n "$seed" ]; then
    set -- "$@" -netdev user,id=network -device virtio-net-pci,netdev=network \
        -drive "if=none,id=seed,readonly=on,format=raw,file=$(realpath "$seed")" \
        -device virtio-blk-pci,drive=seed
else
    set -- "$@" -nic none -snapshot
fi
printf '%s\n' "$@" > "$run/qemu-argv.txt"
exec "$@"
