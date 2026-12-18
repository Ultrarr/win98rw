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
| `rv100` | Radeon 7000 / VE (RV100 "QY") | 1002:5159 | EXTRA C8_11774 `RV100_ENU` | far / **core** | [EXTRA passes InquireInfo](testing/radeon.md) and registers 20 mini-VDD functions with default PnP. [EnableDevice with the ATI BIOS](testing/radeon.md#with-an-ati-video-bios) remains incomplete. The built-in `radeon.c` has a separate `ati.img` test. |
| `rage128p` (default) | Rage 128 Pro (PF) | 1002:5046 | EXTRA Atii9xaa | far / far | Not tried |

QEMU sets no subsystem ID and revision 0. Use `vgamem_mb=128` with
`rv100`, as in [`scripts/test-qemu.sh`](../scripts/test-qemu.sh).
QEMU's ati-vga has no 3D engine, no overlay and no CLR_CMP
([directx/hal.md](directx/hal.md)), and it emulates only a PCI card.
There is no AGP aperture. The driver's [PCI GART](testing/radeon.md#with-an-ati-video-bios)
is a separate part of the RV100 comparison.

### 86Box, PCI and AGP

| Device (`gfxcard`) | Chip | ID | Driver selected (also) | M1 / M6 | win98rw state |
|---|---|---|---|---|---|
| `mach64_ragelt_agp` | Rage LT Pro AGP (LB), subsystem 69871002 | 1002:4C42 | BASE ATIi9xae | **core** / far | [BASE passed the default-start checks](testing/rage-pro.md#lt-pro-agp-and-xl-pci-with-the-default-start) (C02). |
| `mach64_ragepro` | 3D Rage Pro AGP 2X (GB) | 1002:4742 | BASE ATIi9xae (DXATI atir3) | family / far | [BASE and ATIR3 pass with default settings](plan/display.md#c01-rage-pro). See [C06](plan/display.md#c06-nonlocal-video-memory) for the BASE AGP heap. |
| `mach64_ragepro_pci` | 3D Rage Pro PCI (GP) | 1002:4750 | BASE ATIi9xae (DXATI atir3) | family / far | [BASE and ATIR3 pass with default settings](plan/display.md#c01-rage-pro). Use [fresh boots](plan/games.md#a-directdraw-and-gdi) between probes. |
| `mach64_ragexl_pci` | Rage XL PCI (GR), subsystem 80081002 | 1002:4752 | BASE ATIi9xae | family / far | [BASE passed the default-start checks](testing/rage-pro.md#lt-pro-agp-and-xl-pci-with-the-default-start) (C03). |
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
the aperture tests on win98rw. On Rage Pro AGP with full BASE, the
[paired measurement](plan/display.md#c06-nonlocal-video-memory) shows
28 MiB of nonlocal memory on both systems.

## The laptop chips

| Laptop | Chip | IDs to expect | Driver in BASE / EXTRA / SE | Closest emulated card |
|---|---|---|---|---|
| VAIO Z505LE, C1VP | Rage Mobility M1 (Mach64 core, Rage Pro 3D, LCD panel) | 1002:4C4D, also 4C4E (L), 4C52 (M1 PCI) | 4C4D: BASE ATIi9xae, described as "XPERT 98 AGP 2X" with an INF comment `;Mobility`. 4C4E and 4C52 match VBEMP only. SE has none | 86Box LT Pro AGP 4C42, then Rage Pro AGP 4742 and XL 4752 |
| VAIO C1MW, Flybook A33i | Mobility Radeon M6 (RV100 core, LY/LZ) | 1002:4C59, 4C5A | VBEMP in BASE and EXTRA. C8_11774 has M6 registry values (`TVM6Flag`, an `ATIM6` string) but no M6 ID. Compaq's [OEM INF](#mobility-radeon-m6-oem-inf) names 4C59 with Compaq subsystems only. SE has none | QEMU `rv100` 5159 |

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
runs the `RV100_ENU` driver family that an M6 package also uses, so
stage D works on that pair. The one M6 package found is a laptop
maker's and names only that maker's boards (below). A manual install
of `RV100_ENU` or `M6_ENU` on another M6 ID would be a separate
experiment.

**Rage 128.** The Rage Mobility M3 (for example 4C46) and M4 (4D46)
are built on the Rage 128. None of the laptops has one. QEMU's default
model and 86Box's Rage 128 cards do have a driver in EXTRA. They test
a third ATI driver family with GDI and DirectDraw, but they show
nothing specific to M1 or M6.

### Mobility Radeon M6 OEM INF

Reviewed for plan item [D08](plan/display.md#d-radeon-and-mobility) on
18 December 2026. Only INF metadata and version strings were read.

- **Package.** Compaq SoftPaq
  [SP20627](https://ftp.hp.com/pub/softpaq/sp20501-21000/sp20627.exe),
  "Radeon Mobility Video Driver for Microsoft Windows 98", 1.00 Rev B,
  for the Evo N160, N180, N600c and Presario 1722 and 2700. It
  supersedes SP17636. `ATIDRIVE\ATII9XAG.INF` has `DriverVer`
  01/18/2002, 4.13.9013, and release 7.66.06-020118b-2691C-Compaq.
  SP20639 is the Italian build with the same model lines and version.
- **Models.** Two lines, both install section `M6_ENU`:
  `PCI\VEN_1002&DEV_4C59&SUBSYS_B1110E11` and `...&SUBSYS_B11B0E11`.
  There is no plain 4C59 line and no 4C5A. Windows 98 matches an INF
  ID against the device's hardware IDs, from the most precise
  (`...&SUBSYS_xxxxxxxx&REV_xx`) to the plain `PCI\VEN_1002&DEV_4C59`,
  so these lines match only Compaq's boards. Host DRVINST, with the
  package staged next to BASE and EXTRA, selects `M6_ENU` for those two
  subsystems and VBEMP (`PCI\CC_0300`) for plain 4C59, for Sony's
  `80E7104D` from `pci.ids` and for 4C5A. The VAIO C1MW and Flybook
  boards are not Compaq's, so the INF would not select itself there.
- **Files.** `M6_ENU` installs on the host into a scratch folder: 48
  files, a `DISPLAY` driver key, and the same warnings as EXTRA
  (`msdv.inf` is not on win98rw, `ATITVO32.DLL` needs MFC42). It is the
  RV100 family of `RV100_ENU`: the same `ATI2DRAG.DRV`, `ATI2VXAG.VXD`
  and `ATI2I9AG.DLL` names, at 4.13.9013 against EXTRA's 4.14.01.9125
  (October 2003). It has `ATI2Q9AG.DLL` and the older control panel
  pages. It has no `ATI2CQAG.DLL`, the DLL that picks the PCI GART in
  [D04](testing/radeon.md#with-an-ati-video-bios), and no
  `ATIDDC.DLL` or `OEMDSPIF.DLL`.
- **Registry.** `M6_AddReg` replaces EXTRA's `RV100_AddReg`. It sets
  `PMBIOS=1` (VxD), `DALRULE_MOBILEFEATURES`,
  `DALRULE_ENABLEDALRESUMESUPPORT`, `ExtEvent_EnablePolling` with
  `ATI2EVXX.EXE` under `RunServices` (hot keys), panel modes such as
  800x480, 1024x600, 1280x600 and 1400x1050, and a 1600x1200 maximum.
  EXTRA's RV100 lines set DDC, the digital CRT and modes up to
  2048x1536.

The check is `templates/win98works/d08/d08-m6-inf.sh` in the private
helpers repository. It downloads the SoftPaq, verifies its SHA-256,
and repeats the selections and the file and version comparison. The
host test pack keeps the matching rule
(`tests/drivers/pack/SUBSYS`, [DRIVERPACK.md](DRIVERPACK.md#test)).

### Limits of the emulated comparisons

A result on an emulated card does not cover these parts of the
laptop drivers:

- **Panel.** Neither emulator has an LCD panel. On 86Box LT Pro the
  panel ID is 0 and the strap reports full AGP. QEMU RV100 has only a
  CRT. Panel modes, the `DAL` rules for panel and CRT on one
  controller, panel scaling and switching outputs with hot keys are
  not tested. The M6 panel modes in `M6_AddReg` never appear in a
  QEMU mode list.
- **Power.** Neither card emulates the chip's power states or the
  APM or BIOS calls behind `PMBIOS` and resume support. Standby and
  resume of the display driver need the laptop. win98rw's own
  [APM path](plan/hardware.md) is tested separately.
- **Chip IDs.** Code that branches on 4C4D, 4C59 or 4C5A, or on their
  revision and subsystem, is not reached. LT Pro reports 4C42, and QEMU
  RV100 reports 5159 with no subsystem.
- **Driver version.** QEMU RV100 runs EXTRA 4.14.01.9125. An M6 laptop
  with Compaq's package would run 4.13.9013, without `ATI2CQAG.DLL`.
  So a D04–D07 result on QEMU is evidence for the family, not for
  those binaries.
- **Hardware units.** QEMU's ati-vga has no CP, 3D engine, overlay or
  AGP ([QEMU](#qemu)). 86Box has no Radeon.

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
