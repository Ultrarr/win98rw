# GRPCONV.EXE

Old setup programs (Windows 3.x style, and Windows 95 ones that kept that
habit) do not make Start menu shortcuts themselves. They write
`SETUP.INI` in the Windows directory and run `grpconv -o`, and Windows 98's
GRPCONV turns that file into folders and shortcuts under
`Start Menu\Programs`. Parkan's installer works this way. win98rw's
`GRPCONV.EXE` (in `C:\WINDOWS`, source `w32/grpconv/grpconv.c`) does the same,
and the shell's Programs menu then shows the new folder.

## SETUP.INI

```
[progman.groups]
groupX=NIKITA
[groupX]
"PARKAN Release","C:\PARKAN\PARKAN.EXE",,,,"C:\PARKAN\"
```

- Each line of `[progman.groups]` is `section=group name`. The group name
  becomes a folder under Programs; a `\` in it makes subfolders.
- Each line of that section is one item, comma separated, with optional
  quotes: description, command line, icon file, icon index, a field we
  skip, working directory.
- The shortcut is `<description>.lnk`. Characters that a file name may not
  hold become `_`. With no description, the program's name without its
  extension is used.
- The command line's program is the quoted part, else the whole line when
  it names a file, else everything up to the first blank. The rest are the
  shortcut's arguments.
- A line with only a description removes that shortcut.

## Our choices

- Every switch (`-o`, `-m`, `-s`, none) does the same: there are no Program
  Manager `.GRP` files to convert here.
- `SETUP.INI` stays where it is.
- Exit code 0, or 1 when `SETUP.INI` has no `[progman.groups]` or the
  Programs folder cannot be found.

APPTEST check 59 runs it on a small SETUP.INI and reads the shortcut back.
