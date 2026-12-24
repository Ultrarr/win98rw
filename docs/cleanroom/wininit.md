# WININIT.INI: files replaced at the next start

A setup program cannot replace or delete a file that is in use. On Windows
95 and 98 it copies the new one next to it, writes down what to do in
`WININIT.INI` in the Windows directory and asks for a restart. The next
start does it before anything is in use. Code: `tools/wininit/wininit.c`
(`WININIT.EXE`, a DOS program), `common/ini.c` (`ini_set`),
`w32/kernel32/profile.c`, `w16/setupx16.c`.

Sources: the Win32 SDK (`MoveFileEx`, "Moving and Replacing Files": the
`[rename]` section and its short names), Ralf Brown's Interrupt List for
DOS, and what Windows 98 SE's own start did with about 95 small
`WININIT.INI` files, seen from the files left on the disk and the text on
the screen. One file with many kinds of line went through a whole start of
Windows; the rest ran one after another from `AUTOEXEC.BAT`, by SE's own
`WININIT.EXE`, before Windows.

## When it runs

`FDCONFIG.SYS` of the [system disk](../testing/boot.md#the-system-disk)
starts `C:\WINDOWS\WININIT.EXE` (`INSTALL=`) before `W98RW.COM`, so even
the kernel and KERNEL32 can be replaced. The file is looked for next to the
program. Without one, the program ends at once and prints nothing.

## The file

- Only the first `[rename]` section counts, in any case and with anything
  after the `]`. A blank before the `[` hides it. It ends at the next `[`.
- Lines are done from the top, each on its own: one that fails stops
  nothing. The same name may be there many times (`NUL=` usually is).
- `new name=old name`. Blanks, commas and `=` part the words, so blanks
  around the `=` do no harm, and a name with a blank in it cannot be
  written, with or without quotes. Lines that try are passed over.
- `/` works as `\`. A name without a drive is taken from the root of `C:`.
- Empty lines and lines that start with `;` are passed over.

| Line | What happens |
|---|---|
| `C:\D=C:\S` | `C:\D` is deleted, also when it is read-only, hidden or system, then `C:\S` gets its name and keeps its own attributes and date. The two may be in different directories |
| the same, `C:\S` is missing | nothing: `C:\D` stays, no message |
| the same, `C:\S` is a directory | it is renamed, when `C:\D` is not a directory and both are in the same one |
| the same, `C:\D` is a directory, or in a directory that does not exist | a message, `C:\S` stays |
| `NUL=C:\F` | the file is deleted, also when read-only. A missing file, a directory or a name with `*` or `?`: nothing, no message |
| `DIRNUL=C:\X` | the directory and everything in it is deleted. A file, or a `\` at the end: nothing |

Afterwards `WININIT.INI` is renamed to `WININIT.BAK`, whose older copy is
replaced, also after errors: nothing is tried a second time. Since the
rename comes last, a start cut short by a power failure begins again, and
what is done already falls under "missing".

A replaced file has only its short name afterwards, as on Windows 98:
programs that need the long one have to rename the file themselves.

## Our choices

- Windows 98 deletes `C:\D` before it finds out that the rename cannot
  work. A line with names on two drives, or with the same name twice,
  therefore loses the file. Here the first leaves both files and gives the
  message, the second does nothing.
- DOS cuts names down to 8.3: `NUL=C:\LongFileName.txt` deletes
  `C:\LONGFILE.TXT` on Windows 98. Here a file to delete or to rename must
  be given by its 8.3 name, and such a line does nothing.
- The messages name the files. Windows 98 waits for a key after them; here
  the start goes on by itself after 10 seconds.
- `DIRNUL=` of a root directory does nothing (not tried on Windows 98).
- Lines up to 511 characters (Windows 98: names up to 255).
- Other sections of the file, which Windows 98's own setup uses, are not
  carried out.

## WINSTART.BAT

InstallShield 5 deletes its temporary files through `WININIT.INI`, and the
folders they were in through `C:\WINDOWS\WINSTART.BAT`, which deletes itself
at the end. Windows 98 SE runs that file after `WININIT.INI` and
`AUTOEXEC.BAT` and before the desktop, with the directory and the
environment that `AUTOEXEC.BAT` left. The system disk's `AUTOEXEC.BAT`
(`scripts/autoexec.bat`) does the same, also when the desktop comes back from
[MS-DOS mode](../VCPI.md) (that case was not tried on Windows 98 SE).

Not copied: without that file SE runs a `WINSTART.BAT` in `C:\`, else one
along `PATH`.

## How entries get there

- `MoveFileEx` with `MOVEFILE_DELAY_UNTIL_REBOOT` fails with error 120, as
  on Windows 98. Programs then write the file.
- Many write it by hand, others with `WritePrivateProfileString`. That
  function has to leave the other `NUL=` lines alone (KERNEL32 used to drop
  them). As on Windows 98 it changes the first line with the key in the
  first section of that name, or takes that one line away; keeps the
  spelling of the key; puts a new line after the section's last one and a
  new section after the file's, with a blank line between, both before the
  blank lines at the end; and adds no line end to a file that had none.
  `WritePrivateProfileSection` likewise replaces only the first section.
  Not copied: Windows 98 breaks files whose lines end with LF only, and
  hangs on a key with blanks around it.
- `VerInstallFile` leaves the new file under a temporary name and returns
  `VIF_FILEINUSE`. The program writes the entry.
- The 16-bit [SETUPX](setupx.md) writes it itself: a `CopyFiles` file in
  use is copied to `SETxxxx.TMP` in the same directory and gets an entry, a
  `DelFiles` file in use gets `NUL=`.
- `DRVINST.EXE` writes no entries: it reports a file it cannot write.

## Tests

- `make test-wininit`, also in the `main` group: a disk with entries of each kind is
  started and the files are looked at from outside. The disk also has
  InstallShield's `WINSTART.BAT` and two files that it calls.
- LEGO Rock Raiders' setup (InstallShield 5.5, QEMU 11.2 rc3), "restart now":
  its nine `NUL=` lines were carried out. With "restart later" it cleans up
  by itself and writes no `WININIT.INI`.
- W16TEST 128: SETUPX with its destination in use.
- `cfgtest` (`make check-drivers`): `ini_set` against what Windows 98 SE wrote.
