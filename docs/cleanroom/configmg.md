# CONFIGMG for display drivers: PCI devnode and the 16-bit API

What the configuration manager (VxD id 33h) offers Windows 98 display
drivers beyond the services of [vxd-services.md](vxd-services.md). Written
from the DDK's `configmg.h` names and from observed behaviour of the
Windows 98 ATI driver (`ATIR3.DRV`, mini-VDD `ATIR3.VXD`) under our kernel
in 86Box. The vendor code was not disassembled; what follows comes from
call logs, registry traffic and I/O traces (docs/CLEANROOM.md).

## 1. The display adapter's devnode

Windows 98's PCI enumerator names a device

    PCI\VEN_vvvv&DEV_dddd&SUBSYS_ssssssss&REV_rr\BUS_bb&DEV_dd&FUNC_ff

(hex, upper case). The kernel makes one such node for the first PCI
device of class 03h (display) on bus 0 or on a bus right behind a
PCI-to-PCI bridge of bus 0 (the AGP slot). Its boot configuration holds
the memory and I/O ranges of its base address registers (sized by
writing all ones and reading the mask back) and its interrupt line.

The node handle is the one `DISPLAYINFO.diDevNodeHandle` reports (VDD
API 85h, VDD service 14h).

A display driver finds its registry keys from that handle:

1. `HKEY_DYN_DATA\Config Manager\Enum\<handle as 8 hex digits>` with
   `HardWareKey` (the node's id), `Problem` (0) and `Status`;
2. `HKLM\Enum\<HardWareKey>` with `Driver` = `Display\0000`;
3. `HKLM\System\CurrentControlSet\Services\Class\Display\0000`.

DRVINST writes the hardware key under the hardware id the INF matched
(`PCI\VEN_1002&DEV_4742`), not under the full id with subsystem and bus
position. Our choice: when `HKLM\Enum\<full id>` has no `Driver`, the
values of the first subkey of `HKLM\Enum\PCI\VEN_v&DEV_d` that has one
are copied there at boot.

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

Our choice: arguments are read from SS:BP+4 on. The result (a CR_ code)
goes back in AX, CF clear. Function 0 answers 0400h (version 4.00).

Functions served (others answer CR_FAILURE and are logged once): 02h-0Ah
(locate, parent/child/sibling, id size and id, depth, private dwords),
1Ah, 1Bh, 1Fh, 21h, 22h (log confs and resource descriptors), 36h
(status), 3Bh (allocated configuration), 3Ch-3Fh (devnode key size and
name, read and write registry values), 44h (bus information).

`ATIR3.DRV` writes seven values under the software key's `INFO` subkey
through function 3Fh during `Enable(InquireInfo)`: `ChipType`,
`Revision`, `DACType` (strings), `VideoMemory` (dword, 800000h on
86Box's 8 MB Rage Pro), `MMIO`, `Linear`, `HWCursor` (binary, one byte).
