#!/usr/bin/env bash
# Boots the test disks (scripts/mkimages.sh) in QEMU and checks the logs.
# The main run boots build/test.img as the IDE disk C: for each CPU/RAM
# profile: the loader starts the kernel, DOS continues in VM 1 and the
# tests pass (each powers QEMU off on failure; DONE.COM on success). The
# machine has a Sound Blaster 16 at 220h, IRQ 5, DMA 1 and 5 for SBTEST and
# SNDTEST and DSTEST; QEMU records what the card plays (logs/*.wav) and
# wavcheck.py looks for their tones in it. The run writes to a copy of the
# disk, which fsck.fat checks afterwards; build/floppy.img is in drive A:
# for HDTEST's BIOS floppy read. The other runs boot their own disks
# with snapshot=on (their writes are dropped). scripts/qemu-input.py
# sends keys and mouse events for DOSPRMPT, SHELL and DITEST through the monitor.
# Profiles follow the core laptops: 486 with 20 MiB (Libretto 20CT),
# Pentium MMX with 32 MiB (Libretto 70CT), Pentium III class with 64 MiB.
# QEMU=path picks the emulator binary, LOGS=dir the log folder, REPEAT=n
# boots every profile n times (for rare hangs), PROFILES="486 pentium3"
# limits the profiles; SUMMARY counts the passes.
# CPU=pmmx or CPU=p2 tests those builds (B=dir, scripts/cpu.sh): only on
# the profiles whose CPU can run them, and once more on the CPU just below,
# where the loader must refuse to start (exit code 9).
# TEST_GROUPS= picks groups of runs (default all): "main" the boot with all
# the tests on each profile and the refusal on the CPU below, "sound" the
# other sound chips, the PC speaker, recording and native sound drivers, "video" the Cirrus and
# ATI chip drivers and the WDM layer on QEMU's edu device, "system" the
# system disk and a file system driver through IFSMgr, "usb" the USB stack, "serial" the
# serial port (also part of "main"), "setup" the setup medium (part of "system"); CI runs them in parallel jobs.
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
repeat=${REPEAT:-1}
profiles=${PROFILES:-}
groups=" ${TEST_GROUPS:-main sound video system usb} "
want() { [[ $groups == *" $1 "* ]]; }   # a group of TEST_GROUPS
"$qemu" --version | head -1
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
logs=${LOGS:-$b/logs}
mkdir -p "$logs"
fail=0
summary=
want main && for p in "486 20" "pentium,mmx=on 32" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="${1%%,*}-${2}m" passed=0
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    for ((run = 1; run <= repeat; run++)); do
        log="$logs/$name.log"; [[ $repeat -gt 1 ]] && log="$logs/$name-$run.log"
        rm -f "${log%.log}.wav"
        start=$(date +%s%N)
        # Guest input through the monitor (qemu-input.py)
        mon="$logs/$name.mon"
        rm -f "$log" "$mon"
        # the IDE disk is written for real (a copy): fsck.fat checks it after
        hd="${log%.log}-hd.img"
        cp "$b/test.img" "$hd"
        python3 "$root/scripts/qemu-input.py" "$log" "$mon" &
        input=$!
        # the main run holds every test: 112 s of 120 on main by 15.12,
        # so it gets more room than the single-test runs; 156 to 178 s on
        # CI's machines by 23.12, whose speed differs by half; 215 s on
        # the slower ones since then
        timeout 360 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot \
            -nic none -monitor "unix:$mon,server,nowait" -serial none \
            -audiodev wav,id=snd,path="${log%.log}.wav" -device sb16,audiodev=snd \
            -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$hd,format=raw,if=ide" \
            -drive "file=$b/floppy.img,format=raw,if=floppy,snapshot=on" -boot c
        rc=$?
        wait "$input"
        rm -f "$mon"
        ms=$(( ($(date +%s%N) - start) / 1000000 ))
        # isa-debug-exit: status = (code << 1) | 1, so loader code 0 -> 1
        ok=1
        for want in 'RESULT: PASS' 'V86TEST: PASS' 'HDTEST: PASS' 'LBA, DMA, "' 'XMSTEST: PASS' 'EMSTEST: PASS' 'VCPITEST: PASS' 'ems: EMS 4.0, page frame at d000' 'PICTEST: PASS' 'DPMITEST: PASS' 'dpmi: bad client memory' 'dpmi: bad client memory at c0100ff4 (to be written' 'VMTEST: PASS' 'DOSWTEST: PASS' 'DOSWTEST: a key left in the keyboard controller still comes' 'VXDTEST: PASS' 'SVCTEST: PASS' 'DEVTEST: PASS' 'IOSTEST: PASS' 'SBTEST: PASS' 'ARBTEST: PASS' 'sndarb: VM 2 takes the sound card' 'W32TEST: PASS' 'DIOCTEST: PASS' 'DIOCTEST: a 16-bit handler in a second program: PASS' 'CONTEST: PASS' 'CRTTEST: PASS' 'NLSTEST: PASS' 'TTTEST: PASS (TrueType)' 'TTTEST: PASS (raster)' 'TTTEST: MS Sans Serif is W98RW' 'DRVINST: PASS' 'DRVFIND: PASS' 'CONTROL: PASS' 'GUITEST: PASS' 'EXITPROB: PASS' 'STKPROBE: PASS' 'STRTPROB: PASS' 'GUITEST: a DOS program with DPMI ran in a DOS window' 'GUITEST: Close Program ended a program that did not respond' 'watchdog: thread [0-9]* ended by Ctrl+Alt+Del' 'GUITEST: the watchdog ended a thread stuck in a system DLL' 'PENPROBE: PASS' 'CLRPROBE: PASS' 'HATCHPRB: PASS' 'PATHPRB: PASS' 'FONTPRB: PASS' 'ROTPRB: PASS' 'APIPROBE: PASS' 'DLLPROB: PASS' 'DRUNTEST: PASS' 'dosrun: the desktop is back' 'SWAPTEST: PASS' 'swap: C:.pagefile.swap, ' 'APMTEST: PASS' 'apm: BIOS 102, version 102' 'APMTEST: standby: asked, told, woke' 'DBGTEST: PASS' 'DOSPRMPT: PASS' 'MOUSTEST: PASS' 'GFXTEST: PASS' 'DOSPRMPT: graphics full screen and back' 'DOSPRMPT: a DOS/4GW program ran in the window' 'DOSPRMPT: a VCPI program got no VCPI in the window, then MS-DOS mode was offered' 'WINXTEST: PASS' 'WINXTEST: PASS (without the desktop)' 'winexec: VM 1 has no desktop: ' 'DOSPRMPT: START /W waited for a Windows program' 'CLIPTEST: PASS' 'DOSPRMPT: CLIPTEST copied text between a DOS program and the desktop' 'DOSPRMPT: DPMITEST ran in the window' 'INT 10h through 0302h sets a mode the DOS window shows' "dpmi: VM [0-9]*'s host is gone" 'driver testvxd.vxd (registry)' 'SHELL: PASS' 'REGTEST: PASS' 'APPTEST: PASS' 'FSTEST: PASS' 'COMTEST: PASS' 'REGEDIT: PASS' 'W16TEST: PASS' 'SNDTEST: PASS' 'DSTEST: mixer forced by W98RW_DSCPU=pentium: PASS' 'RECTEST: PASS' 'DITEST: PASS' 'DXTEST: PASS' 'DXTEST: video memory heap: [0-9]* surfaces: PASS' 'DXTEST: blitters forced by W98RW_DDCPU=pentium: PASS' 'HALTEST: HAL of the display driver, [0-9]* checks: PASS' 'D3DTEST: PASS' 'D3DTEST: pixel loops forced by W98RW_D3DSPAN=generic: PASS' 'D3D8TEST: PASS' 'D3D9TEST: PASS' 'RMTEST: PASS' 'AVITEST: PASS' 'QZTEST: PASS' 'registry: SYSTEM.DAT' 'vcache: 320 KiB from the settings' 'ALL TESTS DONE'; do
            grep -q "$want" "$log" || ok=0
        done
        # DPMITEST lets a CPU without CPUID's DE bit miss the watchpoint
        # (86Box does). QEMU's debug registers work, so here it is a failure
        grep -q 'DPMITEST: a watchpoint (0B00h) triggered on a write' "$log" || ok=0
        grep -q 'DPMITEST: no watchpoint hit' "$log" && ok=0
        grep -q 'DIOCTEST: two VMM time-outs signalled two waits: PASS' "$log" || ok=0
        grep -q 'DXTEST: windowed 16 bpp: PASS' "$log" || ok=0
        grep -q 'DOSPRMPT: Alt+Enter round trip: PASS' "$log" || ok=0
        grep -q 'MOUSTEST: 00h/21h 5 buttons, 11h unchanged: PASS' "$log" || ok=0
        grep -q 'MOUSTEST: BACK 1E58 6158 1E58' "$log" || ok=0
        # QEMU's VGA (1234:1111) has no driver: the standard PCI adapter
        # of Windows 98 SE, in the registry and EnumDisplayDevices (E07);
        # Display\0000 and 0001 are the test drivers W16MODE's and W16H555's
        grep -qF '"Standard PCI Graphics Adapter (VGA)" flags 15 id "PCI\VEN_1234&DEV_1111&SUBSYS_11001AF4&REV_02\BUS_00&DEV_02&FUNC_00" key "System\CurrentControlSet\Services\Class\Display\0002"' "$log" || ok=0
        grep -qF 'Class\Display\0002\MatchingDeviceId = "PCI\CC_0300"' "$log" || ok=0
        grep -qF '\CompatibleIDs = "PCI\VEN_1234&DEV_1111&REV_02,PCI\VEN_1234&DEV_1111,PCI\VEN_1234&CC_030000,PCI\VEN_1234&CC_0300,PCI\VEN_1234,PCI\CC_030000,PCI\CC_0300"' "$log" || ok=0
        grep -q 'W16TEST: GDI driver object: PASS' "$log" || ok=0
        # A missing or malformed DLL would also give two null handles.
        (( $(grep -c '^w16: W16FAIL: LibMain failed' "$log") >= 2 )) || ok=0
        grep -q 'HALTEST: rectangular heap: PASS' "$log" || ok=0
        grep -q 'HALTEST: banked display driver, [0-9]* checks: PASS' "$log" || ok=0
        # TESTVXD's GET_VDD_BANK: the VDD keeps the 64 KiB after the screen
        grep -q 'vdd: VGA 4-plane area 50000-5ffff (eax=5), driver memory from 60000' "$log" || ok=0
        grep -q 'HALTEST: heap from 60000 after VDD_DRIVER_REGISTER: PASS' "$log" || ok=0
        # HALTEST runs on W16DISP and twice on W16RECT, the second time in a
        # program that did not start the driver. All must pass, and only the
        # W16RECT runs check the return to the desktop
        (( $(grep -c 'HALTEST: HAL of the display driver, [0-9]* checks: PASS' "$log") >= 3 )) || ok=0
        grep -q 'HALTEST: DirectDraw desktop return: PASS' "$log" || ok=0
        grep -q 'HALTEST: no HAL of the display driver, [0-9]* checks: PASS' "$log" || ok=0
        grep -q 'HALTEST: from a second program: PASS' "$log" || ok=0
        grep -q 'HALTEST: FAIL' "$log" && ok=0
        # Direct3D 8 and 9 on VBE, then on W16H555, whose screen is 5-5-5
        # where its mode list says 5-6-5 (CIRRUSMM.DRV on the GD5429)
        (( $(grep -c '^D3D8TEST: PASS' "$log") == 2 && $(grep -c '^D3D9TEST: PASS' "$log") == 2 )) || ok=0
        # and which has no mode of 32 bits
        (( $(grep -cE '^D3D[89]TEST: full screen, 32 bits: [1-9]' "$log") == 2 )) || ok=0
        (( $(grep -cE '^D3D[89]TEST: full screen, 32 bits: 0 modes' "$log") == 2 )) || ok=0
        # the scheduler's breakpoints (threads.inc) must not reach a program
        grep -aq 'exception 80000004' "$log" && ok=0
        # The forced Pentium mixer must not hide a failure on the default path.
        (( $(grep -c '^DSTEST: PASS' "$log") == 2 )) || ok=0
        grep -q '^DSTEST: FAIL' "$log" && ok=0
        grep -q 'HALTEST: offscreen video memory, [0-9]* checks: PASS' "$log" || ok=0
        grep -q 'HALTEST: primary gamma, [0-9]* checks: PASS' "$log" || ok=0
        grep -q 'HALTEST: driver planar YUV: PASS' "$log" || ok=0
        for depth in 8 16; do
            for phase in 'initial' 'after CDS_TEST' 'active' 'restored'; do
                grep -q "DISPCHK: $phase 640x480x$depth" "$log" || ok=0
            done
        done
        grep -q 'DISPCHK: display HAL 0' "$log" || ok=0
        grep -q 'DISPCHK: display HAL 1' "$log" || ok=0
        [[ $(grep -c 'DISPCHK: gamma 8 bpp, get 0, PASS' "$log") == 4 ]] || ok=0
        [[ $(grep -c 'DISPCHK: gamma 16 bpp, get 1, PASS' "$log") == 4 ]] || ok=0
        grep -q 'DISPCHK: active 640x480x32' "$log" || ok=0
        grep -q 'DISPCHK: GetDisplayMode 00000000 640x480x32 pitch 2560' "$log" || ok=0
        [[ $(grep -c 'DISPCHK: DirectDraw released' "$log") == 3 ]] || ok=0
        [[ $(grep -c 'DISPCHK: opening initial desktop' "$log") == 2 ]] || ok=0
        [[ $(grep -c 'DISPCHK: CDS_TEST 0' "$log") == 5 ]] || ok=0
        [[ $(grep -c 'DISPCHK: PASS' "$log") == 7 ]] || ok=0
        # MODEPROBE on W16MODE.DRV: the registry modes its ValidateMode
        # accepts, CDS_TEST through ValidateMode, DirectDraw and GDI
        # changing the resolution through ReEnable (docs/TESTING.md)
        for want in 'MODEPROBE: gdi count 7' 'MODEPROBE: gdi 0 640x480x4 0 Hz' 'MODEPROBE: gdi 3 1024x768x8 0 Hz' \
            'MODEPROBE: gdi 6 640x480x32 0 Hz' 'MODEPROBE: test 640x480x4 1' 'MODEPROBE: test 640x480x24 -2' \
            'MODEPROBE: test 1152x864x8 0' 'MODEPROBE: test 1280x1024x16 -2' 'MODEPROBE: ddx 800x600x16 pitch 1600' \
            'MODEPROBE: ddset 800x600x16 00000000 get 00000000 800x600x16 pitch 1600 lock 00000000 800x600 pitch 1600' \
            'MODEPROBE: ddset 1024x768x8 00000000 get 00000000 1024x768x8 pitch 1024 lock 00000000 1024x768 pitch 1024' \
            'MODEPROBE: ddrestore 00000000' 'MODEPROBE:   after set screen 1024x768x8' \
            'MODEPROBE:   after set screen 640x480x32' 'MODEPROBE: restored screen 640x480x8' 'MODEPROBE: done'; do
            grep -q "$want" "$log" || ok=0
        done
        ! grep -q 'MODEPROBE: ddx 1280x1024\|MODEPROBE: ddx 640x480x24' "$log" || ok=0
        # the tones SNDTEST played, in QEMU's recording of the card, and
        # the sound of AVITEST's MCI plays (CVID.AVI 660 Hz, RLE.AVI 550 Hz,
        # MPEG1.MPG 1650 Hz; MSVC.AVI's 880 Hz adds to SNDTEST's)
        # the kernel's FAT driver (kernel/kfs.c) left C: consistent: what
        # FSTEST and the others wrote, deleted and moved, and DOS under
        # FSTEST's volume lock
        part="${hd%.img}-c.img"
        dd if="$hd" of="$part" bs=512 skip=63 status=none
        if fsck.fat -n "$part" > "$part.txt" 2>&1; then
            echo "fsck.fat: C: is clean" >> "$log"
        else
            { echo "fsck.fat: C: has errors"; cat "$part.txt"; } >> "$log"; ok=0
        fi
        # the kernel's log file (kernel/klog.c) against the debug console
        klog="${log%.log}-W98RW.LOG"
        if mcopy -o -n -i "$part" ::/W98RW.LOG "$klog" 2>> "$log"; then
            python3 "$root/scripts/klogcheck.py" "$klog" "$log" >> "$log" 2>&1 || ok=0
        else
            echo "klogcheck: no C:\\W98RW.LOG" >> "$log"; ok=0
        fi
        rm -f "$hd" "$part" "$part.txt"
        wav="${log%.log}.wav"
        python3 "$root/scripts/wavcheck.py" "$wav" 1000:400 500:500 750:400 440:400 440+1500:300 880:300 2000:450 1200:200 660:600 550:500 1400:400 1650:600 >> "$log" 2>&1 || ok=0
        if [[ $rc -eq 1 && $ok -eq 1 ]]; then
            echo "PASS $name (${ms} ms)"; passed=$((passed + 1))
        else
            echo "FAIL $name (qemu exit $rc, exit code $(( (rc - 1) / 2 )))"; fail=1
            sed 's/^/    /' "$log"
        fi
        [[ $repeat -eq 1 && $ok -eq 1 ]] && sed 's/^/    /' "$log"
    done
    summary+="$name $passed/$repeat  "
done
# Boot disposable USB copies. With DISK=BIOS FreeDOS must still read C:.
# With the kernel in charge neither log rotation nor swap may touch C:.
# The regular main run above covers the explicit UMB range.
if want main && [[ -z $profiles || " $profiles " == *" pentium "* ]] && (( cpu_level <= $(qemu_level pentium,mmx=on) )); then
    for mode in bios existing absent; do
        name=usb-boot-$mode
        log="$logs/$name.log"
        tmp=$(mktemp -d "$logs/$name.XXXXXX") || exit 1
        img="$tmp/boot.img"
        fat="$img@@32256"
        cp "$b/usb.img" "$img" || exit 1
        printf 'current\r\n' > "$tmp/W98RW.LOG"
        printf 'previous\r\n' > "$tmp/W98RW.OLD"
        disk=ON
        checks=('W32RUN SWAPTEST /T /U')
        if [[ $mode == bios ]]; then
            disk=BIOS
            checks=()
        fi
        printf '%s\r\n' '@ECHO OFF' "SET W98RW_DISK=$disk" 'SET W98RW_UMB=AuTo' \
            'SET W98RW_SWAPFILE=C:\pagefile.swap' 'SET W98RW_SWAPSIZE=1' 'W98RW /T' \
            'EMSTEST /T' "${checks[@]}" 'DONE' > "$tmp/AUTOEXEC.BAT"
        mcopy -o -i "$fat" "$tmp/AUTOEXEC.BAT" "$tmp/W98RW.LOG" "$tmp/W98RW.OLD" ::/ || exit 1
        if [[ $mode == existing ]]; then
            truncate -s 2M "$tmp/pagefile.swap"
            printf 'end' >> "$tmp/pagefile.swap"
            mcopy -i "$fat" "$tmp/pagefile.swap" ::/ || exit 1
        fi
        timeout 60 "$qemu" -cpu pentium,mmx=on -m 32 -display none -no-reboot -nic none -monitor none -serial none \
            -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -device piix3-usb-uhci -drive "file=$img,format=raw,if=none,id=stick" \
            -device usb-storage,drive=stick,bootindex=1
        rc=$?
        ok=1
        grep -q 'EMSTEST: PASS' "$log" && grep -q 'ALL TESTS DONE' "$log" || ok=0
        if [[ $mode == bios ]]; then
            grep -q 'kfs: the disks stay with DOS and the BIOS' "$log" || ok=0
        else
            grep -q 'kfs: C: is FAT.* on USB disk' "$log" && grep -q 'SWAPTEST: USB swap refused: PASS' "$log" || ok=0
        fi
        for f in W98RW.LOG W98RW.OLD; do
            mtype -i "$fat" "::/$f" | cmp - "$tmp/$f" || ok=0
        done
        if [[ $mode == existing ]]; then
            mtype -i "$fat" ::/pagefile.swap | cmp - "$tmp/pagefile.swap" || ok=0
        elif mdir -i "$fat" ::/pagefile.swap >/dev/null 2>&1; then
            ok=0
        fi
        rm -f "$img" "$tmp/AUTOEXEC.BAT" "$tmp/W98RW.LOG" "$tmp/W98RW.OLD" "$tmp/pagefile.swap"
        rmdir "$tmp"
        if [[ $rc -eq 1 && $ok -eq 1 ]]; then
            echo "PASS $name"; summary+="$name 1/1  "
        else
            echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
            sed 's/^/    /' "$log"
        fi
    done
fi
# The other sound chips QEMU has, with sound.img (SNDTEST, DSTEST and
# RECTEST twice: the second time AC'97 plays only 48 kHz; DMTEST once, its
# synthesizer's notes on the codec, its FM notes on the AdLib): the WSS codec of the
# OPL3-SA family (cs4231a; its IRQ and DMA are found by playing) and
# AC'97 on an Intel ICH; with an AdLib (OPL2 at 388h) for the FM
# synthesizer's notes, recorded to a file of its own (on the codec's
# audiodev QEMU would mix it in, and the codec's DMA would run ahead after
# its pauses).
sound_cards=()
if want sound; then
    sound_cards=(cs4231a AC97)
elif want sound-ac97; then
    sound_cards=(AC97)
fi
for snd in "${sound_cards[@]}"; do
    for p in "486 20" "pentium3 64"; do
        set -- $p
        cpu=$1 ram=$2 name="${snd,,}-${1%%,*}-${2}m"
        [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
        (( $(qemu_level "$cpu") < cpu_level )) && continue
        log="$logs/$name.log" wav="$logs/$name.wav"
        rm -f "$wav" "${wav%.wav}-fm.wav"
        timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot \
            -nic none -monitor none -serial none \
            -audiodev wav,id=snd,path="$wav" -device "$snd",audiodev=snd \
            -audiodev wav,id=fm,path="${wav%.wav}-fm.wav" -device adlib,audiodev=fm \
            -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$b/sound.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
        rc=$?
        ok=1
        [[ $(grep -c 'SNDTEST: PASS' "$log") -eq 2 && $(grep -c 'DSTEST: PASS' "$log") -eq 2 ]] || ok=0
        [[ $(grep -c 'RECTEST: PASS' "$log") -eq 2 ]] || ok=0
        [[ $(grep -c 'SNDTEST: FM notes played' "$log") -eq 2 ]] || ok=0
        [[ $(grep -c 'SNDTEST: MIDI stream and MCI sequencer played' "$log") -eq 2 ]] || ok=0
        if [[ $snd == AC97 ]]; then
            grep -q "SNDTEST: device Intel 82801AA AC'97" "$log" || ok=0
        fi
        # no BLASTER here: the Sound Blaster node comes from the Resources
        # DRVINST wrote from TESTDRV.INF's LogConfig (configmg.md)
        grep -q 'configmg: ROOT.\*PNPB003.0000: I/O 220, IRQ 5, DMA 1 (registry)' "$log" || ok=0
        grep -q 'DMTEST: PASS' "$log" && grep -q 'DMTEST: FM notes played' "$log" || ok=0
        grep -q 'ALL TESTS DONE' "$log" || ok=0
        grep -q 'mm: no memory from 00f00000 to 16 MiB' "$log" || ok=0    # W98RW /H
        python3 "$root/scripts/wavcheck.py" "$wav" 1000:800 500:1000 750:800 440:800 440+1500:600 880:600 2000:900 1200:400 587:450 1837:450 1400:800 >> "$log" 2>&1 || ok=0
        python3 "$root/scripts/wavcheck.py" "${wav%.wav}-fm.wav" 1047:800 660:500 740:500 784:700 880:700 1320:1000 587:450 >> "$log" 2>&1 || ok=0
        if [[ $rc -eq 1 && $ok -eq 1 ]]; then
            echo "PASS $name"
            summary+="$name 1/1  "
        else
            echo "FAIL $name (qemu exit $rc)"; fail=1
            summary+="$name 0/1  "
            sed 's/^/    /' "$log"
        fi
    done
done
# WINMM's backend for native 16-bit Windows 98 sound drivers with the
# hand-made W16SND.DRV (native.img): no chip, the driver plays by the
# clock; SNDTEST and DSTEST through wodMessage
{ want sound || want sound-native; } && for p in "486 20" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="native-${1%%,*}-${2}m"
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    log="$logs/$name.log"
    timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot \
        -nic none -monitor none -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/native.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    rc=$?
    ok=1
    for want in 'winmm: W16SND test wave (native)' 'SNDTEST: device W16SND test wave' 'SNDTEST: native MIDI device and mixer' 'SNDTEST: PASS' 'MIDITEST: PASS' 'DSTEST: PASS' 'SNDTEST: MIDI-only card: PASS' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || ok=0
    done
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"
        summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1
        summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
done
# The PC speaker alone, without a sound chip (sound.img): WINMM picks its
# speaker driver, the wave checks play by pulse width from the kernel's
# IRQ 0 (kernel/pcspk.c) and SNDTEST adds its speaker checks. QEMU's pcspk
# plays only square waves, so it records Beep and the MIDI notes; the
# samples come back from the counts the kernel wrote to channel 2, which
# sound.img's W98RW_PCSPKTAP puts in the log (scripts/pcspk2wav.py): the
# first half second of each sound.
want sound && for p in "486 20" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="pcspk-${1%%,*}-${2}m"
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    log="$logs/$name.log" wav="$logs/$name.wav"
    rm -f "$wav" "${wav%.wav}-pwm.wav"
    timeout 120 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot \
        -nic none -monitor none -serial none \
        -audiodev wav,id=spk,path="$wav" -machine pcspk-audiodev=spk \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/sound.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    rc=$?
    ok=1
    for want in 'SNDTEST: PASS' 'DSTEST: PASS' 'RECTEST: PASS' 'SNDTEST: speaker notes played' 'SNDTEST: MIDI stream and MCI sequencer played'; do
        [[ $(grep -c "$want" "$log") -eq 2 ]] || ok=0
    done
    grep -q 'ALL TESTS DONE' "$log" || ok=0
    python3 "$root/scripts/pcspk2wav.py" "$log" "${wav%.wav}-pwm.wav" > "$logs/$name-pwm.txt" 2>&1 || ok=0
    python3 "$root/scripts/wavcheck.py" "${wav%.wav}-pwm.wav" 1000:500 500:500 750:500 440:500 >> "$logs/$name-pwm.txt" 2>&1 || ok=0
    python3 "$root/scripts/wavcheck.py" "$wav" 1500:400 440:1000 1047:500 784:500 880:500 1320:600 >> "$logs/$name-pwm.txt" 2>&1 || ok=0
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"
        summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1
        summary+="$name 0/1  "
        grep -v 'pcspk tap: [0-9a-f]*$' "$log" | sed 's/^/    /'
    fi
    sed 's/^/    /' "$logs/$name-pwm.txt"
done
# Our chip driver (w32/gdi32/accel.c, w32/ddraw/hal.c) on QEMU's Cirrus
# Logic CL-GD5446, with video.img: GDI and DirectDraw through the
# blitter, then as the older Cirrus chips, then DirectDraw on the HEL, then
# DOS windows on a desktop behind VBE 1.2's bank window (W98RW_VBEBANK=1);
# first KDRVTEST, the kernel's services for chip drivers, with QEMU's edu
# test device (MMIO interrupt acknowledge, bus master DMA) where the CPU has
# a local APIC (edu needs MSI, so not on the 486); scripts/cursorshot.py
# checks ACCTEST's hardware cursor in a screenshot
want video && for p in "486 20" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="cirrus-${1%%,*}-${2}m"
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    edu= wants=('KDRVTEST: PASS' 'KDRVTEST: frame buffer .* mapped uncached (asked write combining)')
    [[ $1 == pentium3 ]] && edu='-device edu' \
        wants=('KDRVTEST: PASS' 'KDRVTEST: interrupt and DMA through edu' 'KDRVTEST: frame buffer .* mapped write combining')
    log="$logs/$name.log" mon="$logs/$name.mon"
    rm -f "$log" "$mon"
    python3 "$root/scripts/cursorshot.py" "$log" "$mon" "$logs/$name-cursor.png" > "$logs/$name-cursor.txt" &
    shot=$!
    # GUITEST runs twice, DXTEST three times and DOSPRMPT /T here (86 s on a
    # fast machine by 23.12, before DOSPRMPT)
    timeout 190 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -vga cirrus $edu \
        -nic none -monitor "unix:$mon,server,nowait" -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/video.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    rc=$?
    ok=1
    wait "$shot" || ok=0
    rm -f "$mon"
    cat "$logs/$name-cursor.txt" >> "$log"
    for want in "${wants[@]}" 'gdi: accelerator Cirrus Logic CL-GD5446' 'gdi: hardware cursor at ' 'ddraw: chip driver for Cirrus Logic CL-GD5446' \
        'DXTEST: device Cirrus Logic CL-GD5446' 'DXTEST: PASS' 'D3DTEST: PASS' 'OVLTEST: .* drawn by the CPU: PASS' \
        'DXTEST: accelerator set by W98RW_ACCEL=compat: PASS' 'DXTEST: chip driver set by W98RW_DDHAL=0: PASS' \
        'ddraw: Cirrus Logic CL-GD5446 not used (emulation only)' \
        'gdi: VBE 1.2 mode .*, banked window a0000' 'DOSPRMPT: PASS' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    # W98RW_VDD_PNP=0 on this disk: no display node for the mini-VDD
    if grep -q 'mini-VDD .* PNP_NEW_DEVNODE' "$log"; then ok=0; echo '    unexpected display PnP'; fi
    [[ $(grep -c 'GUITEST: PASS' "$log") -eq 2 ]] || ok=0
    # the blitter did the work: copies and fills in both DXTEST runs that use it
    [[ $(grep -cE 'ddraw: Cirrus Logic CL-GD5446 did [1-9][0-9]* copies and [1-9][0-9]* fills' "$log") -ge 2 ]] || ok=0
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
        grep -E 'DXTEST: (speed|device)|KDRVTEST: (frame|interrupt)|cursorshot' "$log" | sed 's/^/    /'
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
done
# The Radeon driver (w32/gdi32/radeon.c) on QEMU's ATI card, model rv100
# (a Radeon 7000), with ati.img; its VGA BIOS clears the frame buffer with
# INT 15h AH=87h, which the kernel does for V86 code. 128 MiB of video
# memory, more than GDI32 maps (QEMU 11's default; 8.2's is 16). The
# hardware cursor drawn into the screen (guest_hwcursor), so that
# scripts/cursorshot.py sees it in a screenshot, as on the Cirrus card
if want video && [[ -z $profiles || " $profiles " == *" pentium3 "* ]] && (( $(qemu_level pentium3) >= cpu_level )); then
    name=ati-pentium3-64m log="$logs/$name.log" mon="$logs/$name.mon"
    rm -f "$log" "$mon"
    python3 "$root/scripts/cursorshot.py" "$log" "$mon" "$logs/$name-cursor.png" > "$logs/$name-cursor.txt" &
    shot=$!
    timeout 90 "$qemu" -cpu pentium3 -m 64 -display none -no-reboot -vga none \
        -device ati-vga,model=rv100,vgamem_mb=128,guest_hwcursor=true \
        -nic none -monitor "unix:$mon,server,nowait" -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/ati.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    rc=$?
    ok=1
    wait "$shot" || ok=0
    rm -f "$mon"
    cat "$logs/$name-cursor.txt" >> "$log"
    for want in 'TESTVXD: display devnode received' 'mini-VDD TESTVXD.VXD PNP_NEW_DEVNODE: CR 0, CF 0' \
        'DIOCTEST: PASS' \
        'DISPCHK: initial 640x480x32' 'DISPCHK: active 640x480x16' 'DISPCHK: SRCCOPY source 000000ff destination 000000ff' \
        'DISPCHK: restored 640x480x32' 'DISPCHK: PASS' \
        'gdi: accelerator ATI Radeon 7000 (RV100)' 'gdi: hardware cursor at ' 'ACCTEST: 8 bpp: ' 'ACCTEST: 32 bpp: ' \
        'ACCTEST: GDI fills and copies at 16 bpp' 'ACCTEST: PASS' 'ddraw: chip driver for ATI Radeon 7000' \
        'gdi: the installed display driver C:.SYSTEM.w16disp.drv did not start: VBE instead' \
        'D3DTEST: PASS' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
        grep -E 'ACCTEST: |cursorshot' "$log" | grep -v 'ACCTEST: PASS' | sed 's/^/    /'
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
fi
# The installed display driver starts by itself (dispdrv.img, see
# mkimages.sh), and a start that did not finish leaves the next desktop
# and the next boot on VBE. The third boot has a mini-VDD that faults at
# its node, the fourth a driver that faults in Enable: the desktop runs
# on VBE. The later boots need what the earlier ones wrote, so the run
# uses a copy of the disk.
want video && for p in "486 20" "pentium,mmx=on 32" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="dispdrv-${1%%,*}-${2}m" hd="$logs/dispdrv.img" ok=1
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    (( cpu_level == 4 )) && [[ $cpu == pentium,* ]] && continue     # two profiles are enough
    cp --sparse=always "$b/dispdrv.img" "$hd"
    for boot in 1 2 3 4; do
        log="$logs/$name-$boot.log"
        if [[ $boot == 3 ]]; then           # installed anew, with a mini-VDD that crashes
            mdel -i "$hd@@32256" ::/DISPDRV.STS
            for f in TESTVXD.VXD SYSTEM/TESTVXD.VXD; do
                mcopy -o -i "$hd@@32256" "$b/VDDFAIL.VXD" "::/$f" || ok=0
            done
        elif [[ $boot == 4 ]]; then         # and with a display driver that crashes in Enable
            mdel -i "$hd@@32256" ::/DISPDRV.STS
            for f in TESTVXD.VXD SYSTEM/TESTVXD.VXD; do
                mcopy -o -i "$hd@@32256" "$b/TESTVXD.VXD" "::/$f" || ok=0
            done
            mcopy -o -i "$hd@@32256" "$b/W16CRASH.DRV" ::/SYSTEM/W16DISP.DRV || ok=0
            printf '%s\r\n' '@ECHO OFF' 'W98RW /T' 'W32RUN DISPCHK /I /T' 'IF EXIST C:\DISPDRV.STS W32RUN DISPCHK /I /T' 'DONE' > "$logs/dispdrv.bat"
            mcopy -o -i "$hd@@32256" "$logs/dispdrv.bat" ::/AUTOEXEC.BAT || ok=0
        fi
        rm -f "$log"
        timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -vga std -display none -no-reboot \
            -nic none -monitor none -serial none \
            -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$hd,format=raw,if=ide" -boot c 2>/dev/null
        rc=$?
        [[ $rc -eq 1 ]] || { ok=0; echo "    boot $boot: qemu exit $rc"; }
        if [[ $boot == 1 ]]; then
            wants=('vmm: mini-VDD testvxd.vxd from ' 'display: installed driver w16disp.drv, mini-VDD testvxd.vxd'
                   'gdi: display driver C:.SYSTEM.w16disp.drv, 640x480x8' 'HALTEST: HAL of the display driver, [0-9]* checks: PASS'
                   'gdi: the last start with C:.SYSTEM.w16disp.drv did not finish: VBE instead'
                   'gdi: VBE [0-9.]* mode ' 'ALL TESTS DONE') checks=2
        elif [[ $boot == 3 ]]; then
            wants=('vmm: the mini-VDD testvxd.vxd failed: page fault' 'display: mini-VDD testvxd.vxd failed: w16disp.drv not started'
                   'gdi: VBE [0-9.]* mode ' 'ALL TESTS DONE') checks=1
        elif [[ $boot == 4 ]]; then
            wants=('w16: exception c0000005 at ' 'gdi: the installed display driver C:.SYSTEM.w16disp.drv crashed: VBE instead'
                   'gdi: the last start with C:.SYSTEM.w16disp.drv did not finish: VBE instead'
                   'gdi: VBE [0-9.]* mode ' 'ALL TESTS DONE') checks=2
        else
            wants=('display: the last start with w16disp.drv did not finish' 'gdi: VBE [0-9.]* mode ' 'ALL TESTS DONE') checks=1
        fi
        for want in "${wants[@]}"; do
            grep -q "$want" "$log" || { ok=0; echo "    boot $boot: missing: $want"; }
        done
        [[ $(grep -c 'DISPCHK: PASS' "$log") -eq $checks ]] || { ok=0; echo "    boot $boot: DISPCHK"; }
        if [[ $boot != 1 ]] && grep -q 'gdi: display driver .*frame buffer' "$log"; then ok=0; echo "    boot $boot: the driver started"; fi
    done
    rm -f "$hd"
    if [[ $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
    else
        echo "FAIL $name"; fail=1; summary+="$name 0/1  "
        for boot in 1 2; do sed 's/^/    /' "$logs/$name-$boot.log"; done
    fi
done
# The WDM layer (docs/WDM.md, wdm.img): TESTWDM.SYS drives QEMU's edu PCI
# device (registers, interrupt, bus-master DMA) through NTKERN.VXD and
# NTOSKRNL.EXE, and WDMTEST.EXE talks to it. edu wants MSI, so the 486
# gets an APIC (it does not use it: the interrupt comes through the PIC)
want video && for p in "486 20" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="wdm-${1}-${2}m" log="$logs/wdm-${1}-${2}m.log"
    [[ -n $profiles && " $profiles " != *" $1 "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    [[ $cpu == 486 ]] && cpu=486,+apic
    rm -f "$log"
    # a second display card behind a PCI-to-PCI bridge at 00:10.0: its
    # node is named by the device/function path, 00 80 00 (configmg.md)
    timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -serial none -device edu \
        -device pci-bridge,chassis_nr=1,id=br,addr=0x10 -device secondary-vga,bus=br,addr=0 \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/wdm.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    rc=$?
    ok=1
    for want in 'configmg: PCI.VEN_1234&DEV_1111&SUBSYS_11001AF4&REV_02.008000 (node' \
        'ntk: NTKERN loaded for VxD services' 'NTKTEST: at Device_Init, without NTOSKRNL: passed 0000003f, failed 00000000' \
        'ntk: NTKERN started 1 device(s)' 'TESTWDM: interrupt and DPC: ok' 'TESTWDM: DMA: ok' \
        'WDMTEST: driver checks 3ff passed, 0 failed' 'NTKTEST: through NTOSKRNL and TESTWDM.SYS: passed 0000007f, failed 00000000' \
        'WDMTEST: PASS' 'TESTMP: GARTInit instance 3, bridge 0:0 id 12378086' 'gart: win98rw test GART (TESTMP.PCI) for host bridge 12378086' \
        'TESTMP: map 3 at +2000' 'GARTTEST: the test miniport' 'GARTTEST: PASS' 'TESTMP: free 8, ' \
        'HALTEST: nonlocal heap at e' 'HALTEST: nonlocal video memory, [0-9]* checks: PASS' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    grep -q 'TESTMP: .*: BAD' "$log" && { ok=0; echo "    TESTMP found a wrong GART entry"; }
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
done
# WDM sound (wdmsnd.img): KSTEST plays two tones by kernel streaming through
# AC97WDM.SYS on PortCls and KS (built from ReactOS), on QEMU's AC'97; then
# SNDTEST and DSTEST play through WINMM's WDM backend on the same driver:
# the mixer through its topology filter, MIDI through PortCls's FM
# synthesizer miniport on QEMU's AdLib (recorded to a file of its own);
# DMKSTEST sends timed DirectMusic events through the driver's DirectMusic
# loop (PortDMus with an IMiniportDMus miniport) and reads them back;
# KSPOS checks when writes end and what the position says on PciLoop
# (PortWavePci, no hardware), which must lose nothing on the way
want sound && for p in "486 20" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="wdmsnd-${1}-${2}m" log="$logs/wdmsnd-${1}-${2}m.log" wav="$logs/wdmsnd-${1}-${2}m.wav"
    [[ -n $profiles && " $profiles " != *" $1 "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    rm -f "$log" "$wav" "${wav%.wav}-fm.wav"
    timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -monitor none -serial none \
        -audiodev wav,id=snd,path="$wav" -device AC97,audiodev=snd \
        -audiodev wav,id=fm,path="${wav%.wav}-fm.wav" -device adlib,audiodev=fm \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/wdmsnd.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    rc=$?
    ok=1
    # SNDTEST's wave volume 8000h/4000h reaches the codec through the topology's nodes
    for want in 'ntk: NTKERN started 1 device(s)' 'KSTEST: PASS' 'AC97WDM: DirectMusic loop: 0' 'DMKSTEST: PASS' \
        'AC97WDM: WavePci loop: 0' 'PciLoop: stopped: .* 0 breaks' 'KSPOS: PASS' 'winmm: WDM Audio (wdm)' 'SNDTEST: PASS' \
        'winmm: WDM topology .*: volume nodes 7 0 -1 2 4, mute nodes 8 1 -1 3 5' 'AC97WDM: codec 18 = 1319' \
        'PORTCLS: FM synthesizer at 388' 'winmm: WDM MIDI .*FMSynth, pin 0, technology 4, 18 notes, volume node 1' \
        'SNDTEST: FM notes played' 'SNDTEST: MIDI stream and MCI sequencer played' 'DSTEST: PASS' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    python3 "$root/scripts/wavcheck.py" "$wav" 1000:1200 500:800 750:400 440:400 440+1500:300 880:300 2000:450 \
        1200:150 1400:400 >> "$log" 2>&1 || ok=0
    python3 "$root/scripts/wavcheck.py" "${wav%.wav}-fm.wav" 1047:450 660:360 740:360 784:350 880:350 1320:450 \
        >> "$log" 2>&1 || ok=0
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
done
# Recording (rec.img, RECTEST /R): AC'97 records QEMU's ALSA input, a
# 1000 Hz tone read from a file through ALSA's file plugin (an .asoundrc
# in HOME). Both directions are paced by QEMU's timer (with polling, the
# output to ALSA's null device would drive the input too fast), and ALSA
# converts the rate (QEMU's own converter breaks the tone every 128
# samples). Without ALSA in this QEMU the run is skipped. wdmrec.img
# records the same way through AC97WDM.SYS and WINMM's WDM backend.
if ! want sound || [[ -n $profiles && " $profiles " != *" pentium3 "* ]]; then
    :
elif "$qemu" -audiodev help 2>/dev/null | grep -qx alsa; then
    home="$logs/rec-home"
    mkdir -p "$home"
    # 150 s of 1000 Hz, 48 kHz stereo, 16-bit, half amplitude
    python3 -c '
import math, struct, sys
one = b"".join(struct.pack("<hh", v, v) for v in (int(16383 * math.sin(2 * math.pi * i / 48)) for i in range(48)))
open(sys.argv[1], "wb").write(one * 1000 * 150)' "$home/tone.raw"
    printf '%s\n' 'pcm.w98in {' '    type plug' '    slave { pcm "w98file"; rate 48000; channels 2; format S16_LE }' '}' \
        'pcm.w98file {' '    type file' '    slave.pcm "null"' '    file "/dev/null"' "    infile \"$home/tone.raw\"" \
        '    format "raw"' '}' > "$home/.asoundrc"
    for img in rec:2 wdmrec:1; do       # image: RECTEST passes
    name=rec-ac97-pentium3-64m runs=${img#*:}
    [[ $img == wdmrec* ]] && name=rec-wdm-pentium3-64m
    log="$logs/$name.log"
    HOME="$home" timeout 120 "$qemu" -cpu pentium3 -m 64 -display none -no-reboot \
        -nic none -monitor none -serial none \
        -audiodev alsa,id=snd,in.dev=w98in,out.dev=null,in.try-poll=off,out.try-poll=off,in.buffer-length=40000,timer-period=40000,in.fixed-settings=off \
        -device AC97,audiodev=snd \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/${img%%:*}.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    rc=$?
    ok=1
    [[ $(grep -c 'RECTEST: PASS' "$log") -eq $runs ]] || ok=0
    [[ $(grep -c 'RECTEST: full duplex played and recorded' "$log") -eq $runs ]] || ok=0
    grep -q 'ALL TESTS DONE' "$log" || ok=0
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
        sed 's/^/    /' "$log"
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
    done
    rm -f "$home/tone.raw"
else
    echo "SKIP rec-ac97: no ALSA in $qemu"
fi
# The USB stack (docs/USB.md, usb.img): QEMU's UHCI (PIIX3) or OHCI
# controller with a USB mouse, keyboard, flash drive and FTDI serial
# adapter (QEMU puts a hub in front of them when the root ports run out).
# The flash drive is made here: an MBR and a FAT16 partition with
# HELLO.TXT; the BIOS gives it a unit and DOS a drive letter, which the
# kernel keeps when it takes the controller. scripts/qemu-input.py moves
# the USB mouse, types on the USB keyboard and pulls the flash drive out
# and puts it back (device_del, device_add: hence -blockdev); the serial
# adapter's far end is scripts/usbser-peer.py (the kernel log comes out of
# it, "PING" goes in). Afterwards fsck.fat checks the flash drive and the
# files USBTEST and DOS wrote are looked for on it.
usbrun() { # name cpu ram controller
    local name=$1 cpu=$2 ram=$3 hc=$4 log="$logs/$1.log" mon="$logs/$1.mon" sock="$logs/$1.ser"
    local stick="$logs/$1-stick.img" ser="$logs/$1-serial.txt" part="$logs/$1-stick-p.img"
    rm -f "$log" "$mon" "$sock" "$ser"
    truncate -s 0 "$stick"; truncate -s 32M "$stick"
    python3 -c '
import struct, sys
with open(sys.argv[1], "r+b") as f:
    f.seek(446); f.write(struct.pack("<BBBBBBBBII", 0, 0, 0, 0, 6, 0, 0, 0, 2048, 32 * 2048 - 2048))
    f.seek(510); f.write(b"\x55\xaa")' "$stick"
    mkfs.fat -F 16 -n USBSTICK --offset 2048 "$stick" > /dev/null
    printf 'hello from the stick\n' > "$logs/HELLO.TXT"
    mcopy -i "$stick@@1048576" "$logs/HELLO.TXT" ::/
    rm -f "$logs/HELLO.TXT"
    python3 "$root/scripts/qemu-input.py" "$log" "$mon" &
    local input=$!
    python3 "$root/scripts/usbser-peer.py" "$sock" "$ser" &
    local peer=$!
    timeout 150 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot \
        -nic none -monitor "unix:$mon,server,nowait" -serial none \
        -device "$hc",id=hc -device usb-mouse -device usb-kbd \
        -blockdev driver=file,filename="$stick",node-name=stickf -blockdev driver=raw,file=stickf,node-name=st \
        -device usb-storage,drive=st,id=stick \
        -chardev socket,id=ser,path="$sock",server=on,wait=off -device usb-serial,chardev=ser \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/usb.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    local rc=$?
    wait "$input" "$peer"
    rm -f "$mon" "$sock"
    local ok=1
    for want in 'USBTEST: PASS' 'USBTEST: DOS on the flash drive: PASS' 'USBTEST: the stick came back as' \
        'kfs: USB disk 4 is BIOS disk 81' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    for want in 'usbser: FTDI serial port, the kernel log goes out of it' 'USBTEST: out of the USB serial port'; do
        grep -q "$want" "$ser" || { ok=0; echo "    missing on the serial port: $want"; }
    done
    dd if="$stick" of="$part" bs=512 skip=2048 status=none
    if fsck.fat -n "$part" > "$part.txt" 2>&1 && mdir -i "$part" ::/DOSDIR/DONE.COM > /dev/null 2>&1 &&
        [[ $(mdir -i "$part" -b ::/USBTEST.DAT 2>/dev/null) && $(mtype -i "$part" ::/USBTEST.DAT | wc -c) -eq 307200 ]]; then
        echo "fsck.fat: the flash drive is clean, with USBTEST.DAT and DOSDIR\DONE.COM" >> "$log"
    else
        { echo "fsck.fat: the flash drive has errors or misses files"; cat "$part.txt"; } >> "$log"; ok=0
    fi
    rm -f "$stick" "$part" "$part.txt"
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
        grep -E '^(usb|usbhid|usbmsd|usbser): |USBTEST: ' "$log" | sed 's/^/    /'
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
}
if want usb; then
    for p in "486 20 piix3-usb-uhci uhci" "pentium3 64 piix3-usb-uhci uhci" "pentium3 64 pci-ohci ohci"; do
        set -- $p
        [[ -n $profiles && " $profiles " != *" $1 "* ]] && continue
        (( $(qemu_level "$1") < cpu_level )) && continue
        usbrun "usb-$4-$1-$2m" "$1" "$2" "$3"
    done
fi
# The kernel's serial port (docs/SERIAL.md, serial.img): QEMU's 16550 at
# COM1, its far end scripts/serpeer.py on a socket chardev (QEMU starts once
# the peer is connected, so nothing of the boot is lost). The kernel log
# and SERTEST's line must come out of it, the echo of 32 KiB come back
# through the interrupt-driven receive ring; then the peer drives the test
# agent W98AGENT (scripts/w98link.py "test": files both ways, programs and
# exit codes, keys and mouse, a screenshot, the log); SERDOS then drives the port
# from DOS (the kernel gives it up) and its line must come out too.
# Both "main" and "serial" select these runs on 486 and pentium3.
serrun() { # name cpu ram
    local name=$1 cpu=$2 ram=$3 log="$logs/$1.log" sock="$logs/$1.sock" ser="$logs/$1-com1.txt"
    local agent="$logs/$1-agent"
    rm -f "$log" "$sock" "$ser" "$agent".txt "$agent"-raw.txt "$agent".bmp
    python3 "$root/scripts/serpeer.py" "$sock" "$ser" "$agent" > "$agent.txt" 2>&1 &
    local peer=$!
    timeout 150 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -monitor none \
        -chardev socket,id=com1,path="$sock",server=on,wait=on -serial chardev:com1 \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/serial.img,format=raw,if=ide,snapshot=on" -boot c 2>/dev/null
    local rc=$?
    wait "$peer"
    rm -f "$sock"
    local ok=1
    for want in 'com: COM1 at 3f8, 115200 baud, 16550 FIFO' 'SERTEST: echo of 32768 bytes' 'SERTEST: PASS' \
        'SERDOS: PASS' 'com: VM 1 uses COM1' 'SERTEST: the port is the DOS program' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    for want in 'com: COM1 at 3f8' 'v86: entering VM 1' 'SERTEST: out of COM1' 'SERDOS: straight out of COM1'; do
        grep -aq "$want" "$ser" || { ok=0; echo "    missing on COM1: $want"; }
    done
    for want in 'W98AGENT: on the serial port' 'SERTEST: keys and mouse from the agent: PASS' 'W98AGENT: quit'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    grep -q 'w98link: PASS' "$agent.txt" || { ok=0; echo "    the agent test failed:"; sed 's/^/      /' "$agent.txt"; }
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
        grep -E '^(com): |SERTEST: |SERDOS: |W98AGENT: ' "$log" | sed 's/^/    /'
        sed 's/^/    /' "$agent.txt"
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
        # the start (the boot log) and the end (the echo's pattern, then SERDOS's line)
        echo "    --- COM1, $(stat -c %s "$ser" 2>/dev/null || echo 0) bytes, the start:"
        head -c 4096 "$ser" | strings -n 6 | head -40 | sed 's/^/    /'
        echo "    --- COM1, the end:"; strings -n 6 "$ser" | tail -12 | sed 's/^/    /'
    fi
}
# Restarts the kernel decides on (docs/SERIAL.md, "Restarts"): a copy of
# serial.img whose AUTOEXEC starts SERTEST /W (the watchdog armed and left
# alone), /P (a test panic with W98RW_PANICREBOOT=1) or /B (three breaks
# from scripts/serbreak.py on a telnet chardev). Each must reset the
# machine (QEMU -no-reboot then exits with 0) with its reason in the log.
restartrun() { # name cpu ram mode want
    local name=$1 cpu=$2 ram=$3 mode=$4 want=$5 log="$logs/$1.log" img="$logs/$1.img" sock="$logs/$1.sock"
    rm -f "$log" "$sock"
    cp "$b/serial.img" "$img"
    local set=''
    [[ $mode == P ]] && set=$'SET W98RW_PANICREBOOT=1\r\n'
    printf '@ECHO OFF\r\n%sW98RW /T\r\nW32RUN SERTEST /T /%s\r\nDONE\r\n' "$set" "$mode" > "$logs/$1.bat"
    mcopy -o -i "$img@@32256" "$logs/$1.bat" ::/AUTOEXEC.BAT
    local ser=(-serial none) peer=
    if [[ $mode == B ]]; then
        python3 "$root/scripts/serbreak.py" "$sock" "$log" &
        peer=$!
        ser=(-chardev socket,id=com1,path="$sock",server=on,wait=on,telnet=on -serial chardev:com1)
    fi
    timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -monitor none "${ser[@]}" \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$img,format=raw,if=ide" -boot c 2>/dev/null
    local rc=$?
    [[ -n $peer ]] && wait "$peer"
    rm -f "$img" "$sock" "$logs/$1.bat"
    if [[ $rc -eq 0 ]] && grep -q "$want" "$log" && ! grep -q 'SERTEST: FAIL' "$log"; then
        echo "PASS $name"; summary+="$name 1/1  "
        grep -E '^(restart|com|console): |SERTEST: |PANIC' "$log" | tail -4 | sed 's/^/    /'
    else
        echo "FAIL $name (qemu exit $rc, want a reset and: $want)"; fail=1; summary+="$name 0/1  "
        tail -30 "$log" | sed 's/^/    /'
    fi
}
# The disk updated over the cable before the kernel starts (W98SYNC,
# docs/W98LINK.md): a copy of serial.img whose AUTOEXEC runs W98SYNC, then
# W98RW and C:\SYNCED.BAT, which only the sync brings (with DONE in it).
# scripts/w98link.py "sync" sends a folder of three files; the second
# start (the same disk) must find nothing to send.
syncrun() { # name cpu ram
    local name=$1 cpu=$2 ram=$3 log="$logs/$1.log" img="$logs/$1.img" sock="$logs/$1.sock" dir="$logs/$1-src"
    local host="$logs/$1-host.txt" ok=1
    rm -rf "$log" "$sock" "$dir" "$host"
    cp "$b/serial.img" "$img"
    printf '@ECHO OFF\r\nW98SYNC /W:20000\r\nW98RW /T\r\nIF EXIST C:\\SYNCED.BAT CALL C:\\SYNCED.BAT\r\n' > "$logs/$1.bat"
    mcopy -o -i "$img@@32256" "$logs/$1.bat" ::/AUTOEXEC.BAT
    mkdir -p "$dir/TESTS"
    printf '@ECHO OFF\r\nW32RUN SERTEST /T\r\nDONE\r\n' > "$dir/SYNCED.BAT"
    head -c 20000 /dev/urandom > "$dir/TESTS/RANDOM.BIN"
    cp "$b/SERTEST.EXE" "$dir/SERTEST.EXE"
    for round in 1 2; do
        python3 "$root/scripts/w98link.py" "unix:$sock" sync "$dir" --wait 60 >> "$host" 2>&1 &
        local peer=$!
        timeout 120 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -monitor none \
            -chardev socket,id=com1,path="$sock",server=on,wait=on -serial chardev:com1 \
            -debugcon "file:$log.$round" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$img,format=raw,if=ide" -boot c 2>/dev/null
        local rc=$?
        wait "$peer"
        rm -f "$sock"
        cat "$log.$round" >> "$log"; rm -f "$log.$round"
        [[ $rc -eq 1 ]] || { ok=0; echo "    start $round: qemu exit $rc"; }
    done
    grep -q 'sync done: 3 of 3 files sent' "$host" || { ok=0; echo "    missing: the first sync sends 3 files"; }
    grep -q 'sync done: 0 of 3 files sent' "$host" || { ok=0; echo "    missing: the second sync sends nothing"; }
    [[ $(mtype -i "$img@@32256" ::/TESTS/RANDOM.BIN | cmp - "$dir/TESTS/RANDOM.BIN" && echo same) == same ]] ||
        { ok=0; echo "    C:\TESTS\RANDOM.BIN differs"; }
    rm -rf "$img" "$dir" "$logs/$1.bat"
    if [[ $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
        sed 's/^/    /' "$host"
    else
        echo "FAIL $name"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$host"; tail -20 "$log" | sed 's/^/    /'
    fi
}
if want main || want serial; then
    for p in "486 20" "pentium3 64"; do
        set -- $p
        [[ -n $profiles && " $profiles " != *" $1 "* ]] && continue
        (( $(qemu_level "$1") < cpu_level )) && continue
        serrun "serial-$1-$2m" "$1" "$2"
    done
    for p in "pentium3 64"; do
        set -- $p
        [[ -n $profiles && " $profiles " != *" $1 "* ]] && continue
        (( $(qemu_level "$1") < cpu_level )) && continue
        restartrun "restart-watchdog-$1" "$1" "$2" W 'restart: the watchdog was not called for 2 s'
        restartrun "restart-panic-$1" "$1" "$2" P 'PANIC: test panic'
        restartrun "restart-break-$1" "$1" "$2" B 'restart: three breaks on the serial line'
        syncrun "sync-$1" "$1" "$2"
    done
fi
# WININIT.EXE from FDCONFIG.SYS (docs/cleanroom/wininit.md): a small disk
# whose WININIT.INI replaces, deletes and leaves files, started once; then
# the files are looked at from outside. It ends itself after the message
# about what could not be done has waited 10 s for a key.
wininitrun() ( # name cpu ram
    name=$1 cpu=$2 ram=$3 dir=$(mktemp -d "$logs/wininit.XXXXXX")
    trap 'rm -rf "$dir"' EXIT
    t="$dir/disk/T" img="$dir/disk.img" log="$logs/$1.log" ok=1
    mkdir -p "$dir/disk/WINDOWS" "$t/DIR" "$t/GONE/SUB"
    cp "$b/WININIT.EXE" "$b/W98RW.COM" "$b/W98RW.SYS" "$dir/disk/WINDOWS/"
    cp "$b/DONE.COM" "$dir/disk/"
    for f in A B C D E F G H I J K L; do echo "old $f" > "$t/$f.OLD"; echo "new $f" > "$t/$f.NEW"; done
    echo x > "$t/DIR/KEEP.TXT"; echo x > "$t/GONE/RO.TXT"; echo x > "$t/GONE/SUB/Long file name.txt"
    printf '%s\r\n' '; comment' '[other]' 'NUL=C:\T\L.OLD' '[ReName]' \
        'C:\T\A.OLD=C:\T\A.NEW' 'NUL=C:\T\B.OLD' 'NUL=C:\T\B.NEW' 'nul=c:\t\none.txt' \
        'C:\T\C.OLD=C:\T\MISSING.NEW' 'C:\T\DIR\D.TXT = C:\T\D.NEW' 'C:\T\E.OLD=C:\T\E.NEW' \
        'NUL=C:\T\F.OLD' 'C:\T\F.OLD=C:\T\F.NEW' 'NUL=C:\T\DIR' 'DIRNUL=C:\T\GONE' \
        'C:\T\NODIR\X.TXT=C:\T\G.NEW' 'C:\T\H.OLD=D:\H.NEW' ';NUL=C:\T\H.OLD' \
        'NUL=C:\T\LongFileName.txt' '' 'NUL=C:\T\I.OLD' '[rename]' 'NUL=C:\T\J.OLD' > "$dir/disk/WINDOWS/WININIT.INI"
    echo long > "$t/LongFileName.txt"
    echo old > "$dir/disk/WINDOWS/WININIT.BAK"
    printf 'FILES=20\r\nLASTDRIVE=Z\r\nINSTALL=C:\\WINDOWS\\WININIT.EXE\r\nINSTALL=C:\\WINDOWS\\W98RW.COM\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P=C:\\AUTOEXEC.BAT\r\n' > "$dir/disk/FDCONFIG.SYS"
    # the system disk's AUTOEXEC.BAT without a desktop, and the files that
    # InstallShield 5 leaves for its folders
    sed 's/^C:.*SHELL\.EXE$/C:\\DONE/; s/$/\r/' "$root/scripts/autoexec.bat" > "$dir/disk/AUTOEXEC.BAT"
    mkdir -p "$t/_ISTMP1.DIR/_ISTMP0.DIR"
    printf '%s\r\n' '@C:\WINDOWS\tmpcpyis.bat' > "$dir/disk/WINDOWS/WINSTART.BAT"
    printf '%s\r\n' '@rd C:\T\_ISTMP1.DIR\_ISTMP0.DIR' '@rd C:\T\_ISTMP1.DIR' \
        '@if exist C:\WINDOWS\winstart.bat del C:\WINDOWS\winstart.bat ' '@C:\WINDOWS\tmpdelis.bat' > "$dir/disk/WINDOWS/TMPCPYIS.BAT"
    printf '%s\r\n' '@if exist C:\WINDOWS\tmpcpyis.bat del C:\WINDOWS\tmpcpyis.bat' \
        '@if exist C:\WINDOWS\winstart.bat C:\WINDOWS\winstart.bat' > "$dir/disk/WINDOWS/TMPDELIS.BAT"
    source "$root/scripts/disk.sh"
    mkdisk_from "$img" "$dir/disk" WININIT >/dev/null || exit 1
    i="$img@@32256"
    mattrib +r +h +s -i "$i" ::/T/E.OLD ::/T/GONE/RO.TXT
    timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -monitor none -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$img,format=raw,if=ide" -boot c 2>/dev/null
    rc=$?
    [[ $rc -eq 1 ]] || { ok=0; echo "    qemu exit $rc"; }
    is() { [[ $(mtype -i "$i" "::/$1" 2>/dev/null) == "$2" ]] || { ok=0; echo "    $1 is not '$2'"; }; }
    gone() { for f; do mdir -b -i "$i" "::/$f" >/dev/null 2>&1 && { ok=0; echo "    $f is still there"; }; done; }
    is T/A.OLD 'new A'; is T/C.OLD 'old C'; is T/DIR/D.TXT 'new D'; is T/E.OLD 'new E'; is T/F.OLD 'new F'
    is T/G.NEW 'new G'; is T/H.OLD 'old H'; is T/J.OLD 'old J'; is T/L.OLD 'old L'; is T/DIR/KEEP.TXT x
    is T/LongFileName.txt long
    gone T/A.NEW T/B.OLD T/B.NEW T/D.NEW T/E.NEW T/F.NEW T/I.OLD T/GONE WINDOWS/WININIT.INI \
        T/_ISTMP1.DIR WINDOWS/WINSTART.BAT WINDOWS/TMPCPYIS.BAT
    mtype -i "$i" ::/WINDOWS/WININIT.BAK | cmp -s - "$dir/disk/WINDOWS/WININIT.INI" || { ok=0; echo "    WININIT.BAK is not the file"; }
    (( ok ))
)
if want main || want wininit; then
    if wininitrun "wininit-pentium3" pentium3 64; then
        echo "PASS wininit-pentium3"; summary+="wininit 1/1  "
    else
        echo "FAIL wininit-pentium3"; fail=1; summary+="wininit 0/1  "
    fi
fi
# A second FAT16 disk. C: must stay on kfs even when requested.
fatfsd_run() (
    set -e
    local dir c d log rc mode cpu=$1 ram=$2
    dir=$(mktemp -d "$logs/fatfsd.XXXXXX")
    trap 'rm -rf "$dir"' EXIT
    c="$dir/boot.img"
    d="$dir/data.img"
    cp "$b/usb.img" "$c"             # LASTDRIVE=Z
    source "$root/scripts/disk.sh"
    mkdisk "$d" 64 FATFSD
    mcopy -i "$c@@32256" "$b/FATDOS.COM" "$b/FATW32.EXE" ::/
    for mode in write read; do
        {
            printf '%s\r\n' '@ECHO OFF' 'SET W98RW_FATFSD=Cd' 'W98RW /T'
            if [[ $mode == write ]]; then
                printf '%s\r\n' 'FATDOS /T' 'W32RUN FATW32 /T' 'FATDOS /T R'
            else
                printf '%s\r\n' 'FATDOS /T R' 'W32RUN FATW32 /T R'
            fi
            printf 'DONE\r\n'
        } > "$dir/AUTOEXEC.BAT"
        mcopy -o -i "$c@@32256" "$dir/AUTOEXEC.BAT" ::/
        log="$logs/fatfsd-${cpu%%,*}-$mode.log"
        rc=0
        timeout 60 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -serial none -monitor none \
            -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$c,format=raw,if=ide,index=0,snapshot=on" \
            -drive "file=$d,format=raw,if=ide,index=1" -boot c || rc=$?
        [[ $rc == 1 ]]
        grep -q 'kfs: C: is FAT' "$log"
        grep -q 'kfs: D: FAT16 on ata1 at sector 63 is left to a file system driver' "$log"
        grep -q 'ios: D: is the partition of type 6 at sector 63 of disk 1' "$log"
        grep -q 'ALL TESTS DONE' "$log"
        grep -q 'fatfsd: D: FAT16 through IOS' "$log"
        grep -q 'FATDOS: PASS' "$log"
        if [[ $mode == write ]]; then
            grep -q 'FATDOS: CREATED' "$log"
            grep -q 'FATW32: PASS' "$log"
        else
            grep -q 'FATW32: REMOUNT PASS' "$log"
        fi
        # Inspect the partition without repairing it or writing through another mount.
        dd if="$d" of="$dir/part.img" bs=512 skip=63 status=none
        fsck.fat -n "$dir/part.img"
        mdir -i "$dir/part.img" '::/Long Folder' > "$dir/list"
        grep -Fq 'Shared report.txt' "$dir/list"
        grep -Fq 'Shared result.txt' "$dir/list"
        printf 'DOS\r\nWin32\r\n' > "$dir/want"
        mtype -i "$dir/part.img" '::/Long Folder/Shared report.txt' | cmp - "$dir/want"
        mtype -i "$dir/part.img" ::/LONGFO~1/SHARED~2.TXT | cmp - "$dir/want"
        python3 -c 'import sys; sys.stdout.buffer.write(bytes(65 + i % 23 for i in range(70000)))' > "$dir/big"
        mtype -i "$dir/part.img" '::/Long Folder/Several clusters.bin' | cmp - "$dir/big"
    done
)
for p in "486 20" "pentium,mmx=on 32" "pentium3 64"; do
    set -- $p
    if [[ $1 == pentium,* ]]; then
        want main || continue
    else
        want system || continue
    fi
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$1") < cpu_level )) && continue
    fatfsd_run "$1" "$2"
    rc=$?
    if [[ $rc == 0 ]]; then
        echo "PASS fatfsd-${1%%,*}"; summary+="fatfsd-${1%%,*} 1/1  "
    else
        echo "FAIL fatfsd-${1%%,*}"; summary+="fatfsd-${1%%,*} 0/1  "; fail=1
        cat "$logs/fatfsd-${1%%,*}-"*.log
    fi
done

# FAT12 and FAT32 on a second disk, by the kernel's file system and by the
# FSD: names, aliases, times, a full disk, a second boot, fsck.fat
for p in "486 20" "pentium,mmx=on 32" "pentium3 64"; do
    set -- $p
    if [[ $1 == pentium,* ]]; then
        want main || continue
    else
        want system || continue
    fi
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$1") < cpu_level )) && continue
    if B="$b" QEMU="$qemu" "$root/scripts/fatvol.sh" "$logs" "$1" "$2"; then
        echo "PASS fatvol-${1%%,*}"; summary+="fatvol-${1%%,*} 1/1  "
    else
        echo "FAIL fatvol-${1%%,*}"; summary+="fatvol-${1%%,*} 0/1  "; fail=1
        tail -n 60 "$logs/fatvol-${1%%,*}-"*.log
    fi
    # the disk of a removable drive changed, with and without open files
    if B="$b" QEMU="$qemu" "$root/scripts/volswap.sh" "$logs" "$1" "$2"; then
        echo "PASS volswap-${1%%,*}"; summary+="volswap-${1%%,*} 1/1  "
    else
        echo "FAIL volswap-${1%%,*}"; summary+="volswap-${1%%,*} 0/1  "; fail=1
        tail -n 60 "$logs/volswap-${1%%,*}-"*.log
    fi
done

# A file system driver through IFSMgr (ifs.img): IFSTEST.VXD mounts the
# partition of type 7Fh on the second IDE disk (ifs-disk.img), checks
# ring-0 file calls there and on C: (ifs.img) and VCACHE; IFSDOS and IFSW32
# read its files from DOS and Win32. The CD-ROM drive holds cd.iso: the
# kernel's ATAPI driver and ISO 9660 serve it to CDDOS and CDW32; LFNDOS
# uses long file names from DOS (INT 21h AX=71xxh) on C: and the CD
want system && for p in "486 20" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="ifs-${1}-${2}m" log="$logs/ifs-${1}-${2}m.log"
    [[ -n $profiles && " $profiles " != *" $1 "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    rm -f "$log"
    timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot -nic none -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/ifs.img,format=raw,if=none,id=c,snapshot=on" -device ide-hd,drive=c,bus=ide.0,unit=0 \
        -drive "file=$b/ifs-disk.img,format=raw,if=none,id=d,snapshot=on" -device ide-hd,drive=d,bus=ide.0,unit=1 \
        -drive "file=$b/cd.iso,format=raw,if=none,id=cd,media=cdrom,readonly=on" -device ide-cd,drive=cd,bus=ide.1,unit=0 \
        -drive "file=$b/floppy.img,format=raw,if=floppy,snapshot=on" -boot c 2>/dev/null
    rc=$?
    ok=1
    for want in 'is the partition of type 7f' 'IFSTEST: mounted on drive' 'ifs: [D-H]: mounted by the FSD' \
        'vcache: FSD 1 registered' 'IFSTEST: PASS' 'IFSDOS: PASS' 'IFSW32: PASS' 'IFSDOS: ALL RELEASED' \
        'is CD-ROM drive 0' 'isofs: [D-H]: ISO 9660 + Joliet' 'CDDOS: PASS' 'CDW32: PASS' 'LFNDOS: PASS' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
        grep -E '^(ifs|isofs|IFSTEST|IFSDOS|IFSW32|CDDOS|CDW32|LFNDOS): ' "$log" | sed 's/^/    /'
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
done
# The system disk (build/system.img, scripts/mksystem.sh) as the primary
# IDE disk, booted from its MBR without a floppy: FreeDOS, W98RW and the
# desktop shell from C:\WINDOWS (scripts/sysboot.py waits for the shell,
# saves a screenshot in the logs and quits QEMU). The "chs" run gives the
# disk a geometry of 8 heads x 32 sectors, unlike the image's 16 x 63,
# and makes the MBR and FreeDOS's boot sector read by CHS, as on a BIOS
# without the INT 13h extensions (the Libretto 20CT's) with a CF card.
sysimg() { # name cpu ram image drive-options
    local name=$1 cpu=$2 ram=$3 img=$4 dev=$5 log="$logs/$1.log" mon="$logs/$1.mon"
    rm -f "$log" "$mon" "$logs/$name.png"
    python3 "$root/scripts/sysboot.py" "$log" "$mon" "$logs/$name.png" 90 > "$logs/$name.txt" &
    local watch=$!
    timeout 120 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot \
        -nic none -monitor "unix:$mon,server,nowait" -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$img,format=raw,if=none,id=c,snapshot=on" -device "ide-hd,drive=c$dev" -boot c 2>/dev/null
    local rc=$?
    wait "$watch"; local ok=$?
    rm -f "$mon"
    cat "$logs/$name.txt" >> "$log"
    if [[ $rc -eq 0 && $ok -eq 0 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
    fi
    sed 's/^/    /' "$log"
}
want system && for p in "486 20" "pentium3 64"; do
    set -- $p
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$1") < cpu_level )) && continue
    sysimg "system-${1%%,*}-${2}m" "$1" "$2" "$b/system.img" ''
done
if want system && [[ -z $profiles || " $profiles " == *" 486 "* ]] && (( cpu_level == 4 )); then
    chs="$logs/system-chs.img"
    cp "$b/system.img" "$chs"
    nasm -f bin -DCHSONLY -o "$logs/MBRCHS.BIN" "$root/loader/mbr.asm"
    python3 - "$chs" "$logs/MBRCHS.BIN" <<'PY'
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
    sysimg system-chs-486-20m 486 20 "$chs" ',cyls=957,heads=8,secs=32,bios-chs-trans=none'
    rm -f "$chs" "$logs/MBRCHS.BIN"
fi
# The setup medium (docs/SETUP.md): a copy with /T installs on small disks
# from CD and from USB, each of which then starts alone
if { want system || want setup; }; then
    case $cpu_level in
        4) p="486 20" ;;
        5) p="pentium,mmx=on 32" ;;
        *) p="pentium3 64" ;;
    esac
    set -- $p
    if [[ -z $profiles || " $profiles " == *" ${1%%,*} "* ]]; then
        iso="$logs/setup-test.iso"
        SETUP_ISO="$iso" SETUP_ARGS=/T bash "$root/scripts/mksetup.sh" &&
            B="$b" python3 "$root/scripts/setuptest.py" "$iso" "$logs" "$qemu" "$1" "$2" | tee "$logs/setup.txt"
        [[ ${PIPESTATUS[0]} -eq 0 ]] || { fail=1; [[ -s $logs/setup.txt ]] || echo "FAIL setup"; }
        while read -r r name _; do
            [[ $r == PASS ]] && summary+="$name 1/1  "
            [[ $r == FAIL ]] && { summary+="$name 0/1  "; fail=1; }
        done < "$logs/setup.txt"
        rm -f "$iso"
    fi
fi
# VxDs at application time (tests/appytest): APPYTEST from the shell's
# [Startup] on a copy of the system disk. "ondemand": the VxD's first
# request starts the message server; "boot": SYSTEM.INI's [boot] drivers=
# loads the 16-bit driver and the registry's StaticVxD the VxD
appy_run() { # name arguments
    local name=appy-$1 log="$logs/appy-$1.log" img="$logs/appy-$1.img" d="$logs/appy-$1.d" i
    i="$img@@32256"
    rm -rf "$d" "$log"; mkdir -p "$d"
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
    mkfifo "$img.key"
    timeout 60 "$qemu" -cpu pentium3 -m 64 -display none -no-reboot -nic none -monitor stdio -serial none \
        -debugcon "file:$log" -drive "file=$img,format=raw,if=ide" -boot c < "$img.key" > /dev/null 2>&1 &
    local pid=$! keys=0 key
    exec {key}> "$img.key"
    while kill -0 $pid 2>/dev/null && ! grep -qE $'^APPYTEST: (PASS|FAIL)\r?$|PANIC' "$log" 2>/dev/null; do
        sleep 0.5
        if ((keys < 5)) && grep -q '^APPYTEST: error box up' "$log" 2>/dev/null; then
            ((keys++)) && echo 'sendkey ret' >&$key
        fi
    done
    exec {key}>&-
    kill $pid 2>/dev/null; wait $pid 2>/dev/null
    rm -rf "$img" "$img.key" "$d"
    grep -q '^APPYTEST: PASS' "$log"
}
if want system && [[ -z $profiles || " $profiles " == *" pentium3 "* ]]; then
    appy_run ondemand '' & ondemand=$!
    appy_run boot ' /O'; boot=$?
    wait $ondemand; ondemand=$?
    for r in "ondemand $ondemand" "boot $boot"; do
        set -- $r
        if [[ $2 == 0 ]]; then
            echo "PASS appy-$1"; summary+="appy-$1 1/1  "
        else
            echo "FAIL appy-$1"; summary+="appy-$1 0/1  "; fail=1
        fi
        grep -aE '^(APPY|shell:|w16:)' "$logs/appy-$1.log" | sed 's/^/    /'
    done
fi
# Real-mode initialisation of static VxDs (tests/realinit): SYSTEM.INI's
# device= names one that checks what it is given and one that refuses
if want system && [[ -z $profiles || " $profiles " == *" pentium3 "* ]]; then
    log="$logs/realinit.log" img="$logs/realinit.img"
    rm -f "$log"
    cp "$b/system.img" "$img"
    mcopy -o -i "$img@@32256" "$b/REALINIT.VXD" "$b/REALREF.VXD" ::/WINDOWS/SYSTEM/
    mcopy -i "$img@@32256" ::/WINDOWS/SYSTEM.INI "$img.ini"
    sed -i 's/^\[386Enh\]\r$/&\ndevice=REALREF.VXD\r\ndevice=REALINIT.VXD\r/I' "$img.ini"
    printf '\r\n[REALINIT]\r\nLine=one\r\nLine=two\r\nOn=yes\r\nOff=0\r\nWord=zz\r\nDec=1234\r\nHex=1F\r\n' >> "$img.ini"
    mcopy -o -i "$img@@32256" "$img.ini" ::/WINDOWS/SYSTEM.INI
    timeout 60 "$qemu" -cpu pentium3 -m 64 -display none -no-reboot -nic none -monitor none -serial none \
        -debugcon "file:$log" -drive "file=$img,format=raw,if=ide" -boot c 2>/dev/null &
    pid=$!
    while kill -0 $pid 2>/dev/null && ! grep -qE '^REALINIT: |PANIC' "$log" 2>/dev/null; do sleep 0.5; done
    kill $pid 2>/dev/null; wait $pid 2>/dev/null
    if grep -q '^REALINIT: PASS' "$log" && ! grep -q 'REALREF *: FAIL' "$log"; then
        echo "PASS realinit"; summary+="realinit 1/1  "
    else
        echo "FAIL realinit"; summary+="realinit 0/1  "; fail=1
    fi
    grep -aE 'REALINIT|REALREF' "$log" | sed 's/^/    /'
    rm -f "$img" "$img.ini"
fi
# The programs from the system disk's own folders: the tests in C:\TESTS
# find the system DLLs next to KERNEL32.DLL in C:\WINDOWS (a copy of the
# image with an AUTOEXEC.BAT that runs them with /T instead of the shell)
if want system && [[ -z $profiles || " $profiles " == *" pentium3 "* ]]; then
    name=system-tests-pentium3-64m log="$logs/system-tests-pentium3-64m.log" img="$logs/system-tests.img"
    cp "$b/system.img" "$img"
    # the loader from FDCONFIG.SYS as on the system disk, with /T
    printf 'FILES=40\r\nBUFFERS=20\r\nLASTDRIVE=Z\r\nINSTALL=C:\\WINDOWS\\W98RW.COM /T\r\nSHELL=C:\\COMMAND.COM C:\\ /E:512 /P\r\n' > "$logs/FDCONFIG.SYS"
    printf '%s\r\n' '@ECHO OFF' 'PATH C:\WINDOWS;C:\TESTS;C:\' 'SET BLASTER=A220 I5 D1 H5 P330 T6' \
        'W32RUN C:\TESTS\W32TEST /T' 'W32RUN C:\TESTS\TTTEST /T' 'W32RUN C:\TESTS\GUITEST /T' 'W32RUN DXTEST /T' 'W32RUN C:\TESTS\D3DTEST /T' \
        'W32RUN C:\TESTS\D3D8TEST /T' 'W32RUN C:\TESTS\D3D9TEST /T' 'W32RUN C:\TESTS\RMTEST /T' 'W32RUN C:\TESTS\AVITEST /T' \
        'W32RUN C:\TESTS\QZTEST /T' 'W32RUN C:\TESTS\COMTEST /T' 'W32RUN C:\TESTS\APPTEST /T' 'W32RUN C:\WINDOWS\REGEDIT /T' \
        'C:\DONE' > "$logs/AUTOEXEC.BAT"
    mcopy -o -i "$img@@32256" "$logs/AUTOEXEC.BAT" "$logs/FDCONFIG.SYS" "$b/DONE.COM" ::/
    rm -f "$logs/AUTOEXEC.BAT" "$logs/FDCONFIG.SYS"
    timeout 200 "$qemu" -cpu pentium3 -m 64 -display none -no-reboot \
        -nic none -monitor none -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$img,format=raw,if=ide" -boot c 2>/dev/null
    rc=$?
    rm -f "$img"
    ok=1
    for want in 'RESULT: PASS' 'W32TEST: PASS' 'TTTEST: the system has the fonts' 'TTTEST: PASS' 'GUITEST: PASS' 'GUITEST: a DOS program with DPMI ran in a DOS window' 'DXTEST: PASS' 'D3DTEST: PASS' 'D3D8TEST: PASS' 'D3D9TEST: PASS' \
        'RMTEST: PASS' 'AVITEST: PASS' 'QZTEST: PASS' 'COMTEST: PASS' 'APPTEST: PASS' 'REGEDIT: PASS' 'ALL TESTS DONE'; do
        grep -q "$want" "$log" || { ok=0; echo "    missing: $want"; }
    done
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"; summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
fi
# A build for a newer CPU on the CPU just below it: the loader must say so
# and stop (exit code 9) before the kernel runs
older=
(( cpu_level == 5 )) && older="486 20"
(( cpu_level == 6 )) && older="pentium,mmx=on 32"
if [[ -n $older ]] && want main; then
    set -- $older
    name="refuse-${1%%,*}-${2}m" log="$logs/refuse-${1%%,*}-${2}m.log"
    timeout 60 "$qemu" -cpu "$1" -m "$2" -display none -no-reboot \
        -nic none -monitor none -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/test.img,format=raw,if=ide,snapshot=on" -boot c
    rc=$?
    if [[ $rc -eq 19 ]] && grep -q 'This build of win98rw needs' "$log" && ! grep -q 'Kernel: starting' "$log"; then
        echo "PASS $name: the loader refuses the ${1%%,*}"; summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc, want 19 = loader exit code 9)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
fi
echo "SUMMARY: $summary"
# a group name that matches nothing (or a TEST_GROUPS that lost its value)
# must not pass with nothing run
[[ -z ${summary// /} ]] && { echo "FAIL: no runs (TEST_GROUPS=$groups)"; fail=1; }
exit $fail
