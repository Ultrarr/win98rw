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
    w->data = mem_alloc((len + 1) * sizeof(s16));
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
        mem_free(s->builtin[k].data);
        s->builtin[k].data = NULL;
        s->builtin[k].len = 0;
    }
}

/* the cents of a ratio (Q16) between two bounds */
static s32 cents(u64 ratio, s32 lo, s32 hi)
{
    while (lo < hi) {
        s32 mid = (lo + hi) >> 1;
        if (pow2c(mid) < ratio)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

/* milliseconds to timecents (0: a time of zero) */
static s32 ms_tc(u32 ms)
{
    return ms ? cents(((u64)ms << 16) / 1000, -20000, 12000) : TC_ZERO;
}

/* cents from middle C to f Hz, for the fixed pitches of the drums */
static s32 cents_of(u32 hz)
{
    return cents(((u64)hz << 16) / 262, -6000, 6000);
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

/* the drums: a sine at hz, swept down by a pitch envelope, or noise */
enum { D_KICK = 1, D_SNARE, D_STICK, D_HAT, D_OPENHAT, D_TOM, D_CRASH, D_RIDE, D_BELL, D_SHORT };
static const struct drum { u16 hz, sweep, sweep_ms; s16 fine; u16 decay; u8 atten, group; } drum_tab[] = {
    [D_KICK] = { 55, 2400, 40, 0, 350, 0, 0 },
    [D_TOM] = { 80, 500, 120, 0, 500, 0, 0 },
    [D_BELL] = { 800, 0, 0, 0, 250, 0, 0 },
    [D_SNARE] = { 0, 0, 0, -900, 200, 20, 0 },
    [D_STICK] = { 0, 0, 0, 0, 40, 0, 0 },
    [D_HAT] = { 0, 0, 0, 1200, 60, 60, 1 },
    [D_OPENHAT] = { 0, 0, 0, 1200, 500, 60, 1 },
    [D_CRASH] = { 0, 0, 0, 600, 1600, 50, 0 },
    [D_RIDE] = { 0, 0, 0, 900, 900, 70, 0 },
    [D_SHORT] = { 0, 0, 0, 300, 120, 40, 0 },
};
#define DRUM_LO 27
#define DRUM_HI 87
static const u8 drum_kind[DRUM_HI + 1 - DRUM_LO] = {    /* the others: D_SHORT */
#define K(n) [n - DRUM_LO]
    K(35) = D_KICK, K(36) = D_KICK, K(37) = D_STICK, K(38) = D_SNARE, K(39) = D_SNARE,
    K(40) = D_SNARE, K(41) = D_TOM, K(42) = D_HAT, K(43) = D_TOM, K(44) = D_HAT, K(45) = D_TOM,
    K(46) = D_OPENHAT, K(47) = D_TOM, K(48) = D_TOM, K(49) = D_CRASH, K(50) = D_TOM,
    K(51) = D_RIDE, K(52) = D_CRASH, K(53) = D_RIDE, K(55) = D_CRASH, K(56) = D_BELL,
    K(57) = D_CRASH, K(59) = D_RIDE, K(75) = D_STICK, K(76) = D_STICK, K(77) = D_STICK,
    K(80) = D_BELL, K(81) = D_BELL,
#undef K
};

static void base(struct sregion *r, struct swave *w)
{
    memset(r, 0, sizeof *r);
    r->khi = r->vhi = 127;
    r->wave = w;
    r->loop_len = w->len;
    r->has_art = 1;
    r->art = art_default;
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
        r->art.eg1_decay = ms_tc(f->decay);
        r->art.eg1_sustain = f->sustain * 10;
        r->art.eg1_release = ms_tc(f->release);
        if (f->wave == W_NOISE)
            r->atten = 60;
        return 1;
    }
    if (note < DRUM_LO || note > DRUM_HI)
        return 0;
    u32 k = drum_kind[note - DRUM_LO];
    const struct drum *d = &drum_tab[k ? k : D_SHORT];
    struct swave *w = &s->builtin[d->hz ? W_SINE : W_NOISE];
    if (!w->len)
        return 0;
    base(r, w);
    r->unity = note;                    /* the drums do not follow the key */
    r->fine = d->hz ? cents_of(d->hz) : d->fine;
    if (k == D_TOM)
        r->fine += (note - 41) * 110;
    r->atten = d->atten;
    r->keygroup = d->group;
    struct sart *a = &r->art;
    a->eg1_decay = ms_tc(note == 39 ? 140 : d->decay);  /* 39: the hand clap */
    a->eg1_sustain = 0;
    a->eg1_release = ms_tc(30);
    if (d->sweep) {
        a->eg2_pitch = d->sweep;
        a->eg2_decay = ms_tc(d->sweep_ms);
        a->eg2_sustain = 0;
    }
    return 1;
}
