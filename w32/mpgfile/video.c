/* MPEG-1 video (ISO/IEC 11172-2): the index of the pictures and their
 * decoding. I, P and B pictures; D pictures are not decoded (shown as the
 * last anchor). Three picture buffers: the two anchors a B picture
 * predicts from, and the B picture. A frame is reached by decoding the
 * anchors from the I picture before it, or from the anchors already
 * decoded when frames are read in order.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mpg.h"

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

struct vlc {
    const char *code;                   /* the bits, '0' and '1' */
    int value;
};

/* B.1 macroblock_address_increment: 34 stuffing, 35 escape */
static const struct vlc t_mba[] = {
    { "1", 1 }, { "011", 2 }, { "010", 3 }, { "0011", 4 }, { "0010", 5 }, { "00011", 6 }, { "00010", 7 },
    { "0000111", 8 }, { "0000110", 9 }, { "00001011", 10 }, { "00001010", 11 }, { "00001001", 12 },
    { "00001000", 13 }, { "00000111", 14 }, { "00000110", 15 }, { "0000010111", 16 }, { "0000010110", 17 },
    { "0000010101", 18 }, { "0000010100", 19 }, { "0000010011", 20 }, { "0000010010", 21 },
    { "00000100011", 22 }, { "00000100010", 23 }, { "00000100001", 24 }, { "00000100000", 25 },
    { "00000011111", 26 }, { "00000011110", 27 }, { "00000011101", 28 }, { "00000011100", 29 },
    { "00000011011", 30 }, { "00000011010", 31 }, { "00000011001", 32 }, { "00000011000", 33 },
    { "00000001111", 34 }, { "00000001000", 35 }, { NULL, 0 },
};

/* B.2 macroblock_type, as flags */
#define MB_QUANT 1
#define MB_FWD 2
#define MB_BWD 4
#define MB_PAT 8
#define MB_INTRA 16
static const struct vlc t_mbtype_i[] = { { "1", MB_INTRA }, { "01", MB_INTRA | MB_QUANT }, { NULL, 0 } };
static const struct vlc t_mbtype_p[] = {
    { "1", MB_FWD | MB_PAT }, { "01", MB_PAT }, { "001", MB_FWD }, { "00011", MB_INTRA },
    { "00010", MB_QUANT | MB_FWD | MB_PAT }, { "00001", MB_QUANT | MB_PAT }, { "000001", MB_QUANT | MB_INTRA }, { NULL, 0 },
};
static const struct vlc t_mbtype_b[] = {
    { "10", MB_FWD | MB_BWD }, { "11", MB_FWD | MB_BWD | MB_PAT }, { "010", MB_BWD }, { "011", MB_BWD | MB_PAT },
    { "0010", MB_FWD }, { "0011", MB_FWD | MB_PAT }, { "00011", MB_INTRA },
    { "00010", MB_QUANT | MB_FWD | MB_BWD | MB_PAT }, { "000011", MB_QUANT | MB_FWD | MB_PAT },
    { "000010", MB_QUANT | MB_BWD | MB_PAT }, { "000001", MB_QUANT | MB_INTRA }, { NULL, 0 },
};

/* B.3 coded_block_pattern */
static const struct vlc t_cbp[] = {
    { "111", 60 }, { "1101", 4 }, { "1100", 8 }, { "1011", 16 }, { "1010", 32 }, { "10011", 12 }, { "10010", 48 },
    { "10001", 20 }, { "10000", 40 }, { "01111", 28 }, { "01110", 44 }, { "01101", 52 }, { "01100", 56 },
    { "01011", 1 }, { "01010", 61 }, { "01001", 2 }, { "01000", 62 }, { "001111", 24 }, { "001110", 36 },
    { "001101", 3 }, { "001100", 63 }, { "0010111", 5 }, { "0010110", 9 }, { "0010101", 17 }, { "0010100", 33 },
    { "0010011", 6 }, { "0010010", 10 }, { "0010001", 18 }, { "0010000", 34 }, { "00011111", 7 }, { "00011110", 11 },
    { "00011101", 19 }, { "00011100", 35 }, { "00011011", 13 }, { "00011010", 49 }, { "00011001", 21 }, { "00011000", 41 },
    { "00010111", 14 }, { "00010110", 50 }, { "00010101", 22 }, { "00010100", 42 }, { "00010011", 15 }, { "00010010", 51 },
    { "00010001", 23 }, { "00010000", 43 }, { "00001111", 25 }, { "00001110", 37 }, { "00001101", 26 }, { "00001100", 38 },
    { "00001011", 29 }, { "00001010", 45 }, { "00001001", 53 }, { "00001000", 57 }, { "00000111", 30 }, { "00000110", 46 },
    { "00000101", 54 }, { "00000100", 58 }, { "000000111", 31 }, { "000000110", 47 }, { "000000101", 55 },
    { "000000100", 59 }, { "000000011", 27 }, { "000000010", 39 }, { NULL, 0 },
};

/* B.4 motion_code, without its sign bit */
static const struct vlc t_motion[] = {
    { "1", 0 }, { "01", 1 }, { "001", 2 }, { "0001", 3 }, { "000011", 4 }, { "0000101", 5 }, { "0000100", 6 },
    { "0000011", 7 }, { "000001011", 8 }, { "000001010", 9 }, { "000001001", 10 }, { "0000010001", 11 },
    { "0000010000", 12 }, { "0000001111", 13 }, { "0000001110", 14 }, { "0000001101", 15 }, { "0000001100", 16 },
    { NULL, 0 },
};

/* B.5a, B.5b dct_dc_size */
static const struct vlc t_dc_luma[] = {
    { "100", 0 }, { "00", 1 }, { "01", 2 }, { "101", 3 }, { "110", 4 }, { "1110", 5 }, { "11110", 6 },
    { "111110", 7 }, { "1111110", 8 }, { NULL, 0 },
};
static const struct vlc t_dc_chroma[] = {
    { "00", 0 }, { "01", 1 }, { "10", 2 }, { "110", 3 }, { "1110", 4 }, { "11110", 5 }, { "111110", 6 },
    { "1111110", 7 }, { "11111110", 8 }, { NULL, 0 },
};

/* B.5c-f dct_coeff_next, without the sign bit: run << 8 | level; EOB
 * and escape below */
#define C_EOB 0xFFFF
#define C_ESC 0xFFFE
#define RL(r, l) ((r) << 8 | (l))
static const struct vlc t_coef[] = {
    { "10", C_EOB }, { "000001", C_ESC }, { "11", RL(0, 1) }, { "011", RL(1, 1) }, { "0100", RL(0, 2) }, { "0101", RL(2, 1) },
    { "00101", RL(0, 3) }, { "00111", RL(3, 1) }, { "00110", RL(4, 1) }, { "000110", RL(1, 2) }, { "000111", RL(5, 1) },
    { "000101", RL(6, 1) }, { "000100", RL(7, 1) }, { "0000110", RL(0, 4) }, { "0000100", RL(2, 2) }, { "0000111", RL(8, 1) },
    { "0000101", RL(9, 1) }, { "00100110", RL(0, 5) }, { "00100001", RL(0, 6) }, { "00100101", RL(1, 3) },
    { "00100100", RL(3, 2) }, { "00100111", RL(10, 1) }, { "00100011", RL(11, 1) }, { "00100010", RL(12, 1) },
    { "00100000", RL(13, 1) }, { "0000001010", RL(0, 7) }, { "0000001100", RL(1, 4) }, { "0000001011", RL(2, 3) },
    { "0000001111", RL(4, 2) }, { "0000001001", RL(5, 2) }, { "0000001110", RL(14, 1) }, { "0000001101", RL(15, 1) },
    { "0000001000", RL(16, 1) }, { "000000011101", RL(0, 8) }, { "000000011000", RL(0, 9) }, { "000000010011", RL(0, 10) },
    { "000000010000", RL(0, 11) }, { "000000011011", RL(1, 5) }, { "000000010100", RL(2, 4) }, { "000000011100", RL(3, 3) },
    { "000000010010", RL(4, 3) }, { "000000011110", RL(6, 2) }, { "000000010101", RL(7, 2) }, { "000000010001", RL(8, 2) },
    { "000000011111", RL(17, 1) }, { "000000011010", RL(18, 1) }, { "000000011001", RL(19, 1) }, { "000000010111", RL(20, 1) },
    { "000000010110", RL(21, 1) }, { "0000000011010", RL(0, 12) }, { "0000000011001", RL(0, 13) },
    { "0000000011000", RL(0, 14) }, { "0000000010111", RL(0, 15) }, { "0000000010110", RL(1, 6) },
    { "0000000010101", RL(1, 7) }, { "0000000010100", RL(2, 5) }, { "0000000010011", RL(3, 4) },
    { "0000000010010", RL(5, 3) }, { "0000000010001", RL(9, 2) }, { "0000000010000", RL(10, 2) },
    { "0000000011111", RL(22, 1) }, { "0000000011110", RL(23, 1) }, { "0000000011101", RL(24, 1) },
    { "0000000011100", RL(25, 1) }, { "0000000011011", RL(26, 1) }, { "00000000011111", RL(0, 16) },
    { "00000000011110", RL(0, 17) }, { "00000000011101", RL(0, 18) }, { "00000000011100", RL(0, 19) },
    { "00000000011011", RL(0, 20) }, { "00000000011010", RL(0, 21) }, { "00000000011001", RL(0, 22) },
    { "00000000011000", RL(0, 23) }, { "00000000010111", RL(0, 24) }, { "00000000010110", RL(0, 25) },
    { "00000000010101", RL(0, 26) }, { "00000000010100", RL(0, 27) }, { "00000000010011", RL(0, 28) },
    { "00000000010010", RL(0, 29) }, { "00000000010001", RL(0, 30) }, { "00000000010000", RL(0, 31) },
    { "000000000011000", RL(0, 32) }, { "000000000010111", RL(0, 33) }, { "000000000010110", RL(0, 34) },
    { "000000000010101", RL(0, 35) }, { "000000000010100", RL(0, 36) }, { "000000000010011", RL(0, 37) },
    { "000000000010010", RL(0, 38) }, { "000000000010001", RL(0, 39) }, { "000000000010000", RL(0, 40) },
    { "000000000011111", RL(1, 8) }, { "000000000011110", RL(1, 9) }, { "000000000011101", RL(1, 10) },
    { "000000000011100", RL(1, 11) }, { "000000000011011", RL(1, 12) }, { "000000000011010", RL(1, 13) },
    { "000000000011001", RL(1, 14) }, { "0000000000010011", RL(1, 15) }, { "0000000000010010", RL(1, 16) },
    { "0000000000010001", RL(1, 17) }, { "0000000000010000", RL(1, 18) }, { "0000000000010100", RL(6, 3) },
    { "0000000000011010", RL(11, 2) }, { "0000000000011001", RL(12, 2) }, { "0000000000011000", RL(13, 2) },
    { "0000000000010111", RL(14, 2) }, { "0000000000010110", RL(15, 2) }, { "0000000000010101", RL(16, 2) },
    { "0000000000011111", RL(27, 1) }, { "0000000000011110", RL(28, 1) }, { "0000000000011101", RL(29, 1) },
    { "0000000000011100", RL(30, 1) }, { "0000000000011011", RL(31, 1) }, { NULL, 0 },
};

/* Lookup tables made from the codes: indexed by the next `bits` bits,
 * each entry the value << 5 | the code's length (0: no code). */
struct lut {
    int bits;
    u32 *t;
};
static struct lut l_mba, l_mbi, l_mbp, l_mbb, l_cbp, l_motion, l_dcl, l_dcc, l_coef;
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

static int tables(void)
{
    if (lut_state == 2)
        return 1;
    if (InterlockedCompareExchange(&lut_state, 1, 0) != 0) {
        while (lut_state != 2)
            Sleep(1);
        return l_coef.t != NULL;
    }
    int ok = lut_make(&l_mba, t_mba, 11) && lut_make(&l_mbi, t_mbtype_i, 2) && lut_make(&l_mbp, t_mbtype_p, 6) &&
             lut_make(&l_mbb, t_mbtype_b, 6) && lut_make(&l_cbp, t_cbp, 9) && lut_make(&l_motion, t_motion, 10) &&
             lut_make(&l_dcl, t_dc_luma, 7) && lut_make(&l_dcc, t_dc_chroma, 8) && lut_make(&l_coef, t_coef, 16);
    if (!ok)
        l_coef.t = NULL;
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

struct scan {                           /* reading the video stream in order */
    struct mfile *f;
    u32 off;
    u8 buf[4096];
    u32 at, n;                          /* buf holds stream bytes at..at+n */
};

static int scan_byte(struct scan *s, u32 off)
{
    if (off < s->at || off >= s->at + s->n) {
        s->at = off;
        s->n = es_read(s->f, &s->f->ves, off, s->buf, sizeof s->buf);
        if (!s->n)
            return -1;
    }
    return s->buf[off - s->at];
}

/* the next start code at or after *off: its byte after 00 00 01, -1 at the end */
static int next_start(struct scan *s, u32 *off)
{
    u32 o = *off;
    int a = scan_byte(s, o), b = scan_byte(s, o + 1), c;
    if (a < 0 || b < 0)
        return -1;
    for (;; o++) {
        c = scan_byte(s, o + 2);
        if (c < 0)
            return -1;
        if (a == 0 && b == 0 && c == 1) {
            int k = scan_byte(s, o + 3);
            if (k < 0)
                return -1;
            *off = o;
            return k;
        }
        a = b;
        b = c;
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
    s->n = 0;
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
}

/* ------------------------------------------------------------ IDCT */

/* A separable integer IDCT (the Chen-Wang factorisation with 11-bit
 * cosines), accurate to the IEEE 1180 limits MPEG-1 asks for. */
#define W1 2841                         /* 2048 sqrt2 cos(pi/16) */
#define W2 2676                         /* 2048 sqrt2 cos(2pi/16) */
#define W3 2408
#define W5 1609
#define W6 1108
#define W7 565

/* 181/256 = sqrt2/2; wraps around (garbage, not undefined behaviour) on
 * the out-of-range coefficients only a broken stream has */
static inline int mul181(int v) { return (int)((u32)v * 181u); }

static void idct_row(int *b)
{
    int x0, x1 = b[4] * 2048, x2 = b[6], x3 = b[2], x4 = b[1], x5 = b[7], x6 = b[5], x7 = b[3], x8;
    if (!(x1 | x2 | x3 | x4 | x5 | x6 | x7)) {
        b[0] = b[1] = b[2] = b[3] = b[4] = b[5] = b[6] = b[7] = b[0] * 8;
        return;
    }
    x0 = b[0] * 2048 + 128;
    x8 = W7 * (x4 + x5);
    x4 = x8 + (W1 - W7) * x4;
    x5 = x8 - (W1 + W7) * x5;
    x8 = W3 * (x6 + x7);
    x6 = x8 - (W3 - W5) * x6;
    x7 = x8 - (W3 + W5) * x7;
    x8 = x0 + x1;
    x0 -= x1;
    x1 = W6 * (x3 + x2);
    x2 = x1 - (W2 + W6) * x2;
    x3 = x1 + (W2 - W6) * x3;
    x1 = x4 + x6;
    x4 -= x6;
    x6 = x5 + x7;
    x5 -= x7;
    x7 = x8 + x3;
    x8 -= x3;
    x3 = x0 + x2;
    x0 -= x2;
    x2 = (mul181(x4 + x5) + 128) >> 8;
    x4 = (mul181(x4 - x5) + 128) >> 8;
    b[0] = (x7 + x1) >> 8;
    b[1] = (x3 + x2) >> 8;
    b[2] = (x0 + x4) >> 8;
    b[3] = (x8 + x6) >> 8;
    b[4] = (x8 - x6) >> 8;
    b[5] = (x0 - x4) >> 8;
    b[6] = (x3 - x2) >> 8;
    b[7] = (x7 - x1) >> 8;
}

static inline int clip_res(int v) { return v < -256 ? -256 : v > 255 ? 255 : v; }

static void idct_col(int *b)
{
    int x0, x1 = b[32] * 256, x2 = b[48], x3 = b[16], x4 = b[8], x5 = b[56], x6 = b[40], x7 = b[24], x8;
    if (!(x1 | x2 | x3 | x4 | x5 | x6 | x7)) {
        int v = clip_res((b[0] + 32) >> 6);
        for (int i = 0; i < 64; i += 8)
            b[i] = v;
        return;
    }
    x0 = b[0] * 256 + 8192;
    x8 = W7 * (x4 + x5) + 4;
    x4 = (x8 + (W1 - W7) * x4) >> 3;
    x5 = (x8 - (W1 + W7) * x5) >> 3;
    x8 = W3 * (x6 + x7) + 4;
    x6 = (x8 - (W3 - W5) * x6) >> 3;
    x7 = (x8 - (W3 + W5) * x7) >> 3;
    x8 = x0 + x1;
    x0 -= x1;
    x1 = W6 * (x3 + x2) + 4;
    x2 = (x1 - (W2 + W6) * x2) >> 3;
    x3 = (x1 + (W2 - W6) * x3) >> 3;
    x1 = x4 + x6;
    x4 -= x6;
    x6 = x5 + x7;
    x5 -= x7;
    x7 = x8 + x3;
    x8 -= x3;
    x3 = x0 + x2;
    x0 -= x2;
    x2 = (mul181(x4 + x5) + 128) >> 8;
    x4 = (mul181(x4 - x5) + 128) >> 8;
    b[0] = clip_res((x7 + x1) >> 14);
    b[8] = clip_res((x3 + x2) >> 14);
    b[16] = clip_res((x0 + x4) >> 14);
    b[24] = clip_res((x8 + x6) >> 14);
    b[32] = clip_res((x8 - x6) >> 14);
    b[40] = clip_res((x0 - x4) >> 14);
    b[48] = clip_res((x3 - x2) >> 14);
    b[56] = clip_res((x7 - x1) >> 14);
}

static void idct(int *b)
{
    for (int i = 0; i < 64; i += 8)
        idct_row(b + i);
    for (int i = 0; i < 8; i++)
        idct_col(b + i);
}

static inline u8 clip8(int v) { return (u8)(v & ~255 ? v < 0 ? 0 : 255 : v); }

/* ------------------------------------------------------------ pictures */

struct dec {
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
    int blk[64];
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

/* a block's coefficients into d->blk (raster order, dequantised) */
static int read_block(struct dec *d, int i, int intra)
{
    struct bits *b = &d->b;
    int *blk = d->blk;
    memset(blk, 0, sizeof d->blk);
    const u8 *q = intra ? d->v->intra_q : d->v->inter_q;
    int n = 0;
    if (intra) {
        int size = vlc(b, i < 4 ? &l_dcl : &l_dcc);
        if (size < 0)
            return 0;
        int diff = 0;
        if (size) {
            diff = (int)bits_get(b, size);
            if (!(diff & (1 << (size - 1))))
                diff += 1 - (1 << size);
        }
        int c = i < 4 ? 0 : i - 3;
        d->dc[c] += diff * 8;
        if (d->dc[c] < 0 || d->dc[c] > 2047)    /* only in a broken stream */
            d->dc[c] = d->dc[c] < 0 ? 0 : 2047;
        blk[0] = d->dc[c];
        n = 1;
    } else if (bits_peek(b, 1)) {       /* the first coefficient: '1s' is (0, 1) */
        bits_skip(b, 1);
        int level = bits_get(b, 1) ? -1 : 1;
        int v = ((2 * level + (level > 0 ? 1 : -1)) * d->qscale * q[0]) / 16;
        if (v && !(v & 1))
            v -= v > 0 ? 1 : -1;
        blk[0] = v < -2048 ? -2048 : v > 2047 ? 2047 : v;
        n = 1;
    }
    for (;;) {
        int c = vlc(b, &l_coef);
        if (c < 0)
            return 0;
        if (c == C_EOB)
            break;
        int run, level;
        if (c == C_ESC) {
            run = (int)bits_get(b, 6);
            level = (int)bits_get(b, 8);
            if (level == 0)
                level = (int)bits_get(b, 8);
            else if (level == 128)
                level = (int)bits_get(b, 8) - 256;
            else if (level > 128)
                level -= 256;
        } else {
            run = c >> 8;
            level = c & 255;
            if (bits_get(b, 1))
                level = -level;
        }
        n += run;
        if (n > 63)
            return 0;
        int z = zigzag[n], v;
        if (intra)
            v = (2 * level * d->qscale * q[z]) / 16;
        else
            v = ((2 * level + (level > 0 ? 1 : -1)) * d->qscale * q[z]) / 16;
        if (v && !(v & 1))              /* mismatch control: odd values */
            v -= v > 0 ? 1 : -1;
        blk[z] = v < -2048 ? -2048 : v > 2047 ? 2047 : v;
        n++;
        if (bits_left(b) <= 0)
            return 0;
    }
    return 1;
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

static void put_intra(struct dec *d, int i, int mx, int my)
{
    int st;
    u8 *o = block_at(d, d->cur, i, mx, my, &st);
    idct(d->blk);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            o[y * st + x] = clip8(d->blk[y * 8 + x]);
}

static void add_block(struct dec *d, int i, int mx, int my)
{
    int st;
    u8 *o = block_at(d, d->cur, i, mx, my, &st);
    idct(d->blk);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            o[y * st + x] = clip8(o[y * st + x] + d->blk[y * 8 + x]);
}

/* four pixels at a time, each rounded as (a + b + 1) >> 1 and
 * (a + b + c + d + 2) >> 2 */
static inline u32 px4(const u8 *p) { u32 v; __builtin_memcpy(&v, p, 4); return v; }
static inline u32 mean2(u32 a, u32 b) { return (a | b) - (((a ^ b) & 0xFEFEFEFEu) >> 1); }
static inline u32 mean4(u32 a, u32 b, u32 c, u32 d)
{
    const u32 low = 0x03030303u, high = 0x3F3F3F3Fu;
    return ((a >> 2) & high) + ((b >> 2) & high) + ((c >> 2) & high) + ((d >> 2) & high) +
           ((((a & low) + (b & low) + (c & low) + (d & low) + 0x02020202u) >> 2) & low);
}

/* the prediction of an n x n block at (x, y) of plane src (w x h) moved
 * by (dx, dy) half pels, into dst; avg: average with what is there */
static void predict(u8 *dst, int dstride, const u8 *src, int sstride, int w, int h, int x, int y, int dx, int dy,
                    int n, int avg)
{
    int fx = x + (dx >> 1), fy = y + (dy >> 1), hx = dx & 1, hy = dy & 1;
    /* a vector outside the picture: keep the block inside (the standard
     * forbids it, so only broken streams get here) */
    if (fx < 0)
        fx = 0, hx = 0;
    if (fy < 0)
        fy = 0, hy = 0;
    if (fx + n + hx > w)
        fx = w - n - hx;
    if (fy + n + hy > h)
        fy = h - n - hy;
    const u8 *s = src + fy * sstride + fx;
    for (int j = 0; j < n; j++, s += sstride, dst += dstride)
        for (int i = 0; i < n; i += 4) {
            u32 p = px4(s + i);
            if (hx && hy)
                p = mean4(p, px4(s + i + 1), px4(s + i + sstride), px4(s + i + sstride + 1));
            else if (hx || hy)
                p = mean2(p, px4(s + i + (hx ? 1 : sstride)));
            if (avg)
                p = mean2(px4(dst + i), p);
            __builtin_memcpy(dst + i, &p, 4);
        }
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
        predict(d->cur + my * 16 * W + mx * 16, W, ref, W, W, H, mx * 16, my * 16, vx, vy, 16, avg);
        int cx = vx / 2, cy = vy / 2;
        for (int c = 0; c < 2; c++) {
            u8 *cp = d->ysize + c * d->ysize / 4 + d->cur, *rp = d->ysize + c * d->ysize / 4 + ref;
            predict(cp + my * 8 * cs + mx * 8, cs, rp, cs, cs, H / 2, mx * 8, my * 8, cx, cy, 8, avg);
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
                put_intra(d, i, mx, my);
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
                add_block(d, i, mx, my);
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
            slice(d, (int)code);
        } else if (code != 0xB2) {      /* user data is skipped, anything else ends */
            if (code != PICTURE || d->b.pos > 64)
                break;
        }
    }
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

int video_frame(struct mfile *f, u32 frame, u8 *dib)
{
    struct video *v = &f->v;
    if (frame >= v->nframes)
        return 0;
    int k = picture(f, v->disp[frame]);
    if (k < 0)
        return 0;
    const u8 *Y = v->buf[k];
    int W = v->mbw * 16, ysize = W * v->mbh * 16;
    const u8 *U = Y + ysize, *V = U + ysize / 4;
    u32 line = ((u32)v->w * 3 + 3) & ~3u;
    for (int y = 0; y < v->h; y++) {
        u8 *o = dib + (u32)(v->h - 1 - y) * line;
        const u8 *py = Y + y * W, *pu = U + (y >> 1) * (W / 2), *pv = V + (y >> 1) * (W / 2);
        for (int x = 0; x < v->w; x += 2) {
            /* BT.601 YCbCr (16-235) to RGB, in 8.8 fixed point; Cb and Cr are for two pixels */
            int cb = *pu++ - 128, cr = *pv++ - 128;
            int r = 409 * cr + 128, g = -100 * cb - 208 * cr + 128, b = 516 * cb + 128;
            for (int k = x; k < x + 2 && k < v->w; k++, o += 3) {
                int l = 298 * (py[k] - 16);
                o[2] = clip8((l + r) >> 8);
                o[1] = clip8((l + g) >> 8);
                o[0] = clip8((l + b) >> 8);
            }
        }
    }
    return 1;
}
