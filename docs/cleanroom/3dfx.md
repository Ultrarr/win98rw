# 3dfx Banshee and Voodoo 3 display drivers: observed

What the driver pack's Banshee (`3dfxvb.vxd`, `3dfx16vb.drv`,
`3dfx32vb.dll`) and Voodoo 3 (`3dfxv3.vxd`, `3dfx16v3.drv`,
`3dfx32v3.dll`) display drivers ask of Windows, seen on 23 December 2026
on Windows 98 SE and win98rw with the same virtual machine (86Box, board
56A5, Pentium MMX 200, 64 MiB, `voodoo_banshee_pci` or `voodoo3_2k_pci`).
The sources are call logs, the card's register writes logged by 86Box,
probe programs and data the drivers hand to Windows. No driver was
disassembled. Results: [testing](../testing/drivers.md#3dfx-banshee-and-voodoo-3).
Direct3D in hardware is not covered.

## 1. Start

1. The mini-VDD calls `_Debug_Flags_Service` at its
   [display node](vdd.md#display-devnode-notification). The service
   [takes its argument off the stack](vxd-services.md#144-the-rest);
   leaving it there made the mini-VDD return to address 0 and stopped our
   kernel at 4Fh.
2. The Voodoo 3's mini-VDD looks for a device on the PCI bus with
   [`_PCI_Read_Config`](vxd-services.md#257-pci). The Banshee's 16-bit
   driver reads its card's configuration space through CONFIGMG's
   protected mode API, [function 54h](configmg.md#2-the-protected-mode-api-int-2fh-ax1684h-bx33h).
3. In Enable the 16-bit driver calls VDD function 83h with ECX = the
   request and ES:DI = a buffer. Request 2 gives it the address of a
   block of the mini-VDD, which starts with a table of entry points. The
   driver calls these from ring 3 through flat selectors, and they use
   the card's registers. So the VxD's objects and its
   `_MapPhysToLinear` mappings must be [open to ring
   3](vxd-services.md#13-ldt-selectors-and-descriptors-for-vxds).
4. For those selectors the driver writes the LDT itself. It gets the LDT
   from the [`MS-DOS` entry](#2-the-ms-dos-entry) of DPMI.
5. The mini-VDD needs the mode before Enable: GDI32 gives it to the VDD
   first ([`VDD_GET_DISPLAY_CONFIG`](vdd.md#displayinfo-on-windows-98-se)).
6. The PDEVICE comes back with a selector of base 0 and the flat address
   of the screen as its offset (`deBits`). GDI32 accepts that.

## 2. The "MS-DOS" entry

INT 2Fh AX=168Ah with DS:SI = `MS-DOS`, from 16-bit code of Windows 98
SE, answers AL = 0 and ES:DI = a far entry (3Bh:020Ch there):

| AX | Result on SE |
|---|---|
| 0000h | AX = 0100h, CF clear |
| 0100h | AX = a selector for the LDT, CF clear. Its access rights are F3h (data, writable, DPL 3); a write through it worked |
| 0101h | CF set |

Ours does the same for the Windows client. Taking the LDT selector
opens the VxDs' memory to ring 3, since what the driver writes into the
LDT is not seen by us. A DOS program's DPMI client still gets a
read-only selector.

## 3. The INT 2Fh hook

The driver hooks INT 2Fh in protected mode from 16-bit code and returns
with a 16-bit IRET. A Win32 program's own INT 2Fh has a 32-bit frame,
so its return address was cut. On SE a Win32 program that calls INT 2Fh
with the driver running hangs. We do not pass such a call to a 16-bit
hook; it goes to the host's own handler (our choice). The [calls GDI32
makes for the driver](vdd.md#full-screen-dos-programs) come from 16-bit
code and still reach the hook.

## 4. The screen moves

At 16 bpp the desktop is tiled: the card shows a window of its memory
that a register places. When DirectDraw starts, the driver answers the
[create escape](ddhal.md#2-the-escapes) and moves this window to make
room for its heap. The CPU's address of the screen changes with it, and
`deBits` of the PDEVICE holds the new one:

| Card, 800×600×16 | After Enable | With DirectDraw |
|---|---|---|
| Voodoo 3 | F2EE8000h | F2F62000h |
| Banshee | F2F09000h | F2FB3080h |

SE's DirectDraw reports the primary at the same offsets. GDI32 reads the
PDEVICE again after each escape and, when the address there has changed or
the escape was DirectDraw's, points the desktop's bitmap at the new
address and tells the other programs. The log says `gdi: the driver
moved the frame buffer`. At 8 bpp nothing moves.

The driver's linear heap lies below the primary surface then.
[Offsets in the heap](ddhal.md#7-ddrawdll-over-the-hal-our-design) are
taken modulo 2^32.

At 640×480×16 SE counted 14983168 bytes of video memory on the Banshee,
ours counts 13139968. The driver also lists three rectangular heaps
there, for 1843200 bytes, the difference. Their rows (500h bytes) are narrower
than the screen's (800h), so we [do not use them](ddhal.md#7-ddrawdll-over-the-hal-our-design). At 8 bpp both count 15294464. Open.

## 5. The 32-bit DLL

- `3dfx32vb.dll` calls [`QT_Thunk`](win16-thunks.md#2-kernel32-the-32---16-side)
  with EBP as a general register.
- After a mode change from 16 to 8 bpp and back, the Banshee's DLL no
  longer reports `DDCAPS_BLTFOURCC` (9552FE41h for 9552FF41h), on SE
  too. HALTEST `/M` leaves this bit out of its comparison.

## 6. Lines

The chip draws thin solid lines. Where a line runs exactly between two
pixels it takes the one towards the line's start, not GDI's
([pens.md](pens.md#lines-one-pixel-wide)). 22 of HALTEST's 40 pictures
therefore differ from a memory bitmap. The Banshee and the Voodoo 3 draw
the same pictures, and those that do not depend on the pen's colour
equal SE's (`HALTEST /T /F` prints a hash of each on either system).

`Rectangle` [goes to the driver](win16-display.md#rectangles-and-ellipses-through-the-driver) as well: 2000 of them take 28 ms
instead of 584 on the Voodoo 3 (86Box, 640×480×8). In the mixing operations
the chip fills under the outline too, so those outlines differ from the DIB
engine's. SE was not compared here. Ellipses are left to the engine, and
GDI32 draws them. Bitmaps in video memory are not used: `deBits` has no
selector of its own here.

At 16 bpp SE rounds a pen's colour down (128 gives 15 of 31), and so does
win98rw. This is GDI's, not the driver's: [the rules and what this driver does otherwise](colours.md).

## 7. The mini-VDD uses the FPU

`3dfxv3.vxd` has FPU instructions in the mode set of Enable and ReEnable
(VDD function 83h, request 1). When the desktop starts they do not trap.
After another VM has run, as on the way back from a full-screen DOS
window, CR0.TS is set and the first of them raises #NM in ring 0.

Up to #642 the kernel took that for a [failure of the mini-VDD](vdd.md#when-the-driver-fails)
and did not call it any more. Request 2 then gave the display driver no
table of entry points, the driver jumped to a wrong address, and the DOS
window's program ended with an access violation on the way back from the
full screen. Now the VxD [gets the running VM's FPU](vxd-services.md#247-what-sound-vxds-take-for-granted).

Windows 98 SE on the same machine goes to the full screen and back three
times without a fault, and so does win98rw. The screen is the same as before
each time.

## 8. Glide

`glide2x.dll` and `glide3x.dll` ran on the Voodoo, Voodoo 2, Banshee and Voodoo 3 with a program that draws three scenes and reads
the frame buffer. win98rw gives SE's bytes ([results](../testing/drivers.md#the-3d-boards-own-apis)).

Glide 3 keeps a pointer to its context in a TLS slot and reads the slot directly at `FS:[88h + 4 * index]`. So the slots must
lie in the TIB, as on Windows 98 (80 of them, 88h to 1C7h; probe TLSP on SE). `TlsGetValue` and `TlsSetValue` use the same words. An
index of 80 or more gives `ERROR_INVALID_PARAMETER`. W32TEST check 21.

### Glide for DOS programs

`GLIDE2X.OVL` is a DOS/4G library (an LE file). A program under DOS/4GW loads it and finds the functions by name (`_GRGLIDEINIT@0`).
Observed with a probe on the Voodoo, Voodoo 2, Banshee and Voodoo 3, on both systems:

- The library's start routine wants `ES` = the PSP. That of the Voodoo 3 and the Banshee also reads interrupt vector E9h of the
  program (INT 21h AX=35E9h), where the loader has put the PSP's selector and a second one, and gives up with "Run-time library
  initialization failure: DLL load aborted" if it finds anything else.
  DOS/4GW stores such a vector right only when the program's data selectors have the B bit, as those of
  Windows 98's DPMI host have for a 32-bit client.
- It asks INT 2Fh AX=1684h for the device 27h (VXDLDR). Without an answer it maps the board with INT 31h AX=0800h.
  On the Voodoo 3 and the Banshee it maps 16 MiB of the frame buffer but uses addresses up to 18 MiB from its start. On Windows 98 that
  works: the address lies among the system's own, as if it came from the mapping that the mini-VDD made of the whole aperture. A DOS window here has
  a mapping of its own, so that the desktop's [guard of the frame buffer](../DOSGFX.md) does not touch it; it is as long as the
  mini-VDD's.
