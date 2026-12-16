# Sourced by mkimages.sh --test NAME after staging the regular test files.
# Work in its temporary directory so a short run cannot replace test.img.
suite=$1
case $suite in
    kernel)
        run=('V86TEST /T' 'XMSTEST /T' 'EMSTEST /T' 'PICTEST /T')
        expect=('V86TEST: PASS' 'XMSTEST: PASS' 'EMSTEST: PASS' 'PICTEST: PASS') ;;
    dpmi)
        run=('DPMITEST /T' 'DPMITEST /T /B' 'DPMITEST /T /K')
        expect=('DPMITEST: PASS' 'dpmi: bad client memory at c0100ff4 \(to be written') ;;
    kernel32)
        run=('W32RUN W32TEST /T' 'W32RUN CONTEST /T' 'W32RUN DBGTEST /T')
        expect=('W32TEST: PASS' 'CONTEST: PASS' 'DBGTEST: PASS') ;;
    gdi32|user32)
        run=('W32RUN GUITEST /T')
        expect=('GUITEST: a DOS program with DPMI ran in a DOS window' 'GUITEST: PASS')
        if [[ $suite == gdi32 ]]; then
            run+=('W32RUN PENPROBE /T /C')
            expect+=('PENPROBE: PASS')
        fi ;;
    ddraw)
        run=('W32RUN DXTEST /T' 'SET W98RW_VIDEO=640x480x16' 'W32RUN DXTEST /T /W'
             'SET W98RW_VIDEO=' 'SET W98RW_DISPLAY=W16DISP.DRV' 'W32RUN HALTEST /T')
        expect=('DXTEST: PASS' 'DXTEST: windowed 16 bpp: PASS' 'HALTEST: HAL of the display driver, [0-9]+ checks: PASS') ;;
    d3d)
        run=('W32RUN D3DTEST /T' 'W32RUN D3D8TEST /T' 'W32RUN D3D9TEST /T')
        expect=('D3DTEST: PASS' 'D3D8TEST: PASS' 'D3D9TEST: PASS') ;;
    w16)
        run=("${install_drivers[@]}" 'W32RUN W16TEST /T')
        expect=('DRVINST: PASS' 'DRVFIND: PASS' 'W16TEST: PASS') ;;
    sound)
        run=('SET W98RW_SOUND=auto' 'W32RUN SNDTEST /T' 'W32RUN DSTEST /T' 'W32RUN RECTEST /T')
        expect=('SNDTEST: PASS' 'DSTEST: PASS' 'RECTEST: PASS') ;;
    registry)
        run=("${install_drivers[@]}" 'W32RUN REGEDIT /S REGTEST.REG'
             'W32RUN REGEDIT /E REGOUT.REG HKEY_LOCAL_MACHINE\Software\win98rw\Imported'
             'W32RUN REGTEST /T' 'W32RUN REGEDIT /T')
        expect=('DRVINST: PASS' 'DRVFIND: PASS' 'REGTEST: PASS' 'REGEDIT: PASS') ;;
    shell)
        run=("${install_drivers[@]}" 'W32RUN CONTROL /T' 'W32RUN SHELL /T' 'W32RUN APPTEST /T')
        expect=('DRVINST: PASS' 'DRVFIND: PASS' 'CONTROL: PASS' 'SHELL: PASS' 'APPTEST: PASS') ;;
    *) echo "Unknown test suite: $suite" >&2; exit 2 ;;
esac

case $build_cpu in
    486)  cpu=486 ram=20 ;;
    pmmx) cpu=pentium,mmx=on ram=32 ;;
    p2)   cpu=pentium3 ram=64 ;;
esac
disk_dir=$tmp
disk module.img 96 -- "${main_boot[@]}" "${run[@]}" DONE

logs=${LOGS:-$b/logs}
mkdir -p "$logs"
log="$logs/test-$suite.log"
: > "$log"
rc=0
timeout 180 "${QEMU:-qemu-system-i386}" -cpu "$cpu" -m "$ram" -display none -no-reboot \
    -nic none -monitor none -serial none \
    -audiodev none,id=snd -device sb16,audiodev=snd \
    -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
    -drive "file=$tmp/module.img,format=raw,if=ide" -boot c || rc=$?

# isa-debug-exit returns 1 for guest success. DONE alone also prints its
# marker when DOS could not start a program, so check every expected result.
ok=1
for marker in "${expect[@]}" 'ALL TESTS DONE'; do
    if ! grep -Eq "$marker" "$log"; then
        echo "Missing: $marker" >&2
        ok=0
    fi
done
if [[ $suite == dpmi && $(grep -c 'dpmi: bad client memory' "$log") -lt 2 ]]; then
    echo "Missing DPMITEST /B or /K fault" >&2
    ok=0
fi
if ((rc != 1 || !ok)); then
    echo "FAIL $suite (QEMU exit $rc, see $log)" >&2
    tail -n 30 "$log" >&2
    exit 1
fi
echo "PASS $suite ($build_cpu, see $log)"
