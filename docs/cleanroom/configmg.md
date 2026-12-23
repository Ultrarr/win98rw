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
name, read and write registry values), 44h (bus information).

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
