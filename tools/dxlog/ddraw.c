/* DDRAW.DLL of the call logger: DirectDraw and Direct3D 1-7.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dxlog.h"
#define REAL(fn) ((void *)dxlog_real("DDRAW", fn))

EXPORT HRESULT WINAPI DirectDrawCreate(GUID *g, LPDIRECTDRAW *dd, IUnknown *outer)
{
    HRESULT (WINAPI *f)(GUID *, LPDIRECTDRAW *, IUnknown *) = REAL("DirectDrawCreate");
    HRESULT r = f ? f(g, dd, outer) : E_FAIL;
    if (SUCCEEDED(r) && dd && *dd)
        *dd = dxlog_wrap_iid(&IID_IDirectDraw, *dd);
    dxlog("DirectDrawCreate(%s, %p) = %s", log_guid(g), dd ? (void *)*dd : NULL, dxlog_hr(r));
    return r;
}

EXPORT HRESULT WINAPI DirectDrawCreateEx(GUID *g, void **dd, REFIID iid, IUnknown *outer)
{
    HRESULT (WINAPI *f)(GUID *, void **, REFIID, IUnknown *) = REAL("DirectDrawCreateEx");
    HRESULT r = f ? f(g, dd, iid, outer) : E_FAIL;
    if (SUCCEEDED(r) && dd && *dd)
        *dd = dxlog_wrap_iid(iid, *dd);
    dxlog("DirectDrawCreateEx(%s, %s) = %s", log_guid(g), log_guid(iid), dxlog_hr(r));
    return r;
}

EXPORT HRESULT WINAPI DirectDrawCreateClipper(DWORD flags, LPDIRECTDRAWCLIPPER *c, IUnknown *outer)
{
    HRESULT (WINAPI *f)(DWORD, LPDIRECTDRAWCLIPPER *, IUnknown *) = REAL("DirectDrawCreateClipper");
    HRESULT r = f ? f(flags, c, outer) : E_FAIL;
    if (SUCCEEDED(r) && c && *c)
        *c = dxlog_wrap_iid(&IID_IDirectDrawClipper, *c);
    dxlog("DirectDrawCreateClipper(%lx) = %s", flags, dxlog_hr(r));
    return r;
}

#define ENUM(name, cb)                                                       \
    EXPORT HRESULT WINAPI name(cb fn, void *ctx)                             \
    {                                                                        \
        HRESULT (WINAPI *f)(cb, void *) = REAL(#name);                       \
        HRESULT r = f ? f(fn, ctx) : E_FAIL;                                 \
        dxlog(#name "() = %s", dxlog_hr(r));                                 \
        return r;                                                            \
    }
ENUM(DirectDrawEnumerateA, LPDDENUMCALLBACKA)
ENUM(DirectDrawEnumerateW, LPDDENUMCALLBACKW)
#define ENUMEX(name, cb)                                                     \
    EXPORT HRESULT WINAPI name(cb fn, void *ctx, DWORD flags)                \
    {                                                                        \
        HRESULT (WINAPI *f)(cb, void *, DWORD) = REAL(#name);                \
        HRESULT r = f ? f(fn, ctx, flags) : E_FAIL;                          \
        dxlog(#name "(%lx) = %s", flags, dxlog_hr(r));                       \
        return r;                                                            \
    }
ENUMEX(DirectDrawEnumerateExA, LPDDENUMCALLBACKEXA)
ENUMEX(DirectDrawEnumerateExW, LPDDENUMCALLBACKEXW)

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, void **out)
{
    return dxlog_class_object("DDRAW", c, r, out);
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return S_FALSE; }
