# Speed and memory against Windows 98

Every CI run boots win98rw to the desktop in QEMU, measures it with the
[`W32PROBE /B`](../tools/w32probe/w32probe.c) probe and compares it with a
reference Windows 98, measured once the same way, and with the last green
run of `main`. The table is in the run summary and in the `bench-results`
artifact. A metric that got worse than on `main` by more than its
threshold is marked ⚠️ and raises a warning in the run.

    make bench                      # all three profiles, build/bench/report.md
    PROFILES=486 make bench         # one profile
    BENCH_PREV=old/results.json BENCH_STRICT=1 make bench   # fail on a regression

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
- **Windows 98**: Windows 98 QuickInstall v1.1.0 micro + DirectX 8.1 on an
  IDE disk, `W32PROBE.EXE` in the StartUp folder (see below). Windows is
  only run and measured from the outside ([CLEANROOM.md](CLEANROOM.md));
  not a single Microsoft file is in the repository or in CI, only the
  numbers in [`bench/win98.json`](bench/win98.json).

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
within `BENCH_TIMEOUT` (360 s), some numbers are missing; both go into the
list of regressions. CI does not turn red because of it (only with
`BENCH_STRICT=1`): the measurement highlights, it does not block.

Regression thresholds against the previous run (both must be exceeded):
time +5 % and a small absolute step, memory +2 % and 64 KB, DLL and kernel
sizes +2 % and 4 KB, idle CPU +1 percentage point (`tools/bench/bench.py`,
`METRICS`).

## Results

Main 91652e2 (threads) with the speed-ups from the "speed up program
start and windows" work, local QEMU 8.2.2 (CI uses 11.1; under `-icount`
the instruction count does not depend on the QEMU version). ✅ better than
Windows 98, ❌ worse.

#### 486-20m (20 MB, 31 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 8,506 ms | 2,419 ms | ✅ -72 % |
| Memory used at the desktop | 18,168 KB | 2,712 KB | ✅ -85 % |
| Memory free at the desktop | 2,312 KB | 17,768 KB | ✅ ×7.7 |
| CPU taken by the idle system | 1.9 % | 0.9 % | ✅ -1.0 pp |
| Start and exit of a Win32 program | 23.6 ms | 9.8 ms | ✅ -58 % |
| Start of a program that opens a window | 33.6 ms | 25.2 ms | ✅ -25 % |
| Start of FM.EXE until its window answers | 31.9 ms | 37.5 ms | ❌ +18 % |
| Create, paint and close a window | 4.89 ms | 15.55 ms | ❌ ×3.2 |
| PostMessage + GetMessage round trip | 97.5 µs | 34.7 µs | ✅ -64 % |
| SendMessage to the shell (another process) | 322.0 µs | 279.0 µs | ✅ -13 % |
| System Win32 DLLs in memory | 3,860 KB | 764 KB | ✅ -80 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 147 KB | ✅ -84 % |

#### pentium-32m (32 MB, 125 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 4,121 ms | 2,103 ms | ✅ -49 % |
| Memory used at the desktop | 18,420 KB | 2,724 KB | ✅ -85 % |
| Memory free at the desktop | 14,348 KB | 30,044 KB | ✅ ×2.1 |
| CPU taken by the idle system | 0.4 % | 0.6 % | ❌ +0.2 pp |
| Start and exit of a Win32 program | 6.0 ms | 2.5 ms | ✅ -59 % |
| Start of a program that opens a window | 8.4 ms | 6.3 ms | ✅ -25 % |
| Start of FM.EXE until its window answers | 7.9 ms | 9.4 ms | ❌ +18 % |
| Create, paint and close a window | 1.03 ms | 3.88 ms | ❌ ×3.8 |
| PostMessage + GetMessage round trip | 22.9 µs | 8.6 µs | ✅ -62 % |
| SendMessage to the shell (another process) | 79.4 µs | 69.7 µs | ✅ -12 % |
| System Win32 DLLs in memory | 3,860 KB | 764 KB | ✅ -80 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 147 KB | ✅ -84 % |

#### pentium3-64m (64 MB, 500 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 3,000 ms | 1,996 ms | ✅ -33 % |
| Memory used at the desktop | 19,116 KB | 2,756 KB | ✅ -86 % |
| Memory free at the desktop | 46,420 KB | 62,780 KB | ✅ +35 % |
| CPU taken by the idle system | 0.3 % | 0.6 % | ❌ +0.3 pp |
| Start and exit of a Win32 program | 1.5 ms | 0.6 ms | ✅ -59 % |
| Start of a program that opens a window | 2.1 ms | 1.6 ms | ✅ -25 % |
| Start of FM.EXE until its window answers | 2.3 ms | 2.3 ms | ❌ +2 % |
| Create, paint and close a window | 0.26 ms | 0.97 ms | ❌ ×3.7 |
| PostMessage + GetMessage round trip | 5.2 µs | 2.1 µs | ✅ -60 % |
| SendMessage to the shell (another process) | 22.5 µs | 17.4 µs | ✅ -23 % |
| System Win32 DLLs in memory | 3,860 KB | 764 KB | ✅ -80 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 147 KB | ✅ -84 % |

win98rw reaches the desktop in a third to two thirds of the time Windows
98 needs and uses six to seven times less physical memory. Programs start
2.4 times faster, PostMessage and SendMessage are faster too, and the idle
system takes 0.6–0.9 % of the CPU from a busy program (Windows 98:
0.3–1.9 %).

What it was and what helped (Pentium MMX):

| Metric | before | after | what was done |
|---|---:|---:|---|
| Start and exit of a program | 68.7 ms | 2.5 ms | 95 % of the time the kernel zeroed ~3 MB per process byte by byte (the whole stack reserve and heap at once); now DPMI pages are allocated on first touch, memset/memcpy work 4 bytes at a time |
| Memory used | 10,000 KB | 2,724 KB | the same: untouched stack and heap reserve takes no memory |
| Idle system CPU | 14.9 % | 0.6 % | a thread waiting in GetMessage sleeps in the kernel (318h/319h): a message, a timer or an interrupt wakes it, not every `Sleep(0)` of another program; switching address spaces touches only the page directory entries in use |
| SendMessage to another process | 193 µs | 70 µs | the same, plus the sender waits for the reply without spinning |
| Create, paint and close a window | 7.91 ms | 3.88 ms | fills 4 bytes at a time, text and straight lines without per-pixel clip checks, one repaint under the closed window instead of two |

Drawing is what remains slower than Windows 98: creating a window (3.7
times) and starting FM.EXE (18 %). The Cirrus driver in Windows 98 fills
and copies rectangles with the hardware blitter (which costs the CPU
nothing in QEMU), while our GDI32 draws with the CPU. The next step is the
Cirrus blitter for solid fills and screen copies (the Libretto 20CT's
CL-GD7548 has one too).

At the desktop Windows 98 has 6 processes (KERNEL32, MSGSRV32, MPREXE,
EXPLORER, SYSTRAY and the probe) and 22 different DLLs, 3,860 KB of
images; win98rw has the shell and the probe with KERNEL32, USER32 and
GDI32.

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

## How to measure Windows 98 again

Only needed if the probe or the measuring method changes. On your own
machine with Linux and QEMU (never in CI):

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
