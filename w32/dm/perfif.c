/* IDirectMusicPerformance8 on the performance of perf.c, and the two faces
 * it shows to others: the graph, which stamps through the whole chain, and
 * the output tool.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "perf.h"
#include "pitch.h"

static const IDirectMusicPerformance8Vtbl perf_vt;
IDirectMusicPerformance8 *perf_iface(struct perf *p) { return &p->iface; }

struct perf *perf_from(IUnknown *u)
{
    if (!u)
        return NULL;
    if (u->lpVtbl == (void *)&perf_vt)
        return (struct perf *)u;
    if (u->lpVtbl == (void *)&path_vt)
        return ((struct apath *)u)->p;
    return NULL;
}

static HRESULT WINAPI p_closedown(IDirectMusicPerformance8 *t);
static const struct com_if p_ifs[] = {
    { &IID_IDirectMusicPerformance, 0 }, { &IID_IDirectMusicPerformance2, 0 }, { &IID_IDirectMusicPerformance8, 0 },
    { &IID_IDirectMusicGraph, offsetof(struct perf, graph) }, { &IID_IDirectMusicTool, offsetof(struct perf, tool) },
    { NULL, 0 },
};
static void p_end(struct perf *p)
{
    p_closedown(&p->iface);
    DeleteCriticalSection(&p->cs);
}
COM_OBJECT(p, IDirectMusicPerformance8, struct perf)

static HRESULT start(struct perf *p, IDirectMusic **pdm, IDirectSound *ds, HWND hwnd)
{
    if (p->inited)
        return DMUS_E_ALREADY_INITED;
    HRESULT hr;
    if (pdm && *pdm)
        hr = IDirectMusic_QueryInterface(*pdm, &IID_IDirectMusic8, (void **)&p->dm);
    else
        hr = dm_create(&CLSID_DirectMusic, &IID_IDirectMusic8, (void **)&p->dm);
    if (FAILED(hr))
        return hr;
    if (pdm && !*pdm)
        *pdm = com_ref(p->dm);
    p->ds = com_ref(ds);
    IDirectMusic8_SetDirectSound(p->dm, ds, hwnd);
    IDirectMusic8_GetMasterClock(p->dm, NULL, &p->clock);
    p->ntm = 0;
    tpt_add(p, 0, perf_now(p), 120.0);
    p->wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    p->thread = CreateThread(NULL, 0, perf_thread, p, 0, &p->tid);
    if (p->thread)
        SetThreadPriority(p->thread, THREAD_PRIORITY_HIGHEST);
    p->inited = 1;
    return S_OK;
}

static HRESULT WINAPI p_init(IDirectMusicPerformance8 *t, IDirectMusic **pdm, LPDIRECTSOUND ds, HWND h)
{
    struct perf *p = pf(t);
    HOLD(&p->cs);
    return start(p, pdm, ds, h);
}

static HRESULT WINAPI p_addport(IDirectMusicPerformance8 *t, IDirectMusicPort *port);
static HRESULT play(struct perf *p, IDirectMusicSegment *sg, DWORD flags, __int64 when, struct apath *path,
                    IUnknown *from, IDirectMusicSegmentState **out)
{
    struct seg *s = seg_from(sg);
    if (out)
        *out = NULL;
    if (!sg)
        return E_POINTER;
    if (!s)
        return E_INVALIDARG;
    if (!p->inited)
        return DMUS_E_NO_MASTER_CLOCK;
    HOLD(&p->cs);
    if (!p->nports && FAILED(p_addport(&p->iface, NULL)))   /* DirectX 6 programs that skip AddPort */
        return DMUS_E_NO_AUDIOPATH;
    MUSIC_TIME q = rt2mt(p, queue_time(p)), at;
    if (!when)
        at = q;
    else if (flags & DMUS_SEGF_REFTIME)
        at = rt2mt(p, when);
    else
        at = (MUSIC_TIME)when;
    if (at < q)
        at = q;
    if (flags & DMUS_SEGF_DEFAULT)
        flags |= s->resolution & (DMUS_SEGF_MEASURE | DMUS_SEGF_BEAT | DMUS_SEGF_GRID | DMUS_SEGF_SEGMENTEND);
    int prim = !(flags & DMUS_SEGF_SECONDARY);
    if (prim && (flags & DMUS_SEGF_QUEUE)) {
        for (struct segstate *o = p->states; o; o = o->next)
            if (o->primary && !o->done && ss_end(o) > at)
                at = ss_end(o);
    } else if (flags & DMUS_SEGF_SEGMENTEND) {
        struct segstate *o = ss_primary(p, at);
        if (o && ss_end(o) != MT_MAX)
            at = ss_end(o);
    } else
        at = time_resolve(p, at, flags);
    struct segstate *ss;
    HRESULT hr = segstate_new(s, p, flags, &ss);
    if (FAILED(hr))
        return hr;
    ss->start = at;
    ss->played = at;
    ss->primary = (u8)prim;
    ss->path = path;
    if (p->autodl)
        IDirectMusicSegment8_SetParam(&s->iface, &GUID_Download, 0xFFFFFFFF, DMUS_SEG_ALLTRACKS, 0,
                                      (IUnknown *)&p->iface);
    /* a new primary segment takes over from the one playing; one played
     * in place of another (PlaySegmentEx pFrom) ends that one */
    for (struct segstate *o = p->states; o; o = o->next) {
        int replace = prim && o->primary && !(flags & DMUS_SEGF_QUEUE);
        if (from && ((IUnknown *)&o->iface == from || (IUnknown *)&o->seg->iface == from))
            replace = 1;
        if (replace)
            stop_state(p, o, at);
    }
    struct segstate **pp = &p->states;
    while (*pp)
        pp = &(*pp)->next;
    *pp = ss;
    if (out)
        *out = com_ref(ss);
    SetEvent(p->wake);
    return S_OK;
}

static HRESULT WINAPI p_play(IDirectMusicPerformance8 *t, IDirectMusicSegment *s, DWORD f, __int64 when,
                             IDirectMusicSegmentState **out)
{
    return play(pf(t), s, f, when, NULL, NULL, out);
}

static HRESULT stop(struct perf *p, struct seg *s, IDirectMusicSegmentState *st, MUSIC_TIME mt, DWORD flags)
{
    if (!p->inited)
        return S_OK;
    HOLD(&p->cs);
    MUSIC_TIME q = rt2mt(p, queue_time(p));
    MUSIC_TIME at = mt > q ? time_resolve(p, mt, flags) : time_resolve(p, q, flags);
    for (struct segstate *o = p->states; o; o = o->next) {
        if (st && (IDirectMusicSegmentState *)&o->iface != st)
            continue;
        if (s && o->seg != s)
            continue;
        stop_state(p, o, at);
    }
    return S_OK;
}

static HRESULT WINAPI p_stop(IDirectMusicPerformance8 *t, IDirectMusicSegment *s, IDirectMusicSegmentState *st,
                             MUSIC_TIME mt, DWORD flags)
{
    if (s && !seg_from(s))
        return S_OK;
    return stop(pf(t), seg_from(s), st, mt, flags);
}

static HRESULT WINAPI p_getss(IDirectMusicPerformance8 *t, IDirectMusicSegmentState **o, MUSIC_TIME mt)
{
    struct perf *p = pf(t);
    if (!o)
        return E_POINTER;
    HOLD(&p->cs);
    struct segstate *ss = ss_primary(p, mt);
    *o = com_ref(ss);
    return ss ? S_OK : DMUS_E_NOT_FOUND;
}

static HRESULT WINAPI p_setprep(IDirectMusicPerformance8 *t, DWORD ms)
{
    pf(t)->prepare_ms = ms < 100 ? 100 : ms > 10000 ? 10000 : ms;
    return S_OK;
}
COM_GET(p_getprep, IDirectMusicPerformance8, DWORD, pf(t)->prepare_ms)
static HRESULT WINAPI p_setbump(IDirectMusicPerformance8 *t, DWORD ms)
{
    pf(t)->bumper_ms = ms > 1000 ? 1000 : ms;
    return S_OK;
}
COM_GET(p_getbump, IDirectMusicPerformance8, DWORD, pf(t)->bumper_ms)

static HRESULT WINAPI p_send(IDirectMusicPerformance8 *t, DMUS_PMSG *m)
{
    struct perf *p = pf(t);
    if (!m)
        return E_POINTER;
    HOLD(&p->cs);
    return pm_send(p, m);
}

static HRESULT WINAPI p_m2r(IDirectMusicPerformance8 *t, MUSIC_TIME mt, REFERENCE_TIME *rt)
{
    struct perf *p = pf(t);
    if (!rt)
        return E_POINTER;
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    HOLD(&p->cs);
    *rt = mt2rt(p, mt);
    return S_OK;
}
static HRESULT WINAPI p_r2m(IDirectMusicPerformance8 *t, REFERENCE_TIME rt, MUSIC_TIME *mt)
{
    struct perf *p = pf(t);
    if (!mt)
        return E_POINTER;
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    HOLD(&p->cs);
    *mt = rt2mt(p, rt);
    return S_OK;
}

static HRESULT WINAPI p_isplaying(IDirectMusicPerformance8 *t, IDirectMusicSegment *s, IDirectMusicSegmentState *st)
{
    struct perf *p = pf(t);
    if (!s && !st)
        return E_POINTER;
    if (!p->inited)
        return S_FALSE;
    HRESULT hr = S_FALSE;
    HOLD(&p->cs);
    MUSIC_TIME mn = rt2mt(p, perf_now(p));
    for (struct segstate *o = p->states; o; o = o->next) {
        if ((st && (IDirectMusicSegmentState *)&o->iface != st) || (s && (IDirectMusicSegment *)&o->seg->iface != s))
            continue;
        if (!o->done || mn < o->end)
            hr = S_OK;
    }
    return hr;
}

static HRESULT WINAPI p_gettime(IDirectMusicPerformance8 *t, REFERENCE_TIME *rt, MUSIC_TIME *mt)
{
    struct perf *p = pf(t);
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    HOLD(&p->cs);
    REFERENCE_TIME n = perf_now(p);
    if (rt)
        *rt = n;
    if (mt)
        *mt = rt2mt(p, n);
    return S_OK;
}

static HRESULT WINAPI p_alloc(IDirectMusicPerformance8 *t, ULONG cb, DMUS_PMSG **o)
{
    if (!o)
        return E_POINTER;
    if (cb < sizeof(DMUS_PMSG) || cb > 0x100000)
        return E_INVALIDARG;
    *o = pm_alloc(cb);
    return *o ? S_OK : E_OUTOFMEMORY;
}
static HRESULT WINAPI p_free(IDirectMusicPerformance8 *t, DMUS_PMSG *m)
{
    struct perf *p = pf(t);
    if (!m)
        return E_POINTER;
    struct pm *h = pm_of(m);
    if (h->magic == PM_QUEUED)
        return DMUS_E_CANNOT_FREE;
    if (h->magic != PM_MAGIC)
        return E_INVALIDARG;
    pm_free(p, m);
    return S_OK;
}

static HRESULT WINAPI p_getgraph(IDirectMusicPerformance8 *t, IDirectMusicGraph **g)
{
    if (!g)
        return E_POINTER;
    *g = com_ref(pf(t)->ugraph);
    return *g ? S_OK : DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI p_setgraph(IDirectMusicPerformance8 *t, IDirectMusicGraph *g)
{
    struct perf *p = pf(t);
    HOLD(&p->cs);
    com_set(&p->ugraph, g);
    return S_OK;
}

static HRESULT WINAPI p_sethandle(IDirectMusicPerformance8 *t, HANDLE h, REFERENCE_TIME keep)
{
    struct perf *p = pf(t);
    p->notify = h;
    p->notify_keep = keep ? keep : 20000000;
    return S_OK;
}
static HRESULT WINAPI p_getnote(IDirectMusicPerformance8 *t, DMUS_NOTIFICATION_PMSG **o)
{
    struct perf *p = pf(t);
    if (!o)
        return E_POINTER;
    HOLD(&p->cs);
    struct pm *h = note_take(p);
    *o = h ? (DMUS_NOTIFICATION_PMSG *)msg_of(h) : NULL;
    return h ? S_OK : S_FALSE;
}
static HRESULT WINAPI p_addnote(IDirectMusicPerformance8 *t, REFGUID g)
{
    struct perf *p = pf(t);
    if (!g)
        return E_POINTER;
    HOLD(&p->cs);
    return gset_add(&p->ntypes, g);
}
static HRESULT WINAPI p_remnote(IDirectMusicPerformance8 *t, REFGUID g)
{
    struct perf *p = pf(t);
    if (!g)
        return E_POINTER;
    HOLD(&p->cs);
    return gset_del(&p->ntypes, g) ? S_OK : S_FALSE;
}

/* ------------------------------------------------------------ ports and channels */

static int port_index(struct perf *p, IDirectMusicPort *port)
{
    for (u32 i = 0; i < p->nports; i++)
        if (p->ports[i].port == port)
            return (int)i;
    return -1;
}

static HRESULT add_port(struct perf *p, IDirectMusicPort *port)
{
    if (port_index(p, port) >= 0)
        return S_FALSE;
    if (p->nports == MAX_PORTS)
        return E_OUTOFMEMORY;
    struct pport *pp = &p->ports[p->nports];
    DMUS_BUFFERDESC bd;
    memset(&bd, 0, sizeof bd);
    bd.dwSize = sizeof bd;
    bd.cbBuffer = 4096;
    HRESULT hr = IDirectMusic8_CreateMusicBuffer(p->dm, &bd, &pp->buf, NULL);
    if (FAILED(hr))
        return hr;
    pp->port = com_ref(port);
    IDirectMusicPort_GetLatencyClock(port, &pp->lat);
    pp->groups = 1;
    IDirectMusicPort_GetNumChannelGroups(port, &pp->groups);
    IDirectMusicPort_Activate(port, TRUE);
    p->nports++;
    p->applied_vol = 0x7FFFFFFF;        /* send the volume again */
    apply_volume(p);
    return S_OK;
}

static int map_grow(struct perf *p, u32 n)
{
    if (n <= p->nmap)
        return 1;
    n = (n + 15) & ~15u;
    struct pmap *m = mem_grow(p->map, n * sizeof *m);
    if (!m)
        return 0;
    p->map = m;
    p->nmap = n;
    return 1;
}

static HRESULT assign(struct perf *p, DWORD pch, IDirectMusicPort *port, DWORD group, DWORD mch)
{
    int i = port_index(p, port);
    if (i < 0)
        return E_INVALIDARG;
    if (pch >= 0x10000 || mch > 15 || !group)
        return E_INVALIDARG;
    if (!map_grow(p, pch + 1))
        return E_OUTOFMEMORY;
    p->map[pch].used = 1;
    p->map[pch].port = (u8)i;
    p->map[pch].group = group;
    p->map[pch].mch = (u8)mch;
    return S_OK;
}

static HRESULT default_port(struct perf *p, DWORD groups)
{
    if (p->defport) {
        DWORD have = 1;
        IDirectMusicPort_GetNumChannelGroups(p->defport, &have);
        if (groups > have)
            IDirectMusicPort_SetNumChannelGroups(p->defport, groups);
        int i = port_index(p, p->defport);
        if (i >= 0)
            IDirectMusicPort_GetNumChannelGroups(p->defport, &p->ports[i].groups);
        return S_OK;
    }
    DMUS_PORTPARAMS8 pp;
    memset(&pp, 0, sizeof pp);
    pp.dwSize = sizeof pp;
    pp.dwValidParams = DMUS_PORTPARAMS_CHANNELGROUPS;
    pp.dwChannelGroups = groups;
    if (p->aparams.dwValidData & DMUS_AUDIOPARAMS_VOICES) {
        pp.dwValidParams |= DMUS_PORTPARAMS_VOICES;
        pp.dwVoices = p->aparams.dwVoices;
    }
    if (p->aparams.dwValidData & DMUS_AUDIOPARAMS_SAMPLERATE) {
        pp.dwValidParams |= DMUS_PORTPARAMS_SAMPLERATE;
        pp.dwSampleRate = p->aparams.dwSampleRate;
    }
    GUID g;
    memset(&g, 0, sizeof g);
    if (p->aparams.dwValidData & DMUS_AUDIOPARAMS_DEFAULTSYNTH)
        g = p->aparams.clsidDefaultSynth;
    HRESULT hr = IDirectMusic8_CreatePort(p->dm, &g, &pp, &p->defport, NULL);
    if (FAILED(hr))
        return hr;
    hr = add_port(p, p->defport);
    return FAILED(hr) ? hr : S_OK;
}

static HRESULT WINAPI p_addport(IDirectMusicPerformance8 *t, IDirectMusicPort *port)
{
    struct perf *p = pf(t);
    if (!p->inited)
        return DMUS_E_NOT_INIT;
    HOLD(&p->cs);
    HRESULT hr;
    if (!port) {
        hr = default_port(p, 1);
        if (SUCCEEDED(hr)) {
            for (u32 c = 0; c < 16; c++)
                assign(p, c, p->defport, 1, c);
            if (p->next_pch < 16)
                p->next_pch = 16;
        }
    } else
        hr = add_port(p, port);
    return hr;
}

static void port_drop(struct pport *pp)
{
    com_drop(pp->buf);
    com_drop(pp->lat);
    com_drop(pp->port);
}

static HRESULT WINAPI p_remport(IDirectMusicPerformance8 *t, IDirectMusicPort *port)
{
    struct perf *p = pf(t);
    HOLD(&p->cs);
    int i = port_index(p, port);
    if (i < 0)
        return E_INVALIDARG;
    struct pport *pp = &p->ports[i];
    port_flush(pp);
    port_drop(pp);
    for (u32 k = 0; k < p->nmap; k++)
        if (p->map[k].used && p->map[k].port == i)
            p->map[k].used = 0;
        else if (p->map[k].used && p->map[k].port > i)
            p->map[k].port--;
    memmove(pp, pp + 1, (p->nports - (u32)i - 1) * sizeof *pp);
    p->nports--;
    if (port == p->defport)
        com_set(&p->defport, NULL);
    return S_OK;
}

static HRESULT WINAPI p_assignblock(IDirectMusicPerformance8 *t, DWORD block, IDirectMusicPort *port, DWORD group)
{
    struct perf *p = pf(t);
    if (!port)
        return E_POINTER;
    HOLD(&p->cs);
    HRESULT hr = S_OK;
    for (u32 c = 0; c < 16 && SUCCEEDED(hr); c++)
        hr = assign(p, block * 16 + c, port, group, c);
    return hr;
}
static HRESULT WINAPI p_assign(IDirectMusicPerformance8 *t, DWORD pch, IDirectMusicPort *port, DWORD group, DWORD mch)
{
    struct perf *p = pf(t);
    if (!port)
        return E_POINTER;
    HOLD(&p->cs);
    return assign(p, pch, port, group, mch);
}
static HRESULT WINAPI p_pchinfo(IDirectMusicPerformance8 *t, DWORD pch, IDirectMusicPort **port, DWORD *group,
                                DWORD *mch)
{
    struct perf *p = pf(t);
    HOLD(&p->cs);
    struct pmap *m = pmap(p, pch);
    if (m) {
        if (port)
            *port = com_ref(p->ports[m->port].port);
        if (group)
            *group = m->group;
        if (mch)
            *mch = m->mch;
    }
    return m ? S_OK : E_INVALIDARG;
}

static HRESULT WINAPI p_download(IDirectMusicPerformance8 *t, IDirectMusicInstrument *ins, DWORD pch,
                                 IDirectMusicDownloadedInstrument **di, DMUS_NOTERANGE *r, DWORD nr,
                                 IDirectMusicPort **port, DWORD *group, DWORD *mch)
{
    if (!ins || !di)
        return E_POINTER;
    IDirectMusicPort *pt;
    DWORD g, c;
    if (p_pchinfo(t, pch, &pt, &g, &c) != S_OK)
        return E_INVALIDARG;
    HRESULT hr = IDirectMusicPort_DownloadInstrument(pt, ins, di, r, nr);
    if (SUCCEEDED(hr)) {
        if (port)
            *port = com_ref(pt);
        if (group)
            *group = g;
        if (mch)
            *mch = c;
    }
    IDirectMusicPort_Release(pt);
    return hr;
}

/* The music from mt on is made again: a program changed what the tracks
 * read, chords or commands. */
static HRESULT WINAPI p_invalidate(IDirectMusicPerformance8 *t, MUSIC_TIME mt, DWORD f)
{
    struct perf *p = pf(t);
    HOLD(&p->cs);
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    MUSIC_TIME q = rt2mt(p, queue_time(p));
    if (mt < q)
        mt = q;
    mt = time_resolve(p, mt, f);
    for (struct segstate *s = p->states; s; s = s->next)
        rewind_state(p, s, mt);
    SetEvent(p->wake);
    return S_OK;
}

static HRESULT WINAPI p_getparam(IDirectMusicPerformance8 *t, REFGUID g, DWORD groups, DWORD i, MUSIC_TIME mt,
                                 MUSIC_TIME *next, void *v)
{
    struct perf *p = pf(t);
    if (!g || !v)
        return E_POINTER;
    HOLD(&p->cs);
    struct segstate *ss = p->ntm ? ss_primary(p, mt) : NULL;
    HRESULT hr = DMUS_E_NOT_FOUND;
    if (ss)
        hr = IDirectMusicSegment8_GetParam(&ss->seg->iface, g, groups, i, mt - ss_origin(ss), next, v);
    return hr;
}
static HRESULT WINAPI p_setparam(IDirectMusicPerformance8 *t, REFGUID g, DWORD groups, DWORD i, MUSIC_TIME mt, void *v)
{
    struct perf *p = pf(t);
    if (!g)
        return E_POINTER;
    HOLD(&p->cs);
    struct segstate *ss = p->ntm ? ss_primary(p, mt) : NULL;
    HRESULT hr = DMUS_E_NOT_FOUND;
    if (ss)
        hr = IDirectMusicSegment8_SetParam(&ss->seg->iface, g, groups, i, mt - (ss->played - ss->seek), v);
    return hr;
}

static HRESULT WINAPI p_getglobal(IDirectMusicPerformance8 *t, REFGUID g, void *v, DWORD n)
{
    struct perf *p = pf(t);
    if (!g || !v)
        return E_POINTER;
    if (same_guid(g, &GUID_PerfMasterTempo) && n >= sizeof(float))
        *(float *)v = p->master_tempo;
    else if (same_guid(g, &GUID_PerfMasterVolume) && n >= sizeof(LONG))
        *(LONG *)v = p->master_vol;
    else if (same_guid(g, &GUID_PerfMasterGrooveLevel) && n >= 1)
        *(char *)v = p->groove;
    else if (same_guid(g, &GUID_PerfAutoDownload) && n >= sizeof(BOOL))
        *(BOOL *)v = p->autodl;
    else {
        EnterCriticalSection(&p->cs);
        struct gparam *e;
        for (e = p->gparams; e && !same_guid(&e->g, g); e = e->next)
            ;
        if (e)
            memcpy(v, e->data, n < e->size ? n : e->size);
        LeaveCriticalSection(&p->cs);
        return e ? S_OK : E_INVALIDARG;
    }
    return S_OK;
}
static HRESULT WINAPI p_setglobal(IDirectMusicPerformance8 *t, REFGUID g, void *v, DWORD n)
{
    struct perf *p = pf(t);
    if (!g || !v)
        return E_POINTER;
    HOLD(&p->cs);
    HRESULT hr = S_OK;
    if (same_guid(g, &GUID_PerfMasterTempo) && n >= sizeof(float)) {
        if (p->ntm)
            master_tempo_set(p, *(float *)v);
        else
            p->master_tempo = *(float *)v;
    } else if (same_guid(g, &GUID_PerfMasterVolume) && n >= sizeof(LONG)) {
        LONG x = *(LONG *)v;
        p->master_vol = x < DMUS_VOLUME_MIN ? DMUS_VOLUME_MIN : x > DMUS_VOLUME_MAX ? DMUS_VOLUME_MAX : x;
        apply_volume(p);
    } else if (same_guid(g, &GUID_PerfMasterGrooveLevel) && n >= 1)
        p->groove = *(char *)v;
    else if (same_guid(g, &GUID_PerfAutoDownload) && n >= sizeof(BOOL))
        p->autodl = *(BOOL *)v;
    else if (n > 4096)
        hr = E_INVALIDARG;
    else {
        struct gparam **pp = &p->gparams;
        while (*pp && !same_guid(&(*pp)->g, g))
            pp = &(*pp)->next;
        struct gparam *e = mem_alloc(sizeof *e + n);
        if (!e)
            hr = E_OUTOFMEMORY;
        else {
            e->g = *g;
            e->size = n;
            memcpy(e->data, v, n);
            if (*pp) {
                e->next = (*pp)->next;
                mem_free(*pp);
            }
            *pp = e;
        }
    }
    return hr;
}

static HRESULT WINAPI p_getlatency(IDirectMusicPerformance8 *t, REFERENCE_TIME *rt)
{
    struct perf *p = pf(t);
    if (!rt)
        return E_POINTER;
    HOLD(&p->cs);
    *rt = latency(p);
    return S_OK;
}
static HRESULT WINAPI p_getqueue(IDirectMusicPerformance8 *t, REFERENCE_TIME *rt)
{
    struct perf *p = pf(t);
    if (!rt)
        return E_POINTER;
    HOLD(&p->cs);
    *rt = queue_time(p);
    return S_OK;
}
static HRESULT WINAPI p_adjust(IDirectMusicPerformance8 *t, REFERENCE_TIME d)
{
    struct perf *p = pf(t);
    HOLD(&p->cs);
    for (u32 i = 0; i < p->ntm; i++)
        p->tm[i].rt += d;
    return S_OK;
}

static HRESULT WINAPI p_closedown(IDirectMusicPerformance8 *t)
{
    struct perf *p = pf(t);
    if (!p->inited)
        return S_OK;
    p->quit = 1;
    if (p->thread) {
        SetEvent(p->wake);
        WaitForSingleObject(p->thread, 5000);
        CloseHandle(p->thread);
        p->thread = NULL;
    }
    EnterCriticalSection(&p->cs);
    struct pm *h;
    while ((h = q_take(&p->queue)) || (h = q_take(&p->imm)) || (h = note_take(p)))
        pm_free(p, msg_of(h));
    /* the ports hear the end of every note */
    for (u32 c = 0; c < p->nmap; c++)
        if (p->map[c].used) {
            out_short1(p, &p->map[c], 0, 0xB0, 123, 0);
            out_short1(p, &p->map[c], 0, 0xB0, 120, 0);
        }
    port_flush_all(p);
    while (p->states) {
        struct segstate *s = p->states;
        p->states = s->next;
        segstate_endplay(s);
        s->done = 1;
        s->p = NULL;
        IDirectMusicSegmentState8_Release(&s->iface);
    }
    for (struct apath *a = p->paths; a; a = a->next)
        a->p = NULL;
    p->paths = NULL;
    struct apath *dp = p->defpath;
    p->defpath = NULL;
    for (u32 i = 0; i < p->nports; i++)
        port_drop(&p->ports[i]);
    p->nports = 0;
    if (p->defport) {
        IDirectMusicPort_Activate(p->defport, FALSE);
        com_set(&p->defport, NULL);
    }
    mem_free(p->map);
    p->map = NULL;
    p->nmap = 0;
    while (p->gparams) {
        struct gparam *e = p->gparams;
        p->gparams = e->next;
        mem_free(e);
    }
    com_set(&p->ugraph, NULL);
    com_set(&p->clock, NULL);
    com_set(&p->ds, NULL);
    com_set(&p->dm, NULL);
    if (p->wake)
        CloseHandle(p->wake);
    p->wake = NULL;
    p->ntm = 0;
    p->inited = 0;
    p->quit = 0;
    LeaveCriticalSection(&p->cs);
    if (dp)
        IDirectMusicAudioPath_Release(&dp->iface);
    return S_OK;
}

static HRESULT WINAPI p_resolved(IDirectMusicPerformance8 *t, REFERENCE_TIME rt, REFERENCE_TIME *out, DWORD f)
{
    struct perf *p = pf(t);
    if (!out)
        return E_POINTER;
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    HOLD(&p->cs);
    REFERENCE_TIME lo = 0;
    if (f & DMUS_TIME_RESOLVE_AFTERPREPARETIME)
        lo = perf_now(p) + (REFERENCE_TIME)p->prepare_ms * 10000;
    else if (f & DMUS_TIME_RESOLVE_AFTERQUEUETIME)
        lo = queue_time(p);
    else if (f & DMUS_TIME_RESOLVE_AFTERLATENCYTIME)
        lo = latency(p);
    if (rt < lo)
        rt = lo;
    MUSIC_TIME mt = rt2mt(p, rt);
    struct segstate *o = (f & DMUS_TIME_RESOLVE_SEGMENTEND) ? ss_primary(p, mt) : NULL;
    if (o && ss_end(o) != MT_MAX)
        mt = ss_end(o);
    else
        mt = time_resolve(p, mt, f);
    *out = mt2rt(p, mt);
    return S_OK;
}

static HRESULT WINAPI p_midi2music(IDirectMusicPerformance8 *t, BYTE v, DMUS_CHORD_KEY *c, BYTE mode, BYTE lvl, WORD *o)
{
    if (!c || !o)
        return E_POINTER;
    struct pitch_chord k = chord_pitch(c, lvl);
    switch (pitch_from_midi(&k, mode, v, o)) {
    case PITCH_OK:
        return S_OK;
    case PITCH_UP:
        return DMUS_S_UP_OCTAVE;
    case PITCH_DOWN:
        return DMUS_S_DOWN_OCTAVE;
    case PITCH_NONE:
        return DMUS_E_CANNOT_CONVERT;
    default:
        return E_INVALIDARG;
    }
}
static HRESULT WINAPI p_music2midi(IDirectMusicPerformance8 *t, WORD v, DMUS_CHORD_KEY *c, BYTE mode, BYTE lvl, BYTE *o)
{
    int midi;
    if (!c || !o)
        return E_POINTER;
    struct pitch_chord k = chord_pitch(c, lvl);
    enum pitch_result r = pitch_to_midi(&k, mode, v, &midi);
    if (r == PITCH_BAD)
        return E_INVALIDARG;
    if (r == PITCH_NONE)
        return DMUS_S_OVER_CHORD;
    *o = (BYTE)midi;
    return r == PITCH_UP ? DMUS_S_UP_OCTAVE : r == PITCH_DOWN ? DMUS_S_DOWN_OCTAVE : S_OK;
}

/* the lengths of a beat and of a grid; 0: not a time signature */
static int beat_len(const DMUS_TIMESIGNATURE *ts, MUSIC_TIME *beat, MUSIC_TIME *grid)
{
    if (!ts->bBeat || !ts->bBeatsPerMeasure || !ts->wGridsPerBeat)
        return 0;
    *beat = DMUS_PPQ * 4 / ts->bBeat;
    *grid = *beat / ts->wGridsPerBeat ? *beat / ts->wGridsPerBeat : 1;
    return 1;
}

static HRESULT WINAPI p_time2rhythm(IDirectMusicPerformance8 *t, MUSIC_TIME mt, DMUS_TIMESIGNATURE *ts, WORD *meas,
                                    BYTE *beat, BYTE *grid, short *off)
{
    if (!ts || !meas || !beat || !grid || !off)
        return E_POINTER;
    MUSIC_TIME bl, gl;
    if (!beat_len(ts, &bl, &gl))
        return E_INVALIDARG;
    MUSIC_TIME ml = bl * ts->bBeatsPerMeasure, r = mt - ts->mtTime;
    if (r < 0)
        r = 0;
    *meas = (WORD)(r / ml);
    r %= ml;
    *beat = (BYTE)(r / bl);
    r %= bl;
    *grid = (BYTE)(r / gl);
    *off = (short)(r % gl);
    return S_OK;
}
static HRESULT WINAPI p_rhythm2time(IDirectMusicPerformance8 *t, WORD meas, BYTE beat, BYTE grid, short off,
                                    DMUS_TIMESIGNATURE *ts, MUSIC_TIME *mt)
{
    if (!ts || !mt)
        return E_POINTER;
    MUSIC_TIME bl, gl;
    if (!beat_len(ts, &bl, &gl))
        return E_INVALIDARG;
    *mt = ts->mtTime + meas * bl * ts->bBeatsPerMeasure + beat * bl + grid * gl + off;
    return S_OK;
}

/* ------------------------------------------------------------ DirectX 8 */

static HRESULT WINAPI p_stdpath(IDirectMusicPerformance8 *t, DWORD type, DWORD pchs, BOOL act,
                                IDirectMusicAudioPath **out);
static HRESULT WINAPI p_setdefpath(IDirectMusicPerformance8 *t, IDirectMusicAudioPath *a);

static HRESULT WINAPI p_initaudio(IDirectMusicPerformance8 *t, IDirectMusic **pdm, IDirectSound **pds, HWND hwnd,
                                  DWORD type, DWORD pchs, DWORD flags, DMUS_AUDIOPARAMS *ap)
{
    struct perf *p = pf(t);
    if (p->inited)
        return DMUS_E_ALREADY_INITED;
    if (ap) {
        u32 n = ap->dwSize && ap->dwSize < sizeof p->aparams ? ap->dwSize : sizeof p->aparams;
        memcpy(&p->aparams, ap, n);
    }
    /* asked for a DirectSound and given none: ours, which the caller
     * gets a reference to */
    IDirectSound *ds = pds ? *pds : NULL;
    int made = 0;
    if (pds && !ds) {
        ds = dm_new_dsound(hwnd);
        made = ds != NULL;
    }
    EnterCriticalSection(&p->cs);
    HRESULT hr = start(p, pdm, ds, hwnd);
    LeaveCriticalSection(&p->cs);
    if (made) {
        if (SUCCEEDED(hr))
            *pds = ds;
        else
            IDirectSound_Release(ds);
    }
    if (FAILED(hr))
        return hr;
    if (type) {
        IDirectMusicAudioPath *a;
        hr = p_stdpath(t, type, pchs ? pchs : 16, TRUE, &a);
        if (FAILED(hr))
            return hr;
        p_setdefpath(t, a);
        IDirectMusicAudioPath_Release(a);
    }
    return S_OK;
}

static HRESULT WINAPI p_playex(IDirectMusicPerformance8 *t, IUnknown *src, WCHAR *name, IUnknown *tr, DWORD flags,
                               __int64 when, IDirectMusicSegmentState **out, IUnknown *from, IUnknown *path)
{
    struct perf *p = pf(t);
    IDirectMusicSegment *s;
    if (!src)
        return E_POINTER;
    if (FAILED(IUnknown_QueryInterface(src, &IID_IDirectMusicSegment, (void **)&s)))
        return E_INVALIDARG;
    struct apath *a = path && path->lpVtbl == (void *)&path_vt ? (struct apath *)path : NULL;
    if (!a && !(flags & DMUS_SEGF_USE_AUDIOPATH))
        a = p->defpath;
    HRESULT hr = play(p, s, flags, when, a, from, out);
    IDirectMusicSegment_Release(s);
    return hr;
}

static HRESULT WINAPI p_stopex(IDirectMusicPerformance8 *t, IUnknown *obj, __int64 when, DWORD flags)
{
    struct perf *p = pf(t);
    MUSIC_TIME mt = 0;
    if (when) {
        EnterCriticalSection(&p->cs);
        mt = (flags & DMUS_SEGF_REFTIME) && p->ntm ? rt2mt(p, when) : (MUSIC_TIME)when;
        LeaveCriticalSection(&p->cs);
    }
    if (!obj)
        return stop(p, NULL, NULL, mt, flags);
    IDirectMusicSegment *s;
    IDirectMusicSegmentState *ss;
    if (SUCCEEDED(IUnknown_QueryInterface(obj, &IID_IDirectMusicSegmentState, (void **)&ss))) {
        HRESULT hr = stop(p, NULL, ss, mt, flags);
        IDirectMusicSegmentState_Release(ss);
        return hr;
    }
    if (SUCCEEDED(IUnknown_QueryInterface(obj, &IID_IDirectMusicSegment, (void **)&s))) {
        HRESULT hr = seg_from(s) ? stop(p, seg_from(s), NULL, mt, flags) : S_OK;
        IDirectMusicSegment_Release(s);
        return hr;
    }
    if (obj->lpVtbl == (void *)&path_vt) {
        struct apath *a = (struct apath *)obj;
        EnterCriticalSection(&p->cs);
        for (struct segstate *o = p->states; o; o = o->next)
            if (o->path == a || (!o->path && a == p->defpath))
                stop(p, NULL, (IDirectMusicSegmentState *)&o->iface, mt, flags);
        LeaveCriticalSection(&p->cs);
        return S_OK;
    }
    return E_INVALIDARG;
}

static HRESULT WINAPI p_clone(IDirectMusicPerformance8 *t, DMUS_PMSG *src, DMUS_PMSG **out)
{
    struct perf *p = pf(t);
    if (!src || !out)
        return E_POINTER;
    DMUS_PMSG *m = pm_alloc(src->dwSize);
    if (!m)
        return E_OUTOFMEMORY;
    memcpy(m, src, src->dwSize);
    pm_of(m)->ss = pm_of(src)->ss;
    pm_of(m)->tagged = pm_of(src)->tagged;
    if (!ours_tool(p, m->pTool))
        com_ref(m->pTool);
    if (m->pGraph != &p->graph)
        com_ref(m->pGraph);
    com_ref(m->punkUser);
    *out = m;
    return S_OK;
}

static HRESULT WINAPI p_mkpath(IDirectMusicPerformance8 *t, IUnknown *cfg, BOOL act, IDirectMusicAudioPath **out)
{
    /* audiopath configurations are not read yet: a standard stereo path */
    return p_stdpath(t, DMUS_APATH_DYNAMIC_STEREO, 64, act, out);
}

static HRESULT WINAPI p_stdpath(IDirectMusicPerformance8 *t, DWORD type, DWORD pchs, BOOL act,
                                IDirectMusicAudioPath **out)
{
    struct perf *p = pf(t);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!p->inited)
        return DMUS_E_NOT_INIT;
    if (type != DMUS_APATH_SHARED_STEREOPLUSREVERB && type != DMUS_APATH_DYNAMIC_3D &&
        type != DMUS_APATH_DYNAMIC_MONO && type != DMUS_APATH_DYNAMIC_STEREO)
        return E_INVALIDARG;
    if (!pchs)
        pchs = 1;
    EnterCriticalSection(&p->cs);
    u32 blocks = (pchs + 15) / 16, base = (p->next_pch + 15) & ~15u;
    DWORD have = 0;
    if (p->defport)
        IDirectMusicPort_GetNumChannelGroups(p->defport, &have);
    HRESULT hr = default_port(p, have + blocks);
    struct apath *a = NULL;
    if (SUCCEEDED(hr)) {
        int i = port_index(p, p->defport);
        DWORD groups = i >= 0 ? p->ports[i].groups : 1;
        for (u32 b = 0; b < blocks; b++)
            for (u32 c = 0; c < 16; c++)
                assign(p, base + b * 16 + c, p->defport, (have + b) % groups + 1, c);
        p->next_pch = base + blocks * 16;
        a = path_new(p, pchs);
        if (!a)
            hr = E_OUTOFMEMORY;
        else {
            a->base = base;
            a->active = (u8)(act != FALSE);
        }
    }
    LeaveCriticalSection(&p->cs);
    if (a)
        *out = &a->iface;
    return hr;
}

static HRESULT WINAPI p_setdefpath(IDirectMusicPerformance8 *t, IDirectMusicAudioPath *ap)
{
    struct perf *p = pf(t);
    struct apath *a = ap && ap->lpVtbl == &path_vt ? (struct apath *)ap : NULL;
    if (ap && (!a || a->p != p))
        return E_INVALIDARG;
    HOLD(&p->cs);
    com_set(&p->defpath, a);
    apply_volume(p);
    return S_OK;
}
static HRESULT WINAPI p_getdefpath(IDirectMusicPerformance8 *t, IDirectMusicAudioPath **out)
{
    struct perf *p = pf(t);
    if (!out)
        return E_POINTER;
    HOLD(&p->cs);
    *out = com_ref(p->defpath);
    return *out ? S_OK : DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI p_getparamex(IDirectMusicPerformance8 *t, REFGUID g, DWORD tid, DWORD groups, DWORD i,
                                   MUSIC_TIME mt, MUSIC_TIME *next, void *v)
{
    return p_getparam(t, g, groups, i, mt, next, v);
}

static const IDirectMusicPerformance8Vtbl perf_vt = {
    p_qi, p_addref, p_release, p_init, p_play, p_stop, p_getss, p_setprep, p_getprep, p_setbump, p_getbump,
    p_send, p_m2r, p_r2m, p_isplaying, p_gettime, p_alloc, p_free, p_getgraph, p_setgraph, p_sethandle,
    p_getnote, p_addnote, p_remnote, p_addport, p_remport, p_assignblock, p_assign, p_pchinfo, p_download,
    p_invalidate, p_getparam, p_setparam, p_getglobal, p_setglobal, p_getlatency, p_getqueue, p_adjust,
    p_closedown, p_resolved, p_midi2music, p_music2midi, p_time2rhythm, p_rhythm2time, p_initaudio, p_playex,
    p_stopex, p_clone, p_mkpath, p_stdpath, p_setdefpath, p_getdefpath, p_getparamex,
};

/* ------------------------------------------------------------ the graph and output tool faces */

COM_FACE(pg, IDirectMusicGraph, p, struct perf, graph)
static HRESULT WINAPI pg_stamp(IDirectMusicGraph *t, DMUS_PMSG *m)
{
    struct perf *p = OBJ(struct perf, graph, t);
    if (!m)
        return E_POINTER;
    HOLD(&p->cs);
    return pm_stamp(p, m);
}
HRESULT ugraph(struct perf *p)
{
    return p->ugraph ? S_OK : graph_create(&IID_IDirectMusicGraph, (void **)&p->ugraph);
}
static HRESULT WINAPI pg_insert(IDirectMusicGraph *t, IDirectMusicTool *tool, DWORD *pch, DWORD n, LONG at)
{
    struct perf *p = OBJ(struct perf, graph, t);
    HRESULT hr = ugraph(p);
    return FAILED(hr) ? hr : IDirectMusicGraph_InsertTool(p->ugraph, tool, pch, n, at);
}
static HRESULT WINAPI pg_get(IDirectMusicGraph *t, DWORD i, IDirectMusicTool **o)
{
    struct perf *p = OBJ(struct perf, graph, t);
    if (!p->ugraph) {
        if (o)
            *o = NULL;
        return DMUS_E_NOT_FOUND;
    }
    return IDirectMusicGraph_GetTool(p->ugraph, i, o);
}
static HRESULT WINAPI pg_remove(IDirectMusicGraph *t, IDirectMusicTool *tool)
{
    struct perf *p = OBJ(struct perf, graph, t);
    return p->ugraph ? IDirectMusicGraph_RemoveTool(p->ugraph, tool) : DMUS_E_NOT_FOUND;
}
static const IDirectMusicGraphVtbl pgraph_vt = { pg_qi, pg_addref, pg_release, pg_stamp, pg_insert, pg_get, pg_remove };

COM_FACE(pt, IDirectMusicTool, p, struct perf, tool)
static HRESULT WINAPI pt_init(IDirectMusicTool *t, IDirectMusicGraph *g) { return S_OK; }
COM_GET(pt_type, IDirectMusicTool, DWORD, DMUS_PMSGF_TOOL_QUEUE)
COM_GET(pt_ntypes, IDirectMusicTool, DWORD, 0)
static HRESULT WINAPI pt_types(IDirectMusicTool *t, DWORD **a, DWORD n) { return E_NOTIMPL; }
static HRESULT WINAPI pt_process(IDirectMusicTool *t, IDirectMusicPerformance *perf, DMUS_PMSG *m)
{
    struct perf *p = OBJ(struct perf, tool, t);
    if (!m)
        return E_POINTER;
    HOLD(&p->cs);
    HRESULT hr = out_process(p, m);
    port_flush_all(p);
    return hr;
}
static HRESULT WINAPI pt_flush(IDirectMusicTool *t, IDirectMusicPerformance *perf, DMUS_PMSG *m, REFERENCE_TIME rt)
{
    return DMUS_S_FREE;
}
static const IDirectMusicToolVtbl ptool_vt = {
    pt_qi, pt_addref, pt_release, pt_init, pt_type, pt_ntypes, pt_types, pt_process, pt_flush,
};

HRESULT perf_create(REFIID r, void **out)
{
    struct perf *p = mem_alloc(sizeof *p);
    if (!p)
        return E_OUTOFMEMORY;
    p->iface.lpVtbl = (IDirectMusicPerformance8Vtbl *)&perf_vt;
    p->graph.lpVtbl = (IDirectMusicGraphVtbl *)&pgraph_vt;
    p->tool.lpVtbl = (IDirectMusicToolVtbl *)&ptool_vt;
    p->ref = 1;
    p->master_tempo = 1.0f;
    p->prepare_ms = 1000;
    p->bumper_ms = 50;
    p->applied_vol = 0x7FFFFFFF;
    InitializeCriticalSection(&p->cs);
    com_add();
    HRESULT hr = p_qi(&p->iface, r, out);
    p_release(&p->iface);
    return hr;
}
