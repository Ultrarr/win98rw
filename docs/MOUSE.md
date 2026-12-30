# The mouse

Windows 98 has its own mouse driver, so the desktop and the DOS boxes
have a mouse without a DOS driver such as `MOUSE.COM`. win98rw does the
same with three parts:

| Part | Where | What it does |
|---|---|---|
| The kernel's PS/2 driver | `kernel/input.c` | IRQ 12, the PS/2 auxiliary port, the IntelliMouse wheel; each packet becomes an event in the input queue (vendor API 410h–413h) |
| The desktop's mouse | `w32/user32/mouse.c` | USER32 reads a DOS driver (INT 33h) when one is loaded, else the kernel's queue; it moves the cursor and makes the mouse messages |
| The mouse of a DOS window | `kernel/vmouse.c`, `apps/dosprmpt/` | INT 33h for the programs in DOS windows, fed by the window or, full screen, by the kernel's driver; marking, copying and pasting text in the window |

## The desktop

USER32 resets INT 33h when it first needs the mouse. When no DOS driver
answers, it starts the kernel's PS/2 driver (vendor API 413h) and from
then on reads its events (411h) every time it looks for input: the
movement, the buttons in the order they changed, and the wheel
(`WM_MOUSEWHEEL` to the window with the focus, 120 a notch). The
movement starts at one pixel per count. The Windows 98 SE test desktop
reported `SPI_GETMOUSE` 0, 0, 0 and `SPI_GETMOUSESPEED` 10. In the
Porsche menu a PS/2 packet of (67,51) moved the pointer from the top
left to (67,51) on SE. GUITEST 213 checks the same relative move.

`SPI_SETMOUSE` changes the two thresholds and the acceleration level.
With level 1 the first threshold doubles movement. With
level 2 crossing both thresholds quadruples it. As on Windows 98 SE the
three values are kept as signed 16-bit words, which `SPI_GETMOUSE`
returns, and any other level but 0 works as 1: Unreal's level of 10000h
becomes 0, no acceleration. The PS/2 queue and
relative `mouse_event` use the same settings. Absolute input bypasses
them.

`SPI_SETMOUSESPEED` takes a speed from 1 to 20. At 10, the default, a
count is one pixel. Each speed is a number of 32nds of that, and what is
left over goes into the next movement. Both calls save their values when
the program asks for it (`SPIF_UPDATEINIFILE`): `MouseThreshold1`,
`MouseThreshold2`, `MouseSpeed` and `MouseSensitivity` in
`HKCU\Control Panel\Mouse`, which USER32 reads at the start.

With a DOS driver (CuteMouse) the desktop reads INT 33h as before: the
two drivers would fight over the port, so the kernel's driver then stays
off.

On the 56a5 with the Award BIOS, the 8042 command byte can be 47h
even with no driver and no movement reporting. When the auxiliary
clock and IRQ are already enabled and no IRQ owner is registered,
the kernel polls the PS/2 status reply before taking the port.
See [the DirectInput description](directx/dinput.md).

USER32 tracks how much each process added to the shared `ShowCursor`
count. A process exit withdraws that contribution, including unmatched
calls to hide the cursor. GUITEST 212 checks that the parent's count
survives a child hiding the cursor twice and exiting.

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
| 00h, 21h | Both resets return AX = FFFFh and BX = 0005h as in a Windows 98 SE DOS box. The cursor starts hidden at the centre, with the full screen as the range and no handler. |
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
| 11h | The CuteMouse wheel query leaves AX, BX, CX and DX unchanged, as in Windows 98 SE. |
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

**The cursor.** In a window the desktop draws the pointer. INT 33h
tracks visibility and position without changing the text at B800h.
On entry to full-screen text mode a visible pointer changes the cell
to (cell AND screen mask) XOR cursor mask. The masks default to 77FFh
and 7700h. Moving or hiding the pointer, setting a video mode or
returning to the window restores the saved word unless the program
wrote there meanwhile. Switching screens preserves the show/hide count.
In a graphics window the desktop draws the cursor. See
[full-screen mode 13h](#full-screen-mode-13h).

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
  the cursor does not move. DITEST then sets level 1 acceleration with
  a threshold of 6. For the two moves (10, 20) and (−5, 0) sent by
  `scripts/qemu-input.py`, only the first doubles. The cursor must go
  15 right and 40 down. DITEST restores the original mouse settings
  before the drag tests. The mouse drags
  DITEST's window by its caption and its bottom right corner (the
  window must follow the pointer exactly, with `SC_MOVE + HTCAPTION`,
  `SC_SIZE + WMSZ_BOTTOMRIGHT`, `WM_MOVING`, `WM_SIZING` and one
  `WM_ENTERSIZEMOVE`/`WM_EXITSIZEMOVE` pair), the keyboard moves it with
  the outline (three Right, one Down, Enter: 24 and 8 pixels), and Esc
  puts it back.
- `MOUSTEST /C` checks just the two resets and the wheel query in a DOS
  window. It needs no input from DOSPRMPT. `MOUSTEST /T` runs the same
  checks before setting its event handler. Check 2 covers AX and BX on
  reset, check 3 covers all four registers on the wheel query.
- `DOSPRMPT /T` runs `MOUSTEST /T` (`tests/moustest.asm`) in mode 03h
  (80×25). With the pointer shown over an X at column 40, row 12,
  MOUSTEST reads B800:07D0 directly. DOSPRMPT checks the same cell in
  the screen snapshot and verifies that INT 33h still reports a visible
  pointer. Expect 1E58h in the window, 6158h full screen and 1E58h back
  in the window (MOUSTEST checks 5, 19 and 21). F triggers the full-screen
  read. After `MOUSTEST: FULL`, DOSPRMPT returns to the window and sends R.
  It waits for `MOUSTEST: BACK` before moving the mouse, since a move
  could otherwise restore the cell and hide a failed return.
  MOUSTEST hides the pointer and verifies the
  underlying cell (1E58h) before and after INT 10h AX=0083h (set mode 3
  without clearing) first full screen and then after mouse input in the
  window. Failure 18 means the cell was already wrong before the call.
  Failures 16 and 17 identify the full-screen and windowed calls.
  Back in the window DOSPRMPT moves the pointer to column 10, row 5, clicks and
  turns the wheel. MOUSTEST checks the handler's call, the press and release
  counts and positions, the wheel, the motion counters and setting the
  position. Then DOSPRMPT marks a line with mouse messages, checks the
  clipboard, pastes a command and waits for its output.

For H07, `make test CPU=486 TEST_GROUPS=main PROFILES=486` includes
`W32RUN DOSPRMPT /T /K`. The extra switch asks `scripts/qemu-input.py`
to send `sendkey alt-ret 55` at READY, `sendkey f 55` once full screen
and `sendkey alt-ret 55` again at FULL. The driver waits 1.2 s after
the first chord to exercise keyboard repeat. DOSPRMPT checks that Alt and
Enter are up in full screen (check 69). It watches the foreground window
and screen for 1.2 s after the return, then checks both keys again with
GetAsyncKeyState (check 67). It requests `sendkey r 55` for the
last cell read. The main run requires `DOSPRMPT: Alt+Enter round trip: PASS`
and `MOUSTEST: BACK 1E58 6158 1E58`. For a standalone test without
the monitor, `/T` still uses the VM API.

In a focused run on QEMU 11.1.93 (486, 20 MiB,
standard VGA, SeaVGABIOS), the kernel at `6da3a19` passed the full-screen
call and the return to the window, then failed check 17. The window's
`vm_int10` called `text_reset`, which always cleared all eight pages.
With AL bit 7 honoured, two consecutive runs passed on the same boot,
including command echo, mouse input and EXIT.

### H07 comparison with Windows 98 SE

On the same QEMU profile, Windows 98 SE (`VER` 4.10.2222, first boot
on standard VGA, adapter restart deferred) stopped at the original
`MOUSTEST /T` check 2. INT 33h reset returned FFFFh and five buttons.
The old test expected two. A separate DOS probe, H07B.COM, used the same
binary on all three systems without requiring a specific button count or
wheel extension.

Start in mode 03h, page 0. Write 1E58h at B800:07D0 and show the mouse
at (320, 96). Press Alt+Enter, then F to run the mode set. Press
Alt+Enter again, then R to sample the window before moving the mouse.
Click column 10, row 5, move the DOS pointer to (160, 96) with INT 33h
and repeat the mode set. Each time hide the pointer, read the cell,
save the BIOS cursor with AH=03h, issue INT 10h AX=0083h, restore the
cursor with AH=02h and read the cell again.

| Observation | Windows 98 SE | win98rw 6da3a19 | win98rw with H07 fix |
|---|---|---|---|
| Cell under the visible pointer, window / full screen / back | 1E58 / 6158 / 1E58 | 6158 / 6158 / 6158 | 1E58 / 6158 / 1E58 |
| Hidden pointer, full-screen call | 1E58 → 1E58 | 1E58 → 1E58 | 1E58 → 1E58 |
| Hidden pointer, windowed call after return | 1E58 → 1E58 | 1E58 → 0720 | 1E58 → 1E58 |

Each completed run registered a left press at (80, 40). The restored
BIOS cursor matched its saved position (column 0, row 2 full screen
and row 5 in the window). On win98rw a Space after the click let
the polling loop finish. On SE the result repeated after EXIT and a
fresh MS-DOS Prompt.

With 55 ms presses in both directions, SE stayed windowed after the
second Alt+Enter. With only the text fix, win98rw returned to VM 1
and immediately switched back to VM 2 (check 66 in `/T /K`). The
earlier cell measurements used a 1 ms press on entry to avoid this.
USER32 ignored the releases of the first chord once DOS had the screen
and kept repeating Enter with Alt set.

USER32 now accepts releases for keys pressed on the desktop and suspends
desktop repeat while DOS owns the screen. With Enter released after DOS
took the screen but before Alt came up, the kernel's hotkey handler could
still swallow scan code 9Ch. A trace showed USER32 repeating Enter on
return (check 65). The handler now passes that release to the input
queue without giving the DOS VM an unmatched break code.

Both `/T /K` and `/T` passed on the same boot. A separate H07B.COM run
on the corrected kernel used 12 pairs of 55 ms Alt+Enter presses before
R, then EXIT and one more pair in a fresh DOS prompt. The log recorded
exactly 13 switches to VM 2, each followed by a return to VM 1. Both
samples matched the SE cell, BIOS cursor and click readings.

Before the mouse fix the 55 ms runs read 6158h in all three views.
The revised MOUSTEST failed check 5 on that kernel as soon as it
showed the cursor. In `kernel/vm.c`, `set_focus` now removes the
software cursor before copying video memory to the window and draws
it after mapping the incoming full-screen VM. In `kernel/vmouse.c`,
`draw` leaves a window's text memory alone. The same H07B.COM binary
gave the SE sequence twice, including after EXIT.

#### Full-screen mode 13h

In a Windows 98 SE DOS session on QEMU (Pentium III, 64 MiB, Cirrus),
switch to full screen in mode 03h before selecting mode 13h. Confirm the
switch on the VGA output. A maximized DOS window still uses the desktop
pointer. Fill 320 × 200 with colour 3, reset INT 33h, set (321, 100)
and show the pointer. Function 03h reports (320, 100). The tip at
pixel (160, 100) is black, (161, 101) is colour 15 and 96 bytes change.
Moving the pointer to (639, 199) restores the centre and changes only
the last pixel. The reported X is 638. Hiding restores the entire fill.

GFXTEST checks the same move in a DOS window switched to full screen
by DOSPRMPT (failure 30). In win98rw the driver checks the VGA memory
layout before touching A000h and restores the sequencer and graphics
controller indices. It saves the background of the one visible pointer
and leaves pixels overwritten by the application alone. This covers the
default arrow on the standard linear mode 13h screen only. Custom masks,
planar modes and unchained mode X remain open.

#### INT 33h capability queries

Run `MOUSTEST /C` from an MS-DOS Prompt. On the same QEMU 486 profile
the same COM file failed check 2 on the previous win98rw kernel and
passed on SE and the corrected kernel. A separate register trace matched
for these calls in a window, full screen and back. It included a wheel
query with zero inputs to distinguish preserved registers from fixed
return values.

| Call | Before the query fix | Windows 98 SE | Corrected win98rw |
|---|---|---|---|
| AX=0000h or 0021h, result AX BX | FFFF 0002 | FFFF 0005 | FFFF 0005 |
| AX=0011h, BX CX DX=B55B C33C D77D, result AX BX CX DX | 574D 0000 0001 D77D | 0011 B55B C33C D77D | 0011 B55B C33C D77D |
| AX=0011h, BX CX DX=0, result AX BX CX DX | 574D 0000 0001 0000 | 0011 0000 0000 0000 | 0011 0000 0000 0000 |

The reset count describes the virtual driver. The input path still
supplies left, right and middle buttons. The SE probe saw no wheel
events on this setup when QEMU sent `mouse_move 0 0 1` and
`mouse_move 0 0 -1`. win98rw keeps its existing wheel input in BH
of function 03h and event bit 7 for programs using those extensions.
Function 11h no longer advertises the CuteMouse signature.

By hand: [TESTING.md](TESTING.md), "Shell and programs".
