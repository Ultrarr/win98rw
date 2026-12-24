/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The pixels of solid lines one pixel wide, where the CPU draws them: in
 * memory, in a linear frame buffer, and through the windows of a banked one
 * (bankwin.h). Which pixels they are: docs/cleanroom/pens.md. A raster
 * operation makes q & keep ^ v of a pixel q, where v alone is the color of
 * other lines (the functions named mix). A header, so
 * that tests/host/walktest.c can compare them with the plain rule. */
#ifndef GDI32_WALK_H
#define GDI32_WALK_H
#include "bankwin.h"

typedef u16 __attribute__((may_alias, aligned(1))) u16_;

/* A pixel of three bytes: a word and a byte, as nothing beside it may be
 * read or written */
static inline __attribute__((always_inline)) void put24(u8 *p, u32 v)
{
    *(u16_ *)p = (u16)v;
    p[2] = (u8)(v >> 16);
}
static inline __attribute__((always_inline)) void mix24(u8 *p, u32 v, u32 keep)
{
    *(u16_ *)p = (u16)((*(u16_ *)p & keep) ^ v);
    p[2] = (u8)((p[2] & keep >> 16) ^ v >> 16);
}

/* A line with its next pixel at p. err is how far it is from the next step
 * across, less a whole one, so its sign tells when to take it. */
struct walk {
    u8 *p;
    int n;                              /* pixels to go */
    int inc, den, err;
    int up, flip;                       /* it goes up from its left end; it began at its right end */
    int every, both;                    /* a step along the line, and one that goes across too */
};

/* The line from (x0, y0) up to, not including, (x1, y1), another point on
 * another row: what thin does without clipping */
static inline __attribute__((always_inline)) void walk_start(struct walk *w, u8 *bits, int pitch, int bypp, int x0, int y0, int x1, int y1)
{
    int dx = x1 - x0, dy = y1 - y0, flip = dx < 0;
    if (flip) {                         /* from the left end, and one step before the first pixel */
        dx = -dx;
        dy = -dy;
        x0 = x1;
        y0 = y1;
    }
    w->p = bits + y0 * pitch + x0 * bypp;
    int down = pitch, up = 0;
    if (dy < 0) {
        dy = -dy;
        down = -down;
        up = 1;
    }
    w->n = dx;
    w->inc = 2 * dy;
    w->every = bypp;
    if (dx < dy) {
        w->n = dy;
        w->inc = 2 * dx;
        w->every = down;
    }
    w->both = bypp + down;
    w->up = up;
    w->flip = flip;
    w->den = 2 * w->n;
    w->err = up - w->n - 1;
    if (flip) {
        w->err += w->inc;
        if (w->err >= 0) { w->err -= w->den; w->p += w->both; }
        else w->p += w->every;
    }
}

/* k pixels of it from p on; the caller takes them off n */
static inline __attribute__((always_inline)) u8 *walk_on(struct walk *w, u8 *p, int bypp, u32 v, int k)
{
    int inc = w->inc, den = w->den, err = w->err, every = w->every, both = w->both;
#define PUT(T) (*(T *)p = (T)v)
#define WALK(PUT)                                                       \
    do {                                                                \
        PUT;                                                            \
        if ((err += inc) >= 0) { err -= den; p += both; }               \
        else p += every;                                                \
    } while (--k)
    if (bypp == 1) WALK(PUT(u8));
    else if (bypp == 2) WALK(PUT(u16));
    else if (bypp == 3) WALK(put24(p, v));
    else WALK(PUT(u32));
#undef WALK
#undef PUT
    w->err = err;
    return p;
}

static inline __attribute__((always_inline)) void mix_on(struct walk *w, int bypp, u32 v, u32 keep)
{
    u8 *p = w->p;
    int inc = w->inc, den = w->den, err = w->err, every = w->every, both = w->both, k = w->n;
#define MIX(T) (*(T *)p = (T)((*(T *)p & keep) ^ v))
#define WALK(MIX)                                                       \
    do {                                                                \
        MIX;                                                            \
        if ((err += inc) >= 0) { err -= den; p += both; }               \
        else p += every;                                                \
    } while (--k)
    if (bypp == 1) WALK(MIX(u8));
    else if (bypp == 2) WALK(MIX(u16));
    else if (bypp == 3) WALK(mix24(p, v, keep));
    else WALK(MIX(u32));
#undef WALK
#undef MIX
}

/* A long line: the same pixels with less work for each. How far it is from
 * the next step across is a 32-bit fraction here, whose carry is that step.
 * What a pixel adds is rounded up, so after n of them it is too much by up
 * to n / 2^32. Distances are whole multiples of 1 / 2n, so nothing changes
 * if the line begins anywhere from its true distance up to n / 2^32 below
 * the next multiple. That is 1/2 for a line up and 1 / 2n less for a line
 * down; the latter begins 2n / 2^32 below 1/2, which is in that range for
 * all n up to 32768. */
struct run {
    u32 at, step;                       /* the fraction, and what a pixel adds to it */
    int every, cross;                   /* a step along the line, and what the carry adds */
};
#define RUN_MIN 48                      /* pixels that pay for the division */
#define RUN_FILL 0x15000000u            /* runs of more than twelve pixels, and for a division each */

/* (hi * 2^32 + lo) / by, hi < by */
static inline u32 div_long(u32 hi, u32 lo, u32 by, u32 *rest)
{
    u32 q;
    __asm__("divl %4" : "=a"(q), "=d"(*rest) : "0"(lo), "1"(hi), "r"(by) : "cc");
    return q;
}

static inline void run_start(struct run *r, const struct walk *w, int bypp)
{
    if (w->inc == w->den) {             /* diagonal: never a carry */
        r->at = r->step = 0;
        r->every = w->both;
        r->cross = bypp;
        return;
    }
    u32 rest;
    r->step = div_long((u32)w->inc, 0, (u32)w->den, &rest);
    r->step += rest != 0;
    r->at = 0x80000000u - (w->up ? 0 : (u32)w->den);
    if (w->flip)                        /* walk_start took the first step */
        r->at += r->step;
    r->every = w->every;
    r->cross = w->both - w->every;
}

/* n pixels of the color v, which fills all of it, from p on */
static inline u8 *run_fill(u8 *p, int bypp, u32 v, int n)
{
    unsigned di, cx;
    n *= bypp;
    if (n >= 8) {
        if ((u32)p & 1) { *p++ = (u8)v; n--; }
        if ((u32)p & 2) { *(u16 *)p = (u16)v; p += 2; n -= 2; }
        __asm__ volatile("rep stosl" : "=&D"(di), "=&c"(cx) : "0"(p), "1"(n >> 2), "a"(v) : "memory");
        p = (u8 *)di;
        n &= 3;
    }
    for (; n >= 2; n -= 2, p += 2)
        *(u16 *)p = (u16)v;
    if (n)
        *p++ = (u8)v;
    return p;
}

/* The same with three bytes a pixel: one by one up to a dword boundary, then
 * four at a time in three dwords */
static inline __attribute__((always_inline)) u8 *run_fill24(u8 *p, u32 v, int n)
{
    for (; n && (u32)p & 3; n--, p += 3)
        put24(p, v);
    if (n >= 4) {
        u32 a = v | v << 24, b = v >> 8 | v << 16, c = v >> 16 | v << 8;
        do {
            ((u32 *)p)[0] = a;
            ((u32 *)p)[1] = b;
            ((u32 *)p)[2] = c;
            p += 12;
        } while ((n -= 4) >= 4);
    }
    for (; n; n--, p += 3)
        put24(p, v);
    return p;
}
static inline __attribute__((always_inline)) u8 *run_mix24(u8 *p, u32 v, u32 keep, int n)
{
    for (; n && (u32)p & 3; n--, p += 3)
        mix24(p, v, keep);
    for (; n >= 4; n -= 4, p += 12) {
        u32 *q = (u32 *)p;
        q[0] = (q[0] & (keep | keep << 24)) ^ (v | v << 24);
        q[1] = (q[1] & (keep >> 8 | keep << 16)) ^ (v >> 8 | v << 16);
        q[2] = (q[2] & (keep >> 16 | keep << 8)) ^ (v >> 16 | v << 8);
    }
    for (; n; n--, p += 3)
        mix24(p, v, keep);
    return p;
}

/* k pixels of three bytes one by one, steep or flat, OP mov or xor. The word
 * goes to an even address: a card's memory takes an odd one in two parts.
 * So there is a loop for even pixels and one for odd ones. With an even
 * pitch a pixel is of the other kind after a step of three bytes. Down the
 * screen that is the step across (ON 1b, 4b), along a row every one
 * (ON 4f, 1b). The loops are asm, as GCC does not find the carry. */
#define EACH24(OP, ON_EVEN, ON_ODD)                                             \
    __asm__ volatile(" testl $1,%[p]\n jnz 4f\n"                                \
                     " 1: " OP "w %%ax,(%[p])\n " OP "b %%dh,2(%[p])\n"         \
                     " addl %[every],%[p]\n addl %[step],%[at]\n jc 2f\n"       \
                     " decl %[k]\n jnz " ON_EVEN "\n jmp 9f\n"                   \
                     " 2: addl %[cross],%[p]\n decl %[k]\n jz 9f\n"             \
                     " 4: " OP "b %%al,(%[p])\n " OP "w %%dx,1(%[p])\n"         \
                     " addl %[every],%[p]\n addl %[step],%[at]\n jc 5f\n"       \
                     " decl %[k]\n jnz " ON_ODD "\n jmp 9f\n"                    \
                     " 5: addl %[cross],%[p]\n decl %[k]\n jnz 1b\n 9:"         \
                     : [p] "+r"(p), [at] "+r"(at), [k] "+r"(k)                  \
                     : [every] "r"(every), [cross] "m"(cross), [step] "r"(step), "a"(v), "d"(v >> 8) : "cc", "memory")
/* Straight down, and at 45 degrees, there are no steps to count:
 * four pixels at a time, FIRST and THEN draw one of them */
#define UPRIGHT24(FIRST, THEN) do {                                             \
        for (int c = k & 3; c; c--)                                             \
            __asm__ volatile(FIRST "\n " THEN "\n addl %1,%0" : "+r"(p) : "r"(every), "a"(v), "d"(v >> 8) : "cc", "memory"); \
        for (int c = k >> 2; c; c--)                                            \
            __asm__ volatile(".rept 4\n " FIRST "\n " THEN "\n addl %1,%0\n .endr" \
                             : "+r"(p) : "r"(every), "a"(v), "d"(v >> 8) : "cc", "memory"); \
    } while (0)
static inline __attribute__((always_inline)) u8 *down24(u8 *p, int every, u32 v, int k)
{
    if ((u32)p & 1)
        UPRIGHT24("movb %%al,(%0)", "movw %%dx,1(%0)");
    else
        UPRIGHT24("movw %%ax,(%0)", "movb %%dh,2(%0)");
    return p;
}

/* k pixels of three bytes from p on, steep, flat or in runs */
static __attribute__((noinline)) u8 *run_on24(struct run *r, u8 *p, u32 v, int k)
{
    u32 at = r->at;
    const u32 step = r->step;
    const int cross = r->cross, every = r->every;
    v &= 0xFFFFFF;
    if (cross != 3 && step < RUN_FILL) {
        for (;;) {
            u32 n = (0xFFFFFFFFu - at) / step + 1;
            if (n > (u32)k) {
                p = run_fill24(p, v, k);
                at += (u32)k * step;
                break;
            }
            p = run_fill24(p, v, (int)n) + cross;
            at += n * step;
            if (!(k -= (int)n))
                break;
        }
    } else {
        if (!step)
            p = down24(p, every, v, k);
        else if (every & 1)
            EACH24("mov", "4f", "1b");
        else
            EACH24("mov", "1b", "4b");
    }
    r->at = at;
    return p;
}
static __attribute__((noinline)) u8 *run_mix_on24(struct run *r, u8 *p, u32 v, u32 keep, int k)
{
    u32 at = r->at;
    const u32 step = r->step;
    const int cross = r->cross, every = r->every;
    v &= 0xFFFFFF;
    keep &= 0xFFFFFF;
    if (cross != 3 && step < RUN_FILL) {
        for (;;) {
            u32 n = (0xFFFFFFFFu - at) / step + 1;
            if (n > (u32)k) {
                p = run_mix24(p, v, keep, k);
                at += (u32)k * step;
                break;
            }
            p = run_mix24(p, v, keep, (int)n) + cross;
            at += n * step;
            if (!(k -= (int)n))
                break;
        }
    } else if (keep == 0xFFFFFF) {
        if (!step && (u32)p & 1)
            UPRIGHT24("xorb %%al,(%0)", "xorw %%dx,1(%0)");
        else if (!step)
            UPRIGHT24("xorw %%ax,(%0)", "xorb %%dh,2(%0)");
        else if (every & 1)
            EACH24("xor", "4f", "1b");
        else
            EACH24("xor", "1b", "4b");
    } else {
        u8 v2 = (u8)(v >> 16), keep2 = (u8)(keep >> 16);
        __asm__ volatile("1: movw (%[p]),%%ax\n andw %w[keep],%%ax\n xorw %w[v],%%ax\n movw %%ax,(%[p])\n"
                         " movb 2(%[p]),%%al\n andb %[keep2],%%al\n xorb %[v2],%%al\n movb %%al,2(%[p])\n"
                         " addl %[every],%[p]\n addl %[step],%[at]\n jnc 2f\n addl %[cross],%[p]\n 2: decl %[k]\n jnz 1b"
                         : [p] "+r"(p), [at] "+r"(at), [k] "+rm"(k)
                         : [every] "rm"(every), [cross] "rm"(cross), [step] "r"(step),
                           [v] "rm"(v), [keep] "rm"(keep), [v2] "m"(v2), [keep2] "m"(keep2) : "eax", "cc", "memory");
    }
    r->at = at;
    return p;
}

/* The first k mod 8 pixels one by one, the others eight at a time. Each
 * eight are one asm statement: between more of them GCC moves registers. */
#define TIMES8(X) X X X X X X X X
/* Steep: ADC takes both steps at once, on the address in pixels */
#define STEEP(MOV, UNIT) do {                                                   \
        u32 i = (u32)p / UNIT, every = (u32)(r->every / UNIT);                  \
        for (int c = k & 7; c; c--)                                             \
            __asm__ volatile(MOV "\n addl %4,%1\n adcl %3,%0\n"                 \
                             : "+r"(i), "+r"(at) : "a"(v), "r"(every), "r"(step) : "cc", "memory"); \
        for (int c = k >> 3; c; c--)                                            \
            __asm__ volatile(TIMES8(MOV "\n addl %4,%1\n adcl %3,%0\n")         \
                             : "+r"(i), "+r"(at) : "a"(v), "r"(every), "r"(step) : "cc", "memory"); \
        p = (u8 *)(i * UNIT);                                                   \
    } while (0)
/* Along the row: the address goes on by hand every eighth pixel */
#define FLAT(MOV, UNIT) do {                                                    \
        for (int c = k & 7; c; c--, p += UNIT)                                  \
            __asm__ volatile(MOV ",(%0)\n addl %4,%1\n jnc 1f\n addl %3,%0\n 1:" \
                             : "+r"(p), "+r"(at) : "a"(v), "r"(cross), "r"(step) : "cc", "memory"); \
        for (int c = k >> 3; c; c--, p += 8 * UNIT)                             \
            __asm__ volatile(".irp n,0,1,2,3,4,5,6,7\n " MOV ",\\n*" #UNIT "(%0)\n" \
                             " addl %4,%1\n jnc 1f\n addl %3,%0\n 1:\n .endr"   \
                             : "+r"(p), "+r"(at) : "a"(v), "r"(cross), "r"(step) : "cc", "memory"); \
    } while (0)

/* k pixels from p on */
static __attribute__((noinline)) u8 *run_on(struct run *r, u8 *p, int bypp, u32 v, int k)
{
    if (bypp == 3)
        return run_on24(r, p, v, k);
    u32 at = r->at, step = r->step;
    int cross = r->cross;
    if (cross == bypp) {
        if (bypp == 1) STEEP("movb %b2,(%0)", 1);
        else if (bypp == 2) STEEP("movw %w2,(%0,%0)", 2);
        else STEEP("movl %2,(,%0,4)", 4);
    } else if (step < RUN_FILL) {
        if (bypp == 1)
            v = (v & 0xFF) * 0x01010101u;
        else if (bypp == 2)
            v = (v & 0xFFFF) * 0x00010001u;
        for (;;) {
            u32 n = (0xFFFFFFFFu - at) / step + 1;
            if (n > (u32)k) {
                p = run_fill(p, bypp, v, k);
                at += (u32)k * step;
                break;
            }
            p = run_fill(p, bypp, v, (int)n) + cross;
            at += n * step;
            if (!(k -= (int)n))
                break;
        }
    } else {
        if (bypp == 1) FLAT("movb %b2", 1);
        else if (bypp == 2) FLAT("movw %w2", 2);
        else FLAT("movl %2", 4);
    }
    r->at = at;
    return p;
}

/* The same for a raster operation. Its price is the pixel that is read, so
 * only the one that keeps all of it (XOR and its like) has a loop of its own. */
static inline u8 *run_mix(u8 *p, int bypp, u32 v, u32 keep, int n)
{
    n *= bypp;
#define MIX(T) do { *(T *)p = (T)((*(T *)p & keep) ^ v); p += sizeof(T); n -= (int)sizeof(T); } while (0)
    if (n && (u32)p & 1) MIX(u8);
    if (n >= 2 && (u32)p & 2) MIX(u16);
    while (n >= 4) MIX(u32);
    if (n >= 2) MIX(u16);
    if (n) MIX(u8);
#undef MIX
    return p;
}

#define STEEP_MIX(MOV, OP, S, UNIT, AT) do {                                    \
        u32 i = (u32)p / UNIT, every = (u32)(r->every / UNIT), q;               \
        for (int c = k; c; c--)                                                 \
            __asm__ volatile(MOV " " AT ",%2\n and" S " %5,%" OP "2\n xor" S " %6,%" OP "2\n mov" S " %" OP "2," AT "\n" \
                             " addl %4,%1\n adcl %3,%0"                         \
                             : "+r"(i), "+r"(at), "=&q"(q) : "r"(every), "r"(step), "m"(keep), "m"(v) : "cc", "memory"); \
        p = (u8 *)(i * UNIT);                                                   \
    } while (0)
#define FLAT_MIX(MOV, OP, S, UNIT) do {                                         \
        u32 q;                                                                  \
        for (int c = k; c; c--, p += UNIT)                                      \
            __asm__ volatile(MOV " (%0),%2\n and" S " %5,%" OP "2\n xor" S " %6,%" OP "2\n mov" S " %" OP "2,(%0)\n" \
                             " addl %4,%1\n jnc 1f\n addl %3,%0\n 1:"          \
                             : "+r"(p), "+r"(at), "=&q"(q) : "r"(cross), "r"(step), "m"(keep), "m"(v) : "cc", "memory"); \
    } while (0)

static __attribute__((noinline)) u8 *run_mix_on(struct run *r, u8 *p, int bypp, u32 v, u32 keep, int k)
{
    if (bypp == 3)
        return run_mix_on24(r, p, v, keep, k);
    u32 at = r->at, step = r->step, all = bypp == 1 ? 0xFF : bypp == 2 ? 0xFFFF : 0xFFFFFFFF;
    int cross = r->cross, whole = (keep & all) == all;
    if (cross == bypp) {
        if (whole) {
            if (bypp == 1) STEEP("xorb %b2,(%0)", 1);
            else if (bypp == 2) STEEP("xorw %w2,(%0,%0)", 2);
            else STEEP("xorl %2,(,%0,4)", 4);
        } else {
            if (bypp == 1) STEEP_MIX("movzbl", "b", "b", 1, "(%0)");
            else if (bypp == 2) STEEP_MIX("movzwl", "w", "w", 2, "(%0,%0)");
            else STEEP_MIX("movl", "", "l", 4, "(,%0,4)");
        }
    } else if (step < RUN_FILL) {
        if (bypp == 1) {
            v = (v & 0xFF) * 0x01010101u;
            keep = (keep & 0xFF) * 0x01010101u;
        } else if (bypp == 2) {
            v = (v & 0xFFFF) * 0x00010001u;
            keep = (keep & 0xFFFF) * 0x00010001u;
        }
        for (;;) {
            u32 n = (0xFFFFFFFFu - at) / step + 1;
            if (n > (u32)k) {
                p = run_mix(p, bypp, v, keep, k);
                at += (u32)k * step;
                break;
            }
            p = run_mix(p, bypp, v, keep, (int)n) + cross;
            at += n * step;
            if (!(k -= (int)n))
                break;
        }
    } else if (whole) {
        if (bypp == 1) FLAT("xorb %b2", 1);
        else if (bypp == 2) FLAT("xorw %w2", 2);
        else FLAT("xorl %2", 4);
    } else {
        if (bypp == 1) FLAT_MIX("movzbl", "b", "b", 1);
        else if (bypp == 2) FLAT_MIX("movzwl", "w", "w", 2);
        else FLAT_MIX("movl", "", "l", 4);
    }
    r->at = at;
    return p;
}

/* all of a line, in memory or where memory seems to be */
static inline __attribute__((always_inline)) void line_walk(u8 *bits, int pitch, int bypp, u32 v, int x0, int y0, int x1, int y1)
{
    if (y0 == y1) {
        int dx = x1 - x0;
        u8 *p = bits + y0 * pitch + x0 * bypp;
        unsigned di, cx;
        if (dx < 0) {
            p += (dx + 1) * bypp;
            dx = -dx;
        }
        if (bypp == 1)
            __asm__ volatile("rep stosb" : "=&D"(di), "=&c"(cx) : "0"(p), "1"(dx), "a"(v) : "memory");
        else if (bypp == 2)
            __asm__ volatile("rep stosw" : "=&D"(di), "=&c"(cx) : "0"(p), "1"(dx), "a"(v) : "memory");
        else if (bypp == 3)
            run_fill24(p, v & 0xFFFFFF, dx);
        else
            __asm__ volatile("rep stosl" : "=&D"(di), "=&c"(cx) : "0"(p), "1"(dx), "a"(v) : "memory");
        return;
    }
    struct walk w;
    walk_start(&w, bits, pitch, bypp, x0, y0, x1, y1);
    if (w.n >= RUN_MIN && (bypp == 3 || !((u32)w.p & (u32)(bypp - 1)))) {
        struct run r;
        run_start(&r, &w, bypp);
        run_on(&r, w.p, bypp, v, w.n);
        return;
    }
    walk_on(&w, w.p, bypp, v, w.n);
}

/* the same for a raster operation, y0 != y1 */
static void line_mix(u8 *bits, int pitch, int bypp, u32 v, u32 keep, int x0, int y0, int x1, int y1)
{
    struct walk w;
    walk_start(&w, bits, pitch, bypp, x0, y0, x1, y1);
    if (w.n >= RUN_MIN && (bypp == 3 || !((u32)w.p & (u32)(bypp - 1)))) {
        struct run r;
        run_start(&r, &w, bypp);
        run_mix_on(&r, w.p, bypp, v, keep, w.n);
        return;
    }
    mix_on(&w, bypp, v, keep);
}

/* The same on the screen of a banked card. A line that VFlatD's windows
 * show, or that is not tall, goes the way of all drawing (what comes next is
 * often near it, and then costs no fault); a taller one is drawn in parts,
 * each as far as the windows reach. Once they were moved the next lines
 * follow them, until bank_close. */
static inline __attribute__((always_inline)) void banked(struct bankwin *b, u8 *bits, int pitch, int bypp, u32 v, int mix, u32 keep,
                                                         int x0, int y0, int x1, int y1)
{
    u32 wide = (u32)(iabs(x1 - x0) + 1) * (u32)bypp;
    if (b->at == BANK_NONE && (u32)(iabs(y1 - y0) * pitch) < BANK_BOTH) {
        u32 l = (u32)bits - b->base + (u32)(imin(x0, x1) * bypp);
        u32 lo = l + (u32)(imin(y0, y1) * pitch), hi = l + (u32)(imax(y0, y1) * pitch) + wide - 1;
        if (hi - lo < BANK_BOTH / 2 || bank_shown(b, lo, hi)) {
            if (mix)
                line_mix(bits, pitch, bypp, v, keep, x0, y0, x1, y1);
            else
                line_walk(bits, pitch, bypp, v, x0, y0, x1, y1);
            return;
        }
    }
    struct walk w;
    struct run r;
    int level = !mix && y0 == y1, up = 0;
    if (level) {
        w.p = bits + y0 * pitch + (x0 < x1 ? x0 : x1 + 1) * bypp;
        w.n = iabs(x1 - x0);
    } else {
        walk_start(&w, bits, pitch, bypp, x0, y0, x1, y1);
        run_start(&r, &w, bypp);
        up = w.both < 0;
    }
    while (w.n) {
        u32 off = (u32)w.p - b->base, at = b->at;
        /* the windows show wide bytes from off on, and more rows? */
        if (at == BANK_NONE || off < at || off + wide > at + BANK_BOTH) {
            u32 step = bank_step(b);
            at = up ? (off + wide + step - 1) & ~(step - 1) : off & ~(step - 1);
            at = up ? (at > BANK_BOTH ? at - BANK_BOTH : 0) : at;
            if (at > b->k->size - BANK_BOTH)
                at = b->k->size - BANK_BOTH;
        }
        int k = w.n;
        if (!level) {
            int rows = bank_rows(b, up ? off - at : at + BANK_BOTH - wide - off);
            u32 rest;
            if (r.cross != bypp)        /* so many pixels before the step that is one too many */
                rows = (int)div_long((u32)rows, 0xFFFFFFFFu - r.at, r.step, &rest);
            k = imin(k, rows + 1);
        }
        irq_off();
        u8 *first = bank_move(b, at);
        if (!first) {
            irq_back(b->irq);
            first = (u8 *)b->base;
        }
        u8 *p = first + off;
        if (level)
            line_walk(p, 0, bypp, v, 0, 0, k, 0);
        else if (mix)
            p = run_mix_on(&r, p, bypp, v, keep, k);
        else if (bypp == 3 && !r.step)  /* many short parts: no calls for them */
            p = down24(p, r.every, v, k);
        else
            p = run_on(&r, p, bypp, v, k);
        if (first != (u8 *)b->base)
            irq_back(b->irq);
        w.p = (u8 *)b->base + (p - first);
        w.n -= k;
    }
}

static void line_banked(struct bankwin *b, u8 *bits, int pitch, int bypp, u32 v, int x0, int y0, int x1, int y1)
{
    banked(b, bits, pitch, bypp, v, 0, 0, x0, y0, x1, y1);
}

static void line_banked_mix(struct bankwin *b, u8 *bits, int pitch, int bypp, u32 v, u32 keep, int x0, int y0, int x1, int y1)
{
    banked(b, bits, pitch, bypp, v, 1, keep, x0, y0, x1, y1);
}
#endif
