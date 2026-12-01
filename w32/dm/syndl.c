/* Downloads into the synthesizer (synth.h): the buffers of the DirectMusic
 * download format (dmdls.h: DMUS_DOWNLOADINFO, an offset table, then
 * DMUS_WAVE/DMUS_WAVEDATA or DMUS_INSTRUMENT with its regions and
 * articulations, in the DLS Level 1 form with DMUS_ARTICPARAMS or the
 * Level 2 form with DLS connection lists). The synthesizer keeps copies,
 * so the caller may free the buffers at once.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "synth.h"
#include <dls2.h>

struct dl {
    const u8 *base;
    u32 size, n;
    const ULONG *off;
};

static const void *item(const struct dl *d, ULONG idx, u32 need)
{
    if (idx >= d->n)
        return NULL;
    u32 o = d->off[idx];
    if (o > d->size || d->size - o < need)
        return NULL;
    return d->base + o;
}

static s32 un(LONG v) { return v >> 16; }   /* DLS units without the fraction */
static s32 tc(LONG v) { return v == (LONG)0x80000000 ? TC_ZERO : v >> 16; }

static void art_defaults(struct sart *a)
{
    memset(a, 0, sizeof *a);
    a->lfo_freq = -851;
    a->lfo_delay = TC_ZERO;
    a->eg1_delay = a->eg1_attack = a->eg1_hold = a->eg1_decay = a->eg1_release = TC_ZERO;
    a->eg2_delay = a->eg2_attack = a->eg2_hold = a->eg2_decay = a->eg2_release = TC_ZERO;
    a->eg1_sustain = a->eg2_sustain = 1000;
    a->key2pitch = 100;
}

static void art_params(struct sart *a, const DMUS_ARTICPARAMS *p)
{
    art_defaults(a);
    a->lfo_freq = un(p->LFO.pcFrequency);
    a->lfo_delay = tc(p->LFO.tcDelay);
    a->lfo_vol = un(p->LFO.gcVolumeScale);
    a->lfo_pitch = un(p->LFO.pcPitchScale);
    a->mw_vol = un(p->LFO.gcMWToVolume);
    a->mw_pitch = un(p->LFO.pcMWToPitch);
    a->eg1_attack = tc(p->VolEG.tcAttack);
    a->eg1_decay = tc(p->VolEG.tcDecay);
    a->eg1_sustain = un(p->VolEG.ptSustain);
    a->eg1_release = tc(p->VolEG.tcRelease);
    a->eg1_vel2atk = un(p->VolEG.tcVel2Attack);
    a->eg1_key2dec = un(p->VolEG.tcKey2Decay);
    a->eg2_attack = tc(p->PitchEG.tcAttack);
    a->eg2_decay = tc(p->PitchEG.tcDecay);
    a->eg2_sustain = un(p->PitchEG.ptSustain);
    a->eg2_release = tc(p->PitchEG.tcRelease);
    a->eg2_vel2atk = un(p->PitchEG.tcVel2Attack);
    a->eg2_key2dec = un(p->PitchEG.tcKey2Decay);
    a->eg2_pitch = un(p->PitchEG.pcRange);
    a->pan = un(p->Misc.ptDefaultPan);
}

/* the DLS connections we model; the others (filter, reverb and chorus
 * sends, extra sources) are left out */
void art_connections(struct sart *a, const CONNECTION *c, u32 n)
{
    for (u32 i = 0; i < n; i++, c++) {
        LONG v = c->lScale;
        u16 src = c->usSource, ctl = c->usControl, dst = c->usDestination;
        if (src == CONN_SRC_NONE && ctl == CONN_SRC_NONE) {
            switch (dst) {
            case CONN_DST_LFO_FREQUENCY: a->lfo_freq = un(v); break;
            case CONN_DST_LFO_STARTDELAY: a->lfo_delay = tc(v); break;
            case CONN_DST_VIB_FREQUENCY: if (!a->lfo_pitch) a->lfo_freq = un(v); break;
            case CONN_DST_VIB_STARTDELAY: if (!a->lfo_pitch) a->lfo_delay = tc(v); break;
            case CONN_DST_EG1_DELAYTIME: a->eg1_delay = tc(v); break;
            case CONN_DST_EG1_ATTACKTIME: a->eg1_attack = tc(v); break;
            case CONN_DST_EG1_HOLDTIME: a->eg1_hold = tc(v); break;
            case CONN_DST_EG1_DECAYTIME: a->eg1_decay = tc(v); break;
            case CONN_DST_EG1_SUSTAINLEVEL: a->eg1_sustain = un(v); break;
            case CONN_DST_EG1_RELEASETIME: a->eg1_release = tc(v); break;
            case CONN_DST_EG2_DELAYTIME: a->eg2_delay = tc(v); break;
            case CONN_DST_EG2_ATTACKTIME: a->eg2_attack = tc(v); break;
            case CONN_DST_EG2_HOLDTIME: a->eg2_hold = tc(v); break;
            case CONN_DST_EG2_DECAYTIME: a->eg2_decay = tc(v); break;
            case CONN_DST_EG2_SUSTAINLEVEL: a->eg2_sustain = un(v); break;
            case CONN_DST_EG2_RELEASETIME: a->eg2_release = tc(v); break;
            case CONN_DST_PAN: a->pan = un(v); break;
            case CONN_DST_GAIN: a->gain = -un(v); break;    /* a gain: negative attenuation */
            }
        } else if (src == CONN_SRC_LFO || src == CONN_SRC_VIBRATO) {
            int mw = ctl == CONN_SRC_CC1;
            if (dst == CONN_DST_PITCH) {
                if (mw) a->mw_pitch = un(v); else a->lfo_pitch = un(v);
            } else if (dst == CONN_DST_GAIN) {
                if (mw) a->mw_vol = -un(v); else a->lfo_vol = -un(v);
            }
        } else if (src == CONN_SRC_KEYONVELOCITY && dst == CONN_DST_EG1_ATTACKTIME) {
            a->eg1_vel2atk = un(v);
        } else if (src == CONN_SRC_KEYNUMBER && dst == CONN_DST_EG1_DECAYTIME) {
            a->eg1_key2dec = un(v);
        } else if (src == CONN_SRC_KEYONVELOCITY && dst == CONN_DST_EG2_ATTACKTIME) {
            a->eg2_vel2atk = un(v);
        } else if (src == CONN_SRC_KEYNUMBER && dst == CONN_DST_EG2_DECAYTIME) {
            a->eg2_key2dec = un(v);
        } else if (src == CONN_SRC_EG2 && dst == CONN_DST_PITCH) {
            a->eg2_pitch = un(v);
        } else if (src == CONN_SRC_KEYNUMBER && dst == CONN_DST_PITCH) {
            a->key2pitch = un(v) / 128;     /* the scale is over all 128 keys */
        }
    }
}

/* an articulation index of the download: 1 when found */
static int art_load(const struct dl *d, ULONG idx, int v2, struct sart *a)
{
    if (!idx)
        return 0;
    if (!v2) {
        const DMUS_ARTICULATION *ar = item(d, idx, sizeof *ar);
        const DMUS_ARTICPARAMS *p = ar ? item(d, ar->ulArt1Idx, sizeof *p) : NULL;
        if (!p)
            return 0;
        art_params(a, p);
        return 1;
    }
    art_defaults(a);
    int any = 0;
    for (u32 guard = 0; idx && guard < 16; guard++) {
        const DMUS_ARTICULATION2 *ar = item(d, idx, sizeof *ar);
        if (!ar)
            break;
        const CONNECTIONLIST *cl = item(d, ar->ulArtIdx, sizeof *cl);
        if (cl && cl->cConnections < 4096 &&
            item(d, ar->ulArtIdx, sizeof *cl + cl->cConnections * sizeof(CONNECTION))) {
            art_connections(a, (const CONNECTION *)((const u8 *)cl + sizeof *cl), cl->cConnections);
            any = 1;
        }
        idx = ar->ulNextArtIdx;
    }
    return any;
}

static void wave_add(struct syn *s, struct swave *w)
{
    w->next = s->waves[w->id & 63];
    s->waves[w->id & 63] = w;
}

static HRESULT load_wave(struct syn *s, const DMUS_DOWNLOADINFO *info, const struct dl *d, HANDLE *h)
{
    const DMUS_WAVE *wv = item(d, 0, sizeof *wv);
    if (!wv)
        return DMUS_E_BADWAVE;
    const DMUS_WAVEDATA *wd = item(d, wv->ulWaveDataIdx, sizeof(ULONG));
    const WAVEFORMATEX *f = &wv->WaveformatEx;
    if (!wd || f->wFormatTag != WAVE_FORMAT_PCM || (f->wBitsPerSample != 8 && f->wBitsPerSample != 16) ||
        !f->nChannels || !f->nSamplesPerSec)
        return DMUS_E_BADWAVE;
    u32 bytes = wd->cbSize;
    u32 have = d->size - (u32)((const u8 *)wd->byData - d->base);
    if (bytes > have)
        bytes = have;
    u32 frame = f->nChannels * f->wBitsPerSample / 8;
    u32 n = bytes / frame;
    struct swave *w = dm_alloc(sizeof *w);
    if (!w)
        return E_OUTOFMEMORY;
    w->data = dm_alloc((n + 1) * sizeof(s16));
    if (!w->data) {
        dm_free(w);
        return E_OUTOFMEMORY;
    }
    const u8 *p = wd->byData;
    for (u32 i = 0; i < n; i++, p += frame)  /* the first channel of a stereo wave */
        w->data[i] = f->wBitsPerSample == 8 ? (s16)(((s32)p[0] - 128) << 8) : (s16)rd16(p);
    w->len = n;
    w->rate = f->nSamplesPerSec;
    w->id = info->dwDLId;
    wave_add(s, w);
    s->gen++;
    *h = (HANDLE)w;
    return S_OK;
}

static HRESULT load_inst(struct syn *s, const DMUS_DOWNLOADINFO *info, const struct dl *d, int v2, HANDLE *h)
{
    const DMUS_INSTRUMENT *in = item(d, 0, sizeof *in);
    if (!in)
        return DMUS_E_BADINSTRUMENT;
    u32 n = 0;
    for (ULONG r = in->ulFirstRegionIdx; r && n < 1024; n++) {
        const DMUS_REGION *rg = item(d, r, sizeof *rg - sizeof rg->WLOOP);
        if (!rg)
            break;
        r = rg->ulNextRegionIdx;
    }
    struct sinst *ins = dm_alloc(sizeof *ins);
    if (!ins)
        return E_OUTOFMEMORY;
    ins->reg = dm_alloc((n ? n : 1) * sizeof(struct sregion));
    if (!ins->reg) {
        dm_free(ins);
        return E_OUTOFMEMORY;
    }
    ins->patch = in->ulPatch;
    ins->has_art = (u8)art_load(d, in->ulGlobalArtIdx, v2, &ins->art);
    ULONG r = in->ulFirstRegionIdx;
    for (u32 i = 0; i < n; i++) {
        const DMUS_REGION *rg = item(d, r, sizeof *rg - sizeof rg->WLOOP);
        struct sregion *o = &ins->reg[ins->nreg];
        o->klo = rg->RangeKey.usLow;
        o->khi = rg->RangeKey.usHigh;
        o->vlo = rg->RangeVelocity.usLow;
        o->vhi = rg->RangeVelocity.usHigh;
        if (!o->vhi)
            o->vhi = 127;               /* DLS1 files leave the velocity range 0 */
        o->keygroup = rg->usKeyGroup;
        o->options = rg->fusOptions;
        o->wave_id = rg->WaveLink.ulTableIndex;
        o->unity = rg->WSMP.usUnityNote;
        o->fine = rg->WSMP.sFineTune;
        o->atten = (s32)(rg->WSMP.lAttenuation / 65536);
        if (rg->WSMP.cSampleLoops && item(d, r, sizeof *rg)) {
            o->loop_start = rg->WLOOP[0].ulStart;
            o->loop_len = rg->WLOOP[0].ulLength;
            o->loop_release = rg->WLOOP[0].ulType == WLOOP_TYPE_RELEASE;
        }
        o->has_art = (u8)art_load(d, rg->ulRegionArtIdx, v2, &o->art);
        ins->nreg++;
        r = rg->ulNextRegionIdx;
    }
    /* a new download of the same patch replaces the old one */
    ins->next = s->insts;
    s->insts = ins;
    s->gen++;
    *h = (HANDLE)ins;
    (void)info;
    return S_OK;
}

HRESULT syn_download(struct syn *s, void *data, HANDLE *h)
{
    const DMUS_DOWNLOADINFO *info = data;
    if (!info || !h)
        return E_POINTER;
    struct dl d;
    d.base = data;
    d.size = info->cbSize;
    d.n = info->dwNumOffsetTableEntries;
    d.off = (const ULONG *)(info + 1);
    if (d.size < sizeof *info + d.n * sizeof(ULONG) || !d.n)
        return DMUS_E_BADOFFSETTABLE;
    switch (info->dwDLType) {
    case DMUS_DOWNLOADINFO_WAVE:
        return load_wave(s, info, &d, h);
    case DMUS_DOWNLOADINFO_INSTRUMENT:
        return load_inst(s, info, &d, 0, h);
    case DMUS_DOWNLOADINFO_INSTRUMENT2:
        return load_inst(s, info, &d, 1, h);
    }
    return DMUS_E_UNKNOWNDOWNLOAD;
}

HRESULT syn_unload(struct syn *s, HANDLE h)
{
    for (struct sinst **p = &s->insts; *p; p = &(*p)->next)
        if (*p == (struct sinst *)h) {
            struct sinst *i = *p;
            *p = i->next;
            s->gen++;
            for (u32 v = 0; v < SYN_MAX_VOICES; v++)   /* regions are copied into voices: nothing points at i */
                (void)v;
            dm_free(i->reg);
            dm_free(i);
            return S_OK;
        }
    for (u32 b = 0; b < 64; b++)
        for (struct swave **p = &s->waves[b]; *p; p = &(*p)->next)
            if (*p == (struct swave *)h) {
                struct swave *w = *p;
                *p = w->next;
                s->gen++;
                if (w->users) {
                    w->dead = 1;        /* freed by the last voice */
                } else {
                    dm_free(w->data);
                    dm_free(w);
                }
                /* regions that looked it up must look again */
                for (struct sinst *i = s->insts; i; i = i->next)
                    for (u32 k = 0; k < i->nreg; k++)
                        if (i->reg[k].wave == w)
                            i->reg[k].wave = NULL;
                return S_OK;
            }
    return E_INVALIDARG;
}
