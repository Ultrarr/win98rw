/* DMIME.DLL: the sequence, tempo, time signature, system exclusive, band,
 * chord, style and wave tracks (IDirectMusicTrack8 + IPersistStream), loaded from their
 * segment file chunks ('seqt', 'tetr', 'tims', 'syex', 'DMBT', 'cord',
 * 'sttr', 'wavt') or made from a standard MIDI file (smf.c). Play sends the performance messages of a
 * stretch of the segment, stamped through the performance's graph.
 *
 * A sequence track made from a MIDI file also carries its program
 * changes with their banks, and does what the band track of such a
 * segment does: GUID_Download and GUID_Unload send the instruments those
 * programs need, from the collection given with GUID_ConnectToDLSCollection
 * or else the default GM collection, to the ports that play them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmime.h"
#include "variation.h"

struct wave_item {
    MUSIC_TIME mt, duration;
    DWORD pch;
    LONG volume;
    REFERENCE_TIME offset;
    DWORD part_mask, item_mask, flags, mode, group;
    IUnknown *wave;
};

struct style_ref {
    MUSIC_TIME mt;
    IDirectMusicStyle *style;
};

struct chord {
    MUSIC_TIME mt;
    DMUS_CHORD_KEY key;
};

static const u32 item_size[TK_KINDS] = {
    sizeof(struct sevt), sizeof(DMUS_IO_TEMPO_ITEM), sizeof(DMUS_IO_TIMESIGNATURE_ITEM), sizeof(struct sysx),
    sizeof(struct sevt), sizeof(struct chord), sizeof(struct style_ref), sizeof(struct wave_item),
};
#define CURVE_SIZE ((u32)sizeof(DMUS_IO_CURVE_ITEM))

struct dl {                             /* an instrument downloaded for a program */
    struct dl *next;
    struct perf *p;
    IDirectMusicPort *port;
    IDirectMusicDownloadedInstrument *di;
    u32 patch;
};

struct track {
    IDirectMusicTrack8 iface;
    LONG ref;
    struct dmobj o;                     /* IPersistStream only */
    u32 kind;
    struct list a;                      /* the items of its kind */
    struct list cv;                     /* a sequence's curves, DMUS_IO_CURVE_ITEM */
    u8 off;                             /* GUID_DisableTempo / _DisableTimeSig */
    u8 patches;                         /* the sequence has program changes with banks */
    u8 autodl;                          /* GUID_Enable_Auto_Download */
    IDirectMusicCollection *coll;       /* GUID_ConnectToDLSCollection */
    struct dl *dls;
};

struct tstate {
    u32 pass, seed;                     /* variation choices for this playback */
};

static struct track *tk(IDirectMusicTrack8 *t) { return (struct track *)t; }

static void unload(struct track *t, struct perf *p);

static const struct com_if t_ifs[] = {
    { &IID_IDirectMusicTrack, 0 }, { &IID_IDirectMusicTrack8, 0 },
    { &IID_IPersistStream, offsetof(struct track, o.ps) }, { &IID_IPersist, offsetof(struct track, o.ps) },
    { NULL, 0 },
};
void list_free(u32 kind, struct list *l)
{
    if (kind == TK_SYSEX)
        free_sysex(l->p, l->n);
    if (kind == TK_STYLE)
        for (u32 i = 0; i < l->n; i++)
            com_drop(((struct style_ref *)l->p)[i].style);
    if (kind == TK_WAVE)
        for (u32 i = 0; i < l->n; i++)
            com_drop(((struct wave_item *)l->p)[i].wave);
    mem_free(l->p);
    l->p = NULL;
    l->n = 0;
}
static void t_clear(struct track *k)
{
    list_free(k->kind, &k->a);
    list_free(TK_SEQ, &k->cv);
    k->patches = 0;
}
static void t_end(struct track *k)
{
    unload(k, NULL);
    com_drop(k->coll);
    t_clear(k);
}
COM_OBJECT(t, IDirectMusicTrack8, struct track)

static HRESULT WINAPI t_init(IDirectMusicTrack8 *t, IDirectMusicSegment *s) { return S_OK; }
static HRESULT download(struct track *t, IUnknown *to);
static HRESULT WINAPI t_initplay(IDirectMusicTrack8 *t, IDirectMusicSegmentState *ss, IDirectMusicPerformance *p,
                                 void **data, DWORD vid, DWORD flags)
{
    struct tstate *s = mem_alloc(sizeof *s);
    if (!s)
        return E_OUTOFMEMORY;
    s->pass = 0;
    s->seed = GetTickCount() ^ (u32)(uintptr_t)s;
    if (tk(t)->autodl && tk(t)->patches)
        download(tk(t), (IUnknown *)p);
    *data = s;
    return S_OK;
}
static HRESULT WINAPI t_endplay(IDirectMusicTrack8 *t, void *data)
{
    mem_free(data);
    return S_OK;
}

/* ------------------------------------------------------------ playing */

void track_send(IDirectMusicPerformance *p, IDirectMusicGraph *g, DMUS_PMSG *m, MUSIC_TIME mt,
                u32 pch, DWORD vid, DWORD type)
{
    m->mtTime = mt;
    m->dwFlags = DMUS_PMSGF_MUSICTIME;
    m->dwPChannel = pch;
    m->dwVirtualTrackID = vid;
    m->dwType = type;
    m->dwGroupID = 0xFFFFFFFF;
    if (g)
        IDirectMusicGraph_StampPMsg(g, m);
    if (FAILED(IDirectMusicPerformance_SendPMsg(p, m)))
        IDirectMusicPerformance_FreePMsg(p, m);
}
static void *alloc(IDirectMusicPerformance *p, u32 n)
{
    DMUS_PMSG *m = NULL;
    return SUCCEEDED(IDirectMusicPerformance_AllocPMsg(p, n, &m)) ? m : NULL;
}

static MUSIC_TIME *item_time(const struct list *l, u32 sz, u32 i) { return (MUSIC_TIME *)((u8 *)l->p + i * sz); }

/* the first index with a time at or after mt */
static u32 first_at(const struct list *l, u32 sz, MUSIC_TIME mt)
{
    u32 lo = 0, hi = l->n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (*item_time(l, sz, mid) < mt)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void play_seq(struct track *t, IDirectMusicPerformance *p, IDirectMusicGraph *g, MUSIC_TIME a, MUSIC_TIME b,
                     MUSIC_TIME o, DWORD vid)
{
    const struct sevt *ev = t->a.p;
    for (u32 i = first_at(&t->a, sizeof *ev, a); i < t->a.n && ev[i].mt < b; i++) {
        const struct sevt *e = &ev[i];
        MUSIC_TIME at = e->mt + e->off + o;
        u8 kind = e->st & 0xF0;
        if (e->patch) {
            DMUS_PATCH_PMSG *m = alloc(p, sizeof *m);
            if (!m)
                return;
            m->byInstrument = e->b1;
            m->byMSB = e->msb;
            m->byLSB = e->lsb;
            track_send(p, g, (DMUS_PMSG *)m, at, e->pch, vid, DMUS_PMSGT_PATCH);
        } else if (kind == 0x90) {
            DMUS_NOTE_PMSG *m = alloc(p, sizeof *m);
            if (!m)
                return;
            m->mtDuration = e->dur > 0 ? e->dur : 1;
            m->wMusicValue = e->b1;
            m->bMidiValue = e->b1;
            m->bVelocity = e->b2;
            m->bFlags = DMUS_NOTEF_NOTEON;
            m->bPlayModeFlags = DMUS_PLAYMODE_FIXED;
            m->nOffset = e->off;
            track_send(p, g, (DMUS_PMSG *)m, at, e->pch, vid, DMUS_PMSGT_NOTE);
        } else {
            DMUS_MIDI_PMSG *m = alloc(p, sizeof *m);
            if (!m)
                return;
            m->bStatus = kind;
            m->bByte1 = e->b1;
            m->bByte2 = e->b2;
            track_send(p, g, (DMUS_PMSG *)m, at, e->pch, vid, DMUS_PMSGT_MIDI);
        }
    }
    const DMUS_IO_CURVE_ITEM *cv = t->cv.p;
    for (u32 i = first_at(&t->cv, CURVE_SIZE, a); i < t->cv.n && cv[i].mtStart < b; i++) {
        const DMUS_IO_CURVE_ITEM *c = &cv[i];
        DMUS_CURVE_PMSG *m = alloc(p, sizeof *m);
        if (!m)
            return;
        m->mtDuration = c->mtDuration;
        m->mtResetDuration = c->mtResetDuration;
        m->nStartValue = c->nStartValue;
        m->nEndValue = c->nEndValue;
        m->nResetValue = c->nResetValue;
        m->nOffset = c->nOffset;
        m->bType = c->bType;
        m->bCurveShape = c->bCurveShape;
        m->bCCData = c->bCCData;
        m->bFlags = c->bFlags;
        m->wParamType = c->wParamType;
        m->wMergeIndex = c->wMergeIndex;
        track_send(p, g, (DMUS_PMSG *)m, c->mtStart + c->nOffset + o, c->dwPChannel, vid, DMUS_PMSGT_CURVE);
    }
}

/* The i-th event at time at. */
static void play_item(const struct track *t, u32 i, IDirectMusicPerformance *p, IDirectMusicGraph *g, MUSIC_TIME at,
                      DWORD vid, const struct tstate *state)
{
    if (t->kind == TK_TEMPO) {
        DMUS_TEMPO_PMSG *m = alloc(p, sizeof *m);
        if (!m)
            return;
        m->dblTempo = ((DMUS_IO_TEMPO_ITEM *)t->a.p)[i].dblTempo;
        track_send(p, g, (DMUS_PMSG *)m, at, DMUS_PCHANNEL_BROADCAST_PERFORMANCE, vid, DMUS_PMSGT_TEMPO);
    } else if (t->kind == TK_WAVE) {
        const struct wave_item *e = (struct wave_item *)t->a.p + i;
        u32 seed = (state ? state->seed : 0) ^ e->group;
        if (!(e->item_mask & variation_bit(e->part_mask, state ? state->pass : 0, e->mode, seed)))
            return;
        DMUS_WAVE_PMSG *m = alloc(p, sizeof *m);
        if (!m)
            return;
        m->punkUser = com_ref(e->wave);
        m->bFlags = e->flags & (DMUS_WAVEF_STREAMING | DMUS_WAVEF_IGNORELOOPS | DMUS_WAVEF_NOINVALIDATE);
        m->rtStartOffset = e->offset;
        m->rtDuration = e->duration;
        m->lVolume = e->volume;
        track_send(p, g, (DMUS_PMSG *)m, at, e->pch, vid, DMUS_PMSGT_WAVE);
    } else if (t->kind == TK_SIG) {
        const DMUS_IO_TIMESIGNATURE_ITEM *e = (DMUS_IO_TIMESIGNATURE_ITEM *)t->a.p + i;
        DMUS_TIMESIG_PMSG *m = alloc(p, sizeof *m);
        if (!m)
            return;
        m->bBeatsPerMeasure = e->bBeatsPerMeasure;
        m->bBeat = e->bBeat;
        m->wGridsPerBeat = e->wGridsPerBeat;
        track_send(p, g, (DMUS_PMSG *)m, at, DMUS_PCHANNEL_BROADCAST_PERFORMANCE, vid, DMUS_PMSGT_TIMESIG);
    } else {
        const struct sysx *e = (struct sysx *)t->a.p + i;
        DMUS_SYSEX_PMSG *m = alloc(p, offsetof(DMUS_SYSEX_PMSG, abData) + e->len);
        if (!m)
            return;
        m->dwLen = e->len;
        memcpy(m->abData, e->data, e->len);
        track_send(p, g, (DMUS_PMSG *)m, at, e->pch, vid, DMUS_PMSGT_SYSEX);
    }
}

static HRESULT WINAPI t_play(IDirectMusicTrack8 *t, void *data, MUSIC_TIME a, MUSIC_TIME b, MUSIC_TIME o, DWORD flags,
                             IDirectMusicPerformance *p, IDirectMusicSegmentState *ss, DWORD vid)
{
    struct track *k = tk(t);
    struct tstate *state = (k->kind == TK_WAVE || k->kind == TK_STYLE) ? data : NULL;
    if (!p)
        return E_POINTER;
    if (state) {
        if (flags & DMUS_TRACKF_START)
            state->pass = 0;
        else if (flags & DMUS_TRACKF_LOOP)
            state->pass++;
    }
    if ((flags & DMUS_TRACKF_PLAY_OFF) || k->kind == TK_CHORD)
        return S_OK;
    IDirectMusicGraph *g = NULL;
    IDirectMusicPerformance_QueryInterface(p, &IID_IDirectMusicGraph, (void **)&g);
    if (k->kind == TK_SEQ || k->kind == TK_BAND)
        play_seq(k, p, g, a, b, o, vid);
    else if (k->kind == TK_STYLE) {
        const struct style_ref *refs = k->a.p;
        struct style_play play = { p, g, ss, o, vid, state ? state->pass : 0, state ? state->seed : 0 };
        u32 i = first_at(&k->a, sizeof *refs, a);
        if (i)
            i--;
        for (; i < k->a.n && refs[i].mt < b; i++) {
            MUSIC_TIME end = i + 1 < k->a.n && refs[i + 1].mt < b ? refs[i + 1].mt : b;
            MUSIC_TIME start = a > refs[i].mt ? a : refs[i].mt;
            if (start < end)
                style_play(refs[i].style, &play, refs[i].mt, start, end);
        }
    } else if (!k->off) {
        u32 sz = item_size[k->kind], i = first_at(&k->a, sz, a);
        /* starting part way: the tempo or time signature in force there */
        if ((flags & (DMUS_TRACKF_START | DMUS_TRACKF_SEEK | DMUS_TRACKF_LOOP | DMUS_TRACKF_FLUSH)) &&
            (k->kind == TK_TEMPO || k->kind == TK_SIG) && i > 0 && (i == k->a.n || *item_time(&k->a, sz, i) > a))
            play_item(k, i - 1, p, g, a + o, vid, NULL);
        for (; i < k->a.n && *item_time(&k->a, sz, i) < b; i++)
            play_item(k, i, p, g, *item_time(&k->a, sz, i) + o, vid, state);
    }
    if (g)
        IDirectMusicGraph_Release(g);
    return S_OK;
}

/* ------------------------------------------------------------ parameters */

static int dl_param(REFGUID g)
{
    return same_guid(g, &GUID_Download) || same_guid(g, &GUID_Unload) || same_guid(g, &GUID_DownloadToAudioPath) ||
           same_guid(g, &GUID_UnloadFromAudioPath) || same_guid(g, &GUID_ConnectToDLSCollection) ||
           same_guid(g, &GUID_StandardMIDIFile) || same_guid(g, &GUID_Enable_Auto_Download) ||
           same_guid(g, &GUID_Disable_Auto_Download);
}

static HRESULT WINAPI t_supported(IDirectMusicTrack8 *t, REFGUID g)
{
    struct track *k = tk(t);
    if (!g)
        return E_POINTER;
    switch (k->kind) {
    case TK_SEQ:
    case TK_BAND:
        return k->patches && dl_param(g) ? S_OK : DMUS_E_TYPE_UNSUPPORTED;
    case TK_STYLE:
        return same_guid(g, &GUID_IDirectMusicStyle) || same_guid(g, &GUID_TimeSignature)
                   ? S_OK : DMUS_E_TYPE_UNSUPPORTED;
    case TK_CHORD:
        return same_guid(g, &GUID_ChordParam) ? S_OK : DMUS_E_TYPE_UNSUPPORTED;
    case TK_TEMPO:
        return same_guid(g, &GUID_TempoParam) || same_guid(g, &GUID_DisableTempo) || same_guid(g, &GUID_EnableTempo)
                   ? S_OK : DMUS_E_TYPE_UNSUPPORTED;
    case TK_SIG:
        return same_guid(g, &GUID_TimeSignature) || same_guid(g, &GUID_DisableTimeSig) ||
                       same_guid(g, &GUID_EnableTimeSig)
                   ? S_OK : DMUS_E_TYPE_UNSUPPORTED;
    }
    return DMUS_E_TYPE_UNSUPPORTED;
}

static HRESULT WINAPI t_getparam(IDirectMusicTrack8 *t, REFGUID g, MUSIC_TIME mt, MUSIC_TIME *next, void *v)
{
    struct track *k = tk(t);
    if (!g || !v)
        return E_POINTER;
    if (!(k->kind == TK_TEMPO && same_guid(g, &GUID_TempoParam)) &&
        !(k->kind == TK_SIG && same_guid(g, &GUID_TimeSignature)) &&
        !(k->kind == TK_CHORD && same_guid(g, &GUID_ChordParam)) &&
        !(k->kind == TK_STYLE && t_supported(t, g) == S_OK))
        return DMUS_E_GET_UNSUPPORTED;
    /* the item in force at mt; times are from there */
    u32 sz = item_size[k->kind], i = mt == MT_MAX ? k->a.n : first_at(&k->a, sz, mt + 1);
    if (next)
        *next = i < k->a.n ? *item_time(&k->a, sz, i) - mt : 0;
    if (!i--)
        return DMUS_E_NOT_FOUND;
    if (k->kind == TK_STYLE) {
        const struct style_ref *e = (struct style_ref *)k->a.p + i;
        if (same_guid(g, &GUID_IDirectMusicStyle))
            *(IDirectMusicStyle **)v = com_ref(e->style);
        else {
            HRESULT hr = IDirectMusicStyle_GetTimeSignature(e->style, (DMUS_TIMESIGNATURE *)v);
            if (FAILED(hr))
                return hr;
            ((DMUS_TIMESIGNATURE *)v)->mtTime = e->mt - mt;
        }
    } else if (k->kind == TK_CHORD) {
        *(DMUS_CHORD_KEY *)v = ((const struct chord *)k->a.p)[i].key;
    } else if (k->kind == TK_TEMPO) {
        const DMUS_IO_TEMPO_ITEM *e = (DMUS_IO_TEMPO_ITEM *)k->a.p + i;
        DMUS_TEMPO_PARAM *r = v;
        r->mtTime = e->lTime - mt;
        r->dblTempo = e->dblTempo;
    } else {
        const DMUS_IO_TIMESIGNATURE_ITEM *e = (DMUS_IO_TIMESIGNATURE_ITEM *)k->a.p + i;
        DMUS_TIMESIGNATURE *r = v;
        r->mtTime = e->lTime - mt;
        r->bBeatsPerMeasure = e->bBeatsPerMeasure;
        r->bBeat = e->bBeat;
        r->wGridsPerBeat = e->wGridsPerBeat;
    }
    return S_OK;
}

/* Replace the effective chord at this time or insert one before
 * the next change, keeping the list ordered for first_at(). */
static HRESULT set_chord(struct list *l, MUSIC_TIME mt, const DMUS_CHORD_KEY *key)
{
    if (!key)
        return E_POINTER;
    if (key->bSubChordCount > DMUS_MAXSUBCHORD)
        return E_INVALIDARG;
    struct chord *p = l->p;
    u32 i = mt == MT_MAX ? l->n : first_at(l, sizeof *p, mt + 1);
    if (i && p[i - 1].mt == mt) {
        p[i - 1].key = *key;
        return S_OK;
    }
    if (l->n >= 0x7fffffffu / sizeof *p)
        return E_OUTOFMEMORY;
    p = mem_grow(p, (l->n + 1) * sizeof *p);
    if (!p)
        return E_OUTOFMEMORY;
    l->p = p;
    memmove(p + i + 1, p + i, (l->n - i) * sizeof *p);
    p[i].mt = mt;
    p[i].key = *key;
    l->n++;
    return S_OK;
}

static HRESULT WINAPI t_setparam(IDirectMusicTrack8 *t, REFGUID g, MUSIC_TIME mt, void *v)
{
    struct track *k = tk(t);
    if (!g)
        return E_POINTER;
    if (k->kind == TK_CHORD && same_guid(g, &GUID_ChordParam))
        return set_chord(&k->a, mt, v);
    if (k->kind == TK_STYLE || t_supported(t, g) != S_OK)
        return DMUS_E_SET_UNSUPPORTED;
    if (same_guid(g, &GUID_DisableTempo) || same_guid(g, &GUID_DisableTimeSig))
        k->off = 1;
    else if (same_guid(g, &GUID_EnableTempo) || same_guid(g, &GUID_EnableTimeSig))
        k->off = 0;
    else if (same_guid(g, &GUID_Download) || same_guid(g, &GUID_DownloadToAudioPath))
        return v ? download(k, v) : E_POINTER;
    else if (same_guid(g, &GUID_Unload) || same_guid(g, &GUID_UnloadFromAudioPath)) {
        struct perf *p = v ? perf_from(v) : NULL;
        if (!p)
            return E_INVALIDARG;
        unload(k, p);
    } else if (same_guid(g, &GUID_ConnectToDLSCollection)) {
        com_set(&k->coll, NULL);
        if (v)
            IUnknown_QueryInterface((IUnknown *)v, &IID_IDirectMusicCollection, (void **)&k->coll);
    } else if (same_guid(g, &GUID_Enable_Auto_Download))
        k->autodl = 1;
    else if (same_guid(g, &GUID_Disable_Auto_Download))
        k->autodl = 0;
    return S_OK;                        /* GUID_StandardMIDIFile: banks are kept as they are */
}

static HRESULT WINAPI t_addnote(IDirectMusicTrack8 *t, REFGUID g) { return E_NOTIMPL; }
static HRESULT WINAPI t_remnote(IDirectMusicTrack8 *t, REFGUID g) { return E_NOTIMPL; }

/* Times in the copy are relative to a. A chord already in effect
 * at a continues from zero unless a new chord starts exactly there. */
static int list_part(struct list *to, const struct list *from, u32 sz, MUSIC_TIME a, MUSIC_TIME b, int chord)
{
    u32 start = first_at(from, sz, a), end = first_at(from, sz, b);
    if (chord && start && a < b && (start == from->n || *item_time(from, sz, start) > a))
        start--;
    if (start >= end)
        return 1;
    if (!(to->p = mem_alloc((end - start) * sz)))
        return 0;
    to->n = end - start;
    memcpy(to->p, item_time(from, sz, start), to->n * sz);
    for (u32 i = 0; i < to->n; i++) {
        MUSIC_TIME *mt = item_time(to, sz, i);
        *mt = *mt < a ? 0 : *mt - a;
    }
    return 1;
}

static struct track *track_new(u32 kind);
static HRESULT WINAPI t_clone(IDirectMusicTrack8 *t, MUSIC_TIME a, MUSIC_TIME b, IDirectMusicTrack **out)
{
    struct track *k = tk(t), *n;
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (b <= a)
        b = MT_MAX;
    if (!(n = track_new(k->kind)))
        return E_OUTOFMEMORY;
    if (!list_part(&n->cv, &k->cv, CURVE_SIZE, a, b, 0) ||
        !list_part(&n->a, &k->a, item_size[k->kind], a, b, k->kind == TK_CHORD) ||
        (k->kind == TK_SYSEX && !clone_sysex(&n->a))) {
        t_release(&n->iface);
        return E_OUTOFMEMORY;
    }
    if (k->kind == TK_STYLE)
        for (u32 i = 0; i < n->a.n; i++)
            IDirectMusicStyle_AddRef(((struct style_ref *)n->a.p)[i].style);
    if (k->kind == TK_WAVE)
        for (u32 i = 0; i < n->a.n; i++)
            IUnknown_AddRef(((struct wave_item *)n->a.p)[i].wave);
    n->patches = k->patches;
    n->autodl = k->autodl;
    n->off = k->off;
    *out = (IDirectMusicTrack *)&n->iface;
    return S_OK;
}

/* DX8: reference time play is not used by our segments, which play in
 * music time; the times pass through */
static HRESULT WINAPI t_playex(IDirectMusicTrack8 *t, void *data, REFERENCE_TIME a, REFERENCE_TIME b,
                               REFERENCE_TIME o, DWORD flags, IDirectMusicPerformance *p, IDirectMusicSegmentState *ss,
                               DWORD vid)
{
    return t_play(t, data, (MUSIC_TIME)a, (MUSIC_TIME)b, (MUSIC_TIME)o, flags & ~DMUS_TRACKF_CLOCK, p, ss, vid);
}
static HRESULT WINAPI t_getparamex(IDirectMusicTrack8 *t, REFGUID g, REFERENCE_TIME rt, REFERENCE_TIME *next, void *v,
                                   void *data, DWORD flags)
{
    MUSIC_TIME n = 0;
    HRESULT hr = t_getparam(t, g, (MUSIC_TIME)rt, &n, v);
    if (next)
        *next = n;
    return hr;
}
static HRESULT WINAPI t_setparamex(IDirectMusicTrack8 *t, REFGUID g, REFERENCE_TIME rt, void *v, void *data,
                                   DWORD flags)
{
    return t_setparam(t, g, (MUSIC_TIME)rt, v);
}
static HRESULT WINAPI t_compose(IDirectMusicTrack8 *t, IUnknown *c, DWORD grp, IDirectMusicTrack **out) { return E_NOTIMPL; }
static HRESULT WINAPI t_join(IDirectMusicTrack8 *t, IDirectMusicTrack *n, MUSIC_TIME mt, IUnknown *c, DWORD grp,
                             IDirectMusicTrack **out)
{
    return E_NOTIMPL;
}

static const IDirectMusicTrack8Vtbl track_vt = {
    t_qi, t_addref, t_release, t_init, t_initplay, t_endplay, t_play, t_getparam, t_setparam, t_supported,
    t_addnote, t_remnote, t_clone, t_playex, t_getparamex, t_setparamex, t_compose, t_join,
};

/* ------------------------------------------------------------ downloads */

static IDirectMusicCollection *gm_collection(void)
{
    IDirectMusicLoader8 *l;
    IDirectMusicCollection *c = NULL;
    if (FAILED(dm_create(&CLSID_DirectMusicLoader, &IID_IDirectMusicLoader8, (void **)&l)))
        return NULL;
    DMUS_OBJECTDESC d;
    desc_init(&d, &CLSID_DirectMusicCollection);
    d.dwValidData |= DMUS_OBJ_OBJECT;
    d.guidObject = GUID_DefaultGMCollection;
    IDirectMusicLoader8_GetObject(l, &d, &IID_IDirectMusicCollection, (void **)&c);
    IDirectMusicLoader8_Release(l);
    return c;
}

static HRESULT download(struct track *t, IUnknown *to)
{
    struct perf *p = perf_from(to);
    if (!p)
        return E_INVALIDARG;
    IDirectMusicPerformance8 *pi = perf_iface(p);
    IDirectMusicCollection *c = com_ref(t->coll);
    if (!c && !(c = gm_collection()))
        return DMUS_E_NOT_FOUND;
    HRESULT res = S_OK;
    for (u32 i = 0; i < t->a.n; i++) {
        const struct sevt *e = (struct sevt *)t->a.p + i;
        if (!e->patch)
            continue;
        u32 patch = (u32)e->msb << 16 | (u32)e->lsb << 8 | e->b1;
        if ((e->pch & 15) == 9)
            patch |= 0x80000000u;
        IDirectMusicPort *port = NULL;
        DWORD grp, mch;
        IDirectMusicPerformance8_PChannelInfo(pi, e->pch, &port, &grp, &mch);
        if (!port)
            continue;
        struct dl *d;
        for (d = t->dls; d && !(d->port == port && d->patch == patch); d = d->next)
            ;
        IDirectMusicInstrument *ins = NULL;
        if (!d && FAILED(IDirectMusicCollection_GetInstrument(c, patch, &ins)) && (patch & 0xFFFF00))
            IDirectMusicCollection_GetInstrument(c, patch & 0x800000FFu, &ins);   /* the GM one */
        if (!d && ins && (d = mem_alloc(sizeof *d))) {
            IDirectMusicPort *pp = NULL;
            HRESULT hr = IDirectMusicPerformance8_DownloadInstrument(pi, ins, e->pch, &d->di, NULL, 0, &pp, &grp, &mch);
            if (pp)
                IDirectMusicPort_Release(pp);
            if (SUCCEEDED(hr)) {
                d->p = p;
                d->port = com_ref(port);
                d->patch = patch;
                d->next = t->dls;
                t->dls = d;
            } else {
                mem_free(d);
                res = S_FALSE;
            }
        }
        if (ins)
            IDirectMusicInstrument_Release(ins);
        IDirectMusicPort_Release(port);
    }
    IDirectMusicCollection_Release(c);
    return res;
}

/* p NULL: all */
static void unload(struct track *t, struct perf *p)
{
    for (struct dl **pp = &t->dls; *pp;) {
        struct dl *d = *pp;
        if (p && d->p != p) {
            pp = &d->next;
            continue;
        }
        *pp = d->next;
        IDirectMusicPort_UnloadInstrument(d->port, d->di);
        IDirectMusicDownloadedInstrument_Release(d->di);
        IDirectMusicPort_Release(d->port);
        mem_free(d);
    }
}

/* ------------------------------------------------------------ IPersistStream */

/* a list of fixed items after their size, copied into items of sz bytes */
static HRESULT items(struct list *l, const struct chunk *c, u32 sz)
{
    l->p = NULL;
    l->n = 0;
    if (c->size < 4)
        return S_OK;
    u32 isz = rd32(c->data);
    if (!isz || isz > 1024)
        return S_OK;
    u32 n = (c->size - 4) / isz;
    if (!n)
        return S_OK;
    if (n > 0x7fffffffu / sz || !(l->p = mem_alloc(n * sz)))
        return E_OUTOFMEMORY;
    for (u32 i = 0; i < n; i++)
        memcpy((u8 *)l->p + i * sz, c->data + 4 + i * isz, isz < sz ? isz : sz);
    l->n = n;
    return S_OK;
}

static HRESULT load_seq(struct track *t, const struct chunk *c)
{
    struct list l;
    HRESULT hr = items(&l, c, sizeof(DMUS_IO_SEQ_ITEM));
    if (FAILED(hr) || !l.n)
        return hr;
    const DMUS_IO_SEQ_ITEM *a = l.p;
    struct sevt *e;
    if (l.n > 0x7fffffffu / sizeof *e || !(e = mem_alloc(l.n * sizeof *e))) {
        mem_free(l.p);
        return E_OUTOFMEMORY;
    }
    t->a.p = e;
    t->a.n = l.n;
    for (u32 i = 0; i < t->a.n; i++, a++, e++) {
        e->mt = a->mtTime;
        e->dur = a->mtDuration;
        e->pch = a->dwPChannel;
        e->off = a->nOffset;
        e->st = a->bStatus;
        e->b1 = a->bByte1;
        e->b2 = a->bByte2;
    }
    mem_free(l.p);
    return S_OK;
}

/* Reserve one slot without changing the count. An item becomes
 * visible to Play and cleanup only after all its fields are ready. */
static int reserve_event(struct track *t, u32 *cap)
{
    if (t->a.n < *cap)
        return 1;
    u32 size = item_size[t->kind];
    u32 n = *cap ? *cap * 2 : 8;
    if (n <= *cap || n > 0x7fffffffu / size)
        return 0;
    void *events = mem_grow(t->a.p, n * size);
    if (!events)
        return 0;
    t->a.p = events;
    *cap = n;
    return 1;
}

/* first_at uses binary search. The file must already be ordered. */
static HRESULT ordered_slot(struct track *t, u32 *cap, MUSIC_TIME mt)
{
    if (t->a.n && *item_time(&t->a, item_size[t->kind], t->a.n - 1) > mt)
        return DMUS_E_INVALIDFILE;
    return reserve_event(t, cap) ? S_OK : E_OUTOFMEMORY;
}

static HRESULT load_sysex(struct track *t, const struct chunk *c)
{
    u32 cap = 0;
    for (u32 pos = 0; pos + 12 <= c->size;) {
        u32 len = rd32(c->data + pos + 8);
        if (len > c->size - pos - 12)
            break;
        if (!reserve_event(t, &cap))
            goto oom;
        struct sysx *e = (struct sysx *)t->a.p + t->a.n;
        e->mt = (MUSIC_TIME)rd32(c->data + pos);
        e->pch = rd32(c->data + pos + 4);
        e->len = len;
        e->data = mem_alloc(len);
        if (!e->data)
            goto oom;
        memcpy(e->data, c->data + pos + 12, len);
        t->a.n++;
        pos += 12 + len;
    }
    return S_OK;
oom:
    list_free(TK_SYSEX, &t->a);
    return E_OUTOFMEMORY;
}

/* Resolve a segment reference through the loader that owns the stream. */
static HRESULT resolve(IStream *src, const struct chunk *item, REFCLSID cls, REFIID iid, void **out)
{
    struct chunk form, c;
    DMUS_IO_REFERENCE h;
    if (!src || !riff_find(item, ID_LIST, DMUS_FOURCC_REF_LIST, &form) ||
        !riff_find(&form, DMUS_FOURCC_REF_CHUNK, 0, &c) || c.size < sizeof h)
        return DMUS_E_INVALIDFILE;
    chunk_get(&c, &h, sizeof h);
    if (!same_guid(&h.guidClassID, cls))
        return DMUS_E_INVALIDFILE;
    DMUS_OBJECTDESC desc;
    desc_init(&desc, cls);
    if ((h.dwValidData & DMUS_OBJ_OBJECT) && riff_find(&form, DMUS_FOURCC_GUID_CHUNK, 0, &c) && c.size >= sizeof(GUID)) {
        chunk_get(&c, &desc.guidObject, sizeof(GUID));
        desc.dwValidData |= DMUS_OBJ_OBJECT;
    }
    if ((h.dwValidData & DMUS_OBJ_FILENAME) && riff_find(&form, DMUS_FOURCC_FILE_CHUNK, 0, &c) &&
        c.size >= 2 && c.size <= sizeof desc.wszFileName && !(c.size & 1)) {
        chunk_get(&c, desc.wszFileName, sizeof desc.wszFileName);
        desc.wszFileName[DMUS_MAX_FILENAME - 1] = 0;
        desc.dwValidData |= DMUS_OBJ_FILENAME;
    }
    if (!(desc.dwValidData & (DMUS_OBJ_OBJECT | DMUS_OBJ_FILENAME)))
        return DMUS_E_NOT_FOUND;
    IDirectMusicLoader *l;
    HRESULT hr = stream_loader(src, &l);
    if (FAILED(hr))
        return hr;
    hr = IDirectMusicLoader_GetObject(l, &desc, iid, out);
    IDirectMusicLoader_Release(l);
    return hr;
}

/* Forward, music-time wave items. Parts are interleaved by start time. */
static HRESULT load_waves(struct track *t, const struct chunk *form, IStream *src)
{
    if (form->id != ID_LIST || form->type != DMUS_FOURCC_WAVETRACK_LIST)
        return DMUS_E_INVALIDFILE;
    struct chunk part, c, items, item;
    u32 pos = 0, cap = 0;
    DMUS_IO_WAVE_TRACK_HEADER header = { 0 };
    if (riff_find(form, DMUS_FOURCC_WAVETRACK_CHUNK, 0, &c))
        chunk_get(&c, &header, sizeof header);
    while (riff_next(form, &pos, &part)) {
        if (part.id != ID_LIST || part.type != DMUS_FOURCC_WAVEPART_LIST)
            continue;
        DMUS_IO_WAVE_PART_HEADER ph;
        if (!riff_find(&part, DMUS_FOURCC_WAVEPART_CHUNK, 0, &c) || c.size < 12 ||
            !riff_find(&part, ID_LIST, DMUS_FOURCC_WAVEITEM_LIST, &items))
            return DMUS_E_INVALIDFILE;
        chunk_get(&c, &ph, sizeof ph);
        u32 ip = 0;
        while (riff_next(&items, &ip, &item)) {
            if (item.id != ID_LIST || item.type != DMUS_FOURCC_WAVE_LIST)
                continue;
            DMUS_IO_WAVE_ITEM_HEADER h;
            if (!riff_find(&item, DMUS_FOURCC_WAVEITEM_CHUNK, 0, &c) ||
                c.size < offsetof(DMUS_IO_WAVE_ITEM_HEADER, mtLogicalTime))
                return DMUS_E_INVALIDFILE;
            chunk_get(&c, &h, sizeof h);
            if (h.rtTime < 0 || h.rtTime > MT_MAX || h.rtDuration <= 0 || h.rtDuration > MT_MAX - h.rtTime)
                return DMUS_E_INVALIDFILE;
            if (h.rtStartOffset < 0 || h.lPitch || !(ph.dwVariations & h.dwVariations))
                continue;
            if (!reserve_event(t, &cap))
                return E_OUTOFMEMORY;
            struct wave_item *events = t->a.p;
            IUnknown *wave = NULL;
            HRESULT hr = resolve(src, &item, &CLSID_DirectSoundWave, &IID_IUnknown, (void **)&wave);
            if (FAILED(hr))
                return hr;
            if (h.dwLoopEnd && h.dwLoopStart <= h.dwLoopEnd) {
                IUnknown *region = wave_region(wave, h.dwLoopStart, h.dwLoopEnd);
                com_drop(wave);
                if (!region)
                    return E_OUTOFMEMORY;
                wave = region;
            }
            s64 vol = (s64)header.lVolume + ph.lVolume + h.lVolume;
            u32 i = t->a.n++;
            while (i && events[i - 1].mt > h.rtTime) {
                events[i] = events[i - 1];
                i--;
            }
            events[i] = (struct wave_item){ (MUSIC_TIME)h.rtTime, (MUSIC_TIME)h.rtDuration,
                ph.dwPChannel, vol < -10000 ? -10000 : vol > 0 ? 0 : (LONG)vol,
                h.rtStartOffset, ph.dwVariations, h.dwVariations, h.dwFlags, ph.dwFlags & 15,
                ph.dwLockToPart ? ph.dwLockToPart : (pos | 0x80000000u), wave };
        }
    }
    return S_OK;
}

static HRESULT load_styles(struct track *t, const struct chunk *form, IStream *src)
{
    if (form->id != ID_LIST || form->type != DMUS_FOURCC_STYLE_TRACK_LIST)
        return DMUS_E_INVALIDFILE;
    struct chunk item, time;
    u32 pos = 0, cap = 0;
    while (riff_next(form, &pos, &item)) {
        if (item.id != ID_LIST || item.type != DMUS_FOURCC_STYLE_REF_LIST)
            continue;
        if (!riff_find(&item, DMUS_FOURCC_TIME_STAMP_CHUNK, 0, &time) || time.size < 4)
            return DMUS_E_INVALIDFILE;
        MUSIC_TIME mt = (MUSIC_TIME)rd32(time.data);
        HRESULT hr = ordered_slot(t, &cap, mt);
        if (FAILED(hr))
            return hr;
        struct style_ref *events = t->a.p;
        IDirectMusicStyle *style = NULL;
        hr = resolve(src, &item, &CLSID_DirectMusicStyle, &IID_IDirectMusicStyle, (void **)&style);
        if (FAILED(hr))
            return hr;
        events[t->a.n++] = (struct style_ref){ mt, style };
    }
    return S_OK;
}

/* Each crdb stores a sized chord followed by a count, a record size
 * and that many subchords. Keep the data inline for track clones. */
static HRESULT load_chords(struct track *t, const struct chunk *form)
{
    if (form->id != ID_LIST || form->type != DMUS_FOURCC_CHORDTRACK_LIST)
        return DMUS_E_INVALIDFILE;
    struct chunk c;
    u32 scale = 0, pos = 0, cap = 0;
    if (riff_find(form, DMUS_FOURCC_CHORDTRACKHEADER_CHUNK, 0, &c) && c.size >= 4)
        scale = rd32(c.data);
    while (riff_next(form, &pos, &c)) {
        if (c.id != DMUS_FOURCC_CHORDTRACKBODY_CHUNK)
            continue;
        if (c.size < 12)
            return DMUS_E_INVALIDFILE;
        u32 size = rd32(c.data);
        if (size < offsetof(DMUS_IO_CHORD, bFlags) || size > c.size - 12)
            return DMUS_E_INVALIDFILE;
        DMUS_IO_CHORD h = { 0 };
        memcpy(&h, c.data + 4, size < sizeof h ? size : sizeof h);
        u32 count = rd32(c.data + 4 + size), stride = rd32(c.data + 8 + size);
        if (count > DMUS_MAXSUBCHORD || (count && (stride < sizeof(DMUS_IO_SUBCHORD) ||
            count > (c.size - size - 12) / stride)))
            return DMUS_E_INVALIDFILE;
        HRESULT hr = ordered_slot(t, &cap, h.mtTime);
        if (FAILED(hr))
            return hr;
        struct chord *events = t->a.p;
        struct chord *e = &events[t->a.n++];
        e->mt = h.mtTime;
        DMUS_CHORD_KEY *k = &e->key;
        memset(k, 0, sizeof *k);
        memcpy(k->wszName, h.wszName, sizeof k->wszName);
        k->wMeasure = h.wMeasure;
        k->bBeat = h.bBeat;
        k->bFlags = h.bFlags;
        k->bKey = scale >> 24;
        k->dwScale = scale & 0xffffff;
        k->bSubChordCount = count;
        for (u32 i = 0; i < count; i++)
            memcpy(&k->SubChordList[i], c.data + 12 + size + i * stride, sizeof(DMUS_IO_SUBCHORD));
    }
    return S_OK;
}

/* DMBT holds timed DMBD forms. Use the sequence track's patch messages
 * and instrument downloads. A band can set several channels at one time. */
static HRESULT load_bands(struct track *t, const struct chunk *form)
{
    struct chunk c, bands, item, band, instruments, ins;
    u32 pos = 0, cap = 0;
    if (form->id != ID_RIFF || form->type != DMUS_FOURCC_BANDTRACK_FORM)
        return DMUS_E_INVALIDFILE;
    t->autodl = riff_find(form, DMUS_FOURCC_BANDTRACK_CHUNK, 0, &c) && c.size >= 4 && rd32(c.data);
    if (!riff_find(form, ID_LIST, DMUS_FOURCC_BANDS_LIST, &bands))
        return S_OK;
    while (riff_next(&bands, &pos, &item)) {
        MUSIC_TIME mt;
        if (item.id != ID_LIST || item.type != DMUS_FOURCC_BAND_LIST)
            continue;
        if (riff_find(&item, DMUS_FOURCC_BANDITEM_CHUNK2, 0, &c) && c.size >= sizeof(DMUS_IO_BAND_ITEM_HEADER2)) {
            DMUS_IO_BAND_ITEM_HEADER2 h;
            chunk_get(&c, &h, sizeof h);
            mt = h.lBandTimePhysical;
        } else if (riff_find(&item, DMUS_FOURCC_BANDITEM_CHUNK, 0, &c) && c.size >= 4)
            mt = (MUSIC_TIME)rd32(c.data);
        else
            continue;
        if (!riff_find(&item, ID_RIFF, DMUS_FOURCC_BAND_FORM, &band) ||
            !riff_find(&band, ID_LIST, DMUS_FOURCC_INSTRUMENTS_LIST, &instruments))
            continue;
        u32 ip = 0;
        while (riff_next(&instruments, &ip, &ins)) {
            DMUS_IO_INSTRUMENT v;
            if (ins.id != ID_LIST || ins.type != DMUS_FOURCC_INSTRUMENT_LIST ||
                !riff_find(&ins, DMUS_FOURCC_INSTRUMENT_CHUNK, 0, &c) ||
                c.size < offsetof(DMUS_IO_INSTRUMENT, dwFlags) + sizeof v.dwFlags)
                continue;
            chunk_get(&c, &v, sizeof v);
            if (!(v.dwFlags & DMUS_IO_INST_PATCH))
                continue;
            HRESULT hr = ordered_slot(t, &cap, mt);
            if (FAILED(hr))
                return hr;
            struct sevt *ev = t->a.p;
            DWORD bank = (v.dwFlags & DMUS_IO_INST_BANKSELECT) ? v.dwPatch : 0;
            ev[t->a.n++] = (struct sevt){ .mt = mt, .pch = v.dwPChannel, .patch = 1,
                .b1 = v.dwPatch & 127, .msb = (bank >> 16) & 127, .lsb = (bank >> 8) & 127 };
        }
    }
    t->patches = t->a.n != 0;
    return S_OK;
}

static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    static const u32 id[TK_KINDS] = {
        DMUS_FOURCC_SEQ_TRACK, DMUS_FOURCC_TEMPO_TRACK, DMUS_FOURCC_TIMESIG_CHUNK, DMUS_FOURCC_SYSEX_TRACK,
    };
    struct track *t = of;
    struct chunk c, s;
    t_clear(t);
    if (size < 8)
        return DMUS_E_INVALIDFILE;
    riff_open(*mem, size, &c);
    if (t->kind == TK_WAVE)
        return load_waves(t, &c, src);
    if (t->kind == TK_STYLE)
        return load_styles(t, &c, src);
    if (t->kind == TK_CHORD)
        return load_chords(t, &c);
    if (t->kind == TK_BAND)
        return load_bands(t, &c);
    if (t->kind == TK_SIG && c.id == ID_LIST && c.type == DMUS_FOURCC_TIMESIGTRACK_LIST) {
        if (!riff_find(&c, DMUS_FOURCC_TIMESIG_CHUNK, 0, &s))
            return S_OK;
        c = s;
    }
    if (c.id != id[t->kind])
        return DMUS_E_INVALIDFILE;
    if (t->kind == TK_SYSEX)
        return load_sysex(t, &c);
    if (t->kind != TK_SEQ)
        return items(&t->a, &c, item_size[t->kind]);
    if (riff_find(&c, DMUS_FOURCC_SEQ_LIST, 0, &s) && FAILED(load_seq(t, &s)))
        return E_OUTOFMEMORY;
    if (riff_find(&c, DMUS_FOURCC_CURVE_LIST, 0, &s) && FAILED(items(&t->cv, &s, CURVE_SIZE))) {
        list_free(TK_SEQ, &t->a);
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

static const struct dmobj_kind track_kind[TK_KINDS] = {
    { &CLSID_DirectMusicSeqTrack, 0, NULL, load }, { &CLSID_DirectMusicTempoTrack, 0, NULL, load },
    { &CLSID_DirectMusicTimeSigTrack, 0, NULL, load }, { &CLSID_DirectMusicSysExTrack, 0, NULL, load },
    { &CLSID_DirectMusicBandTrack, 0, NULL, load },
    { &CLSID_DirectMusicChordTrack, 0, NULL, load },
    { &CLSID_DirectMusicStyleTrack, 0, NULL, load },
    { &CLSID_DirectMusicWaveTrack, 0, NULL, load },
};

/* ------------------------------------------------------------ creation */

static struct track *track_new(u32 kind)
{
    struct track *t = mem_alloc(sizeof *t);
    if (!t)
        return NULL;
    t->iface.lpVtbl = (IDirectMusicTrack8Vtbl *)&track_vt;
    dmobj_init(&t->o, t, &track_kind[kind]);
    t->ref = 1;
    t->kind = kind;
    com_add();
    return t;
}
static HRESULT create(u32 kind, REFIID r, void **out)
{
    struct track *t = track_new(kind);
    if (!t)
        return E_OUTOFMEMORY;
    HRESULT hr = t_qi(&t->iface, r, out);
    t_release(&t->iface);
    return hr;
}
HRESULT seqtrack_create(REFIID r, void **out) { return create(TK_SEQ, r, out); }
HRESULT tempotrack_create(REFIID r, void **out) { return create(TK_TEMPO, r, out); }
HRESULT timesigtrack_create(REFIID r, void **out) { return create(TK_SIG, r, out); }
HRESULT sysextrack_create(REFIID r, void **out) { return create(TK_SYSEX, r, out); }
HRESULT wavetrack_create(REFIID r, void **out) { return create(TK_WAVE, r, out); }
HRESULT styletrack_create(REFIID r, void **out) { return create(TK_STYLE, r, out); }
HRESULT chordtrack_create(REFIID r, void **out) { return create(TK_CHORD, r, out); }
HRESULT bandtrack_create(REFIID r, void **out) { return create(TK_BAND, r, out); }

IDirectMusicTrack *track_from_smf(u32 kind, struct smf *s)
{
    struct list *l = &s->l[kind];
    struct track *t;
    if (!l->n || !(t = track_new(kind)))
        return NULL;
    t->a = *l;
    l->p = NULL;
    l->n = 0;
    if (kind == TK_SEQ)
        for (u32 i = 0; i < t->a.n && !t->patches; i++)
            t->patches = ((struct sevt *)t->a.p)[i].patch;
    return (IDirectMusicTrack *)&t->iface;
}
