/* DMIME.DLL: tool graphs (CLSID_DirectMusicGraph, IDirectMusicGraph).
 * A graph is an ordered list of tools, each taking the message types it
 * names (GetMediaTypes) on the performance channels it was inserted
 * for. StampPMsg moves a message on to the next tool that takes it.
 * The performance chains the segment's graph, its own graph and its
 * output tool (perf.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmime.h"

#define GRAPH_MAX 32

struct gtool {
    IDirectMusicTool *t;
    DWORD *pch;                         /* NULL: all channels */
    u32 npch;
    DWORD *types;                       /* NULL: all message types */
    u32 ntypes;
};

struct graph {
    IDirectMusicGraph iface;
    IDirectMusicObject obj;
    IPersistStream ps;
    LONG ref;
    CRITICAL_SECTION cs;
    DMUS_OBJECTDESC desc;
    struct gtool tools[GRAPH_MAX];
    u32 n;
};

static const IDirectMusicGraphVtbl graph_vt;
static struct graph *gr(IDirectMusicGraph *t) { return (struct graph *)t; }
static struct graph *gr_obj(IDirectMusicObject *t) { return (struct graph *)((u8 *)t - offsetof(struct graph, obj)); }
static struct graph *gr_ps(IPersistStream *t) { return (struct graph *)((u8 *)t - offsetof(struct graph, ps)); }

struct graph *graph_from(IDirectMusicGraph *g) { return g && g->lpVtbl == &graph_vt ? gr(g) : NULL; }

static int takes(const struct gtool *e, const DMUS_PMSG *m)
{
    u32 i;
    if (e->types) {
        for (i = 0; i < e->ntypes && e->types[i] != m->dwType; i++)
            ;
        if (i == e->ntypes)
            return 0;
    }
    if (e->pch && m->dwPChannel < DMUS_PCHANNEL_ALL) {
        for (i = 0; i < e->npch && e->pch[i] != m->dwPChannel; i++)
            ;
        if (i == e->npch)
            return 0;
    }
    return 1;
}

IDirectMusicTool *graph_tool(struct graph *g, u32 i, const DMUS_PMSG *m, u32 *at)
{
    IDirectMusicTool *r = NULL;
    EnterCriticalSection(&g->cs);
    for (; i < g->n; i++)
        if (takes(&g->tools[i], m)) {
            r = g->tools[i].t;
            if (at)
                *at = i;
            break;
        }
    LeaveCriticalSection(&g->cs);
    return r;
}

int graph_index(struct graph *g, IDirectMusicTool *t)
{
    int r = -1;
    EnterCriticalSection(&g->cs);
    for (u32 i = 0; i < g->n; i++)
        if (g->tools[i].t == t) {
            r = (int)i;
            break;
        }
    LeaveCriticalSection(&g->cs);
    return r;
}

static HRESULT WINAPI g_qi(IDirectMusicGraph *t, REFIID r, void **o)
{
    struct graph *g = gr(t);
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicGraph))
        *o = &g->iface;
    else if (same_guid(r, &IID_IDirectMusicObject))
        *o = &g->obj;
    else if (same_guid(r, &IID_IPersistStream) || same_guid(r, &IID_IPersist))
        *o = &g->ps;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&g->ref);
    return S_OK;
}
static ULONG WINAPI g_addref(IDirectMusicGraph *t) { return (ULONG)InterlockedIncrement(&gr(t)->ref); }
static ULONG WINAPI g_release(IDirectMusicGraph *t)
{
    struct graph *g = gr(t);
    LONG r = InterlockedDecrement(&g->ref);
    if (!r) {
        for (u32 i = 0; i < g->n; i++) {
            IDirectMusicTool_Release(g->tools[i].t);
            dm_free(g->tools[i].pch);
            dm_free(g->tools[i].types);
        }
        DeleteCriticalSection(&g->cs);
        dm_free(g);
        dm_obj_del();
    }
    return (ULONG)r;
}

/* on its own (not chained by a performance): the next tool of this
 * graph, DMUS_S_LAST_TOOL with pTool NULL after the last */
static HRESULT WINAPI g_stamp(IDirectMusicGraph *t, DMUS_PMSG *m)
{
    struct graph *g = gr(t);
    u32 from = 0;
    if (!m)
        return E_POINTER;
    if (m->pTool) {
        int i = graph_index(g, m->pTool);
        from = i < 0 ? g->n : (u32)i + 1;
        IDirectMusicTool_Release(m->pTool);
        m->pTool = NULL;
    }
    IDirectMusicTool *n = graph_tool(g, from, m, NULL);
    if (!n)
        return DMUS_S_LAST_TOOL;
    IDirectMusicTool_AddRef(n);
    m->pTool = n;
    DWORD dt = DMUS_PMSGF_TOOL_IMMEDIATE;
    IDirectMusicTool_GetMsgDeliveryType(n, &dt);
    m->dwFlags = (m->dwFlags & ~(DMUS_PMSGF_TOOL_IMMEDIATE | DMUS_PMSGF_TOOL_QUEUE | DMUS_PMSGF_TOOL_ATTIME)) | dt;
    return S_OK;
}

static HRESULT WINAPI g_insert(IDirectMusicGraph *t, IDirectMusicTool *tool, DWORD *pch, DWORD npch, LONG at)
{
    struct graph *g = gr(t);
    if (!tool)
        return E_POINTER;
    EnterCriticalSection(&g->cs);
    HRESULT hr = S_OK;
    u32 i;
    for (i = 0; i < g->n && g->tools[i].t != tool; i++)
        ;
    if (i < g->n)
        hr = DMUS_E_ALREADY_EXISTS;
    else if (g->n == GRAPH_MAX)
        hr = E_OUTOFMEMORY;
    else {
        struct gtool e = { tool, NULL, 0, NULL, 0 };
        if (pch && npch) {
            e.pch = dm_alloc(npch * sizeof(DWORD));
            if (e.pch) {
                memcpy(e.pch, pch, npch * sizeof(DWORD));
                e.npch = npch;
            }
        }
        DWORD nt = 0;
        if (SUCCEEDED(IDirectMusicTool_GetMediaTypeArraySize(tool, &nt)) && nt && nt < 256) {
            e.types = dm_alloc(nt * sizeof(DWORD));
            if (e.types && SUCCEEDED(IDirectMusicTool_GetMediaTypes(tool, &e.types, nt)))
                e.ntypes = nt;
            else {
                dm_free(e.types);
                e.types = NULL;
            }
        }
        /* a negative index counts from the end, past it appends */
        s32 pos = at < 0 ? (s32)g->n + 1 + at : at;
        if (pos < 0)
            pos = 0;
        if ((u32)pos > g->n)
            pos = (s32)g->n;
        memmove(&g->tools[pos + 1], &g->tools[pos], (g->n - (u32)pos) * sizeof e);
        g->tools[pos] = e;
        g->n++;
        IDirectMusicTool_AddRef(tool);
        IDirectMusicTool_Init(tool, t);
    }
    LeaveCriticalSection(&g->cs);
    return hr;
}

static HRESULT WINAPI g_get(IDirectMusicGraph *t, DWORD i, IDirectMusicTool **o)
{
    struct graph *g = gr(t);
    if (!o)
        return E_POINTER;
    EnterCriticalSection(&g->cs);
    HRESULT hr = DMUS_E_NOT_FOUND;
    *o = NULL;
    if (i < g->n) {
        *o = g->tools[i].t;
        IDirectMusicTool_AddRef(*o);
        hr = S_OK;
    }
    LeaveCriticalSection(&g->cs);
    return hr;
}

static HRESULT WINAPI g_remove(IDirectMusicGraph *t, IDirectMusicTool *tool)
{
    struct graph *g = gr(t);
    EnterCriticalSection(&g->cs);
    HRESULT hr = DMUS_E_NOT_FOUND;
    for (u32 i = 0; i < g->n; i++)
        if (g->tools[i].t == tool) {
            dm_free(g->tools[i].pch);
            dm_free(g->tools[i].types);
            memmove(&g->tools[i], &g->tools[i + 1], (g->n - i - 1) * sizeof g->tools[0]);
            g->n--;
            IDirectMusicTool_Release(tool);
            hr = S_OK;
            break;
        }
    LeaveCriticalSection(&g->cs);
    return hr;
}

static const IDirectMusicGraphVtbl graph_vt = { g_qi, g_addref, g_release, g_stamp, g_insert, g_get, g_remove };

/* IDirectMusicObject, IPersistStream: a graph file (DMTG) names tools by
 * class; those are not loaded yet, so a loaded graph is empty */
static HRESULT WINAPI go_qi(IDirectMusicObject *t, REFIID r, void **o) { return g_qi(&gr_obj(t)->iface, r, o); }
static ULONG WINAPI go_addref(IDirectMusicObject *t) { return g_addref(&gr_obj(t)->iface); }
static ULONG WINAPI go_release(IDirectMusicObject *t) { return g_release(&gr_obj(t)->iface); }
static HRESULT WINAPI go_getdesc(IDirectMusicObject *t, DMUS_OBJECTDESC *d)
{
    if (!d)
        return E_POINTER;
    struct graph *g = gr_obj(t);
    memcpy(d, &g->desc, sizeof *d);
    return S_OK;
}
static HRESULT WINAPI go_setdesc(IDirectMusicObject *t, DMUS_OBJECTDESC *d)
{
    if (!d)
        return E_POINTER;
    desc_copy(&gr_obj(t)->desc, d);
    return S_OK;
}
static HRESULT WINAPI go_parse(IDirectMusicObject *t, IStream *s, DMUS_OBJECTDESC *d)
{
    u8 *mem;
    u32 size;
    struct chunk c;
    if (!s || !d)
        return E_POINTER;
    HRESULT hr = stream_read_all(s, &mem, &size);
    if (FAILED(hr))
        return hr;
    memset(d, 0, sizeof *d);
    d->dwSize = sizeof *d;
    if (riff_open(mem, size, &c) && c.id == ID_RIFF && c.type == DMUS_FOURCC_TOOLGRAPH_FORM) {
        desc_from_riff(&c, d);
        d->guidClass = CLSID_DirectMusicGraph;
        d->dwValidData |= DMUS_OBJ_CLASS;
    } else
        hr = DMUS_E_INVALIDFILE;
    dm_free(mem);
    return hr;
}
static const IDirectMusicObjectVtbl gobj_vt = { go_qi, go_addref, go_release, go_getdesc, go_setdesc, go_parse };

static HRESULT WINAPI gp_qi(IPersistStream *t, REFIID r, void **o) { return g_qi(&gr_ps(t)->iface, r, o); }
static ULONG WINAPI gp_addref(IPersistStream *t) { return g_addref(&gr_ps(t)->iface); }
static ULONG WINAPI gp_release(IPersistStream *t) { return g_release(&gr_ps(t)->iface); }
static HRESULT WINAPI gp_class(IPersistStream *t, CLSID *c)
{
    if (!c)
        return E_POINTER;
    *c = CLSID_DirectMusicGraph;
    return S_OK;
}
static HRESULT WINAPI gp_dirty(IPersistStream *t) { return S_FALSE; }
static HRESULT WINAPI gp_load(IPersistStream *t, IStream *s)
{
    DMUS_OBJECTDESC d;
    HRESULT hr = go_parse(&gr_ps(t)->obj, s, &d);
    if (SUCCEEDED(hr))
        desc_copy(&gr_ps(t)->desc, &d);
    return hr;
}
static HRESULT WINAPI gp_save(IPersistStream *t, IStream *s, BOOL c) { return E_NOTIMPL; }
static HRESULT WINAPI gp_size(IPersistStream *t, ULARGE_INTEGER *n) { return E_NOTIMPL; }
static const IPersistStreamVtbl gps_vt = { gp_qi, gp_addref, gp_release, gp_class, gp_dirty, gp_load, gp_save, gp_size };

HRESULT graph_create(REFIID r, void **out)
{
    struct graph *g = dm_alloc(sizeof *g);
    if (!g)
        return E_OUTOFMEMORY;
    g->iface.lpVtbl = (IDirectMusicGraphVtbl *)&graph_vt;
    g->obj.lpVtbl = (IDirectMusicObjectVtbl *)&gobj_vt;
    g->ps.lpVtbl = (IPersistStreamVtbl *)&gps_vt;
    g->ref = 1;
    g->desc.dwSize = sizeof g->desc;
    g->desc.dwValidData = DMUS_OBJ_CLASS;
    g->desc.guidClass = CLSID_DirectMusicGraph;
    InitializeCriticalSection(&g->cs);
    dm_obj_add();
    HRESULT hr = g_qi(&g->iface, r, out);
    g_release(&g->iface);
    return hr;
}
