#!/usr/bin/env bash
# Writes w32/{gdi32,user32,kernel32}/order.txt anew: which functions of these
# DLLs the desktop uses (docs/BENCH.md, "The desktop's code on fewer pages").
# Counted with tools/qprof on the 486: the start up to the idle desktop, the
# rest of W32PROBE, then LOADGAP's first starts, texts and loads, which must
# not wait for the disk in many places. Needs what scripts/qprof.sh needs and
# the build of CPU=486 with bench.img and LOADGAP's files. To be run when much
# code of these DLLs is new; a list that is behind costs only memory.
#
#   CPU=486 B=build scripts/codeorder.sh [OUT-DIR]      # default build/codeorder
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
out=$(realpath -m "${1:-$b/codeorder}")
mkdir -p "$out"
QPROF_START=1 QPROF_OUT=$out "$root/scripts/qprof.sh" 486 1 1 > "$out/bench.txt"

# LOADGAP with the same plugin: a QEMU that has it on its command line
cat > "$out/qemu" <<'END'
#!/usr/bin/env bash
[[ $1 == --version ]] && exec "$REAL_QEMU" --version
exec "$REAL_QEMU" "$@" -plugin "$QPROF,phase=1"
END
chmod +x "$out/qemu"
export REAL_QEMU=${QEMU:-qemu-system-i386} LIMIT=300
QEMU=$out/qemu QPROF=$out/qprof.so,out=$out/loadgap.out "$root/scripts/loadgap.sh" > "$out/loadgap.txt" 2>&1
STARTS=1 QEMU=$out/qemu QPROF=$out/qprof.so,out=$out/starts.out "$root/scripts/loadgap.sh" > "$out/starts.txt" 2>&1

for d in GDI32 USER32 KERNEL32; do
    python3 "$root/tools/codeorder.py" profile "$out/sym/$d.DLL.nm" "$out/486.out:1-1" "$out/486.out:2-63" \
        "$out/loadgap.out:0-63" "$out/starts.out:0-63" > "$out/$d.txt"
    cp "$out/$d.txt" "$root/w32/${d,,}/order.txt"
done
grep -h '^#' "$root"/w32/{gdi32,user32,kernel32}/order.txt
