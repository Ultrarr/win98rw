# Speed and memory against Windows 98

Every full CI run ([STRUCTURE.md](STRUCTURE.md#ci): by hand, on a
release tag and after every 10 merges into `main`) boots win98rw to the
desktop in QEMU, measures it with the
[`W32PROBE /B`](../tools/w32probe/w32probe.c) probe and compares it with a
reference Windows 98, measured once the same way, and with the last full
run of `main`. The quick check of a PR does not measure. The table is in the run summary and in the `bench-results`
artifact. What needs a look comes first in the summary: every metric
behind Windows 98 (❌) is listed in a red box and raises an error
annotation ("Behind Windows 98"), and a metric that got worse than on
`main` by more than its threshold is marked ⚠️, listed in a yellow box and
raises a warning. Both show on the run's page and in a pull request's
checks; the run stays green (`BENCH_STRICT=1` fails it on a regression). It fails when a
program crashes on the way: the shell once did, and only its window row told.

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
  host: the same commit gives the same numbers on a laptop and in CI
  (but for the boot row on a busy host, see [Results](#results)). What
  is measured is the number of instructions executed and the waiting for
  timers and devices, which is what the OS controls. Caches, pipelines and
  the speed of real disks are not modelled; real hardware is measured
  separately ([HARDWARE.md](HARDWARE.md)).
- **Not for repeated starts of a game.** With `sleep=off` the time the host
  takes to read its disk image can be any length for an idle guest. On a
  busy host NFS II SE then sometimes stops before its first video: it
  switches its 100 Hz timer off for good if the first tick takes more than
  100 ms. Leave `sleep=off` out to test whether a program starts:
  [16 starts from a slow disk](#nfs-ii-se-started-from-a-slow-disk) had no such stop.
- **Guest clock before 22 December 2026.** With `timeBeginPeriod(1)` and a
  waiting program our `timeGetTime` lost timer periods: 3 to 15 % under
  `-icount`, about 40 % without it
  ([sound.md](testing/sound.md#hd-audio-clock-and-capture-speed)). Older
  times and frame rates that a program took by that clock can be off by as
  much; those taken by the time stamp counter are not affected.
- **Profiles** are the same as in the boot tests: 486 with 20 MB, 2^5 ns
  per instruction (about 31 MIPS, Libretto 20CT); Pentium MMX with 32 MB,
  2^3 ns (125 MIPS, Libretto 70CT); Pentium III with 64 MB, 2^1 ns
  (500 MIPS, VAIO Z505). The 486 has the TSC turned on (`486,tsc=on`) so
  that the probe can read the clock. Both systems run on the same machine:
  Cirrus VGA, no network, RTC clock starting at 2026-01-15 12:00.
  `-rtc clock=vm` does not work: Windows 98 hangs while booting with it.
- **win98rw**: `build/bench.img`, an IDE disk (C:): FreeDOS, then
  `W98RW` (without `/T`) and `W32RUN SHELL`; the shell's `[Startup]`
  starts `W32PROBE.EXE /B /D`.
- **Media.** Both systems boot and run from an IDE disk with everything
  on it. Time here is instructions, not waiting for the disk.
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

Windows 98 measured on 2026-12-01 and 2026-12-02 in a local QEMU 8.2.2,
win98rw on 2026-12-15 by the full CI run of `main` after #393 (QEMU
11.1; under `-icount` the instruction count does not depend on the QEMU
version), each build on its own CPU's profile, with the same probe and
the same FM.EXE; the four window and message rows (two starts of a
program with a window, creating a window, the message round trip) after
the fix of the window speed (2026-12-15, local QEMU 8.2.2). A newer set is the
[reference of 24 December](#saved-reference-of-24-december-2026), and the numbers of the current code are in the summary of
every full CI run. ✅ better than Windows 98, ❌ worse.

#### 486-20m (20 MB, 31 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 8,935 ms | 2,788 ms | ✅ -69 % |
| Memory used at the desktop | 18,180 KB | 4,844 KB | ✅ -73 % |
| Memory free at the desktop | 2,300 KB | 15,636 KB | ✅ ×6.8 |
| CPU taken by the idle system | 0.8 % | 0.4 % | ✅ -0.4 pp |
| Start and exit of a Win32 program | 23.7 ms | 5.1 ms | ✅ -79 % |
| Start of a program that opens a window | 32.6 ms | 11.6 ms | ✅ -64 % |
| Start of FM.EXE until it is ready for input | 55.2 ms | 50.6 ms | ✅ -8 % |
| Create, paint and close a window | 5.90 ms | 3.41 ms | ✅ -42 % |
| PostMessage + GetMessage round trip | 88.0 µs | 41.5 µs | ✅ -53 % |
| SendMessage to the shell (another process) | 322.1 µs | 87.1 µs | ✅ -73 % |
| System Win32 DLLs in memory | 3,860 KB | 904 KB | ✅ -77 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 562 KB | ✅ -38 % |

#### pentium-32m (32 MB, 125 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 4,261 ms | 2,206 ms | ✅ -48 % |
| Memory used at the desktop | 18,424 KB | 5,224 KB | ✅ -72 % |
| Memory free at the desktop | 14,344 KB | 27,544 KB | ✅ +92 % |
| CPU taken by the idle system | 0.4 % | 0.2 % | ✅ -0.1 pp |
| Start and exit of a Win32 program | 6.0 ms | 1.3 ms | ✅ -79 % |
| Start of a program that opens a window | 8.5 ms | 2.9 ms | ✅ -65 % |
| Start of FM.EXE until it is ready for input | 14.9 ms | 12.8 ms | ✅ -14 % |
| Create, paint and close a window | 1.03 ms | 0.86 ms | ✅ -16 % |
| PostMessage + GetMessage round trip | 23.0 µs | 10.2 µs | ✅ -56 % |
| SendMessage to the shell (another process) | 79.2 µs | 21.7 µs | ✅ -73 % |
| System Win32 DLLs in memory | 3,860 KB | 896 KB | ✅ -77 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 540 KB | ✅ -40 % |

#### pentium3-64m (64 MB, 500 MIPS)

| Metric | Windows 98 | win98rw | vs Windows 98 |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 3,007 ms | 2,023 ms | ✅ -33 % |
| Memory used at the desktop | 19,120 KB | 5,392 KB | ✅ -72 % |
| Memory free at the desktop | 46,416 KB | 60,144 KB | ✅ +30 % |
| CPU taken by the idle system | 0.3 % | 0.1 % | ✅ -0.2 pp |
| Start and exit of a Win32 program | 1.5 ms | 0.3 ms | ✅ -80 % |
| Start of a program that opens a window | 2.1 ms | 0.7 ms | ✅ -66 % |
| Start of FM.EXE until it is ready for input | 3.7 ms | 3.0 ms | ✅ -18 % |
| Create, paint and close a window | 0.26 ms | 0.21 ms | ✅ -19 % |
| PostMessage + GetMessage round trip | 5.2 µs | 2.5 µs | ✅ -52 % |
| SendMessage to the shell (another process) | 22.5 µs | 5.3 µs | ✅ -76 % |
| System Win32 DLLs in memory | 3,860 KB | 896 KB | ✅ -77 % |
| Kernel image (VMM32.VXD / W98RW.SYS) | 906 KB | 553 KB | ✅ -39 % |

win98rw reaches the desktop in a third to two thirds of the time
Windows 98 needs and uses about a quarter of the physical memory. A
small program starts and ends 5 times faster, a message to another
process takes less than a third of the time, and the idle system takes
half the CPU Windows 98 takes.

Every row is ahead of Windows 98. The three window rows fell
behind when the windows got their icons (#195) and their erase at the
moment they are shown (#203), and came back ahead with #248 (blits a row
at a time, icons drawn in one pass, colour tables for DIBs, one frame
and erase when a window is activated). #262 put creating, painting and
closing a window behind again on the Pentium MMX and Pentium III
profiles (0.96 to 1.43 ms on the Pentium MMX, measured commit by
commit): a window shown by its own thread drew its whole frame twice,
once for WM_NCACTIVATE and once more for the WM_NCPAINT that follows
before SetWindowPos returns, and every GetMessage and PeekMessage read
the clock for GetQueueStatus' "new timer" bit (the message round trip
went from 9.0 to 15.5 µs). Now WM_NCACTIVATE leaves the caption to that
WM_NCPAINT, the clock is read only for a thread that has timers, and
DestroyWindow looks only at the DDE conversation slots that were ever
used. On the Pentium MMX profile, from
the CI runs of `main`:

| Metric | Windows 98 | before #195 | after #195 (icons) | after #203 (erase when shown) | after #213 | after #248 | after #393 | window fix |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Create, paint and close a window | 1.03 ms | 0.84 ms | 1.99 ms | 3.67 ms | 3.69 ms | 0.96 ms | 1.39 ms | 0.86 ms |
| Start of a program that opens a window | 8.5 ms | 2.6 ms | 10.4 ms | 12.1 ms | 10.3 ms | 2.7 ms | 3.5 ms | 2.9 ms |
| Start of FM.EXE until it is ready for input | 14.9 ms | 11.9 ms | 20.4 ms | 22.2 ms | 20.5 ms | 13.1 ms | 13.1 ms | 12.8 ms |

The kernel's log file (`C:\W98RW.LOG`, [Kernel log](testing/boot.md#the-kernel-log))
costs 8 KB of the memory used at the desktop and a 256 KiB write while
the kernel starts, which is within the boot row's spread (486: 3.0 s
without the file, 3.1 s with it, in the same local runs).

The boot row depends on the host since the disk works by interrupt
(#170): QEMU does its disk I/O beside the virtual clock, and on a busy
CI runner the 486 boot came out between 2.9 and 9.8 s on commits that
did not touch it (most runs: 2.9 to 3.2 s). The other rows are
instruction counts and do not move.

### Saved reference of 23 December 2026

The state before the next round of optimisation: `main` at 035bd68 (#615),
measured by a full CI run with QEMU 11.1.0, each build on its own CPU's
profile. The unrounded numbers are in
[`base-20261223-486.json`](bench/base-20261223-486.json),
[`base-20261223-pmmx.json`](bench/base-20261223-pmmx.json) and
[`base-20261223-p2.json`](bench/base-20261223-p2.json). Keep these files
as they are: the "previous" column of a full CI run moves with every run,
these do not.

| Metric | 486-20m | pentium-32m | pentium3-64m |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 2,807 ms | 2,196 ms | 2,025 ms |
| Memory used at the desktop | 5,196 KB | 5,568 KB | 6,068 KB |
| Memory free at the desktop | 15,284 KB | 27,200 KB | 59,468 KB |
| CPU taken by the idle system | 0.5 % | 0.3 % | 0.2 % |
| Start and exit of a Win32 program | 5.7 ms | 1.4 ms | 0.3 ms |
| Start of a program that opens a window | 10.8 ms | 2.7 ms | 0.7 ms |
| Start of FM.EXE until it is ready for input | 49.0 ms | 12.4 ms | 2.9 ms |
| Create, paint and close a window | 3.42 ms | 0.88 ms | 0.22 ms |
| PostMessage + GetMessage round trip | 44.2 µs | 11.1 µs | 2.6 µs |
| SendMessage to the shell (another process) | 95.0 µs | 24.1 µs | 5.9 µs |
| Open and close a file by name | 326 µs | 80 µs | 20 µs |
| List a folder of 32 files (FindFirstFile/FindNextFile) | 2,818 µs | 705 µs | 172 µs |
| Create, write 1 KB, close and delete a file | 897 µs | 224 µs | 55 µs |
| Write 256 KB to a new file | 11.4 ms | 3.0 ms | 0.7 ms |
| Read 256 KB from a file | 7.5 ms | 2.0 ms | 0.5 ms |
| System Win32 DLLs in memory | 1,224 KB | 1,208 KB | 1,208 KB |
| Kernel image (VMM32.VXD / W98RW.SYS) | 675 KB | 648 KB | 664 KB |

Every row but one is ahead of Windows 98: writing 256 KB to a new file
([ahead again since #624](#writing-256-kb-ahead-again)) is
7 % behind on the 486 and 13 % on the Pentium MMX (there are no Windows 98
file numbers for the Pentium III). A second full run of the same code
gave the same 486 and Pentium III numbers to the displayed digit, except
boot (2,761 against 2,807 ms on the 486, 2,021 against 2,025 ms on the
Pentium III), opening a file (325 against 326 µs) and the start of FM.EXE
(48.9 against 49.0 ms), both on the 486. Its Pentium MMX job stopped in
the boot tests before the measurement, so those numbers are from one run.

To compare a later build with it (or with the newer [reference of 24 December](#saved-reference-of-24-december-2026)):

    make CPU=pmmx bench BENCH_PREV=docs/bench/base-20261223-pmmx.json

The compiler changes the numbers, so a local build with other compiler
versions is not comparable: build with the
[pinned toolchain container](../README.md#building-and-testing), or take the numbers of a full CI run. Its
"Benchmark report" step prints `results.json` unrounded in the job log.

### Saved reference of 24 December 2026

One day and about 95 pull requests later, compared with the reference of
23 December by the same full CI run (51520619896, QEMU 11.1.0,
`main` with the fixes of [#713](https://github.com/Ultrarr/win98rw/pull/713));
in brackets the change since the 23rd. Unrounded:
[`base-20261224-486.json`](bench/base-20261224-486.json),
[`base-20261224-pmmx.json`](bench/base-20261224-pmmx.json) and
[`base-20261224-p2.json`](bench/base-20261224-p2.json). The later
reference is [below](#saved-reference-of-25-december-2026).

| Metric | 486-20m | pentium-32m | pentium3-64m |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 4,745 ms (+69 %) | 2,247 ms (+2 %) | 2,030 ms (+0 %) |
| Memory used at the desktop | 5,560 KB (+7 %) | 5,936 KB (+7 %) | 6,700 KB (+10 %) |
| Memory free at the desktop | 14,920 KB (-2 %) | 26,832 KB (-1 %) | 58,836 KB (-1 %) |
| CPU taken by the idle system | 0.62 % (+0.13 pp) | 0.35 % (+0.08 pp) | 0.21 % (+0.03 pp) |
| Start and exit of a Win32 program | 5.99 ms (+5 %) | 1.51 ms (+5 %) | 0.37 ms (+7 %) |
| Start of a program that opens a window | 11.29 ms (+5 %) | 2.86 ms (+4 %) | 0.70 ms (+5 %) |
| Start of FM.EXE until it is ready for input | 48.3 ms (-1 %) | 12.5 ms (+1 %) | 2.9 ms (-1 %) |
| Create, paint and close a window | 3.28 ms (-4 %) | 0.83 ms (-6 %) | 0.21 ms (-5 %) |
| PostMessage + GetMessage round trip | 46.6 µs (+5 %) | 11.6 µs (+5 %) | 2.8 µs (+8 %) |
| SendMessage to the shell (another process) | 96.7 µs (+2 %) | 24.4 µs (+1 %) | 6.0 µs (+2 %) |
| Open and close a file by name | 333 µs (+2 %) | 82 µs (+2 %) | 20 µs (+3 %) |
| List a folder of 32 files (FindFirstFile/FindNextFile) | 2,823 µs (+0 %) | 706 µs (+0 %) | 172 µs (+0 %) |
| Create, write 1 KB, close and delete a file | 917 µs (+2 %) | 230 µs (+3 %) | 56 µs (+3 %) |
| Write 256 KB to a new file | 9.4 ms (-18 %) | 2.4 ms (-20 %) | 0.6 ms (-19 %) |
| Read 256 KB from a file | 7.7 ms (+2 %) | 2.0 ms (+2 %) | 0.5 ms (+2 %) |
| System Win32 DLLs in memory | 1,616 KB (+32 %) | 1,596 KB (+32 %) | 1,592 KB (+32 %) |
| Kernel image (VMM32.VXD / W98RW.SYS) | 773 KB (+15 %) | 742 KB (+15 %) | 760 KB (+14 %) |

Every row is ahead of Windows 98. Two rows are coarser than they look: the
486 boot row of this run is the host's (see below), and one round of the
idle probe is 0.05 percentage points on the Pentium MMX (its
row was 0.29 % in the run before, with the same idle code).

What had become slower was found by
measuring the commits in between, then with
[`qprof.sh`](../scripts/qprof.sh):

| What | Since | Cause | Now |
|---|---|---|---|
| Idle system, Pentium III 0.19 to 0.35 %, behind Windows 98's 0.31 % | #646, #647 | SHELL writes the registry when it starts. ADVAPI32's save hook then stayed in KERNEL32's waits, so every `Sleep(0)` of every program called it. | The hook leaves when no change waits to be written. |
| Writing 256 KB, Pentium MMX 2.5 to 2.6 ms | #667 | More lookups for the second copy of the FAT in every 4 KB call. | A file that grows links its new clusters with one look at the FAT's sector per copy. |
| Listing a folder, 5 % | #630 | `lstrcmpA`'s word sort compared the long name with the short one, once per file. | Byte by byte. |
| Boot, 486, 0.15 of 0.34 s | #618 | All of C0000h to EFFFFh was read again for each of its free pages. | It is read once. |

What stays, as the price of what the changes are for (program starts and
memory were won back [a day later](#saved-reference-of-25-december-2026)):

- starting a program takes 5 to 7 % longer: its file is looked at before
  anything is held, so that the others run while a slow disk brings it
  (#676), and a DLL named by its path is told from another of the same
  name (#634). It is still 4 times as fast as on Windows 98;
- a posted message takes 5 % longer: DispatchMessage notes which pages a
  message needs (#687) and other small additions;
- memory in use is 6 to 10 % more. No single change stands out: the kernel
  image has grown by about 90 KB, GDI32's, USER32's and KERNEL32's pages in
  use by about 190 KB, and the disk cache holds more of the larger files;
- the rest of the boot time on the 486 (about 0.17 s) came in small steps
  with the larger files.

#702 (equal shares of the processor) changed no row by more than 2 % on the
Pentium MMX and Pentium III; SendMessage to another process takes 3 % longer on the 486.

**The boot row needs its own measurement.** With `sleep=off` a guest that
waits for the disk skips ahead while the host still reads the image. On a
busy host the same 486 build then boots in 2.8 to 7 s, or 17 to 22 s at
worst, on 23 December's code as on today's. Without `sleep=off`
(`-icount shift=5`) nine boots of one build stayed within 5 % alone and
with six at once, and only so the real difference showed: 2.84 s on
23 December, 3.18 s before the fix, 3.01 s after it (local builds, QEMU 8.2.2).

### Saved reference of 25 December 2026

A hundred pull requests after the reference of the 24th, a program's start
on the 486 had become slower again and more memory was in use. This is what
came back ([#827](https://github.com/Ultrarr/win98rw/pull/827)). Unrounded:
[`base-20261225-486.json`](bench/base-20261225-486.json),
[`base-20261225-pmmx.json`](bench/base-20261225-pmmx.json) and
[`base-20261225-p2.json`](bench/base-20261225-p2.json). There is a
[newer one](#against-the-reference-27-december-2026). "Before" is `main` at `194c1f8` (full CI run 51783007515),
"now" the same with the change (run 51789720006), both on QEMU 11.1.0 with the
pinned tools.

| Metric, before → now | 486-20m | pentium-32m | pentium3-64m |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 2,943 → 2,874 ms (-2 %) | 2,286 → 2,240 ms (-2 %) | 2,040 → 2,029 ms (-1 %) |
| Memory used at the desktop | 5,628 → 5,036 KB (-11 %) | 5,972 → 5,416 KB (-9 %) | 6,824 → 5,712 KB (-16 %) |
| CPU taken by the idle system | 0.53 → 0.56 % (+0.02 pp) | 0.28 → 0.33 % (+0.05 pp) | 0.20 → 0.28 % (+0.08 pp) |
| Start and exit of a Win32 program | 6.23 → 5.20 ms (-17 %) | 1.57 → 1.33 ms (-15 %) | 0.39 → 0.33 ms (-15 %) |
| Start of a program that opens a window | 11.42 → 9.37 ms (-18 %) | 2.90 → 2.65 ms (-9 %) | 0.71 → 0.65 ms (-8 %) |
| Start of FM.EXE until it is ready for input | 49.4 → 47.8 ms (-3 %) | 12.4 → 12.0 ms (-3 %) | 3.0 → 3.0 ms (-3 %) |
| Create, paint and close a window | 3.15 → 3.13 ms (-1 %) | 0.79 → 0.80 ms (+1 %) | 0.20 → 0.20 ms (+0 %) |
| PostMessage + GetMessage round trip | 32.5 → 32.2 µs (-1 %) | 7.9 → 7.9 µs (+0 %) | 1.9 → 1.9 µs (+0 %) |
| SendMessage to the shell (another process) | 85.4 → 85.6 µs (+0 %) | 21.5 → 21.5 µs (+0 %) | 5.3 → 5.3 µs (+0 %) |
| Open and close a file by name | 353 → 344 µs (-3 %) | 87 → 87 µs (+0 %) | 22 → 22 µs (+0 %) |
| List a folder of 32 files (FindFirstFile/FindNextFile) | 3,056 → 2,873 µs (-6 %) | 767 → 713 µs (-7 %) | 188 → 174 µs (-8 %) |
| Create, write 1 KB, close and delete a file | 919 → 903 µs (-2 %) | 231 → 232 µs (+0 %) | 56 → 57 µs (+0 %) |
| Write 256 KB to a new file | 9.90 → 9.87 ms (+0 %) | 2.56 → 2.54 ms (-1 %) | 0.62 → 0.62 ms (-1 %) |
| Read 256 KB from a file | 8.03 → 8.02 ms (+0 %) | 2.09 → 2.10 ms (+0 %) | 0.51 → 0.52 ms (+0 %) |
| System Win32 DLLs in memory | 1,716 → 1,676 KB (-2 %) | 1,692 → 1,652 KB (-2 %) | 1,684 → 1,648 KB (-2 %) |
| Kernel image | 809 → 773 KB (-4 %) | 773 → 741 KB (-4 %) | 796 → 757 KB (-5 %) |

Where it came from (`qprof.sh`, and a list of who holds each page of memory):

- **Page tables.** A program's start commits, maps to its file and unmaps
  some thousand pages, most of them never touched. The kernel looked up the
  page table for each one; now it does so once per table. A frame that a page
  of a file fills is not zeroed before.
- **Exports.** A start looks up several hundred names. KERNEL32 compares
  their first four characters as one number.
- **Memory taken for later.** VDMAD's 128 KiB DMA buffer was taken at
  boot; now with the first VxD that virtualizes a DMA channel or asks for the
  version, or the first call of the Virtual DMA Services, so not at all without such a
  driver. VM control blocks, searches with long names, VCPI's
  page map and VxD images take memory when they are first needed, and so do
  GDI32's notes about bitmaps in video memory (46 KiB that every start touched).
- **The kernel's size.** Files that run when the machine, a driver or a DOS program
  starts were compiled with `-Os`:
  32 KiB (now all but `KERNEL_HOT` in [`mk/kernel.mk`](../mk/kernel.mk) are). The kernel's code is never paged out.
- **Dates.** The times of a listed file are converted without the general
  divisions.

The idle row moves by itself: whether the kernel's periodic work falls into the
probe's 2 s decides it. Two local pairs of the Pentium III build gave 0.30 before and 0.21 %
now, then no difference, the other way round from the table.

Opening a file and reading 256 KB still cost 5 to 8 % more on the 486
than on 23 December. That is won back ([#833](https://github.com/Ultrarr/win98rw/pull/833)), local
QEMU 8.2, 486 with 20 MB, the three builds from one compiler:

| | 23 December (`035bd68`) | `main` at `1a560ec` | now |
|---|---:|---:|---:|
| Open and close a file by name | 327 us | 352 us | 313 us |
| List a folder of 32 files | 2,829 us | 2,934 us | 2,889 us |
| Create, write 1 KB, close and delete | 912 us | 925 us | 863 us |
| Write 256 KB | 11.58 ms | 10.03 ms | 9.72 ms |
| Read 256 KB | 7.60 ms | 8.19 ms | 7.22 ms |

- **The write-back's sorting** ran inside the reads: a heapsort took about 10 ms
  for the list of changed sectors, also when it was nearly in order, as after
  a file written front to back. `sort_list` ([bcache.c](../kernel/bcache.c))
  merges the stretches that are in order already. Its second list takes about 5 KB.
- **Handles.** ReadFile and WriteFile look for a file first, and for a console,
  a pipe or a mailslot only when it is none.
- **Names.** A directory search passes over other names by comparing four bytes in the middle
  of them; names in one folder often begin alike.
- Listing a folder is 2 % behind 23 December.

#### The desktop's code on fewer pages

GDI32, USER32 and KERNEL32 have about 4000 functions, and the desktop with W32PROBE and LOADGAP uses 1100 of
them. They lay all over the code, so nearly every page of it was in memory.
Now the ones it uses come first: `w32/{gdi32,user32,kernel32}/order.txt`
list them, and [`tools/codeorder.py`](../tools/codeorder.py) puts the list into the linker's script.
On the 20 MiB 486 (local build) GDI32's code took 104 KiB instead of 284, USER32's 80
instead of 188. KERNEL32 is still loaded whole by W32RUN.

A list has four groups, each without the functions of those before: the
start up to the idle desktop, the rest of W32PROBE, then LOADGAP's
first starts and its first texts. The last two matter on a slow disk. Without them the first text
waited 140 ms for functions that lay far apart, with the other programs
stopped. LOADGAP on a drive with 12 ms seeks, longest gap of the busy
neighbour, two runs each, local builds:

| Step | Before, ms | Now, ms |
|---|---:|---:|
| First start of a program: time / gap | 169, 160 / 6, 5 | 166, 164 / 7, 5 |
| First FM.EXE: time / gap | 520, 533 / 52, 47 | 515, 532 / 20, 21 |
| First text: time / gap | 59, 59 / 36, 37 | 19, 21 / 4, 6 |

A function that is not in a list works as before: the list only decides which
page it is on. Write the lists anew when much code of these DLLs is new, with
the 486 build and what `qprof.sh` needs:

    CPU=486 B=build scripts/codeorder.sh

### Against the reference, 27 December 2026

About fifty changes after the [reference of the 25th](#saved-reference-of-25-december-2026).
In the CI bench of `main` (run 52074305104) no row was more than 5 % worse; W98BENCH, which looks at more, found four
mistakes, corrected here ([#883](https://github.com/Ultrarr/win98rw/pull/883)). Unrounded:
[`base-20261227-486.json`](bench/base-20261227-486.json),
[`base-20261227-pmmx.json`](bench/base-20261227-pmmx.json) and
[`base-20261227-p2.json`](bench/base-20261227-p2.json). Compare later builds with these.
"Before" is the reference, "now" full CI run 52080814563 (`dd772d1`).

| Metric, 25 December → now | 486-20m | pentium-32m | pentium3-64m |
|---|---:|---:|---:|
| Boot to desktop (power-on to StartUp) | 2,874 → 2,817 ms (-2 %) | 2,240 → 2,223 ms (-1 %) | 2,029 → 2,025 ms (-0 %) |
| Memory used at the desktop | 5,036 → 4,672 KB (-7 %) | 5,416 → 5,072 KB (-6 %) | 5,712 → 5,448 KB (-5 %) |
| CPU taken by the idle system | 0.56 → 0.53 % (-0.03 pp) | 0.33 → 0.30 % (-0.03 pp) | 0.28 → 0.27 % (-0.02 pp) |
| Start and exit of a Win32 program | 5.20 → 4.97 ms (-4 %) | 1.33 → 1.26 ms (-5 %) | 0.33 → 0.31 ms (-5 %) |
| Start of a program that opens a window | 9.37 → 10.17 ms (+9 %) | 2.65 → 2.59 ms (-2 %) | 0.65 → 0.64 ms (-2 %) |
| Start of FM.EXE until it is ready for input | 47.8 → 46.7 ms (-2 %) | 12.0 → 11.6 ms (-3 %) | 3.0 → 2.9 ms (-3 %) |
| Create, paint and close a window | 3.13 → 3.21 ms (+3 %) | 0.80 → 0.81 ms (+2 %) | 0.20 → 0.20 ms (+2 %) |
| PostMessage + GetMessage round trip | 32.2 → 31.2 µs (-3 %) | 7.9 → 7.7 µs (-3 %) | 1.9 → 1.9 µs (+0 %) |
| SendMessage to the shell (another process) | 85.6 → 79.7 µs (-7 %) | 21.5 → 19.3 µs (-10 %) | 5.3 → 4.7 µs (-11 %) |
| Open and close a file by name | 344 → 240 µs (-30 %) | 87 → 61 µs (-30 %) | 22 → 15 µs (-31 %) |
| List a folder of 32 files (FindFirstFile/FindNextFile) | 2,873 → 2,493 µs (-13 %) | 713 → 619 µs (-13 %) | 174 → 152 µs (-13 %) |
| Create, write 1 KB, close and delete a file | 903 → 774 µs (-14 %) | 232 → 198 µs (-15 %) | 57 → 48 µs (-15 %) |
| Write 256 KB to a new file | 9.87 → 8.76 ms (-11 %) | 2.54 → 2.27 ms (-11 %) | 0.62 → 0.56 ms (-10 %) |
| Read 256 KB from a file | 8.02 → 6.64 ms (-17 %) | 2.10 → 1.76 ms (-16 %) | 0.52 → 0.43 ms (-16 %) |
| System Win32 DLLs in memory | 1,676 → 1,692 KB (+1 %) | 1,652 → 1,668 KB (+1 %) | 1,648 → 1,664 KB (+1 %) |
| Kernel image | 773 → 631 KB (-18 %) | 741 → 621 KB (-16 %) | 757 → 622 KB (-18 %) |

W98BENCH ([below](#on-a-real-laptop)) in the bench machines with QEMU 8.2 and GCC 13, `system.img`
of `1a560ec` (25 December), of `main` at `57d8d77` and with the corrections, next to Windows 98 SE. The rows
that moved by more than 5 %, and what stays behind SE:

| 25 December → `main` → now, SE | 486, 20 MB | Pentium MMX, 32 MB | Pentium III, 64 MB |
|---|---:|---:|---:|
| `mem.heap`: 100 small blocks made and freed, us | 2,130 → 2,976 → 2,273, SE 1,965 | 531 → 741 → 566, SE 489 | 133 → 188 → 143, SE 122 |
| `msg.send`: SendMessage to the shell, us | 90 → 84 or 394 to 500 → 84, SE 322 | 23.0 → 25.6 → 20.7, SE 79.8 | 5.7 → 6.5 → 5.0, SE 19.9 |
| `win.form`: a window with controls, ms | 38.9 → 40.8 → 39.5, SE 41.2 | 9.6 → 10.0 → 9.8, SE 10.4 | 2.45 → 2.51 → 2.47, SE 2.29 |
| `file.open`, us | 410 → 313 → 312, SE 514 | 105 → 79 → 79, SE 128 | 25.5 → 19.4 → 19.4, SE 31.9 |
| `file.list`, ms | 2.95 → 2.52 → 2.52, SE 4.30 | 0.73 → 0.63 → 0.63, SE 1.07 | 0.18 → 0.15 → 0.15, SE 0.26 |
| `thr.switch`: another thread woken and back, us | 135 → 131 → 132, SE 117 | 34.6 → 33.3 → 33.3, SE 29.2 | 8.5 → 8.3 → 8.3, SE 7.3 |
| `gdi.bitmap`, ms | 0.75 → 0.75 → 0.75, SE 0.59 | 0.18 → 0.18 → 0.18, SE 0.14 | 0.04 → 0.04 → 0.04, SE 0.03 |

What was wrong, and what it cost:

- **Small blocks** (`mem.heap`, [#858](https://github.com/Ultrarr/win98rw/pull/858)). The
  [tables of large heaps](#many-blocks-in-a-heap) made every HeapAlloc and HeapFree dearer. HeapFree looked up its arena
  twice, and after a block was cut from a free one, the next search began at the block now in use. 7 % remain: the
  price of the tables, with which 3000 blocks in use take a third of the time (100 pairs: 17.7 → 5.7 ms on the 486).
- **Messages to another process** (`msg.send`, [#838](https://github.com/Ultrarr/win98rw/pull/838)). In about half of the
  boots a SendMessage took 400 to 500 us on the 486 instead of 84. A switch between processes carries the page tables in use
  from a list; the list had room for 31 (128 MiB of addresses), and a process with more made each switch search all 700. Now it has room
  for 575. A program that freed blocks in another order than it took them also moved up in its addresses with every round
  and left an empty page table each 4 MiB; now it takes them again. Four boots of four: 83 to 85 us.
- **The clock** (`cpu.system` of 100 %, `disk.left` of 0 %, [#846](https://github.com/Ultrarr/win98rw/pull/846)). While two
  threads want the processor the timer gets a new period every few ms. A program that read the clock in the microseconds
  between the end of such a period and its interrupt got a time up to 5 ms old, once: QueryPerformanceCounter did not
  move between two readings 0.4 ms apart. KERNEL32 now lets the interrupt in and looks again. Seen with a program that compares the counter with
  the time stamp counter every 0.4 ms, next to one that reads a file: 1 to 5 such readings in 12 s, now none in three runs.
- **Program starts** (#846). Each 5 ms step that found a program in the loader searched 1.5 KB of its
  stack for a place to stop it (`ret_arm`), 6100 instructions, now 3100. The median of 24 starts on the 486: 5.36 ms on the 25th,
  5.54 on `main`, 5.29 now. The rows above are the best of 3 starts and jump by up to 10 % since the timer
  has these steps: judge a change of a start by many. So the 10.17 ms of the program with a window is chance: `main` had 8.65 in its
  run, and the median of 24 is 10.70 ms on the 25th and 9.6 now.
- **Rows that only look worse.** The drive's rows go by the host's disk and vary by half from run to run; the Pentium builds read
  up to 15 % slower in them. A program that does nothing but write, read and seek in 36 MB, six rounds on the P-MMX build: writing 1.28 → 1.05 s, reading 0.67 → 0.65 s,
  seeking 19.8 → 18.8 ms. Next to a busy program (`disk.with`) both builds read 31 MB/s once the file before is written
  back, and leave it 48 % of the processor. On the 486 the busy program keeps 47 % instead of 65 (`disk.left`), and the other one reads twice as much. `cpu.system` on the Pentium MMX (0.20 → 0.35 %) moved by one count of the timer in a piece of 0.4 ms.
- **Memory**: 28 KB of the memory in use came with StartUp ([#876](https://github.com/Ultrarr/win98rw/pull/876)); there is still less in use than on the 25th.

**The sorted list since then** ([#888](https://github.com/Ultrarr/win98rw/pull/888)). Each string that makes the list longer shortens the thumb of its scroll
bar, and all of the thumb was drawn again, eight fills. A thumb that only gets shorter now has its new end drawn, two lines. W98BENCH's
list of 100 strings, counted in instructions on the Pentium III machine: 3.03 ms before, 2.09 now, 2.67 on SE.
SCROLBAR compares every pixel of such bars with SE.

Behind SE and open: waking a thread (12 to 14 %), a bitmap copied to the
screen (27 %), small blocks (16 %). DirectDraw is level with SE or ahead.

### A smaller and faster kernel

Four passes over the kernel, measured one after the other on the 486 build
(local QEMU 8.2, 20 MB, one compiler). [Its memory](structure/kernel.md#memory)
says how the parts work.

| 486-20m | before | optimized as a whole | start code and USB freed | tables on first use | hot paths |
|---|---:|---:|---:|---:|---:|
| Memory used at the desktop | 5,036 KB | 4,880 KB | 4,796 KB | 4,584 KB | 4,596 KB |
| Kernel image | 760 KB | 605 KB | 606 KB | 607 KB | 607 KB |
| Open and close a file by name | 317.5 us | 296.2 us | 297.6 us | 297.8 us | 251.0 us |
| List a folder of 32 files | 2,836 us | 2,569 us | 2,577 us | 2,574 us | 2,513 us |
| Create, write 1 KB, close and delete | 868 us | 805 us | 807 us | 807 us | 783 us |
| Read 256 KB | 7.22 ms | 6.71 ms | 6.73 ms | 6.73 ms | 6.72 ms |
| Write 256 KB | 9.69 ms | 8.89 ms | 8.87 ms | 8.87 ms | 8.86 ms |
| Start and end a program | 5.28 ms | 5.03 ms | 5.04 ms | 5.05 ms | 4.97 ms |
| SendMessage to another process | 86.1 us | 84.2 us | 84.2 us | 84.2 us | 77.9 us |

- **Optimized as a whole.** Most of the kernel's functions are called from C
  only; they now take their arguments in registers, and those called once are
  inlined. Code and initialised data went from 778 to 620 KB.
- **Names.** `fat_lookup` remembers the last 64 names, found or not. The
  gain grows with the directory: a DLL is looked for in several before it is found.
- **Address spaces.** A switch to another process looked at 22 words of a bit
  map to find the page tables in use; now it has a list of them.

### File calls

The kernel's own disk driver and FAT ([cleanroom/disk.md](cleanroom/disk.md))
serve Win32 file calls without DOS. "Through DOS" is the path of
`SET W98RW_DISK=BIOS` (measured 2026-12-02), where every call goes to DOS
in V86 mode and DOS reads through the BIOS; "own disk" is the default
(2026-12-11, the same CI run as above). The Windows 98 file numbers
exist for the 486 and Pentium MMX profiles.

| Metric | 486: through DOS | 486: own disk | 486: Windows 98 | P-MMX: through DOS | P-MMX: own disk | P-MMX: Windows 98 |
|---|---:|---:|---:|---:|---:|---:|
| Open and close a file by name | 864 µs | 298 µs | 475 µs | 216 µs | 73 µs | 119 µs |
| List a folder of 32 files | 4,254 µs | 2,805 µs | 4,382 µs | 1,063 µs | 702 µs | 1,094 µs |
| Create, write 1 KB, close, delete | 3,734 µs | 812 µs | 1,941 µs | 1,173 µs | 202 µs | 484 µs |
| Write 256 KB to a new file | 35.1 ms | 10.2 ms | 10.7 ms | 15.5 ms | 2.6 ms | 2.7 ms |
| Read 256 KB from a file | 27.8 ms | 7.0 ms | 10.7 ms | 13.1 ms | 1.8 ms | 2.7 ms |

Every file call is faster than on Windows 98: opening a file and listing a
folder by about 35 %, small files by more than half, reading by a third
and writing a large file by 1 to 4 % (6 to 10 % since
[#624](#writing-256-kb-ahead-again)). Writing a large file is close because
both systems copy the data into their cache; win98rw also links the new
clusters into the FAT as it goes, a run of clusters at a time (Windows 98
allocates later). Write-back itself runs in the background (at most 64
sectors or 2 ms per timer tick before #170, by the disk's interrupt since)
and is not in these numbers on either system.

Windows 98's own numbers move between runs where a timer or the disk is
involved: on the Pentium profile its FM.EXE row came out between 13.6 and
14.9 ms, its idle row on the 486 between 0.8 and 2.5 %. The reference
holds one whole run.

The idle row is mostly the price of the probe's own `Sleep(0)`. On
Windows 98 that is about 400 instructions. On win98rw KERNEL32 reads the
kernel's scheduler hint page (vendor API 31Ch) and enters the kernel only
when another thread could run, so a `Sleep(0)` on the idle desktop costs
about 60 instructions. The rest is the timer tick and the disk cache
writing back what the probe wrote before it measured.

On 23 December the row had doubled with the desktop that shows its
folders (#646): a change notification fired for any file on the disk, so
the probe's own log file made the shell read both Desktop folders while
the row was measured. Now it fires only for the directory it was asked
for. Three runs each, QEMU 8.2, and the desktop before #646 on the same
system beside them:

| | #647 | directory's own | before #646 |
|---|---:|---:|---:|
| 486 | 1.00 to 1.04 % | 0.61 to 0.67 % | 0.55 to 0.58 % |
| Pentium MMX (one run) | 0.48 % | 0.33 % | 0.29 % |

What is left over the old desktop is mostly the first start's: it writes
the items' places into the registry. On a disk that had started once the
486 takes 0.56 to 0.65 % against 0.55 to 0.61 %.

### Writing 256 KB, ahead again

By 23 December the row had fallen behind Windows 98. The full CI runs of
`main` show steps, not one change; the last column is the full run of #624.

| | Windows 98 | 15 Dec | 16 Dec | 22 Dec | 23 Dec | #624 |
|---|---:|---:|---:|---:|---:|---:|
| 486 | 10.7 ms | 10.2 ms | 10.5 ms | 10.6 ms | 11.4 ms | 9.7 ms |
| Pentium MMX | 2.7 ms | 2.6 ms | 2.7 ms | 2.8 ms | 3.0 ms | 2.5 ms |

[`qprof.sh`](../scripts/qprof.sh), phase 11, Pentium MMX profile, local
QEMU 8.2: 333,206 instructions for the 64 calls on 15 December, 379,660
on 23 December, 316,118 with #624. What was added to every 4 KB call:

- how much memory the cache may borrow, asked twice, and whether the write
  goes past the cache (#604, #610): 10,000;
- the clock, read twice (#604, #610): 4,700;
- the checks for room and for others that compute (#587, #610): 3,500;
- more kinds of handle in KERNEL32's `WriteFile`: 8,000;
- many small ones for the rest.

Now free memory is looked at only once half of the cache is changed, the
clock is read only for a write that may go past the cache, a file knows the
run of clusters it was just given and does not read the FAT for each, a FAT
sector is marked changed once per run, and a cached sector is found and
overwritten in fewer instructions. The other rows did not move by more than
2 % against `main`, but for the 486 boot row, which [moves with the host](#results).

What the earlier changes were for still holds: `diskfault.sh` passed in all
four parts, FLUSHGAP's gaps are 1 to 5 ms before and after, and 5 MB written
next to a busy thread on 8 MiB (WRITESPD `memory`, slow disk) take 4.7 to
4.8 s against 4.7 to 4.9 s before.

### The disk by interrupt

Since #170 the kernel's IDE driver is moved on by the disk's interrupt
(IRQ 14/15, [cleanroom/disk.md](cleanroom/disk.md)): the kernel waits for
a transfer with interrupts on and writes the cache back in the
background, instead of polling the drive with interrupts off. QEMU's disk
answers at once, so the rows above barely move (measured 2026-12-05,
before and after, same QEMU 8.2):

| Profile | Boot before | Boot after | Idle before | Idle after | File rows |
|---|---:|---:|---:|---:|---|
| 486-20m | 2,454 ms | 2,491 ms | 0.4 % | 0.3 % | the same (±4 µs) |
| pentium-32m | 2,129 ms | 2,146 ms | 0.2 % | 0.1 % | the same |
| pentium3-64m | 2,001 ms | 2,007 ms | 0.1 % | 0.1 % | the same |

Boot is 0.3 to 1.5 % longer: each block of a PIO transfer now costs an
interrupt (entry, EOI, return) where the poll cost a few status reads, and
a drive in QEMU never makes the CPU wait long enough for that to pay off.

What it changes shows on a slow disk.
[`DISKBG.EXE`](../tools/diskbg/diskbg.c) (on `system.img` in `C:\TESTS`)
measures how many rounds of a busy loop a program gets per 250 ms after it
wrote 2 MiB (the cache then writes the rest back), against the same loop
with no disk work, and how fast a 4 MiB file is read past the cache. On
the Pentium MMX build in QEMU with the disk throttled to 1 MB/s
(`-drive ...,throttling.bps-total=1048576`):

| | Before | After |
|---|---:|---:|
| CPU the program keeps while the cache is written back (worst 250 ms, `-icount shift=3`) | 80–82 % | 97–99 % |
| The same over 4 s | 96–97 % | 99 % |
| Reading 4 MiB past the cache (no `-icount`) | 1,049 KB/s | 1,049 KB/s |

Before, the timer interrupt wrote up to 64 sectors per tick and polled the
drive until it had them; now the drive takes a run of up to 128 sectors
while the program runs, and the interrupt that ends one starts the next.
The read speed is the disk's in both. Under `-icount` QEMU skips the time
the CPU halts to the next timer, so a throttled disk's waits look far
longer than they are: timings of requests that wait (WRITE, READ) are
taken without `-icount`, the CPU shares with it. On a laptop, run
`C:\TESTS\DISKBG.EXE` with the old and the new system disk; it writes
`C:\DISKBG.TXT`.

Since the kernel waits for the disk without stopping the others
([cleanroom/disk.md](cleanroom/disk.md), section 10), a read that misses
the cache no longer holds every thread and DOS machine until the drive
answers. `DISKBG.EXE`'s RDBG phase shows it: a second thread reads a
2 MiB file nobody read before while the program spins, and a
time-critical thread that sleeps 10 ms at a time (as a sound thread does)
notes how late it woke. [`scripts/diskbg.sh`](../scripts/diskbg.sh) runs
it on `bench.img` with the disk throttled (`DISKBG_BPS`, default 1 MB/s;
`CPU=pmmx` for the build, `SET=DISKWAIT=OFF` for the old way,
`ICOUNT=3` for a deterministic clock). Pentium MMX build:

| Reads of | CPU the program keeps, before | after | Sound thread late at most, before | after |
|---|---:|---:|---:|---:|
| 4 KiB | 0 % | 99 % | 18,267 ms | 1 ms |
| 64 KiB | 0 % | 99 % | 793 ms | 0 ms |
| 256 KiB | 1 % | 99 % | 624 ms | 1 ms |

These are with `-icount shift=3` (the CPU shares are exact; the waits of
a throttled disk look longer than they are, see above). Without
`-icount` the read takes as long as before (1.92 to 1.99 s for 2 MiB, the
disk's speed), the sound thread is late by at most 12 to 39 ms against 53
ms to 2 s, and the CPU share moves between 70 and 100 % with the host's
load against 1 to 4 % before. WRITE and READ above do not change.

The rows of the tables above stay within 5 % of the code before (local
QEMU 8.2, Pentium MMX: boot 2,244 against 2,364 ms, listing a folder 742
against 712 µs, the other rows within 3.5 %): a call that finds everything in
the cache runs once, as before (section 10 of
[cleanroom/disk.md](cleanroom/disk.md)).

### Legacy reads and file copies

The additional DISKBG RDBG rows exercise `_lopen` with `_lread` and
`_hread`, and `CopyFileA` (chunk 0, chosen internally). Each uses its
own 2 MiB source. Check for `DISKBG done` and 2,097,152 bytes on every
row. For a copy the test checks the destination size and includes time
spent writing.

2026-12-14, QEMU on Windows, Pentium III with 64 MiB, Pentium MMX
build, IDE throttled to 1,000,000 B/s, default clock. DISKBG started
from W32RUN without the shell. Each pair ran in both orders, on fresh
snapshots of the same disk with just KERNEL32 changed from #288.
Ranges show the two readings. The CPU column is the spinning thread's
work as a percentage of its own idle-disk baseline.

| Call | CPU before → after, % | Worst wake-up delay before → after, ms | Transfer before → after, ms |
|---|---:|---:|---:|
| ReadFile 4 KiB | 41–46 → 45–53 | 67–85 → 81–90 | 2040–2072 → 2049–2073 |
| ReadFile 64 KiB | 58–63 → 69–71 | 48–74 → 55–85 | 2013–2029 → 2019–2021 |
| ReadFile 256 KiB | 64 → 47–70 | 50–77 → 167–197 | 2062–2177 → 2441–2685 |
| _lread 4 KiB | 2–3 → 45–47 | 1994–2356 → 79–100 | 2004–2366 → 2003–2026 |
| _hread 64 KiB | 7–9 → 69–70 | 61–73 → 36–70 | 2002–2025 → 2014–2021 |
| CopyFileA | 17–21 → 55 | 58–59 → 59–77 | 4135–4156 → 4144–4164 |

During `_lread` the timer thread woke just once before, 64 and 83
times after. The copy kept more CPU available to other threads while
taking about the same time. The 256 KiB ReadFile control was slower
in both runs. Recheck this row separately. The two attempts with
`-icount` on the new build stopped before any DISKBG output.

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
| Idle system CPU (486) | 0.8 % | 0.3 % | a program waiting for messages waits up to a second for nothing, not 100 ms: the kernel wakes it for what has no interrupt of its own (the DOS window's display events, USB mice). The idle desktop no longer wakes ten times a second, and `Sleep(0)` no longer finds a thread about to wake |
| Start and exit of a program | 1.40 ms | 0.95 ms | a memory block's pages are marked "zero on first touch" and cleared again a page table at a time, with no INVLPG for entries that were not present (a program reserves about 800 pages and touches a few) |
| Open and close a file | 133 µs | 75 µs | a directory is searched comparing names where they lie in the cache, with the sector found once per 16 entries; the characters a name may not hold are a bit table; the open-file table is scanned up to its last used slot |
| Write 256 KB to a new file | 3.8 ms | 2.6 ms | a file that grows gets its clusters for the whole write in one pass over the FAT, a run at a time, and a freed chain is cleared the same way; the FAT's old value comes from the copy being written; cache entries are 32 bytes (an index is a shift) and a written sector that is cached is overwritten in place |

Where the start of FM.EXE went before the icons (1.38 million
instructions): 47 %
GDI32 (a fifth of all of it the text of the two file lists), 28 % KERNEL32
(binding imports, comparing and formatting names, dates and numbers),
15 % the kernel and 0.4 % DOS in V86 mode.

DOS calls from Win32 programs are no longer on any measured path: files
go to the kernel's own FAT, the drive list comes from the DOS drive
table. A DOS call that is still made costs about 1,900 instructions
before DOS does anything useful (300 in KERNEL32, 1,250 in the kernel for
three traps: the INT 31h, the INT 2Ah DOS makes for its critical section,
the return from V86 mode; 350 in DOS's own entry and exit).

With the native Cirrus driver of Windows 98 (run locally, `W98RW_DISPLAY`;
an older measurement, from before the icons) a window took 0.87 ms and
FM.EXE 17.6 ms: fills go to the blitter, but every string is a call into
the 16-bit driver.

At the desktop Windows 98 has 6 processes (KERNEL32, MSGSRV32, MPREXE,
EXPLORER, SYSTRAY and the probe) and 22 different DLLs, 3,860 KB of
images, and its `VMM32` folder holds 13 VxDs; win98rw has the shell and the
probe with KERNEL32, USER32 and GDI32.

### Registry tree memory

A 32-bit host run of `creg_load` on a private Windows 98 SE
`SYSTEM.DAT` (1,032,224 bytes), with the predefined roots, gave
the following counts after the loader freed its temporary tables.

| Live registry tree | Before (3ac6b41) | One allocation per key or value |
|---|---:|---:|
| Allocations | 51,804 | 19,646 |
| Requested bytes | 886,695 | 886,695 |
| Estimated kernel heap block bytes | 2,647,872 | 1,711,104 |

For each live `cfg_alloc(n)`, count the block size in
[`kernel/heap.c`](../kernel/heap.c). Add the 16-byte header, then
round up to a power of two through 2,048 bytes or whole 4 KiB pages
above that. Sharing blocks saves 936,768 bytes (35.4%) in this model.
It excludes unused slots in heap pages, the input file and other system
memory. The two trees produced byte-identical `creg_save` output.
Run `build/host/cregtest path/to/SYSTEM.DAT` to check a private hive's
round trip. The test also exercises replacement on allocation failure.

## Stage 0 on the 486

I09 started at `ce08798` (20 December 2026). Use the
[desktop medians and individual readings](bench/i09-486.json) with
`bench.py --prev` and the [wait samples](bench/i09-waits.json) with
[the replay procedure](testing/win32.md#replaying-the-stage-0-probes).
Keep the original reference fixed and compare against the parent as well.

This is a **local QEMU reference**. Windows host, QEMU 11.1.93
(`148a6f05c2`), 20 MiB, IDE, release CPU=486, native cross GCC 16.2.0
(`x86_64-elf-gcc -m32`, MinGW i686, NASM 3.02). Docker was stopped and no
WSL distribution was installed. The boot files, registry, fonts,
W98TTF and some test dependencies came from an earlier 486 CI image.
The kernel, loader, core Win32 DLLs, shell, FM and probes were rebuilt.
Input hashes are in the desktop JSON. Use this series for like-for-like
comparisons. [Establish a separate full toolchain reference](testing/win32.md#establishing-a-separate-desktop-reference)
before accepting a change ([recorded on 24 December](#i09-on-the-pinned-qemu)). Replaying the three original JSON files with
`series.py --capture` reproduced every I09 sample and median. The [86Box controls](#i09-on-86box) are separate. No physical 486 was measured.

### Desktop

Three independent W32PROBE boots as [above](#how-we-measure), Cirrus,
`486,tsc=on`, shift 5. All 17 metrics present, three strict comparisons
against the median passed. The SE column in the reports uses the
[existing reference](bench/win98.json). Only the VxD experiment below
was also run on SE in this series.

| Metric | Median | Worst |
|---|---:|---:|
| Boot to StartUp, virtual ms | 2702.643 | 2704.202 |
| Used / free after 10 s, KiB | 5012 / 15468 | 5012 / 15468 |
| Idle CPU, % | 0.494 | 0.494 |
| Start and exit / window / FM ready, ms | 5.385 / 12.409 / 52.663 | 5.385 / 12.409 / 52.663 |
| Create, paint and close, ms | 3.882 | 3.899 |
| Post / cross-process send, µs | 44.3 / 93.5 | 44.3 / 93.5 |
| Write / read 256 KiB, ms | 10.450 / 7.372 | 10.450 / 7.372 |
| Kernel / desktop DLLs, KiB | 614 / 1024 | 614 / 1024 |

### Disk and loader

DISKBG used a 31.5 MiB copy of the desktop disk. The original ran out
of space preparing the six files. Three alternating on/off pairs at
1 MiB/s, no icount. Every run read the full 4 MiB and finished all six
2 MiB workloads. These are guest milliseconds. [Launch records](bench/i09-overlap.json) confirm other VMs ran
during all eight original DISKBG runs and all nine wait3 runs. The
first CopyFileA CPU control shared 158.85 s with main-3 and 57.52 s
with main-4 in a 216.77 s boot. Those intervals cover whole boots.
They do not locate an individual copy or measure host CPU use.
The [repeats on the unchanged disk](#h02b-interleaved-disk-comparison)
had no recorded overlap with other VMs.

| Workload | Elapsed, median / max | 10 ms timer lateness, median / max | Lateness with DISKWAIT off, median / max |
|---|---:|---:|---:|
| ReadFile 4 KiB | 1984 / 2281 | 108 / 239 | 2015 / 2138 |
| ReadFile 64 KiB | 1988 / 2013 | 78 / 109 | 91 / 188 |
| ReadFile 256 KiB | 2287 / 2614 | 132 / 156 | 158 / 332 |
| _lread 4 KiB | 1920 / 1990 | 156 / 206 | 1905 / 1925 |
| _hread 64 KiB | 1936 / 1967 | 89 / 92 | 62 / 90 |
| CopyFileA | 4048 / 7322 | 76 / 300 | 160 / 199 |

The 4 MiB read delivered 1038 KiB/s median, 991 minimum (off 1028
and 692). DISKBG's 2 MiB write took 1671 ms median and 1676 maximum,
its later flush 44 and 241 ms. In one separate shift-5 pair the peer
kept 31/77/92% for ReadFile in increasing chunk order, 49/66% for
_lread/_hread and 67% for copy (off 1/0/2%, 2/0%, 2%). Use this pair
only as a CPU control.

WAITPROB used a separate process, 32 KiB writes and an immediate flush.
Each entry below is median / worst in ms over three throttled boots
(`wait-slow`, no icount). The two write patterns survived close and
reopen and the INI lookup found the expected value on all nine boots
including the unthrottled controls.

| Interval | Elapsed | Longest peer gap | Timer lateness |
|---|---:|---:|---:|
| Idle control | 252 / 257 | 4 / 6 | 6 / 7 |
| Write 32 KiB | 2 / 3 | 2 / 3 | 0 / 0 |
| Flush 32 KiB | 10 / 13 | 10 / 13 | 1 / 3 |
| Write 2 MiB | 421 / 429 | 421 / 429 | 412 / 419 |
| Flush 2 MiB | 57 / 63 | 57 / 63 | 48 / 54 |
| Read and parse INI | 202 / 211 | 15 / 16 | 7 / 8 |
| First DLL load and unload | 2 / 5 | 2 / 5 | 0 / 0 |
| 100 further loads and unloads | 169 / 171 | 27 / 30 | 16 / 19 |
| Attach with Sleep(100) | 106 / 113 | 3 / 4 | 5 / 8 |

The independent counter made no progress during two of the three large
writes. Without throttling the gap was 245 / 275 ms with TSC and
235 / 251 ms on plain 486. During delayed attach the same-process
contender took 104 / 110 ms while the independent process ran in all
three trials. After warm-up, free memory before, minimum sampled with
the DLL loaded and after ten cycles was 14804 / 14788 / 14804 KiB in
all nine trials. This samples DLL lifetime only. Measure stack pages,
peak pressure and restart balance separately. First load does not prove
a physical cache miss.

### VxD waits

Three fresh plain 486 boots per system with the same VXDWAIT and
WAITVXD binaries. The timer-only case gave WTR six times. With a peer
due after 50 ms, win98rw gave WTRP three times. Windows 98 SE gave
WTPR once and WPR twice. In WTRP the 500 ms fallback released the wait
before the peer entered. In WTPR it also won, even though the peer
entered before return. Only WPR shows peer release. In this initial version the start event preceded driver entry. The
[follow-up](#stage-0-follow-up) gates the peer inside the driver.

### Compatibility on plain 486

[Per-boot checks, failures and log hashes](bench/i09-compat.json)
cover three `suite` boots of the updated main disk and three focused
`gui` boots. Local logs and the text archive `i09-evidence.zip` are under
`build/i09-ce08798/`. Preserve
`suite-[123].log`, their WAVs, kernel logs and scores, `gui-[123].log`,
`bench-00[123]`, `disk*32-*`, `wait3-*`, `vxd-[123].log`,
`se-1.log`, `ref-2.log` and `reference.log` outside the source tree
when archiving the evidence.

The Windows harness used QEMU with serial ports disabled, standard VGA,
SB16 WAV capture, a synthetic floppy for HDTEST, the project's input steps over
the monitor and a 900 s host limit. Three copies ran concurrently.
The earlier mixed-disk trial hit a 240 s timeout. Its repeats lacked
DEVPROBE and W16BANK and used older test drivers. Those runs are
excluded. The scored disk includes both calls, rebuilt tests and
display drivers, the earlier CI FSTEST and a locally available W16FAIL.
The three boots reached `ALL TESTS DONE` with QEMU status 1.

**The original concurrent series failed on all three boots.** A local reader checked the log assertions
from `test-qemu.sh`. Of 138 log conditions, 13, 8 and 14 were unsatisfied, respectively.
One failure can suppress several subsequent checks.

| Control | Result |
|---|---|
| W32TEST including shared DLL data, VXDTEST, IOSTEST, DIOCTEST, SWAPTEST, W16TEST, DXTEST, banked HAL and QZTEST | Passed 3/3 |
| DOSPRMPT | Passed once. Failures 53 and 41 in runs 1 and 3 |
| FSTEST | Passed once. Check 21 reported two more free clusters after cleanup in runs 1 and 3 |
| GUITEST | Failed 210 with the inherited COMCTL32. A separate GUITEST-only disk with rebuilt COMCTL32 passed 3/3 including the expected watchdog action |
| SNDTEST, DSTEST and WAV | Failed 3/3. SNDTEST 001, DSTEST 16 on both mixer paths and missing recorded tones |
| Kernel log and disk | klogcheck passed 3/3. A local FAT16 walk checked both allocation tables, chains, cross-links, unreachable clusters and file sizes. Run fsck.fat separately |

One unmodified older CI image on the same host also failed DOSPRMPT,
FSTEST, SNDTEST, DSTEST and WAV. It cannot establish the cause. Rerun
on a fully rebuilt disk before accepting a scheduler change. See the
[serial controls](#serial-compatibility-controls) for the intervening
repairs. Keep the full profile matrix, Wine, 86Box display and game
checks open.

### Stage 0 follow-up

[Diagnostic samples, test binaries' hashes and the cold read control](bench/i09-followup.json)
use the same 486 guest. A fresh build of the five instrumented translation
units **without** the trace defines produced byte-identical W98RW.SYS and
KERNEL32.DLL to the I09 originals. Keep the release medians above as the
comparison point. Trace logging itself lengthens calls.

- **H02.** In three diagnostic runs of 64 separate 32 KiB writes, 49
  entered `write_paced` each time. The cache held 1272 sectors. Draining
  the dirty list took 403/427, 233/254 and 287/305 ms of the time inside
  these write calls. There were no forced whole-cache flushes or direct
  transfers. The longest individual kernel call took 22, 11 and 13 ms.
  The repeated calls starve the peer because the yield between portions
  of one large WriteFile never runs for a one-portion request.
- **Internal read.** The newly written 524309-byte INI fit in the cache.
  All 17 reads hit in each run. Writing a separate 2 MiB before lookup
  produced 1026 cache misses per run including metadata, and still no
  calls eligible for a thread wait. This variant also passed three
  times on the release build. The peer gaps were 18, 16 and 14 ms,
  timer lateness 7, 7 and 4 ms. The original warm median gap was 15 ms.
  Measure a repeatable reduction under paired load before enabling a
  new wait. A short gap here can coexist with a slow overall lookup.
- **H03.** Each first load read 3584 bytes explicitly and registered
  eight misses. The next 100 loads registered none on those reads.
  The median first explicit read took 2943 PIT counts (2.47 ms).
  Median warm reads took 73.5–75 counts. During delayed attach the
  median callback took 130604 counts (109.46 ms) and the contender
  spent 129892 counts (108.86 ms) entering the loader lock. All runs
  recorded 112 maps, 112 attaches, 112 detaches and 113 load/free pairs.
- **H08a.** Across the three original-workload trace boots, IRQ 0
  sampled a shared address with a runnable thread in another process
  906, 846 and 829 times. Of these, 164, 191 and 162 were returns from
  vendor calls, including 70, 95 and 83 in `k32_vcall`. These are
  samples across the boot, including the probe's clock calls. The
  cache counters above give the attribution for the long write.
- **G10a.** After moving the peer wake into the driver, the event
  case was WTR on all six fresh boots. The thread case was WGTRP on
  win98rw 3/3 and WGPR on SE 3/3. G is the delayed gate callback.
  The driver counted exactly one signal and one return in both cases.
  The fallback is still necessary on win98rw. The ordinary VXDTEST
  checks the IRQ 8 source. DIOCTEST now repeats a 50 ms event wait
  on the same handle and checks the cumulative signal count.

### Serial compatibility controls

The [follow-up data](bench/i09-followup.json) record each boot, including
errors. This is still the local mixed fixture. The serial runs use the
same 900 s host limit and plain 486, 20 MiB, IDE and SB16 as above.
Changes to the input disk for `testall`:

- Replaced COMCTL32 and the sound drivers with matching builds.
  The inherited RWSB used the previous card layout. The names added
  in `b4c9dd4` precede the DMA fields. The old driver reported an
  invalid device name and played 500 ms of mono sound in 1963 ms.
  With the refreshed modules the first serial run identified Sound
  Blaster 16 Wave Out and played it in 514 ms.
- DOSPRMPT's automated input waits for the prompt and echoes of up to
  eight characters at a time. A queued scan code does not confirm
  receipt by COMMAND.COM. Earlier logs showed truncated commands,
  including the loss of `/w`. Three focused runs then passed DOSPRMPT
  and FSTEST. This does not establish the cause of the old free-space
  discrepancy.
- Updated TESTVXD and DIOCTEST as above. Use the full disk for W16TEST.
  An earlier focused disk omitted VMTEST, then passed VXDTEST after
  restoring it but lacked the setup for W16TEST 63.

| Serial run | Log conditions met | SNDTEST | DSTEST one-shot in ms, default / forced | WAV | klog and FAT |
|---|---:|---|---|---|---|
| testall-1 | 140/140 | PASS | 371 / 362 | PASS | PASS |
| testall-2 | 139/140 | FAIL 001 | 366 / 350 | missing 1400 Hz | PASS |
| testall-3 | 138/140 | PASS | **212** / 358 | PASS | PASS |

The second run saw 47 clock changes in a 60 ms window. The largest
step was 5 ms (limit 3). The third failed DSTEST 42 on the default
mixer (expected 280 to below 500 ms). It produced the forced mixer
PASS and all 139 markers originally checked. The revised main check
requires **two** DSTEST passes and rejects a failure. The table
applies that check to all three logs. DOSPRMPT, FSTEST, GUITEST,
W32TEST, SWAPTEST, W16TEST, VXDTEST and DIOCTEST passed each time.
Each boot reached DONE with QEMU exit 1 and the expected watchdog
intervention. The FAT16 walk and Linux `fsck.fat 4.2 -nv` on copies
of the post-run partitions agreed on 29721 allocated clusters.

A second serial series used the same image, monitor input and CPU
settings. Only QEMU had above-normal Windows process priority. No
other VM ran alongside these boots. All 140 log checks, both sound
tests, WAV, klogcheck, the FAT16 walk and Linux `fsck.fat -nv` passed
three times.
DSTEST reported 365/371, 381/372 and 365/370 ms. Host elapsed times
were 228.20, 201.88 and 201.92 seconds. These exceed the upstream
180 s host limit. Do not treat the local check as an unmodified CI
run. Changing the host scheduling conditions and repeating the tests
does not prove what caused the two earlier errors.

### Desktop follow-up

Only DOSPRMPT.DLL changed on the benchmark disk. Boot to StartUp took
5804.697, 2704.608 and 3011.709 ms. Runs 1 and 3 failed the strict
boot check against the I09 reference (also the previous desktop
build). The series overlapped other host work including a separate
Linux disk check. Keep these results separate from an isolated paired
comparison. The other 16 metrics passed all three times. Median used
and free memory stayed at 5012 and 15468 KiB. Idle CPU was 0.482%.
No new loss against the recorded SE profile was reported.

Three more [alternating pairs and the I06 samples](bench/i09-paired.json)
used fresh snapshots without a competing VM. The first run of each
pair was the original I09 disk. The second used the refreshed DOSPRMPT.
The fixed comparison stays [i09-486.json](bench/i09-486.json).
Use the second set of medians in `i09-paired.json` (top-level
`profiles`) as the immediate parent of the profile read fix.

| Boot to StartUp, ms | Pair 1 | Pair 2 | Pair 3 | Median | Worst |
|---|---:|---:|---:|---:|---:|
| Original | 3266.688 | 2696.607 | 2742.652 | 2742.652 | 3266.688 |
| Refreshed | 2970.485 | 2707.607 | 2870.357 | 2870.357 | 2970.485 |

The median difference is +4.7% against the interleaved
controls and +6.2% against the fixed 2702.643 ms. The first pair
exceeded the fixed limit on both disks. Pair 3 exceeded it on the
refreshed disk. The other 16 metrics passed each time. Keep boot
timing open. Do not substitute the higher median for the fixed limit.

### Memory during FM restarts

Three plain 486 boots of [MEMCHECK](testing/win32.md#memory-after-repeated-launches)
on the refreshed disk gave identical readings in KiB. After ten seconds
of idle time 15476 were free. After one warm-up 15364 were free.
The lowest sampled value during the next ten launches was 15268.
All 30 post-close samples had 15388 free. The 24 KiB recovery compared
with warm-up does not explain the 88 KiB difference from idle.
There was no continuing decline over the measured cycles. This is a
different process from the W32PROBE desktop measurement. Both kernel
maps reserve 32 KiB (eight pages) for the common stack.

### I09 on the pinned QEMU

The series above stay as they are. This is the separate reference for
the pinned tools (24 December 2026): QEMU 11.1.0, GCC 16.2.0, binutils
2.47 and NASM 3.02 from the toolchain container, on GitHub's runners.
Everything on the disks was built from source by the same tools, for
the starting point `ce08798` and for `main` at `443fa215`. Each case ran three
times per build, one VM at a time, on one machine, in the order
start, main, main, start, start, main. The DISKBG, WAITPROB, WAITDLL
and MEMCHECK binaries are those of `443fa215` on both.
[i09-pinned.json](bench/i09-pinned.json) holds the start and
[i09-pinned-443fa215.json](bench/i09-pinned-443fa215.json) `main`, with
all samples and file hashes. [How to use them](testing/win32.md#establishing-a-separate-desktop-reference).

| Desktop, median | I09, local | Start, pinned | `443fa215`, pinned | Change |
|---|---:|---:|---:|---:|
| Boot to StartUp without `sleep=off`, ms | – | 2776 | 3003 | +8 % |
| Used / free after 10 s, KiB | 5012 / 15468 | 5012 / 15468 | 5548 / 14932 | +536 |
| Idle CPU, % | 0.494 | 0.490 | 0.603 | +0.11 pp |
| Start and exit / window / FM ready, ms | 5.385 / 12.409 / 52.663 | 5.444 / 12.461 / 52.770 | 6.237 / 11.510 / 50.809 | +15 / −8 / −4 % |
| Create, paint and close, ms | 3.882 | 3.876 | 3.288 | −15 % |
| Post / cross-process send, µs | 44.3 / 93.5 | 44.3 / 93.0 | 46.4 / 98.8 | +5 / +6 % |
| Open / list / small file, µs | 307 / 2999 / 826 | 308 / 2997 / 829 | 335 / 2861 / 892 | +9 / −5 / +8 % |
| Write / read 256 KiB, ms | 10.450 / 7.372 | 10.468 / 7.373 | 9.547 / 7.722 | −9 / +5 % |
| Kernel / desktop DLLs, KiB | 614 / 1024 | 614 / 1036 | 767 / 1688 | +25 / +63 % |

The start gives the local series again within about 1 % in every row but
the boot, so the change of QEMU, host and compiler moves nothing else. Full's
own benchmark of `443fa215` on another runner gave the same medians within 1 %
except boot and idle CPU. Against the start `main` crosses the limits for memory, image sizes,
SendMessage, opening a file, the small file and the boot. The reasons are listed with the
[reference of 24 December](#saved-reference-of-24-december-2026). Every row
of the series without `sleep=off` is ahead of Windows 98's.

With the standard `sleep=off` the boot took 3153, 3482 and 3159 ms on the
start and 14910, 5078 and 8066 ms on `main`. Without it the three boots of
a build stay within 2 %. Judge the boot only by
`boot_without_sleep_off` in both files. In the standard series one window
sample of `main` was 4.103 ms (the others 3.267 and 3.288).

DISKBG at 1 MiB/s, median / worst of three:

| Workload | Start: ms | 10 ms timer late, ms | Worker, % | `443fa215`: ms | Late | Worker |
|---|---:|---:|---:|---:|---:|---:|
| ReadFile 4 KiB | 1997 / 1999 | 24 / 34 | 91 | 2010 / 2010 | 1 / 8 | 96 |
| ReadFile 64 KiB | 1989 / 1994 | 17 / 32 | 94 | 1965 / 1965 | 1 / 3 | 97 |
| ReadFile 256 KiB | 1947 / 1958 | 7 / 11 | 94 | 1966 / 1967 | 1 / 1 | 96 |
| _lread 4 KiB | 1968 / 1973 | 9 / 11 | 92 | 1978 / 1979 | 1 / 1 | 96 |
| _hread 64 KiB | 1971 / 1979 | 16 / 26 | 93 | 1985 / 1985 | 1 / 3 | 96 |
| CopyFileA | 3998 / 3999 | 37 / 41 | 49 | 2117 / 2117 | 3 / 3 | 96 |

The 4 MiB read delivered 1049 KiB/s on the start and 1050 on `main`. The
2 MiB write returned after 1629 and 4 ms: `main` writes back in the
background. With `DISKWAIT=OFF` both let the others run less, as
expected. Those samples are in the files.

For the worker's share alone DISKBG ran with `ICOUNT=5` and a QEMU
without `sleep=off`. With `sleep=off` the start failed with `DISKBG FAIL create`
on all six boots, while `main` passed: a disk that stays silent on the skipping
clock is what [#613](https://github.com/Ultrarr/win98rw/pull/613) made the kernel
survive. The files hold the runs without it. The share
was 97 to 98 % for every read on both builds and 86 % on the start against 96 % on
`main` for CopyFileA. The elapsed times of this mode are no throughput.

WAITPROB, median / worst in ms (`wait-slow`, 1 MiB/s):

| Interval | Start: elapsed | Longest peer gap | `443fa215`: elapsed | Longest peer gap |
|---|---:|---:|---:|---:|
| Write 2 MiB | 1131 / 1140 | 1131 / 1140 | 4 / 4 | 4 / 4 |
| Flush 2 MiB | 195 / 247 | 195 / 238 | 1943 / 2035 | 4 / 5 |
| Flush 32 KiB | 3 / 3 | 3 / 3 | 2 / 275 | 2 / 4 |
| Read and parse INI | 182 / 184 | 6 / 6 | 107 / 107 | 7 / 7 |
| 100 further loads and unloads | 28 / 28 | 13 / 13 | 40 / 41 | 21 / 22 |
| Attach with Sleep(100) | 107 / 110 | 2 / 2 | 102 / 105 | 2 / 2 |

- **Write and flush.** The peer stood still for over a second on the start
  and at most 5 ms on `main`. Together the two calls take longer
  there, 1947 against 1335 ms, which is the drive's limit of 1 MiB/s. The start got its
  2 MiB through faster than the limit, probably because QEMU's throttle lets
  a burst pass. Without the limit (`wait-fast`) `main` takes 50 ms and the start 119.
- **A small flush** took 275, 125 and 151 ms once in each of the three
  profiles on `main`, with a peer gap of at most 4 ms. The start had 8 ms at worst.
  Only the caller waits. The time is the [host's](#the-host-behind-a-flush), not the system's,
  and so are the 197 ms of a large flush in `wait-plain`.
- **Loading a DLL again** takes 0.40 ms against 0.28, and the longest gap
  grew from 13 to 21 ms. It is the same in all four profiles. Both are far
  below the 169 and 27 ms of the local series, so compare this row only within
  the pinned series.
- **INI after displacing the cache** (`wait-cold`): 299 / 353 ms against
  380 / 381, gap 31 / 32 against 26 / 26.
- **Memory.** MEMCHECK was identical in all three boots of a build. The
  start had 15264 KiB at the lowest and 15384 after the tenth close, 4 KiB less
  than the local series. `main` had 14704 and 14840. Neither loses memory
  from cycle to cycle.

**Compatibility.** `REPEAT=3 TEST_GROUPS=main` on the plain 486 with 20 MiB
passed 3/3 on both builds: all log checks, the recorded sound, the kernel's log file and
`fsck.fat`, with the expected watchdog action only. The start's test disk
came from the same build as the timings ([run](https://github.com/Ultrarr/win98rw/actions/runs/51678353856)).
So the failures of FSTEST, DOSPRMPT, GUITEST and the sound tests on the
[local mixed disk](#compatibility-on-plain-486) do not occur on a fully
rebuilt one. `443fa215` ran [three boots](https://github.com/Ultrarr/win98rw/actions/runs/51678346348)
and [Full](https://github.com/Ultrarr/win98rw/actions/runs/51678249740): all three builds, every group and
Wine's 124 tests passed. [Full on `ce08798`](https://github.com/Ultrarr/win98rw/actions/runs/51114044458)
had passed every guest group too but failed 3 of the 124 Wine tests, a
state of that revision. The 86Box checks and the NFS II SE race below do not
depend on QEMU and were not repeated.

### The host behind a flush

`FlushFileBuffers` ends with a FLUSH CACHE to the drive. QEMU answers it
only after `fdatasync` on the image, which on a host that is writing something else waits for
that too. The I09 job had unpacked both builds just before, and its four long flushes
fell between 22:39 and 22:40, one to two minutes later. So the pauses of 125 to 275 ms are the host's.
Checked on 24 December 2026.

GitHub's runner and the pinned QEMU, 79 boots of `WAITPROBE=1 DISKBG_BPS=0` on the
486 with TSC, with `fdatasync` timed in the QEMU process and files of 200 MB written beside it
([run](https://github.com/Ultrarr/win98rw/actions/runs/51689857132)). Flush of 32 KiB, ms:

| Host | Build, drive | Boots | Median | Longest | Over 50 |
|---|---|---:|---:|---:|---:|
| Writing | `main` | 28 | 8.5 | 233 | 12 |
| Writing | Start | 28 | 8.5 | 167 | 13 |
| Writing | `main`, drive ignores FLUSH CACHE | 14 | 4.5 | 5 | 0 |
| Quiet | `main` | 3 | 4 | 6 | 0 |
| Quiet | Start | 3 | 3 | 4 | 0 |
| Quiet | `main`, drive ignores FLUSH CACHE | 3 | 4 | 4 | 0 |

- **Each long flush is one `fdatasync`.** On `main` the guest's time was the host's
  plus 3 to 8 ms in all 31 boots. Whenever `fdatasync` took under 5 ms, the flush took at most 7. The flush of 2 MiB
  went from 44 to 162–258 ms in the same way.
- **The starting point is no better.** Its samples in I09 came out quick by chance.
  Its clock lost time while the kernel waited ([#568](https://github.com/Ultrarr/win98rw/pull/568)), so it shows less than the host took.
- **A quiet host** gave no long flush in [46 boots](https://github.com/Ultrarr/win98rw/actions/runs/51688463731), 11 ms at worst.
- **300 flushes in one boot** on another busy host, QEMU 8.2.2, two VMs at once: up to 86 ms with
  `fdatasync` up to 82 ms, and 12 ms at worst in the VM whose drive ignores FLUSH CACHE. Three VMs on a quiet host: 900
  flushes, 10 ms at worst.
- **Windows 98 SE** (QuickInstall micro, the same probe, plain 486, 20 MiB) sent no FLUSH CACHE in
  a boot with 20 small flushes, so the host never holds it up. With `fdatasync` slowed to
  200 ms, win98rw took 199 to 205 ms for each of its 20 flushes. SE took 19 to 251 ms, and 16 to 216 without the
  delay: that is its own start-up, during which the probe runs. SE leaves the data in the drive's cache,
  where a power cut loses it. win98rw keeps the command.

[diskbg.sh](testing/win32.md#replaying-the-stage-0-probes), `cdpage.sh` and `wndgap.sh` now give QEMU their copy of the disk with
`cache=unsafe`: the guest sends the same commands and QEMU answers FLUSH CACHE at once.
`flushgap.sh` and `loadgap.sh` were never affected, as `faultdisk.py` does not write
out either, and neither was `bench.sh`, whose changes go to a temporary overlay. The delays of
[request 7](#h02b-request-7) are not explained by this: that is a write
without a FLUSH CACHE.

### I09 on 86Box

[Boot and mode checks](bench/i09-box.json) used the
[Libretto 20CT stand-in](testing/gd5429.md), 86Box SDL build 11669,
Am486DX4/75, 20 MiB, GD5429 VLB with 1 MiB. The small desktop disk
booted with banked VBE 1.2 at 640×480×8. W32PROBE /D reported
2468 ms on the guest clock at entry and 14612 KiB free out of 20480
after ten seconds. There is no TSC. Do not compare this value to
power-on time under QEMU. The first host capture timed out waiting
for a debug port absent from that build. Its complete PROBE.TXT was
identical to the repeat with E9 logging.

The separate test disk installs DXCIRRUS.INF for `*PNP0914` before
cloning the installed volume for two fresh boots. In the first pair
all three DISPCHK cases passed on both paths. VBE produced the
expected HAL refusal. The driver mapped VFlatD at b8272000 but also
refused HALTEST 10, with no DirectDraw HAL. The local installation
was in `C:\SYSTEM` while GetSystemDirectoryA defaulted to
`C:\WINDOWS\SYSTEM`. In the repeat with `SET WINDIR=C:` on both
copies, the driver passed all 75 HAL checks and returned from
8 to 16 to 8 bpp with the same primary at b8272000. DISPCHK passed
/I, /D and /D /8 on both paths. The banked desktop still had no
driver HAL and refused HALTEST 10 as expected. The emulator,
binaries and installed driver files did not change between pairs.

The H02b default build repeated the installation and both display
boots on fresh copies. All six DISPCHK runs matched the corrected
I09 control. The installed driver passed 75 HAL checks with the
same primary and mode return. VBE again refused HALTEST 10. This
was a functional run during a separate i486 build. No timing from
these three boots enters the performance results.

The KFS capacity check repeated all three boots. The six DISPCHK
cases and 75 driver HAL checks matched I09 and H02b. The 8/16/8
mode change retained the same primary address. Banked VBE returned
the expected missing-driver refusal.

The shared FATFSD and KFS check matched all three boots again.
The driver passed all 75 HAL checks. DISPCHK passed all six checks
across the two paths. VBE refused HALTEST 10 as in I09.

### I09 game control

The [NFS II SE samples](bench/i09-games.json) use the same [two
windows](#nfs-ii-se-on-the-86box-gd5429) as the earlier game test.
This series uses SDL build 11669 and the I09 disk with the corrected
system directory. On a private copy the historical DDRAP counter
records primary Unlocks. BENCHCTL selected START once on each path.
Both windows are from the same stationary race per configuration.
The guest clocks, interval checks, primary addresses and Lock/Unlock
totals were checked on the final FPS.LOG. These rates measure surface
updates, not displayed frames.

| Window | Banked VBE | Cirrus with VFlatD | Difference |
|---|---:|---:|---:|
| +12 s | 622 / 59.252 s = 10.498/s | 918 / 59.145 s = 15.521/s | +47.86% |
| +80 s | 644 / 59.356 s = 10.850/s | 954 / 59.496 s = 16.035/s | +47.79% |

Compare later builds within each column. These numbers do not
establish a speed difference against Windows 98 SE or physical hardware.

The H02b default repeated both paths on the Am486DX4/75. The
driver installation, game files and counter were unchanged. Each
capture had one START. The comparison uses each window's duration.

| Path and offset | Updates | Seconds | Per second | vs I09 | vs H02a |
|---|---:|---:|---:|---:|---:|
| Cirrus +12 s | 918 | 59.137 | 15.523 | +0.014% | −0.003% |
| Cirrus +80 s | 954 | 59.485 | 16.038 | +0.018% | 0.000% |
| VBE +12 s | 626 | 59.937 | 10.444 | −0.507% | −0.474% |
| VBE +80 s | 644 | 59.427 | 10.837 | −0.119% | −0.086% |

All four counts matched the optional H02b trial. The first VBE
window recorded four more updates than I09 and H02a over a longer
interval. The other three counts matched both controls. There is
one stationary race per path in this build.

The KFS capacity check used the same binaries except for W98RW.SYS,
and the same two intervals in one stationary race per path. The
four counts matched H02b default. The largest difference from that
build came from the duration of the first VBE sample.

| Path and offset | Updates | Seconds | Per second | vs I09 | vs H02b default |
|---|---:|---:|---:|---:|---:|
| Cirrus +12 s | 918 | 59.125 | 15.526 | +0.034% | +0.020% |
| Cirrus +80 s | 954 | 59.489 | 16.037 | +0.012% | −0.007% |
| VBE +12 s | 626 | 59.418 | 10.536 | +0.362% | +0.873% |
| VBE +80 s | 644 | 59.417 | 10.839 | −0.103% | +0.017% |

The shared check repeated the same two modes. The first Cirrus
boot overlapped preparation of a separate diagnostic build on the
host. No other guest ran alongside either capture. The later VBE
window had nine fewer updates over a shorter interval than KFS.
The rate changed by +0.011%. Keep the single race per mode as a
compatibility check.

| Path and offset | Updates | Seconds | Per second | vs I09 | vs KFS check |
|---|---:|---:|---:|---:|---:|
| Cirrus +12 s | 918 | 59.069 | 15.541 | +0.129% | +0.095% |
| Cirrus +80 s | 954 | 59.472 | 16.041 | +0.040% | +0.029% |
| VBE +12 s | 626 | 59.944 | 10.443 | −0.519% | −0.877% |
| VBE +80 s | 635 | 58.580 | 10.840 | −0.091% | +0.011% |

### File integrity and progress

The [extra controls](testing/win32.md#focused-file-controls) use plain
QEMU 486, 20 MiB. They stay outside the main suite while they expose
known failures. See the [log excerpts and hashes](bench/h02-486.json).
The initial QEMU run omitted DONE.COM and timed out after printing
the error. The scored runs include DONE.COM. Host-side text evidence
for these runs and the serial, memory, desktop and display checks
is under `build/i09-ce08798/i09-followup.zip`.

- The reference closed a replacement handle after the first 32768 bytes
  of a profile read. INIRACE received the default string and preserved
  last error 74565, but querying the replacement position returned error
  6. A diagnostic build holding the original open across the read
  left the replacement at position zero. Injecting error 31 after
  511 bytes of the second request left the original at byte 33279.
  These results repeated on three fresh disks per build.
  The observed default was seven characters in all fault runs.
- **Rejected wait experiment.** On three alternating pairs the cold
  INI lookup took 180/187/175 ms on the original and 313/338/386 ms
  with the additional disk wait. Median worst peer gap fell from
  7 to 4 ms, but the worst gap rose from 8 to 9 ms and timer
  lateness reached 20 ms. Median elapsed time rose 88%. The kernel
  handle comparison also failed when a duplicate of the same open
  was put back into the slot. Do not enable that path.
- **Handle lifetime fix.** KERNEL32 records the internal
  handle on the reading thread. Closing it clears the record before
  another transfer. There is no additional wait. A different file,
  a duplicate of the original and reopening without a spare reference
  all exposed premature close on the reference. The guarded build
  left each replacement open, returned the default and preserved the
  last error. With the read fault, the original stopped at 33279.
  In the [extended series](bench/h02a-guard.json), closing the input
  during both WritePrivateProfileStringA and WritePrivateProfileSectionA
  made the parent report success and replace 524307 bytes with 24.
  The fix returned FALSE with error 6 on both calls. A separate FAT16
  read verified the entire original byte sequence after each run and
  verified the second file was unchanged. The fault injection ran on
  a diagnostic kernel. The other five cases ran on release builds.
  See the [release comparison](#h02a-desktop-and-compatibility).
- The 64 separate writes completed with exact counts. The other open
  saw no complete read until the writer had published the entire 2 MiB.
  This fails the progress control. The flushed file passed an independent
  reopen and all 2097152 bytes and EOF matched after reboot. On a
  separate nearly full FAT16 copy, 33279 bytes of a 65536-byte request
  were committed. A one-byte append committed zero. Both calls returned
  error 112. After verification and deletion the free count recovered.
  Linux `fsck.fat -nv` passed on all three post-run partitions.

### H02a desktop and compatibility

The [measurements and hashes](bench/h02a-guard.json) cover QEMU
486 with 20 MiB. The change adds 512 bytes to KERNEL32.DLL on disk.
The loaded image still occupies 299008 bytes at 0xbff70000.
All 571 exported names and ordinals match. Neither image imports
another DLL. W98RW.SYS matches the
I09 kernel byte for byte. The desktop controls use the refreshed
DOSPRMPT disk, without tracing or concurrent guest runs.

| Boot to StartUp, ms | Pair 1 | Pair 2 | Pair 3 | Median | Worst |
|---|---:|---:|---:|---:|---:|
| Parent | 4139.440 | 2740.410 | 2728.540 | 2740.410 | 4139.440 |
| H02a | 2817.127 | 2739.939 | 2927.737 | 2817.127 | 2927.737 |

The median was 4.24% above [I09](bench/i09-486.json), 1.85% below
the [previous series](bench/i09-paired.json) and 2.80% above the
interleaved parent. No median crossed a threshold. Parent run 1
crossed both limits and H02a run 3 crossed the I09 limit for boot.
All other rows passed each time. No new SE loss appeared. Retain
both outliers. The same disk images gave these repeat results.

| Boot to StartUp, ms | Pair 1 | Pair 2 | Pair 3 | Median | Worst |
|---|---:|---:|---:|---:|---:|
| Parent repeat | 3486.167 | 3125.528 | 2926.333 | 3125.528 | 3486.167 |
| H02a repeat | 5409.417 | 2702.890 | 2871.184 | 2871.184 | 5409.417 |

The repeat failed the fixed boot limit (+6.24%). Its median was within
1 ms of the previous series and 8.14% below the interleaved control.
Each parent repeat also exceeded the I09 boot limit. The largest H02a
sample started the probe at GetTickCount 2917 ms, compared with 438
and 599 ms for the two subsequent runs. The spread therefore includes
time after the guest clock starts. Keep boot open. The other 16
medians passed against all three references and there was no new
loss against SE. See `repeat` in the same JSON.

On [86Box](bench/i09-box.json), installation and the two boots
on Am486DX4/75 matched I09. Both modes passed DISPCHK. The driver
passed all 75 HAL checks and restored 8 bpp after the 16 bpp switch,
with the same primary address 0xb8272000. VBE again refused the
driver-only HAL case at check 10.

The [game control](bench/i09-games.json) repeated the two I09 races.
At +12 and +80 s the Cirrus path counted 918 and 954 primary Unlocks,
or 15.524 and 16.038/s. Banked VBE counted 622 and 644, or 10.494
and 10.846/s. Each count matched the corresponding I09 window.
Rates differed by less than 0.04% on both paths. One race per path
cannot establish the run-to-run spread. The local text logs and
manifest are in `build/i09-ce08798/h02a-evidence.zip`.

On QEMU desktop memory stayed at 5012 KiB used and 15468 KiB free.
Idle CPU was 0.479% (worst 0.532%) against 0.494% on I09 and
0.489% in the previous series. Reading 256 KiB took 7.381 ms
against 7.372 ms on both references. Writing took 10.451 ms
against 10.450 ms. FM readiness was unchanged at 52.663 ms
by median.

On three additional plain 486 boots, MEMCHECK reported 15476 KiB
free after ten idle seconds and 15364 KiB after warming up. Across
30 measured FM launches the minimum was 15268 KiB and each series
ended at 15388 KiB. All four values match the previous build.

Each main guest reached `ALL TESTS DONE` (197.53, 203.48 and
201.50 s of host time). All 140 log checks, both DirectSound runs,
the WAV and kernel log checks, the expected watchdog sequence and
the FAT16 walk passed on all three disks. W32TEST, CONTEST,
DBGTEST (88 checks) and W16TEST passed each time, with exactly
two expected W16FAIL LibMain refusals. Read-only `fsck.fat -nv`
also returned zero for each partition. These are the same local
[serial controls](#serial-compatibility-controls), with the same
extended timeout and fixture limitations.

On the throttled IDE profile the displaced INI lookup took 183 ms
on the interleaved control and 178 ms on H02a by median (worst 188
and 181 ms). Both median maximum peer gaps were 5 ms. Worst gaps
were 5 and 7 ms. The [earlier cold reference](bench/i09-followup.json)
had a 16 ms median gap. A faster peer on both sides of this pair
does not establish a gain from the fix. The separate 2 MiB write
still starved the peer for 563 and 566 ms by median (worst 565
and 603 ms). Both medians exceeded the earlier cold control of
369 ms. Compare these guest-clock intervals separately from the
calibrated DISKBG measurements.

With disk waits enabled, [DISKBG on H02a](bench/h02a-disk.json)
read 4 MiB at 1048 KiB/s
on each run. The interleaved parent read at 1047, 1039 and 1047
KiB/s and the I09 median was 1038. For a 2 MiB write in 64 KiB
calls the medians were 1633, 1631 and 1671 ms respectively.
DISKBG calibrates the TSC once. Its background work lasts four
seconds before the explicit flush. WAITPROB uses GetTickCount
and flushes after a brief sampling pause. The write times from
these two tests are not interchangeable.

For 64 KiB reads the H02a timer was late by up to 136, 47 and 55 ms,
against 57, 37 and 52 ms in the alternating controls. The I09
range was 69–109 ms. Repeat the paired runs to check the 136 ms peak.

For 4 KiB ReadFile calls H02a's median maximum 10 ms timer lateness was
59 ms with disk waits and 1994 ms with `DISKWAIT=OFF`. The corresponding
parent values were 66 and 1981 ms. I09 recorded 108 and 2015 ms.
With waits off, the 4 MiB read median was 1048 KiB/s on both builds
and the 2 MiB write took 1632 ms against the parent's 1633 ms.
CopyFileA took 4100 ms with waits and 4116 ms without on H02a,
compared with 4065 and 4281 ms on the parent. Judge CPU shares
only with the separate instruction-counted controls.

In a single `shift=5,sleep=off` pair with and without disk waits,
H02a's background worker reached 92%, 97% and 97% of its idle rate
for 4, 64 and 256 KiB reads, 97% for `_lread`, 98% for `_hread` and
38% during CopyFileA. With waits disabled all six values were zero.
I09 recorded 67% during CopyFileA with waits. Repeat with an interleaved
parent before attributing the difference to H02a. The emulated IDE
and the instruction counter advance on different clocks.

### H02b interleaved disk comparison

Three [sets of uninstrumented DISKBG runs](bench/h02b-disk.json)
used the same IDE limit of 1 MiB/s. Each set started with the parent
of H02a, then H02a and finally the combined count, handle and post-drain
trial. Values are median / worst. Use maximum time or minimum throughput
for the worst sample. The first two columns are frozen measurements.

| Metric | I09 | Previous H02a | Parent | H02a repeat | Combined |
|---|---:|---:|---:|---:|---:|
| Write 2 MiB, ms | 1671 / 1676 | 1633 / 1635 | 1631 / 1634 | 1632 / 1632 | 1634 / 1636 |
| Read 4 MiB, KiB/s | 1038 / 991 | 1048 / 1048 | 1048 / 1047 | 1048 / 1047 | 1048 / 1047 |
| 64 KiB read timer lateness, ms | 78 / 109 | 55 / 136 | 53 / 56 | 59 / 90 | 54 / 55 |
| CopyFileA, ms | 4048 / 7322 | 4100 / 4222 | 4126 / 4348 | 3980 / 4032 | 4024 / 4269 |
| CopyFileA timer lateness, ms | 76 / 300 | 63 / 73 | 62 / 73 | 57 / 62 | 70 / 127 |

The 136 ms read peak did not recur. Median copy time differed from
the interleaved H02a by 1.1%. Keep the 127 ms peak in the last copy
under review. It exceeded both H02a series. No throughput conclusion
about the instruction-counted profile follows from these times.

The same three builds then ran three times each with `-icount
shift=5,sleep=off`. The worker's share of its idle rate during
CopyFileA was 43/38/40% on the unchanged I09 disk, 40/43/42% on
H02a and 38/43/40% on the combined trial, in run order. The original
67% sample used the same disk SHA-256, guest settings and command
options. The idle loop took 3741 rounds per 100 ms in that sample
and the first repeat, yet the guest saw 1701 and 23882 ms for the
same copy. The host times for the entire boots were 216.77 and
77.19 seconds respectively. The disk limit runs on a different
clock from the instruction counter. The original CPU share did
not reproduce even on the unchanged image. Keep both series.
The last 28.25 s of the third combined boot overlapped the start
of the 86Box display job. Exclude that boot from the serial check.
The table retains all three samples for each build.

| Worker rate, median / minimum (%) | I09 repeat | H02a repeat | Combined |
|---|---:|---:|---:|
| ReadFile, 4 KiB | 94 / 94 | 95 / 95 | 92 / 90 |
| ReadFile, 64 KiB | 98 / 97 | 96 / 95 | 97 / 95 |
| ReadFile, 256 KiB | 98 / 98 | 98 / 98 | 98 / 97 |
| _lread, 4 KiB | 97 / 97 | 93 / 92 | 97 / 95 |
| _hread, 64 KiB | 97 / 97 | 97 / 96 | 98 / 95 |
| CopyFileA | 40 / 38 | 42 / 40 | 40 / 38 |

The [isolated comparison](bench/h02b-coop-serial.json) substitutes a
reversed fourth triple for the third on all three builds. The worker
ran at 39 / 38% (median / minimum) of idle on the original disk,
43 / 40% on H02a and 42 / 38% on the combined trial during CopyFileA.
These percentages use the background loop's own sampling interval.
They are not a CPU utilization measurement from the scheduler.

Three more pairs without instruction counting reversed the order
for pairs one and three. For H02a and the combined trial the
2 MiB write medians were both 1632 ms and the 4 MiB reads reached
1048 and 1047 KiB/s. CopyFileA took 4153 / 4227 and 4323 / 4385 ms
(median / worst), an increase of 4.1% by median. Its timer lateness
was 52 / 67 and 72 / 72 ms. The earlier 127 ms peak did not recur.
Keep the increase in copy latency under review. Compare the same
workload with the count and lifetime corrections alone.

The [86Box display tests](bench/i09-box.json) on the combined
trial matched the reference installation, mode returns, 75 HAL
checks and banked VBE refusal. The first [game runs](bench/i09-games.json)
matched H02a's 918 and 954 primary Unlocks on Cirrus. VBE had
626 against 622 in the early window and 644 on both builds in the
late window. The largest absolute rate difference against
either reference was 0.389%. Those 86Box jobs overlapped QEMU.
Keep these as functional controls. The isolated repeat (coop2 in the
same JSON) gave identical interval boundaries and counts on both
paths. Both boots on the emulated Am486DX4/75 with 20 MiB entered
the race once and covered the full late window.

| Interval | Path | Updates/s | Change vs I09 | Change vs H02a |
|---|---|---:|---:|---:|
| +12 s | Cirrus | 15.523 | +0.014% | −0.003% |
| +12 s | VBE | 10.535 | +0.355% | +0.389% |
| +80 s | Cirrus | 16.037 | +0.012% | −0.007% |
| +80 s | VBE | 10.844 | −0.057% | −0.024% |

These are primary surface updates in a stationary race. Keep display
checks and frame presentation separate from this counter.

### H02b disk control without read waits

With DISKWAIT=OFF the [same cold disk protocol](bench/h02b-disk.json)
ran H02a then the combined build three times each. The two left columns
are the frozen I09 and H02a series. Values are median / worst with
icount off. Each RDBG transfer returned 2 MiB.

| Metric | I09 | Previous H02a | H02a repeat | Combined |
|---|---:|---:|---:|---:|
| Write 2 MiB, ms | 1737 / 1739 | 1632 / 1642 | 1633 / 1636 | 1633 / 1636 |
| Read 4 MiB, KiB/s | 1028 / 692 | 1048 / 1048 | 1048 / 1048 | 1048 / 1048 |
| ReadFile, 256 KiB chunks, ms | 2682 / 3590 | 1998 / 2225 | 1911 / 2060 | 2244 / 2309 |
| ReadFile, 4 KiB timer lateness, ms | 2015 / 2138 | 1994 / 1995 | 1991 / 1994 | 1966 / 1984 |
| CopyFileA, ms | 4792 / 5377 | 4116 / 4198 | 4205 / 4209 | 4674 / 4727 |
| CopyFileA timer lateness, ms | 160 / 199 | 61 / 74 | 65 / 74 | 72 / 75 |

The two slower medians exceed the interleaved H02a results by 17.4%
for 256 KiB reads and 11.2% for copies. Both also exceed the previous
H02a medians. Copy times on the combined build were 4674, 4727 and
3930 ms. The idle calibration ranged from 35250 to 56507 rounds per
100 ms across the six boots. Check run order and the default build
before attributing the difference to the optional pass. The worker
rate from these elapsed-time runs is unsuitable for CPU comparisons.

With icount shift 5, the single DISKWAIT=OFF sample per build gave
0% at the displayed precision for all five read cases on H02a and the
combined build. CopyFileA gave 1% and 0% respectively. Both background
write samples gave 99%. Retain these as controls for the wait path.

### H02b four-way read repeat

[Another 12 boots](bench/h02b-off-repeat.json) varied the order of
the four builds. The images had identical DISKBG.EXE and AUTOEXEC.BAT.
Each used DISKWAIT=OFF, 486 with TSC, 20 MiB, 1 MiB/s IDE and no
icount. No second VM or compiler ran during the timed series.

| Build | 256 KiB read times, ms | Median | CopyFileA times, ms | Median |
|---|---|---:|---|---:|
| I09, unchanged disk | 2196, 1994, 1914 | 1994 | 4093, 4644, 4508 | 4508 |
| H02a | 1910, 2074, 2533 | 2074 | 3995, 4402, 4256 | 4256 |
| H02b default | 1928, 2204, 1911 | 1928 | 3923, 4342, 4129 | 4129 |
| H02b with K32_WRITE_PASS | 2284, 2227, 1910 | 2227 | 3976, 3941, 4084 | 3976 |

For the default build both medians were below the interleaved H02a.
Relative to the earlier frozen H02a they changed by −3.5% and +0.3%.
Peak timer lateness was 58 ms on the 256 KiB reads and 72 ms on
copies, against 80 and 95 ms for the interleaved H02a. All four
builds read the separate 4 MiB file at a median 1048 KiB/s.

The optional build's copy slowdown did not repeat. Its 256 KiB
read median still exceeded the interleaved H02a by 7.4%, with
paired differences of +374, +153 and −623 ms. The unmodified H02a
control now spans the entire optional series. Keep the first series
and investigate where the additional time goes. The optional pass
is in WriteFile. A direct read already hands off seven times per
256 KiB on each build, even with disk waits disabled.

### H02b time inside file calls and switches

[Nine diagnostic boots](bench/h02b-segments.json) repeated the
256 KiB case with DISKWAIT off, 20 MiB, 486 with TSC, IDE at 1 MiB/s
and no icount. Alternate H02b optional, H02a, H02b default, then
the reverse, then H02a, optional, default. Time each kernel file
call and each existing voluntary switch in KERNEL32 separately.
The switch interval includes any time other threads run before the
caller returns. The file call includes both processing and I/O.

| Read 2 MiB, ms | Round 1 | Round 2 | Round 3 | Median |
|---|---:|---:|---:|---:|
| H02a | 1914 | 2351 | 2013 | 2013 |
| Default | 2095 | 2060 | 2165 | 2095 |
| Optional | 1925 | 2341 | 1918 | 1925 |

All nine reads made 64 kernel calls and 56 passes. Each of the eight
256 KiB requests comprised eight calls and seven passes. In round
two the three builds spent 259–295 ms in file calls and 1795–2067 ms
inside the passes. In round one the ranges were 972–1363 ms and
558–937 ms. The separate 4 MiB control read finished in 3903–3908 ms
and spent 0.434–1.214 ms inside its 112 passes.

The earlier 7.4% slowdown of the optional build did not repeat.
Its paired differences from H02a were +11, −10 and −95 ms. Its
median copy time was 4206 ms against 4213 on H02a, but one copy
took 4845 ms. The default read median was 4.1% above H02a and its
copy median was 4062 ms. Keep these diagnostic results separate
from the [uninstrumented observations](#h02b-four-way-read-repeat).
A lower time in the kernel alone need not shorten the full transfer.

### H02b main group on plain 486

The [combined build](bench/h02b-combined.json) with K32_WRITE_PASS
ran the main group on three separate copies of the 20 MiB 486
fixture. The kernel and KERNEL32 matched a rebuild from the working
tree byte for byte. Each run matched the 140 log checks and the
input sequence used on I09 and H02a. The only watchdog action was
the intentional stuck thread and its termination in GUITEST.
W32TEST, CONTEST, DBGTEST, FSTEST, SWAPTEST, W16TEST and the
other main controls passed. All three kernel logs and the recorded
audio passed their checkers. The recordings lasted 41.232, 39.393
and 38.317 s. The three read-only FAT checks returned zero with
29721 clusters in use each time. These runs used the local I09
test disk. The unfiltered CI matrix is still open.

### H02b desktop repeat

[Four builds](bench/h02b-combined.json) alternated across three rounds
on the 486 with 20 MiB, snapshots, TSC and icount shift 5.
The order was I09, refreshed disk, H02a, combined, then the reverse,
then H02a, combined, I09, refreshed disk.

| Boot to StartUp, ms | Round 1 | Round 2 | Round 3 | Median |
|---|---:|---:|---:|---:|
| I09 | 3650.994 | 2748.781 | 2711.042 | 2748.781 |
| Refreshed disk | 3005.681 | 2921.201 | 2970.247 | 2970.247 |
| H02a | 2706.112 | 2750.547 | 2972.369 | 2750.547 |
| H02b with K32_WRITE_PASS | 3542.343 | 2724.148 | 2815.598 | 2815.598 |

The combined build passed all median limits against fixed I09, the
previous H02a series and the interleaved H02a control. All 17 metrics
were present. Free RAM is reported without a strict threshold. Free desktop RAM was 15468 KiB,
idle CPU 0.493%, FM ready time 52.657 ms and file write time 10.510 ms.
No run lost a comparison with Windows 98 SE. Combined round 1 and
H02a round 3 exceeded both boot thresholds. I09 itself exceeded the
fixed boot limit once and the refreshed disk exceeded it three times.

[StartUp samples grouped by disk](bench/i09-boot.json) show a spread
even within the same image. On the refreshed disk, 15 samples span
2704.608–5804.697 ms from power-on. GetTickCount at entry ranges from
437 to 3484 ms. These clocks have different starting points. The spread
extends into the running guest. This comparison cannot identify which
operation caused it. Retain all observations and keep boot open.

Three further plain 486 boots of MEMCHECK matched the
[refreshed disk](#memory-during-fm-restarts) and H02a. Each had
15476 KiB free at idle, 15364 after warm-up, a minimum of 15268
during ten FM launches and 15388 after every close. All 30 readings
after close were identical. There was no accumulated loss over
these cycles. The idle-to-close difference remains 88 KiB.

### H02b default compatibility

The [default build](bench/h02b-safe.json) repeated the main group on
three separate copies of the local 20 MiB disk with plain QEMU 486.
Each boot used the I09 and H02a input sequence and passed all 140
checks. W32TEST, CONTEST, DBGTEST and W16TEST each reported one pass
per boot. Both expected LibMain refusals occurred each time. Only the
intentional GUITEST watchdog fired. All kernel logs and all three
audio captures (39.507, 42.983 and 39.625 s) passed. Read-only
fsck.fat returned zero on all three disks, each with 29721 clusters
in use.

The default and optional KERNEL32 builds matched the original and
H02a for all 571 export names and ordinals, i386, base 0xbff70000,
299008 bytes of mapped image and no imports. These checks cover the
local main group. The full Linux CI and remaining Wine entries are open.

### H02b default desktop and memory

In this [four-way repeat](bench/h02b-safe.json) all 12 snapshots
used 20 MiB, QEMU 486 with TSC, Cirrus and icount shift 5. The order
was I09, H02a, default, optional, then the reverse, then H02a,
optional, I09, default. The default is the H02b file correction
without the post-drain pass.

| Power-on to StartUp, virtual ms | Round 1 | Round 2 | Round 3 | Median |
|---|---:|---:|---:|---:|
| I09 | 3981.642 | 2983.789 | 2968.675 | 2983.789 |
| H02a | 2869.902 | 2915.469 | 2871.729 | 2871.729 |
| H02b default | 2869.585 | 2871.809 | 2922.093 | 2871.809 |
| H02b with K32_WRITE_PASS | 3149.407 | 2871.132 | 2871.740 | 2871.740 |

All 12 exceeded the fixed boot limit. The default median was 6.26%
above the original 2702.643 ms and 0.080 ms above the interleaved
H02a median. All three default boots passed the previous H02a
limits. All four builds passed the other threshold checks. There
were no losses against the historical SE column. Default median
and worst idle CPU were 0.497% and 0.514%. The corresponding values
were identical for FM ready (52.657 ms), 256 KiB write (10.488 ms),
read (7.375 ms) and free desktop RAM (15468 KiB).

Replaying all [48 saved desktop logs](bench/i09-boot.json), including
the original three, reproduced all 17 measurements per boot. The
strict report flagged 30 boots against I09 and 17 against H02a,
all on time to StartUp. Even the unchanged I09 disk ranged from
2696.607 to 3981.642 ms. Keep the original limits and measure the
boot phases before attributing a change to KERNEL32.

Three separate MEMCHECK boots on plain 486 started at 15476 KiB free
and reached 15364 after warm-up. The three minima during ten FM
launches were 15276, 15292 and 15268 KiB. After close, the first
cycle of boot three had 15364 KiB free. All other 29 readings were
15388 KiB, including the last on every boot. The worst minimum and
final free memory matched H02a.

### H02b boot phases

[Six snapshots](bench/h02b-boot-phases.json) used the same diagnostic
kernel, optional H02b KERNEL32 and desktop disk. QEMU 486, TSC, 20 MiB,
Cirrus and icount shift 5 matched the desktop series. The BPH kernel
sampled entry before console setup, ATA initialisation and the elapsed
time inside each wait_req. A marker was emitted for request 1, every
128th request and waits of at least 5 ms. These are diagnostic boots
stopped after W32PROBE reported start time. Keep them out of the
17-metric desktop series.

| Run | StartUp, ms | Kernel marker, ms | Wait 7, ms | First 128 waits, ms | Other time from marker to request 128, ms | Longest wait, ms |
|---|---:|---:|---:|---:|---:|---:|
| 1 | 4141.517 | 2263.531 | 200.867 | 1076.334 | 202.247 | 290.247 |
| 2 | 2818.318 | 2263.163 | 90.653 | 128.587 | 199.489 | 90.653 |
| 3 | 2745.328 | 2256.335 | 36.375 | 65.316 | 198.398 | 36.375 |
| 4 | 2925.952 | 2262.532 | 200.813 | 236.535 | 199.445 | 200.813 |
| 5 | 2743.649 | 2255.514 | 36.322 | 65.272 | 198.144 | 36.322 |
| 6 | 2874.577 | 2263.003 | 145.946 | 183.673 | 199.812 | 145.946 |

Across an equal 128 requests, time in waits varied by 1011.062 ms.
The rest of the interval from the kernel marker varied by 4.103 ms.
Request 7 was the only wait above 5 ms in five snapshots. Run 1
had ten such waits, including the longest at request 35. The polled
part was 0.016 ms in each snapshot. The spread was on the path that
waits for a disk interrupt.

The last sample before StartUp covered 129–201 requests depending
on the boot. Subtracting its cumulative wait time and the kernel
marker from time to StartUp leaves 413.133–423.454 ms. That remainder
includes any waits after the final marker. Wait time includes interrupt
handling and elapsed virtual time while the guest CPU is halted.
This locates the variation on one image. It does not establish the
cause of the interrupt delay or a timing limit on physical hardware.

### H02b boot controls

[Nine diagnostic snapshots](bench/h02b-boot-controls.json) used the
same BPH kernel as above. Only the kernel was replaced on each copy.
The original KERNEL32, W32PROBE and startup commands matched their
source images byte for byte. Each variant ran first, second and last
once. Times in ms are for the same 486 with TSC, 20 MiB and icount
shift 5. The last column excludes the waits over the same 128 requests.

| Source | StartUp median / worst | First 128 waits, in run order | Other time, range |
|---|---:|---|---:|
| I09 | 2737.622 / 2982.573 | 32.241, 62.786, 293.156 | 197.894–199.353 |
| H02a | 2737.983 / 2871.915 | 181.543, 62.822, 29.581 | 197.406–199.774 |
| H02b default | 2748.655 / 2765.145 | 33.118, 74.213, 65.784 | 197.563–199.761 |

In six boots only request 7 reached 5 ms. No request did in the other
three. The slowest was 255.688 ms on I09. Polled waits took 0.016 ms
on all nine. Across these copies, waiting varied by 263.575 ms and
the remaining interval by 2.368 ms. Median StartUp on the default
copy was 11.033 ms above I09 and 10.672 ms above H02a. The largest
delay occurred on the original desktop with the diagnostic kernel.
Keep the fixed release limit.

### H02b request 7

[Nine more boots](bench/h02b-halt.json) repeated the three orders
and desktop copies with an extra counter around each `sti; hlt; cli`
inside wait_req. The BPH kernel relinked without the extra counter
matched the previous binary. In all nine boots request 7 was a PIO
write of sectors 79 and 80. The partition starts at 63, has four
reserved sectors and 44 sectors per FAT. The write falls within
the first FAT. There was one ATA interrupt and no recorded lost
interrupt during each wait.

| Desktop | Request 7, ms in run order | Halt intervals including handlers, ms | Number of halts |
|---|---|---|---|
| I09 | 36.124, 36.348, 200.842 | 34.916, 34.928, 199.700 | 1, 2, 4 |
| H02a | 200.901, 91.122, 146.162 | 199.670, 89.862, 144.777 | 5, 3, 3 |
| H02b default | 36.293, 36.394, 145.930 | 34.914, 34.933, 144.752 | 2, 2, 3 |

The remainder ranged from 1.142 to 1.461 ms. The longest single
halt interval was 54.929 ms. No other request among the first 128
reached 5 ms in this series. These intervals include time inside
interrupt handlers and virtual time advanced by QEMU. They cannot
measure physical disk service time or CPU usage. Do not subtract
them from release boot measurements.

### H02b default write and flush

[Six cold pairs](bench/h02b-safe.json) on QEMU 486 with TSC, 20 MiB
and 1 MiB/s IDE ran without icount. Each probe had three pairs in
order H02a then default, the reverse, then H02a then default.
Use the [dual-clock probe](#checking-the-write-clock) for elapsed
time. The guest tick count lost time while disk requests ran.

| Dual-clock median, ms | I09 | Previous H02a | Paired H02a | Default | Default worst |
|---|---:|---:|---:|---:|---:|
| Maximum peer gap during 2 MiB write | 1631 | 1631 | 1628 | 1628 | 1628 |
| Maximum peer gap during flush | 260 | 252 | 251 | 235 | 259 |
| Write plus flush on the same boot | 1889 | 1883 | 1879 | 1863 | 1887 |
| INI lookup after displacement | 484 | 562 | 603 | 655 | 752 |
| Maximum peer gap during lookup | 33 | 24 | 12 | 12 | 14 |

The peer made no progress during the write or flush on either build.
The three default totals were 1861, 1863 and 1887 ms. Within these
runs the guest clock reported a median of just 544 ms in the write
and 79 ms in the flush. The three separate boots with the original
single-clock probe reported a median total of 620 ms against 638 ms
on H02a. Do not combine the clock series.

The dual-clock lookup took 27 and 149 ms longer than H02a in the
first two pairs and 63 ms less in the third. The median lookup
overran H02a by 8.6% and timer lateness rose from 48 to 59 ms.
The single-clock lookup median was 177 ms against 182 ms on H02a.
The [three-way repeat](#h02b-ini-repeat) reverses the difference.

### H02b INI repeat

[Nine further cold lookups](bench/h02b-ini-repeat.json) ran without
icount. The profiles and probe matched the dual-clock runs above.
The order was I09, H02a, default, then default, I09, H02a, then
H02a, default, I09. Each image ran once in each position. Each
lookup followed displacement by 2 MiB.

| INI lookup, ms | Round 1 | Round 2 | Round 3 | Median | Worst peer gap | Worst timer lateness |
|---|---:|---:|---:|---:|---:|---:|
| I09 | 681 | 714 | 705 | 705 | 15 | 64 |
| H02a | 725 | 507 | 698 | 698 | 14 | 77 |
| Default | 666 | 471 | 508 | 508 | 31 | 51 |

The previous 8.6% median slowdown did not recur. The default
completed the lookup earlier in all three rounds, but its peer gap
reached 31 ms in round two. Keep that observation. The same I09
binary changed from 484 ms by median to 705 ms. Guest tick medians
in these three groups were 164, 164 and 165 ms. Neither series
establishes a repeatable speedup. The default's 2 MiB write gap
remained 1628 ms by median and 1629 ms at worst.

### H02b default disk comparison

The [default build and H02a](bench/h02b-safe-serial.json) used 20 MiB,
QEMU 486 with TSC and IDE at 1 MiB/s. The first two columns are the
fixed references. For each row the last two columns use the same
three rounds. Times are from DISKBG without icount. The off rows
reuse the [four-way repeat](#h02b-four-way-read-repeat). Each new
pair started on its own disk copies.

| Median | I09 | Previous H02a | Paired H02a | Default | Default worst |
|---|---:|---:|---:|---:|---:|
| Read 4 MiB, KiB/s | 1038 | 1048 | 1048 | 1048 | 1048 |
| Write 2 MiB, ms | 1671 | 1633 | 1631 | 1632 | 1633 |
| ReadFile 256 KiB, ms | 2287 | 1919 | 2008 | 1994 | 2179 |
| CopyFileA, ms | 4048 | 4100 | 4173 | 4250 | 4289 |
| ReadFile 4 KiB timer lateness, ms | 108 | 59 | 52 | 73 | 77 |
| ReadFile 64 KiB timer lateness, ms | 78 | 55 | 69 | 62 | 71 |
| _hread 64 KiB timer lateness, ms | 89 | 48 | 46 | 73 | 79 |
| ReadFile 256 KiB with DISKWAIT off, ms | 2682 | 1998 | 2074 | 1928 | 2204 |
| CopyFileA with DISKWAIT off, ms | 4792 | 4116 | 4256 | 4129 | 4342 |

Copy time with waits on rose 1.8% against the paired control and
4.99% against I09, whose [first runs overlapped other jobs](bench/i09-overlap.json).
The 4 KiB ReadFile timer differences were +25, −33 and +35 ms.
For _hread they were +27, −2 and −5 ms. The higher _hread median
and the negative median of paired differences describe the same
three pairs. The [next three pairs](#h02b-timer-repeat) reversed the order.

With icount shift 5, compare the worker's rate against its own
idle calibration. The first two references each have one reading.
The [isolated I09 repeat](bench/h02b-coop-serial.json) and both
current columns show median / minimum over three readings.

| Worker rate, % | I09 | Previous H02a | I09 repeat | Paired H02a | Default |
|---|---:|---:|---:|---:|---:|
| ReadFile, 4 KiB | 31 | 92 | 94 / 94 | 94 / 93 | 94 / 94 |
| ReadFile, 64 KiB | 77 | 97 | 97 / 95 | 98 / 97 | 98 / 95 |
| ReadFile, 256 KiB | 92 | 97 | 98 / 98 | 98 / 97 | 98 / 98 |
| _lread, 4 KiB | 49 | 97 | 97 / 97 | 97 / 97 | 97 / 97 |
| _hread, 64 KiB | 66 | 98 | 97 / 97 | 98 / 97 | 98 / 98 |
| CopyFileA | 67 | 38 | 39 / 38 | 39 / 39 | 42 / 42 |

CopyFileA produced 42% on all three default boots, within the range
of the isolated I09 repeat. Keep the original 67% reading separate.
The [matched interval check](#h02b-worker-intervals) measures how
much of the difference comes from the sampling window.

With DISKWAIT off, both builds reported 0% on all six rows of a
single pair. The repeat below retains that pair.

### H02b worker intervals

[12 instrumented boots](bench/h02b-diskclock.json) used a temporary
overlay, QEMU 486 with TSC and 20 MiB, IDE at 1 MiB/s, waits on and
icount shift 5. The [interval check](testing/win32.md#checking-the-worker-interval)
measured the work loop both over its own window and strictly while
the reader was active. All 72 historical percentages were reproduced
from the raw counters. The table gives median / minimum worker rate
over the reader's interval as a percentage of its idle calibration.

| Operation | I09 | H02a | H02b default | Optional pass |
|---|---:|---:|---:|---:|
| ReadFile 4 KiB | 96.23 / 95.80 | 96.52 / 96.20 | 96.41 / 96.31 | 96.28 / 96.22 |
| ReadFile 64 KiB | 98.21 / 97.93 | 98.23 / 97.20 | 98.19 / 97.62 | 97.51 / 97.21 |
| ReadFile 256 KiB | 98.65 / 98.54 | 98.65 / 97.69 | 98.66 / 98.64 | 98.64 / 97.88 |
| _lread 4 KiB | 97.74 / 97.74 | 97.73 / 97.39 | 97.76 / 97.74 | 97.76 / 95.79 |
| _hread 64 KiB | 98.22 / 98.20 | 98.23 / 97.04 | 98.22 / 98.22 | 98.20 / 98.07 |
| CopyFileA | 42.81 / 40.12 | 41.81 / 39.05 | 43.27 / 38.10 | 42.31 / 42.17 |

For 4 KiB ReadFile the work loop ran 149.114–248.564 ms longer
than the reader. Its original median was 94% on each build.
Matching intervals changed the reported rate by up to 2.567
percentage points including rounding. For CopyFileA the excess was
11.367–29.817 ms and the largest change was 0.949 points. That
does not explain the old 67% observation. The default copy had the
highest median and lowest minimum. Keep the original series. Use
the runs without icount to compare elapsed times.

### H02b timer repeat

[Ten further boots](bench/h02b-timer-repeat.json) used the same
disk images as the [first series](bench/h02b-safe-serial.json).
With DISKWAIT on, three new pairs reversed the first three orders
without icount. The table combines all six pairs. Each cell shows
median / worst in ms. The last column takes the median of the six
differences within pairs, default minus H02a.

| Operation | H02a | H02b default | Paired difference |
|---|---:|---:|---:|
| ReadFile 4 KiB timer lateness | 50.5 / 69 | 51 / 77 | +4 |
| ReadFile 64 KiB timer lateness | 63.5 / 76 | 65.5 / 71 | +3.5 |
| ReadFile 256 KiB timer lateness | 56 / 68 | 57 / 60 | −1.5 |
| _lread 4 KiB timer lateness | 57.5 / 84 | 57 / 62 | −4 |
| _hread 64 KiB timer lateness | 46 / 84 | 66 / 79 | +11.5 |
| CopyFileA timer lateness | 59.5 / 86 | 66 / 72 | +7 |
| ReadFile 256 KiB time | 2091.5 / 2359 | 2093 / 2395 | +26 |
| CopyFileA time | 4143 / 4355 | 4269.5 / 4507 | +171.5 |
| Write 2 MiB | 1632.5 / 1638 | 1631.5 / 1633 | −1 |
| Flush | 9.5 / 15 | 8.5 / 13 | −1.5 |

The 4 KiB median difference fell to 0.5 ms. The _hread timer
differences on the new pairs were −16, +25 and +31 ms. Its six-pair
median was still higher than H02a but below the 89 ms I09 reading.
Copy took longer on five of six pairs. Its median rose 3.1% against
the paired H02a and 5.5% against the original I09 (4048 ms).
The last three pairs alone gave 4113 and 4504 ms. The [snapshot
repeat](#h02b-copy-on-snapshots) separates calls and switches.

With DISKWAIT off and icount shift 5, the original pair and two
additional pairs gave 0% in all 18 default worker measurements.
H02a reached 1% on two copies and one 256 KiB read. The other
15 readings were 0%. These integer percentages cannot distinguish
a stopped worker from a rate below one percent.

### H02b copy on snapshots

[15 new boots](bench/h02b-copy-repeat.json) ran DISKBG with waits
on, QEMU 486 with TSC, 20 MiB, IDE at 1 MiB/s and no icount. Each
boot used a new temporary overlay on its base image. The previous
six pairs wrote to full copies. All five desktop variants used the
same DISKBG and startup commands. The recorded host intervals do
not overlap.

| Release, ms | I09 median / worst | H02a median / worst | H02b default median / worst |
|---|---:|---:|---:|
| CopyFileA | 4028 / 4095 | 4034 / 4076 | 4064 / 4067 |
| ReadFile 256 KiB | 1955 / 2064 | 1938 / 2007 | 1951 / 2096 |
| ReadFile 4 KiB timer lateness | 37 / 46 | 38 / 67 | 46 / 50 |
| _hread 64 KiB timer lateness | 47 / 67 | 59 / 77 | 71 / 73 |
| CopyFileA timer lateness | 58 / 64 | 54 / 59 | 55 / 55 |
| Write 2 MiB | 1632 / 1633 | 1633 / 1633 | 1632 / 1633 |
| Flush | 2 / 4 | 2 / 4 | 2 / 3 |

Copy took 0.9% longer by median than I09, 0.7% longer than H02a.
The three paired changes against H02a were −64, +88 and +30 ms.
For the _hread timer they were −4, +12 and +7 ms. Its median remained
higher. Keep these results separate from the full copies.

The other six boots used the same [KSEG counters](#h02b-time-inside-file-calls-and-switches)
as the earlier DISKWAIT=OFF experiment. Each copy had 64 kernel calls
and 56 passes in each direction. The table gives individual medians
in ms. The total is measured independently.

| Instrumented | Read calls | Read passes | Write calls | Write passes | Total |
|---|---:|---:|---:|---:|---:|
| H02a | 700.907 | 1419.923 | 1245.193 | 630.228 | 3932 |
| H02b default | 963.742 | 1127.206 | 1229.653 | 674.283 | 3926 |

Read calls took longer while less time elapsed between calls in
k32_pass. Time in a pass includes work by other threads. Copy time
changed by +74, −10 and −6 ms. The earlier increase did not repeat
under instrumentation.

### H02b copy on full disk copies

[Nine fresh copies](bench/h02b-copy-raw.json) repeated the release
test without the temporary overlay. Each desktop ran once in each
position. H02a and the default build used the same image hashes and
QEMU arguments as the [timer repeat](#h02b-timer-repeat), apart from
the unique filenames. Each cell gives median / worst time in ms.

| Measure | I09 repeat | H02a | H02b default |
|---|---:|---:|---:|
| CopyFileA | 4499 / 4694 | 4318 / 4413 | 4338 / 4459 |
| ReadFile 256 KiB | 1961 / 2016 | 2113 / 2209 | 2019 / 2397 |
| ReadFile 4 KiB timer lateness | 58 / 69 | 49 / 60 | 41 / 49 |
| _hread 64 KiB timer lateness | 49 / 55 | 53 / 69 | 68 / 71 |
| Flush | 8 / 9 | 8 / 9 | 8 / 10 |

Copy on the default build took 0.5% longer by median than H02a
and 3.6% less than the contemporary I09. The paired differences
against H02a were +368, −210 and +20 ms. All three medians were
higher than on snapshots, by 471, 284 and 274 ms respectively.
The two series ran at different times. Host variation and the
storage mode cannot be separated from these measurements alone.

Across all nine raw pairs the H02a and default medians were
4173 and 4289 ms. The default was slower in seven pairs. Its
median exceeded the fixed 4048 ms I09 by 6.0% and the paired
H02a by 2.8%. Keep the discrepancy open. For _hread the corresponding
timer medians were 46 and 68 ms with worst values 84 and 79 ms.
The median paired change was +1 ms. These comparisons use different
statistics on the same nine pairs.

### H02b default file checks

[Fourteen plain 486 boots](bench/h02b-safe-files.json) used 20 MiB and
the default KERNEL32 without K32_WRITE_PASS. The kernel, KERNEL32,
WAITPROB and IOLIFE matched a clean i486 rebuild byte for byte. The
current WRITEC adds a separate fault mode to the earlier probe.

* All five IOLIFE cases matched the corrected control. Both writers
  stopped after 32768 bytes with error 6 on handle reuse. Ending a
  profile writer released its private handle. The public handle
  remained with its caller.
* Four output races matched the corrected control's transcripts and
  both files on the underlying FAT partitions.
* With a full disk the initial write reported 33279 bytes and an
  append failed with zero bytes and error 112. With the diagnostic
  kernel returning an error after 511 bytes in the second chunk, the
  returned count, file position and size were all 33279. Continuing
  from that position produced the expected 65536 bytes.
* The separate 2 MiB write matched the expected bytes on disk and on
  the next boot. The reader completed two blocks during that write
  but none when launched by FILECTRL. The latter child exited with
  code 1. Its verifier and loader control both exited with code 0.
  This is still a failure of concurrent progress.

All 14 read-only fsck.fat runs passed. The early progress observations
and the current WRITEC results use different executable hashes.
Keep the corresponding raw logs separate.

### H02b same WRITEC on four builds

[Twenty plain 486 boots](bench/h02b-current-write.json) used one clean
rebuild of WRITEC.EXE. These include the five corresponding default
boots above. For each build, run the standalone writer, verify on a
copy of its written disk after reboot, test a full disk, run FILECTRL
and exercise the diagnostic partial write. Only the last case uses
the same diagnostic kernel with each build's KERNEL32.

| Build | Concurrent blocks, standalone | Concurrent blocks, FILECTRL | Count on injected error | Final bytes in that case |
|---|---:|---:|---:|---:|
| I09 | 7 | 0 | 32768 | 33279 |
| H02a | 0 | 0 | 32768 | 33279 |
| H02b default | 2 | 0 | 33279 | 65536 |
| H02b with K32_WRITE_PASS | 63 | 63 | 33279 | 65536 |

The standalone writer can lose the processor between calls even with
the original scheduling. The two ways of starting it are separate
observations. A nonzero count in one does not establish reliable
progress. Zero means the reader ran too late and the writer test
reported failure. In every build the 2 MiB file survived reboot with
the same digest. The full-disk result was 33279 bytes followed by zero
and error 112. All 20 filesystems passed read-only checks.

The two old callers failed the prefix check and stopped on the
injected error. Both corrected callers reported the actual position
and completed the remaining bytes without seeking. This result holds
with and without the optional switch.

### H02b Wine controls

The [DirectX subset](bench/h02b-wine.json) used the first 24 of
124 Wine 11.0 entries in order. Each release boot started from a
separate copy of its main test disk with the same five test modules.
All 28 local source files matched the project checksums. The guest
profile was Pentium III, 64 MiB, SB16 and a 32-bit desktop. The
binaries were built for i486. These are compatibility checks only.

The pre-H02a control, H02a, the combined trial and the default H02b
build passed 24/24 according to the runner. Each reproduced the same seven expected
crashes. Failure and skip counts matched in all other cases.
DirectDraw dsurface reported 53 failures against an allowance of 71.
DSound dsound8 ran 5294, 5292, 5298 and 5292 checks respectively,
with zero failures and two skips. The total also varied on an unchanged heap-check
image, so there is no fixed assertion count for this comparison.

The KFS capacity check also passed 24/24, including the seven
expected crashes. Its reported totals, failures and skips matched
H02b default in every entry, including 5292/0/2 for dsound8.

The combined build with K32_HEAPCHECK ran the [H01 sequence](testing/win32.md#wine-sequence-through-d3d9-stateblock)
on three fresh snapshots of a fourth disk. All three ran the same
23 entries through D3D9 stateblock, with no heap diagnostic or WORSE.
Stateblock reported 14463 tests, 89 failures and zero skips each time.
The remaining 100 Wine entries for system libraries still require
the full Wine tree and build environment.

### H02b write experiments

These [trial results](bench/h02b-pacing.json) are separate from
the release baseline. Each pair starts with H02a. Use 64 calls
of 32 KiB, then an explicit flush, with a ready process and a
10 ms timer. The [cold profile](testing/win32.md#replaying-the-stage-0-probes)
uses the same WAITPROB on both disks. All six boots reopened the
file and checked every byte. The table gives median / worst in guest
milliseconds.

The first trial kept synchronous writeback. On a nonempty FAT write
that paid for a drain, 424h returned zero in EDX. KERNEL32 called
`k32_pass` only after a complete successful transfer from application
code, after storing the byte count. This adds no wait inside an
outstanding chunk or in a system DLL caller.

| Interval | H02a | After synchronous drain |
|---|---:|---:|
| Write 2 MiB | 559 / 564 | 563 / 597 |
| Longest peer gap in write | 559 / 564 | 17 / 22 |
| Timer lateness in write | 549 / 555 | 8 / 11 |
| Flush and longest peer gap in flush | 80 / 96 | 74 / 83 |
| Timer lateness in flush | 71 / 86 | 65 / 74 |
| Sum of write and flush samples | 639 / 660 | 637 / 671 |

The sum excludes the probe's waits between measurements. The first
[I09 series](#disk-and-loader) recorded 421 / 429 ms for the write
gap. The peer progressed in all three trials and none of the
interleaved controls. The flush still blocked it in every run.
The largest write time exceeded the control range. Check sustained
throughput separately before accepting any scheduling change.

In the plain 486 WRITEC run, a thread with its own open verified 63
blocks before the writer finished, against zero on H02a. Both
builds passed the short write at 33279 bytes and returned error
112 on the subsequent append with zero bytes written.

A second trial started one background write and let the thread wait
for disk progress after its last committed piece. Three more pairs
gave these results with the same probe.

| Interval | H02a | Background write |
|---|---:|---:|
| Write 2 MiB | 558 / 592 | 517 / 594 |
| Longest peer gap in write | 558 / 592 | 44 / 47 |
| Timer lateness in write | 548 / 582 | 31 / 33 |
| Flush and longest peer gap in flush | 79 / 105 | 84 / 88 |
| Timer lateness in flush | 70 / 95 | 75 / 79 |
| Sum of write and flush samples | 634 / 697 | 601 / 678 |

WRITEC counted five concurrent reads in the standalone background
trial. It passed the full-disk check. Leave this variant disabled.
One completed sector can free less space than the next 32 KiB write
needs, and the wait for disk progress has no deadline if the interrupt
never arrives. The shorter gap in the first trial and its existing
synchronous error path make it the next candidate for testing.

After a second boot on a copy of each writer's disk, WRITEC verified
all 2097152 bytes and EOF on H02a and both trials. The nine read-only
FAT16 checks covering write, full disk and reboot returned zero.

A [separate fault test](bench/h02b-count.json) exposed a difference
between an ordinary short write and a partial transfer **with** a kernel
error. In three pairs the diagnostic kernel wrote 32768 bytes and then
511 bytes before returning error 39. Both DLLs reported Win32 error 112.
H02a reported 32768 bytes even though the position and size were 33279.
The count-only trial preserved the prefix in all three runs. Resuming
from byte 33279, flushing and reopening produced the expected 65536 bytes.
Direct FAT16 reads confirmed both the original prefix and the resumed
file on each disk. All six read-only filesystem checks passed. The old
probe's expected `FAIL prefix` is recorded separately from a clean run.

### Reusing a file handle during output

The [output races](bench/h02b-reuse.json) ran on disposable FAT16
copies on a plain QEMU 486 with 20 MiB. The second thread waited
for 32768 bytes, kept an alias and closed the original. All four
cases failed on H02a. Both the count and handle fix alone (`t`) and
the same fix with the post-drain yield (`c`) passed all four.

| Replacement | H02a | Both trials |
|---|---|---|
| Different file during 128 KiB WriteFile | Success, last 98304 bytes written to the other file | Error 6, count 32768, other file unchanged |
| Duplicate of the same open in the same slot | Success, position 131072 | Error 6, count and position 32768 |
| Different file while rewriting an INI key | Success, other file grew from 22 to 491544 bytes | Error 6, other file unchanged and still open |
| Same test for an INI section | Same as key | Same as key |

A separate read of both FAT files verified every byte. Detecting a
close prevents continuing on the replacement, even when the handle
number and kernel file are identical. Both INI writers had already
truncated the destination before the close. They left the 32768-byte
prefix. This fix cannot restore the original content after truncation.
The [read phase](#file-integrity-and-progress) has a different contract.

### File handles on thread exit

[IOLIFE](bench/h02b-lifetime.json) ran five cases on each of four
plain QEMU 486 builds with 20 MiB. Each boot started from a separate
FAT snapshot. The probe checked the written bytes before exit. These
snapshots did not persist writes for an offline partition check.

| Case | Pre-H02a | H02a | Count and lifetime fix | With post-drain pass |
|---|---|---|---|---|
| Two writers and one close | Fail | Fail | Pass | Pass |
| End writer using caller's file | Pass | Pass | Pass | Pass |
| End private INI key writer | Fail | Fail | Pass | Pass |
| End private INI section writer | Fail | Fail | Pass | Pass |
| Denied first write | Pass | Pass | Pass | Pass |

In the first case each writer had published 32768 bytes when the
same numeric handle was closed and replaced with another reference
to the same open file. The uncorrected first writer reported 131072
bytes and success. With the fix both stopped at 32768 with error 6.
The two original blocks survived. A terminated ordinary writer left
the caller's handle open for an append. In both private profile cases
the two earlier builds retained the file handle after termination.
The two corrected builds allowed an exclusive reopen and preserved
the 32768-byte prefix. All four returned access denied and a zero
byte count on a read-only handle.

### Checking the write clock

A [second instrument](bench/h02b-clocks.json) reads the QEMU TSC
and GetTickCount around the same operations. Calibrate the TSC for
one guest second before requesting 1 ms timer resolution. The twelve
scales ranged from 2699727 to 2700576 counts per ms. Rotate through
the four builds three times on the same cold profile. Keep the original
GetTickCount logs unchanged. These readings do not require an actual
486 to have a TSC.

The [full H02a series](bench/h02a-clocks.json) restores all 59 fields
from the same three logs. The hashes of all three logs and the copies
of WAITPROB, KERNEL32 and the kernel on each disk matched. All 27
published H02a rows, including the scale range and the three totals,
were reproduced. Count these boots only once.

| Median in ms | I09 | H02a | After drain | Background write |
|---|---:|---:|---:|---:|
| Write, GetTickCount | 579 | 601 | 596 | 494 |
| Write, calibrated TSC | 1631 | 1631 | 1631 | 1553 |
| Longest peer gap in write, TSC | 1631 | 1631 | 43 | 105 |
| Worst peer gap in write, TSC | 1637 | 1634 | 43 | 106 |
| Longest timer delay in write, TSC | 1621 | 1621 | 34 | 133 |
| Flush and longest peer gap in flush, TSC | 260 | 252 | 264 | 357 |
| Write plus flush, TSC | 1889 | 1883 | 1896 | 1911 |

The first trial kept median write time and shortened the gap to
43 ms in each run. Its median sum rose 0.37% against I09 and 0.69%
against H02a. The second trial deferred more work to flush. The
earlier 17 ms gap uses a different clock and a different counter loop.

Three additional H02a boots ran without a file transfer. In a 500 ms
TSC spin the guest tick count advanced by 280 ms at the initial
resolution, 233 ms after requesting 10 ms, 164 ms at 1 ms, then 220
and 225 ms on returning through the same settings. At 1 ms,
`Sleep(250)` took 968 ms by the TSC and 250 ms by GetTickCount.
All are medians. In the usual PIT mode `vtd_ms` can count only one
wrap between samples. The measurements establish clock disagreement
even without a transfer. They do not isolate interrupt losses from
emulator scheduling. Keep the TSC comparison separate and report both.

### H02b write pass on growth9

[Three rotating rounds](bench/h02b-growth9-pass.json) used fresh FAT16
copies with 20 MiB on QEMU. The order was I09, growth9, pass14, then
growth9, pass14, I09 and finally pass14, I09, growth9. The two current
builds used identical W98RW.SYS. Only pass14 enabled the final pass in
KERNEL32. The timer runs used 486 with TSC and IDE limited to 1 MiB/s.
Each gap is the largest interval between runs of the peer during a
2 MiB write. Totals add the write and flush from the same boot.

| Build | Write gaps (ms) | Median (ms) | Write plus flush (ms) | Median (ms) | FILECTRL reads |
|---|---|---:|---|---:|---|
| I09 | 1635, 1630, 1636 | 1635 | 1905, 1890, 1907 | 1905 | 6, 6, 17 |
| growth9 | 1630, 1629, 1639 | 1630 | 1899, 1882, 1913 | 1899 | 4, 6, 9 |
| pass14 | 69, 45, 53 | 53 | 1900, 1901, 1874 | 1900 | 63, 63, 59 |

The current median gap fell by 96.7%. The [earlier 43 ms](#h02b-isolated-write-repeat)
was a separate result. Median total time changed by 1 ms. Flush gaps
with the pass were 269, 271 and 223 ms. A synchronous flush can still
stall a peer. FILECTRL ran separately on plain 486. Even both controls
made progress in this series. All nine completed boots matched the
expected two MiB on disk and ran LOADTEST. On the first pass14 attempt
the boot loader reported a 386 before kernel entry. The table uses
the repeated boot with unchanged settings.

### H02b final WriteFile handoff

The default now gives a direct caller below the shared arena a chance
to switch after the last successful write chunk if the kernel had to
drain the cache. It publishes the byte count first. There is no new
wait inside the write, on a short count or error, or on an internal
profile write. See [the control build](testing/win32.md#comparing-write-completion-on-the-486)
for the opt-out. A clean CPU=486 build without the switch produced the
same W98RW.SYS, KERNEL32.DLL and WRITEPAS.EXE bytes as the tested pair
and probe. The DLL retained its base, 299008-byte image, empty import
list and 571 named exports with unchanged ordinals.

[Fourteen boots](bench/h02b-write-pass-safety.json) used plain QEMU 486,
20 MiB and separate FAT16 disks. On the tenth 32768-byte call the peer
observed the published count and stopped the writer inside KERNEL32.
After closing and reusing the Win32 slot for another file, the resumed
call succeeded. Positions, lengths and both files matched. An alias
kept the underlying object open throughout this test. The control
observed no such stop in 64 calls. Five lifetime and four INI reuse
cases matched the previous transcripts. The full disk accepted 33279
bytes and rejected a further byte with error 112. The two MiB test
gave 62 concurrent reads and matched every byte after reboot.

All 14 disks and the nine FILECTRL disks passed read-only fsck.fat.
The archive of results counts completed boots only. A host interruption
and a disk-copy failure were retried on fresh copies. The host
`check-kernel` target also ran 20 scripted write cases each with the
pass disabled, enabled and at the actual default. Those checks use
simulated vendor calls and do not measure guest scheduling.

[Three integration boots](bench/h02b-pass14-main.json) on plain 486
passed all 140 checks each, including FSTEST, SWAPTEST, W32TEST,
W16TEST and two expected Win16 LibMain refusals. Input lists matched
the I09 and retry8 runs. Each boot produced the expected watchdog
warning and termination. Sound, kernel log and read-only FAT checks
also passed. The local runner allowed up to 900 seconds. All three
runs exceeded the 180-second CI limit (247.08, 239.45 and 259.58 s).
Other host work overlapped these boots. Use the separate rotating
series above for timing.

### H02b desktop with the final pass

[Three rounds per build](bench/h02b-pass14-desktop.json) compared the
same images as the write series. The desktop used QEMU 486 with TSC,
20 MiB and icount shift 5. Memory checks ran on plain 486 with 20 MiB
and a fresh writable disk each time.

| Build | Boot median (ms) | Idle free (KiB) | File write (ms) | Free after ten cycles (KiB) |
|---|---:|---:|---:|---:|
| I09 repeat | 2759.352 | 15468 | 10.450 | 15388 |
| growth9 | 2697.729 | 15464 | 10.512 | 15384 |
| Final pass | 2735.565 | 15464 | 10.535 | 15384 |

All 17 median checks passed against fixed I09, fresh I09 and growth9.
Boot rose 1.40% and the small write benchmark rose 0.22% against
growth9. Idle memory was unchanged against growth9 and cost 4 KiB
against I09. No run ended with less free memory than after warm-up.
In the final pass runs the changes in retained memory were −24, −24
and 0 KiB. This series did not test the 8 MiB configuration.

An 86Box run overlapped the first desktop round. The report keeps
the excluded boot values and hashes. Round 4 repeated all three
builds in the same order. Other QEMU guests were active during
its I09 boot, which took 12721.672 ms and missed the individual
limit. That sample is included in the median. Treat the figures as
guest measurements under shared host load. No host wall-time
speedup is inferred.

### H02b isolated write repeat

[Three isolated pairs per probe](bench/h02b-coop-serial.json) compare
H02a with the combined count and handle corrections and K32_WRITE_PASS.
Run the candidate first in pairs one and three, H02a first in pair two.
There was no concurrent VM or build in these recording intervals.
Use the same cold workload and 1 MiB/s IDE limit as for the
[original dual clock](bench/h02b-clocks.json). Values are median /
worst in calibrated guest ms. Compute the sum within each run.

| Operation | I09 | H02a repeat | Combined |
|---|---:|---:|---:|
| Write 2 MiB | 1631 / 1637 | 1630 / 1631 | 1637 / 1638 |
| Longest peer gap in write | 1631 / 1637 | 1630 / 1631 | 43 / 44 |
| Timer lateness in write | 1621 / 1627 | 1620 / 1621 | 34 / 36 |
| Flush and longest peer gap in flush | 260 / 270 | 264 / 264 | 241 / 257 |
| Write plus flush | 1889 / 1907 | 1894 / 1895 | 1875 / 1895 |

Comparing each combined boot with its paired H02a boot gives a
median change of +6 ms during the write, −18 ms during the flush
and −13 ms for their sum. The median changes by phase need not add
up to the median change of the total. The median reduction in the
maximum write gap was 1587 ms.

With the original tick-only probe the write gap went from 564 / 575
to 17 / 18 ms. Its write and flush sum went from 647 / 654 to
660 / 701 ms. Do not pool observations across the two clocks.
An earlier run [overlapped 86Box and the Wine build](bench/i09-overlap.json).
Its calibrated gap was 60 / 95 ms on the combined build and
1636 / 1683 ms on H02a. Keep the serial results for comparison.
The extra pass comes after a drain and cannot interrupt the drain
itself. The explicit flush still kept the peer waiting throughout.

### H02 controls on Windows 98 SE

The [same five probe binaries](bench/h02b-controls.json) ran once
on each system on QEMU 486 with 20 MiB, Cirrus graphics and no TSC
requirement, instruction counter or IDE limit. Use the same clean
copy for each launch. WRITEC counts reads on a second thread in the
writer's process. WAITPROB samples a separate process. The SE system
disk is a private
snapshot. Compare return values and progress here, not elapsed time.

| Case | Windows 98 SE | I09 and H02a | After drain | Background write |
|---|---|---|---|---|
| INI with 0 or 32768 bytes of comments | Read and both writes passed | Passed | Passed | Passed |
| INI with 524288 bytes of comments | Default, both writes refused | Passed | Passed | Passed |
| Concurrent blocks before writer finished | 54 | 0 | 63 | 62 |
| Verify 2 MiB in a new process | Passed | Passed | Passed | Passed |
| Ordinary DLL lifetime and imports | Passed | Passed | Passed | Passed |

Each comment was `;x` with CRLF. The final section and key added
19 bytes. The tests read `ok`, wrote `changed`, replaced the section
and read `section`. SE kept the initial last error 74565 throughout.
On win98rw it survived the first read, and each successful write
left 183. The SE result on the large file does not establish the
exact size limit. The difference predates H02a. Keep the large file
as an internal stress case and the smaller files as compatibility
controls. A successful final read alone misses the starvation on
I09 and H02a. Both returned 1 from WRITEC's write test. The separate
reader in the background trial also shows why a single count cannot
serve as a timing threshold.

### H02b flush phases

[Six cold boots on a plain 486](bench/h02b-phases.json) used the same
WAITPROB file, 20 MiB, IDE at 1 MiB/s and no TSC or icount. A private
kernel counted PIT ticks around the commit of the 2 MiB file.
The three runs per variant alternated on fresh snapshots.

| Median, kernel PIT ms | Default | Pass after drain |
|---|---:|---:|
| Metadata | 0.340 | 0.312 |
| Finish outstanding requests | 0.004 | 0.004 |
| Synchronous data writes | 69.555 | 77.876 |
| Longest individual write | 17.830 | 19.570 |
| ATA flush | 0.225 | 0.222 |
| Scan, sort, copy and bookkeeping | 0.965 | 1.097 |
| Entire commit | 71.417 | 80.151 |

Each commit wrote 615–618 sectors in eight synchronous runs, up to
128 sectors per run. There were no background completions, errors or
dirty sectors left. The synchronous writes account for about 97% of
the measured ticks. A switch after WriteFile cannot split that work.
These medians locate the delay. Extra PIT reads change the sampling,
the timer can miss wraps and E9 output follows the internal measurement.
Use the [isolated dual-clock series](#h02b-isolated-write-repeat)
for elapsed time and the peer's maximum stall.

### H02b commit errors

[Four boots on a plain 486 with 20 MiB](bench/h02b-commit.json)
separate two lost return codes. FLUSHT wrote a pattern, requested
flushes at lengths 4096, 75837 and 82319 and retried each flush.
The diagnostic kernel returned a cache error at the second size
and a file service error at the third, each **after** a successful
flush. The initial request and every retry succeeded on each disk.

| Variant | Cache returned −1 | File service returned 31 |
|---|---|---|
| Clean control, no injection | Success | Success |
| Injected, original H02b handling | Success | Success |
| Check the service result in KERNEL32 | Success | Error 31 |
| Also propagate the cache result through the service | Error 31 | Error 31 |

Each final file matched all 82319 bytes inside the guest and on FAT16.
All four partitions passed read-only fsck.fat. These two diagnostic
changes preceded [reporting by disk](#h02b-commit-errors-by-disk).
Check dirty data, metadata and the drive flush result separately.

### H02b writeback retry

[A second diagnostic](bench/h02b-retry.json) omitted one operation at each of four sizes on a
disposable FAT16 disk. This time it skipped the operation itself.
FLUSHT retried every flush immediately and checked the file position,
length and pattern after closing and reopening the handle. Both boots
used a plain QEMU 486 and 20 MiB.

| File length | Skipped operation | State retained by the trial until retry |
|---:|---|---|
| 4096 | Update the directory entry | Dirty file node |
| 75837 | Write a contiguous run of file data | 128 dirty sectors |
| 82319 | Write file data through the single-sector fallback | One dirty sector |
| 129011 | Issue the drive flush | Pending drive bit |

The original handling returned success for all four failures and their
retries. Reopening on the same boot also passed. On the underlying FAT
image, 65729 bytes differed in file sectors 8–135 and 148, numbered from
zero. Reopening a cached file alone missed the loss. The private trial
returned error 31 four times, kept the corresponding state pending
and cleared it on each successful retry. All 129011 bytes matched on
disk. Both FAT checks were clean.

For a cold read, copy each written disk, verify the test file is
unchanged, install the same default H02b kernel and KERNEL32 on each
copy and boot FTRYV. The original handling's file failed verification
with exit 1. The trial's file passed all 129011 bytes with exit 0.
Both rebooted partitions also passed read-only fsck.fat. A clean
filesystem does not establish correct file contents.

The trial covers these four synchronous operations only. The simulated
drive failure skipped the command. It cannot establish what a drive
with no flush support will report. Background writes and errors during
a final close still need separate controls.

### H02b background write controls

A [host simulation](bench/h02b-background.json) compiled the earlier
`kernel/bcache.c` with an in-memory disk and a 1280-sector cache.
Each process wrote 128 distinct sectors from LBA 8. The mock either
accepted all writes or failed one request. After the selected operation
and an explicit flush, compare all 4096 sectors with the expected
contents. Repeat with a private change to the cache. All 20 runs
without an error matched.

| One failed request | Wrong sectors after retry, original | Trial |
|---|---:|---:|
| Synchronous flush | 128 | 0 |
| Timer drain, 64 sectors | 64 | 0 |
| Queued write | 128 | 0 |
| Replace one sector of the pending write | 127 | 0 |
| Replace the entire pending write | 0 | 0 |
| Fill the cache with other writes | 128 | 0 |
| Write four unrelated sectors | 128 | 0 |
| Request eviction of the submitted range | 128 | 0 |
| Completion reported before submission returned | 128 | 0 |
| Async submission declined, synchronous drain failed | 64 | 0 |

All 20 final flushes reported success and no dirty entries. In the
original cache a failed timer drain still reported 64 written sectors.
A queued write removed the dirty marks at submission. Rewriting one
sector left only that sector marked for retry. Overwriting the entire
range hid the loss. The trial kept failed synchronous writes dirty
and pinned submitted entries until completion. On error it marked
their latest contents dirty again. No second copy of the data was
needed.

This checks cache state transitions on a host. It models one request
and explicit completion, without an IRQ chain, FAT metadata, a real
drive flush, a final close or guest timing. Keep the change private
until a 486 guest reproduces the result under those conditions.

### H02b two disks and direct writes

[108 host cases](bench/h02b-dual-cache.json) used two in-memory
disks and a shared 1280-sector cache. Start with 64 buffered
sectors on each disk. Run each of nine cases with writes accepted,
refused on the first disk, refused on the second or refused on
both. Remove the refusal and flush disk one followed by disk zero.
Compare all 4096 sectors against the latest accepted contents.
Before retry, check cached data at the original 64 locations on
each disk. No sector of a rejected transfer reached these disks.

| Cache | Cases with wrong cached bytes before retry | Cases with wrong disk bytes after retry |
|---|---:|---:|
| Before direct write fix | 12/36 | 24/36 |
| Private background and synchronous retry | 12/36 | 9/36 |
| Retry plus updating the cache after direct write success | 0/36 | 0/36 |

The five controls without direct writes covered combined and separate flushes,
replacing eight and four sectors after separate flushes, replacing
seven during a queued write and a timer drain. The earlier retry
trial recovered every case in this group. A failure on one disk
left the other disk's final contents correct in all three variants.

The remaining four controls overwrote 192 sectors directly with
previous writes buffered, flushed or in flight, or overwrote 32
sectors with a large transfer hint. The original direct path
replaced matching cache contents and cleared their dirty flags
before receiving the transfer result. A rejected request could hide 64 previously accepted sectors on
each affected disk, or 32 with the hint. For clean cached sectors the disk still matched but the
cache exposed rejected data. The final trial submitted first and
updated those entries only on success.

The model does not cover partially completed device writes,
actual drive flush errors, directory entries or media changes.
Verify those separately before relying on the trial.

### H02b partial direct writes

[72 host cases](bench/h02b-partial-direct.json) attempted a direct
overwrite of 192 sectors.
The disk copied 0, 1, 32, 64, 128 or all 192 sectors and then
reported failure. The first 64 were already cached, either clean
or awaiting writeback. In half the cases hold a reference to the
first sector across the write, releasing it before reading. The
expected read combined the medium's contents with earlier dirty
data still owed to the caller. This checks cache coherence. A failed
device transfer can still change the medium. The host model does
not measure byte counts returned to Win32 callers.

| Variant | Immediate read mismatches, cases | After flush, wrong disk contents | After successful full overwrite |
|---|---:|---:|---:|
| Before direct write fix | 18/24 | 12/24 | 0/24 |
| Update cached data after successful transfer | 10/24 | 0/24 | 0/24 |
| Also discard clean entries on failure | 5/24 | 0/24 | 0/24 |

The last five mismatches were one sector each. The reference kept
the clean copy in the cache after the medium changed. [Another 72
host cases](bench/h02b-held-direct.json) used one word of existing
padding to defer invalidation until the last release. Repeat the
test with no further write, a new buffered sector or a successful
direct overwrite before release. With two references, release one
before the first read and one before the second. With clean data still held and no intervening write, the first
read saw one stale sector for each nonzero prefix (5 of 6 cases).
All second reads, flushed
contents and full retries matched. This leaves reads while held
unresolved. Do not infer that such an overlap occurs in a guest.

### H02b rejected direct overwrite on the 486

[Four plain 486 boots](bench/h02b-direct-486.json) used 20 MiB and
the unchanged KERNEL32. DCOVER wrote and flushed three 96 KiB files.
It replaced the first 32 KiB of each with a second pattern, flushed
only the first file and attempted to overwrite each whole file with
a third pattern. On the last file it repeated the overwrite after
checking the contents. Compare the shared-check kernel with a
private variant which updates cached sectors only after successful
direct transfer. The two clean boots matched the third pattern
in all three files.

On a separate copy of each kernel the test refused the first
64-sector request on each initial overwrite, before submission.
Each WriteFile returned false, error 998, zero bytes and position
zero. KERNEL32 maps the file service's generic error 31 to 998
here. This is an observed mapping, pending comparison with SE.
The table counts bytes differing from the last accepted contents.

| Before overwrite | Trial | Read after failure | Read after flush | On disk after shutdown |
|---|---|---:|---:|---:|
| Flushed | Original order | 32768 | 32768 | 0 |
| Pending | Original order | 32768 | 32768 | 32768 |
| Pending, later retry | Original order | 32768 | 32768 | 0 |
| All three | Update after success | 0 | 0 | 0 |

All four read-only FAT checks passed. With a flushed file the
ordinary path exposed rejected bytes from cache while the correct
data remained on disk. For the second file it also lost a previous
successful buffered write. The third file matched on disk only
after a full successful rewrite. This test omits the transfer
entirely. The [partial write model](#h02b-partial-direct-writes)
still has unresolved cases.

### H02b direct writes with a held sector

[96 host cases](bench/h02b-direct-order.json) tested a private
change to the direct path. If any sector in the range is held, use
the existing buffered path. Otherwise, send the request first and
update cached contents only on success. On failure discard clean
copies, preserving dirty sectors. The drive still needs a flush
if a prefix reached the disk.

Start with 64 clean or dirty sectors. Request 32 sectors with a
large write hint or 192 sectors. Hold the first sector, the last,
the sector just beyond the end, or none. Configure each case for
success, refusal or failure after 1, half, all but one or all of
the sectors. Compare the read while held, the disk after flush,
and a full retry.

* The 48 overlapping requests stayed buffered. None reached the
  simulated failure during that call. All later flushes succeeded.
* Of the 48 direct transfers, eight succeeded and 40 reported errors.
  Eight transferred no sectors, 24 transferred a partial range and
  eight reported failure after the whole transfer.
* All byte checks passed, including the initial dirty data and
  partial changes on disk. This uses a cache large enough to hold
  the entire request. It does not establish deferred error handling
  when a subsequent flush also fails.

### H02b partial overwrite on the 486

[Four further boots](bench/h02b-order-486.json) used the same three
DCOVER files on a plain 486 with 20 MiB. In the two partial cases
the test actually wrote 17 of the first 64 sectors, then returned an
error to the cache. This models a short device transfer. It does not
exercise an ATA error interrupt. WriteFile reported failure, error
998, count zero and position zero on all injected errors.

| File | Original order, wrong bytes read | Trial, wrong bytes read | Original order, wrong bytes on disk | Trial, wrong bytes on disk |
|---|---:|---:|---:|---:|
| Flushed | 32768 | 8704 | 0 | 0 |
| Pending | 32768 | 0 | 32768 | 0 |
| Pending, then rewritten | 32768 | 0 | 0 | 0 |

The read columns compare with the last accepted contents, immediately
and again after a successful flush. The disk columns compare with
the expected final medium. For the flushed file both disks contained
the 8704 bytes actually transferred followed by the earlier contents.
The trial exposed exactly that prefix. It cannot undo a partial write.
For the pending file, the original path lost all 32768 bytes, leaving
8704 bytes from the rejected overwrite and 24064 from the initial file.
The trial kept the pending sectors and wrote them on flush. The last
file passed on disk after a successful full retry on both builds.

With the same trial, complete refusal left all three reads and disk
images as expected. The clean control wrote all three files. All four
read-only FAT checks passed, including the image with data loss.

### H02b cost of checking the write range

[Nine DCBENCH boots](bench/h02b-order-cost.json) rotated I09, the
shared capacity check and the direct write trial. QEMU used 486 with
TSC, 20 MiB and icount shift 5. Write, flush and read back a 96 KiB
file. Overwrite the cached file 18 times with alternating patterns.
Time WriteFile alone, with the seek before and final flush outside
the interval. Discard the first two samples in each boot. Report
medians of the remaining 16 calls in emulated TSC counts.

| Build | First | Second | Third | Median | Slowest measured call |
|---|---:|---:|---:|---:|---:|
| I09 | 4905664 | 4963824 | 4926736 | 4926736 | 5275232 |
| Shared check | 4888992 | 4328832 | 4913424 | 4888992 | 5062016 |
| Scan before transfer | 5090496 | 5200784 | 5166432 | 5166432 | 5315296 |

All nine final patterns and FAT checks passed. The trial cost 4.87%
more than I09 and 5.67% more than the shared check by median. It
was slower in every round against both. Keep it out of the default
build. It looks up each sector twice on the usual successful path.
Test skipping the first lookup when no caller holds any sector.

### H02b direct write fix

The working kernel counts outstanding cache references. With none
held it can submit a direct write without first scanning the range.
If any reference exists, it still checks for overlap and buffers
overlapping writes. Publish new cache contents only on success.
After an error, discard clean copies and retain the earlier pending
writes. A failed transfer can still have changed the medium.

[Three plain 486 boots](bench/h02b-pin-486.json) repeated the clean
DCOVER control, complete refusal and a transfer of 17 sectors before
reporting failure. All nine files matched the expected final bytes.
The two injected boots returned error 998, count zero and position
zero for each refusal. Both preserved the pending 32 KiB on the
second file. In the partial case the first file exposed exactly
8704 changed bytes before and after flush. All three FAT checks
passed. A clean i486 build matched the control W98RW.SYS and kept
the previous KERNEL32 byte for byte.

[Another nine boots](bench/h02b-pin-cost.json) repeated DCBENCH with
the same clock and workload. All nine final files and FAT checks passed.

| Build | First | Second | Third | Median | Slowest measured call |
|---|---:|---:|---:|---:|---:|
| I09 | 4890128 | 4826016 | 4188320 | 4826016 | 5691200 |
| Shared check | 4875856 | 4915280 | 4845216 | 4875856 | 5187264 |
| Count references | 4911584 | 4894384 | 4818992 | 4894384 | 5397120 |

The new median was 0.38% above fresh shared and 1.42% above fresh
I09. The paired changes against shared were +0.73%, −0.43% and
−0.54%. All three runs exceeded fresh I09, including +15.06% in the
round with the 4188320 control. Against the preceding series the
median was 0.11% above shared, 0.66% below I09 and 5.27% below the
unconditional scan. Keep the I09 difference and worst call visible.
This microbenchmark was added after I09 capture.

`make check-kernel` now includes `cachetest`. It exercises both the
large transfer hint and an independently large request, with clean
or pending sectors. Of 80 cases, 40 reach the simulated transfer
failure. The other 40 overlap held sectors and remain buffered.
Compare the entire medium to the expected prefix before reading,
then check cache reads, drive flush and successful retry. Repeated
references to one entry, release and removal also check the counter.
The local Windows build ran without sanitizers.

### H02b direct write compatibility

[Three main boots](bench/h02b-dwrite-main.json) of dwrite
on plain QEMU 486 with 20 MiB passed 140 checks each. The input
sequence matched both I09 and the shared check. W32TEST, CONTEST,
DBGTEST and W16TEST passed. Each boot reported two expected W16FAIL
refusals and only the intended watchdog. The logs, audio and FAT
checks passed. Each disk used 29721 clusters. WAV durations were
39.972, 39.065 and 39.399 seconds.

The local runner used elevated QEMU priority and a longer timeout.
Host durations were 192.48, 189.62 and 189.89 s. The median fell
from 200.31 s on the shared check. All three exceeded the 180 s CI
timeout. Compare performance using the separate guest benchmarks.

[Ten file boots](bench/h02b-dwrite-files.json) repeated the [shared
check scenarios](#h02b-shared-check-on-the-486). All 15 read-only
FAT checks passed. Both providers still rejected creates at capacity
without leaving a name. The simulated allocation failures, retry,
alias replacement, DOS remount, second volume and full-disk short
write matched the previous kernel. The 70000-byte file had the
same hash after remount. The two 2 MiB files matched on disk and the
standalone file also passed a cold read.

Reader progress failed in both the standalone and FILECTRL launches.
The previous build had recorded 32 and one concurrent block in those
two launches. The FILECTRL child returned one for the missing
progress. Its separate verify and LOADTEST children returned zero.
The parent exit alone would have missed this failure. Keep these
controls separate from the main suite.

### H02b direct write graphics and game

[The Wine DirectX subset](bench/h02b-dwrite-wine.json) on QEMU
Pentium III with 64 MiB and SB16 matched the reference counts and
expected exits for entries 1–24 of 124. Seven expected crashes
and 43190 tests with 217 failures and 211 skips in the other 17
entries match the shared check.

[Three 86Box boots](bench/i09-box.json) used dwrite on the
Am486DX4/75. Installation succeeded, the GD5429 driver and VBE
each passed DISPCHK three times, and the driver passed 75 HAL
checks. VBE produced the expected HAL refusal at check 10.

[Two NFS II SE runs](bench/i09-games.json) used the same game
profiles. Count surface unlocks in each window after the start
marker. Each video mode has one run. The rates below are unlocks
per second. Percentages compare those rates to the reference
and the preceding shared check.

| Mode | Start | Unlocks | Rate | vs I09 | vs shared |
|---|---:|---:|---:|---:|---:|
| Cirrus | +12 s | 918 | 15.541 | +0.129% | 0.000% |
| Cirrus | +80 s | 954 | 16.037 | +0.015% | −0.025% |
| VBE | +12 s | 626 | 10.443 | −0.519% | 0.000% |
| VBE | +80 s | 644 | 10.841 | −0.081% | +0.011% |

The shared check had the same four counts. Window lengths varied.
These runs do not measure the physical display's frame rate.

### H02b direct write desktop and memory

[Three interleaved rounds](bench/h02b-dwrite-desktop.json) used the
I09 desktop and memory profiles on dwrite. The direct write fix met 17 of 17
desktop limits against both fresh controls and the saved shared
check. It met 16 of 17 against fixed I09. Median boot was 2927.299 ms,
8.31% over fixed I09 (2702.643 ms). The fresh I09 median was 3037.440
and the fresh shared check 2929.900 ms. Individual boots of the new
kernel ranged from 2780.113 to 3594.624 ms. Keep the high observation.
Host compilation overlapped parts of the series.

The desktop reported 15468 KiB free in all nine runs. The memory
profile medians were 15476 KiB free at idle, 15268 minimum and 15388
after the workload for each build. The retained counter was −24 KiB
in each run of the direct write fix and shared check. Fresh I09 had
−24, −24 and 0 KiB. These are readings of the test's counter.

### H02b direct write disk and loader

[Thirty-six boots](bench/h02b-dwrite-disk.json) used full disk
copies on QEMU 486 with 20 MiB and IDE limited to 1 MiB/s.
Rotate I09, the shared check and the direct write fix (dwrite)
through three positions. Each group has its own clocks. Use the
nine icount runs only for CPU shares. The [comparison](bench/h02b-dwrite-comparison.json)
includes the fixed and saved values. The table gives TSC medians
in ms and the median of the three differences against the fresh
shared check. Host work, including compilation and host tests,
overlapped parts of the series.

| Measurement | I09 | Shared | dwrite | Paired change |
|---|---:|---:|---:|---:|
| CopyFileA, 2 MiB | 4081 | 4032 | 4288 | −32 |
| ReadFile, 256 KiB blocks | 1912 | 1953 | 1960 | +10 |
| ReadFile timer, 4 KiB | 58 | 43 | 50 | +3 |
| _hread timer, 64 KiB | 54 | 47 | 56 | +8 |
| Write and flush | 1893 | 1879 | 1883 | +4 |
| Worker gap during write | 1628 | 1628 | 1628 | 0 |
| Worker gap during flush | 265 | 251 | 255 | +4 |
| INI read | 513 | 613 | 479 | −130 |
| INI worker gap | 14 | 13 | 31 | +7 |
| First DLL load | 3 | 4 | 3 | −1 |
| Worker gap during warm loads | 13 | 17 | 14 | −4 |

Copy times on dwrite were 3941, 4291 and 4288 ms. Relative to the
fresh shared check those rounds changed by −84, −32 and +256 ms.
The median time rose 6.35% against the fresh shared check, 1.42%
against the saved shared check, 5.07% against fresh I09 and 5.93%
against fixed I09. The 256 KiB read peaked at 2286 ms.

The _hread timer ran later in each pair against the shared check
(+6, +13, +8 ms) even though the reads themselves were faster
(−23, −4, −9 ms). The INI worker gap also rose in all three pairs
(+20, +1, +7 ms). The first load and the 2 MiB write allowed zero
worker iterations on all nine TSC boots. On icount the median worker
shares during copying were 43%, 42% and 41%. Keep the timer and
copy differences open for the next comparison.

### H02b reader progress across four builds

[Sixteen FILECTRL boots](bench/h02b-pin-peer.json) used the same
WRITEC and batch file on plain QEMU 486 with 20 MiB. Rotate the
order so each build runs in each position once. Count 32 KiB
reads that finished during the 2 MiB write.

| Build | Round 1 | Round 2 | Round 3 | Round 4 | No progress |
|---|---:|---:|---:|---:|---:|
| I09 | 0 | 0 | 0 | 9 | 3/4 |
| Shared check | 0 | 0 | 11 | 11 | 2/4 |
| Direct write fix | 0 | 0 | 11 | 0 | 3/4 |
| Direct write fix with optional pass | 58 | 63 | 62 | 63 | 0/4 |

The write child reported failure in all eight boots with zero reads.
In every boot the verify and loader children passed, the 2 MiB on
disk matched byte for byte and the read-only FAT check passed.
Both earlier kernels also stalled. The difference between the two
single runs above does not isolate a regression. The optional
KERNEL32 used the same kernel as the third row. This series preceded
[the change to the default](#h02b-final-writefile-handoff).

### H02b second failure during flush

[A memory disk test](bench/h02b-order-retry.json) combined the 17-sector
partial overwrite with a second failure while flushing 64 pending
sectors, followed by a successful flush. A separate sector outside
the request had to persist on the first flush. Run each case with
and without a newer write to sector zero before retry.

* With only the direct transfer change, losing the whole flush run
  left 32768 wrong bytes, or 32256 with a newer write. Transferring
  15 sectors before the error left 25088 wrong bytes in both cases.
  When the list allocation failed, refusal of one sector lost 512
  bytes unless a later write replaced them. Reporting failure after
  transferring the single sector left the right bytes on disk.
* A second private change cleared only successfully written entries
  during synchronous flush. It kept 64 or one sector pending, issued
  the drive flush on retry even without the list, and matched every
  byte in all eight cases. This does not cover a background write,
  a failed drive flush, removal of the disk or loss of power.

### H02b consecutive errors on the 486

[Four 486 boots](bench/h02b-pin-retry.json) used 20 MiB, three
96 KiB files and the same R2PROBE. On the first file the preceding
32 KiB write was already flushed. As in DCOVER, a direct write of
17 sectors followed by an error left 8704 changed bytes. No earlier
dirty data needed retry on this file.

For files two and three, keep the 32 KiB write pending. Transfer 17
sectors and report failure on the direct overwrite. Then refuse the
first synchronous flush of 64 sectors on file two. On file three,
transfer 15 sectors of that run before reporting failure and issue
a newer write to sector zero before the next flush. Each program
called FlushFileBuffers twice. All second calls succeeded.

| Variant | First flush on files 2 and 3 | Wrong bytes on file 2 | Wrong bytes on file 3 |
|---|---|---:|---:|
| Clean control | Success | 0 | 0 |
| dwrite with injected errors (r2lost) | Success | 32768 | 25088 |
| Retain failed sectors | Success | 0 | 0 |
| Retain and report through KFS and KERNEL32 | Error 31 | 0 | 0 |

The reads before and after the first flush saw the expected pending
contents on every variant. Only checking the underlying FAT files
revealed the loss. All four read-only FAT checks passed. The private
DLL retained the fixed base, mapped size and 571 names and ordinals.
The trial reports synchronous transfer errors. It still needs to
distinguish a failed write on another device during a global flush.
It does not handle metadata errors or the drive's flush status.

### H02b partial drains and full cache

[Two memory disks](bench/h02b-pin-drain.json) exercised dwrite, the separate synchronous flush trial and a further change
to bounded write-back. Queue two runs of eight sectors on disk zero
and one on disk one. Fail the first write after 0, 1, 7 or 8 sectors.
Call the drain twice with a limit of 16 sectors, optionally replace
sector zero, then flush successfully.

The first two variants reported 16 sectors written on the first
call, including all eight from the failed request. Both lost bytes
in six of eight cases, up to 4096 bytes. The further trial stopped
after the failure, reported zero and retained all 24 dirty sectors.
The second drain wrote the other 16, including the second disk.
Retry matched every byte in all eight cases, including the newer
sector. This covers the synchronous drain used under pressure.
Interrupt-driven completion is separate.

With all 256 entries held on disk zero, writing one sector on disk
one bypassed the cache. All variants transferred the bytes. Only
the further trial issued a drive flush for disk one at the following
explicit flush. These calls count requests to a stub drive.

### H02b retry under memory pressure

[Two host models](bench/h02b-save-host.json) exercised a 256-sector
cache on two memory disks and simulated ATA callbacks on a separate
1280-sector cache. The first model compared the preceding bounded
drain trial (pressure3), a limit on forced writes and a rotating
cursor when the sort allocation fails (sync4), and the same changes
with delayed retries on a disk that failed explicit flush and held
entries during background transfers (save5).

| Without the sorted list | pressure3 | sync4 and save5 |
|---|---:|---:|
| One pending sector, limit 8, count returned | 8 | 1 |
| Eight pending, zero time, sectors attempted | 8 | 0 |
| Eight pending, limit 1, sectors attempted | 8 | 1 |
| Eight pending, 2 ms at 1 ms per sector, attempted | 8 | 2 |
| Two disks, limit 1, sectors attempted on first failure | 16 | 1 |

With all 256 entries waiting on a failing drive, a transfer of
eight sectors on the other drive caused 32 failed requests for
space on pressure3. Both read and write fell to two requests each
on sync4 and save5. The final bytes matched after recovery.
The time budget limits starting another transfer. A single request
may take longer than the budget.

Next, queue eight sectors per drive and explicitly flush only the
failing drive every 250 ms for 2.5 s. Check the one-second timer
after each attempt. The first two trials kept resetting the common
clock and left both drives pending. Only save5 wrote the healthy
drive, leaving eight sectors pending for retry.

The second model ran 12 scenarios with and without one failed
transfer each. The direct write fix alone (pintrial) lost up to
128 sectors in ten of the 12 error cases. A full rewrite and a
hinted overwrite happened to replace all the missing data. On
save5 all 24 final disk images matched, including a newer write,
pressure, immediate completion, refused submission and a separate
held reference. The checks also required zero leaked references.
These are host checks. Device removal, failure of the drive's own
flush command and loss of power are outside the model.

### H02b retry and delayed completion

[Host checks of the completion path](bench/h02b-retry-irq.json)
added a second ATA disk, a wrapping clock and a completion outside
the guest interrupt path. The first combined version (save5) kept
the bytes on the healthy drive but never asked it to flush in three
fault scenarios. In the inline failure case it attempted the failed
drive 45 times over 45 simulated ticks of 100 ms. The next two
versions issued the healthy flush in all three scenarios and made
five attempts in the inline case. Under a one-page frame limit both
waited for an outstanding write and obtained the next entry.

If the interrupt could not report the last completion, the first
two versions still held all eight slots at the next idle check.
The working cache (save7) released all eight in both cases. It
restored eight dirty sectors on error and none after success.
The 24 transfer and completion checks again matched every byte.
The new cache defers automatic writes on the failed drive for a
second. A second bounded drain in the earlier pressure test now
writes just the healthy drive's eight sectors. Explicit flush still
tries both immediately.

### H02b background retry after cold boot

[Nine plain QEMU 486 boots](bench/h02b-save-media.json) used 20 MiB,
unmodified guest transfer paths and a common BGFILE. For each build
locate four 32 KiB files on a clean copy, then repeat on another
copy with one ATA error in file 1 and one in file 3. The targets
were sectors 14023 and 14151 for I09 and dwrite, 14027 and 14155
for save7. Check the resulting cluster chains against the clean
copy. The program held file 1 open during write-back and closed
file 3 before write-back. Files 2 and 4 were controls.

| Writer | Wrong bytes, file 1 | File 3 | Files 2 and 4 | Cold reader exit |
|---|---:|---:|---:|---:|
| I09 | 18360 | 16320 | 0 | 1 |
| dwrite | 18360 | 16320 | 0 | 1 |
| save7 | 0 | 0 | 0 | 0 |

All same-boot reads passed. The bytes on the volume and the cold
reads agreed in all 12 files. All nine read-only FAT checks passed,
including the two volumes whose data were wrong. The cold reader
used one common H02b image with BGREAD and no injected error.

The save7 writer used the new cache with the same KERNEL32 as
dwrite. The test isolates the cache. The full retry8 build also
changes KFS and KERNEL32 commit handling.

### H02b commit errors by disk

[Two simulated disks](bench/h02b-commit-disks.json) exercised the
working KFS commit and KIO branch of FlushFileBuffers. For each
of four failures (transfer, directory read, directory update,
FAT32 volume information), fail neither disk, either disk or both.
Commit through either open file or through the kernel's global
request. Repeat with and without memory for the sorted list.
The model uses the project operation numbers, the actual cache
and stub handles, metadata and drive commands.

All 96 combinations returned the expected result. A file on a
healthy drive succeeded despite an error on the other. A failed
target returned 31 and an invalid handle returned 6. Retrying
after recovery cleared pending changes. An error on another file
of the same disk can still affect the result. This does not repair
lost metadata at final close or failed unmounts, propagate an ATA
FLUSH CACHE status or change the DOS path.

A clean i486 build (retry8) matched the candidate kernel and DLL
(commit8) byte for byte. KERNEL32 retained base 0xBFF70000,
299008 mapped bytes, no imports and the same 571 names and
ordinals. The local `check-kernel` passed without sanitizers.
Keep the 486 guest checks separate from these models.

### H02b explicit commit on two ATA drives

[Twelve plain QEMU 486 boots](bench/h02b-commit-media.json) used
20 MiB and separate FAT16 disks C and D. Use a clean copy of each
configuration to locate the files, then repeat with four single
write faults on disposable volumes. Each pair of files received
32 KiB per drive before the first FlushFileBuffers. In order,
fail C and commit C, fail C and commit D, fail D and commit C,
then fail D and commit D. Retry both handles after each first
call. Inspect both FAT images directly. The table shows the
first call's error (0 for success) in each case.

| Kernel | KERNEL32 | C/C | C/D | D/C | D/D | Wrong bytes after retries |
|---|---|---:|---:|---:|---:|---:|
| I09 | I09 | 0 | 0 | 0 | 0 | 67320 |
| dwrite | dwrite | 0 | 0 | 0 | 0 | 67320 |
| save7 | dwrite | 0 | 0 | 0 | 0 | 0 |
| retry8 | dwrite | 0 | 0 | 0 | 0 | 0 |
| save7 | retry8 | 0 | 0 | 0 | 0 | 0 |
| retry8 | retry8 | 31 | 0 | 0 | 31 | 0 |

In the data, c8kernel and c8dll denote the two intermediate
combinations. The combined build commit8 matches retry8 byte for
byte. Each first call on a clean image and every retry succeeded.
All 24 read-only FAT checks passed. The 96 files included four
incorrect files apiece on faulted I09 and dwrite. Every other
file matched. The cache fix retained the data. Both the service
and its caller had to propagate the error to report it correctly.

The fault was a data transfer error. A device failing the FLUSH
CACHE command, failure to write a directory entry at final close
and two files sharing a failing disk still need separate checks.

### H02b retry file controls

[Ten plain QEMU 486 boots](bench/h02b-retry8-files.json) used 20 MiB.
KFS and FATFSD returned error 4 after 124 opens without leaving an
empty file. Only the allocation refusal build returned 8 on demand.
Short and long names, the alias, replacement and a DOS remount passed.
The large file hash matched across the remount. After opening 123
files, a create on the second disk succeeded. All 123 patterns on
the first disk and the second disk pattern matched.

The full disk accepted 33279 bytes and rejected the next append
with error 112. FILECTRL recorded eight concurrent reads, the
standalone writer 14. Both 2 MiB patterns matched, including the
standalone cold read. All 15 offline FAT checks returned zero.
One successful run does not exclude intermittent reader stalls.

[Three integration boots](bench/h02b-retry8-main.json) of retry8
on plain QEMU 486 with 20 MiB passed 140 checks each. W32TEST,
CONTEST, DBGTEST and W16TEST passed, with the two expected W16FAIL
refusals. The only watchdog report in each boot was the deliberate
hang ended by Ctrl+Alt+Del. Audio, kernel log and read-only FAT
checks passed. The three disks used 29722 clusters each. KERNEL32
retained the 571 names and ordinals, base 0xbff70000 and image
size 299008 bytes. These tests precede the partial append fix.

### H02b retry desktop and memory

[Three rotated rounds](bench/h02b-retry8-desktop.json) compared I09,
dwrite and retry8 with identical desktop and memory workloads on
QEMU 486 with 20 MiB. All 17 desktop metrics met the limits against
fixed I09, saved dwrite and both fresh controls. The new boot times
were 2819.044, 2762.631 and 2760.319 ms. Their median was 2.22%
above fixed I09 (2702.643 ms) and below the repeat medians of
2927.546 and 2818.001 ms. Keep the 3917.582 ms fresh I09 boot.

| Median | Fresh I09 | Fresh dwrite | retry8 |
| --- | ---: | ---: | ---: |
| Desktop free KiB | 15468 | 15468 | 15464 |
| Idle CPU % | 0.468 | 0.478 | 0.486 |
| Idle free KiB | 15476 | 15476 | 15472 |
| Minimum free KiB | 15268 | 15268 | 15264 |
| Free KiB after workload | 15388 | 15388 | 15384 |
| Retained counter KiB | −24 | −24 | −24 |

The four KiB cost was present at idle in every round. Host model
compilation overlapped part of the memory runs. The desktop timing
runs had finished before that compilation.

[Kernel layout](bench/h02b-ata-layout.json) accounts for the extra
page. With retry8 the kernel image crossed a 4096-byte boundary.
The zero-initialized area still occupied 144 pages but started
one page later. Grow9 also occupies 299 kernel pages against 298
on I09 and dwrite. In a separate build on grow9, placing the two
DMA probe buffers in the existing page-aligned section eliminated
one page of padding. Both buffers remained on distinct aligned
pages. The file size stayed at 631676 bytes. Check the resulting
298-page kernel in both PIO and DMA guests.

### H02b IFSMgr commit results

[A 32-bit host model](bench/h02b-ifs-commit-model.json) calls the
IFSMgr handle and dispatch code with a synthetic provider hook.
Use a duplicated handle, inject ten pairs of request errors and
return values and follow each with a successful retry. The original
returned zero in all ten cases. The trial returned 29 for a write
fault and propagated a real error 1 even though an absent commit
method still succeeded. A nonzero request error took precedence.
The existing handling of pending status and other negative values
was unchanged. All retries succeeded and preserved two references,
position and length. Invalid, search and kernel-only handles
returned 6. This does not cover late asynchronous failures or
the DOS redirector.

### H02b partial append and reserved clusters

[Host model](bench/h02b-short-growth.json) with the KFS write,
last close and cache code and FAT16 allocation functions. Use
a small memory disk with two FAT copies and four sectors per
cluster. Submit one 32 KiB portion of a 96 KiB call. In 19 cases
fail the first direct part, either before transferring it or after
17 sectors. Include ten controls without errors. Verify the count,
the accepted bytes, directory length, allocated cluster count and
agreement of both FAT copies after dropping the cache.

In retry8, 12 of the 19 failures left an incorrect directory length
and all 19 left extra clusters allocated. For example, appending
to a one-byte file completed 511 bytes in its first sector. After
the next transfer failed the caller saw 511 bytes written and the
open file had length 512. Last close left length 1 and 17 allocated
clusters. The error return bypassed the dirty flag and left the
space reserved for the whole request.

The repair marks the node dirty when part of the write succeeds
and trims the unused end of an extension. It leaves the old end
of an overwrite intact. Counts matched retry8 and all 29 directory
sizes and cluster counts matched expectations. This experiment did
not fail the FAT update itself. It does not promise rollback of any
part of the failing direct transfer that already reached the medium.

[Six QEMU boots](bench/h02b-short-growth-486.json) on a plain 486
with 20 MiB repeated the one-byte case. Append 96 KiB to a file
containing X. Use a clean control to locate the data sectors and
inject one ATA write error in the direct part on a separate copy.
All three error cases returned 998 and showed position and size 512
before close. Check the directory and file bytes after reopening,
then inspect the disk and both FATs offline with read-only fsck.

| Failed append | Count returned | Reopened length | Clusters | fsck exit |
| --- | ---: | ---: | ---: | ---: |
| I09 | 0 | 1 | 17 | 1 |
| retry8 | 511 | 1 | 17 | 1 |
| grow9 | 511 | 512 | 1 | 0 |

The first two images had a chain longer than the directory length
required. Neither image was repaired. On grow9, X and all 511
accepted bytes survived. Each clean control returned 98304 and
left 98305 identical bytes in 49 clusters with fsck exit 0.

A clean build of the working kernel matched the grow9 kernel
byte for byte. KERNEL32 matched retry8. The new `shortwrite` test
in `make check-kernel` uses the file node routines from kfs.c and
a memory disk. Six cases check the accepted count, size, file
contents and both FAT copies after close and cache removal.
The test caught the missing metadata update on retry8. All six
passed on grow9 with host GCC without sanitizers.

### H02b background completion on the 486

[Two diagnostic boots](bench/h02b-background-486.json) used plain
QEMU 486, 20 MiB and the same default KERNEL32. Each wrote four
different 32768-byte patterns on a separate FAT16 copy. For files 1
and 2 the handle stayed open for 2500 ms. Files 3 and 4 closed before
the wait and reopened afterwards. The probe then called
FlushFileBuffers, closed, reopened and checked every byte.

For files 2 and 4 only, report a transient error to the cache after the
first successful asynchronous ATA completion. The disk had already
accepted the write. Q denotes submission, C a successful completion
and T the simulated error sent to the cache.

| File | Closed before writeback | Original | Trial |
|---|---|---|---|
| 1 | No | QC | QC |
| 2 | No | QCT | QCTQC |
| 3 | Yes | QC | QC |
| 4 | Yes | QCT | QCTQC |

Only the trial resubmitted both affected writes. Neither control
was written twice. All eight files matched directly on disk, both
read-only FAT checks passed and the same probe binary ran on each.
This tests the response to a reported completion error, including
after close. It leaves an actual failed transfer, failure to save
the directory entry at final close and drive flush errors open.

### H02b failed background transfers

[Two further 486 boots and two cold reads](bench/h02b-media.json)
repeated the background check on disposable FAT16 copies. In these
boots QEMU's blkdebug rejected the first write overlapping sector
14023 and the first overlapping sector 14151. Both sectors were
unallocated in each input and their positions within BG1 and BG3
were checked against the previous boot and the resulting FAT chain.
The host used write errors reported to the guest. E below denotes
an actual error completion on the emulated disk. BG2 and BG4 kept
the [reported-error controls](#h02b-background-completion-on-the-486).

| File | State at writeback | Original | Trial | Wrong bytes, original | Wrong bytes, trial |
|---|---|---|---|---:|---:|
| BG1 | Open | QE | QEQC | 18360 | 0 |
| BG2 | Open | QCT | QCTQC | 0 | 0 |
| BG3 | Closed | QE | QEQC | 16320 | 0 |
| BG4 | Closed | QCT | QCTQC | 0 | 0 |

The same-boot reads returned the expected bytes in every case.
Direct comparison on disk found **34680 wrong bytes** on the original
control (bgcurrent). For cold reads, copy each resulting image, confirm the four
data files are unchanged and boot the default H02b kernel and KERNEL32
with an identical read-only probe and no injected faults. The probe
returned 1 on the original control and 0 on the trial. Every mismatch
count matched direct inspection. All four read-only FAT checks
returned zero.

This isolates two single failures of data transfer. A failure to save
directory metadata at the last close, repeated errors and drive flush
failures remain open. Keep the pinning trial separate from the write
scheduling experiment.

### H02b metadata at final close

[Four boots](bench/h02b-close.json) isolated a directory update from
sector writeback. Each writer on plain 486 with 20 MiB created three
files of 32760 bytes, flushed them and appended one, two or three
bytes. All three appends fit the last allocated cluster. CloseHandle
returned success, then the test waited 2400 ms and reopened each
file. Separate cold boots of the same volumes used the default
kernel and a read-only probe.

The diagnostic kernel declined the first directory update at final
close for file 2 and up to two attempts for file 3. File 1 was the
control. E denotes a failed update, C an accepted one.

| Append | Expected length | Current sequence | Current cold length | Trial sequence | Trial cold length |
|---|---:|---|---:|---|---:|
| 1 byte | 32761 | C | 32761 | C | 32761 |
| 2 bytes | 32762 | E | 32760 | EC | 32762 |
| 3 bytes | 32763 | E | 32760 | EEC | 32763 |

The current kernel discarded the file node after the failed update
so file 3 never saw a second attempt. The trial kept its dirty
metadata and zero-reference node until a later sync succeeded, then
released the slot. Same-boot lengths and direct FAT inspection
agreed with the cold lengths. Every readable byte matched the pattern.
All four read-only FAT checks passed.

These are simulated directory update failures. No new clusters were
allocated during the append. A pending update must stay associated
with its own file.

### H02b operations after close

[Four plain 486 boots](bench/h02b-close-ops.json) used the same DLL
and 20 MiB. After one simulated refusal the test immediately renamed
the file and reopened it. After up to two refusals on another file it
reopened, closed, deleted and recreated that file. The test retried
failed operations after 2400 ms. A third file pattern identified any
stale update to the replacement.

| Kernel | Immediate rename | First / later length | Length before delete | Immediate delete | Replacement |
|---|---|---:|---:|---|---:|
| Default, no fault | OK | 32762 / 32762 | 32763 | OK | 32761 |
| Current, fault | OK | 32760 / 32760 | 32760 | OK | 32761 |
| Delayed retry | Error 5 | 32762 / 32762 | 32763 | Error 5 | 32761 |
| One immediate retry then retain | OK | 32762 / 32762 | 32763 | OK | 32761 |

A pending node still counted as an open file for rename and delete.
Both operations passed on retry. In the last row the first refusal
cleared on the immediate retry. After two refusals the close of the
reopened handle gave the third attempt. This sequence does not cover
an immediate delete following two refusals without reopening.
Direct file inspection confirmed the final lengths and patterns.
All four read-only FAT checks passed.

### H02b file node limit

[12 host tests](bench/h02b-nodes.json) exercised node allocation,
last close, sync and FSD unmount from kfs.c. The directory was in
memory. A simulated fault rejected either every directory read or
every update on the first volume until recovery. Both operations
on the second volume remained available. Each test closed 128
different dirty files, tried another volume, opened file 22 again,
then called sync or FSD unmount while the fault was active. One
more sync ran after recovery.

| Case | Pending after 128 closes | Open on second volume | File 22 current | Wrong entries after recovery with sync | Wrong with unmount |
|---|---:|---|---|---:|---:|
| Either build, no fault | 0 | Yes | Yes | 0 | 0 |
| Current, either failure | 0 | Yes | No | 128 | 128 |
| One retry then retain, either failure | 128 | No | Yes | 0 | 128 |

The trial recovered all updates on a mounted volume but exhausted
the global table. A second attempt at each close doubled the initial
attempts to 256. On remount, fat_mount_fsd calls kfs_fsd_unmount,
which drops the old nodes and cache even when node_sync fails.
The host test exercised the latter routine directly. It did not
simulate media replacement. Require a failure path before dropping
the old volume, keep capacity for unrelated files and never apply
a pending update to replacement media.

### H02b admission and unmount

[18 more host tests](bench/h02b-node-limit.json) called op_open
on 128 distinct new names. The test either closed each file before
creating the next or kept them all open until the last create.
Directory read or update failed on the first volume until after
the first unmount attempt. The model counted calls that created a
directory entry before the kernel rejected the open. The directory
and cache were simulated.

On either fault the earlier retry trial exhausted the table. An
attempt to create a file on volume 2 reached fat_create_long before
returning error 4. The model counted one unwanted entry. The next
trial checked capacity and pending metadata before creating a name.
It also refused to drop a volume while a metadata update failed.

| New trial | Successful creates | Pending | New read on volume 1 | Create on volume 2 | First unmount | Wrong after recovery |
|---|---:|---:|---|---|---|---:|
| Normal, either order | 128 | 0 | OK | OK | OK | 0 |
| Persistent fault, sequential | 1 | 1 | OK | OK | Error 31 | 0 |
| Persistent fault, held together | 128 | 128 | Error 4 | Error 4 | Error 31 | 0 |

In the sequential case 127 creates returned an error before creating
a directory entry. In both failure cases the volume stayed mounted
until the next attempt succeeded. No rejected create reached the
directory. This leaves the all-open case unresolved.

### H02b capacity for a second volume

[Six host runs](bench/h02b-node-reserve.json) allowed one extra
file node only when a failed final close on another volume occupied
a slot. The node took 124 bytes in the model. The normal limit stayed
at 128 live nodes.

* With 128 live files, another create returned error 4 before any
  new directory entry was made. No-fault runs finished with zero
  pending files in either order.
* After 128 failed closes, one new file on the second volume could
  be created, reopened and updated. An additional distinct file was
  refused. The first volume still could not open an unrelated file.
  Reopening 127 pending files preserved their lengths. At the live
  limit an alias still worked and the next distinct reopen failed.
* Both failure modes kept the affected volume mounted on error 31.
  All pending updates succeeded after recovery.

This checks a bound for one additional file only. A guest trial must
cover other users of the node index, two failing volumes, a new mount
and delayed retries under timer load. The normal kernel has no extra
slot.

### H02b two-disk controls

[Six setup boots](bench/h02b-pressure.json) showed why a second
drive letter was insufficient for the file node test. Five boots
used two copies with identical sector 0. The kernel could not
uniquely match the ATA disks to BIOS units. On a fresh secondary
copy, changing just its MBR disk ID resolved those mappings but
both FAT16 volumes still had serial C9775D1F. DOS kept the drives.

All six boots opened 36 files, hit error 4 and could create another
file on drive D after closing the first group. No injected directory
failure occurred. Exclude all six from the kernel comparison.

### H02b two volumes at the node limit

[Five boots](bench/h02b-pressure.json) with distinct disk IDs and FAT
serials placed C and D on separate ATA drives in KFS. PRESS ran on
a plain QEMU 486 with 20 MiB. Each run created and read a control file
on D, kept a control handle on C and opened 123 data files on C before
error 4. The next name was FC123.DAT. After committing 310 bytes per
file, the test appended one byte and closed each file. Four builds
refused directory updates at final close for these 311-byte files
until the test committed the control file. During that interval it
tried to create ROOM.DAT on D and write 310 bytes there.

| Kernel | Refusals | Pending | Rejected C name present | ROOM.DAT on D | Stale lengths after recovery |
|---|---:|---:|---|---|---:|
| Default, no fault | 0 | 0 | yes | 310 bytes | 0 |
| Default with fault | 123 | 0 | yes | 310 bytes | 123 |
| Retry then retain | 246 | 123 | yes | error 4, empty file | 0 |
| Also check capacity before create | 246 | 123 | no | error 4, absent | 0 |
| Also reserve one node for another volume | 246 | 123 | no | 310 bytes | 0 |

The default left an empty file even without an injected fault.
With the fault, each of the 123 files still had length 310. Reopen
checks and direct FAT reads agreed. All ten read-only FAT checks
passed, including the disks with incorrect lengths. The extra
124-byte node covered one other file in this test. Retry, reserved
capacity and unmount handling remain experimental.

### H02b capacity check before create

[Four NODECAP runs](bench/h02b-cap-files.json) used the same program
on fresh FAT16 volumes, plain QEMU 486 with 20 MiB. Each held 124
files open in a new directory and got error 4 on N124.DAT. After
releasing one file, the test looked up N124.DAT and tried CREATE_NEW
again. The separate PRESS program kept one more control file open,
accounting for its lower count of 123.

| Build | Name present after refusal | CREATE_NEW after one close | Client exit |
|---|---|---|---:|
| I09 | yes | error 80 | 1 |
| H02a | yes | error 80 | 1 |
| H02b default | yes | error 80 | 1 |
| H02b with capacity check | no | success | 0 |

The kernel checks for a free node before creating a missing name in
op_open. The scan runs only once the table has reached its high-water
limit. Rebuilding without this change reproduced the previous kernel
byte for byte. KERNEL32 was unchanged. This covers KFS. The FAT
driver through IFSMgr uses a different create path.

Five more boots exercised the changed kernel. PRESS left no rejected
entry on C and wrote 310 bytes to D. All 123 lengths and patterns
matched. FILECTRL verified 2 MiB and ran LOADTEST. The full disk
returned 33279 bytes then zero with error 112. The separate WRITEC
writer still reported **zero concurrent reads**. The entire pattern
matched on disk and after reboot. All ten read-only FAT checks passed.

### H02b capacity on Windows 98 SE

[Two SE boots](bench/h02b-cap-se.json) on plain QEMU 486 with 20 MiB
used separate FAT32 snapshots. The first ran the same NODECAP binary
as win98rw. The second raised the array and reporting limit from 300
to 8192. Both opened every file and closed every handle. Only the E9
messages were observed. The second count is a lower bound for this
profile. Neither boot reached an error, so the SE failure code and
retry behaviour remain unknown. The KFS fix does not raise the limit.

### H02b capacity check compatibility

[Three main boots](bench/h02b-cap-main.json) on plain QEMU 486
with 20 MiB each passed the same 140 checks as I09 and H02b
default. The input sequences matched. All three boots reported
W32TEST, CONTEST, DBGTEST and W16TEST success, two expected W16FAIL
refusals and only the intentional watchdog. The three kernel logs
and audio recordings (39.333, 39.540 and 39.578 s) passed. All three
read-only FAT checks returned zero with 29721 clusters used. KERNEL32
retained all 571 export names and ordinals, its fixed base and its
mapped size. The local main group does not cover full Linux CI.

A separate GNU Make build from an empty output directory produced
byte-identical W98RW.SYS, KERNEL32.DLL, NODECAP.EXE, FATDOS.COM and
FATW32.EXE. The [rebuild record](bench/h02b-cap-main.json) lists
the hashes and the sources compared against the dev snapshot
`f99977c`. The Windows cross tools match the other local runs.

### H02b capacity check desktop

[Three rounds](bench/h02b-cap-desktop.json) used fresh snapshots
of I09, H02b default and the KFS capacity check, in that order,
then default, check, I09, then check, I09, default. Each ran on
QEMU 486 with TSC, 20 MiB, Cirrus and icount shift 5.

| Build | Boot 1, ms | Boot 2, ms | Boot 3, ms | Median, ms | Median idle CPU | Median open, µs |
|---|---:|---:|---:|---:|---:|---:|
| I09 repeat | 4087.155 | 2980.585 | 2925.667 | 2980.585 | 0.473% | 307.0 |
| H02b default | 4031.027 | 2870.417 | 2761.846 | 2870.417 | 0.475% | 307.1 |
| With capacity check | 3263.425 | 2871.995 | 2726.376 | 2871.995 | 0.517% | 307.1 |

The new median was 1.578 ms above the default repeat and 0.186 ms
above the saved H02b default. Each first round was the slowest.
Against fixed I09 at 2702.643 ms, the new median was 6.27% higher.
The first two candidate boots exceeded that limit and only the
first exceeded the saved H02b limit. Keep the boot issue open.
The other 16 median checks passed all four comparisons. All nine
boots used 5012 KiB with 15468 KiB free. The kernel stayed at
614 KiB in the size report.

Nine separate MEMCHECK boots on plain 486 rotated the same three
builds in the same order. All finished ten cycles with 15388 KiB
free, compared with a median of 15364 KiB after warm-up. The lowest
sample was 15268 KiB on all three, matching fixed I09. The saved
H02b minimum by median was 15276 KiB. Both its repeat and the new
kernel gave 15268 KiB three times. No retained growth was observed.

### H02b capacity check disk

[The disk series](bench/h02b-cap-disk.json) used separate 20 MiB
boots on QEMU 486 with TSC and 1 MiB/s IDE. Rotate I09, H02b default
and the capacity check through three positions per round. The cold
probe and the copy probe use different programs and disk contents.

| Cold probe, calibrated ms | I09 saved | H02b saved | I09 repeat | H02b repeat | Capacity check | Worst with check |
|---|---:|---:|---:|---:|---:|---:|
| Write gap, 2 MiB | 1631 | 1628 | 1628 | 1630 | 1629 | 1629 |
| Immediate flush | 260 | 235 | 245 | 268 | 240 | 252 |
| Write and flush | 1889 | 1863 | 1876 | 1897 | 1869 | 1881 |
| INI lookup | 484 | 655 | 564 | 529 | 508 | 620 |
| INI peer gap | 33 | 12 | 13 | 19 | 19 | 30 |
| First load | 5 | 3 | 2 | 3 | 3 | 4 |
| 100 warm loads | 246 | 227 | 226 | 238 | 257 | 278 |

Each total sums two intervals from one boot before taking the median.
The capacity change did not resolve the write pause. The 100 loads
ran more slowly by median but the previous build ranged from 211
to 283 ms. The separate guest tick series put write plus flush at
636, 627 and 625 ms for the three fresh builds. The original 428 ms
on this clock also differed from the unchanged I09 repeat. Keep
[the calibration](#checking-the-write-clock) separate.

### H02b loader clocks in the same boot

For [the nine calibrated runs](bench/h02b-cap-disk.json) compare the
two clocks in each interval. The table gives medians in ms. TSC is
the calibrated counter and ticks are GetTickCount in the same boot.
The gap is the longest interval without worker progress during the
100 repeated loads, measured by TSC.

| Build | 100 loads TSC | Ticks | Gap | Hold TSC | Hold ticks | Contender TSC |
|---|---:|---:|---:|---:|---:|---:|
| I09 repeat | 226 | 90 | 15 | 340 | 102 | 338 |
| H02b repeat | 238 | 94 | 12 | 535 | 101 | 533 |
| KFS capacity check | 257 | 96 | 16 | 528 | 102 | 526 |

Against H02b the repeated loads took +36, +19 and −5 ms by TSC,
or +3, +3 and −5 ms by guest ticks. Worker gaps increased by 1, 5
and 4 ms. Repeat with all six build orders on full disk copies.
The contender finished its timed load 1–2 ms faster than the
owner in each run. The owner deliberately slept for 100 guest ms
inside process attach. There is no separate guest tick interval
for the contender. The ratio of TSC to guest ticks ranged from
1.91 to 3.02 during repeated loads and 3.09 to 5.30 during the
hold. A single scale factor cannot explain these intervals.

### H02b matched copy profiles

Use the same disk per build for a full copy and a snapshot in each
of three rounds. DISKWAIT was on, icount off. The 24 boots included
H02a to check the earlier [copy result](#h02b-copy-on-full-disk-copies).
The [recorded order](bench/h02b-cap-disk.json) uses lowercase letters
for full copies and uppercase for snapshots.

| Build | Copy full, ms | Copy snapshot, ms | 4 KiB timer full / snapshot, ms | _hread timer full / snapshot, ms |
|---|---:|---:|---:|---:|
| I09 | 4262 | 3982 | 56 / 40 | 48 / 64 |
| H02a | 4170 | 3952 | 44 / 43 | 46 / 59 |
| H02b default | 4254 | 3936 | 55 / 55 | 66 / 65 |
| With capacity check | 4244 | 3930 | 66 / 44 | 60 / 65 |

Full copies took longer in 11 of 12 pairs. The median within-pair
difference was 285.5 ms, range −54 to +444 ms. On full copies the
new median was 4.84% above fixed I09 (4048 ms), 0.14% below saved
H02b (4250 ms), 0.42% below fresh I09 and 0.24% below fresh H02b.
The worst new full-copy time was 4372 ms. The three H02b full copies
were slower than H02a in each round. On snapshots their median was
16 ms lower. Compare within each disk mode.

The 4 KiB timer was later with the check than with H02b on all
three full copies (73, 66 and 65 ms against 55, 57 and 38 ms).
The saved H02b median was 73 ms, fixed I09 was 108 ms. On snapshots
the difference reversed. Repeat on full copies in reverse order.

### H02b 4 KiB timer repeat

[Three more rounds](bench/h02b-cap-timer.json) reversed the order
of I09, H02b and the capacity check within each round. They used
the original full-copy images without intervening snapshots. The
columns below give the medians of all six rounds in each build and
the median of the six within-round differences, in ms.

| Metric | I09 | H02b | Capacity check | Paired change from H02b |
|---|---:|---:|---:|---:|
| 4 KiB ReadFile, timer lateness | 55.5 | 51 | 65.5 | +13.5 |
| 4 KiB ReadFile, elapsed | 1938.5 | 1956.5 | 1956 | −1.5 |
| 256 KiB ReadFile, elapsed | 1966.5 | 2051.5 | 1960.5 | −63.5 |
| 64 KiB _hread, timer lateness | 60.5 | 61 | 58.5 | −6 |
| CopyFileA, elapsed | 4369 | 4260.5 | 4308 | −25.5 |

In the new three rounds the timer peaks were 32, 69 and 43 ms
with the check and 51, 46 and 51 ms on H02b. The paired median
was −8 ms, reversing the original effect. Keep the six-round
increase under review. Elapsed read time did not show a consistent
increase. The new kernel's worst timer peak remained 73 ms.

[Calibration records](bench/h02b-cap-calibration.json) cover all 18
full copies in the two timer series. In the repeat, the middle H02b
boot reported 7689 idle counter rounds per 100 ms.
The other eight reported 56347–57219. DISKBG divides by the initial
rate. This explains how the uncalibrated CopyFileA peer rate could
reach 411% of that baseline. It is unsuitable for a CPU comparison.
The preceding capacity-check boot had a normal baseline of 57119
but recorded a 32% peer rate during its 4018 ms copy. It completed
126 timer ticks with at most 40 ms of lateness. The low baseline
in the next boot cannot explain this result. The cause is open.
Keep all observations. Omitting that entire round as a sensitivity
check leaves the six-round comparisons above at +9 ms for timer
lateness and −10 ms for copying across the remaining five pairs.

### H02b KFS check in all six orders

[Thirty-six DISKBG boots](bench/h02b-cap-balanced-disk.json) used
full copies without icount on QEMU 486 with TSC, 20 MiB and IDE at
1 MiB/s. Run the six permutations, then repeat in reverse sequence.
Each build occupied each position four times. The first three columns
give medians in ms. The last column is the median of 12 differences
within rounds.

| Measurement | I09 | H02b | KFS | Worst KFS | KFS vs H02b |
|---|---:|---:|---:|---:|---:|
| 4 KiB ReadFile, timer lateness | 44.5 | 53 | 50.5 | 255 | +1 |
| 4 KiB ReadFile, elapsed | 1961 | 1946 | 1946 | 2345 | +7 |
| CopyFileA, elapsed | 4318 | 4327 | 4260 | 4626 | −58 |
| CopyFileA, timer lateness | 69.5 | 64 | 63.5 | 72 | −0.5 |

The earlier +13.5 ms timer difference did not persist at that size.
The peak increased in six pairs, decreased in four and tied in two.
Keep the first KFS boot. Its 4 KiB read took 2345 ms with 255 ms
timer lateness. The other eleven KFS peaks were 26–72 ms. The worst
I09 and H02b peaks were 86 and 64 ms. The slow boot's calibration
was 48522 rounds per 100 ms, within the series range of 34065–57544.
Its copy took 4133 ms. Excluding the entire first round only as a
sensitivity check gives 0 ms for the timer difference and +4 ms for
read time. The outlier remains unexplained.

### H02b timer during repeated loads

[Thirty-six further WAITPROBE boots](bench/h02b-cap-balanced-load.json)
used the same 12 rounds as the [disk repeat](#h02b-kfs-check-in-all-six-orders)
with the original I09, H02b and KFS images. Preparing a separate
test disk overlapped the beginning of the first I09 boot. Keep all
observations. Each row gives medians in ms, the worst KFS sample
and the median change within rounds against H02b.

| Measurement | I09 | H02b | KFS | Worst KFS | KFS vs H02b |
|---|---:|---:|---:|---:|---:|
| First load | 3 | 3 | 3 | 5 | 0 |
| 100 warm loads, TSC | 236 | 247 | 257.5 | 335 | +26 |
| Same loads, guest ticks | 93 | 91 | 89.5 | 109 | −1 |
| Worker gap, warm | 15 | 13.5 | 14 | 24 | +1 |
| Timer lateness, warm | 52.5 | 51.5 | 68 | 79 | +15.5 |
| Large write, worker gap | 1628 | 1629 | 1629 | 1631 | 0 |

The first load still had no peer progress. Across warm loads the
worker gap grew in seven pairs, shrank in three and tied in two.
Worker rates were 5536, 5780 and 5936 iterations per TSC ms by
build median. The timer ran late by an extra 1–31 ms in **all 12
KFS pairs** against H02b. The changes in the idle and hold controls
were 0 and +0.5 ms by paired median.

[Rechecking the logs and image hashes](bench/h02b-cap-clock-check.json)
gave 2697942–2700121 TSC counts per ms, a spread below 0.081%.
Compared to the same I09 image, KFS timer lateness grew in ten of
12 pairs here but in only four of 12 in the shared check series.
That series lacks the H02b image. The capacity check is on the
create path. These observations do not show that it ran on a warm
load. WAITPROBE records the maximum before printing the result,
including a final Sleep(20) after stopping the workload clock.
The next diagnostic records both endpoints of each sleep.

### H02b timer wake locations

[Six rounds in all orders](bench/h02b-cap-wakes.json) added private
timestamps to WAITPROBE on the three images above. For each of
215 sleeps subtract the requested 10 ms from the TSC interval.
All 18 maxima matched the original counter in the same boot.
In all 18 boots a sleep entirely within the 100-load loop produced
the maximum. Discarding boundary and trailing wakes did not change
a single peak.

The medians were 53 ms on I09, 35 on H02b and 39 on KFS. Within
rounds the KFS changes against H02b were +6, −1, +7, +1, −16 and
+25 ms. The paired median was +3.5 ms, and against I09 it was
−12.5 ms. The worker gap changed by +0.5 and 0 ms respectively.
Host checks and a separate build ran during parts of this series.
The diagnostic changed the probe and did not reproduce the increase
in every pair. Keep the original 12 rounds separate.

The two kernels use the same KERNEL32. Opening an existing file
through `kio_open_ro` requests action 1. The extra KFS check runs
only for a new directory entry. The wake locations establish when
the delay occurs. They do not establish that the capacity check
caused it.

### H02b capacity check CPU controls

The last nine of the initial 51 DISKBG and WAITPROBE boots used
icount shift 5 throughout. Use
these only for the independent counter's share of its idle rate.
On I09, H02b and the new kernel the ReadFile medians were all
94%, 98% and 98% with blocks of 4, 64 and 256 KiB. The _lread and
_hread medians were 97% and 98%. CopyFileA gave 42/44/43 on I09,
45/44/43 on the previous kernel and 42/39/44 on the new one.
The new median matched saved H02b at 42%. The original 67% I09
measurement with [other guests running](#disk-and-loader) did not
repeat. Preserve the 39% result for review.

[Comparison data](bench/h02b-cap-comparison.json) give each median
against fixed I09, saved H02b and both fresh controls. The last
two fields subtract the matching control within each round and
then take the median. The order check used the recorded times of
the initial 51 disk, nine desktop and nine memory boots. The nine
additional [timer boots](#h02b-4-kib-timer-repeat) bring the total
to 60 disk boots and are outside this comparison file.

### H02b FATFSD create ordering

[Twenty-four host cases](bench/h02b-fsd-open.json) ran FATFSD's
v_open with KFS node allocation, simulated name lookup, directory
creation and heap requests. Each variant used the short-name path
and a synthetic long name. No IOS traffic or actual long-name
encoding was involved.

| Condition | Current | Trial |
|---|---|---|
| Free slot | File created | File created |
| 128 live nodes | Error 4, name left behind | Error 4, no entry |
| Handle allocation refused | Error 8, name left behind | Error 8, no entry |
| Directory creation full | Error 5, no entry | Error 5, no entry |
| Existing open file, 128 live nodes | Reopened, 23 bytes | Reopened, 23 bytes |
| Replace the same file | Size zero | Size zero |

After removing a capacity or heap failure, CREATE_NEW returned 80
on the original path and succeeded in the trial. The trial checked
for a slot and allocated the handle before calling fat_create_alias.
A failed directory create released the handle. The following
two tests used an IFSMgr mount on an emulated IDE drive.

### H02b FATFSD on the 486

[Eight plain 486 boots](bench/h02b-fsd-486.json) used 20 MiB, C on
KFS and a second FAT16 volume on D through IOS and IFSMgr. All logs
confirmed the built-in FAT provider on D. Try both FSDA.DAT and
`Second file through IOS.dat`. For the capacity cases, keep 124 files
on C open while creating each name on D. Close one handle, check for
the rejected name and repeat CREATE_NEW. Restore the count on C
before testing the long name.

| Failure | Build | Error | Name present | Retry |
|---|---|---:|---|---|
| No free node | I09, H02b default and KFS check | 4 | yes | 80 |
| No free node | FATFSD trial | 4 | no | success |
| Handle allocation | Original provider | 8 | yes | 80 |
| Handle allocation | FATFSD trial | 8 | no | success |

For the heap comparison, leave capacity available and refuse one
allocation on each first attempt. The initial injection skipped
every other allocation. A retry on the old path found the name
already present and never allocated a handle. This let the second
name succeed during setup. Keep those two boots separately. The
repeat used each change of path length to select the first attempt
in this two-name sequence. Both builds logged two refusals. The
table uses this repeat. All sixteen read-only FAT checks passed.
These results precede the shared check in the working kernel.

### H02b normal FATFSD operations

[Eight boots](bench/h02b-fsd-normal.json) ran FATDOS and FATW32 on
plain QEMU 486 with 20 MiB. Each build used one fresh two-disk
setup and a second boot with the resulting data on D. Compare
I09, H02b, the KFS capacity check and that check with the private
FATFSD trial. The C volume stayed on KFS. Each D volume used
FAT16 through IOS and IFSMgr.

* DOS created the report. Win32 appended seven bytes, wrote a
  70000-byte pattern, copied a file and changed its name twice.
  Both APIs read back the files after remount. Long names and
  short aliases matched. Direct FAT reads verified both 12-byte
  files and the full pattern before and after remount.
* A separate probe kept a three-byte file open on D and filled
  the remaining capacity with 123 other files on C. Opening the
  existing short alias read all three bytes. Replacing the long
  name exposed length zero through both handles. The subsequent
  five-byte write was visible to the other handle. The exact bytes
  survived remount in all four cases.
* All sixteen read-only FAT checks passed. This tests successful
  remount of the same medium. The simulated failures below are
  a separate host test.

### H02b FATFSD operation cost

[Nine boots](bench/h02b-fsd-cost.json) compared I09, the KFS capacity
check and the private FATFSD trial in three rotating rounds. QEMU
used 486 with TSC, 20 MiB and icount shift 5. On D, each cycle
created a file, opened it again and replaced it, closing the handle
each time. Deletion fell outside the timed calls. Discard two warm-up
cycles, average 32 cycles and compare the three boot medians for
each operation. Run with both names before and after filling and
releasing the 124 available file slots on C.

Across 12 cases the trial's medians differed by less than 0.62%
from KFS and 0.67% from I09. The largest increase was a short-name
open after releasing the files. Median emulated TSC counts per
open and close were 435616 on I09, 435840 on KFS and 438517 on the
trial. All 18 read-only FAT checks passed. These counts measure the
warm path in this emulator. They do not establish physical 486 timing.

The working kernel now shares the capacity check between KFS and
FATFSD and allocates the FATFSD handle before creating a name.
See the [separate measurement](#h02b-shared-check-operation-cost).

### H02b shared check on the 486

[Ten plain QEMU 486 boots](bench/h02b-room-files.json) with 20 MiB
tested the shared check in the working kernel. The private heap
refusal used a separate kernel. The two-volume tests used the
same diagnostic clients as the earlier provider trial.

* NODECAP opened 124 files on C. The next create returned error 4,
  left no name behind and succeeded after closing one file.
  On D through FATFSD, both names behaved the same way at the
  shared limit. Refusing the handle allocation twice with free
  nodes gave error 8 once per name. Both retries succeeded.
* DOS and Win32 reads matched after remount, including the
  70000-byte file. At capacity the short alias read three bytes,
  replacement made length zero visible, then both handles saw five
  bytes. On two KFS volumes PRESS verified 123 files on C and one
  on D. The full disk accepted 33279 bytes and returned error 112
  on append.
* FILECTRL reported one concurrent read and ran LOADTEST. The
  independent writer reported 32 concurrent reads. Both files
  matched all 2097152 bytes directly on disk and the separate
  writer's file matched on a cold boot. A single run with progress
  does not exclude the earlier stalls. No new wait was enabled.
* All 15 read-only FAT checks passed.

### H02b FSDCAP on three kernels

[Three more boots](bench/h02b-room-probe.json) used one copy of
the [optional FSDCAP probe](testing/win32.md#checking-the-file-node-limit)
built from the repository. Use plain QEMU 486 with 20 MiB, KFS on
C and FATFSD on D. Each kernel allowed 124 simultaneous opens on C.
The first CREATE_NEW for each name on D returned error 4. The
probe then closed one C handle, checked the name and retried.

| Kernel | Short and long names after rejection | Retry | Contents on D after shutdown |
|---|---|---|---|
| I09 | Both present | Error 80 | Both empty |
| KFS capacity check | Both present | Error 80 | Both empty |
| Shared check | Both absent | Success | Both contained `test` |

The first two guests exited the probe with code 1 as expected.
Only the shared check returned zero. Direct FAT reads verified
both file lengths and contents on each disk. All six read-only
FAT checks passed.

### H02b shared check compatibility

[Three local main boots](bench/h02b-room-main.json) on plain QEMU
486 with 20 MiB passed 140 checks each. W32TEST, CONTEST, DBGTEST
and W16TEST passed, with two expected W16FAIL refusals and only
the intended watchdog in each boot. The kernel logs, WAV checks
and FAT checks passed. Each disk used 29721 clusters. The audio
recordings lasted 41.098, 44.163 and 42.086 s. The [seven input
requests](bench/h02b-main-inputs.json) first appeared in the same
order in all 12 logs for I09, H02b, the KFS check and the shared
check. This verifies request order without assuming identical
host input timing.

The local runner used elevated QEMU priority and a longer timeout.
The boots took 198.22, 203.14 and 200.31 s on the host. The median
was 2.70 s above the previous 197.61 s. All three exceeded the 180 s
CI limit. These are compatibility controls, separate from the guest
performance measurements.

A second clean build matched all six binaries byte for byte, including
the kernel, KERNEL32, FATDOS, FATW32, NODECAP and FSDCAP. KERNEL32
retained its fixed base, mapped size and all 571 names and ordinals.

[The Wine DirectX subset](bench/h02b-room-wine.json) ran on QEMU
Pentium III with 64 MiB and SB16 using the i486 binaries. The first
24 of 124 entries matched the reference counts and expected exits.
Seven were expected crashes. The other 17 reported 43190 tests,
217 failures and 211 skips. The only count change against the KFS
check was dsound8, back to 5294 tests from 5292, with zero failures
and two skips on both. This leaves 100 entries untested here.

### H02b shared check desktop

[Nine desktop snapshots](bench/h02b-room-desktop.json) rotated I09,
the KFS check and the shared check. QEMU used 486 with TSC, 20 MiB
and icount shift 5. Keep the first round, including the slow I09
boot. Compare each median against both saved and fresh controls.

| Image | First boot, ms | Second | Third | Median | Idle CPU | File open, µs |
|---|---:|---:|---:|---:|---:|---:|
| I09 repeat | 6882.037 | 2754.419 | 3038.119 | 3038.119 | 0.469% | 307.0 |
| KFS check | 3332.616 | 2871.474 | 2873.438 | 2873.438 | 0.502% | 307.1 |
| Shared check | 3596.387 | 2864.990 | 2926.438 | 2926.438 | 0.493% | 307.1 |

The boot median rose 8.28% above fixed I09 and 1.90% above saved
KFS, and was 3.68% below fresh I09 and 1.84% above fresh KFS.
All three candidate boots exceeded the fixed I09 limit. The first
also exceeded saved KFS. The remaining 16 metrics passed all four
median comparisons. The kernel was 614 KiB and all nine desktops
reported 15468 KiB free.

[Six series on the original I09 image](bench/h02b-room-history.json)
span 2696.607–6882.037 ms across 18 boots. In all five repeats after
capture, the first was slowest. The longest boot also gave the
highest guest tick timestamp at StartUp, 4446 ms. Its entire test
took 43.27 host seconds. The three original runs took 87.05–134.89
host seconds with much lower virtual boot times. Host duration
includes work after StartUp. Keep both clocks and the original
threshold. These observations do not identify the cause.

Nine MEMCHECK boots used plain 486 without icount. After ten file
manager cycles every run reported 15388 KiB free. The lowest sample
was 15268 KiB and retained memory was −24 KiB in all nine runs,
matching the saved I09 and KFS medians. There was no retained growth.

### H02b shared check operation cost

[Nine FSDCOST boots](bench/h02b-room-cost.json) used the same
[workload and clock](#h02b-fatfsd-operation-cost) with the shared
check in place of the private trial. Across the 12 cases, median
changes ranged from −0.67% to +0.63% against fresh KFS and −0.43%
to +1.11% against fresh I09. The largest differences were as follows.
Counts are emulated TSC units per open and close. Each boot averaged
32 cycles after two warm-ups.

| Operation | I09 | KFS | Shared | Worst shared |
|---|---:|---:|---:|---:|
| Short name, open before saturation | 412000 | 414996 | 412224 | 412224 |
| Short name, create after release | 568960 | 570528 | 574101 | 574196 |
| Long name, create after release | 743008 | 750344 | 751272 | 751272 |

The short-name create cost increased in all three rounds against
KFS. The long-name increase against KFS was present in two. All
18 read-only FAT checks passed. These are warm operations on D
through FATFSD. The separate 2 MiB copy runs use KFS on C.

### H02b shared check disk and loader

[Thirty-six full copies](bench/h02b-room-disk.json) rotated I09, the
KFS check and the shared check on QEMU 486 with TSC, 20 MiB and a
1 MiB/s IDE limit. Each row below gives medians of three runs in ms,
then the worst run of the shared check. [All comparisons](bench/h02b-room-comparison.json)
include the original controls and the median differences within rounds.

| Test | Saved I09 | Saved KFS | Fresh I09 | Fresh KFS | Shared | Worst |
|---|---:|---:|---:|---:|---:|---:|
| CopyFileA, 2 MiB | 4048 | 4244 | 4345 | 4251 | 4228 | 4675 |
| ReadFile, 4 KiB blocks, timer lateness | 108 | 66 | 51 | 42 | 47 | 73 |
| ReadFile, 256 KiB blocks | 2287 | 1986 | 1929 | 1918 | 1928 | 1981 |
| _hread, 64 KiB blocks, timer lateness | 89 | 60 | 62 | 48 | 48 | 53 |
| Large write, worker gap, TSC | 1631 | 1629 | 1629 | 1628 | 1628 | 1628 |
| Write and flush, TSC | 1889 | 1869 | 1884 | 1883 | 1870 | 1891 |
| INI lookup, TSC | 484 | 508 | 686 | 506 | 661 | 719 |
| 100 warm loads, TSC | 246 | 257 | 249 | 206 | 283 | 300 |
| Same loads, guest ticks | 124 | 96 | 92 | 91 | 90 | 96 |
| Worker gap during those loads, TSC | 16 | 16 | 13 | 13 | 13 | 20 |
| 100 warm loads, separate tick runs | 197 | 95 | 107 | 122 | 139 | 151 |
| Worker gap, separate tick runs | 25 | 13 | 16 | 16 | 26 | 26 |

The shared check copied in 4228, 4110 and 4675 ms, 4.45% above fixed
I09 by median. Its paired median differences were −117 ms against
fresh I09 and −47 ms against fresh KFS. The 4 KiB timer differences
were +9 and +3 ms. The [calibration](bench/h02b-room-calibration.json)
varied from 32657 to 56472 rounds per 100 ms and the copy worker
reported 80–139%. Use only the separate icount runs for CPU shares.

With icount shift 5, copy worker medians were 41%, 42% and 41% in
fresh build order, against 67% on saved I09 and 42% on saved KFS.
The 4 KiB read medians were 94%, 93% and 94%. Copy times in this mode
were 22320, 24313 and 27366 ms. Even the same KFS image took 8309,
24313 and 27589 ms. Keep these timings separate from throughput.

The shared check added 58 ms per 100 warm loads and 163 ms per INI
lookup by paired median against fresh KFS on the TSC clock. The
same warm loads took 6 ms less by paired median in guest ticks.
The separate tick-only runs showed a 10 ms larger worker gap. Keep
the two clocks and the different runs separate. The large write
still prevented progress for its full duration.

### H02b shared check in all six orders

[Thirty-six fresh WAITPROBE boots](bench/h02b-room-balanced-load.json)
used all six orders of I09, KFS and the shared check, then repeated
them in reverse sequence. Each image ran four times at each position.
Use the same TSC setup and full copies as above. Each row gives the
median of 12 observations per build, the candidate range and the
median of its 12 differences against KFS within the same round.

| Measurement | I09 | KFS | Shared | Shared range | Paired change |
|---|---:|---:|---:|---:|---:|
| First load, ms | 3 | 3 | 3 | 2–4 | 0 |
| 100 warm loads, TSC ms | 236.5 | 246.5 | 233.5 | 193–358 | +32 |
| Same loads, guest ticks in ms | 91 | 90 | 91 | 79–104 | +2 |
| Longest worker gap, ms | 15.5 | 15 | 14.5 | 12–24 | −1 |
| Timer lateness on warm loads, ms | 56.5 | 54 | 64 | 34–82 | +9 |
| Worker iterations per TSC ms | 5494 | 5702 | 5769 | 5126–6330 | +217 |
| INI lookup, TSC ms | 595 | 639 | 541.5 | 505–686 | −29.5 |
| INI lookup, guest ticks in ms | 164.5 | 165 | 164 | 162–167 | −1 |
| Large write gap, ms | 1629 | 1629 | 1628 | 1627–1639 | 0 |
| Write and flush, ms | 1878.5 | 1884.5 | 1880 | 1847–1895 | −4 |

No worker progressed on the first load. Across warm loads the
longest worker gap grew in four pairs, shrank in seven and tied in
one against KFS. The earlier INI slowdown did not persist. Keep the
timing concerns for warm loads. Seven of 12 paired TSC differences
were positive, from −129 to +199 ms overall. Their median and the
difference between build medians have opposite signs. Timer lateness
moved in the same direction as TSC time in every round, though its
worst value fell from 98 to 82 ms. The hold control changed by +85 ms on
TSC and +4.5 ms in guest ticks by paired median. These runs do not
isolate an effect of the capacity check on DLL loading.

### H02b remount through IFSMgr

[Sixty host cases](bench/h02b-remount.json) ran the mount and unmount
code from IFSMgr, FATFSD's mount function and KFS node handling with
synthetic directory, cache and IOS calls. They reused the same medium
and partition with either the same or another volume request packet
address. Run each with a second provider that declines, then one
that accepts. These are call-order
checks with host pointer sizes. They do not simulate replacing media.

* IFSMgr invalidated the old file handle before the next mount.
  FATFSD then tried to commit the previous volume on its next mount.
  The current code accepted all twenty mounts. A failed directory read
  or write left size zero instead of 777 in eight cases. Four cache
  flush failures dropped the pending change. Four FSInfo failures
  went unreported.
* Checking all three results before releasing the old volume retained
  the node and avoided cache drops on all sixteen errors. Returning
  error 31 still sent each request to the other provider. In eight
  cases it took the volume while the first provider retained pending
  changes. After detaching that provider where necessary, all sixteen
  mounts succeeded on retry after recovery.
* Using the existing internal stop code 284 in the trial avoided
  all sixteen fallbacks. All four clean mounts succeeded in each
  variant. Before changing the driver, distinguish retry on the same
  volume from actual media replacement.

### H02b simultaneous directory failures

[90 host cases](bench/h02b-paired-nodes.json) split 128 open files
between two volumes in groups of 1/127, 64/64 and 127/1. Simulate a
persistent directory read or update failure on each volume during
final close, then restore one volume at a time. Try all four pairs
of failures and one clean control with either recovery order.
Check both the recorded size and the first cluster for every file.

* All six clean cases passed on each variant. In the 24 cases with
  two failures the ordinary path released all 128 nodes and accepted
  both new creates. All 128 original entries were still wrong after
  recovery in each case.
* Both private variants retained all 128 pending updates. New creates
  on either volume returned 31 until its directory was accessible.
  A new file on the recovered volume succeeded and saved its length.
  The other volume refused unmount with 31, retaining exactly its
  share of the nodes. Unmount succeeded after recovery. Every original
  size and cluster matched.
* The single spare node made no difference when both volumes had
  pending errors. These are simulated directory calls. The test
  does not submit physical writes or replace the medium.

### H02b holding the directory sector

[Host models](bench/h02b-directory-hold.json) use the file-node code,
FAT16 and the block cache on memory disks. Write four bytes, try
to evict the clean directory sector, refuse a read of that sector
during last close, restore access and flush. On grow9 the data
reached the disk, but the directory length stayed zero. Both trials
held the sector from before the first change until metadata was
published. Neither required a read at close and both saved length 4.

* With all eight available cache slots held by another device,
  both trials refused the initial write before allocating a cluster
  or changing the length. A retry after releasing
  the slots saved the byte.
* Put 128 pending entries on 128 sectors, then on eight shared
  sectors. Refuse reads at last close, fail two successive writes
  of the whole run and let the third through. Both trials preserved
  the leading 05h and the size of each entry. The six short write
  controls passed on each. This checks the directory and cache
  operations, not 128 simultaneous physical disk errors.
* Simulate a disk removal notice with an open dirty file. Both
  the control and the trials held the device number busy until
  last close. Grow9 tried one read from the missing disk. The trials
  released their references before cache removal and tried none.
  Neither changed the offline disk. An artificial control allowing
  reuse despite the busy flag and bypassing the USB driver changed
  15 bytes on grow9 and zero in both trials. The actual USB driver
  rejects such reuse. This does not demonstrate corruption on USB.

Each file node still occupies 124 bytes. On a 20 MiB guest, 128
distinct directory sectors would hold 64 KiB of the 640 KiB cache.
Dir10 tracks a single reference by updating an index on every
acquire and release. Hint11 stores only the last directory slot
and checks if it currently accounts for all references. Otherwise
it scans the range. Compare their cost on the 486 before selecting
either. These models do not establish the identity of a replacement
medium on an IOS route.

### H02b media replacement model

[24 synthetic remounts](bench/h02b-media-model.json) reuse the same
letter, partition offset and length. Route every directory and
cache access to the medium currently present. The old volume has
one open file with size zero on disk and 777 pending, plus a
buffered write. The other medium has a file of size 123 at the
same location. Use the original medium, a replacement with another
serial and a replacement with the same serial. Repeat with the
same and a different request packet address.

| Stop before committing the old volume | Same medium refused | Replacements receiving old changes |
|---|---:|---:|
| No check | 0/2 | 4/4 |
| Different packet address | 1/2 | 2/4 |
| Different FAT serial | 0/2 | 2/4 |
| Model supplies exact medium identity | 0/2 | 0/4 |

When a trial refused a mount, the second provider stayed out and
the pending write completed after restoring the original medium.
The last row assumes knowledge supplied only by the test. IOS reuses
a request packet by drive letter. A serial alone cannot distinguish
a copy. Verify a real change indication and the route of the old
packet before permitting writeback across a media change. The
current FATFSD fixture uses fixed ATA partitions. This simulation
does not establish a guest failure on removable hardware.

### H02b bounded flush

[Six pairs](bench/h02b-slices.json) used snapshots, 20 MiB and
1 MiB/s IDE. The control enabled K32_WRITE_PASS. The trial wrote
at most 64 sectors per batch before giving the peer a turn. After
20 turns it would force a full synchronous flush. Each 2 MiB case
needed nine turns. Three pairs used plain 486, three used the dual
clock on 486 with TSC. Each group reversed order for the middle pair.

| Dual clock, ms | Control median / worst | Trial median / worst |
|---|---:|---:|
| Write | 1631 / 1632 | 1633 / 1634 |
| Write peer gap | 43 / 43 | 43 / 43 |
| Flush | 252 / 253 | 293 / 301 |
| Flush peer gap | 252 / 253 | 7 / 7 |
| Flush timer lateness | 242 / 243 | 33 / 44 |
| Write and flush together | 1883 / 1885 | 1926 / 1935 |

The peer progressed on all three trial flushes and none of the
controls. The trial added 43 ms (2.3%) to median total time and
41 ms (16.3%) to the flush itself. On plain 486 the maximum
per-boot gaps during flush were 74, 75 and 78 ms on the control
and 5, 6 and 6 ms in the trial on the guest clock. All six trial
boots completed the same byte counts. This timing probe does not
check persistence across reboot. Keep batching out of normal builds.

### H02b flush batch sizes

[24 further snapshots](bench/h02b-batches.json) compared the same
post-drain control with three batch sizes. Each clock had three
rounds. In sectors, the orders were full/64/128/256, 256/128/64/full
and 128/full/256/64. All three bounded variants used the same DLL.
The table gives median / worst time in ms from the dual clock.
The total comes from each boot's write and flush together.

| Sectors | Turns | Write gap | Flush | Flush gap | Flush timer lateness | Total |
|---|---:|---:|---:|---:|---:|---:|
| Full | 0 | 43 / 76 | 237 / 254 | 237 / 254 | 227 / 244 | 1867 / 1886 |
| 64 | 9 | 43 / 67 | 266 / 317 | 10 / 14 | 40 / 48 | 1901 / 1945 |
| 128 | 4 | 43 / 70 | 260 / 291 | 63 / 73 | 53 / 54 | 1892 / 1920 |
| 256 | 2 | 42 / 42 | 235 / 247 | 123 / 123 | 114 / 114 | 1877 / 1998 |

The peer made progress on all 18 bounded flushes and none of the
six full flushes. On plain 486 the median / worst flush gaps on
the guest clock were 69 / 73, 6 / 7, 19 / 19 and 35 / 37 ms in
table order. Keep the two clocks separate.

The 64-sector repeat added 34 ms (1.8%) to the median total, after
43 ms in the first series. At 128 sectors it added 25 ms (1.3%).
At 256 the median rose by 10 ms (0.5%) but one write took 1788 ms,
bringing the worst total to 1998 ms. No batch reduced the median
total. The [reader check](#h02b-reading-during-flush) tests the two
shorter batches with actual file calls.

### H02b reading during flush

[30 diagnostic boots](bench/h02b-flush-reader.json) used a separate
reader thread in the writer's process. It repeatedly sought to the
last 32 KiB of a 2 MiB file, read the block through a second handle,
checked the bytes and yielded. The writer opened the measurement
window immediately around FlushFileBuffers. Count only completed
block checks within that window. The largest gap includes the time
to the first check and the time after the last check. These are
cached reads. The [WRITEC control](#file-integrity-and-progress)
checks different blocks during writing and joins the reader before
flushing.

Each row used three QEMU 486 boots with calibrated TSC, 20 MiB,
1 MiB/s IDE and no icount. Times are median / worst in ms. Total
time covers writing and flushing. Each row's check count was the
same on all three boots.

| Build | Flush | Reader gap | Checks | Write and flush |
|---|---:|---:|---:|---:|
| I09 | 313 / 336 | 313 / 336 | 0 | 1965 / 1965 |
| H02a | 313 / 314 | 313 / 314 | 0 | 1966 / 1966 |
| H02b default | 312 / 315 | 312 / 315 | 0 | 1963 / 1971 |
| Optional pass | 312 / 314 | 312 / 314 | 0 | 1965 / 1966 |
| Pass and 64 sectors | 312 / 315 | 65 / 65 | 8 | 1968 / 2014 |
| Pass and 128 sectors | 312 / 319 | 125 / 127 | 3 | 1970 / 1976 |

Compared with the optional pass, the 64-sector total changed by
+48, +3 and +3 ms. The 128-sector differences were +4, +12 and
+1 ms. The shorter batches gave better progress but included the
slowest write at 1705 ms.

One plain 486 run per row measured gaps of 312, 318, 312, 319, 61
and 127 ms on the guest clock and reproduced all six check counts.
Each writer reopened and verified the full file. Direct inspection
matched the 2 MiB pattern on all 24 volumes. A separate cold boot
on each of the six plain volumes verified the file again using the
default kernel and WRITEC. All 12 read-only FAT checks passed.
Keep both batch sizes experimental pending the failure checks below.

### H02b closing during flush

[Six write and six verification boots](bench/h02b-flush-close.json)
used plain 486 with 20 MiB. Keep a duplicate of the writer's handle,
write 2 MiB in 32 KiB calls at 1 MiB/s, then let another thread try
to close the original and duplicate the alias into that same slot
during FlushFileBuffers. Check the file size and shared position
before committing again through the surviving alias.

* I09, H02b default, the KFS capacity check and the optional
  post-drain pass finished flushing before the other thread ran.
  The calls succeeded. These four controls did not exercise reuse.
* Both private batch builds let the other thread close and reuse
  the same numerical handle. The original flush failed with error
  6 at 64 and 128 sectors. Neither replacement changed the offset
  or length. Flushing the surviving alias succeeded.
* Direct reads matched all six patterns. A fresh boot of H02b
  default with WRITEC verified every file on the same data at
  unrestricted speed. All twelve read-only FAT checks passed.

Each build ran the race once. This tests reuse of a slot for a
handle to the same file. The surviving alias keeps the file open.

### H02b failed writes during flush

[Eight write boots](bench/h02b-flush-error.json) used the two private
batch sizes on plain QEMU 486 with 20 MiB at 1 MiB/s. Each wrote
2 MiB, called FlushFileBuffers twice, and reopened and verified the
file. After a completed batch the test refused one transfer beginning
with a matching 512-byte data sector. This simulated a synchronous
write failure without submitting that transfer. Two clean controls
completed both calls and matched every byte.

| Sectors per batch | Refusal | Completed batches | Sectors refused | First result | Retry | Wrong bytes |
|---|---|---:|---:|---|---|---:|
| 64 | Next batch | 1 | 64 | Error 31 | Success | 0 |
| 128 | Next batch | 1 | 128 | Error 31 | Success | 0 |
| 64 | Final synchronous write | 9 | 47 | Success | Success | 23970 |
| 128 | Final synchronous write | 4 | 112 | Success | Success | 57120 |
| 64 | Final write, retain and report | 9 | 56 | Error 31 | Success | 0 |
| 128 | Final write, retain and report | 4 | 112 | Error 31 | Success | 0 |

The full final ranges were zero on the two damaged volumes. The
first started at byte 2073088 and spanned 24064 bytes. The other
started at 2039808 and spanned 57344 bytes. The expected pattern
includes zero bytes, hence the smaller difference counts. On the
128-sector pair, both final failures covered LBA 17943 for 112 sectors.
The two 64-sector tests refused different extents.

The last synchronous path cleared dirty flags on failure and dropped
the flush status. The private retry path kept those sectors dirty and
propagated the cache error. The second call wrote the remaining
sectors. This covers only the injected data transfer. Directory and
drive flush errors need independent checks.


Eight cold boots with the ordinary KFS capacity build and WRITEC
confirmed both failure offsets and all six intact files. The 16
read-only FAT checks passed, including those on the two damaged
filesystems. Checking the file contents independently is essential.

### H02b disk faults on the ordinary build

[diskfault.sh](../scripts/diskfault.sh) puts a FAT16 disk D: behind an
NBD server that fails requests when the guest asks for it. QEMU 8.2.2,
486, 20 MiB, IDE, ordinary builds of main `5873f1f` and of the fix (#550).
[Numbers and hashes](bench/h02b-disk-faults.json). One run per build and
route, then a cold boot of the same disk without faults.

| Fault | Reported by main | Reported by the fix |
|---|---|---|
| FLUSH CACHE fails, FlushFileBuffers | success | error 31, through IFSMgr 29 |
| Write fails, FlushFileBuffers, kernel's drive | error 31 | error 31 |
| Write fails, FlushFileBuffers through IFSMgr | success | error 29 |
| FLUSH CACHE or a write fails, INT 21h AH=68h | success | CF |
| Write fails, volume lock 440Dh/084Ah | locked, old data written later | refused, the next one succeeds |
| Directory sector unreadable at the last close | success, 500 of 1500 bytes lost | success, all 1500 bytes there |
| Directory sector unreadable before a write | success, the write lost | the write fails, the file as it was |

Every second attempt after a failure succeeded on both builds. On the
fix all four files matched after the cold boot on both routes and
fsck.fat found nothing. On main LATE.DAT kept its old length on both
routes, and fsck.fat found DOS.DAT shorter than its length after the
lock. With 8 MiB the fix gave the same results.

The [bench](#results) on the 486 profile, five pairs with -icount, median
of main and of the fix: reading 256 KiB 7.436 and 7.468 ms (+0.4%), a small file
876.0 and 880.0 µs (+0.5%), writing 256 KiB 10.601 and 10.679 ms (+0.7%).
The kernel takes one page more. A boot issued the same ATA commands
apart from one more read of the larger kernel file. boot_ms varied from 3.3 to
6.7 s on both and shows no difference.

### H02b drive caches behind USB and IFSMgr

What a drive keeps in its own cache, 2026-12-23, QEMU 8.2.2, ordinary builds of
main `c07c962` and of [#678](https://github.com/Ultrarr/win98rw/pull/678).

- **Windows 98 SE** (QuickInstall micro, `ESDI_506.PDR`, commands traced with
  `ide_bus_exec_cmd`, one run): FlushFileBuffers, closing a written file, a write with
  FILE_FLAG_WRITE_THROUGH and the shutdown sent no FLUSH CACHE. It has no
  USB mass storage driver of its own.
- **Faults.** With `PARTS="usb usbfsd"` of [diskfault.sh](testing/win32.md#disk-faults) main
  reported success for a failed drive flush on both routes. The change reports
  an error and the next flush succeeds. All six parts passed, the two
  through IFSMgr also with SE's DISKTSD and VOLTRACK.
  [volswap.sh](cleanroom/fatfsd.md#removable-disks) passed with the own file system, the
  FSD and SE's VFAT.
- **Mounted again.** A trial kernel mounted the fixed D: again every 300 ms
  during `PARTS=fsd`. With the FSD of main FAULTCHK ended with error 31 and lost a
  file. With the change it passed and the volume stayed the same.

Times on an emulated USB stick (UHCI, plain 486, 20 MiB), in ms, three rounds
in each of two boots. QEMU's stick answers at once, so this is the cost of the command only:

| | main | Command after every close | Now |
|---|---:|---:|---:|
| 100 files of 4 KiB, removable | 1599–1648 | 1815–1871 | 1587–1647 |
| 5 MiB and a flush, removable | 4387–4438 | 4388–4415 | 4397–4436 |
| 5 MiB and a flush, fixed | 4395–4409 | 4393–4430 | 4396–4407 |
| Commands in all three rounds, removable | 0 | 303 | 6 |

IDE is as before: in two pairs of [flushgap.sh](testing/win32.md#pauses-while-files-are-flushed), taken with
the second variant, flushes differed by at most 11 ms of about 800, in either direction. No real USB
drive was measured.

### H02b flush in the background

`FlushFileBuffers` wrote everything inside the kernel, so nobody else ran until the
drive was done. Now the [background write-back does it](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)
while the caller waits. [flushgap.sh](testing/win32.md#pauses-while-files-are-flushed) measures
it next to a busy peer process: QEMU 8.2.2, plain 486, 20 MiB, an IDE disk that takes 12 ms a
seek and 1536 KiB/s, main `00339a0` and the change, medians of three pairs, and
Windows 98 SE (two runs) on the same virtual drive. [All numbers](bench/h02b-flushgap.json). Milliseconds.

| Longest gap of the peer | main | Now | SE |
|---|---:|---:|---:|
| Flush of 256 KiB | 247 | 2 | 5, 5 |
| Write of 1 MiB in 32 KiB calls | 91 | 3 | 13, 16 |
| Its flush | 277 | 2 | 5, 8 |
| Write of 1 MiB in 128 KiB calls, past the cache | 70 | 48 | 13, 13 |
| Its flush | 40 | 2 | 6, 6 |
| Write of 1 MiB in one call, past the cache | 47 | 48 | 11, 17 |
| 20 times 512 bytes and a flush | 648 | 2 | 13, 14 |

| Write plus flush | Alone, main | Alone, now | Next to the peer, main | Next to the peer, now | Next to the peer, SE |
|---|---:|---:|---:|---:|---:|
| 256 KiB | 267 | 252 | 247 | 234 | 398, 421 |
| 1 MiB in 32 KiB calls | 981 | 974 | 959 | 869 | 1693, 1702 |
| 1 MiB in 128 KiB calls | 811 | 819 | 851 | 853 | 1449, 1633 |
| 1 MiB in one call | 803 | 799 | 838 | 853 | 1404, 1675 |
| 20 times 512 bytes and a flush | 649 | 648 | 648 | 657 | 1094, 1598 |

- **The sum does not grow** with 20 MiB: −9% to +2% next to the peer, which on main got nothing
  during a flush, and within 3% alone, which is the spread of the runs.
- **With 8 MiB** the cache is 256 KiB. Alone nothing changed. Next to the peer 1 MiB
  in 32 KiB calls took 863 and 883 in place of 797 and 799 (+9%), 256 KiB 262 and 273 in place of 251 and 254 (+6%). The gap of the
  long write fell from 759 to 36–61, all flushes to 1–2.
- **A disk without delays.** 1 MiB in 32 KiB calls took 33 and 48 next to the peer in place of 239,
  256 KiB 13 and 17 in place of 9 and 10. The rest stayed.
- **Left.** Writes past the cache still wait 32 KiB at a time. Those are the 48 ms above.
  Making them asynchronous needs a copy of the data, which costs a PIO drive or a
  CF card more than it gives. USB disks, volumes of IFSMgr's and DOS programs flushed as before; [no longer](#h02b-flushes-in-parts).
- **Errors.** [diskfault.sh](testing/win32.md#disk-faults) passed on all three parts. The new part makes a write and
  a FLUSH CACHE fail while two threads flush and a third runs: each flush
  reports the error once and the next one writes the data. On main the third thread got no time, and of two
  flushes at once only the first reported the failure. No data was lost on either.
- **Closing during a flush.** The peer closed the file, wrote more to it or ended the flushing thread,
  and two threads flushed at once. After a restart every file was whole and fsck.fat found nothing. When the closed handle's
  number went to a new file at once (6 of 6 runs), the flush returned error 6, all data of the old file was on the disk
  and the new one was untouched. SE gave out other numbers and success.
- **Model.** `cachetest` commits at random points among writes, background runs and
  failures: a commit that says success has every earlier change on the simulated disk.
- **Cost.** On the [bench](#results), 486 profile: opening +0.0%, reading 256 KiB +0.3%, a small file +0.6%, writing 256 KiB
  10.82 → 11.14 ms (+3.0%, still in the cache), the rest within 0.5%. The kernel is 2 KiB larger, no more RAM is in use.
- **Compatibility.** `check-kernel`, `test-kernel`, `test-kernel32` and `test-dpmi` passed on the 486 build,
  as did INIRACE and WRITEC with a check after a restart. Not run: a physical disk.

### H02b flushes in parts

A flush on a [USB disk](USB.md#mass-storage) or a volume of IFSMgr's, a DOS program's commit and disk reset, and the close that writes
a removable disk out held everybody up until the drive was done. The first two now write [in parts](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)
with the others in between, and a DOS program waits for the background write-back like a Win32 one. [flushgap.sh](testing/win32.md#pauses-while-files-are-flushed)
with `DISK=` and `ARGS=dos`: QEMU 8.2.2, plain 486, 20 MiB, 12 ms a seek and 1536 KiB/s, main `a659fff` and the change, medians
of three runs. [All numbers](bench/h02b-parts.json). Milliseconds.

| | Longest gap of the peer, main | Now | Time next to the peer, main | Now | Alone, main | Now |
|---|---:|---:|---:|---:|---:|---:|
| Flush of 1 MiB, USB disk | 1578 | 41 | 1592 | 2380 | 1588 | 1616 |
| 20 times 512 bytes and a flush, USB disk | 3117 | 87 | 4210 | 5780 | 3799 | 3898 |
| Flush of 1 MiB, removable USB disk (see below) | 1589 | 39 | 1602 | 2322 | 1581 | 1608 |
| Its close (`CloseHandle`), which writes 1 MiB | 1582 | 46 | 1594 | 2355 | 1575 | 1614 |
| `CopyFile` of 1 MiB on it | 1605 | 50 | 1802 | 3099 | 1624 | 2064 |
| Flush of 1 MiB, IDE disk through IFSMgr | 857 | 25 | 871 | 1456 | 785 | 814 |
| 20 times 512 bytes and a flush, the same disk | 1571 | 47 | 2524 | 3691 | 2173 | 2199 |
| DOS: four times 256 KiB and a commit | 952 | 22 | 1493 | 1490 | – | – |
| DOS: 20 times 512 bytes and a commit | 666 | 4 | 1157 | 1178 | – | – |
| DOS: 1 MiB and a disk reset | 784 | 7 | 1297 | 1280 | – | – |
| DOS with 8 MiB: four times 256 KiB and a commit | 964 | 42 | 1472 | 1794 | – | – |
| DOS with 8 MiB: 1 MiB and a disk reset | 875 | 4 | 1372 | 1711 | – | – |

- **The removable USB disk** was the kernel's own file system's in this measurement, not IFSMgr's: the script did not set
  `W98RW_FATFSD=D` for it. It does since #812. Through IFSMgr and the kernel's FAT FSD a flush of 1 MiB next to the peer then takes 2319 ms
  with a gap of 37, the close 2375 and 38, `CopyFile` 2721 and 86 (one run).
- **The time next to a busy program grows** by up to 72% on USB disks and through IFSMgr. On main the other program got nothing
  during the flush, now it gets a turn after every part. Alone the flushes take 1 to 3% longer (256 KiB through IFSMgr 9%).
- **Copying a file that was just written** on a removable disk takes 2.06 s in place of 1.62 alone. The close of
  the source takes over a second and the timer now runs during it, so the cache gives the memory back that it had borrowed and part of the source is read again. On an IDE disk it was so before.
- **With 8 MiB** a DOS program's big writes go through the cache while another program computes, as those of Win32 programs do. 1 MiB
  takes 0.3 s longer then.
- **The lazy write-back** of these disks ran in every timer interrupt without a pause. It leaves the programs as much time as it took.
- **Errors.** All seven parts of [diskfault.sh](testing/win32.md#disk-faults) passed. The first version lost the error of a failed write on
  a USB disk: the retry succeeded and the flush said so. Now a failure since the start counts, as on IDE disks, and
  `cachetest` compares every answer with the failures of the simulated disks. The new part `usbbusy` lets a write and a flush fail
  while two threads flush. `volswap.sh`, which takes the disk out, passed too.
- **Cost.** On the [bench](#results), 486 profile: writing 256 KiB +0.5%, a small file +0.2%, opening and reading within 0.1%, windows and program starts the same. The
  start took 3.06 to 3.28 s on both in four pairs. The code is 4 KiB larger in the kernel and 512 bytes in KERNEL32,
  together 8 KiB of memory in use (5564 KiB). The disk buffers are where they were.
- **Compatibility.** `check-kernel` and the groups `main`, `usb` and `system` of `test-qemu.sh` passed on the 486 build. WRITEC passed `write`,
  `verify` after a restart and `full`. Not run: a physical disk or stick.

### A driver that waits: VFAT.VXD

SE's VFAT.VXD serves D: behind IFSMgr, on a removable USB disk and on an IDE disk. The driver waits inside its
calls, and nobody else ran meanwhile. Now [others do](cleanroom/ifsmgr.md#11-a-drivers-calls-on-a-stack-of-their-own).
[flushgap.sh](testing/win32.md#pauses-while-files-are-flushed) with `VFAT=`, QEMU 8.2.2, plain 486, 20 MiB, 12 ms a seek and
1536 KiB/s, main `1e53ded` and the change (#812), two runs each, 25 December 2026. [All numbers](bench/driver-stacks.json).
Milliseconds, the longer of the two gaps and the mean of the times.

| USB disk | Longest gap of the peer, main | Now | Time next to the peer, main | Now | Alone, main | Now |
|---|---:|---:|---:|---:|---:|---:|
| Flush of 256 KiB | 532 | 49 | 546 | 794 | 557 | 552 |
| Writing 1 MiB | 646 | 29 | 1930 | 3117 | 1904 | 2100 |
| Its flush | 222 | 25 | 232 | 182 | 242 | 142 |
| `CloseHandle` after 1 MiB | 239 | 18 | 238 | 97 | 222 | 108 |
| `CopyFile` of 1 MiB | 699 | 86 | 4200 | 5511 | 3504 | 3637 |
| 20 times 512 bytes and a flush | 61 | 19 | 1110 | 1292 | 755 | 779 |
| 12 small files made, read and deleted while another thread flushes | 356 | 83 | 8700 | 6046 | – | – |
| DOS: four times 256 KiB and a commit | 2344 | 186 | 2866 | 3095 | – | – |
| DOS: 20 times 512 bytes and a commit | 776 | 66 | 1254 | 1437 | – | – |
| DOS: 1 MiB and a disk reset | 643 | 244 | 2797 | 3063 | – | – |

| IDE disk | Main | Now | Windows 98 SE |
|---|---:|---:|---:|
| Flush of 256 KiB next to the peer, time and gap | 2, 2 | 236, 7 | 430, 10 |
| Flush of 1 MiB, the same | 1, 1 | 782, 3 | 1473, 12 |
| 20 times 512 bytes and a flush, the same | 3, 3 | 2243, 3 | 3791, 90 |
| The file after the machine stopped | lost, `fsck.fat` finds errors | complete | – |

- **On IDE a flush did nothing.** The data were in the kernel's cache when VFAT heard that they were written, and FlushFileBuffers
  returned. Now it waits for the disk, as on SE.
- **The time next to a busy program grows** for big writes, since that program now computes during them. Before it stood still.
- **Next to a DOS program** one of the other programs still waited up to 0.24 s for its turn, [corrected since](#directories-and-dos-programs-behind-vfatvxd).
- **Order.** [FSDWAIT](testing/win32.md#callers-that-wait-for-a-file-system-driver) starts six threads that flush, two of them of higher priority. On USB
  they end by priority, then in the order they came, after the one or two that had begun. SE does the same. On main each held the others, so they
  ended in the order they started.
- **Memory.** 24 callers at once take 190 to 300 KiB on USB and IDE, most of it their thread stacks, and give it back. Free memory falls by about
  50 KiB for each crowd on main too. VFAT took 1.1 to 1.9 KiB of the 8 KiB stack.
- **Checks.** `fatvol.sh` on FAT12 and FAT32 with 20 and 8 MiB and `volswap.sh` on FAT12, FAT16 and FAT32, both with VFAT.VXD, and
  all seven parts of `diskfault.sh` passed. A first version flushed a removable disk only after the call had returned. `volswap.sh` pulled the disk out in between and
  the new directory was missing.
- **Cost** without such a driver, on the [bench](#results), 486 profile, one pair: a search +1.9%, opening +0.7%, reading 256 KiB +0.9%,
  writing it +0.7%, a small file +0.4%, windows and program starts within 1%, 16 KiB more memory in use (5580 KiB).
- **Starts that stopped.** With ESDI_506.PDR, DISKTSD and VOLTRACK 7 of 9 starts on main and 6 of 9 with the change stopped after the CD-ROM drive on a busy host.
  The cause was an older mistake, [corrected since](#boots-that-stopped-after-the-cd-rom-drive).
- Not run: a physical disk or stick.

### Directories and DOS programs behind VFAT.VXD

What the [change above](#a-driver-that-waits-vfatvxd) had left. Calls that read directories held everybody until the driver was done. And
next to a DOS program the others often had their turn for less than a millisecond, for two reasons: a wakeup put
the DOS program in front of them at the next tick, and a tick that came late, after a long call in the kernel, was counted against the VM that had just got the CPU.
Such a tick no longer counts, but at most three in a row, and only after a stay of 5 ms or more: VMs that keep yielding to each other
never use up a slice, and only the ticks let a third one in.
Same machine and disk, main `afa42c8` and the change, two runs each, 25 December 2026.
[All numbers](bench/vfat-directories.json). `ARGS=dirs` reads directories of 48 files that nobody had read before. Milliseconds: the
longest gap of the busy peer, and how late a thread of the highest priority woke, the longer of two runs; the mean of the times.

| | USB: gap, main | Now | Late, main | Now | Time, main | Now | IDE: gap, main | Now | Time, main | Now |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Two directories searched | 53 | 68 | 43 | 16 | 308 | 279 | 51 | 8 | 237 | 212 |
| Attributes of 9 names | 56 | 22 | 52 | 19 | 144 | 172 | 53 | 6 | 142 | 127 |
| 8 files opened | 59 | 25 | 50 | 13 | 149 | 187 | 50 | 5 | 134 | 128 |
| 8 files created | 53 | 21 | 43 | 15 | 356 | 378 | 52 | 10 | 69 | 72 |
| 4 renamed, 4 deleted | 94 | 25 | 84 | 13 | 560 | 593 | 67 | 8 | 87 | 92 |
| DOS: two directories searched | 149 | 25 | 148 | 22 | 648 | 887 | 123 | 12 | 638 | 864 |
| DOS: 8 files opened | 40 | 20 | 39 | 19 | 560 | 676 | 24 | 6 | 544 | 554 |
| DOS: four times 256 KiB and a commit | 189 | 49 | 182 | 47 | 3192 | 5251 | 20 | 18 | 1644 | 1782 |
| DOS: 20 times 512 bytes and a commit | 68 | 24 | 58 | 21 | 1580 | 2524 | 6 | 7 | 1182 | 1224 |
| DOS: 1 MiB and a disk reset | 144 | 42 | 195 | 40 | 3128 | 5226 | 16 | 13 | 1302 | 1361 |

- **A DOS program that writes to a USB disk takes 60% longer next to a busy program.** Requests to a USB disk keep the CPU, and now
  the busy program gets its whole time slices of 20 ms between them.
- **The peer's gap in a search on USB stays.** The searching thread has used less of the CPU than the peer and may go first for
  a while, as after any wait. A thread of a higher priority runs after each request.
- **Writes and flushes of Win32 programs** take as long as before, alone and next to the peer (one run each).
- **A disk reset lost data on IDE.** Since #812 the driver's volume was written out after the kernel's cache, so a machine that was
  stopped right after INT 21h AH=0Dh lost it: `fatvol.sh` with VFAT.VXD ended with lost clusters on main. The order is right again.
- **Checks** with VFAT.VXD: `fatvol.sh` (FAT12, FAT16, FAT32 with 20 MiB, FAT12 with 8), `volswap.sh` (all three), FSDWAIT on both disks, and all
  parts of `diskfault.sh` on the kernel's drivers. The main test group on all three profiles. 4 boots with SE's disk drivers at once reached the desktop.
- Not run: a physical disk, SE's own gaps for these calls, the ordinary [bench](#results).

### Boots that stopped after the CD-ROM drive

With SE's ESDI_506.PDR, DISKTSD.VXD and VOLTRACK.VXD some boots stopped after the lines about the CD-ROM drive, the more often
the busier the host. The drive had nothing to do with it. DISKTSD asks DOS for its drives (INT 2Fh AX=0803h) through
the registers that [`CB_Client_Pointer`](cleanroom/vxd-services.md) names. When a timer tick ran an event during one of its earlier DOS calls, that pointer
stayed on the registers of the finished inner call. The question went out with AX = 0, and DISKTSD followed a list
without an end. A slow host makes a tick inside such a short call likely.

QEMU 8.2.2, plain 486, 20 MiB, the bench disk with those drivers, VFAT.VXD and a [slow second disk](testing/win32.md#pauses-while-files-are-flushed), on a host with four
CPUs, 25 December 2026, all machines of a series started at once, until the desktop starts its first program:

| | Series | Stopped |
|---|---|---:|
| main `fe1a257` | 8 machines, three times | 24 of 24 |
| With the change | 8 machines, ten times | 0 of 80 |

### H02a handle races again

The nine cases of INIRACE (plain, `same`, `recycle`, `write`, `section`, `outkey`, `outsec`, `direct`, `back`) and the five of
IOLIFE (`two`, `public`, `key`, `section`, `reject`) passed on the build with the [flushes in parts](#h02b-flushes-in-parts), each on a disk of its
own with a clean `fsck.fat` after it. Eight of them need [a slower CPU](testing/win32.md#focused-file-controls) in QEMU to overlap at all. INIRACE `fault` needs a diagnostic
kernel and was not repeated. A read that fails half way is covered by `shortwrite` and diskfault.sh.

### H03a forced loader overlap

Three [diagnostic boots](bench/h03a-gate.json) used QEMU 486 and
20 MiB. With the process loader lock held once, the first thread
read the 3584-byte WAITDLL into a private 4 KiB buffer and stopped
before publication. A second thread saw no loaded WAITDLL and tried
to load it. A separate process then loaded LOADPEER, checked its
exported process ID, released it and woke the owner. The first
thread rechecked ownership, the open file size, absence of the module
and availability of the ordinary header buffer before binding imports.

All three boots showed one map and one attach for the concurrent
loads. Both callers got the same handle with five resolved imports.
Only the second release detached it. A fresh load and release added
one map, attach and detach. The three observed reference counts were
1, 2 and 1. All three FAT16 checks passed. The ordinary uninstrumented
case also passed on [SE](#h02-controls-on-windows-98-se).

The forced pause comes **after** the read. It proves that an unrelated
process can make progress before publication. It does not measure
progress inside the read, establish a speedup or cover cancellation
of the owner. Keep the barrier and the private handoff off release
images. The map timer starts after the private read in this diagnostic.

### H03a progress during the read

In [24 further boots and four trace controls](bench/h03a-read.json),
the loader read the same 3584 bytes into a private stack buffer before
taking the ordinary rollback snapshots. A runnable process incremented
a shared counter. The caller sampled it immediately before and after
one KIO read. There was no event barrier or sleep inside the interval.
Use a fresh disk snapshot per run. For warm cases load and fully unload
the DLL first. All calls succeeded, and each final unload removed visibility.

| Median PIT interval in ms, three runs | No wait | Wait eligible |
|---|---:|---:|
| First load, IDE 1 MiB/s | 2.178 | 6.323 |
| Warm, IDE 1 MiB/s | 0.301 | 0.466 |
| First load, unrestricted IDE | 2.379 | 4.444 |
| Warm, unrestricted IDE | 0.869 | 0.464 |

The counter delta was zero on every boot. On the throttled first
loads with waits the kernel reported a switch 3/3 times. The trace
control also recorded two calls for that read. Selecting another
thread did not establish useful work before the original thread
resumed. With waits off the traced first load recorded seven misses.
Both traced warm second reads had eight hits and zero misses.
These are PIT samples, with the [clock limitations](#checking-the-write-clock)
above. Keep the private read experiment disabled. The longer diagnostic below checks the same interval.

### H03a section read

A [second private loader](bench/h03a-long.json) took the first
32 KiB of DSOUND.DLL's text section from file offset 1024, verified
all those bytes in the image before relocation and loaded the rest
normally. The header read already covered 3072 of the 32768 bytes.
The diagnostic forced eager loading for this DLL only and gave the
test a larger committed stack. The normal paged load does not issue
this request. The process checked DllCanUnloadNow and final unload.

With a 1 MiB/s limit, unrestricted IDE, first and warm loads, and
wait eligibility on and off, the peer advanced in 0/24 intervals.
All four separate trace controls also gave zero progress. In the
wait-eligible first load the trace recorded nine calls, one eligible,
and no retry. The entire load accounted for 57912 bytes including
the overlap. Its 43 misses belong to the group of calls. The warm
reload had 144 hits and zero misses. A Wine build and 86Box ran
concurrently with this first series.

An [isolated repeat](bench/h03a-long-repeat.json) on the same images
changed the result for the first load on throttled IDE. With waits
enabled the counter advanced by 15733, 1184123 and 14039 iterations.
Each of those boots reported a disk switch. The other 21 timing
intervals and all four separate trace controls showed zero progress.
The corresponding first-load trace had nine calls and one eligible
call, again without a retry. Trace boots cannot stand in for counter
observations on a different boot.

| Median PIT interval in ms, three isolated boots | No wait | Wait eligible | Peer progress with waits |
|---|---:|---:|---:|
| First load, IDE 1 MiB/s | 6.685 | 9.434 | 3/3 |
| Warm, IDE 1 MiB/s | 0.144 | 0.561 | 0/3 |
| First load, unrestricted IDE | 4.947 | 7.617 | 0/3 |
| Warm, unrestricted IDE | 0.139 | 0.312 | 0/3 |

The first throttled read cost about 2.75 ms more by median. This is
evidence of a scheduling opportunity in the forced eager path only.
Keep the normal paged route and its stack budget unchanged.

### H08b text conversions

A call that only computes held every other program up for as long as it
took, since the timer did not switch threads inside the system DLLs. Of
KERNEL32's calls on the caller's own memory, the text conversions are the ones
programs pass whole files to. The timer may now interrupt `MultiByteToWideChar` and
`WideCharToMultiByte` when a program calls them
(`ct_open` in [threads.inc](../kernel/dpmi/threads.inc)).
[CALLGAP](../tools/diskbg/callgap.c) calls KERNEL32 with 1 MiB of text next to a
busy peer process and a 10 ms timer: main `cbb00a1`, the change and Windows 98
SE with the same probe, 486 with 20 MiB on the clock of the [bench](#how-we-measure),
one run each, [all numbers](bench/h08b-callgap.json). "Alone" is the call's
own time with the CPU to itself. ms.

| Call | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE | Lateness, main | Lateness, now | Lateness, SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1252 to UTF-16 | 448 | 450 | 277 | 449 | 11 | 15 | 440 | 3 | 1 |
| UTF-16 to 1252 | 3259 | 2552 | 783 | 3258 | 13 | 12 | 3249 | 4 | 1 |
| UTF-16 to UTF-8 | 1849 | 1387 | 782 | 1848 | 11 | 15 | 1840 | 3 | 1 |
| UTF-8 to UTF-16 | 1299 | 1373 | 1606 | 1298 | 13 | 18 | 1289 | 5 | 1 |
| 1252 to UTF-16, 256 calls of 4 KiB | | | | 450 | 11 | 15 | 441 | 3 | 0 |
| 1252 to UTF-16 from a file's view, 700 kB | | | | 378 | 21 | 14 | 369 | 4 | 3 |
| A loop of the program's own (control) | | | | 13 | 12 | 12 | 4 | 3 | 1 |

- **Small calls held others up too.** On main 256 calls of 4 KiB in a row
  let the peer run no more than one long call: nearly every tick fell into
  the DLL. A thread that did nothing but convert stopped the system until the
  watchdog reported it.
- **Unchanged calls.** The gaps of `GetStringTypeA` (3163 ms for 512 KiB),
  `CompareStringA` (830 ms) and `LCMapStringA` (414 ms) are the calls' own time as on
  main. SE lets others run there as well, with 11–12 ms. `HeapAlloc` with zeroing took 22 ms,
  `RtlMoveMemory` 7 ms, `IsBadReadPtr` under 1 ms. See [what is left](plan/win32.md#left-from-h08b).
- **Forced switches.** A diagnostic kernel gave the CPU away at each single step
  of 18 short conversions, the way the timer does. Another thread took over at 381
  of the 386 instructions of the open code, first and last included. The other five handle
  characters that no code page we have reaches. In the ordinary build the
  handler of the program gave the CPU away at 29192 steps. Every result, error
  code and default-character flag matched the undisturbed one.
- **Ends and faults.** 40 sources that end at a missing page, each with another
  conversion in the handler, 30 threads stopped inside a conversion, their registers read,
  written back, resumed and ended, and five programs ended with a conversion under way
  passed on the change and on SE. At the host's speed, on a 486 and a Pentium,
  the same probe passed too. Stepping through SE's own call gave error 87, so there is no
  comparison for that part.
- **Cost.** 100000 conversions of 11 characters took 1001 ms to UTF-16 (main 897,
  about 1 µs more a call) and 1037 ms back (main 1692). The bench rows for files, starts, messages and
  windows changed by less than 0.5%, memory not at all. KERNEL32 grew by 2.5 KiB.
  Boot varied by a second on both builds: medians 3358 ms (8 boots, main) and 3367 ms (11), +4 ms
  by paired median.
- **Compatibility.** Three main boots on the plain 486 passed, and so did
  `test-kernel32` with a new check that fails on main (W32TEST 150) and `test-w16`.
  Not run: a physical 486.

### Speed of text calls

What [H08b left](plan/win32.md#left-from-h08b): `WideCharToMultiByte` searched the
code page for each character from 80h up, and `GetStringTypeA`, `CompareStringA` and
`LCMapStringA` still held every other program up. Main `cb0c7f9`, the change and Windows 98 SE with
the same [CALLGAP](testing/win32.md#pauses-in-long-dll-calls), 486 with 20 MiB on the clock of
the [bench](#how-we-measure), one run each, [all numbers](bench/text-speed.json).
1 MiB characters a call, half of them from A0h up. "Alone" is the call's own time, the
gap the longest time a busy peer process did not run. ms.

| Call | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE |
|---|---:|---:|---:|---:|---:|---:|
| UTF-16 to 1252 | 2554 | 677 | 836 | 13 | 11 | 13 |
| UTF-16 to 1251 | 2573 | 678 | 749 | | | |
| UTF-16 to 866 | 2582 | 678 | 750 | | | |
| 1252 to UTF-16 | 450 | 329 | 327 | 11 | 11 | 11 |
| UTF-16 to UTF-8 | 1388 | 868 | 878 | 11 | 11 | 11 |
| UTF-8 to UTF-16 | 1373 | 1373 | 1693 | 13 | 12 | 12 |
| `GetStringTypeA`, 512 KiB | 3165 | 122 | 120 | 3165 | 11 | 11 |
| `CompareStringA`, the same text | 830 | 70 | 1056 | 828 | 11 | 15 |
| `CompareStringA`, every letter in the other case | 950 | 511 | 2770 | 949 | 12 | 15 |
| `LCMapStringA` to upper case | 415 | 277 | 1261 | 415 | 11 | 18 |
| 100000 `lstrcmpiA` of a file name | 1272 | 736 | 1275 | | | |
| 100000 conversions of 11 characters to UTF-16 | 1008 | 864 | 636 | | | |
| 100000 back | 1044 | 1005 | 1235 | | | |

- **How.** [mkcp.py](../tools/mkcp.py) makes a table from character to byte, best fits
  included, in place of the sorted one: 1.3 KiB more. The types of the 256 bytes were already
  worked out at the start. Comparing skips what is the same four bytes at a time.
- **The pause.** Even so 1 MiB takes 70–700 ms, more than a quantum, so these three calls moved into the
  [code the timer may interrupt](#h08b-text-conversions). The tables of the ANSI code page
  and the sort weights are filled before it is entered.
- **Results.** The old and the new source, built for the host, gave the same return values,
  output, error codes and default-character flags in 12 million calls for each of three system code page
  pairs (1251/866, 1252/437, 1250/850): each UTF-16 unit in all six code pages and UTF-8 with
  best fits and without, each pair of bytes compared, random strings ending at a missing page.
  [cptest](structure/tests.md#host-tests) keeps the check of the table.
- **Forced switches.** A diagnostic kernel let another thread take over at 594 of the 595
  instructions of the open code. The other is a jump in the comparison of a counted string with an
  uncounted one. The results stayed the same, also with threads and programs
  ended inside the calls.
- **Cost.** One page more is in use and KERNEL32 is 1.5 KiB larger. The bench rows for files, starts, messages
  and windows changed by less than 0.5%, FM.EXE's start by −2%.
- **Compatibility.** A main boot on the plain 486 passed with the new NLSTEST checks, and so did
  `test-kernel32`. Not run: a physical 486. The UTF-16 forms of the
  three calls [followed](#utf-16-utf-7-and-memory-calls).

### UTF-16, UTF-7 and memory calls

The rest of [H08b](plan/win32.md#left-from-h08b): the UTF-16 forms of the text calls, UTF-7, comparing with flags,
`HeapAlloc` with zeroing and `RtlMoveMemory`. Main `a350e77`, the change and Windows 98 SE with
the same [CALLGAP](testing/win32.md#pauses-in-long-dll-calls), 486 with 20 MiB on the clock of
the [bench](#how-we-measure), one run each, [all numbers](bench/wide-calls.json).
1 MiB characters a call where nothing else is said. The gaps of `HeapAlloc` on both
of our builds are those of memory used before. ms.

| Call | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE |
|---|---:|---:|---:|---:|---:|---:|
| `CompareStringW`, the same text | 8943 | 175 | fails | 8929 | 21 | fails |
| `CompareStringW`, every letter in the other case | 9019 | 1300 | fails | 9009 | 21 | fails |
| `CompareStringW` without symbols, 512 Ki | 2495 | 149 | fails | 2486 | 21 | fails |
| `CompareStringA` without symbols, 512 KiB | 3305 | 75 | 528 | 3297 | 21 | 11 |
| `GetStringTypeW` | 3973 | 456 | fails | 3968 | 21 | fails |
| `LCMapStringW` to upper case | 1020 | 526 | fails | 1013 | 21 | fails |
| UTF-16 to UTF-7, 512 Ki | 2720 | 992 | 838 | 2712 | 23 | 12 |
| UTF-7 to UTF-16, 512 Ki | 795 | 877 | 1224 | 789 | 24 | 15 |
| `RtlMoveMemory`, 5 MiB | 44 | 43 | 42 | 45 | 21 | 11 |
| The same up over itself | 263 | 44 | 43 | 262 | 20 | 11 |
| `RtlZeroMemory`, 6 MiB | 53 | 53 | 51 | 53 | 20 | 11 |
| `HeapAlloc` with zeroing, 4 MiB | 90 | 2 | 1 | 37 | 20 | 1 |
| The same in memory used before | 51 | 50 | 1 | 36 | 16 | 1 |

- **The UTF-16 calls do not exist on SE.** `GetStringTypeW`, `LCMapStringW`, `CompareStringW`, `lstrcmpW` and
  `lstrcmpiW` return 0 there with error 120 (`ERROR_CALL_NOT_IMPLEMENTED`), whatever the arguments. Ours work, and
  one comparison stopped every other program for 9 s, long enough for the watchdog's report.
- **How.** Upper case, lower case and character type come from one table that [mkcp.py](../tools/mkcp.py) makes.
  Comparing skips the same characters four bytes at a time and takes the general walk only for hyphens, double letters and
  flags; that walk skips the common start too. All of it, UTF-7 and the memory calls run in the
  [code the timer may interrupt](#h08b-text-conversions) when the program itself calls.
- **Heap.** A block's memory that no program has had reads as zero already, so `HeapAlloc`, `GlobalAlloc` and `LocalAlloc` no longer
  clear it, as on SE. Its pages take memory when the program first touches them. The rest is cleared as the last
  step, when the heap is whole again and the block is the caller's. SE is faster with memory used before (1 ms):
  it seems to give a large freed block back, ours stays with the heap.
- **Moving up over itself** went dword by dword and now goes in parts as long as the way.
- **Results.** The old and the new source, built for the host, gave the same return values, output and error codes in
  10 million calls for each of three system code pages: each UTF-16 unit, random strings that end at a missing page, all
  flags. [cptest](structure/tests.md#host-tests) checks the table.
- **Forced switches.** A diagnostic kernel let another thread take over at 1922 of the 1973 instructions of the open
  code. The others are branches of the comparisons and the types that the 89 short calls do not take. No
  instruction there calls code outside. The results stayed the same, also with threads and programs ended inside.
- **Cost.** KERNEL32 is 6.5 KiB larger and one page more is in use. The bench rows for files, starts, messages and windows
  changed by less than 1%. Short calls take up to 0.4 µs more: 100000 `lstrcmpiA` 1042 ms (1007), moves of 11 bytes 184 ms (168);
  20000 `HeapAlloc` and `HeapFree` 477 ms (454).
- **Compatibility.** A main boot on the plain 486, `test-kernel32` with new checks (W32TEST 150 and 151), `test-user32`,
  `test-gdi32`, `test-w16` and `test-dlls` passed. Not run: a physical 486.

### H08c SendMessage

The timer switches no threads in USER32, so a program that makes one short
call after another is hardly ever found in its own code, and every other
program waited until it was done. A thread whose quantum ends in a system DLL
now owes the others a turn, and `SendMessage` gives it as its last act before
it returns to the program (`take_turn` in [msg.c](../w32/user32/msg.c),
`ct_take_turn` in [threads.inc](../kernel/dpmi/threads.inc)).
[wndgap.sh](../scripts/wndgap.sh) runs 29 window operations next to a busy
peer process and a 10 ms timer: main `d248dee`, the change and Windows 98 SE with the same
probe, 486 with 20 MiB on the clock of the [bench](#how-we-measure), one run
each, [all numbers](bench/h08c-wndgap.json). "Alone" is the operation's own time.
The longest gaps, ms.

| Operation | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE | Lateness, main | Lateness, now | Lateness, SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1000 strings into a sorted list | 1828 | 1835 | 592 | 1136–1827 | 22 | 113 | 1125–1818 | 11 | 0 |
| 20 characters typed into 30000 | 1450 | 1453 | 138 | 1450 | 74 | 59 | 1440 | 62 | 0 |
| 50 searches in the list | 241 | 243 | 2517 | 241 | 20 | 114 | 232 | 8 | 0 |
| The list scrolled 20 times | 116 | 115 | 35 | 115 | 14 | 36 | 107 | 4 | 0 |
| The list emptied | 1210 | 9 | 2 | 1211 | 9 | 2 | 1201 | 0 | 0 |
| 100 controls placed by `DeferWindowPos` | 2427 | 2427 | 276 | 2429 | 2428 | 146 | 2419 | 2419 | 0 |
| `CharToOemBuff` and back, 256 KiB | 469 | 469 | 186 | 469 | 470 | 85 | 459 | 460 | 0 |
| 30000 characters measured by `DrawText` | 223 | 222 | 142 | 223 | 223 | 98 | 214 | 214 | 0 |
| 20 windows made, painted and closed | 192 | 192 | 154 | 193 | 193 | 95 | 183 | 183 | 0 |

- **What changed.** The four rows of short messages. The gap is now at most one call and one quantum. In
  company the operations take longer (the list 3.6 s), since the peer now
  gets its half of the CPU. On SE the list took no longer next to the peer.
- **Emptying a list** repainted the scroll bar after each string. It does
  so once now. That is less work, not a switch.
- **Unchanged.** One long call still holds the others up for as long as it
  takes, and so do loops of calls other than `SendMessage`. SE lets others run
  there. See [what is left](plan/win32.md#left-from-h08c).
- **Why it is safe.** The switch comes when USER32 has nothing left to do but
  return, and only to the program's own code, where the timer may switch
  anyway. So no window reference has to outlive it and no lock is held. USER32's
  own sends and those of other system DLLs do not switch.
- **Order and results.** GUITEST 242–245 check nested sends, a window
  destroyed by its own message, a handle used again, sends between two threads and
  a timeout. SE gave the same order and results with
  [the same code](testing/win32.md#pauses-in-window-operations). It leaves the last error at 0
  after a send to a destroyed window, where we set 1400, before the change too. On main
  check 242 fails: others ran 0 times in a second.
- **Forced switches.** With a diagnostic kernel that gives the CPU away at
  every return from `SendMessage` all of GUITEST passed, the hung window,
  Close Program and the watchdog included.
- **Cost.** An empty `SendMessage` to a window of the same thread took 0.6 µs more
  (24 and 27 ms for 5000), one to the shell 97.9 µs (96.7–97.2 on main). The other
  bench rows stayed within 0.5% and memory did not change. Boot varied by seconds with the
  host's load on both builds.
- **Compatibility.** Three main boots on the plain 486 passed, and so did `test-user32`,
  `test-shell`, `test-kernel32` and `test-w16`. Not run: a physical 486.

### EndDeferWindowPos

Placing 100 controls with `DeferWindowPos` was the longest call left from
[H08c](#h08c-sendmessage). `DeferWindowPos` moved each window at once, and after
each one the parent's background was erased over everything uncovered so far. A
profile (`qprof`) of the 2.4 s gave 88% to cutting the 100 children out of the
parent's visible region, 101 times. Now the windows are noted down and
`EndDeferWindowPos` moves them together ([position.inc](../w32/user32/wnd/position.inc)),
with one erase at the end. A visible region is also clipped to the area to paint before the
children are cut out, and a rectangle that misses a child is no longer copied.
[wndgap.sh](../scripts/wndgap.sh), main `63671dc`, the change and Windows 98 SE, 486 with
20 MiB, one run each, ms. The other rows of the probe stayed within 1%.

| Operation | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE |
|---|---:|---:|---:|---:|---:|---:|
| 100 controls placed by `DeferWindowPos` | 2431 | 57 | 280 | 2432 | 58 | 112 |
| The same by 100 calls of `MoveWindow` | 2319 | 654 | 1843 | 2322 | 656 | 114 |
| 100 controls painted for the first time | 139 | 118 | 105 | 138 | 118 | 78 |
| Their window moved | 52 | 42 | 8 | 52 | 42 | 3 |
| 20 windows made, painted and closed | 193 | 76 | 147 | 194 | 77 | 132 |

- **Order.** [DEFERTST](testing/win32.md#windows-placed-in-a-batch) ran on SE first and its lines
  are what GUITEST requires. All windows hear `WM_WINDOWPOSCHANGING` and
  `WM_NCCALCSIZE` while they are still in their old places, only the first one may be
  activated, then the parent is erased and each hears `WM_WINDOWPOSCHANGED`. A
  destroyed window is left out. A batch over two parents moves nothing and succeeds.
  A window that is none ends the batch and `DeferWindowPos` returns NULL.
- **Z order.** A window put where it already is no longer counts as moved: it gets no
  `WM_WINDOWPOSCHANGED` and no repaint, as on SE. That is the gain in the last row.
- **Cost.** In the [bench](#how-we-measure) a window made, painted and closed takes 3.94 ms (3.91 on main, SE 5.90). Memory at the desktop
  grew by 4 KB. The other rows stayed within 0.5%.
- **Left.** The call still lets no other program run until it is done. The pixels of a child that
  only moved are copied since [the next section](#pixels-that-go-along).
- **Compatibility.** `test-user32`, `test-gdi32`, `test-w16`, `test-shell` and a main boot pass on
  the 486. Not run: a physical 486.

### H08d drawing

GDI32 is not preempted either, so a program that drew held every other one up
until it was done. Its drawing calls now give a turn that is owed as their last
act, as [SendMessage](#h08c-sendmessage) does (`GDI_TURN` in [gdi.h](../w32/gdi32/gdi.h)), and a
picture that is converted or scaled pixel by pixel lets the others in between its rows (`struct part`).
`PROBE=GDIGAP` [wndgap.sh](../scripts/wndgap.sh) runs 27 drawing operations next to a busy
peer process and a 10 ms timer: main `63671dc`, the change and Windows 98 SE with the same
probe, all at 8 bits a pixel, 486 with 20 MiB on the clock of the [bench](#how-we-measure), one run
each, [all numbers](bench/h08d-gdigap.json). "Alone" is the operation's own time.
The longest gaps, ms.

| Operation | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE | Lateness, main | Lateness, now | Lateness, SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1280×960 at 24 bits into a bitmap (`CreateDIBitmap`) | 4587 | 4603 | 576 | 4571 | 16 | 101 | 4562 | 5 | 0 |
| The same scaled to 600×400 (`StretchDIBits`) | 1458 | 1468 | 973 | 1458 | 12 | 101 | 1449 | 4 | 2 |
| 600×400 of it (`SetDIBitsToDevice`) | 1456 | 1467 | 111 | 1457 | 13 | 70 | 1448 | 5 | 1 |
| 600×400 back to 24 bits (`GetDIBits`) | 944 | 947 | 49 | 935 | 13 | 35 | 926 | 5 | 0 |
| A bitmap scaled to twice its size (`StretchBlt`) | 586 | 593 | 12 | 587 | 11 | 8 | 577 | 4 | 0 |
| 2000 lines | 5073 | 5087 | 299 | 2725–5070 | 15 | 90 | 2734–5061 | 6 | 0 |
| 1000 sprites of two 32×32 blits | 1102 | 1110 | 239 | 504–598 | 13 | 95 | 494–588 | 6 | 1 |
| 2000 rectangles | 707 | 710 | 47 | 402–449 | 11 | 33 | 391–438 | 4 | 0 |
| 200 ellipses | 632 | 633 | 711 | 632 | 14 | 101 | 622 | 5 | 1 |
| 1000 lines of text | 448 | 449 | 103 | 309–332 | 13 | 81 | 298–322 | 5 | 0 |
| A flood fill of 600×400 | 1400 | 1401 | 57 | 1401 | 1402 | 44 | 1391 | 1391 | 0 |
| A line of 250 segments, 5 wide | 3472 | 3473 | 10786 | 3472 | 3472 | 112 | 3465 | 3482 | 0 |

- **What changed.** All loops of calls and the pictures. In company they take
  twice as long, since the peer now gets its half of the CPU.
- **Unchanged here.** Long single calls other than pictures. Their numbers
  now are [below](#long-drawing-calls).
- **Why it is safe.** At the end of a call GDI32 has nothing left to do. Between two
  rows of a picture the call lets go of all it looked up. It starts again from its
  handles, so it follows a window that moved. Each object has a serial number: if a
  handle names another object by then, or a DC has another bitmap, the
  call ends there. A copy whose rows could read each other's results does not stop,
  and neither do calls made by USER32 and other system DLLs or into a metafile.
- **Pixels.** 104 pictures (13 ways to draw them, 8 to 32 bits a pixel, with and without
  a clip region of many rectangles) came out the same alone and next to
  threads that take the CPU every millisecond, and the same as on main.
- **Lifetime.** In 48 rounds another thread selected another bitmap or deleted the DC or the
  bitmap in use and made new ones, which got the old handles 36 times. In 24 more a window was
  moved, sized and closed below another. No call went on on an object that was not
  its own, nothing was drawn over the upper window and no GDI object was left. SE passed the
  [same probe](testing/win32.md#pauses-in-drawing). Without the serial
  numbers it fails. Main fails it because others ran 0 times in a second.
- **Forced switches.** With a diagnostic kernel that gives the CPU away at every
  place that asks for it, the same probe and all of GUITEST passed.
- **A Windows 98 display driver.** With `CIRRUSMM.DRV` as the desktop's driver in QEMU the
  gaps and the checks were the same.
- **Cost.** 3000 small blits took 297 ms (main 291), 10000 `SetPixel` 321 (316), 5000
  text measurements 140 (138). A window made, painted and closed took 3.94 ms (3.91), one page
  more was in use for DLLs and 8 KiB in all. The other bench rows stayed within 1%, but for the start of FM.EXE (53.5 ms, main 54.4;
  the change also has the faster text calls of #573). Boot varied by 0.5 s on main alone.
- **Compatibility.** Three main boots on the plain 486 passed, and so did `test-gdi32`,
  `test-user32`, `test-shell` and `test-w16`. `test-ddraw-hal` failed in the same check of the driver's
  heap on main and on the change with the distribution's compiler and QEMU 8.2.2. The [GD5429 on 86Box](testing/gd5429.md#drawing-through-the-driver-h08d) followed. Not run: a physical 486.

### Pixels that go along

Windows placed in a batch now keep their pixels as on SE, by [its rules](testing/win32.md#windows-placed-in-a-batch),
and all they uncover is invalidated at once. `MoveWindow` and `SetWindowPos` copied already.
[wndgap.sh](../scripts/wndgap.sh), main `43322de`, the change and Windows 98 SE with the same probe, 486 with 20 MiB,
one run each, ms. The other rows of 100 controls and of windows stayed within 2 ms.

| Operation on 100 controls | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE |
|---|---:|---:|---:|---:|---:|---:|
| Placed by `DeferWindowPos` (`kids-defer`) | 259 | 188 | 280 | 173 | 111 | 111 |
| Placed by `MoveWindow` (`kids-each`) | 1615 | 1477 | 1838 | 82 | 73 | 114 |
| Moved by 4 pixels and back (`kids-shift`) | 515 | 211 | 170 | 173 | 78 | 93 |
| The same with `SWP_NOCOPYBITS` (`kids-repaint`) | 526 | 340 | 319 | 182 | 94 | 103 |
| Moved two places on and back (`kids-next`) | 412 | 223 | 273 | 130 | 82 | 111 |
| Moved by 4 pixels and back by `MoveWindow` (`kids-shift-each`) | 3404 | 2378 | 4505 | 85 | 37 | 113 |

- **Copy or paint.** Copying is the cheaper one, 211 against 340 ms. At first it was not (349 and 340): the parent's update
  region has 200 rectangles after such a move, a list holds 96, and what the last one grew over was painted again, all 100
  controls. Now neighbours in a row become one rectangle when no child lies between them, only the children in the
  region are cut out of it, and only those that are really drawn over are painted again, 18 of the 100.
- **Wrong pixels, fixed.** On main a child of a parent without `WS_CLIPCHILDREN` could stay undrawn after several moves, and
  a batch of top-level windows could leave old pixels where one lies in another's old place. In both kinds of parent
  the picture of 100 children after a batch is now SE's.
- **Compatibility.** [MOVETEST](testing/win32.md#windows-placed-in-a-batch) gives the 413 lines of SE, on main 158 differ.

### Windows and drawing of USER32

After [SendMessage](#h08c-sendmessage) and [GDI32's drawing](#h08d-drawing) the other short calls of
USER32 that programs make in loops give a turn that is owed as their last act too (`USER_TURN` in
[user.h](../w32/user32/user.h)): making, destroying, showing, placing, updating and scrolling
windows, `wsprintf`, and all that draws. [wndgap.sh](../scripts/wndgap.sh), main `b9aa5b1`,
the change and Windows 98 SE with the same probe, 486 with 20 MiB, one run each, ms,
[all numbers](bench/h08-user32-turns.json). "Alone" is the operation's own time, then come the
longest gaps of a busy peer process and the lateness of a 10 ms timer.

| Operation | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE | Lateness, main | Lateness, now | Lateness, SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 100 controls made | 74 | 75 | 36 | 75 | 14 | 20 | 66 | 4 | 1 |
| 100 controls placed by `MoveWindow` | 1621 | 1629 | 1839 | 1622 | 86 | 113 | 1612 | 75 | 1 |
| 100 controls placed by `DeferWindowPos` | 261 | 265 | 280 | 258 | 174 | 113 | 248 | 163 | 0 |
| 20 windows made, painted and closed | 131 | 133 | 151 | 94 | 15 | 123 | 83 | 3 | 1 |
| 200 buttons made and destroyed, never shown | 67 | 68 | 57 | 69 | 11 | 48 | 60 | 3 | 0 |
| A window shown and hidden 40 times | 86 | 88 | 92 | 87 | 12 | 94 | 78 | 3 | 0 |
| 3000 `wsprintf` | 99 | 100 | 79 | 98 | 11 | 76 | 90 | 3 | 0 |
| 2000 `FillRect` | 71 | 72 | 66 | 54 | 11 | 66 | 44 | 3 | 0 |
| 500 `FrameRect`, `InvertRect` and `DrawFocusRect` | 1048 | 1042 | 82 | 1037 | 13 | 80 | 1028 | 5 | 0 |
| 500 `DrawEdge` and `DrawFrameControl` | 322 | 325 | 150 | 303 | 12 | 91 | 292 | 4 | 0 |
| 500 labels by `DrawText` | 144 | 144 | 94 | 144 | 12 | 80 | 134 | 3 | 0 |
| 300 `TabbedTextOut` | 118 | 118 | 47 | 118 | 12 | 29 | 109 | 4 | 0 |
| 300 `DrawIcon` | 89 | 90 | 100 | 88 | 11 | 100 | 78 | 3 | 0 |
| 200 disabled texts by `DrawState` | 71 | 72 | 116 | 72 | 11 | 87 | 63 | 3 | 0 |

- **What is left of the gaps.** One call and one quantum. The row of `MoveWindow` ends with the painting
  of all controls in one `UpdateWindow`, and `EndDeferWindowPos` is one call. In company the
  loops take about twice as long, since the peer now gets its half of the CPU.
- **Why it is safe.** As with `SendMessage`: nothing is left to do but return to the program's own
  code, where the timer may switch anyway. Calls from USER32 itself and other system
  DLLs do not switch.
- **Order and pixels.** GUITEST 276–278 log the messages of a window and its child
  through their life, with windows made and destroyed inside `WM_CREATE`, while a second thread does
  the same and two others take the CPU. Every round gave the line that a thread alone gets, and
  Windows 98 SE gives [the same line](testing/win32.md#pauses-in-window-operations). A picture of all the drawing
  calls had the same pixels each time. On main check 276 fails: others ran 0 times in half a second.
- **Forced switches.** All of GUITEST passed with the diagnostic kernel that gives the CPU away at every
  such return.
- **Cost.** Every operation of more than 20 ms took within 3% of its time on main, alone. In the [bench](#how-we-measure) a window made,
  painted and closed takes 3.90 ms (3.87 on main), the other rows moved by 0.3% or less, idle CPU and boot aside,
  which vary with the host. USER32 is 1.5 KiB larger and 4 KB more memory is in use at the desktop. The title's font is
  still [read ahead](testing/win32.md#pauses-while-dlls-load) of the call: FM.EXE's first start held others up for
  64 and 68 ms (68 and 69 on main).
- **Found on the way.** `InvertRect` of 80×30 pixels on the screen takes 0.8 ms (SE 0.01) and `DrawFocusRect` 1.15 ms (SE 0.08).
  Done ([#651](https://github.com/Ultrarr/win98rw/pull/651)): [inverting rectangles](#inverting-rectangles).
- **Compatibility.** `test-user32`, `test-gdi32`, `test-w16` and `test-shell` pass on the 486. Not run: a
  physical 486.

### Inverting rectangles

`InvertRect` and `DrawFocusRect` went through the loop for any brush and any raster operation, about 40
instructions for four bytes, and `DrawFocusRect` made and deleted a pattern brush each time. Now an
operation of the destination with one colour is `q & a ^ v` on whole dwords, `DSTINVERT` does not look at
the brush, and the focus frame is drawn by GDI32 in [one call](cleanroom/inverting.md).
[INVPROBE](testing/win32.md#inverting-rectangles), main with #649, the change and Windows 98 SE, 486 with
20 MiB in QEMU, 8 bits a pixel, µs for one call:

| | SE, no accelerator | Before | Now | SE, CIRRUSMM.DRV | Before | Now |
|---|---:|---:|---:|---:|---:|---:|
| `InvertRect` 80×30 | 145 | 794 | 144 | 17 | 40 | 22 |
| 16×16 | 53 | 240 | 54 | 17 | 40 | 23 |
| 2×16, a caret | 37 | 198 | 32 | 17 | 207 | 42 |
| 400×300 | 5000 | 26050 | 2550 | 50 | 50 | 0 |
| 80×30 in a bitmap | 144 | 793 | 142 | 143 | 796 | 143 |
| `DrawFocusRect` 80×30 | 262 | 1136 | 62 | 84 | 1216 | 62 |
| 20×14 | 246 | 698 | 46 | 84 | 776 | 48 |
| 400×300 | 470 | 8240 | 250 | 80 | 8640 | 260 |
| 80×30 in a bitmap | 262 | 1128 | 60 | 260 | 1192 | 60 |
| `PatBlt` `PATINVERT` 80×30 | 167 | 794 | 148 | 13 | 41 | 40 |
| `InvertRgn` 80×30 | 143 | 795 | 108 | 24 | 41 | 22 |

- **Without an accelerator** win98rw runs on VBE, SE on the plain frame buffer driver for QEMU's standard VGA.
  Almost every row is now level with SE or ahead of it, at 16 bits too. At 32 bits `InvertRect` takes 466 µs (SE 380),
  since GDI32 keeps the fourth byte 0. [All numbers](bench/inverting.json), with 16, 24 and 32 bits.
- **With the driver** the chip inverts, and in QEMU it takes no time: the numbers are the price of the call. Narrow
  columns and focus frames stay with the CPU, so a frame of 400×300 cost 260 µs (SE 80), as its sides
  are 300 rows each. Done ([#654](https://github.com/Ultrarr/win98rw/pull/654)): [large frames](#large-focus-frames).
- **In a program.** 500 times `FrameRect`, `InvertRect` and `DrawFocusRect` of [WNDGAP](#windows-and-drawing-of-user32) take 146 ms on
  VBE (1024 before). GDIGAP's `fill-invert` went from 48 ms to 3. Their other rows moved by 3% at most, but for a few of under 40 ms.
- **Pixels.** INVPROBE's 104 pictures at 8, 16, 24 and 32 bits have SE's sums, those at 8 and 16 bits with CIRRUSMM.DRV too. Before,
  the focus frames differed: [the rules](cleanroom/inverting.md). DRAWSUM and PAINTTEST print the sums of the build before.
- **Compatibility.** `test-gdi32`, `test-user32`, `test-w16`, `test-shell` and `test-ddraw-hal` pass on the 486. Not run: 86Box
  (S3, GD5429) and a physical 486.

### Large focus frames

The sides of a focus frame were drawn a row at a time, with a look at the colour in each row. Now each of the two colours
is one loop over every other row, and one that changes nothing is left out. At 24 and 32 bits the top and bottom
use the same loop. The [same probe](testing/win32.md#inverting-rectangles) and machine, main with #651, the change and
Windows 98 SE, 8 bits a pixel, µs for one `DrawFocusRect`:

| | SE, no accelerator | Before | Now | SE, CIRRUSMM.DRV | Before | Now |
|---|---:|---:|---:|---:|---:|---:|
| 20×14 | 246 | 46 | 44 | 84 | 48 | 46 |
| 80×30 | 264 | 62 | 50 | 82 | 64 | 52 |
| 100×100 | 308 | 112 | 54 | 84 | 112 | 56 |
| 200×200 | 385 | 185 | 65 | 85 | 185 | 65 |
| 400×300 | 470 | 260 | 75 | 85 | 265 | 80 |
| 576×430 | 575 | 355 | 90 | 85 | 360 | 95 |
| 576×20 | 306 | 70 | 64 | 84 | 72 | 64 |
| 20×430 | 510 | 330 | 75 | 85 | 340 | 75 |

- **Other depths.** At 16 bits 400×300 takes 85 µs on VBE (SE 525) and 95 with the driver (SE 85), 576×430 110 and 115
  (SE 640 and 85). At 32 bits 400×300 takes 165 µs (SE 590). [All numbers](bench/inverting.json), under `large_frames`.
- **With the driver** SE's time does not depend on the size, since the chip in QEMU takes no time: a real one does.
- **Pixels.** The sums of the six new pictures at 8, 16, 24 and 32 bits are SE's, on the screen and in memory, those at 8 and 16 bits
  with CIRRUSMM.DRV too, and so are still those of the 104 pictures of small rectangles.
- **Compatibility.** `test-gdi32`, `test-user32`, `test-w16` and `test-shell` pass on the 486. Not run: 86Box
  (S3, GD5429) and a physical 486.

### Long drawing calls

A line of many segments, a polygon, a flood fill or a blit of a bitmap onto itself
was one call that let nobody in, and most of its time was work done over again for each
pixel or row. The same [GDIGAP](testing/win32.md#pauses-in-drawing) runs, now
with 32 operations: main `3e7d24c`, the change and Windows 98 SE at 8 bits a pixel, 486
with 20 MiB, one run each, [all numbers](bench/gdigap-long-calls.json). Milliseconds.

| One call on 600×400 | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE | Lateness, main | Lateness, now | Lateness, SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| A line of 1000 segments | 1619 | 102 | 74 | 1620 | 11 | 62 | 1610 | 3 | 0 |
| The same dashed | 1628 | 222 | 270 | 1630 | 11 | 95 | 1618 | 3 | 1 |
| A line of 250 segments, 5 wide | 3475 | 302 | 10813 | 3474 | 12 | 111 | 3486 | 3 | 1 |
| A polygon of 250 corners | 1448 | 232 | 260 | 1450 | 12 | 95 | 1438 | 3 | 0 |
| A flood fill | 1402 | 69 | 56 | 1403 | 13 | 55 | 1392 | 3 | 0 |
| A bitmap blitted onto itself, operation `B8074Ah` | 1894 | 78 | 17 | 1894 | 12 | 11 | 1884 | 3 | 1 |
| The same with `SRCAND` | 98 | 99 | 13 | 101 | 14 | 8 | 89 | 3 | 0 |
| `PatBlt` in a dithered colour | 555 | 27 | 8 | 556 | 11 | 6 | 546 | 2 | 0 |
| `PatBlt` in an 8×8 pattern | 1796 | 60 | 8 | 1798 | 13 | 8 | 1787 | 1 | 0 |
| `PatBlt` with `DSTINVERT` | 1499 | 48 | 9 | 1500 | 12 | 9 | 1489 | 2 | 0 |

Loops of short calls gained too: 2000 `LineTo` take 353 ms (main 5089, SE 265), 2000
rectangles 304 (711, SE 47) and 3000 copies of 32×32 203 (298, SE 152). 2000 sprite
blits take 1134 (1111).

- **Less work.** A line keeps a fraction from pixel to pixel in place of a 64-bit division,
  and looks for the visible rectangle again only when it leaves it. A polygon's
  edges move on by a sum per row and stay sorted. A flood fill looks at whole runs. A
  raster operation takes four bytes at a time, and a pattern is made once a row.
- **Turns.** What remained still held a 10 ms timer up for 50 to 300 ms, so these calls
  now let the others in: between segments, between rows of a fill, between runs of a
  flood fill. They go on from their own copy of the work, on what the DC's handle names by
  then (`struct turns` in [gdi.h](../w32/gdi32/gdi.h)): a window that moved is
  followed, and the call ends if the DC or its bitmap is another one. A blit onto itself
  stops between rows, in the order that keeps what it still has to read, if one DC and
  one visible rectangle are involved.
- **Pixels.** 192 more pictures (16 kinds of lines, shapes, fills and raster operations
  with random corners, 1 to 32 bits a pixel, with and without a clip region of many
  rectangles) are the same as on main, alone, next to threads that take the CPU, with
  forced switches and with `CIRRUSMM.DRV`. PENPROBE's reference passed.
  Found on the 86Box GD5429 afterwards and fixed: `BitBlt` with `SRCCOPY` from 4 or 8 to
  24 bits a pixel (a program that reads the 256-colour screen) gave noise, from an
  operation that was not set up. The sums only compared two drawings of one build.
  GUITEST and PAINTTEST now also compare such a copy with its source.
- **Lifetime.** The [checks of H08d](#h08d-drawing) now also draw a polygon and a flood fill
  while the DC, its bitmap or its window goes. No GDI object was left.
- **Cost.** GDI32.DLL is 11 KiB larger and 8 KiB more RAM is in use. The other bench rows
  stayed within 1%, but for a window made, painted and closed (3.82 ms, main 3.90).
- **Compatibility.** `test-gdi32`, `test-user32` (also with forced switches), `test-w16` and
  `test-shell` passed on the 486 build. `test-ddraw-hal` failed in the same check of the
  driver's heap on main and on the change with the distribution's compiler and QEMU 8.2.2.
  The [GD5429 on 86Box](testing/gd5429.md#drawing-through-the-driver-h08d) followed. Not run: a physical 486.

### Curves, paths, regions and stretches onto themselves

What [long drawing calls](#long-drawing-calls) left open. [GDIGAP](testing/win32.md#pauses-in-drawing) has 29 more operations for it, 61 now.
Main `08f535ea`, the change and Windows 98 SE at 8 bits a pixel, 486 with 20 MiB, 24 December 2026, one run each,
[all numbers](bench/gdigap-curves.json). Milliseconds for one call on 600×400; the region is a comb of 300 teeth.

| | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE |
|---|---:|---:|---:|---:|---:|---:|
| `StrokePath`, 5 wide | 591 | 521 | 4104 | 590 | 28 | 102 |
| `StrokeAndFillPath`, 5 wide | 1089 | 783 | 4182 | 1090 | 23 | 105 |
| `FillPath` in a pattern | 509 | 273 | 156 | 510 | 17 | 95 |
| `FillPath` | 114 | 114 | 152 | 115 | 16 | 96 |
| `StrokePath` | 59 | 63 | 37 | 60 | 11 | 34 |
| `Pie`, wide pen | 182 | 174 | 95 | 179 | 22 | 89 |
| `Arc`, wide pen | 160 | 161 | 87 | 161 | 23 | 79 |
| `Ellipse`, wide pen | 53 | 25 | 23 | 55 | 14 | 21 |
| `Ellipse` in a pattern | 47 | 19 | 12 | 49 | 13 | 8 |
| `Ellipse` with `R2_XORPEN` | 76 | 54 | 22 | 77 | 28 | 13 |
| `RoundRect`, wide pen | 57 | 18 | 13 | 59 | 11 | 13 |
| `Rectangle` in a pattern | 54 | 16 | 8 | 56 | 11 | 7 |
| `FillRect` in a pattern | 50 | 11 | 8 | 51 | 12 | 8 |
| A picture through a region | 191 | 226 | 171 | 152 | 38 | 81 |
| A copy onto itself through a region | 447 | 128 | 156 | 408 | 39 | 102 |
| `SRCINVERT` through a region | 698 | 459 | 248 | 38 | 39 | 95 |
| A DIB through a region | 1362 | 830 | 277 | 38 | 40 | 92 |
| `FillRgn` | 1378 | 642 | 378 | 1377 | 12 | 96 |
| `InvertRgn` | 199 | 199 | 217 | 199 | 12 | 101 |
| `FrameRgn` | 87 | 82 | 12826 | 88 | 26 | 141 |
| Stretched onto itself, larger | 694 | 28 | 80 | 694 | 11 | 79 |
| The same, smaller | 168 | 19 | 90 | 168 | 11 | 90 |
| The same, mirrored | 684 | 691 | 123 | 685 | 14 | 95 |
| Larger, 16 bits | 537 | 54 | 198 | 537 | 12 | 107 |
| Mirrored with `SRCINVERT`, 16 bits | 776 | 764 | 219 | 776 | 14 | 95 |
| 3000 `SaveDC` and `RestoreDC` | 6221 | 91 | 230 | 14 | 12 | 95 |

- **Turns.** Paths, curves, ellipses, rectangles, fills of regions, copies through 64 rectangles or more and stretches onto the
  same surface let others in between rows, corners or rectangles. They go on from their own copy of the path or region (`struct turns`).
  A stretch at 1 bit a pixel reads its source once and goes on with that.
- **Less work.** A pattern's row is made once and stored by four bytes. The side of a wide pen's nib is looked up once
  for a run of equal steps. A copy through a region goes straight to the rectangle. A DC without a region no longer keeps the
  rectangles of its last one, which `SaveDC` copied each time.
- **Slower:** the picture through a region alone, 191 → 226, since it now stops; curves and ellipses by 1 to 2%.
- **Still behind SE** alone: wide pens on arcs, fills of regions, mirrored stretches. The first two are [done since](#regions-wide-pens-and-large-dib-sections), the last too ([#693](https://github.com/Ultrarr/win98rw/pull/693), 8 and 16 bits here): mirrored 128 ms (SE 123),
  mirrored with `SRCINVERT` at 16 bits 154 (SE 219). With [SE's pixels](testing/gd5429.md#the-screen-onto-itself) the larger one takes 49 ms (SE 80) and the smaller one 91 (SE 90);
  no gap grew. The longest gap of these calls is 40 ms, SE's up to 141.
  `CreateDIBSection` for 1280×960 at 24 bits has a gap of 105 to 124 ms (SE 5 to 7), before and after: it clears its memory in one go ([no longer](#regions-wide-pens-and-large-dib-sections)).
- **Pixels.** The sums of DRAWSUM (601 lines) and PAINTTEST (now 22 kinds of shapes) are main's, alone, next to busy threads and with forced switches.
  [CURVTIME](testing/win32.md#speed-of-lists-and-curves): wide strokes 12% faster, the other rows within 5%, but for monochrome bitmaps stretched to twice and three times their size (−4 to +11%).
- **Compatibility.** `test-gdi32`, `test-user32` (both also with forced switches), `test-shell`, `test-ddraw`, `test-kernel`, `test-kernel32`, `test-dpmi`, `test-exit` and `test-start` passed on the 486 build.

### Regions, wide pens and large DIB sections

What [the change before](#curves-paths-regions-and-stretches-onto-themselves) left behind SE.
Main `a1418f54`, the change and Windows 98 SE at 8 bits a pixel, 486 with 20 MiB, 24 December 2026, one run each,
[all numbers](bench/gdigap-regions.json). Milliseconds for one call on 600×400, alone; the region is a comb of 300 teeth.

| | Main | Now | SE | Gap, main | Gap, now |
|---|---:|---:|---:|---:|---:|
| `FillRgn` | 641 | 86 | 378 | 13 | 13 |
| `InvertRgn` | 200 | 94 | 217 | 11 | 12 |
| `SRCINVERT` through a region | 455 | 112 | 248 | 39 | 40 |
| A DIB through a region | 830 | 224 | 277 | 38 | 39 |
| A picture through a region | 226 | 126 | 171 | 39 | 39 |
| A copy onto itself through a region, 16 bits | 222 | 134 | 149 | 38 | 40 |
| `Arc`, wide pen | 161 | 19 | 87 | 23 | 11 |
| `Pie`, wide pen | 173 | 31 | 95 | 22 | 12 |
| `PolyBezier`, wide pen | 638 | 168 | 284 | 35 | 13 |
| `Polyline`, wide pen | 232 | 138 | 10796 | 12 | 12 |
| `FillPath` in a pattern | 272 | 151 | 156 | 16 | 17 |
| `CreateDIBSection`, 1280×960 at 24 bits | 78 | 1 | 5 | 108 | 1 |

- **Regions.** Neighbouring rectangles with the same rows are drawn together, row by row for a picture (each source row is
  converted once for all of them) and a few rows at a time for a fill.
- **Wide pens** no longer make a polygon for each segment. The nib's outline is worked out once, and all segments are
  joined in a mask with a bit for each pixel, which is then painted (`struct cover`, [pen.c](../w32/gdi32/pen.c)).
- **`CreateDIBSection`** takes pages that the kernel clears when they are first touched, for bitmaps from 512 KiB on. Smaller
  ones come from the heap and are cleared once, not twice. The clearing now happens while a program draws: a section of 640×480 made, filled
  and deleted takes 10.2 ms, as before (10.1); 320×300 3.4 ms (was 4.2).
- **Pixels.** The sums of DRAWSUM and PAINTTEST are main's. So are those of 4500 random fills, blits, raster operations and wide
  lines through regions at 1 to 32 bits a pixel, with pens up to 210 wide. GUITEST check 287 compares a comb with its teeth drawn one by one.
- **[CURVTIME](testing/win32.md#speed-of-lists-and-curves):** within 3%, but for monochrome bitmaps stretched to three times their size.
  Those vary from run to run on main too: +6% on the screen, −6% in a bitmap.
- **Busy neighbours.** Next to a busy thread many operations take 3 times as long as alone in this run, not twice: the neighbour gets two thirds of the CPU.
  Done since: [Sharing the processor](#sharing-the-processor).
  Main does the same once the long `CreateDIBSection` is taken out of the probe, so it is not from this change.
- **Compatibility.** `test-gdi32`, `test-user32` (both also with forced switches), `test-shell`, `test-ddraw` and `test-w16` pass on the 486 build. LOADGAP: the first file manager window has a gap of 72 ms (main 70).
- **Still behind SE** alone: `Ellipse` with `R2_XORPEN` 54 ms (22), `BitBlt` with a raster operation 80 (17), `GetDIBits` 161 (50): [done since](#raster-operations-with-a-brush-and-getdibits).

### Raster operations with a brush and GetDIBits

The three calls that [the change before](#regions-wide-pens-and-large-dib-sections) left behind SE. Same machine, one kernel for both builds,
8 bits a pixel, 24 December 2026, three runs, [all numbers](bench/gdigap-mixes.json). Milliseconds for one call on 600×400, alone.

| | Main | Now | SE | Gap, main | Gap, now |
|---|---:|---:|---:|---:|---:|
| `Ellipse`, pattern brush, `R2_XORPEN` | 53 | 19–20 | 22 | 27 | 14 |
| `BitBlt` onto itself, `PSDPxax` | 80 | 16 | 17 | 11–15 | 11 |
| `GetDIBits`, 8 bits to 24 | 160 | 44–45 | 49 | 11 | 11–13 |
| `StretchBlt` onto itself, `SRCINVERT`, 16 bits | 154 | 79–80 | 219 | 13 | 12 |

- **Raster operations.** Under a brush of one colour or one that repeats after 8 pixels, any operation is
  `(s & (q & a ^ b)) ^ (q & c ^ d)`. The four constants are worked out once for each of the brush's 8 rows
  ([mix.inc](../w32/gdi32/draw/mix.inc)). The loop goes 32 bytes at a time and is shorter where the constants are all ones or 0.
  Other patterns and pieces under 32 bytes go the old way. Plain i486 instructions, no MMX and no code made at run time.
- **`GetDIBits`** from 8 bits to 16, 24 or 32 writes whole dwords from a table, and repeats the last ones where
  16 pixels are like the four before them.
- **The two colours of a one-bit pattern** are looked up once for a brush, not for each pixel.
- **Pixels** are main's: DRAWSUM, PAINTTEST, WIDEPRB and MIXPRB (4096 blits with all 256 operations, 640 shapes in all 16 ROP2 modes,
  288 `GetDIBits`) give the same sums. GUITEST check 289 compares with the truth tables.
- **Other depths and brushes**, DIB sections on SE and here, ms:

| | 8 bits | SE | 16 | SE | 24 | SE | 32 | SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| `PSDPxax`, pattern | 15 | 19 | 26 | 36 | 36 | 54 | 54 | 72 |
| `MERGECOPY`, pattern | 13 | 12 | 21 | 25 | 30 | 36 | 38 | 48 |
| `SRCERASE` | 15 | 16 | 25 | 32 | 36 | 48 | 53 | 64 |
| `PATINVERT`, pattern | 8 | 11 | 13 | 22 | 18 | 31 | 37 | 40 |
| `Ellipse`, `R2_XORPEN`, pattern | 20 | 21 | 23 | 32 | 29 | 60 | 42 | 70 |

- **Still behind SE** there: `GetDIBits` of a noisy picture to 24 bits (48 ms, SE 39 to 40; a plain one 29, SE 39) and any to 16 or 32 (40, SE 34; [done since](#pictures-of-8-bits-on-deeper-surfaces)),
  some operations at 8 bits by up to 18%, ellipses of 30×30 in a pattern with `R2_XORPEN` (1.3 to 1.7 ms, SE 0.9 to 1.0). QEMU counts instructions, not the time of memory: a real 486 was not measured.
- **Cost.** GDI32.DLL grew by 9.5 KiB; 8 KiB more memory at the desktop. Nothing else in GDIGAP is more than 3 ms slower, LOADGAP's first file manager window has a gap of 64 ms (main 67).

### Sharing the processor

Two programs of one priority should get half of the CPU each. Next to a program that calls the system in a loop, the other one got 1 to 48%.
Main `25be163`, the change and Windows 98 SE, 486 with 20 MiB, 24 December 2026, one run each, [all numbers](bench/cpushare.json),
[method](testing/win32.md#sharing-the-processor). Work done by a program next to a busy one, in percent of what it does alone:

(Since [the program in front goes first](#a-game-next-to-a-busy-program) the first program of this table gets 80%, not half. Without an active window, or within one program, the shares are those below.)

| Work | Next to | Third thread | Main | Now | SE |
|---|---|---|---:|---:|---:|
| computes | a computing one | none | 50 | 50 | 51 |
| computes | a computing one | wakes every 30 ms | 68 | 51 | 50 |
| computes | `GetTickCount` | none | 40 | 50 | 49 |
| small blits | `timeGetTime` | wakes every 10 ms | 33 | 50 | 50 |
| small blits | `QueryPerformanceCounter` | wakes every 10 ms | 15 | 50 | 50 |
| small blits | `GetAsyncKeyState` | wakes every 10 ms | 24 | 49 | 49 |
| small blits | critical sections | wakes every 10 ms | 35 | 51 | 49 |
| small blits | `HeapAlloc` and `HeapFree` | wakes every 10 ms | 20 | 50 | 48 |
| computes | `GetSystemTime` | none | 3 | 51 | 35 |
| small blits | `GetSystemTime` | wakes every 10 ms | 1 | 50 | 36 |

- **Calls in a loop.** The timer switches threads in the program's own code only. A program that mostly is in short system calls was seldom
  found there when its 20 ms were over, and went on until it was. GDIGAP's busy neighbour asks `GetTickCount` in a loop: that is
  why drawing got a third. A time-critical thread waited as well, up to 916 ms. Now the CPU's breakpoints stop the thread where its call returns to
  the program. Nothing in memory changes, and the thread is in its own code then, where the timer could switch it too.
- **A third thread that wakes** took the rest of the quantum it interrupted away from that thread. Waking every 30 ms, it always
  hit the same one. That thread now goes on first if it has run less than the other one.
- **GDIGAP** next to its busy neighbour: 48 operations of 40 ms and more take 1.90 times as long as alone (median; main 2.72, SE 2.07).
  A 10 ms timer is 1 ms late (median; main 27, SE 0). The neighbour's longest gap is 14 ms (median; main 12, SE 90) and at most
  40 as before: a thread that is owed time may now keep its whole quantum.
- **Other pauses.** FLUSHGAP and LOADGAP show gaps and times as before, with timers mostly 1 to 2 ms late (main 3 to 7). In WNDGAP the loops keep
  gaps of 11 to 23 ms. Single long calls differ in both directions with the place where the quantum ends inside them: painting or
  shifting 100 controls 101 to 107 ms (main 80 to 97), `CharToOemBuff` 195 (386), 2000 posted messages 15 (46).
  `scripts/bench.sh` on the 486: within 1.6%, the same memory, the kernel image 2 KiB larger.
- **Left.** A program that has
  watchpoints of its own, and 86Box without its debug register setting, get main's behaviour for calls in a loop.

### Sleeping next to busy programs

A thread that slept waited for its turn behind every busy thread of its priority: two quanta next to two of them. Main `fe8e4a7`, the change and
Windows 98 SE, the machine and probe of [the section above](#sharing-the-processor), 24 December 2026, one run each,
[all numbers](bench/cpushare-sleep.json). How late the thread ran, average (and longest) in ms, and its part of the CPU:

| The thread | Busy threads | Main | Now | SE | CPU, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|---:|
| sleeps 10 ms | 2 | 35 (70) | 10 (19) | 6 (25) | | | |
| sleeps 10 ms | 3 | 51 (60) | 10 (30) | 2 (26) | | | |
| sleeps 10 ms, computes 5 to 7 | 2 | 30 (31) | 10 (31) | 6 (21) | 15% | 26% | 30% |
| sleeps 10 ms, computes 5 to 7 | 3 | 50 (51) | 11 (51) | 3 (38) | 11% | 26% | 18% |
| sleeps 1 ms, computes 15 to 20 | 2 | 39 (40) | 22 (40) | 0 (0) | 21% | 26% | 39% |
| sleeps 1 ms, computes 15 to 20 | 3 | 59 (60) | 25 (60) | 10 (47) | 15% | 21% | 23% |
| waits for an event that a busy one sets | 2 | 40 (40) | 20 (20) | 0 (11) | | | |
| waits for an event that a busy one sets | 3 | 60 (60) | 21 (40) | 2 (16) | | | |

- **The rule.** When a quantum ends, or the running thread starts to wait, a thread whose own wait has ended goes before those of its priority that only
  wait for their turn. It may while it has run less than its share of the time, or less than a quantum more. So a program that computes and sleeps
  1 ms in between takes nothing from the others: each gets its third or quarter.
- **Turns.** The others follow in the order in which they last had the CPU, not by their place in the table: behind a thread that went
  ahead stands one that has just had its turn.
- **Shares** of the cases without such a thread stay within 2 points of main, time-critical threads are as punctual as before.
- **Other pauses.** GDIGAP, WNDGAP, FLUSHGAP and LOADGAP: the same gaps (medians 13 and 15 ms in the first two, main 14 and 16) and timers as late as before.
  `scripts/bench.sh` on the 486, 9 runs of main and 18 of the change: no row slower, the same memory. 42 boots without a crash.
- **Answers to messages.** A thread in `SendMessage` looks up every 100 ms. When the answer came at that very moment, the CPU did not go to it but by
  turns, and the new order let the other thread go on first (Wine's user32:win saw a window that `DestroyWindow` had not freed yet, 6 runs of 11).
  The answer now hands the CPU over in that case too: 15 runs of 15 as on main.
- **Left.** The running thread keeps its quantum, so an event is answered at its end; SE lets the woken thread in at once. Done since, see the next section.

### Answering a busy program

A thread that waited for an event, a message or another signal of a busy one ran when that one's quantum ended: 9 ms later on average, 20 at most.
Windows 98 SE mostly runs it before the signalling call returns. Main `4a389e7`, the change and SE, 486 with 20 MiB, 24 December 2026,
[all numbers](bench/signals.json), [method](testing/win32.md#answers-to-signals). The busy thread computes, 12 signals each, ms until the waiting thread
ran, average (and longest). Before the return: how many of the 12 were answered by the time the call returned.

| Signal | Main | Now | SE | Before the return, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|
| `SetEvent` | 9.9 (20) | 0 (0.1) | 0.5 (6) | 0 | 12 | 10–11 |
| `ReleaseSemaphore` | 9.1 (19) | 0 (0.1) | 0.2 (3) | 0 | 12 | 11 |
| `ReleaseMutex` | 9.7 (20) | 0 (0.1) | 1.2 (8) | 0 | 12 | 8–9 |
| all of several events | 9.0 (19) | 0.1 (0.2) | 0.6 (6) | 0 | 12 | 9–10 |
| `PostMessage` | 8.9 (19) | 0 (0.4) | 3.6 (15) | 0 | 12 | 4–5 |
| `PostThreadMessage` | 8.8 (19) | 0 (0) | 1.5 (5) | 0 | 12 | 6 |
| `ResumeThread` | 8.9 (19) | 0 (0) | 0.5 (6) | 0 | 12 | 10 |
| `LeaveCriticalSection` | 9.2 (19) | 0 (0) | 0.7 (6) | 0 | 12 | 8–10 |
| `SetEvent`, the waiting thread has a higher priority | 8.9 (19) | 0 (0) | 0 (0.1) | 0 | 12 | 12 |
| `Sleep(10)`, how late | 9.9 (10) | 0.1 (1) | 1.2 (7) | | | |

- **The rule.** A signal lets the waiting thread run when the call returns to the program. One of a higher priority always. One of the same priority
  if it has not had more than its part of the time, at most once in 5 ms: SE too answers a program that signals every 2 ms only every 5 to 6 ms. A thread whose time-out is over may
  also go first once the running one has had 5 ms. The interrupted thread keeps the rest of its quantum and goes on next, so computing programs
  do not switch more often between each other.
- **Order.** Threads that wait for one object get it by priority, then in the order in which they began to wait, as on SE (ABCD; main mostly DCBA).
  A signal wakes only the threads whose wait it ends. Before, each one looked and most went back to sleep.
- **Critical sections.** A thread that finds one taken waits for it. Before, it tried again at each of its turns.
- **Shares** stay: the programs of 67 CPUSHARE cases differ by 2.1 to 2.2 points on average and 10 at most (main 1.7 to 2.0 and 10, SE 3.8 and 38). The thread that waits for an
  event of a busy one next to two others is 0 ms late (main 19, SE 1). One that computes after each wake-up gets a third next to one busy program, as they do (main 26%, SE 27 to 43%).
- **Cost.** Threads that sleep 5 to 20 ms now interrupt the running one. Next to three of them a program computes 2.4% less than on main and blits 5% less; SE computes 1% less than that.
- **The taskbar** gets its messages about windows at its turn as before. Let in at once, it made creating, painting and closing a window
  take 5.1 ms instead of 3.4. With that, `scripts/bench.sh` on the 486 differs from main by 5% at most in rows that vary by as much, the rest by 2%.
- **Other pauses.** The gaps of WNDGAP and GDIGAP are 22 ms in the median (main 15 and 14) and at most 195 and 41 as before: a thread that
  a timer interrupts goes on with its quantum, where main gave the CPU to the next one. Timers there are 2 to 3 ms late (main 1 to 2).
  80 boots without a crash; Wine's user32 and kernel32 thread tests as on main.
- **Left.** A thread of a lower priority next to a busy one still waited for up to 2 s, and a new thread started after 9 ms on average, on SE after 4. Done since, see the next section.

### Input next to a busy program

A thread that waits in `GetMessage` got a key or a mouse event only when the quantum of a busy program of its priority ended, up to two quanta later.
Windows 98 SE lets it run at once. 86Box, Pentium MMX 200, Rage Pro PCI, 640x480x16 at 60 Hz, 26 December 2026. Both systems use
SE's inbox ATIR3 driver; main is `dc0fd553`. From the key or the movement until the middle of the screen shows the answer, 40 inputs each, average ms:

| A window that waits for input | Main | Now | SE |
|---|---:|---:|---:|
| key, next to a program that computes | 24.9 | 9.4 | 12.7 |
| mouse, next to a program that computes | 31.6 | 15.0 | 14.7 |
| key, nothing else runs | not measured | 9.7 | 9.1 |
| mouse, nothing else runs | not measured | 14.4 | 14.7 |

- **The rule.** The kernel's input queue wakes one thread that waits to look at it (vendor API 318h, ECX bit 6), the active window's first (bit 7), under
  [the rules for signals](#answering-a-busy-program). It reads all events and hands on what is not its own. The switch is made at the end of the interrupt.
  Port 60h to program: 0.2 ms in the median for keys, at most 1.1 in one run and 20.2 in another (main 16.1 and 39.5, SE 0.2 and 19.4).
- **No lost event.** The waiting thread passes the number of the event it wants next. One that came between its look and its wait ends the wait.
- **The mouse** stays at 100 packets a second, a decision; SE sets 200. A movement reaches the driver after 5 ms in the median, on SE after 2.6 to 3.0. With 200 here
  the two mouse rows were 12.0 and 13.9. Waiting threads now wake once a packet and not at each of its bytes, 100 times a second instead of 300.
- **Unchanged** on the 486 with 20 MiB: SIGNALS (7 runs of each build), LAPPROBE's wake-up (117 us), and the shares of 67 CPUSHARE cases, which differ by 0.9 points on average and 5 at most from main.
- **Compare with one display driver.** With ATI's BASE driver the refresh rate here is 67.4 Hz and `GetFlipStatus` says at once that the
  front page's flip is done; with ATIR3 it is 59.9 Hz and the call waits 15 ms. Both hold for SE and win98rw alike.
- Emulator only. Scripts: win98helpers `templates/cloud86box/latency`.

### A game next to a busy program

Next to a computing program of the same priority a full-screen game made 35 to 43 frames a second, on Windows 98 SE 54 to 56. 86Box, Pentium MMX 200, Rage Pro PCI,
640x480x16 at 60 Hz, 26 December 2026, SE's inbox ATIR3 driver on both systems, main is `0206b855`. Frames a second, and in brackets what the busy
program got of the CPU, in percent of what it does alone. A frame computes for so many ms and then flips:

| The game | Main | Now | SE |
|---|---:|---:|---:|
| reads the keys, computes 1 ms | 43 | 60 | 54 |
| computes 2 ms | 18 (103) | 60 (51) | 46 (39) |
| computes 2 ms, after `timeBeginPeriod(1)` | 60 | not measured | 57 |
| computes 20 ms | not measured | 40 (25) | 38 (34) |
| computes 2 ms, `WaitForVerticalBlank` | 18 | 30 | 26 |
| computes 2 ms, two busy programs | not measured | 60 (90) | 40 (53) |
| computes 20 ms, two busy programs | not measured | 33 (47) | 32 (51) |
| draws nothing, computes 20 ms at a time | not measured | 42 (21) | 44 (21) |
| the same, behind the busy program's window | not measured | 27 (52) | 27 (54) |
| any of the first two, nothing else runs | 60 | 60 | 60 |

A real game, Need for Speed III (`nfs3.exe -d3d0`), standing at the start of a race after the others have left, over 15 s:

| Display driver | Next to it | Main | Now | SE |
|---|---|---:|---:|---:|
| ATI's BASE | a busy program | 32 (45) | 50 (21) | 51 (18) |
| ATI's BASE | nothing | 64 | 64 | 64 |
| SE's ATIR3 | a busy program | 17 to 21 (45) | 27 to 29 (24) | 45 to 52 (14 to 30) |
| SE's ATIR3 | nothing | 30 | 30 | 60 |

With ATIR3 the game is slower here alone as well: that is not the scheduler, and it is open.

- **The timer.** Threads change places at a timer interrupt. SE's always comes every 5 ms, ours came every 55 ms unless a program had asked for a finer one with
  `timeBeginPeriod`, so the busy program kept the CPU that long after each frame. Now it comes in steps of 5 ms while two threads want the CPU, and where a wait
  with a time ends (`dpmi_tick_due`, [the same extra interrupts](cleanroom/vxd-services.md) as for VxD time-outs). An idle desktop stays at 55 ms.
- **The program in front.** SE gives the program with the active window 65 to 80% of the CPU next to others of its priority that compute, win98rw gave each the
  same. USER32 now tells the kernel whose window is active (vendor API 32Eh). While a thread of that program is ready, one behind it gets 5 ms at a time, and the one in front its 20:
  80%. SE gives long turns to both, so a game that needs little time misses pictures there and not here. A program with a [higher or lower priority](#below-a-busy-program) is not touched.
  Two threads of one program, and two programs that are both behind, share equally as before.
- **Where SE differs.** In [CPUSHARE](testing/win32.md#sharing-the-processor) the program with the window gets 80% here and 50% on SE. Its neighbours compute for a second and
  then rest, probably SE's reason: next to one that computes all the time the share was 77 to 83% for 3 and for 12 s, with and without `timeBeginPeriod`.
- **Unchanged** on the 486 with 20 MiB: SIGNALS, LOWPRIO and the gaps of WNDGAP.
- **What it costs.** The timer is set again where a second thread starts to want the CPU. `scripts/bench.sh` on the 486: `SendMessage` to another process 81.5 us (main 77.9),
  start and exit of a program 5.1 ms (5.0), a window 3.36 ms (3.28), FM 47.7 ms (46.6), the other rows within 2%, the same memory.
- **Input** next to the busy program is as fast as [before](#input-next-to-a-busy-program): 10 ms for a key, 11 for the mouse at 200 packets a second.
- **Check.** W32TEST 163 and 164. Scripts and the probe: win98helpers `templates/cloud86box/gameload`. Emulator only.

### Below a busy program

A thread of a lower priority than a busy one ran once in 2 s. On Windows 98 SE it mostly runs within 30 ms after its wait, and when it computes it gets a
part of the CPU that depends on how far below it is. Main `dde203f`, the change and SE (two runs, the first one here), 486 with 20 MiB, 24 December 2026,
[all numbers](bench/lowprio.json), [method](testing/win32.md#below-a-busy-thread). One busy thread computes, the other thread has a lower priority by so many levels.
How late it ran after its wait, average (and longest) in ms, of the waits that ended in 1.5 s:

| The thread | Levels below | Main | Now | SE |
|---|---:|---:|---:|---:|
| waits for an event, set every 30 ms | 1 | never | 7 (16) | 9 (29) |
| waits for an event, set every 30 ms | 2 | never | 11 (20) | 9 (30) |
| waits for an event, set every 30 ms | 7 | never | 11 (28) | 9 (30) |
| the same, computes 5 ms after each | 1 | never | 9 (18) | 12 (29) |
| the same, computes 5 ms after each | 2 | never | 14 (30), 20 of 49 | 16 (32), 23 of 49 |
| sleeps 10 ms | 1 | once | 11 (30) | 13 (36) |
| sleeps 10 ms | 2 | twice | 10 (30) | 16 (123) |
| sleeps 10 ms | 7 | twice | 10 (11) | 27 (549) |

What a thread that computes all the time gets of the CPU, in percent of what both get, and its longest time without it in ms:

| Levels below | Busy threads | Main | Now | SE | Without, now | SE |
|---:|---:|---:|---:|---:|---:|---:|
| 1 | 1 | 0 | 33 | 36 | 20 to 41 | 33 |
| 2 | 1 | 0 | 9 | 10 | 101 | 167 |
| 4 | 1 | 0 | 2 | 3 | 301 | 353 |
| 7 | 1 | 0 | 1 | 1 | 609 | 605 |
| 1 | 2 | 0 | 10 | 7 | 80 to 100 | 233 |
| 1 | 2 that wait for each other | 0 | 17 | 17 | 53 to 60 | 130 |

The rows with one level below are those of [H08f](#the-rest-of-a-turn).

- **The rule.** When a quantum ends, or a thread starts to wait, a ready thread of a lower priority may have a turn of 10 ms. For each ms that it ran of it, it then waits
  2 ms one level below, 10 two levels below, 10 more for each further level, 60 at most; next to n busy threads n² times as long. A thread that hardly computes owes
  nothing, so it runs when the busy one's quantum ends. All such threads together get one turn between two quanta.
- **Higher priorities** are as punctual as before: one whose wait ends takes the CPU from such a thread at the next tick, and no such turn is given while one is ready
  that is above the thread that ran. Next to the realtime class (16 and up) a thread still gets one turn in 2 s.
- **Locks.** A busy thread that takes a mutex again and again kept one of a lower priority from it: 1 lap against 4942. Now 130 against 377, with a critical section 148 against 359.
- **New threads** start 1.3 ms after `CreateThread` on average, 3.5 at most (main 8.7 and 19, SE 4 to 6 and 16): as a thread whose time has come, once its maker had the CPU for 5 ms.
  One of a lower priority after 9 (main not within 0.5 s, SE 23 to 31).
- **Unchanged:** the shares of 67 CPUSHARE cases, the gaps and times of WNDGAP and GDIGAP, and `scripts/bench.sh` on the 486 (within 3%, the same memory).

#### The rest of a turn

[H08f](plan/win32.md#system-dll-preemption), main `e170141` against the change, same machine and probe, eight runs, 24 December 2026, `h08f` in [the numbers](bench/lowprio.json).
One level below a busy thread, one that computes got 22% of the CPU, on SE 34 to 36: a third thread that woke took the CPU, and the rest of the turn was lost.
Its turns lasted 4.7 ms on average, now 8.2.

- **An interrupted turn goes on** when the thread that took the CPU waits again, unless that one ran for 20 ms or more. The parts add up in what the thread owes.
- **Two busy threads that wait for each other** are never both ready, so they counted as one: 34%, on SE 17. A turn that begins when one of them waits now costs 3 ms more
  for each ms: 17%, and two levels below 7% (SE 7). One that only sleeps or waits for input is not such a thread.
- **Who counts as busy.** A thread whose wait has just ended does not. With the longer turns one such thread at the wrong moment made the next turn up to 0.9 s late.
- **A sleeper** that waits again within 1 ms owes nothing, also when the clock went on by one meanwhile.
- **The other levels** keep their shares: 9% two levels below, 2 to 3% four, 1% from seven on. Next to a busy thread one level above normal, a normal one gets 29% (main 21, SE 32 to 35).
- **Unchanged:** SIGNALS with the start of new threads (LOWPRIO: 1.3 ms on average, SE 4 to 6), CPUSHARE, WNDGAP and GDIGAP within the spread between runs of one build, and `scripts/bench.sh` on the 486
  (all within 2% but the boot time, which varies more than that between runs of one build).

### Pictures of 8 bits on deeper surfaces

`BitBlt`, `SetDIBitsToDevice` and `StretchDIBits` of an 8-bit picture at its own size onto 16, 24 or 32 bits looked
each pixel up into a buffer and packed the buffer. Now a row goes straight to the surface in whole dwords.
Same machine as [above](#raster-operations-with-a-brush-and-getdibits), one kernel for both builds, 24 December 2026,
[all numbers](bench/from8.json). Milliseconds for one call on the screen at that depth, a noisy picture.

| | 16 bits, main | Now | SE | 24 bits, main | Now | SE | 32 bits, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `BitBlt` 600×400 | 139 | 28 | 33 | 149 | 37 | 39 | 141 | 28 | 33 |
| `SetDIBitsToDevice` 600×400 | 138 | 28 | 33 | 149 | 37 | 39 | 139 | 29 | 33 |
| `BitBlt` through a round region | 111 | 24 | 84 | 121 | 31 | 45 | 113 | 23 | 39 |
| `BitBlt` 32×32 | 1.15 | 0.23 | 0.36 | 1.23 | 0.30 | 0.23 | 1.11 | 0.22 | 0.21 |
| `BitBlt` 16×16 | 0.61 | 0.13 | 0.26 | 0.63 | 0.14 | 0.11 | 0.58 | 0.11 | 0.10 |
| `SRCAND` 600×400 | 128 | 40 | 43 | 309 | 55 | 57 | 148 | 67 | 51 |
| `SRCINVERT` 600×400 | 129 | 40 | 41 | 315 | 54 | 50 | 146 | 69 | 48 |
| `PSDPxax` 600×400 | 244 | 54 | 55 | 309 | 73 | 69 | 307 | 84 | 69 |

- **How.** `map_rows_wide` in [blit.inc](../w32/gdi32/draw/blit.inc): 3 instructions a pixel at 16 and 32 bits, 4.25 at 24, where
  runs of one colour repeat their dwords. i486 instructions for all builds, no MMX. Nothing is read from the surface, which may be video memory.
  `GetDIBits` from 8 bits, `SetDIBits` and `CreateDIBitmap` go through it too. Two surfaces that share memory go the old way.
- **Small pictures** spent most of their time on comparing colour tables a byte at a time: `memcmp` of the system DLLs compares dwords now.
- **`GetDIBits`** of 600×400 from 8 bits is now ahead of SE too: a noisy picture to 24 bits 39 ms (main 49, SE 39 to 40), to 16 and 32 bits 30 (41 to 46, SE 34).
  A plain one to 24 bits takes 34 (29, SE 39).
- **Pixels** are main's: 44,000 random calls (OUT8, win98helpers `templates/qemu/out8`) with clip regions and raster operations onto the screen,
  bitmaps and DIB sections at all depths, and DRAWSUM, PAINTTEST and MIXPRB. GUITEST check 291 compares with colours it works out itself.
- **Others wait no longer.** GDIGAP's new `from8-16`, `from8-24` and `from8-32`: 143, 156 and 142 ms before, now 29, 38 and 28, with gaps of 11 to 12 ms (11 to 16).
  Other operations are within 3% of main, and their gaps within 2 ms. One of ten runs of the change had `path-wide` at 780 ms instead of 524; it did not come back.
- **Still behind SE:** small pictures into DIB sections (16×16: 0.11 to 0.14 ms, SE 0.08 to 0.09) and on 24-bit screens, raster operations at 32 bits, where
  GDI32 keeps the fourth byte 0. QEMU counts instructions, not the time of memory: a real 486 was not measured.
  [Since then](#small-pictures-and-raster-operations-of-8-bit-pictures) both are faster than on SE.
- **Cost.** GDI32.DLL grew by 2.5 KiB.

### Small pictures and raster operations of 8-bit pictures

What the section above and the [stretches](testing/gd5429.md#stretches-with-code-made-for-the-row) left slower than Windows 98 SE: 8-bit pictures of 16×16
and raster operations at 32 bits. Same machine and probes, 24 December 2026, main `fe9027b` and the change, [all numbers](bench/small-pictures.json).
Microseconds for one call, a noisy picture.

| 16×16 | 16 bits, main | Now | SE | 24 bits, main | Now | SE | 32 bits, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `BitBlt` onto the screen | 119 | 69 | 255 | 140 | 81 | 105 | 109 | 61 | 98 |
| `BitBlt` into a DIB section | 115 | 66 | 85 | 135 | 77 | 93 | 105 | 57 | 82 |
| `SRCAND` into it | 238 | 66 | 105 | 297 | 76 | 124 | 247 | 58 | 111 |
| `PSDPxax` into it, brush of one colour | 329 | 103 | 120 | 394 | 96 | 147 | 318 | 99 | 135 |
| The same, 8×8 pattern | 632 | 255 | 146 | 712 | 335 | 182 | 639 | 220 | 166 |
| `StretchBlt` to 32×32, equal depths | 142 | 120 | 148 | 151 | 130 | 1090 | 163 | 124 | 152 |

At 8 bits that stretch takes 114 µs (main 136, SE 126). Milliseconds for 600×400 on the screen:

| 600×400 | 16 bits, main | Now | SE | 24 bits, main | Now | SE | 32 bits, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `SRCAND` | 40 | 28 | 41 | 54 | 35 | 57 | 69 | 28 | 49 |
| `SRCINVERT` | 40 | 28 | 41 | 55 | 35 | 50 | 68 | 45 | 52 |
| `SRCPAINT` | 40 | 28 | 41 | 54 | 35 | 50 | 67 | 45 | 48 |
| `PSDPxax` | 54 | 47 | 49 | 73 | 51 | 67 | 84 | 54 | 64 |
| `NOTSRCCOPY` | 49 | 33 | 38 | 67 | 47 | 45 | 67 | 37 | 41 |

- **What the call cost.** Of a 16×16 `BitBlt` two thirds went before the first pixel. `blit_small` in [blit.inc](../w32/gdi32/draw/blit.inc) draws a picture
  of less than 64×64 without them. A colour table has a number that changes with it (`surf_colors`), so that the kept map of its colours
  is found without a look at 256 colours.
  A palette on an 8-bit screen keeps the last whole table's places too: every frame of a video brings the same one
  ([directx/video.md](directx/video.md#speed-against-windows-98-se)).
- **AND, XOR and OR** look a pixel up and combine it in one go, as copies do, instead of a buffer in between.
- **All other operations** have code made for them ([mixcode.inc](../w32/gdi32/draw/mixcode.inc)) after 512 pixels: the brush lies in the instructions, and what
  a constant makes needless is left out. i486 instructions, no MMX. Shorter work goes through loops with fewer instructions than before.
  What was worked out for a hatch or a one-bit pattern is kept for the next call.
- **Stretches** by two run each pair of rows without working out where it lies, and at 32 bits a row that comes two or three times is drawn as often instead of copied.
- **Pixels** are main's. 100,000 random calls with all 256 operations, all kinds of brushes, sources of 1 to 32 bits and colours that change between
  the calls (`OUT8 DEPTH r`), 33,000 others, random stretches at all depths, MIXPRB, WIDEPRB, DRAWSUM and PAINTTEST; the first also with the Pentium MMX and Pentium II builds.
  GUITEST check 292 compares small pictures with bits it works out itself.
- **Others wait no longer.** GDIGAP, three runs each: gaps of 10 to 23 ms in both, except the known longer ones through regions and paths. Its operations take as long as on main within 3%;
  the only stretch of 8 bits, drawn once, takes 13 to 16 ms (12 to 13), the code's first load. Repeated it is 1% faster.
- **Still behind SE:** 16×16 with a pattern brush, up to twice SE's time (main four times), where each of the 8 rows has its own constants ([done since](#small-pictures-under-pattern-brushes)). `NOTSRCCOPY` onto a 24-bit
  screen takes 5% longer. Reductions at equal depths, up to 3%. QEMU counts instructions, not the time of memory: a real 486 was not measured.
- **Compatibility.** `test-gdi32`, `test-user32`, `test-shell`, `test-ddraw` and `test-w16` pass on the 486 build. Not run: a display driver of Windows 98, a physical 486.
- **Cost.** GDI32.DLL grew by 18.5 KiB, 8 KiB of it room for the code.

### Small pictures under pattern brushes

What the section above left: 8-bit pictures of 16×16 under a raster operation and a brush that repeats after 8 pixels ([#767](https://github.com/Ultrarr/win98rw/pull/767)).
Same machine and probe (`OUT8 DEPTH o`), 24 December 2026, main `7617b46` and the change, [all numbers](bench/pattern-fills.json). Microseconds for one call into a DIB section:

| 16×16 | 16 bits, main | Now | SE | 24 bits, main | Now | SE | 32 bits, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| `PSDPxax`, one-bit pattern | 258 | 128 | 146 | 335 | 163 | 182 | 220 | 116 | 165 |
| `PSDPxax`, hatch | 290 | 140 | 129 | 362 | 172 | 162 | 263 | 134 | 149 |
| `PSDPxax`, pattern of colours | 754 | 141 | 129 | 746 | 178 | 162 | 698 | 136 | 150 |
| `MERGECOPY`, one-bit pattern | 248 | 119 | 130 | 324 | 150 | 158 | 210 | 104 | 138 |
| `MERGECOPY`, hatch | 283 | 127 | 114 | 352 | 160 | 137 | 251 | 111 | 121 |
| `MERGECOPY`, pattern of colours | 750 | 131 | 114 | 739 | 159 | 137 | 682 | 118 | 121 |
| `NOTSRCCOPY`, no brush | 96 | 88 | 98 | 84 | 75 | 113 | 75 | 66 | 101 |

- **The brush** was prepared anew for each call, 64 pixels of it for a hatch and a pattern of colours, whose constants were then worked out again too. Now every repeating brush has a number that stands for how it looks
  ([gdi.h](../w32/gdi32/gdi.h), `look`), and what was made for the number is used again: the rows of the brush, the constants, the code.
- **The rows** each have their own code. It is entered once a row with all that does not change between them worked out before, and ends at the row's last pixel but for a part of a dword; before, the pixels after the last whole period went through a loop of single ones.
- **Pixels** are main's: 157,500 random calls at 16, 24 and 32 bits (`OUT8 DEPTH r`) and 22,000 others at 8 to 32. GUITEST check 292 now draws
  often enough under each brush to reach the code made for its rows, with pictures from one pixel wide.
- **Still behind SE:** hatches and patterns of colours took up to 17% longer at 16 and 24 bits, now up to 5% ([below](#hatches-and-patterns-of-colours-at-16-and-24-bits)). QEMU counts instructions, not the time of memory.
- **Others wait no longer.** GDIGAP's `fill-dither`, `fill-pattern` and `fillrect-pattern`, which run in one go, take 4 ms (were 10 to 11), `rect-pattern` 10 (16), `path-pattern` 143 (153).
  `region-fill`, hundreds of scraps one row high, takes 91 ms (86). The rest and all other gaps are main's within 3% and a few ms.
- **Cost.** GDI32.DLL grew by 5 KiB, 4 KiB of it room for the code.

#### Hatches and patterns of colours at 16 and 24 bits

What was left of it ([#829](https://github.com/Ultrarr/win98rw/pull/829)). Same machine and probe, 25 December 2026, main `fe1a257` and the change. Microseconds for one call into a DIB section:

| 16×16 | 16 bits, main | Now | SE | 24 bits, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|
| `PSDPxax`, hatch | 139 | 128 | 130 | 169 | 154 | 162 |
| `PSDPxax`, pattern of colours | 142 | 132 | 130 | 179 | 166 | 162 |
| `MERGECOPY`, hatch | 129 | 116 | 114 | 157 | 136 | 137 |
| `MERGECOPY`, pattern of colours | 130 | 117 | 114 | 160 | 143 | 137 |
| `PATPAINT`, hatch | 141 | 132 | 130 | 174 | 156 | 162 |
| `PATPAINT`, pattern of colours | 145 | 135 | 130 | 181 | 170 | 162 |

- **Row ends.** At these depths a row often starts or ends inside a dword, and the pixels there took a slower way. Now each row runs over whole dwords, and the neighbouring
  pixels it touched are put back (`mix_rows_over` in [mixcode.inc](../w32/gdi32/draw/mixcode.inc)). It does not do so on the screen, where they would flicker, or where a row of the source would be read outside its bitmap.
- **Pixels** are main's: 40,000 random calls of each of five kinds at 16 and 24 bits, with brushes and operations that stay long enough to reach this code, and 10,000 of each with `OUT8 DEPTH r`.

### Whole DIBs of 4 and 16 bits

`SetDIBitsToDevice` with all of a 640×480 DIB, and 1,000 times with a 16×16 one, onto the screen. QEMU, `-icount shift=5`, 24 December 2026, main `76cf6d0` and the
change. Milliseconds; SE's from the same probe in [#728](https://github.com/Ultrarr/win98rw/pull/728).

| DIB, screen | Whole, main | Now | SE | 1,000 small, main | Now |
|---|---:|---:|---:|---:|---:|
| 4 bits, 8 | 231 | 45 | 18 to 32 | 404 | 174 |
| 4 bits, 16 | 238 | 42 | 18 to 32 | 396 | 169 |
| 4 bits, 24 | 253 | 72 | 18 to 32 | 423 | 197 |
| 4 bits, 32 | 236 | 72 | 18 to 32 | 357 | 197 |
| 16 bits, 8 | 806 | 100 | 56 | 971 | 248 |
| RGB555, RGB565 | 222 | 54 | - | 452 | 224 |
| 8 bits, 8 | 57 | 56 | - | 264 | 204 |

The other pairs take as long as before, within 2%. Each of the three went pixel by pixel through 32-bit values. Now:

- **4 bits:** a table has both pixels of a byte as they go to the surface (`pair_table` in [blit.inc](../w32/gdi32/draw/blit.inc)). It is kept for the next row.
- **16 to 8 bits:** by the pixel's upper five bits a channel, as from 24 bits ([scale.inc](../w32/gdi32/draw/scale.inc)). `GetDIBits` to 16 colours reads the same table.
- **RGB555 and RGB565:** two pixels at a time (`row_16_16` in [pix16.h](../w32/gdi32/pix16.h), compared with single pixels by `pix16test`).
- **Pixels** are main's: 380,000 random calls (blits, stretches, DIB calls, shapes, text, regions on bitmaps of all depths) and 56,000 of the two DIB calls,
  screens of 8, 16, 24 and 32 bits.

Since [#894](https://github.com/Ultrarr/win98rw/pull/894) a DIB of 4 bits takes half as long at 8 bits (the same probe, 27 December 2026, whole, main `77bbbf7` and the change, ms): 45 and 22 at 8 bits,
42 and 27 at 16, 72 and 52 at 24, 72 and 57 at 32. Four pixels of 8 bits are one "or" of two table entries, four of 24 bits three dwords.
`-icount` counts instructions. On the [86Box GD5429](testing/gd5429.md#one-bit-patterns-and-repeated-fills), a 486 with
the time of its memory and bus, whole DIBs of 4 to 32 bits take 53 to 103% of SE's time at 8 to 24 bits, so SE's fewer instructions gain nothing there.

### Lines of an EDIT control

A multi-line EDIT control broke its whole text into lines again after every
change, and drew all its visible lines. Now it finds only the lines around the change again,
up to the first one that starts at the same character as before, and moves the
starts of the rest (`lines_changed` in [edit.c](../w32/user32/edit.c)). It draws the lines
that changed, and the ones below when their number changed. The loop over the
characters is shorter, and `memmove` towards higher addresses copies dwords.
[wndgap.sh](../scripts/wndgap.sh), main `e10c972` and the change, 486 with 20 MiB, one run each, ms.
SE is from the [H08c run](#h08c-sendmessage).

| Operation | Alone, main | Alone, now | Alone, SE | Gap, main | Gap, now | Gap, SE |
|---|---:|---:|---:|---:|---:|---:|
| 20 characters typed into 30000 | 1455 | 67 | 138 | 74 | 13 | 59 |
| 30000 characters set as the text | 69 | 33 | 199 | 71 | 34 | 107 |
| The control made narrower and wider again | 128 | 56 | 467 | 66 | 30 | 113 |
| 1000 strings into a sorted list | 1838 | 1493 | 592 | 22 | 22 | 113 |

- **With undo, margins and tab stops** ([H12](testing/win32.md#messages-of-an-edit-control)) the same run gives 64 ms for
  the typing, 32 for the text and 59 for the width (65, 31 and 56 just before it).
- **The same lines.** 720000 random edits with random character widths gave the same table
  as breaking the whole text (a program on the build machine, with the control's code). GUITEST does
  [1200 with pixels](testing/win32.md#lines-of-an-edit-control).
- **SE's line breaks.** The [same probe on SE](testing/win32.md#lines-of-an-edit-control) showed a difference
  main had too. Any number of blanks could hang over the right edge. On SE one blank or
  tab does, after a word, and further ones start the next line. A blank before the end of the
  paragraph or text starts none. With that rule all 1200 texts break as on SE.
- **Not copied from SE.** When a blank splits the first word of a line and its
  first part would fit on the line before, SE sometimes leaves the line as it was. The same text set anew
  breaks differently there. Ours does not depend on how the text came about.
- **Cost.** USER32 is 1 KiB larger in its file and 4 KB more memory is in use at the desktop. Boot took 2.92 s on
  both builds (medians of five, 2.8–6.2 s with the host's load). The other [bench](#how-we-measure) rows on the 486
  changed by less than 1%.
- **Compatibility.** `test-user32` passes on the 486. Not run: a physical 486.

### DrawText

DrawText kept its lines in a table of 128, so the height of a longer text was
wrong and the rest was not drawn. A line of more than 512 characters was cut. To find
the end of a line it measured the line again for every character. Now
[text.c](../w32/user32/text.c) finds one line at a time, without a table, and
draws or counts it at once. For a text of 48 characters or more it reads the
widths of the font's characters once and adds them up. Drawing ends
with the first line below the box.

Main `d59af80c` and the change, 486 with 20 MiB (`-icount shift=5`), one run each. SE is the
same machine with Windows 98 SE. [wndgap.sh](../scripts/wndgap.sh) measures the 30000 characters
of the [H08c run](#h08c-sendmessage) in 66 ms (223 before, SE 142). A probe with
the two fonts of dialogs gave, in ms:

| Operation | Fixed font, main | Now | SE | GUI font, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|
| 300 labels drawn | 66.9 | 56.2 | 59.2 | 64.7 | 53.9 | 47.4 |
| 1000 labels measured | 133 | 126 | 120 | 133 | 126 | 100 |
| 200 wrapped labels measured | 396 | 83 | 136 | 507 | 83 | 136 |
| 100 wrapped labels drawn | 272 | 107 | 88 | 318 | 96 | 95 |
| 200 labels with `DT_END_ELLIPSIS` measured | 36* | 67 | 49 | 36* | 77 | 53 |
| 30000 characters measured | 200* | 71 | 153 | 352* | 68 | 140 |
| the same with `&` prefixes | 200* | 95 | 317 | 352* | 90 | 371 |
| 30000 characters drawn in a box of 200 pixels | 216 | 17 | 7.9 | 375 | 21 | 13 |
| 30000 characters with tabs measured | 244* | 111 | 400 | 422* | 106 | 480 |

\* Main did not do the whole work: it stopped after 128 lines, and did not cut the text while measuring.

- **The same results as SE.** The [probe](testing/win32.md#drawtext) with five times the
  random texts printed 5620 results, all equal on both systems.
- **Slower than SE after this**: short labels in the GUI font, ellipses, and a long text in a small box.
  [Less work for each call](#drawtext-labels-and-ellipses) followed.
- **Compatibility.** `test-user32`, `test-shell`, `test-w16` and `test-kernel32` pass on the 486.
  Not run: a physical 486.

### DrawText labels and ellipses

Where the time went, and what changed:

- **The font's file (GDI32).** Before it draws, DrawText asks for the data of glyphs that are not made yet.
  A `&` or a line end is never drawn, so its glyph is never made and each call asked again through
  the font engine: about a third of the time to measure a label. Now a character is asked for once.
- **Many calls (both).** A label took a separate GDI32 call for each metric and piece of
  text. Now one call returns the font's size and the widths of its characters
  ([w98text.h](../w32/lib/w98text.h)), and USER32 adds them up for a text of any length. Mapping
  modes, justified text and negative spacing still go through GDI32's measuring.
- **Ellipses (USER32).** The search for the place of the cut measured the text again at every step, and the whole text
  before it. Now one look finds the place and ends at the edge of the box. A text cut to fewer
  than 260 characters needs no memory from the heap.
- **Small things.** The line under a prefix is a filled rectangle instead of a pen made, used and deleted.
  The end of the text is found four bytes at a time. The nearest static colour is remembered.

[TEXTTIME](testing/win32.md#drawtext) on main `3e7d24c4` and the change, 486 with 20 MiB (`-icount shift=5`, QEMU 8.2.2), one
run each, and on Windows 98 SE on the same machine with its Cirrus driver, 8 bits a pixel. The operations
are not those of the table above. Into the screen, in ms:

| Operation | Fixed font, main | Now | SE | GUI font, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|
| 300 labels drawn | 82.7 | 48.3 | 59.2 | 81.9 | 47.5 | 59.5 |
| 300 centred labels drawn | 91.6 | 51.7 | 68.2 | 90.6 | 50.7 | 65.6 |
| 300 labels drawn as a STATIC does | 108 | 56.5 | 87.4 | 104 | 53.6 | 85.3 |
| 1000 labels measured | 104 | 35.3 | 99.4 | 104 | 35.3 | 99.4 |
| 200 wrapped labels measured | 131 | 78.2 | 247 | 122 | 70.8 | 270 |
| 100 wrapped labels drawn | 175 | 140 | 176 | 146 | 114 | 180 |
| 200 labels with `DT_END_ELLIPSIS` measured | 101 | 23.9 | 79.4 | 122 | 24.8 | 86.3 |
| 200 drawn | 145 | 64.0 | 102 | 181 | 78.6 | 119 |
| 200 drawn with `DT_NOPREFIX` | 125 | 60.7 | 55.8 | 154 | 73.9 | 64.8 |
| 200 paths with `DT_PATH_ELLIPSIS` drawn | 123 | 63.0 | 63.3 | 140 | 78.6 | 73.5 |
| 30000 characters measured | 98.4 | 80.2 | 303 | 93.8 | 76.4 | 366 |
| the same with `&` prefixes | 105 | 79.7 | 320 | 99.5 | 75.3 | 419 |
| the same with tabs | 111 | 83.9 | 325 | 118 | 88.4 | 467 |
| 30000 characters drawn in a box of 200 pixels | 19.8 | 6.9 | 9.9 | 24.4 | 11.2 | 16.6 |
| the same with `DT_END_ELLIPSIS` | 54.1 | 6.9 | 50.6 | 58.1 | 11.2 | 56.4 |

- **Into a bitmap** all 30 results are faster than SE's.
- **Slower than SE at that point**, on the screen only: ellipses with `DT_NOPREFIX` (9% and 14%) and paths in the GUI font
  (7%). About half of that time went into the pixels, which the CPU draws here. [Now all are faster](#drawtext-black-text).
- **The same results as SE.** The [probe](testing/win32.md#drawtext) with five times the random texts
  printed 5620 results, all equal on both systems.
- **Other work.** `bench.sh`, three runs each: a window is created and painted in 3.6 ms (3.9 before), a program with
  a window starts in 10.8 ms (11.6). The boot time varied more between runs (3.7 to 9.9 s, the host's disk) than between the builds.
- **Compatibility.** `test-user32`, `test-gdi32`, `test-shell`, `test-w16` and `test-kernel32` pass on the 486.
  Not run: a physical 486.

### Paths, regions and clipping

[Paths, regions, clipping and brushes](cleanroom/paths.md) as on Windows 98 SE were
to cost no speed. Thousands of guest instructions for one call on a 32-bit bitmap of
300×200, the best of 8 rounds, QEMU with `-icount shift=3` (the same
count on every run), 486 build of GDI32.DLL: main `affaf6f` and the change.

| Calls | main | now |
|---|---:|---:|
| `CombineRgn` of a rectangle with 60 | 40.5 | 17.5 |
| `CreatePolygonRgn`, a star | 1145.4 | 74.5 |
| `SaveDC`, `IntersectClipRect`, `RestoreDC` | 3.6 | 1.8 |
| `Arc` | 252.4 | 106.2 |
| `Pie` | 325.0 | 222.0 |
| `BitBlt` 64×64 from a 1-bit bitmap | 112.8 | 59.3 |
| `StretchBlt` from it to 32×32 | 93.9 | 80.8 |
| `StretchBlt` from it to 200×200 | 753.5 | 824.4 |
| `FillPath`, a star | 89.0 | 87.5 |
| `StrokePath`, a star and a curve | 35.8 | 41.9 |
| `PolyBezier`, one curve across 300×200 | 25.5 | 33.5 |
| `Ellipse` | 94.9 | 95.7 |
| `Polygon` | 97.4 | 96.3 |
| `PatBlt` | 11.1 | 11.1 |
| `TextOut` | 5.6 | 5.6 |
| `LineTo` | 2.8 | 2.8 |
| `CreateSolidBrush`, select, fill 20×20, delete | 1.4 | 1.6 |
| `GetDC`, fill 8×8, `ReleaseDC` | 2.0 | 2.1 |
| `CreateCompatibleDC`, `DeleteDC` | 0.6 | 0.7 |
| `PatBlt` through 60 rectangles | 30.0 | 31.7 |
| `CreateEllipticRgn` 149×149 and `FillRgn` | 24.7 | 74.4 |

- Regions grow as needed and are combined in one pass; before, 64 rectangles were the most.
- An elliptic region was its bounding rectangle on main, so its fill was cheaper: now it has a
  rectangle for each row, and costs less than `Ellipse` does.
- A curve has the points Windows 98 gives it, more than before.
- What became slower here is measured against SE and sped up [below](#scrolled-lists-and-curves).

### Painting as Windows 98 SE does

Since [H16's painting](testing/win32.md#what-is-painted-when) every window keeps an update region, and `SetWindowPos` draws the
frames and backgrounds it uncovered before it returns, once for each call. [WNDGAP](testing/win32.md#pauses-in-window-operations)
(`-icount shift=5`, 486 with 20 MiB, QEMU 8.2.2, GCC 13), in ms, against main `efd6ffa`:

| Operation | main | Now | SE |
|---|---:|---:|---:|
| 100 controls moved together (`kids-move`) | 33 | 2 | 8 |
| 100 controls placed in one batch (`kids-defer`) | 118 | 259 | 276 |
| 100 controls placed one by one (`kids-each`) | 738 | 1611 | 1839 |
| a window covered and uncovered (`win-cover`) | 0 | 4 | 6 |
| 20 windows made and shown (`win-create-20`) | 90 | 124 | 154 |
| 40 scrolls (`win-scroll-40`) | 4 | 11 | 17 |

The other 24 operations are level with main. What takes longer is painting that main left out and SE does. `bench` is
level with main: nothing is more than 4% slower.

### Scrolled lists and curves

Matching Windows 98 SE ([H16](plan/win32.md)) had made an icon view of 1000 items slower to scroll
([#608](https://github.com/Ultrarr/win98rw/pull/608)), and curves, scaled monochrome bitmaps and filled elliptic regions slower to draw
([#607](https://github.com/Ultrarr/win98rw/pull/607)). [LVTIME and CURVTIME](testing/win32.md#speed-of-lists-and-curves) time both on main `4e75ed79`, on the
change and on SE: 486 with 20 MiB (`-icount shift=5`, QEMU 8.2.2), 8 bits a pixel, CIRRUSMM.DRV on SE, GCC 13.

A list view of 1000 items, in ms (the counts are the steps of one operation):

| Operation | Icons, main | Now | SE | Small icons, main | Now | SE | List, main | Now | SE | Report, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 30 lines down | 1644 | 133 | 237 | 1448 | 111 | 236 | 1040 | 445 | 445 | 393 | 67.5 | 60.0 |
| 30 times a line down and up | 3304 | 311 | 593 | 2893 | 218 | 462 | 2082 | 729 | 708 | 797 | 137 | 104 |
| 5 pages | 276 | 120 | 125 | 242 | 96.3 | 190 | 174 | 116 | 111 | 72.6 | 58.2 | 48.9 |
| 10 full paintings | 425 | 221 | 260 | 356 | 174 | 388 | 343 | 260 | 227 | 130 | 101 | 103 |
| 60 items selected | – | 108 | 142 | – | 76.5 | 132 | 75.6 | 65.1 | 91.4 | 60.9 | 49.5 | 76.5 |
| filled (control) | 69.0 | 69.0 | 215 | 65.5 | 65.8 | 215 | 65.5 | 65.6 | 1317 | 59.8 | 59.9 | 596 |

- **Scrolling** drew the whole window again. It now moves what is still seen with `ScrollDC` and draws the strip that came
  into view, as SE does. It still draws everything while a label is edited, without a background colour, before a
  painting that is due, and when it scrolls both ways at once.
- **The scroll range** of an icon view needs the place of every item. It is kept until an item, a size or the view changes,
  and items above and below the painted rows are skipped by their position.
- **The masks of icons** go out four pixels at a time (below), which all the paintings gain from.
- **Left then:** a report takes up to 32% longer than on SE for single lines, 19% for pages, and a list up to 14%. The time is
  spread over DCs, texts and pictures, and SE moves the pixels with the display chip, where the bench has a plain frame buffer. [Since](#curves-and-reports-again) a report is faster than on SE line by line.

Drawing on a 32-bit DIB section, where the display driver does not help SE, in µs for one call:

| Call | main | Now | SE |
|---|---:|---:|---:|
| `PolyBezier` across 300×200 | 1079 | 438 | 289 |
| `PolyBezier`, 30 pixels | 453 | 155 | 113 |
| `LineTo`, 190 rows | 92 | 76 | 77 |
| `Polygon`, a star | 3402 | 1941 | 2316 |
| `Rectangle` 50×30 | 155 | 125 | 114 |
| `Arc` 150×150 | 2931 | 754 | 767 |
| `Pie` 150×150 | 6089 | 2398 | 2099 |
| `StrokePath`, a star and a curve | 1453 | 836 | 824 |
| the same with a pen 5 wide | 12409 | 8581 | 12179 |
| `FillPath`, a star | 3096 | 1689 | 2285 |
| `FillPath`, a curve | 1971 | 1302 | 1736 |
| `FlattenPath` | 453 | 229 | 217 |
| `CreateEllipticRgn` 150×150 and `FillRgn` | 2457 | 1691 | 4423 |
| `CreateRoundRectRgn` and `FillRgn` | 1974 | 1018 | 1673 |
| `CreatePolygonRgn`, a star | 2596 | 1546 | 1331 |
| `CombineRgn`, an ellipse and 60 rectangles | 4346 | 1657 | 1456 |
| `BitBlt` 64×64 from a 1-bit bitmap | 1900 | 825 | 931 |
| `StretchBlt` from it to 32×32 | 2630 | 2376 | 4047 |
| to 128×128 | 13908 | 8432 | 11533 |
| to 200×200 | 30031 | 17156 | 21833 |
| `Ellipse` 150×150 (control) | 2968 | 2853 | 4010 |
| `FillRgn` of an ellipse (control) | 1119 | 1119 | 2319 |
| `PatBlt` through 60 rectangles (control) | 1494 | 1498 | 1996 |

- **Lines** one pixel wide in one colour that lie in one visible rectangle need no 64-bit sums and no clipping by
  division (`thin_plain` in [pen.c](../w32/gdi32/pen.c)).
- **Curves** are halved in whole numbers (`curve_small` in [path.c](../w32/gdi32/path.c)): halving is exact in them, so the points are the same as
  in floating point, which very large curves still use. A single curve needs no memory from the heap.
- **Polygons** keep their edges in order between the rows where one begins or ends, and hand over 64 rows at a time.
- **Arcs** look for their ends only near the ends, and an ellipse up to 256 pixels across is computed in 32 bits.
- **Regions** are combined without copying: rows only one of the two has go over as they are.
- **Bitmaps of 1 bit** are drawn half a byte at a time from a table of 16 entries. AND, OR and XOR of equal formats go by dwords.
- **What was faster than SE already** (ellipses and their regions, clipping) is a control. Elliptic regions share the faster code.
- **Left then:** curves take 1.4 to 1.5 times as long as on SE (3.7 to 4 times before), pies, polygon regions and `CombineRgn` 14 to 16% longer.
  [Since then](#curves-and-reports-again) all of them are faster than on SE.
  On the screen SE leaves small rectangles, monochrome bitmaps and fills through a region to the Cirrus chip.
- **The same pixels.** 30000 random calls (curves, polygons, arcs, regions, paths, 1-bit bitmaps, blits onto themselves, with clip regions,
  raster operations and coordinates up to ±200000) gave the same pixels, regions and answers on main and now at 1, 4, 8, 16, 24 and 32 bits a pixel. The list view
  looks after every scroll as when it is drawn again (GUITEST check 266).
- **Others wait no longer.** [GDIGAP](testing/win32.md#pauses-in-drawing): 300 region operations 1.1 s (6.9), their longest pause 15 ms (45), 2000 masked
  blits 488 ms (1051), 2000 lines and 2000 rectangles within 7% of main.
- **Compatibility.** `test-gdi32`, `test-user32`, the main and display runs on the 486 and the system runs pass. The Wine tests of
  GDI32 and of COMCTL32's list view, tree view, header, tab, tool bar and image lists have no new failure. Not run: a physical 486.

### Curves and reports again

What [the section above](#scrolled-lists-and-curves) left slower than Windows 98 SE, with the same probes on the same 486 (main `c6929c2`; for
the lists, whose code had not changed since, `efd6ffa`). Drawing on a 32-bit DIB section, in µs for one call:

| Call | main | Now | SE |
|---|---:|---:|---:|
| `PolyBezier` across 300×200 | 437 | 240 | 289 |
| `PolyBezier`, 30 pixels | 156 | 88 | 113 |
| `FlattenPath` | 228 | 177 | 217 |
| `StrokePath`, a star and a curve | 836 | 650 | 824 |
| `Pie` 150×150 | 2398 | 2009 | 2099 |
| `CreatePolygonRgn`, a star | 1546 | 1070 | 1331 |
| `CombineRgn`, an ellipse and 60 rectangles | 1657 | 1332 | 1456 |
| `CreateEllipticRgn` 150×150 | 574 | 345 | – |
| `CreateEllipticRgn` 150×150 and `FillRgn` | 1691 | 1462 | 4423 |
| `CreateRoundRectRgn` and `FillRgn` | 1021 | 971 | 1673 |
| `Polygon`, a star | 1941 | 1505 | 2316 |
| `FillPath`, a star | 1689 | 1327 | 2285 |
| `FillPath`, a curve | 1302 | 1215 | 1736 |
| `Arc` 150×150 | 754 | 711 | 767 |
| `LineTo`, 190 rows | 76 | 72 | 77 |
| `Rectangle` 50×30 | 125 | 113 | 114 |
| `Ellipse` 150×150 (control) | 2853 | 2853 | 4010 |
| `PatBlt` through 60 rectangles (control) | 1498 | 1498 | 1996 |

A report of 1000 items, in ms:

| Operation | main | Now | SE |
|---|---:|---:|---:|
| 30 lines down | 71.5 | 42.9 | 60.0 |
| 30 times a line down and up | 170 | 89.6 | 104 |
| 5 pages | 60.9 | 54.3 | 48.9 |

- **Curves** are walked with differences (`curve_small` in [path.c](../w32/gdi32/path.c)): the lines all halving ends in are equally
  long steps of the parameter, so each next point is three additions in whole numbers. The points are those of halving.
  1560 of 2.8 million random curves are too large for 32 bits and still go by floating point.
- **Lines between the points** go straight into the bitmap one after another, without the set-up of a single `LineTo`.
- **Polygon rows** where no edge begins, ends or crosses another take their spans from the edges as they are.
  A region is built from these rows without a list in between, and equal rows become one band at once.
- **Pies and elliptic regions** take each row's ends from the ellipse's own table.
- **`CombineRgn`** estimates its memory as it goes and hands its list over instead of copying it.
- **A report** sent its header a layout message for every line, though only sideways scrolling moves it, and the header was
  drawn again. The scroll bar drew its whole track. Now only the part that the thumb uncovered is drawn, which the other views gain
  from too (30 lines down in the small icon view 128 → 112 ms).
- **Left then:** pages of a report took 11% longer than on SE, single lines of a list view up to 4%, its pages 5%.
  [Since then](#pages-of-reports-and-lists) both are faster than on SE.
- **The same pixels.** [DRAWSUM](testing/win32.md#speed-of-lists-and-curves) gives the same sums with both GDI32 in 324000 random calls at 1, 4, 8, 16, 24 and
  32 bits a pixel, and 31.5 million points of random curves are equal. With one rounding made wrong on purpose 548 of 600 sums differ.
- **Others wait no longer.** The longest pauses of GDIGAP are within 2 ms of main's.
- **`gdi32:bitmap`** of the Wine tests ran into its limit of 6 minutes. It neither hung nor drew slowly: it prints 348000 failures through an
  unbuffered `stdout`, and MSVCRT wrote every character with its own `WriteFile`. The `printf` functions, `fwrite` and `fputs`
  now write what one call has at once, and the test ends after 25 s. CRTTEST check 37 looks at the file after each such call.
- **Compatibility.** All groups of `test-qemu.sh` pass on the 486, Pentium MMX and Pentium III, and the Wine tests of GDI32 and COMCTL32 have no new
  failure against main. Not run: a physical 486.

### Pages of reports and lists

What [the section above](#curves-and-reports-again) left slower than Windows 98 SE, with LVTIME on the same 486 (`-icount shift=5`, QEMU 8.2.2,
8 bits a pixel, CIRRUSMM.DRV on SE, GCC 13; main `c2abc0f`). SE was measured again and gave the earlier figures. 1000 items, in ms:

| Operation | Report, main | Now | SE | List, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|
| 30 lines (columns) down | 45.6 | 38.9 | 60.0 | 465 | 321 | 445 |
| 30 times one down and up | 92.4 | 82.4 | 104 | 757 | 542 | 708 |
| 5 pages | 56.2 | 44.1 | 49.0 | 120 | 84.0 | 111 |
| 10 full paintings | 104 | 78.7 | 103 | 267 | 195 | 227 |
| 60 items selected | 53.1 | 47.3 | 76.3 | 67.9 | 62.3 | 91.4 |
| filled (control) | 63.1 | 63.1 | 596 | 74.1 | 74.1 | 1317 |

The icon views gain as well: 5 pages 120 → 112 ms (SE 125) with large icons and 97.6 → 84.5 (SE 191) with small ones.

- **The DCs of the pictures** (`il_hold` in [imagelist.c](../w32/comctl32/imagelist.c)). Every picture made two memory DCs, for the image and its
  mask, and deleted them again. A painting of the list view now keeps them from one item to the next. Each pair of sheets of an image
  list has a number, so a list that grows or goes while its items are painted is noticed.
- **The width of a label** was measured for every painting, in a report twice, each time with a DC of its own. The width that the list view
  keeps until the text or the font changes is used. Texts the parent is asked for are still measured.
- **The buffer** for a text of the parent is no longer copied for every column.
- **The same pixels.** 120 random list views (all four views, colour depths of the image list, overlays, state images, cut and selected items, custom
  draw with other fonts and colours, texts from the parent), each looked at after 10 steps, gave the same sums with both COMCTL32 at 8 and at 16 bits
  a pixel. The records of LVTEST and CCTEST are the same as before. The new group of GUITEST check 266, in which the parent adds pictures
  during a painting, gives the same on SE. Without the look at the number of the sheets it fails.
- **Compatibility.** The 29 Wine tests of COMCTL32 have the same failures as with main's DLL, one by one. Not run: a physical 486.

### Windows that keep the picture below

[SAVETIME](testing/win32.md#the-picture-under-a-window) shows a window over a program with 40 labels and two lists, paints it, destroys it
and lets the program paint what it has to (H19). In ms, main `0a3f668`:

| Operation | 486, main | 486, now | P-MMX, main | P-MMX, now |
|---|---:|---:|---:|---:|
| the size of a menu, 20 times | 212 | 167 | 53.0 | 41.7 |
| the size of a dialog, 10 times | 306 | 100 | 76.4 | 24.9 |
| 580×420, 5 times | 239 | 75.9 | 59.5 | 18.9 |
| the same three without `CS_SAVEBITS` | 212, 306, 238 | 211, 306, 238 | 53.0, 77.2, 59.5 | 52.6, 76.4, 59.5 |
| 2000 small `PatBlt` in a window below | 254 | 279 | 63.4 | 69.6 |
| the same with no picture kept (control) | 246 | 246 | 61.3 | 61.4 |

- **Memory:** the picture of 580×420 at 8 bits a pixel takes 240 KB while the window is up, and all of it is free again afterwards.
  With 6 MB of memory it is not taken, and the time is main's.
- **The bench** on the 486 is within 1.2% of main (a window made and shown 3.62 → 3.66 ms), boot time included.

### Small holes in a heap

Since [#614](https://github.com/Ultrarr/win98rw/pull/614) filling a sorted list with 1000 strings took half as long again. USER32's list box had not
changed. The settings USER32 now reads at the start leave a hole of a few bytes near the front of the shared heap, and `HeapAlloc`
([mem.c](../w32/kernel32/mem.c)) began each search at the first free block of any size: every string walked over all the blocks made
since. A profile (`qprof`) counted 0.27 million instructions in `HeapAlloc` before #614 and 10.6 million after, for the 1000 strings.

The heap now remembers where to start for each of eight sizes (16 bytes to 1 KiB), so a small hole holds up only requests that may fit in it.
The block found is the same as before. [WNDGAP](testing/win32.md#pauses-in-window-operations) (`-icount shift=5`, 486 with 20 MiB, QEMU 8.2.2, GCC 13), in ms:

| Operation | Before #614 | main | Now | SE |
|---|---:|---:|---:|---:|
| 1000 strings into a sorted list | 356 | 510 | 346 | 592 |
| the list emptied | 8 | 8 | 14 | – |
| 100 controls made | 78 | 80 | 75 | – |
| 100 controls destroyed | 10 | 14 | 17 | – |
| a menu of 300 items made and destroyed | 12 | 11 | 14 | – |

The other 25 operations are level with main. A `HeapFree` costs about 6 µs more on this 486, for keeping the eight places right.

### Many blocks in a heap

3DMark2000's town (Game 2) holds thousands of blocks and takes and gives back a few hundred for each frame. A free block low in the
heap brought the start of the search back, and the next request walked over every block in use again: 58 blocks for each of
65,536 calls, 90 in the worst stretch, nearly each header a cache miss. How long that took depended on where the blocks
happened to lie, so a program could change its speed with the display driver.

Each arena now knows, for every 8 KiB of it, the first block and a size that no free block there exceeds
([mem.c](../w32/kernel32/mem.c)). `HeapAlloc` passes the parts that cannot have the size without touching their blocks. It
still takes the first block that fits, so every block gets the address it got before: old programs that use a block they
have freed keep working. Arenas over 4 MiB, which a single large block can make, have larger parts, 512 at most.

3DMark2000 1.1 in 86Box (Pentium MMX 233, Rage Pro PCI, 640×480×16, `CPU=pmmx`), frames a second from the times of the page changes,
one run each; the Rage driver is [ours](https://github.com/Ultrarr/ati-m1-new-win98):

| Test | ATI's driver, main | Now | Rage driver, main | Now |
|---|---:|---:|---:|---:|
| Game 1, low detail | 17.42 | 17.50 | 20.26 | 20.26 |
| Game 1, medium | 10.06 | 10.04 | 11.73 | 11.71 |
| Game 1, high | 3.25 | 3.24 | 4.12 | 4.12 |
| Game 2, low detail | 17.26 | 19.71 | 18.17 | 20.79 |
| Game 2, medium | 7.39 | 8.80 | 7.43 | 8.49 |
| Game 2, high | 4.20 | 4.56 | 4.21 | 4.60 |

Game 2 still varies by a few percent with what ran before it: started first, its medium test gives 8.62 and 8.79 (main: 5.76 and 5.95).

- **Same addresses.** The old and the new source, built for the host with arena headers of one size, gave the same addresses
  in 45 runs of 80,000 random calls (7, 300 and 5000 blocks, three mixes of sizes, up to 28 arenas), with `HeapValidate` every
  1009 calls.
- **Cost.** An arena's header takes 6 bytes more for each part, 800 bytes in the usual 1 MiB. With few blocks,
  [WNDGAP](testing/win32.md#pauses-in-window-operations) (486 with 20 MiB, `-icount shift=5`) takes 0.5% longer in the sum of its
  43 operations, 7787 ms (7752). Those that do little else than allocate take a few ms more: 1000 strings into a list 363 ms (357),
  100 controls 78 (74), `kids-loop-200` 75 (69). Small blocks alone took 40 % longer, [now 7 %](#against-the-reference-27-december-2026).
- **Tests.** `test-kernel32` on the 486 and the Pentium MMX build, and with `K32_HEAPCHECK`. W32TEST 156 also checks the order.

### DrawText black text

A profile (`qprof`) of the two operations that were still slower than on SE gave 52% to the loop that draws the
characters on an 8-bit surface (`text8` in [text.inc](../w32/gdi32/draw/text.inc)).

- **Black text.** Black is colour 0, so one AND with a mask draws four pixels. Before, a load, three operations and a
  store did, which other colours still take.
- **The check for glyphs not made yet** (`made` in [ttf.c](../w32/gdi32/ttf.c)) looks at four characters at a time.

[TEXTTIME](testing/win32.md#drawtext) on main `affaf6f` and the change, and on SE, set up as above. Into the screen, in ms:

| Operation | Fixed font, main | Now | SE | GUI font, main | Now | SE |
|---|---:|---:|---:|---:|---:|---:|
| 200 with `DT_END_ELLIPSIS` drawn | 64 | 56 | 102 | 78.6 | 68.2 | 119 |
| 200 drawn with `DT_NOPREFIX` | 60.8 | 52.8 | 55.8 | 74 | 63.6 | 64.8 |
| 200 paths with `DT_PATH_ELLIPSIS` drawn | 63 | 55.7 | 63.5 | 78.7 | 68.4 | 73.4 |
| 300 labels drawn | 48.5 | 44.6 | 59.2 | 47.7 | 44.3 | 59.5 |
| 100 wrapped labels drawn | 140 | 124 | 176 | 114 | 100 | 181 |

- **Now all 15 operations are faster than on SE**, in both fonts, on the screen as well as into a bitmap. The closest is
  `DT_NOPREFIX` in the GUI font (2%). Measuring 1000 short labels takes 1% longer than before (35.8 ms, SE 99.5).
- **The same pixels.** DRAWTEST printed the same 1421 results with both builds. A program on the build machine drew
  800000 random characters in black, white and other colours and compared them with a pixel by pixel copy.
- **Compatibility.** `test-user32`, `test-gdi32`, `test-shell` and `test-w16` pass on the 486. Not run: a physical 486.

### H03 reads before the loader lock

The loader itself still lets nobody run while it waits for the disk.
What it is about to read now comes into the disk cache first, before the
loader lock is taken ([disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)).
[loadgap.sh](../scripts/loadgap.sh) loads DLLs for the first time and starts
programs on a disk with 12 ms per seek and 1.5 MiB/s, plain QEMU 486
with 20 MiB. Main `8fd1b68` and the change, three pairs in
alternating order, [all samples](bench/h03-ahead.json). The gap is the longest
time a ready peer process did not run, the lateness that of a 10 ms timer
thread. Median (worst), ms.

| First load or start | Total, main | Total, now | Gap, main | Gap, now | Lateness, main | Lateness, now |
|---|---:|---:|---:|---:|---:|---:|
| The program's own DLL | 37 (38) | 26 (32) | 37 (38) | 2 (2) | 27 (28) | 1 (2) |
| Another at the same base, relocated | 149 (157) | 148 (170) | 147 (149) | 4 (4) | 137 (139) | 2 (2) |
| DSOUND.DLL | 50 (66) | 44 (45) | 21 (24) | 2 (3) | 11 (13) | 2 (2) |
| COMDLG32.DLL and its imports | 35 (35) | 32 (34) | 35 (35) | 1 (2) | 25 (25) | 1 (2) |
| A third DLL of the program | 32 (35) | 33 (41) | 32 (35) | 2 (2) | 22 (25) | 0 (2) |
| A small program with its own DLL | 273 (274) | 276 (300) | 134 (142) | 131 (142) | 130 (137) | 123 (130) |
| FM.EXE until idle | 595 (598) | 563 (579) | 186 (213) | 165 (177) | 160 (182) | 114 (118) |
| 100 loads of a cached DLL | 49 (93) | 52 (59) | 14 (17) | 19 (20) | 3 (6) | 8 (9) |

- **First loads.** All 15 pairs of the first five rows had a shorter gap,
  and the load took about as long. On main the peer hardly ran
  during four of the five.
- **Program starts.** The longest pause is not the loader's. A trace of the
  page faults showed about ten in a row in the code of the shared system
  DLLs, 9 to 22 ms each, while the program starts, runs and ends. A fault
  there cannot wait, since these DLLs are not preempted. See
  [H03 program starts](#h03-program-starts) for what became of it.
- **A disk without delays.** Four pairs with neither seek nor rate limit:
  the gap of the relocated DLL went from 25–32 to 4–5 ms, its load from
  25–41 to 43–83 ms next to the busy peer.
- **Cached.** The [bench](#results) with -icount, one run each: start
  and exit of a program 5.396 and 5.502 ms (+2.0%), a window 12.687 and
  12.793 ms, FM.EXE 53.507 and 53.622 ms. One page more is in use.
  File, message and window rows stayed within 0.5%. The gap of the 100 cached
  loads changed by −4 and +5 ms by median in two series.
- **Failures.** LOADFAIL, LOADRACE, LDOWNER and the forced owner exit
  gave the same lines on both builds. LOADGAP ends a thread and a program while the
  disk is read for their load: both files could be deleted afterwards
  and the DLL loaded again, by two threads at once, at 20 and 8 MiB. The first version left the
  program's file open here. The file CreateProcess keeps open for the
  new process is now closed when that process ends first.
- **Compatibility.** Four main boots on the plain 486 passed, three of them before
  the relocation table's share was capped, W32TEST with
  its DLL cases included, and so did `test-kernel32` and `test-w16` with
  W16FAIL. Not run: Windows 98 SE, which has no such code path to compare,
  and a physical drive.

### H03 program starts

The pause of about 140 ms left above, with the same probe, disk and
machine (plain QEMU 486, 20 MiB, 12 ms per seek, 1.5 MiB/s). Main `e3ac5b2`,
the change and Windows 98 SE in rotating order, three runs each (SE four),
[all samples](bench/h03-start.json). Median (worst), ms.

| | Main | Now | Windows 98 SE |
|---|---:|---:|---:|
| A small program with its own DLL: longest gap | 140 (151) | 22 (24) | 34 (58) |
| Lateness of the 10 ms timer | 130 (140) | 12 (13) | 12 (26) |
| Start to exit | 305 (326) | 177 (199) | 1416 (1636) |
| FM.EXE until idle: longest gap | 151 (178) | 130 (150) | 57 (64) |
| Lateness of the 10 ms timer | 133 (136) | 115 (117) | 14 (26) |
| Start to idle | 520 (536) | 384 (397) | 2177 (3405) |

SE's start times vary widely from run to run. Its pauses do less.

- **The cause.** A trace of the disk reads showed that the small program's pause was
  its end, not its start. The code USER32, GDI32 and WINMM run at the end of every
  process was scattered over them: about eight disk reads in a row, also for a
  program that uses none of them. WINMM's six pages were read backwards,
  so read-ahead did not help.
- **The change.** That code now lies together in each DLL. KERNEL32 brings it
  in at the start of ExitProcess, when others may still run
  ([disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)).
  Two functions in otherwise unused pages of GDI32 are no longer called
  for nothing.
- **FM.EXE.** About 25 of its reads were small pieces of the font files, with a
  seek each. The first of them in a block of 8 KiB now reads the whole block.
  What is left is the first use of GDI32's line drawing (two reads, about 43 ms)
  and of the bold font (about 64 ms), inside calls that cannot wait.
- **Spread.** FM.EXE's longest gap varies more than three runs show. After a
  merge of main, 16 runs of each with three or four machines at a time: the small program's gap
  138 (145) and 24 (32) ms, FM.EXE's 208 (264) and 126 (288) ms. So
  FM.EXE's usual gap is shorter, its worst one is not: several of the reads
  that are left can follow each other without a break.
- **Cached.** The [bench](#results) with -icount, one run each: start
  and exit 5.510 and 5.450 ms, a window 12.770 and 12.709 ms, FM.EXE 53.494
  and 53.492 ms, memory in use 5012 and 5008 KB.
- **8 MiB.** One run each: the small program's gap went from 153 to 23 ms, FM.EXE's from 140
  to 133 ms.
- **Compatibility.** On the plain 486 the main boot, the serial boot and `test-w16`
  passed. Not run: a physical drive.

### H03 the first window

What was left of FM.EXE's pause above. Main `bd17061` and the change, 16 runs of
each, two and two at a time on a host with four CPUs, the same probe, disk and machine,
[all samples](bench/h03-window.json). SE's four runs are those above. Median (worst), ms.

| | Main | Now | Windows 98 SE |
|---|---:|---:|---:|
| FM.EXE until idle: longest gap | 165 (255) | 36 (48) | 57 (64) |
| Lateness of the 10 ms timer | 129 (211) | 29 (45) | 14 (26) |
| Start to idle | 399 (453) | 360 (383) | 2177 (3405) |

- **The cause.** A trace of the disk reads showed about 24 that nobody could
  run during: 3 in CreateProcess (30 ms), 8 for the first texts measured (70 ms), 6 of the
  FAT to count the free space (33 ms), 3 for the title's bold font (33 ms), 2 for
  GDI32's line drawing, used for the title buttons (43 ms), and 2 for
  the texts in the window (20 ms). They run into each other when the timer finds no
  moment in the program's own code between them.
- **The change.** The reads of the fonts and the FAT let others run
  ([disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)).
  The title buttons are drawn with rectangles, so the two reads of
  code are gone. Screenshots of FM.EXE before and after are identical.
- **What is left** is mostly CreateProcess. The timer is still later than on SE.
- **Cached.** The [bench](#results) with -icount, two runs each: FM.EXE 53.49 and
  54.00 ms (+1.0%), a program's window 12.75 and 12.79 ms (+0.3%), a window 4.02 and 3.90 ms
  (−3.1%), start and exit 5.46 and 5.47 ms. Memory in use 5016 and 5024 KB. Boot varied
  from 2.9 to 4.3 s on both.
- **8 MiB.** One run each: FM.EXE's gap 83 and 43 ms.
- **Compatibility.** On the plain 486 three main and serial boots and `test-kernel32`,
  `test-user32`, `test-gdi32` and `test-w16` passed. The free clusters
  counted during the waits differed from main's by the two that fsck.fat gives for the disks. Not run: a physical drive, SE again.

### Reads and writes inside the system

Windows does more than load DLLs for a program: it reads an INI file, a picture, an icon, a sound or a
COM server, and a write reads the FAT and the directory. Those reads still held everybody up.
[loadgap.sh](testing/win32.md#pauses-while-dlls-load) with `READS=1` does each once from a cold
cache next to a busy peer: QEMU 8.2.2, plain 486, 12 ms per seek, 1.5 MiB/s, main `e86e891` and the
change, three runs each, Windows 98 SE one run on the same virtual drive.
[All samples](bench/internal-reads.json). Longest gap of the peer, median (worst), ms.

| | Main, 20 MiB | Now | SE | Main, 8 MiB | Now |
|---|---:|---:|---:|---:|---:|
| GetPrivateProfileString | 43 (43) | 1 (2) | 8 | 43 (44) | 2 (2) |
| WritePrivateProfileString | 32 (33) | 3 (3) | 8 | 33 (34) | 2 (3) |
| LoadImage of a .BMP | 51 (51) | 2 (2) | 11 | 50 (74) | 2 (2) |
| ExtractIcon | 65 (65) | 16 (17) | 7 | 77 (85) | 37 (37) |
| GetFileVersionInfo | 41 (42) | 14 (14) | 13 | 41 (42) | 14 (15) |
| CoCreateInstance, a server not loaded yet | 68 (68) | 22 (22) | 16 | 67 (70) | 25 (26) |
| PlaySound, the first since the start | 182 (195) | 108 (109) | | 233 (239) | 156 (159) |
| PlaySound, another file | 31 (36) | 3 (3) | | 57 (57) | 4 (4) |
| CopyFile, 2 MiB | 27 (27) | 16 (16) | 13 | 97 (97) | 93 (96) |
| 6 MiB in 64 KiB calls | 71 (74) | 6 (7) | 16 | 75 (255) | 2 (182) |
| 6 MiB in 1 MiB calls | 38 (39) | 7 (8) | 19 | 79 (80) | 88 (90) |
| The same over a file that is there | 32 (32) | 10 (10) | 77 | 18 (19) | 3 (3) |
| DeleteFile of 6 MiB | 90 (93) | 2 (2) | 41 | 0 | 0 |

- **The causes**, from a trace of the disk reads: the system DLLs read those files for themselves, inside
  calls that cannot wait. The first use of a function in a shared DLL read its page, 13 to 34 ms.
  A write read both copies of the FAT, sector by sector, behind the drive's own background write.
- **The change** ([disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)). The DLLs ask for the file
  while they hold nothing. A page fault at the first instruction of a DLL's function that the program has just
  called may wait. A write and a delete look at the FAT and the directory first, and
  the second copy of a FAT sector is no longer read. No wait inside the loader was turned on.
- **Loading DLLs and starting programs** did not change: first loads 1 to 3, a program's start 15, FM.EXE's
  first window 62 (main 63, SE 24).
- **The work takes as long** as before: 6 MiB in 64 KiB calls 1956 and 2007 ms, a copy 2034 and 1984. A picture or an icon
  from a cold cache takes 10 to 30 ms more next to a busy peer, which now runs during it.
- **Cached.** The [bench](#results) with -icount: writing 256 KiB in 4 KiB calls 9.78 and 10.36 ms (+6%, Windows 98 10.68),
  a small file 921 and 936 µs (+1.7%), reading 7.69 and 7.77 ms, the rest within 0.3%. That is the look at the FAT before each write.
  The kernel takes 4 KB more.
- **What was left**, [since done](#the-pauses-left-after-internal-reads). The first sound since the start loads the driver DLLs for the card. With 8 MiB a write of 1 MiB
  in one call and the copy go past the cache, 32 KiB at a time, and one of three runs had a gap of 182 ms, as main had one of 255. The first
  window of FM.EXE. Calls that the system DLLs make for each other do not wait.
- **Files.** The [host test](testing/win32.md#pauses-while-dlls-load) of the FAT code runs 6000 random writes, truncations and deletions and requires that nothing
  changes during the look, that the operation then reads no FAT or directory sector, and that both copies of
  the FAT agree. [diskfault.sh](testing/win32.md#disk-faults) and [flushgap.sh](testing/win32.md#pauses-while-files-are-flushed) passed. Not run: a physical drive.

### The pauses left after internal reads

The same probe on main `a4627b7` and on the change ([#676](https://github.com/Ultrarr/win98rw/pull/676)), three runs each, three machines at a time.
[All samples](bench/remaining-pauses.json). Longest gap of the busy peer, median (worst), ms.

| | Main, 20 MiB | Now | Main, 8 MiB | Now |
|---|---:|---:|---:|---:|
| PlaySound, the first since the start | 103 (105) | 8 (9) | 151 (153) | 17 (17) |
| FM.EXE's first window (SE 24) | 69 (69) | 20 (22) | | |
| A program's start | 17 (17) | 5 (6) | | |
| 6 MiB in 64 KiB calls | 9 (9) | 7 (11) | 268 (278) | 3 (3) |
| 6 MiB in 1 MiB calls | 9 (11) | 9 (22) | 3 (5) | 3 (6) |
| The same over a file that is there | 10 (22) | 11 (12) | 3 (4) | 29 (30) |
| CopyFile, 2 MiB | 19 (21) | 19 (20) | 93 (95) | 100 (132) |

- **The first sound.** WINMM looked for the sound card with one driver DLL after the other, all inside one call. Their files are now
  read while others run, and others run between two cards.
- **The first window.** CreateProcess read the program's headers, and USER32 the outlines of the title's letters. Liberation's Cyrillic
  letters are composites of Latin ones, whose outlines were not asked for ahead. After main was merged (#668 to #674) the pause was back at 51 to
  57 ms in nine runs: USER32 had grown, and one function of the title's painting was now alone on a page that nobody had used. The first
  window with a caption therefore brings in that code itself (`frame_ahead`). Six runs of the merged build: 15 to 19 ms.
- **Big writes with 8 MiB.** It was not the write. The program's `VirtualAlloc` for its data made the swap file and waited until the disk cache had written
  out the memory it had borrowed. Which row shows it depends on which allocation comes at the wrong time: 1 MiB calls in the
  table above, 64 KiB here. Both now happen [in the background](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others).
- **The work takes as long.** 6 MiB in 64 KiB calls: 1941 and 1860 ms, with 8 MiB 7682 and 7497. The first sound takes 11 ms more, with 8 MiB 46,
  next to a busy peer, which now runs during it. The time to make the swap file moved from the first write to the row before it.
- **Cached.** The [bench](#results) with -icount: writing 256 KiB 10.32 and 10.31 ms, reading 7.77 and 7.75, a small file 937.5 and 936.8 µs.
  A program's start and end takes 6.17 ms instead of 5.90 (+4.7%, SE 23.7), FM.EXE 49.8 instead of 48.4 (+2.9%, SE 55.2): that is the look ahead.
- [Explicit flushes](testing/win32.md#pauses-while-files-are-flushed) take as long as before. With [all memory in use](testing/win32.md#writing-files) (`WRITESPD tight`, five runs) the medians
  of the gaps while lines are drawn are 235 and 239 ms. Two runs of the change had 332 and 583, main's worst was 264. The cache has nothing borrowed
  then, so the new waits do not apply. Why these two were longer was not looked for.
- **What is left.**
  - A swap file that grew did so in one piece, at least 8 MiB at a time, also for a heap that grew inside a small `HeapAlloc`.
    Done ([#794](https://github.com/Ultrarr/win98rw/pull/794)): [the others run meanwhile](#a-swap-file-that-grows).
  - With 8 MiB a copy still goes past the cache, 32 KiB at a time. A write over an existing file may read the FAT again after
    the swap file has pushed it out of the cache (29 ms). The cache would have to be larger than this memory allows.
  - When the PC speaker driver ends, the clock may step forward by 0.2 to 0.4 s. Every program sees that as a gap, though none was
    stopped: main has it too. The probe stops the sound and waits 200 ms before it copies.
- [diskfault.sh](testing/win32.md#disk-faults) and [flushgap.sh](testing/win32.md#pauses-while-files-are-flushed) passed with 20 and 8 MiB. Not run: a physical drive.

### First starts: PATH, fonts and CDs

What was left of [H03](plan/win32.md#disk-and-loader-waits). `STARTS=1` [loadgap.sh](testing/win32.md#pauses-while-dlls-load) on main `5b0bfa6` and the
change ([#683](https://github.com/Ultrarr/win98rw/pull/683)), three runs each, and three of Windows 98 SE on the same virtual drives: QEMU 8.2.2, plain 486, 20 MiB,
disk with 12 ms per seek and 1.5 MiB/s, CD with 120 ms and 1200 KiB/s. [All samples](bench/first-starts.json). Median, ms; the longest gap of a busy peer and the time the call took.

| | Gap, main | Gap, now | Gap, SE | Time, main | Time, now | Time, SE |
|---|---:|---:|---:|---:|---:|---:|
| CreateProcess of a program in PATH's last folder | 36 | 4 | 17 | 36 | 39 | 383 |
| First text in Courier New Bold | 182 | 3 | 12 | 190 | 157 | 641 |
| First text in Times New Roman | 177 | 5 | 10 | 188 | 164 | 825 |
| A DLL of 200 KB from the CD | 1013 | 17 | 19 | 1023 | 182 | 343 |
| Another at the same base, relocated | 1137 | 3 | 24 | 1148 | 280 | 507 |
| A program with its own DLL from the CD | 1012 | 5 | 18 | 1404 | 292 | 852 |
| The same again | 1014 | 4 | 23 | 1404 | 14 | 111 |

- **The causes.** The look ahead of CreateProcess left PATH out. Opening a font read its tables one after the other inside GDI32. The
  loader's reads ahead were refused on every drive with an FSD, and its reads of a CD were not cached, so each piece cost a seek.
- **The CD** is faster because a whole command's worth of blocks is read at a time and a second start finds them in the cache.
- **8 MiB**, one run each: the same, except that a DLL of 200 KB is more than three quarters of the 256 KiB cache. The rest is read
  the old way, one pause of 131 ms instead of 1003.
- **The other rows** of the probe, first loads and starts from the disk and [the system's own reads](#reads-and-writes-inside-the-system), did not change beyond their spread.
  Nor did the [bench](#results) with -icount: 486, one run each before #677 to #679 were merged, no row but the boot time and the idle load changed by more than 0.6%. The kernel takes 3 KB more.
- **What is left.** The first text drawn into a monochrome bitmap may read a page of GDI32's code, 31 ms. Whether the disk cache
  has it by chance depends on where the files lie. (Since then: [read ahead](#the-first-text-in-a-monochrome-bitmap).) [Other FSD drives](plan/win32.md#disk-and-loader-waits) are not read ahead.
- **Checks.** test-qemu.sh on the 486 build: main, sound, video and usb pass. In system `system-tests-pentium3-64m` fails GUITEST check
  282 with the same sum as main `5b0bfa6`, the other 20 runs pass. [cdpage.sh](testing/win32.md#programs-on-a-cd) with changed, missing and unreadable discs passes. Not run: a physical drive.

### A CD-ROM drive on the disk's channel

The disk of such a channel was the BIOS's: every read stopped all programs. Now it is [the kernel's](cleanroom/disk.md#a-cd-rom-drive-on-the-disks-channel).
27 December, `CDAT=1 scripts/loadgap.sh`, plain 486, 20 MiB, disk with 12 ms per seek and 1.5 MiB/s, one run each. Longest gap of the busy peer, ms.

| | Before | Now | Now, the CD on the other channel |
|---|---:|---:|---:|
| The program's own DLL | 296 | 1 | 1 |
| Another at the same base, relocated | 239 | 2 | 2 |
| DSOUND.DLL | 107 | 2 | 1 |
| COMDLG32.DLL and its imports | 89 | 1 | 1 |
| A small program with its own DLL | 286 | 4 | 4 |
| FM.EXE until idle | 189 | 45 | 42 |
| 100 loads of a cached DLL | 253 | 20 | 19 |
| FM.EXE until idle, time | 1425 | 607 | |

[CDSHARE](testing/win32.md#a-disk-and-a-cd-rom-drive-on-one-channel) reads the CD at random places, copies it to the disk and writes and compares
other files at once for 12 s. A thread above all others sleeps 5 ms at a time: its longest sleep, QEMU 486, 20 MiB, CD with 60 ms per seek and 2400 KiB/s:

| | win98rw | Windows 98 SE |
|---|---:|---:|
| CD on the disk's channel | 37 ms, none over 50 | 274 ms, 28 over 50 |
| CD on the other channel | 36 ms, none over 50 | 303 ms, 48 over 50 |
| One read of the CD takes 20 s, CD on the disk's channel | 41 ms, none over 50 (10.2 s before a silent drive was asked again in the background) | 424 ms, 40 over 50 |

After the silent read a program on SE got wrong bytes from the CD without an error; here it gets the right ones. The last SE number is from a CDSHARE that goes on after that.

QEMU runs at the host's speed, so only the pauses compare, not the amounts of data. In 86Box the longest was 7 ms on a
Pentium MMX with DMA, 5 with the CD as master, and 26 on a 486 with programmed I/O and CHS.

### Code that a window's title needs

The first window of FM.EXE was slow again on main `c7fa246`, 25 December. `scripts/loadgap.sh`, plain 486, disk with 12 ms per seek and
1.5 MiB/s, up to four machines at a time. With 20 MiB three runs each, with 8 MiB one. [All samples](bench/frame-code.json). Longest gap of the busy peer, median (worst), ms.

| | Main, 20 MiB | Now | Main, 8 MiB | Now |
|---|---:|---:|---:|---:|
| FM.EXE's first window (SE 24, [measured before](#the-pauses-left-after-internal-reads)) | 84 (86) | 14 (14) | 80 | 13 |
| FM.EXE ended by another program, its window goes | 98 (99) | 5 (7) | 96 | 2 |
| Start to idle, time | 563 (575) | 436 (450) | 477 | 346 |

- **The cause.** A trace of the disk reads that nobody could run during, with the stack of each: three pages of USER32's code, 34 ms each, for the width
  of the title font's letters, the rectangles of the frame and the signs of the title buttons. Two of them came one right after the other. The desktop has
  no title, so nobody had used them. `frame_ahead` knew only some of these functions, by their place and a fixed number of pages, and
  USER32 had grown since. The end was the same: two pages of USER32 and one of GDI32 for what a destroyed window goes through.
- **The change.** The linker now keeps these functions together, wherever the rest of the code moves (`FRAME_CODE` in `w32/lib/mini.h`, about 5 KB in USER32
  and 1.5 KB in GDI32), and `frame_ahead` reads from the first to the last. What every destroyed window calls lies with the code for the end of a process
  (`PROCESS_END`). The same trace now shows no such read from the start of FM.EXE to its end.
- **With [#794](https://github.com/Ultrarr/win98rw/pull/794)** (main `bc9862d`): 12 (13) and 5 (5) ms, with 8 MiB 12 and 7.
- **Unchanged:** the probe's other rows with `READS=1` and `STARTS=1`, one run each. The [bench](#results) with -icount on the 486: FM.EXE 52.0 and 50.9 ms, a program's
  window 11.91 and 11.90, a window 3.41 and 3.41, memory in use 5540 and 5552 KB. PostMessage took 64.6 µs in place of 47.7 in one run and 47.6 in the three others.
- Not run: a physical drive, SE again.

#### The first text in a monochrome bitmap

The first text that a program drew into a bitmap of one bit per pixel stopped the others for 84 to 89 ms, in the same build. Three reads of
GDI32's code: the background, the glyphs pixel by pixel, one pixel. The desktop draws no such text. The probe with `STARTS=1`, the same machine and disk,
[#797](https://github.com/Ultrarr/win98rw/pull/797) and the change after it, three runs each with 20 MiB and one with 8. Median (worst), ms.

| | Before, 20 MiB | Now | Before, 8 MiB | Now |
|---|---:|---:|---:|---:|
| Longest gap of the busy peer | 88 (89) | 5 (5) | 86 | 3 |
| Time of the call | 114 (124) | 19 (19) | 169 | 76 |

- **The change.** The linker keeps this code together too (`PIXEL_TEXT` in `w32/gdi32/draw.c`), and the first text of all brings it in, since a character
  that is cut off on the screen needs it as well.
- **Found by the trace on the way.** With GDI32's code in new places FM.EXE's first window had 42 ms again and its end 38. The function that asks for pages ahead lay alone on a cold
  page, and so did three functions for regions. The first is now compiled into its callers, the others are `FRAME_CODE`. Three runs: 13 (14) and 4 (5) ms.
- **Unchanged:** the other rows, and the [bench](#results) with -icount in three runs of each.

### A swap file that grows

[swapgap.sh](testing/win32.md#pauses-while-the-swap-file-grows) on main `4cc9859`, the change ([#794](https://github.com/Ultrarr/win98rw/pull/794)) and Windows 98 SE: QEMU 8.2.2, plain 486,
20 MiB, disk with 12 ms per seek and 1.5 MiB/s, one run each, up to three machines at a time. [All samples](bench/swap-grow.json).
A program that has half of the memory filled commits more and more, and uses the first page of each block. Longest gap of a busy peer
for each 8 MiB once the file has to grow, ms.

| | Main | Now | Now, file on a FAT32 volume of 2000 MiB | Windows 98 SE |
|---|---:|---:|---:|---:|
| `VirtualAlloc`, 8 MiB | 43–56 | 2–3 | 2–3 | 17–33 |
| `HeapAlloc`, 16 KiB at a time | 44–48 | 5–6 | 4–6 | 25–26 |
| `CreateDIBSection`, 4 MiB each | 41–43 | 2 | 1 | 17–18 |
| `CreateFileMapping` and a view, 4 MiB each | 3053–3113 | 2–17, the first of another run 122 | 3–119 | 18–31 |

The row of the heap has its first two steps, that of the DIB sections all but the first: the other two are below.

- **What held the others.** The clusters for 8 MiB, the write of everything changed that has to come before they are used, and the look
  for the new runs, all inside one call. Now the file grows by 4 MiB at a time, and the disk takes the changes [in the background](SWAP.md#growing).
  The whole takes as long as before, 54 to 70 ms for 8 MiB, SE 150 to 251.
- **Views.** `CreateFileMapping` cleared all of its memory, which pushed as much into the swap file: 6 s for 8 MiB. The kernel
  clears a page at its first touch anyway, so that is gone: 54 to 185 ms, SE 294 to 470. The first view may still wait up to 122 ms
  for system pages that are out.
- **Two threads that bring in swapped pages** hardly got on. The kernel holds two background reads, but always gave up the same one
  for the next, also when the thread that waited for it had not run yet. It then read again and took the other's. `SWAPGAP race`
  did not end within three minutes; now it takes half a minute, as with `DISKWAIT=OFF`.
- **Not from the file.** The first DIB section after the memory was filled brings GDI32's pages back in: 339 ms, main 361. The third step
  of the heap walks blocks that are out: 96, main 93. With 8 MiB that step has gaps of 8 s, main too, since its 37 s are
  spent inside KERNEL32.
- **8 MiB**: `VirtualAlloc` 3 to 4 ms (main 43 to 64), once 90 while pages went out, DIB sections 2 to 3 (43 to 57), views 2 to 108 (2900 to 4500). In
  this little memory the programs that now run during the growth first bring back their own pages, and one that does so inside a system DLL
  holds the rest: right after the heap's steps a DIB section had gaps of up to 400 ms that way. The probe therefore waits 5 s there.
- **What is left.** Memory that a DOS window's DPMI program asks for (0501h), and what a system DLL commits
  for itself outside the calls above, still grow the file in one piece.
- **Checks.** test-qemu.sh main and video on the 486 build,
  [diskfault.sh](testing/win32.md#disk-faults), [flushgap.sh](testing/win32.md#pauses-while-files-are-flushed) and loadgap.sh pass. FM.EXE's first window stops
  others for 88 to 101 ms here and on main `61be510`, 50 to 57 on `4cc9859`: that came with other changes. Not run: a physical drive.

### Programs on a CD

[CDPAGE](testing/win32.md#programs-on-a-cd), a program of 8 MiB, started from the
CD-ROM drive: main `3e7d24c`, the change and Windows 98 SE, one run each, QEMU 8.2.2,
plain 486, 20 MiB. The slow drive takes 120 ms per seek and gives 1200 KiB/s
(`SEEK=120 KIBPS=1200 scripts/cdpage.sh T`).

| | Main | Now | Windows 98 SE |
|---|---:|---:|---:|
| Slow drive: start, ms | 40003 | 761 | 146 |
| then every tenth page, ms | 1 | 18191 | 20876 |
| then all pages, ms | 13 | 9429 | 16149 |
| Host's speed: start, ms | 507 | 14 | 19 |
| then every tenth page, ms | | 203 | 602 |
| Memory after the start, KiB less free | 8396 | 204 | 80 |
| after every tenth page | 8396 | 1112 | 1656 |

- Every tenth page is the worst order for a drive: a seek for almost each of them. All
  together still take less time than main's start.
- The change's start is longer than SE's because it reads the small
  sections, the headers and the import tables at once.
- SE had 1.8 MiB free at the start, win98rw 15.0, so its memory column shows
  what it found free, not all that the program took.

### H03b failure and retry controls

[LOADFAIL](bench/h03b-controls.json) ran on Windows 98 SE and win98rw
H02a on QEMU 486 with 20 MiB. A second win98rw boot delayed each process
callback by 20 ms. The same five binaries tested all three cases. All
returned zero and both win98rw partitions passed the read-only FAT check.

Two missing dependency attempts returned 1157. After making the
provider available the same DLL loaded and called its import. Six
refused process attaches returned 1114, with no visible module and no
detach of a refused image. Each retry, second reference, last release
and fresh reload passed. The child left its last load to process
exit. The parent observed one attach and one detach for that load.
The private and shared child exits were 41 and 42. The next parent
counts were 2 and 3 respectively. All 26 delayed callbacks returned
from Sleep. The three sets of observations matched after removing
the delay counters and separating the children's logs.

### H03b wait before rollback

[Six further plain 486 boots](bench/h03b-wait.json) used the same
five LOADFAIL inputs with a diagnostic KERNEL32 on H02a. Three boots
used the ordinary callbacks and three used the 20 ms delay. A helper
thread completed its thread attach before the owner entered the loader.
After the actual missing provider error was translated from 2 to 1157
and before undoing the pending load, the owner signalled the helper
and waited for its reply. The helper observed the owner blocked and
the loader lock held at depth one. It acknowledged without calling
the loader. It could exit only after the owner released the lock.

Both attempts in each boot reached the wait, received the reply and
rolled back with 1157 and no visible module. All 47 LOADFAIL lines per
boot matched the corresponding earlier control in order. All six
partitions passed read-only fsck.fat. These 12 deliberate waits
exercise rollback and retry. They do not establish a speed gain,
safe concurrent list changes or cleanup on owner termination.
Keep W32TEST and the Win16 refusal checks separate.

### H03b loader ownership and callbacks

[Two plain 486 controls and six observer boots](bench/h03b-owner.json)
used the default H02b build and a private diagnostic KERNEL32. Each
boot used 20 MiB and the original five LOADFAIL inputs. In each of
12 missing-import attempts, an internal name lookup already found
the pending private module at 0x67000000, with one reference and no
provider or completed attach. The owner was blocked with the loader
lock at depth one. The helper never called the pending DLL. After
rollback both list heads matched their saved values and neither name
nor base resolved. The owner restored static_load and released the
lock. Successful retry, reuse and a fresh load gave 1, 2 and 1 references.

[Six more boots](bench/h03b-cycle.json) stopped inside the actual
process callbacks, at the DLL's first query of LF_DELAY. A parent
helper acknowledged all 26 stops per boot, including 10 successful
attaches, six refusals, eight final unloads and two child exits. The
exit callbacks ran with loader depth zero, the others with depth one.
Both sets of diagnostics ran three times per callback mode. Each boot
matched the control's 47 lines and passed read-only fsck.fat.

This shows why releasing the lock before rollback needs a separate
check. The existing lookup can find a partially initialized record.
No second loader was admitted, no owner was killed and these waits
give no performance figures. Check the shared-data cases separately below. W16FAIL remains a separate gate.

### H03b W32TEST with forced waits

[One control and three instrumented boots](bench/h03b-shared.json)
ran the full W32TEST /T on separate plain 486 disks with 20 MiB.
All four matched the same 18 selected observations from the main group,
including the launch from the path containing a space. The private
KERNEL32 paused only during the first pass of cases 66–71 and 130–134.

[Return records](bench/h03b-results.json) show the same outcomes at
all 19 steps in each run. Each run had seven successful attaches, three
refusals, two missing imports, six last unloads and a child process
exit. All 19 stops received a reply. The observer checked references,
image counts, private and shared counters and visibility after eight
FreeLibrary calls. The last reload started with a fresh counter.
The helper exited and all four read-only FAT checks passed.

Attach waits occurred inside DllMain. The detach branches make no
suitable API call, so the stops there came just before DllMain.
The missing-import waits preceded rollback. This is a correctness
check for these fixtures. Forced owner exit, competing loads and the
full Win16 suite remain open. The added waits distort elapsed time.

### H03b normal owner exit

[Four plain 486 boots](bench/h03b-normal-exit.json) used 20 MiB and
the same [LDOWNER and LDGATE](testing/win32.md#normal-exit-of-the-loading-thread)
on Windows 98 SE, I09, the shared capacity check and the direct
write fix. A separate SE overlay held the two programs and an
observer. Verify the installed bytes before boot. An earlier overlay
attempt changed CRLF bytes in the test executables and timed out
before the observer started. Exclude it from the comparison.

The owner entered process attach in a worker thread. The main
thread verified the worker was still active, then signalled it to
finish. The worker returned from LoadLibraryA before leaving the
thread function. All four systems gave the same two results.

| Process attach | Thread exit | Load error | Module visible after exit | Thread detaches observed |
|---|---:|---:|---|---:|
| Accepted | 41 | 0 | Yes | 1 |
| Refused | 41 | 1114 | No | No live module |

The successful reference survived worker exit until the main
thread released it. Each case ended with a successful fresh load,
zero initial detach count and no name left after the final unload.
All four processes exited with zero. The three win98rw logs matched
their on-disk files and all three FAT checks passed. This is a
cooperative exit after completion. The probe adds no production wait.

### H03b forced owner exit

[Four separate boots](bench/h03b-forced-owner.json) compared Windows
98 SE on a private snapshot with I09, dwrite and retry8 on plain
QEMU 486 with 20 MiB. A test thread entered LDGATE process attach
and signalled entry. The main thread verified the thread was live,
terminated it, observed exit code 55 and woke a second worker
created before the load. A first launch on SE supplied an invalid
icount option through the run name. QEMU rejected it before boot.
The recorded runs used no icount.

All four observers found the name and obtained the same module
handle on LoadLibraryA. The test DLL reported zero thread detaches.
After FreeLibrary released the new reference the name was still
visible. All four programs exited with zero. All three win98rw
disk logs matched the traces and all three FAT checks passed.

The repeated handle alone does not establish that process attach
finished or that the interrupted loader call released its resources.

### H03b process attach after forced exit

[A second probe](bench/h03b-attach-retry.json) used separate events for
entering DLL_PROCESS_ATTACH and reaching its successful return branch.
SE, I09, growth9 and the final WriteFile default agreed on plain QEMU
486 with 20 MiB. Terminating the owner with exit code 55 after entry
left the success event clear. After resetting the events, the observer
found the name, obtained the same handle and saw neither event.
Freeing that reference still left the name visible. No probe called
an export of this partially initialized module.

A new child started with the name absent. Its load signalled both
events and the name disappeared after release. Both children exited
with zero on all four systems. All three win98rw FAT checks passed.
A handle in the original process therefore cannot prove successful
initialization. Matching this observation does not establish that
all allocations in the original process were reclaimed.

### H03b competing loads before open

[Five single boots](bench/h03b-preopen.json) used the same
[LOADRACE probe](testing/win32.md#competing-loads-before-opening-a-dll)
on plain QEMU 486 with 20 MiB. The Windows 98 SE snapshot, I09,
the new WriteFile default and a traced build stopped the requesting
thread outside LoadLibraryA. Only the final diagnostic run stopped
inside the call, before opening the file. The second thread loaded
WAITDLL and a separate process loaded and released LOADPEER while
the first thread waited.

All five runs agreed in both cases. When the second thread kept its
reference, the diagnostic lookup found one attached reference. The
first thread acquired the same handle and both releases were needed.
When the second thread unloaded first, the lookup found no mapping.
Both cases resolved all five imports, unloaded and reloaded cleanly.
The two traces returned reference counts 1, 2, 1, 1, 1, 1. The four
win98rw disks passed read-only FAT checks.

The hook used a fixed path and held no open file or pending module
across the wait. This covers rechecking the name before opening.
It gives no timing result, no test of caller string lifetime and no
reason to switch inside a read or interrupt process attach. The
production loader is unchanged.

### G10b synchronous stack samples

Three [plain 486 boots](bench/g10b-stack.json) recorded seven stack
positions in each of two DIOCTEST code 11 calls. Each call used
912 bytes below boot_stack_top at entry, 928 at the wait, 1340 at
event entry and 1372 when signalling. The signal, wait and driver
returned with their respective ESP values restored. The parameter
block, returned byte count and client frame kept the same addresses.
Both the first service link and the second invocation passed the
existing event and DIOCTEST checks on every boot.

The largest sample is a lower bound on one synchronous path. It
misses deeper frames between samples, including IRQ entry. Do not
size a suspendable stack from it. The instrumented VxD was confined to
these disks. The ordinary VxD still matches the main image byte for byte.

### G10b synchronous stack round trip

[Three isolated boots](bench/g10b-roundtrip.json) used the same
KERNEL32 as the WriteFile default, plain 486 and 20 MiB. The
[diagnostic build](../tools/bench/vxdstack/README.md) ran only the
two synchronous DIOCTEST code 1 calls on a separate 32 KiB allocation.
The client frame and saved return state stayed on the original stack.
Sentinels, VM, thread, address space, frame counts and ESP matched on
return. The changed region measured 360 bytes in both calls. This
fill-pattern measurement excludes unchanged bytes and is no upper bound.

| Boot | First call | Short buffer | Code 11 maximum sample |
|---|---|---|---:|
| Original stack | DIOCTEST passed | DIOCTEST passed | 1372 bytes |
| Separate stack | 6 bytes, success | 0 bytes, error 122 | 1420 bytes |
| Refusal followed by retry | 6 bytes, success | 0 bytes, error 122 | 1420 bytes |

An injected failure before the first dispatch returned error 8 and
zero bytes without entering the driver or touching the output. All
three boots passed DIOCTEST and read-only FAT checks. The positive
disk was checked separately after a low-space pause. The 48-byte
increase on the original code 11 path includes instrumentation.
Code 11 still used the boot stack. No call suspended on the new stack.
These three boots used no interrupts on the new stack and no nested
calls there. Production dispatch is unchanged.

### G10b private stack event waits

The [follow-up runs](bench/g10b-isolated.json) used the same plain 486,
20 MiB and KERNEL32. Each of the eight functional modes ran on a fresh
disk without instruction counting. The first seven exercised code 1
on the new stack. Only the eighth moved code 11 there. See the
[build and replay instructions](../tools/bench/vxdstack/README.md).

| Mode | Result |
|---|---|
| positive | Both return paths passed. The fill pattern changed to a depth of 360 bytes. |
| refusal | Forced error 8 with zero bytes and untouched output, then two real calls. |
| pressure | Holding 528 pages left a longest run of seven. The real eight-page allocation failed before dispatch. Free page counts and the longest run recovered before return. The retry and short-buffer call passed. |
| irq | IRQ 0 arrived on the new stack before driver entry. Its 68-byte frame and return address matched. Observed depth was 800 bytes. |
| nested | A VMM service re-entered the same driver on another eight pages. Both stacks were live at once. Observed depths were 2360 and 572 bytes, including diagnostic locals. |
| stress | Fragmentation and retry, then IRQ 0 and the nested call during the same outer request. |
| warm | Repeated stress with two live x87 values and downward rounding across refusal, success and error 122. |
| wait | Two time-outs signalled two code 11 waits. The driver returned four bytes on each call, with cumulative signal counts 1 and 2. |

The wait test reused the same 32 KiB region after release. Both calls
sampled ESP at 352 bytes below the usable top on entry, 368 at the
wait, 780 on callback entry and 812 when signalling. The fill pattern
showed changes down to 1040 and 904 bytes. The seven ESP observations
per call agreed with the kernel's stack bounds. The client frame
remained on the boot stack. The parameter block and byte count stayed
on the private stack. The driver, wait and signal each restored ESP.
Both page counters recovered within each request. The wait disk passed
a separate read-only FAT check after a low-space pause on the host.

These are observations for two serial waits. The existing event loop
still runs until the token arrives. No peer runs in the meantime.
The nested test uses a stateless operation and includes a 1024-byte
snapshot buffer. Neither test bounds the stack needed for other drivers.
The [peer test](#g10b-peer-signal-and-return) below reserves the original
boot stack for one caller while another thread enters the kernel.

### G10b allocation and switch cost

Two more [boots](bench/g10b-isolated.json) used the same timing EXE and
untraced driver with `-icount shift=5,sleep=off`. Each ran three warm-up
calls and nine rounds of three 128-call blocks, rotating the order.
The guest checked all 3459 outputs per boot. The diagnostic kernel
also checked the stack location and page counts on each call. The
table gives median virtual microseconds per call from the PIT counter.
Differences are medians of the nine paired differences.

| Kernel | A direct | B with allocation and release | C with allocation and switch | B−A | C−B | C−A |
|---|---:|---:|---:|---:|---:|---:|
| Ordinary, all slots direct | 42.383 | 42.383 | 42.376 | 0 | 0 | 0 |
| Diagnostic | 52.237 | 89.231 | 89.932 | 36.994 | 0.701 | 37.695 |

In all nine rounds the eight-page allocation and release cost more
than the stack switch. A direct diagnostic call already includes
extra validation. Compare slots within that kernel. The measurement
excludes filling, scanning and clearing the stack, scheduling a peer
and blocking. It uses one memory layout per kernel. QEMU instruction
counting cannot predict physical 486 cycles. The
[stack policy](#g10b-stack-policy) compares reuse with allocation per
call.

All ten boots passed DIOCTEST, client exit and read-only FAT checks.

### G10b peer signal and return

The [WAITVXD results](bench/g10b-peer.json) use plain QEMU 486, 20 MiB,
no instruction counting, the same KERNEL32 and the original WAITVXD.VXD.
The [opt-in build](../tools/bench/vxdstack/README.md#run-a-win32-peer-while-waitvxd-waits)
changes the kernel only on disposable disks. The normal build still
uses the polling wait. All runs first passed the event-only case with
one signal from the timer and one return.

| Thread case | Boots | Order | Source | Signals / returns per boot |
|---|---:|---|---|---|
| Ordinary kernel, VXDWAIT | 1 | WGTRP | fallback timer | 1 / 1 |
| Diagnostic kernel, same VXDWAIT | 3 | WGPR | peer | 1 / 1 |
| Same diagnostic kernel, live x87 and thread-local state | 3 | WGPR | peer | 1 / 1 |

W starts the wait. G opens a Win32 event after a requested 50 ms.
On the ordinary kernel T wins at the 500 ms fallback, the call returns
(R) and only then can the peer enter the driver (P). On the diagnostic
kernel the peer actually ran in ring 3, consumed the event and issued
its own DeviceIoControl. The peer posted one token with
`Signal_Semaphore_No_Switch`. The kernel waited for the peer's complete
dispatch before restoring the owner. The original Wait_Semaphore
consumed that token and returned through the original VxD frames.
The order matches the [SE observations](#stage-0-follow-up). The timer
settings are requested delays. This test measures execution order only.

The diagnostic used two temporary 32 KiB allocations. One held the
driver's waiting call. The other received kernel entries from the peer
via TSS.ESP0. The original trap and return chain stayed on the boot
stack, reserved for the owner until resumption. Both stacks passed the
boundary checks. Both free frame counts recovered after each request.
The stock peer re-entered the kernel once per run. The live-context
peer did so ten times per run. In all six runs the observed fill-pattern
depths were 1028 bytes on the driver's stack and 1300 on the peer's
entry stack. These include diagnostics and do not bound other paths.
The guest joined the peer and unloaded the driver. All seven boots
passed the client exit and read-only FAT checks.

A separate DIOCTEST boot with the same diagnostic kernel kept the
standard client and traced code 11 driver from the original control
disk. Both time-outs returned through the boot stack with the original
client frame. Each maximum sample was 1388 bytes below the stack top.
The peer path stayed inactive.

The first live-context test exposed an incorrect diagnostic assumption.
A timer interrupt pending after the peer's first x87 use can enter the
V86 BIOS. The V86 frame has four extra segment dwords. Check the
frame against the entry mode even if DPMI changes the return mode in
place. Require the final peer IOCTL to return through its protected
frame. The final runs preserved both threads' x87 values and distinct
rounding modes, FS selectors, TEB addresses and TLS values.

Only one same-process waiter is supported here. The guest has no output
buffer pending during the handoff. General use still needs per-call
storage independent of the boot stack, atomic waiter queues, priority
and cancellation rules, pinning and unload protection. No production
VxD path is enabled by this experiment.

### G10b caller state and page faults

[VOTEST and OWNRVXD](../tools/bench/vxdstack/README.md#check-the-callers-state-and-page-faults)
compare what a driver holds before and after Wait_Semaphore. They check
EBX, ESI, EDI, EBP, ESP and the pushed words, DF, six selectors, CR3, the
current VM and thread handles, DIOCParams and the input buffer. The
client checks the reply, its own x87 registers with a private rounding
mode, FS, TEB, TLS, thread ID and DF. In round 1 two processes hold
two waits each on separate drivers. Their buffers have the same linear
addresses, so a call resumed in the wrong process returns wrong data.

Six boots of the queue lab passed all five rounds, three at 8 MiB and three at
20 MiB. Three SE boots passed round 1 with the same order of entries,
posts and returns, `aW1aG1aW2aG2bW1bG1bW2bG2aPaR1bPbR1bPbR2aPaR2`.
[Hashes and page counts](bench/g10b-owner.json) list every boot.

- CR3 was the same for both processes on SE and on win98rw. It cannot
  identify the owner. The current thread and the buffer contents can.
- Both systems call the driver's handler with DIOCParams and buffers that
  stay valid across the wait, provided the caller keeps the buffers.
- The driver waits with interrupts disabled and flags 5. SE returned from
  the wait with IF set, win98rw with IF clear. A driver that needs IF
  clear after the wait must disable interrupts itself.

The other rounds release a page that belongs to a call.

| Fault | win98rw lab | Windows 98 SE |
|---|---|---|
| In a VMM service before any wait, other calls parked or not | C0000005 in the caller | Not run |
| In a VMM service after the wait | C0000005 in the caller | Not run |
| In the driver itself, writing the reply after the wait | C0000005 in the caller | Blue screen, exception 0E in OWNRVXD |
| Either of the last two in a process being terminated | Call ends, exit code 77 kept | Not run |

After a fault the lab releases the stack of that call only. The other
parked calls and unused posts remained and finished in order. Each
boot had eight faults. Six raised an exception in the calling thread
with the released page as its address and two belonged to
the terminated process. Every page came back and every driver
unloaded. Both round 0 faults gave the same exceptions on the ordinary
kernel. Recovery applies to
addresses below the kernel. For a fault in the driver's own code the
address must also lie in the call's input or output buffer. Any other
fault in a VxD still panics. The driver does not get a chance to undo
what it did before the fault, as with a fault on the boot stack.

The deepest call used 1180 bytes of its 3776. The earlier probes passed
again on this kernel, at most 1040 bytes deep. IOSTEST, IFSTEST, the CD
reads and DIOCTEST passed with the native and the SE disk drivers, at
most 953 bytes deep. VPTEST medians were 43.666 and 38.637 µs against
43.666 and 38.644 µs before the change, so an ordinary call pays nothing for the
recovery. These builds used GCC 13.3. Depth and time differ from the
earlier tables, which used another compiler.

### G10b stack policy

The [policy build](../tools/bench/vxdstack/README.md#measure-the-cost-separately)
prices a stack per call against a stack that is kept. Three boots each
of the policy kernel and the ordinary kernel ran seven rounds of
128-call blocks with rotating order. The table gives the median of the
three boot medians in virtual microseconds per call at
`-icount shift=5`. [Raw ticks](bench/g10b-policy.json) include a repeat
of the [eight-page series](#g10b-allocation-and-switch-cost).

| Slot | Stack | µs per call | Added |
|---|---|---:|---:|
| A | None, direct call | 54.13 | |
| D | One kept page | 55.02 | 0.90 over A |
| E | One kept page, cleared | 88.75 | 33.73 over D |
| B | One page per call | 71.47 | 16.45 over D |
| C | One page per call, cleared | 106.05 | 33.73 over B |
| F | Eight pages per call | 100.24 | 24.66 over B |
| G | Eight pages per call, cleared | 364.04 | 263.83 over F |

On the ordinary kernel all slots take the direct path and the median
differences were zero. The allocator looked at 23 frames from the top of
memory for one page and at 43 for eight. A longer search costs more.

**Policy.** Allocate one page when a call that may wait enters the
driver and free it when the call ends. Keep no spare stack.

- Reuse saves about 16 µs of virtual time per call. Only calls that may
  wait pay it. The lab's shortest gate is 20 ms.
- A kept stack holds 4 KiB for as long as it is kept and serves one
  call at a time. With several live calls the rest still allocate. With
  allocation per call an idle system holds none.
- One page is enough so far. The deepest call used 31% of it. Two
  sentinels report corruption but do not stop an overflow.
- Do not clear the stack. Ring 3 cannot read it, and the page allocator
  zeroes a frame before it reaches a program. The lab fills it only to
  measure depth.
- [SCALEVXD](#g10c-dynamic-queue-on-486) passed again at 8 and 20 MiB
  with 40 live stacks. With four calls parked and no free frame, the next
  call failed with error 8 before entering the driver and the parked calls
  went on.

This leaves G10b closed in the lab. Production builds keep the
synchronous wait. Physical 486 timing was not measured.

### G10a after G10c and G10d

On 23 December 2026 the G10a event probe ran again on the kernel of
#672 with the change of #680 (QEMU 8.2.2, `-cpu 486`, 20 MiB, three fresh boots each):

| Kernel | Order, peer | Order, contexts |
|---|---|---|
| Peer lab (`peer.py`) | WGPR 3/3 | WGPR 3/3 |
| Ordinary build | WGTRP 3/3 | |

W is the wait, G the gate callback, P the peer, R the return and T the
fallback. The lab gives SE's order, the ordinary build the recorded one,
and every run passed `peer_check.py`. The anchors of `queue.py` had
drifted from `kernel/cpu.c` and were updated. QUEUEVXD (orders 123, 231
and 312) and SCALEVXD (40 waiters on 8 and 20 MiB) then passed as in
G10c. RACEVXD was not repeated: it needs the lab KERNEL32 of
`queue_k32.py`, whose anchors are those of #544.

### G10c three waiters on one semaphore

[Results and hashes](bench/g10c-queue.json) for
[the queue experiment](../tools/bench/vxdstack/README.md#compare-semaphore-wake-order-with-windows-98-se-g10c)
at `6dbd28b`. The same VQTEST.EXE and QUEUEVXD.VXD ran on three
snapshots of the local Windows 98 SE installation and three fresh
win98rw disks. Both used QEMU TCG, CPU 486, 20 MiB, IDE and Cirrus
without instruction counting. The SE overlay replaced the previous
StartUp test and its helper. Both guests returned C0000A04 from
GetVersion, so the reference depends on the disk used for the boot.

The controller started callers 1, 2 and 3 in order. The driver armed a
50 ms event for each caller just before Wait_Semaphore. All three
events arrived before the first post. The controller issued one
Signal_Semaphore_No_Switch and waited for the corresponding Win32
thread to exit before posting again. Each exit ID matched the next
return recorded inside the driver. L, N and H denote Win32 lowest,
normal and highest for threads 1, 2 and 3 respectively.

| At entry | At signal | SE returns, 3/3 | win98rw returns, 3/3 | win98rw levels selected |
|---|---|---|---|---|
| NNN | NNN | 123 | 123 | 8, 8, 8 |
| LHN | LHN | 231 | 231 | 10, 8, 6 |
| LHN | NLH | 312 | 312 | 10, 8, 6 |

The last round changed priority while all three calls were outstanding.
Each system completed 27 waits on 27 controller signals without the
four-second fallback. Equal priorities followed arrival order in this
test. This observation does not establish a general SE tie rule.

As a negative control the ordinary win98rw kernel ran the same pair
once. It produced `W1G1TR1W2R2G2W3R3G3`. The fallback released the
first caller before the second could enter. Despite the apparent 123
order, zero controller signals and one timeout failed the first round.
The program exited with code 1. All four win98rw disks passed read-only
FAT checks.

The private kernel keeps each driver's suspended call on a separate
32 KiB nonpageable stack. It saves the protected-mode frame and
continuation, freeing the boot stack for the next trap. A parked thread
cannot be released by the next Win32 event broadcast. At a post the
kernel reads live priorities and uses admission order to break ties.
It switches after the signalling dispatch returns. The selected call
consumes one token on its original stack. The diagnostic checked both
76-byte protected-mode frames at each switch, stack boundaries and
both free frame counts at allocation and release. Peak stack storage
was 24 pages (96 KiB) plus metadata. Each round released all 24 pages.

This first build limited the queue to three calls on one semaphore
in one process. Only the diagnostic QUEUEVXD path used it. The wait hook allows the
entry event to run before parking. This measures ordering, with no
claim about latency or speed on physical hardware. Immediate switching,
competing posts, cancellation, fault recovery and driver lifetime
during a wait remain open.

### G10c dynamic queue on 486

[Five boots and hashes](bench/g10c-dynamic.json) at `23db0db`.
The [dynamic queue](../tools/bench/vxdstack/README.md#check-the-dynamic-queue-and-stack-budget)
stores the next thread index and the address of the private continuation
in the two words otherwise used for CT_WAIT timing. The table can move
when new threads start. The links use indices so they survive the move.
The scheduler appends in constant time and scans the current queue at
each signal for the first caller at the highest live priority. The
three entries retained for the QUEUEVXD trace only record the choices.

The kernel allocates a stack on entry to a suspendable test call.
The saved frame and continuation occupy a 192-byte area in that same
allocation. Two 64-byte sentinels leave 3776 bytes for the stack in the
one-page build. No stack is reserved for an idle thread. Memory and
the existing thread limit constrain admissions. Recompiling the ordinary
486 kernel with the updated thread declaration gave the same binary.

| Probe | RAM (MiB) | Pages per call | Waiting together | Peak allocation (KiB) | Max depth by round (bytes) |
|---|---:|---:|---:|---:|---|
| QUEUEVXD | 20 | 8 | 3 | 96 | 1016, 860, 860 |
| QUEUEVXD | 20 | 1 | 3 | 12 | 1016, 860, 860 |
| SCALEVXD | 20 | 8 | 40 | 1280 | 1016, 860 |
| SCALEVXD | 20 | 1 | 40 | 160 | 1016, 860 |
| SCALEVXD | 8 | 1 | 40 | 160 | 1016, 860 |

Both sizes used the same dynamic queue. QUEUEVXD reused the original
three-caller binaries and matched the saved SE orders 123, 231 and 312.
SCALEVXD ran on win98rw only. Its forty callers shared one handle.
The controller changed priorities after admission. Round one made all
priorities equal and returned callers 1 through 40 in order. Round two
returned IDs 3, 6, …, 39, then 2, 5, …, 38, then 1, 4, …, 40.
Each driver return matched the thread that exited on that post.

In round one of each SCALEVXD boot the kernel temporarily took all
unpromised frames with four calls pending. An extra request returned
error 8 with zero bytes before driver entry. Neither the entry count
nor the next caller's gate changed. Both free frame counts recovered.
The next caller and all remaining calls completed. Every round ended
with an empty queue and all stack pages returned. All five boots passed
the client exit and read-only FAT checks.

Peak allocation covers just the private call allocations. The depth
samples come from the fill pattern and include instrumentation.
They cannot establish a safe stack size for arbitrary drivers or nested
interrupts. The one-page setting applies only to the two isolated probes.
The test does not measure switching speed or the maximum queue length.

### G10c posts during a wait and unrelated interrupts

[VRTEST and RACEVXD](../tools/bench/vxdstack/README.md#check-posts-that-race-with-a-wait)
send a post before the wait, in the call that then waits, from an
interrupt that is already pending when the service is entered and from
an event that the service runs. COM1 posts, COM2 interrupts without
touching the caller's semaphore. Each round compares the number of
returns with the number of posts, then waits 120 ms for a return too many.

Three Windows 98 SE boots at 20 MiB gave identical traces. Six boots of
the queue lab, three at 8 MiB and three at 20 MiB, matched them in 17 of
18 rounds. [Traces, hashes and depths](bench/g10c-race.json).

| Case | SE and win98rw lab |
|---|---|
| Post with nobody waiting | Kept for the next call. The one after it blocks. |
| Post from the same call, a pending IRQ, an event or an IRQ just before the service | Releases this call once. Nothing is left for the next. |
| COM2 pending on entry, 16 more in another call, one in ring 3 code | No return. 36 interrupts gave 36 tokens on the other semaphore. |
| 64 calls with one post each | 64 returns. The next call blocks. |
| Three nested waits, outermost posted first | Return innermost first. A blocked caller stays blocked. |

With caller 1 blocked and caller 2 bringing the only post, the moment of
the post decides who returns.

| Post by caller 2 | Equal priority | 2 higher | 2 lower |
|---|---|---|---|
| Before Wait_Semaphore, in the same call | 2 | 2 | 2 |
| IRQ that the service takes | 2 | 2 | 1 |
| Event that the service runs | 2 | 2 | 1 |

So a call that finds a token takes it, whoever is queued. A post during
the service goes to the highest live priority, and the entering caller
wins a tie. The lab follows both rules. It serves pending interrupts and
events first, compares priorities, and then keeps interrupts off from the
last look at the count until another thread's frame is restored. A call
that finds its token there never parks.

Six more rounds exist only in the lab. The kernel raises COM1 itself
after that last look and again once the caller is linked. The
interrupt stays pending until the switch is over, so both callers are
queued by then. The post released exactly one, by priority and then
arrival.

**Difference in round 16.** The deepest of three nested callbacks also
posts to a blocked caller with a higher priority than the controller. On
SE that caller returns just before the controller's outermost wait, in the
lab just after the controller's call. The lab does not switch away from a
call on the boot stack. Token counts and results are the same.

A wait inside an event callback is not parked, since the event
dispatcher below it has not finished. It runs on the stack it is on. The
deepest call held three nested waits and used 1540 of its 3776 bytes.
The lab no longer recovers a page fault in such a callback as the
caller's, because ending the call there would leave event dispatch stuck.
No round exercises that fault.

The ordinary kernel stops in round 1 as expected: the second caller holds
the CPU and the controller can never post. QUEUEVXD, SCALEVXD, BURSTVXD,
LIFEVXD, VXTEST, VCTEST with and without suspension, VDTEST, VOTEST
and DIOCTEST passed again on the same lab kernel. Ordinary kernel sources did not
change. The runs with SE's disk drivers and the call timings were not repeated.

This closes G10c in the lab. One semaphore per device and one CPU were
tested. Interrupts came from emulated UARTs and the timer.

### G10d burst signals and deferred termination

[Results and hashes](bench/g10d-burst.json) at `559c01a`.
[VBTEST and BURSTVXD](../tools/bench/vxdstack/README.md#burst-signals-timer-irq-and-deferred-termination)
ran unchanged on two Windows 98 SE snapshots at 20 MiB and one fresh
win98rw disk at each of 20 and 8 MiB. All used QEMU TCG, CPU 486, IDE,
Cirrus and no instruction counting. Only win98rw used a paired private
kernel and KERNEL32.DLL. The controller admitted threads 1, 2 and 3 in
that order with low, high and normal priority.

| Round | SE boot 1 | SE boot 2 | win98rw 20 MiB | win98rw 8 MiB |
|---|---|---|---|---|
| Three posts in one call | 213 | 231 | 231 | 231 |
| Unrelated timeout, then three posts from a timer | 231 | 231 | 231 | 231 |
| Terminate 2, post twice, check handles, post once | 231 | 231 | 231 | 231 |
| Repeat first round with three new threads | 231 | 231 | 231 | 231 |

Numbers are driver return IDs immediately after Wait_Semaphore.
Multiple No_Switch posts allow several calls to become eligible before
the first one returns. SE showed two permutations. The lab drains
tokens by highest live priority, with FIFO for ties. The first SE
permutation differed from both win98rw boots. Both exactly matched the
second SE boot. All four boots gave three distinct returns on three
posts in every round.

In round two a global timeout posted nothing and scheduled the second
callback. That callback checked zero returns before signalling three
times with interrupts masked. The controller ran a busy loop between
clock samples. On win98rw all three posts occurred during IRQ0. The
kernel counted tokens without switching inside the callback. After
dispatch it checked for a safe protected-mode return to the interrupted
controller, allowing for an intervening V86 BIOS frame. The test
observes the callback sequence on SE without inspecting its kernel.

An initial SE probe expected the remaining two threads to finish on
two signals after TerminateThread. It timed out. The driver had already
returned to callers 2 and 3, leaving 1 blocked. The revised third round
recorded the following sequence on both systems.

1. TerminateThread on waiter 2 succeeded. GetExitCodeThread immediately
   reported 77. A zero-time wait still returned WAIT_TIMEOUT (258).
2. After two posts, 2 and 3 had finished. Thread 1 still waited.
3. The last post released 1. Waiter 2 had returned from the driver and
   never reached the application's success marker after DeviceIoControl.
   Its final exit code was 77. Only IDs 1 and 3 set their markers.

The private DLL keeps the thread handle unsignalled and the thread
slot live until the driver returns. It then completes the forced exit
at the IOCTL boundary. Without a signal the request can stay pending.
All rounds released three stack pages, and both win98rw guests unloaded
the driver. The same kernel and DLL passed QUEUEVXD at 20 MiB and both
40-caller SCALEVXD rounds at 8 MiB. All four win98rw volumes passed
read-only FAT checks.

The probe holds the handles open and uses a single process and
semaphore. It does not cover arbitrary device IRQs, immediate switching
with Signal_Semaphore, process teardown, last close, or unloading a
driver with a pending call. Production dispatch remains unchanged.

### G10d device interrupts and process exit

[Results and hashes](bench/g10d-life.json) at `514c708`.
[VLTEST and LIFEVXD](../tools/bench/vxdstack/README.md#check-semaphore-handoff-uart-interrupts-and-last-close)
use one shared handle, one outstanding wait and an event to tell the
controller that the worker has entered the driver. QEMU TCG ran a 486
with two emulated UARTs on null backends. Only win98rw disabled its
own serial driver. Both systems ran identical copies of each guest
pair. SE used its own system DLLs and a disposable snapshot.

Two Windows 98 SE boots at 20 MiB gave the same seven traces. With
both options off, the private win98rw kernel and KERNEL32 reproduced
all seven in one boot each at 8 and 20 MiB. The comparison checks
the order of guest markers. Wall time in QEMU is not a 486 latency
measurement.

| Round | Input | Windows 98 SE and default lab build |
|---|---|---|
| 1 | Higher priority waiter | `BARXM` |
| 2 | Lower priority waiter | `BAMRX` |
| 3 | COM1 transmit register empty | IRQ4, `HRX` |
| 4 | COM2 transmit register empty | IRQ3, `HRX` |
| 5 | Close last handle with a delayed signal pending | `SLCUKTRXJ` |
| 6 | Child calls ExitProcess with a delayed signal pending | `SETRC`, exit 42, no X |
| 7 | Reopen and signal a higher priority waiter | `BARXM`, close without another U |

**Signal handoff.** B and A bracket Signal_Semaphore (28h) in the
signalling driver. R follows Wait_Semaphore in the waiting driver.
X and M are the worker and controller markers after DeviceIoControl.
For a higher priority worker, the controller finishes 28h but the
worker runs before M. The lab checks live priorities at the post,
then switches on return from the signalling DIOC. The lower priority
worker runs after M. A separate build with `VQ_PREEMPTIBLE=1` and
`VQ_RETRY_UNLOAD=1` at 20 MiB switched inside 28h, giving `BRXAM`.
It saved the signalling driver's live stack and resumed the same
service frame. The difference from SE is observable in rounds 1 and 7.

**Device interrupts.** The VxD requested exclusive VPICD ownership of
one idle, masked UART interrupt at a time. The transmit-empty interrupt
raised H and posted a single No_Switch token. Both ports returned
success on both systems. The win98rw log also shows the hardware
delivery into the loaded driver, a restored mask and release of each
line. The kernel drains the token after the callback and outer call
return. The SE trace does not establish where its scheduler switched
inside the interrupt path.

**Last close.** S follows arming a 400 ms timer. L and K bracket
CloseHandle, C is DIOC_CLOSEHANDLE and U is SYS_DYNAMIC_DEVICE_EXIT.
The driver vetoed U while its waiter and timer were live. The slot
became inaccessible at close. The kernel kept the image and slot
storage through the timer post T and wait return R. The worker then
reached X and joined at J. In the first four rounds the same driver
accepted U and win98rw logged an unload each time.

**Exit and reopen.** E precedes ExitProcess(42) in the child. The
kernel let the outstanding driver call finish before retiring the
worker and releasing the child's handles. Its user code never reached
X. A third SE boot and a separate win98rw boot at 20 MiB ran the same
EXE with an instrumented driver. A marker on dynamic initialization
and an in-image counter gave `I1`, `2`, `3` in rounds 5 through 7.
The child and the original process reused the same image. The lab
retains the last load reference after refusal. The observation on SE
cannot identify its internal reference count.

**Optional retry.** With `VQ_RETRY_UNLOAD=1` alone, the 8 and 20 MiB
boots differed from SE in rounds 5 through 7. After R the kernel
retried U once with no second C, released the image and loaded it
afresh on the next open. The separate 20 MiB counter probe gave
`I1` on every round. This policy avoids retaining this driver but
changes the state observed by later callers.

**Resource checks.** Each seven-round win98rw boot allocated and freed
ten 4 KiB continuation pages in total, at most two live at once.
The largest measured VLTEST depth was 1,012 bytes. BURSTVXD also passed
all four rounds at 20 MiB on the default and retry builds. All nine
win98rw disks passed read-only FAT checks.

The path remains confined to the queue experiment. Child exit assumes
a working delayed completion and uses a five-second watchdog. It does
not cover external TerminateProcess, a permanently missing signal,
concurrent independent handles or arbitrary driver callbacks. The
ordinary kernel and KERNEL32 dispatch paths are unchanged.

### G10d external termination and nested calls

[Traces and hashes](bench/g10d-cross.json) at `34aba43`.
The [paired VXTEST probe](../tools/bench/vxdstack/README.md#check-multiple-open-handles-and-external-process-termination)
ran on QEMU TCG 486. SE used 20 MiB, win98rw used 8 and 20 MiB.
All five boots used the same EXE and VxD. The two win98rw boots
matched the second and third SE boots in all three rounds. The
first SE boot exposed an ordering race in round 2.

| Round | Operation | Observed in both matching SE boots and both win98rw boots |
|---|---|---|
| 1 | Two opens. Close the handle owning the pending call. | The other handle completed a nested wait, then signalled the original call. Both closes reached the driver. Only the last requested unload. |
| 2 | Parent calls TerminateProcess on a child with a blocked worker. | The call succeeded. GetExitCodeProcess reported 77 while a zero-time wait returned 258. After the timer, the driver returned and the child closed the device. A second poll after one second gave 0 and code 77. |
| 3 | Three opens. The worker uses the second. Close the first, issue requests on the third. | The callback and signal completed in the same order as round 1. The last two closes succeeded. Only the third close requested unload. |

An event told the parent that the child had armed its 400 ms timer.
Z marks the instruction sequence just before TerminateProcess. The
parent logs the first poll after the call. In the first SE boot the
timer fired, the VxD returned and the worker reached its application
marker X between Z and the first report. The process still exited
with 77. The trace cannot locate X relative to the exact return from
TerminateProcess. The checker rejects this boot as a strict reference.
The matching boots have T and R after the first report and no X.
These are event order observations, not latency measurements.

In the private DLL the parent publishes the first exit code while the
process handle remains unsignalled. The kernel wakes the child's
controller. Its KERNEL32 wait path completes termination in the child's
address space before releasing buffers, thread slots and device handles.
This assumes the controller enters or resumes that wait path and the
driver has an armed completion. Review publication and wakeup together
before making KERNEL32 preemptible. Arbitrary CPU-bound targets, lost
signals and simultaneous process exits remain open.

In rounds 1 and 3 the event callback re-entered the VMM to obtain the
current VM and signalled an independent semaphore. The nested wait
completed before the signal to the outer worker. The kernel checked
the nested frame, register contents, stack guards and return of the
physical pages. A closed slot remained reserved until its outstanding
call returned. The three rounds allocated and released 4, 1 and 4
pages, respectively. The largest observed depth was 1,012 bytes.
VLTEST at 20 MiB and BURSTVXD at 8 MiB passed on the same kernel
and DLL. All four win98rw volumes passed read-only FAT checks.

#### Real driver coverage

The [driver runs](../tools/bench/vxdstack/README.md#real-drivers-on-a-486)
booted win98rw with native ATAPI or the four SE IOS modules.
The `se` columns in the JSON driver results identify the driver set
on win98rw. The separate VXTEST reference boots above ran Windows
98 SE itself. All driver runs used 20 MiB.

The diagnostic `VQ_TRACE_WAIT=1` build switches to an eight-page stack
on entry to an external IOS calldown and releases it on return. It
also runs synchronous VMM semaphore waits on separate stacks. Neither
hook transfers an arbitrary external driver's thread to the queue.

* With ESDI_506.PDR, VOLTRACK.VXD, CDTSD.VXD and CDVSD.VXD loaded,
  the CD mounted and both DOS and Win32 reads passed. Matching sampled
  calldown addresses to loaded objects confirmed ESDI_506 at depths
  of 864 and 928 bytes and VOLTRACK at 180, 412 and 1,004 bytes.
  These are samples. The log alone does not establish separate stack
  entries for CDTSD or CDVSD.
* IOSTEST, DIOCTEST and the filesystem probes passed with both driver
  sets. The full CDW32 run used the known 486 binary from the fixture.
  The local runtime emitted SSE2 in the formatted output path of the
  rebuilt client. That client passed the separate data read test
  (`CDREAD /T /R`).
* A separate G04 boot mounted a 64 MiB FAT16 disk through SE's VFAT.VXD.
  DOS created the test files, Win32 accessed them and DOS verified the
  result on the same mount. Remount was not tested.

Only TESTVXD and DIOCTEST produced semaphore records in the G01
driver runs. G04 produced none. A real driver parked during external
termination has yet to be demonstrated. All new paths remain confined
to the diagnostic build.

### G10d controlled termination on 486

See the [boot traces, stack counts and hashes](bench/g10d-controlled.json).
The [VCTEST procedure](../tools/bench/vxdstack/README.md#control-the-order-of-posts-and-process-termination)
gives the parent exclusive control over the semaphore. Each child
worker enters EXITVXD and arms a timer that acknowledges entry without
releasing the wait. The parent can put a signal on either side of a
successful TerminateProcess call. This removes the timer ambiguity in
[VXTEST](#g10d-external-termination-and-nested-calls).

Three Windows 98 SE boots at 20 MiB and three win98rw boots at each of
8 and 20 MiB used the same two binaries on QEMU TCG 486. The driver
returned in the same order in all nine boots. The first round's child
close preceded the parent's success log on win98rw and followed it on
SE. In both systems the first worker had already returned to user mode
before the parent requested termination.

| Round | State at request | Worker returns to the EXE | Forced completions in win98rw |
|---|---|---:|---:|
| 1 | One call already complete | 1 | 0 |
| 2 | One waiter | 0 | 1 |
| 3 | Three waiters | 0 | 3 |
| 4 | One of three already complete | 1 | 2 |
| 5 | One waiter and a controller spinning in its EXE | 0 | 1 |

With a wait outstanding, the first poll returned WAIT_TIMEOUT (258)
and exit code 77. The three-worker cases still returned 258 and 77
with exactly one signal withheld. After the last driver return, the
child closed its handle and the parent observed status 0 and code 77.
The parent's final close unloaded the driver. The kernel released all
nine pages allocated across five rounds per boot, with at most three
live at once. The maximum observed depth was 1,024 bytes per stack.

The private kernel selects the child's address space and drains posted
tokens on the controller. A completed worker stays out of the runnable
set until KERNEL32 reaps it. Round 5 exercises a second entry path.
On a safe return to the child EXE, the kernel uses the registered
exception dispatcher on the controller's own stack. The paired DLL
enters termination before calling any application handler. The kernel
checks the flat code and expand-down data selectors used by W32RUN
and reserves room for the dispatcher without using its shared spare
stack. Only round 5 reported `active=1`.

These probes cover a single terminating child with a valid controller
stack and eventual completion of all requests. They leave permanent
loss of a signal, simultaneous process exits, an unavailable controller
and blocking inside an external driver open. Normal builds are unchanged.

#### Late signal after reopening the parent handle

The [long case](../tools/bench/vxdstack/README.md#delay-a-post-past-the-synchronous-wait-timeout)
closes the parent's handle and reopens EXITVXD while the child still
owns a pending request. Both SE boots kept the driver resident. The
parent still observed 258 and 77 after 31,722 and 31,770 guest ms.
One post then completed the request and allowed teardown.

The [first win98rw run](bench/g10d-late.json) at 20 MiB panicked on that post after 31,516 ms.
The resumed service tested the synchronous loop's 30 s timeout before
looking at the newly posted token. A selected continuation now checks
the semaphore again before the timeout test. Synchronous callers keep
the original timeout. At 8 and 20 MiB, the delayed polls returned
258/77 after 31,570 and 31,522 ms respectively. The driver completed
once, the process signalled with 77 and the final close unloaded it.
The durations record a lower bound on the hold, not a speed comparison.

The [regression boots](bench/g10d-controlled-regressions.json) repeated
VXTEST and VLTEST at 20 MiB and VBTEST at 8 MiB before and after the
timeout fix. The first two matched their SE references. VBTEST kept
the known first-round order 231 against 213 on SE. The other three
rounds matched. All six FAT checks passed, as did the six regular and
two late-post VCTEST volumes on the final kernel.

#### Ordinary device call cost

The [two interleaved series](bench/g10d-controlled-perf.json) used
[VPTEST](../tools/bench/vxdstack/README.md#compare-ordinary-deviceiocontrol-calls)
with the same DIOCTEST.VXD. Each of 18 boots made 2,304 checked calls.
QEMU TCG used `-cpu 486 -m 20 -icount shift=5,sleep=off`. Each cell is
the median of three per-boot medians, in simulated microseconds per
call including the result check. This measures ordinary dispatch.
It does not measure a physical 486 or the latency of a parked call.

| Kernel and matching KERNEL32 | Reverse six bytes | Read counters |
|---|---:|---:|
| Original 486 reference | 42.029 | 37.040 |
| Previous G10d queue | 44.406 | 39.476 |
| Controlled termination, probe names checked on every call | 44.727 | 39.796 |
| Controlled termination, probe type cached at open and active exit enabled | 43.280 | 38.356 |
| Late-post fix, three additional boots | 43.286 | 38.356 |

Checking another name on every request raised the two medians by
0.72% and 0.81% over the previous queue. The second build classifies
the DDB once per open and skips inactive return hooks. It improved on
the previous queue by 2.54% and 2.84%. The remaining overhead against
the original reference was 2.98% and 3.55%. The two builds also differ
in handling the busy controller, so the comparison measures the combined
change. Three additional boots on the final kernel reused the same
client, driver and controls. Their medians changed by one tick and
zero ticks per 128 calls. The final results were 2.52% and 2.84%
faster than the previous queue and 2.99% and 3.55% slower than the
original reference. All 21 FAT checks passed.

### G10d overlapping process exits

[VDTEST](../tools/bench/vxdstack/README.md#overlap-two-process-exits)
opens two distinct VxDs built from the same source. Each child blocks
one worker and uses its own semaphore. The lab kernel keeps a separate
queue, return context and stack accounting for each controller. It
routes a parent's post by device and a semaphore signal by handle.
Only the owning address space can resume the parked call. A second
controller for the same device or address space is still unsupported.

[Boot records and hashes](bench/g10d-dual.json) cover two boots per
case on Windows 98 SE at 20 MiB and win98rw at both 8 and 20 MiB.
All used QEMU TCG with a 486 CPU. Both termination requests succeeded.
The process handles still timed out with exit codes 77 and 78. Posting
to child 2 completed its driver return and process exit with 78.
Its driver unloaded while child 1 still timed out with 77. No worker
returned to application code after the requests.

| First signal | SE, 20 MiB | win98rw, 20 MiB | win98rw, 8 MiB |
|---|---|---|---|
| After the second unload | Exit 77 | Exit 77 | Exit 77 |
| Withheld, final poll in ms | 31,749 / 31,707 | 31,997 / 31,944 | 31,719 / 31,706 |

The normal win98rw runs recorded one page allocated and released per
child, 1,024 bytes maximum depth and one waiting peer at the first
close. All four volumes passed read-only FAT checks. In the withheld
case the parent kept polling and the first driver stayed loaded. The
host stopped each snapshot after VD HELD. This bounds the observation.
It gives no evidence of eventual recovery or release for child 1.

The [queue checks](bench/g10d-dual-queues.json) repeated VCTEST at
8 and 20 MiB. The first child close preceded the parent's log on
win98rw. The driver return order matched SE in all five rounds.
A separate 20 MiB run completed after a 31,835 ms delay and a reopen.
At 8 MiB the three priority orders were 123, 231 and 312 as on SE.
The pressure test also returned all 40 workers. The [device and
termination checks](bench/g10d-dual-regressions.json) cover burst
signals, hardware interrupts, nested calls and last close. All six
boots passed FAT checks. VBTEST still returned 231 in the first round
against 213 in the SE trace. The 8 MiB first round used an estimated
864 bytes of stack instead of 1,016. The 20 MiB peak was still 1,016.
Keep the same stack budget.

For [ordinary device calls](bench/g10d-dual-perf.json) the first
build looked for a controller inside the return hook. With no probe
active it still paid for the call. Moving the check to the caller
keeps that path out of the hook. The flag is recomputed when a
controller is registered or removed. The following medians use the
[same 486 instruction counting setup](#ordinary-device-call-cost).

| Build | Reverse six bytes, µs | Read counters, µs |
|---|---:|---:|
| Initial 486 reference | 42.029 | 37.040 |
| Previous late-post build | 43.286 | 38.356 |
| Separate queues, check inside hook | 43.476 | 38.579 |
| Separate queues, check before hook | 42.893 | 37.970 |

The final pair lowered ordinary call times by 0.91% and 1.01% against
the previous build. Overhead against the initial reference was 2.06%
and 2.51%. These are simulated times for VPTEST, with no blocked call.

The [VSB16 runs](bench/g10d-vsb16.json) used a separate diagnostic
build and two controls. WinMM playback and DOS DMA completed. IRQ 5
reached the driver, but the trace recorded no blocking semaphore call
from VSB16. DirectSound check 42 failed on both controls and the
diagnostic build. Keep the short playback issue open separately.

### G10d suspended controllers

The [two probes](../tools/bench/vxdstack/README.md#suspend-the-primary-thread)
use the same client binaries on SE and win98rw. Each has two SE traces
at 20 MiB. The [measurements](bench/g10d-suspend.json) include two
VxD boots and one ordinary handle boot on win98rw at each of 8 and
20 MiB, using QEMU TCG 486. The six win98rw volumes passed read-only
FAT checks.

The previous pair stopped before the termination request. CreateProcess
returned a second process handle in hThread, so SuspendThread failed
with FFFFFFFF. With a real thread handle and the old kernel the request
reached the scheduler and panicked with `VQ child not runnable`.
An ordinary wake handles CT_WAIT. Suspension had replaced that state.

In the lab KERNEL32, asynchronous creation now references the primary
thread itself. A retained handle to a dead thread no longer changes
the first thread ID when its old process slot is reused. At accepted
exit the lab kernel makes only the designated suspended controller
runnable for teardown. It recognises the saved 318h wait frame or
preserves the EXE frame for the child-side exit dispatcher.

| Case | Process code | Primary thread code | Parent action |
|---|---:|---:|---|
| Suspended in Sleep, worker in EXITVXD | 77 | FFFFFFFF | TerminateProcess and one post |
| Suspended in the EXE loop, worker in EXITVXD | 77 | FFFFFFFF | TerminateProcess and one post |
| Ordinary resume, child calls ExitThread | 37 | 37 | Keep hThread after closing hProcess |
| Ordinary resume, next child calls ExitProcess | 58 | FFFFFFFF | Verify the old result is still 37 |

Both systems reported these values. The ordinary probe checks that
the event remains unacknowledged for 200 ms during suspension. Each
resume returned one. For the forced exits, each process handle still
timed out with code 77 before the post. Each driver returned once,
released one stack page and unloaded. Neither worker returned to
application code. Both controllers were suspended at acceptance.
Only the EXE loop used the active exit dispatcher. No parent resume
was needed.

The first ordinary probe timed out in a loop of zero-timeout event
checks. The parent had not yet opened the child's identity event.
The lab now calls k32_pass on every 256th failed direct
WaitForSingleObject poll per thread. This happens after wait_objs
returns. Calls from the shared arena and nonzero timeouts retain
their original path. The original timer exclusion inside shared
code remains in force. The test checks progress and handle lifetime.
It does not measure how often the yield executes.

The [regression runs](bench/g10d-suspend-regressions.json) cover
earlier controlled exits, a late post and two overlapping processes.
Compare the driver return order separately from the first child close
relative to the parent's TerminateProcess log. The late post completed
after 31,520 ms. The separate snapshot with no first post was stopped
after the parent observed 31,509 ms of waiting. Five normal volumes
passed FAT checks and the snapshot backing image was unchanged.

The [VPTEST runs](bench/g10d-suspend-perf.json) used the same fixed
instruction-counting setup as the [ordinary call comparison](#ordinary-device-call-cost).
Each pair ran three times. Values are simulated microseconds per call
including the result check.

| Pair | Reverse six bytes | Read counters |
|---|---:|---:|
| Initial 486 reference | 42.029 | 37.040 |
| Previous dual queue | 42.893 | 37.970 |
| Suspended exit, first KERNEL32 | 42.893 | 37.970 |
| Suspended exit, final KERNEL32 | 42.900 | 37.970 |

The first median moved by one tick per 128 calls, within the previous
range. The second stayed unchanged. Overhead against the initial 486
reference was 2.07% and 2.51%. VPTEST does not time process exit or
polling. The ordinary kernel and DLL build rules remain unchanged.

### G10d disk waits, shared owners and missing completions

[VTTEST and TAILVXD](../tools/bench/vxdstack/README.md#end-processes-that-wait-for-the-disk-or-share-a-driver)
end processes in the states the earlier probes left out. One driver now
serves several processes with calls in it. [Traces, hashes and
depths](bench/g10d-tail.json).

Two Windows 98 SE boots at 20 MiB gave identical traces for rounds 1–10.
Four boots of the queue lab, three at 8 MiB and one at 20 MiB, matched
them event for event. Rounds 11 and 12 ran in two more SE boots (round
11 only) and one lab boot at each memory size.

| Round | State when the process ends | SE and win98rw lab |
|---|---|---|
| 1, 2 | The controller waits for the disk in ReadFile or in a page of a mapped file | Exit code visible, handle not signalled. One post completes it. |
| 3 | Another thread waits for the disk, then a new thread starts | The reader stops. The new thread is not disturbed by the end of the old request. |
| 4 | Two processes in one driver, a semaphore each | Each post ends its own process. |
| 5, 6 | Two processes on one semaphore | First come at equal priority. A higher priority in the live process goes first. |
| 7 | A callback is armed, the parent closes and reopens the driver | No unload, no second init. The callback completes the call. |
| 8 | The child calls ExitProcess itself | Same as from outside, code 42. The handle stays unsignalled for 6.5 s until the post. |
| 9 | The process that started the waiting one exits | Another process posts and the call completes. |
| 10 | No call left, only a callback is armed at the last close | The driver refuses the unload. The next open finds the token and does not wait. |
| 11 | The post never comes | Still unsignalled with its code after 31.5 s. The other process in the same driver completes. |

The host slows the disk to 128 KiB/s in rounds 1–3 so that the request
is still out when the process ends. The lab kernel confirmed a
controller in CT_IOWAIT in rounds 1 and 2 of every boot. In round 3 it
reports whether the stopped reader was waiting for the disk and whether
the new thread took its slot under the same request. Both were seen at
20 MiB and in one of three boots at 8 MiB. In the other two, paging had
just ended the wait.

**Disk waits.** The disk request writes into the kernel's own buffer,
not into the thread's. It runs to its end after the thread is gone, and
its end only wakes slots that wait for the disk. A controller stopped
in such a wait first finishes the file call and then exits, without
returning to the application.

**A post that never comes.** SE does not recover. ExitWindowsEx brought up
"This program is not responding". Without input SE had not restarted when
the boot was stopped at 240 s. In the other boot End Task closed the
parent's handle, but the driver neither returned nor unloaded, and SE
had not restarted by 280 s. The lab does what is safe without a restart.
The process stays as it is for as long as the Win32 session lives. When
the session ends, the kernel drops the calls without running them again
and frees their stack page. The driver stays resident with its
semaphores, because it still counts the call and a timer may post. Round
12 opened it from a second session and used it normally.

**A defect found at 8 MiB.** Once the swap file backs part of the
promised memory, the count of unpromised frames stops at zero. The lab's
check after a stack was freed then failed, and `stack_alloc` would
refuse a stack while physical frames are free. TAILVXD calls take the
frame directly and the check allows for the limit. The other probes'
allocation is unchanged. A production version must allocate this way.

The ordinary kernel stops in round 1 as expected with `nothing signalled
it`. QUEUEVXD, SCALEVXD, BURSTVXD, LIFEVXD, VXTEST, VCTEST in all four
forms, VDTEST with and without the last post, VOTEST and VRTEST passed again
at 8 and 20 MiB on the same lab kernel. RACEVXD's traces are those of
G10c. Ordinary kernel sources did not change.

**Ordinary calls.** [VPTEST](../tools/bench/vxdstack/README.md#compare-ordinary-deviceiocontrol-calls)
in simulated microseconds per call, median of three boots per pair:

| Pair | Reverse six bytes | Read counters |
|---|---:|---:|
| Ordinary kernel | 42.671 | 37.616 |
| Lab after G10c | 43.758 | 38.677 |
| Lab after G10d | 43.758 | 38.677 |

The lab costs 2.55% and 2.82% more than the ordinary kernel, the same as
before this change.

**Real drivers.** The [SE disk drivers](../tools/bench/vxdstack/README.md#real-drivers-on-a-486)
passed again on the ordinary and the tracing kernel, with and without
ESDI_506, VOLTRACK, CDTSD and CDVSD. CDTSD now has a sampled calldown of
its own (144 bytes). No driver waited on a semaphore. In the
[driver pack](DRIVERPACK.md), four of 118 non-Microsoft VxDs import
`Wait_Semaphore`: ESSSWT, VEUSYNTH, VAD1812 and ATIVVXXX. All four load in
QEMU without their hardware and none of them waited. SE's SMARTVSD is no
substitute: it waits only in IOS's synchronous request, never on a
semaphore ([SMART](testing/drivers.md#smart-through-smartvsd)). So no real
driver has been seen to block inside DeviceIoControl. That remains a
condition for enabling this path, together with separate compatibility
and cost checks.

### Writing files

SCRPAINT on the [86Box GD5429](testing/gd5429.md#where-the-time-went) spent most of what it takes longer than Windows 98 SE in writing its
picture file. WRITESPD ([how to run](testing/win32.md#writing-files)) times such writes on the same machine: PVI-486SP3C,
Am486DX4/75, 20 MiB, a disk by PIO, 23 December, one run each. [All numbers](bench/file-write.json). Milliseconds, all / of them in `WriteFile`.

| | SE | main | 32-bit PIO alone | Now |
|---|---:|---:|---:|---:|
| 18 pictures of 288000 bytes with 180 ms of work after each | 3781 / 147 | 5751 / 2487 | 5166 / 1900 | 4476 / 641 |
| One picture | 4 | 115 | 82 | 8 |
| 5 MB in calls of 4096 bytes | 245 | 2386 | 1797 | 348 |
| 5 MB in calls of 32768 | 150 | 2447 | 1870 | 195 |
| 5 MB over an old file, 65536 | 135 | 2147 | 1537 | 178 |
| 5 MB in calls of 1 MiB | 140 | 2118 | 1520 | 189 |
| `CopyFile` of 5 MB | 1135 | 4364 | 3043 | 1436 |
| 100 files of 8 KB | 185 | 370 | 306 | 117 |
| 10 s of work after 5 MB | 10661 | 10107 | 10068 | 10836 |

- **Where the time went.** Both write to the disk at the same speed, about 2 MB/s, all of it the CPU's (PIO). SE keeps the whole
  file in its cache, which takes the memory that is free, and begins to write after about a second. That then costs
  the program 0.7 s in 10. Our cache of 640 KiB sent every write of 80 KiB or more past itself and let the
  program wait, and a smaller one once half of the cache was changed. That is as old as the cache: the
  [flush in the background](#h02b-flush-in-the-background) (#587) did not change this path.
- **Now** the cache [borrows free memory for changes](cleanroom/disk.md#3-the-cache-bcachec), up to 5 MB on 20 MiB, and gives it back when somebody
  needs it, and PIO moves 32 bits at a time where the controller takes that. A flush right after costs what is left to write: 1.3 s
  after 5 MB, SE 2.6 s.
- **SCRPAINT.** The first 18 pictures at 8 and 16 bits take 4873 and 6028 ms, on SE 4858 and 5875, on main 6072 and 7236. Of that
  writing the file is 685 and 642, on SE 94 and 1073, on main 2498 and 2493.
- **Other programs.** `scripts/flushgap.sh` (QEMU, 12 ms a seek, 1536 KiB/s), three runs of each build, next to a busy peer:

| | Write, main | Now | Longest gap, main | Now | Write plus flush, main | Now |
|---|---:|---:|---:|---:|---:|---:|
| 1 MiB in 32 KiB calls | 713–731 | 2–4 | 73–77 | 2–4 | 909–932 | 787–811 |
| 1 MiB in 128 KiB calls | 819–837 | 2–3 | 48–61 | 2–3 | 860–878 | 824–835 |
| 1 MiB in one call | 825–833 | 1–3 | 49–51 | 1–4 | 866–873 | 786–800 |

  Alone the sums are 803–853 in place of 814–1007, except 256 KiB: 282–286, was 261–265. The gaps of all flushes stay at 1–4 ms.
- **Memory right after.** WRITESPD `memory` wrote 5 MB and at once used 13.5 MB of the 14 that are free. On main the write took 4 s (10 s
  next to a busy thread) and the memory 0.02 to 0.2 s. Now the write takes 0.1 to 0.2 and the memory 3.3 to 5.2, since the
  changes have to be on the disk first. The longest gap of the busy thread is 87 ms, once 274 (at first it was 4451, in one piece).
  [SE waits no less](#memory-right-after-a-big-write).
- **Safety.** [diskfault.sh](testing/win32.md#disk-faults) passed on its three parts, also with 8 MiB: errors are reported and nothing is lost. After
  a stop without a shutdown `fsck.fat` found nothing and every flushed file was whole. `cachetest` with borrowed memory found a commit
  that said success too early when a held sector moved. It is fixed.
- **8 MiB**: nothing to borrow, so nothing changed but the 32-bit transfers ([later](#next-to-a-busy-thread) a little next to a busy thread).
- **Cost.** On the [bench](#results), 486 profile: writing 256 KiB 11.18 → 11.38 ms, reading 7.59 → 7.46, the rest within 1%.
- **Left.** While it writes in the background, the PIO disk takes CPU time from the program: 0.4 s of the pictures' 3.2 s of work, SE less.
  A thread that does nothing but call `GetTickCount` can keep another thread of its process waiting for the disk, before and after this change.
  With DMA the wait was shorter from the start and was not measured. Not run: a physical disk. USB disks and volumes of IFSMgr's have their own paths.

### Memory right after a big write

A control for the wait above: does SE give the memory back sooner? It does not, so nothing was changed. WRITESPD
([how to run](testing/win32.md#writing-files)) writes 5 MB, at once allocates and fills part of the memory, and does the same later with
nothing to write. The wait is the difference. 86Box as above (with 20 and 8 MiB), the build of #604, 23 December, a fresh start for each
line. Repeated runs gave waits up to 11% apart, except SE's 10 MB next to a busy thread: 2850 and 4360. [All numbers](bench/file-write.json), under `memory against SE`. Milliseconds.

| | Write, SE | Ours | Wait for the memory, SE | Ours | Longest step (64 KiB), SE | Ours |
|---|---:|---:|---:|---:|---:|---:|
| 20 MiB, 10 MB used | 135 | 164 | 3146 | 1459 | 2835 | 1311 |
| 20 MiB, 12.5 MB | 135 | 164 | 3587 | 1993 | 2845 | 2013 |
| 20 MiB, 10 MB, next to a busy thread | 670 | 729 | 4360 | 2833 | 2970 | 2901 |
| 20 MiB, 12.5 MB, next to a busy thread | 679 | 730 | 2957 | 2953 | 2925 | 3193 |
| 8 MiB, 2 MB | 2800 | 1509 | 499 | 212 | 115 | 56 |
| 8 MiB, 4 MB | 2800 | 1509 | 1236 | 880 | 126 | 341 |
| 8 MiB, 5 MB | 2800 | 1509 | 1496 | 957 | 126 | 343 |
| 8 MiB, 5 MB, next to a busy thread | 2816 | 9707 | 2844 | 648 | 200 | 135 |
| QEMU, slow disk, 20 MiB, 12.5 MB | 148 | 13 | 13454 | 3935 | 8922 | 3944 |
| The same next to a busy thread | 554 | 15 | 14165 | 5497 | 8396 | 5487 |

- With 20 MiB both keep the 5 MB in memory, and the program that then wants that memory waits until they are on the disk, on SE
  in one step of 2.8 s. 5 MB of memory fit beside the changes and cost nothing extra on either.
- With 8 MiB neither can keep the file, and the wait is mostly in the write.
- After a program has used most of the memory, SE's cache stays small: the next 5 MB wait in `WriteFile`, 2.2 to 2.9 s.
- SE is better in two places, both next to a busy thread. On 20 MiB, 12.5 MB hold that thread up once for 440 to 550 ms (SE 45, ours with nothing
  to write 57). On the slow disk with 8 MiB, later turns held it up to 1454 ms (SE not measured there). On 8 MiB the write itself takes 9.7 s, SE 2.8.
  [Both are fixed](#next-to-a-busy-thread).

### Next to a busy thread

The two gaps to SE from the control above. The same machines and probe, 23 December, the kernel and KERNEL32 of #606 and the new ones on the same disk; SE's numbers
are those of the control. [All numbers](bench/file-write.json), under `next to a busy thread`. Milliseconds.

| | SE | Before | Now |
|---|---:|---:|---:|
| 8 MiB: 5 MB written next to a busy thread | 2816 | 9952 | 1929 |
| The same alone | 2800 | 1463 | 1470 |
| 8 MiB: longest pause of the busy thread while 5 MB of memory are used | 76 | 276 | 106 |
| 20 MiB: the same, 12.5 MB of memory | 45 | 331 | 80 |
| 20 MiB, 10 MB | 45 | 86 | 69 |
| 8 MiB, slow disk (QEMU): 5 MB written next to a busy thread | | 9984–10184 | 4466–4553 |
| Longest pause there while memory is used | | 1448 | 288 |

- **The write.** On 8 MiB the cache had nothing to borrow, so `WriteFile` went past it, 32 KiB at a time. Such a part takes 9 ms, all of it
  the CPU's. After each one KERNEL32 let the others run, and the busy thread kept the CPU until its quantum ended at a timer tick, some 50 ms later.
  Now such a write may borrow 256 KiB if another thread computes, the disk's interrupt writes in the background, and the writer
  goes on as soon as there is room. Where not even that is free, the others got their turn every 10 ms instead of after every part: 5910 ([now](#with-all-memory-taken) less).
- **The pause.** Three things held the kernel. It made the swap file in one piece: 117 ms for counting the free clusters, 83 for
  the file's own, 30 for its place on the disk. It wrote borrowed memory back 128 KiB at a time. And while a program touches new pages with
  the memory full, most timer ticks come while the kernel writes to the swap file, where threads cannot be switched, so its quantum did not end.
  Now the file is made in parts, the count reads whole sectors, the parts are 64 KiB, and a quantum that ended inside a page fault ends right after it.
- **What it costs.** The busy thread now gets its share while the other one uses the memory. That one then takes longer: 5 MB on 8 MiB 4402 in place of 2598 (SE 6689),
  12.5 MB on 20 MiB 6765 in place of 6589 (SE 13601).
- **Unchanged:** WRITESPD's [other timings](#writing-files) alone on 20 MiB (5 MB in 178 to 196, `CopyFile` 1484 and 1475), FLUSHGAP on 20 MiB
  (gaps of 1 to 4 ms), and on 8 MiB, where that probe leaves no memory to borrow (gaps of 35 to 73 before and after). diskfault.sh passed with 20 and 8 MiB.
- **Left.** The pause is still up to twice SE's: a part of 20 to 50 ms, then the quantum of a third thread. A physical disk was not run.

### With all memory taken

What the change above left open. `WRITESPD tight` ([how to run](testing/win32.md#writing-files)) keeps ten sixteenths of the memory filled, so that
on 8 MiB nothing is free. It writes 5 MB from there, then inverts a swapped-out 32-bit bitmap with `PatBlt`, in 640 calls of one line and in one call:
GDI32 touches the swapped pages. The emulated 20CT with 8 MiB, 23 December, `ccc68e6` and the change on main `24a6d3e`, a fresh start for each, one run. Milliseconds.
[All numbers](bench/file-write.json), under `with all memory taken`.

| | SE | Before | Now |
|---|---:|---:|---:|
| 5 MB written, alone | 5245 | 3141 | 3713 |
| 5 MB written next to a busy thread | 6221 | 8605 | 5690 |
| Longest pause of the busy thread meanwhile | 3099 | 103 | 122 |
| 640 lines, alone | 6675 | 2345 | 2371 |
| 640 lines next to a busy thread | 41175 | 2774 | 4407 |
| Longest pause meanwhile | 64 | 870 | 170 |
| One call, alone | 5922 | 2344 | 3509 |
| One call next to a busy thread | 30028 | 2396 | 3652 |
| Longest pause meanwhile | 82 | 1665 | 100 |

- **The write.** With nothing to borrow it went past the cache and stopped everybody for each part. Now it goes through the
  cache if another thread computes, and the disk's interrupt writes in the background. At first this pushed the FAT out of the cache, which was then
  read again in the foreground; the sectors of a big transfer are now reused first once they are written. A buffer in the swap file is read in the background before the write.
- **The pause.** The timer cannot switch threads inside a system DLL, so a DLL gives the CPU away at the end of a call if the timer noted that the
  quantum is over. When each call waits for the disk, nearly all ticks come while the kernel waits, and there nobody noted it.
- **What it costs.** The thread that uses the swapped memory takes longer, since the others get their share: next to the busy thread, and also alone,
  where the shell used to be held up for 2.3 s. The write alone is slower mostly for another reason: main `24a6d3e` without the change takes 3444
  (next to the busy thread 8807, longest pauses 662 and 1201), and the change on `ccc68e6` 3107 to 3219.
- **Memory 8 MiB** (`memory10+`, 916 KB free): 5 MB written next to a busy thread 5535 → 2690 (SE 2816), the memory after it 4175 → 3914.
- **Slow disk** (QEMU, 12 ms a seek, 1536 KiB/s, 8 MiB): `tight` next to a busy thread writes in 9.7 s (was 13.6), the longest pauses are 447 and 348 ms (5334 and 3714).
  FLUSHGAP's pauses during writes fell from 34–38 ms to 2. Its 1 MiB with the flush takes 1121 in place of 847 there, and the busy thread gets over ten times the CPU meanwhile.
- **Unchanged:** WRITESPD on 20 MiB, and on the [bench](#results) (486, local build) everything but boot, which varies with that QEMU. Writing 256 KiB: 9.7 → 9.8 ms. diskfault.sh passed.
- **Left.** A solid fill in one GDI32 call holds the others up for as long as its pages take, if it is not one that stops between rows. A physical disk was not run.
  The shell in USER32, up to 0.55 s: done, [below](#the-taskbars-clock-with-all-memory-taken).

### The taskbar's clock with all memory taken

On a slow disk (12 ms a seek, 1536 KiB/s, 8 MiB) a busy thread stood still for 0.5 to 0.6 s in most runs of `WRITESPD tight`. That was once a
minute: the taskbar paints the new time, the code for it had left the memory since the last one, and some 20 pages came back one after another inside USER32 and GDI32,
where no thread can be switched. The builds before and after #676 do the same. Now the kernel remembers which pages a program's message had to read inside
the system DLLs ([cold.c](../kernel/cold.c)), and `DispatchMessage` asks for them first, where others may run.
Pages also go out to slots of the swap file that lie together: a batch of 16 pages takes 58 ms; before, one page fault with such a write took up to 226.
24 December 2026, the turn next to a busy thread, [each run](bench/gdigap-curves.json), under `tight`. Milliseconds.

| | Before #676, 8 starts | Before, 8 starts | Now, 6 starts |
|---|---:|---:|---:|
| Longest pause during the 640 lines | 236 to 552 | 243 to 622 | 208 to 270 |
| during the write | 230 to 238 | 174 to 242 | 172 to 233 |
| during the one call | 262 to 399 | 225 to 359 | 271 to 342 |
| The 640 lines | 7451 to 10516 | 7055 to 10092 | 9907 to 11599 |
| 5 MB written | 9267 to 9708 | 9418 to 9861 | 9395 to 9766 |
| One call | 6869 to 7179 | 6943 to 7043 | 6926 to 7115 |

- **What it costs.** The clock shows its new minute later: next to two threads that want all the memory and the disk, bringing 50 pages back took about 6 s,
  where it took 2 s with everybody stopped. So keys and the mouse do not wait for that: their messages are handled at once, as before. While no page
  had to leave the memory a message costs one look at the kernel's hint page and two writes.
- **Left.** The first time a message needs its pages after start they are not known yet. 0.2 to 0.35 s remain where one call writes a batch and reads its pages.
- **First window.** `scripts/loadgap.sh`: the pause of a program's first window went from 10–17 to 37 ms when GDI32 grew and a function moved to a page of its own. That page is read ahead now: 12 to 16.
- **Checks.** `diskfault.sh` (`kfs`, `busy`) passed. GUITEST with 8 MiB ends with a failure of check 109, with the same sum as without the change; with 20 MiB it passes.

## Time-outs of VxDs

VxDs' time-outs run in 5 ms steps, as on
[Windows 98 SE](cleanroom/vxd-services.md#how-exact-time-outs-are). SE's
timer interrupts at least 200 times a second for that; ours interrupts more often
only while a time-out waits. Measured on 23 December 2026 with
`scripts/bench.sh` on QEMU 8.2 and a local GCC 13 build, so only these
columns can be compared with each other. "Always 5 ms" is the old kernel
with the PIT at SE's rate. The last three columns add a VxD that sets a
10 ms time-out again in each callback, all the time.

| 486-20m | Before | Now | Always 5 ms | Before, 10 ms chain | Now, 10 ms chain | Always 5 ms, 10 ms chain |
|---|---:|---:|---:|---:|---:|---:|
| CPU taken by the idle system | 0.55 % | 0.55 % | 1.10 % | 0.62 % | 1.55 % | 1.71 % |
| Start of FM.EXE until it is ready for input | 49.79 ms | 49.80 ms | 50.13 ms | 49.83 ms | 50.30 ms | 50.45 ms |
| Create, paint and close a window | 3.87 ms | 3.87 ms | 3.88 ms | 3.85 ms | 3.90 ms | 3.91 ms |
| SendMessage to the shell | 98.6 µs | 98.7 µs | 100.3 µs | 98.6 µs | 101.0 µs | 99.9 µs |
| List a folder of 32 files | 2,975 µs | 2,975 µs | 2,994 µs | 2,978 µs | 3,005 µs | 3,010 µs |

Before, the chain got a callback every 55 ms, now every 10 ms. Without
time-outs no row of the 486 or the Pentium MMX (idle 0.28 % both times)
moves by more than 0.2 %, except boot, which varies with the host's disk
by more than any difference between the two. In the full CI run with the pinned
toolchain the idle system takes 0.54 %, 0.27 % and 0.20 % (486, Pentium
MMX, Pentium III), against 0.49 %, 0.26 % and 0.19 % in the
[saved reference](#saved-reference-of-23-december-2026), which is 19
merged changes older. QEMU's instruction clock does not count how long port
accesses take on a real bus; setting the PIT takes ten of them.

## Optional device modules

Used physical memory in KiB before and after wave device detection.
Each cell gives desktop / after detection. On the same PMMX system disk,
kernel and shell, replace KERNEL32, GDI32 and WINMM from `aec62e5` with
the new builds and add the eleven
[standard DLLs](BUILD.md#optional-device-modules). QEMU on Windows,
Pentium MMX, 32 MiB unless marked, 640×480×16, `W98RW_PCSPK=0`.
The 20 MiB row changes RAM only and does not model a 486.

| QEMU display and sound | #282 | #283 GDI32 `-Os` | #285 GDI32 `-O2` |
|---|---:|---:|---:|
| GD5446 + SB16 | 5164 / 5280 | 5144 / 5252 | 5188 / 5296 |
| GD5446 + CS4231A | 5164 / 5264 | 5144 / 5248 | 5188 / 5292 |
| RV100 + AC'97 | 5224 / 5320 | 5204 / 5308 | 5248 / 5352 |
| Standard VGA, no sound card | 5184 / 5304 | 5140 / 5244 | 5184 / 5288 |
| GD5446, no sound card, 20 MiB | 4736 / 4856 | 4716 / 4812 | 4760 / 4856 |

On 2026-12-13 the first two builds ran once per row. The two snapshot
boots per row with the DLLs rebuilt from #285 agreed on both readings.
Restoring `-O2` in #284 costs 44 KiB on the desktop compared with #283.

The split alone with GDI32 at `-O2` saved 31.5 KiB in the three host
files but **added 24 KiB** on the accelerated desktop. Unused code in
the original DLLs could already stay off RAM. With GDI32 at `-Os`,
the desktop uses 20–44 KiB less and wave detection leaves 12–60 KiB
more free. The three host files shrink by 104 KiB in total and the
eleven modules occupy 66.5 KiB before filesystem rounding. These
figures say nothing about drawing speed or playback cost.

To repeat, build the QEMU-only [probe](../tools/modmem.c) with
`i686-w64-mingw32-gcc -march=i486 -Os -s -nostdlib -ffreestanding -fno-builtin -Wl,-e,_entry tools/modmem.c -lkernel32 -o MODMEM.EXE`.
Put it at the disk root, set `RAM=C:\MODMEM.EXE` under `[Startup]` in
SHELL.INI and use `-snapshot -debugcon file:mem.log -device isa-debug-exit,iobase=0xf4,iosize=0x01`.
Read `dwTotalPhys - dwAvailPhys` from GlobalMemoryStatus ten seconds
after the probe starts and two seconds after loading WINMM and calling
waveOutGetNumDevs. Both readings include the probe.

### KERNEL32 and temporary files

On 2026-12-14 the same five profiles each ran once per KERNEL32 build.
The heap checks in #287 cost 4 KiB on every row, both at the desktop
and after the wave query. Allocating delete-on-close records on demand
then saved 8 KiB on every reading, for a net saving of 4 KiB over #285.
For example, the 20 MiB GD5446 desktop used 4760, 4764 and 4756 KiB
respectively. Only KERNEL32 changed. The probe has no temporary files
open. Each pending deletion now costs a record and an absolute path on
the shared heap, plus a small record for each duplicate handle.

### GDI drawing on the 86Box laptop profiles

With `-O2` the same 18-character string took about 25% fewer guest
ticks on both profiles. Changing the compiler option had little effect
on screen copies on the S3. These are the [70CT at 120 MHz and C1X at
266 MHz](../86box/README.md#nfs-ii-se-profiles-for-86box-60-build-9001)
in 86Box 6.0 build 9001, with the C&T 69000 and S3 Trio64V2/DX
respectively. The cards stand in for the laptops' actual chips.

Each pair gives the median guest TSC ticks per operation from two boots
in opposite build order, rounded to whole ticks. Lower is faster. Use
the same PMMX disk, kernel, shell and modules. Only GDI32 changes
between `-Os` and `-O2`. Screen timings include the cost of submitting
work. A driver may return before the card finishes drawing.

| Operation | 70CT `-Os` | 70CT `-O2` | C1X `-Os` | C1X `-O2` |
|---|---:|---:|---:|---:|
| PatBlt in memory | 34757 / 34756 | 34392 / 34391 | 34701 / 34703 | 34382 / 34383 |
| BitBlt in memory | 52033 / 52045 | 51628 / 51630 | 51975 / 51966 | 51561 / 51581 |
| StretchBlt 80×50 to 160×100 | 3104986 / 3104982 | 3104673 / 3116960 | 3103818 / 3103846 | 3103865 / 3119760 |
| TextOutA, SYSTEM_FONT | 19836 / 19844 | 14826 / 14805 | 19867 / 19839 | 14847 / 14791 |
| MoveToEx and LineTo | 22024 / 22028 | 22115 / 22235 | 21982 / 21983 | 22114 / 22118 |
| PatBlt on screen | 900 / 901 | 810 / 810 | 291684 / 291685 | 291415 / 291322 |
| BitBlt on screen | 1308 / 1358 | 1157 / 1157 | 2882756 / 2882760 | 2881823 / 2881902 |
| BitBlt to screen from memory | 84387 / 84388 | 83983 / 83986 | 309377 / 309381 | 309074 / 308976 |

Build [GDIBENCH](../tools/gdibench.c) with
`i686-w64-mingw32-gcc -march=i486 -Os -s -nostdlib -fno-builtin -ffreestanding -Wl,-e,_entry -Wl,--subsystem,windows tools/gdibench.c -o GDIBENCH.EXE -lgdi32 -luser32 -lkernel32 -lgcc`.
Use a disposable disk and a CPU with RDTSC. Set `W98RW_VIDEO=640x480x16`
and `W98RW_PCSPK=0`, put the executable at the root and start only
`GDI=C:\GDIBENCH.EXE` under `[Startup]` in SHELL.INI. The probe draws
on the desktop and replaces `C:\GDIB.LOG`. After three warm-up calls,
divide each batch's ticks by its operation count and take the median
of seven batches per boot. Require `DONE` and compare the two `CHECK`
pixels per operation. All eight runs agreed on the samples.

### Memory functions of MSVCRT

24 December 2026. `memcpy`, `memset`, `memmove`, `memcmp` and `strlen` of
MSVCRT went a byte at a time; they are now the ones of the other system DLLs
([`w32/lib/memfn.h`](../w32/lib/memfn.h)), a dword at a time. A program calls each one through
MSVCRT.DLL and takes the shortest of eight calls, QEMU `-cpu pentium,mmx=on
-icount shift=5`; microseconds at 32 ns per instruction, not a real CPU's:

| Bytes | memcpy | memset | memcmp, equal | strlen | memmove, overlapping |
|---|---|---|---|---|---|
| 16 | 1.2 → 0.9 | 1.1 → 1.1 | 4.3 → 2.4 | 2.0 → 1.7 | 2.9 → 1.7 |
| 256 | 8.8 → 2.8 | 8.8 → 3.0 | 58 → 4.3 | 25 → 15 | 34 → 11 |
| 4,096 | 132 → 34 | 132 → 34 | 918 → 35 | 394 → 230 | 525 → 165 |
| 65,536 | 2,098 → 525 | 2,098 → 525 | 14,681 → 527 | 6,292 → 3,671 | 8,390 → 2,622 |

Only `memset` of 8 bytes is slower, by six instructions.

### Streams of MSVCRT

24 December 2026. `fread`, `fwrite` and `fputs` called `fgetc` or `fputc`
for each character; now what fits into the stream's buffer is copied with
one `memcpy`. The calls of the system are the same. Same method as above,
the shortest of four runs over a file of 64 KB (`fputs`: 1,000 lines of 61
characters, a stream in text mode); milliseconds:

| Bytes per call | fwrite | fread | fputs |
|---|---|---|---|
| 4 | 132 → 87 | 114 → 69 | |
| 64 | 113 → 8.1 | 94 → 6.7 | 140 → 47 |
| 1,000 | 111 → 3.2 | 92 → 2.9 | |
| 65,536 | 112 → 2.9 | 92 → 2.6 | |

## Games

How fast games run against Windows 98 and plain FreeDOS, measured by
hand on the Pentium MMX profile (`-cpu pentium,mmx=on -m 32 -icount
shift=3,sleep=off -vga cirrus`, an IDE disk, QEMU 8.2) with the owner's
copies of the games; it is not part of CI. Need for Speed II SE has a one-command run for any branch,
[dev-scripts/nfs2bench](../dev-scripts/nfs2bench/README.md). Windows 98 is the reference
image ([below](#the-reference-image)), win98rw the Pentium MMX build's
system disk.

| Game and measure | FreeDOS | Windows 98 | win98rw |
|---|---:|---:|---:|
| Doom II 1.9, `-timedemo demo1`: real tics for 1,205 game tics (fewer is faster) | 432 | 433 (DOS box, full screen) | 438 (DOS window, full screen) |
| Quake II 3.24, `timedemo` of `demo1.dm2`, software renderer at 640x480 in 8 bpp, no sound card | – | 65.7 s, 10.5 fps | 66.6 s, 10.3 to 10.4 fps |
| Need for Speed II SE, intro video at 640x480 in 16 bpp: flips per second | – | 5.36 | 6.07 |
| Need for Speed II SE, a race from its start: unlocks of the primary surface per second, no sound card | – | 134.0 | 123.6 |
| the same with `W98RW_PCSPK=0` (silent, as Windows 98 is without a card) | – | 134.0 | 131.1 |
| the same with a Sound Blaster 16 | – | 130.2 | 126.0 |
| Unreal Gold, `timedemo 1` in the first view of `Vortex2`, software renderer at 640x480 in 16 bpp, Sound Blaster 16, 64 MiB ([details](GAMES.md#unreal-gold)) | – | 6.48 fps | 7.02 fps |

More games on both systems, played live after the DirectX pass: [GAMES.md](GAMES.md#the-same-games-on-both-systems).

Doom II is after #240 (a cache of each open file's cluster runs, no
desktop painting under a full-screen DOS VM, INT 33h from DPMI served in
the kernel; 452 real tics before). The intro video was measured on `main`
after #233. Quake II, the race and Unreal were measured again on
25 December 2026 on both systems in one session: `main` at fdaf2fa
(after #838 and #840) built with Ubuntu's GCC and MinGW, and a fresh
install of the reference image. Each number is the median of three runs,
with a card or the PC speaker the mean of two. Runs of the race differ by
0.1 at most, of Quake II by 0.1 s, of Unreal by 0.01 fps. Before, on
10 to 23 December, win98rw had 10.4 fps (66.4 s) in Quake II, 131.6 silent,
122.3 on the speaker and 125.2 on the card in the race, and 7.07 fps in
Unreal. The compilers differ between those builds, so changes below 1 %
are not a result.

The race does not flip: it draws straight into the primary surface,
about 20 `Lock`/`Unlock` pairs a frame, so the measure is the primary's
unlocks per second over the last 60 s of game time, counted by a
`DDRAW.DLL` wrapper next to the game. win98rw draws 3 % less than
Windows 98 with a Sound Blaster 16 on both and 2 % less with both silent. Windows 98 without a sound card
is silent, while win98rw then plays through the PC speaker, whose
carrier needs the timer at 18.6 kHz. [Sound on the race](#sound-on-the-race)
splits the cost by part. Windows 98 spends 98.8 % of the race's instructions in
the game's own code, win98rw 90.3 % without a card (before #244).

### Sound on the race

Where the processor goes in one window of the race above, 60 s of game
time from 20 s after the race starts, by the part of the system that runs
(plan item [F06](plan/directx.md#f-sound)). The game plays its sound
through DirectSound (`EACSND.DLL`); DirectSound's mixer runs on its own
thread and writes into WINMM's ring, which a device driver plays.
Measured on `main` after #513 with
[`soundcost.sh`](../dev-scripts/nfs2bench/README.md#sound-cost-by-part):
QEMU 8.2 with the qprof plugin, Pentium MMX profile, Ubuntu's GCC and
MinGW. Under `-icount` every instruction takes the same guest time, and
the race never halts, so a share of the instructions is a share of the
processor. Millions of instructions per second of the window; the
processor has 125.

| Part | No sound device (`W98RW_PCSPK=0`) | PC speaker | Sound Blaster 16 | AC'97 |
|---|---:|---:|---:|---:|
| Primary unlocks per second | 131.3 | 123.5 | 125.6 | 125.4 |
| The game's own code (`NFS2SEN.EXE`) | 120.96 | 116.60 | 118.22 | 118.08 |
| the same per unlock (thousands) | 921 | 944 | 941 | 942 |
| The game's sound library (`EACSND.DLL`) | 0.10 | 0.10 | 0.10 | 0.10 |
| DirectSound mixer (`mix.c`, `mixk.c`, `mixmmx.c`) | 0 | 0.86 | 0.53 | 0.53 |
| DirectSound, the rest | 0 | 0.13 | 0.13 | 0.13 |
| WINMM and its device driver | 0.30 | 0.68 | 0.72 | 0.74 |
| Kernel: IRQ 0 entry and the PC speaker (`isr.asm`, `pcspk.c`) | 0.11 | 1.04 | 0.17 | 0.17 |
| Kernel, the rest | 2.50 | 4.16 | 3.64 | 3.71 |
| KERNEL32 | 0.46 | 0.87 | 0.88 | 0.88 |
| USER32, GDI32, DDRAW and the display driver | 0.52 | 0.50 | 0.55 | 0.59 |

- Sound costs the race 4.3 % of its unlocks on a card and 5.9 % on the
  speaker. About half of it is the system's: outside the game it takes
  2.7 million instructions a second more on a card (2.2 % of the
  processor) and 4.4 million on the speaker (3.5 %). The other half is
  in the game's own code, which runs 2.2 to 2.5 % more instructions per
  unlock with sound: the game prepares its sound itself, and this
  measurement cannot split its code further.
- The DirectSound mixer takes 0.4 % of the processor on a card and
  0.7 % on the speaker, where it converts to 8-bit mono (`run_8_1_1`;
  `run_16_2_0` on a card). Its MMX kernels are three quarters of it.
- WINMM with its device driver adds 0.4 million a second over the
  silent control on all three devices. Of that the drivers take 0.03 %
  (`RWSB`), 0.05 % (`RWSPK`) and 0.14 % (`RWAC97`, nearly all of it
  reading the play position, `ac97_pos`).
- The PC speaker's timer: the fast path of IRQ 0 at 18.6 kHz
  (`irq0_fast`) and `pcspk.c` take 0.87 million a second more than on a
  card, and the kernel's dispatching 0.5 million more, together about
  1.1 % of the processor on the Pentium MMX profile.
- The rest of the kernel (thread switches to the mixer and WINMM
  threads, `ct_next_wait`, `dpmi_preempt`, `isr_dispatch`) and KERNEL32's
  waits add 1.1 to 1.7 and 0.4 million a second with any sound device.

26 December 2026, after the work on [what DirectSound
costs](testing/sound.md#the-cost-of-directsound-calls-against-windows-98-se):
126.4 unlocks a second with the Sound Blaster 16, 125.9 with the DSOUND.DLL
and WINMM.DLL of before, 130.2 on SE, all in one session; silent 131.0. The
race plays one stereo buffer, so there was little to gain in the mixer.
Profiled again, the system takes 1.4 % of the processor more with sound than
without (2.2 % before): DirectSound 0.37 %, the kernel 0.59 %, KERNEL32
0.25 %, WINMM 0.16 %. The rest of the difference is the game's own code,
and SE loses about as much to that. Without sound we are 2 % behind SE.

With the PC speaker the kernel's clock follows the RTC (`pcspk.c`), and
QEMU's RTC follows the host's clock unless it is started with
`-rtc clock=vm`. Under a profiler the host runs slower than the guest,
so without `clock=vm` 60 s of game time were only 49 s of guest time.
Both scripts in [`dev-scripts/nfs2bench`](../dev-scripts/nfs2bench/README.md)
start QEMU with `clock=vm`. Without the plugin `nfs2bench.sh` gave 123.6
before and 123.0 with it (`SOUND=1`); silent it gives 131.3.

### NFS II SE on the 86Box GD5429

On the [20CT profile](../86box/README.md#nfs-ii-se-profiles-for-86box-60-build-9001)
with 86Box 6.0 build 9001, Am486DX4 75 MHz, 20 MiB RAM and a GD5429
VLB with 1 MiB, the Windows 98 SE display driver improved the rate of
primary surface updates in win98rw by 46% over banked VBE. Both boots
used the same i486 kernel and GDI32 from #280, disk contents, counter
and mini-VDD (`CIRRUS.VXD`). Only the driver run set `W98RW_DISPLAY`.
These are two configurations of win98rw on an emulated desktop chip.
Windows 98 SE and a physical Libretto with a GD7548 remain unmeasured
on this test.

| Window | VBE 1.2 shadow (#279 path) | CIRRUSMM.DRV with VFlatD | Change |
|---|---:|---:|---:|
| +12 s | 608 / 59.237 s = 10.264/s | 882 / 58.859 s = 14.985/s | +46.00% |
| +80 s, stationary camera | 630 / 59.956 s = 10.508/s | 918 / 59.287 s = 15.484/s | +47.36% |

Use software rendering, no audio device or game sound, `W98RW_PCSPK=0`
and `W98RW_VIDEO=640x480x16`. Select START and leave the car at the
start (8/8, lap 1/4). Start the clock at the first 640×480×8 sample
with at least eight Locks. At each offset take the first sample at or
after it and up to 60 guest seconds of complete intervals (`timeGetTime`).
Both windows come from one run per configuration. Count successful
primary Unlocks. Check that each interval's Lock count equals the
increase in Unlocks and that there are no errors, Blts or Flips.

The intro and menu used a 16-bit VBE shadow. During the race the
driver's Lock pointer matched the VFlatD base logged by the kernel.
This avoids the extra copy from the VBE shadow to the card. The
measurement says nothing about hardware blit throughput or the
number of distinct frames on screen.

With the VDD now reading the requested depth, set `W98RW_VIDEO=640x480x8`
before loading W98RW and switch the variable to `640x480x16` before
W32RUN to repeat the driver boot. On the #290 build the display flags
changed from 10h on the desktop to 0Eh in the intro and 1Ah in the
race. Lock again matched VFlatD. The same windows gave 900 / 59.972 s
= 15.007/s and 918 / 59.050 s = 15.546/s.

### NFS II SE on the 86Box Trio64V2/DX

On the [486 PCI control](../86box/nfs2/libretto-20ct-s3.cfg) with
86Box 6.0 build 9001, Am486DX4/75, 20 MiB RAM and 2 MiB video memory,
we compared two boots of win98rw with the same i486 build and installed
[Windows 98 SE S3 package](testing/s3.md). Both
loaded S3.VXD. Only the second set `W98RW_DISPLAY=C:\DRV\S3MM.DRV`.
Use the GD5429 software rendering, sound and sampling settings above,
with `W98RW_VIDEO=640x480x16` set before kernel start on both boots.

| Window | VBE desktop | S3MM.DRV desktop |
|---|---:|---:|
| +12 s | 918 / 59.601 s = 15.402/s | 918 / 59.496 s = 15.430/s |
| +80 s | 954 / 59.954 s = 15.912/s | 954 / 59.930 s = 15.919/s |

The desktop and menu were RGB565, pitch 1280. W98RW_DispInfo returned
flags 00h and 10h respectively. At 640×480×8 in the race, flags were
0Bh and 03h. Both lack W98RW_DISP_DRIVER (10h). In both samples the
primary Lock address was exactly 307,200 bytes above that boot's
frame buffer base, one 8-bit page into linear VBE. The two runs
therefore measure the same presentation path. They cannot establish
a speedup from the S3 HAL. A Windows 98 OS run remains separate.

After adding ReEnable for linear VBE we repeated the pair with
`W98RW_VIDEO=640x480x8` before loading the kernel and S3.VXD, then
`W98RW_VIDEO=640x480x16` before W32RUN. Only the driver run set
`W98RW_DISPLAY`. This gives S3MM.DRV an 8-bit desktop to return to.
The VBE desktop takes the later setting and starts at 16 bpp.
Both menus were RGB565 and both races ran at 640×480×8, pitch 640.

| Window | Linear VBE | S3MM.DRV after ReEnable |
|---|---:|---:|
| +12 s | 918 / 59.573 s = 15.410/s | 918 / 59.728 s = 15.370/s |
| +80 s | 954 / 59.932 s = 15.918/s | 954 / 59.940 s = 15.916/s |

On the S3 boot the flags changed from 10h to 0Bh in the menu and
1Ah in the race. The primary Lock address matched the original
desktop frame buffer. On the VBE boot the flags were 00h, 00h and
0Bh, and Lock was again one page above the base. The counts matched
in both windows, with no Blts, Flips or errors. In this single pair
the rates differed by less than 0.3%. Returning to the driver's
primary showed no measurable advantage over direct writes to linear
VBE. The counts are primary Unlocks, not distinct frames.

In a separate [HALTEST](testing/s3.md) on this
control the Windows 98 SE driver handled offscreen operations through
its HAL. DDRAW allocated two 256×256 surfaces from complete rows of the
driver's first rectangular heap. HALTEST checked both corners after a
fill and copy, then waited for completion after every eight operations
with Lock/Unlock. Both runs per depth completed with exit code zero.

| Desktop depth | Pitch | Copies/s | Fills/s | Handled calls |
|---|---:|---:|---:|---:|
| 16 bpp | 1280 | 710, 578 | 818, 768 | 467, 411 |
| 8 bpp | 640 | 1253, 839 | 1202, 980 | 747, 555 |

The first run preceded a refactoring of heap setup. The second ran
the final build. Each timing window is only 300 guest ms. The spread
is large. Use these figures to check that the path works. A longer
unpaced queue of submissions still produced DDERR_WASSTILLDRAWING
on the final Lock in a diagnostic run.

### NFS II SE on the 86Box Rage Pro PCI

On the [Soltek SL-56A5](../86box/ati/rage-pro-pci.cfg) in 86Box build
11669, Mobile Pentium MMX 266, 64 MiB RAM and a 4 MiB ATI Rage Pro PCI
(1002:4750), we used the Windows 98 SE ATIR3 package on both systems.
The hashes of NFS2SEN.EXE, the profiler, the menu controller, ATIR3.DRV
and ATIR3.VXD matched on all four disks. The win98rw test disks used
the #302 kernel and W16HOST, with GDI32 and DDRAW from #294. Use the
[ATIR3 settings](testing/rage-pro.md), `W98RW_PCSPK=0`
and `W98RW_DDHAL=0` on win98rw. All three boots loaded ATIR3.VXD.
Only the driver boots set `W98RW_DISPLAY=C:\WINDOWS\SYSTEM\ATIR3.DRV`.
Set W98RW_VIDEO to the indicated desktop depth at 640×480 before
W98RW and to 640x480x16 before W32RUN.

The controller selected START in the software renderer and sent no
input afterwards. There was no sound card. As in the [GD5429
test](#nfs-ii-se-on-the-86box-gd5429), the game ran its menu at 16 bpp
and raced at 8 bpp, pitch 640. The menu was RGB555 on Windows 98 SE and
RGB565 on win98rw. The two windows count successful primary Unlocks per
guest second, from one run per configuration. The [log reader](../dev-scripts/nfs2bench/README.md#checking-the-two-86box-race-windows)
checks complete intervals with matching Locks and no Blts, Flips or
errors. These counts do not measure the displayed frame rate.

| System and desktop | +12 s | +80 s | Race Lock |
|---|---:|---:|---|
| win98rw VBE 16 bpp | 14445 / 59.214 = 243.946 | 14507 / 59.467 = 243.950 | B82B1000h |
| win98rw ATIR3 16 bpp | 14463 / 59.286 = 243.953 | 14553 / 59.681 = 243.846 | B8586000h |
| win98rw ATIR3 8 bpp | 14462 / 59.288 = 243.928 | 14474 / 59.348 = 243.884 | F0000000h |
| Windows 98 SE ATIR3 8 bpp | 14607 / 59.291 = 246.361 | 14616 / 59.270 = 246.600 | C6EB2000h |

The first two boots raced in linear VBE, flags 0Bh, with Lock one
307,200-byte page above the base. The 8-bit ATIR3 boot went from
flags 10h on the desktop to 0Bh in the menu to 1Ah in the race.
The race Lock address then matched the original driver primary.
Returning to it changed the rates by less than 0.03% against VBE.
This comparison exercises software DirectDraw. The [driver BitBlt
checks](testing/rage-pro.md) passed after a subsequent
fix to the PG_VM mappings.

With the #305 kernel and the same ATIR3 8-bit PCI setup we repeated
the run. The two windows gave 14,472 / 59.340 = 243.883 and
14,535 / 59.600 = 243.876 primary Unlocks/s. Both used F0000000h.
Lock and Unlock together took 0.0531% and 0.0527% of the guest clock.
The rates were within 0.02% of the earlier win98rw run and 1.01%
and 1.10% below the Windows 98 SE reference. Restoring the driver's
BitBlt did not measurably change these two windows with no blits.

After the GDI depth changes and Win16 Escape fix (#306–#307), the
same software run with DDHAL disabled still locked F0000000h at
640×480×8. We counted 14,508 / 59.477 = 243.926 and
14,544 / 59.624 = 243.929 primary Unlocks/s, 0.99% and 1.08% below
the Windows 98 SE control. These counts do not measure displayed frames.

The #308 repeat used the same setup and driver. At +12 s we counted
14,481 / 59.379 = 243.874 primary Unlocks/s and at +80 s
14,561 / 59.679 = 243.989. Lock and Unlock together accounted for
0.0531% and 0.0530% of guest time. The gap to the original Windows 98
SE control was 1.01% and 1.06%. This software run kept DDHAL disabled.
The [offscreen video memory check](testing/rage-pro.md#offscreen-directdraw-control)
exercises the HAL startup path separately.

After [fixing the selector bases](cleanroom/win16-display.md#rebased-display-data)
and accepting a verified HAL after a zero DriverInit, we repeated
the PCI test on two copies of the same installation. Both used the
8-bit driver desktop and the same kernel, W16HOST, KERNEL32, GDI32
and DDRAW binaries. Only W98RW_DDHAL changed. This pair preceded the
mode preference change for 16-bit HAL desktops. Both games used
RGB565 for the menu, then locked F0000000h at 8 bpp, pitch 640.

| W98RW_DDHAL | +12 s | +80 s | Lock + Unlock, guest ticks per pair |
|---|---:|---:|---:|
| 0 | 14544 / 59.618 = 243.953 | 14571 / 59.730 = 243.948 | 582.9, 582.2 |
| 1 | 14631 / 59.989 = 243.895 | 14386 / 59.010 = 243.789 | 1106.5, 1105.5 |

In this pair the rates differed by less than 0.07%. Lock and Unlock
took 0.0533% of guest time with the HAL disabled and 0.1012% and
0.1011% with it enabled. Neither window contained a Blt or Flip for
the driver to accelerate. With the HAL enabled the rate was 1.00%
and 1.14% below the earlier Windows 98 SE control. The time outside
the two calls still accounts for the difference.

On the original two ATIR3 8-bit boots, win98rw trailed Windows 98 SE by
0.99% and 1.10%. Here are the average guest ticks per primary Unlock.
The third column times the two calls. The fourth covers the interval
from Lock returning to entering Unlock. The remainder includes game
code, system work, interrupts and measurement overhead.

| System | Window | Lock + Unlock | Buffer held | Remainder | Total |
|---|---|---:|---:|---:|---:|
| win98rw | +12 s | 578 | 102904 | 989725 | 1093208 |
| Windows 98 SE | +12 s | 4174 | 100901 | 977182 | 1082257 |
| win98rw | +80 s | 578 | 102917 | 989975 | 1093470 |
| Windows 98 SE | +80 s | 3415 | 100906 | 976895 | 1081217 |

Values rounded independently. The two calls took 0.053% of guest
ticks on win98rw and 0.386% and 0.316% on Windows 98 SE. The savings
of 2,837–3,596 ticks per update were smaller than the extra time outside
the calls. Most of the gap was in the remainder. Profile that interval
before attributing it to a game routine or an OS service. The two
windows share a run and cannot establish run-to-run variance.

After the [VDD service 14h correction](cleanroom/vdd.md#displayinfo-on-windows-98-se)
in #313, a fresh pair used ATIR3 with DDHAL enabled on win98rw.
The game, controller, profiler and both ATIR3 files matched across
the two disks. Both guests used the 16-bit menu and the 8-bit race.

| Start | win98rw primary Unlocks/s | Windows 98 SE primary Unlocks/s | Difference |
|---|---:|---:|---:|
| +12 s | 14613 / 59.916 = 243.891 | 14607 / 59.291 = 246.361 | −1.00% |
| +80 s | 14633 / 59.976 = 243.981 | 14616 / 59.270 = 246.600 | −1.06% |

On win98rw the two calls saved 3,064 and 2,313 ticks per update
relative to Windows 98 SE. Holding the buffer took 2,043 and 2,071
extra ticks. The remainder added 12,137 and 11,998 ticks.

#### Time from Unlock to the next Lock

We repeated the pair with [gap profiling](../dev-scripts/nfs2bench/README.md#time-between-primary-updates)
on separate 86Box instances running concurrently. All rates use guest
time. The last three columns show guest ticks per primary update.
Wrapper covers the counter and any log write after Unlock. The next
column measures from leaving that code to the next Lock. Its subset
in the final column sums only gaps of at least 2^22 ticks (15.73 ms
at this clock) and divides by the same total update count.

| System | Start | Unlocks/s | Wrapper | Until next Lock | Long gaps |
|---|---|---:|---:|---:|---:|
| win98rw | +12 s | 243.798 | 481 | 989214 | 979742 |
| Windows 98 SE | +12 s | 246.454 | 3459 | 973803 | 964531 |
| win98rw | +80 s | 243.760 | 485 | 989430 | 980100 |
| Windows 98 SE | +80 s | 246.771 | 3497 | 973437 | 964286 |

On both systems roughly one gap in nine accounted for 99% of the
time after the wrapper. The mean duration of those long gaps was
0.53 and 0.52 ms higher on win98rw. This accounts for nearly all
the difference in the time until the next Lock. The wrapper took
less time on win98rw. These measurements include game and system
work and interrupts. A gap count cannot establish the number of frames
presented.

#### Client samples in long gaps

In a separate pair we added a [2 ms VMM timer](../dev-scripts/nfs2bench/README.md#sampling-the-client-during-long-gaps)
on both guests. Before the comparison a Windows 98 SE control program
ran three busy loops timed with RDTSC. Set_Global_Time_Out placed
1,143 of 1,200 samples in its EXE. Set_Async_Time_Out had returned
a different VM handle from the caller's on every callback in a
separate test, so we discarded that method.

The same game, controller, profiler, test VxD and ATIR3 files ran on
both disks. Each row counts callbacks in long gaps only. The last
three columns partition that count. USER32, GDI32, WINMM, DDRAW and
DDRAP had zero hits in all four windows.

| System | Start | Unlocks/s with timer | In long gaps / all callbacks | Game EXE | KERNEL32 | Other |
|---|---|---:|---:|---:|---:|---:|
| win98rw | +12 s | 241.342 | 26510 / 29603 | 23082 (87.07%) | 2 | 3426 |
| Windows 98 SE | +12 s | 245.621 | 25761 / 29717 | 25758 (99.99%) | 2 | 1 |
| win98rw | +80 s | 241.506 | 26533 / 29614 | 23094 (87.04%) | 0 | 3439 |
| Windows 98 SE | +80 s | 245.932 | 25793 / 29715 | 25792 (>99.99%) | 1 | 0 |

The timer reduced throughput by about 1% on win98rw and 0.3% on
Windows 98 SE relative to the gap profiler alone. Use the runs above
without the timer to compare speeds. Most saved client locations were
in the game. On win98rw the timer runs after dpmi_preempt in vm_irq0.
A switch may have already changed the saved client. The 13% in Other
includes locations outside the seven images or with another selector.
It cannot be interpreted as time spent in the kernel.

#### Kernel dispatch during long gaps

A separate local win98rw build, without GAPSAMP, timed the C body of
isr_dispatch with RDTSC on entries from ring 3 or V86. It counted
nested work once under the outer entry. A diagnostic wrapper read the
cumulative counters after Unlock and after the next successful Lock
and kept differences only for long gaps. This includes the terminating
Lock and counter reads in the measured range. It excludes assembly
entry and exit and work in user DLLs. These extra counters are absent
from the distributed kernel.

| Start | Unlocks/s | Long gaps | Mean ticks per gap | In dispatch | IRQ0 | Vendor API |
|---|---:|---:|---:|---:|---:|---:|
| +12 s | 243.632 | 1624 | 8823278 | 205642 (2.33%) | 148840 | 53139 |
| +80 s | 243.580 | 1623 | 8826623 | 209889 (2.38%) | 148743 | 57481 |

Each long gap contained about 33 timer interrupts and 35 vendor calls.
IRQ0 alone averaged 0.56 ms per long gap. The saved CS changed during
7,783 of 53,753 timer interrupts and 7,795 of 53,704 in the second
window. Timer dispatch is a candidate for optimization. We have no
equivalent kernel counter on Windows 98 SE, so the full 0.56 ms cannot
be attributed to the difference between systems.

#### IRQ0 and controllers without polled USB endpoints

Two diagnostic win98rw runs added the same RDTSC checkpoints inside
vm_irq0. On the Soltek profile the UHCI controller had two root ports
and no USB peripherals. Keyboard and mouse used the PS/2 path. Before
the change the average cost of the first PIT read was 908 guest ticks
per IRQ0, dpmi_preempt took 465, and the block from kbd_watch through
dpmi_vif_watch, including usb_tick, took 1,377. The scheduler changed
the client's CS to SEL_HOSTCODE in 6,918 of 53,627 and 6,929 of 53,640
interrupts. This 12.9% is consistent with the Other share in the
separate client sampling experiment.

With [empty controller polling skipped](USB.md) the input block took
1,010 ticks per interrupt. Saving 367 ticks on each of about 33 IRQ0s
in a long gap amounts to roughly 0.046 ms at this clock. The PIT and
IOS clock reads and the USB port scan interval stayed unchanged.

A separate pair used the original profiler without gap or timer
sampling. The controller, game, profiler and ATIR3 files matched the
earlier pair. Both systems raced at 640×480×8 with no sound.

| Start | win98rw primary Unlocks/s | Windows 98 SE primary Unlocks/s | Difference |
|---|---:|---:|---:|
| +12 s | 14544 / 59.597 = 244.039 | 14605 / 59.290 = 246.332 | −0.93% |
| +80 s | 14607 / 59.867 = 243.991 | 14616 / 59.271 = 246.596 | −1.06% |

The earlier win98rw pair gave 243.891 and 243.981. The direct timing
shows less work per interrupt. The changes in overall throughput
(+0.06% and +0.004%) are too small to establish a game speedup from
one run per build.

#### ATIR3 startup and paired races

On the same Soltek PCI profile, we used the ATIR3 8 bpp desktop,
`W98RW_W16PTR=16` (the switch has since been removed, see
[NE fixups of types 11 and 13](cleanroom/win16-display.md#ne-fixups-of-types-11-and-13)),
`W98RW_DDRAW_WC=0` and `W98RW_DDHAL=1`.
We requested 640×480×16 before W32RUN. The game, profiler and both
ATIR3 files matched across the disks by SHA-256. The controller
matched within each pair. For #322 the controller also logged when
it woke after Sleep(5000) and which window had focus. It slept for
160 s after selecting START, with no further input or polling during
the race. Neither win98rw run in the table used the loader's `/T`.
There was no sound card and both guests had `W98RW_PCSPK=0`.
Both menus ran at 16 bpp. Both races ran at **640×480×8**, pitch 640.
The two windows below measure primary Unlocks per guest second in
one race per system for each pair.

| Build | Start | win98rw | Windows 98 SE | Difference |
|---|---|---:|---:|---:|
| #318 | +12 s | 14589 / 59.781 = 244.041 | 14607 / 59.290 = 246.365 | −0.94% |
| #318 | +80 s | 14616 / 59.851 = 244.206 | 14616 / 59.270 = 246.600 | −0.97% |
| #322 | +12 s | 14598 / 59.771 = 244.232 | 14606 / 59.291 = 246.344 | −0.86% |
| #322 | +80 s | 14607 / 59.820 = 244.183 | 14616 / 59.271 = 246.596 | −0.98% |

On #322 the measured Lock and Unlock calls together took 0.101% of
guest ticks in both windows, versus 0.388% and 0.315% on Windows 98 SE.
The time saved inside those calls did not offset the longer time
between calls. The difference from #318 is too small to establish a
speedup, especially with different controller builds between pairs.

Startup varied considerably with the original controller on #322.
CreateProcess succeeded. The first run reached the 590 s host limit without a
profiler sample. A second run detected the 16 bpp menu 522.002 guest
seconds after launch and reached the 680 s host limit before selecting
START. A third run reached the 1,200 s host limit without a sample.
With the #318 kernel and #322 W16HOST the controller saw the menu after
176.684 guest seconds. Those delays precede both measurement windows.

In the #322 pair, the controller's first log entry after Sleep(5000)
came 13.897 s after the launch entry on win98rw and 5.011 s after it
on Windows 98 SE. Both games had the foreground window. The controller
detected the 16 bpp menu after 18.433 s and 6.014 s respectively.
These timestamps include time spent logging and scheduling.

In a separate #322 run using the original controller and `/T`, the
menu appeared after 5.016 guest seconds. This mode also enables a
memory self-test and VMM tracing. That run measured
244.004 and 243.960 primary Unlocks/s. A successful run with `/T`
does not establish that the startup delay is fixed.

#### Zero-time alertable sleep

Four more boots used the same #322 libraries, ATIR3 files, game,
profiler and controller with wake logging. Only the kernel changed.
All times are guest seconds since the controller logged a successful
CreateProcess. The controller sleeps for 5 s before checking the menu.

| Kernel in boot order | After Sleep(5000) | First 16 bpp menu |
|---|---:|---:|
| #319 | 11.975 | 15.090 |
| #322 | 5.933 | 11.837 |
| #322 | 13.897 | 18.433 |
| #319 | 44.930 | 55.174 |

During the delay IRQ0 repeatedly found the main thread returning
from the clock service (401h) to KERNEL32. The timer does not switch
threads inside a system DLL. A higher-priority game thread was ready
and the controller's wake time had passed. Diagnostic builds identified
both clock reads in `SleepEx(0, TRUE)`. With no APC queued, this call
used to check the elapsed time and return without yielding.

After [checking the APC queue](testing/win32.md), the zero-time call
now yields like Sleep(0). With the #322 kernel and the same controller,
the wake and menu times were 5.004 and 5.030 s. The original controller
detected the menu after 5.021, 5.024 and 5.021 s on three fresh boots.
The last boot continued through the race. All used normal loader settings.

The Windows 98 SE comparison here reuses the run with the original
controller from the #322 tests. Its controller, game, profiler and
ATIR3 files matched the new race by SHA-256. Both raced at 640×480×8.

| Start | win98rw primary Unlocks/s | Windows 98 SE primary Unlocks/s | Difference |
|---|---:|---:|---:|
| +12 s | 14598 / 59.792 = 244.146 | 14605 / 59.290 = 246.332 | −0.89% |
| +80 s | 14607 / 59.839 = 244.105 | 14616 / 59.272 = 246.592 | −1.01% |

The change got the game to the menu by the first check. Race
throughput stayed within the spread of the earlier runs.

### NFS II SE started from a slow disk

System disk with the game in `[Startup]`, P-MMX profile, 32 MiB, QEMU 8.2.2
with `-icount shift=3`, four at a time on a host with four cores. The disk came from
[faultdisk.py](../scripts/faultdisk.py) with 8 ms a seek and 6000 KiB/s. A start counts
when the first video plays.

| Kernel | Clock | Starts | Disk gave up | Crash in a system program | Stopped |
|---|---|---:|---:|---:|---:|
| before the channel reset | `sleep=off` | 6 | 3 | 1 | 2 |
| with it | `sleep=off` | 42 | 0 | 0 | 6 |
| with it | default | 16 | 0 | 0 | 0 |

Before, 10 s of guest time passed while the host read a few sectors. The kernel gave the read
up, so a page of a program could not be read (C0000006), and the drive kept the old command
([disk.md](cleanroom/disk.md#2-ata-disks-atac)). The stops left with `sleep=off` are the game's own
100 ms limit for its first timer tick. One of the 16 starts with the default clock ended in
NFS2SEN.EXE itself (4865DF, reading address 94h): it checks a pointer and
reads it again in the next instruction, and another of its threads can clear it between
the two. The same starts on Windows 98 SE were not counted.

## Where the time goes (profiling)

    scripts/qprof.sh pentium 5,7 30     # profile, phases, number of lines

`QPROF_START=1` counts from power-on, the idle system included (as phase 1).
[`scripts/codeorder.sh`](../scripts/codeorder.sh) makes the DLLs'
[lists of functions](#the-desktops-code-on-fewer-pages) from such runs.

`scripts/qprof.sh` boots `build/bench.img` on one profile under `-icount`
with the QEMU plugin [`tools/qprof`](../tools/qprof/qprof.c), which counts
executed instructions by address, and prints the busiest functions in
each phase. The probe marks the phases itself (`PHASE(n)` in W32PROBE:
`MOV EAX, 4D5250xxh`): 1 idle, 2 program start, 3 programs with a window,
4 FM.EXE, 5 window, 6 PostMessage, 7 SendMessage, 8 to 12 the file calls
(open, list, small file, write 256 KB, read it); phases 2 to 4 and 8 to
12 mark the last of three rounds, the one like the best that is reported, and
phase 4 ends when FM.EXE is ready. Symbols come from
unstripped copies of the DLLs and EXEs, built with the same Makefile
commands without `-s`, and from `build/kernel.elf`. The numbers are exact
and identical from run to run. Needs QEMU with plugins and its
`qemu-plugin.h` (`QEMU_PLUGIN_H=directory`), and glib.

## On a real laptop

`W32PROBE` and the profiles above count instructions. What a user sees on a
laptop also depends on its processor, video chip and drive, so there is a
program to run by hand, first in the laptop's own Windows and then in
win98rw: [`W98BENCH.EXE`](../tools/w98bench/w98bench.c), and
`W98BNCHX.EXE`, the same with DirectDraw in full screen at the end. On the
system disk both are in `C:\TESTS`.

1. Copy the programs to a folder on the hard disk (the drive test needs up
   to 42 MB there; with less room it takes a smaller file and says so).
   Set the same size and number of colours of the screen on both systems
   (the comparison says when they differ). Connect the power supply, close
   other programs, start `W98BENCH.EXE` and
   press Start.
2. At the end the numbers fill a 640x480 screen, to be photographed. They
   are also in `WIN95.TXT`, `WIN98.TXT` or `WIN98RW.TXT` next to the
   program (`-2`, `-3`... for later runs; `W98BNCHX` adds an `X`:
   `WIN95X.TXT`). Take the file off the laptop before its drive is changed.
3. Put the file into the program's folder on the win98rw disk and run the
   program there: it adds pages with both systems side by side and writes
   `COMPARE.TXT` (`COMPAREX.TXT`).

A Windows 95 without DirectX has no DirectDraw: `W98BNCHX` says so and
gives the other numbers.

| Lines | What |
|---|---|
| `mem.` | memory the system has and what is in use (Windows fills free memory with its disk cache, which counts) |
| `cpu.`, `mem.copy`, `mem.fill`, `mem.read` | the processor and the memory: the same on both systems, or something slows one down (a cache that is off, for example). `cpu.system`: what the resting system takes from a busy program |
| `run.`, `thr.`, `mem.alloc`, `mem.heap`, `clk.ask`, `clk.sleep` | programs, threads, memory calls, the clock |
| `win.`, `msg.` | windows, controls, messages |
| `gdi.` | drawing on the screen through GDI |
| `file.` | files that are in the disk cache |
| `disk.` | the drive: a file larger than the memory (24 MB with 20 MB), written, read, read in random places; `disk.left` and `disk.with`: how much processor a program keeps while another one reads, and how much that one reads. Compare them only when both systems ran from the same drive: a CF card against the laptop's hard disk says nothing about the systems |
| `dd.` | DirectDraw at 640x480 with 256 colours, frames per second |
| `clk.count`, `clk.tick` | the system's clocks against the CMOS clock over the whole run. Far from 100 % the system loses time, and its other numbers are wrong by as much |

A time is the median of three rounds of at least 0.3 s each. The clock is
`QueryPerformanceCounter`: the 486 of the Libretto 20CT has no time stamp
counter. Every line is on the disk before the next test starts, so after a
hang the file shows how far it got.

### Text and waking a thread on the 486

In QEMU's 486 with 20 MB W98BENCH was slower on win98rw than on Windows
98 SE in a few lines: text (`gdi.text`, `gdi.arial`), waking another thread
(`thr.switch`) and the clock (`clk.ask`). `LAPPROBE`
([source](../tools/diskbg/lapprobe.c)) has each of them alone, in
microseconds at 32 ns an instruction (`PROBE=LAPPROBE scripts/wndgap.sh`,
half a minute, the same numbers every time; on SE from StartUp):

| | before | now | Windows 98 SE |
|---|---:|---:|---:|
| `wake`: SetEvent, another thread answers with SetEvent | 257.6 | 127.0 | 116.5 |
| `own-event`: SetEvent and a wait for the same event | 32.8 | 10.7 | 27.1 |
| `counter`: QueryPerformanceCounter | 20.2 | 4.5 | 5.3 |
| `ticks`: GetTickCount | 19.9 | 4.1 | 0.3 |
| `text-fixed`: a line of 62 characters, ANSI_FIXED_FONT | 421 | 193 | 184 |
| `text-arial`: the same in Arial, 13 pixels | 444 | 220 | 213 |
| `text-gui`: the same in DEFAULT_GUI_FONT | 400 | 186 | 184 |
| the same three without the background | 397, 420, 377 | 191, 219, 184 | 182, 210, 181 |
| `text-ok`: two characters | 68.6 | 64.4 | 32.5 |

- **The clock.** Every `GetTickCount` and `QueryPerformanceCounter` was a call
  into the kernel, 600 instructions, and so were the clock reads inside
  waits: 4 of the 11 kernel calls of one `wake`. The kernel's count of timer
  periods is now on the hint page (`struct w98rw_clock`,
  [clock.h](../common/vendor/clock.h)), and KERNEL32 reads the timer chip
  itself, with interrupts off for three port accesses. While the PC speaker
  plays samples the timer has another period: KERNEL32 asks the kernel
  then. The counter can start over a moment before its interrupt comes; a
  first version then went back by a period in about one of 60 loops of
  half a second on a busy host. Now the time stands still until the
  interrupt (W32TEST 162).
- **Waits.** A wait without a time limit does not read the clock, nor does the
  kernel for the slices in which KERNEL32 looks at a long wait again
  (`W98RW_WAIT_ABOUT`). `SetEvent` for a thread of the same priority that is
  not due yet does not ask for a switch that would not happen. The calls
  with which threads wait, wake and yield have a short way through the
  kernel's trap handler (`dpmi_thread_call`).
- **Text.** Four fifths of the time went into single characters: for every row
  of each the processor read two dwords from the video memory, changed the
  pixels and wrote them back. Now a string is put together with a bit for a
  pixel, and [the chip gives it its colours](directx/hal.md#text). In QEMU
  the chip's own work takes no time, as with SE's driver, which has the
  chip do it too.
- **Without a chip** (`W98RW_ACCEL=0`) a line with its background takes 468, 447
  and 336 us (before: 479, 486, 426), but the video memory is no longer read,
  which on a real card costs more than any of these instructions.
  This model does not show that.
- **More for a busy program:** a program that looks at the clock all the time next to
  another one now computes 93% of the time where it was 79% (LOWPRIO's
  `share` and `busy`); how they share is unchanged.
- The pixels are the same: STRINGS ([strings.c](../tests/strings.c)), 600 random
  strings on the screen at 8, 16, 24 bits, with the chip, with the older chips' subset
  and without, and on bitmaps.
- `GetTickCount` reads the chip; SE has a counter in memory, and it shows:
  on SE's idle desktop the value goes on in steps of 5 ms, and in steps of 1 ms only after
  `timeBeginPeriod(1)`. Ours always has steps of 1 ms. This stays: programs
  time their frames with it. After `timeBeginPeriod(1)` ours comes from memory too.

What was still behind then, the same way:

| | before | now | Windows 98 SE |
|---|---:|---:|---:|
| `picture`: an 8-bit DIB of 320x200 with its own colours, SetDIBitsToDevice | 11.8 ms | 6.2 ms | 7.4 ms |
| `zoom`: the same twice as large, StretchDIBits | 22.6 ms | 16.9 ms | not measured |
| `scroll`: BitBlt from the screen to the screen, 640x464 | 42 us | 24 us | 26 us |
| `text-ok`: two characters | 64.4 us | 39.4 us | 32.5 us |
| a line of 62 characters: fixed, Arial, GUI font | 193, 220, 186 us | 176, 196, 166 us | 184, 213, 184 us |

- **8-bit pictures.** Every pixel goes through a table of 256 entries. GCC's
  loop takes 5.6 instructions a pixel; `map_16s`
  ([blit.inc](../w32/gdi32/draw/blit.inc)) puts the four bytes of a dword together in
  AL and AH and takes 2.5. The P2 build keeps the C loop: there a processor waits
  when it reads a register whose parts were written apart.
- **Scrolls.** A copy within the screen in one rectangle asks only what it needs
  (`blit_scroll`) and goes to the chip; the limits of the chip are checked once, not four times.
- **Short strings.** `text_plain` ([textrows.inc](../w32/gdi32/draw/textrows.inc))
  draws text that lies wholly in one visible rectangle, with no
  extra spacing, alignment or underline. All other text goes the way it went.
  A division for every call to the chip (40 clocks on a 486) is gone.
  What was left was mostly the chip's registers, two dozen port writes, and
  looking up the font and the colours.
- The pixels are the same: GUITEST 299 compares 500 random copies and pictures with an
  array, STRINGS the text; both also with `W98RW_ACCEL=0` and `compat`, at 16 and
  24 bits and with a display driver.

The rest of it ([#833](https://github.com/Ultrarr/win98rw/pull/833)), the same way:

| | before | now | Windows 98 SE |
|---|---:|---:|---:|
| `text-ok`: two characters | 39.5 us | 32.1 us | 32.5 us |
| a line of 62 characters: fixed, Arial, GUI font | 176, 196, 167 us | 172, 192, 163 us | 184, 213, 184 us |
| `counter`: QueryPerformanceCounter | 4.4 us | 2.7 us | 5.3 us |
| `ticks`: GetTickCount | 3.8 us | 2.3 us | 0.3 us |

- Text up to 32 pixels wide (`plain_short`) is put together in rows of the
  width the chip wants, on a small piece of stack, and copied in one go. The last
  text and background colour are remembered, and the chip's registers are
  written two at a time.
- The clock turns the chip's count into milliseconds with one multiplication
  instead of loops. Why `GetTickCount` stays behind SE is said above.
- STRINGS draws 300 more strings of one to six characters for this
  (50 with `/T`), with the chip, `W98RW_ACCEL=0` and `compat`.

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
