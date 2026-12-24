#!/bin/bash
if [[ $PRESYNC == 1 ]]; then
    for a; do [[ $a == *file=*c.img* ]] && { f=${a#*file=}; sync "${f%%,*}"; }; done
fi
date +%s.%N > "$SHIM_LOG"
exec env LD_PRELOAD=/tmp/shim.so qemu-system-i386 "$@"
