#!/bin/bash
[[ $UNSAFE == 1 ]] && set -- "${@/format=raw,if=ide,/format=raw,if=ide,cache=unsafe,}"
date +%s.%N > "$SHIM_LOG"
exec env LD_PRELOAD=/tmp/shim.so qemu-system-i386 "$@"
