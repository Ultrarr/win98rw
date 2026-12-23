/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c. */

/* ------------------------------------------- true colour rows, converted */

/* near16_of by cells: what the 8 by 8 by 8 colours with the same upper five
 * bits a channel give, + 8, so 0 to 15. CELL_ASK: not asked yet, CELL_SPLIT:
 * not all the same. A colour's answer is the nearest of fixed points, ties by
 * a fixed order, so those with one answer are a convex body: a cell whose
 * eight corners agree is inside it. The static colours never change while
 * near16.usable, so the cells are never out of date. */
enum { CELL_ASK = 0x40, CELL_SPLIT = 0x41 };
static u8 near_cell[32 * 32 * 32];
static u32 cell_red[256], cell_green[256], cell_blue[256];

static void near_cells_init(void)
{
    if (cell_red[255])
        return;
    memset(near_cell, CELL_ASK, sizeof near_cell);
    for (u32 i = 0; i < 256; i++) {
        cell_blue[i] = i >> 3;
        cell_green[i] = i >> 3 << 5;
        cell_red[i] = i >> 3 << 10;
    }
}

/* any colour, and its cell the first time */
static u8 near_ask(const u8 *p)
{
    u32 rgb = (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16, v = near16_of(rgb);
    u8 *cell = &near_cell[cell_blue[p[0]] | cell_green[p[1]] | cell_red[p[2]]];
    if (*cell == CELL_ASK) {
        int same = 1;
        for (u32 c = 0; c < 8 && same; c++)
            same = near16_of((rgb & 0xF8F8F8) | (c & 4 ? 0x070000 : 0) | (c & 2 ? 0x0700 : 0) | (c & 1 ? 7 : 0)) == v;
        *cell = same ? (u8)(v + 8) : CELL_SPLIT;
    }
    return (u8)v;
}

/* four pixels, v their cells: those without an answer are asked for */
static __attribute__((noinline)) u32 near_four(u32 v, const u8 *p, int step)
{
    for (int i = 0; i < 4; i++, p += step) {
        u32 cell = v & 255;
        cell = cell == CELL_SPLIT ? near16_of((u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16) :
               cell == CELL_ASK ? near_ask(p) : cell - 8;
        v = v >> 8 | cell << 24;
    }
    return v;
}

/* the cell of the pixel at p + at into a register's low byte, the three
 * before it on top. (A byte register of a longer one costs a Pentium II
 * more than it saves.) */
static inline __attribute__((always_inline)) u32 near_px(u32 four, const u8 *p, const int at)
{
#ifdef __i686__
    return four >> 8 | (u32)near_cell[cell_blue[p[at]] | cell_green[p[at + 1]] | cell_red[p[at + 2]]] << 24;
#else
    u32 i = 0, cell;
    __asm__("movb %c4(%3), %b1\n\t"
            "movl %c5(,%1,4), %2\n\t"
            "movb %c4+1(%3), %b1\n\t"
            "orl %c6(,%1,4), %2\n\t"
            "movb %c4+2(%3), %b1\n\t"
            "orl %c7(,%1,4), %2\n\t"
            "movb %c8(%2), %b0\n\t"
            "rorl $8, %0"
            : "+q"(four), "+q"(i), "=&r"(cell)
            : "r"(p), "i"(at), "i"(cell_blue), "i"(cell_green), "i"(cell_red), "i"(near_cell)
            : "cc", "memory");
    return four;
#endif
}

static inline __attribute__((always_inline)) void near_run(u8 *q, const u8 *p, const int step, int n)
{
    for (; n >= 4; n -= 4, p += 4 * step, q += 4) {     /* q may be video memory */
        u32 v = near_px(near_px(near_px(near_px(0, p, 0), p, step), p, 2 * step), p, 3 * step);
        if (v & CELL_ASK * 0x01010101u)
            v = near_four(v, p, step);
        else                            /* - 8 in each byte */
            v = ((v | 0x80808080) - 0x08080808) ^ 0x80808080;
        *(dword_ *)q = v;
    }
    for (; n > 0; n--, p += step)
        *q++ = near_ask(p);
}
static __attribute__((noinline)) void near_row(u8 *q, const u8 *p, int step, int n)
{
    if (step == 3)
        near_run(q, p, 3, n);
    else
        near_run(q, p, 4, n);
}

static __attribute__((noinline)) void high_row(u8 *q, const u8 *p, int step, int n, int green6)
{
    u16 *o = (u16 *)q;
    if (green6)
        for (; n > 0; n--, p += step)
            *o++ = (u16)((p[2] & 0xF8) << 8 | (p[1] & 0xFC) << 3 | p[0] >> 3);
    else
        for (; n > 0; n--, p += step)
            *o++ = (u16)((p[2] & 0xF8) << 7 | (p[1] & 0xF8) << 2 | p[0] >> 3);
}

/* n pixels at p, src's and of 24 or 32 bits, as dst's to q: what
 * conv_pixels makes of them. 0: not for these two. */
int direct_row(struct surf *dst, u8 *q, const struct surf *src, const u8 *p, int n)
{
    if (src->bpp < 24)
        return 0;
    if (dst->bpp == 16 && (dst->gmask == 0x7E0 || dst->gmask == 0x3E0)) {
        high_row(q, p, src->bpp / 8, n, dst->gmask == 0x7E0);
        return 1;
    }
    if (!static_screen(dst))
        return 0;
    if (near16.gen != screen_pal_gen + 1)
        near16_init();
    if (!near16.usable)
        return 0;
    near_cells_init();
    near_row(q, p, src->bpp / 8, n);
    return 1;
}

/* --------------------------------------------------------- scaled rows */

/* Keep the quotient and remainder of offset * src / dst. Start at the
 * clipped edge, but measure the offset from the full destination. */
struct blit_axis {
    int pos, step;
    u32 rem, delta;
};

static inline void blit_advance(struct blit_axis *a, u32 dst)
{
    a->pos += a->step;
    a->rem += a->delta;
    if (a->rem >= dst) {
        a->rem -= dst;
        a->pos++;
    }
}

/* where the axis is n steps on */
static int axis_at(const struct blit_axis *a, int n, u32 dst)
{
    u32 r;
    int pos = a->pos + n * a->step + (int)scale_div((u32)n, a->delta, dst, &r);
    return pos + (r >= dst - a->rem);
}

/* the axis that gives last - pos */
static struct blit_axis axis_mirror(const struct blit_axis *a, int last, u32 dst)
{
    return (struct blit_axis){ last - a->pos, a->delta ? -a->step - 1 : -a->step,
                               dst - 1 - a->rem, a->delta ? dst - a->delta : 0 };
}

/* The axis for the loops of scale_row: the remainder as a 32-bit fraction,
 * so that its carry moves the position. Both fractions are rounded up. The
 * error stays below 1/dst, the least that can be missing to a carry, for
 * the pixels of a row (8192) as long as dst is below AXIS_MOST. */
#define AXIS_MOST (1u << 19)
struct ramp { int pos, step; u32 frac, delta; };

static u32 fraction(u32 a, u32 b)           /* a < b: a / b, rounded up */
{
    u32 q, r;
    __asm__("divl %4" : "=a"(q), "=d"(r) : "0"(0), "1"(a), "rm"(b) : "cc");
    return q + (r != 0);
}

static struct ramp ramp_of(const struct blit_axis *a, u32 dst)
{
    return (struct ramp){ a->pos, a->step, fraction(a->rem, dst), fraction(a->delta, dst) };
}

/* n pixels of bypp bytes from the row p, at the places r goes through */
static __attribute__((noinline)) void scale_row(u8 *q, const u8 *p, int n, int bypp, struct ramp *r)
{
    u32 f = r->frac;
    const u32 df = r->delta;
    const u8 *const base = p;
    /* the usual doubling: from the first of a pair */
    if (bypp == 1 && !r->step && df == 0x80000000u && n >= 8) {
        p += r->pos;
        if (f >= 0x80000000u) {
            *q++ = *p++;
            n--;
            f += df;
        }
        for (; n >= 4; n -= 4, p += 2, q += 4) {
            u32 a = p[0], b = p[1];
            a |= a << 8;
            b |= b << 8;
            *(dword_ *)q = a | b << 16;
        }
        r->pos = p - base;
        r->frac = f;
        if (n)
            scale_row(q, base, n, 1, r);
        return;
    }
#define SCALE(T)                                                                        \
    {                                                                                   \
        const T *s = (const T *)p + r->pos;                                             \
        T *o = (T *)q;                                                                  \
        const int step = r->step;                                                       \
        _Pragma("GCC unroll 4")                                                         \
        for (int i = 0; i < n; i++) {                                                   \
            o[i] = *s;                                                                  \
            f += df;                                                                    \
            s += step + (f < df);                                                       \
        }                                                                               \
        r->pos = s - (const T *)p;                                                      \
    }
    switch (bypp) {
    case 1: SCALE(u8) break;
    case 2: SCALE(u16) break;
    case 4: SCALE(u32) break;
    default:
    {
        const u8 *s = p + r->pos * 3;
        const int step = r->step * 3;
        for (; n > 0; n--, q += 3) {
            *(u16 *)q = *(const u16 *)s;
            q[2] = s[2];
            f += df;
            s += step;
            if (f < df)
                s += 3;
        }
        r->pos = (s - p) / 3;
        break;
    }
    }
#undef SCALE
    r->frac = f;
}
