/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GDI32's pixels of three bytes (w32/gdi32/pix24.h) against single bytes:
 * fills, runs, the ink of text, and rows to and from 32 bits, at every
 * alignment and length, and nothing beside them. 32-bit, without a C
 * library, as walktest.c. The exit status is the line that failed. */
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
#include "../../w32/gdi32/pix24.h"

#define PITCH 256
#define ROWS 6
#define EDGE 16                         /* before the first pixel */
static u8 got[PITCH * ROWS] __attribute__((aligned(4096))), want[PITCH * ROWS] __attribute__((aligned(4096)));
static u32 seed = 1;
static u32 any(void) { return seed = seed * 1103515245 + 12345, seed >> 8; }

static void noise(void)
{
    for (int i = 0; i < PITCH * ROWS; i++)
        got[i] = want[i] = (u8)any();
}
static void same(void)
{
    for (int i = 0; i < PITCH * ROWS; i++)
        CHECK(got[i] == want[i]);
}
static void plain(u8 *p, u32 v)
{
    p[0] = (u8)v;
    p[1] = (u8)(v >> 8);
    p[2] = (u8)(v >> 16);
}

void _start(void);
void _start(void)
{
    static u32 wide[80], to[84];
    __asm__ volatile("andl $-16, %%esp" ::: "memory");
    for (int at = EDGE; at < EDGE + 4; at++)
        for (int n = 0; n <= 70; n++) {
            u32 v = any();
            noise();                    /* a rectangle, and a run */
            for (int y = 0; y < ROWS; y++)
                for (int x = 0; x < n; x++)
                    plain(want + y * PITCH + at + 3 * x, v);
            fill24(got + at, PITCH, n, ROWS - 1, v);
            CHECK(run_fill24(got + (ROWS - 1) * PITCH + at, v & 0xFFFFFF, n) == got + (ROWS - 1) * PITCH + at + 3 * n);
            same();

            noise();                    /* from 32 bits, whose fourth byte is anything */
            for (int x = 0; x < n; x++) {
                wide[x] = any() << 8 | (any() & 255);
                plain(want + at + 3 * x, wide[x]);
            }
            row_32_24(got + at, wide, n);
            same();

            for (int x = 0; x < 84; x++)        /* and back */
                to[x] = 0x12345678;
            row_24_32(to + 2, got + at, n);
            for (int x = 0; x < 84; x++)
                CHECK(to[x] == (x < 2 || x >= n + 2 ? 0x12345678 : wide[x - 2] & 0xFFFFFF));
            same();
        }
    for (int n = 1; n <= 9; n++) {
        row_24_32(to, got, n);
        for (int x = 0; x < n; x++)
            CHECK(to[x] == (got[3 * x] | (u32)got[3 * x + 1] << 8 | (u32)got[3 * x + 2] << 16));
    }
    for (int at = EDGE; at < EDGE + 4; at++)
        for (u32 bits = 0; bits < 256; bits++)
            for (u32 cm = 0xFF; cm; cm = cm << 1 & 0xFF) {
                u8 col[ROWS] = { (u8)bits, (u8)~bits, 0, 0xFF, (u8)(bits * 5), (u8)(bits ^ 0x5A) };
                u32 v = any();
                const struct four24 f = four24(v);
                noise();
                for (int y = 0; y < ROWS; y++)
                    for (int x = 0; x < 8; x++)
                        if (col[y] & cm & 0x80u >> x)
                            plain(want + y * PITCH + at + 3 * x, v);
                ink24(got + at, PITCH, col, ROWS, cm, &f);
                same();
            }
    finish(0);
}
