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
