#!/bin/bash
# soundcost.sh SETUP [IMG] : where the processor goes during one NFS II SE race window, by module and
# source file, under the qprof plugin (tools/qprof). Plan item F06: WINMM, the DirectSound mixer and the
# PC speaker timer timed separately on the same scene, with a sound-off control.
#   SETUP = off   no sound device, W98RW_PCSPK=0 (the game finds no DirectSound device: the control)
#           spk   no sound device, the PC speaker (WINMM's speaker driver, the 18.6 kHz timer)
#           sb16  QEMU's Sound Blaster 16 (WINMM's SB driver, DMA)
#           ac97  QEMU's AC'97 (WINMM's AC'97 driver, bus master)
#   IMG   = a Pentium MMX system.img built from this tree (default build/pmmx/system.img); the symbols come
#           from the same build directory (B, default build/pmmx), relinked without -s as scripts/qprof.sh does.
# Prints the window's instructions by component and the primary unlocks per second in it; keeps the
# plugin output and the summary in $WORK/soundcost-SETUP.*. About 15 minutes per setup.
# Needs what nfs2bench.sh needs, plus qemu-plugin.h of the QEMU in use (QEMU_PLUGIN_H=dir) and glib.
set -e
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
setup=$1; b=${B:-build/pmmx}; sys=${2:-$root/$b/system.img}
work=${WORK:-/tmp/nfs2bench}; mkdir -p $work
export MON=${MON:-$work/mon-$setup.sock}
case $setup in
  off) qx=; pcspk=0 ;;
  spk) qx=; pcspk= ;;
  sb16) qx="-audiodev none,id=snd -device sb16,audiodev=snd"; pcspk= ;;
  ac97) qx="-audiodev none,id=snd -device AC97,audiodev=snd"; pcspk= ;;
  *) echo "setup: off, spk, sb16 or ac97" >&2; exit 1 ;;
esac
# 1. the plugin and the symbols (once per build)
sym=$work/sym; mkdir -p $sym
inc=${QEMU_PLUGIN_H:-/usr/include}; [ -f $inc/qemu-plugin.h ] || { echo "qemu-plugin.h not in $inc: set QEMU_PLUGIN_H" >&2; exit 1; }
[ -f $work/qprof.so ] || cc -O2 -shared -fPIC -I$inc $(pkg-config --cflags glib-2.0) -o $work/qprof.so $root/tools/qprof/qprof.c
if [ ! -f $sym/kernel.nm ]; then
  cd $root
  for t in KERNEL32.DLL USER32.DLL GDI32.DLL WINMM.DLL DSOUND.DLL DDRAW.DLL drivers/SOUND/RWSB.DLL drivers/SOUND/RWSPK.DLL \
           drivers/SOUND/RWAC97.DLL drivers/DISPLAY/RWCIRRUS.DLL; do
    n=$(basename $t)
    make -B -n CPU=pmmx B=$b $b/$t 2>/dev/null | sed -e :a -e '/\\$/N; s/\\\n//; ta' | grep -E 'gcc' | grep -v ' -c ' |
      sed -e 's/ -s / /' -e "s#[[:space:]]-o $b/$t # -o $sym/$n #" -e "s# -o \\\$@ # -o $sym/$n #" | bash >/dev/null 2>&1 ||
      echo "no symbols for $t" >&2
    [ -f $sym/$n ] && i686-w64-mingw32-nm -n $sym/$n > $sym/$n.nm
  done
  nm -n $b/kernel.elf > $sym/kernel.nm
  # function -> source file, from the objects
  for d in $b/kernel $b/obj/WINMM $b/obj/DSOUND $b/obj/DSMIX $b/obj/DDRAW $b/obj/KERNEL32 $b/obj/USER32 $b/obj/GDI32; do
    find $d -name '*.o' | while read o; do nm --defined-only $o 2>/dev/null | awk -v f=${o#$b/} '$2 ~ /^[tT]$/ {print $3, f}'; done
  done > $sym/files.txt
  cd - >/dev/null
fi
# 2. game files and the profiling DDRAP (once)
g=$work/NFS2SE-phase
if [ ! -f $g/NFS2SEN.EXE ]; then
  rm -rf $work/nfs2 && (cd $work && cat /mnt/project-files/gamess/xfer/nfs/nfs2.zip.part0* > nfs2.zip && unzip -q nfs2.zip) && mv $work/nfs2 $g
  rm -f $g/unins000.* $g/nfs2-uninstall-hkcu-actual.reg; mv $g/nfs2-registry.reg $work/NFS2.REG
  python3 - $g/NFS2SEN.EXE <<'P'
import sys; d=open(sys.argv[1],'rb').read(); i=d.find(b'DDRAW.dll'); assert d.count(b'DDRAW.dll')==1
open(sys.argv[1],'wb').write(d[:i]+b'DDRAP.dll'+d[i+9:])
P
  i686-w64-mingw32-gcc -O2 -march=i486 -shared -DNFS2_PROFILE -DNFS2_PHASE -o $g/DDRAP.DLL $here/ddrap.c $here/ddrap.def -lwinmm -luuid -ldxguid
fi
# 3. a fresh disk
img=$work/sc-$setup.img; cp --sparse=always "$sys" $img; I=$img@@32256
mmd -i $I ::/GAMES 2>/dev/null || true; mcopy -s -o -i $I $g ::/GAMES/NFS2SE; mcopy -o -i $I $work/NFS2.REG ::/NFS2.REG
printf 'REGEDIT /S C:\\NFS2.REG\r\nCD \\GAMES\\NFS2SE\r\nSTART /W NFS2SEN.EXE\r\n' > $work/N2.BAT; mcopy -o -i $I $work/N2.BAT ::/N2.BAT
mtype -i $I ::/WINDOWS/SHELL.INI > $work/shell.ini; printf 'NFS=C:\\N2.BAT\r\n' >> $work/shell.ini; mcopy -o -i $I $work/shell.ini ::/WINDOWS/SHELL.INI
if [ -n "$pcspk" ]; then mtype -i $I ::/AUTOEXEC.BAT | sed 's/\r$//' | awk -v v=$pcspk 'NR==2{print "SET W98RW_PCSPK=" v} {print}' | sed 's/$/\r/' > $work/ae.bat; mcopy -o -i $I $work/ae.bat ::/AUTOEXEC.BAT; fi
# 4. run until the window ends
log=$work/soundcost-$setup.log out=$work/soundcost-$setup.out; rm -f $MON $log $out
qemu-system-i386 -cpu pentium,mmx=on -m 32 -icount shift=3,sleep=off -rtc base=2026-01-15T12:00:00,clock=vm -vga cirrus \
  -display none -no-reboot -nic none -monitor unix:$MON,server,nowait -serial none -debugcon file:$log \
  -drive file=$img,format=raw,if=ide,index=0 -boot c $qx -plugin $work/qprof.so,out=$out &
q=$!
trap 'kill $q 2>/dev/null' EXIT
sleep 60
python3 -I $here/tostart.py 1500 > $work/tostart-sc-$setup.log || { echo "menu not reached, see $work/tostart-sc-$setup.log"; exit 1; }
t=0; until grep -aq 'PHASEMARK 0' $log; do sleep 10; t=$((t+10)); [ $t -lt ${TIMEOUT:-2400} ] || { echo "no end of the window"; exit 1; }; done
echo "screendump $work/sc-$setup.ppm" | socat - unix-connect:$MON >/dev/null; sleep 1
echo quit | socat - unix-connect:$MON >/dev/null; wait $q || true; trap - EXIT
python3 $here/soundcost.py $setup $out $log $sym $g | tee $work/soundcost-$setup.txt
