/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Pixels of three bytes: single ones, runs, the ink of text, and rows that
 * become 32 bits or come from there. The frame buffer is read a dword at a
 * time and written a dword or a word at a time, as each access to it costs
 * about the same. A header, so that tests/host/pix24test.c and walktest.c can
 * compare all this with single bytes. */
#ifndef GDI32_PIX24_H
#define GDI32_PIX24_H

typedef u16 __attribute__((may_alias, aligned(1))) u16_;
typedef u32 __attribute__((may_alias, aligned(1))) u32_;

/* A word and a byte, as nothing beside the pixel may be read or written */
static inline __attribute__((always_inline)) void put24(u8 *p, u32 v)
{
    *(u16_ *)p = (u16)v;
    p[2] = (u8)(v >> 16);
}

/* Four pixels of one colour, three dwords */
struct four24 { u32 a, b, c; };
static inline struct four24 four24(u32 v)
{
    v &= 0xFFFFFF;
    return (struct four24){ v | v << 24, v >> 8 | v << 16, v >> 16 | v << 8 };
}

/* n pixels: one by one up to a dword boundary, then four at a time */
static inline __attribute__((always_inline)) u8 *run_fill24(u8 *p, u32 v, int n)
{
    for (; n && (u32)p & 3; n--, p += 3)
        put24(p, v);
    if (n >= 4) {
        const struct four24 f = four24(v);
        do {
            ((u32_ *)p)[0] = f.a;
            ((u32_ *)p)[1] = f.b;
            ((u32_ *)p)[2] = f.c;
            p += 12;
        } while ((n -= 4) >= 4);
    }
    for (; n; n--, p += 3)
        put24(p, v);
    return p;
}

/* A rectangle of w x h pixels, at p, rows a multiple of 4 bytes apart: every
 * row has the same bytes before its first dword boundary, and then the three
 * dwords in turn from the one that fits there */
static __attribute__((noinline, unused)) void fill24(u8 *p, int pitch, int w, int h, u32 v)
{
    const struct four24 f = four24(v);
    const u32 turn[5] = { f.a, f.b, f.c, f.a, f.b };
    int n = w * 3, head = (int)(-(u32)p & 3);
    if (w <= 0 || h <= 0)
        return;
    if (w < 3) {
        for (; h > 0; h--, p += pitch) {
            put24(p, v);
            if (w == 2)
                put24(p + 3, v);
        }
        return;
    }
    const u32 a = turn[head % 3], b = turn[head % 3 + 1], c = turn[head % 3 + 2];
    n -= head;
    const int dwords = n >> 2, tail = n & 3;
    const u32 end = turn[(head + dwords) % 3];
    for (; h > 0; h--, p += pitch) {
        u32_ *q = (u32_ *)(p + head);
        int k = dwords;
        if (head & 1)
            *p = (u8)f.a;
        if (head == 2)
            *(u16_ *)p = (u16)f.a;
        else if (head == 3)
            *(u16_ *)(p + 1) = (u16)f.b;
        for (; k >= 12; k -= 12, q += 12) {
            q[0] = a, q[1] = b, q[2] = c;
            q[3] = a, q[4] = b, q[5] = c;
            q[6] = a, q[7] = b, q[8] = c;
            q[9] = a, q[10] = b, q[11] = c;
        }
        for (; k >= 3; k -= 3, q += 3)
            q[0] = a, q[1] = b, q[2] = c;
        if (k)
            *q++ = a;
        if (k == 2)
            *q++ = b;
        if (tail & 2)
            *(u16_ *)q = (u16)end;
        if (tail & 1)
            ((u8 *)q)[tail - 1] = (u8)(tail == 1 ? end : end >> 16);
    }
}

/* The pixels of the bits of four (8: the leftmost) at q; odd: q is, where the
 * word of a single pixel goes behind its byte. Neighbours are stored together. */
static inline __attribute__((always_inline)) void nib24(u8 *q, u32 bits, const struct four24 *f, const int odd)
{
#define ONE(I) do {                                                                             \
        if ((odd ^ (I)) & 1) q[3 * (I)] = (u8)f->a, *(u16_ *)(q + 3 * (I) + 1) = (u16)f->b;     \
        else *(u16_ *)(q + 3 * (I)) = (u16)f->a, q[3 * (I) + 2] = (u8)f->c;                     \
    } while (0)
#define TWO(I) (*(u32_ *)(q + 3 * (I)) = f->a, *(u16_ *)(q + 3 * (I) + 4) = (u16)f->b)
#define THREE(I) (*(u32_ *)(q + 3 * (I)) = f->a, *(u32_ *)(q + 3 * (I) + 4) = f->b, q[3 * (I) + 8] = (u8)f->c)
    switch (bits) {
    case 1: ONE(3); break;
    case 2: ONE(2); break;
    case 3: TWO(2); break;
    case 4: ONE(1); break;
    case 5: ONE(1); ONE(3); break;
    case 6: TWO(1); break;
    case 7: THREE(1); break;
    case 8: ONE(0); break;
    case 9: ONE(0); ONE(3); break;
    case 10: ONE(0); ONE(2); break;
    case 11: ONE(0); TWO(2); break;
    case 12: TWO(0); break;
    case 13: TWO(0); ONE(3); break;
    case 14: THREE(0); break;
    case 15: *(u32_ *)q = f->a, *(u32_ *)(q + 4) = f->b, *(u32_ *)(q + 8) = f->c; break;
    }
#undef ONE
#undef TWO
#undef THREE
}

/* n rows of eight pixels from o on, pitch bytes apart: a byte of col each, cut to cm */
static inline __attribute__((always_inline)) void ink24_rows(u8 *o, int pitch, const u8 *col, int n, u32 cm, const struct four24 *f, const int odd)
{
    do {
        u32 bits = *col++ & cm;
        if (bits & 0xF0)
            nib24(o, bits >> 4, f, odd);
        if (bits & 15)
            nib24(o + 12, bits & 15, f, odd);
        o += pitch;
    } while (--n);
}
static __attribute__((noinline, unused)) void ink24(u8 *o, int pitch, const u8 *col, int n, u32 cm, const struct four24 *f)
{
    if ((u32)o & 1)                     /* the pitch is even */
        ink24_rows(o, pitch, col, n, cm, f, 1);
    else
        ink24_rows(o, pitch, col, n, cm, f, 0);
}

/* n pixels at p to 32 bits at q, the fourth byte 0. Only dwords at their
 * boundaries are read, each once: the first and the last may hold bytes
 * that are not the row's. */
static __attribute__((noinline, unused)) void row_24_32(u32 *q, const u8 *p, int n)
{
    const u32_ *s = (const u32_ *)((u32)p & ~3u);
    const u32 all = 0xFFFFFF;
    u32 a, b, c;
    if (n <= 0)
        return;
    switch ((u32)p & 3) {               /* up to a pixel that begins a dword */
    case 1:
        *q++ = *s++ >> 8;
        n--;
        break;
    case 2:
        a = *s++;
        b = *s++;
        *q++ = (a >> 16 | b << 16) & all;
        if (!--n)
            return;
        *q++ = b >> 8;
        n--;
        break;
    case 3:
        a = *s++;
        b = *s++;
        *q++ = (a >> 24 | b << 8) & all;
        if (!--n)
            return;
        a = *s++;
        *q++ = (b >> 16 | a << 16) & all;
        if (!--n)
            return;
        *q++ = a >> 8;
        n--;
        break;
    }
    for (; n >= 4; n -= 4, s += 3, q += 4)
        __asm__ volatile("movl (%[s]), %[a]\n\t"
                         "movl 4(%[s]), %[b]\n\t"
                         "movl %[a], %[c]\n\t"
                         "shrdl $24, %[b], %[a]\n\t"
                         "andl %[all], %[c]\n\t"
                         "andl %[all], %[a]\n\t"
                         "movl %[c], (%[q])\n\t"
                         "movl 8(%[s]), %[c]\n\t"
                         "movl %[a], 4(%[q])\n\t"
                         "shrdl $16, %[c], %[b]\n\t"
                         "shrl $8, %[c]\n\t"
                         "andl %[all], %[b]\n\t"
                         "movl %[c], 12(%[q])\n\t"
                         "movl %[b], 8(%[q])"
                         : [a] "=&r"(a), [b] "=&r"(b), [c] "=&r"(c)
                         : [s] "r"(s), [q] "r"(q), [all] "i"(0xFFFFFF) : "cc", "memory");
    if (!n)
        return;
    a = s[0];
    q[0] = a & all;
    if (n == 1)
        return;
    b = s[1];
    q[1] = (a >> 24 | b << 8) & all;
    if (n == 3)
        q[2] = (b >> 16 | s[2] << 16) & all;
}

/* n pixels of 32 bits at p to 24 at q */
static __attribute__((noinline, unused)) void row_32_24(u8 *q, const u32_ *p, int n)
{
    for (; n > 0 && (u32)q & 3; n--, q += 3)
        put24(q, *p++);
    for (; n >= 4; n -= 4, p += 4, q += 12) {
        u32 a, b;
        __asm__ volatile("movl (%[p]), %[a]\n\t"
                         "movl 4(%[p]), %[b]\n\t"
                         "shll $8, %[a]\n\t"
                         "shrdl $8, %[b], %[a]\n\t"
                         "movl %[a], (%[q])\n\t"
                         "movl 8(%[p]), %[a]\n\t"
                         "shll $8, %[b]\n\t"
                         "shrdl $16, %[a], %[b]\n\t"
                         "movl %[b], 4(%[q])\n\t"
                         "movl 12(%[p]), %[b]\n\t"
                         "shll $8, %[a]\n\t"
                         "shrdl $24, %[b], %[a]\n\t"
                         "movl %[a], 8(%[q])"
                         : [a] "=&r"(a), [b] "=&r"(b) : [p] "r"(p), [q] "r"(q) : "cc", "memory");
    }
    for (; n > 0; n--, q += 3)
        put24(q, *p++);
}
#endif
