# CONFIGMG: the display devnode, the 16-bit API, disabled devices, CFGMGR32, legacy devices

What the configuration manager (VxD id 33h) offers Windows 98 display
drivers beyond the services of [vxd-services.md](vxd-services.md). Written
from the DDK's `configmg.h` names and from observed behaviour of the
Windows 98 ATI driver (`ATIR3.DRV`, mini-VDD `ATIR3.VXD`) under our kernel
in 86Box. The vendor code was not disassembled; what follows comes from
call logs, registry traffic and I/O traces (docs/CLEANROOM.md).

## 1. The display adapter's devnode

Windows 98's PCI enumerator names a device

    PCI\VEN_vvvv&DEV_dddd&SUBSYS_ssssssss&REV_rr\BUS_bb&DEV_dd&FUNC_ff

(hex, upper case) on bus 0. A function behind a PCI-to-PCI bridge gets
a different instance: the device/function byte (`dev << 3 | fn`, two hex
digits) of the function, then that of each bridge on the way up, then
the root bus number. Windows 98 SE on the 86Box P3B-F names the AGP Rage
Pro at 01:00.0, behind the 440BX AGP bridge 00:01.0,

    PCI\VEN_1002&DEV_4742&SUBSYS_00000000&REV_5C\000800

and a registry from a board with a hub-to-PCI bridge at 00:1E.0 (devfn
F0h) has its cards at `00F000`, `08F000`, `48F000`, `49F000` (MSFN
forum, "How to extract info about PCI devices from Registry files"). No
deeper bridge chain was seen; the kernel extends the same rule. The
ATI BASE display driver reads this name back through
`HKEY_DYN_DATA\Config Manager\Enum\*\HardWareKey` at boot (its data
segment holds it); before the kernel used the path form it got
`BUS_01&DEV_00&FUNC_00` there. DRVINST's hardware scan (`/F`) names
functions the same way.

The kernel makes one such node for the first PCI
device of class 03h (display) on bus 0 or on a bus right behind a
PCI-to-PCI bridge of bus 0 (the AGP slot). Its boot configuration holds
the memory and I/O ranges of its base address registers (sized by
writing all ones and reading the mask back) and its interrupt line.

The node handle is the one `DISPLAYINFO.diDevNodeHandle` reports (VDD
API 85h, VDD service 14h).

### PCI memory windows on Rage Pro

On the 86Box Rage Pro PCI with BASE, a Win32 probe read the allocated
configuration through CFGMGR32 on Windows 98 SE and win98rw. It
located the same PCI instance and enumerated its resource descriptors.
Windows 98 SE reported these assigned PCI resources.

| Resource | Inclusive range or line |
|---|---|
| BAR0 memory | E0000000h–E0FFFFFFh |
| BAR1 I/O | 6800h–68FFh |
| BAR2 memory | E1000000h–E1000FFFh |
| IRQ | 10 |

The kernel had the right BARs and masks. The conversion to CMCONFIG
read the end as the base and the flags and reserved word as the end.
The Win32 probe saw E0FFFFFFh–100000000h and E1000FFFh–100000000h.
The VxD descriptor begins with two WORDs, so its DWORD bounds start
at offsets 4 and 8. The producer and consumer now share that header.
The probe returned the four resources above after the fix.

Other differences remain. Windows listed VGA memory and ports, the
video ROM and another memory range at 04000000h. It returned 68-byte
descriptors and no separate boot configuration for this instance.
win98rw still exposes its BARs and IRQ through both configurations.

On a diagnostic build, two CM_Get_Alloc_Log_Conf calls preceded
the return from PNP_NEW_DEVNODE. The isolated W16TEST /L /I run
made no further calls to that service or the resource descriptor
walk. A separate CFGMGR32 probe after W16TEST reached the same
conversion through the node information API. Adding the observed
legacy VGA memory, VGA ports and video ROM to the display node in
a test build still left ATI2DRAE InquireInfo at zero.

### Display allocation through the VxD service

On the same Rage Pro PCI with BASE installed, a test VxD requested
74 bytes from VDD_Get_DISPLAYINFO and passed the returned display
node to CM_Get_Alloc_Log_Conf (CONFIGMG 3Bh, flags 0). Both calls
succeeded on both systems. These are the populated entries of
CMCONFIG in array order. Addresses, lengths and attributes are hex.

| Array | Windows 98 SE | win98rw #322 |
|---|---|---|
| Memory (base, length, attribute) | A0000, 10000, 1 | E0000000, 1000000, 0 |
| | B0000, 10000, 1 | E1000000, 1000, 0 |
| | E0000000, 1000000, 1 | |
| | E1000000, 1000, 1 | |
| | C0000, 8000, 0 | |
| | 04000000, 10000, 0 | |
| I/O (base, length) | 3B0, C | 6800, 100 |
| | 3C0, 20 | |
| | 6800, 100 | |
| IRQ (line, attribute) | A, 3 | A, 0 |

Neither system reported DMA channels. The 04000000h entry is an
observation on this installation with 64 MiB of RAM.

The mini-VDD queried the allocation twice before returning from
PNP_NEW_DEVNODE. A separate test kernel supplied the Windows 98 SE
entries above for both queries. A third query from the test VxD
confirmed the counts, order and attributes. PCI setup and memory
mappings were unchanged.
ATI2DRAE InquireInfo still returned zero after the DAL queries and
FreeLibrary. Matching the allocation reply alone did not restore
startup. The test data is not part of the kernel.

### Registry keys for the display node

A display driver finds its registry keys from the display node handle.

1. `HKEY_DYN_DATA\Config Manager\Enum\<handle as 8 hex digits>` with
   `HardWareKey` (the node's id), `Problem` (0) and `Status`;
2. `HKLM\Enum\<HardWareKey>` with `Driver` = `Display\0000`;
3. `HKLM\System\CurrentControlSet\Services\Class\Display\0000`.

DRVINST writes the hardware key under the hardware id the INF matched
(`PCI\VEN_1002&DEV_4742`), not under the full id with subsystem and bus
position. Our choice: when `HKLM\Enum\<full id>` has no `Driver`, the
values of the first subkey of `HKLM\Enum\PCI\VEN_v&DEV_d` that has one
are copied there at boot.

### A display adapter without a driver

Windows 98 SE was observed on QEMU with a card none of its INFs names
by its own ids (VMware SVGA `15AD:0405`, 18 December 2026,
[DEVPROBE](../testing/display-ids.md#a-card-without-a-driver)). At its
first boot it installs the generic model of `MSDISP.INF` that matches the
class code alone, `PCI\CC_0300`, without asking, and from then on the
card has

- a hardware key with the PCI enumerator's ids, for subsystem `s`,
  revision `r` and class code `cccccc` (`cccc` without the interface
  byte):
  `HardwareID` = `PCI\VEN_v&DEV_d&SUBSYS_s&REV_r`,
  `PCI\VEN_v&DEV_d&SUBSYS_s`, `PCI\VEN_v&DEV_d&REV_r&CC_cccc`,
  `PCI\VEN_v&DEV_d&CC_cccccc`, `PCI\VEN_v&DEV_d&CC_cccc`;
  `CompatibleIDs` = `PCI\VEN_v&DEV_d&REV_r`, `PCI\VEN_v&DEV_d`,
  `PCI\VEN_v&CC_cccccc`, `PCI\VEN_v&CC_cccc`, `PCI\VEN_v`,
  `PCI\CC_cccccc`, `PCI\CC_cccc`; `HWRevision` = the revision as
  three hex digits;
- in that key `Class` = `Display`, `ClassGUID` =
  `{4d36e968-e325-11ce-bfc1-08002be10318}`, `DeviceDesc` = `Standard PCI
  Graphics Adapter (VGA)`, `Mfg` = `(Standard display types)` and
  `Driver` = the next free `Display\NNNN`;
- a driver key with `DriverDesc` (the same name), `MatchingDeviceId` =
  `PCI\CC_0300`, `DevLoader` = `*vdd` and `Ver` = `4.0`, plus what
  belongs to `VGA.DRV` (`DEFAULT` with `drv` = `vga.drv`, `vdd` and
  `Mode` = `4,640,480`; `MODES`) and to the install (`InfPath`
  `MSDISP.INF`, `InfSection` `VGA`, `ProviderName`, `DriverDate`).

`EnumDisplayDevicesA` then gives `DeviceString` = the driver key's
`DriverDesc`, `DeviceID` = the hardware key, `DeviceKey` =
`System\CurrentControlSet\Services\Class\Display\NNNN` and
`StateFlags` 15h (attached, primary, VGA compatible). With the Cirrus
driver on QEMU's 5446 the flags are the same and `DeviceString` is that
driver's `Cirrus Logic 5446 PCI`.

win98rw's kernel does the same at boot for the display node when its
hardware key has no `Driver` after the [match above](#registry-keys-for-the-display-node)
(`common/stdvga.c`): it writes the missing ids, the hardware key's five
values and a driver key with `DriverDesc`, `MatchingDeviceId`,
`DevLoader` and `Ver` (and the class key's default value `Display
adapters`). It writes no `DEFAULT` or `MODES`: the desktop of such a card
is GDI32's VBE path, not `VGA.DRV` at 4 bpp, and `DISPLAYINFO` keeps the
generic driver name. Nor does it write `InfPath`: there is no INF behind
it. That is also how the entry is recognised (`MatchingDeviceId`
`PCI\CC_0300`, the standard name, no `InfPath`): DRVINST `/F` and the
Control Panel's **Find drivers** list such a card as having no driver,
so a driver of the pack can still be installed for it; DRVINST then
empties the key before it installs into it. At boot an installed
driver found by the match above takes the place of the standard entry,
whose key is removed when no device uses it any more.
`EnumDisplayDevicesA` reads the same keys as on SE, through the
`HKEY_DYN_DATA` node whose hardware key is of class `Display`. The
device name stays `\\.\DISPLAY1` (SE: `\\.\Display1`), the name
`GetMonitorInfo` also gives.

### The monitor's devnode

Windows 98 SE was observed in 86Box (Rage Pro PCI and AGP, 86Box's own
EDID and edited ones, 24 and 25 December 2026). The display adapter's
node has a child for its monitor. It asks the monitor for its EDID block
over DDC (the mini-VDD's GET_MONITOR_INFO, function 56, or VBE/DDC,
`INT 10h` AX=4F15h).

**A monitor that answers** gets the hardware key
`Enum\MONITOR\MMMPPPP\adapter`: the three letters of the manufacturer, the
product number as four hex digits, and the adapter's device id with each
`\` as `_`, for instance
`MONITOR\NEC3D5E\PCI_VEN_1002&DEV_4750&SUBSYS_00000000&REV_5C_BUS_00&DEV_11&FUNC_00`.

| Value | Data |
|---|---|
| `Class`, `ClassGUID` | `Monitor`, `{4D36E96E-E325-11CE-BFC1-08002BE10318}` |
| `Capabilities`, `ConfigFlags` | 14 00 00 00, 00 00 00 00 |
| `Driver` | the next free `Monitor\NNNN` |
| `DeviceDesc`, `Mfg` | of the INF's model; `Plug and Play Monitor` when no INF names the monitor |
| `FriendlyName` | the name from the EDID (descriptor FCh), only with the generic driver |
| `HardwareID` | `*PNP09FF` with the generic driver, `Monitor\MMMPPPP` when an INF names the monitor |
| `EDID` | the 128 bytes |
| `MonitorRanges` | `hlo-hhi,vlo-vhi,+,+` from the EDID's range descriptor (FDh); missing without one |
| `MaxResolution` | the largest timing of the EDID, `1600,1200` |
| `DPMS` | `1` if byte 24 of the EDID has any of bits 5 to 7 |
| `InitMonitorPowerState` | `0f` |

The driver key of the generic driver has `DriverDesc`, `MatchingDeviceId`
(`*PNP09FF`), `DPMS` = `1`, `MaxResolution` = `1600,1200` and an empty
`MODES\1600,1200`. The INF of a monitor writes its own `MODES` with
`ModeN` values.

**A key that is there stays as it is.** Another EDID with the same
manufacturer and product changes nothing in it.

**A monitor that does not answer.** If this adapter had a monitor before,
that one's node stays in use with all its data. If not, the node is
`MONITOR\DEFAULT_MONITOR\0001`, `Default Monitor`, `HardwareID`
`Monitor\Default_Monitor`, with an empty `MODES\640,480` in its driver
key.

`EnumDisplayDevicesA` for the adapter's name gives the hardware key's
`FriendlyName`, or `DeviceDesc` without one, and the two keys. What the
VDD makes of the values is in [vdd.md](vdd.md#monitor-data).

win98rw's kernel does the same at boot after the display adapter's node
(`common/monitor.c`, `monitor_boot` in `kernel/configmg.c`). It asks the
mini-VDD, then the video BIOS; `W98RW_DDC=0` leaves both out
([SETTINGS.md](../SETTINGS.md)). It does not search INFs at boot, so a new
monitor always starts with the generic driver, and it writes neither
`InfPath` nor the other values of an install. DRVINST lists such a monitor
as having no driver, finds its INF by `Monitor\MMMPPPP` and replaces the
generic driver key.

### Registry replies for missing values

Windows 98 SE's `RegQueryValueEx`, seen with a probe there and now checked
by REGTEST (7 and 48):

- A value that does not exist, or a bad or closed handle: the error code, and
  the type is set to 0 (`REG_NONE`). The size stays as it was. ATI's BASE driver
  goes by [the type alone](d3dhal.md#global-state-that-a-driver-reads).
- A key's default value that was never set: success, type `REG_SZ`, size 1 and
  an empty string. With a buffer of 0 bytes also success, and nothing is
  written.
- A short buffer: 234 (`ERROR_MORE_DATA`) with the type and the full size,
  except for the dynamic values below.

### Reading dynamic device values

On Windows 98 SE with BASE on Rage Pro PCI, Win16 KERNEL.225 and
Win32 RegQueryValueExA gave the same results on the display node.
The device ID occupied 67 bytes including the terminating zero.
Problem was zero. Status reflected the running system.

| Key | Value | Type | Bytes | Length returned for a one-byte buffer |
|---|---|---|---:|---:|
| Dynamic device | HardWareKey | REG_SZ | 67 | 1 |
| Dynamic device | Problem | REG_BINARY | 4 | 1 |
| Dynamic device | Status | REG_BINARY | 4 | 1 |
| Stored PCI instance | Driver | REG_SZ | 13 | 13 |

With a data pointer and too little space, both APIs returned
ERROR_MORE_DATA (234), wrote the type and left the data untouched.
The dynamic device values kept the supplied length, including zero.
The stored Driver string reported the required length. A null data
pointer succeeded and reported the required length in both cases.
Both strings fit exactly when the buffer included the trailing zero.
These observations cover children of `HKEY_DYN_DATA\Config Manager\Enum`
and the stored PCI instance. Other dynamic providers were not tested.

### PCI enumerator functions

CONFIGMG's `Call_Enumerator_Function` on a PCI devnode takes the
function, a byte offset, a buffer, a byte count and flags 0 (Microsoft
KB 140730). Function 0 reads configuration space. Function 1
(`PCI_ENUM_FUNC_SET_DEVICE_INFO`) writes it: on Windows 98 SE with
RV100 the mini-VDD ATI2VXAG wrote 4 bytes at offset 0Ch and the call
succeeded. win98rw writes the named bytes only (a read-modify-write
of each dword) and fails other functions, nonzero flags and ranges
beyond 256 bytes.

When the mini-VDD first read the command register on SE it was 107h:
I/O, memory and bus master on. win98rw's register was 103h and the
driver then wrote it itself. The kernel now sets bits 0 to 2 for the
display node before any driver runs.

That is not special to the display. QEMU's `-trace pci_cfg_write` on
Windows 98 SE (i440FX, PIIX3, PIIX3 IDE, PIIX4 PM, ATI RV100) shows one
pass over bus 0 during boot that reads each function's class, status
and header type, then the command register, and writes it back with
bit 2 (bus master) added: 103h became 107h on all five functions, the
host bridge included, whatever their class and whether a driver is
installed for them. The write carries the command word only (status
bits 0). Drivers that scan the bus see this: ATI2VXAG reads bytes 0 to
0Fh of every bus 0 function through PCI BIOS B108h, twice, and with
win98rw's old 03h in the host bridge, PIIX3 and PM command bytes those
reads were the only difference from SE. `configmg_pci` now sets bit 2
in every function it finds, before any driver runs; TESTVXD checks the
host bridge.

Whether there is a PCI bus at all: the kernel writes 80000000h to port CF8h and
reads it back (configuration mechanism 1). Asking device 0 of bus 0 is not enough: the
SiS 85C496 of a 486 board (ASUS PVI-486SP3C) is device 5, and nothing answers at device 0.
The kernel then saw no PCI device there, so the installed driver of a PCI display adapter did not start.

## 2. The protected mode API (INT 2Fh AX=1684h, BX=33h)

A 16-bit display driver asks for CONFIGMG's protected mode entry point
and far-calls it. Observed with `ATIR3.DRV`: AX = the function number,
numbered as the VxD services (3Fh = `CM_Write_Registry_Value`), and
the CM_ call's arguments on the stack, cdecl, as the DDK's `configmg.h`
lists them for the service, pointers as 16:16 far pointers. Between the
far return address and the arguments lie the calling wrapper's own
saved registers; its BP frame is the anchor:

| SS:BP+... | contents |
|---|---|
| +0 | the wrapper's saved BP |
| +2 | near return address into the driver |
| +4 | the first argument (a DEVNODE dword for 3Fh) |

We read arguments from SS:BP+4 on. The result (a CR_ code) goes back
in AX. For 07h and 3Dh, set carry on CR_BUFFER_SMALL as observed below.
Our choice is to clear it otherwise. Function 0 answers 0400h (version 4.00).

Functions served (others answer CR_FAILURE and are logged once): 02h-0Ah
(locate, parent/child/sibling, id size and id, depth, private dwords),
1Ah, 1Bh, 1Fh, 21h, 22h (log confs and resource descriptors), 36h
(status), 3Bh (allocated configuration), 3Ch-3Fh (devnode key size and
name, read and write registry values), 44h (bus information), 54h
(`CM_Call_Enumerator_Function`, with which the 3dfx Banshee driver reads
its card's configuration space).

`CM_Get_First_Log_Conf` (1Ah, and the VxD service) with
`ALLOC_LOG_CONF` gives a node that has no allocated configuration of
its own its boot configuration, as 3Bh does. The display adapter's node
has its PCI resources as the boot configuration only. BOXV9X (BASE
`GFX010`) asks for `ALLOC_LOG_CONF` of the node `VDD_GET_DISPLAY_CONFIG`
names in its LibMain and takes the largest memory range as its frame
buffer; with `CR_NO_MORE_LOG_CONF` its LibMain failed
([DRIVERPACK.md](../DRIVERPACK.md#installing-on-a-disk-copy)).

`ATIR3.DRV` writes seven values under the software key's `INFO` subkey
through function 3Fh during `Enable(InquireInfo)`: `ChipType`,
`Revision`, `DACType` (strings), `VideoMemory` (dword, 800000h on
86Box's 8 MB Rage Pro), `MMIO`, `Linear`, `HWCursor` (binary, one byte).

### Device IDs and registry key lengths

On 86Box build 11669 with the Rage Pro PCI and BASE, a Win16 program on
Windows 98 SE took the display node from VDD 85h. It asked CONFIGMG for
the device ID (06h/07h) and key paths (3Ch/3Dh). The size excludes the
terminating zero. See also the [published CONFIGMG service descriptions](https://patentimages.storage.googleapis.com/1d/d5/01/7ac9be47ac0546/US5748980.pdf#page=66).

| Request | Size in bytes |
|---|---:|
| PCI device ID | 66 |
| Hardware key, without and with subkey DEFAULT | 71, 79 |
| Software key, without and with subkey DEFAULT | 52, 60 |
| Software key with a 120-character subkey | 173 |

For each string of size N the test filled the output with A5h and
requested 260, 0, 1, N−1, N and N+1 bytes. With fewer than N bytes,
the service filled the entire requested prefix and returned 1Ah
(CR_BUFFER_SMALL) with carry set. Exactly N bytes gave the full string
without a terminator, AX zero and carry clear. A larger buffer gave
the same success result with a single trailing zero. The bytes after
the result were untouched. These rules also apply to our VxD entries.
The separate VMM _GetRegistryPath still counts the terminator.

After accounting for the display class instance (`Display\0004` on
Windows 98 SE, `DISPLAY\0000` on win98rw), the 36 replies matched.
BASE used buffers of 256 bytes in the mini-VDD and 260 in the Win16
driver for the software path with no subkey. Both already fit.
InquireInfo still returned zero after the change.

## 3. Disabled devices

The Windows 98 DDK's `CSCONFIGFLAG_DISABLED` (1) in a device's
`CSConfigFlags` under `HKLM\Config\<profile>\Enum\<device id>` disables
the device in that hardware profile; `CONFIGFLAG_DISABLED` (1) in
`ConfigFlags` of `HKLM\Enum\<device id>` disables it everywhere
(`regstr.h`). We read profile 0001 (the only one) and the first byte of
either value (REG_BINARY or REG_DWORD). A disabled device's node is
still made, with problem `CM_PROB_DISABLED` (22, `cfgmgr32.h`) and
status `DN_HAS_PROBLEM` (400h), and its driver is not loaded or started:
the VxD path (`driver_of`: legacy cards, PCI functions with a VxD) and
the WDM path (no NTKERN start). The display adapter and the IDE
channels keep working when disabled: the installed display driver is not
started and the desktop runs on VBE. A display driver that failed to
start gives its node problem `CM_PROB_FAILED_START` (10)
([vdd.md](vdd.md#loading-the-installed-driver)). So does a VxD that answers
`CONFIG_START` with anything but `CR_SUCCESS` and `CR_DEFAULT`; for
`CR_DEVICE_NOT_THERE` (24h) the problem is 24 (`CM_PROB_DEVICE_NOT_THERE`).
Observed in SE's `HKEY_DYN_DATA\Config Manager\Enum` keys: `Problem` 0Ah
for `MSSBLST.VXD` after CR_FAILURE, 18h for `MSOPL.VXD` and
`MSMPU401.VXD` without their chip. `CM_Get_DevNode_Status` gives status and
problem.

In win98rw's Device Manager, disabling a device sets the profile bit.
Enabling it clears bit 0 in both locations, even when only the global
`ConfigFlags` value exists. Other bits are preserved.
`test_device_flags` in [cfgtest.c](../../tests/host/cfgtest.c) covers
both cases.

## 4. User mode: CFGMGR32 and vendor API 449h

`CFGMGR32.DLL` serves the Win32 SDK's `cfgmgr32.h` calls over the
kernel's nodes:

- `CM_Locate_DevNodeA(&dn, id, flags)`: vendor API 448h (ESI = the id),
  the node handle.
- vendor API 449h: EBX = node, ESI = a 224-byte buffer that gets
  `DWORD status`, `DWORD problem` and the node's allocated configuration
  as a `CMCONFIG` (216 bytes, `configmg.h`; empty for a disabled node).
  E_FILE_NOT_FOUND for no such node. Our interface.
- `CM_Get_DevNode_Status`: status and problem from 449h.
- vendor API 44Ah: EBX = node; EBX gets the device id of the VxD that
  registered as the node's driver, E_FILE_NOT_FOUND if none did. Our
  interface, for WINMM
  ([mmsystem-drivers.md](mmsystem-drivers.md#52-which-devices-and-in-which-order)).
- `CM_Get_First_Log_Conf(&lc, dn, ALLOC_LOG_CONF or BOOT_LOG_CONF)`:
  the allocated configuration (both kinds give it), when the node has a
  resource; `CR_NO_MORE_LOG_CONF` otherwise. `CM_Get_Next_Log_Conf`
  finds no other.
- `CM_Get_Next_Res_Des`: one descriptor per range, memory, I/O, DMA,
  IRQ in that order; `CM_Get_Res_Des_Data(_Size)` gives `MEM_DES`,
  `IO_DES`, `DMA_DES` or `IRQ_DES` with the allocated values
  (`*_Alloc_*`), the range count 0 and the type the size of the range
  structure, as an allocated configuration's descriptors read in the SDK.
- Handles (our choice): a logical configuration is the node handle + 1;
  a descriptor is `52440000h` + 2 x a slot of a 64-entry ring.
- Parent, child and sibling walks still find nothing.

## 5. Legacy devices from the registry

A legacy ISA card that Windows 98's detection would find (an ESS
AudioDrive, an OPTi or Crystal codec) is installed by hand with
`DRVINST /H *ESS1681` (or `DRVINST ESSAUDIO.INF *ESS1681`). Windows 98
keeps the INF's choices (`LogConfig`, `.FactDef`) under the Enum key and
arbitrates them; that binary format is not documented and we do not
arbitrate. Our own format instead:

- DRVINST writes a string `Resources` into `HKLM\Enum\ROOT\<id>\0000`
  when the device's install section has a `LogConfig`: the
  `<section>.FactDef` resources if the INF has that section, else the
  first choice of every line of the first `LogConfig` section, e.g.
  `IO 220-22F,388-38B,330-331 IRQ 7 DMA 1` (hex ports, decimal IRQ and
  DMA; at most 4 port ranges and 2 DMA channels). A value already there
  is kept, so it can be edited to match the card's jumpers.
- At boot, after the `BLASTER` and `W98RW_WSS` nodes, CONFIGMG makes a
  node `ROOT\<id>\0000` for every such key that also has `Driver`, with
  those resources as its boot and allocated configuration, unless a node
  of that id exists already. Its driver is started as for the Sound
  Blaster (`PNP_NEW_DEVNODE`, then `CONFIG_START`); the log says
  `configmg: ROOT\<id>\0000: I/O ..., IRQ ..., DMA ... (registry)`,
  without the IRQ or the DMA if the device has none.
- The first such key whose driver key has `DevLoader` `*vdd` is the display
  node if there is no PCI one (`configmg_root_display`). It gets its node before
  the display driver is chosen: a VL-bus GD5429 (`*PNP0914`) starts its
  installed driver like a PCI card.
- Every such node (and the `BLASTER`/`W98RW_WSS` ones) gets its dynamic key
  `HKEY_DYN_DATA\Config Manager\Enum\<node handle>` with `HardWareKey`,
  `Problem` and `Status`, as on Windows 98 SE, where a Win16 driver or a
  probe finds the node of `ROOT\*ESS1681\0000` that way (VDSPROBE, G09b).
- A value that does not read (no ports, a range backwards) is logged and
  the device gets no node. An IRQ is not needed: Windows 98's `MIDI.INF`
  gives the AdLib (`*PNPB020`) ports only.

Tests: `cfgtest` (the value from TESTDRV.INF's `LogConfig`),
`settingtest` (the parser in `common/isasound.c`), and the sound runs on
QEMU, which set no `BLASTER` and so get the Sound Blaster node this way.

## 6. Range lists

Drivers and arbitrators build sets of numbers (addresses, ports) with
services 24h–2Eh, 56h, 62h and 63h (`kernel/cmrange.c`). Prototypes and
CR_ codes from the DDK's `configmg.h`; the results below are what Windows
98 SE answered to `DEVTEST.VXD` ([section 9](#9-check)).

- A list is kept in order and its ranges never touch: adding 100h–1FFh to
  a list with 200h–20Fh gives 100h–20Fh, and so does an overlap.
- `Add_Range`: CR_INVALID_RANGE when the end is before the start; with
  `CM_ADD_RANGE_DONOTADDIFCONFLICT` (1) CR_FAILURE when any value is in
  the list already. Without it an overlap is no error.
- `Delete_Range` cuts holes; deleting what is not there succeeds.
- `Test_Range_Available`: CR_SUCCESS when none of the values is in the
  list, CR_FAILURE otherwise.
- `First_Range` and `Next_Range` give CR_FAILURE at the end and for an
  empty list. The element handle is the range's address (our choice).
- `Dup`, `Intersect`, `Merge`, `Substract` and `Invert_Range_List` (0 to
  the given maximum) replace what the target held; the target may be one
  of the sources (our choice).
- `Find_Range(out, start, length, alignment mask, end, list)`: the first
  aligned place from `start` on where `length` values, up to `end`, are
  not in the list. CR_FAILURE when there is none.
- A handle that is not a list: CR_INVALID_RANGE_LIST (11h).
- `Dump_Range_List` writes the list to the kernel's log.

`Write_Range_List` and `Read_Range_List` (68h, 69h: a list in the
registry) are not there. No driver of the packs names them.

## 7. Nodes at work

A driver of a card with several functions makes a node for each
(`Create_DevNode`) and says what the function needs with basic logical
configurations. The rest is the Configuration Manager's
(`kernel/cmnode.c`). Order and arguments of the calls are SE's.

**A new node.** `Create_DevNode` only makes it. Later, from a global
event (at boot: when the drivers have initialised), the node is offered
to the VxD its driver key names:

1. No `Driver` in the hardware key: problem `CM_PROB_NOT_CONFIGURED` (1).
   Disabled ([section 3](#3-disabled-devices)): problem 22.
2. `DevLoader` `*NAME`: `PNP_NEW_DEVNODE` with `DLVXD_LOAD_DEVLOADER` to
   the VxD of that name. No such VxD: `CM_PROB_DEVLOADER_NOT_FOUND`;
   `Register_DevLoader` makes such nodes be offered again. A device loader
   of ours (`*mmdevldr`) loads the VxD of the `Driver` value. The value
   may name several VxDs, separated by commas or blanks (Creative's
   SBPCI128 has two). All are loaded in that order and each gets
   `PNP_NEW_DEVNODE`; `CONFIG_START` goes to the one that registered.
   `DevLoader` may also be a file with no `Driver` beside it (`vsgl.vxd` of the
   PowerVR PCX2): that VxD is loaded and gets `DLVXD_LOAD_DEVLOADER`, as it is its own loader.
   `*CONFIGMG` is CONFIGMG itself: the VxDs are then in `DeviceDriver`,
   and there need not be any (Aureal's Vortex).
3. `CONFIG_FILTER` to the driver that registered (`Register_Device_Driver`)
   and to the enumerators above it. Before that every basic configuration
   is copied into a filtered one, which the filter may change.
4. Resources: the first filtered configuration, by priority, all of whose
   descriptors can be met becomes the allocated one. None:
   `CM_PROB_NORMAL_CONFLICT`.
5. `CONFIG_START` with sub-function 1 (`CONFIG_START_FIRST_START`). A
   driver that refuses gets the problems of section 3 and the node loses
   its resources.
6. At the end of the boot, running nodes that a driver made get
   `CONFIG_BEGIN_PNP_MODE` (13h).

7. `CONFIG_ENUMERATE` when the driver registered as an enumerator. The
   node the call is about (`dnAboutDevNode`) is the enumerator's own:
   Aureal's VxD makes no child otherwise.

A driver that registers a second time for a running node is started at
once, inside `Register_Device_Driver`, with sub-function 0 (SE).

**Names of children.** A name with one backslash (`VIRTUAL\SSC-SBEmu`) has
no instance; the node gets its parent's id for one, `&` for the
backslashes, all in capitals. Its hardware key gets `HardwareID` = the
name without the instance and `Capabilities` = 14 00 00 00 when the
driver writes none.

**Functions listed in the registry.** With `Enumerator` = `*CONFIGMG` in
the driver key CONFIGMG makes the children: for `Child0000`, `Child0001`…
below the parent's hardware key a node `MF\CHILDnnnn\<parent's id>` with
that key's `HardwareID`. `ResourceMap` holds the numbers of the parent's
resources the child gets, the IRQ counted first. `MFFlags` and
`VaryingResourceMap` (parts of a range) are not read.

**A driver installed later.** `DRVINST` starts such a node at once with
vendor API 44Bh (`Setup_DevNode`, EBX = node); the VxD is then read
through the kernel's file system instead of DOS.

**What is taken.** Memory: RAM, FEC00000h and up, the BARs of all PCI
functions and what nodes were given. Ports: the PC's own (DMA, PIC,
timer, keyboard, IDE, VGA, floppy, PCI configuration), the serial and
parallel ports of the BIOS data area, BARs and nodes. IRQ: 0, 1, 2, 6, 8,
12–15, the serial ports', PCI lines (shareable) and nodes. DMA: 2, 4 and
nodes. A line is shared only between users that are all shareable
(`IRQ_DES` flags bit 0) and triggered the same way (bit 1: level). On SE
the ports of a CM8338 that asked for IRQ 5 shareable but edge triggered
got the next configuration's line when a PCI card had 5. The size of a BAR is guessed from its alignment, at most 64 MiB
or 256 ports, because a device in use must not have its BAR written to
(our choice).

`Query_Arbitrator_Free_Size` and `_Data`: 4 bytes for memory and ports, a
range list **of what is taken** that the caller frees; 1 byte for DMA, a
bit for each free channel; 24 bytes for IRQ: free lines, shareable lines
(words), the number of users of each line (16 bytes), the lines that are
level triggered. Which lines and ranges are free depends on the machine.

**Stopping and starting.**

| Service | What the drivers get |
|---|---|
| 0Ch `Query_Remove_SubTree` | `CONFIG_TEST` (sub 1) to each running node, children first, then `CONFIG_TEST_SUCCEEDED`. A refusal: CR_REMOVE_VETOED |
| 40h `Disable_DevNode` | `CONFIG_TEST` (sub 0) unless flags ask not to, a refusal is CR_NOT_DISABLEABLE; `CONFIG_TEST_SUCCEEDED`; `CONFIG_STOP` (sub 1). Problem 22. A node that is not running: CR_SUCCESS, no calls |
| 41h `Enable_DevNode` | later, from an event: `CONFIG_START` (sub 0), without a new filter call |
| 0Dh `Remove_SubTree` | nobody is asked: `CONFIG_PREREMOVE`, `CONFIG_PREREMOVE2`, `CONFIG_REMOVE`; no `CONFIG_STOP`. The handle is invalid afterwards. A node of a device the kernel found stays (our choice) |
| 12h `Reenumerate_DevNode`, 35h `Setup_DevNode` | the enumerator is asked for its children, the node is offered again |
| 32h `Reset_Children_Marks`, 33h `Remove_Unmarked_Children` | children not made again between the two are removed |

A driver sets `DN_REMOVABLE`, `DN_DISABLEABLE` and `DN_APM_DRIVER` in the
flags of `Register_Device_Driver`. Once set they stay with the node, also
when it registers again without them. Neither service refuses for want of
the first two: SE asks the driver and goes on.

**The rest.**

- `Modify_Res_Des` gives a new handle, or the old one when the size stays
  the same (our choice; SE's differs in value only). A descriptor keeps
  its place in the list.
- `Add_ID` adds to `HardwareID` (flags 0) or `CompatibleIDs` (1) of the
  hardware key, separated by commas, once each.
- `Set_Bus_Info` and `Get_Bus_Info`: a type and any number of bytes.
  Too small a buffer is no error: the size needed comes back and nothing is
  copied. A PCI function has type 4 and 4 bytes, bus and device/function;
  an ISA Plug and Play device [type 10h](isapnp.md#3-the-nodes-as-on-se).
- `Get_HW_Prof_Flags`, `Set_HW_Prof_Flags`: `CSConfigFlags` of the device
  in a profile, 0 being the current one. No value: 0.
- `Read_Registry_Log_Confs` succeeds without adding anything. Windows'
  binary `LogConfig` is not read (section 5); a node that has one is
  logged.
- `Broadcast_Device_Change_Message(wParam, lParam, flags)`: every
  top-level window gets WM_DEVICECHANGE with `wParam` at application
  time ([vxd-services.md](vxd-services.md#21-application-time-and-posted-messages)).
  `lParam` is NULL or points to a `DEV_BROADCAST_` structure, which begins
  with its size; the windows get a copy. A 16-bit window would get the
  flat address too (our choice). Checked by APPYTEST.

## 8. Power states of a node

`CM_POWERSTATE_D0` to `D3` are the bits 0–3. Observed on SE:

- A node starts in D0 and can do D0 only. `Set_DevNode_PowerCapabilities`
  replaces that once; after that each call keeps the states all callers
  named. D0 is always there. Bits above Fh: CR_INVALID_DATA (1Fh).
- `Set_DevNode_PowerState` to a state the node does not have succeeds and
  changes nothing. To one it has: CR_FAILURE unless the driver
  registered as `DN_APM_DRIVER`. Then the driver gets `CONFIG_APM` (8) with
  sub-function 80000006h (D0) to 80000009h (D3).
- A node in D1–D3 is put into D0 before `CONFIG_STOP`.

Nothing changes a PCI function's own power registers; the driver does
that.

## 9. Check

`DEVTEST.VXD` and `DEVTEST.COM` (`tests/svctest/`) call all of the above
but the broadcast and print what comes back and which calls the drivers
get. `make test-vxd` runs them, and so does `test.img`; they pass on
Windows 98 SE as well. The answers differ where the machine does: free
IRQs, DMA channels and memory.
