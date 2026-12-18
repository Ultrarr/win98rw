# ATI adapters: emulators, PCI IDs and drivers

This table lists the ATI adapters QEMU and 86Box emulate, their PCI
IDs and the Windows 98 driver that each ID selects. It also shows how
close each one is to the Rage Mobility M1 and Mobility Radeon M6 in the
[laptops](HARDWARE.md). Use it to pick the emulated card for a driver
test. Other documents link here for the IDs.

## Sources and method

- **Emulators.** QEMU master `hw/display/ati.c` and `ati_int.h`
  (`-device ati-vga,model=...`). 86Box master `src/video/vid_table.c`,
  `vid_ati_mach64.c`, `vid_ati_rage128.c` and `vid_ati_mach8.c`, all
  read on 2026-12-15. The ID is the one the model's init function
  writes. Subsystem and revision follow from the same code. The
  [ATI profiles](../86box/README.md#ati-display-profiles) used build
  11669. Before you test a card that is not in that table, check that
  your build has the device.
- **Drivers.** The INFs of the
  [pinned packs](DRIVERPACK.md#the-pack) BASE `40ba878` and EXTRA
  `71694ea`, plus `DXATI.INF` from Windows 98 SE. Only the INF
  metadata was read, not the driver code. For every ID, host DRVINST
  (`build/host/drvinst /F /H PCI:1002:<id>:0:0:030000`) ranked an index
  of the ATI folders of both packs, EXTRA's VBEMP and DXATI.INF. The
  probe uses zero subsystem and revision. The driver column gives the
  best candidate. "Also" names the runner-up when it is a
  chip-specific driver. Only the ATI folders were indexed because no
  other display INF in the packs names vendor 1002.
- **Names** follow the `pci.ids` that ships with QuickInstall
  (2025-06-21). It has no entry for 4C5Ah, so that name is
  X.Org's (`PCI_CHIP_RADEON_LZ`).

INF short names: **DXATI** is Windows 98 SE (`ati32` = ATIM32.DRV,
`ati64` = ATIM64.DRV with ATI.VXD, `ati_m64` = ATI_M64.DRV/VXD,
`atir3` = ATIR3.DRV/VXD). **BASE ATIi9xae** is J5.30.1-B02,
4.13.1.2655 (2002), install section `MACXW4`: ATI2DRAE.DRV and
ATI2VXAE.VXD for every ID it lists. **EXTRA Atii9xaa** is the Rage
128 package 4.13.7192 (2001): ATI2DRAA.DRV and ATI2VXAA.VXD.
**EXTRA C8_11774** is the Radeon package 4.14.01.9125 (2003):
ATI2DRAG.DRV and ATI2VXAG.VXD. Its RV100 install section is
`RV100_ENU`. The Radeon IDs are split between C8_11774.INF and
C9_11774.inf in the same folder. 5159 appears only in C8.

## Emulated cards

M1 and M6 give how close each card is to those laptop chips. **Core**
means the same core and driver package. **Family** means the same core
but another chip or package. **Far** means no useful overlap.

### QEMU

| Model option | Chip | ID | Driver selected | M1 / M6 | win98rw state |
|---|---|---|---|---|---|
| `rv100` | Radeon 7000 / VE (RV100 "QY") | 1002:5159 | EXTRA C8_11774 `RV100_ENU` | far / **core** | [EXTRA installs and passes InquireInfo](testing/radeon.md). The default boot registers the mini-VDD as on SE (D03). [EnableDevice needs a comparable video BIOS](plan/display.md#d-radeon-and-mobility). The built-in `radeon.c` passes a separate `ati.img` test. |
| `rage128p` (default) | Rage 128 Pro (PF) | 1002:5046 | EXTRA Atii9xaa | far / far | Not tried |

QEMU sets no subsystem ID and revision 0. Use `vgamem_mb=128` with
`rv100`, as in [`scripts/test-qemu.sh`](../scripts/test-qemu.sh).
QEMU's ati-vga has no 3D engine, no overlay and no CLR_CMP
([directx/hal.md](directx/hal.md)), and it emulates only a PCI card.
There is no AGP and no GART.

### 86Box, PCI and AGP

| Device (`gfxcard`) | Chip | ID | Driver selected (also) | M1 / M6 | win98rw state |
|---|---|---|---|---|---|
| `mach64_ragelt_agp` | Rage LT Pro AGP (LB), subsystem 69871002 | 1002:4C42 | BASE ATIi9xae | **core** / far | Partial: BASE installs and passes several of the Rage Pro checks ([TESTING.md](testing/rage-pro.md)) |
| `mach64_ragepro` | 3D Rage Pro AGP 2X (GB) | 1002:4742 | BASE ATIi9xae (DXATI atir3) | family / far | [Full BASE faults at first desktop](testing/rage-pro.md#ati-base-with-the-default-settings) with `eBMMode=01` on recheck. [Retest ATIR3 after #446](plan/display.md#c01-rage-pro). |
| `mach64_ragepro_pci` | 3D Rage Pro PCI (GP) | 1002:4750 | BASE ATIi9xae (DXATI atir3) | family / far | [PCI control](testing/rage-pro.md#ati-base-with-the-default-settings) for full BASE. Boot afresh for each run. Earlier ATIR3 results need the same recheck as AGP. |
| `mach64_ragexl_pci` | Rage XL PCI (GR), subsystem 80081002 | 1002:4752 | BASE ATIi9xae | family / far | Partial, like LT Pro |
| `mach64_ragepro_onboard` | Rage Pro Turbo AGP, board | 1002:4742 | BASE ATIi9xae (DXATI atir3) | family / far | Board video only, not tried |
| `mach64_ragepro_gd_onboard` | 3D Rage Pro AGP 1X (GD), board | 1002:4744 | BASE ATIi9xae (DXATI atir3) | family / far | Board video only, not tried |
| `mach64_rage2c`, `_agp` | 3D Rage IIC PCI / AGP | 1002:4756 / 475A | VBEMP only | far / far | Not tried |
| `mach64_rage2c_agp_onboard` | 3D Rage IIC AGP, board (GW) | 1002:4757 | VBEMP only | far / far | Board video only |
| `mach64_rage`, `mach64_rage2` | 3D Rage, Rage II (GT) | 1002:4754 | DXATI ati_m64 | far / far | Not tried |
| `mach64_rage2p` | 3D Rage II+ DVD (GT-B) | 1002:4755 | DXATI ati_m64 | far / far | Not tried |
| `mach64vt`, `mach64vt2` | Mach64 VT, VT2 | 1002:5654 | DXATI ati_m64 | far / far | Build 9001 of the [NFS II SE profiles](../86box/README.md#nfs-ii-se-profiles-for-86box-60-build-9001) has VT2 but no Rage Pro, XL or LT Pro. Not tried with a driver |
| `mach64vt3_onboard` | Mach64 VT3, board | 1002:5655 | VBEMP only | far / far | Board video only |
| `mach64ct` | Mach64 CT | 1002:4354 | DXATI ati64 | far / far | Not tried |
| `mach64gx_pci` | Mach64 GX | 1002:4758 | DXATI ati64 | far / far | Not tried |
| `mach32_pci` | Mach32 (68800AX) | 1002:4158 | DXATI ati32 | far / far | Not tried |
| `ati_rage128_pro` | Rage 128 Pro AGP (PF) | 1002:5046 | EXTRA Atii9xaa | far / far | Not tried. 86Box master |
| `ati_xpert128_pci`, `ati_aiw128_pci` | Rage 128 GL PCI (RE) | 1002:5245 | EXTRA Atii9xaa | far / far | Not tried. 86Box master |

Each Mach64 model sets the revision in the top byte of its
`CONFIG_CHIP_ID`. The values are 5Ch for Rage Pro, 27h for XL, DCh for
LT Pro, 48h for 3D Rage, 9Ah for GT-B and 3Ah for IIC. The
[observed IDs](testing/rage-pro.md) for build 11669 are
in TESTING.md. The ISA, VLB, EISA and MCA cards (Mach8, Mach32,
Mach64GX) have no PCI ID. DXATI installs them through legacy IDs:
`*PNP0916` Mach64 with ati64, `*PNP090A` Mach32 with ati32 and
`*PNP090B` Mach8. DRVINST `/F` reads only PCI and the PnP BIOS, so
these cards need a manual install. They have nothing in common with
M1 or M6.

86Box has no Radeon. The AGP models are `mach64_ragepro`,
`mach64_ragelt_agp`, the Rage IIC AGP cards, the board Rage Pro
cards and the Rage 128 Pro. The [440BX miniport](testing/gart.md) passes
the aperture tests on win98rw. [SE exposed 28 MiB](cleanroom/ati-base.md#local-and-nonlocal-video-memory)
on Rage Pro AGP. The [paired measurement](plan/display.md#c06-nonlocal-video-memory)
on win98rw still needs the full BASE desktop.

## The laptop chips

| Laptop | Chip | IDs to expect | Driver in BASE / EXTRA / SE | Closest emulated card |
|---|---|---|---|---|
| VAIO Z505LE, C1VP | Rage Mobility M1 (Mach64 core, Rage Pro 3D, LCD panel) | 1002:4C4D, also 4C4E (L), 4C52 (M1 PCI) | 4C4D: BASE ATIi9xae, described as "XPERT 98 AGP 2X" with an INF comment `;Mobility`. 4C4E and 4C52 match VBEMP only. SE has none | 86Box LT Pro AGP 4C42, then Rage Pro AGP 4742 and XL 4752 |
| VAIO C1MW, Flybook A33i | Mobility Radeon M6 (RV100 core, LY/LZ) | 1002:4C59, 4C5A | VBEMP only. C8_11774 has M6 registry values (`TVM6Flag`, an `ATIM6` string) but no M6 ID | QEMU `rv100` 5159 |

**M1.** BASE uses the one install section `MACXW4` for every Mach64
ID it lists. 4C4D, 4C42, 4742, 4750 and 4752 therefore load the same
ATI2DRAE.DRV, ATI2VXAE.VXD, ATI2I9AE.DLL, ATID32AE.DLL and
ATI3DRAE.DLL with the same registry settings. Every BASE result on the
86Box Mach64 cards exercises the binaries that a 4C4D laptop would
load. Chip-dependent branches in those drivers are not covered,
including the panel, power states and the M1's own chip ID. LT Pro is
the nearest model because it is the mobile chip that came before M1.
The 86Box model sets the full-AGP strap and panel ID 0. SE has no
driver for any M1 ID, so ATIR3 is only a reference on the desktop
cards.

**M6.** EXTRA's Radeon package installs on the desktop RV100. It does
not match the M6 IDs, and DRVINST falls back to VBEMP. QEMU's RV100
runs the same `RV100_ENU` driver files that an M6 would need if an INF
listed it, so stage D works on that pair. Hardware tests on M6 need
the laptop maker's or ATI's mobile package, with an INF that names
4C59 or 4C5A. A manual install of `RV100_ENU` on an M6 ID would be a
separate experiment.

**Rage 128.** The Rage Mobility M3 (for example 4C46) and M4 (4D46)
are built on the Rage 128. None of the laptops has one. QEMU's default
model and 86Box's Rage 128 cards do have a driver in EXTRA. They test
a third ATI driver family with GDI and DirectDraw, but they show
nothing specific to M1 or M6.

## Checking an ID

Before you test on an emulator, read the PCI ID in the guest, for
example from `DRVINST /F`, as described in
[86box/README.md](../86box/README.md#ati-display-profiles). A build
older than master can lack a device or report another ID. To repeat
the selection, use the [display pack check](DRIVERPACK.md#display-coverage-on-the-laptop-profiles)
with the packs staged and DXATI.INF in a local folder. Then probe each
ID with `/F /H PCI:1002:<id>:0:0:030000`. On a laptop, use the
enumerated ID with its subsystem and revision. A subsystem-specific
model line can outrank the plain one. C8_11774 has such lines for
5159.
