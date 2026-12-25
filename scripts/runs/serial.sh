# Part of "main", and the group "serial" (scripts/test-qemu.sh): serial.img.

# The kernel's serial port (docs/SERIAL.md): QEMU's 16550 at COM1, its far
# end scripts/serpeer.py on a socket chardev (QEMU starts once the peer is
# connected, so nothing of the boot is lost). The kernel log and SERTEST's
# line must come out of it, the echo of 32 KiB come back through the
# interrupt-driven receive ring; then the peer drives the test agent
# W98AGENT (scripts/w98link.py "test": files both ways, programs and exit
# codes, keys and mouse, a screenshot, the log); SERDOS then drives the port
# from DOS (the kernel gives it up) and its line must come out too.
serial_run() { # NAME
    local base=${logs:?}/$1 peer
    local sock=$base.sock ser=$base-com1.txt agent=$base-agent
    log=$base.log ok=1
    rm -f "$log" "$sock" "$ser" "$agent".txt "$agent"-raw.txt "$agent".bmp
    python3 "$root/scripts/serpeer.py" "$sock" "$ser" "$agent" > "$agent.txt" 2>&1 & peer=$!
    boot 150 "$cpu" "$ram" "$log" -chardev "socket,id=com1,path=$sock,server=on,wait=on" -serial chardev:com1 \
        -drive "$snap,file=$b/serial.img"
    rc=$?
    wait "$peer"
    rm -f "$sock"
    has 'com: COM1 at 3f8, 115200 baud, 16550 FIFO' 'SERTEST: echo of 32768 bytes' 'SERTEST: PASS' \
        'W98AGENT: on the serial port' 'SERTEST: keys and mouse from the agent: PASS' 'W98AGENT: quit' \
        'SERDOS: PASS' 'com: VM 1 uses COM1' 'SERTEST: the port is the DOS program' 'ALL TESTS DONE'
    log=$ser has 'com: COM1 at 3f8' 'v86: entering VM 1' 'SERTEST: out of COM1' 'SERDOS: straight out of COM1'
    log=$agent.txt has 'w98link: PASS'
    report "$1" '^(com): |SERTEST: |SERDOS: |W98AGENT: '
    indent "$agent.txt"
    if [[ $rc -ne 1 || $ok -ne 1 ]]; then
        # the start (the boot log) and the end (the echo's pattern, then SERDOS's line)
        echo "    --- COM1, $(stat -c %s "$ser" 2>/dev/null || echo 0) bytes, the start:"
        head -c 4096 "$ser" | strings -n 6 | head -40 | indent
        echo "    --- COM1, the end:"; strings -n 6 "$ser" | tail -12 | indent
    fi
}
# Restarts the kernel decides on (docs/SERIAL.md, "Restarts"): a copy of
# serial.img whose AUTOEXEC starts SERTEST /W (the watchdog armed and left
# alone), /P (a test panic with W98RW_PANICREBOOT=1) or /B (three breaks
# from scripts/serbreak.py on a telnet chardev). Each must reset the
# machine (QEMU -no-reboot then exits with 0) with its reason in the log and
# out of COM1, from which SERTEST has taken the log as the agent does.
restart_run() { # NAME MODE PATTERN
    local base=${logs:?}/$1 set= peer=
    local img=$base.img sock=$base.sock bat=$base.bat com1=$base-com1.txt
    local ser=(-serial "file:$com1")
    log=$base.log ok=1
    rm -f "$log" "$sock" "$com1"
    cp "$b/serial.img" "$img"
    [[ $2 == P ]] && set=$'SET W98RW_PANICREBOOT=1\r\n'
    printf '@ECHO OFF\r\n%sW98RW /T\r\nW32RUN SERTEST /T /%s\r\nDONE\r\n' "$set" "$2" > "$bat"
    mcopy -o -i "$img@@32256" "$bat" ::/AUTOEXEC.BAT
    if [[ $2 == B ]]; then
        python3 "$root/scripts/serbreak.py" "$sock" "$log" "$com1" & peer=$!
        ser=(-chardev "socket,id=com1,path=$sock,server=on,wait=on,telnet=on" -serial chardev:com1)
    fi
    boot 90 "$cpu" "$ram" "$log" "${ser[@]}" -drive "$ide,file=$img"
    rc=$?
    [[ -n $peer ]] && wait "$peer"
    rm -f "$img" "$sock" "$bat"
    has "$3"
    never 'SERTEST: FAIL'
    [[ $2 != B ]] || times 3 'com: a break on the line'
    log=$com1 has "$3"
    # 0 is the reset, 1 would be DONE.COM
    case $rc in 0) rc=1 ;; 1) miss 'no reset' ;; esac
    report "$1" '^(restart|com|console): |SERTEST: |PANIC'
}
# The disk updated over the cable before the kernel starts (W98SYNC,
# docs/W98LINK.md): a copy of serial.img whose AUTOEXEC runs W98SYNC, then
# W98RW and C:\SYNCED.BAT, which only the sync brings (with DONE in it).
# scripts/w98link.py "sync" sends a folder of three files; the second
# start (the same disk) must find nothing to send.
sync_run() { # NAME
    local base=${logs:?}/$1 round peer dir
    local img=$base.img sock=$base.sock host=$base-host.txt one=$base-one.log
    log=$base.log ok=1
    dir=$(mktemp -d "$base.XXXXXX") || exit 1
    rm -f "$log" "$sock" "$host"
    cp "$b/serial.img" "$img"
    printf '@ECHO OFF\r\nW98SYNC /W:20000\r\nW98RW /T\r\nIF EXIST C:\\SYNCED.BAT CALL C:\\SYNCED.BAT\r\n' > "$dir/boot.bat"
    mcopy -o -i "$img@@32256" "$dir/boot.bat" ::/AUTOEXEC.BAT
    mkdir -p "$dir/src/TESTS"
    printf '@ECHO OFF\r\nW32RUN SERTEST /T\r\nDONE\r\n' > "$dir/src/SYNCED.BAT"
    head -c 20000 /dev/urandom > "$dir/src/TESTS/RANDOM.BIN"
    cp "$b/SERTEST.EXE" "$dir/src/"
    # to be replaced: a read-only file, next to what an earlier sync left
    # when its transfer broke off and when the power failed
    echo old > "$dir/old"
    mmd -i "$img@@32256" ::/TESTS
    for round in RANDOM.BIN W98LINK.TMP W98LINK.000; do mcopy -i "$img@@32256" "$dir/old" "::/TESTS/$round"; done
    mattrib +r -i "$img@@32256" ::/TESTS/RANDOM.BIN
    for round in 1 2; do
        python3 "$root/scripts/w98link.py" "unix:$sock" sync "$dir/src" --wait 60 >> "$host" 2>&1 & peer=$!
        boot 120 "$cpu" "$ram" "$one" -chardev "socket,id=com1,path=$sock,server=on,wait=on" -serial chardev:com1 \
            -drive "$ide,file=$img"
        rc=$?
        wait "$peer"
        cat "$one" >> "$log"
        rm -f "$sock" "$one"
        [[ $rc -eq 1 ]] || miss "start $round: qemu exit $rc"
    done
    log=$host has 'sync done: 3 of 3 files sent' 'sync done: 0 of 3 files sent'
    mtype -i "$img@@32256" ::/TESTS/RANDOM.BIN | cmp - "$dir/src/TESTS/RANDOM.BIN" || miss 'C:\TESTS\RANDOM.BIN differs'
    # W98LINK.000 may be the last copy of a file and stays
    [[ $(mdir -b -i "$img@@32256" ::/TESTS | tr -d '\r' | sort | xargs) == '::/TESTS/RANDOM.BIN ::/TESTS/W98LINK.000' ]] ||
        miss 'C:\TESTS has more files'
    rm -rf "$img" "$dir"
    report "$1"
    indent "$host"
}
if group main || group serial; then
    for m in $(machines 486:20 pentium3:64); do use "$m"; serial_run "serial-$id"; done
    for m in $(machines pentium3:64); do
        use "$m"
        restart_run "restart-watchdog-$cpu" W 'restart: the watchdog was not called for 2 s'
        restart_run "restart-panic-$cpu" P 'PANIC: test panic'
        restart_run "restart-break-$cpu" B 'restart: three breaks on the serial line'
        sync_run "sync-$cpu"
    done
fi
