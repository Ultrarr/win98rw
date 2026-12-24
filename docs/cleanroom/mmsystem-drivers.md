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
string). A LibMain that returns 0 makes the load fail and the module is
freed; the driver gets no messages (ES1688.DRV does this when it cannot
work with its VxD, after its own message box). MMSYSTEM then calls these
exported names:

| Export | Arguments (Pascal, pushed left to right) | Use |
|---|---|---|
| `DriverProc` | `DWORD dwDriverId, HDRVR hDriver, WORD msg, LPARAM l1, LPARAM l2` (16 bytes) | driver life |
| `wodMessage` | `WORD id, WORD msg, DWORD dwUser, DWORD p1, DWORD p2` (16 bytes) | wave out |
| `widMessage` | same | wave in |
| `modMessage`, `mxdMessage` | same | MIDI out, mixer (section 6) |
| `midMessage` | same | MIDI in (section 5.3) |
| `auxMessage` | same | aux (not called: WINMM's aux devices use the card's mixer) |

So after the prologue (`push bp; mov bp, sp`, far return address at bp+2)
a device entry sees p2 at bp+6, p1 at bp+10, dwUser at bp+14, msg at bp+18,
id at bp+20. Return value in DX:AX.

### 2.1 DriverProc messages

`DRV_LOAD` 1, `DRV_ENABLE` 2, `DRV_OPEN` 3, `DRV_CLOSE` 4, `DRV_DISABLE` 5,
`DRV_FREE` 6. Load and open return non-zero on success. SE opens a
Plug and Play driver with lParam2 = the devnode, once before each class
of its devices (MIDI, wave, mixer, auxiliary), and dwDriverIdentifier =
the driver handle; the driver answers 1 each time. Shutdown order is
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
| 3 / 50 GETNUMDEVS | yes | yes | p1 = devnode; p2 = the devices' name in `MediaResources`, a string (16:16): the driver file in lower case and the class instance, `sb16snd.drv<0010>` for `MEDIA\0010`; a non-PnP driver ignores both |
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

`DRV_LOAD`, `DRV_ENABLE`, `DRV_OPEN(lParam2 = devnode)` (DriverProc,
once); then per side `DRVM_INIT(devnode)`, `DRVM_ENABLE(devnode)`,
`GETNUMDEVS(devnode, name)` (a retry with 0, 0 if it answers 0),
`GETDEVCAPS`. Playing: open, then pieces in headers written in turn; a
header with DONE set is refilled and written again. The position comes
from GETPOS with `TIME_BYTES` (4). Pause latches the position it had;
`waveOutReset` sends RESET. At process end:
reset and close each open side, `DRVM_EXIT`, `DRV_CLOSE`, `DRV_DISABLE`,
`DRV_FREE`.

For `waveOut` the pieces are 40 ms in up to 8 headers and hold only what
the program wrote; while DirectSound mixes they are 20 ms in 4 headers,
unless the driver holds blocks of its own. Observed with real drivers on
Windows 98 SE, and why:

- `EAPCI95.DRV` plays from four blocks of 62 ms. When it starts it fills
  them from the headers it has by then, and afterwards one block at each
  interrupt. With less than about 250 ms queued it plays silence in
  between, on SE too. A start from idle is therefore sent as PAUSE, the
  headers, RESTART.
- DONE says that the driver copied a header, not that it was heard: the
  first ones come back at once, later ones up to a block after their end.
  A header of a program is done when the count passed its end, the last
  one also has to be back.
- The byte count can lie inside a frame (`EAPCI95.DRV`: one too many), so
  it is rounded down to whole frames. `SB16SND.DRV`'s starts most of a
  block ahead after a pause in the data and ends at the bytes submitted.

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
  returns to the mode, registers and stack saved by Begin. A callback on
  that stack can interrupt the driver in a call of ours, so what W16HOST
  calls back in turn (the MIDI input entry, 5.3) stays on the stack the
  callback came on. `timeGetTime` for 16-bit code only reads the clock:
  WINMM's pump would enter the driver again. Nested calls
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

## 5. MIDI output and the mixer

Which drivers: the wave driver itself when it exports `modMessage` or
`mxdMessage`, then the files of the card's `Drivers\midi` and
`Drivers\mixer` keys (loaded and opened through their `DriverProc` like
the wave driver), then `W98RW_DRV16MORE=FILE.DRV` (by hand, for tests),
then the `Drivers\midi` files of every other `MEDIA` key. Each gets
`DRVM_INIT` and `DRVM_ENABLE` with the devnode of its own card, like the
wave entry points. Mixer lines come from the wave driver's card only.

### 5.1 `modMessage`

| msg | Arguments | Notes |
|---|---|---|
| 1 `MODM_GETNUMDEVS` | p1 = devnode | |
| 2 `MODM_GETDEVCAPS` | p1 = `MDEVICECAPSEX` and p2 = devnode, or p1 = `MIDIOUTCAPS`, p2 = size | as for wave (2.3) |
| 3 `MODM_OPEN` | dwUser = 16:16 DWORD the driver puts its instance in; p1 = `MIDIOPENDESC` (`WORD hMidi; DWORD dwCallback, dwInstance; WORD uMappedDeviceID; DWORD dnDevNode, cIds`: dnDevNode at offset 12, as SE passes it), p2 = flags | we open with `CALLBACK_NULL`; SB16SND answers `MMSYSERR_BADDEVICEID` (2) when dnDevNode is not its node |
| 4 `MODM_CLOSE` | | `midiOutClose` sends it alone, without `MODM_RESET` (observed on SE); for a program that ended with the device open WINMM resets first (our choice) |
| 5 / 6 `MODM_PREPARE` / `UNPREPARE` | p1 = `MIDIHDR`, p2 = size | `MMSYSERR_NOTSUPPORTED`: MMSYSTEM marks it prepared itself |
| 7 `MODM_DATA` | p1 = the message, status in the low byte | a whole message: running status is filled in before |
| 8 `MODM_LONGDATA` | p1 = `MIDIHDR` (Windows 95 layout, 64 bytes: data, length, recorded, user, flags, next, reserved, offset, 8 reserved), p2 = size | done when the driver sets `MHDR_DONE` (1) |
| 9 `MODM_RESET` | | all notes off |
| 10 / 11 `MODM_GETVOLUME` / `SETVOLUME` | p1 = 16:16 DWORD / the volume (left low word) | the device node (without it `EAPCI95.DRV` answers `MMSYSERR_BADDEVICEID`) |

Messages from `DRV_USER` (4000h) up are the driver's own; `midiOutMessage`
passes them on with their numbers as they are.

The devices come before WINMM's own (the chips belong to the driver):
with a native driver that has MIDI devices, WINMM lists only those, as
with a WDM driver's MIDI pin.

### 5.2 Which devices, and in which order

Observed on Windows 98 SE with `SB16.VXD` (`SB16SND.DRV`, `SBFM.DRV`) and
with `MSSBLST.VXD`, `MSOPL.VXD` and `MSMPU401.VXD`
([testing/sound.md](../testing/sound.md#sound-blaster-midi-devices-against-windows-98-se)):

- An AdLib (`*PNPB020`, `MSOPL.DRV`) and an MPU-401 (`*PNPB006`,
  `MSMPU401.DRV`) are cards of their own next to the Sound Blaster. They
  are there without any wave driver too, so WINMM hosts them also when
  another backend plays, unless `W98RW_SOUND` names one.
- A card whose node has a problem (its VxD did not start) has no devices.
- The devices of the driver loaded last come first: "Roland MPU-401"
  before "Yamaha OPL2/OPL3 Synthesis", "SB16 MIDI Out [330]" before
  "Creative Music Synth [220]".
- `MIDI_MAPPER` plays on the first device that is not a port
  (`MOD_MIDIPORT`), the FM synthesizer here. `W98RW_MIDI=mpu` takes the
  port.
- `DRV_QUERYDRIVERIDS` (804h) through `midiOutMessage` or `midiInMessage`:
  p1 = 16:16 WORD array, p2 = 16:16 WORD with its room. The first WORD
  gets the device id of the VxD that took the device's node, the count
  becomes 1; with a count of 0 nothing is written. While a driver gets
  `DRVM_ENABLE`, device 0 is its own: `SBFM.DRV`, `MSOPL.DRV` and
  `MSMPU401.DRV` ask then, get their VxD's PM API entry with the id, and
  have no devices if the call fails.

### 5.3 `midMessage`

The MIDI input devices of the same drivers (the wave driver and the
card's `Drivers\midi` files). Message numbers and structures are those of
the Windows 95 DDK (`mmddk.h`); the observed behaviour is from Windows 98
SE with the Sound Blaster 16 driver on 86Box, MIDITEST
([testing/sound.md](../testing/sound.md#midi-input-on-86box-f03)).

| msg | Arguments | Notes |
|---|---|---|
| 53 `MIDM_GETNUMDEVS` | p1 = devnode | as for output |
| 54 `MIDM_GETDEVCAPS` | `MDEVICECAPSEX` + devnode, or `MIDIINCAPS` (`WORD wMid, wPid, vDriverVersion; char szPname[32]; DWORD dwSupport`, 42 bytes) + size | |
| 55 `MIDM_OPEN` | dwUser = 16:16 DWORD for the instance; p1 = `MIDIOPENDESC` as for output; p2 = flags | the driver reports through `DriverCallback(dwCallback, HIWORD(flags), hMidi, msg, dwInstance, p1, p2)`; a second open of the device: `MMSYSERR_ALLOCATED` |
| 56 `MIDM_CLOSE` | | `MIDIERR_STILLPLAYING` while a buffer is queued |
| 57 / 58 `MIDM_PREPARE` / `UNPREPARE` | p1 = `MIDIHDR`, p2 = size | `MMSYSERR_NOTSUPPORTED`: MMSYSTEM marks it prepared itself |
| 59 `MIDM_ADDBUFFER` | p1 = `MIDIHDR` (64 bytes, as 5.1) | for system exclusives; the driver sets `MHDR_INQUEUE` itself and refuses a header that already has it (`MIDIERR_STILLPLAYING`, SB16SND), so the caller clears it |
| 60 `MIDM_START` | | time stamps count from here |
| 61 `MIDM_STOP` | | input is dropped until the next start; a buffer half filled comes back |
| 62 `MIDM_RESET` | | stops and gives every queued buffer back, done |

What the driver reports (p1, p2 of the callback): `MIM_OPEN` 3C1h and
`MIM_CLOSE` 3C2h (0, 0), from inside MIDM_OPEN and MIDM_CLOSE;
`MIM_DATA` 3C3h (the message with running status filled in, status in
the low byte; the time stamp in ms since MIDM_START); `MIM_LONGDATA`
3C4h (the 16:16 header, the stamp of the exclusive's first byte),
`MIM_ERROR` 3C5h and `MIM_LONGERROR` 3C6h alike. A system exclusive
fills the queued buffers in order and each comes back when it is full or
holds F7h, all with the same stamp. On Windows 98 SE a buffer returned
by MIDM_RESET has `dwBytesRecorded` 0 and stamp 0, and the program sees
those callbacks before `midiInReset` returns.

How we call it: WINMM opens with `CALLBACK_FUNCTION` and, as dwCallback,
the 16:16 address of W16HOST's private entry `MMSYSTEM.2001`
(`W98RW_MIDIINCB`), which takes the five callback arguments and only
puts them in WINMM's queue (the driver may call at interrupt time). The
pump, and the calls after which a driver answers at once (open, stop,
reset, close), hand the queue to the program: `MIM_LONGDATA`'s header is
the program's, with `dwBytesRecorded` and `MHDR_DONE` from ours. Each
program buffer is lent to the driver as a 16-bit header of ours over the
program's data (a selector while the driver has it). `midiInMessage`
passes the driver's own messages (from `DRV_USER`) on, numbers only.

### 5.4 `mxdMessage`

`MXDM_GETNUMDEVS` 1, `MXDM_OPEN` 3 (dwUser = 16:16 DWORD for the
instance, p1 = `MIXEROPENDESC`: `WORD hmx; LPVOID reserved; DWORD
dwCallback, dwInstance, dnDevNode`), `MXDM_CLOSE` 4, `MXDM_GETLINEINFO` 5,
`MXDM_GETLINECONTROLS` 6, `MXDM_GETCONTROLDETAILS` 7,
`MXDM_SETCONTROLDETAILS` 8: p1 = the structure as 16:16, p2 = the
`MIXER_*` flags, dwUser = the instance. The 16-bit structures are the
32-bit ones packed on bytes, with `WORD` for `UINT` (the `Target` part of
`MIXERLINE`: `vDriverVersion` is a `WORD`) and 16:16 pointers.

WINMM's mixer keeps its own five lines (master, wave, MIDI, CD, line;
[mixer.c]). At start it looks up the driver's line of each component type
(`MIXER_GETLINEINFOF_COMPONENTTYPE`: `DST_SPEAKERS` 4, `SRC_WAVEOUT`
1008h, `SRC_SYNTHESIZER` 1004h, `SRC_COMPACTDISC` 1005h, `SRC_LINE`
1002h) and on it the volume and mute controls
(`MIXER_GETLINECONTROLSF_ONEBYTYPE`, `VOLUME` 50030001h, `MUTE`
20010002h). When a line's volume changes it is sent with
`MXDM_SETCONTROLDETAILS` (`MIXERCONTROLDETAILS_UNSIGNED` per channel,
scaled to the control's minimum..maximum), the mute as a `BOOLEAN`. The
master and wave volumes the driver's mixer has are no longer applied to
the samples by WINMM.

## 6. Known limits (observed)

- QEMU's `es1370` device implements its registers only as 32-bit accesses
  and drops byte writes at unaligned offsets (for example the byte at
  C021h that carries the interrupt enable). Drivers that write bytes
  (`EAPCI.VXD` does) get no interrupts there. With the
  [model corrected](../testing/sound.md#es1370-audiopci-on-qemu-against-windows-98-se-g07)
  the driver plays.
- Windows 98's `MSSNDSYS` WSS driver expects a WSS ID port, which QEMU's
  `cs4231a` does not have, and fails CONFIG_START.
- Recording works with Yamaha's DS-XG driver on 86Box
  ([RECTEST](../testing/sound.md)). With a Sound Blaster driver it is
  unverified: QEMU's sb16 has no ADC.
