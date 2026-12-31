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
game from `C:\Program Files`. The second start gives the same path as the first words of the
command line, without quotes. The debug port shows each Win32 start as
`CreateProcess: <command line> -> started`.

What `GetCommandLine` gives the child, measured on Windows 98 SE on 25 December 2026:

| `CreateProcess` gets | The child sees |
|---|---|
| no program, a command line | the command line without the blanks at its beginning |
| the same, and the name has blanks but no quotes (`RE SULT.EXE a`) | the name in quotes: `"RE SULT.EXE" a`, not its full path |
| a program and a command line | the command line as it is, blanks at the beginning and an empty one included |
| a program and `NULL` | the full path that was found, in quotes only if it has blanks |

3DMark 99 starts `Result Browser.exe FILE` that way. Without the quotes its browser took the second word for the file and
answered "Unsupported file type".

Check 148 creates a mixed-case directory and a lowercase 8.3 file.
On VFAT, FindFirstFileA must return the original spelling alongside
the uppercase alias, including after a reopen through that alias.
The check also covers duplicate names, rename and removal.
Use a writable C: drive with no existing `C:\W32Case`.

W32TEST opens 30 files at once. On a disk of your own,
`FDCONFIG.SYS` (or `CONFIG.SYS`) needs `FILES=40`
or more, as on our images, or it stops with `FAIL 72`. `W32RUN CRTTEST`
is an ordinary C program through our `MSVCRT.DLL`; checks 24-36 look up
by name the calls Windows 98's `MSVCRT.DLL` has beyond the basics
(finding files, `_dup`, drives, `_ecvt`, the extra math, `_spawnl` of
itself, the wide calls, the C++ classes' vftables and `type_info`).
Check 22 compares `strftime` with [Windows 98 SE](#strftime-strtoint-and-streams-in-memory).
Check 37 writes to an unbuffered stream and looks at the file after each call.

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

### The clipboard

Build `make build/FORMATS.EXE` for the comparison on Windows 98 SE.
This is the same code as the checks in
[`GUITEST`](../../tests/guitest/formats.c). Run on a disposable desktop
because it empties the clipboard. The standalone program prints each
difference and then `FORMATS: done` to port E9h. The comparison used
QEMU, Pentium III, 64 MiB and Cirrus VGA, with the Pentium MMX build
of the win98rw DLLs.

With ANSI text alone, the open clipboard holds one format. Closing it
adds the locale and OEM text. The OEM copy reads back as the same ASCII
string. Unicode text must be supplied explicitly. GUITEST also checks
that a supplied Unicode string survives closing and reopening the clipboard.

More rules of SE, which `APIPROBE /G:clipb` checks:

- **Who has it open.** `OpenClipboard` succeeds again for the window that has it open, from any
  thread, and fails for any other window, for 0 too. The other calls work for any thread
  while it is open. They fail without a last error.
- **Formats.** The order is that in which they came. When the clipboard is closed, Windows adds
  what it can make: `CF_LOCALE`, `CF_OEMTEXT` and `CF_TEXT` from text, `CF_DIB` and `CF_BITMAP`
  from each other, the two metafile formats from each other. It never adds
  `CF_UNICODETEXT`. A second `SetClipboardData` of a format takes the first one's place.
- **Whose memory.** `SetClipboardData` copies memory, and the handle stays the program's; bitmaps,
  palettes and enhanced metafiles go in themselves. `GetClipboardData` gives a copy of a size that divides by 32.
  A format of the range `CF_PRIVATEFIRST` wants real memory too.
- **Promises.** `SetClipboardData(f, 0)` answers 0 and promises the format. The owner gets
  `WM_RENDERFORMAT` when somebody asks for it or for a format made from it, and the viewers hear nothing of that. A window that is
  destroyed gets `WM_RENDERALLFORMATS`, and what it does not render goes.
- **Viewers.** `WM_DRAWCLIPBOARD` comes when the clipboard is closed after a change, not at the
  change. `SetClipboardViewer` refuses a window that is none.

Left as they are: a metafile picture made from an enhanced metafile has its size here, 0 by 0 on SE;
a window destroyed while it has the clipboard open and owns it hears `WM_RENDERALLFORMATS`
there; `GetClipboardData` in a thread without it sets the last error to 0 there. A
`GMEM_MOVEABLE` handle is its memory's address here, so programs cannot see the difference
between handle and pointer that Wine's `test_string_data` looks for.

### Icons and pictures

The other comparisons in `FORMATS` cover these calls.

- `CopyImage` with `LR_COPYRETURNORG` returns the same 32×32 cursor at
  its own size. At 16×16 the new handle describes an icon.
- At half size, a monochrome DIB keeps a black pixel if any pixel in
  the 2×2 block was black. An RGB555 DIB becomes a 24-bit DIB and
  takes the lower right pixel of each block. For a 4×4 bottom-up
  bitmap with green values numbered 1 to 16 in memory, the top row
  reads 10 and 12, the bottom row 2 and 4, in units of eight.
- With a monochrome DDB selected, `PatBlt` with `PATCOPY` uses the
  text and background colours for an 8×8 monochrome DDB pattern.
  For `PALETTEINDEX` in the default palette the bit is the low bit
  of the index, zero for an index past the end.
  A wider or taller pattern keeps its bits even with those colours
  reversed or both mapping to white.
- A screen DC still reports `OBJ_DC` and the same resolution and colour
  count after `ReleaseDC`. DESKTOPHORZRES, DESKTOPVERTRES and VREFRESH
  are zero. GDI32 caches the DC with its drawing state reset.
- `CreateDIBSection` takes 16-bit RGB565 masks. Reversed RGB565, both
  orders of 4:4:4 and 6:6:6, reversed RGB888 and RGB101010 return NULL
  and clear the bits pointer.
- An [enhanced metafile DC](../cleanroom/metafile-dc.md) reports a display.
  The description survives conversion to a WMF and back.

More rules of SE, which `APIPROBE /G:icons` checks:

- **`CreateIconIndirect`** wants a mask. An icon's hot spot is its middle, whatever the structure says; a cursor keeps its own. A 1-bit colour bitmap gives an icon of 1 bit:
  `GetIconInfo` then gives one bitmap twice as high and no colour bitmap. A colour section
  keeps its depth.
- **`CopyImage` of a bitmap** makes a new one, with `LR_COPYRETURNORG` too. 1 bit stays 1 bit, the desktop's depth gives a
  device bitmap, any other depth a DIB section of the same depth. `LR_CREATEDIBSECTION` always gives a section, of
  24 bits for more than 8. `LR_MONOCHROME` makes white what is bright, green counting twice.
- **`CopyImage` of an icon** gives the same handle only with `LR_COPYRETURNORG` and the size it
  has. The hot spot is scaled with the picture.
- **Handles that are none.** `DestroyIcon` and `DestroyCursor` answer TRUE, `CopyIcon` and
  `GetIconInfo` fail, none sets a last error. The pointer that is shown can be destroyed: the arrow takes its place.
- **`GetCursorInfo`** wants the right `cbSize`. `DrawState` draws an icon at its own size.

Left as they are: the pointer and `ShowCursor`'s count belong to a thread on SE
([H20](../plan/win32.md#h-stability-and-compatibility), postponed), and an icon 0 by 0 has a mask one pixel high there, ours two.

### Wine comparisons by function

On 28 December 2026, a local diagnostic build of the Wine 11.0 tests
logged the failure counter before and after each top-level function.
The five test sources used the project's compatibility headers and a
GUI launcher with output on port E9h. After a stop on SE, reboot and
omit the function that stopped to reach later ones. The comparison
uses one result per function, including functions that skip all checks.
It uses neither the child exit code nor a count from a partial function.
QEMU ran a Pentium III with 64 MiB, Cirrus VGA on SE and standard VGA
on win98rw. The different displays and the launcher can affect results.
These are local diagnostics, separate from the [full Wine runs](../directx/winetest.md#the-system-dlls).

| Group | Functions compared | Failures on win98rw | Failures on SE |
| --- | ---: | ---: | ---: |
| dc | 14 | 46 | 67 |
| clipboard | 5 | 145 | 152 |
| cursoricon | 14 | 880 | 884 |
| metafile | 20 | 347 | 439 |

SE stopped in `test_boundsrect`, `test_data_handles` and
`test_child_process`, respectively. The `cursoricon` count can vary
with the pointer. Both systems passed all 68 checks in
`test_Image_StretchMode`. There were ten failures on win98rw before
the change to half-size bitmaps. Cursor visibility across threads
still differs in `test_ShowCursor`.

The metafile comparison covers the first 20 functions that completed
through `test_emf_extpen`. SE stopped in `test_emf_BitBlt`,
`test_emf_ExtTextOut_on_path`, `test_emf_blit` and
`test_emf_StretchDIBits`. The win98rw run reached the end of all 50
functions (1323 failures). The numbers include comparisons with
NT metafile records. In particular, `test_ExtTextOut` runs more checks
here than on SE.

The single `dib` function has no comparable total. It writes through
the result of creating a 32-bit DIB with ten bits per colour without
checking for failure. A separate probe with masks 3FF00000h, 000FFC00h
and 000003FFh returned a null bitmap on both systems.

### Drawing checks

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

GUITEST /T check 286 stretches [a bitmap of 8 bits onto itself](../cleanroom/ati-base.md#the-same-at-8-and-24-bits):
larger, with SRCINVERT, smaller in both combining modes and mirrored.

GUITEST /T check 287 fills, inverts and blits through a region like a comb and compares the
pixels with the same done rectangle by rectangle. A large DIB section must begin black.

GUITEST /T check 288 stretches one DIB section onto another at 8, 24 and 32 bits, mirrored too, by
[SE's rule](../cleanroom/ati-base.md#between-two-surfaces-at-8-24-and-32-bits); checks 158 and 247 use it as well.

GUITEST /T check 289 compares 14 raster operations under four brushes at 8 to 32 bits with their
truth tables, bit by bit, and `GetDIBits` from 8 bits to 16, 24 and 32 with the colour table.
Check 290 stretches pictures whole and through clip regions of one row: the first go through
[code made for the row](gd5429.md#stretches-with-code-made-for-the-row), the others through the loops, and both must have the same pixels.
Check 291 draws 8-bit pictures of every width up to 70 onto 16, 24 and 32 bits, at every place in a dword, and works the
colours out itself ([how they are drawn](../BENCH.md#pictures-of-8-bits-on-deeper-surfaces)).
Check 292 draws small 8-bit pictures under raster operations with single colours and patterns, and works the bits out itself ([how they are drawn](../BENCH.md#small-pictures-under-pattern-brushes)).
Check 298 fills rectangles in DIB sections of 8 to 32 bits under two pattern brushes in turn, which are replaced, moved and given other colours, and works the pixels out itself.
Check 293 writes text at 24 and 32 bits, in four fonts, cut by a region and with the program's own distances, and copies between the two; the pixels must be the same.
Check 294 copies and stretches between 16 and 24 or 32 bits ([how fast they are](gd5429.md#copies-between-16-and-32-bits-a-pixel)) and compares them with single pixels.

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
Check 297 draws parts, first lines and bands of a DIB in both storage orders with `SetDIBitsToDevice`, directly and through a
metafile, and with `SetDIBits`, and compares rows and answers with [those of Windows 98 SE](../cleanroom/dib-rows.md).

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

## Less common exports

`tools/apiprobe/apiprobe.c` (APIPROBE.EXE) calls exports of KERNEL32,
GDI32 and USER32 that few programs use and logs one line for each case. The lines of
Windows 98 SE (the QuickInstall image of the [bench method](../BENCH.md),
in QEMU) are in `apiref.h`; `APIPROBE /T /C` compares a run with them, in
the main run and in `make test-apis`. Without switches it also writes
`C:\APIPROBE.LOG`; group names (`stubs`, `process`, `memory`, `pipes`,
`gdi`, `colours`, `fot`, `files`, `protect`, `drives`, `owner`, `share`,
`locks`, `lockbox`, `masks`, `times`, `attr`, `view`, `mfile`, `subst`, `levels`, `user`, `events`,
`classes`, `settings`, `fibers`, `bounds`, `pics`, `dclife`, `records`
([metafiles, bounds and pictures](../cleanroom/metafile-dc.md)), `clipb`, `icons`, and `spool`, `printer` and `modem` for a
machine [without a printer and a modem](../cleanroom/no-printer.md)) run only those. `/D:x` lets `share`, `attr`,
`view`, `mfile`, `locks`, `masks` and `times` work on drive x instead of C:. `subst` and `locks` also start `APIPROBD.COM`, which has to lie next
to it (both in the root of C: or on the `PATH`).
Remake the file after a deliberate change with
`tools/apiprobe/mkref.py WIN98.LOG WIN98RW.LOG > tools/apiprobe/apiref.h`.

What SE does, beyond the documentation:

- **Stubs.** Most wide-character calls of KERNEL32 and GDI32, and calls
  such as `CreateIoCompletionPort`, `CopyFileEx`, `GetProcessTimes` and
  `CreateNamedPipe`, exist and fail with `ERROR_CALL_NOT_IMPLEMENTED`.
  Ours are exported and fail the same way (`stub98.c` in both DLLs).
- **Fibers.** A fiber starts with an empty handler chain. When its
  function returns, or the running fiber is deleted, the thread ends.
- **Write watching** (`MEM_WRITE_WATCH`). `GetWriteWatch` counts the pages
  of the range that lie in the region, also when the range goes past its
  end. A commit cannot ask for watching, only the reserve can. The kernel
  tells the pages by their dirty bit (vendor API 32Bh). `ReadFile` counts
  every page of its buffer as written, even if it reads nothing or the
  handle is bad.
- **Protections** (group `protect`). SE keeps one of three for a page:
  no access, read-only (also for the execute and execute-read ones) and
  read-write. `PAGE_NOCACHE` is dropped. `PAGE_GUARD`, `PAGE_WRITECOPY`,
  combinations and unknown bits fail with error 87, and so do unknown
  types (`MEM_RESET`, `AT_ROUND_TO_PAGE`) and `VirtualProtect` on pages
  that are not all committed. Committing a page again leaves its
  protection. A reserve inside a reservation fails with error 8.
  `VirtualFree` takes `MEM_RELEASE` without a size or `MEM_DECOMMIT`,
  nothing else. We keep the protection of each page of a `VirtualAlloc`
  region and show it in `VirtualQuery`, but
  [do not enforce it](../PLAN.md#decisions).
- **Views of a mapping** (group `view`). `VirtualQuery` shows
  `PAGE_NOACCESS` as the allocation's protection, `PAGE_READONLY` for the
  pages while there were only views for reading, and `PAGE_READWRITE` for
  all of them after the first view that can write. `VirtualProtect` changes
  what is shown of single pages. A mapping for writing needs a file opened
  for writing. A view for writing needs a `PAGE_READWRITE` mapping and one
  for copying a `PAGE_WRITECOPY` one. Otherwise the call gives error 87.
  Pages of a `SEC_RESERVE` mapping are there after `VirtualAlloc` commits
  them. SE shows a first view of a part only as long as that part is, we
  show the whole mapping. `VirtualFree` takes a `SEC_RESERVE` view apart on
  SE and is refused here.
- **Opens of one file, attributes** (groups `share`, `attr`): the rules are
  in [disk.md](../cleanroom/disk.md).
- **File masks** (group `masks`): what `FindFirstFile` finds by long and
  8.3 names, in [lfn.md](../cleanroom/lfn.md#wildcards). The group works in
  `C:\APIMASK.TMP`; a letter in the log is a file's place in `names`.
- **The file of a metafile** (group `mfile`). It is there from
  `CreateEnhMetaFile` or `CreateMetaFile` on, which fail if somebody has
  the file open. While it records, nobody opens an enhanced metafile's
  file, and a Windows metafile's can be read but not written. A closed,
  copied or loaded enhanced metafile keeps its file open for reading, and
  opens for writing give error 32 until `DeleteEnhMetaFile`. A Windows
  metafile lets go of its file when it is closed. These calls leave the
  last error alone when they succeed.
- **A drive that is not there** (group `drives`). Nearly every call gives
  error 3. B: is different: with one floppy drive SE has no B:, and each
  call has its own error, 15 or 5. DOS takes B: for A: there, asks on the
  screen for the other diskette and waits for a key, which stops the
  whole system. So KERNEL32 answers for B: itself (`no_floppy_b` in
  `path.c`) and no such name reaches DOS. `LoadLibrary` of a file that is
  missing gives 1157 on any drive.
- **Names of objects** (group `owner`). Events, mutexes, semaphores,
  waitable timers and file mappings share their names. Upper and lower
  case differ, a name has up to 260 characters, and a longer one gives
  error 123. Opening a name that is not there gives 123 as well (not 2),
  and a name of another kind of object gives 6.
- **Icons** (group `owner`). A program can make 1000 icons and more, and
  the icons it made with `CreateIcon` and did not destroy stay valid
  after it ends. Ours do the same: the table of icons grows on demand, up
  to 8192. An icon loaded from the program's own resources goes with it.
- **Named pipes.** With no network, a pipe of this computer cannot be
  opened (`ERROR_BAD_NETPATH`), nor waited for. The calls that take a
  pipe's handle check it and fail.
- **Miter limit.** A limit below 1 is refused and the old one is not told.
  A corner over the limit is cut square to its middle line. Group `mfpen`
  compares the limit and pens [in metafiles](../cleanroom/pens.md#pens-and-the-miter-limit-in-metafiles).
- **Colour spaces.** The default one names SE's sRGB profile by its full
  path. Without a colour module `SetICMMode(ICM_ON)` fails with error
  2300. A colour space that is selected cannot be deleted.
- **SUBST drives** (`DefineDosDeviceA`) are described in
  [subst.md](../cleanroom/subst.md).
- **Ordinals of KERNEL32.** 1 to 122 are calls without names, and
  `GetProcAddress` gives none of KERNEL32's exports by number (error 50);
  only a program's import table reaches them. Display drivers of S3,
  Matrox and Trident import 93, 97 and 98 to hold
  [the Win16 lock](../cleanroom/win16-thunks.md#72-the-win16-lock).
- **`FatalExit`** is a breakpoint: without a debugger the program ends
  with the message of a crash. Going on from it ends the program with
  code -1. A breakpoint's exception record has one parameter.
- **`UTRegister`** returns 0, sets no error and clears the caller's thunk.
- **`.FOT` files** are described in [fot.md](../cleanroom/fot.md).

Known differences: the protection of images and heaps is
not kept (`VirtualProtect` checks what it is asked for, and an image
shows 40h), nor is that of another process's pages; the profile's path is `C:\WINDOWS` in capitals;
`AddFontResource` sets the last error to 0; on SE `GetSystemTime` after
`SetSystemTime` in March was one hour earlier than what was set; DOS's table shows a
SUBST drive as [a redirected one](../cleanroom/subst.md#our-choices).

## strftime, StrToInt and streams in memory

What Windows 98 SE answers (QEMU, SMALLPRB of
[win98helpers](../TESTING.md#reusing-win98helpers), `templates/qemu/smallprb`),
and win98rw with it. CRTTEST 22 and COMTEST 27 and 29 check it.

- `strftime` in the C locale: `%c` is `12/24/26 03:05:07`, `%x` and `%X` its
  halves. `%#c` and `%#x` are long (`Thursday, December 24, 2026`), and `#`
  drops the leading zeros of a number. A letter it does not know gives
  nothing. It returns 0 when the text and its end do not fit. `%z` and `%Z`
  are the name of the time zone, which is `GMT` here unless `TZ` is set.
- `StrToIntA` and `StrToIntW` take digits or `-` and digits: a space or a
  `+` in front makes the answer 0. `StrToIntExA` and `StrToIntExW` skip
  spaces, tabs and line feeds, take either sign, and ignore the sign of a
  hexadecimal number.
- A clone of a stream on global memory (`CreateStreamOnHGlobal`) has its own
  position. The bytes and the size are shared: the clone sees the source
  grow, and `SetSize` on one holds for all.

## Locked byte ranges

`LockFile`, `UnlockFile` and INT 21h AH=5Ch as Windows 98 SE has them
(QEMU, APIPROBE's group `locks`), and win98rw with them on its FAT drives, through
IOS as well and with SE's own VFAT.VXD.
How ours works: [disk.md](../cleanroom/disk.md#locked-byte-ranges).

- **Lock.** A range that shares a byte with another, also one of the same
  handle, fails with error 33. A length of 0 succeeds and locks nothing.
  A high half other than 0 fails with 87. Ranges past the end of the file
  are fine, any access or share mode will do, and 3000 of them are.
- **Unlock.** Only a range that was locked, from its first to its last
  byte, by the same open in the same process; otherwise error 33.
- **Reads and writes** through another open that touch a locked byte fail
  whole with error 33, a count of 0 and the position as it was. A read
  counts only up to the end of the file. Of a write past the end only the
  bytes written count, not the gap.
- `SetEndOfFile` of another open fails if a range lies between the old and
  the new end. `CopyFile` fails and leaves no copy. `TRUNCATE_EXISTING`,
  `FlushFileBuffers` and `SetFileTime` do not look at ranges.
- **Views.** Mapping works. Touching a page with a locked byte raises
  `EXCEPTION_IN_PAGE_ERROR`, also for the process that locked it. When a
  changed page cannot be written, `FlushViewOfFile` returns 0 and leaves
  the last error alone.
- **Whose they are.** A duplicate in the same process is the same owner,
  and ranges stay until the last such handle is closed. A process that
  inherited the handle is another one: it is kept out, has ranges of its
  own, and these go when it closes its handle or ends.
- **DOS programs** share them with Win32 programs. A refused read, write
  or cut gives error 5, a refused lock 21h, and AH=59h then says 21h, class
  0Ah, action 2, locus 2. INT 24h is not called and no box is shown. The
  ranges go when the handle and its duplicates are closed or the program
  ends.
- **A CD** takes every lock and unlock and refuses no read.

Ours still differs: `ReadFile` takes an `OVERLAPPED` on any handle; AH=5Ch
with AL above 1 gives 21h (SE: 1); AH=59h after a bad handle keeps the
class of the error before.

### Inherited handle and duplicate

Group `locks`, the lines `heir`: a program inherits a file handle, makes a
duplicate of it, locks ten bytes at offset 700 and closes the two one after
the other. After every step the program that started it reads those bytes
through a separate open. On Windows 98 SE (QEMU), and in win98rw since
[H29](../plan/win32.md#driver-and-file-lifetimes):

- The range stays (error 33, 0 bytes read, position unchanged) until the
  last of the two is closed, whichever goes first and whichever of them
  locked it. If the program ends with one of them open, it goes then.
- The parent's own handle works afterwards and can lock the same bytes.
- When the parent closes its handle first, the child's stays good, and so
  does its range.
- A second `CloseHandle` of the inherited handle fails.
- A duplicate that the parent puts into a process that inherits nothing is
  that process's only handle: the range goes when it is closed.
- Handles from `_lopen` are not inherited.

Ours still differs: a process can go on using the value of an inherited
handle that it has closed while another process has it open. The same is
true of a handle that it did not inherit.

## The times of a file

`GetFileTime`, `SetFileTime` and `GetFileInformationByHandle` as Windows 98
SE has them (QEMU, 2026-12-25, APIPROBE's group `times`), and win98rw with
them on its FAT drives, through IOS as well. How ours works:
[disk.md](../cleanroom/disk.md#the-times-of-a-file).

- **What there is.** The creation time counts 10 ms, the last use is a
  date (00:00 local time), the last write counts two seconds. A time the
  directory entry does not have is 0, in `FindFirstFile` too.
- **Setting.** Creation and last use are cut to what the disk keeps. The
  write time goes up to the next two seconds as soon as it is 10 ms past
  the last, over midnight if need be. The three are set in the order of
  the arguments: one before 1980 or after 2107 fails with error 13
  (`ERROR_INVALID_DATA`), and those before it stay set. A `FILETIME` of 0
  changes nothing and succeeds.
- **Who may.** The handle needs write access, else error 5, even if all
  three arguments are `NULL`. A handle that is not a file's: error 6 from
  `GetFileTime`, 5 from `SetFileTime`.
- **Last use.** Closing any handle to a file, also one that only read it
  or did nothing, makes the last use today. The handle through which a
  program set the last use leaves it when it closes; another handle's
  close still changes it.
- **Last write.** `WriteFile` changes it when the file is flushed or
  closed, not at once. A time set after a write stays, a write after it
  counts again.
- `CopyFile`: the copy is made now and has the write time of the source.
  A file created again (`CREATE_ALWAYS`) keeps its creation time, and so
  does one that gets a new name. Attributes change no time.
- **On a CD** creation and last write are the recorded time and the last
  use is 0. `GetFileTime` gives the write time in steps of two seconds,
  the creation time to the second.

Known differences: while a file is open `FindFirstFile` shows its times as
they are now, SE those of the directory until a flush or the close.
`FindFirstFile` and `GetFileInformationByHandle` give the last write of a
file on a CD in steps of two seconds too, SE to the second. SE takes
times in the last days of 2107 and then gives 0. Drives left to DOS
(diskettes with `W98RW_FLOPPY=OFF`) have the write time only, and `GetFileTime` gives it for all
three. The last use of a file on a USB disk does not change when it is
only read, so that the disk is not written to (our choice).

DOS and Win16 programs: [INT 21h AH=57h](../cleanroom/lfn.md#the-times-of-an-open-file).

## Less common exports of USER32

The groups `user` (`tools/apiprobe/user.c`) and `events` (`events.c`) of
the same probe. `/G:user:NAME` runs one part (`rects`, `captions`, `temp`,
`cursors`, `devices`, `points`, `block`, `drag`, `small`, `endtask`, and
`end0` to `end7`, the slow cases of `EndTask`, which the main run leaves
out), `/G:events:rules`, `:ao` and `:ai` one of the events' three; `/P`
logs the pictures of the captions. What SE does, beyond the
documentation:

- **Stubs.** 140 exports, most of them wide-character calls, set
  `ERROR_CALL_NOT_IMPLEMENTED` and return 0; desktops and window stations
  are among them (`SwitchDesktop`, `CloseDesktop`, `GetInputDesktop`).
- **WinEvents** (`SetWinEventHook`). A hook in context is called at once;
  one out of context when its thread next looks for messages, not in
  `Sleep`, `SendMessage` or `MsgWaitForMultipleObjects`, and waiting
  events do not show in `GetQueueStatus`. An event that waits is lost when
  its hook ends. Only the thread that set a hook can end it. The system's own
  events (windows, focus, menus, the caret, buttons, lists, combo boxes,
  scroll bars, moving and sizing, dialogs) come in the order that the
  logs in `apiref.h` show. Their places among the messages were compared
  with Wine's `msg` test run on SE: the capture is told before
  `WM_CAPTURECHANGED`, the focus before `WM_KILLFOCUS`, a new state before
  `WM_ENABLE`, a new place after `WM_WINDOWPOSCHANGED`, the other title
  buttons of a minimized or restored window (`EVENT_OBJECT_REORDER`) after
  `WM_NCCALCSIZE`. [What still differs](#the-order-of-messages-and-events)
  is listed with its reason.
  `winevent.c` keeps the hooks; without one, an event costs a test of a
  number.
- **`DrawCaption`, `DrawCaptionTemp`.** The icon's place is as wide as the
  caption is high; the picture is the window's own small icon. With a
  font of its own, a text or no window at all the second still draws.
  `DrawCaptionTempW` fails.
- **`SetSysColorsTemp`** changes `GetSysColor` and `GetSysColorBrush` for
  every program until it is called with NULL; ours also puts the colours
  back when the program that set them ends.
- **`SetSystemCursor`** takes the arrow, the I-beam, the hourglass, the
  cross, the up arrow and 32649 to 32651, copies the picture and leaves
  the caller its cursor (the documentation says it is destroyed).
  `SPI_SETCURSORS` brings the old ones back.
  `LoadCursorA` finds no system resource for 0, 1, 32632 through
  32641 or 32647. Even though `SetSystemCursor` accepts 32641, it
  does not install a cursor there. APIPROBE records a zero hotspot
  when `GetIconInfo` fails because SE leaves varying values in its
  output on failure. The success flag is checked separately.
- **`BlockInput`** holds back `keybd_event` and `mouse_event` too, those of
  the caller also. Only the thread that blocked may let go.
- **`GetMouseMovePoints`** always knows 64 places, empty ones at 0, 0. For
  bad arguments it returns 87, not -1.
- **`EndTask`** always asks, whatever its two flags say and whether the
  program answers or not. 2 means cancelled, 3 that the program was
  ended, with exit code 0 and without `WM_CLOSE`.
- **`SysErrorBox`** is the white box of the system itself: up to three
  buttons, the place of the one pressed as the result. Enter and Space
  work only when a button has the focus, Esc presses Cancel, and a letter
  presses the button where it is underlined. Without buttons SE waits for
  ever; ours returns 0.
- **`AlignRects`** puts the first rectangle at 0, 0 and the others next to
  it, places and sizes on a grid of 8 unless flag 1 is set.
- **`RegisterDeviceNotification`** wants a filter for a device interface
  and a window. No driver here announces interfaces, so nothing is sent.

Known differences: a list box resizes itself before its creation is told,
and a pop-up menu's window is made after the menu's start is told; SE
tells twice of the default button's state when a dialog opens; the
gradient of a caption drawn into a 16-colour or 24-bit bitmap differs by
one step in places, and on SE there the text and the icon leave gaps; one
case of `AlignRects` without the grid is one pixel off; an icon given to
`SetSystemCursor` changes nothing; a hook in context hears of another
program's events out of context. The pictures of icons and the letters
are our own, so the sums of the captions differ too.

## Window classes of several modules

Whose a window class is when the program and its DLLs use the same name.
Measured on Windows 98 SE on 2026-12-24 with `APIPROBE /G:classes`: 455
answers for the program, two DLLs, USER32, a null instance and one that is no
module's; win98rw gives the same ones but for five.

- A local class is found by its name and the module that registered it, by
  nobody else. The other modules of the process find its application global
  class (`CS_GLOBALCLASS`) of that name, then the system's.
- A null instance is the program in `RegisterClass`, `UnregisterClass` and
  `CreateWindow` (and in `GWL_HINSTANCE` then). In `GetClassInfo` it is
  nobody: only global and system classes are found.
- An instance that is no module's (`12340000h`) registers nothing, unregisters
  nothing and gets no window, not even of `BUTTON`. `GetClassInfo` still finds
  global and system classes for it.
- The same name again: a local class is refused only if the module already has
  a local one, a global class also if the process has a global one. Otherwise
  both exist, and the module's own local class comes first. Classes of one
  name have one atom.
- Any module of the process may unregister its global class. A system class
  stays. A program's own `BUTTON` hides the system's until it is unregistered.
  A class with a window stays.
- `GetClassInfo` gives `hInstance` as the caller passed it and `lpszClassName`
  as the caller's own pointer or atom. `GetClassInfoEx` answers the atom and
  does not look at `cbSize`.
- `RegisterClassEx` takes only `cbSize` 48. Both refuse extra bytes below 0
  or above 40, a class without a procedure and a name longer than 255
  characters.
- `SetClassLong(GCL_HMODULE)` changes nothing.
- `FreeLibrary` that unloads a DLL takes its classes away, local and global.
  KERNEL32 tells USER32 so (`W98RW_UserModuleEnd`), and a later copy of the
  DLL at the same address can register them again.

What differs: SE leaves the last error alone in all these failures, and
win98rw sets 87, 1407, 1410, 1411 or 1412, as later versions of Windows do.
The background brushes of the menu, desktop and dialog classes differ, and
there is no class `#32771` (SE's Alt+Tab window). A global class whose window
procedure is in the shared arena (COMCTL32's) is everyone's here.

`EnumDisplayDevices` with the adapter's name is measured by the same group
([display-ids.md](display-ids.md)). So is `SetWindowsHookEx`: SE takes a hook
for every thread with any module, even none, where NT wants one.

## DLLs of the same name

`tools/dllprobe/dllprobe.c` (DLLPROB.EXE, with DLLPRBS.EXE, DLLPRBA.DLL and
DLLPRBB.DLL next to it) puts copies of small DLLs in several folders, some
under the names of system DLLs, loads and frees them, and logs which file
each call gave. Every case runs in a process of its own. `DLLPROB /T`
compares with `dllref.h`, in the main run and in `make test-dlls`; without
it the log is also in `C:\DLLPROB.LOG`. Remake the file after a deliberate
change with `tools/dllprobe/mkref.py WIN98.LOG WIN98RW.LOG`.

What Windows 98 SE does, and win98rw too:

- **A name with a path**, relative or not, means that one file. If it is
  loaded it gets one more reference; if not it is loaded, also when a DLL
  of the same name from another folder is there. A file that is missing
  gives error 1157 and is not looked for elsewhere.
- **A name without a path** gives the DLL of that name which the process
  loaded last. If it has none, it gets a system DLL in the shared area that
  another process has loaded, even with a copy beside the program. After
  that the names in the registry's `KnownDLLs` come from the system. Other
  names are looked for in the program's folder, the current one, the
  system's and `PATH`. DDRAW, DSOUND, DINPUT, MSVCRT and WSOCK32 are not in
  `KnownDLLs`: a program's own copy is used.
- **`GetModuleHandle`** takes a name or a full path with backslashes, long
  or 8.3, and only sees what its own process has loaded.
- **Imports** are found like names without a path. The program's folder
  counts, not the importing DLL's, unless the DLL was loaded with
  `LOAD_WITH_ALTERED_SEARCH_PATH`.
- **`FreeLibrary`** counts for each process. The last one detaches the DLL
  and then frees the DLLs that only it imported. One more gives `FALSE` and
  error 6. A DLL that frees another one in its `DLL_PROCESS_DETACH` gets
  `FALSE`, and that one stays callable until the detach is over, or until
  the end when the process ends (measured on SE; W32TEST check 162).
- `NAME.` stands for the file `NAME`, or for `NAME.DLL` without one.

System DLLs in the shared area exist once for all processes, so they and
their own imports only use each other, never a program's copy. The lines in
`dllref.h` that start with `+` are where win98rw differs:

- The Windows folder is searched before the system folder, since our DLLs
  are there ([REGSVR32.md](../REGSVR32.md#our-dlls-and-the-system-folders-copies)).
- A DLL that others import stays when the program frees it too often. On SE
  it goes, and the next call into it crashes.
- `GetModuleFileName` gives 8.3 names in place of long ones.
- DDRAW, DSOUND and the other DirectX DLLs are private to each process
  here, so another process's DDRAW does not replace a program's own copy.
- `D3DIM.DLL` does not load without our `DDRAW.DLL`.
- `LOAD_LIBRARY_AS_DATAFILE` still loads the DLL in full and runs its
  `DllMain`.

## Where OpenFile looks

A probe (OPF, win98helpers `templates/cloud86box/packgfx`) put a file in one folder after another and opened it by name. Windows 98 SE, and win98rw since #796:

| Name | Where |
|---|---|
| `NAME.EXT`, `DIR\NAME.EXT` | the program's folder, the current one, SYSTEM, WINDOWS, `PATH` |
| with a drive, or starting with `\` or `.` | only there |
| any, with `OF_CREATE`, `OF_PARSE` or `OF_REOPEN` | not looked for: the current folder |

`szPathName` is the full path of the file found. When it fails only `nErrCode` changes. On success SE leaves an older number in
`nErrCode`, ours is 0. KERNEL's 16-bit `OpenFile` is the same function. APPTEST check 5.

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

## Files that are no programs

`CreateProcess` starts a file with the "MZ" of an `.EXE` whatever its name,
a `.COM` without it, a `.BAT` and a `.PIF`. Any other file is
`ERROR_BAD_EXE_FORMAT` (193), a shortcut, a text or an `.EXE` without "MZ"
too, as on Windows 98 SE. win98rw used to hand them to DOS, which left a
DOS window hanging. SE gives 193 also for a file without an extension, win98rw
error 2. `AUTOTEST` checks a shortcut and a text
([AUTOSTART.md](../AUTOSTART.md#test)).

## What a started program gets

`STRTPROB.EXE` (`tools/startprob/startprob.c`, H11) starts itself, the
16-bit `STRTPRBW.EXE` and the DOS program `STRTPRBD.COM` with different
environment blocks and `STARTUPINFO`s. Each child writes what it got to
`STRTPROB.OUT`. `/T` compares that with what Windows 98 SE gives
(`make test-start`, and in the main group), `/1` runs the Win16, DOS and
console cases and `/2` the dialogs and bad pointers. On Windows 98 put the
three files in one folder, start the probe there and read
`C:\STRTPROB.LOG`.

`STRTPROB /T` passed on 23 December on Windows 98 SE (QuickInstall, QEMU,
Pentium MMX, 64 MiB) and on the Pentium MMX build. Before, the block and
the `STARTUPINFO` were dropped, except for the standard handles.

| Started with | What the program gets on SE and win98rw |
|---|---|
| an environment block | exactly its variables; a program it starts in turn without a block inherits them, with its own changes |
| no block | a copy of the parent's variables, with the parent's changes |
| `CREATE_UNICODE_ENVIRONMENT` | nothing changes: the block is read as ANSI |
| `STARTUPINFO` | `GetStartupInfoA` returns every field as it was given, those whose flag is not set and `cb` too, with the strings and `lpReserved2`; nothing goes on to a grandchild |
| no `STARTUPINFO`, or an `lpTitle` or `lpReserved2` that cannot be read | `CreateProcess` fails with error 87; a bad environment block is a fault in the caller |
| `WinExec` | `STARTF_USESHOWWINDOW` with its `uCmdShow` |
| a Win16 program | the block through `GetDOSEnvironment`, `wShowWindow` as `nCmdShow`, the place and size for its window |
| a DOS program, from a program with windows | the system's variables, neither the parent's changes nor the block |
| a DOS program, from a console program | the block or the parent's variables |
| a console program with `lpTitle` | the console's title |

The child's windows use the rest up, each part once:

- `STARTF_USEPOSITION` and `STARTF_USESIZE` go to the first overlapped
  window that asks for a default place (`x` is `CW_USEDEFAULT`) and to the
  first that asks for a default size. A popup window with
  `CW_USEDEFAULT` is at 0,0 with no size.
- `STARTF_USESHOWWINDOW` goes to the first `ShowWindow` of a window with a
  caption and no owner, dialogs included. It replaces `SW_SHOWNORMAL`,
  `SW_SHOW` and `SW_SHOWDEFAULT`. Any other command stays as it is but
  uses it up. Later windows then get no place or size either.

In KERNEL32 `proc_spawn` (`proc.c`) copies both to the shared heap. USER32
takes its parts with `W98RW_StartUse`.

Still different from SE:

- `GetStartupInfoW` fills in the structure without the strings. SE fails
  it with error 120 and leaves the structure as it was.
- A message box as the first window of a program started with `SW_HIDE` comes
  up. On SE it stays hidden and the program waits for an answer.
- `lpReserved` and `lpDesktop` that cannot be read arrive as NULL, on SE
  unchanged.
- A console program without `lpTitle` has no title. SE gives the program's
  name. A DOS program started from a console program does not get SE's
  `CMDLINE` variable.
- Place, size and `wShowWindow` also apply to the window of a DOS program.
  What SE does there was not measured.

## The end of a program

`EXITPROB.EXE` (`tools/exitprobe/exitprobe.c`, built by `make images`)
starts itself once for each case. The child makes a frame window with a
child window and an owned one, ends in the way of the case and counts the
messages its window procedure still gets in a file mapping. The parent
looks at the exit code, for windows left behind and whether a window of
its own still answers. `/T` keeps the log on port E9h only, `/O5` runs
case 5 alone. `make test-exit` runs it. On Windows 98 set
`run=C:\EXITPROB.EXE` in `WIN.INI` and read `C:\EXITPROB.LOG`.

Compared on 23 December with Windows 98 SE (QuickInstall, QEMU, Pentium
MMX, 64 MiB). win98rw ran as the 486 build with 20 MiB. "Before" is
main at e10c972b.

| Case | SE | Before | Now |
|---|---|---|---|
| 1, 2: `ExitProcess`, `TerminateProcess` of itself | no messages | 22, `WM_DESTROY` among them | no messages |
| 3: access violation | no messages, exit code FFFFFFFFh | 22 messages, C0000005h | no messages, C0000005h |
| 4, 5: stack overflow by nested `SendMessage`, by recursion | no messages, FFFFFFFFh | the program ends with C00000FDh; 22 messages in case 5 | no messages, C00000FDh |
| 6: overflow, and the procedure answers every message with another | no messages, FFFFFFFFh | page fault below the spare stack, **all of Windows ends** | no messages, C00000FDh |
| 7, 9: overflow with `SetUnhandledExceptionFilter` | the filter gets C00000FDh | not reached | the filter gets C00000FDh, once |
| 8: overflow in a second thread | no messages, FFFFFFFFh | not reached | no messages, C00000FDh |
| 10: a thread with windows ends, the process goes on | no messages | not reached | no messages |

How it works now:

- USER32 (`end_windows` in `wnd.c`) gives the windows of what ended to
  `DefWindowProc` before it destroys them.
- The kernel delivers an exception that does not fit on the thread's stack
  on KERNEL32's spare stack, of which there is one. KERNEL32 leaves it at
  once, for the [opened end of the stack](#a-programs-own-stack-overflow)
  the first time, else for the top of the thread's own stack
  (`end_on_fresh_stack` in `exc.c`), so the next program can have it. More than four exceptions
  inside each other end the same way. DLLs are detached there as in any
  `ExitProcess`.
- A fault of our own code while a process ends (`proc_abandon`) gives up
  the rest of the clean-up and ends the process.

Still different from SE: the exit code is the exception's.

### GDI objects a program leaves

When a process ends, however it ends, GDI32 deletes every object it made
and did not delete: DCs first, then pens, brushes, fonts, bitmaps,
palettes, regions, metafiles and colour spaces (`W98RW_ProcessEnd` in
`w32/gdi32/obj.c`). Before #831 they all stayed until the next start of
the system. What the system keeps for every program belongs to no process
(`W98RW_GdiShare`): the brushes of the system colours, the fonts of titles,
menus and dialogs, the DC of a window or class with its own, the picture
under a window, a window's region, the images of icons and cursors, the
clipboard's bitmaps and metafiles, and the system image lists of SHELL32.
**New code in a DLL of the shared arena that keeps an object from one call
to the next has to share it, too.**

`GDIEND.EXE` (`tests/gdiend.c`, in `make test-exit` and the main run)
starts a program that makes one of each, selects them into DCs, and exits
or is ended with `TerminateProcess`. Then none of its handles names an
object, the shared ones still work, and twelve more such programs keep
4 KiB (5988 KiB without the clean-up; QEMU, P-MMX build, 32 MiB).

The same program passes on Windows 98 SE (25 December, QuickInstall, QEMU,
Pentium MMX, 64 MiB; `run=C:\WINDOWS\GDIEND.EXE` in `WIN.INI`, the result in
`GDIEND.LOG`). SE deletes the same objects, and the file of an enhanced
metafile that was never closed. What differs:

- A Windows metafile stays on SE. Ours goes.
- `GetDC`'s handles still name DCs there after the program's end.
- A program ended from outside leaves the file of its unfinished enhanced
  metafile here, closed. When it exits, the file goes as on SE.

[Icons made with `CreateIcon`](#less-common-exports) stay on both.

A separate win98rw run of `GDIEND /T /B` fills the GDI handle table with
pens. If `CreateDIBSection` cannot get a handle, both its return value
and the bits pointer must be NULL. The same call must succeed after
the pens are deleted. A memory DC needs two handles, one for the DC
and one for its bitmap. With only one slot left, the call must fail
and a palette must be able to take that slot. With two slots it must
succeed. Run this last on the test disk because the shared table keeps
its committed pages.

## A program's own stack overflow

`STKPROBE.EXE` (`tools/stkprobe/stkprobe.c`) starts itself once for each
case and prints what the program's handlers got: the exception, ESP, the
handler's own stack and the map of the stack before and after. `/T` and
`/OA` (case A alone) work as in EXITPROB. `make test-exit` runs both; on
Windows 98 set `run=C:\STKPROBE.EXE` in `WIN.INI` and read
`C:\STKPROBE.LOG`.

Compared on 23 December with Windows 98 SE (QuickInstall, QEMU, Pentium
MMX, 64 MiB); win98rw as the 486 build with 20 MiB. Before, no handler
was ever asked. All cases now end as on SE:

| Case | SE and win98rw |
|---|---|
| A, B: an `__except` block takes the overflow (first thread, second thread), then the program overflows again | the handler gets C00000FDh once; the second overflow ends the program without asking it |
| C: the same, with the guard put back after each overflow | the handler gets all three, the program goes on |
| D: the handler itself runs out of stack | the program ends |
| E: ESP moves to 100h bytes above the end in one step | the program ends, no handler is asked |
| F, K: ESP points to no memory, with a handler or a filter | the program ends, neither is asked |
| G: `SetUnhandledExceptionFilter` | the filter gets C00000FDh, the program ends |
| H, I: the filter or handler answers "go on" | the program goes on in what is left, then ends without a second question |
| J: nobody takes it | the program ends |
| L, M: `CreateThread` with 64 KiB and 3 MiB, header reserve 2 MiB | the thread may use 2 MiB and 3 MiB: the header's reserve is the least |

What SE's answers show, and what we do:

- The exception is C00000FDh, can be continued, and has two parameters as
  an access violation has: 1 for a write, and the address.
- 64 KiB of the stack's address space lie below what the thread may use,
  and FS:[8] points to their end once the stack has run out. The
  exception comes at the first access to the second page from there. SE
  leaves the handler those two pages.
- We close the last two pages and the 64 KiB when the stack is made
  (`thread_stack` in `thread.c`, vendor API 328h). The first access opens
  the two pages and 32 KiB below them (`stack_open`). The 32 KiB are our
  choice: our DLLs use more of the caller's stack than SE's.
- `VirtualProtect` with `PAGE_NOACCESS` on a page of the
  running thread's stack closes them again. C runtimes do that in
  `_resetstkoflw`. SE moves the guard down from that page as the stack
  grows; ours is always at the end.
- `IsBadReadPtr` and its like [answer "bad"](#isbadreadptr-and-isbadwriteptr) for the closed pages and do not
  open them.

Still different from SE: FS:[8] always shows the end (SE lowers it as the
stack grows), `VirtualQuery` shows no guard page, and the exit code is the
exception's (SE: FFFFFFFFh).

### IsBadReadPtr and IsBadWritePtr

W32TEST check 86. A length of 0 is never bad; address 0 and a range that wraps are, and for writing the whole first 4 KiB. Otherwise one byte of each page is
touched, a fault answers TRUE, and nothing reaches the program's handlers. The write puts back the byte that is there.
On SE a reserved page is bad, and one with `PAGE_READONLY` bad for writing; here both are good, as [protection is not kept](#less-common-exports).
The first 4 KiB are not touched for writing, because the kernel lets a system DLL read there: QEMU makes the read of
the `OR` a fault of its own, the answer was "good", and `GetWindowText` with a pointer of 10h crashed (Wine's `win`).
Programs call them in inner loops (ATI's OpenGL driver for each vertex), so there is no call or frame inside
(`BAD_PTR` in [exc.c](../../w32/kernel32/exc.c)).

## Programs on a CD

`scripts/cdpage.sh [TESTS]` starts `CDPAGE.EXE` (`tools/cdpage`, `make
build/CDPAGE.EXE`), a program with 8 MiB of pages it can check, from a CD in
QEMU: plain 486, 20 MiB. `SE=IMAGE` does the same on a copy of a Windows 98
disk. `SEEK=` and `KIBPS=` slow the drive down, `RAM=11` with a
bench.img made with `BENCH_EXTRA_MIB=128` brings the swap file in.
Runs with QEMU 8.2.2, disc A with the program, B without:

| Test | win98rw | Windows 98 SE |
|---|---|---|
| T: start, a tenth of the pages, all, all again | all right | all right |
| E: disc out, a page not read yet, Esc | box, C0000006h, the next pages without a box | blue screen, the same |
| E: disc A back | all 2048 pages right | pages not read before still fail |
| W: disc out, disc A back, Enter | the program goes on, all right | the same |
| B: disc B in place of A, Esc, then A | as E | as E |
| S: disc out, `WriteFile` and `lstrlen` of pages not read | fail, error 998; 0; no box | blue screen, fail, error 87; 0 |
| R: one 512-byte sector unreadable | the one or two pages in its 2 KiB block C0000006h, no box | one page C0000006h, one wrong, no blue screen |
| M: a view of the program's own file | the same bytes; disc out: box, C0000006h; disc back: right | the same bytes; blue screen, C0000006h; still fails |

With 11 MiB tests T and E have the same results. What the start
costs is in [BENCH.md](../BENCH.md#programs-on-a-cd), the rules in
[SWAP.md](../SWAP.md#pages-from-a-cd-rom). Only the emulated drive was
tried, no real one.

## A disk and a CD-ROM drive on one channel

`make CPU=486 B=build images`, then `scripts/cdshare.sh`, about three minutes (its first, second, fourth and
fifth part run in CI's full tests). It boots the machine with a slow CD-ROM drive beside the disk and runs
[CDSHARE](../../tests/cdshare.c): one thread reads the CD at random places, one copies it to the disk, two write files,
flush them, write over their middle and read them back, all at once, and the main thread measures the pauses. Every byte is compared in the guest.
Then the script runs `fsck.fat` on the disk from outside and compares every file again. The parts:

| Part | What |
|---|---|
| `slave` | the CD-ROM drive is the system disk's slave. [CDPORT](../../tests/cdport.asm) `/P` checks that a DOS program cannot reach the ports |
| `master` | the CD-ROM drive is the master of the second channel, the disk that gets the files its slave |
| `dma` | as `slave`, with `W98RW_IDEDMA=ON` |
| `silent` | one read of the CD takes 20 s: the log shows the drive's reset, the disk goes on, no byte is wrong, no pause of a second. If the drive stays silent the program gets an error after 30 s (tried by hand) |
| `dos` | CDPORT stands in for a DOS CD-ROM driver: the channel stays with the BIOS, a file that DOS copies is right |
| `apart` | the CD-ROM drive on the other channel, to compare |

`SE=IMAGE` runs `slave`, `master` or `apart` on a copy of a disk with Windows 98 SE. [Results](../BENCH.md#a-cd-rom-drive-on-the-disks-channel).

`CDAT=1` puts the CD on the disk's channel in [loadgap.sh](#pauses-while-dlls-load), [cdpage.sh](#programs-on-a-cd) and
[setuptest.py](../SETUP.md) too. The `ifs` run does it by itself, as `ifs-…shared`. All of them pass, and so did the whole main group with FSTEST with the CD
put there by hand. A Setup CD that starts by El Torito on this channel keeps it with the BIOS.

By hand, 27 December 2026:

- **86Box** (`templates/cloud86box/cdshare` in the helper repository): Soltek SL-56A5 with DMA and the CD as slave and as master, ASUS PVI-486SP3 with
  programmed I/O and CHS: CDSHARE and CDPORT pass, `fsck.fat` finds nothing, all files are right.
- **CD audio** (86Box, SL-56A5): `CDSHARE 30 C A` plays an audio track on the disk's channel while two threads write 1878 times. After 30016 ms the play is at 30093 ms.
- **SE's drivers** `ESDI_506.PDR`, CDTSD, CDVSD, VOLTRACK and CDFS in `SYSTEM\IOSUBSYS` of `ifs.img`: with the CD on its own channel the log is the same as
  before, and CDFS mounts the disc. On the disk's channel the kernel's drivers serve it, and all tests of the run pass. Before, that run stopped.

## Heap damage

W32TEST 111–117 exercises empty heaps, partially committed arenas,
allocations in multiple arenas, a different heap's handle, a freed
block, coalescing and the shared heap. `HeapValidate(h, 0, NULL)` walks
the blocks in arena order and checks their sizes, links and the places
where first-fit searches start, one for each of eight sizes, and what each
chunk of an arena (8 KiB, or 1/512 of one over 4 MiB) says about its first block and its free ones. With a pointer it also checks that the
address starts a live block in that heap. The normal build can check
the layout this way. Finding writes into a freed block's body needs the
diagnostic build below.

W32TEST 156 makes and frees 12000 blocks of up to 4 KiB in two arenas and
checks their contents, and the layout every 50 steps. It then frees two of
4000 blocks at a time: HeapAlloc has to give them back at their addresses,
the first one first, as programs that use a freed block expect.

W32TEST 149 puts two DWORD-aligned allocations on a fresh heap.
The normal allocator keeps one zero DWORD after the rounded payload,
outside the reported HeapSize. Grow in place before reading the word,
write a nonzero value, then shrink and repeat. The diagnostic build
uses its FDh fill instead. This checks an implementation detail for
[Porsche](../GAMES.md#porsche-profile-files), not an application
guarantee about reading past the end of a buffer.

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

### Wine system DLL entries

Entry 24 is `D3D9_T.EXE visual`. The remaining 100 entries of
[winetest.lst](../../tests/wine/winetest.lst) are
Wine's tests of KERNEL32, USER32, GDI32 and COMCTL32 (H01). They ran in
every Full CI run, but 12 of them had `crash` or `timeout` as their
expected result, which hid what came after. They were run with
`K32_HEAPCHECK` and, one by one with every line printed, next to
Windows 98 SE in QEMU. Now each runs to its end and has a count
([the table](../directx/winetest.md#the-system-dlls)). Where SE itself
fails or ends in the same place, the part is in `skip.lst`.

With `K32_HEAPCHECK` (`make B=DIR MINGW="i686-w64-mingw32-gcc
-DK32_HEAPCHECK" DIR/KERNEL32.DLL`) one block was damaged by our DLLs:
an EDIT control whose memory the program had taken with `EM_GETHANDLE`
looked at the old, already freed block when `EM_SETHANDLE` came, and put
a zero at the end of it. It was found only once `edit` ran that far.
Two reports are the tests' own: `heap` writes past a block on purpose,
and `font` writes to a block of size 0. `gdi32:bitmap` is too slow with
the check and was not run with it.

What ended a program, or the use of the whole desktop, and is fixed:

- `ShowWindow`, `SetWindowLong` and `EnableWindow` worked on the desktop
  window: one program could hide it, and nothing was drawn any more, for
  any program. They are refused now.
- `DragDetect` waited for a mouse message when no button was held.
  Its point is in the window's client area, as measured on SE, although
  the documentation says otherwise.
- BMP files, cursors and icons whose header promises more than the file has.
- Messages to a list box, EDIT, button or static control after its
  `WM_NCDESTROY`; `EM_GETHANDLE` and `EM_SETHANDLE`.
- Menus whose submenu or own handle is destroyed while they are open.
  `WM_CANCELMODE` ends a menu, and a modal dialog sends `WM_ENTERIDLE`.
- `WS_EX_MDICHILD` with `CreateWindowEx`; two maximized MDI children
  activated each other without end.
- Tree view: handles that are no items, and texts, images and child
  flags that the parent has (`LPSTR_TEXTCALLBACK`).
- Property sheets: a `PROPSHEETPAGE` in place of a page handle,
  `PSM_INSERTPAGE` and the messages that turn pages into numbers and back.
- `CreateProcess` with `CREATE_SUSPENDED` ran the program at once, and
  `hThread` was no thread handle: `ResumeThread` failed.
- `SetShellWindow` was missing. A pattern brush made from a DIB was
  recorded in a metafile in the screen's depth, now as the DIB it came from.

GUITEST checks 256–264 ([strange.c](../../tests/guitest/strange.c)) and
W32TEST check 151 repeat these. The differences that remain are in H16 of
the [plan](../plan/win32.md#h-stability-and-compatibility).

GDI32's `brush`, `path` and `clipping` were compared with SE line by line afterwards. They
now fail in 34, 66 and 6 checks (SE 100, 67 and 6): nearly all that are left
fail on SE too, two in `brush` come from the lock count of `GlobalFlags`. The rules are
in [paths.md](../cleanroom/paths.md), the probe is
[PATHPRB](display.md#comparing-paths-regions-and-brushes-with-windows-98).

## Responsiveness on the 486

For [I09](../plan/hardware.md#i-performance) compare each change with
its parent and with the revision before the [first step](../PLAN.md#responsiveness-on-the-486).
Keep the same test binaries, inputs, emulator version, compiler options,
cache size, display driver and sound settings across a pair. Record the
commits and any diagnostic switches. Run release builds for timings and
separate builds for forced switches, tracing and heap checks.
Run timed VMs one at a time. Keep builds out of their sampling
intervals. Record host start and end times, keep the original
[overlapping samples](../bench/i09-overlap.json) and repeat both
sides of a noisy comparison. Use an alternating or reversed order
to separate a change of host load from a change of build.

### Compatibility

1. Run the relevant [focused suites](../BUILD.md#focused-builds-and-tests)
   while working. For each step boot the main group three times on
   QEMU's **plain 486 with 20 MiB**. In the toolchain environment run
   `make CPU=486 PROFILES=486 TEST_GROUPS=main REPEAT=3 test`.
   Keep the three logs. Check the [expected results](../../scripts/test-qemu.sh),
   recorded sound and FAT check. A timeout, unexpected watchdog action,
   panic, new failure or skipped control blocks the change. Keep
   expected baseline failures of new probes outside this group until
   the corresponding fix passes.
2. Use the same small public-interface probe on Windows 98 SE and
   win98rw. Compare return values, defined errors, byte counts, data
   and required callback order. Use events to force the order under
   test. Allow either order for independent threads. Keep known SE
   differences separate from new ones. Record the first difference,
   driver version, profile and any case that could not run.
3. For [disk and loader work](../plan/win32.md#disk-and-loader-waits)
   keep FSTEST, SWAPTEST and the W32TEST DLL cases. For
   [VxD waits](../plan/vxd.md#blocking-vxd-calls) check the actual
   signal source and the number of completions. For [shared DLLs](../plan/win32.md#system-dll-preemption)
   repeat cross-process messages while a DOS window runs, play sound,
   close the windows and repeat in the same session. Include
   [Dangerous Dave 2](../GAMES.md#dos-programs) in a window and full
   screen. Check for leaked handles, lost input and audio gaps.
   Repeat mode changes on the
   [86Box Am486DX4/75 with 20 MiB](gd5429.md) using the Cirrus driver
   and banked VBE separately. For a game-speed control repeat the
   [NFS II SE race](../BENCH.md#nfs-ii-se-on-the-86box-gd5429) at +12 s
   and +80 s. Compare primary Unlocks per guest second before and after
   on the same display path. Keep this separate from FPS and SE results.
4. Before enabling a path by default run `make CPU=486 test` without
   profile or group filters and review `make CPU=486 winetest` for new
   regressions. The [Wine runner](../../scripts/winetest.sh) uses
   the 486 binaries on a Pentium III with 64 MiB. Keep the
   [H01 sequence](#wine-sequence-through-d3d9-stateblock) as a separate
   heap check. Report which checks actually ran on the 486.

### Speed and memory

Use separate build directories under `build/`. Run the first command
on the reference revision and the guarded comparison on the candidate.
For separate checkouts adjust the path to the reference JSON.

```sh
make CPU=486 B=build/ref PROFILES=486 bench
test -s build/ref/bench/results.json &&
  make CPU=486 B=build/new PROFILES=486 BENCH_PREV=build/ref/bench/results.json BENCH_STRICT=1 bench
```

Check that the report includes the previous `486-20m` results and the
[SE reference](../BENCH.md#how-we-measure). Keep each run's log, JSON
and report in a distinct `BENCH_OUT` directory on repeats. Strict mode
fails before boot if the specified previous file is missing. The strict
report also rejects a changed system, CPU, QEMU version, RAM size or
clock shift, a missing or unfinished previous profile, or missing or
invalid previous values. A missing metric on the new win98rw build
counts as an incomplete strict run even if the log reaches PROBE done. With no
previous CI artifact, the non-strict run prints a warning and still
reports the SE comparison. A reference cannot also be an output.
The benchmark
uses Cirrus, IDE and `486,tsc=on` with `-icount shift=5,sleep=off`.
W32PROBE and DISKBG use this emulated TSC. The normal 486 tests and
any new functional probes must also work without a TSC.

- Use the existing [thresholds](../../tools/bench/bench.py) for launch,
  file, message and window times, idle CPU, desktop RAM and image sizes.
  Strict mode flags a time regression against the previous run only
  above both 5% and the metric's absolute limit. The corresponding
  limits are 2% and 64 KiB for desktop RAM, 2% and 4 KiB for each
  image size, and one percentage point for idle CPU. Check for missing
  metrics and new losses against SE separately.
- Track free memory after ten idle seconds, minimum free memory under
  load and free memory after repeated close and restart. Report kernel
  stack pages separately. Warm up once and repeat the same workload ten
  times. Investigate retained allocations that grow with each cycle.
- For a slow IDE disk use a [roomier test image](#replaying-the-stage-0-probes)
  and the [DISKBG procedure](../BENCH.md#the-disk-by-interrupt)
  on each build. The commands below use the default 1 MiB/s limit.
  Save the output separately for each run and check for `DISKBG done`
  and all six RDBG rows of 2 MiB each.

```sh
CPU=486 B=build/waits PROFILE=486 ICOUNT=5 bash scripts/diskbg.sh
CPU=486 B=build/waits PROFILE=486 ICOUNT= bash scripts/diskbg.sh
```

Use the first run for the peer's CPU share. Use the second for throughput,
flush time and the 10 ms timer's worst lateness (`tick_late_max_ms`).
Repeat with `SET=DISKWAIT=OFF` as a read control. DISKBG currently
measures the timer during reads and copies. WAITPROB covers writes,
flushes, an internal read and DLL loads. For each new probe use the same 10 ms timer
and a ready peer that increments a counter. Record the longest gap
between counter updates, completed operations and total elapsed time.
Use the same workload without the competing call to measure the
scheduler's normal delay.

### Checking the worker interval

Use an instrumented DISKBG only for this check. Keep the six
operations and their order, the 50 ms work loop and the one-second
idle calibration. Record host start and end times. Run the same
guest program on each desktop. Keep the original DISKBG logs for
the long-term comparison.

1. Count complete rounds of work in the background thread. Record
   both the full count and the elapsed TSC ticks during calibration.
   Take a consistent count and timestamp at entry and exit of the
   reader by retrying if the count changes across the timestamp.
2. Keep the interval of the outer work loop too. Compare both
   durations and counts. The reader can finish before the last
   chunk of work. Check the original integer percentage against
   its original counters before comparing the two methods.
3. Compute the rate over the reader's lifetime as
   `100 × completed rounds during read × calibration ticks /`
   `(calibration rounds × read ticks)`. Count open and close
   inside the reader window. Include the size check for CopyFileA.
   Compare medians and report the lowest rate as well. Keep the
   work-loop rate separate from processor utilisation.
4. For elapsed time run again without icount. Use identical drive
   settings within a series. Record whether each guest writes to a
   full copy or a temporary overlay. Never pool those results.

### Comparing desktop series

Run `make check-bench` to check the desktop, wait and stack readers without booting a guest.
Keep the `results.json` from each [desktop benchmark](../BENCH.md).
After three alternating pairs, point `--prev` at the last accepted series.
For the original I09 environment, use [the paired series](../bench/i09-paired.json)
for the first comparison.

```sh
python3 tools/bench/series.py --prev docs/bench/i09-paired.json \
    --pair build/control1/results.json build/new1/results.json \
    --pair build/control2/results.json build/new2/results.json \
    --pair build/control3/results.json build/new3/results.json \
    --out build/series.json
```

The table compares the new median with the fixed [486 reference](../bench/i09-486.json),
the previous median and the interleaved control. It also reports the worst
candidate observation. Exit 1 flags a median outside the existing limits
against any of the three. Exit 2 means the inputs could not be compared.
The observations array identifies individual runs by pair number
(starting at one) and role. It lists threshold crossings against fixed
I09, the previous median and, for a candidate, the control from that
pair. The win98 entry lists losses against the historical SE profile
without tolerances. Free RAM is better when higher. The SE QEMU version
appears separately in win98_qemu. These warnings leave the median exit
status unchanged. Review them before using the output as the next
reference.

### Establishing a separate desktop reference

For the pinned QEMU and toolchain this has been done. Use
[i09-pinned.json](../bench/i09-pinned.json) as `--fixed` and
[i09-pinned-443fa215.json](../bench/i09-pinned-443fa215.json) as the
first `--prev`, for `series.py` and for every `waits.py` case they hold
([results](../BENCH.md#i09-on-the-pinned-qemu)). Repeat the steps below
only when one of those tools changes.

The [local I09 measurements](../BENCH.md#stage-0-on-the-486) use a
different QEMU version from the one pinned in `scripts/qemu.env`.
Keep them intact. With another emulator or toolchain, build a separate
reference once in a clean checkout of `ce08798` with the same tools
and media as the candidate. Run the same image three times in that
checkout. Set GITHUB_SHA from that checkout if running inside CI.

```sh
set -e
ref_sha=$(git rev-parse HEAD)
test "$ref_sha" = ce087984552b46f0698f693718fb225f81339498
make CPU=486 B=build/ref images
for i in 1 2 3; do
    GITHUB_SHA="$ref_sha" CPU=486 PROFILES=486 B=build/ref \
        BENCH_OUT="build/ref/run$i" bash scripts/bench.sh
done
```

From the current tree, point `ref` at that build directory. Keep its
three logs, reports and JSON files. Record the tool versions and the
hash of `bench.img` alongside the new reference.

```sh
ref=../reference/build/ref
mkdir -p build
python3 tools/bench/series.py --capture "$ref"/run[123]/results.json \
    --out build/local-fixed.json
python3 tools/bench/series.py --fixed build/local-fixed.json --prev build/local-fixed.json \
    --pair build/control1/results.json build/new1/results.json \
    --pair build/control2/results.json build/new2/results.json \
    --pair build/control3/results.json build/new3/results.json \
    --out build/local-series.json
```

Capture requires at least three distinct individual reports of one
revision and creates a new file. Both capture and paired comparison
reject series summaries in place of individual runs. For later comparisons keep `--fixed`
unchanged and advance only `--prev` to an accepted series. All builds
must agree on QEMU, CPU, DLL list, RAM and clock shift. Rebuild the
control with the same tools if any of those differ. The historical SE
column remains separate.

### Replaying the stage 0 probes

The [I09 desktop reference](../bench/i09-486.json) works as
`BENCH_PREV=docs/bench/i09-486.json` with `BENCH_STRICT=1`. Check
[the fixture](../BENCH.md#stage-0-on-the-486) first. On another toolchain
rebuild the starting commit with the same test files as the candidate.
Keep the ordinary desktop disk for W32PROBE. For DISKBG prepare a
second disk with room for over 18 MiB of test data. Use a fresh output
directory for every series.

`diskbg.sh`, `cdpage.sh` and `wndgap.sh` start QEMU with `cache=unsafe`, so that a FLUSH CACHE of the
guest does not [wait for the host's disk](../BENCH.md#the-host-behind-a-flush). A probe started
in another way needs it too, on a disk that is thrown away afterwards. To see what the host adds, let `QEMU=` point to a script that
runs `strace -D -f -T -e trace=fdatasync -o FILE qemu-system-i386 "$@"`. strace slows
the disk down, so take only the times of `fdatasync` from such a run.

```sh
set -e
b=build/waits
make CPU=486 B="$b" BENCH_EXTRA_MIB=26 images
make CPU=486 B="$b" "$b"/WAITPROB.EXE "$b"/WAITDLL.DLL "$b"/VXDWAIT.EXE "$b"/WAITVXD.VXD
for i in 1 2 3; do
    CPU=486 PROFILE=486 B="$b" ICOUNT= bash scripts/diskbg.sh > "$b/on-$i.log"
    CPU=486 PROFILE=486 B="$b" ICOUNT= SET=DISKWAIT=OFF bash scripts/diskbg.sh > "$b/off-$i.log"
done
python3 tools/bench/waits.py disk-on "$b"/on-*.log --prev docs/bench/i09-waits.json --out "$b/on.json"
python3 tools/bench/waits.py disk-off "$b"/off-*.log --prev docs/bench/i09-waits.json
```

Run the following with the ordinary desktop disk in `build/new`.
Use the same test binaries across a pair. The runner works on a copy.
The probe overwrites `C:\WAITPROB.TMP` and `C:\WAITPROB.INI`.

```sh
b=build/new
make CPU=486 B="$b" "$b"/WAITPROB.EXE "$b"/WAITDLL.DLL
for i in 1 2 3; do
    CPU=486 PROFILE=486 B="$b" ICOUNT= WAITPROBE=1 bash scripts/diskbg.sh > "$b/wait-$i.log"
done
python3 tools/bench/waits.py wait-slow "$b"/wait-*.log --prev docs/bench/i09-waits.json --out "$b/waits.json"
```

To show all three comparisons, save the interleaved control logs
with the same case name in a separate JSON. For example, after H02a
and with the cold build of WAITPROB, run

```sh
python3 tools/bench/waits.py wait-cold build/control/wait-*.log --out build/control.json
python3 tools/bench/waits.py wait-cold build/trial/wait-*.log \
    --fixed docs/bench/i09-followup.json --prev docs/bench/h02a-guard.json \
    --control build/control.json --out build/trial.json
```

Use one control per candidate. List logs in corresponding pair order.
The paired delta is the median of candidate minus control within each
pair, in the metric's units. For WAITPROB the table adds the write and
flush times from each boot before computing the median. The JSON keeps
the original samples. Pass the matching JSON for each case. The
[reader](../../tools/bench/waits.py) rejects incomplete workloads and
reports the range and median. It counts a log only once even if it
has two names, rejecting repeated inputs and output paths that reuse
an input file. Apply the acceptance rules below to the
matched cases. For `disk-icount-on/off` set `ICOUNT=5` and take
`sleep=off` out with the wrapper below. For `wait-fast`
set `DISKBG_BPS=0`. For `wait-plain` also set `PLAIN_486=1` to run
WAITPROB without a TSC. Keep host load low for wall-clock runs.

With `sleep=off` the virtual clock skips ahead while the host's clock
holds a throttled transfer back. DISKBG on `ce08798` then fails with
`DISKBG FAIL create` on every boot, and the boot time of the desktop
benchmark depends on the host. Pass both builds a QEMU without it, for
`diskbg.sh` with `ICOUNT` and for a separate boot series of `bench.sh`:

```sh
printf '#!/bin/bash\nexec qemu-system-i386 "${@//,sleep=off/}"\n' > build/qemu-sleep
chmod +x build/qemu-sleep
QEMU=$PWD/build/qemu-sleep CPU=486 PROFILE=486 B="$b" ICOUNT=5 bash scripts/diskbg.sh
```

Keep the BENCHCFG line from the launcher and WAITCLOCK when present.
The comparison checks the CPU, memory size, disk limit, instruction
count setting and disk wait mode against the requested case. Old
debugcon-only series have no launcher record. Verify those options
from the saved command for each boot and keep them in a separate
input set. The reader rejects diagnostic logs with additional timing
markers such as KFSWAIT, KFLUSH and LOADTRACE, even without BENCHCFG.
Keep those for phase analysis. For DISKBG require the calibration, all 16 background
samples, the six transfers in order and the final done marker.
The JSON stores the two DISKBG calibration counters in log order
under the case name followed by `-calibration`. For example, inspect
`disk-on-calibration` when a worker rate looks unusual. Older
references without these fields still compare the same metrics.
A worker rate can exceed 100% of its measured idle rate.

For the [paired clocks](../BENCH.md#checking-the-write-clock), rebuild
WAITPROB with both `-DWAIT_COLD` and `-DWAIT_TSC` in a separate build.
Use the same slow IDE profile with TSC enabled and no instruction counter.
Pass `wait-cold-tsc` and `--fixed docs/bench/h02b-clocks.json` to the
reader. In these logs `ms`, `gap_ms` and `late_ms` use the calibrated TSC.
`ticks_ms` is the simultaneous GetTickCount interval. Reject logs with a
missing calibration or a mixed clock source. Keep this diagnostic off
plain 486 and SE disks.

For the H02b default comparison, use the [full H02a series](../bench/h02a-clocks.json)
for the previous build. The short H02a table in the clock experiment
omits some operations. Keep all three current controls separate.

```sh
python3 tools/bench/waits.py wait-cold-tsc build/control/clock-*.log --out build/control-clock.json
python3 tools/bench/waits.py wait-cold-tsc build/trial/clock-*.log \
    --fixed docs/bench/h02b-clocks.json --prev docs/bench/h02a-clocks.json \
    --control build/control-clock.json --out build/trial-clock.json
```

[WAITPROB](../../tools/diskbg/waitprobe.c) starts a counter in another
process and a high-priority 10 ms sleeper. Each interval includes the
gap from its start and the gap to its end even if the counter never runs.
A 20 ms grace period lets the sleeper report a delayed wake, so tick
counts include that tail. The probe checks every byte after flush and
reopen, reads the last value of a 524,309-byte INI, loads and frees
[WAITDLL](../../tools/diskbg/waitdll.c), then times a competing load in
the same process during a 100 ms process attach. Require `WAITPROBE done`.
These are guest clock observations, including scheduling and clock
granularity. Trace cache misses and execution addresses separately.

For G10a put [WAITVXD.VXD](../../tools/diskbg/waitvxd.asm) and
[VXDWAIT.EXE](../../tools/diskbg/vxdwait.c) in the root of another
disposable boot disk. Run `W98RW /T`, `W32RUN VXDWAIT`, `DONE` in order.
On SE place the same EXE in StartUp with the VxD at the root. Use one
instance per boot, plain 486, 20 MiB, IDE, Cirrus, debugcon at 0xE9,
no network and an external timeout. Check both calls, the peer result
and `G10a done`. W marks entry into the wait, G the driver's 50 ms
callback setting the peer's VWIN32 event, P entry into the peer call,
T the timer claiming the token and R the wait returning. Require WTR
for the 100 ms event. For the thread case require WGPR and
`source=peer signals=1 returns=1` after the fix. WGTRP and WGTPR
both mean the 500 ms fallback won. The probe requires exactly one
signal and return even on fallback, so completion alone is insufficient.

### Stack and buffer checks for G10b–d

Before enabling a wait in [DIOC dispatch](../../kernel/dioc.c), record
the addresses of the parameter block, the returned byte count and
nested locals before sleeping and after resuming. They must still be
valid at the same addresses. Check IF, FS, general and FPU registers,
VM and address space with a nested event and with an unrelated IRQ.
Fail an allocation before entering the driver and count dispatches.
A failed allocation must leave no stack, pending callback or reference.

To repeat the [synchronous samples](../BENCH.md#g10b-synchronous-stack-samples),
build `DIOCTEST.VXD` separately with `NASM='nasm -DDIOC_STACK_TRACE'`.
Run only `W98RW /T TESTVXD.VXD`, `W32RUN DIOCTEST /T` and `DONE` on
the copy. Run `python3 tools/bench/stack.py build/kernel.map guest.log`
with the map from that exact kernel. The parser checks the ring-3
client frame at 72 bytes below the stack top and non-overlapping
parameter and output buffers. Equal stack tops alone cannot identify
a build. Preserve the kernel and map checksums. Only the two serial calls can use
the diagnostic's shared sample buffer. Keep it out of concurrent calls
and timing runs.

For the first round trip, use the two synchronous code 1 calls in
[DIOCTEST](../../tests/dioctest.c). Enter before send builds the
parameter block. Require the six reversed bytes with a 16-byte output
buffer and error 122 with a four-byte buffer. Check both stack bounds,
the original caller frame and both physical and unreserved free frame
counts after each return. Keep the code 11 control on the boot stack.

For [private stack event waits](../BENCH.md#g10b-private-stack-event-waits),
follow the [isolated build instructions](../../tools/bench/vxdstack/README.md).
Use the unchanged client and the traced driver in both control and
`wait`. Require two separate code 11 calls, each with a four-byte
result, signal counts 1 then 2 and the event's EBP pointing at the
original client frame. Compare each driver's seven ESP samples and
its parameter and count pointers with that call's live stack and the
kernel's own addresses. Check both page counts within each request.
User code between calls can change the resident set.

For the [peer return](../BENCH.md#g10b-peer-signal-and-return) run the
[three WAITVXD modes](../../tools/bench/vxdstack/README.md#run-a-win32-peer-while-waitvxd-waits).
Keep one driver and KERNEL32 throughout. Preserve the same kernel and
link map for both diagnostic modes. On each boot the event-only request
must still finish from its timer. Require the second request to return
from the peer's signal before the fallback only on the diagnostic kernel.
Check the driver unload after joining the peer. Reject a missing or
duplicate signal or return, a wrong thread, changed ESP, unbalanced
pages and any watchdog or panic, even if the final marker survived.

The owner keeps the original boot stack while the peer uses a separate
ring-0 entry stack. Interrupts can switch the peer into V86. Validate
the incoming frame size before checking the final protected-mode
return. To support several outstanding calls, give each its own trap
frame, continuation and fault recovery state. Repeat with another
address space and check both clients' buffers after resuming.

For [caller state and faults](../BENCH.md#g10b-caller-state-and-page-faults)
run VOTEST with [both of its drivers](../../tools/bench/vxdstack/README.md#check-the-callers-state-and-page-faults).
Require zero in `mask`, `data` and `ctx` for every returned call. A
faulted call must raise C0000005 at the released page, free its own
stack and leave the other calls and unused posts in place.

For [three simultaneous waiters](../BENCH.md#g10c-three-waiters-on-one-semaphore)
use [the same binary pair](../../tools/bench/vxdstack/README.md#compare-semaphore-wake-order-with-windows-98-se-g10c)
on both guests. Start three threads in order, each with a separate
handle. Require all three gate callbacks before any signal and one
thread exit matching the VxD's record before each subsequent signal.
Change priorities only after all three gates in the last round.
Compare each boot with a separate SE log using `queue_check.py` with
`--reference`. Check both frame counts at each allocation and release.
Reject a fallback even if the returned IDs appear in the expected order.

Repeat with the [dynamic queue](../BENCH.md#g10c-dynamic-queue-on-486)
and the SCALEVXD workload. Compare one and eight pages per caller on
20 MiB. Run the one-page case on 8 MiB too. Check that four parked
calls survive a fifth allocation returning error 8, then reach 40
callers. Require 40 matching returns per round and zero retained stacks.
Keep the ordinary kernel hash as a control for thread layout changes.

Measure idle, peak and retained pages for zero, one and four simultaneous
suspendable calls. As a **budget example**, stacks as large as the
[32 KiB boot stack](../../kernel/entry.asm) would cost 0, 32 and 128 KiB
before metadata. Reserving one for every [possible thread](../../kernel/dpmi.h)
would cost 32 MiB. Measure actual peak depth including IRQs. Exercise
the wake path when all available stacks are in use.

For [burst signals and termination](../BENCH.md#g10d-burst-signals-and-deferred-termination),
use the [paired private kernel and KERNEL32](../../tools/bench/vxdstack/README.md#burst-signals-timer-irq-and-deferred-termination).
Keep separate observations for the return from the VxD, the application
marker after DeviceIoControl, the thread's exit code and the signalled
state of its handle. Require all three driver returns, including the
terminated thread, and exactly two application success markers in the
termination round. Record differences in order across SE boots.

For [device interrupts and process exit](../BENCH.md#g10d-device-interrupts-and-process-exit)
use the [same EXE and VxD](../../tools/bench/vxdstack/README.md#check-semaphore-handoff-uart-interrupts-and-last-close)
in both guests. Record the two markers around service 28h and both
returns to user code. Check the lower-priority case separately. Require
an actual UART callback on each IRQ. A fallback through 28h counts as
no coverage. On win98rw require the physical mask to be restored,
a single close notification, a refused unload before the timer fires
and reuse of the resident image on the next two opens. In the retry
variant require successful unload only after the driver returns. Require a child exit
code of 42 with no worker application marker, then reopen. Count pages
on both the signalling and waiting sides.

For [termination from a parent](../BENCH.md#g10d-external-termination-and-nested-calls),
use the [VXTEST procedure](../../tools/bench/vxdstack/README.md#check-multiple-open-handles-and-external-process-termination).
Keep a separate record if the worker returns before the first poll is
logged. Do not require that timing to recur. To verify the
[G10d rule](../plan/vxd.md#termination-during-a-driver-wait), test both
orders on the 486 with a controlled signal. In the first run, let the worker
return to the application before the parent requests termination.
In the second, hold the signal until the parent observes a successful
request, exit code 77 and WAIT_TIMEOUT on the process handle. Then
release the wait. Require one driver return (R), no worker application
marker (X), complete cleanup and a signalled process handle with code 77.

Use [VRTEST](../../tools/bench/vxdstack/README.md#check-posts-that-race-with-a-wait)
after any change to parking or selection. It needs one return per post
and none for an unrelated interrupt.

Use [VTTEST](../../tools/bench/vxdstack/README.md#end-processes-that-wait-for-the-disk-or-share-a-driver)
after any change to process exit, disk waits or stack release. Require
`io=1` in rounds 1 and 2, the exact SE trace in all rounds and one
boot with `reused_busy`.

Use [VCTEST](../../tools/bench/vxdstack/README.md#control-the-order-of-posts-and-process-termination)
for these two orders and repeat with three workers. Leave the final
signal outstanding until a second poll still gives 258 and code 77.
For the mixed case require exactly one X before Z and two forced
completions. For the busy child require A before Z and the kernel's
`active=1` on that round alone. Compare the order of driver returns
separately from the child close relative to the parent's log. Count
both closes, one unload after the last close, every parked page and
each release. Run the [ordinary call comparison](../../tools/bench/vxdstack/README.md#compare-ordinary-deviceiocontrol-calls)
separately from the functional boots.

For [VDTEST](../../tools/bench/vxdstack/README.md#overlap-two-process-exits)
wait for both driver acknowledgements, then request exit codes 77 and
78. Both process handles must still time out. Post to child 2 alone.
Require its driver return, process completion with 78 and unload before
child 1 completes. Check that one peer still has one unsignalled waiter.
Poll child 1 again for timeout and code 77 before posting to it. Both
workers must stay out of application code. Account for one allocation
and release per child. Repeat with the first signal withheld. Record
the elapsed time, check that the parent can still poll and stop the
snapshot externally after VD HELD. Never credit that stop as cleanup.

Run the [suspension and handle probes](../../tools/bench/vxdstack/README.md#suspend-the-primary-thread)
at both memory sizes. Check `suspended=1` in rounds 7 and 8 and
`active=1` only in round 8. Do not call ResumeThread to help forced
exit. Require the two-second process wait to succeed after the post.
Compare the process and thread results separately. In the ordinary
case require timeout during suspension and a successful resume.
Hold the first thread handle across the second launch. Verify both
thread IDs using the named events and check the first result again.

Require the nested callback to consume its own semaphore while
the original thread is still blocked. Track the stack of the waiting
handle separately from the one making the nested call. Check both the
first handle closing during its own wait and an unrelated handle
closing while another owns the wait.

Keep buffers valid across another process entering the kernel.
[Temporary page pins](../../kernel/mm.c) are cleared on the next
[entry from a program](../../kernel/cpu.c). Check the contents and
destination of the completed result after another call, process exit,
last close and reopen. Count dispatch, signal, return and cleanup
separately. Check that no delayed callback reaches the next open.

### Memory after repeated launches

For [I06](../plan/hardware.md#i-performance) keep the regular 486 bench
image including `C:\BENCH\FM.EXE` and its FM.INI. On each fresh copy
start [MEMCHECK](../../tools/diskbg/memcheck.c) from SHELL.INI in place
of W32PROBE. Run without a TSC, instruction counting or disk throttling.

```sh
b=build/new
make CPU=486 B="$b" "$b/MEMCHECK.EXE"
for i in 1 2 3; do
    CPU=486 PROFILE=486 B="$b" ICOUNT= MEMCHECK=1 bash scripts/diskbg.sh > "$b/mem-$i.log" || exit 1
done
python3 tools/bench/waits.py memory "$b"/mem-*.log \
    --fixed docs/bench/i09-paired.json --prev docs/bench/h02a-guard.json \
    --out "$b/memory.json"
```

Keep [I09 memory](../bench/i09-paired.json) fixed. Replace the H02a
example with the last accepted build for later comparisons. Use
`--control` for a separate interleaved series. The probe sleeps ten seconds,
opens and closes FM once, then repeats ten times. Check the process
that owns the window, a reply to WM_NULL, exit code zero and both
handle closes. Log free physical KiB at launch, during timed waits,
when responsive, ten times at 10 ms intervals, then 100 ms after
closing. Report the minimum sampled during the ten measured cycles
and the full sequence after close. Positive retained KiB means less
free than after warm-up. A transient low between samples may go unseen.
Use `kernel.map` and [entry.asm](../../kernel/entry.asm) to count
reserved kernel stack pages separately. These measurements cannot tell
how deep the stack grew.

### Focused file controls

Build `"$b/INIRACE.EXE"`, `"$b/IOLIFE.EXE"` and `"$b/WRITEC.EXE"` as
above. Keep these probes off the main disk. On disposable 486 FAT16 copies start W98RW /T and
run each command via W32RUN, followed by DONE. Require the corresponding
done marker and no FAIL, panic or watchdog. Check the partition after
each boot with `fsck.fat -nv`.

On a fast host the races are over too soon (`no overlap`, MISSED). Then run QEMU with `-icount shift=8,sleep=off`
(`shift=9` for IOLIFE `two`, `key` and `section`): the slower CPU gives the peer its turn. A line about a thread
in system code for 5 s comes from that clock.

- [INIRACE](../../tools/diskbg/inirace.c) needs over 2.5 MiB free.
  It relies on win98rw's lowest-free handle allocation and must **only**
  run here. A peer duplicates the opened file, closes the profile's
  handle mid-read and opens another file in that slot. Check the
  original committed position, untouched replacement, default string,
  saved last error and successful reread. No overlap is a failed test.
  Repeat with `same` to put a duplicate of the original open back in
  the slot, and with `recycle` to leave no observing alias to hold
  the kernel handle. In the latter case the original final position
  cannot be measured. Use `write` and `section` to race the read
  before updating an INI key or section. Require ERROR_INVALID_HANDLE,
  an open replacement with unchanged position and an intact original
  file. To exercise a close during the output phase, use `outkey` and
  `outsec`. The new destination has already been truncated. Check that
  its size equals the observed prefix and that the 22-byte replacement
  is still open and unchanged. For a direct 128 KiB WriteFile use
  `direct` with a different file and `back` with a duplicate of the same
  open in the same slot. Require error 6 and the observed prefix count
  and position. Confirm both [files after exit](../BENCH.md#reusing-a-file-handle-during-output).
  For `fault` use a separate diagnostic kernel. On a 32768-byte read
  at position 32768 of the 524307-byte test file, use the usual
  KIO_TRY with the read length limited to 511. Return E_GEN after
  those 511 bytes complete and keep the original position and count
  update. Verify a single error 31 in the kernel log, position 33279
  through the alias and the caller's default and last error. Use the
  ordinary unmodified kernel for timing.
- Build `"$b/IOLIFE.EXE"` for [IOLIFE](../../tools/diskbg/iolife.c).
  Use one fresh win98rw-only FAT disk per argument with at least
  1 MiB free and no IOLIFE.INI. Run `two`, `public`, `key`, `section`
  and `reject` separately. Require IOLIFE PASS for the requested mode
  and exit zero. MISSED means the required pause or handle reuse was
  absent. The profile cases observe win98rw's slot allocation. See
  [the expected file and handle outcomes](../BENCH.md#file-handles-on-thread-exit).
- [WRITEC](../../tools/diskbg/writecheck.c) `write` checks exact counts,
  offsets and a concurrent reader on a second open, then flushes and
  reopens the 2 MiB file. Boot the resulting disk again with `verify`
  to check every byte and EOF. Use a different copy for `full` and
  prefill it to about 1 MiB free. This mode needs 64 KiB to 8 MiB free
  and no other writers. It expects that a write of 65536 bytes with room
  for 33279 and a one-byte append to the full disk fail with ERROR_DISK_FULL and [write
  nothing](../cleanroom/disk.md), as on Windows 98. Verify the prefix and restored free space after deletion.
  Use `fault` on a fresh diagnostic copy for the error-with-progress
  case. In the FAT branch of W98RW_FS_WRITE, limit the second 32768-byte
  write at position and size 32768 to 511 bytes once. Match the probe
  prefix (156, 31, 162, 37) after validating the buffer. If node_write
  succeeds with 511 bytes, return E_FULL and leave the ordinary cache,
  position and count updates in place. Require error 112, count, position
  and size all 33279. The caller continues without seeking, flushes and
  reopens the file. Verify all 65536 bytes, EOF and the filesystem.
  Keep this diagnostic kernel off every timing and main disk.

### Disk faults

`make CPU=486 B=build build/FAULTCHK.EXE build/FAULTDOS.COM`, then
`scripts/diskfault.sh`, about four minutes. It boots a copy of `usb.img` with a new FAT16 disk
as D:, served by [faultdisk.py](../../scripts/faultdisk.py) over NBD.
The probes write a command into `D:\FAULT.CMD`, and the server fails the next
writes or FLUSH CACHE commands, or reads of the sector with a given
directory entry. The script then boots the same disk without faults,
reads the files again and runs `fsck.fat -nv`. `PARTS=kfs` checks the
kernel's own drive, `PARTS=fsd` the same disk through IFSMgr
(`W98RW_FATFSD=D`). `PARTS=busy` lets a write and a FLUSH CACHE fail on a slow disk
while two threads flush and a third must go on running. A build from before the
[flush in the background](../BENCH.md#h02b-flush-in-the-background) fails that part.
`PARTS=silent` has one read and one write that the drive answers only after 20 s, longer than
the kernel waits. The kernel has to [reset the channel](../cleanroom/disk.md#2-ata-disks-atac) and send them again. A build
without that fails the write. `PARTS=usb` is a USB disk of the kernel's and `PARTS=usbfsd`
a removable one through IFSMgr. `PARTS=usbbusy` is `busy` on the USB disk, whose [flushes go in parts](../cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others). A build that sends no [SYNCHRONIZE CACHE](../USB.md#mass-storage) reports success for the failed drive flush.
Require `diskfault: PASS`. `B=` picks the build under
test and `FAULTCHK=` the directory with the probes, so that an older build
can be the control. [Results](../BENCH.md#h02b-disk-faults-on-the-ordinary-build).

### Pauses while files are flushed

`make CPU=486 B=build images build/FLUSHGAP.EXE`, then `scripts/flushgap.sh`, about 25 s. It boots a copy
of `bench.img` from a disk served by [faultdisk.py](../../scripts/faultdisk.py) with `SEEK=` ms (12) and `KIBPS=` (1536).
[FLUSHGAP](../../tools/diskbg/flushgap.c) prints the time of writes of three sizes and of their
flushes, alone and next to a busy peer, with the peer's longest gap and the lateness of a 10 ms
timer. Then another thread closes the file, uses its handle again, writes
on or ends the caller during a flush (`during=1` says that it got to run). The script stops
the machine without a shutdown, runs `fsck.fat` and lets a second boot read all files (`VERIFY=0` leaves that out).
Require `FLUSHGAP verify done` and no `FAIL`. `B=` picks the build, `EXE=` the probe for an older one and `RAM=` the MiB.
Compare the sums of write and flush in pairs of runs.
`DISK=usb` writes to a USB disk of the kernel's, `usbfsd` to a removable one through IFSMgr and `fsd` to an IDE disk through IFSMgr. With
`VFAT=path/of/VFAT.VXD` Windows 98's driver has the disk of the last two, and `IOSUBSYS="files"` loads disk drivers ([results](../BENCH.md#a-driver-that-waits-vfatvxd)). There
`1m-close` and `1m-copy` time a close and `CopyFile`, which write a removable disk out. `ARGS=dos` runs [FLUSHDOS.COM](../../tools/diskbg/flushdos.asm)
in a DOS window: commits of 256 KiB and of 512 bytes, then 1 MiB and a disk reset. `ARGS=dirs` times searches, attributes, opens, creates, renames and deletes
in directories that nobody has read before, from Win32 and from FLUSHDOS, without the second boot ([results](../BENCH.md#directories-and-dos-programs-behind-vfatvxd)). `ARGS=small VERIFY=0` only writes one file of 32 KiB and
flushes it, 100 times alone and 100 times next to the peer, and prints the median, the 90th percentile and the longest flush. The probe also runs on
Windows 98 from the StartUp group, its lines go to port E9h. [Results](../BENCH.md#h02b-flush-in-the-background).

### Callers that wait for a file system driver

`make CPU=486 B=build images build/FSDWAIT.EXE`, then `PROBE=FSDWAIT DISK=usbfsd VFAT=path/of/VFAT.VXD scripts/flushgap.sh`, about a minute, and the same with
`DISK=fsd`. [FSDWAIT](../../tools/diskbg/fsdwait.c) prints

- `turns`: in which order six threads end their flushes. Threads 5 (highest) and 3 (above normal) come before the others, except those that had begun.
- `crowd`: 24 threads that write and flush, and the free memory before, during and after.
- `meanwhile`: 12 small files made, listed, read and deleted while a thread writes and flushes, with the peer's longest gap.
- `threads`, `programs`, `windows`: threads, programs and DOS windows ended in the middle of a flush. `left` counts files that stayed open.

Require `FSDWAIT done`, no `FAIL` and no `fsck.fat` line. `ARGS=restart` restarts the machine while three threads flush, and the disk must be clean.
The probe also runs on Windows 98 SE from the StartUp group.

### Writing files

[WRITESPD](../../tools/diskbg/writespd.c) (`make CPU=486 B=build build/WRITESPD.EXE`) times 18 pictures of 288000 bytes with
180 ms of work after each, files of 5 MB in calls of several sizes, a copy and 100 small files: all of it, in
`WriteFile`, the longest call, fixed work right after, and a flush. Then it reads the files back. It also runs on
Windows 98 SE from the StartUp group. Its lines go to port E9h and `C:\WRITESPD.LOG`. The disk needs 25 MB free.
Compare on one machine: the [emulated 20CT](gd5429.md) has the PIO disk this is about.
`WRITESPD verify` reads the files again after a restart. [Results](../BENCH.md#writing-files).

`PROBE=WRITESPD ARGS=memory scripts/flushgap.sh` (2 to 5 minutes; also with `RAM=8 LIMIT=300` and with `SEEK=0 KIBPS=0`) writes 5 MB,
at once allocates and fills a quarter, a half and five eighths of the machine's memory, and later the same with nothing to write (`quiet`), first alone,
then next to a busy thread, whose longest `gap` it prints: during the write, while the memory is used, and during `quiet`. The second `longest` belongs to `quiet`.
Then the script checks the disk, and the file after a restart, as above. Require `WRITESPD verify done` and no `FAIL`.
`ARGS=quick` runs the shorter half of the timings.
`memory10` does one turn, with ten sixteenths of the memory, `memory10+` next to the busy thread. Compare with SE that way, one turn
for each start: SE's cache stays small once a program has used the memory. [Results](../BENCH.md#memory-right-after-a-big-write).
`tight` (`RAM=8 LIMIT=300`, about 2 minutes) keeps ten sixteenths of the memory filled, writes 5 MB and inverts a bitmap that is in the swap file, by lines and
in one call, alone and next to the busy thread. A minute of the taskbar's clock begins in most runs; start it several times. Results: [memory](../BENCH.md#with-all-memory-taken), [the clock](../BENCH.md#the-taskbars-clock-with-all-memory-taken).

### Pauses while the swap file grows

`make CPU=486 B=build images build/SWAPGAP.EXE`, then `scripts/swapgap.sh`, about a minute. It boots a copy of
`bench.img` with 512 MiB of free room (`ROOM=`) from a disk served by [faultdisk.py](../../scripts/faultdisk.py) with `SEEK=` ms (12) and `KIBPS=` (1536).
[SWAPGAP](../../tools/diskbg/swapgap.c) fills half of the memory and commits 144 MiB more, 8 MiB for each line: with `VirtualAlloc`, from a heap,
as DIB sections and as views of mappings. It prints the time, the longest gap of a busy peer and the lateness of a
10 ms timer, and compares what it wrote. `FAT32=2000 SET=SWAPSIZE=32` puts the file on a second disk with FAT32, `RAM=8` takes three minutes
(`LIMIT=280`). `SE=IMAGE` runs it on a copy of a disk with Windows 98 SE (its partition at sector 63).

`ARGS=race`, about a minute, on a quicker disk (3 ms, 8 MiB/s): six programs that commit all the time are ended while the file grows for them, two
threads commit and fill memory, and a third reads its own back and writes files. All of it is compared.

Require `SWAPGAP done`, `SWAPGAP disks ok` (`fsck.fat`) and no `FAIL`. `B=` picks the build, `EXE=` the probe for an older one.
[Results](../BENCH.md#a-swap-file-that-grows).

### Pauses while DLLs load

`make CPU=486 B=build images loadgap-files`, then `scripts/loadgap.sh`,
about 20 s. It boots a copy of `bench.img` from a disk served by
[faultdisk.py](../../scripts/faultdisk.py), which takes `SEEK=` ms (12) for
every request that does not follow the last one and `KIBPS=` (1536) for the data.
[LOADGAP](../../tools/diskbg/loadgap.c) prints the time, the longest gap of a busy
peer and the lateness of a 10 ms timer for each first load and program
start. `fm-end` is FM.EXE ended by the probe, with 100 ms of Sleep for what its window covered. It then ends a thread and a program during their load.
Require `LOADGAP ended ok` and `LOADGAP done`. `B=` picks the build and
`LOADGAP_FILES=` the directory with the probes. A build from before H03 stops at
`thread done too early`, since its load does not let the test run. So
does a disk without delays. Compare in alternating order, one VM at a
time. [Results](../BENCH.md#h03-reads-before-the-loader-lock).

`READS=1` times what the system reads and writes for a program instead, about 30 s: an INI file, a
picture, an icon, a version, a COM server, two sounds, a copy, and writes and deletes of
6 MiB ([loadgap-files.py](../../scripts/loadgap-files.py) makes the files in `C:\LGREADS`). It stops the sound 200 ms before the copy: when
the PC speaker driver ends, the clock can step forward and every program sees a gap that none had. Require `LOADGAP done` and
no `FAIL`. For Windows 98 SE start `LOADGAP.EXE reads` with the same directory. [Results](../BENCH.md#reads-and-writes-inside-the-system).

`STARTS=1`, about 20 s, times first starts: a program that CreateProcess finds in PATH's last folder, the first text in two fonts, and loads
and a program from a CD, whose drive takes `CDSEEK=` ms (120) and `CDKIBPS=` (1200). Require `LOADGAP done` and no `FAIL`: the relocated DLLs' pointers are checked.
`SE=IMAGE` runs it on a copy of a disk with Windows 98 SE (its partition at sector 63), a few minutes with
`LIMIT=400`. [Results](../BENCH.md#first-starts-path-fonts-and-cds). For a disc that is changed or taken out run [cdpage.sh](#programs-on-a-cd) too.
`make check-kernel` checks with random files that a write or delete reads nothing
from the FAT after the kernel has looked at it (`probe_op` in [shortwrite.c](../../tests/host/shortwrite.c)).

### Pauses in long DLL calls

`make CPU=486 B=build images build/CALLGAP.EXE`, then `PROBE=CALLGAP scripts/wndgap.sh`,
about a minute. It boots a copy of `bench.img` on the clock of the
486 [bench](../BENCH.md#how-we-measure) (`ICOUNT=` empty: at the host's
speed, `QCPU=pentium`). [CALLGAP](../../tools/diskbg/callgap.c) first times
the calls alone, then calls KERNEL32 with 1 MiB of its own memory at a time
and prints the time, the longest gap of a busy peer process and the
lateness of a 10 ms timer. Then come the interleavings of the text calls
(conversions, comparing, case and character types, moving and filling memory): other threads get in at each
instruction of 89 short ones (the trap flag), at the timer's ticks of long ones, a source faults, threads and
programs are stopped and ended inside a call. Every result is compared with
an undisturbed one. Require `step`, `tick`, `fault`, `ended`, `programs` ok
and `CALLGAP done`. The second number of `ended` is how many of the 30 threads
were stopped in KERNEL32. A build from before H08b stays in the `ended` part, since
a thread that only converts lets nobody run.

A kernel built with `CC='gcc -DOPEN_STEP'` takes the single steps itself and
switches there as the timer does. It logs each offset in the open code
where another thread took over once, `OPENPC step` or `OPENPC tick`. Compare
them with a disassembly of KERNEL32 between `nls_open_start` and
`nls_open_end`. A kernel object from another build has to be made again, `cpu.o` too. The probe also runs from StartUp on Windows 98 SE, with
its copy in `C:\`. Results: [pauses](../BENCH.md#h08b-text-conversions),
[speed](../BENCH.md#speed-of-text-calls), [UTF-16, UTF-7 and memory](../BENCH.md#utf-16-utf-7-and-memory-calls).
SE has no `GetStringTypeW`, `LCMapStringW` and `CompareStringW`: they fail, and the probe leaves them out.

### Pauses in window operations

`make CPU=486 B=build images build/WNDGAP.EXE`, then `scripts/wndgap.sh`,
about 20 s, with the settings of [CALLGAP](#pauses-in-long-dll-calls).
[WNDGAP](../../tools/diskbg/wndgap.c) runs 43 USER32 operations alone and
then next to a busy peer process: texts in an EDIT control, a list of
1000 strings, 100 controls, whole windows, messages, text functions, drawing. For each it
prints the time alone and in company, the longest gap of the peer and the
lateness of a 10 ms timer. Require `WNDGAP done`. It also runs from StartUp on
Windows 98 SE, with its copy in `C:\`. Results: [messages](../BENCH.md#h08c-sendmessage), [windows and drawing](../BENCH.md#windows-and-drawing-of-user32).

GUITEST checks 242–245 ([sends.c](../../tests/guitest/sends.c)) run next to a
computing thread and one that wakes every millisecond. A program that only sends
messages has to let the first one run. Then come 20 rounds of sends six deep between two
windows, a window destroyed by its own message, a handle used again, a
send back from another thread, a timeout whose late answer must not
reach the next send, and two threads that send to each other at once. The
order and results are compared with fixed ones, which Windows 98 SE gives too:
`make build/SENDTEST.EXE` builds these checks alone, since GUITEST does not
load there. A kernel built with `CC='gcc -DTURN_ALWAYS'` gives the CPU away at
every return from `SendMessage`. Require `test-user32` to pass with it.

GUITEST checks 276–278 ([turns.c](../../tests/guitest/turns.c)) do the same for windows and drawing. Loops
of one call each (`CreateWindowEx` with `DestroyWindow`, `wsprintf`, `FillRect`, `DrawText`, `DrawEdge`, `GetKeyState`,
`SetCursorPos` with `PeekMessage`) have to let a computing thread run. The last two read the BIOS's flags in the page at 0,
which the kernel opens for one stepped instruction: a quantum may end there, and the step must not end the program at
the scheduler's next breakpoint. Then two threads at once make, move, show and destroy windows, and each round's messages
must be those of a thread alone, as must the pixels of a picture of USER32's drawing calls.
`PROBE=TURNTEST scripts/wndgap.sh` runs these checks alone (`make build/TURNTEST.EXE`), and so does StartUp on
Windows 98 SE, which prints the same line of messages. Require `TURNTEST: done`.

### Windows placed in a batch

GUITEST checks 217–219 ([defer.c](../../tests/guitest/defer.c)) place windows with
`DeferWindowPos` and compare the messages, their order and flags and the return
values with fixed lines, which are those of Windows 98 SE: sizes, moves onto each
other's place, the Z order, showing and hiding, one window twice, a changed
`WM_WINDOWPOSCHANGING`, windows destroyed before and during the call, a batch
inside a child's `WM_SIZE`, top-level windows, children of two parents, and wrong
and used handles. After each case the pixels show the children where they are and
nothing where they were. A hundred children in one batch may erase their parent once.
`make build/DEFERTST.EXE` builds these checks alone. On SE run it from StartUp
or `run=` and require `DEFERTST: done`. [Results](../BENCH.md#enddeferwindowpos).

GUITEST check 220 ([moves.c](../../tests/guitest/moves.c), alone `make build/MOVETEST.EXE`) records which pixels of a
moved window go along: the messages with their regions, the update regions after the call, and the pixels before and
after the painting. Each case runs as a batch, by `SetWindowPos` and by `MoveWindow`, with and without `WS_CLIPCHILDREN`,
`WS_CLIPSIBLINGS` and `CS_HREDRAW | CS_VREDRAW`. Four groups change the client area with
a menu bar, a title, scroll bars and the window's size, in classes with and without the two styles. The last group compares
the picture of a hundred children. The checksums are of Windows 98 SE, whose rules for a batch are:

- All windows go to their new places first, then their pixels are copied in the order of the batch. A pixel is not kept when
  an earlier window of the batch has put its own over it, nor where such a window was before.
- What all of them uncovered is invalidated once, after that: the `WM_NCPAINT` of each window brings the whole region.
- No pixel is kept where a parent without `WS_CLIPCHILDREN` has something to paint, since it will draw over the child. Such
  a parent is not erased before the call returns either. This holds for a single move too.
- An entry for a window that is in the batch already does nothing if it asked for the place and size that the window had
  before the call.
- Top-level windows follow the same rules.

Not copied: under a parent with children that lie on each other SE leaves old pixels of a child in a window placed with
`SWP_NOCOPYBITS`, win98rw draws it all. A region of more than 96 rectangles gets coarser here, so that
more is painted than on SE, 18 of 100 children that moved a little. [Results](../BENCH.md#pixels-that-go-along).

### Sharing the processor

`make CPU=486 B=build images build/CPUSHARE.EXE`, then `PROBE=CPUSHARE scripts/wndgap.sh`, about 25 s.
[CPUSHARE](../../tools/diskbg/cpushare.c) works (computes, draws, sends messages) next to one or two copies of itself, which compute
or make one short system call after another, and next to a thread that sleeps and wakes. For each case it prints what each
got done, in percent of what it does alone in the same time (`share`, `peer`), how often and for how long the others ran, how
late the sleeping thread was (`late_ms` at most, `late_avg` on average) and its own part of the CPU (`own`). The `signal-30` thread waits for an
event that the working program sets every 30 ms. CPUSHARE's window is the active one, so [its program goes first](../BENCH.md#a-game-next-to-a-busy-program): require `CPUSHARE done` and a `share` near
80 with a `peer` near 20 (68 and 17 with two peers). Before that rule, and on SE, each got about half. It also runs from `run=` on Windows 98 SE, with its copy in `C:\`. [Results](../BENCH.md#sharing-the-processor).

W32TEST check 157 is the worst case in short: a computing thread next to one that calls `GetSystemTime` in a loop must
get at least a quarter of the time. It is left out on a CPU without CPUID's DE bit, as 86Box shows itself without
[`cpu_debug_regs_486`](../../86box/README.md): breakpoints do nothing there.

Check 158: a thread that sleeps 10 ms ten times next to two computing ones needs at most 350 ms, 200 as a rule. Before
[threads that slept went first](../BENCH.md#sleeping-next-to-busy-programs) it was 400.

Checks 163 and 164 run a copy of W32TEST that computes. A thread that sleeps 10 ms ten times next to it, without `timeBeginPeriod`, needs at most
350 ms, 110 as a rule. Then W32TEST says that it has the active window (`W98RW_SetFront`) and computes too: it must get at least 60% of the CPU, 80 as a rule.
Why: [a game next to a busy program](../BENCH.md#a-game-next-to-a-busy-program).

Check 165: twenty `PulseEvent` calls next to a computing thread take at most 100 ms, 0 as a rule (20 ms or more each before). A pulse lets go
every thread that waits on a manual event, also one that waits for either of two objects, exactly one on an automatic event, and leaves both reset.

### Answers to signals

`make CPU=486 B=build images build/SIGNALS.EXE`, then `PROBE=SIGNALS scripts/wndgap.sh`, about 25 s.
In [SIGNALS](../../tools/diskbg/signals.c) a busy thread computes and signals now and then: events, semaphores, mutexes, messages, `ResumeThread`,
critical sections, APCs. Each line gives a kind of signal, the priority of the waiting thread against the busy one and its process (`same`, `other`), then
the time until it ran in tenths of a ms (`avg`, `min`, `max`), how many of the 12 answers came before the signalling call returned
(`before`) and how many did not come in 2 s (`lost`). `burn` is how long the waiting thread computes after each signal, in ms. The `share` lines
divide the CPU between the two, `flood` posts 300 messages, `order` lets four threads A to D wait for one object. Require `done`, `lost=0` for priorities from 0 up,
`before=12` or nearly, and `ABCD` for four signals to equal threads. It also runs from StartUp on Windows 98 SE. [Results](../BENCH.md#answering-a-busy-program).

W32TEST check 159 is the short form: of ten signals of a busy thread the waiting one must answer at least seven within 5 ms. Main answered about a quarter.

### Below a busy thread

`make CPU=486 B=build images build/LOWPRIO.EXE`, then `PROBE=LOWPRIO scripts/wndgap.sh`, about 30 s.
In [LOWPRIO](../../tools/diskbg/lowprio.c) one busy thread computes (`x2`: two of them, `turns`: two that wait for each other) and another one of the same or a lower priority
computes as well (`compute`), waits for an event that the busy one sets (`event`) or sleeps (`sleep`), and computes `burn` ms after each wait. Each line gives the two priorities as
`SetThreadPriority` takes them, how many waits ended (`wakes`), how late the thread ran (`late`, `late_max`), its part of the CPU and the busy ones' (`share`, `busy`, in percent) and
its longest time without the CPU (`gap_max`), times in tenths of a ms. The last lines time new threads. Require `LOWPRIO done`, `late` near 100 with `burn=0`, and
`share` near 26, 7, 2 and 1 for `compute` 1, 2, 4 and 7 levels below, and near 13 and 5 for `turns` 1 and 2 levels below. `gap_max` stays under 700, 1500, 3500 and 6500 for the four levels: far above means that a thread owes too much. It also runs from StartUp on Windows 98 SE. [Results](../BENCH.md#below-a-busy-program).

W32TEST check 160 is the short form: ten sleeps of 10 ms one level below a busy thread need at most 400 ms, 200 as a rule. Before, each took up to 2 s.
Check 161 lets a thread compute one level below a busy one while a third one wakes every 4 ms: it needs 24% of what both get, 33 as a rule. Before, it got 17.

### Pauses in drawing

`make CPU=486 B=build images build/GDIGAP.EXE build/PAINTTEST.EXE`, then
`PROBE=GDIGAP scripts/wndgap.sh`, about 20 s.
[GDIGAP](../../tools/diskbg/gdigap.c) does with 68 GDI32 operations what WNDGAP does with
windows: blits, DIBs, pixels, lines, shapes, curves, paths, text, objects, DCs and regions.
Require `GDIGAP done`. Results: [loops and pictures](../BENCH.md#h08d-drawing), [long calls](../BENCH.md#long-drawing-calls), [curves, paths and regions](../BENCH.md#curves-paths-regions-and-stretches-onto-themselves), [regions and wide pens](../BENCH.md#regions-wide-pens-and-large-dib-sections), [raster operations](../BENCH.md#raster-operations-with-a-brush-and-getdibits), [8-bit pictures on deeper surfaces](../BENCH.md#pictures-of-8-bits-on-deeper-surfaces), [16 and 32 bits](gd5429.md#copies-between-16-and-32-bits-a-pixel).

GUITEST checks 246–249 ([paints.c](../../tests/guitest/paints.c)) draw next to a
computing thread and one that wakes every millisecond. A program that only draws
has to let the first one run. 104 pictures and 264 sets of random lines, shapes, fills and raster
operations must come out as they do alone. Check 247 verifies that each new
brush is selected before drawing. The 24-bit tile is 8×8. The old 5×7
tile was too small for selection and the test lost the rejected brush. Compare
shape checksums only between builds with the same tile and random sequence.
Then a thread draws while another selects, deletes and makes DCs and bitmaps, and moves,
sizes and closes the window below another one. No new object and no other window may
get any of its pixels, and no GDI object may be left. `PROBE=PAINTTEST scripts/wndgap.sh` runs these checks
alone; the sums it prints compare the pixels of two builds (`-DMORE=n` added to the
compiler's flags draws n times as many shapes). On SE a flood fill at 32 bits a pixel through
many rectangles is a page fault, so PAINTTEST leaves that one out; GUITEST has it. Both
probes also run from StartUp on Windows 98 SE, with their copy in `C:\`. In the
earlier SE run with the 5×7 tile, PAINTTEST printed all its sums and then
ended with a `FAIL` after about 6 minutes: shape 0
at 1 bit a pixel, drawn again beside busy threads, differs from the one drawn alone.
The cause is not known, and the checks after it have not run on SE. The
kernel with `-DTURN_ALWAYS` gives the CPU away at the end of every drawing
call and after every few rows of a picture. Require `test-user32` to pass with it.

PAINTTEST also copies bitmaps onto themselves through a region, in nine directions. At its end it prints a sum for each pair
of 6 target and 8 source formats, drawn with 40 random `StretchBlt` and 40 `StretchDIBits` calls (sizes, directions, modes, raster
operations, clip region), and for `CreateDIBitmap` from each format. Compare these lines between two builds.
Check 247 compares scaled bitmaps with the source pixel by pixel, and the entries that a DIB of any colours gets on
the 8-bit screen with a search for the nearest static colour.

GUITEST checks 215 and 216 ([scrolls.c](../../tests/guitest/scrolls.c)) call `ScrollDC` 26 times, half of
them under another window. The update rectangles and the sizes of the regions are those of Windows 98 SE;
what is not to be painted has to be the moved pixel or the old one.

### Inverting rectangles

`make CPU=486 B=build images build/INVPROBE.EXE`, then `PROBE=INVPROBE ARGS="t p 8 16" scripts/wndgap.sh`, about 20 s.
[INVPROBE](../../tools/diskbg/invprobe.c) times 23 loops of `InvertRect`, `DrawFocusRect` and their relatives (`t`) on the
screen and in a bitmap, and prints a sum for each of 126 pictures (`p`): rectangles of many sizes, also empty, reversed, clipped, scaled and
mirrored, then eleven controls with the focus, and six pictures of 600×400 with large focus frames (numbers 200 to 205). The numbers are the depths to set. `f` writes the pictures to `C:\INV8.BIN` and so on, 200×120
pixels of three bytes each (17 MB for two depths, more than bench.img holds: use the system disk). On Windows 98 SE start it with arguments from another
program, since `run=` in WIN.INI splits them.

Require the sums of the first 104 pictures and of 200 to 205 to be SE's. Those of controls differ, since fonts and some sizes do:
compare the colours of the dots there. [Results](../BENCH.md#inverting-rectangles), [large frames](../BENCH.md#large-focus-frames).
GUITEST check 279 ([pixels.c](../../tests/guitest/pixels.c)) compares each pixel with the [rule](../cleanroom/inverting.md) in DIB
sections of 1 to 32 bits, through a region too.

### Speed of lists and curves

`make CPU=486 B=build images build/LVTIME.EXE build/CURVTIME.EXE`, then `PROBE=LVTIME scripts/wndgap.sh` and
`PROBE=CURVTIME scripts/wndgap.sh`, about 20 s each. [LVTIME](../../tools/diskbg/lvtime.c) fills a list view with 1000 items in each of the
four views, scrolls, paints and selects. [CURVTIME](../../tools/diskbg/curvtime.c) times 24 GDI32 calls (curves, paths, arcs, regions,
monochrome bitmaps) on the screen and on a 32-bit DIB section. Require `done` and no `FAIL`. Both also run from StartUp on Windows 98 SE;
compare the DIB section there, since its display driver draws on the screen. Built with `-DPHASE` they mark each operation for
[qprof](../BENCH.md#where-the-time-goes-profiling). [Results](../BENCH.md#scrolled-lists-and-curves), [later ones](../BENCH.md#curves-and-reports-again),
[the last of the lists](../BENCH.md#pages-of-reports-and-lists).

To see that a change of drawing keeps the pixels, build DRAWSUM ([drawsum.c](../../tools/diskbg/drawsum.c), `make CPU=486 build/DRAWSUM.EXE`) and run
`ICOUNT= PROBE=DRAWSUM scripts/wndgap.sh` once with the old and once with the new GDI32.DLL in the image. It makes random calls (curves,
polygons, arcs, lines, regions, paths) at six colour depths and prints a sum of the pixels, regions and answers for each block. Every line must be equal.

### Hot keys

`RegisterHotKey` and `UnregisterHotKey` ([hotkey.c](../../w32/user32/hotkey.c)) did nothing and said it worked. Now they
answer as Windows 98 SE does, measured with `HOTKPROB /R` and `/H` ([source](../../tools/hotkprob/hotkprob.c)) on
29 December 2026. GUITEST check 304 ([hotkeys.c](../../tests/guitest/hotkeys.c)) keeps the rules:

- A key with the same modifiers has one owner in the system. A second registration fails, also by the same window. A refusal does
  not set the last error.
- The same window and number with another key take that key in place of the first one, which is free again.
- The window must belong to the calling thread, or be NULL for a message without a window. Any number, key and modifier
  bits are taken, also Alt+Tab, which then goes on switching windows.
- They go with the window, the thread or the process.
- `WM_HOTKEY` comes once however long the key is held, and before keys that wait to be read. No window gets the press.
  The release goes to the window in front, with bit 30 of lParam clear.
- None works while `SPI_SETSCREENSAVERRUNNING` is set or DirectDraw has exclusive mode: the key is an ordinary one then.

On 30 December 2026 a QEMU comparison with SE used `keybd_event` for Win+A and Alt+A, both one key at a time and
before reading the queue. The press still counts for `GetAsyncKeyState` when the hot key takes it. The release has
lParam 80000001h (A) or A0000001h (A with Alt), with a zero scan code. Use VK_MENU to inject Alt. VK_LMENU gave
ordinary key messages on SE. What the shell does with the Windows key is [here](shell.md#the-windows-key).

`GetQueueStatus` counts a press or release from `keybd_event` as QS_KEY. In the SE comparison, every message
from 0100h to 0108h sent by `PostMessageA` and a WM_CHAR from `TranslateMessage` counted as QS_POSTMESSAGE.
After injecting N down and up, then posting WM_CHAR, the new bits are QS_POSTMESSAGE and the current bits
are QS_POSTMESSAGE | QS_KEY. Even with PM_QS_INPUT, `PeekMessageA` takes WM_CHAR first. GUITEST 304 checks
this order and both words of the status. Wine's own PM_QS check skips the dependent cases on this result.

Both generated and explicitly posted `WM_HOTKEY` set QS_POSTMESSAGE and leave QS_HOTKEY clear. Post WM_APP,
press and release the combination, then post WM_APP+1 from the WM_APP handler. SE reads WM_APP, WM_HOTKEY and
WM_APP+1 before the ordinary key messages. GUITEST 304 checks both queue flags and the order with F9.
SE refuses a global WH_KEYBOARD_LL hook. SetWindowsHookExA leaves the last error alone and SetWindowsHookExW
sets ERROR_CALL_NOT_IMPLEMENTED. [Wine checks](../directx/winetest.md#windows-98-se-expectations) cover both.

### Keys that a program presses

GUITEST check 298 ([typing.c](../../tests/guitest/typing.c)) presses keys with `keybd_event` and `SendInput` and posts key
messages: every virtual key alone, with Shift, Ctrl, Alt and their combinations, with its place (scan code), without
one and with a wrong one, Caps Lock and Num Lock, held keys, and characters typed as numbers with Alt. It records
the messages, the characters, what `TranslateMessage` returned and the key states, and the whole tables of `MapVirtualKey`,
`VkKeyScan`, `OemKeyScan` (characters below 80h) and `ToAscii`, in the US and in the Russian layout: 6126 records in 34 groups. 32 groups are the same on
Windows 98 SE. TYPETEST prints the two groups with OEM numbers without checking
their sums. The characters depend on the code page, 437 on the SE used.
For full coverage verify that `SendInput` resolved and the Russian layout
loaded. [test_typing](../../tests/guitest/typing.c) skips the corresponding
groups if either is missing, so a pass alone does not establish coverage.
`make build/TYPETEST.EXE` builds it alone; it is used like CCTEST. SE needs `KBDRU.KBD` in `WINDOWS\SYSTEM` for the Russian part.

What SE does ([keys.c](../../w32/user32/keys.c) and [kbd.c](../../w32/user32/kbd.c) follow it):

- `TranslateMessage` makes the character from the virtual key and the key states of the messages read so far. The place
  in lParam does not count. Before, ours knew characters only by the place of keys that were really pressed, so a key
  from a program that named its place typed nothing.
- It returns TRUE for every key message, also for a key without a character and for one that goes up. A message with bit 31 of
  lParam set gives no character.
- `keybd_event` and `SendInput` pass on the key and the place as they get them. A place without a key gives virtual key 0:
  `KEYEVENTF_SCANCODE` and `KEYEVENTF_UNICODE` are Windows 2000's. Bit 24 of lParam follows `KEYEVENTF_EXTENDEDKEY`, bit 30
  says whether the key was down.
- A key belongs to the window that has the focus when the message is read, not when the key was pressed (GUITEST 296, `DLGTEST`).
  Before, a key typed ahead of a change of the focus went to the old control. If that was destroyed the key was lost: a lost
  release of Ctrl left it down for `GetKeyState`.
- Caps Lock, Num Lock and Scroll Lock turn when a program presses them, and `SetKeyboardState` sets them.
- The low bit of `GetKeyState` turns with every press of any key. `VK_LSHIFT` and the other five sides are keys of their own that nothing
  sets; ours also answer for the real keys.
- Alt held and a number on the keypad types that character of the OEM code page when Alt goes up, of the ANSI one with a zero in front,
  modulo 256. The places count, not the keys. Another key starts the number again.
- In the Russian layout the right Alt key is Ctrl and Alt, and types `@ $ ^ & [ ] { } < > ~ ' "` and others.

- `OemKeyScan` returns the shift state as 2 Shift and 4 Ctrl, and -1 for a character that needs Alt or that the code page
  only has something similar to. In the Russian layout it still finds the keys of Latin letters, which `VkKeyScan` does not.

Wine's `user32:input` expects `OemKeyScan` to agree with `VkKeyScanW`, which does nothing on SE. So SE fails 250 of
those 512 cases, and so do we (134 before).

Real keys go the same way. 38 of them, pressed in QEMU in both layouts, gave the same messages on SE and here.
Not copied: SE makes ¶ (B6h) of OEM character 14h, ours leaves the control character.

### Lines of an EDIT control

GUITEST check 249 ([edits.c](../../tests/guitest/edits.c)) gives a multi-line EDIT
control 15 texts with blanks at its right edge and compares where the lines start with
fixed numbers, which are those of Windows 98 SE. Then come 400 random edits in each of
three controls (two that break lines, one that does not). After each one the text and the
lines have to be those of a control that is given the whole text at once. After
every fourth the pixels have to be those of a full repaint.

`make build/EDITTEST.EXE` builds the check alone and prints the lines, the selection
and the first visible line after each edit. On SE run it from StartUp and
require `EDITTEST: done`. There `EDIT lines after edit` is expected 188 times: SE does not
always break the line before an edit again. [Results](../BENCH.md#lines-of-an-edit-control).

### Messages of an EDIT control

GUITEST check 11 ([fields.c](../../tests/guitest/fields.c)) sends an EDIT control its
messages in some 2300 steps and records the answers, the notifications, the text, the
selection, the rectangle, the lines, the caret and the scroll bars. The checksum of each
of the 23 groups is the one of Windows 98 SE. `make build/FIELDTST.EXE` builds the check
alone. On SE run it from StartUp and require `FIELDTST: done`. It prints every record to
port E9h, so a group that differs is found by comparing the two logs. Its last lines are
the margins of real fonts, which differ between the systems.

What SE does ([edit.c](../../w32/user32/edit.c) follows it):

- **Frame.** `WS_BORDER` without `WS_EX_CLIENTEDGE` is taken out of the style, and the control
  draws the frame inside its client area.
- **Rectangle** (`EM_GETRECT`). The client area less 2 pixels on each side with that frame, 1
  with a sunken edge, 0 plain; above and below only if a line still fits. A multi-line control
  shows whole lines only, and keeps its old rectangle when the new one is smaller than
  a character. `EM_SETRECT` works in multi-line controls. Margins do not count in it, and
  a new size or font or a NULL resets it.
- **Margins.** `EM_SETMARGINS` moves the edges of the rectangle and answers 0. `EC_USEFONTINFO` and
  `WM_SETFONT` give an outline font what its characters reach out of their cells, if two average
  letters fit between them. Raster fonts have none.
- **Line ends** are `\r\n` and `\r\r\n`. A single `\r` or `\n` is a character. `EM_FMTLINES` with TRUE puts
  `\r\r\n` into the text wherever a line is broken now. With FALSE it takes out every one.
- **Undo** keeps one step: what was typed without a gap and what it replaced, or what was
  deleted without a gap. Undoing twice brings the change back. `WM_SETTEXT`, `EM_SETHANDLE` and
  `EM_REPLACESEL` clear it, the last one records itself only with `wParam` TRUE.
- **Notifications.** A single-line control sends one `EN_UPDATE` and `EN_CHANGE` for each operation,
  `EN_MAXTEXT` before them. A multi-line one sends the pair for the deletion and for the insertion,
  then `EN_MAXTEXT`, and none for `WM_SETTEXT`. A control that is not a child tells its owner.
- **Size.** The limit is 30000 characters at first. Without `ES_AUTOHSCROLL` a single-line
  control takes what fits its width. Without `ES_AUTOVSCROLL` a multi-line one takes back an
  insertion that makes too many lines.
- **Scrolling.** `EM_SETSEL` scrolls a single-line control, a multi-line one waits for
  `EM_SCROLLCARET` or a key. Sideways it goes a quarter of the width further than needed (multi-line)
  or puts the caret at three quarters (single-line).
- **Drawing.** A multi-line control draws at once, not at the next `WM_PAINT`: after `EM_REPLACESEL`, `EM_SCROLLCARET`,
  `EM_LINESCROLL`, `EM_SCROLL` and the scroll bars no update region is left (GUITEST 301). Not copied: `WM_SETREDRAW`
  answers 1 on SE and changes the update region itself.
- **The caret where a line is broken.** The position is the end of one line and the start of the next. After an edit,
  End, Up, Down or a click there the caret stands at the end of the first, and the control scrolls to show that
  line. After `EM_SETSEL`, Left, Right, Home, Page Up and Page Down it is at the start of the second. End pressed again
  stays, Home and `EM_LINEINDEX` -1 go by the line the caret is seen in, `EM_LINEFROMCHAR` -1 by the position.
- **Keys with the caret out of sight.** Up, Down and the pages bring it to the line above the first
  one shown or below the last at most, so the text moves by one line and not to where the caret was.
- **Arrows.** Left and Right start at the caret, also when text is selected: without Shift the selection goes, and the
  caret moves by one. In a single-line control Up is Left and Down is Right. In a multi-line one Up and Down go to the
  nearest side of a character, and do nothing with Ctrl.
- **Words.** A word is all between two blanks (space, tab) with the blanks after it. Punctuation and character A0h belong to it.
  A line end is a word of its own; single `\r` characters start one, a single `\n` ends one. Ctrl+Left goes to the start of the word before
  the caret, Ctrl+Right to that of the next one.
- **Double click.** It selects the word at the mouse with its blanks: between two words the first, at the start of a line the one
  there, and leaves the selection on an empty last line. Until the button comes up the mouse then selects whole words.
- **The program's words.** `EM_SETWORDBREAKPROC` replaces the rules for keys, double clicks and line breaks. It answers 0, and the lines
  are broken again after the next change.
- **Line ends in one line.** A single-line control shows `\r` and `\n` as characters, and the arrows stop between them.
- **Dialogs.** After `WM_GETDLGCODE` with a message a multi-line control handles the dialog's keys: Tab
  sends `WM_NEXTDLGCTL`, Enter presses the default button (unless `ES_WANTRETURN`), Esc posts `WM_CLOSE`.

Not copied: a limit above 65535, which SE cuts and we keep; Ctrl+A, which selects all here and does nothing
on SE; the page of a horizontal scroll bar, which is several times the width on SE;
`EM_SETMARGINS` on a text that is there, whose lines SE leaves broken for the old width; and
the old line breaks SE sometimes [keeps after an edit](#lines-of-an-edit-control).

Up and Down in a proportional font: SE goes to the right side of a character after about a third of its width, we after half.
`EM_GETWORDBREAKPROC` answers with a function of its own on SE when the program has set none, with NULL here.

Wine's `user32:edit` went from 313 failures to 27. SE has 38 without
`test_contextmenu` and `test_format_rect`, where it hangs and crashes. Most of ours are SE's too. On the way three
things outside the control were fixed: messages posted to a destroyed window reached the next window
with its handle, a program that ended with the clipboard open kept it closed to all others, and
`AdjustWindowRect` counted a caption for style 0.

### The menu of an EDIT control

GUITEST check 12 ([fieldmenu.c](../../tests/guitest/fieldmenu.c)) opens the menu for 26 kinds of
content and style, at several points, by messages and by real keys and clicks. It records the
items, the place, and what the control and its parent hear. The checksums of its eight groups are those of Windows 98 SE.
`make build/FLDMENU.EXE` builds the check alone. On SE run it from StartUp, require `FLDMENU: done` and
compare the logs. The line after `every message` is for reading only and differs.

- `WM_CONTEXTMENU` first gives the control the focus. The click moves neither the caret nor the selection.
  The menu's top left corner is at the point, or in the middle of the window for the keys (`lParam` -1).
- The items are Undo, Cut, Copy, Paste, Delete and Select All, in Russian if that is the user's language
  ([lang.c](../../w32/user32/lang.c)).

| Item | Number, sent to the control as a message | Can be chosen |
|---|---|---|
| Undo | `WM_UNDO` | as `EM_CANUNDO`, also when read-only |
| Cut | `WM_CUT` | with a selection, not read-only |
| Copy | `WM_COPY` | with a selection |
| Paste | `WM_PASTE` | with text in the clipboard, not read-only |
| Delete | `WM_CLEAR` | with a selection, not read-only |
| Select All | 401h, sent as `EM_SETSEL` 0, -1 | unless all of it is selected, or there is no text |

- In a password only Undo and Select All can be chosen. A multi-line control with `ES_PASSWORD` is none: it shows
  and copies its text until `EM_SETPASSWORDCHAR`.
- The control owns the menu with `TPM_NONOTIFY` and `TPM_RETURNCMD`: it hears `WM_MENUSELECT`, but no
  `WM_INITMENUPOPUP` or `WM_COMMAND`. The right button chooses too.
- Ctrl+X, C, V, Z, Shift+Delete, Shift+Insert, Ctrl+Insert and Alt+Backspace send the control the same messages, and
  `WM_CUT` sends `WM_COPY`. A program that watches for those messages sees every way.

A program that ends with a menu open (Ctrl+Alt+Del, a failure) takes only its own menu along. The state of the open
menu is shared by all programs and lies on the stack of the thread that runs it, so
`menu_end` ([menu.c](../../w32/user32/menu.c)) drops it with that process or thread. The check ends GUITEST `/M` this way and then opens a menu.

Found on the way in every popup menu: the window that had the mouse captured does not get it back, the owner hears
`WM_CAPTURECHANGED` at the end, `WM_MENUSELECT` has `MF_MOUSESELECT` for the mouse, and the Enter that
chooses an item no longer reaches the owner as a character (it would have been a new line here).

A clipboard with Unicode text alone leaves Paste disabled. SE opens the menu for
the real menu key only. Here a `WM_KEYUP` with `VK_APPS` that a program sends does it too.

### Buttons and the focus

GUITEST check 13 ([clicks.c](../../tests/guitest/clicks.c), alone `make build/CLICKTST.EXE`) records what the nine kinds of
buttons and their parent hear, against checksums of Windows 98 SE.

- A button with BS_BITMAP keeps the caller's bitmap. BS_ICON takes an icon and returns it for IMAGE_ICON and
  IMAGE_CURSOR. A mismatched image or a plain text button returns zero and leaves the old image alone.
  `BM_SETIMAGE` returns the previous image and invalidates the button. The caller still owns both images.
  On 30 December 2026 CLICKTST checked these handles and a pixel at the centre of a bitmap button on SE and win98rw.
- `BM_CLICK` is `WM_LBUTTONDOWN` and `WM_LBUTTONUP` at 0, 0. The button takes the focus, unless it is disabled. A disabled
  one clicks all the same.
- The mouse and the space bar capture the mouse and send `BM_SETSTATE` 1 and 0. An automatic button then sends itself
  `BM_SETCHECK`. The capture ends, and `BN_CLICKED` comes last.
- A radio button that gets the focus unchecked sends `BN_CLICKED` (after `BN_SETFOCUS`) and stays unchecked, automatic
  or not. The mouse and Alt+letter do not add this one to the click.
- An arrow key in a dialog also clicks an automatic radio button that is not checked, with `BM_CLICK`.
- `BM_SETCHECK` takes 0 and 1, and 2 only for the three-state kinds. Push buttons and group boxes ignore it. `WM_NCHITTEST` of
  a group box is `HTTRANSPARENT`.
- `WM_INITDIALOG` of a dialog with `DS_CONTROL` has 0 in `wParam`, and TRUE does not move the focus.
  Any other dialog without controls takes the focus itself.

Not copied: SE never returns from `BM_CLICK` to a hidden or disabled automatic radio button, so the check leaves it out.
`GetNextDlgTabItem` in a dialog without tab stops: see [Dialogs and menus](#dialogs-and-menus).

### The states of a window

GUITEST check 96 ([states.c](../../tests/guitest/states.c), alone `make build/WNDSTATE.EXE`) records the Z order, the
active window, places, return values and messages while windows with and without owners are shown, hidden, minimized, maximized, moved
to another parent, disabled and flashed. Its four checksums are of Windows 98 SE.

Owners and the Z order:

- A window that is raised takes its owner and all windows of that owner along. One that is lowered does so too. An owner
  never covers a window it owns.
- `HWND_TOPMOST` and `HWND_NOTOPMOST` go to the whole group. Only a child of another window than the desktop ignores them.
- When the active window goes away, its owner is next, else the next window that can be used. A tool window is
  chosen only if it has been active before.

`ShowWindow`:

- It returns nonzero when the window was visible. Commands from 11 do nothing.
- `SW_SHOWNORMAL` and `SW_RESTORE` do nothing to a visible window of normal size: it does not become active.
- `SW_SHOWNA` raises a top-level window without making it active. A child of a hidden parent is only marked.
- Minimizing with `SW_MINIMIZE` makes the next window active. After `SW_SHOWMINNOACTIVE` the active window stays so.
- A window that was maximized before it was minimized comes back maximized, also with `SW_SHOWNOACTIVATE`.
- `HCBT_MINMAX` comes for a restore only when the window is minimized or maximized.
- `WM_GETMINMAXINFO` comes for minimized windows too. The first `WM_SIZE` of a window created hidden comes when it is shown.

Other calls:

- `SetParent` hides the window, moves it to the same place in the new parent and shows it. A hidden one stays hidden.
- `EnableWindow` returns nonzero for a window that was disabled. `WM_CANCELMODE` comes at every disabling.
- `WM_SETREDRAW` 0 takes `WS_VISIBLE` away and 1 sets it, also when the window was hidden before.
- `lParam` of `WM_NCACTIVATE` is the other window. Its default draws the caption at once, and only that. `FlashWindow` returns the state
  before the call.
- `EndDialog` hides the dialog. A modal one takes the focus first.
- The track of a scroll bar is a pattern of single pixels of `COLOR_BTNFACE` and `COLOR_BTNHIGHLIGHT`.

Wine's `user32:win` crashes on Windows 98 SE. To compare, build it so that one function runs at a time, and run each on
both systems. Still different: the input state, which SE has for each thread and win98rw once
([H20](../plan/win32.md#h-stability-and-compatibility)).

### What is painted when

GUITEST check 272 ([updates.c](../../tests/guitest/updates.c), alone `make build/UPDTEST.EXE`) records the update regions, the
messages with their regions and `rcPaint` while windows with and without `WS_CLIPCHILDREN` and `WS_CLIPSIBLINGS` are
invalidated, scrolled, moved, sized, raised and shown, what each kind of DC is clipped to, and who hears of the mouse
capture. It also prints into a memory DC with a nonzero viewport origin. Its six checksums are from Windows 98 SE. `wnd/update.inc` keeps the regions, `wnd/paint.inc` paints them.

For `WM_PRINT`, DefWindowProc returns one even for no flags. With `PRF_CHECKVISIBLE` on a hidden
window it returns zero. `PRF_CLIENT` sends `WM_PRINTCLIENT`, preceded by `WM_ERASEBKGND` if requested.
With `PRF_CHILDREN` too, visible children receive `WM_PRINT` with flags 0x1e, even if the parent is
hidden. The child's origin is relative to the outer window. The test checks a pixel inside the child
and one just outside, both with and without a visible child. The caller's viewport origin survives.
Drawing owned popups with `PRF_OWNED` is still missing.

In the `user32:msg` painting probe on SE, inverted rectangles leave the update region empty.
Two paths occurred for a bounded desktop invalidation with `RDW_ALLCHILDREN` on SE.
In the isolated combo and painting run the window stayed valid. After the window message
tests, some runs invalidated the entire client and sent nonclient paint, erase and paint.
In those runs the parent also participated in the later frame checks. The test uses
the first rectangle to distinguish the two paths, checks the exact region and messages,
then requires the same path for the region argument and all four frame checks.
An unbounded request with `RDW_ALLCHILDREN` reaches it. A child waits to erase if a parent
without `WS_CLIPCHILDREN` still has to paint over it. Validating the last client pixels
can leave a frame to draw with the next paint. Recalculating an unchanged top-level frame
leaves the child's pending update alone until the erase or paint phase.

The update region:

- A window has one of its own. It can include the frame, and is a real region: two corners are two rectangles.
- `GetUpdateRect` and `GetUpdateRgn` give the part of the client area that the client areas of its parents and the screen
  leave of it. When its rectangles together cover all of that part, the whole window counts as invalid, frame included: none of its
  pixels go along when it moves.
- Invalidating a window also invalidates the children there, frame and background too, unless it has
  `WS_CLIPCHILDREN`. `RDW_ALLCHILDREN` and `RDW_NOCHILDREN` override this.
- `InvalidateRect(NULL)` is the whole screen, and frames and backgrounds are drawn before it returns.
  `ValidateRect` of a window without a rectangle takes all of it.
- `RDW_FRAME` without `RDW_INVALIDATE` does nothing. `GetUpdateRect` returns TRUE with an empty rectangle when
  only the frame is left to draw.

Painting it:

- `WM_PAINT` comes first. `BeginPaint` sends `WM_NCPAINT` and then `WM_ERASEBKGND`, this one only when something of
  the client area is in the region.
- With a null PAINTSTRUCT, BeginPaint still returns a DC on SE. It paints the frame and
  consumes the update. WM_ERASEBKGND appeared in the complete run but was absent from
  several isolated runs. EndPaint succeeds in both cases.
- If the window procedure ignores WM_PAINT after invalidation of both the frame and client,
  DispatchMessage paints the frame and erases the background once. The client keeps getting
  WM_PAINT until it validates the region.
- `wParam` of `WM_NCPAINT` is the region in screen coordinates, not cut to the window, or 1 when the whole window is
  invalid.
- `rcPaint` is the part of the client area that can be drawn on. `fErase` says that `WM_ERASEBKGND` returned 0.
- `UpdateWindow` paints the children too. A child painted before its parent takes its area out of the update region of a
  parent without `WS_CLIPCHILDREN`, but never the parent's frame: the scroll bar beside a child that is wider than the
  client area is still drawn (GUITEST check 107). SE then keeps all of the parent's update region, win98rw only the rest of it.
- `RDW_ERASENOW` draws the frames and backgrounds of the window alone, with those of its children only if it has
  `WS_CLIPCHILDREN` or with `RDW_ALLCHILDREN`.

`SetWindowPos`:

- A window that moves keeps its pixels where they could be seen before and after. One that changes its size, or its frame,
  keeps the client area from the top left corner. With `CS_HREDRAW` nothing is kept when the client area gets another
  width, with `CS_VREDRAW` when it gets another height, also when the window keeps its size: `SetMenu`, a title or a
  scroll bar that comes or goes. A window that grows by the scroll bar it gets keeps its pixels (MOVETEST). What it
  had covered is invalidated in the windows below.
- Frames and backgrounds are drawn before `WM_WINDOWPOSCHANGED`, with `SWP_DEFERERASE` later. A window that is shown gets
  the messages of its activation first.
- A window that becomes active and is already the first visible one hears of no change of place, unless it has an owner or
  owns a window.

DCs:

- `GetDCEx` without `DCX_CACHE`, `DCX_USESTYLE` or `DCX_PARENTCLIP` gives the DC of a window or class with `CS_OWNDC`
  or `CS_CLASSDC`, else NULL. With `DCX_PARENTCLIP` it is one from the cache that reaches over the whole parent.
- A DC follows the window: one held while windows move is clipped to what can be seen now.

The capture:

- `SetCapture` sends `WM_CAPTURECHANGED` to the window that had it, also when that is the same one. After
  `ReleaseCapture` the window under the pointer gets a `WM_MOUSEMOVE`.
- While a menu is open, `SetCapture` and `ReleaseCapture` of its thread return 0 and do nothing. The menu takes the capture
  between `WM_INITMENU` and `WM_INITMENUPOPUP` and gives it back before its windows close. `GetGUIThreadInfo` names the
  menu's owner.
- A window that answers `HTTRANSPARENT` lets the mouse and `WindowFromPoint` through to the next window below of the same
  thread.

Not copied: `SWP_NOCOPYBITS` invalidates the whole window here, on SE only the part that was moved from under another. The region
in `wParam` after a part of a parent was validated is 1 here where SE gives the rectangle of the window. SE chooses the window
of a mouse message when the program reads it, win98rw when the mouse moves.

### The picture under a window

GUITEST check 109 ([saves.c](../../tests/guitest/saves.c), alone `make build/SAVETEST.EXE`) shows a window with
`CS_SAVEBITS` and one without over another window, lets something happen, takes it away and records the paint messages
and pixels below. Dialogs, menus and combo lists have the style. Its checksums are of Windows 98 SE.
`wnd/saves.inc` keeps the pictures.

- When a top-level window of such a class is shown, the screen under it is kept. When it is hidden, destroyed, moved or
  sized, this is put back, and the windows below get no message.
- What changed below meanwhile is painted as usual, and only that. It counts as changed when a window below had an area
  invalidated (even if it was validated again), drew there through any DC, was shown, hidden, moved or sized, or
  scrolled (then all of it). Drawing on the screen's DC counts too.
- To be covered by a third window does no harm, unless that one had no picture and goes first: then the area it leaves
  counts as changed.
- A window that was moved or sized has no picture any more, and is painted anew itself.
- There is no picture for a child window, with `WS_EX_TRANSPARENT`, after `SWP_NOREDRAW`, for a window that was partly
  covered when it was shown, nor for one as large as the screen. `SetClassLong` changes nothing for windows that are up.
- Without the style only the uncovered area is painted.
- `EnableWindow` alone invalidates nothing.

win98rw's own rules: a change of the screen's mode drops all pictures. One of more than 16 KB is only kept when it takes
at most an eighth of the free physical memory, in pages which are free again as soon as the window is gone. With 8 MB
a window of 580×420 at 8 bits a pixel still has one, with 6 MB it is painted as usual.

Not copied: SE takes drawing through a clip region outside the window for a change of all of it, and more than the text
itself for text. It loses a single `SetPixel` below, win98rw paints it again. Without the class style SE paints more
than was uncovered in two cases: below a window with a region, and where a title bar beside it changed.

Speed: `make CPU=486 B=build images build/SAVETIME.EXE`, then `PROBE=SAVETIME scripts/wndgap.sh`
([SAVETIME](../../tools/diskbg/savetime.c)), about 15 s; [the figures](../BENCH.md#windows-that-keep-the-picture-below).

### MDI windows

GUITEST check 273 ([mdi.c](../../tests/guitest/mdi.c), alone `make build/MDITEST.EXE`) makes, activates, maximizes, arranges,
scrolls and destroys the children of an MDI client. After each step it records the messages of frame, client and children and what
is left: places, order, styles, IDs, titles, the menu bar, the window menu and the scroll bars. Its seven checksums are of
Windows 98 SE. The code is `mdi.c`, with the menu bar's part in `menu.c` and the arranging in `arrange.c`.

A new child:

- Without `MDIS_ALLCHILDSTYLES` it always gets a caption, a sizing border, a system menu, both boxes and `WS_VISIBLE`. With it
  the styles stay as given. `WS_POPUP` fails, and a hidden child is neither activated nor put into the window menu.
- One step is `SM_CYSIZE` + `SM_CYFRAME`. The client's height divided by three steps is the number of steps. The default size
  leaves that many free, and the default places repeat after them, counted by the children ever made. `y` has a default only
  when `x` has.
- A visible child restores the maximized active one. The new one is not maximized instead, unless it has `WS_MAXIMIZE`.
- One that is created minimized does not become active when another one is.

The active child:

- Whatever brings a child to the top or gives it the focus activates it, through `WM_CHILDACTIVATE`. The old one gets
  `WM_NCACTIVATE` and `WM_MDIACTIVATE`, then the new one is moved to the top and gets `WM_NCACTIVATE`, the focus and
  `WM_MDIACTIVATE`, the second and third only while the frame is active. A disabled child cannot be active, a hidden one can.
- The next child is the next visible, enabled one below. The one it replaces goes to the bottom. The previous child only comes to
  the top.
- `WM_MDIDESTROY` activates the next one first. The last child is hidden, and the focus goes to the client.
- `SW_MINIMIZE` activates the topmost child then.

A maximized child:

- It is as large as the client area with its frame outside. When another child is activated, that one is maximized instead, or
  the state ends if it has no `WS_MAXIMIZEBOX`.
- It loses `WS_SYSMENU`. The frame's menu bar has its icon with its system menu in front, and three buttons at the right end. They
  are items with `SC_MINIMIZE`, `SC_RESTORE` and `SC_CLOSE`. The frame passes such a `WM_COMMAND` on as `WM_SYSCOMMAND`. A child
  created without `WS_SYSMENU` stays out of the bar.
- The title is "Frame - [child]". A frame without a title stays without one.
- `WM_MDIGETACTIVE` says maximized while some child is.

The window menu:

- A separator and nine lines "&1 title", with IDs from `idFirstChild`, and "More Windows..." for the rest, which opens a list.
  An active child behind the ninth changes places with it.
- Only `WM_MDIREFRESHMENU` makes the list again. Disabled children go to its end and are not shown, hidden ones only with
  `MDIS_ALLCHILDSTYLES`. The IDs of the children follow the list. The ID of a destroyed child is the one after the last shown.

Scroll bars and arranging:

- A client created with `WS_HSCROLL` or `WS_VSCROLL` loses the styles until a child reaches out of the client area. The bars are
  computed later, by a posted message. A step is 8 pixels, a line three steps. The children move when the thumb is let go, and the
  end of scrolling computes the range again. There are none while a child is maximized.
- Cascade and tile restore a maximized child, put the minimized ones in line and move all in one batch. The cascade starts with
  the lowest. The row of the minimized ones stays free, unless the caller of `CascadeWindows` or `TileWindows` gives a rectangle.
- Minimized windows are put in line in the order they lie in: from the bottom row up, each row from the left.
  `WM_MDIICONARRANGE` does it later, by a posted message.

The keys of `TranslateMDISysAccel` are Ctrl+F4, Ctrl+F6 and Ctrl+Tab, the last two with Shift for the previous child, not with Alt.
`ScrollWindow` sends `WM_MOVE` to the children it moves, in every window.

Not copied: `WM_MDISETMENU` returns the old menu bar as documented, on SE its low word and that of the window menu. After
`DestroyWindow` of a child SE leaves a hole in the IDs, and the focus is nowhere if that child had it. In win98rw the IDs close up and
the client gets the focus.

### DrawText

GUITEST check 214 ([texts.c](../../tests/guitest/texts.c)) calls DrawText with fixed and
random texts, boxes and flags. For each call it takes the returned height, the rectangle,
the text (`DT_MODIFYSTRING` changes it) and the drawn text, which it reads back
from the pixels of a bitmap. A checksum for each group of calls has to be the one that
Windows 98 SE gave. Texts of up to 35001 lines, `DrawTextW` and a mapping mode
that counts upwards have fixed expected values.

`make build/DRAWTEST.EXE` builds the check alone and prints every result to port E9.
On SE run it from StartUp and compare the lines that begin with
`DRAWTEST: `. Only the line with the size of the font's cell may differ.
With `-DMORE=5` added to the compiler's flags it makes five times as many random texts.

Speed: `make CPU=486 B=build images build/TEXTTIME.EXE`, then `PROBE=TEXTTIME scripts/wndgap.sh`, about 15 s.
[TEXTTIME](../../tools/diskbg/texttime.c) times 15 operations with labels, ellipses and long texts, in two fonts,
into the screen and into a bitmap. Require `TEXTTIME done` and no `FAIL`. It also runs from StartUp on Windows 98 SE.
Built with `-DPHASE` it marks each operation for [qprof](../BENCH.md#where-the-time-goes-profiling).

The rules of SE that the results show, beyond the documented ones:

- "\r\n" and "\n\r" are one line end, and so is "\r" alone. A line end that closes the text
  begins an empty line, except with `DT_EDITCONTROL`.
- After a word one blank or tab may hang over the right edge, and it is dropped. Further ones
  start the next line. With `DT_RIGHT` the one blank starts the next line too.
- A word wider than the box stays whole without `DT_EDITCONTROL`. `DT_CALCRECT` then
  widens the box to the widest word and breaks the lines again.
- Tab stops count from the left edge of the text. `DrawTextEx` takes their distance
  only from the structure, `DrawText` from bits 8–15 of the flags.
- `DT_WORDBREAK` in a box without width returns 1 and leaves the rectangle. An empty text returns 1.
  With a length of -1 `NULL` is an empty text, and a single line has its height without text too.
- `DT_VCENTER` and `DT_BOTTOM` count with `DT_SINGLELINE` only, and the two together do nothing.
- `DT_HIDEPREFIX` and `DT_PREFIXONLY` do nothing.
- Without `DT_NOCLIP` drawing stops at the first line that starts below the box.
  With `DT_END_ELLIPSIS` the rest of the text goes into the last line that is drawn, and is cut there.

Two results of SE are not copied. Its coordinates have 16 bits, so heights beyond
32767 wrap, and its `DrawTextW` returns 0. [Speed](../BENCH.md#drawtext).

### Property sheets and wizards

APPTEST checks 39 and 61–66 (`sheets` in [apptest.c](../../tests/apptest.c)) write down what the
pages of a wizard and of a sheet are told, and compare it with the order of Windows 98 SE. They also check the
default button, the focus, `PSP_PREMATURE`, Apply, the results, and a next page named by its template's address. `make test-shell` runs them, and with
them the driver pages of CONTROL. `make test-w16` runs pages of 16-bit providers.

`SHEETPRB.EXE` (`tools/sheetprb/sheetprb.c`, built by `make images`) goes through 52 cases and prints
each step to port E9h and `C:\SHEETPRB.LOG`. It ends with `SHEETPRB: done`. `SHEETPRB 20-33` runs only
these cases. On Windows 98 SE run it from StartUp (4 minutes in QEMU without KVM) and compare the logs.
Expected differences: lines that begin with `at`, the texts of buttons in another language, tab widths, and those
[listed with the rules](../cleanroom/propsheet.md#what-differs-on-win98rw). Case 48 waits after each `SHOT`
line for a picture of the screen.

Wine's `comctl32:propsheet` gives 5 failures, Windows 98 SE 9. Three want activation contexts, which
Windows 98 lacks. One presses a button SE does not press either. The last is the order of the
sheet's first messages.

### Dialogs and menus

GUITEST checks 220 (dialogs), 296 (groups of controls, keys typed ahead), 13 (message boxes) and 237 (menus), all in [dialogs.c](../../tests/guitest/dialogs.c),
write down what a program sees: the messages in their order, whether the owner is enabled and the dialog
visible, the focus, return values, item states and `GetMenuBarInfo` while a menu waits. Each text has to be the
one that Windows 98 SE gave. The few exceptions are named at the top of the file.

`make build/DLGTEST.EXE` builds the checks alone and prints every text to port E9.
On SE run it from StartUp and require `DLGTEST: done`. Compare the lines that begin with `DLGTEST: `:
the places and widths of menu items depend on the font.

What the texts show, beyond the documentation:

- A modal dialog's owner gets `WM_CANCELMODE`, loses the focus and is disabled before the dialog is made.
  At `WM_INITDIALOG` the dialog is hidden and has no focus. It is shown when the queue is first empty,
  so a dialog that ends before that is never seen.
- `EndDialog` enables the owner, takes the focus from the control, hides the dialog without
  `WM_SHOWWINDOW` and activates the owner. In `WM_INITDIALOG` it activates nothing.
- A dialog without an owner gives the activation back to the window of its thread that was active before,
  also when another one is above that.
- A message box with `MB_TASKMODAL` and no owner disables every enabled top-level window of its thread, hidden
  ones too, from the top one down. It enables these again, in the same order, before it goes. Windows of other
  threads stay enabled. `MB_APPLMODAL` and `MB_SYSTEMMODAL` without an owner disable nothing. Dungeon Keeper's
  setup asks about DirectX with such a box while its "Welcome" dialog is still there.
- A disabled top-level window hears only `WM_SETCURSOR` with `HTERROR` of the mouse, for its children too. It
  gets no `WM_NCHITTEST`, `WM_MOUSEACTIVATE` or button and is not raised. A click there brings its modal dialog
  to the front when another window is there. On an enabled window every button message has its `WM_SETCURSOR`.
- `WM_QUIT` in the loop ends the dialog with the number of its default button (`IDOK` without one), and the
  quit is posted again. `DestroyWindow` in the loop gives 0. Both leave the owner disabled. `DestroyWindow` in
  `WM_INITDIALOG` gives -1 and enables it.
- `SetFocus` does not move the thick border. `WM_NEXTDLGCTL`, Tab and the first focus after a `TRUE` from
  `WM_INITDIALOG` do. `BM_SETSTYLE` changes only the kind of the button (the low four bits).
- When no control can take Tab, `GetNextDlgTabItem` gives the control it was asked from. Without one it gives the
  first control, even a label or a disabled or hidden one, and the dialog itself if that is empty. It looks into
  windows with `WS_EX_CONTROLPARENT` unless these are disabled or hidden. A top-level window counts as no control, a
  child of another window gives `NULL`. The same control is in `wParam` of `WM_INITDIALOG` and gets the first focus. If it
  is disabled the focus stays where it was. SE hangs or fails in two such cases, which the check leaves out.
- `GetNextDlgGroupItem` treats the controls as a ring. A group goes from a control with `WS_GROUP` to the one before
  the next `WS_GROUP`, over the dialog's end too, so controls in front of the first `WS_GROUP` belong to the last
  group. Hidden and disabled controls are skipped. When no other is left it gives the control it was asked from.
- Enter presses the focused button only if that is drawn as the default one, else the
  button of `DM_GETDEFID`. A letter presses a push button without moving the focus.
- A single-line EDIT sends `EN_UPDATE` and `EN_CHANGE` for the text it is made with, before `WM_INITDIALOG`.
- `EnableMenuItem` adds `MF_GRAYED` and `MF_DISABLED` to each other, and `MF_ENABLED` clears both. A popup's
  number is its handle. A command finds a popup only if no item has the number. Separators count.
- Alt+letter opens a popup with its first item selected. Enter on a greyed item ends the menu with nothing.
- Alt pressed and let go alone selects the bar, or the system menu of a window without one. Left and
  Right go through the system menu too. A letter without an item asks the program (`WM_MENUCHAR`) and ends.
- A popup's default item is in bold, text after a tab starts at one place in its column, and
  `MF_HELP` puts an item of the bar and those after it at the right end.
- The bar is 19 pixels high and `SM_CYMENU` says so.

Not copied: SE sends `WM_SETCURSOR` when the program takes the mouse message, win98rw when the button moves;
`WM_MEASUREITEM` comes with an unset `itemWidth` (0 here); after a bar was destroyed while it is shown, `GetMenuBarInfo` gives the system menu.

### The pointer and mode changes

GUITEST checks 294 and 295 ([pointers.c](../../tests/guitest/pointers.c)) hold what SE does on the Cirrus driver:

- When a program sets its own mode, with DirectDraw's `SetDisplayMode` or `CDS_FULLSCREEN`, the pointer goes to the
  middle of the new screen, also when only the depth changes. When the mode is already set, it stays.
- On the way back to the desktop (`RestoreDisplayMode`, `ChangeDisplaySettings(NULL, 0)`) and for a change without
  `CDS_FULLSCREEN` it stays, or moves to the edge when the screen got smaller.
- Every one of these changes, also the release of the DirectDraw object, makes a `WM_SETCURSOR` and a `WM_MOUSEMOVE` for the
  window under the pointer, although the mouse did not move (DXTEST `t_pointer`). The mode already set and `ShowCursor`
  make none.
- `ClipCursor` moves the pointer into the rectangle at once. `SetCursorPos`, the mouse and `mouse_event` keep it there, also
  where the rectangle reaches past the screen; without one they keep it on the screen. In an empty
  rectangle the right and bottom edges win. A real mode change ends the clip, the same mode again keeps it.

`ClipCursor` returns 1. SE returns another nonzero number.
Not copied: an object that went back to `DDSCL_NORMAL` in a mode it had set, and then asks for exclusive mode again,
makes its window topmost at that first request on SE, here at the second.
Wine's `user32:menu` test has two more places where SE fails less than we do. Both use an item with a bitmap
number as its text buffer or a submenu that is destroyed.

### Wide character calls

GUITEST check 105 ([frames.c](../../tests/guitest/frames.c)) and W32TEST check 152. Windows 98 SE exports
most W calls of KERNEL32 as stubs, but these work there, and programs call them after they saw Windows 98
(Unreal's CORE.DLL stops at once without the first):

- `GetCommandLineW` gives a copy of the command line in 16 bits, at the same address every time.
- `EnumResourceTypesW`, `EnumResourceNamesW` and `EnumResourceLanguagesW` work like the A calls. A type or name
  that is a number is passed as the number, the others as strings; the type and name the caller gave are passed
  on as given. The result is the callback's last one, and `FALSE` with the last error untouched when the module
  has no such type or name.
- `GetProcessVersion` is the subsystem version in the EXE's header.

### Frames and static controls

GUITEST check 104 ([frames.c](../../tests/guitest/frames.c)): what the system itself makes of a window's style
and size on Windows 98 SE.

- `WS_EX_WINDOWEDGE` is the system's. It is there with `WS_EX_DLGMODALFRAME`, and with `WS_DLGFRAME` or
  `WS_THICKFRAME` unless a child or popup window has `WS_EX_STATICEDGE`. Asking for it or taking it away with
  `SetWindowLong` does nothing. `WM_NCCREATE` is told the edge the style asked for.
- `WS_EX_DLGMODALFRAME` does not add `WS_DLGFRAME`: with `WS_BORDER` it makes no title bar.
- A top-level window always has `WS_CLIPSIBLINGS`, also after `SetWindowLong`.
- A static control takes the size of its bitmap or icon plus its own frame, when it is made with one and at each
  `STM_SETIMAGE` or `STM_SETICON`; without a picture its size becomes 0. `SS_CENTERIMAGE` keeps the size,
  `SS_REALSIZEIMAGE` does not.
- `SS_ETCHEDHORZ`, `SS_ETCHEDVERT` and `SS_SUNKEN` are a `WS_EX_STATICEDGE`. An etched line is 2 pixels thick and as
  long as the client area was.
- Every dialog of a program made for Windows 4.0 has `DS_3DLOOK`: `WS_EX_CONTROLPARENT`, and
  `WS_EX_CLIENTEDGE` in place of `WS_BORDER` on its controls.
- `WM_GETDLGCODE` of an owner-draw button is `DLGC_BUTTON` alone, so the default border never changes its kind.
- Dialog units are rounded to the nearest pixel, a half up.
- With one of `WS_MINIMIZEBOX` and `WS_MAXIMIZEBOX` both buttons are in the title bar, the other one greyed.
- The title bar has the class's or the generic icon, with a modal frame only one set by `WM_SETICON`.

Not copied: a title bar is one pixel lower than SE's, a sizing border without `WS_BORDER` or `WS_DLGFRAME` one
pixel wider, and a popup or tool window with one is held to the smallest size of a sizable window.

### The order of messages and events

Wine's `user32:msg` test records the messages, CBT hook calls and WinEvents of some 990 short scenes. To compare
with SE, let it print each record (message, hook code or event number), run its functions one at a time on both systems
and compare the lines. Leave out painting messages: they come when a window is painted, not in a fixed place. In
the original #652 comparison, 133 of 988 records differed before the
fixes and 69 of 989 afterwards (28 distinct differences). This manual
count of sequences is separate from failed Wine assertions. Compare
[the parent process on both guests](../directx/winetest.md#user32msg-on-windows-98-se)
before using the [CI limit](../../tests/wine/winetest.lst).

For an invalid window filter, GetMessageA returns -1 and PeekMessageA returns zero.
Both preserve the last error on SE. The procedure of the desktop class, used for a
test window, changes the title on WM_SETTEXT and returns zero. Its WM_NCCALCSIZE
rectangle matches DefWindowProcA. The wide stub left the comparison rectangle untouched.

After SW_MINIMIZE the window can remain active for its thread while another thread
owns the foreground. The first restore checks GetActiveWindow before SC_RESTORE.
The second explicitly activates the minimized window and checks that it is active.

SC_RESTORE on an active minimized window can go straight from WM_QUERYOPEN to
the frame change. In separate runs SE first sent WM_NCACTIVATE and a position
change without moving or resizing. Both paths check the frame change and the
subsequent focus and activation messages. When restoring an inactive window, SE
sent WM_NCACTIVATE(TRUE) with EVENT_SYSTEM_FOREGROUND and WM_NCACTIVATE(FALSE)
without it. WM_ACTIVATE followed in both cases. During a Z-order change and on entry
to and exit from a modal dialog, the thread sometimes sees WM_QUERYNEWPALETTE
without an EVENT_SYSTEM_FOREGROUND notification.

On SE, setting a window as its own parent from another thread can wake the owner with
QS_SENDMESSAGE set in both halves of GetQueueStatus. After the owner destroys the window,
SetParent returns the desktop handle and leaves error zero. Dispatching the pending work
before destruction stalled a separate SE probe. win98rw rejects the cycle immediately
with ERROR_INVALID_PARAMETER. The test checks the corresponding queue bits, thread exit,
return value and last error together.

In two SE runs the median interval of a zero-period window timer was 54,991 and 54,960
microseconds. The test allows the 54,925 microsecond tick with the same 1 ms tolerance
as the faster clocks. SE delivers a timer procedure through a thunk. Using the callback
address as the message parameter stalled SE before callback entry. The test therefore
dispatches the actual queued messages. All ten exceptions reached an outer handler on SE.
With direct callbacks on win98rw the dispatcher handles the exceptions itself.

With a 64 MiB QEMU guest, the SE sender and receiver agree on empty, 64 byte and 1 MiB
WM_COPYDATA messages. The empty payload has a null pointer. With 64 MiB of data the SE
sender returns zero and the receiver reports an invalid header. The test checks every byte
of the 1 MiB buffer. Both processes must finish.

In the 21 child scenarios for WaitForInputIdle, SE times out in cases 0, 3, 4, 7, 12 and
16 through 19. An empty peek before the parent waits is insufficient. A peek with PM_NOYIELD
does not signal the wait. After success a second wait also succeeds. In an alertable message
wait a queued post takes precedence over the APC, which runs on the next wait.

ScrollWindowEx uses client coordinates to move children. On SE the WM_MOVE test compares
the old screen rectangle with the supplied scroll rectangle directly. With a parent at
(100,100) and its child at (10,10), the first right and bottom bounds that triggered the
message were 115 and 134 on the test desktop. A 130 by 130 scroll moved the child without
that message. With the parent hidden a bounded scroll left the child in place, and a scroll
without a rectangle moved it.

With the arrow key addressed to the radio test dialog, Down moves focus to the first
control without a BM_CLICK. The previous checks stay set. Up reaches the dialog.
The button hook must pass the original MSG pointer to the button procedure. It records
a packed message and key only in the trace.

On SE a visible single-line EDIT asks for colours before creating its caret. A hidden
one creates the caret without asking. On the English installation there is no IME input
context. Trying to compose text and sending WM_IME_CHAR leave the text unchanged.
A timed send between threads of one process expires if the recipient waits on an event
and then sleeps instead of pumping messages.

A button painted into a supplied DC by WM_PRINTCLIENT or WM_PAINT leaves SYSTEM_FONT
selected, even with a different button font. An owner-drawn button reports ODA_FOCUS
when focus changes and ODA_SELECT when pressed or released. Setting the title asks for
colours once after the name change. A group box also asks before removing the old title.

For SB_CTL the messages depend on which procedure handled WM_CREATE.
A custom window that passes WM_CREATE to SCROLLBAR receives
SBM_SETSCROLLINFO and SBM_GETSCROLLINFO with a flat pointer. This also
works with one byte less than the class's usual 20 extra bytes. Passing
only WM_NCCREATE to SCROLLBAR is insufficient. Other local windows see
WM_USER+9 and WM_USER+10 with a temporary 16-bit alias. MapSL on lParam
gives a 28-byte SCROLLINFO. GetScrollRange starts both limits at zero.
Hidden controls receive a zero redraw flag. A range change with
unchanged client size sends no EVENT_OBJECT_REORDER. On a list box where the
new bar shrinks the client area the event comes right after WM_NCCALCSIZE.

PostMessageA rejects WM_DEVICECHANGE even for DBT_DEVNODES_CHANGED on SE. Last error
stays unchanged and there is no posted message. Once EndDialog has marked a dialog
as ended, DM_GETDEFID returns zero even after a successful DM_SETDEFID.
A missing named control class leaves last error unchanged in CreateWindowA.
In a dialog template on SE, DialogBoxParamA and DialogBoxIndirectParamA
return -1 with last error zero. CreateDialogIndirectParamA also leaves zero.

When a dialog selects its edit text during creation, EM_SETSEL ends at -2.
Changing the style of the owner to WS_CHILD makes EndDialog activate its parent.
With a null callback in the sending thread, SendMessageCallbackA queues data 1
and sets QS_SENDMESSAGE. Data 0 and 2 through 5 delivered immediately on SE.

A local CBT hook runs before a global one, even if the global one was installed later.
On SE, SetWindowsHookExA accepts global CBT and journal hooks without a module. It rejects
both low-level hooks. Last error stays unchanged across the installations checked by Wine.
Leaving the global CBT hook installed made subsequent tests receive events from other threads.
The mouse hook can peek at the current input before removal. A hook that consumes a key
or a mouse message causes the corresponding CBT skipped-input notification.

TrackMouseEvent on SE keeps the request on the calling thread. A query from another
thread sees an empty request. Both zero and HOVER_DEFAULT report zero, while a 150 ms
request reports 150. Dispatching WM_SYSTIMER (0xfffa) posts WM_MOUSEHOVER. Requesting
leave for a second window outside the pointer posts its leave immediately and keeps
the original window tracked.

Dispatching `WM_GETTEXT` directly to another thread's window returns zero on SE and leaves
the buffer and last error unchanged. On thread exit the child and grandchild go away without
application destroy callbacks, including the grandchild in a surviving thread. The parent can
lose foreground activation before its paint and erase messages. The test checks that it survives
and that the child is gone. EXITPROB also checks termination with windows and stack overflow.

The four `run_in_temp_desktop` cases use the thread desktop on SE. The calls to create or
switch desktops fail with error 120. In the 40 child-window move and Z order cases, including
those with `WS_EX_COMPOSITED`, the child update region was empty. After a move by (-20, -20)
SE could return false from `EqualRgn` even for two empty regions. The test now checks
`GetRgnBox` for an empty region and still compares nonempty regions exactly. All four cases
passed in isolation on both systems (365 checks each).

What SE does:

- **Buttons** draw at once when their state, check, style or text changes. `WM_CTLCOLORBTN` comes in the call, no
  `WM_PAINT` later. `BM_SETSTATE` tells of the state before the button is drawn, `WM_SETTEXT` of the name after the text is set.
- **Activation.** `HCBT_ACTIVATE`, the old window's `WM_NCACTIVATE` and `WM_ACTIVATE`, `EVENT_SYSTEM_FOREGROUND`,
  `WM_QUERYNEWPALETTE`, `WM_WINDOWPOSCHANGING`, `WM_ACTIVATEAPP`, `WM_NCACTIVATE`, `WM_ACTIVATE`, the focus. The window hears
  `WM_WINDOWPOSCHANGING` also when it is on top already. A topmost window above it, such as the taskbar, is then the
  `hwndInsertAfter`. `SetFocus` in an inactive window gives the focus to the named child directly.
- `SetActiveWindow(NULL)` activates the next window of the thread that can be used. Without one it does nothing.
- **Owners.** `SetWindowPos` of a window with an owner or owned windows asks every window of the group and tells every one
  of its own place, in the new order. One that already stands right does not move.
- **Minimizing** hides the owned windows and takes the focus first. The window then gets its small place, `WM_MOVE`, `WM_SIZE`,
  `EVENT_SYSTEM_MINIMIZESTART`, and only then the next one is activated. A child tells its topmost sibling
  `WM_CHILDACTIVATE`. Restoring ends with the focus given to the window again and a second `WM_ACTIVATE`.
- **Hiding** the active window can make a window it owns the next active one.
- **Scroll bars.** `SetScrollInfo` of a control emits `EVENT_OBJECT_VALUECHANGE` also when nothing changes.
- **Dialogs.** A modeless one is painted before `CreateDialog` returns. The default button loses its thick border when the dialog
  gets `WM_ACTIVATE` inactive or is hidden, and has it again after the activation. `EndDialog` posts `WM_NULL`.
  `EVENT_SYSTEM_DIALOGSTART` comes only when a message waits at the start of the loop.
- **Keys.** F10 is `WM_SYSKEYDOWN`, and the menu opens when it is let go. With Ctrl held, Alt+key is
  `WM_KEYDOWN`. Without a focus all keys are system keys, for the active window. Commands that a key makes come before
  keys that wait.
- **Menus.** The window of a `TrackPopupMenu` is made before `WM_ENTERMENULOOP`, the first popup of a bar without a CBT
  call. A popup is not shown while keys wait. `EndMenu` ends an idle menu at once. `WM_MENUCOMMAND`
  replaces `WM_COMMAND` with `MNS_NOTIFYBYPOS`. SE puts the command ID in the low word and the position in the high word.
  A popup cancelled from WM_ENTERMENULOOP closes before it gets capture. EndMenu returns
  FALSE and TrackPopupMenu still sends WM_INITMENUPOPUP before its final exit and FALSE result.
  A new window without WS_SYSMENU has no system menu. Removing the style leaves an existing
  menu alive. CS_NOCLOSE removes the separator and the Close item.
- **EDIT.** `EN_UPDATE`, the caret, `EN_CHANGE`, then `EVENT_OBJECT_VALUECHANGE`. A click takes the capture and moves the caret
  before the focus arrives. The scroll bars hear of a new selection only when the text scrolls.

Still different, with the reason:

- **The input state** ([H20](../plan/win32.md#h-stability-and-compatibility), deferred), 18 of the 28. When the test's thread is in the
  background, SE activates its windows without `EVENT_SYSTEM_FOREGROUND`, or marks them active
  without a message. Here the active window is the foreground window, so the event comes, and hiding or destroying
  it activates another one.
- **What else is on the screen**, five. Whether `WM_WINDOWPOSCHANGING` comes a second time, and `WM_WINDOWPOSCHANGED` after it, depends on
  Explorer's windows above the test's. Our desktop and taskbar stand in another order.
- `LB_SETCOUNT` had different scrollbar updates in this recording. The [list box test](#list-boxes-and-combo-boxes) now checks the order on SE.
- `SetScrollRange` of a window without that bar: one more `EVENT_OBJECT_REORDER` here.
- `SW_MINIMIZE` of a child in a hidden parent: one record has `WM_CHILDACTIVATE` to itself, others of the same call do not.
- `EndMenu` in `WM_INITMENUPOPUP`: SE says `WM_INITMENUPOPUP` and `WM_EXITMENULOOP` a second time.
- `CreateDialogParam` with a procedure that calls `DefWindowProcW`: SE has only a stub, so the dialog is not made. It works here.
- Painting on purpose: an EDIT draws in `WM_PAINT`, not at every key. Lines typed quickly are drawn once.

Creating, painting and closing a window takes 3.62 ms on the 486 profile, 3.90 ms before (SE 5.90 ms): it hears more messages, and
the title buttons are drawn with five fills, not nine. 100 changes of a button's text take 34 ms, not 6, because the buttons
are drawn in the call and not later. SE takes 29 ms.

### Title buttons and help

GUITEST checks 2140-2146 ([titles.c](../../tests/guitest/titles.c)), measured on Windows 98 SE.

- `WS_EX_CONTEXTHELP` puts "?" in the place of the maximize button. It needs `WS_SYSMENU` and is not there with
  `WS_MINIMIZEBOX`, `WS_MAXIMIZEBOX` or `WS_EX_TOOLWINDOW`. A dialog with `DS_CONTEXTHELP` gets the style.
- A hit on a button is `HTCLOSE`, `HTMAXBUTTON`, `HTMINBUTTON` or `HTHELP` over the full height of the bar and
  `SM_CXSIZE` across. Beside the bar it is `HTBORDER`.
- A press on a title button draws it sunken and takes the capture. The command comes when the button is let go over it, after
  `WM_CAPTURECHANGED`. The second press of a double click does nothing.
- `SC_CONTEXTHELP` starts the help mode: the help pointer over the program's own windows, `WM_MOUSEMOVE` with screen
  coordinates, Esc ends it and other keys go through. A click on a control ends it with `WM_HELP` to the control, with
  the control's number and its help number. A disabled control's `WM_HELP` goes to its parent. A click on a static control, a
  group box, the client area or outside the window is a usual click.
- F1 is `WM_KEYDOWN`, then message 4Dh, from which `DefWindowProc` makes `WM_HELP`. That comes also when
  the program does not translate the key. In a menu `WM_HELP` names the selected item (`HELPINFO_MENUITEM`).
- `DefWindowProc` passes `WM_HELP` to the parent or the owner.
- A visible window that is shown, hidden, moved or sized makes a `WM_MOUSEMOVE` at the pointer, so the window now under it
  sets its shape. A menu that opens under a still pointer selects nothing.
- The line below a menu bar is black (`COLOR_WINDOWFRAME`) in a window with neither `WS_EX_WINDOWEDGE` nor
  `WS_EX_CLIENTEDGE`, else it has the colour of the bar.

Not copied: `WM_PARENTNOTIFY` and `WM_MOUSEACTIVATE` for a click in a child of the active window; 3DLIGHT of
the inner edge has another grey in 16 colours and more (E0E0E0 on SE, C0C0C0 here).

### Transparent windows and refused backgrounds

GUITEST checks 266-271 ([layers.c](../../tests/guitest/layers.c)). The same source passes on Windows 98 SE.

- A window with `WS_EX_TRANSPARENT` does not cut a hole into its siblings or a `WS_CLIPCHILDREN` parent. When
  several windows of a thread wait for `WM_PAINT`, it gets its own after its siblings.
- After a refused `WM_ERASEBKGND` (result 0) `fErase` is TRUE in every later paint, also in one that asked for no
  erasing, until a `WM_ERASEBKGND` is answered with another value. `RDW_ERASENOW` sends the message at once.
- `GetObject` gives a DIB section's `biClrUsed` as the number of colours it has (0 above 8 bits a pixel), and
  masks only with `BI_BITFIELDS`.
- `GrayString` draws the text or the callback's picture into a monochrome bitmap, takes away every second pixel and
  paints the rest with the brush. The DC's text colour plays no part.
- An EDIT control keeps the background mode its parent set in `WM_CTLCOLOR`: with `TRANSPARENT` no box of the
  background colour lies behind the text. Selected text is always opaque.
- A window with the capture gets no `WM_SETCURSOR`.

### Pages of a mapped view

W32TEST check 154, measured on Windows 98 SE: `VirtualFree` with `MEM_DECOMMIT` or `MEM_RELEASE` on a page of a
mapped view returns FALSE and the page keeps its data. `VirtualAlloc` there fails with
`ERROR_NOT_ENOUGH_MEMORY` (8). Not copied: a view mapped for reading can be written to.

### List boxes and combo boxes

GUITEST ([lists.c](../../tests/guitest/lists.c), checks 11, 14, 16, 18, 21–25, 58–60, 69 and 94) writes down
what a program sees of a LISTBOX and a COMBOBOX: notifications in their order, return values, the selected item,
the anchor, the caret and the top item after every key and click, `WM_MEASUREITEM`, `WM_DRAWITEM`, `WM_COMPAREITEM` and
`WM_DELETEITEM`, scroll bars, places of the windows and what is drawn. Each of the 97 texts has to be the one in
[lists-se.h](../../tests/guitest/lists-se.h), which Windows 98 SE gave. The texts hold places and
counts of rows, so they are only compared where the fonts are as high as SE's (System 16, MS Sans Serif 13): not on the
system disk. There the menu widths of check 237 and the tree view's part of check 265 are left out too.

`make build/LISTTEST.EXE` builds the checks alone and prints every text to port E9. On SE run it from
StartUp and require `LISTTEST: done`. After a change of the texts make `lists-se.h` again from SE's lines.

What the texts show, beyond the documentation:

- Before mouse capture, the parent receives `WM_LBTRACKPOINT` with the item index and the click coordinates,
  with or without `LBS_NOTIFY`. Resetting a populated list returns one. Resetting it again returns zero.
- A new selection is on the screen before `LBN_SELCHANGE`: items are drawn while the key or the click is handled,
  not at the next `WM_PAINT`.
- `LBS_NOSEL` behaves as a single selection. A double click never selects. `LB_SETSEL` with `FALSE` moves neither
  the caret nor the anchor.
- `LB_SELITEMRANGEEX` selects only when the first item is below the last one. The same item twice is taken out of the
  selection, like a range given backwards. A negative number is an error and changes nothing. SE looks at the low 16
  bits of the numbers only, we at all of them.
- `LB_SETITEMHEIGHT` takes 1 to 255, `CB_SETITEMHEIGHT` for the field 0 to 255. `WM_SETFONT` leaves the rows of an owner-drawn list alone.
- `CB_SETCURSEL` while the list is dropped counts as the user's: closing it reports the selection. A list that drops
  scrolls to the selected item before it gets its size.
- A combo box always has `CBS_HASSTRINGS` unless it is owner-drawn. Its list has the class `ComboLBox`, and its
  owner is the combo box.
- `UpdateWindow` paints the child windows too.
- `DlgDirSelectEx` and `DlgDirSelectComboBoxEx` add a point to a name that has none (GUITEST 274).
- A mouse move that `PeekMessage` finds and leaves (`PM_NOREMOVE`) stays
  new for `GetQueueStatus` and `MsgWaitForMultipleObjects`; a key, a
  button and a posted message do not. Input outside the filter of the
  call stays new as well (GUITEST 275).
- Sorted lists use `CompareString`: [letters, then accents, then case](../NLS.md), hyphens and apostrophes last.

The ANSI creation check passes the four bytes ff 00 61 60 to the window and observes them in
both creation callbacks. Neither `RegisterClassW` nor `CreateWindowExW` is implemented on SE.
Creating the missing class by name with the ANSI entry point leaves last error unchanged.
To change a procedure from a `WH_CALLWNDPROC` hook the test uses a registered ANSI class.
SE dispatched `WM_USER` on Static without invoking this hook. On the registered class the
replacement procedure handled the same message.

On destruction of an HWND with one to four posted `WM_QUIT` messages, SE converts the first
to a thread quit with a null handle and zero lParam. The later posts keep the original handle
and both parameters, and are read first. A pending quit ends a modal loop without reporting
a dialog start. Replacing or clearing a window region sends one position change and one
location event, including when redraw is off.

For `WM_NOTIFY`, the synchronous ANSI send reaches the window. The eight combinations of
`SendNotifyMessage`, `SendMessageCallback`, `PostMessage` and `PostThreadMessage` with A and W
all return false on SE, with no message delivered. Each A call leaves last error unchanged,
each W call sets 120. The test sets last error before each call.

On SE, setting a thread timer again with its returned ID replaces it. A `WM_TIMER` seen with
`PM_NOREMOVE` stays ahead of later posts and survives `KillTimer` once. SE measured 54.99 ms
for the minimum interval in this run. The test also accepts the faster 10 and 15.6 ms ticks.
Consecutive mouse moves to the same window can coalesce between peeks. Recapturing the same
window sends capture end and start events before `WM_CAPTURECHANGED`. A wait on an event
leaves the other thread's asynchronous notification for the queue read.

In Wine's `user32:msg`, setting the count of an empty fixed-height list with `LBS_NODATA` to 100
reports items 1 through 100. The vertical bar appears. Three value changes follow `WM_SIZE` and a
fourth follows the location change. The paint DC covers the parent client area while `rcPaint` covers
the list client area. A `WM_USER+1` marker used to add item 101 on SE. The test now sends `WM_APP+1`
and verifies the count. All message checks for this list box group passed in isolation on both systems.

In a superclass of ComboBox, `GetComboBoxInfo` still returns the edit and list handles. SE selects
the text to the end with `EM_SETSEL(0, -1)`. When the edit loses focus to a button it sends
`CB_GETTOPINDEX` and `WM_USER+36` to the combo. The combo gets `WM_LBUTTONUP` with a position of
(-1, -1), reports the cancellation, clears the selection and reports the lost focus. The colour
requests between those last two notifications occur only with selected text in this test.
Selecting item 4 of 16 scrolls it to the top. Selecting item 13 stops at the last page.
After selecting item 1, indices 42 and -2 leave it selected, and -1 clears the selection.
The isolated `user32:msg` combo group passed on both systems, including the hidden owner-drawn case.

Wine's `user32:listbox` has 82 failures (before 436, SE 120) and `user32:combo` 35 (125, SE 57). Most of
what is left are messages with Unicode strings, which SE fails as well. `LB_SETCOUNT` is not
copied exactly: SE refuses it once items have data, we allow it.

Time to fill a list, 486 build, QEMU `-icount shift=5`, ms:

| 2000 items | Before | Now | SE |
|---|---:|---:|---:|
| Visible list | 2771 | 182 | 729 |
| Redraw off | 2758 | 96 | 149 |
| Hidden | 749 | 124 | 172 |
| Sorted, visible | 3386 | 888 | 1014 |
| Sorted, redraw off | 3386 | 801 | 514 |
| Several columns | 731 | 127 | 675 |
| Combo box | 763 | 142 | 184 |
| Combo box, sorted | 1391 | 847 | 550 |
| 300 deletes at the top | 368 | 77 | 693 |
| 200 lines scrolled | 207 | 194 | 170 |
| 50 pages down | 91 | 192 | 136 |

`SetScrollInfo` draws only what has changed of a window's bar, or nothing. A page down
costs more than before because it is on the screen when the key returns, as on SE.

### Common controls

APPTEST check 67: a toolbar with `TBSTYLE_TRANSPARENT` (`TBSTYLE_FLAT` sets it too) asks its parent with `WM_ERASEBKGND` to
draw the ground. If the parent answers 0, the bar fills itself with `COLOR_3DFACE`, whatever the parent drew.
On SE the line above the buttons is a strip of 2 pixels outside the client area, on win98rw it is inside.

GUITEST check 265 ([commctl.c](../../tests/guitest/commctl.c)) writes down what COMCTL32's image lists and
tree view do: return values, the notifications in their order with their structures, the places of an item's
parts, the pixels that are drawn and the streams of `ImageList_Write`. A checksum for each of the 14 groups has
to be the one that Windows 98 SE gave. Two groups depend on the depth of the desktop: *lists stored* has
a checksum for 8, 16 and 24 bits a pixel, *tree drawn* is not compared at 16.

`make build/CCTEST.EXE` builds the checks alone and prints every record to port E9. `CCTEST 16` first
sets the desktop to 16 bits a pixel. On SE run it from StartUp, require `CCTEST: done` and compare the lines that begin with
`CCTEST: `. The font is Courier New, whose cell is 8×16 on both systems.

What the records show for the tree view, beyond the documentation:

- A selection that opens parents always sends `TVN_ITEMEXPANDING` and `TVN_ITEMEXPANDED` for them, and so do the mouse
  and the keyboard. `TVM_EXPAND` sends them only the first time (`TVIS_EXPANDEDONCE`).
- `TVM_GETITEM` always fills in `lParam` and `state`, whatever the mask. `cChildren` reads as 0 or 1.
- The left button starts a drag only from the label or the image. The right one highlights its item while it is down.
- `TVS_SINGLEEXPAND` works for the mouse, not for a selection by the keyboard.
- `TVM_SORTCHILDREN` sorts one level, also when it is asked to go deeper.
- `TVM_ENDEDITLABELNOW` always returns 1. The edit box is 14 pixels wider than the text, at least 32, and 4 higher than the font.
- A typed word looks for an item only if one is selected, and ends after four times the double-click
  time. The same letter again goes on to the next item that begins with it.
- A row is as high as the font and 3 pixels, or the image and 1, made even. The smallest indent is the font's height and 2.
- Check boxes have the size of the item images and stand at the bottom of the row.
- With `TVS_FULLROWSELECT` the highlight begins under the image, and there is no focus rectangle.
- The window that `TVM_SETTOOLTIPS` was given is destroyed with the tree.

For image lists:

- Pictures lie four to a row, and the bitmap has room for the grow step.
- Overlays need a list with a mask.

Not copied: on a desktop with more than 8 bits a pixel SE drags a picture of 16 bits a pixel and leaves some of its
pixels on the screen, and it lets the white of a picture without a mask through in an icon. The 37 failures of Wine's `comctl32:imagelist` that are left come
from the high byte of 32-bit pixels, which GDI32's `BitBlt` clears, and from functions of version 6.

#### List view

GUITEST check 266 ([listview.c](../../tests/guitest/listview.c)) does the same for the list view, in thirteen groups: styles and
settings, the places of items in all four views, the scroll bars with nine kinds of border, columns, hit tests, items and their states, mouse and keyboard, label editing, virtual
lists, and drawing. All its records are the same on SE. Like the tree groups, they are not compared on the system disk, whose window font is higher. `make build/LVTEST.EXE` builds it alone; it is used like
CCTEST. The letters of the two systems' Courier New differ, so where pixels are compared the labels are
no-break spaces.

Two groups scroll lists of 40 items in 17 steps, in the open and with a window over them. After each step the
pixels have to be those of a full painting. SE scrolls the same way but leaves some old pixels where a state image
stands out above a small icon, which we do too, and beside the state images of a report, which we do not: the sum of the second of them is ours.
In the last group the parent adds pictures to the image list while the items are painted, and the picture has to stay the same, as on SE.

What the records show, beyond the documentation:

- An item of an icon view gets its position when one is first needed: the first free slot. A label covers more slots only
  once it was measured, one with `LVS_NOLABELWRAP` always. Changing between the icon views keeps the slots.
- The room for the items, and so the page of the scroll bars, does not come from the client area. It is the window's size, less two pixels a side
  if there is `WS_EX_CLIENTEDGE`, `WS_EX_STATICEDGE` or `WS_EX_WINDOWEDGE`, which a caption or a thick frame brings along. With `WS_BORDER` alone the page is 2
  larger than the client area, with a static edge 2 smaller. The range of an icon view is at least the client area.
- Scrolling an icon view by its bars keeps the range; `LVM_SCROLL` and `LVM_ENSUREVISIBLE` drop what is empty before the first item.
- A label of the icon view shows two lines, the second with "..."; the lines that are not shown still count for the
  scroll range.
- The first extended style leaves two empty rows of pixels under a report's header for good. `LVS_EX_GRIDLINES` draws in them.
- A row is as high as the font or the tallest of the small and the state image, and 1. Images stand at its top.
  A state image ends where the item's image does; in a report it is cut to the image's height.
- `LVN_ITEMCHANGING` comes for every state change, also for one that changes nothing; `LVN_ITEMCHANGED` only after a change.
  The focus leaves the old item before the new one has it.
- A press on an item of a selection keeps the others until the button is up. A double click never selects.
- `LVM_INSERTITEM` with a negative index gives -1, but in a sorted list index 0. A sorted list refuses `LPSTR_TEXTCALLBACK`.
- A virtual report asks for `LVIF_INDENT` to say where an item is. `LVN_ODFINDITEM` names the item to begin with, not the one before it.
- Check boxes are flat, 13 pixels, in `COLOR_GRAYTEXT`, and their image list goes with the list view, whatever the styles say.
- Icons are painted from the last to the first, each label with the background colour.
- `DrawEdge` with `BF_SOFT`, which the header uses, has the two light and the two dark colours the other way round. An
  edge that is raised and sunken at once is not drawn.

Not copied: `LVM_SCROLL` past the last column of a list, and that an edge changed with `SetWindowLong` counts only after the next change of size. The 11 failures of Wine's `comctl32:listview`
are the header's notifications around `HDN_ITEMCHANGING`, `WM_NCPAINT` for a window without a border, which USER32 does not send
before `WM_ERASEBKGND`, and manifests and Unicode windows, which SE does not have either.

#### SysAnimate32

GUITEST checks 209 and 210. With `ACS_TRANSPARENT` SE does this:

- The style is read when the clip is opened, not when a frame is drawn.
- It counts only for 8-bit clips whose header says how many colours there are (`biClrUsed`). Half-Life's logo does
  not say, and is drawn opaque.
- All colours equal to that of frame 0's top left pixel become the background colour which the parent has set in
  the DC of `WM_CTLCOLORSTATIC` (`SetBkColor`). The brush it returns fills only what the frame does not cover.

#### SysPager

[Pager checks](../../tests/guitest/pager.c) run inside GUITEST and
separately as PAGETEST. On 29 December 2026, in QEMU on a Pentium III
with 64 MiB, Windows 98 SE and the 486 build both gave `FCB4253A` for
sizes and `03A994EC` for scrolling. SE used Cirrus and win98rw used
standard VGA. These are geometry and message records, independent of
the colour depth.

* A 100 by 60 horizontal pager with 220 pixels of content starts with
  one 12-pixel button and 88 pixels of client width. In the middle both
  buttons show and the width is 76. At position 132 only the left one
  shows. The vertical case ends at 172. Switching to a hidden child
  preserves its visibility. After the parent reduces the extent to 41,
  a posted recalculation removes both buttons.
* The test places the cursor over the trailing button and sends the
  mouse messages and timer tick explicitly. The parent changes the
  proposed page step to seven pixels in PGN_SCROLL. A press followed by
  a tick reaches 14. With PGS_AUTOSCROLL the tick alone moves to seven.
* A child sends LVN_ENDLABELEDITW through SendMessageA. SE changes the
  code to LVN_ENDLABELEDITA for the ANSI parent and writes its reply
  back into the original wide buffer. The test checks both directions,
  the pointer, capacity, control ID and return value.

* SE relays tree selection text for both items. Expansion and drag
  use the new item and deletion uses the old one. The text masks
  select which fields to translate. The same test checks the list
  search string, header text and filter, and ComboBoxEx edit and drag
  data. The combo notifications use separate ANSI structures.
* Tooltip requests use a separate ANSI structure with the input from
  `szText`. The original notification keeps its wide code. Check a
  short reply, a resource ID and 90 characters returned through a
  pointer. A date format can similarly return its inline buffer or an
  external string. The pager keeps an allocated wide reply until the
  next external reply or destruction.
* For LVN_GETDISPINFOW, TBN_GETINFOTIPW and TVN_GETINFOTIPW, the
  ANSI parent sees the original buffer. A seven-character reply in
  a four-character field fills all four positions on SE. PAGETEST
  verifies both the last character and the untouched words beyond it.

On 29 December the extended PAGETEST ran on the same SE and win98rw
profiles. Both checksums above stayed the same. The text checks fail
directly and do not contribute to the sums.

The child switch and position records gave `9966159A` on both systems.
Selecting a hidden sibling brings it to the top without showing it.
Switching back raises the visible child and sends WM_WINDOWPOSCHANGED
even when its size and coordinates stay the same.

On the horizontal pager, set position 20 twice, then 221 twice (content
width 220). PGM_GETPOS reports 20, 0, 20, 0 while the child stays at
x = −20. Setting 30 twice gives 30, 20 with the child at x = −30.
Only the moves trigger PGN_CALCSIZE. The vertical pager keeps reporting
the displayed position for the same requests. Drag and drop remains open.
See the [Wine run](../directx/winetest.md#the-system-dlls).

#### WinEvents of the controls

GUITEST check 280 ([ccevents.c](../../tests/guitest/ccevents.c)) records which WinEvents a control sends for its
items, and where they come among its notifications: 652 records in 14 groups, all the same on Windows 98 SE.
`make build/CCEVENT.EXE` builds it alone; it is used like CCTEST. The events have the object `OBJID_CLIENT` and as the
child the number of the item from 1, for the tree view the item's handle. Child 0 is the control or no item.
The controls call `NotifyWinEvent`, which returns at once while no hook is set.

What SE sends:

| Control | Event | When |
| --- | --- | --- |
| all with items | `CREATE` | after an item is inserted. A tool bar says 1 wherever the button went, and `REORDER` for more than one from `TB_ADDBUTTONS` |
| | `DESTROY` | before an item goes, and before the notification about it |
| Header | `REORDER` | `HDM_SETORDERARRAY`, an item set with `HDI_ORDER`, both also when nothing moves, and a dragged item |
| List view | `FOCUS` | the item with the focus changes, only while the control has the focus: the item, or 0 for the one that lost it; and `WM_SETFOCUS`, before `NM_SETFOCUS` |
| | `SELECTION`, `SELECTIONADD`, `SELECTIONREMOVE` | after `LVN_ITEMCHANGED`; `SELECTION` if the item is the only one selected |
| | `STATECHANGE`, `NAMECHANGE` | the state image changes; the text is set, also to the same, not for a subitem |
| | `REORDER` | every sort; `LVM_ARRANGE` in an icon view |
| | `REORDER`, `DESTROY`, `CREATE` with 0 | `LVM_DELETEALLITEMS`, also of an empty list; no `DESTROY` for each item |
| Tree view | `FOCUS`, `SELECTION` | after `TVN_SELCHANGED`, with or without the focus; `FOCUS` also for `WM_SETFOCUS` with an item selected |
| | `STATECHANGE` | an item was expanded or collapsed, or has another state image |
| | `NAMECHANGE`, `REORDER` | the text is set with `TVM_SETITEM`, not after a label was edited; every sort |
| Tab | `SELECTION`, then `FOCUS` if the control has the focus | another tab is selected, after `TCN_SELCHANGE` |
| | `FOCUS` | a button gets the focus, after `TCN_FOCUSCHANGE`; `WM_SETFOCUS` |
| Track bar | `VALUECHANGE` | `TBM_SETPOS` with redraw that moves the thumb; the user moves it, before the scroll message |
| Up-down | `VALUECHANGE` | every `UDM_SETPOS`; a step, after the scroll message |
| | `STATECHANGE` with 1 (up) or 2 (down) | an arrow goes down, before `UDN_DELTAPOS`, and comes up; keys of the buddy, too |
| Progress bar, hot key | `VALUECHANGE` | the position or the key changes |
| Tool bar | `STATECHANGE` | the state of a button changes, not for the button that a group turns off; a button drops down, before and after `TBN_DROPDOWN` |
| | `FOCUS` | another button is hot, only while the bar has the focus: the button, or 0 for none |
| Status bar | `NAMECHANGE` | every text that is set, with 1 for the simple text |

A list view with `LVS_OWNERDATA` sends nothing about selections and nothing for `LVM_SETITEMCOUNT`. The month calendar, the
date picker and the tooltips send nothing. `TVM_DELETEITEM` tells of a parent before its children.

The same records changed some notifications: a tab control selects a tab when the mouse button goes down but a button when it comes up
over it, the arrow keys, Home and End select tabs but only move the focus among buttons, and a refused selection keeps the focus where it was;
a track bar sends `TB_THUMBTRACK` as the thumb is taken; a tool bar sends `NM_LDOWN`, `NM_CLICK`,
`TBN_DRAGOUT` and `TBN_DELETINGBUTTON`, a status bar `SBN_SIMPLEMODECHANGE`; an up-down control ignores keys that are sent to itself.

Not copied, and left out of the records:

- a header without `HDS_FULLDRAG` on SE sets the width of a dragged divider only at the end;
- `LVN_INCREMENTALSEARCH` before a letter's search, `TTN_SHOW` for a new text or place of a tooltip, and the moment at
  which a typed digit changes the date;
- `TVM_DELETEITEM` of all items with one selected: SE selects the next one each time.

#### The keyboard in a tool bar

GUITEST check 281 ([toolkeys.c](../../tests/guitest/toolkeys.c)) sends a tool bar keys, letters and the focus in every style, from every
button, with disabled, hidden, check and drop-down buttons and separators, and with a parent that refuses or
chooses. It records the notifications, commands, WinEvents and the hot button: 2582 records in 11 groups, all the same on Windows 98 SE.
`make build/TOOLKEYS.EXE` builds it alone; it is used like CCTEST.

What SE does ([toolbar.c](../../w32/comctl32/toolbar.c) follows it):

- **Focus.** Only a bar with `TBSTYLE_FLAT` has a hot button. When the bar gets the focus and none is hot, the first one that can be
  pressed becomes hot; when it loses the focus, none is. `WM_GETDLGCODE` answers `DLGC_WANTARROWS` and `DLGC_WANTCHARS`,
  so in a dialog the arrows stay in the bar and Tab leaves it.
- **Arrows.** After `NM_KEYDOWN`, which the parent can refuse, Left and Up go to the button before, Right and Down to the one after,
  in rows and in a vertical bar too. Separators, hidden and disabled buttons are passed over. At an end the bar sends
  `TBN_WRAPHOTITEM` and goes on at the other one, unless the parent answers TRUE. It is sent in other styles too, where nothing gets hot.
- **Up and Down on a hot drop-down button** send `TBN_DROPDOWN`; if the button is disabled they do nothing.
- **Enter and Space** send the hot button's `WM_COMMAND` and no more: a check button does not change.
- **Letters.** The letter of a button is the one after `&` in its text, or else the first one. `&` takes no room and the letter is underlined.
  The search starts after the hot button and goes on from the start. The parent hears `TBN_MAPACCELERATOR`, `TBN_WRAPACCELERATOR`,
  `TBN_DUPACCELERATOR` and `NM_CHAR` and can choose another button or stop. The button found becomes hot (`HICF_ACCELERATOR`, with
  `HICF_DUPACCEL` if several have the letter) and is not pressed, but a drop-down button drops down, in every style.
  `TB_MAPACCELERATOR` searches the same way.
- **The mouse.** With `TB_SETANCHORHIGHLIGHT` the hot button stays when the mouse leaves. A drop-down button drops down when the mouse button
  goes down on it, with `TBSTYLE_EX_DRAWDDARROWS` only on its arrow. If the parent then answers anything but `TBDDRET_DEFAULT`, the
  button is pressed as well and sends its command when the mouse button comes up.

Not copied: after a key dropped a button down and the parent answered `TBDDRET_NODEFAULT`, the next key drops it down again on SE;
the button text `&&one` hangs SE's search for a letter. Seen on the way and left as it was: SE leaves no room for an image in a
`TBSTYLE_LIST` button without one (-2), and `TB_GETROWS` counts the rows of a narrow bar differently.

#### The tab control

GUITEST check 282 ([tabsizes.c](../../tests/guitest/tabsizes.c)) asks a tab control for the rectangles of its tabs, its rows, the display area,
the arrows and `TCM_HITTEST`, in 31 styles and after every message that changes them: 3012 records in 15 groups, all
the same on Windows 98 SE. [The rules](../cleanroom/tabs.md) and [what differs](../cleanroom/tabs.md#what-differs-on-win98rw) are described with
the control. `make build/TABSIZES.EXE` builds it alone; it is used like CCTEST. Its two fonts are 16 pixels high on both systems.

Wine's `comctl32:tab` had 1927 failures, for three reasons:

| Failures | Reason | Now |
|---|---|---|
| 890 | the test itself: `GetTextMetricsW` fails on Windows 98 and here, and the test compared with what was on the stack. SE had 1460 failures from it | [the test asks `GetTextMetricsA`](../directx/winetest.md#parts-left-out); SE has none |
| 1035 | ours: the width of a tab with a picture, and a new padding that counted at once | none |
| 2 | ours: the focus of buttons | none |

60 are left and expected. For tabs without text the test takes the least width of 54 for smaller than the picture and its padding when the font's
average letter is 8 pixels wide. "System" and "Courier New" are that wide here and narrower on SE. With a font of
that width SE answers 54 too (the group "sizes" of the check).

#### Frame controls

GUITEST check 283 ([framectl.c](../../tests/guitest/framectl.c)) draws every kind of `DrawFrameControl` in 16 states and at many sizes into a
bitmap and compares every pixel with Windows 98 SE: 2837 records in 9 groups, all the same there.
[The rules](../cleanroom/frame-controls.md) and [what differs](../cleanroom/frame-controls.md#what-differs-on-win98rw) are described
with the function. `make build/FRAMECTL.EXE` builds it alone; it is used like CCTEST.

Before, the size grip and the signs of `DFC_CAPTION`, `DFC_MENU` and `DFC_POPUPMENU` were missing, and radio buttons, flat, mono, hot
and checked buttons were wrong. Title buttons had shapes of their own at sizes other than the usual one. Now title bars have the
same buttons as on SE at captions of 13 to 30 pixels.

In tenths of a microsecond for one call, in QEMU without KVM (compare within a row only):

| Call | Before | Now | SE |
|---|---|---|---|
| close button, 16 pixels | 246, without a sign | 362 | 619 |
| scroll button, up | 289 | 277 | 626 |
| size grip, 16 pixels | 242, without the lines | 153 | 343 |
| check box, checked | 358 | 266 | 655 |
| radio button | 240, a square | 518 | 670 |
| radio button, 24 pixels | 240, a square | 1278 | 662 |
| push button, 24 pixels | 257 | 244 | 535 |

#### Scroll bars

GUITEST check 284 ([scrollbar.c](../../tests/guitest/scrollbar.c)) makes SCROLLBAR controls and windows with bars of many thicknesses, lengths,
ranges and pages. It compares what `GetScrollBarInfo` says, the pixels along the bar and what a press at each place sends with
Windows 98 SE. It also drags the thumb: past the four borders where it goes back, while the program sets the position, the range or
the page, cancels, lets the mouse go or destroys the window, and in list boxes, EDIT, a list view, a tree view and a combo box's list.
And it holds the arrows and the track while the mouse leaves the part and comes back, over each border, with other buttons, and with the thumb in between.
Last it reads every pixel of 466 bars in eight sets of colours: arrows, thumb and track at rest, disabled, pressed and with the mouse away.
All 1285 records in 10 groups are the same there. One group
has two other sizes of the system's bars. [The rules](../cleanroom/scroll-bars.md) and [what differs](../cleanroom/scroll-bars.md#what-differs-on-win98rw)
have a page of their own. `make build/SCROLBAR.EXE` builds it alone; it is used like CCTEST.

Before, the arrows of a control were as long as it is thick (on SE always `SM_CYVSCROLL`), the thumb without a page too. A thumb
was squeezed into a short track instead of left out, a bar without a thumb had grey arrows, and places were rounded down. A dragged thumb
stayed at the end of the track however far the mouse went, and the program heard of the press only when the thumb moved.
A held arrow scrolled only at the next step of 50 ms when the mouse came back to it, and had no capture. A pressed arrow was a sunken
button instead of a flat one, a pressed track looked like any other, and with a `COLOR_SCROLLBAR` of its own the track was solid.

#### How a combo box looks

GUITEST check 294 ([combolook.c](../../tests/guitest/combolook.c)) reads every pixel of combo boxes of the three kinds, at rest, with the focus,
disabled, dropped, and with the button pressed and the mouse on and off it. Narrow ones and ones with a frame of the window are looked at too.
All 181 records in 6 groups are the same on Windows 98 SE.
One group has other sizes of the system's bars. [The rules](../cleanroom/combo-boxes.md) and
[what differs](../cleanroom/combo-boxes.md#what-differs-on-win98rw) have a page of their own. `make build/COMBOLK.EXE` builds it alone; it is used like CCTEST.

Before, the pressed button was sunken and stayed so when the mouse left it, a disabled combo box was white, `CBS_DROPDOWNLIST` asked its parent for the colours of a
list box, a border style was drawn around the control's own edge, and the space under the list of a `CBS_SIMPLE` one was painted.

#### Month calendar

Every date from 14 September 1752 to 31 December 9999 works, and `MCM_SETCURSEL` and `MCM_SETTODAY` paint at once. Of the 7
failures left in Wine's `comctl32:monthcal` three are manifests, as on SE, and four an additional
`WM_NCPAINT` from USER32.

#### The small controls

GUITEST check 302 ([smallctl.c](../../tests/guitest/smallctl.c)) does the same for the progress bar, the up-down control, the
trackbar and the header, and for `SubtractRect`, `FillRect` and `FrameRect`: 12 groups with return values, the messages and
WinEvents that the parent and the buddy get, sizes, places and every pixel. All records are the same on SE.
`make build/SMALLCTL.EXE` builds it alone; it is used like CCTEST. The wanted sums are SE's.

Every one of these controls asks its parent with `WM_NOTIFYFORMAT` when it is made, then with `WM_QUERYUISTATE`. A key
that it uses sends `WM_CHANGEUISTATE` to the parent.

Progress bar:

- It has `WS_EX_STATICEDGE` from its creation on; the frame is the window's, not drawn by the control.
- A block is 2/3 as wide as the bar inside is high. The last pixel is never reached.
- `PBM_STEPIT` past the end starts again from the lower limit and erases. The same range again repaints nothing.

Up-down control:

- `UDS_HORZ` counts as it was at creation, like `UDS_SETBUDDYINT` and `UDS_ARROWKEYS`.
- Alone it is 16 pixels wide without its border. Beside a buddy it is 15, loses its border and takes
  the place from the buddy; it overlaps one that has both `WS_BORDER` and `WS_EX_CLIENTEDGE` by 2.
- The class of the buddy decides: an `Edit` gets text, a `ListBox` is asked for its selection, and only these two get the focus.
- `UDM_SETPOS` gives back the position that was stored last, `UDM_GETPOS` reads the buddy and reports an error for what is no number.
- `UDM_SETBUDDY` with no window and `UDS_AUTOBUDDY` takes the window before it.

Trackbar:

- The thumb is 21 pixels long, 23 with `TBS_ENABLESELRANGE`, and shorter in a control too small for it. It is dithered while it is dragged or disabled.
- The thumb moves on the screen when the user or a message with a redraw moves it, or the size changes; other messages only store the numbers.
- `TBM_CLEARSEL` leaves -1 as both ends, `TBM_SETTICFREQ` removes the ticks set by hand.
- `TBS_TOOLTIPS` sends no `NM_TOOLTIPSCREATED`.

Header:

- `HDM_LAYOUT` gives the height of the font and 4, whatever border the control has.
- A divider is caught up to 8 pixels away, at most a quarter of the item. Behind an item without a width it is `HHT_ONDIVOPEN`.
- `WM_SETFONT` and `HDM_SETIMAGELIST` do not repaint. A new width is drawn before `HDN_ITEMCHANGED`.

GDI and USER32: `SubtractRect` gives an empty rectangle of zeros when nothing is left. `FillRect` with a handle that is no brush fills
with the brush of the DC, `FrameRect` then draws nothing and returns 0. The numbers of system colours that stand for a brush end with `COLOR_GRADIENTINACTIVECAPTION`.

Not copied:

- `HDS_FILTERBAR` is not there; SE's header is then a second row higher.
- An up-down control with `UDS_AUTOBUDDY` and an alignment gets back the style it was created with, so on SE one that was
  shown meanwhile is hidden and shown again.
- What SE does with a brush that was deleted depends on what its memory holds by then.

DDE is no worse than SE: Wine's `user32:dde` has 28 failures here and [129 there](../directx/winetest.md#the-system-dlls).

### System parameters

GUITEST check 267 ([params.c](../../tests/guitest/params.c)) asks `SystemParametersInfo` and `GetSystemMetrics`, changes every setting,
and writes down the answers, the metrics that follow, the values in the registry and the `WM_SETTINGCHANGE` messages. The checksum of each of its
seven groups is that of Windows 98 SE. The group of the window metrics is not compared on the system disk, whose window font is higher.
`make build/PARTEST.EXE` builds the check alone and prints every record; it is used like [CCTEST](#common-controls).

The settings are one set for all programs ([params.c](../../w32/user32/params.c)). They are read from `HKCU\Control Panel` at the first
question. What the records show, beyond the documentation:

- `WM_SETTINGCHANGE` goes out only with both `SPIF_UPDATEINIFILE` and `SPIF_SENDCHANGE`. Its text is "Windows", and there is
  none for the wallpaper.
- `NONCLIENTMETRICS` is 340 bytes and `ICONMETRICS` 76. Any other size is refused.
- Sizes are kept in the registry as twips below zero (-270 is 18 pixels), fonts as a 16-bit `LOGFONT` with the height in points.
- A title and a menu bar are never lower than their font and 2, and no size is below 8. The border is 1 to 50.
- `SM_CXMIN` is three buttons, the icon, four letters of the title font and the frame. A letter is the mean width of the 52
  letters, not the font's own average.
- The screen saver's time is kept below zero while the saver is off, so a time of 0 forgets which it was.
- The double click's size and the drag size are signed 16-bit numbers. The double click time ends at 5000 ms.
- `SPI_SETMOUSESPEED` takes 1 to 20. The pointer moves by n/32 of the mouse's own way: 1, 2, 4, then 8 to 32 in steps of 4,
  which is the standard 10, then 40 to 112 in steps of 8.
- An even action that Windows 98 does not know writes 0 to the pointer and fails.
- `EnumDisplaySettings` knows only the names NULL and `\\.\Display1`.

The settings work, too: titles, buttons, menus and scroll bars take their sizes and fonts from them, menus wait `MenuShowDelay` before a submenu opens and follow
`MenuDropAlignment`, `SwapMouseButton` swaps the buttons, and the repeat of the keyboard, the double click, the pointer's speed
and the foreground lock follow theirs.

Not copied: SE shows a new border width only after the next change of a setting. It crashes on `SPI_SETMOUSE` without a pointer; we
fail the call. Small titles and icons have 8 points here, where SE says 4 and 6 and draws MS Sans Serif's smallest bitmap, which is 8.
Our raster font has narrower letters, so `SM_CXMIN` is 108, not 112.

Wine's `user32:sysparams` went from 180 to 49 failures (SE 78), 50 since raster fonts are enlarged (a caption font makes the caption higher, and that height, not the one given, goes to the registry). GDI32 now enumerates our raster fonts under the names of Windows 98's. Left are the name of MS Sans Serif in the list of all fonts (ours has its own
name), the wide-character calls, which work here and are stubs there, and values the test expects of later Windows.

### Mailslots

[mailslot.c](../../w32/kernel32/mailslot.c) has them as SE does on a computer without a network. W32TEST checks one from its creation to the last handle.
What was measured on SE, beyond the documentation:

- `CreateMailslot` takes only names of this computer, `\\.\mailslot\NAME`, with slashes of either kind. The name may contain a directory that was never made.
- `CreateFile` always gives a handle, whether the mailslot exists or not. It has to ask for `GENERIC_WRITE` alone; the sharing and
  the creation mode do not matter. The write looks for the mailslot: `ERROR_FILE_NOT_FOUND` if there is none.
- What is written to another computer or a domain succeeds and is gone.
- A message longer than the mailslot allows is lost, and the writer is not told.
- `ReadFile` with no waiting time gives TRUE and 0 bytes when there is nothing. After a waiting time it fails with `ERROR_ACCESS_DENIED`,
  as it does when the buffer is smaller than the message, which stays.

Not copied: `GetMailslotInfo` gives the size of the next message, their number and the waiting time, where SE gives wrong numbers for all three.
Names are compared whole, not by their first eight letters and three of the extension. A mailslot holds 64 KB of
messages, SE's about 4 KB; a full one fails the write with `ERROR_SEM_TIMEOUT`.

Wine's `kernel32:mailslot` went from 91 to 41 failures (SE 56). All 41 fail on SE too.

### Comparing write completion on the 486

Build two clean directories. Use the same test inputs on both.

```sh
make CPU=486 B=build/owned build-kernel build-kernel32 \
    MINGW='i686-w64-mingw32-gcc -DK32_WRITE_PASS=0'
make CPU=486 B=build/pass build-kernel build-kernel32 \
    MINGW='i686-w64-mingw32-gcc -DK32_WRITE_PASS=1'
python3 tests/host/writeyield.py --expect-default 1
```

Install the matching W98RW.SYS and KERNEL32.DLL together on separate
disk copies. Require identical kernels. Both builds publish partial
counts and check handle lifetime across chunk boundaries. With the
pass enabled, a direct caller below the shared arena can give another
thread a turn after the final successful chunk if the kernel drained
cache blocks. The kernel clears the size hint in EDX on that drain.
ECX reports bytes written. Check failure both before the first byte
and after partial progress. Never replay a committed prefix. Internal
profile writes never request this extra pass.

The default includes the final pass. Use `-DK32_WRITE_PASS=0` to
rebuild the control. `make check-kernel` covers both explicit builds
and the unconfigured entry point. This host check compiles the real
write loop with simulated kernel responses. Also run a guest check on each clean disk.
Build `make CPU=486 B=build/pass build/pass/WRITEPAS.EXE`, copy the
probe to both disks and run `W32RUN WRITEPAS` with room for two MiB.
The peer suspends the writer after the count reaches 32768 while its
instruction pointer is still in KERNEL32. It closes the original handle
and reuses its slot for a second file. Require `WRITEPASS PASS` with
the pass enabled. The control should report `MISSED no final pass
observed` (exit 2). A missed reuse does not test the handoff. On
each disk check the original pattern through EOF and the replacement
file containing just `replacement`.

Run the [file cases](#focused-file-controls) and the [two clocks](../BENCH.md#checking-the-write-clock)
on each build. Preserve a clean disk per run. For WRITEC verify the
same written disk on the next boot. Compare the largest gap for the
write separately from the flush and check the sum of their times in
each run. The extra pass does not change synchronous flushes.

For a [writeback failure](../BENCH.md#h02b-writeback-retry), save the
return value and last error before querying the file position. Retry
without rewriting data. Check the bytes on FAT outside the guest and
again after a cold boot. Verify that adding the reader to a copy leaves
the target file unchanged. Reopening in the original guest can read
clean cache entries for data never written to the disk. Keep this
negative control separate from the partial WriteFile case above.

For a [direct overwrite](../BENCH.md#h02b-rejected-direct-overwrite-on-the-486)
use three existing 96 KiB files on disposable FAT16. Flush the
original contents. Change the first 32 KiB in one WriteFile and
flush only the first file. Attempt a single 96 KiB WriteFile
starting at zero with a different pattern. In a diagnostic kernel
refuse the first direct data transfer on each file. Keep a clean
control. Check the result, byte count, error and position, then
compare the entire file before and after FlushFileBuffers. Repeat
the full overwrite only on the third file. Inspect the raw files
before reboot and verify the exact contents independently of FAT
consistency. Refusal before submission and partial completion are
different tests.

### Checking the file node limit

Build `make CPU=486 B=build/nodes build/nodes/NODECAP.EXE`. Run the
same executable on fresh disposable disks. Use W32RUN on win98rw.
Keep the E9 log and verify the FAT separately after shutdown.

The probe requires a new C:\NODECAP directory and holds up to 300
distinct files open. For a table limit, require error 4. After
closing one file the rejected name must be absent and CREATE_NEW
on the same name must succeed. Require `NODECAP done` and exit zero.
Record the count independently. A guest reaching 300 opens exits
with code 2 and supplies no evidence about a failed create.
Keep the [capacity comparison](../BENCH.md#h02b-capacity-check-before-create)
separate from the two-volume test. The latter holds one extra handle.

For the [SE lower bound](../BENCH.md#h02b-capacity-on-windows-98-se),
run the original binary first. In a separate source copy change both
occurrences of 300 in `tools/diskbg/nodecap.c` to 8192 (array size
and limit message). Rebuild the same target and run on a second
fresh FAT32 snapshot. Record the E9 message for each run. Reaching
the larger limit gives no evidence about error handling on SE.

To check [FATFSD](../cleanroom/fatfsd.md), build
`make CPU=486 B=build/nodes build/nodes/FSDCAP.EXE`. Use a second
disposable IDE volume on D with neither FSDA.DAT nor
`Second file through IOS.dat` present. C must have room for a new
FILLS directory. Run `W32RUN FSDCAP` after starting the kernel.
Set `W98RW_FATFSD=Cd` before starting W98RW. Require both
the kernel C mount and `fatfsd: D: FAT16 through IOS`. Hold the C
files open when attempting CREATE_NEW on D. Check both a short and a
long name. Release one slot, look up the name and retry once. Refill
the slot before the next case. Require both lines to show error 4,
present=0 and retry=0, then `FSDCAP done` and exit zero. Check for
the four bytes `test` in each file on D after shutdown.

Separately, with space in the table,
refuse one handle allocation for each name in a private build.
Require error 8 on that request and successful creation on retry.
Preserve existing opens and replaces at the limit when they share a
node. Verify both volumes independently after shutdown.

### Checking file state after a failed close

Use disposable FAT volumes on plain 486 with 20 MiB. Keep the fault
in the test kernel. Compare with a no-fault run of the same program.
These checks supplement the [write controls](#focused-file-controls).

1. Write 32760 bytes, flush, append one to three bytes within the
   same cluster and close the last handle. Give each file a different
   pattern. Refuse zero, one or two directory updates on the zero-reference
   node. Record every attempted update through success. Record the
   close result separately.
2. On one copy wait 2400 ms, reopen and verify, then boot the same
   data with the normal kernel and a read-only probe. Compare size
   and bytes with a direct FAT read. Run a separate read-only FAT
   check even when [all lengths match](../BENCH.md#h02b-metadata-at-final-close).
3. On another copy repeat the [immediate operations](../BENCH.md#h02b-operations-after-close).
   Try rename before reopening file 2. Open, read, close and delete
   file 3. Log the first return and error before retrying a failure
   after 2400 ms. Recreate the deleted name with a different size
   and pattern. Also try deletion without an intervening reopen.
   A successful retry cannot erase an earlier compatibility failure.
4. For persistent failures use [a separate model](../BENCH.md#h02b-file-node-limit)
   first. Fail reads and writes of directory entries separately. Close
   128 files, check the latest pending length, try a different volume
   and compare sync with remount before recovery. Check that rejected
   creates leave no directory entry. Check both sequential opens and
   handles held open together. Confirm in a guest before acceptance.
5. For a two-disk guest check, give the disposable second disk both
   a distinct sector 0 and a distinct FAT volume serial. Require both
   BIOS mappings and the expected FAT16 mounts on ata0 and ata1 in
   the boot log. Require a nonzero failure count on injected runs.
   [Clones with matching IDs](../BENCH.md#h02b-two-disk-controls)
   left the drives with DOS and never reached the kernel test.

### Portable loader controls

Build the optional probes under a fresh directory. For example

```sh
b=build/loader486
make CPU=486 B="$b" "$b"/FILECTRL.EXE "$b"/WRITEC.EXE "$b"/WAITDLL.DLL \
    "$b"/LOADTEST.EXE "$b"/LOADPEER.DLL "$b"/LOADFAIL.EXE "$b"/LFPRIV.DLL \
    "$b"/LFSHARE.DLL "$b"/LFBAD.DLL "$b"/LFNEED.BIN
```

Use a separate disposable disk for each command. Copy the first five
files to C:\ for FILECTRL and the last five to C:\ for LOADFAIL.
Keep LFNEED.DLL absent. Run with a host timeout and collect E9 in
QEMU. On win98rw use W98RW /T with W32RUN, followed by DONE. On
Windows 98 SE start the EXE directly on a copy. Keep production and
timing disks free of these files.

- FILECTRL writes three new INI files and runs WRITEC twice and
  LOADTEST once. Check all nine INI rows and the three child exit
  codes, even if the parent prints `FILECTRL done`. The two write
  tests use different processes for writing and reopening. Compare
  [the SE observations](../BENCH.md#h02-controls-on-windows-98-se).
  LOADTEST also works alone. Check C:\LOADTEST.LOG and exit zero.
  Use `/G` only with the [private diagnostic barrier](../BENCH.md#h03a-forced-loader-overlap).
- Run LOADFAIL once per copy. On win98rw use `/T`, then `/W` on
  another copy to delay each process callback. Use no option on SE.
  Check C:\LOADFAIL.LOG, C:\LFPRIV.LOG and C:\LFSHARE.LOG. Require
  `LOADFAIL PASS`, parent exit zero and child exits 41 and 42.
  The missing import is supplied after two errors. A failed attach
  must leave no visible module. Check callback counts across retry,
  last release, exit and reload against [SE](../BENCH.md#h03b-failure-and-retry-controls).
  A delayed callback must return from Sleep before the count is read.

#### Competing loads before opening a DLL

Build `make CPU=486 B="$b" "$b"/LOADRACE.EXE` and install the EXE
alongside WAITDLL.DLL, LOADTEST.EXE and LOADPEER.DLL on a fresh disk.
Use `W32RUN LOADRACE` on win98rw and `LOADRACE.EXE` on SE. Run only
one instance at a time. The named events are shared with LOADTEST.

In both cases a competing thread loads WAITDLL and the independent
LOADTEST process loads and frees LOADPEER. The first thread then calls
LoadLibrary. In the keep case require the same handle and a live module
after one release. In the drop case the competing thread must have
removed its mapping before the first thread continues. Both cases
check all five imports, final removal and a new load after release.
Require the two E9 records ending in `peer=0 imports=5 fresh=1 remaining=0`
in keep then drop order, followed by `LOAD14 PASS`.

For a private diagnostic DLL only, `/G` moves the barrier inside
LoadLibraryA before the first file open. The test passes K or D,
the requesting thread ID and the stage and resume handles in H14_GATE
as three eight-digit hexadecimal fields following the case letter.
The designated thread must own the loader once, outside a static load.
Check that WAITDLL is absent, release the lock, signal stage and wait
up to eight seconds for resume. Reacquire the lock, revalidate ownership
and look up the module afresh. Expect one attached reference for keep
and no mapping for drop. Preserve the last error. Do not carry any
module pointer across the wait or install this hook in the default DLL.

#### Normal exit of the loading thread

Build `make CPU=486 B="$b" "$b"/LDOWNER.EXE "$b"/LDGATE.DLL`.
Copy both files to the root of a disposable C drive. On win98rw
run `W32RUN LDOWNER /T` under the same host timeout. On the SE
reference run `LDOWNER.EXE` without the trace option. Collect
`C:\LDOWNER.LOG` and the process exit code.

LDGATE signals the main thread from process attach and waits for
a stop request. The main thread checks the owner is still running,
then asks it to return after LoadLibraryA. Require exit code 41
from the worker in both cases. On success the process still holds
one reference and the DLL records one thread detach. On refusal
expect error 1114 and no visible module. In both cases a fresh load
must have a zero detach count and the last unload must remove the
name. Require `LDOWNER PASS` and process exit zero. All waits have
a 12 s guest limit. The fixture deliberately blocks in DllMain.
This does not test forced termination or measure load performance.

#### Forced exit inside process attach

Build a separate set for [the forced owner test](../BENCH.md#h03b-process-attach-after-forced-exit).

```sh
b=build/loader486
make CPU=486 B="$b" "$b"/forced/LDOWNER.EXE "$b"/forced/LDGATE.DLL \
    "$b"/forced/O9REPORT.EXE
```

Use only these three files at the root of a fresh disposable disk.
The DLL and EXE names overlap the normal test. Run `W32RUN O9REPORT`
on win98rw or O9REPORT.EXE on the SE copy with a host timeout.
The reporter starts LDOWNER twice, first with /F and then with /C.
Require two zero child exits and the final `O9REPORT done` on E9.
Compare both embedded logs with O9STOP.LOG and O9CLEAN.LOG.

The first child terminates its own worker after LDGATE signals entry
into process attach. Require worker exit 55 with entry signalled and
success clear. After resetting the signals, the same-process retry must
find the same handle without signalling entry or success, and the name
must remain after release. Do not call exports on that handle. The
second child must see no previous module and both signals on load.
After its release the name must be absent. Check the signals and handles
even when the observer exits successfully.

### Tracing stage 0

Use fresh build directories. Keep the release image and all original
measurements. The kernel and loader switches below are compile-time
diagnostics. Use the ordinary toolchain's CC and MINGW commands with
these extra flags. For example, with the cross compilers on PATH:

```sh
b=build/trace486
make CPU=486 B="$b" images "$b"/WAITPROB.EXE "$b"/WAITDLL.DLL \
    CC='i686-elf-gcc -DKFS_WAIT_TRACE -DWAIT_PC_TRACE' \
    MINGW='i686-w64-mingw32-gcc -DK32_LOADER_TRACE'
CPU=486 B="$b" PROFILE=486 WAITPROBE=1 WAIT_PC_LOG="$b/trace.pc" \
    bash scripts/diskbg.sh > "$b/trace.log"
```

To force a cold INI read rebuild only the probe with
`make -B CPU=486 B="$b" MINGW='i686-w64-mingw32-gcc -DWAIT_COLD' "$b/WAITPROB.EXE"`.
Rerun on a new disk copy and keep both log files under different names.
Repeat on a release system with only the probe changed. Compare that
series with `tools/bench/waits.py wait-cold` and
`--prev docs/bench/i09-followup.json`. The reader checks for the
2 MiB displacement marker to prevent mixing the two workloads.

- KFSWAIT aggregates consecutive operations by kernel handle through
  close, operation change or commit. Time covers execution inside
  the calls. `pace_ms` covers synchronous drains. Cache hits and misses
  include metadata and exclude speculative slot probes. `may_wait`
  counts eligible thread calls, including retries.
- LOADTRACE filters the absolute WAITDLL path. Divide PIT counts by
  1193.182 for milliseconds. Map time includes mapping and relocation
  before imports and attach. Explicit read time excludes demand faults.
  The load with `refs=2` is the contender.
- WAITPC uses debug port 0xE8 and records the effective client PC
  when an IRQ finds another address space already runnable. It never
  calls `ct_ready`, which can wake a waiter. Resolve each PC against a
  KERNEL32 linker map made with the same diagnostic flags. The
  `vendor=1` rows use the return address at the vendor stub. An IRQ
  held off during a synchronous operation samples its return, so avoid
  inferring duration from the number of such rows.

### Where to trace the waits

H08a starts with the intervals above. A gap measures the impact on a
runnable peer. Attribute it to a particular instruction only after tracing.

- In [file.c](../../w32/kernel32/file.c) trace each 32 KiB call through
  [kio.c](../../kernel/kio.c) and the block cache. Retry a miss only
  before side effects. At a completed write boundary keep the offset,
  object identity and bytes committed. Release cache ownership before
  sleeping and recheck the handle. In [profile.c](../../w32/kernel32/profile.c), the large INI already
  has a private buffer. Keep the shared prepared copy out of the wait,
  pin the original file and check for reuse before completing a chunk.
- [LoadLibraryA](../../w32/kernel32/api.c) holds the process loader lock.
  Trace reads, provisional imports, callbacks and last unload. Let an
  independent process run without publishing partially linked modules.
  Never drop the lock across partial changes to the module table.
- [DIOC dispatch](../../kernel/dioc.c) keeps call parameters and the
  returned count on the caller's stack. Preserve the frame, owner and
  device until completion. Check re-entry from pending events and nested
  calls. Review timer preemption, I/O wake and the watchdog together in
  [threads.inc](../../kernel/dpmi/threads.inc) before allowing a switch.

### Accepting a step

Alternate reference and candidate for three pairs, starting each from
identical copies of the input data. Report the median and worst run per metric.
Repeat noisy boot or disk results before drawing a conclusion. Keep
the original logs even if a repeat passes.

- For a latency fix, require a smaller median of the per-run maximum
  pauses in the affected case, with the same completed work. If the
  difference is within run-to-run variation, collect more pairs before
  claiming a gain. For a previously blocked VxD, require completion and
  peer progress on every run.
- Stop on a new compatibility failure, a repeatable benchmark regression,
  lower sustained throughput outside the control's variation,
  slower game updates outside that variation, or a growing resource leak.
  Isolate the first failing change before allowing more switching points.
- Attach the measurements to the task evidence. Include both comparisons,
  the worst pause, throughput, idle and peak memory, remaining differences
  from SE and unrun checks. A faster run cannot offset wrong results.
