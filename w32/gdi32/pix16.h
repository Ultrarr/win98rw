/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Rows of 16-bit pixels that become 24 or 32 bits or come from there, or
 * go from RGB555 to RGB565 or back. A
 * pixel is widened by two tables, one for each of its bytes: a channel's
 * new bits all come from one of its old ones, so the two parts of green can
 * be looked up apart. Two pixels of 16 bits are read and written together,
 * at a dword boundary where they may be in video memory, as each access
 * to that costs about the same. A header, so that tests/host/pix16test.c can compare all
 * this with single pixels. */
#ifndef GDI32_PIX16_H
#define GDI32_PIX16_H

typedef u16 __attribute__((may_alias, aligned(1))) pair_half;
typedef u32 __attribute__((may_alias, aligned(1))) pair;

/* one pixel of 16 bits: t[its low byte] | t[256 + its high byte] */
static inline __attribute__((always_inline)) u32 widen(const u32 *t, u32 v)
{
    return t[v & 255] | t[256 + (v >> 8 & 255)];
}

/* n pixels at p to 32 bits at q. keep: the bits of a pair that count */
static __attribute__((noinline, unused)) void row_16_32(u32 *q, const u8 *p, int n, const u32 *t, u32 keep)
{
    if (n > 0 && (u32)p & 2) {
        *q++ = widen(t, *(const pair_half *)p & keep);
        p += 2;
        n--;
    }
#ifndef __i686__
    /* A byte register is the index: EBX and ECX stay below 256. One is
     * loaded for a pixel while the other pixel is looked up, as a 486 waits
     * for an index that it has just loaded. */
    int fours = n >> 2;
    if (fours) {
#define TWO(FROM, TO)                                                           \
        "movl " #FROM "(%[p]), %%eax\n\tandl %[keep], %%eax\n\t"                \
        "movb %%al, %%bl\n\tmovb %%ah, %%cl\n\t"                                \
        "shrl $16, %%eax\n\t"                                                   \
        "movl (%[t],%%ebx,4), %%edx\n\torl 1024(%[t],%%ecx,4), %%edx\n\t"       \
        "movb %%al, %%bl\n\tmovb %%ah, %%cl\n\t"                                \
        "movl %%edx, " #TO "(%[q])\n\t"                                         \
        "movl (%[t],%%ebx,4), %%edx\n\torl 1024(%[t],%%ecx,4), %%edx\n\t"       \
        "movl %%edx, 4+" #TO "(%[q])\n\t"
        __asm__ volatile("xorl %%ebx, %%ebx\n\txorl %%ecx, %%ecx\n"
                         "1:\t" TWO(0, 0) TWO(4, 8)
                         "addl $8, %[p]\n\taddl $16, %[q]\n\tdecl %[fours]\n\tjnz 1b"
                         : [p] "+S"(p), [q] "+D"(q), [fours] "+m"(fours)
                         : [t] "r"(t), [keep] "m"(keep) : "eax", "ebx", "ecx", "edx", "cc", "memory");
#undef TWO
        n &= 3;
    }
#endif
    for (; n >= 2; n -= 2, p += 4, q += 2) {
        u32 v = *(const pair *)p & keep;
        q[0] = widen(t, v);
        q[1] = widen(t, v >> 16);
    }
    if (n > 0)
        *q = widen(t, *(const pair_half *)p & keep);
}

static inline __attribute__((always_inline)) void put_3(u8 *q, u32 v)
{
    *(pair_half *)q = (u16)v;
    q[2] = (u8)(v >> 16);
}

/* The same to 24 bits. read: p is at a dword boundary first, else q: the one of
 * the two that is in video memory. What t gives has no fourth byte. */
static __attribute__((noinline, unused)) void row_16_24(u8 *q, const u8 *p, int n, const u32 *t, u32 keep, int read)
{
    for (; n > 0 && (read ? (u32)p & 3 : (u32)q & 3); n--, p += 2, q += 3)
        put_3(q, widen(t, *(const pair_half *)p & keep));
    for (; n >= 4; n -= 4, p += 8, q += 12) {
        u32 v = ((const pair *)p)[0] & keep, a = widen(t, v), b = widen(t, v >> 16);
        ((pair *)q)[0] = a | b << 24;
        v = ((const pair *)p)[1] & keep;
        a = widen(t, v);
        ((pair *)q)[1] = b >> 8 | a << 16;
        ((pair *)q)[2] = a >> 16 | widen(t, v >> 16) << 8;
    }
    for (; n > 0; n--, p += 2, q += 3)
        put_3(q, widen(t, *(const pair_half *)p & keep));
}

/* The same where a channel is not widened bit by bit (GetDIBits): a table for
 * each, red's 32 entries, green's 64 and blue's 32. red: its lowest bit in a pixel */
static inline __attribute__((always_inline)) u32 widen_3(const u32 *t, u32 v, const int red)
{
    return t[96 + (v & 31)] | t[32 + (v >> 5 & 63)] | t[v >> red & 31];
}
static inline __attribute__((always_inline)) void row_16_wide(u8 *q, const u8 *p, int n, const u32 *t, const int red, const int to)
{
    if (n > 0 && (u32)p & 2) {
        u32 v = widen_3(t, *(const pair_half *)p, red);
        if (to == 4)
            *(pair *)q = v;
        else
            put_3(q, v);
        p += 2, q += to, n--;
    }
    if (to == 3)
        for (; n >= 4; n -= 4, p += 8, q += 12) {
            u32 v = ((const pair *)p)[0], a = widen_3(t, v, red), b = widen_3(t, v >> 16, red);
            ((pair *)q)[0] = a | b << 24;
            v = ((const pair *)p)[1];
            a = widen_3(t, v, red);
            ((pair *)q)[1] = b >> 8 | a << 16;
            ((pair *)q)[2] = a >> 16 | widen_3(t, v >> 16, red) << 8;
        }
    for (; n >= 2; n -= 2, p += 4, q += 2 * to) {
        u32 v = *(const pair *)p, a = widen_3(t, v, red), b = widen_3(t, v >> 16, red);
        if (to == 4) {
            ((pair *)q)[0] = a;
            ((pair *)q)[1] = b;
        } else {
            *(pair *)q = a | b << 24;
            *(pair_half *)(q + 4) = (u16)(b >> 8);
        }
    }
    if (n > 0) {
        u32 v = widen_3(t, *(const pair_half *)p, red);
        if (to == 4)
            *(pair *)q = v;
        else
            put_3(q, v);
    }
}
/* n pixels at p to 24 or 32 bits at q. six: RGB565 */
static __attribute__((noinline, unused)) void row_16_rgb(u8 *q, int bpp, const u8 *p, int n, const u32 *t, int six)
{
    if (bpp == 32 && six)
        row_16_wide(q, p, n, t, 11, 4);
    else if (bpp == 32)
        row_16_wide(q, p, n, t, 10, 4);
    else if (six)
        row_16_wide(q, p, n, t, 11, 3);
    else
        row_16_wide(q, p, n, t, 10, 3);
}

/* One or two pixels of RGB555 or (six) RGB565 as RGB555 */
static inline __attribute__((always_inline)) u32 cells_16(u32 v, const int six)
{
    return six ? (v >> 1 & 0x7FE07FE0) | (v & 0x1F001F) : v & 0x7FFF7FFF;
}
/* one or two of RGB555 as RGB565. again: green's lowest bit twice, else 0 behind it */
static inline __attribute__((always_inline)) u32 wide_green(u32 v, const int again)
{
    return (v & 0x7FE07FE0) << 1 | (v & (again ? 0x3F003F : 0x1F001F));
}
/* n pixels at p, of one of the two, to the other: RGB565 (six) or RGB555 */
static inline __attribute__((always_inline)) void row_16_other(u8 *q, const u8 *p, int n, const int six, const int again)
{
#define OTHER(V) (six ? wide_green(V, again) : cells_16(V, 1))
    if (n > 0 && (u32)q & 2) {
        *(pair_half *)q = (u16)OTHER(*(const pair_half *)p);
        q += 2, p += 2, n--;
    }
    for (; n >= 2; n -= 2, p += 4, q += 4) {
        u32 v = *(const pair *)p;
        *(pair *)q = OTHER(v);
    }
    if (n > 0)
        *(pair_half *)q = (u16)OTHER(*(const pair_half *)p);
#undef OTHER
}
static __attribute__((noinline, unused)) void row_16_16(u8 *q, const u8 *p, int n, int six, int again)
{
    if (!six)
        row_16_other(q, p, n, 0, 0);
    else if (again)
        row_16_other(q, p, n, 1, 1);
    else
        row_16_other(q, p, n, 1, 0);
}

/* One pixel of 24 or 32 bits. six: RGB565. spare: bit 24 goes to bit 15 of RGB555. */
static inline __attribute__((always_inline)) u32 narrow(u32 v, const int six, const int spare)
{
    return six ? (v >> 8 & 0xF800) | (v >> 5 & 0x7E0) | (v >> 3 & 31)
               : (v >> 9 & (spare ? 0xFC00 : 0x7C00)) | (v >> 6 & 0x3E0) | (v >> 3 & 31);
}
/* Two pixels, b in the upper half: blue and green of both in one dword and
 * red in another, so that one shift moves a channel of both */
static inline __attribute__((always_inline)) u32 narrow_2(u32 a, u32 b, const int six, const int spare)
{
    u32 low = (a & 0xFFFF) | b << 16;
    a = a >> 16 | (b & 0xFFFF0000);
    return six ? (a & 0xF800F8) << 8 | (low >> 5 & 0x7E007E0) | (low & 0xF800F8) >> 3
               : (a & (spare ? 0x1F801F8 : 0xF800F8)) << 7 | (low & 0xF800F800) >> 6 | (low & 0xF800F8) >> 3;
}

static inline __attribute__((always_inline)) void narrow_32(u8 *q, const pair *p, int n, const int six, const int spare)
{
    if (n > 0 && (u32)q & 2) {
        *(pair_half *)q = (u16)narrow(*p++, six, spare);
        q += 2;
        n--;
    }
    for (; n >= 2; n -= 2, p += 2, q += 4) {
        *(pair *)q = narrow_2(p[0], p[1], six, spare);
    }
    if (n > 0)
        *(pair_half *)q = (u16)narrow(*p, six, spare);
}

/* n pixels of 32 bits at p to 16 at q, which may be video memory */
static __attribute__((noinline, unused)) void row_32_16(u8 *q, const u8 *p, int n, int six, int spare)
{
    if (six)
        narrow_32(q, (const pair *)p, n, 1, 0);
    else if (spare)
        narrow_32(q, (const pair *)p, n, 0, 1);
    else
        narrow_32(q, (const pair *)p, n, 0, 0);
}

static inline __attribute__((always_inline)) u32 load_3(const u8 *p)
{
    return *(const pair_half *)p | (u32)p[2] << 16;
}

static inline __attribute__((always_inline)) void narrow_24(u8 *q, const u8 *p, int n, int read, const int six)
{
    for (; n > 0 && (read ? (u32)p & 3 : (u32)q & 2); n--, p += 3, q += 2)
        *(pair_half *)q = (u16)narrow(load_3(p), six, 0);
    for (; n >= 4; n -= 4, p += 12, q += 8) {   /* a, b, c: four pixels */
        u32 a = ((const pair *)p)[0], b = ((const pair *)p)[1], c;
        ((pair *)q)[0] = narrow_2(a, a >> 24 | b << 8, six, 0);
        c = ((const pair *)p)[2];
        ((pair *)q)[1] = narrow_2(b >> 16 | c << 16, c >> 8, six, 0);
    }
    for (; n > 0; n--, p += 3, q += 2)
        *(pair_half *)q = (u16)narrow(load_3(p), six, 0);
}

/* The same from 24 bits. read: as in row_16_24 */
static __attribute__((noinline, unused)) void row_24_16(u8 *q, const u8 *p, int n, int six, int read)
{
    if (six)
        narrow_24(q, p, n, read, 1);
    else
        narrow_24(q, p, n, read, 0);
}
#endif
