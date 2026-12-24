/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c. */

/* ------------------------------------------- true colour rows, converted */

/* near16_of, which looks at the upper five bits of each channel, by those:
 * its answers + 8, so 0 to 15. CELL_ASK: not asked yet. The static colours
 * never change while near16.usable, so the cells are never out of date. */
enum { CELL_ASK = 0x40 };
static u8 near_cell[32 * 32 * 32];
static u32 cell_red[256], cell_green[256], cell_blue[256];

static void cells_init(void)
{
    if (cell_red[255])
        return;
    for (u32 i = 0; i < 256; i++) {
        cell_blue[i] = i >> 3;
        cell_green[i] = i >> 3 << 5;
        cell_red[i] = i >> 3 << 10;
    }
}

static void near_cells_init(void)
{
    cells_init();
    if (!near_cell[0])
        memset(near_cell, CELL_ASK, sizeof near_cell);
}

static u8 near_ask(const u8 *p)
{
    u8 *cell = &near_cell[cell_blue[p[0]] | cell_green[p[1]] | cell_red[p[2]]];
    if (*cell == CELL_ASK)
        *cell = (u8)(near16_of((u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16) + 8);
    return (u8)(*cell - 8);
}

/* four pixels, some of them not asked for yet */
static __attribute__((noinline)) u32 near_four(const u8 *p, int step)
{
    u32 v = 0;
    for (int i = 0; i < 4; i++, p += step)
        v = v >> 8 | (u32)near_ask(p) << 24;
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
            v = near_four(p, step);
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

/* n pixels at p, of src's more than 8 bits, as those of 8 bits that map has
 * for their cells to q; ask(what, cell) for a cell where it has 0 */
static __attribute__((noinline)) void cell_row(u8 *q, const u8 *map, u32 (*ask)(void *, u32), void *what,
                                               const struct surf *src, const u8 *p, int n)
{
#define ROW(STEP, CELL)                                                                 \
    _Pragma("GCC unroll 4")                                                             \
    for (int i = 0; i < n; i++, p += STEP) {                                            \
        u32 cell = CELL, v = map[cell];                                                 \
        if (__builtin_expect(!v, 0))                                                    \
            v = ask(what, cell);                                                         \
        q[i] = (u8)v;                                                                   \
    }
    if (src->bpp == 16 && src->gmask == 0x7E0)
        ROW(2, ((u32)*(const u16 *)p >> 1 & 0x7FE0) | (p[0] & 31))
    else if (src->bpp == 16)
        ROW(2, *(const u16 *)p & 0x7FFF)
    else if (src->bpp == 24)
        ROW(3, cell_blue[p[0]] | cell_green[p[1]] | cell_red[p[2]])
    else
        ROW(4, cell_blue[p[0]] | cell_green[p[1]] | cell_red[p[2]])
#undef ROW
}

static int cell_source(const struct surf *s)
{
    return s->bpp >= 24 || (s->bpp == 16 && (s->gmask == 0x7E0 || s->gmask == 0x3E0));
}

/* n pixels at p, src's and of more than 8 bits, to q, a bitmap like the
 * 8-bit screen, in the colours of d's logical palette. 0: not these. */
static u32 pal_ask(void *d, u32 cell)
{
    return pal_screen_index(d, RGB(cell >> 7 & 0xF8, cell >> 2 & 0xF8, cell << 3 & 0xF8));
}
int pal_row(const struct dc *d, u8 *q, const struct surf *src, const u8 *p, int n)
{
    const u8 *map = cell_source(src) ? pal_cells(d) : NULL;
    if (!map)
        return 0;
    cells_init();
    cell_row(q, map, pal_ask, (void *)d, src, p, n);
    return 1;
}

/* 16-bit pixels as r << 16 | g << 8 | b, a channel at a time: as px_rgb
 * gives them, or (blt) as BitBlt does (blt_rgb16) */
static const u32 *wide16_table(struct surf *s, int blt)
{
    static struct { u32 gmask, t[32 + 64 + 32]; } tables[2];
    u32 *t = tables[blt].t;
    if (tables[blt].gmask != s->gmask) {
        tables[blt].gmask = s->gmask;
        int green = s->gmask == 0x7E0 ? 64 : 32, red = green * 32;
        for (int i = 0; i < 32 + 64 + 32; i++) {
            u32 v = i < 32 ? (u32)(i * red) : i < 96 ? (u32)((i - 32) % green) << 5 : (u32)(i - 96);
            COLORREF c = blt ? 0 : px_rgb(s, v);
            t[i] = blt ? blt_rgb16(s, v) : (u32)(GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c));
        }
    }
    return t;
}

/* 16-bit pixels as BitBlt widens them (blt_rgb16), for pix16.h. spare: bit 15
 * of RGB555 goes to bit 24 */
static const u32 *blt_table(struct surf *s)
{
    static struct { int made; u32 t[512]; } tables[2];
    int six = s->gmask == 0x7E0;
    u32 *t = tables[six].t;
    if (!tables[six].made) {
        for (u32 i = 0; i < 256; i++) {
            t[i] = blt_rgb16(s, i);
            t[256 + i] = blt_rgb16(s, i << 8) | (six ? 0 : i >> 7 << 24);
        }
        tables[six].made = 1;
    }
    return t;
}

/* n pixels at p, between 16 bits and 24 or 32, as BitBlt converts them. 0: not
 * these two */
static __attribute__((noinline)) int blt_row(struct surf *dst, u8 *q, struct surf *src, const u8 *p, int n, int spare)
{
    if (src->bpp == 16 && dst->bpp >= 24 && cell_source(src)) {
        u32 keep = src->gmask == 0x7E0 || (spare && dst->bpp == 32) ? ~0u : 0x7FFF7FFF;
        if (dst->bpp == 32)
            row_16_32((u32 *)q, p, n, blt_table(src), keep);
        else
            row_16_24(q, p, n, blt_table(src), keep, on_chip(src));
        return 1;
    }
    if (dst->bpp == 16 && src->bpp >= 24 && cell_source(dst)) {
        if (src->bpp == 32)
            row_32_16(q, p, n, dst->gmask == 0x7E0, spare);
        else
            row_24_16(q, p, n, dst->gmask == 0x7E0, on_chip(src));
        return 1;
    }
    return 0;
}

/* n pixels at p, src's and of more than 8 bits, as dst's to q: what
 * conv_pixels makes of them by BitBlt's rule. 0: not for these two. */
static int direct_row(struct surf *dst, u8 *q, const struct surf *src, const u8 *p, int n)
{
    if (dst->bpp == 8 && own_table(dst) && cell_source(src)) {
        struct own_cells *o = own_of(dst);
        if (!o)
            return 0;
        cells_init();
        cell_row(q, o->map, own_ask, o, src, p, n);
        return 1;
    }
    if (dst->bpp >= 24 && src->bpp >= 24 && dst->bpp != src->bpp) {     /* the same colours */
        if (dst->bpp == 32)
            row_24_32((u32 *)q, p, n);
        else
            row_32_24(q, (const u32_ *)p, n);
        return 1;
    }
    if (dst->bpp > 8)
        return blt_row(dst, q, (struct surf *)src, p, n, 0);
    if (src->bpp < 24 || !static_screen(dst))
        return 0;
    if (near16.gen != screen_pal_gen + 1)
        near16_init();
    if (!near16.usable)
        return 0;
    near_cells_init();
    near_row(q, p, src->bpp / 8, n);
    return 1;
}

/* The same as SetDIBits and, with get, GetDIBits convert them: that one
 * widens 16 bits in proportion */
int dib_row(struct surf *dst, u8 *q, struct surf *src, const u8 *p, int n, int get)
{
    if (!get || src->bpp != 16 || dst->bpp < 24)
        return direct_row(dst, q, src, p, n);
    if (!cell_source(src))
        return 0;
    row_16_rgb(q, dst->bpp, p, n, wide16_table(src, 0), src->gmask == 0x7E0);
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

/* one pixel on: f += df, and its carry into the position */
static inline __attribute__((always_inline)) void ramp_step(u32 *f, int *pos, u32 df, int step)
{
    __asm__("addl %2, %0\n\tadcl %3, %1" : "+r"(*f), "+r"(*pos) : "g"(df), "g"(step) : "cc");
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
        const T *s = (const T *)p;                                                      \
        T *o = (T *)q;                                                                  \
        const int step = r->step;                                                       \
        int pos = r->pos;                                                               \
        _Pragma("GCC unroll 4")                                                         \
        for (int i = 0; i < n; i++) {                                                   \
            o[i] = s[pos];                                                              \
            ramp_step(&f, &pos, df, step);                                              \
        }                                                                               \
        r->pos = pos;                                                                   \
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
