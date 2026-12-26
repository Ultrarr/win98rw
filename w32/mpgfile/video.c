/* MPEG-1 video (ISO/IEC 11172-2): the index of the pictures and their
 * decoding. I, P and B pictures; D pictures are not decoded (shown as the
 * last anchor). Three picture buffers: the two anchors a B picture
 * predicts from, and the B picture. A frame is reached by decoding the
 * anchors from the I picture before it, or from the anchors already
 * decoded when frames are read in order.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mpg.h"
#include "vlc.h"
#include "block.h"

#define PICTURE 0x00
#define SEQUENCE 0xB3
#define SEQ_END 0xB7
#define GOP 0xB8

/* ------------------------------------------------------------ tables */

static const u8 zigzag[64] = {
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
};

static const u8 default_intra[64] = {   /* in raster order */
    8, 16, 19, 22, 26, 27, 29, 34, 16, 16, 22, 24, 27, 29, 34, 37, 19, 22, 26, 27, 29, 34, 34, 38, 22, 22, 26, 27, 29, 34, 37, 40,
    22, 26, 27, 29, 32, 35, 40, 48, 26, 27, 29, 32, 35, 40, 48, 58, 26, 27, 29, 34, 38, 46, 56, 69, 27, 29, 35, 38, 46, 56, 69, 83,
};

/* Lookup tables made from the codes: indexed by the next `bits` bits,
 * each entry the value << 5 | the code's length (0: no code). */
struct lut {
    int bits;
    u32 *t;
};
static struct lut l_mba, l_mbi, l_mbp, l_mbb, l_cbp, l_motion, l_dcl, l_dcc;

/* The coefficients' codes, looked up in two steps: by the next 8 bits if a
 * code of up to 8 bits can start there, else, after six zero bits, by the
 * next 16. An entry is the length with the sign bit (0: no code), the run
 * << 8 and the level << 16; level 0 is the end of the block or, 6 bits
 * long, the escape code. */
#define COEF_LONG 1024
static u32 coef_short[256], coef_long[COEF_LONG];

static LONG lut_state;                  /* 0 none, 1 building, 2 made */

static int lut_make(struct lut *l, const struct vlc *v, int bits)
{
    l->bits = bits;
    l->t = mem_alloc((1u << bits) * sizeof(u32));
    if (!l->t)
        return 0;
    for (; v->code; v++) {
        u32 len = strlen(v->code), c = 0;
        for (u32 i = 0; i < len; i++)
            c = c << 1 | (u32)(v->code[i] - '0');
        u32 lo = c << (bits - len), n = 1u << (bits - len);
        for (u32 k = 0; k < n; k++)
            l->t[lo + k] = (u32)v->value << 5 | len;
    }
    return 1;
}

static void coef_make(void)
{
    for (const struct vlc *v = t_coef; v->code; v++) {
        u32 len = strlen(v->code), c = 0, plain = v->value == C_EOB || v->value == C_ESC;
        for (u32 i = 0; i < len; i++)
            c = c << 1 | (u32)(v->code[i] - '0');
        u32 bits = len <= 8 ? 8 : 16, *t = len <= 8 ? coef_short : coef_long;
        u32 e = plain ? len : (len + 1) | ((u32)v->value & 0xFF00) | ((u32)v->value & 0xFF) << 16;
        for (u32 k = 0; k < 1u << (bits - len); k++)
            t[(c << (bits - len)) + k] = e;
    }
}

static int tables(void)
{
    static int ok;
    if (lut_state == 2)
        return ok;
    if (InterlockedCompareExchange(&lut_state, 1, 0) != 0) {
        while (lut_state != 2)
            Sleep(1);
        return ok;
    }
    coef_make();
    ok = lut_make(&l_mba, t_mba, 11) && lut_make(&l_mbi, t_mbtype_i, 2) && lut_make(&l_mbp, t_mbtype_p, 6) &&
         lut_make(&l_mbb, t_mbtype_b, 6) && lut_make(&l_cbp, t_cbp, 9) && lut_make(&l_motion, t_motion, 10) &&
         lut_make(&l_dcl, t_dc_luma, 7) && lut_make(&l_dcc, t_dc_chroma, 8);
    lut_state = 2;
    return ok;
}

/* the value of the next code, -1 if none */
static int vlc(struct bits *b, const struct lut *l)
{
    u32 e = l->t[bits_peek(b, l->bits)];
    if (!(e & 31))
        return -1;
    bits_skip(b, (int)(e & 31));
    return (int)(e >> 5);
}

/* ------------------------------------------------------------ index */

#define SCAN 32768
struct scan {                           /* reading the video stream in order */
    struct mfile *f;
    u8 buf[SCAN];
    u32 at, n;                          /* buf holds stream bytes at..at+n */
};

/* the next start code at or after *off: its byte after 00 00 01, -1 at the end */
static int next_start(struct scan *s, u32 *off)
{
    u32 o = *off;
    for (;;) {
        if (o < s->at || o + 4 > s->at + s->n) {
            s->at = o;
            s->n = es_read(s->f, &s->f->ves, o, s->buf, SCAN);
            if (s->n < 4)
                return -1;
        }
        const u8 *p = s->buf + (o - s->at), *end = s->buf + s->n - 3;
        while (p < end) {
            if (p[2] == 1 && !p[0] && !p[1]) {
                *off = s->at + (u32)(p - s->buf);
                return p[3];
            }
            p += p[2] ? 3 : 1;          /* a third byte other than 0 starts no code */
        }
        o = s->at + (u32)(p - s->buf);
    }
}

static const struct { DWORD rate, scale; } rates[16] = {
    { 25, 1 }, { 24000, 1001 }, { 24, 1 }, { 25, 1 }, { 30000, 1001 }, { 30, 1 }, { 50, 1 }, { 60000, 1001 }, { 60, 1 },
    { 25, 1 }, { 25, 1 }, { 25, 1 }, { 25, 1 }, { 25, 1 }, { 25, 1 }, { 25, 1 },
};

static int add_pic(struct video *v, u32 off, u32 seq, int type)
{
    if (!mem_room(&v->pic, v->npic, &v->cappic, sizeof *v->pic, 256))
        return 0;
    v->pic[v->npic++] = (struct pic){ .off = off, .seq = seq, .type = (u8)type };
    return 1;
}

int video_index(struct mfile *f)
{
    struct video *v = &f->v;
    struct scan *s = mem_alloc(sizeof *s);
    if (!s || !tables())
        return mem_free(s), 0;
    s->f = f;
    s->at = s->n = 0;
    u32 off = 0, seq = (u32)-1;
    int k;
    while ((k = next_start(s, &off)) >= 0) {
        /* a picture ends at the next picture, GOP or sequence code (its
         * slices and user data are inside it) */
        if ((k == PICTURE || k == SEQUENCE || k == SEQ_END || k == GOP || k > 0xB8) && v->npic &&
            !v->pic[v->npic - 1].size)
            v->pic[v->npic - 1].size = off - v->pic[v->npic - 1].off;
        if (k == SEQUENCE) {
            u8 h[8];
            if (es_read(f, &f->ves, off + 4, h, 8) < 8)
                break;
            if (seq == (u32)-1) {
                v->w = h[0] << 4 | h[1] >> 4;
                v->h = (h[1] & 15) << 8 | h[2];
                v->rate = rates[h[3] & 15].rate;
                v->scale = rates[h[3] & 15].scale;
            }
            seq = off;
        } else if (k == PICTURE && seq != (u32)-1) {
            u8 h[2];
            if (es_read(f, &f->ves, off + 4, h, 2) < 2 || !add_pic(v, off, seq, (h[1] >> 3) & 7)) {
                if (!v->npic)
                    break;
                v->npic--;
                break;
            }
        }
        off += 4;
    }
    if (v->npic && !v->pic[v->npic - 1].size)
        v->pic[v->npic - 1].size = f->ves.size - v->pic[v->npic - 1].off;
    mem_free(s);
    /* drop B pictures before the first I picture and anything before it */
    u32 first = 0;
    while (first < v->npic && v->pic[first].type != 1)
        first++;
    if (first == v->npic || v->w <= 0 || v->h <= 0 || v->w > 768 || v->h > 576)
        return 0;
    if (first)
        memmove(v->pic, v->pic + first, (v->npic - first) * sizeof *v->pic), v->npic -= first;
    /* B pictures right after the first I picture predict from an anchor
     * before it (an open GOP at the start): they cannot be decoded */
    u32 skip = 1;
    while (skip < v->npic && v->pic[skip].type == 3)
        skip++;
    if (skip > 1)
        memmove(v->pic + 1, v->pic + skip, (v->npic - skip) * sizeof *v->pic), v->npic -= skip - 1;
    /* display order: a B picture is shown when it is decoded, an anchor
     * when the next anchor comes (or at the end) */
    v->disp = mem_alloc(v->npic * sizeof(u32));
    if (!v->disp)
        return 0;
    int pending = -1;
    for (u32 i = 0; i < v->npic; i++) {
        if (v->pic[i].type == 3) {
            v->disp[v->nframes++] = i;
        } else {
            if (pending >= 0)
                v->disp[v->nframes++] = (u32)pending;
            pending = (int)i;
        }
    }
    if (pending >= 0)
        v->disp[v->nframes++] = (u32)pending;
    for (u32 i = 0; i < v->npic; i++)
        if (v->pic[i].size > v->maxpic)
            v->maxpic = v->pic[i].size;
    v->mbw = (v->w + 15) / 16;
    v->mbh = (v->h + 15) / 16;
    u32 ysize = (u32)v->mbw * 16 * (u32)v->mbh * 16;
    for (int i = 0; i < 3; i++) {
        v->buf[i] = mem_alloc_raw(ysize + ysize / 2);
        if (!v->buf[i])
            return 0;
        memset(v->buf[i], 16, ysize);
        memset(v->buf[i] + ysize, 128, ysize / 2);
    }
    v->data = mem_alloc_raw(v->maxpic + 16);
    v->fwd = v->bwd = -1;
    v->fwd_c = v->bwd_c = v->out_c = -1;
    v->seq_at = (u32)-1;
    return v->data != NULL;
}

void video_free(struct video *v)
{
    mem_free(v->pic);
    mem_free(v->disp);
    for (int i = 0; i < 3; i++)
        mem_free(v->buf[i]);
    mem_free(v->data);
    mem_free(v->rgb);
    mem_free(v->chroma);
}

/* ------------------------------------------------------------ pictures */

struct dec {
    struct block blk;
    struct video *v;
    struct bits b;
    int type;
    int full_fwd, full_bwd, rsize_fwd, rsize_bwd;
    int qscale;
    int dc[3];                          /* DC predictors: Y, Cb, Cr */
    int pmv[2][2];                      /* motion vector predictors: [fwd/bwd][x/y] */
    int mv[2][2];                       /* the last macroblock's vectors (half pels) */
    int last_type;                      /* the last macroblock's prediction (MB_FWD | MB_BWD) */
    u8 *cur, *ref_f, *ref_b;            /* Y of the pictures; Cb, Cr follow */
    int stride, ysize;
};

static void load_matrix(u8 *m, struct bits *b)
{
    for (int i = 0; i < 64; i++)
        m[zigzag[i]] = (u8)bits_get(b, 8);
}

/* the sequence header at off in force: its quantiser matrices */
static int use_sequence(struct mfile *f, u32 off)
{
    struct video *v = &f->v;
    if (v->seq_at == off)
        return 1;
    u8 h[8 + 64 + 64 + 16];
    memset(h, 0, sizeof h);
    if (es_read(f, &f->ves, off + 4, h, 8 + 128 + 1) < 8)
        return 0;
    struct bits b = { h, 0, 8 * 137 };
    bits_skip(&b, 64 - 2);              /* sizes, aspect, rate, bit rate, marker, vbv, constrained */
    if (bits_get(&b, 1))
        load_matrix(v->intra_q, &b);
    else
        memcpy(v->intra_q, default_intra, 64);
    if (bits_get(&b, 1))
        load_matrix(v->inter_q, &b);
    else
        memset(v->inter_q, 16, 64);
    v->seq_at = off;
    return 1;
}

/* a coefficient of the given size, dequantised, with its sign (0 or -1):
 * odd (mismatch control) and within 12 bits */
static inline short dequant(int size, int sign)
{
    if (size)
        size = (size - 1) | 1;
    if (size > 2047 - sign)
        size = 2047 - sign;
    return (short)((size ^ sign) - sign);
}

/* the sum of the DC's size code and its difference */
static int read_dc(struct dec *d, int i)
{
    struct bits *b = &d->b;
    int size = vlc(b, i < 4 ? &l_dcl : &l_dcc), diff = 0, c = i < 4 ? 0 : i - 3;
    if (size < 0)
        return 0;
    if (size) {
        diff = (int)bits_get(b, size);
        if (!(diff & (1 << (size - 1))))
            diff += 1 - (1 << size);
    }
    int dc = d->dc[c] + diff * 8;
    if (dc < 0 || dc > 2047)            /* only in a broken stream */
        dc = dc < 0 ? 0 : 2047;
    d->dc[c] = dc;
    d->blk.c[0] = (short)dc;
    return 1;
}

/* a block's coefficients into d->blk. A broken one (0) leaves some there. */
static int read_block(struct dec *d, int i, int intra)
{
    struct block *blk = &d->blk;
    const u8 *q = intra ? d->v->intra_q : d->v->inter_q, *p = d->b.p;
    const int scale = d->qscale, odd = !intra;
    int n = 0;                          /* the next place in the zigzag */
    u32 rows = 0, right = 0;
    if (intra) {
        if (!read_dc(d, i))
            return 0;
        n = rows = 1;
    }
    u32 pos = d->b.pos;
    if (!intra) {
        u32 v = load_be(p + (pos >> 3)) << (pos & 7);
        if (v >> 31) {                  /* the first coefficient: '1s' is (0, 1) */
            blk->c[0] = dequant((3 * scale * q[0]) >> 4, (int)(v << 1) >> 31);
            pos += 2;
            n = rows = 1;
        }
    }
    for (;;) {
        u32 v = load_be(p + (pos >> 3)) << (pos & 7);
        u32 e = v >= COEF_LONG << 16 ? coef_short[v >> 24] : coef_long[v >> 16];
        u32 len = e & 255;
        int run = (int)(e >> 8 & 255), level = (int)(e >> 16), sign;
        pos += len;
        if (level) {
            sign = (int)(v << (len - 1)) >> 31;
        } else if (len == 2) {
            break;
        } else if (len) {               /* the run in 6 bits, the level in 8 or 16 */
            v = load_be(p + (pos >> 3)) << (pos & 7);
            run = (int)(v >> 26);
            level = (int)(v << 6) >> 24;
            pos += 14;
            if (!(level & 127)) {
                level = (int)(v << 14 >> 24) + level * 2;
                pos += 8;
            }
            sign = level >> 31;
            level = (level ^ sign) - sign;
        } else {
            return 0;
        }
        n += run;
        if (n > 63)
            return 0;
        u32 z = zigzag[n++];
        blk->c[z] = dequant(((2 * level + odd) * scale * q[z]) >> 4, sign);
        rows |= 1u << (z >> 3);
        right |= z & 4;
    }
    d->b.pos = pos;
    blk->rows = rows;
    blk->right = (int)right;
    blk->last = n - 1;
    return pos <= d->b.end;
}

/* the plane, offset and stride of block i of macroblock (mx, my) */
static u8 *block_at(struct dec *d, u8 *pic, int i, int mx, int my, int *stride)
{
    int cs = d->stride / 2;
    if (i < 4) {
        *stride = d->stride;
        return pic + (my * 16 + (i >> 1) * 8) * d->stride + mx * 16 + (i & 1) * 8;
    }
    *stride = cs;
    u8 *plane = pic + d->ysize + (i == 5 ? d->ysize / 4 : 0);
    return plane + my * 8 * cs + mx * 8;
}

/* The prediction of an n x n block at (x, y) of plane src (w x h) moved by
 * (dx, dy) half pels, into dst, a plane of the same size; avg: averaged
 * with what is there. A vector out of the picture (the standard forbids
 * it, so only a broken stream has one) keeps the block inside. */
static void moved(u8 *dst, const u8 *src, int w, int h, int x, int y, int dx, int dy, int n, int avg)
{
    int fx = x + (dx >> 1), fy = y + (dy >> 1), hx = dx & 1, hy = dy & 1;
    if (fx < 0)
        fx = 0, hx = 0;
    if (fy < 0)
        fy = 0, hy = 0;
    if (fx + n + hx > w)
        fx = w - n - hx;
    if (fy + n + hy > h)
        fy = h - n - hy;
    predict(dst + y * w + x, src + fy * w + fx, w, hx, hy, n, avg);
}

/* the prediction of macroblock (mx, my) into the picture being decoded */
static void motion(struct dec *d, int mx, int my, int dir)
{
    int W = d->stride, H = d->ysize / d->stride, cs = W / 2, avg = 0;
    for (int k = 0; k < 2; k++) {
        if (!(dir & (k ? MB_BWD : MB_FWD)))
            continue;
        u8 *ref = k ? d->ref_b : d->ref_f;
        int vx = d->mv[k][0], vy = d->mv[k][1];
        moved(d->cur, ref, W, H, mx * 16, my * 16, vx, vy, 16, avg);
        for (int c = 0; c < 2; c++) {
            int plane = d->ysize + c * d->ysize / 4;
            moved(d->cur + plane, ref + plane, cs, H / 2, mx * 8, my * 8, vx / 2, vy / 2, 8, avg);
        }
        avg = 1;
    }
}

/* one motion vector component: pred is updated, the result in half pels */
static int motion_vector(struct dec *d, int *pred, int rsize, int full)
{
    int code = vlc(&d->b, &l_motion);
    if (code < 0)
        return 0;
    if (code && bits_get(&d->b, 1))
        code = -code;
    int f = 1 << rsize, delta = 0;
    if (code) {
        int r = rsize ? (int)bits_get(&d->b, rsize) : 0;
        delta = ((code < 0 ? -code : code) - 1) * f + r + 1;
        if (code < 0)
            delta = -delta;
    }
    int v = *pred + delta;
    if (v < -16 * f)
        v += 32 * f;
    else if (v > 16 * f - 1)
        v -= 32 * f;
    *pred = v;
    return full ? v * 2 : v;
}

static void copy_mb(struct dec *d, int mx, int my)     /* a skipped macroblock of a P picture */
{
    d->mv[0][0] = d->mv[0][1] = 0;
    motion(d, mx, my, MB_FWD);
}

static int slice(struct dec *d, int vpos)
{
    struct video *v = d->v;
    struct bits *b = &d->b;
    d->qscale = (int)bits_get(b, 5);
    while (bits_get(b, 1))              /* extra_information_slice */
        bits_skip(b, 8);
    int addr = (vpos - 1) * v->mbw - 1;
    d->dc[0] = d->dc[1] = d->dc[2] = 1024;
    memset(d->pmv, 0, sizeof d->pmv);
    memset(d->mv, 0, sizeof d->mv);
    d->last_type = 0;
    int first = 1;
    while (bits_left(b) > 0 && bits_peek(b, 23)) {
        int inc = 0, c;
        while ((c = vlc(b, &l_mba)) >= 34) {
            if (c == 35)
                inc += 33;
        }
        if (c < 0)
            return 0;
        inc += c;
        /* skipped macroblocks */
        if (!first) {
            for (int k = 1; k < inc; k++) {
                int a = addr + k;
                if (a >= v->mbw * v->mbh)
                    return 0;
                int mx = a % v->mbw, my = a / v->mbw;
                if (d->type == 2) {
                    copy_mb(d, mx, my);
                    d->pmv[0][0] = d->pmv[0][1] = 0;
                } else if (d->type == 3) {
                    motion(d, mx, my, d->last_type);
                }
            }
            if (inc > 1)
                d->dc[0] = d->dc[1] = d->dc[2] = 1024;
        }
        addr += inc;
        first = 0;
        if (addr >= v->mbw * v->mbh)
            return 0;
        int mx = addr % v->mbw, my = addr / v->mbw;
        int t = vlc(b, d->type == 1 ? &l_mbi : d->type == 2 ? &l_mbp : &l_mbb);
        if (t < 0)
            return 0;
        if (t & MB_QUANT)
            d->qscale = (int)bits_get(b, 5);
        if (t & MB_INTRA) {
            memset(d->pmv, 0, sizeof d->pmv);
            for (int i = 0; i < 6; i++) {
                if (!read_block(d, i, 1))
                    return 0;
                int stride;
                u8 *o = block_at(d, d->cur, i, mx, my, &stride);
                block_put(&d->blk, o, stride);
            }
            d->last_type = 0;
            continue;
        }
        d->dc[0] = d->dc[1] = d->dc[2] = 1024;
        if (t & MB_FWD) {
            d->mv[0][0] = motion_vector(d, &d->pmv[0][0], d->rsize_fwd, d->full_fwd);
            d->mv[0][1] = motion_vector(d, &d->pmv[0][1], d->rsize_fwd, d->full_fwd);
        } else if (d->type == 2) {      /* no motion compensation: a zero vector */
            d->pmv[0][0] = d->pmv[0][1] = 0;
            d->mv[0][0] = d->mv[0][1] = 0;
            t |= MB_FWD;
        }
        if (t & MB_BWD) {
            d->mv[1][0] = motion_vector(d, &d->pmv[1][0], d->rsize_bwd, d->full_bwd);
            d->mv[1][1] = motion_vector(d, &d->pmv[1][1], d->rsize_bwd, d->full_bwd);
        }
        d->last_type = t & (MB_FWD | MB_BWD);
        motion(d, mx, my, d->last_type);
        int cbp = 0;
        if (t & MB_PAT) {
            cbp = vlc(b, &l_cbp);
            if (cbp < 0)
                return 0;
        }
        for (int i = 0; i < 6; i++)
            if (cbp & (32 >> i)) {
                if (!read_block(d, i, 0))
                    return 0;
                int stride;
                u8 *o = block_at(d, d->cur, i, mx, my, &stride);
                block_add(&d->blk, o, stride);
            }
    }
    return 1;
}

/* decodes coded picture c into buffer out */
static int decode(struct mfile *f, u32 c, int out)
{
    struct video *v = &f->v;
    struct pic *p = &v->pic[c];
    if (!use_sequence(f, p->seq))
        return 0;
    u32 n = es_read(f, &f->ves, p->off, v->data, p->size);
    memset(v->data + n, 0, 16);
    struct dec *d = mem_alloc(sizeof *d);
    if (!d)
        return 0;
    d->v = v;
    d->b.p = v->data;
    d->b.pos = 32;
    d->b.end = n * 8;
    d->stride = v->mbw * 16;
    d->ysize = d->stride * v->mbh * 16;
    d->cur = v->buf[out];
    bits_skip(&d->b, 10);               /* temporal_reference */
    d->type = (int)bits_get(&d->b, 3);
    bits_skip(&d->b, 16);               /* vbv_delay */
    if (d->type == 2 || d->type == 3) {
        d->full_fwd = (int)bits_get(&d->b, 1);
        d->rsize_fwd = (int)bits_get(&d->b, 3) - 1;
    }
    if (d->type == 3) {
        d->full_bwd = (int)bits_get(&d->b, 1);
        d->rsize_bwd = (int)bits_get(&d->b, 3) - 1;
    }
    if (d->rsize_fwd < 0 || d->rsize_bwd < 0 || d->type < 1 || d->type > 3) {
        mem_free(d);
        return 0;
    }
    /* a P picture predicts from the newer anchor, a B picture from both */
    int rf = d->type == 3 ? v->fwd : v->bwd, rb = v->bwd;
    if (d->type != 1 && (rf < 0 || rb < 0))
        rf = rb = out;                  /* nothing to predict from: use itself (a broken stream) */
    d->ref_f = v->buf[rf < 0 ? out : rf];
    d->ref_b = v->buf[rb < 0 ? out : rb];
    /* the slices */
    for (;;) {
        /* to the next start code (on a byte boundary) */
        d->b.pos = (d->b.pos + 7) & ~7u;
        while (d->b.pos + 32 <= d->b.end && bits_peek(&d->b, 24) != 1)
            d->b.pos += 8;
        if (d->b.pos + 32 > d->b.end)
            break;
        u32 code = bits_peek(&d->b, 32) & 0xFF;
        d->b.pos += 32;
        if (code >= 0x01 && code <= 0xAF) {
            if ((int)code > v->mbh)
                continue;
            if (!slice(d, (int)code))
                memset(d->blk.c, 0, sizeof d->blk.c);

        } else if (code != 0xB2) {      /* user data is skipped, anything else ends */
            if (code != PICTURE || d->b.pos > 64)
                break;
        }
    }
    MMX_END();
    mem_free(d);
    return 1;
}

/* the buffer that is neither anchor */
static int free_buf(struct video *v)
{
    for (int i = 0; i < 3; i++)
        if (i != v->fwd && i != v->bwd)
            return i;
    return 0;
}

/* decodes anchor c (an I or P picture) after the anchors before it */
static int decode_anchor(struct mfile *f, u32 c)
{
    struct video *v = &f->v;
    if (v->bwd_c == (int)c)
        return 1;
    /* the previous anchor */
    int prev = (int)c - 1;
    while (prev >= 0 && v->pic[prev].type == 3)
        prev--;
    if (v->pic[c].type != 1 && v->bwd_c != prev) {
        /* start again from the I picture before c */
        int i = prev;
        while (i > 0 && v->pic[i].type != 1)
            i--;
        if (i < 0)
            i = 0;
        v->fwd = v->bwd = -1;
        v->fwd_c = v->bwd_c = -1;
        for (int k = i; k < (int)c; k++)
            if (v->pic[k].type != 3 && !decode_anchor(f, (u32)k))
                return 0;
    }
    int out = free_buf(v);
    if (v->pic[c].type == 4) {          /* D picture: keep the last anchor */
        if (v->bwd < 0)
            return 0;
        memcpy(v->buf[out], v->buf[v->bwd], (u32)v->mbw * 16 * v->mbh * 16 * 3 / 2);
    } else if (!decode(f, c, out)) {
        return 0;
    }
    /* the older anchor of B pictures after this one: the one before it,
     * if that is what we have */
    v->fwd = v->bwd_c == prev ? v->bwd : -1;
    v->fwd_c = v->bwd_c == prev ? v->bwd_c : -1;
    v->bwd = out;
    v->bwd_c = (int)c;
    v->out_c = -1;
    return 1;
}

/* the buffer holding coded picture c, decoding what it needs */
static int picture(struct mfile *f, u32 c)
{
    struct video *v = &f->v;
    if (v->pic[c].type != 3) {
        if (v->bwd_c == (int)c)
            return v->bwd;
        if (v->fwd_c == (int)c)
            return v->fwd;
        return decode_anchor(f, c) ? v->bwd : -1;
    }
    if (v->out_c == (int)c)
        return v->out_b;
    /* a B picture needs the two anchors before it */
    int a = (int)c - 1;
    while (a >= 0 && v->pic[a].type == 3)
        a--;
    int a2 = a - 1;
    while (a2 >= 0 && v->pic[a2].type == 3)
        a2--;
    if (a < 0)
        return -1;
    if (v->bwd_c != a || v->fwd_c != a2) {
        /* the older anchor first, so the newer one keeps it */
        if (a2 >= 0 && !decode_anchor(f, (u32)a2))
            return -1;
        if (!decode_anchor(f, (u32)a))
            return -1;
    }
    if (v->fwd < 0)
        return v->bwd;                  /* no older anchor (a B picture after the first I) */
    int out = free_buf(v);
    if (!decode(f, c, out))
        return -1;
    v->out_c = (int)c;
    v->out_b = out;
    return out;
}

int video_frame(struct mfile *f, u32 frame, u8 *dib, enum yuv_out out)
{
    struct video *v = &f->v;
    if (frame >= v->nframes)
        return 0;
    int k = picture(f, v->disp[frame]);
    if (k < 0)
        return 0;
    if (!v->rgb) {
        v->rgb = mem_alloc_raw(sizeof *v->rgb);
        v->chroma = mem_alloc_raw((u32)v->mbw * 2 * sizeof *v->chroma);
        if (!v->rgb || !v->chroma) {
            mem_free(v->rgb);
            mem_free(v->chroma);
            v->rgb = NULL;
            v->chroma = NULL;
            return 0;
        }
        yuv_start(v->rgb, out, 0);
    } else if (v->rgb->out != out) {
        yuv_start(v->rgb, out, 0);
    }
    int W = v->mbw * 16, ysize = W * v->mbh * 16;
    const u8 *y = v->buf[k], *cb = y + ysize, *cr = cb + ysize / 4;
    u32 line = video_line(v, out);
    u8 *o = dib + (u32)v->h * line;
    for (int row = 0; row < v->h; row++, y += W) {
        if (!(row & 1)) {
            yuv_chroma(v->rgb, v->chroma, cb, cr, v->w, 1);
            cb += W / 2;
            cr += W / 2;
        }
        o -= line;
        yuv_luma(v->rgb, o, y, v->chroma, v->w);
    }
    MMX_END();
    return 1;
}
