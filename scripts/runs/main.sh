# Group "main" (scripts/test-qemu.sh): test.img holds every test; the boots
# from a USB stick; and the CPU below the build's, which the loader refuses.

# What the log of the main run must hold. GUITEST and the others print
# PASS themselves; the rest are the parts that could be left out unseen.
main_log() {
    local depth phase
    has 'RESULT: PASS' 'V86TEST: PASS' 'HDTEST: PASS' 'LBA, DMA, "' 'XMSTEST: PASS' 'EMSTEST: PASS' 'VCPITEST: PASS' \
        'ems: EMS 4.0, page frame at d000' 'PICTEST: PASS' 'VMTEST: PASS' 'VXDTEST: PASS' 'SVCTEST: PASS' 'DEVTEST: PASS' \
        'IOSTEST: PASS' 'SBTEST: PASS' 'ARBTEST: PASS' 'sndarb: VM 2 takes the sound card' 'FSTEST: PASS' 'SWAPTEST: PASS' \
        'swap: C:.pagefile.swap, ' 'vcache: 320 KiB from the settings' 'registry: SYSTEM.DAT' 'driver testvxd.vxd (registry)' \
        'APMTEST: PASS' 'apm: BIOS 102, version 102' 'APMTEST: standby: asked, told, woke'
    # DPMITEST lets a CPU without CPUID's DE bit miss the watchpoint (86Box
    # does). QEMU's debug registers work, so here it is a failure
    has 'DPMITEST: PASS' 'DPMITEST: USE16 timer in a 32-bit client' 'dpmi: bad client memory' 'dpmi: bad client memory at c0100ff4 (to be written' 'dpmi: client general protection at ffff:00001234' \
        "dpmi: VM [0-9]*'s host is gone" 'DPMITEST: a watchpoint (0B00h) triggered on a write' \
        'DPMITEST: a VxD hears when an interrupt of 0300h returns'
    never 'DPMITEST: no watchpoint hit'
    # DOS programs: full screen, in a window, and Windows programs from DOS
    has 'DOSWTEST: PASS' 'DOSWTEST: a key left in the keyboard controller still comes' 'DRUNTEST: PASS' 'DRUNTEST: a DOS window ended from outside took its machine along' 'dosrun: the desktop is back' \
        'MOUSTEST: PASS' 'MOUSTEST: 00h/21h 5 buttons, 11h unchanged: PASS' 'MOUSTEST: BACK 1E58 6158 1E58' 'GFXTEST: PASS' \
        'WINXTEST: PASS' 'WINXTEST: PASS (without the desktop)' 'winexec: VM 1 has no desktop: ' 'CLIPTEST: PASS' \
        'DOSPRMPT: PASS' 'DOSPRMPT: graphics full screen and back' 'DOSPRMPT: a DOS/4GW program ran in the window' \
        'DOSPRMPT: a VCPI program got no VCPI in the window, then MS-DOS mode was offered' \
        'DOSPRMPT: START /W waited for a Windows program' 'DOSPRMPT: Alt+Enter round trip: PASS' \
        'DOSPRMPT: CLIPTEST copied text between a DOS program and the desktop' 'DOSPRMPT: DPMITEST ran in the window' \
        'INT 10h through 0302h sets a mode the DOS window shows'
    has 'W32TEST: PASS' 'DIOCTEST: PASS' 'DIOCTEST: a 16-bit handler in a second program: PASS' \
        'DIOCTEST: two VMM time-outs signalled two waits: PASS' 'CONTEST: PASS' 'CRTTEST: PASS' 'NLSTEST: PASS' 'EXITPROB: PASS' \
        'STKPROBE: PASS' 'GDIEND: PASS' 'GDIEND: bitmap limit: PASS' 'STRTPROB: PASS' 'CONDOS: PASS' 'DBGTEST: PASS' 'APIPROBE: PASS' 'DLLPROB: PASS' 'COMTEST: PASS' 'W16TEST: PASS' \
        'W16TEST: GDI driver object: PASS'
    times 2+ '^w16: W16FAIL: LibMain failed'    # a missing DLL would also give two null handles
    never 'exception 80000004'                  # the scheduler's breakpoints (threads.inc) must not reach a program
    has 'TTTEST: PASS (TrueType)' 'TTTEST: PASS (raster)' 'TTTEST: MS Sans Serif is W98RW' 'GUITEST: PASS' \
        'GUITEST: a DOS program with DPMI ran in a DOS window' 'GUITEST: Close Program ended a program that did not respond' \
        'watchdog: thread [0-9]* ended by Ctrl+Alt+Del' 'GUITEST: the watchdog ended a thread stuck in a system DLL' \
        'PENPROBE: PASS' 'CLRPROBE: PASS' 'HATCHPRB: PASS' 'MSIMGPRB: PASS' 'PATHPRB: PASS' 'FONTPRB: PASS' 'ROTPRB: PASS' 'STRINGS: PASS'
    has 'DRVINST: PASS' 'DRVFIND: PASS' 'CONTROL: PASS' 'SHELL: PASS' 'REGTEST: PASS' 'APPTEST: PASS' 'REGEDIT: PASS'
    # QEMU's VGA (1234:1111) has no driver: the standard PCI adapter of
    # Windows 98 SE, in the registry and EnumDisplayDevices (E07);
    # Display\0000 and 0001 are the test drivers W16MODE's and W16H555's
    has -F '"Standard PCI Graphics Adapter (VGA)" flags 15 id "PCI\VEN_1234&DEV_1111&SUBSYS_11001AF4&REV_02\BUS_00&DEV_02&FUNC_00" key "System\CurrentControlSet\Services\Class\Display\0002"' \
        'Class\Display\0002\MatchingDeviceId = "PCI\CC_0300"' \
        '\CompatibleIDs = "PCI\VEN_1234&DEV_1111&REV_02,PCI\VEN_1234&DEV_1111,PCI\VEN_1234&CC_030000,PCI\VEN_1234&CC_0300,PCI\VEN_1234,PCI\CC_030000,PCI\CC_0300"'
    # its monitor, from the EDID the video BIOS reads
    has 'configmg: MONITOR\\RHT1234\\PCI_VEN_1234&DEV_1111&' 'W16TEST: monitor data 0x00000000'
    has -F '"QEMU Monitor" flags 15 id "MONITOR\RHT1234\PCI_VEN_1234&DEV_1111&SUBSYS_11001AF4&REV_02_BUS_00&DEV_02&FUNC_00" key "System\CurrentControlSet\Services\Class\Monitor\0000"'
    # sound and input; the forced Pentium mixer must not hide a failure on the default path
    has 'SNDTEST: PASS' 'DSTEST: mixer forced by W98RW_DSCPU=pentium: PASS' 'RECTEST: PASS' 'DITEST: PASS' 'AVITEST: PASS' 'QZTEST: PASS'
    times 2 '^DSTEST: PASS'
    never '^DSTEST: FAIL'
    has 'DXTEST: PASS' 'DXTEST: video memory heap: [0-9]* surfaces: PASS' 'DXTEST: blitters forced by W98RW_DDCPU=pentium: PASS' \
        'DXTEST: windowed 16 bpp: PASS' \
        'DXTEST: frame counter: PASS'
    # HALTEST runs on W16DISP and twice on W16RECT, the second time in a
    # program that did not start the driver. All must pass, and only the
    # W16RECT runs check the return to the desktop
    times 3+ 'HALTEST: HAL of the display driver, [0-9]* checks: PASS'
    times 3+ 'HALTEST: bitmaps in video memory: 42 scenes'
    has 'HALTEST: DirectDraw desktop return: PASS' 'HALTEST: no HAL of the display driver, [0-9]* checks: PASS' \
        'HALTEST: from a second program: PASS' 'HALTEST: rectangular heap: PASS' 'HALTEST: banked display driver, [0-9]* checks: PASS' \
        'HALTEST: offscreen video memory, [0-9]* checks: PASS' 'HALTEST: primary gamma, [0-9]* checks: PASS' 'HALTEST: driver planar YUV: PASS'
    never 'HALTEST: FAIL'
    # TESTVXD's GET_VDD_BANK: the VDD keeps the 64 KiB after the screen
    has 'vdd: VGA 4-plane area 50000-5ffff (eax=5), driver memory from 60000' 'HALTEST: heap from 60000 after VDD_DRIVER_REGISTER: PASS'
    has 'GLSOFT: [0-9]* checks: PASS' 'GLTEST: [0-9]* checks: PASS' 'GLTEST: a display driver without OpenGL: PASS'
    has 'D3DTEST: PASS' 'D3DTEST: pixel loops forced by W98RW_D3DSPAN=generic: PASS' 'RMTEST: PASS'
    # Direct3D 8 and 9 on VBE, then on W16H555, whose screen is 5-5-5 where
    # its mode list says 5-6-5 (CIRRUSMM.DRV on the GD5429), and which has
    # no mode of 32 bits
    times 2 '^D3D8TEST: PASS'
    times 2 '^D3D9TEST: PASS'
    times 2 '^D3D[89]TEST: full screen, 32 bits: [1-9]'
    times 2 '^D3D[89]TEST: full screen, 32 bits: 0 modes'
    for depth in 8 16; do
        for phase in initial 'after CDS_TEST' active restored; do has "DISPCHK: $phase 640x480x$depth"; done
    done
    has 'DISPCHK: display HAL 0' 'DISPCHK: display HAL 1' 'DISPCHK: active 640x480x32' \
        'DISPCHK: GetDisplayMode 00000000 640x480x32 pitch 2560'
    times 4 'DISPCHK: gamma 8 bpp, get 0, PASS'
    times 4 'DISPCHK: gamma 16 bpp, get 1, PASS'
    times 3 'DISPCHK: DirectDraw released'
    times 2 'DISPCHK: opening initial desktop'
    times 5 'DISPCHK: CDS_TEST 0'
    times 7 'DISPCHK: PASS'
    # MODEPROBE on W16MODE.DRV: the registry modes its ValidateMode accepts,
    # CDS_TEST through ValidateMode, DirectDraw and GDI changing the
    # resolution through ReEnable (docs/TESTING.md)
    has 'MODEPROBE: gdi count 7' 'MODEPROBE: gdi 0 640x480x4 0 Hz' 'MODEPROBE: gdi 3 1024x768x8 0 Hz' \
        'MODEPROBE: gdi 6 640x480x32 0 Hz' 'MODEPROBE: test 640x480x4 1' 'MODEPROBE: test 640x480x24 -2' \
        'MODEPROBE: test 1152x864x8 0' 'MODEPROBE: test 1280x1024x16 -2' 'MODEPROBE: ddx 800x600x16 pitch 1600' \
        'MODEPROBE: ddset 800x600x16 00000000 get 00000000 800x600x16 pitch 1600 lock 00000000 800x600 pitch 1600' \
        'MODEPROBE: ddset 1024x768x8 00000000 get 00000000 1024x768x8 pitch 1024 lock 00000000 1024x768 pitch 1024' \
        'MODEPROBE: ddrestore 00000000' 'MODEPROBE:   after set screen 1024x768x8' \
        'MODEPROBE:   after set screen 640x480x32' 'MODEPROBE: restored screen 640x480x8' 'MODEPROBE: done'
    never 'MODEPROBE: ddx 1280x1024' 'MODEPROBE: ddx 640x480x24'
    has 'ALL TESTS DONE'
}

# The IDE disk is a copy written for real. Afterwards fsck.fat checks what
# FSTEST and the others wrote, deleted and moved, and what DOS did under
# FSTEST's volume lock; the kernel's log file is compared with the debug
# console, and wavcheck.py looks in QEMU's recording of the Sound Blaster
# for SNDTEST's tones and AVITEST's MCI plays (CVID.AVI 660 Hz, RLE.AVI
# 550 Hz, MPEG1.MPG 1650 Hz; MSVC.AVI's 880 Hz adds to SNDTEST's).
main_run() { # NAME
    local hd=$logs/$1-hd.img part=$logs/$1-c.img klog=$logs/$1-W98RW.LOG wav=$logs/$1.wav mon=$logs/$1.mon input start
    log=$logs/$1.log ok=1
    rm -f "$log" "$mon" "$wav"
    cp "$b/test.img" "$hd"
    python3 "$root/scripts/qemu-input.py" "$log" "$mon" & input=$!
    start=$(date +%s%N)
    # 291 to 360 s on CI's machines by 25.12, most of it the tests' own waits
    boot 480 "$cpu" "$ram" "$log" -monitor "unix:$mon,server,nowait" \
        -audiodev "wav,id=snd,path=$wav" -device sb16,audiodev=snd \
        -drive "$ide,file=$hd" -drive "file=$b/floppy.img,format=raw,if=floppy,snapshot=on"
    rc=$?
    ms=$(( ($(date +%s%N) - start) / 1000000 ))
    wait "$input"
    main_log
    fat_clean "$hd" 63 "$part" "C: is clean" || miss "fsck.fat: C: has errors"
    if mcopy -o -n -i "$part" ::/W98RW.LOG "$klog" 2>> "$log"; then
        python3 "$root/scripts/klogcheck.py" "$klog" "$log" >> "$log" 2>&1 || miss "klogcheck failed"
    else
        miss 'klogcheck: no C:\W98RW.LOG'
    fi
    rm -f "$mon" "$hd" "$part"
    tones "$wav" 1000:400 500:500 750:400 440:400 440+1500:300 880:300 2000:450 1200:200 660:600 550:500 1400:400 1650:600
}
for m in "${main_machines[@]}"; do      # test-qemu.sh: those selected, none without "main"
    use "$m"
    passed=0
    for ((run = 1; run <= repeat; run++)); do
        name=$id; (( repeat > 1 )) && name+=-$run
        main_run "$name"
        if [[ $rc -eq 1 && $ok -eq 1 ]]; then
            echo "PASS $id ($ms ms)"; passed=$((passed + 1))
            (( repeat > 1 )) || indent "$log"
        else
            echo "FAIL $id (qemu exit $rc, exit code $(( (rc - 1) / 2 )))"; fail=1     # isa-debug-exit: status = code << 1 | 1
            indent "$log"
        fi
    done
    summary+="$id $passed/$repeat  "
done

# Boot disposable USB copies. With DISK=BIOS FreeDOS must still read C:.
# With the kernel in charge neither log rotation nor swap may touch C:.
# The regular main run above covers the explicit UMB range.
usb_boot() { # bios|existing|absent
    local tmp img fat disk=ON checks=('W32RUN SWAPTEST /T /U') f
    log=$logs/usb-boot-$1.log ok=1
    tmp=$(mktemp -d "$logs/usb-boot.XXXXXX") || exit 1
    img=$tmp/boot.img fat=$tmp/boot.img@@32256
    cp "$b/usb.img" "$img" || exit 1
    printf 'current\r\n' > "$tmp/W98RW.LOG"
    printf 'previous\r\n' > "$tmp/W98RW.OLD"
    [[ $1 == bios ]] && { disk=BIOS; checks=(); }
    printf '%s\r\n' '@ECHO OFF' "SET W98RW_DISK=$disk" 'SET W98RW_UMB=AuTo' \
        'SET W98RW_SWAPFILE=C:\pagefile.swap' 'SET W98RW_SWAPSIZE=1' 'W98RW /T' \
        'EMSTEST /T' "${checks[@]}" 'DONE' > "$tmp/AUTOEXEC.BAT"
    mcopy -o -i "$fat" "$tmp/AUTOEXEC.BAT" "$tmp/W98RW.LOG" "$tmp/W98RW.OLD" ::/ || exit 1
    if [[ $1 == existing ]]; then
        truncate -s 2M "$tmp/pagefile.swap"
        printf 'end' >> "$tmp/pagefile.swap"
        mcopy -i "$fat" "$tmp/pagefile.swap" ::/ || exit 1
    fi
    boot 60 pentium,mmx=on 32 "$log" -device piix3-usb-uhci \
        -drive "file=$img,format=raw,if=none,id=stick" -device usb-storage,drive=stick,bootindex=1
    rc=$?
    has 'EMSTEST: PASS' 'ALL TESTS DONE'
    if [[ $1 == bios ]]; then
        has 'kfs: the disks stay with DOS and the BIOS'
    else
        has 'kfs: C: is FAT.* on USB disk' 'SWAPTEST: USB swap refused: PASS'
    fi
    for f in W98RW.LOG W98RW.OLD; do
        mtype -i "$fat" "::/$f" | cmp - "$tmp/$f" || miss "$f changed"
    done
    if [[ $1 == existing ]]; then
        mtype -i "$fat" ::/pagefile.swap | cmp - "$tmp/pagefile.swap" || miss 'pagefile.swap changed'
    elif mdir -i "$fat" ::/pagefile.swap >/dev/null 2>&1; then
        miss 'a pagefile.swap was made'
    fi
    rm -rf "$tmp"
    report "usb-boot-$1"
}
if group main && [[ $(machines pentium,mmx=on:32) ]]; then
    for mode in bios existing absent; do usb_boot $mode; done
fi

# A build for a newer CPU on the CPU just below it: the loader must say so
# and stop (exit code 9, QEMU's 19) before the kernel runs
case $cpu_level in 5) older=486:20 ;; 6) older=pentium,mmx=on:32 ;; *) older= ;; esac
if group main && [[ -n $older ]]; then
    use "$older"
    log=$logs/refuse-$id.log ok=1
    boot 60 "$cpu" "$ram" "$log" -drive "$snap,file=$b/test.img"
    rc=$?
    has 'This build of win98rw needs'
    never 'Kernel: starting'
    [[ $rc -eq 19 ]] && rc=1
    report "refuse-$id"
fi
