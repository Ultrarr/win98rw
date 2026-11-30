# Plan

The original Windows 98 stands on two layers: the VMM32 kernel with its VxD
drivers, and real-mode DOS underneath. win98rw replaces VMM32 first, so real
drivers and games can be used as compatibility tests early.

1. **Test bench and baseline.** Reproducible build in a container and in CI,
   automatic QEMU boot tests, 86Box configurations close to the test laptops.
   Baseline measurements on the reference Windows 98 image (Win98 QuickInstall
   micro + DirectX 8.1, run locally only): boot time, free RAM, game FPS.
2. **VMM32 replacement.** Boot through FreeDOS, protected mode, memory
   manager, scheduler, V86 for DOS tasks, LE loader for VxD and the VMM
   services they call. Goal: DOS games in a DOS box under our kernel, sound
   through the original Sound Blaster VxDs.
3. **Win32/Win16 layer.** Debug against original system DLLs from a local,
   licensed install first, then replace them one by one with code based on
   Wine/ReactOS, slimmed down for the 486. Goal: DirectX 5 to 7 games.
4. **Real hardware and speed.** Bring-up on the laptops, hardware-specific
   drivers, profiling and comparison with the step 1 baseline.

## Progress

### Step 1

- [x] Container toolchain, Makefile, CI with image artifacts
- [x] Pinned FreeDOS base from freedos-libretto
- [x] Stage 0 loader: CPU detection, A20, protected mode round trip
- [x] 86Box profiles for the core laptops (`86box/`)
- [x] Baseline measurements on the reference Windows 98 image (`docs/BASELINE.md`)

### Step 2

- [x] Loader reads `W98RW.SYS` and starts it at 1 MiB (like WIN.COM and VMM32)
- [x] Higher-half kernel at 0xC0100000, GDT/TSS/IDT, PIC remap, frame allocator, paging
- [x] DOS continues in VM 1 (V86 mode): INT n and hardware IRQs reflected through the IVT
- [x] Calls from V86 code into the kernel (ARPL stubs in the resident loader)
- [x] Virtual PIC: DOS may move the IRQ vector base; the real PIC stays put
- [x] XMS 3.0 driver in the kernel (EMB alloc/move/lock, HMA, virtual A20)
- [x] Virtual timer (VTD) and DMA (VDMAD); every VM's timer runs in real
      time (a VM that is not running collects its ticks), and each VM's BIOS
      tick count is its own
- [x] Several VMs, scheduler, DOS boxes (`NEWVM`, Ctrl+Alt+F1..F8)
- [x] DOS windows for the GUI (INT 2Fh AH=D9h, `kernel/vm.c`): the GUI
      registers as display owner, creates DOS VMs (also from its DPMI
      client), reads their text screens (changes from the page dirty bits),
      types scan codes into them, takes them full screen and back (Alt+Enter
      in a DOS window gives the screen back to the GUI); a windowed VM that
      sets a graphics mode waits until the GUI lets it go full screen.
      `DOSWTEST.COM` runs in CI
- [x] DPMI 0.9 host for DOS extenders (single client; an Open Watcom DOS/4GW program runs)
- [ ] VCPI, several DPMI clients, DPMI in VMs other than VM 1 (needs IOPL 0
      clients so their port I/O can be virtualised)
- [ ] Graphics-mode VMs in the background (full VGA state save, VDD)

### Step 3

- [x] PICs at vector 50h as in 9x (INT 20h is the VxD call), interrupt frame
      laid out as the VMM's Client_Reg_Struc
- [x] LE loader for VxDs (internal fixups, entry table, DDB), loaded by
      `W98RW file.VXD`; `tools/mkvxd.py` builds our own VxDs from ELF
- [x] INT 20h dynalinks (VMMCall/VxDCall/VxDJmp patched in place), VMM
      service table with the Windows 98 numbering; unknown services are
      logged by name and return CF set
- [x] VM control blocks with High_Linear and Client_Pointer, init and VM
      messages (Sys_Critical_Init .. Sys_VM_Init, Create_VM .. Destroy_VM),
      Hook_V86_Int_Chain, Install_IO_Handler, heap, _PageAllocate, V86 API
      (INT 2Fh AX=1684h); TESTVXD/VXDTEST in CI
- [x] Nested V86 execution (Begin/End_Nest_Exec, Exec_Int, Resume_Exec,
      Save/Restore_Client_State), Exec_VxD_Int with flat pointers for the
      INT 21h file functions, V86 callbacks, lists, mutexes, thread handles,
      system time, paths, environment, an empty registry; LE files with
      512-byte pages
- [x] `scripts/vxd-survey.sh DIR`: boots each VxD of a local Windows 98
      install on its own. With the 71 VxDs of the reference image: 48 run,
      13 need other VxDs, 9 crash (CONFIGMG, IFSMGR, NTKERN, VCACHE, VPICD,
      VMCPD, VMOUSE, QEMMFIX, VRTWD)
- [x] VPICD (device 3) and VDMAD (device 4) built into the kernel, on top
      of vpic.c/vdmad.c: Virtualize_IRQ with Hw_Int/Virt_Int/EOI/Mask_Change/
      IRET procs, Set/Clear_Int_Request, Phys_EOI, auto and forced masking,
      virtual EOIs from the VM; Virtualize_Channel with a callback on mask
      changes, virtual and physical state, Lock_DMA_Region, a 64 KiB buffer
      below 16 MiB. The Windows 98 VPICD.VXD/VDMAD.VXD are not loaded.
      Tested with IRQ 8 (RTC) in VXDTEST.
- [x] V86 breakpoints, PM callbacks (host stubs), Get/Set_PM_Int_Vector,
      Hook_Device_Service, thread data slots, fault hook stubs: VMOUSE, VMCPD
      and QEMMFIX now start. Survey: 51 run, 14 fail init, 5 crash
      (CONFIGMG, IFSMGR, NTKERN, VCACHE, VRTWD)
- [x] Real drivers on top of them: built-in CONFIGMG (device 33h: device
      tree, logical configurations, resource descriptors, CM_Get_Alloc_Log_
      Conf, registry calls answer "no value") and MMDEVLDR (44Ah). A Sound
      Blaster node from BLASTER goes to the first of SB16.VXD, MSSBLST.VXD,
      TESTVXD.VXD loaded (PNP_NEW_DEVNODE, then CONFIG_START). Dynamic VxDs
      (module flags 38000h) get Sys_Dynamic_Device_Init. The survey is now
      stricter, as those really initialise: 26 run, 39 fail init (most need
      IOS, device 10h), 4 crash (IFSMGR, RMMBADRM, RMMFLRM, VRTWD), VCACHE
      hangs; NTKERN and RMM.PDR now start. With QEMU's sb16
      the Windows 98 SB16.VXD 4.37 starts, virtualizes IRQ 5 and DMA 1/5,
      and SBTEST /V (8- and 16-bit blocks with IRQs) passes in a DOS box
      through it. New services: GDT selectors, _BuildDescriptorDWORDs,
      _Sprintf, _lstrcpyn/_lstrlen, Enable/Disable_Local_Trapping.
      In VM 1 SB16.VXD treats the program as Windows (the system VM) and
      keeps the IRQ: DOS games with a sound VxD belong in a DOS box.
- [x] Fixes found on the way: the page with the EBDA is private to each VM
      (COMMAND.COM keeps its swap context there; the EBDA bytes are carried
      across VM switches), Get_PSP_Segment and the loader environment used
      a wrong PSP, a VM's own IRQ (hooked vector, unmasked in a DOS box)
      goes to that VM, and pending virtual IRQs are delivered together with
      missed timer ticks instead of starving behind them
- [ ] MSSBLST.VXD returns CR_FAILURE on CONFIG_START on an SB16 (to check);
      sb16.vxd's OPL/MPU children (msopl, msmpu401) and VXDLDR; VxD sets
      loaded together
- [ ] Rare VMTEST hang on Pentium III (about 1 in 50 boots): a VM loops
      inside SeaBIOS's stack switch (F000:D3D2, IF=0)
- [x] Rewritten under the clean-room procedure of [CLEANROOM.md](CLEANROOM.md),
      following [cleanroom/vxd-services.md](cleanroom/vxd-services.md):
      VXDLDR (27h, `kernel/vxdldr.c`: LoadDevice of dynamic VxDs with
      Sys_Dynamic_Device_Init, UnloadDevice/UnloadMe with
      Sys_Dynamic_Device_Exit, DevInitSucceeded/Failed, DeviceInfo list,
      VXDLDR_Notify, V86 API; files are read through DOS, so only while the
      system starts), V86MMGR (6, `kernel/v86mmgr.c`: version, translation
      buffer state and Allocate/Free_Buffer on a 2 KiB buffer that
      W98RW.COM keeps resident), semaphores (a wait without tokens polls
      with interrupts on until an interrupt handler signals), _GetPhysPageInfo,
      the temporary V86 data area (top of the loader's buffer, during
      init), Enable/Disable_Global/Local_Trapping per VM and port. CONFIGMG
      loads the registry's driver through VXDLDR when it is not loaded.
      Real VxDs with ids 6 and 27h are not loaded (built in). TESTVXD is
      built as a static VxD (module flags 28000h).
- [x] Also rewritten from that specification: IRQs that no VxD
      virtualizes belong to the VM that unmasks them (unless they were
      unmasked at start: those go to the running VM), so SBTEST /V plays in
      a DOS box without a sound VxD; the page with the EBDA is private to
      each VM with the EBDA bytes carried across VM switches; pending
      virtual IRQs are delivered in 8259 priority order with one timer tick
      in service at a time and the other lines served between owed ticks.
      VXDTEST checks the Sound Blaster node (code 14: TESTVXD registers
      through MMDEVLDR and reads its resources at CONFIG_START) and the new
      services (code 15). IOS.VXD itself is still untested: block devices
      stay with DOS and the BIOS in V86 mode, which is all DOS games need.
- [x] Configuration as in Windows 98: `SYSTEM.INI` (Get_Profile_String,
      _Decimal/Hex_Int, _Boolean, _Fixed_Point, Get_Next_Profile_String;
      `[386Enh] device=` loads static VxDs) and the registry (SYSTEM.DAT/
      USER.DAT in the Windows directory, the directory of W98RW.SYS; see
      Step 4) served to VxDs (_RegOpenKey,
      _RegQueryValueEx, _RegEnumKey/Value, _RegSetValueEx, ...). CONFIGMG finds a device node's driver through
      `HKLM\Enum\<id>\Driver` and the driver key's `Driver=`, loads it if
      needed, and answers CM_Read/Write_Registry_Value from those keys
- [x] `DRVINST.EXE`: installs a driver from a Windows 95/98 INF (models by
      hardware id, CopyFiles/DelFiles/RenFiles, AddReg/DelReg, UpdateInis,
      directory ids), writing the registry and SYSTEM.INI like the Windows 98
      device installer; `DRVINST /L file.INF` lists the devices. The test
      images get their SYSTEM.DAT from it (`tests/drivers/TESTDRV.INF`)
- [ ] Events, timeouts, real-mode init, a larger global V86 data pool
      (NDIS2SUP and RMM want 4-8 KiB)
- [ ] Selectors as in 9x (flat code 28h, flat data 30h) if VxDs depend on them
- [ ] PM API entry points and Client_Reg_Struc segments for DPMI clients

### Step 4: Win32 layer

- [x] `W32RUN PROG.EXE [args]`: a 32-bit DPMI client that maps our own
      `KERNEL32.DLL` at 0BFF70000h (its image base, as in Windows 98) and
      calls it with flat selectors. KERNEL32 (`w32/kernel32/`, C, built
      with MinGW, no imports) loads the program and its DLLs (image base
      or relocated, imports by name and ordinal, forwarders, DllMain), sets
      up the TIB at FS and the stack, and runs it. DPMI host: INT 31h/0504h
      (DPMI 1.0 linear blocks at an address) for image bases.
- [x] First API set: files and directories through DOS (CreateFile,
      Read/WriteFile, SetFilePointer, Find*File, attributes, paths), the
      console (`console.c`: screen buffers on the VM's text screen,
      Read/WriteConsoleOutput, scrolling, input records from the keyboard
      and the INT 33h mouse, line editing, Ctrl+C handlers, code pages
      437/866; `CONTEST.EXE` runs in CI), DOS windows for the GUI
      (`W98RW_DisplayOwner/DisplayEvents`, `W98RW_DosVmCreate/Screen/Keys/
      FullScreen`), VirtualAlloc/Free/Query, heaps, Global/Local*, modules
      (LoadLibrary, GetProcAddress, GetModuleHandle/FileName), command line,
      environment, version 4.10 (Windows 98), time, TLS, critical sections
      (one thread). `W32TEST.EXE` runs in CI.
- [x] Our MSVCRT.DLL (`w32/msvcrt/`): startup (__getmainargs, _initterm,
      atexit/exit), heap, strings, ctype, stdlib, time, x87 math (also the
      Visual C++ _CI* helpers and _ftol), descriptors with text mode, FILE
      streams with msvcrt's `_iob` layout, the printf and scanf families.
      `CRTTEST.EXE`, an ordinary MinGW C program, runs in CI.
- [x] Pentium Pro instructions in programs built for i686 (CMOVcc, FCMOVcc,
      FCOMI/FUCOMI and their popping forms) are emulated on #UD, so they
      also run on the 486, Pentium and K6 (slowly where they are hot).
      CPUID is not changed, so programs still see the real CPU. Off with
      `SET W98RW_P6EMU=0` before W98RW
- [x] GDI32 and USER32 (`w32/gdi32/`, `w32/user32/`, C, import only
      KERNEL32): 8-bit palettized display through VBE 2.0+ linear frame
      buffer (640x480 by default, `W98RW_VIDEO=WxH` or `off`; VGA mode 13h
      without VBE), drawing straight into the frame buffer as the Windows 98
      display drivers do; the Windows 256-colour palette, pens, brushes,
      BIOS fonts, regions, ROPs, BitBlt/StretchBlt, DIBs and DIB sections.
      Windows with Windows 98 frames and captions, z-order and clipping,
      painting, the message queue, timers, keyboard (INT 16h), mouse
      (INT 33h) with a software cursor, moving and sizing, scroll bars,
      caret, BUTTON/STATIC/EDIT/LISTBOX/SCROLLBAR, the dialog keyboard
      interface, MessageBox, the shell hook for a taskbar. `GUITEST.EXE`
      (70 checks, pixels included) runs in CI; without /T it leaves a demo
      window open.
- [x] Menus: menu bars in the frame, popups (TrackPopupMenu), the system
      menu (Alt+Space), F10 and Alt+letter, arrows, Enter, Esc, mnemonics,
      menu templates (LoadMenuIndirect), ExitWindowsEx. SHELL.EXE's Start
      menu works.
- [x] Resources: FindResource/LoadResource in KERNEL32; LoadString,
      LoadBitmap, LoadImage (also from .BMP/.ICO files), icons from the EXE
      (colour + AND mask) and the system icons (IDI_*, drawn with GDI, shown
      in MessageBox); dialogs from DIALOG and DIALOGEX templates
      (CreateDialog*, DialogBox*) in dialog units of the 8x16 system font
- [x] The registry for Win32 programs: our `ADVAPI32.DLL` (Reg*A, as on
      Windows 98; the W calls and NT security fail as they do there) calls
      the kernel's registry through the DPMI host's vendor entry point
      (INT 2Fh AX=168Ah, "W98RW"), so VxDs and programs share one registry.
      Its hives are Windows 98 files: the loader reads `SYSTEM.DAT`
      (HKEY_LOCAL_MACHINE) and `USER.DAT` (HKEY_USERS) next to W98RW.SYS,
      the kernel reads the CREG format (`common/creg.c`, checked with a
      real Windows 98 SYSTEM.DAT: 6921 keys read and written back
      unchanged). There is one registry: the kernel, VxDs, ADVAPI32,
      DRVINST and CONTROL.EXE all use it (the tools through
      `common/regstore.c`: a snapshot of the live registry, changes written
      back with Reg* calls; on the host the files). A `SYSTEM.REG` text
      file is only an import: read under the hives at boot, removed once
      SYSTEM.DAT is written. ADVAPI32 writes changed hives back on
      RegFlushKey and when the program ends (old file kept as `.DA0`).
      `REGEDIT.EXE`: import/export of .REG files with Windows 98's
      command line (`/S`, `/E`); `tools/mkreg` converts between .REG text
      and SYSTEM.DAT/USER.DAT on the host. REGTEST.EXE runs in CI
- [x] REGEDIT's window on our USER32, laid out as in Windows 98: the key
      tree (an owner-drawn list box, as there is no tree view control),
      the values with Name/Data columns, the path in the status bar; new
      keys and string/binary/DWORD values, modify, rename (keys are copied
      and deleted), delete, import, export, refresh; keyboard as in 98
      (Enter, arrows, Tab, Del, F2, F5). `REGEDIT /C` keeps the text-mode
      editor (also used when W98RW_VIDEO=off). `REGEDIT /T` drives the
      window through all of that in CI
- [ ] A more compact registry tree (a full Windows 98 SYSTEM.DAT of 1 MB
      takes about as much heap); right-click menus and type-ahead in REGEDIT
- [x] Several programs at once: Win32 processes. The DPMI host gives the
      client several address spaces for its range 400000h-0B0000000h
      (vendor API 300h-304h: new, switch, free, query, shared memory), so
      every program gets its image base. The system DLLs live in the shared
      arena (0B8000000h-0C0000000h) once for all and allocate from a shared
      heap (`W98RW_SharedHeap`, HEAP_SHARED); a process's own state is its
      `struct proc` in KERNEL32 (`w32/kernel32/proc.c`). Scheduling is
      cooperative, as for Win16 tasks: a process gives the CPU away in
      GetMessage, PeekMessage, Sleep and WaitForSingleObject.
      `CreateProcessA` starts Win32 children; WaitForSingleObject,
      GetExitCodeProcess and TerminateProcess work on them. USER32 keeps
      each process's messages, paints, timers and classes apart; a
      SendMessage to another process's window goes through its queue with
      the usual pointer parameters copied (text, WINDOWPOS, MINMAXINFO,
      NCCALCSIZE, STYLESTRUCT, COPYDATA); the clipboard holds copies in the
      shared heap; when a process ends its windows are destroyed and a
      shared DLL nobody uses any more is detached (GDI32 gives the screen
      back). W32TEST runs two children, GUITEST a child with a window
      (cross-process messages, painting, WM_CLOSE), SHELL /T starts one
      from the taskbar. To do: threads, a fault ends only the process at
      fault (now the whole client), per-process current directory
- [ ] COMBOBOX; threads, SEH and exceptions, running a PE directly from
      the DOS prompt
- [ ] DeviceIoControl to VxDs (W32_DEVICEIOCONTROL)
- [ ] DirectX 1 to 9: reference and staged plan in
      [directx/](directx/README.md) (stages DX-0 to DX-10: prerequisites,
      DirectDraw HEL, DirectSound, DirectInput, 2D HAL drivers, Direct3D 2-7
      with a software device, 3D drivers for Rage Pro and Radeon M6,
      Direct3D 8/9, native driver hosting as a later decision)
- [x] Control panel `CONTROL.EXE` (`tools/control/`): pages Display (modes
      from EnumDisplaySettings or the VESA list, saved to
      `HKLM\Config\0001\Display\Settings`), Sound (installed MEDIA devices,
      preferred playback device), Mouse (speed, double-click time, button
      swap in `HKCU\Control Panel\Mouse`) and Drivers (installed devices,
      install from an INF with DRVINST's code). Plain Win32 GUI with
      standard controls only; functions a small USER32 may lack are looked
      up at run time. Settings code has host unit tests; the window runs
      on win98rw once USER32/GDI32 are in
- [x] Settings through ADVAPI32 (one registry in SYSTEM.DAT)
- [ ] Russian labels (resources in English and Russian, see National language support)

### National language support (Russian)

- [x] KERNEL32 code pages (`w32/kernel32/nls.c`, tables from
      `tools/mkcp.py`): ANSI 1250, 1251, 1252, OEM 437, 850, 866 and UTF-8
      in MultiByteToWideChar/WideCharToMultiByte (best fit, glyph
      characters); ACP and OEMCP from
      `HKLM\System\CurrentControlSet\Control\Nls\CodePage`, the locale
      from `HKCU\Control Panel\International` "Locale", as in Windows 98.
      Locales 0409h and 0419h: GetLocaleInfoA, GetDateFormatA (genitive
      months: "30 ноября 2026 г."), GetTimeFormatA, CompareString (Ё after
      Е), LCMapString, GetStringType, lstrcmpi
- [x] FindResource picks the user's language (then the same primary
      language, neutral, English)
- [x] Screen fonts with Cyrillic: GDI32 loads raster fonts from `.FON`
      files (`w32/gdi32/font.c`; SYSTEM.INI [boot] fonts.fon/oemfonts.fon,
      else SYS<acp>.FON and OEM<oemcp>.FON), AddFontResource, matching by
      charset, face, height and weight; ours are made by `tools/mkfon.py`
      from the Terminus Font (`fonts/`, SIL OFL 1.1): 8x16 bold System,
      8x16 Fixed, 6x12 Small, 8x16 and 6x12 Terminal (OEM). USER32
      CharUpper/IsCharAlpha by the ANSI code page, CharToOem/OemToChar.
      `NLSTEST /T` in CI; the test registry is Russian
- [ ] Russian keyboard layout and Alt+Shift / Ctrl+Shift switching,
      the En/Ru indicator on the taskbar
- [ ] Russian strings in SHELL, FM, CONTROL, REGEDIT and the MS-DOS Prompt
      (resources in both languages), the language on a control panel page
- [ ] Cyrillic in DOS: a code page 866 VGA font for full-screen text mode
      and a DOS keyboard driver (FreeDOS DISPLAY/KEYB) for the DOS VMs

### Shell

- [x] `SHELL.EXE` (`shell/`): desktop with shortcuts, taskbar with a Start
      button, task buttons and a clock. An ordinary Win32 GUI program (about
      17 KB, imports only KERNEL32, USER32 and GDI32, no C runtime). Start
      menu, desktop shortcuts and startup programs come from `SHELL.INI`.
      No CPU while idle: task buttons follow shell hook messages
      (`RegisterShellHookWindow`, polling once a second only without it), the
      clock wakes once a minute. Window classes `Progman` and `Shell_TrayWnd`
      as in Windows 95/98. Runs on our USER32; the interactive floppy ends
      in it, and `SHELL /T` in CI checks task buttons, Ctrl+Esc and the Start
      menu, the work area, starting a DOS program and a Win32 program (its
      task button, activation from it, WM_CLOSE)
- [x] KERNEL32 `CreateProcessA`/`WinExec`, first version: synchronous.
      DOS programs (.COM, MZ .EXE, .BAT through COMSPEC) run with INT 21h
      4B00h with our DOS environment segment (the PSP holds a DPMI selector);
      the screen goes to text mode and USER32 restores it afterwards. The
      process handle is signalled at once (`WaitForSingleObject`,
      `GetExitCodeProcess` from 4D00h). Win32 children are processes of
      their own (see Win32 above)
- [x] FreeCOM as a secondary shell (COMMAND /C, a new DOS VM) crashed
      with "Invalid Opcode": the build used FreeCOM's debug build, whose
      stack gets corrupted there; `scripts/freedos.sh` now takes the
      release (XMS swap) build
- [x] `DOSPRMPT.EXE` (`apps/dosprmpt/`), the MS-DOS Prompt: COMSPEC or a
      program in a new DOS VM, its text screen in a window (OEM font,
      blinking cursor), typed keys as scan codes, Alt+Enter full screen and
      back, closes with the VM. `DOSPRMPT.DLL` exports `DosPromptOpen` for
      the shell (no Win32 child processes yet): the Start menu's "MS-DOS
      Prompt" is `@dos` in SHELL.INI. `DOSPRMPT /T` and `SHELL /T` (opens
      it, types EXIT) run in CI. Fixed on the way: the GUI VM starved while
      a DOS VM waited for a key (SeaBIOS takes the timer IRQ in its own
      code), and queued key bytes were lost for a VM in protected mode.
      To do: mouse, copy/paste,
      INT 10h text output emulated for BIOSes that keep their own mode state
- [ ] Program icons from the EXE's resources, notification area
      (Shell_NotifyIcon for Winamp), Russian labels (Пуск) with a CP1251 font

### Applications

- [x] `FM.EXE` (`apps/fm/`): two-panel file manager instead of Explorer's
      folder windows: open, run, copy, move, rename, delete, new folder,
      command line, file types in FM.INI or the registry. 28 KiB, imports
      only KERNEL32/USER32/GDI32. Runs on win98rw (`W32RUN FM` on the
      interactive floppy): browsing, copy and new folder checked in QEMU.
      Runs programs with CreateProcessA: Win32 ones as processes of their own
