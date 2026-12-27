# CD-ROM drives: ATAPI, ISO 9660 and MSCDEX

The kernel's ISO 9660 file system driver (`kernel/isofs.c`) mounts
CD-ROM volumes through IFSMgr and IOS (`kernel/ios.c`). The kernel's
ATAPI driver (`kernel/ata.c`) or the Windows 98 CD-ROM drivers can
serve the reads. DOS programs use MSCDEX's INT 2Fh calls
(`kernel/mscdex.c`). Windows 98's [CDFS.VXD](#windows-98s-cdfsvxd) is a
separate file system that can serve the same drives.

Sources, all public: ECMA-119 (ISO 9660), the Joliet specification
(Microsoft, 1995), the ATA/ATAPI-4 standard and SFF-8020i (the PACKET
command), SCSI MMC (READ(10), READ CAPACITY, TEST UNIT READY, REQUEST
SENSE), the MSCDEX 2.x function list (INT 2Fh AX=15xxh), the Windows 95
DDK (IFS and IOS chapters, `ior.h`). Points marked "our choice" are not
specified there.

## ATAPI (ata.c)

- An ATAPI device aborts IDENTIFY DEVICE and leaves 14h/EBh in the
  cylinder registers; IDENTIFY PACKET DEVICE (A1h) then gives 256 words:
  word 0 bits 15-14 = 2 (ATAPI), bits 12-8 = 5 (a CD-ROM device), the
  model in words 27-46.
- Our choice: the kernel takes the CD-ROM drives of every channel, with a
  disk [on the same one](disk.md#a-cd-rom-drive-on-the-disks-channel) or not.
  It does not take a channel that Windows 98's `ESDI_506.PDR` was loaded for (IOS,
  when that file is in `SYSTEM\IOSUBSYS`), which happens only on channels
  without a disk of the kernel's.
- A command: select the device, features 0 (PIO), the byte count limit
  in the cylinder registers, PACKET (A0h), wait for DRQ, write the 12
  command bytes as 6 words; then, while the drive sets DRQ, read the
  number of bytes it puts in the cylinder registers; BSY and DRQ clear
  end it, ERR means the sense data say why. The drive raises its
  interrupt for each data piece and at the end; the kernel waits for it
  as for the disks ([disk.md](disk.md), "Interrupts"), and polls where
  the interrupt cannot come.
- REQUEST SENSE (03h, 18 bytes): the sense key (byte 2, low nibble), ASC
  (12) and ASCQ (13). Key 2 is "not ready" (no disc: ASC 3Ah), key 6
  "unit attention" (a new disc): the request answers "uncertain media"
  once, so that the file system looks at the disc again; the commands
  that find out whether the drive is ready are repeated until the
  attention is gone.
- READ(10) (28h) with a big-endian block address and count, 2048-byte
  blocks, at most 31 blocks per command (our choice: within the byte
  count limit F800h). READ CAPACITY (25h): the last block address + 1.

## The CD-ROM DCB (ios.c)

- Each CD-ROM drive the kernel took gets a physical DCB of type 5
  (CD-ROM), removable, 2048-byte blocks, the kernel's calldown at its
  bottom, and a drive letter of its own (IOS's next free letter):
  a disc has no partitions, so the physical DCB is the drive's.
- Reads go to ATAPI; a write answers `IORS_WRITE_PROTECT`; a medium
  that is not there `IORS_NOT_READY`. A disc that changed answers
  `IORS_UNCERTAIN_MEDIA` once ([Disc changes](#disc-changes)).
- If the drivers leave a CD-ROM's block size unset or smaller than 2048,
  IOS assumes 2048-byte data blocks. When creating the volume parameters
  it also sets the DCB's apparent block size and shift to 2048 and 11
  for such drives. This keeps multi-block transfers consistent with the
  file system's byte count.

## ISO 9660 and Joliet (isofs.c)

- Volume descriptors from block 16: byte 0 the type (1 primary, 2
  supplementary, 255 the end), bytes 1-5 "CD001". In the primary one:
  the volume label (40, 32 characters), the volume size (80, both-endian
  dword, little-endian half used), the logical block size (128; only
  2048 is mounted), the root directory record (156, 34 bytes).
- Joliet: a supplementary descriptor whose escape sequence (88) is
  "%/@", "%/C" or "%/E". Its names are UCS-2, big-endian; its root
  directory record is used in place of the primary one.
- A directory record: length (0), extent (2), data length (10),
  recording time (18: years since 1900, month, day, hour, minute,
  second, GMT offset), flags (25: bit 0 hidden, bit 1 directory, bit 7
  "not the last extent"), name length (32), name (33). Records do not
  cross a block; a zero length ends a block's records. Names 00h and 01h
  are "." and "..". ";1" and a lone trailing dot are dropped from names.
- Our choices: the time is taken as local time (the GMT offset is not
  applied); a file of several extents is shown by its last record only;
  attributes are read only, plus directory and hidden from the flags;
  a directory shows size 0.
- 8.3 aliases (our choice): a name that is not already an upper-case
  8.3 name gets "BASIS~n.EXT", where BASIS is up to 6 characters of the
  name before its last dot (characters outside the 8.3 set become "_",
  blanks and dots are dropped), EXT up to 3 characters after it, and n
  counts this name and the earlier ones in the directory with the same
  basis and extension (records in disc order). Lookups match the name
  (case-insensitive) or the alias.
- The FSD interface as in [ifsmgr.md](ifsmgr.md): mount (block 16 must
  be a descriptor), open (read only: a write access mode, a create or a
  replace answers access denied), find first/next with IFSMgr's
  MetaMatch and the FAT attribute rules, the label entry (attribute 08h)
  in the root, file attributes, CHECK_DIR, disk information (2048-byte
  sectors, the volume size, no free space). Our choice: the kernel's
  FSD registers with priority 20h, below the FSDs that VxDs register,
  and accepts a CD-ROM with 2048-byte blocks from either IOS driver
  stack. The volume descriptors must pass the same checks on both.
- What `GetVolumeInformation` gives is SE's: file system "CDFS", names up
  to 110 characters and flags 4004h (Unicode, volume label 4000h) for a
  Joliet disc, 221 and 4000h for any other. The label's search attribute
  is 09h. A disc without Joliet names keeps its label's case.
- Volume serial number, found by comparing discs whose bytes we chose:
  the 512 dwords of the volume descriptor in use (the Joliet one, else
  the primary one) added byte by byte, each of the four byte columns
  separately without carry into the next, the first column being the
  lowest byte. An audio disc's is under [Audio discs](#audio-discs).

## Disc changes

Observed on Windows 98 SE with breakpoints on the entries of the services
IOS, IFSMgr and SHELL document (QEMU's gdb stub: who calls, with which
arguments, what comes back) and with `CDSWAP`. No code was disassembled.

- Some seconds after the last access, a call with a path on a removable
  drive starts with `IRS_MEDIA_CHECK_RESET`. Success with the VRP's flag
  "uncertain" alone (42h) clears the flag, and the volume stays as it is:
  no mount, so nothing is read and audio goes on playing. With the
  "media changed" bit too (43h) the volume is looked at again:
  `IRS_GET_VRP`, then the FSD's `FS_MountVolume` for a new VRP.
- A disc not seen before: the FSD mounts it. The old volume's resources
  are disconnected (`DISCONNECT`) when nothing is open on it, then
  `IRS_REPLACE_VRP` takes the old VRP off the drive and puts the new one
  on it, `IRS_MOUNT_NOTIFY` follows.
- A disc that is known because files are still open on it: the FSD
  answers `ERROR_IFSVOL_EXISTS` (284), and `IRS_REPLACE_VRP` puts that
  volume's VRP back. Its open files work again.
- An empty drive gets a default VRP (`IRS_REPLACE_VRP` with flags 2).
  `IFSMgr_CDROM_Attach` returns it, which is how CDFS still answers the
  device requests of 1510h with no disc in the drive.
- A read from a file whose disc is not in the drive: `FS_MountVolume`
  with `IR_FSD_VERIFY` says "another volume", then SE asks for the disc
  on a blue screen (`SHELL_SYSMODAL_Message`, flags 40001011h, the text
  made with [`_LocalizeSprintf`](vxd-services.md)). Cancel makes the
  call fail and marks the volume, so that later calls fail without a
  question until the disc is back.

The kernel does the same with one VRP for each volume a drive has had and
still has files open on, for the stock drivers and for its own. Our
choices: the question goes to the log and is answered Cancel at once;
a wait inside a VxD lets the clock run on.

A page of a running program whose disc is gone is the exception: there the user
is asked, in a box ([SWAP.md](../SWAP.md#pages-from-a-cd-rom)). Such a
program holds its volume like an open file. Observed on SE with
[CDPAGE](../testing/win32.md#programs-on-a-cd): the same blue screen
as for a file, then exception C0000006h after Cancel; with the disc back
and Enter the program goes on.

What programs see on Windows 98 SE (Cancel pressed at the question):

| After the change | Win32 | DOS |
|---|---|---|
| another data disc | type, label, serial number, sizes and files of the new disc at the first call | the same |
| empty drive | `GetVolumeInformation`, `CreateFile` and a search fail with 21 (not ready) | INT 21h: 05h for an open or a read, 12h for a search |
| read of a file left open, its disc gone | 30 when the disc has to be asked for, then 31 without a question | 05h |
| the first disc back | the open file reads on after the next call with a path; until then 31 | the open file reads on |

`IOSMapIORSToI21` and `IOSMapIORSToI24` give the codes; their tables are in
[ios.md](ios.md#iors-status-codes).

## Reading ahead for the loader

Our choice throughout. Vendor call 428h with EBX = 6 ([disk.md](disk.md#10-waiting-for-the-disk-without-stopping-the-others)) brings
a part of a file on a CD into the disk cache while other threads run (`isofs_peek`). The volume is a disk of that cache, as
for [pages of files](../SWAP.md#pages-from-a-cd-rom). The directories on the way there come through it as well, up to 31 blocks (one command) at a time.
The file is not opened.

A read of a file or a directory takes its blocks from the disk cache when it has all of them, and only while the volume
is the one in the drive and its disc is not in doubt. Otherwise it goes to the drive, which finds a changed disc
out. An ordinary read puts nothing into the disk cache, so a program that streams from its disc does not push other data out.

## Audio discs

- A disc without a data track mounts as a volume with the label
  "Audio CD" and the files `Track01.cda` to `TrackNN.cda` in its root, 44
  bytes each, read only. A disc with a data track shows the data only.
- A `.cda` file: `RIFF`, dword 24h, `CDDA`, `fmt `, dword 24, word 1
  (version), word track number, dword serial number, dword start block,
  dword length in blocks, the start and the length again as four bytes
  each: frame, second, minute, 0. The start address in minutes counts the
  two seconds before block 0, the start block does not.
- The serial number: the start addresses of all audio tracks added as
  numbers (minute << 16 | second << 8 | frame), and for a disc of one or
  two tracks the disc's length in frames on top. MCI's "identity" is the
  same number in decimal.

## MSCDEX for DOS (mscdex.c)

Windows 98 answers MSCDEX's calls in its virtual machines for the CD-ROM
drives its file systems have. The kernel does the same for the CD-ROM
drives IOS knows and IFSMgr serves; other 15xxh calls go on to DOS.

- 1500h: BX the number of CD-ROM drives, CX the first (0 = A:).
- 150Bh, CX a drive: BX = ADADh, AX nonzero if it is a CD-ROM drive.
- 150Ch: BX the version, 0215h (2.21).
- 150Dh: ES:BX gets one byte per CD-ROM drive, its number.
- 1501h: ES:BX gets five bytes per CD-ROM drive: its unit number and
  the far address of a device header. The kernel makes one header in
  global V86 memory (name `W98RWCD `, attributes C800h). Most programs
  only compare or print it; some call the driver themselves (Mortal
  Kombat 3): its strategy entry keeps the request's address, its
  interrupt entry passes the request to 1510h with CX = FFFFh, and the
  kernel takes the drive from the request's unit number (byte 1), counted
  as in this list.
- 1505h, CX a drive, DX the descriptor number: the primary volume
  descriptor (sector 16, then 17 and on) into ES:BX. AX = 1 for a primary
  descriptor, FFh for the terminator.
- 1508h, CX a drive: DX sectors from SI:DI into ES:BX (cooked 2048-byte
  sectors, from the file system's block cache).
- 1510h, CX a drive: the device request at ES:BX, answered by the kernel
  without a driver. IOCTL input (command 3) gives the header address,
  head location, audio channels, device status (0390h with a disc, 4000h
  more while audio plays, 0F97h for an empty drive), sector size,
  volume size (the lead-out's address counted from 00:00:00), media changed
  (FFh, "changed", at the first question after a change, then 1), audio
  disc and track information (from the drive's READ TOC on
  the kernel's ATAPI driver, so a game that checks its disc's audio tracks
  sees them, as Mortal Kombat 3 does; one data track with control 41h if
  the drive cannot say; a track the disc does not have: 8102h),
  Q channel (the drive's READ SUB-CHANNEL: control/ADR, track and index
  in BCD, the time in the track and on the disc) and audio status (0
  playing, 1 paused, 2 stopped, then the start and the end of the last
  play, both 00:02:00 before the first; the end is its last frame, the
  start of a paused play is where it stands). IOCTL output (command 12)
  opens, closes and locks the door. On an empty drive the questions about
  the disc (codes 8, 10, 11 and 15) answer 810Ch. All of these are SE's
  answers. Read long (128, 130)
  reads cooked sectors by High Sierra or Red Book address. Play audio
  (132: a start by High Sierra or Red Book address and a count of
  sectors) is the drive's PLAY AUDIO MSF, to the drive's analogue output
  as with MSCDEX; it fails (810Ch) where the drive refuses, as on a data
  track. Stop audio (133) pauses a play (PAUSE) and, when already
  paused, ends it (STOP PLAY); resume audio (136) continues a paused
  play and answers 8102h when nothing is paused, as on SE. While audio plays the status word of every request has the busy
  bit (200h), which games poll for the end of a track. Open, close,
  output flush and seek answer "done". Games read the status and the
  disc's size before they look for files: Warcraft II says "insert the CD"
  without them.

A call for a drive that is not one of these gives AX = 15 (invalid
drive) and the carry flag, except 1510h, which goes on to DOS. A volume
label found by a DOS search (attribute 08h) is its first 11 characters
as one name, not split into 8.3: `WARCRAFT2`, which the game compares.

KERNEL32's `GetDriveType` asks 150Bh first, so these drives are
`DRIVE_CDROM`.

## Windows 98's CDFS.VXD

Windows 98 splits its CD-ROM file system in two. VCDFSD (device 41h) is
static and stays loaded. CDFS.VXD lies in `SYSTEM\IOSUBSYS`; IOS loads it
(load group 20h, layer 5) and it unloads when there is no CD-ROM drive for
it. VCDFSD owns the data both share and passes calls on to CDFS.

`kernel/vcdfsd.c` is VCDFSD. With Windows 98 SE's ESDI_506.PDR, CDVSD, CDTSD,
VOLTRACK and CDFS in `SYSTEM\IOSUBSYS`, CDFS stays loaded, registers with
VCDFSD and mounts the disc before the kernel's ISO 9660 FSD is asked. On
the kernel's own ATAPI driver CDFS unloads and the kernel's FSD serves
the drive, as it does without CDFS.VXD. A drive on the channel of a disk
always gets the kernel's.

Sources: observation of Windows 98 SE and of the driver under win98rw (see
[the comparison](#vcdfsd-comparison-g05)). The names "query", "mount",
"control", "int2f", "strategy" and "interrupt" follow the symbol files the
Windows 98 DDK ships. No code was disassembled.

### VCDFSD: the shared data

VCDFSD has four services. The first two return with carry clear.

- Service 0: EAX = 0400h, the version.
- Service 1: EAX = the address of a C0h-byte block in VCDFSD's own locked
  data. It is static: the address is the same at Device_Init,
  Init_Complete, Sys_VM_Init and every ten seconds after that, so it is
  valid while Windows runs and callers keep it. IOS, IFSMgr and CDFS use it.

| Offset | Size | Contents on Windows 98 SE |
|---|---|---|
| 00h | word | 4, the block's version. CDFS gives up on another value |
| 02h | word | C0h, the block's size |
| 04h | word | flags: bit 0 set by VCDFSD at Device_Init, bit 1 by CDFS before it calls service 2 |
| 06h | word | 22h, the size of the DOS device header with its two entry stubs |
| 08h | word | 0 without a real-mode MSCDEX (read by IOS and CDFS) |
| 0Ah | word | 025Fh, the MSCDEX version (2.95) INT 2Fh AX=150Ch gives |
| 0Ch | dword | segment:offset of the DOS device header in global V86 memory |
| 10h | dword | the address of the function block (below); VCDFSD's own until a file system registers |
| 14h | 26 x 6 | per drive letter: unit number (byte), nonzero for a CD-ROM drive CDFS serves (byte), segment:offset of the drive's DOS device header (dword). CDFS fills the entries |
| B0h | 4 dwords | counters CDFS changes when it reads |

The DOS device header has attributes C800h, the strategy entry at 16h, the
interrupt entry at 1Bh (each a far jump to a V86 call back), one unit, and
the first drive's number (1 = A:) in the byte before the unit count, which
CDFS sets. Windows links it into DOS's device chain under the name
`mscd$$$$`; ours is not linked and is named `W98RWCD ` (our choice). It is
allocated when service 1 is first called, so it costs nothing without CDFS
(our choice).

### VCDFSD: the registered functions

| Offset | Contents |
|---|---|
| 00h | dword 0 (in VCDFSD's own block its address) |
| 04h | word 20h, the size |
| 06h | word 2, the version |
| 08h | query: cdecl (0, block), EAX = 0 to be registered |
| 0Ch | mount: cdecl (IOREQ), EAX = 0 or an error |
| 10h | control: EAX = a system control message, the other registers as VCDFSD got them; carry clear |
| 14h | int2f: every INT 2Fh of a VM. EAX = the block, EBX = the VM, EBP = the client registers; carry clear if it was answered |
| 18h | strategy: a V86 call back with EAX = the block, EDX = 0 |
| 1Ch | interrupt: the same with EDX = 1 |

- Service 2, cdecl (block): checks size and version, calls query, puts the
  block's address at 10h of the shared data and returns 0. CDFS calls it
  once, at the end of its Sys_Dynamic_Device_Init. A refusal returns 1
  (our choice), also when another block is registered.
- Service 3, cdecl (block): the block is withdrawn. CDFS calls it when it
  unloads. The return value, 0 or 1 for an unknown block, is our choice.

From then on VCDFSD is the FSD IFSMgr knows: its mount entry point calls
the block's. CDFS answers INT 2Fh AX=15xxh for its drives itself, so the
[kernel's MSCDEX](#mscdex-for-dos-mscdexc) only sees the calls it leaves. The
device driver call does the whole request in the strategy entry, and CDFS
makes the far return to the caller itself.

### VCDFSD comparison (G05)

[RBIL table 01307](https://fd.lod.bz/rbil/interrup/windows/20_vx0041.html)
leaves service 1 unspecified. [CDQUERY.VXD](../../tests/cdquery.asm), a
static test device, prints services 0 and 1 and the first five dwords of
the shared data at Device_Init, at Sys_VM_Init and every ten seconds. Build
`make build/CDQUERY.VXD build/CDW32.EXE` for the 486. In a disposable
QEMU guest with `build/cd.iso`, load it with `device=C:\CDQUERY.VXD` in
SYSTEM.INI's `[386Enh]` section on Windows 98 SE or `W98RW /T CDQUERY.VXD`
on win98rw. Capture port E9h. What the fields mean came from read and
write watchpoints on the block and breakpoints on the registered
functions through QEMU's gdb stub on SE: who touched a field, when, and
the arguments and results of each call.

For the file comparison put SE's `ESDI_506.PDR`, `CDVSD.VXD`, `CDTSD.VXD`,
`VOLTRACK.VXD` and `CDFS.VXD` into `SYSTEM\IOSUBSYS` of a copy of `ifs.img`.
The log shows `ios: 5 of 5 driver(s) stay`,
`vcdfsd: file system registered`, `ifs: D: mounted by the FSD at` and no
`isofs:` line.

| Check on the 79-block disc | Windows 98 SE | win98rw with CDFS |
|---|---|---|
| `CDW32 /R /T`: CDTEST.TXT, all 100,000 bytes of BIG.BIN and 5,000 from offset 70,001 | PASS | PASS on a 486 with 20 MiB and a Pentium III with 64 MiB |
| names, sizes, attributes, write times in the time zone, aliases (`LONGF~10.TXT`), `.` and `..` | | the same, except the Cyrillic directory (code page 437 against 866) |
| opening BIG.BIN for reading and writing | opens, writes fail with error 5 | the same |
| INT 2Fh 1500h, 1501h, 1505h, 1508h, 150Bh to 150Dh | | the same, but for the header's name and address |
| device requests (1510h and direct calls), 17 kinds | | the same status words. The audio channel request needs SE's other `IOSUBSYS` drivers too: with all of them it gives SE's data, with the five alone status 8102h |
| `CDDOS /T /E`, empty tray | not run | PASS |

Differences left:

- `CDW32 /T` and `CDDOS /T` check choices of the kernel's own FSD and MCI
  and stop on both systems with CDFS: CDDOS on SE at the audio requests
  (check 7), which QEMU's drive refuses, and CDW32 at the Cyrillic
  directory (check 9, code page 437); CDW32 on win98rw at the file opened
  for writing (check 17).
- From DOS on the test image, the Cyrillic directory does not open with
  CDFS (CDDOS check 4). FreeDOS upper-cases names by code page 437 there,
  so К (8Ah) becomes E. With the kernel's FSD its alias is ASCII.
- `DeleteFile` fails with error 65, on SE with 5.

UDF.VXD is a separate file system and is not covered here.

### Disc change and audio disc comparison (G05)

`CDSWAP.EXE` (Win32) and `CDSWAPD.COM` (DOS), in `tools/cdswap`, look at
the drive while a script changes its disc. `make images` builds them.
`mkdiscs.py DIR` makes the discs: A and B (data), AUDIO (three audio
tracks), MIXED (a data track and two audio tracks), TWO (two audio
tracks) and PLAIN (A without Joliet names). The probe asks for a disc on
port E9h; `cddrive.py E9LOG DIR SOCKET` reads the log and changes it over
86Box's automation socket or, with `--qemu DRIVE`, over QEMU's monitor.
It presses Esc at SE's question. Switches (`C:\CDSWAP.ARG` on SE): `S`
data discs changed, `O` with files and searches left open, `M` MCI and
device requests on AUDIO and MIXED, `V` the discs PLAIN and TWO, `D` the
door through MCI.

QEMU's drive has no audio, and SE's own drivers answer 8102h to the audio
and device status there, so the audio parts were compared on 86Box
(Pentium, 64 MiB). There the stock drivers need all of SE's `IOSUBSYS`
files; with the five of the table above a play fails on SE's stack.

| Part | win98rw with SE's CDFS | win98rw with its own driver |
|---|---|---|
| `S`, Win32 (QEMU) | as SE | as SE |
| `S`, DOS (QEMU) | as SE, but media changed FFh in place of 1 at the first question to an empty drive | as SE |
| `O`, Win32 (QEMU) | as SE, but a search left open ends with 18 when its disc is back; SE continues it | every read from the missing disc gives 30, on SE 30 and then 31; the disc's first read on an empty drive does not come from a cache; once the disc is back reads work at once |
| `M`, Win32 (86Box) | as SE | as SE |
| `M`, DOS (86Box) | as SE, but media changed FFh in place of 1 for the second disc, and the Q channel after the end of a play | the same |
| `V`, Win32 (86Box) | as SE | as SE |
| `D`, Win32 (86Box) | as SE, but an empty drive takes about 0.3 s for each call (the ten calls together just over 5 s, on SE less) | as SE |
| `O`, DOS (QEMU, SE on 86Box) | as SE, but the open file's first read after its disc is back still fails | as SE |

A blue screen that asks for the disc does not appear on win98rw (see
[Disc changes](#disc-changes)). Playing audio on a drive that the stock
port driver runs while the kernel's own FSD serves it is not supported.

## Tests

`build/cd.iso` (made by `scripts/mkiso.py`: Joliet, a Cyrillic directory
name, a file of 49 blocks) is in the CD-ROM drive of the `ifs` run of
the `system` group: `CDDOS.COM` reads it from DOS (8.3 aliases, a file
cannot be created), `CDW32.EXE` from Win32 (`GetDriveType`, long names,
aliases, a read across blocks and from the middle, read-only checks,
free space). For a separate run with the CD drive empty, `CDDOS /T /E`
checks MSCDEX's drive count and the device-not-ready error from 1505h.
