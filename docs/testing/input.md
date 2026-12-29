# DirectInput and joysticks

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

`W32RUN DITEST` runs the DirectInput checks that need no input, then
shows the keys held down (DirectInput key codes in hex), the mouse
movement, wheel and buttons, and the first joystick live in its window
until Esc. Press a few keys, also the grey arrows, Right Ctrl and Pause,
move the mouse and turn the wheel: each key must appear while held and go
when released, and the numbers follow the mouse. Without a DOS mouse
driver the kernel drives the PS/2 mouse itself (the log says `input:
PS/2 mouse on`); with one (CuteMouse) DirectInput reads it through INT
33h ([directx/dinput.md](../directx/dinput.md)).

## PS/2 mouse with the auxiliary interrupt already enabled

On 86Box b11669, select 56a5, Pentium MMX, a PS/2 mouse and no DOS
mouse driver. The Award BIOS can leave command byte 47h with data
reporting disabled. Check that the kernel log says `input: PS/2 mouse on`
and a click opens Start. Before the fix the log said `in use` even
though no VxD or ring-3 driver owned IRQ 12. Repeat with a DOS driver
to check the INT 33h path separately. For a full-screen application
that hides the cursor, see the [Porsche check](../GAMES.md#porsche-profile-race-and-exit).

## The joystick in 86Box and on a laptop

QEMU has no game port, so only 86Box and real machines test a joystick.
In 86Box choose a sound card with a game port (Sound Blaster 16 or AWE32)
and under Settings > Input devices a joystick type ("2-axis, 4-button
joystick" first, then "4-axis, 4-button joystick" or a "CH Flightstick
Pro"). Select a joystick or gamepad that the host exposes to 86Box.
The Windows Raw Input backend lists joystick and gamepad HID devices.
For keyboard input, the mapping software must present a virtual controller
that appears in this list. Selecting the emulated joystick type alone
leaves it unplugged. On a laptop the game port is on the docking station
or the port replicator (Libretto 70CT, VAIO Z505 dock) or a sound card in
the dock. Boot `input.img` as
the hard disk (on the system disk: `W32RUN DITEST`, then `W32RUN CONTROL joystick`):

1. `DITEST` starts. Without a configured joystick the line under the
   mouse says `No joystick` unless the port answers on X and Y: then
   joystick 1 works as a 2-axis, 4-button joystick by itself. Move the
   stick: x and y go from 0 to 65535, about 32767 in the middle (the
   first reading is taken as the middle until it is calibrated). Press
   the buttons: 1 to 4 show. Note what the line says and press Esc.
2. The control panel opens on "Game controllers". Choose the type that
   matches the 86Box setting, tick "Rudder or pedals" for a 4-axis
   stick, press Apply. The line under the list shows the axes (X, Y,
   Z for the throttle, R for the rudder) and the buttons held, ten times
   a second; with no stick it says the joystick does not answer.
3. Press Calibrate, center the stick and press Next (or a button of the
   stick), move every axis to both ends and press Next. "Calibrated and saved" must appear, then
   the centred stick reads about 32767 and the ends 0 and 65535.
4. Close the control panel, run `W32RUN DITEST` again: the joystick line
   must follow the stick and the buttons, with the throttle in z and the
   rudder in rz. Unplug the joystick in 86Box (type None) while it runs:
   the line must say `No joystick` and come back when it is plugged in
   again and DITEST is started again.

### Start with a saved controller unplugged

Leave the configuration in the guest and start `W32RUN DITEST` with no
host joystick mapped. The live display should show `No joystick`.
Before the fix, the enumeration and keyboard checks assumed there was
no registered joystick. The joystick check also expected an empty
configuration. Only `DITEST /T` on an empty setup creates and removes
the temporary three-axis device for automated checks.

On 28 December 2026 a local 486 build ran on 86Box b9001 (Windows,
56a5, Pentium MMX 120 MHz, 64 MiB, SB16, four buttons, no host controller).
A diagnostic build of `DITEST` checked the saved configuration before
and after the tests. With no configuration `joyGetPosEx` returned
`JOYERR_PARMS` (165). With a saved controller it returned
`JOYERR_UNPLUGGED` (167). DirectInput reported `DI_NOTATTACHED` for
the registered device and allowed `CreateDevice`. Both two-axis and
four-axis profiles kept their axis count and the saved registry value
was byte-for-byte unchanged, including calibration. These checks cover the unplugged state only.

### Virtual joystick on the SDL backend

A local diagnostic build of 86Box b11669 (SDL 3.4.22, 56a5, Pentium
MMX 120 MHz, 64 MiB, SB16) attached a four-axis, four-button virtual
joystick via `SDL_AttachVirtualJoystick` before enumeration. Map device 1
with the default axis and button order. Feed the axes and buttons with
`SDL_SetJoystickVirtualAxis` and `SDL_SetJoystickVirtualButton` before
updating SDL. For each of the two- and four-axis types, the diagnostic
486 build of DITEST saved the centre and limits from raw WinMM readings,
then read both APIs. The disconnection step unmapped the controller at
the emulated game port and mapped it back. This tests the guest's port
handling without testing host HID hotplug.

- Centre, minimum and maximum on each axis gave about 697, 36 and 1358
  PIT counts. One count of variation is about 50 scaled units.
- At opposite limits WinMM and DirectInput reached 0 and 65535 on
  X/Y and, for four axes, Z/Rz in both directions. Previously DirectInput
  stopped at 65534. Buttons 1 through 4 worked singly and together.
- With no mapped controller WinMM returned `JOYERR_UNPLUGGED` and
  DirectInput reported `DIERR_INPUTLOST`. Reacquiring the device after
  remapping restored input. The saved configuration including calibration
  was byte-for-byte unchanged.

With sound disabled and a two-axis virtual joystick, Doom II 1.9 in
a separate DOS VM accepted the three calibration positions and turned
in MAP01. Quake II 3.24 detected the joystick, and a button bound to
`toggleconsole` opened its console in base1. The DOS check used a
Win32 launcher calling `CreateProcess`. A direct start from AUTOEXEC
in VM 1 originally exited with code 255. This also happened without a
joystick in QEMU. After correcting the [DPMI interrupt frame](../DOSRUN.md),
`DOOM2 -nosound -timedemo demo1` in VM 1 completed 1205 game ticks there.

### The same stick on Windows 98 SE

On 27 to 29 December 2026 `JOYPROBE` compared both systems on 86Box with
2 and 4 axes ([results](../directx/dinput.md#joysticks-against-windows-98-se)).
Quake II 3.24 and Duke Nukem 3D 1.3D (in a DOS window, after its own
calibration by the stick's buttons) turned, walked and fired alike.

An axis with nothing on it never ends on a real port, and the buttons
answer while the axes still run. 86Box on Linux ends missing axes at once
and hides the buttons during a read. win98rw gave the same readings with
that and with 86Box changed to behave as the real port does.

What to report when something is off: the 86Box sound card and joystick
type (or the laptop and its dock), the readings at the centre and at both
ends of each axis before and after calibrating, and whether the buttons
show the right numbers.
