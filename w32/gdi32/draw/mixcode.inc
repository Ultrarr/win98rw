/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c: machine code for a raster operation on a picture of 8
 * bits.
 *
 * Its pixels are looked up, combined with the brush and the surface, and stored
 * in one go, a dword at a time. Code that is made for the operation has the
 * brush in its instructions and leaves out what a constant (struct mix)
 * makes needless: 4 to 9 instructions a pixel at 32 bits, 4 to 6 at 16, 5 to 8 at 24.
 * Loops that look the pixels up first and then combine them take half as many again.
 *
 * i486 instructions. ESI = the source, EDI = the surface, ECX = the table
 * of colours (fourth bytes 0), EBX = 0 for the index, [ESP + 4] = how often the
 * loop runs. It does MIX_LOOP pixels, and can be entered at each unit of
 * them, so that it ends where the brush's period does. The units after that have code
 * of their own, the last one first, which is entered at the row's last one. */

#define MIX_LOOP 16                     /* pixels: two periods of a brush */
static u8 mix_code[0x3000] __attribute__((aligned(4096)));     /* no data that changes on these pages, as row_code */

enum { R_EAX, R_ECX, R_EDX, R_EBX, R_ESP, R_EBP };
enum { DO_OR = 0x0B, DO_AND = 0x23, DO_XOR = 0x33, DO_MOV = 0x8B };

/* pixels in the unit that starts and ends at a dword */
static inline int mix_unit(int bypp) { return bypp == 4 ? 1 : bypp == 2 ? 2 : 4; }

static u8 *put2(u8 *c, int a, int b) { c[0] = (u8)a; c[1] = (u8)b; return c + 2; }
static u8 *put3(u8 *c, int a, int b, int d) { c[0] = (u8)a; c[1] = (u8)b; c[2] = (u8)d; return c + 3; }
/* the index of the pixel at [ESI + at] */
static u8 *put_index(u8 *c, int at)
{
#ifdef __i686__
    *c++ = 0x0F;                        /* movzx: a part of a register would cost there */
    return put3(c, 0xB6, 0x5E, at);
#else
    return put3(c, 0x8A, 0x5E, at);
#endif
}
/* op reg, the pixel; op reg, [EDI + at]; op reg, with; and or xor reg, v */
static u8 *put_pixel(u8 *c, int op, int reg) { return put3(c, op, 0x04 | reg << 3, 0x99); }
static u8 *put_dest(u8 *c, int op, int reg, int at) { return put3(c, op, 0x47 | reg << 3, at); }
static u8 *put_regs(u8 *c, int op, int reg, int with) { return put2(c, op, 0xC0 | reg << 3 | with); }
static u8 *put_const(u8 *c, int op, int reg, u32 v)
{
    if (op == DO_XOR && !v)
        return c;
    if (op == DO_XOR && v == ~0u)
        return put2(c, 0xF7, 0xD0 | reg);       /* not */
    c = put2(c, 0x81, (op == DO_AND ? 0xE0 : 0xF0) | reg);
    *(dword_ *)c = v;
    return c + 4;
}

/* One dword at [EDI + at] under m's constants i. The source is in reg, or is
 * the pixel (32 bits). EBP is used, reg too. */
static u8 *put_mix(u8 *c, const struct mix *m, int i, int reg, int pixel, int at)
{
    const u32 top = pixel ? 0xFF000000 : 0;     /* the source has no such bits, the result neither */
    const u32 one = m->one[i], q1 = m->q1[i], s1 = m->s1[i], sq = m->sq[i];
    const int all_q = (q1 | top) == ~0u;
    int xor_dest = 0;
    if (all_q && (sq | top) == ~0u && (s1 | top) == ~0u) {      /* q ^ s ^ sq */
        if (pixel)
            c = put_pixel(c, DO_MOV, reg);
        c = put_dest(c, DO_OR, reg, at);
        if (top)
            c = put_const(c, DO_AND, reg, ~top);
    } else if (!top && !q1 && one == ~0u && s1 == ~0u && sq == ~0u) {  /* ~s | q */
        c = put_const(c, DO_XOR, reg, ~0u);
        c = put_dest(c, DO_OR, reg, at);
        return put_dest(c, 0x89, reg, at);
    } else {
        if (!sq) {
            if (pixel)
                c = put_pixel(c, DO_MOV, reg);
            if ((s1 | top) != ~0u)
                c = put_const(c, DO_AND, reg, s1);
        } else {
            int t = pixel ? reg : R_EBP;
            c = put_dest(c, DO_MOV, t, at);
            if ((sq | top) != ~0u)
                c = put_const(c, DO_AND, t, sq);
            c = put_const(c, DO_XOR, t, s1);
            c = pixel ? put_pixel(c, DO_AND, reg) : put_regs(c, DO_AND, reg, t);
        }
        if (all_q && !top) {
            xor_dest = 1;
        } else if (all_q) {
            c = put_dest(c, DO_XOR, reg, at);
            c = put_const(c, DO_AND, reg, ~top);
        } else if (q1) {
            c = put_dest(c, DO_MOV, R_EBP, at);
            c = put_const(c, DO_AND, R_EBP, q1);
            c = put_regs(c, DO_XOR, reg, R_EBP);
        }
    }
    c = put_const(c, DO_XOR, reg, one);
    return put_dest(c, xor_dest ? 0x31 : 0x89, reg, at);        /* xor or mov [EDI + at], reg */
}

/* shl reg, 8; shrd reg, from, bits */
static u8 *put_shl8(u8 *c, int reg) { return put3(c, 0xC1, 0xE0 | reg, 8); }
static u8 *put_shrd(u8 *c, int reg, int from, int bits)
{
    *c++ = 0x0F;
    return put3(c, 0xAC, 0xC0 | from << 3 | reg, bits);
}

/* The unit u of the loop for m */
static u8 *put_unit(u8 *c, const struct mix *m, int u, int bypp)
{
    int p = u * mix_unit(bypp), q = p * bypp;
    if (bypp == 4) {
        c = put_index(c, p);
        return put_mix(c, m, u, R_EAX, 1, q);
    }
    if (bypp == 2) {
        c = put_index(c, p + 1);
        c = put_pixel(c, DO_MOV, R_EAX);
        c = put_index(c, p);
        c = put3(c, 0xC1, 0xE0, 16);            /* shl eax, 16 */
        c = put_pixel(c, DO_OR, R_EAX);
        return put_mix(c, m, u, R_EAX, 0, q);
    }
    c = put_index(c, p);                        /* as wide_24 */
    c = put_pixel(c, DO_MOV, R_EAX);
    c = put_index(c, p + 1);
    c = put_shl8(c, R_EAX);
    c = put_pixel(c, DO_MOV, R_EDX);
    c = put_index(c, p + 2);
    c = put_shrd(c, R_EAX, R_EDX, 8);
    c = put_mix(c, m, 3 * u, R_EAX, 0, q);
    c = put_pixel(c, DO_MOV, R_EAX);
    c = put_index(c, p + 3);
    c = put_shl8(c, R_EDX);
    c = put_shrd(c, R_EDX, R_EAX, 16);
    c = put_mix(c, m, 3 * u + 1, R_EDX, 0, q + 4);
    c = put_pixel(c, DO_MOV, R_EDX);
    c = put_shl8(c, R_EAX);
    c = put_shrd(c, R_EAX, R_EDX, 24);
    return put_mix(c, m, 3 * u + 2, R_EAX, 0, q + 8);
}

/* The code for m at c; at: where the loop's units start and, last, where it
 * returns; last[k]: where the k units after it start */
static void mix_loop(u8 *c, struct mix *m, int bypp)
{
    const u8 *start = c;
    const int units = MIX_LOOP / mix_unit(bypp);
    m->code = c;
    for (int u = 0; u < units; u++) {
        m->at[u] = (u16)(c - start);
        c = put_unit(c, m, u, bypp);
    }
    c = put3(c, 0x83, 0xC6, MIX_LOOP);          /* add esi, ..; add edi, .. */
    c = put3(c, 0x83, 0xC7, MIX_LOOP * bypp);
    c = put2(c, 0xFF, 0x4C);                    /* dec dword [esp + 4] */
    c = put2(c, 0x24, 0x04);
    c = put2(c, 0x0F, 0x85);                    /* jne start */
    *(dword_ *)c = (u32)(start - (c + 4));
    c += 4;
    m->at[units] = (u16)(c - start);
    *c++ = 0xC3;
    for (int u = units / 2; u-- > 0; ) {
        m->last[u + 1] = (u16)(c - start);
        c = put_unit(c, m, u, bypp);
    }
    m->last[0] = (u16)(c - start);
    *c = 0xC3;
}
/* put_mix's longest: 3 + 6 + 6 + 3 + 3 + 6 + 2 + 6 + 3 = 38 bytes; with what makes its source 50
 * a dword at most, so 24 of them, the loop's end and a return: */
#define MIX_CODE_MOST 1240
_Static_assert(8 * MIX_CODE_MOST <= sizeof mix_code, "a brush has 8 rows");

/* Is there code for m, of which n more pixels are to be drawn? It is made
 * when that has paid. */
#define MIX_PAYS 512                    /* pixels, our choice: to make it takes about as long */
static int mix_ready(const struct mix *line, int bypp, int n)
{
    struct mix *m = (struct mix *)line;
    if (m->code)
        return 1;
    if ((m->asked += n) < MIX_PAYS)
        return 0;
    mix_loop(mix_code + (m - mixed.line) * MIX_CODE_MOST, m, bypp);
    mixed.coded |= (u8)(1 << (m - mixed.line));
    return 1;
}

/* the same for all of h rows from y on under a pattern: is there code for them already? */
static inline int mix_all_ready(int y, int h)
{
    if (h >= 8)
        return mixed.coded == 0xFF;
    const u32 rows = ((1u << h) - 1) << (y & 7);
    return !((rows | rows >> 8) & 0xFF & ~(u32)mixed.coded);
}

/* its rows start at a dword, so that x tells where one is */
static inline int mix_fits(const struct surf *s) { return !(((u32)s->bits | (u32)s->pitch) & 3); }

/* one pixel under the constants at k */
static inline __attribute__((always_inline)) void mix_pixel(u8 *q, u32 s, const u8 *k, int bypp)
{
#define PART(T, AT) \
    *(T *)(q + AT) = (T)mix_few(*(T *)(q + AT), s >> 8 * AT, *(const T *)(k + AT), *(const T *)(k + AT + 4 * MIX_WORDS), \
                                *(const T *)(k + AT + 8 * MIX_WORDS), *(const T *)(k + AT + 12 * MIX_WORDS))
    if (bypp == 4) {
        PART(dword_, 0);
        return;
    }
    PART(half_, 0);
    if (bypp == 3)
        PART(u8, 2);
#undef PART
}

/* The pixels from to to - 1 of the four of 24 bits at q, a dword of the surface:
 * whole dwords, of which the others' bytes keep what they have */
static inline __attribute__((always_inline)) void mix_part24(u8 *q, const u8 *p, const u8 *k, const u32 *map, const int from, const int to)
{
    u32 s[3] = { 0, 0, 0 }, mask[3] = { 0, 0, 0 };
#define HAS(I) (from <= I && I < to)
    if (HAS(0))
        s[0] = map[p[0]], mask[0] = 0xFFFFFF;
    if (HAS(1)) {
        u32 v = map[p[1]];
        s[0] |= v << 24, s[1] = v >> 8;
        mask[0] |= 0xFF000000, mask[1] = 0xFFFF;
    }
    if (HAS(2)) {
        u32 v = map[p[2]];
        s[1] |= v << 16, s[2] = v >> 16;
        mask[1] |= 0xFFFF0000, mask[2] = 0xFF;
    }
    if (HAS(3))
        s[2] |= map[p[3]] << 8, mask[2] |= 0xFFFFFF00;
#undef HAS
#pragma GCC unroll 3
    for (int i = 0; i < 3; i++) {
        const u32 *c = (const u32 *)k + i;
        u32 *w = (u32 *)q + i;
        if (mask[i] == ~0u)
            *w = mix_few(*w, s[i], c[0], c[MIX_WORDS], c[2 * MIX_WORDS], c[3 * MIX_WORDS]);
        else if (mask[i])
            *w ^= (mix_few(*w, s[i], c[0], c[MIX_WORDS], c[2 * MIX_WORDS], c[3 * MIX_WORDS]) ^ *w) & mask[i];
    }
}

static inline __attribute__((always_inline)) void mix_run_loop(const u8 *code, u8 *q, const u8 *p, int times, const u32 *map)
{
    u32 a, b, d, s, t;
    __asm__ volatile("pushl %%ebp\n\t"
                     "pushl %%edx\n\t"
                     "call *%%eax\n\t"
                     "popl %%edx\n\t"
                     "popl %%ebp"
                     : "=a"(a), "=b"(b), "=d"(d), "=S"(s), "=D"(t)
                     : "0"(code), "1"(0), "2"(times), "3"(p), "4"(q), "c"(map)
                     : "cc", "memory");
}

/* h rows of n pixels from (x, y) on, dp and sp bytes from one to the next, by the
 * code of the brush's rows, m the first one's: q = its operation on map's pixels for
 * the bytes at p and on q. x and y are counted from where the brush's period starts,
 * x = 0 at a dword of the surface. */
static __attribute__((noinline)) void mix_rows_map(u8 *q, int dp, const u8 *p, int sp, int x, int y, int n, int h, int bypp,
                                                   const u32 *map, const struct mix *m)
{
    const int unit = mix_unit(bypp);
    /* Our choice: short rows of 24 bits under a brush of one colour go over the
     * dwords' edges. */
    const int crossing = bypp == 3 && m->plain && n < 48;
    int head = crossing ? 0 : imin(-x & (unit - 1), n), most = m->plain ? (n - head) & -unit : ((x + n) & -8) - x - head;
    if (!m->plain && (x + n) >> 3 == x >> 3 && (x & 7)) {   /* no code starts and ends inside a period */
        for (; h > 0; h--, y++, q += dp, p += sp) {
            const u8 *k = (const u8 *)mixed.line[y & 7].one + (x & 7) * bypp;
            for (int i = 0; i < n; i++)
                mix_pixel(q + i * bypp, map[p[i]], k + i * bypp, bypp);
        }
        return;
    }
    const int into = -most & (MIX_LOOP - 1), times = (most + into) / MIX_LOOP, after = (n - head - most) & -unit;
    const int tail = n - head - most - after, entry = times ? into / unit : MIX_LOOP / unit, ending = after / unit;
    if (m->plain && !(head | tail)) {
        const u8 *code = m->code + m->at[entry];
        if (times)
            for (q -= into * bypp, p -= into; h > 0; h--, q += dp, p += sp)
                mix_run_loop(code, q, p, times, map);
        return;
    }
    for (; h > 0; h--, y++, q += dp, p += sp) {
        if (!m->plain)
            m = &mixed.line[y & 7];
        const u8 *k = (const u8 *)m->one, *from = p;
        u8 *to = q;
        if (head) {
            const int in = x & 7;
            if (bypp == 2) {
                mix_pixel(to, map[*from], k + in * 2, 2);
            } else {                    /* 24 bits, up to the unit's end or the row's */
                const int a = in & 3;
                u8 *at = to - a * 3;
                const u8 *pa = from - a, *ka = k + (in - a) * 3;
                if (a + head < 4)
                    for (int i = 0; i < head; i++)
                        mix_pixel(to + 3 * i, map[from[i]], k + (in + i) * 3, 3);
                else if (a == 1)
                    mix_part24(at, pa, ka, map, 1, 4);
                else if (a == 2)
                    mix_part24(at, pa, ka, map, 2, 4);
                else
                    mix_part24(at, pa, ka, map, 3, 4);
            }
            from += head;
            to += head * bypp;
        }
        if (!ending) {
            if (times)
                mix_run_loop(m->code + m->at[entry], to - into * bypp, from - into, times, map);
            from += most;
            to += most * bypp;
        } else {                        /* the loop, or its end if there is nothing for it, and then the units after it */
            u32 a, b, d, s, t;
            const struct { const u8 *last; int times; } go = { m->code + m->last[ending], times };
            __asm__ volatile("pushl %%ebp\n\t"
                             "pushl (%%edx)\n\t"
                             "pushl 4(%%edx)\n\t"
                             "call *%%eax\n\t"
                             "popl %%eax\n\t"
                             "call *(%%esp)\n\t"
                             "popl %%eax\n\t"
                             "popl %%ebp"
                             : "=a"(a), "=b"(b), "=d"(d), "=S"(s), "=D"(t)
                             : "0"(m->code + m->at[entry]), "1"(0), "2"(&go), "3"(from - into), "4"(to - into * bypp), "c"(map)
                             : "cc", "memory");
            from += most + after;
            to += (most + after) * bypp;
        }
        if (!tail)
            continue;
        const u8 *kt = k + ((x + n - tail) & 7) * bypp;
        if (bypp == 2) {
            mix_pixel(to, map[*from], kt, 2);
        } else if (crossing) {
            for (int i = 0; i < tail; i++)
                mix_pixel(to + 3 * i, map[from[i]], kt, 3);
        } else if (tail == 1) {
            mix_part24(to, from, kt, map, 0, 1);
        } else if (tail == 2) {
            mix_part24(to, from, kt, map, 0, 2);
        } else {
            mix_part24(to, from, kt, map, 0, 3);
        }
    }
}

/* the 0, 2, 3, 6 or 9 bytes of pixels at an edge */
static inline __attribute__((always_inline)) void mix_keep(u8 *to, const u8 *from, int bytes)
{
    if (!bytes)
        return;
    if (bytes >= 6) {
        *(dword_ *)to = *(const dword_ *)from;
        to += 4, from += 4;
        if (bytes == 6) {
            *(half_ *)to = *(const half_ *)from;
            return;
        }
        *(dword_ *)to = *(const dword_ *)from;
        to[4] = from[4];
        return;
    }
    *(half_ *)to = *(const half_ *)from;
    if (bytes == 3)
        to[2] = from[2];
}

/* mix_rows_map for a small picture under a pattern, whose rows all have
 * their code: a row goes on over the pixels before and after it up to the
 * dwords' edges, which then get back what they had. That takes less than to
 * draw the edges by themselves. Not where it would be seen (the screen). The
 * source is read so far too: its first or last row in memory may have nothing
 * there and goes to mix_rows_map. 0: nothing is drawn. */
static __attribute__((noinline)) int mix_rows_over(const struct surf *ds, u8 *q, const struct surf *src, const u8 *p, int x, int y,
                                                   int n, int h, int bypp, const u32 *map)
{
    const int unit = mix_unit(bypp), before = x & (unit - 1), behind = -(x + n) & (unit - 1);
    const int from = x - before, to = x + n + behind, most = (to & -8) - from;
    if (((before | behind) && (ds->is_screen || to > ds->w)) || (from >> 3 == to >> 3 && (from & 7)))
        return 0;
    const int sp = src->pitch, dp = ds->pitch;
    const u8 *low = sp < 0 ? src->bits + (src->h - 1) * sp : src->bits, *high = low + src->h * (sp < 0 ? -sp : sp);
#define INSIDE(P) ((P) - before >= low && (P) + n + behind <= high)
    if (!INSIDE(p)) {
        mix_rows_map(q, 0, p, 0, x, y, n, 1, bypp, map, &mixed.line[y & 7]);
        p += sp, q += dp, y++, h--;
    }
    if (h > 0 && !INSIDE(p + (h - 1) * sp)) {
        h--;
        mix_rows_map(q + h * dp, 0, p + h * sp, 0, x, y + h, n, 1, bypp, map, &mixed.line[(y + h) & 7]);
    }
#undef INSIDE
    const int into = -most & (MIX_LOOP - 1), times = (most + into) / MIX_LOOP;
    const int entry = into / unit, ending = (to & 7) / unit;
    const int left = before * bypp, right = behind * bypp, end = (to - from) * bypp - right;
    const struct mix *m = &mixed.line[y & 7];
    const int skip = times ? into * bypp : 0;   /* what the loop's entry leaves out */
    q -= left;
    p -= before + (times ? into : 0);
    for (; h > 0; h--, q += dp, p += sp) {
        u8 was[2][12] __attribute__((aligned(4)));
        const u8 *s = p;
        u8 *t = q - skip;
        u32 a, b, d;
        mix_keep(was[0], q, left);
        mix_keep(was[1], q + end, right);
#define GO(CODE, TIMES) \
        __asm__ volatile("pushl %%ebp\n\t" \
                         "pushl %%edx\n\t" \
                         "call *%%eax\n\t" \
                         "popl %%edx\n\t" \
                         "popl %%ebp" \
                         : "=a"(a), "=b"(b), "=d"(d), "=S"(s), "=D"(t) \
                         : "0"(CODE), "1"(0), "2"(TIMES), "3"(s), "4"(t), "c"(map) \
                         : "cc", "memory")
        if (times)
            GO(m->code + m->at[entry], times);
        if (ending)
            GO(m->code + m->last[ending], 0);
#undef GO
        mix_keep(q, was[0], left);
        mix_keep(q + end, was[1], right);
        if (++m == mixed.line + 8)
            m = mixed.line;
    }
    return 1;
}
