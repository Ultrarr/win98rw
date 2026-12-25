/* DDRAW.DLL for win98rw: the exported functions and the class factory.
 * W98RW_DDTRACE=1 logs calls on the debug console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "dd.h"
#include <d3d.h>

int dd_trace;
int dd_detaching;
CRITICAL_SECTION dd_cs;

/* the DirectDraw lock for drivers and helper DLLs (Direct3D) */
EXPORT void WINAPI AcquireDDThreadLock(void) { EnterCriticalSection(&dd_cs); }
EXPORT void WINAPI ReleaseDDThreadLock(void) { LeaveCriticalSection(&dd_cs); }

EXPORT HRESULT WINAPI DirectDrawCreate(GUID *guid, LPDIRECTDRAW *out, IUnknown *outer)
{
    DD_LOCK();
    TRACE("DirectDrawCreate\n");
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return dd_create(DD1, 1, guid, (void **)out);
}

EXPORT HRESULT WINAPI DirectDrawCreateEx(GUID *guid, void **out, REFIID iid, IUnknown *outer)
{
    DD_LOCK();
    TRACE("DirectDrawCreateEx\n");
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (!iid || !IsEqualGUID(iid, &IID_IDirectDraw7))
        return DDERR_INVALIDPARAMS;
    return dd_create(DD7, 1, guid, out);
}

EXPORT HRESULT WINAPI DirectDrawCreateClipper(DWORD flags, LPDIRECTDRAWCLIPPER *out, IUnknown *outer)
{
    DD_LOCK();
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return clip_create(flags, out, 1);
}

static const char desc_a[] = "Primary Display Driver", name_a[] = "display";
static const WCHAR desc_w[] = L"Primary Display Driver", name_w[] = L"display";

EXPORT HRESULT WINAPI DirectDrawEnumerateA(LPDDENUMCALLBACKA cb, void *ctx)
{
    DD_LOCK();
    if (!cb)
        return DDERR_INVALIDPARAMS;
    cb(NULL, (char *)desc_a, (char *)name_a, ctx);
    return DD_OK;
}

EXPORT HRESULT WINAPI DirectDrawEnumerateW(LPDDENUMCALLBACKW cb, void *ctx)
{
    DD_LOCK();
    if (!cb)
        return DDERR_INVALIDPARAMS;
    cb(NULL, (WCHAR *)desc_w, (WCHAR *)name_w, ctx);
    return DD_OK;
}

EXPORT HRESULT WINAPI DirectDrawEnumerateExA(LPDDENUMCALLBACKEXA cb, void *ctx, DWORD flags)
{
    DD_LOCK();
    if (!cb)
        return DDERR_INVALIDPARAMS;
    cb(NULL, (char *)desc_a, (char *)name_a, ctx, NULL);
    return DD_OK;
}

EXPORT HRESULT WINAPI DirectDrawEnumerateExW(LPDDENUMCALLBACKEXW cb, void *ctx, DWORD flags)
{
    DD_LOCK();
    if (!cb)
        return DDERR_INVALIDPARAMS;
    cb(NULL, (WCHAR *)desc_w, (WCHAR *)name_w, ctx, NULL);
    return DD_OK;
}


/* ------------------------------------------------------------ Direct3D */

int d3d_iid(REFIID riid)
{
    static const GUID *const dd[] = { &IID_IDirect3D, &IID_IDirect3D2, &IID_IDirect3D3, &IID_IDirect3D7 };
    static const GUID *const surf[] = { &IID_IDirect3DTexture, &IID_IDirect3DTexture2,
        &IID_IDirect3DRGBDevice, &IID_IDirect3DMMXDevice, &IID_IDirect3DRampDevice, &IID_IDirect3DHALDevice,
        &IID_IDirect3DRefDevice, &IID_IDirect3DNullDevice, &IID_IDirect3DTnLHalDevice };
    for (unsigned i = 0; i < sizeof dd / sizeof *dd; i++)
        if (IsEqualGUID(riid, dd[i]))
            return 1;
    for (unsigned i = 0; i < sizeof surf / sizeof *surf; i++)
        if (IsEqualGUID(riid, surf[i]))
            return 2;
    return 0;
}

/* D3DIM.DLL is loaded the first time a program asks for Direct3D, and
 * stays (our choice: Windows 98 keeps D3DIM loaded with DDRAW too) */
static const struct w98rw_d3dhooks *hooks;

/* Draw calls that Direct3D holds back go to the driver before s changes
 * or is read; NULL: all of them */
void d3d_sync(struct surface *s)
{
    if (hooks)
        hooks->surface_use(s ? &s->lcl : NULL);
}

const struct w98rw_d3dhooks *d3d_hooks(void)
{
    static int tried;
    if (!tried) {
        tried = 1;
        HMODULE m = LoadLibraryA("D3DIM.DLL");
        W98RW_D3DHOOKS f = m ? (W98RW_D3DHOOKS)(void *)GetProcAddress(m, "W98RW_D3DHooks") : NULL;
        hooks = f ? f() : NULL;
        TRACE("D3DIM.DLL %s\n", hooks ? "loaded" : "not found");
    }
    return hooks;
}

EXPORT BOOL WINAPI W98RW_DDSoftwareHAL(void) { return soft_hal(); }

EXPORT LPDDRAWI_DDRAWSURFACE_LCL WINAPI W98RW_DDSurfaceLcl(void *iface)
{
    struct surface *s = surf_from(iface, NULL);
    return s && s->dd ? &s->lcl : NULL;
}

/* A mipmap sublevel can inherit its palette. Stamp the same entries
 * the rasterizer reads, including when the top level is skipped. */
static struct palette *surface_palette(struct surface *s)
{
    return !s->pal && s->root ? s->root->pal : s->pal;
}

EXPORT DWORD WINAPI W98RW_DDSurfaceStamp(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    struct surface *s = of_lcl(l);
    struct palette *p = surface_palette(s);
    return s->uniq + (p ? p->generation * 0x10001u : 0);
}

struct w98rw_ddchanges dd_changes;
EXPORT struct w98rw_ddchanges *WINAPI W98RW_DDSurfaceChanges(void) { return &dd_changes; }

EXPORT const PALETTEENTRY *WINAPI W98RW_DDSurfacePalette(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    struct palette *p = surface_palette(of_lcl(l));
    return p ? p->e : NULL;
}

EXPORT BOOL WINAPI W98RW_DDSurfaceLost(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    dd_sync();                          /* D3DIM asks before its rasterizer touches the pixels */
    return surf_is_lost(of_lcl(l));
}

EXPORT BOOL WINAPI W98RW_DDSurfaceManaged(LPDDRAWI_DDRAWSURFACE_LCL l, DWORD *priority, DWORD *lod)
{
    struct surface *s = of_lcl(l);
    if (s->root)
        s = s->root;                    /* a mipmap sublevel: the top level's settings */
    if (!(s->desc.ddsCaps.dwCaps2 & DD_MANAGED))
        return FALSE;
    *priority = s->priority;
    *lod = s->lod;
    return TRUE;
}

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
                              : dd_create(f->what ? DD7 : DD1, 0, NULL, (void **)&u);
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
    DD_LOCK();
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

/* The program ends, maybe without releasing: it gets the desktop back, and
 * no overlay of its stays on the screen. KERNEL32 calls it before any DLL
 * is detached. */
EXPORT void WINAPI W98RW_ProcessLeaves(void)
{
    DD_LOCK();
    if (dd_detaching)
        return;
    dd_detaching = 1;
    fc_end();
    ovl_hide_all();
    for (struct ddraw *d = all_dd; d; d = d->next)
        dd_restore_mode(d);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&dd_cs);
        char trace = env_switch("W98RW_DDTRACE");
        dd_trace = trace && trace != '0';
        fps_init();
        blt_init();
    } else if (why == DLL_PROCESS_DETACH) {
        W98RW_ProcessLeaves();
        DD_LOCK();
        dd_unhook_all();
        if (hal_name())
            dbgout("ddraw: %s did %u copies and %u fills\n", hal_name(), hal_blts, hal_fills);
    }
    return TRUE;
}
