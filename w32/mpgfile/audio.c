/* MPEG-1 audio Layer II (ISO/IEC 11172-3): the index of the frames and
 * their decoding to 16-bit PCM. Mono, stereo, dual channel and joint
 * stereo (intensity above the bound), 32, 44.1 and 48 kHz. The synthesis
 * filter bank keeps its state from frame to frame; a frame read out of
 * order is decoded after the frame before it, so it starts the same way.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mpg.h"

static const int bitrates[16] = { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0 };
static const int srates[4] = { 44100, 48000, 32000, 0 };

/* the synthesis window D[0..256] of Table 3-B.3, in units of 2^-16; the
 * rest follows from D[512 - i] = -D[i] (D[i] for i a multiple of 64) */
static const int dwin[257] = {
    0, -1, -1, -1, -1, -1, -1, -2, -2, -2, -2, -3,
    -3, -4, -4, -5, -5, -6, -7, -7, -8, -9, -10, -11,
    -13, -14, -16, -17, -19, -21, -24, -26, -29, -31, -35, -38,
    -41, -45, -49, -53, -58, -63, -68, -73, -79, -85, -91, -97,
    -104, -111, -117, -125, -132, -139, -147, -154, -161, -169, -176, -183,
    -190, -196, -202, -208, 213, 218, 222, 225, 227, 228, 228, 227,
    224, 221, 215, 208, 200, 189, 177, 163, 146, 127, 106, 83,
    57, 29, -2, -36, -72, -111, -153, -197, -244, -294, -347, -401,
    -459, -519, -581, -645, -711, -779, -848, -919, -991, -1064, -1137, -1210,
    -1283, -1356, -1428, -1498, -1567, -1634, -1698, -1759, -1817, -1870, -1919, -1962,
    -2001, -2032, -2057, -2075, -2085, -2087, -2080, -2063, 2037, 2000, 1952, 1893,
    1822, 1739, 1644, 1535, 1414, 1280, 1131, 970, 794, 605, 402, 185,
    -45, -288, -545, -814, -1095, -1388, -1692, -2006, -2330, -2663, -3004, -3351,
    -3705, -4063, -4425, -4788, -5153, -5517, -5879, -6237, -6589, -6935, -7271, -7597,
    -7910, -8209, -8491, -8755, -8998, -9219, -9416, -9585, -9727, -9838, -9916, -9959,
    -9966, -9935, -9863, -9750, -9592, -9389, -9139, -8840, -8492, -8092, -7640, -7134,
    6574, 5959, 5288, 4561, 3776, 2935, 2037, 1082, 70, -998, -2122, -3300,
    -4533, -5818, -7154, -8540, -9975, -11455, -12980, -14548, -16155, -17799, -19478, -21189,
    -22929, -24694, -26482, -28289, -30112, -31947, -33791, -35640, -37489, -39336, -41176, -43006,
    -44821, -46617, -48390, -50137, -51853, -53534, -55178, -56778, -58333, -59838, -61289, -62684,
    -64019, -65290, -66494, -67629, -68692, -69679, -70590, -71420, -72169, -72835, -73415, -73908,
    -74313, -74630, -74856, -74992, 75038,
};

/* the quantisation classes of Table 3-B.2: the number of steps for each
 * allocation; 3, 5 and 9 steps come in groups of three samples */
static const u16 cls_a0[16] = { 0, 3, 7, 15, 31, 63, 127, 255, 511, 1023, 2047, 4095, 8191, 16383, 32767, 65535 };
static const u16 cls_a1[16] = { 0, 3, 5, 7, 9, 15, 31, 63, 127, 255, 511, 1023, 2047, 4095, 8191, 65535 };
static const u16 cls_a2[8] = { 0, 3, 5, 7, 9, 15, 31, 65535 };
static const u16 cls_a3[4] = { 0, 3, 5, 65535 };
static const u16 cls_c0[16] = { 0, 3, 5, 9, 15, 31, 63, 127, 255, 511, 1023, 2047, 4095, 8191, 16383, 32767 };
static const u16 cls_c1[8] = { 0, 3, 5, 9, 15, 31, 63, 127 };

static float window[512];               /* D[i] */
static float ncos[32][16];              /* cos(m(2k + 1) pi / 64), m = 16..31, 49..64 (synth) */
static float scf[64];                   /* 2 * 2^(-i/3) */
static LONG made;

static double cosine(double x)          /* cos x for |x| < 100: no libm here */
{
    const double pi2 = 6.283185307179586476925;
    while (x > 3.141592653589793)
        x -= pi2;
    while (x < -3.141592653589793)
        x += pi2;
    double x2 = x * x, t = 1, s = 1;
    for (int n = 1; n < 20; n++) {
        t *= -x2 / ((2 * n - 1) * (2 * n));
        s += t;
    }
    return s;
}

static void make_tables(void)
{
    if (made == 2)
        return;
    if (InterlockedCompareExchange(&made, 1, 0) != 0) {
        while (made != 2)
            Sleep(1);
        return;
    }
    for (int i = 0; i <= 256; i++)
        window[i] = (float)dwin[i] / 65536.0f;
    for (int i = 1; i < 256; i++)
        window[512 - i] = (i & 63) ? -window[i] : window[i];
    for (int i = 0; i < 32; i++)
        for (int k = 0; k < 16; k++)
            ncos[i][k] = (float)cosine((i < 16 ? 16 + i : 33 + i) * (2 * k + 1) * 3.141592653589793 / 64);
    double s = 2.0;
    for (int i = 0; i < 63; i++, s *= 0.79370052598409973738)
        scf[i] = (float)s;
    scf[63] = 0;
    made = 2;
}

struct hdr {
    int bitrate, rate, pad, mode, ext, crc, size, nch;
};

static int parse_header(u32 h, struct hdr *o)
{
    if ((h >> 21) != 0x7FF || ((h >> 19) & 3) != 3 || ((h >> 17) & 3) != 2)
        return 0;                       /* sync, MPEG-1, Layer II */
    o->crc = !((h >> 16) & 1);
    o->bitrate = bitrates[(h >> 12) & 15];
    o->rate = srates[(h >> 10) & 3];
    o->pad = (h >> 9) & 1;
    o->mode = (h >> 6) & 3;
    o->ext = (h >> 4) & 3;
    if (!o->bitrate || !o->rate)
        return 0;                       /* free format is not supported */
    o->size = 144000 * o->bitrate / o->rate + o->pad;
    o->nch = o->mode == 3 ? 1 : 2;
    return 1;
}

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

int audio_index(struct mfile *f)
{
    struct audio *a = &f->a;
    u8 b[4];
    u32 off = 0, lost = 0;
    while (es_read(f, &f->aes, off, b, 4) == 4) {
        struct hdr h;
        if (!parse_header(be32(b), &h)) {
            if (++lost > 65536)
                break;
            off++;
            continue;
        }
        lost = 0;
        if (off + (u32)h.size > f->aes.size)
            break;
        if (!a->frames) {
            a->rate = h.rate;
            a->channels = h.nch;
            a->bitrate = h.bitrate;
        } else if (h.rate != a->rate || h.nch != a->channels) {
            off += (u32)h.size;         /* a frame that does not fit the stream */
            continue;
        }
        if (!mem_room(&a->at, a->frames, &a->capat, sizeof *a->at, 256))
            return 0;
        a->at[a->frames++] = off;
        off += (u32)h.size;
    }
    a->last = -1;
    make_tables();
    return a->frames > 0;
}

/* 32 new subband samples of channel ch into 32 PCM samples (every
 * `step`-th of out) */
static void synth(struct audio *a, int ch, const float *s, s16 *out, int step)
{
    float *v = a->v[ch];
    int o = a->voff[ch] = (a->voff[ch] - 64) & 1023;
    /* v[i] = the sum of s[k] cos((16 + i)(2k + 1) pi / 64), i = 0..63. The
     * cosines of k and 31 - k are equal for even i and opposite for odd i;
     * v[16] = 0, v[32 - i] = -v[i] and v[96 - i] = v[i]. */
    float even[16], odd[16];
    for (int k = 0; k < 16; k++) {
        even[k] = s[k] + s[31 - k];
        odd[k] = s[k] - s[31 - k];
    }
    float *t = v + o;                   /* o is a multiple of 64 */
    t[16] = 0;
    for (int r = 0; r < 32; r++) {
        int i = r < 16 ? r : 17 + r;
        const float *n = ncos[r], *in = i & 1 ? odd : even;
        float sum = 0;
        for (int k = 0; k < 16; k++)
            sum += n[k] * in[k];
        t[i] = sum;
        if (i < 16)
            t[32 - i] = -sum;
        else if (i > 32 && i < 48)
            t[96 - i] = sum;
    }
    for (int j = 0; j < 32; j++) {
        float sum = 0;
        for (int i = 0; i < 8; i++) {
            sum += window[j + 64 * i] * v[(o + 128 * i + j) & 1023];
            sum += window[j + 64 * i + 32] * v[(o + 128 * i + 96 + j) & 1023];
        }
        int x = (int)(sum * 32768.0f + (sum >= 0 ? 0.5f : -0.5f));
        out[j * step] = (s16)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
    }
}

static int decode_frame(struct mfile *f, u32 k)
{
    struct audio *a = &f->a;
    u32 off = a->at[k];
    u8 *d = a->frame;
    memset(d, 0, sizeof a->frame);
    if (es_read(f, &f->aes, off, d, 4) < 4)
        return 0;
    struct hdr h;
    if (!parse_header(be32(d), &h) || h.size > (int)sizeof a->frame - 8)
        return 0;
    if (es_read(f, &f->aes, off, d, (u32)h.size) < (u32)h.size)
        return 0;
    struct bits b = { d, 32, (u32)h.size * 8 };
    if (h.crc)
        bits_skip(&b, 16);
    /* the allocation table (3-B.2a to d) by the bit rate of a channel */
    int per = h.bitrate / h.nch, sblimit, nbal[32];
    const u16 *cls[32];
    if (per == 32 || per == 48) {
        sblimit = h.rate == 32000 ? 12 : 8;
        for (int i = 0; i < 32; i++)
            nbal[i] = i < 2 ? 4 : 3, cls[i] = i < 2 ? cls_c0 : cls_c1;
    } else {
        sblimit = per <= 80 || h.rate == 48000 ? 27 : 30;
        for (int i = 0; i < 32; i++) {
            nbal[i] = i < 11 ? 4 : i < 23 ? 3 : 2;
            cls[i] = i < 3 ? cls_a0 : i < 11 ? cls_a1 : i < 23 ? cls_a2 : cls_a3;
        }
    }
    int nch = h.nch, bound = h.mode == 1 ? (h.ext + 1) * 4 : sblimit;
    if (bound > sblimit)
        bound = sblimit;
    int alloc[2][32], scfsi[2][32], sf[2][32][3];
    memset(alloc, 0, sizeof alloc);
    for (int sb = 0; sb < sblimit; sb++)
        for (int ch = 0; ch < nch; ch++) {
            if (sb >= bound && ch == 1) {
                alloc[1][sb] = alloc[0][sb];
                continue;
            }
            alloc[ch][sb] = (int)bits_get(&b, nbal[sb]);
        }
    for (int sb = 0; sb < sblimit; sb++)
        for (int ch = 0; ch < nch; ch++)
            scfsi[ch][sb] = alloc[ch][sb] ? (int)bits_get(&b, 2) : 0;
    for (int sb = 0; sb < sblimit; sb++)
        for (int ch = 0; ch < nch; ch++) {
            int *s = sf[ch][sb];
            if (!alloc[ch][sb]) {
                s[0] = s[1] = s[2] = 63;
                continue;
            }
            switch (scfsi[ch][sb]) {
            case 0: s[0] = (int)bits_get(&b, 6); s[1] = (int)bits_get(&b, 6); s[2] = (int)bits_get(&b, 6); break;
            case 1: s[0] = s[1] = (int)bits_get(&b, 6); s[2] = (int)bits_get(&b, 6); break;
            case 2: s[0] = s[1] = s[2] = (int)bits_get(&b, 6); break;
            default: s[0] = (int)bits_get(&b, 6); s[1] = s[2] = (int)bits_get(&b, 6); break;
            }
        }
    /* the samples: 12 granules of 3 per subband */
    float sam[2][3][32];
    for (int gr = 0; gr < 12; gr++) {
        memset(sam, 0, sizeof sam);
        for (int sb = 0; sb < sblimit; sb++)
            for (int ch = 0; ch < nch; ch++) {
                if (sb >= bound && ch == 1) {
                    /* intensity: the same codes, channel 1's own scale factor */
                    if (alloc[0][sb]) {
                        float r = scf[sf[1][sb][gr >> 2]] / scf[sf[0][sb][gr >> 2]];
                        if (sf[0][sb][gr >> 2] == 63)
                            r = 0;
                        for (int i = 0; i < 3; i++)
                            sam[1][i][sb] = sam[0][i][sb] * r;
                    }
                    continue;
                }
                int al = alloc[ch][sb];
                if (!al)
                    continue;
                int L = cls[sb][al], c[3];
                if (L == 3 || L == 5 || L == 9) {
                    int code = (int)bits_get(&b, L == 3 ? 5 : L == 5 ? 7 : 10);
                    for (int i = 0; i < 3; i++)
                        c[i] = code % L, code /= L;
                } else {
                    int nb = 0;
                    while ((1 << nb) < L + 1)
                        nb++;
                    for (int i = 0; i < 3; i++)
                        c[i] = (int)bits_get(&b, nb);
                }
                float m = scf[sf[ch][sb][gr >> 2]];
                for (int i = 0; i < 3; i++)
                    sam[ch][i][sb] = (float)(2 * c[i] - (L - 1)) / (float)L * m;
            }
        for (int i = 0; i < 3; i++)
            for (int ch = 0; ch < a->channels; ch++)
                synth(a, ch, sam[nch == 1 ? 0 : ch][i], a->pcm + (gr * 3 + i) * 32 * a->channels + ch, a->channels);
    }
    return 1;
}

int audio_frame(struct mfile *f, u32 k)
{
    struct audio *a = &f->a;
    if (k >= a->frames)
        return 0;
    if (a->last == (int)k)
        return 1;
    if (a->last != (int)k - 1) {
        /* a jump: start the filter bank afresh one frame before */
        memset(a->v, 0, sizeof a->v);
        a->voff[0] = a->voff[1] = 0;
        if (k > 0)
            decode_frame(f, k - 1);
    }
    a->last = -1;
    if (!decode_frame(f, k))
        return 0;
    a->last = (int)k;
    return 1;
}
