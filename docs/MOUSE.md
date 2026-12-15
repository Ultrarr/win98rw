# The mouse

Windows 98 has its own mouse driver, so the desktop and the DOS boxes
have a mouse without a DOS driver such as `MOUSE.COM`. win98rw does the
same with three parts:

| Part | Where | What it does |
|---|---|---|
| The kernel's PS/2 driver | `kernel/input.c` | IRQ 12, the PS/2 auxiliary port, the IntelliMouse wheel; each packet becomes an event in the input queue (vendor API 410h–413h) |
| The desktop's mouse | `w32/user32/msg.c` | USER32 reads a DOS driver (INT 33h) when one is loaded, else the kernel's queue; it moves the cursor and makes the mouse messages |
| The mouse of a DOS window | `kernel/vmouse.c`, `apps/dosprmpt/` | INT 33h for the programs in DOS windows, fed by the window or, full screen, by the kernel's driver; marking, copying and pasting text in the window |

## The desktop

USER32 resets INT 33h when it first needs the mouse. When no DOS driver
answers, it starts the kernel's PS/2 driver (vendor API 413h) and from
then on reads its events (411h) every time it looks for input: the
movement, the buttons in the order they changed, and the wheel
(`WM_MOUSEWHEEL` to the window with the focus, 120 a notch). The
movement is in counts of the mouse; as with Windows 98's default
settings (`SPI_GETMOUSE` 6, 10, 1), a move of more than 6 counts at once
goes twice as far.

With a DOS driver (CuteMouse) the desktop reads INT 33h as before: the
two drivers would fight over the port, so the kernel's driver then stays
off.

While DirectInput has the mouse exclusively, or while a DOS VM has the
whole screen (after display event 2 or 8, until event 1), the events
are read but make no messages and do not move the cursor.

### Moving and sizing windows

`w32/user32/sizemove.c`. As in Windows 98, a press on a window's caption
or sizing border goes through `WM_SYSCOMMAND`: `DefWindowProc`'s
`WM_NCLBUTTONDOWN` sends `SC_MOVE + HTCAPTION` for the caption and
`SC_SIZE + WMSZ_LEFT .. WMSZ_BOTTOMRIGHT` for the border's edges and
corners, so a program can take the command for itself, or send it to
drag a window without a caption. Move and Size in the system menu
(Alt+Space) send `SC_MOVE` and `SC_SIZE` with no edge: the keyboard
moves the window then.

`DefWindowProc`'s `SC_MOVE` and `SC_SIZE` run a modal loop on the
thread's queue with the window holding the capture, so it works the
same with the kernel's driver and with a DOS driver:

- `WM_ENTERSIZEMOVE` first, `WM_EXITSIZEMOVE` last; `WM_GETMINMAXINFO`
  once when sizing, whose tracking limits hold for every step;
- each step sends `WM_MOVING` or `WM_SIZING` (the edge in `wParam`) with
  the new rectangle in screen coordinates, which the window may change;
- the left button let go or Enter ends it; Esc or the right button puts
  the window back where it was;
- the arrow keys move the pointer 8 pixels (1 with Ctrl). For Size from
  the keyboard the first arrow picks the edge, an arrow across it the
  corner, and the pointer jumps there;
- the pointer keeps the move or size arrows (no `WM_SETCURSOR` while the
  loop runs) and, for a child window, stays in its parent;
- other messages (timers, posted messages, paints) are dispatched.

"Show window contents while dragging" (`SPI_GETDRAGFULLWINDOWS`, setting
`DRAGFULL` on the win98rw Settings page, [SETTINGS.md](SETTINGS.md)):
on, the window moves at every step and the windows it uncovers paint
then; off, an outline (the frame's width, inverted through a half-tone
brush) moves and the window moves once, at the end. The default
(`AUTO`) is on with a Pentium or later and off on a 486, where repainting
the windows below at every step is slow. `SPI_SETDRAGFULLWINDOWS`
changes it until win98rw restarts.

A maximized or minimized window does not move, as in Windows 98; Move
and Size are grey in its system menu, and Size is grey for a window
without a sizing border.

The kernel's driver stops when the Win32 side ends and while a DOS
program started from the desktop has the machine (`DOSRUN.md`); USER32
starts it again with the desktop.

## INT 33h in a DOS window

A VM that the GUI starts in a window gets the kernel's INT 33h: its
vector points to a stub of the kernel, so a program that looks at the
vector finds a driver, and a program that chains to it gets there too.
The state belongs to the VM: a program in one window does not move the
mouse of another window or the desktop's.

The interface is the Microsoft mouse driver's as documented for
programmers. Implemented:

| AX | Function |
|---|---|
| 00h, 21h | reset: AX = FFFFh, BX = 2 buttons; cursor hidden, in the middle of the screen, the full screen as the range, no handler |
| 01h, 02h | show and hide the cursor (a counter, shown at 0) |
| 03h | position and buttons; BH = wheel notches since the last call (toward the user positive, as CuteMouse) |
| 04h | set the position |
| 05h, 06h | presses and releases of a button since the last call, and where the last one was |
| 07h, 08h | horizontal and vertical range |
| 0Ah | the text cursor: BX = 0 with the screen and cursor masks; a hardware cursor (BX = 1) keeps ours |
| 0Bh | the motion counters in mickeys since the last call |
| 0Ch, 14h | set or swap the event handler (CX the event mask, ES:DX the handler) |
| 0Fh | mickeys per 8 coordinates (8 and 16 by default) |
| 10h | hide the cursor while it is in a region |
| 11h | CuteMouse's wheel check: AX = 574Dh, CX bit 0 = a wheel |
| 13h | the double speed threshold (full screen only) |
| 15h–17h | the size of the state, save and restore it |
| 1Ah, 1Bh, 1Dh, 1Eh | sensitivity and display page: kept and returned |
| 1Fh, 20h | disable and enable |
| 24h | version 8.05, a PS/2 mouse |
| 26h | the virtual screen's size |
| 2Ah | the cursor counter, hot spot 0, 0, a PS/2 mouse |

Coordinates are those of the virtual screen: in text modes 8 per row
and 8 per column with 80 columns (16 with 40 columns), so 640 × 200 for
80 × 25; in graphics modes 640 wide and the mode's height. In text modes
positions are whole cells.

**The cursor.** In text modes the cell under the pointer becomes (cell
AND screen mask) XOR cursor mask, 77FFh and 7700h unless the program
sets others; when the pointer leaves the cell, or the program hides the
cursor, the cell gets its old value back unless the program wrote there
meanwhile. A mode set (INT 10h AH=00h) forgets the drawn cell, as the
BIOS clears the screen. Graphics modes get positions and events but no
drawn cursor: in a window the system's pointer shows where it is
([DOSGFX.md](DOSGFX.md)); full screen, the programs that need a graphics
cursor drawn by the driver are left for later.

**The event handler** is called as a far procedure on the VM's own stack
the next time the VM runs with interrupts enabled and no virtual
interrupt is waiting: AX the events (bit 0 move, 1/2 left press/release,
3/4 right, 5/6 middle, 7 the wheel), BX the buttons with BH the wheel,
CX and DX the position, SI and DI the motion in mickeys. It returns
with RETF to a second stub, which puts the VM back where it was. One call
at a time: events that come during a call wait for the next.

**When a program ends** (INT 21h AH=4Ch, INT 20h), a handler in its
memory is dropped, and if it was the program that reset the driver, the
driver goes back to its reset state: no handler is ever called in freed
memory, and the window gets the mouse back for marking text.

**Where the movement comes from.**

- In a window, DOSPRMPT hands over the pointer's position in its client
  area with the character cell's size and the buttons, for every mouse
  message (INT 2Fh AX=D90Bh, `W98RW_DosVmMouse`). The kernel turns it
  into virtual coordinates and mickeys (as many as the ratio of function
  0Fh gives for the distance).
- Full screen, the kernel's PS/2 driver hands over each packet: one
  mickey per count, doubled past the double speed threshold.

With a DOS driver loaded under win98rw (CuteMouse), the windows still
get the kernel's INT 33h, but a full-screen DOS VM gets no movement: the
kernel's PS/2 driver is off then.

## Marking, copying and pasting in the DOS window

As QuickEdit in Windows 98: while the program in the window does not use
the mouse (it has not reset INT 33h), or while Shift is held, dragging
with the left button marks a block of text. Enter or the right button
copies it to the clipboard (`CF_TEXT` in the ANSI code page and
`CF_OEMTEXT`; one line per row, trailing blanks dropped), Esc drops it.
The right button with nothing marked pastes the clipboard's text: it
goes into the VM's BIOS keyboard buffer as typed keys (INT 2Fh AX=D90Ch,
`W98RW_DosVmPaste`), converted to the OEM code page, each line ending in
Enter; what does not fit in the 15-key buffer follows as the program
reads.

DOS programs that use the clipboard themselves (INT 2Fh AX=1700h-1709h,
as in a Windows DOS box: editors, file managers) share it with Windows
programs: the DOS window copies `CF_TEXT` and `CF_OEMTEXT` between the
kernel's copy and USER32's clipboard
([cleanroom/dosclip.md](cleanroom/dosclip.md)). `DOSPRMPT /T` checks it
with `CLIPTEST /T` (`tests/cliptest.asm`) both ways.

The screen header (INT 2Fh AX=D906h) says in its byte 11 whether a
program uses the mouse (1) and shows its cursor (2), so the window knows
where the mouse goes.

## Without the desktop

A DOS program that has the machine to itself, such as a VCPI game whose
extender owns the interrupts, gets no INT 33h from the kernel:
`DOSMOUSE.COM` is a small real-mode driver on the BIOS pointing device
services for that case ([VCPI.md](VCPI.md#the-mouse)).

## Tests

- `DITEST /T` (test image): while DirectInput has the mouse exclusively
  the cursor does not move; afterwards `scripts/qemu-input.py` moves the
  mouse by 10, 20 and −5, 0 through the QEMU monitor, and the cursor must
  go 15 right and 40 down (the first move doubled). Then the mouse drags
  DITEST's window by its caption and its bottom right corner (the
  window must follow the pointer exactly, with `SC_MOVE + HTCAPTION`,
  `SC_SIZE + WMSZ_BOTTOMRIGHT`, `WM_MOVING`, `WM_SIZING` and one
  `WM_ENTERSIZEMOVE`/`WM_EXITSIZEMOVE` pair), the keyboard moves it with
  the outline (three Right, one Down, Enter: 24 and 8 pixels), and Esc
  puts it back.
- `DOSPRMPT /T` runs `MOUSTEST /T` (`tests/moustest.asm`) in its window:
  MOUSTEST checks the driver's answers and the drawn text cursor, then
  waits while DOSPRMPT moves the pointer to column 10, row 5, clicks and
  turns the wheel; it checks the handler's call, the press and release
  counts and positions, the wheel, the motion counters and setting the
  position. Then DOSPRMPT marks a line with mouse messages, checks the
  clipboard, pastes a command and waits for its output.

By hand: [TESTING.md](TESTING.md), "Shell and programs".
