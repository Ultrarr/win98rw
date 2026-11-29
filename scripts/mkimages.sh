#!/usr/bin/env bash
# Makes two 1.44 MB boot floppies from the FreeDOS base:
#   build/test.img        SHELL=W98RW.COM /T, for automated QEMU runs
#   build/interactive.img FreeCOM shell with W98RW.COM, for 86Box and real hardware
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b="$root/build"
fd="$b/freedos"
for f in boot.img COMMAND.COM; do
    [[ -f "$fd/$f" ]] || { echo "Missing $fd/$f, run scripts/freedos.sh" >&2; exit 1; }
done
[[ -f "$b/W98RW.COM" ]] || { echo "Missing $b/W98RW.COM" >&2; exit 1; }

mk() { # image shell-line
    cp "$fd/boot.img" "$1"
    for f in TEST.COM RESULT.TXT FDCONFIG.SYS; do mdel -i "$1" "::/$f" 2>/dev/null || true; done
    printf '%s\r\n' "$2" > "$b/FDCONFIG.SYS"
    mcopy -o -i "$1" "$b/FDCONFIG.SYS" "$b/W98RW.COM" ::/
}
mk "$b/test.img" 'SHELL=A:\W98RW.COM /T'
mk "$b/interactive.img" 'SHELL=A:\COMMAND.COM A:\ /E:512 /P'
mcopy -o -i "$b/interactive.img" "$fd/COMMAND.COM" ::/
printf 'W98RW\r\n' > "$b/AUTOEXEC.BAT"
mcopy -o -i "$b/interactive.img" "$b/AUTOEXEC.BAT" ::/
rm -f "$b/FDCONFIG.SYS" "$b/AUTOEXEC.BAT"
mdir -i "$b/interactive.img" ::/
