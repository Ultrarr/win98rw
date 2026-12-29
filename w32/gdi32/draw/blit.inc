/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of draw.c. */

/* ------------------------------------------------------------------ blits */

static int uses_brush(u32 code) { return ((code >> 4) ^ code) & 0x0F; }

/* The unstretched blits with the raster operations icons, masks and
 * bitmaps use (SRCCOPY, SRCAND, SRCINVERT, SRCPAINT) onto an 8, 16 or 32
 * bit surface: a row at a time instead of a pixel at a time. */
static int fast_dst(int bpp) { return bpp == 8 || bpp == 16 || bpp == 32; }
static int fast_rop(u32 code) { return code == 0xCC || code == 0x88 || code == 0x66 || code == 0xEE; }

static void read_pixels(const u8 *p, int bpp, int sx, int n, const u32 *map, u32 *out);
/* n source pixels of row sy from sx, through map when there is one
 * (ROW_CHUNK at most, gdi.h) */
void src_pixels(struct surf *s, int sy, int sx, int n, const u32 *map, u32 *out)
{
    read_pixels(row(s, sy), s->bpp, sx, n, map, out);
}
static void read_pixels(const u8 *p, int bpp, int sx, int n, const u32 *map, u32 *out)
{
    int i;
    switch (bpp) {
    case 1:
    {
        const u32 two[2] = { map ? map[0] : 0, map ? map[1] : 1 };
        for (i = 0; i < n && (sx & 7); i++, sx++) out[i] = two[p[sx >> 3] >> (7 - (sx & 7)) & 1];
        for (p += sx >> 3; i + 8 <= n; i += 8, sx += 8) {
            u32 b = *p++;
            out[i] = two[b >> 7];
            out[i + 1] = two[b >> 6 & 1];
            out[i + 2] = two[b >> 5 & 1];
            out[i + 3] = two[b >> 4 & 1];
            out[i + 4] = two[b >> 3 & 1];
            out[i + 5] = two[b >> 2 & 1];
            out[i + 6] = two[b >> 1 & 1];
            out[i + 7] = two[b & 1];
        }
        for (int k = 7; i < n; i++, k--) out[i] = two[*p >> k & 1];
        return;
    }
    case 4:
        for (i = 0; i < n; i++, sx++) out[i] = sx & 1 ? p[sx >> 1] & 15 : p[sx >> 1] >> 4;
        break;
    case 8:                             /* a dword at a time: video memory is slow to read */
        for (i = 0, p += sx; i < n && ((u32)p & 3); i++) out[i] = *p++;
        for (; i + 4 <= n; i += 4, p += 4) {
            u32 w = *(const u32 *)p;
            out[i] = w & 255;
            out[i + 1] = w >> 8 & 255;
            out[i + 2] = w >> 16 & 255;
            out[i + 3] = w >> 24;
        }
        for (; i < n; i++) out[i] = *p++;
        break;
    case 16:
        i = 0;
        p += sx * 2;
        if (((u32)p & 2) && n > 0) out[i++] = *(const u16 *)p, p += 2;
        for (; i + 2 <= n; i += 2, p += 4) {
            u32 w = *(const u32 *)p;
            out[i] = w & 0xFFFF;
            out[i + 1] = w >> 16;
        }
        if (i < n) out[i] = *(const u16 *)p;
        break;
    case 24:
        for (i = 0, p += sx * 3; i < n; i++, p += 3) out[i] = (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16;
        break;
    default:
        for (i = 0; i < n; i++) out[i] = ((const u32 *)p)[sx + i] & 0xFFFFFF;
        break;
    }
    if (map && bpp <= 8)
        for (i = 0; i < n; i++) out[i] = map[out[i]];
}

static void pack_row(u8 *p, int bpp, int x, int n, const u32 *v);
/* n pixel values onto row y of d from x */
void px_row_put(struct surf *d, int y, int x, int n, const u32 *v)
{
    if (d->bpp >= 8)
        pack_row(row(d, y), d->bpp, x, n, v);
    else
        for (int i = 0; i < n; i++) px_put(d, x + i, y, v[i]);
}
static void pack_row(u8 *p, int bpp, int x, int n, const u32 *v)
{
    int i;
    switch (bpp) {
    case 8:                             /* whole dwords here too */
        for (i = 0, p += x; i < n && ((u32)p & 3); i++) *p++ = (u8)v[i];
        for (; i + 4 <= n; i += 4, p += 4)
            *(u32 *)p = (v[i] & 255) | (v[i + 1] & 255) << 8 | (v[i + 2] & 255) << 16 | v[i + 3] << 24;
        for (; i < n; i++) *p++ = (u8)v[i];
        break;
    case 16:
        i = 0;
        p += x * 2;
        if (((u32)p & 2) && n > 0) *(u16 *)p = (u16)v[i++], p += 2;
        for (; i + 2 <= n; i += 2, p += 4)
            *(u32 *)p = (v[i] & 0xFFFF) | v[i + 1] << 16;
        if (i < n) *(u16 *)p = (u16)v[i];
        break;
    case 24:
        for (i = 0, p += x * 3; i < n && ((u32)p & 3); i++, p += 3) p[0] = (u8)v[i], p[1] = (u8)(v[i] >> 8), p[2] = (u8)(v[i] >> 16);
        for (; i + 4 <= n; i += 4, p += 12) {
            u32 b = v[i + 1], c = v[i + 2];
            ((u32 *)p)[0] = (v[i] & 0xFFFFFF) | b << 24;
            ((u32 *)p)[1] = (b >> 8 & 0xFFFF) | c << 16;
            ((u32 *)p)[2] = (c >> 16 & 255) | v[i + 3] << 8;
        }
        for (; i < n; i++, p += 3) p[0] = (u8)v[i], p[1] = (u8)(v[i] >> 8), p[2] = (u8)(v[i] >> 16);
        break;
    default:
        for (i = 0; i < n; i++) ((u32 *)p)[x + i] = v[i];
        break;
    }
}

/* v, a pixel of src with more than 8 bits, on a 1-bit surface (mono_light).
 * One of 16 bits counts with the upper five of each colour, the lower three
 * set. */
static u32 mono_px_of(const struct surf *dst, const struct surf *src, u32 v)
{
    if (src->bpp == 16) {
        u32 r = src->gmask == 0x7E0 ? v >> 11 & 31 : v >> 10 & 31, g = src->gmask == 0x7E0 ? v >> 6 & 31 : v >> 5 & 31, b = v & 31;
        return mono_light(dst, RGB(r << 3 | 7, g << 3 | 7, b << 3 | 7));
    }
    return mono_light(dst, RGB(v >> 16 & 255, v >> 8 & 255, v & 255));
}

/* n pixel values of src, more than 8 bits each, become dst's: the colours
 * of a bitmap on dst (bmp_color). blt: BitBlt's rule from 16 bits to 24. */
void conv_pixels(struct surf *dst, struct surf *src, int blt, u32 *v, int n)
{
    int near8 = static_screen(dst), known = src->bpp != 16 || src->gmask == 0x7E0 || src->gmask == 0x3E0;
    if (near8 && near16.gen != screen_pal_gen + 1)
        near16_init();
    if (!known || (dst->bpp <= 8 && !(near8 && near16.usable))) {
        u32 last = ~v[0], to = 0;
        for (int i = 0; i < n; i++) {
            if (v[i] != last) {
                last = v[i];
                to = blt && src->bpp == 16 && dst->bpp >= 24 ? blt_rgb16(src, last) :
                     dst->bpp == 1 ? mono_px_of(dst, src, last) : bmp_color(dst, px_rgb(src, last), 0);
            }
            v[i] = to;
        }
        return;
    }
    if (src->bpp == 16) {
        const u32 *t = wide16_table(src, blt && dst->bpp >= 24);
        int red = src->gmask == 0x7E0 ? 11 : 10;
        for (int i = 0; i < n; i++)
            v[i] = t[v[i] >> red & 31] | t[32 + (v[i] >> 5 & 63)] | t[96 + (v[i] & 31)];
    }
    if (near8) {
        u32 last = ~v[0], to = 0;
        for (int i = 0; i < n; i++) {
            if (v[i] != last)
                to = near16_of(last = v[i]);
            v[i] = to;
        }
    } else if (dst->bpp == 16 && dst->gmask == 0x7E0) {
        for (int i = 0; i < n; i++)
            v[i] = (v[i] >> 8 & 0xF800) | (v[i] >> 5 & 0x7E0) | (v[i] >> 3 & 31);
    } else if (dst->bpp == 16) {
        for (int i = 0; i < n; i++)
            v[i] = (v[i] >> 9 & 0x7C00) | (v[i] >> 6 & 0x3E0) | (v[i] >> 3 & 31);
    }
}

void pal_pixels(const struct dc *d, struct surf *src, u32 *v, int n)
{
    u32 last = ~v[0], to = 0;
    for (int i = 0; i < n; i++) {
        if (v[i] != last)
            to = pal_screen_index(d, px_rgb(src, last = v[i]));
        v[i] = to;
    }
}

#ifndef __i686__                /* there a dword read after its bytes were written one by one waits */
/* k times 16 pixels of 8 bits by a table: 2.5 instructions a pixel, where GCC
 * has 5.6. EBX and EDX keep their upper bytes 0. */
static __attribute__((noinline)) void map_16s(u8 *q, const u8 *p, int k, const u32 *map)
{
    u32 a, b, d;
    __asm__ volatile(
        "xorl %%ebx,%%ebx\n\t"
        "xorl %%edx,%%edx\n"
        "1:\n\t"
        ".irp i, 0, 4, 8, 12\n\t"
        "movb \\i+2(%%esi),%%bl\n\t"
        "movb \\i+3(%%esi),%%dl\n\t"
        "movb (%%ecx,%%ebx,4),%%al\n\t"
        "movb (%%ecx,%%edx,4),%%ah\n\t"
        "shll $16,%%eax\n\t"
        "movb \\i(%%esi),%%bl\n\t"
        "movb \\i+1(%%esi),%%dl\n\t"
        "movb (%%ecx,%%ebx,4),%%al\n\t"
        "movb (%%ecx,%%edx,4),%%ah\n\t"
        "movl %%eax,\\i(%%edi)\n\t"
        ".endr\n\t"
        "addl $16,%%esi\n\t"
        "addl $16,%%edi\n\t"
        "decl %[k]\n\t"
        "jne 1b"
        : "=&a"(a), "=&b"(b), "=&d"(d), "+S"(p), "+D"(q), [k]"+m"(k) : "c"(map) : "cc", "memory");
}
#endif

/* n pixels of 8 bits by a table, whole dwords to a surface that may be video
 * memory */
static void map_row(u8 *q, const u8 *p, int n, const u32 *map)
{
    for (; n > 0 && ((u32)q & 3); n--)
        *q++ = (u8)map[*p++];
#ifndef __i686__
    if (n >= 16) {
        map_16s(q, p, n >> 4, map);
        q += n & ~15;
        p += n & ~15;
        n &= 15;
    }
#endif
    for (; n >= 4; n -= 4, p += 4, q += 4)
        *(dword_ *)q = map[p[0]] | map[p[1]] << 8 | map[p[2]] << 16 | map[p[3]] << 24;
    for (; n > 0; n--)
        *q++ = (u8)map[*p++];
}

/* The loops of map_rows_op. i486 instructions, 3 a pixel for 16 and 32
 * bits and 4.25 for 24, where an operation takes no more than a copy but
 * for the fourth byte: a byte into AL looks its pixel up (*i is below 256
 * and stays so). Between the two mostly stands another instruction, as a 486
 * waits for an index that it has just loaded. q is at a dword. code: SRCCOPY's,
 * SRCAND's, SRCINVERT's or SRCPAINT's. */
#define PIXEL_AT(I) "movb " #I "+%c[from](%[p]), %%al\n\t"
#define PIXEL_TO(R) "movl (%[map],%[i],4), %" #R "\n\t"
#define PIXEL_PUT(OP, R, AT) OP " %" #R ", " #AT "+%c[to](%[q])\n\t"
#define PIXEL_OVER(OP, AT) OP " " #AT "+%c[to](%[q]), %[v]\n\t" "andl $0xFFFFFF, %[v]\n\t" "movl %[v], " #AT "+%c[to](%[q])\n\t"
#define EACH_OP(DO) \
    if (code == 0xCC) DO("movl"); \
    else if (code == 0x88) DO("andl"); \
    else if (code == 0x66) DO("xorl"); \
    else DO("orl")

/* two pixels: the ones from p + 2 * two on. The pixels' fourth bytes are 0:
 * so AND leaves them, the others have to see to it. */
static inline __attribute__((always_inline)) void wide_32(u8 *q, const u8 *p, const u32 *map, u32 *i, const int two, const u32 code)
{
    u32 v;
#define DO(OP) __asm__ volatile( \
        PIXEL_AT(0) PIXEL_TO([v]) PIXEL_AT(1) PIXEL_PUT(OP, [v], 0) PIXEL_TO([v]) PIXEL_PUT(OP, [v], 4) \
        : [i] "+a"(*i), [v] "=&r"(v) \
        : [p] "r"(p), [q] "r"(q), [map] "r"(map), [from] "i"(2 * two), [to] "i"(8 * two) : "cc", "memory")
#define DO_OVER(OP) __asm__ volatile( \
        PIXEL_AT(0) PIXEL_TO([v]) PIXEL_AT(1) PIXEL_OVER(OP, 0) PIXEL_TO([v]) PIXEL_OVER(OP, 4) \
        : [i] "+a"(*i), [v] "=&r"(v) \
        : [p] "r"(p), [q] "r"(q), [map] "r"(map), [from] "i"(2 * two), [to] "i"(8 * two) : "cc", "memory")
    if (code == 0xCC) DO("movl");
    else if (code == 0x88) DO("andl");
    else if (code == 0x66) DO_OVER("xorl");
    else DO_OVER("orl");
#undef DO
#undef DO_OVER
}

static inline __attribute__((always_inline)) void wide_16(u8 *q, const u8 *p, const u32 *map, u32 *i, const int two, const u32 code)
{
    u32 v;
#define DO(OP) __asm__ volatile( \
        PIXEL_AT(1) PIXEL_TO([v]) PIXEL_AT(0) "shll $16, %[v]\n\t" "orl (%[map],%[i],4), %[v]\n\t" PIXEL_PUT(OP, [v], 0) \
        : [i] "+a"(*i), [v] "=&r"(v) \
        : [p] "r"(p), [q] "r"(q), [map] "r"(map), [from] "i"(2 * two), [to] "i"(4 * two) : "cc", "memory")
    EACH_OP(DO);
#undef DO
}

/* four pixels, three dwords: the ones from p + 4 * four on */
static inline __attribute__((always_inline)) void wide_24(u8 *q, const u8 *p, const u32 *map, u32 *i, const int four, const u32 code)
{
    u32 v, w;
#define DO(OP) __asm__ volatile( \
        PIXEL_AT(0) \
        PIXEL_TO([v]) PIXEL_AT(1) "shll $8, %[v]\n\t" \
        PIXEL_TO([w]) PIXEL_AT(2) "shrdl $8, %[w], %[v]\n\t" PIXEL_PUT(OP, [v], 0) \
        PIXEL_TO([v]) PIXEL_AT(3) "shll $8, %[w]\n\t" "shrdl $16, %[v], %[w]\n\t" PIXEL_PUT(OP, [w], 4) \
        PIXEL_TO([w]) "shll $8, %[v]\n\t" "shrdl $24, %[w], %[v]\n\t" PIXEL_PUT(OP, [v], 8) \
        : [i] "+a"(*i), [v] "=&r"(v), [w] "=&r"(w) \
        : [p] "r"(p), [q] "r"(q), [map] "r"(map), [from] "i"(4 * four), [to] "i"(12 * four) : "cc", "memory")
    EACH_OP(DO);
#undef DO
}
#undef PIXEL_AT
#undef PIXEL_TO
#undef PIXEL_PUT
#undef PIXEL_OVER
#undef EACH_OP

/* v onto the T at Q */
#define OP_PUT(T, Q, V) do { \
        T *to_ = (T *)(Q); \
        const T new_ = (T)(V); \
        if (code == 0xCC) *to_ = new_; \
        else if (code == 0x88) *to_ &= new_; \
        else if (code == 0x66) *to_ ^= new_; \
        else *to_ |= new_; \
    } while (0)

/* the 16 bytes at p are the same four over and over */
static inline __attribute__((always_inline)) int same_16(const u8 *p)
{
    const dword_ *d = (const dword_ *)p;
    u32 v = d[0];
    return v == d[1] && v == d[2] && v == d[3];
}

/* one row of n pixels, more than none */
static inline __attribute__((always_inline)) void row_32(u8 *q, const u8 *p, int n, const u32 *map, const u32 code)
{
    u32 i = 0;
    for (; n >= 8; n -= 8, p += 8, q += 32)
#pragma GCC unroll 4
        for (int k = 0; k < 4; k++)
            wide_32(q, p, map, &i, k, code);
    if (n & 4) {
        wide_32(q, p, map, &i, 0, code);
        wide_32(q, p, map, &i, 1, code);
        p += 4, q += 16;
    }
    if (n & 2) {
        wide_32(q, p, map, &i, 0, code);
        p += 2, q += 8;
    }
    if (n & 1) {
        u32 v = map[*p];
        if (code == 0x66)
            v = (*(dword_ *)q ^ v) & 0xFFFFFF;
        else if (code == 0xEE)
            v = (*(dword_ *)q | v) & 0xFFFFFF;
        else if (code == 0x88)
            v &= *(dword_ *)q;
        *(dword_ *)q = v;
    }
}

static inline __attribute__((always_inline)) void row_16(u8 *q, const u8 *p, int n, const u32 *map, const u32 code)
{
    u32 i = 0;
    if ((u32)q & 2) {
        OP_PUT(u16, q, map[*p++]);
        q += 2, n--;
    }
    for (; n >= 8; n -= 8, p += 8, q += 16)
#pragma GCC unroll 4
        for (int k = 0; k < 4; k++)
            wide_16(q, p, map, &i, k, code);
    if (n & 4) {
        wide_16(q, p, map, &i, 0, code);
        wide_16(q, p, map, &i, 1, code);
        p += 4, q += 8;
    }
    if (n & 2) {
        wide_16(q, p, map, &i, 0, code);
        p += 2, q += 4;
    }
    if (n & 1)
        OP_PUT(u16, q, map[*p]);
}

/* the last pixels, 0 to 3 from a dword on */
static inline __attribute__((always_inline)) void last_24(u8 *q, const u8 *p, int n, const u32 *map, const u32 code)
{
    if (n <= 0)
        return;
    u32 v = map[p[0]], w;
    if (n == 1) {
        OP_PUT(u16, q, v);
        OP_PUT(u8, q + 2, v >> 16);
        return;
    }
    w = map[p[1]];
    OP_PUT(dword_, q, v | w << 24);
    if (n == 2) {
        OP_PUT(u16, q + 4, w >> 8);
        return;
    }
    v = map[p[2]];
    OP_PUT(dword_, q + 4, w >> 8 | v << 16);
    OP_PUT(u8, q + 8, v >> 16);
}

static inline __attribute__((always_inline)) void row_24(u8 *q, const u8 *p, int n, const u32 *map, const u32 code)
{
    const u8 *end = p + n;
    int head = (u32)q & 3;              /* so many pixels are there to a dword */
    if (head) {
        if (n < head) {
            for (; p < end; q += 3) {
                u32 v = map[*p++];
                OP_PUT(u8, q, v);
                OP_PUT(u8, q + 1, v >> 8);
                OP_PUT(u8, q + 2, v >> 16);
            }
            return;
        }
        u32 v = map[*p++], w;
        if (head == 1) {
            OP_PUT(u8, q, v);
            OP_PUT(u16, q + 1, v >> 8);
            q += 3;
        } else {
            w = map[*p++];
            if (head == 2) {
                OP_PUT(u16, q, v);
                OP_PUT(dword_, q + 2, v >> 16 | w << 8);
                q += 6;
            } else {
                OP_PUT(u8, q, v);
                OP_PUT(dword_, q + 1, v >> 8 | w << 16);
                v = map[*p++];
                OP_PUT(dword_, q + 5, w >> 16 | v << 8);
                q += 9;
            }
        }
    }
    u32 i = 0;
    while (end - p >= 32) {
        if (code == 0xCC && same_16(p)) {       /* as in the plain parts of a picture: the dwords repeat too */
            const u32 v = *(const dword_ *)p;
            u32 t[3];
            wide_24((u8 *)t, p, map, &i, 0, 0xCC);
            const u32 a = t[0], b = t[1], c = t[2];
            do {
                dword_ *o = (dword_ *)q;
                o[0] = a, o[1] = b, o[2] = c;
                o[3] = a, o[4] = b, o[5] = c;
                o[6] = a, o[7] = b, o[8] = c;
                o[9] = a, o[10] = b, o[11] = c;
                p += 16, q += 48;
            } while (end - p >= 16 && *(const dword_ *)p == v && same_16(p));
            continue;
        }
#pragma GCC unroll 8
        for (int k = 0; k < 8; k++)
            wide_24(q, p, map, &i, k, code);
        p += 32, q += 96;
    }
    n = (int)(end - p);
    if (n & 16) {
#pragma GCC unroll 4
        for (int k = 0; k < 4; k++)
            wide_24(q, p, map, &i, k, code);
        p += 16, q += 48;
    }
    if (n & 8) {
        wide_24(q, p, map, &i, 0, code);
        wide_24(q, p, map, &i, 1, code);
        p += 8, q += 24;
    }
    if (n & 4) {
        wide_24(q, p, map, &i, 0, code);
        p += 4, q += 12;
    }
    last_24(q, p, n & 3, map, code);
}
#undef OP_PUT

#define ROWS(NAME, CODE)                                                                                        \
static __attribute__((noinline)) void NAME(u8 *q, int dp, int bpp, const u8 *p, int sp, int n, int h, const u32 *map) \
{                                                                                                               \
    if (bpp == 32)                                                                                              \
        for (; h > 0; h--, q += dp, p += sp)                                                                    \
            row_32(q, p, n, map, CODE);                                                                         \
    else if (bpp == 16)                                                                                         \
        for (; h > 0; h--, q += dp, p += sp)                                                                    \
            row_16(q, p, n, map, CODE);                                                                         \
    else                                                                                                        \
        for (; h > 0; h--, q += dp, p += sp)                                                                    \
            row_24(q, p, n, map, CODE);                                                                         \
}
ROWS(rows_copy, 0xCC)
ROWS(rows_and, 0x88)
ROWS(rows_xor, 0x66)
ROWS(rows_or, 0xEE)
#undef ROWS

/* The same to 16, 24 or 32 bits, h rows, dp and sp bytes from one to the next:
 * pixels of map, whose upper bytes are 0. q may be video memory: whole dwords
 * there, and nothing is read. */
static void map_rows_wide(u8 *q, int dp, int bpp, const u8 *p, int sp, int n, int h, const u32 *map)
{
    if (n > 0)
        rows_copy(q, dp, bpp, p, sp, n, h, map);
}
static void map_row_wide(u8 *q, int bpp, const u8 *p, int n, const u32 *map)
{
    map_rows_wide(q, 0, bpp, p, 0, n, 1, map);
}
/* as one of the four operations that fast_rop knows */
static void map_rows_op(u8 *q, int dp, int bpp, const u8 *p, int sp, int n, int h, const u32 *map, u32 code)
{
    if (n > 0)
        (code == 0xCC ? rows_copy : code == 0x88 ? rows_and : code == 0x66 ? rows_xor : rows_or)(q, dp, bpp, p, sp, n, h, map);
}

/* The two pixels of a byte of 4-bit indexes, packed as they go to a surface of
 * bypp bytes a pixel: 4 bytes for each of the 256, or (24 and 32 bits) 8. At 8
 * bits the second 256 have them as the upper word: four pixels are one "or".
 * The last one is kept: a picture's rows come one by one. */
static const u32 *pair_table(int bypp, const u32 *map)
{
    static struct { int bypp; u32 map[16], t[256 * 2]; } kept;
    if (kept.bypp == bypp && !memcmp(kept.map, map, sizeof kept.map))
        return kept.t;
    kept.bypp = bypp;
    memcpy(kept.map, map, sizeof kept.map);
    u8 *t = (u8 *)kept.t;
    const int step = bypp > 2 ? 8 : 4;
    memset(t, 0, sizeof kept.t);
    for (int i = 0; i < 256; i++, t += step) {
        pack_put(t, 0, bypp, map[i >> 4]);
        pack_put(t, 1, bypp, map[i & 15]);
        if (bypp == 1)
            kept.t[256 + i] = kept.t[i] << 16;
    }
    return kept.t;
}

/* n pixels of 4 bits from column sx of the row p on, by map, packed from q on */
static __attribute__((noinline)) void pair_row(u8 *q, int bypp, const u8 *p, int sx, int n, const u32 *map)
{
    const u32 *t = pair_table(bypp, map);
    p += sx >> 1;
    if (sx & 1 && n > 0) {
        pack_put(q, 0, bypp, map[*p++ & 15]);
        q += bypp, n--;
    }
    dword_ *o = (dword_ *)q;
    if (bypp == 1) {
#define FOUR(K) o[K] = t[p[2 * (K)]] | t[256 + p[2 * (K) + 1]]
        for (; n >= 16; n -= 16, p += 8, o += 4) {
            FOUR(0);
            FOUR(1);
            FOUR(2);
            FOUR(3);
        }
        for (; n >= 4; n -= 4, p += 2, o++)
            FOUR(0);
#undef FOUR
    } else if (bypp == 2) {
        for (; n >= 8; n -= 8, p += 4, o += 4) {
            o[0] = t[p[0]];
            o[1] = t[p[1]];
            o[2] = t[p[2]];
            o[3] = t[p[3]];
        }
        for (; n >= 2; n -= 2, p++, o++)
            *o = t[*p];
    } else if (bypp == 3) {
        for (; n >= 4; n -= 4, p += 2, o += 3) {
            const u32 *two = t + 2 * p[0];
            o[0] = two[0];
            u32 w = two[1];
            two = t + 2 * p[1];
            u32 v = two[0];
            o[1] = w | v << 16;
            o[2] = v >> 16 | two[1] << 16;
        }
        if (n >= 2) {
            const u32 *two = t + 2 * *p++;
            o[0] = two[0];
            *(u16 *)(o + 1) = (u16)two[1];
            o = (dword_ *)((u8 *)o + 6), n -= 2;
        }
    } else {
        for (; n >= 2; n -= 2, p++, o += 2) {
            const u32 *two = t + 2 * *p;
            o[0] = two[0];
            o[1] = two[1];
        }
    }
    q = (u8 *)o;
    for (int i = 0; i < n; i++)
        pack_put(q, i, bypp, map[i & 1 ? p[i >> 1] & 15 : p[i >> 1] >> 4]);
}

/* whether index_rows draws src on dst. Whole rows of 8 bits are read before
 * they are written only if the two have no memory in common. */
int indexed(const struct surf *dst, const struct surf *src)
{
    if ((src->bpp != 4 && src->bpp != 8) || dst->bpp < 8)
        return 0;
    return src->bpp == dst->bpp ? src != dst : !blit_shared(dst, src);
}

/* h rows of n pixels, 4 or 8 bits each, from column sx of src's row p on by a
 * table, packed from q on at bpp bits, dp bytes from one row to the next */
void index_rows(u8 *q, int dp, int bpp, const struct surf *src, const u8 *p, int sx, int n, int h, const u32 *map)
{
    const int sp = src->pitch;
    if (src->bpp == 4)
        for (; h > 0; h--, q += dp, p += sp)
            pair_row(q, bpp / 8, p, sx, n, map);
    else if (bpp == 8)
        for (; h > 0; h--, q += dp, p += sp)
            map_row(q, p + sx, n, map);
    else
        map_rows_wide(q, dp, bpp, p + sx, sp, n, h, map);
}

/* how a blit makes a source pixel one of the surface it draws on */
struct blit_conv {
    struct dc *dd;
    struct surf *src;
    const u32 *map;             /* by index, NULL: none */
    const u32 *mono;            /* mono_table's for blit_row, NULL: none */
    int raw, own;               /* the same pixels; the DC's own palette */
    u32 raw_mask;
    COLORREF bk;                /* the source's background: white in a 1-bit surface */
    int index;                  /* rows are copied by index_rows */
    int wide;                   /* 8 bits to 16 and more: other operations by map_rows_op, too */
    int keyed;                  /* onto a monochrome bitmap: bk is white, all else black */
};
/* n pixel values of c's source, more than 8 bits each, converted */
static void conv_values(const struct blit_conv *c, u32 *v, int n)
{
    if (c->own)
        pal_pixels(c->dd, c->src, v, n);
    else
        conv_pixels(c->dd->s, c->src, 1, v, n);
}
static int conv_direct(const struct blit_conv *c, u8 *q, const u8 *p, int n)
{
    return c->own ? pal_row(c->dd, q, c->src, p, n) : direct_row(c->dd->s, q, c->src, p, n);
}
/* n converted pixels of row sy from sx */
static void conv_row(const struct blit_conv *c, int sy, int sx, int n, u32 *v)
{
    src_pixels(c->src, sy, sx, n, c->map, v);
    if (!c->raw && !c->map)
        conv_values(c, v, n);
}

/* What draws a one-bit bitmap: the four pixels of each half byte, packed as
 * they go to the surface (bytes / 4 dwords each). */
static void mono_table(u32 *t, int bypp, const u32 *color)
{
    static const u32 bytes[16] = {      /* the ones of a half byte as bytes */
        0x00000000, 0xFF000000, 0x00FF0000, 0xFFFF0000, 0x0000FF00, 0xFF00FF00, 0x00FFFF00, 0xFFFFFF00,
        0x000000FF, 0xFF0000FF, 0x00FF00FF, 0xFFFF00FF, 0x0000FFFF, 0xFF00FFFF, 0x00FFFFFF, 0xFFFFFFFF };
    static const u32 words[4] = { 0, 0xFFFF0000, 0x0000FFFF, 0xFFFFFFFF };
    u32 zero = color[0], flip = zero ^ color[1];
    if (bypp == 1) {
        zero = (zero & 255) * 0x01010101u;
        flip = (flip & 255) * 0x01010101u;
        for (int i = 0; i < 16; i++)
            t[i] = zero ^ (flip & bytes[i]);
        return;
    }
    if (bypp == 2) {
        zero = (zero & 0xFFFF) * 0x10001u;
        flip = (flip & 0xFFFF) * 0x10001u;
        for (int i = 0; i < 16; i++, t += 2) {
            t[0] = zero ^ (flip & words[i >> 2]);
            t[1] = zero ^ (flip & words[i & 3]);
        }
        return;
    }
    for (int i = 0; i < 16; i++, t += bypp)
        for (int k = 0; k < 4; k++)
            pack_put((u8 *)t, k, bypp, color[i >> (3 - k) & 1]);
}

static inline void mono_px(u8 *q, int bypp, u32 v, u32 code)
{
    u32 o = bypp == 1 ? *q : bypp == 2 ? *(u16 *)q : bypp == 4 ? *(u32 *)q : 0;
    if (code != 0xCC)
        v = code == 0x88 ? o & v : code == 0x66 ? o ^ v : o | v;
    pack_put(q, 0, bypp, bypp == 4 ? v & 0xFFFFFF : v);
}

/* Bytes of pixels, sh bits into p, k dwords for each half byte. What
 * leaves the surface as it is (a mask's transparent part) is not stored. */
static inline __attribute__((always_inline)) void mono_half(dword_ *q, const u32 *v, const int k, const u32 code)
{
#pragma GCC unroll 4
    for (int i = 0; i < k; i++) {
        if (code == 0xCC) q[i] = v[i];
        else if (code == 0x88) { if (v[i] != ~0u) q[i] &= v[i]; }
        else if (code == 0x66) q[i] = (q[i] ^ v[i]) & (k == 4 ? 0xFFFFFF : ~0u);
        else if (k == 4) q[i] = (q[i] | v[i]) & 0xFFFFFF;
        else if (v[i]) q[i] |= v[i];
    }
}
static inline __attribute__((always_inline)) void mono_bytes(u8 *at, int bytes, const u8 *p, int sh, const u32 *t, const int k, const u32 code)
{
    dword_ *q = (dword_ *)at;
    int right = 8 - sh;
    for (; bytes; bytes--, q += 2 * k) {
        u32 b = *p++;
        if (right != 8)
            b = (b << 8 | *p) >> right & 255;
        mono_half(q, t + (b >> 4) * k, k, code);
        mono_half(q + k, t + (b & 15) * k, k, code);
    }
}

/* n pixels of a one-bit row, from bit sx of p, onto the surface from q; t
 * from mono_table, color the two */
static __attribute__((noinline)) void mono_row(u8 *q, int bypp, int n, const u8 *p, int sx, const u32 *color, const u32 *t, u32 code)
{
    for (; n >= 32 && ((u32)q & 3); n--, sx++, q += bypp)
        mono_px(q, bypp, color[p[sx >> 3] >> (7 - (sx & 7)) & 1], code);
    int bytes = n >> 3, sh = sx & 7;
    const u8 *from = p + (sx >> 3);
    if (bytes) {
#define RUN(K, C) mono_bytes(q, bytes, from, sh, t, K, C)
        switch (bypp << 8 | code) {
        case 0x1CC: RUN(1, 0xCC); break;
        case 0x188: RUN(1, 0x88); break;
        case 0x166: RUN(1, 0x66); break;
        case 0x1EE: RUN(1, 0xEE); break;
        case 0x2CC: RUN(2, 0xCC); break;
        case 0x288: RUN(2, 0x88); break;
        case 0x266: RUN(2, 0x66); break;
        case 0x2EE: RUN(2, 0xEE); break;
        case 0x3CC: RUN(3, 0xCC); break;    /* the only operation at 24 bits */
        case 0x4CC: RUN(4, 0xCC); break;
        case 0x488: RUN(4, 0x88); break;
        case 0x466: RUN(4, 0x66); break;
        default: RUN(4, 0xEE); break;
        }
#undef RUN
        q += bytes * 8 * bypp;
        sx += bytes * 8;
        from += bytes;
        n &= 7;
    }
    if (n >= 4 && bypp == 1) {          /* what icons' masks often have left */
        u32 v = t[(sh > 4 ? (from[0] << 8 | from[1]) >> (12 - sh) : from[0] >> (4 - sh)) & 15];
        if (code == 0xCC) *(dword_ *)q = v;
        else if (code == 0x88) *(dword_ *)q &= v;
        else if (code == 0x66) *(dword_ *)q ^= v;
        else *(dword_ *)q |= v;
        q += 4;
        sx += 4;
        n -= 4;
    }
    for (; n > 0; n--, sx++, q += bypp)
        mono_px(q, bypp, color[p[sx >> 3] >> (7 - (sx & 7)) & 1], code);
}

/* q = q & s, q ^ s or q | s for pixels of the same kind, a dword at a time */
static void same_row(u8 *q, const u8 *s, int bytes, u32 code, u32 mask)
{
#define RUN(OP)                                                                         \
    for (; bytes >= 32 && ((u32)q & 3); bytes--, q++, s++) *q = *q OP *s;                 \
    if (mask == ~0u)                                                                    \
        _Pragma("GCC unroll 8")                                                         \
        for (; bytes >= 4; bytes -= 4, q += 4, s += 4) *(dword_ *)q = *(dword_ *)q OP *(const dword_ *)s; \
    else                                                                                \
        _Pragma("GCC unroll 8")                                                         \
        for (; bytes >= 4; bytes -= 4, q += 4, s += 4) *(dword_ *)q = (*(dword_ *)q OP *(const dword_ *)s) & mask; \
    for (; bytes > 0; bytes--, q++, s++) *q = *q OP *s;
    if (code == 0x88) { RUN(&) }
    else if (code == 0x66) { RUN(^) }
    else { RUN(|) }
#undef RUN
}

/* one row of a picture, stretched or converted, packed as it goes to the surface (no turn
 * is given while it is in use) */
static u32 stretch_line[8192 / 4 + 2];
#define STRETCH_BYTES 8192              /* the two more are for what 24 bits write behind */

/* n pixels of an 8-bit row at p as the surface's, in stretch_line: at the same
 * place in a dword as q, where they are to be combined */
static const u8 *map_line(const struct blit_conv *c, const u8 *q, const u8 *p, int n)
{
    u8 *line = (u8 *)stretch_line + ((u32)q & 3);
    map_row_wide(line, c->dd->s->bpp, p, n, c->map);
    return line;
}

static void blit_row(int y, int x, int n, const struct blit_conv *c, int sy, int sx, u32 code, int back)
{
    struct surf *ds = c->dd->s;
    int bypp = ds->bpp / 8;
    if (c->mono) {
        mono_row(row(ds, y) + x * bypp, bypp, n, row(c->src, sy), sx, c->map, c->mono, code);
        return;
    }
    if (c->raw && code != 0xCC) {
        u8 *q = row(ds, y) + x * bypp;
        const u8 *s = row(c->src, sy) + sx * bypp;
        if (q + n * bypp <= s || s + n * bypp <= q) {
            same_row(q, s, n * bypp, code, bypp == 4 ? 0xFFFFFF : ~0u);
            return;
        }
    }
    if (code == 0xCC && !c->raw && !c->map &&       /* the two are no one surface (rows, in blit) */
        conv_direct(c, row(ds, y) + x * bypp, row(c->src, sy) + sx * (c->src->bpp / 8), n))
        return;
    if (code == 0xCC && c->index) {
        index_rows(row(ds, y) + x * bypp, 0, ds->bpp, c->src, row(c->src, sy), sx, n, 1, c->map);
        return;
    }
    if (c->wide) {
        map_rows_op(row(ds, y) + x * bypp, 0, ds->bpp, row(c->src, sy) + sx, 0, n, 1, c->map, code);
        return;
    }
    u32 v[ROW_CHUNK];
    u8 *d = row(ds, y);
    /* a copy within one row to the right goes from the right end */
    int step = back ? -ROW_CHUNK : ROW_CHUNK;
    int off = back ? ((n - 1) / ROW_CHUNK) * ROW_CHUNK : 0;
    for (; off >= 0 && off < n; off += step) {
        int k = n - off < ROW_CHUNK ? n - off : ROW_CHUNK, dx = x + off;
        conv_row(c, sy, sx + off, k, v);
        if (code == 0xCC && ds->bpp != 32) {
            px_row_put(ds, y, dx, k, v);
            continue;
        }
        switch (ds->bpp) {
#define ROP_LOOP(T, M)                                                                  \
        {                                                                               \
            T *q = (T *)d + dx;                                                         \
            switch (code) {                                                             \
            case 0xCC: for (int i = 0; i < k; i++) q[i] = (T)(v[i] & (M)); break;       \
            case 0x88: for (int i = 0; i < k; i++) q[i] = (T)(q[i] & v[i] & (M)); break; \
            case 0x66: for (int i = 0; i < k; i++) q[i] = (T)((q[i] ^ v[i]) & (M)); break; \
            default:   for (int i = 0; i < k; i++) q[i] = (T)((q[i] | v[i]) & (M)); break; \
            }                                                                           \
            break;                                                                      \
        }
        case 8: ROP_LOOP(u8, 0xFFu)
        case 16: ROP_LOOP(u16, 0xFFFFu)
        default: ROP_LOOP(u32, 0xFFFFFFu)
#undef ROP_LOOP
        }
    }
}

/* The same for any raster operation, a dword at a time: n pixels of the
 * row, 8 bits each or more, under the brush f (NULL: the operation has none). */
static void blit_row_rop(int y, int x, int n, const struct blit_conv *c, int sy, int sx,
                         const struct rop *rop, const struct brush_fill *f, int back)
{
    struct dc *dd = c->dd;
    struct surf *ds = dd->s, *src = c->src;
    int bypp = ds->bpp / 8, most = imin(PACKED / bypp, ROW_CHUNK);
    u32 v[ROW_CHUNK], from[PACKED / 4], brush[PACKED / 4];
    const u8 *line = NULL;              /* all of them converted */
    if (c->wide && !f && fast_rop(rop->code)) { /* 24 bits: not blit_row's */
        map_rows_op(row(ds, y) + x * bypp, 0, ds->bpp, row(src, sy) + sx, 0, n, 1, c->map, rop->code);
        return;
    }
    const struct mix *m = mix_line(dd, f, rop, y, bypp, n * bypp);
    if (c->wide && m && mix_fits(ds) && mix_ready(m, bypp, n)) {
        mix_rows_map(row(ds, y) + x * bypp, 0, row(src, sy) + sx, 0, x, y, n, 1, bypp, c->map, m);
        return;
    }
    if (c->wide && n * bypp <= STRETCH_BYTES) {
        u8 *q = row(ds, y) + x * bypp;
        line = map_line(c, q, row(src, sy) + sx, n);
        if (m) {
            mix_row(q, line, x, n, bypp, m);
            return;
        }
    }
    if (m && c->raw) {
        u8 *q = row(ds, y) + x * bypp;
        const u8 *s = row(src, sy) + sx * bypp;
        if (q + n * bypp <= s || s + n * bypp <= q) {
            mix_row(q, s, x, n, bypp, m);
            return;
        }
    }
    int off = back ? ((n - 1) / most) * most : 0;
    for (; off >= 0 && off < n; off += back ? -most : most) {
        int k = imin(n - off, most);
        const u8 *s = (u8 *)from;
        if (line) {
            s = line + off * bypp;
        } else if (!c->raw) {
            conv_row(c, sy, sx + off, k, v);
            for (int i = 0; i < k; i++)
                pack_put((u8 *)from, i, bypp, v[i]);
        } else {
            const u8 *q = row(ds, y) + (x + off) * bypp;
            s = row(src, sy) + (sx + off) * bypp;
            if (s < q + k * bypp && q < s + k * bypp) {     /* the row that is drawn on */
                memcpy(from, s, (unsigned)(k * bypp));
                s = (u8 *)from;
            }
        }
        if (m) {
            mix_row(row(ds, y) + (x + off) * bypp, s, x + off, k, bypp, m);
            continue;
        }
        if (f)
            brush_pack(dd, f, x + off, y, k, bypp, (u8 *)brush);
        rop_bytes(row(ds, y) + (x + off) * bypp, f ? (u8 *)brush : s, s, k * bypp, rop, bypp == 4 ? 0xFFFFFF : ~0u);
    }
}

/* The two have the same colours for their indexes, which are copied as they
 * are then: a colour that is in the table twice keeps its own index. SE does
 * so with tables of 8 bits, and looks the colours up in those of 4. */
static int same_table(const struct surf *a, const struct surf *b)
{
    if (a->bpp != b->bpp || a->bpp > 8 || a->pal_is_screen != b->pal_is_screen)
        return 0;
    return a->pal_is_screen ||
           (a->bpp == 8 && (a == b || (a->npal == b->npal && !memcmp(a->pal, b->pal, (unsigned)a->npal * 4))));
}

/* How src's pixels become those of dd's surface. map: room for the table of
 * one with up to 8 bits, which may lie elsewhere until others run; raw: they
 * are the same; stretch: to another size. After own_forget. */
static struct blit_conv conv_of(struct dc *dd, struct surf *src, struct dc *sdc, u32 *map, int raw, int stretch)
{
    struct surf *ds = dd->s;
    /* Onto a monochrome bitmap only what has the background colour of the
     * source's DC is white. A DIB, a DIB section that is stretched and any
     * picture on a DIB section of 1 bit go by how light they are (mono_light). */
    int keyed = ds->bpp == 1 && !ds->plain && sdc && !(stretch && src->is_dib);
    /* a DC with a palette of its own: the source's colours as that
     * palette realized shows them */
    int two = src->bpp == 1 && !src->plain;     /* the DC's two colours */
    int own = ds->bpp == 8 && ds->pal_is_screen && !src->pal_is_screen && !two &&
              pal_screen_index(dd, 0) != ~0u;
    COLORREF back = sdc ? sdc->bk : RGB(255, 255, 255);
    const u32 *table = map;
    if (src->bpp <= 8 && !raw) {
        int n = 1 << src->bpp;
        /* the background as the source's own palette has it */
        COLORREF bk = keyed && src->pal_is_screen ? px_rgb(src, bmp_color(src, back, 1)) : back;
        for (int i = 0; i < n; i++) {
            if (keyed && src->bpp > 1)
                map[i] = px_rgb(src, (u32)i) == bk;
            else if (two && ds->bpp != 1)
                map[i] = dc_color(dd, i ? dd->bk : dd->text);
            else if (own) {
                pal_table_indexes(dd, src, map);
                break;
            } else {
                table = pal_table(ds, src, map);
                break;
            }
        }
    }
    return (struct blit_conv){ dd, src, src->bpp <= 8 && !raw ? table : NULL, NULL, raw, own, ~0u, back, 0, 0, keyed };
}

static u32 blit_value(const struct blit_conv *c, u32 v)
{
    struct surf *src = c->src, *ds = c->dd->s;
    if (c->raw) return v & c->raw_mask;
    if (c->map) return c->map[v];
    if (ds->bpp == 1) return c->keyed ? px_rgb(src, v) == c->bk : mono_px_of(ds, src, v);
    if (src->bpp == 16 && ds->bpp >= 24) return blt_rgb16(src, v);
    if (c->own) return pal_screen_index(c->dd, px_rgb(src, v));
    return bmp_color(ds, px_rgb(src, v), 0);
}

/* k pixels at p, of c's source but at least 8 bits each, as the surface's to q */
static void conv_run(const struct blit_conv *c, u8 *q, const u8 *p, int k)
{
    struct surf *src = c->src, *ds = c->dd->s;
    if (!c->map && conv_direct(c, q, p, k))
        return;
    int bpp = imax(src->bpp, 8), from = bpp / 8, to = ds->bpp / 8;
    if (to == 4 && (c->map || from >= 3)) {     /* what is read is what goes there */
        read_pixels(p, bpp, 0, k, c->map, (u32 *)q);
        return;
    }
    for (int n; k > 0; k -= n, p += n * from, q += n * to) {
        u32 v[ROW_CHUNK];
        n = imin(k, ROW_CHUNK);
        read_pixels(p, bpp, 0, n, c->map, v);
        if (!c->map)
            conv_values(c, v, n);
        pack_row(q, ds->bpp, 0, n, v);
    }
}

static struct blit_axis blit_start(int offset, int src, int dst, int flip, int back)
{
    if (flip)
        offset = dst - 1 - offset;
    int reverse = flip != back;
    if (src == dst)
        return (struct blit_axis){ offset, reverse ? -1 : 1, 0, 0 };

    u32 rem = 0;
    int pos = offset ? (int)scale_div(offset, src, dst, &rem) : 0;
    int stride = reverse ? -src : src;
    int step = stride / dst, delta = stride % dst;
    /* Round a negative step down so both directions use the same carry. */
    if (delta < 0) {
        step--;
        delta += dst;
    }
    return (struct blit_axis){ pos, step, rem, (u32)delta };
}

/* StretchBlt involving a 16-bit bitmap on Windows 98, and at 8 and 24 bits
 * within one bitmap. When
 * both extents differ by at most one, GDI copies and drops or repeats
 * the last pixel. Otherwise X and Y round opposite ways at a boundary.
 * Keep the phase of the full rectangle when starting at a clipped edge. */
static struct blit_axis stretch_axis16(int offset, int src, int dst, int horizontal, int simple)
{
    struct blit_axis a = blit_start(offset, src, dst, 0, 0);
    if (src == dst)
        return a;
    int bias;
    if (simple)
        bias = src < dst ? src - 1 : 0;
    else if (src < dst)
        bias = imax(0, src / 2 - horizontal);
    else
        bias = imin(src - 1, src - dst / 2 - !horizontal);
    a.rem += bias;
    a.pos += a.rem / (u32)dst;
    a.rem %= (u32)dst;
    return a;
}

/* In a reduction each sample ends a group. The distance from the
 * previous endpoint is the integer step plus the carry into this one.
 * An expanded pixel always has a single source. */
static inline int sample_count(const struct blit_axis *a)
{
    return imax(1, a->step + (a->rem < a->delta));
}

/* Pixel transfers can use bits outside COLORREF. Keep the fourth byte
 * of a 32-bit DIB until conversion and the raster operation are done. */
static inline u32 transfer_pixel(const u8 *p, int x, int bpp)
{
    if (bpp == 8)
        return p[x];
    if (bpp == 16)
        return ((const u16 *)p)[x];
    if (bpp == 32)
        return ((const u32 *)p)[x];
    p += x * 3;
    return p[0] | p[1] << 8 | p[2] << 16;
}

static u32 combine16(struct surf *src, int x, int y, int w, int h, int mode)
{
    int left = imax(0, x - w + 1), top = imax(0, y - h + 1);
    u32 v = mode == BLACKONWHITE ? ~0u : 0;
    for (int j = top; j <= y; j++) {
        const u8 *p = row(src, j);
        if (mode == BLACKONWHITE) {
            for (int i = left; i <= x; i++) v &= transfer_pixel(p, i, src->bpp);
        } else {
            for (int i = left; i <= x; i++) v |= transfer_pixel(p, i, src->bpp);
        }
    }
    return v;
}

enum {
    MIRROR_X = 1, MIRROR_Y = 2,
    COPY_EDGES = 4, PACKED_COPY = 8,
    SHARED_DIB = 16, LOWER_CLIPS_FIRST = 32,
    APART = 64                  /* source and destination have no memory in common */
};

/* A group ends at the sampled pixel, except that reflection makes
 * the sampled column the left edge. Reject incomplete reflected or
 * in-place groups before reading them. */
static int group16(struct surf *src, int x, int y, int w, int h, int mirror,
                   int same, int mode, u32 *value)
{
    if (mirror & MIRROR_X) {
        if (w > src->w - x)
            return 0;
        x += w - 1;
    }
    if ((same || mirror) && (x < w - 1 || y < h - 1))
        return 0;
    *value = combine16(src, x, y, w, h, mode);
    return 1;
}

/* A raster stretch to 32 bpp carries colour from the preceding sample
 * across rows and holes. Reconstruct just the pixel before this span
 * in the full logical rectangle, without reading the destination. */
static u32 previous_rgb16(struct surf *src, int sx, int sy, int sw, int sh,
                          int dw, int dh, int x, int y, int mirror, int mode)
{
    if (!x) {
        if (!y)
            return 0;
        x = dw;
        y--;
    }
    struct blit_axis u = stretch_axis16(x - 1, sw, dw, 1, 0);
    struct blit_axis v = stretch_axis16(mirror & MIRROR_Y ? dh - 1 - y : y, sh, dh, 0, 0);
    int xx = sx + (mirror & MIRROR_X ? sw - 1 - u.pos : u.pos), yy = sy + v.pos;
    if ((u32)xx >= (u32)src->w || (u32)yy >= (u32)src->h)
        return 0;
    u32 pixel;
    if (mode) {
        if (!group16(src, xx, yy, sample_count(&u), sample_count(&v), mirror, 0, mode, &pixel))
            return 0;
    } else {
        pixel = ((const u16 *)row(src, yy))[xx];
    }
    return blt_rgb16(src, pixel);
}

/* Unscaled conversions between 32-bit RGB and RGB555 map the spare
 * bit to bit 24 in either direction. Raster stretches use colour
 * bits only. Conversion precedes the raster operation. */
static u32 convert16(struct surf *src, struct surf *dst, u32 value, int simple)
{
    if (src->bpp != 16) {
        u32 red = (value >> 8) & 0xF800, blue = (value >> 3) & 31;
        if (dst->gmask == 0x7E0)
            return red | ((value >> 5) & 0x7E0) | blue;
        u32 spare = simple ? (value >> 9) & 0x8000 : 0;
        return spare | (red >> 1) | ((value >> 6) & 0x3E0) | blue;
    }
    if (dst->bpp != 16) {
        u32 spare = simple && src->gmask == 0x3E0 ? (value & 0x8000) << 9 : 0;
        return spare | blt_rgb16(src, value);
    }
    /* On conversion to RGB565 a raster stretch repeats the old low
     * green bit. A row copy leaves the new bit clear. */
    return src->gmask == 0x7E0 ? cells_16(value, 1) : wide_green(value & 0xFFFF, !simple);
}

/* the source pixels of a row that is made larger, converted, or the rows
 * that a reduction joins, or a row that was converted last */
static u32 stretch_from[8192 / 4 + 2];

/* n packed pixels of a scaled row, converted (convert16, or as c says) */
static void convert_run16(const struct blit_conv *c, struct surf *src, struct surf *dst, u8 *q, const u8 *p, int n, int simple)
{
    if (c)
        conv_run(c, q, p, n);
    else                                /* pair16 */
        blt_row(dst, q, src, p, n, simple);
}

/* The source columns lo..hi that the groups of n reduced pixels take, u the
 * first one's: each group starts where the last one ended. 0: one reaches
 * over the edge, or they are too many */
static int group_span16(const struct surf *src, int sx, int sw, int dw, const struct blit_axis *u, int n, int mirror, int *lo, int *hi)
{
    int first = u->pos - sample_count(u) + 1, end = axis_at(u, n - 1, (u32)dw) + 1;
    *lo = mirror ? sx + sw - end : sx + first;
    *hi = mirror ? sx + sw - first : sx + end;
    return *lo >= 0 && *hi <= src->w && (*hi - *lo) * (src->bpp / 8) <= (int)sizeof stretch_from - 4;
}

/* a pixel of bypp bytes in a dword, with whatever comes after it */
static inline __attribute__((always_inline)) u32 group_load(const u8 *p, const int bypp)
{
    return bypp == 1 ? *p : bypp == 2 ? *(const u16 *)p : *(const dword_ *)p;
}

/* Reduced pixels, k of them: each one the bits that all pixels of its group
 * have (flip: 0) or any (~0): the others are those that all lack. at: the group's last pixel, first: its first one, both in
 * stretch_from, which has room for the byte read behind a pixel of 24 bits. */
struct groups { const u8 *at, *first; struct ramp r; };
static __attribute__((noinline)) void group_pixels(struct groups *o, u8 *q, int k, const int by, u32 flip)
{
    const u8 *end = o->at, *p = o->first;
    u32 f = o->r.frac;
    const int step = o->r.step * by;
#define GROUPS(by, bypp, put)                           \
    do {                                                \
        u32 v = group_load(end, bypp) ^ flip;           \
        while (p != end) {                              \
            v &= group_load(p, bypp) ^ flip;            \
            p += by;                                    \
        }                                               \
        v ^= flip;                                      \
        put;                                            \
        q += bypp;                                      \
        p += by;                                        \
        end += step;                                    \
        if (__builtin_add_overflow(f, o->r.delta, &f))  \
            end += by;                                  \
    } while (--k)
#define PUT3 *(u16 *)q = (u16)v, q[2] = (u8)(v >> 16)
    switch (by) {
    case 1: GROUPS(1, 1, *q = (u8)v); break;
    case -1: GROUPS(-1, 1, *q = (u8)v); break;
    case 2: GROUPS(2, 2, *(u16 *)q = (u16)v); break;
    case -2: GROUPS(-2, 2, *(u16 *)q = (u16)v); break;
    case 3: GROUPS(3, 3, PUT3); break;
    case -3: GROUPS(-3, 3, PUT3); break;
    case 4: GROUPS(4, 4, *(u32 *)q = v); break;
    default: GROUPS(-4, 4, *(u32 *)q = v); break;
    }
#undef PUT3
#undef GROUPS
    o->at = end;
    o->first = p;
    o->r.frac = f;
}

/* The rows of src down to yy, h of them, joined into stretch_from: the
 * columns lo..hi */
static void join_rows(struct surf *src, int yy, int h, int lo, int hi, int join)
{
    int from = src->bpp / 8, bytes = (hi - lo) * from, whole = bytes / 4, y = imax(0, yy - h + 1);
    const dword_ *a = (const dword_ *)(row(src, yy) + lo * from);
    if (y == yy) {
        memcpy(stretch_from, a, (unsigned)bytes);
        return;
    }
    for (; y < yy; y++, a = (const dword_ *)stretch_from) {
        const dword_ *b = (const dword_ *)(row(src, y) + lo * from);
        /* the last dword by bytes: the row may be the bitmap's last one */
        u32 u = 0, v = 0;
        memcpy(&u, a + whole, (unsigned)(bytes & 3));
        memcpy(&v, b + whole, (unsigned)(bytes & 3));
        if (join == JOIN_AND) {
            _Pragma("GCC unroll 4")
            for (int i = 0; i < whole; i++)
                stretch_from[i] = a[i] & b[i];
            stretch_from[whole] = u & v;
        } else {
            _Pragma("GCC unroll 4")
            for (int i = 0; i < whole; i++)
                stretch_from[i] = a[i] | b[i];
            stretch_from[whole] = u | v;
        }
    }
}

/* How the rows of one picture are made, all in the same way: pixels are
 * taken (spec) by code or by loops and converted, before that where the
 * picture gets larger, after it or by the code itself where it gets smaller. */
struct stretch_rows {
    struct row_spec spec;
    const u8 *code;             /* NULL: loops */
    const struct blit_conv *c;  /* convert_run16's */
    const u32 *table;           /* by the index of an 8-bit source, NULL: none */
    int before, after;          /* when they are converted, if not by the code */
    int low, count;             /* before: these columns of the source */
    int base;                   /* the bytes from the source's row to column 0 of spec */
    int lo, hi;                 /* join_rows's */
    u32 mask;
};

static void stretch_convert(const struct stretch_rows *w, struct surf *src, struct surf *dst, u32 *to, const u8 *p, int n, int simple)
{
    u8 *q = (u8 *)to;
    if (!w->table) {
        convert_run16(w->c, src, dst, q, p, n, simple);
    } else if (dst->bpp == 8) {
        map_row(q, p, n, w->table);
    } else if (dst->bpp != 24) {
        map_row_wide(q, dst->bpp, p, n, w->table);
    } else {
        _Pragma("GCC unroll 4")
        for (int i = 0; i < n; i++, q += 3)
            *(dword_ *)q = w->table[p[i]];
    }
}

/* n pixels to q (align: of its address), from u's column on, of about so
 * many rows. lead times the column first comes before those. convert: they
 * are not dst's yet. join: groups of columns are joined where there are fewer. */
static void stretch_plan(struct stretch_rows *w, struct surf *src, struct surf *dst, int n, int first, int lead, struct blit_axis u,
                         int sx, int sw, int dw, int mirror, int join, int convert, int align, int rows)
{
    int from = src->bpp / 8, bypp = dst->bpp / 8;
    struct row_spec *s = &w->spec;
    memset(s, 0, sizeof *s);
    w->before = w->after = 0;
    w->base = (sx - (join ? w->lo : 0)) * from;
    s->by = from;
    if (join && sw > dw) {
        s->join = join;
        s->begin = u.pos - sample_count(&u) + 1;
        if (mirror) {
            s->by = -from;
            w->base += (sw - 1) * from;
        }
        lead = 0;
    } else {
        lead = imin(lead, n);
        if (join || (lead == 1 && first == u.pos))
            lead = 0;                   /* the first pixel is like the others */
        else
            blit_advance(&u, (u32)dw);
        if (mirror) {
            first = sw - 1 - first;
            u = axis_mirror(&u, sw - 1, (u32)dw);
        }
        if (convert && sw < dw) {
            int last = n > lead ? axis_at(&u, n - lead - 1, (u32)dw) : u.pos, next = n > lead ? u.pos : first;
            if (n == lead)
                last = first;
            if (!lead)
                first = next;
            w->low = imin(first, imin(next, last));
            w->count = imax(first, imax(next, last)) + 1 - w->low;
            w->before = 1;
            s->by = from = bypp;
        }
    }
    s->n = n;
    s->lead = lead;
    s->first = lead ? first : 0;
    s->r = ramp_of(&u, (u32)dw);
    s->from = from;
    s->to = bypp;
    s->align = align;
    int own = !convert || w->before || w->table || (from >= 3 && bypp >= 3);
    if (own && convert && !w->before)
        s->table = w->table != NULL;
    if (!own) {
        s->to = from;
        s->align = 0;
    }
    w->after = !own;
    w->code = row_find(s, rows);
    if (!w->code && convert && !w->before) {
        s->to = from;
        s->table = 0;
        w->after = 1;
    }
}

/* the pixels of w at p, that of column 0, to q */
static void stretch_take(const struct stretch_rows *w, u8 *q, const u8 *p)
{
    const struct row_spec *s = &w->spec;
    if (w->code) {
        row_run(w->code, q, p, w->table);
        return;
    }
    if (s->join) {
        struct groups g = { p + s->r.pos * s->by, p + s->begin * s->by, s->r };
        group_pixels(&g, q, s->n, s->by, s->join == JOIN_OR ? ~0u : 0);
        return;
    }
    struct ramp r = s->r;
    for (int i = 0; i < s->lead; i++, q += s->from)
        memcpy(q, p + s->first * s->from, (unsigned)s->from);
    scale_row(q, p, s->n - s->lead, s->from, &r);
}

/* column 0 of w's row yy (joined: with those before it, h of them) */
static const u8 *stretch_source(const struct stretch_rows *w, struct surf *src, int yy, int joined, int h)
{
    if (!joined)
        return row(src, yy) + w->base;
    if (h == 1 && w->code && !on_chip(src))
        return row(src, yy) + w->lo * (src->bpp / 8) + w->base;
    join_rows(src, yy, h, w->lo, w->hi, joined);
    return (const u8 *)stretch_from + w->base;
}

/* a row of the picture. The answer is where it is: stretch_line or
 * stretch_from. */
static const u32 *stretch_make(const struct stretch_rows *w, struct surf *src, struct surf *dst, int yy, int joined, int h, int simple)
{
    const u8 *p = stretch_source(w, src, yy, joined, h);
    if (w->before) {
        int from = src->bpp / 8, bypp = dst->bpp / 8;
        p += w->low * from;
        if (joined && p >= (const u8 *)stretch_from && p < (const u8 *)stretch_from + sizeof stretch_from)
            p = memcpy(stretch_line, p, (unsigned)(w->count * from));   /* out of the way */
        stretch_convert(w, src, dst, stretch_from, p, w->count, simple);
        p = (const u8 *)stretch_from - w->low * bypp;
    }
    u32 *line = (u32 *)((u8 *)stretch_line + w->spec.align);    /* 0, or the code alone makes it */
    stretch_take(w, (u8 *)line, p);
    if (w->after)
        stretch_convert(w, src, dst, line = stretch_from, (const u8 *)stretch_line, w->spec.n, simple);
    if (w->mask == 0x7FFF)
        for (int i = 0; i < (w->spec.n + 1) / 2; i++)
            line[i] &= 0x7FFF7FFF;
    return line;
}

/* the n pixels of line, stretch_line or stretch_from, to (x, y). spare: the bits of
 * the fourth byte of 32 that the operation works on too, the others are 0 then */
static void stretch_put(struct dc *dd, int x, int y, int n, const u32 *line, const struct rop *rop, const struct brush_fill *f, u32 spare)
{
    int bypp = dd->s->bpp / 8, most = PACKED / bypp;
    const u32 mask = bypp == 4 ? 0xFFFFFF | spare : ~0u;
    u8 *q = row(dd->s, y) + x * bypp;
    const u8 *s = (const u8 *)line;
    u32 brush[PACKED / 4];
    if (rop->code == 0xCC) {
        memcpy(q, s, (unsigned)(n * bypp));
        return;
    }
    if (!f && fast_rop(rop->code)) {
        same_row(q, s, n * bypp, rop->code, mask);
        return;
    }
    const struct mix *m = spare ? NULL : mix_line(dd, f, rop, y, bypp, n * bypp);
    if (m) {
        mix_row(q, s, x, n, bypp, m);
        return;
    }
    for (int off = 0; off < n; off += most) {
        int k = imin(n - off, most);
        if (f)
            brush_pack(dd, f, x + off, y, k, bypp, (u8 *)brush);
        rop_bytes(q + off * bypp, f ? (u8 *)brush : s + off * bypp, s + off * bypp, k * bypp, rop, mask);
    }
}

/* the source row and the columns that line has */
struct made { int y, left, right; const u32 *line; };

/* the first column of a packed SRCCOPY that is made smaller: by the
 * vertical rounding rule */
static int packed_first(int sw, int dw) { return (sw - 1 - dw / 2) / dw; }

/* The columns of clip whose pixels src has; the others stay as they are */
static void clip_source(RECT *clip, const struct surf *src, int dx, int dw, int sx, int sw, int mirror, int simple, int direct)
{
    struct blit_axis u = stretch_axis16(clip->left - dx, sw, dw, 1, simple);
    int from = clip->right, to = clip->right;
    for (int x = clip->left; x < clip->right; x++, blit_advance(&u, (u32)dw)) {
        int col = direct && x == dx && sw > dw ? packed_first(sw, dw) : u.pos;
        if ((u32)(sx + (mirror ? sw - 1 - col : col)) < (u32)src->w) {
            from = imin(from, x);
        } else if (from < x) {
            to = x;
            break;
        }
    }
    clip->left = from;
    clip->right = to;
}

/* the same len bytes to q and the k - 1 rows after it (dp: to the next); the
 * row behind them */
static inline __attribute__((always_inline)) u8 *put_rows(u8 *q, int dp, const void *line, int len, int k)
{
    do {
        void *a = q;
        const void *b = line;
        unsigned n = (unsigned)len >> 2;
        __asm__ volatile("rep movsl" : "+D"(a), "+S"(b), "+c"(n) : : "memory");
        if (len & 3) {
            n = (unsigned)len & 3;
            __asm__ volatile("rep movsb" : "+D"(a), "+S"(b), "+c"(n) : : "memory");
        }
        q += dp;
    } while (--k);
    return q;
}

/* where the rows of a stretch go: to (x, y), width pixels each, and on to y + dir */
struct stretch_to {
    struct dc *dd;
    int x, y, dir, width;
    const struct rop *rop;
    const struct brush_fill *brush;
    int into;                   /* a row that is there once is made there at once */
};

/* n rows, whose source rows v goes through: all of them exist */
static __attribute__((noinline)) void stretch_all(const struct stretch_rows *w, struct surf *src, struct stretch_to *t, int n,
                                                  int sy, struct blit_axis v, int dh, int joined, int simple)
{
    struct surf *dst = t->dd->s;
    u8 *q = row(dst, t->y) + t->x * (dst->bpp / 8), *line = (u8 *)stretch_line + w->spec.align;
    const int sp = src->pitch, step = v.step * sp, dp = t->dir * dst->pitch, into = t->into;
    const u32 delta = v.delta;
    const int len = t->width * (dst->bpp / 8), copy = t->rop->code == 0xCC;
    int y = t->y;
    if (!joined && w->code && !w->before && !w->after && w->mask != 0x7FFF) {
        const u8 *p = row(src, sy + v.pos) + w->base, *code = w->code;
        const u32 *table = w->table;
        u32 rem = v.rem;
        /* A pixel of 32 bits is a load and a store at most: a row that comes
         * two or three times is made as often sooner than it is copied. */
        const int direct = !into ? 0 : dst->bpp == 32 ? 3 : 1;
        while (n > 0 && into && step) {     /* none is there twice */
            row_run(code, q, p, table);
            q += dp;
            p += step;
            n--;
            if ((rem += delta) >= (u32)dh) {
                rem -= (u32)dh;
                p += sp;
            }
        }
        if (copy && !step && 2 * delta == (u32)dh && rem < delta)
            for (; n >= 2; n -= 2, p += sp) {   /* every row twice: nothing to work out */
                row_run(code, direct > 1 ? q : line, p, table);
                if (direct > 1) {
                    row_run(code, q + dp, p, table);
                    q += 2 * dp;
                } else {
                    q = put_rows(q, dp, line, len, 2);
                }
            }
        while (n > 0) {
            const u8 *now = p;
            int k = 0;
            do {                        /* as many rows as are alike */
                k++;
                p += step;
                rem += delta;
                if (rem >= (u32)dh) {
                    rem -= (u32)dh;
                    p += sp;
                }
            } while (p == now && k < n);
            n -= k;
            if (k <= direct) {
                do {
                    row_run(code, q, now, table);
                    q += dp;
                } while (--k);
                continue;
            }
            row_run(code, line, now, table);
            if (copy) {
                q = put_rows(q, dp, line, len, k);
                continue;
            }
            for (; k > 0; k--, y += t->dir)
                stretch_put(t->dd, t->x, y, t->width, (u32 *)line, t->rop, t->brush, 0);
        }
        return;
    }
    for (int k; n > 0; n -= k) {
        int yy = sy + v.pos, h = joined ? sample_count(&v) : 1;
        k = 0;
        do {
            k++;
            blit_advance(&v, (u32)dh);
        } while (k < n && sy + v.pos == yy);
        if (into && k == 1) {
            row_run(w->code, q, stretch_source(w, src, yy, joined, h), w->table);
            q += dp;
            continue;
        }
        const u32 *made = stretch_make(w, src, dst, yy, joined, h, simple);
        if (copy)
            q = put_rows(q, dp, made, len, k);
        else
            for (int i = 0; i < k; i++, y += t->dir)
                stretch_put(t->dd, t->x, y, t->width, made, t->rop, t->brush, 0);
    }
}

/* An unscaled copy with a conversion (convert_run16), of two
 * surfaces that have no memory in common */
static void convert_rect(struct dc *dd, const RECT *clip, int dx, int dy, struct surf *src, int sx, int sy, const struct rop *rop,
                         const struct brush_fill *f)
{
    struct surf *dst = dd->s;
    int from = src->bpp / 8, to = dst->bpp / 8, most = STRETCH_BYTES / 4;
    int left = imax(clip->left, dx - sx), n = imin(clip->right, dx - sx + src->w) - left;
    int y = imax(clip->top, dy - sy), bottom = imin(clip->bottom, dy - sy + src->h);
    if (n <= 0)
        return;
    for (; y < bottom; y++) {
        const u8 *p = row(src, sy + y - dy) + (sx + left - dx) * from;
        if (rop->code == 0xCC) {
            convert_run16(NULL, src, dst, row(dst, y) + left * to, p, n, 1);
            continue;
        }
        for (int i = 0, k; i < n; i += k) {
            k = imin(n - i, most);
            convert_run16(NULL, src, dst, (u8 *)stretch_line, p + i * from, k, 1);
            stretch_put(dd, left + i, y, k, stretch_line, rop, f, ~0u);
        }
    }
}

/* A stretch from 16 bits to 32: the fourth byte of a pixel is red or green of
 * the pixel before it (previous_rgb16, docs/cleanroom/ati-base.md), which for the first one
 * is not in the clip. mode: how pixels are joined, 0: not. u and v: the first
 * column and row. 0: a pixel or a row is missing. */
static int stretch_carry(struct dc *dd, const RECT *clip, int dx, int dy, int dw, int dh, struct surf *src, int sx, int sy, int sw, int sh,
                         const struct rop *rop, const struct brush_fill *f, int mirror, int mode, struct stretch_rows *w,
                         struct blit_axis u, struct blit_axis v)
{
    int n = clip->right - clip->left, rows = clip->bottom - clip->top, x = clip->left - dx, flip = mirror & MIRROR_X;
    int joined = !mode ? JOIN_NONE : mode == BLACKONWHITE ? JOIN_AND : JOIN_OR, last = -1;
    if (n <= 0 || rows <= 0)
        return 1;
    if (mode && !group_span16(src, sx, sw, dw, &u, n, flip, &w->lo, &w->hi))
        return 0;
    if (sy + v.pos < (mode && mirror ? sample_count(&v) - 1 : 0) || sy + axis_at(&v, rows - 1, (u32)dh) >= src->h)
        return 0;
    w->c = NULL;
    w->table = NULL;
    w->mask = ~0u;
    stretch_plan(w, src, src, n, u.pos, 1, u, sx, sw, dw, flip, joined, 0, 0, imin(imin(sh, dh), dd->eff.box.bottom - dd->eff.box.top));
    for (int i = 0; i < rows; i++, blit_advance(&v, (u32)dh)) {
        int y = mirror & MIRROR_Y ? clip->bottom - 1 - i : clip->top + i, yy = sy + v.pos;
        if (yy != last) {
            const u32 *line = stretch_make(w, src, src, yy, joined, mode ? sample_count(&v) : 1, 0);
            blt_row(dd->s, (u8 *)stretch_from, src, (const u8 *)line, n, 0);
            u32 before = stretch_from[0];
            for (int k = 1; k < n; k++) {
                u32 now = stretch_from[k];
                stretch_from[k] = now | (before << ((x + k) & 1 ? 8 : 16) & 0xFF000000);
                before = now;
            }
            last = yy;
        }
        u32 before = previous_rgb16(src, sx, sy, sw, sh, dw, dh, x, y - dy, mirror, mode);
        stretch_from[0] = (stretch_from[0] & 0xFFFFFF) | (before << (x & 1 ? 8 : 16) & 0xFF000000);
        stretch_put(dd, clip->left, y, n, stretch_from, rop, f, ~0u);
    }
    return 1;
}

/* map: by the index of an 8-bit source, NULL: none. c: how pixels are
 * converted, NULL: as SE does between 16 bits and others (convert16) */
static void stretch16(struct dc *dd, RECT *clip, int dx, int dy, int dw, int dh,
                      struct surf *src, int sx, int sy, int sw, int sh,
                      u32 code, const struct brush_fill *brush, int same, int flags, const u32 *map, const struct blit_conv *c, struct made *made)
{
    int from = src->bpp / 8;
    if ((clip->right - clip->left) * from > STRETCH_BYTES && dd->s->bpp < src->bpp) {
        RECT half = *clip;              /* it would not fit into stretch_from */
        half.right = clip->left = ((clip->left + clip->right) / 2 + 1) & ~1;
        stretch16(dd, &half, dx, dy, dw, dh, src, sx, sy, sw, sh, code, brush, same, flags, map, c, made);
        stretch16(dd, clip, dx, dy, dw, dh, src, sx, sy, sw, sh, code, brush, same, flags, map, c, made);
        return;
    }
    struct rop rop;
    rop.code = code;
    if (code != 0xCC)
        rop_set(&rop, code);
    int mirror = flags & (MIRROR_X | MIRROR_Y);
    int simple = flags & COPY_EDGES, direct = flags & PACKED_COPY;
    if (simple && !c && !map && dw == sw && dh == sh && (flags & APART) && src->gmask != dd->s->gmask) {
        convert_rect(dd, clip, dx, dy, src, sx, sy, &rop, brush);
        return;
    }
    int combine = !simple && !direct && (sw > dw || sh > dh) &&
                  (dd->stretch == BLACKONWHITE || dd->stretch == WHITEONBLACK);
    int convert = c ? !c->raw : src->gmask != dd->s->gmask;
    int carry = dd->s->bpp == 32 && src->bpp == 16 && !simple;
    u32 mask = src->bpp != 16 || simple || direct || src->gmask == 0x7E0 ? 0xFFFF : 0x7FFF;
    /* SE reads what lies beside the bitmap; we do not */
    int fits = sx >= 0 && sx + sw <= src->w;
    if (!fits && !combine && !(direct && dd->s->bpp == 16)) {
        clip_source(clip, src, dx, dw, sx, sw, mirror & MIRROR_X, simple, direct);
        if (clip->left >= clip->right)
            return;
        fits = 1;
    }
    struct blit_axis start = stretch_axis16(clip->left - dx, sw, dw, 1, simple);
    /* SE reverses the destination rows before sampling, but reverses
     * the source columns after sampling. Keep both accumulators forward
     * so the reduction groups still end at the same relative samples. */
    int up = mirror & MIRROR_Y;
    int top = up ? dy + dh - clip->bottom : clip->top - dy;
    struct blit_axis v = stretch_axis16(top, sh, dh, 0, simple);
    /* A packed SRCCOPY starts with the vertical rounding rule in the
     * first column. At an odd visible X it emits its first word twice. */
    int first = start.pos;
    if (direct && clip->left == dx && sw > dw)
        first = packed_first(sw, dw);
    int repeat = direct && (clip->left & 1) && dd->s->bpp == 16;
    /* A row is made once and drawn as often as it repeats, a pixel is
     * converted once. With same the source is a copy or lies apart. */
    int bypp = dd->s->bpp / 8;
    int whole = (code == 0xCC || dd->s->bpp != 32 || src->bpp != 16) && !(flags & SHARED_DIB) && !carry &&
                fits && (u32)dw < AXIS_MOST && (clip->right - clip->left) * bypp <= STRETCH_BYTES;
    /* not even scaled (32 bits have a spare byte to look after) */
    int plain = whole && code == 0xCC && convert && dw == sw && dh == sh && !mirror &&
                (dd->s->bpp == 24 || (dd->s->bpp == 16 && src->bpp == 24));
    struct stretch_rows w;
    w.lo = w.hi = 0;
    if (carry && fits && (flags & APART) && (u32)dw < AXIS_MOST && (clip->right - clip->left) * bypp <= STRETCH_BYTES &&
        stretch_carry(dd, clip, dx, dy, dw, dh, src, sx, sy, sw, sh, &rop, brush, mirror, combine ? dd->stretch : 0, &w, start, v))
        return;
    if (whole && combine)
        whole = group_span16(src, sx, sw, dw, &start, clip->right - clip->left, mirror & MIRROR_X, &w.lo, &w.hi);
    int into = 0;
    int joined = !combine ? JOIN_NONE : dd->stretch == BLACKONWHITE ? JOIN_AND : JOIN_OR;
    if (whole && !plain) {
        int n = clip->right - clip->left;
        w.c = c;
        w.table = map ? map : c ? c->map : NULL;
        w.mask = convert ? ~0u : mask;
        /* Rows that are not drawn twice go where they belong at once, if
         * what is read does not come from there or from video memory. */
        into = code == 0xCC && (flags & APART) && !on_chip(src) && w.mask != 0x7FFF && bypp != 3 && !(dd->s->pitch & 3);
#ifdef __i686__
        into = into && bypp == 4;       /* its code writes single pixels */
#endif
        stretch_plan(&w, src, dd->s, n, first, 1 + repeat, start, sx, sw, dw, mirror & MIRROR_X, joined, convert || map,
                     into ? (int)((u32)(row(dd->s, 0) + clip->left * bypp) & 3) : 0, imin(imin(sh, dh), dd->eff.box.bottom - dd->eff.box.top));
        into = into && w.code && !w.before && !w.after;
        if (!into)
            w.spec.align = 0;
    }
    /* all rows are there */
    if (whole && !plain && clip->top < clip->bottom) {
        int n = clip->bottom - clip->top, last = sy + axis_at(&v, n - 1, (u32)dh);
        int before = joined && (same || mirror) ? sample_count(&v) - 1 : 0;     /* group16 */
        if (sy + v.pos >= before && last < src->h) {
            struct stretch_to t = { dd, clip->left, up ? clip->bottom - 1 : clip->top, up ? -1 : 1, clip->right - clip->left, &rop, brush, into };
            stretch_all(&w, src, &t, n, sy, v, dh, joined, simple);
            return;
        }
    }
    if (made->left != clip->left || made->right != clip->right)
        *made = (struct made){ -1, clip->left, clip->right, NULL };
    for (int i = 0; i < clip->bottom - clip->top; i++, blit_advance(&v, dh)) {
        int y = up ? clip->bottom - 1 - i : clip->top + i;
        int yy = sy + v.pos;
        if ((u32)yy >= (u32)src->h)
            continue;
        const u8 *s = row(src, yy);
        u8 *d = row(dd->s, y);
        struct blit_axis u = start;
        if (plain && direct_row(dd->s, d + clip->left * bypp, src, s + (sx + clip->left - dx) * (src->bpp / 8), clip->right - clip->left))
            continue;
        if (plain) {
            for (int x = clip->left, k; x < clip->right; x += k) {
                u32 v[ROW_CHUNK];
                k = imin(clip->right - x, ROW_CHUNK);
                src_pixels(src, yy, sx + x - dx, k, NULL, v);
                conv_pixels(dd->s, src, 1, v, k);
                px_row_put(dd->s, y, x, k, v);
            }
            continue;
        }
        if (whole) {
            int n = clip->right - clip->left;
            int h = combine ? sample_count(&v) : 1;
            if (combine && (same || mirror) && yy < h - 1)
                continue;               /* group16 */
            if (into) {
                row_run(w.code, d + clip->left * bypp, stretch_source(&w, src, yy, joined, h), w.table);
                continue;
            }
            if (made->y != yy) {
                made->line = stretch_make(&w, src, dd->s, yy, joined, h, simple);
            }
            made->y = yy;
            stretch_put(dd, clip->left, y, n, made->line, &rop, brush, 0);
            continue;
        }
        int paired = (flags & SHARED_DIB) && s == d;
        u16 even = 0;
        u32 prev = carry ? previous_rgb16(src, sx, sy, sw, sh, dw, dh, clip->left - dx,
                                          y - dy, mirror, combine ? dd->stretch : 0) : 0;
        for (int x = clip->left; x < clip->right; x++) {
            /* On a shared scan line SE reads an aligned pair before
             * writing either word. Only the second read can see a word
             * we just replaced, and only if it selects the first one. */
            if (paired && !(x & 1))
                even = ((u16 *)d)[x];
            int leading = x - clip->left <= repeat;
            if (!leading)
                blit_advance(&u, dw);
            int col = leading ? first : u.pos;
            int xx = sx + (mirror & MIRROR_X ? sw - 1 - col : col);
            if ((u32)xx >= (u32)src->w)
                continue;
            u32 value;
            if (combine) {
                if (!group16(src, xx, yy, sample_count(&u), sample_count(&v),
                             mirror, same, dd->stretch, &value))
                    continue;
            } else {
                value = paired && (x & 1) && x > clip->left && xx == x - 1 ?
                        even : transfer_pixel(s, xx, src->bpp);
            }
            value = c && !map ? blit_value(c, value) : convert ? convert16(src, dd->s, value, simple) : map ? map[value] : value & mask;
            if (carry) {
                /* Within each pair SE carries green then red from the
                 * previous converted pixel, before the raster op. */
                value |= (prev << (((x - dx) & 1) ? 8 : 16)) & 0xFF000000u;
                prev = value;
            }
            if (code != 0xCC) {
                u32 p = brush ? brush_px(dd, brush, x, y) : 0;
                value = rop_do(&rop, p, value, transfer_pixel(d, x, dd->s->bpp));
            }
            if (dd->s->bpp == 16)
                ((u16 *)d)[x] = (u16)value;
            else
                px_put(dd->s, x, y, value);
        }
    }
}

/* The rows of a picture drawn pixel by pixel come in bands of about this
 * many pixels (some 5 ms on a 486): a turn that is owed waits for the
 * band to end, and all the clip rectangles are done as far. */
#define BAND_PIXELS 1024

/* whether two surfaces have memory in common */
int blit_shared(const struct surf *dst, const struct surf *src)
{
    if (src == dst)
        return 1;
    const u8 *a = dst->bits, *b = src->bits;
    u32 an = (u32)(iabs(dst->pitch) * dst->h), bn = (u32)(iabs(src->pitch) * src->h);
    if (dst->pitch < 0) a += (dst->h - 1) * dst->pitch;
    if (src->pitch < 0) b += (src->h - 1) * src->pitch;
    return a < b + bn && b < a + an;
}

/* Whether a call may stop between its rows: only where no row reads what
 * another one wrote. */
static struct part *part_of(struct part *p, struct surf *dst, struct surf *src)
{
    return p && !blit_shared(dst, src) ? p : NULL;
}

/* The next band of the rows dy..dy+dh: from *top up to the bottom that is
 * returned. The first call starts past the rows that are done already
 * and at the first visible one. */
static int band_first(struct dc *d, int dy, int dh, const struct part *p, int *end)
{
    RECT box;
    box = d->eff.box;
    *end = imin(dy + dh, box.bottom);
    return imax(dy + p->rows, box.top);
}
static int band_next(int top, int end, int dw, int pixels)
{
    int n = imax(1, pixels / dw);
    return end - top > n ? top + n : end;
}
/* the same time in a stretch: a pixel that is repeated costs next to nothing.
 * pixels: BAND_PIXELS, or BAND_LINES for those that stretch_row makes */
#define BAND_LINES 4096
static int stretch_band(int pixels, int dw, int dh, int sw, int sh)
{
    int n = pixels * imin(imax(1, dw / sw), 8);
    return imin(n * imin(imax(1, dh / sh), 8), BAND_ROWS);
}
/* after the rows up to bottom: 1, stop here */
static int band_stop(struct part *p, int dy, int bottom, int end)
{
    if (bottom >= end || !turn_due())
        return 0;
    p->rows = bottom - dy;
    p->more = 1;
    return 1;
}

static inline __attribute__((always_inline)) void blit_over(struct dc *d, int x, int y, int w, int h)
{
    if (!gdi_told(d))
        return;
    RECT r;
    rc_set(&r, imin(x, x + w), imin(y, y + h), imax(x, x + w), imax(y, y + h));
    if (d->bounds & BOUNDS_ON)
        bounds_add(d, &r);
    r.right++;
    r.bottom++;
    gdi_over_picture(d, &r);
}

/* from's rectangles in bands (region.c). A DC's list is that of each visible
 * rectangle after the other: every one's part has its bands in order. 0: no
 * memory. */
static int area_banded(struct area *a, const struct area *from)
{
    struct area run;
    int ok = 1;
    area_init(&run);
    for (int i = 0; ok && i < from->n; i++) {
        const RECT *r = &from->r[i], *next = r + 1;
        ok = area_put(&run, r->left, r->top, r->right, r->bottom);
        if (i + 1 < from->n && (next->top >= r->bottom || (next->top == r->top && next->bottom == r->bottom && next->left >= r->right)))
            continue;
        area_fit(&run);
        ok = ok && (a->n ? area_combine(a, a, &run, RGN_OR) : area_copy(a, &run));
        run.n = 0;
    }
    area_free(&run);
    return ok;
}

/* n rows of len bytes from p to q, dp and sp bytes apart, in the order in
 * which none reads what another one wrote */
static void copy_rows(u8 *q, int dp, const u8 *p, int sp, int n, unsigned len)
{
#define COLUMN(T) for (; n > 0; n--, p += sp, q += dp) *(T *)q = *(const T *)p
    if (len == 1)
        COLUMN(u8);
    else if (len == 2)
        COLUMN(u16);
    else if (len == 4)
        COLUMN(dword_);
    else
        for (; n > 0; n--, p += sp, q += dp)
            memmove(q, p, len);
#undef COLUMN
}

/* A copy on one surface through a region of several rectangles: they go
 * one at a time, each before the ones that are written over what it still
 * has to read. all is in bands from top to bottom, each from left to
 * right, and all move the same way: down, the lowest band goes first, and to
 * the right, the last one of a band. The chip can then copy each. */
static int blit_direct(struct dc *d, const RECT *x, int off_x, int off_y, int up);
static void blit_rects(struct dc *d, int dx, int dy, int dw, int dh, int sx, int sy, DWORD rop, int program)
{
    struct turns t;
    turns_init(&t, d->self, d, program);
    int moved = 0, other = 0;           /* a turn left another visible part: look at that, too; eff is not was */
    struct area was, all;
    area_init(&was);
    area_init(&all);
    if (!area_copy(&was, &d->eff) || !area_banded(&all, &was)) {
        area_free(&was);
        area_free(&all);
        return;
    }
    RECT to, x;
    rc_set(&to, dx, dy, dx + dw, dy + dh);
    int up = dy > sy, back = dx > sx;
    for (int k = up ? all.n - 1 : 0, next; k >= 0 && k < all.n; k = next) {
        int first = k, last = k;        /* its band */
        while (first > 0 && all.r[first - 1].top == all.r[k].top)
            first--;
        while (last < all.n - 1 && all.r[last + 1].top == all.r[k].top)
            last++;
        next = up ? first - 1 : last + 1;
        for (int i = back ? last : first; i >= first && i <= last; i += back ? -1 : 1) {
            if (!rc_and(&x, &all.r[i], &to))
                continue;
            rc_off(&x, t.ox, t.oy);
            int from = 0, n = 1;
            if (moved) {
                from = clip_ordered(d) ? area_first(&was, x.top) : 0;
                for (n = 0; from + n < was.n && !(clip_ordered(d) && was.r[from + n].top >= x.bottom); )
                    n++;
            }
            for (int j = 0; j < n; j++) {
                RECT y = x;
                if (moved && !rc_and(&y, &x, &was.r[from + (up || back ? n - 1 - j : j)]))
                    continue;
                if (rop >> 16 == 0xCC && blit_direct(d, &y, sx - dx, sy - dy, up))
                    continue;
                other = 1;
                area_rect(&d->eff, y.left, y.top, y.right, y.bottom);
                blit(d, dx + t.ox, dy + t.oy, dw, dh, d->s, d, sx + t.ox, sy + t.oy, dw, dh, rop, NULL);
            }
            if (!turns_due(&t))
                continue;
            if (other)
                area_copy(&d->eff, &was);
            other = 0;
            u32 gen = d->eff_gen;
            d = draw_turn(&t) ? t.d : NULL;
            if (!d)
                goto out;
            if (d->eff_gen != gen) {
                moved = 1;
                if (!area_copy(&was, &d->eff))
                    goto out;
            }
        }
    }
    if (other)
        area_copy(&d->eff, &was);       /* there was room for it */
out:
    area_free(&was);
    area_free(&all);
}

/* SRCCOPY of the visible rectangle x from (off_x, off_y) further on the same
 * surface, by the CPU in our memory; 0: let blit do it */
static int blit_direct(struct dc *d, const RECT *x, int off_x, int off_y, int up)
{
    struct surf *s = d->s;
    int bytes = s->bpp / 8;
    if (!bytes || on_chip(s))
        return 0;
    RECT from, all;
    rc_set(&all, 0, 0, s->w, s->h);
    rc_set(&from, x->left + off_x, x->top + off_y, x->right + off_x, x->bottom + off_y);
    if (!rc_and(&from, &from, &all))
        return 1;
    int n = from.bottom - from.top, y = up ? from.bottom - 1 : from.top, by = up ? -s->pitch : s->pitch;
    const u8 *p = row(s, y) + from.left * bytes;
    u8 *q = row(s, y - off_y) + (from.left - off_x) * bytes;
    unsigned len = (unsigned)((from.right - from.left) * bytes);
    copy_rows(q, by, p, by, n, len);
    return 1;
}

/* The pixels x->left.. of a stretched row into stretch_line, each source
 * pixel read and converted once. The answer is how many there are, *skip
 * how many before them lie outside the source (as do all after them). */
static int stretch_row(const struct blit_conv *c, const RECT *x, int sx, int syy, struct blit_axis u, int dw, int *skip)
{
    struct surf *src = c->src;
    int bypp = c->dd->s->bpp / 8, n = x->right - x->left;
    const u8 *p = row(src, syy);
    *skip = 0;
    u.pos += sx;
    for (; n && (u32)u.pos >= (u32)src->w; n--, ++*skip)
        blit_advance(&u, (u32)dw);
    if (!n)
        return 0;
    int last = axis_at(&u, n - 1, (u32)dw);
    if ((u32)last >= (u32)src->w) {
        struct blit_axis e = u;
        for (n = 0; (u32)e.pos < (u32)src->w; n++)
            blit_advance(&e, (u32)dw);
        last = axis_at(&u, n - 1, (u32)dw);
    }
    if ((u32)dw >= AXIS_MOST) {
        int was = -1;
        u32 v = 0;
        for (int i = 0; i < n; i++, blit_advance(&u, (u32)dw)) {
            if (u.pos != was)
                v = blit_value(c, px_get(src, was = u.pos, syy));
            pack_put((u8 *)stretch_line, i, bypp, v);
        }
        return n;
    }
    struct ramp r = ramp_of(&u, (u32)dw);
    if (c->raw) {
        scale_row((u8 *)stretch_line, p, n, bypp, &r);
        u32 mask = src->bpp == 32 ? 0xFFFFFF : src->bpp == 16 ? c->raw_mask & 0xFFFF : ~0u;
        if (src->bpp == 16)
            mask = mask == 0xFFFF ? ~0u : mask * 0x10001u;
        for (int i = 0; mask != ~0u && i < (n * bypp + 3) / 4; i++)
            stretch_line[i] &= mask;
        return n;
    }
    int from = imin(u.pos, last), span = imax(u.pos, last) + 1 - from;
    if (span <= n) {                    /* larger: converted, then scaled */
        if (src->bpp >= 8) {
            conv_run(c, (u8 *)stretch_from, p + from * (src->bpp / 8), span);
        } else {
            for (int i = 0, k; i < span; i += k) {
                u32 v[ROW_CHUNK];
                k = imin(span - i, ROW_CHUNK);
                read_pixels(p, src->bpp, from + i, k, c->map, v);
                pack_row((u8 *)stretch_from, c->dd->s->bpp, i, k, v);
            }
        }
        r.pos -= from;
        scale_row((u8 *)stretch_line, (const u8 *)stretch_from, n, bypp, &r);
        return n;
    }
    for (int i = 0, k; i < n; i += k) {
        u32 some[ROW_CHUNK];
        k = imin(n - i, ROW_CHUNK);
        if (src->bpp >= 8)
            scale_row((u8 *)some, p, k, src->bpp / 8, &r);
        else
            for (int j = 0; j < k; j++, blit_advance(&u, (u32)dw))
                ((u8 *)some)[j] = (u8)px_get(src, u.pos, syy);
        conv_run(c, (u8 *)stretch_line + i * bypp, (const u8 *)some, k);
    }
    return n;
}

/* Unscaled blits onto surfaces in video memory, the screen first of all, by
 * a Windows 98 display driver whose chip draws from there (drvbmp.c). For
 * fewer bytes the CPU is as quick. */
#define DEVICE_BYTES 64

/* The visible part of the blit that comes from pixels src has; how many */
static int blit_seen(struct dc *dd, int dx, int dy, int dw, int dh, struct surf *src, int sx, int sy, RECT *full)
{
    RECT to;
    rc_set(&to, imax(dx, dx - sx), imax(dy, dy - sy), imin(dx + dw, dx - sx + src->w), imin(dy + dh, dy - sy + src->h));
    return rc_and(full, &to, &dd->eff.box) ? (full->right - full->left) * (full->bottom - full->top) : 0;
}

static void blit_device(struct dc *dd, const RECT *full, struct devbmp *b, int ox, int oy, u32 code)
{
    for (int i = 0; i < dd->eff.n; i++) {
        RECT x;
        if (rc_and(&x, full, &dd->eff.r[i]))
            drv_dev_blt(dd->s, b, &x, x.left - ox, x.top - oy, code);
    }
}

/* From the bitmap's copy there; 0: it has none */
static int blit_cached(struct dc *dd, int dx, int dy, int dw, int dh, struct surf *src, int sx, int sy, u32 code)
{
    RECT full;
    int n = blit_seen(dd, dx, dy, dw, dh, src, sx, sy, &full);
    if (n * (src->bpp / 8) < DEVICE_BYTES)
        return 0;
    struct devbmp *b = drv_cached(src, n, code);
    if (!b)
        return 0;
    gdi_chip(dd->s);
    blit_device(dd, &full, b, dx - sx, dy - sy, code);
    return 1;
}

/* Both are there: the screen, or bitmaps for which it paid */
static int blit_chip(struct dc *dd, int dx, int dy, int dw, int dh, struct surf *src, int sx, int sy, u32 code)
{
    RECT full, x;
    if (blit_seen(dd, dx, dy, dw, dh, src, sx, sy, &full) * (src->bpp / 8) < DEVICE_BYTES)
        return 0;
    if (src->is_screen)
        cursor_hide();
    gdi_chip(dd->s);
    for (int i = 0; i < dd->eff.n; i++)
        if (rc_and(&x, &full, &dd->eff.r[i]))
            drv_chip_blt(dd->s, src, &x, x.left - (dx - sx), x.top - (dy - sy), code);
    return 1;
}

/* What an unscaled blit says about where its bitmaps' pixels had better be
 * (drv_weigh). raw: they have the same format. */
static void blit_weigh(struct dc *dd, int dx, int dy, int dw, int dh, struct surf *src, int sx, int sy, u32 code, int raw)
{
    RECT full;
    struct surf *ds = dd->s;
    int n = blit_seen(dd, dx, dy, dw, dh, src, sx, sy, &full) * (ds->bpp / 8), copy = code == 0xCC;
    if (n <= 0)
        return;
    if (!raw) {                         /* the CPU's work */
        drv_weigh(src, -DRV_READ * n, 0);
        drv_weigh(ds, copy ? -DRV_BYTES * n : -DRV_READ * n, 0);
        return;
    }
    if (!ds->is_screen) {               /* memory is copied quicker than the chip copies its own */
        int all = copy && dd->eff.n == 1 && full.right - full.left == ds->w && full.bottom - full.top == ds->h;
        drv_weigh(ds, on_chip(src) && src != ds ? DRV_READ * n : copy ? -n / 2 : 5 * n, all && src != ds);
        if (src->chip && !on_chip(ds))
            drv_weigh(src, -DRV_READ * n, 0);
    } else if (src != ds && !drv_copied(src))
        drv_weigh(src, n / 2, 0);    /* the chip takes its time as well */
}

/* An operation that would read the screen: the source goes to video memory
 * first, a piece at a time, as pixels of the screen's. After begin. */
static int blit_scratch(struct dc *dd, int dx, int dy, int dw, int dh, const struct blit_conv *c, int sx, int sy, u32 code)
{
    RECT full, x;
    int w, h, bypp = dd->s->bpp / 8;
    struct surf *v;
    struct devbmp *b;
    if (blit_seen(dd, dx, dy, dw, dh, c->src, sx, sy, &full) * bypp < DEVICE_BYTES || !(b = drv_scratch(&v, &w, &h)))
        return 0;
    for (x.top = full.top; x.top < full.bottom; x.top = x.bottom) {
        x.bottom = imin(x.top + h, full.bottom);
        for (x.left = full.left; x.left < full.right; x.left = x.right) {
            x.right = imin(x.left + w, full.right);
            drv_sync();
            for (int y = x.top; y < x.bottom; y++) {
                int from = sx + x.left - dx, n = x.right - x.left;
                if (c->raw) {
                    memcpy(row(v, y - x.top), row(c->src, sy + y - dy) + from * bypp, (unsigned)(n * bypp));
                    continue;
                }
                u32 px[ROW_CHUNK];
                for (int i = 0, k; i < n; i += k) {
                    k = imin(n - i, ROW_CHUNK);
                    conv_row(c, sy + y - dy, from + i, k, px);
                    px_row_put(v, y - x.top, i, k, px);
                }
            }
            blit_device(dd, &x, b, x.left, x.top, code);
        }
    }
    return 1;
}

/* n pixels of row sy from sx as the surface's own, packed from q on */
static void gather_row(const struct blit_conv *c, u8 *q, int sy, int sx, int n)
{
    const struct surf *ds = c->dd->s;
    int bypp = ds->bpp / 8;
    const u8 *p = row(c->src, sy);
    if (!c->map && conv_direct(c, q, p + sx * (c->src->bpp / 8), n))
        return;
    if (c->index) {
        index_rows(q, 0, ds->bpp, c->src, p, sx, n, 1, c->map);
        return;
    }
    u32 v[ROW_CHUNK];
    for (int i = 0, k; i < n; i += k) {
        k = imin(n - i, ROW_CHUNK);
        conv_row(c, sy, sx + i, k, v);
        if (bypp == 4)
            for (int j = 0; j < k; j++)
                v[j] &= 0xFFFFFF;
        pack_row(q, ds->bpp, i, k, v);
    }
}

/* Many rectangles in a row: its pixels are made for all of them at once,
 * and each takes its part. The bytes at and len are in the row. */
struct piece { u16 at, len; };
#define PIECES 128
static inline __attribute__((always_inline)) void pieces_put(u8 *q, const u8 *s, const struct piece *p, const struct piece *e, u32 mask,
                                                             const u32 code)
{
    for (; p < e; p++) {
        u32 at = p->at, len = p->len;
        if (len == 1) {
            u8 v = s[at];
            q[at] = code == 0xCC ? v : code == 0x88 ? q[at] & v : code == 0x66 ? q[at] ^ v : q[at] | v;
        } else if (len == 2 && code == 0xCC) {
            *(u16 *)(q + at) = *(const u16 *)(s + at);
        } else if (len == 4 && code == 0xCC) {
            *(dword_ *)(q + at) = *(const dword_ *)(s + at);
        } else if (code == 0xCC) {
            memcpy(q + at, s + at, len);
        } else {
            same_row(q + at, s + at, (int)len, code, mask);
        }
    }
}

/* Of an unscaled blit at (dx, dy) from (sx, sy), dh rows high (fy: upside
 * down), what is in the visible rectangles from r on up to e that have
 * the same rows, clipped to x: how many of them it drew. 0: too few of them, or too
 * far apart. The operations are blit_row's; the surfaces are two. */
static int blit_pieces(const struct blit_conv *c, const RECT *r, const RECT *e, const RECT *x, int dx, int dy, int dh, int fy, int sx, int sy,
                       u32 code)
{
    struct surf *ds = c->dd->s, *src = c->src;
    int bypp = ds->bpp / 8, k = 0, left = imax(x->left, dx - sx), right = imin(x->right, dx - sx + src->w), pixels = 0;
    const int band = r->top;
    struct piece p[PIECES];
    const RECT *q = r;
    if (e - r < 4 || r[3].top != band || c->mono)
        return 0;
    for (; q < e && q->top == band && q->right <= left; q++)
        ;
    int from = q < e ? imax(q->left, left) : left, to = from;
    for (; q < e && q->top == band && k < PIECES; q++) {
        int a = imax(q->left, from), b = imin(q->right, right);
        if (a >= b)
            break;
        if ((b - from) * bypp > STRETCH_BYTES)
            return 0;
        p[k].at = (u16)((a - from) * bypp);
        p[k++].len = (u16)((b - a) * bypp);
        pixels += b - a;
        to = b;
    }
    /* our choice: a piece of its own costs as much as some 16 pixels */
    if (k < 4 || (!c->raw && to - from - pixels > 16 * k))
        return 0;
    for (int y = imax(r->top, x->top); y < imin(r->bottom, x->bottom); y++) {
        int sr = sy + (fy ? dh - 1 - (y - dy) : y - dy);
        if (sr < 0 || sr >= src->h)
            continue;
        const u8 *s = c->raw ? row(src, sr) + (sx + from - dx) * bypp : (u8 *)stretch_line;
        u8 *d = row(ds, y) + from * bypp;
        u32 mask = bypp == 4 ? 0xFFFFFF : ~0u;
        if (!c->raw)
            gather_row(c, (u8 *)stretch_line, sr, sx + from - dx, to - from);
        switch (code) {
        case 0xCC: pieces_put(d, s, p, p + k, mask, 0xCC); break;
        case 0x88: pieces_put(d, s, p, p + k, mask, 0x88); break;
        case 0x66: pieces_put(d, s, p, p + k, mask, 0x66); break;
        default: pieces_put(d, s, p, p + k, mask, 0xEE); break;
        }
    }
    return (int)(q - r);
}

/* src (may be the same surface as dd's) at sx..sx+sw, stretched to dx..dx+dw
 * on dd (all surface coordinates; negative sizes mirror) */
void blit(struct dc *dd, int dx, int dy, int dw, int dh, struct surf *src, struct dc *sdc,
          int sx, int sy, int sw, int sh, DWORD rop, struct part *part)
{
    u32 code = rop >> 16 & 0xFF;
    if (!uses_src(code)) {
        RECT r;
        rc_set(&r, imin(dx, dx + dw), imin(dy, dy + dh), imax(dx, dx + dw), imax(dy, dy + dh));
        brush_rect(dd, &r, dd->brush, rop, part);
        return;
    }
    if (!dw || !dh || !sw || !sh)
        return;
    blit_over(dd, dx, dy, dw, dh);
    int fx = (dw < 0) != (sw < 0), fy = (dh < 0) != (sh < 0);
    if (dw < 0) { dx += dw; dw = -dw; }
    if (dh < 0) { dy += dh; dh = -dh; }
    if (sw < 0) { sx += sw; sw = -sw; }
    if (sh < 0) { sy += sh; sh = -sh; }
    struct surf *ds = dd->s;
    if (src == ds && dd->eff.n > 1 && dw == sw && dh == sh && !fx && !fy) {
        blit_rects(dd, dx, dy, dw, dh, sx, sy, rop, part && sdc == dd);
        return;
    }
    int same_size = dw == sw && dh == sh && !fx && !fy;
    int raw = same_table(src, ds) ||
              (src->bpp == ds->bpp && src->bpp > 8 && src->gmask == ds->gmask);
    if (drv_on && !(src->is_screen && ds->is_screen) && !(part && part->rows))
        blit_weigh(dd, dx, dy, dw, dh, src, sx, sy, code, raw && same_size);
    /* one that has begun in parts goes on so: only SRCCOPY may be done twice */
    if ((drv_on ? drv_can_copy(code) : accel_on && code == 0xCC) && src == ds && on_chip(ds) && same_size &&
        dd->eff.n == 1 && (code == 0xCC || !(part && part->rows))) {
        RECT x, full, there;            /* there: where the source has pixels */
        rc_set(&full, dx, dy, dx + dw, dy + dh);
        rc_set(&there, dx - sx, dy - sy, dx - sx + ds->w, dy - sy + ds->h);
        if (!rc_and(&x, &dd->eff.r[0], &full) || !rc_and(&x, &x, &there))
            return;                     /* nothing to draw, or to read */
        gdi_chip(ds);
        int ax = sx + (x.left - dx), ay = sy + (x.top - dy), w = x.right - x.left, h = x.bottom - x.top;
        if (drv_on ? drv_copy(ds, x.left, x.top, ax, ay, w, h, code) : accel_copy(x.left, x.top, ax, ay, w, h))
            return;
    }
    int device = on_chip(ds) && src != ds && same_size && !(part && part->rows) &&
                 (long long)dw * dh * (ds->bpp / 8) >= DEVICE_BYTES && drv_can_src(code);
    if (device && raw && (on_chip(src) ? blit_chip(dd, dx, dy, dw, dh, src, sx, sy, code)
                                       : blit_cached(dd, dx, dy, dw, dh, src, sx, sy, code)))
        return;
    begin(dd);
    if (src->is_screen && !ds->is_screen)
        cursor_hide();
    drv_sync();
    own_forget();
    /* the source pixel -> destination pixel table for palette sources */
    u32 map[256];
    struct blit_conv conv = conv_of(dd, src, sdc, map, raw, sw != dw || sh != dh);
    conv.index = conv.map && indexed(ds, src);
    conv.wide = conv.index && src->bpp == 8 && ds->bpp >= 16;
    struct brush_fill f;
    int with_brush = uses_brush(code);
    if (with_brush)
        prepare_brush(dd, dd->brush, &f);
    struct rop r3;
    u32 m = bpp_mask(ds->bpp);
    int stretch = dw != sw || dh != sh, use_map = src->bpp <= 8;
    /* The Win98 stretch path feeds colour bits to the raster operation.
     * A plain copy or an unscaled blit keeps the spare bit of RGB555. */
    if (stretch && code != 0xCC && src->bpp == 16 && src->gmask == 0x03E0)
        conv.raw_mask = 0x7FFF;
    /* overlapping copies on one surface go in the right direction */
    int back_y = src == ds && dy > sy, back_x = src == ds && dx > sx;
    /* Unscaled rows share the same horizontal clipping. Skip the
     * scaling accumulators entirely, including for bottom-up copies. */
    int copy = code == 0xCC && raw && ds->bpp >= 8;
    int quick = fast_dst(ds->bpp) && fast_rop(code);
    int deep = !raw && !use_map;        /* pixels that are converted, not looked up */
    int rows = !stretch && !fx && ds->bpp >= 8 && (!deep || !blit_shared(ds, src));
    u32 halves[16 * 4];
    if (!(rows && (code == 0xCC || quick)))
        rop_set(&r3, code);
    else if (src->bpp == 1 && conv.map && (ds->bpp <= 16 || dw * dh >= 256)) {
        mono_table(halves, ds->bpp / 8, conv.map);
        conv.mono = halves;
    }
    if (device && rows && code != 0xCC && !conv.mono && blit_scratch(dd, dx, dy, dw, dh, &conv, sx, sy, code))
        return;
    /* Whole rows that are copied are quick; the others come in bands. On
     * one surface the rows go in the order in which none reads what
     * another one wrote, and so they do in bands if there is one
     * rectangle to draw in and one DC, whose rows all move together. */
    int up = 0, lo = dy, hi = dy + dh;
    if ((copy && rows && dd->eff.n < 64) || (part && !part->rows && (u32)dw < 64 && (u32)dh < 64))
        part = NULL;                    /* soon done */
    if (part && src == ds) {
        up = back_y;
        if (part->rows && part->up != up)
            return;                     /* the DC got another mapping meanwhile */
        part->up = up;
    }
    if (part) {
        RECT box;
        box = dd->eff.box;
        lo = imax(lo + (up ? 0 : part->rows), box.top);
        hi = imin(hi - (up ? part->rows : 0), box.bottom);
        if (src != ds)
            part = part_of(part, ds, src);
        else if (sdc != dd || dd->eff.n != 1)
            part = NULL;
    }
    int lines = !rows && ds->bpp >= 8 && dd->s->w * (ds->bpp / 8) <= STRETCH_BYTES && (src == ds || !blit_shared(ds, src));
    int made_for = -1, made_y = 0, made_n = 0, made_skip = 0;
    while (lo < hi) {
        int top = lo, bottom = hi;
        if (part)
            band_take(&lo, &hi, up, dw, rows ? deep ? BAND_ROWS / 2 : BAND_ROWS : lines && src != ds ? stretch_band(BAND_LINES, dw, dh, sw, sh) : BAND_PIXELS, &top, &bottom);
        else
            lo = hi;
        int ordered = clip_ordered(dd);
        int many = rows && !copy && (code == 0xCC || quick) && ordered && dd->eff.n >= 4 && src != ds && !blit_shared(ds, src);
        for (int i = clip_first(dd, top); i < dd->eff.n; i++) {
            RECT x, full;
            if (ordered && dd->eff.r[i].top >= bottom)
                break;
            rc_set(&full, dx, top, dx + dw, bottom);
            if (!rc_and(&x, &dd->eff.r[i], &full))
                continue;
            if (many) {
                int k = blit_pieces(&conv, &dd->eff.r[i], &dd->eff.r[dd->eff.n], &full, dx, dy, dh, fy, sx, sy, code);
                if (k) {
                    i += k - 1;
                    continue;
                }
            }
            if (rows) {
                int a = x.left, b = x.right, sa = sx + (a - dx);
                if (sa < 0) { a -= sa; sa = 0; }
                if (sa + (b - a) > src->w) b = a + (src->w - sa);
                if (a >= b)
                    continue;
                int bytes = ds->bpp / 8, n = x.bottom - x.top, st = sy + (x.top - dy);
                if (copy && !fy && st >= 0 && n <= src->h - st) {
                    int y = back_y ? n - 1 : 0, dp = back_y ? -ds->pitch : ds->pitch, sp = back_y ? -src->pitch : src->pitch;
                    u8 *q = row(ds, x.top + y) + a * bytes;
                    const u8 *p = row(src, st + y) + sa * bytes;
                    copy_rows(q, dp, p, sp, n, (unsigned)((b - a) * bytes));
                    continue;
                }
                if (conv.index && code == 0xCC && !fy && st >= 0 && n <= src->h - st) {
                    index_rows(row(ds, x.top) + a * bytes, ds->pitch, ds->bpp, src, row(src, st), sa, b - a, n, conv.map);
                    continue;
                }
                if (conv.wide && fast_rop(code) && !fy && st >= 0 && n <= src->h - st) {
                    map_rows_op(row(ds, x.top) + a * bytes, ds->pitch, ds->bpp, row(src, st) + sa, src->pitch, b - a, n, conv.map, code);
                    continue;
                }
                for (int yi = 0; yi < x.bottom - x.top; yi++) {
                    int y = back_y ? x.bottom - 1 - yi : x.top + yi;
                    int syy = sy + (fy ? dh - 1 - (y - dy) : y - dy);
                    if (syy < 0 || syy >= src->h)
                        continue;
                    if (copy)
                        memmove(row(ds, y) + a * bytes, row(src, syy) + sa * bytes, (unsigned)((b - a) * bytes));
                    else if (code == 0xCC || quick)
                        blit_row(y, a, b - a, &conv, syy, sa, code, back_x);
                    else
                        blit_row_rop(y, a, b - a, &conv, syy, sa, &r3, with_brush ? &f : NULL, back_x);
                }
                continue;
            }
            struct blit_axis first_x = blit_start((back_x ? x.right - 1 : x.left) - dx, sw, dw, fx, back_x);
            struct blit_axis line_x = back_x ? blit_start(x.left - dx, sw, dw, fx, 0) : first_x;
            struct blit_axis v = blit_start((back_y ? x.bottom - 1 : x.top) - dy, sh, dh, fy, back_y);
            for (int yi = 0; yi < x.bottom - x.top; yi++, blit_advance(&v, dh)) {
                int y = back_y ? x.bottom - 1 - yi : x.top + yi;
                int syy = sy + v.pos;
                if (syy < 0 || syy >= src->h)
                    continue;
                /* On one surface a row that is read is no longer what was
                 * made of it once it is written to, and one that is drawn
                 * from itself reads its own pixels as they change. */
                if (src == ds && made_y == y)
                    made_for = -1;
                if (lines && (src != ds || syy != y)) {
                    if (made_for != i || made_y != syy) {
                        made_n = stretch_row(&conv, &x, sx, syy, line_x, dw, &made_skip);
                        made_for = i;
                        made_y = syy;
                    }
                    stretch_put(dd, x.left + made_skip, y, made_n, stretch_line, &r3, with_brush ? &f : NULL, 0);
                    continue;
                }
                struct blit_axis u = first_x;
                for (int xi = 0; xi < x.right - x.left; xi++, blit_advance(&u, dw)) {
                    int xx = back_x ? x.right - 1 - xi : x.left + xi;
                    int sxx = sx + u.pos;
                    if (sxx < 0 || sxx >= src->w)
                        continue;
                    u32 s = blit_value(&conv, px_get(src, sxx, syy));
                    if (code != 0xCC) {
                        u32 p = with_brush ? brush_px(dd, &f, xx, y) : 0;
                        s = rop_do(&r3, p, s, px_get(ds, xx, y)) & m;
                    }
                    px_put(ds, xx, y, s);
                }
            }
        }
        if (part && lo < hi && turn_due()) {
            part->rows = up ? dy + dh - hi : lo - dy;
            part->more = 1;
            return;
        }
    }
}

/* When a DIB is also its own destination, a later span may read earlier
 * writes. Order the clip rectangles without modifying the DC's region. */
static void dib_clip_order(const struct area *region, u16 *order, int lower_first)
{
    for (int i = 0; i < region->n; i++) {
        const RECT *r = &region->r[i];
        int j = i;
        while (j) {
            const RECT *prev = &region->r[order[j - 1]];
            if (prev->top == r->top ? prev->left <= r->left :
                lower_first ? prev->top > r->top : prev->top < r->top)
                break;
            order[j] = order[j - 1];
            j--;
        }
        order[j] = (u16)i;
    }
}

static int standard16(struct surf *s)
{
    return s->bpp == 16 && (s->gmask == 0x03E0 || s->gmask == 0x07E0);
}

/* the pixels go from one to the other by the rules of 16 bits (convert16) */
static int pair16(struct surf *src, struct surf *dst)
{
    return src == dst || (standard16(src) && (standard16(dst) || dst->bpp >= 24)) || (standard16(dst) && src->bpp >= 24);
}

/* bits that a stretch takes by SE's rule */
static int stretched16(struct surf *s)
{
    return s->bpp == 8 || s->bpp == 4 || s->bpp >= 24 || standard16(s);
}

/* On one surface even SRCCOPY uses the raster operation sampler. All
 * visible rectangles read the original source, including where they
 * overlap earlier writes. Preserve only the part inside the bitmap. */
static BOOL blit16(struct dc *d, int dx, int dy, int dw, int dh, struct surf *src, struct dc *sdc,
                   int sx, int sy, int sw, int sh, DWORD rop, int flags, struct part *part)
{
    int same = src == d->s && !(flags & SHARED_DIB);
    drv_leave(src);                     /* its pixels are read one by one */
    struct surf *saved = NULL, *from_src = src;
    RECT bounds = { 0, 0, src->w, src->h }, from = { sx, sy, sx + sw, sy + sh };
    RECT to = { dx, dy, dx + dw, dy + dh }, visible, overlap;
    visible = d->eff.box;
    if (!rc_and(&to, &to, &visible) || !rc_and(&from, &from, &bounds))
        return TRUE;
    int stretch = (flags & (MIRROR_X | MIRROR_Y | SHARED_DIB)) || dw != sw || dh != sh;
    /* the indexes of fewer than 8 bits, a byte each */
    if (stretch && src->bpp < 8) {
        int w = from.right - from.left, h = from.bottom - from.top;
        if (!(saved = surf_new(w, h, 8, NULL, 0)))
            return FALSE;
        for (int y = 0; y < h; y++)
            for (int x = 0, k; x < w; x += k) {
                u32 v[ROW_CHUNK];
                k = imin(w - x, ROW_CHUNK);
                read_pixels(row(src, from.top + y), src->bpp, from.left + x, k, NULL, v);
                pack_row(row(saved, y), 8, x, k, v);
            }
        begin(d);
        src = saved;
        sx -= from.left;
        sy -= from.top;
    }
    /* unscaled, blit goes the way that is safe for an overlap */
    if (same && stretch && rc_and(&overlap, &from, &to)) {
        int w = from.right - from.left, h = from.bottom - from.top, bytes = src->bpp / 8;
        saved = surf_new(w, h, src->bpp, NULL, 0);
        if (!saved)
            return FALSE;
        saved->rmask = src->rmask;
        saved->gmask = src->gmask;
        saved->bmask = src->bmask;
        begin(d);
        for (int y = 0; y < h; y++)
            memcpy(row(saved, y), row(src, from.top + y) + bytes * from.left, (unsigned)(bytes * w));
        src = saved;
        sx -= from.left;
        sy -= from.top;
    }
    /* The others may run while the pixels come from their own copy: the
     * call goes on with it. Without one it starts again from its handles. */
    struct turns t;
    turns_init(&t, d->self, d, part && saved);
    if (!stretch && !pair16(src, d->s)) {
        blit(d, dx, dy, dw, dh, src, sdc, sx, sy, sw, sh, rop, part);
        return TRUE;
    }
    if (!stretch && src->gmask == d->s->gmask) {
        struct part own = { 0 }, *p = saved ? t.on ? &own : NULL : part;
        for (;;) {
            blit(d, dx + t.ox, dy + t.oy, dw, dh, src, d, sx, sy, sw, sh, rop, p);
            if (p != &own || !own.more || !draw_turn(&t))
                break;
            own.more = 0;
            d = t.d;
        }
        surf_free(saved);
        return TRUE;
    }
    if (!saved)
        begin(d);
    if (on_chip(src)) {
        if (src->is_screen)
            cursor_hide();
        drv_sync();
    }
    u32 code = rop >> 16 & 0xFF;
    struct brush_fill f;
    int with_brush = uses_brush(code);
    if (with_brush)
        prepare_brush(d, d->brush, &f);
    /* At 8 bits a stretch looks the indexes up in the DC's palette, the
     * colours if the source's DC has another one. */
    u32 stays[256], *map = NULL;
    if (d->s->bpp == 8 && d->s->pal_is_screen && from_src->pal_is_screen && from_src->bpp == 8 && !(flags & (COPY_EDGES | PACKED_COPY))) {
        if (pal_screen_index(d, 0) == ~0u && sdc && pal_screen_index(sdc, 0) != ~0u)
            pal_map(d->s, d->s, map = stays);
        else if (pal_stays(d, stays))
            map = stays;
    }
    struct blit_conv conv = { 0 }, *c = NULL;
    u32 table[256];
    if (!pair16(from_src, d->s)) {
        own_forget();
        conv = conv_of(d, from_src, sdc, table, same_table(from_src, d->s) || (src->bpp > 8 && src->bpp == d->s->bpp), 1);
        if (t.on && conv.map && conv.map != table)
            conv.map = memcpy(table, conv.map, 4u << from_src->bpp);    /* others run in between */
        c = &conv;
    }
    int reorder = (flags & SHARED_DIB) && d->eff.n > 1;
    u16 few[64], *order = d->eff.n <= 64 ? few : mem_alloc_raw((unsigned)d->eff.n * sizeof *order);
    if (!order)
        reorder = 0;
    if (reorder)
        dib_clip_order(&d->eff, order, flags & LOWER_CLIPS_FIRST);
    int top = to.top, end = to.bottom, bottom;
    if (saved || (flags & SHARED_DIB))
        part = NULL;
    else if (!same)                     /* same: what is read and what is drawn lie apart */
        part = part_of(part, d->s, src);
    if (part)
        top = band_first(d, dy, dh, part, &end);
    if (!blit_shared(d->s, src))
        flags |= APART;
    struct made made = { -1, 0, 0, NULL };
    /* whole rows without groups are as quick as stretch_row's */
    int quick = !(flags & SHARED_DIB) && (d->stretch == COLORONCOLOR || d->stretch == HALFTONE || (flags & (COPY_EDGES | PACKED_COPY))) &&
                (src->bpp != 16 || d->s->bpp != 32 || (flags & APART)) && ((d->s->bpp != 16 && src->bpp != 16) || (sx >= 0 && sx + sw <= src->w)) && d->s->w * (d->s->bpp / 8) <= STRETCH_BYTES;
    /* the code for a row looks the pixels up and joins them as it goes */
    int light = conv.dd ? conv.raw || conv.map : src->gmask == d->s->gmask;
    int band = quick ? light ? 4 * BAND_LINES : BAND_LINES : light && code == 0xCC && !(flags & SHARED_DIB) ? 3 * BAND_PIXELS : BAND_PIXELS;
    for (; top < end; top = bottom) {
        bottom = part || t.on ? band_next(top, end, dw, stretch_band(band, dw, dh, sw, sh)) : end;
        to.top = top;
        to.bottom = bottom;
        for (int i = 0; i < d->eff.n; i++) {
            RECT clip;
            if (rc_and(&clip, &to, &d->eff.r[reorder ? order[i] : i]))
                stretch16(d, &clip, dx, dy, dw, dh, src, sx, sy, sw, sh, code, with_brush ? &f : NULL, same, flags, map, c, &made);
        }
        if (part && band_stop(part, dy, bottom, end))
            break;                      /* nothing was saved then */
        if (bottom < end && turns_due(&t)) {
            int ox = t.ox, oy = t.oy;
            if (!draw_turn(&t))
                break;
            made.y = -1;
            d = t.d;
            dx += t.ox - ox;
            dy += t.oy - oy;
            bottom += t.oy - oy;
            rc_set(&to, dx, dy, dx + dw, dy + dh);
            visible = d->eff.box;
            if (!rc_and(&to, &to, &visible))
                break;
            bottom = imax(bottom, to.top);
            end = to.bottom;
            if (with_brush)
                prepare_brush(d, d->brush, &f);
            conv.dd = d;
        }
    }
    if (order != few)
        mem_free(order);
    surf_free(saved);
    return TRUE;
}

/* A size change of at most one pixel on each axis uses ordinary blits.
 * Each reads the bitmap left by the preceding call, including the corner
 * when both dimensions grow. All component blits are unscaled. */
static BOOL blit_edges16(struct dc *d, int dx, int dy, int dw, int dh,
                         int sx, int sy, int sw, int sh, DWORD rop, int flags)
{
    int w = imin(sw, dw), h = imin(sh, dh);
    if (!blit16(d, dx, dy, w, h, d->s, NULL, sx, sy, w, h, rop, flags, NULL))
        return FALSE;
    if (dw > w && !blit16(d, dx + w, dy, 1, h, d->s, NULL, sx + w - 1, sy, 1, h, rop, flags, NULL))
        return FALSE;
    if (dh > h && !blit16(d, dx, dy + h, w, 1, d->s, NULL, sx, sy + h - 1, w, 1, rop, flags, NULL))
        return FALSE;
    if (dw > w && dh > h)
        return blit16(d, dx + w, dy + h, 1, 1, d->s, NULL, sx + w - 1, sy + h - 1, 1, 1, rop, flags, NULL);
    return TRUE;
}

/* A negative extent includes its starting pixel on the stretch path.
 * For StretchBlt alone, equal signed sizes use the BitBlt bounds. */
static int extent16(int *origin, int size, int stretch)
{
    if (size >= 0)
        return size;
    *origin += size + stretch;
    return (int)(0u - (u32)size);
}

/* How Windows 98 scales one axis of a one-bit bitmap from sn to dn
 * pixels (docs/cleanroom/paths.md, "A stretched monochrome bitmap"): the
 * first and the last source pixel of each destination pixel from v0 up to
 * v1. mirror: the source runs from the high end; dib: into a DIB section;
 * mode: the DC's stretching mode, all of a shrunk pixel's sources go into
 * it with the first two. */
static void mono_axis(int sn, int dn, int mirror, int vertical, int dib, int mode, int v0, int v1, int *lo, int *hi)
{
    int more = imax(sn, dn), less = imin(sn, dn), start, all = mode == BLACKONWHITE || mode == WHITEONBLACK;
    if (sn == dn)
        start = 0;
    else if (mirror)
        start = vertical ? less >> 1 : (less + 1) >> 1;
    else if (dib)
        start = vertical ? less >> 1 : imax((less >> 1) - 1, 0);
    else if (more == less + 1)          /* the last one twice, or left out */
        start = dn > sn ? less - 1 : more - 1;
    else
        start = vertical ? (less - 1) >> 1 : more % less;
    int first = mirror ? !vertical : !dib;      /* which one of several */
    for (int i = v0; i < v1; i++) {
        lo[i - v0] = -1;
        hi[i - v0] = -1;
    }
    for (int i = 0, k = 0, e = start; i < more; i++) {
        while (e >= more) {
            e -= more;
            k++;
        }
        e += less;
        int s = dn > sn ? k : i, t = dn > sn ? i : k;
        if (t >= dn)
            break;
        if (mirror)
            t = dn - 1 - t;
        if (t < v0 || t >= v1)
            continue;
        t -= v0;
        if (lo[t] < 0 || (!all && !first))
            lo[t] = s;
        if (hi[t] < 0 || all || !first)
            hi[t] = s;
    }
}

/* StretchBlt of a one-bit bitmap: scaled into a one-bit surface as large
 * as what the destination can show, then drawn unscaled. A DIB keeps its own
 * colours; another bitmap gives a DIB section black and white pixels,
 * everything else the DC's colours. 0: no
 * memory for it. */
static int mono_stretch(struct dc *d, int dx, int dy, int dw, int dh, struct surf *src, struct dc *sdc,
                        int sx, int sy, int sw, int sh, DWORD rop, struct part *part)
{
    static const RGBQUAD bw[2] = { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } };
    int mx = (dw < 0) != (sw < 0), my = (dh < 0) != (sh < 0), dib = d->s->is_dib;
    dw = extent16(&dx, dw, 1);
    dh = extent16(&dy, dh, 1);
    sw = extent16(&sx, sw, 1);
    sh = extent16(&sy, sh, 1);
    int x0 = imax(dx, 0), x1 = imin(dx + dw, d->s->w), y0 = imax(dy, 0), y1 = imin(dy + dh, d->s->h);
    if (!dw || !dh || !sw || !sh || x0 >= x1 || y0 >= y1)
        return 1;
    int w = x1 - x0, h = y1 - y0, white = d->stretch == WHITEONBLACK;
    struct surf *t = surf_new(w, h, 1, src->plain ? src->pal : bw, 2);
    int *ax = mem_alloc_raw((unsigned)(w + h) * 2 * sizeof *ax);
    if (!t || !ax) {
        if (t)
            surf_free(t);
        mem_free(ax);
        return 0;
    }
    t->plain = dib || src->plain;
    int *xl = ax, *xh = xl + w, *yl = xh + w, *yh = yl + h;
    mono_axis(sw, dw, mx, 0, dib, d->stretch, x0 - dx, x1 - dx, xl, xh);
    mono_axis(sh, dh, my, 1, dib, d->stretch, y0 - dy, y1 - dy, yl, yh);
    /* only what the bitmap has: the others stay as they were */
    int a = w, b = 0, top = h, bottom = 0, single = 1;
    for (int x = 0; x < w; x++) {
        xl[x] = imax(xl[x] + sx, 0);
        xh[x] = imin(xh[x] + sx, src->w - 1);
        if (xl[x] <= xh[x]) {
            a = imin(a, x);
            b = x + 1;
            single &= xl[x] == xh[x];
        }
    }
    for (int y = 0; y < h; y++) {
        yl[y] = imax(yl[y] + sy, 0);
        yh[y] = imin(yh[y] + sy, src->h - 1);
        if (yl[y] <= yh[y]) {
            top = imin(top, y);
            bottom = y + 1;
        }
    }
    int bytes = (w + 7) / 8, from = src->w, to = 0;
    for (int x = a; x < b; x++) {
        from = imin(from, xl[x] >> 3);
        to = imax(to, (xh[x] >> 3) + 1);
    }
    /* a source row's bytes, then its pixels, a byte each */
    int span = imax(to - from, 0);
    u8 *line = mem_alloc_raw((unsigned)span * 9 + 1), *px = line + span;
    if (!line) {
        mem_free(ax);
        surf_free(t);
        return 0;
    }
    for (int x = a; x < b; x++) {
        xl[x] -= from * 8;
        xh[x] -= from * 8;
    }
    for (int y = 0; y < h; y++) {
        u8 *q = row(t, y);
        if (y && yl[y] == yl[y - 1] && yh[y] == yh[y - 1]) {
            memcpy(q, row(t, y - 1), (unsigned)bytes);
            continue;
        }
        if (yl[y] > yh[y])
            continue;
        memcpy(line, row(src, yl[y]) + from, (unsigned)span);
        for (int s = yl[y] + 1; s <= yh[y]; s++) {      /* rows that become one */
            const u8 *p = row(src, s) + from;
            for (int i = 0; i < span; i++)
                line[i] = white ? line[i] | p[i] : line[i] & p[i];
        }
        u8 *e = px;
        for (int i = 0; i < span; i++, e += 8) {
            u32 v = line[i];
            *(u32 *)e = (v >> 7 | v << 2 | v << 11 | v << 20) & 0x01010101;
            *(u32 *)(e + 4) = (v >> 3 | v << 6 | v << 15 | v << 24) & 0x01010101;
        }
        u32 bits = 0;
        for (int x = a; x < b; x++) {
            u32 v;
            if (single) {
                v = px[xl[x]];
            } else {                            /* columns that become one */
                v = !white;
                for (int i = xl[x]; i <= xh[x]; i++)
                    v = white ? v | px[i] : v & px[i];
            }
            bits = bits << 1 | v;
            if ((x & 7) == 7)
                q[x >> 3] = (u8)bits;
        }
        if (b & 7)
            q[b >> 3] = (u8)(bits << (8 - (b & 7)));
    }
    mem_free(line);
    mem_free(ax);
    /* From the surface itself the pixels cannot be scaled again after a
     * turn: the call goes on with the ones it has. */
    int once = part && blit_shared(d->s, src);
    struct part own = { 0 };
    struct turns go;
    turns_init(&go, d->self, d, once && sdc == d);
    if (once)
        part = go.on ? &own : NULL;
    while (a < b && top < bottom) {
        blit(d, x0 + a + go.ox, y0 + top + go.oy, b - a, bottom - top, t, sdc, a, top, b - a, bottom - top, rop, part);
        if (!own.more || !draw_turn(&go))
            break;
        own.more = 0;
        sdc = d = go.d;
    }
    surf_free(t);
    return 1;
}

/* A raw DIB supplies pixels without a source DC. On SE the
 * 16-bit DIB path measures Y from the bottom in both storage orders. */
BOOL stretch_blit(struct dc *d, int dx, int dy, int dw, int dh, struct surf *src, struct dc *sdc,
                  int sx, int sy, int sw, int sh, DWORD rop, struct part *part)
{
    int dib = src && !sdc;
    int stretch = dw != sw || dh != sh;
    int mixed = src && (dib || src->is_dib) != d->s->is_dib;
    blit_over(d, dx, dy, dw, dh);
    u32 code = rop >> 16 & 0xFF;
    if (src && (dib || mixed || stretch || src->gmask != d->s->gmask) &&
        uses_src(code) && (stretched16(src) || (dib && src->bpp == 1)) && d->s->bpp >= 8 && stretched16(d->s)) {
        int mirror = ((dw < 0) != (sw < 0) ? MIRROR_X : 0) |
                     ((dh < 0) != (sh < 0) ? MIRROR_Y : 0);
        int positive = dw > 0 && dh > 0 && sw > 0 && sh > 0;
        /* StretchDIBits rejects a fully clipped destination before
         * negative extents move the right or bottom edge by one.
         * StretchBlt tests only the adjusted rectangle. */
        if (dib && (dw < 0 || dh < 0)) {
            RECT bounds;
            bounds = d->eff.box;
            if ((dw < 0 && dx <= bounds.left) || (dh < 0 && dy <= bounds.top))
                return TRUE;
        }
        if (dib)
            sy = src->h - sy - sh;
        int include = dib || mixed || stretch;
        dw = extent16(&dx, dw, include);
        dh = extent16(&dy, dh, include);
        sw = extent16(&sx, sw, include);
        sh = extent16(&sy, sh, include);
        if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0)
            return TRUE;
        /* Positive raw copies take the packed path even at a one-pixel
         * change. Equal sizes still copy whole rows. */
        int alike = src != d->s && src->bpp == d->s->bpp && src->gmask == d->s->gmask;
        int groups = d->stretch == BLACKONWHITE || d->stretch == WHITEONBLACK;
        int packed = !mirror && (alike || (src->bpp == 8 && d->s->bpp == 16)) && d->stretch != HALFTONE && (positive || !mixed) &&
                     (code == 0xCC ? src->bpp != 24 || !groups : src->bpp == 8 && d->s->bpp == 8);
        int simple = !mirror && iabs(dw - sw) <= 1 && iabs(dh - sh) <= 1 &&
                     !(dib && positive && packed && stretch) && !(stretch && mixed);
        int flags = mirror | (simple ? COPY_EDGES : packed ? PACKED_COPY : 0);
        /* A raw pointer can name the selected DIB itself. SE preserves
         * the original for the raster sampler. Row and packed copies
         * instead read earlier writes, including across clip spans. */
        if (dib && src->gmask == d->s->gmask && src->bits == d->s->bits && src->pitch == d->s->pitch &&
            src->w == d->s->w && src->h == d->s->h) {
            src = d->s;
            if (src->bpp == 16 && (simple || packed)) {
                flags |= SHARED_DIB;
                if (simple ? (positive && !stretch) || dy > sy : positive)
                    flags |= LOWER_CLIPS_FIRST;
            }
        }
        if (src == d->s && sdc && sdc != d)
            part = NULL;                /* two DCs, of which one may move */
        if (src == d->s && stretch && simple)
            return blit_edges16(d, dx, dy, dw, dh, sx, sy, sw, sh, rop, flags);
        return blit16(d, dx, dy, dw, dh, src, sdc, sx, sy, sw, sh, rop, flags, part);
    }
    if (!dib && stretch && src && src->bpp == 1 && uses_src(code) &&
        mono_stretch(d, dx, dy, dw, dh, src, sdc, sx, sy, sw, sh, rop, part))
        return TRUE;
    if (dib && src->pitch < 0)
        sy = src->h - sy - sh;
    blit(d, dx, dy, dw, dh, src, sdc, sx, sy, sw, sh, rop, part);
    return TRUE;
}

/* wait: the program's own code called, so others may run in between */
static BOOL stretch_dcs(HDC hd, int x, int y, int w, int h, HDC hs, int sx, int sy, int sw, int sh, DWORD rop, int how, int wait)
{
    struct part part = { 0 };
again:;
    struct dc *d = dc_get(hd);
    if (!d)
        return FALSE;
    struct dc *s = dc_get(hs);
    if (!s ? uses_src(rop >> 16 & 0xFF) : MF_IS_WMF(s))
        return FALSE;
    if (d->mf) {
        if (!s && how == MF_STRETCHBLT)
            return FALSE;
        wait = 0;
    }
    MF(d, mf_blt(d, x, y, w, h, hs, sx, sy, sw, sh, rop, how));
    int X = lx(d, x), Y = ly(d, y), SX = s ? lx(s, sx) : 0, SY = s ? ly(s, sy) : 0;
    int dw = lx(d, x + w) - X, dh = ly(d, y + h) - Y;
    int iw = s ? lx(s, sx + sw) - SX : sw, ih = s ? ly(s, sy + sh) - SY : sh;
    BOOL r = stretch_blit(d, X, Y, dw, dh, s ? s->s : NULL, s, SX, SY, iw, ih, rop, wait ? &part : NULL);
    if (part.more && part_turn(&part, hd, hs, NULL))
        goto again;
    return r;
}

EXPORT_TURN BOOL WINAPI StretchBlt(HDC hd, int x, int y, int w, int h, HDC hs, int sx, int sy, int sw, int sh, DWORD rop)
{
    GDI_TURN;
    return stretch_dcs(hd, x, y, w, h, hs, sx, sy, sw, sh, rop, MF_STRETCHBLT, turn_);
}

/* win98rw, for USER32's DrawIconEx: an icon at its own size, the mask
 * ANDed and the colour XORed in one pass, as the two blits would. Only
 * where both bitmaps are already in the surface's format (what
 * CreateIconFromResource makes for the screen) or the mask has 1 bit;
 * FALSE: the caller blits. */
EXPORT BOOL WINAPI W98RW_GdiDrawIcon(HDC h, int x, int y, HBITMAP color, HBITMAP mask)
{
    struct dc *d = dc_get(h);
    struct gobj *co = obj_get(color, O_BITMAP), *mo = obj_get(mask, O_BITMAP);
    if (!d || d->mf || !co || !mo)
        return FALSE;
    struct surf *ds = d->s, *c = co->u.bmp, *m = mo->u.bmp;
    int w = c->w, ht = c->h;
    if (!fast_dst(ds->bpp) || c->bpp != ds->bpp || m->w < w || m->h < ht || (m->bpp != 1 && m->bpp != ds->bpp))
        return FALSE;
    if (ds->bpp <= 8 ? !(c->pal_is_screen && ds->pal_is_screen && (m->bpp == 1 || m->pal_is_screen))
                     : c->gmask != ds->gmask || (m->bpp != 1 && m->gmask != ds->gmask))
        return FALSE;
    int X = lx(d, x), Y = ly(d, y);
    if (lx(d, x + w) - X != w || ly(d, y + ht) - Y != ht)
        return FALSE;                   /* a mapping mode that scales or mirrors */
    blit_over(d, X, Y, w, ht);
    drv_leave(c);
    drv_leave(m);
    begin(d);
    u32 all = bpp_mask(ds->bpp);
    for (int i = 0; i < d->eff.n; i++) {
        RECT r, full;
        rc_set(&full, X, Y, X + w, Y + ht);
        if (!rc_and(&r, &d->eff.r[i], &full))
            continue;
        int a = r.left - X, n = r.right - r.left;
        for (int yy = r.top; yy < r.bottom; yy++) {
            const u8 *cr = row(c, yy - Y), *mr = row(m, yy - Y);
            u8 *q = row(ds, yy);
            if (ds->bpp == 8 && m->bpp == 1) {
                cr += a, q += r.left;
                for (int k = 0, sx = a; k < n; k++, sx++)
                    q[k] = (u8)(((mr[sx >> 3] << (sx & 7)) & 0x80 ? q[k] : 0) ^ cr[k]);
            } else if (ds->bpp == 8) {
                cr += a, mr += a, q += r.left;
                for (int k = 0; k < n; k++)
                    q[k] = (u8)((q[k] & mr[k]) ^ cr[k]);
            } else
                for (int k = 0; k < n; k++) {
                    int sx = a + k, dx = r.left + k;
                    u32 mv = m->bpp == 1 ? (mr[sx >> 3] >> (7 - (sx & 7)) & 1 ? all : 0)
                           : ds->bpp == 16 ? ((const u16 *)mr)[sx] : ((const u32 *)mr)[sx];
                    if (ds->bpp == 16)
                        ((u16 *)q)[dx] = (u16)((((u16 *)q)[dx] & mv) ^ ((const u16 *)cr)[sx]);
                    else
                        ((u32 *)q)[dx] = ((((u32 *)q)[dx] & mv) ^ ((const u32 *)cr)[sx]) & 0xFFFFFF;
                }
        }
    }
    return TRUE;
}

/* A small picture of 8 bits at its own size on a deeper surface: all that
 * blit asks takes longer than its pixels. 0: nothing is drawn, blit does it. */
#define SMALL 64                        /* blit does not stop in it either */
static __attribute__((noinline)) int blit_small(struct dc *d, int x, int y, int w, int h, struct dc *s, int sx, int sy, DWORD rop)
{
    u32 code = rop >> 16 & 0xFF;
    struct surf *ds = d->s, *src = s->s;
    if (src->chip || !uses_src(code) || d->mf || d->eff.n > 4 ||
        scaled(d) || scaled(s) || (drv_on && on_chip(ds) && code != 0xCC) || blit_shared(ds, src))
        return 0;
    x = lx(d, x), y = ly(d, y), sx = lx(s, sx), sy = ly(s, sy);
    struct brush_fill f;
    static struct rop r;                /* the last one's */
    const struct mix *m = NULL;
    const int bypp = ds->bpp / 8, quick = fast_rop(code);
    int plain = 1;
    if (!quick) {
        int brush = uses_brush(code);
        if (brush)
            prepare_brush(d, d->brush, &f);
        plain = !brush || (!f.pattern && !f.dither);
        if (r.code != code)
            rop_set(&r, code);
        if (!(m = mix_line(d, brush ? &f : NULL, &r, y, bypp, w * bypp)))
            return 0;                   /* not for any row then, in which none is drawn yet */
    }
    blit_over(d, x, y, w, h);
    if (drv_on)
        blit_weigh(d, x, y, w, h, src, sx, sy, code, 0);
    begin(d);
    u32 room[256];
    struct blit_conv c = { .dd = d, .src = src, .map = pal_table(ds, src, room) };
    RECT to;                            /* where the source has pixels */
    rc_set(&to, imax(x, x - sx), imax(y, y - sy), imin(x + w, x - sx + src->w), imin(y + h, y - sy + src->h));
    for (int i = 0; i < d->eff.n; i++) {
        RECT v;
        if (!rc_and(&v, &to, &d->eff.r[i]))
            continue;
        int n = v.right - v.left, k = v.bottom - v.top;
        u8 *q = row(ds, v.top) + v.left * bypp;
        const u8 *p = row(src, v.top - y + sy) + v.left - x + sx;
        if (quick) {
            map_rows_op(q, ds->pitch, ds->bpp, p, src->pitch, n, k, c.map, code);
            continue;
        }
        const int code_fits = mix_fits(ds);
        if (code_fits && (plain ? mix_ready(m, bypp, n * k) : mix_all_ready(v.top, k))) {
            if (!plain && mix_rows_over(ds, q, src, p, v.left, v.top, n, k, bypp, c.map))
                continue;
            mix_rows_map(q, ds->pitch, p, src->pitch, v.left, v.top, n, k, bypp, c.map, plain ? m : &mixed.line[v.top & 7]);
            continue;
        }
        for (; k > 0; k--, q += ds->pitch, p += src->pitch) {
            /* The first row had its constants, so this one gets them whatever its length */
            if (!plain && !(m = mix_line(d, &f, &r, v.bottom - k, bypp, MIX_LEAST)))
                break;
            if (!plain && code_fits && mix_ready(m, bypp, n)) {
                mix_rows_map(q, 0, p, 0, v.left, v.bottom - k, n, 1, bypp, c.map, m);
                continue;
            }
            mix_row(q, map_line(&c, q, p, n), v.left, n, bypp, m);
        }
    }
    return 1;
}

/* A picture that a program draws again and again: its copy in video memory
 * to one rectangle of the screen, without all that blit has to ask */
static int blit_again(struct dc *d, int x, int y, int w, int h, struct dc *s, int sx, int sy, DWORD rop)
{
    if (!d->s->is_screen || d->mf || d->eff.n != 1 || w <= 0 || h <= 0 ||
        scaled(d) || scaled(s))
        return 0;
    RECT to, at;
    rc_set(&to, lx(d, x), ly(d, y), lx(d, x) + w, ly(d, y) + h);
    sx = lx(s, sx) - to.left;
    sy = ly(s, sy) - to.top;
    if (!rc_and(&at, &to, &d->eff.r[0]))
        return 0;
    int from_x = at.left + sx, from_y = at.top + sy, bw = at.right - at.left, bh = at.bottom - at.top;
    if (from_x < 0 || from_y < 0 || from_x + bw > s->s->w || from_y + bh > s->s->h ||
        bw * bh * (s->s->bpp / 8) < DEVICE_BYTES)
        return 0;
    blit_over(d, to.left, to.top, w, h);
    return drv_blt_again(s->s, &at, from_x, from_y, rop >> 16 & 0xFF);
}

/* A scroll: the chip copies one rectangle of the screen to another place */
static int blit_scroll(struct dc *d, int x, int y, int w, int h, struct dc *s, int sx, int sy, DWORD rop)
{
    if (d->s != s->s || drv_on || !accel_on || (rop >> 16 & 0xFF) != 0xCC || d->mf || d->eff.n != 1 ||
        w <= 0 || h <= 0 || scaled(d) || scaled(s))
        return 0;
    RECT at, there;                     /* there: where the source has pixels */
    x = lx(d, x), y = ly(d, y);
    sx = lx(s, sx) - x;
    sy = ly(s, sy) - y;
    blit_over(d, x, y, w, h);
    rc_set(&at, x, y, x + w, y + h);
    rc_set(&there, -sx, -sy, d->s->w - sx, d->s->h - sy);
    if (!rc_and(&at, &at, &d->eff.r[0]) || !rc_and(&at, &at, &there))
        return 1;
    gdi_chip(d->s);
    return accel_copy(at.left, at.top, at.left + sx, at.top + sy, at.right - at.left, at.bottom - at.top);
}

/* One of the three, if the picture is for them */
static int blit_quick(HDC hd, int x, int y, int w, int h, HDC hs, int sx, int sy, DWORD rop)
{
    struct dc *s = dc_get(hs), *d;
    if (!s)
        return 0;
    if (s->s->is_screen)
        return (d = dc_get(hd)) && blit_scroll(d, x, y, w, h, s, sx, sy, rop);
    if (s->s->dev)
        return (d = dc_get(hd)) && blit_again(d, x, y, w, h, s, sx, sy, rop);
    return s->s->bpp == 8 && !s->s->pal_is_screen && (u32)(w - 1) < SMALL - 1 && (u32)(h - 1) < SMALL - 1 && (d = dc_get(hd)) && d->s->bpp >= 16 &&
           blit_small(d, x, y, w, h, s, sx, sy, rop);
}

/* Windows 98 answers a BitBlt that worked with the number of rows, not
 * with TRUE (the 16-bit GDI's result comes back as it is): MechWarrior 2's
 * shell checks that its test blit of a 640x480 DIB section answered 480 */
EXPORT_TURN BOOL WINAPI BitBlt(HDC hd, int x, int y, int w, int h, HDC hs, int sx, int sy, DWORD rop)
{
    GDI_TURN;
    if (blit_quick(hd, x, y, w, h, hs, sx, sy, rop))
        return hs ? h : TRUE;
    BOOL r = stretch_dcs(hd, x, y, w, h, hs, sx, sy, w, h, rop, MF_BITBLT, turn_);
    return r && h && hs ? (h < 0 ? -h : h) : r;
}

EXPORT_TURN BOOL WINAPI MaskBlt(HDC hd, int x, int y, int w, int h, HDC hs, int sx, int sy, HBITMAP m, int mx, int my, DWORD rop)
{
    GDI_TURN;
    struct dc *d = dc_get(hd);
    if (d && d->mf) {                   /* nor does Windows 98 record it */
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return FALSE;
    }
    return BitBlt(hd, x, y, w, h, hs, sx, sy, rop & 0xFFFFFF);
}
