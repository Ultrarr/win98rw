# Memory cards in a PCMCIA socket

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send) · [Specification](../cleanroom/pccard.md)

QEMU has no PCMCIA controller. CI runs `pcctest` on a model
([host tests](../structure/tests.md#host-tests)); the disk part is
checked by hand.

## On a laptop

1. Start win98rw without the card. `C:\W98RW.LOG` must have the line
   `pccard: N sockets, controller XX`.
2. With the desktop on the screen push in a CompactFlash card in its
   PCMCIA adapter. Within two seconds a new drive letter appears in My
   Computer and in FM. The card needs a FAT partition; a card formatted by
   a camera or by Windows has one.
3. Copy a file to the card and back. Wait two seconds after the last
   write before you pull the card out: what is not written by then is lost.
   The letter goes away, and comes back with the card.
4. Start win98rw once with the card already in.
5. Close the lid or suspend with the card in, wake the laptop, open a file
   on the card.

Send `C:\W98RW.LOG` in any case. The lines that count begin with `pccard:`,
`ata` and `kfs:`. If the drive does not come:

| Line | Means |
|---|---|
| no `pccard:` line | no controller at port 3E0h, or `W98RW_PCCARD=OFF` ([SETTINGS.md](../SETTINGS.md)) |
| `a CardBus bridge: its sockets are left alone` | not tried, since the bridge may give the card a wrong voltage; `SET W98RW_PCCARD=ON` tries it anyway, at your own risk |
| `its card is in use already, left alone` | the BIOS or a DOS driver uses the card |
| `no free IRQ, polled` | the card works, but the processor waits for it |
| `function N` other than 4 | the card is not a disk |

## On 86Box

86Box 7.0 (built from its source, December 2026) has PCMCIA slots with a Cirrus CL-PD6722 or a Vadem
VG-469 and a CompactFlash card backed by a disk image. The scripts are in the
private `win98helpers`, `templates/cloud86box/pccard`: `mk.sh` makes a
disk that runs `CFCARD.EXE` and two cards, `run.sh` starts a 486 with 20 MB,
`hot.py` changes the cards while the program writes.

Results of 26 December 2026 (486DX4-75, 64 MiB cards, FAT16):

| Check | CL-PD6722 | VG-469 |
|---|---|---|
| Card in at the start: D:, IRQ 10; 4 MiB written and read back | 2.2 s and 1.7 s, no difference | the same |
| Card put in later | D: comes | D: comes |
| Card pulled out during writes, the other put in, 3 or 4 rounds | the program gets error 31 within 0.3 s, each card has its own files | the same |
| The other card in the place of the first at once, 3 to 5 rounds | the same; nothing of the first card's data reaches the second | not run |
| `fsck.fat` of both cards afterwards | clean | clean |

On the desktop (CL-PD6722) FM shows the drive a moment after the card
goes in. When it is pulled out the letter goes away and a panel that
showed the card goes to `C:\`.

### Cold boot on 29 December 2026

For [check 20](../PLAN.md#scheduled-runs) start a clean copy of the
[486 disk](https://github.com/Ultrarr/win98rw/actions/runs/52450847722)
at `c106fd35` on 86Box 7.0 build 11669. Use the [20CT
profile](../../86box/libretto-20ct.cfg) and CL-PD6722 with CompactFlash
in socket A from power-on. Attach a disposable 131040-sector image
with a FAT16 partition at sector 63. Use 2048-byte clusters. Put
1 MiB in `SEED.BIN` before boot.

The log reported two sockets, controller 83h, a SunDisk SDP in socket 0
(function 4), configuration 1, port 180h and IRQ 11. The kernel mounted
`ata1` as D: with 32672 clusters. The 486 build of the guest check read
the seed, wrote and flushed 4 MiB in 4390 ms, then read and compared it
in 5315 ms. It wrote a second 1 MiB file, exited with 0 and the shell
returned to DOS. The host then opened the image read-only and checked
all three files against independently generated SHA-256 digests. For
byte offset `i` the pattern is the low byte of
`7*i + 13*(i >> 9) + k`, with `k` equal to 1, 2 and 3 for `SEED.BIN`,
`NEW.BIN` and `OLD.BIN` respectively.

Build the helper and its startup code for 486. A first probe linked
with the local MinGW runtime stopped with C000001Dh before reporting
results. The repeat used a freestanding entry point and Win32 file
I/O for logging. This run covers a card present at boot. The hot-swap
checks above are from 26 December.
