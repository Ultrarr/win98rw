/* DDRAW.DLL for win98rw: clippers (IDirectDrawClipper). A clipper holds a
 * list of rectangles in screen coordinates, or follows a window: then the
 * window's client area on the screen. Blits to the primary of a windowed
 * program go through GDI instead (surface.c), which also leaves out the
 * parts other windows cover.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dd.h"

static const void *const clip_vt[9];

struct clipper *clip_from(IDirectDrawClipper *c)
{
    if (!c || c->lpVtbl != (void *)clip_vt)
        return NULL;
    return CONTAINING_RECORD(c, struct clipper, iface);
}

static struct clipper *C(void *This) { return CONTAINING_RECORD(This, struct clipper, iface); }

int clip_rects(struct clipper *c, const RECT *bound, RECT *out, int max)
{
    int n = 0;
    if (c->list) {
        const RECT *r = (const RECT *)c->list->Buffer;
        for (DWORD i = 0; i < c->list->rdh.nCount && n < max; i++)
            if (rc_and(&out[n], &r[i], bound))
                n++;
        return n;
    }
    if (c->hwnd) {
        RECT cr, scr;
        POINT o = { 0, 0 };
        if (!IsWindowVisible(c->hwnd) || !GetClientRect(c->hwnd, &cr) || !ClientToScreen(c->hwnd, &o))
            return 0;
        rc_off(&cr, o.x, o.y);
        rc_set(&scr, 0, 0, disp.w, disp.h);
        if (!rc_and(&cr, &cr, &scr) || !rc_and(&out[0], &cr, bound))
            return 0;
        return 1;
    }
    out[0] = *bound;
    return max > 0;
}

/* a checksum of the current list, to tell a change of it */
static DWORD clip_sum(struct clipper *c)
{
    RECT all, r[64];
    rc_set(&all, -32768, -32768, 32767, 32767);
    int n = clip_rects(c, &all, r, 64);
    DWORD h = 2166136261u ^ (DWORD)n;
    const BYTE *b = (const BYTE *)r;
    for (unsigned i = 0; i < (unsigned)n * sizeof(RECT); i++)
        h = (h ^ b[i]) * 16777619u;
    return h;
}

static HRESULT WINAPI c_QueryInterface(void *This, REFIID riid, void **out)
{
    DD_LOCK();
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(riid, &IID_IUnknown) && !IsEqualGUID(riid, &IID_IDirectDrawClipper))
        return E_NOINTERFACE;
    C(This)->ref++;
    *out = This;
    return S_OK;
}

static ULONG WINAPI c_AddRef(void *This)
{
    DD_LOCK();
    return (ULONG)++C(This)->ref;
}

static ULONG WINAPI c_Release(void *This)
{
    DD_LOCK();
    struct clipper *c = C(This);
    if (c->ref <= 0)
        return 0;
    ULONG r = (ULONG)--c->ref;
    if (!r) {
        if (c->list)
            HeapFree(GetProcessHeap(), 0, c->list);
        c->iface.lpVtbl = NULL;
        HeapFree(GetProcessHeap(), 0, c);
    }
    return r;
}

static HRESULT WINAPI c_GetClipList(void *This, RECT *rect, RGNDATA *rgn, DWORD *size)
{
    DD_LOCK();
    struct clipper *c = C(This);
    if (!size)
        return DDERR_INVALIDPARAMS;
    if (!c->hwnd && !c->list)
        return DDERR_NOCLIPLIST;
    RECT bound, rects[64];
    if (rect) bound = *rect;
    else rc_set(&bound, -32768, -32768, 32767, 32767);
    int n = clip_rects(c, &bound, rects, 64);
    DWORD need = sizeof(RGNDATAHEADER) + (DWORD)n * sizeof(RECT);
    if (!rgn) {
        *size = need;
        return DD_OK;
    }
    if (*size < need) {
        *size = need;
        return DDERR_REGIONTOOSMALL;
    }
    rgn->rdh.dwSize = sizeof(RGNDATAHEADER);
    rgn->rdh.iType = RDH_RECTANGLES;
    rgn->rdh.nCount = (DWORD)n;
    rgn->rdh.nRgnSize = (DWORD)n * sizeof(RECT);
    rc_set(&rgn->rdh.rcBound, 0, 0, 0, 0);
    for (int i = 0; i < n; i++) {
        if (!i) rgn->rdh.rcBound = rects[0];
        else rc_union(&rgn->rdh.rcBound, &rgn->rdh.rcBound, &rects[i]);
    }
    memcpy(rgn->Buffer, rects, (unsigned)n * sizeof(RECT));
    *size = need;
    if (!rect) {
        c->fetched = 1;
        c->sum = clip_sum(c);
    }
    return DD_OK;
}

static HRESULT WINAPI c_GetHWnd(void *This, HWND *h)
{
    DD_LOCK();
    if (!h)
        return DDERR_INVALIDPARAMS;
    *h = C(This)->hwnd;
    return DD_OK;
}

static HRESULT WINAPI c_Initialize(void *This, IDirectDraw *dd, DWORD flags)
{
    DD_LOCK();
    struct clipper *c = C(This);
    if (flags)
        return DDERR_INVALIDPARAMS;
    if (c->initialized)
        return DDERR_ALREADYINITIALIZED;
    c->initialized = 1;
    return DD_OK;
}

static HRESULT WINAPI c_IsClipListChanged(void *This, WINBOOL *changed)
{
    DD_LOCK();
    struct clipper *c = C(This);
    if (!changed)
        return DDERR_INVALIDPARAMS;
    /* the window moved, was shown or hidden, or the list was set since the
     * last GetClipList (programs that keep a copy of the list ask this) */
    *changed = !c->fetched || clip_sum(c) != c->sum;
    return DD_OK;
}

static HRESULT WINAPI c_SetClipList(void *This, RGNDATA *rgn, DWORD flags)
{
    DD_LOCK();
    struct clipper *c = C(This);
    if (flags)
        return DDERR_INVALIDPARAMS;
    if (c->hwnd)
        return DDERR_CLIPPERISUSINGHWND;
    if (c->list) {
        HeapFree(GetProcessHeap(), 0, c->list);
        c->list = NULL;
    }
    if (!rgn)
        return DD_OK;
    DWORD n = sizeof(RGNDATAHEADER) + rgn->rdh.nCount * sizeof(RECT);
    c->list = HeapAlloc(GetProcessHeap(), 0, n);
    if (!c->list)
        return DDERR_OUTOFMEMORY;
    memcpy(c->list, rgn, n);
    c->list->rdh.dwSize = sizeof(RGNDATAHEADER);
    return DD_OK;
}

static HRESULT WINAPI c_SetHWnd(void *This, DWORD flags, HWND h)
{
    DD_LOCK();
    struct clipper *c = C(This);
    if (h && !IsWindow(h))
        return DDERR_INVALIDPARAMS;
    c->hwnd = h;
    if (h && c->list) {
        HeapFree(GetProcessHeap(), 0, c->list);
        c->list = NULL;
    }
    return DD_OK;
}

static const void *const clip_vt[9] = { c_QueryInterface, c_AddRef, c_Release, c_GetClipList, c_GetHWnd,
                                         c_Initialize, c_IsClipListChanged, c_SetClipList, c_SetHWnd };

HRESULT clip_create(DWORD flags, IDirectDrawClipper **out, int init)
{
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (flags)
        return DDERR_INVALIDPARAMS;
    struct clipper *c = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *c);
    if (!c)
        return DDERR_OUTOFMEMORY;
    c->iface.lpVtbl = (void *)clip_vt;
    c->ref = 1;
    c->initialized = init;
    *out = &c->iface;
    return DD_OK;
}
