# The DirectX call logger

A tool to see what a game asks of DirectX: stand-in `DDRAW.DLL`,
`DSOUND.DLL`, `DINPUT.DLL` and `DINPUT8.DLL` that log every call the
program makes, with its arguments and result, and pass it on to the real
DLL. Put them next to the game on Windows 98 (or on win98rw) and its log
shows which interfaces, methods, surface formats, buffer formats and flags
it uses and what it gets back, which tells us what our DLLs must do for
that game. It only observes the program's calls through the documented
interfaces; nothing of the system's DLLs is looked into.

## Building and using it

```
make dxlog        # build/dxlog/DDRAW.DLL, DSOUND.DLL, DINPUT.DLL, DINPUT8.DLL
```

1. Copy the logger DLLs the game uses into the game's folder.
2. Windows 98 loads one module per name in a process, so the logger can
   only reach the system's DLL by another name: copy the system's DLL
   next to it with an underscore, `C:\WINDOWS\SYSTEM\DDRAW.DLL` to
   `DDRAW_.DLL` in the game's folder (the same for the others). The
   logger first tries the system directory and takes the copy when that
   gives back the logger itself. On win98rw, copy our `DDRAW.DLL` the
   same way.
3. Run the game. The log is `DXLOG.TXT` in the game's folder, or the file
   the environment variable `DXLOG` names.

On Windows 98:

- The DLLs are built without the mingw start files and with msvcrt's own
  `printf`, because the mingw runtime has CMOV instructions, which the
  Pentium MMX lacks. A game under an older build stopped with an illegal
  instruction.
- Windows 98 writes a file's size to the directory only when the file is
  committed or closed, so the logger commits the log about once a second.
  A game that crashes, or a machine that is switched off, still leaves the
  log up to the last second.
- When a second process of the game loads the logger while the first one
  holds `DXLOG.TXT`, it writes `DXLOG1.TXT` (up to `DXLOG9.TXT`).
- A DLL that the game loads later and that imports `DDRAW.DLL` may be bound
  to the system's module, which the logger has loaded, and its calls are
  then not logged. Need for Speed III's renderer (`SOFTTRIA.DLL`) and
  3DMark2000's `grphmfc.dll` are like this. Rename the import in a copy
  of that DLL to a name of the same length, `DDLOG.dll` (win98helpers
  has a script for it), and put a copy of the logger next to it as
  `DDLOG.DLL`. Each copy of the logger writes its own file: a named
  mutex per file name keeps a second copy in the same process off a
  file the first one holds, and it takes `DXLOG1.TXT` and so on.

On win98rw, `D3DIM.DLL` finds our DirectDraw under the name `DDRAW_.DLL`
when the module named `DDRAW.DLL` is the logger, so a game under the logger
still gets Direct3D.

The copies stay on the user's machine: they are Microsoft's files and do
not go into the repository or to anyone else. A log is ours to keep and
share: it only holds the calls.

A line of the log:

```
      68 239b 004105e0 IDirectDraw::CreateSurface(lpDDSurfaceDesc={flags 1007 64x32 caps 800 bpp 8}, *lplpDDSurface=00411780, pUnkOuter=00000000) = S_OK
```

milliseconds since the logger loaded, the thread, the interface pointer the
program holds, the method with its arguments, the result. A call that
repeats the previous line exactly (Dune Runner polls `IsLost` in a loop
between frames) is counted instead: the next different line is preceded
by `repeated N more times`, and the summary adds N to that method. Without
this, one Dune Runner session filled the disk with 95 MB of `IsLost`. Rectangles,
GUIDs (by interface name where known), surface descriptions (with the
pixel format, FourCC and colour keys when their flags say they are set),
colour keys, the main fields of a `DDBLTFX`, the caps words and video
memory of a `DDCAPS` (`GetCaps`), a `DWORD` the call writes back
(`GetAvailableVidMem`, `GetScanLine`) and sound buffer descriptions
are spelled out; other pointers and numbers are in
hex; an out parameter shows what the program got. The DLLs' own functions
(`DirectDrawCreate`, `DirectSoundCreate8`, `DirectInput8Create`,
`DllGetClassObject` for objects made through COM, ...) are logged too.

## How it works

`tools/dxlog/gen.py` reads MinGW's `ddraw.h`, `d3d.h`, `dsound.h` and
`dinput.h` and writes `build/dxlog/ifaces.c`: for each of the 72
interfaces (DirectDraw 1–7 with its surfaces, palettes and clippers,
Direct3D 1–7, DirectSound 1–8 with capture, 3D, notification and the
effects, DirectInput 1–8) a wrapper vtable whose methods call the real
object's method of the same slot, then log. Interface pointers the program
passes in are unwrapped first (a surface given to `Blt`), the ones it gets
back are wrapped (out parameters of a known interface type, and `void **`
next to an IID, as in `QueryInterface`). One real object and interface
always gives the same wrapper, so the program can compare pointers; the
wrapper goes when `Release` returns 0.

`tools/dxlog/dxlog.c` has the log (one line per call, written at once, so
it survives a crash of the game) and the formatting. `wrap.c` has the table of
wrappers, loading the real DLL and a wrapped class factory for
`DllGetClassObject`. The [frame counter for Windows 95 and 98](framerate.md#on-windows-95-and-98)
uses it too.
`ddraw.c`, `dsound.c` and `dinput.c` are the exported functions.

Limits: calls the game makes through pointers it got from an enumeration
callback (`EnumAttachedSurfaces`, `EnumSurfaces`) go to the real object
directly and are not logged; interfaces the headers do not declare
(DirectMusic, DirectPlay, Direct3D 8) are passed through unlogged.

## Summarizing a log

```
python3 tools/dxlog/summary.py DXLOG.TXT
```

counts the DirectDraw calls of a log by what they ask for: the interfaces,
the cooperative level, the display modes, the surfaces created (caps by
name), colour keys, Blt and BltFast flags with the kind of source and
destination surface, Flip and Lock flags, the other calls and the calls that
failed. [ddraw-games.md](ddraw-games.md) was made this way.
