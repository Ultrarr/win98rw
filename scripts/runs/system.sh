# Group "system" (scripts/test-qemu.sh): the system disk (build/system.img,
# scripts/mksystem.sh) and the setup medium.

# Booted from its MBR without a floppy as the primary IDE disk: FreeDOS,
# W98RW and the desktop shell from C:\WINDOWS (scripts/sysboot.py waits for
# the shell, saves a screenshot in the logs and quits QEMU).
system_boot() { # NAME CPU RAM IMAGE DRIVE-OPTIONS
    local base=${logs:?}/$1 watch
    local mon=$base.mon png=$base.png
    log=$base.log ok=1
    rm -f "$log" "$mon" "$png"
    python3 "$root/scripts/sysboot.py" "$log" "$mon" "$png" 90 > "$base.txt" & watch=$!
    boot 120 "$2" "$3" "$log" -monitor "unix:$mon,server,nowait" \
        -drive "file=$4,format=raw,if=none,id=c,snapshot=on" -device "ide-hd,drive=c$5"
    rc=$?
    wait "$watch" || miss 'sysboot.py failed'
    rm -f "$mon"
    cat "$base.txt" >> "$log"
    # quit through the monitor: 0
    case $rc in 0) rc=1 ;; 1) miss 'the machine ended itself' ;; esac
    report "$1" .
}
if group system; then
    for m in $(machines 486:20 pentium3:64); do use "$m"; system_boot "system-$id" "$cpu" "$ram" "$b/system.img" ''; done
fi
# A geometry of 8 heads x 32 sectors, unlike the image's 16 x 63, with an
# MBR and a FreeDOS boot sector that read by CHS, as on a BIOS without the
# INT 13h extensions (the Libretto 20CT's) with a CF card.
if group system && [[ $(machines 486:20) ]]; then
    chs=${logs:?}/system-chs.img mbr=${logs:?}/MBRCHS.BIN
    cp "$b/system.img" "$chs"
    nasm -f bin -DCHSONLY -o "$mbr" "$root/loader/mbr.asm"
    python3 - "$chs" "$mbr" <<'PY'
import sys
with open(sys.argv[1], 'r+b') as f:
    f.write(open(sys.argv[2], 'rb').read()[:446])
    # FreeDOS's boot sector: "test dl,dl / jz read_normal_BIOS" before
    # its INT 13h AH=41h becomes an unconditional jump
    f.seek(63 * 512); bs = f.read(512)
    i = bs.find(b'\xb4\x41\xbb\xaa\x55\x8a\x56\x24\x84\xd2\x74')
    assert i > 0, 'LBA check not found in the boot sector'
    f.seek(63 * 512 + i + 10); f.write(b'\xeb')
PY
    system_boot system-chs-486-20m 486 20 "$chs" ',cyls=957,heads=8,secs=32,bios-chs-trans=none'
    rm -f "$chs" "$mbr"
fi

# The setup medium (docs/SETUP.md): a copy with /T installs on small disks
# from CD and from USB, each of which then starts alone
case $cpu_level in 4) m=486:20 ;; 5) m=pentium,mmx=on:32 ;; *) m=pentium3:64 ;; esac
if { group system || group setup; } && [[ $(machines "$m") ]]; then
    use "$m"
    iso=${logs:?}/setup-test.iso list=${logs:?}/setup.txt
    : > "$list"
    SETUP_ISO=$iso SETUP_ARGS=/T bash "$root/scripts/mksetup.sh" &&
        B=$b python3 "$root/scripts/setuptest.py" "$iso" "$logs" "$qemu" "$cpu" "$ram" | tee "$list"
    [[ ${PIPESTATUS[0]} -eq 0 ]] || { fail=1; [[ -s $list ]] || echo "FAIL setup"; }
    while read -r r name _; do
        [[ $r == PASS ]] && summary+="$name 1/1  "
        [[ $r == FAIL ]] && { summary+="$name 0/1  "; fail=1; }
    done < "$list"
    rm -f "$iso"
fi

# The rest needs one machine
[[ $(machines pentium3:64) ]] && group system || return 0

# VxDs at application time (tests/appytest): APPYTEST from the shell's
# [Startup] on a copy of the system disk. "ondemand": the VxD's first
# request starts the message server; "boot": SYSTEM.INI's [boot] drivers=
# loads the 16-bit driver and the registry's StaticVxD the VxD
appy_run() ( # NAME ARGUMENTS
    d=$(mktemp -d "$logs/appy.XXXXXX") || exit 1
    trap 'rm -rf "$d"' EXIT
    img=$d/c.img i=$d/c.img@@32256 log=$logs/appy-$1.log keys=0
    : > "$log"
    cp "$b/system.img" "$img"
    mcopy -o -i "$i" "$b/APPYTEST.EXE" "$b/APPYTST.VXD" ::/WINDOWS/
    mcopy -o -i "$i" "$b/APPYDRV.DRV" "$b/APPYREF.DRV" "$b/APPYST.VXD" ::/WINDOWS/SYSTEM/
    mcopy -i "$i" ::/WINDOWS/SHELL.INI ::/WINDOWS/SYSTEM.DAT ::/WINDOWS/USER.DAT ::/WINDOWS/SYSTEM.INI "$d/"
    sed -i "s|^\[Startup\]|&\nAPPYTEST=APPYTEST.EXE /T$2|" "$d/SHELL.INI"
    if [[ -n $2 ]]; then
        sed -i 's/^\[boot\]\r$/&\ndrivers=mmsystem.dll power.drv APPYREF.DRV APPYDRV.DRV\r/' "$d/SYSTEM.INI"
        "$b/host/drvinst" /Q /D "$d" "$root/tests/appytest/APPYTEST.INF" 'ROOT\W98RW0003'
    fi
    mcopy -o -i "$i" "$d/SHELL.INI" "$d/SYSTEM.DAT" "$d/SYSTEM.INI" ::/WINDOWS/
    # Enter for the error box, once it is up; the pipe stays open for it
    mkfifo "$d/key"
    boot 60 pentium3 64 "$log" -monitor stdio -drive "$ide,file=$img" < "$d/key" > /dev/null 2>&1 & pid=$!
    exec {key}> "$d/key"
    while kill -0 $pid 2>/dev/null && ! grep -aqE $'^APPYTEST: (PASS|FAIL)\r?$|PANIC' "$log"; do
        sleep 0.5
        if (( keys < 5 )) && grep -aq '^APPYTEST: error box up' "$log"; then
            (( keys++ )) && echo 'sendkey ret' >&$key
        fi
    done
    kill -0 $pid 2>/dev/null && echo quit >&$key
    wait $pid 2>/dev/null
    grep -aq '^APPYTEST: PASS' "$log"
)
appy_run ondemand '' & ondemand=$!
appy_run boot ' /O'; boot=$?
wait $ondemand; ondemand=$?
for r in ondemand boot; do
    result "appy-$r" $(( ! ${!r} ))
    grep -aE '^(APPY|shell:|w16:)' "$logs/appy-$r.log" | indent
done

# What the desktop starts (docs/AUTOSTART.md): WIN.INI, the registry and the
# StartUp folder with programs, batch files and shortcuts, on a copy of the
# system disk. AUTOTEST names each on the debug console.
log=$logs/autostart.log d=${logs:?}/autostart ok=1
rm -rf "$d"
mkdir "$d"
img=$d/c.img i=$d/c.img@@32256 startup='::/WINDOWS/Start Menu/Programs/StartUp'
cp "$b/system.img" "$img"
mmd -i "$i" ::/AUTO
mcopy -i "$i" "$b/AUTOTEST.EXE" ::/AUTO/
for f in LOAD RUN; do
    mcopy -i "$i" "$b/AUTOTEST.EXE" "::/AUTO/$f.EXE"
    printf '@C:\\AUTO\\AUTOTEST.EXE %s-batch\r\n' "${f,,}" > "$d/$f.BAT"
    mcopy -i "$i" "$d/$f.BAT" "::/AUTO/${f}B.BAT"
done
mcopy -i "$i" "$b/AUTOTEST.EXE" "$startup/a program.exe"
printf '@C:\\AUTO\\AUTOTEST.EXE startup-batch\r\n' > "$d/START.BAT"
mcopy -i "$i" "$d/START.BAT" "$startup/a batch file.bat"
mcopy -i "$i" "$b/AUTOTEST.EXE" "$startup/HIDDEN.EXE"
mattrib +h -i "$i" "$startup/HIDDEN.EXE"
mcopy -n -i "$i" ::/WINDOWS/WIN.INI ::/WINDOWS/SYSTEM.DAT ::/WINDOWS/USER.DAT "$d/"
sed -i 's/^load=\r$/load=C:\\AUTO\\LOAD.EXE,C:\\AUTO\\LOADB.BAT\r/; s/^run=\r$/run=C:\\AUTO\\RUN C:\\AUTO\\RUNB.BAT C:\\AUTO\\RUN.LNK\r/' "$d/WIN.INI"
"$b/host/drvinst" /Q /D "$d" /S DefaultInstall "$root/tests/autostart/AUTOTEST.INF"
mcopy -o -i "$i" "$d/WIN.INI" "$d/SYSTEM.DAT" "$d/USER.DAT" ::/WINDOWS/
auto=('AUTOTEST.EXE /L in ' 'LOAD.EXE in C:\AUTO show 7' 'AUTOTEST.EXE load-batch in C:\AUTO '
      'RUN.EXE in C:\AUTO show 1' 'AUTOTEST.EXE run-batch in C:\AUTO ' 'AUTOTEST.EXE run-link in C:\AUTO show 1'
      'AUTOTEST.EXE machine-run in ' 'AUTOTEST.EXE user-run in ' 'AUTOTEST.EXE user-once in '
      'a program.exe in C:\WINDOWS show 1' 'AUTOTEST.EXE startup-batch in C:\WINDOWS '
      'AUTOTEST.EXE startup-link in C:\WINDOWS show 7' 'refused C:\AUTO\RUN.LNK' 'refused C:\WINDOWS\WIN.INI')
timed pentium3 64 '' "$log" -drive "$ide,file=$img"
for (( n = 0; n < 120; n++ )); do
    [[ $(grep -acs "^AUTOTEST: " "$log") -ge ${#auto[@]} ]] && break
    sleep 0.5
done
stop
has -F "${auto[@]/#/AUTOTEST: }"
times ${#auto[@]} '^AUTOTEST: '
never 'AUTOTEST: FAIL' 'PANIC'
result autostart $ok
grep -a '^AUTOTEST: ' "$log" | indent
rm -rf "$d"

# Real-mode initialisation of static VxDs (tests/realinit): SYSTEM.INI's
# device= names one that checks what it is given and one that refuses
log=$logs/realinit.log img=${logs:?}/realinit.img ini=${logs:?}/realinit.ini ok=1
cp "$b/system.img" "$img"
mcopy -o -i "$img@@32256" "$b/REALINIT.VXD" "$b/REALREF.VXD" ::/WINDOWS/SYSTEM/
mcopy -o -n -i "$img@@32256" ::/WINDOWS/SYSTEM.INI "$ini"
sed -i 's/^\[386Enh\]\r$/&\ndevice=REALREF.VXD\r\ndevice=REALINIT.VXD\r/I' "$ini"
printf '\r\n[REALINIT]\r\nLine=one\r\nLine=two\r\nOn=yes\r\nOff=0\r\nWord=zz\r\nDec=1234\r\nHex=1F\r\n' >> "$ini"
mcopy -o -i "$img@@32256" "$ini" ::/WINDOWS/SYSTEM.INI
timed pentium3 64 '' "$log" -drive "$ide,file=$img"
until_line 60 '^REALINIT: |PANIC'
stop
has '^REALINIT: PASS'
never 'REALREF *: FAIL'
result realinit $ok
grep -aE 'REALINIT|REALREF' "$log" | indent
rm -f "$img" "$ini"

# The programs from the system disk's own folders: the tests in C:\TESTS
# find the system DLLs next to KERNEL32.DLL in C:\WINDOWS (a copy of the
# image with an AUTOEXEC.BAT that runs them with /T instead of the shell)
use pentium3:64
log=$logs/system-tests-$id.log img=${logs:?}/system-tests.img bat=${logs:?}/system-tests.bat ini=${logs:?}/system-tests.sys ok=1
cp "$b/system.img" "$img"
# the loader from FDCONFIG.SYS as on the system disk, with /T
printf 'FILES=40\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\nINSTALL=C:\\WINDOWS\\W98RW.COM /T\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\n' > "$ini"
printf '%s\r\n' '@ECHO OFF' 'PATH C:\WINDOWS;C:\TESTS;C:\' 'SET BLASTER=A220 I5 D1 H5 P330 T6' \
    'W32RUN C:\TESTS\W32TEST /T' 'W32RUN C:\TESTS\TTTEST /T' 'W32RUN C:\TESTS\GUITEST /T' 'W32RUN DXTEST /T' 'W32RUN C:\TESTS\D3DTEST /T' \
    'W32RUN C:\TESTS\D3D8TEST /T' 'W32RUN C:\TESTS\D3D9TEST /T' 'W32RUN C:\TESTS\RMTEST /T' 'W32RUN C:\TESTS\AVITEST /T' \
    'W32RUN C:\TESTS\QZTEST /T' 'W32RUN C:\TESTS\COMTEST /T' 'W32RUN C:\TESTS\APPTEST /T' 'W32RUN C:\WINDOWS\REGEDIT /T' \
    'C:\DONE' > "$bat"
mcopy -o -i "$img@@32256" "$bat" ::/AUTOEXEC.BAT
mcopy -o -i "$img@@32256" "$ini" ::/FDCONFIG.SYS
mcopy -o -i "$img@@32256" "$b/DONE.COM" ::/
boot 200 "$cpu" "$ram" "$log" -drive "$ide,file=$img"
rc=$?
rm -f "$img" "$bat" "$ini"
has 'RESULT: PASS' 'W32TEST: PASS' 'TTTEST: the system has the fonts' 'TTTEST: PASS' 'GUITEST: PASS' \
    'GUITEST: a DOS program with DPMI ran in a DOS window' 'DXTEST: PASS' 'D3DTEST: PASS' 'D3D8TEST: PASS' 'D3D9TEST: PASS' \
    'RMTEST: PASS' 'AVITEST: PASS' 'QZTEST: PASS' 'COMTEST: PASS' 'APPTEST: PASS' 'REGEDIT: PASS' 'ALL TESTS DONE'
report "system-tests-$id"
