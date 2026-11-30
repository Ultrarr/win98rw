# Speed and memory against Windows 98

Every CI run boots win98rw to its desktop in QEMU, measures it with
[`W32PROBE /B`](../tools/w32probe/w32probe.c) and compares the numbers with
the reference Windows 98, measured once the same way, and with the last
green run on `main`. The table is in the run's summary (and the
`bench-results` artifact); a metric that got worse than on `main` beyond
its threshold is marked ⚠️ and gets a warning annotation.

    make bench                      # all three profiles, build/bench/report.md
    PROFILES=486 make bench         # one profile
    BENCH_PREV=old/results.json BENCH_STRICT=1 make bench   # fail on a regression

## Method

- **Deterministic clock.** QEMU runs with `-icount shift=N,sleep=off`:
  every guest instruction takes exactly 2^N ns of virtual time and idle
  time (HLT) is skipped. The guest's TSC counts virtual nanoseconds since
  power-on, so the numbers do not depend on how fast or busy the host is:
  the same commit gives the same numbers on a laptop and on a CI runner.
  They measure instructions executed and time spent waiting for timers and
  devices, which is what an OS controls; caches, pipelines and the speed
  of real disks are not modelled. Real hardware is measured separately
  (docs/HARDWARE.md).
- **Profiles** (as in the boot tests): a 486 with 20 MB at 2^5 ns per
  instruction (about 31 MIPS, Libretto 20CT), a Pentium MMX with 32 MB at
  2^3 ns (125 MIPS, Libretto 70CT), a Pentium III with 64 MB at 2^1 ns
  (500 MIPS, VAIO Z505). The 486 gets a TSC (`486,tsc=on`) so the probe
  can read the clock; both systems run on exactly the same machine:
  Cirrus VGA, no network, RTC set to 2026-01-15 12:00.
- **win98rw**: `build/bench.img`, a floppy that boots FreeDOS, `W98RW`
  (without `/T`) and `W32RUN SHELL`; the shell's `[Startup]` runs
  `W32PROBE.EXE /B /D`.
- **Media.** win98rw boots from a floppy, Windows 98 from an IDE disk:
  under QEMU, BIOS disk calls for an IDE disk do not work from VM 1 yet
  (a program on C: cannot be loaded once the kernel runs). Program start
  times are not distorted by this: on both systems they scale exactly with
  the CPU speed (4 times longer at a quarter of the MIPS), so they are
  instructions, not waiting for the disk. The boot time includes reading
  DOS, the kernel and the shell from the floppy.
- **Windows 98**: Windows 98 QuickInstall v1.1.0 micro + DirectX 8.1 on an
  IDE disk, `W32PROBE.EXE` in the StartUp folder (see below). Windows is
  only run and measured from outside (docs/CLEANROOM.md); no Microsoft
  file is stored in this repository or in CI, only the numbers in
  [`bench/win98.json`](bench/win98.json).

## Metrics

All are "lower is better" except free memory.

| Metric | How |
|---|---|
| Boot to desktop | TSC when the probe starts from the shell's StartUp: power on, BIOS, DOS, kernel, shell |
| Memory used at the desktop | machine RAM minus `GlobalMemoryStatus` available physical memory, after 10 s of rest |
| CPU used by the system when idle | the probe spins a loop of known length for 2 s, calling `Sleep(0)` after every 131 072 instructions as an ordinary program would; the part of the instructions the virtual CPU could run in that time that the probe did not get went to the system (interrupts, scheduler, other processes) |
| Start and end a Win32 program | `CreateProcess("W32PROBE /C")` until the process has ended (best of 3) |
| Start a program that opens a window | the same with `/W`: registers a class, opens, paints and destroys a window |
| Start FM.EXE until its window answers | `CreateProcess("FM.EXE")` until `FindWindow("FMMain")` finds it and it answers `SendMessage(WM_NULL)` |
| Create, paint and destroy a window | in the probe's own process, average of 5 |
| PostMessage + GetMessage round trip | in one thread, average of 1000 |
| SendMessage to the shell | `SendMessage(WM_NULL)` to `Shell_TrayWnd` (Explorer or SHELL.EXE), another process, average of 200 |
| Win32 system DLLs in memory | Windows 98: sum of the image sizes of the DLLs loaded at the desktop (Toolhelp); win98rw: the DLLs SHELL.EXE and W32PROBE.EXE import, by `SizeOfImage` |
| Kernel image | Windows 98: size of VMM32.VXD; win98rw: W98RW.SYS |

Regression thresholds against the previous run (both must be exceeded):
times +5 % and a small absolute step, memory +2 % and 64 KB, DLL and
kernel sizes +2 % and 4 KB, idle CPU +1 percentage point
(`tools/bench/bench.py`, `METRICS`).

## Results

Commit 84aa38f plus this change, QEMU 8.2.2 (the CI uses 11.1; under
`-icount` the instruction counts do not depend on the QEMU version).
✅ better than Windows 98, ❌ worse.

#### 486-20m (20 MB, 31 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power on to StartUp) | 8 506 ms | 3 088 ms | ✅ -64 % |
| Memory used at the desktop | 18 168 KB | 9 988 KB | ✅ -45 % |
| Free memory at the desktop | 2 312 KB | 10 492 KB | ✅ ×4.5 |
| CPU used by the system when idle | 1.9 % | 15.0 % | ❌ +13.1 pt |
| Start and end a Win32 program | 23.6 ms | 276.1 ms | ❌ ×11.7 |
| Start a program that opens a window | 33.6 ms | 309.2 ms | ❌ ×9.2 |
| Start FM.EXE until its window answers | 31.9 ms | 304.8 ms | ❌ ×9.6 |
| Create, paint and destroy a window | 4.89 ms | 31.66 ms | ❌ ×6.5 |
| PostMessage + GetMessage round trip | 97.5 us | 20.6 us | ✅ -79 % |
| SendMessage to the shell (other process) | 322.0 us | 773.8 us | ❌ ×2.4 |
| Win32 system DLLs in memory | 3 860 KB | 648 KB | ✅ -83 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 143 KB | ✅ -84 % |

#### pentium-32m (32 MB, 125 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power on to StartUp) | 4 121 ms | 2 270 ms | ✅ -45 % |
| Memory used at the desktop | 18 420 KB | 10 000 KB | ✅ -46 % |
| Free memory at the desktop | 14 348 KB | 22 768 KB | ✅ +59 % |
| CPU used by the system when idle | 0.4 % | 14.9 % | ❌ +14.5 pt |
| Start and end a Win32 program | 6.0 ms | 68.7 ms | ❌ ×11.5 |
| Start a program that opens a window | 8.4 ms | 77.3 ms | ❌ ×9.2 |
| Start FM.EXE until its window answers | 7.9 ms | 76.2 ms | ❌ ×9.6 |
| Create, paint and destroy a window | 1.03 ms | 7.91 ms | ❌ ×7.7 |
| PostMessage + GetMessage round trip | 22.9 us | 5.1 us | ✅ -78 % |
| SendMessage to the shell (other process) | 79.4 us | 193.1 us | ❌ ×2.4 |
| Win32 system DLLs in memory | 3 860 KB | 648 KB | ✅ -83 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 143 KB | ✅ -84 % |

#### pentium3-64m (64 MB, 500 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power on to StartUp) | 3 000 ms | 2 038 ms | ✅ -32 % |
| Memory used at the desktop | 19 116 KB | 10 032 KB | ✅ -48 % |
| Free memory at the desktop | 46 420 KB | 55 504 KB | ✅ +20 % |
| CPU used by the system when idle | 0.3 % | 14.9 % | ❌ +14.5 pt |
| Start and end a Win32 program | 1.5 ms | 17.2 ms | ❌ ×11.6 |
| Start a program that opens a window | 2.1 ms | 19.3 ms | ❌ ×9.2 |
| Start FM.EXE until its window answers | 2.3 ms | 19.0 ms | ❌ ×8.3 |
| Create, paint and destroy a window | 0.26 ms | 1.98 ms | ❌ ×7.6 |
| PostMessage + GetMessage round trip | 5.2 us | 1.2 us | ✅ -77 % |
| SendMessage to the shell (other process) | 22.5 us | 48.2 us | ❌ ×2.1 |
| Win32 system DLLs in memory | 3 860 KB | 648 KB | ✅ -83 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 143 KB | ✅ -84 % |

win98rw has the desktop up in a third to two thirds of the time, with half
the memory and a sixth of the code. What is slower: starting a program
(about 10 times), opening a window (6 to 8 times) and SendMessage to
another process (2.4 times), and the system takes 15 % of the CPU from a
busy program that yields with `Sleep(0)`, against under 2 % on Windows 98;
the share is the same at every CPU speed, so it is work done per yield
(the task switch), not per timer tick. These are the next things to make
fast; the CI table shows each change.

At the desktop Windows 98 runs 6 processes (KERNEL32, MSGSRV32, MPREXE,
EXPLORER, SYSTRAY and the probe) with 22 different DLLs, 3 860 KB of
images; win98rw runs the shell and the probe with KERNEL32, USER32 and
GDI32.

## Measuring Windows 98 again

Only needed when the probe or the method changes. On a local Linux
machine with QEMU (never in CI):

1. Boot `win98qi_v1.1.0_micro_directx81.iso` with a raw 2 GB IDE disk
   that has one active FAT32 partition, install with the defaults, let
   the first boot finish (Date/Time: OK), shut down from the Start menu.
2. With mtools on the partition (`DISK.img@@32256`): copy `W32PROBE.EXE`
   to `C:\WINDOWS\START MENU\PROGRAMS\STARTUP\`, `FM.EXE` and `FM.INI` to
   `C:\BENCH\`, create `C:\PROBE.BEN` and `C:\PROBE.DBG` (any content),
   and add `BootDelay=0` under `[Options]` in `C:\MSDOS.SYS` (otherwise
   Windows waits 2 s for F8, which win98rw does not).
3. `scripts/bench-win98.sh DISK.img VMM32_KB`, then copy
   `build/bench-win98/results.json` to `docs/bench/win98.json`.
