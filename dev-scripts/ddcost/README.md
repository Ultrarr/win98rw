# Developer scripts: cost of DirectDraw polling calls

Not part of the build, the tests or CI. `DDCOST.EXE` measures what the
DirectDraw calls that games poll every frame cost, so that win98rw can be
compared with Windows 98 SE on the same QEMU profile
([ddraw-games.md](../../docs/directx/ddraw-games.md#cost-of-polling-calls)).

It sets 640x480x8 full screen with a primary flip chain of one back buffer
and times, with `QueryPerformanceCounter`:

| Row | Calls |
|---|---|
| `IsLost` | 20000 on the primary |
| `GetVerticalBlankStatus` | 20000 |
| `GetScanLine` | 20000 (the result is printed too) |
| `WaitForVerticalBlank(BLOCKBEGIN)` | 120 |
| `Lock+Unlock back` | 2000 pairs on the back buffer |
| `Flip(WAIT)` | 120 |

It writes `DDCOST.TXT` next to the program, one line per row:
`Flip(WAIT) 9931 ns per call (result 00000000)`.

Build (no C runtime: the mingw runtime has CMOV, which the Pentium MMX of
the P-MMX profile lacks):

    i686-w64-mingw32-gcc -Os -march=i486 -nostdlib -e _start@0 -mwindows \
        -o DDCOST.EXE dev-scripts/ddcost/ddcost.c -lddraw -luser32 -lkernel32 -lgcc

Run it from `StartUp` (Windows 98) or a `SHELL.INI` autostart (win98rw) on
QEMU `-cpu pentium,mmx=on -m 64 -vga cirrus -icount shift=3,sleep=off`,
quit QEMU about 20 s after the program ends (both systems write the file
lazily) and read `DDCOST.TXT` with mtools.
