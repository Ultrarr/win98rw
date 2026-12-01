/* The synthesizer's engine (synth.h): channels, MIDI messages, voices,
 * envelopes, LFO and the mix. Built for speed (-O2).
 *
 * The DLS Level 1 model with the Level 2 delay and hold segments: a
 * sample with an optional forward loop, played at a pitch from the note,
 * the region's unity note and fine tune, the channel's tuning and pitch
 * bend, the pitch envelope (EG2) and the LFO; its gain from velocity,
 * CC7 and CC11 on the concave curve, the region's attenuation, the
 * volume envelope (EG1) and the LFO; constant-power pan. Times of the
 * envelopes are taken at block boundaries (SYN_BLOCK samples), gains are
 * ramped across a block. Our choices: a 4-block release at least (no
 * clicks), 6 dB of headroom per voice, no filter, reverb or chorus.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "synth.h"

static const struct sart art_default = {
    .lfo_freq = -851, .lfo_delay = TC_ZERO,
    .eg1_delay = TC_ZERO, .eg1_attack = TC_ZERO, .eg1_hold = TC_ZERO, .eg1_decay = TC_ZERO,
    .eg1_sustain = 1000, .eg1_release = TC_ZERO,
    .eg2_delay = TC_ZERO, .eg2_attack = TC_ZERO, .eg2_hold = TC_ZERO, .eg2_decay = TC_ZERO,
    .eg2_sustain = 1000, .eg2_release = TC_ZERO,
    .key2pitch = 100,
};

#define HEADROOM 60                     /* cB per voice */

static int has_cpuid(void)
{
    u32 a, b;
    __asm__ volatile("pushfl\n\tpopl %0\n\tmovl %0, %1\n\txorl $0x200000, %0\n\tpushl %0\n\tpopfl\n\t"
                     "pushfl\n\tpopl %0\n\tpushl %1\n\tpopfl" : "=&r"(a), "=&r"(b));
    return ((a ^ b) & 0x200000) != 0;
}

static int is_486(void)
{
    if (!has_cpuid())
        return 1;
    u32 eax = 1, ebx, ecx = 0, edx;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    return ((eax >> 8) & 15) < 5;
}

static void chan_reset(struct schan *c, int drums)
{
    u8 prog = c->prog, msb = c->msb, lsb = c->lsb;
    memset(c, 0, sizeof *c);
    c->prog = prog; c->msb = msb; c->lsb = lsb;
    c->vol = 100;
    c->expr = 127;
    c->pan = 64;
    c->bend = 8192;
    c->bend_range = 2;
    c->rpn = 0x3FFF;
    c->drums = (u8)drums;
}

static void chans_init(struct schan *c, u32 from, u32 to)
{
    for (u32 i = from; i < to; i++) {
        memset(&c[i], 0, sizeof c[i]);
        chan_reset(&c[i], (i & 15) == 9);
    }
}

int syn_init(struct syn *s, u32 rate, u32 chans, u32 groups, u32 voices)
{
    memset(s, 0, sizeof *s);
    s->rate = rate;
    s->chans = chans;
    s->ngroups = groups ? (groups > SYN_MAX_GROUPS ? SYN_MAX_GROUPS : groups) : 1;
    s->nvoices = voices ? (voices > SYN_MAX_VOICES ? SYN_MAX_VOICES : voices) : 32;
    s->ch = dm_alloc(SYN_MAX_GROUPS * 16 * sizeof(struct schan));
    s->acc = dm_alloc(SYN_BLOCK * 2 * sizeof(s32));
    if (!s->ch || !s->acc)
        return 0;
    chans_init(s->ch, 0, SYN_MAX_GROUPS * 16);
    s->lerp = (u8)!is_486();
    s->gen = 1;
    gm_make_waves(s);
    return 1;
}

static void wave_put(struct swave *w);

void syn_done(struct syn *s)
{
    for (u32 i = 0; i < SYN_MAX_VOICES; i++)
        if (s->v[i].on) {
            s->v[i].on = 0;
            wave_put(s->v[i].wave);
        }
    while (s->insts) {
        struct sinst *n = s->insts->next;
        dm_free(s->insts->reg);
        dm_free(s->insts);
        s->insts = n;
    }
    for (u32 i = 0; i < 64; i++)
        while (s->waves[i]) {
            struct swave *n = s->waves[i]->next;
            dm_free(s->waves[i]->data);
            dm_free(s->waves[i]);
            s->waves[i] = n;
        }
    gm_free_waves(s);
    dm_free(s->ch);
    dm_free(s->acc);
    s->ch = NULL;
    s->acc = NULL;
}

void syn_groups(struct syn *s, u32 groups)
{
    if (!groups)
        groups = 1;
    if (groups > SYN_MAX_GROUPS)
        groups = SYN_MAX_GROUPS;
    if (groups > s->ngroups)
        chans_init(s->ch, s->ngroups * 16, groups * 16);
    s->ngroups = groups;
}

void syn_reset(struct syn *s)
{
    for (u32 i = 0; i < SYN_MAX_VOICES; i++)
        if (s->v[i].on) {
            s->v[i].on = 0;
            wave_put(s->v[i].wave);
        }
    s->voices_on = 0;
    for (u32 i = 0; i < SYN_MAX_GROUPS * 16; i++) {
        s->ch[i].prog = s->ch[i].msb = s->ch[i].lsb = 0;
        chan_reset(&s->ch[i], (i & 15) == 9);
    }
    s->master = 0;
}

/* ---------------------------------------------------------- waves */

static void wave_put(struct swave *w)
{
    if (!w || !w->users)
        return;
    if (!--w->users && w->dead) {
        dm_free(w->data);
        dm_free(w);
    }
}

static struct swave *wave_find(struct syn *s, u32 id)
{
    for (struct swave *w = s->waves[id & 63]; w; w = w->next)
        if (w->id == id)
            return w;
    return NULL;
}

/* -------------------------------------------------- instruments */

static struct sinst *inst_find(struct syn *s, u32 patch)
{
    for (struct sinst *i = s->insts; i; i = i->next)
        if (i->patch == patch)
            return i;
    return NULL;
}

/* the instrument a channel plays: its patch, else the same program in
 * bank 0 (GS and XG variations on a GM set), else the built-in one */
static struct sinst *chan_inst(struct syn *s, struct schan *c)
{
    if (c->gen == s->gen)
        return c->inst;
    u32 drum = c->drums ? F_INSTRUMENT_DRUMS : 0;
    u32 p = (u32)c->msb << 16 | (u32)c->lsb << 8 | c->prog | drum;
    struct sinst *i = inst_find(s, p);
    if (!i && (c->msb || c->lsb))
        i = inst_find(s, c->prog | drum);
    if (!i && c->drums && c->prog)
        i = inst_find(s, drum);         /* drum kit 0 */
    c->inst = i;
    c->gen = s->gen;
    return i;
}

/* --------------------------------------------------------- envelopes */

static u32 blocks(const struct syn *s, s32 tc)
{
    if (tc <= -32768)
        return 0;
    u64 b = ((u64)s->rate * pow2c(tc)) / ((u64)SYN_BLOCK << 16);
    return b > 0x7FFFFFFF ? 0x7FFFFFFF : (u32)b;
}

static s32 per_block(s32 range, u32 n) { return n ? (range / (s32)n ? range / (s32)n : 1) : range; }

static void eg_start(const struct syn *s, struct seg *e, int vol, s32 delay, s32 attack, s32 hold, s32 decay,
                     s32 sustain, s32 release)
{
    if (sustain < 0)
        sustain = 0;
    if (sustain > 1000)
        sustain = 1000;
    e->count = blocks(s, delay);
    e->st = e->count ? V_DELAY : V_ATTACK;
    e->val = 0;
    e->attack = per_block(65536, blocks(s, attack));
    u32 rel = blocks(s, release);
    if (vol) {
        e->decay = per_block(960 << 8, blocks(s, decay));
        e->sustain = (1000 - sustain) * 960 / 1000 << 8;
        e->release = per_block(960 << 8, rel < 4 ? 4 : rel);
    } else {
        e->decay = per_block(65536, blocks(s, decay));
        e->sustain = sustain * 65536 / 1000;
        e->release = per_block(65536, rel);
    }
    (void)hold;
}

/* the hold time is read from the voice's articulation when attack ends */
static void eg_step(const struct syn *s, struct seg *e, int vol, s32 hold)
{
    switch (e->st) {
    case V_DELAY:
        if (!--e->count)
            e->st = V_ATTACK;
        break;
    case V_ATTACK:
        e->val += e->attack;
        if (e->val >= 65536) {
            e->count = blocks(s, hold);
            e->st = e->count ? V_HOLD : V_DECAY;
            e->val = vol ? 0 : 65536;   /* EG1 goes over to attenuation */
        }
        break;
    case V_HOLD:
        if (!--e->count)
            e->st = V_DECAY;
        break;
    case V_DECAY:
        if (vol) {
            e->val += e->decay;
            if (e->val >= e->sustain) {
                e->val = e->sustain;
                e->st = V_SUSTAIN;
            }
        } else {
            e->val -= e->decay;
            if (e->val <= e->sustain) {
                e->val = e->sustain;
                e->st = V_SUSTAIN;
            }
        }
        break;
    case V_RELEASE:
        if (vol) {
            e->val += e->release;
            if (e->val >= 960 << 8) {
                e->val = 960 << 8;
                e->st = V_OFF;
            }
        } else {
            e->val -= e->release;
            if (e->val <= 0) {
                e->val = 0;
                e->st = V_OFF;
            }
        }
        break;
    }
}

static u32 eg1_amp(const struct seg *e)    /* Q15 */
{
    switch (e->st) {
    case V_DELAY: case V_OFF:
        return 0;
    case V_ATTACK:
        return (u32)e->val >> 1;
    default: {
        s32 cb = e->val >> 8;
        return cb >= 960 ? 0 : cb_amp[cb];
    }
    }
}

static void eg_release(struct seg *e, int vol)
{
    if (e->st == V_OFF || e->st == V_RELEASE)
        return;
    if (!vol) {
        e->st = V_RELEASE;
        return;
    }
    if (e->st == V_DELAY) {
        e->st = V_OFF;
        return;
    }
    if (e->st == V_ATTACK) {           /* amplitude to attenuation */
        u32 a = (u32)e->val >> 1, lo = 0, hi = 960;
        while (lo < hi) {
            u32 mid = (lo + hi) / 2;
            if (cb_amp[mid] > a)
                lo = mid + 1;
            else
                hi = mid;
        }
        e->val = (s32)lo << 8;
    }
    e->st = V_RELEASE;
}

/* ------------------------------------------------------------ voices */

static s32 lfo_value(struct svoice *v)
{
    if (v->lfo_delay)
        return 0;
    s32 t = (s32)(v->lfo_phase >> 15);
    return t < 65536 ? t - 32768 : 98303 - t;
}

/* gains and pitch for the next n samples */
static void control(struct syn *s, struct svoice *v, u32 n, s32 *tl, s32 *tr)
{
    const struct sart *a = &v->art;
    struct schan *c = &s->ch[v->chan];
    eg_step(s, &v->eg1, 1, a->eg1_hold);
    eg_step(s, &v->eg2, 0, a->eg2_hold);
    if (v->lfo_delay)
        v->lfo_delay--;
    else
        v->lfo_phase += v->lfo_step;
    if (v->eg1.st == V_OFF) {
        *tl = *tr = 0;
        return;
    }
    s32 lfo = lfo_value(v);
    /* pitch */
    s32 bend = ((s32)c->bend - 8192) * ((s32)c->bend_range * 100 + c->bend_cents) / 8192;
    s32 cents = v->pitch + c->tune + bend;
    if (a->eg2_pitch)
        cents += (s32)(((s64)a->eg2_pitch * v->eg2.val) >> 16);
    s32 lp = a->lfo_pitch + a->mw_pitch * c->mod / 127;
    if (lp)
        cents += lp * lfo / 32768;
    u64 inc = ((u64)v->base_inc * pow2c(cents)) >> 16;
    v->inc = inc > 0x7FFFFFFF ? 0x7FFFFFFF : (u32)inc;
    /* gain */
    s32 cb = v->atten + curve_cb[c->vol] + curve_cb[c->expr] + s->master;
    s32 lv = a->lfo_vol + a->mw_vol * c->mod / 127;
    if (lv)
        cb += lv * lfo / 32768;
    u32 amp = cb >= 960 ? 0 : cb <= 0 ? 32767 : cb_amp[cb];
    amp = amp * eg1_amp(&v->eg1) >> 15;
    if (s->chans < 2) {
        *tl = *tr = (s32)amp;
        return;
    }
    s32 p = v->pan + ((s32)c->pan - 64) * 500 / 63;
    if (p < -500) p = -500;
    if (p > 500) p = 500;
    u32 i = (u32)(p + 500) * 128 / 1000;
    *tl = (s32)(amp * pan_sin[128 - i] >> 15);
    *tr = (s32)(amp * pan_sin[i] >> 15);
    (void)n;
}

static void voice_off(struct syn *s, struct svoice *v)
{
    if (!v->on)
        return;
    v->on = 0;
    wave_put(v->wave);
    v->wave = NULL;
    s->voices_on--;
}

static void voice_release(struct svoice *v)
{
    v->released = 1;
    eg_release(&v->eg1, 1);
    eg_release(&v->eg2, 0);
    if (v->loop_release)
        v->loop_end = 0;                /* play on to the end of the sample */
}

/* renders n samples of v into acc; 0 when the sample ended */
static int render(struct syn *s, struct svoice *v, s32 *acc, u32 n, s32 dgl, s32 dgr)
{
    const s16 *d = v->data;
    u32 pos = v->pos, frac = v->frac, inc = v->inc;
    s32 gl = v->gl, gr = v->gr;
    int stereo = s->chans >= 2, lerp = s->lerp;
    while (n) {
        u32 lim = v->loop_end ? v->loop_end : v->len;
        u32 k = 0;
        if (pos + 1 < lim) {
            u64 left = ((u64)(lim - 1 - pos) << 16) - frac;
            u64 kk = (left + inc - 1) / (inc ? inc : 1);
            k = kk < n ? (u32)kk : n;
        }
        n -= k;
        if (lerp && stereo) {
            for (; k; k--) {
                s32 a = d[pos];
                s32 x = a + (((s32)d[pos + 1] - a) * (s32)(frac >> 1) >> 15);
                acc[0] += x * (gl >> 8) >> 15;
                acc[1] += x * (gr >> 8) >> 15;
                acc += 2;
                gl += dgl;
                gr += dgr;
                frac += inc;
                pos += frac >> 16;
                frac &= 0xFFFF;
            }
        } else if (stereo) {
            for (; k; k--) {
                s32 x = d[pos];
                acc[0] += x * (gl >> 8) >> 15;
                acc[1] += x * (gr >> 8) >> 15;
                acc += 2;
                gl += dgl;
                gr += dgr;
                frac += inc;
                pos += frac >> 16;
                frac &= 0xFFFF;
            }
        } else {
            for (; k; k--) {
                s32 a = d[pos];
                s32 x = lerp ? a + (((s32)d[pos + 1] - a) * (s32)(frac >> 1) >> 15) : a;
                acc[0] += x * (gl >> 8) >> 15;
                acc++;
                gl += dgl;
                frac += inc;
                pos += frac >> 16;
                frac &= 0xFFFF;
            }
        }
        if (!n)
            break;
        /* one sample at the end of the loop or of the sample */
        if (pos >= lim) {
            if (!v->loop_end) {
                v->pos = pos;
                return 0;
            }
            pos = v->loop_start + (pos - lim) % (lim - v->loop_start);
            continue;
        }
        s32 a = d[pos], b;
        if (pos + 1 < lim)
            b = d[pos + 1];
        else
            b = v->loop_end ? d[v->loop_start] : 0;
        s32 x = lerp ? a + ((b - a) * (s32)(frac >> 1) >> 15) : a;
        if (stereo) {
            acc[0] += x * (gl >> 8) >> 15;
            acc[1] += x * (gr >> 8) >> 15;
            acc += 2;
        } else
            *acc++ += x * (gl >> 8) >> 15;
        gl += dgl;
        gr += dgr;
        n--;
        frac += inc;
        pos += frac >> 16;
        frac &= 0xFFFF;
        if (pos >= lim) {
            if (!v->loop_end) {
                v->pos = pos;
                v->gl = gl;
                v->gr = gr;
                return 0;
            }
            pos = v->loop_start + (pos - lim) % (lim - v->loop_start);
        }
    }
    v->pos = pos;
    v->frac = frac;
    v->gl = gl;
    v->gr = gr;
    return 1;
}

static struct svoice *voice_alloc(struct syn *s, u32 chan)
{
    struct svoice *best = NULL;
    u32 bestscore = 0;
    for (u32 i = 0; i < s->nvoices; i++) {
        struct svoice *v = &s->v[i];
        if (!v->on)
            return v;
        /* a released voice that is quietest, else the oldest */
        u32 score = (v->released ? 0x80000000u : 0) + (s->age - v->age);
        if (!best || score > bestscore) {
            best = v;
            bestscore = score;
        }
    }
    s->lost++;
    voice_off(s, best);
    return best;
}

static void note_on(struct syn *s, u32 chan, int note, int vel)
{
    struct schan *c = &s->ch[chan];
    struct sinst *ins = chan_inst(s, c);
    u32 patch = (u32)c->msb << 16 | (u32)c->lsb << 8 | c->prog;
    struct sregion tmp;
    const struct sregion *list = NULL;
    u32 nreg = 0;
    if (ins) {
        list = ins->reg;
        nreg = ins->nreg;
    } else {
        if (!gm_region(s, patch, c->drums, note, &tmp))
            return;
        list = &tmp;
        nreg = 1;
    }
    /* the same note again on this channel: the old one is released */
    for (u32 i = 0; i < s->nvoices; i++) {
        struct svoice *v = &s->v[i];
        if (v->on && v->chan == chan && v->chan_note == note && !v->released)
            voice_release(v);
    }
    for (u32 r = 0; r < nreg; r++) {
        const struct sregion *rg = &list[r];
        if (note < rg->klo || note > rg->khi || vel < rg->vlo || vel > rg->vhi)
            continue;
        struct swave *w = rg->wave;
        if (!w && ins) {
            w = wave_find(s, rg->wave_id);
            ((struct sregion *)rg)->wave = w;
        }
        if (!w || w->dead || !w->len)
            continue;
        if (rg->keygroup)
            for (u32 i = 0; i < s->nvoices; i++) {
                struct svoice *v = &s->v[i];
                if (v->on && v->chan == chan && v->keygroup == rg->keygroup)
                    voice_release(v);
            }
        /* the region's articulation, else the instrument's; the
         * built-in regions always have their own */
        const struct sart *a = rg->has_art ? &rg->art : ins && ins->has_art ? &ins->art : &art_default;
        if (!ins)
            a = &tmp.art;
        struct svoice *v = voice_alloc(s, chan);
        memset(v, 0, sizeof *v);
        v->on = 1;
        s->voices_on++;
        v->chan = (u16)chan;
        v->chan_note = (u8)note;
        v->vel = (u8)vel;
        v->keygroup = (u8)rg->keygroup;
        v->age = s->age++;
        v->wave = w;
        w->users++;
        v->data = w->data;
        v->len = w->len;
        if (rg->loop_len && rg->loop_start < w->len) {
            v->loop_start = rg->loop_start;
            v->loop_end = rg->loop_start + rg->loop_len > w->len ? w->len : rg->loop_start + rg->loop_len;
            if (v->loop_end <= v->loop_start)
                v->loop_end = 0;
            v->loop_release = rg->loop_release;
        }
        v->art = *a;
        v->base_inc = (u32)(((u64)w->rate << 16) / s->rate);
        v->pitch = (note - rg->unity) * a->key2pitch + rg->fine;
        v->atten = curve_cb[vel] + rg->atten + a->gain + HEADROOM;
        v->pan = a->pan;
        s32 vel_atk = a->eg1_vel2atk * vel / 128, key_dec = a->eg1_key2dec * note / 128;
        eg_start(s, &v->eg1, 1, a->eg1_delay, a->eg1_attack <= -32768 ? a->eg1_attack : a->eg1_attack + vel_atk,
                 a->eg1_hold, a->eg1_decay <= -32768 ? a->eg1_decay : a->eg1_decay + key_dec, a->eg1_sustain,
                 a->eg1_release);
        vel_atk = a->eg2_vel2atk * vel / 128;
        key_dec = a->eg2_key2dec * note / 128;
        eg_start(s, &v->eg2, 0, a->eg2_delay, a->eg2_attack <= -32768 ? a->eg2_attack : a->eg2_attack + vel_atk,
                 a->eg2_hold, a->eg2_decay <= -32768 ? a->eg2_decay : a->eg2_decay + key_dec, a->eg2_sustain,
                 a->eg2_release);
        if (a->lfo_pitch || a->lfo_vol || a->mw_pitch || a->mw_vol) {
            v->lfo_delay = blocks(s, a->lfo_delay);
            v->lfo_phase = 0x40000000;
            u64 base = ((u64)440 << 32) * SYN_BLOCK / s->rate;
            v->lfo_step = (u32)((base * pow2c(a->lfo_freq - 6900)) >> 16);
        }
        v->fresh = 1;
    }
}

static void note_off(struct syn *s, u32 chan, int note)
{
    struct schan *c = &s->ch[chan];
    for (u32 i = 0; i < s->nvoices; i++) {
        struct svoice *v = &s->v[i];
        if (v->on && v->chan == chan && v->chan_note == note && !v->released) {
            if (c->sustain)
                v->sust_held = 1;
            else
                voice_release(v);
        }
    }
}

static void chan_notes_off(struct syn *s, u32 chan, int now)
{
    for (u32 i = 0; i < s->nvoices; i++) {
        struct svoice *v = &s->v[i];
        if (v->on && v->chan == chan) {
            if (now)
                voice_off(s, v);
            else if (!v->released)
                voice_release(v);
        }
    }
}

static void controller(struct syn *s, u32 chan, int cc, int val)
{
    struct schan *c = &s->ch[chan];
    switch (cc) {
    case 0: c->msb = (u8)val; c->gen = 0; break;
    case 32: c->lsb = (u8)val; c->gen = 0; break;
    case 1: c->mod = (u8)val; break;
    case 7: c->vol = (u8)val; break;
    case 10: c->pan = (u8)val; break;
    case 11: c->expr = (u8)val; break;
    case 64:
        c->sustain = val >= 64;
        if (!c->sustain)
            for (u32 i = 0; i < s->nvoices; i++) {
                struct svoice *v = &s->v[i];
                if (v->on && v->chan == chan && v->sust_held) {
                    v->sust_held = 0;
                    voice_release(v);
                }
            }
        break;
    case 101: c->rpn = (u16)((c->rpn & 0x7F) | val << 7); break;
    case 100: c->rpn = (u16)((c->rpn & 0x3F80) | val); break;
    case 98: case 99: c->rpn = 0x3FFF; break;        /* an NRPN: data entry is not ours */
    case 6:
        if (c->rpn == 0)
            c->bend_range = (u8)(val > 24 ? 24 : val);
        else if (c->rpn == 2)
            c->tune = (c->tune % 100) + (val - 64) * 100;
        break;
    case 38:
        if (c->rpn == 0)
            c->bend_cents = (u8)val;
        break;
    case 120: chan_notes_off(s, chan, 1); break;
    case 121:
        c->mod = 0; c->expr = 127; c->bend = 8192; c->sustain = 0; c->rpn = 0x3FFF;
        break;
    case 123: case 124: case 125: case 126: case 127:
        chan_notes_off(s, chan, 0);
        break;
    }
}

void syn_midi(struct syn *s, u32 group, const u8 *m, u32 n)
{
    if (!n)
        return;
    if (m[0] == 0xF0) {
        /* GM System On, GS reset: a reset; master volume */
        if (n >= 6 && m[1] == 0x7E && m[3] == 0x09 && m[4] == 0x01)
            syn_reset(s);
        else if (n >= 8 && m[1] == 0x7F && m[3] == 0x04 && m[4] == 0x01) {
            u32 v = (u32)m[6] << 7 | m[5];      /* 0 .. 16383 */
            s->master = v ? (s32)curve_cb[v >> 7 ? v >> 7 : 1] : 960;
        } else if (n >= 11 && m[1] == 0x41 && m[4] == 0x12 && m[5] == 0x40 && m[6] == 0x00 && m[7] == 0x7F)
            syn_reset(s);
        return;
    }
    if (m[0] < 0x80 || m[0] >= 0xF0)
        return;
    if (!group || group > s->ngroups)
        group = 1;                      /* group 0 is "all": the first here */
    u32 chan = (group - 1) * 16 + (m[0] & 15);
    int a = n > 1 ? m[1] & 0x7F : 0, b = n > 2 ? m[2] & 0x7F : 0;
    switch (m[0] & 0xF0) {
    case 0x80: note_off(s, chan, a); break;
    case 0x90:
        if (b)
            note_on(s, chan, a, b);
        else
            note_off(s, chan, a);
        break;
    case 0xB0: controller(s, chan, a, b); break;
    case 0xC0: s->ch[chan].prog = (u8)a; s->ch[chan].gen = 0; break;
    case 0xE0: s->ch[chan].bend = (u16)(b << 7 | a); break;
    }
}

/* -------------------------------------------------------------- mix */

void syn_render(struct syn *s, s16 *out, u32 frames)
{
    u32 ch = s->chans >= 2 ? 2 : 1;
    while (frames) {
        u32 n = SYN_BLOCK - s->phase;
        if (n > frames)
            n = frames;
        s32 *acc = s->acc;
        memset(acc, 0, n * ch * sizeof(s32));
        for (u32 i = 0; i < s->nvoices; i++) {
            struct svoice *v = &s->v[i];
            if (!v->on)
                continue;
            s32 tl, tr;
            u32 left = SYN_BLOCK - s->phase;
            if (!s->phase || v->fresh) {
                control(s, v, left, &tl, &tr);
                if (v->fresh) {
                    v->gl = v->gr = 0;
                    v->fresh = 0;
                }
                if (v->eg1.st == V_OFF && !(v->gl | v->gr)) {
                    voice_off(s, v);
                    continue;
                }
                /* ramps per sample, Q15 << 8, to the targets at the block's end */
                v->dgl = ((tl << 8) - v->gl) / (s32)left;
                v->dgr = ((tr << 8) - v->gr) / (s32)left;
            }
            if (!render(s, v, acc, n, v->dgl, v->dgr))
                voice_off(s, v);
        }
        if (ch == 2) {
            for (u32 i = 0; i < n * 2; i++) {
                s32 x = acc[i];
                out[i] = (s16)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
            }
        } else {
            for (u32 i = 0; i < n; i++) {
                s32 x = acc[i];
                out[i] = (s16)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
            }
        }
        out += n * ch;
        frames -= n;
        s->phase = (s->phase + n) % SYN_BLOCK;
    }
}
