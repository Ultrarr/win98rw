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
 * is known by its number after one (brush_fill.mixes). */
static struct {
    u32 code, brush, solid;         /* brush 0: one colour, solid */
    int bypp;
    u8 made;                        /* bit k: line[k] */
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

static __attribute__((noinline)) void mix_make(struct mix *m, const struct rop *rop, const u32 *brush, int bypp)
{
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

/* The constants for the surface's row y under f (NULL: the operation has no
 * brush), of which so many bytes are drawn. NULL: the brush does not repeat like
 * that, or they are not worth it for these few. */
static const struct mix *mix_line(struct dc *d, const struct brush_fill *f, const struct rop *rop, int y, int bypp, int bytes)
{
    struct brush_fill *b = (struct brush_fill *)f;
    int plain = !f || (!f->pattern && !f->dither), k = plain ? 0 : y & 7;
    u32 solid = f && plain ? f->solid : 0;
    if (!plain && !b->mixes) {
        static u32 brushes;
        if (!++brushes)
            brushes++;
        b->mixes = brushes;
    }
    if (mixed.code != rop->code || mixed.bypp != bypp || mixed.brush != (plain ? 0 : f->mixes) || mixed.solid != solid) {
        mixed.code = rop->code;
        mixed.bypp = bypp;
        mixed.brush = plain ? 0 : f->mixes;
        mixed.solid = solid;
        mixed.made = 0;
    }
    if (mixed.made >> k & 1)
        return &mixed.line[k];
    if (bytes < 32)
        return NULL;
    u32 one[8];
    const u8 *line = (u8 *)one;
    if (plain)
        for (int i = 0; i < 8; i++)
            pack_put((u8 *)one, i, bypp, solid);
    else if (!(line = brush_line(d, f, y, bypp)))
        return NULL;
    mix_make(&mixed.line[k], rop, (const u32 *)line, bypp);
    mixed.made |= (u8)(1 << k);
    return &mixed.line[k];
}

static inline __attribute__((always_inline)) u32 mix_do(const int kind, u32 q, u32 s, u32 one, u32 q1, u32 s1, u32 sq)
{
    switch (kind) {
    case MIX_FLIP: return q ^ one;
    case MIX_DEST: return (q & q1) ^ one;
    case MIX_SOURCE: return (s & s1) ^ one;
    case MIX_FLIP_SOURCE: return q ^ ((s & s1) ^ one);
    case MIX_MASK: return ((q ^ s1) & s) ^ one;
    case MIX_MERGE: return ((q ^ s1) & s) ^ one ^ q;
    case MIX_MASK24: return ((q ^ s1) & s & 0xFFFFFF) ^ one;
    case MIX_MERGE24: return ((((q ^ s1) & s) ^ q) & 0xFFFFFF) ^ one;
    case MIX_BLEND: return ((q ^ s) & s1) ^ q ^ one;
    case MIX_BOTH: return (s & q & sq) ^ one;
    case MIX_NEITHER: return (~q & s & s1) ^ one;
    default: return (((s & sq) ^ q1) & q) ^ (s & s1) ^ one;
    }
}

/* some * unroll dwords, unroll a multiple of the brush's period or 1; o: the
 * first one's place in it */
static inline __attribute__((always_inline)) void mix_words(dword_ *q, const dword_ *s, int some, const struct mix *m, int o,
                                                            const int kind, const int unroll)
{
    const u32 *one = m->one + o;
    do {
#pragma GCC unroll 8
        for (int i = 0; i < unroll; i++)
            q[i] = mix_do(kind, q[i], kind >= MIX_SOURCE ? s[i] : 0, one[i], one[i + MIX_WORDS], one[i + 2 * MIX_WORDS],
                          one[i + 3 * MIX_WORDS]);
        q += unroll;
        if (kind >= MIX_SOURCE)
            s += unroll;
        if (unroll == 1)
            one++;
    } while (--some);
}
_Static_assert(__builtin_offsetof(struct mix, sq) - __builtin_offsetof(struct mix, one) == 12 * MIX_WORDS, "the four follow each other");

/* n pixels from x on: q = the operation of m on q and s (NULL: it has no
 * source). s and q do not overlap. */
static __attribute__((noinline)) void mix_row(u8 *q, const u8 *s, int x, int n, int bypp, const struct mix *m)
{
    int o = (x & 7) * bypp, bytes = n * bypp;
#define BYTE() do { \
        *q = (u8)mix_do(MIX_ALL, *q, s ? *s++ : 0, ((u8 *)m->one)[o], ((u8 *)m->q1)[o], ((u8 *)m->s1)[o], ((u8 *)m->sq)[o]); \
        q++, o++, bytes--; \
    } while (0)
    while (bytes && (o & 3))
        BYTE();
    if (o == 8 * bypp)
        o = 0;
    /* whole blocks, then the dwords that are left */
    for (int unroll = bypp == 3 ? 6 : 8, some; (some = (bytes >> 2) / unroll) || unroll > 1; unroll = 1) {
        if (!some)
            continue;
#define RUN(K) \
        case K: \
            if (unroll == 8) \
                mix_words((dword_ *)q, (const dword_ *)s, some, m, o >> 2, K, 8); \
            else if (unroll == 6) \
                mix_words((dword_ *)q, (const dword_ *)s, some, m, o >> 2, K, 6); \
            else \
                mix_words((dword_ *)q, (const dword_ *)s, some, m, o >> 2, K, 1); \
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
        some *= unroll * 4;
        q += some;
        if (s)
            s += some;
        bytes -= some;
        if (unroll == 1) {
            o += some;
            break;
        }
    }
    while (bytes)
        BYTE();
#undef BYTE
}
