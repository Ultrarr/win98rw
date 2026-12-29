/* DMIME.DLL: segments (CLSID_DirectMusicSegment: IDirectMusicSegment8,
 * IDirectMusicObject, IPersistStream) and segment states. A segment is
 * loaded from a segment file (RIFF 'DMSG': header, tracks of any class
 * that can be created, each loaded from its own chunk) or from a
 * standard MIDI file (smf.c, sequence + tempo + time signature + system
 * exclusive tracks). The performance plays segment states (perf.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmime.h"

static const IDirectMusicSegment8Vtbl seg_vt;
static struct seg *sg(IDirectMusicSegment8 *t) { return (struct seg *)t; }
struct seg *seg_from(IDirectMusicSegment *s)
{
    return s && s->lpVtbl == (const IDirectMusicSegmentVtbl *)&seg_vt ? (struct seg *)s : NULL;
}

static const struct com_if s_ifs[] = {
    { &IID_IDirectMusicSegment, 0 }, { &IID_IDirectMusicSegment2, 0 }, { &IID_IDirectMusicSegment8, 0 },
    DMOBJ_IFS(struct seg, o), { NULL, 0 },
};
static void s_clear(struct seg *s)
{
    for (u32 i = 0; i < s->ntr; i++)
        IDirectMusicTrack_Release(s->tr[i].t);
    s->ntr = 0;
}
static void s_end(struct seg *s)
{
    s_clear(s);
    com_drop(s->graph);
}
COM_OBJECT(s, IDirectMusicSegment8, struct seg)

COM_GET(s_getlen, IDirectMusicSegment8, MUSIC_TIME, sg(t)->length)
COM_GET(s_getrep, IDirectMusicSegment8, DWORD, sg(t)->repeats)
COM_GET(s_getres, IDirectMusicSegment8, DWORD, sg(t)->resolution)
COM_GET(s_getstart, IDirectMusicSegment8, MUSIC_TIME, sg(t)->start)
static HRESULT WINAPI s_setlen(IDirectMusicSegment8 *t, MUSIC_TIME v)
{
    struct seg *s = sg(t);
    if (v <= s->start)
        return DMUS_E_OUT_OF_RANGE;
    s->length = v;
    return S_OK;
}
static HRESULT WINAPI s_setrep(IDirectMusicSegment8 *t, DWORD v)
{
    sg(t)->repeats = v;
    return S_OK;
}
static HRESULT WINAPI s_setres(IDirectMusicSegment8 *t, DWORD v)
{
    sg(t)->resolution = v;
    return S_OK;
}

/* is the track in the groups and of the class (NULL, GUID_NULL: any)? */
static int is_track(const struct segtrack *k, DWORD groups, const GUID *cls)
{
    return (k->group & groups) && (!cls || null_guid(cls) || same_guid(cls, &k->clsid));
}
static int has_param(const struct segtrack *k, DWORD groups, const GUID *g)
{
    return (k->group & groups) && IDirectMusicTrack_IsParamSupported(k->t, g) == S_OK;
}
static struct segtrack *seg_track(struct seg *s, IDirectMusicTrack *t)
{
    for (u32 k = 0; k < s->ntr; k++)
        if (s->tr[k].t == t)
            return &s->tr[k];
    return NULL;
}

/* a track by class (GUID_NULL: any) in the groups, the i-th such */
static HRESULT WINAPI s_gettrack(IDirectMusicSegment8 *t, REFGUID cls, DWORD groups, DWORD i, IDirectMusicTrack **o)
{
    struct seg *s = sg(t);
    if (!o)
        return E_POINTER;
    *o = NULL;
    for (u32 k = 0; k < s->ntr; k++)
        if (is_track(&s->tr[k], groups, cls) && !i--) {
            *o = com_ref(s->tr[k].t);
            return S_OK;
        }
    return DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI s_trackgroup(IDirectMusicSegment8 *t, IDirectMusicTrack *tr, DWORD *g)
{
    if (!tr || !g)
        return E_POINTER;
    struct segtrack *k = seg_track(sg(t), tr);
    if (!k)
        return DMUS_E_NOT_FOUND;
    *g = k->group;
    return S_OK;
}
static HRESULT WINAPI s_insert(IDirectMusicSegment8 *t, IDirectMusicTrack *tr, DWORD group)
{
    struct seg *s = sg(t);
    if (!tr)
        return E_POINTER;
    if (!group)
        return E_INVALIDARG;
    if (seg_track(s, tr))
        return E_FAIL;
    if (s->ntr == SEG_MAX_TRACKS)
        return E_OUTOFMEMORY;
    HRESULT hr = IDirectMusicTrack_Init(tr, (IDirectMusicSegment *)&s->iface);
    if (FAILED(hr))
        return hr;
    struct segtrack *k = &s->tr[s->ntr++];
    memset(k, 0, sizeof *k);
    k->t = com_ref(tr);
    k->group = group;
    IPersist *ps;
    if (SUCCEEDED(IDirectMusicTrack_QueryInterface(tr, &IID_IPersist, (void **)&ps))) {
        IPersist_GetClassID(ps, &k->clsid);
        IPersist_Release(ps);
    }
    return S_OK;
}
static HRESULT WINAPI s_remove(IDirectMusicSegment8 *t, IDirectMusicTrack *tr)
{
    struct seg *s = sg(t);
    struct segtrack *k = seg_track(s, tr);
    if (!k)
        return S_FALSE;
    memmove(k, k + 1, (u32)(&s->tr[--s->ntr] - k) * sizeof *k);
    IDirectMusicTrack_Release(tr);
    return S_OK;
}

static HRESULT WINAPI s_initplay(IDirectMusicSegment8 *t, IDirectMusicSegmentState **o, IDirectMusicPerformance *p,
                                 DWORD flags)
{
    struct segstate *ss;
    if (!o)
        return E_POINTER;
    HRESULT hr = segstate_new(sg(t), perf_from((IUnknown *)p), flags, &ss);
    *o = SUCCEEDED(hr) ? (IDirectMusicSegmentState *)&ss->iface : NULL;
    return hr;
}

static HRESULT WINAPI s_getgraph(IDirectMusicSegment8 *t, IDirectMusicGraph **g)
{
    if (!g)
        return E_POINTER;
    *g = com_ref(sg(t)->graph);
    return *g ? S_OK : DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI s_setgraph(IDirectMusicSegment8 *t, IDirectMusicGraph *g)
{
    com_set(&sg(t)->graph, g);
    return S_OK;
}

static HRESULT WINAPI s_addnote(IDirectMusicSegment8 *t, REFGUID g)
{
    struct seg *s = sg(t);
    if (!g)
        return E_POINTER;
    HRESULT hr = gset_add(&s->notes, g);
    if (hr != S_OK)
        return hr;
    for (u32 k = 0; k < s->ntr; k++)
        IDirectMusicTrack_AddNotificationType(s->tr[k].t, g);
    return S_OK;
}
static HRESULT WINAPI s_remnote(IDirectMusicSegment8 *t, REFGUID g)
{
    struct seg *s = sg(t);
    if (!g)
        return E_POINTER;
    if (!gset_del(&s->notes, g))
        return S_FALSE;
    for (u32 k = 0; k < s->ntr; k++)
        IDirectMusicTrack_RemoveNotificationType(s->tr[k].t, g);
    return S_OK;
}

static HRESULT WINAPI s_getparam(IDirectMusicSegment8 *t, REFGUID g, DWORD groups, DWORD i, MUSIC_TIME mt,
                                 MUSIC_TIME *next, void *v)
{
    struct seg *s = sg(t);
    if (!g)
        return E_POINTER;
    for (u32 k = 0; k < s->ntr; k++) {
        if (!has_param(&s->tr[k], groups, g))
            continue;
        if (i != DMUS_SEG_ANYTRACK && i--)
            continue;
        HRESULT hr = IDirectMusicTrack_GetParam(s->tr[k].t, g, mt, next, v);
        if (SUCCEEDED(hr) || i != DMUS_SEG_ANYTRACK)
            return hr;
    }
    return DMUS_E_TRACK_NOT_FOUND;
}
static HRESULT WINAPI s_setparam(IDirectMusicSegment8 *t, REFGUID g, DWORD groups, DWORD i, MUSIC_TIME mt, void *v)
{
    struct seg *s = sg(t);
    HRESULT result = DMUS_E_TRACK_NOT_FOUND;
    if (!g)
        return E_POINTER;
    for (u32 k = 0; k < s->ntr; k++) {
        if (!has_param(&s->tr[k], groups, g))
            continue;
        if (i != DMUS_SEG_ALLTRACKS) {
            if (!i)
                return IDirectMusicTrack_SetParam(s->tr[k].t, g, mt, v);
            i--;
            continue;
        }
        /* ALLTRACKS keeps going after a failure. The last matching
         * track supplies the exact result, including S_FALSE. */
        result = IDirectMusicTrack_SetParam(s->tr[k].t, g, mt, v);
    }
    return result;
}

static struct seg *seg_new(void);
static HRESULT WINAPI s_clone(IDirectMusicSegment8 *t, MUSIC_TIME a, MUSIC_TIME b, IDirectMusicSegment **o)
{
    struct seg *s = sg(t), *n;
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (!(n = seg_new()))
        return E_OUTOFMEMORY;
    if (b <= a)
        b = s->length;
    n->o.desc = s->o.desc;
    n->length = b - a;
    n->repeats = s->repeats;
    n->resolution = s->resolution;
    n->graph = com_ref(s->graph);
    /* SE keeps the other tracks and returns the partial segment even
     * if none of its tracks could be copied. */
    HRESULT result = S_OK;
    for (u32 k = 0; k < s->ntr; k++) {
        IDirectMusicTrack *c = NULL;
        if (FAILED(IDirectMusicTrack_Clone(s->tr[k].t, a, b, &c)) || !c) {
            result = S_FALSE;
            continue;
        }
        if (FAILED(s_insert(&n->iface, c, s->tr[k].group)))
            result = S_FALSE;
        IDirectMusicTrack_Release(c);
    }
    *o = (IDirectMusicSegment *)&n->iface;
    return result;
}
static HRESULT WINAPI s_setstart(IDirectMusicSegment8 *t, MUSIC_TIME v)
{
    struct seg *s = sg(t);
    if (v < 0 || v >= s->length)
        return DMUS_E_OUT_OF_RANGE;
    s->start = v;
    return S_OK;
}
static HRESULT WINAPI s_setloop(IDirectMusicSegment8 *t, MUSIC_TIME a, MUSIC_TIME b)
{
    struct seg *s = sg(t);
    if (a < 0 || b > s->length || (b && a >= b))
        return DMUS_E_OUT_OF_RANGE;
    s->loop_start = a;
    s->loop_end = b;
    return S_OK;
}
static HRESULT WINAPI s_getloop(IDirectMusicSegment8 *t, MUSIC_TIME *a, MUSIC_TIME *b)
{
    if (!a || !b)
        return E_POINTER;
    *a = sg(t)->loop_start;
    *b = sg(t)->loop_end;
    return S_OK;
}
static HRESULT WINAPI s_pchused(IDirectMusicSegment8 *t, DWORD n, DWORD *p) { return S_OK; }
static HRESULT WINAPI s_trackconfig(IDirectMusicSegment8 *t, REFGUID cls, DWORD groups, DWORD i, DWORD on, DWORD off)
{
    struct seg *s = sg(t);
    for (u32 k = 0; k < s->ntr; k++) {
        if (!is_track(&s->tr[k], groups, cls))
            continue;
        if (i != DMUS_SEG_ALLTRACKS && i--)
            continue;
        s->tr[k].flags = (s->tr[k].flags | on) & ~off;
        if (i != DMUS_SEG_ALLTRACKS)
            return S_OK;
    }
    return S_OK;
}
static HRESULT WINAPI s_apconfig(IDirectMusicSegment8 *t, IUnknown **c)
{
    if (c)
        *c = NULL;
    return DMUS_E_NO_AUDIOPATH_CONFIG;
}
static HRESULT WINAPI s_compose(IDirectMusicSegment8 *t, MUSIC_TIME mt, IDirectMusicSegment *a, IDirectMusicSegment *b,
                                IDirectMusicSegment **o)
{
    return E_NOTIMPL;
}
/* Only the convenience methods translate TRACK_NOT_FOUND to success. */
static HRESULT set_path(IDirectMusicSegment8 *t, REFGUID g, IUnknown *path)
{
    HRESULT hr = s_setparam(t, g, 0xFFFFFFFF, DMUS_SEG_ALLTRACKS, 0, path);
    return hr == DMUS_E_TRACK_NOT_FOUND ? S_OK : hr;
}
static HRESULT WINAPI s_download(IDirectMusicSegment8 *t, IUnknown *path)
{
    return set_path(t, &GUID_DownloadToAudioPath, path);
}
static HRESULT WINAPI s_unload(IDirectMusicSegment8 *t, IUnknown *path)
{
    return set_path(t, &GUID_UnloadFromAudioPath, path);
}

static const IDirectMusicSegment8Vtbl seg_vt = {
    s_qi, s_addref, s_release, s_getlen, s_setlen, s_getrep, s_setrep, s_getres, s_setres, s_gettrack,
    s_trackgroup, s_insert, s_remove, s_initplay, s_getgraph, s_setgraph, s_addnote, s_remnote, s_getparam,
    s_setparam, s_clone, s_setstart, s_getstart, s_setloop, s_getloop, s_pchused, s_trackconfig, s_apconfig,
    s_compose, s_download, s_unload,
};

/* ------------------------------------------------------------ loading */

static HRESULT load_midi(struct seg *s, const u8 *mem, u32 size)
{
    /* the tempo track first: its tempo applies to what the others send */
    static const u8 order[] = { TK_TEMPO, TK_SIG, TK_SEQ, TK_SYSEX };
    struct smf f;
    HRESULT hr = smf_parse(mem, size, &f);
    if (FAILED(hr))
        return hr;
    for (u32 i = 0; i < sizeof order; i++) {
        struct list *l = &f.l[order[i]];
        if (SUCCEEDED(hr) && l->n) {
            IDirectMusicTrack *t = track_from_smf(order[i], &f);
            hr = t ? s_insert(&s->iface, t, 1) : E_OUTOFMEMORY;
            if (t)
                IDirectMusicTrack_Release(t);
        }
        list_free(order[i], l);
    }
    if (FAILED(hr)) {
        s_clear(s);
        return hr;
    }
    s->length = f.length > 0 ? f.length : 1;
    return S_OK;
}

static HRESULT load_track(struct seg *s, const struct chunk *form, IStream *src)
{
    struct chunk c, data;
    DMUS_IO_TRACK_HEADER h;
    DMUS_IO_TRACK_EXTRAS_HEADER x = { 0, 0 };
    if (!riff_find(form, DMUS_FOURCC_TRACK_CHUNK, 0, &c))
        return S_OK;
    chunk_get(&c, &h, sizeof h);
    if (riff_find(form, DMUS_FOURCC_TRACK_EXTRAS_CHUNK, 0, &c))
        chunk_get(&c, &x, sizeof x);
    u32 pos = 0, hdr = 0;
    int found = 0;
    while (!found && riff_next(form, &pos, &data))
        if (h.ckid ? data.id == h.ckid : (data.id == ID_LIST || data.id == ID_RIFF) && data.type == h.fccType) {
            found = 1;
            hdr = h.ckid ? 8 : 12;
        }
    if (!found)
        return S_OK;
    IDirectMusicTrack *t;
    HRESULT hr = dm_create(&h.guidClassID, &IID_IDirectMusicTrack, (void **)&t);
    if (FAILED(hr))
        return hr;
    IPersistStream *ps;
    hr = IDirectMusicTrack_QueryInterface(t, &IID_IPersistStream, (void **)&ps);
    if (SUCCEEDED(hr)) {
        IDirectMusicLoader *l;
        hr = stream_loader(src, &l);    /* tracks without references need no loader */
        IStream *st;
        if (hr != E_OUTOFMEMORY)
            hr = stream_new(l, NULL, data.data - hdr, data.size + hdr, &st);
        if (SUCCEEDED(hr)) {
            hr = IPersistStream_Load(ps, st);
            IStream_Release(st);
        }
        if (l)
            IDirectMusicLoader_Release(l);
        IPersistStream_Release(ps);
    }
    if (SUCCEEDED(hr)) {
        hr = s_insert(&s->iface, t, h.dwGroup ? h.dwGroup : 1);
        if (SUCCEEDED(hr))
            s->tr[s->ntr - 1].flags = x.dwFlags;
    }
    IDirectMusicTrack_Release(t);
    return hr;
}

static HRESULT load_dmsg(struct seg *s, const struct chunk *form, IStream *src)
{
    struct chunk c;
    if (riff_find(form, DMUS_FOURCC_SEGMENT_CHUNK, 0, &c)) {
        DMUS_IO_SEGMENT_HEADER h;
        chunk_get(&c, &h, sizeof h);
        s->repeats = h.dwRepeats;
        s->length = h.mtLength > 0 ? h.mtLength : 1;
        s->start = h.mtPlayStart >= 0 && h.mtPlayStart < s->length ? h.mtPlayStart : 0;
        s->loop_start = h.mtLoopStart;
        s->loop_end = h.mtLoopEnd <= s->length ? h.mtLoopEnd : 0;
        if (s->loop_end && s->loop_start >= s->loop_end)
            s->loop_start = s->loop_end = 0;
        s->resolution = h.dwResolution;
    }
    desc_from_riff(form, &s->o.desc);
    if (riff_find(form, ID_LIST, DMUS_FOURCC_TRACK_LIST, &c)) {
        struct chunk t;
        u32 pos = 0;
        while (riff_next(&c, &pos, &t))
            /* Unsupported tracks remain optional. Resource exhaustion
             * must not turn a supported track into a silent omission. */
            if (t.id == ID_RIFF && t.type == DMUS_FOURCC_TRACK_FORM && load_track(s, &t, src) == E_OUTOFMEMORY) {
                s_clear(s);
                return E_OUTOFMEMORY;
            }
    }
    seg_bands_first(s);
    return S_OK;
}

void seg_bands_first(struct seg *s)
{
    for (u32 k = 0, bands = 0; k < s->ntr; k++)
        if (same_guid(&s->tr[k].clsid, &CLSID_DirectMusicBandTrack)) {
            struct segtrack band = s->tr[k];
            memmove(&s->tr[bands + 1], &s->tr[bands], (k - bands) * sizeof band);
            s->tr[bands++] = band;
        }
}

static int is_midi(const u8 *mem, u32 size) { return size >= 14 && !memcmp(mem, "MThd", 4); }
static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    if (is_midi(mem, size))
        return S_OK;
    if (!riff_open(mem, size, &c) || c.type != DMUS_FOURCC_SEGMENT_FORM)
        return DMUS_E_UNSUPPORTED_STREAM;
    desc_from_riff(&c, d);
    return S_OK;
}

static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    struct seg *s = of;
    struct chunk c;
    s_clear(s);
    s->length = 1;
    s->start = s->loop_start = s->loop_end = 0;
    s->repeats = 0;
    if (is_midi(*mem, size))
        return load_midi(s, *mem, size);
    if (!riff_open(*mem, size, &c) || c.type != DMUS_FOURCC_SEGMENT_FORM)
        return DMUS_E_UNSUPPORTED_STREAM;
    return load_dmsg(s, &c, src);
}
static const struct dmobj_kind seg_kind = { &CLSID_DirectMusicSegment, 0, parse, load };

static struct seg *seg_new(void)
{
    struct seg *s = mem_alloc(sizeof *s);
    if (!s)
        return NULL;
    s->iface.lpVtbl = (IDirectMusicSegment8Vtbl *)&seg_vt;
    dmobj_init(&s->o, s, &seg_kind);
    s->ref = 1;
    s->length = 1;
    com_add();
    return s;
}

HRESULT seg_create(REFIID r, void **out)
{
    struct seg *s = seg_new();
    if (!s)
        return E_OUTOFMEMORY;
    HRESULT hr = s_qi(&s->iface, r, out);
    s_release(&s->iface);
    return hr;
}

/* ============================================================ segment states */

static struct segstate *ss_(IDirectMusicSegmentState8 *t) { return (struct segstate *)t; }

void segstate_endplay(struct segstate *ss)
{
    for (u32 i = 0; i < ss->ntr; i++) {
        if (ss->tr[i].data)
            IDirectMusicTrack_EndPlay(ss->tr[i].t, ss->tr[i].data);
        ss->tr[i].data = NULL;
    }
}
static const struct com_if ss_ifs[] = {
    { &IID_IDirectMusicSegmentState, 0 }, { &IID_IDirectMusicSegmentState8, 0 }, { NULL, 0 },
};
static void ss_end(struct segstate *ss)
{
    segstate_endplay(ss);
    for (u32 i = 0; i < ss->ntr; i++)
        IDirectMusicTrack_Release(ss->tr[i].t);
    s_release(&ss->seg->iface);
}
COM_OBJECT(ss, IDirectMusicSegmentState8, struct segstate)

COM_GET(ss_getrep, IDirectMusicSegmentState8, DWORD, ss_(t)->repeats)
COM_GET(ss_getstart, IDirectMusicSegmentState8, MUSIC_TIME, ss_(t)->start)
COM_GET(ss_getseek, IDirectMusicSegmentState8, MUSIC_TIME, ss_(t)->seek)
COM_GET(ss_getstartpoint, IDirectMusicSegmentState8, MUSIC_TIME, ss_(t)->seg->start)
COM_GET(ss_getseg, IDirectMusicSegmentState8, IDirectMusicSegment *, com_ref(ss_(t)->seg))
static HRESULT WINAPI ss_trackconfig(IDirectMusicSegmentState8 *t, REFGUID c, DWORD g, DWORD i, DWORD on, DWORD off)
{
    return s_trackconfig(&ss_(t)->seg->iface, c, g, i, on, off);
}
static HRESULT WINAPI ss_objinpath(IDirectMusicSegmentState8 *t, DWORD pch, DWORD stage, DWORD buf, REFGUID g, DWORD i,
                                   REFIID r, void **o)
{
    struct segstate *ss = ss_(t);
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (stage == DMUS_PATH_SEGMENT)
        return s_qi(&ss->seg->iface, r, o);
    if (stage == DMUS_PATH_SEGMENT_TRACK) {
        IDirectMusicTrack *tr;
        HRESULT hr = s_gettrack(&ss->seg->iface, g, 0xFFFFFFFF, i, &tr);
        if (SUCCEEDED(hr)) {
            hr = IDirectMusicTrack_QueryInterface(tr, r, o);
            IDirectMusicTrack_Release(tr);
        }
        return hr;
    }
    if (stage == DMUS_PATH_SEGMENT_GRAPH && ss->seg->graph)
        return IDirectMusicGraph_QueryInterface(ss->seg->graph, r, o);
    if (ss->p && stage >= DMUS_PATH_AUDIOPATH) {
        IDirectMusicAudioPath *ap;
        HRESULT hr = IDirectMusicPerformance8_GetDefaultAudioPath(perf_iface(ss->p), &ap);
        if (FAILED(hr))
            return hr;
        hr = IDirectMusicAudioPath_GetObjectInPath(ap, pch, stage, buf, g, (WORD)i, r, o);
        IDirectMusicAudioPath_Release(ap);
        return hr;
    }
    return DMUS_E_NOT_FOUND;
}
static const IDirectMusicSegmentState8Vtbl ss_vt = {
    ss_qi, ss_addref, ss_release, ss_getrep, ss_getseg, ss_getstart, ss_getseek, ss_getstartpoint,
    ss_trackconfig, ss_objinpath,
};

HRESULT segstate_new(struct seg *s, struct perf *p, DWORD flags, struct segstate **out)
{
    *out = NULL;
    struct segstate *ss = mem_alloc(sizeof *ss);
    if (!ss)
        return E_OUTOFMEMORY;
    ss->iface.lpVtbl = (IDirectMusicSegmentState8Vtbl *)&ss_vt;
    ss->ref = 1;
    ss->seg = com_ref(s);
    ss->p = p;
    ss->flags = flags;
    ss->repeats = s->repeats;
    ss->seek = ss->pass = s->start;
    ss->stop = MT_MAX;
    ss->first = 1;
    com_add();
    IDirectMusicPerformance *pi = p ? (IDirectMusicPerformance *)perf_iface(p) : NULL;
    /* The tempo first: it applies to what the others send. The numbers go
     * on from one segment to the next. */
    DWORD vid = p ? track_ids(p, s->ntr) : 0;
    for (u32 k = 0; k < s->ntr * 2; k++) {
        const struct segtrack *from = &s->tr[k % s->ntr];
        if (same_guid(&from->clsid, &CLSID_DirectMusicTempoTrack) != (k < s->ntr))
            continue;
        if (from->flags & DMUS_TRACKCONFIG_PLAY_ENABLED || !(from->flags & 0xFFFF)) {
            struct played *to = &ss->tr[ss->ntr++];
            to->t = com_ref(from->t);
            to->vid = vid + k % s->ntr + 1;
            IDirectMusicTrack_InitPlay(to->t, (IDirectMusicSegmentState *)&ss->iface, pi, &to->data, to->vid, flags);
        }
    }
    *out = ss;
    return S_OK;
}
