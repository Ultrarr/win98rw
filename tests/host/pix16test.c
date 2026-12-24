/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GDI32's rows between 16 bits and 24 or 32, or the two kinds of 16
 * (w32/gdi32/pix16.h), against single pixels: every 16-bit pixel, both formats,
 * every place in a dword and length, and nothing beside them. 32-bit, without
 * a C library, as walktest.c. The exit status is the line that failed. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned u32;
#define NULL ((void *)0)

static _Noreturn void finish(int status)
{
    for (;;)
        __asm__ volatile("int $0x80" :: "a"(1), "b"(status & 255 ? status & 255 : status != 0));
}
#define CHECK(x) do { if (!(x)) finish(__LINE__); } while (0)
#include "../../w32/gdi32/pix16.h"

#define MOST 40
#define EDGE 16                         /* bytes before the first pixel */
#define BYTES (EDGE + 4 * MOST + 24)
static u32 seed = 1;
static u32 any(void) { return seed = seed * 1103515245 + 12345, seed >> 16 | seed << 16; }

/* a channel of so many bits to 8: its lowest bit repeated (BitBlt), or in proportion */
static u32 repeat(u32 v, int bits) { return v << (8 - bits) | (v & 1 ? (1u << (8 - bits)) - 1 : 0); }
static u32 share(u32 v, int bits) { return v * 255 / ((1u << bits) - 1); }
static u32 wide(u32 v, int six, u32 (*channel)(u32, int))
{
    return six ? channel(v >> 11 & 31, 5) << 16 | channel(v >> 5 & 63, 6) << 8 | channel(v & 31, 5)
               : channel(v >> 10 & 31, 5) << 16 | channel(v >> 5 & 31, 5) << 8 | channel(v & 31, 5);
}
static u32 small(u32 v, int six, int spare)
{
    u32 r = v >> 19 & 31, g = v >> 8 & 255, b = v >> 3 & 31;
    return six ? r << 11 | g >> 2 << 5 | b : (spare ? v >> 24 & 1 : 0) << 15 | r << 10 | g >> 3 << 5 | b;
}

static u32 two[2][512], three[2][128];
static u8 from[BYTES] __attribute__((aligned(4096))), got[BYTES] __attribute__((aligned(4096))), want[BYTES] __attribute__((aligned(4096)));

static u32 load(const u8 *p, int bytes)
{
    u32 v = 0;
    while (bytes--)
        v = v << 8 | p[bytes];
    return v;
}
static void store(u8 *p, int bytes, u32 v) { for (; bytes--; v >>= 8) *p++ = (u8)v; }
static void noise(void)
{
    for (int i = 0; i < BYTES; i++) {
        from[i] = (u8)any();
        got[i] = want[i] = (u8)any();
    }
}
static void same(void)
{
    for (int i = 0; i < BYTES; i++)
        CHECK(got[i] == want[i]);
}

/* all the loops, n pixels from p to q */
static void all(int at, int to, int n)
{
    const u8 *p = from + EDGE + at;
    u8 *q = got + EDGE + to, *w = want + EDGE + to;
    for (int six = 0; six < 2; six++)
        for (int k = 0; k < 2; k++) {   /* k: the spare bit counts, or which side is aligned first */
            u32 keep = six || k ? 0xFFFFFFFF : 0x7FFF7FFF;
            if (!(at & 1) && !(to & 3)) {
                noise();
                for (int i = 0; i < n; i++) {
                    u32 v = load(p + 2 * i, 2);
                    store(w + 4 * i, 4, wide(v, six, repeat) | (six || !k ? 0 : v >> 15 << 24));
                }
                row_16_32((u32 *)q, p, n, two[six], keep);
                same();
            }
            if (!(at & 1)) {
                noise();
                for (int i = 0; i < n; i++)
                    store(w + 3 * i, 3, wide(load(p + 2 * i, 2), six, repeat));
                row_16_24(q, p, n, two[six], six ? 0xFFFFFFFF : 0x7FFF7FFF, k);
                same();
                noise();
                for (int i = 0; i < n; i++)
                    store(w + (3 + k) * i, 3 + k, wide(load(p + 2 * i, 2), six, share));
                row_16_rgb(q, k ? 32 : 24, p, n, three[six], six);
                same();
            }
            if (!((at | to) & 1)) {     /* six: from RGB555, k: green's lowest bit twice */
                noise();
                for (int i = 0; i < n; i++) {
                    u32 v = load(p + 2 * i, 2);
                    store(w + 2 * i, 2, six ? (v >> 10 & 31) << 11 | (v >> 5 & 31) << 6 | (k ? v & 32 : 0) | (v & 31)
                                            : (v >> 11) << 10 | (v >> 6 & 31) << 5 | (v & 31));
                }
                row_16_16(q, p, n, six, k);
                same();
            }
            if (!(to & 1)) {
                noise();
                for (int i = 0; i < n; i++)
                    store(w + 2 * i, 2, small(load(p + 4 * i, 4), six, k));
                row_32_16(q, p, n, six, k);
                same();
                noise();
                for (int i = 0; i < n; i++)
                    store(w + 2 * i, 2, small(load(p + 3 * i, 3), six, 0));
                row_24_16(q, p, n, six, k);
                same();
            }
        }
}

void _start(void);
void _start(void)
{
    __asm__ volatile("andl $-16, %%esp" ::: "memory");
    for (int six = 0; six < 2; six++) {
        for (u32 i = 0; i < 256; i++) {
            two[six][i] = wide(i, six, repeat);
            two[six][256 + i] = wide(i << 8, six, repeat) | (six ? 0 : i >> 7 << 24);
        }
        for (u32 i = 0; i < 32; i++) {
            three[six][i] = share(i, 5) << 16;
            three[six][96 + i] = share(i, 5);
        }
        for (u32 i = 0; i < 64; i++)
            three[six][32 + i] = (six ? share(i, 6) : share(i & 31, 5)) << 8;
        for (u32 v = 0; v < 0x10000; v++) {
            CHECK(widen(two[six], v) == (wide(v, six, repeat) | (six ? 0 : v >> 15 << 24)));
            CHECK(widen_3(three[six], v, six ? 11 : 10) == wide(v, six, share));
        }
    }
    for (int at = 0; at < 4; at++)
        for (int to = 0; to < 4; to++)
            for (int n = 0; n <= MOST; n++)
                all(at, to, n);
    finish(0);
}
