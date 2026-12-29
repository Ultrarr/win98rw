# What starts with the desktop

The programs that `SHELL.EXE` (`shell/shell.c`) starts by itself, in this
order:

| From | When and how |
|---|---|
| `HKLM\...\RunOnce` | before the desktop, one after the other ([Run and RunOnce](REGSVR32.md#run-and-runonce)) |
| `load=` in `[windows]` of `WIN.INI` | once the desktop is up, minimized without the focus |
| `run=` in the same section | as an ordinary window |
| `HKLM\...\Run`, `HKCU\...\Run` | command lines for `CreateProcess` |
| the StartUp folder of all users, then the user's (`Start Menu\Programs\StartUp`) | each file by name, as if it were opened |
| `HKCU\...\RunOnce` | |
| `[Startup]` of `SHELL.INI` | win98rw's own |

Each is started without waiting for the one before, except in the first
row. `SHELL /T` (the test run) starts none.

## WIN.INI

- Blanks and commas separate the files. Quotes mean nothing and nothing
  can have arguments: `run=C:\X.EXE /A` opens `/A` as a file.
- A file is anything that can be opened: a program, `.BAT`, `.PIF`,
  shortcut, document or folder. Without a path it is looked up as any
  program, without an extension as `.EXE`, `.COM`, `.BAT`, `.PIF` and `.LNK`
  in turn.
- Its current folder is its own, a shortcut's the one that it names.
- `load=` also minimizes a shortcut that asks for another window. With
  `run=` the shortcut decides.
- For a file that cannot be opened a box comes up. The next file waits
  until it is answered.

## The StartUp folder

- Hidden and system files and `desktop.ini` are left out. A folder in it
  opens in the file manager, what is inside does not start.
- The current folder is `C:\WINDOWS`, unless a shortcut names one.
- A batch file gets its short name as `%0`, like
  `C:\WINDOWS\STARTM~1\PROGRAMS\STARTUP\X.BAT`.

Shift held down while the desktop comes up leaves out `WIN.INI` and the
StartUp folders. The registry's programs and `[Startup]` start all the same.

## Compared with Windows 98 SE

A probe under several names, batch files and shortcuts to it stood in all
these places on Windows 98 SE (4.10.2222) and on `system.img` in QEMU.
The order, the window's state, the current folders of the files in
`WIN.INI`, the boxes and Shift are the same. The Windows disk is the
QuickInstall micro image, whose Explorer is Windows 95's (4.00.950). Not
checked with Windows 98's own Explorer: the StartUp folder of all
users, which that one does not have.

Known differences:

- On Windows 98 the current folder of the StartUp folder's programs is
  Explorer's own: `C:\WINDOWS`, or `C:\WINDOWS\Desktop` when nothing in
  `WIN.INI` started before.
- Names without an extension were compared for `.EXE` only.
- The DOS window of a batch file closes at its end. On Windows 98 it stays
  as "Finished".
- `HKLM\...\RunServices`, which Windows 98 starts before `RunOnce`, is not
  read.

`CreateProcess`, and so the `Run` keys, refuses a shortcut or a document
([files that are no programs](testing/win32.md#files-that-are-no-programs)).

## Test

`AUTOTEST.EXE` (`tests/autostart/`) in the `system` group of
`make test`: programs, batch files and shortcuts in each place on a copy of
the system disk, long names, a hidden file. The copies share a named mutex
while writing their debug lines. The test requires all 14 records, in any
order, including the two refusals. Boxes and Shift were checked by hand.
