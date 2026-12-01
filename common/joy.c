/* SPDX-License-Identifier: GPL-2.0-or-later
 * Game port joysticks: decode, map and scale (see joy.h). */
#include "joy.h"

typedef char joy_hwconfig_is_112_bytes[sizeof(struct joy_hwconfig) == 112 ? 1 : -1];

/* the JOY_HWS_* and JOY_US_* flags used here (mmddk.h) */
#define HWS_HASZ    0x00000001u
#define HWS_XISJ1Y  0x00000080u
#define HWS_XISJ2X  0x00000100u
#define HWS_XISJ2Y  0x00000200u
#define HWS_YISJ1X  0x00000400u
#define HWS_YISJ2X  0x00000800u
#define HWS_YISJ2Y  0x00001000u
#define HWS_ZISJ1X  0x00002000u
#define HWS_ZISJ1Y  0x00004000u
#define HWS_ZISJ2X  0x00008000u
#define HWS_HASR    0x00080000u
#define HWS_RISJ1X  0x00100000u
#define HWS_RISJ1Y  0x00200000u
#define HWS_RISJ2Y  0x00400000u
#define US_HASRUDDER 0x00000001u
#define HWS_ISYOKE  0x00000010u
#define HWS_ISGAMEPAD 0x00000020u

static const struct { const char *name; uint32_t flags, buttons; } types[] = {
    { "2-axis, 2-button joystick", 0, 2 },                          /* JOY_HW_2A_2B_GENERIC */
    { "2-axis, 4-button joystick", 0, 4 },
    { "2-button gamepad", HWS_ISGAMEPAD, 2 },
    { "2-button flight yoke", HWS_ISYOKE, 2 },
    { "2-button flight yoke with throttle", HWS_ISYOKE | HWS_HASZ, 2 },
    { "3-axis, 2-button joystick", HWS_HASZ, 2 },
    { "3-axis, 4-button joystick", HWS_HASZ, 4 },
    { "4-button gamepad", HWS_ISGAMEPAD, 4 },
    { "4-button flight yoke", HWS_ISYOKE, 4 },
    { "4-button flight yoke with throttle", HWS_ISYOKE | HWS_HASZ, 4 },  /* JOY_HW_4B_FLIGHTYOKETHROTTLE */
};

const char *joy_type_name(uint32_t type)
{
    return type >= 2 && type < 2 + sizeof types / sizeof types[0] ? types[type - 2].name : 0;
}

int joy_type_hws(uint32_t type, uint32_t *flags, uint32_t *nbuttons)
{
    if (!joy_type_name(type))
        return 0;
    *flags = types[type - 2].flags;
    *nbuttons = types[type - 2].buttons;
    return 1;
}

void joy_decode(const struct joy_edge *e, int n, uint16_t out[4])
{
    for (int a = 0; a < 4; a++) {
        uint8_t bit = (uint8_t)(1u << a);
        out[a] = JOY_NOAXIS;
        if (n <= 0 || !(e[0].bits & bit) || (e[n - 1].bits & bit))
            continue;
        for (int i = n - 1; i > 0; i--)
            if ((e[i - 1].bits & bit) && !(e[i].bits & bit)) {
                uint32_t t = ((uint32_t)e[i].before + e[i].t + 1) / 2;
                out[a] = (uint16_t)(t >= JOY_NOAXIS ? JOY_NOAXIS - 1 : t);
                break;
            }
    }
}

unsigned joy_map(int id, uint32_t f, uint32_t nbuttons, uint32_t usage, struct joy_map *m)
{
    for (int i = 0; i < 4; i++) {
        m->axis[i] = -1;
        m->button[i] = (uint8_t)i;
    }
    m->naxes = 2;
    if (id == 1) {                  /* the second stick: J2 X, Y and its buttons */
        m->axis[0] = 2;
        m->axis[1] = 3;
        m->button[0] = 2;
        m->button[1] = 3;
        m->nbuttons = nbuttons < 2 ? (int)nbuttons : 2;
        return 0xC;
    }
    m->axis[0] = f & HWS_XISJ1Y ? 1 : f & HWS_XISJ2X ? 2 : f & HWS_XISJ2Y ? 3 : 0;
    m->axis[1] = f & HWS_YISJ1X ? 0 : f & HWS_YISJ2X ? 2 : f & HWS_YISJ2Y ? 3 : 1;
    if (f & HWS_HASZ) {             /* a throttle: J2 Y unless said otherwise (our choice) */
        m->axis[2] = f & HWS_ZISJ1X ? 0 : f & HWS_ZISJ1Y ? 1 : f & HWS_ZISJ2X ? 2 : 3;
        m->naxes = 3;
    }
    if ((f & HWS_HASR) || (usage & US_HASRUDDER)) {     /* a rudder: J2 X */
        m->axis[3] = f & HWS_RISJ1X ? 0 : f & HWS_RISJ1Y ? 1 : f & HWS_RISJ2Y ? 3 : 2;
        m->naxes = 4;
    }
    m->nbuttons = nbuttons < 4 ? (int)nbuttons : 4;
    unsigned mask = 0;
    for (int i = 0; i < 4; i++)
        if (m->axis[i] >= 0)
            mask |= 1u << m->axis[i];
    return mask;
}

static uint32_t clamp16(uint32_t v) { return v > 0xFFFFu ? 0xFFFFu : v; }

uint16_t joy_scale(uint32_t raw, uint32_t min, uint32_t center, uint32_t max)
{
    /* 16-bit values keep the products in 32 bits (no 64-bit division in
     * the kernel) */
    raw = clamp16(raw);
    min = clamp16(min);
    center = clamp16(center);
    max = clamp16(max);
    if (max <= min)
        return 32768;
    if (center <= min || center >= max)
        center = min + (max - min) / 2;
    if (raw <= min)
        return 0;
    if (raw >= max)
        return 65535;
    if (raw < center)
        return (uint16_t)((raw - min) * 32768u / (center - min));
    return (uint16_t)(32768u + (raw - center) * 32767u / (max - center));
}

void joy_auto_seen(struct joy_auto *a, uint32_t raw)
{
    if (!a->have) {
        /* a centred usual stick reads about half its full time: start
         * with a quarter to seven quarters of the first reading */
        a->center = raw;
        a->min = raw / 4;
        a->max = raw + raw * 3 / 4;
        if (a->max < a->min + 8)
            a->max = a->min + 8;
        a->have = 1;
    }
    if (raw < a->min)
        a->min = raw;
    if (raw > a->max)
        a->max = raw;
}

uint16_t joy_deadzone(uint16_t v, uint32_t percent)
{
    if (percent > 100)
        percent = 100;
    uint32_t dz = 32768u * percent / 100u;
    int32_t c = (int32_t)v - 32768;
    if ((c < 0 ? -c : c) <= (int32_t)dz)
        return 32768;
    return v;
}

void joy_config_type(struct joy_hwconfig *c, uint32_t type, int rudder)
{
    uint32_t f = 0, b = 0;
    if (!joy_type_hws(type, &f, &b)) {
        c->flags = c->nbuttons = c->usage = c->type = 0;
        return;
    }
    c->flags = f;
    c->nbuttons = b;
    c->usage = JOY_US_PRESENT_ | (rudder ? JOY_US_HASRUDDER_ : 0);
    c->type = type;
}
