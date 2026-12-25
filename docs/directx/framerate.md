# The frame counter

`DDRAW.DLL` can count the frames of a full-screen program, show the rate
in the top left corner of the screen and write a report. It is off by
default. Turn it on with **Frame counter** on the **win98rw Settings**
page or with `W98RW_FPS` ([SETTINGS.md](../SETTINGS.md)): `1` the screen,
`2` the report, `3` both. A program reads the setting when it starts.

It covers programs in DirectDraw's exclusive mode, and Direct3D 3 to 9
with them, because they all show their frames through DirectDraw. GDI
programs, windowed programs and overlays are not counted. DOS programs
are out of scope by decision.

## What counts as a frame

- **Page flips.** Every accepted `Flip` of the primary is a frame. This
  is exact. While a program flips, its other drawing on the primary does
  not count.
- **Drawing on the primary** with `Blt`, `BltFast` or `Lock`. The program
  does not say where a frame ends, so this is an estimate. A frame begins
  when an update covers at least half of the current frame's largest one
  again, or comes more than 100 ms after the last. A full-screen copy
  with a pointer over it is one frame, and so are ten bands. A program
  that locks the whole primary several times for one picture gets a number
  that is too high. One that locks it once and never unlocks it gets none.
- **`GetDC` on the primary** counts only while the program does nothing of
  the above, since it often draws a line of text over a frame. Colour
  fills never count.

## The numbers

The rate is the number of frames over the time they took, taken anew as
soon as a second has passed, in tenths. A gap of more than a second between
two frames (loading, a menu that waits) is a pause: it is left out of the
rates and counted separately. The clock is `QueryPerformanceCounter`.

`C:\FPS.TXT` gets a block for each run in one display mode, added to
the end. Every number in the rows stands for one second, twenty to a row, so
a scene can be found again in a longer run:

```
GAME.EXE 640x480x8, 2026-12-25 14:05
20.1 19.8 21.0 20.7 18.9 ...
average 20.1, lowest 18.9, highest 21.0, 1210 frames in 60 s, 1 pauses of 4 s, by page flips
```

The rows are written once a minute and when the program leaves full screen,
changes the mode or ends. The last line comes only then, so a program that
is killed leaves its rows without it.

## The digits

A box of 32x9 pixels, 64x18 from 512 pixels of width on, yellow on black.
At 8 bpp the colours are the nearest ones in the primary's palette. The box is
made only when the number or the palette changes. Before a flip it is
copied onto the page about to be shown. A program that draws on the primary
gets it again after each update that touches it, which can flicker.

The digits are in the program's own surface. A program that reads the
corner back from the screen finds them there. With a display driver that
works in the background, the copy waits for the drawing to end, so a fast 3D
card can be slowed down a little; use the report alone (`2`) to measure one.

## Cost

Time added to a frame by an emulated 486 (QEMU, `-icount shift=5`, 32 ns
an instruction), 300 flips without waiting for the retrace, 60 copies:

| Setting | `Flip` | full-screen copy to the primary, 640x480x8 |
|---|---|---|
| `0` | 0 (109 µs in all) | 0 (2560 µs in all) |
| `2`, report | 44 µs | 22 µs |
| `1` or `3`, digits | 66 µs at 320x200x8, 86 µs at 640x480x8, 94 µs at 640x480x16 | 60 µs |

At 30 frames a second 94 µs is 0.3 % of the time. The emulator does not
count the wait for a real card's memory: the digits are 288 bytes at
320x200x8 and 1152 at 640x480x8, so a card that takes 5 MB/s adds about
60 and 230 µs. This has not been measured on real hardware.

With the setting off, the hooks only test a variable. Once a minute the
report's rows are written to the disk, which takes one frame longer.

## On Windows 95 and 98

`make fpscount` builds `build/fpscount/DDRAW.DLL`, a stand-in that counts
the same way and writes the same report, to compare a game on both systems:

1. Copy it into the game's folder, next to the program. DirectX must be
   installed.
2. Run the game. `C:\FPS.TXT` has the report. There are no digits on the screen.
3. Delete `DDRAW.DLL`, and `DDRAW_.DLL` if there is one, from the folder to stop counting.

The stand-in passes every call on to the system's `DDRAW.DLL`. Where Windows
gives it itself instead, as it loads one module of a name into a process, it
copies the system's DLL next to itself as `DDRAW_.DLL`. The folder must be
writable then. For a fair comparison use the stand-in on win98rw too, or
`W98RW_FPS=2`: both write only the report. Do not use both at once, or every
frame is written twice.

The system's own DLLs import from `DDRAW.DLL` too: `DSOUND.DLL` of DirectX 6.1
on Windows 95 its `VidMem` functions, Direct3D and `DDRAWEX.DLL` others. Windows
may bind them to the stand-in, so it exports every function that Windows 98 SE's
`DDRAW.DLL` does and passes the calls on. Without them such a game does not
start ("linked to missing export DDRAW.DLL:VidMemFini").

It wraps DirectDraw's objects as the [call logger](dxlog.md) does and has
its limits: a DLL that the game loads later may be bound to the system's
module, and objects made with `CoCreateInstance` or passed to an enumeration
callback are not seen. A game that is not counted leaves no report.

On Windows 98 SE (QEMU, Pentium MMX, Cirrus) `DXTEST /T /F` passes next to it:
the reported rates are within 6 % of the test's own count over 2.5 seconds.
Without the stand-in the test finds no report and fails. D3DTEST gives the same
results with and without it. On Windows 95 with DirectX 6.1
(86Box) X-COM: UFO Defense starts and its page flips are counted. One earlier run
there left no report, for a reason not found.

## Code and tests

`w32/ddraw/fps.c` has the hooks and the digits, `w32/lib/framereport.c` the
report and the choice of what counts, `tools/fpscount/` the stand-in with
wrappers from `tools/dxlog/gen.py --count`. `w32/lib/framerate.c` has the
arithmetic without any DirectDraw in it, checked by `make check-ddraw`
(`tests/host/frtest.c`). `DXTEST /T /F` with `W98RW_FPS=3` shows frames by
flips and by copies at a known rate, looks for the digits in the corner and
nowhere else, and compares the report (`make test-ddraw`). Without
`W98RW_FPS`, next to the stand-in, it checks the report alone.
