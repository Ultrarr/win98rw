/* Cinepak decompressor ('cvid'), written from the public description of
 * the format (the MultimediaWiki "Cinepak" page; FFmpeg's decoder,
 * LGPL-2.1-or-later, as a reference for the details).
 *
 * A frame is a 10-byte header (flags, size, width, height, number of
 * strips) and horizontal strips. Each strip has its own two codebooks of
 * up to 256 entries: an entry is four luma values (a 2x2 block) and one
 * pair of chroma values, or just luma. A 4x4 block of the picture is
 * either one entry of the V1 book scaled up to 4x4, or four entries of
 * the V4 book, one per 2x2 quarter; inter frames can skip blocks.
 * Entries are kept as decoded (luma and chroma) and converted to the
 * output format whenever they change, so a block is a copy of ready
 * pixels. YUV to RGB is the format's own: R = Y + 2V, G = Y - U/2 - V,
 * B = Y + 2U. Video stored with 8 bits per pixel (palettized Cinepak)
 * keeps palette indices in the luma values.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msvfw.h"

#define MAX_STRIPS 32

struct strip {
    u8 raw[2][256][6];          /* book 0 = V4, 1 = V1: Y0 Y1 Y2 Y3 U V */
    u32 cv[2][256][4];          /* the four pixels in the output format */
};
struct cvid {
    struct strip *s[MAX_STRIPS];
};

static u32 be16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u32 be24(const u8 *p) { return (u32)p[0] << 16 | (u32)p[1] << 8 | p[2]; }
static u32 be32(const u8 *p) { return (u32)p[0] << 24 | be24(p + 1); }
static int clip8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static int accepts(const BITMAPINFOHEADER *in)
{
    return fcc_lower(in->biCompression) == FCC('c', 'v', 'i', 'd') && in->biWidth > 0 && in->biHeight &&
           (in->biBitCount == 24 || in->biBitCount == 32 || in->biBitCount == 8 || in->biBitCount == 16);
}
static int native_bpp(const BITMAPINFOHEADER *in) { return in->biBitCount == 8 ? 8 : 24; }
static u32 outputs(const BITMAPINFOHEADER *in) { return OUTF_ALL; }

/* one entry in the output format: cv[k] is pixel k (x + 2y in the 2x2
 * block); at 8 bits per pixel cv[k] holds that colour's index at each of
 * the four dither positions (byte p for position p) */
static void convert(const struct cinst *ci, const u8 *e, u32 *cv)
{
    const struct vout *o = &ci->o;
    if (ci->in.biBitCount == 8) {               /* palettized: Y is an index */
        for (int k = 0; k < 4; k++)
            cv[k] = o->bpp == 8 ? e[k] * 0x01010101u : e[k] < o->npal ? o->pal[e[k]] : 0;
        return;
    }
    int u = (s8)e[4], v = (s8)e[5];
    for (int k = 0; k < 4; k++) {
        int r = clip8(e[k] + v * 2), g = clip8(e[k] - u / 2 - v), b = clip8(e[k] + u * 2);
        if (o->bpp == 8) {
            u32 x = 0;
            for (int p = 0; p < 4; p++) {
                int t = dither_bias[p];
                x |= (u32)DITHER_INDEX(dith(r, t), dith(g, t), dith(b, t)) << (8 * p);
            }
            cv[k] = x;
        } else
            cv[k] = vout_rgb(o, r, g, b, 0, 0);
    }
}

static void started(struct cinst *ci)
{
    struct cvid *st = (struct cvid *)ci->state;
    for (int i = 0; i < MAX_STRIPS; i++)
        if (st->s[i])
            for (int b = 0; b < 2; b++)
                for (int n = 0; n < 256; n++)
                    convert(ci, st->s[i]->raw[b][n], st->s[i]->cv[b][n]);
}

static void cleanup(struct cinst *ci)
{
    struct cvid *st = (struct cvid *)ci->state;
    for (int i = 0; i < MAX_STRIPS; i++)
        mem_free(st->s[i]);
}

static void codebook(struct cinst *ci, struct strip *s, int book, int id, const u8 *d, const u8 *end)
{
    int n = id & 4 ? 4 : 6;                     /* luma only, or with chroma */
    u32 flag = 0, mask = 0;
    for (int i = 0; i < 256; i++) {
        if (id & 1 && !(mask >>= 1)) {          /* partial update: a bit per entry */
            if (end - d < 4)
                return;
            flag = be32(d);
            d += 4;
            mask = 0x80000000u;
        }
        if (id & 1 && !(flag & mask))
            continue;
        if (end - d < n)
            return;
        u8 *e = s->raw[book][i];
        e[0] = d[0]; e[1] = d[1]; e[2] = d[2]; e[3] = d[3];
        e[4] = n == 6 ? d[4] : 0;
        e[5] = n == 6 ? d[5] : 0;
        d += n;
        convert(ci, e, s->cv[book][i]);
    }
}

/* write a 4x4 block: px[16] are its pixels, row by row from the top */
static void put_block(const struct vout *o, u8 *bits, int x, int y, const u32 *px)
{
    int cols = o->w - x < 4 ? o->w - x : 4;
    for (int r = 0; r < 4 && y + r < o->h; r++) {
        u8 *p = vrow(o, bits, y + r);
        const u32 *v = px + r * 4;
        switch (o->bpp) {
        case 8:
            if (cols == 4)
                *(u32 *)(p + x) = v[0] | v[1] << 8 | v[2] << 16 | v[3] << 24;
            else
                for (int c = 0; c < cols; c++)
                    p[x + c] = (u8)v[c];
            break;
        case 16:
            for (int c = 0; c < cols; c++)
                ((u16 *)p)[x + c] = (u16)v[c];
            break;
        case 24:
            p += x * 3;
            for (int c = 0; c < cols; c++, p += 3) {
                p[0] = (u8)v[c]; p[1] = (u8)(v[c] >> 8); p[2] = (u8)(v[c] >> 16);
            }
            break;
        default:
            for (int c = 0; c < cols; c++)
                ((u32 *)p)[x + c] = v[c];
        }
    }
}

static void block_v1(const struct vout *o, u8 *bits, int x, int y, const u32 *e)
{
    u32 px[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            u32 v = e[(c >> 1) + 2 * (r >> 1)];
            px[r * 4 + c] = o->bpp == 8 ? (v >> (8 * ((c & 1) + 2 * (r & 1)))) & 0xFF : v;
        }
    put_block(o, bits, x, y, px);
}

static void block_v4(const struct vout *o, u8 *bits, int x, int y, const u32 *const *q)
{
    u32 px[16];
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            int k = (c & 1) + 2 * (r & 1);
            u32 v = q[(c >> 1) + 2 * (r >> 1)][k];
            px[r * 4 + c] = o->bpp == 8 ? (v >> (8 * k)) & 0xFF : v;
        }
    put_block(o, bits, x, y, px);
}

static void vectors(const struct cinst *ci, const struct strip *s, int id, const u8 *d, const u8 *end,
                    u8 *bits, int x1, int y1, int x2, int y2)
{
    const struct vout *o = &ci->o;
    u32 flag = 0, mask = 0;
    for (int y = y1; y < y2; y += 4)
        for (int x = x1; x < x2; x += 4) {
            if (id & 1 && !(mask >>= 1)) {      /* inter: is the block coded? */
                if (end - d < 4)
                    return;
                flag = be32(d);
                d += 4;
                mask = 0x80000000u;
            }
            if (id & 1 && !(flag & mask))
                continue;                       /* skipped: the old pixels stay */
            if (!(id & 2) && !(mask >>= 1)) {   /* V1 or V4? */
                if (end - d < 4)
                    return;
                flag = be32(d);
                d += 4;
                mask = 0x80000000u;
            }
            if (id & 2 || !(flag & mask)) {
                if (d >= end)
                    return;
                block_v1(o, bits, x, y, s->cv[1][*d++]);
            } else {
                if (end - d < 4)
                    return;
                const u32 *q[4] = { s->cv[0][d[0]], s->cv[0][d[1]], s->cv[0][d[2]], s->cv[0][d[3]] };
                d += 4;
                block_v4(o, bits, x, y, q);
            }
        }
}

static LRESULT decode(struct cinst *ci, const u8 *src, u32 n, u8 *bits, int key)
{
    struct cvid *st = (struct cvid *)ci->state;
    const struct vout *o = &ci->o;
    if (n < 10)
        return ICERR_OK;
    const u8 *end = src + n;
    u32 fsize = be24(src + 1);
    if (fsize >= 10 && fsize < n)
        end = src + fsize;
    int flags = src[0], strips = (int)be16(src + 8), y0 = 0;
    const u8 *p = src + 10;
    for (int i = 0; i < strips && i < MAX_STRIPS && end - p >= 12; i++) {
        u32 size = be24(p + 1);
        int y1 = (int)be16(p + 4), x1 = (int)be16(p + 6), y2 = (int)be16(p + 8), x2 = (int)be16(p + 10);
        if (!y1) {                              /* placed below the previous strip */
            y1 = y0;
            y2 = y1 + (int)be16(p + 8);
        }
        if (size < 12)
            return ICERR_BADFORMAT;
        if (!st->s[i] && !(st->s[i] = mem_alloc(sizeof(struct strip))))
            return ICERR_MEMORY;
        struct strip *s = st->s[i];
        if (i > 0 && !(flags & 1))              /* strips start from the books above */
            memcpy(s, st->s[i - 1], sizeof *s);
        const u8 *d = p + 12, *se = (u32)(end - p) < size ? end : p + size;
        if (x2 > o->w) x2 = o->w;
        if (y2 > o->h) y2 = o->h;
        while (se - d >= 4) {
            int id = d[0];
            u32 cs = be24(d + 1);
            if (cs < 4)
                break;
            const u8 *ce = (u32)(se - d) < cs ? se : d + cs;
            if (id >= 0x20 && id <= 0x27)
                codebook(ci, s, id & 2 ? 1 : 0, id, d + 4, ce);
            else if (id >= 0x30 && id <= 0x32) {
                vectors(ci, s, id, d + 4, ce, bits, x1, y1, x2, y2);
                break;
            }
            d = ce;
        }
        p = (u32)(end - p) < size ? end : p + size;
        y0 = y2;
    }
    (void)key;
    return ICERR_OK;
}

const struct vcodec codec_cvid = {
    FCC('c', 'v', 'i', 'd'), "cvid", "Cinepak Codec by Radius",
    accepts, native_bpp, outputs, decode, started, cleanup, sizeof(struct cvid),
};
