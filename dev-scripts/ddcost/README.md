# Developer scripts: cost of DirectDraw calls

Not part of the build, the tests or CI. `DDCOST.EXE` measures what the
DirectDraw calls that games make cost, so that win98rw can be compared with
Windows 98 SE on the same QEMU profile
([ddraw-games.md](../../docs/directx/ddraw-games.md#cost-of-the-calls-games-make)).

    DDCOST [WxHxBPP...] [=TEXT]

It goes full screen in each mode (640x480x8, 640x480x16 and 320x200x8 without
arguments) with a primary, one back buffer, and surfaces in system and video
memory, and times 68 calls with `QueryPerformanceCounter`: the small ones
(IsLost, GetSurfaceDesc, the retrace), Lock and Unlock, plain and keyed
BltFast in the sizes of the games' logs, Blt with stretching and colour fills,
Flip, palettes, colour keys, GetDC and the creation of surfaces. The last row
is [a frame of a match in Worms Armageddon](../../docs/directx/ddraw-games.md#a-frame-of-worms-armageddon). A call is
repeated for 10 ms three times and the fastest round counts. `=TEXT` leaves
only the rows whose name has TEXT in it; it is the last argument and may have
spaces.

Every row goes to `DDCOST.TXT` next to the program and to the debug console
(port E9h, QEMU's `-debugcon`), with the result when it is not `DD_OK`:

    DDCOST: mode 640x480x8 back video offscreen video
    BltFast system>back 640x176 | 319084 ns
    ...
    DDCOST done

The timed loop is between the markers that
[`qprof.sh`](../../scripts/qprof.sh) counts between, so with one row the
profile is of that call alone.

Build (no C runtime: the mingw runtime has CMOV, which the Pentium MMX of
the P-MMX profile lacks):

    i686-w64-mingw32-gcc -Os -march=i486 -nostdlib -s -e _start@0 -mwindows \
        -o DDCOST.EXE dev-scripts/ddcost/ddcost.c -lddraw -luser32 -lkernel32 -lgcc

Run it from `StartUp` (Windows 98) or a `SHELL.INI` autostart (win98rw) on
QEMU `-cpu pentium,mmx=on -m 64 -vga cirrus -icount shift=3,sleep=off
-debugcon file:e9.log` and stop QEMU at `DDCOST done`. The numbers repeat to
the nanosecond. For the comparison win98rw has to run with the driver files
that Windows 98 uses; otherwise two drivers are compared.
