# Swap file

When programs ask for more memory than the machine has, win98rw writes
pages that have not been used lately to a swap file and gives their
memory to the request, as Windows 98 does with `WIN386.SWP`. A page in
the file comes back the next time it is touched. The kernel's part is
`kernel/swap.c`, with the page table side in `kernel/mm.c` and the choice
of pages in `kernel/dpmi.c`.

On the 486 with 20 MiB this is the difference between a program that
fails to start and one that runs: `SWAPTEST` commits 31 MiB there and
gets every byte back. A machine that never runs short pays nothing: the
file is made the first time it is needed, and no page goes out before
the free memory is nearly gone.

## Settings

On the **win98rw Settings** page of the Control Panel
([SETTINGS.md](SETTINGS.md)), read when win98rw starts:

| Name | Values | What it does |
|---|---|---|
| `SWAP` | `ON` (default), `OFF` | `OFF`: no swap file; a program gets only the free memory |
| `SWAPSIZE` | 1–1024 MiB, default 32 | the file's size. Never more than half of the drive's free room (plus the file's own size when it is there from an earlier start) |
| `SWAPFILE` | a full path (Advanced) | where the file is; default `C:\pagefile.swap` (a long name; the kernel makes it with its 8.3 alias, `PAGEFI~1.SWA` or the like). It must be on a FAT drive of an IDE disk the kernel drives (not a USB disk, not with `DISK=BIOS`) |

## The file

- Made (or opened) the first time a program's request goes past the free
  memory; hidden and system; its clusters are allocated in the FAT but
  not written, so making a 32 MiB file takes a few FAT sectors and about
  20 ms.
- Kept when win98rw stops, and opened again (with its size adjusted to
  the setting) the next time it is needed.
- Its sectors are found once from the FAT as runs of the disk (at most
  256 runs) and read and written straight on the ATA disk, past the disk
  cache, which keeps none of them. A defragmenter must not move it while
  win98rw runs (the kernel does not page out while a DOS program holds
  the volume lock, but pages already out are read from where they were).
- Slots of 4 KiB; a page in the file keeps its slot number in its page
  table entry (not present, bit 6 set, the slot in bits 12–31, the
  permission and caching bits as they were). Free slots are a bitmap
  (1 KiB for 32 MiB). A page that comes back frees its slot.

## Which memory pages out

The memory of the desktop's DPMI client (the system VM's `W32RUN`: every
Win32 process's private memory, the shared arena with the system DLLs,
heaps and stacks). Never:

- the kernel's memory, page tables, VxDs' pages, XMS;
- VM 1's first megabyte, and the memory of the DOS windows' DPMI clients;
- physical maps (a frame buffer) and bus master buffers (`kdrv.c`'s
  pinned blocks);
- a page whose physical address was given out (`mm_lin2phys`: the VxDs'
  DMA services, WDM drivers, the vendor API's address query) or that was
  locked (DPMI 0600h, a VxD's `_LinPageLock`): such a page is marked
  (`PTE_PIN`, a bit of the present entry) and stays for good; unlocking
  does not take the mark away (our choice: a lock count per page would
  cost a table for a case that is rare here);
- pages the kernel is working on for a program: a buffer it checked
  (`mm_user_ok`) or a disk transfer into a program's buffer (`disk_rw`
  brings the pages in first, `mm_user_hold`) stay until the kernel is
  next entered from a program (`mm_pins_clear` in `cpu.c`).

The choice is the clock: a hand goes round the system client's blocks a
page at a time. A page whose accessed bit is set gets the bit cleared and
is passed over once; the first page without it goes. Pages go out in
batches of up to 16, copied to a 64 KiB buffer and written with one disk
request for each run of slots that follow each other; the page table
entries change only once the write is done. A page comes back alone, read
straight into its new frame.

## When

- **Committing** memory (DPMI 0501h/0504h, the vendor API's 304h/305h,
  so `VirtualAlloc`, heaps, images) only promises it, as before (mm.c's
  count of promised frames). With the file, the promises may go as far as
  the free frames and the file's free slots together; the file is made
  when a commit first needs it.
- **A page fault** (the first touch of a promised page, a page of the file
  touched) that finds 48 frames or fewer free pages out first, until 64
  are free.
- **The kernel's own allocations** never wait for the disk: when promises
  rest on the file they stop 16 frames short of the end instead, leaving
  those for the faults that page out.

A page fault that needs the disk while the kernel itself is waiting for
the disk (a page of the file touched by the IDE driver's own copy) cannot
be served: that is why disk transfers bring their buffers in first.

## What programs see

- DPMI 0500h: the largest free block and the pages that can be allocated
  count the file's free room; offset 20h is the file's size in pages, 24h
  (ours) its free pages.
- `GlobalMemoryStatus`: `dwTotalPageFile` and `dwAvailPageFile` are the
  memory plus the file, the free memory plus the file's room (what a
  program can commit), as Windows 98 reports them. `dwAvailPhys` stays
  the free memory.

## Interplay

- **Unloading the desktop for DOS programs** ([DOSRUN.md](DOSRUN.md)):
  while the desktop is out, nothing pages out and the file backs no
  promises. A handover is refused (the program runs in VM 1 as without
  it) while any of the desktop's pages are in the file or its promises
  rest on it.
- **Program images** are still read whole when loaded; their pages go to
  the file like any other memory.

## Cost

Without memory pressure nothing changes: no file, no disk access, one
check of the free frames per page fault. `make bench` on the 486 build
(486, 20 MiB) against the commit before: every row within the run-to-run
noise; the kernel image is 7 KiB larger (`swap.c` and the page table
side), the memory used at the desktop the same.

Under pressure, on QEMU (no `-icount`): `SWAPTEST` commits 23 to 31 MiB
on the 486 with 20 MiB and writes and reads every page twice in 1.3 to
7 s; 35 to 43 MiB on the Pentium MMX with 32 MiB in 2.4 to 11 s (how
much depends on what the desktop holds then).

## Tests

`SWAPTEST` (`tests/swaptest.c`, in the main run on every profile): the
swap file is reported; the program commits the free memory and half of
the file's room, writes and checks every page twice; writes a file from
paged-out memory and reads it back into paged-out memory; a second
process takes most of the memory while the first one waits (its pages go
out while its address space is not the running one); everything is freed.
The run's `fsck.fat` checks the drive with the file on it.
