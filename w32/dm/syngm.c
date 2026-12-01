/* The synthesizer's built-in General MIDI set: what a channel plays when
 * no DLS instrument was downloaded for its patch (Windows' own GM
 * collection, GM.DLS, is not ours to ship; a user's copy is used when the
 * registry names one, see dmusic.md). Every program maps to one of 16
 * families, each a generated single-cycle wave with an envelope of its
 * own; the drum kit is noise and swept sines. Our choice throughout.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "synth.h"

enum { W_SINE, W_TRI, W_SAW, W_SQUARE, W_ORGAN, W_PIANO, W_STRING, W_REED, W_BRASS, W_NOISE, W_COUNT };

#define CYCLE 256u
#define CYCLE_RATE 66976u               /* one cycle at middle C (261.63 Hz) */

/* harmonic amplitudes (of 1000) of each generated wave */
static const u16 harm[W_NOISE][12] = {
    [W_SINE] = { 1000 },
    [W_TRI] = { 1000, 0, 111, 0, 40, 0, 20, 0, 12 },
    [W_SAW] = { 1000, 500, 333, 250, 200, 167, 143, 125, 111, 100, 91, 83 },
    [W_SQUARE] = { 1000, 0, 333, 0, 200, 0, 143, 0, 111, 0, 91 },
    [W_ORGAN] = { 1000, 700, 450, 300, 0, 200, 0, 150 },
    [W_PIANO] = { 1000, 450, 280, 180, 120, 80, 50, 30 },
    [W_STRING] = { 1000, 600, 420, 320, 250, 200, 160, 130, 100, 80 },
    [W_REED] = { 1000, 100, 500, 80, 330, 60, 200, 40, 120 },
    [W_BRASS] = { 1000, 800, 600, 450, 330, 240, 170, 120, 80 },
};

static void make(struct swave *w, u32 len, u32 rate)
{
    w->data = dm_alloc((len + 1) * sizeof(s16));
    w->len = w->data ? len : 0;
    w->rate = rate;
    w->users = 1;                       /* never freed while the synth lives */
}

void gm_make_waves(struct syn *s)
{
    static s32 tmp[CYCLE];
    for (u32 k = 0; k < W_NOISE; k++) {
        struct swave *w = &s->builtin[k];
        make(w, CYCLE, CYCLE_RATE);
        if (!w->data)
            continue;
        s32 peak = 1;
        for (u32 i = 0; i < CYCLE; i++) {
            s32 x = 0;
            for (u32 h = 0; h < 12; h++)
                if (harm[k][h])
                    x += sine256[(i * (h + 1)) & 255] * (s32)harm[k][h] / 1000;
            tmp[i] = x;
            if (iabs(x) > peak)
                peak = iabs(x);
        }
        for (u32 i = 0; i < CYCLE; i++)
            w->data[i] = (s16)(tmp[i] * 30000 / peak);
        w->data[CYCLE] = w->data[0];
    }
    struct swave *n = &s->builtin[W_NOISE];
    make(n, 8192, 44100);
    if (n->data) {
        u32 r = 0x1234567;
        for (u32 i = 0; i < 8192; i++) {
            r = r * 1103515245u + 12345u;
            n->data[i] = (s16)((s32)(r >> 16) - 32768) * 3 / 4;
        }
        n->data[8192] = n->data[0];
    }
}

void gm_free_waves(struct syn *s)
{
    for (u32 k = 0; k < W_COUNT; k++) {
        dm_free(s->builtin[k].data);
        s->builtin[k].data = NULL;
        s->builtin[k].len = 0;
    }
}

/* milliseconds to timecents (0: a time of zero) */
static s32 ms_tc(u32 ms)
{
    if (!ms)
        return TC_ZERO;
    u64 want = ((u64)ms << 16) / 1000;  /* seconds, Q16 */
    s32 lo = -20000, hi = 12000;
    while (lo < hi) {
        s32 mid = (lo + hi) >> 1;
        if (pow2c(mid) < want)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

struct fam { u8 wave; u16 attack, decay, sustain, release; };   /* ms, per cent */
static const struct fam fams[16] = {
    { W_PIANO, 2, 1800, 0, 250 },       /* piano */
    { W_TRI, 1, 900, 0, 300 },          /* chromatic percussion */
    { W_ORGAN, 8, 0, 100, 60 },         /* organ */
    { W_STRING, 2, 1500, 0, 200 },      /* guitar */
    { W_SAW, 3, 900, 40, 100 },         /* bass */
    { W_STRING, 60, 0, 100, 250 },      /* strings */
    { W_STRING, 120, 0, 100, 350 },     /* ensemble */
    { W_BRASS, 25, 300, 80, 120 },      /* brass */
    { W_REED, 20, 0, 100, 100 },        /* reed */
    { W_SINE, 30, 0, 100, 120 },        /* pipe */
    { W_SQUARE, 5, 0, 100, 80 },        /* synth lead */
    { W_TRI, 250, 0, 100, 500 },        /* synth pad */
    { W_TRI, 100, 1500, 30, 600 },      /* synth effects */
    { W_SAW, 2, 1000, 0, 200 },         /* ethnic */
    { W_SINE, 1, 400, 0, 200 },         /* percussive */
    { W_NOISE, 50, 1000, 0, 300 },      /* sound effects */
};

enum { D_KICK = 1, D_SNARE, D_STICK, D_HAT, D_OPENHAT, D_TOM, D_CRASH, D_RIDE, D_BELL, D_SHORT };
static u8 drum_kind(int key)
{
    switch (key) {
    case 35: case 36: return D_KICK;
    case 38: case 40: case 39: return D_SNARE;
    case 37: case 75: case 76: case 77: return D_STICK;
    case 42: case 44: return D_HAT;
    case 46: return D_OPENHAT;
    case 41: case 43: case 45: case 47: case 48: case 50: return D_TOM;
    case 49: case 52: case 55: case 57: return D_CRASH;
    case 51: case 53: case 59: return D_RIDE;
    case 56: case 80: case 81: return D_BELL;
    default: return key >= 27 && key <= 87 ? D_SHORT : 0;
    }
}

static void base(struct sregion *r, struct swave *w)
{
    memset(r, 0, sizeof *r);
    r->khi = r->vhi = 127;
    r->wave = w;
    r->loop_start = 0;
    r->loop_len = w->len;
    r->has_art = 1;
    struct sart *a = &r->art;
    a->lfo_freq = -851;
    a->lfo_delay = TC_ZERO;
    a->eg1_delay = a->eg1_attack = a->eg1_hold = a->eg1_decay = a->eg1_release = TC_ZERO;
    a->eg2_delay = a->eg2_attack = a->eg2_hold = a->eg2_decay = a->eg2_release = TC_ZERO;
    a->eg1_sustain = a->eg2_sustain = 1000;
    a->key2pitch = 100;
}

/* cents from middle C to f Hz, for the fixed pitches of the drums */
static s32 cents_of(u32 hz)
{
    u64 want = ((u64)hz << 16) / 262;
    s32 lo = -6000, hi = 6000;
    while (lo < hi) {
        s32 mid = (lo + hi) >> 1;
        if (pow2c(mid) < want)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

int gm_region(struct syn *s, u32 patch, int drums, int note, struct sregion *r)
{
    if (!drums) {
        u32 prog = patch & 127;
        const struct fam *f = &fams[prog / 8];
        if (prog == 47)                 /* timpani: a tom, tuned */
            f = &fams[14];
        struct swave *w = &s->builtin[f->wave];
        if (!w->len)
            return 0;
        base(r, w);
        r->unity = 60;
        r->art.eg1_attack = ms_tc(f->attack);
        r->art.eg1_decay = f->decay ? ms_tc(f->decay) : TC_ZERO;
        r->art.eg1_sustain = f->sustain * 10;
        r->art.eg1_release = ms_tc(f->release);
        if (f->wave == W_NOISE)
            r->atten = 60;
        return 1;
    }
    u8 k = drum_kind(note);
    if (!k)
        return 0;
    int sine = k == D_KICK || k == D_TOM || k == D_BELL;
    struct swave *w = &s->builtin[sine ? W_SINE : W_NOISE];
    if (!w->len)
        return 0;
    base(r, w);
    r->unity = note;                    /* the drums do not follow the key */
    struct sart *a = &r->art;
    a->eg1_sustain = 0;
    a->eg1_release = ms_tc(30);
    switch (k) {
    case D_KICK:
        r->fine = cents_of(55);
        a->eg2_decay = ms_tc(40);
        a->eg2_sustain = 0;
        a->eg2_pitch = 2400;
        a->eg2_attack = TC_ZERO;
        a->eg1_decay = ms_tc(350);
        break;
    case D_TOM:
        r->fine = cents_of(80) + (note - 41) * 110;
        a->eg2_decay = ms_tc(120);
        a->eg2_sustain = 0;
        a->eg2_pitch = 500;
        a->eg1_decay = ms_tc(500);
        break;
    case D_BELL:
        r->fine = cents_of(800);
        a->eg1_decay = ms_tc(250);
        break;
    case D_SNARE:
        r->fine = -900;
        a->eg1_decay = ms_tc(note == 39 ? 140 : 200);
        r->atten = 20;
        break;
    case D_STICK:
        r->fine = 0;
        a->eg1_decay = ms_tc(40);
        break;
    case D_HAT:
        r->fine = 1200;
        a->eg1_decay = ms_tc(60);
        r->keygroup = 1;
        r->atten = 60;
        break;
    case D_OPENHAT:
        r->fine = 1200;
        a->eg1_decay = ms_tc(500);
        r->keygroup = 1;
        r->atten = 60;
        break;
    case D_CRASH:
        r->fine = 600;
        a->eg1_decay = ms_tc(1600);
        r->atten = 50;
        break;
    case D_RIDE:
        r->fine = 900;
        a->eg1_decay = ms_tc(900);
        r->atten = 70;
        break;
    default:
        r->fine = 300;
        a->eg1_decay = ms_tc(120);
        r->atten = 40;
        break;
    }
    return 1;
}
