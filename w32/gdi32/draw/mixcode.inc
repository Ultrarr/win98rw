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
 * them, so that it ends where the row does. */

#define MIX_LOOP 16                     /* pixels: two periods of a brush */
static u8 mix_code[0x2000] __attribute__((aligned(4096)));     /* no data that changes on these pages, as row_code */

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

/* The loop for m at c; at: where its units start */
static u8 *mix_loop(u8 *c, struct mix *m, int bypp)
{
    const u8 *start = c;
    const int unit = mix_unit(bypp);
    m->code = c;
    for (int u = 0; u < MIX_LOOP / unit; u++) {
        int p = u * unit, q = p * bypp;
        m->at[u] = (u16)(c - start);
        if (bypp == 4) {
            c = put_index(c, p);
            c = put_mix(c, m, u, R_EAX, 1, q);
        } else if (bypp == 2) {
            c = put_index(c, p + 1);
            c = put_pixel(c, DO_MOV, R_EAX);
            c = put_index(c, p);
            c = put3(c, 0xC1, 0xE0, 16);        /* shl eax, 16 */
            c = put_pixel(c, DO_OR, R_EAX);
            c = put_mix(c, m, u, R_EAX, 0, q);
        } else {                                /* as wide_24 */
            c = put_index(c, p);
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
            c = put_mix(c, m, 3 * u + 2, R_EAX, 0, q + 8);
        }
    }
    c = put3(c, 0x83, 0xC6, MIX_LOOP);          /* add esi, ..; add edi, .. */
    c = put3(c, 0x83, 0xC7, MIX_LOOP * bypp);
    c = put2(c, 0xFF, 0x4C);                    /* dec dword [esp + 4] */
    c = put2(c, 0x24, 0x04);
    c = put2(c, 0x0F, 0x85);                    /* jne start */
    *(dword_ *)c = (u32)(start - (c + 4));
    c += 4;
    *c++ = 0xC3;
    return c;
}
/* put_mix's longest: 3 + 6 + 6 + 3 + 3 + 6 + 2 + 6 + 3 = 38 bytes; with what makes its source 50
 * a dword at most, so 16 of them and the loop's end: */
#define MIX_CODE_MOST 840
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
    return 1;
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

/* h rows of n pixels from x on, dp and sp bytes from one to the next, by the
 * code of m: q = its operation on map's pixels for the bytes at p and on q. x is counted
 * from where the brush's period starts, a dword of the surface. */
static __attribute__((noinline)) void mix_rows_map(u8 *q, int dp, const u8 *p, int sp, int x, int n, int h, int bypp, const u32 *map,
                                                   const struct mix *m)
{
    const int unit = mix_unit(bypp);
    /* Our choice: short rows of 24 bits, whose single pixels take longest, go
     * over the dwords' edges under a brush of one colour. */
    int head = bypp == 3 && m->plain && n < 48 ? 0 : imin(-x & (unit - 1), n), most = m->plain ? (n - head) & -unit : ((x + n) & -8) - x - head;
    if (most < 0)
        most = 0;
    const int into = -most & (MIX_LOOP - 1), times = (most + into) / MIX_LOOP, tail = n - head - most;
    const u8 *code = m->code + m->at[into / unit], *k = (const u8 *)m->one;
    for (; h > 0; h--, q += dp, p += sp) {
        u8 *to = q;
        const u8 *from = p;
        for (int i = 0; i < head; i++, to += bypp)
            mix_pixel(to, map[*from++], k + ((x + i) & 7) * bypp, bypp);
        if (times) {
            u32 a, b, d, s, t;
            __asm__ volatile("pushl %%ebp\n\t"
                             "pushl %%edx\n\t"
                             "call *%%eax\n\t"
                             "popl %%edx\n\t"
                             "popl %%ebp"
                             : "=a"(a), "=b"(b), "=d"(d), "=S"(s), "=D"(t)
                             : "0"(code), "1"(0), "2"(times), "3"(from - into), "4"(to - into * bypp), "c"(map)
                             : "cc", "memory");
            from += most;
            to += most * bypp;
        }
        for (int i = 0; i < tail; i++, to += bypp)
            mix_pixel(to, map[*from++], k + ((x + head + most + i) & 7) * bypp, bypp);
    }
}
