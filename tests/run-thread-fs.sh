#!/bin/bash
set -eu
cd -- "$(dirname -- "${BASH_SOURCE[0]}")"
scratch=$(mktemp -d)
trap 'rm -f "$scratch/boot.img" "$scratch/data.img"; rmdir "$scratch"' EXIT
truncate -s 32M "$scratch/boot.img" "$scratch/data.img"
guest=("${QEMU:-qemu-system-i386}" -kernel ../src/tests/thread_fs.elf -m 256M
       -drive "file=$scratch/boot.img,format=raw,index=0"
       -drive "file=$scratch/data.img,format=raw,index=1" -no-reboot -debugcon stdio)
if [[ ${1-} == --headless ]]; then
    status=0
    timeout 90s "${guest[@]}" -display none -monitor none -serial none \
        -device isa-debug-exit,iobase=0xf4,iosize=4 || status=$?
    if [[ $status != 33 ]]; then
        echo "Thread test failed (QEMU status $status)" >&2
        exit 1
    fi
else
    "${guest[@]}"
fi
