/* DDRAW.DLL for win98rw: the exported functions and the class factory.
 * W98RW_DDTRACE=1 logs calls on the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "dd.h"

int dd_trace;

static int guid_ok(GUID *g)
{
    /* NULL, DDCREATE_HARDWAREONLY (1) and DDCREATE_EMULATIONONLY (2) are the
     * primary display, the only one there is */
    return (ULONG_PTR)g <= 2;
}

EXPORT HRESULT WINAPI DirectDrawCreate(GUID *guid, LPDIRECTDRAW *out, IUnknown *outer)
{
    TRACE("DirectDrawCreate\n");
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (!guid_ok(guid))
        return DDERR_INVALIDDIRECTDRAWGUID;
    return dd_create(DD1, 1, (void **)out);
}

EXPORT HRESULT WINAPI DirectDrawCreateEx(GUID *guid, void **out, REFIID iid, IUnknown *outer)
{
    TRACE("DirectDrawCreateEx\n");
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (!iid || !IsEqualGUID(iid, &IID_IDirectDraw7))
        return DDERR_INVALIDPARAMS;
    if (!guid_ok(guid))
        return DDERR_INVALIDDIRECTDRAWGUID;
    return dd_create(DD7, 1, out);
}

EXPORT HRESULT WINAPI DirectDrawCreateClipper(DWORD flags, LPDIRECTDRAWCLIPPER *out, IUnknown *outer)
{
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return clip_create(flags, out, 1);
}

static const char desc_a[] = "Primary Display Driver", name_a[] = "display";
static const WCHAR desc_w[] = L"Primary Display Driver", name_w[] = L"display";

EXPORT HRESULT WINAPI DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, void *ctx)
{
    if (!cb)
        return DDERR_INVALIDPARAMS;
    cb(NULL, (char *)desc_a, (char *)name_a, ctx);
    return DD_OK;
}

EXPORT HRESULT WINAPI DirectDrawEnumerateW(LPDDENUMCALLBACKW cb, void *ctx)
{
    if (!cb)
        return DDERR_INVALIDPARAMS;
    cb(NULL, (WCHAR *)desc_w, (WCHAR *)name_w, ctx);
    return DD_OK;
}

EXPORT HRESULT WINAPI DirectDrawEnumerateExA(LPDDENUMCALLBACKEXA cb, void *ctx, DWORD flags)
{
    if (!cb)
        return DDERR_INVALIDPARAMS;
    cb(NULL, (char *)desc_a, (char *)name_a, ctx, NULL);
    return DD_OK;
}

EXPORT HRESULT WINAPI DirectDrawEnumerateExW(LPDDENUMCALLBACKEXW cb, void *ctx, DWORD flags)
{
    if (!cb)
        return DDERR_INVALIDPARAMS;
    cb(NULL, (WCHAR *)desc_w, (WCHAR *)name_w, ctx, NULL);
    return DD_OK;
}

/* there are no threads yet: the lock has nothing to do */
EXPORT void WINAPI AcquireDDThreadLock(void) {}
EXPORT void WINAPI ReleaseDDThreadLock(void) {}

/* ------------------------------------------------- class factory (COM) */

struct factory {
    IClassFactory iface;
    LONG ref;
    int what;               /* 0 DirectDraw, 1 DirectDraw7, 2 clipper */
};

static HRESULT WINAPI cf_QueryInterface(IClassFactory *This, REFIID riid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!IsEqualGUID(riid, &IID_IUnknown) && !IsEqualGUID(riid, &IID_IClassFactory))
        return E_NOINTERFACE;
    This->lpVtbl->AddRef(This);
    *out = This;
    return S_OK;
}

static ULONG WINAPI cf_AddRef(IClassFactory *This) { return (ULONG)++((struct factory *)This)->ref; }

static ULONG WINAPI cf_Release(IClassFactory *This)
{
    struct factory *f = (struct factory *)This;
    ULONG r = (ULONG)--f->ref;
    if (!r)
        HeapFree(GetProcessHeap(), 0, f);
    return r;
}

/* the objects are made uninitialized: the program calls Initialize */
static HRESULT WINAPI cf_CreateInstance(IClassFactory *This, IUnknown *outer, REFIID riid, void **out)
{
    struct factory *f = (struct factory *)This;
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    IUnknown *u;
    HRESULT hr = f->what == 2 ? clip_create(0, (IDirectDrawClipper **)&u, 0)
                              : dd_create(f->what ? DD7 : DD1, 0, (void **)&u);
    if (FAILED(hr))
        return hr;
    hr = IUnknown_QueryInterface(u, riid, out);
    IUnknown_Release(u);
    return hr;
}

static HRESULT WINAPI cf_LockServer(IClassFactory *This, BOOL lock) { return S_OK; }

static IClassFactoryVtbl cf_vt = { cf_QueryInterface, cf_AddRef, cf_Release, cf_CreateInstance, cf_LockServer };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    int what;
    if (IsEqualGUID(clsid, &CLSID_DirectDraw)) what = 0;
    else if (IsEqualGUID(clsid, &CLSID_DirectDraw7)) what = 1;
    else if (IsEqualGUID(clsid, &CLSID_DirectDrawClipper)) what = 2;
    else return CLASS_E_CLASSNOTAVAILABLE;
    struct factory *f = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof *f);
    if (!f)
        return E_OUTOFMEMORY;
    f->iface.lpVtbl = &cf_vt;
    f->ref = 1;
    f->what = what;
    HRESULT hr = cf_QueryInterface(&f->iface, iid, out);
    cf_Release(&f->iface);
    return hr;
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return all_dd ? S_FALSE : S_OK; }

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        char v[8];
        DWORD n = GetEnvironmentVariableA("W98RW_DDTRACE", v, sizeof v);
        dd_trace = n && n < sizeof v && v[0] != '0';
        blt_init();
    } else if (why == DLL_PROCESS_DETACH) {
        /* a program that ends without releasing gets the desktop back */
        for (struct ddraw *d = all_dd; d; d = d->next)
            dd_restore_mode(d);
    }
    return TRUE;
}
