/* The predefined data formats (c_dfDIKeyboard, c_dfDIMouse, c_dfDIMouse2,
 * c_dfDIJoystick, c_dfDIJoystick2) as the DirectX SDK documents them for
 * DIMOUSESTATE, DIMOUSESTATE2, DIJOYSTATE and DIJOYSTATE2 and the 256-byte
 * key array. Programs link their own copy from the SDK's dinput.lib; we
 * also export ours (by name, as data).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "di.h"

#define ANY DIDFT_ANYINSTANCE
#define OPT DIDFT_OPTIONAL

/* the keyboard: one byte per DIK code */
#define K4(n) { &GUID_Key, n, OPT | DIDFT_BUTTON | DIDFT_MAKEINSTANCE(n), 0 }, \
              { &GUID_Key, n + 1, OPT | DIDFT_BUTTON | DIDFT_MAKEINSTANCE(n + 1), 0 }, \
              { &GUID_Key, n + 2, OPT | DIDFT_BUTTON | DIDFT_MAKEINSTANCE(n + 2), 0 }, \
              { &GUID_Key, n + 3, OPT | DIDFT_BUTTON | DIDFT_MAKEINSTANCE(n + 3), 0 }
#define K16(n) K4(n), K4(n + 4), K4(n + 8), K4(n + 12)
#define K64(n) K16(n), K16(n + 16), K16(n + 32), K16(n + 48)
static DIOBJECTDATAFORMAT kbd_fmt[256] = { K64(0), K64(64), K64(128), K64(192) };

EXPORT const DIDATAFORMAT c_dfDIKeyboard = {
    sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_RELAXIS, 256, 256, kbd_fmt,
};

#define BTN(ofs, opt) { NULL, ofs, (opt) | DIDFT_BUTTON | ANY, 0 }

static DIOBJECTDATAFORMAT mouse_fmt[] = {
    { &GUID_XAxis, DIMOFS_X, DIDFT_AXIS | ANY, 0 },
    { &GUID_YAxis, DIMOFS_Y, DIDFT_AXIS | ANY, 0 },
    { &GUID_ZAxis, DIMOFS_Z, OPT | DIDFT_AXIS | ANY, 0 },
    BTN(DIMOFS_BUTTON0, 0), BTN(DIMOFS_BUTTON1, 0), BTN(DIMOFS_BUTTON2, OPT), BTN(DIMOFS_BUTTON3, OPT),
    BTN(DIMOFS_BUTTON4, OPT), BTN(DIMOFS_BUTTON5, OPT), BTN(DIMOFS_BUTTON6, OPT), BTN(DIMOFS_BUTTON7, OPT),
};

EXPORT const DIDATAFORMAT c_dfDIMouse = {
    sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_RELAXIS, sizeof(DIMOUSESTATE), 7, mouse_fmt,
};
EXPORT const DIDATAFORMAT c_dfDIMouse2 = {
    sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_RELAXIS, sizeof(DIMOUSESTATE2), 11, mouse_fmt,
};

/* joysticks: axes, sliders and POVs are optional, any instance */
#define AX(g, ofs, asp) { g, ofs, OPT | DIDFT_AXIS | ANY, asp }
#define AXES(base, asp) \
    AX(&GUID_XAxis, base, asp), AX(&GUID_YAxis, base + 4, asp), AX(&GUID_ZAxis, base + 8, asp), \
    AX(&GUID_RxAxis, base + 12, asp), AX(&GUID_RyAxis, base + 16, asp), AX(&GUID_RzAxis, base + 20, asp), \
    AX(&GUID_Slider, base + 24, asp), AX(&GUID_Slider, base + 28, asp)
#define POVS(base) { &GUID_POV, base, OPT | DIDFT_POV | ANY, 0 }, { &GUID_POV, base + 4, OPT | DIDFT_POV | ANY, 0 }, \
                   { &GUID_POV, base + 8, OPT | DIDFT_POV | ANY, 0 }, { &GUID_POV, base + 12, OPT | DIDFT_POV | ANY, 0 }
#define B4(o) BTN(o, OPT), BTN(o + 1, OPT), BTN(o + 2, OPT), BTN(o + 3, OPT)
#define B16(o) B4(o), B4(o + 4), B4(o + 8), B4(o + 12)
#define B32(o) B16(o), B16(o + 16)

static DIOBJECTDATAFORMAT joy_fmt[] = {
    AXES(0, DIDOI_ASPECTPOSITION), POVS(32), B32(48),
};

static DIOBJECTDATAFORMAT joy2_fmt[] = {
    AXES(0, DIDOI_ASPECTPOSITION), POVS(32), B32(48), B32(80), B32(112), B32(144),
    AXES(176, DIDOI_ASPECTVELOCITY), AXES(208, DIDOI_ASPECTACCEL), AXES(240, DIDOI_ASPECTFORCE),
};

EXPORT const DIDATAFORMAT c_dfDIJoystick = {
    sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_ABSAXIS, sizeof(DIJOYSTATE),
    sizeof joy_fmt / sizeof joy_fmt[0], joy_fmt,
};
EXPORT const DIDATAFORMAT c_dfDIJoystick2 = {
    sizeof(DIDATAFORMAT), sizeof(DIOBJECTDATAFORMAT), DIDF_ABSAXIS, sizeof(DIJOYSTATE2),
    sizeof joy2_fmt / sizeof joy2_fmt[0], joy2_fmt,
};
