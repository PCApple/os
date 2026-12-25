#!/bin/bash
set -e

cd -- "$(dirname -- "${BASH_SOURCE[0]}")/src"

qemu=(qemu-system-i386 -hda os.img -hdb data.img -m 256M)

if (( $# > 1 )); then
    echo "Usage: ./run.sh [normal|kernel|gdbgui|threads|thread-fs]" >&2
    exit 2
fi

case ${1-normal} in
    normal)
        exec "${qemu[@]}"
        ;;
    kernel)
        make casos
        exec "${qemu[@]}" -kernel ../casos
        ;;
    threads)
        make -C ../tests .build/scheduler/rms.elf
        exec qemu-system-i386 -kernel ../tests/.build/scheduler/rms.elf -no-reboot -debugcon stdio
        ;;
    thread-fs)
        make tests/thread_fs.elf
        exec ../tests/run-thread-fs.sh
        ;;
    gdbgui)
        if [[ ! -r ../casos ]]; then
            echo "Missing kernel. Run ./build.sh first." >&2
            exit 1
        fi
        "${qemu[@]}" -S -gdb tcp:127.0.0.1:1234 &
        qemu_pid=$!
        trap 'kill "$qemu_pid" 2>/dev/null || true' EXIT
        gdbgui --gdb-cmd 'gdb ../casos -ex "target remote 127.0.0.1:1234"'
        ;;
    *)
        echo "Usage: ./run.sh [normal|kernel|gdbgui|threads|thread-fs]" >&2
        exit 2
        ;;
esac
