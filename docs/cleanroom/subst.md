# SUBST drives

A drive letter that stands for a directory. Windows 98's `SUBST` command,
`DefineDosDevice` and INT 21h AX=71AAh all make the same drives. Code:
`kernel/subst.c` (the table and the vendor call), `kernel/lfn.c`
(`lfn_subst`, 71AAh), `kernel/kfs.c` and `kernel/ifsmgr.c` (paths, DOS's
drive table), `w32/kernel32/path.c`, `w32/user32/taskman.c`,
`tools/subst/subst.c` (`SUBST.COM`).

Sources: Ralf Brown's Interrupt List (INT 21h AX=71AAh, AH=52h and the
current directory structure, AX=4409h), the Win32 SDK (`DefineDosDevice`,
`QueryDosDevice`, `WM_DEVICECHANGE`), and what Windows 98 SE answers to
APIPROBE's group `subst` and its DOS side `APIPROBD.COM`
([how to run them](../testing/win32.md#less-common-exports)). Everything
below is measured on SE unless marked otherwise.

## What the drives are

- They belong to the system: one made by a Windows program is there for
  every DOS window, and the other way round.
- A drive has one definition. `DefineDosDevice` on a SUBST drive replaces
  it; removing it once leaves nothing.
- The directory must exist, on a drive that is not itself a SUBST drive.
  If it is deleted later, the drive stays and its files give error 3.
- Removing works with files open and with the current directory on the
  drive: an open file still reads, `GetCurrentDirectory` still gives the
  old directory, new calls fail with error 3.
- The drive's root is a root: `..` does not lead out of it, and it cannot
  be removed. There is no volume label in it.
- Volume serial number, file system and free space are those of the drive
  the directory is on. `MoveFile` and DOS's rename work between the two
  letters.

## Win32

| Call | Result |
|---|---|
| `DefineDosDevice` made, replaced or removed a drive | -1 |
| removing a drive that is none | 1 |
| no name, or no directory to make one of | 0, error 87 |
| a real drive (`A:`, `C:`), to define or to remove | 0, error 5 |
| any name but `X:`; a missing, relative or empty directory; a file; `C:`; a `\` at the end; a directory on a SUBST drive; a drive without a disk | 0, error 161 |

- Accepted: `/`, `..`, lower case, long names, 8.3 names, `C:\`, and a
  path from the root of the current drive. The drive shows the directory
  as it was given, in upper case, with the drive and without `..`.
- `DDD_REMOVE_DEFINITION` is the only flag that changes anything. The
  directory given with it is not looked at, even with
  `DDD_EXACT_MATCH_ON_REMOVE`.
- `QueryDosDevice` gives the directory (`C:\DIR`, or `C:\`), its length
  without the NUL.
- `GetDriveType` gives 3 for the drive and 1 for any directory in it. That
  holds for every drive: only a root has a type.
- Every top-level window gets `WM_DEVICECHANGE`, 8000h for a new drive and
  8004h for one gone, with a `DEV_BROADCAST_VOLUME` of 18 bytes and flags
  1. `DDD_NO_BROADCAST_SYSTEM` does not stop it. It also comes when a DOS
  program makes or removes the drive.

## DOS

INT 21h AX=71AAh, BL the drive (1 = A:), CF and AX as usual:

| BH | Does | Errors |
|---|---|---|
| 0 | make it, DS:DX the directory | 0Fh the letter is in use (also by a SUBST drive) or past Z:; 3 missing, relative, on a SUBST drive, or with a `\` at the end; 5 a file |
| 1 | remove it | 0Fh it is no SUBST drive |
| 2 | the directory to DS:DX; a root comes as `C:` | 0Fh |
| other | | 1 |

`C:` alone is the current directory of that drive here.

- DOS's drive table: the root's offset is 2 and the path is `Q:\` with the
  drive's own current directory. After removal the flags are 0 and the
  path stays.
- AX=4408h gives 1 (fixed), 4409h DX=8840h (bit 15: SUBST), 440Eh AL=0;
  AH=32h fails (no parameter block).
- AH=60h, and 7160h without CH=80h, put the directory in place of the
  drive (`C:\DIR\X.TXT`); with CH=80h the drive's letter stays.
  AH=60h gives error 3 for a path that climbs out of the root.

## Our choices

- DOS's drive table has flags C000h where SE has 4000h: the kernel serves
  its drives through DOS's redirector interface, so C: has C000h too.
- File calls put the directory in front of the path where the kernel takes
  a path apart (`subst_path`); a volume is looked up by the drive the
  directory is on (`subst_drive`).
- A directory on a drive DOS itself serves (a floppy drive of the BIOS)
  gets the table entry that DOS's own SUBST makes, and DOS does the rest.
  APIPROBE checks it in the main run, which has a disk in A:.
- `SUBST.COM` is ours. It lists the drives, makes one
  (`SUBST Q: C:\DIR`) or removes it (`SUBST Q: /D`) through 71AAh.
- The kernel notes the last 16 changes for `WM_DEVICECHANGE`. USER32 asks
  for them after `DefineDosDevice` and in the thread that waits for
  Ctrl+Alt+Del, which the shell starts.

Vendor API 480h, EBX the drive (0 = A:):

| ECX | Does |
|---|---|
| 0 | make it: ESI -> the directory (DOS code page); EAX a DOS error |
| 1 | remove it; EAX a DOS error |
| 2 | ask: ESI -> 328 bytes, the directory and at 260 the same in 8.3 names; EAX 2 if it is none |
| 3 | the oldest change nobody was told of -> EBX: bit n the drive, bit 31 it is gone; 0 when there is none |
