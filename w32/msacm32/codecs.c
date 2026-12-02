/* The built-in ACM drivers and their conversions:
 *   PCM converter: 8/16-bit, mono/stereo and sample rate (linear
 *     interpolation; our choice, the documentation does not say how);
 *   IMA ADPCM (WAVE_FORMAT_IMA_ADPCM, the IMA/DVI algorithm as the IMA
 *     "Recommended Practices" and Microsoft's multimedia standards update
 *     describe its WAVE form): decoding to 8- or 16-bit PCM;
 *   Microsoft ADPCM (WAVE_FORMAT_ADPCM, as Microsoft's "New Multimedia
 *     Data Types and Data Techniques" describes it, coefficients from the
 *     format): decoding to 8- or 16-bit PCM.
 * MS ADPCM matches FFmpeg's decoder bit for bit. IMA ADPCM adds the step
 * up from the code's bits as the description does; FFmpeg multiplies
 * ((2d+1)*step/8), so the two differ by a few steps.
 * Our choices: no ADPCM encoding (the drivers decode only); block sizes of
 * the standard formats follow the usual 256/512/1024 bytes per channel
 * by rate.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "acm.h"

static const WORD pcm_tags[] = { WAVE_FORMAT_PCM };
static const WORD ima_tags[] = { WAVE_FORMAT_PCM, WAVE_FORMAT_IMA_ADPCM };
static const WORD ms_tags[] = { WAVE_FORMAT_PCM, WAVE_FORMAT_ADPCM };

static int is_pcm(const WAVEFORMATEX *w)
{
    return w->wFormatTag == WAVE_FORMAT_PCM && (w->nChannels == 1 || w->nChannels == 2) &&
           (w->wBitsPerSample == 8 || w->wBitsPerSample == 16) && w->nSamplesPerSec >= 100 &&
           w->nSamplesPerSec <= 200000 && w->nBlockAlign == w->nChannels * w->wBitsPerSample / 8;
}

static int ima_spb(const WAVEFORMATEX *w) { return (w->nBlockAlign - 4 * w->nChannels) * 8 / (4 * w->nChannels) + 1; }
static int is_ima(const WAVEFORMATEX *w)
{
    return w->wFormatTag == WAVE_FORMAT_IMA_ADPCM && (w->nChannels == 1 || w->nChannels == 2) &&
           w->wBitsPerSample == 4 && w->nBlockAlign >= 4 * w->nChannels + 4 && w->nBlockAlign % (4 * w->nChannels) == 0;
}

static int ms_spb(const WAVEFORMATEX *w) { return (w->nBlockAlign - 7 * w->nChannels) * 2 / w->nChannels + 2; }
static int is_ms(const WAVEFORMATEX *w)
{
    if (w->wFormatTag != WAVE_FORMAT_ADPCM || (w->nChannels != 1 && w->nChannels != 2) || w->wBitsPerSample != 4 ||
        w->nBlockAlign < 7 * w->nChannels + 1 || w->cbSize < 4)
        return 0;
    const ADPCMWAVEFORMAT *a = (const ADPCMWAVEFORMAT *)w;
    return a->wNumCoef >= 1 && a->wNumCoef <= 32 && w->cbSize >= 4 + 4 * a->wNumCoef;
}

static int pcm_can(const WAVEFORMATEX *s, const WAVEFORMATEX *d) { return is_pcm(s) && (!d || is_pcm(d)); }

static int same_layout(const WAVEFORMATEX *s, const WAVEFORMATEX *d)
{
    return d->nChannels == s->nChannels && d->nSamplesPerSec == s->nSamplesPerSec;
}
static int ima_can(const WAVEFORMATEX *s, const WAVEFORMATEX *d) { return is_ima(s) && (!d || (is_pcm(d) && same_layout(s, d))); }
static int ms_can(const WAVEFORMATEX *s, const WAVEFORMATEX *d) { return is_ms(s) && (!d || (is_pcm(d) && same_layout(s, d))); }

static void pcm_fill(WAVEFORMATEX *w, int rate, int bits, int ch)
{
    w->wFormatTag = WAVE_FORMAT_PCM;
    w->nChannels = (WORD)ch;
    w->nSamplesPerSec = (DWORD)rate;
    w->wBitsPerSample = (WORD)bits;
    w->nBlockAlign = (WORD)(ch * bits / 8);
    w->nAvgBytesPerSec = (DWORD)rate * w->nBlockAlign;
    w->cbSize = 0;
}

/* suggest: what the caller fixed (flags ACM_FORMATSUGGESTF_*) is in dst,
 * the rest comes from src */
static int suggest_pcm(const WAVEFORMATEX *s, WAVEFORMATEX *d, DWORD f, int bits)
{
    int ch = f & ACM_FORMATSUGGESTF_NCHANNELS ? d->nChannels : s->nChannels;
    int rate = f & ACM_FORMATSUGGESTF_NSAMPLESPERSEC ? (int)d->nSamplesPerSec : (int)s->nSamplesPerSec;
    if (f & ACM_FORMATSUGGESTF_WBITSPERSAMPLE)
        bits = d->wBitsPerSample;
    if (f & ACM_FORMATSUGGESTF_WFORMATTAG && d->wFormatTag != WAVE_FORMAT_PCM)
        return 0;
    pcm_fill(d, rate, bits, ch);
    return 1;
}
static int pcm_suggest(const WAVEFORMATEX *s, WAVEFORMATEX *d, DWORD f) { return is_pcm(s) && suggest_pcm(s, d, f, s->wBitsPerSample); }
static int adpcm_suggest(const WAVEFORMATEX *s, WAVEFORMATEX *d, DWORD f)
{
    if ((f & ACM_FORMATSUGGESTF_NCHANNELS && d->nChannels != s->nChannels) ||
        (f & ACM_FORMATSUGGESTF_NSAMPLESPERSEC && d->nSamplesPerSec != s->nSamplesPerSec))
        return 0;
    return suggest_pcm(s, d, f, 16);
}
static int ima_suggest(const WAVEFORMATEX *s, WAVEFORMATEX *d, DWORD f) { return is_ima(s) && adpcm_suggest(s, d, f); }
static int ms_suggest(const WAVEFORMATEX *s, WAVEFORMATEX *d, DWORD f) { return is_ms(s) && adpcm_suggest(s, d, f); }

const struct acmdrv drv_ima = {
    "IMA ADPCM", "IMA ADPCM CODEC", MM_MICROSOFT, 33, ACMDRIVERDETAILS_SUPPORTF_CODEC,
    ima_tags, 2, ima_can, ima_suggest,
};
const struct acmdrv drv_msadpcm = {
    "MS-ADPCM", "Microsoft ADPCM CODEC", MM_MICROSOFT, 33, ACMDRIVERDETAILS_SUPPORTF_CODEC,
    ms_tags, 2, ms_can, ms_suggest,
};
const struct acmdrv drv_pcm = {
    "MS-PCM", "Microsoft PCM Converter", MM_MICROSOFT, 13, ACMDRIVERDETAILS_SUPPORTF_CONVERTER,
    pcm_tags, 1, pcm_can, pcm_suggest,
};
const struct acmdrv *const drivers[] = { &drv_msadpcm, &drv_ima, &drv_pcm };
const int ndrivers = 3;

/* --- standard formats ----------------------------------------------- */

static const int rates[4] = { 8000, 11025, 22050, 44100 };

static int block_for(int rate, int ch) { return (rate <= 11025 ? 256 : rate <= 22050 ? 512 : 1024) * ch; }

void ima_fill(WAVEFORMATEX *w, int rate, int ch)
{
    IMAADPCMWAVEFORMAT *a = (IMAADPCMWAVEFORMAT *)w;
    w->wFormatTag = WAVE_FORMAT_IMA_ADPCM;
    w->nChannels = (WORD)ch;
    w->nSamplesPerSec = (DWORD)rate;
    w->wBitsPerSample = 4;
    w->nBlockAlign = (WORD)block_for(rate, ch);
    w->cbSize = 2;
    a->wSamplesPerBlock = (WORD)ima_spb(w);
    w->nAvgBytesPerSec = (DWORD)((u64)rate * w->nBlockAlign / a->wSamplesPerBlock);
}

static const short ms_coef[7][2] = { { 256, 0 }, { 512, -256 }, { 0, 0 }, { 192, 64 }, { 240, 0 }, { 460, -208 }, { 392, -232 } };

void msadpcm_fill(WAVEFORMATEX *w, int rate, int ch)
{
    ADPCMWAVEFORMAT *a = (ADPCMWAVEFORMAT *)w;
    w->wFormatTag = WAVE_FORMAT_ADPCM;
    w->nChannels = (WORD)ch;
    w->nSamplesPerSec = (DWORD)rate;
    w->wBitsPerSample = 4;
    w->nBlockAlign = (WORD)block_for(rate, ch);
    w->cbSize = 32;
    a->wSamplesPerBlock = (WORD)ms_spb(w);
    a->wNumCoef = 7;
    for (int i = 0; i < 7; i++) {
        a->aCoef[i].iCoef1 = ms_coef[i][0];
        a->aCoef[i].iCoef2 = ms_coef[i][1];
    }
    w->nAvgBytesPerSec = (DWORD)((u64)rate * w->nBlockAlign / a->wSamplesPerBlock);
}

int fmt_count(WORD tag)
{
    return tag == WAVE_FORMAT_PCM ? 16 : tag == WAVE_FORMAT_IMA_ADPCM || tag == WAVE_FORMAT_ADPCM ? 8 : 0;
}

int fmt_size(WORD tag)
{
    return tag == WAVE_FORMAT_PCM ? (int)sizeof(PCMWAVEFORMAT) : tag == WAVE_FORMAT_IMA_ADPCM ? 20 : tag == WAVE_FORMAT_ADPCM ? 50 : 0;
}

/* index-th standard format: by rate, then (PCM) bits, then channels */
int fmt_make(WORD tag, int i, WAVEFORMATEX *w)
{
    if (i < 0 || i >= fmt_count(tag))
        return 0;
    if (tag == WAVE_FORMAT_PCM)
        pcm_fill(w, rates[i / 4], i & 2 ? 16 : 8, (i & 1) + 1);
    else if (tag == WAVE_FORMAT_IMA_ADPCM)
        ima_fill(w, rates[i / 2], (i & 1) + 1);
    else
        msadpcm_fill(w, rates[i / 2], (i & 1) + 1);
    return 1;
}

u32 wfx_size(const WAVEFORMATEX *w)
{
    return w->wFormatTag == WAVE_FORMAT_PCM ? sizeof(PCMWAVEFORMAT) : sizeof(WAVEFORMATEX) + w->cbSize;
}

/* --- conversions ---------------------------------------------------- */

static const s8 ima_index[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };
static const u16 ima_step[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
    107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
    27086, 29794, 32767 };
static const s16 ms_adapt[16] = { 230, 230, 230, 230, 307, 409, 512, 614, 768, 614, 512, 409, 307, 230, 230, 230 };

static int clip16(int v) { return v < -32768 ? -32768 : v > 32767 ? 32767 : v; }

static void put(u8 **o, int v, int bits)
{
    if (bits == 16) {
        (*o)[0] = (u8)v;
        (*o)[1] = (u8)(v >> 8);
        *o += 2;
    } else
        *(*o)++ = (u8)((v >> 8) + 128);
}

struct ima { int pred, idx; };

static int ima_nibble(struct ima *c, int n)
{
    int step = ima_step[c->idx], diff = step >> 3;
    if (n & 4) diff += step;
    if (n & 2) diff += step >> 1;
    if (n & 1) diff += step >> 2;
    c->pred = clip16(n & 8 ? c->pred - diff : c->pred + diff);
    c->idx += ima_index[n];
    c->idx = c->idx < 0 ? 0 : c->idx > 88 ? 88 : c->idx;
    return c->pred;
}

/* one block (or the first n bytes of one) into frames of PCM; returns the frames made */
static int ima_block(const WAVEFORMATEX *w, const u8 *b, u32 n, u8 *o, int bits)
{
    int ch = w->nChannels;
    struct ima c[2];
    for (int k = 0; k < ch; k++) {
        c[k].pred = (s16)(b[4 * k] | b[4 * k + 1] << 8);
        c[k].idx = b[4 * k + 2] > 88 ? 88 : b[4 * k + 2];
        put(&o, c[k].pred, bits);
    }
    int frames = 1;
    s16 tmp[2][8];
    for (u32 p = 4u * ch; p + 4u * ch <= n; p += 4u * ch) {   /* 8 frames per group */
        for (int k = 0; k < ch; k++)
            for (int i = 0; i < 4; i++) {
                u8 v = b[p + 4 * k + i];
                tmp[k][2 * i] = (s16)ima_nibble(&c[k], v & 15);
                tmp[k][2 * i + 1] = (s16)ima_nibble(&c[k], v >> 4);
            }
        for (int i = 0; i < 8; i++)
            for (int k = 0; k < ch; k++)
                put(&o, tmp[k][i], bits);
        frames += 8;
    }
    return frames;
}

struct msc { int c1, c2, delta, s1, s2; };

static int ms_nibble(struct msc *c, int n)
{
    int pred = (c->s1 * c->c1 + c->s2 * c->c2) / 256;
    pred += (n & 8 ? n - 16 : n) * c->delta;
    c->s2 = c->s1;
    c->s1 = clip16(pred);
    c->delta = (ms_adapt[n] * c->delta) / 256;
    if (c->delta < 16)
        c->delta = 16;
    return c->s1;
}

static int ms_block(const WAVEFORMATEX *w, const u8 *b, u32 n, u8 *o, int bits)
{
    const ADPCMWAVEFORMAT *a = (const ADPCMWAVEFORMAT *)w;
    int ch = w->nChannels;
    struct msc c[2];
    const u8 *p = b;
    for (int k = 0; k < ch; k++) {
        int i = p[k] < a->wNumCoef ? p[k] : 0;
        c[k].c1 = a->aCoef[i].iCoef1;
        c[k].c2 = a->aCoef[i].iCoef2;
    }
    p += ch;
    for (int k = 0; k < ch; k++, p += 2) c[k].delta = (s16)(p[0] | p[1] << 8);
    for (int k = 0; k < ch; k++, p += 2) c[k].s1 = (s16)(p[0] | p[1] << 8);
    for (int k = 0; k < ch; k++, p += 2) c[k].s2 = (s16)(p[0] | p[1] << 8);
    for (int k = 0; k < ch; k++) put(&o, c[k].s2, bits);
    for (int k = 0; k < ch; k++) put(&o, c[k].s1, bits);
    int frames = 2, spb = a->wSamplesPerBlock ? a->wSamplesPerBlock : ms_spb(w);
    for (; p < b + n && frames < spb; p++) {
        put(&o, ms_nibble(&c[0], *p >> 4), bits);
        put(&o, ms_nibble(&c[ch - 1], *p & 15), bits);
        frames += ch == 1 ? 2 : 1;
    }
    return frames;
}

static int spb_of(const WAVEFORMATEX *w)
{
    if (w->wFormatTag == WAVE_FORMAT_IMA_ADPCM)
        return ima_spb(w);
    const ADPCMWAVEFORMAT *a = (const ADPCMWAVEFORMAT *)w;
    return a->wSamplesPerBlock ? a->wSamplesPerBlock : ms_spb(w);
}

void conv_start(struct astream *s)
{
    s->primed = s->have_b = 0;
    s->phase = 0;
    if (s->d == &drv_pcm)
        s->step = (u32)(((u64)s->src.w.nSamplesPerSec << 16) / s->dst.w.nSamplesPerSec);
}

static void read_frame(const WAVEFORMATEX *w, const u8 *p, s32 *f)
{
    for (int k = 0; k < w->nChannels; k++)
        f[k] = w->wBitsPerSample == 16 ? (s16)(p[2 * k] | p[2 * k + 1] << 8) : (p[k] - 128) << 8;
    if (w->nChannels == 1)
        f[1] = f[0];
}

static void write_frame(const WAVEFORMATEX *w, u8 *o, const s32 *f)
{
    if (w->nChannels == 1) {
        s32 m = (f[0] + f[1]) >> 1;
        put(&o, m, w->wBitsPerSample);
    } else {
        put(&o, f[0], w->wBitsPerSample);
        put(&o, f[1], w->wBitsPerSample);
    }
}

void conv_run(struct astream *s, const u8 *src, u32 sn, u8 *dst, u32 dn, DWORD flags, u32 *used, u32 *made)
{
    const WAVEFORMATEX *si = &s->src.w, *di = &s->dst.w;
    u32 u = 0, m = 0;
    if (s->d != &drv_pcm) {                     /* ADPCM: whole blocks */
        u32 ba = si->nBlockAlign, fb = di->nBlockAlign, out = (u32)spb_of(si) * fb;
        while (sn - u >= ba && dn - m >= out) {
            int fr = si->wFormatTag == WAVE_FORMAT_IMA_ADPCM ? ima_block(si, src + u, ba, dst + m, di->wBitsPerSample)
                                                             : ms_block(si, src + u, ba, dst + m, di->wBitsPerSample);
            u += ba;
            m += (u32)fr * fb;
        }
        /* the end of the stream may stop in the middle of a block */
        u32 hdr = (si->wFormatTag == WAVE_FORMAT_IMA_ADPCM ? 4u : 7u) * si->nChannels;
        if (flags & ACM_STREAMCONVERTF_END && sn - u >= hdr && sn - u < ba && dn - m >= out) {
            int fr = si->wFormatTag == WAVE_FORMAT_IMA_ADPCM ? ima_block(si, src + u, sn - u, dst + m, di->wBitsPerSample)
                                                             : ms_block(si, src + u, sn - u, dst + m, di->wBitsPerSample);
            m += (u32)fr * fb;
            u = sn;
        }
        *used = u;
        *made = m;
        return;
    }
    u32 sa = si->nBlockAlign, da = di->nBlockAlign;
    if (si->nSamplesPerSec == di->nSamplesPerSec) {
        while (sn - u >= sa && dn - m >= da) {
            s32 f[2];
            read_frame(si, src + u, f);
            write_frame(di, dst + m, f);
            u += sa;
            m += da;
        }
    } else {
        /* linear interpolation between frame a and the next one, b */
        if (!s->primed && sn - u >= sa) {
            read_frame(si, src + u, s->a);
            u += sa;
            s->primed = 1;
        }
        while (s->primed) {
            while (s->phase >= 0x10000) {
                if (!s->have_b) {
                    if (sn - u < sa)
                        goto out;
                    read_frame(si, src + u, s->b);
                    u += sa;
                }
                s->a[0] = s->b[0];
                s->a[1] = s->b[1];
                s->have_b = 0;
                s->phase -= 0x10000;
            }
            if (!s->have_b) {
                if (sn - u < sa)
                    break;
                read_frame(si, src + u, s->b);
                u += sa;
                s->have_b = 1;
            }
            if (dn - m < da)
                break;
            s32 f[2];
            for (int k = 0; k < 2; k++)
                f[k] = s->a[k] + (s32)(((s64)(s->b[k] - s->a[k]) * (s32)s->phase) >> 16);
            write_frame(di, dst + m, f);
            m += da;
            s->phase += s->step;
        }
    }
out:
    *used = u;
    *made = m;
}

u32 conv_size(const struct astream *s, u32 n, int from_dst)
{
    const WAVEFORMATEX *si = &s->src.w, *di = &s->dst.w;
    if (s->d != &drv_pcm) {
        u32 spb = (u32)spb_of(si);
        if (!from_dst)
            return (n + si->nBlockAlign - 1) / si->nBlockAlign * spb * di->nBlockAlign;
        return n / (spb * di->nBlockAlign) * si->nBlockAlign;
    }
    if (!from_dst) {
        u64 fr = n / si->nBlockAlign;
        fr = (fr * di->nSamplesPerSec + si->nSamplesPerSec - 1) / si->nSamplesPerSec;
        return (u32)fr * di->nBlockAlign;
    }
    u64 fr = n / di->nBlockAlign;
    fr = fr * si->nSamplesPerSec / di->nSamplesPerSec;
    return (u32)fr * si->nBlockAlign;
}
