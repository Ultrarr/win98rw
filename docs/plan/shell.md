# Stage 5. Shell and programs

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

Done:

- `SHELL.EXE` (#18, #28): a desktop with shortcuts, a taskbar with the
  Start button, task buttons, a clock and the En/Ru indicator; menu
  and shortcuts from `SHELL.INI`, [autostart](../AUTOSTART.md) from there,
  `WIN.INI`, the registry and the StartUp folder; Programs also lists the
  `Start Menu\Programs` folder (installers' shortcuts and their folders,
  read each time the menu opens, #232), and the desktop shows the Desktop
  folders of the user and of all users as they change, shortcuts with
  their own icon and the arrow
  ([Desktop folders](../testing/shell.md#desktop-folders), #633, #646);
  desktop items are dragged, renamed and deleted there, and their places
  are kept over a restart (#647).
  No C runtime, no CPU use when
  idle. Window classes `Progman` and `Shell_TrayWnd`, as in 95/98. The
  taskbar goes behind a full-screen window (#214). The desktop's
  wallpaper (centred, tiled or stretched, from
  `HKCU\Control Panel\Desktop` and `SPI_SETDESKWALLPAPER`) and
  background colour, kept as a bitmap in the screen's format so a repaint
  is a few blits; the desktop's shortcut menu (Open on an item; Refresh
  and Properties, which opens Control Panel → Display) (#386).
- `FM.EXE` (#19, #26): a two-panel file manager instead of Explorer
  windows ([../apps/fm/README.md](../../apps/fm/README.md)).
- `CONTROL.EXE` (#22, #25, #95): Display (with the wallpaper, its layout
  and the background colour), Sound, Mouse, Game controllers,
  Language, Drivers, win98rw Settings (#167, [SETTINGS.md](../SETTINGS.md))
  and Device Manager pages; settings in the registry.
- The Device Manager (#182, #183): every device of `HKLM\Enum` in a tree
  by class, a device's Properties with Windows 98's General (status,
  "Disable in this hardware profile"), Driver and Resources pages and the
  driver's own property pages, and Remove
  ([cleanroom/configmg.md](../cleanroom/configmg.md),
  [cleanroom/win16-thunks.md](../cleanroom/win16-thunks.md) §9).
- `DRVINST.EXE` (#17, #144, #152): installs a driver from a Windows 95/98
  INF the way the Windows 98 device installer does, and removes it;
  `DRVINST /F` and the Drivers page find drivers for the computer's
  devices in a driver pack (`make system DRIVERPACK=1`,
  [DRIVERPACK.md](../DRIVERPACK.md)).
- `REGEDIT.EXE` (#23, #34, #380): the window as in Windows 98, .REG
  import and export, a text mode, the Windows 98 command line; shortcut
  menus on keys and values, going to a name by typing its first letters.
- `DOSPRMPT.EXE` (#32): the MS-DOS window, Alt+Enter for full screen; the
  mouse (INT 33h from the kernel, clicks queued, #220), marking, copying
  and pasting text (#140, [MOUSE.md](../MOUSE.md)); a key goes down and up
  in the VM when it does on the keyboard (#224), the title the program
  sets (#237), the offer of MS-DOS mode (#210).
- Graphics in the DOS window: a virtual VGA for modes 4-6, 0Dh-13h and
  mode X, planar memory and the video BIOS emulated, Alt+Enter both ways
  (#155, [DOSGFX.md](../DOSGFX.md)); mode sets of DPMI programs, which go
  to full screen on the first access to planar video memory from protected
  mode (#194) and can return to the window with Alt+Enter (#891).
  What games probe: the retrace bit by the clock (#221), the
  VGA's registers read back (#226), the VBE window function and
  protected-mode table (#202, #224), files read into EGA memory (#222).
- The desktop's mouse without a DOS driver: USER32 reads the kernel's PS/2
  driver or a USB mouse (#140, #156, [MOUSE.md](../MOUSE.md)).
- Icons (#195, [../icons/README.md](../../icons/README.md)): the system icons,
  folders, drives and file types, our programs', the Start button, desktop
  items, task buttons and title bars; 16 or 256 colours by the screen;
  programs' own icons read from their EXE files. The Start menu and the
  Control Panel's page buttons, the mouse pointers and COMCTL32's toolbar
  images (#196); animated pointers (`.ani`) and OLE32's `DoDragDrop` with
  its move and copy pointers (#198); the animated starting pointer and
  start feedback for programs started from the shell (#199).
- The notification area: programs' icons from `Shell_NotifyIcon` next to
  the clock (16x16 copies kept by the shell), their tips, the mouse to the
  program as its callback message, icons of ended programs dropped,
  `TaskbarCreated` when the shell starts; tips over the battery and the
  clock (the date) (#382). The battery's charge is shown next to the
  clock on a machine with an APM BIOS, with Stand By in the Start menu
  (#376, stage 7).

## H. Desktop tools

| ID | State | Next result |
|---|---|---|
| H06 | [QEMU SB16 passed](../testing/drivers.md#h06-driver-update-and-reboot) | `make test-shell` verified Update Driver, cancellation, allocated resources and profiles 0001 and 0002 across five boots on 486, also in the [Docker toolchain](https://github.com/Ultrarr/win98rw/actions/runs/51106541293). |
| H07 | Mode 03h text, mouse cursor and INT 33h queries match Windows 98 SE | [H07 comparison](../MOUSE.md#h07-comparison-with-windows-98-se) confirms INT 10h AX=0083h preserves text. With the pointer shown, the cell reads 1E58h in the window, 6158h full screen and 1E58h after the second 55 ms Alt+Enter. [MOUSTEST /C](../MOUSE.md#int-33h-capability-queries) checks the button count and wheel query. Other video BIOSes and serial mice remain untested here. After #891, repeat Alt+Enter with planar VGA too. [VESA and some planar instructions](../DOSGFX.md#left) still need full screen. |
| H30 | Done ([#774](https://github.com/Ultrarr/win98rw/pull/774)) | [FM cross-drive move](../testing/shell.md#fm-copy-and-move-failures). Skipped, failed and copied entries are told apart. After one flush only the copied sources go. Skipped files, their parent folders and entries missed by a failed enumeration stay. |
| H31 | Done ([#774](https://github.com/Ultrarr/win98rw/pull/774)) | [FM replacement](../testing/shell.md#fm-copy-and-move-failures). The new copy is made next to the existing file, which goes only once the new one has its name. The old bytes and attributes survive a failure or cancellation, also of a same-drive rename. |
| H32 | Done ([#772](https://github.com/Ultrarr/win98rw/pull/772)) | [W98AGENT file CRC](../W98LINK.md#read-errors-during-a-file-crc): a failed read is answered with its error, in W98SYNC too. Checked on the host with every read failing in turn, not with a disk error in the guest. |
| H33 | Done ([#772](https://github.com/Ultrarr/win98rw/pull/772)) | [Python file transfers](../W98LINK.md#python-download-failures): `get` and `put` check the whole file, and a failed `get` leaves the local file as it was. The error paths are checked on the host. |
| H34 | Done ([#779](https://github.com/Ultrarr/win98rw/pull/779)) | [SHFileOperation](../testing/shell.md#shfileoperation-copy-and-move-failures), as H30 and H31 for FM: a replaced file goes only once the new one has its name, a source on another drive only after its copy was flushed. A move onto itself no longer deletes the file. The order of the calls is our own and was not compared with SE. |
| H35 | Done ([#778](https://github.com/Ultrarr/win98rw/pull/778)) | [Files written by w98link.exe](../W98LINK.md#windows-download-failures): `get` and `shot` replace the local file only once the new one is written whole. Checked on Windows with a full NTFS and a full FAT32 disk, against an agent in memory, not over a cable. |
| H37 | Done ([#782](https://github.com/Ultrarr/win98rw/pull/782)) | [Flush before a replaced file goes](../testing/shell.md#one-flush-for-many-files), in FM and `SHFileOperation`: one for 64 files. If the disk fails, the old files come back. Checked with a disk that fails every write. Many marked files moved to another drive share one flush too. |
| H38 | Done ([#782](https://github.com/Ultrarr/win98rw/pull/782), [#814](https://github.com/Ultrarr/win98rw/pull/814)) | [Files sent over the serial link](../W98LINK.md#replacing-a-file) with `put` and `sync` arrive under another name and take their place whole, by the new REPLACE request of W98AGENT and W98SYNC. Checked on QEMU's COM1 and, for broken links, against an agent in memory; not over a cable. |
| H39 | Done ([#826](https://github.com/Ultrarr/win98rw/pull/826)) | [A DOS window ended from outside](../testing/dos.md#a-dos-window-ended-from-outside) (`TerminateProcess`, Close Program) takes its DOS machine along: the memory, XMS blocks and open files come back and `DOSRUN` gets the machine to itself. |
| H40 | Done ([#830](https://github.com/Ultrarr/win98rw/pull/830)) | [Control Panel from the keyboard](../testing/shell.md#control-panel-from-the-keyboard): Tab, the arrow keys, Alt+letter, Enter, Esc and Ctrl+Tab on all eight pages, looked at on 640x480 in English and Russian. A key typed ahead of a change of the focus now [goes to the new control](../testing/win32.md#keys-that-a-program-presses), as on SE. |
| H41 | Done ([#831](https://github.com/Ultrarr/win98rw/pull/831)) | [GDI objects a program did not delete](../testing/win32.md#gdi-objects-a-program-leaves) go when it ends. Found with DOS windows ended in graphics mode, it held for every program. |
| H42 | Done ([#876](https://github.com/Ultrarr/win98rw/pull/876)) | [What starts with the desktop](../AUTOSTART.md): `load=` and `run=` of `WIN.INI` and the StartUp folders were not read. Programs, batch files and shortcuts there start in SE's order, with its window states and folders, and Shift leaves them out. A batch file whose path has blanks runs from the shell, and `CreateProcess` [refuses files that are no programs](../testing/win32.md#files-that-are-no-programs). `AUTOTEST` passes. |
| H43 | Done ([#953](https://github.com/Ultrarr/win98rw/pull/953)) | [The Windows key and its combinations](../testing/shell.md#the-windows-key): alone it opens Start, with R, E, M, Shift+M, Tab and Pause it does what Windows 98 does, as far as our shell has it. Win+D is our addition. Before, nothing happened. `RegisterHotKey`, a stub until now, [works for every program](../testing/win32.md#hot-keys). Compared with SE by `HOTKPROB` and, for injected keys and posted characters, [the queue and hook checks](../directx/winetest.md#windows-98-se-expectations). Win+F and Win+F1 stay without effect: there is no Find and no Help. |

See [H01–H05](win32.md#h-stability-and-compatibility) for kernel, Win32
and Win16 diagnostics.
