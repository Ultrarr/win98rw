# Manual testing

## Where to get the images

Every build in GitHub Actions publishes the `win98rw-images` artifact
(Actions tab → the run you want → Artifacts), and the same for the two
other CPU builds ([BUILD.md](BUILD.md)):

| Artifact | Build | Laptops |
|---|---|---|
| `win98rw-images` | 486 | Libretto 20CT; runs on all of them |
| `win98rw-images-pmmx` | Pentium MMX | Libretto 70CT, VAIO C1X |
| `win98rw-images-p2` | Pentium II/Crusoe | VAIO Z505, VAIO C1VP, C1MW, Flybook A33i; the secondary tier |

For real hardware there is a separate, smaller artifact with the system
disk alone: `win98rw-system`, `win98rw-system-pmmx` and
`win98rw-system-p2` (see "The system disk" below).

A build started on a CPU that is too old for it stops in the loader with
`This build of win98rw needs a CPU with ...` (exit code 9). The loader's
first line names the build. Each artifact contains:

- `system.img`: the system disk for real hardware and 86Box (see "The
  system disk" below);
- `interactive.img`: a 2.88 MB boot floppy with FreeDOS, FreeCOM, the
  `W98RW.COM` loader, the `W98RW.SYS` kernel, the `TESTVXD.VXD` test
  driver (loaded by `W98RW TESTVXD.VXD`), the Win32 part (`W32RUN.COM`,
  our system DLLs), the programs `SHELL`, `FM`, `CONTROL`, `REGEDIT`,
  `DOSPRMPT`, `DRVINST`, `NEWVM` and the tests. `AUTOEXEC.BAT` runs the
  DOS tests one by one (`V86TEST` … `SBTEST`),
  `SNDTEST`, `DSTEST` and finally the `SHELL` shell (see "Shell and programs"
  below). What each test checks: [STRUCTURE.md](STRUCTURE.md#tests);
- `test.img`: a 2.88 MB floppy for the automatic tests; not needed on
  real hardware. `interactive.img`
  lacks the files only the automatic tests need (CRTTEST, NLSTEST,
  W16TEST, W16HOST, REGTEST, RECTEST), the tests that do not depend on
  the hardware (CONTEST, DOSWTEST), DXTEST (on `video.img`) and Direct3D
  (`D3DIM.DLL`, D3DTEST, `D3D8.DLL`, D3D8TEST); video is on the test hard
  disk. The DLLs that Winamp and IrfanView need
  (`COMCTL32.DLL`, `COMDLG32.DLL`, `SHELL32.DLL`, `OLE32.DLL`,
  `VERSION.DLL`, `WSOCK32.DLL`, `WINSPOOL.DRV`) and `APPTEST.EXE` are on
  `test.img` only: to try the programs on a laptop, copy these DLLs next
  to `KERNEL32.DLL` (or next to the program);
- `input.img`: a 2.88 MB floppy with DirectInput and the joystick for
  86Box (on real hardware `C:\TESTS\DITEST` on the system disk does the
  same): `W98RW`, then
  `DITEST` showing the keys, the mouse and the joystick live until Esc,
  then the control panel's game controllers page (see "DirectInput and
  joysticks" below);
- `sound.img`: the sound tests alone, for the other sound chips QEMU
  has, and `rec.img`: `RECTEST /R`, recording from QEMU's AC'97 input. It starts the kernel with `W98RW /T /H`: `/H` makes the loader
  report a memory hole from 15 to 16 MiB, as some BIOSes have, and the
  log must say `mm: no memory from 00f00000 to 16 MiB`;
- `video.img`: GUITEST, DXTEST and D3DTEST for QEMU's Cirrus Logic card
  (`-vga cirrus`), with our chip driver, as the older Cirrus chips
  (`W98RW_ACCEL=compat`) and DirectDraw on the HEL (`W98RW_DDHAL=0`)
  ([directx/hal.md](directx/hal.md)), after KDRVTEST and ACCTEST
  (`scripts/cursorshot.py` checks the hardware cursor ACCTEST shows in
  a screenshot taken through the QEMU monitor), and OVLTEST with
  overlays drawn by the CPU (`W98RW_DDOVERLAY=soft`);
- `ati.img`: ACCTEST and D3DTEST for QEMU's ATI Radeon 7000
  (`-device ati-vga,model=rv100`), whose VGA BIOS has no 8-bit modes, so
  the desktop starts at 16 bits;
- `hd.img`: the hard disk for the automatic tests (C: with `HDTEST.COM`
  and `HDTEST.TXT`, `C:\FS` with `FSTEST.EXE` and `FSLOCK.COM`, `C:\D3D9` with `D3D9.DLL` and `D3D9TEST.EXE`, `C:\VIDEO` with the video DLLs, AVITEST, QZTEST, the `.AVI` files and `MPEG1.MPG`, and `C:\RM` with `D3DRM.DLL`, `D3DXOF.DLL` and
  `RMTEST.EXE`, too big for `test.img`); QEMU attaches it as a second
  drive. The kernel serves C: itself ([cleanroom/disk.md](cleanroom/disk.md));
  each run writes to a copy of the disk, and `fsck.fat -n` checks that
  copy's C: afterwards (`fsck.fat: C: is clean` in the log);
- `bench.img` and `bench-hd.img`: the floppy and the IDE disk of the
  speed measurements ([BENCH.md](BENCH.md)): DOS from the floppy, then
  `W98RW` and the shell from C:. Also the easiest pair to try programs of
  your own on: copy them to `bench-hd.img`;
- `logs/`: output of the automatic tests in QEMU.

The automatic tests run in QEMU 11.1 built from source
(`scripts/qemu.env`). For rare hangs:
`REPEAT=40 PROFILES=pentium3 bash scripts/test-qemu.sh` (`QEMU=` for
another binary to compare with, `LOGS=` for the log folder).

## The system disk

`system.img` is a hard disk image with the whole system, made to be
written to a CF or SD card in a CF/SD-to-IDE adapter (or to the laptop's
own hard disk) and booted directly: there is no install step. FreeDOS
starts, `AUTOEXEC.BAT` starts `W98RW` and then the desktop shell. Its
`Shut Down` returns to the DOS prompt.

Layout (one FAT16 partition, C:, label `WIN98RW`):

| Path | Contents |
|---|---|
| `C:\` | FreeDOS (`KERNEL.SYS`, `COMMAND.COM`), `FDCONFIG.SYS`, `AUTOEXEC.BAT` |
| `C:\WINDOWS` | `W98RW.COM`, `W98RW.SYS`, `W32RUN.COM`, `NEWVM.COM`, `KERNEL32.DLL` and all the system DLLs (DirectX, Direct3D 3 to 9, Retained Mode, DirectMusic, Video for Windows, DirectShow, the DLLs Winamp and IrfanView need), the programs `SHELL`, `FM`, `CONTROL`, `REGEDIT`, `DOSPRMPT`, `DRVINST`, the fonts, `SYSTEM.INI` and the registry (Russian, like `interactive.img`) |
| `C:\TESTS` | the tests worth running on a laptop: the DOS tests (`V86TEST` … `SBTEST`), `SNDTEST`, `DSTEST`, `RECTEST`, `DMTEST`, `DITEST`, `DXTEST`, `HALTEST`, `GUITEST`, `D3DTEST`, `D3D8TEST`, `D3D9TEST`, `RMTEST`, `AVITEST` and `QZTEST` with their video files, `W32TEST`, `APPTEST`, `COMTEST`, `W32PROBE` |

`C:\WINDOWS` and `C:\TESTS` are on the `PATH`, so a test runs from
anywhere as `W32RUN DXTEST` (Win32 programs) or `V86TEST` (DOS
programs); a Win32 program anywhere on the disk finds the system DLLs
next to `KERNEL32.DLL`. Programs of your own (Winamp, IrfanView, games)
go anywhere on C:. The shell's Start menu (`C:\WINDOWS\SHELL.INI`)
expects Winamp in `C:\PROGRA~1\WINAMP` and IrfanView in
`C:\PROGRA~1\IRFANV~1`.

**Size.** The image is about 120 MiB (243 cylinders of 16 heads x 63
sectors), about 116 MiB of it free. A card sold as 128 MB holds about
122 MiB, so it fits on any card from 128 MB up; the rest of a bigger card
stays unused. `make system SYSTEM_MB=n` makes another size (16 to 2047).
Keep it at most 500 on the Libretto 20CT and other BIOSes without LBA
(the INT 13h extensions): they reach only the first 504 MiB of a disk.

**Writing it.** The whole card is overwritten, partition table
included.

- Windows: [Win32 Disk Imager](https://sourceforge.net/projects/win32diskimager/)
  (pick `system.img`, the card's drive letter, Write) or
  [Rufus](https://rufus.ie/) (Device: the card; Boot selection:
  `system.img`, choose "DD image" if it asks). Rufus hides cards it
  takes for fixed disks: "Show advanced drive properties", "List USB
  hard drives".
- Linux: `sudo dd if=system.img of=/dev/sdX bs=1M conv=fsync status=progress`
  (`lsblk` shows which `/dev/sdX` is the card).
- macOS: `diskutil list`, `diskutil unmountDisk /dev/diskN`, then
  `sudo dd if=system.img of=/dev/rdiskN bs=1m`.

**On the laptop.** In the BIOS setup the IDE disk type should be "Auto"
(or "User" with the geometry the BIOS detects for the card); boot from
the hard disk. The image does not depend on the geometry the BIOS
chooses for the card: the boot record reads the partition by its LBA
start and gives the FreeDOS boot sector the BIOS's own geometry, and
FreeDOS goes by LBA too. On a BIOS whose geometry differs from 16 x 63
FreeDOS may print a warning about the partition's CHS values at start;
it is harmless.

**If it does not start.** `No active partition`, `Disk read error` or
`No boot sector` come from the boot record: send a photo. At FreeDOS's
`Starting FreeDOS` F5 skips `FDCONFIG.SYS` and `AUTOEXEC.BAT` and F8
asks about each line. If `W98RW` refuses to start (a build for a newer
CPU, too little memory), the DOS prompt stays; `C:\WINDOWS\W98RW` can be
started by hand.

**86Box.** In the machine's settings, Storage, Hard disks: Add, Existing,
`system.img` on IDE channel 0:0, with 63 sectors, 16 heads and 243
cylinders (the default size; for another `SYSTEM_MB` the build prints
the cylinders). Remove the floppy image so the BIOS boots from C:.

**QEMU.** `qemu-system-i386 -cpu pentium3 -m 64 -hda build/system.img`.
`scripts/test-qemu.sh` boots it on the 486 and Pentium III profiles and
once with the geometry of a CF card (8 heads x 32 sectors) on a BIOS
without the INT 13h extensions; the screenshots are in `logs/`
(`system-*.png`). The `system-tests` run starts the tests in `C:\TESTS`
from the disk.

## 86Box

1. Create a machine with a 3.5" 2.88 MB floppy drive (and drive A: set
   to 2.88 MB in the BIOS setup) and the processor and memory of the
   laptop being tested. EMM386/JemmEx are not needed.
2. Insert `interactive.img` into the drive and boot from it.
3. Expected output: `RESULT: PASS` from the loader, then `V86TEST: PASS`,
   `XMSTEST: PASS`, `PICTEST: PASS`, `DPMITEST: PASS`, `VMTEST: PASS` and
   `VXDTEST: PASS` (during VMTEST the screen switches to the second VM
   for a second and back). Without the `BLASTER` variable `SBTEST`
   prints `SBTEST: SKIP`. After that DOS is already running under our
   kernel: try `DIR`, run a couple of DOS programs, press some keys. If
   something hangs or a red `win98rw PANIC` line appears on the screen,
   send a photo.

## Several DOS machines

The floppy has `NEWVM.COM`. `NEWVM` without arguments starts a second
command shell in a new VM and shows its screen; `NEWVM command` runs the
command in a new VM in the background. Ctrl+Alt+F1 … F8 switch the screen
and keyboard between VM 1 … 8; `EXIT` in the second shell closes the VM.
What to check: `DIR`, `VER`, `TYPE` work in both shells, `CD` in one VM
does not change the current directory in the other, after `EXIT` the
screen returns to VM 1. Switching works only between VMs in text mode;
DOS/4GW programs still run only in VM 1.

## Sound Blaster 16

In 86Box add a Sound Blaster 16 sound card (port 220h, IRQ 5, DMA 1 and
5), boot from `interactive.img` and after the tests run

    SET BLASTER=A220 I5 D1 H5 P330 T6
    SBTEST
    SBTEST /V

Expect `SBTEST: PASS` both times (with `/V` the test runs in a new VM).
SBTEST checks only SB16-compatible cards (DSP 4.xx): on the laptops' ESS
AudioDrive and OPL3-SA it stops with code 2. With the Windows 98
`SB16.VXD` driver (only from your own copy of Windows 98; we do not put
it on the floppy): `W98RW SB16.VXD`, then `SBTEST /V`.

## Sound in Win32 programs (WINMM)

`W32RUN SNDTEST` on `interactive.img` checks our `WINMM.DLL`: timers
(`timeGetTime`, `timeSetEvent`), `waveOut` sound output, `PlaySound`, the
mixer and `mmio`. WINMM looks for a card in this order:

| Chip | Laptops | How it is found | In QEMU |
|---|---|---|---|
| AC'97 on Intel ICH, SiS 7012, nVidia nForce, AMD 768/8111 | Libretto U100, tc1100 | by PCI | `-device AC97` |
| WSS: AD1848, CS4231, OPL3-SA2/SA3 (YMF711/715/719) | Libretto 70CT | codec at 530h/604h/E80h/F40h (+4); IRQ and DMA are found by a trial playback or set with `SET W98RW_WSS=A530 I5 D1` | `-device cs4231a` |
| ESS AudioDrive ES688/ES1688/ES18xx in native mode | VAIO C1X (ES1879) | like a Sound Blaster, plus identification with command E7h | none |
| Yamaha DS-XG (YMF724–754) in SB Pro mode | Z505LE, C1VP | by PCI, if legacy audio is enabled in the BIOS | none |
| Sound Blaster 2.0/Pro/16 | — | `BLASTER` or 220h | `-device sb16` |
| PC speaker | Libretto 20CT (no sound chip) | always, when nothing above answers | `-machine pcspk-audiodev=...` (tones only, see below) |

`SET W98RW_SOUND=sb` (or `wss`, `ac97`, `spk`, `none`) selects the driver
explicitly; `SET W98RW_AC97=48` forbids variable rate on the AC'97 codec
(if it is broken there: then WINMM and DirectSound convert everything to
48 kHz themselves). The kernel log shows what was found: `winmm: Crystal
CS4231 codec at 534, IRQ 9, DMA 3`, `winmm: Intel ICH4 AC'97 at ...` and
so on.

A Sound Blaster needs the `BLASTER` variable, as above. The program plays
in sequence: 0.5 s of a 1000 Hz tone, then about 0.8 s of a 500 Hz tone
(with a pause and a repeat) and about 0.6 s of a 750 Hz tone; there must
be no clicks or gaps. Expect `SNDTEST: PASS`; without a card,
`no sound card, wave checks skipped`. The card and its IRQ show up in the
kernel log as `winmm: Sound Blaster ...` and
`kdrv: IRQ 5 taken by a ring-3 driver`.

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

Then SNDTEST checks music the way games play it. Through a MIDI stream
(`midiStream*`) a G5 plays for 0.5 s and an A5 for 0.5 s at double
tempo. Through the MCI sequencer SNDTEST writes a small SNDTEST.MID to
disk (format 1, two tracks) and plays it with the commands
`open ... type sequencer alias tune`, `play tune wait`: an E6, 0.6 s. The
log shows `SNDTEST: MIDI stream and MCI sequencer played`. The sequencer
reads .MID files of format 0 and 1 and RIFF RMID. MCI `waveaudio` plays
PCM .WAV files: after PlaySound SNDTEST writes SNDTEST.WAV and plays it
with `play SNDTEST.WAV wait` (the command opens the file itself), then
again from the middle: 0.4 s and 0.2 s of a 1400 Hz tone, and the log
shows `SNDTEST: MCI wave audio played`. AVI files play through the `avivideo`
driver (see Video below); CD audio through MCI is not installed yet.

### PC speaker

Without a sound chip (the Libretto 20CT, or 86Box's `libretto-20ct.cfg`
profile with `sndcard = none`) WINMM plays through the PC speaker. Wave
sound and DirectSound play as 8-bit mono up to 18643 Hz: louder sources
are converted down, 22 and 44 kHz to 16 kHz. The speaker is driven by
pulse width (`kernel/pcspk.c`): while sound plays, the timer interrupts
18643 times a second and each tick sets the speaker's duty cycle to the
next sample. That costs processor time while something plays (on a
486 DX4/75 we expect about a tenth) and nothing otherwise.
`SET W98RW_PCSPK=80` lowers the carrier to 14915 Hz (fewer interrupts;
40 to 149 PIT counts a tick, 64 by default), `SET W98RW_PCSPK=0` turns
the speaker off as a sound device. The kernel log shows
`pcspk: 11025 Hz samples on a 18643 Hz carrier` when a sound starts.

MIDI without an FM synthesizer goes to the speaker too: one note at a
time as a square wave (`PC Speaker MIDI`, drums left out), while no wave
sound plays. `Beep(hz, ms)` plays its tone; `MessageBeep` plays the
event's sound from the sound scheme if there is one, else a short beep.

On the speaker SNDTEST plays the same tones as on a card (the volume is
lower and there is some hiss), then a silent stretch of 7 s in which it
prints `processor taken by the speaker's samples, percent N` (a rough
measure: the share of a busy loop lost while the speaker ticks; please
send us the number from the 20CT or from 86Box) and checks the clock
against the RTC, then a 1500 Hz Beep (0.3 s), A4, C6 over it and A4
again on the MIDI device, and the MIDI stream and sequencer tunes.

In QEMU the speaker (`pcspk`) plays only square waves, so the samples
cannot be heard there. `scripts/test-qemu.sh` boots `sound.img` without
a sound chip on the 486 and Pentium III profiles. `sound.img` sets
`W98RW_PCSPKTAP=9000`, so the kernel copies the first 9000 counts of each
sound (about half a second) to its log as `pcspk tap:` lines (vendor API
40Bh); `scripts/pcspk2wav.py` makes a WAVE file of them and `wavcheck.py`
checks it. QEMU's own recording has the Beep and the MIDI notes. QEMU
drops some of the 18643 ticks a second, so there the speaker plays a
little slow (the clock is kept right by the RTC). In 86Box the samples
can be heard: it emulates the speaker's output as it is.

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
([directx/dsound.md](directx/dsound.md)).

## Recording

QEMU can only record through AC'97, so the other chips need the laptops.
`RECTEST.EXE` is on `test.img` only: copy it with mtools
(`mcopy -i test.img ::RECTEST.EXE .`) next to `KERNEL32.DLL` on a disk
the laptop sees. Then:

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

`W32RUN DMTEST` (`sound.img`, with `DMUSIC.DLL`, `DMSYNTH.DLL`,
`DMIME.DLL`, `DMLOADER.DLL`) lists the DirectMusic ports, loads a MIDI
file and a DLS collection from memory and plays them through the
performance ([directx/dmusic.md](directx/dmusic.md)). You hear: about
0.6 s of D5 on a flute-like tone (587 Hz) from the software synthesizer,
0.6 s of a 1837 Hz sine (the DLS instrument), then 0.6 s of D5 on the FM
chip. It prints the length of the first segment (about 8496000, in
100 ns units: 0.6 s at 120 beats a minute and 0.25 s at 240) and the
synthesizer's CPU load in tenths of a per cent. Expect `DMTEST: PASS`;
without an FM chip it says its FM checks were skipped.

`SET W98RW_DMPORT=synth` (or `fm`, `mpu`) chooses the default port;
without it the synthesizer is the default on CPUs with MMX and the FM
chip below. `SET W98RW_DMLATENCY=80` sets how far ahead (20–400 ms) the
synthesizer writes into its DirectSound buffer.

On the laptops (not testable in QEMU, whose CPU speed says nothing):

- [ ] Libretto 70CT, VAIO C1X, Z505 (and the 20CT for the FM part): copy
  the four DLLs and `DMTEST.EXE` next to `KERNEL32.DLL`, run
  `W32RUN DMTEST`, and send the `CPU load` line. You should hear both
  synthesizer notes clean (no crackle) and the FM note.
- [ ] The same with `SET W98RW_DMLATENCY=40`: still no crackle?
- [ ] If Windows 98's `GM.DLS` is on the disk and the registry's
  `GMFilePath` names it, a game's MIDI music should sound with those
  instruments, not the built-in set.

## DirectInput and joysticks

`W32RUN DITEST` (on `test.img` and `input.img`, with `DINPUT.DLL` and
`DINPUT8.DLL`) runs the DirectInput checks that need no input, then shows
the keys held down (DirectInput key codes in hex), the mouse movement,
wheel and buttons, and the first joystick live in its window until Esc. Press a few keys, also the grey
arrows, Right Ctrl and Pause, move the mouse and turn the wheel: each key
must appear while held and go when released, and the numbers follow the
mouse. Without a DOS mouse driver the kernel drives the PS/2 mouse itself
(the log says `input: PS/2 mouse on`); with one (CuteMouse) DirectInput
reads it through INT 33h. In CI the keys and the mouse come from the QEMU
monitor ([directx/dinput.md](directx/dinput.md)).

### The joystick in 86Box and on a laptop

QEMU has no game port, so only 86Box and real machines test a joystick.
In 86Box choose a sound card with a game port (Sound Blaster 16 or AWE32)
and under Settings > Input devices a joystick type ("2-axis, 4-button
joystick" first, then "4-axis, 4-button joystick" or a "CH Flightstick
Pro"), and map a host gamepad or the keyboard to it. On a laptop the
game port is on the docking station or the port replicator (Libretto
70CT, VAIO Z505 dock) or a sound card in the dock. Boot `input.img`:

1. `DITEST` starts. Without a configured joystick the line under the
   mouse says `No joystick` unless the port answers on X and Y: then
   joystick 1 works as a 2-axis, 4-button joystick by itself. Move the
   stick: x and y go from 0 to 65535, about 32767 in the middle (the
   first reading is taken as the middle until it is calibrated). Press
   the buttons: 1 to 4 show. Note what the line says and press Esc.
2. The control panel opens on "Game controllers". Choose the type that
   matches the 86Box setting, tick "Rudder or pedals" for a 4-axis
   stick, press Apply. The line under the list shows the axes (X, Y,
   Z for the throttle, R for the rudder) and the buttons held, ten times
   a second; with no stick it says the joystick does not answer.
3. Press Calibrate, center the stick and press Next, move every axis to
   both ends and press Next. "Calibrated and saved" must appear, then
   the centred stick reads about 32767 and the ends 0 and 65535.
4. Close the control panel, run `W32RUN DITEST` again: the joystick line
   must follow the stick and the buttons, with the throttle in z and the
   rudder in rz. Unplug the joystick in 86Box (type None) while it runs:
   the line must say `No joystick` and come back when it is plugged in
   again and DITEST is started again.

What to report when something is off: the 86Box sound card and joystick
type (or the laptop and its dock), the readings at the centre and at both
ends of each axis before and after calibrating, and whether the buttons
show the right numbers.

## DirectDraw and Direct3D

`W32RUN DXTEST` (on `test.img` and `video.img`, no longer on
`interactive.img`: on a laptop copy it with mtools, `mcopy -i video.img
::DXTEST.EXE .`, next to `KERNEL32.DLL` on a disk the laptop sees) checks
our `DDRAW.DLL`: interfaces,
display modes, surfaces, `Blt` with colour keys, stretching and clipping,
`GetDC`, palettes, flipping, lost surfaces, and prints blitter speeds.
The screen changes modes several times; expect `DXTEST: PASS`.

On the laptops, check with a full-screen DirectDraw game (or `W32RUN
DXTEST` without `/T`, which shows moving sprites):

- Alt+Tab during the game: the desktop comes back in its own mode and
  colours, the game is a button on the task bar; Alt+Tab or a click on the
  button brings the game back with its picture.
- A game that uses Mode X (320x240 256 colours, many 1995-1997 games ask
  for it): the picture fills the screen, nothing is shifted or doubled.
  `SET W98RW_MODEX=1` forces Mode X where the card also has a VESA mode
  of that size; try both. Mode X is plain VGA and should work on every
  laptop; note any that shows a wrong or rolling picture.
- On the Pentium III and Pentium M laptops (VAIO Z505LE, Libretto U100,
  tc1100): `W32RUN DXTEST` prints `SSE blitters` in its first lines and
  speed lines at the end. Run it once more after `SET W98RW_DDCPU=mmx`
  and send both sets of speed lines: the SSE loops (non-temporal stores,
  `maskmovq` for sprites) should be at least as fast as the MMX ones.
  If a program stops with an invalid opcode on one of these laptops, try
  again with `W98RW_DDCPU=mmx` and send the crash line.
`W32RUN D3DTEST` (`test.img` only, with `D3DIM.DLL`) checks Direct3D 3–7
on the software rasterizer with pixel checks; expect `D3DTEST: PASS`.
`W32RUN C:\D3D8\D3D8TEST` (on the `hd.img` disk, with `D3D8.DLL` next to
it) checks Direct3D 8
and its vertex shaders the same way; expect `D3D8TEST: PASS`.
`W32RUN C:\D3D9\D3D9TEST` (on the `hd.img` disk, with `D3D9.DLL` next to
it) checks Direct3D 9; expect `D3D9TEST: PASS`.
`W32RUN C:\RM\RMTEST` (`test.img` with `hd.img`) checks Direct3D Retained
Mode on top of it ([directx/d3drm.md](directx/d3drm.md)); expect
`RMTEST: PASS`. Without `/T` it also shows a turning cube in a window
for a few seconds.
Switches for comparing code paths: `SET W98RW_DDCPU=486` (or `pentium`,
`mmx`) and `SET W98RW_D3DSPAN=generic`
([directx/ddraw.md](directx/ddraw.md), [directx/d3d.md](directx/d3d.md)).

## Video

`W32RUN C:\VIDEO\AVITEST` (on the `hd.img` disk, with `MSVFW32.DLL`,
`AVIFIL32.DLL`, `MSACM32.DLL`, `MCIAVI32.DLL`, `CVID.AVI`, `MSVC.AVI` and
`RLE.AVI` next to it; it works in its own directory) checks Video for Windows: it decodes
every frame of the three videos (Cinepak, Microsoft Video 1, Microsoft
RLE) and compares them with the expected pictures, then draws an RLE
frame twice its size and plays the Cinepak video in its window; it also
converts each video's sound (IMA ADPCM, Microsoft ADPCM, 8-bit PCM) to
16-bit PCM with `MSACM32.DLL` and compares the samples, plays the ADPCM
sounds of `CVID.AVI` and `MSVC.AVI` through the wave mapper (`waveOutOpen`
on `WAVE_MAPPER`, and `PlaySound`), and plays the
videos through MCI: `CVID.AVI` in its window (a 660 Hz tone), `MSVC.AVI`
full screen (880 Hz) and `RLE.AVI` (550 Hz), then `RLE.AVI` again in an
MCIWnd window; then, with `MPGFILE.DLL`, `MPEG1.MPG` and `MPEG1.REF`, it
decodes an MPEG-1 file through AVIFile against FFmpeg's decoding and plays
it through MCI (1650 Hz); `test-qemu.sh` looks for the four tones in the recording. Expect
`AVITEST: PASS` and a `speed:` line with frames per second. To compare
with Windows 98, copy `AVITEST.EXE` and the three `.AVI` files to the
reference machine and run it there: it writes `AVITEST.LOG`
([directx/video.md](directx/video.md)).

`W32RUN C:\VIDEO\QZTEST` (after AVITEST, with `QUARTZ.DLL` and
`AMSTREAM.DLL` next to it) plays the same videos
through DirectShow: the filter graph from `CoCreateInstance`, `CVID.AVI`
in a child window (to the end, to a stop position, paused with a seek,
full screen), the picture checked by CRC, then `MSVC.AVI` in the graph's
own "ActiveMovie Window" and `RLE.AVI` stopped part way; then, with
`AMSTREAM.DLL`, `CVID.AVI` streamed frame by frame into a DirectDraw
surface. Expect
`QZTEST: PASS`; on Windows 98 with DirectX Media it writes `QZTEST.LOG`.

## Winamp and IrfanView

The programs are not part of the project: take them from your own
copies (Winamp 2.9x with `IN_MP3.DLL` and `OUT_WAVE.DLL`, IrfanView 4.44
`i_view32.exe`). Put them on a disk the system sees (for QEMU:
`bench-hd.img`) together with `COMCTL32.DLL`, `COMDLG32.DLL`,
`SHELL32.DLL`, `OLE32.DLL`, `VERSION.DLL`, `WSOCK32.DLL` and
`WINSPOOL.DRV` from the build, next to `KERNEL32.DLL` or next to the
program, and start them from the shell or with `W32RUN WINAMP.EXE`,
`W32RUN I_VIEW32.EXE PICTURE.JPG`. Winamp plays MP3 through WINMM (set
`BLASTER` for a Sound Blaster) with its skin, equalizer, playlist and
preferences; IrfanView opens BMP and JPEG. Known flaws: file names are
8.3 only, C++ exceptions are not caught, the Winamp browser window stays
empty. `APPTEST` on `test.img` checks the same APIs without the programs.
A call to a function we do not have ends the program with a box and the
line `W32RUN: called DLL!Function, which is not implemented`; send it.

## Installing drivers

The settings live next to `W98RW.SYS`: `SYSTEM.INI` (`device=` lines in
`[386Enh]` load VxDs at startup) and the `SYSTEM.DAT`/`USER.DAT`
registry (view and edit it with `REGEDIT`, see below). On the floppies
the registry already contains the test driver from `TESTDRV.INF`: at
startup the log shows
`configmg: ROOT\*PNPB003\0000: driver testvxd.vxd (registry)`.

Installing a driver from a Windows 95/98 INF:

    W32RUN DRVINST /L FOLDER\DRIVER.INF          list of devices and their ids
    W32RUN DRVINST FOLDER\DRIVER.INF *PNPB003    install for a device

The driver files must be next to the INF (from Windows 98 CAB archives
they need to be extracted first); DRVINST lists the missing ones. An
example with your own copy of Windows 98: find the sound card INF
(`FIND "*PNPB003" C:\WINDOWS\INF\*.INF`), put it together with
`SB16.VXD` in one folder, install it for `*PNPB003`, set `BLASTER` and
start `W98RW` without arguments: CONFIGMG loads `SB16.VXD` from the
registry by itself. Expect the line
`configmg: ROOT\*PNPB003\0000 started by SB16.VXD`, then `SBTEST /V`
gives `SBTEST: PASS`.

The `CONTROL.EXE` control panel does the same (Drivers page: path to the
INF, Read INF, pick the device, Install). It also has the Display
(screen mode), Sound (default sound device) and Mouse (speed, double
click, left-handed) pages. Start it with `W32RUN CONTROL` or Start →
Control Panel in the shell.

## Win32

`W32TEST` and `GUITEST` are on `test.img` only now (the system DLLs
outgrew `interactive.img`): copy them with mtools (`mcopy -i test.img
::W32TEST.EXE ::GUITEST.EXE .`) next to `KERNEL32.DLL` on a disk the
laptop sees. `W32RUN W32TEST` is a console
Win32 program that works through our `KERNEL32.DLL` (including two child
processes, threads, events, mutexes, semaphores, critical sections,
preemption of a thread that calls nothing, and structured exceptions:
handlers, RtlUnwind, a child process that crashes). Expect
`W32TEST: PASS`. The loader checks (a DLL that refuses to load, one
whose import is missing, unloading by `FreeLibrary`) need `W32TDLL.DLL`
and `W32TDL2.DLL`, which are only on `test.img`; without them W32TEST
says `no W32TDLL.DLL, loader checks skipped`. W32TEST opens 30 files at
once: on a disk of your own, `FDCONFIG.SYS` (or `CONFIG.SYS`) needs
`FILES=40` or more, as on our floppies, or it stops with `FAIL 72`. `CRTTEST` (an ordinary C program through our
`MSVCRT.DLL`) is on `test.img` and the system disk (`C:\TESTS`), not on
`interactive.img`. `W32RUN GUITEST` is a windowed program through our
`USER32.DLL` and `GDI32.DLL`. The screen switches to 640x480 graphics
(VBE), the program runs its checks (windows, drawing with pixel checks,
messages, timers, controls including three kinds of COMBOBOX, MessageBox,
menus, resources: strings, icons, bitmaps, dialogs from templates, a
second GUITEST as a separate process with its own window, a third one
that crashes and the fault box with its words, a second thread with its
own window and message loop), then leaves a "GUITEST: all checks passed"
window: you can type in it, select with the mouse and keys (Tab, arrows,
space), open the menu (Alt+letter, F10, the mouse), move the window and
resize it by its frame. The Close button or Esc closes it and the
program prints `GUITEST: PASS`. Another resolution or depth:
`SET W98RW_VIDEO=800x600` or `SET W98RW_VIDEO=800x600x16` before
starting (the video card needs such a VBE mode; without the variable the
mode of the control panel's display page is used, 640x480x8 at first). Any console Win32 program of your own can be started
the same way: `W32RUN PROGRAM.EXE arguments` (if KERNEL32 and MSVCRT are
enough for it; `MSVCRT.DLL` and `KERNEL32.DLL` are next to `W32RUN.COM`).
On a 486 and Pentium the kernel emulates Pentium Pro instructions (CMOV,
FCMOV, FCOMI) if a program uses them; CPUID does not change. To turn the
emulation off: `SET W98RW_P6EMU=0` before starting `W98RW`.

## Shell and programs

At the end of `AUTOEXEC.BAT` on `interactive.img`, `W32RUN SHELL` starts:
a desktop with shortcuts and a taskbar with a Start button. The menu and
shortcuts come from `SHELL.INI`. What to check:

- Start with the mouse and Ctrl+Esc; File Manager opens `FM.EXE`, Control
  Panel opens `CONTROL.EXE`, MS-DOS Prompt opens a DOS window;
- taskbar buttons: every program gets one, a click activates the window;
- the clock in the corner of the taskbar;
- the DOS window: `DIR`, `VER`; Alt+Enter switches it to full screen and
  back, `EXIT` closes it; the mouse and copying do not work in it yet;
- FM: Tab switches panels, Enter opens, F5/F6 copy/move, F7 makes a new
  folder, F8 deletes, F10 exits (all keys in
  [../apps/fm/README.md](../apps/fm/README.md));
- Start → Shut Down returns to DOS;
- colour depth: Control Panel → Display, pick 640x480 (or the screen's
  size) with 16 bits, then 32 (or 24) bits, Apply. The screen changes at
  once, the taskbar and windows are repainted in true colour, FM and the
  DOS window still work; then back to 8 bits. A mode the BIOS of a laptop
  lacks is not in the list. Please note which depths each laptop offers
  and whether any of them leaves a garbled or black screen (photo). The
  next start uses the mode last applied (it is in the registry).

The programs can also be started on their own from DOS: `W32RUN FM`,
`W32RUN CONTROL`, `W32RUN DOSPRMPT`.

## Registry and RegEdit

The registry is stored as in Windows 98: `SYSTEM.DAT` and `USER.DAT`
next to `W98RW.SYS` (at startup you see
`Registry: loaded A:\SYSTEM.DAT`). There is one registry for everyone:
the kernel, drivers, DRVINST, the control panel and programs see the
same keys. A text `SYSTEM.REG` (REGEDIT4), if placed next to it, is read
at startup as an import (values from `SYSTEM.DAT` win) and deleted after
the first registry write. The files of a real Windows 98 (hidden, from
`C:\WINDOWS`) work too: copy them next to `W98RW.SYS`, and programs and
drivers will see its settings.

    W32RUN REGEDIT                               editor window, as in Windows 98
    W32RUN REGEDIT /C                            text-mode editor (HELP lists the commands)
    W32RUN REGEDIT FILE.REG                      import (/S: no message)
    W32RUN REGEDIT /E FILE.REG HKEY_CURRENT_USER export a branch (no key: everything)

The window has the key tree on the left and the values on the right.
Enter or a double click opens a key or edits a value, the right and left
arrows expand and collapse keys, Tab moves between the halves, Del
deletes, F2 renames, F5 refreshes. New keys and values: Edit > New; .REG
import and export: the Registry menu. The border between the halves and
the width of the Name column can be dragged with the mouse.

In text mode: `dir`, `cd Software`, `cd ..`, `set Name Text`,
`set Number dword:1f`, `del Name`, `md Key`, `rd Key`, `export`,
`import`, `exit`. Changes are written to `SYSTEM.DAT`/`USER.DAT` two seconds
after the last one in a windowed program, and when a program exits (the
old copy stays as `SYSTEM.DA0`/`USER.DA0`, unless the disk is too full for
both): change a setting in Control
Panel, wait for the floppy light, switch the power off, and the setting
must be there after the next boot. On the
test floppy, after `W32RUN REGEDIT /S REGTEST.REG`, running
`W32RUN REGTEST` checks the registry (expect `REGTEST: PASS`), and
`W32RUN REGEDIT /T` walks through the editor window by itself (keys,
values of all types, renaming, export, deletion, import); expect
`REGEDIT: PASS`.

## Real hardware

Write `interactive.img` to a floppy, or copy `W98RW.COM` and `W98RW.SYS`
into one folder on a bootable DOS medium and run `W98RW` (without `/T`),
then `V86TEST`. If EMM386 or JemmEx is loaded, the loader refuses to work
and says so: boot without them.

## Chip drivers on the laptops

Our own drivers for the display chips' blitters ([directx/hal.md](directx/hal.md))
are tested in CI on QEMU's Cirrus Logic 5446 and Radeon 7000. On a laptop
with a chip we have a driver for (today: the Libretto 20CT, Cirrus Logic
CL-GD7548; the Libretto 70CT, C&T 65550; the VAIO PCG-C1X, NeoMagic
NM2200; the VAIO PCG-C1MW and the Flybook A33i, ATI Radeon Mobility M6;
the VAIO PCG-C1VP and PCG-Z505LE, ATI Rage Mobility M1), with
`DXTEST.EXE` copied from `video.img` (see "DirectDraw and Direct3D"):

1. `W32RUN DXTEST`. It shows moving sprites for eight seconds, then the
   summary. Expect `DXTEST: device` with the chip's name (`Cirrus Logic
   CL-GD7548`, `C&T 65550`, `NeoMagic MagicMedia 256AV (NM2200)`, ...;
   on a chip we have no driver for: `win98rw DirectDraw HEL`), the speed
   lines, and
   `DXTEST: PASS`. Note any garbage on the screen during the sprites.
   Look in the log for `gdi: ... fills do not work`, `copies do not
   work` or `no source colour key`: the check at start-up found the chip
   drawing something else than the driver expects, and the CPU does that
   part. Send those lines: they say what to fix.
2. `SET W98RW_DDHAL=0`, then `W32RUN DXTEST` again: the same test with
   the CPU doing all blits, for comparison. `SET W98RW_DDHAL=` afterwards.
3. `W32RUN GUITEST` (expect `GUITEST: PASS` and a normal window), then
   `W32RUN SHELL`: open the Start menu and a few windows, drag them
   around and over each other, open and close the DOS window. Look for
   areas that are not redrawn, wrong colours or stripes. Where the log
   says `gdi: hardware cursor at`, the mouse arrow is the chip's own:
   check that it has the usual shape (black outline, white inside), no
   box around it, follows the mouse without leaving a trail, and stays
   right after the DOS window and after DXTEST. `SET W98RW_HWCURSOR=0`
   makes GDI draw it instead, for comparison.
4. If something is wrong: `SET W98RW_ACCEL=0` turns the chip driver off
   everywhere; repeat the step that failed, to see whether it is ours.
5. `ACCTEST.EXE` (in `C:\TESTS` on `system.img`; otherwise copy it from
   `build/` next to `W32RUN.COM`), `W32RUN ACCTEST`:
   the blitter against the CPU at every depth, then the mouse arrow
   over a blue square for three seconds; expect `ACCTEST: PASS` and
   an arrow that looks like the usual one.
6. `W32RUN OVLTEST` (in `C:\TESTS`; the Rage Mobility, Radeon M6, C&T
   and NeoMagic laptops): the overlay checks, then for five seconds a picture moving
   from the top left corner down and right: a red left half and a white
   right half inside a black frame. Expect `OVLTEST: ... PASS`, the
   picture inside the frame (not over it), sharp halves of the right
   colours, and nothing left behind on the screen afterwards. Note how
   far the picture is from where it should be if it is offset or cut.
   `SET W98RW_OVERLAY=0` turns the chip's overlay off (OVLTEST then
   checks that there is none).
7. On Windows 98 on the same laptop, DXTEST writes `DXTEST.LOG` next to
   itself: send it with the win98rw summary lines, for the comparison.

## Native Windows 98 display drivers on the laptops

This checks whether a display driver of Windows 98 itself runs under
win98rw: `W16TEST` loads the 16-bit driver (`.DRV`) through our
`W16HOST.DLL`, calls its `Enable` and draws a red rectangle and a copy of
it through the driver. Windows 98 files are not part of the project: take
them from your own copy.

| Laptop | Chip | Windows 98 files | INF and device id |
|---|---|---|---|
| Libretto 20CT | Cirrus CL-GD7548 | `CIRRUSMM.DRV`, `CIRRUS.VXD` | `DXCIRRUS.INF`, `PCI\VEN_1013&DEV_0038` |
| Libretto 70CT | C&T 65550 | `CHIPS.DRV`, `CHIPS.VXD` | `DXCHIPS.INF`, `PCI\VEN_102C&DEV_00E0` |
| VAIO C1X | NeoMagic NM2200 | vendor driver: `NMGC5.DRV`, `NMGC5VDD.VXD` | `NMGC5.INF`, `PCI\VEN_10C8&DEV_0005` |
| VAIO Z505LE, C1VP | ATI Rage Mobility M1 | vendor driver: `ATI2DRAE.DRV`, `ATI2VXAE.VXD`, `ATI2I9AE.DLL` | `ATII9XAE.INF`, `PCI\VEN_1002&DEV_4C4D` |

Windows 98 has no driver for the NeoMagic NM2200 or the Rage Mobility;
the vendors' Windows 98 packages have them:

- NeoMagic (Sony's `VCD_NM_41015203.EXE`, a ZIP): the files lie in
  `Video\` uncompressed. Use `NMGC5VDD.VXD` only (the INF also names a
  second mini-VDD, `NMGC5VD2.VXD`, which is not needed here).
- ATI (`wme-j5-30-1-b02.exe`, ATI's Mach64 package for Rage Pro to Rage
  Mobility): unpack it with 7-Zip on another computer; in `ATIDrive\`
  the files are compressed (`ATI2DRAE.DR_`, `ATI2VXAE.VX_`,
  `ATI2I9AE.DL_`), and 7-Zip unpacks those too (rename the last letter
  back: `.DRV`, `.VXD`, `.DLL`). `ATI2I9AE.DLL` must lie next to
  `ATI2DRAE.DRV`: the driver loads it at `Enable`. The other ATI package
  (`i37vid01.exe`, `Mobile9x\ATIDrive\`) has an older driver for the
  M1 only, `ATI2DRAB.DRV` with `ATI2VXAB.VXD`, `ATI2I9AB.DLL` and
  `ATII9XAB.INF`: try it if the first one fails. If DRVINST says the
  INF has no device with id `4C4D`, the laptop's chip is another
  Mobility (`4C52`): send the line with `PCI\VEN_1002` that win98rw
  prints at boot with `W98RW /T`.

The Windows 98 files are in `C:\WINDOWS\SYSTEM` and `C:\WINDOWS\INF` of an installed
Windows 98, or in the CAB archives of the CD (`EXTRACT /A D:\WIN98\BASE4.CAB
CHIPS.DRV` walks the whole archive set). Checked in emulators: the Cirrus
5446 in QEMU works (the same `CIRRUSMM.DRV` as for the 7548); the ATI
Rage Pro drivers (Windows 98's `ATIR3.DRV` and ATI's `ATI2DRAE.DRV`) load
in 86Box but their `Enable` still fails; there is no emulation of the
C&T, NeoMagic or Rage Mobility chips (the NeoMagic driver loads in QEMU,
its mini-VDD wants the chip's BIOS).

Preparation (once): put `W16HOST.DLL` and `W16TEST.EXE` from the build
artifact (next to the images) into `C:\W98RW` on the laptop's disk, and
only the driver's INF file into `C:\W98RW\INF` (without the `.DRV` and
`.VXD`, or DRVINST copies them to the floppy, which has no room). The
`.DRV` and `.VXD` stay in `C:\WINDOWS\SYSTEM` (or any folder on C:, then
the paths below change).

1. Boot `interactive.img` and press F5 when FreeDOS says `Starting`
   (skips `AUTOEXEC.BAT`).
2. Write the driver into the floppy's registry (example for the
   Libretto 70CT):

       W98RW
       W32RUN DRVINST C:\W98RW\INF\DXCHIPS.INF PCI\VEN_102C&DEV_00E0

   Expect `Installed: driver key Display\0000`; `source file not found`
   lines for the driver's files are fine.
3. Reboot, press F5 again, and run:

       W98RW C:\WINDOWS\SYSTEM\CHIPS.VXD
       W32RUN C:\W98RW\W16TEST /V /F C:\W98RW\CHIPS.LOG /L C:\WINDOWS\SYSTEM\CHIPS.DRV /E

What happens:

- **Success**: the screen switches to 640x480 and shows a red rectangle
  and its copy to the right and below. Send a photo and the file
  `C:\W98RW\CHIPS.LOG`; reboot after the photo.
- **Failure**: `W16TEST: ...` lines on the screen, for example
  `Enable(EnableDevice) returned 0x00000000`. Send them and the file
  `C:\W98RW\CHIPS.LOG`: it holds the driver's whole conversation with our
  KERNEL, the registry and the VDD, and if the driver reports an error
  itself, the lines `RegSetValueEx(..., ErrorCode ...)` and
  `ErrorMessage` with its text.
- `win98rw PANIC` in red: a photo of the screen.

For another laptop the INF, the device id and the `.VXD`/`.DRV` names in
the commands change as in the table, for example on the VAIO Z505LE
with the ATI files in `C:\W98RW\ATI`:

    W32RUN DRVINST C:\W98RW\INF\ATII9XAE.INF PCI\VEN_1002&DEV_4C4D
    (reboot, F5)
    W98RW C:\W98RW\ATI\ATI2VXAE.VXD
    W32RUN C:\W98RW\W16TEST /V /F C:\W98RW\ATI.LOG /L C:\W98RW\ATI\ATI2DRAE.DRV /E

`W32RUN DRVINST /L C:\W98RW\INF\NAME.INF` lists an INF's devices with
their ids; the mini-VDD (`.VXD`) and the driver (`.DRV`) are in its
`minivdd` and `drv` lines.

### The desktop on the Windows 98 driver

GDI32 can use such a driver as the screen instead of a VESA mode
(`w32/gdi32/drv.c`; checked with the Cirrus driver in QEMU
`-vga cirrus`). With `W16HOST.DLL` next to `KERNEL32.DLL` and the driver
installed in the registry as above:

    W98RW C:\WINDOWS\SYSTEM\CIRRUS.VXD
    SET W98RW_DISPLAY=C:\WINDOWS\SYSTEM\CIRRUSMM.DRV
    W32RUN SHELL

The driver sets the mode and does solid fills, screen to screen copies
and plain text; GDI32 draws the rest into the frame buffer. Without the
variable, or if the driver does not load, GDI32 uses VESA as before.
`SET W98RW_W16TRACE=1` logs the driver's calls to the debug console.

The driver's DirectDraw HAL ([cleanroom/ddhal.md](cleanroom/ddhal.md))
can be looked at without the desktop: with `CIRRUSMM.DLL` in
`C:\WINDOWS\SYSTEM` next to the driver,

    W98RW C:\WINDOWS\SYSTEM\CIRRUS.VXD
    W32RUN W16TEST /V /L C:\WINDOWS\SYSTEM\CIRRUSMM.DRV /N /D

enables the driver, makes the DirectDraw escapes, loads the HAL DLL,
calls its `DriverInit` and prints the `DDHALINFO` the driver hands over
(callback tables, heaps, caps). Nothing is checked; for a laptop's
driver send the output (or `/F` file) as above.

With the variable set, DirectDraw programs use the driver's HAL for
surfaces in video memory at the desktop's mode:

    SET W98RW_DISPLAY=C:\WINDOWS\SYSTEM\CIRRUSMM.DRV
    W32RUN HALTEST /T

prints `ddraw: HAL of the display driver: ...` and the speed of blits in
video memory through it (`SET W98RW_DDHAL=0` for the same numbers by our
HEL); `W32RUN DXTEST /T` runs all DirectDraw checks on it.

## What to send

A photo or the text of the output, the laptop model and, if something
went wrong, what exactly was on the screen.

- W98RW exit codes: 0 success, 1 processor older than a 386, 2 a V86
  memory manager is running (EMM386/JemmEx), 3 A20 did not turn on,
  5 HIMEM is loaded, 6 W98RW.SYS not found or unreadable, 8 a VxD file
  from the command line was not found (or there are more than 8).
- V86TEST codes: 1 DOS is not in V86, 2 the timer does not tick, 3 file
  error.
- HDTEST codes: 1 the BIOS does not see the hard disk, 2 the MBR cannot
  be read through INT 13h AH=02h, 3 through AH=42h (LBA), 4 the floppy
  cannot be read, 5 `C:\HDTEST.TXT` cannot be read, 6 `C:\HDTEST.OUT`
  cannot be written or read back; for a BIOS or DOS error its code is
  added on the screen. On a laptop HDTEST can also be run by hand: copy
  `HDTEST.COM` and `HDTEST.TXT` (the line `win98rw hard disk test` and a
  newline) to the root of C:, load the kernel and run `C:\HDTEST`.
- FSTEST (`W32RUN C:\FS\FSTEST /T`): the kernel's own disk from Win32
  and DOS, all in `C:\FSTMP`, which it removes. The exit code is the
  number of the failed check, the line on the screen says what and the
  Win32 error: 1 GetDriveTypeA or GetDiskFreeSpaceA, 2 making
  directories, 3-9 a 300,000-byte file (writing in odd pieces, reading
  back with seeks, a write past the end, SetEndOfFile, a duplicated
  handle, file times), 10 attributes and errors, 11-15 90 files in a
  directory, listing with wildcards, relative names, rename and move,
  deleting, 16 free space, 17 DOS's COPY of the file, 18 FSLOCK's volume
  lock refused while a file is open, 19-20 the lock: DOS writes
  `DOS.TXT` and deletes a file, the kernel reads them back after the
  unlock, 21 cleaning up (all the free space back). FSLOCK.COM must be in
  FSTEST's directory. On a laptop: copy both to a folder on the CF card,
  load the kernel and run `W32RUN C:\<folder>\FSTEST`; then check the
  card with SCANDISK or fsck.fat on another machine.
- XMSTEST, PICTEST and DPMITEST codes: the number of the failed check;
  the text is printed on the screen. `DPMITEST /B` is a program that
  breaks on purpose (its stack pointer is garbage when the timer
  interrupt arrives): the kernel log shows `dpmi: bad client memory at
  ...` and the fault report, the program ends and the DOS prompt comes
  back. `DPMITEST /K` does the same with a stack that points into the
  kernel. A `win98rw PANIC` or a hang there is the failure.
- VMTEST codes: 1 no VM API, 2 a VM cannot be created, 3 file error in
  VM 1, 4 error in the second VM, 5 the second VM did not exit, 6 the
  timer is shared, 7 the current directory is shared, 8 the screen did
  not switch.
- VXDTEST codes: 1 TESTVXD not loaded (no entry point), 3 wrong
  initialisation messages, 4 Create_VM/Destroy_VM did not arrive, 5 and
  6 hooking INT 66h, 7 port 1E0h, 8 reading VM memory through
  High_Linear, 9 the VM area in the control block, 10 nested execution
  or a DOS call from a VxD, 11 V86 callback, 12 IRQ 8 (RTC clock) did not
  reach the VM through VPICD, 13 a VxD's V86 breakpoint, 14 the Sound
  Blaster node from `BLASTER` in CONFIGMG (TESTVXD did not get the node
  through PNP_NEW_DEVNODE and MMDEVLDR, CONFIG_START did not arrive, the
  resources, node name or IRQ descriptor are wrong; without `BLASTER`
  the check is skipped), 15 VMM services: VXDLDR, semaphores (including
  a wait that IRQ 8 ends), V86MMGR, _GetPhysPageInfo, the temporary V86
  data area or local trapping of port 1E0h.
- SBTEST codes: 1 no DSP at the address from `BLASTER`, 2 the DSP is not
  version 4, 3 no IRQ after an 8-bit block, 4 no IRQ after a 16-bit
  block, 5 `BLASTER` lacks A, I, D or H, 6 a VM cannot be created, 7 the
  VM did not exit; the others print text on the screen.
- W32RUN codes: 250 no 32-bit DPMI (W98RW is not running), 251
  KERNEL32.DLL not found or damaged, 252 out of memory, 253 no program
  given, 255 the program did not load (the reason is on the screen).
- W32TEST, CONTEST, CRTTEST, GUITEST and W16TEST codes: the number of
  the failed check.
