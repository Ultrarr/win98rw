# DOS programs with DPMI started from the desktop

A DOS program that needs DPMI (a DOS/4GW, DOS/32A, PMODE/W, CauseWay
or DJGPP game) started from the desktop (FM, the Start menu's Run, or
any Win32 program through `CreateProcess`) runs in a DOS window by
default: every DOS VM gets a DPMI host of its own
([DPMI in DOS windows](#dpmi-in-dos-windows)), and the desktop stays.

The older way is still there as an option (`W98RW_DOSRUN`, "Unload the
desktop for DOS programs" on the win98rw settings page, off by default):
the desktop goes out of memory, the program gets the machine as if it
had been started from plain DOS, and when it ends the desktop comes back
as it was: windows, programs, their memory and threads. A game gets more
memory and runs as fast as from DOS that way, with nothing else running.

Why the handover exists: the system VM's client is `W32RUN` with every
Win32 program in it (`kernel/dpmi.c`,
[STRUCTURE.md](STRUCTURE.md#how-it-works)), so a DOS program that KERNEL32
runs in VM 1 (with this option, or when there is no desktop) cannot be a second client next to it. Handing the machine
over lets it be the only one.

## What happens

With the option on, KERNEL32 runs DOS programs synchronously in VM 1 (`dos_exec` in
`w32/kernel32/start.c`): it sets text mode 3, calls INT 21h AX=4B00h
through the DPMI host and gives the screen back to USER32 afterwards.
Around that call it arms the handover (vendor API 320h). A program that
never asks for DPMI runs as before, with the desktop in memory.

When the program calls the DPMI entry point (INT 2Fh AX=1687h, then a
far call), the kernel (`dosrun_out` in `kernel/dosrun.c`):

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
   page with contents is compressed with LZ4 (`common/lz4.c`) into the
   image and its frame freed; committed pages not yet touched give their
   promise back. Frame buffers and other physical maps stay mapped where
   they are, and so do the pinned buffers of bus masters (`kdrv.c`,
   40Dh). The page tables themselves stay in memory;
5. decides where the image goes (below), and starts the program as a new,
   clean client.

The program runs alone: it has the DPMI host, the free memory, the
interrupts and the ports. Its files go through the kernel's disk driver
as any DOS program's do.

As in a DOS window's host (below), an IRQ that comes while the program
is in real mode and is hooked in protected mode goes up to its handler,
and real-mode callbacks (INT 31h AX=0303h/0304h) work; the desktop's own
client has neither. Without 0303h, DOS/4GW passes real-mode interrupts up
by switching modes itself, with LGDT in V86 mode, which V86 mode does not
allow (Duke Nukem 3D's sound and keyboard).

INT 10h AX=4F09h (set palette data) through 0300h/0302h that the video
BIOS does not answer is done by the host through the VGA DAC ports.
SeaVGABIOS 1.16 (QEMU 8) and VBE 1.2 BIOSes have no 4F09h, and Duke
Nukem 3D's VESA modes set their colours with it alone.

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

`W98RW_DOSRUN` (read by KERNEL32 when it starts the program, from the
environment or the settings page, [SETTINGS.md](SETTINGS.md)) chooses:
`OFF`, the default, starts DOS programs in a DOS window
(`DOSPRMPT.EXE`) while there is a desktop and never hands the machine over; `AUTO` hands it over
with the image where the rule puts it; `RAM` or `DISK` force where the
image goes. Without the desktop a console program's DOS child runs in
VM 1 and, with `OFF`, gets no DPMI there. Next to the desktop it has a
DOS machine and the console program's standard handles
([testing/dos.md](testing/dos.md#dos-programs-of-console-programs)).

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
- Only programs KERNEL32 starts get the machine; in a DOS window the
  program has a host of its own instead (below).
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
`W98RW_DOSRUN=OFF` DPMITEST must pass in a DOS machine of its own, next to
the desktop. Before the handovers it ends
a DOS window [from outside](testing/dos.md#a-dos-window-ended-from-outside):
a DOS machine left behind would keep them off.

Before each handover the test waits 700 ms and only then notes the free
memory. The kernel's background disk reads use up to two buffers of up to
64 KiB, each kept for 500 ms after its read
([cleanroom/disk.md](cleanroom/disk.md)). Without the wait, two buffers of
36 KiB from loading the programs before it were sometimes still held, and
the test found 72 KiB more afterwards and failed. Nothing leaked.

## DPMI in DOS windows

Every DOS VM other than VM 1 (a DOS window, a full-screen DOS session,
`NEWVM`) gets its own DPMI 0.9 host when a program there first calls
the DPMI entry point (INT 2Fh AX=1687h). The host's state lives in a
`struct dpmi_host` (`kernel/dpmi.h`): the LDT, the protected-mode and
real-mode vectors, memory blocks, contexts, exception handlers and the
client's page tables. The system VM's host (`host0`, `W32RUN` and every
Win32 program) is one of them, held in the kernel image; a DOS VM's
(about 12 KiB, its tables of memory blocks and threads growing in the
kernel heap as the program uses them) is allocated when its program
enters protected mode and freed when it ends ("dpmi: VM n's host is gone" in the log). With no DPMI
program in a DOS window nothing is allocated.

- Address space: all clients' memory sits in the same linear range
  (4 MiB to 2.75 GiB). The page directory entries of that range are
  swapped when the scheduler switches VMs (`dpmi_vm_switch`), as the
  0-4 MiB page table of each VM already is; the LDT descriptor in the GDT
  is reloaded. The shared arena above stays the desktop's.
- Selectors: an LDT (the desktop's and every DOS VM's) has 64 KiB of
  kernel address space and one page of memory, 512 descriptors, at the
  start. When no free ones are left it gets more pages, up to the 8192
  descriptors a selector can name (`kernel/dpmi/ldt.inc`), as on
  [Windows 98 SE](testing/dos.md#descriptors-a-program-can-have). It never
  moves; the selectors that show it follow its size. A DOS VM's goes with
  its host, the desktop's extra pages when the desktop's client ends.
- Privilege: the system client runs with IOPL 3 and the real interrupt
  flag, a DOS VM's client with IOPL 0. Its port I/O faults through the
  TSS bitmap and the kernel performs it with the same virtual devices a
  V86 program sees (the PIC, PIT, DMA, the keyboard controller, VGA,
  Sound Blaster); CLI, STI and INT 31h AX=0900h-0902h work on a virtual
  interrupt flag. POPF does not fault at IOPL 0 and leaves IF alone, so
  `PUSHF, CLI, ..., POPF`, which sound libraries use, would leave the
  virtual flag off. After a CLI right behind a PUSHF (or PUSHF, POP reg)
  the client therefore runs in single steps up to its POPF, which the
  kernel does with the virtual flag (`if_step` in
  `kernel/dpmi/callbacks.inc`, at most 20,000 instructions; Doom II's
  longest way is about 5,100). DPMITEST check 12. Without it Doom II with
  a Sound Blaster lost the keyboard after a few shots. A client that keeps
  interrupts off for 250 ms in protected mode by another way has them
  turned back on (logged).
- In VM 1 a 32-bit DOS client can install a timer handler in a 16-bit
  code segment. The interrupt frame is still 32-bit. DOS/4GW uses
  `IRETD` there. The six-byte Win16 driver frame is for the Windows
  client (identified by KERNEL32's registered exception dispatcher).
  DPMITEST check 9 chains a USE16 handler to the host, and DIOCTEST
  checks the Win16 return on a virtual IRQ.
- Interrupts: an IRQ while the client runs goes to its protected-mode
  handler (or reflects to real mode); one that comes while it is in real
  mode (a DOS call, a 0300h call) and is hooked in protected mode goes up
  to the handler on a locked stack and back down. Real-mode callbacks
  (INT 31h AX=0303h/0304h, 32 per VM) take a real-mode far call into
  the client.
- A hardware interrupt that the client's handler passes on to the
  host's default handler (a DOS extender's timer handler chaining down)
  goes to real mode and back without touching the interrupted code's
  registers and flags; a software interrupt returns the real-mode
  handler's registers and arithmetic flags as its result.
- The host also keeps the frame of the code a hardware interrupt stopped
  (up to 32 nested). When the handler's IRET reaches the host's return
  stub with the stack somewhere else, or the frame there names no client
  code selector (a handler that switched stacks, Carmageddon), the client
  goes back to the kept frame instead of a CS of 0 (logged once).
- Memory: a DOS VM's client may allocate `W98RW_VMDPMIMEM` KiB ("DPMI
  memory of a DOS program" on the settings page). The automatic limit
  starts at half the machine's RAM, capped at 64 MiB. A second cap is
  the free memory less 4 MiB, with a floor of 1 MiB for this cap.
  A 32 MiB machine with at least 20 MiB free gives a client 16 MiB.
  This leaves room for the rest of the system when a game such as
  System Shock keeps requesting blocks until the host refuses.
  0500h still reports the machine's free memory.
- The first `DS`, `SS` and `ES` of a 32-bit client have the B bit, as on
  Windows 98 (the PSP's selector too). DOS/4GW goes by it when a program
  sets an interrupt vector (DPMITEST check 31).
- 0800h maps physical memory into the client's own range. When a VxD has
  mapped more of the same aperture, the mapping is as long as the VxD's:
  Voodoo 3's `GLIDE2X.OVL` [uses more than it asks for](cleanroom/3dfx.md#glide-for-dos-programs).
- Exceptions: handlers set with 0202h/0203h get DPMI 0.9's frame on a
  locked stack of the host, as on Windows 98 (16 KiB here, 4 KiB there;
  DOS/4GW's handler is 16-bit code and needs an `ESP` below 64 KiB to print
  its error report; DPMITEST check 31). The frame holds the return
  address to the host, the error code, CS:EIP, EFLAGS and SS:ESP. The
  handler returns with RETF; the host resumes at the frame, which it
  may have changed. A handler that chains to the host's own (the one
  0202h gave) sends exceptions 0-5 and 7 on to the client's
  protected-mode interrupt handler; any other ends the client with the
  fault report. System Shock's 3D code divides by zero now and then and
  skips the instruction in its own handler.
- A client that sends the host back to a `CS:EIP` or `SS` the CPU does
  not take (an IRET frame of garbage through a default handler) ends with
  the fault report, as Windows 98 ends the program (`DPMITEST /R`).
- 0E00h/0E01h: the coprocessor status (present, its type) and emulation
  (the FPU is used as it is).
- 000Dh allocates one of the first 16 LDT descriptors by selector
  (04h-7Ch); other allocations leave those 16 alone while there is room
  elsewhere.
- 0300h-0302h copy CX words of the client's stack onto the real-mode
  stack, above the return address (64 at most on the host's own
  real-mode stack).
- 0B00h-0B03h: four debug watchpoints (execute, write, read/write; 1, 2
  or 4 bytes) in the debug registers while the client's VM runs. A hit
  is recorded for 0B02h and goes to the client's exception 1 handler, or
  its interrupt 1 handler; with neither the client goes on, as with
  DOS's own INT 1. The kernel touching a watched address only records it.
- Selector 0040h is the BIOS data area, as DOS extenders expect.
- `MOV r32, CRn` in V86 mode reads CR0 (and CR2; other control
  registers read 0), as memory managers allow it: PMODE/W (Rayman's
  CONFIG.EXE) reads CR0 after VCPI says no, then uses DPMI.
- A fault in V86 mode that nothing handles ends that DOS VM with a line
  in the kernel log, as Windows 98 closes the DOS box; the rest of the
  system goes on. VM 1 (the desktop) still stops the machine.
- `SET W98RW_VMDPMI=OFF` ("DPMI in DOS windows" on the settings page)
  turns it off: then only VM 1 has DPMI.

### 16-bit clients and Windows' "MS-DOS" extensions

A 16-bit client (Borland's `RTM.EXE`/`DPMI16BI.OVL` programs, as Dune
Runner's installer) sees what Windows 9x gives a 16-bit DPMI program in a
DOS box:

- INT 2Fh AX=168Ah with "MS-DOS" returns an entry point whose function
  0100h gives a read-only selector for the client's LDT.
- INT 21h calls that take pointers (file names, buffers, the DTA, FCB
  parsing, EXEC, long file names) are translated: the host copies what
  DOS reads to a 4 KiB buffer at the start of the client's private DOS
  memory (INT 2Fh AX=1687h asks for 8 KiB), runs DOS there and copies what
  DOS wrote back; reads and writes bigger than the buffer go in parts.
  The DTA set with 1Ah stays the client's (find calls copy DOS's DTA to
  and from it). INT 21h AH=50h/51h/62h take and give the PSP as a
  selector.
- INT 33h AX=000Ch: the mouse driver calls the client's protected-mode
  handler, with the driver's registers, through a real-mode callback.
- Exception handlers run on a locked stack of the host (RTM's segment
  loader writes below the faulting SS:SP).
- An INT 31h the client chains to the host's default vector runs the
  DPMI services; 0305h gives a 16-bit RETF to 16-bit clients.

32-bit clients (DOS/4GW and the like) translate DOS calls themselves and
get none of this.

A DOS VM other than VM 1 answers INT 2Fh AX=1600h with Windows 4.10 in
enhanced mode (and 160Ah alike), as a Windows 98 DOS box does: setup
programs then write their Windows shortcuts. Windows code in VM 1 (16-bit
drivers, Win32 programs: protected-mode clients of the system's DPMI
host) gets the same answer, as on Windows 98 (ES1688.DRV refuses to
start without it); VM 1's DOS programs see plain DOS. Such a VM also takes
INT 2Fh AX=1681h/1682h (a critical section: the VM is not switched out
until the matching 1682h, or 2 s at most, our limit) and AX=168Eh (DX=0/1
set the program's or the VM's title from ES:DI, 79 and 31 characters at
most, DX=2/3 read them into ES:DI, CX bytes; AX=1 done). The DOS window
shows "VM title - program title" (either alone), the program's title
goes when the program that set it ends. A DOS program that a program
with windows starts gets the system's environment (`windir`, `TEMP`),
not that program's changes to its own; one started by a console program
gets the console program's
([compared with Windows 98 SE](testing/win32.md#what-a-started-program-gets)). A Windows program that a DOS program in a window runs (INT 21h
AX=4B00h of a PE or NE file, also from a DPMI client, or `START`) starts
on the desktop ([cleanroom/winexec.md](cleanroom/winexec.md)).

The specification it follows is the public DPMI 0.9 standard (DPMI
Committee, 1991) and Intel's documentation of V86 mode and IOPL, see
[CLEANROOM.md](CLEANROOM.md).

Tests (main group): `DOSPRMPT /T` types `DPMITEST /T` into its window
(16- and 32-bit clients, ports, CLI/STI, a timer IRQ that comes while the
client is in real mode, a real-mode callback, a nested client) and runs Open Watcom's
`WMAKE.EXE` under `DOS4GW.EXE`, which starts a second `WMAKE` (`C:\W4G` on `test.img`, fetched by
`scripts/dos4gw.sh`); `GUITEST` starts `DPMITEST.COM` with
`CreateProcess`, which opens a DOS window for it.

### A program started by a DPMI client

A client's program may start another DPMI program while it waits in real
mode (Fallout's DOS installer, under DOS/4GW, starts `SOUND.EXE`, under
DOS/4GW too). When both are 32-bit or both 16-bit clients the new one
joins the VM's host, as in a Windows 98 DOS box
([comparison](testing/dos.md#a-dpmi-program-started-by-another)):

- They share the LDT, the protected-mode interrupt vectors, the exception
  handlers and the client address range. The outer client's handlers go
  on taking interrupts, INT n and exceptions in the inner one. INT 31h
  AX=0204h and 0202h give them to the inner client, whose own handlers
  can chain to them. The outer client's real-mode callbacks work too.
- What belongs to one client waits in a `struct dpmi_outer`
  (`client_push`, `client_pop` in `kernel/dpmi/hosts.inc`): the PSP and
  real-mode stack, the DTA, the interrupt flag, the real-mode vectors it
  set.
- Descriptors and memory blocks carry their owner: the client whose code
  asked for them, also when that is the outer client's interrupt handler.
  The inner client's go when it ends.
- A vector or exception handler that then still points into the inner
  client's code gets back its value from before. Windows 98 leaves both
  the vector and the descriptors in place. This is our choice, as the
  code behind them is gone.
- The inner client may allocate as much memory as a first one could, on
  top of what the outer one has.

A client of the other size is refused by Windows 98 (the mode switch
returns CF). Here it runs, also our choice, with a host of its own
(`host_new`, `host_end`). The outer client's handlers do not run
meanwhile, since their interrupt frames have the other size. A sound card
interrupt that comes then goes to real mode, and the outer program's
sound may not go on afterwards.

DPMITEST checks 18 and 28 start a copy of DPMITEST with `/N`.

A DOS VM's client gets memory blocks (0501h) at the lowest free range
that fits, so a block freed and allocated again with the same size comes
back at its old address, as from Windows 98's host: Fallout's DOS version
frees its music stream buffers and makes new ones while the HMI sound
driver still mixes from the old address (DPMITEST check 19). The system
client (Win32) keeps next fit.

There is no VCPI in a DOS window, as in Windows 98; only a program that
has the machine gets it ([VCPI.md](VCPI.md)).

A DPMI program drawing in planar VGA memory first goes to full screen.
Alt+Enter brings it back into the window, where the virtual VGA emulates
the protected-mode accesses. [VESA modes and a few instructions](DOSGFX.md#left)
still require full screen.

The tests still lack a DJGPP program. There is no DJGPP binary in the
build's downloads yet. DPMITEST makes the same DPMI 0.9 calls.
