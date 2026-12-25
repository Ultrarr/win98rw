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
| `SWAPGROW` | `ON` (default), `OFF` | the file grows when programs commit more than memory and the file hold together ([Growing](#growing)); `OFF`: it stays at `SWAPSIZE` |
| `SWAPFILE` | a full path (Advanced) | where the file is; default `C:\pagefile.swap` (a long name; the kernel makes it with its 8.3 alias, `PAGEFI~1.SWA` or the like). It must be on a FAT drive of an IDE disk the kernel drives (not a USB disk, not with `DISK=BIOS`) |

## The file

- The kernel checks the drive before creating even a long name or changing
  the file's size. An unsupported drive leaves the file untouched and
  disables paging to disk for this boot. Use a dedicated file on a
  supported drive, since its old contents can be lost.
- Made (or opened) the first time a program's request goes past the free
  memory; hidden and system; its clusters are allocated in the FAT but
  not written, so making a 32 MiB file takes a few FAT sectors and about
  20 ms.
- Kept when win98rw stops, and opened again (with its size adjusted to
  the setting) the next time it is needed.
- Its sectors are found once from the FAT as runs of the disk (at most
  1024 runs) and read and written straight on the ATA disk, past the disk
  cache, which keeps none of them. A defragmenter must not move it while
  win98rw runs (the kernel does not page out while a DOS program holds
  the volume lock, but pages already out are read from where they were).
- Slots of 4 KiB; a page in the file keeps its slot number in its page
  table entry (not present, bit 6 set, the slot in bits 12–31, the
  permission and caching bits as they were). Free slots are a bitmap
  (1 KiB for 32 MiB). A page that comes back frees its slot.

## Growing

With `SWAPGROW` on (the default), a commit that memory and the file
cannot promise (`VirtualAlloc`, DPMI 0501h/0503h, the vendor commit 305h)
makes the file larger before it fails, as Windows 98 grows `WIN386.SWP`:

- by what is missing, at least 8 MiB at a time, rounded to 1 MiB;
- never past half of the drive's room (its free room plus the file
  itself) and never past 1024 MiB; a request that even that would not
  cover fails at once, without growing the file;
- the new clusters are allocated after the old ones in the FAT (the old
  runs stay where they are, so pages already out stay valid), at most
  1024 runs in all;
- the file does not shrink while win98rw runs; the next start opens it
  again at `SWAPSIZE`.

A program's own request grows the file while the others run (`grow_part`,
vendor API 32Ah, [below](#when)), in three steps:

1. The file gets its clusters, 4 MiB at a time. The FAT's sectors for it
   are read in the background.
2. Everything changed on the volume goes to the disk, also in the
   background: the cache may still hold changes of a deleted file whose
   clusters these were, and written later they would destroy pages.
3. Only then do the new clusters become slots, and the memory is promised.

A program that is ended between two steps leaves nothing half done: the
kernel remembers how many clusters the file has, and the next request
goes on from there. After a refusal (the disk is full) small requests do not try
again for 2 s. A request that cannot wait grows the file in one piece: the DPMI
calls 0501h/0503h and a system DLL's own. Then the 8 MiB step
stops the others for about 45 ms on a 486 with an old disk. [Measurements](BENCH.md#a-swap-file-that-grows).

The kernel's log has a line for each time the file grew.

Free memory that the disk cache has [borrowed](cleanroom/disk.md#3-the-cache-bcachec)
for changes comes back before the file grows or a page goes out.

When nothing more can be promised, the request fails: `VirtualAlloc`
returns NULL, a program whose image does not fit is not started
(`CreateProcess` fails with `ERROR_NOT_ENOUGH_MEMORY`), and the shell
says so in a message box naming the program. A program that is already
running never loses pages it was promised.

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
request for each run of slots that follow each other (`slot_run` looks for 16 of them together); the page table
entries change only once the write is done. A page comes back alone, read
straight into its new frame.

## When

- **Committing** memory (DPMI 0501h/0504h, the vendor API's 304h/305h,
  so `VirtualAlloc`, heaps, images) only promises it, as before (mm.c's
  count of promised frames). With the file, the promises may go as far as
  the free frames and the file's free slots together; the file is made
  when a commit first needs it. Counting the drive's free clusters and
  taking those of the file held every program up for 0.23 s on a 486 with a
  21 MiB file. A program's own request for 64 KiB or more therefore makes it in parts
  (`swap_prepare_part`, vendor API 32Ah: 15 ms of counting, 4 MiB of the
  file), and the others run in between. They also run while the disk brings the FAT's sectors for a part and while it takes the
  changes at the end: the caller waits [outside the kernel](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others).
  With less than 512 KiB left to promise and no file yet, or one that may grow, every request of the program does so, however
  small (`swap_timer`, a bit on the hint page), since any of them may be the one that needs the file. So do
  the calls of GDI32, DDRAW and MSVCRT that make bitmaps, surfaces and heap blocks for the program (`room_ahead`),
  mappings, threads and programs that start. The system's other requests still do it in one piece.
- **A page fault** (the first touch of a promised page, a page of the file
  touched) that finds 48 frames or fewer free pages out first, until 64
  are free. The timer cannot switch threads while the kernel does that, so a
  program that touches one page after another kept the CPU for many
  quanta. When its fault is served and the quantum is over, the next thread
  runs (`dpmi_fault_turn`). Inside a system DLL nobody can be switched. A tick that
  comes while the kernel waits for the disk there notes that the thread owes a turn
  (`dpmi_kernel_tick`), and the DLL gives it [at the end of its call](STRUCTURE.md)
  or between the parts of a drawing call.
- **A window's message** that needs code nobody used for a while reads one page after another inside the
  system DLLs. The kernel notes them for the message's window and number (`cold.c`), and the next time
  USER32's `DispatchMessage` has them read at its start, where others may run (vendor API 32Dh). Not
  for keys and the mouse. [Results](BENCH.md#the-taskbars-clock-with-all-memory-taken).
- **The kernel's own allocations** never wait for the disk: when promises
  rest on the file they stop 16 frames short of the end instead, leaving
  those for the faults that page out.

A page fault that needs the disk while the kernel itself is waiting for
the disk (a page of the file touched by the IDE driver's own copy) cannot
be served: that is why disk transfers bring their buffers in first.

## What programs see

- DPMI 0500h: the largest free block and the pages that can be allocated
  count the file's free room; offset 20h is the file's size in pages, 24h
  (ours) its free pages, 28h (ours) the pages read from programs' files
  since the start, 2Ch (ours) the unwritten pages of files given up
  instead of written to the swap file.
- `GlobalMemoryStatus` (vendor API 32Ch), as Windows 98 SE fills it:
  - `dwTotalPageFile`: the memory plus the file **at the size it may grow
    to**, not its present size. Windows 98 SE lets the file take all of the
    drive's free room; here it is half of it, at most 1 GiB, or the set size
    with `SWAPGROW=OFF`. Installers compare this with a minimum
    (LEGO Rock Raiders: 100 MB).
  - `dwAvailPageFile`: that less everything committed, touched or not.
  - `dwAvailPhys`: the free memory; committing alone does not change it.
  - `dwAvailVirtual`: the program's address space below 2 GiB that is
    neither reserved nor committed.

  | 64 MiB of memory, 1.1 GiB free on C: | total | available | with 40 MiB committed | address space |
  |---|---|---|---|---|
  | Windows 98 SE | 1075 MiB | 1068 MiB | 1028 MiB | 2040 MiB |
  | win98rw | 655 MiB | 647 MiB | 607 MiB | 2040 MiB |

  Neither page file value goes above 2 GiB (our choice: programs of the time
  compare them as signed numbers). A drive that does not say how many
  clusters are free has them counted once, 15 ms at a time with the others
  running in between, when a program's own code asks. A system DLL that asks
  before that gets the file's present size.

## Interplay

- **Unloading the desktop for DOS programs** ([DOSRUN.md](DOSRUN.md)):
  while the desktop is out, nothing pages out and the file backs no
  promises. A handover is refused (the program runs in VM 1 as without
  it) while any of the desktop's pages are in the file or its promises
  rest on it.
- **Program images** and views of file mappings: their pages come from
  their files (next section); only the pages that were written go to the
  swap file.

## Pages of files

A program's code and data and the views of a file mapping are read from
their files when they are first touched, not when the program starts,
as Windows 98's pager does for PE images. The kernel's part is
`kernel/fmap.c`, the loader's `w32/kernel32/pe.c` (`paged`), the file
mappings' `w32/kernel32/mapping.c`.

- **Loading.** KERNEL32 commits the image's memory as before (so a
  program that does not fit still fails to start, at the same point), then
  hands the headers' page and each section's pages to the kernel with the
  place and size of the section's data in the file (vendor API 306h). The
  pages stay committed (their frames promised) but are not read: each
  page table entry names a segment of the file (not present, bit 8 set,
  the segment in bits 12-31). Pages past a section's data read as zero.
- **The first touch** reads the page through the disk cache. A miss reads
  the 32 KiB that follow it on the disk too, so the next pages of a
  section are in the cache when they are touched: one disk request where
  the loader made one before, but only for what is used.
- **Clean pages.** A page that was read and not written (its dirty bit
  clear) is a copy of the file. When the swap file makes room, such a
  page is not written: its frame is freed and the entry is the file's
  again, to be read on the next touch. A written page (relocations,
  imports, data) goes to the swap file like any other. Without a swap
  file nothing is given up: the pages keep their frames, as before.
- **Watched pages.** `GetWriteWatch` uses the same dirty bit. A page
  that leaves its frame with the bit clear keeps that in its entry
  (`PTE_CLEAN`) and comes back with the bit clear.
- **Which files.** Files on the kernel's FAT drives (IDE disks, USB
  disks), on [FAT drives through IOS](cleanroom/fatfsd.md) and on
  [CD-ROMs](#pages-from-a-cd-rom) that the kernel's own drivers read.
  A program with sections not on 4 KiB boundaries is read whole as before,
  and so is everything on [other drives](#drives-that-stay-read-whole), except
  the views of files on the fixed disks of a VxD's file system.
- **Through IOS or a VxD** a page is read while everybody waits, and never
  when memory has to be found: clean pages go to the swap file, as a
  CD's do.
- **A page with a [locked byte](testing/win32.md#locked-byte-ranges)** in a view is not
  read: touching it is an in-page error, and the rest of the view works.
- **The file is not written** while a program's pages come from it: an
  open for writing gets `ERROR_SHARING_VIOLATION`, as on Windows 98 (a
  running program's file cannot be deleted or renamed either; that was
  so before, for every open file). A file mapping's file may be written:
  pages not read yet read the new data.
- **File mappings.** A view of a file on the kernel's drives is not read
  at `MapViewOfFile`: its pages come from the file when touched.
  `FlushViewOfFile` and the last `UnmapViewOfFile` of a writable view
  write back only the pages that were written (vendor API 307h), not the
  whole view.
- **Waiting for the page**: a page touched by a program's own code (not
  a system DLL's) is read in the background while the program's other
  threads, other programs and DOS windows run; the thread touches it
  again when it is in ([cleanroom/disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)).
- **Ahead of the touch**: KERNEL32 has pages of the system DLLs' code
  brought in at a point where it may wait (vendor API 326h), since a touch in those
  DLLs cannot.
- **When the read cannot be made**: the kernel does not read a page from
  inside its own disk cache code or while it waits for the disk; a fault
  then is the program's. The kernel brings in the pages of a buffer a
  program gives it before the disk code uses it, so this is a last guard.
- **Volume locks.** The pages of running programs do not keep a DOS
  program from locking the drive (`FSLOCK.COM`, ScanDisk): pages are
  still read while it has the lock, through the same disk cache its
  INT 13h calls go through. As with the swap file, a defragmenter must not
  move these files while win98rw runs.

The setting `FILEPAGES` (`ON` by default; [SETTINGS.md](SETTINGS.md))
turns it off for programs started after the next start of win98rw: a
program's file is then read whole when it starts.

A program of 8 MiB on a CD starts in 0.8 s instead of 40 s from a slow drive
and takes 204 KiB of memory instead of 8396 ([BENCH.md](BENCH.md#programs-on-a-cd)).

### Pages from a CD-ROM

A file on an ISO 9660 disc is one run of blocks, so its place never
changes while its volume is mounted. Its volume is held while pages come
from it, and another disc's data are never taken for its own
([isofs.md](cleanroom/isofs.md#disc-changes)). What differs from a hard disk (our choices,
except where Windows 98 SE is named):

- **What is paged.** Sections above 256 KiB of an image at its own base. Smaller
  sections and the headers are read when the program starts: the seek takes as
  long as the data, and the program needs its disc for less afterwards. The
  import, export and TLS tables are read then too, so a program that
  cannot be read fails to start and does not fault in the loader. An image
  that has to be relocated is read whole.
- **Reading ahead**: 62 KiB, one command. When it fails, the blocks that
  the page needs are read alone, so one bad sector costs the pages it is in.
- **Clean pages go to the swap file** when memory runs short, and
  are not given up: the disc may be gone by the next touch, and the hard disk is faster.
- **The disc is not in the drive** when a page is needed. SE asks for it by
  label and serial number on a blue screen. We ask in a message box
  (`disc_box` in `exc.c`, vendor API 329h). OK reads
  the page again, and asks again if the disc is still not there. Cancel
  gives the program C0000006h (`EXCEPTION_IN_PAGE_ERROR`), and later pages
  fail without a question. The program stands still in the middle of an instruction, so
  the box has its own thread, and that thread is not announced to the program's DLLs.
- **After Cancel** the pages are right again as soon as the disc is
  back. On SE they go on failing.
- **A sector that cannot be read**: C0000006h at once, as on SE, no question.
- **Inside a system call** nobody is asked, since other
  threads must not find the system DLLs in the middle of a call. A function
  that checks its pointers fails (`WriteFile` with error 998, SE with 87
  after its question); in any other the access is an in-page error.
- **Not checked**: the box over a full-screen DirectDraw program.

### Drives that stay read whole

A page fault can come at any instruction, also inside a system DLL and
while another program is inside DOS. The kernel must be able to read the
page there without anybody else's help.

- **Drives DOS serves** (`DISK=BIOS`, and drives of DOS drivers). The read
  would be a call of INT 21h, or of the BIOS through INT 13h. DOS is not reentrant: the
  fault may interrupt a DOS call of VM 1 or of the faulting
  program itself, and a second one would overwrite DOS's stack and
  buffers. Waiting until DOS is free does not help when the faulting thread is
  the one that holds it. Reading the sectors behind DOS's back needs the
  file's clusters from a FAT that DOS may still have changes for in its buffers.
  The kernel reads disks itself by default, so this is the fallback
  for machines whose controller it does not know.
- **Volumes of VxD file systems and disk drivers** (Windows 98's CDFS with
  ESDI_506, an installable FSD). Their reads
  wait with nested events, and those may enter the code that faulted. A
  program there is read whole when it starts; on a fixed disk the pages
  still keep the file open, so it cannot be written or deleted. A view of a file on a fixed disk
  is read page by page through the FSD, since its pages are touched by
  programs, not by the FSD; a touch while the FSD is at work is an in-page
  error. Windows 98 reads the rest of a view with a locked page too.

What it costs and gives for a program on the hard disk, `make bench` on the 486 build (486, 20 MiB)
against the commit before: boot to the desktop 2.8 s instead of 3.9 s
(the shell and the system DLLs read only what they use), memory used at
the desktop 84 KiB less; the start of a small program 0.5 ms slower
(4.4 instead of 3.9 ms: a page fault and a cache lookup for each page
it touches, where a program started before was copied from KERNEL32's
cache of program files, which no longer holds files of the kernel's
drives), FM.EXE ready 1.2 ms later (48.0 instead of 46.8 ms); the
kernel image 5 KiB larger. `SWAPTEST` on the 486 with 20 MiB: of the
894 pages read from files since the start, 20 are given up instead of
written while it commits 23 MiB.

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

The main Pentium MMX run also boots disposable USB images. On the
kernel-managed USB volume, `SWAPTEST /T /U` requests all physical RAM
to trigger the first attempt to open the file. The host checks that an
existing file is unchanged, a missing file stays absent and neither
kernel log is rotated. The BIOS case must still load programs from C:.
