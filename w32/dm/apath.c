/* The audiopaths of a performance: a range of its channels and a volume.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "perf.h"

static struct apath *ap_(IDirectMusicAudioPath *t) { return (struct apath *)t; }
static const struct com_if a_ifs[] = { { &IID_IDirectMusicAudioPath, 0 }, { NULL, 0 } };
static void a_end(struct apath *a)
{
    struct perf *p = a->p;
    if (!p)
        return;
    HOLD(&p->cs);
    for (struct apath **pp = &p->paths; *pp; pp = &(*pp)->next)
        if (*pp == a) {
            *pp = a->next;
            break;
        }
    for (struct segstate *s = p->states; s; s = s->next)
        if (s->path == a)
            s->path = NULL;
}
COM_OBJECT(a, IDirectMusicAudioPath, struct apath)

static HRESULT WINAPI a_object(IDirectMusicAudioPath *t, DWORD pch, DWORD stage, DWORD buf, REFGUID g, DWORD i,
                               REFIID r, void **o)
{
    struct apath *a = ap_(t);
    struct perf *p = a->p;
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (!p)
        return DMUS_E_NOT_FOUND;
    switch (stage) {
    case DMUS_PATH_AUDIOPATH:
        return a_qi(t, r, o);
    case DMUS_PATH_PERFORMANCE:
        return IDirectMusicPerformance8_QueryInterface(&p->iface, r, o);
    case DMUS_PATH_PERFORMANCE_GRAPH:
    case DMUS_PATH_AUDIOPATH_GRAPH: {
        EnterCriticalSection(&p->cs);
        HRESULT hr = ugraph(p);
        if (SUCCEEDED(hr))
            hr = IDirectMusicGraph_QueryInterface(p->ugraph, r, o);
        LeaveCriticalSection(&p->cs);
        return hr;
    }
    case DMUS_PATH_PORT: {
        EnterCriticalSection(&p->cs);
        struct pmap *m = pch == DMUS_PCHANNEL_ALL ? NULL : pmap(p, a->base + pch);
        IDirectMusicPort *pt = m ? p->ports[m->port].port : p->defport ? p->defport : p->nports ? p->ports[0].port : NULL;
        HRESULT hr = pt ? IDirectMusicPort_QueryInterface(pt, r, o) : DMUS_E_NOT_FOUND;
        LeaveCriticalSection(&p->cs);
        return hr;
    }
    }
    return DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI a_activate(IDirectMusicAudioPath *t, BOOL on)
{
    struct apath *a = ap_(t);
    if (a->active == (on != FALSE))
        return S_FALSE;
    a->active = (u8)(on != FALSE);
    return S_OK;
}
static HRESULT WINAPI a_volume(IDirectMusicAudioPath *t, LONG v, DWORD ms)
{
    struct apath *a = ap_(t);
    struct perf *p = a->p;
    if (v < DMUS_VOLUME_MIN || v > 0)
        return E_INVALIDARG;
    if (!p)
        return DMUS_E_NOT_INIT;
    HOLD(&p->cs);
    if (ms) {
        a->vol_from = a->vol;
        a->vol_to = v;
        a->ramp_at = perf_now(p);
        a->ramp_len = (REFERENCE_TIME)ms * 10000;
        a->ramping = 1;
    } else {
        a->vol = v;
        a->ramping = 0;
        apply_volume(p);
    }
    return S_OK;
}
static HRESULT WINAPI a_convert(IDirectMusicAudioPath *t, DWORD in, DWORD *out)
{
    struct apath *a = ap_(t);
    if (!out)
        return E_POINTER;
    *out = in < a->count ? a->base + in : in;
    return S_OK;
}
/* (void *): older mingw-w64 headers declare the index of the audiopath's
   GetObjectInPath as a WORD, newer ones (and the SDK) as a DWORD. */
const IDirectMusicAudioPathVtbl path_vt = { a_qi, a_addref, a_release, (void *)a_object, a_activate, a_volume, a_convert };

struct apath *path_new(struct perf *p, DWORD pchs)
{
    struct apath *a = mem_alloc(sizeof *a);
    if (!a)
        return NULL;
    a->iface.lpVtbl = (IDirectMusicAudioPathVtbl *)&path_vt;
    a->ref = 1;
    a->p = p;
    a->count = pchs;
    a->next = p->paths;
    p->paths = a;
    com_add();
    return a;
}
