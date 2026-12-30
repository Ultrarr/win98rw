# Graphics in a DOS window

A DOS program in an MS-DOS Prompt window that switches to one of the
VGA's standard graphics modes keeps running in the window, as in
Windows 98. Other graphics modes still take the full screen. The code is
`kernel/vvga.c` (the virtual VGA), with `kernel/vm.c` (ports, screen
focus, the API) and `apps/dosprmpt/` (the window).

| Mode | Picture | Memory | In the window |
|---|---|---|---|
| 04h, 05h | 320 × 200, 4 colours (CGA) | B8000h, interleaved | double size |
| 06h | 640 × 200, 2 colours (CGA) | B8000h, interleaved | double height |
| 0Dh | 320 × 200, 16 colours | planar | double size |
| 0Eh | 640 × 200, 16 colours | planar | double height |
| 0Fh | 640 × 350, monochrome | planar, planes 0 and 2 | as is |
| 10h | 640 × 350, 16 colours | planar | as is |
| 11h, 12h | 640 × 480, 2 and 16 colours | planar | as is |
| 13h | 320 × 200, 256 colours | linear (chain-4) | double size |
| 13h unchained ("mode X") | 320 × 200 or 240, 256 colours | planar | double size |

Not in a window: VESA modes (INT 10h AX=4F02h) and modes of a chip's own
BIOS. Setting one of these in a window makes the VM wait until the GUI
puts it full screen. Windows 98 SE does the same: "This program cannot run
in a window because of the way it uses the display".

Measured on Windows 98 SE (QEMU, 27 December 2026):

| Program | SE, in a window | win98rw, in a window |
|---|---|---|
| mode 0Fh | shown, plane 0 grey, plane 2 white | the same picture |
| line compare (split screen), pixel panning | not shown: one picture from the start address | shown |
| a VESA mode | refused | goes to the full screen |
| Dangerous Dave 2, brought back with Alt+Enter | stripes; the full screen stays broken after it | the game, there and back |
| Flashback, brought back | suspended, "You cannot run this graphics application in a window" | the intro, there and back |
| Doom II, brought back | suspended, the same message | the game, there and back |

SE takes a program started from Run to the full screen when it sets a
graphics mode; ours stays in its window until Alt+Enter, and goes to the
full screen by itself only where a table row or the next section says so.

## The virtual VGA

A windowed VM never touches the display card. When it sets one of the
modes above with INT 10h AH=00h, the kernel sets the mode itself, in the
VM's own VGA (`struct vvga`): the registers (sequencer, graphics
controller, attribute controller, CRTC, miscellaneous output), the DAC
and 256 KiB of video memory, with the IBM VGA's register values and
default palettes for each mode. The BIOS data area gets what the BIOS
leaves there after a mode set, and INT 43h and INT 1Fh point to the
video BIOS's fonts (the loader asks for them with INT 10h AX=1130h).

**Memory.** Mode 13h with chain-4 is linear: the 16 pages at A0000h are
mapped straight to the VM's own frames, so the program draws at full
speed, and the window learns about changes from the pages' dirty bits.
The CGA modes use the VM's text shadow pages at B8000h, as the text
modes do. In the planar modes the pages at A0000h are not present: each
access faults, and the kernel decodes the instruction and runs it through
the VGA's logic against the four planes:

- writes: map mask; write modes 0 (rotate, set/reset, logical function,
  bit mask), 1 (the latches), 2 (colour from the data) and 3 (set/reset
  through the rotated data and the bit mask);
- reads: loading the latches; read mode 0 (read map) and 1 (colour
  compare and don't care).

The instructions: MOV (all forms), MOVS, STOS, LODS, CMPS and SCAS with
REP, REPE and REPNE, shifts and rotates (including RCL and RCR through carry), the ALU
group (ADD, OR, ADC, SBB, AND, SUB, XOR, CMP) with registers and
immediates, TEST, XCHG, INC, DEC, NOT, NEG, MOVZX, MOVSX, with segment,
operand size and address size prefixes. A REP string instruction is one
fault. A long forward STOS or MOVS runs a page and a plane at a time where
that gives the same bytes (`string_run`): clearing the screen and copying
a picture into it take about 300 times fewer instructions than byte by
byte (QEMU `-icount`, 16,000 bytes in four planes). An instruction the decoder does not know makes the VM wait for
the full screen (the log says which one), as a mode it does not know;
so does an operand past 64 KiB of its segment (32-bit addressing), which
the CPU does not allow in V86 mode.

Kernel code that works for the VM reaches the same pages without the
emulator. A DOS file read with its buffer in planar video memory goes
through the write logic byte by byte (`vvga_kwrite`), as the CPU's
`REP MOVSB` would: every plane the map mask selects gets every byte
(Dangerous Dave 2 loads its levels into spare video memory this way).
Files on a CD or another FSD's drive and MSCDEX's sector reads (INT 2Fh
AX=1508h, read long) go the same way (`read_dta` in `kernel/kfsdos.c`,
`isofs_read`).
Any other kernel access there faults and gets an ordinary page for a
while (`vvga_kfault`), filled from the plane a read sees, or for a write
from the first plane the map mask selects. Before the VM or the window
looks at the virtual VGA again, the bytes that changed go through the
write logic above and the page is gone (`kflush`).

Turning chain-4 off or on (sequencer register 4) moves the memory
between the two layouts as the VGA addresses it (plane = address AND 3,
offset = address / 4), so a game that sets mode 13h and then unchains it
runs in the window too.

**DPMI programs.** A DPMI client's INT 10h reaches the window the same
way, whether it comes as an INT from protected mode or as a call of the
real-mode vector (INT 31h/0302h, as DOS/4GW passes it on): the host runs
it through a V86 stub that executes INT 10h, so `vm_int10` sees it. INT
16h goes the same way, to `vm_int16`: a client that waited for a key did it
inside the BIOS, where the kernel does not switch VMs, and the desktop
stood still until a key came.

A client that draws in planar video memory from protected mode (Doom in
its unchained mode 13h) gets the full screen first: such games are made for
a fast card, and a fault for every byte is slow. When the user brings it
back into the window with Alt+Enter, it goes on there: the emulator
decodes 16-bit and 32-bit code with the client's selectors, and touches
only memory the client itself may use (`mem_ok`).

**Ports.** Ports 3C0h-3CFh and 3DAh of a windowed VM come to its virtual
VGA (the attribute flip-flop, which reading 3DAh resets; DAC read and
write indexes; 16-bit `OUT DX, AX` to an index and data pair). The CRTC
(3D4h/3D5h) was already virtual for the text modes. In a text mode the
window keeps the sequencer, graphics, attribute, miscellaneous and DAC
registers too and reads back what the program wrote, as a VGA does (an
EGA's are write-only, and setup programs such as MK3's tell the two apart
so); the text on screen still comes from the BDA and text memory.
GFXTEST checks it (18). `INS` and `OUTS`, alone or with REP, work on every
trapped port of a V86 program (`string_io`, `kernel/v86.c`): programs load
the palette with `REP OUTSB`. DEVTEST checks them. A mini-VDD may
[take a port over](cleanroom/vdd.md#taking-over-a-vga-port): its handler
then sees these accesses first.

**Retrace.** Bit 3 of 3DAh (vertical retrace) in a windowed VM follows
the clock: 70 frames a second, the retrace about 1 ms of each frame.
Bit 0 toggles on every read and is on during the vertical retrace.
Programs time things in frames: the Sound Blaster drivers of The 7th
Guest wait 34 frames for the card's test interrupt, which never came
when every read was a new frame. GFXTEST checks both (14, 15).

**Timer ticks.** Drawing in planar memory costs a program in a window far
more than on a card. Flashback draws in its timer handler, 400 times a
second, and ends the interrupt at the PIC first; when the handler took
longer than the timer's period every time, each tick came inside the one
before until the BIOS's stack was used up, and the VM ended with a page
fault. At most four ticks may now be open at once, the next waits for an
IRET, as VTD does it in 9x (`tick_room`, `kernel/vm.c`): the game gets
slower and goes on.

**Asking for a key.** INT 16h AH=01h in a window lets the other VMs run
first, but only once for each question. It used to ask again after every
turn of the desktop, which always has work, so a program that empties the
key buffer before its first picture (Flashback) stayed black.

**The BIOS.** The VM's video BIOS would program the real card (and some
BIOSes keep their own mode state), so while the virtual VGA is in a
graphics mode the kernel answers the INT 10h functions programs use
there: 01h-03h cursor, 05h page, 06h/07h scroll, 08h-0Ah characters,
0Bh palette, 0Ch/0Dh pixels, 0Eh teletype (DOS output goes through it),
0Fh mode, 10h attribute registers and DAC (00h-03h, 07h-09h, 10h, 12h,
13h, 15h, 17h-1Bh), 13h write string, 1Ch (not supported), 4F03h. The
rest (font information, display combination, VBE information) only
reads and still goes to the BIOS. A mode set back to a text mode gives
the window its text screen again.

### Reading a character in graphics modes

INT 10h AH=08h uses the cursor on page BH without moving it. The window
reads the eight pixels of each glyph row. Nonzero pixels form a mask
which is compared with the VM's font through INT 43h, or INT 1Fh for
characters 80h–FFh in the 8-row font. AX is zero for a blank cell or
an unknown pattern. For a match AL is the character and AH the colour.
Reading the pixels also accounts for changes made after the BIOS drew
the glyph.

The same `check_cell` routine passed in a Windows 98 SE DOS window
(QEMU Pentium III, 64 MiB, Cirrus) and in win98rw on the 486/Cirrus
and Pentium III/standard VGA profiles. At column 3, row 2 in modes
04h, 0Dh, 10h, 12h and 13h, the blank cell gave 0000h, character 80h
in colour 1 gave 0180h and A in colour 3 gave 0341h. Changing the
upper left pixel of A gave 0000h. In mode 13h A in colour E3h gave
E341h. GFXTEST failure 29 covers these cases and the cursor position.

## The window

DOSPRMPT reads the picture with `W98RW_DosVmGraphics` (INT 2Fh
AX=D90Eh): a 16-byte header (mode, memory layout, width, height,
changed, character height), the DAC and one byte per pixel, a DAC index
after the attribute controller (palette registers, colour plane enable,
colour select, pel mask). The size is what the CRTC shows (horizontal
display end, vertical display end, maximum scan line and double
scanning, offset, start address), so tweaked modes show at their size.
The lower part of a split screen (line compare), byte and pixel panning,
and the bit that keeps panning out of the lower part count too, so smooth
scrolling is smooth in the window. A change of a CRTC register alone makes
a new picture.
The screen header of `W98RW_DosVmScreen` has flag 20h while the window
shows graphics. The window asks for the picture only when something
changed and draws it with `StretchDIBits`: 320-pixel modes and modes of
up to 300 lines at double size.

**The mouse.** The window hands the pointer over in the picture's pixels
(`W98RW_DosVmMouse` with a cell size of 0); INT 33h turns them into the
mode's virtual screen (640 wide). The window shows the system's pointer;
in [full-screen mode 13h](MOUSE.md#full-screen-mode-13h) the mouse
driver draws the default pointer.

**Colours.** On a 256-colour screen the window realizes the DAC's 256
colours as its palette, in the foreground when it is active, so a game
looks as it does on the full screen. It did not until 25.12: the picture
was drawn with the 20 colours of the system (Duke Nukem 3D on the 486
image, whose desktop has 256 colours).

**The keyboard.** The window gives the VM a key's make code when it goes
down (again for each repeat) and its break code when it goes up, as
USER32 reports them from the kernel's key events, so a game sees how
long a key is held: Rayman reads a table of held keys once a frame and
missed keys whose make and break came together. Keys still held when
the window loses the focus go up.

**Marking and copying.** Dragging (or Shift-dragging while the program
has the mouse) marks a rectangle of the picture; Enter or the right
button copies it to the clipboard as a 256-colour DIB (`CF_DIB`) with
the DAC's colours. Paste (the right button with nothing marked) types
the clipboard's text, as in text modes.

## The VBE window function

Real-mode programs that switch banks often call the window function the
mode information names (4F01h, WinFuncPtr) instead of INT 10h AX=4F05h.
SeaVGABIOS's entry for that call starts with CLI and returns with RETF,
so the caller goes on with interrupts off; The 7th Guest then waits for
ever for a frame its timer counts. A VESA BIOS leaves IF as it was. The
kernel passes 4F01h through a stub of its own and puts its own entry in
WinFuncPtr: it makes the call as INT 10h AX=4F05h, whose IRET gives the
caller its flags back (`vbe_int10`, `kernel/vm.c`). GFXTEST check 17.

## VBE protected-mode interface

DOS/4GW games that use VESA modes (Warcraft II) ask INT 10h AX=4F0Ah for
the VBE 2.0 protected-mode table and call its SetWindow entry for every
bank. Some BIOSes (SeaVGABIOS in QEMU) report VBE 3.0 but have no 4F0Ah,
and such games then call a null address. When the BIOS fails 4F0Ah for
a DPMI client's real-mode call, the kernel answers with its own table in
global V86 memory: SetWindow, SetDisplayStart and SetPrimaryPalette, each
a few instructions that call INT 10h 4F05h/4F07h or write the DAC ports.
The log says `dpmi: VBE protected-mode interface from the kernel`.

QEMU's standard VGA lists 72 VBE modes; Warcraft II copies the list into
a fixed buffer that holds fewer and crashes. Run it
with `-vga cirrus`.

## Full screen and back

Alt+Enter (or `W98RW_DosVmRequestFullScreen`) asks USER32 for the
screen. For a VM with graphics in its window, USER32 sets the VM's mode
with the BIOS (without clearing) instead of text mode 3, then the kernel
loads the video memory, the DAC and the state registers, and the timing
registers the program changed from the mode's defaults (so a program's
own tweaks survive and the BIOS's timings stay where it did not touch
them). The VM's copy of the video BIOS's own state bytes (40:B9h-BDh)
comes from the GUI's VM, which has just set the mode.

When a VM leaves the screen (Alt+Enter, `W98RW_DosVmFullScreen(vm,
FALSE)`) in one of the modes above, the kernel reads the card back into
its virtual VGA: registers, DAC, the four planes (or the linear memory)
and goes on with it in the window. In any other graphics mode Alt+Enter
does nothing, as before.

## Tests

`GFXTEST.COM` (`tests/gfxtest.asm`), run by `DOSPRMPT /T` in its window:
mode 4 (direct writes and the BIOS), mode 13h (linear memory, the DAC
through the ports and the BIOS, BIOS pixels and teletype, the mouse in
graphics), mode 12h (write modes 0 with set/reset and XOR, 1 and 2, read
modes 0 and 1, the BIOS's 8 × 16 characters, a file read by DOS into
one plane and into all four, and with `cd.iso` in a drive, as in the
`video` group, a file and a sector of it into all four), full screen and back in
mode 12h with the picture checked again, copying a block as a bitmap,
mode X with string instructions over page ends and overlaps and shifts
(the same checks pass on QEMU's own VGA), mode 0Fh, a split screen with
panning in mode 0Dh, and mode X drawn by a 16-bit DPMI client, which goes
to the full screen, waits there for a key in protected mode, and draws on
in the window. It also empties the key buffer, which must end. DOSPRMPT
checks the pixels of the picture it gets. `DOSWTEST` checks that a mode
the window cannot show (VESA 101h) still waits for the full screen.
On the Cirrus test disk, `GFXTEST /R /T` runs before W98RW and checks
RCL and RCR directly on VGA in mode 12h and mode X. The same routine
runs in the DOS window (V86 in both modes, DPMI in mode X). It compares
byte, word and doubleword memory operands with register results for
both incoming carry values, checks neighbouring bytes and compares
CF, SF, ZF, AF and PF, plus OF for one bit. The counts include zero,
a whole turn through carry and a masked count of 32. DOSPRMPT checks
the resulting 81h and 20h on all four planes as pixels, including
after a full-screen switch. The initial switch on drawing in protected
mode remains deliberate. These checks passed locally on QEMU 486 with
Cirrus and Pentium III with standard VGA using the 486 build.

The earlier graphics probes are in the private helpers repository,
`templates/qemu/dosgfx`.

### Text mode panning

In a mode 03h DOS window on Windows 98 SE (QEMU Pentium III, Cirrus),
write attribute register 13h through 3C0h after resetting the flip-flop
on 3DAh. The values 4 and 7 read back at 3C1h. The same five rows of
letters and solid cells occupied identical positions in all three
captures (480 × 50 pixels). win98rw also renders the text from the cells
without shifting it. GFXTEST checks register readback and restores 8
(failure 31). Graphics mode panning has a separate pixel check.

## Left

- VESA modes in a window: not planned, Windows 98 SE refuses them too.
- Full-screen graphics cursors outside standard mode 13h and custom masks.
- Speed of planar drawing a byte at a time in a window: each access is a
  page fault. Full screen is not affected.
