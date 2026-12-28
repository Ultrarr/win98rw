/* Host unit test for common/joy.c: the game port read is simulated the way
 * the kernel samples port 201h (a sample every few PIT counts, with
 * jitter, noise at the edges), then decoded; plus the port mapping of the
 * joystick types, the scaling, the self-calibration and the dead zone.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "../../common/joy.h"
#include "../../w32/dinput/axis.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("joytest: FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static unsigned seed = 12345;
static unsigned rnd(unsigned n) { seed = seed * 1103515245u + 12345u; return (seed >> 16) % n; }

/* One read as kernel/input.c makes it: axis a's bit is high until end[a]
 * (0: never high, JOY_NOAXIS: never ends); a sample every step counts
 * (plus up to jitter more); bounce makes a bit flicker around its fall. */
static int simulate(const unsigned end[4], unsigned mask, unsigned step, unsigned jitter, int bounce,
                    struct joy_edge *e)
{
    int n = 0;
    unsigned t = 1 + rnd(3), last = 0;
    for (;;) {
        unsigned v = 0;
        for (int a = 0; a < 4; a++) {
            int high = end[a] && t < end[a];
            if (bounce && end[a] && end[a] != JOY_NOAXIS && t >= end[a] && t < end[a] + 6)
                high = rnd(2);
            v |= (unsigned)high << a;
        }
        if (!n || v != e[n - 1].bits) {
            if (n == JOY_MAXEDGES)
                n--;
            e[n].t = (uint16_t)t;
            e[n].before = (uint16_t)(n ? last : 0);
            e[n].bits = (uint8_t)v;
            n++;
        }
        last = t;
        if (!(v & mask) || t > JOY_TIMEOUT)
            break;
        t += step + (jitter ? rnd(jitter + 1) : 0);
    }
    return n;
}

static void read_case(const char *what, unsigned x, unsigned y, unsigned x2, unsigned y2, unsigned mask,
                      unsigned step, unsigned jitter, int bounce)
{
    unsigned end[4] = { x, y, x2, y2 };
    for (int rep = 0; rep < 200; rep++) {
        struct joy_edge e[JOY_MAXEDGES];
        int n = simulate(end, mask, step, jitter, bounce, e);
        uint16_t t[4];
        joy_decode(e, n, t);
        for (int a = 0; a < 4; a++) {
            if (!(mask & (1u << a)))
                continue;
            if (!end[a] || end[a] == JOY_NOAXIS) {
                CHECK(t[a] == JOY_NOAXIS, "%s: axis %d answered %u", what, a, t[a]);
                continue;
            }
            unsigned tol = step + jitter + (bounce ? 6 : 0);
            int d = (int)t[a] - (int)end[a];
            CHECK(t[a] != JOY_NOAXIS && (d < 0 ? -d : d) <= (int)tol, "%s: axis %d %u, wanted %u +- %u",
                  what, a, t[a], end[a], tol);
        }
    }
}

static void reads(void)
{
    /* a centred stick, both axes, a sample every 5 counts (an ISA port) */
    read_case("centred", 690, 700, JOY_NOAXIS, JOY_NOAXIS, 0x3, 5, 0, 0);
    /* the extremes of a 100 kilohm stick, a slow port with jitter */
    read_case("extremes", 30, 1340, JOY_NOAXIS, JOY_NOAXIS, 0x3, 6, 4, 0);
    /* four axes with noise at each fall */
    read_case("four axes, noisy", 400, 900, 1200, 60, 0xF, 4, 2, 1);
    /* a fast PCI-era port: a sample per count */
    read_case("fast", 512, 513, 1000, 1001, 0xF, 1, 0, 0);
    /* nothing plugged in: every axis times out */
    read_case("no stick", JOY_NOAXIS, JOY_NOAXIS, JOY_NOAXIS, JOY_NOAXIS, 0xF, 5, 0, 0);
    /* only joystick 1 plugged in, all four asked */
    read_case("one stick", 600, 650, JOY_NOAXIS, JOY_NOAXIS, 0xF, 5, 1, 0);

    /* not a one-shot: the bits low at once (a port reading 00h) */
    struct joy_edge z[1] = { { 2, 0, 0 } };
    uint16_t t[4];
    joy_decode(z, 1, t);
    CHECK(t[0] == JOY_NOAXIS && t[3] == JOY_NOAXIS, "a port reading 0 answered");
    /* no game port: FFh until the timeout */
    struct joy_edge f[1] = { { 2, 0, 0xF } };
    joy_decode(f, 1, t);
    CHECK(t[0] == JOY_NOAXIS && t[1] == JOY_NOAXIS, "a port reading FFh answered");
    joy_decode(f, 0, t);
    CHECK(t[2] == JOY_NOAXIS, "no samples answered");
}

static void maps(void)
{
    struct joy_map m;
    unsigned mask = joy_map(0, 0, 2, 0, &m);       /* 2 axes, 2 buttons */
    CHECK(mask == 0x3 && m.naxes == 2 && m.nbuttons == 2 && m.axis[0] == 0 && m.axis[1] == 1 && m.axis[2] < 0,
          "2A 2B: mask %x axes %d", mask, m.naxes);
    mask = joy_map(0, 0x1, 4, 0, &m);                /* HASZ: a throttle on J2 Y */
    CHECK(mask == 0xB && m.naxes == 3 && m.axis[2] == 3 && m.nbuttons == 4, "3A 4B: mask %x", mask);
    mask = joy_map(0, 0x1 | 0x80000, 4, 0, &m);      /* HASZ | HASR: rudder on J2 X */
    CHECK(mask == 0xF && m.naxes == 4 && m.axis[3] == 2, "4A: mask %x", mask);
    mask = joy_map(0, 0, 4, 0x1, &m);                /* JOY_US_HASRUDDER */
    CHECK(mask == 0x7 && m.axis[3] == 2 && m.axis[2] < 0, "rudder: mask %x", mask);
    mask = joy_map(0, 0x80 | 0x400, 2, 0, &m);       /* X is J1 Y, Y is J1 X */
    CHECK(m.axis[0] == 1 && m.axis[1] == 0 && mask == 0x3, "swapped axes");
    mask = joy_map(0, 0x1 | 0x8000, 4, 0, &m);       /* Z is J2 X */
    CHECK(m.axis[2] == 2 && mask == 0x7, "Z on J2 X: mask %x", mask);
    mask = joy_map(0, 0, 9, 0, &m);
    CHECK(m.nbuttons == 4, "more than 4 buttons");
    mask = joy_map(1, 0, 4, 0, &m);                  /* joystick 2 */
    CHECK(mask == 0xC && m.axis[0] == 2 && m.axis[1] == 3 && m.nbuttons == 2 && m.button[0] == 2 &&
          m.button[1] == 3, "joystick 2: mask %x", mask);
}

static void scales(void)
{
    CHECK(joy_scale(30, 30, 690, 1340) == 0, "min");
    CHECK(joy_scale(10, 30, 690, 1340) == 0, "below min");
    CHECK(joy_scale(690, 30, 690, 1340) == 32768, "center %u", joy_scale(690, 30, 690, 1340));
    CHECK(joy_scale(1340, 30, 690, 1340) == 65535, "max");
    CHECK(joy_scale(5000, 30, 690, 1340) == 65535, "above max");
    unsigned q = joy_scale(360, 30, 690, 1340);      /* halfway below the center */
    CHECK(q >= 16300 && q <= 16500, "lower half %u", q);
    q = joy_scale(1015, 30, 690, 1340);              /* halfway above */
    CHECK(q >= 49050 && q <= 49250, "upper half %u", q);
    unsigned prev = 0;
    for (unsigned r = 30; r <= 1340; r++) {
        unsigned v = joy_scale(r, 30, 690, 1340);
        CHECK(v >= prev, "not monotonic at %u", r);
        prev = v;
    }
    CHECK(joy_scale(500, 100, 50, 900) == 32768, "bad center is the middle: %u", joy_scale(500, 100, 50, 900));
    CHECK(joy_scale(500, 900, 500, 100) == 32768, "empty range");
    CHECK(joy_scale(0xFFFFFFFFu, 0, 0x7FFFFFFFu, 0xFFFFFFFFu) == 65535, "huge calibration values");

    struct joy_auto a = { 0, 0, 0, 0 };
    joy_auto_seen(&a, 700);
    CHECK(a.have && a.center == 700 && a.min == 175 && a.max == 1225, "auto start %u %u %u", a.min, a.center, a.max);
    CHECK(joy_scale(700, a.min, a.center, a.max) == 32768, "auto center");
    joy_auto_seen(&a, 1400);
    joy_auto_seen(&a, 40);
    CHECK(a.min == 40 && a.max == 1400 && a.center == 700, "auto grows %u %u", a.min, a.max);
    CHECK(joy_scale(1400, a.min, a.center, a.max) == 65535 && joy_scale(40, a.min, a.center, a.max) == 0,
          "auto extremes");
    struct joy_auto b = { 0, 0, 0, 0 };
    joy_auto_seen(&b, 0);
    CHECK(b.max > b.min, "auto from 0");

    CHECK(joy_deadzone(33000, 5) == 32768, "inside the dead zone");
    CHECK(joy_deadzone(40000, 5) == 40000, "outside the dead zone");
    CHECK(joy_deadzone(0, 0) == 0 && joy_deadzone(32768, 0) == 32768, "no dead zone");
    CHECK(joy_deadzone(0, 100) == 32768, "full dead zone");
}

static void directinput(void)
{
    int32_t last = INT32_MIN;
    for (int i = 0; i <= 65535; i++) {
        CHECK(di_axis(i, 0, 65535, 0, 10000) == i, "default axis %d", i);
        int32_t x = di_axis(i, INT32_MIN, INT32_MAX, 0, 10000);
        CHECK(x >= last, "full range reversed at %d", i);
        if (!i || i == 32768 || i == 65535)
            CHECK(x == (!i ? INT32_MIN : i == 32768 ? 0 : INT32_MAX), "full range at %d", i);
        last = x;
    }
    CHECK(di_axis(0, -1000, 1000, 500, 9000) == -1000, "negative saturation");
    CHECK(di_axis(65535, -1000, 1000, 500, 9000) == 1000, "positive saturation");
    CHECK(di_axis(33000, -1000, 1000, 500, 9000) == 0, "axis dead zone");
    CHECK(di_axis(65535, -1000, 1000, 10000, 10000) == 0, "full axis dead zone");
    CHECK(di_axis(16384, -1000, 1000, 0, 10000) == -500, "half travel");
}

static void types(void)
{
    uint32_t f, b;
    CHECK(!joy_type_name(0) && !joy_type_name(1) && !joy_type_name(12), "names of non-types");
    CHECK(joy_type_hws(2, &f, &b) && f == 0 && b == 2, "2A 2B");
    CHECK(joy_type_hws(8, &f, &b) && f == 0x1 && b == 4, "3A 4B: %x %u", f, b);
    CHECK(joy_type_hws(9, &f, &b) && f == 0x20 && b == 4, "4B gamepad");
    CHECK(joy_type_hws(11, &f, &b) && f == 0x11 && b == 4, "4B yoke with throttle");
    struct joy_hwconfig c = { 0 };
    c.min[0] = 30;
    c.calflags = 1;
    joy_config_type(&c, 7, 1);      /* 3A 2B with a rudder */
    CHECK(c.type == 7 && c.flags == 0x1 && c.nbuttons == 2 && c.usage == 3 && c.min[0] == 30 && c.calflags == 1,
          "config type");
    struct joy_map m;
    CHECK(joy_map(0, c.flags, c.nbuttons, c.usage, &m) == 0xF && m.naxes == 4, "3A with a rudder: 4 axes");
    joy_config_type(&c, 0, 0);
    CHECK(!c.type && !c.usage && c.min[0] == 30, "config none");
}

int main(void)
{
    reads();
    maps();
    types();
    scales();
    directinput();
    if (fails)
        return 1;
    printf("joytest: PASS\n");
    return 0;
}
