# Stage 4. Win32

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

All system DLLs are our own, built with MinGW, and import only each
other; no Windows 98 DLL is used. What each DLL holds:
[Win32 module map](../structure/w32.md).

Done:

- `W32RUN.COM` and the PE loader; KERNEL32 (files, memory, modules,
  console, resources, INI files, long file names) and MSVCRT with Visual
  C++ structured and C++ exceptions and RTTI (#13, #14, #21, #29, #30,
  #125).
- GDI32 and USER32: a desktop in 8, 16, 24 and 32 bpp, windows with
  Windows 98 frames, the standard controls, dialogs, menus, MDI, hooks,
  bitmap fonts (#20, #24, #27, #29, #31, #52, #81, #125).
- The registry: ADVAPI32 on the kernel's registry, shared with the VxDs,
  in the Windows 98 `SYSTEM.DAT`/`USER.DAT` format (#23).
- Processes with their own address spaces (#35), threads preempted on
  the timer (#49), structured exceptions and the "illegal operation" box
  (#50, #59).
- WINMM: wave output and input, mixer, MIDI on FM and MPU-401, MCI
  (sequencer, waveaudio, installable drivers), joysticks, on Sound
  Blaster, ESS, WSS, AC'97, DS-XG and the PC speaker (#43, #53, #55, #60,
  #98, #101, #103, #114), or on a card's own WDM or 16-bit Windows 98
  driver (stage 6).
- What programs of the period import on top: COMCTL32, COMDLG32, SHELL32,
  OLE32, OLEAUT32, VERSION, CFGMGR32, SETUPAPI, WSOCK32 (no network),
  WINSPOOL (no printers) (#65, #77, #125), and the WebBrowser control
  as a stub with an empty page (SHDOCVW, #136, for Winamp's Minibrowser).
  `APPTEST` and `COMTEST` check them in CI without third-party files.
- Flat thunks from Win32 programs to their 16-bit DLLs (`QT_Thunk`,
  thunk compiler pairs), with the Win16 KERNEL, USER, GDI and SETUPX
  subsets such DLLs call built into `W16HOST.DLL` (#133, #141), then
  dialogs and 16/32 message translation, MMSYSTEM MIDI and timers,
  VER, LZEXPAND, SHELL, COMMDLG, OLE2NLS, KEYBOARD, logging stubs for
  every other known Win16 entry and a Win16 lock (#176; W16DLG test DLL
  in C; [cleanroom/win16-thunks.md](../cleanroom/win16-thunks.md),
  [cleanroom/setupx.md](../cleanroom/setupx.md)).
- Win16 [static imports](../cleanroom/win16-display.md#static-imports-from-the-system-directory)
  can resolve a DLL in the Windows system directory when the
  importing module has no local DLL or DRV.
- Win16 tasks: a 16-bit Windows program started with `CreateProcess`
  runs in a process of its own (`W16RUN.EXE`) with its windows and
  message loop on W16HOST (#179). This is for the setup programs and
  tools that come with drivers; Windows 1–3 applications as such are not
  a goal.
- The 16-bit device installer: SETUPX's `Di*` functions and
  `InstallHinfSection`, so 16-bit INF installers install a driver
  through DRVINST (#180); device property pages, both 16-bit
  (`EnumPropPages`, COMMCTRL pages) and 32-bit (`EnumPropPages32`), in a
  Control Panel properties sheet (#181, #182).
- What installers need: NTDLL, RPCRT4 and IMM32, structured storage in
  OLE32, type libraries in OLEAUT32, `REGSVR32.EXE`, the shell's `Run`
  and `RunOnce`, long file names on the kernel's drives (#139, #142;
  [REGSVR32.md](../REGSVR32.md)). Windows Installer 2.0 and the Visual C++
  6.0 and 2005 runtime installers install; they are fetched only with
  `make system VCREDIST=1` (#138, [VCREDIST.md](../VCREDIST.md)).
- Programs that run: Winamp 2.9x (MP3, skins, preferences), IrfanView
  4.44 (BMP, JPEG), Grand Theft Auto's Windows version through SciTech
  WinDirect (#132, #133), 3DMark99 Max and 3DMark2000 on the software
  rasterizer, PCMark2002 with its HDD test (#134, #137), and the games
  listed in [GAMES.md](../GAMES.md) with what each one needed (#194–#241).
- Cyrillic: code pages, locales, fonts, the Russian keyboard layout and
  user interface (#42, #44, #48, [NLS.md](../NLS.md)).
- TrueType fonts: `.TTF`/`.TTC` from the Fonts key, FreeType's hinted
  monochrome glyphs in `W98TTF.DLL` (loaded at the first TrueType
  glyph), the Liberation fonts for Arial, Times New Roman and Courier
  New, outlines, and the system's text in TrueType unless
  `W98RW_TRUETYPE=0` (#169, #174, [NLS.md](../NLS.md#truetype)).
- The Win32 tables grow on demand instead of being fixed (#168,
  `w32/lib/dyntab.h`): processes (up to 255), threads (1024), handles
  (16384), events, mutexes and semaphores (4096), `VirtualAlloc` regions
  (16384), windows (12288) and GDI objects (15360). Address space is
  reserved once in the shared arena and pages are committed as a table
  fills; handles of windows and GDI objects stay 16-bit.
- A program that stops responding holds up no other (#188,
  `w32/user32/msg.c`, `taskman.c`): a thread that has not looked for
  messages for 5 s and does not wait is "not responding";
  `SendMessageTimeout` keeps its time, `SMTO_ABORTIFHUNG` and
  `SMTO_NOTIMEOUTIFNOTHUNG`, and USER32's own messages (activation,
  focus, text, shutdown) give up on such a thread at once; one thread
  holds at most half of the shared 512-message queue. Ctrl+Alt+Del opens
  Close Program (End Task, Shut Down) in a thread of the shell that runs
  while every other thread is busy. The kernel's watchdog notes a thread
  stuck inside a system DLL for 5 s, and Ctrl+Alt+Del then ends its
  process (`kernel/dpmi.c`).
- Keys come from the kernel's queue of scan codes, the one DirectInput
  reads, not from INT 16h (#193): every key, Shift, Ctrl, Alt and the
  Windows keys included, gives its own `WM_KEYDOWN`/`WM_KEYUP`; USER32
  repeats a held key by `SPI_GETKEYBOARDDELAY`/`SPEED`; `GetAsyncKeyState`
  is the keys' state now, also for a game that reads no messages; an
  empty `PeekMessage` makes no call (the hint page has the queue's
  number). Without the kernel's queue, the BIOS as before.
- The scheduler and timers games rely on (#214, #223,
  [STRUCTURE.md](../STRUCTURE.md#how-it-works)): a thread that starts to
  wait hands the CPU to the ready thread of the highest priority,
  `WaitForMultipleObjects` blocks in the kernel, WINMM's timers fire on
  a timer thread of the program, and `timeBeginPeriod` and live timers
  make the timer tick faster, as on Windows 98.
- The exports Windows 98 has. `tools/apigap.py` compares our DLLs'
  export lists with Windows 98's and with what programs import. From it
  came local atoms, `QueueUserAPC`, change notifications, the clipboard
  with delayed rendering, the W message-loop calls and more in KERNEL32,
  USER32 and GDI32 (#230), every export of Windows 98's `MSVCRT.DLL`
  (#239), and the DLLs `SHLWAPI`, `OLEDLG` and `CRTDLL` (#197), `MPR`
  (#215), `LZ32` and `CTL3D32` (#230). An import we still lack fails
  softly when it is called, as Windows 98's own stubs do (0 or -1 with
  `ERROR_CALL_NOT_IMPLEMENTED`, logged once; `tools/w32stubs.py`).
- GDI32 beyond what the desktop draws: mapping modes, arcs, Bezier
  curves, paths, fill modes and flood fill (#234), enhanced and Windows
  metafiles (#242), palettes shared between the foreground window and
  the others as in Windows (#205), drawing in DirectDraw's full-screen
  mode (#225), DIB calls that answer with the lines done (#243),
  kerning pairs of TrueType fonts from their `kern` table (#253).
- USER32 as installers and games use it: Windows 98's foreground lock
  (#213; Ctrl+Esc counts as the shell's input, F05), `SendNotifyMessage`, `SendMessageCallback` and `ReplyMessage`
  that do not wait (#243), `WM_DISPLAYCHANGE` sent during the mode
  change (#215), registered messages across processes (#211), the
  background erased when a window is shown (#203; its children only
  under a parent with `WS_CLIPCHILDREN`, so Half-Life's skill buttons
  get their `WM_PAINT`), any number of window
  properties (#197).
- KERNEL32's loader and threads as programs rely on them: PE headers
  wherever the DOS stub puts them (#211), `DllMain`'s `lpReserved` and a
  loader stack below 2 GiB (#197), DLLs detached in reverse order and
  the file's `ImageBase` kept in the header (#214),
  `GetThreadContext`/`SetThreadContext` (#213).
- The shell's side of installers: shell links (`.lnk`), the desktop
  folder and the shell folders in the registry (#197), `.PIF` files
  (#227), `SHFileOperation` making folders, `WIN.INI`, and
  `GRPCONV.EXE` for setup programs that write program groups (#241,
  [GRPCONV.md](../GRPCONV.md)).
- DDE (#402, [cleanroom/dde.md](../cleanroom/dde.md)): the `WM_DDE_*`
  messages between processes with their memory copied, DDEML with
  clients and servers (requests, pokes, executes, advise loops,
  asynchronous transactions, conversation lists), and Program Manager's
  DDE server in SHELL32, started by the shell: `CreateGroup`, `AddItem`,
  `DeleteItem`, `ReplaceItem`, `DeleteGroup` and `ShowGroup` work on the
  folders and links of the Start menu's Programs, the `Groups` request
  lists them (GUITEST 176-179, `SHELL /T` 40-44). For 16-bit programs
  (#404): the `WM_DDE_*` messages between 16-bit and 32-bit windows
  (the two-word lParam, each memory block copied to the other kind of
  handle) and Win16's `DDEML.DLL` on USER32's, so a 16-bit setup
  program's commands to Program Manager make its Start menu group
  (W16TEST 107-113, `SHELL /T` 45).
- Win16 for setup programs (#203, #213, #238): two tasks at once under
  a Win16 lock that keeps each thread's 16-bit state, DOS file handles,
  installable drivers (`OpenDriver`), and the rectangle, GDI and file
  functions their 16-bit parts import. InstallShield 3 and 5 setups run
  to the end.
- WINMM: the MCI `cdaudio` device on the kernel's CD-ROM drives and
  `MCI_BREAK` (#225), auxiliary devices for the CD and line volumes
  (#236).
- Sound with a reserve (#255, [directx/dsound.md](../directx/dsound.md)):
  WINMM's ring for the card is 64 KiB, and DirectSound writes silence
  ahead of its mixer, so a mixer that comes late is heard as silence.
- What Wine's tests of the system DLLs showed
  ([directx/winetest.md](../directx/winetest.md#the-system-dlls-tests)):
  scroll bars as Windows 98 has them (#259); COMCTL32's toolbar, list
  view, month calendar, date and time picker and its DPA, DSA and MRU
  lists (#261); `GetQueueStatus`, the order of hooks and what a thread
  may do with another thread's window (#262).
- Windows move and size by the caption and the border (#388): `SC_MOVE`
  and `SC_SIZE` with `WM_MOVING`, `WM_SIZING` and the keyboard, the
  contents or an outline while dragging (`DRAGFULL`,
  [SETTINGS.md](../SETTINGS.md)). A message to a subclassed window of
  another process runs in that process (#383).
- Waitable timers (#374): `CreateWaitableTimer`, `OpenWaitableTimer`,
  `SetWaitableTimer` with periods and completion routines (run in the
  setting thread's alertable waits, also `MsgWaitForMultipleObjectsEx`
  with `MWMO_ALERTABLE`), `CancelWaitableTimer` (W32TEST 135-138).
- KERNEL32 as Windows 98 drivers' DLLs and programs meet it:
  `GetSystemInfo` and `IsProcessorFeaturePresent` report the processor
  found (#291, [BUILD.md](../BUILD.md#processor-information-at-run-time)),
  shared `VirtualAlloc` blocks (#308,
  [Shared VirtualAlloc](../testing/win32.md#shared-virtualalloc-on-windows-98)), DLLs with
  shared writable sections (#345, [Shared DLL data](../testing/win32.md#shared-dll-data)),
  `HeapValidate` and heap calls that refuse stale and foreign blocks
  (#287, [Heap checks](../testing/win32.md#heap-damage)).
- The debugging API ([cleanroom/debug-api.md](../cleanroom/debug-api.md)):
  `CreateProcess` with `DEBUG_PROCESS`, `WaitForDebugEvent`,
  `ContinueDebugEvent`, `DebugActiveProcess`, every debug event in
  Windows 98's order, first and last chance of exceptions with the
  context a debugger changes, `INT 3` and the single step as exceptions,
  `ReadProcessMemory`/`WriteProcessMemory` of another process (vendor
  API 324h), a debugger's end ending its debuggees, and the just-in-time
  debugger of WIN.INI `[AeDebug]` (`DBGTEST`).
- The registry tree in memory: one allocation per key or value, name
  and data included (#282,
  [memory measurement](../BENCH.md#registry-tree-memory)).

## H. Stability and compatibility

The Win32 debug API (#414), SSE state on capable CPUs (#418), shared DLL
import rebinding (#419), menu and animation fixes (#423, #435), and
multiline EDIT dialog codes (#445) are in place. Prioritize a reproducible
failure in an active driver or game.

| ID | State | Next result |
|---|---|---|
| H01 | Next diagnostic run | Replay the original Wine sequence through the D3D9 state block test with [K32_HEAPCHECK](../testing/win32.md#heap-damage) in a separate clean build. Five isolated runs were clean. Capture the first damaged block and minimize the sequence, or record the commit, order and repeat count if it does not recur. |
| H02 | Measure first | Compare another thread's progress during reads, cached writes and writes past the cache. Record blocked time and verify the file contents. |
| H03 | Separate loader check | Measure DLL loader waits and internal reads. Test concurrent loads, unload, failed imports and retry. The lifetime fix in #419 does not measure blocking. |
| H04 | Driver and installer cases | Keep W16TEST 72 for NE fixups 11 and 13 (#446). Repeat [ATIR3](display.md#c01-rage-pro) and reduce new differences to a small Win16 test. |
| H05 | On regression | Start at the first Wine `WORSE` result or program failure and compare with SE. Review changes to skips separately from API fixes. Keep the H01 sequence reproducible. |

[H06 and H07](shell.md#h-desktop-tools) cover Device Manager and DOS
windows. The [reliability notes](../PLAN.md#reliability) cover limits
shared with the kernel.

## Other gaps

- [ ] Programs on a CD or on drives DOS serves are read whole when they
  start, not paged in from their files
  ([SWAP.md](../SWAP.md#pages-of-files))
- [ ] The exports of Windows 98's KERNEL32, USER32 and GDI32 that no
  program has asked for yet (`tools/apigap.py` lists them)
- [ ] The Winamp browser window stays empty (it hosts Internet Explorer)
- [ ] Win16: only what drivers, their installers and thunked DLLs call
  is built in; a missing entry is a logging stub that returns 0
  ([cleanroom/win16-thunks.md](../cleanroom/win16-thunks.md) §7). Long
  file names for 16-bit code's INT 21h; serial ports and printing for
  16-bit code
