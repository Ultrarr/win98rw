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
- What programs of the period import on top: COMCTL32, COMDLG32 (file dialogs
  with [hooks and templates](../cleanroom/file-dialogs.md), #722; the same
  for [colours and fonts](../cleanroom/color-font-dialogs.md), #765), SHELL32,
  OLE32, OLEAUT32, VERSION, CFGMGR32, SETUPAPI, WSOCK32 (no network),
  WINSPOOL ([no printers](../cleanroom/no-printer.md)) (#65, #77, #125), and the WebBrowser control
  as a stub with an empty page (SHDOCVW, #136, for Winamp's Minibrowser).
  A rich edit control of Windows 98 (RICHED20 on CRTDLL) finds the OLE
  container calls it asks for: WordPad starts and edits text. Links,
  servers in other processes and OLE 1 objects in RTF are missing.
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
  (#213; Ctrl+Esc counts as the shell's input, F05; a program started
  after the user's last input comes to the front,
  [compared with SE](../testing/shell.md#foreground-and-taskbar-buttons)), `SendNotifyMessage`, `SendMessageCallback` and `ReplyMessage`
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
| H01 | Done, no recurrence | After five clean isolated runs, three [ordered runs with K32_HEAPCHECK](../testing/win32.md#wine-sequence-through-d3d9-stateblock) on b63936f matched all 23 entries through D3D9 stateblock. No heap damage was reported. The [100 system-library entries](../testing/win32.md#wine-system-dll-entries) outside the [24 Wine DirectX controls](../BENCH.md#h02b-wine-controls) are done ([#589](https://github.com/Ultrarr/win98rw/pull/589)): all run to their end. What they still find is H11–H16. If damage recurs, preserve the first diagnostic and minimize the preceding sequence. |
| H02 | Done: H02a, H02b ([#808](https://github.com/Ultrarr/win98rw/pull/808)) | Internal reads do not wait inside a DLL any more, they are made ahead ([#667](https://github.com/Ultrarr/win98rw/pull/667)), and writes let others run ([#604](https://github.com/Ultrarr/win98rw/pull/604)). History: [49 synchronous drains per 64 writes](../BENCH.md#stage-0-follow-up) account for most of the write stall. WAIT_COLD forced 1026 misses on the internal INI read. Compare both controls on the same fixture before accepting a yield. |
| H03 | Done ([#551](https://github.com/Ultrarr/win98rw/pull/551)), traced with I09 | [Cold, warm and competing loads](../BENCH.md#stage-0-follow-up) separated explicit reads, mapping, callback and lock time. Keep the loader lock across provisional imports. Require evidence of a separate desktop benefit before moving a read. |
| H04 | Driver and installer cases | Keep W16TEST 72 for NE fixups 11 and 13 (#446). Repeat [ATIR3](display.md#c01-rage-pro) and reduce new differences to a small Win16 test. |
| H05 | On regression | Start at the first Wine `WORSE` result or program failure and compare with SE. Review changes to skips separately from API fixes. Keep the H01 sequence reproducible. The full runs failed from 17 December on three tests. The runner now counts a worse test's failures by line and message ([winetest.md](../directx/winetest.md#the-runner-and-the-records)). `kernel32:file` (35489) is back to 35480 on dev. `user32:monitor` asked for an adapter's monitors and got the adapter again with its PCI ID (since E07): `EnumDisplayDevicesA` with a device name now fails, 80 failures. It was then compared with SE and describes the default monitor as SE does ([display-ids.md](../testing/display-ids.md)): 80 failures, SE has 110. Done (#690). `user32:class` went from 294 to 296 by two comparisons of an unfilled structure. Local window classes now belong to the module that registered them and application global classes to their process, unless their window procedure is in the shared arena: 188 failures. RegisterClass, GetClassInfo, UnregisterClass and CreateWindow across instances were compared with SE: [the rules](../testing/win32.md#window-classes-of-several-modules), 129 failures. Done (#690). The full runs of 23 and 24 December failed on `gdi32:bitmap` (347951, 347943 again on 24 December) and once on a HALTEST line that another program's log line had split; DXTEST and HALTEST now write a line in one go. |
| H09 | Done ([#578](https://github.com/Ultrarr/win98rw/pull/578), [#583](https://github.com/Ultrarr/win98rw/pull/583), [#590](https://github.com/Ultrarr/win98rw/pull/590)) | Sony's BatteryScope and the drivers of PPK Setup (the VAIO's power key) load and behave as on SE in QEMU. Added: [application time and posted messages](../cleanroom/vxd-services.md#21-application-time-and-posted-messages) for VxDs, SYSTEM.INI's [`drivers=`](../cleanroom/win16-thunks.md#10-the-message-server-and-drivers), [real-mode initialisation](../cleanroom/vxd-services.md#22-static-loading-and-real-mode-initialisation) of static VxDs, [the HMA](../cleanroom/vxd-services.md#23-the-hma) VxDs expect, and V86 calls from protected mode. In an emulator the battery's VxDs find no VAIO and refuse, on SE too. PPK Setup's service `PPKServ.exe` has `SXBIOS.VXD` call a BIOS that is not there: the desktop stops, SE ends with a protection error. Battery values and the power key are unverified: only the laptop's hardware gives them. |
| H10 | Done ([#579](https://github.com/Ultrarr/win98rw/pull/579), [#581](https://github.com/Ultrarr/win98rw/pull/581)) | [A program with windows that ran out of stack](../testing/win32.md#the-end-of-a-program) took the whole system down. Its window procedures were called while it ended, on KERNEL32's 16 KiB spare stack, and ran out of that too. They are no longer called when a process or thread ends, as on SE, and the end runs on a fresh stack. A stack overflow now goes [to the program's own handlers](../testing/win32.md#a-programs-own-stack-overflow) as C00000FDh, once until the program guards its stack again, as on SE. `CreateThread` gives at least the stack the program's header reserves. |
| H11 | Done ([#593](https://github.com/Ultrarr/win98rw/pull/593)) | `CreateProcess` dropped the environment block given to it and all of the `STARTUPINFO` but the standard handles. [A started program now gets both](../testing/win32.md#what-a-started-program-gets), Win16 programs too, and its first window takes the place, size and show command, as on SE. DOS programs get the system's variables, or a console program's. `make test-start` compares it with SE. Wine's `kernel32:process` went from 491 failures to 428 (SE 450). Its environment checks still fail: the child reads the NT PEB first and ends there. |
| H12 | Done ([#598](https://github.com/Ultrarr/win98rw/pull/598)) | [The EDIT control follows Windows 98 SE](../testing/win32.md#messages-of-an-edit-control): undo, margins, `EM_SETRECT`, `EM_FMTLINES`, alignment, tab stops, limits, notifications, scrolling, a dialog's keys. `user32:edit` 313 → 29 failures (SE 38). GUITEST check 11 keeps it. The message test also checks the colour request before caret creation, IME status and release of a missing input context on US English SE. The menu of the right button: H17. |
| H13 | Done ([#597](https://github.com/Ultrarr/win98rw/pull/597)) | [Property sheets and wizards follow Windows 98 SE](../cleanroom/propsheet.md): wizards (before, they were shown as sheets), wizard 97 with its header and pictures, `PSN_QUERYINITIALFOCUS`, `PSN_TRANSLATEACCELERATOR`, `PSP_PREMATURE`, answers to `PSN_SETACTIVE`, Apply per page, sizes and places. `comctl32:propsheet` 39 → 5 failures (SE 9). [APPTEST 61–65](../testing/win32.md#property-sheets-and-wizards) keep it. |
| H14 | Done ([#599](https://github.com/Ultrarr/win98rw/pull/599)) | [Tree view and image lists follow Windows 98 SE](../testing/win32.md#common-controls): item states, expansion, rectangles, notifications, label editing, typed words and drawing of the tree; drawing, blending, drag images and the [stream format](../cleanroom/imagelist-stream.md) of the lists. `comctl32:treeview` 314 → 10 failures (SE 11), `comctl32:imagelist` 523 → 37 (SE 208). GUITEST check 265 keeps it. |
| H15 | Done ([#595](https://github.com/Ultrarr/win98rw/pull/595)) | [Dialogs and menus follow Windows 98 SE](../testing/win32.md#dialogs-and-menus): the order of messages around a modal dialog, `WM_QUIT` and `DestroyWindow` in its loop, the default button, item states and ids, the system menu as part of the bar, Alt alone. `user32:dialog` 287 → 80 failures, `user32:menu` 1046 → 411 (SE 462). Message boxes without an owner and clicks on disabled windows too. GUITEST checks 13, 220 and 237 keep it. |
| H16 | Done; lists ([#601](https://github.com/Ultrarr/win98rw/pull/601)), brushes, paths and clipping done ([#607](https://github.com/Ultrarr/win98rw/pull/607)), list view and month calendar done ([#608](https://github.com/Ultrarr/win98rw/pull/608)), window states done ([#611](https://github.com/Ultrarr/win98rw/pull/611)), system parameters and mailslots done ([#614](https://github.com/Ultrarr/win98rw/pull/614)), raster fonts done ([#616](https://github.com/Ultrarr/win98rw/pull/616)), painting and DCs done ([#619](https://github.com/Ultrarr/win98rw/pull/619)), MDI windows done ([#625](https://github.com/Ultrarr/win98rw/pull/625)) | [List boxes and combo boxes follow Windows 98 SE](../testing/win32.md#list-boxes-and-combo-boxes): `user32:listbox` 436 → 82 failures (SE 120), `user32:combo` 125 → 35 (SE 57). [The Z order, activation, `ShowWindow` and `SetParent`](../testing/win32.md#the-states-of-a-window): `user32:win` 5273 → 2285. [Paths, regions, clipping and brushes](../cleanroom/paths.md): `gdi32:brush` 525 → 33 (SE 100), `path` 940 → 66 (SE 67), `clipping` 33 → 6 (SE 6). [The list view and the month calendar](../testing/win32.md#list-view) follow it too: `comctl32:listview` 425 → 12 (SE 37), `comctl32:monthcal` 44 → 7 (SE 3). [The system parameters](../testing/win32.md#system-parameters): `user32:sysparams` 180 → 49 (SE 78). [Mailslots](../testing/win32.md#mailslots): `kernel32:mailslot` 91 → 41 (SE 56). [Raster fonts are enlarged](../cleanroom/raster-fonts.md): `gdi32:font` 618 → 263 (SE 1530). [Update regions, painting messages, DCs and the capture](../testing/win32.md#what-is-painted-when): `user32:dce` 57 → 7 to 9 (SE 11), `win` 2285 → 2182, `msg` 1485 → 1337. [MDI windows](../testing/win32.md#mdi-windows): `win` 2182 → 1994. The message tests cover inverted rectangles, bounded desktop redraw and child paint ordering. GUITEST check 272 also checks WM_PRINT into a memory DC and the clipping of child windows. Message dispatch keeps invalid clients pending and checks BeginPaint with a null PAINTSTRUCT against SE. GUITEST check 14 also covers the list item and coordinates before mouse capture and the two reset results. The Wine message test checks the count, scrollbar notifications and paint clip. It also checks the child handles, edit focus and selection of a superclassed combo box against SE. Lists that had become slower to fill are [faster than before](../BENCH.md#small-holes-in-a-heap) ([#626](https://github.com/Ultrarr/win98rw/pull/626)). What is left of `win` (SE crashes in it) is the input state of a thread: H20. |
| H17 | Done ([#602](https://github.com/Ultrarr/win98rw/pull/602)) | [The menu of an EDIT control](../testing/win32.md#the-menu-of-an-edit-control) as on Windows 98 SE: items, states, place, keys, English and Russian. [Buttons and the focus](../testing/win32.md#buttons-and-the-focus): `BM_CLICK` takes the focus, a radio button tells of the focus, `BM_SETCHECK` by kind, no control in `WM_INITDIALOG` of a page. GUITEST checks 12 and 13 keep them. Check 13 also covers button bitmaps and icons, replacement, painting and ownership. DM_GETDEFID after EndDialog and posted device notifications follow SE. The ANSI EndDialog and null callback cases pass. Popup commands, cancellation and the system menu are checked against SE. Activation messages during creation still differ. The message test checks SB_CTL range and info messages and frame scrollbar events. The message test checks the font left in a supplied DC and the action reported to owner-draw buttons. A program ended with its menu open no longer stops the menus of the others. `GetNextDlgTabItem` in a dialog without tab stops: Done ([#659](https://github.com/Ultrarr/win98rw/pull/659)), [rules](../testing/win32.md#dialogs-and-menus). |
| H18 | Done ([#612](https://github.com/Ultrarr/win98rw/pull/612)) | [Speed of what H16 matched](../BENCH.md#scrolled-lists-and-curves), measured against Windows 98 SE on the 486 first: scrolling an icon view of 1000 items by 30 lines 1.6 s → 0.13 s (SE 0.24), a curve 1.08 ms → 0.44 (SE 0.29), an arc 2.9 → 0.75 (SE 0.77), a masked 1-bit bitmap 1.9 → 0.83 (SE 0.93), an elliptic region made and filled 2.5 → 1.7 (SE 4.4). The pixels are the same; GUITEST check 266 compares the list view after each scroll with a full painting. What was faster than SE stays as a control. What this left behind SE is done too ([#623](https://github.com/Ultrarr/win98rw/pull/623)): a curve 0.24 ms, a line of a report 1.4 (SE 2.0), pies, polygon regions and `CombineRgn` 4 to 20% faster than SE; [the figures](../BENCH.md#curves-and-reports-again). The pages of a report and of a list view, the last that took longer than on SE, are done too ([#656](https://github.com/Ultrarr/win98rw/pull/656)): [44 ms (SE 49) and 84 (SE 111)](../BENCH.md#pages-of-reports-and-lists) for five. |
| H19 | Done ([#632](https://github.com/Ultrarr/win98rw/pull/632)) | `CS_SAVEBITS`: [the picture under a dialog, menu or combo list](../testing/win32.md#the-picture-under-a-window) is kept and put back when the window goes, without `WM_PAINT`, as on Windows 98 SE (GUITEST 109). What changed below meanwhile is painted as usual. A dialog comes and goes [3.1 times as fast](../BENCH.md#windows-that-keep-the-picture-below); a large picture takes at most an eighth of the free memory. |
| H20 | Deferred (Egor, 23 December 2026) | The input state of a thread. Put off because no known program fails without it, while the change is large and risky for all input. Take it up when a program is found that fails or misbehaves because of it: note the program here first. On Windows 98 SE each thread has its own active window, focus, capture and key state, and only the foreground thread gets the keyboard and mouse. `GetActiveWindow`, `GetFocus` and `GetCapture` answer for the calling thread, `SetFocus` in a background program is kept until it comes to the front, and `AttachThreadInput` joins two threads. win98rw has one state for the whole system: these calls also return other programs' windows, `GetForegroundWindow` is `GetActiveWindow`, and `AttachThreadInput` does nothing and says it worked. Who may notice: programs that open windows in several threads (a splash screen, a progress window), that set the focus while they are in the background, that ask `GetFocus() == NULL` to learn they are not in front, and automation tools that attach to another thread. No program in [GAMES.md](../GAMES.md) is known to fail from it. Size: large, two or three PRs. About 110 places in 12 files of USER32 use the state (`wnd/activate.inc`, `msg.c`, `wnd/lifetime.inc` the most). Risk: high, since every key, click and activation goes through it: Alt+Tab, full-screen games, DOS windows, menus, modal dialogs, the end of a program that hangs. Start with a probe with two threads and two programs on SE, then give each thread its state with the behaviour unchanged, then the calls one by one. |
| H21 | Done ([#652](https://github.com/Ultrarr/win98rw/pull/652)) | [The order of window messages, hooks and WinEvents](../testing/win32.md#the-order-of-messages-and-events) follows Windows 98 SE: buttons, activation, owners and the Z order, showing and minimizing, scroll bars, dialogs, keys, menus and EDIT. The [SE message probes](../testing/win32.md#the-order-of-messages-and-events) now cover injected keys, menu requests, radio buttons, minimized windows, scrolling, input idle and cross-process data. A synchronous WM_NOTIFY reaches the window. SE rejects asynchronous WM_NOTIFY calls and preserves last error on the ANSI paths. Window destruction preserves posted quit messages in SE order. Setting and clearing a window region each recalculate the frame once. Thread hooks precede global hooks. The message filters preserve last error on invalid windows. The desktop procedure updates the title and returns zero. The SE checks also cover the two observed desktop repaint paths, cross-thread self-parenting and ten exceptions from queued timers. The queue tests cover replacement of a windowless timer, a peeked timer after cancellation, coalesced mouse moves and repeated capture. Mouse input and skipped key and click notifications are checked with nested peeks. Hover and leave tracking checks both default and explicit delays, cancellation and queries across threads. Thread exit now drops child windows without calling application procedures in surviving threads of the process. The four desktop painting cases also check SE's single desktop and noncomposited regions. Records that differ: 133 of 988 → 69 of 989, failures of `user32:msg` 1530 → 1053. `user32:win` 2000 → 2007: `SetActiveWindow(0)` activates another window as on SE. Left with a reason each: most of the rest needs the input state of a thread (H20), some depends on Explorer's windows above the test's, and EDIT keeps drawing in `WM_PAINT` for speed. Creating and closing a window went from 3.90 to 3.62 ms on the 486 profile. |
| H22 | Done ([#664](https://github.com/Ultrarr/win98rw/pull/664)) | [WinEvents of the common controls](../testing/win32.md#winevents-of-the-controls) as Windows 98 SE sends them: header, list view, tree view, tab, track bar, up-down, progress bar, hot key, tool bar and status bar; 652 records are the same (GUITEST check 280). Wine's tests, which miss events since [#641](https://github.com/Ultrarr/win98rw/pull/641): `comctl32:header` 33 → 17 failures, `listview` 25 → 11, `tab` 1965 → 1927, `trackbar` 7 → 6, `updown` 27 → 9. Without a hook lists scroll and select as fast as before; filling one takes 1 % longer (LVTIME). |
| H23 | Done ([#671](https://github.com/Ultrarr/win98rw/pull/671)) | Keys in tool bars and EDIT controls as on Windows 98 SE. [A tool bar](../testing/win32.md#the-keyboard-in-a-tool-bar) had no keyboard: now the arrows and letters move the hot button, Enter and Space press it, drop-down buttons open, and the parent is asked and told as on SE (GUITEST check 281, 2582 records). [EDIT](../testing/win32.md#messages-of-an-edit-control): the arrows with a selection start at the caret, a double click takes the blanks after a word, words are what stands between blanks, `EM_SETWORDBREAKPROC` works (GUITEST check 11, 1050 more records). |
| H24 | Done ([#675](https://github.com/Ultrarr/win98rw/pull/675)) | [The tab control](../cleanroom/tabs.md) as on Windows 98 SE: sizes, rows and how they are filled, tabs at the bottom and the sides, `TCS_SCROLLOPPOSITE`, arrows for a row that does not fit, `TCM_HITTEST`, the focus of buttons ([GUITEST check 282](../testing/win32.md#the-tab-control), 3012 records). `comctl32:tab` 1927 → 60 failures: 890 were the test's own, 60 are left because of wider fonts (SE 0). |
| H25 | Done ([#686](https://github.com/Ultrarr/win98rw/pull/686)) | [DrawFrameControl](../cleanroom/frame-controls.md) as on Windows 98 SE: every kind, state and size, among them the size grip and the signs of title buttons and menus, which were missing; title bars, scroll bars, check boxes and radio buttons use the same drawing ([GUITEST check 283](../testing/win32.md#frame-controls), 2837 records). [The arrows and the thumb of scroll bars](../cleanroom/scroll-bars.md) have SE's sizes and places: Done ([#689](https://github.com/Ultrarr/win98rw/pull/689)), GUITEST check 284. [Dragging the thumb](../cleanroom/scroll-bars.md#dragging-the-thumb) as on SE, with the press told at once and the thumb back at its start when the mouse is far away: Done ([#691](https://github.com/Ultrarr/win98rw/pull/691)). [Holding an arrow or the track](../cleanroom/scroll-bars.md#holding-an-arrow-or-the-track) as on SE, scrolling at once when the mouse comes back, and the scroll page of [list views with a border](../testing/win32.md#list-view): Done ([#696](https://github.com/Ultrarr/win98rw/pull/696)). [What is drawn](../cleanroom/scroll-bars.md#what-is-drawn), with flat pressed arrows and an inverted pressed track: Done ([#709](https://github.com/Ultrarr/win98rw/pull/709)). [How a combo box looks](../cleanroom/combo-boxes.md), with a flat pressed button that follows the mouse: Done ([#727](https://github.com/Ultrarr/win98rw/pull/727)), [GUITEST check 294](../testing/win32.md#how-a-combo-box-looks). |
| H26 | Done ([#694](https://github.com/Ultrarr/win98rw/pull/694)) | [Text at an angle](../cleanroom/rotated-text.md) (`lfEscapement`) as on Windows 98 SE: before, it was drawn upright. TrueType fonts turn with their styles, width, background, lines, alignment, `TA_UPDATECP`, paths and mapping modes. The underline and strikeout of upright TrueType text, the extents of made up bold and the background of italic text now follow Windows too. ROTPRB checks 1600 cases, 1234 without any difference. Since then ([#701](https://github.com/Ultrarr/win98rw/pull/701)) also as on SE: characters that start left of the text's start, [font sizes in mapping modes and in metafiles played into another size](../cleanroom/text-mapping.md), and the labels of tabs at the side, which are turned with the font. Done since ([#707](https://github.com/Ultrarr/win98rw/pull/707)): [characters above 255 pixels](../cleanroom/large-text.md), TrueType and raster, grow as on SE, without more memory; before, they stayed at 250. [The points of a character's outline](../cleanroom/glyph-outlines.md) and [text whose spacing pushes its characters together](../cleanroom/rotated-text.md#characters-pushed-together): Done ([#727](https://github.com/Ultrarr/win98rw/pull/727)). `GetGlyphOutline` [with a matrix](../cleanroom/glyph-outlines.md#the-matrix) and [`SetTextJustification` with a negative value](../cleanroom/justification.md): Done ([#763](https://github.com/Ultrarr/win98rw/pull/763)). |
| H27 | Done ([#768](https://github.com/Ultrarr/win98rw/pull/768)) | [Keys that a program presses](../testing/win32.md#keys-that-a-program-presses) with `keybd_event` and `SendInput` type characters as on Windows 98 SE: a key with its scan code gave no `WM_CHAR`. The character comes from the virtual key and the key states. GUITEST 298 covers lock keys, Alt with keypad numbers, Russian right Alt, `MapVirtualKey`, `VkKeyScan`, `OemKeyScan` and `ToAscii`. With both layouts and `SendInput`, it checks 32 of 34 groups against SE. `user32:input` 526 → 638 failures: SE fails 250 of its `OemKeyScan` cases, and now ours fails the same number. |

[H06 and H07](shell.md#h-desktop-tools) cover Device Manager and DOS
windows. The [reliability notes](../PLAN.md#reliability) cover limits
shared with the kernel.

### Driver and file lifetimes

| ID | State | Completion check |
|---|---|---|
| H28 | Done ([#773](https://github.com/Ultrarr/win98rw/pull/773)) | A driver whose `DriverEntry` fails stays loaded with its imports until its last [work item](../WDM.md#work-items-after-a-failed-driverentry) returns, queued with `IoQueueWorkItem` or `ExQueueWorkItem`. Before, an `IoQueueWorkItem` routine ran in released memory (kernel panic). TESTWDM checks waiting and running items, the unload after them and a fresh load (`wdm.img`, video group, 486 and Pentium III). |
| H29 | Done ([#776](https://github.com/Ultrarr/win98rw/pull/776)) | A process keeps the ranges it locked through [an inherited handle](../testing/win32.md#inherited-handle-and-duplicate) until it has closed that handle and its duplicates, in either order, as on Windows 98 SE; before, the first close dropped them. An inherited file also stays open when the parent closes its handle or ends first. APIPROBE's group `locks` keeps it (65 lines, one differs: a handle's value works on after it is closed). |
| H36 | Done ([#780](https://github.com/Ultrarr/win98rw/pull/780)) | [Masks of file searches](../cleanroom/lfn.md#wildcards) are compared with the long name too, not only with the 8.3 one: `Long?name.txt` finds `Long name.txt`, `*.html` no longer finds `OLD.HTM`. The 183 masks of APIPROBE give SE's answers on the kernel's own FAT disk and on one behind a file system driver. The same matching applies when DOS serves a diskette (`W98RW_FLOPPY=OFF`). |

### Disk and loader waits

Follow the [work order](../PLAN.md#responsiveness-on-the-486). Collect
both baselines before changing either path. Test a slow IDE disk and
the normal cached path separately. Reuse [KIO](../cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)
only where retrying the operation is safe.

| ID | State | Change and acceptance check |
|---|---|---|
| H02a | Done ([#808](https://github.com/Ultrarr/win98rw/pull/808)) | The handle checks are in the ordinary build. [All 14 races of INIRACE and IOLIFE](../BENCH.md#h02a-handle-races-again) pass on it, with whole files and a clean FAT. The extra disk wait stays out: it was for the pauses of INI reads, and [reading ahead](../BENCH.md#reads-and-writes-inside-the-system) ([#667](https://github.com/Ultrarr/win98rw/pull/667)) took those from 43 to 1–4 ms without it. The spread of the boot times went with the new reference on a pinned QEMU ([#786](https://github.com/Ultrarr/win98rw/pull/786)) and [the host's own disk](../BENCH.md#the-host-behind-a-flush) ([#789](https://github.com/Ultrarr/win98rw/pull/789)). History: [Five handle reuse cases and a partial fault](../BENCH.md#file-integrity-and-progress) passed with close tracking. Both profile writers preserved all 524307 bytes after a read failure. The extra disk wait slowed lookup by 88% and missed reuse of the same file. Keep it off. The first [desktop pairs](../BENCH.md#h02a-desktop-and-compatibility) passed by median. The repeat exceeded I09's boot limit on both builds. Investigate the spread and repeat the disk timer and CPU checks. |
| H02b | Done ([#808](https://github.com/Ultrarr/win98rw/pull/808)), with a [remainder](#h02b-write-checks) in Windows 98's own drivers. Final WriteFile pass enabled for direct callers. Write failures: Done ([#550](https://github.com/Ultrarr/win98rw/pull/550)) | [Write failures](#h02b-write-checks) are reported and lose nothing in the ordinary build. Pauses of an explicit flush: Done ([#587](https://github.com/Ultrarr/win98rw/pull/587)), [1–2 ms](../BENCH.md#h02b-flush-in-the-background); on USB disks, through IFSMgr and from DOS programs: Done ([#808](https://github.com/Ultrarr/win98rw/pull/808)), [4 to 87 ms](../BENCH.md#h02b-flushes-in-parts) instead of up to 3 s. Retain K32_WRITE_PASS=0 as a control. Allow a wait for cache space only between completed portions. Never replay a committed write. |
| H03a | Done ([#551](https://github.com/Ultrarr/win98rw/pull/551)) | [Reads before the loader lock](../BENCH.md#h03-reads-before-the-loader-lock) are on in the ordinary build. They hold no lock, handle or module. Waits inside the loader stay off. History: [Forced overlap after a private read](../BENCH.md#h03a-forced-loader-overlap) passed three boots. [An unforced 3584-byte read](../BENCH.md#h03a-progress-during-the-read) gave zero useful peer progress in all 24 runs. [A 32 KiB section read](../BENCH.md#h03a-section-read) advanced the peer on 3/3 isolated first loads at 1 MiB/s but added about 2.75 ms by median. The same probe gave zero progress under host load. Keep both experiments off. Verify owner cleanup before enabling any wait. Stage one measured loader read in private storage before publishing the module. Preserve the process loader lock's ordering and recheck module identity after a wait. Race two loads of the same DLL and load an unrelated DLL in another process. The independent process must progress. No caller may observe unresolved imports. |
| H03b | Done ([#551](https://github.com/Ultrarr/win98rw/pull/551)) | The [controls](../BENCH.md#h03-reads-before-the-loader-lock) gave the same results with the reads of H03a. A thread or program ended during them leaves nothing open. History: [Failures, retry and exit](../BENCH.md#h03b-failure-and-retry-controls) matched SE, including a second win98rw run with delayed process callbacks. [Twelve waits before rollback](../BENCH.md#h03b-wait-before-rollback) preserved the error, visibility and retry sequence. [Owner and callback observations](../BENCH.md#h03b-loader-ownership-and-callbacks) found a pending module by name before rollback and matched all 156 process callbacks. [Three local W32TEST boots](../BENCH.md#h03b-w32test-with-forced-waits) passed 19 stops each. [Normal owner exit](../BENCH.md#h03b-normal-owner-exit) matched SE for acceptance, refusal and reload. [Forced exit](../BENCH.md#h03b-forced-owner-exit) preserved name visibility and the handle on SE and all three controls. [Competing loads](../BENCH.md#h03b-competing-loads-before-open) matched SE when the second thread kept or released its reference. [After forced exit](../BENCH.md#h03b-process-attach-after-forced-exit) only a new process reran process attach. Verify resource reclamation separately. Repeat [W32TEST 130–134](../testing/win32.md#shared-dll-data) for each candidate, including failed import, refused attach, retry, last unload and process exit. Compare attach/detach counts, shared and private counters and the next clean reload with SE. Run `test-kernel32` and `test-w16`, including W16FAIL. |

Left from H03:

- **Page faults in shared code.** Done (#561) for what every program
  runs: [a small program's longest pause](../BENCH.md#h03-program-starts) went from 140
  to 22 ms, against 34 ms on SE. It was the code at the end of a process,
  which is now kept together and brought in before the end begins.
- **The first window** of a program. Done ([#564](https://github.com/Ultrarr/win98rw/pull/564)): [FM.EXE's longest
  pause](../BENCH.md#h03-the-first-window) went from 165 to 36 ms, at worst from
  255 to 48 (SE 57, at worst 64). Fonts and the free space of a disk are read
  where others may run, and the title buttons need no line drawing.
- **CreateProcess** and the **parts of composite glyphs**. Done ([#676](https://github.com/Ultrarr/win98rw/pull/676)): FM.EXE's [first window](../BENCH.md#the-pauses-left-after-internal-reads)
  stops others for 20 ms instead of 69, SE 24. CreateProcess looked for the program and read its headers without letting others run,
  and a font's Cyrillic letters need the outlines of Latin ones. It was back at 84 ms after USER32 had grown. Done ([#797](https://github.com/Ultrarr/win98rw/pull/797)): [14 ms](../BENCH.md#code-that-a-windows-title-needs),
  and the place of the code no longer matters. New code that only a window's title or its end needs gets `FRAME_CODE` or `PROCESS_END`.
- **A font file opened for the first time** and **a program found along PATH**. Done ([#683](https://github.com/Ultrarr/win98rw/pull/683)): the [first text](../BENCH.md#first-starts-path-fonts-and-cds)
  in a font stops others for 3 to 5 ms instead of 180, SE 12, and CreateProcess for 4 instead of 36, SE 17. INI files: Done ([#667](https://github.com/Ultrarr/win98rw/pull/667)).
- **Files that system DLLs read for a program** and the first call of a DLL's function. Done ([#667](https://github.com/Ultrarr/win98rw/pull/667)):
  [1 to 22 ms](../BENCH.md#reads-and-writes-inside-the-system) instead of 31 to 68. The first sound since the start,
  which loaded the card's driver DLLs inside WINMM: Done ([#676](https://github.com/Ultrarr/win98rw/pull/676)), 8 ms instead of 103.
- **CDs** were not read ahead for the loader. Done ([#683](https://github.com/Ultrarr/win98rw/pull/683)) on the kernel's own ATAPI and ISO 9660 drivers: a first load from a [slow CD](../BENCH.md#first-starts-path-fonts-and-cds)
  stops others for 4 to 17 ms instead of a second, SE 18 to 24, and takes a quarter of the time.
- **Other FSD drives** stay as they are, on purpose: a USB disk, a disk or CD on a Windows 98 port driver, Windows 98's CDFS.VXD, and a CD on
  a channel shared with a disk, which DOS serves. Those drivers finish a request before they return to the kernel, so
  reading ahead would hold the others up just as long and add a second look at the file.

#### H02b write checks

**Write failures: Done ([#550](https://github.com/Ultrarr/win98rw/pull/550)).** The ordinary build keeps every
accepted byte and reports the failure in all [disk fault cases](../BENCH.md#h02b-disk-faults-on-the-ordinary-build)
on the kernel's drives, through IFSMgr and from DOS. The retry of failed
transfers, commit errors by disk and short appends were already
on main. [#550](https://github.com/Ultrarr/win98rw/pull/550) added the directory sector held while a file changes, the
FLUSH CACHE status, the IFSMgr and DOS commit results, the refusal of a
volume lock and the FAT failures of point 2. Private builds named below
are the history of these fixes. Not in the ordinary build, with the reason:

- **Bounded explicit flush** (point 3): Done ([#587](https://github.com/Ultrarr/win98rw/pull/587)), but not in
  batches. The [background write-back does it](../BENCH.md#h02b-flush-in-the-background)
  while the caller waits. If another thread closes the handle
  meanwhile and the number is given out again, the flush returns error 6,
  its data is on the disk and the new file is untouched.
- **Writes past the cache** next to a busy program: Done ([#676](https://github.com/Ultrarr/win98rw/pull/676)) for Win32 programs, 2 to 3 ms, also with 8 MiB. For DOS programs: Done ([#808](https://github.com/Ultrarr/win98rw/pull/808)), [42 ms instead of 964](../BENCH.md#h02b-flushes-in-parts)
  with 8 MiB. They go through the cache then. With nobody else computing they still wait for the disk, 32 KiB at a time, on purpose: that is the quicker way. The reads of the FAT and the
  directory before a write no longer do: Done ([#667](https://github.com/Ultrarr/win98rw/pull/667)), [6 to 10 ms](../BENCH.md#reads-and-writes-inside-the-system) for 6 MiB instead of 32 to 71.
- **Flushes on USB disks, on IFSMgr's volumes and from DOS programs**: Done ([#808](https://github.com/Ultrarr/win98rw/pull/808)). [In parts](../cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)
  on USB disks and through IFSMgr, in the background for a DOS program's commit or disk reset. `CloseHandle` and `CopyFile`, which write a
  removable disk out, and the lazy write-back of such disks go in parts too.
- **What still flushes in one piece**, with the reason. This is the remainder of H02b:
  - A volume of another file system driver, such as Windows 98's VFAT.VXD: Done ([#812](https://github.com/Ultrarr/win98rw/pull/812)). Its calls have
    [a stack of their own](../cleanroom/ifsmgr.md#11-a-drivers-calls-on-a-stack-of-their-own) (G10). Only calls that read a directory still hold the others, up to 25 ms.
  - A disk on a polled channel: no interrupt tells when it is done.
  - A flush or close that a system DLL makes for itself, and a flush of all disks at once. Others must not see the DLL's state half changed. The
    copies of SHFileOperation are such calls. The second comes at a shutdown and when DOS locks a volume.
- **A volume mounted again through IFSMgr** while its changes cannot be
  written: Done ([#678](https://github.com/Ultrarr/win98rw/pull/678)) for fixed disks, whose medium cannot change. The FAT FSD
  answers that it has the volume already, so no other provider gets it, and
  [the changes stay until they can be written](../BENCH.md#h02b-drive-caches-behind-usb-and-ifsmgr).
  Decided against for a removable disk that left the drive with nothing
  open on it: its unwritten changes are dropped with a line in the log, as on SE. When it comes back,
  its boot sector and serial number do not tell it from a [copy](../BENCH.md#h02b-media-replacement-model)
  or show that another machine wrote to it meanwhile, and old FAT and
  directory sectors would damage either. What a closed file or a
  finished operation changed is in the drive before the call returns, so this takes a
  disk pulled out during the call or a failed write.
- **Retained file nodes and the spare node** for failed closes. No longer
  needed: a last close reads nothing, so it does not fail.
- **Drive caches of USB disks and behind IFSMgr**: Done ([#678](https://github.com/Ultrarr/win98rw/pull/678)). USB disks get
  [SYNCHRONIZE CACHE](../USB.md#mass-storage), and a flush of the FAT FSD goes to the
  drive through IOS. SE sends no flush to an IDE drive, not even at
  shutdown. A disk that `ESDI_506.PDR` serves (next to a CD-ROM on
  its channel) stays with DOS, so the FAT FSD never has one. That
  driver answers `IOR_FLUSH_DRIVE` with "invalid command".

1. **Counts and ownership.** Keep the committed offset and byte count
   across a short write or a full disk. A [fault after 511 bytes](../BENCH.md#h02b-write-experiments)
   exposed an undercount in all three trials. The isolated correction
   passed all three. [Four output races](../BENCH.md#reusing-a-file-handle-during-output)
   and [two writers, termination and denial](../BENCH.md#file-handles-on-thread-exit)
   passed on both corrected variants. The [default file tests](../BENCH.md#h02b-default-file-checks)
   preserved counts and bytes. [NODECAP](../BENCH.md#h02b-capacity-check-before-create)
   confirmed that checking capacity in KFS prevented creation of an empty
   file on error 4. [FATFSD](../BENCH.md#h02b-fatfsd-create-ordering)
   also created a file on error 8 in a host model. [Two IDE disks](../BENCH.md#h02b-fatfsd-on-the-486)
   reproduced errors 4 and 8 on both short and long names. The private
   provider checked capacity and allocated the handle first. [Normal opens,
   aliases, replacement and DOS remount](../BENCH.md#h02b-normal-fatfsd-operations)
   matched. [Trial costs](../BENCH.md#h02b-fatfsd-operation-cost) stayed
   within 0.62% of the KFS guard. [The shared check](../BENCH.md#h02b-shared-check-on-the-486)
   passed the file controls and [three main boots](../BENCH.md#h02b-shared-check-compatibility).
   [FATFSD medians](../BENCH.md#h02b-shared-check-operation-cost)
   ranged from −0.67% to +0.63% against KFS and −0.43% to +1.11%
   against I09.
2. **Durability.** [Commit errors](../BENCH.md#h02b-commit-errors)
   disappeared in both the kernel and KERNEL32. A [synchronous retry](../BENCH.md#h02b-writeback-retry)
   preserved dirty data, metadata and the pending drive flush in a
   private build. A [host cache trial](../BENCH.md#h02b-background-write-controls)
   recovered all ten simulated write failures. [Two 486 boots](../BENCH.md#h02b-background-completion-on-the-486)
   confirmed retry of reported completion failures with an open or
   already closed handle. [Two actual emulated write errors](../BENCH.md#h02b-failed-background-transfers)
   left 34680 wrong bytes on the original control, confirmed by cold read.
   The trial recovered both. [Delayed metadata retry](../BENCH.md#h02b-metadata-at-final-close)
   restored both lengths after final close but [blocked rename and delete](../BENCH.md#h02b-operations-after-close).
   One immediate retry passed those tests. Persistent faults [exhausted all 128 nodes](../BENCH.md#h02b-file-node-limit)
   and unmount dropped every pending update in a host model. [Checking
   before create and unmount](../BENCH.md#h02b-admission-and-unmount)
   preserved updates but still blocked the other volume when all files
   were open at once. [One extra node](../BENCH.md#h02b-capacity-for-a-second-volume)
   admitted one unrelated file in the model and [on a second ATA drive](../BENCH.md#h02b-two-volumes-at-the-node-limit)
   with 123 pending files. [Two simulated disks](../BENCH.md#h02b-two-disks-and-direct-writes)
   recovered after retry only when the direct path waited for transfer
   success before replacing cached bytes. [Partial transfers](../BENCH.md#h02b-partial-direct-writes)
   left five stale reads while a reference stayed open. [A refused
   write on the 486](../BENCH.md#h02b-rejected-direct-overwrite-on-the-486)
   lost 32 KiB of an earlier write on the original path. [Buffering a
   held range](../BENCH.md#h02b-direct-writes-with-a-held-sector)
   kept all reads and final contents correct in 96 host cases. A
   [17-sector transfer](../BENCH.md#h02b-partial-overwrite-on-the-486)
   preserved the pending 32 KiB in the 486 trial. The [range check](../BENCH.md#h02b-cost-of-checking-the-write-range)
   added 5.67% against the shared check. [Counting references](../BENCH.md#h02b-direct-write-fix)
   now avoids that scan unless a sector is held. The 96 KiB overwrite
   median rose 0.38% against the previous kernel and 1.42% against
   fresh I09. Keep the slowest call and repeat the suite. A [second flush failure](../BENCH.md#h02b-second-failure-during-flush)
   required retaining failed sectors for retry in a separate model.
   [Two failures on the 486](../BENCH.md#h02b-consecutive-errors-on-the-486)
   required a second correction to expose error 31 to the caller.
   [The working KIO path](../BENCH.md#h02b-commit-errors-by-disk)
   passed 96 host cases and reports failures by disk. The
   [completion checks](../BENCH.md#h02b-retry-and-delayed-completion)
   recovered the last run even after delayed notification.
   [Partial extension errors](../BENCH.md#h02b-partial-append-and-reserved-clusters)
   can leave an accepted prefix outside the length recorded at
   close. Check the caller count, reopened length, both FAT copies
   and preallocated clusters after the failure.
   [Bounded synchronous drains](../BENCH.md#h02b-partial-drains-and-full-cache)
   on dwrite still dropped failed runs. The new cache retains those
   runs, counts successful sectors and schedules a drive flush even
   when all entries are held. [Memory pressure](../BENCH.md#h02b-retry-under-memory-pressure)
   also bypassed the drain limit. The combined model preserved
   all 24 final images and let a second drive finish. [Cold reads
   on the 486](../BENCH.md#h02b-background-retry-after-cold-boot)
   matched all four files with save7 and only two with I09 or
   dwrite. [Two ATA drives](../BENCH.md#h02b-explicit-commit-on-two-ata-drives)
   gave 31 only for the affected disk on retry8 and the correct
   final bytes. [Ten file boots](../BENCH.md#h02b-retry-file-controls)
   passed with 15 clean FAT checks. Check failure on the same disk
   separately.
   [Short append](../BENCH.md#h02b-partial-append-and-reserved-clusters)
   now retains the accepted prefix and releases unused clusters.
   The model passed 29 cases. The 486 confirmed the repair after
   reopening and checking FAT16. Check a second failure while
   updating the FAT itself.
   [Simultaneous directory failures](../BENCH.md#h02b-simultaneous-directory-failures)
   retained all 128 updates in both private models.
   [Reserving the directory sector](../BENCH.md#h02b-holding-the-directory-sector)
   saved the length on last close without another read and released
   the reference on removal. Compare cache pressure and write cost
   on the 486. [IFSMgr](../BENCH.md#h02b-ifsmgr-commit-results)
   ignored all provider errors in the model. Verify a real FATFSD
   fault and retry separately from absent methods. Check
   [media replacement](../BENCH.md#h02b-media-replacement-model) with
   an actual device change indication and deletion without reopening.
   [Returning 31 on remount](../BENCH.md#h02b-remount-through-ifsmgr)
   let another provider take the volume in eight host cases.
   Check one failed request followed by a successful retry, a newer
   write to the same sector, a busy cache and a second file on the same
   volume. Verify the [pattern](../testing/win32.md#focused-file-controls)
   after flush, reopen, a cold boot and directly on the disk copy.
   Require a separate read-only FAT check. Closing a file must retain
   the existing lazy write policy.
3. **Peer progress.** [WRITEC](../BENCH.md#file-integrity-and-progress)
   stalled despite correct bytes after reboot. The [same executable](../BENCH.md#h02b-same-writec-on-four-builds)
   still stalled in FILECTRL with the final pass disabled. [Four rounds](../BENCH.md#h02b-reader-progress-across-four-builds)
   found stalls on all three builds without the pass and none with it
   enabled on the direct write fix. The [current default](../BENCH.md#h02b-write-pass-on-growth9)
   gave 63, 63 and 59 reads during the write. The control also made
   progress in these three runs. A [separate trial](../BENCH.md#h02b-write-experiments)
   reduced the median write gap from 559 to 17 ms on the guest clock.
   The [calibrated clock](../BENCH.md#checking-the-write-clock) gave
   a 43 ms peak after a drain. The [combined repeat](../BENCH.md#h02b-isolated-write-repeat)
   peaked at 44 ms during writes and 257 ms in flush. [Batches of 64 sectors](../BENCH.md#h02b-bounded-flush)
   cut the median peer gap during [synchronous writes](../BENCH.md#h02b-flush-phases)
   to 7 ms but added 43 ms to the total. [Larger batches](../BENCH.md#h02b-flush-batch-sizes)
   reduced the median overhead but increased stalls. [Reading during flush](../BENCH.md#h02b-reading-during-flush)
   gave 8 and 3 verified reads at 64 and 128 sectors. Six cold boots
   matched. [Close and reuse during flush](../BENCH.md#h02b-closing-during-flush)
   returned error 6 and preserved both files. [Between batches](../BENCH.md#h02b-failed-writes-during-flush)
   a failed write returned 31. Two failed final writes reported success
   and lost data. Private retries recovered both. Check metadata and
   drive flush failures separately.
   Preserve the same counts and measure total time in each run.
4. **Regression checks.** [Copy times recovered](../BENCH.md#h02b-four-way-read-repeat)
   and the 256 KiB slowdown [did not repeat under tracing](../BENCH.md#h02b-time-inside-file-calls-and-switches)
   with DISKWAIT=OFF. Retain the 4845 ms copy outlier. With waits on,
   [five of six pairs](../BENCH.md#h02b-timer-repeat) had slower copies
   on the earlier build without the final pass. The difference [fell below 1% on snapshots](../BENCH.md#h02b-copy-on-snapshots).
   [Nine full-copy pairs](../BENCH.md#h02b-copy-on-full-disk-copies)
   gave +2.8% against H02a. [On dwrite](../BENCH.md#h02b-direct-write-disk-and-loader)
   the _hread timer and INI gap rose in all three pairs against
   the shared check. Verify both alongside the 4288 ms median copy. [Three main boots](../BENCH.md#h02b-default-compatibility)
   passed with unchanged KERNEL32 exports. [Desktop and memory](../BENCH.md#h02b-default-desktop-and-memory)
   matched H02a within limits. Boot still exceeded fixed I09 on all four
   images. [Retry8](../BENCH.md#h02b-retry-desktop-and-memory)
   met the 17 desktop limits but cost 4 KiB at idle. The [final pass](../BENCH.md#h02b-desktop-with-the-final-pass)
   met all 17 median limits and added no page to growth9. Track the
   existing page on the 8 MiB minimum configuration without blocking
   the write or loader work on a 4 KiB difference.
   Keep FSTEST and SWAPTEST passing, repeat the 486 suite and
   check the [current write pass](../BENCH.md#h02b-write-pass-on-growth9) against the control on each change.

#### Earlier 486 controls

Use the original profiles when investigating a change in these results.

- [SE file operations](../BENCH.md#h02-controls-on-windows-98-se), the
  [plain 486 main group](../BENCH.md#h02b-main-group-on-plain-486) and
  [final WriteFile handoff](../BENCH.md#h02b-final-writefile-handoff).
- Open limits on [SE](../BENCH.md#h02b-capacity-on-windows-98-se) and
  [three FSD builds](../BENCH.md#h02b-fsdcap-on-three-kernels). Compare the
  KFS [main](../BENCH.md#h02b-capacity-check-compatibility) and
  [desktop](../BENCH.md#h02b-capacity-check-desktop) results with the shared
  [desktop](../BENCH.md#h02b-shared-check-desktop) and
  [disk measurements](../BENCH.md#h02b-shared-check-disk-and-loader).
- Direct writes under [main](../BENCH.md#h02b-direct-write-compatibility),
  [desktop](../BENCH.md#h02b-direct-write-desktop-and-memory) and
  [graphics workloads](../BENCH.md#h02b-direct-write-graphics-and-game).
- Check timing variation with [matched copies](../BENCH.md#h02b-matched-copy-profiles),
  the [4 KiB timer](../BENCH.md#h02b-4-kib-timer-repeat), [INI reads](../BENCH.md#h02b-ini-repeat)
  and all six orders of the [KFS](../BENCH.md#h02b-kfs-check-in-all-six-orders)
  and [shared](../BENCH.md#h02b-shared-check-in-all-six-orders) checks.
  For repeated loads compare [clocks in one boot](../BENCH.md#h02b-loader-clocks-in-the-same-boot),
  [timer lateness](../BENCH.md#h02b-timer-during-repeated-loads) and
  [wake locations](../BENCH.md#h02b-timer-wake-locations).

### File system follow-up

These items are independent of the scheduling decision unless a change
introduces a new failure. Preserve the known failing controls for each.

- [x] Done ([#550](https://github.com/Ultrarr/win98rw/pull/550)). Check [final close](../BENCH.md#h02b-holding-the-directory-sector)
  under cache pressure. A closed file leaves no node behind, so rename
  and deletion are not blocked. Removal of a USB disk was not repeated.
- [x] Done ([#550](https://github.com/Ultrarr/win98rw/pull/550)). Propagate real [IFSMgr commit errors](../BENCH.md#h02b-ifsmgr-commit-results).
  Test missing methods, DOS commits and the drive's own cache flush
  separately. Check two files on one disk as well as two drives.
- [x] Done ([#550](https://github.com/Ultrarr/win98rw/pull/550)), with unreadable FAT sectors in `shortwrite`. Fail a FAT update while [trimming an extension](../BENCH.md#h02b-partial-append-and-reserved-clusters)
  and check both tables. Keep device change detection separate from
  recovering a failed write on the original medium.
- [x] Done ([#808](https://github.com/Ultrarr/win98rw/pull/808)). Check [ATA buffer placement](../BENCH.md#h02b-retry-desktop-and-memory)
  when revisiting memory use. The measured extra 4 KiB is acceptable
  for the 8 MiB minimum. Continue checking for growth across runs.
  The buffers have fixed places in the kernel's image, and [the memory in use](../BENCH.md#h02b-flushes-in-parts) grows with the code only.
- [x] Done ([#587](https://github.com/Ultrarr/win98rw/pull/587)). Keep [bounded explicit flush](../BENCH.md#h02b-flush-batch-sizes)
  separate from the completed WriteFile switch. Check the final error
  and the sum of write and flush times before changing flush policy.
  [Both are measured](../BENCH.md#h02b-flush-in-the-background).

### System DLL preemption

Keep the existing shared-area exclusion by default. An explicit wait
needs a review of its callers even before timer preemption starts.
Use [the same 486 controls](../testing/win32.md#responsiveness-on-the-486)
when enabling each new operation.

| ID | State | Change and acceptance check |
|---|---|---|
| H08a | Sampled during H02–H03 | [Shared PCs with another process runnable](../BENCH.md#stage-0-follow-up) include vendor return sites. [Re-entry review](../testing/win32.md#where-to-trace-the-waits) covers the measured paths. Apply it again before each new switch point. |
| H08b | Done ([#555](https://github.com/Ultrarr/win98rw/pull/555)) | [Text conversions](../BENCH.md#h08b-text-conversions): one call held every other program up for 0.45–3.3 s on the 486, and the timer now switches inside it, with gaps of 11–13 ms as on SE. On in the ordinary build. The other calls measured there [followed](#left-from-h08b). Original check: Repeat the H08a measurement. Start with a slow computation on private data. Opt in only the reviewed region. Keep nested calls, exceptions and exits balanced. Check timer, disk wake and watchdog decisions together in [threads.inc](../../kernel/dpmi/threads.inc). Force switches at entry, inside and on exit. The peer must progress and the result must match uninterrupted execution. |
| H08c | Done ([#572](https://github.com/Ultrarr/win98rw/pull/572)) | [SendMessage](../BENCH.md#h08c-sendmessage): a program that fills a list or an edit control held every other one up until it was done, 1.8 s for 1000 strings on the 486. Others now run when the call returns to the program, with gaps of 23 ms (SE 113). No USER32 state is open there, so no window needs a reference or a lock. The other operations keep the exclusion ([left](#left-from-h08c)). Original check: Protect one USER32 operation at a time. Keep window references valid across callbacks and recheck them on return. Hold no conflicting lock across a synchronous send. In GUITEST force nested and cross-thread `SendMessage`, timeout, window destruction and handle reuse. Compare message order and return values with SE. Preserve the hung-window and Ctrl+Alt+Del checks. |
| H08d | Done ([#576](https://github.com/Ultrarr/win98rw/pull/576)) | [Drawing](../BENCH.md#h08d-drawing): one picture held every other program up for 0.6–4.6 s on the 486, a loop of 2000 lines for 2.7–5 s. Others now run when a drawing call returns to the program and between the rows of a picture that is converted or scaled, with gaps of 11–16 ms (SE up to 131). A picture call starts again from its handles after each turn and ends if they name other objects. Pixels, handles and windows were checked with forced switches and with `CIRRUSMM.DRV`. The [GD5429 on 86Box](../testing/gd5429.md#drawing-through-the-driver-h08d) followed: pixels, objects, mode changes, full-screen DOS and speed against the version before and SE, with six bugs fixed. [Long lines, polygons, fills and blits onto themselves](../BENCH.md#long-drawing-calls) followed in [#585](https://github.com/Ultrarr/win98rw/pull/585): 1.4–3.5 s became 0.07–0.3 s, with gaps of 11–14 ms. A few calls keep the exclusion ([left](#left-from-h08d)). Original check: Protect GDI object selection, DC lifetime and deletion during paint. Force overlapping paint, resize and close, then repeat with a Win16 display callback. Compare pixels, handle counts and mode restoration. Run `test-gdi32`, `test-user32`, `test-ddraw-hal` and the [GD5429 check](../testing/gd5429.md). Leave unaudited code serialized. |
| H08e | Done ([#702](https://github.com/Ultrarr/win98rw/pull/702)) | [Sharing the processor](../BENCH.md#sharing-the-processor): next to a program that calls the system in a loop, another one of the same priority got 1 to 48% of the CPU, on SE half. The thread now gives the CPU away where its call returns to the program, and one interrupted by a higher priority keeps the rest of its quantum. Check with [CPUSHARE](../testing/win32.md#sharing-the-processor). |
| H08f | Done ([#785](https://github.com/Ultrarr/win98rw/pull/785)) | [One level below a busy thread](../BENCH.md#the-rest-of-a-turn), a thread that computes got 22% of the CPU, on SE 36%: a third thread that woke ended its turn early. The turn now goes on after it: 33%. Next to two busy threads that wait for each other it got 34%, on SE 17%, now 17%. The other levels, the shares of CPUSHARE, the gaps of WNDGAP and the start of new threads stayed as they were. Check with [LOWPRIO](../testing/win32.md#below-a-busy-thread) on the 486 against SE. |
| H08g | Done ([#846](https://github.com/Ultrarr/win98rw/pull/846)) | [A game next to a busy program](../BENCH.md#a-game-next-to-a-busy-program) of its priority made 35 to 43 frames a second, on SE 54, now 60. The timer comes every 5 ms while two threads want the CPU, and the program with the active window gets about 80% of it (SE 65 to 80%). Check with W32TEST 163 and 164. Left: [Need for Speed III with ATIR3](../GAMES.md#direct3d-games-on-the-rage-pro-pci) is slower than on SE alone as well. |

#### Left from H08b

The open code is a range of addresses in KERNEL32 (vendor API 325h). To
add a function, it must read constant tables and the caller's memory only,
be entered only from the program's own code, and pass
[CALLGAP](../testing/win32.md#pauses-in-long-dll-calls)'s interleavings.

- **Other KERNEL32 calls on the caller's text**, 1 MiB each: `GetStringTypeA`
  (6.3 s), `CompareStringA` (0.8 s), `LCMapStringA` (0.4 s). Done ([#573](https://github.com/Ultrarr/win98rw/pull/573)):
  [0.24, 0.07 and 0.28 s](../BENCH.md#speed-of-text-calls), and the timer switches inside them.
  UTF-7 and the UTF-16 forms (`GetStringTypeW`, `CompareStringW`, `LCMapStringW`; 0.8 to 9 s). Done ([#787](https://github.com/Ultrarr/win98rw/pull/787)):
  [0.2 to 1.3 s](../BENCH.md#utf-16-utf-7-and-memory-calls), with the switch inside. On SE the three UTF-16 calls only fail.
- **Speed of the conversions.** UTF-16 to a code page takes 2.6 s for 1 MiB
  characters against 0.8 s on SE: a binary search for each character from 80h up.
  Done ([#573](https://github.com/Ultrarr/win98rw/pull/573)): [0.7 s](../BENCH.md#speed-of-text-calls) with a table, the same bytes for
  every code page.
- **HeapAlloc** with zeroing (90 ms for 4 MiB) and `RtlMoveMemory` (44 ms for 5 MiB, 263 up over itself). Done ([#787](https://github.com/Ultrarr/win98rw/pull/787)):
  [fresh memory is not cleared again](../BENCH.md#utf-16-utf-7-and-memory-calls), as on SE, and the timer switches inside the clearing and
  the moving. The heap's own lists keep the exclusion.
- A program that only calls such functions in a loop still lets others run
  only when a tick falls into its own code. Done ([#702](https://github.com/Ultrarr/win98rw/pull/702)):
  they run [when the call returns](../BENCH.md#sharing-the-processor).
- A thread that slept, of the same priority as two busy ones, ran up to 70 ms late (SE 6 to 25). Done ([#714](https://github.com/Ultrarr/win98rw/pull/714)):
  [up to 20, on average 10](../BENCH.md#sleeping-next-to-busy-programs). A thread that waits for an event of a busy one ran when that one's
  quantum ended, up to 20 ms later, on SE at once. Done ([#729](https://github.com/Ultrarr/win98rw/pull/729)): [it runs before the signalling call returns](../BENCH.md#answering-a-busy-program).
  One of a lower priority than the busy one waited for up to 2 s, on SE about 30 ms. Done ([#760](https://github.com/Ultrarr/win98rw/pull/760)): [about 10 ms on average, as there](../BENCH.md#below-a-busy-program).

#### Left from H08c

`take_turn` in [msg.c](../../w32/user32/msg.c) is the last act of a call that
the program's own code made, so it needs no review of windows or
callbacks: the timer could switch at the program's next instruction anyway.
Any other call can get it the same way (`USER_TURN` in [user.h](../../w32/user32/user.h)), after a measurement with
[WNDGAP](../testing/win32.md#pauses-in-window-operations). It does nothing for
a single long call. Not started, with the longest gap on the 486:

- **`EndDeferWindowPos` for 100 controls** (2.4 s): Done ([#574](https://github.com/Ultrarr/win98rw/pull/574)). [The batch is
  now one operation](../BENCH.md#enddeferwindowpos), 57 ms where SE needs 280 ms, with
  SE's order of messages. It still lets nobody run inside. The pixels of a child that only
  moved: Done ([#657](https://github.com/Ultrarr/win98rw/pull/657)). [They are copied as on
  SE](../BENCH.md#pixels-that-go-along), and the longest gap is SE's 111 ms.
- **One long call**: `CharToOemBuffA` and back for 256 KiB (470 ms, 384 since its
  conversions [got faster](../BENCH.md#speed-of-text-calls)), the first painting of 100 controls (118 ms).
  Less work helps the first more than a switch inside it. The text calls
  touch the caller's memory and tables only, as [H08b](#left-from-h08b)'s do.
  Not done on purpose: programs convert strings, not 256 KiB at once, and the first painting is close to SE's 105 ms.
- **Typing into a long text**: breaking 30000 characters into lines after a change
  (about 70 ms for each character typed; SE 7 ms). Done ([#577](https://github.com/Ultrarr/win98rw/pull/577)):
  [3.4 ms](../BENCH.md#lines-of-an-edit-control), with SE's line breaks. After a jump of
  the caret SE sometimes scrolled one line further. Done ([#659](https://github.com/Ultrarr/win98rw/pull/659)): the caret
  [stands at the end of a broken line](../testing/win32.md#messages-of-an-edit-control) after an edit and End. 1 of 1012 edits
  still scrolls differently (18 before). Done ([#671](https://github.com/Ultrarr/win98rw/pull/671)): the arrows with a
  selection, [words and double clicks](../testing/win32.md#messages-of-an-edit-control) as on SE.
- **DrawText on a long text**: measuring 30000 characters (223 ms; SE 142 ms), and the height of a text
  of more than 128 lines was wrong. Done ([#580](https://github.com/Ultrarr/win98rw/pull/580)):
  [66 ms](../BENCH.md#drawtext), any number of lines, with SE's line breaks and flags.
- **DrawText on labels and ellipses**: short labels, cut texts and a long text in a small box were slower than on SE.
  Done ([#584](https://github.com/Ultrarr/win98rw/pull/584)): [labels 1.7 to 2.9 times faster, ellipses 1.8 to 4.9 times](../BENCH.md#drawtext-labels-and-ellipses).
  Left: on the screen, ellipses with `DT_NOPREFIX` and paths take 7 to 14% longer than on SE.
  Done ([#605](https://github.com/Ultrarr/win98rw/pull/605)): [2 to 12% less than on SE](../BENCH.md#drawtext-black-text).
- **Loops of other short calls**: `CreateWindowEx` and `DestroyWindow` (77 ms
  for 20 windows), `wsprintf` (98 ms for 3000). Done ([#645](https://github.com/Ultrarr/win98rw/pull/645)): [gaps of 11–15 ms](../BENCH.md#windows-and-drawing-of-user32),
  also for the calls that show, move, update and scroll windows.

#### Left from H08d

Any other GDI32 call that programs make in loops can get `GDI_TURN`
([gdi.h](../../w32/gdi32/gdi.h)) after a measurement with
[GDIGAP](../testing/win32.md#pauses-in-drawing). A call may stop in the middle only
if it can start again from its handles past the work that is done, as `struct part`
does for pictures. Not started:

- **One long call.** Done for lines, polygons, flood fills, `PatBlt` and blits onto the same
  surface ([#585](https://github.com/Ultrarr/win98rw/pull/585), [results](../BENCH.md#long-drawing-calls)).
  Still in one go: paths and curves (`StrokePath`, `FillPath`, `PolyBezier`), ellipses and
  rectangles, a copy through a clip region of many rectangles (43 ms), a stretch onto the same surface.
  Done ([#687](https://github.com/Ultrarr/win98rw/pull/687)): [gaps of 11 to 40 ms where they were up to 1.4 s](../BENCH.md#curves-paths-regions-and-stretches-onto-themselves), most of them faster too.
  Left: `CreateDIBSection` clears a large bitmap in one go (0.1 s for 600×400); fills of regions and arcs with wide pens take 1.7 to 1.9 times SE's time,
  a DIB through a region 3 times, mirrored stretches onto the same surface 3.5 to 5.6 times (691 ms, SE 123).
  Done ([#693](https://github.com/Ultrarr/win98rw/pull/693)): [mirrored stretches 128 ms](../testing/gd5429.md#the-screen-onto-itself), with SE's pixels at 8 and 24 bits too.
  Done ([#695](https://github.com/Ultrarr/win98rw/pull/695)): [regions, wide pens and `CreateDIBSection`](../BENCH.md#regions-wide-pens-and-large-dib-sections): `FillRgn` 86 ms (was 641, SE 378), arcs 19 (161, SE 87), a DIB through a region 224 (830, SE 277), the section 1 (78, SE 5).
  Done ([#703](https://github.com/Ultrarr/win98rw/pull/703)): [raster operations with a brush and `GetDIBits`](../BENCH.md#raster-operations-with-a-brush-and-getdibits): an ellipse with `R2_XORPEN` 20 ms (was 53, SE 22), `BitBlt` with `PSDPxax` 16 (80, SE 17), `GetDIBits` 45 (160, SE 49).
  Found on the way: `BitBlt` and DIBs of 8 bits onto 16, 24 and 32 went pixel by pixel. Done ([#710](https://github.com/Ultrarr/win98rw/pull/710)): [600×400 in 28 to 37 ms](../BENCH.md#pictures-of-8-bits-on-deeper-surfaces) (was 138 to 149, SE 33 to 39).
  Left: 16×16 pictures into DIB sections take 0.11 to 0.14 ms (SE 0.08 to 0.09), raster operations of 8-bit pictures at 32 bits 67 to 84 ms (SE 48 to 69).
  Done ([#715](https://github.com/Ultrarr/win98rw/pull/715)): [16×16 in 0.06 to 0.08 ms](../BENCH.md#small-pictures-and-raster-operations-of-8-bit-pictures), the operations 28 to 54 (SE 48 to 64).
  Left: 16×16 with a raster operation and a pattern brush takes up to twice SE's time (0.21 to 0.34 ms, SE 0.13 to 0.27).
  Done ([#767](https://github.com/Ultrarr/win98rw/pull/767)): [0.12 to 0.17 ms](../BENCH.md#small-pictures-under-pattern-brushes) with a one-bit pattern (SE 0.13 to 0.18); hatches and patterns of colours, up to six times SE's time before, take up to 17% longer than on SE.
  Done ([#829](https://github.com/Ultrarr/win98rw/pull/829)): [up to 5% longer](../BENCH.md#hatches-and-patterns-of-colours-at-16-and-24-bits).
- **Hatched brushes** (`CreateHatchBrush`) filled with their plain colour, without the hatch.
  Done ([#591](https://github.com/Ultrarr/win98rw/pull/591)): [patterns, background mode and brush origin](../cleanroom/hatches.md)
  as on SE in all bitmap formats and on the screen. The same probe found the chord line of `Pie` and
  `Chord`, `StretchBlt` from a monochrome bitmap with a brush and solid brushes on 1-bit surfaces:
  Done ([#607](https://github.com/Ultrarr/win98rw/pull/607)), [rules](../cleanroom/paths.md).
- **A Windows 98 display driver** is asked for solid fills at 8 bits a pixel, copies and some text only.
  Done ([#594](https://github.com/Ultrarr/win98rw/pull/594)): fills at all depths, inversions and patterns go to the driver,
  stretching is faster in GDI32 ([GD5429](../testing/gd5429.md#fills-inversions-patterns-and-stretches),
  [S3](../testing/s3.md#drawing-through-the-driver)). Lines too since then: Done ([#600](https://github.com/Ultrarr/win98rw/pull/600)): [solid lines one pixel
  wide](../testing/s3.md#lines-text-and-dibs) go to the driver. The S3 draws them, the GD5429 has no line engine.
  Left on the S3, which SE also gives to the driver: outlines of ellipses and rectangles (2000 `Rectangle` 482 ms, SE 65;
  200 ellipses 782, SE 72), and blits from memory (3000 small ones 329, SE 85). With a mixing raster operation the corners of a
  `Rectangle` differ from SE there, and some dashed lines with `R2_MERGEPEN` start at another place of the pattern.
  Done ([#637](https://github.com/Ultrarr/win98rw/pull/637)): [97, 82 and 125 ms](../testing/s3.md#shapes-and-pictures-from-memory), SE's corners, and the dashes,
  which [clipping](../cleanroom/pens.md#dash-styles) had moved.
  Left: a call into the driver costs 26 to 45 µs, on SE 15 to 30; `RoundRect` (341 ms, SE 174). Done ([#649](https://github.com/Ultrarr/win98rw/pull/649)):
  [20 to 38 µs, SE 14 to 38, copies and lines as fast as there; `RoundRect` 139 ms](../testing/s3.md#the-price-of-a-call). Small fills still take 6 µs more than on SE.
  Left: bitmaps that programs draw on stay in our memory, on SE they are in video memory at 8 bits a pixel.
  Done ([#660](https://github.com/Ultrarr/win98rw/pull/660)): they [move there when it pays](../testing/s3.md#bitmaps-that-programs-draw-on), 1.2 to 12 times faster on the S3 for
  parts of the screen that are saved, moving pictures and lines; text and DIBs stay in memory, where they are as fast as before. On the GD5429 SE has them in memory too.
  Left: conversions to 8 bits a pixel with other colours take 1.8 to 11 s for 600×400 (`BitBlt` to a DIB section, `GetDIBits` from 16 bits; SE 0.06 to 0.12).
  Done ([#665](https://github.com/Ultrarr/win98rw/pull/665)): [0.05 to 0.14 s, with SE's choice of colours](../testing/s3.md#pictures-brought-to-8-bits); a bitmap copied onto itself
  through a complicated region (SCRPAINT's "region", 5.4 s on the GD5429 at 8 bits) had another cause and is done too.
  Left: `GetDIBits` with `DIB_PAL_COLORS` and to one bit differs from SE.
  Done ([#670](https://github.com/Ultrarr/win98rw/pull/670)): [SE's tables and its black and white](../cleanroom/colours.md#getdibits), 600×400 to one bit in [0.06 to 0.13 s](../testing/s3.md#pictures-brought-to-8-bits) (before 0.4 to 1.6, SE 0.04 to 0.11).
  Left: `GetDIBits` to 4 bits from 16 and more takes 1.0 to 1.2 s for 600×400, on SE 0.06 to 0.12.
  Done ([#672](https://github.com/Ultrarr/win98rw/pull/672)): [0.08 to 0.15 s](../testing/s3.md#pictures-brought-to-8-bits), with the same colours.
  Found on the way: with S3MM.DRV a DirectDraw depth change by another program than the desktop ended in a protection fault.
  Done ([#596](https://github.com/Ultrarr/win98rw/pull/596)): [both directions pass](../testing/s3.md#depth-change-from-another-program-than-the-desktop) on the S3 and the GD5429.
- **Colours.** At 16 bits a pixel SE's pens and text are one step of 5 bits darker, and at 8 bits a DIB gets
  other palette entries for the same colours. Done ([#643](https://github.com/Ultrarr/win98rw/pull/643)): [the rules](../cleanroom/colours.md) measured on SE
  with the GD5429, S3 and 3dfx drivers and followed in pens, text, brushes, colour tables, pixels and one-bit bitmaps.
  [CLRPROBE](../testing/gd5429.md#colours) finds SE's pixels on the GD5429 and S3 screens and in memory; what one driver alone does is written down, not copied.
- **Speed.** Conversions went pixel by pixel. Done ([#600](https://github.com/Ultrarr/win98rw/pull/600)): rows at a time, `SetDIBitsToDevice` from 24 bits
  437 ms (was 1260, SE 167), `GetDIBits` 134 (954, SE 79), text on the screen 730 (1309, SE 349).
  [What the gap to SE consisted of](../testing/gd5429.md#where-the-time-went). `CreateDIBitmap` from 24 bits took
  3.5 times as long as on SE, `StretchBlt` 4 to 5 times. Done ([#639](https://github.com/Ultrarr/win98rw/pull/639)): [441 ms (SE 625) and 41 ms (SE 46)](../testing/gd5429.md#scaled-pictures-and-24-bit-bitmaps).
  Left: tall lines on the GD5429 take twice as long as on SE (page faults of the bank windows).
  Done ([#663](https://github.com/Ultrarr/win98rw/pull/663)): [531 ms for 2000 (was 874, SE 426), upright 98 (784, SE 85), XOR 1091 (5145, SE 1047)](../testing/gd5429.md#tall-lines).
  Then without faults ([#668](https://github.com/Ultrarr/win98rw/pull/668)): 396 ms, upright 78, polylines 248 (SE 270); at 16 bits 493 (SE 496).
  Left: XOR lines took 4% longer than on SE, 10% at 16 bits. Done ([#673](https://github.com/Ultrarr/win98rw/pull/673)): [855 ms (SE 1047), at 16 bits 943 (SE 1117)](../testing/gd5429.md#raster-operations),
  with SE's pixels on this card.
  Left: at 24 bits lines took three to seven times as long as on SE, and at all depths dashes with raster operations and lines through a region 2.5 to 5 times.
  Done ([#712](https://github.com/Ultrarr/win98rw/pull/712)): [764 ms at 24 bits (was 3311, SE 863), XOR 1660 (6062, SE 2427)](../testing/gd5429.md#lines-at-24-bits-a-pixel-dashes-and-clipped-lines),
  dashed XOR and clipped lines at SE's speed or faster too, with SE's pixels.
  Left: text at 24 bits (2.5 times SE's time) and reading the screen into a 32-bit DIB section there (1.7 times).
  Done ([#717](https://github.com/Ultrarr/win98rw/pull/717)): [text 139 ms (was 492, SE 197), reading 670 (1665, SE 956)](../testing/gd5429.md#text-and-copies-at-24-bits-a-pixel); the lines of #712 have SE's pixels with 2 MiB too.
  Left: at 16 bits copies between the screen or a bitmap and a 32-bit DIB section take 1.3 to 2.4 times SE's time.
  Done ([#723](https://github.com/Ultrarr/win98rw/pull/723)): [the screen into 32 bits 524 ms (was 2678, SE 1331), back 449 (1639, SE 688)](../testing/gd5429.md#copies-between-16-and-32-bits-a-pixel), the same pixels.
  Left: at 8 bits rectangles of a colour outside the palette take twice SE's time.
  Done ([#767](https://github.com/Ultrarr/win98rw/pull/767)): [21 ms (was 57, SE 27)](../testing/gd5429.md#rectangles-of-mixed-colours-and-patterns), hatches and patterns 20 to 22 (65 to 211, SE 20 to 27), the same pixels.
  Left: `SetDIBitsToDevice` with a part of a top-down DIB, and some `SetDIBits` of a few rows of one, leave other pixels than on SE at 16 bits.
  Done ([#728](https://github.com/Ultrarr/win98rw/pull/728)): [SE's rules for rows, places and answers](../cleanroom/dib-rows.md), at all depths.
  Left: in QEMU `SetDIBitsToDevice` of a whole 640×480 picture takes longer than on SE from 4 bits (225 to 247 ms, SE 18 to 32), from 16 to 8 bits
  (782 ms, SE 56) and from RGB555 to an RGB565 screen (220 ms; SE's screen was RGB555 there, 6 ms).
  Done ([#741](https://github.com/Ultrarr/win98rw/pull/741)): [42 to 72, 100 and 54 ms](../BENCH.md#whole-dibs-of-4-and-16-bits), the same pixels. Up to four times SE's time is left.
  Done ([#894](https://github.com/Ultrarr/win98rw/pull/894)): [4 bits in 22 to 57 ms](../BENCH.md#whole-dibs-of-4-and-16-bits); on the GD5429 [at most 5% longer than SE](../testing/gd5429.md#one-bit-patterns-and-repeated-fills) from any depth.
  Left: copies of the screen onto itself with raster operations are drawn by the CPU, where SE has the chip do it.
  Done ([#693](https://github.com/Ultrarr/win98rw/pull/693)): [the call takes 43 µs for 300×300 (was 51 ms, SE 38)](../testing/gd5429.md#the-screen-onto-itself), and stretches of the screen onto itself have SE's pixels.
  Left: `StretchBlt` between two surfaces at 8 and 24 bits, and at 32 bits onto itself, was not compared with SE; it samples in another way.
  Done ([#699](https://github.com/Ultrarr/win98rw/pull/699)): [18,340 random stretches](../testing/gd5429.md#pictures-stretched-onto-the-screen) at 8, 16, 24 and 32 bits have SE's pixels, but for 14 explained ones; within 2% of the speed before, except where pixels are now joined.
  Left: reductions of 24-bit and 8-bit DIBs with `BLACKONWHITE` onto 24 and 32 bits take up to 19% longer than on SE. Plain ones between equal depths do too in QEMU: enlarged 34 ms at 8 bits (SE 14), 41 at 32 (SE 21), reduced 24 (SE 4) and 25 (SE 6); not measured on a card.
  Done ([#706](https://github.com/Ultrarr/win98rw/pull/706)): [GDI32 makes code for the row](../testing/gd5429.md#stretches-with-code-made-for-the-row): enlarged 9 ms at 8 bits, 18 at 32, reduced 4 and 6; on the GD5429 all kinds are faster than on SE at 8, 16 and 24 bits.
  Left: in QEMU 16×16 pictures take up to 7% longer than on SE, an 8-bit DIB reduced onto 16 bits 9%.
  Done for the 16×16 ones ([#715](https://github.com/Ultrarr/win98rw/pull/715)): [at least 10% faster than on SE](../BENCH.md#small-pictures-and-raster-operations-of-8-bit-pictures). The reduced DIB takes 4% longer in the same runs, others up to 3%.
  Left: random lines with raster operations and dashes had other pixels than on SE at 8 and 16 bits. Done ([#669](https://github.com/Ultrarr/win98rw/pull/669)): SE's
  [rules for regions of many rectangles](../cleanroom/pens.md#many-clip-rectangles) and for colour tables; [what is left](../testing/gd5429.md#random-lines-against-se) are defects of SE and its driver.
- **Writing files.** A new file of 5 MB took 2.1 to 2.5 s, on SE 0.1 to 1.1 s, which keeps more of it in its cache. That was most of
  what SCRPAINT took longer in all. Done ([#604](https://github.com/Ultrarr/win98rw/pull/604)): the cache borrows free memory for changes, and PIO disks move
  32 bits at a time. 5 MB now take [0.2 to 0.35 s](../BENCH.md#writing-files), and other programs' pauses during writes fell from 50–77 ms to 2–4.
  Left: SE's cache also keeps more of what was read; a thread that only calls `GetTickCount` can hold up another one's disk wait (done with [H08e](../BENCH.md#sharing-the-processor));
  a physical disk.
- **Memory right after a big write.** Done as a control ([#606](https://github.com/Ultrarr/win98rw/pull/606)): a program that writes 5 MB and at once wants most
  of the memory waits 1.5 to 3.3 s longer on the emulated 20CT, [on Windows 98 SE 2.8 to 4.4 s](../BENCH.md#memory-right-after-a-big-write), so the
  cache stays as it is.
- **Next to a busy thread** of the same program that thread stood still once for 0.33 to 0.55 s when nearly all memory was taken (SE 45 ms), and
  5 MB written on 8 MiB took 9.7 s (SE 2.8). Done ([#610](https://github.com/Ultrarr/win98rw/pull/610)): 0.08 s and 1.9 s.
  [The causes](../BENCH.md#next-to-a-busy-thread): the swap file was made in one piece, quanta that ended inside the kernel were lost, and
  every 32 KiB of a write gave the other thread a whole quantum. With less than 512 KiB free the write still
  went past the cache, and a thread that touched swapped pages inside a system DLL kept the CPU. Done ([#648](https://github.com/Ultrarr/win98rw/pull/648)):
  [with all memory taken](../BENCH.md#with-all-memory-taken) the write takes 5.7 s (was 8.6, SE 6.2) and the longest pause is 0.17 s (was 1.7, SE 0.08).
  Left: one call that touches many swapped pages cannot be interrupted: the shell in USER32 (up to 0.5 s once), a solid fill in GDI32.
  Done for the shell ([#687](https://github.com/Ultrarr/win98rw/pull/687)): it was [the taskbar's clock, once a minute](../BENCH.md#the-taskbars-clock-with-all-memory-taken). Its pages come back while others run; 0.21 to 0.27 s remain.
- `FillRect`, `DrawText` and the other drawing calls of USER32 do not
  give the CPU away. A program that also calls GDI32 does it there. Done ([#645](https://github.com/Ultrarr/win98rw/pull/645)): [gaps of 11–13 ms](../BENCH.md#windows-and-drawing-of-user32).
  Left, found by the same probe on the VBE screen of QEMU: `InvertRect` of 80×30 pixels takes 0.8 ms and `DrawFocusRect` 1.15 ms, on SE 0.01 and 0.08.
  Done ([#651](https://github.com/Ultrarr/win98rw/pull/651)): [0.14 and 0.06 ms](../BENCH.md#inverting-rectangles), SE without its accelerator 0.15 and 0.26, and 0.02 and 0.06
  with a display driver. Frames have [SE's dots and colours](../cleanroom/inverting.md).
  `LB_SELITEMRANGEEX` with the same first and last item selected it here, on SE it does not: Done ([#659](https://github.com/Ultrarr/win98rw/pull/659)).
  Left: large focus frames through a driver (260 µs, SE 80). Done ([#654](https://github.com/Ultrarr/win98rw/pull/654)), [80 µs](../BENCH.md#large-focus-frames).

## Other gaps

- [x] Done (#586): programs on a CD are paged in from their files, with
  Windows 98's question when the disc is gone
  ([SWAP.md](../SWAP.md#pages-from-a-cd-rom)). Those on drives DOS or a VxD
  serves are still read whole when they start, since a page fault cannot
  enter DOS ([why](../SWAP.md#drives-that-stay-read-whole))
- [x] Done (#615): the exports of Windows 98's KERNEL32 and GDI32 that
  programs, drivers and installers may ask for, as SE answers them:
  fibers, write watching, the client side of named pipes, protection and
  queries of another process's memory, device power, wide-character
  stubs, colour spaces, `.FOT` files, miter limits
  ([Less common exports](../testing/win32.md#less-common-exports))
- [x] Done (#627): names on a B: that is not there no longer stop the
  system, and `VirtualAlloc`, `VirtualProtect`, `VirtualFree` and
  `VirtualQuery` follow SE's rules for protections and types
  ([Less common exports](../testing/win32.md#less-common-exports))
- [x] Done (#634): a DLL named by its path is that file even if another
  DLL of the same name is loaded, and the search order, `FreeLibrary` and
  `GetModuleHandle` follow SE
  ([DLLs of the same name](../testing/win32.md#dlls-of-the-same-name)).
  Share modes between opens of one file, the attributes of a file created
  again ([disk.md](../cleanroom/disk.md)) and the protection of mapped views
  do too
- [x] Done (#620): `DefineDosDeviceA` and SUBST drives for Win32 and DOS
  programs ([subst.md](../cleanroom/subst.md)), `FatalExit`, `UTRegister`
  and `UTUnRegister`, and KERNEL32's ordinals 93 to 98, the
  [Win16 lock](../cleanroom/win16-thunks.md#72-the-win16-lock) that S3,
  Matrox and Trident display drivers import
- [x] Done (#955): `MSIMG32.DLL`, which was missing: `AlphaBlend`,
  `TransparentBlt` and `GradientFill` with SE's answers and arithmetic, no
  slower than SE in any case measured
  ([msimg32.md](../cleanroom/msimg32.md))
- What is left of KERNEL32 and GDI32 is not planned. The import tables of
  the driver pack name none of it; on SE only the system's own DLLs do:
  - the 16-bit callback thunks (`AllocLSCallback`, `AllocSLCallback`,
    `FreeLSCallback`, `FreeSLCallback`, `GetLSCallbackTarget`,
    `GetSLCallbackTarget`, `GetLSCallbackTemplate`,
    `GetSLCallbackTemplate`, `IsLSCallback`, `IsSLCallback`, `Callback4`
    to `Callback64`): used by dial-up networking, telephony and SE's
    16-bit USER, which we do not have; undocumented
  - `CloseSystemHandle`, `CreateKernelThread`, `RegisterSysMsgHandler`,
    `SignalSysMsgHandlers`: calls between KERNEL32 and SE's own kernel
    parts, which are built differently here
  - `_DebugOut`, `_DebugPrintf`, `dprintf`: text for the debugging Windows
  - GDI32's `GdiPlayDCScript`, `GdiPlayJournal`, `GdiPlayScript` and
    `gdiPlaySpoolStream`: the print spooler
  - `ByeByeGDI`, `pfnRealizePalette`, `pfnSelectPalette`: set up by SE's
    USER32 for its own GDI32
  - KERNEL32's other ordinals (1 to 92, 99 to 122) and GDI32's 100 to
    104: no driver of the pack imports them
- [ ] Colour matching itself (ICM can be turned on nowhere)
- [x] Done (#803): the [miter limit in metafiles](../cleanroom/pens.md#pens-and-the-miter-limit-in-metafiles):
  recorded, played and refused as on SE
- [x] Done (#805): wide pens in paths where the two axes have different scales, in a
  mapping mode and in a metafile played into a rectangle of other proportions: the line is
  [wider along the axis with the larger scale](../cleanroom/paths.md#curves-and-wide-pens), as on SE
- [x] Done (#641): the exports of Windows 98's USER32 that no program
  had asked for, as SE answers them: 140 that only fail (most of them
  wide-character calls), WinEvents (`SetWinEventHook`), `DrawCaption` and
  `DrawCaptionTemp`, `DrawMenuBarTemp`, `DragObject`, `SetSystemCursor`,
  `SetSysColorsTemp`, `BlockInput`, `EndTask`, `SysErrorBox`,
  `ShowWindowAsync`, `GetMouseMovePoints`, `AlignRects` and others
  ([Less common exports of USER32](../testing/win32.md#less-common-exports-of-user32))
- What is left of USER32 is not planned, because it joins the parts of
  Windows 98 itself, which are built differently here:
  `ClientThreadConnect`, `InitSharedTable`, `InitTask`,
  `UserClientDllInitialize` and `UserSignalProc` (KERNEL32 calls them as
  processes and threads start and end), `RegisterSystemThread` and
  `RegisterTasklist` (its shell and task list), `WNDPROC_CALLBACK` (the
  address of a thunk to 16-bit window procedures)
- [x] Done (#766): small errors the refactoring found, as SE answers:
  [strftime, StrToInt and streams in memory](../testing/win32.md#strftime-strtoint-and-streams-in-memory),
  [GetDeviceID](../directx/dsound.md#capture), MCI's codes for files it
  cannot read, WDM drivers with a missing import, CD reads into planar
  video memory
- [x] Done (#770). [TWNO and TWLEFT](../WDM.md#tests) cover a failed
  `DriverEntry` with and without a pending timer. Work items: Done
  ([H28](#driver-and-file-lifetimes), #773).
- [x] Done (#769). [Locked byte ranges](../testing/win32.md#locked-byte-ranges)
  cover `LockFile`, `UnlockFile` and INT 21h AH=5Ch on the tested FAT paths.
  [H29](#driver-and-file-lifetimes) adds inherited handles with duplicates.
- [x] Done (#783). Byte ranges on the drives of other file system drivers:
  the FSD's lock function is called, and
  [IFSMgr's lock services](../cleanroom/ifsmgr.md#locked-byte-ranges-and-share-modes)
  (`IFSMgr_LockFile` and the others) answer as on SE
- [x] Done (#783). FAT drives that IOS serves check the share modes of
  `CreateFile` between Win32 programs, and deleting an open file there
  gives error 5, as on SE
- [x] Done (#783). A view of a file that IOS or a file system driver serves
  is [read page by page](../SWAP.md#pages-of-files): with locked bytes in it
  only their page cannot be read, as on SE
- [x] Done (#788). Filling a FAT32 disk through SE's own VFAT.VXD (`VFAT=` of
  [`scripts/fatvol.sh`](../cleanroom/fatfsd.md#fat12-and-fat32)) stopped in
  about half of the runs. VFAT works with interrupts on, and the kernel now
  [allows for that as SE does](../cleanroom/vxd-services.md#143-events-and-time-outs-register-based)
- [x] Done (#795). `GetFileTime` gives the creation time and the last use,
  not the last write three times, `SetFileTime` sets them, and closing a file
  makes its last use today, [as on SE](../testing/win32.md#the-times-of-a-file).
  Done (#798): the same for [DOS and Win16 programs](../cleanroom/lfn.md#the-times-of-an-open-file)
  (INT 21h AX=5704h to 5707h), compared with SE call by call (TIMEPROB).
  Files on diskettes have all three since the kernel [serves them](../cleanroom/disk.md#11-diskettes)
- [x] Done (#825). Small differences from SE, measured there first: My
  Computer lists [Control Panel](../testing/shell.md#control-panel-in-my-computer)
  and `ShellExecuteEx` opens item ID lists; [damaged MIDI files](../testing/sound.md#damaged-midi-files)
  are refused; a WDM driver whose start failed [stays loaded and is told to stop](../WDM.md).
  My Computer does not list Printers: Egor's decision of 25.12.2026
- [x] Done (#834). A program that looks for a printer or a modem is told that
  there is none [as on Windows 98 SE](../cleanroom/no-printer.md): the
  spooler, printing dialogs, `CreateDC` for a printer, ports that the
  machine lacks, device classes and `RASAPI32.DLL`, in 16-bit code too,
  compared call by call (APIPROBE, NODEV16)
- [ ] The Winamp browser window stays empty (it hosts Internet Explorer)
- [x] Done (#790). 16-bit code gets [long file names](../cleanroom/win16-thunks.md#41-long-file-names)
  from INT 21h AX=71xxh, compared with SE call by call (LFNPROBE). Win16 has
  only what drivers, their installers and thunked DLLs call; a missing
  entry is a logging stub that returns 0
  ([cleanroom/win16-thunks.md](../cleanroom/win16-thunks.md) §7). Serial
  ports and printing for 16-bit code are not planned: they
  [answer](../cleanroom/no-printer.md#16-bit-code) that there is nothing
