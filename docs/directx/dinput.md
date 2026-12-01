# DirectInput in win98rw

`DINPUT.DLL` (DirectInput 3 to 7) and `DINPUT8.DLL` (DirectInput 8),
stage DX-4 of [plan.md](plan.md). Both are built from `w32/dinput/`
(`DI8BUILD` makes the second) and are private DLLs, a copy in each
process: `DINPUT.DLL` at 6D000000h, `DINPUT8.DLL` at 6D200000h.

Sources of the behaviour: the DirectX SDK documentation (the DirectInput
reference, "Device Data Formats", "Buffered and Immediate Data",
"Cooperative Levels", "Action Mapping"), the SDK headers as mingw-w64
ships them, and Wine's dinput conformance tests for the error codes.
No Microsoft code was looked at. Undocumented choices are marked "our
choice" in the code and listed below.

## Layers

```
 game ── IDirectInput(2/7/8) A/W ── IDirectInputDevice(2/7/8) A/W      main.c, dev.c
                                         │ data format, state, buffer,
                                         │ properties, cooperation       dev.c
                                         │ (one implementation per DLL,
                                         │  struct dikind per device kind)
              keyboard, mouse ───────────┤                               kbm.c
                                         │
 kernel: input queue (vendor API 410h-413h)                              kernel/input.c
   keys from port 60h as the focused VM gets them (VKD's trap)
   PS/2 mouse: the kernel's own driver on IRQ 12, when no DOS driver has it
 USER32: exclusive keyboard/mouse, cursor, INT 33h for a DOS mouse driver  w32/user32/msg.c
```

### The kernel's input queue (`kernel/input.c`)

DirectInput must see key releases and raw mouse movement, which window
messages do not carry in our USER32 (it reads keys from INT 16h). So the
kernel keeps its own queue:

- **Keys.** Every byte the keyboard controller hands to the focused VM
  passes the kernel: port 60h is always trapped for V86 code (as
  Windows 98's VKD does), and with several VMs the kernel reads it on
  IRQ 1 itself. Set 1 scan codes become DirectInput key codes: the code,
  plus 80h after an E0h prefix (`DIK_RIGHT` = E0h 4Dh = CDh), and
  E1h 1Dh 45h (Pause) is `DIK_PAUSE` (C5h). The fake shifts some
  keyboards send around the grey keys (E0h 2Ah, E0h 36h), the keyboard's
  own answers (FAh, FEh, EEh, 00h, FFh) and typematic repeats are not
  events. A bitmap holds which keys are down.
- **Mouse.** When nobody uses the PS/2 auxiliary port (no DOS mouse
  driver turned it on: the aux interrupt bit of the 8042 command byte is
  clear), function 413h starts the kernel's driver: aux port on, defaults
  (`F6h`), the IntelliMouse knock (sample rates 200, 100, 80, then the ID
  must be 3) for a wheel, 100 samples a second, stream mode (`F4h`). The
  kernel takes IRQ 12 (the line never reaches a VM, like the IRQs of
  `kdrv.c`), assembles 3- or 4-byte packets (resynchronising on bit 3 of
  the first byte and after 40 ms of silence), and turns each into one
  event: buttons, dx, dy (down positive), dz (120 per notch, away from
  the user positive). Running sums of the movement let a reader that fell
  behind compute the state exactly. The driver stops when the Win32
  client ends.
- One ring of 256 events of 16 bytes is shared by all readers; each
  reader (each acquired device) keeps the sequence number it wants next.
  The vendor API is documented at the top of `kernel/input.c`.

With a DOS mouse driver (CuteMouse on a laptop), the kernel stays off the
port and DINPUT reads the driver's motion counters (INT 33h AX=0Bh,
mickeys) and buttons through USER32's `W98RW_MouseRaw`, at each poll
(our choice: two PS/2 drivers would fight over the port).

### Devices (`dev.c`)

A device is one `struct didev` behind two interface pointers (ANSI and
Unicode), whatever the version: the method tables of `IDirectInputDevice`,
`2`, `7` and `8` are each the previous one plus methods at the end, so one
table per character set serves all. `DINPUT.DLL` answers the
`IDirectInputDevice`/`2`/`7` IIDs, `DINPUT8.DLL` only the `8` ones.

- **Objects.** Each kind of device (`struct dikind`) lists its objects:
  type and instance (`DIDFT_*`), GUID, offset in the device's own format,
  name. The keyboard has the 105 keys of a PC/AT enhanced keyboard with
  the Windows keys (instance = DIK code); the mouse has X, Y, the wheel
  (instances 0 to 2, relative axes) and three buttons (instances 3 to 5).
- **Data format.** `SetDataFormat` matches each entry of the program's
  format to the first unused object of the asked type and instance (and
  GUID, and aspect, when given); an entry that finds none fails unless it
  is `DIDFT_OPTIONAL`. Offsets must fit and axes be 4-byte aligned. The
  result is one offset per object.
- **State.** Input arrives as changes of objects (`di_input`): buttons 80h
  or 0, relative axes as movement. `GetDeviceState` writes the program's
  structure: buttons one byte, axes four. A relative axis reports the
  movement since the previous `GetDeviceState`; in absolute mode
  (`DIPROP_AXISMODE` or `DIDF_ABSAXIS`) its position.
- **Buffer.** With `DIPROP_BUFFERSIZE` set, each change of an object that
  is in the data format goes into a ring: offset in the program's format,
  data, time (milliseconds, as `GetTickCount`), sequence number (the
  kernel's; changes from one mouse packet share it) and, for DirectInput 8,
  `uAppData`. `GetDeviceData` takes the DirectX 3 size (16 bytes) or the
  DirectX 8 size (20), peeks or removes, flushes with a NULL buffer, and
  returns `DI_BUFFEROVERFLOW` once after events were lost.
- **Cooperation.** Exclusive or not, foreground or background; exclusive
  background is `DIERR_UNSUPPORTED` for the keyboard and the mouse, and a
  window is needed for foreground or exclusive. A foreground device is
  acquired only while its top-level window is the foreground window;
  when another window comes to the front the next call returns
  `DIERR_INPUTLOST`, then `DIERR_NOTACQUIRED`. An exclusive keyboard or
  mouse is one process's at a time (USER32's `W98RW_InputExclusive`;
  another gets `DIERR_OTHERAPPHASPRIO`); while the mouse is exclusive
  USER32 hides the cursor and makes no mouse messages, and puts the
  cursor back where it was afterwards.
- **Event notification.** While a device with an event is acquired, a
  thread of the device looks at the kernel queue every 8 ms and sets the
  event when input arrived or the device lost its acquisition (our
  choice: the kernel queue has no wake-up of its own).
- **Properties.** `BUFFERSIZE` (at most 4096 events, our limit; more gives
  `DI_PROPNOEFFECT`), `AXISMODE`, `GRANULARITY` (the wheel: 120),
  `RANGE` (mouse axes: none), `DEADZONE`, `SATURATION`,
  `CALIBRATIONMODE` and `JOYSTICKID` (joysticks), `GUIDANDPATH`,
  `INSTANCENAME`, `PRODUCTNAME`, `KEYNAME`, `SCANCODE`, `APPDATA`,
  `USERNAME` (nobody: `DI_NOEFFECT`). The rest is `DIERR_UNSUPPORTED`.
- **Force feedback, effects, `SendDeviceData`, `Escape`**: none of our
  devices has them; `CreateEffect` is `DIERR_UNSUPPORTED`, the effect
  enumerations find nothing.

### DirectInput objects (`main.c`)

- Versions: `DINPUT.DLL` takes 0300h to 0700h; newer is
  `DIERR_OLDDIRECTINPUTVERSION` (the program needs a newer DirectInput),
  older `DIERR_BETADIRECTINPUTVERSION`, 0 `DIERR_NOTINITIALIZED`, and a
  NULL instance handle `DIERR_INVALIDPARAM`. `DINPUT8.DLL` takes only
  0800h.
- `EnumDevices` lists the mouse, then the keyboard (then joysticks), with
  the DirectX 3-7 device types (`DIDEVTYPE_*` with subtypes) or the
  DirectInput 8 ones and classes (`DI8DEVCLASS_*`). The instance and
  product GUIDs of the system devices are `GUID_SysMouse` and
  `GUID_SysKeyboard`, as on Windows 98.
- `RunControlPanel` starts `CONTROL.EXE`; `FindDevice` finds nothing (no
  HID devices).
- COM: `DllGetClassObject` makes `CLSID_DirectInput` and
  `CLSID_DirectInputDevice` (`DINPUT8.DLL`: the `8` classes);
  objects made through COM need `Initialize`. `DllRegisterServer` writes
  their `HKCR\CLSID\{...}\InprocServer32` keys (stage DX-1 registers them
  through an INF).
- The predefined data formats `c_dfDIKeyboard`, `c_dfDIMouse`,
  `c_dfDIMouse2`, `c_dfDIJoystick` and `c_dfDIJoystick2` are exported as
  data too (`fmt.c`); programs normally link their own copy from the
  SDK's `dinput.lib`.

### Action maps (`action.c`, DirectInput 8)

`BuildActionMap` maps the device semantics of the keyboard
(`DIKEYBOARD_*`) and the mouse (`DIMOUSE_*`) to their objects with
`DIAH_DEFAULT`; genre semantics (`DIAXIS_*`, `DIBUTTON_*`) need the
default mapping files Windows keeps per genre and stay unmapped on the
keyboard and mouse (our choice). `SetActionMap` turns the mapped actions
into a data format of one DWORD per action and sets the buffer size, the
axis range and each object's `uAppData`. `EnumDevicesBySemantics` calls
back with each attached device and `DIEDBS_MAPPEDPRI1` when something was
mapped to it. `ConfigureDevices` (the configuration user interface)
returns `DIERR_UNSUPPORTED`; games of the DirectX 8 era fall back to their
own key setup when it fails (**to be checked with the games on Egor's
list**).

## Our choices

| What | Our choice | Why |
|---|---|---|
| Mouse with a DOS driver | INT 33h motion counters, read at each poll | the kernel's PS/2 driver would fight the DOS driver over the port |
| Buffer overflow | the newest event is lost, `DI_BUFFEROVERFLOW` once | documented only as "some input was lost" |
| Event notification | a thread per device polling every 8 ms | the kernel queue has no wake-up |
| Kernel ring overflow (a device not read for long) | the state is rebuilt from the kernel's key map and mouse sums, `DI_BUFFEROVERFLOW` | so no key stays down |
| `dwOfs` of an object outside the data format | its offset in the device's own format | undocumented |
| Mouse instances | X, Y, wheel 0-2, buttons 3-5 | follows the instance numbering of the system mouse |
| `DIPROP_BUFFERSIZE` limit | 4096 events | memory |

## Tests

`DITEST.EXE` (`tests/ditest.c`, on `test.img`) checks creation and
versions, interfaces and reference counts, enumeration (DirectInput 7
and 8), the keyboard and mouse objects, data formats, properties and
cooperative levels, then real input: when it prints `DITEST: input keys`
and `DITEST: input mouse`, `scripts/qemu-input.py` types keys (A held for
a second, Shift+B, the grey Right arrow) and moves the mouse (10 right
and 20 down, 5 left, the left button, a wheel notch) through the QEMU
monitor. Checked: the buffered events in order with rising sequence
numbers and times, the held key in `GetDeviceState`, the notification
event, the same keys through a DirectInput 8 action map with their
`uAppData`, the mouse movement buffered and immediate, the wheel, the
exclusive mouse, and the loss of the foreground. Without `/T` it shows
the keys and the mouse live until Esc (for real hardware).

Not yet: joysticks (game port driver, WINMM `joy*`, the control panel
page: the next part of stage DX-4), Wine's dinput tests (stage DX-1
builds the harness), USER32 using the kernel's mouse when there is no
DOS mouse driver.
