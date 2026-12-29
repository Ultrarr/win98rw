# Sound

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## Sound Blaster 16 from DOS

In 86Box add a Sound Blaster 16 sound card (port 220h, IRQ 5, DMA 1 and
5) and run

    SET BLASTER=A220 I5 D1 H5 P330 T6
    SBTEST
    SBTEST /V

Expect `SBTEST: PASS` both times (with `/V` the test runs in a new VM).
SBTEST checks only SB16-compatible cards (DSP 4.xx): on the laptops' ESS
AudioDrive and OPL3-SA it stops with code 2. With the Windows 98
`SB16.VXD` driver (from your own copy of Windows 98): start the kernel
as `W98RW SB16.VXD`, then `SBTEST /V`.

## Sound in Win32 programs (WINMM)

`W32RUN SNDTEST` checks our `WINMM.DLL`: timers (`timeGetTime`,
`timeSetEvent`), `waveOut` sound output, `PlaySound`, the mixer and
`mmio` (a file longer than its 8 KiB buffer read through `mmioGetInfo`
and `mmioAdvance`, whose flags are 0 for reading: `MMIO_READ` is 0;
checks 67 and 68: `mmioOpen` without a name takes the open file in
`adwInfo[0]` from its present position and without a buffer, and
`mmioClose` with `MMIO_FHOPEN` leaves it open, as Rally's music needs).
WINMM looks for a card in this order:

| Chip | Laptops | How it is found | In QEMU |
|---|---|---|---|
| AC'97 on Intel ICH, SiS 7012, nVidia nForce, AMD 768/8111 | Libretto U100, tc1100 | by PCI | `-device AC97` |
| WSS: AD1848, CS4231, OPL3-SA2/SA3 (YMF711/715/719) | Libretto 70CT | codec at 530h/604h/E80h/F40h (+4); IRQ and DMA are found by a trial playback or set with `SET W98RW_WSS=A530 I5 D1` | `-device cs4231a` |
| ESS AudioDrive ES688/ES1688/ES18xx in native mode | VAIO C1X (ES1879) | like a Sound Blaster, plus identification with command E7h | none |
| Yamaha DS-XG (YMF724–754) in SB Pro mode | Z505LE, C1VP | by PCI, if legacy audio is enabled in the BIOS | none |
| Sound Blaster 2.0/Pro/16 | — | `BLASTER` or 220h | `-device sb16` |
| PC speaker | Libretto 20CT (no sound chip) | always, when nothing above answers | `-machine pcspk-audiodev=...` (tones only, see below) |

`SET W98RW_SOUND=sb` (or `wdm`, `native`, `wss`, `ac97`, `spk`, `none`) selects the driver
explicitly; `SET W98RW_AC97=48` forbids variable rate on the AC'97 codec
(if it is broken there: then WINMM and DirectSound convert everything to
48 kHz themselves). The kernel log shows what was found: `winmm: Crystal
CS4231 codec at 534, IRQ 9, DMA 3`, `winmm: Intel ICH4 AC'97 at ...` and
so on.

A Sound Blaster needs the `BLASTER` variable, as above. The program plays
in sequence: 0.5 s of a 1000 Hz tone, then about 0.8 s of a 500 Hz tone
(with a pause and a repeat) and about 0.6 s of a 750 Hz tone; there must
be no clicks or gaps. Expect `SNDTEST: PASS`; without a card,
`no sound card, wave checks skipped`.

MIDI: the FM synthesizer (OPL2 or OPL3 at 388h: Sound Blaster, ESS,
OPL3-SA, DS-XG in SB mode) becomes a MIDI device, the MPU-401 the next
one; `MIDI_MAPPER` plays on the first (`SET W98RW_MIDI=mpu` puts the
MPU-401 first). The instruments are our own: one for each of the 16
General MIDI families and six drums, so it sounds modest. At the end
SNDTEST plays a flute C6 (0.6 s), then an E5 that is bent up two
semitones with the pitch wheel halfway through; the log shows
`winmm: OPL3 FM synthesizer at 388` and `SNDTEST: FM notes played`;
without a synthesizer, `no FM synthesizer, MIDI checks skipped`.
`SET W98RW_FM=2` treats the chip as an OPL2 (9 voices, mono),
`SET W98RW_FM=0` leaves it alone.

Then SNDTEST plays music the way games do. Through a MIDI stream
(`midiStream*`): a G5 for 0.5 s and an A5 for 0.5 s at double tempo.
Through the MCI sequencer (it reads .MID files of format 0 and 1 and
RIFF RMID): an E6, 0.6 s, from a small SNDTEST.MID it writes; the log
shows `SNDTEST: MIDI stream and MCI sequencer played`. Through MCI
`waveaudio` (PCM .WAV files): 0.4 s and 0.2 s of a 1400 Hz tone, and
`SNDTEST: MCI wave audio played`. As on Windows 98 SE, opening an empty
.MID file gives `MCIERR_OUT_OF_MEMORY`, an empty .WAV file and a file of
either kind that cannot be read `MCIERR_INVALID_FILE`. A
[damaged .MID file](#damaged-midi-files) is refused as on SE. AVI files play through the `avivideo`
driver (see [Video](graphics.md#video)). CD audio through MCI (`cdaudio`) is checked
by CDW32 on the system images' CD (see the IFS run): QEMU's drive has one
data track and no audio, so the checks are the table of contents, the
time formats and a silent play that ends after its length.

### Sound while the program sleeps

A program may write its sound and then call one long `Sleep`. Until
#887 WINMM refilled the card's ring, finished headers and sent MIDI events
only from the program's own WINMM calls and from KERNEL32's idle hook, which
runs in the process that waits last. Next to any other program that waited
or worked, nothing did it for the sleeper, and the ring (64 KiB, 0.37 s at
44.1 kHz in 16-bit stereo) ran dry.

Now a program that has something playing or recording has a WINMM thread, the
one that already made its callbacks. It wakes when the next piece of work is
due: a header ends, a quarter of the ring has played, a stream's event or a
timer comes. A driver of our own is looked at that rarely; a WDM driver at
least every 10 ms and a native 16-bit one every 20 ms, because their buffers
are short. The program's own calls still do the work when they come first,
and put the thread's next look off. A program without sound has no such thread.
DirectSound mixes on its own thread and never had the fault.

`W32RUN SNDGAP` plays and only sleeps, first next to a copy of itself that
waits, then next to one that never stops working. Expect `SNDGAP: PASS`;
`/N` only measures, `/T` writes to the debug console. It fails with the old
WINMM on Sound Blaster 16, the PC speaker, the native backend and the WDM
one, and passes now on all of them, with `SB16SND.DRV` of Windows 98 too. Measured on QEMU's Sound Blaster 16, 44.1 kHz stereo (the range covers
both neighbours):

| Case, 1 s asleep | Before | Now | Windows 98 SE |
|---|---|---|---|
| One buffer, then `Sleep`: sound lost | 631 ms | none | none |
| Headers with an event: longest time between two | 106 to 110 ms | 50 to 58 ms | 155 to 270 ms |
| `PlaySound`, 0.7 s: device still in use after 1 s | 340 ms | 0 | 33 to 234 ms |
| MIDI stream: events not played, of 9 | 8 | 0 | 0 |
| MIDI stream: an event late by | not played | 0 ms | 4 to 109 ms |
| DirectSound: end late by | 35 ms | 33 to 35 ms | 69 to 88 ms |

The waveIn case only counts when the device records; QEMU's WAV recorder gives
nothing, and there it says so. `RECTEST /R` covers recording on AC'97.

The cost for a program that plays and works has not grown. Turns of a loop in
3 s on a Pentium MMX (`-icount shift=3`), more is better:

| Playing, and calling | Before | Now | Windows 98 SE |
|---|---|---|---|
| headers with an event, nothing | 26270 | 26231 | 25878 |
| the same, `PeekMessage` | 19180 | 19530 | 25198 |
| the same, `timeGetTime` | 26032 | 26042 | 25293 |
| callbacks, nothing | 26420 | 26466 | 26644 |
| callbacks, `PeekMessage` | 19212 | 19636 | 25995 |
| callbacks, `timeGetTime` | 26197 | 26296 | 26062 |
| DirectSound, nothing | 26325 | 26350 | 26641 |
| no sound, `PeekMessage` | 19876 | 19903 | 25972 |

### Damaged MIDI files

What the sequencer opens was compared with Windows 98 SE on a set of
damaged files (SNDTEST 101 keeps four of them). `open` fails with
`MCIERR_INVALID_FILE` (296) unless:

- the header chunk holds at least 6 bytes and is followed at once by as
  many `MTrk` chunks as it promises. With fewer promised, only those are
  read; what follows the last one does not matter;
- every track lies whole in the file and has an End of Track within its
  length. What follows that event in the chunk is ignored;
- the events are whole: a data byte needs a running status (which
  lives on after a meta or system exclusive event), a system message
  other than an exclusive one is not allowed (F1h and F8h were tried), a
  tempo has 3 bytes;
- the division is a number of ticks, or 24, 25, 29 or 30 SMPTE frames.
  SE opens a file with 0 ticks and then crashes the program with a
  division by zero, so it is refused here.

A song ends with its last event before the End of Track: silence written
after it is neither counted nor played. The song pointer (sixteenths) is
rounded down. `status` gives the header's number of tracks, 0 as the
current one, and names the division (`PPQN`, `SMPTE 25 Frame`).

Left: the SMPTE time formats, `set tempo`, `status` of the offset and the
port, and the product name differ from SE.

CDAPROBE (`build/CDAPROBE.EXE`, `make images`) checks what MCI `cdaudio`
sends to a drive with audio tracks: "play from 3 to 4" and "from 3 to
3:00:02:00" in TMSF. Run it on 86Box with an image of an audio CD and
the emulator's log of PLAY AUDIO MSF (the B06 bench in the helper
repository). Windows 98 SE sends the start of track 3 and, as the end,
the frame before the "to" point (34:21:10 for track 4 at 34:21:11);
win98rw does the same since B06, and both answer `stopped` after the
two-second play.

CDSWAP's part `M` (`build/CDSWAP.EXE`,
[the comparison](../cleanroom/isofs.md#disc-change-and-audio-disc-comparison-g05))
compares the answers of `cdaudio` on an audio disc, a mixed disc and an
empty drive. On SE, and so on win98rw:

- `pause` stops the play (mode `stopped`), and `resume` then fails with
  `MCIERR_UNSUPPORTED_FUNCTION` (274);
- the last track and the whole disc are one frame shorter than the table
  of contents says;
- with no disc `media present` is false, the mode is `open`, `ready` is
  false, the current track 1; the number of tracks, lengths, positions
  and a play fail with `MCIERR_HARDWARE` (262);
- `identity` is the [serial number](../cleanroom/isofs.md#audio-discs) in
  decimal;
- `door open` opens the tray.

A play or a seek outside the disc fails with `MCIERR_OUTOFRANGE` (282) and plays nothing. Measured on SE
in 86Box with a disc of 60 tracks: "from 60 to 61" in TMSF fails, as do any track after the last one, the end
before the start and the frame after the last one; "from 60" without an end plays. In MSF a frame number of 75
or more fails too. Tomb Raider II asks for "60 to 61" ([its music](../GAMES.md#tomb-raider-ii)).

MCIPROBE (`build/MCIPROBE.EXE`) checks the device IDs MCI gives out. On
SE every open device, of any type and in any process, gets the lowest ID
from 1 that no open device has: cdaudio, waveaudio, the sequencer and a
second waveaudio are 1 to 4, a second cdaudio on the same drive fails
with `MCIERR_MUST_USE_SHAREABLE` (in a second process too), after
closing 1 the next open is 1 again, and a child process opening a device
while its parent holds 1 to 5 gets 6. win98rw gives the same answers
line for line since one table of IDs (`w32/winmm/mciid.c`) serves the
sequencer, wave audio, cdaudio and the devices of installable drivers;
until then each had its own range (cdaudio from 48), and a second
process could find the small tables full. SNDTEST checks the IDs and
the second cdaudio.

### Sound Blaster 16 volumes

A volume of WINMM (0 to FFFFh) goes to the SB16 mixer's registers 30h-39h, whose 32 levels are 2 dB apart. Windows
98 SE's driver does not write the top five bits: half the volume is level 28 (-6 dB), not 16 (-30 dB). Measured on
SE in QEMU with `auxSetVolume`, `waveOutSetVolume` and `mixerSetControlDetails`, reading the registers back; the
curve is the same for the master and every line. The first volume that gives a level:

| Volume | 0 | 0800 | 1000 | 1800 | 2000 | 2800 | 3000 | 3800 | 4000 | 4800 | 5800 | 6800 | 8000 | 9800 | B000 | D800 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Level | 0 | 12 | 16 | 18 | 20 | 21 | 22 | 23 | 24 | 25 | 26 | 27 | 28 | 29 | 30 | 31 |

On both systems every line starts at 8000h. The chip starts with CD and line in silent, so CD music was not heard in
a game that sets no volume. win98rw does this once in a session and reads the registers after that. The older cards
(SB Pro, ESS) keep the linear levels; they were not measured.

`mixerGetLineInfo` and the other mixer calls take a mixer handle also without `MIXER_OBJECTF_HMIXER` (SNDTEST 76).

## PC speaker

Without a sound chip (the Libretto 20CT, or 86Box's `libretto-20ct.cfg`
profile) WINMM plays through the PC speaker. Wave sound and DirectSound
play as 8-bit mono up to 18643 Hz: other formats are converted down, 22
and 44 kHz to 16 kHz. The speaker is driven by pulse width
(`kernel/pcspk.c`): while sound plays, the timer interrupts 18643 times a
second and each tick sets the speaker's duty cycle to the next sample.
[That costs processor time](#what-the-pc-speaker-costs) while something
is heard, and nothing in silence. A machine that loses more than 40 % of
those interrupts in three seconds of sound running gives the samples up
until it restarts (the log says `pcspk: most of the timer's interrupts are
lost`): games keep their speed and stay silent. `SET W98RW_PCSPK=80` lowers
the carrier to 14915 Hz (fewer interrupts; 40 to 149 PIT counts a tick,
64 by default), `SET W98RW_PCSPK=0` turns the speaker off as a sound
device. The kernel log shows `pcspk: 11025 Hz samples on a 18643 Hz
carrier` when a sound starts.

MIDI without an FM synthesizer goes to the speaker too: one note at a
time as a square wave (`PC Speaker MIDI`, drums left out), while no wave
sound plays. `Beep(hz, ms)` plays its tone; `MessageBeep` plays the
event's sound from the sound scheme if there is one, else a short beep.

On the speaker SNDTEST plays the same tones as on a card (the volume is
lower and there is some hiss), then a stretch of 7 s that is all but
silent, in which it prints `processor taken by the speaker's samples,
percent N` (a rough measure: the share of a busy loop lost while the
speaker ticks) and checks the clock against the RTC, then 1.5 s of real
silence with the same measure and a 1250 Hz tone behind it that has to
come in time, then a 1500 Hz Beep (0.3 s), A4, C6 over it and A4
again on the MIDI device, and the MIDI stream and sequencer tunes.

### What the PC speaker costs

27 December 2026. 86Box cbb3f9b with port E9h, no sound card, a loop of
arithmetic on 16 KiB beside DirectSound playing one 22 kHz stereo buffer.
Rounds a second:

| | Pentium MMX 200 before | after | Am486 DX4 75 before | after |
|---|---:|---:|---:|---:|
| nothing opened | 2,004 | 1,979 | 449 | 441 |
| one buffer plays | 1,846 | 1,891 | 386 | 393 |
| the buffer stopped, DirectSound still open | 1,861 | 1,992 | 400 | 464 |
| `GetTickCount` calls a second, nothing opened | 268,900 | 268,800 | 161,000 | 159,900 |
| the same while a buffer plays | 75,000 | 1,311,000 | 26,800 | 241,000 |

The same loop differs by up to 4 % between places in one run, so read the
table for the large steps. Sound that is heard takes about 5 % of the
Pentium MMX and 13 % of the 486. `W98RW_PCSPK=80` (14.9 kHz) gives 407
rounds on the 486 and `108` (11 kHz) 420; the lower the carrier, the
easier it is to hear.

- The Need for Speed II SE [race](../BENCH.md#sound-on-the-race) (QEMU, `-icount`, one run each) is as fast as before: 124.9 unlocks
  a second with the speaker, 125.0 before, 130.7 with `W98RW_PCSPK=0`. The game plays sound all the time and asks for the time seldom.
- A tick costs about 2.5 us on the Pentium and 8 us on the 486, most of it
  the interrupt and the writes to ports 42h and 20h.
- DirectSound's primary buffer goes on when no sound plays. After 200 ms
  of silent samples the carrier stops; the position goes on by the clock
  and the kernel looks 15 ms ahead for sound, every 5 ms.
- `GetTickCount`, `timeGetTime` and `QueryPerformanceCounter` called the
  kernel while the carrier ran. Now KERNEL32 finds the time on the hint
  page (`struct w98rw_clock`), where the ticks are counted.
- The RTC, read at every timer tick to find lost ticks, is read every 20 ms,
  and at every tick only when its second can be about to end.

**Frames per second in an emulator.** QEMU in real time (without
`-icount`) cannot deliver 18643 interrupts a second: it merges those that
come too close, and each one that gets through costs the host far more
than it costs a processor. On QEMU 11.1.93 on a Windows host StarCraft
drew about 9 frames a second with the speaker and 136 without sound; the
kernel's clock was right. On a Linux host (QEMU 8.2) the loop above made
about a third of its rounds. So a speed measured there with the speaker on
says nothing about a real machine: measure with `-icount` and
`-rtc clock=vm`, in 86Box, or with a sound card.

Since #866 the samples are given up there, and the same saved game draws
131-135 frames a second with the speaker and 135 without sound, the
guest's clock within 2 % of the host's (two runs each). Counted by
`-icount shift=3` the speaker costs that game about 4 %: 137-140 frames a
virtual second against 143-144.

The clock makes lost ticks good from the RTC, however many they are. (For
a day a loss of more than 500 ms in a second was left out as "not lost
ticks"; under such a QEMU the clock then almost stood still.) With 40 % or
more lost in three seconds of sound the samples are given up, as described
above. With `-icount` but without `-rtc clock=vm` the RTC follows the
host's time and runs ahead of the PIT; the clock goes with it until then.

### The speaker in emulators

QEMU's speaker plays only square waves, so the samples cannot be heard
there (the automatic tests read them back from the kernel's log, which
gets them when each sound stops). In 86Box they can: it emulates the
speaker's output as it is.

Run QEMU with `-icount shift=5 -rtc base=2026-01-15T12:00:00,clock=vm`
for the speaker, as `scripts/runs/sound.sh` does. Each sample is a timer
interrupt, and at the host's speed QEMU merges the ones it is late for:
the sound then falls behind the clock, which the kernel sets by the RTC,
and DSTEST fails at a check that compares them (16, 36, 42 or 99),
SNDTEST at 1, 12 or 111. With four of these machines at once on four
host CPUs 7 of 8 runs failed. With `-icount` 24 of 24 runs on the 486 and 8 of
8 on the Pentium III passed, up to 16 machines at once. Leave out `sleep=off`: it
lets the clock run on while the host reads the disk, and a `Sleep(100)`
during such a read took up to 2 s.

## Native Windows 98 sound drivers

WINMM can play through a sound card's own Windows 98 driver: the 16-bit
`.DRV` that its INF installs, loaded by `W16HOST.DLL`, with the card's VxD
loaded by the kernel ([cleanroom/mmsystem-drivers.md](../cleanroom/mmsystem-drivers.md)).
The backend is `native`, tried after `wdm` and before our own chip
drivers; it takes the first wave driver the registry lists under a
`MEDIA` class key. `SET W98RW_SOUND=native` asks for it by name;
`SET W98RW_DRV16=FILE.DRV` names the driver by hand (it then runs without
a device node unless the registry has one). The log shows
`winmm: <device name> (native)`.

Device nodes for the driver's VxD: a PCI card whose driver key names a VxD
gets one from its PCI resources; a Sound Blaster from `BLASTER`; a Windows
Sound System codec from `SET W98RW_WSS=A530 I9 D3` (`ROOT\*PNPB007\0000`);
another legacy card installed by hand from the `Resources` DRVINST wrote
from its INF ([configmg.md](../cleanroom/configmg.md#5-legacy-devices-from-the-registry)).
Install the card with `DRVINST` from its INF first.

Testing locally with Windows 98's own drivers (never commit them): take
the Sound Blaster 16 section of the CD's `WAVE.INF` (on SE it points
`*PNPB003` to `SB16AWE.INF`) with `SB16.VXD`, `SB16SND.DRV`, `SBFM.DRV`
and `CSPMAN.DLL`. Install it with `DRVINST` on a scratch disk and reboot
with `W98RW_SOUND=native`, `BLASTER=A220 I5 D1 H5 P330 T6` and QEMU
`-audiodev wav,id=snd,path=sb16.wav -device sb16,audiodev=snd`.

Run `W32RUN SNDTEST /T /W` then `W32RUN DSTEST /T /H`. Check for
`SB16 Wave Out [220] (native)` and `DSTEST: driver dsound`. The latter
requires the hardware primary. Check 42 times a 300 ms one-shot including
the mixer's lead. Check its audible duration separately with the last
tone in `python3 scripts/wavcheck.py sb16.wav 1000:400 500:500 440:400 440+1500:300 880:300 2000:450 1200:200`.
On QEMU 486 the [VDMAD count](../cleanroom/vxd-services.md#19-what-native-sound-drivers-rely-on)
fix changed the time for check 42 from 195 ms to 379 ms with SE's
driver. The same run on a disk
with `RWSB.DLL` (`W98RW_SOUND=sb`, omit `/H`) took 366 ms. Both
recordings have 300 ms of 1200 Hz.

A separate QEMU 486 experiment shortened the queue to about 18 ms
when starting from idle. On `RWSB.DLL` the median time for check 42
fell from 390 ms to 320 ms over four runs per setting. All eight tones
lasted 300 ms. With `SB16.VXD`, repeated runs failed check 42 once at
each setting. One standard run produced only 100 ms of tone. In one
short-queue run the guest reported 254 ms despite a full 300 ms tone
in the recording. The experiment did not establish a reliable benefit
on both drivers. The [normal startup behavior](../directx/dsound.md#playback-start-latency)
remains in place.

The full SNDTEST also passed on earlier runs with this driver. Its
latency check (43, sound within 100 ms after a `Sleep`) sometimes
fails because that driver queues more ahead. QEMU's `es1370` drops byte
writes (no interrupts for byte-writing drivers), so its driver needs a
[corrected QEMU](#es1370-audiopci-on-qemu-against-windows-98-se-g07). Its
`cs4231a` has no WSS ID port, so that native driver cannot be checked in
QEMU.

In CI, `native.img` (group `sound`) runs `SNDTEST` and `DSTEST` through
the hand-made test driver `W16SND.DRV` (`tests/w16snd.asm`): no hardware,
it marks headers done by `timeGetTime` and answers `GETPOS`. A second
test driver, `W16MID.DRV` (`tests/w16mid/`, C), loaded through
`W98RW_DRV16MORE`, has a MIDI output device and a mixer: SNDTEST checks
117-123 send it short and long MIDI messages, set its volume, and see the
wave volume reach its mixer. Its MIDI input device plays MIDITEST's input
sequences ([MIDI input](#midi-input-on-86box-f03)).

### Yamaha DS-XG (YMF744) on 86Box

The VAIO PCG-Z505LE's chip, Yamaha YMF744 (DS-1S, PCI 1073:0010), is
emulated by 86Box (master, sound card `ymf744`). The driver pack's
`[SND]_yamaha_dsxg` (`YDSXG.INF`: `YDSXG.VXD`, `YDSXG.DRV`, `CRLDS3D.VXD`,
`VSVL.VXD`, MMDEVLDR as the loader) installs with `DRVINST /F /A` from
the package folder; the kernel loads the three VxDs and starts the node
(IRQ from PCI, `CR 0`), and WINMM's native backend lists `DS-XG Wave
Playback`, `DS-XG Wave Recording`, `DS-XG Synthesizer` (128 voices) and
five mixer lines. Bench: 86Box board 56A5, Pentium MMX 266, 64 MiB,
Rage Pro PCI, the same disk for Windows 98 SE (which installs the same
driver from its own copy of the pack) and for win98rw; 86Box's
automation feeds a 1000 Hz tone at -6 dBFS into the codec input. The
recipe and scripts are in the private helpers repository
(`templates/cloud86box/f01`).

| Check | Windows 98 SE | win98rw |
|---|---|---|
| SNDTEST /W | plays; FAIL 23: the driver lets a second `waveOutOpen` in | PASS (0.5 s in 510 ms, position 22050); a second open gets `MMSYSERR_ALLOCATED` from WINMM |
| DSTEST | DirectSound through the driver's HAL (`YAMAHA DS-XG Direct Sound Driver`); FAIL 6 (a console window) | PASS on the driver's primary too (one-shot 371 ms); the first runs went over the wave driver |
| RECTEST /T | FAIL 93: no capture buffer from the emulated capture device | PASS (`DS-XG Wave Recording`) |
| RECTEST /R | the tone recorded: peak 16420, 99 % at 1000 Hz; FAIL 84 (the position runs ahead of the time) | PASS: peak 16420, 99 % at 1000 Hz, position 783 ms in 808 ms; DirectSoundCapture records it too |
| Release | - | each test ends its process; the next one loads the driver again and passes (two SNDTEST runs) |

What the driver needed (fixed for F01): GlobalFree of a `GlobalDOSAlloc`
selector frees the DOS memory (its MIDI side takes about 490 blocks of
1000 bytes and gives back all but one, W16TEST 119); the driver is
loaded again by the next process after the last WINMM user ends; the
VxD's `Map_Flat` of a selector it puts in Client_ES during a PM callback
([vxd-services.md](../cleanroom/vxd-services.md#19-what-native-sound-drivers-rely-on));
the wave devices carry the names the driver gives them, as on SE.
Full duplex is not tried (WINMM drives one card stream at a time).
86Box's audio capture of this card stays silent (the YMF7xx emulation's
output source is not one of the automation's streams), so playback is
judged by the driver's completion times and positions.

### ES1370 register check on QEMU (G07)

The [AudioPCI run](../DRIVERPACK.md#sound-checks-with-individual-packages)
reported 5512 Hz on channel 0 and 705600 Hz on channel 1. These are
also the rates in a [QEMU development list report](https://www.mail-archive.com/qemu-devel%40nongnu.org/msg1231502.html)
about partial register accesses. Check the emulator independently
of the guest driver. Start a stopped PC without a guest disk:

```
qemu-system-i386 -S -nodefaults -nic none -machine pc -display none -monitor none -qtest stdio -qtest-log none -audiodev none,id=test -device ES1370,addr=03.0,audiodev=test
```

In qtest, select PCI 00:03.0, verify the ID (50001274h), assign
the I/O BAR at C000h and enable I/O decoding. Write the control
register, read its upper half and change the same bits using three
access widths. End the emulator after the last read.

```
outl 0xcf8 0x80001800
inl 0xcfc
outl 0xcf8 0x80001810
outl 0xcfc 0xc001
inl 0xcfc
outl 0xcf8 0x80001804
outw 0xcfc 1
outl 0xc000 0x1e0000
inl 0xc000
inw 0xc002
inb 0xc002
outw 0xc002 0x3e
inl 0xc000
outb 0xc002 0x2e
inl 0xc000
outl 0xc000 0x3e0000
inl 0xc000
```

On QEMU 11.1.93 (148a6f05c2), the first control read returned
001E0000h. The word and byte reads at offset 2 returned FFFFh and
FFh. Both partial writes left the register at 001E0000h. The final
32-bit write changed it to 003E0000h. Repeat the sound tests with
an emulator where the partial accesses work. This check establishes
an emulator issue independently of any guest-side playback problems.

### ES1370 (AudioPCI) on QEMU against Windows 98 SE (G07)

`EAPCI95.INF` of the pack (EXTRA 71694ea) on both systems, QEMU 8.2.2,
Pentium MMX, 64 MiB. The model's `hw/audio/es1370.c` has four faults that any
guest meets. The patch and the scripts are in the private helpers
repository (`templates/qemu/es1370`):

- registers take only aligned 32-bit accesses (the check above);
- the UART registers (08h-0Bh) do not answer as an idle port;
- the driver turns PCI bus mastering off for a moment around each read
  of the sample counter. The model then plays zeros instead of waiting.
- with the channel's interrupt off, a sample count shorter than the
  10 ms audio tick plays one count per tick. The DirectSound primary
  (173 frames) ran at two thirds of its speed.

SE refuses the pack's INF (error code 137): `[MIXER.AddReg]` is named but
missing. With a section of that name added it installs. DRVINST reports
the missing section and goes on.

| Check | Windows 98 SE | win98rw |
|---|---|---|
| SNDTEST | `/W`: 0.5 s in 564 ms, position 22050 bytes (check 29 passes); FAIL 33: the driver does not count in ms | PASS, 0.5 s in 564-586 ms, position 22050 bytes |
| 0.3 s at 22050 Hz mono, 11025 Hz 8-bit stereo, 44100 Hz stereo | 311 ms each, no gaps | 292-310 ms, no gaps, each sample once in the card's DMA stream |
| DSTEST | FAIL 5: the driver's own DirectSound HAL (`Ensoniq Audio PCI Direct Sound Driver`) | PASS on the VxD's hardware primary (`driver dsound`), 0.3 s one-shot in 345-370 ms |
| MIDI, `AudioPCI MIDI Synth` (technology 2, 31 voices): five programs on A4, a snare, a string chord, reset | played | the same: fundamentals at 440 Hz, the same overtones, levels within a few percent, same lengths |
| `midiOutGetVolume` | C7FFC7FFh, as SE's mixer has it | FFFFFFFFh |

What it needed on win98rw:

- VM handles 74h into a page. Before that the VxD's interrupt handler
  never acknowledged DAC2 and the machine hung in it
  ([vxd-services.md](../cleanroom/vxd-services.md#19-what-native-sound-drivers-rely-on)).
- WINMM's native backend hands over 320 ms of sound for `waveOut` and
  follows the driver's count
  ([mmsystem-drivers.md](../cleanroom/mmsystem-drivers.md#24-sequence-the-host-uses)).
  The four pieces of 20 ms used before left gaps, and the driver's odd
  byte count shifted 16-bit samples by a byte. SE's `SB16SND.DRV` gained
  as well: its recordings had 60 ms gaps and now have none.

SNDTEST without `/W` needs a timer SE does not give on QEMU (check 1).
Recording is not covered: QEMU's `wav` audio backend has no input.

### MIDI input on 86Box (F03)

`midiIn*` works through a native driver's MIDI input devices
([cleanroom/mmsystem-drivers.md](../cleanroom/mmsystem-drivers.md#53-midmessage)).
MIDITEST checks it with the same three input sequences from two sources:

- In CI (`native.img`), `W16MID.DRV` plays them from a multimedia timer
  and reports them through `DriverCallback` as a card's driver does.
- On the 86Box bench, a real MIDI port: 86Box master with the bench patch
  of the F03 recipe (private win98helpers repository,
  `templates/cloud86box/f03`) plays a script into the card's MPU-401 input
  when the guest sends the system exclusive `F0 7D 57 33 n F7` to a MIDI
  port (or writes `n` to port EAh). The script times are emulated time,
  so the stamps can be compared to the millisecond. Card: Sound Blaster 16
  (`sb16_pnp` for SE, `sb16` with `BLASTER=A220 I5 D1 H5 P330 T6` for
  win98rw) with `receive_input401 = 1`.

Windows 98 SE with its own Sound Blaster 16 driver (`SB16SND.DRV`,
"SB16 MIDI In [330]"), `MIDITEST /S`: PASS. What it established:

- `MIM_OPEN` before `midiInOpen` returns; a second open:
  `MMSYSERR_ALLOCATED` (4); an unprepared buffer: `MIDIERR_UNPREPARED`
  (64); unpreparing or closing with a queued buffer:
  `MIDIERR_STILLPLAYING` (65); `midiInGetDevCapsW` fails.
- Short messages arrive whole, running status filled in (`3E 50` after
  `90` comes as 00503E90h), with stamps 2 ms after the script's times;
  the real-time F8h comes as a message of its own.
- A 6-byte exclusive fills one 16-byte buffer; a 40-byte one fills three
  (16, 16, 8 bytes), all three with the stamp of its first byte; flags
  `MHDR_DONE | MHDR_PREPARED`.
- Nothing arrives between `midiInStop` and the next `midiInStart`; after
  the restart the stamps count from the new start.
- `midiInReset` gives the queued buffers back, empty, with stamp 0,
  before it returns; `MIM_CLOSE` comes from `midiInClose`.

win98rw with the same driver: the Sound Blaster 16 package of SE
(`SB16AWE.INF`, `*PNPB003`) installs with `DRVINST`, its VxD starts, and
WINMM lists "SB16 MIDI In [330]" and "SB16 MIDI Out [330]".
`MIDITEST /S`: PASS, with the stamps of SE to the millisecond (102, 152,
202 ... ms for script times 100, 150, 200 ...).

What it took, found with a logging stand-in for `SB16SND.DRV` on both
systems (a 16-bit driver of the F03 recipe that writes each message
MMSYSTEM sends, with its result, and passes it on to the real driver):

- The 16-bit `MIDIOPENDESC` has a WORD before `dnDevNode`, as the wave
  one has: SE passes the devnode at offset 12. At offset 10 SB16SND did
  not find its node and answered `MMSYSERR_BADDEVICEID` to every open.
- SB16SND sets `MHDR_INQUEUE` itself and refuses a buffer that already
  has it (`MIDIERR_STILLPLAYING`).
- SB16.VXD passes the input on from a VMM event scheduled in its
  interrupt handler. Events ran only on the timer tick, 55 ms apart
  while no program asks for a faster timer, so the stamps came up to
  55 ms late; they now run when the VxD's interrupt returns.
- As SE, WINMM opens the driver with the devnode in `DRV_OPEN`'s lParam2
  and passes the devices' `MediaResources` name in GETNUMDEVS
  ([cleanroom/mmsystem-drivers.md](../cleanroom/mmsystem-drivers.md#21-driverproc-messages)).

`SBFM.DRV`'s FM device was missing at the time; see
[below](#sound-blaster-midi-devices-against-windows-98-se).

### Sound Blaster MIDI devices against Windows 98 SE

December 2026: SE's own drivers for a Sound Blaster 16 (`SB16.VXD`), a
Sound Blaster Pro (`MSSBLST.VXD`), an AdLib (`MSOPL.VXD`) and an MPU-401
(`MSMPU401.VXD`), on the same QEMU with SE and with win98rw.

Stock QEMU 8.2.2 cannot run `MSSBLST.VXD`: SE's boot log and ours both
get `DMA not responding` and `CONFIG_START` fails (CR_FAILURE, 13h).
After a block without auto-initialization a real 8237 has the count
FFFFh, the terminal count bit set and the channel masked; the model
starts the block again. It also lacks the DSP's MIDI output command and an MPU-401.
The patch is in win98helpers (`templates/qemu/mssblst`). With it:

| | Windows 98 SE | win98rw |
|---|---|---|
| `SB16.VXD`, midiOut | "SB16 MIDI Out [330]", "Creative Music Synth [220]" | the same |
| `SB16.VXD`, midiIn | "SB16 MIDI In [330]" | the same |
| `MSSBLST.VXD` | "Sound Blaster Playback (220)", "Sound Blaster Record (220)", "Sound Blaster MIDI output (220" and "MIDI input (220)", the FM synthesizer | the same |
| `MSOPL.VXD` | "Yamaha OPL2/OPL3 Synthesis", 18 voices on an OPL3 | the same |
| `MSMPU401.VXD` | "Roland MPU-401" out and in | the same |
| `MIDI_MAPPER` | the FM synthesizer | the same |
| bytes at the MPU-401 for the same notes | | the same |
| MPU-401 looped back: three short messages, a system exclusive | 5 events, 8 bytes | the same |

The FM notes are audible in QEMU's recording. SNDTEST `/W` passes on
`SB16.VXD` and `MSSBLST.VXD`; DSTEST passes on `SB16.VXD`. On `MSSBLST`
DSTEST stops at check 5, which wants a 16-bit primary buffer: a Sound
Blaster Pro has 8 bits. `MSSBLST`'s DMA check on starting needs QEMU's
`-audiodev ...,timer-period=1000`; with the default 10 ms the model moves
the DMA too late for it. The ES1370 and the YMF744 (86Box) pass SNDTEST
`/W` and DSTEST as before.

What was wrong in win98rw: devices without an IRQ got no node, 804h was
not answered, only the wave driver's card was looked at for MIDI,
`midiOutClose` reset the device first (4 KB at the port), an interrupt
during a DOS call did not reach a 16-bit handler, and a MIDI input
callback while the driver was sending overwrote the driver's stack (the
program ended with a protection fault). Not covered by CI: the last two
need a card with interrupts.

In CI a last run of SNDTEST (`/M`, `native.img`) has a MIDI-only card
([MIDIPORT.INF](../../tests/drivers/MIDIPORT.INF): `W16MID.DRV` on a node
with ports only) and no native wave driver; checks 127-130 look for its
MIDI device.

## DirectMusic pins of a WDM driver (F04)

`DMKSTEST` sends timed DirectMusic events through the DirectMusic port
of `AC97WDM.SYS` and reads them back from its loop miniport
([WDM.md](../WDM.md#directmusic-pins)). In CI it runs on `wdmsnd.img`
(QEMU `-device AC97`); expect `DMKSTEST: PASS`, with each event back 0.5
to 1 ms after its time.

Windows 98 SE runs the same driver with its own KS and PortCls (private
win98helpers repository, `templates/qemu/f04`: `AC97SE.INF` copies only
`AC97WDM.SYS`; the New Hardware wizard installs it on the first boot,
DMKSTEST runs from `WIN.INI` on the second; the driver's E9h trace goes
to QEMU's debug console). Same as win98rw: the filter and its pins (SE's
paths end in the lower-case reference string, `\dmusloop`, and the filter
is in the render and capture categories), the render events at their
presentation time (1 to 4 ms late), the master clock on the base of
`QueryPerformanceCounter`, state changes one state at a time, a service
group asked of the miniport. Different: SE's reads of the capture pin
never complete with this miniport (`DMKSTEST /D` lists what was tried);
open.

## HD Audio (`HDA.SYS`) on QEMU

F02: the driver pack's `[SND]_andrew-hoffman_hdaudio` (`HDA.SYS`, WDM,
WaveCyclic) on QEMU 8.2 `-cpu coreduo -device intel-hda -device
hda-duplex` against Windows 98 SE with the same driver, installed by its
New Hardware wizard from the same INF (SE plays through WDMAUD and
KMixer). F02PROBE plays four tones (22.05 kHz mono 5 × 100 ms twice,
44.1 kHz stereo 1 × 500 ms, 22.05 kHz mono 50 ms), logs the `WOM_DONE`
times and polls `waveOutGetPosition`; QEMU captures what the codec gets.
Times are from the first `waveOutWrite`, for QEMU's `wav` backend (SE
with ALSA's paced backend in brackets). The probe and recipe are in the
private helpers repository (`templates/qemu/f02`).

| | Windows 98 SE | win98rw before | win98rw now |
|---|---|---|---|
| last of 5 × 100 ms back (`WOM_DONE`) | 569, 576 ms (489, 493) | 440, 474 ms | 517, 544 ms (518, 526) |
| first 100 ms back | 157 ms | 64 ms | 109, 132 ms |
| position reaches the end | 537, 543 ms | 440, 475 ms | 518, 545 ms |
| 1 × 500 ms back | 471 ms (446) | 481 ms | 548 ms (521) |
| 1 × 50 ms back | 56 ms (72) | 34 ms | 89 ms (108) |
| in QEMU's capture | 500, 470 and 20 ms (the single buffers lose 30 ms) | every tone whole | every tone whole |
| `waveOutClose` | 8–15 ms | 45–60 ms | 45–60 ms |

The early end was WINMM's: the WDM backend counted a piece as played
when it was handed to the driver, up to three pieces (60 ms) ahead of
the hardware, so buffers came back and the position ran that far ahead
of the sound. Now both follow the pin's `KSAUDIO_POSITION`
([docs/WDM.md](../WDM.md#winmm-on-a-wdm-sound-driver)). The start is a little
later than on SE (the pin starts behind the ring's silence); SE returns
single buffers early and cuts their start in the capture, which win98rw
does not copy. The same backend drives AC97WDM in CI: SNDTEST check 36
(position at most 10 ms ahead of the time, the five buffers back after
0.5 s) saw the position 20 ms ahead before the change and 2 ms behind
after it.

The pin refuses 11025 Hz stereo (SNDTEST 40 in the original run).
SE converts in KMixer. See the [WINMM retry](#hd-audio-rate-conversion-and-underruns).
Recording 2 × 250 ms: win98rw records 44.1 and 48 kHz stereo
in real time (buffers back at 277 and 551 ms) but 22.05 kHz mono at
half speed (573 and 1097 ms, [fixed since](#hd-audio-clock-and-capture-speed)); SE has no reference here, its capture
stream is not paced by QEMU (both buffers back after 33 ms with every
backend).

### HD Audio rate conversion and underruns

On QEMU with `-cpu coreduo -m 128 -device intel-hda -device hda-duplex`,
install only the HDA package from EXTRA 71694ea with DRVINST
`/F /A`, then reboot with the PC speaker disabled. Run SNDTEST /T
and DSTEST /T. This checks playback after installation independently
of the [full pack selection test](../DRIVERPACK.md).

The Pentium MMX system image from d9baafc reproduced SNDTEST 40.
Retrying the open at a higher rate fixed that check. After pause,
restart and reset, the hardware position could pass the last write.
The unsigned count of outstanding bytes then prevented more writes.
With [underrun accounting](../WDM.md#winmm-on-a-wdm-sound-driver)
and rate conversion, three boots passed SNDTEST. The 300 ms stereo
buffer took 325, 330 and 335 ms. The three-loop buffer returned
3,306 source samples each time (check 47).

In the same runs DSTEST 42 reported 166, 174 and 176 ms for a
300 ms one-shot. The middle run used the WAV backend. Its capture
contains about 300 ms at 1200 Hz after the 2000 Hz stream. Compare
guest time with captured audio before changing the mixer or test
limits. The first and last runs used the null audio backend.

With the same installed disk and WAV backend, adding
`-icount shift=4,align=off,sleep=on` gave 333 ms for SNDTEST 41
and 408 ms for DSTEST 42. Both suites passed. This is a timing
control. Keep the ordinary QEMU run in the comparison.

The G07 repeat with the rebuilt i486 kernel and W16HOST passed
SNDTEST in both modes. DSTEST 42 measured 229 ms with the default
clock (failed) and 421 ms with instruction counting (passed).

The early end was the guest's clock, not the sound: see the
[clock and capture check](#hd-audio-clock-and-capture-speed).

### HD Audio clock and capture speed

QEMU 8.2.2, `-cpu coreduo -m 128 -device intel-hda -device hda-duplex`,
the driver installed from the pack on win98rw (Pentium MMX image) and on
Windows 98 SE. HDAPROBE (private helpers repository,
`templates/qemu/hdaclock`) times the same things with `timeGetTime` and
with the time stamp counter, which in QEMU is the host's clock.

| Idle host | Windows 98 SE | win98rw before | win98rw now |
|---|---|---|---|
| `Sleep(250)` at a 1 ms period, real time | 250–262 ms | 379–414 ms | 250–252 ms |
| DirectSound 300 ms one-shot, clock / real | 243–298 / 248–298 ms | 402–436 / 403–436 ms | 398–426 / 398–427 ms |
| `waveOut` 1000 ms, clock / real | 992–994 / 995–999 ms | 1029–1031 / 1032–1033 ms | 1033–1035 / 1032–1033 ms |

| Host with 8 busy loops on 4 processors | Windows 98 SE | win98rw before | win98rw now |
|---|---|---|---|
| `Sleep(250)`, real time | 268–473 ms | 754–917 ms | 535–757 ms |
| 300 ms one-shot, clock / real | 161–247 / 276–357 ms | 235–282 / 436–467 ms | 168–292 / 383–455 ms |
| `waveOut` 1000 ms, clock / real | 655–710 / 1003–1027 ms | 569–793 / 1033 ms | 633–649 / 1032–1038 ms |

- **Our fault: the clock lost timer periods.** With `timeBeginPeriod(1)`
  and a sleeping program only IRQ 0 reads the PIT. The kernel took a
  counter that was as far into its period as at the last read, or
  farther, for the same period, and dropped a whole one each time an
  interrupt was served no sooner than the one before: about 40 % of the
  time on QEMU, 3 to 15 % with `-icount`. IRQ 0 now counts the period
  itself (`vtd_ms_irq0`). It affected every sound card and real hardware
  as well; SNDTEST check 12 compares the clock with the RTC (the old
  kernel is 1.1 s behind after 3 s).
- **QEMU's part: interrupts lost on a busy host.** When the host does not
  run QEMU for longer than a PIT period, the ticks of that time merge into
  one. The sound goes on by the host's clock, so the guest sees it end
  early. Windows 98 SE falls behind in the same way and would fail
  DSTEST 42 too. Judge DSTEST 42 on a host with processors to spare, or
  with `-icount`: on the fixed kernel it passed in all 5 runs on an idle
  host (372 to 412 ms) and failed (277 ms) under the 8 loops.
- **Recording is not supported by this driver** (its README: "Playback
  only"). QEMU's trace shows that a capture pin runs the *output*
  converter and never the input one. The buffers hold silence on both
  systems, with a tone on QEMU's ALSA input too. Windows 98 SE returns
  the first buffers at once and all four (1 s) after 0.5 to 0.9 s.
- **The half speed was our PortCls.** It took at most one notification
  frame (10 ms) at an interrupt, as ReactOS does. At 22.05 kHz the driver
  interrupts every two frames, mono and stereo alike. Now a capture pin
  takes all that was recorded ([WDM.md](../WDM.md#sound)): 1000 ms at
  22.05 kHz comes back after 929 ms (before: 2135 ms), at 44.1 kHz after
  925 and at 48 kHz after 973 ms. QEMU's HDA runs a stream fast until its
  own buffer is half full, hence the missing 70 ms.
  `AC97WDM.SYS` gives its frame as one period now, so RECTEST on
  `wdmrec.img` fails (check 84) with the old PortCls.

Installed from the full pack by `scripts/drvcheck.sh hda`, SNDTEST and
DSTEST pass (one-shot 392 ms). ES1370 (corrected QEMU model) passes the
same way. The Sound Blaster 16, WSS, AC'97, native driver, PC speaker and
AC97WDM runs of `scripts/test-qemu.sh` pass.

## WavePci playback (Vinyl AC'97) on QEMU

The driver pack's `[SND]_via_vinyl_ac97` (`VINYL97.SYS`, WDM, WavePci;
EXTRA 71694ea) on QEMU 8.2 `-device AC97`, on win98rw (Pentium MMX image,
`DRVINST /F /A`) and on Windows 98 SE (New Hardware wizard, same INF).
`KSPOS` writes to the driver's pin directly on both, without WINMM or
KMixer, and QEMU's `wav` backend records the codec.

**QEMU's Run bit.** On the ICH's bus master the control register's Run bit
is a level: 1 runs, 0 pauses. QEMU's `hw/audio/ac97.c` (8.2.2, and master
in December 2026) instead moves to the next descriptor at every write
with the bit set, also when the engine is already running, and drops the
rest of the buffer when it resumes from a pause. Vinyl writes the register
again after each buffer it adds, so on stock QEMU buffers are skipped,
writes end early and sound is lost **on any guest**. For the check, the
write of a set Run bit has to do nothing while the engine runs, and only
clear "DMA halted" and start the voice when it resumes with samples left.
The patch is in the private helpers repository (`templates/qemu/vinyl`).
SNDTEST and DSTEST pass on stock QEMU with WINMM's own AC'97 driver and
with AC97WDM.

| KSPOS | Windows 98 SE | win98rw before | win98rw now |
|---|---|---|---|
| four 20 ms writes in PAUSE: `PlayOffset` | 0 | 15360 (all sent) | 0 |
| `WriteOffset` right after RUN | 15360 | 0 | 15360 |
| 25 writes of 20 ms, stock QEMU | 236 ms | 81 ms | 70 ms |
| 25 writes of 20 ms, fixed QEMU | 508 ms | | 494 ms |
| 5 writes after running dry, fixed QEMU | 101 ms | | 101 ms |
| 10 writes after STOP and RUN, fixed QEMU | 204 ms | | 200 ms |
| 6 writes of 100 ms, fixed QEMU | 603 ms | | 603 ms |
| STOP with four queued | all end, error 995, position 0 | the 4 stay pending | all end, error 995, position 0 |

On the fixed QEMU both recordings hold every write once and in order,
960 frames for each 20 ms and 4800 for each 100 ms one. The level differs
by the master volume win98rw sets.

win98rw with Vinyl (`/T`, Pentium MMX and Pentium III):

| | stock QEMU | fixed QEMU |
|---|---|---|
| `SNDTEST` | FAIL 36 | PASS |
| `DSTEST` | FAIL 29 | PASS |
| `KSPOS /T` | not checked | PASS |
| `RECTEST /R` | FAIL 84 | PASS (before: FAIL 85, silence) |

SNDTEST and DSTEST also pass on the fixed QEMU with the old PortCls:
WINMM waits for the sound itself, so only KSPOS and RECTEST show the pin's
faults. HDA.SYS and AC97WDM (WaveCyclic) pass SNDTEST and DSTEST on stock
QEMU as before; HDA three times each with the old and new `PORTCLS.SYS`.

In CI, `KSPOS /T /L` checks the port on `wdmsnd.img` through AC97WDM's
hardware-less [PciLoop](../WDM.md#sound). It needs neither the pack nor a
changed QEMU.

## DirectSound

`W32RUN DSTEST` checks our `DSOUND.DLL` on the same card: the primary
buffer and its format, secondary buffers, mixing two buffers, frequency,
volume and pan, duplicates, streaming through the write cursor, 3D
buffers and the listener. You hear in sequence: about 0.6 s of a 440 Hz
tone, 0.5 s of a 440 + 1500 Hz chord, 0.5 s of an 880 Hz tone (the same
data at double frequency), 0.7 s of a 2000 Hz tone and 0.3 s of a
1200 Hz tone. Expect `DSTEST: PASS`. While DirectSound holds the card,
`waveOutOpen` from another program gets `MMSYSERR_ALLOCATED`, as in
Windows 98 without a DirectSound driver.

At the end DSTEST measures the mixer (no card needed): lines
`DSTEST: mixer, 16 voices at 22050 Hz, ms per s N` for 16 and 32 voices
at 22 and 44 kHz give the milliseconds of CPU one second of sound takes
(100 is 10 % of the CPU). On a CPU with MMX each line is followed by
`the same with the integer kernels`, and both kernels must make the same
sound. `SET W98RW_DSCPU=pentium` (or `486`) forces the integer kernels;
the log shows the choice as `dsound: mixer MMX`.

On real hardware (70CT, Z505LE, C1VP/C1MW, 20CT), please send the
`DSTEST: mixer` lines: they show what the MMX kernels gain on a real
Pentium MMX and Crusoe, which `-icount` in QEMU does not model
([directx/dsound.md](../directx/dsound.md)).

### DirectSound on a sound VxD

For [G09c](../plan/vxd.md#g09-directsound-vxd), use the G09b machine
(86Box, Pentium MMX, ES1688 at 220h, IRQ 7, DMA 1) and a scratch disk
with the ESS driver installed. Set `W98RW_SOUND=native` and run
`W32RUN C:\TESTS\DSTEST.EXE /H`. Expect `DSTEST: driver dsound`,
`DSTEST: PASS` and a kernel line `dsound: VxD 33f6 primary 32768 bytes`.
The switch requires a hardware primary, checks pause and restart at
`DSSCL_WRITEPRIMARY`, then runs the usual mixing, streaming and
reopen tests. A missing card or fallback to wave headers fails this run.

The ES1688 run passed at 22050 Hz, stereo, 16 bits. The play cursor
moved 52 times in 0.6 s, the stream wrapped and the one-shot ended in
385 ms. The 86Box recording (OpenAL Soft wave output, converted from
extensible PCM to ordinary 16-bit PCM) passed the five tone checks
in `scripts/wavcheck.py` with `440:400 440+1500:300 880:300 2000:450
1200:200`. This tests the DirectSound primary; waveOut is below.

### Deferred 3D settings and focus against Windows 98 SE

F07 and F08, 24 December 2026. `DSPROBE.EXE` (`tools/dsprobe/`) runs on
both systems. `/3` makes 3D settings with both apply flags around commits,
`/F` moves the foreground between its windows and another process, `/G`
covers another thread, unset levels and the written primary. The log is
`C:\DSPROBE.LOG`; `tools/dsprobe/steps.py LOG WAV HZ,...` finds the
level of each tone in QEMU's recording for every step of it. Windows 98
SE with DirectX 8.1 and its own SB16 driver against win98rw, both on QEMU
8.2 with `-cpu pentium,mmx=on -device sb16`.

With `/3` the return values and getters are the same in every step, and
so is the side on which the tone is heard:

| Step | Getters | Heard |
|---|---|---|
| position deferred | old | old |
| then `CommitDeferredSettings` | new | new |
| another commit after an immediate position | unchanged | unchanged |
| position deferred, another one immediate | the immediate one | the immediate one |
| then the commit | the deferred one | the deferred one |
| position deferred, minimum distance immediate | old position | old position |
| all parameters deferred, position immediate, commit | the deferred ones | the deferred ones |
| position deferred, all parameters immediate, commit | the deferred position | the deferred position |
| position deferred, `Stop`, `Play` | old | old |
| duplicate of a buffer with a deferred position, commit | the duplicate keeps the old one | |
| listener position or rolloff deferred, commit | old, then new | old, then new |

The levels differ, because the [3D model](../directx/dsound.md#the-mixer)
is ours: straight ahead at the minimum distance SE plays a tone at 57 % of
its amplitude and win98rw at 100 %, at three times the distance 19 % and
33 % on the near side.

With `/F` and `/G` the buffers are heard in the same steps:

| In front | Default | `GLOBALFOCUS` | `STICKYFOCUS` |
|---|---|---|---|
| the window of `SetCooperativeLevel`, or another of its thread | heard | heard | heard |
| that window minimized, another of its thread | heard | heard | heard |
| a window of another thread of the program | silent | heard | heard |
| another process | silent | heard | heard |
| another process with DirectSound at a level | silent | heard | silent |
| the window that a second object of the program named | silent | heard | silent |
| any, with the desktop as the window | silent | heard | heard |

In all of them the status stays 5 (playing, looping), the cursor moves and
the notifications come. SE needs up to about 0.4 s to follow a switch,
win98rw follows with the mixer's lead. The primary at
`DSSCL_WRITEPRIMARY` is lost with the foreground on both and needs
`Restore` and `Play` afterwards.

### Two programs with DirectSound against Windows 98 SE

F08, 25 December 2026, the same machines as above. `DSPROBE /T` runs
DirectSound in two processes, A and C, each with a default and a
`GLOBALFOCUS` buffer of its own tones; `/S` runs DirectSound next to
`waveOut`. The sticky buffers are from `/F`, where C opens DirectSound
too. Both systems give the same return values and buffer states in every
step, and the same tones are heard:

| In front | A default | A global | A sticky | C default | C global |
|---|---|---|---|---|---|
| A | heard | heard | heard | silent | heard |
| C | silent | heard | silent | heard | heard |
| C at `DSSCL_WRITEPRIMARY` | lost | lost | | lost | lost |

| Step | Windows 98 SE and win98rw |
|---|---|
| `DirectSoundCreate` in C while A plays | `DS_OK`, both are heard |
| `SetFormat` in the background | `DS_OK`; the card changes when the program comes to the front |
| primary `GetFormat` | each program's own format |
| primary `SetVolume` | one volume for both |
| `DSSCL_EXCLUSIVE` | the same as `DSSCL_PRIORITY` |
| C leaves the front at `DSSCL_WRITEPRIMARY` | its primary is lost; A's buffers play after `Restore` and `Play` |
| C comes back, before its own `Restore` | A's buffers are lost again |
| one of them releases its object or ends | the other plays on |
| `waveOutOpen` while any program has a DirectSound object, also a stopped one | `MMSYSERR_ALLOCATED`; 0 after the release |
| `DirectSoundCreate` while any program has a wave device open | `DSERR_ALLOCATED` |

What differs: the primary's status and its default format
([dsound.md](../directx/dsound.md#deferred-3d-settings-and-focus)), the
`GetCaps` flags (SE 4Fh, win98rw F1Fh) and the primary volume at the
start, which SE reads from the card's mixer (-600) and win98rw starts at 0.

`/T` gave the same on win98rw with AC'97, AC'97 through
`AC97WDM.SYS`, `W16SND.DRV` by wave headers (log only, it has no sound)
and SE's `SB16SND.DRV` with the primary of `SB16.VXD`. With the last,
also DSTEST `/H` passes. `AC97WDM.SYS` plays 48000 Hz only, so there is
no change of format there.

The cost on the 486 profile (`-icount shift=5`, 22050 Hz 16-bit stereo,
Sound Blaster 16), as the share of the CPU a busy loop loses:

| | Before | Now |
|---|---|---|
| one program, no buffer playing | 11.0 % | 11.3 % |
| one program, 4 buffers | 13.9 % | 14.0 % |
| the same, and a second program without a playing buffer | | 15.1 % |
| the same, and a second program with 4 buffers | | 22.7 % |

`DSOUND.DLL` takes 2.7 KB more in a process and `WINMM.DLL` 3.5 KB more
once.

Two games were run with it on QEMU (P-MMX build, 64 MiB, `-vga std`,
Sound Blaster 16), and their sound read from the recording:

| Game | Run | Sound |
|---|---|---|
| Quake II 3.24, software renderer | the first level, Alt+Tab away and back (7 rounds), `quit`, a second start, away and back again | silent 0.6 to 0.8 s after Alt+Tab, as before the change, and back with the game each time |
| the same with `s_primary 1`, where the game writes the primary buffer | the same | the same: the game restores its primary buffer when it comes back |
| Carmageddon 2, `CARMA2_SW.EXE` | the film, a race, the menus, Alt+Tab in the film and in the race, Quit, a second start | silent while away, back in the race and the menus |

With a second program that plays a 3000 Hz `GLOBALFOCUS` tone, both are
heard during Quake II, and the tone alone while the game is minimized and
after it has ended. With `s_primary 1` the tone stops while the game is in
front and plays again each time the game is left.

### Three more cards against Windows 98 SE

CM8338, SBPCI128 (ES1371) and CS4236B with their pack drivers, in 86Box
(master 116690a, Pentium MMX), the same virtual machine for Windows 98 SE
and win98rw (P-MMX build). `DSCURS`, a probe in the private helpers
repository (`templates/cloud86box/dscurs`), times 300 ms sounds
(DirectSound: 11025 Hz, 8-bit mono) from the call to the end. Times in
ms; "before" is DirectSound over the wave driver's queue.

| | CM8338: SE | before | now | SBPCI128: SE | before | now | CS4236B: SE | before | now |
|---|---|---|---|---|---|---|---|---|---|
| DirectSound one-shot | 378 | 650–689 | 364–387 | 299–309 | 608–678 | 343–371 | 377–378 | 506–555 | 362–386 |
| Primary, bytes | 24576 | 65536 | 24576 | 32768 | 65536 | 32768 | 24576 | 65536 | 24576 |
| Primary formats | 22050/16/2 only | all | 22050/16/2 only | all | all | all | all | all | all |
| waveOut 300 ms, 22050/16/1 | 314 | 331 | the same | 325 | 333 | the same | 302 | 353 | the same |
| waveOut 300 ms, 11025/8/1 | 313 | 377 | the same | 314 | 440 | the same | 346 | 396 | the same |
| waveOut 500 ms, 44100/16/2 | 565 | 568 | the same | 567 | 564 | the same | 551 | 553 | the same |

All of SE's numbers come from the driver's own DirectSound, too. What
still differs:

- SBPCI128 plays secondary buffers in hardware on SE (32 of them), so a
  sound starts at once. Ours were mixed into the primary, 45 to 65 ms
  ahead of the play cursor; [now](#hardware-buffers-against-windows-98-se)
  they are the driver's, too.
- `WOM_DONE` of short 8-bit sounds at 11025 Hz comes 50 to 126 ms later
  than on SE. #680 brought it back to SE's times in most cases; the sound
  itself had a gap then, [see below](#es1688-waveout-against-windows-98-se).

### Hardware buffers against Windows 98 SE

27 December 2026. `DSHWPROB.EXE` (`tools/dshwprob/`, log `C:\DSHWPROB.LOG`)
runs on Windows 98 SE and win98rw and shows what a card's driver gives: the
capabilities, where each kind of buffer lands, how many there are, when a
300 ms sound starts and ends, the cursors, and what calls and playing
buffers cost. 86Box, Pentium MMX, the pack drivers of SBPCI128 (ES1371) and
Yamaha DS-XG (YMF744), the same machine for both systems. "Before" is
the software mixer.

| | SBPCI128: SE | before | now | DS-XG: SE | before | now |
|---|---|---|---|---|---|---|
| Hardware voices, most and free | 32, 31 | none | 32, 31 | 22, 20 | none | 22, 20 |
| First move of the cursor, ms | 3.5–8.5 | 29–39 | 2.2–6.7 | 11.5–15.7 | 29–39 | 11.8–15.9 |
| End of a 300 ms sound, ms | 301–308 | 339 | 300–305 | 310–313 | 339 | 309–314 |
| Write cursor ahead, 11025/8 and 22050/16, bytes | 216, 866 | | 216, 866 | 110, 442 | | 110, 442 |
| 40 `Play`, µs | 795 | 605 | 878 | 1765 | 605 | 1455 |
| 40 `GetCurrentPosition`, µs | 626 | 644 | 376 | 730 | 644 | 504 |
| CPU left of 1000 with 8 buffers | 985 | 987 | 989 | 990 | 988 | 994 |
| CPU left of 1000 with 32 buffers | 962 | 960 | 961 | 972 | 962 | 966 |

"Before" for calls and CPU is `DSBCAPS_LOCSOFTWARE` on the new build. The
[rules](../directx/dsound.md#hardware-buffers) for where a buffer lands are the
same on both systems with both cards. SE was also measured with a Vortex 2
(96 voices, 76 free): the same rules, a sound starts after 1.2 to 1.9 ms.
Its driver does not register a DirectSound driver on win98rw yet, so sounds
are mixed in software there.

Sound recorded from 86Box on both cards: left, right, -12 dB, 8 and 16 bits,
double frequency, and a hardware buffer together with a software one at the
same level are all as they should be. Quake II (22050 Hz) and Unreal Gold
with SBPCI128 (also with its `Use3dHardware=True`) look alike on both systems
and their recordings have no gap.
StarCraft was not run: [a check for the laptop](../plan/hardware.md#checks-waiting-for-a-laptop).

`W32RUN DSHWTEST /T` tests the same in CI on `native.img` with a driver of
ours ([tests](../directx/dsound.md#tests)); expect
`DSHWTEST: memory of the driver's: PASS` and `DSHWTEST: PASS`.

### 3D levels

27 December 2026, SBPCI128 in 86Box. A 500 Hz tone was recorded at places
around the listener, in dB against the same tone in a buffer without 3D. SE's
driver does 3D itself in hardware buffers; ours are the levels of `ds3d.c`.
The louder and the other side:

| Place | Mixer: SE | now | Hardware: SE | now |
|---|---|---|---|---|
| 1 m ahead | -4.9 | -4.9 | 0 | 0 |
| 1 m, 15° to the right | -4.9, -8.8 | -4.9, -8.8 | 0, -3.2 | 0, -2.2 |
| 30° | -4.9, -14.0 | -4.9, -14.0 | 0, -7.1 | 0, -6.1 |
| 45° | -4.9, -21.0 | -4.9, -21.0 | 0, -12.1 | 0, -10.4 |
| 60° | -4.9, -30.8 | -4.9, -31.2 | 0, -19.2 | 0, -17.4 |
| 90° | -4.9, silent | -4.9, silent | 0, silent | 0, silent |
| 2 m ahead | -10.9 | -10.9 | -4.9 | -6.1 |
| 8 m ahead | -22.9 | -23.0 | -16.0 | -18.2 |
| 32 m ahead | -32.6 | -35.3 | -27.8 | -30.4 |

Before, the mixer had the levels of the hardware column, and a program that
never made a primary buffer heard its 3D sounds without place or distance.
DSTEST check 103 looks at both. SE's driver also takes high tones down
behind the listener (3000 Hz by 21 dB); ours does not. Both kinds of
buffer are 3 dB louder here than on SE with this card, from its mixer's
setting.

### ES1688 waveOut against Windows 98 SE

ES1688.DRV on 86Box (master 3053ce7, 56A5 board, Pentium MMX 200, Rage
Pro PCI, ES1688 at 220h, IRQ 7, DMA 1), 23 December 2026, the same virtual
machine for both systems. On SE (QuickInstall) the driver came in through
the registry (an `Enum\Root\*ESS1681` node with a forced configuration),
on win98rw through DRVINST. `ESSWAVE` (private helpers repository,
`templates/cloud86box/es1688`) plays 0.5 s, pauses and restarts a 1 s
sound, resets one and plays a loop of 3 x 100 ms, in five formats.
Milliseconds, SE / win98rw:

| | 22050/16/1 | 11025/8/2 | 11025/8/1 | 44100/16/2 | 8000/8/1 |
|---|---|---|---|---|---|
| 0.5 s: `WHDR_DONE` after | 884 (first sound) / 625 | 623 / 624 | 623 / 624 | 625 / 625 | 566 / 629 |
| loop 3 x 100 ms | 374 / 375 | 374 / 375 | 374 / 437 | 375 / 377 | 377 / 440 |
| position moves again after `waveOutRestart` | 75–100 / 75–100 | 75 / 75–100 | 75 / 75–100 | 77 / 76 | at once / 75 |

- The byte and sample counts after a sound, `waveOutPause` and
  `waveOutReset` agree. `waveOutGetPosition` with `TIME_MS` gives
  milliseconds here and the driver's samples (`TIME_SAMPLES`) on SE, which
  the API allows; so SNDTEST /W stops at check 33 on SE.
- SNDTEST /W stops at check 44 here: the position stands still for 75 ms
  after `waveOutRestart`, on SE too, and the test looks after 60.
- 86Box's recording showed one fault of ours: the last 20 to 30 ms of a
  sound came after a gap of 10 to 20 ms, on SBPCI128 and Solo-1 too. The
  driver fills blocks of 125 ms up to 250 ms ahead, and WINMM held back
  the short last piece until half its headers were free. It goes out now
  when the program has written nothing for 20 ms; every sound is whole
  (500, 200 + 690 and 130 + 300 ms, as recorded on SE).

### The cost of DirectSound calls against Windows 98 SE

26 December 2026. `DSCOST.EXE` (`tools/dscost/`) runs on Windows 98 SE and
win98rw and measures what games call in their loops: `/C` the time of each
call, `/V` the share of the processor that is gone while 0 to 32 buffers
play, `/M` the same for notes of the DirectMusic synthesizer. The log is
`C:\DSCOST.LOG`. Both systems ran on QEMU 8.2 as a Pentium MMX of 125 MIPS
(`-cpu pentium,mmx=on -icount shift=3,sleep=off -rtc clock=vm`, 64 MiB)
with a Sound Blaster 16, SE with its own driver. The numbers count
instructions, so they repeat; memory and the longer instructions of a
real processor are not in them.

A call, in microseconds, while eight other buffers play in a loop and the
buffer itself plays too. "Before" is main at `0206b85`:

| Call | Before | Now | SE |
|---|---|---|---|
| `Lock` + `Unlock`, 2 KB | 35.0 | 7.2 | 40.3 |
| `GetCurrentPosition` | 35.4 | 5.6 | 18.2 |
| `GetStatus` | 32.8 | 5.3 | 10.2 |
| `Play` while it plays | 64.2 | 5.4 | 12.6 |
| `SetCurrentPosition`, `Play`, `Stop` | 127.0 | 16.5 | 77.4 |
| `SetFrequency` | 32.7 | 1.2 | 18.1 |
| `SetCurrentPosition` | 32.8 | 5.4 | 17.3 |

Those that were faster than SE before have not changed. Alone and
stopped: `SetVolume` 0.3 (SE 11.0), `SetPan` 0.3 (11.0), 3D `SetPosition`
2.4 (21.7), `DuplicateSoundBuffer` and `Release` 12.2 (247),
`CreateSoundBuffer` and `Release` 68 (437).

The share of the processor in per cent, 22 kHz 16-bit stereo primary unless
the row says 44 kHz:

| Buffers | Number | Before | Now | SE |
|---|---|---|---|---|
| none playing | 0 | 0.39 | 0.15 | 0.02 |
| 22 kHz 16-bit mono | 1 | 0.73 | 0.47 | 0.28 |
| | 4 | 1.64 | 0.89 | 0.66 |
| | 16 | 5.61 | 2.46 | 2.19 |
| | 32 | 10.96 | 4.50 | 4.22 |
| 11 kHz 8-bit mono | 1 | 0.88 | 0.53 | 0.74 |
| | 4 | 2.44 | 0.84 | 1.06 |
| | 16 | 8.35 | 1.96 | 2.16 |
| | 32 | 16.48 | 3.36 | 3.55 |
| 22 kHz 16-bit stereo, full volume | 8 | 2.33 | 1.57 | 1.03 |
| 22 kHz 8-bit mono, full volume | 8 | 3.26 | 1.57 | 2.05 |
| 44 kHz 16-bit stereo | 8 | 3.77 | 1.91 | 2.69 |
| 22 kHz 16-bit mono, 44 kHz primary | 8 | 6.47 | 2.12 | 2.49 |
| 44 kHz 16-bit stereo, 44 kHz primary | 8 | 4.02 | 2.87 | 2.04 |

SE is still ahead with buffers at the card's own rate, most with stereo.
Both systems interpolate linearly (an 11 kHz tone leaves the same image at
-9 dB) and add up wider than 16 bits: two full-scale tones and a third
that takes one of them away give a clean tone in any order.

Notes of program 80 of SE's `GM.DLS` (the file is not in the repository;
as `C:\DSCOST.DLS` DSCOST plays it on both), 22 kHz stereo, in per cent:

| Notes | Before | Now | SE | SE with reverb |
|---|---|---|---|---|
| 0 | 2.23 | 1.42 | 2.97 | 9.18 |
| 1 | 3.18 | 2.07 | 3.53 | 9.77 |
| 16 | 18.51 | 9.77 | 11.65 | 17.57 |
| 32 | 33.20 | 18.25 | 20.27 | 26.47 |

Both win98rw columns predate [synthesizer reverb](../directx/dmusic.md#testing).
They measure the dry mix. After `Stop` a voice could stay on for ever,
silent, because its ramp down ended a little above zero. It ends now.

## Recording

QEMU can only record through AC'97, so the other chips need the laptops.

- `W32RUN RECTEST` checks the input device, a `waveIn` stream and a
  DirectSound capture buffer without recording; expect `RECTEST: PASS`
  and a line `RECTEST: input <chip> Wave In`.
- `W32RUN RECTEST /P` records 3 seconds from the microphone (say
  something) and plays them back; you should hear yourself. The line
  `peak (of 32767)` says how loud the recording was: near 0 means the
  input was silent (a muted or other input on that chip).

Please send the log and whether you heard the recording, for each laptop
with sound: 70CT (OPL3-SA, WSS), C1X (ESS), Z505LE and C1VP/C1MW (DS-XG
in SB mode), U100, tc1100 and the other AC'97 ones. The Sound Blaster,
ESS and WSS chips cannot play and record at once: on them a recording
while something plays gets `MMSYSERR_ALLOCATED`.

## DirectMusic

`W32RUN DMTEST` lists the DirectMusic ports, loads a MIDI file and a DLS
collection from memory and plays them through the performance
([directx/dmusic.md](../directx/dmusic.md)). You hear: about 0.6 s of D5 on
a flute-like tone (587 Hz) from the software synthesizer, 0.6 s of a
1837 Hz sine (the DLS instrument), then 0.6 s of D5 on the FM chip. It
prints the length of the first segment (about 8496000, in 100 ns units:
0.6 s at 120 beats a minute and 0.25 s at 240) and the synthesizer's CPU
load in hundredths of a per cent. Expect `DMTEST: PASS`; without an FM chip
it says its FM checks were skipped.

`SET W98RW_DMPORT=synth` (or `fm`, `mpu`) chooses the default port;
without it the synthesizer is the default on CPUs with MMX and the FM
chip below. `SET W98RW_DMLATENCY=80` sets how far ahead (20–400 ms) the
synthesizer writes into its DirectSound buffer.

On the laptops (QEMU's CPU speed says nothing here):

- [ ] Libretto 70CT, VAIO C1X, Z505 (and the 20CT for the FM part): run
  `W32RUN DMTEST` and send the `CPU load` line. You should hear both
  synthesizer notes clean (no crackle) and the FM note.
- [ ] The same with `SET W98RW_DMLATENCY=40`: still no crackle?
- [ ] If Windows 98's `GM.DLS` is on the disk and the registry's
  `GMFilePath` names it, a game's MIDI music should sound with those
  instruments, not the built-in set.
