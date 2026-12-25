/* DDRAW.DLL for win98rw: the DXT1 to DXT5 block formats.
 *
 * Written from the DirectX SDK's description of compressed textures. The
 * rounding of the decoder is what Windows 98 SE's Blt gives
 * (docs/directx/ddraw.md, "FourCC textures in system memory"). The encoder
 * is our own; its blocks are not SE's.
 *
 * Integers only: a program's FPU state is not ours to use.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dxt.h"

struct rgb { int r, g, b; };

static struct rgb rgb_of(unsigned px) { return (struct rgb){ px >> 16 & 255, px >> 8 & 255, px & 255 }; }
static unsigned px_of(struct rgb c) { return 0xFF000000u | (unsigned)c.r << 16 | (unsigned)c.g << 8 | (unsigned)c.b; }

static struct rgb from565(unsigned v)
{
    int r = v >> 11 & 31, g = v >> 5 & 63, b = v & 31;
    return (struct rgb){ r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2 };
}

static unsigned to565(struct rgb c)
{
    return (unsigned)((c.r * 31 + 127) / 255 << 11 | (c.g * 63 + 127) / 255 << 5 | (c.b * 31 + 127) / 255);
}

/* The four colours of a block. With three, the last one is transparent
 * black. */
static void colours(unsigned c0, unsigned c1, int three, unsigned pal[4])
{
    struct rgb a = from565(c0), b = from565(c1);
    pal[0] = px_of(a);
    pal[1] = px_of(b);
    if (three) {
        pal[2] = px_of((struct rgb){ (a.r + b.r) / 2, (a.g + b.g) / 2, (a.b + b.b) / 2 });
        pal[3] = 0;
    } else {
        pal[2] = px_of((struct rgb){ (2 * a.r + b.r + 1) / 3, (2 * a.g + b.g + 1) / 3, (2 * a.b + b.b + 1) / 3 });
        pal[3] = px_of((struct rgb){ (a.r + 2 * b.r + 1) / 3, (a.g + 2 * b.g + 1) / 3, (a.b + 2 * b.b + 1) / 3 });
    }
}

/* The eight alphas of a DXT4 or DXT5 block: six or four steps from the
 * first to the second. */
static void alphas(int a0, int a1, int pal[8])
{
    int n = a0 > a1 ? 7 : 5;
    pal[0] = a0;
    pal[1] = a1;
    for (int i = 1; i < n; i++)
        pal[i + 1] = (a0 * (n - i) + a1 * i + 3) / n;
    if (n == 5) {
        pal[6] = 0;
        pal[7] = 255;
    }
}

static int least(int a, int b) { return a < b ? a : b; }

void dxt_decode(int kind, const unsigned char *block, unsigned px[16])
{
    const unsigned char *c = kind == 1 ? block : block + 8;
    unsigned c0 = c[0] | (unsigned)c[1] << 8, c1 = c[2] | (unsigned)c[3] << 8, pal[4];
    colours(c0, c1, kind == 1 && c0 <= c1, pal);
    for (int i = 0; i < 16; i++)
        px[i] = pal[c[4 + i / 4] >> i % 4 * 2 & 3];
    if (kind == 1)
        return;
    int ramp[8];
    if (kind >= 4)
        alphas(block[0], block[1], ramp);
    for (int i = 0; i < 16; i++) {
        int a;
        if (kind < 4)
            a = (block[i / 2] >> i % 2 * 4 & 15) * 17;
        else {
            /* eight indices of three bits in each half */
            const unsigned char *q = block + 2 + i / 8 * 3;
            a = ramp[(q[0] | (unsigned)q[1] << 8 | (unsigned)q[2] << 16) >> i % 8 * 3 & 7];
        }
        struct rgb v = rgb_of(px[i]);
        if (dxt_premultiplied(kind))    /* as SE: no colour above its alpha */
            v = (struct rgb){ least(v.r, a), least(v.g, a), least(v.b, a) };
        px[i] = (px_of(v) & 0xFFFFFF) | (unsigned)a << 24;
    }
}

static int distance(unsigned a, unsigned b)
{
    struct rgb x = rgb_of(a), y = rgb_of(b);
    int r = x.r - y.r, g = x.g - y.g, u = x.b - y.b;
    return r * r + g * g + u * u;
}

/* The nearest of the block's colours for every pixel that skip leaves,
 * and the sum of the squared errors. Skipped pixels get index 3. */
static int pick(const unsigned px[16], unsigned skip, unsigned c0, unsigned c1, int three, unsigned *bits)
{
    unsigned pal[4];
    int sum = 0;
    colours(c0, c1, three, pal);
    *bits = 0;
    for (int i = 0; i < 16; i++) {
        unsigned best = 3;
        if (!(skip >> i & 1)) {
            int d = distance(px[i], pal[best = 0]);
            for (unsigned k = 1; k < (three ? 3u : 4u); k++) {
                int e = distance(px[i], pal[k]);
                if (e < d) {
                    d = e;
                    best = k;
                }
            }
            sum += d;
        }
        *bits |= best << 2 * i;
    }
    return sum;
}

static int clamp255(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* The two end colours with the least squared error for these indices.
 * 0 if the indices do not determine them. */
static int refit(const unsigned px[16], unsigned skip, unsigned bits, int three, unsigned *c0, unsigned *c1)
{
    static const signed char four_of[4] = { 3, 0, 2, 1 }, three_of[4] = { 2, 0, 1, 0 };
    int n = three ? 2 : 3, aa = 0, ab = 0, bb = 0;
    struct rgb x = { 0, 0, 0 }, y = { 0, 0, 0 };
    for (int i = 0; i < 16; i++) {
        if (skip >> i & 1)
            continue;
        int a = (three ? three_of : four_of)[bits >> 2 * i & 3], b = n - a;
        struct rgb p = rgb_of(px[i]);
        aa += a * a;
        ab += a * b;
        bb += b * b;
        x.r += a * p.r; x.g += a * p.g; x.b += a * p.b;
        y.r += b * p.r; y.g += b * p.g; y.b += b * p.b;
    }
    int det = aa * bb - ab * ab;
    if (!det)
        return 0;
#define END(u, v, uu) clamp255(n * ((u) * (uu) - (v) * ab) / det)
    *c0 = to565((struct rgb){ END(x.r, y.r, bb), END(x.g, y.g, bb), END(x.b, y.b, bb) });
    *c1 = to565((struct rgb){ END(y.r, x.r, aa), END(y.g, x.g, aa), END(y.b, x.b, aa) });
#undef END
    return 1;
}

/* The colour half of a block. skip: the transparent pixels of a DXT1
 * block, which then has three colours. */
static void encode_colour(unsigned char *out, const unsigned px[16], unsigned skip)
{
    int three = skip != 0;
    unsigned c0 = 0, c1 = 0, bits = 0xFFFFFFFFu;
    if (skip != 0xFFFF) {
        /* the longest diagonal of the colours' box that follows them */
        struct rgb lo = { 255, 255, 255 }, hi = { 0, 0, 0 }, mid;
        for (int i = 0; i < 16; i++) {
            if (skip >> i & 1)
                continue;
            struct rgb p = rgb_of(px[i]);
            lo = (struct rgb){ least(lo.r, p.r), least(lo.g, p.g), least(lo.b, p.b) };
            hi = (struct rgb){ -least(-hi.r, -p.r), -least(-hi.g, -p.g), -least(-hi.b, -p.b) };
        }
        mid = (struct rgb){ (lo.r + hi.r) / 2, (lo.g + hi.g) / 2, (lo.b + hi.b) / 2 };
        struct rgb axis = { hi.r - lo.r, hi.g - lo.g, hi.b - lo.b };
        int rg = 0, bg = 0, rb = 0;
        for (int i = 0; i < 16; i++) {
            if (skip >> i & 1)
                continue;
            struct rgb p = rgb_of(px[i]);
            rg += (p.r - mid.r) * (p.g - mid.g);
            bg += (p.b - mid.b) * (p.g - mid.g);
            rb += (p.r - mid.r) * (p.b - mid.b);
        }
        if (axis.g) {
            if (rg < 0)
                axis.r = -axis.r;
            if (bg < 0)
                axis.b = -axis.b;
        } else if (rb < 0)
            axis.b = -axis.b;
        /* the pixels at its ends */
        int first = -1, last = -1, least_dot = 0, most_dot = 0;
        for (int i = 0; i < 16; i++) {
            if (skip >> i & 1)
                continue;
            struct rgb p = rgb_of(px[i]);
            int dot = p.r * axis.r + p.g * axis.g + p.b * axis.b;
            if (first < 0 || dot < least_dot) {
                least_dot = dot;
                first = i;
            }
            if (last < 0 || dot > most_dot) {
                most_dot = dot;
                last = i;
            }
        }
        c0 = to565(rgb_of(px[last]));
        c1 = to565(rgb_of(px[first]));
        int error = pick(px, skip, c0, c1, three, &bits);
        for (int turn = 0; turn < 4 && error; turn++) {
            unsigned n0, n1, nbits;
            if (!refit(px, skip, bits, three, &n0, &n1))
                break;
            int e = pick(px, skip, n0, n1, three, &nbits);
            if (e >= error)
                break;
            c0 = n0; c1 = n1; bits = nbits; error = e;
        }
    }
    /* The order of the ends tells a DXT1 decoder how many colours there
     * are; the other formats' decoders may look at it too (SE's does). */
    if (three ? c0 > c1 : c0 < c1) {
        unsigned t = c0;
        c0 = c1;
        c1 = t;
        /* 0 and 1 change places, and with four colours 2 and 3 */
        bits ^= three ? ~(bits >> 1) & 0x55555555u : 0x55555555u;
    } else if (c0 == c1 && !three)
        bits = 0;
    out[0] = (unsigned char)c0; out[1] = (unsigned char)(c0 >> 8);
    out[2] = (unsigned char)c1; out[3] = (unsigned char)(c1 >> 8);
    for (int i = 0; i < 4; i++)
        out[4 + i] = (unsigned char)(bits >> 8 * i);
}

static int pick_alpha(const unsigned px[16], int a0, int a1, unsigned char idx[16])
{
    int pal[8], sum = 0;
    alphas(a0, a1, pal);
    for (int i = 0; i < 16; i++) {
        int a = (int)(px[i] >> 24), best = 0, d = (a - pal[0]) * (a - pal[0]);
        for (int k = 1; k < 8; k++) {
            int e = (a - pal[k]) * (a - pal[k]);
            if (e < d) {
                d = e;
                best = k;
            }
        }
        idx[i] = (unsigned char)best;
        sum += d;
    }
    return sum;
}

/* The alpha ramp of DXT4 and DXT5: six steps over the whole range, or
 * four over what lies between 0 and 255. */
static void encode_ramp(unsigned char *out, const unsigned px[16])
{
    int lo = 255, hi = 0, inner_lo = 255, inner_hi = 0;
    unsigned char idx[16], other[16];
    for (int i = 0; i < 16; i++) {
        int a = (int)(px[i] >> 24);
        lo = least(lo, a);
        hi = -least(-hi, -a);
        if (a && a != 255) {
            inner_lo = least(inner_lo, a);
            inner_hi = -least(-inner_hi, -a);
        }
    }
    if (inner_lo > inner_hi)
        inner_lo = inner_hi = 255;
    int a0 = hi, a1 = lo, error = pick_alpha(px, hi, lo, idx);
    if (error && pick_alpha(px, inner_lo, inner_hi, other) < error) {
        a0 = inner_lo;
        a1 = inner_hi;
        for (int i = 0; i < 16; i++)
            idx[i] = other[i];
    }
    out[0] = (unsigned char)a0;
    out[1] = (unsigned char)a1;
    for (int half = 0; half < 2; half++) {
        unsigned v = 0;
        for (int i = 0; i < 8; i++)
            v |= (unsigned)idx[half * 8 + i] << 3 * i;
        for (int i = 0; i < 3; i++)
            out[2 + half * 3 + i] = (unsigned char)(v >> 8 * i);
    }
}

void dxt_encode(int kind, unsigned char *block, const unsigned px[16])
{
    unsigned skip = 0;
    if (kind == 1) {
        for (int i = 0; i < 16; i++)
            skip |= (unsigned)(px[i] >> 24 < 128) << i;
        encode_colour(block, px, skip);
        return;
    }
    if (kind >= 4)
        encode_ramp(block, px);
    else
        for (int i = 0; i < 16; i += 2)
            block[i / 2] = (unsigned char)(px[i] >> 28 | px[i + 1] >> 28 << 4);
    encode_colour(block + 8, px, 0);
}
