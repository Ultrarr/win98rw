# Group "video" (scripts/test-qemu.sh): our chip drivers on QEMU's Cirrus and
# ATI cards, the start of an installed display driver, and the WDM layer.

# The hardware cursor in a screenshot: cursorshot.py in the background.
shot_start() { # NAME: also sets $log and $mon
    log=$logs/$1.log mon=$logs/$1.mon ok=1
    rm -f "$log" "$mon"
    python3 "$root/scripts/cursorshot.py" "$log" "$mon" "$logs/$1-cursor.png" > "$logs/$1-cursor.txt" & shot=$!
}
shot_end() { # NAME
    wait "$shot" || miss 'cursorshot.py failed'
    rm -f "$mon"
    cat "$logs/$1-cursor.txt" >> "$log"
}

# Our chip driver (w32/gdi32/accel.c, w32/ddraw/hal.c) on QEMU's Cirrus
# Logic CL-GD5446, with video.img: GDI and DirectDraw through the
# blitter, then as the older Cirrus chips, then DirectDraw on the HEL, then
# DOS windows on a desktop behind VBE 1.2's bank window (W98RW_VBEBANK=1);
# first KDRVTEST, the kernel's services for chip drivers, with QEMU's edu
# test device (MMIO interrupt acknowledge, bus master DMA) where the CPU has
# a local APIC (edu needs MSI, so not on the 486)
group video && for m in $(machines 486:20 pentium3:64); do
    use "$m"
    edu=()
    [[ $cpu == pentium3 ]] && edu=(-device edu)
    shot_start "cirrus-$id"
    # AVITEST /S draws videos with their picture in video memory
    # GUITEST runs twice, DXTEST three times and DOSPRMPT /T here (86 s on a
    # fast machine by 23.12, before DOSPRMPT)
    # the CD is for GFXTEST, which reads it into planar video memory
    boot 190 "$cpu" "$ram" "$log" -vga cirrus "${edu[@]}" -monitor "unix:$mon,server,nowait" -drive "$snap,file=$b/video.img" \
        -drive "$ide,file=$b/cd.iso,index=2,media=cdrom,readonly=on"
    rc=$?
    shot_end "cirrus-$id"
    if [[ $cpu == pentium3 ]]; then
        has 'KDRVTEST: interrupt and DMA through edu' 'KDRVTEST: frame buffer .* mapped write combining'
    else
        has 'KDRVTEST: frame buffer .* mapped uncached (asked write combining)'
    fi
    has 'KDRVTEST: PASS' 'gdi: accelerator Cirrus Logic CL-GD5446' 'gdi: hardware cursor at ' \
        'ddraw: chip driver for Cirrus Logic CL-GD5446' 'DXTEST: device Cirrus Logic CL-GD5446' 'DXTEST: PASS' 'D3DTEST: PASS' \
        'AVITEST: PASS' 'OVLTEST: .* drawn by the CPU: PASS' 'DXTEST: accelerator set by W98RW_ACCEL=compat: PASS' \
        'DXTEST: chip driver set by W98RW_DDHAL=0: PASS' 'ddraw: Cirrus Logic CL-GD5446 not used (emulation only)' \
        'gdi: VBE 1.2 mode .*, banked window a0000' \
        'GFXTEST: full screen RCL and RCR: PASS' \
        "GFXTEST: a CD's file and sector read into four planes" 'DOSPRMPT: PASS' 'ALL TESTS DONE'
    never 'mini-VDD .* PNP_NEW_DEVNODE'     # W98RW_VDD_PNP=0 on this disk
    times 2 'GUITEST: PASS'
    times 2 'STRINGS: PASS'                 # text through the chip, then with the older chips' subset
    # the blitter did the work: copies and fills in both DXTEST runs that use it
    times 2+ 'ddraw: Cirrus Logic CL-GD5446 did [1-9][0-9]* copies and [1-9][0-9]* fills'
    report "cirrus-$id" 'DXTEST: (speed|device)|KDRVTEST: (frame|interrupt)|cursorshot'
done

# The Radeon driver (w32/gdi32/radeon.c) on QEMU's ATI card, model rv100
# (a Radeon 7000), with ati.img; its VGA BIOS clears the frame buffer with
# INT 15h AH=87h, which the kernel does for V86 code. 128 MiB of video
# memory, more than GDI32 maps (QEMU 11's default; 8.2's is 16). The
# hardware cursor drawn into the screen (guest_hwcursor), so that
# cursorshot.py sees it in a screenshot, as on the Cirrus card
group video && for m in $(machines pentium3:64); do
    use "$m"
    shot_start "ati-$id"
    boot 90 "$cpu" "$ram" "$log" -vga none -device ati-vga,model=rv100,vgamem_mb=128,guest_hwcursor=true \
        -monitor "unix:$mon,server,nowait" -drive "$snap,file=$b/ati.img"
    rc=$?
    shot_end "ati-$id"
    has 'TESTVXD: display devnode received' 'mini-VDD TESTVXD.VXD PNP_NEW_DEVNODE: CR 0, CF 0' 'DIOCTEST: PASS' \
        'DISPCHK: initial 640x480x32' 'DISPCHK: active 640x480x16' 'DISPCHK: SRCCOPY source 000000ff destination 000000ff' \
        'DISPCHK: restored 640x480x32' 'DISPCHK: PASS' \
        'gdi: accelerator ATI Radeon 7000 (RV100)' 'gdi: hardware cursor at ' 'ACCTEST: 8 bpp: ' 'ACCTEST: 32 bpp: ' \
        'ACCTEST: GDI fills and copies at 16 bpp' 'ACCTEST: PASS' 'ddraw: chip driver for ATI Radeon 7000' \
        'gdi: the installed display driver C:.SYSTEM.w16disp.drv did not start: VBE instead' \
        'D3DTEST: PASS' 'ALL TESTS DONE'
    report "ati-$id" 'ACCTEST: ([^P]|P[^A])|cursorshot'
done

# The installed display driver starts by itself (dispdrv.img, see
# mkimages.sh), and a start that did not finish leaves the next desktop
# and the next boot on VBE. The third boot has a mini-VDD that faults at
# its node, the fourth a driver that faults in Enable: the desktop runs
# on VBE. The later boots need what the earlier ones wrote, so the run
# uses a copy of the disk.
dispdrv_boot() { # NAME BOOT
    local c=$hd@@32256 vxd= checks f
    log=$logs/$1-$2.log
    [[ $2 == 3 ]] && vxd=VDDFAIL.VXD        # installed anew, with a mini-VDD that crashes
    [[ $2 == 4 ]] && vxd=TESTVXD.VXD        # and with a display driver that crashes in Enable
    if [[ -n $vxd ]]; then
        mdel -i "$c" ::/DISPDRV.STS
        for f in TESTVXD.VXD SYSTEM/TESTVXD.VXD; do mcopy -o -i "$c" "$b/$vxd" "::/$f" || ok=0; done
    fi
    if [[ $2 == 4 ]]; then
        mcopy -o -i "$c" "$b/W16CRASH.DRV" ::/SYSTEM/W16DISP.DRV || ok=0
        printf '%s\r\n' '@ECHO OFF' 'W98RW /T' 'W32RUN DISPCHK /I /T' 'IF EXIST C:\DISPDRV.STS W32RUN DISPCHK /I /T' 'DONE' > "$logs/dispdrv.bat"
        mcopy -o -i "$c" "$logs/dispdrv.bat" ::/AUTOEXEC.BAT || ok=0
    fi
    boot 90 "$cpu" "$ram" "$log" -vga std -drive "$ide,file=$hd"
    rc=$?
    [[ $rc -eq 1 ]] || miss "boot $2: qemu exit $rc"
    has 'gdi: VBE [0-9.]* mode ' 'ALL TESTS DONE'
    case $2 in
        1) has 'vmm: mini-VDD testvxd.vxd from ' 'display: installed driver w16disp.drv, mini-VDD testvxd.vxd' \
               'gdi: display driver C:.SYSTEM.w16disp.drv, 640x480x8' 'HALTEST: HAL of the display driver, [0-9]* checks: PASS' \
               'gdi: the last start with C:.SYSTEM.w16disp.drv did not finish: VBE instead'
           checks=2 ;;
        2) has 'display: the last start with w16disp.drv did not finish'
           checks=1 ;;
        3) has 'vmm: the mini-VDD testvxd.vxd failed: page fault' 'display: mini-VDD testvxd.vxd failed: w16disp.drv not started'
           checks=1 ;;
        4) has 'w16: exception c0000005 at ' 'gdi: the installed display driver C:.SYSTEM.w16disp.drv crashed: VBE instead' \
               'gdi: the last start with C:.SYSTEM.w16disp.drv did not finish: VBE instead'
           checks=2 ;;
    esac
    times $checks 'DISPCHK: PASS'
    [[ $2 == 1 ]] || never 'gdi: display driver .*frame buffer'
}
dispdrv=(486:20 pentium,mmx=on:32 pentium3:64)
(( cpu_level == 4 )) && dispdrv=(486:20 pentium3:64)        # two are enough
group video && for m in $(machines "${dispdrv[@]}"); do
    use "$m"
    hd=$logs/dispdrv.img ok=1
    cp --sparse=always "$b/dispdrv.img" "$hd"
    for n in 1 2 3 4; do
        was=$ok ok=1
        dispdrv_boot "dispdrv-$id" $n
        (( ok )) || { echo "    in boot $n:"; indent "$log"; }
        ok=$(( ok && was ))
    done
    rm -f "$hd"
    result "dispdrv-$id" $ok
done

# The WDM layer (docs/WDM.md, wdm.img): TESTWDM.SYS drives QEMU's edu PCI
# device (registers, interrupt, bus-master DMA) through NTKERN.VXD and
# NTOSKRNL.EXE, and WDMTEST.EXE talks to it. edu wants MSI, so the 486
# gets an APIC (it does not use it: the interrupt comes through the PIC).
# A second display card behind a PCI-to-PCI bridge at 00:10.0: its node is
# named by the device/function path, 00 80 00 (configmg.md)
group video && for m in $(machines 486:20 pentium3:64); do
    use "$m"
    log=$logs/wdm-$id.log ok=1
    [[ $cpu == 486 ]] && cpu+=,+apic
    boot 90 "$cpu" "$ram" "$log" -device edu -device pci-bridge,chassis_nr=1,id=br,addr=0x10 \
        -device secondary-vga,bus=br,addr=0 -drive "$snap,file=$b/wdm.img"
    rc=$?
    has 'configmg: PCI.VEN_1234&DEV_1111&SUBSYS_11001AF4&REV_02.008000 (node' \
        'ntk: NTKERN loaded for VxD services' 'NTKTEST: at Device_Init, without NTOSKRNL: passed 0000003f, failed 00000000' \
        'ntk: NTKERN started 1 device(s)' 'TESTWDM: interrupt and DPC: ok' 'TESTWDM: DMA: ok' \
        'WDMTEST: driver checks 1fff passed, 0 failed' 'NTKTEST: through NTOSKRNL and TESTWDM.SYS: passed 0000007f, failed 00000000' \
        'ntkern: TWDEP.SYS unloaded: TWFAIL.SYS did not load' 'ntkern: TWNO.SYS unloaded' \
        'ntoskrnl: TWDEP.SYS DllUnload: 0' 'ntoskrnl: TWNO.SYS stays loaded: it left a timer behind' \
        'TESTWDM: work items of a driver that fails to start: ok' 'ntoskrnl: TWNO.SYS stays loaded: it left a work item behind' \
        'WDMTEST: PASS' 'TESTMP: GARTInit instance 3, bridge 0:0 id 12378086' 'gart: win98rw test GART (TESTMP.PCI) for host bridge 12378086' \
        'TESTMP: map 3 at +2000' 'GARTTEST: the test miniport' 'GARTTEST: PASS' 'TESTMP: free 8, ' \
        'HALTEST: nonlocal heap at e' 'HALTEST: nonlocal video memory, [0-9]* checks: PASS' 'ALL TESTS DONE'
    never 'TESTMP: .*: BAD'
    report "wdm-$id"
done
