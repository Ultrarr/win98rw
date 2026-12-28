# FAT volumes through IOS

## Selection and I/O

The default path is [the kernel's FAT driver](disk.md). For a second
primary IDE partition or a removable USB disk, set `W98RW_FATFSD=D` before starting W98RW.
KFS matches DOS's drive by its serial, checks its geometry and records
the drive letter, start and size. C: stays on the default path.
[IOS](ios.md) gives the partition a logical DCB and a VRP.
[IFSMgr](ifsmgr.md) offers the volume to FSDs in descending priority.
Windows 98 SE's VFAT registers at 40h and the built-in FAT FSD at 30h.
The latter only accepts selected drives with the recorded partition
offset and 512-byte blocks. The ISO 9660 FSD registers at 20h.

`kernel/fatfsd.c` holds up to eight IOS volumes, several of a drive with
removable disks among them. Each has a separate
cache device starting at `DISK_IOS0`. The shared FAT code addresses
sector zero of that device as the boot sector. `iosdisk_rw` sends
at most 64 sectors per synchronous request through `ios_vrp_io`.
IOS adds the partition offset once. When the cache issues a request,
the kernel's ATA port goes directly to the physical disk to avoid
entering the same cache twice. After the sectors a flush sends
`IOR_FLUSH_DRIVE` on the VRP, which passes SE's DISKTSD and reaches
that port too. "Invalid command" counts as a drive without such a cache. The asynchronous read probe in kio
does not queue IOS devices.

Asked to mount a fixed drive again, the FSD answers
`ERROR_IFSVOL_EXISTS` with the volume it has. Its unwritten changes stay
and no FSD after it is asked. Without open files or
unwritten changes the volume is read afresh.

## Names and files

Each path component is looked up as an 8.3 alias and then by its
case-insensitive long name. A long-name read checks the numbered VFAT
entries and the alias checksum in `fat.c`. On create and rename the
parsed path gives the uppercase spelling and `ir_uFName` supplies the
requested case. A mixed-case name that fits 8.3 keeps the unnumbered
alias. Longer names get a numeric tail, taking the first unused alias.
Changing case preserves the existing alias. The replacement directory
entry is allocated before the old one is retired so that running out
of directory space leaves the original reachable.

The FSD uses the same open nodes, cluster allocation, truncation and
directory operations as KFS. A search tests both names. A volume
flush writes the nodes, FAT information and dirty cache buffers.
The ordinary DOS redirector, INT 21h AX=71xxh and Win32 all reach the
same files through IFSMgr. The Win32 caller and DOS do not need to
know which FSD mounted D:.

The nodes also carry the share modes, the [locked byte
ranges](disk.md#locked-byte-ranges) and the pages of views and programs, so
these follow the rules of the kernel's own drives: a file that is open
cannot be deleted or renamed (error 5), and a search shows an open file's
size, time and attributes as they are now. The opens of VxDs are not
counted and not kept from locked ranges, as there.

## Repeat the FAT16 test

Run `TEST_GROUPS=main PROFILES=pentium make CPU=pmmx test` for the
Pentium MMX check. The system group also exercises 486 and Pentium III
profiles. The test in `scripts/test-qemu.sh` uses a disposable copy of
the boot image and a separate 64 MiB disk with a type 06h partition at
LBA 63. No Windows driver is needed.

1. Set `W98RW_FATFSD=Cd`. Require C: on KFS, D: on the second ATA
   disk, and the `fatfsd: D: FAT16 through IOS` mount message.
2. `FATDOS /T` creates `D:\Long Folder\Shared report.txt` with DOS LFN
   calls. `W32RUN FATW32 /T` checks the five bytes, appends seven,
   writes and reads a 70,000-byte pattern, copies the report, changes
   the copy's case and renames it to `Shared result.txt`. The two
   aliases are `SHARED~1.TXT` and `SHARED~2.TXT`.
3. `FATDOS /T R` checks the search result and reads the twelve bytes
   through the 8.3 path. INT 21h AH=0Dh flushes the disk.
4. Boot again with the same data disk and a fresh system snapshot.
   Run `FATDOS /T R` and `W32RUN FATW32 /T R` without recreating files.
5. After each boot extract the partition, run `fsck.fat -n`, list the
   directory with `mdir` and compare all three files with `mtype`.

The local pmmx build on QEMU 11.1.93 (Pentium III, 64 MiB, two IDE
disks) passed both boots. On a blank second FAT16 partition with four
sectors per cluster, dosfstools 4.2 reported four files, 38 clusters
and exit status zero. Mtools 4.0.47 read the names and data.

## FAT12 and FAT32

[`scripts/fatvol.sh`](../../scripts/fatvol.sh) makes a blank second disk,
boots twice and runs `fsck.fat -n` after each boot. The first boot runs
`FATDOS /T`, `FATW32 /T`, `FATDOS /T F` and `FATVOL /T D: W`, the second
`FATDOS /T R`, `FATW32 /T R` and `FATVOL /T D: R`, then
[APIPROBE](../testing/win32.md#less-common-exports) with `/D:D` for share modes,
attributes, views, search patterns and locked ranges. The disks are 12 MiB of
FAT12 (3007 clusters of 4 KiB), 64 MiB of FAT16 and 40 MiB of FAT32
(80297 clusters of 512 bytes). CI runs FAT12 and FAT32 with the kernel's
own file system and with the FSD (`fatvol-*` in the main and system
groups).

[FATVOL.EXE](../../tests/fatvol.c) and [FATDOS.COM](../../tests/fatdos.asm)
print facts about the volume and run on Windows 98 SE as well. They cover
the aliases of awkward names, 300 files in one directory, holes, moved
trees, case changes, creation and access times, a full root directory and
a full disk, from Win32 and from DOS. On 2026-12-23 the output was equal
to that of SE (QuickInstall micro, QEMU 8.2.2) with code pages 1252 and
437, for FAT12, FAT16 and FAT32 and for each of these:

- the kernel's own file system,
- the built-in FSD (`W98RW_FATFSD=D`),
- the stock VFAT (`VFAT=` in the script).

The only difference is the two clusters of the `RECYCLED` folder SE makes,
which moves the free counts and what fits by the same amount. `fsck.fat`
found nothing on any of the disks. A 300 MiB FAT32 disk with 8 KiB
clusters gives equal sizes too.

Filling the FAT32 disk with one 40 MiB file (QEMU 8.2.2, Pentium MMX, the
same disk image), in seconds:

| Writes of | VFAT here before | VFAT here | Own file system | Windows 98 SE |
|---|---|---|---|---|
| 64 KiB | 14.1 | 2.8 | 2.3 | 19.6 |
| 4 KiB | 14.8 | 4.4 | 3.3 | 19.3 |

`IFSMgr_Block` used to halt until the next timer tick before it ran the
events that were due, and the end of VFAT's write is such an event. Now it
runs them first ([IFSMgr](ifsmgr.md)).

What the comparison settled, for all three:

- A write that does not fit writes nothing: the count is 0 and there is
  no error, from DOS and Win32. Extending a file by its length fails
  with error 112 (DOS 27h, 39).
- A full root directory of FAT12 and FAT16 answers error 82 to a new
  file and 5 to a new directory. A new directory on a full disk answers
  112. DOS programs get 5 for all of them.
- INT 21h AX=7303h gives the real clusters. GetDiskFreeSpace and AH=36h
  join clusters until their number fits in 16 bits. GetDiskFreeSpaceEx is
  exact.
- `Mixed.Txt` has the alias `MIXED.TXT`, and `UPPER.TXT` has none (an
  empty alternate name). Leading periods do not count in an alias.
- GetVolumeInformation answers `FAT` or `FAT32`, flags 4006h and the
  serial number of the boot sector.

The Windows 98 disk stack: `IOSUBSYS="ESDI_506.PDR DISKTSD.VXD
VOLTRACK.VXD"` with `VFAT=` passes on all three FAT types, as do
`DISKTSD.VXD` with `DISKVSD.VXD`. Use copies of the driver files. The
kernel keeps the hard disk's channel, so the requests go through DISKTSD
to the kernel's port driver. A USB stick (QEMU `usb-storage`,
`removable=on`) with FAT12 and FAT32 passes the same programs on the
kernel's own file system.

## Removable disks

A USB disk that says it is removable (QEMU `usb-storage`, `removable=on`)
goes to the FSDs like a second IDE partition when its letter is in
`W98RW_FATFSD`. [VOLSWAP.EXE](../../tools/volswap/volswap.c) changes the disk
under a program and [`scripts/volswap.sh`](../../scripts/volswap.sh) swaps the
file behind QEMU's drive, then checks both disks with `fsck.fat`. The
[open-file checks](disk.md#11-diskettes) apply to the kernel and built-in
FSD. With stock VFAT the checker compares the original and closed control
files and checks for files written to the wrong disk. On 2026-12-23 FAT12, FAT16 and FAT32 passed with the kernel's own
file system, with the built-in FSD and with the stock VFAT, the latter alone and
with VOLTRACK and DISKTSD. Before, the own file system went on writing to
whatever disk was in the drive and damaged the second one.

The same probe on Windows 98 SE with a USB mass storage driver:

- Nothing meant for one disk is written to another.
- The drive is DRIVE_REMOVABLE. The volume name, serial number, free
  space and files are those of the disk that is in.
- A file open on a disk that is out: reads of what is not in the cache
  fail with error 31. Writes report success and are lost, also when the
  disk comes back.
- An empty drive: opening, searching and GetVolumeInformation fail with
  21, GetDiskFreeSpace with 15, creating a directory and deleting with 5.

A drive tells of another medium once (sense 6/28h). When that answer gets
lost, or a reset (6/29h) is told in its place, the kernel (`usbmsd.c`)
takes the medium for unknown: nothing is written until the boot sector has
been read and compared. Until 2026-12-25 it went on as if nothing had
changed and wrote the first disk's directory and FAT to the second.

The kernel and built-in FAT FSD differ in these cases.

- SE writes a closed file up to a few seconds later. A disk pulled out
  before that lacks it. All three file systems here write a removable
  disk out when a file is closed or a name is changed. Our two FAT paths
  also wait for each successful file write. A handle on an absent volume
  gets error 21 with zero bytes read or written and works again when the
  original medium returns. The built-in FSD checks its mounted volume
  before using the handle. The kernel checks the [file entry](disk.md#11-diskettes)
  when reattaching a handle.
- SE puts up a blue screen (*Disk Write Error*, or a request to put the
  disk back). VFAT's message goes to our log and is answered.
- The built-in FSD goes on with an open file when its disk returns.
  With nothing open on a disk that left, what could not be written to it
  is dropped, as on SE ([why](../plan/win32.md#h02b-write-checks)).
- VFAT numbers a boot sector in its OEM name and leaves FAT32's free
  count behind on a disk pulled out while files are open, there and here.

What VFAT needs from IFSMgr when a disk is changed is in
[ifsmgr.md](ifsmgr.md#stock-vfat-on-a-second-volume). Not covered: Zip and
SCSI drives, and removable disks with more than one partition (the first
is used).
