/* SPDX-License-Identifier: GPL-2.0-or-later
 * LZ4 block format: the kernel's desktop image (dpmi.c, docs/DOSRUN.md),
 * the serial test agent's screenshots and files (apps/w98agent,
 * docs/W98LINK.md). Needs only <stdint.h>.
 * Written from the LZ4 project's description of the format
 * (lz4_Block_format.md; THIRD_PARTY.md); its output was checked against
 * the reference decoder. A block is a
 * series of sequences; each one is a token byte (high nibble: the number
 * of literals, low nibble: the match length minus 4, 15 meaning that
 * bytes of 255 and a last one below 255 add to it), the literals, a
 * little-endian 16-bit offset back into the output (1 to 65535) and the
 * rest of the match length. The last sequence has literals only. The
 * last 5 bytes of a block are always literals, and the last match starts
 * at least 12 bytes before the end.
 *
 * The compressor is the simple greedy kind: a hash of the next 4 bytes
 * finds the last place they were seen; a match there is taken as long as
 * it goes. Inputs are at most 64 KiB (a page, here). */
#include "lz4.h"

typedef uint8_t u8;
typedef uint32_t u32;
#define memcpy __builtin_memcpy
#define memset __builtin_memset

#define HBITS 12
#define MINMATCH 4
#define LASTLIT 5
#define MFLIMIT 12

static inline u32 load32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static inline u32 hash(u32 v) { return (v * 2654435761u) >> (32 - HBITS); }


/* a length beyond the nibble: bytes of 255 and the rest */
static u32 put_len(u8 *d, u32 o, u32 cap, u32 len)
{
    while (len >= 255) {
        if (o >= cap)
            return 0;
        d[o++] = 255;
        len -= 255;
    }
    if (o >= cap)
        return 0;
    d[o++] = (u8)len;
    return o;
}

/* One sequence: lit literals from src, then (if mlen) a match of mlen
 * bytes at off back. The new output length, 0 if it does not fit. */
static u32 put_seq(u8 *d, u32 o, u32 cap, const u8 *src, u32 lit, u32 off, u32 mlen)
{
    if (o >= cap)
        return 0;
    u32 t = o++;
    d[t] = (u8)((lit >= 15 ? 15 : lit) << 4);
    if (lit >= 15 && !(o = put_len(d, o, cap, lit - 15)))
        return 0;
    if (lit > cap - o)
        return 0;
    memcpy(d + o, src, lit);
    o += lit;
    if (!mlen)
        return o;
    if (cap - o < 2)
        return 0;
    d[o++] = (u8)off;
    d[o++] = (u8)(off >> 8);
    u32 m = mlen - MINMATCH;
    d[t] |= (u8)(m >= 15 ? 15 : m);
    if (m >= 15 && !(o = put_len(d, o, cap, m - 15)))
        return 0;
    return o;
}

/* work: LZ4_WORK bytes, zeroed before the first use: a generation, then
 * the hash table, whose entries hold the generation in their high half,
 * so that it needs no clearing between inputs */
u32 lz4_pack(const u8 *s, u32 n, u8 *d, u32 cap, u32 *work)
{
    u32 *tab = work + 1, gen;
    if (n > 0x10000)
        return 0;
    if ((gen = ++work[0]) == 0x10000) {
        memset(tab, 0, (1u << HBITS) * 4);
        work[0] = gen = 1;
    }
    u32 i = 0, anchor = 0, o = 0;
    if (n >= MFLIMIT + 1) {
        while (i + MFLIMIT <= n) {
            u32 v = load32(s + i), h = hash(v), e = tab[h];
            tab[h] = gen << 16 | i;
            u32 m = e & 0xFFFF;
            if ((e >> 16) != gen || load32(s + m) != v) {
                i++;
                continue;
            }
            while (i > anchor && m > 0 && s[i - 1] == s[m - 1]) {
                i--;
                m--;
            }
            u32 len = MINMATCH;
            while (i + len < n - LASTLIT && s[m + len] == s[i + len])
                len++;
            if (!(o = put_seq(d, o, cap, s + anchor, i - anchor, i - m, len)))
                return 0;
            i += len;
            anchor = i;
            if (i + MFLIMIT <= n)       /* the position just before: often the next match */
                tab[hash(load32(s + i - 2))] = gen << 16 | (i - 2);
        }
    }
    return put_seq(d, o, cap, s + anchor, n - anchor, 0, 0);
}

/* the rest of a length whose nibble was 15; 0: the input ends in it */
static inline int get_len(const u8 *s, u32 n, u32 *i, u32 *len)
{
    u8 b;
    do {
        if (*i >= n)
            return 0;
        b = s[(*i)++];
        *len += b;
    } while (b == 255);
    return 1;
}

int lz4_unpack(const u8 *s, u32 n, u8 *d, u32 out)
{
    u32 i = 0, o = 0;
    for (;;) {
        if (i >= n)
            return -1;
        u8 t = s[i++];
        u32 lit = t >> 4;
        if (lit == 15 && !get_len(s, n, &i, &lit))
            return -1;
        if (lit > n - i || lit > out - o)
            return -1;
        memcpy(d + o, s + i, lit);
        i += lit;
        o += lit;
        if (i == n)
            return o == out ? 0 : -1;
        if (n - i < 2)
            return -1;
        u32 off = s[i] | (u32)s[i + 1] << 8;
        i += 2;
        if (!off || off > o)
            return -1;
        u32 m = (t & 15) + MINMATCH;
        if ((t & 15) == 15 && !get_len(s, n, &i, &m))
            return -1;
        if (m > out - o)
            return -1;
        for (u32 k = 0; k < m; k++, o++)    /* the match may overlap its own output */
            d[o] = d[o - off];
    }
}
