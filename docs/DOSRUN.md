# DOS programs that need the whole machine

A DOS program that needs DPMI (a DOS/4GW, DOS/32A, PMODE/W, CauseWay
or DJGPP game) can be started from the desktop: from FM, the Start
menu's Run, or any Win32 program through `CreateProcess`. The desktop
goes out of memory, the program gets the machine as if it had been
started from plain DOS, and when it ends the desktop comes back as it
was: windows, programs, their memory and threads.

Why it is needed: the kernel's DPMI host takes one client, and while the
desktop runs that client is `W32RUN` with every Win32 program in it
(`kernel/dpmi.c`, [STRUCTURE.md](STRUCTURE.md#how-it-works)). A second
client would need its own descriptors, memory and interrupt vectors next
to the desktop's, and a game with IOPL 3 that programs the PIT, the PIC
and DMA directly next to a running desktop. Handing the machine over
avoids both, and the game runs as fast as it does from DOS.

## What happens

KERNEL32 runs DOS programs synchronously in VM 1 (`dos_exec` in
`w32/kernel32/api.c`): it sets text mode 3, calls INT 21h AX=4B00h
through the DPMI host and gives the screen back to USER32 afterwards.
Around that call it arms the handover (vendor API 320h). A program that
never asks for DPMI runs as before, with the desktop in memory.

When the program calls the DPMI entry point (INT 2Fh AX=1687h, then a
far call), the kernel (`dosrun_out` in `kernel/dpmi.c`):

1. writes the disk cache out (`kfs_flush`);
2. keeps the host's state of the desktop aside: the LDT, the
   protected-mode and real-mode vectors, the memory blocks, the address
   spaces, the threads with their FPU state, the real-mode call in
   progress (KERNEL32's INT 21h);
3. gives DOS back what the desktop changed: the real-mode vectors it
   hooked, its PSP's environment segment (a selector while it is a
   client); the IRQs ring-3 drivers took (`kdrv_suspend`) and the
   kernel's own PS/2 mouse driver (`input_suspend`) go back to the PIC and
   the program; the PIC masks, VM 1's virtual timer and the XMS handles
   in use are noted;
4. takes the page tables of the client range and of the shared area out
   of the page directory and walks the desktop's memory blocks: every
   page with contents is compressed with LZ4 (`kernel/lz4.c`) into the
   image and its frame freed; committed pages not yet touched give their
   promise back. Frame buffers and other physical maps stay mapped where
   they are, and so do the pinned buffers of bus masters (`kdrv.c`,
   40Dh). The page tables themselves stay in memory;
5. decides where the image goes (below), and starts the program as a new,
   clean client.

The program runs alone: it has the DPMI host, the free memory, the
interrupts and the ports. Its files go through the kernel's disk driver
as any DOS program's do.

When the real-mode call that started it returns (the program has ended,
and with it anything it ran), `dosrun_back`:

1. frees what the program left: its page tables and any XMS block it did
   not free (logged);
2. reads the image back (from memory, freeing its frames as it goes, or
   from the file, which is then deleted), puts each page into a fresh
   frame and the page tables back into the page directory;
3. puts back the desktop's vectors and environment selector, the PIC
   masks, VM 1's timer (and programs the PIT again), the IRQs of ring-3
   drivers, the kernel's mouse driver and the FPU state, and returns to
   KERNEL32's INT 21h call.

KERNEL32 then gives the screen back to USER32 as after any DOS program
(`W98RW_UserScreenRestored`: GDI sets the video mode again, the mouse
driver gets its ranges, every window is repainted).

## Where the image goes

The rule (Egor's, 2026-12-02): **with at least 20 MiB free, the image
stays in memory; with less, it goes to disk.** "Free" is the memory the
program can have: free frames with the desktop's pages released and the
image held in memory (`mm_free_frames`, what the DPMI host and XMS hand
out). On a 32 MiB machine the image stays in memory (about 28 MiB are
free for the program); on the 20 MiB Libretto 20CT it goes to disk and
the program gets about 17.5 MiB instead of 15.5.

On disk the image is the hidden file `DOSRUN.SWP` in the Windows
directory, or at the root of the kernel's first drive when the Windows
directory is not on one of its drives. It is written through the disk
cache and flushed, its sectors are the first the cache gives up, and it
is deleted when the desktop is back. If it cannot be written (a full
disk), the image stays in memory and the handover goes on. With
`SET W98RW_DISK=BIOS` the kernel has no drive of its own and the image
always stays in memory.

The image is a series of records, one per page: a 16-bit length, then
that many bytes of an LZ4 block; 0 means a page of zeros, FFFFh the page
as it is (when LZ4 does not make it smaller than 4000 bytes). In memory
it is a chain of frames, 4092 bytes of image and a link each.

`SET W98RW_DOSRUN=RAM` or `DISK` (read by KERNEL32 when it starts the
program) forces where the image goes; `OFF` turns the handover off: a
DOS program then gets no DPMI while the desktop runs, as before.

## Vendor API

| Function | What it does |
|---|---|
| 320h | arms the handover for the next real-mode call (EBX bit 0 on, 0 off; bit 1 image always in memory, bit 2 always on disk; ECX the free memory in KiB below which the image goes to disk, 0 = 20 MiB; DS:ESI the file's full path on one of the kernel's drives, 0 = none) |
| 321h | DS:ESI = 32 bytes: what the last handover did: flags (1 it happened, 2 the image was on disk, 4 the file failed, it stayed in memory), the switch out and back in microseconds, the desktop's memory and its image in KiB, the memory free for the program in KiB, handovers since boot, XMS memory in KiB the program left |

KERNEL32 exports `W98RW_DosRunInfo(DWORD info[8])` with 321h's answer.

## Limits

- DOS windows (VMs 2-8) must be closed: with another VM running, the
  program gets no DPMI, as before (the other VMs would share DOS and the
  screen with it).
- Only programs KERNEL32 starts get the machine; DPMI inside a DOS window
  is still not there ([PLAN.md](PLAN.md)).
- A sound that is playing when the program starts is not resumed
  afterwards: the program reprograms the card, and the stream that was
  playing has to be started again.
- A program that ends by leaving itself resident with protected-mode code
  (a DPMI TSR) is not supported: the desktop comes back when the call
  returns, and the host is the desktop's again.
- If the machine is switched off while the program runs, the desktop is
  lost, as with any program; a `DOSRUN.SWP` left on the disk is
  overwritten the next time.

## Measured

`scripts/dosrun-measure.sh` boots the benchmark disk into the shell with
FM running, as a user would have it, with the deterministic clock of the
benchmarks ([BENCH.md](BENCH.md)), and lets `DRUNTEST /M` start the
32-bit DPMI test program `DPMITEST.COM` three times: where the rule puts
the image, on disk, in memory. The switch times are the kernel's own
(321h), without the screen's mode changes. 2026-12-02, QEMU 8.2:

The desktop (shell, FM, DRUNTEST's window) held 1,644 KiB; its image
was 401 KiB of LZ4.

| Profile | Image | Out | Back | Free for the program | CreateProcess in all |
|---|---|---|---|---|---|
| 486, 20 MiB (rule: disk) | on disk | 131 ms | 384 ms | 17,728 KiB | 783 ms |
| 486, 20 MiB | in memory | 51 ms | 24 ms | 17,324 KiB | 332 ms |
| Pentium MMX, 32 MiB (rule: memory) | in memory | 54 ms | 6 ms | 29,688 KiB | 242 ms |
| Pentium MMX, 32 MiB | on disk | 88 ms | 87 ms | 29,680 KiB | 344 ms |

"In all" is the whole `CreateProcess` of DPMITEST: text mode, the
program itself, the graphics mode and the repaint afterwards. The disk
times are QEMU's IDE disk in PIO mode; a CF card in a laptop's IDE
adapter takes about as long or longer. Going out costs more than coming
back in memory because compressing is slower than decompressing; most
of it is the 50 ms of LZ4 on the 1.6 MiB.

The automatic test is `DRUNTEST /T` in `test.img` (all three profiles):
a window, a second thread and 3 MiB of memory (random, text, zeros) on
the desktop; the three handovers must happen, DPMITEST must pass, the
memory must read the same afterwards, the window and the thread must be
there, the free memory as before (give or take the disk cache); a DOS
program without DPMI must run without a handover, and with
`W98RW_DOSRUN=OFF` DPMITEST must get no DPMI.
