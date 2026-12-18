#!/usr/bin/env bash
# The driver pack match on the host (docs/DRIVERPACK.md): the test pack
# with its file compressed, the devices of QEMU's i440FX given with /H,
# the same checks as `DRVINST /T /F /A C:\PACK` on QEMU (DRVFIND: PASS),
# a model listed only with one subsystem (SUBSYS\OEMSUB.INF, D08) chosen
# for that subsystem and for no other, and the index made twice must be
# the same.
#   packtest.sh DRVINST SCRATCH
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
drvinst=$1 s=$2
rm -rf "$s"
mkdir -p "$s/win"
cp -r "$root/tests/drivers/pack" "$s/pack"
rm "$s/pack/PACKTEST.TXT"
mkdir -p "$s/pack/NEW/DISK1/FILES"
python3 "$root/scripts/mkszdd.py" "$root/tests/drivers/pack/PACKTEST.TXT" "$s/pack/NEW/DISK1/FILES/PackTest.Tx_"
# A stale loose file next to the INF must lose to the specified source.
echo stale >"$s/pack/NEW/PACKTEST.TXT"
"$drvinst" /X "$s/pack"
cp "$s/pack/DRVINDEX.TXT" "$s/index1"
"$drvinst" /T /Q /F /A /D "$s/win" /H PCI:8086:1237:0:2:060000 /H PCI:8086:7000:0:0:060100 \
    /H PCI:1234:1111:0:2:030000 "$s/pack" | tee "$s/out"
grep -q 'DRVFIND: PASS' "$s/out"
cmp "$root/tests/drivers/pack/PACKTEST.TXT" "$s/win/SYSTEM/PACKTEST.TXT"
# Subsystem-only model lines (Compaq's M6 INF, docs/ATI.md): the exact
# subsystem selects them, another subsystem and none find nothing.
"$drvinst" /F /D "$s/win2" /H PCI:1234:1111:B1110E11:0:030000 "$s/pack" | tee "$s/sub"
grep -q '^  \* .*SUBSYS[\\/]OEMSUB\.INF, PCI\\VEN_1234&DEV_1111&SUBSYS_B1110E11 (rank' "$s/sub"
for sub in B11B0E11 1AF41100 0; do
    "$drvinst" /F /D "$s/win2" /H PCI:1234:1111:$sub:0:030000 "$s/pack" | tee "$s/sub"
    grep -q '^  no driver in the pack$' "$s/sub"
done
"$drvinst" /X "$s/pack" >/dev/null
cmp "$s/index1" "$s/pack/DRVINDEX.TXT"
echo "packtest: PASS"
