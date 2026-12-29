# The setup medium

`build/setup.iso` installs win98rw on a hard disk or a memory card that is
already in the computer. It is for a machine whose disk cannot be taken
out and written elsewhere, or whose disk holds other files. The usual way
stays the [system disk](testing/boot.md#the-system-disk), written to a CF
or SD card as a whole, with no install step.

    make setup                    # build/setup.iso, with build/system.img
    make setup DRIVERPACK=1       # with the driver pack (do not publish it)

`make images` builds it too. CI has it in the `win98rw-system*` artifacts
and **Release images** publishes it as `win98rw-<cpu>-<commit>-setup.iso`
([Disks and boot](testing/boot.md#images)). It takes the options of
`make system` and the CPU build of `CPU=`.

## What it needs

- A primary partition, already made and formatted with FAT16 or FAT32,
  with about 20 MiB free (more with the driver pack; Setup counts it) and
  no other Windows on it. Setup does not create, resize or format
  partitions. For an empty disk use FDISK and FORMAT from a DOS or
  Windows 98 startup disk, or a partition program on another computer.
- A BIOS that starts from a CD (El Torito) or from a USB stick. Many 486
  boards and old laptops cannot: write `system.img` to the card or disk on
  another computer instead.

## Making the medium

Burn `setup.iso` to a CD as an image. For a USB stick or a memory card,
write the same file to it as it is: Win32 Disk Imager, Rufus with "DD
image", or `sudo dd if=setup.iso of=/dev/sdX bs=1M conv=fsync`. The whole
stick is overwritten.

## Installing

Start the computer from the medium. Setup shows one page after another;
Enter goes on, F3 leaves. Up to the last question it only reads.

1. **Where to install.** Primary partitions on the disks Setup can
   read, with what is on them. Those that cannot be used say why. The
   arrow keys follow the selection across pages.
2. **What will change: files.** How many files are new, the same, or
   there with other contents. L lists the ones that will be replaced.
3. **What will change: starting the computer.** The boot sector of the
   partition, the active partition and the master boot record. The boot
   record is replaced only when it has no code of its own; M changes that
   choice, for example when a boot manager starts another system.
4. **Drivers**, only when the medium has the [driver pack](DRIVERPACK.md):
   whether to find and install drivers at the first start.
5. **Ready to install.** Typing YES starts the copy.

Then take the medium out and press Enter. The first start makes the
folders with long names (Start Menu, My Documents, Program Files), looks for drivers if
that was chosen (`DRVINST /F /A`, then one more restart), and the desktop
follows.

## What it does to the disk

- Files of the partition that win98rw does not have stay as they are.
- A file in the way is moved with its folder to `\W98RWOLD.nnn`.
  Setup uses the first free number from `000` to `999`. Write down the
  folder shown by Setup for this installation. It also keeps a previous
  `WINDOWS\SETUP.1ST` there before writing the new first-start instructions.
  A previous DOS installation keeps its files but no longer starts.
- `BOOT.BIN` and `MBR.BIN` in the same folder are the old boot sector of
  the partition and the old master boot record.
- The partition table changes only in the active flag, the master boot
  record only in its code; the disk signature stays. Other partitions are
  not touched.
- Setup checks the source data against its CRC-32 while copying.
  It writes the boot sectors last and reads each back. On failure it
  tries to undo the changes. It reports incomplete file rollback and
  unsuccessful restoration of either sector separately. Empty folders
  and the backup copies of the sectors can remain on disk.

Installing over an existing win98rw replaces its files, the registry and
the settings included; the old ones are in the `W98RWOLD.nnn` folder. It is
not an update that keeps settings.

To return to the previous installation, start from a separate DOS disk.
Check the target disk, partition and partition layout against the backup
from that installation. Use the `W98RWOLD.nnn` folder you recorded.
`.000` can belong to an earlier installation. Restore the saved files to
their original paths. `BOOT.BIN` and `MBR.BIN` are sector images. Only
restore them with a disk editor if you have verified that they belong to
this disk and its current layout. Restoring an old MBR also replaces the
partition table. If Setup reported a failed restore, check the disk from
the separate medium before booting it.

## Limits

- Setup scans up to eight readable BIOS disks, including the setup
  medium. It skips the medium and disks without the MBR signature.
  There are up to four primary entries per disk. A warning appears
  when more disks remain to scan.
- No partitioning, formatting, choice of components or update that keeps
  the settings.
- Setup refuses partitions with a `WINDOWS` folder that is not win98rw's,
  extended and logical partitions, FAT12, and other file systems.
- The BIOS starts the first disk. Setup warns when the partition chosen
  is on another one.
- A BIOS with a virus check for boot sectors can stop the write, or ask.
  Turn it off for the installation if Setup says that a boot sector
  cannot be written.
- FreeDOS reads the disks through the BIOS, so on one without the INT 13h
  extensions the partition has to lie in the first 504 MiB (up to 8 GiB
  with translation).

## How it works

The medium is a hard disk image, `SETUP.IMG`, with one active FAT16
partition that starts FreeDOS and `SETUP.EXE`
([tools/setup/setup.c](../tools/setup/setup.c)). The win98rw kernel is not
started, so every disk is reached through its BIOS. On `C:` of the medium:

| Path | Contents |
|---|---|
| `C:\SETUP` | `SETUP.EXE`, `MBR.BIN`, `FAT16.BIN`, `FAT32LBA.BIN`, `FAT32CHS.BIN` and `SETUP.LST`: `D` a folder, `L` a folder with a long name, `F` a file with size and CRC-32 |
| `C:\FILES` | the files of `system.img`, with `SETUP.EXE` in `WINDOWS` and a line in `AUTOEXEC.BAT` that runs `SETUP /F` while `C:\WINDOWS\SETUP.1ST` exists |

`scripts/mksetup.sh` makes it from `system.img`, `scripts/mkiso.py --boot`
puts it into the ISO:

- From a CD the BIOS starts the image as an emulated hard disk (El Torito
  media type 4) and shows it as drive 80h.
- The first sector of the ISO is the image's boot record with the
  partition entry moved to where the image lies in the ISO. So the same
  file on a USB stick is a disk with one partition.
- `SETUPMBR.BIN` ([loader/mbr.asm](../loader/mbr.asm) with `-DSETUP`) reads
  the boot sector by CHS and once more with the INT 13h extensions. When
  the two differ it hides the extensions of drive 80h: the Award BIOS of
  the ASUS TX97 answers them for the emulated disk without its data.

DOS drive letters are matched to partitions by the BIOS unit and the start
sector in FreeDOS's drive tables (INT 2Fh AX=0803h).

Setup restarts the computer through the reset register of a PCI chipset
(port CF9h) and, without a PCI BIOS, the keyboard controller. The second
one stopped the SL-56A5's BIOS with an invalid opcode after a start from CD.

## Tests

    make check-setup

The [host test](../tests/host/rollbacktest.c) uses the installer's
[partition list](../tools/setup/choose.inc) and [rollback code](../tools/setup/files.inc).
It checks the selected row and page while moving across 32 entries,
including a jump over unavailable partitions. A simulated disk refuses
a delete of either a new or a replaced file. The test checks that the
warning names the backup folder, failed restores leave the backup intact,
the first-start marker is restored, and neither sector backup changes.

    make test-setup

This runs the host check and boots a copy of the medium with `/T` in QEMU. `SETUP.EXE` then names its
pages on the debug port (E9h) and
[scripts/setuptest.py](../scripts/setuptest.py) presses the keys. The
group `system` of `make test` runs it as well.

| Scenario | What it checks |
|---|---|
| `again` | an empty FAT16 disk from CD, up to the desktop; then install again with a changed file and an old first-start marker, checking both backup folders |
| `fat32` | FAT32 with files of its own, from USB, a GRUB boot record replaced with M; the other two partitions stay the same byte for byte |
| `dos` | the second partition of a DOS disk: replaced files in `W98RWOLD.000`, a foreign boot record kept, the active partition changed |
| `refuse` | another Windows, NTFS, extended and unformatted partitions: nothing is offered or written |
| `full` | too little room: nothing is written |
| `ioerror` | a write error during the copy, restored files and unchanged sectors |
| `booterr`, `mbrerr` | persistent errors writing the boot sector or MBR, including the restore attempt. Verify the specific warning, both backups, both sectors, file rollback and removal or restoration of the first-start marker |

After each install the disk starts alone and has to reach the desktop.
`make setup SETUP_ARGS=/T` makes such a medium for trying by hand.

Checked by hand on 23.12.2026, 486 build:

| Machine | Result |
|---|---|
| QEMU, medium with the driver pack (`BASE`) | installed; the first start found and installed the driver for QEMU's VGA and restarted; the next start reached the desktop with it |
| 86Box Soltek SL-56A5 (Award, i430TX) | from CD to the desktop |
| 86Box ASUS TX97 (Award, i430TX) | from CD to the desktop |
| 86Box ASUS P3B-F (Award, i440BX), with ChipAwayVirus on | from CD to the desktop |
| 86Box ASUS PVI-486SP3 (Award, 1996) | the BIOS cannot start from a CD |

Real computers and USB sticks on real BIOSes have not been tried.
