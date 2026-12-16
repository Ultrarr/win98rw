# Shell and registry

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## Shell and programs

The system disk boots into `SHELL`: a desktop with shortcuts and a
taskbar with a Start button. The menu and shortcuts come from
`SHELL.INI`. What to check:

- Start with the mouse and Ctrl+Esc (no DOS mouse driver is needed: the
  log says `input: PS/2 mouse on`); File Manager opens `FM.EXE`, Control
  Panel opens `CONTROL.EXE`, MS-DOS Prompt opens a DOS window;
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
  the Menu key, or Shift+F10) shows Refresh and Properties; on a desktop
  item, Open. Properties opens Control Panel → Display: pick a picture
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
To check: change a setting in Control Panel, wait for the disk light,
switch the power off, and the setting must be there after the next boot.
`W32RUN REGEDIT /T` walks through the editor window by itself (keys,
values of all types, renaming, export, deletion, import, the shortcut
menus, search by the first letters); expect
`REGEDIT: PASS`.
