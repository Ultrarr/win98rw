# Flat thunks to Win16 DLLs: specification

How a Win32 program of the Windows 95 era calls a 16-bit DLL of its own
through KERNEL32's flat thunks, and what that DLL gets from the Win16
side of the system. Written for KERNEL32 (`w32/kernel32/thunk16.c`) and
W16HOST (`w16/user16.c`, `w16/dos16.c`, `w16/kernel16.c`), first for
SciTech WinDirect (`WDIR32.DLL` + `WDIR16.DLL`), which GTA (1997/2002
Windows build) and other MGL games use for full-screen mode on
Windows 95/98.

Sources, all allowed by [../CLEANROOM.md](../CLEANROOM.md):

- The Windows 95 SDK "Programmer's Guide to Microsoft Windows 95",
  chapter on thunks (flat thunks, the thunk compiler, `ThunkConnect32`,
  `QT_Thunk`).
- Matt Pietrek, "Windows 95 System Programming Secrets" (thunks,
  `QT_Thunk`, the Win16 lock, `KRNL386` serving INT 21h), and Schulman
  et al., "Undocumented Windows" (GDI `Death`/`Resurrection`, USER and
  KERNEL ordinals).
- Wine's spec files (LGPL): `dlls/kernel32/kernel32.spec` (ordinals of
  `LoadLibrary16`, `FreeLibrary16`, `GetProcAddress16`),
  `dlls/krnl386.exe16/krnl386.exe16.spec`, `dlls/user.exe16/user.exe16.spec`,
  `dlls/gdi.exe16/gdi.exe16.spec`, `dlls/mmsystem.dll16/mmsystem.dll16.spec`,
  `dlls/toolhelp.dll16/toolhelp.dll16.spec` for the 16-bit ordinals.
- The Windows 3.1 SDK reference (USER, GDI and KERNEL functions with
  16-bit types, `WNDCLASS`, `MSG`, `WINDOWPLACEMENT`).
- Ralf Brown's Interrupt List (INT 21h functions, DOS error codes, the DTA
  layout, INT 2Fh 1683h/1684h).
- Observed behaviour of the third-party DLLs themselves (`WDIR32.DLL`,
  `WDIR16.DLL`, by SciTech): their imports and our host's trace of what
  they call. Third-party code may be read (it is not Microsoft's code).

"Our choice" marks decisions that no source dictates.

## 1. The picture

```
 GAME.EXE (Win32)
   |  WD_xxx
   v
 WDIR32.DLL (Win32)  --QT_Thunk-->  WDIR16.DLL (Win16, NE)
   | GetProcAddress(KERNEL32, "QT_Thunk")        | KERNEL, USER, GDI, MMSYSTEM,
   | KERNEL32 #35/#36/#37 (LoadLibrary16...)     | TOOLHELP, WIN87EM; INT 21h, INT 2Fh
   v                                             v
 our KERNEL32 ------ W16_* ------> W16HOST.DLL: NE loader, built-in Win16
                                   modules in 32-bit C, INT 21h translation
```

W16HOST is the Win16 host already used for display drivers
([win16-display.md](win16-display.md)); it is loaded into the process on
the first flat thunk call.

## 2. KERNEL32: the 32 -> 16 side

Exported by ordinal only, as on Windows 95 (programs find them by
walking KERNEL32's export table, `AddressOfFunctions[ordinal - Base]`,
so the export directory's `Base` must be 1 and the ordinals fixed):

| ordinal | function | |
|--------:|----------|---|
| 35 | `HINSTANCE LoadLibrary16(LPCSTR)` | a 16-bit DLL; its instance handle, or an error code below 32 |
| 36 | `VOID FreeLibrary16(HINSTANCE)` | nothing is unloaded (our choice) |
| 37 | `DWORD GetProcAddress16(HINSTANCE, LPCSTR)` | a 16:16 address; the name may be an ordinal |

`QT_Thunk` is exported by name. The thunk compiler's 32-bit side calls
it so:

```
    push ebp / mov ebp, esp / sub esp, 40h     ; QT_Thunk's scratch below EBP
    ... push the 16-bit routine's arguments, Pascal order ...
    mov edx, 16:16 target
    call QT_Thunk
```

The 16-bit arguments are the bytes from the caller's ESP (above the
return address) up to `EBP - 40h`. QT_Thunk copies them onto the 16-bit
stack as they are (words, first pushed highest), calls the target with
a far call, and returns `DX:AX` in EAX (also DX in EDX). The 16-bit
routine pops its arguments; the 32-bit caller restores ESP from EBP.

`UTRegister`/`UTUnRegister` (universal thunks) are Win32s only:
WinDirect uses them when `GetVersion` reports a major version below 4,
which ours never does. They are not provided.

## 3. Win16 entry points of a thunked DLL

Ordinals follow Wine's spec files. Only what thunked DLLs were seen to
import is provided; a missing one is logged as "X.n not provided" when
the DLL is loaded.

**KERNEL**: as for display drivers, plus `GetCurrentTask` (36, a value
that differs per thread, our choice), `LoadLibrary` (95) also finding
built-in modules by file name (`WIN87EM.DLL`), `DOS3Call` (102, the same
service as INT 21h below, the carry flag not returned).

**USER**: windows of 16-bit classes are real windows of our USER32.
`RegisterClass` registers a 32-bit class with a window procedure that
calls the 16-bit one; `CreateWindow` takes 16-bit coordinates
(`CW_USEDEFAULT` is 8000h); window handles fit in 16 bits as ours are
below 10000h; other handles (DCs, cursors, GDI objects) that do not fit
get a slot in a table (F000h + slot, our choice). Messages reach the
16-bit procedure as `(hwnd, msg, wParam16, lParam)`; messages with
pointers in lParam are handled by `DefWindowProc` instead (our choice).
`MSG` is 18 bytes (`hwnd, message, wParam` words, `lParam, time`
dwords, `pt` two words). `SetWindowsHookEx` serves `WH_KEYBOARD`.
`SetTimer` with a procedure calls it as `(hwnd, msg, id, time)`.

**GDI**: `GetDeviceCaps`, `GetStockObject`, and:

- `Death(hdc)` (121): the program takes the display hardware. GDI stops
  drawing on the screen (from now on it draws into a shadow surface) and
  leaves the video mode to the caller.
- `Resurrection(hdc, ...)` (122): GDI takes the display back: it sets
  its own mode again and the desktop is repainted.

**MMSYSTEM** `timeGetTime` (607), **TOOLHELP** `TimerCount` (80),
**WIN87EM** `__fpMath` (1: with BX = 0, initialise; the FPU is always
there, so it returns 0).

## 4. INT 21h from 16-bit code

Win16 DLLs call DOS directly (their C runtime's `open`, `write`, `close`
do `INT 21h` with `DS:DX` a 16:16 pointer). On Windows 95 `KRNL386`
serves these before DOS sees them. A DPMI host does not translate
INT 21h pointers, so W16HOST does:

- The kernel's vendor call 31Eh names a handler for INT 21h from 16-bit
  code segments of the calling address space (our choice: per address
  space, so other processes and 32-bit code keep DOS as it is). The
  kernel pushes its usual 32-bit interrupt frame and enters it.
- The handler (a stub in W16HOST's thunk segment, returning with IRETD)
  serves the call with the process's Win32 KERNEL32 functions and sets
  the carry flag in the frame:

| AH | served as |
|----|-----------|
| 0Eh, 19h, 3Bh, 47h | current drive and directory (`SetCurrentDirectory`, `GetCurrentDirectory`) |
| 1Ah, 2Fh | the caller's DTA, kept as a 16:16 pointer |
| 25h, 35h | protected-mode vectors (DPMI 0205h, 0204h) |
| 2Ah, 2Ch | date and time (`GetLocalTime`) |
| 30h | version 7.10, as Windows 98 |
| 36h | free space (`GetDiskFreeSpace`) |
| 39h, 3Ah, 41h, 43h, 56h | directories, delete, attributes, rename |
| 3Ch, 3Dh, 5Bh, 6Ch | create / open: a Win32 file; DOS handles 5-19 name them (a 16-bit C runtime keeps handles under 20) |
| 3Eh, 3Fh, 40h, 42h, 45h, 57h | close, read, write (0 bytes: truncate), seek, duplicate, date and time |
| 44h | IOCTL: device information (handles 0-4 are character devices, files are on the current drive), status, "not removable" |
| 4Eh, 4Fh | find first / next: `FindFirstFile`, the search kept in the DTA's reserved bytes (our choice); 8.3 names |
| 51h, 62h | a PSP selector (256 bytes, `INT 20h` at 0) |
| 59h | the last error |
| 48h-4Ah | DOS memory: refused (error 8 / 9) |
| 4Ch | refused and logged: a DLL does not end the program |
| 71h | long names: refused (AX = 7100h), so the runtime uses 8.3 calls |

Writes to handles 0-4 go to the host's log; reads from them return 0
bytes. Other functions without pointers go to DOS as they are (DPMI
0300h); the rest are refused with error 1 and logged. Win32 error codes
up to 58h equal DOS's; others become 5 (access denied).

## 5. WinDirect on this

What `WDIR32.DLL` does on Windows 95/98 (observed with our host's
trace):

1. `GetVersion`: major 4 and the Windows 95 bit -> the Windows 95 way.
2. `GetModuleHandle("KERNEL32")`, ordinals 35-37 from its export table,
   `GetProcAddress("QT_Thunk")`.
3. `LoadLibrary16("<its directory>\WDIR16.DLL")`: W16HOST loads the NE
   DLL and runs its `LibMain`, which writes `WDIRNOP.COM` and
   `WDIRNOP.PIF` next to it (INT 21h), reads `WDIRECT.INI` and asks
   INT 2Fh 1683h/1684h for the VM and the VDD.
4. `GetProcAddress16(h, "FLATTHUNK")`, then QT_Thunk calls of the
   dispatcher: shared memory from `GlobalDOSAlloc`, full-screen start
   (a window of its own class, `Death`), end (`Resurrection`).

MGL (the graphics library over WinDirect) uses DirectDraw for the
video modes when it is there, so WinDirect's own mode setting is not
needed for GTA.
