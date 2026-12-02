# 86Box profiles

Profiles for the main laptops from `docs/HARDWARE.md`. 86Box does not
emulate the laptops themselves, so we picked desktop boards with the same
generation of processor and chipset and the closest available video and
sound cards. Device names were checked against the 86Box sources (master,
2026-11-29).

| Profile | Laptop | 86Box board | CPU | RAM | Video | Sound |
|---|---|---|---|---|---|---|
| `libretto-20ct.cfg` | Libretto 20CT | ASUS PVI-486SP3 (SiS 496, VLB) | AMD 486 DX4 75 | 20 MB | Cirrus GD5428 VLB | none |
| `libretto-70ct.cfg` | Libretto 70CT | ASUS TX97 (i430TX) | Mobile Pentium MMX 166 | 32 MB | C&T 69000 | Yamaha YMF719 (OPL3-SA3) |
| `vaio-c1x.cfg` | VAIO C1X | ASUS TX97 (i430TX) | Mobile Pentium MMX 266 | 64 MB | Cirrus GD5446 PCI | ESS ES1869 |
| `vaio-z505le.cfg` | VAIO Z505LE | ASUS P3B-F (i440BX) | Pentium II 450 | 64 MB | ATI Rage Pro | Sound Blaster Pro 2 |

## How a profile differs from the laptop

- **20CT:** 86Box has no CL-GD7548; the GD5428 is the closest Cirrus chip
  on VLB. Like the laptop it has no sound card: sound comes from the PC
  speaker (see TESTING.md, "PC speaker").
- **70CT:** no F65550, so the later C&T 69000 is used. The YMF711
  (OPL3-SA2) is replaced by the YMF719 (OPL3-SA3) from the same family.
- **C1X:** 86Box has no NeoMagic at all, so a plain Cirrus PCI is used.
  The ES1869 is the closest relative of the ES1879.
- **Z505LE:** 86Box has no Pentium III; the closest is a Pentium II 450 on
  an i440BX. The Rage Mobility M1 is built on the Rage Pro. There is no
  Yamaha DS-XG PCI sound, and its DOS compatibility mode is a Sound
  Blaster Pro, hence the SB Pro 2.
- **C1VP, C1MW, Flybook:** Crusoe is not emulated; these are tested on
  real hardware only.

## How to run

1. In the 86Box manager, create a new machine and close it without
   starting it.
2. Copy the `.cfg` you need into that machine's folder as `86box.cfg`.
3. Add `system.img` from the CI artifact as the hard disk (Settings →
   Storage → Hard disks → Add → Existing image, IDE channel 0:0, 63
   sectors, 16 heads, 243 cylinders) and boot: it starts straight into
   the desktop, as on a laptop with the image on a CF card
   ([TESTING.md](../docs/TESTING.md#the-system-disk)). The test floppies
   (`interactive.img`, `input.img`) are 2.88 MB: the profiles have a
   2.88 MB drive A:; if the BIOS setup still says 1.44 MB for A:, set it
   to 2.88 MB. Insert one through Media menu → floppy drive → Existing
   image.
4. 86Box asks for the board and video card ROM files if your ROM set does
   not have them.

If 86Box complains about a device, send the error text: device names
sometimes change between versions.
