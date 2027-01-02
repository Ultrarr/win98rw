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
- Wine's KERNEL code for flat thunks (LGPL), read as a description of
  the interface: `dlls/krnl386.exe16/thunk.c` (`ThunkConnect32`,
  `ThunkConnect16`, the thunk data blocks, the stubs written into the
  32-bit half, `FT_Prolog`, `FT_Thunk`, `FT_ExitNN`) and
  `dlls/krnl386.exe16/selector.c` (`SMapLS`, `SUnMapLS`,
  `SMapLS_IP_EBP_n`, `SUnMapLS_IP_EBP_n`).
- The Windows 95 SDK on `DllEntryPoint` of 16-bit DLLs marked for
  Windows 4.0.
- The Windows 3.1 SDK reference (USER, GDI and KERNEL functions with
  16-bit types, `WNDCLASS`, `MSG`, `WINDOWPLACEMENT`).
- Ralf Brown's Interrupt List (INT 21h functions, DOS error codes, the DTA
  layout, INT 2Fh 1683h/1684h).
- Observed behaviour of the third-party DLLs themselves (`WDIR32.DLL`,
  `WDIR16.DLL`, by SciTech): their imports and our host's trace of what
  they call. Third-party code may be read (it is not Microsoft's code).

Section 6 covers flat thunks made with the thunk compiler (a Win32 DLL
and its 16-bit partner connected by `ThunkConnect32`/`ThunkConnect16`),
first for the IExpress "advanced INF" installer's `W95INF32.DLL` +
`W95INF16.DLL` ([setupx.md](setupx.md)).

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

The area above the return address can contain both arguments and saved
values. On SE the 16-bit routine sees all of the caller's stack there,
whatever EBP is: with EBP 44h to 1200h bytes below the arguments
`wsprintf` still read 1000 words. A display driver's DLL
([3dfx.md](3dfx.md#5-the-32-bit-dll)) calls with EBP as a general
register. QT_Thunk copies 200h bytes, or up to the top of the thread's
stack, to the 16-bit stack in the same order (our choice), calls the
target with a far call and returns `DX:AX` in EAX (also DX in EDX). On
return to the caller, ESP has advanced by the number of argument
bytes the 16-bit routine popped with RETF. The caller can still use
the saved values before restoring ESP from EBP.

The 16-bit side may look back at its caller. ATI's
[OpenGL driver](opengl.md) for the Rage 128 follows EBP to the caller's
frame, takes its EBX, ESI and EDI from [EBP-4], [EBP-8] and [EBP-0Ch], and
from there calls flat code with the caller's stack. So when EBP is inside
the copied bytes, QT_Thunk writes these three registers into the copy,
points the 16-bit EBP at the same place in it, and passes the caller's
EBX, ESI, EDI and flat DS and ES. If ESI is a place on the caller's stack
that our own code uses by then, the copy gets a place 400h bytes further
down (our choice). Flat code may write to the original while the 16-bit
routine writes to the copy: only bytes that changed in the copy go back.
W16TEST 155 checks the frame and DS.

On Windows 98 SE, reserve the 40h bytes, push 55554444h and AAAAh,
save ESP, push one WORD and call USER.179 (GetSystemMetrics) through
QT_Thunk. Indices 0 and 1 returned 640 and 480 in AX. In both calls
ESP was back at the saved address, with 4444AAAAh on top. The same
probe on win98rw now gives the same AX, stack delta and saved value.
The high word of EAX for this WORD result differed (019Fh on SE,
zero here) and is outside the return value. Our choice
is to measure SP at the return stub relative to the first argument
and accept only a delta within the copied area. See
[W16TEST 123](../testing/display.md#win16-generic-thunk-results).

The caller can still have a Win16 data selector in ES. On 86Box the
[Rage Pro callback](ati-base.md#where-win98rw-stops) arrived with
flat DS and SS but a different ES. A string copy in the initial call
to W16HOST then faulted. Our choice is to save ES, use the caller's
flat DS for ES while running the C helper and restore the original ES
on return. The saved selector is outside the 16-bit argument area.
The [W16TEST control](../testing/display.md#win16-generic-thunk-results)
also checks this on a later call, after W16HOST initialization.

`UTRegister`/`UTUnRegister` (universal thunks) are Win32s only:
WinDirect uses them when `GetVersion` reports a major version below 4,
which ours never does. On SE `UTRegister` returns 0 and clears the
caller's thunk; ours does the same.

`MapHModuleLS`, `MapHModuleSL`, `MapHInstLS`, `MapHInstSL` and the `_PN`
forms turn module handles between 32-bit and 16-bit code
(`w32/kernel32/thunk16.c`). The `MapHInst` calls take and return EAX. The
program's own module becomes its 16-bit instance and back; 0 stands for
the program itself, but a `_PN` call passes 0 through. A small unknown
value stays as it is in the `LS` direction and gives 0 in the `SL` one.

## 3. Win16 entry points of a thunked DLL

Ordinals follow Wine's spec files. Only what thunked DLLs were seen to
import is provided; a missing one is logged as "X.n not provided" when
the DLL is loaded.

**KERNEL**: as for display drivers, plus `GetCurrentTask` (36, the
selector of a task database, one per thread, below), `LoadLibrary` (95) also finding
built-in modules by file name (`WIN87EM.DLL`), `DOS3Call` (102, the same
service as INT 21h below; Rendition's CSTHUNK.DLL tests its carry flag).

A task handle is the selector of a task database, and drivers read it:
S3's Savage4 driver (`S3_8.DRV`) looks at the running program's name to
adapt to it. Ours is 200h bytes, zero except for the handle itself (0Ch),
the expected Windows version (20h, 040Ah), the module name (0F2h, 8
characters padded with zeros) and `TD` (0FAh). The name is the Win16
program's module name, for a Win32 program its file name without the
extension, in upper case. W16DLG's `ApiTest` checks the name and `TD`.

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

Also `ThunkConnect16` (651, section 6), and for `W95INF16.DLL`:
`_wsprintf` (420, C calling convention: the caller pops; `%[-][#][0]
[width][.precision][l]` and `c d i u x X s`, `s` a far pointer, `l` for
32-bit numbers, at most 1024 characters), `wvsprintf` (421), `lstrcmpi`
(471), `AnsiNext` (472), `AnsiPrev` (473; single-byte character sets).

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
  W16HOST makes the call when another process takes the Win16 lock than
  the last time, so a program that only draws through the desktop's
  display driver is registered too. The kernel also uses the
  registration to give INT 2Fh hooks [16-bit frames](win16-display.md).
- The handler (a stub in W16HOST's thunk segment, returning with IRETD)
  serves the call with the process's Win32 KERNEL32 functions and sets
  the carry flag in the frame:

| AH | served as |
|----|-----------|
| 0Eh, 19h, 3Bh, 47h | current drive and directory (`SetCurrentDirectory`, `GetCurrentDirectory`); 3Bh to another drive leaves the current drive alone, 47h gives 8.3 names |
| 1Ah, 2Fh | the caller's DTA, kept as a 16:16 pointer |
| 25h, 35h | protected-mode vectors (DPMI 0205h, 0204h) |
| 2Ah, 2Ch | date and time (`GetLocalTime`) |
| 30h | version 7.10, as Windows 98 |
| 36h | free space (`GetDiskFreeSpace`) |
| 39h, 3Ah, 41h, 43h, 56h | directories, delete, attributes, rename |
| 3Ch, 3Dh, 5Bh, 6Ch | create / open with DOS's access and sharing modes: a Win32 file; DOS handles 5-19 name them (a 16-bit C runtime keeps handles under 20) |
| 3Eh, 3Fh, 40h, 42h, 45h, 68h, 6Ah | close, read, write (0 bytes: truncate), seek, duplicate, commit |
| 57h | the [times of an open file](lfn.md#the-times-of-an-open-file) |
| 44h | IOCTL: device information (handles 0-4 are character devices, files are on the current drive), status, "not removable" |
| 4Eh, 4Fh | find first / next: `FindFirstFile`, the search kept in the DTA's reserved bytes (our choice); 8.3 names |
| 51h, 62h | a PSP selector (256 bytes, `INT 20h` at 0) |
| 59h | the last error |
| 48h-4Ah | DOS memory: refused (error 8 / 9) |
| 4Ch | refused and logged: a DLL does not end the program |
| 71h | [long file names](#41-long-file-names) |

KERNEL's file functions (`_lopen`, `_lcreat`, `OpenFile`, `_lread`,
`_hread`, `_lwrite`, `_hwrite`, `_llseek`, `_lclose`) and LZEXPAND's
use the same DOS handles 5-19: a 16-bit C runtime mixes them with its
own INT 21h calls and checks a handle against its table of 20 (an
InstallShield 5 `SETUP.EXE` asks `filelength` of an `OpenFile` handle).
`_lread`, `_hread` and the writes are cut to the end of the buffer's
selector (Windows would fault there; the memory past a block may be
another program's).

Writes to handles 0-4 go to the host's log; reads from them return 0
bytes. Other functions without pointers go to DOS as they are (DPMI
0300h); the rest are refused with error 1 and logged. Win32 error codes
up to 58h equal DOS's; others become 5 (access denied).

Names are in the DOS code page on both ways, as on Windows 98 (the
functions of KERNEL, `_lopen` and the others, take the ANSI one;
`OpenFile` leaves its path in capitals and the DOS code page in
`szPathName`).

### 4.1 Long file names

INT 21h AX=71xxh of 16-bit code, also through `DOS3Call`: `w16/lfn16.c`.
The calls, their registers and records are those of [lfn.md](lfn.md);
they work on the process's Win32 files, so on every drive Win32 has,
floppies included. Open files are the same DOS handles 5-19. Setting
times and the SUBST calls go to the kernel's functions (`kernel/lfn.c`)
with the name in DOS memory.

LFNPROBE (`tools/lfnprobe/`, a Win16 program) makes 378 calls;
`lfnref.h` has what Windows 98 SE answered on 2026-12-25 (QEMU, FAT32)
and W16TEST check 141 compares ours. What SE does beyond the documentation:

- A `\` or `/` behind a name gives error 3 everywhere but in 713Bh and
  7160h, which keeps it.
- Wildcards where one name is meant: error 3 for 7139h, 713Ah and 713Bh, 2 for
  716Ch, 7141h (SI=0), 7143h, 7156h and 7160h (CL 1 and 2). A drive that is
  not there: 2 for 716Ch, 7156h and 7160h, 0Fh for 71A0h, 7147h and 71AAh,
  else 3. An empty name: 2 for 716Ch, else 3.
- 716Ch: DL is checked first: a low digit above 2, a high one above 1
  or both 0 give error 1. Access modes 3 and 4 read, 5-7 and sharing
  modes 5-7 give 0Ch. A sharing conflict is error 5. Attribute bits
  other than read-only, hidden, system and archive for a new file: 5 (3 for the label).
- 7143h: BL=1 refuses the same bits with 5; BL=2 is what the file takes
  on the disk, whole clusters (an empty file and the root 0, a directory one);
  times can be set on read-only files and directories, not on the root;
  a date or time that does not exist and SI above 199: 5.
- 714Eh and 714Fh: SI above 1 gives 12h. An unknown handle is 12h for
  714Fh and 6 for 71A1h. 71A6h answers an unknown one with 7100h.
- 7160h: CL=0 puts the directories in capitals and leaves the last name
  as it was given; a missing file is error 3 for CL 1 and 2; a device is
  `C:/NUL`.
- 71A8h: the low digit of DL is the name's code page, the high one the
  result's (0 ANSI, 1 DOS).
- 71A9h: error 1.

Where win98rw answers otherwise (26 lines):

- 71A8h with DH=1 ends the name with a zero byte, as documented. SE does
  not, and puts `_` behind some names.
- SE gives a file that is renamed twice within seconds its earlier
  long name back (`Mixed.Txt` to `MIXED.TXT` stays `Mixed.Txt`); with
  Win32's `MoveFile` too. We do not.
- KERNEL's `OpenFile` takes long names. SE cuts them to 8.3 and does not
  find the file (`_lopen` and `_lcreat` take them on both).
- AH=47h for a SUBST drive gives the path on that drive, SE the one on
  the real drive.
- 71A2h-71A5h and 71ABh, which are not documented: AX=7100h.

71A6h gives the three times of [`GetFileTime`](../testing/win32.md#the-times-of-a-file).
Limit: on drives of file system drivers only files that can be written to
get new times.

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

## 6. Thunk compiler flat thunks

The thunk compiler makes a pair of DLLs from one thunk script: a Win32
DLL whose `DllMain` calls `ThunkConnect32`, and a 16-bit DLL whose
`DllEntryPoint` calls `ThunkConnect16`. Each half has a thunk data
block; the names of both are in the script (`<name>_ThunkData32`,
`<name>_ThunkData16`), and the 16-bit one is an exported name of the
16-bit DLL. Both directions are provided: 32 -> 16 ("LS", the 32-bit
side calls; 6.1-6.4) and 16 -> 32 ("SL", the 16-bit side calls; 6.5).

### 6.1 Thunk data

All little-endian, offsets in bytes:

| block | offset | field |
|---|---:|---|
| both | 0 | `char magic[4]`: `"LS01"` (32 -> 16) or `"SL01"` (16 -> 32) |
| both | 4 | `DWORD checksum`: the same in both halves of a pair |
| 16-bit (LS) | 8 | `SEGPTR targetTable`: 16:16 address of the table of 16:16 targets, one per thunked function |
| 16-bit (LS) | 0Ch | `DWORD firstTime` |
| 32-bit (LS) | 8 | `DWORD *targetTable`: written by `ThunkConnect32` |
| 32-bit (LS) | 0Ch | `char lateBinding[4]` |
| 32-bit (LS) | 10h | `DWORD flags`, then two reserved dwords |
| 32-bit (LS) | 1Ch | `DWORD offsetQTThunk`: where the QT_Thunk stub goes, from the start of the block |
| 32-bit (LS) | 20h | `DWORD offsetFTProlog`: where the FT_Prolog stub goes |

### 6.2 ThunkConnect32

`BOOL ThunkConnect32(LPVOID td32, LPSTR thunkData16Name, LPSTR dll16,
LPSTR dll32, HINSTANCE hinst32, DWORD reason)`, stdcall, exported by
name. On `DLL_PROCESS_ATTACH`:

1. The magic must be `"LS01"` or `"SL01"`, else failure (0).
2. `LoadLibrary16(dll16)`; failure below 32. If `dll16` has no path and
   is not found, it is also looked for in `hinst32`'s directory (our
   choice: installers unpack both halves into one temporary directory,
   which need not be the current one).
3. `GetProcAddress16(h, thunkData16Name)` and that address as a flat
   pointer is the 16-bit block; its magic and checksum must equal the
   32-bit block's.
4. `td32->targetTable = MapSL(td16->targetTable)`.
5. At `td32 + offsetQTThunk`, 32 bytes:
   `33 C9` (xor ecx,ecx), `8A 4D FC` (mov cl,[ebp-4]),
   `8B 14 8D <targetTable>` (mov edx,[ecx*4+targetTable]),
   `B8 <QT_Thunk>` (mov eax,QT_Thunk), `FF E0` (jmp eax), the rest `CC`.
6. At `td32 + offsetFTProlog`: `0F B6 D1` (movzx edx,cl),
   `8B 14 95 <targetTable>` (mov edx,[edx*4+targetTable]),
   `68 <FT_Prolog>` (push), `C3` (ret: on to FT_Prolog).
7. Success (1).

Other reasons succeed and do nothing.

`ThunkConnect16(LPSTR dll16, LPSTR dll32, HINSTANCE16, DWORD reason,
LPVOID td16, LPSTR thunkData32Name, WORD cs)` (KERNEL.651, Pascal):
for `"LS01"` there is nothing to do: 1. `"SL01"`: section 6.5. Another
magic: 0.

### 6.3 DllEntryPoint

After `LibMain`, a 16-bit DLL whose NE header asks for Windows 4.0 or
later (offset 3Eh) and exports `DllEntryPoint` gets
`DllEntryPoint(DWORD reason = 1, WORD hinst, WORD ds, WORD heapSize,
DWORD reserved1 = 0, WORD reserved2 = 0)` (Pascal). Its result does not
stop the load (our choice).

### 6.4 The 32-bit side's calls

A thunked function without pointer conversion puts its target number in
`[EBP-4]` of a frame with 40h bytes below EBP, pushes the 16-bit
arguments and calls the QT_Thunk stub: `QT_Thunk` as in section 2.

One that converts arguments loads CL = target number (CX bits 8-9
flags, bits 10-15 the number of dword arguments) and calls the
FT_Prolog stub (EDX = the 16:16 target):

- `FT_Prolog` makes the frame: `push ebp; mov ebp, esp` as the caller's
  own, 64 bytes below EBP zeroed except `[EBP-4]` EBX, `[EBP-8]` ESI,
  `[EBP-12]` EDI, `[EBP-16]` ECX, `[EBP-48]` EAX, `[EBP-52]` EDX (the
  target); `[EBP-20]` is the pointer map. ESP = EBP - 64. Other
  registers are kept.
- The thunk code pushes the 16-bit arguments and sets the map, then
  calls `FT_Thunk`: the argument bytes are those from above its return
  address up to `EBP - 64` (at most 128). For each bit i of the map, the
  dword at argument offset 4i is a flat pointer into these bytes and is
  replaced by a 16:16 pointer to the same place in the copy on the
  16-bit stack. The target is called; the bytes it leaves are copied
  back. EAX = DX:AX, EDX = DX, ECX as the 16-bit code left it; ESP moves
  past the argument bytes (the 16-bit routine popped them).
- The thunk code puts the result in EBX and jumps to `FT_ExitNN`
  (NN = 0, 4, ..., 56): EAX = EBX, EBX/ESI/EDI back from the frame,
  `leave`, `ret NN`.

Pointer arguments outside the argument bytes are mapped with:

- `SMapLS`: EAX = flat pointer -> EAX = EDX = a 16:16 alias (a value
  below 10000h is no pointer: EAX stays, EDX = 0). `SUnMapLS` frees the
  alias in EAX. Both keep the other registers.
  `UnMapLS`, which it uses, frees only what `MapLS` made: a 32-bit
  display driver of ATI passes it a selector of its 16-bit half and goes
  on using that.
- `SMapLS_IP_EBP_n` (n = 8, 12, ..., 40): the dword at `[EBP+n]` (an
  argument of the thunk's caller) replaced by its alias, also in EAX and
  EDX. `SUnMapLS_IP_EBP_n`: the alias at `[EBP+n]` freed and the slot
  zeroed; all registers kept.

### 6.5 16 -> 32 ("SL01")

The 16-bit DLL exports the thunked functions and calls a 32-bit DLL of
its own: in the driver pack 13 16-bit files do (display drivers of
Trident and MediaGX, the DirectDraw/Direct3D 16-bit halves of 3dfx,
3Dlabs and Intel 740, Rendition's `CSTHUNK.DLL` for `CSVERITE.DLL`, two
sound drivers' helpers). Sources: Wine's `dlls/krnl386.exe16/thunk.c`
(`ThunkConnect16`, `ThunkConnect32`, `C16ThkSL01`, the thunk data
structures) and `tools/winebuild/relay.c` (`CallFrom16Thunk`: the
registers the 32-bit target gets), read as descriptions; checked
against Rendition's `CSTHUNK.DLL` and `CSVERITE.DLL` (third-party code,
read for their side of the interface).

**Thunk data.** 16-bit block (`<name>_ThunkData16`, exported):

| offset | field |
|---:|---|
| 0 | `"SL01"`, then the checksum (as 6.1) |
| 8 | `DWORD flags1` |
| 10h | `DWORD fpData`: 0 in the file; the system's connection (a flat pointer) once `ThunkConnect16` ran |
| 14h | `SEGPTR spData` |
| 1Ch | `char lateBinding[4]` |
| 20h | `DWORD flags2`: bit 31 = load the 32-bit DLL in `ThunkConnect16` |
| 28h | `SEGPTR apiDatabase`: per target two dwords, the argument bytes and the value returned when the target cannot be reached |

32-bit block (`<name>_ThunkData32`): magic and checksum, at 0Ch `DWORD
data` (the connection, written by `ThunkConnect32`), at 10h the late
binding characters, at 20h `LONG offsetTargetTable`. The table of the
targets' flat addresses is at the address of the *name* passed to
`ThunkConnect32` (`thunkData16Name`, a string in the 32-bit DLL) plus
`offsetTargetTable`: the thunk compiler puts the table right before
that string, so the offset is negative (`CSVERITE.DLL`: -9Ch, 39
targets).

**The 16-bit side's code**, as the thunk compiler makes it: every
exported function is `mov cx, n*4; jmp stub`, `stub` a 32-byte
buffer in the code segment that first holds a jump to code that loads
`EDX` = 16:16 address of the 16-bit block, `EAX` = 16:16 address of
`stub` and jumps (far `JMP`, not a call) to `C16ThkSL01` (KERNEL.631).
So `C16ThkSL01` starts with the stack of the call to the exported
function: its far return address, then its Pascal arguments.

**`ThunkConnect16`, "SL01", `DLL_PROCESS_ATTACH`:** if `fpData` is 0,
make the connection (our layout, `struct sl_conn`: the first dword is the target table's
flat address, 0 until connected, then the 32-bit DLL's base at that time,
the number of processes connected and the last one's id; then what `C16ThkSL01` needs: the API
database, the 32-bit DLL's name) and store its flat address in
`fpData`. The 16-bit DLL and its data belong to all processes, so the
connection is in memory they share. A process whose copy of the 32-bit DLL
is at another base gets the table moved by the difference. If `flags2` bit 31 is set and the targets are not known yet,
`LoadLibraryA(dll32)`: its `DllMain` calls `ThunkConnect32`. Returns 1.
Other reasons: 1.

**`ThunkConnect32`, "SL01":** on `DLL_PROCESS_ATTACH`, load the 16-bit
DLL and find its block as for "LS01" (6.2 steps 2-3); its `fpData` must
not be 0 (else failure: `ThunkConnect16` has not run); the connection's
target table = `thunkData16Name + offsetTargetTable`;
`td32->data = fpData`; 1. `DLL_PROCESS_DETACH`: when no other process
is connected, the connection's table
becomes 0 again (calls from 16-bit code fail from then on, our choice);
1. The connection remembers the last four addresses of the table. `CSVERITE.DLL`'s own stubs keep the
address they were made with, so a call that brings an old one is looked up there and goes to the table of now, or fails with the
API database's value. Before #796 it jumped into freed memory when the last program ended on a V2200.

A 32-bit DLL that 16-bit code loads this way, with [shared writable sections](win16-display.md#dlls-with-shared-writable-sections),
stays in memory after its last process (`W98RW_KeepImage`), and the next one finds its data. The 16-bit DLL stays too and
does not set the 32-bit one up again. On SE the process that loaded the display driver never ends. W32TEST check 134.

**`C16ThkSL01`** (register based):

1. `EAX` != 0 (first call through this stub): `EDX` is the 16-bit
   block; its connection must exist. The 32 bytes at `EAX` are
   rewritten so that later calls come straight back with `EAX` = 0 and
   `EDX` = the connection: `66 33 C0` xor eax,eax, two NOPs, at 5
   `66 BA <connection>` mov edx, at 0Bh `66 EA <off32> <sel>` jmp far.
   The layout matters: `CSVERITE.DLL` replaces a stub that it finds in this
   state by its own, which loads `EAX` = its flat target table and jumps 35h bytes behind the
   address at 0Dh. Our entry has code for that at 35h. Then as 2.
2. `EAX` = 0: `EDX` = the connection, target n = `CX / 4`. If the table
   is 0, `LoadLibraryA` of the 32-bit DLL once more.
3. If target n is still not known: return to the caller with `DX:AX` =
   its error value from the API database, popping its argument bytes.
4. Else call the 32-bit target on the flat stack with `EBX` = flat
   address of the arguments - 16h (the first byte of the arguments,
   that is the last Pascal argument, at `EBX+16h`) and `EBP` pointing
   at the call's return address. The target ends with `mov esp, ebp;
   ret`, the result in `EAX` (`DX:AX` set by the target, `EDX` its high
   word as `CSVERITE.DLL` does) and in `CL` the argument bytes to pop.
   Return to the 16-bit caller with those `EAX`, `EDX`, popping `CL`
   bytes.

W16TEST checks 47-49 run a hand-made pair: `ThunkConnect16`, a call
before the 32-bit half is connected (the API database's error value),
`ThunkConnect32`, then calls through the rewritten stub. Check 48 also wants the
connection in shared memory, and 49 a stub with the table's address in it, before and after `DLL_PROCESS_DETACH`. A return may pop any even number of bytes up to 510.

## 7. What W16HOST's built-in modules give 16-bit code

Drivers' configuration pages, setup helpers and other 16-bit code run
inside W16HOST against its built-in modules (Windows 98 has the real
KRNL386, USER and GDI). Sources as above, plus the Windows 3.1 SDK
reference for VER, LZEXPAND, COMMDLG, SHELL and the 16-bit dialog
template layout, and the Windows 3.1 resource format for `VERSIONINFO`.

### 7.1 Entries W16HOST does not have

`w16/spec16.c` (generated from Wine's 16-bit `.spec` files by
`tools/w16spec.py`, see THIRD_PARTY.md) lists every entry of KERNEL,
USER, GDI, MMSYSTEM, TOOLHELP, SETUPX, VER, LZEXPAND, COMMDLG, SHELL,
KEYBOARD, SYSTEM, SOUND, DDEML, OLE2NLS and WIN87EM: ordinal, name, and
the bytes of Pascal arguments it pops (word 2, long and pointers 4;
cdecl and varargs entries pop nothing; 255 = not known).

- An import of a known module's entry that W16HOST does not implement
  gets a stub (our choice; Windows would refuse to load the module):
  the call logs `MODULE.ord Name: not implemented, returns 0` once,
  returns `DX:AX` = 0 and pops the entry's argument bytes, so the
  caller's stack stays right. An entry whose size is not known pops 0.
- `GetProcAddress` of such an entry, by ordinal or name, gives the same
  stub.
- A known module with no built-in code at all (`SYSTEM`, `SOUND`)
  loads as an empty built-in, every entry stubbed.
- `W16_CheckTables()` (an export) compares the argument sizes of the
  built-in entries with the table and logs each difference; W16TEST
  check 55 wants none.

### 7.2 The Win16 lock

Windows 98 runs all 16-bit code under one lock (Win16Mutex). Ours: a
recursive lock with an owner and a depth, taken by every 32 -> 16 call
(`W16_CallProc`, flat thunks, `W16_LoadModule`, `W16_GetProcAddress`).
Built-ins that wait (`Yield`, `WaitEvent`, `GetMessage`, `PeekMessage`,
`WaitMessage`, `MessageBox`, modal dialog boxes) release it completely
and take it back to the same depth afterwards, so that another thread
(an MMSYSTEM timer or callback, a second driver thread) can run 16-bit
code meanwhile. All threads share the one 16-bit stack: a call made
while another thread waits inside 16-bit code goes below that thread's
frame.

KERNEL32 exports the lock without names, for the 32-bit halves of display
drivers (S3's `S3HAL95.DLL`, Matrox's `g200dd32.dll`, Trident's
`tridicdp.dll`). The ordinals and arguments are in Wine's
`kernel32.spec`; what they do was measured on SE with APIPROBE's group
`levels`:

| Ordinal | Call | Does |
|---|---|---|
| 93 | `GetpWin16Lock(void **lock)` | gives the lock |
| 94, 95 | `_CheckNotSysLevel(lock)`, `_ConfirmSysLevel(lock)` | nothing (checks of the debugging Windows) |
| 96 | `_ConfirmWin16Lock()` | how often this thread holds the Win16 lock |
| 97, 98 | `_EnterSysLevel(lock)`, `_LeaveSysLevel(lock)` | take and leave it; the same thread may take it again, another one waits |

Ours give W16HOST's lock (`W16_SysLock`). While a driver holds it no
16-bit code of another thread runs; our 32-bit USER32 and GDI32 do not
take it, so drawing goes on (on SE it waits). The other ordinals up to
122 are kept free: a program that imports one gets the loader's report of
a missing function.

### 7.3 Windows and messages

- Window handles, GDI objects and menus reach 16-bit code as 16-bit
  handles from one table (4096 entries, our choice); `DestroyWindow`,
  `DeleteObject` and `DeleteDC` free theirs.
- A 16-bit window procedure (`RegisterClass`, `SetWindowLong`
  `GWL_WNDPROC`, `CreateDialog*`) is called through a 32-bit thunk.
  Messages are repacked both ways as Win16 sends them: `WM_COMMAND`
  (`wParam` = id, `lParam` = hwnd low, notification high), `WM_CTLCOLOR`
  (0019h, the control type in `lParam`'s high word), scroll and menu
  messages, `WM_CREATE`/`WM_NCCREATE` with a `CREATESTRUCT` of 16-bit
  fields, `WM_GETMINMAXINFO`, `WM_DRAWITEM`, `WM_MEASUREITEM`,
  `WM_SETTEXT`/`WM_GETTEXT` with 16:16 strings.
- Standard control messages have Win16 numbers counted from `WM_USER`:
  edit 0400h+ (32-bit 00B0h+), button 0400h+ (00F0h+), static (0170h+),
  combo box (0140h+), list box (0180h+). `SendMessage` and
  `SendDlgItemMessage` turn them into the 32-bit ones; string
  arguments of the add/insert/find/get-text messages are 16:16
  pointers, turned into flat pointers for the call.
- A 32-bit window procedure handed to 16-bit code (`GetWindowLong`
  `GWL_WNDPROC` of a system control) is a handle `FFFF:n`;
  `CallWindowProc` with it calls the 32-bit procedure with the message
  translated.
- Dialog boxes (`DialogBox`, `DialogBoxParam`, `CreateDialog*`, the
  `*Indirect*` forms): the 16-bit template (`DLGTEMPLATE` with byte item
  count, 8-bit names, items with byte class codes 80h-85h or a class
  name, the font when `DS_SETFONT`) is rebuilt as a 32-bit one; the
  16-bit dialog procedure gets `WM_INITDIALOG` with its `lParam`.
  Modal loops release the Win16 lock.

### 7.4 Small modules

- **VER**: `GetFileVersionInfoSize`, `GetFileVersionInfo` read the
  `RT_VERSION` (10h) resource of an NE file directly, a PE file through
  `VERSION.DLL`. `VerQueryValue` walks a 16-bit block (each node: size
  word, value size word, key, padding to 4 bytes, value, padding to 4,
  children) and returns a 16:16 pointer in the caller's block.
  For PE resources, both versions of `VerQueryValue` in `VERSION.DLL`
  round the offsets of values, children and siblings up to multiples
  of four within the resource. Moving the block by two bytes moves
  all these fields by two bytes. A [display driver](win16-display.md#display-version-query)
  uses such a buffer through VER.
- **LZEXPAND**: `LZOpenFile`, `LZInit`, `LZRead`, `LZSeek`, `LZCopy`,
  `CopyLZFile`, `GetExpandedName`, `LZClose`, `LZStart`, `LZDone`; an
  SZDD file is expanded whole when opened ([szdd.md](szdd.md)); LZ
  handles count from 400h (our choice).
- **SHELL**: the `Reg*` entries 1-7 (KERNEL's registry functions) and
  `ShellExecute`. **OLE2NLS**: locale and string type functions 1-5.
  **KEYBOARD**: `ToAscii`, `AnsiToOem`, `OemToAnsi`, `MapVirtualKey`,
  `OemKeyScan`, `VkKeyScan`. **COMMDLG**: `GetOpenFileName`,
  `GetSaveFileName` (`OPENFILENAME` converted), `CommDlgExtendedError`.
  **COMMCTRL**: `InitCommonControls`, and the property sheet pages of
  section 9.
- **MMSYSTEM**: MIDI out and in (open, close, short messages, reset,
  caps, error text; `midiOutMessage`/`midiInMessage` without pointer
  parameters), `timeSetEvent`/`timeKillEvent` with 16-bit callbacks (run
  on the timer thread under the Win16 lock), `timeBeginPeriod`,
  `timeEndPeriod`, `timeGetDevCaps`, `timeGetSystemTime`, `mciSendString`,
  `mciGetErrorString`, `mixerOpen` (window callbacks; a 16-bit callback
  function is refused with `MMSYSERR_INVALFLAG`), `mixerClose`.
  `mciSendCommand` (701, the 16-bit parameter blocks converted by command),
  `mciGetDeviceID` (703) and `mciExecute` (712) are in `mci16.c`. W16TEST
  check 127 opens a wave device, asks for its capabilities and closes it.
- **For Delphi 1 programs** (Tomb Raider II's `INTRO.EXE`), W16TEST check
  127 too: KERNEL `AccessResource` (64) and `SetHandleCount` (199), USER
  `EnumWindows` (54) and `DestroyCursor` (458), GDI `EnumFonts` (70) and
  `EnumFontFamilies` (330) with 16-bit callbacks.
- **USER, installable drivers**: `OpenDriver(name, section, lParam)`
  looks the name up in SYSTEM.INI's section (default `[drivers]`; the
  value is a file and optional arguments) or takes it as a file, loads it
  as `LoadLibrary` does and calls its `DriverProc`: the module's first
  open sends `DRV_LOAD` (0: the open fails) and `DRV_ENABLE`, every open
  `DRV_OPEN` with the arguments as a 16:16 string in lParam1 and lParam in
  lParam2; its answer is the instance's id (0: the open fails), passed as
  the first argument of every later call. `SendDriverMessage` calls
  `DriverProc(id, hdrvr, msg, l1, l2)`; `CloseDriver` sends `DRV_CLOSE`
  and returns its answer, then for the module's last instance
  `DRV_DISABLE` and `DRV_FREE`. Driver handles count from 4000h (our
  choice). `GetDriverModuleHandle` gives the module's handle.
- **USER, the rest for installers**: the `RECT16` helpers (`SetRectEmpty`,
  `CopyRect`, `IsRectEmpty`, `OffsetRect`, `InflateRect`, `IntersectRect`,
  `UnionRect`, `SubtractRect`, `FrameRect`, `InvertRect`,
  `DrawFocusRect`), `MapWindowPoints`, properties, capture,
  `SetWindowWord`, `IsChar*`, `DefHookProc` (as `CallNextHookEx`), and
  `ExitWindowsExec`: Windows 98 leaves Windows to run the program and
  starts again without the caller; here the program runs in a DOS window
  while the caller waits, then the caller's process ends.
- **GDI**: `GetTextExtentPoint`, `CreateFont` (its BYTE arguments are
  words on the stack), `MulDiv` (rounded half away from zero, -32768 when
  the divisor is 0 or the result is out of range), palettes (system
  entries, entries, nearest index), DIB functions (`StretchDIBits`,
  `SetDIBitsToDevice`, `Get/SetDIBits`, `Get/SetBitmapBits`), region
  helpers, arcs, pies, chords, rounded rectangles, flood fills,
  `GetCharWidth` (16-bit widths), modes (`ROP2`, fill mode, text align,
  character extra).
- **KERNEL (Windows 95)**: `CreateDirectory`, `RemoveDirectory`,
  `DeleteFile`, `FindFirstFile`/`FindNextFile`/`FindClose` (the
  `WIN32_FIND_DATA` layout is the same; the handle is a 16-bit one, FFFFh
  for none), `GetTempDrive` (AL the drive letter, AH ':'),
  `GetTempFileName` (bit 80h of the drive: that drive's root), `IsTask`
  (true for the task handle of a thread that runs).
  **KEYBOARD**: `GetKeyboardType`, `ScreenSwitchEnable` (nothing to keep).

### 7.5 Test

`tests/w16dlg/` is a 16-bit DLL in C, built with Open Watcom
(`scripts/ow.sh`). W16TEST checks 56-59 load it and call `DlgTest` (a
dialog from its own template: item text, check box, combo box, list
box, edit numbers, a posted `WM_COMMAND`), `DrawTest` (brushes, a memory
DC, bitmap, pixels) and `MiscTest` (`GlobalWire`, `MakeProcInstance`,
`AnsiUpper`, `GetDriveType`, a stubbed entry, VER on its own file, an
SZDD file through LZEXPAND, a periodic MMSYSTEM timer). Check 67 calls
`ApiTest`: rectangles, `GetTextExtentPoint`, `MulDiv`, `IsTask`, Windows
95's file functions and `W16MID.DRV` through `OpenDriver`,
`SendDriverMessage` (`DRV_USER` answers with the id it got) and
`CloseDriver`.

Checks 107-113 are DDE ([dde.md](dde.md), "16-bit programs") with the
16-bit program `W16APP.EXE dde`: it is a client of W16TEST's DDEML
server by `WM_DDE_*` messages and through Win16's DDEML (a request, a
poke, an execute each), then W16TEST is a client of its 16-bit DDEML
server and of its window that answers the messages itself. `SHELL /T`
(failure 45) starts `W16APP.EXE progman`, which asks the shell's
Program Manager server for a group by messages.

### 7.6 Generic thunk return values

A standalone 386 Win16 NE program ran on Windows 98 SE and on
win98rw at 488bd3d under 86Box. Both guests ran the same executable
(SHA-256 `24A99B32730E73E28E9BE3B0E91BC8B1BDC8FE2672FB8E1C33AED3EC4E38BF8A`).
It imported KERNEL by ordinal and set EAX to A55A1234h and EDX to
5AA54321h immediately before each far call. It saved both registers
before making another call. The module handle used in subsequent
calls came from DX:AX. The test never called the resolved procedure.

| KERNEL call in order | SE EAX | SE EDX | win98rw EAX | win98rw EDX |
| --- | --- | --- | --- | --- |
| 513 LoadLibraryEx32W, KERNEL32.DLL, file and flags zero | BFF70000 | 0000BFF7 | A55A0000 | 5AA5BFF7 |
| 515 GetProcAddress32W, GetTickCount | BFF76A38 | 6A38BFF7 | A55A217E | 5AA5BFF7 |
| 515 GetProcAddress32W, NonexistentW98RWProcedure | 00000000 | 00000000 | A55A0000 | 5AA50000 |
| 516 GetVDMPointer32W, pointer to the module name, mode 1 | A55A6120 | 5AA58034 | A55AED80 | 5AA5B818 |
| 514 FreeLibrary32W, same handle | 00000001 | 8161B988 | A55A0001 | 5AA50000 |

The numbers are hexadecimal observations from one run. Addresses
vary. For 513 and 515 the 32-bit result in EAX must also be available
in DX:AX. A missing export clears all of EAX and DX. The upper half
of EDX is outside this check. The success result of 514 was one in
EAX. Do not infer a DWORD return in DX:AX for 514. The 516 control
returned a pointer in DX:AX while keeping the input high word of EAX.
Changing all Win16 returns together would break this control.

The [ATI BASE driver](ati-base.md#where-win98rw-stops) is one client
that depends on a full EAX result. The observations above can be
repeated without loading a display driver in the test program.

With the three KERNEL entries corrected, the same NE executable on
win98rw returned BFF70000h for the load, BFF7217Eh for GetTickCount,
zero for the missing export and one for FreeLibrary32W in EAX.
DX:AX agreed with EAX on the load and both lookups. The pointer
control kept A55Ah in the upper half of EAX. The regular
[W16TEST checks](../testing/display.md#win16-generic-thunk-results) use
QT_Thunk as the successful lookup and compare the result with the
Win32 address in the current process.

## 8. Win16 tasks (16-bit Windows programs)

Sources as above, plus Pietrek and Schulman on how KERNEL starts a task
(`InitTask`, the PSP, the instance data at the start of the automatic
data segment) and the Windows 3.1 SDK on `WinMain`.

- **Who runs it.** `CreateProcess` (and `WinExec`, `ShellExecute`,
  which use it) of an NE file that is not a DLL starts `W16RUN.EXE "path"
  tail` from the Windows folder. W16RUN calls `W16_RunTask(path, tail,
  nCmdShow)` in W16HOST. One task per process, so `hPrevInstance` is
  always 0 (our choice; Windows 98 runs every task in one shared Win16
  space).
- **Loading.** The module loads like a DLL (segments, relocations,
  imports). The automatic data segment holds data, local heap and stack
  (NE header sizes). The exported functions' `MOV AX,DS / NOP` prologues
  get `MOV AX,<DGROUP>` as in a DLL, since there is one instance.
  A program always gets its own copy of the module, also while (or after)
  another one of the same module name runs; both InstallShield 3 setups
  of two products are `SETUP`. By name a process finds its own program
  first. What a task had is freed when the next task starts after its
  process ended. (Our choice, as one task per process is.)
- **PSP.** A 256-byte selector: `INT 20h` at 0, the environment selector
  at 2Ch, the length of the command tail at 80h, the tail from 81h
  without a leading blank and ended by a 0 (our choice: C start-up code
  takes `ES:BX` as a C string).
- **Environment.** The process's `NAME=value` strings, an empty string,
  the word 1 and the program's path, as DOS has it.
  `GetDOSEnvironment` returns it.
- **Start.** `CS:IP` and `SS:SP` from the NE header (SP 0: the end of the
  automatic data segment). AX = 0, BX = stack size, CX = heap size,
  DI = instance (the data segment), SI = 0, DS = DGROUP, ES = PSP, BP = 0.
  The task runs on its own stack. Calls it makes into W16HOST, and calls
  back into it (window procedures), stay on that stack.
- **`InitTask` (KERNEL.91, register based).** Returns AX = 1, BX = 81h,
  CX = stack size, DX = nCmdShow, SI = 0, DI = instance, ES = PSP. It
  writes the instance data's stack fields: 0Ah top (lowest address),
  0Ch the SP it was called with, 0Eh bottom (the initial SP).
- **End.** `INT 21h AH=4Ch` from the task ends the process with AL as its
  exit code; if the entry point returns, AX is the code.
- **INT 21h** of 16-bit code goes to W16HOST through a stub that each
  process registers for its own address space (kernel vendor call 31Eh),
  so it is registered again by `W16_Init` and `W16_RunTask` in every
  process.
- **Threads.** W16HOST is shared by all processes. Its saved FS and GS
  (the TEB of the thread that called into 16-bit code) are saved and
  restored with each 32 -> 16 call, so a call back from 16-bit code
  runs as the thread that made it.
- **Flat calls with another FS.** A 16-bit driver may run USE32 code on
  flat selectors its VxD allocated and call 32-bit DLLs directly, with
  FS = its flat data selector (EXTRA's `ATI2DRAG.DRV` through
  `ATI2CQAG.DLL`, which calls `CreateFileA`). Windows 98's KERNEL32
  serves such calls. Ours finds the thread by FS while FS is a TEB
  selector (limit of a TEB), else by the kernel's id of the running
  thread (vendor call 313h). W32TEST check 143 calls KERNEL32 with FS =
  DS.
- **Messages passed on.** When a 16-bit window procedure gets a message
  whose structure W16HOST copied to 16 bits (`WM_CREATE`, `WM_NCCREATE`,
  `WM_GETMINMAXINFO`, `WM_DRAWITEM`, `WM_MEASUREITEM`) and hands the same
  pointer to `DefWindowProc`, `DefDlgProc` or `CallWindowProc`, the
  original 32-bit structure is passed. The system's changes to
  `MINMAXINFO` are copied back to the 16-bit copy.

W16TEST checks 60-61 start `W16APP.EXE` (`tests/w16app/`, C, Open
Watcom) with `CreateProcess`. It checks its command line, module name,
local heap and environment, registers a class, creates a window, sends
it a message, runs a message loop and ends with exit code 42. Checks
124-126 run two copies of it from two directories at once, twice.

## 9. Device property pages

A device's driver can bring pages for its Properties sheet (Windows 98's
device manager): the driver key below
`HKLM\System\CurrentControlSet\Services\Class` has
`EnumPropPages = "file,function"`, as the sound INFs of the driver pack
write it (`HKR,,EnumPropPages,,"essolo.drv,DrvEnumPropPages"`).

Sources: the Windows 95 DDK's "Custom Property Page Providers" (the
provider exports `EnumPropPages(LPDEVICE_INFO, LPFNADDPROPSHEETPAGE,
LPARAM)`, returns TRUE to show the sheet, makes pages with
`CreatePropertySheetPage` and hands each to the add-page function with
the `LPARAM` it got; a page that needs a restart sets `DI_NEEDRESTART` /
`DI_NEEDREBOOT` in the `DEVICE_INFO`'s `Flags`); the Win32 SDK's property
sheet reference (`PROPSHEETPAGE`, `PSN_*`, `PSM_*`, `PSPCB_*`).

- **16-bit `PROPSHEETPAGE`** (38 bytes): the SDK's fields in its order with
  Win16 sizes (our reading): `dwSize` 0, `dwFlags` 4, `hInstance` 8 (a
  WORD), `pszTemplate`/`pResource` 10, `hIcon`/`pszIcon` 14, `pszTitle`
  18, `pfnDlgProc` 22, `lParam` 26, `pfnCallback` 30, `pcRefParent` 34.
  `dwSize` from 34 (no `pcRefParent`) up is taken.
- **COMMCTRL 160 `CreatePropertySheetPage(LPCPROPSHEETPAGE)`** copies the
  page into a block of its own; the `HPROPSHEETPAGE` is its 16:16
  address (a far pointer, as in the 16-bit headers). `PSP_USEREFPARENT`
  counts `*pcRefParent` up. **161 `DestroyPropertySheetPage`** calls the
  callback with `PSPCB_RELEASE` (1), counts down and frees. SETUPX 375/376
  `SUCreatePropertySheetPage` / `SUDestroyPropertySheetPage` are the same
  as 160/161.
- **Provider calls.** `W16_EnumPropPages(provider, Enum key, class,
  description, pages, max, &cookie)` (a W16HOST export) loads the
  provider's file (as named, else from `SYSTEM` and the Windows
  directory), makes a `DEVICE_INFO` for the device (`szRegSubkey`
  `Enum\<key>`; [setupx.md](setupx.md) section 5.1) and calls the
  function with it and with a private COMMCTRL entry (ordinal 900, our
  choice) as `AddPropSheetPageProc(HPROPSHEETPAGE, LPARAM)`. A FALSE
  answer drops the pages. `W16_PropPagesDone(cookie)` gives the
  `DEVICE_INFO`'s `Flags` back after the sheet and frees it.
- **The pages in a 32-bit sheet.** Each 16-bit page becomes a page of our
  COMCTL32 (`PSP_DLGINDIRECT`): its template (the module's `RT_DIALOG`
  resource, or `pResource` with `PSP_DLGINDIRECT`) made 32-bit as for
  16-bit dialogs (section 7.3), the title from `pszTitle` with
  `PSP_USETITLE` (a resource id: the template's caption). Its dialog
  procedure passes messages on from `WM_INITDIALOG`, whose `lParam` is
  the 16-bit `PROPSHEETPAGE` (so the page finds its own `lParam`, the
  `DEVICE_INFO`). `WM_NOTIFY` with a `PSN_*` code (-200 to -299) reaches
  the page as `NMHDR16 { HWND hwndFrom; UINT idFrom; UINT code }` followed
  by `PSHNOTIFY`'s `lParam`; the page answers with
  `SetWindowLong(DWL_MSGRESULT)` as in Win32. Other `WM_NOTIFY`s are not
  passed on. `PSM_*` messages from the page reach the sheet unchanged
  (window handles fit 16 bits). `PSPCB_CREATE` goes to the page's
  callback; when the sheet lets the page go, the 16-bit page is
  destroyed as by 161.
- **Several providers.** `W16_DevInfoNew(Enum key, class, description,
  &flat)` makes the device's `DEVICE_INFO` once and returns its cookie
  and its flat address (the block is in the shared arena, so the address
  is good in every process); `W16_EnumPropPagesDi(provider, cookie,
  pages, max)` runs one 16-bit provider on it; `W16_EnumPropPages` is the
  two in one. All providers of a sheet share the `DEVICE_INFO`, so the
  `Flags` they set add up.
- **Control Panel**: Drivers, **Properties** (or a double click on a
  device), and the Device Manager page (9.2) show the sheet: our General
  page (description, class, keys, driver file, providers), then the
  providers' pages: the class key's (`Services\Class\<class>`, for all
  devices of the class), then the driver key's. In each key
  `EnumPropPages` names a 16-bit provider (one that is not a 16-bit module
  is tried as a 32-bit one) and `EnumPropPages32` a 32-bit one (9.1).
  `DI_NEEDRESTART`/`DI_NEEDREBOOT` from a page shows "restart" in the
  status line.

### 9.1 32-bit providers

Windows 98 INFs write `EnumPropPages32 = "file,function"` for a Win32
provider DLL (in the pack: 3Com's `EL2000x.inf`, Win9x section
`EL2000x_Addreg`, `"EL2K_CPP.dll,NetPropPageProvider"`). No document we
found gives the Windows 98 prototype. Our reading, from the 16-bit
provider's (above) and that third-party provider's code: `BOOL WINAPI
function(info, LPFNADDPROPSHEETPAGE, LPARAM)`, stdcall, 12 bytes; the
provider makes Win32 pages with `CreatePropertySheetPageA` and passes
each to the add function with the `LPARAM`; FALSE drops its pages. That
provider does not read the first argument. We pass the flat address of
the device's 16-bit `DEVICE_INFO` (the same block the 16-bit providers
get, packed, `cbSize` 698; [setupx.md](setupx.md) section 5.1), so a
page can read the device and set `Flags`. (Windows 2000's providers get a
`SP_PROPSHEETPAGE_REQUEST` instead; a provider written only for that
finds a `cbSize` it does not expect.) The DLL is looked up as named, then
in `SYSTEM` and the Windows directory, and stays loaded until the sheet
closes.

### 9.2 Device Manager

CONTROL's **Device Manager** page (`CONTROL devices`) shows every device
of `HKLM\Enum` (bus, device id, instance) in a tree by class; a class
node is the class key's default value (its description) or the class
name; devices without a `Driver` value are under "Other devices", marked
"(no driver)". Properties (or a double click) opens the device's sheet
as above; Refresh reads the registry again.

The sheet's own pages, after Windows 98's: **General** (description,
class, keys, providers, the device status from `CM_Get_DevNode_Status`:
working, disabled, a problem code, or no node in this session, and a
"Disable in this hardware profile" box that writes `CSConfigFlags` of
`HKCC\Enum\<id>` on OK, with a restart requested),
**Driver** (the driver key's `DriverDesc`, `ProviderName`, `DriverDate`,
`InfPath`, `InfSection`, `MatchingDeviceId` and the files it names:
`Driver`, `DevLoader`, `NTMPDriver`, `PortDriver`, `MiniPort`,
`Drivers\<type>\<file>`), **Resources** (the allocated configuration
through `CFGMGR32`: [configmg.md](configmg.md) sections 3-4). **Remove**
on the page removes the driver as `DRVINST /R` does (the INF's
uninstall directives, the driver key, the device's key), or the device's
key when it has no driver, and the profile's flags.

**Update Driver** on the Driver page matches the INF against the
selected instance's HardwareID. CONTROL calls the installer only after
the sheet accepts OK. The binding is shared across profiles. CONTROL
and CONFIGMG resolve HKCC from IDConfigDB's CurrentConfig (default
0001) for the disable flag. See the
[reboot test](../testing/drivers.md#h06-driver-update-and-reboot).

W16TEST checks 65-66: `W16DLG.DLL`'s `EnumPropPages` adds one page made
with COMMCTRL 160 from its `TESTPAGE` template; the sheet presses OK by
itself; on `PSN_APPLY` the page sets `DI_NEEDRESTART` when it saw the
device's key, `PSN_SETACTIVE` and its checkbox. CONTROL /T step 10
(checks 22-25): the Device Manager tree holds the devices, and the sheet
of TESTDRV.INF's second device (its `EnumPropPages32` names
`W32PROP.DLL,DevPropPages`, a test provider) gets that provider's page,
which checks the `DEVICE_INFO` and sets `DI_NEEDRESTART` when shown.
Steps 11-13 (checks 26-35): the Sound Blaster's status, Resources
(I/O 0220-022F, IRQ 5, DMA 1) and Driver texts; a device of the test's
own disabled on its General page, then removed.

## 10. The message server and `drivers=`

`W16RUN.EXE /MSGSRV` (`w16/msgsrv16.c`, `W16_MessageServer` in W16HOST) is
one process for the whole desktop. It does for VxDs what
[vxd-services.md](vxd-services.md#21-application-time-and-posted-messages)
describes, and loads the installable drivers of SYSTEM.INI.

- **`[boot] drivers=`** holds names or paths with blanks between them;
  a name may be a key of `[drivers]`, as for `OpenDriver` (Windows 3.1
  SDK, installable drivers). Each driver is loaded and its `DriverProc`
  gets `DRV_LOAD`, then `DRV_ENABLE`, with id 0 and a handle; it is not
  opened (observed on Windows 98 SE with APPYTEST). A later `OpenDriver`
  of the same module sends `DRV_OPEN` only. `DRV_LOAD` answered with 0
  drops the driver: it is unloaded (`DllEntryPoint` with
  `DLL_PROCESS_DETACH` and `WEP` called first), and `GetModuleHandle` no
  longer finds it (observed on Windows 98 SE with APPYREF.DRV). A module
  that was loaded before stays.
- `mmsystem.dll` and `power.drv`, in every Windows 98's line, are skipped:
  MMSYSTEM is built in, and the kernel does the power management
  ([apm.md](apm.md)).
- The shell starts the server when the line names anything else, and waits
  until the drivers are loaded before it starts the programs of the
  registry's `Run` keys and `[Startup]`. There is no time limit: a driver
  may show a message box first. The desktop and the Start menu work
  meanwhile. BatteryScope's
  `BSFT16.DLL`, for example, looks for `SBS.DRV` with `GetModuleHandle`
  and does not load it; with a refused `SBS.DRV` left in
  memory it called the driver and hung, instead of saying that the driver
  is missing.
- **Not sent**: Windows 98 SE also sends these drivers message 0 before
  `DRV_LOAD`, 10h (undocumented) for programs that start, and
  `DRV_EXITAPPLICATION` (0Ch) when one ends; and `DRV_DISABLE` and
  `DRV_FREE` belong to the end of a session. No driver we know needs them.
- Windows of a DLL that a VxD had called get their messages after each
  piece of work only: the server does not wait for messages.
