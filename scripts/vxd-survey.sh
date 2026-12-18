#!/usr/bin/env bash
# Boots each VxD of a directory on its own under the kernel in QEMU and
# lists what happened: loaded, failed init, crashed or hung, and the VMM
# services it asked for that we do not have yet.
#   scripts/vxd-survey.sh DIR [VXD...]
#   scripts/vxd-survey.sh --iosubsys DIR [VXD...]
# With --iosubsys the files go to SYSTEM\IOSUBSYS, where the kernel's IOS
# loads them as Windows 98 does, and each says whether IOS registered it
# and whether it stayed after AEP_BOOT_COMPLETE (NOT-LOADED: our IOS did
# not load it; it loads *.VXD there, and ESDI_506.PDR for the IDE node).
# QEMU_EXTRA adds QEMU options (QEMU_EXTRA="-device sb16"); BLASTER, when
# set, is set in DOS too, so the kernel builds a Sound Blaster device node.
# WITH="VCOMM.VXD ..." loads those VxDs of DIR first (what the VxD under
# test links to), as Windows 98 would. Our own NTKERN.VXD is in SYSTEM as
# on the system disk, for the VxDs that use NTKERN's services.
# LOGS=DIR keeps each kernel log there as VXD.log.
# DIR holds VxD files from a licensed Windows 98 install. They are only
# copied into a temporary image here: never commit them or upload them.
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b="${B:-$root/build}"; [[ $b = /* ]] || b="$root/$b"
ios=0
[[ ${1:-} == --iosubsys ]] && { ios=1; shift; }
dir=${1:?usage: vxd-survey.sh [--iosubsys] DIR [VXD...]}; shift
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
names=("$@")
[[ ${#names[@]} -eq 0 ]] && names=($(cd "$dir" && ls))
for v in "${names[@]}"; do
    img="$tmp/try.img"
    cp "$b/test.img" "$img"
    c="$img@@32256"                 # the partition of the test disk
    # the test disk's own IOS test driver would load too: leave only $v
    mdel -i "$c" ::/SYSTEM/IOSUBSYS/IOSTEST.VXD 2>/dev/null
    mcopy -o -i "$c" "$b/NTKERN.VXD" ::/SYSTEM/
    for w in ${WITH:-}; do mcopy -o -i "$c" "$dir/$w" ::/; done
    if ((ios)); then
        mmd -i "$c" ::/SYSTEM/IOSUBSYS 2>/dev/null
        mcopy -o -i "$c" "$dir/$v" ::/SYSTEM/IOSUBSYS/
        run=TESTVXD.VXD
    else
        mcopy -o -i "$c" "$dir/$v" ::/
        run="${WITH:+$WITH }$v"
    fi
    { printf '@ECHO OFF\r\n'
      [[ -n ${BLASTER:-} ]] && printf 'SET BLASTER=%s\r\n' "$BLASTER"
      ((ios)) && printf 'SET W98RW_IOSLOG=1\r\n'
      printf 'W98RW /T %s\r\nDONE\r\n' "$run"; } > "$tmp/AUTOEXEC.BAT"
    mcopy -o -i "$c" "$tmp/AUTOEXEC.BAT" ::/
    timeout 20 qemu-system-i386 -cpu pentium3 -m 64 -display none -no-reboot -nic none \
        -monitor none -serial none -debugcon "file:$tmp/log" \
        -device isa-debug-exit,iobase=0xf4,iosize=0x01 ${QEMU_EXTRA:-} \
        -drive "file=$img,format=raw,if=ide,snapshot=on" -boot c >/dev/null 2>&1
    if grep -q PANIC "$tmp/log"; then st=CRASH
    elif ! grep -q 'ALL TESTS DONE' "$tmp/log"; then st=HANG
    elif ((ios)); then
        name=$(grep -a "^ios: ${v^^} loaded" "$tmp/log" >/dev/null && grep -a "^ios: .*registered (load groups" "$tmp/log" | grep -v IOSTEST | head -1 | sed 's/^ios: \(.*\) registered.*/\1/')
        if ! grep -aq "^ios: ${v^^} \(loaded\|failed\)" "$tmp/log"; then st=NOT-LOADED
        elif [[ -z $name ]]; then st=FAILED
        elif grep -aq "^ios: $name unloads" "$tmp/log"; then st=UNLOADED
        else st=RUNNING; fi
    elif grep -av '^ios:' "$tmp/log" | grep -q 'not loaded'; then st=FAILED
    elif grep -aiq "^le: ${v}: [0-9]* objects" "$tmp/log" && grep -aq '^vmm: [0-9]* VxD(s) running' "$tmp/log"; then st=RUNNING
    else st=NOT-LOADED; fi
    echo "$st $v"
    [[ -n ${LOGS:-} ]] && { mkdir -p "$LOGS"; cp "$tmp/log" "$LOGS/$v.log"; }
    grep -aE 'not implemented|not available|not loaded|PANIC|^ios: .*(registered|unloads|failed|unit [0-9]+:)|le: .*: [a-z]|configmg: .*(started|take)' "$tmp/log" | grep -v 'objects,' \
        | { if ((ios)); then grep -av "ESDI_506.PDR not loaded (VXDLDR error 3)"; else grep -av '^ios:'; fi; } | sed 's/^/    /'
done
