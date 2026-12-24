#!/bin/bash
gcc -shared -fPIC -O2 -o /tmp/shim.so dev-scripts/tmpflush/shim.c -ldl
chmod +x dev-scripts/tmpflush/qemu.sh
export QEMU=$PWD/dev-scripts/tmpflush/qemu.sh SHIM_LOG=/tmp/shim.log CPU=486 PROFILE=486 ICOUNT= WAITPROBE=1 DISKBG_TIMEOUT=60
one() { # name dir presync bps
    PRESYNC=$3 DISKBG_BPS=$4 B=$2 bash scripts/diskbg.sh > /tmp/o.log 2>&1
    echo "R $1 bps=$4 small=$(grep -o 'flush_small ms=[0-9]*' /tmp/o.log | cut -d= -f2) large=$(grep -o 'flush_large ms=[0-9]*' /tmp/o.log | cut -d= -f2) done=$(grep -c 'WAITPROBE done' /tmp/o.log) syncs: $(awk 'NR==1{t=$1;next}{printf "%.2fs:%.0f ", $1-t, $2}' /tmp/shim.log)"
}
for i in $(seq 10); do
    one main build/new 0 0; one main-synced build/new 1 0
    one start old/build/new 0 0; one start-synced old/build/new 1 0
done
for i in 1 2 3; do one main build/new 0 1048576; one main-synced build/new 1 1048576; done
