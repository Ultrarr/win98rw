/* DDRAW.DLL for win98rw: clippers (IDirectDrawClipper). A clipper holds a
 * list of rectangles in screen coordinates, or follows a window: then the
 * window: then the visible part of the window's client area on the screen,
 * without the parts other windows cover. Plain copies to the primary of a
 * windowed program go through GDI (surface.c), which clips the same way.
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

/* The window's visible client area in screen coordinates, as GDI clips
 * the window's DC: other windows above it and the screen edges are left
 * out, as on Windows 98. Kept in c->vis; returns the rectangle count. */
static DWORD window_vis(struct clipper *c)
{
    HWND hwnd = c->hwnd;
    DWORD n = 0;
    POINT o = { 0, 0 };
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd) || !ClientToScreen(hwnd, &o))
        goto done;
    HDC dc = GetDC(hwnd);
    if (!dc)
        goto done;
    HRGN rgn = CreateRectRgn(0, 0, 0, 0), screen = CreateRectRgn(0, 0, disp.w, disp.h);
    if (rgn && screen && GetRandomRgn(dc, rgn, SYSRGN) == 1) {
        /* Windows 9x gives the region relative to the DC's origin */
        OffsetRgn(rgn, o.x, o.y);
        CombineRgn(rgn, rgn, screen, RGN_AND);
        DWORD size = GetRegionData(rgn, 0, NULL);
        DWORD want = size > sizeof(RGNDATAHEADER) ? (size - sizeof(RGNDATAHEADER)) / sizeof(RECT) : 0;
        if (want > c->vis_cap) {
            RGNDATA *bigger = HeapAlloc(GetProcessHeap(), 0, sizeof(RGNDATAHEADER) + want * sizeof(RECT));
            if (bigger) {
                if (c->vis)
                    HeapFree(GetProcessHeap(), 0, c->vis);
                c->vis = bigger;
                c->vis_cap = want;
            }
        }
        if (c->vis && want <= c->vis_cap && GetRegionData(rgn, size, c->vis)) {
            n = c->vis->rdh.nCount;
            /* top to bottom, then left to right, as Windows 98 lists them */
            RECT *r = (RECT *)c->vis->Buffer;
            for (DWORD i = 1; i < n; i++) {
                RECT k = r[i];
                DWORD j = i;
                for (; j && (r[j - 1].top > k.top || (r[j - 1].top == k.top && r[j - 1].left > k.left)); j--)
                    r[j] = r[j - 1];
                r[j] = k;
            }
        }
    }
    if (rgn) DeleteObject(rgn);
    if (screen) DeleteObject(screen);
    ReleaseDC(hwnd, dc);
done:
    if (c->vis)
        c->vis->rdh.nCount = n;
    return n;
}

void clip_begin(struct clip_iter *it, struct clipper *c, const RECT *bound)
{
    it->bound = *bound;
    if (c->list) {
        it->next = (const RECT *)c->list->Buffer;
        it->left = c->list->rdh.nCount;
    } else if (c->hwnd) {
        it->left = window_vis(c);
        it->next = it->left ? (const RECT *)c->vis->Buffer : NULL;
    } else {
        it->whole = *bound;
        it->next = &it->whole;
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
        if (c->vis)
            HeapFree(GetProcessHeap(), 0, c->vis);
        c->iface.lpVtbl = NULL;
        HeapFree(GetProcessHeap(), 0, c);
    }
    return r;
}

/* As on Windows 98 SE: the size needed and rcBound always describe the
 * whole list. With a rectangle only the pieces inside it are written and
 * *size is left as the caller gave it. */
static HRESULT WINAPI c_GetClipList(void *This, RECT *rect, RGNDATA *rgn, DWORD *size)
{
    DD_LOCK();
    struct clipper *c = C(This);
    if (!size)
        return DDERR_INVALIDPARAMS;
    if (!c->hwnd && !c->list)
        return DDERR_NOCLIPLIST;
    RECT all, piece, extent = { 0, 0, 0, 0 };
    rc_set(&all, -32768, -32768, 32767, 32767);
    struct clip_iter it;
    clip_begin(&it, c, &all);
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
    if (rect)
        it.bound = *rect;
    RECT *out = (RECT *)rgn->Buffer;
    DWORD got = 0;
    while (clip_next(&it, &piece))
        out[got++] = piece;
    rgn->rdh.dwSize = sizeof(RGNDATAHEADER);
    rgn->rdh.iType = RDH_RECTANGLES;
    rgn->rdh.nCount = got;
    rgn->rdh.nRgnSize = got * sizeof(RECT);
    rgn->rdh.rcBound = extent;
    if (!rect)
        *size = need;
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

/* Windows 98 SE answers TRUE for a window's clipper and for a list,
 * before and after GetClipList, so programs always fetch a new list. */
static HRESULT WINAPI c_IsClipListChanged(void *This, WINBOOL *changed)
{
    DD_LOCK();
    if (!changed)
        return DDERR_INVALIDPARAMS;
    *changed = TRUE;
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
