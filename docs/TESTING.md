# Manual testing

How to run win98rw by hand in QEMU, in 86Box and on the laptops, what to
look for and what to send back. What the automatic tests check and how
CI runs them: [STRUCTURE.md](STRUCTURE.md#tests).

## Images

GitHub Actions (Actions tab → the run you want → Artifacts) publishes
the images of each CPU build ([BUILD.md](BUILD.md)). The quick check of
every PR and push (workflow `CI`) builds only the Pentium MMX one; the
full run (workflow `Full`, [STRUCTURE.md](STRUCTURE.md#ci)) has all three:

| Artifacts | Build | Laptops |
|---|---|---|
| `win98rw-system`, `win98rw-images` | 486 | Libretto 20CT; runs on all of them |
| `win98rw-system-pmmx`, `win98rw-images-pmmx` | Pentium MMX | Libretto 70CT, VAIO C1X |
| `win98rw-system-p2`, `win98rw-images-p2` | Pentium II/Crusoe | VAIO Z505, C1VP, C1MW, Flybook A33i; the secondary tier |

`win98rw-system*` holds `system.img` alone, a small download.
`win98rw-images*` holds everything in the table below marked "yes", the
kernel (`W98RW.COM`, `W98RW.SYS`, `kernel.map`) and the logs of the
automatic tests (`logs/`). A build started on a CPU that is too old for
it stops in the loader with `This build of win98rw needs a CPU with ...`
(exit code 9); the loader's first line names the build.

| Image | What it is | In the artifacts |
|---|---|---|
| `system.img` | the system disk: a hard disk image with the whole system and the tests worth running on a laptop; boots straight into the desktop. For real hardware, 86Box and QEMU (next section) | yes |
| `interactive.img` | a test disk for 86Box and QEMU: FreeDOS, the kernel with the `TESTVXD.VXD` test driver, the DOS tests one by one (`V86TEST` … `SBTEST`), `SNDTEST`, `DSTEST`, then the shell with `FM`, `CONTROL`, `REGEDIT`, `DOSPRMPT`, `DRVINST` and `NEWVM` | yes |
| `input.img` | a test disk for the joystick in 86Box: `DITEST` live, then the control panel's game controllers page | yes |
| `test.img` | the disk of the automatic tests; not needed by hand | yes |
| `bench.img` | the disk of the speed measurements ([BENCH.md](BENCH.md)) | yes |
| `sound.img`, `rec.img`, `native.img`, `video.img`, `ati.img`, `wdm.img`, `wdmsnd.img`, `wdmrec.img`, `usb.img`, `serial.img`, `ifs.img` | the disks of the automatic runs on QEMU's other sound chips, its AC'97 input, a native sound driver, its Cirrus Logic and its ATI Radeon card, its `edu` device for the WDM layer, its AC'97 for WDM sound and recording, its USB controllers, its serial port with the test agent, and a file system driver with the CD-ROM | no; `make images` builds them |

All the images are hard disk images that boot by themselves (no floppy):
the test disks share a base set of files, with different startup
commands and some extra files per image. The builder adds 96 MiB to
`test.img` for the main tests and usually 16 MiB to the other images.
For example, a build with a 104 MiB `test.img` had a 24 MiB
`interactive.img`. Attach the image as the first IDE disk in 86Box or
QEMU with 16 heads, 63 sectors per track and the cylinder count printed
by `make images` for that build (image size in bytes divided by 516096).

## The system disk

`system.img` is a hard disk image with the whole system, made to be
written to a CF or SD card in a CF/SD-to-IDE adapter (or to the laptop's
own hard disk) and booted directly: there is no install step. FreeDOS
starts `W98RW` from `FDCONFIG.SYS` (`INSTALL=`, before the shell, so
`COMMAND.COM` finds XMS and swaps itself out while a program runs:
about 570 KiB stay free in a DOS window), then `AUTOEXEC.BAT` starts
the desktop shell. Its
`Shut Down` returns to the DOS prompt, with our kernel still running
under it.

Layout (one FAT16 partition, C:, label `WIN98RW`):

| Path | Contents |
|---|---|
| `C:\` | FreeDOS (`KERNEL.SYS`, `COMMAND.COM`), `FDCONFIG.SYS`, `AUTOEXEC.BAT` |
| `C:\WINDOWS` | `W98RW.COM`, `W98RW.SYS`, `W32RUN.COM`, `NEWVM.COM`, `DOSMOUSE.COM`, `START.COM`, the system DLLs, the programs `SHELL`, `FM`, `CONTROL`, `REGEDIT`, `DOSPRMPT`, `DRVINST`, `GRPCONV`, the fonts, `SYSTEM.INI`, `WIN.INI` and the registry (Russian); the folders installers look for: `Desktop`, `Start Menu\Programs` (shown under Start → Programs), `StartUp`, and `C:\My Documents` |
| `C:\WINDOWS\SYSTEM` | DirectX (`DDRAW`, `DSOUND`, `DINPUT`, `D3D*`, `DM*`, `DPLAY*`, `QUARTZ` …), where Windows 98 has it: some games look for `DDRAW.DLL` there before loading it |
| `C:\TESTS` | the DOS tests (`V86TEST` … `SBTEST`, without `VXDTEST`), `W32TEST`, `CONTEST`, `CRTTEST`, `NLSTEST`, `TTTEST`, `GUITEST`, `REGTEST`, `DIOCTEST`, `APPTEST`, `COMTEST`, `FSTEST`, `SNDTEST`, `DSTEST`, `RECTEST`, `DMTEST`, `DITEST`, `DXTEST`, `HALTEST`, `ACCTEST`, `KDRVTEST`, `OVLTEST`, `DRUNTEST`, `SWAPTEST`, `D3DTEST`, `D3D8TEST`, `D3D9TEST`, `RMTEST`, `AVITEST` and `QZTEST` with their video files, `W16TEST` with its test DLL `W16DLG.DLL` and test program `W16APP.EXE`, `W32PROBE`, `DISKBG` |

`C:\WINDOWS` and `C:\TESTS` are on the `PATH`, so a test runs from
anywhere as `DXTEST` (a Windows program typed by name at the DOS prompt
runs through `W32RUN` by itself; `W32RUN DXTEST` does the same) or
`V86TEST` (DOS programs). For a bare program name, W32RUN tries the regular loader
directories and the current directory before searching `PATH`. Use
`W32RUN C:\TESTS\DXTEST` to select that copy explicitly. System DLLs
are found next to `KERNEL32.DLL` and in the system folder
(`GetSystemDirectory`). All the commands in this document are typed at
the DOS prompt after `Shut Down`, unless a section says otherwise.
Programs of your own (Winamp, IrfanView, games) go anywhere on C:.

**Size.** The image is about 120 MiB (243 cylinders of 16 heads x 63
sectors), about 116 MiB of it free. A card sold as 128 MB holds about
122 MiB, so it fits on any card from 128 MB up; the rest of a bigger card
stays unused. `make system SYSTEM_MB=n` makes another size (16 to 2047).
`make system VCREDIST=1` adds Microsoft's Visual C++ runtime installers
in `C:\VCREDIST` for testing programs that need them ([VCREDIST.md](VCREDIST.md)).
`make system DRIVERPACK=1` adds a pack of Windows 98 drivers in
`C:\DRIVERS`, and the disk grows by its size ([DRIVERPACK.md](DRIVERPACK.md)).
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

Afterwards the card is an ordinary FAT16 disk: any computer can copy
files to it. Into the image itself, mtools copies them:
`mcopy -i system.img@@32256 PROGRAM.EXE ::/`.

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
CPU, too little memory), `W32RUN` says there is no DPMI host and the
DOS prompt stays; `C:\WINDOWS\W98RW` can be
started by hand. A red `win98rw PANIC` line at any time: send a photo
and the kernel log (next section).

## The kernel log

The kernel writes `C:\W98RW.LOG` only when C: is a writable FAT volume
on an IDE disk managed by the kernel. With a USB drive as C: or with
`DISK=BIOS`, the kernel leaves both log files untouched. An existing
file can then be from an older boot. On a supported drive the kernel
saves the log as follows (`kernel/klog.c`):

- every 2 seconds when there is something new, when the desktop ends
  (`Shut Down`) and before a restart;
- on a kernel panic, at once: the red `win98rw PANIC` line is the
  file's last line. The disk is written by polling with interrupts off,
  whatever it was doing (only on IDE disks addressed by LBA, which every
  CF/SD adapter is);
- what the log said before the file could be made (the boot up to the
  disk driver) comes first: the kernel keeps 32 KiB of it in memory.

The file is 256 KiB, read-only, made again at each start; the log of the
previous start becomes `C:\W98RW.OLD`. So after a crash the log is in
`W98RW.LOG` until the next start, and in `W98RW.OLD` after it: restart
once at most before copying it. Lines end in CR LF; the text ends at
the line `----- end of log -----`, followed by spaces up to 256 KiB.
The marker can span two sectors. In the last sector of the file, the
snapshot may omit the last few bytes to fit the marker. The live buffer
keeps those bytes until the sector fills. Writing then continues a
quarter of the way into the file, preserving the beginning of the boot.
After a wrap, text past the marker belongs to the previous pass.

To read it, take the CF/SD card out and copy the file on another
computer, or at the DOS prompt `TYPE C:\W98RW.LOG | MORE`, or open it in
`FM`. The setting "Kernel log file" on the win98rw settings page
(`LOGFILE`, [SETTINGS.md](SETTINGS.md)) turns it off. The kernel also
writes its log to QEMU's and 86Box's debug port (`-debugcon`, test
images only), to a USB serial adapter ([USB.md](USB.md)) and to the
serial port ([SERIAL.md](SERIAL.md)); the file
holds the same lines.

**86Box.** Set the machine up from one of our profiles
([../86box/README.md](../86box/README.md)). In its settings, Storage,
Hard disks: Add, Existing, `system.img` on IDE channel 0:0, with 63
sectors, 16 heads and 243 cylinders (the default size; for another
`SYSTEM_MB` the build prints the cylinders). Remove the floppy image so
the BIOS boots from C:.

**QEMU.** `qemu-system-i386 -cpu pentium3 -m 64 -hda system.img`.

**VirtualBox.** VirtualBox does not attach a raw `.img` as a hard disk.
The workflow `VDI` (Actions → VDI → Run workflow, by hand) turns the
newest CI disk into `system.vdi` (artifact `win98rw-system-vdi-<cpu>`,
[STRUCTURE.md](STRUCTURE.md#ci)); for a local build convert it with
`VBoxManage convertfromraw system.img system.vdi --format VDI` (or
`qemu-img convert -f raw -O vdi system.img system.vdi`). New virtual
machine, type "Windows 98", without a new hard disk; then in Storage
attach `system.vdi` as the primary master of the **IDE** controller
(the kernel drives IDE disks only, not SATA/AHCI), 64 MiB of memory or
more, graphics VBoxVGA, audio Sound Blaster 16.

**Another DOS.** `W98RW.COM` and `W98RW.SYS` also start from any
bootable DOS medium: copy them into one folder and run `W98RW`. Boot
without EMM386, JemmEx and HIMEM: the loader refuses to work under them
and says so.

## The step-by-step disk in 86Box

`interactive.img` shows the start step by step, which helps when the
system disk does not come up.

1. Attach `interactive.img` as the hard disk instead of `system.img`
   (Storage, Hard disks, as in the previous section, with the cylinders
   `make images` printed for it) and boot from C:. EMM386/JemmEx are
   not needed.
2. Expected output: `RESULT: PASS` from the loader, then `V86TEST: PASS`,
   `XMSTEST: PASS`, `EMSTEST: PASS`, `VCPITEST: PASS`, `PICTEST: PASS`, `DPMITEST: PASS`, `VMTEST: PASS` and
   `VXDTEST: PASS` (during VMTEST the screen switches to the second VM
   for a second and back). Without the `BLASTER` variable `SBTEST`
   prints `SBTEST: SKIP`. Then come `SNDTEST`, `DSTEST` and the shell.
   If something hangs or a red `win98rw PANIC` line appears, send a
   photo.

## Several DOS machines

`NEWVM` without arguments starts a second command shell in a new VM and
shows its screen; `NEWVM command` runs the command in a new VM in the
background. Ctrl+Alt+F1 … F8 switch the screen and keyboard between
VM 1 … 8; `EXIT` in the second shell closes the VM. What to check: `DIR`,
`VER`, `TYPE` work in both shells, `CD` in one VM does not change the
current directory in the other, after `EXIT` the screen returns to VM 1.
Switching works only between VMs in text mode. Every VM has a DPMI
host of its own, so a DOS/4GW program runs in any of them
([DOSRUN.md](DOSRUN.md#dpmi-in-dos-windows)).

VMTEST once hung on the Pentium III profile (2 of 90 local boots in
#10, on QEMU 8.2): a VM looped at F000:D3D2, in the IRQ stack switch of
SeaBIOS 1.16.3. It no longer happens. From 2026-12-03 to 2026-12-11 CI
booted the full test sequence on the Pentium III profile for all three
builds about 740 times (QEMU 11.1) without a VMTEST hang. On 2026-12-15
the full sequence on that profile passed VMTEST on 104 of 104 boots:
36 on QEMU 8.2 and 56 on QEMU 11.1 with the P2/Crusoe build, 12 on QEMU
11.1 with the Pentium MMX build. The kernel does not switch VMs while
one is inside the ROM BIOS (`in_bios` in `kernel/vm.c`). To check
again, boot the sequence repeatedly:
`REPEAT=30 PROFILES=pentium3 TEST_GROUPS=main make CPU=p2 test`.

## EMS and upper memory

Every DOS VM gets expanded memory and upper memory blocks of its own
([EMS.md](EMS.md)). What to check on a laptop:

1. At the DOS prompt after `Shut Down`: `EMSTEST`. It ends with
   `EMSTEST: PASS`; a `FAIL` line names the check.
2. `MEM /U` (or `MEM /C`) lists the upper memory; `LH` of a small TSR
   (a mouse or keyboard driver) puts it there. In a DOS window
   (MS-DOS Prompt) the same works, and what one window loads high is not
   in another.
3. A game or program that needs EMS (it says so, or its setup has an
   "EMS" choice) runs in a DOS window.

Send what `MEM /U` shows and the kernel log's `ems:` lines
(`C:\W98RW.LOG`, [above](#the-kernel-log)): they say where the page frame went and how much upper
memory there is. If a
device stops working with win98rw (a PC Card, a network card), try the
setting "Upper memory for DOS" = `OFF` on the win98rw settings page and
say whether that helps.

## DOS games from the desktop

A DOS program that needs DPMI (DOS/4GW and the like) started from the
desktop opens in a DOS window with a DPMI host of its own; with
"Unload the desktop for DOS programs" on (win98rw settings page) it gets
the whole machine while the desktop is out of memory instead
([DOSRUN.md](DOSRUN.md)). What to check on a laptop:

1. In FM, start a DOS/4GW game (or `C:\TESTS\DPMITEST.COM`): a DOS
   window opens and the game runs there; Alt+Enter takes it to full
   screen with its sound and mouse and back. With the unloading option
   on (and the DOS windows closed), the screen goes to text mode
   instead, and after the game ends the desktop comes back with FM and
   the other programs as they were.
2. At the DOS prompt after `Shut Down`: `W32RUN DRUNTEST`. It runs
   `DPMITEST` from a small desktop three times and prints how long the
   desktop took to go out and come back, how big its image was and
   where it went (`in memory`, `on disk`), then `PASS`. On a machine with
   less than 20 MiB free the first run puts the image on disk.

Send the lines DRUNTEST prints and the name of any game that does not
start or does not bring the desktop back.

## Sound

### Sound Blaster 16 from DOS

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

### Sound in Win32 programs (WINMM)

`W32RUN SNDTEST` checks our `WINMM.DLL`: timers (`timeGetTime`,
`timeSetEvent`), `waveOut` sound output, `PlaySound`, the mixer and
`mmio`. WINMM looks for a card in this order:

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
`SNDTEST: MCI wave audio played`. AVI files play through the `avivideo`
driver (see "Video" below). CD audio through MCI (`cdaudio`) is checked
by CDW32 on the system images' CD (see the IFS run): QEMU's drive has one
data track and no audio, so the checks are the table of contents, the
time formats and a silent play that ends after its length.

### PC speaker

Without a sound chip (the Libretto 20CT, or 86Box's `libretto-20ct.cfg`
profile) WINMM plays through the PC speaker. Wave sound and DirectSound
play as 8-bit mono up to 18643 Hz: other formats are converted down, 22
and 44 kHz to 16 kHz. The speaker is driven by pulse width
(`kernel/pcspk.c`): while sound plays, the timer interrupts 18643 times a
second and each tick sets the speaker's duty cycle to the next sample.
That costs processor time while something plays (on a 486 DX4/75 we
expect about a tenth) and nothing otherwise. `SET W98RW_PCSPK=80` lowers
the carrier to 14915 Hz (fewer interrupts; 40 to 149 PIT counts a tick,
64 by default), `SET W98RW_PCSPK=0` turns the speaker off as a sound
device. The kernel log shows `pcspk: 11025 Hz samples on a 18643 Hz
carrier` when a sound starts.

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

QEMU's speaker plays only square waves, so the samples cannot be heard
there (the automatic tests read them back from the kernel's log). In
86Box they can: it emulates the speaker's output as it is.

### Native Windows 98 sound drivers

WINMM can play through a sound card's own Windows 98 driver: the 16-bit
`.DRV` that its INF installs, loaded by `W16HOST.DLL`, with the card's VxD
loaded by the kernel ([cleanroom/mmsystem-drivers.md](cleanroom/mmsystem-drivers.md)).
The backend is `native`, tried after `wdm` and before our own chip
drivers; it takes the first wave driver the registry lists under a
`MEDIA` class key. `SET W98RW_SOUND=native` asks for it by name;
`SET W98RW_DRV16=FILE.DRV` names the driver by hand (it then runs without
a device node unless the registry has one). The log shows
`winmm: <device name> (native)`.

Device nodes for the driver's VxD: a PCI card whose driver key names a VxD
gets one from its PCI resources; a Sound Blaster from `BLASTER`; a Windows
Sound System codec from `SET W98RW_WSS=A530 I9 D3` (`ROOT\*PNPB007\0000`).
Install the card with `DRVINST` from its INF first.

Testing locally with Windows 98's own drivers (never commit them): take
the Sound Blaster 16 section of the CD's `WAVE.INF` with `SB16.VXD`,
`SB16SND.DRV`, `SBFM.DRV` and `CSPMAN.DLL`, install it with `DRVINST`
into a scratch `WINDOWS` directory on a hard disk image, then run
`SNDTEST` and `DSTEST` with `BLASTER=A220 I5 D1 H5 P330 T6` and QEMU
`-device sb16`.
Observed: the Sound Blaster 16 driver plays in QEMU and SNDTEST passes;
its latency check (43: sound within 100 ms after a `Sleep`) sometimes
fails because that driver queues more ahead. QEMU's `es1370` drops byte
writes (no interrupts for byte-writing drivers) and its `cs4231a` has no
WSS ID port, so those native drivers cannot be checked in QEMU.

In CI, `native.img` (group `sound`) runs `SNDTEST` and `DSTEST` through
the hand-made test driver `W16SND.DRV` (`tests/w16snd.asm`): no hardware,
it marks headers done by `timeGetTime` and answers `GETPOS`. A second
test driver, `W16MID.DRV` (`tests/w16mid/`, C), loaded through
`W98RW_DRV16MORE`, has a MIDI output device and a mixer: SNDTEST checks
117-123 send it short and long MIDI messages, set its volume, and see the
wave volume reach its mixer.

### DirectSound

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

### Recording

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

### DirectMusic

`W32RUN DMTEST` lists the DirectMusic ports, loads a MIDI file and a DLS
collection from memory and plays them through the performance
([directx/dmusic.md](directx/dmusic.md)). You hear: about 0.6 s of D5 on
a flute-like tone (587 Hz) from the software synthesizer, 0.6 s of a
1837 Hz sine (the DLS instrument), then 0.6 s of D5 on the FM chip. It
prints the length of the first segment (about 8496000, in 100 ns units:
0.6 s at 120 beats a minute and 0.25 s at 240) and the synthesizer's CPU
load in tenths of a per cent. Expect `DMTEST: PASS`; without an FM chip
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

## DirectInput and joysticks

`W32RUN DITEST` runs the DirectInput checks that need no input, then
shows the keys held down (DirectInput key codes in hex), the mouse
movement, wheel and buttons, and the first joystick live in its window
until Esc. Press a few keys, also the grey arrows, Right Ctrl and Pause,
move the mouse and turn the wheel: each key must appear while held and go
when released, and the numbers follow the mouse. Without a DOS mouse
driver the kernel drives the PS/2 mouse itself (the log says `input:
PS/2 mouse on`); with one (CuteMouse) DirectInput reads it through INT
33h ([directx/dinput.md](directx/dinput.md)).

### The joystick in 86Box and on a laptop

QEMU has no game port, so only 86Box and real machines test a joystick.
In 86Box choose a sound card with a game port (Sound Blaster 16 or AWE32)
and under Settings > Input devices a joystick type ("2-axis, 4-button
joystick" first, then "4-axis, 4-button joystick" or a "CH Flightstick
Pro"), and map a host gamepad or the keyboard to it. On a laptop the
game port is on the docking station or the port replicator (Libretto
70CT, VAIO Z505 dock) or a sound card in the dock. Boot `input.img` as
the hard disk (on the system disk: `W32RUN DITEST`, then `W32RUN CONTROL joystick`):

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

`W32RUN DXTEST` checks our `DDRAW.DLL`: interfaces, display modes,
surfaces, `Blt` with colour keys, stretching and clipping, `GetDC`,
palettes, flipping, lost surfaces, and prints blitter speeds. The screen
changes modes several times, then moving sprites show for eight seconds;
expect `DXTEST: PASS`.

For [colour keys](cleanroom/ati-base.md#stored-keys-after-an-error),
DXTEST checks that a missing key leaves pixels alone and a failed
SetColorKey preserves the previous value. HALTEST checks system to
video copies and compares Blt and BltFast with both test drivers.
W16RECT takes single source and destination keys in the callback.
W16DISP leaves both comparisons to software.

The [software stretch cases](cleanroom/ati-base.md#software-stretch-sampling)
in DXTEST compare source positions against Windows 98 SE at 8, 16
and 32 bpp. Run `W32RUN DXTEST /T` for the unattended version. This
checks both axes, mirrors, transparency, odd origins and the area
outside the destination. The 16-bit test also reduces a 513-pixel
row to 259 pixels, crossing the column table boundary.

With W16DISP and W16RECT, HALTEST makes GetBltStatus report busy
while a [software copy](cleanroom/ati-base.md#software-copies-after-a-hardware-fill)
needs a video surface. It checks the number of completion polls for
video sources and destinations, and that a system memory fill skips
the check. It also compares [video source samples](cleanroom/ati-base.md#sampling-from-video-memory)
on reduction, expansion and a doubled width with fewer rows.

HALTEST compares the [alpha fields](cleanroom/ati-base.md#alpha-flags-on-blt)
that W16THAL receives. W16RECT advertises an 8-bit constant and
W16DISP lists no constant depths. Check invalid DDBLTFX inputs,
preservation of the caller's values and the HAL's copy of the
flags and constants. The fixture also checks inheritance of the
display format and the explicit format of FourCC surfaces.

For [depth surfaces](cleanroom/ati-base.md#depth-surfaces) HALTEST
requests a 33×32 Z16 buffer with default placement. W16DISP requires
the old depth field and returns a 128-byte pitch. Its depth fill
must reach W16THAL. W16RECT has no depth support, so the HEL fills
a system surface with a 72-byte pitch. DXTEST repeats the software
case with emulation only. Both tests check the DD7 mask requirement,
32-bit system storage and pixel readback.

DXTEST and HALTEST also check [alpha surfaces](cleanroom/ati-base.md#alpha-surfaces-and-textures).
W16DISP accepts 2-bit and 8-bit alpha-only offscreen formats and
declines alpha textures. Exercise both the explicit refusal and the
unhandled 4-bit case. Check legacy flag rejection, RGB texture
placement and the contents of an alpha texture after failed drawing.
D3DTEST uses a 32-bit alpha texture without an explicit mask. A
software alpha test must preserve the background on just one half.

DXTEST and the two 8 bpp HALTEST fixtures check the
[HEL palette flags](cleanroom/ati-base.md#hel-palette-formats)
in DX3, DX5 and DX7 DDCAPS buffers. They query the HEL alone and
alongside the device, then create 2, 4 and 16-entry palettes with
RGB entries and byte indices. Each read must return the original
values. DXTEST also covers reserved black and white and ALLOW256.

On the laptops, check with a full-screen DirectDraw game or DXTEST's
sprites:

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

Direct3D, each with pixel checks on the software rasterizer:

| Command | Checks | Expect |
|---|---|---|
| `W32RUN D3DTEST` | Direct3D 3–7 ([directx/d3d.md](directx/d3d.md)) | `D3DTEST: PASS` |
| `W32RUN D3D8TEST` | Direct3D 8 and its vertex shaders ([directx/d3d8.md](directx/d3d8.md)) | `D3D8TEST: PASS` |
| `W32RUN D3D9TEST` | Direct3D 9 | `D3D9TEST: PASS` |
| `W32RUN RMTEST` | Direct3D retained mode ([directx/d3drm.md](directx/d3drm.md)); a turning cube in a window for a few seconds | `RMTEST: PASS` |

Switches for comparing code paths: `SET W98RW_DDCPU=486` (or `pentium`,
`mmx`) and `SET W98RW_D3DSPAN=generic`
([directx/ddraw.md](directx/ddraw.md), [directx/d3d.md](directx/d3d.md)).

## Video

`W32RUN AVITEST` checks Video for Windows ([directx/video.md](directx/video.md))
with the files next to it. It decodes every frame of four videos
(`CVID.AVI` Cinepak, `MSVC.AVI` Microsoft Video 1, `RLE.AVI` Microsoft
RLE, `IV32.AVI` Intel Indeo 3) and compares them with the expected pictures, draws an RLE frame
twice its size and plays the Cinepak video in its window. It converts
each video's sound (IMA ADPCM, Microsoft ADPCM, 8-bit PCM) to 16-bit PCM
with `MSACM32.DLL` and plays the ADPCM sounds through the wave mapper.
Then it plays the videos through MCI: `CVID.AVI` in its window (a 660 Hz
tone), `MSVC.AVI` full screen (880 Hz), `RLE.AVI` (550 Hz), and `RLE.AVI`
again in an MCIWnd window. Last, it decodes the MPEG-1 file `MPEG1.MPG`
through AVIFile and plays it through MCI (1650 Hz). Expect
`AVITEST: PASS` and a `speed:` line with frames per second. To compare
with Windows 98, put `AVITEST.EXE`, `CVID.AVI`, `MSVC.AVI`, `RLE.AVI`
and `IV32.AVI` in a writable directory and run `AVITEST /AVI`. This
requires an Indeo 3 decoder and writes `AVITEST.LOG`. It skips MPEG-1
and leaves the registered MPEG handler alone.

For the full test on Windows 98, also supply `MPEG1.MPG`, `MPEG1.REF`
and `MPGFILE.DLL` alongside the program. Use a disposable copy of the
reference system. Running without `/AVI` calls `DllRegisterServer` in
`MPGFILE.DLL`, which changes the registered MPEG handler.

`W32RUN QZTEST` plays the same videos through DirectShow: the filter
graph from `CoCreateInstance`, `CVID.AVI` in a child window (to the end,
to a stop position, paused with a seek, full screen), the picture checked
by CRC, then `MSVC.AVI` in the graph's own "ActiveMovie Window" and
`RLE.AVI` stopped part way; then, through `AMSTREAM.DLL`, `CVID.AVI`
streamed frame by frame into a DirectDraw surface. Expect `QZTEST: PASS`;
on Windows 98 with DirectX Media it writes `QZTEST.LOG`.

## Winamp and IrfanView

The programs are not part of the project: take them from your own copies
(Winamp 2.9x with `IN_MP3.DLL` and `OUT_WAVE.DLL`, IrfanView 4.44
`i_view32.exe`). Put them anywhere on C:; the shell's Start menu
(`C:\WINDOWS\SHELL.INI`) expects Winamp in `C:\PROGRA~1\WINAMP` and
IrfanView in `C:\PROGRA~1\IRFANV~1`. Or start them from DOS with
`W32RUN WINAMP.EXE`, `W32RUN I_VIEW32.EXE PICTURE.JPG`. Winamp plays MP3
through WINMM (set `BLASTER` for a Sound Blaster) with its skin,
equalizer, playlist and preferences; IrfanView opens BMP and JPEG. Known
flaw: the Winamp browser window stays empty. `W32RUN APPTEST` checks the
same APIs without the programs. A call to a function we do not have
fails and leaves a line in the log, or ends the program with a box
([API gaps](#api-gaps)); send the line.

`APPTEST` check 43 reads its own version resource twice, once at the
start of an allocation and once two bytes into it. The second read
checks the fixed version 1.2.3.4, the product name APPTEST through
both VerQueryValueA and VerQueryValueW, and the language and code
page through VerQueryValueW. This reproduces the alignment of the
[BASE version query](cleanroom/win16-display.md#display-version-query)
without a display driver.

## GTA (Windows version)

The Windows version of Grand Theft Auto (the 1997 game as re-released
in 2002: `Grand Theft Auto.exe`, SciTech MGL over DirectDraw, Miles
sound, Smacker video) is not part of the project either. Copy its
folder anywhere on C: of a system disk of 200 MB or more; it needs the
registry entries its setup writes (`HKLM\SOFTWARE\DMA Design\Grand
Theft Auto`: `Language`, and the key scan codes in `Controls`). It
goes the Windows 95/98 way, through SciTech WinDirect (`WDIR32.DLL`
thunks to the 16-bit `WDIR16.DLL`, see
[cleanroom/win16-thunks.md](cleanroom/win16-thunks.md)), and runs in
QEMU on the P-MMX profile: menus, the city, sound, the arrows and Ctrl.
`SET W98RW_W16TRACE=1` in `AUTOEXEC.BAT` logs the 16-bit side (every
Win16 call and INT 21h) to the debug console.

## Games

Which games were run, how far each got and what is open:
[GAMES.md](GAMES.md). None is part of the project; use your own copies.
To try one on a laptop or in an emulator:

- **Room.** `make system SYSTEM_MB=2000` makes a system disk with room
  for installed games (at most 500 on a BIOS without LBA, see above).
- **The CD.** A real drive on the laptop; in QEMU `-cdrom GAME.ISO`, in
  86Box an image with a cue sheet, which keeps the audio tracks. With
  one partition on the disk the drive is D:.
- **A Windows game.** Start → Run (or the file manager): the CD's setup
  program. The shortcuts it makes show under Start → Programs.
- **A DOS game.** Start it from the file manager, or type its name in
  MS-DOS Prompt; Alt+Enter takes it to the full screen and back. For
  sound set `BLASTER` first ([Sound](#sound-blaster-16-from-dos)).
- **A DOS game that needs VCPI** (it ends at once in the window, and the
  window then offers MS-DOS mode): Yes ends the desktop, runs the game
  alone and starts the desktop again when it ends; the game is
  remembered ([VCPI.md](VCPI.md#ms-dos-mode)).
- **From a DOS window** a Windows program starts by its name, and
  `START [/W] NAME` starts a program or opens a document.

Send the game's name and version, how far it got, a photo of what went
wrong and the kernel log ([`C:\W98RW.LOG`](#the-kernel-log)), or at least its last lines.

## Win32

`W32RUN W32TEST` is a console program that works through our
`KERNEL32.DLL`: memory, files, modules, two child processes, threads,
events, mutexes, semaphores, critical sections, preemption of a thread
that calls nothing, structured exceptions (handlers, RtlUnwind, a child
process that crashes). Expect `W32TEST: PASS`. Check 103 includes
[`SleepEx(0, TRUE)`](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleepex).
With an APC queued it must run the callback and return
`WAIT_IO_COMPLETION`. With no APC it must return zero and give a
ready thread a turn. The test checks the peer's exit code without
blocking on its handle. See the [86Box startup check](BENCH.md#zero-time-alertable-sleep).

<a id="shared-dll-data"></a>

Checks 130–134 in W32TEST load two DLLs built from `tests/w32tdll.c`
with the same unavailable preferred address. W32TMIX keeps the
counter in a private .bss. W32TSHR marks all writable sections shared.
Only W32TSHR should relocate into win98rw's shared arena. A child
first refuses process attach, retries, increments the same counter as
the parent and unloads its copy. It loads the DLL once more and leaves
it to process exit. After the parent's last FreeLibrary, reloading must
start the count again. See the [Windows 98 SE comparison](cleanroom/win16-display.md#dlls-with-shared-writable-sections).

W32TEST opens 30 files at once. On a disk of your own,
`FDCONFIG.SYS` (or `CONFIG.SYS`) needs `FILES=40`
or more, as on our images, or it stops with `FAIL 72`. `W32RUN CRTTEST`
is an ordinary C program through our `MSVCRT.DLL`; checks 24-36 look up
by name the calls Windows 98's `MSVCRT.DLL` has beyond the basics
(finding files, `_dup`, drives, `_ecvt`, the extra math, `_spawnl` of
itself, the wide calls, the C++ classes' vftables and `type_info`).

Run `W32RUN W32TEST /CPU` in the test directory to see the x86 family
and [Win32 processor features](BUILD.md#processor-information-at-run-time).
The output includes the model and stepping for Pentium and later.
Checks 123–125 compare GetSystemInfo and IsProcessorFeaturePresent to
an independent CPUID query, with an EFLAGS.ID check first. The full
W32TEST also runs these checks. On the same i486 build in QEMU,
`-cpu 486` gave family 4 with CX8, MMX and TSC all clear. With
`-cpu pentium3,mmx=off,tsc=off` family 6 had only CX8 set.

`W32RUN GUITEST` is a windowed program through our `USER32.DLL` and
`GDI32.DLL`. The screen switches to 640x480 graphics and the program runs
its checks (windows, drawing with pixel checks, mapping modes, curves and
paths, metafiles recorded and played back, messages, timers, the
controls, MessageBox, menus, resources, a second GUITEST as a separate
process, a third one that crashes and its fault box, a second thread with
its own window), then leaves a "GUITEST: all checks passed" window: you
can type in it, select with the mouse and keys (Tab, arrows, space), open
the menu (Alt+letter, F10, the mouse), move the window and resize it by
its frame. The Close button or Esc closes it and the program prints
`GUITEST: PASS`. Another resolution or depth: `SET W98RW_VIDEO=800x600`
or `SET W98RW_VIDEO=800x600x16` before starting (the video card needs
such a VBE mode; without the variable the mode of the control panel's
Display page is used, 640x480x8 at first).

GUITEST /T checks 153–157 compare the initial 8 bpp system palette
and [16-bit GDI pixels](cleanroom/ati-base.md#gdi-pixel-colours) with
Windows 98 SE. Check the result of SetPixel, GetPixel and
GetNearestColor and the underlying DIB words for RGB555 and RGB565.
Copy a pixel into a 32-bit DIB and another back to 16 bits. Look for
`desktop palette and 16-bit pixels: PASS` before the window tests.

GUITEST /T checks 159–163 cover [system and halftone palettes](cleanroom/ati-base.md#system-and-halftone-palettes)
at 8 bpp and after switching to 16 bpp. They check the order of all
256 colours, the flags, partial reads, the default palette handle
and the effect of selecting a DIB section into a compatible DC.
The same test with GDI32 from e4d4a62 fails at check 159.

GUITEST /T checks 164–166 inspect 4×4 RGB555 and RGB565 DIB sections
after FillRect and a partial PATINVERT with a shifted brush origin.
They compare the [stored words](cleanroom/ati-base.md#solid-brushes-at-16-bpp)
directly, including a dark colour that must give solid black.

GUITEST /T checks 167–169 use the same 16-bit DIBs. Draw the
interior of four shapes under R2_XORPEN, mask a source with a
shifted brush using MERGECOPY, then double the source dimensions
with SRCCOPY and PATPAINT. Check both the brush phase and bit 15
against the [SE comparison](cleanroom/ati-base.md#brushes-in-shapes-and-source-blits).

GUITEST /T checks 170–173 read the RGB565 words of a 23×13 ellipse,
an even-sized ellipse with NULL_PEN and a rounded rectangle with
8×8 corners. The clipped XOR case checks that the pen acts on
the [brush already on the edge](cleanroom/ati-base.md#ellipse-and-rounded-rectangle-outlines).

GUITEST /T checks 174–175 encode X and Y in adjacent nibbles of
the source word. Compare all 256 destination words in RGB555 and
RGB565 after [16-bit stretching](cleanroom/ati-base.md#stretchblt-sampling-at-16-bpp).
Cover the four stretch modes, odd destination X, the spare bit,
a one-pixel size change and a clipped reduction in X combined
with expansion in Y.

GUITEST /T checks 176–180 use [one 16-bit bitmap](cleanroom/ati-base.md#stretchblt-within-one-bitmap)
as both source and destination. Check the complete output of an
in-place expansion and a reduction around a hole. Use XOR to
distinguish the order of the extra row, column and corner. An
incomplete source group must leave its destination word unchanged.
Finally move an unscaled rectangle down one row through a split
clip and check all the words again.

GUITEST /T checks 181–188 cover [mirrored 16-bit copies](cleanroom/ati-base.md#mirrored-stretchblt-at-16-bpp).
Reflect an expansion on both axes, reduce in place with AND and
XOR around a hole, then compare equal and unequal negative widths.
Use OR to reduce fourteen columns to one. Leave the destination word
unchanged for a group extending past the right edge of the source.
Reverse a row in place and check the spare bit of RGB555. Reflect
7×8 to 8×7 to distinguish ordinary stretch sampling from the
one-pixel shortcut.

GUITEST /T checks 189–197 exercise [StretchDIBits at 16 bpp](cleanroom/ati-base.md#stretchdibits-at-16-bpp).
Use a nonzero source Y in each storage order, then check equal
negative widths and the signed row count. Compare SRCCOPY with
SRCINVERT for 7×8 to 8×7. Pass the destination bits as input to
a reflection, a copy around a hole and a packed reduction. Check
the words on either side of a pair boundary. Keep a separate
SetDIBitsToDevice check for the top-down scan-line origin.

GUITEST /T checks 198–201 cover [RGB555 and RGB565 conversions](cleanroom/ati-base.md#converting-rgb555-and-rgb565).
Check white and an odd green level after BitBlt. Compare a one-pixel
change with a reduction at odd X. Reverse eight pixels with
SRCINVERT to check that conversion precedes the raster operation.

GUITEST /T checks 202–207 cover [16-bit and true-colour transfers](cleanroom/ati-base.md#scaling-between-16-bit-and-true-colour-dibs).
Copy the RGB555 spare bit to 32 bpp and back. Inspect the fourth
byte across an excluded area and a row boundary. Clip a negative
width to its last column and compare the two stretch calls.
Expand to a 13-pixel BGR row and reduce back to 16 bits. Check
the padding separately.

GUITEST checks 149–151 show a topmost tool window without activating
it, show a splash screen, then close it. The tool window must stay
inactive. This covers the [Jazz Jackrabbit 2 startup](GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
without requiring a game or a particular display driver.

Any Win32 program of your own starts the same way: `W32RUN PROGRAM.EXE
arguments`. On a 486 and Pentium the kernel emulates Pentium Pro
instructions (CMOV, FCMOV, FCOMI) if a program uses them; CPUID does not
change. To turn the emulation off: `SET W98RW_P6EMU=0` before starting
`W98RW`.

### API gaps

A program that imports a function our DLLs do not export still loads.
When `tools/w32stubs.py` knows the function (from Wine's `.spec` files:
the Windows 98 DLLs' exports and the size of their arguments), the
import is bound to a stub that behaves like the stubs of Windows 98
itself: it returns 0 (or -1 for the functions that return a handle that
way, `CreateFileW`, `FindFirstFileW`, ...), sets
`ERROR_CALL_NOT_IMPLEMENTED` and logs `W32RUN: DLL!function is not
implemented: it fails as on Windows 98` once. An import it does not know
raises exception C0000139 when called, as before. Regenerate the table
after adding exports:

    python3 tools/w32stubs.py WINE_SPEC_DIR build WIN98_EXPORTS.tsv > w32/kernel32/stubtab.c

`tools/apigap.py` lists what is still missing: `apigap.py exports DIR`
writes the exports of a Windows 98 installation (names and ordinals
only) as the reference, `apigap.py imports DIR` the imports of a game's
or program's files, and `apigap.py gap REF.tsv build [IMP.tsv]` what of
either our DLLs lack. Functions that Windows 98 really implements are to
be implemented for real; the soft stub is a safety net, logged so that
the gap shows.

### Shared VirtualAlloc on Windows 98

W32TEST checks 126–129 cover the Windows 9x allocation flag 08000000h
used by the [Rage Pro HAL](cleanroom/win16-display.md#win16-escape-during-driverinit).
The child allocates 138A8h bytes, writes the first and last bytes and
exits with the address. The parent queries the allocation, reads both
bytes, frees the block and reserves two pages at that address. After
committing both pages and decommitting just the first, VirtualQuery
must report separate runs. Committing the first again reads back zero.
The same test failed at 126 on the previous KERNEL32 and passed on
the i486 build in QEMU with both 486 and Pentium III CPUs.

The control on Windows 98 SE used the Rage Pro PCI profile in 86Box.
With PAGE_READWRITE and flags 08003000h, requests for 28h and 138A8h
bytes returned 8250D000h and 82865000h. VirtualQuery reported
MEM_PRIVATE, MEM_COMMIT, PAGE_READWRITE and lengths 1000h and 14000h.
A child read and changed a byte at the same address. A second check
passed an allocation from the child to the parent as above. After
the child exited, the parent could still read its byte and release
the allocation. With 08002000h a two-page reservation reported
MEM_RESERVE and PAGE_NOACCESS. A plain 3000h request for 28h bytes
returned 00750000h. The addresses illustrate placement on that boot.
win98rw uses its own [shared arena](STRUCTURE.md).

### Heap damage

W32TEST 111–117 exercises empty heaps, partially committed arenas,
allocations in multiple arenas, a different heap's handle, a freed
block, coalescing and the shared heap. `HeapValidate(h, 0, NULL)` walks
the blocks in arena order and checks their sizes, links and the hint
used by first-fit allocation. With a pointer it also checks that the
address starts a live block in that heap. The normal build can check
the layout this way. Finding writes into a freed block's body needs the
diagnostic build below.

System DLLs (DirectDraw, Direct3D, DirectSound, USER32, GDI32) keep their
objects on KERNEL32's shared heap, as Windows 98 does. A program that
still uses an object a DLL has already freed (a reference count that is
too low) writes into that shared heap, and another process may hang or
crash much later. KERNEL32 then logs `heap ... is damaged` instead of
looping. To find such a write, build with the heap checker:

    make images MINGW="i686-w64-mingw32-gcc -DK32_HEAPCHECK"

Every block then gets a guard after its end, a freed block is filled with
FEh and keeps the addresses of the calls that made and freed it, and heap
calls check the guards and the freed blocks. The first damage found is
logged to the debug port as `heapcheck: ...` with both addresses; a
program that calls a method of a freed COM object crashes at once, at an
address made of code bytes. Wine's conformance tests
(`scripts/winetest.sh`) are a good load for it: they check the reference
counts of the DirectX objects.

## Shell and programs

The system disk boots into `SHELL`: a desktop with shortcuts and a
taskbar with a Start button. The menu and shortcuts come from
`SHELL.INI`. What to check:

- Start with the mouse and Ctrl+Esc (no DOS mouse driver is needed: the
  log says `input: PS/2 mouse on`); File Manager opens `FM.EXE`, Control
  Panel opens `CONTROL.EXE`, MS-DOS Prompt opens a DOS window;
- taskbar buttons: every program gets one, a click activates the window;
- Ctrl+Alt+Del opens Close Program (also over a DOS program that had the
  whole screen): the programs' windows, `[Not responding]` after one that
  stopped taking messages; End Task ends the chosen one, Esc closes the
  window. A program stuck inside a system DLL freezes everything: after
  5 s the log says `watchdog: thread ... has been in system code`, and
  Ctrl+Alt+Del ends it (`... ended by Ctrl+Alt+Del`); please send that
  log line if it ever appears;
- the clock in the corner of the taskbar; next to it the notification
  area: a program that keeps an icon there (Winamp can) shows it, the
  tip appears over it, clicks reach the program, and the icon goes when
  the program ends;
- on a laptop with an APM BIOS, the battery next to the clock and
  Stand By in the Start menu: what to check is in
  [cleanroom/apm.md](cleanroom/apm.md#7-on-real-hardware) (`APMTEST` is
  on the test disks only, not in `C:\TESTS`);
- the DOS window: `DIR`, `VER`; Alt+Enter switches it to full screen and
  back, `EXIT` closes it; drag over text with the mouse, then the right
  button copies it, and the right button with nothing marked pastes it;
  a DOS program that uses the mouse shows
  its block cursor, which follows the pointer, and gets the clicks
  ([MOUSE.md](MOUSE.md));
- FM: Tab switches panels, Enter opens, F5/F6 copy/move, F7 makes a new
  folder, F8 deletes, F10 exits (all keys in
  [../apps/fm/README.md](../apps/fm/README.md));
- Start → Shut Down returns to DOS;
- the desktop's menu: a right click on an empty spot of the desktop (or
  the Menu key, or Shift+F10) shows Refresh and Properties; on a desktop
  item, Open. Properties opens Control Panel → Display: pick a picture
  under Wallpaper (the `.BMP` files of `C:\WINDOWS`, or Browse...), then
  Center, Tile or Stretch, and Background color...; Apply shows it on the
  desktop at once and keeps it for the next start. Please note how long
  a stretched 640x480 picture takes to appear on the slowest laptops and
  whether moving windows over the wallpaper feels slower than over the
  plain colour;
- colour depth: Control Panel → Display, pick 640x480 (or the screen's
  size) with 16 bits, then 32 (or 24) bits, Apply. The screen changes at
  once, the taskbar and windows are repainted in true colour, FM and the
  DOS window still work; then back to 8 bits. A mode the BIOS of a laptop
  lacks is not in the list. Please note which depths each laptop offers
  and whether any of them leaves a garbled or black screen (photo). The
  next start uses the mode last applied (it is in the registry).

The programs can also be started on their own from DOS: `W32RUN SHELL`,
`W32RUN FM`, `W32RUN CONTROL`, `W32RUN DOSPRMPT`.

## Registry and RegEdit

The registry is stored as in Windows 98: `SYSTEM.DAT` and `USER.DAT`
next to `W98RW.SYS` (at startup you see `Registry: loaded ...`). There is
one registry for everyone: the kernel, drivers, DRVINST, the control
panel and programs see the same keys. A text `SYSTEM.REG` (REGEDIT4), if
placed next to it, is read at startup as an import (values from
`SYSTEM.DAT` win) and deleted after the first registry write. The files
of a real Windows 98 (hidden, from `C:\WINDOWS`) work too: copy them next
to `W98RW.SYS`, and programs and drivers will see its settings.

    W32RUN REGEDIT                               editor window, as in Windows 98
    W32RUN REGEDIT /C                            text-mode editor (HELP lists the commands)
    W32RUN REGEDIT FILE.REG                      import (/S: no message)
    W32RUN REGEDIT /E FILE.REG HKEY_CURRENT_USER export a branch (no key: everything)

The window has the key tree on the left and the values on the right.
Enter or a double click opens a key or edits a value, the right and left
arrows expand and collapse keys, Tab moves between the halves, Del
deletes, F2 renames, F5 refreshes. New keys and values: Edit > New; .REG
import and export: the Registry menu. A right click (or Shift+F10, or the
menu key) shows a shortcut menu: on a key Expand/Collapse, New, Delete,
Rename, Export and Copy Key Name; on a value Modify, Delete, Rename; below
the values New. Typing letters goes to the next key or value whose name
starts with them: letters less than a second apart make one prefix, and
the same letter again steps to the next name starting with it. The border between the halves and
the width of the Name column can be dragged with the mouse.

In text mode: `dir`, `cd Software`, `cd ..`, `set Name Text`,
`set Number dword:1f`, `del Name`, `md Key`, `rd Key`, `export`,
`import`, `exit`.

Changes are written to `SYSTEM.DAT`/`USER.DAT` two seconds after the
last one in a windowed program, and when a program exits (the old copy
stays as `SYSTEM.DA0`/`USER.DA0`, unless the disk is too full for both).
To check: change a setting in Control Panel, wait for the disk light,
switch the power off, and the setting must be there after the next boot.
`W32RUN REGEDIT /T` walks through the editor window by itself (keys,
values of all types, renaming, export, deletion, import, the shortcut
menus, search by the first letters); expect
`REGEDIT: PASS`.

## USB

On a laptop with USB (VAIO C1X and later), boot `system.img` with what
you have plugged in: a USB mouse, a keyboard, a flash drive, a hub.

- The mouse moves the desktop's pointer, the keyboard types in DOS
  windows and Win32 programs, and its Num Lock and Caps Lock lights
  follow the keys.
- The flash drive shows up as the next free drive letter (or keeps the
  letter the BIOS gave it). Copy a file on and off, wait two seconds,
  pull the stick, put it back: the letter returns and the file is there.
- With a USB serial cable (HL-340) in the laptop, joined to a second one
  in another computer ([USB.md](USB.md#serial-adapters-and-the-debug-link)),
  the other computer shows the kernel log from boot on.
- If something is not found: the laptop's model, what is plugged in and,
  if the serial link works, the kernel log's lines starting with `usb`
  (`SET W98RW_USBLOG=1` before `W98RW` adds every transfer). `SET W98RW_USB=OFF` gives the BIOS
  back its USB keyboard and disk emulation.

## Installing drivers

The settings live next to `W98RW.SYS`: `SYSTEM.INI` (`device=` lines in
`[386Enh]` load VxDs at startup) and the registry. Installing a driver
from a Windows 95/98 INF:

    W32RUN DRVINST /L FOLDER\DRIVER.INF          list of devices and their ids
    W32RUN DRVINST FOLDER\DRIVER.INF *PNPB003    install for a device

The driver files must be next to the INF (from Windows 98 CAB archives
they need to be extracted first); DRVINST lists the missing ones. An
example with your own copy of Windows 98: find the sound card INF
(`FIND "*PNPB003" C:\WINDOWS\INF\*.INF` there), put it together with
`SB16.VXD` in one folder, install it for `*PNPB003`, set `BLASTER` and
start `W98RW` without arguments: CONFIGMG loads `SB16.VXD` from the
registry by itself. Expect the line
`configmg: ROOT\*PNPB003\0000 started by SB16.VXD`, then `SBTEST /V`
gives `SBTEST: PASS`. (The test disks have the test driver installed
this way from `TESTDRV.INF`: their log shows
`configmg: ROOT\*PNPB003\0000: driver testvxd.vxd (registry)`.)

The `CONTROL.EXE` control panel does the same on its Drivers page: path
to the INF, Read INF, pick the device, Install.

Its Device Manager page (`W32RUN CONTROL devices`) lists every device of
the registry by class, those without a driver under Other devices. What
to check on a laptop: each device's Properties opens with General (its
status), Driver and Resources (the I/O ports, IRQ and DMA it was given),
and with the driver's own pages where the driver has them; ticking
"Disable in this hardware profile" and starting win98rw again leaves the
device stopped (the General page says so); Remove takes a device off the
list. Send a photo of any device whose status is not "working properly"
or whose sheet does not open.

On a system disk made with `make system DRIVERPACK=1`, drivers come from
the pack in `C:\DRIVERS` ([DRIVERPACK.md](DRIVERPACK.md)):

    W32RUN DRVINST /F          the devices of this computer and the best driver of each
    W32RUN DRVINST /F /A       install the best driver of every device without one

or Control Panel, Drivers, Find drivers, pick the device, Install. Send
the output of `W32RUN DRVINST /F > C:\DRVFIND.TXT` from each laptop: it shows
what the PCI bus and the PnP BIOS report there.

## Chip drivers on the laptops

Our own drivers for the display chips ([directx/hal.md](directx/hal.md))
are tested in CI on QEMU's Cirrus Logic 5446 and Radeon 7000. The laptops
with a chip we have a driver for: the Libretto 20CT (Cirrus Logic
CL-GD7548), the Libretto 70CT (C&T 65550), the VAIO PCG-C1X (NeoMagic
NM2200), the VAIO PCG-C1MW and the Flybook A33i (ATI Radeon Mobility M6),
the VAIO PCG-C1VP and PCG-Z505LE (ATI Rage Mobility M1).

The 70CT's C&T 65550 is on VESA Local Bus. If there is no PCI display
controller, the driver checks legacy VGA registers after the BIOS sets a
compatible 1 MiB linear framebuffer. The 20CT's GD7548 is also checked
this way if it is strapped for VL/486 local bus rather than PCI. 2D copy
is enabled on a recognized GD7548, while the 65550 also attempts fills
and keyed copies. The legacy path does not use the hardware cursor,
overlay, or fast page flips. Set `W98RW_ACCEL_VLB=0` before starting Win32
to disable only the legacy path. If the BIOS does not supply a compatible
linear mode, a recognized VLB chip is logged but uses software rendering;
save its log line and the VBE mode line.
These checks do not prove that a particular laptop has a linear VBE mode.

On each:

1. `W32RUN DXTEST`. It shows moving sprites for eight seconds, then the
   summary. Expect `DXTEST: device` with the chip's name (`Cirrus Logic
   CL-GD7548`, `C&T 65550`, `NeoMagic MagicMedia 256AV (NM2200)`, ...;
   on a chip we have no driver for: `win98rw DirectDraw HEL`), the speed
   lines, and `DXTEST: PASS`. Note any garbage on the screen during the
   sprites. Look in the log for `gdi: ... fills do not work`, `copies do
   not work` or `no source colour key`: the check at start-up found the
   chip drawing something else than the driver expects, and the CPU does
   that part. Send those lines: they say what to fix.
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
5. `W32RUN ACCTEST`: the blitter against the CPU at every depth, then
   the mouse arrow over a blue square for three seconds; expect
   `ACCTEST: PASS` and an arrow that looks like the usual one.
6. `W32RUN OVLTEST` (the Rage Mobility, Radeon M6, C&T and NeoMagic
   laptops): the overlay checks, then for five seconds a picture moving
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

The Windows 98 files are in `C:\WINDOWS\SYSTEM` and `C:\WINDOWS\INF` of
an installed Windows 98, or in the CAB archives of the CD (`EXTRACT /A
D:\WIN98\BASE4.CAB CHIPS.DRV` walks the whole archive set). Windows 98
has no driver for the NeoMagic NM2200 or the Rage Mobility; the vendors'
Windows 98 packages have them:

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
  Mobility. Check the actual ID (for example `4C52`) and send the
  `configmg:` line containing `PCI\VEN_1002` from the current kernel log
  or the ID from `W32RUN DRVINST /F`. The loader's `W98RW /T` switch is
  for QEMU only.

Checked in emulators: the Cirrus 5446 in QEMU works (the same
`CIRRUSMM.DRV` as for the 7548). On [Rage Pro in 86Box](#ati-rage-pro-on-86box)
the Windows 98 SE driver passes a fixed-depth GDI check with two
experimental settings. ATI's `ATI2DRAE.DRV` still fails to enable.
There is no emulation of the C&T, NeoMagic or Rage Mobility
chips (the NeoMagic driver loads in QEMU, its mini-VDD wants the chip's
BIOS).

Preparation (once, on another computer): copy the driver's files (the
INF, the `.DRV`, the `.VXD` and ATI's `.DLL`) into one folder on the
card, here `C:\DRV`. The mini-VDD must be named on the `W98RW` command
line, so each step starts with F5 at `Starting FreeDOS` (which skips
`AUTOEXEC.BAT`, so nothing is on the `PATH`) and full paths. The example
is the Libretto 70CT:

1. Boot with F5 and write the driver into the registry:

       C:\WINDOWS\W98RW
       C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST C:\DRV\DXCHIPS.INF PCI\VEN_102C&DEV_00E0

   Expect `Installed: driver key Display\0000`.
2. Reboot with F5 again, and run:

       C:\WINDOWS\W98RW C:\DRV\CHIPS.VXD
       C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\CHIPS.LOG /L C:\DRV\CHIPS.DRV /E

What happens:

- **Success**: the screen switches to 640x480 and shows a red rectangle
  and its copy to the right and below. Send a photo and the file
  `C:\DRV\CHIPS.LOG`; reboot after the photo.
- **Failure**: `W16TEST: ...` lines on the screen, for example
  `Enable(EnableDevice) returned 0x00000000`. Send them and the file
  `C:\DRV\CHIPS.LOG`: it holds the available Win16 trace and, if the driver reports an error
  itself, the lines `RegSetValueEx(..., ErrorCode ...)` and
  `ErrorMessage` with its text.
- `win98rw PANIC` in red: a photo of the screen.

For another laptop the INF, the device id and the `.VXD`/`.DRV` names
change as in the table. `DRVINST /L C:\DRV\NAME.INF` lists an INF's
devices with their ids; the mini-VDD (`.VXD`) and the driver (`.DRV`)
are in its `minivdd` and `drv` lines.

With `/F`, W16TEST saves and flushes the results before loading the
driver, before each Enable call, before drawing and before the group
of DirectDraw escapes. If the client faults, the last `W16TEST: entering`
line identifies the pending stage. The trace in that file ends before
the stage. Check W98RW.LOG for the fault. On normal completion the
final log replaces the intermediate one. A successful process exit
alone only confirms that the module loaded. Check both Enable results.

### W16HOST log ownership

The regular `W16TEST /T` run on win98rw requests a missing module
to produce a log entry even without /V. Check 78 uses HeapValidate
to confirm that the buffer returned by W16_GetLog belongs to the
shared heap. The display driver can start logging in the shell and
a [game](GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci) can append to
that same log when it loads a Win16 module.

### NE segment sizes

The regular W16TEST run checks three exported data segments in
W16TEST.DRV. A 30-byte request must expose 32 bytes, 31 must expose
64 and 65535 must expose 65568. Check 79 tests GetSelectorLimit
and check 80 tests GlobalSize. The old loader failed check 79 with
1Dh instead of 1Fh. See [NE segment allocation](cleanroom/win16-display.md#ne-segment-allocation).

### Win16 generic thunk results

Run W16TEST /T with its usual test files. Checks 100–105 compare
the full register result with the Pascal return value and the
Win32 module and export addresses. They cover KERNEL.513–516,
including a missing export and the preserved high word of EAX on
GetVDMPointer32W. The [SE control](cleanroom/win16-thunks.md#76-generic-thunk-return-values)
documents which registers each check can rely on. With the previous
W16HOST.DLL the same test failed check 101 with EAX = A55A0000h.

Check 106 repeats the [QT_Thunk](cleanroom/win16-thunks.md#2-kernel32-the-32---16-side)
subtraction from check 37 with a mapped Win16 data selector in ES.
It checks both the result of 52 minus 9 and the returned selector.
The previous KERNEL32.DLL faulted in memset on this second call.

### Win16 static imports

W16TEST check 81 prepares a temporary Windows directory under W16IMP
in the working directory. W16TEST.DRV imports W16DLG, with W16DLG.DLL
in its SYSTEM subdirectory. After loading the driver, check 82 looks
up the imported module by its resident name before any explicit load
by file name. The test restores WINDIR and keeps the copies until
the version resource test has reopened the DLL. The earlier loader
failed check 82. See [static imports](cleanroom/win16-display.md#static-imports-from-the-system-directory).

### Display modes of the installed driver

`build/MODEPROBE.EXE` (from `make images`) logs the modes a system
offers: the `MODES` keys of every display driver in the registry,
`EnumDisplaySettings`, `CDS_TEST` on each listed mode and on eleven
other sizes, and `IDirectDraw2::EnumDisplayModes` in normal mode, with
refresh rates and in exclusive mode with `DDSCL_ALLOWMODEX`. `/S` then
sets every GDI mode with ChangeDisplaySettings and logs the screen DC's
size and depth, then restores. `/X` sets every exclusive DirectDraw mode
and logs GetDisplayMode and a Lock of the primary. On Windows 98 put it
in the StartUp folder: without switches it does all of that and appends
to `C:\MODEPROBE.LOG`. Every line also goes to port E9h (QEMU's debug
console). On win98rw use `W32RUN MODEPROBE /T /S /X`.

The main QEMU disk runs it on W16MODE.DRV, a test driver that takes the
resolution from VDD on ReEnable and has a ValidateMode (8, 16 and
32 bpp up to 1200 KiB, never 24 bpp). DRVINST installs
`tests/drivers/MODETEST.INF` into that disk's registry with eleven
modes. The test wants seven GDI modes, 640×480×4 with
DISP_CHANGE_RESTART, CDS_TEST through ValidateMode (1152×864×8 is
accepted although unlisted), DirectDraw and GDI setting 800×600 and
1024×768 through the driver, and the desktop restored at 640×480×8.

The [Windows 98 SE comparison](cleanroom/win16-display.md#display-modes-of-the-driver)
used the QuickInstall image in QEMU `-vga cirrus` with CIRRUSMM.DRV.
For win98rw, install DXCIRRUS.INF for `PCI\VEN_1013&DEV_00B8` with the
host DRVINST into the disk's registry, copy the driver files, and run

    W98RW /T CIRRUS.VXD
    SET W98RW_DISPLAY=C:\SYSTEM\CIRRUSMM.DRV
    W32RUN MODEPROBE /T /S /X

`W16TEST /V` prints the HAL's mode table (`W16TEST: mode ...`).

### Desktop mode and readback on both systems

Build `build/DISPCHK.EXE` with `make images`. On a test desktop run it
from a writable system disk or put it in the Windows 98 StartUp folder.
It replaces `C:\DISPCHK.LOG` on each run. On win98rw in QEMU use
`W32RUN DISPCHK /T` for port E9h output instead. The ATI test disk
runs this on the RV100 after ACCTEST with a 32-bit starting depth.
The main test disk runs it after HALTEST with W16RECT.DRV for
8 → 16 → 8 and W16HIGH.DRV with /8 for 16 → 8 → 16. Both read the
depth through VDD_GET_DISPLAY_CONFIG on ReEnable. W16HIGH starts
with a 30h-byte PDEVICE and checks that the original selector can
also hold a 40-byte header and 256 four-byte colours at 8 bpp.
Require the initial, tested, active and restored depths for both
runs with the Win16 driver still in control.

Use `DISPCHK /I` to test just the initial desktop. It opens a screen
DC, checks driver ownership on win98rw when W98RW_DISPLAY is set,
then tests two fills and SRCCOPY. It skips ChangeDisplaySettings,
including CDS_TEST, even if /8 or /32 is present. The main QEMU disk
runs `DISPCHK /T /I` twice in succession with W16RECT.DRV. Expect
two opening markers and seven DISPCHK passes in all, with only the
five mode tests issuing CDS_TEST.

Use `DISPCHK /D /32` on an 8 bpp desktop to request 640×480×32 and
return to the starting mode. With `/D` the program keeps a DirectDraw
object open and compares GetDisplayMode with a fresh screen DC at all
four stages. The main QEMU test includes `DISPCHK /T /D /32` with
W16RECT. Expect a pitch of 2560 in the active mode and 640 after
restoration. HALTEST writes the bottom right pixel through GDI and
reads it through DirectDraw, then repeats in the other direction.
See the [BASE comparison](cleanroom/ati-base.md#the-32-bpp-desktop).

Add `/G` to test [GDI gamma ramps](cleanroom/win16-display.md#gdi-gamma-ramps)
on drivers with eight bits per channel at 16 bpp and no gamma
support at 8 bpp. Use a test desktop. The probe writes a temporary
curve, reads all three channels, restores the original and checks
every entry. It expects a memory DC to reject both operations.
The main QEMU test runs `DISPCHK /T /G` with W16RECT and
`DISPCHK /T /8 /G` with W16HIGH. Both drivers export DDIGammaRamp
at both depths and change dpCaps1 on ReEnable. Expect four
successful gamma checks at each depth across the two runs.

Run `W32RUN HALTEST /T /G` with W16HIGH at its 16 bpp desktop
depth to check [DirectDraw gamma](directx/ddraw.md#gamma-control).
Use a disposable desktop. The test compares every component on the
primary and the screen DC, enters exclusive mode with a live primary
and sends WM_ACTIVATEAPP in both directions. It changes the desktop
curve while the game is inactive and checks which curve returns
when the game gives up exclusive access. Releasing the gamma interface
and releasing the primary are separate checks.

HALTEST /G first opens a normal and an emulation-only object and
expects DDCAPS2_PRIMARYGAMMA on both device results, never on the HEL
results, and working primary gamma on both. The other runs check the
same objects without the flag: HALTEST on the 8-bit W16DISP and
W16RECT desktops (both methods fail), DXTEST on the built-in 8-bit
desktop (the palette applies the ramp) and DXTEST /W at 16 bpp (both
methods fail, as does GDI). See [primary gamma without a driver
ramp](directx/ddraw.md#gamma-control).

#### Comparing pens with Windows 98

`build/PENPROBE.EXE` (`make images`) draws 178 cases of styled and wide
pens on a 40×40 DIB section and logs a CRC per case, with `/A` the
pictures as text, and what `ExtCreatePen`, `CreatePen` and `GetObject`
answer. Without switches it writes `C:\PENPROBE.LOG` (appended) with the
pictures, for a run from the Windows 98 StartUp folder; `/T` logs to
port E9h only. The main run (test.img) runs `PENPROBE /T /C`, which
checks every line against `tools/penprobe/penref.h` (the Windows 98 SE
results, and win98rw's own for the known differences) and ends
`PENPROBE: PASS`. After a deliberate change to drawing, remake the file
with `tools/penprobe/mkref.py WIN98.LOG WIN98RW.LOG` from a Windows 98
log and a win98rw `/A` log. The rules and the remaining differences are
in [cleanroom/pens.md](cleanroom/pens.md).

#### Comparing Flip with Windows 98

Build `build/FLIPPROBE.EXE` with `make images`. On the default device
and on an emulation-only one (`DDCREATE_EMULATIONONLY`) it logs what
FlipToGDISurface answers with no primary, a single primary and a flip
chain, 400 GetScanLine and GetVerticalBlankStatus results, and Flip
without `DDFLIP_WAIT` right after a flip: GetFlipStatus, Lock, Blt and
GetDC of the back buffer meanwhile, 200 such flips in a row and a flip
after WaitForVerticalBlank, at 640×480×8 and 320×200×8 with one and two
back buffers. Without switches it appends to `C:\FLIPPROBE.LOG` (for the
Windows 98 StartUp folder); every line also goes to port E9h. On
win98rw use `W32RUN FLIPPROBE /T`. The results are in
[directx/ddraw.md](directx/ddraw.md#page-flips). QEMU's VGA turns the
retrace bit over on every read of port 3DAh, so the counts of refused
flips there depend on how often a driver reads it, not on time.

#### Comparing primary gamma with Windows 98

Build `build/GAMPROBE.EXE` with `make images`. It logs both GetCaps
dwCaps2 values and the IDirectDrawGammaControl results on a primary
and a 64×32 offscreen surface for normal, emulation-only and
hardware-only creation, in normal and exclusive mode. `/8` or `/16`
first switches the desktop to 640×480 at that depth. Without switches
it runs both depths in turn, so on Windows 98 put it in the StartUp
folder and read `C:\GAMPROBE.LOG` (appended) afterwards. The lines also go
to port E9h, the QEMU debug console. On win98rw use `W32RUN GAMPROBE
/T /16` and so on, with W98RW_DISPLAY and W98RW_DDHAL as needed.

For the Windows 98 SE control in QEMU we installed the QuickInstall
image named in the [bench method](BENCH.md) on a 2 GB disk and booted it
with `-vga cirrus`, using the inbox Cirrus Logic 5446 PCI driver. Run
it under the Rage Pro profiles in 86Box for a driver with a ramp.

W16HIGH uses RGB565 to match the 16-bit VBE mode on QEMU when
DirectDraw returns from 8 bpp. W16RECT still exercises RGB555.
HALTEST sets distinct ramps on the primary and through GDI, switches
16 → 8 → 16 and checks that restoring the primary preserves both
curves. After one further DirectDraw write, releasing the primary
must restore the GDI curve. Check all 768 components, allowing the
driver to drop the low byte only on the screen. The QEMU test requires
`HALTEST: primary gamma` to pass alongside both 8 bpp HAL runs.

Add `/D` to open DirectDraw before testing the desktop. The probe
holds the object until after the GDI changes and readback, then
releases it before reporting PASS. It requests no exclusive access
and creates no DirectDraw surfaces. Without /D the executable has
no dependency on DDRAW.DLL.

On win98rw the probe logs whether the display driver's HAL is active
at creation. If W98RW_DDHAL explicitly selects 0 or 1, check for
that value in the log. A mismatch fails the test. The Windows 98
runtime has no W98RW_DDHalCalls export, so there the log shows
the result of DirectDrawCreate and the same GDI checks. The main
QEMU test repeats the W16RECT case with /D and both HAL settings.

The probe records the initial mode, tests 640×480×16 (640×480×8
with `/8`) with CDS_TEST and
requests it with ChangeDisplaySettingsA without updating the registry.
It checks the actual width, height and depth with a fresh screen DC,
fills a red source rectangle and a green destination and reads a pixel
from each. It then copies all 200×120 pixels with BitBlt (SRCCOPY).
A pass requires both initial COLORREFs (000000FFh and 0000FF00h),
red samples in both rectangles after copying and a return to the
initial width, height and depth. The mode must stay unchanged after
CDS_TEST. Both fills and the copy are checked again after restoration.
Run on an idle
desktop because another window painting over the test area can spoil
the readback. On win98rw the probe uses W98RW_DispInfo to log the
frame buffer, pitch, red mask and driver flag. When W98RW_DISPLAY is
set, it requires the Win16 driver to own the screen at all three stages.
On Windows 98 check the active driver and device separately. The
SYSTEM.INI description can be stale.

### ATI Rage Pro on 86Box

Use the [AGP and PCI profiles](../86box/README.md#ati-display-profiles)
and one copy of the system disk per package. Put either DXATI.INF
and the 15 files from its ATIR3.CopyFiles section (Windows 98 SE),
or the [BASE Mach64 package](DRIVERPACK.md#ati-display-drivers)
in C:\DRV. Start with F5 as above. On AGP use

    C:\WINDOWS\W98RW
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST /F C:\DRV
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST C:\DRV\DXATI.INF PCI\VEN_1002&DEV_4742

Use ATII9XAE.INF for BASE and replace 4742 with 4750 on PCI.
Reboot with F5. For Windows 98 SE run

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x8
    C:\WINDOWS\W98RW C:\WINDOWS\SYSTEM\ATIR3.VXD
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\ATI.LOG /L C:\WINDOWS\SYSTEM\ATIR3.DRV /E /D

For BASE substitute ATI2VXAE.VXD and ATI2DRAE.DRV. To stop after
InquireInfo replace `/E /D` with `/I`. Use `/N` to call both Enable
stages without drawing.

On build 11669 both IDs had revision 5Ch. Each mini-VDD reported
chip ID 64h. These are win98rw results with the complete packages and
default settings.

| Package | Files installed | Mini-VDD functions | Last stage on AGP and PCI |
|---|---:|---:|---|
| Windows 98 SE | 15 | 29 of 62 | InquireInfo returned 6Eh in AX, 640×480×8, PDEVICE size 458h. General protection fault during EnableDevice. |
| BASE | 69 | 21 of 62 | General protection fault during InquireInfo. |

Neither reached the drawing checks. See the
[observed calls and separate HAL control](cleanroom/win16-display.md#rage-pro-in-86box-build-11669).

For the experimental ATIR3 probe on a separate test disk, use

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x16
    SET W98RW_DDRAW_WC=0
    SET W98RW_W16PTR=16
    C:\WINDOWS\W98RW C:\WINDOWS\SYSTEM\ATIR3.VXD
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\ATI.LOG /L C:\WINDOWS\SYSTEM\ATIR3.DRV /E /P

Leave VDD_PNP unset. On Pentium II the WC override avoids a kernel
fault after [DDRAW service 1](cleanroom/vxd-services.md#17-the-directdraw-devices-services-for-display-vxds).
The other setting selects a Win16 import convention for USE32 callers.
It is off by default. Keep the two settings local to this test.

Before the PG_VM mapping fix, on both Rage Pro buses EnableDevice
returned 1 at 640×480×16 with
pitch 1280. PATCOPY and SRCCOPY both returned 1 in AX. Readback
failed for all 24,000 pixels of each rectangle. Both first pixels were
zero, with 7C00h expected. An earlier PCI probe with `/D` for DirectDraw
faulted after drawing. Test these stages separately.

When the source contains non-red pixels and the screen is writable,
`/P` preserves the counts, writes the source red and the destination
black with the CPU, then calls SRCCOPY again. The second readback
checks the source and destination independently. A correct copy
has zero non-red pixels in both rectangles and zero red pixels on
their borders. An AX value of 1 alone cannot establish that a copy
occurred.

After [fixing the PG_VM mappings](cleanroom/vxd-services.md#remapping-individual-pages-of-an-allocation),
both Rage Pro profiles passed the two rectangle and border checks
on the first attempt. Neither needed a CPU fill. Adding `/D` on both
profiles still gave a general protection fault at 039F:0133h after
the pixel checks. With `/F`, W16TEST records each pending call and
the previous results. QUERYESCSUPPORT(DCICOMMAND) returned FFh,
DDVERSIONINFO returned zero, DDGET32BITDRIVERNAME supplied
ATIR3D32.DLL and DriverInit returned 1. DDNEWCALLBACKFNS succeeded.
The fault occurred during DDCREATEDRIVEROBJECT.

For the GDI check copy `build/DISPCHK.EXE` to C:\ and boot a fresh
copy of the installed disk with the same four SET lines above, then run

    SET W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATIR3.DRV
    C:\WINDOWS\W98RW C:\WINDOWS\SYSTEM\ATIR3.VXD
    C:\WINDOWS\W32RUN C:\DISPCHK

To inspect DirectDraw object creation on the active screen, replace
the last command on a fresh boot with

    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\ATI.LOG /D

Omit `/L` here. GDI32 enables the driver once and handles its nested
escapes. Require `W16TEST: GDI driver object: PASS` and exit code 0.
The check requires a new DDHAL_SetInfo during DDCREATEDRIVEROBJECT.
It passed on [PCI and AGP](cleanroom/win16-display.md#rage-pro-directdraw-object-creation)
even though DriverInit returned zero. Check drawing separately with
HALTEST. The QEMU boot test runs `W16TEST /T /D` on W16RECT.DRV,
which checks a nested Escape before supplying the object.

For DirectDraw on this same GDI path, set `W98RW_DDHAL=1` before
W98RW and replace the last command with `W32RUN C:\TESTS\HALTEST /T`.
At 640×480×16 both PCI and AGP reported HAL inactive after
the [shared VirtualAlloc change](#shared-virtualalloc-on-windows-98).
The primary locked at F0000000h with pitch 1280. Check 7 returned
8876017Ch when asked for an offscreen video surface. The
[driver startup trace](cleanroom/win16-display.md#win16-escape-during-driverinit)
explains how this differs from calling the driver directly with /D.

After the [selector and HAL startup changes](cleanroom/win16-display.md#rebased-display-data),
repeat this /T command on a new boot. Require the active HAL message,
primary F0000000h with pitch 1280, offscreen pitch 512, a nonzero
handled count and exit code zero. PCI passed with 62,875 handled
calls and AGP with 68,315. The count includes timed loops and varies
between runs.

Run `HALTEST /T /M` on separate 8 and 16 bpp boots. On PCI the
8 → 16 → 8 test passed. The reverse path originally failed check 8
with flags 0Bh and a VBE address. With the original RGB555 format
preferred for the HAL's desktop, 16 → 8 → 16 also passed. This test
checks that the driver is suspended at the other depth, that the
original primary locks again and that the driver handles a fill
whose last pixel reads back correctly.
Both round trips also passed on AGP, with primary F0000000h.

For an 8-bit test set `W98RW_VIDEO=640x480x8` before W98RW and run
`W32RUN C:\DISPCHK /8`. Use the same driver and WC settings.
At fixed 8 and 16 bpp both buses passed GDI readback and the screen
copy with the driver flag set throughout.

To test a change of depth, boot at 8 bpp and omit `/8`, or boot at
16 bpp and pass `/8`. Both PCI and AGP passed both round trips.
CDS_TEST left the original depth in place. The driver flag stayed set,
the address stayed F0000000h and the pitch was 640 at 8 bpp and
1280 at 16 bpp (red mask 7C00h). See the [PDEVICE size check](cleanroom/win16-display.md#changing-the-desktop-depth).
This exercises GDI. DirectDraw has a
separate path through VBE and ReEnable. In the [PCI race](BENCH.md#nfs-ii-se-on-the-86box-rage-pro-pci)
this returned the 8-bit primary to ATIR3 after the 16-bit menu.

The same BASE procedure on [two further cards](../86box/README.md#ati-display-profiles)
also installed 69 files per device. Both reported chip ID 64h, 21
mini-VDD functions and 8 MiB. Both stopped in InquireInfo with the
same fault offset and error as the Rage Pro controls.

| Card | ID | Subsystem | Revision |
|---|---|---|---|
| Rage XL PCI | 1002:4752 | 80081002 | 27h |
| Rage LT Pro AGP | 1002:4C42 | 69871002 | DCh |

To repeat the BASE probe with the display devnode, set the following
before starting W98RW with ATI2VXAE.VXD on the installed disk.

    SET W98RW_VIDEO=640x480x16
    SET W98RW_VDD_PNP=ATI2VXAE.VXD

The setting neither installs nor loads a driver. The enabled PCI display
must name the same mini-VDD in its `*vdd` software key. On Rage Pro PCI
and AGP and Rage XL PCI, 25 of 62 functions were registered. LT Pro
AGP registered 26. All four returned CR 0 with carry set, then supplied
valid selectors to the Win16 driver. Before the
[primary display fix](#ati-base-primary-display) both Enable calls
returned zero without a fault. With the setting omitted, Rage Pro
PCI reproduced the InquireInfo fault at 16 bpp.

On PCI the old caller still got zero at both stages
after extending [VDD_GET_DISPLAY_CONFIG](cleanroom/vdd.md#displayinfo-on-windows-98-se).
For the automatic control set `W98RW_DISPLAY=W16RECT.DRV` and run
`W32RUN DISPCHK /T` in C:\TESTS. Each ReEnable checks rejected
queries, the 34 and 50 byte requests with untouched trailing data
and the 74-byte stack reply used by both ATI packages. Require
the Win16 driver flag at both depths and `DISPCHK: PASS`.
On the 486 profiles with DDRAW WC disabled, the Cirrus GD5429 and
S3 drivers also passed `W16TEST /E /P` at 640×480×16 after this
change. Both rectangles and their borders matched on each card.

For the ring 0 [VDD_Get_DISPLAYINFO](cleanroom/vdd.md#displayinfo-on-windows-98-se)
check, run VMTEST then VXDTEST with TESTVXD installed. The PCI test
checks carry and EAX on a short request, a separate untouched buffer
in EDI, the bounds of the 50- and 74-byte replies and both desktop
dimensions. The earlier kernel failed check 15 with a service mask
of 191 instead of 255.

Check 14 uses the Sound Blaster node to test [CONFIGMG strings](cleanroom/configmg.md#device-ids-and-registry-key-lengths).
It checks an exact fit for the device ID and a short buffer for a
hardware key longer than 160 bytes. Both calls check the last byte
written and the guard immediately after it.

On Rage Pro PCI with BASE, compare the CONFIGMG writes from the
explicit PnP boot above. With the buffer passed in EAX, Reference Clock
changed from `????` to `598` and Hardware Table Length from 0 to 2,
matching Windows 98 SE. Both Enable calls still returned zero.

Leave the setting unset for ATIR3.VXD and ATI2VXAG.VXD in normal use.
Both used to stop the guest at [vector 2Eh](cleanroom/vdd.md#display-devnode-notification)
when given the display node. The kernel now answers that call, and
ATI2VXAG.VXD gets through the notification on QEMU RV100
([Radeon 7000 on QEMU](#radeon-7000-on-qemu)). ATIR3.VXD has not been
tried again.

The standalone W16TEST checks 68–71 and 83–85 exercise the
[Win16 selector calls](cleanroom/win16-display.md#win16-selectors-on-windows-98-se)
without a vendor driver. SetSelectorLimit clears AX and preserves DX.
GetSelectorLimit returns zero on an empty selector, 12345h after
PrestoChangoSelector supplies a data type and the test sets the limit
again, and zero after FreeSelector. Freeing the selector held in ES
clears ES. Look for the full line `W16TEST: PASS` in the log. The
GDI driver object test runs separately with /D.
Check 73 changes the base of an allocated selector
through DPMI 0007h, outside W16HOST. W16_MapSL must return the new
base plus the offset.

W16TEST checks 86–94 exercise [Win16 global block flags](cleanroom/win16-display.md#global-lock-counts-on-windows-98-se).
The test locks a discardable block twice, grows it across a 64 KiB
boundary while locked, and changes flags with GMEM_MODIFY. It checks
GlobalWire on an ordinary block, the GlobalLock counter wrapping at
256 and a discarded block with the discardable bit still set.

W16TEST checks 95–99 compare a short read of the stored Name string
with a short read of HardWareKey on a [dynamic device](cleanroom/configmg.md#reading-dynamic-device-values).
The latter keeps the supplied length. A separate call with a null
buffer asks for the full size. Both Problem and Status should be
four-byte REG_BINARY values. On the earlier kernel and W16HOST,
check 97 got the device ID length instead of 1.

Check 74 calls DIBENG.5 with InquireInfo on a prefilled GDIINFO. It
checks the [initial mode and capabilities](cleanroom/win16-display.md#initial-gdiinfo),
including the mapping mode extents, both DPI fields and the end of
the 110-byte result. With the earlier W16HOST the first untouched
word was at offset zero. A minidriver that fails after calling
DIB_Enable can now leave 640×480×24 in the buffer. Always check
the return in AX before interpreting those fields.

#### Display LDT test

Use the Rage Pro PCI disk with ATI2VXAE.VXD from BASE. Assemble the
standalone Win16 test on the host and copy VDDLDT.EXE to C:\TESTS.

    nasm -f bin -o VDDLDT.EXE tests/vddldt.asm

Start a fresh guest with the settings under
[ATI BASE primary display](#ati-base-primary-display), changing
W98RW_VIDEO to 640x480x8. Leave W98RW_DISPLAY unset. After the
W98RW /T command, run

    C:\WINDOWS\W32RUN C:\WINDOWS\W16RUN.EXE C:\TESTS\VDDLDT.EXE

On Windows 98 SE with the same display package, run VDDLDT.EXE
directly. Expect `VDDLDT: PASS` in C:\VDDLDT.LOG on both systems.
The program allocates a selector, calls [VDD 83h](cleanroom/vdd.md#display-access-to-the-ldt)
and reads its own descriptor twice after changing the limit through
DPMI. With the #341 kernel the same executable faulted on the first
read at C01A16A4h + F0h and the client exited with code 255. With
the read-only view it exited with code zero. The two systems may
have different LDT addresses and sizes.
This test requires a mini-VDD that implements this registration
query. Use W16TEST /D separately to check DirectDraw.

#### ATI BASE primary display

Use a fresh copy of the Rage Pro PCI disk with the BASE package
installed. The direct probe calls Enable twice with the
[primary display arguments](cleanroom/win16-display.md#primary-display-enable-arguments)
seen on Windows 98 SE.

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x16
    SET W98RW_DDHAL=1
    SET W98RW_W16TRACE=1
    SET W98RW_LINKS=1
    SET W98RW_W16PTR=16
    SET W98RW_VDD_PNP=ATI2VXAE.VXD
    SET W98RW_DDRAW_WC=0
    C:\WINDOWS\W98RW /T C:\WINDOWS\SYSTEM\ATI2VXAE.VXD
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\S3E.LOG /L C:\WINDOWS\SYSTEM\ATI2DRAE.DRV /E /P /D

On 86Box 11669 the first Enable returned 6Eh, 640×480×16 and a
58h-byte PDEVICE. The second returned 1, type 5250h and pitch 1280.
Both rectangles read back F800h with zero wrong pixels inside and
zero red pixels outside. DDGET32BITDRIVERNAME named ATID32AE.DLL.
DriverInit returned zero. DDCREATEDRIVEROBJECT returned 1 and
DDHALINFO reported primary F0000000h, 640×480, pitch 1280.
The same direct probe passed on Rage Pro AGP, LT Pro AGP and
Rage XL PCI. All three reported primary F0800000h.

On another fresh disk set W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATI2DRAE.DRV
before starting W98RW and replace the entire /L tail with /D.
This checks the active GDI screen. Verify the final GDI driver
object result separately. The direct probe does not cover callbacks
through the active screen during DriverInit.

To check the desktop independently, keep W98RW_DISPLAY and run
`W32RUN C:\TESTS\DISPCHK /8` from a 16 bpp boot. At 8 bpp omit /8.
On Rage Pro PCI both starting depths passed with the
[larger PDEVICE](cleanroom/win16-display.md#changing-the-desktop-depth).
The 16 bpp start also passed on Rage Pro AGP. Check the native
driver flag, pitch 640 at 8 bpp and 1280 at 16 bpp, the two colours
and the copied pixel in both active and restored modes.

The QEMU test drivers W16DISP.DRV and W16RECT.DRV reject a non-null
device type, output file or mode pointer in either Enable call.
With the former GDI32 both W16TEST /D checks failed and DISPCHK
reported a fallback. The updated GDI32 passed both checks and the
8 → 16 → 8 bpp test.

#### Reopening the Rage Pro desktop

On the [Rage Pro PCI profile](../86box/README.md#ati-display-profiles)
boot win98rw once at 640×480×8 with the full BASE package as below.
Keep DDHAL enabled and PCSPK off. Use two separate W32RUN invocations
from a writable disk with no old FIRST.LOG or SECOND.LOG.

    C:\WINDOWS\W32RUN C:\TESTS\DISPCHK.EXE /I
    REN C:\DISPCHK.LOG FIRST.LOG
    C:\WINDOWS\W32RUN C:\TESTS\DISPCHK.EXE /I
    REN C:\DISPCHK.LOG SECOND.LOG

Repeat on the ATIR3 installation with ATIR3.DRV and ATIR3.VXD,
omitting W98RW_VDD_PNP. Keep W98RW_W16PTR=16 and W98RW_DDRAW_WC=0
on both boots. Set these variables before starting W98RW.
A pass requires two complete reports with Win16
driver 1, pitch 640, red and green read back correctly, a red copy
and PASS. On stock 86Box 11669 ATIR3 passed twice. With BASE the
first report passed and the second stopped at `opening initial desktop`
in DISPCHK.LOG. Windows 98 SE with BASE hangs the same way on its
second start from DOS. See the [scan line comparison](cleanroom/ati-base.md#second-desktop-on-rage-pro-pci).

#### ATI BASE with the default settings

Use the full installation and the [primary display settings](#ati-base-primary-display)
on a fresh disk. Keep the installed binary eBMMode of 01 and
ATI3DRAE.DLL. Do not import OPTIONS.REG. For 8 bpp use

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x8
    SET W98RW_DDHAL=1
    SET W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATI2DRAE.DRV
    C:\WINDOWS\W98RW /T C:\WINDOWS\SYSTEM\ATI2VXAE.VXD
    C:\WINDOWS\W32RUN C:\DISPCHK.EXE /D

With [display buffer support](cleanroom/vdd.md#the-display-directory-query)
on 86Box 11669, Rage Pro PCI and AGP, LT Pro AGP and XL PCI all passed
from 8 bpp. A recheck on 2026-12-16 (both 86Box builds, GART on
or off, also with the 2026-12-15 build) found that Rage Pro AGP with
the full installation no longer opens the desktop: with the default
settings the driver loads selector 0016h, the raw value the mini-VDD
returned for VDD function 83h (ECX 475C0001h), and stops with #GP. That
is not explained yet; PCI is not affected. Check for display HAL 1, both mode changes, the two colours
and SRCCOPY, DirectDraw released and PASS. PCI also passed from
640x480x16 with /D /8. In the VMM trace check that _LinPageLock
and _LinPageUnLock have the same start page and count of 1,024.
The start page varies. W98RW /T checks the table lifetime at boot.

On Rage Pro PCI, replace DISPCHK with one HALTEST command from the
next section per boot. At 16 bpp /V passed 24 checks with pitch 512
and 3,555,328 bytes free. /T passed repeated copies and fills and
reported driver calls. /M passed the 8 → 16 → 8 and 16 → 8 → 16 round
trips. The 00 control passed /D from 8 bpp with no display buffer
lock in its trace. Also check
[recreation and the GART values](cleanroom/ati-base.md#locked-display-buffers)
and [Jazz 2](GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci) at 8 bpp.
After separating [HAL and HEL caps](cleanroom/ati-base.md#capabilities-and-video-memory),
/T passed at 16 bpp on both PCI and AGP. Jazz 2 again reached CASTLE1
on PCI with all 21 samples readable.

For [driver allocation](cleanroom/ati-base.md#driver-placement-of-offscreen-surfaces)
record the pitch and free bytes with two identical offscreen surfaces
alive at once. Compare with the same driver on Windows 98 SE. Include
65×32 to distinguish the driver's pitch from DWORD alignment. On PCI
at 16 bpp, BASE and ATIR3 both gave pitch 192 and used 6,208 bytes
per surface. At 8 bpp BASE gave pitch 128 and used 4,160 bytes.

Run /M with two 65×32 video surfaces held across the mode changes.
Both must be lost in the intermediate mode. After returning to the
driver, check that the heap is free. Create a new surface, release
one old surface and restore the other. Check free bytes after each
step and read distinct pixels back from the new and restored surfaces.
On PCI with BASE both directions passed. The 16 → 8 → 16 run also
passed with BASE on AGP, with the 00 control on PCI and with ATIR3
on PCI. With the new placement code and BASE defaults, /T passed
at 16 bpp on Rage Pro PCI and AGP, LT Pro AGP and XL PCI. On PCI
Jazz 2 again started the CASTLE1 game loop at 8 bpp. All 21 samples
were readable, including those after movement and jump input.

#### ATI BASE with eBMMode off

The [Windows 98 SE reference](cleanroom/ati-base.md#windows-98-se-controls)
compares the two settings on PCI. Both passed the 8 and 16 bpp Blt
checks. Only the 3D submission test added bus master transfers.
Use the [escape results](cleanroom/ati-base.md#escape-controls) to
separate the startup failure from the display version check.

This is an optional control for the full BASE driver on a fresh
win98rw guest disk. Keep ATI3DRAE.DLL in the system directory.
Check that Display\0000 belongs to the BASE adapter and that
its INFO\INFO\3DHAL key contains a one-byte binary eBMMode of 01.
Copy [ATIBASE.REG](../tests/registry/ATIBASE.REG) to C:\OPTIONS.REG
on that copy only. Do not import it on the host or the Windows 98
reference disk. Use a new copy of the installed disk for each test.

Use the [primary display settings](#ati-base-primary-display) above.
Leave W98RW_DISPLAY unset until after REGEDIT. For the 8 bpp start
the end of AUTOEXEC.BAT is

    SET W98RW_VIDEO=640x480x8
    C:\WINDOWS\W98RW /T C:\WINDOWS\SYSTEM\ATI2VXAE.VXD
    C:\WINDOWS\W32RUN C:\WINDOWS\REGEDIT.EXE /S C:\OPTIONS.REG
    SET W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATI2DRAE.DRV
    C:\WINDOWS\W32RUN C:\DISPCHK.EXE /D

For 16 bpp use 640x480x16 and append /8 to /D. Check for
`display HAL 1`, both depth changes, matching colours and SRCCOPY,
DirectDraw release and PASS. Both starting depths passed on Rage
Pro PCI and AGP, LT Pro AGP and XL PCI. Before display buffer support
changing only hex:00 to hex:01 on another fresh copy at 8 bpp on
Rage Pro PCI reproduced the
[DirectDrawCreate fault](cleanroom/win16-display.md#base-driver-settings).

Run [Jazz 2](GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci) at 8 bpp
on PCI using the same import before starting the shell. Discard
the copy to restore the initial settings.

To check the [driver context](cleanroom/win16-display.md#directdraw-driver-context)
replace the DISPCHK line with one of the following on each fresh
boot. Keep the same import and W98RW_DDHAL=1.

    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /V
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /M
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /T

| Check | Rage Pro PCI | Rage Pro AGP |
| --- | --- | --- |
| /V at 16 bpp | 24 checks, pitch 512, 3,555,328 bytes free | 24 checks, pitch 512, 7,749,632 bytes free |
| /M from 8 bpp | 8 → 16 → 8, primary F0000000h | 8 → 16 → 8, primary F0800000h |
| /M from 16 bpp | 16 → 8 → 16, primary F0000000h | 16 → 8 → 16, primary F0800000h |

The /M test locks the primary after returning from VBE and checks
a driver fill. On PCI at 16 bpp /T also completed the repeated
copy and fill checks with a nonzero count of calls handled by the
display driver. Compare with the [default settings](#ati-base-with-the-default-settings).

#### ATI BASE 2D control

Keep the complete BASE installation. On a separate copy of that
disk, before starting win98rw, check that ATI3DRAE.SAV is unused.
From DOS on the copy, run

    REN C:\WINDOWS\SYSTEM\ATI3DRAE.DLL ATI3DRAE.SAV

This isolates the [auxiliary DLL](cleanroom/win16-display.md#base-driverinit-and-the-auxiliary-dll).
Keep ATI2DRAE.DRV, ATI2VXAE.VXD, ATI2I9AE.DLL and ATID32AE.DLL
in place. To restore the full package on the copy, rename the
file back before boot. The driver files themselves are unchanged.

Use the [BASE settings](#ati-base-primary-display) at 640×480×16.
Set `W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATI2DRAE.DRV` before W98RW
and keep W98RW_DDHAL=1. Run each check on a fresh boot.

    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\S3E.LOG /D
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /V
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /T
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /M

On #342 the 2D copy passed W16TEST on Rage Pro PCI and AGP.
DriverInit returned E0007870h and DDCREATEDRIVEROBJECT returned 1.
On PCI, HALTEST /V passed 24 checks including offscreen fills and
copies. It reported 3,555,328 bytes free. HALTEST /T reported
ATID32AE.DLL, primary F0000000h, pitch 1280 and a nonzero count
of calls handled by the display driver. On a fresh copy with the
complete package, W16TEST /D stopped in DriverInit.

Repeat /M starting at 640×480×8 too. Both PCI runs on the 2D copy
activated the ATI HAL, selected the intermediate VBE mode and then
faulted before the mode return check passed. With a diagnostic GDI32
on the 16 bpp start, GDI entered ReEnable for the original 16 bpp
desktop. The client reported an access violation at 0000000Ch
before the driver call returned. DISPCHK exercises a
different GDI path. [Jazz 2](GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
can start at 8 bpp without that round trip.

To isolate ReEnable from the intermediate VBE mode, boot the 2D
copy at 640×480×8. Use the same display settings as above and run

    C:\WINDOWS\W32RUN C:\DISPCHK.EXE /D

Repeat with W98RW_DDHAL=0 on a fresh boot. With DDHAL enabled on
Rage Pro PCI, the 2D control reached CDS_TEST and then faulted
during the real mode change. With DDHAL disabled, DISPCHK passed
the change, readback and restore with ATI2DRAE.DRV still driving
the screen. ATIR3 passed with its HAL enabled. See the
[DriverInit controls](cleanroom/win16-display.md#reenable-after-driverinit).

On Windows 98 SE run `C:\DISPCHK.EXE /D` from the 8 bpp desktop
with the complete package. Expect 8 → 16 → 8, matching readback
and PASS. Removing the auxiliary DLL from the load path there
also caused a [fault during the mode change](cleanroom/win16-display.md#changing-depth-with-directdraw-open-on-windows-98-se).

#### Offscreen DirectDraw control

Run the same `HALTEST.EXE /V` on both systems at the desktop depth.
Use `W32RUN HALTEST /V` with the display settings of the /T run above
on win98rw. On Windows 98 SE use a writable current directory and
read HALTEST.LOG there. This check uses DDSCL_NORMAL, queries both
sets of caps and requests two 256×256 offscreen video surfaces.
It locks one, checks the pitch, fills both with different colours and
checks opposite corners after the first fill and the copy. It skips
the primary lock and speed loops. HALTEST stops on the first failure,
so a failed creation cannot be followed by a call on a missing surface.

The [PCI reference](#windows-98-se-control-on-rage-pro-pci) used the
in-box driver. Set Windows 98 SE to 640×480×16 before running the test.
On win98rw boot at that depth with W98RW_DDHAL=1. The same test binary
gave these results in 86Box build 11669.

| System | Device caps | Total / free video bytes before creation | Result |
|---|---|---:|---|
| Windows 98 SE | 14C07FC1h | 3,556,608 / 3,556,608 | 24 checks passed, pitch 512, 2 bytes per pixel |
| win98rw #308 | F4408240h | 614,400 / 0 | Check 5, first CreateSurface returned 8876017Ch |
| win98rw after fixing selector bases | F4C0FFC1h | 4,179,968 / 3,556,608 | Both surfaces and pixel checks passed, pitch 512, 2 bytes per pixel |
| win98rw with separate HAL and HEL caps | 14C07FC1h | 3,556,608 / 3,556,608 | 24 checks passed, pitch 512, 2 bytes per pixel |

The Windows 98 SE device caps match the caps in the
[diagnostic SetInfo](cleanroom/win16-display.md#win16-escape-during-driverinit)
on win98rw. The old GetCaps combined the driver and HEL flags and
included the 623,360 bytes before the heap in the total. The current
driver result excludes them. HALTEST /T with W16DISP and W16RECT
also checks that the total stays constant while two surfaces occupy
video memory, compares GetAvailableVidMem and checks free space on
release. Run those tests at 8 bpp in QEMU. W16DISP also exercises
the display HAL's FourCC list and overlay callbacks. Look for
`driver FourCC overlays: PASS`. W16THAL accepts a 70×32 UYVY
offscreen and leaves allocation to DirectDraw. HALTEST reads the
last byte of the last row and checks that a short driver buffer is
rejected. W16THAL also checks both resolved keys
in the UpdateOverlay callback. HALTEST checks a missing key, conflicting
flags, range rejection, creation with a key and an override after
removing a key. To compare displayed pixels, use the
[colour bars on Rage Pro PCI](cleanroom/ati-base.md#packed-yuv-overlays)
and [two background colours](cleanroom/ati-base.md#overlay-colour-keys)
with 86Box screenshots on both systems.

W16DISP also tests [overlay chains](cleanroom/ati-base.md#overlay-flipping-chains).
W16THAL checks the complete attachment list, returns busy on a
nonwaiting flip and makes the first waiting flip retry. Check the
front byte after each call and free memory after a partial rotation.
The test driver also fails partway through creation and returns two
pointers into the same block in a separate request. Both failures
must leave the original amount of video memory free.

Look for `driver primary pages: PASS` in the W16DISP run. The test
driver first allocates each back buffer with a 64-byte prefix, then
supplies only the pitch. The heap fits one back buffer. Request two
to check rollback with explicit video memory and the system memory
fallback with automatic placement. With one back buffer check the
displayed address, Lock bytes, busy reply, GDI page, loss on re-entry
to exclusive mode, Restore and final release after a flip.

Look for `GDI desktop change: PASS` in both HALTEST runs. W16DISP
rejects the request for 16 bpp. W16RECT changes to RGB555 while its
test HAL still reports the 8 bpp heap. The window procedure must
already see the new depth in DirectDraw during `WM_DISPLAYCHANGE`.
Check that the stale HAL stays inactive, the old video surfaces are
lost, the system surface keeps its pixels and colour key and the heap
returns at 8 bpp. Check that a lost surface rejects key changes and
retains its original value on Restore. Compare the
[overlay mode changes](cleanroom/ati-base.md#overlay-mode-changes)
on both ATI packages. Repeat the switch between opens with DDRAW.DLL
still loaded.
Compare with [Rage Pro on Windows 98 SE](cleanroom/ati-base.md#desktop-changes-with-directdraw-loaded).

HALTEST checks [certification](cleanroom/ati-base.md#directdraw-certification)
on the device and HEL, including the disabled device in emulation-only
mode. Hardware-only mode must keep the disabled HEL's dwCaps2 at zero.
Check that IDirectDraw7 reports WHQL level 1 with the test HAL.
DXTEST also requires HEL dwCaps2 to equal DDCAPS2_CERTIFIED and each
enabled or disabled device to report CANRENDERWINDOWED.

On W16RECT look for `DirectDraw desktop return: PASS`. Start at
640×480×8, switch temporarily to 16 bpp through GDI and restore before
changing modes. The temporary mode must stay. Use SetDisplayMode to
switch to 8 bpp and back to 16. Leave exclusive through version 1 and
release the object. Check that the DC still reports 16 bpp. Reopen,
switch to 800×600×16 and back to 640×480×16, then call
RestoreDisplayMode. Check the original RGB555 masks. Switch to 800×600×16
through DirectDraw and leave exclusive mode through version 1.
The window must still see the game mode. Explicit restore must bring
back the 8 bpp driver heap and report 8 bpp during WM_DISPLAYCHANGE.
Also check automatic restore through version 2 and on final release.

The same test toggles each source bit on 33-pixel XRGB8888 rows.
Check the [effective key masks](cleanroom/ati-base.md#reproducing-the-comparison)
on the 8 bpp desktop and on W16RECT's RGB555 desktop. A mirror and
a stretch must leave the plain copy's remembered mask intact. A
read-only source lock must clear it. On W16RECT also check that an
emulation-only object opened at 16 bpp still reports RGB555 after
GDI switches to 32 bpp and that a new primary has 32 bpp.
HALTEST also checks overlapping BltFast and partial source copies.
DXTEST checks [clipped stretches](cleanroom/ati-base.md#clipped-stretches)
at 8, 16 and 32 bpp, including mirrors, one-pixel intervals and
the border around a keyed copy.
Check that all four HEL effect masks include integer scaling on
both axes and that W16THAL's directional masks stay zero. In an
emulation-only session, [arithmetic stretching](cleanroom/ati-base.md#stretch-effects)
must fail without writing pixels, including on an equal-size copy.

The available byte counts come from GetCaps. No driver call count
is inferred on Windows 98 SE, which lacks W98RW_DDHalCalls.

#### Windows 98 SE control on Rage Pro PCI

Use a copy of the Windows 98 SE disk on the same Soltek PCI profile,
build 11669, 1002:4750 revision 5Ch, 4 MiB. The in-box DXATI.INF
selected ATIR3. Reboot after hardware detection. The first boot wrote
FailReason 0Bh. On the next boot the active device reported zero.

For the BASE control a second copy used the 69 installed files from
the win98rw ATII9XAE.INF installation and its display class and ATI
software keys. A fresh Display class number was used and the PCI
instance's Driver value pointed to it. This exercises the installed
package. Leaving the package in C:\DRIVER alone did not select it
automatically. Check the active PCI instance, its Driver value and
the corresponding DEFAULT and INFO subkeys before comparing results.

| Active package | DEFAULT driver and mini-VDD | MMIO | Linear | Desktop test |
|---|---|---:|---:|---|
| Windows 98 SE | ATIR3.DRV and ATIR3.VXD | 1 | 0 | 640×480×8 → 16 bpp, both colours read back |
| BASE | ATI2DRAE.DRV and ATI2VXAE.VXD | 1 | 1 | 640×480×8 → 16 bpp, both colours read back |

The [control results](cleanroom/win16-display.md#rage-pro-in-86box-build-11669)
rule out a missing driver package or an unsupported PCI ID as the
explanation for both failures. They do not test DirectDraw or the
actual Mobility M1.

#### Windows 98 SE control on Rage Pro AGP

Use a separate copy of the SE disk with the [AGP profile](../86box/README.md#ati-display-profiles)
and saved board NVR. The control used 86Box 11669, ASUS P3B-F,
Pentium II Deschutes 233 MHz, 64 MiB RAM and mach64_ragepro with
8 MiB, 1002:4742 revision 5Ch.

1. In the hardware wizard for the Intel 82443BX Pentium II Processor
   to PCI bridge with GART support, use the recommended search with
   no extra media. SE finds C:\WINDOWS\INF\MACHINE2.INF. Finish the
   wizard and let Plug and Play select ATI 3D Rage Pro (atir3) from
   DXATI.INF. Restart before checking the display class.
2. Check the Driver value under
   `Enum\PCI\VEN_1002&DEV_4742&SUBSYS_00000000&REV_5C\000800`.
   The in-box installation used Display\0003 on this disk.
3. Clone the booted SE disk for BASE. As in the PCI control, copy
   the 69 files installed by ATII9XAE.INF for this adapter on win98rw.
   Check each by SHA-256. Copy the corresponding Display\0000 and ATI
   software keys under a free number (0004 here), preserving the AGP
   MatchingDeviceId. Set the active instance's Driver to Display\0004.
   Reboot and check for RAGE PRO TURBO AGP 2X. This tests an installed
   package and does not exercise automatic INF selection for BASE.

The first wizard used a local SDL build for screenshots and keyboard
input. Both installations passed on fresh boots with unmodified 11669.
FailReason and ErrorCode were zero. ATIR3.DRV and ATIR3.VXD reported
MMIO 1 and Linear 0. ATI2DRAE.DRV and ATI2VXAE.VXD reported MMIO 1
and Linear 1. From 640×480×8 both CDS_TEST and the actual switch to
16 bpp returned zero. Red and green FillRect read back as 000000FFh
and 0000FF00h. Run the [DirectDraw memory comparison](cleanroom/ati-base.md#local-and-nonlocal-video-memory)
from a fresh 8 bpp desktop with BASE defaults.

### Radeon 7000 on QEMU

Use a separate win98rw disk and QEMU with
`-vga none -device ati-vga,model=rv100,vgamem_mb=128,guest_hwcursor=true`.
Copy EXTRA's `[GFX]_ati_radeon_7-8-9xxx_3.06` (revision 71694ea) to
`C:\RV`, keeping `B_11914` next to `C8_11774.INF`. Check the PCI
match and install the model for 1002:5159.

    C:\WINDOWS\W98RW
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST /F C:\RV
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST C:\RV\C8_11774.INF PCI\VEN_1002&DEV_5159

DRVINST installed 24 files into DISPLAY\0000's configuration. With
the disk path ignored, it found the model but missed all 24 files.
Reboot and run the display probe.

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x8
    C:\WINDOWS\W98RW C:\WINDOWS\SYSTEM\ATI2VXAG.VXD
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\RVE.LOG /L C:\WINDOWS\SYSTEM\ATI2DRAG.DRV /E /D

Repeat at 640x480x16. Check RVE.LOG as well as the exit code.
The old 32-segment limit rejected ATI2I9AG.DLL and InquireInfo
returned zero. With all 72 segments loaded, LibMain returned 1
for both the DRV and DLL. The two runs now give these results.

| Mode | InquireInfo AX | PDEVICE bytes requested | EnableDevice AX |
|---|---|---|---|
| 640x480x8 | 006Eh | 0488h | 0 |
| 640x480x16 | 006Eh | 0088h | 0 |

ATI2VXAG.VXD loaded, but there was no mini-VDD registration report
and the VDD API 83h calls showed no REGISTER_DISPLAY_DRIVER callback.
Both probes ended with an empty PDEVICE. The vendor display path
is still unavailable.

W16TEST.DRV exercises the same segment count without vendor files.
Its automatic data, fixed exports and internal selector relocations
use segment 72. The old loader fails check 04. W16TEST /T now
passes on QEMU with both 486 and Pentium III CPUs.

The regular boot above does not send PNP_NEW_DEVNODE to the display
mini-VDD. To send it, name the mini-VDD for the boot as well.

    SET W98RW_VDD_PNP=ATI2VXAG.VXD

The VxD finds 1002:5159 through the BIOS Find PCI Device call, maps
8000h bytes at FEBF0000h and calls KeQueryPerformanceCounter by
[INT 2Eh](cleanroom/vxd-services.md#161-kernel-functions-by-number-int-2eh-in-ring-0).
Windows 98 SE makes the same call at the same point. Before the kernel
handled it, the boot stopped at vector 46 (2Eh) with EAX 800000ECh.
With `W98RW /T` the log shows two `INT 2Eh 800000ec
KeQueryPerformanceCounter` lines. Then `configmg: mini-VDD ATI2VXAG.VXD
PNP_NEW_DEVNODE: CR 0, CF 1`, 20 of 62 mini-VDD functions registered
and GET_CHIP_ID 51591002h. With the node, the VDD API 83h calls from
ATI2DRAG.DRV reach REGISTER_DISPLAY_DRIVER. InquireInfo at 640x480x8
returned 10FF006Eh instead of 006Eh and EnableDevice still returned 0.
The notification remains experimental. Keep it separate from the
normal EnableDevice result.

To find the call on Windows 98 SE, install the same package there on
QEMU RV100 and boot with `-s -S`. Stop gdb at the address of IDT
entry 2Eh and record EAX, the stack words and where execution returns.
Record only registers, stack words and addresses, never code bytes.

To compare the mini-VDD's work with Windows 98 SE, run both systems
with `-trace 'ati_mm_*' -D file` and diff the MMIO order. On SE, set
hardware breakpoints at the mini-VDD's control procedure and on
returns into its object ranges from VMM, VDD and CONFIGMG services
(service tables at DDB+30h), and log the client registers at EBP.
The six differences this found are in
[mini-VDD boot on RV100](cleanroom/vdd.md#mini-vdd-boot-on-rv100).
After the fixes the PNP_NEW_DEVNODE MMIO order matches SE, but
EnableDevice still returns 0: the driver skips API 83h query 0Ch.

`-trace pci_cfg_read -trace pci_cfg_write` on both systems compares
configuration space as drivers see it; diff the last bus scan (the
mini-VDD's PCI BIOS B108h reads, 16 bytes per function, twice). To
see which service calls a driver makes before a point, a QEMU TCG
plugin that logs the data addresses read by instructions inside the
driver's object range shows the reads of VMM's service table (one per
call) without reading code. Hooking VMM service 17Dh (`_lmemcpy`) and
logging its three stack arguments showed where the RV100 mini-VDD
takes its BIOS tables from on QEMU: conventional memory, not a video
BIOS ([RV100 video BIOS tables](cleanroom/vdd.md#rv100-video-bios-tables-on-qemu)).
That is why EnableDevice differs from SE there, so Radeon 7000
EnableDevice cannot be compared with SE on QEMU.

TESTVXD checks those answers on every PCI display: VDD_EnableDevice
returns its mask for the display node, DISPLAYINFO has info flags C0h
and zero refresh limits, the command register has bits 0 to 2 set, an
enumerator write of one byte changes only that byte, `Get_DDB` with
id 1 gives VMM's DDB with entry 1AEh, and `_MapPhysToLinear` of zero
bytes maps. All of them count towards VXDTEST check 15.

To test VxD selector lifetime, load TESTVXD at boot and run
DPMITEST, VMTEST and VXDTEST in that order. TESTVXD allocates a
selector at Sys_VM_Init. VXDTEST check 15 asks the driver to read
back its descriptor and free it. Running VXDTEST without a preceding
protected-mode client skips the client exit that exposed the bug.

With `W98RW /T`, the VMM page selftest aliases two pages of a test
allocation by copying the frame number of the second into the first
entry. It checks that only the second still maps its own RAM and that
freeing the block returns both original frames exactly once.

TESTVXD requests the same two device pages twice through
`_MapPhysToLinear` and checks an unaligned subrange ending at the
page boundary. It then extends that request by one byte and verifies
the third physical page with `_CopyPageTable`. These checks never
read or write device memory. They contribute to VXDTEST check 15.

With a PCI display, TESTVXD also checks an unaligned read spanning
the class code and a rejected read crossing the 256-byte boundary.
For a display with an
assigned memory BAR0, TESTVXD compares it with the first memory base
from CM_Get_Alloc_Log_Conf and checks for a nonzero length. The video test disks
install VDDTEST.INF. The Cirrus boot checks that display notification
is off by default. The ATI boot selects TESTVXD.VXD by name and checks
the load type and devnode against DISPLAYINFO. Before accepting
the node, TESTVXD also checks that the earlier VDD service 14h reply
already contained the `w16disp.drv` name installed by VDDTEST.INF.

### S3 Trio64V2/DX on 86Box

Use the [486 PCI control](../86box/nfs2/libretto-20ct-s3.cfg) with
2 MiB of video memory and a separate disk. From Windows 98 SE copy
`INF\DXS3.INF`, `SYSTEM\S3MM.DRV`, `SYSTEM\S3MM.DLL`, `SYSTEM\S3.VXD`
and the six INIs from the Windows directory (8811 and 8814, each with
the suffixes `_HWC.INI`, `_SWC.INI` and `_DIG.INI`) into C:\DRV.
Boot without an earlier INSTALL of W98RW.COM and run

    C:\WINDOWS\W98RW
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST C:\DRV\DXS3.INF PCI\VEN_5333&DEV_8901

After nine files have been copied, reboot the same way and run

    SET W98RW_VIDEO=640x480x16
    C:\WINDOWS\W98RW /T C:\DRV\S3.VXD
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\DRV\S3E.LOG /L C:\DRV\S3MM.DRV /E /P /D

On 2026-12-14 the Am486DX4/75 control in 86Box 6.0 build 9001
reported S3MINI, 35 registered functions, chip id 890100h and 2048 KiB.
Look for `ddraw: physical write combining unavailable`, then
`REGISTER_DISPLAY_DRIVER` with carry clear. Before the capability
check the same CPU faulted in VDD function 83h. Set the mode before
starting the kernel so the driver sees it through the VDD.

In S3E.LOG both Enable calls succeeded. The PDEVICE and the HAL
reported 640×480 and pitch 1280 at 16 bpp. Both PATCOPY and SRCCOPY
returned success in AX. DDVERSIONINFO returned zero, but
DDGET32BITDRIVERNAME returned S3MM.DLL, DriverInit ran and
DDCREATEDRIVEROBJECT succeeded. DDHALINFO had size 460, two heaps,
32 modes and two FOURCCs.

With /E /P, W16TEST reads both 200×120 rectangles and the one-pixel
border around each on a linear 16-bit DIBENGINE screen. On a fresh
screen expect four zero counts in the readback line. This passed on
the S3 (RGB565, red F800h) and the GD5429 (RGB555, red 7C00h).

For DirectDraw use a fresh boot with the same VxD and installed files.
Repeat once with 8 instead of 16 in the first command.

    SET W98RW_VIDEO=640x480x16
    C:\WINDOWS\W98RW /T C:\DRV\S3.VXD
    SET W98RW_DISPLAY=C:\DRV\S3MM.DRV
    SET PATH=C:\DRV;%PATH%
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /T > C:\DRV\HAL.LOG

Expect an active HAL, primary and offscreen pitches of 1280 at 16 bpp
or 640 at 8 bpp, a nonzero count of handled calls and a zero exit code.
Check W98RW.LOG for DISPLAY_DRIVER_DISABLING and the client exit code.
The test locks the primary at the desktop depth and checks offscreen
fills and copies. It does not change modes. See the
[86Box measurements](BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx).

For the depth change test use `HALTEST /M /T` in place of `HALTEST /T`.
Start once at 8 bpp and once at 16 bpp. The program requests the other
depth and returns to the original one without leaving exclusive mode.
It checks that the HAL is off during VBE, then checks the original
primary address and pitch, the HAL call count and a pixel in a new
offscreen surface. The extended test also checks
[lost surfaces and Restore](#ati-base-with-the-default-settings).
In a 16-bit VBE mode with room for page flipping
it also checks GetPixel on the newly displayed page after Flip.
Both directions passed on the S3 control with
the Windows 98 SE driver before the added Restore checks.
This exercises ReEnable at the starting
depth. The intermediate mode still comes from VBE.

To check ownership in [NFS II SE](BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx),
boot with S3.VXD and W98RW_VIDEO=640x480x8 for the race depth.
Set W98RW_VIDEO=640x480x16 and W98RW_DISPLAY=C:\DRV\S3MM.DRV
before starting the shell. Check W98RW_DISP_DRIVER in W98RW_DispInfo
on the desktop, in the menu and again after entering the race.

### The desktop on the Windows 98 driver

GDI32 can use such a driver as the screen instead of a VESA mode
(checked with the Cirrus driver in QEMU `-vga cirrus`). With the driver
installed in the registry as above, after F5:

    C:\WINDOWS\W98RW C:\DRV\CIRRUS.VXD
    SET W98RW_DISPLAY=C:\DRV\CIRRUSMM.DRV
    C:\WINDOWS\W32RUN C:\WINDOWS\SHELL.EXE

The driver sets the mode and does screen to screen copies. It also
handles solid fills and plain text at 8 bpp. GDI32 draws the rest. Without the
variable, or if the driver does not load, GDI32 uses VESA as before.

For the 86Box GD5429 VLB (1 MiB), install `DXCIRRUS.INF *PNP0914`
with DRVINST on the first boot. Include SUPERVGA.DRV with CIRRUSMM.DRV,
CIRRUS.VXD and CIRRUSMM.DLL. Check that W98RW starts only once on
the next boot, with CIRRUS.VXD on its command line. An earlier INSTALL
in FDCONFIG.SYS without the VxD will preempt it. Check W98RW.LOG for
the mini-VDD, chip id 40, 1024 KiB and the GD5429 VFlatD base.
For this test set `W98RW_VIDEO=640x480x8` before starting W98RW.
W16TEST /E should give a 640x480x8 PDEVICE (type 5250h, pitch 640),
a red rectangle and its copy. For NFS II SE compare the race's 8-bit
primary Lock address against the VFlatD base in the same boot's log.
The 16-bit intro uses a separate VBE shadow.

`SET W98RW_W16TRACE=1` logs the driver's calls to the debug console.

The driver's DirectDraw HAL ([cleanroom/ddhal.md](cleanroom/ddhal.md))
can be looked at without the desktop. With `CIRRUSMM.DLL` next to the
driver, after the same `W98RW` line,

    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /L C:\DRV\CIRRUSMM.DRV /N /D

enables the driver, makes the DirectDraw escapes, loads the HAL DLL,
calls its `DriverInit` and prints the `DDHALINFO` the driver hands over
(callback tables, heaps, caps). Nothing is checked; for a laptop's
driver send the output (or the `/F` file) as above.

With the variable set, DirectDraw programs use the driver's HAL for
surfaces in video memory at the desktop's mode:

    SET W98RW_DISPLAY=C:\DRV\CIRRUSMM.DRV
    C:\WINDOWS\W32RUN C:\TESTS\HALTEST /T

prints `ddraw: HAL of the display driver: ...` and the speed of blits in
video memory through it (`SET W98RW_DDHAL=0` for the same numbers by our
HEL); `DXTEST /T` the same way runs all DirectDraw checks on it.

## AGP GART on 86Box

This checks the kernel's GART services with the chipset miniport of
Windows 98 itself ([cleanroom/gart.md](cleanroom/gart.md)). QEMU has no
AGP chipset, so CI runs a fake miniport (`TESTMP.PCI` on `wdm.img`);
the real one needs 86Box with an Intel 440BX board (for example the ASUS
P3B-F) and an AGP card such as the ATI Rage Pro AGP.

1. Copy `PCIMP.PCI` from `C:\WINDOWS\SYSTEM` of your own Windows 98 to
   `C:\WINDOWS\SYSTEM` of the win98rw disk. It is not part of win98rw.
2. Make sure the disk's registry has the key
   `HKLM\System\CurrentControlSet\Services\VxD\PCI\GARTMiniports\71908086`
   (`Name`, `Path` = `PCIMP.PCI`, `Instance` = `00 00 00 00`). Images
   built from `tests/registry/base.reg` have the keys of all nine
   chipsets of Windows 98's `MACHINE.INF`.
3. Copy `GARTTEST.EXE` from `build/` and boot. The kernel log must show
   `gart: Intel 440BX (PCIMP.PCI) for host bridge 71908086`.
4. Run `GARTTEST /T` (reserve, commit, free through the vendor API) and
   `GARTTEST /A`: it commits four pages, maps the AGP aperture and
   checks that the aperture shows the same memory as the committed
   pages, both ways. It prints `GARTTEST: PASS`.

Result on 86Box (build 11669, P3B-F, Rage Pro AGP, 2026-12-16): the log
shows `gart: Intel 440BX (PCIMP.PCI) for host bridge 71908086, instance
0, features 0, aperture base e4000000`, `GARTTEST /A` passes (aperture
E6000000h, four pages both ways), and `GARTTEST /T` passes with a
chipset miniport since the test stopped expecting the two reservations
to be adjacent.

`NLPROBE.EXE` (`tools/nlprobe/`) shows what DirectDraw makes of the
driver's nonlocal heap on either system: HAL caps, local and nonlocal
total and free bytes, surfaces created in each heap (caps, pitch,
address, a pattern written and read back) and the `GARTAddress` and
`GARTPhysAddress` values ATI's drivers write under
`HKLM\Software\ATI Technologies\Driver\NNNN\3DHAL`. It appends to
`C:\NLPROBE.LOG`. In CI the same path runs with a test driver
(`HALTEST /N` on `wdm.img`, [cleanroom/gart.md](cleanroom/gart.md#7-directdraw-nonlocal-heaps)).

`W98RW_GART` (page "win98rw Settings", row GART) is `AUTO` by default:
the miniport loads when the system has an AGP display adapter. `ON`
loads it on any board with a known host bridge, `OFF` never.

## What to send

A photo or the text of the output, the laptop model and, if something
went wrong, what exactly was on the screen. The exit codes of the test
programs:

- W98RW: 0 success, 1 processor older than a 386, 2 a V86 memory manager
  is running (EMM386/JemmEx), 3 A20 did not turn on, 5 HIMEM is loaded,
  6 W98RW.SYS not found or unreadable, 7 DOS did not come back in V86
  mode after the kernel started, 8 a VxD file from the command line was
  not found (or there are more than 8), 9 the CPU is too old for this
  build.
- V86TEST: 1 DOS is not in V86, 2 the timer does not tick, 3 file error.
- HDTEST (`test.img` only; by hand: copy `HDTEST.COM` and a `HDTEST.TXT`
  holding the line `win98rw hard disk test` to the root of C: and run
  `C:\HDTEST`): 1 the BIOS does not see the hard disk, 2 the MBR cannot
  be read through INT 13h AH=02h, 3 through AH=42h (LBA), 4 the floppy
  in A: cannot be read (the automatic run has `floppy.img` there), 5 `C:\HDTEST.TXT` cannot be read, 6 `C:\HDTEST.OUT`
  cannot be written or read back; for a BIOS or DOS error its code is
  added on the screen.
- FSTEST (`W32RUN FSTEST`): the kernel's own disk from Win32 and DOS, all
  in `C:\FSTMP`, which it removes; `FSLOCK.COM` must be in its directory.
  The exit code is the number of the failed check, the line on the screen
  says what and the Win32 error: 1 GetDriveTypeA or GetDiskFreeSpaceA,
  2 making directories, 3-9 a 300,000-byte file (writing in odd pieces,
  reading back with seeks, a write past the end, SetEndOfFile, a
  duplicated handle, file times), 10 attributes and errors, 11-15 90
  files in a directory, listing with wildcards, relative names, rename
  and move, deleting, 16 free space, 17 DOS's COPY of the file, 18
  FSLOCK's volume lock refused while a file is open, 19-20 the lock: DOS
  writes `DOS.TXT` and deletes a file, the kernel reads them back after
  the unlock, 21 cleaning up (all the free space back). Afterwards check
  the card with SCANDISK or fsck.fat on another machine.
- XMSTEST, EMSTEST, PICTEST and DPMITEST: the number of the failed check; the text
  is printed on the screen. In a DOS window DPMITEST also prints the
  conventional memory DOS gave it (`DPMITEST: conventional memory in the
  DOS window: N KiB`, about 494 on QEMU); below 470 KiB is check 17.
  Check 18 (in a DOS window) starts a copy of DPMITEST from protected
  mode (`DPMITEST /N`, which exits with 42 as soon as it is a client):
  a nested client, `DPMITEST: a nested client ran` on the screen.
  Check 19 (in a DOS window): a 64 KiB block freed between two others and
  allocated again comes back at its address (first fit, as Windows 98's
  host; Fallout's sound driver keeps using a freed music buffer).
  Check 24 allocates a specific LDT slot, loads ES and frees the slot
  through INT 31h AX=0001h. ES must be zero on return and both LSL
  and LAR must reject the old selector.
  `DPMITEST /B` is a program that breaks on
  purpose (its stack pointer is garbage when the timer interrupt
  arrives): the kernel log shows `dpmi: bad client memory at ...` and the
  fault report, the program ends and the DOS prompt comes back.
  `DPMITEST /K` does the same with a stack that points into the kernel. A
  `win98rw PANIC` or a hang there is the failure.
- VMTEST: 1 no VM API, 2 a VM cannot be created, 3 file error in VM 1,
  4 error in the second VM, 5 the second VM did not exit, 6 the timer is
  shared, 7 the current directory is shared, 8 the screen did not switch (`test.img` has
  `LASTDRIVE=Z`, as the system disk: the 26 current directories must still
  fit each VM's instance data, or the log says `vm: no room for N bytes of
  instance data`).
- IOSTEST (`test.img`, in the kernel log as `IOSTEST: FAIL at check N`):
  1 the hard disk's DCB was not offered to it or its calldown could not
  be inserted, 2 `ISP_GET_FIRST_NEXT_DCB`, 3 `ISP_CREATE_IOP`, 4 a
  synchronous read of sector 0 (status, the done flag, 55AAh, its
  calldown or callback not passed), 5 an asynchronous read (no
  `IOR_callback` or a wrong handle), 6 writing sector 0 back and reading it
  again, 7 `ILB_internal_request`.
- VXDTEST (`interactive.img`): 1 TESTVXD not loaded (no entry point),
  3 wrong initialisation messages, 4 Create_VM/Destroy_VM did not arrive,
  5 and 6 hooking INT 66h, 7 port 1E0h, 8 reading VM memory through
  High_Linear, 9 the VM area in the control block, 10 nested execution
  or a DOS call from a VxD, 11 V86 callback, 12 IRQ 8 (RTC clock) did not
  reach the VM through VPICD, 13 a VxD's V86 breakpoint, 14 the Sound
  Blaster node from `BLASTER` in CONFIGMG (TESTVXD did not get the node
  through PNP_NEW_DEVNODE and MMDEVLDR, CONFIG_START did not arrive, the
  resources, node name or IRQ descriptor are wrong; without `BLASTER`
  the check is skipped), 15 VMM services: VXDLDR, semaphores (including
  a wait that IRQ 8 ends), V86MMGR, _GetPhysPageInfo, the temporary V86
  data area or local trapping of port 1E0h.
- SBTEST: 1 no DSP at the address from `BLASTER`, 2 the DSP is not
  version 4, 3 no IRQ after an 8-bit block, 4 no IRQ after a 16-bit
  block, 5 `BLASTER` lacks A, I, D or H, 6 a VM cannot be created, 7 the
  VM did not exit; the others print text on the screen.
- W32RUN: 250 no 32-bit DPMI (W98RW is not running), 251 KERNEL32.DLL not
  found or damaged, 252 out of memory, 253 no program given, 255 the
  program did not load (the reason is on the screen).
- W32TEST, CONTEST, CRTTEST, GUITEST and W16TEST: the number of the
  failed check.
