/* Intel Indeo Video 3 decompressor ('IV31', 'IV32'), adapted from FFmpeg's
 * decoder (libavcodec/indeo3.c, Copyright (c) 2009 - 2011 Maxim
 * Poliakovski, LGPL-2.1-or-later); the format is described on the
 * MultimediaWiki "Indeo 3" page.
 *
 * A frame is a 16-byte header (frame number, a checksum over it, size), a
 * bitstream header (flags, which of two buffers the frame goes to, the
 * picture size, where the three planes start) and three planes, Y at full
 * size and U, V at a quarter of it each way (YUV 4:1:0), all with 7-bit
 * samples. Each plane is cut into cells by a binary tree: first a motion
 * tree (a cell is intra, or copied from the other buffer moved by a motion
 * vector), then a VQ tree whose leaves are coded cells: rows of 4x4 (or
 * 4x8, 8x8) blocks, each line the line above (or the moved reference) plus
 * deltas from one of 24 tables, with run codes for unchanged lines and
 * blocks. Two buffers hold the pictures; the flags say which one a frame
 * is built in, the other is its reference.
 *
 * Output: the samples doubled to 8 bits and turned to RGB (lib/yuvrgb.h),
 * each U, V sample covering 4x4 pixels; 8 bits per pixel dithers to our
 * palette.
 * Null frames (a 16-byte header, or no data) repeat the last picture.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "msvfw.h"
#include "../lib/yuvrgb.h"
#include "iv32tab.h"

/* --- the delta tables ---------------------------------------------------- */

#define PD(a, b) (((b) * (1 << 8)) + (a))
#define E2(a, b) PD(a, b), PD(-(a), -(b))
#define E4(a, b) PD(a, b), PD(-(a), -(b)), PD(b, a), PD(-(b), -(a))
static const short d11[195] = { TAB_1_1 }, d12[159] = { TAB_1_2 }, d13[133] = { TAB_1_3 }, d14[115] = { TAB_1_4 },
                   d15[101] = { TAB_1_5 }, d16[93] = { TAB_1_6 }, d17[87] = { TAB_1_7 }, d18[77] = { TAB_1_8 };
static const short d21[195] = { TAB_2_1 }, d22[159] = { TAB_2_2 }, d23[133] = { TAB_2_3 }, d24[115] = { TAB_2_4 },
                   d25[101] = { TAB_2_5 }, d26[93] = { TAB_2_6 }, d27[87] = { TAB_2_7 }, d28[77] = { TAB_2_8 };
static const short d31[128] = { TAB_3_1 }, d32[79] = { TAB_3_2 }, d33[79] = { TAB_3_3 }, d34[79] = { TAB_3_4 },
                   d35[79] = { TAB_3_5 };
#undef PD
/* the 8x8 modes: each delta twice (a a b b), added up as numbers like the
 * two-pixel words (a negative delta borrows from the byte above) */
#define PD(a, b) (((b) * (1 << 24)) + ((b) * (1 << 16)) + ((a) * (1 << 8)) + (a))
static const int m11[195] = { TAB_1_1 }, m12[159] = { TAB_1_2 }, m13[133] = { TAB_1_3 }, m14[115] = { TAB_1_4 },
                 m15[101] = { TAB_1_5 }, m16[93] = { TAB_1_6 }, m17[87] = { TAB_1_7 }, m18[77] = { TAB_1_8 };
static const int m21[195] = { TAB_2_1 }, m22[159] = { TAB_2_2 }, m23[133] = { TAB_2_3 }, m24[115] = { TAB_2_4 },
                 m25[101] = { TAB_2_5 }, m26[93] = { TAB_2_6 }, m27[87] = { TAB_2_7 }, m28[77] = { TAB_2_8 };
static const int m31[128] = { TAB_3_1 }, m32[79] = { TAB_3_2 }, m33[79] = { TAB_3_3 }, m34[79] = { TAB_3_4 },
                 m35[79] = { TAB_3_5 };
#undef PD
#undef E2
#undef E4

struct vq {
    const short *d;              /* two-pixel deltas */
    const int *m;                /* the same for the 8x8 modes */
    u8 dyads, quad;              /* entries; base of the quad codes */
};
static const struct vq vq_tab[24] = {
    { d11, m11, 195, 7 }, { d12, m12, 159, 9 }, { d13, m13, 133, 10 }, { d14, m14, 115, 11 },
    { d15, m15, 101, 12 }, { d16, m16, 93, 12 }, { d17, m17, 87, 12 }, { d18, m18, 77, 13 },
    { d21, m21, 195, 7 }, { d22, m22, 159, 9 }, { d23, m23, 133, 10 }, { d24, m24, 115, 11 },
    { d25, m25, 101, 12 }, { d26, m26, 93, 12 }, { d27, m27, 87, 12 }, { d28, m28, 77, 13 },
    { d31, m31, 128, 11 }, { d32, m32, 79, 13 }, { d33, m33, 79, 13 }, { d34, m34, 79, 13 },
    { d35, m35, 79, 13 }, { d35, m35, 79, 13 }, { d35, m35, 79, 13 }, { d35, m35, 79, 13 },
};

/* requantisation of a prediction line when the cell's table is in the
 * second or third set (keeps the sums from overflowing 7 bits) */
static u8 requant[8][128];
static volatile LONG requant_done;

static void build_requant(void)
{
    static const signed char off[8] = { 1, 1, 2, -3, -3, 3, 4, 4 }, add[8] = { 0, 1, 0, 4, 4, 1, 0, 1 };
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 128; j++)
            requant[i][j] = (u8)((j + off[i]) / (i + 2) * (i + 2) + add[i]);
    requant[0][127] = 126;
    requant[1][119] = requant[1][120] = 118;
    requant[2][126] = requant[2][127] = 124;
    requant[6][124] = requant[6][125] = requant[6][126] = requant[6][127] = 120;
    requant[1][7] = 10;                         /* as Intel's decoders have it */
    requant[4][8] = 10;
}

/* --- state ------------------------------------------------------------------ */

#define MAX_W 640
#define MAX_H 480

struct plane {
    u8 *buf[2];                  /* each with one line of 40h above the picture */
    u8 *px[2];
    int w, h, pitch;
};
struct cell {
    short x, y, w, h;            /* in 4x4 blocks */
    u8 tree;                     /* 0 = motion tree, 1 = VQ tree */
    const signed char *mv;       /* motion vector (y, x), or NULL = intra */
};
/* the palette indices of all lumas with one U and V: a luma plus the
 * dither's part, in 7-bit steps */
#define DITHER_MAX 19
struct tone {
    u8 made, index[128 + DITHER_MAX];
};
struct iv3 {
    struct plane pl[3];
    struct yuvrgb rgb;           /* how the output is made of the samples */
    struct tone *tones;          /* the same for 8 bits, by U and V (5 bits each) */
    struct yuv_part part[(MAX_W + 7) / 8];      /* for the rows being made */
    int w, h;
    int sel;                     /* the buffer of the current picture */
    int have;                    /* a picture was decoded */
    /* the frame being decoded */
    int cb_offset;
    const u8 *alt_quant;
    /* the plane being decoded: its bit reader and cell data */
    const u8 *bits;
    u32 nbits, pos;
    int resync, skip;
    const u8 *next, *last;
    const signed char *mvs;
    unsigned nmv;
};

static u16 rd16(const u8 *p) { u16 v; __builtin_memcpy(&v, p, 2); return v; }
static u32 rd32(const u8 *p) { u32 v; __builtin_memcpy(&v, p, 4); return v; }
static void wr16(u8 *p, u32 v) { u16 t = (u16)v; __builtin_memcpy(p, &t, 2); }
static void wr32(u8 *p, u32 v) { __builtin_memcpy(p, &v, 4); }
static u32 le32(const u8 *p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u32 le16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
/* average without rounding, four pixels at a time */
static u32 avg32(u32 a, u32 b) { return ((a + b) >> 1) & 0x7F7F7F7Fu; }
/* ABCD -> AACC */
static u32 rep32(u32 a) { a &= 0x00FF00FFu; return a | a << 8; }

static void free_planes(struct iv3 *st)
{
    for (int p = 0; p < 3; p++)
        for (int b = 0; b < 2; b++) {
            mem_free(st->pl[p].buf[b]);
            st->pl[p].buf[b] = st->pl[p].px[b] = NULL;
        }
    st->w = st->h = 0;
    st->have = 0;
}

static int alloc_planes(struct iv3 *st, int w, int h)
{
    w = (w + 1) & ~1;
    h = (h + 1) & ~1;
    if (w < 16 || w > MAX_W || h < 16 || h > MAX_H)
        return 0;
    free_planes(st);
    int cw = ((w >> 2) + 3) & ~3, ch = ((h >> 2) + 3) & ~3;
    for (int p = 0; p < 3; p++) {
        struct plane *pl = &st->pl[p];
        pl->w = p ? cw : w;
        pl->h = p ? ch : h;
        pl->pitch = (pl->w + 15) & ~15;
        for (int b = 0; b < 2; b++) {
            if (!(pl->buf[b] = mem_alloc((u32)pl->pitch * (pl->h + 1)))) {
                free_planes(st);
                return 0;
            }
            memset(pl->buf[b], 0x40, pl->pitch);
            pl->px[b] = pl->buf[b] + pl->pitch;
        }
    }
    st->w = w;
    st->h = h;
    return 1;
}

/* --- bit reader (most significant bit first) -------------------------------- */

static u32 get_bits(struct iv3 *st, int n)
{
    u32 v = 0;
    while (n--) {
        v = v << 1 | (st->pos < st->nbits ? st->bits[st->pos >> 3] >> (7 - (st->pos & 7)) & 1 : 0);
        st->pos++;
    }
    return v;
}
static int bits_left(const struct iv3 *st) { return (int)st->nbits - (int)st->pos; }

/* after a cell's bytes were read, the tree continues past them at the
 * next byte boundary */
static void resync(struct iv3 *st)
{
    if (st->resync && !(st->pos & 7)) {
        st->pos += st->skip;
        st->skip = 0;
        st->resync = 0;
    }
}
static void advance(struct iv3 *st, int n)
{
    st->skip += n;
    st->resync = 1;
}

/* --- cells -------------------------------------------------------------------- */

static int mv_inside(const struct plane *pl, const struct cell *c, int mvy, int mvx)
{
    /* -1: the line above the picture may be used */
    return (c->y << 2) + mvy >= -1 && (c->x << 2) + mvx >= 0 && ((c->y + c->h) << 2) + mvy <= pl->h &&
           ((c->x + c->w) << 2) + mvx <= pl->w;
}

/* the cell moved by its motion vector, from the other buffer */
static int copy_cell(struct iv3 *st, struct plane *pl, const struct cell *c)
{
    int mvy = c->mv ? c->mv[0] : 0, mvx = c->mv ? c->mv[1] : 0;
    if (!mv_inside(pl, c, mvy, mvx))
        return 0;
    int off = (c->y << 2) * pl->pitch + (c->x << 2);
    u8 *dst = pl->px[st->sel] + off;
    const u8 *src = pl->px[st->sel ^ 1] + off + mvy * pl->pitch + mvx;
    for (int r = c->h << 2; r > 0; r--, dst += pl->pitch, src += pl->pitch)
        memcpy(dst, src, (unsigned)c->w << 2);
    return 1;
}

enum { RLE_F9 = 249, RLE_FA, RLE_FB, RLE_FC, RLE_FD, RLE_FE, RLE_FF };

/* fill n lines with the 8 bytes lo, hi */
static void fill8(u8 *d, u32 lo, u32 hi, int n, int pitch)
{
    for (; n > 0; n--, d += pitch) {
        wr32(d, lo);
        wr32(d + 4, hi);
    }
}

/* line d of n pixels: the average of the lines a and b */
static inline void mean_line(u8 *d, const u8 *a, const u8 *b, int n)
{
    for (int i = 0; i < n; i += 4)
        wr32(d + i, avg32(rd32(a + i), rd32(b + i)));
}

/* line d = line s plus deltas d1 and d2 of table t: 2 and 2 pixels, or 4 and 4 */
static inline void add_line4(u8 *d, const u8 *s, const struct vq *t, unsigned d1, unsigned d2)
{
    wr16(d, (rd16(s) + t->d[d1]) & 0x7F7F);
    wr16(d + 2, (rd16(s + 2) + t->d[d2]) & 0x7F7F);
}
static inline void add_line8(u8 *d, u32 a, u32 b, const struct vq *t, unsigned d1, unsigned d2)
{
    wr32(d, (a + (u32)t->m[d1]) & 0x7F7F7F7Fu);
    wr32(d + 4, (b + (u32)t->m[d2]) & 0x7F7F7F7Fu);
}

static void copy4(u8 *d, const u8 *s, int pitch, int n)
{
    for (; n > 0; n--, d += pitch, s += pitch)
        wr32(d, rd32(s));
}

/* the 8-pixel run at ref copied over 8 lines (mode 10 intra): at the top
 * of a cell the even pixels replicated, the first line averaged */
static void lines_m10(u8 *dst, const u8 *ref, int pitch, int n, int top)
{
    u32 lo = rd32(ref), hi = rd32(ref + 4);
    if (top) {
        lo = rep32(lo);
        hi = rep32(hi);
        fill8(dst + pitch, lo, hi, n - 1, pitch);
        mean_line(dst, ref, dst + pitch, 8);
    } else
        fill8(dst, lo, hi, n, pitch);
}

/* returns 0 when the data is bad */
static int cell_data(struct cell *c, u8 *block, const u8 *ref_block, int pitch, int hz, int vz, int mode,
                     const struct vq *delta[2], const int swap[2], const u8 **dp, const u8 *last)
{
    int rle = 0, skip = 0, first_row = 1;
    const int row_step = (pitch << (2 + vz)) - (c->w << 2);
    const int line_off = vz ? pitch : 0;
    if (c->h & vz || c->w & hz)
        return 0;
    for (int y = 0; y < c->h; first_row = 0, y += 1 + vz) {
        for (int x = 0; x < c->w; x += 1 + hz) {
            const u8 *ref = ref_block;
            u8 *dst = block;
            if (rle > 0) {
                if (mode <= 4) {
                    if (c->mv || !skip)
                        copy4(dst, ref, pitch, 4 << vz);
                } else if (mode == 10 && !c->mv)
                    lines_m10(dst, ref, pitch, 8, first_row);
                rle--;
            } else {
                for (int line = 0; line < 4;) {
                    int n = 1, top = first_row && !line;
                    const struct vq *t = mode <= 4 ? delta[line & 1] : delta[1];
                    unsigned d1, d2;
                    if (*dp >= last)
                        return 0;
                    unsigned code = *(*dp)++;
                    if (code < 248) {
                        if (code < t->dyads) {
                            if (*dp >= last)
                                return 0;
                            d1 = *(*dp)++;
                            d2 = code;
                            if (d1 >= t->dyads || d1 >= 248)
                                return 0;
                        } else {
                            code -= t->dyads;
                            d1 = code / t->quad;
                            d2 = code % t->quad;
                            if (swap[line & 1]) {
                                unsigned s = d1;
                                d1 = d2;
                                d2 = s;
                            }
                        }
                        if (mode <= 4) {
                            add_line4(dst + line_off, ref, t, d1, d2);
                            if (mode >= 3) {
                                if (top && !c->y)
                                    wr32(dst, rd32(dst + pitch));
                                else
                                    mean_line(dst, ref, dst + pitch, 4);
                            }
                        } else if (mode == 10 && !c->mv) {
                            u32 a = rd32(ref), b = rd32(ref + 4);
                            if (top) {
                                a = rep32(a);
                                b = rep32(b);
                            }
                            add_line8(dst + pitch, a, b, t, d1, d2);
                            if (top && !c->y)
                                memcpy(dst, dst + pitch, 8);
                            else
                                mean_line(dst, ref, dst + pitch, 8);
                        } else if (mode == 10) {    /* inter, 8x8 */
                            add_line8(dst, rd32(dst), rd32(dst + 4), t, d1, d2);
                            add_line8(dst + pitch, rd32(dst + pitch), rd32(dst + pitch + 4), t, d1, d2);
                        } else {                    /* mode 11 */
                            add_line4(dst, dst, t, d1, d2);
                            add_line4(dst + pitch, dst + pitch, t, d1, d2);
                        }
                    } else {
                        switch (code) {
                        case RLE_FC:                /* FD, and the next block too */
                            skip = 0;
                            rle = 1;
                            code = RLE_FD;
                            /* fall through */
                        case RLE_FF:                /* lines up to 2, 3 or the end unchanged */
                        case RLE_FE:
                        case RLE_FD:
                            n = 257 - (int)code - line;
                            if (n <= 0)
                                return 0;
                            if (mode <= 4)
                                copy4(dst, ref, pitch, n << vz);
                            else if (mode == 10 && !c->mv)
                                lines_m10(dst, ref, pitch, n << 1, top);
                            break;
                        case RLE_FB:                /* this and the next N-1 blocks */
                            if (*dp >= last)
                                return 0;
                            code = *(*dp)++;
                            rle = (int)(code & 0x1F) - 1;
                            if (code >= 64 || rle < 0)
                                return 0;
                            skip = code & 0x20;
                            n = 4 - line;
                            if (mode >= 10 || c->mv || !skip) {
                                if (mode <= 4)
                                    copy4(dst, ref, pitch, n << vz);
                                else if (mode == 10 && !c->mv)
                                    lines_m10(dst, ref, pitch, n << 1, top);
                            }
                            break;
                        case RLE_F9:                /* FA, and the next block too */
                            skip = 1;
                            rle = 1;
                            /* fall through */
                        case RLE_FA:                /* intra: skip the block; inter: copy it */
                            if (line)
                                return 0;
                            n = 4;
                            if (c->mv && mode <= 4)
                                copy4(dst, ref, pitch, n << vz);
                            break;
                        default:
                            return 0;
                        }
                    }
                    line += n;
                    ref += pitch * (n << vz);
                    dst += pitch * (n << vz);
                }
            }
            block += 4 << hz;
            ref_block += 4 << hz;
        }
        ref_block += row_step;
        block += row_step;
    }
    return 1;
}

/* one coded cell; returns the bytes it used, or -1 */
static int decode_cell(struct iv3 *st, struct plane *pl, struct cell *c, const u8 *dp, const u8 *last)
{
    const u8 *start = dp;
    if (dp >= last)
        return -1;
    int code = *dp++, mode = code >> 4, vq = code & 15, prim, second;
    int off = (c->y << 2) * pl->pitch + (c->x << 2);
    u8 *block = pl->px[st->sel] + off, *ref = NULL;
    if (!c->mv)
        ref = block - pl->pitch;                /* intra: the line above */
    else if (mode >= 10) {
        if (!copy_cell(st, pl, c))              /* the moved cell, deltas added in place */
            return -1;
    } else {
        if (!mv_inside(pl, c, c->mv[0], c->mv[1]))
            return -1;
        ref = pl->px[st->sel ^ 1] + off + c->mv[0] * pl->pitch + c->mv[1];
    }
    if (mode == 1 || mode == 4) {               /* two tables, alternate lines */
        code = st->alt_quant[vq];
        prim = (code >> 4) + st->cb_offset;
        second = (code & 15) + st->cb_offset;
    } else {
        vq += st->cb_offset;
        prim = second = vq;
    }
    if (prim >= 24 || second >= 24)
        return -1;
    const struct vq *delta[2] = { &vq_tab[second], &vq_tab[prim] };
    int swap[2] = { second >= 16, prim >= 16 };
    if (vq >= 8 && ref)
        for (int x = 0; x < c->w << 2; x++)
            ref[x] = requant[vq & 7][ref[x] & 127];
    int ok;
    switch (mode) {
    case 0: case 1: case 3: case 4:
        if (mode >= 3 && c->mv)
            return -1;
        ok = cell_data(c, block, ref, pl->pitch, 0, mode >= 3, mode, delta, swap, &dp, last);
        break;
    case 10: case 11:
        if (mode == 10 && !c->mv)
            ok = cell_data(c, block, ref, pl->pitch, 1, 1, mode, delta, swap, &dp, last);
        else if (mode == 11 && !c->mv)
            return -1;
        else
            ok = cell_data(c, block, block, pl->pitch, mode == 10, 1, mode, delta, swap, &dp, last);
        break;
    default:
        return -1;
    }
    return ok ? (int)(dp - start) : -1;
}

enum { H_SPLIT, V_SPLIT, INTRA_NULL, INTER_DATA };

static int split(int size) { return size > 2 ? ((size + 2) >> 2) << 1 : 1; }

static int cell_fits(const struct plane *pl, const struct cell *c)
{
    return c->x + c->w <= (pl->w >> 2) && c->y + c->h <= (pl->h >> 2);
}

/* returns 0 when done, -1 on bad data */
static int bintree(struct iv3 *st, struct plane *pl, int code, struct cell *parent, int depth, int strip)
{
    if (depth <= 0)
        return -1;
    struct cell c = *parent;
    if (code == H_SPLIT) {
        c.h = (short)split(parent->h);
        parent->y += c.h;
        parent->h -= c.h;
        if (parent->h <= 0 || c.h <= 0)
            return -1;
    } else if (code == V_SPLIT) {
        if (c.w > strip)
            c.w = (short)((c.w <= strip << 1 ? 1 : 2) * strip);
        else
            c.w = (short)split(parent->w);
        parent->x += c.w;
        parent->w -= c.w;
        if (parent->w <= 0 || c.w <= 0)
            return -1;
    }
    while (bits_left(st) >= 2) {
        resync(st);
        switch (code = (int)get_bits(st, 2)) {
        case H_SPLIT:
        case V_SPLIT:
            if (bintree(st, pl, code, &c, depth - 1, strip))
                return -1;
            break;
        case INTRA_NULL:
            if (!c.tree) {                      /* motion tree: intra from here */
                c.mv = NULL;
                c.tree = 1;
            } else {                            /* VQ tree: the cell is just copied */
                resync(st);
                if (get_bits(st, 2) >= 2 || !cell_fits(pl, &c) || !c.mv)
                    return -1;
                return copy_cell(st, pl, &c) ? 0 : -1;
            }
            break;
        case INTER_DATA:
            if (!c.tree) {                      /* motion tree: a motion vector index */
                if (!st->resync)
                    st->next = st->bits + ((st->pos + 7) >> 3);
                if (st->next >= st->last)
                    return -1;
                unsigned i = *st->next++;
                if (i >= st->nmv)
                    return -1;
                c.mv = st->mvs + 2 * i;
                c.tree = 1;
                advance(st, 8);
            } else {                            /* VQ tree: coded cell data */
                if (!st->resync)
                    st->next = st->bits + ((st->pos + 7) >> 3);
                if (!cell_fits(pl, &c))
                    return -1;
                int used = decode_cell(st, pl, &c, st->next, st->last);
                if (used < 0)
                    return -1;
                advance(st, used << 3);
                st->next += used;
                return 0;
            }
            break;
        }
    }
    return -1;
}

static int decode_plane(struct iv3 *st, struct plane *pl, const u8 *d, int size, int strip)
{
    if (size < 4)
        return -1;
    unsigned nmv = le32(d);
    d += 4;
    size -= 4;
    if (nmv > 256 || (int)nmv * 2 > size)
        return -1;
    st->nmv = nmv;
    st->mvs = (const signed char *)d;
    st->bits = d + nmv * 2;
    st->nbits = (u32)(size - (int)nmv * 2) << 3;
    st->pos = 0;
    st->skip = st->resync = 0;
    st->next = st->bits;
    st->last = d + size;
    struct cell c = { 0, 0, (short)(pl->w >> 2), (short)(pl->h >> 2), 0, NULL };
    return bintree(st, pl, INTRA_NULL, &c, 20, strip);
}

/* --- output ------------------------------------------------------------------- */

static void started(struct cinst *ci)
{
    struct iv3 *st = (struct iv3 *)ci->state;
    const struct vout *o = &ci->o;
    yuv_start(&st->rgb, o->bpp == 24 ? YUV_24 : o->bpp == 32 ? YUV_32 : o->r565 ? YUV_565 : YUV_555, 1);
}

static int level(int c) { return c < 0 ? 0 : c > 255 ? 5 : c * 5 / 255; }

static void make_tone(struct tone *t, int u, int v)
{
    int r = yuv_part_of(409, v), g = yuv_part_of(-100, u) + yuv_part_of(-208, v), b = yuv_part_of(516, u);
    for (int i = 0; i < 128 + DITHER_MAX; i++) {
        int l = yuv_part_of(298, 2 * i - 16);
        t->index[i] = (u8)DITHER_INDEX(level(l + r), level(l + g), level(l + b));
    }
    t->made = 1;
}

/* The picture to 8 bits. The dither is the same for red, green and blue, so
 * it can as well be added to the luma (dither_bias in its steps: 3, 14 and 19,
 * 8), and the index is one look-up in the table of the block's U and V. */
static void output8(const struct vout *o, struct iv3 *st, u8 *bits, int w, int h)
{
    const struct plane *py = &st->pl[0], *pu = &st->pl[1], *pv = &st->pl[2];
    const int step = o->topdown ? o->pitch : -o->pitch;
    if (!st->tones && !(st->tones = mem_alloc(1024 * sizeof(struct tone))))
        return;
    for (int y = 0; y < h; y += 4) {
        const u8 *ys = py->px[st->sel] + y * py->pitch;
        const u8 *us = pu->px[st->sel] + (y >> 2) * pu->pitch, *vs = pv->px[st->sel] + (y >> 2) * pv->pitch;
        u8 *d = vrow(o, bits, y);
        for (int x = 0; x < w; x += 4, ys += 4, d += 4) {
            unsigned u = *us++ >> 2 & 31, v = *vs++ >> 2 & 31;
            struct tone *t = &st->tones[u << 5 | v];
            if (!t->made)
                make_tone(t, (int)(u * 8 + 4) - 128, (int)(v * 8 + 4) - 128);
            const u8 *s = ys, *map = t->index;
            u8 *p = d;
            for (int r = 0; r < 4 && y + r < h; r += 2) {
                p[0] = map[s[0] + 3]; p[1] = map[s[1] + 14];
                p[2] = map[s[2] + 3]; p[3] = map[s[3] + 14];
                s += py->pitch;
                p += step;
                p[0] = map[s[0] + 19]; p[1] = map[s[1] + 8];
                p[2] = map[s[2] + 19]; p[3] = map[s[3] + 8];
                s += py->pitch;
                p += step;
            }
        }
    }
}

static void output(struct cinst *ci, struct iv3 *st, u8 *bits)
{
    const struct vout *o = &ci->o;
    const struct plane *py = &st->pl[0], *pu = &st->pl[1], *pv = &st->pl[2];
    const int w = imin(o->w, py->w), h = imin(o->h, py->h);
    if (o->bpp == 8) {
        output8(o, st, bits, w & ~3, h & ~1);
        return;
    }
    for (int y = 0; y < h; y++) {
        if (!(y & 3))
            yuv_chroma(&st->rgb, st->part, pu->px[st->sel] + (y >> 2) * pu->pitch, pv->px[st->sel] + (y >> 2) * pv->pitch, w, 2);
        yuv_luma(&st->rgb, vrow(o, bits, y), py->px[st->sel] + y * py->pitch, st->part, w);
    }
#ifdef __MMX__
    _mm_empty();
#endif
}

/* --- the codec ------------------------------------------------------------------ */

static int accepts(const BITMAPINFOHEADER *in)
{
    DWORD f = fcc_lower(in->biCompression);
    return (f == FCC('i', 'v', '3', '1') || f == FCC('i', 'v', '3', '2')) && in->biWidth >= 16 && in->biWidth <= MAX_W &&
           in->biHeight >= 16 && in->biHeight <= MAX_H;
}
static int native_bpp(const BITMAPINFOHEADER *in) { return 24; }
static u32 outputs(const BITMAPINFOHEADER *in) { return OUTF_ALL; }

#define FRMH 0x46524D48u                        /* 'FRMH' */
#define BS_8BIT_PEL 0x02
#define BS_MV_HALF 0x30

static LRESULT decode(struct cinst *ci, const u8 *src, u32 n, u8 *bits, int key)
{
    struct iv3 *st = (struct iv3 *)ci->state;
    (void)key;
    if (!InterlockedExchange(&requant_done, 1))
        build_requant();
    if (n >= 16 + 16 && (le32(src) ^ le32(src + 4) ^ le32(src + 12) ^ FRMH) == le32(src + 8) && le16(src + 16) == 32) {
        const u8 *hdr = src + 16;
        int flags = (int)le16(hdr + 2);
        u32 size = (le32(hdr + 4) + 7) >> 3;
        if (size != 16 && n >= 16 + 48) {
            if (size > n - 16)
                size = n - 16;
            int ph = (int)le16(hdr + 12), pw = (int)le16(hdr + 14);
            if (pw != st->w || ph != st->h) {
                if (pw & 3 || ph & 3 || !alloc_planes(st, pw, ph))
                    return ICERR_BADFORMAT;
            }
            u32 start[3] = { le32(hdr + 16), le32(hdr + 24), le32(hdr + 20) };   /* Y, U, V */
            u32 end[3];
            for (int j = 0; j < 3; j++) {
                end[j] = size;
                for (int i = 0; i < 3; i++)
                    if (start[i] < end[j] && start[i] > start[j])
                        end[j] = start[i];
            }
            int ok = !(flags & (BS_8BIT_PEL | BS_MV_HALF));
            for (int i = 0; i < 3; i++)
                if (start[i] >= size - 16 || start[i] < 48 || end[i] <= start[i])
                    ok = 0;
            if (ok) {
                st->cb_offset = hdr[8];
                st->alt_quant = hdr + 32;
                st->sel = flags >> 9 & 1;
                for (int p = 0; p < 3; p++)
                    decode_plane(st, &st->pl[p], hdr + start[p], (int)(end[p] - start[p]), p ? 10 : 40);
                st->have = 1;
            }
        }
    }
    if (st->have)                               /* null and bad frames repeat the last picture */
        output(ci, st, bits);
    return ICERR_OK;
}

static void cleanup(struct cinst *ci)
{
    struct iv3 *st = (struct iv3 *)ci->state;
    free_planes(st);
    mem_free(st->tones);
}

const struct vcodec codec_iv32 = {
    FCC('i', 'v', '3', '2'), "IV32", "Intel Indeo(R) Video R3.2",
    accepts, native_bpp, outputs, decode, started, cleanup, sizeof(struct iv3),
};
