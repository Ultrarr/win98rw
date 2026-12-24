/* SPDX-License-Identifier: GPL-2.0-or-later */
/* GDI32's solid lines (w32/gdi32/walk.h) against the plain rule, in memory
 * and through the windows of a GD5429. 32-bit, without a C library: the
 * build has none of 32 bits. The exit status is the line that failed. */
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
static inline int iabs(int a) { return a < 0 ? -a : a; }
static inline int imin(int a, int b) { return a < b ? a : b; }
static inline int imax(int a, int b) { return a > b ? a : b; }

/* The card: 1 or 2 MiB, and what A0000h shows of it. The windows are copies,
 * which go back when they move. */
#define VRAM 0x200000u
static int pitch = 1280;
static u8 vram[VRAM] __attribute__((aligned(4096))), want[VRAM] __attribute__((aligned(4096)));
static u8 seen[0x10000] __attribute__((aligned(4096)));
static u8 gr[16], gc_index;
static u32 card = VRAM / 2;
static int on = 1, moves, visits;
#include "../../common/vendor/bankwin.h"
static struct w98rw_bankwin kernel;
static u32 steal;                       /* a DOS program takes the screen so many parts from now */

static void copy(u8 *to, const u8 *from, u32 n) { __asm__ volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(n) :: "memory"); }
static u32 where(int w) { return (u32)gr[9 + w] << (gr[11] & 0x20 ? 14 : 12); }
static void windows(int save)
{
    for (int w = 0; w < 2; w++) {
        CHECK(where(w) <= card - 0x8000);
        if (save)
            copy(vram + where(w), seen + w * 0x8000, 0x8000);
        else
            copy(seen + w * 0x8000, vram + where(w), 0x8000);
    }
}
static u8 inb(u16 port) { CHECK(port == 0x3CE); return gc_index; }
static void outb(u16 port, u8 v) { CHECK(port == 0x3CE); gc_index = v; }
static void outw(u16 port, u16 v)
{
    CHECK(port == 0x3CE && !on && kernel.base);     /* only while nobody can take the chip */
    windows(1);
    gc_index = (u8)v;
    gr[v & 15] = (u8)(v >> 8);
    if ((v & 15) == 0x0B)               /* steps of another size: nonsense until both are set */
        gr[9] = gr[10] = 0;
    windows(0);
    moves++;
}
#define BANK_HOST
#define BANK_SEEN seen
static int irq_on(void) { return on; }
static void irq_off(void) { CHECK(on); on = 0; }
static void irq_back(int was)
{
    on = was;
    visits++;
    if (steal && !--steal) {
        windows(1);
        kernel.base = 0;
    }
}
#include "../../w32/gdi32/walk.h"

static u32 seed = 1;
static int any(int n) { seed = seed * 1103515245 + 12345; return (int)((seed >> 8) % (u32)n); }

static u32 value = 0x5A5A5A5A, keep;     /* a pixel q becomes q & keep ^ value; keep 0: a colour */

static void put(u8 *bits, int bypp, int x, int y)
{
    u8 *p = bits + y * pitch + x * bypp;
    for (int i = 0; i < bypp; i++)
        p[i] = (u8)((p[i] & keep >> 8 * i) ^ value >> 8 * i);
}

/* mostly those that keep all or nothing of a byte, as the pen of one colour */
static void ink(int mix)
{
    static const u32 some[] = { 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFF7FFF, 0x00FF00F0, 0x12345678 };
    keep = mix ? some[any(5)] : 0;
    value = mix ? (u32)any(1 << 24) * 0x101u : 0x5A5A5A5A;
}

/* The rule of thin, a pixel at a time: from the left end, the shorter side
 * rounded half down along x, half toward the top end's column along y */
static void plain(u8 *bits, int bypp, int x0, int y0, int x1, int y1)
{
    int flip = x1 < x0, ax = flip ? x1 : x0, ay = flip ? y1 : y0, dx = iabs(x1 - x0), dy = flip ? y0 - y1 : y1 - y0;
    int n = imax(dx, iabs(dy));
    for (int i = flip; i < n + flip; i++) {
        int m = dx >= iabs(dy) ? iabs(dy) : dx, a = 2 * m * i + n - (dy < 0 ? 0 : 1), off = a / (2 * n);
        put(bits, bypp, ax + (dx >= iabs(dy) ? i : off), ay + (dx >= iabs(dy) ? (dy < 0 ? -off : off) : (dy < 0 ? -i : i)));
    }
}

static void same(void)
{
    u32 n = VRAM / 4;
    const u8 *a = vram, *b = want;
    __asm__ volatile("repe cmpsl; je 1f; incl %0\n 1:" : "+c"(n), "+S"(a), "+D"(b) :: "memory", "cc");
    CHECK(!n);
}

static void ends(int bypp, int *x, int *y, int kind)
{
    int w = pitch / bypp, h = 480;
    x[0] = any(w); x[1] = any(w); y[0] = any(h); y[1] = any(h);
    if (kind == 1)                      /* nearly level */
        y[1] = imin(h - 1, y[0] + any(4));
    if (kind == 2)                      /* nearly upright */
        x[1] = imin(w - 1, x[0] + any(4));
    if (kind == 3) {                    /* 45 degrees */
        int n = any(imin(w, h) - 1);
        x[0] = any(w - n); x[1] = x[0] + n;
        y[0] = any(h - n); y[1] = y[0] + n;
        if (any(2)) { int t = y[0]; y[0] = y[1]; y[1] = t; }
    }
    if (kind == 4) {                    /* all rows */
        y[0] = any(2) ? 0 : h - 1;
        y[1] = h - 1 - y[0];
    }
    if (any(2)) { int t = x[0]; x[0] = x[1]; x[1] = t; t = y[0]; y[0] = y[1]; y[1] = t; }
}

void _start(void)
{
    __asm__ volatile("andl $-16,%esp");
    int x[2], y[2];
    for (int bypp = 1; bypp <= 4; bypp++) {
        pitch = bypp == 3 ? 1920 : 1280;
        for (int i = 0; i < 8000; i++) {
            ends(bypp, x, y, i % 6);
            if (x[0] == x[1] && y[0] == y[1])
                continue;
            ink(i & 8 && y[0] != y[1]);
            if (keep)
                line_mix(vram, pitch, bypp, value, keep, x[0], y[0], x[1], y[1]);
            else
                line_walk(vram, pitch, bypp, value, x[0], y[0], x[1], y[1]);
            plain(want, bypp, x[0], y[0], x[1], y[1]);
            if (i % 50 == 49) {
                same();
                __builtin_memset(vram, 0, VRAM);
                __builtin_memset(want, 0, VRAM);
            }
        }
    }
    int stolen = 0;
    for (int kind = 0; kind < 6; kind++)
        for (int i = 0; i < 3000; i++) {
            int bypp = 1 + (kind >> 1);
            card = kind & 1 ? VRAM : VRAM / 2;
            pitch = bypp < 3 ? 1280 : kind & 1 ? 2400 : 1920;
            /* where the screen starts: on 2 MiB in the first, across both or up to the end */
            u32 screen = kind & 1 ? (u32[]){ 0, VRAM / 2 - 240 * (u32)pitch, VRAM - 480 * (u32)pitch }[i % 3] : 0;
            int steps = kind & 1 ? 34 : 18;
            /* as VFlatD left them, one window perhaps not in use */
            gr[11] = kind & 1 || any(2) ? 0x21 : 1;
            u32 a = (u32)any(steps) * 0x8000, c = any(2) ? a + 0x8000 : (u32)any(steps) * 0x8000;
            int shift = gr[11] & 0x20 ? 14 : 12;
            gr[9] = (u8)(a >> shift);
            gr[10] = (u8)(c >> shift);
            gc_index = (u8)any(16);
            windows(0);
            u8 before[4] = { gr[9], gr[10], gr[11], gc_index };
            kernel.base = (u32)vram;
            kernel.size = card;
            kernel.mode = gr[11];
            kernel.at[0] = a + 1;
            kernel.at[1] = c + 1;
            steal = any(8) ? 0 : (u32)any(6) + 1;
            struct bankwin b;
            CHECK(bank_open(&b, &kernel, vram + screen, pitch));
            for (int k = any(6); k >= 0; k--) {
                ends(bypp, x, y, any(7));
                if (x[0] == x[1] && y[0] == y[1])
                    continue;
                ink(any(2) && y[0] != y[1]);
                if (keep)
                    line_banked_mix(&b, vram + screen, pitch, bypp, value, keep, x[0], y[0], x[1], y[1]);
                else
                    line_banked(&b, vram + screen, pitch, bypp, value, x[0], y[0], x[1], y[1]);
                if (b.at == BANK_NONE && kernel.base)
                    windows(0);         /* linear writes, which these copies have not seen */
                plain(want + screen, bypp, x[0], y[0], x[1], y[1]);
            }
            bank_close(&b);
            CHECK(on);
            if (kernel.base) {
                windows(1);
                CHECK(gr[9] == before[0] && gr[10] == before[1] && gr[11] == before[2] && gc_index == before[3]);
            } else {
                stolen++;
            }
            same();
            if (i % 50 == 49) {
                __builtin_memset(vram, 0, VRAM);
                __builtin_memset(want, 0, VRAM);
            }
        }
    CHECK(moves > 5000 && stolen > 20 && visits > 5000);
    finish(0);
}
