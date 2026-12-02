/* SPDX-License-Identifier: GPL-2.0-or-later
 * Game port joysticks (docs/directx/dinput.md): decoding the timing read
 * of port 201h, which axes and buttons of the port make a joystick, and
 * the scaling of the readings with a calibration. Shared by the kernel
 * (the read, vendor function 414h), WINMM (joy*), CONTROL.EXE and the host
 * test, so it only needs <stdint.h>.
 *
 * The port: writing anything to 201h fires one one-shot per axis; bits
 * 0-3 read 1 while the shot of joystick 1 X, 1 Y, 2 X, 2 Y runs, and the
 * shot lasts about 24 us + 11 us per kilohm of the stick's potentiometer
 * (0 to 100 kilohms). Bits 4-7 are the buttons, 0 while pressed: joystick
 * 1 button 1, 2, joystick 2 button 1, 2. An axis with nothing plugged in
 * never ends; a missing port reads FFh (the floating bus), so it looks the
 * same. Times here are PIT counts (1193182 a second, 0.84 us). */
#ifndef COMMON_JOY_H
#define COMMON_JOY_H
#include <stdint.h>

#define JOY_NOAXIS 0xFFFFu          /* the axis did not answer */
#define JOY_TIMEOUT 3000u           /* counts (2.5 ms): longer is "no axis" */
#define JOY_MAXEDGES 16

/* The registry, as Windows 98 keeps a joystick's settings (regstr.h,
 * mmddk.h): under HKLM, JOY_REG_CURRENT holds "Joystick<n>Configuration"
 * (a JOYREGHWCONFIG, n from 1) and "Joystick<n>OEMName" (the name of a
 * key under JOY_REG_OEM whose "OEMName" names the device); the driver's
 * key holds "JoystickUserValues" (JOYREGUSERVALUES: the dead zone). The
 * driver's key name is ours (JOYCAPS.szRegKey). The readings in
 * jrvHardware are PIT counts. */
#define JOY_REG_DRIVER "msjstick.drv<0000>"
#define JOY_REG_BASE "System\\CurrentControlSet\\Control\\MediaResources\\Joystick\\" JOY_REG_DRIVER
#define JOY_REG_CURRENT JOY_REG_BASE "\\CurrentJoystickSettings"
#define JOY_REG_OEM "System\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\OEM"

/* JOYREGHWCONFIG (mmddk.h) for code without the Windows headers: the
 * same 112 bytes. Axes in the order X, Y, Z, R, U, V. */
struct joy_hwconfig {
    uint32_t flags, nbuttons;       /* hws: JOY_HWS_*, buttons */
    uint32_t usage;                 /* JOY_US_* */
    uint32_t min[6], max[6], center[6];     /* hwv.jrvHardware */
    uint32_t pov[4], calflags;      /* JOY_ISCAL_* */
    uint32_t type, reserved;        /* JOY_HW_* */
};
#define JOY_US_PRESENT_ 0x2u
#define JOY_US_HASRUDDER_ 0x1u
#define JOY_ISCAL_XY_ 0x1u
#define JOY_ISCAL_Z_ 0x2u
#define JOY_ISCAL_R_ 0x4u

/* Makes c a predefined type (0: none), with a rudder or not; the
 * calibration is kept. */
void joy_config_type(struct joy_hwconfig *c, uint32_t type, int rudder);

/* The predefined types (JOY_HW_*, 2 to 11): their name for the user and
 * the hws flags and buttons they stand for. 0 for another type. */
const char *joy_type_name(uint32_t type);
int joy_type_hws(uint32_t type, uint32_t *flags, uint32_t *nbuttons);

/* a sample of port 201h's axis bits (low 4) that differs from the one
 * before it: t is its time in counts after the write, before the time of
 * the sample before it (the bits changed in between; 0 for the first) */
struct joy_edge {
    uint16_t t, before;
    uint8_t bits;
};

/* The time of each axis from the samples of one read (in time order, the
 * first taken right after the write): the moment its bit fell for the last
 * time, halfway between the samples around the fall. JOY_NOAXIS when the
 * bit was low already in the first sample (not a one-shot) or still high
 * in the last one. */
void joy_decode(const struct joy_edge *e, int n, uint16_t out[4]);

/* Which axes and buttons of the port make joystick id (0 or 1), from its
 * configuration as the registry keeps it (JOYREGHWCONFIG: hws.dwFlags =
 * JOY_HWS_*, hws.dwNumButtons, dwUsageSettings = JOY_US_*). Axes in the
 * order X, Y, Z, R: the port's axis (0-3) or -1. Buttons: the port's
 * button (0-3). Joystick 2 has the second stick's two axes and buttons.
 * Returns the port axes it needs as a mask (the read's mask). */
struct joy_map {
    int8_t axis[4];
    uint8_t button[4];
    int naxes, nbuttons;
};
unsigned joy_map(int id, uint32_t hwsflags, uint32_t nbuttons, uint32_t usage, struct joy_map *m);

/* A reading (counts) as 0..65535: min gives 0, center 32768, max 65535,
 * linear on each side of the center; outside the range it is clamped. A
 * center not inside the range is taken as the middle. */
uint16_t joy_scale(uint32_t raw, uint32_t min, uint32_t center, uint32_t max);

/* An axis that was never calibrated: the center is the first reading and
 * the range grows with what is seen, starting as a range of a usual stick
 * around it (our choice, docs/directx/dinput.md). */
struct joy_auto {
    uint32_t min, center, max;
    int have;
};
void joy_auto_seen(struct joy_auto *a, uint32_t raw);

/* the dead zone (percent of the half range) around the center of a
 * scaled value: inside it the value is the center */
uint16_t joy_deadzone(uint16_t v, uint32_t percent);

#endif
