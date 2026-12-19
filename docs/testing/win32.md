# Win32

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

`W32RUN W32TEST` is a console program that works through our
`KERNEL32.DLL`: memory, files, modules, two child processes, threads,
events, mutexes, semaphores, critical sections, preemption of a thread
that calls nothing, structured exceptions (handlers, RtlUnwind, a child
process that crashes). Expect `W32TEST: PASS`. Check 103 includes
[`SleepEx(0, TRUE)`](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleepex).
With an APC queued it must run the callback and return
`WAIT_IO_COMPLETION`. With no APC it must return zero and give a
ready thread a turn. The test checks the peer's exit code without
blocking on its handle. See the [86Box startup check](../BENCH.md#zero-time-alertable-sleep).

<a id="shared-dll-data"></a>

Checks 130–134 in W32TEST load two DLLs built from `tests/w32tdll.c`
with the same unavailable preferred address. W32TMIX keeps the
counter in a private .bss. W32TSHR marks all writable sections shared.
Only W32TSHR should relocate into win98rw's shared arena. A child
first refuses process attach, retries, increments the same counter as
the parent and unloads its copy. It loads the DLL once more and leaves
it to process exit. After the parent's last FreeLibrary, reloading must
start the count again. See the [Windows 98 SE comparison](../cleanroom/win16-display.md#dlls-with-shared-writable-sections).

Check 142 copies W32TEST to `C:\W32 SP` and starts the copy with
`CreateProcess(name, NULL, ...)`: a program name with a blank and no
command line. The child must see its name in quotes as its whole command
line, one word, as MechWarrior 2's `SPLASH.EXE` needs when it starts the
game from `C:\Program Files`. The debug port shows each Win32 start as
`CreateProcess: <command line> -> started`.

W32TEST opens 30 files at once. On a disk of your own,
`FDCONFIG.SYS` (or `CONFIG.SYS`) needs `FILES=40`
or more, as on our images, or it stops with `FAIL 72`. `W32RUN CRTTEST`
is an ordinary C program through our `MSVCRT.DLL`; checks 24-36 look up
by name the calls Windows 98's `MSVCRT.DLL` has beyond the basics
(finding files, `_dup`, drives, `_ecvt`, the extra math, `_spawnl` of
itself, the wide calls, the C++ classes' vftables and `type_info`).

Run `W32RUN W32TEST /CPU` in the test directory to see the x86 family
and [Win32 processor features](../BUILD.md#processor-information-at-run-time).
The output includes the model and stepping for Pentium and later.
Checks 123–125 compare GetSystemInfo and IsProcessorFeaturePresent to
an independent CPUID query, with an EFLAGS.ID check first. The full
W32TEST also runs these checks. On the same i486 build in QEMU,
`-cpu 486` gave family 4 with CX8, MMX and TSC all clear. With
`-cpu pentium3,mmx=off,tsc=off` family 6 had only CX8 set.

`W32RUN GUITEST` is a windowed program through our `USER32.DLL` and
`GDI32.DLL`. The screen switches to 640x480 graphics and the program runs
its checks (windows, drawing with pixel checks, mapping modes, curves and
paths, metafiles recorded and played back, messages, timers, the
controls, MessageBox, menus, resources, a second GUITEST as a separate
process, a third one that crashes and its fault box, a second thread with
its own window), then leaves a "GUITEST: all checks passed" window: you
can type in it, select with the mouse and keys (Tab, arrows, space), open
the menu (Alt+letter, F10, the mouse), move the window and resize it by
its frame. The Close button or Esc closes it and the program prints
`GUITEST: PASS`. Another resolution or depth: `SET W98RW_VIDEO=800x600`
or `SET W98RW_VIDEO=800x600x16` before starting (the video card needs
such a VBE mode; without the variable the mode of the control panel's
Display page is used, 640x480x8 at first).

GUITEST /T checks 153–157 compare the initial 8 bpp system palette
and [16-bit GDI pixels](../cleanroom/ati-base.md#gdi-pixel-colours) with
Windows 98 SE. Check the result of SetPixel, GetPixel and
GetNearestColor and the underlying DIB words for RGB555 and RGB565.
Copy a pixel into a 32-bit DIB and another back to 16 bits. Look for
`desktop palette and 16-bit pixels: PASS` before the window tests.

GUITEST /T checks 159–163 cover [system and halftone palettes](../cleanroom/ati-base.md#system-and-halftone-palettes)
at 8 bpp and after switching to 16 bpp. They check the order of all
256 colours, the flags, partial reads, the default palette handle
and the effect of selecting a DIB section into a compatible DC.
The same test with GDI32 from e4d4a62 fails at check 159.

GUITEST /T checks 164–166 inspect 4×4 RGB555 and RGB565 DIB sections
after FillRect and a partial PATINVERT with a shifted brush origin.
They compare the [stored words](../cleanroom/ati-base.md#solid-brushes-at-16-bpp)
directly, including a dark colour that must give solid black.

GUITEST /T checks 167–169 use the same 16-bit DIBs. Draw the
interior of four shapes under R2_XORPEN, mask a source with a
shifted brush using MERGECOPY, then double the source dimensions
with SRCCOPY and PATPAINT. Check both the brush phase and bit 15
against the [SE comparison](../cleanroom/ati-base.md#brushes-in-shapes-and-source-blits).

GUITEST /T checks 170–173 read the RGB565 words of a 23×13 ellipse,
an even-sized ellipse with NULL_PEN and a rounded rectangle with
8×8 corners. The clipped XOR case checks that the pen acts on
the [brush already on the edge](../cleanroom/ati-base.md#ellipse-and-rounded-rectangle-outlines).

GUITEST /T checks 174–175 encode X and Y in adjacent nibbles of
the source word. Compare all 256 destination words in RGB555 and
RGB565 after [16-bit stretching](../cleanroom/ati-base.md#stretchblt-sampling-at-16-bpp).
Cover the four stretch modes, odd destination X, the spare bit,
a one-pixel size change and a clipped reduction in X combined
with expansion in Y.

GUITEST /T checks 176–180 use [one 16-bit bitmap](../cleanroom/ati-base.md#stretchblt-within-one-bitmap)
as both source and destination. Check the complete output of an
in-place expansion and a reduction around a hole. Use XOR to
distinguish the order of the extra row, column and corner. An
incomplete source group must leave its destination word unchanged.
Finally move an unscaled rectangle down one row through a split
clip and check all the words again.

GUITEST /T checks 181–188 cover [mirrored 16-bit copies](../cleanroom/ati-base.md#mirrored-stretchblt-at-16-bpp).
Reflect an expansion on both axes, reduce in place with AND and
XOR around a hole, then compare equal and unequal negative widths.
Use OR to reduce fourteen columns to one. Leave the destination word
unchanged for a group extending past the right edge of the source.
Reverse a row in place and check the spare bit of RGB555. Reflect
7×8 to 8×7 to distinguish ordinary stretch sampling from the
one-pixel shortcut.

GUITEST /T checks 189–197 exercise [StretchDIBits at 16 bpp](../cleanroom/ati-base.md#stretchdibits-at-16-bpp).
Use a nonzero source Y in each storage order, then check equal
negative widths and the signed row count. Compare SRCCOPY with
SRCINVERT for 7×8 to 8×7. Pass the destination bits as input to
a reflection, a copy around a hole and a packed reduction. Check
the words on either side of a pair boundary. Keep a separate
SetDIBitsToDevice check for the top-down scan-line origin.

GUITEST /T checks 198–201 cover [RGB555 and RGB565 conversions](../cleanroom/ati-base.md#converting-rgb555-and-rgb565).
Check white and an odd green level after BitBlt. Compare a one-pixel
change with a reduction at odd X. Reverse eight pixels with
SRCINVERT to check that conversion precedes the raster operation.

GUITEST /T checks 202–207 cover [16-bit and true-colour transfers](../cleanroom/ati-base.md#scaling-between-16-bit-and-true-colour-dibs).
Copy the RGB555 spare bit to 32 bpp and back. Inspect the fourth
byte across an excluded area and a row boundary. Clip a negative
width to its last column and compare the two stretch calls.
Expand to a 13-pixel BGR row and reduce back to 16 bits. Check
the padding separately.

GUITEST checks 149–151 show a topmost tool window without activating
it, show a splash screen, then close it. The tool window must stay
inactive. This covers the [Jazz Jackrabbit 2 startup](../GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
without requiring a game or a particular display driver.

Any Win32 program of your own starts the same way: `W32RUN PROGRAM.EXE
arguments`. On a 486 and Pentium the kernel emulates Pentium Pro
instructions (CMOV, FCMOV, FCOMI) if a program uses them; CPUID does not
change. To turn the emulation off: `SET W98RW_P6EMU=0` before starting
`W98RW`.

## API gaps

A program that imports a function our DLLs do not export still loads.
When `tools/w32stubs.py` knows the function (from Wine's `.spec` files:
the Windows 98 DLLs' exports and the size of their arguments), the
import is bound to a stub that behaves like the stubs of Windows 98
itself: it returns 0 (or -1 for the functions that return a handle that
way, `CreateFileW`, `FindFirstFileW`, ...), sets
`ERROR_CALL_NOT_IMPLEMENTED` and logs `W32RUN: DLL!function is not
implemented: it fails as on Windows 98` once. An import it does not know
raises exception C0000139 when called, as before. Regenerate the table
after adding exports:

    python3 tools/w32stubs.py WINE_SPEC_DIR build WIN98_EXPORTS.tsv > w32/kernel32/stubtab.c

`tools/apigap.py` lists what is still missing: `apigap.py exports DIR`
writes the exports of a Windows 98 installation (names and ordinals
only) as the reference, `apigap.py imports DIR` the imports of a game's
or program's files, and `apigap.py gap REF.tsv build [IMP.tsv]` what of
either our DLLs lack. Functions that Windows 98 really implements are to
be implemented for real; the soft stub is a safety net, logged so that
the gap shows.

## Shared VirtualAlloc on Windows 98

W32TEST checks 126–129 cover the Windows 9x allocation flag 08000000h
used by the [Rage Pro HAL](../cleanroom/win16-display.md#win16-escape-during-driverinit).
The child allocates 138A8h bytes, writes the first and last bytes and
exits with the address. The parent queries the allocation, reads both
bytes, frees the block and reserves two pages at that address. After
committing both pages and decommitting just the first, VirtualQuery
must report separate runs. Committing the first again reads back zero.
The same test failed at 126 on the previous KERNEL32 and passed on
the i486 build in QEMU with both 486 and Pentium III CPUs.

The control on Windows 98 SE used the Rage Pro PCI profile in 86Box.
With PAGE_READWRITE and flags 08003000h, requests for 28h and 138A8h
bytes returned 8250D000h and 82865000h. VirtualQuery reported
MEM_PRIVATE, MEM_COMMIT, PAGE_READWRITE and lengths 1000h and 14000h.
A child read and changed a byte at the same address. A second check
passed an allocation from the child to the parent as above. After
the child exited, the parent could still read its byte and release
the allocation. With 08002000h a two-page reservation reported
MEM_RESERVE and PAGE_NOACCESS. A plain 3000h request for 28h bytes
returned 00750000h. The addresses illustrate placement on that boot.
win98rw uses its own [shared arena](../STRUCTURE.md#address-space).

## Heap damage

W32TEST 111–117 exercises empty heaps, partially committed arenas,
allocations in multiple arenas, a different heap's handle, a freed
block, coalescing and the shared heap. `HeapValidate(h, 0, NULL)` walks
the blocks in arena order and checks their sizes, links and the hint
used by first-fit allocation. With a pointer it also checks that the
address starts a live block in that heap. The normal build can check
the layout this way. Finding writes into a freed block's body needs the
diagnostic build below.

System DLLs (DirectDraw, Direct3D, DirectSound, USER32, GDI32) keep their
objects on KERNEL32's shared heap, as Windows 98 does. A program that
still uses an object a DLL has already freed (a reference count that is
too low) writes into that shared heap, and another process may hang or
crash much later. KERNEL32 then logs `heap ... is damaged` instead of
looping. To find such a write, build with the heap checker:

    make images MINGW="i686-w64-mingw32-gcc -DK32_HEAPCHECK"

Every block then gets a guard after its end, a freed block is filled with
FEh and keeps the addresses of the calls that made and freed it, and heap
calls check the guards and the freed blocks. The first damage found is
logged to the debug port as `heapcheck: ...` with both addresses; a
program that calls a method of a freed COM object crashes at once, at an
address made of code bytes. Wine's conformance tests
(`scripts/winetest.sh`) are a good load for it: they check the reference
counts of the DirectX objects.

### Wine sequence through D3D9 stateblock

H01 uses the first 23 entries of [winetest.lst](../../tests/wine/winetest.lst)
in file order, starting at `DDRAW_T.EXE d3d` and ending at
`D3D9_T.EXE stateblock`, inclusive. Keep the preceding tests, including
the ones expected to crash, in the same boot. Use a fresh build
directory for the 486 binaries with `K32_HEAPCHECK`. Start each
repeat from the same clean disk snapshot and compare the sequence
of `WINETEST:` start lines with the list. Check the entire log for
`heapcheck:`, heap damage and `WORSE`, even when the runner passes.

On b63936f three separate QEMU boots ran this sequence with the
Wine 11.0 DirectX tests. The local test disk used the system image
as a DOS base, the rebuilt 486 modules in the root, and the startup
commands and 32-bit desktop from [winetest.sh](../../scripts/winetest.sh).
The emulated CPU was a Pentium III with 64 MiB and SB16. All three
logs matched the order, ended with `WINETEST: PASS (23 tests)` and
had no heap diagnostics or regressions. Each D3D9 stateblock run
reported 14,463 tests, 89 failures and zero skips, matching the
recorded allowance. This result covers the sequence through
stateblock, not the rest of the Wine suite.
