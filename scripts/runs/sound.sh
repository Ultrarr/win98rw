# Group "sound" (scripts/test-qemu.sh): the sound chips QEMU has besides the
# main run's Sound Blaster, the PC speaker, native and WDM drivers, recording.

# sound.img runs SNDTEST, DSTEST and RECTEST twice (the second time AC'97
# plays only 48 kHz), SNDGAP and DMTEST once, DMTEST's synthesizer's notes on the codec,
# its FM notes on the AdLib: the WSS codec of the OPL3-SA family (cs4231a;
# its IRQ and DMA are found by playing) and AC'97 on an Intel ICH; with an
# AdLib (OPL2 at 388h) for the FM synthesizer's notes, recorded to a file of
# its own (on the codec's audiodev QEMU would mix it in, and the codec's DMA
# would run ahead after its pauses).
cards=()
if group sound; then cards=(cs4231a AC97); elif group sound-ac97; then cards=(AC97); fi
for snd in "${cards[@]}"; do
    for m in $(machines 486:20 pentium3:64); do
        use "$m"
        name=${snd,,}-$id log=$logs/${snd,,}-$id.log wav=$logs/${snd,,}-$id.wav ok=1
        rm -f "$wav" "${wav%.wav}-fm.wav"
        boot 90 "$cpu" "$ram" "$log" -audiodev "wav,id=snd,path=$wav" -device "$snd,audiodev=snd" \
            -audiodev "wav,id=fm,path=${wav%.wav}-fm.wav" -device adlib,audiodev=fm -drive "$snap,file=$b/sound.img"
        rc=$?
        for t in 'SNDTEST: PASS' 'DSTEST: PASS' 'RECTEST: PASS' 'SNDTEST: FM notes played' \
            'SNDTEST: MIDI stream and MCI sequencer played'; do times 2 "$t"; done
        [[ $snd == AC97 ]] && has "SNDTEST: device Intel 82801AA AC'97"
        # no BLASTER here: the Sound Blaster node comes from the Resources
        # DRVINST wrote from TESTDRV.INF's LogConfig (configmg.md); W98RW /H
        # leaves the memory below 16 MiB out
        has 'configmg: ROOT.\*PNPB003.0000: I/O 220, IRQ 5, DMA 1 (registry)' 'DMTEST: reverb: PASS' 'DMTEST: DMSG band changes: PASS' 'DMTEST: style patterns: PASS' 'DMTEST: motifs and commands: PASS' 'DMTEST: chord maps and composer: PASS' 'DMTEST: wave track: PASS' 'DMTEST: PASS' 'DMTEST: FM notes played' \
            'mm: no memory from 00f00000 to 16 MiB' 'SNDGAP: PASS' 'ALL TESTS DONE'
        tones "$wav" 1000:800 500:1000 750:800 440:800 440+1500:600 880:600 2000:900 1200:400 587:450 1837:900 3090:350 1333:270 1600:500 1400:800
        tones "${wav%.wav}-fm.wav" 1047:800 660:500 740:500 784:700 880:700 1320:1000 587:450
        report "$name"
    done
done

# WINMM's backend for native 16-bit Windows 98 sound drivers with the
# hand-made W16SND.DRV (native.img): no chip, the driver plays by the
# clock; SNDTEST and DSTEST through wodMessage
{ group sound || group sound-native; } && for m in $(machines 486:20 pentium3:64); do
    use "$m"
    log=$logs/native-$id.log ok=1
    boot 90 "$cpu" "$ram" "$log" -drive "$snap,file=$b/native.img"
    rc=$?
    has 'winmm: W16SND test wave (native)' 'SNDTEST: device W16SND test wave' 'SNDTEST: native MIDI device and mixer' \
        'SNDTEST: PASS' 'MIDITEST: PASS' 'DSTEST: PASS' 'SNDGAP: PASS' 'SNDTEST: MIDI-only card: PASS' \
        'DSHWTEST: memory of the driver.s: PASS' 'DSHWTEST: PASS' 'ALL TESTS DONE'
    report "native-$id"
done

# The PC speaker alone, without a sound chip (sound.img): WINMM picks its
# speaker driver, the wave checks play by pulse width from the kernel's
# IRQ 0 (kernel/pcspk.c) and SNDTEST adds its speaker checks. QEMU's pcspk
# plays only square waves, so it records Beep and the MIDI notes; the
# samples come back from the counts the kernel wrote to channel 2, which
# sound.img's W98RW_PCSPKTAP puts in the log (scripts/pcspk2wav.py): the
# first 0.64 s of each sound. Every sample is an interrupt here, 18643
# a second. At the host's speed QEMU merges those that it is late for, so
# on a busy host the sound falls behind the clock, which follows the RTC,
# and DSTEST's checks of the two fail. Under -icount the timer keeps step
# with the instructions, and only what the kernel holds up is lost.
group sound && for m in $(machines 486:20 pentium3:64); do
    use "$m"
    tap=$logs/pcspk-$id.tap log=$logs/pcspk-$id.log wav=$logs/pcspk-$id.wav ok=1
    rm -f "$wav" "${wav%.wav}-pwm.wav"
    boot 240 "$cpu" "$ram" "$tap" -icount shift=5 -rtc base=2026-01-15T12:00:00,clock=vm -audiodev "wav,id=spk,path=$wav" -machine pcspk-audiodev=spk -drive "$snap,file=$b/sound.img"
    rc=$?
    # the counts would hide the rest of the log
    grep -av 'pcspk tap: [0-9a-f]*$' "$tap" > "$log"
    for t in 'SNDTEST: PASS' 'DSTEST: PASS' 'RECTEST: PASS' 'SNDTEST: speaker notes played' \
        'SNDTEST: MIDI stream and MCI sequencer played'; do times 2 "$t"; done
    has 'SNDGAP: PASS' 'ALL TESTS DONE' 'pcspk: silence, the carrier rests'
    python3 "$root/scripts/pcspk2wav.py" "$tap" "${wav%.wav}-pwm.wav" >> "$log" 2>&1 || miss 'pcspk2wav failed'
    rm -f "$tap"
    tones "${wav%.wav}-pwm.wav" 1000:500 500:500 750:500 440:500 1250:200
    tones "$wav" 1500:400 440:1000 1047:500 784:500 880:500 1320:600
    report "pcspk-$id"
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
group sound && for m in $(machines 486:20 pentium3:64); do
    use "$m"
    log=$logs/wdmsnd-$id.log wav=$logs/wdmsnd-$id.wav ok=1
    rm -f "$wav" "${wav%.wav}-fm.wav"
    boot 90 "$cpu" "$ram" "$log" -audiodev "wav,id=snd,path=$wav" -device AC97,audiodev=snd \
        -audiodev "wav,id=fm,path=${wav%.wav}-fm.wav" -device adlib,audiodev=fm -drive "$snap,file=$b/wdmsnd.img"
    rc=$?
    # SNDTEST's wave volume 8000h/4000h reaches the codec through the topology's nodes
    has 'ntk: NTKERN started 1 device(s)' 'KSTEST: PASS' 'AC97WDM: DirectMusic loop: 0' 'DMKSTEST: PASS' \
        'AC97WDM: WavePci loop: 0' 'PciLoop: stopped: .* 0 breaks' 'KSPOS: PASS' 'winmm: WDM Audio (wdm)' 'SNDTEST: PASS' \
        'winmm: WDM topology .*: volume nodes 7 0 -1 2 4, mute nodes 8 1 -1 3 5' 'AC97WDM: codec 18 = 1319' \
        'PORTCLS: FM synthesizer at 388' 'winmm: WDM MIDI .*FMSynth, pin 0, technology 4, 18 notes, volume node 1' \
        'SNDTEST: FM notes played' 'SNDTEST: MIDI stream and MCI sequencer played' 'DSTEST: PASS' 'SNDGAP: PASS' 'ALL TESTS DONE'
    tones "$wav" 1000:1200 500:800 750:400 440:400 440+1500:300 880:300 2000:450 1200:150 1400:400
    tones "${wav%.wav}-fm.wav" 1047:450 660:360 740:360 784:350 880:350 1320:450
    report "wdmsnd-$id"
done

# Recording (rec.img, RECTEST /R): AC'97 records QEMU's ALSA input, a
# 1000 Hz tone read from a file through ALSA's file plugin (an .asoundrc
# in HOME). Both directions are paced by QEMU's timer (with polling, the
# output to ALSA's null device would drive the input too fast), and ALSA
# converts the rate (QEMU's own converter breaks the tone every 128
# samples). Without ALSA in this QEMU the run is skipped. wdmrec.img
# records the same way through AC97WDM.SYS and WINMM's WDM backend.
record() { # NAME IMAGE PASSES
    log=$logs/$1.log ok=1
    HOME=$home boot 120 pentium3 64 "$log" -device AC97,audiodev=snd -drive "$snap,file=$b/$2" \
        -audiodev alsa,id=snd,in.dev=w98in,out.dev=null,in.try-poll=off,out.try-poll=off,in.buffer-length=40000,timer-period=40000,in.fixed-settings=off \
        2>/dev/null
    rc=$?
    times "$3" 'RECTEST: PASS'
    times "$3" 'RECTEST: full duplex played and recorded'
    has 'ALL TESTS DONE'
    report "$1" .
}
if ! group sound || [[ -z $(machines pentium3:64) ]]; then
    :
elif "$qemu" -audiodev help 2>/dev/null | grep -qx alsa; then
    home=$logs/rec-home
    mkdir -p "$home"
    # 150 s of 1000 Hz, 48 kHz stereo, 16-bit, half amplitude
    python3 -c '
import math, struct, sys
one = b"".join(struct.pack("<hh", v, v) for v in (int(16383 * math.sin(2 * math.pi * i / 48)) for i in range(48)))
open(sys.argv[1], "wb").write(one * 1000 * 150)' "$home/tone.raw"
    printf '%s\n' 'pcm.w98in {' '    type plug' '    slave { pcm "w98file"; rate 48000; channels 2; format S16_LE }' '}' \
        'pcm.w98file {' '    type file' '    slave.pcm "null"' '    file "/dev/null"' "    infile \"$home/tone.raw\"" \
        '    format "raw"' '}' > "$home/.asoundrc"
    record rec-ac97-pentium3-64m rec.img 2
    record rec-wdm-pentium3-64m wdmrec.img 1
    rm -f "$home/tone.raw"
else
    echo "SKIP rec-ac97: no ALSA in $qemu"
fi
