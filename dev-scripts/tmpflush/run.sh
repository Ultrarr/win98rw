#!/bin/bash
gcc -shared -fPIC -O2 -o /tmp/shim.so dev-scripts/tmpflush/shim.c -ldl
chmod +x dev-scripts/tmpflush/qemu.sh
export QEMU=$PWD/dev-scripts/tmpflush/qemu.sh SHIM_LOG=/tmp/shim.log CPU=486 PROFILE=486 ICOUNT= WAITPROBE=1 DISKBG_TIMEOUT=60
one() { # name dir unsafe
    UNSAFE=$3 DISKBG_BPS=0 B=$2 bash scripts/diskbg.sh > /tmp/o.log 2>&1
    echo "R $WHAT $1 small=$(grep -o 'flush_small ms=[0-9]*' /tmp/o.log | cut -d= -f2) large=$(grep -o 'flush_large ms=[0-9]*' /tmp/o.log | cut -d= -f2) done=$(grep -c 'WAITPROBE done' /tmp/o.log) dirty=$(awk '/^(Dirty|Writeback):/{s+=$2}END{print int(s/1024)}' /proc/meminfo)MB syncs: $(awk 'NR==1{t=$1;next}{printf "%.2fs:%.0f ", $1-t, $2}' /tmp/shim.log)"
}
grep . /proc/sys/vm/dirty_*; df -h . /tmp
# as after unpacking a build: files being written out by the host all the time
WHAT=busy
( while :; do for k in 1 2 3 4 5 6 7 8; do dd if=/dev/urandom of=big$k bs=1M count=200 2>/dev/null; sleep 1; done; done ) & w=$!
sleep 25
for i in $(seq 14); do one main build/new 0; one start old/build/new 0; one main-unsafe build/new 1; one start old/build/new 0; one main build/new 0; done
kill $w; rm -f big*; sync
WHAT=quiet
for i in 1 2 3; do one main build/new 0; one start old/build/new 0; one main-unsafe build/new 1; done
