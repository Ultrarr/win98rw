/* MPEG audio Layers II and III to 16-bit PCM (mpa.h), written from ISO/IEC
 * 11172-3 and 13818-3. Layer II: mono, stereo, dual channel and joint
 * stereo (intensity above the bound), 32, 44.1 and 48 kHz. Layer III: all
 * of it at nine sample rates, except free format.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifdef MPG_HOST
#include "../../tests/host/mpghost.h"
#endif
#include "mpa.h"
#include "mpahuff.h"

static const u16 kbps2[16] = { 0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0 };
static const u16 kbps3[2][16] = {
    { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 },
    { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 },
};
static const u16 srates[4] = { 44100, 48000, 32000, 0 };

int mpa_header(u32 h, struct mpa_hdr *o)
{
    int id = (int)(h >> 19) & 3, layer = 4 - ((int)(h >> 17) & 3), br = (int)(h >> 12) & 15;
    if ((h >> 21) != 0x7FF || id == 1 || (layer != 2 && layer != 3) || br == 15 || !srates[(h >> 10) & 3])
        return 0;
    o->layer = layer;
    o->version = id == 3 ? 0 : id == 2 ? 1 : 2;
    if (layer == 2 && (o->version || !br))
        return 0;
    o->crc = !((h >> 16) & 1);
    o->kbps = layer == 2 ? kbps2[br] : kbps3[o->version > 0][br];
    o->rate = srates[(h >> 10) & 3] >> o->version;
    o->pad = (h >> 9) & 1;
    o->mode = (h >> 6) & 3;
    o->ext = (h >> 4) & 3;
    o->nch = o->mode == 3 ? 1 : 2;
    o->samples = o->version ? 576 : 1152;
    o->size = o->samples * 125 * o->kbps / o->rate + o->pad;
    return 1;
}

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
static float twocos[32];                /* [n + k]: 2 cos((2k + 1) pi / 4n), n = 2, 4, 8, 16 (half_dct) */
static float scf[64];                   /* 2 * 2^(-i/3) */
static void layer3_tables(void);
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
        while (*(volatile LONG *)&made != 2)
            Sleep(1);
        return;
    }
    for (int i = 0; i <= 256; i++)
        window[i] = (float)dwin[i] / 65536.0f;
    for (int i = 1; i < 256; i++)
        window[512 - i] = (i & 63) ? -window[i] : window[i];
    for (int n = 2; n <= 16; n *= 2)
        for (int k = 0; k < n; k++)
            twocos[n + k] = (float)(2 * cosine((2 * k + 1) * 3.141592653589793 / (4 * n)));
    double s = 2.0;
    for (int i = 0; i < 63; i++, s *= 0.79370052598409973738)
        scf[i] = (float)s;
    scf[63] = 0;
    layer3_tables();
    *(volatile LONG *)&made = 2;
}

void mpa_reset(struct mpa *a)
{
    make_tables();
    memset(a->v, 0, sizeof a->v);
    memset(a->over, 0, sizeof a->over);
    a->voff[0] = a->voff[1] = a->nover[0] = a->nover[1] = a->nres = 0;
}

/* The sums x[m] = the sum of x[k] cos(m (2k + 1) pi / 2n), k = 0..n - 1, in
 * place. The even ones are those of the folded half as long row, the odd
 * ones come from its other half: with a = (2k + 1) pi / 2n
 * 2 cos a cos (2m + 1)a = cos 2ma + cos (2m + 2)a makes neighbours add up. */
static inline __attribute__((always_inline)) void half_dct(float *x, int n, void (*half)(float *))
{
    float even[16], odd[16];
    const float *c = twocos + n / 2;
    for (int k = 0; k < n / 2; k++) {
        float a = x[k], b = x[n - 1 - k];
        even[k] = a + b;
        odd[k] = (a - b) * c[k];
    }
    half(even);
    half(odd);
    float last = odd[0] * 0.5f;
    x[0] = even[0];
    x[1] = last;
    for (int k = 1; k < n / 2; k++) {
        x[2 * k] = even[k];
        x[2 * k + 1] = last = odd[k] - last;
    }
}
static void dct4(float *x)
{
    const float *c = twocos + 2;
    float a = x[0] + x[3], b = x[1] + x[2], d = (x[0] - x[3]) * c[0], e = (x[1] - x[2]) * c[1];
    x[0] = a + b;
    x[2] = (a - b) * 0.70710678f;
    x[1] = (d + e) * 0.5f;
    x[3] = (d - e) * 0.70710678f - x[1];
}
static void dct8(float *x) { half_dct(x, 8, dct4); }
static void dct16(float *x) { half_dct(x, 16, dct8); }
static void dct32(float *x) { half_dct(x, 32, dct16); }

/* 32 new subband samples (spoiled) of channel ch into 32 PCM samples (every
 * `step`-th of out) */
static void synth(struct mpa *a, int ch, float *s, s16 *out, int step)
{
    /* the last 16 vectors of 64, twice after each other, so that they can
     * be read in a row from any one on */
    int o = a->voff[ch] = (a->voff[ch] - 64) & 1023;
    float *v = a->v[ch] + o;
    /* v[i] = the sum of s[k] cos((16 + i)(2k + 1) pi / 64), i = 0..63: with
     * m = 16 + i below 32 the sums as they are, and
     * cos (64 - m)x = -cos mx for these x */
    dct32(s);
    v[16] = 0;
    v[48] = -s[0];
    for (int i = 0; i < 16; i++) {
        v[i] = s[16 + i];
        v[32 - i] = -s[16 + i];
    }
    for (int i = 1; i < 16; i++)
        v[48 - i] = v[48 + i] = -s[i];
    memcpy(v + 1024, v, 64 * sizeof *v);
    const float *w = window;
    for (int j = 0; j < 32; j++, v++, w++) {
        float sum = 0;
#define TWO(i) sum += w[64 * (i)] * v[128 * (i)]; sum += w[64 * (i) + 32] * v[128 * (i) + 96]
        TWO(0); TWO(1); TWO(2); TWO(3); TWO(4); TWO(5); TWO(6); TWO(7);
#undef TWO
        /* to the nearest integer: the lowest bits of a float of this size */
        union { float f; int i; } near_int;
        near_int.f = sum * 32768.0f + 12582912.0f;
        int x = near_int.i;             /* 0x4B400000 is 0; what is out of range compares right too */
        out[j * step] = (s16)(x > 0x4B407FFF ? 32767 : x < 0x4B3F8000 ? -32768 : x - 0x4B400000);
    }
}

static int layer2(struct mpa *a, struct bits *b, const struct mpa_hdr *h, s16 *pcm)
{
    /* the allocation table (3-B.2a to d) by the bit rate of a channel */
    int per = h->kbps / h->nch, sblimit, nbal[32];
    const u16 *cls[32];
    if (per == 32 || per == 48) {
        sblimit = h->rate == 32000 ? 12 : 8;
        for (int i = 0; i < 32; i++)
            nbal[i] = i < 2 ? 4 : 3, cls[i] = i < 2 ? cls_c0 : cls_c1;
    } else {
        sblimit = per <= 80 || h->rate == 48000 ? 27 : 30;
        for (int i = 0; i < 32; i++) {
            nbal[i] = i < 11 ? 4 : i < 23 ? 3 : 2;
            cls[i] = i < 3 ? cls_a0 : i < 11 ? cls_a1 : i < 23 ? cls_a2 : cls_a3;
        }
    }
    int nch = h->nch, bound = h->mode == 1 ? (h->ext + 1) * 4 : sblimit;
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
            alloc[ch][sb] = (int)bits_get(b, nbal[sb]);
        }
    for (int sb = 0; sb < sblimit; sb++)
        for (int ch = 0; ch < nch; ch++)
            scfsi[ch][sb] = alloc[ch][sb] ? (int)bits_get(b, 2) : 0;
    for (int sb = 0; sb < sblimit; sb++)
        for (int ch = 0; ch < nch; ch++) {
            int *s = sf[ch][sb];
            if (!alloc[ch][sb]) {
                s[0] = s[1] = s[2] = 63;
                continue;
            }
            switch (scfsi[ch][sb]) {
            case 0: s[0] = (int)bits_get(b, 6); s[1] = (int)bits_get(b, 6); s[2] = (int)bits_get(b, 6); break;
            case 1: s[0] = s[1] = (int)bits_get(b, 6); s[2] = (int)bits_get(b, 6); break;
            case 2: s[0] = s[1] = s[2] = (int)bits_get(b, 6); break;
            default: s[0] = (int)bits_get(b, 6); s[1] = s[2] = (int)bits_get(b, 6); break;
            }
        }
    u8 bits[2][32];                     /* of a sample */
    for (int sb = 0; sb < sblimit; sb++)
        for (int ch = 0; ch < nch; ch++) {
            int n = 0;
            while (alloc[ch][sb] && (1 << n) < cls[sb][alloc[ch][sb]] + 1)
                n++;
            bits[ch][sb] = (u8)n;
        }
    /* the samples: 12 granules of 3 per subband */
    float sam[2][3][32];
    for (int gr = 0; gr < 12; gr++) {
        if (b->pos > b->end)
            return 0;                   /* damaged */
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
                    int code = (int)bits_get(b, L == 3 ? 5 : L == 5 ? 7 : 10);
                    for (int i = 0; i < 3; i++)
                        c[i] = code % L, code /= L;
                } else {
                    for (int i = 0; i < 3; i++)
                        c[i] = (int)bits_get(b, bits[ch][sb]);
                }
                float m = scf[sf[ch][sb][gr >> 2]] / (float)L;
                for (int i = 0; i < 3; i++)
                    sam[ch][i][sb] = (float)(2 * c[i] - (L - 1)) * m;
            }
        for (int i = 0; i < 3; i++)
            for (int ch = 0; ch < nch; ch++)
                synth(a, ch, sam[ch][i], pcm + (gr * 3 + i) * 32 * nch + ch, nch);
    }
    return 1;
}

/* ----------------------------------------------------------- Layer III */

/* the widths of the scale factor bands, long and short (Table 3-B.8 and
 * those of ISO/IEC 13818-3), by version and sample rate; 16, 11.025 and
 * 12 kHz share theirs */
static const u8 band_long[7][22] = {
    { 4, 4, 4, 4, 4, 4, 6, 6, 8, 8, 10, 12, 16, 20, 24, 28, 34, 42, 50, 54, 76, 158 },          /* 44.1 */
    { 4, 4, 4, 4, 4, 4, 6, 6, 6, 8, 10, 12, 16, 18, 22, 28, 34, 40, 46, 54, 54, 192 },          /* 48 */
    { 4, 4, 4, 4, 4, 4, 6, 6, 8, 10, 12, 16, 20, 24, 30, 38, 46, 56, 68, 84, 102, 26 },         /* 32 */
    { 6, 6, 6, 6, 6, 6, 8, 10, 12, 14, 16, 20, 24, 28, 32, 38, 46, 52, 60, 68, 58, 54 },        /* 22.05 */
    { 6, 6, 6, 6, 6, 6, 8, 10, 12, 14, 16, 18, 22, 26, 32, 38, 46, 54, 62, 70, 76, 36 },        /* 24 */
    { 6, 6, 6, 6, 6, 6, 8, 10, 12, 14, 16, 20, 24, 28, 32, 38, 46, 52, 60, 68, 58, 54 },        /* 16 */
    { 12, 12, 12, 12, 12, 12, 16, 20, 24, 28, 32, 40, 48, 56, 64, 76, 90, 2, 2, 2, 2, 2 },      /* 8 */
};
static const u8 band_short[7][13] = {
    { 4, 4, 4, 4, 6, 8, 10, 12, 14, 18, 22, 30, 56 },
    { 4, 4, 4, 4, 6, 6, 10, 12, 14, 16, 20, 26, 66 },
    { 4, 4, 4, 4, 6, 8, 12, 16, 20, 26, 34, 42, 12 },
    { 4, 4, 4, 6, 6, 8, 10, 14, 18, 26, 32, 42, 18 },
    { 4, 4, 4, 6, 8, 10, 12, 14, 18, 24, 32, 44, 12 },
    { 4, 4, 4, 6, 8, 10, 12, 14, 18, 24, 30, 40, 18 },
    { 8, 8, 8, 12, 16, 20, 24, 28, 36, 2, 2, 2, 26 },
};
static const u8 pretab[22] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 3, 2, 0 };
static const u8 slens[2][16] = { { 0, 0, 0, 0, 3, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4 }, { 0, 1, 2, 3, 0, 1, 2, 3, 1, 2, 3, 1, 2, 3, 2, 3 } };
/* how many scale factors have each of the four lengths: long, short and
 * mixed blocks; the first row is MPEG-1's, the others are those of the
 * low sample rates by the range of scalefac_compress */
static const u8 sf_groups[7][3][4] = {
    { { 6, 5, 5, 5 }, { 9, 9, 9, 9 }, { 8, 9, 9, 9 } },
    { { 6, 5, 5, 5 }, { 9, 9, 9, 9 }, { 6, 9, 9, 9 } },
    { { 6, 5, 7, 3 }, { 9, 9, 12, 6 }, { 6, 9, 12, 6 } },
    { { 11, 10, 0, 0 }, { 18, 18, 0, 0 }, { 15, 18, 0, 0 } },
    { { 7, 7, 7, 0 }, { 12, 12, 12, 0 }, { 6, 15, 12, 0 } },
    { { 6, 6, 6, 3 }, { 12, 9, 9, 6 }, { 6, 12, 9, 6 } },
    { { 8, 8, 5, 0 }, { 15, 12, 9, 0 }, { 6, 18, 9, 0 } },
};
#define SF_SHORT 24                     /* where the short blocks' scale factors are in mpa.sf */

static const float alias_cs[8] = { 0.857492926f, 0.881741997f, 0.949628649f, 0.983314592f, 0.995517816f, 0.999160558f, 0.999899195f, 0.999993155f };
static const float alias_ca[8] = { -0.514495755f, -0.471731969f, -0.313377454f, -0.181913200f, -0.094574193f, -0.040965583f, -0.014198569f, -0.003699975f };

/* The decoding tree of a Huffman code as tables: the first step looks at
 * HUFF_FIRST bits, each further one at HUFF_NEXT. An entry is the bits it
 * uses up << 8 and the symbol, or HUFF_LINK and where the next table is. */
#define HUFF_FIRST 6
#define HUFF_NEXT 3
#define HUFF_LINK 0x8000
#define HUFF_ROOM 4320           /* what these tables take, exactly */
static u16 huff[HUFF_ROOM];
static u16 huff_at[34];
static const u8 linbits[32] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 6, 8, 10, 13, 4, 5, 6, 7, 8, 9, 11, 13 };

static float pow43[129];                /* i^(4/3) */
static float pow43_2[8];                /* 2^(4i/3) */
static float quarter[4];                /* 2^(i/4) */
static float win36[2][4][36];           /* the windows; [1]: with the odd samples negated, for odd subbands */
static float win12[12];
static float cos18[18], cos9[9], cos6[6], cos3[3];     /* 2 cos((2k + 1) pi / 4n) */

static double cube_root(double x)
{
    double r = x > 1 ? x / 3 + 1 : 1;
    for (int i = 0; i < 40; i++)
        r -= (r * r * r - x) / (3 * r * r);
    return r;
}

static void huff_tables(void)
{
    u32 used = 0;
    const u16 *w = huff_words;
    for (u32 t = 0; t < sizeof huff_list / sizeof huff_list[0]; t++) {
        huff_at[huff_list[t].table] = (u16)used;
        u32 root = used, code = 0;      /* the word, as its first 24 bits */
        used += 1 << HUFF_FIRST;
        for (int i = 0; i < huff_list[t].words; i++, w++) {
            int len = *w >> 8, at = 0, n = HUFF_FIRST;
            u32 tab = root;
            while (len - at > n) {      /* down to the table where it ends */
                u16 *e = &huff[tab + ((code >> (24 - at - n)) & ((1u << n) - 1))];
                if (!*e) {
                    *e = (u16)(HUFF_LINK | used);
                    used += 1 << HUFF_NEXT;
                }
                tab = *e & 0x7FFF;
                at += n;
                n = HUFF_NEXT;
            }
            u32 first = (code >> (24 - at - n)) & ((1u << n) - 1);
            for (u32 k = 0; k < 1u << (n - (len - at)); k++)
                huff[tab + first + k] = (u16)((len - at) << 8 | (*w & 0xFF));
            code += 1u << (24 - len);
        }
    }
    for (int t = 17; t < 32; t++)
        if (t != 24)
            huff_at[t] = huff_at[t < 24 ? 16 : 24];
}

static void layer3_tables(void)
{
    const double pi = 3.141592653589793;
    huff_tables();
    for (int i = 0; i < 129; i++)
        pow43[i] = (float)(i * cube_root(i));
    double p = 1;
    for (int i = 0; i < 8; i++, p *= 2.5198420997897463295)
        pow43_2[i] = (float)p;
    p = 1;
    for (int i = 0; i < 4; i++, p *= 1.1892071150027210667)
        quarter[i] = (float)p;
#define SINE(x) cosine((x) - pi / 2)
    for (int i = 0; i < 12; i++)
        win12[i] = (float)SINE(pi / 12 * (i + 0.5));
    for (int i = 0; i < 36; i++) {
        double s36 = SINE(pi / 36 * (i + 0.5));
        win36[0][0][i] = (float)s36;
        win36[0][1][i] = (float)(i < 18 ? s36 : i < 24 ? 1 : i < 30 ? SINE(pi / 12 * (i - 18 + 0.5)) : 0);
        win36[0][3][i] = (float)(i < 6 ? 0 : i < 12 ? SINE(pi / 12 * (i - 6 + 0.5)) : i < 18 ? 1 : s36);
    }
    for (int w = 0; w < 4; w++)
        for (int i = 0; i < 36; i++)
            win36[1][w][i] = i & 1 ? -win36[0][w][i] : win36[0][w][i];
    for (int k = 0; k < 18; k++)
        cos18[k] = (float)(2 * cosine((2 * k + 1) * pi / 72));
    for (int k = 0; k < 9; k++)
        cos9[k] = (float)(2 * cosine((2 * k + 1) * pi / 36));
    for (int k = 0; k < 6; k++)
        cos6[k] = (float)(2 * cosine((2 * k + 1) * pi / 24));
    for (int k = 0; k < 3; k++)
        cos3[k] = (float)(2 * cosine((2 * k + 1) * pi / 12));
}

/* 2^(q/4) */
static float power(int q)
{
    union { int i; float f; } u;
    u.i = (127 + (q >> 2)) << 23;
    return u.f * quarter[q & 3];
}

static float large43(int x)             /* x^(4/3), x > 128 */
{
    int s = 1;
    while ((x + (1 << s >> 1)) >> s > 128)
        s++;
    int base = (x + (1 << s >> 1)) >> s;
    float f = (float)(x - (base << s)) / (float)(base << s);       /* |f| < 1/128 */
    float r = pow43[base] * (1.0f + f * (1.33333333f + f * 0.22222222f));
    for (; s > 7; s -= 7)
        r *= pow43_2[7];
    return r * pow43_2[s];
}

struct granule {
    int part23, big, gain, compress, block, mixed, table[3], sub[3], end[2], pre, scale, count1;
    int kind;                           /* 0 long, 1 short, 2 mixed blocks */
};
struct band {                           /* a scale factor band, or one window of it */
    u16 end;                            /* line after it, in the order of the bit stream */
    u8 sf;                              /* its scale factor in mpa.sf */
    u8 win;                             /* window + 1; 0: a long block */
};
#define MAX_BANDS 40                    /* 13 x 3 and one for the end */

/* the bands of a granule in the order of the bit stream; their count */
static int make_bands(struct band *b, int sr, int kind)
{
    int n = 0, at = 0;
    int nlong = kind == 0 ? 22 : kind == 1 ? 0 : sr < 3 ? 8 : 6;
    for (int i = 0; i < nlong; i++) {
        at += band_long[sr][i];
        b[n++] = (struct band){ .end = (u16)at, .sf = (u8)i, .win = 0 };
    }
    if (kind)
        for (int i = kind == 1 ? 0 : 3; i < 13; i++)
            for (int w = 0; w < 3; w++) {
                at += band_short[sr][i];
                b[n++] = (struct band){ .end = (u16)at, .sf = (u8)(SF_SHORT + 3 * i + w), .win = (u8)(w + 1) };
            }
    return n;
}

/* the row of the band tables */
static int band_row(const struct mpa_hdr *h)
{
    if (h->rate == 8000)
        return 6;
    if (h->version == 2)
        return 5;
    return h->version * 3 + (h->rate << h->version == 32000 ? 2 : h->rate << h->version == 48000);
}

static int read_side(struct bits *b, const struct mpa_hdr *h, struct granule gr[2][2], int scfsi[2])
{
    int lsf = h->version > 0, nch = h->nch, begin = (int)bits_get(b, lsf ? 8 : 9);
    bits_skip(b, lsf ? nch : nch == 1 ? 5 : 3);
    scfsi[0] = scfsi[1] = 0;
    if (!lsf)
        for (int ch = 0; ch < nch; ch++)
            scfsi[ch] = (int)bits_get(b, 4);
    int sr = h->rate == 8000 ? 2 : lsf ? 1 : 0;
    for (int g = 0; g < 2 - lsf; g++)
        for (int ch = 0; ch < nch; ch++) {
            struct granule *q = &gr[g][ch];
            memset(q, 0, sizeof *q);
            q->part23 = (int)bits_get(b, 12);
            q->big = (int)bits_get(b, 9) * 2;
            if (q->big > 576)
                return -1;
            q->gain = (int)bits_get(b, 8);
            q->compress = (int)bits_get(b, lsf ? 9 : 4);
            if (bits_get(b, 1)) {       /* window switching */
                static const u8 first[2][3] = { { 36, 54, 108 }, { 36, 36, 72 } };
                q->block = (int)bits_get(b, 2);
                q->mixed = (int)bits_get(b, 1);
                if (!q->block)
                    return -1;
                q->table[0] = (int)bits_get(b, 5);
                q->table[1] = (int)bits_get(b, 5);
                for (int i = 0; i < 3; i++)
                    q->sub[i] = (int)bits_get(b, 3);
                if (q->block == 2)
                    q->kind = 1 + q->mixed;
                q->end[0] = first[q->block == 2][sr];
                q->end[1] = 576;
            } else {
                for (int i = 0; i < 3; i++)
                    q->table[i] = (int)bits_get(b, 5);
                int r0 = (int)bits_get(b, 4) + 1, r1 = r0 + (int)bits_get(b, 3) + 1, at = 0;
                const u8 *w = band_long[band_row(h)];
                for (int i = 0; i < 22 && i < r1; i++) {
                    at += w[i];
                    if (i + 1 == r0)
                        q->end[0] = at;
                }
                q->end[1] = at;
            }
            q->pre = lsf ? q->compress >= 500 : (int)bits_get(b, 1);
            q->scale = (int)bits_get(b, 1);
            q->count1 = 32 + (int)bits_get(b, 1);
        }
    return begin;
}

/* the scale factors of a channel into sf; for the right channel of
 * intensity stereo they are positions, and bad gets those that mean none */
static void read_factors(struct bits *b, const struct granule *q, int lsf, int intensity, int keep, u8 *sf, u8 *bad)
{
    int len[4], row = 0, c = q->compress;
    if (!lsf) {
        len[0] = len[1] = slens[0][c];
        len[2] = len[3] = slens[1][c];
    } else if (intensity) {
        c >>= 1;
        if (c < 180)
            row = 4, len[0] = c / 36, len[1] = c % 36 / 6, len[2] = c % 6, len[3] = 0;
        else if (c < 244)
            c -= 180, row = 5, len[0] = c >> 4, len[1] = c >> 2 & 3, len[2] = c & 3, len[3] = 0;
        else
            c -= 244, row = 6, len[0] = c / 3, len[1] = c % 3, len[2] = len[3] = 0;
    } else if (c < 400) {
        row = 1, len[0] = (c >> 4) / 5, len[1] = (c >> 4) % 5, len[2] = c >> 2 & 3, len[3] = c & 3;
    } else if (c < 500) {
        c -= 400, row = 2, len[0] = (c >> 2) / 5, len[1] = (c >> 2) % 5, len[2] = c & 3, len[3] = 0;
    } else {
        c -= 500, row = 3, len[0] = c / 3, len[1] = c % 3, len[2] = len[3] = 0;
    }
    const u8 *n = sf_groups[row][q->kind];
    int at = q->kind == 1 ? SF_SHORT : 0, nlong = q->kind == 2 ? (lsf ? 6 : 8) : 99;
    for (int k = 0; k < 4; k++) {
        int same = !lsf && keep >> (3 - k) & 1 && !q->kind;
        for (int i = 0; i < n[k]; i++) {
            if (at == nlong)
                at = SF_SHORT + 9;
            if (!same)
                sf[at] = len[k] ? (u8)bits_get(b, len[k]) : 0;
            bad[at] = lsf ? len[k] && sf[at] == (1 << len[k]) - 1 : sf[at] >= 7;
            at++;
        }
    }
    sf[21] = 0;
    memset(sf + SF_SHORT + 36, 0, 3);
    /* the last band has no position of its own but the one before it's */
    bad[21] = bad[20];
    memcpy(bad + SF_SHORT + 36, bad + SF_SHORT + 33, 3);
}

/* the spectrum of a channel from the Huffman codes, up to bit end; how
 * many of its lines may differ from 0 */
static int read_spectrum(struct bits *b, u32 end, const struct granule *q, const struct band *bd, const u8 *sf, int ms, float *x)
{
    int i = 0, next = 0;
    float gain = 0;
    int base = q->gain - 210 - 2 * ms, step = 2 << q->scale;
#define NEXT_BAND()                                                                                          \
    do {                                                                                                     \
        int f = sf[bd->sf] + (q->pre && !bd->win ? pretab[bd->sf] : 0);                                      \
        gain = power(base - step * f - (bd->win ? 8 * q->sub[bd->win - 1] : 0));                             \
        next = bd->end;                                                                                      \
        bd++;                                                                                                \
    } while (0)
#define SYMBOL(tab)                                                                                          \
    u32 w = bits_peek(b, 25);                                                                                \
    u32 e = (tab)[w >> (25 - HUFF_FIRST)];                                                                   \
    if (e & HUFF_LINK) {                                                                                     \
        int sh = 25 - HUFF_FIRST;                                                                            \
        b->pos += HUFF_FIRST;                                                                                \
        for (;;) {                                                                                           \
            sh -= HUFF_NEXT;                                                                                 \
            e = huff[(e & 0x7FFF) + (w >> sh & ((1 << HUFF_NEXT) - 1))];                                     \
            if (!(e & HUFF_LINK))                                                                            \
                break;                                                                                       \
            b->pos += HUFF_NEXT;                                                                             \
        }                                                                                                    \
    }                                                                                                        \
    b->pos += e >> 8
    for (int r = 0; r < 3; r++) {
        int stop = r < 2 && q->end[r] < q->big ? q->end[r] : q->big, t = q->table[r], lin = linbits[t];
        const u16 *tab = huff + huff_at[t];
        if (t == 0 || t == 4 || t == 14) {      /* no codes: zeros */
            for (; i < stop; i += 2) {
                if (i >= next)
                    NEXT_BAND();
                x[i] = x[i + 1] = 0;
            }
            continue;
        }
        while (i < stop) {
            if (i >= next)
                NEXT_BAND();
            int last = next < stop ? next : stop;
            for (; i < last; i += 2) {
                if (b->pos >= end)
                    goto out;           /* damaged: the rest is 0 */
                SYMBOL(tab);
                int v[2] = { (int)(e >> 4 & 15), (int)(e & 15) };
                for (int k = 0; k < 2; k++) {
                    int a = v[k];
                    if (!a) {
                        x[i + k] = 0;
                        continue;
                    }
                    if (a == 15 && lin)
                        a += (int)bits_get(b, lin);
                    float f = (a <= 128 ? pow43[a] : large43(a)) * gain;
                    x[i + k] = bits_get(b, 1) ? -f : f;
                }
            }
        }
    }
    const u16 *tab = huff + huff_at[q->count1];
    while (b->pos < end && i <= 572) {
        SYMBOL(tab);
        u32 signs = bits_peek(b, 4);
        for (int k = 0; k < 4; k += 2) {
            if (i + k >= next)
                NEXT_BAND();
            for (int j = k; j < k + 2; j++) {
                if (!(e & 8u >> j)) {
                    x[i + j] = 0;
                    continue;
                }
                x[i + j] = signs & 8 ? -gain : gain;
                signs <<= 1;
                b->pos++;
            }
        }
        if (b->pos > end)
            break;                      /* it is not all there: stuffing bits */
        i += 4;
    }
out:
    memset(x + i, 0, (u32)(576 - i) * sizeof *x);
    return i;
}

/* Joint stereo. The two channels hold middle and side, both already
 * divided by the root of 2 (ms), or left and right; with intensity stereo
 * the bands above the last the right channel has a value in hold the sum,
 * and the right channel's scale factors the direction. */
static void stereo(float *l, float *r, const struct band *bd, int nb, const u8 *sf, const u8 *bad, int ms, int intensity, int lsf,
                   int scale, int lines, int *nr)
{
    u8 is[MAX_BANDS];
    memset(is, 0, sizeof is);
    if (intensity) {
        int open[4] = { 1, 1, 1, 1 };   /* no value seen yet from the top: long, windows 1 to 3 */
        for (int k = nb - 1; k >= 0; k--) {
            int w = bd[k].win, s = k ? bd[k - 1].end : 0;
            if (!w && !(open[1] && open[2] && open[3]))
                break;                  /* the long bands below short ones */
            for (int i = s; open[w] && i < bd[k].end && i < *nr; i++)
                if (r[i] != 0)
                    open[w] = 0;
            is[k] = (u8)(open[w] && !bad[bd[k].sf]);
        }
        *nr = lines;
    } else if (ms) {
        *nr = lines;
    }
    for (int k = 0, s = 0; k < nb && s < lines; s = bd[k++].end) {
        int e = bd[k].end < lines ? bd[k].end : lines;
        if (is[k]) {
            int f = bd[k].sf;
            if (f == 21)
                f = 20;
            else if (f >= SF_SHORT + 36)
                f -= 3;
            int pos = sf[f];
            float a = 1, b = 1;
            if (lsf) {
                float p = power(-(pos + 1) / 2 * (1 + scale));
                if (pos & 1)
                    a = p;
                else
                    b = p;
            } else {
                static const float tans[6] = { 0, 0.267949192f, 0.577350269f, 1, 1.732050808f, 3.732050808f };
                a = pos == 6 ? 1 : tans[pos] / (1 + tans[pos]);
                b = 1 - a;
            }
            if (ms)
                a *= 1.414213562f, b *= 1.414213562f;
            for (int i = s; i < e; i++) {
                r[i] = l[i] * b;
                l[i] *= a;
            }
        } else if (ms) {
            for (int i = s; i < e; i++) {
                float m = l[i], d = r[i];
                l[i] = m + d;
                r[i] = m - d;
            }
        }
    }
}

/* short blocks: the lines of the three windows next to each other */
static void reorder(float *x, const struct band *bd, int nb)
{
    float t[3 * 66];
    for (int k = 0; k < nb; k++) {
        if (bd[k].win != 1)
            continue;
        int s = k ? bd[k - 1].end : 0, n = bd[k].end - s;
        memcpy(t, x + s, (u32)(3 * n) * sizeof *t);
        for (int i = 0; i < n; i++) {
            x[s + 3 * i] = t[i];
            x[s + 3 * i + 1] = t[n + i];
            x[s + 3 * i + 2] = t[2 * n + i];
        }
    }
}

/* sums of x[k] cos(n (2k + 1) pi / 18), k = 0..8, for n = 0..8 */
static inline void dct9(const float *x, float *y)
{
    const float c10 = 0.984807753f, c30 = 0.866025404f, c50 = 0.642787610f, c70 = 0.342020143f, c40 = 0.766044443f, c80 = 0.173648178f;
    float s0 = x[0] + x[8], s1 = x[1] + x[7], s2 = x[2] + x[6], s3 = x[3] + x[5], m = x[4];
    float d0 = x[0] - x[8], d1 = (x[1] - x[7]) * c30, d2 = x[2] - x[6], d3 = x[3] - x[5];
    float h = 0.5f * s1 - m, t = s0 + s2 + s3;
    y[0] = t + s1 + m;
    y[6] = 0.5f * t - s1 - m;
    y[2] = (s0 - s3) * c40 + (s0 - s2) * c80 + h;
    y[4] = (s0 - s2) * c40 + (s3 - s2) * c80 - h;
    y[8] = (s2 - s3) * c40 + (s0 - s3) * c80 - h;
    y[1] = d0 * c10 + d1 + d2 * c50 + d3 * c70;
    y[3] = (d0 - d2 - d3) * c30;
    y[5] = d0 * c50 - d1 - d2 * c70 + d3 * c10;
    y[7] = d0 * c70 - d1 + d2 * c10 - d3 * c50;
}

/* y[n] = the sum of x[k] cos((2n + 1)(2k + 1) pi / 72), k = 0..17: with
 * a = (2k + 1) pi / 36, 2 cos a/2 cos na = cos (n + 1/2)a + cos (n - 1/2)a
 * makes neighbours add up to an ordinary DCT, and that one falls into two
 * of nine in the same way (half_dct) */
static inline void dct4_18(const float *x, float *y)
{
    float a[9], b[9], u[9], v[9];
    for (int k = 0; k < 9; k++) {
        float p = x[k] * cos18[k], q = x[17 - k] * cos18[17 - k];
        a[k] = p + q;
        b[k] = (p - q) * cos9[k];
    }
    dct9(a, u);
    dct9(b, v);
    float o = v[0] * 0.5f, l = u[0] * 0.5f;
    y[0] = l;
    y[1] = l = o - l;
    for (int k = 1; k < 9; k++) {
        o = v[k] - o;
        y[2 * k] = l = u[k] - l;
        y[2 * k + 1] = l = o - l;
    }
}

/* the same of 6 (every third of x) */
static inline void dct4_6(const float *x, float *y)
{
    float a[3], b[3], u[3], v[3];
    for (int k = 0; k < 3; k++) {
        float p = x[3 * k] * cos6[k], q = x[3 * (5 - k)] * cos6[5 - k];
        a[k] = p + q;
        b[k] = (p - q) * cos3[k];
    }
#define DCT3(i, o) o[0] = i[0] + i[1] + i[2], o[1] = (i[0] - i[2]) * 0.866025404f, o[2] = 0.5f * (i[0] + i[2]) - i[1]
    DCT3(a, u);
    DCT3(b, v);
    float o = v[0] * 0.5f, l = u[0] * 0.5f;
    y[0] = l;
    y[1] = l = o - l;
    for (int k = 1; k < 3; k++) {
        o = v[k] - o;
        y[2 * k] = l = u[k] - l;
        y[2 * k + 1] = l = o - l;
    }
}

/* the inverse transform of a granule: 32 subbands of 18 lines to 18 times
 * 32 subband samples, the odd ones of odd subbands negated */
static void transform(struct mpa *a, int ch, const struct granule *q, int lines, int nlong)
{
    float *x = a->x[ch], (*t)[32] = a->t[ch];
    int nsb = (lines + 17) / 18;
    /* alias reduction between the subbands with long blocks */
    int nal = q->kind == 0 ? 32 : nlong;
    if (nsb < nal)
        nsb++;                          /* it reaches one further */
    for (int sb = 1; sb < nal && sb < nsb; sb++)
        for (int i = 0; i < 8; i++) {
            float *u = &x[18 * sb - 1 - i], *d = &x[18 * sb + i], up = *u, dn = *d;
            *u = up * alias_cs[i] - dn * alias_ca[i];
            *d = dn * alias_cs[i] + up * alias_ca[i];
        }
    for (int sb = 0; sb < nsb; sb++, x += 18) {
        float *o = a->over[ch] + 18 * sb, y[18];
        if (q->kind && sb >= nlong) {
            float r[36];
            memset(r, 0, sizeof r);
            for (int w = 0; w < 3; w++) {
                dct4_6(x + w, y);
                float *p = r + 6 + 6 * w;
                for (int i = 0; i < 3; i++) {
                    p[i] += y[3 + i] * win12[i];
                    p[5 - i] -= y[3 + i] * win12[5 - i];
                    p[6 + i] -= y[2 - i] * win12[6 + i];
                    p[11 - i] -= y[2 - i] * win12[11 - i];
                }
            }
            if (sb & 1)
                for (int i = 1; i < 36; i += 2)
                    r[i] = -r[i];
            for (int i = 0; i < 18; i++) {
                t[i][sb] = r[i] + o[i];
                o[i] = r[18 + i];
            }
            continue;
        }
        const float *w = win36[sb & 1][q->kind ? 0 : q->block];
        if (q->mixed && sb < nlong)
            w = win36[sb & 1][0];
        dct4_18(x, y);
        for (int i = 0; i < 9; i++) {
            float f = y[9 + i], g = y[8 - i];
            t[i][sb] = f * w[i] + o[i];
            t[17 - i][sb] = o[17 - i] - f * w[17 - i];
            o[i] = -g * w[18 + i];
            o[17 - i] = -g * w[35 - i];
        }
    }
    for (int sb = nsb; sb < 32; sb++) {
        float *o = a->over[ch] + 18 * sb;
        for (int i = 0; i < 18; i++) {
            t[i][sb] = sb < a->nover[ch] ? o[i] : 0;
            o[i] = 0;
        }
    }
    a->nover[ch] = nsb;
}

static int layer3(struct mpa *a, struct bits *b, const struct mpa_hdr *h, s16 *pcm)
{
    struct granule gr[2][2];
    struct band bd[MAX_BANDS];
    u8 bad[64];
    int scfsi[2], nch = h->nch, lsf = h->version > 0;
    int sr = band_row(h);
    int begin = read_side(b, h, gr, scfsi);
    int head = (int)(b->pos + 7) / 8, size = h->size - head;
    if (size < 0)
        return 0;
    /* the frame's main data behind what is left of the ones before */
    memcpy(a->main + a->nres, b->p + head, (u32)size);
    int total = a->nres + size, ok = begin >= 0 && begin <= a->nres;
    memset(a->main + total, 0, MPA_PAD);
    struct bits m = { a->main, (u32)(a->nres - begin) * 8, (u32)total * 8 };
    for (int g = 0; g < 2 - lsf; g++) {
        int lines[2] = { 0, 0 }, nb = 0, ms = 0, in = 0;
        if (ok) {
            ms = h->mode == 1 && h->ext & 2;
            in = h->mode == 1 && h->ext & 1;
            for (int ch = 0; ch < nch; ch++) {
                const struct granule *q = &gr[g][ch];
                u32 end = m.pos + (u32)q->part23;
                if (end > m.end)
                    end = m.end;
                read_factors(&m, q, lsf, ch && in, g ? scfsi[ch] : 0, a->sf[ch], bad);
                nb = make_bands(bd, sr, q->kind);
                lines[ch] = read_spectrum(&m, end, q, bd, a->sf[ch], ms, a->x[ch]);
                m.pos = end;
            }
            /* both channels have the same kind of block then */
            if ((ms || in) && gr[g][0].kind == gr[g][1].kind) {
                int n = imax(lines[0], lines[1]);
                stereo(a->x[0], a->x[1], bd, nb, a->sf[1], bad, ms, in, lsf, gr[g][1].compress & 1, n, &lines[1]);
                if (ms)
                    lines[0] = n;
            } else if (ms) {
                for (int i = 0; i < 576; i++) {
                    float l = a->x[0][i], r = a->x[1][i];
                    a->x[0][i] = l + r;
                    a->x[1][i] = l - r;
                }
                lines[0] = lines[1] = 576;
            }
        } else {
            memset(a->x, 0, sizeof a->x);
        }
        for (int ch = 0; ch < nch; ch++) {
            static const struct granule quiet;
            const struct granule *q = ok ? &gr[g][ch] : &quiet;
            if (q->kind) {
                nb = make_bands(bd, sr, q->kind);
                reorder(a->x[ch], bd, nb);
                lines[ch] = 576;
            }
            transform(a, ch, q, lines[ch], q->kind == 2 ? (sr == 6 ? 4 : 2) : 0);
            for (int i = 0; i < 18; i++)
                synth(a, ch, a->t[ch][i], pcm + (g * 18 + i) * 32 * nch + ch, nch);
        }
    }
    a->nres = imin(total, 511);
    memmove(a->main, a->main + total - a->nres, (u32)a->nres);
    return ok;
}

int mpa_decode(struct mpa *a, const u8 *d, const struct mpa_hdr *h, s16 *pcm)
{
    make_tables();
    struct bits b = { d, 32 + (h->crc ? 16 : 0), (u32)h->size * 8 };
    if (h->size < 40 && h->layer == 2)
        return 0;
    if (h->layer == 3)
        return layer3(a, &b, h, pcm);
    memcpy(a->main, d, (u32)h->size);   /* damaged bits lead past the end: room for a granule */
    memset(a->main + h->size, 0, sizeof a->main - (u32)h->size);
    b.p = a->main;
    a->nres = 0;
    return layer2(a, &b, h, pcm);
}
