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
Pro"), and map a host gamepad or the keyboard to it. On a laptop the
game port is on the docking station or the port replicator (Libretto
70CT, VAIO Z505 dock) or a sound card in the dock. Boot `input.img` as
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
3. Press Calibrate, center the stick and press Next, move every axis to
   both ends and press Next. "Calibrated and saved" must appear, then
   the centred stick reads about 32767 and the ends 0 and 65535.
4. Close the control panel, run `W32RUN DITEST` again: the joystick line
   must follow the stick and the buttons, with the throttle in z and the
   rudder in rz. Unplug the joystick in 86Box (type None) while it runs:
   the line must say `No joystick` and come back when it is plugged in
   again and DITEST is started again.

What to report when something is off: the 86Box sound card and joystick
type (or the laptop and its dock), the readings at the centre and at both
ends of each axis before and after calibrating, and whether the buttons
show the right numbers.
