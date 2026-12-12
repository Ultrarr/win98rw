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

static RECT window_rect(HWND hwnd)
{
    RECT cr, screen, result = { 0, 0, 0, 0 };
    POINT o = { 0, 0 };
    if (IsWindowVisible(hwnd) && GetClientRect(hwnd, &cr) && ClientToScreen(hwnd, &o)) {
        rc_off(&cr, o.x, o.y);
        rc_set(&screen, 0, 0, disp.w, disp.h);
        rc_and(&result, &cr, &screen);
    }
    return result;
}

void clip_begin(struct clip_iter *it, struct clipper *c, const RECT *bound)
{
    it->bound = *bound;
    if (c->list) {
        it->next = (const RECT *)c->list->Buffer;
        it->left = c->list->rdh.nCount;
    } else {
        it->window = c->hwnd ? window_rect(c->hwnd) : *bound;
        it->next = &it->window;
        it->left = 1;
    }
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
    RECT bound, piece, extent = { 0, 0, 0, 0 };
    if (rect) bound = *rect;
    else rc_set(&bound, -32768, -32768, 32767, 32767);
    struct clip_iter it;
    clip_begin(&it, c, &bound);
    /* Count before writing so a short output buffer is left untouched. */
    struct clip_iter scan = it;
    DWORD n = 0;
    while (clip_next(&scan, &piece)) {
        if (!n) extent = piece;
        else rc_union(&extent, &extent, &piece);
        n++;
    }
    DWORD need = sizeof(RGNDATAHEADER) + n * sizeof(RECT);
    if (!rgn || *size < need) {
        *size = need;
        return rgn ? DDERR_REGIONTOOSMALL : DD_OK;
    }
    rgn->rdh.dwSize = sizeof(RGNDATAHEADER);
    rgn->rdh.iType = RDH_RECTANGLES;
    rgn->rdh.nCount = n;
    rgn->rdh.nRgnSize = n * sizeof(RECT);
    rgn->rdh.rcBound = extent;
    RECT *out = (RECT *)rgn->Buffer;
    while (clip_next(&it, &piece))
        *out++ = piece;
    *size = need;
    if (!rect) {
        c->fetched = 1;
        if (c->hwnd)
            c->last_window = it.window;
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
    *changed = !c->fetched;
    if (c->fetched && c->hwnd) {
        RECT r = window_rect(c->hwnd);
        *changed = memcmp(&r, &c->last_window, sizeof r) != 0;
    }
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
    RGNDATA *copy = NULL;
    if (rgn) {
        if (rgn->rdh.nCount > (0xFFFFFFFFu - sizeof(RGNDATAHEADER)) / sizeof(RECT))
            return DDERR_INVALIDPARAMS;
        DWORD n = sizeof(RGNDATAHEADER) + rgn->rdh.nCount * sizeof(RECT);
        copy = HeapAlloc(GetProcessHeap(), 0, n);
        if (!copy)
            return DDERR_OUTOFMEMORY;
        memcpy(copy, rgn, n);
        copy->rdh.dwSize = sizeof(RGNDATAHEADER);
    }
    if (c->list)
        HeapFree(GetProcessHeap(), 0, c->list);
    c->list = copy;
    c->fetched = 0;
    return DD_OK;
}

static HRESULT WINAPI c_SetHWnd(void *This, DWORD flags, HWND h)
{
    DD_LOCK();
    struct clipper *c = C(This);
    if (h && !IsWindow(h))
        return DDERR_INVALIDPARAMS;
    if (c->hwnd != h)
        c->fetched = 0;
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
