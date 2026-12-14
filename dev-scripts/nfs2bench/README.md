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
5. Prints unlocks of the primary surface per second over the last 60 s of
   game time. The game uses 16 bpp for the intro and menu, then switches
   to 8 bpp for the race. It can update the primary several times per
   frame. The counter cannot measure distinct frames displayed.

Numbers depend on the compilers: compare runs made with the same toolchain.
On 12.12.2026 with Ubuntu's GCC and QEMU 8.2: `main` 130, Windows 98 133.4.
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
