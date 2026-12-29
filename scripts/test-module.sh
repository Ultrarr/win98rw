# Sourced by mkimages.sh --test NAME FILE... in an empty staging directory.
suite=$1
shift
for file in "$@"; do
    case $file in
        drivers/*)
            dst="DRIVERS/${file#drivers/}"
            mkdir -p "$set/${dst%/*}"
            cp "$b/$file" "$set/$dst" ;;
        *) cp "$b/$file" "$set/" ;;
    esac
done
case $suite in
    kernel|dpmi) ;;
    *) stage_windows ;;
esac
case $suite in
    registry|w16|shell)
        stage_pack
        cp "$root/tests/drivers/TESTDRV.INF" "$set/" ;;
esac

# Reuse the integration runner for its WAV checks, native driver checks,
# serial peers and restart tests. Keep the full images and logs separate.
disk_dir=$tmp
logs=${LOGS:-$b/logs}
mkdir -p "$logs"
case $suite in
    sound-native|sound-ac97|serial)
        fdconfig='FILES=40'
        case $suite in
            sound-native) stage_native; disk native.img -- "${native_boot[@]}" ;;
            sound-ac97) disk sound.img -- "${sound_boot[@]}" ;;
            serial)
                disk serial.img -- "${serial_boot[@]}"
                cp "$b/SERTEST.EXE" "$tmp/" ;;  # also sent by W98SYNC
        esac
        B="$tmp" LOGS="$logs/test-$suite" TEST_GROUPS="$suite" bash "$root/scripts/test-qemu.sh"
        exit 0 ;;
esac

case $suite in
    kernel)
        run=('V86TEST /T' 'XMSTEST /T' 'EMSTEST /T' 'PICTEST /T')
        expect=('V86TEST: PASS' 'XMSTEST: PASS' 'EMSTEST: PASS' 'PICTEST: PASS') ;;
    vxd)
        main_boot=("${vxd_boot[@]}")
        # DPMITEST's check 29 needs TESTVXD.VXD, which starts only on a full disk
        run=('VMTEST /T' 'VXDTEST /T' 'SVCTEST' 'DEVTEST' 'DPMITEST /T')
        expect=('VMTEST: PASS' 'VXDTEST: PASS' 'SVCTEST: PASS' 'DEVTEST: PASS' 'DPMITEST: PASS'
                'DPMITEST: a VxD hears when an interrupt of 0300h returns') ;;
    dpmi)
        run=('DPMITEST /T' 'DPMITEST /T /B' 'DPMITEST /T /K' 'DPMITEST /T /R')
        expect=('DPMITEST: PASS' 'DPMITEST: a watchpoint (0B00h) triggered on a write' 'dpmi: bad client memory at c0100ff4 (to be written'
                'dpmi: client general protection at ffff:00001234') ;;
    kernel32)
        run=('W32RUN W32TEST /T' 'W32RUN CONTEST /T' 'W32RUN DBGTEST /T')
        expect=('W32TEST: PASS' 'CONTEST: PASS' 'DBGTEST: PASS') ;;
    dosloop)
        run=('W32RUN DOSCYCLE')
        expect=('DOSCYCLE: PASS') ;;
    exit)
        run=('W32RUN EXITPROB /T' 'W32RUN STKPROBE /T' 'W32RUN GDIEND /T' 'W32RUN GDIEND /T /B')
        expect=('EXITPROB: PASS' 'STKPROBE: PASS' 'GDIEND: PASS' 'GDIEND: bitmap limit: PASS') ;;
    apis)
        run=('W32RUN APIPROBE /T /C')
        expect=('APIPROBE: PASS') ;;
    dlls)
        run=('W32RUN DLLPROB /T')
        expect=('DLLPROB: PASS') ;;
    start)
        run=('W32RUN STRTPROB /T' 'W32RUN CONDOS /T')
        expect=('STRTPROB: PASS' 'CONDOS: PASS') ;;
    user32-edit)
        run=('W32RUN GUITEST /T /C:edit')
        expect=('GUITEST: EDIT: PASS') ;;
    gdi32|user32)
        run=('W32RUN GUITEST /T')
        expect=('GUITEST: a DOS program with DPMI ran in a DOS window' 'GUITEST: PASS')
        if [[ $suite == gdi32 ]]; then
            run+=('W32RUN PENPROBE /T /C' 'W32RUN CLRPROBE /T /C' 'W32RUN HATCHPRB /T /C' 'W32RUN MSIMGPRB /T /C' 'W32RUN PATHPRB /T /C' 'W32RUN FONTPRB /T /C' 'W32RUN ROTPRB /T /C' 'W32RUN STRINGS /T')
            expect+=('PENPROBE: PASS' 'CLRPROBE: PASS' 'HATCHPRB: PASS' 'MSIMGPRB: PASS' 'PATHPRB: PASS' 'FONTPRB: PASS' 'ROTPRB: PASS' 'STRINGS: PASS')
        fi ;;
    ddraw)
        run=('W32RUN DXTEST /T' 'SET W98RW_VIDEO=640x480x16' 'W32RUN DXTEST /T /W'
             'SET W98RW_VIDEO=' 'SET W98RW_FPS=3' 'W32RUN DXTEST /T /F' 'SET W98RW_FPS='
             'SET W98RW_DISPLAY=W16DISP.DRV' 'W32RUN HALTEST /T')
        expect=('DXTEST: PASS' 'DXTEST: windowed 16 bpp: PASS' 'DXTEST: frame counter: PASS' 'HALTEST: HAL of the display driver, [0-9]* checks: PASS') ;;
    ddraw-hal)
        # main_boot loads TESTVXD, which reserves a VGA bank after the screen.
        run=('SET W98RW_DISPLAY=W16DISP.DRV' 'W32RUN HALTEST /T' 'W32RUN HALTEST /V'
             'SET W98RW_DISPLAY=W16BANK.DRV' 'W32RUN HALTEST /T /B /A'
             'SET W98RW_DISPLAY=W16RECT.DRV' 'W32RUN HALTEST /T' 'W32RUN HALTEST /T /2'
             'SET W98RW_DDHAL=0' 'W32RUN HALTEST /T' 'SET W98RW_DDHAL='
             'SET W98RW_DISPLAY=W16HIGH.DRV' 'W32RUN HALTEST /T /G')
        expect=('HALTEST: offscreen video memory, [0-9]* checks: PASS' 'HALTEST: rectangular heap: PASS' 'HALTEST: surfaces side by side: PASS'
                'HALTEST: banked display driver, [0-9]* checks: PASS' 'HALTEST: heap from 60000 after VDD_DRIVER_REGISTER: PASS'
                'HALTEST: DirectDraw desktop return: PASS' 'HALTEST: from a second program: PASS' 'HALTEST: primary gamma, [0-9]* checks: PASS'
                'HALTEST: driver planar YUV: PASS' 'HALTEST: no HAL of the display driver, [0-9]* checks: PASS') ;;
    d3d)
        # W16H555 lists a 5-6-5 mode and shows 5-5-5, as CIRRUSMM.DRV on the GD5429
        "$b/host/drvinst" /Q /D "$set" "$root/tests/drivers/H555TEST.INF" 'ROOT\W98RW0004'
        run=('W32RUN D3DTEST /T' 'W32RUN D3D8TEST /T' 'W32RUN D3D9TEST /T' 'W32RUN RMTEST /T' 'SET W98RW_DISPLAY=W16H555.DRV'
             'W32RUN D3DTEST /T' 'W32RUN D3D8TEST /T' 'W32RUN D3D9TEST /T')
        expect=('D3DTEST: PASS' 'D3D8TEST: PASS' 'D3D9TEST: PASS' 'RMTEST: PASS' 'D3D8TEST: full screen, 32 bits: [1-9]' 'D3D9TEST: full screen, 32 bits: [1-9]'
                'D3D8TEST: full screen, 32 bits: 0 modes' 'D3D9TEST: full screen, 32 bits: 0 modes') ;;
    opengl)
        run=('W32RUN GLTEST /T /N' 'W32RUN GLSOFT /T' 'SET W98RW_DISPLAY=W16DISP.DRV' 'W32RUN GLTEST /T')
        expect=('GLTEST: a display driver without OpenGL: PASS' 'GLTEST: [0-9]* checks: PASS' 'GLSOFT: [0-9]* checks: PASS') ;;
    input)
        run=('W32RUN DITEST /T')
        expect=('DITEST: PASS') ;;
    w16)
        run=("${install_drivers[@]}" 'W32RUN W16TEST /T')
        expect=('DRVINST: PASS' 'DRVFIND: PASS' 'W16TEST: PASS') ;;
    sound)
        run=('SET W98RW_SOUND=auto' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'W32RUN RECTEST /T' 'W32RUN SNDGAP /T')
        expect=('SNDTEST: device Sound Blaster 16' 'SNDTEST: PASS' 'DSTEST: PASS' 'RECTEST: PASS' 'SNDGAP: PASS') ;;
    registry)
        cp "$root/tests/registry/REGTEST.REG" "$set/"
        run=("${install_drivers[@]}" 'W32RUN REGEDIT /S REGTEST.REG'
             'W32RUN REGEDIT /E REGOUT.REG HKEY_LOCAL_MACHINE\Software\win98rw\Imported'
             'W32RUN REGTEST /T' 'W32RUN REGEDIT /T')
        expect=('DRVINST: PASS' 'DRVFIND: PASS' 'REGTEST: PASS' 'REGEDIT: PASS') ;;
    shell)
        cp "$root/apps/fm/FM.INI" "$set/"
        run=("${install_drivers[@]}" 'W32RUN CONTROL /T' 'W32RUN SHELL /T' 'W32RUN APPTEST /T')
        expect=('DRVINST: PASS' 'DRVFIND: PASS' 'CONTROL: PASS' 'SHELL: PASS' 'APPTEST: PASS') ;;
    *) echo "Unknown test suite: $suite" >&2; exit 2 ;;
esac

case $build_cpu in
    486)  cpu=486 ram=20 ;;
    pmmx) cpu=pentium,mmx=on ram=32 ;;
    p2)   cpu=pentium3 ram=64 ;;
esac
# the smallest machine the system supports: a plain 486 with 8 MiB
[[ $suite == dosloop && $build_cpu == 486 ]] && ram=8
disk module.img 32 -- "${main_boot[@]}" "${run[@]}" DONE

source "$root/scripts/guest.sh"
log="$logs/test-$suite.log" ok=1
: > "$log"
rc=0
# DITEST's keys and mouse and SHELL /T's Ctrl+Esc come through the monitor (qemu-input.py)
mon="$tmp/qemu.mon"
python3 "$root/scripts/qemu-input.py" "$log" "$mon" &
input=$!
sb16=(-audiodev none,id=snd -device sb16,audiodev=snd)
boot 180 "$cpu" "$ram" "$log" -monitor "unix:$mon,server,nowait" "${sb16[@]}" -drive "$ide,file=$tmp/module.img" || rc=$?
wait "$input"

# isa-debug-exit returns 1 for guest success. DONE alone also prints its
# marker when DOS could not start a program, so check every expected result.
{
    has "${expect[@]}" 'ALL TESTS DONE'
    never '^[A-Z0-9]*: FAIL'
    case $suite in
        dpmi) times 2+ 'dpmi: bad client memory' ;;                 # DPMITEST /B and /K
        w16) times 2 '^w16: W16FAIL: LibMain failed' ;;             # W16FAIL.DLL twice
        ddraw-hal)
            times 3 'HALTEST: HAL of the display driver, [0-9]* checks: PASS'       # /T on W16DISP, W16RECT, and /T /2
            times 3 'HALTEST: bitmaps in video memory: 42 scenes' ;;                # W16RECT's have a pitch of their own
    esac
} >&2
if ((rc != 1 || !ok)); then
    echo "FAIL $suite (QEMU exit $rc, see $log)" >&2
    tail -n 30 "$log" >&2
    exit 1
fi
echo "PASS $suite ($build_cpu, see $log)"
# the free memory after each close goes to the CI log (COORDINATION.md item 3)
[[ $suite == dosloop ]] && grep -a 'DOSCYCLE: ' "$log" | tr -d '\r'

if [[ $suite == shell ]]; then
    # H06 needs the same SYSTEM.DAT across boots. Start from the untouched
    # staging tree and leave BLASTER unset so the registry supplies resources.
    # Keep the source out of VXDLDR's search path so only the installed
    # copy in SYSTEM can satisfy the new binding.
    mkdir "$set/UPDATE"
    mv "$set/SBUPDATE.VXD" "$set/UPDATE/"
    cp "$root/tests/drivers/SBUPDATE.INF" "$set/UPDATE/"
    for n in 1 2; do
        printf '%s\r\n' REGEDIT4 '' '[HKEY_LOCAL_MACHINE\System\CurrentControlSet\Control\IDConfigDB]' \
            "\"CurrentConfig\"=dword:0000000$n" > "$set/PROF$n.REG"
    done
    disk devices.img 32 -- '@ECHO OFF'
    for step in 1 2 3 4 5; do
        # TESTVXD is static. On later boots VXDLDR must find the replacement
        # through the registry, without an explicit driver on the command line.
        boot='W98RW /T'
        if [[ $step == 1 ]]; then boot+=' TESTVXD.VXD'; fi
        run=('@ECHO OFF' "$boot" "W32RUN CONTROL /T:H$step")
        case $step in
            2) run+=('W32RUN REGEDIT /S PROF2.REG') ;;
            4) run+=('W32RUN REGEDIT /S PROF1.REG') ;;
        esac
        printf '%s\r\n' "${run[@]}" DONE > "$tmp/AUTOEXEC.BAT"
        mcopy -o -i "$tmp/devices.img@@32256" "$tmp/AUTOEXEC.BAT" ::/
        log="$logs/test-shell-h06-$step.log"
        rc=0
        boot 90 "$cpu" "$ram" "$log" "${sb16[@]}" -drive "$ide,file=$tmp/devices.img" || rc=$?
        case $step in
            1) marker='started by testvxd.vxd: CR 0' ;;
            4) marker='disabled in the device manager, sbupdate.vxd not started' ;;
            *) marker='started by sbupdate.vxd: CR 0' ;;
        esac
        if ((rc != 1)) || ! grep -Fq "$marker" "$log" || ! grep -q '^CONTROL: PASS' "$log" ||
            ! grep -q 'ALL TESTS DONE' "$log" || grep -q '^CONTROL: FAIL' "$log"; then
            echo "FAIL H06 boot $step (QEMU exit $rc, see $log)" >&2
            tail -n 30 "$log" >&2
            exit 1
        fi
        echo "PASS H06 boot $step ($build_cpu, see $log)"
    done
fi
