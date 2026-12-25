# Developer scripts: NFS II SE speed

Not part of the build, the tests or CI. Measures how fast Need for Speed II SE
(`NFS2SEN.EXE`, DirectX 5, IDirectDraw2, software rendering at 640x480)
races on the Pentium MMX profile, to compare a branch with `main` or
with Windows 98 ([BENCH.md](../../docs/BENCH.md#games)).

    bash dev-scripts/nfs2bench/nfs2bench.sh pr/268      # a PR, a branch, a commit
    bash dev-scripts/nfs2bench/nfs2bench.sh build/pmmx/system.img
    → 9b9ed4b: 130.2 primary unlocks/s over 59 s of game time

What it does, in about four minutes:

1. Clones this repository into `$WORK` (default `/tmp/nfs2bench`), checks out
   the ref and runs `make CPU=pmmx system`, unless it is given a ready
   Pentium MMX `system.img`.
2. Unpacks the game once (`NFS2_ZIP`, a zip of an installed `nfs2/` folder
   with `nfs2-registry.reg`; the game is not in the repository), points a
   copy of `NFS2SEN.EXE` at `DDRAP.DLL` instead of `DDRAW.DLL` and builds
   `DDRAP.DLL` from `ddrap.c`. DDRAP passes everything to our DDRAW and
   counts Flip, Blt and Unlock calls; once a second it writes the counts to
   port E9h (`FPSMARK t_ms flips blts unlocks primary_unlocks`).
3. Copies the image fresh for every run, adds the game, an autostart entry
   and `SET W98RW_PCSPK=0` (no sound, as Windows 98 without a card;
   `SOUND=1` keeps the PC speaker).
4. Boots QEMU (`pentium,mmx`, 32 MiB, `-icount shift=3,sleep=off`,
   `-vga cirrus`), `tostart.py` skips the intro and walks the menu to START
   by screenshots, then the race runs for 90 s (`RACE` or the 2nd argument).
   If the game stops at a black screen before the intro on a busy host, start it
   again: that is [`sleep=off`](../../docs/BENCH.md#nfs-ii-se-started-from-a-slow-disk), not the build.
5. Prints unlocks of the primary surface per second over the last 60 s of
   game time. The game uses 16 bpp for the intro and menu, then switches
   to 8 bpp for the race. It can update the primary several times per
   frame. The counter cannot measure distinct frames displayed.

Numbers depend on the compilers: compare runs made with the same toolchain.
On 12.12.2026 with Ubuntu's GCC and QEMU 8.2: `main` 130, Windows 98 133.4.
On 25.12.2026: `main` 131.1, Windows 98 134.0.
One run per monitor socket (`MON`); runs in parallel need their own `MON`
and `WORK`.

## Checking the two 86Box race windows

The standard QEMU command above keeps its original counters. For the
manual [86Box comparisons](../../docs/BENCH.md#nfs-ii-se-on-the-86box-gd5429)
build the optional profiler in this directory. For example, with a
32-bit MinGW toolchain targeting Windows 98 on a Pentium MMX:

    i686-w64-mingw32-gcc -O2 -march=i486 -shared -nostdlib -s \
        -DNFS2_PROFILE -DNFS2_TSC -Wl,--entry,_DllMain@12 \
        -Wl,--major-os-version,4 -Wl,--minor-os-version,0 -Wl,--subsystem,windows:4.0 \
        -o DDRAP.DLL ddrap.c ddrap.def -lwinmm -luuid -ldxguid -lkernel32 -luser32 -lmsvcrt

**Omit `-DNFS2_TSC` on the 486.** NFS2_PROFILE alone records counts
and surface properties with zero timing fields. NFS2_TSC also uses
RDTSC. Its 32-bit differences assume fewer than 2^32 ticks per sample.
Times include instrumentation and any interrupts during each call.

Use the same DLL on both guest disks next to a copy of NFS2SEN.EXE
prepared as in step 2. Start with no `C:\FPS.LOG` on each disk because
the wrapper appends to it. Select START and leave the car stationary
for at least 145 guest seconds after the first race sample. Stop the
game and copy the closed log to the host. Run with Python 3.8 or later:

    python3 race.py FPS.LOG
    python3 race.py --offset 12 FPS.LOG
    python3 -m unittest test_race

Each row of cumulative counters is followed by one COST row. After
the tag and matching timestamp in ms it contains elapsed ticks, primary
Locks, ticks spent in Lock, Unlock and between them, rectangular Locks,
errors, Blts, BltFasts, green mask, pitch, width, height, Lock address,
combined Lock flags and depth. The mask, address and flags are hex.
The surface fields describe the last successful primary Lock.

The first 640x480x8 sample with at least eight primary Locks sets the
origin. Each window begins at the first sample at or after its offset
(+12 or +80 s) and ends at the last sample within 60 s of that start.
The reader checks all complete intervals after the starting sample.
It rejects counter resets, missing pairs, changes to the primary address
or mode, partial Locks, errors, mismatched Lock and Unlock counts, Blts
and Flips. An incomplete second window requires explicitly selecting
the first. To determine who owns the primary on win98rw, compare the
Lock address to W98RW_DispInfo in the race and check W98RW_DISP_DRIVER.

### Time between primary updates

On a CPU with a time stamp counter, add `-DNFS2_GAPS` to the
`NFS2_PROFILE` and `NFS2_TSC` build above. Use the same profiler
on both disks and keep a control run with the original profiler.
The extra timestamp and longer log records can affect the result.
The command to read the log stays the same.

For every full primary Lock in a race window, the profiler measures
two intervals beginning at the previous primary Unlock.

1. From the return of the driver's Unlock through the wrapper's
   counter update and `tick()`, including any log I/O.
2. From that timestamp near the end of the wrapper to the next
   primary Lock. This includes the game, interrupts and any other
   system work during the interval.

The second interval goes into one of four buckets, split at 2^16,
2^20 and 2^22 guest ticks. An exact boundary starts the next bucket.
Each COST row gains four decimal pairs (count and total ticks in each
bucket, shortest first) followed by the first interval's total ticks.
The reader divides each total by **all** primary updates in the
window. Adding the four contributions gives the mean time between
leaving the wrapper and entering the next Lock.

The Lock that ends the gap determines the sample. A log write at the
end of one sample therefore counts toward the following sample. These
intervals and the original elapsed clock have slightly different
endpoints. Compare whole windows and avoid interpreting any bucket
as a frame count or a particular game function.

### Sampling the client during long gaps

Use a disposable single-CPU guest with a TSC and one game instance.
Build the DLL above with `-DNFS2_GAPS -DNFS2_SAMPLE` in addition to
`-DNFS2_PROFILE -DNFS2_TSC`. From this directory build the matching
test VxD with NASM, LLD and Python.

    nasm -f elf32 -o gapsamp.o gapsamp.asm
    ld.lld -m elf_i386 -q -T ../../tools/vxd.ld -e GAPSAMP_DDB -o gapsamp.elf gapsamp.o
    python3 ../../tools/mkvxd.py --dynamic gapsamp.elf GAPSAMP.VXD GAPSAMP

Place GAPSAMP.VXD in WINDOWS\SYSTEM on both test disks. The DLL
opens it at DirectDrawCreate and passes the client's code selector
and seven image ranges from Toolhelp. Set_Global_Time_Out requests
a callback every 2 ms. Each callback keeps the low TSC word and a
module number. It uses the VMM client frame only in the caller's VM
and compares the client IP numerically, without reading program code.
The driver cancels its timer on close. Neither file is part of the OS.

The wrapper drains up to 1,024 samples per report and counts only
those timestamped inside gaps of at least 2^22 ticks. Each COST row
gains eleven decimal values after the gap columns.

- Status, module mask (127 for all seven) and total callbacks.
- Counts in long gaps for other, game EXE, KERNEL32, USER32, GDI32,
  WINMM, DDRAW and DDRAP, in that order.

The reader rejects sampling errors, missing modules and lost data in
the selected window. An overflow during the intro clears at the next
report. Keep each race report shorter than 2^31 ticks for timestamp
comparisons. Other includes different selectors, V86, other VMs and
addresses outside these images. This is a histogram of saved client
locations at callback delivery. A callback may be delayed or follow
a thread switch. It cannot measure time in the kernel or identify a
particular game routine. Keep separate runs without the timer for
performance comparisons.

## Sound cost by part

`soundcost.sh` profiles one race window with the qprof plugin
(`tools/qprof`) and splits the window's instructions by component: the
game, DirectSound's mixer, WINMM and its device driver, the kernel's
IRQ 0 entry and PC speaker code, and the rest
([BENCH.md](../../docs/BENCH.md#sound-on-the-race), plan item F06).

    QEMU_PLUGIN_H=/dir/of/qemu-plugin.h bash dev-scripts/nfs2bench/soundcost.sh off   # control
    bash dev-scripts/nfs2bench/soundcost.sh spk      # PC speaker
    bash dev-scripts/nfs2bench/soundcost.sh sb16     # Sound Blaster 16
    bash dev-scripts/nfs2bench/soundcost.sh ac97     # AC'97

It uses `build/pmmx/system.img` (or the image given second) and relinks
the build's DLLs without `-s` for symbols, as `scripts/qprof.sh` does.
DDRAP is built with `-DNFS2_PROFILE -DNFS2_PHASE`: 20 s after the race
starts (`PHASE_SKIP`) it runs the plugin's phase marker and counts 60 s
of game time (`PHASE_LEN`), printing `PHASEMARK 1|0 t_ms unlocks` to
port E9h. `soundcost.py` reads the plugin's output and prints shares by
part, by source file and by function. Each setup takes about 6 minutes;
runs in parallel need their own `WORK`. The `-icount` counts are exact,
but the menu walk is by screenshots, so the window falls on a slightly
different part of the race each time.

Both scripts start QEMU with `-rtc ...,clock=vm`. With the PC speaker the
kernel keeps its clock to the RTC, and QEMU's RTC otherwise follows the
host: under the plugin, game time then ran ahead of guest time.
