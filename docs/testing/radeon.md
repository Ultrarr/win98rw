# Radeon 7000 on QEMU

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

Use a separate win98rw disk and QEMU with
`-vga none -device ati-vga,model=rv100,vgamem_mb=128,guest_hwcursor=true`.
Copy EXTRA's `[GFX]_ati_radeon_7-8-9xxx_3.06` (revision 71694ea) to
`C:\RV`, keeping `B_11914` next to `C8_11774.INF`. Check the PCI
match and install the model for 1002:5159.

    C:\WINDOWS\W98RW
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST /F C:\RV
    C:\WINDOWS\W32RUN C:\WINDOWS\DRVINST C:\RV\C8_11774.INF PCI\VEN_1002&DEV_5159

DRVINST installed 24 files into DISPLAY\0000's configuration. With
the disk path ignored, it found the model but missed all 24 files.
Reboot and run the display probe. The kernel is already resident
from `FDCONFIG.SYS` on `system.img`, so load the mini-VDD through
`SYSTEM.INI`:

    [386Enh]
    device=C:\WINDOWS\SYSTEM\ATI2VXAG.VXD

and in `AUTOEXEC.BAT`

    SET W98RW_PCSPK=0
    SET W98RW_VIDEO=640x480x8
    C:\WINDOWS\W32RUN C:\TESTS\W16TEST /V /F C:\RVE.LOG /L C:\WINDOWS\SYSTEM\ATI2DRAG.DRV /E /D

Repeat at 640x480x16. Check RVE.LOG as well as the exit code.
The old 32-segment limit rejected ATI2I9AG.DLL and InquireInfo
returned zero. With all 72 segments loaded, LibMain returned 1
for both the DRV and DLL. The two runs now give these results.

| Mode | InquireInfo AX | PDEVICE bytes requested | EnableDevice AX |
|---|---|---|---|
| 640x480x8 | 006Eh | 0488h | 0 |
| 640x480x16 | 006Eh | 0088h | 0 |

ATI2VXAG.VXD loaded, but there was no mini-VDD registration report
and the VDD API 83h calls showed no REGISTER_DISPLAY_DRIVER callback.
Both probes ended with an empty PDEVICE. The vendor display path
is still unavailable.

W16TEST.DRV exercises the same segment count without vendor files.
Its automatic data, fixed exports and internal selector relocations
use segment 72. The old loader fails check 04. W16TEST /T now
passes on QEMU with both 486 and Pentium III CPUs.

Since #464 the regular boot sends PNP_NEW_DEVNODE to the display
mini-VDD named by the display key (`DevLoader=*vdd`,
`DEFAULT\minivdd`). `SET W98RW_VDD_PNP=0` turns it off. A check on
17 December 2026 (build 2b4e8ca, QEMU, Pentium III, EXTRA 71694ea)
gave the same results without any setting as the explicit
`W98RW_VDD_PNP=ATI2VXAG.VXD` did before: `PNP_NEW_DEVNODE: CR 0, CF 1`,
20 of 62 functions registered and InquireInfo 10FF006Eh at 640x480x8.
With `W98RW_VDD_PNP=0` there was no notification and InquireInfo
returned 006Eh. EnableDevice returned 0 in both runs (D04).

## Mini-VDD registration (D03)

Rechecked on 18 December 2026 for D03 (build 99d1910, the `pmmx`
release image, QEMU 11.1.0 without a video BIOS ROM, Pentium III,
64 MiB, EXTRA 71694ea). One installed disk, then one fresh copy per
case with the setting placed before `INSTALL=` in `FDCONFIG.SYS`. The
kernel lines are in `C:\W98RW.LOG`; W16TEST's are on the debug console.

| Case | `PNP_NEW_DEVNODE` | Registered | CONFIG_START | InquireInfo at 640x480x8 |
|---|---|---|---|---|
| no setting | CR 0, CF 1 | 20 of 62, chip id 51591002h | none | 10FF006Eh |
| `W98RW_VDD_PNP=ATI2VXAG.VXD` | CR 0, CF 1 | 20 of 62 | none | 10FF006Eh |
| `W98RW_VDD_PNP=0` | not sent | none | none | 006Eh |

The first two rows are Windows 98 SE's answer from the
[debugger trace](../cleanroom/vdd.md#display-devnode-notification):
`PNP_NEW_DEVNODE` with EDX = 2 returns EAX = 0 with carry set and no
CONFIG_START follows. EnableDevice returned 0 in all three (D04). The
script that builds the disks and checks the three cases is kept with
the other driver-specific lab material outside this repository.

The VxD finds 1002:5159 through the BIOS Find PCI Device call, maps
8000h bytes at FEBF0000h and calls KeQueryPerformanceCounter by
[INT 2Eh](../cleanroom/vxd-services.md#161-kernel-functions-by-number-int-2eh-in-ring-0).
Windows 98 SE makes the same call at the same point. Before the kernel
handled it, the boot stopped at vector 46 (2Eh) with EAX 800000ECh.
With `W98RW /T` the log shows two `INT 2Eh 800000ec
KeQueryPerformanceCounter` lines. Then `configmg: mini-VDD ATI2VXAG.VXD
PNP_NEW_DEVNODE: CR 0, CF 1`, 20 of 62 mini-VDD functions registered
and GET_CHIP_ID 51591002h. With the node, the VDD API 83h calls from
ATI2DRAG.DRV reach REGISTER_DISPLAY_DRIVER. InquireInfo at 640x480x8
returned 10FF006Eh instead of 006Eh and EnableDevice still returned 0.
Every boot sends this notification by default (C07). The [SE control](../cleanroom/vdd.md#display-devnode-notification)
also returns CR 0 with carry set and skips CONFIG_START for this
mini-VDD. Keep registration separate from the [EnableDevice comparison](../plan/display.md#d-radeon-and-mobility).

## With an ATI video BIOS

QEMU's `ati-vga` takes a real RV100 video BIOS with
`romfile=`. A Radeon 7000 BIOS for 1002:5159 (an ATI reference board of
February 2001, 52 KiB) POSTs only on a QEMU that models the PLL
registers: unpatched 11.1 loops in POST polling `PLL_TEST_CNTL` through
`CLOCK_CNTL_DATA`. The patch, the recipe and the provenance of the ROMs
are kept outside this repository with the other driver-specific lab
material; no ROM is stored here.

With that BIOS and EXTRA installed as above, on 17 December 2026 (QEMU
11.1 patched, Pentium III, 64 and 128 MiB):

- win98rw: InquireInfo 10FF006Eh as before. EnableDevice now runs the
  driver's whole start: the DAL, `ATI2CQAG.DLL` (loaded with
  `LoadLibraryEx32W` and called from the driver's USE32 code), API 83h
  queries 9, 21h, 13h, 0Fh, 3, 29h, 18h, 21h, 0Bh, 5, 6, 1Ch, 1Eh, 20h,
  21h, 1Bh and 2. Four OS differences stopped it on the way and are
  fixed: KERNEL32 called with FS = a flat data selector
  ([win16-thunks.md](../cleanroom/win16-thunks.md#8-win16-tasks-16-bit-windows-programs)),
  `\\.\ATI2VXAG.VXD` opened while SYSTEM.INI already loaded it
  ([dioc.md](../cleanroom/dioc.md#2-names)), `_PageAllocate` with
  maxPhys 100000h and ring-3 access to VxD memory after a flat DPL 3
  selector ([vxd-services.md](../cleanroom/vxd-services.md)).
- Windows 98 SE on the same QEMU and BIOS: the MMIO order equals
  win98rw's up to the command processor start. Then SE programs the PCI
  GART (`AIC_CNTL` 1D0h on, table at 1D8h, aperture F8000000h-FBFFFFFFh
  at 1DCh/1E0h), puts the CP ring at F8000000h and polls MMIO 7B0h in
  ring 0 for ever during boot: QEMU has no command processor, so SE does
  not reach its desktop on this card either.
- The GART decision is made by `ATI2CQAG.DLL`, from its DeviceIoControl
  calls to `ATI2VXAG.VXD`. win98rw's kernel refused the calls whose
  buffers lie in the VxD's own pages (FC7h, FB3h, FBBh), so the DLL put
  the ring in video memory (718h = D000F000h), query 2 failed and
  EnableDevice returned 0. With such buffers accepted
  ([dioc.md](../cleanroom/dioc.md#4-calls)) win98rw makes the same calls
  as SE (FC7h, FBAh, FB3h, three FBBh for 1, 7 and 2 MiB of the
  aperture), programs the same PCI GART and CP registers (only physical
  addresses differ) and then waits on 7B0h like SE.

So on QEMU RV100 EnableDevice now matches SE as far as SE itself gets;
the rest needs a command processor that QEMU lacks.

One layout difference remains and does not change this path: SE places
the mini-VDD's PG_VM allocations (`_PageAllocate` type 0 for the system
VM, e.g. 4 pages at 823E8000h) and its 32768-page `PR_SYSTEM`
reservation for the frame buffer (823EC000h) in the shared arena below
C0000000h; win98rw places both at C0000000h and above.

To see which DeviceIoControl calls a driver's DLL makes on SE, set a
hardware breakpoint at the VxD's control procedure (DDB+18h) for EAX =
23h, log the DIOCParams (code, buffers, sizes) and set a breakpoint at
the return address to log EAX and the output buffer. Where both systems
run the same DLL, a QEMU TCG plugin that keeps the addresses and values
the DLL's instructions load since its last read of the DeviceIoControl
import slot shows where the two runs part (the first differing
instruction address) and the value read just before, without reading
code.

To find the call on Windows 98 SE, install the same package there on
QEMU RV100 and boot with `-s -S`. Stop gdb at the address of IDT
entry 2Eh and record EAX, the stack words and where execution returns.
Record only registers, stack words and addresses, never code bytes.

To compare the mini-VDD's work with Windows 98 SE, run both systems
with `-trace 'ati_mm_*' -D file` and diff the MMIO order. On SE, set
hardware breakpoints at the mini-VDD's control procedure and on
returns into its object ranges from VMM, VDD and CONFIGMG services
(service tables at DDB+30h), and log the client registers at EBP.
The six differences this found are in
[mini-VDD boot on RV100](../cleanroom/vdd.md#mini-vdd-boot-on-rv100).
After the fixes the PNP_NEW_DEVNODE MMIO order matches SE, but
EnableDevice still returns 0: the driver skips API 83h query 0Ch.

`-trace pci_cfg_read -trace pci_cfg_write` on both systems compares
configuration space as drivers see it; diff the last bus scan (the
mini-VDD's PCI BIOS B108h reads, 16 bytes per function, twice). To
see which service calls a driver makes before a point, a QEMU TCG
plugin that logs the data addresses read by instructions inside the
driver's object range shows the reads of VMM's service table (one per
call) without reading code. Hooking VMM service 17Dh (`_lmemcpy`) and
logging its three stack arguments showed where the RV100 mini-VDD
takes its BIOS tables from on QEMU: conventional memory, not a video
BIOS ([RV100 video BIOS tables](../cleanroom/vdd.md#rv100-video-bios-tables-on-qemu)).
That is why EnableDevice differs from SE there, so Radeon 7000
EnableDevice cannot be compared with SE on QEMU.

TESTVXD checks those answers on every PCI display: VDD_EnableDevice
returns its mask for the display node, DISPLAYINFO has info flags C0h
and zero refresh limits, the command register has bits 0 to 2 set, an
enumerator write of one byte changes only that byte, `Get_DDB` with
id 1 gives VMM's DDB with entry 1AEh, and `_MapPhysToLinear` of zero
bytes maps. All of them count towards VXDTEST check 15.

To test VxD selector lifetime, load TESTVXD at boot and run
DPMITEST, VMTEST and VXDTEST in that order. TESTVXD allocates a
selector at Sys_VM_Init. VXDTEST check 15 asks the driver to read
back its descriptor and free it. Running VXDTEST without a preceding
protected-mode client skips the client exit that exposed the bug.

With `W98RW /T`, the VMM page selftest aliases two pages of a test
allocation by copying the frame number of the second into the first
entry. It checks that only the second still maps its own RAM and that
freeing the block returns both original frames exactly once.

TESTVXD requests the same two device pages twice through
`_MapPhysToLinear` and checks an unaligned subrange ending at the
page boundary. It then extends that request by one byte and verifies
the third physical page with `_CopyPageTable`. These checks never
read or write device memory. They contribute to VXDTEST check 15.

With a PCI display, TESTVXD also checks an unaligned read spanning
the class code and a rejected read crossing the 256-byte boundary.
For a display with an
assigned memory BAR0, TESTVXD compares it with the first memory base
from CM_Get_Alloc_Log_Conf and checks for a nonzero length. The video test disks
install VDDTEST.INF. [mkimages.sh](../../scripts/mkimages.sh) explicitly
sets `W98RW_VDD_PNP=0` on the Cirrus disk (`video.img`), so there must be
no display notification. The ATI disk (`ati.img`) uses default PnP.
TESTVXD.VXD checks the load type and devnode against DISPLAYINFO. Before accepting
the node, TESTVXD also checks that the earlier VDD service 14h reply
already contained the `w16disp.drv` name installed by VDDTEST.INF.
