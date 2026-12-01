#!/usr/bin/env bash
# Where the time goes in the benchmarks (docs/BENCH.md, "Profiling"):
# boots build/bench.img on one profile under -icount with the qprof plugin
# (tools/qprof), which counts the instructions executed at each address in
# the phases W32PROBE marks, then prints the busiest functions per phase.
#
#   scripts/qprof.sh [PROFILE [PHASES [TOP]]]   # e.g. pentium 5,7 30
#
# Needs QEMU with plugins and its qemu-plugin.h (QEMU_PLUGIN_H=dir if not
# next to the QEMU binary or in /usr/include), glib, and the build (make
# images; CPU=pmmx or CPU=p2 for those builds). Unstripped copies of the Win32 binaries are linked for the
# symbols with the same commands as the Makefile, minus -s.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
out=${QPROF_OUT:-$b/qprof}
qemu=${QEMU:-qemu-system-i386}
mkdir -p "$out/sym"
inc=${QEMU_PLUGIN_H:-}
if [[ -z $inc ]]; then
    for d in "$(dirname "$(command -v "$qemu")")/../include" /usr/include /usr/include/qemu \
             "$root/build/freedos-src/scripts/libretto/qemu"; do
        [[ -f $d/qemu-plugin.h ]] && { inc=$d; break; }
    done
fi
[[ -n $inc ]] || { echo "qemu-plugin.h not found: set QEMU_PLUGIN_H" >&2; exit 1; }
cc -O2 -shared -fPIC -I"$inc" $(pkg-config --cflags glib-2.0) -o "$out/qprof.so" "$root/tools/qprof/qprof.c"

# symbols: the Makefile's own commands without -s, into $out/sym
cd "$root"
for t in KERNEL32.DLL USER32.DLL GDI32.DLL SHELL.EXE W32PROBE.EXE FM.EXE; do
    make -B -n CPU="$build_cpu" B="$b" "$b/$t" 2>/dev/null | sed -e :a -e '/\\$/N; s/\\\n//; ta' | grep -E 'gcc' |
        sed -e 's/ -s / /' -e "s#[[:space:]]-o $b/$t # -o $out/sym/$t #" -e "s# -o \\\$@ # -o $out/sym/$t #" |
        bash >/dev/null 2>&1 || echo "no symbols for $t" >&2
    [[ -f $out/sym/$t ]] && ${MINGW_NM:-i686-w64-mingw32-nm} -n "$out/sym/$t" > "$out/sym/$t.nm"
done
nm -n "$b/kernel.elf" > "$out/sym/kernel.nm"

p=${1:-pentium}
case $p in
    486) qcpu=486,tsc=on ram=20 shift=5 ;;
    pentium) qcpu=pentium,mmx=on ram=32 shift=3 ;;
    pentium3) qcpu=pentium3 ram=64 shift=1 ;;
    *) echo "profile: 486, pentium or pentium3" >&2; exit 1 ;;
esac
log="$out/$p.log"
rm -f "$log" "$out/$p.out"
"$qemu" -cpu "$qcpu" -m "$ram" -icount "shift=$shift,sleep=off" \
    -rtc base=2026-01-15T12:00:00 -vga cirrus -display none -no-reboot \
    -nic none -monitor none -serial none -debugcon "file:$log" \
    -drive "file=$b/bench.img,format=raw,if=floppy,snapshot=on" -boot a \
    -drive "file=$b/bench-hd.img,format=raw,if=ide,index=0,snapshot=on" \
    -plugin "$out/qprof.so,out=$out/$p.out" &
pid=$!
start=$(date +%s)
until grep -q 'PROBE done' "$log" 2>/dev/null; do
    kill -0 $pid 2>/dev/null || break
    (( $(date +%s) - start > ${BENCH_TIMEOUT:-900} )) && break
    sleep 1
done
kill $pid 2>/dev/null; wait $pid 2>/dev/null || true
grep -a 'IDLE\|LAUNCH\|UI ' "$log" || true
python3 "$root/tools/qprof/qprof.py" "$out/$p.out" "$out/sym" ${2:+"$2"} ${3:+"$3"}
