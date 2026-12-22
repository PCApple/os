#!/bin/bash
# One guest per case so hangs and exceptions cannot hide later results.
set -u
kernel=$1
shift
if (( !$# )); then
    set -- nonharmonic ties full unit idle rollover lifecycle capacity exit reject reap alignment x87 \
        random1 random2 random3 random4 random5 random6 random7 random8 switches
fi
passed=0
for scenario in "$@"; do
    printf '%-14s ' "$scenario"
    status=0
    # TCG virtual time advances during HLT. IRQs still come from the emulated PIT.
    timeout 60s "${QEMU:-qemu-system-i386}" -kernel "$kernel" -append "$scenario" \
        -accel tcg -icount shift=3,sleep=off -display none -monitor none -serial none \
        -no-reboot -debugcon stdio -device isa-debug-exit,iobase=0xf4,iosize=4 || status=$?
    case $status in
        33) ((passed+=1)) ;;
        35) ;;
        *) echo "FAIL: guest stopped or timed out (status $status)" ;;
    esac
done
echo "$passed/$# complete"
(( passed == $# ))
