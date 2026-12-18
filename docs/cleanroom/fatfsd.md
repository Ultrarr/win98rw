# FAT volumes through IOS

## Selection and I/O

The default path is [the kernel's FAT driver](disk.md). For a second
primary IDE partition, set `W98RW_FATFSD=D` before starting W98RW.
KFS matches DOS's drive by its serial, checks its geometry and records
the drive letter, start and size. C: stays on the default path.
[IOS](ios.md) gives the partition a logical DCB and a VRP.
[IFSMgr](ifsmgr.md) offers the volume to FSDs in descending priority.
Windows 98 SE's VFAT registers at 40h and the built-in FAT FSD at 30h.
The latter only accepts selected drives with the recorded partition
offset and 512-byte blocks. The ISO 9660 FSD registers at 20h.

`kernel/fatfsd.c` holds up to four IOS volumes. Each has a separate
cache device starting at `DISK_IOS0`. The shared FAT code addresses
sector zero of that device as the boot sector. `iosdisk_rw` sends
at most 64 sectors per synchronous request through `ios_vrp_io`.
IOS adds the partition offset once. When the cache issues a request,
the kernel's ATA port goes directly to the physical disk to avoid
entering the same cache twice. The asynchronous read probe in kio
does not queue IOS devices.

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
and exit status zero. Mtools 4.0.47 read the names and data. This
covers FAT16 on the kernel ATA port. FAT12, FAT32, removable media
and the Windows 98 disk driver stack remain separate checks.
