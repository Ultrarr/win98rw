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
checks; the run stays green (`BENCH_STRICT=1` fails it on a regression).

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
the fix of the window speed (2026-12-15, local QEMU 8.2.2). The numbers of the current code are in the summary of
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
and writing a large file by 1 to 4 %. Writing a large file is close because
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
| Quake II 3.24, `timedemo` of `demo1.dm2`, software renderer at 640x480 in 8 bpp, no sound card | – | 65.7 s, 10.5 fps | 66.4 s, 10.4 fps |
| Need for Speed II SE, intro video at 640x480 in 16 bpp: flips per second | – | 5.36 | 6.07 |
| Need for Speed II SE, a race from its start: unlocks of the primary surface per second, no sound card | – | 133.4 | 122.3 |
| the same with `W98RW_PCSPK=0` (silent, as Windows 98 is without a card) | – | 133.4 | 131.6 |
| the same with a Sound Blaster 16 | – | not measured | 125.2 |

Doom II is after #240 (a cache of each open file's cluster runs, no
desktop painting under a full-screen DOS VM, INT 33h from DPMI served in
the kernel; 452 real tics before). Quake II and the intro video were
measured on `main` after #233. The race is after #244 (the clock and the
sound interrupt counts read from the scheduler's hint page instead of
through calls into the kernel).

The race does not flip: it draws straight into the primary surface,
about 20 `Lock`/`Unlock` pairs a frame, so the measure is the primary's
unlocks per second over the last 60 s of game time, counted by a
`DDRAW.DLL` wrapper next to the game. With sound win98rw draws 6 to 8 %
less than Windows 98, silent 1 % less. Windows 98 without a sound card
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

## Where the time goes (profiling)

    scripts/qprof.sh pentium 5,7 30     # profile, phases, number of lines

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
