# Plan and status

Status as of 2026-12-01, after PR #66. PR numbers are given so that the
discussions can be found on GitHub.

## Goal and approach

Windows 98 stands on two layers: the VMM32 kernel with its VxD drivers,
and real-mode DOS underneath. win98rw first replaces VMM32 and keeps DOS
(FreeDOS), so that real Windows 98 drivers and DOS games serve as
compatibility tests as early as possible. On top of the kernel come our
own Win32 layer, our own shell and our own system programs, then DirectX
and drivers for specific hardware. Speed and memory are compared with a
reference Windows 98 ([BASELINE.md](BASELINE.md)).

What the system will not have: Internet Explorer, help, networking,
wizards. Our own programs: a shell with a taskbar, a file manager, a
control panel, a DOS window. The media player and the image viewer are
third-party (Winamp, IrfanView).

## Stages

| # | Stage | Status |
|---|---|---|
| 1 | Test bench: container build, CI, tests in QEMU, 86Box profiles, reference Windows 98 measurements | done |
| 2 | Kernel instead of VMM32: V86, XMS, DPMI, several DOS machines, DOS windows for the GUI | mostly done |
| 3 | VxD drivers: LE loader, VMM services, built-in VPICD/VDMAD/VXDLDR/V86MMGR/CONFIGMG/VDD, registry and SYSTEM.INI | mostly done |
| 4 | Win32: KERNEL32, MSVCRT, GDI32, USER32, ADVAPI32, COMCTL32, COMDLG32, SHELL32, processes, threads, SEH; Winamp and IrfanView | in progress: per-process current directory, WM_ACTIVATEAPP |
| 5 | Shell and programs: SHELL, FM, CONTROL, REGEDIT, DOS window | first versions done |
| 6 | DirectX 1–9 and display and sound drivers ([directx/plan.md](directx/plan.md), stages DX-0…DX-10) | in progress: every DirectX interface runs on the software paths (DirectDraw, DirectSound, DirectInput, Direct3D 3–9, DirectMusic, DirectShow, retained mode); left: chip drivers (2D in review, 3D not started), native display drivers beyond Cirrus, the laptops |
| 7 | Real hardware and speed: 86Box, laptops, profiling | started: measurements on every CI run, profiler, 86Box profiles |

## In progress now

These directions run in parallel, each with its own documents; here are
only the links.

| Direction | What is being done | Documents |
|---|---|---|
| Win32 | per-process current directory, WM_ACTIVATEAPP, waitable timers | this file, stage 4 |
| Native Windows 98 display drivers (DX-10) | Win16 host, VDD and DIB engine done; the Cirrus driver sets the mode and GDI32 hands it fills, screen copies and text (`W98RW_DISPLAY`); next: stretching and cursors, DirectDraw through the driver's HAL, the laptops' other chips | [directx/plan.md](directx/plan.md#stage-dx-10-hosting-native-windows-98-drivers-xl-a-decision), [cleanroom/win16-display.md](cleanroom/win16-display.md), [cleanroom/vdd.md](cleanroom/vdd.md) |
| DirectDraw (DX-2) | DirectDraw 1–7 on the software HEL done (`DDRAW.DLL`, `DXTEST`); next: the driver's HAL | [directx/plan.md](directx/plan.md#stage-dx-2-directdraw-on-the-hel-l---first-priority) |
| Direct3D (DX-6, DX-8) | Direct3D 3–7 with a software rasterizer done, with mipmaps, stencil, managed textures, 8-bit targets; compared with Windows 98; Direct3D 8 and 9 on the same device, with vertex shaders; next: chip drivers (DX-7), pixel shaders | [directx/d3d.md](directx/d3d.md), [directx/d3d8.md](directx/d3d8.md) |
| WINMM and DirectSound (DX-3) | `WINMM.DLL` with five chip drivers, FM MIDI and the MCI sequencer and waveaudio, recording, `DSOUND.DLL` on a software mixer with capture done; next: MCI CD audio, native DS-XG | [directx/plan.md](directx/plan.md#stage-dx-3-directsound-l) |
| DirectInput (DX-4) | `DINPUT.DLL`/`DINPUT8.DLL` with the keyboard and mouse on the kernel's input queue and game port joysticks (WINMM `joy*`, calibration in the registry, a control panel page) done (`DITEST` driven through the QEMU monitor); next: the joystick in 86Box and on hardware | [directx/dinput.md](directx/dinput.md) |
| Speed | measurements on every CI run and the profiler done; every row, the idle CPU too, beats Windows 98 on all three profiles; file calls go to the kernel's own disk driver and cache | [BENCH.md](BENCH.md) |
| Reliability | running out of memory fails one request instead of stopping the kernel, memory is charged when it is committed, bad pointers and stacks of a client fault the client; a failed DLL load is undone, the registry is written soon after a change, open files, a current directory for each process, the memory hole at 15 MiB; next: the fixed tables | this file, "Reliability" |
| Cyrillic | code pages, fonts, keyboard layout and Russian text in the programs done; next: the 866 DOS font and KEYB | [NLS.md](NLS.md) |
| 86Box | test machines close to the laptops | [../86box/README.md](../86box/README.md), [TESTING.md](TESTING.md) |

## Stage 1. Test bench

- [x] Toolchain in a container, `Makefile`, CI with floppy images (#1).
  Since #16 the compilers and QEMU are built from source of the latest
  releases: GCC 16.2, binutils 2.47, mingw-w64 14.0, NASM 3.02, QEMU 11.1
- [x] A pinned FreeDOS version from freedos-libretto; FreeCOM in the
  release build (with XMS swap), the debug build crashed in a secondary
  shell
- [x] Loader: processor detection, A20, protected mode check
- [x] 86Box profiles for the main laptops (`86box/`, #2)
- [x] Reference Windows 98 SE measurements ([BASELINE.md](BASELINE.md))
- [x] Speed and memory measured against Windows 98 on every CI run
  ([BENCH.md](BENCH.md), #45)

## Stage 2. Kernel instead of VMM32

- [x] `W98RW.COM` reads `W98RW.SYS` and starts it at 1 MiB, as WIN.COM
  starts VMM32 (#3)
- [x] Kernel in the upper half (0xC0100000), GDT/TSS/IDT, PIC, page
  allocator, paging
- [x] DOS keeps running in VM 1 in V86 mode: INT n and hardware IRQs are
  reflected through the vector table; calls from V86 into the kernel go
  through ARPL
- [x] Virtual PIC (DOS may move the IRQ vector base), XMS 3.0 in the
  kernel (EMBs, HMA, virtual A20) (#4)
- [x] DPMI 0.9 host: one client in VM 1, DOS/4GW programs work (#5).
  Since #35 the client has several address spaces (for Win32 processes)
- [x] Several VMs, a scheduler, shared access to DOS as in DOSMGR, VTD
  (each VM has its own timer, ticks run in real time) and VDMAD (DMA
  from a VM is translated into its memory), `NEWVM`, Ctrl+Alt+F1…F8 (#6)
- [x] DOS windows for the GUI (INT 2Fh AH=D9h, `kernel/vm.c`, #30): the
  GUI registers as the screen owner, creates DOS machines (also from a
  DPMI client), reads their text screen by dirty pages, passes them scan
  codes, switches them to full screen and back (Alt+Enter); a windowed VM
  that turns on graphics waits until it is made full screen. Test
  `DOSWTEST`
- [x] Emulation of Pentium Pro instructions (CMOV, FCMOV, FCOMI) on #UD
  for programs built for i686, on 486 and Pentium; CPUID does not change.
  Turned off with `SET W98RW_P6EMU=0` (#14, #15)
- [x] Hard disk under the kernel (#51): the entry into the kernel put 4
  bytes on the loader's stack at the flat address 0000:FFFA, which is in
  DOS memory; with an IDE disk FreeDOS code (file name parsing) was
  there, and after the kernel started DOS found no files on C: or A:. Now
  the loader passes the real linear address of its stack, and the kernel
  switches to its own right away. The automatic tests run with an IDE
  disk, test `C:\HDTEST`
- [ ] VCPI; DPMI in VMs other than VM 1 (needs clients at IOPL 0 to
  virtualise their I/O); several DPMI clients
- [ ] Graphics VMs in the background (full VGA state save)

## Stage 3. VxD drivers

- [x] PIC at vector 50h as in 9x (INT 20h is the VxD call), interrupt
  frame in the Client_Reg_Struc format
- [x] LE loader (`kernel/le.c`): fixups, entry table, DDB; 512-byte
  pages; `W98RW file.VXD` loads static VxDs, `tools/mkvxd.py` builds our
  own VxDs from ELF (#7)
- [x] INT 20h dynamic links (VMMCall/VxDCall are patched in place), the
  VMM service table with Windows 98 numbering; an unknown service is
  logged by name and returns CF
- [x] VM control blocks, initialisation and VM life cycle messages,
  Hook_V86_Int_Chain, Install_IO_Handler, heap, _PageAllocate, V86 API
  (INT 2Fh AX=1684h), nested V86 execution, V86 callbacks, lists,
  mutexes, V86 breakpoints, PM callbacks, Hook_Device_Service (#8, #10)
- [x] VxD PM API for DPMI clients (INT 2Fh AX=1684h from protected mode,
  #39)
- [x] Built into the kernel: VPICD (3) and VDMAD (4) (#9), CONFIGMG (33h)
  and MMDEVLDR (44Ah) (#11), VXDLDR (27h) and V86MMGR (6) (#33), VDD
  (0Ah) with the mini-VDD table (#39). These VxDs are not loaded from
  Windows 98
- [x] Plug and Play for sound: the Sound Blaster node from `BLASTER` goes
  to the driver from the registry; the Windows 98 `SB16.VXD` 4.37 gets
  IRQ 5 and DMA 1/5, and `SBTEST /V` passes through it in a DOS window.
  Dynamic VxDs get Sys_Dynamic_Device_Init
- [x] Written from the clean-room specification
  [cleanroom/vxd-services.md](cleanroom/vxd-services.md) (#33): VXDLDR,
  V86MMGR, semaphores, _GetPhysPageInfo, the temporary V86 data area,
  local and global port trapping; IRQs that no VxD took belong to the VM
  that unmasked them; each VM has its own EBDA page (COMMAND.COM keeps
  its state there, the EBDA bytes are moved when VMs switch); pending
  virtual IRQs are delivered in 8259 priority order, interleaved with
  missed ticks
- [x] Configuration as in Windows 98: `SYSTEM.INI` (Get_Profile_*,
  `[386Enh] device=`) and the registry for VxDs (_RegOpenKey and
  others). CONFIGMG finds a device's driver through
  `HKLM\Enum\<id>\Driver` and loads it through VXDLDR if needed (#17)
- [x] `scripts/vxd-survey.sh DIR`: runs each VxD from a local Windows 98
  on its own. Last run (after #11): 26 work, 39 fail initialisation (most
  need IOS), IFSMGR, RMMBADRM, RMMFLRM, VRTWD crash, VCACHE hangs
- [x] The kernel's own disks ([cleanroom/disk.md](cleanroom/disk.md)):
  an IDE/ATA driver (PIO, LBA28/48, CHS for old BIOSes), one disk cache
  with lazy writes, FAT12/16/32. DOS programs in every VM reach the same
  files through DOS's redirector interface, Win32 programs straight
  through the kernel; INT 13h/25h come from the cache; a DOS program
  that locks a volume gets it to itself. `SET W98RW_DISK=BIOS` switches
  it off. Tested by `C:\FS\FSTEST` and fsck.fat after every run
- [ ] IOS.VXD is not supported: Windows 98 port drivers (ESDI_506.PDR,
  CD-ROM) and the clients of VCACHE/IFSMgr do not load. Next: an
  IOS-compatible layer on top of the kernel's disks, clean-room
- [ ] MSSBLST.VXD answers CR_FAILURE to CONFIG_START on an SB16; the
  SB16 child drivers (msopl, msmpu401)
- [ ] Events, timeouts, real-mode initialisation, a bigger global V86
  data pool (NDIS2SUP and RMM want 4–8 KiB)
- [ ] Selectors as in 9x (flat code 28h, data 30h), if some VxD relies on
  them
- [ ] DeviceIoControl from Win32 to VxDs (W32_DEVICEIOCONTROL)

## Stage 4. Win32

All system DLLs are our own, built with MinGW, and import only each
other. No Windows 98 DLLs are used.

- [x] `W32RUN.COM PROG.EXE`: a 32-bit DPMI client that maps our
  `KERNEL32.DLL` at 0BFF70000h (as in Windows 98), PE loader (base or
  relocation, imports by name and ordinal, forwarders, DllMain), TIB at
  FS (#13)
- [x] KERNEL32: files and directories through DOS, memory (VirtualAlloc,
  heaps, Global/Local), modules, environment, time, TLS, version 4.10,
  INI files, resources, drives (#13, #21, #29). A console on the VM's
  text screen with keyboard and mouse input, code pages 437/866 (#30).
  Wrappers over the DOS windows for the GUI (`W98RW_DosVm*`,
  `W98RW_DisplayOwner`)
- [x] MSVCRT: startup, heap, strings, stdio with the `_iob` layout of
  Microsoft's, printf/scanf, x87 maths, Visual C++ helpers (#14)
- [x] GDI32 and USER32 (#20, #24, #27, #29, #31): an 8-bit screen through
  the VBE 2.0+ linear frame buffer (640x480, `W98RW_VIDEO=WxH` or `off`;
  mode 13h without VBE), the Windows palette, pens, brushes, BIOS fonts,
  regions, ROPs, BitBlt/StretchBlt, DIBs and DIB sections. Windows with
  Windows 98 frames, z-order, clipping, a message queue, timers,
  keyboard, mouse, scroll bars, caret,
  BUTTON/STATIC/EDIT/LISTBOX/SCROLLBAR/COMBOBOX, dialogs and their
  keyboard handling, MessageBox, menus (bars, popups, the system menu,
  keyboard), resources (strings, bitmaps, icons, dialog templates), a
  shell hook for the taskbar, a screen shared with the DOS machines
- [x] Registry for programs: our `ADVAPI32.DLL` (Reg*A as in Windows 98)
  goes to the kernel registry, so VxDs and programs share one. The hives
  are the Windows 98 `SYSTEM.DAT`/`USER.DAT` files (CREG format,
  `common/creg.c`; a real SYSTEM.DAT with 6921 keys is read and written
  back unchanged). `SYSTEM.REG` is read only as an import (#23)
- [x] Processes (#35): each program has its own address space in the
  range 400000h–0B0000000h (DPMI host, vendor API 300h–304h), the system
  DLLs live once in the shared area 0B8000000h–0C0000000h with a shared
  heap. Scheduling between processes is cooperative, like Win16 tasks: a
  process yields the CPU in GetMessage, PeekMessage, Sleep,
  WaitForSingleObject. `CreateProcessA` for Win32 and DOS, waiting and
  the exit code, TerminateProcess, SendMessage between processes with
  copying of pointer parameters, the clipboard in the shared heap
- [x] WINMM.DLL (#43, #53, #55, #60; `w32/winmm/`, shared area, 0BF600000h): multimedia
  timers, `waveOut` on Sound Blaster 2.0/Pro/16 from ring 3 (an auto-init
  DMA ring in DOS memory; the kernel takes and counts the IRQ for the
  driver, `kernel/kdrv.c`), a mixer on the SB mixer, `midiOut` on OPL2/OPL3
  FM synthesis and MPU-401, `PlaySound`, buffered `mmio`, MIDI streams
  (`midiStream*`) and an MCI sequencer for .MID files (`mciSendCommand`,
  `mciSendString`), the joystick API on the game port; aux and input
  stubs. The card is fed by the
  program's own waits (KERNEL32 idle hooks) and by WINMM calls.
  `SNDTEST /T` in CI, the tones are checked from QEMU's recording
  (`scripts/wavcheck.py`). Drivers for the laptops' chips: AC'97 (ICH,
  SiS, nForce, AMD), WSS and OPL3-SA, ESS AudioDrive in native mode,
  DS-XG in SB Pro mode; WSS and AC'97 are tested in CI on QEMU's
  `cs4231a` and `AC97` (`sound.img`), FM, MIDI streams and the sequencer
  on `adlib`. MCI `waveaudio` for .WAV files and recording (`waveIn`) on
  all the chips. Next: MCI CD audio, native DS-XG mode, ISA PnP
  (ES1869/OPL3-SA3 without BIOS setup), a WINMM thread
- [x] DSOUND.DLL (#47; `w32/dsound/`, private to each process, 6B000000h):
  DirectSound 1–8 on a software mixer (HEL) over the WINMM card,
  secondary buffers, 3D, notifications, export ordinals as in Windows 98.
  `DSTEST /T` in CI, the sound is checked from QEMU's recording
- [x] Threads (#49): each Win32 thread is a DPMI host thread (vendor API
  310h–316h) with its own registers, FPU and TEB. Threads of one process
  preempt each other on the timer (20 ms quantum), but only in program
  code: the system DLLs are not interrupted and need no locks. Threads of
  different processes preempt each other the same way. CreateThread, ExitThread,
  Suspend/ResumeThread, TLS, Interlocked*, critical sections, events,
  mutexes and semaphores (named, shared by all processes),
  WaitForMultipleObjects, MsgWaitForMultipleObjects. In USER32, windows,
  queues, timers and WM_QUIT belong to a thread; SendMessage to a window
  of another thread runs in that thread; a thread's windows are destroyed
  with it
- [x] SEH (#50, failure box #59): the DPMI host returns a fault in a program thread (bad
  pointer, division by zero, invalid instruction) to KERNEL32 on the same
  thread's stack (vendor API 316h/317h). KERNEL32 builds the
  EXCEPTION_RECORD and CONTEXT and walks the FS:[0] chain; RaiseException,
  RtlUnwind, SetUnhandledExceptionFilter, UnhandledExceptionFilter. An
  unhandled exception ends only its own process (the exit code is the
  exception code). For a program with USER32, as in Windows 98, a
  "This program has performed an illegal operation and will be shut
  down" box appears with the kind of fault, the module and the address
  (in Russian or English, by the user's language); the process ends when
  the box is closed. SetErrorMode(SEM_NOGPFAULTERRORBOX) turns the box
  off; the log entry stays
- [x] COMBOBOX (#52): CBS_SIMPLE, CBS_DROPDOWN and CBS_DROPDOWNLIST, sorting,
  owner-draw, the drop-down list with the mouse and keyboard (F4,
  Alt+arrows, Enter, Esc), CB_* messages and CBN_* notifications
- [x] Programs of other vendors (#65): Winamp 2.9x and IrfanView 4.44 run with
  their own plug-ins (`IN_MP3.DLL`, `OUT_WAVE.DLL`). For them:
  `COMCTL32.DLL` (0BF500000h; image lists, status bar, toolbar, tooltips,
  trackbar, progress, up-down, hot key, tabs, header, list view in all
  four views, tree view, property sheets; version 4.72 by DllGetVersion),
  `COMDLG32.DLL` (0BF480000h; open and save dialogs of our own design,
  colour and font choosers, find and replace; printing answers "cancel"),
  `SHELL32.DLL` (0BF400000h; ShellExecute of Win32 programs, file
  information, drag and drop of files, special folders, ID lists of
  paths), `OLE32.DLL` (0BF3C0000h; COM activation of in-process
  servers from the registry, see DX-1 below; the task allocator, GUID
  strings, streams on HGLOBAL), `VERSION.DLL` (0BF3E0000h), `WSOCK32.DLL`
  (0BF3F0000h; no network: WSAStartup succeeds, everything else fails
  with WSAENETDOWN), `WINSPOOL.DRV` (0BF3D0000h; no printers). In
  KERNEL32: file mappings, profile structures, the 16-bit file calls
  (`_lopen`, `OpenFile`), temporary files, the drive type through MSCDEX,
  heap pointers checked on free; imports that are not found no longer stop
  the program, they fail with 0C0000139h only when called (`pe.c`). In
  USER32: hooks (WH_KEYBOARD, WH_GETMESSAGE, WH_CALLWNDPROC), the dialog
  font of DS_SETFONT (MS Sans Serif 8 becomes the proportional `W98RW Sans`) and
  dialog units from it, WS_EX_CONTROLPARENT tab order, RLE bitmaps in
  resources. In GDI32: polygon regions, region data, RLE8/RLE4 DIBs; no
  metafiles, no printing. In MSVCRT: Visual C++ SEH (`_except_handler3`),
  `operator new/delete`, FPU control. `APPTEST /T` in CI checks all of
  this without the programs themselves. Limits: C++ exceptions are thrown
  but never caught (`__CxxFrameHandler` passes them on), 8.3 file names
  only, no Explorer or Internet Explorer (the Winamp browser window stays
  empty)
- [x] Winamp and IrfanView polish: windows of another process are called
  in their own thread even when the window procedure is shared
  (DefDlgProcA, tooltip subclassing), so Winamp started from the shell no
  longer brings the shell down; WM_NCCALCSIZE is sent (skinned windows
  take the whole frame); GetDIBColorTable answers for screen-compatible
  bitmaps and blits into a DC with its own palette map through that
  palette (the Winamp skin colours at 8 bpp); class menus
  (`lpszMenuName`); owned windows stay above their owner; the
  proportional `W98RW Sans` for MS Sans Serif, so dialog text fits;
  menus in that face (IrfanView's long File menu fits in 480 lines);
  DrawText, tabbed text and the EDIT control measure each character
  instead of taking the font as fixed-pitch; SendMessage from another
  thread of the same process runs our procedures (DefDlgProc, controls)
  in the window's thread, as in Windows. Left: the Winamp browser window
  stays empty (it hosts Internet Explorer; its frame has no background
  brush, so it shows what was on the screen before)
- [ ] A current directory for each process
- [ ] Starting a PE straight from the DOS command line (without `W32RUN`)
- [x] Code pages 1250/1251/1252, 437/850/866 and UTF-8, locales 0409h
  and 0419h, resources in the user's language, bitmap fonts from .FON
  with Cyrillic ([NLS.md](NLS.md), #42); `NLSTEST /T` in CI
- [x] Russian keyboard layout, Alt+Shift/Ctrl+Shift switching, an En/Ru
  indicator on the taskbar; MessageBox buttons and the system menu in
  Russian (#44)
- [x] Russian text in SHELL, FM, CONTROL, REGEDIT and the DOS window, the
  "Language and layout" page, ANSI ↔ OEM file names ([NLS.md](NLS.md),
  #48)
- [ ] A more compact registry tree (a full 1 MB SYSTEM.DAT takes about as
  much heap)

## Stage 5. Shell and programs

- [x] `SHELL.EXE` (`shell/`, #18, #28): a desktop with shortcuts, a
  taskbar with the Start button, task buttons and a clock; menu,
  shortcuts and autostart from `SHELL.INI`. About 17 KB, no C runtime,
  uses no CPU when idle (task buttons through the shell hook, the clock
  once a minute). Window classes `Progman` and `Shell_TrayWnd`, as in
  95/98. The interactive floppy ends in it
- [x] `FM.EXE` (`apps/fm/`, #19, #26): a two-panel file manager instead
  of Explorer windows, 28 KiB ([../apps/fm/README.md](../apps/fm/README.md))
- [x] `CONTROL.EXE` (`tools/control/`, #22, #25): Display, Sound, Mouse
  and Drivers pages; settings in the registry, driver installation with
  the DRVINST code
- [x] `DRVINST.EXE` (`tools/drvinst/`, #17): installs a driver from a
  Windows 95/98 INF the same way the Windows 98 device installer does
- [x] `REGEDIT.EXE` (`w32/regedit/`, #23, #34): a window as in Windows 98
  (key tree, values, renaming, .REG import and export), a `/C` text mode,
  the Windows 98 command line (`/S`, `/E`)
- [x] `DOSPRMPT.EXE` (`apps/dosprmpt/`, #32): the MS-DOS window, Alt+Enter
  to full screen and back; in the Start menu it is `@dos` in `SHELL.INI`
- [ ] DOS window: mouse, copy and paste, emulation of INT 10h output for
  BIOSes with their own mode state
- [ ] Program icons from EXE resources, the notification area
  (Shell_NotifyIcon: Winamp calls it, SHELL32 accepts it, the taskbar
  shows nothing yet)
- [ ] REGEDIT: context menus, search by first letters

## Stage 6. DirectX and drivers

The full plan with stages DX-0…DX-10: [directx/plan.md](directx/plan.md),
reference: [directx/README.md](directx/README.md). In short:

- [x] DX-0 prerequisites in Win32 and the kernel (threads,
  synchronisation, timers, SEH, OLE32, WINMM, 16/32-bit modes in GDI);
  the GDI desktop runs in 8, 16, 24 and 32 bpp with
  `ChangeDisplaySettings` and `WM_DISPLAYCHANGE`; MCI CD audio is still a
  stub
- [x] DX-1 identity and stubs: COM activation in OLE32 (`COMTEST`), the
  DirectX Version key and version resources, `DSETUP.DLL` and the
  DirectPlay DLLs, Wine's ddraw/dsound/d3d8/d3d9 tests in CI
  ([directx/winetest.md](directx/winetest.md)), the call logger
  ([directx/dxlog.md](directx/dxlog.md))
- [ ] DX-2 DirectDraw: the HEL is done (`DDRAW.DLL`, DirectDraw 1–7,
  `DXTEST`, #46, [directx/ddraw.md](directx/ddraw.md)); next: the
  driver's HAL, more blitters
- [ ] DX-3 DirectSound: the HEL is done (`DSOUND.DLL`, `DSTEST`, #47),
  notification events, drivers for the other chips, the MMX mixer,
  capture and full duplex on `waveIn`, `IKsPropertySet`
  ([directx/dsound.md](directx/dsound.md)), MCI `waveaudio`; next:
  recording checked on the laptops
- [ ] DX-4 DirectInput: keyboard, mouse and game port joysticks done
  (`DINPUT.DLL`, `DINPUT8.DLL`, WINMM `joy*`, the control panel's game
  controllers page, `DITEST`, [directx/dinput.md](directx/dinput.md));
  next: the joystick checked in 86Box and on hardware, Wine's dinput tests
- [ ] DX-5 2D chip drivers ([directx/hal.md](directx/hal.md)):
  - [x] Cirrus Logic: fills, copies, source keys, shared by GDI and
    DirectDraw, in CI on QEMU's 5446 (#87)
  - [ ] kernel services (write combining, register windows, DMA memory),
    Radeon, Mach64, C&T and NeoMagic 2D: in review (#102)
  - [ ] overlays, the hardware cursor, the checks on the laptops
- [x] DX-6 Direct3D: the software device is done (#61):
  - [x] `D3DIM.DLL` (`w32/d3dim/`, loaded by DDRAW on the first Direct3D
    request, 6C000000h): IDirect3D 1/2/3/7, devices 1/2/3/7, execute
    buffers, viewports, lights, materials, textures, vertex buffers,
    state blocks; geometry (transformation, lighting, fog, clipping); all
    drawing goes as DrawPrimitives2 commands to a driver with the DDK
    interface, which 3D chips will plug into later
  - [x] software rasterizer (RGB, MMX, Ramp devices): perspective-correct
    textures, point and bilinear sampling, 8 stages, Z 16/32, blending,
    fog, colour key; 108 specialised pixel loops. `D3DTEST /T` in CI,
    ~600 pixel checks
  - [x] MIP levels, MMX loops, 8-bit targets (Ramp), user clip planes,
    texture coordinate generation, managed textures (#86, #89, #96,
    #100), speed comparison with Windows 98 (d3d.md)
- [ ] DX-7 3D drivers (Rage Pro M1, Radeon M6): not started, needs
  DX-5's Mach64 and Radeon drivers and a machine with the chip
- [ ] DX-8 Direct3D 8/9 ([directx/d3d8.md](directx/d3d8.md)):
  - [x] `D3D8.DLL` (6F000000h) and `D3D9.DLL` (6F800000h) on one core
    (`w32/d3dc/`) over `D3DIM.DLL`'s `IDirect3DDevice7`: all device
    methods, resources, swap chains, state blocks, declarations, event
    queries, generated mipmaps; vertex shaders 1.1 and 2.0 in an x87
    interpreter; `D3D8TEST` and `D3D9TEST` in CI (#92)
  - [x] Wine's d3d8/d3d9 stateblock and visual tests in CI (#111)
  - [ ] pixel shaders, hardware vertex processing, cube and volume
    textures, games on the laptops
- [ ] DX-9 the rest, on demand:
  - [x] Video for Windows: `MSVFW32.DLL` (compression manager, DrawDib,
    Cinepak, Video 1, RLE) and `AVIFIL32.DLL`; `AVITEST /T` in CI, frames
    bit-exact with FFmpeg (#84)
  - [x] `MSACM32.DLL`: PCM converter, IMA ADPCM and MS ADPCM decoders,
    checked in `AVITEST`
  - [x] MCI `avivideo` (`MCIAVI32.DLL`, installable MCI drivers in WINMM),
    played in AVITEST with its sound checked
  - [x] `MCIWnd` in `MSVFW32.DLL`
  - [x] `QUARTZ.DLL`: the filter graph manager over the MCI devices
    (RenderFile, IMediaControl, IMediaEventEx, IMediaSeeking, IVideoWindow,
    IBasicVideo), `QZTEST /T` in CI
  - [x] `AMSTREAM.DLL`: multimedia streams into DirectDraw surfaces, in
    `QZTEST`
  - [x] MPEG-1: `MPGFILE.DLL` with our video and Layer II decoders, so
    AVIFile, MCI, QUARTZ and AMSTREAM play `.MPG` (#109); the wave mapper
    with ADPCM through MSACM32 (#114) ([directx/video.md](directx/video.md))
  - [x] DirectMusic, first part: `DMUSIC.DLL`, `DMSYNTH.DLL` (DLS synth
    with a built-in GM set), `DMLOADER.DLL`, `DMIME.DLL`; `DMTEST` in CI
    (#94, [directx/dmusic.md](directx/dmusic.md))
  - [ ] DirectMusic bands, styles and wave tracks
  - [x] Direct3D retained mode: `D3DRM.DLL` and `D3DXOF.DLL` on D3DIM with
    animations, picking and shadows; `RMTEST` in CI (#90, #106,
    [directx/d3drm.md](directx/d3drm.md))
  - [ ] what Egor's games need
- [ ] DX-10 native Windows 98 drivers: **in progress**, started by
  Egor's decision on 30.11 in parallel with the rest:
  - [x] Win16 host `W16HOST.DLL` (`w16/`): NE loader, 32↔16-bit
    transitions, built-in KERNEL (#38); the Cirrus driver from Windows 98
    loads and its LibMain runs
  - [x] VDD in the kernel: services for mini-VDDs, the mini-VDD table, PM
    API for the 16-bit driver (#39); `CIRRUS.VXD` registers its functions
  - [x] DIB engine (DIBENG): devices, colours, pens and brushes, BitBlt
    with all ROP3s, Output, pixels, palettes at 1–32 bits (#40)
  - [x] The driver's `Enable`: `CIRRUSMM.DRV` sets the mode and blits
    (#58)
  - [x] GDI32 draws through the driver (`w32/gdi32/drv.c`, #62, #66):
    with `SET W98RW_DISPLAY=CIRRUSMM.DRV` and the mini-VDD on the `W98RW`
    command line the driver sets the mode, and GDI32 hands it solid
    fills, screen to screen copies and plain text; the rest is drawn into
    the frame buffer. The desktop, the shell and the benchmark programs
    run so
  - [x] CONFIGMG for display drivers: the PCI display devnode and the
    16-bit protected mode API (#64,
    [cleanroom/configmg.md](cleanroom/configmg.md)); how to check a
    laptop's own driver: [TESTING.md](TESTING.md#native-windows-98-display-drivers-on-the-laptops)
  - [ ] Stretching and cursors in DIBENG; DirectDraw through the
    driver's HAL; the drivers of the other laptops (C&T, NeoMagic, ATI:
    the Rage Pro driver loads in 86Box, its `Enable` still fails)

## Stage 7. Real hardware and speed

- [x] Windows 98 reference in QEMU: memory at the desktop and boot time
  ([BASELINE.md](BASELINE.md)). Target: on a 20 MB machine use clearly
  less than 17.6 MB and reach the shell faster than 11 s
- [x] win98rw measured against Windows 98 on the same profiles on every
  CI run ([BENCH.md](BENCH.md)): QEMU with `-icount` (deterministic,
  independent of the host), `W32PROBE /B`: boot, memory, idle CPU,
  program start, windows and messages; Windows 98 was measured once the
  same way (`docs/bench/win98.json`); regressions against the last
  `main` are flagged. Results after the speed work (#54, #57): boot 1.5–3.5
  times faster, six to seven times less memory, program start 2.4 times
  faster, PostMessage and SendMessage faster, the idle system at 0.6–0.9 %
  of the CPU
- [x] Windows and program start ahead of Windows 98 on all three
  profiles: a window is created, painted and closed 8–36 % faster,
  programs start 2.7–3.8 times faster, FM.EXE is ready for input 9–16 %
  sooner, SendMessage to another process takes a quarter of the time.
  Messages between processes hand the CPU to the receiver and back
  (vendor API 31Ah/31Bh), processes preempt each other on the timer,
  `WaitForInputIdle` is real, the taskbar and the windows under a moved
  window repaint only what changed, text is drawn glyph by glyph over the
  rows with ink, a program started again comes from memory, the last INI
  file is cached, DOS break checking is off under Win32
- [x] The idle row ahead of Windows 98 on all three profiles: `Sleep(0)`
  and other yields skip the kernel when its scheduler hint page (vendor
  API 31Ch) says no other thread can run; the scheduler reads the PIT
  only for a thread whose wake time may have come. A DOS call costs
  about 1,900 instructions instead of 2,200, and a new process loads its
  program from the file CreateProcess has already opened
- [x] File calls: on the kernel's own disks an open, read or `FindNext`
  of a Win32 program is one call into the kernel and its data comes from
  the cache, with no trip to DOS and no BIOS call; DOS programs' calls
  for those drives end in the kernel too, without switching VMs
  ([cleanroom/disk.md](cleanroom/disk.md), [BENCH.md](BENCH.md))
- [x] Profiler for QEMU (`scripts/qprof.sh`, `tools/qprof/`,
  [BENCH.md](BENCH.md))
- [x] Three CPU builds ([BUILD.md](BUILD.md)): 486, Pentium MMX and
  Pentium II/Crusoe (`make CPU=pmmx|p2`, `make cpus`), each tested and
  measured in CI and refused by its loader on an older CPU. Under
  `-icount` the Pentium II build runs the system 2-5 % and Direct3D
  5-20 % faster than the single i486 build; the Pentium MMX build is the
  same code (GCC does not use MMX on its own)
- [ ] **In progress:** 86Box test machines
  ([../86box/README.md](../86box/README.md))
- [ ] Running on the laptops ([HARDWARE.md](HARDWARE.md)), the main tier
  first (486…Pentium III and Crusoe)
- [ ] Drawing speed (hardware blitter through the native driver),
  measurements on 86Box and the laptops

## Reliability

What must not happen whatever a program does: a kernel PANIC, a lost
registry, one program stopping the others.

- [x] Running out of memory: every frame the kernel hands out is counted
  against the frames promised to committed pages, so a request that does
  not fit fails (a DPMI or XMS error, a new DOS VM that does not start, a
  VxD allocation that returns 0) and nothing that was promised is taken
  away. Before, XMS resizing, new VMs, VxD pages and the kernel heap took
  frames that DPMI blocks had been promised, and the first touch of such
  a block stopped the kernel
- [x] Memory is charged when it is committed: a stack beyond what the
  program commits, a heap arena beyond the blocks handed out and a
  `MEM_RESERVE` region are address space only (vendor API 305h, INT 31h
  AX=0504h with EDX bit 0). Before, every process paid in advance for its
  whole stack reservation and a megabyte of heap, and a 20 MB machine ran
  out of "memory" with most of it free. `MEM_DECOMMIT` gives memory back.
  A page that was only reserved still gets memory when touched while
  there is some; when there is none the program gets an access violation
- [x] Bad pointers and stacks of a DPMI client fault the client, not the
  kernel: a page fault of kernel code that works for the client (INT 31h,
  the vendor API, an interrupt being pushed on its stack) drops that work
  and becomes the client's page fault. A Win32 program gets an access
  violation it can handle; a thread whose stack cannot take the exception
  gets it on KERNEL32's spare stack and only its process ends; another
  DPMI client ends with the usual report, and the pending hardware
  interrupt is answered by the real-mode handler. Pointers into the
  kernel or into the VxDs' views of the VMs never reach memory.
  INT 31h AX=0001h takes a freed selector out of the 0002h cache
- [x] A failed DLL load leaves nothing behind: when a DLL it needs is
  missing, or a `DllMain` returns FALSE, the DLL and everything loaded
  for it are taken out of the module list and their memory is freed (a
  shared system DLL only when no other process uses it), so the next
  `LoadLibrary` fails the same way instead of returning a module with
  unbound imports. The last `FreeLibrary` of a DLL that only
  `LoadLibrary` holds unloads it (`DLL_PROCESS_DETACH`, memory freed);
  DLLs other modules import and the shared system DLLs stay until the
  process ends. `SetEnvironmentVariable` keeps the variable, and a child
  process inherits it
- [x] The registry reaches the disk soon after it changes: two seconds
  after the last change, or ten after the first while a program keeps
  writing (from the first program that waits for messages
  then), whenever a program that uses the registry ends, and on
  `RegFlushKey`. Before, the hives were written only when the last such
  program ended, so with the shell running a setting was lost with the
  power. A call that changes nothing (`RegCreateKey` on a key that
  exists, a value set to what it holds) writes nothing; a write that
  fails is tried again after 30 seconds. Key and value names longer than
  255 characters and values over 65535 bytes are refused with error 87:
  the hive file has 16-bit lengths, and they used to corrupt it
- [x] Open files: all Win32 processes are one DOS program, and DOS gave
  it 20 handles, five of them taken. KERNEL32 asks for a table of 100
  (INT 21h AH=67h); how many files can really be open is `FILES=` in
  `FDCONFIG.SYS`/`CONFIG.SYS` (our floppies say `FILES=40`)
- [x] `HeapDestroy` gives the heap's memory back
- [x] A current directory for each Win32 process: DOS has one, so
  KERNEL32 keeps each process's own and moves DOS before a DOS call of
  another process (nothing to do while they are in the same directory).
  A child starts in its parent's directory or in `lpCurrentDirectory`;
  `SetCurrentDirectory` with a drive letter changes the drive too
- [x] A memory hole below 16 MiB (the BIOS setting for ISA cards,
  reported by INT 15h AX=E801h as less than 15 MiB below and more above)
  is left alone; it used to be counted as memory. `W98RW /H` pretends
  there is one, for the tests
- [x] Found by a review of the changes above: a reservation larger than
  the address space wrapped around 4 GiB and was mapped over the shared
  arena and the kernel (sizes are now checked without wrap); a heap
  request that could not get memory left its arena behind each time;
  address ranges of freed blocks were never used again (the allocator
  now starts over from the bottom, and the block taken last gives its
  range back at once); an interrupt for a client whose stack selector
  points into the kernel was written there, and a bad stack or
  real-mode call structure met outside a trap of the client (at a VM
  switch, on return from real mode) stopped the kernel: stacks and
  structures are now checked before the host touches them (`DPMITEST
  /K`); a process's loads, unloads and thread notifications are one at a
  time (a loader lock, as in Windows)
- [ ] Limits that are still fixed tables: 512 memory blocks and 256
  handles for all Win32 processes together, 512 `VirtualAlloc` regions,
  16 processes
- [ ] A Win32 program that hangs while the others wait for it (a
  `SendMessage` to its window) stops them too

## Known problems

- A rare VMTEST hang on the Pentium III (about 1 in 50–100 boots): the VM
  spins in SeaBIOS's stack switch (F000:D3D2, IF=0)
- The first megabyte is the DOS VM's and a Win32 program can write
  there: a write through a null pointer changes the interrupt table
  instead of faulting. Protecting page 0 means switching its protection
  at every change between the program and V86 mode
- In VM 1 `SB16.VXD` takes the program for Windows (the system VM) and
  keeps the IRQ to itself: DOS games with the sound VxD must be run in a
  DOS window

## Decisions

- Clean-room: code is written from specifications, DDK/SDK documentation
  and observed behaviour, never from disassembled or decompiled Microsoft
  code. When the behaviour of the original has to be analysed, one
  participant writes a specification in words (from any material) and
  another implements it from the specification only
  ([CLEANROOM.md](CLEANROOM.md)). The fault report with its code bytes
  stays as it is. The same rule applies to vendor drivers (ATI, Yamaha
  and others)
- Toolchain and QEMU: always the latest releases
- P6 instruction emulation is only turned off by a switch, never
  automatically
- The kernel serves IDE disks and FAT itself (02.12); an IOS-compatible
  layer for Windows 98's own disk drivers comes after that
- Native Windows 98 display drivers (DX-10) are being done now, in
  parallel with our own drivers; the first target is Cirrus in QEMU
  `-vga cirrus`
- Wine is a source of API semantics and compatibility tests, not a
  backend
