#!/usr/bin/env bash
# Boots build/test.img in QEMU for each CPU/RAM profile and checks the log:
# the loader starts the kernel, DOS continues in VM 1 and the DOS tests in
# tests/ pass (each powers QEMU off on failure; DONE.COM on success). The
# machine has a Sound Blaster 16 at 220h, IRQ 5, DMA 1 and 5 for SBTEST and
# SNDTEST and DSTEST; QEMU records what the card plays (logs/*.wav) and
# wavcheck.py looks for their tones in it. An IDE hard disk (build/hd.img,
# C:) is attached for HDTEST, as the laptops have one. scripts/qemu-input.py
# types DITEST's keys and moves its mouse through the QEMU monitor.
# Profiles follow the core laptops: 486 with 20 MiB (Libretto 20CT),
# Pentium MMX with 32 MiB (Libretto 70CT), Pentium III class with 64 MiB.
# QEMU=path picks the emulator binary, LOGS=dir the log folder, REPEAT=n
# boots every profile n times (for rare hangs), PROFILES="486 pentium3"
# limits the profiles; SUMMARY counts the passes.
# CPU=pmmx or CPU=p2 tests those builds (B=dir, scripts/cpu.sh): only on
# the profiles whose CPU can run them, and once more on the CPU just below,
# where the loader must refuse to start (exit code 9).
set -uo pipefail
qemu=${QEMU:-qemu-system-i386}
repeat=${REPEAT:-1}
profiles=${PROFILES:-}
"$qemu" --version | head -1
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$root/scripts/cpu.sh"
logs=${LOGS:-$b/logs}
mkdir -p "$logs"
fail=0
summary=
for p in "486 20" "pentium,mmx=on 32" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="${1%%,*}-${2}m" passed=0
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    for ((run = 1; run <= repeat; run++)); do
        log="$logs/$name.log"; [[ $repeat -gt 1 ]] && log="$logs/$name-$run.log"
        rm -f "${log%.log}.wav"
        start=$(date +%s%N)
        # DITEST's keys and mouse come through the monitor (qemu-input.py)
        mon="$logs/$name.mon"
        rm -f "$log" "$mon"
        python3 "$root/scripts/qemu-input.py" "$log" "$mon" &
        input=$!
        timeout 90 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot \
            -nic none -monitor "unix:$mon,server,nowait" -serial none \
            -audiodev wav,id=snd,path="${log%.log}.wav" -device sb16,audiodev=snd \
            -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
            -drive "file=$b/test.img,format=raw,if=floppy,snapshot=on" \
            -drive "file=$b/hd.img,format=raw,if=ide,snapshot=on" -boot a
        rc=$?
        wait "$input"
        rm -f "$mon"
        ms=$(( ($(date +%s%N) - start) / 1000000 ))
        # isa-debug-exit: status = (code << 1) | 1, so loader code 0 -> 1
        ok=1
        for want in 'RESULT: PASS' 'V86TEST: PASS' 'HDTEST: PASS' 'XMSTEST: PASS' 'PICTEST: PASS' 'DPMITEST: PASS' 'dpmi: bad client memory' 'dpmi: bad client memory at c0100ff4 (to be written' 'VMTEST: PASS' 'DOSWTEST: PASS' 'VXDTEST: PASS' 'SBTEST: PASS' 'W32TEST: PASS' 'CONTEST: PASS' 'CRTTEST: PASS' 'NLSTEST: PASS' 'DRVINST: PASS' 'CONTROL: PASS' 'GUITEST: PASS' 'DOSPRMPT: PASS' 'driver testvxd.vxd (registry)' 'SHELL: PASS' 'REGTEST: PASS' 'APPTEST: PASS' 'COMTEST: PASS' 'REGEDIT: PASS' 'W16TEST: PASS' 'SNDTEST: PASS' 'DSTEST: PASS' 'DITEST: PASS' 'DXTEST: PASS' 'DXTEST: blitters forced by W98RW_DDCPU=pentium: PASS' 'D3DTEST: PASS' 'D3DTEST: pixel loops forced by W98RW_D3DSPAN=generic: PASS' 'AVITEST: PASS' 'registry: SYSTEM.DAT' 'ALL TESTS DONE'; do
            grep -q "$want" "$log" || ok=0
        done
        # the tones SNDTEST played, in QEMU's recording of the card
        wav="${log%.log}.wav"
        python3 "$root/scripts/wavcheck.py" "$wav" 1000:400 500:500 750:400 440:400 440+1500:300 880:300 2000:450 1200:200 >> "$log" 2>&1 || ok=0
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
# The other sound chips QEMU has, with sound.img (SNDTEST and DSTEST
# twice: the second time AC'97 plays only 48 kHz): the WSS codec of the
# OPL3-SA family (cs4231a; its IRQ and DMA are found by playing) and
# AC'97 on an Intel ICH; with an AdLib (OPL2 at 388h) for the FM
# synthesizer's notes, recorded to a file of its own (on the codec's
# audiodev QEMU would mix it in, and the codec's DMA would run ahead after
# its pauses).
for snd in cs4231a AC97; do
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
            -drive "file=$b/sound.img,format=raw,if=floppy,snapshot=on" -boot a 2>/dev/null
        rc=$?
        ok=1
        [[ $(grep -c 'SNDTEST: PASS' "$log") -eq 2 && $(grep -c 'DSTEST: PASS' "$log") -eq 2 ]] || ok=0
        [[ $(grep -c 'SNDTEST: FM notes played' "$log") -eq 2 ]] || ok=0
        [[ $(grep -c 'SNDTEST: MIDI stream and MCI sequencer played' "$log") -eq 2 ]] || ok=0
        grep -q 'ALL TESTS DONE' "$log" || ok=0
        grep -q 'mm: no memory from 00f00000 to 16 MiB' "$log" || ok=0    # W98RW /H
        python3 "$root/scripts/wavcheck.py" "$wav" 1000:800 500:1000 750:800 440:800 440+1500:600 880:600 2000:900 1200:400 >> "$log" 2>&1 || ok=0
        python3 "$root/scripts/wavcheck.py" "${wav%.wav}-fm.wav" 1047:800 660:500 740:500 784:700 880:700 1320:1000 >> "$log" 2>&1 || ok=0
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
# The PC speaker alone, without a sound chip (sound.img): WINMM picks its
# speaker driver, the wave checks play by pulse width from the kernel's
# IRQ 0 (kernel/pcspk.c) and SNDTEST adds its speaker checks. QEMU's pcspk
# plays only square waves, so it records Beep and the MIDI notes; on the
# Pentium III the samples come back from QEMU's trace of the PIT's ports
# (scripts/pcspk2wav.py), filtered as they come (the whole trace is
# hundreds of MB). The trace slows QEMU so much on the 486 that it drops
# a fifth of the ticks and the streaming checks run short: not there.
for p in "486 20" "pentium3 64"; do
    set -- $p
    cpu=$1 ram=$2 name="pcspk-${1%%,*}-${2}m"
    [[ -n $profiles && " $profiles " != *" ${1%%,*} "* ]] && continue
    (( $(qemu_level "$cpu") < cpu_level )) && continue
    log="$logs/$name.log" wav="$logs/$name.wav" pit="$logs/$name-pit.trace" fifo="$logs/$name.fifo"
    rm -f "$wav" "$pit" "$fifo"
    trace=()
    if [[ $cpu == pentium3 ]]; then
        mkfifo "$fifo"
        grep -a "name 'pit'" < "$fifo" | grep -a 'addr 0x4[23] ' > "$pit" &
        filter=$!
        trace=(-trace enable=memory_region_ops_write -D "$fifo")
    fi
    timeout 150 "$qemu" -cpu "$cpu" -m "$ram" -display none -no-reboot \
        -nic none -monitor none -serial none \
        -audiodev wav,id=spk,path="$wav" -machine pcspk-audiodev=spk "${trace[@]}" \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/sound.img,format=raw,if=floppy,snapshot=on" -boot a 2>/dev/null
    rc=$?
    if [[ ${#trace[@]} -gt 0 ]]; then
        wait "$filter"
        rm -f "$fifo"
    fi
    ok=1
    for want in 'SNDTEST: PASS' 'DSTEST: PASS' 'SNDTEST: speaker notes played' 'SNDTEST: MIDI stream and MCI sequencer played'; do
        [[ $(grep -c "$want" "$log") -eq 2 ]] || ok=0
    done
    grep -q 'ALL TESTS DONE' "$log" || ok=0
    if [[ ${#trace[@]} -gt 0 ]]; then
        python3 "$root/scripts/pcspk2wav.py" "$pit" "${wav%.wav}-pwm.wav" >> "$log" 2>&1 || ok=0
        python3 "$root/scripts/wavcheck.py" "${wav%.wav}-pwm.wav" 1000:800 500:1000 750:800 440:800 440+1500:600 880:600 2000:900 1200:400 >> "$log" 2>&1 || ok=0
    fi
    python3 "$root/scripts/wavcheck.py" "$wav" 1500:400 440:1000 1047:500 784:500 880:500 1320:600 >> "$log" 2>&1 || ok=0
    rm -f "$pit"
    if [[ $rc -eq 1 && $ok -eq 1 ]]; then
        echo "PASS $name"
        summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc)"; fail=1
        summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
done
# A build for a newer CPU on the CPU just below it: the loader must say so
# and stop (exit code 9) before the kernel runs
older=
(( cpu_level == 5 )) && older="486 20"
(( cpu_level == 6 )) && older="pentium,mmx=on 32"
if [[ -n $older ]]; then
    set -- $older
    name="refuse-${1%%,*}-${2}m" log="$logs/refuse-${1%%,*}-${2}m.log"
    timeout 60 "$qemu" -cpu "$1" -m "$2" -display none -no-reboot \
        -nic none -monitor none -serial none \
        -debugcon "file:$log" -device isa-debug-exit,iobase=0xf4,iosize=0x01 \
        -drive "file=$b/test.img,format=raw,if=floppy,snapshot=on" -boot a
    rc=$?
    if [[ $rc -eq 19 ]] && grep -q 'This build of win98rw needs' "$log" && ! grep -q 'Kernel: starting' "$log"; then
        echo "PASS $name: the loader refuses the ${1%%,*}"; summary+="$name 1/1  "
    else
        echo "FAIL $name (qemu exit $rc, want 19 = loader exit code 9)"; fail=1; summary+="$name 0/1  "
        sed 's/^/    /' "$log"
    fi
fi
echo "SUMMARY: $summary"
exit $fail
