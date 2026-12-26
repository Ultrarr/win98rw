# PC Card sockets and memory cards: specification

How the kernel finds a PCMCIA socket, sets up the card in it and makes a
CompactFlash or another ATA card a drive, at the start and while programs
run. Written for `kernel/pccard.c`, `kernel/pccard.h` and the "cards" part
of `kernel/ata.c`.

[Scope](#1-scope) · [Parts](#2-two-parts) · [Controller](#3-the-controller) ·
[Setting up a card](#4-setting-up-a-card) · [Its description](#5-the-cards-description) ·
[The disk](#6-the-disk) · [Sleep and restart](#7-sleep-and-restart) ·
[Checks](#8-checks) · [On a laptop](#9-on-a-laptop) · [Later](#10-what-could-follow)

Sources, all public: the Intel 82365SL PC Card Interface Controller data
sheet (the registers) and Cirrus Logic's CL-PD6722 data sheet (the same
registers on a later chip); the PCMCIA PC Card Standard, release 2.1 and
later (card detection, the reset, attribute memory, the tuples of the Card
Information Structure, the configuration registers, ATA cards); the
CompactFlash Association's CF+ and CompactFlash Specification and
SanDisk's CompactFlash product manual (the configurations of a CF card and
its register map); the ATA standards as in [disk.md](disk.md). No Microsoft
code is read. "Our choice" marks behaviour no source prescribes.

## 1. Scope

Done: 16-bit memory cards with an ATA interface (function "fixed disk"),
which are CompactFlash cards in a passive adapter, SD cards in an adapter
that shows them as an ATA disk, ATA flash cards and small hard disks, in up
to two sockets behind a controller with the 82365SL's registers at I/O
address 3E0h.

Not done, by decision (26 December 2026): the interface of Windows 98's
PCCARD.VXD, so its drivers for network cards and modems do not find a
card; CardBus; SRAM and linear flash cards, which are memory and not a
disk; controllers on other addresses or only on PCI.

## 2. Two parts

| Part | Knows | Does not know |
|---|---|---|
| `pccard.c` | the controller, card detection, power, the card's description, ports, the interrupt line | what the card is used for |
| the "cards" part of `ata.c` | an ATA disk behind a base port and a line, that comes and goes | how it got there |

`pccard.h` is what lies between them. A driver (`struct pccard_driver`)
names the function code it takes and the configuration it wants. The
socket code calls it: `attach` when the card is powered and configured
(it may answer "not yet"), `irq` when the card got a line, `out` the moment
the card is seen to be gone, `detach` until the driver has let go of it,
`quiet` before the machine sleeps. A driver for another kind of card, or
the interface of PCCARD.VXD, would be another entry in the table of
drivers.

## 3. The controller

An index port (3E0h) and a data port (3E1h). Registers 00h-3Fh belong to
socket A, 40h-7Fh to socket B.

| Register | Use |
|---|---|
| 00h | identification: bits 7:4 are 8h on a controller for memory and I/O cards, bits 3:0 its revision, not 0 |
| 01h | status: bits 3:2 both card detect pins (both set: a card is fully in), bit 5 the card is ready, bit 6 its power is on |
| 02h | power: bit 7 output enable, bit 6 no controller reset at a resume, bit 4 Vcc (5 V), bits 1:0 Vpp1 (1: as Vcc) |
| 03h | bits 3:0 the IRQ of the card, bit 5 an I/O card, bit 6 clear holds the card in reset |
| 04h | card status change, bit 3 the card detect pins changed; reading clears it |
| 05h | which of those are reported (bits 3:0), on which IRQ (bits 7:4, 0 none) |
| 06h | open windows: bits 4:0 memory, bits 7:6 I/O |
| 07h | I/O window control; for window 0 bit 1: the card's IOIS16# says how wide a port is |
| 08h-0Bh | I/O window 0: first and last port |
| 10h-15h | memory window 0: first page, last page (4 KiB pages; bits 7:6 of the high byte wait states), card address minus host address in pages (bit 6 of the high byte: attribute memory) |

A socket is there if register 00h fits and a window register keeps two
values written to it. An open bus gives FFh.

- **CardBus bridges** (PCI class 0607h) have these registers too. Their
  sockets also accept cards for 3.3 V and less, and only the bridge's own
  registers tell what a card needs; the kernel would give it 5 V. So with
  such a bridge the sockets are left alone unless `W98RW_PCCARD=ON`.
- **A card in use at the start** (its power is on and a window is open)
  belongs to the BIOS, which may run a floppy drive on a PC Card or have
  started from the card, or to a DOS driver. It is left alone until it is
  taken out; `ON` takes it.
- The sockets are looked at every 250 ms from the timer interrupt (our
  choice). The controller's own interrupt is not used: it would need a
  line of its own, and lines are short on these machines.

## 4. Setting up a card

Each step is one call from the timer; nothing waits.

1. The detect pins have not changed for 300 ms.
2. Vcc and Vpp1 at 5 V; 300 ms for the supply to rise.
3. Outputs on with the card in reset, 20 ms; reset released, 20 ms.
4. The card reports ready (5 s at most).
5. Its description is read ([below](#5-the-cards-description)). A driver is
   looked for by the function code.
6. 16 ports and a line are chosen, the socket is made an I/O socket, the
   configuration index with bit 6 (level interrupt) goes into the
   Configuration Option Register, and the I/O window opens.
7. The driver takes the card.

The times are longer than the standard's (our choice: worn contacts, old
cards). A card without a readable description, driver, free ports or a
"ready" loses its power and is left until it is taken out; the kernel log
says why.

**Ports**: 180h, 190h, 1A0h, 1B0h, 140h, 150h, 340h, 350h, the first
sixteen that nobody has in CONFIGMG and that read FFh (our choice).
**Line**: 11, 10, 9, 15, 3, the first that no serial port, PCI device,
CONFIGMG node, VxD, VM or other kernel driver has. 5 and 7 are left to
sound cards. At the start of the machine CONFIGMG does not know its
devices yet, so a card that is in then is polled until the first look
after it. Without a free line it stays polled. CONFIGMG treats the
controller's and the card's ports and the line as taken when it gives
resources to others.

**Taken out**: when a pin of the detect pair opens, or when a change was
reported and the card's Configuration Option Register no longer holds what
was written to it (another card came between two looks). `out` ends a
request that waits for the card; the socket loses its power; `detach` is
asked at every tick until the kernel is outside of disk requests.

## 5. The card's description

Attribute memory has one byte at every even address. It is read through
memory window 0, one page of 4 KiB between C8000h and EFFFFh. D0000h and up
are tried first (our choice). The page must read FFh throughout, and the
card must show there: a chipset may keep an area from the ISA bus. The
first page that works is kept. Upper memory blocks of DOS are linear
addresses of the VM ([ems.md](ems.md)), so they do not use up a page.

The Card Information Structure is a chain of tuples: code, length, that
many bytes. Used are:

| Tuple | What for |
|---|---|
| 15h VERS_1 | the names, for the log |
| 21h FUNCID | the function: 4 is a fixed disk |
| 1Ah CONFIG | where the Configuration Option Register is |
| 1Bh CFTABLE_ENTRY | the configurations |
| FFh | the end; also a tuple of length FFh is the last |

An entry of the table begins with its index (bit 6: its values are the
default for later ones; bit 7: an interface byte follows) and a byte of
what is described: power (up to three parameter lists, values of several
bytes joined by bit 7), timing (up to three such values), I/O space. The
I/O byte has the number of address lines decoded in bits 4:0, 16-bit
access in bit 6 and bit 7 when ranges follow. The configuration used is
the first with four lines and no ranges: 16 consecutive ports at an
address the host chooses. An ATA card without such an entry gets index 1,
which the CompactFlash specification gives that meaning.

Tuples behind links to other chains, and cards with several functions, are
not followed.

## 6. The disk

In 16 consecutive ports a card has the command block at +0 to +7 and the
alternate status and device control register at +0Eh. `ata.c` gives each
socket a channel next to the two legacy ones, so requests, the cache,
background reads and writes and lost interrupts work as described in
[disk.md](disk.md#2-ata-disks-atac). Differences:

- Only device 0. PIO without 32-bit accesses (the socket is a 16-bit
  bus), no DMA. READ/WRITE MULTIPLE with the block size of word 47 of the
  IDENTIFY data, set by the kernel.
- The disk gets the next number of `ata[]` after the fixed disks, at most
  four together. When it goes it has no sectors any more, and every
  request for it fails. The number is used again when no file of it is
  open.
- A status of FFh, or every 256th look at the drive, asks the socket
  whether the card is still in, and still the same. A request by
  interrupt asks each time it looks, because the status of another card
  put in at once can be anything. So a wait for a card that was pulled out
  ends within some tenths of a second, not after the drive's time-out and
  reset. A block of data read is asked about before it counts.
- Programs get `WM_DEVICECHANGE` for a drive that comes or goes, as for a
  SUBST drive ([subst.md](subst.md)). FM then shows the new list of
  drives, and a panel on a drive that is gone goes to `C:\`.
- Its FAT volumes get the first free drive letters, as those of USB disks
  do. A card that is in when the kernel starts gets its letter before the
  CD-ROM drives. `GetDriveType` says fixed: the medium cannot leave the
  drive, the whole drive leaves.
- Swap file, log file, DOS's drive parameter blocks and the DCBs of IOS
  are for the disks that stay.
- What was not written yet when a card is pulled out is lost, as on
  Windows 98. The cache writes changes out a second after they were made.
  There is no "stop the device" command yet.

## 7. Sleep and restart

Before an APM suspend the current request ends and the sockets lose their
power. After any wake each card that was in use is set up again before
programs run, with the same ports and line. If serial number, model and
size are the same the disk goes on, with its open files; otherwise it is
taken for another card. A card that kept its power and configuration
through a standby is not touched.

Before a restart the sockets are switched off, so that the BIOS and the
next start do not find a card in use.

## 8. Checks

`pcctest` (`make check-kernel`) runs `pccard.c` against a model of the
controller and of cards: [what it covers](../structure/tests.md#host-tests).
QEMU has no such controller, so the disk part is checked by hand in 86Box,
which has two compatible controllers and a CompactFlash card:
[testing/pccard.md](../testing/pccard.md).

## 9. On a laptop

Which chips the target machines have, from documentation only:

| Machine | Controller | Source |
|---|---|---|
| Libretto 70CT | answers as an 82365SL, revision A/B, two I/O windows; an ATA flash card and a CompactFlash card worked | [laptop survey of FreeBSD's PAO project](http://ftp.iij.ad.jp/pub/FreeBSD-jp/PAO/PAO-19990405/docs/LAPTOP_SURVEY/dtd/LTS), entries for the Libretto 30, 50, 60, 70 and 100 |
| Libretto 20CT | not named; the survey only says that a network card worked. The Libretto 30, its close relative, answers as an 82365SL | the same |
| VAIO C1X | not looked up; likely a CardBus bridge, as in other notebooks of 1998. `AUTO` then leaves it alone | |

The driver has not run on a real machine yet. The kernel log
(`C:\W98RW.LOG`) shows each step in lines that begin with `pccard:`,
`ata` and `kfs:`.

## 10. What could follow

- PCCARD.VXD's services on top of `pccard.c`, for the native drivers of
  other cards.
- CardBus bridges: the voltage from the bridge's own registers makes their
  sockets safe for the cards handled here.
- A command to write out and release a card before it is taken out.
