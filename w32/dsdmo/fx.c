/* The sound processing of DSDMO's effects (docs/cleanroom/dsfx.md, "How
 * each effect sounds"). Samples come in as 32-bit integers in the 16-bit
 * range, interleaved, one or two channels. Everything per sample is
 * integer fixed point (a Pentium without MMX or a 486 does it without
 * the FPU); coefficients are worked out with the FPU when a parameter
 * changes. Delay lines keep 16-bit samples.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dsdmo.h"

static inline s32 sat16(s32 v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static inline s32 q15(float v) { return (s32)(v * 32768.0f + (v >= 0 ? 0.5f : -0.5f)); }
static inline s32 imul15(s32 a, s32 b) { return (s32)(((s64)a * b) >> 15); }

/* ------------------------------------------------------- building blocks */

/* a delay line of 16-bit samples, a power of two long */
struct dline {
    s16 *b;
    u32 mask, w;
};

static int dl_alloc(struct dline *d, u32 n)
{
    u32 len = 16;
    while (len < n + 4)
        len <<= 1;
    d->b = mem_alloc(len * sizeof(s16));
    d->mask = len - 1;
    d->w = 0;
    return d->b != NULL;
}
static void dl_free(struct dline *d) { mem_free(d->b); d->b = NULL; }
static void dl_clear(struct dline *d)
{
    if (d->b)
        memset(d->b, 0, (d->mask + 1) * sizeof(s16));
}
static inline void dl_put(struct dline *d, s32 v)
{
    d->b[d->w] = (s16)sat16(v);
    d->w = (d->w + 1) & d->mask;
}
/* the sample written i+1 writes ago (i = 0: the newest) */
static inline s32 dl_tap(const struct dline *d, u32 i) { return d->b[(d->w - 1 - i) & d->mask]; }
/* the input of `del` samples ago (Q16, at least 1.0), interpolated */
static inline s32 dl_frac(const struct dline *d, u32 del)
{
    u32 i = (del >> 16) - 1, f = (del & 0xFFFF) >> 2;  /* Q14 */
    s32 a = d->b[(d->w - 1 - i) & d->mask], b = d->b[(d->w - 2 - i) & d->mask];
    return a + (((b - a) * (s32)f) >> 14);
}

/* a biquad section, direct form 1, coefficients Q26 */
#define BQ_SHIFT 26
struct biquad {
    s32 b0, b1, b2, a1, a2;
    s32 x1[2], x2[2], y1[2], y2[2];
};
static void bq_set(struct biquad *q, float b0, float b1, float b2, float a0, float a1, float a2)
{
    float s = (float)(1 << BQ_SHIFT) / a0;
    q->b0 = (s32)(b0 * s);
    q->b1 = (s32)(b1 * s);
    q->b2 = (s32)(b2 * s);
    q->a1 = (s32)(a1 * s);
    q->a2 = (s32)(a2 * s);
}
static void bq_clear(struct biquad *q)
{
    for (int c = 0; c < 2; c++)
        q->x1[c] = q->x2[c] = q->y1[c] = q->y2[c] = 0;
}
static inline s32 bq_run(struct biquad *q, int c, s32 x)
{
    s64 a = (s64)q->b0 * x + (s64)q->b1 * q->x1[c] + (s64)q->b2 * q->x2[c] -
            (s64)q->a1 * q->y1[c] - (s64)q->a2 * q->y2[c];
    s32 y = (s32)(a >> BQ_SHIFT);
    if (y > (1 << 22))                  /* keeps a filter on the edge of stability bounded */
        y = 1 << 22;
    else if (y < -(1 << 22))
        y = -(1 << 22);
    q->x2[c] = q->x1[c];
    q->x1[c] = x;
    q->y2[c] = q->y1[c];
    q->y1[c] = y;
    return y;
}
/* RBJ "audio EQ cookbook" peaking and band-pass sections */
static void bq_peak(struct biquad *q, float rate, float f0, float octaves, float db)
{
    float w = 2 * FX_PI * f0 / rate, sn = fx_sin(w), cs = fx_cos(w);
    float y = 0.34657359f * octaves * w / sn;       /* ln(2)/2 * bw * w/sin(w) */
    float e = fx_exp(y), alpha = sn * (e - 1 / e) / 2;
    float A = fx_exp2(db * 0.0830482f);             /* 10^(dB/40) */
    bq_set(q, 1 + alpha * A, -2 * cs, 1 - alpha * A, 1 + alpha / A, -2 * cs, 1 - alpha / A);
}
static void bq_band(struct biquad *q, float rate, float f0, float Q)
{
    float w = 2 * FX_PI * f0 / rate, sn = fx_sin(w), cs = fx_cos(w), alpha = sn / (2 * Q);
    bq_set(q, alpha, 0, -alpha, 1 + alpha, -2 * cs, 1 - alpha);
}

/* the one-pole low-pass coefficient (Q15) for a cut-off frequency */
static s32 lp_coef(float rate, float fc)
{
    if (fc >= rate * 0.49f)
        return 32767;
    return q15(1 - fx_exp(-2 * FX_PI * fc / rate));
}

/* a sine of the phase (32 bits a turn), Q15, from a table */
static s16 sintab[257];
static void sintab_init(void)
{
    if (sintab[64])
        return;
    for (int i = 0; i <= 256; i++)
        sintab[i] = (s16)sat16(q15(fx_sin(2 * FX_PI * i / 256)));
}
static inline s32 lfo_sin(u32 ph)
{
    u32 i = ph >> 24, f = (ph >> 9) & 0x7FFF;
    s32 a = sintab[i], b = sintab[i + 1];
    return a + (((b - a) * (s32)f) >> 15);
}
static inline s32 lfo_tri(u32 ph)       /* -32768..32767, 0 at phase 0, rising */
{
    u32 q = ph + 0x40000000u;           /* the triangle peaks a quarter turn in, as the sine */
    s32 v = q < 0x80000000u ? (s32)(q >> 15) : (s32)((0xFFFFFFFFu - q) >> 15);
    return v - 32768;
}
static u32 lfo_inc(float hz, float rate) { return (u32)(hz / rate * 4294967296.0f); }

/* ---------------------------------------------------------------- gargle */
/* p: rate (Hz), wave shape (0 triangle, 1 square). The amplitude goes
 * between 0 and 1 at that rate. */
struct gargle { u32 ph, inc; u8 square; };

static void gargle_run(struct fx *x, s32 *s, u32 n)
{
    struct gargle *g = x->st;
    for (u32 i = 0; i < n; i++) {
        u32 ph = g->ph;
        g->ph += g->inc;
        s32 a = g->square ? (ph < 0x80000000u ? 32768 : 0)
                          : (s32)(ph < 0x80000000u ? ph >> 16 : (0xFFFFFFFFu - ph) >> 16);
        for (u32 c = 0; c < x->f.ch; c++, s++)
            *s = (*s * a) >> 15;
    }
}

/* ------------------------------------------------------- chorus, flanger */
/* p: wet/dry mix (%), depth (%), feedback (%), LFO frequency (Hz),
 * waveform (0 triangle, 1 sine), delay (ms), phase between the channels
 * (0..4: -180, -90, 0, 90, 180 degrees). The delay swings around its
 * value by depth % of it. */
struct modfx {
    struct dline d[2];
    u32 ph, inc, off;                   /* LFO phase, step, right channel's offset */
    s32 base, amp;                      /* delay and its swing, Q16 samples */
    s32 wet, fb;                        /* Q15 */
    u8 sine;
};

static int mod_alloc(struct fx *x, float maxms)
{
    struct modfx *m = x->st;
    u32 n = (u32)(maxms * 2 * x->f.rate / 1000) + 4;
    for (u32 c = 0; c < x->f.ch; c++)
        if (!dl_alloc(&m->d[c], n))
            return 0;
    return 1;
}
static void mod_update(struct fx *x)
{
    struct modfx *m = x->st;
    m->wet = q15(x->p[0] / 100);
    float del = x->p[5] * x->f.rate / 1000;         /* samples */
    m->base = (s32)(del * 65536);
    m->amp = (s32)(del * x->p[1] / 100 * 65536);
    m->fb = q15(x->p[2] / 100);
    m->inc = lfo_inc(x->p[3], (float)x->f.rate);
    m->sine = x->p[4] != 0;
    m->off = (u32)((s32)x->p[6] - 2) << 30;
}
static void mod_run(struct fx *x, s32 *s, u32 n)
{
    struct modfx *m = x->st;
    for (u32 i = 0; i < n; i++) {
        u32 ph = m->ph;
        m->ph += m->inc;
        for (u32 c = 0; c < x->f.ch; c++, s++) {
            u32 p = c ? ph + m->off : ph;
            s32 l = m->sine ? lfo_sin(p) : lfo_tri(p);
            s32 del = m->base + (s32)(((s64)m->amp * l) >> 15);
            if (del < 65536)
                del = 65536;
            s32 y = dl_frac(&m->d[c], (u32)del), in = *s;
            dl_put(&m->d[c], in + imul15(y, m->fb));
            *s = in + imul15(y - in, m->wet);
        }
    }
}

/* ------------------------------------------------------------------ echo */
/* p: wet/dry mix (%), feedback (%), left and right delay (ms), pan delay
 * (1: each echo goes to the other side) */
struct echo {
    struct dline d[2];
    u32 del[2];
    s32 wet, fb;
    u8 pan;
};

static int echo_alloc(struct fx *x)
{
    struct echo *e = x->st;
    u32 n = x->f.rate * 2 + 4;          /* 2000 ms */
    for (u32 c = 0; c < x->f.ch; c++)
        if (!dl_alloc(&e->d[c], n))
            return 0;
    return 1;
}
static void echo_update(struct fx *x)
{
    struct echo *e = x->st;
    e->wet = q15(x->p[0] / 100);
    e->fb = q15(x->p[1] / 100);
    for (int c = 0; c < 2; c++) {
        u32 d = (u32)(x->p[2 + c] * x->f.rate / 1000 + 0.5f);
        e->del[c] = d ? d : 1;
    }
    e->pan = x->p[4] != 0;
}
static void echo_run(struct fx *x, s32 *s, u32 n)
{
    struct echo *e = x->st;
    if (x->f.ch == 1) {
        for (u32 i = 0; i < n; i++) {
            s32 y = dl_tap(&e->d[0], e->del[0] - 1), in = s[i];
            dl_put(&e->d[0], in + imul15(y, e->fb));
            s[i] = in + imul15(y - in, e->wet);
        }
        return;
    }
    for (u32 i = 0; i < n; i++, s += 2) {
        s32 yl = dl_tap(&e->d[0], e->del[0] - 1), yr = dl_tap(&e->d[1], e->del[1] - 1);
        s32 l = s[0], r = s[1];
        dl_put(&e->d[0], l + imul15(e->pan ? yr : yl, e->fb));
        dl_put(&e->d[1], r + imul15(e->pan ? yl : yr, e->fb));
        s[0] = l + imul15(yl - l, e->wet);
        s[1] = r + imul15(yr - r, e->wet);
    }
}

/* ------------------------------------------------------------ distortion */
/* p: gain (dB), edge (%), post-EQ centre and bandwidth (Hz), pre-low-pass
 * cut-off (Hz). Low-pass, then a soft clipper whose knee gets harder with
 * the edge, then a band-pass at the post-EQ centre, then the gain. */
#define SHAPE_N 512
struct dist {
    s32 lp, lpy[2];
    struct biquad bp;
    s32 gain;                           /* Q15 */
    s16 shape[SHAPE_N + 1];             /* |x| (Q15 >> 6) to the clipped value */
};

static void dist_update(struct fx *x)
{
    struct dist *d = x->st;
    float rate = (float)x->f.rate, nyq = rate * 0.45f;
    d->lp = lp_coef(rate, x->p[4]);
    float c = x->p[2] < nyq ? x->p[2] : nyq, bw = x->p[3];
    bq_band(&d->bp, rate, c, c / bw);
    d->gain = q15(fx_db(x->p[0]));
    /* y = x (1 + k) / (1 + k |x|): k from 0 (no change) up to 50 */
    float k = x->p[1] / 2;
    for (int i = 0; i <= SHAPE_N; i++) {
        float v = (float)i / SHAPE_N;
        d->shape[i] = (s16)sat16(q15(v * (1 + k) / (1 + k * v)));
    }
}
static void dist_run(struct fx *x, s32 *s, u32 n)
{
    struct dist *d = x->st;
    for (u32 i = 0; i < n; i++)
        for (u32 c = 0; c < x->f.ch; c++, s++) {
            d->lpy[c] += imul15(*s - d->lpy[c], d->lp);
            s32 v = sat16(d->lpy[c]), a = v < 0 ? -v : v;
            u32 j = (u32)a >> 6, f = (u32)a & 63;
            s32 y = d->shape[j] + (((d->shape[j + 1 > SHAPE_N ? SHAPE_N : j + 1] - d->shape[j]) * (s32)f) >> 6);
            y = bq_run(&d->bp, c, v < 0 ? -y : y);
            *s = imul15(y, d->gain);
        }
}

/* ------------------------------------------------------------ compressor */
/* p: gain (dB), attack and release (ms), threshold (dB), ratio (x:1),
 * pre-delay (ms). The level is followed per sample (the louder channel);
 * the gain is worked out every 16 frames from it and moves there
 * linearly; the sound itself is delayed by the pre-delay, so that the gain
 * is down before a loud start arrives. */
#define COMP_STEP 16
struct comp {
    struct dline d[2];
    u32 pre;                            /* samples */
    s32 att, rel;                       /* Q16 */
    s32 env;                            /* level, Q8 (<< 8 of the 16-bit range) */
    s32 g, gto, gstep;                  /* gain Q16 now, its goal, step per frame */
    u32 left;                           /* frames to the next gain */
    float thr, slope, makeup;
};

static int comp_alloc(struct fx *x)
{
    struct comp *k = x->st;
    u32 n = x->f.rate * 4 / 1000 + 4;   /* 4 ms */
    for (u32 c = 0; c < x->f.ch; c++)
        if (!dl_alloc(&k->d[c], n))
            return 0;
    k->g = k->gto = 65536;
    return 1;
}
static s32 time_coef(float ms, float rate)
{
    float n = ms * rate / 1000;
    return n < 1 ? 65535 : (s32)((1 - fx_exp(-1 / n)) * 65536);
}
static void comp_update(struct fx *x)
{
    struct comp *k = x->st;
    float rate = (float)x->f.rate;
    k->makeup = x->p[0];
    k->att = time_coef(x->p[1], rate);
    k->rel = time_coef(x->p[2], rate);
    k->thr = x->p[3];
    k->slope = 1 - 1 / x->p[4];
    k->pre = (u32)(x->p[5] * rate / 1000 + 0.5f);
}
static s32 comp_gain(struct comp *k)
{
    float lvl = fx_todb((float)k->env / (32768.0f * 256));
    float db = k->makeup + (lvl > k->thr ? (k->thr - lvl) * k->slope : 0);
    float g = fx_db(db) * 65536;
    return g > 2147483000.0f ? 2147483000 : (s32)g;
}
static void comp_run(struct fx *x, s32 *s, u32 n)
{
    struct comp *k = x->st;
    for (u32 i = 0; i < n; i++, s += x->f.ch) {
        s32 a = s[0] < 0 ? -s[0] : s[0];
        if (x->f.ch == 2) {
            s32 b = s[1] < 0 ? -s[1] : s[1];
            if (b > a)
                a = b;
        }
        a <<= 8;
        k->env += (s32)(((s64)(a - k->env) * (a > k->env ? k->att : k->rel)) >> 16);
        if (!k->left--) {
            k->left = COMP_STEP - 1;
            k->g = k->gto;
            k->gto = comp_gain(k);
            k->gstep = (k->gto - k->g) / COMP_STEP;
        }
        k->g += k->gstep;
        for (u32 c = 0; c < x->f.ch; c++) {
            s32 v = s[c];
            if (k->pre) {
                s32 in = v;
                v = dl_tap(&k->d[c], k->pre - 1);
                dl_put(&k->d[c], in);
            }
            s64 y = ((s64)v * k->g) >> 16;
            s[c] = y > (1 << 22) ? 1 << 22 : y < -(1 << 22) ? -(1 << 22) : (s32)y;
        }
    }
}

/* ---------------------------------------------------- parametric equalizer */
/* p: centre (Hz), bandwidth (semitones), gain (dB). One peaking section;
 * the centre stays below a third of the rate. */
struct peq { struct biquad q; u8 flat; };

static void peq_update(struct fx *x)
{
    struct peq *e = x->st;
    float rate = (float)x->f.rate, c = x->p[0];
    if (c > rate / 3)
        c = rate / 3;
    bq_peak(&e->q, rate, c, x->p[1] / 12, x->p[2]);
    e->flat = x->p[2] == 0;
}
static void peq_run(struct fx *x, s32 *s, u32 n)
{
    struct peq *e = x->st;
    if (e->flat) {                      /* 0 dB: the section passes the sound as it is */
        bq_clear(&e->q);
        return;
    }
    for (u32 i = 0; i < n; i++)
        for (u32 c = 0; c < x->f.ch; c++, s++)
            *s = bq_run(&e->q, c, *s);
}

/* ---------------------------------------------------------------- reverbs */
/* Both reverbs are a feedback delay network: 4 or 8 delay lines fed back
 * through a Householder matrix (lossless; it only adds and shifts), each
 * with the gain that makes the sound fall by 60 dB in the decay time and a
 * high-frequency shelf in the loop for the shorter decay of high
 * frequencies, after one or more all-pass diffusers. The I3DL2 reverb
 * adds early reflections (taps of a delay line of the input) and the
 * room's high-frequency filter on the way in. */
#define FDN_MAX 8
static const float fdn_ms[FDN_MAX] = { 29.7f, 37.1f, 41.1f, 43.7f, 31.3f, 47.3f, 53.9f, 59.3f };
static const float diff_ms[4] = { 4.7f, 3.6f, 12.7f, 9.3f };
static const float er_ms[6] = { 0.0f, 3.1f, 5.3f, 7.9f, 10.7f, 13.9f };
static const s32 er_w[6] = { 32767, 27000, 23000, 19000, 16000, 13000 };

struct verb {
    struct dline line[FDN_MAX];
    u32 len[FDN_MAX];
    s32 g[FDN_MAX], h[FDN_MAX], lpy[FDN_MAX];   /* loop gain, HF shelf (Q15), shelf state */
    s32 lpc;                            /* shelf low-pass coefficient (Q15) */
    u32 n;                              /* lines in use */
    struct dline dif[4];
    u32 difl[4], ndif;
    s32 difg;                           /* all-pass coefficient Q15 */
    /* I3DL2 only */
    struct dline pre;                   /* the input, for the reflections and the late part */
    u32 er_tap[6], late_tap;
    s32 er_gain, late_gain, room;       /* Q15 */
    s32 room_hf, room_lp, room_y;       /* the room's HF shelf */
    /* Waves */
    s32 in_gain, mix;                   /* Q15 */
    u8 i3dl2;
};

static int verb_alloc(struct fx *x)
{
    struct verb *v = x->st;
    float r = (float)x->f.rate / 1000;
    for (int i = 0; i < FDN_MAX; i++)
        if (!dl_alloc(&v->line[i], (u32)(fdn_ms[i] * r) + 2))
            return 0;
    for (int i = 0; i < 4; i++)
        if (!dl_alloc(&v->dif[i], (u32)(diff_ms[i] * r) + 2))
            return 0;
    if (x->kind == FX_I3DL2 && !dl_alloc(&v->pre, (u32)((300 + 100 + 14) * r) + 4))
        return 0;
    v->i3dl2 = x->kind == FX_I3DL2;
    return 1;
}
static void verb_clear(struct verb *v)
{
    for (int i = 0; i < FDN_MAX; i++) {
        dl_clear(&v->line[i]);
        v->lpy[i] = 0;
    }
    for (int i = 0; i < 4; i++)
        dl_clear(&v->dif[i]);
    dl_clear(&v->pre);
    v->room_y = 0;
}
/* the lines' lengths and gains for a decay time t (s), a high-frequency
 * decay time ratio hr, density d (0..1), shelf frequency hf */
static void verb_lines(struct verb *v, float rate, float t, float hr, float d, float hf)
{
    float scale = 0.4f + 0.6f * d;
    for (u32 i = 0; i < v->n; i++) {
        float len = fdn_ms[i] * scale * rate / 1000;
        v->len[i] = (u32)len < 2 ? 2 : (u32)len;
        float g = fx_exp2(-9.96578428f * v->len[i] / (rate * t));         /* 10^(-3 len / (rate t)) */
        float gh = fx_exp2(-9.96578428f * v->len[i] / (rate * t * hr));
        v->g[i] = q15(g > 0.9999f ? 0.9999f : g);
        float h = gh / g;
        v->h[i] = q15(h > 1 ? 1 : h);
    }
    v->lpc = lp_coef(rate, hf);
}
static void verb_diffusers(struct verb *v, float rate, u32 n, float amount)
{
    v->ndif = n;
    v->difg = q15(0.7f * amount);
    for (u32 i = 0; i < 4; i++)
        v->difl[i] = (u32)(diff_ms[i] * rate / 1000);
}
static void i3dl2_update(struct fx *x)
{
    struct verb *v = x->st;
    float rate = (float)x->f.rate;
    v->n = x->quality >= 2 ? 8 : 4;
    verb_lines(v, rate, x->p[3], x->p[4], x->p[10] / 100, x->p[11]);
    verb_diffusers(v, rate, x->quality == 0 ? 0 : x->quality == 3 ? 4 : 2, x->p[9] / 100);
    float room = x->p[0], hf = x->p[1];
    v->room = q15(fx_db(room / 100));
    v->room_hf = q15(fx_db(hf / 100));
    v->room_lp = lp_coef(rate, x->p[11]);
    v->er_gain = q15(fx_db(x->p[5] / 100) > 1 ? 1 : fx_db(x->p[5] / 100));
    float lg = fx_db(x->p[7] / 100);    /* up to +20 dB: Q15 of a gain above 1 is fine in s32 */
    v->late_gain = (s32)(lg * 32768);
    float erd = x->p[6] * rate, ld = (x->p[6] + x->p[8]) * rate;
    for (int i = 0; i < 6; i++)
        v->er_tap[i] = (u32)(erd + er_ms[i] * rate / 1000);
    v->late_tap = (u32)ld;
}
static void waves_update(struct fx *x)
{
    struct verb *v = x->st;
    float rate = (float)x->f.rate;
    v->n = 4;
    verb_lines(v, rate, x->p[2] / 1000, x->p[3], 1, 3000);
    verb_diffusers(v, rate, 2, 1);
    v->in_gain = q15(fx_db(x->p[0]));
    v->mix = q15(fx_db(x->p[1]));
}
static inline s32 allpass(struct dline *d, u32 len, s32 g, s32 x)
{
    s32 z = dl_tap(d, len - 1);
    s32 w = x - imul15(z, g);
    dl_put(d, w);
    return z + imul15(w, g);
}
/* one frame of the late part: in (mono) to *l, *r */
static inline void fdn(struct verb *v, s32 in, s32 *l, s32 *r)
{
    s32 y[FDN_MAX], sum = 0;
    for (u32 i = 0; i < v->ndif; i++)
        in = allpass(&v->dif[i], v->difl[i], v->difg, in);
    for (u32 i = 0; i < v->n; i++) {
        s32 t = dl_tap(&v->line[i], v->len[i] - 1);
        v->lpy[i] += imul15(t - v->lpy[i], v->lpc);         /* HF shelf: lows pass, highs by h */
        t = v->lpy[i] + imul15(t - v->lpy[i], v->h[i]);
        y[i] = imul15(t, v->g[i]);
        sum += y[i];
    }
    sum = v->n == 8 ? sum >> 2 : sum >> 1;                  /* 2/N of the sum */
    s32 ol = 0, or = 0;
    for (u32 i = 0; i < v->n; i++) {
        dl_put(&v->line[i], y[i] - sum + (i & 1 ? -in : in));
        if (i & 1)
            or += y[i];
        else
            ol += y[i];
    }
    *l = v->n == 8 ? ol >> 1 : ol;
    *r = v->n == 8 ? or >> 1 : or;
}
static void i3dl2_run(struct fx *x, s32 *s, u32 n)
{
    struct verb *v = x->st;
    u32 ch = x->f.ch;
    for (u32 i = 0; i < n; i++, s += ch) {
        s32 in = ch == 2 ? (s[0] + s[1]) >> 1 : s[0];
        v->room_y += imul15(in - v->room_y, v->room_lp);    /* the room's HF level */
        in = v->room_y + imul15(in - v->room_y, v->room_hf);
        dl_put(&v->pre, imul15(in, v->room));
        s32 el = 0, er = 0;
        for (int t = 0; t < 6; t++) {
            s32 e = imul15(dl_tap(&v->pre, v->er_tap[t]), er_w[t]);
            if (t & 1)
                er += e;
            else
                el += e;
        }
        el = imul15(el >> 1, v->er_gain);
        er = imul15(er >> 1, v->er_gain);
        s32 late = (s32)(((s64)dl_tap(&v->pre, v->late_tap) * v->late_gain) >> 15);
        s32 ll, lr;
        fdn(v, sat16(late) >> 1, &ll, &lr);
        if (ch == 2) {
            s[0] += el + ll;
            s[1] += er + lr;
        } else
            s[0] += ((el + er) >> 1) + ((ll + lr) >> 1);
    }
}
static void waves_run(struct fx *x, s32 *s, u32 n)
{
    struct verb *v = x->st;
    u32 ch = x->f.ch;
    for (u32 i = 0; i < n; i++, s += ch) {
        for (u32 c = 0; c < ch; c++)
            s[c] = imul15(s[c], v->in_gain);
        s32 in = ch == 2 ? (s[0] + s[1]) >> 1 : s[0];
        s32 l, r;
        fdn(v, in >> 1, &l, &r);
        if (ch == 2) {
            s[0] += imul15(l, v->mix);
            s[1] += imul15(r, v->mix);
        } else
            s[0] += imul15((l + r) >> 1, v->mix);
    }
}

/* ------------------------------------------------------------- dispatch */

static const u32 st_size[FX_COUNT] = {
    sizeof(struct gargle), sizeof(struct modfx), sizeof(struct modfx), sizeof(struct echo),
    sizeof(struct dist), sizeof(struct comp), sizeof(struct peq), sizeof(struct verb), sizeof(struct verb),
};

void fx_free(struct fx *x)
{
    if (!x->st)
        return;
    switch (x->kind) {
    case FX_CHORUS: case FX_FLANGER:
        for (int c = 0; c < 2; c++)
            dl_free(&((struct modfx *)x->st)->d[c]);
        break;
    case FX_ECHO:
        for (int c = 0; c < 2; c++)
            dl_free(&((struct echo *)x->st)->d[c]);
        break;
    case FX_COMPRESSOR:
        for (int c = 0; c < 2; c++)
            dl_free(&((struct comp *)x->st)->d[c]);
        break;
    case FX_I3DL2: case FX_WAVES: {
        struct verb *v = x->st;
        for (int i = 0; i < FDN_MAX; i++)
            dl_free(&v->line[i]);
        for (int i = 0; i < 4; i++)
            dl_free(&v->dif[i]);
        dl_free(&v->pre);
        break;
    }
    }
    mem_free(x->st);
    x->st = NULL;
    x->ready = 0;
}

int fx_alloc(struct fx *x)
{
    fx_free(x);
    sintab_init();
    x->st = mem_alloc(st_size[x->kind]);
    if (!x->st)
        return 0;
    int ok = 1;
    switch (x->kind) {
    case FX_CHORUS: ok = mod_alloc(x, 20); break;
    case FX_FLANGER: ok = mod_alloc(x, 4); break;
    case FX_ECHO: ok = echo_alloc(x); break;
    case FX_COMPRESSOR: ok = comp_alloc(x); break;
    case FX_I3DL2: case FX_WAVES: ok = verb_alloc(x); break;
    }
    if (!ok) {
        fx_free(x);
        return 0;
    }
    x->ready = 1;
    x->dirty = 1;
    return 1;
}

void fx_reset(struct fx *x)
{
    if (!x->st)
        return;
    switch (x->kind) {
    case FX_GARGLE: ((struct gargle *)x->st)->ph = 0; break;
    case FX_CHORUS: case FX_FLANGER: {
        struct modfx *m = x->st;
        dl_clear(&m->d[0]);
        dl_clear(&m->d[1]);
        m->ph = 0;
        break;
    }
    case FX_ECHO:
        dl_clear(&((struct echo *)x->st)->d[0]);
        dl_clear(&((struct echo *)x->st)->d[1]);
        break;
    case FX_DISTORTION: {
        struct dist *d = x->st;
        d->lpy[0] = d->lpy[1] = 0;
        bq_clear(&d->bp);
        break;
    }
    case FX_COMPRESSOR: {
        struct comp *k = x->st;
        dl_clear(&k->d[0]);
        dl_clear(&k->d[1]);
        k->env = 0;
        k->left = 0;
        k->gstep = 0;
        break;
    }
    case FX_PARAMEQ: bq_clear(&((struct peq *)x->st)->q); break;
    case FX_I3DL2: case FX_WAVES: verb_clear(x->st); break;
    }
}

void fx_update(struct fx *x)
{
    if (!x->st)
        return;
    x->dirty = 0;
    switch (x->kind) {
    case FX_GARGLE: {
        struct gargle *g = x->st;
        g->inc = lfo_inc(x->p[0], (float)x->f.rate);
        g->square = x->p[1] != 0;
        break;
    }
    case FX_CHORUS: case FX_FLANGER: mod_update(x); break;
    case FX_ECHO: echo_update(x); break;
    case FX_DISTORTION: dist_update(x); break;
    case FX_COMPRESSOR: comp_update(x); break;
    case FX_PARAMEQ: peq_update(x); break;
    case FX_I3DL2: i3dl2_update(x); break;
    case FX_WAVES: waves_update(x); break;
    }
}

void fx_run(struct fx *x, s32 *s, u32 n)
{
    if (!x->st)
        return;
    if (x->dirty)
        fx_update(x);
    switch (x->kind) {
    case FX_GARGLE: gargle_run(x, s, n); break;
    case FX_CHORUS: case FX_FLANGER: mod_run(x, s, n); break;
    case FX_ECHO: echo_run(x, s, n); break;
    case FX_DISTORTION: dist_run(x, s, n); break;
    case FX_COMPRESSOR: comp_run(x, s, n); break;
    case FX_PARAMEQ: peq_run(x, s, n); break;
    case FX_I3DL2: i3dl2_run(x, s, n); break;
    case FX_WAVES: waves_run(x, s, n); break;
    }
}
