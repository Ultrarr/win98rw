# VCPI for DOS programs that have the machine

Some DOS extenders switch the processor into protected mode of their own
and know only VCPI (Virtual Control Program Interface 1.0, INT 67h AH=DEh,
the public specification by Phar Lap and Quarterdeck) to do it under an
EMS manager: Origin's JEMM in Wing Commander Privateer and Strike
Commander, older Phar Lap and Rational extenders. They do not speak DPMI.
Windows 98 has no VCPI in its DOS boxes at all; such games ran there in
MS-DOS mode, with Windows unloaded and EMM386 as the VCPI server.

win98rw does the same in its kernel (`kernel/vcpi.c`, `kernel/vcpisw.asm`):
VCPI is there only for a DOS program that has the machine to itself.

## When VCPI is there

INT 67h AH=DEh answers in VM 1 when no other VM runs, VM 1 has no DPMI
client and `W98RW_VCPI` is not `OFF` ([SETTINGS.md](SETTINGS.md)). That
is the DOS prompt without the desktop: after `Shut Down` in the shell
(which ends `SHELL.EXE` and leaves FreeDOS running on the kernel), or on a
disk whose `AUTOEXEC.BAT` starts no desktop. Elsewhere (a DOS window,
another VM next to VM 1) every DEh call answers 84h, "no such function",
as under Windows 98, and `DE00h` logs
`vcpi: a program asks for VCPI where there is none (VM n)`.

## MS-DOS mode

A program started from the desktop (the file manager, Start's Run) runs
in a DOS window. When it asks for VCPI there (`DE00h`), the answer is
84h (none) at once, as in a Windows 98 DOS box: many extenders (PMODE/W
in Rayman) then use DPMI and never bother the user. The kernel notes the
program (`vm_wants_vcpi`); if it starts a DPMI client the note goes. If
it ends within 15 seconds of the question with the note still there, it
most likely gave up for want of VCPI (Privateer's JEMM), and its window
(`DOSPRMPT`) sees flag 40h in the screen header and asks the user:

- **Yes**: the program is remembered (HKLM\Software\win98rw\DosMode,
  value = its full path in capitals, DWORD 1), its VM ends, `DOSPRMPT`
  writes `DOSMODE.BAT` in the Windows directory and asks the shell to end
  (registered message `W98RW_DosMode`). `AUTOEXEC.BAT` on `system.img`
  then runs it once (renamed `DOSMODE_.BAT`): `DOSMOUSE`, the program in
  its own folder, `DOSMOUSE /U`, and starts the desktop again;
- **No**: nothing more; the window stays.

A remembered program goes this way at once (after a question whose "No"
opens it in a window). The window's system menu has "MS-DOS mode
(without the desktop)" to set or clear the flag by hand. A plain MS-DOS
Prompt (no program named) only says to start the program from the file
manager or from DOS. Without the desktop the same works by hand:

```
(Shut Down in the shell: the DOS prompt)
C:\WINDOWS\DOSMOUSE     (if the game wants a mouse)
CD \PRIVATER
PRIV
```

The kernel's API: INT 2Fh AX=D90Fh, BX = the VM, CL = 0 seen (flag 40h goes), 1 end the VM;
KERNEL32 exports `W98RW_DosVmVcpi(vm, end)`.

## Functions

| AX | What the kernel does |
|---|---|
| DE00h | present: BX = 0100h (version 1.0) |
| DE01h | the protected-mode interface: ES:DI gets a copy of VM 1's first page table entries up to the trampoline (1 MiB, the HMA and two pages at 110000h), DI moves past them; DS:SI gets three descriptors (code, data, data) for the trampoline; EBX = 0, the entry's offset. Pages an earlier client took are freed |
| DE02h | EDX = the highest physical page's address |
| DE03h | EDX = free pages (the kernel's free memory less 1 MiB it keeps, plus the pool) |
| DE04h / DE05h | allocate / free a 4 KiB page (the kernel remembers which are the client's and frees them when a client sets up again) |
| DE06h | EDX = the physical address of page CX of the first megabyte and the HMA (8Bh past 10Fh) |
| DE07h | EBX = CR0 |
| DE08h / DE09h | the debug registers read; writes are ignored (they are the kernel's) |
| DE0Ah | BX, CX = the PICs' vectors as VM 1 has them (08h, 70h) |
| DE0Bh | the client says where it moved the PICs |
| DE0Ch | from V86 mode: ESI = the linear address of the client's CR3, GDTR and IDTR addresses, LDTR, TR, EIP and CS; into its protected mode with interrupts off. From protected mode (far call to the entry, AX = DE0Ch): back to V86 mode with the frame on the client's stack (EIP, CS, EFLAGS, ESP, SS, ES, DS, FS, GS) |

From protected mode the entry also takes DE03h, DE04h and DE05h, served
from a pool of pages the kernel tops up at each switch into the client
(`POOL_KEEP`).

## How a switch works

The kernel maps two pages of its own at 110000h, in VM 1's page table and
so in the copy DE01h gives the client: the trampoline. Into the client:
the kernel waits for the disk's background write (no kernel request may
wait for an interrupt the client takes), lets the interrupts already
requested come in and gives VM 1 what it is owed first (its handler runs
and calls DE0Ch again), moves the PICs to the client's vectors and jumps
to the trampoline, which loads the client's CR3, GDT, IDT, TSS and LDT.
Back: the trampoline keeps the V86 frame and registers, loads the
kernel's CR3, GDT and IDT and returns to V86 mode through the kernel,
which moves the PICs back to its own vectors and hands VM 1 the
interrupts that came meanwhile.

While the client runs, the kernel does not: hardware interrupts go to the
client's IDT, which reflects them into V86 mode itself (JEMM is a V86
monitor of its own), where the BIOS and DOS handle them. Reprogramming
the PICs forgets an edge that is waiting; a byte that waits in the
keyboard controller for more than 20 ms gets its IRQ again, so the
keyboard and mouse do not stop.

## The mouse

The kernel's INT 33h (`kernel/vmouse.c`) is for DOS windows; a VCPI
client owns IRQ 12 and the kernel never sees it. `DOSMOUSE.COM`
(`tools/dosmouse/dosmouse.asm`, in `C:\WINDOWS`) is a small real-mode
INT 33h driver on the BIOS pointing device services (INT 15h C2xxh), so it
works under any V86 monitor, about 1.8 KiB resident. `DOSMOUSE /U`
unloads it. It refuses to load where a mouse driver is already there.

## Memory

JEMM's loader wants to sit low in conventional memory (below segment
13B8h). `system.img` therefore starts the loader from `FDCONFIG.SYS`
(`INSTALL=C:\WINDOWS\W98RW.COM`), before the command shell, which then
finds XMS and keeps only about 2 KiB resident, with `BUFFERS=5`.
`W98RW` started again at the prompt finds the kernel running and ends
with 0.

## Sound

Privateer under VCPI plays OPL music and Sound Blaster speech and
effects with `SOUND.CFG` set to Sound Blaster Pro (port 220h, IRQ 5,
DMA 1) for speech. Its driver finds the card by starting a 4-byte DMA
transfer and waiting for IRQ 5 for 34 vertical retraces of the VGA
(port 3DAh, about half a second); a card that has not interrupted by
then is reported as `D002-FFFF`.

On QEMU, QEMU's VGA flips the retrace bit on every read unless it is
started with `-vga std,retrace=precise` (or `-vga cirrus,retrace=precise`),
so the driver's wait takes microseconds, while QEMU's Sound Blaster
starts DMA only at its next audio timer tick (10 ms by default): the
check fails there, in plain FreeDOS as well. With precise retrace it
passes. Only the Sound Blaster Pro setting was tried on QEMU.

## Known problems

- None known for Privateer; other VCPI programs are untested.

## Tests

`VCPITEST.COM` (`tests/vcpitest.asm`, main run after `EMSTEST`, also in
`C:\TESTS`): presence, the PIC's vectors, the highest page, free pages,
CR0, a page allocated and freed once, physical addresses, the interface
(DE01h maps us where we are, three descriptors), then 200 switches into a
protected mode of its own (its GDT with a TSS, an empty IDT, its page
directory over DE01h's page table) and back, with a page from the
protected-mode entry and EBX kept, while the timer ticks; last a second
VM, where VCPI is not there, nor in VM 1 while it runs.

`DOSPRMPT /T` runs `VCPITEST /W` in its window: the program must get 84h
at once and end, then the window must see flag 40h
(`DOSPRMPT: a VCPI program got no VCPI in the window, then MS-DOS mode was offered`).
