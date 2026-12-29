# Shell and registry

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## Shell and programs

The system disk boots into `SHELL`: a desktop with shortcuts and a
taskbar with a Start button. The menu and shortcuts come from
`SHELL.INI`. After them come the folders and files of
`C:\WINDOWS\DESKTOP` and `C:\WINDOWS\ALL USERS\DESKTOP`, where installers
put their shortcuts: see [Desktop folders](#desktop-folders). What to check:

- Start with the mouse and Ctrl+Esc (no DOS mouse driver is needed: the
  log says `input: PS/2 mouse on`); File Manager opens `FM.EXE`, Control
  Panel opens `CONTROL.EXE`, MS-DOS Prompt opens a DOS window;
- programs in `WIN.INI`, the registry and the StartUp folder start with the
  desktop ([AUTOSTART.md](../AUTOSTART.md)), without the first and last
  while Shift is held;
- the Windows key opens Start, Win+R, Win+E, Win+M and others work as in
  [the table](#the-windows-key);
- taskbar buttons: every program gets one, a click activates the window;
- Ctrl+Alt+Del opens Close Program (also over a DOS program that had the
  whole screen): the programs' windows, `[Not responding]` after one that
  stopped taking messages; End Task ends the chosen one, Esc closes the
  window. A program stuck inside a system DLL freezes everything: after
  5 s the log says `watchdog: thread ... has been in system code`, and
  Ctrl+Alt+Del ends it (`... ended by Ctrl+Alt+Del`); please send that
  log line if it ever appears;
- the clock in the corner of the taskbar; next to it the notification
  area: a program that keeps an icon there (Winamp can) shows it, the
  tip appears over it, clicks reach the program, and the icon goes when
  the program ends;
- on a laptop with an APM BIOS, the battery next to the clock and
  Stand By in the Start menu: what to check is in
  [cleanroom/apm.md](../cleanroom/apm.md#7-on-real-hardware) (`APMTEST` is
  on the test disks only, not in `C:\TESTS`);
- the DOS window: `DIR`, `VER`; Alt+Enter switches it to full screen and
  back, `EXIT` closes it; drag over text with the mouse, then the right
  button copies it, and the right button with nothing marked pastes it;
  a DOS program that uses the mouse shows
  its block cursor, which follows the pointer, and gets the clicks
  ([MOUSE.md](../MOUSE.md));
- FM: Tab switches panels, Enter opens, F5/F6 copy/move, F7 makes a new
  folder, F8 deletes, F10 exits (all keys in
  [../apps/fm/README.md](../../apps/fm/README.md));
- Start → Shut Down returns to DOS;
- the desktop's menu: a right click on an empty spot of the desktop (or
  the Menu key, or Shift+F10) shows Arrange Icons, Line Up Icons, Refresh
  and Properties; on a desktop item, Open, Delete and Rename. Properties
  opens Control Panel → Display: pick a picture
  under Wallpaper (the `.BMP` files of `C:\WINDOWS`, or Browse...), then
  Center, Tile or Stretch, and Background color...; Apply shows it on the
  desktop at once and keeps it for the next start. Please note how long
  a stretched 640x480 picture takes to appear on the slowest laptops and
  whether moving windows over the wallpaper feels slower than over the
  plain colour;
- colour depth: Control Panel → Display, pick 640x480 (or the screen's
  size) with 16 bits, then 32 (or 24) bits, Apply. The screen changes at
  once, the taskbar and windows are repainted in true colour, FM and the
  DOS window still work; then back to 8 bits. A mode the BIOS of a laptop
  lacks is not in the list. Please note which depths each laptop offers
  and whether any of them leaves a garbled or black screen (photo). The
  next start uses the mode last applied (it is in the registry).

The programs can also be started on their own from DOS: `W32RUN SHELL`,
`W32RUN FM`, `W32RUN CONTROL`, `W32RUN DOSPRMPT`.

### FM copy and move failures

`make test-fm` boots a small disk with a second one of 16 MiB as D:, by
the kernel's file system and by the FAT file system driver, and runs
[`FMTEST`](../../tests/fmtest.c): FM's own source with its panels and its
input box. The test answers the questions and makes a write, a flush, a
rename or a listing fail. The full disk, the files in use and the SUBST
drive are real. In a third run D: is served by
[faultdisk.py](../../scripts/faultdisk.py), which fails every write while
files are replaced. `fsck.fat` checks both disks afterwards. The `main` group
runs it too.

| Action | Result |
|---|---|
| F6 on a folder, other drive, No (skip existing) | Both versions of a file that exists stay, with the source folders above it. The rest moves. |
| the same, Yes | The destination gets the source bytes and attributes, the source folder goes |
| the same, Cancel or Esc | Every source file stays. Copies already complete stay too. |
| a write or the listing of the source folder fails | Only files with a complete copy go from the source |
| the flush before the sources are deleted fails | Every source file stays |
| the flush after files were replaced fails, or the disk fails every write | The files replaced since the flush before have their old contents and attributes back, the sources stay, and one message says so. The operation ends. |
| F6 on several marked items, Cancel or Esc at one of them | The items before it are moved, the sources of this one stay |
| a source file is in use | Its copy is made, it stays, and one message names the item |
| F5 or F6, Yes, with a failed or short write, a full disk, Esc or a failed rename | Both versions stay, the old one with its attributes. No temporary file is left. |
| F6 inside a drive, Yes, source in use | Both versions stay |
| a copy onto the same file through its short name or a SUBST drive | The file stays |

How [FM](../../apps/fm/fm.c) does it: an existing file is replaced by a
copy made next to it as `FMxxxx.TMP`. The old file then takes such a name
and the new one gets the old one's long name. If that rename fails, the old
file gets its name back. The old files wait until the disk is
[flushed](#one-flush-for-many-files) and are deleted then; if the flush
fails, they come back. A move between drives notes each file with a
complete copy, flushes the destination once, for all marked items, and then
deletes them. A folder goes only when everything
in it was copied. FM never empties a source folder by listing it again.

- Replacing a file needs room for the old and the new one at once. When the
  disk is full, the old files that wait go first and the copy is tried again.
- After a power failure the old contents of a file may be in `FMxxxx.TMP`,
  for at most the 64 files replaced last.

FM before H30 and H31, under the same checks, failed 35 to 40 of about
230: "No" deleted the skipped files with the source folder, and each
failed replacement lost the old destination. The same F6 with "No" was
also done with the keyboard in FM.EXE itself, before and after.

### One flush for many files

A write that fails in the background is told only by a flush, so FM and
`SHFileOperation` delete no replaced file before one (H37). A flush for each file
would cost about 0.1 s each on an old disk, so 64 files share one (our
choice, `PUT_FILES` in [`putfile.h`](../../common/putfile.h)), or fewer if
their names take 16 KiB.

`W32RUN FMTEST D: TIME` and `W32RUN SHFTEST D: TIME` print how long 200 files
of 4 KiB take from C: to D:. In ms on QEMU, 486, 20 MiB, both disks served
by `faultdisk.py` with a seek of 12 ms and 1536 KiB/s, mean of two runs. In
brackets: with the flush of D: that follows, so until all is on the disk.

| 200 files | FM before | FM now | SHFileOperation before | now |
|---|---|---|---|---|
| copy, new files | 282 (1025) | 309 (1047) | 98 (820) | 105 (826) |
| copy, all replaced | 179 (906) | 1323 (1388) | 177 (895) | 1288 (1353) |
| move of a folder, new files | 890 (1039) | 862 (1011) | 805 (967) | 785 (946) |
| move of a folder, all replaced | 976 (1126) | 1281 (1481) | 870 (1032) | 1170 (1370) |
| move, each file marked or named, all replaced | 21729 (21794) | 1315 (1504) | 24184 (24236) | 1151 (1338) |

So replacing 200 files returns after 1.3 s instead of 0.2, and the data is
on the disk 0.5 s later than before. Files that replace nothing cost no
flush. The last row was one flush for each item since H30 and H34; now
all items share it. Without the delays of the disk every row but that one is
within the spread of the runs, 0.1 to 0.4 s; that one took 0.4 to 0.6 s
and takes 0.2 to 0.4.

The sources before H37 fail these checks. With every write failing, the old
contents of all files that FM and `SHFileOperation` replaced were lost, in a
copy and in a move, and a copy reported no error.

### SHFileOperation copy and move failures

`make test-fm` also runs [`SHFTEST`](../../tests/shftest.c) on the same
two disks: [SHELL32's source](../../w32/shell32/fileop.c) with a copy, a
flush, a rename or a listing that fails. The two share the code that
replaces and deletes files, [`putfile.h`](../../common/putfile.h), and its
limits above. Temporary files are named `SHxxxx.TMP`.

| Operation | Result |
|---|---|
| copy or move onto a file; the copy or a rename fails, the disk is full, the target is in use | Both versions stay, the old one with its attributes. No temporary file is left. |
| move inside a drive onto a file, source in use | Both versions stay |
| move to another drive, No | The skipped files stay with the folders above them, the rest moves |
| the same, Cancel, or the flush fails | Every source file stays. Copies already complete stay too. |
| the same, a copy or the listing fails | The operation stops with the error. Only files with a complete copy go from the source. |
| the same, a source file in use | It stays next to its copy, the others move, and the call returns the error |
| the flush after files were replaced fails, or the disk fails every write | The files replaced since the flush before have their old contents and attributes back, the sources stay, and the call returns the error |
| several files onto one existing file | Refused. Each would replace the one before. |
| a folder into itself | Refused |
| a file onto itself, also by its short name or a SUBST drive | The file stays |

The flush and the deletion of the sources come once for the whole of
`pFrom`, but for each name with `FOF_MULTIDESTFILES`, where a target may be a
later source. The source before H34, under the same checks, failed 33 of
237 on the kernel's file system and 38 of 236 on the FAT driver. Among
them: a move of a file onto itself deleted it, of several files moved onto
one only the last was left, and a failed copy lost the old target.

### Desktop folders

`shell/shell.c` shows what is in the user's Desktop folder and in the one
of all users: at start folders first, then files, each by name. Hidden and
system files do not show. A double click opens a file as `ShellExecute`
does, a folder in the File Manager.

Compared on 23 December with the shell of the QuickInstall Windows 98 SE
disk on QEMU (its SHELL32 is 4.00.1111, which knows no folder of all
users, so that part is not compared). The same program put shortcuts, a
folder, a text file and a program into the Desktop folder, then made and
deleted files one by one, with `CreateFile` alone and through
`IPersistFile::Save`. The same on both:

- a new file shows and a deleted one is gone on a picture 3 s later,
  while the program that did it still runs. KERNEL32's change
  notification says whether a file changed in one of the two folders;
  win98rw looks at it once a second and only then reads them, but not
  behind a full-screen program. What a DOS program did shows when the desktop comes
  to the front or a window closes;
- the other items keep their places, a new one takes the first free one;
- a shortcut has the arrow in its corner. Its icon is the one the
  shortcut names (a program's, a DLL's or an `.ICO` file), else its
  target's; when the target is gone, the icon of the target's type;
- `SHGetFileInfo` with `SHGFI_ICON` gives a shortcut's icon with the arrow
  also without `SHGFI_LINKOVERLAY`, another file's only with it.

What the user can do with an item, seen on the same SE disk and done the
same way:

- drag it anywhere: every other dot of its picture and its name in black
  follow the pointer, and it stays exactly where it is dropped, on no
  grid. Esc or the right button gives the drag up. A file or a folder
  dropped on a folder of the desktop moves into it. Over another window
  nothing can be dropped;
- rename it: F2, Rename in its menu, or a click on the name of the item
  that is already selected. Enter or a click elsewhere takes the new name,
  Esc keeps the old one. The hidden extension of a shortcut stays;
- delete it: Del or Delete in its menu, after a question;
- the arrow keys go to the nearest item in that direction.

The places are kept in `HKCU\Software\win98rw\Desktop`, a value for each
item, and are there after a restart. An item whose place is outside a
smaller screen goes to a free place until the screen is large again.

The items of `SHELL.INI` can be dragged and renamed too, and the ones with
a full path (Winamp) deleted: this changes the section of `SHELL.INI` in
use. My Computer, Control Panel and MS-DOS Prompt cannot be deleted.

Different from SE: there is no Recycle Bin, a deleted file is gone; one
item is selected at a time; nothing can be dragged from or to a window
or dropped on a program; Arrange Icons has one order (the one at start).

IrfanView 4.44's setup program puts two shortcuts there. Both show with
their own icons while its last page is still open, and a double click
starts the thumbnails with the shortcut's arguments.

`SHELL /T` check 19 covers the folders, the places and the watch, check 39
dragging, the kept places, renaming, moving into a folder and deleting,
`APPTEST` check 68 the arrow (both in `make test-shell`).

### Drives

`SHGetFileInfo` and My Computer's `IShellFolder` name and describe the drives as Windows 98 SE does (COMTEST 31):

| Drive | Name | Attributes |
|---|---|---|
| floppy | `3½ Floppy (A:)`, in Russian `Диск 3,5 (A:)` | F2000144h |
| hard disk | label and letter, ` (C:)` without a label | F0000144h |
| CD | `Diablo (D:)`, the icon that `icon=` in `AUTORUN.INF` names | F0000144h, here F2000144h |

A label in capitals keeps only the first one. A floppy drive is listed, comes first and is not read
for it. `GetVolumeInformation` fails for a floppy drive without a disk.

The type of `C:` and `C:\` is "Local Disk". `C:x` is a folder in the current one of drive C:, so a
"File Folder" (APPTEST 41).

`SHGetFileInfo` with `SHGFI_ICONLOCATION` gives no file here.

### Control Panel in My Computer

My Computer's `IShellFolder` lists Control Panel before the drives when
folders are asked for, and answers as SE's SHELL32 4.72 (COMTEST 31):

- the attributes are 20000004h (a folder that can be linked to), the type
  is "File Folder" and there is no path. Its name is the same for every
  flag, also for parsing. In `CompareIDs` it comes after the drives;
- `CSIDL_CONTROLS` and the name
  `::{20D04FE0-3AEA-1069-A2D8-08002B30309D}\::{21EC2020-3AEA-1069-A2DD-08002B30309D}`
  give a list of two items. The second class alone works only in My
  Computer;
- it can be bound to: its items are the pages of CONTROL.EXE, with
  attributes 4 and their own icons. SE has its applets there;
- `ShellExecuteEx` with `SEE_MASK_IDLIST` opens Control Panel, a page, My
  Computer (FM.EXE) or whatever file or folder the list names.

SE also lists Printers; win98rw does not, as it has [no printing](../cleanroom/no-printer.md). FM.EXE shows the drives only; its Control Panel is
the desktop's icon and the Start menu's entry.

### Control Panel from the keyboard

`CONTROL.EXE` can be used without a mouse. Its page buttons are the tabs of a
[property sheet of Windows 98 SE](../cleanroom/propsheet.md#keys):

| Key | What it does |
|---|---|
| Tab, Shift+Tab | the next or previous control of the page. The page buttons are one stop, a group of radio buttons too |
| arrow keys | on the page buttons the next page, which opens at once; in a group the next radio button, which gets checked; in a list the next line |
| Ctrl+Tab, Ctrl+PgDn; with Shift, Ctrl+PgUp | the next page or the one before, from anywhere and round the ends |
| Alt and the underlined letter | that control. A push button is pressed without getting the focus |
| Enter | the button with the thick border: Apply, or on Drivers the one that belongs to the list or the path with the focus, on Device Manager Properties |
| Space | the button or box with the focus |
| Esc | closes the window; what was not applied is dropped |

A page opens with the focus on its first control, unless the page buttons
have it and keep it. The focus comes back to the same control after a
device's sheet, a message box or another window. The underlined letters
are those of the interface language, so Alt with a Russian one needs the
Russian layout. The window opens inside the screen without the taskbar.

`CONTROL /T` goes through every page with Tab and Shift+Tab, checks that
no two controls of a page share a letter, and presses the other keys
except Esc. All pages were looked at on 640x480 with 256 colours in both
languages: nothing is cut, and the longest help text of win98rw Settings
has room for its four lines.

### Foreground and taskbar buttons

`TASKPROB.EXE` (`tools/taskprobe/taskprobe.c`, built by `make images`)
asks two questions on Windows 98 and win98rw: may a program take the
foreground, and does a window have a taskbar button. `/F` runs the first
part, `/B` the second, `/Q` the last two foreground cases, `/T` keeps the
log on port E9h only. `C:\TESTS\TASKPROB.EXE /L` on the system disk
lists the top-level windows with their styles and owners in
`C:\TASKPROB.LOG`, to find the window behind a button. `tools/fsprobe/fsdrive.py MONITOR_SOCKET
DEBUGCON_LOG OUT_DIR` presses the keys and takes the pictures. On win98rw
add `Probe=C:\TASKPROB.EXE /T` to `[Startup]` in `SHELL.INI` on a copy of
`system.img`. On Windows 98 set `run=C:\TASKPROB.EXE` in `WIN.INI` and put
the switches in `C:\TASKPROB.ARG`.

Compared on 22 December with Windows 98 SE (QuickInstall, QEMU, Pentium
MMX, 64 MiB, Cirrus). A program takes the foreground from another
process when:

| Case | SE | win98rw |
|---|---|---|
| it was started after the last key or button, by any program, also by one that has ended | yes | yes |
| the same, its window shown inactive, `SetForegroundWindow` 3 s later | yes | yes |
| the same, a second window after its first was destroyed | yes | yes |
| the same, a second window while its first is still shown and another program is in front | only with `SetForegroundWindow` | the same |
| the user opened and closed Start after it was started | no, `SetForegroundWindow` returns 0 | the same |
| the same, but it was in front before that and its only window was destroyed | yes | no |

`SetForegroundWindow` on the window that is already in front returned 0
on SE and returns 1 here. After a program ends SE activates the taskbar
or the desktop, win98rw may leave no window active.

A window has a button while it is shown if it has no owner and is no tool
window, or if it has `WS_EX_APPWINDOW`. An empty title, no caption, size
0, a place off the screen and `WS_DISABLED` do not matter, so a window
without a title has an empty button on both systems. Hiding the window
removes the button. SE keeps the button of a window that becomes a tool
window while shown even after the window is gone. win98rw removes it with
the window.

### The Windows key

The key opens Start when it is let go with no other key pressed meanwhile.
Shift, Ctrl or Alt pressed before it change nothing. The shell registers the
combinations as [hot keys](win32.md#hot-keys):

| Keys | Windows 98 SE | win98rw |
|---|---|---|
| Win | Start | the same |
| Win+R | Run | the same |
| Win+E | Explorer | File Manager (`FM.EXE`) |
| Win+Pause | System Properties | Control Panel, Device Manager |
| Win+M | minimizes every window with a taskbar button, the desktop gets the keyboard | the same |
| Win+Shift+M | brings them back, the front one last | the same |
| Win+Tab, Win+Shift+Tab | the keyboard goes to a taskbar button, then to the next or the one before; Enter opens its window | the same, also with the arrow keys, Space, and Esc to go back |
| Win+D | not in the shell measured, see below | minimizes the windows, again brings them back |
| Win+F, Win+Ctrl+F, Win+F1 | Find, Find Computer, Help | go to the program: there is nothing to open |

The SE measured (QuickInstall micro) has the shell without the desktop
update, which leaves Win+D to the program, and Microsoft's
[list for Windows 98](<https://learn.microsoft.com/en-us/previous-versions/cc751408(v=technet.10)>)
does not name it either. Win+D here is our addition, after the shell with the
desktop update, and has not been compared with it.

While a program holds the system's keys back (`SPI_SETSCREENSAVERRUNNING`,
DirectDraw's exclusive mode) none of this works, on SE too: a full-screen game
gets the keys as ordinary ones. SE then keeps the release of the Windows key
from the program, win98rw passes it on. A DOS program that has the whole
screen gets the keys itself on win98rw; SE was not compared there.

`SHELL /T` presses Win, Win+R and Win+M through QEMU's monitor
(failures 59 to 61). `HOTKPROB /K` ([source](../../tools/hotkprob/hotkprob.c))
goes through the whole table, `/L` through the case of the held keys. Start it from `[Startup]` of
`SHELL.INI`, on SE from `run=` in `WIN.INI` with the switches in
`C:\HOTKPROB.ARG`, and let `tools/fsprobe/fsdrive.py MONITOR_SOCKET
DEBUGCON_LOG OUT_DIR` press the keys and take the pictures. Compared on
29 December 2026 in QEMU with the Cirrus card.

### The taskbar and full-screen windows

`SCRPROBE /B /S` ([how to run it](display.md#who-has-the-screen)) watches the
taskbar while windows grow, shrink and go. USER32 tells the shell when a
visible top-level window starts or stops covering the screen
(`W98RW_HSHELL_FULLSCREEN`, `W98RW_HSHELL_WINDOWED`). On both systems the bar goes
behind within 150 ms when the active window grows to the screen or past
it, and a window one row or column smaller, or the size of the work area,
does not count. It comes in front again when the window shrinks or is
minimized. While the window covers the screen the bar stays behind also when
another window is active, such as a message of a setup program; it comes in
front only while it is active itself (`SHELL /T` check 58). The differences:

| Case | SE | win98rw |
|---|---|---|
| the full-screen window becomes one row shorter | stays behind | comes in front |
| the window is hidden or destroyed | in front at once | within 600 ms |

## Registry and RegEdit

The registry is stored as in Windows 98: `SYSTEM.DAT` and `USER.DAT`
next to `W98RW.SYS` (at startup you see `Registry: loaded ...`). There is
one registry for everyone: the kernel, drivers, DRVINST, the control
panel and programs see the same keys. A text `SYSTEM.REG` (REGEDIT4), if
placed next to it, is read at startup as an import (values from
`SYSTEM.DAT` win) and deleted after the first registry write. The files
of a real Windows 98 (hidden, from `C:\WINDOWS`) work too: copy them next
to `W98RW.SYS`, and programs and drivers will see its settings.

    W32RUN REGEDIT                               editor window, as in Windows 98
    W32RUN REGEDIT /C                            text-mode editor (HELP lists the commands)
    W32RUN REGEDIT FILE.REG                      import (/S: no message)
    W32RUN REGEDIT /E FILE.REG HKEY_CURRENT_USER export a branch (no key: everything)

The window has the key tree on the left and the values on the right.
Enter or a double click opens a key or edits a value, the right and left
arrows expand and collapse keys, Tab moves between the halves, Del
deletes, F2 renames, F5 refreshes. New keys and values: Edit > New; .REG
import and export: the Registry menu. A right click (or Shift+F10, or the
menu key) shows a shortcut menu: on a key Expand/Collapse, New, Delete,
Rename, Export and Copy Key Name; on a value Modify, Delete, Rename; below
the values New. Typing letters goes to the next key or value whose name
starts with them: letters less than a second apart make one prefix, and
the same letter again steps to the next name starting with it. The border between the halves and
the width of the Name column can be dragged with the mouse.

In text mode: `dir`, `cd Software`, `cd ..`, `set Name Text`,
`set Number dword:1f`, `del Name`, `md Key`, `rd Key`, `export`,
`import`, `exit`.

Changes are written to `SYSTEM.DAT`/`USER.DAT` two seconds after the
last one in a windowed program, and when a program exits (the old copy
stays as `SYSTEM.DA0`/`USER.DA0`, unless the disk is too full for both).
REGTEST locks the staging file, backup and current hive in turn. Each
failed flush must leave the previous image and backup in place and
allow a retry. Only a full disk with a current hive allows the writer
to discard a backup to make room for the staging file.
To check: change a setting in Control Panel, wait for the disk light,
switch the power off, and the setting must be there after the next boot.
`W32RUN REGEDIT /T` walks through the editor window by itself (keys,
values of all types, renaming, export, deletion, import, the shortcut
menus, search by the first letters); expect
`REGEDIT: PASS`.
