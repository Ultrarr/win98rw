#!/usr/bin/env bash
# DRVINST notes a copied driver file that imports Microsoft's Visual C++
# runtime (MFC42.DLL) while the system folder lacks it, and stays quiet
# once the DLL is there (docs/VCREDIST.md, "Drivers that need it").
#   rttest.sh DRVINST SCRATCH
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
drvinst=$1 s=$2
rm -rf "$s"
mkdir -p "$s/win/SYSTEM" "$s/inf"
cp "$root/tests/drivers/rt/RTTEST.INF" "$s/inf/"
python3 "$root/tests/drivers/mkimp.py" "$s/inf/RTUI.DLL" KERNEL32.DLL MFC42.DLL
"$drvinst" /D "$s/win" /S DefaultInstall "$s/inf/RTTEST.INF" | tee "$s/out1"
grep -q 'RTUI.DLL needs MFC42.DLL' "$s/out1"
grep -q 'VC6.VC6RED.EXE' "$s/out1"
: > "$s/win/SYSTEM/MFC42.DLL"
"$drvinst" /D "$s/win" /S DefaultInstall "$s/inf/RTTEST.INF" | tee "$s/out2"
! grep -q 'needs' "$s/out2"
echo "rttest: PASS"
