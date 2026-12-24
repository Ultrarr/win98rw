/* The synthesizer of DMSYNTH.DLL: wavetable voices playing DLS
 * instruments (downloaded through IDirectMusicSynth::Download) or, for
 * patches nothing was downloaded for, our own built-in General MIDI set
 * made of generated waves. Integer arithmetic; the voices are mixed in
 * blocks of SYN_BLOCK samples, between which envelopes, LFOs and gains
 * are updated. See docs/directx/dmusic.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SYNTH_H
#define SYNTH_H
#include "dm.h"

#define SYN_BLOCK 32u                   /* samples between control updates */
#define SYN_MAX_VOICES 64u
#define SYN_MAX_GROUPS 64u

/* articulation in DLS units without the 16-bit fraction: times in
 * timecents, pitches in cents, gains in centibels, levels and pans in
 * tenths of a per cent */
struct sart {
    s32 lfo_freq, lfo_delay, lfo_vol, lfo_pitch, mw_vol, mw_pitch;
    s32 eg1_delay, eg1_attack, eg1_hold, eg1_decay, eg1_sustain, eg1_release, eg1_vel2atk, eg1_key2dec;
    s32 eg2_delay, eg2_attack, eg2_hold, eg2_decay, eg2_sustain, eg2_release, eg2_vel2atk, eg2_key2dec;
    s32 eg2_pitch;
    s32 pan, gain, key2pitch;           /* key2pitch: cents per key (100) */
};
#define TC_ZERO (-0x7FFFFFFF)           /* a time of zero */

struct swave {
    struct swave *next;
    u32 id;                             /* download id */
    s16 *data;                          /* the samples, one guard sample after them */
    u32 len, rate;
    u32 users;                          /* voices playing it */
    u8 dead;                            /* unloaded while still playing */
};

struct sregion {
    u16 klo, khi, vlo, vhi;
    u16 keygroup, options;
    u32 wave_id;
    struct swave *wave;                 /* looked up when first played */
    s32 unity, fine, atten;             /* note, cents, centibels */
    u32 loop_start, loop_len;           /* loop_len 0: no loop */
    u8 loop_release;                    /* the loop ends on release */
    u8 has_art;
    struct sart art;
};

struct sinst {
    struct sinst *next;
    u32 patch;                          /* bank MSB << 16 | LSB << 8 | program, F_INSTRUMENT_DRUMS */
    u32 nreg;
    struct sregion *reg;
    struct sart art;                    /* the instrument's own (has_art) */
    u8 has_art;
};

struct schan {
    u8 prog, msb, lsb, vol, expr, pan, mod, sustain, drums;
    u16 bend, rpn;                      /* rpn 0x3FFF: none selected */
    u8 bend_range, bend_cents;
    s32 tune;                           /* cents (RPN 1 and 2) */
    struct sinst *inst;                 /* NULL: the built-in one */
    u32 gen;                            /* inst is valid while gen == syn.gen */
    u32 priority;
};

enum { V_OFF, V_DELAY, V_ATTACK, V_HOLD, V_DECAY, V_SUSTAIN, V_RELEASE };

struct seg {                            /* an envelope generator */
    u8 st;
    u32 count;                          /* blocks left in delay/hold */
    s32 val;                            /* EG1: amplitude Q16 in attack, else attenuation cB Q8; EG2: level Q16 */
    s32 attack, decay, release;         /* steps per block, same units */
    s32 sustain;
};

struct svoice {
    u8 on, chan_note, vel, released, sust_held, keygroup;
    u16 chan;                           /* group * 16 + channel */
    u32 age;
    struct swave *wave;
    const s16 *data;
    u32 len, loop_start, loop_end;      /* loop_end 0: none */
    u8 loop_release;
    u32 pos, frac, inc;                 /* sample, 1/65536, Q16 step */
    u32 base_inc;                       /* step at the voice's base pitch, Q16 */
    s32 pitch;                          /* cents from the sample's own pitch */
    s32 atten;                          /* fixed attenuation cB: velocity, region, instrument */
    s32 pan;                            /* -500 .. 500 */
    struct seg eg1, eg2;
    u32 lfo_phase, lfo_step, lfo_delay; /* phase Q32 per block */
    struct sart art;                    /* a copy: built-in regions are made per note */
    s32 gl, gr;                         /* current gains, Q15 << 8 */
    s32 dgl, dgr;                       /* their steps per sample in this block */
    u8 fresh;
};

struct syn {
    u32 rate, chans, ngroups, nvoices;
    struct schan *ch;                   /* ngroups * 16 */
    struct svoice v[SYN_MAX_VOICES];
    struct swave *waves[64];            /* by id & 63 */
    struct sinst *insts;
    u32 gen, age;
    s32 master;                         /* cB, from GM master volume and the port volume */
    s32 *acc;                           /* the mix of one block: stereo */
    u8 lerp;                            /* linear interpolation (not on a 486) */
    struct swave builtin[10];           /* the generated waves */
    u32 voices_on, lost;
    u32 phase;                          /* samples into the current block */
};

int syn_init(struct syn *s, u32 rate, u32 chans, u32 groups, u32 voices);
void syn_done(struct syn *s);
void syn_groups(struct syn *s, u32 groups);
void syn_reset(struct syn *s);
void syn_midi(struct syn *s, u32 group, const u8 *m, u32 n);   /* one message */
void syn_render(struct syn *s, s16 *out, u32 frames);
HRESULT syn_download(struct syn *s, void *data, HANDLE *h);
HRESULT syn_unload(struct syn *s, HANDLE h);

/* syngm.c: the built-in instruments */
extern const struct sart art_default;   /* no articulation given (syneng.c) */
void wave_free(struct swave *w);
void inst_free(struct sinst *i);
void gm_make_waves(struct syn *s);
void gm_free_waves(struct syn *s);
/* fills a region and its articulation for a note of the built-in set;
 * 0 when there is nothing to play */
int gm_region(struct syn *s, u32 patch, int drums, int note, struct sregion *r);

/* tables (syntab.c) */
extern const u32 pow2_semi[12];         /* 2^(n/12), Q30 */
extern const u32 pow2_cent[100];        /* 2^(n/1200), Q30 */
extern const u16 cb_amp[961];           /* 10^(-cB/200), Q15 */
extern const u16 curve_cb[128];         /* 400 log10(127/v): velocity, CC7, CC11 */
extern const u16 pan_sin[129];          /* sin(n/128 * pi/2), Q15 */
extern const s16 sine256[256];          /* one period, Q15 */
u64 pow2c(s32 cents);                   /* 2^(cents/1200), Q16 */
#endif
