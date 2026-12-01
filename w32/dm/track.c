/* DMIME.DLL: the sequence, tempo, time signature and system exclusive
 * tracks (IDirectMusicTrack8 + IPersistStream), loaded from their
 * segment file chunks ('seqt', 'tetr', 'tims', 'syex') or made from a
 * standard MIDI file (smf.c). Play sends the performance messages of a
 * stretch of the segment, stamped through the performance's graph.
 *
 * A sequence track made from a MIDI file also carries its program
 * changes with their banks, and does what the band track of such a
 * segment does: GUID_Download and GUID_Unload send the instruments those
 * programs need, from the collection given with GUID_ConnectToDLSCollection
 * or else the default GM collection, to the ports that play them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmime.h"

enum { TK_SEQ, TK_TEMPO, TK_SIG, TK_SYSEX };
static const GUID *const tk_class[] = {
    &CLSID_DirectMusicSeqTrack, &CLSID_DirectMusicTempoTrack, &CLSID_DirectMusicTimeSigTrack,
    &CLSID_DirectMusicSysExTrack,
};

struct dl {                             /* an instrument downloaded for a program */
    struct dl *next;
    struct perf *p;
    IDirectMusicPort *port;
    IDirectMusicDownloadedInstrument *di;
    u32 patch;
};

struct track {
    IDirectMusicTrack8 iface;
    IPersistStream ps;
    LONG ref;
    u32 kind;
    struct sevt *ev;
    u32 nev;
    DMUS_IO_CURVE_ITEM *cv;
    u32 ncv;
    DMUS_IO_TEMPO_ITEM *tp;
    u32 ntp;
    DMUS_IO_TIMESIGNATURE_ITEM *ts;
    u32 nts;
    struct sysx *sx;
    u32 nsx;
    u8 off;                             /* GUID_DisableTempo / _DisableTimeSig */
    u8 patches;                         /* the sequence has program changes with banks */
    u8 autodl;                          /* GUID_Enable_Auto_Download */
    IDirectMusicCollection *coll;       /* GUID_ConnectToDLSCollection */
    struct dl *dls;
};

struct tstate {
    DWORD vid;
};

static struct track *tk(IDirectMusicTrack8 *t) { return (struct track *)t; }
static struct track *tk_ps(IPersistStream *t) { return (struct track *)((u8 *)t - offsetof(struct track, ps)); }

static void unload(struct track *t, struct perf *p);

static HRESULT WINAPI t_qi(IDirectMusicTrack8 *t, REFIID r, void **o)
{
    struct track *k = tk(t);
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicTrack) || same_guid(r, &IID_IDirectMusicTrack8))
        *o = &k->iface;
    else if (same_guid(r, &IID_IPersistStream) || same_guid(r, &IID_IPersist))
        *o = &k->ps;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&k->ref);
    return S_OK;
}
static ULONG WINAPI t_addref(IDirectMusicTrack8 *t) { return (ULONG)InterlockedIncrement(&tk(t)->ref); }
static void t_clear(struct track *k)
{
    for (u32 i = 0; i < k->nsx; i++)
        dm_free(k->sx[i].data);
    dm_free(k->ev);
    dm_free(k->cv);
    dm_free(k->tp);
    dm_free(k->ts);
    dm_free(k->sx);
    k->ev = NULL;
    k->cv = NULL;
    k->tp = NULL;
    k->ts = NULL;
    k->sx = NULL;
    k->nev = k->ncv = k->ntp = k->nts = k->nsx = 0;
    k->patches = 0;
}
static ULONG WINAPI t_release(IDirectMusicTrack8 *t)
{
    struct track *k = tk(t);
    LONG r = InterlockedDecrement(&k->ref);
    if (!r) {
        unload(k, NULL);
        if (k->coll)
            IDirectMusicCollection_Release(k->coll);
        t_clear(k);
        dm_free(k);
        dm_obj_del();
    }
    return (ULONG)r;
}

static HRESULT WINAPI t_init(IDirectMusicTrack8 *t, IDirectMusicSegment *s) { return S_OK; }
static HRESULT download(struct track *t, IUnknown *to);
static HRESULT WINAPI t_initplay(IDirectMusicTrack8 *t, IDirectMusicSegmentState *ss, IDirectMusicPerformance *p,
                                 void **data, DWORD vid, DWORD flags)
{
    struct tstate *s = dm_alloc(sizeof *s);
    if (!s)
        return E_OUTOFMEMORY;
    s->vid = vid;
    if (tk(t)->autodl && tk(t)->patches)
        download(tk(t), (IUnknown *)p);
    *data = s;
    return S_OK;
}
static HRESULT WINAPI t_endplay(IDirectMusicTrack8 *t, void *data)
{
    dm_free(data);
    return S_OK;
}

/* ------------------------------------------------------------ playing */

static void tk_send(IDirectMusicPerformance *p, IDirectMusicGraph *g, DMUS_PMSG *m, MUSIC_TIME mt, u32 pch, DWORD vid,
                 DWORD type)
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

/* the first index with a time at or after mt, items of sz bytes whose
 * time is their first field */
static u32 first_at(const void *a, u32 n, u32 sz, MUSIC_TIME mt)
{
    u32 lo = 0, hi = n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (*(const MUSIC_TIME *)((const u8 *)a + mid * sz) < mt)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void play_seq(struct track *t, IDirectMusicPerformance *p, IDirectMusicGraph *g, MUSIC_TIME a, MUSIC_TIME b,
                     MUSIC_TIME o, DWORD vid)
{
    for (u32 i = first_at(t->ev, t->nev, sizeof *t->ev, a); i < t->nev && t->ev[i].mt < b; i++) {
        const struct sevt *e = &t->ev[i];
        MUSIC_TIME at = e->mt + e->off + o;
        u8 kind = e->st & 0xF0;
        if (e->patch) {
            DMUS_PATCH_PMSG *m = alloc(p, sizeof *m);
            if (!m)
                return;
            m->byInstrument = e->b1;
            m->byMSB = e->msb;
            m->byLSB = e->lsb;
            tk_send(p, g, (DMUS_PMSG *)m, at, e->pch, vid, DMUS_PMSGT_PATCH);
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
            tk_send(p, g, (DMUS_PMSG *)m, at, e->pch, vid, DMUS_PMSGT_NOTE);
        } else {
            DMUS_MIDI_PMSG *m = alloc(p, sizeof *m);
            if (!m)
                return;
            m->bStatus = kind;
            m->bByte1 = e->b1;
            m->bByte2 = e->b2;
            tk_send(p, g, (DMUS_PMSG *)m, at, e->pch, vid, DMUS_PMSGT_MIDI);
        }
    }
    for (u32 i = first_at(t->cv, t->ncv, sizeof *t->cv, a); i < t->ncv && t->cv[i].mtStart < b; i++) {
        const DMUS_IO_CURVE_ITEM *c = &t->cv[i];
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
        tk_send(p, g, (DMUS_PMSG *)m, c->mtStart + c->nOffset + o, c->dwPChannel, vid, DMUS_PMSGT_CURVE);
    }
}

static void tempo_msg(IDirectMusicPerformance *p, IDirectMusicGraph *g, const DMUS_IO_TEMPO_ITEM *e, MUSIC_TIME at,
                      DWORD vid)
{
    DMUS_TEMPO_PMSG *m = alloc(p, sizeof *m);
    if (!m)
        return;
    m->dblTempo = e->dblTempo;
    tk_send(p, g, (DMUS_PMSG *)m, at, DMUS_PCHANNEL_BROADCAST_PERFORMANCE, vid, DMUS_PMSGT_TEMPO);
}
static void sig_msg(IDirectMusicPerformance *p, IDirectMusicGraph *g, const DMUS_IO_TIMESIGNATURE_ITEM *e,
                    MUSIC_TIME at, DWORD vid)
{
    DMUS_TIMESIG_PMSG *m = alloc(p, sizeof *m);
    if (!m)
        return;
    m->bBeatsPerMeasure = e->bBeatsPerMeasure;
    m->bBeat = e->bBeat;
    m->wGridsPerBeat = e->wGridsPerBeat;
    tk_send(p, g, (DMUS_PMSG *)m, at, DMUS_PCHANNEL_BROADCAST_PERFORMANCE, vid, DMUS_PMSGT_TIMESIG);
}

static HRESULT WINAPI t_play(IDirectMusicTrack8 *t, void *data, MUSIC_TIME a, MUSIC_TIME b, MUSIC_TIME o, DWORD flags,
                             IDirectMusicPerformance *p, IDirectMusicSegmentState *ss, DWORD vid)
{
    struct track *k = tk(t);
    if (!p)
        return E_POINTER;
    if (flags & DMUS_TRACKF_PLAY_OFF)
        return S_OK;
    IDirectMusicGraph *g = NULL;
    IDirectMusicPerformance_QueryInterface(p, &IID_IDirectMusicGraph, (void **)&g);
    int restart = (flags & (DMUS_TRACKF_START | DMUS_TRACKF_SEEK | DMUS_TRACKF_LOOP | DMUS_TRACKF_FLUSH)) != 0;
    u32 i;
    switch (k->kind) {
    case TK_SEQ:
        play_seq(k, p, g, a, b, o, vid);
        break;
    case TK_TEMPO:
        if (k->off)
            break;
        i = first_at(k->tp, k->ntp, sizeof *k->tp, a);
        /* starting part way: the tempo in force there */
        if (restart && i > 0 && (i == k->ntp || k->tp[i].lTime > a))
            tempo_msg(p, g, &k->tp[i - 1], a + o, vid);
        for (; i < k->ntp && k->tp[i].lTime < b; i++)
            tempo_msg(p, g, &k->tp[i], k->tp[i].lTime + o, vid);
        break;
    case TK_SIG:
        if (k->off)
            break;
        i = first_at(k->ts, k->nts, sizeof *k->ts, a);
        if (restart && i > 0 && (i == k->nts || k->ts[i].lTime > a))
            sig_msg(p, g, &k->ts[i - 1], a + o, vid);
        for (; i < k->nts && k->ts[i].lTime < b; i++)
            sig_msg(p, g, &k->ts[i], k->ts[i].lTime + o, vid);
        break;
    case TK_SYSEX:
        for (i = first_at(k->sx, k->nsx, sizeof *k->sx, a); i < k->nsx && k->sx[i].mt < b; i++) {
            DMUS_SYSEX_PMSG *m = alloc(p, offsetof(DMUS_SYSEX_PMSG, abData) + k->sx[i].len);
            if (!m)
                break;
            m->dwLen = k->sx[i].len;
            memcpy(m->abData, k->sx[i].data, k->sx[i].len);
            tk_send(p, g, (DMUS_PMSG *)m, k->sx[i].mt + o, k->sx[i].pch, vid, DMUS_PMSGT_SYSEX);
        }
        break;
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
        return k->patches && dl_param(g) ? S_OK : DMUS_E_TYPE_UNSUPPORTED;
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
    if (k->kind == TK_TEMPO && same_guid(g, &GUID_TempoParam)) {
        u32 i = first_at(k->tp, k->ntp, sizeof *k->tp, mt + 1);
        if (next)
            *next = i < k->ntp ? k->tp[i].lTime - mt : 0;
        if (!i)
            return DMUS_E_NOT_FOUND;
        DMUS_TEMPO_PARAM *r = v;
        r->mtTime = k->tp[i - 1].lTime - mt;
        r->dblTempo = k->tp[i - 1].dblTempo;
        return S_OK;
    }
    if (k->kind == TK_SIG && same_guid(g, &GUID_TimeSignature)) {
        u32 i = first_at(k->ts, k->nts, sizeof *k->ts, mt + 1);
        if (next)
            *next = i < k->nts ? k->ts[i].lTime - mt : 0;
        if (!i)
            return DMUS_E_NOT_FOUND;
        DMUS_TIMESIGNATURE *r = v;
        r->mtTime = k->ts[i - 1].lTime - mt;
        r->bBeatsPerMeasure = k->ts[i - 1].bBeatsPerMeasure;
        r->bBeat = k->ts[i - 1].bBeat;
        r->wGridsPerBeat = k->ts[i - 1].wGridsPerBeat;
        return S_OK;
    }
    return DMUS_E_GET_UNSUPPORTED;
}

static HRESULT WINAPI t_setparam(IDirectMusicTrack8 *t, REFGUID g, MUSIC_TIME mt, void *v)
{
    struct track *k = tk(t);
    if (!g)
        return E_POINTER;
    if (t_supported(t, g) != S_OK)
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
        if (k->coll)
            IDirectMusicCollection_Release(k->coll);
        k->coll = NULL;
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

static struct track *track_new(u32 kind);
static HRESULT WINAPI t_clone(IDirectMusicTrack8 *t, MUSIC_TIME a, MUSIC_TIME b, IDirectMusicTrack **out)
{
    struct track *k = tk(t), *n;
    if (!out)
        return E_POINTER;
    if (b <= a)
        b = MT_MAX;
    if (!(n = track_new(k->kind)))
        return E_OUTOFMEMORY;
    u32 i, j;
#define CLONE(arr, cnt, tm)                                                 \
    if (k->cnt) {                                                           \
        n->arr = dm_alloc(k->cnt * sizeof *k->arr);                         \
        for (i = j = 0; n->arr && i < k->cnt; i++)                          \
            if (k->arr[i].tm >= a && k->arr[i].tm < b) {                    \
                n->arr[j] = k->arr[i];                                      \
                n->arr[j++].tm -= a;                                        \
            }                                                               \
        n->cnt = n->arr ? j : 0;                                            \
    }
    CLONE(ev, nev, mt)
    CLONE(cv, ncv, mtStart)
    CLONE(tp, ntp, lTime)
    CLONE(ts, nts, lTime)
    CLONE(sx, nsx, mt)
#undef CLONE
    for (i = 0; i < n->nsx; i++) {
        u8 *d = dm_alloc(n->sx[i].len);
        if (d)
            memcpy(d, n->sx[i].data, n->sx[i].len);
        else
            n->sx[i].len = 0;
        n->sx[i].data = d;
    }
    n->patches = k->patches;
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
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.dwValidData = DMUS_OBJ_CLASS | DMUS_OBJ_OBJECT;
    d.guidClass = CLSID_DirectMusicCollection;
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
    IDirectMusicCollection *c = t->coll;
    if (c)
        IDirectMusicCollection_AddRef(c);
    else if (!(c = gm_collection()))
        return DMUS_E_NOT_FOUND;
    HRESULT res = S_OK;
    for (u32 i = 0; i < t->nev; i++) {
        const struct sevt *e = &t->ev[i];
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
        if (!d && ins && (d = dm_alloc(sizeof *d))) {
            IDirectMusicPort *pp = NULL;
            HRESULT hr = IDirectMusicPerformance8_DownloadInstrument(pi, ins, e->pch, &d->di, NULL, 0, &pp, &grp, &mch);
            if (pp)
                IDirectMusicPort_Release(pp);
            if (SUCCEEDED(hr)) {
                d->p = p;
                d->port = port;
                IDirectMusicPort_AddRef(port);
                d->patch = patch;
                d->next = t->dls;
                t->dls = d;
            } else {
                dm_free(d);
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
        dm_free(d);
    }
}

/* ------------------------------------------------------------ IPersistStream */

static HRESULT WINAPI tp_qi(IPersistStream *t, REFIID r, void **o) { return t_qi(&tk_ps(t)->iface, r, o); }
static ULONG WINAPI tp_addref(IPersistStream *t) { return t_addref(&tk_ps(t)->iface); }
static ULONG WINAPI tp_release(IPersistStream *t) { return t_release(&tk_ps(t)->iface); }
static HRESULT WINAPI tp_class(IPersistStream *t, CLSID *c)
{
    if (!c)
        return E_POINTER;
    *c = *tk_class[tk_ps(t)->kind];
    return S_OK;
}
static HRESULT WINAPI tp_dirty(IPersistStream *t) { return S_FALSE; }

/* a list of fixed items after their size, copied into items of sz bytes */
static void *items(const u8 *p, u32 n, u32 sz, u32 *count)
{
    *count = 0;
    if (n < 4)
        return NULL;
    u32 isz = rd32(p);
    if (!isz || isz > 1024)
        return NULL;
    u32 k = (n - 4) / isz;
    u8 *a = k ? dm_alloc(k * sz) : NULL;
    if (!a)
        return NULL;
    for (u32 i = 0; i < k; i++)
        memcpy(a + i * sz, p + 4 + i * isz, isz < sz ? isz : sz);
    *count = k;
    return a;
}

static HRESULT load(struct track *t, const struct chunk *c)
{
    struct chunk s;
    switch (t->kind) {
    case TK_SEQ: {
        if (c->id != DMUS_FOURCC_SEQ_TRACK)
            return DMUS_E_INVALIDFILE;
        if (riff_find(c, DMUS_FOURCC_SEQ_LIST, 0, &s)) {
            u32 n;
            DMUS_IO_SEQ_ITEM *a = items(s.data, s.size, sizeof *a, &n);
            t->ev = n ? dm_alloc(n * sizeof *t->ev) : NULL;
            for (u32 i = 0; t->ev && i < n; i++) {
                struct sevt *e = &t->ev[i];
                e->mt = a[i].mtTime;
                e->dur = a[i].mtDuration;
                e->pch = a[i].dwPChannel;
                e->off = a[i].nOffset;
                e->st = a[i].bStatus;
                e->b1 = a[i].bByte1;
                e->b2 = a[i].bByte2;
            }
            t->nev = t->ev ? n : 0;
            dm_free(a);
        }
        if (riff_find(c, DMUS_FOURCC_CURVE_LIST, 0, &s))
            t->cv = items(s.data, s.size, sizeof *t->cv, &t->ncv);
        return S_OK;
    }
    case TK_TEMPO:
        if (c->id != DMUS_FOURCC_TEMPO_TRACK)
            return DMUS_E_INVALIDFILE;
        t->tp = items(c->data, c->size, sizeof *t->tp, &t->ntp);
        return S_OK;
    case TK_SIG:
        if (c->id == ID_LIST && c->type == DMUS_FOURCC_TIMESIGTRACK_LIST) {
            if (!riff_find(c, DMUS_FOURCC_TIMESIG_CHUNK, 0, &s))
                return S_OK;
            c = &s;
        }
        if (c->id != DMUS_FOURCC_TIMESIG_CHUNK)
            return DMUS_E_INVALIDFILE;
        t->ts = items(c->data, c->size, sizeof *t->ts, &t->nts);
        return S_OK;
    case TK_SYSEX: {
        if (c->id != DMUS_FOURCC_SYSEX_TRACK)
            return DMUS_E_INVALIDFILE;
        u32 cap = 0;
        for (u32 pos = 0; pos + 12 <= c->size;) {
            u32 len = rd32(c->data + pos + 8);
            if (len > c->size - pos - 12)
                break;
            if (t->nsx == cap) {
                cap = cap ? cap * 2 : 16;
                struct sysx *n = dm_realloc(t->sx, cap * sizeof *n);
                if (!n)
                    break;
                t->sx = n;
            }
            struct sysx *e = &t->sx[t->nsx];
            e->mt = (MUSIC_TIME)rd32(c->data + pos);
            e->pch = rd32(c->data + pos + 4);
            e->len = len;
            e->data = dm_alloc(len);
            if (!e->data)
                break;
            memcpy(e->data, c->data + pos + 12, len);
            t->nsx++;
            pos += 12 + len;
        }
        return S_OK;
    }
    }
    return E_FAIL;
}

static HRESULT WINAPI tp_load(IPersistStream *t, IStream *s)
{
    struct track *k = tk_ps(t);
    u8 *mem;
    u32 size;
    struct chunk c;
    if (!s)
        return E_POINTER;
    HRESULT hr = stream_read_all(s, &mem, &size);
    if (FAILED(hr))
        return hr;
    t_clear(k);
    riff_open(mem, size, &c);
    hr = size >= 8 ? load(k, &c) : DMUS_E_INVALIDFILE;
    dm_free(mem);
    return hr;
}
static HRESULT WINAPI tp_save(IPersistStream *t, IStream *s, BOOL c) { return E_NOTIMPL; }
static HRESULT WINAPI tp_size(IPersistStream *t, ULARGE_INTEGER *n) { return E_NOTIMPL; }
static const IPersistStreamVtbl tps_vt = { tp_qi, tp_addref, tp_release, tp_class, tp_dirty, tp_load, tp_save, tp_size };

/* ------------------------------------------------------------ creation */

static struct track *track_new(u32 kind)
{
    struct track *t = dm_alloc(sizeof *t);
    if (!t)
        return NULL;
    t->iface.lpVtbl = (IDirectMusicTrack8Vtbl *)&track_vt;
    t->ps.lpVtbl = (IPersistStreamVtbl *)&tps_vt;
    t->ref = 1;
    t->kind = kind;
    dm_obj_add();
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

IDirectMusicTrack *seqtrack_from_smf(struct smf *s)
{
    struct track *t;
    if (!s->nev || !(t = track_new(TK_SEQ)))
        return NULL;
    t->ev = s->ev;
    t->nev = s->nev;
    s->ev = NULL;
    s->nev = 0;
    for (u32 i = 0; i < t->nev && !t->patches; i++)
        t->patches = t->ev[i].patch;
    return (IDirectMusicTrack *)&t->iface;
}
IDirectMusicTrack *tempotrack_from_smf(struct smf *s)
{
    struct track *t;
    if (!s->ntempo || !(t = track_new(TK_TEMPO)))
        return NULL;
    t->tp = s->tempo;
    t->ntp = s->ntempo;
    s->tempo = NULL;
    s->ntempo = 0;
    return (IDirectMusicTrack *)&t->iface;
}
IDirectMusicTrack *timesigtrack_from_smf(struct smf *s)
{
    struct track *t;
    if (!s->nsig || !(t = track_new(TK_SIG)))
        return NULL;
    t->ts = s->sig;
    t->nts = s->nsig;
    s->sig = NULL;
    s->nsig = 0;
    return (IDirectMusicTrack *)&t->iface;
}
IDirectMusicTrack *sysextrack_from_smf(struct smf *s)
{
    struct track *t;
    if (!s->nsx || !(t = track_new(TK_SYSEX)))
        return NULL;
    t->sx = s->sx;
    t->nsx = s->nsx;
    s->sx = NULL;
    s->nsx = 0;
    return (IDirectMusicTrack *)&t->iface;
}
