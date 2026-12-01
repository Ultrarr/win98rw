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
static struct seg *sg_obj(IDirectMusicObject *t) { return (struct seg *)((u8 *)t - offsetof(struct seg, obj)); }
static struct seg *sg_ps(IPersistStream *t) { return (struct seg *)((u8 *)t - offsetof(struct seg, ps)); }
struct seg *seg_from(IDirectMusicSegment *s)
{
    return s && s->lpVtbl == (const IDirectMusicSegmentVtbl *)&seg_vt ? (struct seg *)s : NULL;
}

static HRESULT WINAPI s_qi(IDirectMusicSegment8 *t, REFIID r, void **o)
{
    struct seg *s = sg(t);
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicSegment) || same_guid(r, &IID_IDirectMusicSegment2) ||
        same_guid(r, &IID_IDirectMusicSegment8))
        *o = &s->iface;
    else if (same_guid(r, &IID_IDirectMusicObject))
        *o = &s->obj;
    else if (same_guid(r, &IID_IPersistStream) || same_guid(r, &IID_IPersist))
        *o = &s->ps;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&s->ref);
    return S_OK;
}
static ULONG WINAPI s_addref(IDirectMusicSegment8 *t) { return (ULONG)InterlockedIncrement(&sg(t)->ref); }
static void s_clear(struct seg *s)
{
    for (u32 i = 0; i < s->ntr; i++)
        IDirectMusicTrack_Release(s->tr[i].t);
    s->ntr = 0;
}
static ULONG WINAPI s_release(IDirectMusicSegment8 *t)
{
    struct seg *s = sg(t);
    LONG r = InterlockedDecrement(&s->ref);
    if (!r) {
        s_clear(s);
        if (s->graph)
            IDirectMusicGraph_Release(s->graph);
        dm_free(s);
        dm_obj_del();
    }
    return (ULONG)r;
}

static HRESULT WINAPI s_getlen(IDirectMusicSegment8 *t, MUSIC_TIME *v)
{
    if (!v)
        return E_POINTER;
    *v = sg(t)->length;
    return S_OK;
}
static HRESULT WINAPI s_setlen(IDirectMusicSegment8 *t, MUSIC_TIME v)
{
    struct seg *s = sg(t);
    if (v <= s->start)
        return DMUS_E_OUT_OF_RANGE;
    s->length = v;
    return S_OK;
}
static HRESULT WINAPI s_getrep(IDirectMusicSegment8 *t, DWORD *v)
{
    if (!v)
        return E_POINTER;
    *v = sg(t)->repeats;
    return S_OK;
}
static HRESULT WINAPI s_setrep(IDirectMusicSegment8 *t, DWORD v)
{
    sg(t)->repeats = v;
    return S_OK;
}
static HRESULT WINAPI s_getres(IDirectMusicSegment8 *t, DWORD *v)
{
    if (!v)
        return E_POINTER;
    *v = sg(t)->resolution;
    return S_OK;
}
static HRESULT WINAPI s_setres(IDirectMusicSegment8 *t, DWORD v)
{
    sg(t)->resolution = v;
    return S_OK;
}

/* a track by class (GUID_NULL: any) in the groups, the i-th such */
static HRESULT WINAPI s_gettrack(IDirectMusicSegment8 *t, REFGUID cls, DWORD groups, DWORD i, IDirectMusicTrack **o)
{
    struct seg *s = sg(t);
    if (!o)
        return E_POINTER;
    *o = NULL;
    for (u32 k = 0; k < s->ntr; k++) {
        if (!(s->tr[k].group & groups))
            continue;
        if (cls && !null_guid(cls) && !same_guid(cls, &s->tr[k].clsid))
            continue;
        if (i--)
            continue;
        *o = s->tr[k].t;
        IDirectMusicTrack_AddRef(*o);
        return S_OK;
    }
    return DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI s_trackgroup(IDirectMusicSegment8 *t, IDirectMusicTrack *tr, DWORD *g)
{
    struct seg *s = sg(t);
    if (!tr || !g)
        return E_POINTER;
    for (u32 k = 0; k < s->ntr; k++)
        if (s->tr[k].t == tr) {
            *g = s->tr[k].group;
            return S_OK;
        }
    return DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI s_insert(IDirectMusicSegment8 *t, IDirectMusicTrack *tr, DWORD group)
{
    struct seg *s = sg(t);
    if (!tr)
        return E_POINTER;
    if (!group)
        return E_INVALIDARG;
    for (u32 k = 0; k < s->ntr; k++)
        if (s->tr[k].t == tr)
            return E_FAIL;
    if (s->ntr == SEG_MAX_TRACKS)
        return E_OUTOFMEMORY;
    HRESULT hr = IDirectMusicTrack_Init(tr, (IDirectMusicSegment *)&s->iface);
    if (FAILED(hr))
        return hr;
    s->tr[s->ntr].t = tr;
    s->tr[s->ntr].group = group;
    s->tr[s->ntr].flags = 0;
    memset(&s->tr[s->ntr].clsid, 0, sizeof(GUID));
    IPersist *ps;
    if (SUCCEEDED(IDirectMusicTrack_QueryInterface(tr, &IID_IPersist, (void **)&ps))) {
        IPersist_GetClassID(ps, &s->tr[s->ntr].clsid);
        IPersist_Release(ps);
    }
    IDirectMusicTrack_AddRef(tr);
    s->ntr++;
    return S_OK;
}
static HRESULT WINAPI s_remove(IDirectMusicSegment8 *t, IDirectMusicTrack *tr)
{
    struct seg *s = sg(t);
    for (u32 k = 0; k < s->ntr; k++)
        if (s->tr[k].t == tr) {
            memmove(&s->tr[k], &s->tr[k + 1], (s->ntr - k - 1) * sizeof s->tr[0]);
            s->ntr--;
            IDirectMusicTrack_Release(tr);
            return S_OK;
        }
    return S_FALSE;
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
    struct seg *s = sg(t);
    if (!g)
        return E_POINTER;
    *g = s->graph;
    if (!s->graph)
        return DMUS_E_NOT_FOUND;
    IDirectMusicGraph_AddRef(s->graph);
    return S_OK;
}
static HRESULT WINAPI s_setgraph(IDirectMusicSegment8 *t, IDirectMusicGraph *g)
{
    struct seg *s = sg(t);
    if (g)
        IDirectMusicGraph_AddRef(g);
    if (s->graph)
        IDirectMusicGraph_Release(s->graph);
    s->graph = g;
    return S_OK;
}

static HRESULT WINAPI s_addnote(IDirectMusicSegment8 *t, REFGUID g)
{
    struct seg *s = sg(t);
    if (!g)
        return E_POINTER;
    for (u32 i = 0; i < s->nntype; i++)
        if (same_guid(&s->ntype[i], g))
            return S_FALSE;
    if (s->nntype == 8)
        return E_OUTOFMEMORY;
    s->ntype[s->nntype++] = *g;
    for (u32 k = 0; k < s->ntr; k++)
        IDirectMusicTrack_AddNotificationType(s->tr[k].t, g);
    return S_OK;
}
static HRESULT WINAPI s_remnote(IDirectMusicSegment8 *t, REFGUID g)
{
    struct seg *s = sg(t);
    if (!g)
        return E_POINTER;
    for (u32 i = 0; i < s->nntype; i++)
        if (same_guid(&s->ntype[i], g)) {
            s->ntype[i] = s->ntype[--s->nntype];
            for (u32 k = 0; k < s->ntr; k++)
                IDirectMusicTrack_RemoveNotificationType(s->tr[k].t, g);
            return S_OK;
        }
    return S_FALSE;
}

static HRESULT WINAPI s_getparam(IDirectMusicSegment8 *t, REFGUID g, DWORD groups, DWORD i, MUSIC_TIME mt,
                                 MUSIC_TIME *next, void *v)
{
    struct seg *s = sg(t);
    if (!g)
        return E_POINTER;
    for (u32 k = 0; k < s->ntr; k++) {
        if (!(s->tr[k].group & groups) || IDirectMusicTrack_IsParamSupported(s->tr[k].t, g) != S_OK)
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
    int any = 0;
    if (!g)
        return E_POINTER;
    for (u32 k = 0; k < s->ntr; k++) {
        if (!(s->tr[k].group & groups) || IDirectMusicTrack_IsParamSupported(s->tr[k].t, g) != S_OK)
            continue;
        if (i != DMUS_SEG_ALLTRACKS && i--)
            continue;
        IDirectMusicTrack_SetParam(s->tr[k].t, g, mt, v);
        any = 1;
        if (i != DMUS_SEG_ALLTRACKS)
            break;
    }
    /* a segment with no band takes the downloads as done */
    if (!any && (same_guid(g, &GUID_Download) || same_guid(g, &GUID_Unload) || same_guid(g, &GUID_DownloadToAudioPath) ||
                 same_guid(g, &GUID_UnloadFromAudioPath) || same_guid(g, &GUID_StandardMIDIFile) ||
                 same_guid(g, &GUID_ConnectToDLSCollection) || same_guid(g, &GUID_Enable_Auto_Download) ||
                 same_guid(g, &GUID_Disable_Auto_Download)))
        return S_OK;
    return any ? S_OK : DMUS_E_TRACK_NOT_FOUND;
}

static struct seg *seg_new(void);
static HRESULT WINAPI s_clone(IDirectMusicSegment8 *t, MUSIC_TIME a, MUSIC_TIME b, IDirectMusicSegment **o)
{
    struct seg *s = sg(t), *n;
    if (!o)
        return E_POINTER;
    if (!(n = seg_new()))
        return E_OUTOFMEMORY;
    if (b <= a)
        b = s->length;
    n->desc = s->desc;
    n->length = b - a;
    n->repeats = s->repeats;
    n->resolution = s->resolution;
    if (s->graph) {
        n->graph = s->graph;
        IDirectMusicGraph_AddRef(n->graph);
    }
    for (u32 k = 0; k < s->ntr; k++) {
        IDirectMusicTrack *c;
        if (SUCCEEDED(IDirectMusicTrack_Clone(s->tr[k].t, a, b, &c))) {
            s_insert(&n->iface, c, s->tr[k].group);
            IDirectMusicTrack_Release(c);
        }
    }
    *o = (IDirectMusicSegment *)&n->iface;
    return S_OK;
}
static HRESULT WINAPI s_setstart(IDirectMusicSegment8 *t, MUSIC_TIME v)
{
    struct seg *s = sg(t);
    if (v < 0 || v >= s->length)
        return DMUS_E_OUT_OF_RANGE;
    s->start = v;
    return S_OK;
}
static HRESULT WINAPI s_getstart(IDirectMusicSegment8 *t, MUSIC_TIME *v)
{
    if (!v)
        return E_POINTER;
    *v = sg(t)->start;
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
        if (!(s->tr[k].group & groups) || (cls && !null_guid(cls) && !same_guid(cls, &s->tr[k].clsid)))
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
static HRESULT WINAPI s_download(IDirectMusicSegment8 *t, IUnknown *path)
{
    return s_setparam(t, &GUID_DownloadToAudioPath, 0xFFFFFFFF, DMUS_SEG_ALLTRACKS, 0, path);
}
static HRESULT WINAPI s_unload(IDirectMusicSegment8 *t, IUnknown *path)
{
    return s_setparam(t, &GUID_UnloadFromAudioPath, 0xFFFFFFFF, DMUS_SEG_ALLTRACKS, 0, path);
}

static const IDirectMusicSegment8Vtbl seg_vt = {
    s_qi, s_addref, s_release, s_getlen, s_setlen, s_getrep, s_setrep, s_getres, s_setres, s_gettrack,
    s_trackgroup, s_insert, s_remove, s_initplay, s_getgraph, s_setgraph, s_addnote, s_remnote, s_getparam,
    s_setparam, s_clone, s_setstart, s_getstart, s_setloop, s_getloop, s_pchused, s_trackconfig, s_apconfig,
    s_compose, s_download, s_unload,
};

/* ------------------------------------------------------------ loading */

static void add_own(struct seg *s, IDirectMusicTrack *t)
{
    if (t) {
        s_insert(&s->iface, t, 1);
        IDirectMusicTrack_Release(t);
    }
}

static HRESULT load_midi(struct seg *s, const u8 *mem, u32 size)
{
    struct smf f;
    HRESULT hr = smf_parse(mem, size, &f);
    if (FAILED(hr))
        return hr;
    /* the tempo track first: its tempo applies to what the others send */
    add_own(s, tempotrack_from_smf(&f));
    add_own(s, timesigtrack_from_smf(&f));
    add_own(s, seqtrack_from_smf(&f));
    add_own(s, sysextrack_from_smf(&f));
    s->length = f.length > 0 ? f.length : 1;
    smf_free(&f);
    return S_OK;
}

static void load_track(struct seg *s, const struct chunk *form, IStream *src)
{
    struct chunk c, data;
    DMUS_IO_TRACK_HEADER h;
    DMUS_IO_TRACK_EXTRAS_HEADER x = { 0, 0 };
    if (!riff_find(form, DMUS_FOURCC_TRACK_CHUNK, 0, &c))
        return;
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
        return;
    IDirectMusicTrack *t;
    if (FAILED(dm_create(&h.guidClassID, &IID_IDirectMusicTrack, (void **)&t)))
        return;                         /* a class we do not have: the segment plays without it */
    IPersistStream *ps;
    HRESULT hr = IDirectMusicTrack_QueryInterface(t, &IID_IPersistStream, (void **)&ps);
    if (SUCCEEDED(hr)) {
        IDirectMusicLoader *l = NULL;
        IDirectMusicGetLoader *gl;
        if (src && IStream_QueryInterface(src, &IID_IDirectMusicGetLoader, (void **)&gl) == S_OK) {
            IDirectMusicGetLoader_GetLoader(gl, &l);
            IDirectMusicGetLoader_Release(gl);
        }
        IStream *st;
        hr = stream_new(l, NULL, data.data - hdr, data.size + hdr, &st);
        if (SUCCEEDED(hr)) {
            hr = IPersistStream_Load(ps, st);
            IStream_Release(st);
        }
        if (l)
            IDirectMusicLoader_Release(l);
        IPersistStream_Release(ps);
    }
    if (SUCCEEDED(hr) && SUCCEEDED(s_insert(&s->iface, t, h.dwGroup ? h.dwGroup : 1)))
        s->tr[s->ntr - 1].flags = x.dwFlags;
    IDirectMusicTrack_Release(t);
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
    desc_from_riff(form, &s->desc);
    s->desc.guidClass = CLSID_DirectMusicSegment;
    s->desc.dwValidData |= DMUS_OBJ_CLASS;
    if (riff_find(form, ID_LIST, DMUS_FOURCC_TRACK_LIST, &c)) {
        struct chunk t;
        u32 pos = 0;
        while (riff_next(&c, &pos, &t))
            if (t.id == ID_RIFF && t.type == DMUS_FOURCC_TRACK_FORM)
                load_track(s, &t, src);
    }
    /* tempo tracks first, as the performance plays them */
    for (u32 k = 1; k < s->ntr; k++)
        if (same_guid(&s->tr[k].clsid, &CLSID_DirectMusicTempoTrack)) {
            u8 tmp[sizeof s->tr[0]];
            memcpy(tmp, &s->tr[k], sizeof tmp);
            memmove(&s->tr[1], &s->tr[0], k * sizeof s->tr[0]);
            memcpy(&s->tr[0], tmp, sizeof tmp);
        }
    return S_OK;
}

static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    memset(d, 0, sizeof *d);
    d->dwSize = sizeof *d;
    d->guidClass = CLSID_DirectMusicSegment;
    d->dwValidData = DMUS_OBJ_CLASS;
    if (size >= 14 && !memcmp(mem, "MThd", 4))
        return S_OK;
    if (riff_open(mem, size, &c) && c.type == DMUS_FOURCC_SEGMENT_FORM) {
        desc_from_riff(&c, d);
        d->guidClass = CLSID_DirectMusicSegment;
        d->dwValidData |= DMUS_OBJ_CLASS;
        return S_OK;
    }
    return DMUS_E_UNSUPPORTED_STREAM;
}

/* IDirectMusicObject */
static HRESULT WINAPI so_qi(IDirectMusicObject *t, REFIID r, void **o) { return s_qi(&sg_obj(t)->iface, r, o); }
static ULONG WINAPI so_addref(IDirectMusicObject *t) { return s_addref(&sg_obj(t)->iface); }
static ULONG WINAPI so_release(IDirectMusicObject *t) { return s_release(&sg_obj(t)->iface); }
static HRESULT WINAPI so_getdesc(IDirectMusicObject *t, DMUS_OBJECTDESC *d)
{
    if (!d)
        return E_POINTER;
    memcpy(d, &sg_obj(t)->desc, sizeof *d);
    return S_OK;
}
static HRESULT WINAPI so_setdesc(IDirectMusicObject *t, DMUS_OBJECTDESC *d)
{
    if (!d)
        return E_POINTER;
    desc_copy(&sg_obj(t)->desc, d);
    return S_OK;
}
static HRESULT WINAPI so_parse(IDirectMusicObject *t, IStream *s, DMUS_OBJECTDESC *d)
{
    u8 *mem;
    u32 size;
    if (!s || !d)
        return E_POINTER;
    HRESULT hr = stream_read_all(s, &mem, &size);
    if (FAILED(hr))
        return hr;
    hr = parse(mem, size, d);
    dm_free(mem);
    return hr;
}
static const IDirectMusicObjectVtbl sobj_vt = { so_qi, so_addref, so_release, so_getdesc, so_setdesc, so_parse };

/* IPersistStream */
static HRESULT WINAPI sp_qi(IPersistStream *t, REFIID r, void **o) { return s_qi(&sg_ps(t)->iface, r, o); }
static ULONG WINAPI sp_addref(IPersistStream *t) { return s_addref(&sg_ps(t)->iface); }
static ULONG WINAPI sp_release(IPersistStream *t) { return s_release(&sg_ps(t)->iface); }
static HRESULT WINAPI sp_class(IPersistStream *t, CLSID *c)
{
    if (!c)
        return E_POINTER;
    *c = CLSID_DirectMusicSegment;
    return S_OK;
}
static HRESULT WINAPI sp_dirty(IPersistStream *t) { return S_FALSE; }
static HRESULT WINAPI sp_load(IPersistStream *t, IStream *st)
{
    struct seg *s = sg_ps(t);
    u8 *mem;
    u32 size;
    struct chunk c;
    if (!st)
        return E_POINTER;
    HRESULT hr = stream_read_all(st, &mem, &size);
    if (FAILED(hr))
        return hr;
    s_clear(s);
    s->length = 1;
    s->start = s->loop_start = s->loop_end = 0;
    s->repeats = 0;
    DMUS_OBJECTDESC d;
    hr = parse(mem, size, &d);
    if (SUCCEEDED(hr)) {
        desc_copy(&s->desc, &d);
        if (!memcmp(mem, "MThd", 4))
            hr = load_midi(s, mem, size);
        else {
            riff_open(mem, size, &c);
            hr = load_dmsg(s, &c, st);
        }
    }
    dm_free(mem);
    return hr;
}
static HRESULT WINAPI sp_save(IPersistStream *t, IStream *s, BOOL c) { return E_NOTIMPL; }
static HRESULT WINAPI sp_size(IPersistStream *t, ULARGE_INTEGER *n) { return E_NOTIMPL; }
static const IPersistStreamVtbl sps_vt = { sp_qi, sp_addref, sp_release, sp_class, sp_dirty, sp_load, sp_save, sp_size };

static struct seg *seg_new(void)
{
    struct seg *s = dm_alloc(sizeof *s);
    if (!s)
        return NULL;
    s->iface.lpVtbl = (IDirectMusicSegment8Vtbl *)&seg_vt;
    s->obj.lpVtbl = (IDirectMusicObjectVtbl *)&sobj_vt;
    s->ps.lpVtbl = (IPersistStreamVtbl *)&sps_vt;
    s->ref = 1;
    s->length = 1;
    s->desc.dwSize = sizeof s->desc;
    s->desc.dwValidData = DMUS_OBJ_CLASS;
    s->desc.guidClass = CLSID_DirectMusicSegment;
    dm_obj_add();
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

static HRESULT WINAPI ss_qi(IDirectMusicSegmentState8 *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicSegmentState) ||
        same_guid(r, &IID_IDirectMusicSegmentState8)) {
        *o = t;
        InterlockedIncrement(&ss_(t)->ref);
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI ss_addref(IDirectMusicSegmentState8 *t) { return (ULONG)InterlockedIncrement(&ss_(t)->ref); }
void segstate_endplay(struct segstate *ss)
{
    for (u32 i = 0; i < ss->ntr; i++) {
        if (ss->tr[i].data)
            IDirectMusicTrack_EndPlay(ss->tr[i].t, ss->tr[i].data);
        ss->tr[i].data = NULL;
    }
}
static ULONG WINAPI ss_release(IDirectMusicSegmentState8 *t)
{
    struct segstate *ss = ss_(t);
    LONG r = InterlockedDecrement(&ss->ref);
    if (!r) {
        segstate_endplay(ss);
        for (u32 i = 0; i < ss->ntr; i++)
            IDirectMusicTrack_Release(ss->tr[i].t);
        s_release(&ss->seg->iface);
        dm_free(ss);
        dm_obj_del();
    }
    return (ULONG)r;
}
static HRESULT WINAPI ss_getrep(IDirectMusicSegmentState8 *t, DWORD *v)
{
    if (!v)
        return E_POINTER;
    *v = ss_(t)->repeats;
    return S_OK;
}
static HRESULT WINAPI ss_getseg(IDirectMusicSegmentState8 *t, IDirectMusicSegment **s)
{
    if (!s)
        return E_POINTER;
    *s = (IDirectMusicSegment *)&ss_(t)->seg->iface;
    IDirectMusicSegment_AddRef(*s);
    return S_OK;
}
static HRESULT WINAPI ss_getstart(IDirectMusicSegmentState8 *t, MUSIC_TIME *v)
{
    if (!v)
        return E_POINTER;
    *v = ss_(t)->start;
    return S_OK;
}
static HRESULT WINAPI ss_getseek(IDirectMusicSegmentState8 *t, MUSIC_TIME *v)
{
    if (!v)
        return E_POINTER;
    *v = ss_(t)->seek;
    return S_OK;
}
static HRESULT WINAPI ss_getstartpoint(IDirectMusicSegmentState8 *t, MUSIC_TIME *v)
{
    if (!v)
        return E_POINTER;
    *v = ss_(t)->seg->start;
    return S_OK;
}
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
    struct segstate *ss = dm_alloc(sizeof *ss);
    if (!ss)
        return E_OUTOFMEMORY;
    ss->iface.lpVtbl = (IDirectMusicSegmentState8Vtbl *)&ss_vt;
    ss->ref = 1;
    ss->seg = s;
    s_addref(&s->iface);
    ss->p = p;
    ss->flags = flags;
    ss->repeats = s->repeats;
    ss->seek = s->start;
    ss->stop = MT_MAX;
    ss->first = 1;
    dm_obj_add();
    IDirectMusicPerformance *pi = p ? (IDirectMusicPerformance *)perf_iface(p) : NULL;
    for (u32 k = 0; k < s->ntr; k++) {
        if (s->tr[k].flags & DMUS_TRACKCONFIG_PLAY_ENABLED || !(s->tr[k].flags & 0xFFFF)) {
            ss->tr[ss->ntr].t = s->tr[k].t;
            ss->tr[ss->ntr].group = s->tr[k].group;
            IDirectMusicTrack_AddRef(s->tr[k].t);
            IDirectMusicTrack_InitPlay(s->tr[k].t, (IDirectMusicSegmentState *)&ss->iface, pi, &ss->tr[ss->ntr].data,
                                       k + 1, flags);
            ss->ntr++;
        }
    }
    *out = ss;
    return S_OK;
}
