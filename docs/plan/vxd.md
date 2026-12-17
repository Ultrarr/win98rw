# Stage 3. VxD drivers

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

Done:

- LE loader, INT 20h dynamic links patched in place, the VMM service
  table with Windows 98 numbering: 224 of its 446 numbers are
  implemented, an unknown service is logged by name and returns CF
  (`kernel/vmm.c`, names in `kernel/vmmsvc.h`), VM control blocks and life cycle messages, V86 and PM
  APIs; `tools/mkvxd.py` builds our own VxDs from ELF (#7, #8, #10, #39).
- Built into the kernel instead of the Windows 98 ones: VPICD and VDMAD
  (#9), CONFIGMG and MMDEVLDR (#11), VXDLDR and V86MMGR (#33), VDD with
  the mini-VDD table (#39), CONFIGMG's display devnode (#64). Written
  from the specifications in [cleanroom/](../cleanroom/).
- Configuration as in Windows 98: `SYSTEM.INI` (`[386Enh] device=`) and
  the registry; CONFIGMG finds a device's driver through
  `HKLM\Enum\<id>\Driver` and loads it (#17).
- The Windows 98 `SB16.VXD` gets the card as a Plug and Play device, and
  DOS programs in a DOS window play through it.
- `DeviceIoControl` from Win32 programs to VxDs (#134,
  [cleanroom/dioc.md](../cleanroom/dioc.md)).
- What the display and sound VxDs of hardware makers link to: page
  services, events and time-outs (#147), the SHELL, VWIN32, VTD, VKD, VMD
  and DirectDraw devices (#149, #154, #157), NTKERN's services for plain
  VxDs (#150), nested execution into a protected-mode driver (#158)
  ([cleanroom/vxd-services.md](../cleanroom/vxd-services.md)).
- `scripts/vxd-survey.sh DIR` runs each VxD of a local Windows 98 on its
  own ([VXD-SURVEY.md](../VXD-SURVEY.md)). Last run (2026-12-08, after
  #184): of 49 VxDs in `SYSTEM` and `SYSTEM\VMM32`, 23 run alone and 26
  with VCOMM loaded first; 7 are built into the kernel; the rest are
  networking and modems, two devices of the `VMM32.VXD` bundle (VFAT,
  VFD), `PCI`, two joystick minidrivers, and two that need more than the
  loader's 1 KiB global V86 data pool (`NDIS2SUP`, `VRTWD.386`).
  `--iosubsys` puts each in `SYSTEM\IOSUBSYS` for the kernel's IOS: 15
  of the 19 drivers there register; `CDFS` fails its init, and our IOS
  does not load `SCSIPORT.PDR`, `HSFLOP.PDR` or `RMM.PDR`.
- IFSMgr, VCACHE and VCDFSD are built in (#163, #164); what they do is
  under stage 2.

## G. Storage and driver packs

The [built-in disk and file systems](kernel.md) already serve the boot
volume. Exercise other volumes through shared interfaces. Use copies of
virtual disks for write tests.

| ID | State | Next result |
|---|---|---|
| G01 | Start with IOS | Follow ESDI_506, CDVSD and VOLTRACK [requests](../cleanroom/ios.md) after registration. Verify queueing and synchronous completion. |
| G02 | Alongside G01 | [Mount a second volume](../cleanroom/ifsmgr.md) and check reads, writes, errors and release from Win32, DOS and ring 0. |
| G03 | After G01 and G02 | A shared FAT driver over IOS should read long names on the extra volume, then write and remount. Check the file system on a disk copy. |
| G04 | Separate control | Establish when stock VFAT starts on a separate volume. Write and reopen the same file from DOS and Win32. |
| G05 | After CD requests work | Isolate the stock CDFS init failure after VCDFSD service 1. Read a known ISO on both systems. Track UDF separately. |
| G06 | On demand | Identify a VxD that needs real-mode initialisation or a larger global V86 data pool and show which load step becomes possible. |
| G07 | Partial, with [E07](display.md#e-other-display-drivers) | [INF selection](../DRIVERPACK.md#display-coverage-on-the-laptop-profiles) covers ten devices. Automate installation on a disk copy, reboot and a class-specific test. |
| G08 | Done (#457, #458) | [Pack report](#g08-driver-pack-survey) regenerated; next is the DirectSound VxD of the [priority gaps](../DRIVERPACK-SURVEY.md#priority-gaps) (G09). |
| G09 | Partial (#469, #474, #PRNUM) | [DirectSound VxD](#g09-directsound-vxd): sound VxDs link; a BASE sound VxD on 86Box registers its HAL, then DirectSound plays through it. |

### G08. Driver pack survey

**G08a · Service inventory.** Done (#457). At #449 the numeric-only parser in
[drvsurvey.py](../../tools/drvsurvey.py) counted 212 VMM services instead
of 225 because [config.c](../../kernel/config.c) now registers the 13
registry calls (`0x148`–`0x152`, `0x155` and `0x15E`) by
[name](../../common/vendor/registry.h). The parser now resolves
`#define` names at registration sites only, skips comments and strings,
and stops on a name it cannot resolve. It also took built-in VxDs from a
fixed list of files, so IFSMGR, VCDFSD and VCACHE (#170 and later) were
reported as missing devices. It now finds every `struct ddb` that a
`vmm_builtin` call fills. Per device the sets equal those of `d973a3e`,
plus VXDLDR service 15 (`SVC_NOTIFY`) and the three file system devices:
225 VMM services, 524 in all. `make check-survey` covers both
([what is read](../DRIVERPACK-SURVEY.md#what-is-read)).

**G08b · Pack report.** Done (#457, #458). [Tables](../survey/driverpack-tables.md)
for BASE `40ba878` and EXTRA `71694ea` with our DLLs of `build-de1189522d`
and the kernel at #458: VxDs that link 177 of 300, 16-bit 208 of 233,
Win32 434 of 483, kernel mode 7 of 123. The [priority gaps](../DRIVERPACK-SURVEY.md#priority-gaps)
rank the rest by blocked folders, with a test for each; the DirectSound
VxD (357Eh) leads. Missing imports are counted apart from run-time
failures.

### G09. DirectSound VxD

**G09a · Services.** Done (#469). The kernel has the DirectSound device
(357Eh) with `DSOUND_RegisterDeviceDriver` and
`DSOUND_DeregisterDeviceDriver` ([vxd-services.md](../cleanroom/vxd-services.md)
section 20), checked by DIOCTEST code 8. In the [pack report](../survey/driverpack-tables.md)
VxDs that link rise from 177 to 199 of 300; sound folders with every file
complete from 2 to 9 (AD1817, ALS1xx, ALS300, CM8330, ESS ISA, MediaGX,
Mozart). Our DSOUND.DLL does not use a registered `IDsDriver` yet.

**G09b · A HAL registers.** Partial (#469, #470, #471, #472, #473, #474, #PRNUM).
Load a BASE sound VxD on 86Box (ESS AudioDrive) and see its `dsound:
register driver` line; this also confirms the C convention on a real
caller. Done so far, compared run by run with Windows 98 SE on the same
86Box machine (logs on the test PC, `win98works\g09b\run-*`):
ES1688.VXD loads from the registry node and starts (#469); ES1688.DRV's
LibMain wanted Virtual DMA Services (INT 4Bh 8102h, found with
`W98RW_DPMITRACE`) and now passes with Get Version answered as SE
answers it ([vds.md](../cleanroom/vds.md), VDSPROBE); WINMM gets
`DRV_OPEN`; the VxD's load of `dsound.vxd` now finds the built-in device.
The first wave call stopped with a general protection fault after
`GlobalAlloc`, `AllocSelector(0)` and `PrestoChangoSelector(0, new)`.
VDSPROBE measured on SE what these calls leave in registers: GlobalAlloc's
DX = the flags (DDESHARE counted moveable), DX left alone by the other
two, ES cleared by PrestoChangoSelector, and a source of 0 refused with 0.
With the same answers (W16TEST check 116) the fault is gone: ES1688.DRV
starts, and WINMM sees "ESS AudioDrive Playback (220)", the record
device and four mixer lines. Left: SNDTEST's buffers never come back.
The driver polls its VxD for the DMA count, which runs down, but no
end-of-buffer interrupt (IRQ 7) seems to reach it. Next: follow IRQ 7
through VPICD with a lighter trace (`W16TRACE` floods the log), and
compare with SE on the same machine.

**G09c · Hardware buffers.** DSOUND.DLL creates buffers through the
registered `IDsDriver` (ring-0 calls from ring 3), DSTEST plays on it.

## Other open issues

- [ ] MSSBLST.VXD answers CR_FAILURE to CONFIG_START on an SB16; the
  SB16 child drivers (msopl, msmpu401)
- [ ] Selectors as in 9x (flat code 28h, data 30h), if some VxD relies on
  them
