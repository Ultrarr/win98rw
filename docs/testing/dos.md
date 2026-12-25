# DOS and memory

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## Several DOS machines

`NEWVM` without arguments starts a second command shell in a new VM and
shows its screen; `NEWVM command` runs the command in a new VM in the
background. Ctrl+Alt+F1 … F8 switch the screen and keyboard between
VM 1 … 8; `EXIT` in the second shell closes the VM. What to check: `DIR`,
`VER`, `TYPE` work in both shells, `CD` in one VM does not change the
current directory in the other, after `EXIT` the screen returns to VM 1.
Switching works only between VMs in text mode. Every VM has a DPMI
host of its own, so a DOS/4GW program runs in any of them
([DOSRUN.md](../DOSRUN.md#dpmi-in-dos-windows)).

VMTEST once hung on the Pentium III profile (2 of 90 local boots in
#10, on QEMU 8.2): a VM looped at F000:D3D2, in the IRQ stack switch of
SeaBIOS 1.16.3. It no longer happens. From 2026-12-03 to 2026-12-11 CI
booted the full test sequence on the Pentium III profile for all three
builds about 740 times (QEMU 11.1) without a VMTEST hang. On 2026-12-15
the full sequence on that profile passed VMTEST on 104 of 104 boots:
36 on QEMU 8.2 and 56 on QEMU 11.1 with the P2/Crusoe build, 12 on QEMU
11.1 with the Pentium MMX build. The kernel does not switch VMs while
one is inside the ROM BIOS (`in_bios` in `kernel/vm.c`). To check
again, boot the sequence repeatedly:
`REPEAT=30 PROFILES=pentium3 TEST_GROUPS=main make CPU=p2 test`.

## A DOS window ended from outside

When the program that shows a DOS window ends, by `TerminateProcess` or
on its own, KERNEL32 ends the DOS machines it created (INT 2Fh AX=D918h,
BX = the machine, only for the machine that created it). The same happens
when the desktop leaves. Until #826 the machine stayed: it kept its memory
and one of the eight places, and `DOSRUN` never handed the computer over.

DOS keeps one table of open files for all machines, so the kernel does
not just drop the machine. It lets DOS end the running program and each
of its parents (function 4Ch, `close_programs` in `kernel/vm.c`), which
closes their files; none of them runs its own code again. This starts
where the machine gave way, also while it waits for a key inside DOS, or
at a timer tick outside DOS. A machine that is in the middle of another
DOS call finishes it first. If DOS takes longer than five seconds, the
machine goes anyway and its files stay open. XMS blocks its programs left
are freed when any DOS machine ends.

`make test-dosloop` (DOSCYCLE) ends 19 such windows, more than there are
machines. `DOSHANG.COM` in them never ends: it waits for a key, loops,
loops in a graphics mode in the window or full screen, loops as a DPMI
client, is its own parent, or runs under COMMAND.COM. It holds 256 KiB of
XMS memory and a file nobody else may open. On QEMU, with the P-MMX build
in 32 MiB and the 486 build in 8 MiB, each machine was gone 10 ms after
the call, the file could be deleted and no memory was missing at the end.
`DRUNTEST /T` ends one before its handovers.

A DOS program that loops with interrupts off (`CLI`) still stops the whole
computer, window or not: V86 code runs with IOPL 3.

## EMS and upper memory

Every DOS VM gets expanded memory and upper memory blocks of its own
([EMS.md](../EMS.md)). What to check on a laptop:

1. At the DOS prompt after `Shut Down`: `EMSTEST`. It ends with
   `EMSTEST: PASS`; a `FAIL` line names the check.
2. `MEM /U` (or `MEM /C`) lists the upper memory; `LH` of a small TSR
   (a mouse or keyboard driver) puts it there. In a DOS window
   (MS-DOS Prompt) the same works, and what one window loads high is not
   in another.
3. A game or program that needs EMS (it says so, or its setup has an
   "EMS" choice) runs in a DOS window.

Send what `MEM /U` shows and the kernel log's `ems:` lines
(`C:\W98RW.LOG`, [kernel log](boot.md#the-kernel-log)): they say where the page frame went and how much upper
memory there is. If a
device stops working with win98rw (a PC Card, a network card), try the
setting "Upper memory for DOS" = `OFF` on the win98rw settings page and
say whether that helps.

## A DPMI program started by another

`build/NESTPROB.COM` (`tests/nestprob.asm`, `make images`) is an outer
DPMI client that handles the timer, the keyboard, IRQ 5, INT 60h and
exception 0 in protected mode and starts a second copy of itself. After
each phase the inner copy prints how often the handlers of both ran, in
hexadecimal: INT 8, INT 9, IRQ 5, INT 60h in protected mode, INT 60h in
real mode, exception 0. Run it in a DOS window with a Sound Blaster at
220h, IRQ 5, and press keys meanwhile. `NESTPROB 11` uses 16-bit clients,
`31` and `13` mix them, `/X` adds a divide error in the inner copy, `/L`
ends it with its handlers still set, `/T` also writes to port E9h.

On QEMU 8.2 (2026-12-22, Pentium MMX, `-device sb16`) Windows 98 SE and
win98rw compare as follows. A yes means that the outer client's handler
got every interrupt of the phase:

| The inner client | SE | win98rw before | win98rw now |
|---|---|---|---|
| is still in real mode | yes | yes | yes |
| is in protected mode without handlers | yes | no | yes |
| has timer and keyboard handlers that chain | both ran | only its own | both ran |
| the same, waiting in real mode | both ran | only its own | both ran |
| has a timer handler that does not chain | only its own | only its own | only its own |
| IRQ 5 and INT 60h in protected mode, not hooked by it | yes | no | yes |
| divides by zero without a handler | the outer handler ran | inner client ended | the outer handler ran |
| INT 31h AX=0204h and 0202h give it | the outer handlers | the host's defaults | the outer handlers |
| LDT | shared | its own | shared |
| ends with its handlers set | they stay set | the outer's are back | the outer's are back |
| has the other size (32 in 16 or 16 in 32 bits) | refused, CF at the mode switch | runs, outer handlers do not | runs, outer handlers do not |

Before, IRQ 5 also stayed lost for the outer client after the inner one
had ended, as nobody had acknowledged it on the card. That is still so
with clients of different sizes. [DOSRUN.md](../DOSRUN.md#a-program-started-by-a-dpmi-client)
says how the host does it and why the last two rows differ.

## Descriptors a program can have

`build/LDTPROB.COM` and `build/LDTPROBW.EXE` (`tests/ldtprob.asm`, `make
images`) are a DOS and a Win16 program that take LDT descriptors (INT 31h
AX=0000h) until the host refuses, read through the last one, free them all
and look for the longest run one call gives. They print in hexadecimal on
port E9h, the DOS one on the screen too.

On QEMU 8.2 (2026-12-25, Pentium MMX, 64 MiB):

| | SE | win98rw before | win98rw now |
|---|---|---|---|
| LDT limit at the start, DOS window | 0FFFh | 1FFFh | 0FFFh |
| LDT limit at the start, desktop | 2FFFh | 1FFFh | 0FFFh |
| the limit with all descriptors taken, and after they are freed | FFFFh | 1FFFh | FFFFh |
| descriptors one at a time, DOS program | 8170 | 1018 | 8186 |
| the same, Win16 program | 6884 | 1008 | 8176 |
| the longest run, DOS and Win16 program | 8161, 6883 | 1003, 993 | 8171, 8161 |
| AX when refused | 0 | 8011h | 8011h (DPMI 1.0) |
| threads of one Win32 program at once | 960 | 996 | 996 |

The DOS figures of win98rw are from a program in VM 1 before the desktop;
SE's from a DOS window. SE's desktop uses more descriptors itself.
KERNEL32's table of 1024 threads is what ends the last row here.
`DPMITEST` checks 6000 descriptors at once in VM 1 and in a DOS window.

## DOS games from the desktop

A DOS program that needs DPMI (DOS/4GW and the like) started from the
desktop opens in a DOS window with a DPMI host of its own; with
"Unload the desktop for DOS programs" on (win98rw settings page) it gets
the whole machine while the desktop is out of memory instead
([DOSRUN.md](../DOSRUN.md)). What to check on a laptop:

1. In FM, start a DOS/4GW game (or `C:\TESTS\DPMITEST.COM`): a DOS
   window opens and the game runs there; Alt+Enter takes it to full
   screen with its sound and mouse and back. With the unloading option
   on (and the DOS windows closed), the screen goes to text mode
   instead, and after the game ends the desktop comes back with FM and
   the other programs as they were.
2. At the DOS prompt after `Shut Down`: `W32RUN DRUNTEST`. It runs
   `DPMITEST` from a small desktop three times and prints how long the
   desktop took to go out and come back, how big its image was and
   where it went (`in memory`, `on disk`), then `PASS`. On a machine with
   less than 20 MiB free the first run puts the image on disk.

Send the lines DRUNTEST prints and the name of any game that does not
start or does not bring the desktop back.
