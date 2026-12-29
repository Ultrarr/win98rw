# 86Box profiles

Profiles for the main laptops from [HARDWARE.md](../docs/HARDWARE.md). 86Box does not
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

- **20CT:** 86Box has no CL-GD7548; the general profile uses a GD5428 on
  VLB. Like the laptop it has no sound card: sound comes from the PC
  speaker ([TESTING.md](../docs/testing/sound.md#pc-speaker)).
- **70CT:** no F65550, so the later C&T 69000 is used. The YMF711
  (OPL3-SA2) is replaced by the YMF719 (OPL3-SA3) from the same family.
- **C1X:** 86Box has no NeoMagic at all, so the general profile uses a Cirrus PCI card.
  The ES1869 is the closest relative of the ES1879.
- **Z505LE:** 86Box has no Pentium III; the closest is a Pentium II 450 on
  an i440BX. The Rage Mobility M1 is built on the Rage Pro. There is no
  Yamaha DS-XG PCI sound, and its DOS compatibility mode is a Sound
  Blaster Pro, hence the SB Pro 2.
- **C1VP, C1MW, Flybook:** Crusoe is not emulated; these are tested on
  real hardware only.

See the [fresh disk checks](../docs/testing/boot.md#laptop-profiles-on-29-december-2026)
for the effective CPU and sound settings. Check the configuration saved
by the emulator. On build 9001 the TX97 limits the C1X to 233 MHz.
For 266 MHz use the SL-56A5 with a 4× multiplier. On build 11669 check
for the ES1869 PnP ROM and verify the selected wave device in the guest.

## ATI display profiles

The general Z505LE profile requires `mach64_ragepro`. The 6.0 build
9001 used below lacks Rage Pro, XL and LT Pro. Its Mach64 VT2 is
1002:5654 and cannot test the same drivers. Keep this installation
for the existing measurements. For ATI use a separate build with
the [devices](https://github.com/86Box/86Box/blob/master/src/video/vid_table.c)
and matching ROMs. Verify the PCI ID in the guest before testing.

We used [86Box build 11669](https://ci.86box.net/job/86Box/11669/)
with the following driver test profiles. Each has 64 MiB RAM and
no sound card. The table gives the resources observed on these
boots. Use the guest log to check what the BIOS assigned on yours.

| Profile | Board and CPU | ID | VRAM | BAR0 / I/O / BAR2 | IRQ |
|---|---|---|---:|---|---:|
| [Rage Pro AGP](ati/rage-pro-agp.cfg) | ASUS P3B-F, Pentium II 233 | 1002:4742 | 8 MiB | E2000000 / D800 / E1800000 | 11 |
| [Rage Pro PCI](ati/rage-pro-pci.cfg) | Soltek SL-56A5, Mobile Pentium MMX 266 | 1002:4750 | 4 MiB | E0000000 / 6800 / E1000000 | 10 |

Add a separate IDE disk per driver and save the BIOS settings
before unattended boots. Both profiles used existing board NVR
settings. A fresh P3B-F configuration did not reach DOS in the
first trial. See the [driver probes](../docs/testing/rage-pro.md)
for Windows 98 SE and BASE results on win98rw. Both driver packages
also have Windows 98 SE controls on
[PCI](../docs/testing/rage-pro.md#windows-98-se-control-on-rage-pro-pci) and
[AGP](../docs/testing/rage-pro.md#windows-98-se-control-on-rage-pro-agp).
Use [DISPCHK](../docs/testing/display.md#desktop-mode-and-readback-on-both-systems)
to check the mode and read back the colours. For the [NFS II SE
comparison](../docs/BENCH.md#nfs-ii-se-on-the-86box-rage-pro-pci)
on PCI, start ATIR3 at 8 bpp to let it take back the primary after
the 16-bit menu. A 16-bit ATIR3 desktop leaves the race on VBE.

On Rage Pro PCI with full BASE, use a fresh boot for each independent
win98rw display test on build 11669. The [second W32RUN](../docs/testing/rage-pro.md#reopening-the-rage-pro-desktop)
can stall after the first returns to text mode. ATIR3 passes the
same pair. Keep any modified emulator separate from the stock results.

For [Jazz Jackrabbit 2](../docs/GAMES.md#jazz-jackrabbit-2-on-rage-pro-pci)
with DDHAL, start the PCI profile at 640×480×8. The complete ATIR3
and BASE installations both reach Dungeon Dilemma. Keep the
[2D test disk](../docs/testing/rage-pro.md#ati-base-2d-control) as a separate
BASE control. The 2D test still uses the original Win16
driver, mini-VDD and ATID32AE.DLL.

For the other two BASE runs we changed just `gfxcard` in copies of
these profiles and installed each package on a clean disk. Use
`mach64_ragexl_pci` (1002:4752) on the Soltek board and
`mach64_ragelt_agp` (1002:4C42) on the P3B-F.
See [driver selection](../docs/DRIVERPACK.md#ati-display-drivers)
and the [ID and driver table](../docs/ATI.md) for the other ATI devices.
None of these is a Mobility M1. Use QEMU for the desktop RV100.

## NFS II SE profiles for 86Box 6.0 build 9001

Use the files in [nfs2/](nfs2/) for silent software-rendering tests.
They keep the general-purpose profiles above available for other games.

| Profile | Board | CPU (MHz) | RAM (MiB) | Laptop video | Emulated video |
|---|---|---|---|---|---|
| [20CT](nfs2/libretto-20ct.cfg) | ASUS PVI-486SP3C | Am486DX4 75 | 20 | Cirrus GD7548 | Cirrus GD5429 VLB, 1 MiB |
| [20CT with S3](nfs2/libretto-20ct-s3.cfg) | ASUS PVI-486SP3C | Am486DX4 75 | 20 | Cirrus GD7548 | S3 Trio64V2/DX PCI, 2 MiB |
| [70CT stock](nfs2/libretto-70ct-120.cfg) | Soltek SL-56A5 | Mobile Pentium MMX 120 | 32 | C&T F65550 | C&T 69000 PCI |
| [70CT faster CPU](nfs2/libretto-70ct-166.cfg) | Soltek SL-56A5 | Mobile Pentium MMX 166 | 32 | C&T F65550 | C&T 69000 PCI |
| [70CT onboard video](nfs2/libretto-70ct-nupro.cfg) | NuPRO-592 | Mobile Pentium MMX 166 | 32 | C&T F65550 | onboard C&T 69000 |
| [C1X](nfs2/vaio-c1x.cfg) | Soltek SL-56A5 | Mobile Pentium MMX 266 | 64 | NeoMagic NM2200 | S3 Trio64V2/DX PCI, 2 MiB |

86Box lacks all three laptop video chips. The Cirrus preserves the VLB
interface. The C&T preserves the HiQV family but uses PCI. The S3 is a
PCI stand-in and cannot validate the NeoMagic driver. Compare the two
Soltek 70CT profiles to keep the board and GPU fixed
([E04 results](../docs/testing/chips.md); 86Box master after 0d6c6389
needs a [fix](../docs/testing/chips.md#86box-master-and-the-69000) for the 69000). The 120 MHz setup
uses a 60 MHz bus and a 2x multiplier. The NuPRO model requires a 66 MHz bus.

Follow the disk setup below using a separate copy per VM. Use the 486
build on the 20CT and the PMMX build on the other machines. Save the
BIOS defaults on first boot and check IDE detection. On the 486, use a
CHS-compatible FAT16 disk with at most 1024 cylinders, 16 heads and
63 sectors per track. FreeDOS rejected the 1.2 GB LBA disk on this BIOS.

Use **20CT** for the Cirrus VLB run and **20CT with S3** as a linear
framebuffer control. The GD5429 ROM exposes VBE 1.2 with a 64 KiB
window at A0000h and 4 KiB steps. Older GDI32 builds discarded these
modes and NFS II SE showed a black screen. With the banked driver,
check the desktop, intro, main menu and race on the same disk. Use a
counter that runs on a 486 without RDTSC.

Disable game audio and set `W98RW_PCSPK=0` and `W98RW_VIDEO=640x480x16`
before starting win98rw. In our runs the intro used 16 bpp but the race
switched to 640x480x8. Count successful primary-surface Unlock calls per
guest second in the race. This does not measure distinct displayed frames.

For the [GD5429 comparison](../docs/BENCH.md#nfs-ii-se-on-the-86box-gd5429)
install the Windows 98 SE driver on a copy as described in
[TESTING.md](../docs/testing/display.md#the-desktop-on-the-windows-98-driver).
Start the kernel once with `CIRRUS.VXD` in both runs. Leave
`W98RW_DISPLAY` unset for the VBE control. Set it to
`C:\DRV\CIRRUSMM.DRV` before W32RUN for the driver run. To reproduce
the 8-bit driver desktop in #280, set `W98RW_VIDEO=640x480x8` before
starting W98RW and `W98RW_VIDEO=640x480x16` after it, before W32RUN.
The VDD now honours the initial request for 16 bpp too. Verify the
race's primary Lock address against the VFlatD base in that boot's
`W98RW.LOG`. The desktop can fall back to VBE if Enable fails.

On the [S3 control](../docs/BENCH.md#nfs-ii-se-on-the-86box-trio64v2dx)
keep 16 bpp at kernel start and use the
[S3 driver procedure](../docs/testing/s3.md).
Record W98RW_DispInfo flags as well as addresses. The same virtual
address in different boots can come from different drivers.

For a separate S3 ReEnable run set `W98RW_VIDEO=640x480x8` before
loading the kernel and S3.VXD. Change it to `640x480x16` before
W32RUN. The desktop then has the depth of the race. Check that
the driver flag clears during the intro and returns in the race.

## How to run

1. In the 86Box manager, create a new machine and close it without
   starting it.
2. Copy the `.cfg` you need into that machine's folder as `86box.cfg`.
3. Add `system.img` from the CI artifact as the hard disk and boot: it
   starts straight into the desktop, as on a laptop with the image on a
   CF card. The disk settings and the test disks (`interactive.img`,
   `input.img`, attached as the hard disk in the same way) are
   described in [TESTING.md](../docs/testing/boot.md#the-system-disk).
4. 86Box asks for the board and video card ROM files if your ROM set does
   not have them.

If 86Box complains about a device, send the error text: device names
sometimes change between versions.

## Debug registers

By default 86Box ignores the breakpoints in DR0-DR7 on a 486 and later
CPU: the registers can be written and read, but no debug exception comes.
It then also clears the DE bit (EDX bit 2) of CPUID function 1. Up to
version 6.0 this is fixed when 86Box is built (`DEBUGREGS486`, off). Later
builds have an option among the machine settings, "Debug registers on 486
and later processors", or in `86box.cfg`:

    [Machine]
    cpu_debug_regs_486 = 1

This is all that stopped `DOSPRMPT /T` at DPMITEST's check 26 on every
card. On 23 December 2026 the same disk ran in 86Box master 9a0c0ee
(Pentium MMX, Rage Pro PCI):

| `cpu_debug_regs_486` | DPMITEST | Result |
|---|---|---|
| 0 | before the change | `FAIL 26` in DOS and in the DOS window, `DOSPRMPT` ends at check 38 |
| 1 | before the change | the watchpoint triggers, `DPMITEST: PASS`, `DOSPRMPT: PASS` |
| 0 | current | "no watchpoint hit", `DPMITEST: PASS`, `DOSPRMPT: PASS` |

Turn it on to check [the DPMI host's watchpoints](../docs/DOSRUN.md) or
the hardware breakpoints of a debugger in 86Box.
