# Developer scripts: NFS II SE speed

Not part of the build, the tests or CI. Measures how fast Need for Speed II SE
(`NFS2SEN.EXE`, DirectX 5, IDirectDraw2, software rendering at 640x480 in
16 bpp) races on the Pentium MMX profile, to compare a branch with `main` or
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
   game time. The race draws by Lock/Unlock of the primary (about 20 per
   frame), so this is the frame rate times about 20.

Numbers depend on the compilers: compare runs made with the same toolchain.
On 12.12.2026 with Ubuntu's GCC and QEMU 8.2: `main` 130, Windows 98 133.4.
One run per monitor socket (`MON`); runs in parallel need their own `MON`
and `WORK`.
