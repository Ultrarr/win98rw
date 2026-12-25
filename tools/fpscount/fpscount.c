/* DDRAW.DLL of the frame counter for Windows 95 and 98
 * (docs/directx/framerate.md): put next to a game, it counts the frames as
 * win98rw's own DDRAW.DLL does and writes the same C:\FPS.TXT.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../w32/lib/mini.h"
#include "../dxlog/dxlog.h"
#include "../../w32/lib/framereport.h"
#include "fpscount.h"

#define REAL(fn) ((void *)dxlog_real("DDRAW", fn))

/* ------------------------------------------------------------ counting */

static int exclusive;
static int width, height, depth;        /* the primary's */
static RECT locked;
static int lock_writes;

enum { PRIMARY = 1, OTHER };

static int newer(const struct wrap *t)  /* takes DDSCAPS2 and DDSURFACEDESC2 */
{
    return t->i->iid == &IID_IDirectDrawSurface4 || t->i->iid == &IID_IDirectDrawSurface7;
}

/* Is it the primary of a program in full screen? Asked of the real object
 * once, as a game can reach its surfaces in many ways. */
static int counts(struct wrap *t)
{
    if (!t->tag) {
        /* one layout up to the caps' first word, only the size differs */
        DDSURFACEDESC2 d;
        memset(&d, 0, sizeof d);
        d.dwSize = newer(t) ? sizeof d : sizeof(DDSURFACEDESC);
        if (FAILED(IDirectDrawSurface_GetSurfaceDesc((IDirectDrawSurface *)t->real, (DDSURFACEDESC *)&d)))
            return 0;
        t->tag = d.ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE ? PRIMARY : OTHER;
        if (t->tag == PRIMARY) {
            width = (int)d.dwWidth;
            height = (int)d.dwHeight;
            depth = (int)d.ddpfPixelFormat.dwRGBBitCount;
        }
    }
    return exclusive && t->tag == PRIMARY;
}

static void updated(const RECT *r, enum fps_how how)
{
    RECT all = { 0, 0, width, height };
    fc_updated(width, height, depth, 1, r ? r : &all, how);
}

void count_level(DWORD flags)
{
    if (flags)
        exclusive = (flags & DDSCL_EXCLUSIVE) != 0;
    if (!flags || !exclusive)
        fc_end();
}

void count_flip(struct wrap *t)
{
    if (counts(t))
        fc_flipped(width, height, depth, 1);
}

void count_blt(struct wrap *t, const RECT *r, int copy)
{
    if (counts(t))
        updated(r, copy ? FPS_DRAWN : FPS_CLEARED);
}

void count_bltfast(struct wrap *t, DWORD x, DWORD y, void *src, const RECT *sr)
{
    if (!counts(t))
        return;
    RECT r = { (LONG)x, (LONG)y, width, height };
    if (sr) {
        r.right = r.left + sr->right - sr->left;
        r.bottom = r.top + sr->bottom - sr->top;
    } else {
        DDSURFACEDESC d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        struct wrap *s = src;
        if (dxlog_unwrap(src) != src && !newer(s) &&
            SUCCEEDED(IDirectDrawSurface_GetSurfaceDesc((IDirectDrawSurface *)s->real, &d))) {
            r.right = r.left + (LONG)d.dwWidth;
            r.bottom = r.top + (LONG)d.dwHeight;
        }
    }
    updated(&r, FPS_DRAWN);
}

void count_lock(struct wrap *t, const RECT *r, DWORD flags)
{
    if (!counts(t))
        return;
    locked = r ? *r : (RECT){ 0, 0, width, height };
    lock_writes = (flags & (DDLOCK_READONLY | DDLOCK_WRITEONLY)) != DDLOCK_READONLY;
}

void count_unlock(struct wrap *t)
{
    if (counts(t) && lock_writes)
        updated(&locked, FPS_DRAWN);
}

void count_dc(struct wrap *t)
{
    if (counts(t))
        updated(NULL, FPS_BY_DC);
}

/* ------------------------------------------------------------- exports */

EXPORT HRESULT WINAPI DirectDrawCreate(GUID *g, LPDIRECTDRAW *dd, IUnknown *outer)
{
    HRESULT (WINAPI *f)(GUID *, LPDIRECTDRAW *, IUnknown *) = REAL("DirectDrawCreate");
    HRESULT r = f ? f(g, dd, outer) : E_FAIL;
    if (SUCCEEDED(r) && dd && *dd)
        *dd = dxlog_wrap_iid(&IID_IDirectDraw, *dd);
    return r;
}

EXPORT HRESULT WINAPI DirectDrawCreateEx(GUID *g, void **dd, REFIID iid, IUnknown *outer)
{
    HRESULT (WINAPI *f)(GUID *, void **, REFIID, IUnknown *) = REAL("DirectDrawCreateEx");
    HRESULT r = f ? f(g, dd, iid, outer) : E_FAIL;
    if (SUCCEEDED(r) && dd && *dd)
        *dd = dxlog_wrap_iid(iid, *dd);
    return r;
}

EXPORT HRESULT WINAPI DirectDrawCreateClipper(DWORD flags, LPDIRECTDRAWCLIPPER *c, IUnknown *outer)
{
    HRESULT (WINAPI *f)(DWORD, LPDIRECTDRAWCLIPPER *, IUnknown *) = REAL("DirectDrawCreateClipper");
    HRESULT r = f ? f(flags, c, outer) : E_FAIL;
    if (SUCCEEDED(r) && c && *c)
        *c = dxlog_wrap_iid(&IID_IDirectDrawClipper, *c);
    return r;
}

#define FORWARD(name, params, types, args)                                   \
    EXPORT HRESULT WINAPI name params                                        \
    {                                                                        \
        HRESULT (WINAPI *f) types = REAL(#name);                             \
        return f ? f args : E_FAIL;                                          \
    }
FORWARD(DirectDrawEnumerateA, (LPDDENUMCALLBACKA cb, void *ctx), (LPDDENUMCALLBACKA, void *), (cb, ctx))
FORWARD(DirectDrawEnumerateW, (LPDDENUMCALLBACKW cb, void *ctx), (LPDDENUMCALLBACKW, void *), (cb, ctx))
FORWARD(DirectDrawEnumerateExA, (LPDDENUMCALLBACKEXA cb, void *ctx, DWORD f_), (LPDDENUMCALLBACKEXA, void *, DWORD), (cb, ctx, f_))
FORWARD(DirectDrawEnumerateExW, (LPDDENUMCALLBACKEXW cb, void *ctx, DWORD f_), (LPDDENUMCALLBACKEXW, void *, DWORD), (cb, ctx, f_))

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, void **out) { return dxlog_class_object("DDRAW", c, r, out); }
EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        wrap_init(h);
    } else if (why == DLL_PROCESS_DETACH)
        fc_end();
    return TRUE;
}
