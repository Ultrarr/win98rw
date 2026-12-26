#!/usr/bin/env bash
# What DirectInput's calls cost a game, on win98rw and on Windows 98 SE:
# DINSPEED.EXE (tools/dinspeed, docs/directx/dinput.md) in QEMU, with keys and
# mouse steps from the monitor while it asks for them. Prints its lines.
#   scripts/dinspeed.sh [/8]    /8: DINPUT8.DLL
# B= picks the build, SE=IMAGE runs it on a copy of a disk with Windows 98 SE
# (partition at sector 63), QCPU= and RAM= the machine (a Pentium MMX, 64 MiB),
# ICOUNT= the 2^n ns an instruction takes (3), KEEP=file appends the whole log.
set -uo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build/pmmx}
source "$root/scripts/guest.sh"
source "$root/scripts/probe.sh"
machine_cpu=${QCPU:-pentium,mmx=on} machine_ram=${RAM:-64}
probe_disk "${SE:-}"
put "${EXE:-$b/DINSPEED.EXE}" ::/DINSPEED.EXE
if [[ -n ${SE:-} ]]; then
    probe_in_win_ini "C:\\DINSPEED.EXE${1:+ $1}"
else
    put "$b/DINPUT.DLL" "$b/DINPUT8.DLL" "$b/WINMM.DLL" ::/
    probe_in_shell "DINSPEED.EXE${1:+ $1}"
    probe_autoexec ''
fi
timed "$machine_cpu" "$machine_ram" "${ICOUNT-3}" "$log" -drive "$disk" -monitor "unix:$tmp/mon,server,nowait"
python3 "$root/scripts/dinspeed-input.py" "$log" "$tmp/mon" &
servers+=($!)
until_line "${LIMIT:-300}" '^DINSPEED done|panic:' || echo "DINSPEED: no end"
stop
probe_lines DINSPEED
