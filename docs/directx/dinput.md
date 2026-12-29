# DirectInput in win98rw

`DINPUT.DLL` (DirectInput 3 to 7) and `DINPUT8.DLL` (DirectInput 8),
stage DX-4 of [plan.md](plan.md). Both are built from `w32/dinput/`
(`DI8BUILD` makes the second) and are private DLLs, a copy in each
process: `DINPUT.DLL` at 6D000000h, `DINPUT8.DLL` at 6D200000h.

Sources of the behaviour: the DirectX SDK documentation (the DirectInput
reference, "Device Data Formats", "Buffered and Immediate Data",
"Cooperative Levels", "Action Mapping"), the Platform SDK's joystick
reference (`joyGetPosEx`, `joySetCapture`, `JOYCAPS`), the SDK headers as
mingw-w64 ships them (`regstr.h` and `mmddk.h` for the joystick registry),
the PC game port as hardware documentation describes it, and Wine's
dinput conformance tests for the error codes.
No Microsoft code was looked at. Undocumented choices are marked "our
choice" in the code and listed below.

## Layers

```
 game ── IDirectInput(2/7/8) A/W ── IDirectInputDevice(2/7/8) A/W      main.c, dev.c
                                         │ data format, cooperation       dev.c
                                         │ state, buffer, notification    data.c
                                         │ objects, properties            prop.c
                                         │ (one implementation per DLL,
                                         │  struct dikind per device kind)
              keyboard, mouse ───────────┤                               kbm.c
              joysticks ─────────────────┤                               joy.c
                                         │
 WINMM joy*: configuration and calibration from the registry     w32/winmm/joy.c
   decode, joystick types, scaling                          common/joy.c, joymap.c
                                         │
 kernel: input queue (vendor API 410h-414h)                              kernel/input.c
   keys from port 60h as the focused VM gets them (VKD's trap)
   PS/2 mouse: the kernel's own driver on IRQ 12, when no DOS driver has it
   game port: the timing read of port 201h
 USER32: exclusive keyboard/mouse, cursor, INT 33h for a DOS mouse driver  w32/user32/mouse.c
```

### The kernel's input queue (`kernel/input.c`)

DirectInput must see key releases and raw mouse movement, which INT 16h
does not give, so the kernel keeps its own queue. USER32 reads the same
queue for its window messages and `GetAsyncKeyState` (see `kin_key` in
`w32/user32/keys.c`); the hint page (31Ch) holds the queue's next event
number, so a reader that is up to date needs no call. The page behind it
is the ring itself, read only (`common/vendor/input.h`): DINPUT copies the
events from there and never calls the kernel for them.

- **Keys.** Every byte the keyboard controller hands to the focused VM
  passes the kernel: port 60h is always trapped for V86 code (as
  Windows 98's VKD does), and with several VMs the kernel reads it on
  IRQ 1 itself. Set 1 scan codes become DirectInput key codes: the code,
  plus 80h after an E0h prefix (`DIK_RIGHT` = E0h 4Dh = CDh), and
  E1h 1Dh 45h (Pause) is `DIK_PAUSE` (C5h). The fake shifts some
  keyboards send around the grey keys (E0h 2Ah, E0h 36h), the keyboard's
  own answers (FAh, FEh, EEh, 00h, FFh) and typematic repeats are not
  events. A bitmap holds which keys are down.
- **Mouse.** Function 413h checks the IRQ owner first. When the 8042
  already enables the auxiliary clock and interrupt, the kernel asks
  the mouse for its status (`E9h`). It leaves a reporting or remote-mode
  device alone and also backs off on an incomplete reply. On a free
  port the kernel starts its driver with the auxiliary port on, defaults
  (`F6h`), the IntelliMouse knock (sample rates 200, 100, 80, then the ID
  must be 3) for a wheel, 100 samples a second (Windows 98 SE sets 200), stream mode (`F4h`). The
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
- A thread that waits with bit 8 of 318h wakes with every event of the
  queue, at the end of the interrupt that brought it (`dpmi_input`).

With a DOS mouse driver (CuteMouse on a laptop), the kernel stays off the
port and DINPUT reads the driver's motion counters (INT 33h AX=0Bh,
mickeys) and buttons through USER32's `W98RW_MouseRaw`, at each poll
(our choice: two PS/2 drivers would fight over the port).

### Joysticks (`kernel/input.c`, `common/joy.c` and `joymap.c`, `w32/winmm/joy.c`, `joy.c`)

- **The game port.** Writing to port 201h starts one timer per axis; bits
  0 to 3 read 1 until the timer of joystick 1 X, 1 Y, 2 X, 2 Y runs out,
  after about 24 us plus 11 us per kilohm of the stick's potentiometer
  (0 to 100 kilohms). Bits 4 to 7 are the buttons, 0 while pressed. An
  axis with nothing on it never ends, and a missing port reads FFh, so
  both look the same: "no axis". Function 414h reads the port with
  interrupts off: it writes 201h and samples it, with the PIT count of
  each change, until the wanted axes have ended or 2.5 ms have passed.
  The PIT counts come from channel 0 itself (`vtd_elapsed`), not from
  the kernel's tick count: while WINMM plays through the PC speaker the
  timer interrupt is the sample clock, and with interrupts off the tick
  count stood still, so the loop never reached its 2.5 ms (Half-Life's
  `joyGetPosEx` hung the system on 86Box, B06).
  `joy_decode` takes the time of each axis as the middle between the
  last sample before its bit fell for the last time and the first after
  (a noisy fall counts once); an axis whose bit was low at once is not a
  game port axis. Times are PIT counts (0.84 us). When none of the
  wanted axes answered, the kernel answers the same at once for a
  second, so a machine without a game port pays for one read a second.
- **Configuration.** The registry, as Windows 98 keeps it:
  `HKLM\System\CurrentControlSet\Control\MediaResources\Joystick\<driver>\CurrentJoystickSettings`
  holds `Joystick1Configuration` (a `JOYREGHWCONFIG`: the type
  `JOY_HW_*`, the hardware flags `JOY_HWS_*`, the buttons, the usage
  flags with `JOY_US_PRESENT`, and the calibration in `hwv`) and
  `Joystick1OEMName` (a key under `...\MediaProperties\PrivateProperties\Joystick\OEM`
  with the device's `OEMName`). The control panel writes the ten
  predefined types (2 or 3 axes, 2 or 4 buttons, gamepads, yokes with or
  without a throttle) and an optional rudder. The port's axes and buttons
  of each type (`joy_map`): X and Y on stick 1, a throttle (Z) on stick 2's
  Y, a rudder (R) on stick 2's X, unless the `JOY_HWS_*IS*` flags move
  them; joystick 2 is the port's second stick and its two buttons, when
  joystick 1 leaves them free.
- **WINMM.** `joyGetNumDevs` is 16. `joyGetDevCaps` gives 0..65535 for
  every axis there is and 0..0 for the others, the number of axes and buttons, `JOYCAPS_HASZ`/`HASR`, the
  name (the OEM's or the type's) and our driver key name. `joyGetPosEx`
  reads the port, then scales each axis with its calibration (min to
  0, center to 32768, max to 65535, linear on each side of the center),
  `JOY_RETURNRAWDATA` gives the counts, `JOY_USEDEADZONE` the dead zone of
  `JoystickUserValues` (5 % without it); `joyGetPos` is the same for X, Y,
  Z and 4 buttons. `joyGetPosEx` zeroes what was not asked for or does
  not exist, except `dwPOV`, which is FFFFFFFFh; `dwButtonNumber` is the
  number of the first button that is down. `joySetCapture` starts a thread of the calling process
  that reads at the given period and posts `MM_JOY1MOVE`, `MM_JOY1ZMOVE`
  and the button messages (moves beyond the threshold only, when asked);
  `joyConfigChanged` makes WINMM read the registry again.
- **DirectInput.** Each joystick WINMM has is a device kind: X, Y, a
  throttle (Z) and a rudder (Rz) when it has them, as absolute axes, and
  its buttons, all flagged `DIDOI_POLLED`; the device type is a traditional joystick, a gamepad or a
  flight stick (yoke) by the hardware flags. It is polled: `Poll` alone
  reads WINMM's scaled values (0..65535), and `GetDeviceState` and
  `GetDeviceData` give what the last `Poll` brought. The
  device's range, dead zone and saturation apply (`data.c`, `axis.h`).
  Default settings preserve each WinMM value. For custom settings
  the two halves have lengths 32768 and 32767. Each maps linearly
  from the centre to its own limit after the dead zone and before
  saturation. The midpoint rounds towards the upper limit.

### Joysticks against Windows 98 SE

`JOYPROBE.EXE` ([joyprobe.c](../../tools/joyprobe/joyprobe.c)) asks the
same of both systems: the caps, the registry, the objects and properties,
then a reading at each press of Space. It ran on 86Box (56a5, Pentium MMX
200 MHz, SB16 PnP) with the stick moved through 86Box's automation socket:
2 and 4 axes, calibrated on each system. Since then the answers agree
(27 to 29 December 2026), but for this:

| | Windows 98 SE | win98rw |
|---|---|---|
| Raw units | 9 to 494, about 2.25 us each | 34 to 1359, PIT counts (0.84 us) |
| Ends and centre after calibration | 0 to 134, 65266 to 65535, 32633 to 32768 | 0 to 49, 65535, 32768 to 32817 |
| `joyGetPosEx`, stick centred / at an end | 118000 / 229000 clocks | 120000 / 232000 clocks |
| DirectInput `Poll` and `GetDeviceState` | 130000 / 241000 clocks | 123000 / 232000 clocks |
| `joyGetPosEx` without a stick | 1.9 million clocks (9.4 ms) each time | 2400, the port looked at once a second |
| Plugged in again | not seen until the configuration changes | seen by the next `joyGetPosEx`, by DirectInput after `Acquire` |
| Dead zone of `JOY_USEDEADZONE` without a setting | none | 5 % |
| `joySetCapture`, period 20 ms | a message about every 57 ms | every 20 ms |
| Caps name and key | the driver's, `<FixedKey>` | the joystick's type, `msjstick.drv<0000>` |
| Interrupts during a read | on by default | off, 1.2 ms at an end |

What had to change for it: `dwSize` that is wrong is
`MMSYSERR_INVALPARAM`; the fields of `joyGetPosEx` and the caps above; a
threshold can be set for each of the 16 ids; a button held at the first
capture is reported once; DirectInput reads the port only in `Poll`
(before, once in each call, twice the time); a hat the program's format
asks for and the stick does not have is -1 (it was 0, a hat pushed up);
DirectInput's dead zone is 5 % for X and Y and none for the throttle and
the rudder; the object names and flags; `DI_POLLEDDEVICE` from
`BUFFERSIZE` and `SetEventNotification`; `E_NOTIMPL` for the range of all
axes together. In calibration a button of the stick does as Next, and
the centre of a throttle and a rudder is the middle of their limits.

### Devices (`dev.c`, `data.c`, `prop.c`)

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
  or 0, relative axes as movement. The program's structure is kept filled
  in and `GetDeviceState` copies it: buttons one byte, axes four. A relative axis reports the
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
  thread of the device waits for the kernel queue's next event and sets
  the program's event when input arrived or the device lost its
  acquisition. It has the time critical priority, so a program that
  computes does not hold the event up; it looks at the foreground every
  50 ms. A mouse behind a DOS driver is looked at every 8 ms. A joystick
  has no thread: `Poll` sets its event, and `SetEventNotification` says so
  with `DI_POLLEDDEVICE`.
- **Poll** has nothing to do for the keyboard and the mouse and returns
  `DI_OK`, as on Windows 98 SE (the SDK documents `DI_NOEFFECT`).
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
  their `HKCR\CLSID\{...}\InprocServer32` keys (`DIRECTX.INF`
  does the same when a system is made).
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
| Event notification | a thread per device, woken by the kernel queue; every 8 ms for the DOS mouse driver; none for joysticks | the event is a Win32 object of the process |
| Kernel ring overflow (a device not read for long) | the state is rebuilt from the kernel's key map and mouse sums, `DI_BUFFEROVERFLOW` | so no key stays down |
| `dwOfs` of an object outside the data format | its offset in the device's own format | undocumented |
| Mouse instances | X, Y, wheel 0-2, buttons 3-5 | follows the instance numbering of the system mouse |
| `DIPROP_BUFFERSIZE` limit | 4096 events | memory |
| No joystick configured at all | joystick 1 is a 2-axis, 4-button joystick when the port answers on X and Y | a stick works without the control panel |
| An axis never calibrated | the first reading is its center, the range starts at a quarter to seven quarters of it and grows with what is seen | a usual stick reads about half its full time in the middle |
| Joystick ids | 16 (`joyGetNumDevs`); an id with no joystick configured is `JOYERR_PARMS`, a configured one that does not answer `JOYERR_UNPLUGGED` | |
| Registry driver key | `msjstick.drv<0000>`, readings in PIT counts | `JOYCAPS.szRegKey` names it; the units are the driver's |
| POV hats | none (the button combinations some sticks use for a hat are not decoded) | |
| Joystick GUIDs | instance and product GUID: `GUID_Joystick` plus the joystick's number in the first field; `GUID_Joystick` itself also names joystick 1 | |
| Unplugged joystick | `Acquire` succeeds; `Poll` loses the device, and every call gives `DIERR_INPUTLOST` until the next `Acquire` | as Windows 98 SE |
| A joystick plugged in later, none configured | each process that asks looks at the port again, once | Windows 98 SE finds none until its configuration changes |
| The game port read | interrupts off for at most 2.5 ms; a second of "no axis" after a read where nothing answered | timing needs it; no cost without a port |

## Speed against Windows 98 SE

`scripts/dinspeed.sh` runs `DINSPEED.EXE` ([dinspeed.c](../../tools/dinspeed/dinspeed.c))
on win98rw and, with `SE=IMAGE`, on a disk with Windows 98 SE, both on the
same QEMU machine: a Pentium MMX, 64 MiB, Cirrus, `-icount shift=3`. There
the clock counts instructions, 8 ns each: the numbers repeat and compare
the length of the code, not caches, port accesses or a real processor's
pairing. No real game was timed. 26 December 2026, SE with DirectX 8.1,
version 0500h, a foreground device, medians in microseconds; before is
main at `0206b855`:

| Call | Before | Now | SE |
|---|---:|---:|---:|
| `GetDeviceState`, nothing new: keyboard | 26.8 | 2.0 | 2.1 |
| mouse | 9.2 | 1.5 | 2.3 |
| `GetDeviceData`, nothing new: keyboard | 8.0 | 1.6 | 1.8 |
| mouse | 8.0 | 1.6 | 1.8 |
| `Poll` | 7.5 | 0.5 | 0.4 |
| `GetDeviceState` with new input: keyboard | 27.8 | 3.0 | 1.9 |
| mouse | 12.4 | 3.8 | 2.1 |
| `GetDeviceData` with new input: keyboard | 9.5 | 3.3 | 2.3 |
| mouse | 12.4 | 4.7 | 2.3 |
| `DirectInputCreate` | 27 | 27 | 492 |
| `EnumDevices` | 19 | 18 | 8435 |
| `CreateDevice`: keyboard | 50 | 48 | 531 |
| mouse | 20 | 20 | 427 |
| `SetDataFormat`: keyboard | 2064 | 204 | 6709 |
| mouse | 15 | 18 | 80 |
| `Acquire`: keyboard | 29 | 30 | 47 |
| mouse | 9 | 9 | 44 |
| `Unacquire` | 1.2 | 1.0 | 19 to 22 |
| `Release` | 11 | 15 | 57 to 65 |

- **New input.** SE's driver (`DINPUT.VXD`) fills the device's state and
  buffer in the interrupt; here the call does it, so a call that brings
  news is 1 to 2.4 us longer than SE's. This is the only place, with
  0.1 us in `Poll`, where we are behind.
- **What the mouse takes from a program that computes** varies from run to
  run, because the threads it wakes (the cursor's among them) count too:
  5 to 84 us an event here in six runs, 71 to 99 on SE in three.
- **Event notification** next to a program that computes, from the moment
  another device has the input until a waiting thread has the event: a
  normal thread 0 to 0.04 ms on average here and 0.15 to 2 ms on SE (at
  worst 0.2 and 40 ms), a time critical one 0 to 0.05 ms and 0.014 to
  0.018 ms. A device with an event costs the program under 1 % on both.
- **Cooperative levels.** SE's DirectInput refuses, with
  `DIERR_INVALIDPARAM`, a keyboard that is exclusive in the foreground and
  every level with `DISCL_NOWINKEY`; here they work. Nothing is known to
  need the refusal.

## Tests

`DITEST.EXE` (`tests/ditest.c`, on `test.img`, alone `make test-input`) checks creation and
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
exclusive mouse, and the loss of the foreground. QEMU has no game port:
DITEST writes a 3-axis, 4-button joystick into the registry as the
control panel does and checks it through WINMM (caps, `JOYERR_UNPLUGGED`,
thresholds, capture) and DirectInput (enumeration, not attached, objects,
properties, `Acquire` and the lost `Poll`), then removes it. `CONTROL /T` saves a
joystick type and puts the old one back. The host test `joytest` decodes
simulated reads of the port (sampling steps, jitter, noise at the edges,
missing axes, no port) and checks the joystick types and the scaling.
Without `/T` DITEST shows the keys, the mouse and the joystick live until
Esc; `input.img` boots into it and then the control panel's joystick
page, for 86Box and the laptops (the checklist is in
[Joystick tests](../testing/input.md#the-joystick-in-86box-and-on-a-laptop)).

Not yet: the joystick on real hardware. Wine's dinput tests are
[not built](winetest.md#what-they-find-today).
