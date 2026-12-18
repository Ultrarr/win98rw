#!/bin/bash
# nfs2bench.sh REF|IMG [RACE_S] : NFS II SE race speed on the P-MMX profile, no sound (W98RW_PCSPK=0).
#   REF  = branch / sha / PR number (pr/268) of Ultrarr/win98rw: built here (make CPU=pmmx system), ~7 min
#   IMG  = a ready pmmx system.img (e.g. the CI artifact win98rw-system-pmmx): no build
# Prints primary-surface unlocks per second over the last 60 s of game time (~20 unlocks per frame).
# Needs qemu-system-i386, mtools, socat, python3-pil, i686-w64-mingw32-gcc and the build tools of scripts/deps.sh.
# The game is not in the repository: NFS2_ZIP names the zip of an installed NFS II SE folder (top folder nfs2/,
# with nfs2-registry.reg); default: the parts in the project's shared folder.
# Env: SOUND=1 keeps the PC speaker, RACE (or 2nd arg), QEMU_EXTRA, MON, WORK, REPO. See README.md.
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$1 race=${2:-${RACE:-90}}
work=${WORK:-/tmp/nfs2bench}; mkdir -p $work
export MON=${MON:-$work/mon.sock}
repo=${REPO:-$work/win98rw}
# 1. system.img
if [ -f "$src" ]; then sys=$src; tag=$(basename "$src" .img)
else
  [ -d $repo/.git ] || git clone -q https://github.com/Ultrarr/win98rw $repo
  case $src in pr/*) ref=refs/pull/${src#pr/}/head ;; *) ref=$src ;; esac
  git -C $repo fetch -q origin "$ref" && git -C $repo checkout -q --detach FETCH_HEAD
  tag=$(git -C $repo rev-parse --short HEAD)
  echo "building $src = $tag"
  make -C $repo -j$(nproc) CPU=pmmx SYSTEM_MB=1200 system > $work/build-$tag.log 2>&1 || { tail $work/build-$tag.log; exit 1; }
  sys=$repo/build/pmmx/system.img
fi
# 2. game files (once)
g=$work/NFS2SE
if [ ! -f $g/NFS2SEN.EXE ]; then
  if [ -n "$NFS2_ZIP" ]; then cp "$NFS2_ZIP" $work/nfs2.zip
  else cat /mnt/project-files/gamess/xfer/nfs/nfs2.zip.part0* > $work/nfs2.zip; fi
  rm -rf $work/nfs2 && (cd $work && unzip -q nfs2.zip) && mv $work/nfs2 $g
  rm -f $g/unins000.* $g/nfs2-uninstall-hkcu-actual.reg; mv $g/nfs2-registry.reg $work/NFS2.REG
  python3 - $g/NFS2SEN.EXE <<'P'
import sys; d=open(sys.argv[1],'rb').read(); i=d.find(b'DDRAW.dll'); assert d.count(b'DDRAW.dll')==1
open(sys.argv[1],'wb').write(d[:i]+b'DDRAP.dll'+d[i+9:])
P
  i686-w64-mingw32-gcc -O2 -shared -o $g/DDRAP.DLL $here/ddrap.c $here/ddrap.def -lwinmm -luuid -ldxguid
fi
# 3. test image: fresh copy every run (game and system write to the disk)
img=$work/run-$tag.img; cp --sparse=always "$sys" $img; I=$img@@32256
mmd -i $I ::/GAMES 2>/dev/null || true; mcopy -s -o -i $I $g ::/GAMES/; mcopy -o -i $I $work/NFS2.REG ::/NFS2.REG
printf 'REGEDIT /S C:\\NFS2.REG\r\nCD \\GAMES\\NFS2SE\r\nSTART /W NFS2SEN.EXE\r\n' > $work/N2.BAT; mcopy -o -i $I $work/N2.BAT ::/N2.BAT
mtype -i $I ::/WINDOWS/SHELL.INI > $work/shell.ini; printf 'NFS=C:\\N2.BAT\r\n' >> $work/shell.ini; mcopy -o -i $I $work/shell.ini ::/WINDOWS/SHELL.INI
if [ -z "$SOUND" ]; then mtype -i $I ::/AUTOEXEC.BAT | sed 's/\r$//' | awk 'NR==2{print "SET W98RW_PCSPK=0"} {print}' | sed 's/$/\r/' > $work/ae.bat; mcopy -o -i $I $work/ae.bat ::/AUTOEXEC.BAT; fi
# 4. run
log=$work/klog-$tag.log; rm -f $MON $log
qemu-system-i386 -cpu pentium,mmx=on -m 32 -icount shift=3,sleep=off -rtc base=2026-01-15T12:00:00,clock=vm -vga cirrus \
  -display none -no-reboot -nic none -monitor unix:$MON,server,nowait -serial none -debugcon file:$log \
  -drive file=$img,format=raw,if=ide,index=0 -boot c $QEMU_EXTRA &
q=$!
trap 'kill $q 2>/dev/null' EXIT
sleep 40
python3 -I $here/tostart.py 600 > $work/tostart-$tag.log || { echo "menu not reached, see $work/tostart-$tag.log"; exit 1; }
sleep $race
echo "screendump $work/race-$tag.ppm" | socat - unix-connect:$MON >/dev/null; sleep 1
echo quit | socat - unix-connect:$MON >/dev/null; wait $q || true
python3 - $log $tag <<'P'
import sys,re
L=[]
for m in re.finditer(r'FPSMARK ([0-9 ]+)', open(sys.argv[1],'rb').read().decode('latin1')):
    f=m.group(1).split()
    if len(f)>=5: L.append((int(f[0]),int(f[4])))
t1,p1=L[-1]; t0,p0=next(x for x in L if x[0]>=t1-60000)
if p1==p0: sys.exit("no primary unlocks: not in the race (see the race-*.ppm screenshot)")
print(f"{sys.argv[2]}: {(p1-p0)*1000/(t1-t0):.1f} primary unlocks/s over {(t1-t0)/1000:.0f} s of game time")
P
