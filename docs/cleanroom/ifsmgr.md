# IFSMgr and VCACHE: specification

How the kernel provides the installable file system manager (IFSMgr,
device ID 40h) and the cache service (VCACHE, device ID 48Bh), so that
file system drivers (FSDs) written to the DDK's interface mount the
volumes IOS finds and serve their files to Win32, DOS and VxDs. Written
for `kernel/ifsmgr.c`, `kernel/vcache.c`, `kernel/ifs.h`, the parts of
`kernel/ios.c` and `kernel/kfs.c` that join them to the rest, and the
tests `tests/ifstest.c`, `tests/ifstest.asm`, `tests/ifsw32.c` and
`tests/ifsdos.asm`.

Sources, all public: the Windows 95/98 DDK's "Installable File System"
part of the Design and Implementation Guide (FSD types, the mount and
connect operations, canonicalized paths and their flags, meta-matching
semantics, the volume and handle function tables, every `FS_*` entry
point with its IOREQ fields, the IFSMgr service reference pages, the
event function, `IFSMgr_Ring0_FileIO`), the VCACHE reference pages,
the IOS pages on the VRP and the requestor service, and the DDK headers
`ifs.h`, `ifsmgr.inc`, `vcache.h`, `vrp.h` and `irs.h` (layouts, service
order and constant values only; they are not part of the repository).
No Microsoft code is read. "Our choice" marks behaviour the sources do
not prescribe.

## 1. Why

In Windows 98 every file call ends in IFSMgr, which hands it to the FSD
that mounted the volume: VFAT for FAT disks, CDFS and UDF for CD-ROMs,
network redirectors, third-party file systems. The kernel already has a
fast FAT file system of its own ([disk.md](disk.md)) and keeps it for
FAT volumes by default. IFSMgr adds the rest: CD-ROM drives under Windows 98's
own driver stack (IOS, [ios.md](ios.md)) and any other file system an
FSD knows. File system API hooks, which many VxDs install, get their
place too.

## 2. Structures

As in the DDK (`ifs.h`), checked by static assertions where drivers
depend on sizes:

- IOREQ, 74h bytes: `ir_length` +0, `ir_flags` +4 (byte), `ir_user` +5,
  `ir_sfn` +6 (word), `ir_pid` +8, `ir_ppath` +0Ch, `ir_aux1` +10h,
  `ir_data` +14h, `ir_options` +18h (word), `ir_error` +1Ah (word),
  `ir_rh` +1Ch, `ir_fh` +20h, `ir_pos` +24h, `ir_aux2` +28h, `ir_aux3`
  +2Ch, `ir_pev` +30h, 16 dwords for the FSD. The overlays the DDK
  defines (`ir_attr` on `ir_length`, `ir_size` and `ir_attr2` on
  `ir_pos`, `ir_vfunc`, `ir_hfunc`, `ir_volh`, `ir_ppath2` on `ir_aux1`,
  `ir_mntdrv`, `ir_dostime`, `ir_numfree`, `ir_uFName` on `ir_aux2`,
  `ir_upath` on `ir_aux3`, `ir_sectors` on `ir_options`) are used under
  those names in comments.
- The volume function table: version word 030Ah, revision byte 10h,
  count byte, then `VFN_DELETE` 0, `DIR`, `FILEATTRIB`, `FLUSH`,
  `GETDISKINFO`, `OPEN`, `RENAME`, `SEARCH`, `QUERY`, `DISCONNECT`,
  `UNCPIPEREQ`, `IOCTL16DRIVE`, `GETDISKPARMS`, `FINDOPEN`, `DASDIO` 14.
- The handle functions: read, write and a pointer to the miscellaneous
  table (version, revision, count, then `HM_SEEK` 0, `CLOSE`, `COMMIT`,
  `FILELOCKS`, `FILETIMES`, `PIPEREQUEST`, `HANDLEINFO`, `ENUMHANDLE` 7).
  IFSMgr owns the `hndlfunc` the FSD fills on an open or a search.
- The parsed path: a word with the total length (itself included, the
  terminating zero word not), a word with the offset of the last
  element, then path elements, each a length word (itself included) and
  Unicode characters. The root is a total length of 4.
- `_WIN32_FIND_DATA` in Unicode (592 bytes), `_BY_HANDLE_FILE_INFORMATION`,
  the event structure (`ev_handle`, `ev_flags`, `ev_func`, `ev_VMHand`;
  dwords in that order is our choice).

## 3. The VxD

- Device ID 40h, init order 10100000h (after IOS), version 4.10. The
  service table has the 124 entries of `ifsmgr.inc` in that order;
  `IFSMgr_Get_Version` returns 22h in EAX with the carry clear.
- Register-based services: `IFSMgr_Get_Version`, `IFSMgr_Get_DOSTime`
  (date in the high word of EAX, time in the low, EDX the milliseconds
  in the two-second step), `IFSMgr_Get_DOSTimeRounded` (EAX points to
  three dwords to fill: the time one two-second step ahead, the time,
  and the hundredths of a second in its step, 0 to 199; VFAT stores the
  first as the time of the last write and the others as the creation
  time, observed on Windows 98 SE),
  `IFSMgr_Ring0_FileIO`, `IFSMgr_Ring0GetDriveInfo` (EDX the drive, carry
  clear for ours), `IFSMgr_RunScheduledEvents`. All others are C calls.
- Services not in this list log their first call and fail (the VMM's
  rule for every built-in VxD), which is how a driver's needs show up.

## 4. Registration and mounting

- `IFSMgr_RegisterMount(func, version, type)`: a local FSD;
  `NORMAL_FSD` 0, `DEFAULT_FSD` 1 (asked last). Returns a provider id,
  -1 when the table (16) is full. `IFSMgr_RegisterFSDWithPriority` does
  the same with the given priority for `FSTYPE_LOCAL`. FSDs are asked
  from the highest priority down, a default FSD last; a plain
  `RegisterMount` gets priority 40h (our choice).
- `IFSMgr_RegisterNet`, `RegisterMailSlot` and `RegisterCFSD` are
  accepted and given an id; network and character devices are not
  served (our choice). `IFSMgr_DeregisterFSD` fails while a volume of the
  FSD is mounted.
- Drives: every drive letter IOS assigned (its VRP through the
  requestor's `IRS_GET_VRP`) that the kernel's own FAT layer does not
  serve. At the end of VxD initialisation, and again when an FSD
  registers later, each is offered to the FSDs with an IOREQ:
  `ir_flags` `IR_FSD_MOUNT`, `ir_volh` the VRP, `ir_mntdrv` the drive
  (0 = A:), `ir_fh` IFSMgr's handle for the volume, `ir_rh` the linear address of
  DOS's first drive parameter block. The FSD
  that takes it returns 0 with its volume handle in `ir_rh` and its
  volume function table in `ir_vfunc`; IFSMgr puts both into the VRP
  (`VRP_fsd_hvol`, `VRP_fsd_entry`). An error, or
  `ERROR_IFSVOL_EXISTS` (284), passes the drive on. "Not ready"
  (15h) on a removable drive ends the round: the tray is empty and the
  other FSDs are not asked (observed on Windows 98 SE).
- A mounted drive becomes a redirected drive in DOS's current directory
  structure, as the kernel's other drives are, so that DOS sends its
  calls through the redirector. A removable drive that no FSD mounted
  (an empty CD-ROM drive) gets its entry too and is mounted when a call
  needs it.
- A removable drive can have several volumes: the one of the disc in the
  drive and those of earlier discs that still have open files. Each has
  its VRP. A call with a path asks IOS whether the medium changed and
  mounts again when it did; the order of the calls to IOS and the FSD, as
  observed on Windows 98 SE, is in [Disc changes](isofs.md#disc-changes).
  A volume goes when its disc is out of the drive and its last handle is
  closed: `FS_DisconnectVolume` with `ir_flags` 0, `ir_rh` the FSD's
  volume handle, `ir_fh` as at the mount and `ir_aux2` the drive.
- `IFSMgr_CDROM_Attach(drive, &vrp, mount)` returns the volume's VRP,
  mounting first when allowed, and on an empty drive the drive's default
  VRP (as on SE). It counts as a handle of the volume until
  `IFSMgr_CDROM_Detach`. `NotifyVolumeArrival` lets the next call try a
  mount again, `NotifyVolumeRemoval` unmounts.

## 5. Requests

Every call builds an IOREQ in IFSMgr's memory:

- Paths come in the DOS code page as full paths ("X:\..."). They become
  a parsed path: separators are `\` or `/`, empty, "." and ".." elements
  are resolved, trailing dots and spaces go (one trailing dot stays in a
  wildcard element), characters below 20h and `" < > | :` are refused,
  wildcards outside the last element are refused. Elements are in upper
  case (ASCII, Latin-1, Latin Extended-A, Greek, Cyrillic: our choice of
  ranges, those of the code pages we carry); `ir_uFName` holds the last
  element as written and `ir_upath` the whole path in Unicode.
- Flags in the high bits of `ir_attr`: `FILE_FLAG_WILDCARDS`,
  `HAS_STAR`, `LONG_PATH` (an element is not 8.3), `IS_LFN` (the last
  one), `HAS_DOT`, and `KEEP_CASE` for long name calls (Win32, ring 0).
  On DOS's 8.3 calls a `*` fills the rest of its part with `?`, as an
  FCB does.
- `ir_pid` says whose call it is (our choice of numbers): the VM's number + 1
  for DOS programs and VxDs, 10000h + the address space for a Win32
  process, 20000h when a page of a view is read. `ir_sfn` is IFSMgr's handle
  number, `ir_user` 0.
- Calls go through the file system API hooks (section 7) with the
  function's `IFSFN_*` number, the drive (1 = A:), `IFSFH_RES_LOCAL` and
  the ANSI character set; the bottom of the chain calls the FSD. The
  result is `ir_error` when set, else the return value; DOS error codes
  throughout.
- Open: `ir_flags` the access and sharing bits (DOS open mode),
  `ir_options` the action (`ACTION_OPENEXISTING` 1, `REPLACEEXISTING` 2,
  `CREATENEW` 10h, `OPENALWAYS` 11h, `CREATEALWAYS` 12h), `ir_attr` the
  attributes with the path flags, `ir_hfunc` the handle table to fill.
  The FSD returns `ir_fh`, `ir_size`, `ir_attr`, `ir_dostime` and the
  action taken in `ir_options`.
- Read and write: `ir_data`, `ir_length`, `ir_pos`; the count done comes
  back in `ir_length`. A write of 0 bytes sets the end of the file.
  Seek (`HM_SEEK`) with `FILE_END` and 0 gives the size. Close
  (`HM_CLOSE`) is `CLOSE_FINAL` when the last reference goes, and
  `CLOSE_FOR_PROCESS` with its `ir_pid` when a Win32 process that locked
  ranges has no handle to the open any more and others have.
- After a Win32 `TRUNCATE_EXISTING` the FSD gets a write of 0 bytes at 0 too:
  the stock VFAT sets the archive bit then and not for the action alone,
  and on SE the bit is set.
- Lock (`HM_FILELOCKS`): `ir_flags` `LOCK_REGION` 0 or `UNLOCK_REGION` 1,
  `ir_pos` the first byte, `ir_locklen` how many, `ir_options`
  `LOCKF_DOS`. An FSD without the function refuses the lock, but a CD's
  files take it.
- Searches use `VFN_FINDOPEN` with `ir_attr` the search attributes (the
  must-match ones in bits 8 to 15) and `ir_data` a Unicode
  `_WIN32_FIND_DATA`; the handle's read is the next match and its
  `HM_CLOSE` ends it. DOS's FindFirst/FindNext search for "*" in the
  directory and match the 8.3 names and the DOS attribute rules in
  IFSMgr (our choice), keeping up to eight searches open, the oldest
  given up first (DOS never says that it is done with one).
- `GETDISKINFO` gives bytes per sector (`ir_length`), clusters
  (`ir_size`), sectors per cluster (`ir_sectors`) and free clusters
  (`ir_numfree`). `FILEATTRIB` with `GET_ATTRIBUTES`/`SET_ATTRIBUTES`,
  `DIR` with `CREATE_DIR`, `DELETE_DIR`, `CHECK_DIR`, `RENAME` with
  `ir_ppath2`, `DELETE`, `FLUSH` as documented.
- File information by handle: `HM_ENUMHANDLE` with `ENUMH_GETFILEINFO`,
  else the times from `HM_FILETIMES`: `ir_flags` 0 last write, 4 last
  access, 6 creation (get), 1, 5 and 7 the same (set); the time is in
  `ir_aux2`, the 10 ms units of the creation time in `ir_options`.

## 6. Who calls

- Win32: KERNEL32's vendor API (420h to 42Fh, [disk.md](disk.md)) serves
  a drive or handle of an FSD the same way it serves the kernel's own:
  the drive mask includes them, handles from 8000h up are IFSMgr's, and
  a search record marked "IFND" holds IFSMgr's search handle. The long
  name of a found file comes in the record (`lname`), so KERNEL32 does
  not read the directory itself; `FindClose` ends the FSD's search.
- DOS: the redirector calls (INT 2Fh AH=11h) for an FSD's drive are
  answered from IFSMgr: directories, attributes, rename, delete, open,
  create, extended open, read, write, close, commit, seek from the end,
  free space, FindFirst/FindNext. An SFT entry of ours is marked "IF" at
  offset 09h with the handle number at 07h; a search block is marked
  "IF" at 13h.
- VxDs: `IFSMgr_Ring0_FileIO` with `R0_OPENCREATFILE` (D500h/D501h),
  `R0_READFILE`/`WRITEFILE` (D600h-D603h), `R0_CLOSEFILE` (D700h),
  `R0_GETFILESIZE` (D800h), `R0_FINDFIRSTFILE`/`NEXT`/`CLOSE` (4E00h,
  4F00h, DC00h), `R0_FILEATTRIBUTES` (4300h/4301h), `R0_RENAMEFILE`
  (5600h), `R0_DELETEFILE` (4100h), `R0_GETDISKFREESPACE` (3600h),
  `R0_FILELOCKS` (5C00h/5C01h: EBX the handle, ECX the process, EDX the first
  byte, ESI how many). On the kernel's FAT drives all but the searches and
  the free space go to the kernel's file system (our choice: that is
  where those files are). Deleting takes the attributes in CX as
  INT 21h AX=7141h does: without its bit a hidden or system file is not
  found (error 2, as on SE). Errors set the carry with the code in EAX.
- Release. Each handle remembers the VM that opened it and whether DOS,
  KERNEL32 or a VxD holds it. When KERNEL32 ends (its DPMI client goes),
  its files and searches on FSD drives are closed whatever their
  references, with `CLOSE_FINAL`; a Win32 process that ends before it
  has its handles closed by KERNEL32 itself. A DOS program's files DOS
  closes at its end; its FindFirst searches end with it (our choice: DOS
  never says that it is done with one). When a DOS VM ends, everything it
  had open there goes: its SFT's files, its DOS and long name searches,
  what a DOS extender or KERNEL32 opened in it. Ring-0 handles stay until
  their VxD closes them.

## 7. Services for FSDs

- File system API hooks: `IFSMgr_InstallFileSystemApiHook(fn)` puts `fn`
  first in the chain and returns a pointer to a variable holding the
  hook it is to call on; a hook is called as `fn(fsdfn, fnID, drive,
  resType, codePage, pir)`. `IFSMgr_RemoveFileSystemApiHook` takes it
  out wherever it is in the chain. Up to 16 hooks (our choice).
- Memory: `IFSMgr_GetHeap` and `IFSMgr_RetHeap` on the kernel heap;
  `RegisterHeap`, `CheckHeap`, `FillHeapSpare` succeed and do nothing.
- Locks and share modes: 52h to 59h, [below](#locked-byte-ranges-and-share-modes).
- Blocking: `IFSMgr_Block(key)` waits until `IFSMgr_Wakeup(key)`, with
  interrupts on, polling IOS and, unless `BlockNoEvents`, running due
  events. What is due runs before the processor halts for the next
  interrupt. A wakeup that comes first is remembered (the last 16 keys,
  [until a request is sent](#11-a-drivers-calls-on-a-stack-of-their-own)). After 30 s
  the wait gives up with a log line (our choice). `IFSMgr_Yield` polls
  IOS.
- Events: `IFSMgr_SchedEvent(pev, ms)`, `QueueEvent(pev)` (no delay),
  `KillEvent(pev)`; due events run from the timer tick and from
  `RunScheduledEvents`, called as `ev_func(pev, pir)` with an IOREQ that
  the FSD gives back with `IFSMgr_FreeIOReq` (a pool of eight; the oldest
  is taken back when it runs out, our choice).
- `IFSMgr_CompleteAsync(pir)` wakes a wait on `pir`.
- Time: `DosToWin32Time` and `Win32ToDosTime` convert between the DOS
  stamp (time in the low word, date in the high) and 100 ns since 1601;
  the kernel keeps local time, and `GetTimeZoneBias` is 0.
- Strings: `UniToBCS`, `UniToBCSPath`, `BCSToUni`, `UniToUpper`,
  `UniCharToOEM`, `BcsToBcs`, `BcsToBcsUpper` with the character sets
  `BCS_WANSI` 0 (the ANSI code page), `BCS_OEM` 1 and `BCS_UNI` 2; the
  code pages come from `HKLM\System\CurrentControlSet\Control\Nls\CodePage`
  (OEMCP, ACP), 437 and 1252 when absent. `UniToBCS` returns the length
  in the low dword and the `MAP_FLAG_LOSS`/`MAP_FLAG_TRUNCATE` flags in
  the high one.
- `IFSMgr_MetaMatch(pattern, name, flags)`: `UFLG_DOS` compares two
  11-character FCB forms with `?` matching anything; `UFLG_NT` and
  `UFLG_NT_DOS` match `*` and `?` without regard to case, by
  [the rules for wildcards](lfn.md#wildcards).
- `IFSMgr_GetConversionTablePtrs` returns the address of a count (6) and
  six pointers: Unicode to ANSI and OEM, ANSI and OEM to Unicode, the
  upper-case deltas (words) and the upper-case index (a byte per
  character). An index byte is the **byte offset** of the character's
  delta. The first five deltas are 0. The offsets 0 to 8 reach only
  those, and tell what an unchanged character may do in a name: 0 the
  end, 1 `/` and `\`, 2 control characters and `":<>|`, 3 the space,
  4 `*`, 5 `?`, 6 the period, 7 `+,;=[]`, 8 any other. Read from the
  tables of Windows 98 SE. Without the kinds VFAT takes `Mixed.Txt` for a
  name without a long form: a search gives `MIXED.TXT`, and deleting the
  file leaves its long name entry on the disk.
- `IFSMgr_ParseOneElement` gives an element's path flags, -1 for a
  separator; `IFSMgr_FSDParsePath` parses `ir_data` into `ir_ppath`
  (allocated when it holds 0FFFFFBBBh) and returns the flags.

### Locked byte ranges and share modes

The services 52h to 59h (`kernel/kfsrange.c`) keep an FSD's lock lists; the
arguments are the DDK's. The FSD holds the head of a list for each file and
asks before each transfer. What the DDK leaves open was measured on Windows 98
SE with a VxD that calls the services on lists of its own; IFSTEST checks it.

- A range belongs to an open (`pOpenFileInstance`) and an owner; both must be
  equal for it to be one's own. A length of 0, or an end past 4 GiB, is
  refused (error 21h).
- **DOS locks** (`LOCKF_NW` clear) meet no other range, one's own neither.
- **NetWare locks** may overlap one's own NetWare locks, and read locks
  (`LOCKF_RD`) anybody's read locks. Locking just the same bytes again turns
  one's own lock into the new kind, if no other range is in the way.
- **Unlocking** takes exactly a locked range; a NetWare lock must be named by
  the kind it is now.
- `IFSMgr_CheckLocks`: a range keeps everybody but its owner out; a read lock
  lets the others read. A length of 0 never meets a range, so an FSD that cuts
  or extends a file asks for the bytes between the old and the new end.
- `IFSMgr_RemoveLocks`: owner 0 is every owner, open 0 every open.
- `IFSMgr_UnassignLockList` only marks the ranges: they still count and
  still keep others out. `IFSMgr_ReassignLockFileInst` gives the marked ranges of
  the old open to the new one and clears the mark; others stay as they are.
- `IFSMgr_CheckAccessConflict` asks the FSD for one open after another and
  stops at the first clash (error 20h). The rules are
  [those of the share modes](disk.md#5-dos-programs-the-redirector-kfsdosc). Two
  opens in compatibility mode never clash. Against another mode, such
  an open counts as one that denies writing, for reading, or for reading
  and writing if it has write access. With the "hard" flag it clashes with
  every other mode.

## 8. VCACHE

The block cache service FSDs use for their buffers (`vcache.h`), with
4096-byte buffers in kernel frames taken as needed, up to 64 blocks
(`W98RW_VCACHE=n` KiB sets the limit):

- `VCache_Get_Version`: EAX 100h, EBX the options, carry clear.
- `VCache_Register`: ESI the discard handler, ECX the minimum number of
  blocks (or -1 with EDX the minimum and EDI the maximum in percent);
  returns the FSD's id in AL. `VCache_Deregister` discards its blocks.
- `VCache_FindBlock`: AL the options (`VCFB_Create` 1, `Hold` 2,
  `MakeMRU` 4, `LowPri` 8, `MustCreate` 10h, `RemoveFromLRU` 20h,
  `Peek` 40h), AH the id, EBX and EDI the keys; returns ESI the block
  handle and EAX its buffer, carry set when the block was not there
  (made, with `Create`). A new block takes a free one or the least
  recently used one that is not held, after its owner's discard handler
  (ESI the handle, AL `VC_DISCARD`) has had it. A block whose dirty flag
  is set is not taken: VFAT's handler only forgets a block, so taking one
  loses what the program wrote.
- `FreeBlock` clears the key and the FSD's seven dwords and does not call the
  discard handler; `Enum` keeps EBX and ECX (observed on Windows 98 SE).
- `FreeBlock`, `MakeMRU`, `MakeLRU`, `MakeMedian`, `RemoveFromLRU`,
  `Hold`, `Unhold` (ZF when the last hold went), `TestHold`, `Enum`,
  `GetStats`, `SwapBuffers`, `GetSize`, `CheckAvail` as in the header.
- The block handle's layout is the documented one: keys at 08h and 0Ch,
  the buffer at 10h, the FSD's seven dwords at 14h, the dirty flag at 32h.
- The in-memory lookup caches (services 20 to 24, C calls) keep up to
  the given number of key and data pairs, replacing the oldest.

## 9. IOS's part

- `IOS_Requestor_Service` answers `IRS_GET_VRP` with a VRP per drive
  letter (demand flags, at most 17 scatter/gather entries, the request
  size and the IOR's offset 64h, the block size, the device's handle,
  the partition's start, the logical DCB), `IRS_GET_DRVINFO`,
  `IRS_MEDIA_CHECK_RESET` (an IOR without data), `IRS_GET_LOGICAL_DRVS`;
  `IRS_QUERY_VOLUME_LOCK`, `REAL_MODE_HANDOFF` and
  `SET_CUR_FLP_UNIT` succeed; `MOUNT_NOTIFY` goes to the drivers as
  `AEP_MOUNT_NOTIFY`. An IOR sent with the volume's VRP in
  `IOR_req_vol_handle` goes to the volume's logical DCB, so
  `IORF_LOGICAL_START_SECTOR` counts from the partition.
- A primary partition of the kernel's disks that is neither FAT nor
  extended gets a logical DCB of its own and a drive letter after the
  ones DOS and the kernel use, so an FSD can mount it.

- For a selected primary FAT partition, IOS uses the letter KFS
  recorded. The [built-in FAT FSD](fatfsd.md) handles it when no
  higher-priority driver takes it. Rename passes the destination's
  original case in `ir_uFName`.

### Stock VFAT on a second volume

G04, 2026-12-19, QEMU 11.1.93 (Pentium III, 64 MiB, Cirrus, two IDE
disks). Use disposable copies. The data disk is 64 MiB with one primary
type 06h partition at LBA 63, FAT16, four sectors per cluster. DOS must
identify it by a unique serial. Set `W98RW_FATFSD=D` before
`W98RW /T VFAT.VXD` with the reference driver in the root. The kernel
leaves D: to IOS, which supplies a logical DCB. VFAT registers at
priority 40h. The kernel's normal FAT path still serves C:.

Use the same Win32 probe and DOS commands on Windows 98 SE (QuickInstall
micro, 98lite) and the pmmx build. After `MD D:\G04`, DOS writes
`DOS line` and CRLF to `DOS.TXT`. Win32 reads the ten bytes, appends
`Win32 line` and CRLF, closes and reads all 22 bytes. It creates and
reopens `Long name from Win32.txt`, `Sub Dir\inner file.txt` and
`BIG.BIN` (1,000 + 40,000 + 29,000 bytes, byte i = 65 + i % 23).
Both runs passed. DOS reads both lines and `LONGNA~1.TXT`. After a DOS
disk reset (INT 21h AH=0Dh), a second win98rw boot reads them again and
reads `SUBDIR~1\INNERF~1.TXT`.

The later [FAT12, FAT16 and FAT32 comparison](fatfsd.md#fat12-and-fat32)
found and closed these differences: large files lost data in the block
cache, dates were wrong, `Mixed.Txt` was listed in upper case, deleted
files left long name entries, and the last changes were not written when
the machine went off, slept or handed itself to a DOS game. A VFAT boot
disk is not covered.

A disk changed (G04b, 2026-12-23). Breakpoints on the entries of VFAT's
functions on SE, at a USB drive, show the requests IFSMgr makes:

- `IR_FSD_VERIFY` (2) through the FSD's entry when VOLTRACK checks the
  disk, with the volume handle in `ir_aux2`.
- `IR_FSD_MOUNT` (0) for the new disk: the VRP in `ir_aux1`, the drive in
  `ir_aux2`, IFSMgr's handle in `ir_fh`, FFFFFBBBh in `ir_ppath` and
  `ir_aux3`, and 1FD6h in `ir_rh`. That is the address of DOS's first
  drive parameter block. VFAT keeps it. With 0 there its next
  `FS_DisconnectVolume` never returned here.
- `FS_DisconnectVolume` for the old volume after that mount, when nothing
  of it is open and nothing is left to be written: `ir_flags` 0,
  `ir_rh` the old volume, `ir_fh` and `ir_aux2` as in the mount.

VFAT's message about lost data comes from
[`_LocalizeStackSprintf`](vxd-services.md) and goes to
`SHELL_SYSMODAL_Message`.

Free space: `VFN_GETDISKINFO` with `ir_options` 1, `ir_length` 2Ch and
`ir_data` at the structure of INT 21h AX=7303h gives FAT32's real
clusters. The plain call joins them until the number fits in 16 bits.
VFAT answers 52h to a new directory both on a full disk and in a full
root directory. IFSMgr passes 70h on when no cluster is free, 5
otherwise. A data write that ends in 27h or 70h is a count of 0 for
programs and stays an error for ring 0.

A ring-0 probe on SE distinguished the name services. For `G04` (six
input bytes), 49h writes eleven space-padded WCHARs and returns 22.
78h writes eleven **OEM bytes**, no terminator, and returns 35h. A name
containing a space gives zero and a null first byte. Writing WCHARs for
78h made a directory visible to DIR but unusable in a path (error 3).
48h returns the dotted name's length in bytes. 6Eh returns one for a
lossless conversion. 45h creates a Unicode basis (flags 1 for shortening,
2 for substitution, 4 for case change), 46h and 47h handle numeric tails.
51h supplies both pairs of code page tables and the uppercase tables
([section 7](#7-services-for-fsds)).

PAGESWAP (07h) and PERF (48h) answer version 0400h as on SE. The
optional PERF service 1 request is declined. No counters are installed.
VMM 5Ch takes a VM handle and flags, returning allocated pages in EAX
and nonresident pages in EDX (see [MSJ, February 1993, GetVMPgCount](https://jacobfilipp.com/MSJ/1993-vol8/callvxd.pdf#page=12)).
The kernel counts conventional memory and DPMI blocks, excluding device
maps. Only the desktop client's pages are checked for absence.
VxD preemption boundaries do no work in the cooperative kernel.

## 10. Tests

The `fatfsd` QEMU test checks DOS drive selection and IOS partition
routing, then [long names and remount](fatfsd.md#repeat-the-fat16-test)
without a Windows driver (Pentium MMX in main, 486 and Pentium III
in system). IFSTEST checks name conversion, FCB bounds, VM pages and
device versions. IOSTEST checks a BlockDev list and callback registers.

`build/ifs.img` with `build/ifs-disk.img` on the second IDE position
(`scripts/test-qemu.sh`, group "system"): `IFSTEST.VXD`, an FSD of our
own, registers with IFSMgr and mounts the type 7Fh partition, reading its
sectors with `IOS_SendCommand` on the VRP; at `Sys_VM_Init` it checks the
ring-0 file calls on its drive and on C:, the lock services and VCACHE. Its files
have share modes and locked ranges, kept with those services. `IFSDOS.COM` reads
its files, lists its root and changes into a directory through DOS;
`IFSW32.EXE` through KERNEL32 (long names, aliases, patterns, a write in
place, seeks, duplicated handles, attributes, free space, share modes, locked
ranges, a view with a locked page).
`W98RW_IFSLOG=1` logs FSD results. Use 2 for the arguments before each call too.

The FSD also creates, grows, cuts, deletes and renames files and makes
and removes directories, and writes its directory back at once, so the
three callers hand files to each other: ring 0 writes `R0.TXT`, which
IFSDOS reads and deletes; IFSDOS writes `DOS.TXT`, which IFSW32 reads
and deletes. Each checks the errors (no file, no path, the name taken,
read-only, open while being deleted, a full file) and the release: the
FSD's `IFSSTAT.TXT`, which is not in its directory, reads `F=nn S=nn`,
its open files and searches. It must read `F=00 S=00` at the start,
after a DOS program (`IFSDOS /C`) and a forked DOS VM end with files and
searches open, after a Win32 child process does, and, in `IFSDOS /Z`,
after IFSW32's own process ends with a file and a search open.

## 11. A driver's calls on a stack of their own

VFAT.VXD waits inside its calls: it sends requests to IOS and blocks with
`IFSMgr_Block` until they are done. On Windows 98 SE every thread has a ring-0
stack, so others run meanwhile. Our kernel has one stack. A read, write
or commit that a driver of someone else serves, and a call that reads directories, therefore runs on a second one
([fsdcall.c](../../kernel/fsdcall.c)) when its caller may wait: KERNEL32 called by
the program itself, or a DOS program's INT 2Fh AH=11h
([who may](disk.md#10-waiting-for-the-disk-without-stopping-the-others)). The FSDs in
the kernel do not use it. `W98RW_DISKWAIT=OFF` turns it off.

- **Where a call is parked.** In `IFSMgr_Block`, a synchronous IOS request,
  `_BlockOnID` and `Wait_Semaphore`, and every 10 ms (our choice) between two of
  the driver's requests to a disk that has no interrupt of its own (USB). Not inside
  an event or a time-out that began on this stack.
- **One call at a time.** The driver never sees a second call before the first has
  returned, as before. Callers wait for their turn, the highest priority first and
  equal ones in the order they came. A caller that was in front and does not come
  for 200 ms (it is suspended) loses its place.
- **A caller that may not wait** (a system DLL's own call, an event, the end of a
  program, a restart) has the parked call go on to its end first, everybody waiting.
- **Calls with directories** (`struct fsd_job`): open and create, attributes by name, delete, make, remove and
  change directory, rename, search, free space, label. All that such a call is given is copied when it begins,
  with the program and VM it is for, and its results reach the caller's registers and memory when the caller is back. A new disk in the drive is
  mounted before that, with everybody waiting. If the caller ended meanwhile, a file or search that the call opened is closed.
- **Turns.** A caller that lets the others in between two requests, or after 10 ms of short calls (our choice), waits
  for nothing. No wakeup puts it in front of them (`KIO_TURN`), else their turn would end at the next tick.
- **Memory.** The data go through a copy of at most 64 KiB, since another program's
  memory may be mapped when the call goes on. The stack has 8 KiB. It is
  allocated for the first call, freed after half a second without one, and checked
  after every step. The log tells the deepest use; VFAT took 1.4 to 2.6 KiB. Without
  memory for either the call is made the old way.
- **Ends.** When a thread or program ends during its call, the timer takes the call to its
  end and the result is dropped. A file is closed after that. A DOS VM
  [only ends](../../kernel/vm.c) outside DOS, so never during a call. FSDs are not
  unloaded.
- **Requests** that the driver sends without waiting (VFAT writes behind) are carried
  out when it waits or returns, and from the timer. While one is under way the others run.
- **Wakeups.** VFAT looks whether a request is done before it blocks, so the wakeup of a
  request that ended at once is left over. It must not end the wait for a later
  request with the same packet: IOS forgets the remembered wakeups when it sends one that will wait.
- **Commit.** To VFAT a request to one of the kernel's IDE disks is done when the block cache
  has the data. A commit goes on until the disk has them. Before, FlushFileBuffers
  returned at once and the data were lost when the machine stopped.
- **Disk reset** (INT 21h AH=0Dh). The drivers' volumes are written out first and the kernel's block cache after them,
  since on an IDE disk what a driver writes goes to that cache.
- **Removable disks.** A new, closed, deleted or renamed file is written out by a volume
  flush before the call returns. The others run during that flush too. The call
  is not made twice: its registers are kept with the flush. KERNEL32's calls that may not wait leave the
  flush to the next tick, and the API waits for it at its end (42Dh with EBX = 0, EDX = 1).

What still holds everybody: the last close of a file, setting its times, locks, the long name calls of DOS
programs (INT 21h AH=71h) and mounting. On a USB disk one request, about 20 ms on the slow disk of the
[measurement](../BENCH.md#directories-and-dos-programs-behind-vfatvxd).
