# Native Windows 98 sound drivers (16-bit MMSYSTEM installable drivers)

This is the specification that `w32/winmm/drv16.c`, the MMSYSTEM and USER
pieces of `w16/user16.c` and the kernel changes for nested execution follow.
It is written from public documentation (the Windows 3.1/95 SDK and DDK
references for installable drivers and the multimedia device messages, the
Win95 DDK VMM/VDMAD reference pages) and from what drivers did when run in
our system and QEMU. No Microsoft code was disassembled or decompiled.

## 1. What a sound card installs

A Windows 98 sound card INF installs, for one device node:

- a VxD (the "kernel" part: ports, IRQ, DMA), named by `Driver=` in the
  card's driver key `HKLM\System\CurrentControlSet\Services\Class\MEDIA\NNNN`,
  often with `DevLoader=mmdevldr.vxd`;
- one or more 16-bit DLLs (`.DRV`) listed under
  `...\MEDIA\NNNN\Drivers\wave\<file>`, `\midi\<file>`, `\mixer\<file>`,
  `\aux\<file>`, each with `Driver=<file>`.

The device node is the `HKLM\Enum` key whose `Driver` value names
`MEDIA\NNNN`. The `.DRV` talks to its VxD through the VxD's protected-mode
API (INT 2Fh AX=1684h) and gets the devnode from the messages below.

## 2. The driver's entry points

A `.DRV` is an NE DLL. MMSYSTEM loads it like any DLL (LibMain runs with
DI = instance, DS = data segment, CX = heap size, ES:SI = command line;
C start-up code reads the command line, so ES:SI must point to an empty
string) and calls these exported names:

| Export | Arguments (Pascal, pushed left to right) | Use |
|---|---|---|
| `DriverProc` | `DWORD dwDriverId, HDRVR hDriver, WORD msg, LPARAM l1, LPARAM l2` (16 bytes) | driver life |
| `wodMessage` | `WORD id, WORD msg, DWORD dwUser, DWORD p1, DWORD p2` (16 bytes) | wave out |
| `widMessage` | same | wave in |
| `modMessage`, `midMessage`, `mxdMessage`, `auxMessage` | same | MIDI out/in, mixer, aux (not used yet) |

So after the prologue (`push bp; mov bp, sp`, far return address at bp+2)
a device entry sees p2 at bp+6, p1 at bp+10, dwUser at bp+14, msg at bp+18,
id at bp+20. Return value in DX:AX.

### 2.1 DriverProc messages

`DRV_LOAD` 1, `DRV_ENABLE` 2, `DRV_OPEN` 3, `DRV_CLOSE` 4, `DRV_DISABLE` 5,
`DRV_FREE` 6. Load and open return non-zero on success. Shutdown order is
close, disable, free. Messages a driver does not handle go to
`DefDriverProc` (USER.255), which returns 1 for load/free/enable/disable/
open/close and 0 for the rest.

### 2.2 Device messages (common to `wod` and `wid`)

`WIDM_x = WODM_x + 47` for the shared ones.

| msg | wod | wid | Notes |
|---|---|---|---|
| 100 `DRVM_INIT` | yes | yes | p2 = devnode (Plug and Play driver) |
| 101 `DRVM_EXIT` | yes | yes | p2 = devnode |
| 103 `DRVM_ENABLE` (init + 3) | yes | yes | p2 = devnode; a PnP driver starts its hardware here |
| 3 / 50 GETNUMDEVS | yes | yes | p1 = devnode; a non-PnP driver ignores it |
| 4 / 51 GETDEVCAPS | yes | yes | see 2.3 |
| 5 / 52 OPEN | yes | yes | p1 = `WAVEOPENDESC16 *`, p2 = flags; dwUser points to a DWORD the driver fills with its instance |
| 6 / 53 CLOSE | yes | yes | |
| 7 / 54 PREPARE, 8 / 55 UNPREPARE | yes | yes | a driver may return 8 (`MMSYSERR_NOTSUPPORTED`): the caller then sets/clears `WHDR_PREPARED` itself |
| 9 WRITE | yes | | p1 = header (16:16) |
| 56 ADDBUFFER | | yes | p1 = header |
| 10 PAUSE, 11 RESTART | yes | | |
| 57 START, 58 STOP | | yes | |
| 12 / 59 RESET | yes | yes | all headers come back done |
| 13 / 60 GETPOS | yes | yes | p1 = `MMTIME16 *` {WORD wType; DWORD value; pad}, p2 = its size |

`WAVEOPENDESC16` = {HWAVE hWave; LPWAVEFORMAT lpFormat (16:16);
DWORD dwCallback; DWORD dwInstance; WORD uMappedDeviceID; DWORD dnDevNode}.
`WAVE_FORMAT_QUERY` (1) in the flags asks only whether the format would
open; the driver must not touch dwUser's DWORD as a real open does, so a
host keeps the instance of the real open separate.

The 16-bit wave header is packed on bytes: {lpData 16:16, dwBufferLength,
dwBytesRecorded, dwUser, dwFlags, dwLoops, lpNext 16:16, reserved}. Flags:
DONE 1, PREPARED 2, BEGINLOOP 4, ENDLOOP 8, INQUEUE 10h.

### 2.3 GETDEVCAPS with a device node

For a Plug and Play driver (one that got a devnode in DRVM_INIT) the
caller passes p1 = a pointer to an `MDEVICECAPSEX` {DWORD cbSize; LPVOID
pCaps (16:16)} and p2 = the devnode; the driver fills `*pCaps` up to
cbSize. Without a devnode the plain form is used: p1 = caps pointer,
p2 = its size. Our test driver tells the two apart by p2 >= 100h.

### 2.4 Sequence the host uses

`DRV_LOAD`, `DRV_ENABLE`, `DRV_OPEN` (DriverProc); then per side
`DRVM_INIT(devnode)`, `DRVM_ENABLE(devnode)`, `GETNUMDEVS(devnode)` (a
retry with 0 if it answers 0), `GETDEVCAPS`. Playing: open, then about
20 ms pieces in 4 headers written in turn; a header with DONE set is
refilled and written again. The position comes from GETPOS with
`TIME_BYTES` (4). Pause latches the position it had. At process end:
reset and close each open side, `DRVM_EXIT`, `DRV_CLOSE`, `DRV_DISABLE`,
`DRV_FREE`.

## 3. What a driver calls

Seen imported by the sound drivers of the driver pack and Windows 98's own
(names from their import tables, meanings from the SDK):

- MMSYSTEM: `DriverCallback` (MMSYSTEM.31, 22 bytes: dwCallback, uFlags,
  hDevice, msg, dwUser, p1, p2; DCB_NULL 0, DCB_WINDOW 1 posts msg to the
  window, DCB_FUNCTION 3 calls the 16:16 function with (hDevice, msg, dwUser,
  p1, p2), DCB_EVENT 5 sets an event), `timeGetTime`, `mmio*` (for their
  own resources), `midiOutGetNumDevs/GetDevCaps`.
- USER: `DefDriverProc`, `MessageBox` (configuration warnings; a headless
  test run answers OK), `DialogBox`/`EndDialog`/`GetDlgItem`/
  `SendDlgItemMessage`/`SetDlgItemText` (configuration dialogs, not shown),
  `WinHelp` (fails: no help viewer), `FindWindow`, `RegisterWindowMessage`.
- KERNEL: `GlobalAlloc` of more than 64 KiB (huge blocks: consecutive
  selectors 8 apart, tile i based at 64 KiB * i), `Yield`, `SetErrorMode`,
  `OpenFileEx`, private profile strings.

## 4. VxD side: what the kernel must give

The `.DRV` calls its VxD's PM API; the VxD then works in the context of
the calling 16-bit program and calls it back at interrupt time. Facts
from the Win95 DDK reference and observed use:

- **_BuildDescriptorDWORDs** without `BDDExplicitDPL` builds a descriptor
  with the DPL of protected-mode applications (3); with the flag the DPL
  comes from the caller's flags. A VxD that builds a selector to its own
  system memory and hands it to the `.DRV` relies on that, and then the
  pages behind a DPL 3 selector must be reachable from ring 3 (Windows 9x
  system-arena memory is user-accessible). Our kernel marks the pages of
  any present DPL 3 data/code descriptor it allocates or sets as user
  pages (`mm_user_range`).
- **VDMAD_Phys_Unmask_Channel** takes the DMA handle in EDX and the VM in
  EBX; `VDMAD_Phys_Mask_Channel` takes the handle in EAX.
- **Begin_Nest_Exec / End_Nest_Exec**: nested execution runs in protected
  mode when a protected-mode application runs in the VM, on a locked PM
  stack, whatever mode the VM was in when the event came; End_Nest_Exec
  returns to the mode, registers and stack saved by Begin. Nested calls
  inside nested execution use the stack below the current one.
  `Simulate_Far_Call` and friends address the PM client stack (16- or
  32-bit by the B bit of SS).
- **PM application begin/end** (`Begin_PM_App` 15h / `End_PM_App` 16h
  control messages) are broadcast when a DPMI client enters PM and when it
  ends. A VxD that still calls back a PM address of an ended client is not
  followed (logged and skipped).

Devnodes: a PCI function whose registry driver is a VxD gets a CONFIGMG
node with its PCI resources as boot and allocated configuration (PCI
command register I/O, memory, bus master on); a Windows Sound System codec
named by `W98RW_WSS=A I D` gets `ROOT\*PNPB007\0000` (codec ports A/8,
AdLib 388h/4, IRQ, DMA), as Windows 98's detection would have made it.
Both are started at the end of the boot like the BLASTER node. Vendor API
448h (ESI = device id string) returns the node handle in EBX for WINMM.

## 5. Known limits (observed)

- QEMU's `es1370` device implements its registers only as 32-bit accesses
  and drops byte writes at unaligned offsets (for example the byte at
  C021h that carries the interrupt enable). Drivers that write bytes
  (Windows 98's ES1370 driver does) get no interrupts in QEMU; this is an
  emulator limit, not a host one.
- Windows 98's `MSSNDSYS` WSS driver expects a WSS ID port, which QEMU's
  `cs4231a` does not have, and fails CONFIG_START.
- Recording is implemented but unverified with a native driver: QEMU's
  sb16 has no ADC.
