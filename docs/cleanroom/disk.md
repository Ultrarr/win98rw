# The kernel's own disks: specification

How the kernel serves IDE/ATA hard disks and their FAT file systems
itself, for DOS programs in every VM and for Win32 programs, instead of
leaving every file call to DOS and the BIOS in V86 mode. Written for
`kernel/ata.c`, `kernel/fdc.c`, `kernel/bcache.c`, `kernel/fat.c`, `kernel/kfs.c` with its
parts `kfsvol.c`, `kfsdos.c`, `kfslock.c` and `kfsw32.c`, and the file calls of `w32/kernel32/file.c` and `path.c`.

Sources, all public: the ATA/ATAPI standards of the T13 committee
(ATA-4 to ATA-8: the task file registers, IDENTIFY DEVICE, the PIO and
DMA data protocols, READ/WRITE MULTIPLE, LBA48, FLUSH CACHE); the
SFF-8038i "Bus Master Programming Interface for IDE ATA Controllers" and
the PCI class code of IDE controllers (01h/01h); Microsoft's published FAT specification
("Microsoft Extensible Firmware Initiative FAT32 File System
Specification", version 1.03) for the on-disk format; Ralf Brown's
Interrupt List for INT 13h, INT 21h, INT 25h/26h and the network
redirector interface (INT 2Fh AH=11h) with the DOS data structures it
uses (list of lists, current directory structure, system file table,
swappable data area); the Phoenix "BIOS Enhanced Disk Drive
Specification" for INT 13h AH=41h-48h; the Windows 95 SDK documentation
of the volume locks (INT 21h AX=440Dh, CX=084Ah and the rest, "Exclusive
Volume Locking"); and the GPL source of FreeDOS, the DOS we run, for the
fields it really fills. No Microsoft code is read. "Our choice" marks
behaviour no source prescribes.

## 1. Why

Before this, a file call of a Win32 program went through DOS in VM 1 (a
switch to V86 mode, about 16,000 instructions of FreeDOS for an open by
name) and every sector through the BIOS, one INT 13h at a time, with the
data copied through a transfer buffer below 1 MiB. The kernel now does
the work in protected mode, with one cache for everybody. DOS keeps
everything that is not a disk: program loading, PSPs, handles, devices.

## 2. ATA disks (`ata.c`)

- The two legacy channels: command block 1F0h-1F7h with control 3F6h,
  and 170h-177h with 376h; master and slave on each.
- A device is found with IDENTIFY DEVICE (ECh) after selecting it
  (register 6, bit 4) and waiting 400 ns (four reads of the alternate
  status). A status of FFh means nothing drives the bus. An ATAPI device
  aborts IDENTIFY DEVICE and leaves its signature in the cylinder
  registers (14h/EBh, or 69h/96h for SATA ATAPI); a SATA disk in legacy
  mode leaves 3Ch/C3h, which we do not take.
- Words of the IDENTIFY data used: 1, 3, 6 (default geometry), 53 bit 0
  with 54-56 (the geometry in use, set by the BIOS with INITIALIZE DEVICE
  PARAMETERS), 49 bit 9 (LBA), 60-61 (LBA28 sectors), 83 bit 10 with
  100-103 (LBA48 sectors), 27-46 (model, byte-swapped).
- A disk and a CD-ROM drive on one channel are both the kernel's
  ([isofs.md](isofs.md) describes the ATAPI driver) and take turns, since
  one request goes at a time. See [below](#a-cd-rom-drive-on-the-disks-channel).
- Interrupts: the drive raises INTRQ (IRQ 14 for the primary channel,
  15 for the secondary, the legacy assignment of compatibility mode) when
  it wants the host: in a PIO read when a block of data is ready (DRQ), in
  a PIO write after each block it took (the first block is sent without
  an interrupt, once DRQ is set) and after the last, at the end of a DMA
  command or a non-data command (FLUSH CACHE), and for an ATAPI packet
  command at each data piece and at the end (status phase: BSY and DRQ
  clear). Reading the status register acknowledges the interrupt;
  reading the alternate status (3F6h/376h) does not. Bit 1 of the device
  control register (nIEN) keeps INTRQ off.
- Our choice: requests are moved on by the interrupt. Once the kernel
  knows which disks are its own, it takes IRQ 14/15 of the channels it
  drives as its own lines (VMs see them masked), unless a VxD or a VM
  already owns one. One request goes at a time, on either channel. The
  kernel waits for its end with interrupts on: about 2 ms spinning, then
  HLT. The timer, keyboard, mouse and sound interrupts are served
  meanwhile; VxD events and time-outs, IOS timers and WDM timers wait for
  the next timer tick outside the disk wait, since they may start disk
  requests themselves. A request polls instead, with nIEN set, where the
  disk's interrupt cannot come: during boot, and when the 8259 has an
  interrupt of the same or a higher priority in service (inside the timer
  interrupt, say; the in-service register, OCW3 0Bh, tells). A request
  whose status says done but whose interrupt has not come for 20 ms is
  moved on by hand; after three such lost interrupts the channel is
  polled for good (a line is logged). For a background request of a disk
  nobody waits in the kernel, so the timer looks: after 100 ms without
  the interrupt, and after 10 s. A caller that waits for such a request
  because no other program can run looks in the same way. No switch turns interrupts off.
- A drive that stays busy for 10 s did not answer (our choice). Its
  command may still be going, and would end later: the next request would
  then get the old command's data. So the channel gets a software reset
  (SRST, bit 2 of the device control register, held for at least 5 us; the
  status counts 2 ms after its end). The disks then get back what the BIOS
  had set and a reset may undo: INITIALIZE DEVICE PARAMETERS (91h) with the
  geometry in use, SET MULTIPLE MODE (C6h) with the block size of word 59.
  A read or write is sent once more from the start of its command. If the
  drive is still busy 5 s after the reset, or silent a second time, the
  request fails. A FLUSH CACHE or an ATAPI packet fails after the reset.
  For a silent CD-ROM drive only that drive is reset first, see
  [below](#a-cd-rom-drive-on-the-disks-channel).
- Our choice: who waits for a drive for more than a second with nothing
  else to run spins from then on instead of halting. QEMU's
  `-icount sleep=off` jumps over a HLT to the next timer tick. All 10 s
  could pass there while the host was still reading the sectors.
- Our choice: when the Windows 98 port driver (`ESDI_506.PDR`, through
  IOS) takes a channel with an ATAPI device, the kernel gives that
  channel's IRQ back and turns its interrupt on (nIEN clear), as the BIOS
  left it; a channel left to the BIOS also gets nIEN clear.
- An ATA card in a PC Card socket is a disk on a channel of its own, which
  comes and goes while the system runs: [pccard.md](pccard.md#6-the-disk).
- Interrupts the disks raise do not wake threads that wait for input
  (keyboard, mouse, sound), as other IRQs do.
- Reads READ SECTORS (20h) / READ SECTORS EXT (24h), writes WRITE
  SECTORS (30h) / EXT (34h), up to 256 (65536 with LBA48) sectors per
  command; status BSY, DRDY, DF, DRQ, ERR; the data register is read or
  written 256 words per sector after DRQ. FLUSH CACHE (E7h) or FLUSH
  CACHE EXT (EAh) after writes. IDENTIFY word 83 bit 12 (valid when bits
  15-14 are 01) says that the drive has it: an error is then a real one.
  A drive that does not say so may abort the command, which is fine.
- READ MULTIPLE (C4h, EXT 29h) and WRITE MULTIPLE (C5h, EXT 39h) when
  word 59 says a block size is set (bit 8, bits 7-0 above 1): one DRQ per
  block of that many sectors, fewer waits for the drive. Our choice: the
  setting is the BIOS's and is never changed (after a reset SET MULTIPLE
  MODE puts the same one back), since the BIOS's own INT 13h may rely on it.
- PIO data moves 32 bits at a time where the controller takes that. The
  data register is 16 bits wide, but PCI and VESA local bus controllers
  split a 32-bit access at 1F0h into two transfers, and the bus access
  is most of what a PIO sector costs a 486: 5 MB took 1.8 s in place of
  2.4 on the emulated 20CT. Our choice: only after a check of every drive
  at startup. IDENTIFY DEVICE is read twice in 32-bit units and has to
  give the words the 16-bit read gave. Else (a controller that ignores
  the upper half) the drive stays at 16 bits. The CMD640 (PCI 1095:0640)
  and the RZ1000 (1042:1000, 1042:1001), known to corrupt data, are never
  tried. The drive's log line says `32-bit`.
  `SET W98RW_IDE32=OFF` (or the setting `IDE32`) turns it off.
- Bus master DMA (READ DMA C8h / EXT 25h, WRITE DMA CAh / EXT 35h, at
  most 256 sectors per command) on a PCI IDE controller (class 01h,
  subclass 01h) whose programming interface has bit 7 (bus master) and
  both channels in compatibility mode (bits 0 and 2 clear), with I/O and
  bus mastering enabled in its command register; its BAR 4 holds the bus
  master registers, primary channel at +0, secondary at +8: command (+0,
  bit 0 start, bit 3 direction: the controller writes to memory), status
  (+2, bit 0 active, bit 1 error, bit 2 interrupt, written 1 to clear,
  bits 5 and 6 "drive 0/1 is DMA capable", set by the code that
  programmed the controller's timings) and the physical address of the
  region table (+4). A region is a dword physical address (even), a word
  byte count and a word whose bit 15 ends the table; it never crosses a
  64 KiB boundary. The interrupt bit of the bus master status tells that
  the drive's interrupt is the end of the transfer; a polled DMA command
  ends when bus master active and BSY are clear, or on an error.
- Our choice, to stay safe on old controllers and on CompactFlash cards
  in IDE adapters: a drive uses DMA only when it is an LBA drive,
  IDENTIFY says it has DMA (word 49 bit 8) and has a DMA mode selected
  (word 63 bits 8-10, or word 88 bits 8-14 when word 53 bit 2 is set),
  the BIOS set its "DMA capable" bit in the bus master status, and a read
  of its first sectors by DMA gives the same data as by PIO. We never
  program a controller's timings or a drive's transfer mode. As the DMA
  box in Windows 98's disk properties (off unless the user ticks it),
  `SET W98RW_IDEDMA=ON` before W98RW drops the two conditions on the
  selected mode and the BIOS's bit (the comparison read still decides),
  and `SET W98RW_IDEDMA=OFF` keeps every drive on PIO. A buffer
  with a page that is not present (or at an odd address) goes by PIO; a
  DMA error logs a line and turns DMA off for that drive, and the request
  is done again by PIO.
- CHS for drives without LBA (the Libretto 20CT era): sector =
  LBA mod sectors per track + 1, head = (LBA / spt) mod heads, cylinder =
  LBA / spt / heads, with the geometry in use; our choice: a CHS request
  never crosses a track, as some old drives cannot.
- Our choice: the PIT is read during polled requests (every 64 status
  polls), so the system clock keeps going while interrupts wait.

### A CD-ROM drive on the disk's channel

One cable for the disk and the CD-ROM drive is common in PCs with one IDE
channel in use. Two drivers must not program one channel, so all of it is the
kernel's or none of it. Which one it is, and the rest here, is our choice.

- **The channel stays with the BIOS and DOS**, disks and all, and the log says why, when
  - DOS has a CD-ROM driver (MSCDEX answers INT 2Fh AX=1500h with a drive
    when W98RW starts; the loader asks): that driver programs the ports,
  - one of its devices is an ATAPI device that is no CD-ROM drive (a ZIP
    drive), which the kernel has no driver for,
  - the BIOS has a hard disk that is [none of the kernel's](#which-bios-disk-is-which).
    After a start from a CD (El Torito) that is the disk image on the CD: the BIOS
    reads it from the CD-ROM drive through this channel.
- **The ports are the kernel's.** A program in a DOS machine that looks for a
  CD-ROM drive reads FFh from 1F0h-1F7h and 3F6h (170h-177h and 376h), as with no
  drive there, and what it writes is dropped. INT 13h does not need them: the
  kernel serves its disks from the cache.
- **`ESDI_506.PDR`** is not offered such a channel ([ios.md](ios.md)).
- **A CD that does not answer** must not cost the disk its request, nor get a command
  meant for the disk. After 10 s the drive gets DEVICE RESET (08h), which ATA/ATAPI-4 has
  for packet devices and which the other device does not see. If BSY and DRQ are
  clear within 1 s the disk goes on as it was; else the whole channel is
  reset as above. A read that ran in the background ([section 10](#10-waiting-for-the-disk-without-stopping-the-others))
  is sent again there, up to three times in all; then the reads of the next second fail
  without asking the drive. A caller that asked it itself would stop every program for another 10 s.
- Someone who looks at the disk's requests also looks at the CD's: one of
  the disk waits behind it.

What SE does there, and how it was checked: [the test](../testing/win32.md#a-disk-and-a-cd-rom-drive-on-one-channel).

### Which BIOS disk is which

The BIOS numbers its hard disks 80h, 81h, ... in an order of its own.
The loader reads sector 0 of each BIOS hard disk (INT 13h) and its
geometry (AH=08h) and passes a checksum of the sector to the kernel; the
kernel reads sector 0 of each ATA disk and matches the checksums. Our
choice: an ATA disk that matches no BIOS disk while a BIOS disk matches
no ATA disk (a translating BIOS, a disk the BIOS hides) is not used, and
its channel stays with the BIOS. So does every channel that a disk shares
with a [CD-ROM drive](#a-cd-rom-drive-on-the-disks-channel).

## 3. The cache (`bcache.c`)

- 512-byte sectors of all ATA disks in one cache, memory taken a page at
  a time as it is needed, up to 1/32 of the machine's memory, between
  128 KiB and 2 MiB (our choice: 640 KiB on a 20 MB Libretto).
- The least recently used sector that nobody holds makes room.
- A miss reads the following sectors too when the caller says they will
  be wanted (the rest of a cluster, a directory, a file being read in
  order).
- Writes stay in memory (as VCACHE's lazy writes in Windows 98). They go
  to the disk sorted by disk and sector and merged into runs:
  - about a second after the first change, in the background. The
    cache copies up to 128 sectors into a transfer buffer and holds
    the entries until completion. A concurrent change dirties the
    entry again. On error the run becomes dirty with the latest
    contents. Other requests wait before reusing the buffer. An
    interrupt may start the next run. The timer collects a completion
    that could not be reported in the interrupt. Once the available
    runs are complete, the drives get FLUSH CACHE. A USB disk gets
    [its own command](../USB.md#mass-storage) once it is not written
    to any more. With a USB disk, a disk of IOS's
    or a polled channel the timer writes a run of up to 32 sectors, about 20 ms on USB 1.1,
    and then leaves the programs as much time as that took (our choice,
    `bc_drain_tick`). It writes nothing while a program has the same done
    in parts (section 10). One disk request may itself take longer.
  - when a program asks (commit, INT 21h AH=0Dh, FlushFileBuffers;
    section 10 says how they wait);
  - as a program writes, once half of the cache and all the memory it
    may borrow (below) wait to be written (our choice: the writer then
    writes about as much as it wrote);
  - when the cache needs room and everything in it is changed.
- Background and paced writes skip a failed disk for a second.
  Explicit flush and forced reclaim try again immediately. A failed
  request can have written a prefix. Only successful runs count
  towards the sectors written.
  A full cache with no available slot can send a single sector to
  disk directly. This too leaves a drive flush pending.
- A FLUSH CACHE that fails stays due for that drive. An explicit flush
  asks again at once and reports the error, the timer after a second.
- A disk number of a volume behind IOS (`DISK_IOS0` on) is flushed with
  `IOR_FLUSH_DRIVE` ([fatfsd.md](fatfsd.md#selection-and-io)), before the disks it lies on.
- A sector can be held (`bc_hold`): it stays in the cache until it is
  let go. Unlike a reference it does not send a direct write through the
  cache, since only directory sectors are held.
- On fixed disks the cache can keep changes after the last close. On
  [removable disks](#11-diskettes) a successful file write waits for the
  transfer. The last close also drains outstanding changes.
- **Borrowed memory.** Windows 98's cache takes the memory that is free,
  so a file of 5 MB is in it when `WriteFile` returns and gets to the disk
  later. Our cache stays small, but borrows free memory for changes
  (our design):
  - up to a quarter of the machine's memory and 8 MiB, while an eighth
    of the memory, at least 2 MiB, stays free: about 5 MB on 20 MiB.
    Where that leaves less than 256 KiB, a big write of a Win32 thread or a DOS program may
    still have 256 KiB, as long as 256 KiB stay free, if another thread or VM is
    computing: then the write-back works in the background while that one
    runs. Alone, a write past the cache is quicker, since nothing is copied
    twice (8 MiB, 5 MB on the emulated 20CT: 1.5 s against 1.8). With not even
    that to borrow, such a write goes through the cache proper, half of
    the cache at a time. It takes a page at a time from the lowest free
    frames, so that high memory stays whole for contiguous blocks. The
    entries lie in a reserved linear range and are mapped as they are used.
  - Changed sectors go there once a quarter of the cache is changes, or
    at once when they belong to a transfer that would otherwise go past
    the cache. What the cache has read stays in it. For the same reason
    the sectors of a big transfer that did not find room there are the first to be reused
    once they are written.
  - The pages go back a second after the last use, 32 a tick, or when
    somebody needs memory (`bc_reclaim`): clean ones at once, others
    after their contents are written, 64 KiB at a time, by the background
    write-back if the caller can wait outside the kernel (`bc_room`, section 10). Page faults,
    commits, contiguous blocks, XMS and the swap file ask for them, and
    every count of free memory includes them. Only pages at the end can
    go back, since the entries go with them.
  - A held sector moves into the cache proper. If a round of the
    write-back is under way, it then does not count for a commit (section
    10): the sector may have moved to a place the round has passed.
- The sorted list has room for as many entries as the cache proper. It is
  sorted by merging the stretches already in order, so sectors written one
  after another cost one pass. With
  borrowed memory a round takes several lists, since sorting thousands of
  entries would hold the timer interrupt too long.
- While programs read the disk (a read in the last 100 ms), the
  background write-back goes in batches of 16 runs, a second apart (our
  choice). Else the heads would move for every run: a copy of 5 MB
  took 3.7 s without this and takes 1.4 s. Whoever waits for the writing is not
  held up.
- Our choice: a transfer of an eighth of the cache or more (256 KiB at
  2 MiB; KERNEL32 passes the size of the program's whole call, section 8)
  goes between the program's buffer and the disk directly, in parts of
  8 KiB or more: kept, it would only push everything else out of the
  cache and sort and copy every sector twice. A write goes into borrowed
  memory instead if 256 KiB of it can be had (`bc_past`). If a caller holds a sector
  in that range, the request uses the buffered path. With no references
  the cache skips the overlap check. After a successful direct write,
  cached sectors get the new data and become clean. A failed transfer
  can already have changed part of the medium, so discard clean copies
  and retain pending writes. FLUSH CACHE follows with the next
  write-back, a flush, or a second later.

## 4. FAT (`fat.c`)

From the FAT specification:

- The boot sector's BPB: bytes per sector (only 512 is taken), sectors
  per cluster (a power of two), reserved sectors, number of FATs (1 or
  2), root entries, total sectors (16 or 32 bits), sectors per FAT (16
  bits, or 32 bits at offset 36 for FAT32), the media byte, the volume
  serial number (offset 39, or 67 for FAT32, when the signature 29h is
  there), FAT32's root cluster (44), flags (40: bit 7 set means only the
  FAT numbered in bits 0-3 is used) and FSInfo sector (48).
- The type comes from the number of clusters alone: fewer than 4085 is
  FAT12, fewer than 65525 FAT16, otherwise FAT32.
- FAT entries: 12 bits packed (odd clusters in the high 12 bits of the
  16 at cluster * 3 / 2), 16 bits, 28 of 32 bits (the top 4 kept as they
  are). End of chain: FF8h, FFF8h, 0FFFFFF8h and above; 0 free.
  Changes go to every FAT copy unless mirroring is off. A sector of a copy past
  the first that is not cached is not read for that: it gets the contents of the first copy's sector (our choice),
  as DOS writes the same sector to every copy. It never lies in borrowed memory.
- FSInfo: signatures 41615252h at 0 and 61417272h at 484, free count at
  488, next free hint at 492 (FFFFFFFFh unknown); kept up to date when
  the free count is known.
- Directory entries, 32 bytes: 8.3 name in FCB form (first byte E5h
  deleted, 00h end, 05h stands for E5h), attributes (read-only 01h,
  hidden 02h, system 04h, label 08h, directory 10h, archive 20h, 0Fh a
  long name entry), creation time and date, access date, high cluster
  (FAT32), time, date, low cluster, size. `.` and `..` start every
  subdirectory; `..` holds 0 when the parent is the root.
- Long names (the specification's "FAT Long Directory Entries"): up to
  20 entries of attribute 0Fh in front of the short entry, the last part
  first (ordinal with 40h), 13 UCS-2 characters each (offsets 1, 3, 5, 7,
  9, 14, 16, 18, 20, 22, 24, 28, 30), checksum of the 8.3 name at 13; the
  character after the name is 0000h and the rest FFFFh. DOS's own 8.3
  calls see short names only; the long name API for DOS programs (INT 21h
  AX=71xxh) is in [lfn.md](lfn.md). A long name's entries are skipped when listing and
  marked deleted with their short entry; a rename to a short name drops
  them (the short name stays right). Win32 programs create files and
  directories and rename under long names (vendor API below): KERNEL32
  makes the basis of the 8.3 name (upper case, spaces and embedded
  periods dropped, `+,;=[]` as `_`, 8 characters before the last period
  and 3 after), the kernel adds the first numeric tail `~n` free in the
  directory (cutting the basis so the name stays 8 characters), and
  writes the long entries and the short one into a run of free entries,
  growing the directory if it has to.
- Names are made like DOS makes them: upper case (characters 80h and
  above through the upper case table of the registry's OEM code page; it
  also replaces DOS's own table, INT 21h AX=6502h, when that page is not
  437), 8.3 truncation, `*` turned into `?`, `.` and `..`
  resolved, characters `"*+,/:;<=>?[\]|` and control characters refused.

## 5. DOS programs: the redirector (`kfsdos.c`)

A drive the kernel serves becomes a redirected drive for DOS, as a
network redirector or MSCDEX makes one (Ralf Brown's list, INT 2Fh
AH=11h and the CDS):

- At boot the kernel matches each mounted volume to the DOS drive with
  the same serial number (the loader asks INT 21h AX=6900h for each
  drive), checks that DOS's CDS entry is a physical drive (flags 4000h)
  and that its DPB agrees (bytes per sector, sectors per cluster), and
  sets the network bit (8000h) of the CDS flags. From then on DOS calls
  INT 2Fh with AH=11h for every file operation on that drive, in every
  VM; the kernel answers them in its INT 2Fh hook.
- Functions served: 01h rmdir, 03h mkdir, 05h chdir (does it exist),
  06h close, 07h commit, 08h read, 09h write, 0Ah lock and unlock bytes
  (BL = 0 or 1, DS:DX -> offset and length;
  [Locked byte ranges](#locked-byte-ranges)), 0Ch free
  space, 0Eh set attributes, 0Fh get attributes, 11h rename, 13h delete,
  16h open, 17h create, 1Bh find first, 1Ch find next, 20h flush all
  (INT 21h AH=0Dh), 21h seek from the end, 2Eh extended open (FreeDOS
  uses it for every open), A3h free space in sectors (FreeDOS's
  extension for large drives).
- The names come in the swappable data area as full paths (first name at
  9Eh, second at 11Eh), the DTA at 0Ch, the search attribute at 24Dh,
  the extended open's action, attributes and mode at 2DDh, 2DFh, 2E1h.
- An open fills the SFT entry DOS hands over in ES:DI: mode, attributes,
  flags 8040h with the drive, time, date, size, position 0, the 8.3 name;
  the kernel keeps its own file node and marks the entry as its own (our
  choice: a signature at offset 09h, the node's number at 07h and the
  open mode at 19h). A
  close decrements the entry's count, as redirectors do.
- A search keeps its place in the search block DOS keeps (21 bytes at
  19Eh): our choice of a signature, the directory's cluster and the entry
  number; the found entry is copied to 1B3h in directory entry form.
- Names of DOS devices (CON, NUL, the device chain from the list of
  lists) are left to DOS.
- Our choice: a file open by anybody cannot be deleted or renamed
  (access denied), as with SHARE.
- Sharing, measured on Windows 98 SE (APIPROBE, group `share`), for the
  opens of DOS and Win32 programs together:
  - An open is refused with error 20h when it wants an access that an
    earlier open does not leave to others, or does not leave to others an
    access that an earlier open has. A write to a read-only file is
    refused before that, with error 5.
  - DOS's mode bits 4–6 say what the others may not do: 1 read or write,
    2 write, 3 read, 4 nothing is refused. Mode 0 (compatibility, `_lopen`
    without a share flag) counts as 4. `CreateFile` with neither
    `GENERIC_READ` nor `GENERIC_WRITE` counts as reading.
  - Truncating and creating again follow the same rules. A file that is
    open cannot be moved or deleted (error 5), but its attributes can
    change and its folder can be moved.
  - Duplicated handles, mappings and views keep the open until the last of
    them is gone.
  - The file of a running program or a loaded DLL counts as open for
    reading with writing refused. One that a program holds open against
    reading, or for writing, does not start (error 20h) or load (error 2).
  - The kernel's own opens and those of VxDs are not counted (our choice).
- `CREATE_ALWAYS` on a file that exists shows the new attributes and the
  archive bit while it is open. Afterwards the file has its old attributes
  again, with the archive bit if something was written. SE does so too
  (group `attr`). `TRUNCATE_EXISTING` leaves the attributes and sets the
  archive bit.
- The same file opened by DOS and Win32 programs is one node in the
  kernel: one size, one position per handle, one cluster chain.
- A write that does not fit on the disk writes nothing and gives a count
  of 0 without an error, as on Windows 98 SE. The clusters are taken
  first and given back when they do not suffice.
- A file being written remembers the runs of clusters it was given, so
  the next write asks the FAT only for the end of the chain. A FAT
  sector is marked changed once per run of entries, after the last one.
- INT 21h calls answered before DOS for these drives: 4408h (fixed
  disk), 4409h (local, not redirected: bit 12 clear), 440Dh with
  CX=0866h and 6900h (serial number, label, type), 6901h (refused),
  7303h (free space with the real clusters of FAT32), 32h
  (the DPB DOS keeps), and the volume locks (section 7).

### Locked byte ranges

`LockFile` and INT 21h AH=5Ch (`kfsrange.c`). SE's rules, measured with
APIPROBE's group `locks`, are in
[win32.md](../testing/win32.md#locked-byte-ranges). Our choices:

- The file's node has the list of its ranges, so Win32 programs, DOS
  programs and views of the file meet there. Without ranges a read or a
  write only tests that the list is empty.
- A range belongs to an open and a program. The open is the kernel's or
  IFSMgr's handle, or the linear address of DOS's SFT entry; the program
  is a Win32 process's address space or a DOS VM. A process that inherited
  the handle is therefore another program for the ranges.
- Normally they go with the last handle to the open, with the last handle one
  process has to it (KERNEL32 looks when the close says that ranges are
  left), with the process and with the DOS VM.
- KERNEL32 asks once about the whole of a transfer over 32 KiB before its
  first part, so that a refused one moves nothing.
- `fmap.c` does not read a page that has a locked byte: the program gets
  an in-page error, as on SE.
- When DOS is refused, the redirector writes the extended error into DOS's
  data area (offset 3 the locus, 4 the code, 6 the action, 7 the class);
  FreeDOS keeps a code it finds there.
- FAT drives that IOS serves ([fatfsd.md](fatfsd.md)) have the same nodes
  and ranges, and the same share modes. On a drive of another FSD the FSD
  keeps them, with [IFSMgr's lock services](ifsmgr.md#locked-byte-ranges-and-share-modes):
  a transfer over 32 KiB goes to it in one call while a file of its volume
  has ranges, so that a refused one moves nothing there either. A CD takes
  every lock and refuses nothing, as on SE.
- KERNEL32 shares one handle table across processes, so an inherited file
  handle is the parent's entry. A list says which processes inherited which
  entries (`CreateProcess` with `bInheritHandles`; the handle made to be
  inherited, or a standard one) and have not closed them. A child's close
  takes it off the list. When the entry's owner closes it or ends, a
  process on the list becomes the owner. The ranges go when a process has
  neither an entry nor a place on the list for that open
  ([check](../testing/win32.md#inherited-handle-and-duplicate)).

### The times of a file

What programs see is in [win32.md](../testing/win32.md#the-times-of-a-file).

- An open file's node holds all its times: last write, creation with its
  10 ms units, date of the last use. They go into the directory entry
  together (`node_sync`): at a flush, at the last close, or about a second
  after the change.
- A write marks the node (`F_TOUCH`), and the entry's next writing makes
  the last write now and the last use today. A time a program sets clears
  the mark, so it stays until the next write.
- The close of a program's handle, DOS's too, makes the last use today
  (`node_used`), unless the last use was set through that handle (a DOS
  handle keeps that in its SFT entry, +1Ah). This
  dirties the entry's sector once a day for each file, in the cache, which
  writes it in the background. The kernel's own opens (paged files, the
  swap file, ring 0) and removable disks are left out.
- The FAT file system driver ([fatfsd.md](fatfsd.md)) uses the same nodes.
  It answers `FILETIMES` for each of the three times.
- DOS and Win16 programs have them through
  [INT 21h AH=57h](lfn.md#the-times-of-an-open-file).

## 6. Sectors: INT 13h, 25h and 26h

- INT 13h for a BIOS unit that is a kernel disk is served from the cache:
  00h, 01h, 02h, 03h, 04h, 08h, 0Ch, 0Dh, 10h, 11h, 15h, and the
  extended calls 41h, 42h, 43h, 48h. CHS addresses use the geometry the
  BIOS reported to the loader.
- INT 25h (absolute read) for a served drive reads through the cache,
  with the old and the large (CX=FFFFh) call forms; it returns with the
  flags still on the stack, as DOS does.
- Writing sectors inside a mounted volume (INT 13h AH=03h/43h, INT 26h)
  is refused with "write protected" while the volume is mounted, as
  Windows 98 refuses direct writes without a volume lock. Sectors outside
  any volume (the MBR, gaps) are written through the cache.

## 7. Volume locks: DOS takes a drive

From the Windows 95 SDK: INT 21h AX=440Dh, CH=08h (or 48h), CL=4Ah lock
logical volume (BL drive, 0 = default, BH lock level, DX permissions),
4Bh lock physical volume (BL = 80h + unit), 6Ah and 6Bh unlock. Disk
checkers and defragmenters take a level 0 lock and raise it; every lock
is matched by an unlock.

- The first lock of a volume is refused (CF set, AX=5) while any file of
  it is open, by DOS or Win32 programs. A physical lock covers every
  volume of the disk, all or none.
- Otherwise the kernel writes out every change, stops serving the drive
  and gives it back to DOS: the CDS network bit is cleared in every VM,
  and the drive's DPB is marked for a new look (byte 18h set to FFh),
  so that DOS reads the boot sector again and drops its buffers of the
  drive. DOS's block driver reaches the disk through INT 13h, which the
  kernel still serves from the same cache, and writing sectors of the
  volume is allowed now. Win32 programs' calls for the drive go through
  DOS meanwhile.
- Further locks only count. At the last unlock the kernel takes the
  volume back as soon as no VM is inside DOS (InDOS and the critical
  error flag of each VM's swappable data area) and DOS has no file of the
  drive open (SFT entries in use with the drive's number, not remote, not
  devices); until then it looks again at each INT 21h call. Taking it
  back: DOS's changed buffers of the drive are written to the cache (each
  FAT copy for FAT buffers), all its buffers of the drive are marked free
  (FreeDOS's buffer chain at offset 47h of the list of lists, near links,
  flags at offset 5 of each buffer), the volume is mounted again from its
  boot sector (a free count DOS changed is read anew), and the CDS bit is
  set again. If the volume no longer mounts (it was reformatted), DOS
  keeps it.
- Our choice: a lock that its program never releases stays until the
  machine restarts; the drive then simply stays with DOS.

## 8. Win32 programs: the vendor API (420h-42Fh)

KERNEL32 calls the kernel directly (the vendor entry point, EAX = the
function) with full paths in the DOS code page and handles of the
kernel's own; it never involves DOS for these drives. EAX returns 0 or a
DOS error code.

On the native FAT path, look up a literal long name by its alias.
If KERNEL32 found no alias, reject a component exceeding 8.3 instead
of allowing DOS truncation to select another file. A missing leaf gives
error 2, a missing directory error 3. Creation supplies the basis and
long name separately. Keep the existing wildcard search and DOS rules.
[Colin McRae Rally](../GAMES.md#colin-mcrae-rally-kernel-panic) exposed
the collision when its installer removed a file before copying a new one.

| EAX | Call |
|---|---|
| 420h | EBX = the drives served (bit 0 = A:), ECX = those with a removable medium |
| 421h | open or create: ESI path, EBX DOS open mode, ECX action as INT 21h AX=6C00h DX, EDX attributes, EDI -> a long name or 0; EBX = handle, ECX = 1 opened, 2 created, 3 truncated. With a long name (a word count, then up to 255 UCS-2 characters) the action must create, the last component of ESI is the basis of the 8.3 name, and the file is created under the long name |
| 422h | close EBX; ECX = 1 if others have the handle still and its file has locked ranges |
| 423h | read: EBX handle, ESI buffer, ECX bytes, EDX the bytes of the program's whole call (0 or ECX if it is the whole; section 3); ECX = bytes read |
| 424h | write the same way; ECX = 0 sets the end of the file at the position. With KIO_MAYWAIT the call may wait for room in the cache first (section 10), EDI = 0 at the first call |
| 425h | seek: EBX handle, ECX distance, EDX 0 start, 1 here, 2 end; ECX = position |
| 426h | EBX handle, ESI -> attributes, size, date and time of the last write, drive, serial number, index, date and time of creation, date of the last use, 10 ms units on top of the creation time; EDX = the open mode, with bit 8 set for a file on a CD and bit 9 for one that a VxD's file system driver reads |
| 427h | EBX handle, ECX date << 16 \| time, EDX which (as AL of INT 21h AH=57h: 1 last write, 5 last use, 7 creation), ESI 10 ms units (0-199, creation): set one [time](#the-times-of-a-file); error 5 without write access. With 100h in EDX by the [rules of INT 21h](lfn.md#the-times-of-an-open-file), and EDX 100h, 104h, 106h get one: ECX, EDX 10 ms units |
| 428h | ESI path, EBX: 0 attributes (ECX, EDX size, EDI date and time), 1 set attributes ECX, 2 delete, 3 make directory (EDI -> a long name or 0, as for 421h), 4 remove directory, 5 is it a directory, 6 bring ECX bytes (at most 64 KiB) from EDX on into the disk cache, or with EDI copy ECX (at most 4096) bytes there and bring 4 KiB into the cache: ECX = bytes, EDX = 1 if some were not in the cache. EDX bit 1 is set for a file on a CD. 6 makes no handle and is refused on an FSD's drive, except a CD of our ISO 9660 driver on the kernel's ATAPI driver |
| 429h | rename or move ESI to EDI; EDX -> a long name for the new name or 0, as for 421h |
| 42Ah | find first: ESI path with wildcards, ECX attributes, EDI -> a search record the caller keeps |
| 42Bh | find next: EDI the search record. The record holds the long name in the OEM code page; a flag says that a character of it has no place there, and KERNEL32 then reads the name from the directory |
| 42Ch | EBX drive: EBX sectors per cluster, ECX bytes per sector, EDX free clusters, ESI clusters |
| 42Dh | EBX handle or 0. KFS writes all disks and reports directory, volume information or transfer failures on the handle's disk (all disks for 0). With KIO_MAYWAIT the caller waits outside the kernel (section 10): ECX = 0 at the first call, the kernel keeps its place there. A failed FLUSH CACHE counts as a transfer failure. EDX = 1: a close follows, so only what it would write to a removable disk is written, without an error. KERNEL32 propagates the error to FlushFileBuffers. |
| 42Eh | EBX drive, ESI -> 11 bytes: the label; ECX serial number, EDX 12, 16 or 32 |
| 42Fh | EBX handle: one more reference (DuplicateHandle; the position is shared, as with INT 21h AH=45h) |
| 481h | [locked byte ranges](#locked-byte-ranges): EBX handle, ECX 0 lock or 1 unlock EDI bytes from ESI on, 2 or 3 may EDI bytes be read or written at the handle's position, 4 the process with the address space ESI has closed its last handle to it, 5 that process ended (no handle). Error 21h: locked, or not a range one has |

- A failed extension can have an accepted prefix. KFS retains its
  length for the directory update and releases clusters reserved past
  the resulting end of the file. For an overwrite the old end still
  counts. A second failure in the FAT update can prevent reclamation:
  the clusters are then lost until a disk check, but no file leads to
  them.
  See [partial append](../BENCH.md#h02b-partial-append-and-reserved-clusters).
- Our choice: before the first change of a file since its directory
  entry was last written, its directory sector is read and held. If it
  cannot be read, the write, truncation or time change fails with nothing
  changed. The last close then needs no read and cannot lose the length.
- A FAT sector that cannot be read is not the end of a chain: growing or
  cutting the file fails. The first copy of the FAT is changed last, so
  a failure at another copy leaves the chain as it was. A chain is
  unlinked before it is freed.
- INT 21h AH=68h and `ifs_commit` report failures too, and
  FlushFileBuffers passes them on. "Invalid function" from a redirected
  drive or a provider without a commit counts as success.
- A volume lock is refused with error 5 while a change of its disk
  cannot be written.
- A path that names a DOS device answers 100h (our choice): DOS's.
- A drive that is not (or no longer: locked) served answers 0Fh, and
  KERNEL32 asks DOS from then on.
- The kernel's handles belong to the DPMI client; when it ends they are
  closed and everything is written out.
- KERNEL32 (our choice): it builds the full path from the process's
  current directory; a relative path on a drive other than the current
  one, a UNC name, or a name too long goes to DOS as before. Reads and
  writes go straight between the program's buffer and the cache, 32 KiB
  per kernel call (interrupts wait while one runs). The module loader
  reads executables and DLLs the same way.
- The kernel takes a buffer only from a program's own memory and answers
  998 for another, with ECX = 0. The frame buffer is mapped among the kernel's
  addresses, so for a buffer from C0000000h on that the program can touch, `ReadFile` and `WriteFile`
  use a piece of the process heap in between (our choice). On Windows 98 SE both calls work on a locked surface in
  video memory (100 to 100,480 bytes, CIRRUSMM.DRV). [Worms Armageddon](../GAMES.md#the-city-of-worms-armageddon) reads a background so.
- GetDriveType says
  DRIVE_FIXED for these drives and DRIVE_REMOVABLE for a USB disk that
  says it is one; GetDiskFreeSpace reports at most 2 GB,
  as Windows 98 does.

## 9. Switching it off

`SET W98RW_DISK=BIOS` before `W98RW` leaves every disk with DOS and the
BIOS. The kernel skips USB controller setup too. Otherwise BIOS access
to a USB boot disk would stop before a replacement INT 13h handler
could be installed.

## 10. Waiting for the disk without stopping the others

The kernel has one stack, so a call that waits for the drive inside it
holds every thread and VM until the data is there: a program reading a
file stopped the sound, the mouse and the DOS windows for as long as the
drive took. Since this step (`kio.c`), a read that misses the cache gives
its caller up instead, and the call is made again when the data is in.
Our own design; Windows 98 does it with blocking threads in ring 0,
which we do not have.

**Which calls.** Only calls that can be made a second time with nothing
changed by the first, from a caller that may be switched out there:

| Caller | Calls | Given up |
|---|---|---|
| A Win32 thread, through KERNEL32, when the API was called from below the shared arena (the program's own code and its per-process DLLs, where the timer may switch threads anyway) | `ReadFile`, `_lread`, `_hread` (423h), `CreateFile` without a new long name and `_lopen` (421h), the same opens and reads in `CopyFileA`, `GetFileAttributes` (428h EBX 0), `FindFirstFile`, `FindNextFile` (42Ah, 42Bh) on the kernel's FAT drives and on CDs (423h through IFSMgr, our ISO 9660 driver) | the thread: another thread runs |
| A Win32 thread's page fault in the program's own code (same range, interrupts on) | a page of the swap file, a page of a file (SWAP.md) | the thread |
| A DOS VM in V86 mode | the redirector: open, create, extended open, get attributes, change directory, find first and next, read (INT 2Fh 1105h, 110Fh, 1116h, 1117h, 112Eh, 111Bh, 111Ch, 1108h; also on CDs); MSCDEX absolute reads (1508h) and READ LONG device requests (1510h). Also commit, write, the last close of a file on a removable disk and the disk reset (1107h, 1109h, 1106h, 1120h; below) | the whole VM: another VM runs |

KERNEL32 asks for it with bit 16 of EAX (KIO_MAYWAIT) on the vendor call;
calls the system DLLs make for themselves never do, since another thread
must not find their state half changed. The module loader's reads never
do either (see below for what comes before them). Each public entry checks its own caller and passes this bit
to the common open or read routine. A file copy keeps its handles and
buffer private to the call. Only the opens and reads can yield on a
cache miss. Writes and commits of `WriteFile`, `_lwrite`, `_hwrite` and
`FlushFileBuffers` wait in ways of their own (below).
A thread that cannot be switched (none other ready) gives up
the whole VM when another VM can run.

**Before a module is loaded** (our choice, `pe_ahead` in `pe.c`).
LoadLibrary called from the program's own code, and a new process before it
loads its program, first bring what the loader is about to read
into the cache: the headers, the import, address and export tables, the
entry point's pages of a DLL in the shared arena, and up to 256 KiB
of an image that will be relocated. The same goes for the DLLs it imports that are
not loaded yet, four levels deep. These reads (428h EBX = 6) may give the
thread up. The thread holds no loader lock, handle, module or buffer
then, only its stack, so it can be ended there. The load looks at everything again
afterwards and finds the data in the cache. Nothing of this is done

- while the loader's lock is held (a LoadLibrary in a DllMain), or for a
  module that is loaded already;
- for a caller in the shared arena: the system DLLs and the Win16 host, so a
  16-bit LoadLibrary never waits this way;
- for imports, when the file's headers and tables were all in the cache, and
  for a name looked at within the last second: repeated loads and starts
  must not pay for it.

An image on a CD is not paged like one on a disk: the loader reads its
[sections up to 256 KiB](../SWAP.md#pages-from-a-cd-rom) at once, or all of it when none is larger or it is relocated. So
these come into the cache too, up to three quarters of the cache's own size (our choice). What does not fit the loader
reads as before. How the blocks get there: [isofs.md](isofs.md#reading-ahead-for-the-loader).

**Before a system DLL reads a file for the program** (our choice, `w32/lib/ahead.h`).
Some calls read a file inside a DLL: the profile functions, LoadImage with LR_LOADFROMFILE,
ExtractIcon, SHGetFileInfo, the version functions, PlaySound. When the
program's own code made the call, the DLL first asks KERNEL32 (`W98RW_FileAhead`)
for the part it is about to read, at most 256 KiB, while it holds and has changed nothing. CoCreateInstance and
CoGetClassObject do the same for a server's DLL that is not registered as running (`W98RW_LoadAhead`, the reads
of `pe_ahead`). Afterwards the call goes on as ever and looks at everything itself. PlaySound
stops a sound again that another thread started meanwhile.

**The first instruction of a DLL's function** (our choice, `leads_to` in `threads.inc`). A page of
a shared DLL that is not in memory is read at the fault, and the thread
cannot be switched inside a DLL. But at the first instruction of a function that the program's own
code has just called, nothing in the DLL has happened yet. The kernel knows it by the return address on
the stack, which is in the program's own range, and by the CALL before it, which must lead to the
address of the fault (directly, or through the program's import table or a register). Then the thread waits as for a page of its own. With the page
come the 16 KiB before it, where the functions that this one calls mostly lie.

**Before a process ends** (our choice, `end_ahead` in `proc.c`).
ExitProcess and TerminateProcess called from the program's own code, the return from
its entry point and the exit of its last thread first bring in
the code that the shared DLLs run for every process that ends (vendor API
326h: two pages from each DLL's export for it). The thread
may be given up for these reads. It holds nothing then and
may be ended there. The DLLs keep that code together (`PROCESS_END` in
`w32/lib/mini.h`), so it is one read for each of them.

**Before text is drawn** (our choice, `tt_ahead` in GDI32's `ttf.c`).
ExtTextOut, TextOut, GetTextExtentPoint and DrawText called from the program's
own code, and ShowWindow and CreateWindowEx for a title bar that is about to be drawn,
first bring in the blocks of the font file with the glyphs that are not made
yet (KERNEL32's `W98RW_FileAhead`, 428h EBX = 6). The list of blocks is on the
thread's stack and nothing else is held. The call looks up its DC or
window only afterwards. For a font that is not open yet W98TTF.DLL comes first, if it is not loaded, and then the tables that FreeType reads to
open a TrueType font (all but the outlines and the layout tables), in runs of 4 KiB blocks and within the
first 4 MiB of the file (`open_ahead`). The font is opened after that, from the cache.

**Free space** (42Ch) may wait too. The count of free clusters reads the
FAT 32 KiB at a time and goes on where the last miss stopped it.
Any change of a FAT meanwhile starts the count again.

**The probe.** Such a call first runs as a probe: the same code over the
cache, but a sector that is not cached is noted (with the sectors the
real call would read after it: the read-ahead of section 3) instead of
read, and the code sees a read error. Nothing is written or changed by a
probe. If nothing was missing, the call runs as before. A call whose
reads all come before its first change (a Win32 read, open, attributes,
search) is its own probe instead, so a call that finds everything cached
runs once, not twice: it reads in probe mode, and at the point where it
would start to change something (`kio_point`) it stops if a sector was
missing, else goes on for real; a search moves its place in the program's
block only then. Running every call twice cost 15 to 35 % on the cached
file rows of BENCH.md. Else:

1. The run noted is read in the background (by the drive's interrupt,
   section 2) into one of two slots of up to 64 KiB (a CD: one command
   of up to 31 blocks). A slot's memory is taken from the kernel heap for
   the run and given back once the slot is free again, so the kernel
   keeps none while no one waits (a 20 MiB machine counts every page).
   If both slots are full, one goes that its reader has had, else the
   older one. (It was always the first, and two threads that brought in
   pages took each other's reads.)
2. The caller's registers go back to the call (the vendor entry's
   `INT 30h`, the V86 stub of the INT 2Fh hook, the faulting
   instruction), and a thread of the same or another process runs (the
   ready one of the highest priority), or another VM. A thread waits as
   `CT_IOWAIT`, a VM with `io_wait`.
3. When any background request of the drive ends, the waiters may run
   again; at the drive's interrupt a waiting thread of the running one's
   priority or higher gets the CPU at once if the running one may be
   preempted there (as Windows raises a thread whose I/O completed);
   else at the next switch. KERNEL32's hint that a thread is alone
   (no other could run, so it rests the CPU instead of yielding) is
   cleared then too: else a thread of a higher priority that polls kept
   the CPU and the waiter never ran again.
4. The call is made again, probe first. A sector of the slot counts as
   cached for the probe: a run the cache would keep is put into it from
   the slot; a read past the cache (section 3) takes the slot's copy
   directly (`ata_rw` and `atapi_read` look at the slots before the
   drive).

If the drive answered its last four background reads within 2 ms each
(an emulator, a CF card), the
caller first waits up to 2 ms with the CPU on and the drive polled, as
section 2 waits: handing the CPU over and back would cost more than the
read, and in an emulator with a deterministic clock an idle VM's HLT jumps
to the next timer tick (the boot took 36 % longer without this). A drive
that took longer even once lately (a seek, a disk that answers in
bursts) is not waited for that way. If no one
else can run, the kernel waits for the background read with the CPU
halted, as it always waited. After six rounds (a fragmented file,
a cache too small for a call) the call is done the old way. A slot's
copy is dropped when any of its sectors is written, when DOS locks a
volume (section 7) and half a second after it was read (our choice). While
a caller waits for its read, the write-back of section 3 does not start
its next run from the interrupt (for at most 100 ms).

**Commits** (our choice, `bc_commit_step`, `commit`). `FlushFileBuffers`
called from the program's own code does not write anything itself. The
kernel notes the directory entry, starts the background write-back of section 3 and gives the
caller up until a request ends. Then the call is made again and
looks how far the write-back is. What it has to remember between two calls
is a number in the caller's ECX: the disk, the count of failed writes at the start, the
count of sorted lists or of FLUSH CACHE commands. So nothing is left behind
if the thread ends there.

- Every sector changed before the call is in the next sorted list or was
  written before. The commit ends with that list and a FLUSH CACHE that
  began after it, not with an empty cache: programs that go on
  writing cannot keep it waiting.
- A failed write or FLUSH CACHE of the disk since the start ends the wait. The kernel
  then writes everything the old way, which tries again at once, and
  returns that result. So the caller gets the error of the last attempt.
- The FLUSH CACHE a commit waits for goes before the next run.
- The old way is also taken for a disk that failed within the last second,
  a disk on a polled channel, a commit of all disks at once (handle 0) and a call from a system DLL.
- If another thread closes the handle while the caller waits, the commit goes on as
  long as nothing else got the number. If a new file did, it returns error 6. The write-back
  goes on by itself in both cases, so the data gets to the disk.
- A DOS program's commit (INT 21h AH=68h) waits in the same way, with the number
  in the VM's structure, since its registers belong to DOS. A disk reset
  (AH=0Dh) first waits for the round that writes what is changed on all ATA disks. The flush
  that follows finds little left.

**Disks that cannot work in the background** (our choice, `bc_parts_step`, `commit_parts`). A USB disk and a
disk of IOS's behind IFSMgr keep the kernel until a request is done. A commit on one of them writes in
parts: 32 sectors, and more until 10 ms are over. Then another thread or VM
runs, and the call is made again. If no other can run, it goes on with 128 sectors at a time. The number that it
keeps holds the disk, the lists and the failures at the start, so the end and the errors are as above. The drive's own flush comes last.

- A file of our FAT FSD is written in parts first. Then the FSD gets its commit through IFSMgr and has little left to do.
  Another file system driver, as Windows 98's own VFAT.VXD, does all of it inside its code, on [a stack of its own](ifsmgr.md#11-a-drivers-calls-on-a-stack-of-their-own).
- The last close of a written file on a removable disk writes it out. `CloseHandle`, `_lclose` and
  `CopyFile` from the program's own code have that done in parts before the close (42Dh with EDX = 1), while the handle is
  open. The close then decides about errors, as ever. The hint page (31Ch) says whether there is any such file, so other closes cost nothing more.
  A DOS program's close does the same inside the redirector's call.

**Writes that need room** (`room_wait`; from DOS programs too, which keep the rounds in the VM's structure). When half of the cache and the
memory it may borrow wait to be written, a writer writes about as much as it wrote (section 3). `WriteFile`
from the program's own code instead waits at the start of the call, before
anything is changed, until the background write-back has made room and an
eighth more (at most 512 KiB), so that a program that reads and writes in
turn does not wait for every part. The
call is only made again while it has done nothing, so nothing is
written twice. It keeps the handle's generation in EDI, and a handle that was closed and
given out again returns error 6. After 32 rounds it goes the old way. EDX
tells KERNEL32 how the caller waited: 1, the others ran meanwhile, so they need no
turn after the call; 0, they stood still (a drive so quick that the kernel waited
for it, or nobody could run), and another thread runs after the call.

**Before a write, a truncation and a delete** (our choice, `write_ahead`, `entry_ahead`). These change the FAT and
the directory as they go, so they cannot be made again half way. `WriteFile` from the program's own code first
looks at the sectors that it will read: the directory entry's, the FAT's for the clusters there are and for those to be
added, and the first and last sector of the data if they are written in part. `DeleteFile` and an open that empties
the file look at the chain that will be freed. The look changes nothing, so it is a probe as below. A write that goes on at the end of a file
whose FAT sector is cached, or into clusters already known, skips it (`write_cached`). The call made again
belongs to the same open of the file: it carries the handle's generation in EDI as described above, from the first wait on.

A write past the cache (section 3) stays synchronous, 32 KiB at a
time: the program's buffer must not change under the drive, and a
copy would cost a PIO drive more than the wait gives. A write next to a
computing thread does not take this way (section 3).

**A buffer in the swap file** (`mm_user_wait`). `ReadFile` and `WriteFile` from the
program's own code first bring in the pages of the buffer that are in the swap file or in a
file, up to 16 pages in one read, while the others run. Nothing of the call is done by then,
so it is made again afterwards.

**Between the parts of a long `WriteFile`** (32 KiB each) KERNEL32 lets
the others run when 10 ms have gone by since they last ran, be it after the
last pass or while a part waited for room. A pass gives a busy thread a whole time slice,
which ends at a timer tick: 20 to 55 ms, for a part that takes 9 on a PIO disk. With a
pass after every part, 5 MB next to a busy thread took 10 s on 20 MiB before
the cache borrowed memory, and on 8 MiB after that.

**Memory the cache has borrowed** (section 3). A program that wants more
than is free waits until its changes are on the disk. `VirtualAlloc`,
the heap calls, mappings and `CreateThread`, called from the program's own code, ask for it first (vendor API
32Ah: ECX bytes wanted, on return 1 if there is more to do). GDI32, DDRAW and MSVCRT do so for bitmaps, surfaces and `malloc` (`room_ahead`). In one piece the others stood still for up to 4.4 s.

- With KIO_MAYWAIT the caller is given up while the background write-back takes what is in the last
  borrowed pages (`bc_room`). These go before the rest of its round, whose list stays as it is, since only the
  last pages can be given back. The call is then made again. Its EBX, 0 at first, counts the rounds, because another
  program may fill the cache as fast: after 64 the old way finishes it (our choice).
- Without KIO_MAYWAIT, or when the write-back cannot work (a USB disk), a call writes 64 KiB and returns 1, and KERNEL32
  lets the others run after 40 ms.
- KERNEL32 asks for blocks of 64 KiB or more. On the kernel's hint page (31Ch) `lent` tells when it has to for smaller ones:
  bit 0, the cache has borrowed memory (then from 4 KiB on), bit 1, the memory is nearly promised and there is no swap
  file yet, or one that may grow (then for any, since a heap may grow).
- If there is not enough memory even then, the same call [makes the swap file](../SWAP.md#when) or [grows it](../SWAP.md#growing), a part at a time.
- A page fault that finds few free frames waits in the same way, if the thread may be given up.

**Reads of the system DLLs** are asked for ahead (`w32/lib/ahead.h`): an exported function that the program's own code
has called, before it holds or changes anything, names the parts of files it will need, and others run while they
come. The function then does its work as always and finds them in the cache. So a wrong guess costs time only.

- `CreateProcess`, `WinExec` and `LoadModule`: the directory entry and the headers of the program, along the search order, PATH included (`program_ahead`).
- WINMM and DSOUND, at the first call: the driver DLL of each sound card, one after the other until one finds its card
  (`card_ahead`). The search for the card also goes card by card, and others run between two of them.
- `CreateWindowEx` with a caption and `SetWindowText`: the glyphs of the title font. A composite glyph's parts
  come with it (`W98TT_Ahead`): in the Liberation fonts many Cyrillic letters are composites of Latin ones. The first
  such window also brings in the code that paints the frame (`frame_ahead`). USER32 and GDI32 keep it together (`FRAME_CODE` in `w32/lib/mini.h`), so its
  place and size do not matter.
- `TextOut` and `ExtTextOut`, once: GDI32's code for text drawn pixel by pixel (`PIXEL_TEXT` in `draw.c`).

An interrupt that wakes a waiter while the running thread is inside a system
DLL cannot switch there. The kernel tries again at the next timer tick.

`SET W98RW_DISKWAIT=OFF` (or the setting `DISKWAIT`) makes every call
wait inside the kernel again. The kernel's log says once of each kind
when a page, a file call or a VM first waited this way (`kio:`).

## 11. Diskettes

`kernel/fdc.c` drives the PC's own diskette controller, and `A:` and `B:`
are volumes of the kernel like a USB disk's: the same cache, FAT code,
redirector and vendor calls, so their files have long names and all three
times, for Win32, Win16 and DOS programs. Sources: the data sheets of the
NEC 765A and the Intel 82077AA (commands, status registers, the change line at 3F7h),
the 8237 DMA controller's, Ralf Brown's Interrupt List (CMOS 10h, the BIOS
data area, INT 13h), and Windows 98 SE watched with the probes below.

**The driver.** IRQ 6, DMA channel 2 with a buffer below 16 MiB, formats of 160 KB
to 2.88 MB found by the drive's type and the boot sector. One request at a
time moves on by interrupts and the clock, a miss gives the caller up
(section 10) and nobody waits for the motor. A failed command is tried up to
six times, with a recalibration, after which a read gives error 30 (as on SE).
The drives stay with DOS and the BIOS, with names of 8.3 characters, where
the controller does not answer three resets (log: `the controller does not
answer`), a boot CD's image is `A:`, a VxD has IRQ 6, or with
`SET W98RW_FLOPPY=OFF` (setting `FLOPPY`).

**The disk in the drive.** The change line is looked at before every
command. Once it said "changed" only sector 0 can be read until the kernel
has compared the boot sector and what the cache knows of the first track:
the same disk goes on with its open files, another one is mounted anew, and
nothing meant for the old one reaches it. An empty drive gives error 21.

**Writing.** A Win32 write to a removable disk waits for its transfer.
On a diskette the background writer sends data before the FAT and directory.
While it runs, another thread can run. On resuming 424h, EDI identifies
the pending commit and the open handle, ECX holds the byte count and EDX
the commit state. The kernel finishes the commit without repeating the
write. DOS writes, mkdir, delete and rename also wait for the disk. This
costs more on small writes. A fixed disk keeps its usual write-back.

A handle can be the first use of the drive after a change. While another
disk is in, reads and writes return error 21 with zero bytes transferred.
On return, the kernel checks the device, partition, boot sector and file
entry (slot, alias, attributes, first cluster, size and times) before
reusing the handle. It forgets the old cluster runs. This cannot distinguish
exact copies. It never replays the old disk's cache onto a new mount.

Removing a disk during an unfinished transfer can still damage it. The
kernel looks for a missing diskette every 3 s for a minute, then at every
use of the drive. If a different disk replaces it, the log counts remaining
unwritten sectors and handles with lost changes stay detached.

**Write protection** as on SE: a file can be opened for writing, only the
write gives error 19, as do creating, truncating and renaming; setting a
time succeeds and does nothing. KERNEL32 turns it into 5 for `DeleteFile`,
`SetFileAttributes` and `CreateDirectory`, and an empty drive's error 21
into 5 for these, `MoveFile` and `CopyFile`.

**The BIOS and DOS programs.** INT 13h for the drives goes to the BIOS, for
formatting, copy protection and other formats: changes are written first,
the controller is lent for the call, and the disk is looked at again after
a write. INT 25h and 26h go through the cache; INT 26h needs no lock while no file is
open. Generic IOCTL (AX=440Dh) and AH=32h are answered by DOS. A
program that programs the controller itself gets it until it has left the ports
alone for a second.

**Tests.** `scripts/volswap.sh` has two cases for `A:`. `floppy-kfs` is
[VOLSWAP](../../tools/volswap/volswap.c): disks changed and taken out with
files closed and open. [The checker](../../scripts/volswap.py) runs `fsck.fat`
on both images and compares file contents, including `A-OPEN.TXT` (20,000
bytes before removal and 100 after return) and `A-LATE.TXT` (20,000 bytes
closed with B in the drive). [Run all three cases](../PLAN.md#removable-disks-first).
`floppy-names` is
[FLOPPRB](../../tools/flopprb/flopprb.c): files with long names that Linux
wrote, names, aliases, a full disk, a protected and an empty drive; its 158
lines must be those of Windows 98 SE (`tools/flopprb/se.txt`), and Linux reads
the disk back. [FDDOS](../../tests/fddos.asm), in the `ifs` run, uses long names
from DOS next to INT 13h, 25h and 26h and formats a track.

86Box ran VOLSWAP, FLOPPRB and FDDOS with a controller that takes real
time, on a 486 and a Pentium board.

**Against Windows 98 SE** (QEMU, SE on 27 December 2026, win98rw disk changes retested on 28 December)

| | Windows 98 SE | win98rw |
|---|---|---|
| Names, aliases, listings, free space, error codes of FLOPPRB | | the same |
| A disk changed within seconds after a write | blue screen asks for the old disk until it is back | the successful write is already on the disk |
| Files open on `A` while `B` is in | writes succeed and may wait for `A`; after Esc on the blue screen `A` had a file longer than its clusters | writes and reads fail with error 21, `A` stays whole |
| `A` back after `B` was in | its open files go on | the same for matching files |
| A root directory changed by INT 13h AH=03h without a lock | DOS shows the old names | DOS shows the new names |
| FDDOS otherwise | | the same |
| `FLOPPRB /B`: a file with two sectors that cannot be read (86Box, an ImageDisk file) | the other sectors are read, error 30, 17.8 s | the same, 6.4 s |
