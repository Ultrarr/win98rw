# FM.EXE: file manager

A small two-panel file manager that replaces Explorer's folder windows in
win98rw. One small executable, no C runtime, imports only KERNEL32, USER32
and GDI32 (ADVAPI32 is loaded only to look up file associations). Panels,
drive bars, the command line and the key bar are drawn by FM itself, so the
only USER32 controls it uses are EDIT and BUTTON (in its input box) and
MessageBox. It runs on Windows 95/98 as well, which is how it is checked
against Explorer.

| Key | Action |
| --- | --- |
| Tab | other panel |
| Enter, double click | open a folder, run a program, open a file |
| Backspace | folder up |
| Insert, Space, right click | mark |
| F2, Shift+F6 | rename |
| F3 / F4 | view / edit (NOTEPAD unless set in FM.INI) |
| F5 / F6 | copy / move to the other panel (folders with everything in them) |
| F7 | new folder |
| F8, Del | delete (asks first) |
| F9 | edit FM.INI |
| F10, Alt+X | quit (panels are remembered) |
| Alt+F1 / Alt+F2, click on the drive bar | drive of the left / right panel |
| Ctrl+R | reread both panels |
| Ctrl+Enter | current name to the command line |
| Esc | clear the command line, stop a copy or delete |

Typing goes to the command line below the panels; Enter runs it in the
active panel's folder (`cd folder` and `D:` change the panel instead).
Programs that do not start directly go through `%COMSPEC% /K`, so DOS
commands leave their window open.

FM speaks English and Russian: its texts are a STRINGTABLE in both languages
([fm.rc](fm.rc), IDs in [fmres.h](fmres.h)), and LoadStringA picks the one of
the user's language (HKCU\Control Panel\International "Locale"), English for
any other. Dates and times in the panels come from GetDateFormatA and
GetTimeFormatA for the user's locale; names sort with lstrcmpiA, so Cyrillic
names sort alphabetically too.

Which program opens which file type is set in [FM.INI](FM.INI), which is kept
next to FM.EXE. `FM.EXE C:\SOME\FOLDER` opens the left panel there.

Copying uses its own 64 KiB buffer loop (time stamps and attributes are
kept), so a long copy shows progress (drawn at most ten times a second: on a 486
the line and the key bar take 60 ms) and stops on Esc. When a target exists
FM asks once per operation: overwrite all, skip existing, or stop. The new
file is written next to the old one and takes its place when it is complete.
The old one goes once the disk has the new one, so replacing needs room for both. Moving inside a drive is a rename. Across
drives it is a copy, after which the copied files are deleted; what was
skipped or failed stays where it was. Esc during the copy keeps every source
file. `make test-fm` runs the [checks](../../docs/testing/shell.md#fm-copy-and-move-failures).

On win98rw: File Manager on the desktop, or `W32RUN FM` without it. The
system disk has FM.EXE and FM.INI.

Build: `make build/FM.EXE` (in the toolchain container, or any MinGW).
