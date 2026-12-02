# Speed and memory against Windows 98

Every CI run boots win98rw to the desktop in QEMU, measures it with the
[`W32PROBE /B`](../tools/w32probe/w32probe.c) probe and compares it with a
reference Windows 98, measured once the same way, and with the last green
run of `main`. The table is in the run summary and in the `bench-results`
artifact. A metric that got worse than on `main` by more than its
threshold is marked ⚠️ and raises a warning in the run.

    make bench                      # the build's own profile, build/bench/report.md
    PROFILES="486 pentium3" make bench   # these profiles
    BENCH_PREV=old/results.json BENCH_STRICT=1 make bench   # fail on a regression
    make CPU=p2 bench               # the Pentium II/Crusoe build (docs/BUILD.md)

Each CPU build ([BUILD.md](BUILD.md)) is measured on its own CPU's
profile: the 486 build on the 486, the Pentium MMX build on the Pentium
MMX, the Pentium II build on the Pentium III. Its "previous" column is
the last `main` run of the same build.

## How we measure

- **Deterministic clock.** QEMU runs with `-icount shift=N,sleep=off`:
  every guest instruction takes exactly 2^N ns of virtual time, and idle
  time (HLT) is skipped. The guest TSC counts virtual nanoseconds since
  power-on, so the numbers do not depend on the speed or load of the
  host: the same commit gives the same numbers on a laptop and in CI. What
  is measured is the number of instructions executed and the waiting for
  timers and devices, which is what the OS controls. Caches, pipelines and
  the speed of real disks are not modelled; real hardware is measured
  separately ([HARDWARE.md](HARDWARE.md)).
- **Profiles** are the same as in the boot tests: 486 with 20 MB, 2^5 ns
  per instruction (about 31 MIPS, Libretto 20CT); Pentium MMX with 32 MB,
  2^3 ns (125 MIPS, Libretto 70CT); Pentium III with 64 MB, 2^1 ns
  (500 MIPS, VAIO Z505). The 486 has the TSC turned on (`486,tsc=on`) so
  that the probe can read the clock. Both systems run on the same machine:
  Cirrus VGA, no network, RTC clock starting at 2026-01-15 12:00.
  `-rtc clock=vm` does not work: Windows 98 hangs while booting with it.
- **win98rw**: `build/bench.img` + `build/bench-hd.img`: FreeDOS from the
  floppy, then `W98RW` (without `/T`) and `W32RUN SHELL` from C:; the
  shell's `[Startup]` starts `W32PROBE.EXE /B /D`.
- **Media.** Both systems run from an IDE disk: for win98rw the
  `bench.img` floppy only starts DOS, while `W98RW`, the shell and the
  programs are on `bench-hd.img` (C:); Windows 98 has everything on its
  own disk. On the same commit, the difference between the floppy and the
  IDE disk is within 0.3 ms per program start and 20 ms per boot: time
  here is instructions, not waiting for the disk.
- **Windows 98** (the reference image): Windows 98 SE as installed by
  Windows 98 QuickInstall v1.1.0, "micro" with DirectX 8.1, on an IDE
  disk, with `W32PROBE.EXE` in the StartUp folder
  ([below](#the-reference-image)). It is installed, run and measured only
  locally and only from the outside ([CLEANROOM.md](CLEANROOM.md)); not a
  single Microsoft file is in the repository or in CI, only the numbers
  in [`bench/win98.json`](bench/win98.json).

## Metrics

Lower is better everywhere except free memory.

| Metric | How |
|---|---|
| Boot to desktop | the TSC at the moment the shell starts the probe from StartUp: power-on, BIOS, DOS, kernel, shell |
| Memory used at the desktop | machine memory minus the available physical memory from `GlobalMemoryStatus`, after 10 s of rest |
| CPU taken by the idle system | for 2 s the probe spins a loop of known length and calls `Sleep(0)` after every 131,072 instructions, like an ordinary program; the share of instructions the virtual CPU could have run but the probe did not get went to the system (interrupts, scheduler, other processes) |
| Start and exit of a Win32 program | `CreateProcess("W32PROBE /C")` until the process ends (best of 3) |
| Start of a program that opens a window | the same with `/W`: registers a class, opens, paints and closes a window |
| Start of FM.EXE until it is ready for input | the file manager in `C:\BENCH`, both panels on that folder with 30 files: `CreateProcess` until `WaitForInputIdle` returns, `FindWindow("FMMain")` finds the window and it answers `SendMessage(WM_NULL)` (best of 3) |
| Create, paint and close a window | inside the probe's process, average of 5 |
| PostMessage + GetMessage | in one thread, average of 1000 |
| SendMessage to the shell | `SendMessage(WM_NULL)` to the `Shell_TrayWnd` window (Explorer or SHELL.EXE) in another process, average of 200 |
| System Win32 DLLs in memory | Windows 98: total image size of the DLLs loaded at the desktop (Toolhelp); win98rw: the DLLs imported by SHELL.EXE and W32PROBE.EXE, by `SizeOfImage` |
| Kernel image | Windows 98: size of VMM32.VXD; win98rw: W98RW.SYS |
| File calls | in `C:\BENCH` with the disk cache warm: open and close a file by name; list the folder (32 files) with FindFirstFile/FindNextFile; create a file, write 1 KB, close and delete it; write 256 KB to a new file in 4 KB calls and close it; read it back (averages) |

The FM.EXE row is the whole start: the program is loaded, has read its
settings and the folder for both panels, has painted its window and waits
for a message. It is not "until the window exists": how early another
program sees a new window depends on when the scheduler lets it look, not
on how long the start takes. The probe makes the workload the same on both
systems: it creates `FILE01.TXT`..`FILE30.TXT` in `C:\BENCH` and writes
both panels' folder into `C:\BENCH\FM.INI` before it measures. The first
of the three starts reads the program from the disk; later ones find it in
memory on both systems (Windows 98: its file cache; win98rw: the copy
KERNEL32 keeps of a program that is started again).

If a child process does not exit within 15 s (FM.EXE: within 10 s after
`WM_CLOSE`), the probe writes `hung`, and if the probe does not finish
within `BENCH_TIMEOUT` (600 s), some numbers are missing; both go into the
list of regressions. CI does not turn red because of it (only with
`BENCH_STRICT=1`): the measurement highlights, it does not block.

Regression thresholds against the previous run (both must be exceeded):
time +5 % and a small absolute step, memory +2 % and 64 KB, DLL and kernel
sizes +2 % and 4 KB, idle CPU +1 percentage point (`tools/bench/bench.py`,
`METRICS`).

## Results

Both systems measured on 2026-12-01 (commit fd971ce) with the same probe
and the same FM.EXE, in a local QEMU 8.2.2 (under `-icount` the
instruction count does not depend on the QEMU version). The numbers of
the current code are in the summary of every CI run. ✅ better than
Windows 98, ❌ worse.

#### 486-20m (20 MB, 31 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 8,935 ms | 2,429 ms | ✅ -73 % |
| Memory used at the desktop | 18,180 KB | 2,704 KB | ✅ -85 % |
| Memory free at the desktop | 2,300 KB | 17,776 KB | ✅ ×7.7 |
| CPU taken by the idle system | 0.8 % | 0.5 % | ✅ -0.3 pp |
| Start and exit of a Win32 program | 23.7 ms | 5.9 ms | ✅ -75 % |
| Start of a program that opens a window | 32.6 ms | 11.6 ms | ✅ -64 % |
| Start of FM.EXE until it is ready for input | 55.2 ms | 49.5 ms | ✅ -10 % |
| Create, paint and close a window | 5.90 ms | 3.79 ms | ✅ -36 % |
| PostMessage + GetMessage round trip | 88.0 µs | 31.0 µs | ✅ -65 % |
| SendMessage to the shell (another process) | 322.1 µs | 71.9 µs | ✅ -78 % |
| System Win32 DLLs in memory | 3,860 KB | 780 KB | ✅ -80 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 161 KB | ✅ -82 % |

#### pentium-32m (32 MB, 125 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 4,261 ms | 2,123 ms | ✅ -50 % |
| Memory used at the desktop | 18,424 KB | 2,716 KB | ✅ -85 % |
| Memory free at the desktop | 14,344 KB | 30,052 KB | ✅ ×2.1 |
| CPU taken by the idle system | 0.4 % | 0.3 % | ✅ -0.1 pp |
| Start and exit of a Win32 program | 6.0 ms | 1.5 ms | ✅ -76 % |
| Start of a program that opens a window | 8.5 ms | 2.9 ms | ✅ -66 % |
| Start of FM.EXE until it is ready for input | 14.9 ms | 12.4 ms | ✅ -17 % |
| Create, paint and close a window | 1.03 ms | 0.95 ms | ✅ -8 % |
| PostMessage + GetMessage round trip | 23.0 µs | 7.7 µs | ✅ -67 % |
| SendMessage to the shell (another process) | 79.2 µs | 17.9 µs | ✅ -77 % |
| System Win32 DLLs in memory | 3,860 KB | 780 KB | ✅ -80 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 161 KB | ✅ -82 % |

#### pentium3-64m (64 MB, 500 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 3,007 ms | 2,000 ms | ✅ -33 % |
| Memory used at the desktop | 19,120 KB | 2,748 KB | ✅ -86 % |
| Memory free at the desktop | 46,416 KB | 62,788 KB | ✅ +35 % |
| CPU taken by the idle system | 0.3 % | 0.2 % | ✅ -0.1 pp |
| Start and exit of a Win32 program | 1.5 ms | 0.4 ms | ✅ -75 % |
| Start of a program that opens a window | 2.1 ms | 0.7 ms | ✅ -65 % |
| Start of FM.EXE until it is ready for input | 3.7 ms | 3.1 ms | ✅ -17 % |
| Create, paint and close a window | 0.26 ms | 0.24 ms | ✅ -8 % |
| PostMessage + GetMessage round trip | 5.2 µs | 1.9 µs | ✅ -63 % |
| SendMessage to the shell (another process) | 22.5 µs | 4.4 µs | ✅ -80 % |
| System Win32 DLLs in memory | 3,860 KB | 780 KB | ✅ -80 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 161 KB | ✅ -82 % |

win98rw reaches the desktop in a third to a half of the time Windows 98
needs and uses six to seven times less physical memory. Programs start
2.8 to 4 times faster, a window is created, painted and closed 8 %
faster on the Pentiums and a third faster on the 486, a message to
another process takes less than a quarter of the time, and the idle
system takes less of the CPU than on Windows 98 on all three profiles.

### File calls

The kernel's own disk driver and FAT ([cleanroom/disk.md](cleanroom/disk.md))
serve Win32 file calls without DOS. Measured on 2026-12-02; "through
DOS" is the path of `SET W98RW_DISK=BIOS`, where every call goes to DOS
in V86 mode and DOS reads through the BIOS. The Windows 98 file numbers
exist for the 486 and Pentium MMX profiles.

| Metric | 486: through DOS | 486: own disk | 486: Windows 98 | P-MMX: through DOS | P-MMX: own disk | P-MMX: Windows 98 |
|---|---:|---:|---:|---:|---:|---:|
| Open and close a file by name | 864 µs | 491 µs | 475 µs | 216 µs | 123 µs | 119 µs |
| List a folder of 32 files | 4,254 µs | 3,044 µs | 4,382 µs | 1,063 µs | 760 µs | 1,094 µs |
| Create, write 1 KB, close, delete | 3,734 µs | 1,299 µs | 1,941 µs | 1,173 µs | 325 µs | 484 µs |
| Write 256 KB to a new file | 35.1 ms | 14.2 ms | 10.7 ms | 15.5 ms | 3.6 ms | 2.7 ms |
| Read 256 KB from a file | 27.8 ms | 7.8 ms | 10.7 ms | 13.1 ms | 2.0 ms | 2.7 ms |

Every file call is 1.7 to 7 times faster than through DOS. Against
Windows 98, listing a folder, small files and reads are 30 to 35 %
faster and opening a file is within 3 %. Writing a large file is still
about a third slower: the kernel copies the data into its cache and
updates the FAT for each new cluster as it goes, where Windows 98 only
copies and allocates later. Write-back itself runs in the background
(at most 64 sectors or 2 ms per timer tick) and is not in these numbers
on either system.

Windows 98's own numbers move between runs where a timer or the disk is
involved: on the Pentium profile its FM.EXE row came out between 13.6 and
14.9 ms, its idle row on the 486 between 0.8 and 2.5 %. The reference
holds one whole run.

The idle row is mostly the price of the probe's own `Sleep(0)`. On
Windows 98 that is about 400 instructions. On win98rw a trip through the
kernel's scheduler costs about 690, but KERNEL32 reads the kernel's
scheduler hint page (vendor API 31Ch) and makes the trip only when
another thread could run: two of three `Sleep(0)` calls cost about 60
instructions. The rest are made while the shell's next wake time
(it wakes ten times a second for a few hundred instructions) is less than
one timer period away, when only the kernel can tell from the PIT
whether it has come.

### What the speed comes from

What each technique is worth on the Pentium MMX profile, measured when
it went in:

| Metric | before | after | what was done |
|---|---:|---:|---|
| Start and exit of a program | 68.7 ms | 2.5 ms | 95 % of the time the kernel zeroed ~3 MB per process byte by byte (the whole stack reserve and heap at once); now DPMI pages are allocated on first touch, memset/memcpy work 4 bytes at a time |
| | 2.5 ms | 1.6 ms | the program file is opened once instead of three times; a program that is started again comes from the copy KERNEL32 keeps in memory, with no disk read; DOS no longer asks the BIOS for a key on every call (BREAK is off while Win32 programs run) |
| Memory used | 10,000 KB | 2,724 KB | untouched stack and heap reserve takes no memory |
| | 2,724 KB | 2,704 KB | KERNEL32's thread table is scanned up to the highest slot in use, not to its end: a scan of all of it took all its pages |
| | 2,712 KB | 2,716 KB | the scheduler's hint page (31Ch), one page of the kernel programs may read (2,712 KB is main after the reliability work) |
| Idle system CPU | 14.9 % | 0.6 % | a thread waiting in GetMessage sleeps in the kernel (318h/319h): a message, a timer or an interrupt wakes it, not every `Sleep(0)` of another program; switching address spaces touches only the page directory entries in use |
| | 0.6 % | 0.3 % | `Sleep(0)` and other yields do not enter the kernel when its hint page (31Ch) says no other thread can run and none wakes within a timer period; the scheduler reads the PIT only for a thread whose wake time may have come |
| SendMessage to another process | 193 µs | 70 µs | the same, plus the sender waits for the reply without spinning |
| | 70 µs | 18 µs | the sender hands the CPU straight to the receiver and gets it back with the reply (31Ah/31Bh), without a round through the other threads |
| Create, paint and close a window | 7.91 ms | 3.88 ms | fills 4 bytes at a time, text and straight lines without per-pixel clip checks, one repaint under the closed window instead of two |
| | 3.88 ms | 0.95 ms | the taskbar repaints only the button that changed; what the receiver of a message has left to do (the shell painting its new button) waits until the sender waits, as on Windows 98; only the windows under a moved or closed window are repainted, and only where they show; fills and clip lists cost fewer instructions |
| Start and exit of a program | 1.6 ms | 1.5 ms | the new process loads its program from the file CreateProcess has already opened and checked, instead of opening it again (an open is about 16,000 instructions in DOS) |
| DOS call (`SetFilePointer`) | 2,195 | 1,925 instructions | the way to DOS and back: no check of the virtual PIC when nothing is requested, no read of the INT instruction for INT 31h, no copy of the frame |
| Start of FM.EXE until ready | 27.6 ms | 12.5 ms | all of the above for program start; text is drawn glyph by glyph in one loop over the rows that have ink; the last INI file stays in memory; the drive list comes from the DOS drive table instead of one DOS call per letter; the first activation does not read both folders again |
| | 12.5 ms | 12.4 ms | the program file opened once, cheaper DOS calls |

Where the start of FM.EXE goes now (1.55 million instructions): 45 %
GDI32 (nearly half of it the text of the two file lists), 23 % KERNEL32
(formatting dates and numbers, binding imports, sorting), 14 % the kernel,
10 % DOS in V86 mode (64 `FindNext` calls at about 2,600 instructions
each, two `FindFirst` and one open at 15,000 each).

A DOS call from a Win32 program costs about 1,900 instructions before DOS
does anything useful: about 300 in KERNEL32, 1,250 in the kernel (three
traps: the INT 31h, the INT 2Ah DOS makes for its critical section, the
return from V86 mode) and 350 in DOS's own entry and exit. Opening a file
or looking one up by name is 15,000 to 16,000, almost all of it FreeDOS
walking the path and the directory.

With the native Cirrus driver of Windows 98 (run locally, `W98RW_DISPLAY`)
a window takes 0.87 ms and FM.EXE 17.6 ms: fills go to the blitter, but
every string is a call into the 16-bit driver.

At the desktop Windows 98 has 6 processes (KERNEL32, MSGSRV32, MPREXE,
EXPLORER, SYSTRAY and the probe) and 22 different DLLs, 3,860 KB of
images, and its `VMM32` folder holds 13 VxDs; win98rw has the shell and the
probe with KERNEL32, USER32 and GDI32.

## Where the time goes (profiling)

    scripts/qprof.sh pentium 5,7 30     # profile, phases, number of lines

`scripts/qprof.sh` boots `build/bench.img` on one profile under `-icount`
with the QEMU plugin [`tools/qprof`](../tools/qprof/qprof.c), which counts
executed instructions by address, and prints the busiest functions in
each phase. The probe marks the phases itself (`PHASE(n)` in W32PROBE:
`MOV EAX, 4D5250xxh`): 1 idle, 2 program start, 3 programs with a window,
4 FM.EXE, 5 window, 6 PostMessage, 7 SendMessage; phases 2 to 4 mark the
last of the three starts, the one like the best that is reported, and
phase 4 ends when FM.EXE is ready. Symbols come from
unstripped copies of the DLLs and EXEs, built with the same Makefile
commands without `-s`, and from `build/kernel.elf`. The numbers are exact
and identical from run to run. Needs QEMU with plugins and its
`qemu-plugin.h` (`QEMU_PLUGIN_H=directory`), and glib.

## The reference image

The same Windows 98 installation is the reference for everything that is
compared with the original: these measurements, the DirectX test logs
([directx/files.md](directx/files.md), [directx/winetest.md](directx/winetest.md))
and the DirectDraw and Direct3D speed tables. It exists only on the
machine of whoever measures; the repository holds numbers and logs of
our own test programs, never its files.

Measuring it again is only needed if the probe or the method changes. On
your own machine with Linux and QEMU (never in CI):

1. Boot `win98qi_v1.1.0_micro_directx81.iso` with a 2 GB raw IDE disk
   holding one active FAT32 partition (the boot-from-CD prompt waits only
   a couple of seconds: it helps to start QEMU with `-S`, type `cont` and
   press Enter right away), install with the default settings, wait for
   the first boot to finish (Date/Time: OK), shut down from the Start
   menu.
2. With mtools on the partition (`DISK.img@@32256`): `W32PROBE.EXE` into
   `C:\WINDOWS\START MENU\PROGRAMS\STARTUP\`, `FM.EXE` and `FM.INI` into
   `C:\BENCH\`, the files `C:\PROBE.BEN` and `C:\PROBE.DBG` (any content),
   `BootDelay=0` in the `[Options]` of `C:\MSDOS.SYS` (otherwise Windows
   waits 2 s for F8, and win98rw does not). The probe adds its 30 files
   and the `[Panels]` of `FM.INI` itself. Keep the installed disk as it is
   and measure on a copy: the run leaves the disk changed.
3. `scripts/bench-win98.sh DISK.img VMM32_KB`, then copy
   `build/bench-win98/results.json` to `docs/bench/win98.json`.
