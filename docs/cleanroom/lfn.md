# Long file names for DOS programs: INT 21h AX=71xxh

Windows 95 and 98 give DOS programs (in a DOS window, or run from the
desktop, and their DPMI extenders) a set of INT 21h functions with
AH=71h that take and return long file names. Programs ask for them by
calling one and seeing whether it fails with AX=7100h. The kernel serves
them on the drives it serves itself: the FAT volumes of its disks
([disk.md](disk.md)) and the drives of file system drivers, among them
CD-ROM discs with Joliet names ([ifsmgr.md](ifsmgr.md),
[isofs.md](isofs.md)). Code: `kernel/lfn.c`. 16-bit Windows code has its own
layer on Win32's files ([win16-thunks.md](win16-thunks.md#41-long-file-names)).

Sources, all public: Ralf Brown's Interrupt List (INT 21h AX=7139h to
71AAh and their tables), the Windows 95 SDK documentation "Using Long
Filenames" / "Long Filename Functions" (MSDN, reproduced on techshelps),
Microsoft's FAT specification ("FAT Long Directory Entries", "Basis-Name
Generation"), the Joliet specification. Points marked "our choice" are
not specified there.

## The calling convention

- AH=71h, AL the function. Strings are ASCIZ in the OEM (DOS) code page.
  Success: CF clear. Failure: CF set, AX a DOS error code; AX=7100h means
  "this function is not supported" (a program then uses the 8.3
  functions). A program sets CF before the call, so that an old DOS that
  returns without touching the flags also reads as a failure.
- Paths may be relative, start with a drive, use `\` or `/`, hold `.` and
  `..` components, and name every component by its long name or its 8.3
  alias. A component is at most 255 characters, a path at most 260
  (with the drive and the NUL).
- Matching names never depends on case. A name keeps the case it was
  created with.
- Trailing spaces and periods of a new name go (as in Win32).

## Which calls the kernel takes (our choice)

- A call whose drive (from the path, or the current drive, or BL/DL for
  the drive calls) is one the kernel serves, a search handle the kernel
  gave out, or a DOS file handle whose SFT entry is the kernel's. Every
  other call goes on to DOS unchanged, which answers AX=7100h: a floppy
  drive DOS and the BIOS serve has no long names, as on Windows 98 with
  real-mode drivers.
- Calls that need DOS's own state (a file handle, the current
  directory) are turned into DOS's 8.3 call with the path in 8.3 names:
  open (716Ch, 71A9h) becomes AH=6Ch, change directory (713Bh) AH=3Bh.
  The rest is done in the kernel without DOS.
- From V86 code the kernel sees the INT 21h instruction. From DPMI
  programs it sees INT 31h AX=0300h (simulate a real-mode interrupt) for
  vector 21h, which is how extenders (DJGPP) reach DOS with a transfer
  buffer.

## The functions

- **710Dh reset drive**: the kernel writes out its cache; CF clear.
- **7139h make directory** DS:DX. The new name is a long name unless it
  is a valid 8.3 name (below); errors 3 (a directory on the way is
  missing), 5 (the name is taken, the disk is full).
- **713Ah remove directory** DS:DX: it must be empty (5 if not).
- **713Bh change directory** DS:DX. DOS's current directory stays in 8.3
  names (the CDS), as in Windows 98.
- **7141h delete** DS:DX, SI=0: no wildcards, one file; SI=1: wildcards,
  matched against both names (below); CL the attributes a file may have
  (hidden, system), CH those it must have. Read-only and open files are
  not deleted (5); nothing matched gives 2.
- **7143h attributes and times** DS:DX, BL:
  0 get attributes (CX); 1 set attributes CX (read-only, hidden, system,
  archive); 2 compressed size: DX:AX = the size; 3 set last write DI
  date, CX time; 4 get last write: CX time, DI date; 5 set last access DI
  date; 6 get last access: DI date; 7 set creation DI date, CX time, SI
  the 10 ms units (0-199); 8 get creation: CX time, DI date, SI 10 ms.
  Other BL: error 1.
- **7147h current directory** DL drive (0 the current one), DS:SI a
  buffer: the long form of the current directory, without the drive and
  the leading backslash ("" in the root).
- **714Eh find first** DS:DX the pattern, CL the attributes the entries
  may have, CH those they must have, SI the time format (0 FILETIME, 1
  DOS date and time), ES:DI the find data record. AX gets a search
  handle; CX the conversion flags (bit 0: the long name had characters
  the code page lacks, shown as `_`; bit 1 the same for the 8.3 name).
  Errors: 3 (the directory is not there), 2 (no entry matched),
  4 (no search handle free).
- **714Fh find next** BX the handle, SI, ES:DI as above; 12h at the end.
- **71A1h find close** BX the handle. Handles are not DOS file handles;
  a program must close them; the kernel frees those a program left open
  when it ends (our choice: also the oldest one when all 32 are taken).
- **7156h rename / move** DS:DX the old name, ES:DI the new one, on the
  same drive (11h otherwise); the new name may be long; 5 if it is taken.
- **7160h canonical path** DS:SI the path, ES:DI a 261-byte buffer, CL:
  0 the full path as written (upper case only for the drive; `.` and `..`
  resolved), 1 the full path in 8.3 names, 2 the full path in long
  names. A [SUBST drive](subst.md) is replaced by its directory unless
  CH=80h. 3 if a directory
  of the path is missing, 2 if the last part is missing (CL 1 and 2).
- **716Ch extended open/create** BX the access and sharing mode (as
  AH=6Ch; bit 4 of the high byte, 1000h, "extended size" is ignored),
  CX the attributes of a new file, DX the action (low nibble: 0 fail if
  it exists, 1 open it, 2 truncate it; high nibble: 0 fail if it is not
  there, 1 create it), DS:SI the name, DI the number for a new alias
  (ignored, our choice). AX the DOS file handle, CX what was done: 1
  opened, 2 created, 3 replaced (truncated). A file created with a long
  name gets an alias by the basis-name rule; the file is made in the
  kernel first and DOS then opens its alias.
- **71A0h volume information** DS:DX the root ("C:\"), ES:DI a buffer of
  CX bytes for the file system's name. BX flags: bit 1 names keep their
  case, bit 2 Unicode names on the disk, bit 14 (4000h) the LFN
  functions work here; CX the longest name (255), DX the longest path
  (260). The name is "FAT" for FAT12 and FAT16, "FAT32", "CDFS" for a
  CD-ROM disc.
- **71A6h file information by handle** BX a DOS file handle, DS:DX a
  52-byte record: +00h attributes, +04h creation time, +0Ch last access
  time, +14h last write time (FILETIMEs, 0 when the file system has
  none), +1Ch the volume serial number, +20h the size's high dword, +24h
  its low dword, +28h the number of links (1), +2Ch and +30h a file
  identifier (high, low) that is unique on the volume while the file is
  open.
- **71A7h time conversion** BL=0: DS:SI a FILETIME -> CX DOS time, DX
  DOS date, BH the 10 ms units; BL=1: CX time, DX date, BH 10 ms -> ES:DI
  a FILETIME. No drive is involved: the kernel answers it always.
- **71A8h make an 8.3 name** DS:SI a long name, ES:DI the result, DH=0
  the 11-byte FCB form, DH=1 the "NAME.EXT" form (ASCIZ); DL the code
  pages (ignored, OEM, our choice). The basis-name rule without a tail.
  Always answered.
- **71A9h server open**: as 716Ch (no global handles here, our choice).
- **71AAh SUBST**: [subst.md](subst.md#dos).
- Anything else: not taken; DOS answers 7100h.

## The find data record (714Eh, 714Fh)

318 bytes: +00h attributes (dword), +04h creation time, +0Ch last access
time, +14h last write time (8 bytes each), +1Ch size high dword, +20h
size low dword, +24h 8 reserved bytes, +2Ch the name, 260 bytes ASCIZ,
+130h the 8.3 alias, 14 bytes ASCIZ.

- With SI=0 a time is a FILETIME: 100 ns units since 1 January 1601,
  computed from the DOS date and time on the disk as they are (FAT keeps
  local time and so does the result). With SI=1 the low dword of each
  time holds the DOS time in its low word and the DOS date in its high
  word; the high dword is 0.
- The name is the long name; when the entry has no long name it is the
  8.3 name, and the alias is then empty.
- "." and ".." are returned in a subdirectory, as DOS returns them.

## Wildcards

Win32 searches (`FindFirstFile`), INT 21h AX=714Eh and 7141h and
`IFSMgr_MetaMatch` share these rules ([mask.h](../../common/mask.h)). They
come from what Windows 98 SE finds with 183 masks among 21 files
([group `masks`](../testing/win32.md#less-common-exports) of APIPROBE);
DIR and DEL in a DOS window of SE agree for `*.`, `noext?` and
`long?name.txt`.

- `*` matches any run of characters, also none, and `?` exactly one, a
  period and a space included: `Long?name.txt` finds `Long name.txt` and
  `Long_name.txt`, `page?.html` does not find `page.html`.
- `*.*` matches every name.
- A name without a period also matches as if one followed it: `noext.*`
  and `noext?` find `NOEXT`, `noext.?` and `noext??` do not.
- A mask whose only period is its last character matches only names
  without one, and "." and "..": `*.`, `long*.`. With another period in
  the mask it is an ordinary character: `*.txt.` finds nothing.
- Spaces at the end of a mask do not count, nor do all but one of the
  periods there.
- A mask is matched against the long name and against the 8.3 alias;
  an entry matches if either does. So `*1` finds `LONGFI~1`, and `*.htm`
  finds `page.html` by its alias `PAGE~1.HTM`, but `page.htm*` finds it by
  the long name.
- The old search of DOS (AH=4Eh) sees 8.3 names only.
- The attribute rule: an entry is returned if its hidden, system and
  directory bits are all in CL, and all bits of CH are set in it. CL=CH=08h
  returns the volume label.

## Making the 8.3 alias (basis name, then a tail)

From the long name: upper case; spaces and periods other than the last
one dropped; `+ , ; = [ ]` become `_`; up to 8 characters before the
last period, 3 after it. When the new name is itself a valid 8.3 name
(in any case; our choice, as KERNEL32 does it) it is stored as that 8.3
name in upper case and no long name entry is written. Otherwise the alias gets the first free tail
`~1`, `~2`, ... (the base is cut to make room), as for Win32
([disk.md](disk.md)).

## Paths

- Relative paths are taken from the drive's current directory in DOS's
  current directory structure; the result is put together as
  `X:\...`, then `.` and `..` resolved (`..` in the root stays there).
- Each component is looked up in its directory by its long name and by
  its 8.3 name. On FAT the long name is read from the long name entries
  in front of the 8.3 entry (checksum and order checked; a broken run is
  ignored and the entry has no long name). On an FSD's drive the FSD
  looks it up (IFSMgr with long-name semantics) and gives both names.

## The times of an open file

INT 21h AH=57h, BX a DOS file handle, goes the same way as AH=71h, so that
DOS programs have all three times (DOS itself knows the last write only):

| AL | |
|---|---|
| 0, 1 | get, set the last write: CX time, DX date |
| 4, 5 | get, set the last use: DX date; get gives CX=0, set ignores CX |
| 6, 7 | get, set the creation: CX time, DX date, SI 10 ms units (0-199) |

16-bit Windows code gets the same from `w16/dos16.c`, which asks the kernel
through KERNEL32 (vendor call 427h, [disk.md](disk.md)). TIMEPRBD and TIMEPRBW
(`tools/timeprob/`, one source for DOS and Win16) make 127 lines each;
`timeref.h` has what Windows 98 SE answered on 2026-12-25 (QEMU; FAT32, and
the same from DOS on a FAT12 diskette). What SE does:

- **Who may.** A handle that only reads sets all three, also of a
  read-only file; Win32's `SetFileTime` wants write access. What one handle
  sets the others see at once.
- **Values.** The last write is taken as it comes, impossible or 0. For the
  other two month, day (1-31 in every month), hour, minute, second and SI
  are checked: error 0Dh, and nothing changes. A creation with CX and DX 0,
  whatever SI has, and a last use with DX 0 take the time away.
- **Last use and last write** follow the
  [rules of Win32](../testing/win32.md#the-times-of-a-file): a close makes the
  last use today unless it was set through that handle or a duplicate (AH=45h)
  of it, and a write shows in the last write after a commit or the close.
- **Other handles.** One that is not open is error 6. AL=6 and 7 give
  error 1 instead for every number below 200h, and for devices. A device
  says now for AL=0 and 4 until AL=1 gives it a time (AX is 0 then); AL=5
  does nothing to it.
- **On a CD** AL=1 succeeds and changes nothing, AL=5 and 7 give error 1.
  The last use is 0.
- Every other AL is error 1.

Where win98rw answers otherwise: a file that is created again shows the new
last write in the directory when it is closed, on SE at once; handles 0 and
1 of a DOS program are one device here (they were two when the desktop of SE
had started the program). On diskettes, which DOS serves, AL=4 to 7 give
error 1.

## Not done (our choice)

- Long names on drives DOS serves (the floppy drives): AX=7100h. Creation and
  last use of their files (AX=5704h to 5707h): error 1.
- 7142h, 71A2h-71A5h.

## Debugging

`SET W98RW_LFNLOG=1` before `W98RW` logs every call the kernel takes,
with its result.

## Win32: a separator at the end of a path

What Windows 98 SE's KERNEL32 does with `dir\` (compared with win98rw
call by call; `w32/kernel32/lfn.c` `name_tail`, `path.c`, `file.c`;
W32TEST 100). StarCraft makes its directory of characters with such a
path.

- `CreateDirectory`, `RemoveDirectory`, `MoveFile` (both names) and
  `GetFileAttributes` drop one `\` or `/` behind the last name. The
  directory's name is the name without it, long or 8.3. With two of them
  the call fails.
- `CreateFile` fails with `ERROR_PATH_NOT_FOUND`, whether the name in
  front is a file, a directory or nothing. `FindFirstFile` finds nothing.
- `MoveFile("C:\Long Dir\", "C:\Long Dir\")` succeeds and changes nothing:
  the directory keeps its long name (W32TEST 148). The 1.0c patch of Age of
  Empires does this to the game's folder.
- `MoveFile` of a file with a separator behind its name fails with
  `ERROR_INVALID_NAME` (123). A missing file moved into a missing directory
  gives `ERROR_FILE_NOT_FOUND` (2), an existing one `ERROR_PATH_NOT_FOUND` (3).
- `RemoveDirectory` of a missing directory with a separator behind it
  gives `ERROR_PATH_NOT_FOUND` (3).
- An empty path gives `ERROR_BAD_PATHNAME`.
- `cAlternateFileName` is empty when the 8.3 name is the name itself.
