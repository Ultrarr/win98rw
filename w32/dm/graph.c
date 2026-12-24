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
    LONG ref;
    struct dmobj o;
    CRITICAL_SECTION cs;
    struct gtool tools[GRAPH_MAX];
    u32 n;
};

static const IDirectMusicGraphVtbl graph_vt;
static struct graph *gr(IDirectMusicGraph *t) { return (struct graph *)t; }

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

IDirectMusicTool *graph_tool(struct graph *g, u32 i, const DMUS_PMSG *m)
{
    HOLD(&g->cs);
    for (; i < g->n; i++)
        if (takes(&g->tools[i], m))
            return g->tools[i].t;
    return NULL;
}

int graph_index(struct graph *g, IDirectMusicTool *t)
{
    HOLD(&g->cs);
    for (u32 i = 0; i < g->n; i++)
        if (g->tools[i].t == t)
            return (int)i;
    return -1;
}

static void tool_drop(struct gtool *e)
{
    IDirectMusicTool_Release(e->t);
    mem_free(e->pch);
    mem_free(e->types);
}

static const struct com_if g_ifs[] = {
    { &IID_IDirectMusicGraph, 0 }, DMOBJ_IFS(struct graph, o), { NULL, 0 },
};
static void g_end(struct graph *g)
{
    for (u32 i = 0; i < g->n; i++)
        tool_drop(&g->tools[i]);
    DeleteCriticalSection(&g->cs);
}
COM_OBJECT(g, IDirectMusicGraph, struct graph)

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
    IDirectMusicTool *n = graph_tool(g, from, m);
    if (!n)
        return DMUS_S_LAST_TOOL;
    IDirectMusicTool_AddRef(n);
    m->pTool = n;
    DWORD dt = DMUS_PMSGF_TOOL_IMMEDIATE;
    IDirectMusicTool_GetMsgDeliveryType(n, &dt);
    m->dwFlags = (m->dwFlags & ~TOOL_FLAGS) | dt;
    return S_OK;
}

static HRESULT WINAPI g_insert(IDirectMusicGraph *t, IDirectMusicTool *tool, DWORD *pch, DWORD npch, LONG at)
{
    struct graph *g = gr(t);
    if (!tool)
        return E_POINTER;
    HOLD(&g->cs);
    if (graph_index(g, tool) >= 0)
        return DMUS_E_ALREADY_EXISTS;
    if (g->n == GRAPH_MAX)
        return E_OUTOFMEMORY;
    struct gtool e = { tool, NULL, 0, NULL, 0 };
    if (pch && npch) {
        e.pch = mem_alloc(npch * sizeof(DWORD));
        if (e.pch) {
            memcpy(e.pch, pch, npch * sizeof(DWORD));
            e.npch = npch;
        }
    }
    DWORD nt = 0;
    if (SUCCEEDED(IDirectMusicTool_GetMediaTypeArraySize(tool, &nt)) && nt && nt < 256) {
        e.types = mem_alloc(nt * sizeof(DWORD));
        if (e.types && SUCCEEDED(IDirectMusicTool_GetMediaTypes(tool, &e.types, nt)))
            e.ntypes = nt;
        else {
            mem_free(e.types);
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
    return S_OK;
}

static HRESULT WINAPI g_get(IDirectMusicGraph *t, DWORD i, IDirectMusicTool **o)
{
    struct graph *g = gr(t);
    if (!o)
        return E_POINTER;
    HOLD(&g->cs);
    *o = i < g->n ? com_ref(g->tools[i].t) : NULL;
    return *o ? S_OK : DMUS_E_NOT_FOUND;
}

static HRESULT WINAPI g_remove(IDirectMusicGraph *t, IDirectMusicTool *tool)
{
    struct graph *g = gr(t);
    HOLD(&g->cs);
    int i = graph_index(g, tool);
    if (i < 0)
        return DMUS_E_NOT_FOUND;
    struct gtool e = g->tools[i];
    memmove(&g->tools[i], &g->tools[i + 1], (g->n - (u32)i - 1) * sizeof e);
    g->n--;
    tool_drop(&e);
    return S_OK;
}

static const IDirectMusicGraphVtbl graph_vt = { g_qi, g_addref, g_release, g_stamp, g_insert, g_get, g_remove };

/* a graph file (DMTG) names tools by class; those are not loaded yet, so
 * a loaded graph is empty */
static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    if (!riff_open(mem, size, &c) || c.type != DMUS_FOURCC_TOOLGRAPH_FORM)
        return DMUS_E_INVALIDFILE;
    desc_from_riff(&c, d);
    return S_OK;
}
static HRESULT load(void *of, u8 **mem, u32 size, IStream *s)
{
    return parse(*mem, size, &((struct graph *)of)->o.desc);
}
static const struct dmobj_kind graph_kind = { &CLSID_DirectMusicGraph, 0, parse, load };

HRESULT graph_create(REFIID r, void **out)
{
    struct graph *g = mem_alloc(sizeof *g);
    if (!g)
        return E_OUTOFMEMORY;
    g->iface.lpVtbl = (IDirectMusicGraphVtbl *)&graph_vt;
    dmobj_init(&g->o, g, &graph_kind);
    g->ref = 1;
    InitializeCriticalSection(&g->cs);
    com_add();
    HRESULT hr = g_qi(&g->iface, r, out);
    g_release(&g->iface);
    return hr;
}
