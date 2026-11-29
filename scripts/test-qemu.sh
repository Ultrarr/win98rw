#!/usr/bin/env bash
# Boots build/test.img in QEMU for each CPU/RAM profile and checks the log:
# the loader starts the kernel, DOS continues in VM 1 and V86TEST passes.
# Profiles follow the core laptops: 486 with 20 MiB (Libretto 20CT),
# Pentium MMX with 32 MiB (Libretto 70CT), Pentium III class with 64 MiB.
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b="$root/build"
mkdir -p "$b/logs"
fail=0
for p in "486 20" "pentium,mmx=on 32" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="${1%%,*}-${2}m"
    log="$b/logs/$name.log"
    start=$(date +%s%N)
    timeout 60 qemu-system-i386 -cpu "$cpu" -m "$ram" -display none -no-reboot \
        -nic none -monitor none -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/test.img,format=raw,if=floppy,snapshot=on" -boot a
    rc=$?
    ms=$(( ($(date +%s%N) - start) / 1000000 ))
    # isa-debug-exit: status = (code << 1) | 1, so loader code 0 -> 1
    if [[ $rc -eq 1 ]] && grep -q 'RESULT: PASS' "$log" && grep -q 'V86TEST: PASS' "$log"; then
        echo "PASS $name (${ms} ms)"
    else
        echo "FAIL $name (qemu exit $rc, exit code $(( (rc - 1) / 2 )))"; fail=1
    fi
    sed 's/^/    /' "$log"
done
exit $fail
