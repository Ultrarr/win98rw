/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c: raster operations a row at a time. */

/* Under a brush that repeats after 8 pixels and rows, every raster operation
 * is q = (s & (q & sq ^ s1)) ^ (q & q1 ^ one), with four constants for each
 * dword of the brush's row. They are worked out once for each of its 8 rows, so
 * the loop does not look at the brush, and has less to do where a constant
 * is all ones or 0 in the whole row. A row of the brush starts at an x that is a multiple of 8. */
#define MIX_WORDS 16                /* two periods at least: a loop starts in the first */
struct mix {
    int kind;                       /* enum mix_kind */
    u32 one[MIX_WORDS], q1[MIX_WORDS], s1[MIX_WORDS], sq[MIX_WORDS];
    int plain;                      /* a brush of one colour: a row may start at any pixel of it */
    /* for sources of 8 bits (mixcode.inc) */
    const u8 *code;                 /* NULL: none yet */
    int asked;                      /* so many pixels were drawn without it */
    u16 at[MIX_WORDS + 1], last[MIX_WORDS / 2 + 1];
};
enum mix_kind {
    MIX_FLIP,                       /* q ^ one */
    MIX_DEST,                       /* q & q1 ^ one */
    MIX_SOURCE,                     /* s & s1 ^ one */
    MIX_FLIP_SOURCE,                /* q ^ s & s1 ^ one */
    MIX_MASK,                       /* s & (q ^ s1) ^ one */
    MIX_MERGE,                      /* q ^ s & (q ^ s1) ^ one */
    MIX_MASK24, MIX_MERGE24,        /* the same without the fourth byte of a 32-bit pixel */
    MIX_BLEND,                      /* q ^ (q ^ s) & s1 ^ one */
    MIX_BOTH,                       /* s & q & sq ^ one */
    MIX_NEITHER,                    /* s & ~q & s1 ^ one */
    MIX_ALL,
};
/* The last operation's. No turn is given while a row is drawn, and a brush
 * is known by its number after one (brush_fill.look). */
static struct {
    u32 code, brush, solid;         /* brush 0: one colour, solid */
    int bypp;
    u8 made, coded;                 /* bit k: line[k], and there is code for it */
    struct mix line[8];
} mixed;

static int all_are(const u32 *p, u32 v)
{
    for (int i = 0; i < MIX_WORDS; i++)
        if (p[i] != v)
            return 0;
    return 1;
}

/* p = q ^ v everywhere */
static int all_alike(const u32 *p, const u32 *q, u32 v)
{
    for (int i = 0; i < MIX_WORDS; i++)
        if (p[i] != (q[i] ^ v))
            return 0;
    return 1;
}

static __attribute__((noinline)) void mix_make(struct mix *m, const struct rop *rop, const u32 *brush, int bypp, int plain)
{
    m->plain = plain;
    m->code = NULL;
    m->asked = 0;
    const u32 *k = rop->k, mask = bypp == 4 ? 0xFFFFFF : ~0u;
    int words = 2 * bypp;           /* a period */
    for (int i = 0; i < MIX_WORDS; i++) {
        if (i >= words) {
            m->one[i] = m->one[i - words];
            m->q1[i] = m->q1[i - words];
            m->s1[i] = m->s1[i - words];
            m->sq[i] = m->sq[i - words];
            continue;
        }
        u32 p = brush[i];
        m->one[i] = (k[0] ^ (p & k[4])) & mask;
        m->q1[i] = (k[1] ^ (p & k[5])) & mask;
        m->s1[i] = (k[2] ^ (p & k[6])) & mask;
        m->sq[i] = (k[3] ^ (p & k[7])) & mask;
    }
    int keeps = all_are(m->q1, ~0u), drops = all_are(m->q1, 0);
    if (!uses_src(rop->code))
        m->kind = keeps ? MIX_FLIP : MIX_DEST;
    else if ((keeps || drops) && all_are(m->sq, 0))
        m->kind = keeps ? MIX_FLIP_SOURCE : MIX_SOURCE;
    else if ((keeps || drops) && all_are(m->sq, ~0u))
        m->kind = keeps ? MIX_MERGE : MIX_MASK;
    else if (bypp == 4 && all_are(m->sq, mask) && (drops || all_are(m->q1, mask)))
        m->kind = drops ? MIX_MASK24 : MIX_MERGE24;
    else if (all_are(m->sq, 0) && all_alike(m->q1, m->s1, ~0u))
        m->kind = MIX_BLEND;
    else if (drops && all_are(m->s1, 0))
        m->kind = MIX_BOTH;
    else if (drops && all_alike(m->sq, m->s1, 0))
        m->kind = MIX_NEITHER;
    else
        m->kind = MIX_ALL;
}

#define MIX_LEAST 32                    /* bytes of a row whose constants are worth making, our choice */
/* The constants for the surface's row y under f (NULL: the operation has no
 * brush), of which so many bytes are drawn. NULL: the brush does not repeat like
 * that, or they are not worth it for these few. */
static const struct mix *mix_line(struct dc *d, const struct brush_fill *f, const struct rop *rop, int y, int bypp, int bytes)
{
    struct brush_fill *b = (struct brush_fill *)f;
    int plain = !f || (!f->pattern && !f->dither), k = plain ? 0 : y & 7;
    u32 solid = f && plain ? f->solid : 0;
    static u32 passing = 1u << 31;      /* a brush without a number gets one for this call */
    if (!plain && !b->look)
        b->look = passing = (passing + 1) | 1u << 31;
    if (mixed.code != rop->code || mixed.bypp != bypp || mixed.brush != (plain ? 0 : f->look) || mixed.solid != solid) {
        mixed.code = rop->code;
        mixed.bypp = bypp;
        mixed.brush = plain ? 0 : f->look;
        mixed.solid = solid;
        mixed.made = mixed.coded = 0;
    }
    if (mixed.made >> k & 1)
        return &mixed.line[k];
    if (bytes < MIX_LEAST)
        return NULL;
    u32 one[8];
    const u8 *line = (u8 *)one;
    if (plain)
        for (int i = 0; i < 8; i++)
            pack_put((u8 *)one, i, bypp, solid);
    else if (!(line = brush_line(d, f, y, bypp)))
        return NULL;
    mix_make(&mixed.line[k], rop, (const u32 *)line, bypp, plain);
    mixed.made |= (u8)(1 << k);
    return &mixed.line[k];
}

/* One dword of each kind, from S on to the Q; C(n): the n-th constant. The
 * compiler had 8 to 10 instructions for what takes 4 to 6. */
#define MIX_ONE C(0)
#define MIX_Q1 C(1)
#define MIX_S1 C(2)
#define MIX_SQ C(3)
#define C(N) "%c[at]+" #N "*%c[apart](%[one])"
#define Q "%c[at](%[q])"
#define S "%c[at](%[s])"
#define DO(OP, FROM, TO) OP " " FROM ", " TO "\n\t"
#define V "%[v]"
#define W "%[w]"
static inline __attribute__((always_inline)) void mix_word(dword_ *q, const dword_ *s, const u32 *one, const int kind, const int i)
{
    u32 v, w;
#define RUN(CODE) __asm__ volatile(CODE \
        : [v] "=&r"(v), [w] "=&r"(w) \
        : [q] "r"(q), [s] "r"(s), [one] "r"(one), [at] "i"(4 * i), [apart] "i"(4 * MIX_WORDS) : "cc", "memory")
#define RUN1(CODE) __asm__ volatile(CODE \
        : [v] "=&r"(v) \
        : [q] "r"(q), [s] "r"(s), [one] "r"(one), [at] "i"(4 * i), [apart] "i"(4 * MIX_WORDS) : "cc", "memory")
#define RUN0(CODE) __asm__ volatile(CODE \
        : [v] "=&r"(v) \
        : [q] "r"(q), [one] "r"(one), [at] "i"(4 * i), [apart] "i"(4 * MIX_WORDS) : "cc", "memory")
    switch (kind) {
    case MIX_FLIP: RUN0(DO("movl", MIX_ONE, V) DO("xorl", V, Q)); break;
    case MIX_DEST: RUN0(DO("movl", Q, V) DO("andl", MIX_Q1, V) DO("xorl", MIX_ONE, V) DO("movl", V, Q)); break;
    case MIX_SOURCE: RUN1(DO("movl", S, V) DO("andl", MIX_S1, V) DO("xorl", MIX_ONE, V) DO("movl", V, Q)); break;
    case MIX_FLIP_SOURCE: RUN1(DO("movl", S, V) DO("andl", MIX_S1, V) DO("xorl", MIX_ONE, V) DO("xorl", V, Q)); break;
    case MIX_MASK: RUN1(DO("movl", Q, V) DO("xorl", MIX_S1, V) DO("andl", S, V) DO("xorl", MIX_ONE, V) DO("movl", V, Q)); break;
    case MIX_MERGE: RUN1(DO("movl", Q, V) DO("xorl", MIX_S1, V) DO("andl", S, V) DO("xorl", MIX_ONE, V) DO("xorl", V, Q)); break;
    case MIX_MASK24:
        RUN1(DO("movl", Q, V) DO("xorl", MIX_S1, V) DO("andl", S, V) DO("andl", "$0xFFFFFF", V) DO("xorl", MIX_ONE, V) DO("movl", V, Q));
        break;
    case MIX_MERGE24:
        RUN1(DO("movl", Q, V) DO("xorl", MIX_S1, V) DO("andl", S, V) DO("xorl", Q, V) DO("andl", "$0xFFFFFF", V) DO("xorl", MIX_ONE, V)
             DO("movl", V, Q));
        break;
    case MIX_BLEND: RUN1(DO("movl", Q, V) DO("xorl", S, V) DO("andl", MIX_S1, V) DO("xorl", MIX_ONE, V) DO("xorl", V, Q)); break;
    case MIX_BOTH: RUN1(DO("movl", S, V) DO("andl", MIX_SQ, V) DO("andl", Q, V) DO("xorl", MIX_ONE, V) DO("movl", V, Q)); break;
    case MIX_NEITHER:
        RUN1(DO("movl", Q, V) "notl " V "\n\t" DO("andl", MIX_S1, V) DO("andl", S, V) DO("xorl", MIX_ONE, V) DO("movl", V, Q));
        break;
    default:
        RUN(DO("movl", S, V) DO("movl", S, W) DO("andl", MIX_SQ, V) DO("andl", MIX_S1, W) DO("xorl", MIX_Q1, V) DO("xorl", MIX_ONE, W)
            DO("andl", Q, V) DO("xorl", W, V) DO("movl", V, Q));
    }
#undef RUN
#undef RUN1
#undef RUN0
}
#undef MIX_ONE
#undef MIX_Q1
#undef MIX_S1
#undef MIX_SQ
#undef C
#undef Q
#undef S
#undef DO
#undef V
#undef W
_Static_assert(__builtin_offsetof(struct mix, sq) - __builtin_offsetof(struct mix, one) == 12 * MIX_WORDS, "the four follow each other");

static inline __attribute__((always_inline)) void mix_words(dword_ *q, const dword_ *s, const u32 *one, const int kind, const int n)
{
#pragma GCC unroll 8
    for (int i = 0; i < n; i++)
        mix_word(q, s, one, kind, i);
}

/* so many dwords, o: the first one's place in the brush's period of so
 * many; it is 6 or a power of 2 up to 8 */
static inline __attribute__((always_inline)) void mix_run(dword_ *q, const dword_ *s, int n, const struct mix *m, int o, const int kind,
                                                          const int period)
{
    const u32 *one = m->one + o;
    for (; n >= period; n -= period, q += period, s += period)
        mix_words(q, s, one, kind, period);
    if (n & 4) {
        mix_words(q, s, one, kind, 4);
        q += 4, s += 4, one += 4;
    }
    if (n & 2) {
        mix_words(q, s, one, kind, 2);
        q += 2, s += 2, one += 2;
    }
    if (n & 1)
        mix_words(q, s, one, kind, 1);
}

/* the bits of one operation on fewer than a dword: any kind's */
static inline __attribute__((always_inline)) u32 mix_few(u32 q, u32 s, u32 one, u32 q1, u32 s1, u32 sq)
{
    return (((s & sq) ^ q1) & q) ^ (s & s1) ^ one;
}

/* n pixels from x on: q = the operation of m on q and s (NULL: it has no
 * source). s and q do not overlap. */
static __attribute__((noinline)) void mix_row(u8 *q, const u8 *s, int x, int n, int bypp, const struct mix *m)
{
    int o = (x & 7) * bypp, bytes = n * bypp;
#define FEW(T) do { \
        const u8 *k = (const u8 *)m->one + o; \
        *(T *)q = (T)mix_few(*(T *)q, s ? *(const T *)s : 0, *(const T *)k, *(const T *)(k + 4 * MIX_WORDS), \
                             *(const T *)(k + 8 * MIX_WORDS), *(const T *)(k + 12 * MIX_WORDS)); \
        q += sizeof(T), o += (int)sizeof(T), bytes -= (int)sizeof(T); \
        if (s) \
            s += sizeof(T); \
    } while (0)
    if (bytes && (o & 1))
        FEW(u8);
    if (bytes >= 2 && (o & 2))
        FEW(half_);
    int words = (o & 3) ? 0 : bytes >> 2;       /* not: there was one byte */
    if (words) {
        if (o == 8 * bypp)
            o = 0;
#define RUN(K) \
        case K: \
            if (bypp == 3) \
                mix_run((dword_ *)q, (const dword_ *)s, words, m, o >> 2, K, 6); \
            else \
                mix_run((dword_ *)q, (const dword_ *)s, words, m, o >> 2, K, 8); \
            break
        switch (m->kind) {
        RUN(MIX_FLIP);
        RUN(MIX_DEST);
        RUN(MIX_SOURCE);
        RUN(MIX_FLIP_SOURCE);
        RUN(MIX_MASK);
        RUN(MIX_MERGE);
        RUN(MIX_MASK24);
        RUN(MIX_MERGE24);
        RUN(MIX_BLEND);
        RUN(MIX_BOTH);
        RUN(MIX_NEITHER);
        RUN(MIX_ALL);
        }
#undef RUN
        q += 4 * words;
        if (s)
            s += 4 * words;
        bytes &= 3;
        /* the last ones in the brush's period */
        o += 4 * words;
        if (bytes) {
            const int period = 8 * bypp;
            o = bypp == 3 ? o % period : o & (period - 1);
        }
    }
    if (bytes >= 2)
        FEW(half_);
    if (bytes)
        FEW(u8);
#undef FEW
}
