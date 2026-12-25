/* COMTEST.EXE - COM activation in OLE32: CoInitialize counts, finding an
 * in-process server in the registry (COMTDLL.DLL registers itself, as
 * REGSVR32 would make it), loading it once, unloading it when it says it
 * can go, the errors for classes without a server, ProgIDs, TreatAs,
 * CoCreateInstanceEx, class objects registered by the program itself, and
 * another thread; then the DirectX classes the registry names
 * (DIRECTX.INF): DirectDraw, DirectSound, DirectPlay and DirectPlay 8 by
 * CLSID, the DirectX version in the registry, in DSETUP.DLL and in the
 * DLLs' version resources; the WebBrowser control (SHDOCVW.DLL) embedded
 * in place as Winamp's Minibrowser does it; structured storage; type
 * libraries; what MFC programs take from SHLWAPI, OLEDLG and OLEAUT32
 * (paths, the OLE dialogs, dates, colours); numbers, currency and dates
 * as strings and back, the error object of a thread; shell links (.lnk files) and
 * the desktop folder as installers use them. Prints "COMTEST: PASS"; the
 * exit code is the number of the failed check. /T also sends the result line to the QEMU debug
 * console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <ole2.h>
#include <ocidl.h>
#include <olectl.h>
#include <exdisp.h>
#include <shellapi.h>
#include <shlobj.h>
#include <initguid.h>
#include <mmsystem.h>
#include <ddraw.h>
#include <dsound.h>
#include <dplay.h>
#include <dplobby.h>
#include <dplay8.h>
#include <string.h>
#include "comtest.h"
#define TEST "COMTEST"
#include "lib/crt.h"

static HMODULE server(void) { return GetModuleHandleA("COMTDLL.DLL"); }

static LONG server_calls(void)
{
    LONG (*f)(void) = (LONG (*)(void))(void *)GetProcAddress(server(), "ComTestCalls");
    return f ? f() : -1;
}

/* ------------------------------------- COMTEST's own class object */

static LONG local_refs;

static HRESULT STDMETHODCALLTYPE l_qi(IComTest *t, REFIID r, void **out)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IComTest)) {
        *out = t;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE l_ref(IComTest *t) { return 2; }
static HRESULT STDMETHODCALLTYPE l_add(IComTest *t, int a, int b, int *r) { *r = a + b + 1000; return S_OK; }
static const IComTestVtbl lobj_vt = { l_qi, l_ref, l_ref, l_add };
static IComTest local_obj = { &lobj_vt };

static HRESULT STDMETHODCALLTYPE lf_qi(IClassFactory *t, REFIID r, void **out)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IClassFactory)) {
        *out = t;
        InterlockedIncrement(&local_refs);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE lf_addref(IClassFactory *t) { return InterlockedIncrement(&local_refs); }
static ULONG STDMETHODCALLTYPE lf_release(IClassFactory *t) { return InterlockedDecrement(&local_refs); }
static HRESULT STDMETHODCALLTYPE lf_create(IClassFactory *t, IUnknown *outer, REFIID r, void **out)
{
    return l_qi(&local_obj, r, out);
}
static HRESULT STDMETHODCALLTYPE lf_lock(IClassFactory *t, BOOL l) { return S_OK; }
static IClassFactoryVtbl lfac_vt = { lf_qi, lf_addref, lf_release, lf_create, lf_lock };
static IClassFactory local_fac = { &lfac_vt };

/* --------------------------------------------------------------- checks */

static int add(IComTest *t, int a, int b)
{
    int r = -1;
    return SUCCEEDED(t->lpVtbl->Add(t, a, b, &r)) ? r : -1;
}

static BOOL FAR PASCAL count_conn(LPCGUID sp, LPVOID addr, DWORD size, LPCDPNAME name, DWORD flags, LPVOID ctx)
{
    ++*(int *)ctx;
    return TRUE;
}
static BOOL FAR PASCAL count_sp(LPGUID sp, LPSTR name, DWORD major, DWORD minor, LPVOID ctx)
{
    ++*(int *)ctx;
    return TRUE;
}
static HRESULT WINAPI dpn_handler(PVOID ctx, DWORD type, PVOID msg) { return S_OK; }

/* the file version of a DLL: major, minor, release, build */
static int dll_version(const char *name, WORD v[4])
{
    char path[MAX_PATH];
    if (name[1] == ':') {       /* a file: read, not loaded */
        lstrcpynA(path, name, sizeof path);
    } else {
        HMODULE h = LoadLibraryA(name);
        if (!h)
            return 0;
        GetModuleFileNameA(h, path, sizeof path);
        FreeLibrary(h);
    }
    DWORD hnd, n = GetFileVersionInfoSizeA(path, &hnd);
    static char buf[4096];
    VS_FIXEDFILEINFO *fi;
    UINT len;
    if (!n || n > sizeof buf || !GetFileVersionInfoA(path, 0, n, buf) ||
        !VerQueryValueA(buf, "\\", (void **)&fi, &len) || len < sizeof *fi)
        return 0;
    v[0] = HIWORD(fi->dwFileVersionMS);
    v[1] = LOWORD(fi->dwFileVersionMS);
    v[2] = HIWORD(fi->dwFileVersionLS);
    v[3] = LOWORD(fi->dwFileVersionLS);
    return 1;
}

static void directx(void)
{
    HRESULT hr;
    /* 20: the version */
    HKEY k;
    char ver[32];
    DWORD n = sizeof ver, type = 0;
    CHECK(20, RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\DirectX", 0, KEY_READ, &k) == ERROR_SUCCESS,
          "the DirectX key", 0);
    CHECK(20, RegQueryValueExA(k, "Version", NULL, &type, (BYTE *)ver, &n) == ERROR_SUCCESS && type == REG_SZ &&
          !strcmp(ver, "4.09.00.0904"), "DirectX Version", type);
    BYTE iv[8];
    n = sizeof iv;
    CHECK(20, RegQueryValueExA(k, "InstalledVersion", NULL, &type, iv, &n) == ERROR_SUCCESS && n == 8 && iv[3] == 9,
          "DirectX InstalledVersion", n);
    RegCloseKey(k);
    HMODULE ds = LoadLibraryA("DSETUP.DLL");
    INT (WINAPI *getver)(DWORD *, DWORD *) = ds ? (INT (WINAPI *)(DWORD *, DWORD *))(void *)GetProcAddress(ds, "DirectXSetupGetVersion") : NULL;
    INT (WINAPI *setup)(HWND, LPSTR, DWORD) = ds ? (INT (WINAPI *)(HWND, LPSTR, DWORD))(void *)GetProcAddress(ds, "DirectXSetupA") : NULL;
    DWORD dv = 0, dr = 0;
    CHECK(20, getver && getver(&dv, &dr) && dv == 0x00040009 && dr == 0x904, "DirectXSetupGetVersion", dv);
    CHECK(20, setup && setup(NULL, NULL, 0) == 0, "DirectXSetup succeeds", 0);
    FreeLibrary(ds);
    static const char *const dlls[] = { "DDRAW.DLL", "DSOUND.DLL", "DSETUP.DLL", "DPLAYX.DLL", "DPLAY.DLL", "DPNET.DLL" };
    for (unsigned i = 0; i < sizeof dlls / sizeof dlls[0]; i++) {
        WORD v[4] = { 0 };
        CHECK(20, dll_version(dlls[i], v) && v[0] == 4 && v[1] == 9 && v[2] == 0 && v[3] == 904, dlls[i], v[1]);
    }
    /* what old installers compare theirs with */
    static const char *const kept[] = { "D3DRM.DLL", "D3DXOF.DLL", "QUARTZ.DLL", "AMSTREAM.DLL" };
    for (unsigned i = 0; i < sizeof kept / sizeof kept[0]; i++) {
        WORD v[4] = { 0 };
        int show = i >= 2;
        char video[40];         /* where the test disk keeps DirectShow */
        wsprintfA(video, "C:\\VIDEO\\%s", kept[i]);
        CHECK(20, (dll_version(kept[i], v) || dll_version(video, v)) && v[0] == (show ? 6 : 4) && v[1] == (show ? 5 : 9) &&
              v[2] == (show ? 1 : 0) && v[3] == 904, kept[i], v[1]);
    }
    /* the classes its setup finds registered, with their DLLs */
    static const struct { const char *id, *dll; } cls[] = {
        { "{4516EC43-8F20-11D0-9B6D-0000C0781BC3}", "d3dxof.dll" },     /* DirectXFile */
        { "{E436EBB3-524F-11CE-9F53-0020AF0BA770}", "quartz.dll" },     /* filter graph */
        { "{E436EBB2-524F-11CE-9F53-0020AF0BA770}", "quartz.dll" },     /* filter mapper */
        { "{49C47CE5-9BA4-11D0-8212-00C04FC32C45}", "amstream.dll" },   /* multimedia stream */
    };
    for (unsigned i = 0; i < sizeof cls / sizeof cls[0]; i++) {
        char key[80], path[MAX_PATH];
        LONG size = sizeof path;
        wsprintfA(key, "CLSID\\%s\\InprocServer32", cls[i].id);
        int l = RegQueryValueA(HKEY_CLASSES_ROOT, key, path, &size) == ERROR_SUCCESS ? lstrlenA(path) : 0;
        CHECK(20, l >= lstrlenA(cls[i].dll) && !lstrcmpiA(path + l - lstrlenA(cls[i].dll), cls[i].dll), cls[i].id, l);
    }

    /* 21: DirectDraw and DirectSound by CLSID */
    IDirectDraw *dd = NULL;
    hr = CoCreateInstance(&CLSID_DirectDraw, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectDraw, (void **)&dd);
    CHECK(21, hr == S_OK && dd, "CoCreateInstance(CLSID_DirectDraw)", hr);
    CHECK(21, IDirectDraw_Initialize(dd, NULL) == DD_OK, "IDirectDraw::Initialize", 0);
    DDCAPS caps;
    memset(&caps, 0, sizeof caps);
    caps.dwSize = sizeof caps;
    CHECK(21, IDirectDraw_GetCaps(dd, &caps, NULL) == DD_OK, "IDirectDraw::GetCaps", 0);
    IDirectDraw_Release(dd);
    IDirectDraw7 *dd7 = NULL;
    hr = CoCreateInstance(&CLSID_DirectDraw7, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectDraw7, (void **)&dd7);
    CHECK(21, hr == S_OK && dd7, "CoCreateInstance(CLSID_DirectDraw7)", hr);
    IDirectDraw7_Release(dd7);
    IDirectSound *dsnd = NULL;
    hr = CoCreateInstance(&CLSID_DirectSound, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectSound, (void **)&dsnd);
    CHECK(21, hr == S_OK && dsnd, "CoCreateInstance(CLSID_DirectSound)", hr);
    IDirectSound_Release(dsnd);
    IDirectSound8 *ds8 = NULL;
    hr = CoCreateInstance(&CLSID_DirectSound8, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectSound8, (void **)&ds8);
    CHECK(21, hr == S_OK && ds8, "CoCreateInstance(CLSID_DirectSound8)", hr);
    IDirectSound8_Release(ds8);

    /* 22: DirectPlay: objects, but nothing to connect to */
    IDirectPlay4A *dp = NULL;
    hr = CoCreateInstance(&CLSID_DirectPlay, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectPlay4A, (void **)&dp);
    CHECK(22, hr == S_OK && dp, "CoCreateInstance(CLSID_DirectPlay)", hr);
    int cnt = 0;
    CHECK(22, IDirectPlayX_EnumConnections(dp, NULL, count_conn, &cnt, 0) == DP_OK && !cnt, "EnumConnections", cnt);
    DPSESSIONDESC2 sd;
    memset(&sd, 0, sizeof sd);
    sd.dwSize = sizeof sd;
    CHECK(22, IDirectPlayX_Open(dp, &sd, DPOPEN_CREATE) == DPERR_UNINITIALIZED, "Open without a connection", 0);
    IDirectPlay *dp1 = NULL;
    IUnknown *u1 = NULL, *u2 = NULL;
    CHECK(22, IDirectPlayX_QueryInterface(dp, &IID_IDirectPlay, (void **)&dp1) == S_OK, "IDirectPlay", 0);
    IDirectPlay_QueryInterface(dp1, &IID_IUnknown, (void **)&u1);
    IDirectPlayX_QueryInterface(dp, &IID_IUnknown, (void **)&u2);
    CHECK(22, u1 && u1 == u2, "one IUnknown", 0);
    IUnknown_Release(u1);
    IUnknown_Release(u2);
    IDirectPlay_Release(dp1);
    IDirectPlayX_Release(dp);
    IDirectPlayLobby3A *lob = NULL;
    hr = CoCreateInstance(&CLSID_DirectPlayLobby, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectPlayLobby3A, (void **)&lob);
    CHECK(22, hr == S_OK && lob, "CoCreateInstance(CLSID_DirectPlayLobby)", hr);
    n = 0;
    CHECK(22, IDirectPlayLobby_GetConnectionSettings(lob, 0, NULL, &n) == DPERR_NOTLOBBIED, "not lobbied", 0);
    IDirectPlayLobby_Release(lob);

    /* 23: DirectPlay 8 */
    IDirectPlay8Peer *peer = NULL;
    hr = CoCreateInstance(&CLSID_DirectPlay8Peer, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectPlay8Peer, (void **)&peer);
    CHECK(23, hr == S_OK && peer, "CoCreateInstance(CLSID_DirectPlay8Peer)", hr);
    DWORD size = 1, ret = 1;
    CHECK(23, IDirectPlay8Peer_EnumServiceProviders(peer, NULL, NULL, NULL, &size, &ret, 0) == DPNERR_UNINITIALIZED,
          "EnumServiceProviders before Initialize", 0);
    CHECK(23, IDirectPlay8Peer_Initialize(peer, NULL, dpn_handler, 0) == DPN_OK, "Initialize", 0);
    CHECK(23, IDirectPlay8Peer_EnumServiceProviders(peer, NULL, NULL, NULL, &size, &ret, 0) == DPN_OK && !size && !ret,
          "no service providers", ret);
    CHECK(23, IDirectPlay8Peer_Close(peer, 0) == DPN_OK, "Close", 0);
    IDirectPlay8Peer_Release(peer);
    IDirectPlay8Client *cl = NULL;
    hr = CoCreateInstance(&CLSID_DirectPlay8Client, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectPlay8Client, (void **)&cl);
    CHECK(23, hr == S_OK && cl, "CoCreateInstance(CLSID_DirectPlay8Client)", hr);
    IDirectPlay8Client_Release(cl);

    /* 24: the servers go when unused */
    CoFreeUnusedLibraries();
    CHECK(24, !GetModuleHandleA("DPLAYX.DLL") && !GetModuleHandleA("DPNET.DLL"), "DirectPlay unloaded", 0);

    /* 25: the exports (DPLAY.DLL's forwarders keep DPLAYX.DLL loaded) */
    HMODULE dpx = LoadLibraryA("DPLAYX.DLL"), dpl = LoadLibraryA("DPLAY.DLL");
    CHECK(25, dpx && dpl, "DPLAYX.DLL and DPLAY.DLL", 0);
    HRESULT (WINAPI *create)(LPGUID, LPDIRECTPLAY *, IUnknown *) = (void *)GetProcAddress(dpl, "DirectPlayCreate");
    HRESULT (WINAPI *enumsp)(LPDPENUMDPCALLBACKA, LPVOID) = (void *)GetProcAddress(dpx, "DirectPlayEnumerateA");
    CHECK(25, create && create == (void *)GetProcAddress(dpx, "DirectPlayCreate"), "DPLAY.DLL forwards to DPLAYX.DLL", 0);
    cnt = 0;
    CHECK(25, enumsp && enumsp(count_sp, &cnt) == DP_OK && !cnt, "DirectPlayEnumerateA lists no providers", cnt);
    GUID null_guid, tcp = { 0x36e95ee0, 0x8577, 0x11cf, { 0x96, 0x0c, 0x00, 0x80, 0xc7, 0x53, 0x4e, 0x82 } };
    memset(&null_guid, 0, sizeof null_guid);
    dp1 = NULL;
    CHECK(25, create(&null_guid, &dp1, NULL) == DP_OK && dp1, "DirectPlayCreate(GUID_NULL)", 0);
    IDirectPlay_Release(dp1);
    CHECK(25, create(&tcp, &dp1, NULL) == DPERR_UNAVAILABLE, "DirectPlayCreate of a provider", 0);
    FreeLibrary(dpl);
    FreeLibrary(dpx);
}

static DWORD thread_hr;

static DWORD WINAPI other_thread(LPVOID p)
{
    /* our choice: a thread of a process that is in COM may create objects
     * without its own CoInitialize */
    IComTest *t = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_ComTest, NULL, CLSCTX_INPROC_SERVER, &IID_IComTest, (void **)&t);
    if (FAILED(hr) || add(t, 20, 22) != 42) {
        thread_hr = 0x100 | (hr & 0xFF);
        return 1;
    }
    t->lpVtbl->Release(t);
    /* its own apartment: a model of its own */
    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (hr != S_OK) {
        thread_hr = 0x200 | (hr & 0xFF);
        return 1;
    }
    CoUninitialize();
    return 0;
}

static void pump(void)
{
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}

/* ------------------------------------- the WebBrowser control (SHDOCVW) */

/* a container as Winamp's Minibrowser is: a client site that is also the
 * in-place site, in the main window */
static HWND host;
static IOleClientSite site;
static IOleInPlaceSite ipsite;
static int activated, deactivated, completes;
static RECT site_pos = { 10, 20, 210, 120 };

static HRESULT WINAPI s_qi(void *s, REFIID r, void **o)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IOleClientSite))
        *o = &site;
    else if (IsEqualGUID(r, &IID_IOleWindow) || IsEqualGUID(r, &IID_IOleInPlaceSite))
        *o = &ipsite;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    return S_OK;
}
static ULONG WINAPI s_ref(void *s) { return 1; }
static HRESULT WINAPI s_notimpl(void *s) { return E_NOTIMPL; }
static HRESULT WINAPI s_ok(void *s) { return S_OK; }
static HRESULT WINAPI cs_moniker(IOleClientSite *s, DWORD a, DWORD w, IMoniker **m) { *m = NULL; return E_NOTIMPL; }
static HRESULT WINAPI cs_container(IOleClientSite *s, IOleContainer **c) { *c = NULL; return E_NOINTERFACE; }
static HRESULT WINAPI cs_show(IOleClientSite *s, BOOL f) { return S_OK; }
static IOleClientSiteVtbl cs_vtbl = {
    (void *)s_qi, (void *)s_ref, (void *)s_ref, (void *)s_ok, cs_moniker, cs_container,
    (void *)s_ok, cs_show, (void *)s_notimpl,
};
static HRESULT WINAPI is_window(IOleInPlaceSite *s, HWND *h) { *h = host; return S_OK; }
static HRESULT WINAPI is_help(IOleInPlaceSite *s, BOOL f) { return E_NOTIMPL; }
static HRESULT WINAPI is_activate(IOleInPlaceSite *s) { activated++; return S_OK; }
static HRESULT WINAPI is_deactivate(IOleInPlaceSite *s) { deactivated++; return S_OK; }
static HRESULT WINAPI is_context(IOleInPlaceSite *s, IOleInPlaceFrame **f, IOleInPlaceUIWindow **d, LPRECT pos,
                                 LPRECT clip, LPOLEINPLACEFRAMEINFO fi)
{
    *f = NULL;
    *d = NULL;
    *pos = *clip = site_pos;
    return S_OK;
}
static HRESULT WINAPI is_scroll(IOleInPlaceSite *s, SIZE e) { return E_NOTIMPL; }
static HRESULT WINAPI is_undo(IOleInPlaceSite *s, BOOL f) { return S_OK; }
static HRESULT WINAPI is_change(IOleInPlaceSite *s, LPCRECT r) { return S_OK; }
static IOleInPlaceSiteVtbl is_vtbl = {
    (void *)s_qi, (void *)s_ref, (void *)s_ref, is_window, is_help, (void *)s_ok, is_activate, (void *)s_ok,
    is_context, is_scroll, is_undo, is_deactivate, (void *)s_ok, (void *)s_ok, is_change,
};

/* an event sink for DWebBrowserEvents2 */
static HRESULT WINAPI ev_qi(IDispatch *s, REFIID r, void **o)
{
    if (IsEqualGUID(r, &IID_IUnknown) || IsEqualGUID(r, &IID_IDispatch)) {
        *o = s;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static HRESULT WINAPI ev_invoke(IDispatch *s, DISPID id, REFIID r, LCID l, WORD f, DISPPARAMS *p, VARIANT *res,
                                EXCEPINFO *e, UINT *a)
{
    /* DocumentComplete(pDisp, URL): the address comes as a VARIANT by reference */
    if (id == 259 && p && p->cArgs == 2 && p->rgvarg[0].vt == (VT_VARIANT | VT_BYREF) &&
        p->rgvarg[0].pvarVal->vt == VT_BSTR && !wcscmp(p->rgvarg[0].pvarVal->bstrVal, L"http://www.example.com/"))
        completes++;
    return S_OK;
}
static IDispatchVtbl ev_vtbl = {
    ev_qi, (void *)s_ref, (void *)s_ref, (void *)s_notimpl, (void *)s_notimpl, (void *)s_notimpl, ev_invoke,
};
static IDispatch sink = { &ev_vtbl };

static void browser(void)
{
    site.lpVtbl = &cs_vtbl;
    ipsite.lpVtbl = &is_vtbl;
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "ComTestHost";
    RegisterClassA(&wc);
    host = CreateWindowExA(0, "ComTestHost", "COMTEST", WS_OVERLAPPEDWINDOW, 0, 0, 320, 200, NULL, NULL, wc.hInstance, NULL);
    CHECK(26, host != NULL, "container window", GetLastError());
    CHECK(26, SUCCEEDED(OleInitialize(NULL)), "OleInitialize", 0);
    CLSID c;
    HRESULT hr = CLSIDFromString((LPOLESTR)L"Shell.Explorer", &c);
    CHECK(26, hr == S_OK && IsEqualGUID(&c, &CLSID_WebBrowser), "CLSIDFromString(Shell.Explorer)", hr);
    IOleObject *o = NULL;
    hr = CoCreateInstance(&c, NULL, CLSCTX_INPROC_SERVER, &IID_IOleObject, (void **)&o);
    CHECK(26, hr == S_OK && o, "CoCreateInstance(WebBrowser)", hr);
    CHECK(26, IOleObject_SetClientSite(o, &site) == S_OK, "SetClientSite", 0);
    RECT r = site_pos;
    hr = IOleObject_DoVerb(o, OLEIVERB_INPLACEACTIVATE, NULL, &site, 0, host, &r);
    CHECK(26, hr == S_OK && activated == 1, "DoVerb(OLEIVERB_INPLACEACTIVATE)", hr);
    IOleInPlaceObject *ip = NULL;
    CHECK(26, IOleObject_QueryInterface(o, &IID_IOleInPlaceObject, (void **)&ip) == S_OK, "IOleInPlaceObject", 0);
    HWND w = NULL;
    CHECK(26, IOleInPlaceObject_GetWindow(ip, &w) == S_OK && w && GetParent(w) == host, "the control's window", 0);
    GetWindowRect(w, &r);
    MapWindowPoints(NULL, host, (POINT *)&r, 2);
    CHECK(26, r.left == 10 && r.top == 20 && r.right == 210 && r.bottom == 120, "placed at the site's rectangle",
          r.right);
    RECT r2 = { 5, 5, 105, 55 };
    IOleInPlaceObject_SetObjectRects(ip, &r2, &r2);
    GetClientRect(w, &r);
    CHECK(26, r.right == 100 && r.bottom == 50, "SetObjectRects", r.right);

    IWebBrowser2 *b = NULL;
    CHECK(26, IOleObject_QueryInterface(o, &IID_IWebBrowser2, (void **)&b) == S_OK && b, "IWebBrowser2", 0);
    IWebBrowser *b1 = NULL;
    CHECK(26, IOleObject_QueryInterface(o, &IID_IWebBrowser, (void **)&b1) == S_OK && b1, "IWebBrowser", 0);
    IConnectionPointContainer *cpc = NULL;
    IConnectionPoint *cp = NULL;
    DWORD cookie = 0;
    CHECK(26, IWebBrowser2_QueryInterface(b, &IID_IConnectionPointContainer, (void **)&cpc) == S_OK &&
          IConnectionPointContainer_FindConnectionPoint(cpc, &DIID_DWebBrowserEvents2, &cp) == S_OK &&
          IConnectionPoint_Advise(cp, (IUnknown *)&sink, &cookie) == S_OK && cookie, "Advise", 0);
    BSTR u = SysAllocString(L"http://www.example.com/");
    VARIANT e;
    VariantInit(&e);
    hr = IWebBrowser_Navigate(b1, u, &e, &e, &e, &e);
    CHECK(26, hr == S_OK, "Navigate", hr);
    SysFreeString(u);
    BSTR loc = NULL;
    CHECK(26, IWebBrowser2_get_LocationURL(b, &loc) == S_OK && loc && !wcscmp(loc, L"http://www.example.com/"),
          "LocationURL", 0);
    SysFreeString(loc);
    READYSTATE rs = 0;
    CHECK(26, IWebBrowser2_get_ReadyState(b, &rs) == S_OK && rs == READYSTATE_COMPLETE, "ReadyState", rs);
    CHECK(26, completes == 0, "DocumentComplete after Navigate returns", completes);
    pump();
    CHECK(26, completes == 1, "DocumentComplete", completes);
    CHECK(26, IConnectionPoint_Unadvise(cp, cookie) == S_OK, "Unadvise", 0);
    IConnectionPoint_Release(cp);
    IConnectionPointContainer_Release(cpc);

    CHECK(26, IOleObject_Close(o, OLECLOSE_NOSAVE) == S_OK && deactivated == 1 && !IsWindow(w), "Close", deactivated);
    IOleObject_SetClientSite(o, NULL);
    IWebBrowser_Release(b1);
    IWebBrowser2_Release(b);
    IOleInPlaceObject_Release(ip);
    CHECK(26, IOleObject_Release(o) == 0, "last Release", 0);
    DestroyWindow(host);
    OleUninitialize();
}

/* 27: structured storage (compound files), as Windows Installer keeps
 * its packages: a file with streams and a sub-storage written, released,
 * opened again and read back; a large stream (past the 4096-byte
 * mini-stream cutoff), the class id, enumeration, Stat, Seek and
 * SetSize, renaming and deleting elements; and a memory stream */
static void storage(void)
{
    static const WCHAR name[] = L"C:\\COMSTG.TMP";
    IStorage *stg = NULL, *sub = NULL;
    IStream *st = NULL;
    HRESULT hr;
    ULONG n = 0;
    static char big[10000];
    for (int i = 0; i < (int)sizeof big; i++)
        big[i] = (char)(i * 7 + (i >> 8));
    DeleteFileA("C:\\COMSTG.TMP");
    hr = StgCreateDocfile(name, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg);
    CHECK(27, hr == S_OK && stg, "StgCreateDocfile", hr);
    hr = WriteClassStg(stg, &CLSID_ComTest);
    CHECK(27, hr == S_OK, "WriteClassStg", hr);
    /* the "\1CompObj" stream is there only for this pair */
    {
        CLIPFORMAT cf = 0;
        LPOLESTR ut = NULL;
        IStorage *co = NULL;
        CLIPFORMAT mine = (CLIPFORMAT)RegisterClipboardFormatA("COMTEST format");
        hr = IStorage_CreateStorage(stg, L"Co", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &co);
        CHECK(27, hr == S_OK && co, "CreateStorage for CompObj", hr);
        hr = WriteFmtUserTypeStg(co, mine, L"Test Document");
        CHECK(27, hr == S_OK, "WriteFmtUserTypeStg", hr);
        hr = ReadFmtUserTypeStg(co, &cf, &ut);
        CHECK(27, hr == S_OK && cf == mine && ut && !wcscmp(ut, L"Test Document"), "ReadFmtUserTypeStg", hr);
        CoTaskMemFree(ut);
        hr = WriteFmtUserTypeStg(co, CF_TEXT, L"T");
        CHECK(27, hr == S_OK, "WriteFmtUserTypeStg (CF_TEXT)", hr);
        hr = ReadFmtUserTypeStg(co, &cf, &ut);
        CHECK(27, hr == S_OK && cf == CF_TEXT && ut && !wcscmp(ut, L"T"), "ReadFmtUserTypeStg (CF_TEXT)", hr);
        CoTaskMemFree(ut);
        hr = SetConvertStg(co, TRUE);
        CHECK(27, hr == S_OK && GetConvertStg(co) == S_OK, "SetConvertStg", hr);
        hr = SetConvertStg(co, FALSE);
        CHECK(27, hr == S_OK && GetConvertStg(co) == S_FALSE, "SetConvertStg off", hr);
        IStorage_Release(co);
        IStorage_DestroyElement(stg, L"Co");
        HGLOBAL g1 = GlobalAlloc(GMEM_MOVEABLE, 5);
        memcpy(GlobalLock(g1), "copy", 5);
        GlobalUnlock(g1);
        HGLOBAL g2 = OleDuplicateData(g1, CF_TEXT, 0);
        CHECK(27, g2 && g2 != g1 && !strcmp(GlobalLock(g2), "copy"), "OleDuplicateData", 0);
        GlobalFree(g1);
        GlobalUnlock(g2);
        GlobalFree(g2);
    }
    hr = IStorage_CreateStream(stg, L"Small", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    CHECK(27, hr == S_OK && st, "CreateStream", hr);
    hr = IStream_Write(st, "hello, storage", 14, &n);
    CHECK(27, hr == S_OK && n == 14, "IStream::Write", hr);
    IStream_Release(st);
    hr = IStorage_CreateStream(stg, L"Big", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    CHECK(27, hr == S_OK, "CreateStream (large)", hr);
    hr = IStream_Write(st, big, sizeof big, &n);
    CHECK(27, hr == S_OK && n == sizeof big, "IStream::Write (large)", hr);
    IStream_Release(st);
    hr = IStorage_CreateStorage(stg, L"Sub", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &sub);
    CHECK(27, hr == S_OK && sub, "CreateStorage", hr);
    hr = IStorage_CreateStream(sub, L"Inner", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    CHECK(27, hr == S_OK, "CreateStream in a sub-storage", hr);
    IStream_Write(st, "inner", 5, &n);
    IStream_Release(st);
    IStorage_Release(sub);
    hr = IStorage_CreateStream(stg, L"Gone", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    CHECK(27, hr == S_OK, "CreateStream (to delete)", hr);
    IStream_Release(st);
    hr = IStorage_DestroyElement(stg, L"Gone");
    CHECK(27, hr == S_OK, "DestroyElement", hr);
    hr = IStorage_RenameElement(stg, L"Small", L"Hello");
    CHECK(27, hr == S_OK, "RenameElement", hr);
    hr = IStorage_Commit(stg, STGC_DEFAULT);
    CHECK(27, hr == S_OK, "IStorage::Commit", hr);
    IStorage_Release(stg);
    stg = NULL;

    hr = StgIsStorageFile(name);
    CHECK(27, hr == S_OK, "StgIsStorageFile", hr);
    hr = StgOpenStorage(name, NULL, STGM_READ | STGM_SHARE_DENY_WRITE, NULL, 0, &stg);
    CHECK(27, hr == S_OK && stg, "StgOpenStorage", hr);
    CLSID c;
    hr = ReadClassStg(stg, &c);
    CHECK(27, hr == S_OK && IsEqualGUID(&c, &CLSID_ComTest), "ReadClassStg", hr);
    char b[32];
    hr = IStorage_OpenStream(stg, L"Hello", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    CHECK(27, hr == S_OK && st, "OpenStream", hr);
    memset(b, 0, sizeof b);
    hr = IStream_Read(st, b, sizeof b, &n);
    CHECK(27, hr == S_OK && n == 14 && !memcmp(b, "hello, storage", 14), "IStream::Read", n);
    LARGE_INTEGER mv;
    ULARGE_INTEGER pos;
    mv.QuadPart = 7;
    hr = IStream_Seek(st, mv, STREAM_SEEK_SET, &pos);
    CHECK(27, hr == S_OK && pos.QuadPart == 7, "IStream::Seek", hr);
    IStream_Read(st, b, 7, &n);
    CHECK(27, n == 7 && !memcmp(b, "storage", 7), "read after Seek", n);
    IStream_Release(st);
    hr = IStorage_OpenStream(stg, L"Small", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    CHECK(27, hr == STG_E_FILENOTFOUND, "renamed away", hr);
    hr = IStorage_OpenStream(stg, L"Gone", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    CHECK(27, hr == STG_E_FILENOTFOUND, "deleted element", hr);
    hr = IStorage_OpenStream(stg, L"Big", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    CHECK(27, hr == S_OK, "OpenStream (large)", hr);
    STATSTG ss;
    hr = IStream_Stat(st, &ss, STATFLAG_NONAME);
    CHECK(27, hr == S_OK && ss.cbSize.QuadPart == sizeof big, "IStream::Stat", ss.cbSize.LowPart);
    static char back[sizeof big];
    hr = IStream_Read(st, back, sizeof back, &n);
    CHECK(27, hr == S_OK && n == sizeof big && !memcmp(back, big, sizeof big), "large stream read back", n);
    IStream_Release(st);
    hr = IStorage_OpenStorage(stg, L"Sub", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &sub);
    CHECK(27, hr == S_OK && sub, "OpenStorage", hr);
    hr = IStorage_OpenStream(sub, L"Inner", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    CHECK(27, hr == S_OK, "OpenStream in a sub-storage", hr);
    IStream_Read(st, b, sizeof b, &n);
    CHECK(27, n == 5 && !memcmp(b, "inner", 5), "sub-storage stream", n);
    IStream_Release(st);
    IStorage_Release(sub);
    IEnumSTATSTG *en = NULL;
    hr = IStorage_EnumElements(stg, 0, NULL, 0, &en);
    CHECK(27, hr == S_OK && en, "EnumElements", hr);
    int streams = 0, storages = 0;
    while (IEnumSTATSTG_Next(en, 1, &ss, NULL) == S_OK) {
        if (ss.type == STGTY_STREAM)
            streams++;
        else if (ss.type == STGTY_STORAGE)
            storages++;
        CoTaskMemFree(ss.pwcsName);
    }
    IEnumSTATSTG_Release(en);
    CHECK(27, streams == 2 && storages == 1, "elements listed", streams * 10 + storages);
    IStorage_Release(stg);
    CHECK(27, DeleteFileA("C:\\COMSTG.TMP"), "the file is closed", GetLastError());
    char selfa[MAX_PATH];
    WCHAR self[MAX_PATH];
    GetModuleFileNameA(NULL, selfa, MAX_PATH);
    MultiByteToWideChar(CP_ACP, 0, selfa, -1, self, MAX_PATH);
    hr = StgIsStorageFile(self);
    CHECK(27, hr == S_FALSE, "StgIsStorageFile on another file", hr);

    /* a stream in memory */
    hr = CreateStreamOnHGlobal(NULL, TRUE, &st);
    CHECK(27, hr == S_OK && st, "CreateStreamOnHGlobal", hr);
    IStream_Write(st, big, 3000, &n);
    ULARGE_INTEGER sz;
    sz.QuadPart = 100;
    hr = IStream_SetSize(st, sz);
    CHECK(27, hr == S_OK, "IStream::SetSize", hr);
    mv.QuadPart = 0;
    IStream_Seek(st, mv, STREAM_SEEK_SET, NULL);
    hr = IStream_Read(st, back, 3000, &n);
    CHECK(27, hr == S_OK && n == 100 && !memcmp(back, big, 100), "memory stream", n);
    HGLOBAL g = NULL;
    hr = GetHGlobalFromStream(st, &g);
    CHECK(27, hr == S_OK && g && GlobalSize(g) >= 100, "GetHGlobalFromStream", hr);
    /* a clone has its own position and shares the bytes and their number */
    IStream *cl = NULL;
    STATSTG sg;
    hr = IStream_Clone(st, &cl);
    CHECK(27, hr == S_OK && cl, "IStream::Clone", hr);
    IStream_Write(st, big + 100, 200, &n);              /* at 100: the source grows to 300 */
    hr = IStream_Read(cl, back, 3000, &n);
    CHECK(27, hr == S_OK && n == 200 && !memcmp(back, big + 100, 200), "a clone reads what its source wrote", n);
    sz.QuadPart = 7;
    IStream_SetSize(cl, sz);
    hr = IStream_Stat(st, &sg, STATFLAG_NONAME);
    CHECK(27, hr == S_OK && sg.cbSize.LowPart == 7, "the source after its clone's SetSize", sg.cbSize.LowPart);
    IStream_Release(st);
    hr = IStream_Seek(cl, mv, STREAM_SEEK_SET, NULL);
    CHECK(27, hr == S_OK && IStream_Read(cl, back, 3000, &n) == S_OK && n == 7 && !memcmp(back, big, 7),
          "a clone after its source", n);
    IStream_Release(cl);
}

/* 28: type libraries (OLEAUT32): a small MSFT library made here, with a
 * dual dispinterface, an interface without [oleautomation] and a coclass,
 * loaded, read, registered (the TypeLib and Interface keys), found again
 * through the registry and unregistered */
static BYTE tlb[1024];
static void p32(int off, DWORD v) { memcpy(tlb + off, &v, 4); }

static const GUID tl_lib = { 0x7E1A0001, 0x1111, 0x2222, { 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0x01 } };
static const GUID tl_dual = { 0x7E1A0002, 0x1111, 0x2222, { 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0x02 } };
static const GUID tl_plain = { 0x7E1A0003, 0x1111, 0x2222, { 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0x03 } };
static const GUID tl_class = { 0x7E1A0004, 0x1111, 0x2222, { 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0x04 } };

static int make_tlb(void)
{
    /* header 54h, 3 type offsets, 15 segment entries, then the type infos
     * (3 x 64h), the GUIDs (4 x 24), the names, the strings */
    const int types = 3, seg = 0x54 + 4 * types, ti = seg + 15 * 16, gt = ti + 3 * 0x64, nt = gt + 4 * 24;
    static const char *names[] = { "TlTestLib", "ITlDual", "ITlPlain", "TlClass" };
    int no[4], n = nt;
    memset(tlb, 0, sizeof tlb);
    for (int i = 0; i < 4; i++) {
        int len = (int)strlen(names[i]);
        no[i] = n - nt;
        p32(n, (DWORD)-1);
        p32(n + 4, (DWORD)-1);
        tlb[n + 8] = (BYTE)len;
        memcpy(tlb + n + 12, names[i], len);
        n += (12 + len + 3) & ~3;
    }
    int st = n;
    static const char doc[] = "Test Type Library";
    tlb[n] = sizeof doc - 1;
    memcpy(tlb + n + 2, doc, sizeof doc - 1);
    n += (2 + sizeof doc - 1 + 3) & ~3;
    memcpy(tlb, "MSFT", 4);
    p32(0x04, 0x00010002);
    p32(0x08, 0);                       /* the library's GUID */
    p32(0x0C, 0);                       /* lcid */
    p32(0x14, SYS_WIN32);
    p32(0x18, 1 | 2 << 16);             /* 1.2 */
    p32(0x1C, LIBFLAG_FHASDISKIMAGE);
    p32(0x20, types);
    p32(0x24, 0);                       /* doc string */
    p32(0x2C, 77);                      /* help context */
    p32(0x38, (DWORD)no[0]);
    p32(0x3C, (DWORD)-1);
    p32(0x40, (DWORD)-1);
    p32(0x4C, (DWORD)-1);
    for (int i = 0; i < 15; i++) {
        int o = seg + 16 * i;
        p32(o, (DWORD)-1);
        p32(o + 4, 0);
        p32(o + 8, (DWORD)-1);
        p32(o + 12, 0x0F);
    }
    p32(seg + 0 * 16, ti), p32(seg + 0 * 16 + 4, 3 * 0x64);
    p32(seg + 5 * 16, gt), p32(seg + 5 * 16 + 4, 4 * 24);
    p32(seg + 7 * 16, nt), p32(seg + 7 * 16 + 4, st - nt);
    p32(seg + 8 * 16, st), p32(seg + 8 * 16 + 4, n - st);
    const GUID *g[4] = { &tl_lib, &tl_dual, &tl_plain, &tl_class };
    for (int i = 0; i < 4; i++) {
        memcpy(tlb + gt + 24 * i, g[i], 16);
        p32(gt + 24 * i + 16, (DWORD)-1);
        p32(gt + 24 * i + 20, (DWORD)-1);
    }
    static const struct { int kind, flags; } t[3] = {
        { TKIND_DISPATCH, TYPEFLAG_FDUAL | TYPEFLAG_FDISPATCHABLE | TYPEFLAG_FOLEAUTOMATION },
        { TKIND_INTERFACE, 0 },
        { TKIND_COCLASS, TYPEFLAG_FCANCREATE },
    };
    for (int i = 0; i < 3; i++) {
        int o = ti + 0x64 * i;
        p32(0x54 + 4 * i, (DWORD)(0x64 * i));
        p32(o + 0x00, (DWORD)t[i].kind);
        p32(o + 0x18, (DWORD)(i == 0 ? 3 | 1 << 16 : 0));   /* 3 functions, 1 variable */
        p32(o + 0x2C, (DWORD)(24 * (i + 1)));
        p32(o + 0x30, (DWORD)t[i].flags);
        p32(o + 0x34, (DWORD)no[i + 1]);
        p32(o + 0x38, 1);
        p32(o + 0x3C, (DWORD)-1);
        p32(o + 0x4C, (DWORD)(i == 0 ? 1 | 28 << 16 : 0));  /* 1 implemented, vtable 28 bytes */
        p32(o + 0x50, 4);
    }
    return n;
}

static int reg_text(const char *key, const char *value, char *out, int cap)
{
    HKEY k;
    DWORD n = (DWORD)cap, type = 0;
    out[0] = 0;
    if (RegOpenKeyExA(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &k))
        return 0;
    LONG r = RegQueryValueExA(k, value, NULL, &type, (BYTE *)out, &n);
    RegCloseKey(k);
    return !r && type == REG_SZ;
}

static int reg_has(const char *key)
{
    HKEY k;
    if (RegOpenKeyExA(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &k))
        return 0;
    RegCloseKey(k);
    return 1;
}

static int wieq(const WCHAR *a, const WCHAR *b)
{
    for (;; a++, b++) {
        WCHAR x = *a >= 'a' && *a <= 'z' ? *a - 32 : *a, y = *b >= 'a' && *b <= 'z' ? *b - 32 : *b;
        if (x != y)
            return 0;
        if (!x)
            return 1;
    }
}

/* 29: what MFC 6 and later programs (Worms Armageddon) take from OLE32,
 * OLEAUT32, SHLWAPI and OLEDLG: a compound file in memory, the message
 * filter, dates, colours, path helpers and the OLE dialogs by ordinal */
static void mfc_bits(void)
{
    ILockBytes *lb = NULL;
    HRESULT hr = CreateILockBytesOnHGlobal(NULL, TRUE, &lb);
    CHECK(29, hr == S_OK && lb, "CreateILockBytesOnHGlobal", hr);
    IStorage *stg = NULL;
    hr = StgCreateDocfileOnILockBytes(lb, STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, &stg);
    CHECK(29, hr == S_OK && stg, "StgCreateDocfileOnILockBytes", hr);
    IStream *st = NULL;
    hr = IStorage_CreateStream(stg, L"Worms", STGM_CREATE | STGM_READWRITE | STGM_SHARE_EXCLUSIVE, 0, 0, &st);
    CHECK(29, hr == S_OK && st, "CreateStream on the lock bytes", hr);
    ULONG put = 0;
    IStream_Write(st, "armageddon", 10, &put);
    IStream_Release(st);
    hr = IStorage_Commit(stg, STGC_DEFAULT);
    CHECK(29, hr == S_OK && put == 10, "Commit", hr);
    IStorage_Release(stg);
    HGLOBAL g = NULL;
    hr = GetHGlobalFromILockBytes(lb, &g);
    CHECK(29, hr == S_OK && g && GlobalSize(g) >= 512, "GetHGlobalFromILockBytes", GlobalSize(g));
    STATSTG ss;
    hr = ILockBytes_Stat(lb, &ss, STATFLAG_NONAME);
    CHECK(29, hr == S_OK && ss.cbSize.QuadPart >= 512, "ILockBytes Stat", ss.cbSize.LowPart);
    stg = NULL;
    hr = StgOpenStorageOnILockBytes(lb, NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, NULL, 0, &stg);
    CHECK(29, hr == S_OK && stg, "StgOpenStorageOnILockBytes", hr);
    st = NULL;
    hr = IStorage_OpenStream(stg, L"Worms", NULL, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st);
    CHECK(29, hr == S_OK && st, "OpenStream", hr);
    char buf[16] = { 0 };
    ULONG got = 0;
    IStream_Read(st, buf, sizeof buf, &got);
    CHECK(29, got == 10 && !memcmp(buf, "armageddon", 10), "read back", got);
    IStream_Release(st);
    IStorage_Release(stg);
    CHECK(29, ILockBytes_Release(lb) == 0, "ILockBytes Release", 0);

    LPMESSAGEFILTER old = (LPMESSAGEFILTER)1;
    CHECK(29, CoRegisterMessageFilter(NULL, &old) == S_OK && !old, "CoRegisterMessageFilter", 0);

    SYSTEMTIME t = { 2000, 1, 6, 1, 12, 30, 0, 0 }, t2;
    double d = 0;
    CHECK(29, SystemTimeToVariantTime(&t, &d) && d > 36526.52 && d < 36526.53, "SystemTimeToVariantTime", (long)d);
    CHECK(29, VariantTimeToSystemTime(-1.25, &t2) && t2.wYear == 1899 && t2.wMonth == 12 && t2.wDay == 29 &&
              t2.wHour == 6 && t2.wDayOfWeek == 5, "VariantTimeToSystemTime", t2.wDay);
    USHORT dd, dt;
    CHECK(29, VariantTimeToDosDateTime(d, &dd, &dt) && dd == ((20 << 9) | (1 << 5) | 1) && dt == ((12 << 11) | (30 << 5)),
          "VariantTimeToDosDateTime", dd);
    COLORREF c = 0;
    CHECK(29, OleTranslateColor(0x80000000 | COLOR_WINDOW, NULL, &c) == S_OK && c == GetSysColor(COLOR_WINDOW),
          "OleTranslateColor", c);
    CHECK(29, OleTranslateColor(0x7F000000, NULL, &c) == E_INVALIDARG, "OleTranslateColor bad", 0);

    HMODULE sh = LoadLibraryA("SHLWAPI.DLL");
    CHECK(29, sh != NULL, "SHLWAPI.DLL", GetLastError());
    BOOL (WINAPI *unc)(LPCSTR) = (void *)GetProcAddress(sh, "PathIsUNCA");
    LPSTR (WINAPI *fname)(LPCSTR) = (void *)GetProcAddress(sh, "PathFindFileNameA");
    LPSTR (WINAPI *ext)(LPCSTR) = (void *)GetProcAddress(sh, "PathFindExtensionA");
    BOOL (WINAPI *root)(LPSTR) = (void *)GetProcAddress(sh, "PathStripToRootA");
    BOOL (WINAPI *spec)(LPSTR) = (void *)GetProcAddress(sh, "PathRemoveFileSpecA");
    LPSTR (WINAPI *comb)(LPSTR, LPCSTR, LPCSTR) = (void *)GetProcAddress(sh, "PathCombineA");
    BOOL (WINAPI *match)(LPCSTR, LPCSTR) = (void *)GetProcAddress(sh, "PathMatchSpecA");
    CHECK(29, unc && fname && ext && root && spec && comb && match, "SHLWAPI exports", 0);
    /* StrToInt and StrToIntEx as on Windows 98 SE: only the second skips
     * what stands in front */
    int (WINAPI *toia)(LPCSTR) = (void *)GetProcAddress(sh, "StrToIntA");
    int (WINAPI *toiw)(LPCWSTR) = (void *)GetProcAddress(sh, "StrToIntW");
    BOOL (WINAPI *exa)(LPCSTR, DWORD, int *) = (void *)GetProcAddress(sh, "StrToIntExA");
    BOOL (WINAPI *exw)(LPCWSTR, DWORD, int *) = (void *)GetProcAddress(sh, "StrToIntExW");
    CHECK(29, toia && toiw && exa && exw, "StrToInt exports", 0);
    static const struct { const char *s; int v, ok, ex, hex; } ti[] = {
        { "12abc", 12, 1, 12, 12 }, { "-12", -12, 1, -12, -12 }, { " 12", 0, 1, 12, 12 }, { "+12", 0, 1, 12, 12 },
        { "\n\t-7", 0, 1, -7, -7 }, { "\r12", 0, 0, 0, 0 }, { "-0x1F", 0, 1, 0, 31 }, { "- 1", 0, 0, 0, 0 }, { "", 0, 0, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof ti / sizeof *ti; i++) {
        WCHAR w[16];
        int v[4] = { -1, -1, -1, -1 };
        MultiByteToWideChar(CP_ACP, 0, ti[i].s, -1, w, 16);
        CHECK(29, toia(ti[i].s) == ti[i].v && toiw(w) == ti[i].v, "StrToInt", i);
        CHECK(29, exa(ti[i].s, 0, &v[0]) == ti[i].ok && exw(w, 0, &v[1]) == ti[i].ok && exa(ti[i].s, 1, &v[2]) == ti[i].ok &&
                  exw(w, 1, &v[3]) == ti[i].ok && v[0] == ti[i].ex && v[1] == ti[i].ex && v[2] == ti[i].hex && v[3] == ti[i].hex,
              "StrToIntEx", i);
    }
    CHECK(29, unc("\\\\srv\\share") && !unc("C:\\WA"), "PathIsUNCA", 0);
    CHECK(29, !strcmp(fname("C:\\WA\\WA.EXE"), "WA.EXE"), "PathFindFileNameA", 0);
    CHECK(29, !strcmp(ext("C:\\W.A\\README"), "") && !strcmp(ext("A.B.TXT"), ".TXT"), "PathFindExtensionA", 0);
    char p[MAX_PATH] = "C:\\WA\\DATA\\GFX";
    CHECK(29, spec(p) && !strcmp(p, "C:\\WA\\DATA"), "PathRemoveFileSpecA", 0);
    CHECK(29, root(p) && !strcmp(p, "C:\\"), "PathStripToRootA", 0);
    CHECK(29, comb(p, "C:\\WA\\DATA", "..\\USER\\.\\X.WAG") && !strcmp(p, "C:\\WA\\USER\\X.WAG"), "PathCombineA", 0);
    CHECK(29, match("LEVEL.BMP", "*.png;*.bmp") && !match("LEVEL.BMP", "*.png"), "PathMatchSpecA", 0);

    HMODULE od = LoadLibraryA("OLEDLG.DLL");
    UINT (WINAPI *busy)(void *) = od ? (void *)GetProcAddress(od, (LPCSTR)8) : NULL;
    CHECK(29, busy && busy(NULL) == 2, "OleUIBusyA (ordinal 8) cancels", 0);
    FreeLibrary(od);
    FreeLibrary(sh);
}

/* a BSTR against text; frees it */
static int bstr_is(BSTR b, const WCHAR *want)
{
    int same = b && !lstrcmpW(b, want);
    SysFreeString(b);
    return same;
}

static DWORD WINAPI no_error_info(LPVOID arg)
{
    IErrorInfo *e;
    return GetErrorInfo(0, &e) == S_FALSE;
}

/* the VarXFromY conversions in US English whatever the user's settings
 * are, and CreateErrorInfo's object */
static void conversions(void)
{
    const LCID us = MAKELCID(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), SORT_DEFAULT);
    const ULONG f = LOCALE_NOUSEROVERRIDE;
    static const struct { double v; const WCHAR *s; } reals[] = {
        { 0, L"0" }, { 0.1, L"0.1" }, { -1234.5, L"-1234.5" }, { 1.0 / 3, L"0.333333333333333" }, { 100, L"100" },
        { 1e15, L"1E+15" }, { 0.0001, L"0.0001" }, { 0.00001, L"1E-05" }, { 1.5e300, L"1.5E+300" },
        { 123456789012345.0, L"123456789012345" }, { 0.99999999999999994, L"1" },
    };
    BSTR b;
    double d = 0;
    for (int i = 0; i < (int)(sizeof reals / sizeof *reals); i++) {
        CHECK(32, VarBstrFromR8(reals[i].v, us, f, &b) == S_OK && bstr_is(b, reals[i].s), "VarBstrFromR8", i);
        CHECK(32, VarR8FromStr(reals[i].s, us, f, &d) == S_OK &&
                  d - reals[i].v <= 1e-14 * (d < 0 ? -d : d) && reals[i].v - d <= 1e-14 * (d < 0 ? -d : d),
              "VarR8FromStr", i);
    }
    CHECK(32, VarR8FromStr(L" $1,234.25- ", us, f, &d) == S_OK && d == -1234.25, "VarR8FromStr money", (long)d);
    CHECK(32, VarR8FromStr(L"(7)", us, f, &d) == S_OK && d == -7, "VarR8FromStr (7)", (long)d);
    CHECK(32, VarR8FromStr(L"12x", us, f, &d) == DISP_E_TYPEMISMATCH, "VarR8FromStr 12x", 0);
    CHECK(32, VarR8FromStr(L"1e999", us, f, &d) == DISP_E_OVERFLOW, "VarR8FromStr 1e999", 0);
    CHECK(32, VarBstrFromR4(0.1f, us, f, &b) == S_OK && bstr_is(b, L"0.1"), "VarBstrFromR4", 0);
    CHECK(32, VarBstrFromI2(-32768, us, f, &b) == S_OK && bstr_is(b, L"-32768"), "VarBstrFromI2", 0);
    CHECK(32, VarBstrFromI4(-2147483647 - 1, us, f, &b) == S_OK && bstr_is(b, L"-2147483648"), "VarBstrFromI4", 0);

    CY c;
    CHECK(32, VarCyFromI4(-3, &c) == S_OK && c.int64 == -30000, "VarCyFromI4", c.Lo);
    CHECK(32, VarCyFromStr(L"$1,234.56785", us, f, &c) == S_OK && c.int64 == 12345678, "VarCyFromStr", c.Lo);
    CHECK(32, VarBstrFromCy(c, us, f, &b) == S_OK && bstr_is(b, L"1234.5678"), "VarBstrFromCy", 0);
    c.int64 = -500;
    CHECK(32, VarBstrFromCy(c, us, f, &b) == S_OK && bstr_is(b, L"-0.05"), "VarBstrFromCy -0.05", 0);
    CHECK(32, VarCyFromStr(L"1e16", us, f, &c) == DISP_E_OVERFLOW, "VarCyFromStr 1e16", 0);

    /* 6 January 2000 is day 36531 */
    static const WCHAR *const dates[] = {
        L"1/6/2000 6:00 PM", L"2000-01-06 18:00", L"January 6, 2000 18:00:00", L"6 Jan 00 6 pm",
    };
    for (int i = 0; i < 4; i++)
        CHECK(32, VarDateFromStr(dates[i], us, f, &d) == S_OK && d == 36531.75, "VarDateFromStr", i);
    CHECK(32, VarDateFromStr(L"06:00", us, f, &d) == S_OK && d == 0.25, "VarDateFromStr time", (long)d);
    CHECK(32, VarDateFromStr(L"2/30/2000", us, f, &d) == DISP_E_TYPEMISMATCH, "VarDateFromStr 30 February", 0);
    CHECK(32, VarBstrFromDate(36531.75, us, f, &b) == S_OK && b && VarDateFromStr(b, us, f, &d) == S_OK && d == 36531.75,
          "VarBstrFromDate", (long)d);
    SysFreeString(b);

    CHECK(32, LHashValOfNameSys(SYS_WIN32, us, L"Name") == LHashValOfNameSys(SYS_WIN32, us, L"NAME") &&
              LHashValOfNameSys(SYS_WIN32, us, L"Name") != LHashValOfNameSys(SYS_WIN32, us, L"Mane"),
          "LHashValOfNameSys", 0);

    LONG i4 = 0;
    SHORT i2 = 0;
    FLOAT r4 = 0;
    CHECK(32, VarI4FromStr(L"-2147483648", us, f, &i4) == S_OK && i4 == (LONG)0x80000000, "VarI4FromStr", i4);
    CHECK(32, VarI4FromStr(L"2.5", us, f, &i4) == S_OK && i4 == 2, "VarI4FromStr to even", i4);
    CHECK(32, VarI4FromStr(L"2147483648", us, f, &i4) == DISP_E_OVERFLOW, "VarI4FromStr overflow", 0);
    CHECK(32, VarI2FromStr(L"32767", us, f, &i2) == S_OK && i2 == 32767, "VarI2FromStr", i2);
    CHECK(32, VarI2FromStr(L"32768", us, f, &i2) == DISP_E_OVERFLOW, "VarI2FromStr overflow", 0);
    CHECK(32, VarR4FromStr(L"0.25", us, f, &r4) == S_OK && r4 == 0.25f, "VarR4FromStr", 0);
    CHECK(32, VarI4FromR8(3.5, &i4) == S_OK && i4 == 4, "VarI4FromR8", i4);
    /* the last dimension of a 2 by 3 array becomes 2, then 4 */
    SAFEARRAYBOUND sb[2] = { { 2, 0 }, { 3, 1 } }, nb = { 2, 1 };
    SAFEARRAY *sa = SafeArrayCreate(VT_I4, 2, sb);
    LONG ix[2] = { 1, 2 }, val = 77;
    CHECK(32, sa && SafeArrayPutElement(sa, ix, &val) == S_OK && SafeArrayRedim(sa, &nb) == S_OK, "SafeArrayRedim", 0);
    val = 0;
    CHECK(32, SafeArrayGetElement(sa, ix, &val) == S_OK && val == 77, "an element after SafeArrayRedim", val);
    nb.cElements = 4;
    CHECK(32, SafeArrayRedim(sa, &nb) == S_OK && SafeArrayGetElement(sa, ix, &val) == S_OK && val == 77,
          "SafeArrayRedim to more", val);
    ix[1] = 4;
    CHECK(32, SafeArrayGetElement(sa, ix, &val) == S_OK && val == 0, "a new element", val);
    SafeArrayDestroy(sa);
    /* first argument by position, second by its number */
    VARIANTARG av[2], one;
    DISPID named = 1;
    DISPPARAMS dp = { av, &named, 2, 1 };
    V_VT(&av[0]) = VT_I4; V_I4(&av[0]) = 20;
    V_VT(&av[1]) = VT_I2; V_I2(&av[1]) = 10;
    VariantInit(&one);
    CHECK(32, DispGetParam(&dp, 0, VT_I4, &one, NULL) == S_OK && V_I4(&one) == 10, "DispGetParam by position", V_I4(&one));
    CHECK(32, DispGetParam(&dp, 1, VT_I4, &one, NULL) == S_OK && V_I4(&one) == 20, "DispGetParam by number", V_I4(&one));
    CHECK(32, DispGetParam(&dp, 2, VT_I4, &one, NULL) == DISP_E_PARAMNOTFOUND, "DispGetParam without one", 0);

    ICreateErrorInfo *ce = NULL;
    IErrorInfo *e = NULL, *got = NULL;
    DWORD help = 0, other = 0;
    CHECK(32, CreateErrorInfo(&ce) == S_OK && ce, "CreateErrorInfo", 0);
    ICreateErrorInfo_SetDescription(ce, L"went wrong");
    ICreateErrorInfo_SetHelpContext(ce, 77);
    CHECK(32, ICreateErrorInfo_QueryInterface(ce, &IID_IErrorInfo, (void **)&e) == S_OK, "IErrorInfo", 0);
    ICreateErrorInfo_Release(ce);
    CHECK(32, SetErrorInfo(0, e) == S_OK, "SetErrorInfo", 0);
    HANDLE t = CreateThread(NULL, 0, no_error_info, NULL, 0, &other);
    WaitForSingleObject(t, INFINITE);
    GetExitCodeThread(t, &other);
    CloseHandle(t);
    CHECK(32, other == 1, "GetErrorInfo in another thread", other);
    CHECK(32, GetErrorInfo(0, &got) == S_OK && got == e, "GetErrorInfo", 0);
    CHECK(32, IErrorInfo_GetDescription(got, &b) == S_OK && bstr_is(b, L"went wrong"), "GetDescription", 0);
    CHECK(32, IErrorInfo_GetHelpContext(got, &help) == S_OK && help == 77, "GetHelpContext", help);
    IErrorInfo_Release(got);
    CHECK(32, IErrorInfo_Release(e) == 0, "the last reference", 0);
    CHECK(32, GetErrorInfo(0, &got) == S_FALSE && !got, "GetErrorInfo again", 0);
}

static void typelibs(void)
{
    static const char path[] = "C:\\COMTL.TLB";
    static const WCHAR wpath[] = L"C:\\COMTL.TLB";
    static const char lib[] = "TypeLib\\{7E1A0001-1111-2222-3344-556677889901}";
    static const char dual[] = "Interface\\{7E1A0002-1111-2222-3344-556677889902}";
    char v[MAX_PATH], key[160];
    ITypeLib *tl = NULL, *tl2 = NULL;
    ITypeInfo *ti = NULL;
    HRESULT hr;

    hr = LoadTypeLib(L"C:\\NOSUCH.TLB", &tl);
    CHECK(28, hr == TYPE_E_CANTLOADLIBRARY && !tl, "LoadTypeLib of a missing file", hr);
    int len = make_tlb();
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    DWORD w = 0;
    CHECK(28, f != INVALID_HANDLE_VALUE && WriteFile(f, tlb, (DWORD)len, &w, NULL) && w == (DWORD)len, "write COMTL.TLB",
          GetLastError());
    CloseHandle(f);

    hr = LoadTypeLibEx(wpath, REGKIND_NONE, &tl);
    CHECK(28, hr == S_OK && tl, "LoadTypeLibEx", hr);
    CHECK(28, ITypeLib_GetTypeInfoCount(tl) == 3, "GetTypeInfoCount", ITypeLib_GetTypeInfoCount(tl));
    TLIBATTR *la = NULL;
    hr = ITypeLib_GetLibAttr(tl, &la);
    CHECK(28, hr == S_OK && IsEqualGUID(&la->guid, &tl_lib) && la->wMajorVerNum == 1 && la->wMinorVerNum == 2 &&
                  la->syskind == SYS_WIN32 && la->wLibFlags == LIBFLAG_FHASDISKIMAGE,
          "GetLibAttr", hr);
    ITypeLib_ReleaseTLibAttr(tl, la);
    BSTR name = NULL, doc = NULL;
    DWORD ctx = 0;
    hr = ITypeLib_GetDocumentation(tl, -1, &name, &doc, &ctx, NULL);
    CHECK(28, hr == S_OK && name && !wcscmp(name, L"TlTestLib") && doc && !wcscmp(doc, L"Test Type Library") && ctx == 77,
          "GetDocumentation of the library", hr);
    SysFreeString(name);
    SysFreeString(doc);
    TYPEKIND kind = 0;
    hr = ITypeLib_GetTypeInfoType(tl, 2, &kind);
    CHECK(28, hr == S_OK && kind == TKIND_COCLASS, "GetTypeInfoType", kind);
    hr = ITypeLib_GetTypeInfoOfGuid(tl, &tl_dual, &ti);
    CHECK(28, hr == S_OK && ti, "GetTypeInfoOfGuid", hr);
    TYPEATTR *ta = NULL;
    hr = ITypeInfo_GetTypeAttr(ti, &ta);
    CHECK(28, hr == S_OK && IsEqualGUID(&ta->guid, &tl_dual) && ta->typekind == TKIND_DISPATCH && ta->cFuncs == 3 &&
                  ta->cVars == 1 && ta->cImplTypes == 1 && ta->cbSizeVft == 28 && (ta->wTypeFlags & TYPEFLAG_FDUAL),
          "GetTypeAttr", hr);
    ITypeInfo_ReleaseTypeAttr(ti, ta);
    name = NULL;
    hr = ITypeInfo_GetDocumentation(ti, MEMBERID_NIL, &name, NULL, NULL, NULL);
    CHECK(28, hr == S_OK && name && !wcscmp(name, L"ITlDual"), "ITypeInfo GetDocumentation", hr);
    SysFreeString(name);
    hr = ITypeInfo_GetContainingTypeLib(ti, &tl2, NULL);
    CHECK(28, hr == S_OK && tl2 == tl, "GetContainingTypeLib", hr);
    ITypeLib_Release(tl2);
    ITypeInfo_Release(ti);
    hr = ITypeLib_GetTypeInfoOfGuid(tl, &CLSID_ComTest, &ti);
    CHECK(28, hr == TYPE_E_ELEMENTNOTFOUND, "GetTypeInfoOfGuid of another GUID", hr);

    /* RegisterTypeLib: the library's keys, the dual interface only */
    hr = RegisterTypeLib(tl, (LPOLESTR)wpath, NULL);
    CHECK(28, hr == S_OK, "RegisterTypeLib", hr);
    ITypeLib_Release(tl);
    snprintf(key, sizeof key, "%s\\1.2", lib);
    CHECK(28, reg_text(key, NULL, v, sizeof v) && !strcmp(v, "Test Type Library"), "TypeLib key", 0);
    snprintf(key, sizeof key, "%s\\1.2\\0\\win32", lib);
    CHECK(28, reg_text(key, NULL, v, sizeof v) && !_stricmp(v, path), "win32 path", 0);
    snprintf(key, sizeof key, "%s\\1.2\\FLAGS", lib);
    CHECK(28, reg_text(key, NULL, v, sizeof v) && !strcmp(v, "8"), "FLAGS", 0);
    snprintf(key, sizeof key, "%s\\1.2\\HELPDIR", lib);
    CHECK(28, reg_has(key), "HELPDIR", 0);
    CHECK(28, reg_text(dual, NULL, v, sizeof v) && !strcmp(v, "ITlDual"), "Interface key", 0);
    snprintf(key, sizeof key, "%s\\ProxyStubClsid32", dual);
    CHECK(28, reg_text(key, NULL, v, sizeof v) && !strcmp(v, "{00020424-0000-0000-C000-000000000046}"),
          "ProxyStubClsid32", 0);
    snprintf(key, sizeof key, "%s\\TypeLib", dual);
    CHECK(28, reg_text(key, NULL, v, sizeof v) && !strcmp(v, "{7E1A0001-1111-2222-3344-556677889901}") &&
                  reg_text(key, "Version", v, sizeof v) && !strcmp(v, "1.2"),
          "Interface TypeLib", 0);
    CHECK(28, !reg_has("Interface\\{7E1A0003-1111-2222-3344-556677889903}"), "plain interface not registered", 0);
    CHECK(28, !reg_has("Interface\\{7E1A0004-1111-2222-3344-556677889904}"), "coclass not registered", 0);

    /* through the registry: a lower minor version and another language */
    BSTR p = NULL;
    hr = QueryPathOfRegTypeLib(&tl_lib, 1, 0, 0x409, &p);
    CHECK(28, hr == S_OK && p && wieq(p, wpath), "QueryPathOfRegTypeLib", hr);
    SysFreeString(p);
    hr = QueryPathOfRegTypeLib(&tl_lib, 1, 3, 0, &p);
    CHECK(28, hr == TYPE_E_LIBNOTREGISTERED, "QueryPathOfRegTypeLib of a newer version", hr);
    hr = LoadRegTypeLib(&tl_lib, 1, 2, 0, &tl);
    CHECK(28, hr == S_OK && tl, "LoadRegTypeLib", hr);
    ITypeLib_Release(tl);

    hr = UnRegisterTypeLib(&tl_lib, 1, 2, 0, SYS_WIN32);
    CHECK(28, hr == S_OK, "UnRegisterTypeLib", hr);
    CHECK(28, !reg_has(lib) && !reg_has(dual), "keys removed", 0);
    hr = LoadRegTypeLib(&tl_lib, 1, 2, 0, &tl);
    CHECK(28, hr == TYPE_E_LIBNOTREGISTERED, "LoadRegTypeLib after UnRegisterTypeLib", hr);
    DeleteFileA(path);
}

/* 30: a shell link as installers make one (Diablo's): CLSID_ShellLink,
 * IShellLink::Set*, IPersistFile::Save; then loaded back. 31: the desktop
 * folder lists the drives. */
/* Control Panel, item id of My Computer's folder mf, two from the desktop:
 * no path, a folder, its applets, the name it is parsed by */
static void control_panel(IShellFolder *desk, IShellFolder *mf, LPCITEMIDLIST two, LPCITEMIDLIST id)
{
    IShellFolder *cf = NULL;
    IEnumIDList *en = NULL;
    LPITEMIDLIST l = NULL, applet;
    SFGAOF at = ~(SFGAOF)0;
    SHFILEINFOA fi;
    STRRET sr;
    char buf[MAX_PATH];
    CHECK(31, !SHGetPathFromIDListA(two, buf) && !buf[0], "Control Panel has no path", 0);
    HRESULT hr = IShellFolder_GetAttributesOf(mf, 1, &id, &at);
    CHECK(31, hr == S_OK && at == (SFGAO_FOLDER | SFGAO_CANLINK), "attributes of Control Panel", at);
    memset(&fi, 0, sizeof fi);
    CHECK(31, SHGetFileInfoA((LPCSTR)two, 0, &fi, sizeof fi, SHGFI_PIDL | SHGFI_DISPLAYNAME | SHGFI_TYPENAME | SHGFI_ICON) &&
              fi.hIcon && fi.szDisplayName[0] && !strcmp(fi.szTypeName, "File Folder"), "SHGetFileInfo of Control Panel", 0);
    DestroyIcon(fi.hIcon);
    hr = IShellFolder_GetDisplayNameOf(mf, id, SHGDN_FORPARSING, &sr);
    CHECK(31, hr == S_OK && !strcmp(sr.cStr, fi.szDisplayName), "name of Control Panel", hr);
    hr = SHGetSpecialFolderLocation(NULL, CSIDL_CONTROLS, &l);
    CHECK(31, hr == S_OK && ILIsEqual(l, two), "CSIDL_CONTROLS", hr);
    CoTaskMemFree(l);
    l = NULL;
    hr = IShellFolder_ParseDisplayName(desk, NULL, NULL,
        L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}\\::{21ec2020-3aea-1069-a2dd-08002b30309d}", NULL, &l, NULL);
    CHECK(31, hr == S_OK && ILIsEqual(l, two), "Control Panel by its class", hr);
    CoTaskMemFree(l);
    hr = IShellFolder_ParseDisplayName(desk, NULL, NULL, L"::{21EC2020-3AEA-1069-A2DD-08002B30309D}", NULL, &l, NULL);
    CHECK(31, hr == E_INVALIDARG, "Control Panel is not on the desktop", hr);

    hr = IShellFolder_BindToObject(mf, id, NULL, &IID_IShellFolder, (void **)&cf);
    CHECK(31, hr == S_OK && cf, "bind to Control Panel", hr);
    if (!cf)
        return;
    int n = 0;
    hr = IShellFolder_EnumObjects(cf, NULL, SHCONTF_FOLDERS | SHCONTF_NONFOLDERS, &en);
    CHECK(31, hr == S_OK && en, "EnumObjects of Control Panel", hr);
    while (IEnumIDList_Next(en, 1, &applet, NULL) == S_OK) {
        n++;
        at = ~(SFGAOF)0;
        IShellFolder_GetAttributesOf(cf, 1, (LPCITEMIDLIST *)&applet, &at);
        l = ILCombine(two, applet);
        memset(&fi, 0, sizeof fi);
        SHGetFileInfoA((LPCSTR)l, 0, &fi, sizeof fi, SHGFI_PIDL | SHGFI_DISPLAYNAME | SHGFI_ICON);
        hr = IShellFolder_GetDisplayNameOf(cf, applet, SHGDN_NORMAL, &sr);
        CHECK(31, hr == S_OK && at == SFGAO_CANLINK && fi.hIcon && !strcmp(sr.cStr, fi.szDisplayName) &&
                  !SHGetPathFromIDListA(l, buf), "an applet", at);
        DestroyIcon(fi.hIcon);
        CoTaskMemFree(l);
        CoTaskMemFree(applet);
    }
    CHECK(31, n == 8, "the applets", n);
    IEnumIDList_Release(en);
    IShellFolder_Release(cf);
}

static void shell_bits(void)
{
    static const WCHAR wpath[] = L"C:\\COMLINK.LNK";
    IShellLinkA *sl = NULL;
    IPersistFile *pf = NULL;
    char buf[MAX_PATH];
    HRESULT hr;

    CHECK(30, SUCCEEDED(CoInitialize(NULL)), "CoInitialize", 0);
    hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&sl);
    CHECK(30, hr == S_OK && sl, "CoCreateInstance(CLSID_ShellLink)", hr);
    IShellLinkA_SetPath(sl, "C:\\WINDOWS\\SHELL.EXE");
    IShellLinkA_SetArguments(sl, "/x 1");
    IShellLinkA_SetWorkingDirectory(sl, "C:\\WINDOWS");
    IShellLinkA_SetDescription(sl, "Shell");
    hr = IShellLinkA_QueryInterface(sl, &IID_IPersistFile, (void **)&pf);
    CHECK(30, hr == S_OK && pf, "IPersistFile", hr);
    hr = IPersistFile_Save(pf, wpath, TRUE);
    CHECK(30, hr == S_OK && GetFileAttributesA("C:\\COMLINK.LNK") != INVALID_FILE_ATTRIBUTES, "Save", hr);
    IPersistFile_Release(pf);
    IShellLinkA_Release(sl);
    SHFILEINFOA fi;
    memset(&fi, 0, sizeof fi);
    CHECK(30, SHGetFileInfoA("C:\\COMLINK.LNK", 0, &fi, sizeof fi, SHGFI_ATTRIBUTES) && (fi.dwAttributes & SFGAO_LINK),
          "SFGAO_LINK", fi.dwAttributes);

    sl = NULL;
    pf = NULL;
    CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkA, (void **)&sl);
    CHECK(30, sl && IShellLinkA_QueryInterface(sl, &IID_IPersistFile, (void **)&pf) == S_OK, "a second link", 0);
    hr = IPersistFile_Load(pf, wpath, STGM_READ);
    CHECK(30, hr == S_OK, "Load", hr);
    buf[0] = 0;
    IShellLinkA_GetPath(sl, buf, sizeof buf, NULL, 0);
    CHECK(30, !lstrcmpiA(buf, "C:\\WINDOWS\\SHELL.EXE"), "GetPath after Load", 0);
    IShellLinkA_GetArguments(sl, buf, sizeof buf);
    CHECK(30, !strcmp(buf, "/x 1"), "GetArguments after Load", 0);
    IShellLinkA_GetWorkingDirectory(sl, buf, sizeof buf);
    CHECK(30, !lstrcmpiA(buf, "C:\\WINDOWS"), "GetWorkingDirectory after Load", 0);
    IPersistFile_Release(pf);
    IShellLinkA_Release(sl);
    DeleteFileA("C:\\COMLINK.LNK");

    IShellFolder *desk = NULL;
    IEnumIDList *en = NULL;
    hr = SHGetDesktopFolder(&desk);
    CHECK(31, hr == S_OK && desk, "SHGetDesktopFolder", hr);
    hr = IShellFolder_EnumObjects(desk, NULL, SHCONTF_FOLDERS, &en);
    CHECK(31, hr == S_OK && en, "EnumObjects", hr);
    int found_c = 0;
    LPITEMIDLIST id, mc = NULL;
    ULONG got;
    hr = SHGetSpecialFolderLocation(NULL, CSIDL_DRIVES, &mc);
    CHECK(31, hr == S_OK && mc && mc->mkid.cb, "CSIDL_DRIVES has an item", hr);
    /* setup programs look for My Computer among the desktop's folders */
    while (IEnumIDList_Next(en, 1, &id, &got) == S_OK && got == 1) {
        if (IShellFolder_CompareIDs(desk, 0, id, mc) == S_OK)
            found_c++;
        CoTaskMemFree(id);
    }
    CHECK(31, found_c == 1, "the desktop folder lists My Computer", found_c);
    IEnumIDList_Release(en);

    /* My Computer: not the desktop, no path, a folder with the drives;
     * a list joined by hand of its item and a drive's names the drive */
    IShellFolder *mf = NULL;
    SFGAOF at = SFGAO_FOLDER;
    CHECK(31, !SHGetPathFromIDListA(mc, buf), "My Computer has no path", 0);
    hr = IShellFolder_GetAttributesOf(desk, 1, (LPCITEMIDLIST *)&mc, &at);
    CHECK(31, hr == S_OK && at == SFGAO_FOLDER, "My Computer is a folder", at);
    hr = IShellFolder_BindToObject(desk, mc, NULL, &IID_IShellFolder, (void **)&mf);
    CHECK(31, hr == S_OK && mf, "bind to My Computer", hr);
    if (mf) {
        LPITEMIDLIST last = NULL;
        int controls = 0;
        found_c = 0;
        hr = IShellFolder_EnumObjects(mf, NULL, SHCONTF_FOLDERS, &en);
        CHECK(31, hr == S_OK && en, "EnumObjects of My Computer", hr);
        while (IEnumIDList_Next(en, 1, &id, &got) == S_OK && got == 1) {
            BYTE two[1024];
            memcpy(two, mc, mc->mkid.cb);
            memcpy(two + mc->mkid.cb, id, id->mkid.cb);
            memset(two + mc->mkid.cb + id->mkid.cb, 0, 2);
            if (SHGetPathFromIDListA((LPCITEMIDLIST)two, buf) && !lstrcmpiA(buf, "C:\\")) {
                /* the drive's label and letter, " (C:)" without a label */
                STRRET sr;
                SHFILEINFOA fi;
                found_c = 1;
                at = ~(SFGAOF)0;
                hr = IShellFolder_GetAttributesOf(mf, 1, (LPCITEMIDLIST *)&id, &at);
                CHECK(31, hr == S_OK && at == 0xF0000144, "attributes of C:", at);
                hr = IShellFolder_GetDisplayNameOf(mf, id, SHGDN_NORMAL, &sr);
                CHECK(31, hr == S_OK && sr.uType == STRRET_CSTR && lstrlenA(sr.cStr) >= 5 &&
                          !strcmp(sr.cStr + lstrlenA(sr.cStr) - 5, " (C:)"), "name of C:", hr);
                CHECK(31, SHGetFileInfoA("C:\\", 0, &fi, sizeof fi, SHGFI_DISPLAYNAME | SHGFI_ATTRIBUTES) &&
                          !strcmp(fi.szDisplayName, sr.cStr) && fi.dwAttributes == at, "SHGetFileInfo of C:", fi.dwAttributes);
            }
            if (!lstrcmpiA((char *)id->mkid.abID, "::{21EC2020-3AEA-1069-A2DD-08002B30309D}")) {
                controls++;
                control_panel(desk, mf, (LPCITEMIDLIST)two, id);
                CHECK(31, !last, "Control Panel is listed first", 0);
                CoTaskMemFree(id);
                continue;
            }
            /* by letter, a drive without a disk too */
            CHECK(31, !last || (short)IShellFolder_CompareIDs(mf, 0, last, id) < 0, "drives in order", 0);
            CoTaskMemFree(last);
            last = id;
        }
        CoTaskMemFree(last);
        CHECK(31, found_c, "My Computer lists C:\\", 0);
        CHECK(31, controls == 1, "My Computer lists Control Panel", controls);
        IEnumIDList_Release(en);
        IShellFolder_Release(mf);
    }
    CoTaskMemFree(mc);
    IShellFolder_Release(desk);
    CoUninitialize();
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "/T") || !strcmp(argv[i], "/t"))
            testmode = 1;
    printf("COMTEST: COM activation test running\n");
    void *p = (void *)1;
    HRESULT hr;

    /* 1: nothing works before CoInitialize */
    hr = CoCreateInstance(&CLSID_ComTest, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, &p);
    CHECK(1, hr == CO_E_NOTINITIALIZED && !p, "CoCreateInstance before CoInitialize", hr);
    DWORD cookie = 1;
    hr = CoRegisterClassObject(&CLSID_ComLocal, (IUnknown *)&local_fac, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie);
    CHECK(1, hr == CO_E_NOTINITIALIZED && !cookie, "CoRegisterClassObject before CoInitialize", hr);

    /* 2: CoInitialize counts, a thread keeps its model */
    hr = CoInitialize(NULL);
    CHECK(2, hr == S_OK, "CoInitialize", hr);
    hr = CoInitialize(NULL);
    CHECK(2, hr == S_FALSE, "second CoInitialize", hr);
    hr = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    CHECK(2, hr == RPC_E_CHANGED_MODE, "CoInitializeEx with another model", hr);
    CoUninitialize();

    /* 3: the server registers itself and is unloaded again */
    HMODULE h = LoadLibraryA("COMTDLL.DLL");
    CHECK(3, h != NULL, "LoadLibrary COMTDLL.DLL", GetLastError());
    HRESULT (WINAPI *reg)(void) = (HRESULT (WINAPI *)(void))(void *)GetProcAddress(h, "DllRegisterServer");
    CHECK(3, reg && reg() == S_OK, "DllRegisterServer", 0);
    FreeLibrary(h);
    CHECK(3, server() == NULL, "COMTDLL.DLL unloaded after registering", 0);

    /* 4: classes that cannot be made */
    static const CLSID nosuch = { 0x12345678, 0x9abc, 0xdef0, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    p = (void *)1;
    hr = CoCreateInstance(&nosuch, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, &p);
    CHECK(4, hr == REGDB_E_CLASSNOTREG && !p, "unregistered class", hr);
    hr = CoCreateInstance(&CLSID_ComTest, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, NULL);
    CHECK(4, hr == E_POINTER, "CoCreateInstance without a pointer", hr);
    hr = CoGetClassObject(&CLSID_ComTest, CLSCTX_INPROC_SERVER, NULL, &IID_IClassFactory, NULL);
    CHECK(4, hr == E_INVALIDARG, "CoGetClassObject without a pointer", hr);
    hr = CoCreateInstance(&CLSID_ComNoServer, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, &p);
    CHECK(4, hr == REGDB_E_CLASSNOTREG, "class without InprocServer32", hr);
    hr = CoCreateInstance(&CLSID_ComNoDll, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, &p);
    CHECK(4, hr == CO_E_DLLNOTFOUND, "server DLL missing", hr);
    hr = CoCreateInstance(&CLSID_ComNoEntry, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, &p);
    CHECK(4, hr == CO_E_ERRORINDLL, "server without DllGetClassObject", hr);
    CHECK(4, GetModuleHandleA("W32TDLL.DLL") == NULL, "that DLL is not kept", 0);
    hr = CoCreateInstance(&CLSID_ComTest, NULL, CLSCTX_LOCAL_SERVER, &IID_IUnknown, &p);
    CHECK(4, hr == REGDB_E_CLASSNOTREG, "no local servers", hr);
    CHECK(4, server() == NULL, "COMTDLL.DLL not loaded for a local server", 0);

    /* 5: an object from the server */
    IComTest *t = NULL;
    hr = CoCreateInstance(&CLSID_ComTest, NULL, CLSCTX_ALL, &IID_IComTest, (void **)&t);
    CHECK(5, hr == S_OK && t, "CoCreateInstance", hr);
    CHECK(5, add(t, 2, 3) == 5, "the object works", add(t, 2, 3));
    CHECK(5, server() != NULL, "COMTDLL.DLL loaded", 0);
    hr = CoCreateInstance(&CLSID_ComTest, (IUnknown *)t, CLSCTX_INPROC_SERVER, &IID_IUnknown, &p);
    CHECK(5, hr == CLASS_E_NOAGGREGATION && !p, "aggregation refused", hr);
    hr = CoCreateInstance(&CLSID_ComTest, NULL, CLSCTX_INPROC_SERVER, &IID_IStream, &p);
    CHECK(5, hr == E_NOINTERFACE && !p, "an interface the object lacks", hr);

    /* 6: CoGetClassObject, the server loaded once */
    IClassFactory *f = NULL, *f2 = NULL;
    LONG before = server_calls();
    hr = CoGetClassObject(&CLSID_ComTest, CLSCTX_INPROC_SERVER, NULL, &IID_IClassFactory, (void **)&f);
    CHECK(6, hr == S_OK && f, "CoGetClassObject", hr);
    hr = CoGetClassObject(&CLSID_ComTest, CLSCTX_INPROC_SERVER, NULL, &IID_IClassFactory, (void **)&f2);
    CHECK(6, hr == S_OK && f2 == f, "CoGetClassObject again", hr);
    CHECK(6, server_calls() == before + 2, "DllGetClassObject asked each time", server_calls());
    IClassFactory_Release(f2);

    /* 7: CoCreateInstanceEx with several interfaces */
    MULTI_QI q[3] = { { &IID_IComTest, NULL, 0 }, { &IID_IUnknown, NULL, 0 }, { &IID_IStream, NULL, 0 } };
    hr = CoCreateInstanceEx(&CLSID_ComTest, NULL, CLSCTX_INPROC_SERVER, NULL, 3, q);
    CHECK(7, hr == CO_S_NOTALLINTERFACES, "CoCreateInstanceEx", hr);
    CHECK(7, q[0].hr == S_OK && q[1].hr == S_OK && q[2].hr == E_NOINTERFACE && !q[2].pItf, "MULTI_QI results", q[2].hr);
    CHECK(7, q[0].pItf == q[1].pItf, "one object", 0);
    IUnknown_Release(q[0].pItf);
    IUnknown_Release(q[1].pItf);

    /* 8: TreatAs */
    CLSID c;
    hr = CoGetTreatAsClass(&CLSID_ComOld, &c);
    CHECK(8, hr == S_OK && IsEqualGUID(&c, &CLSID_ComTest), "CoGetTreatAsClass", hr);
    hr = CoGetTreatAsClass(&CLSID_ComTest, &c);
    CHECK(8, hr == S_FALSE && IsEqualGUID(&c, &CLSID_ComTest), "CoGetTreatAsClass without TreatAs", hr);
    IComTest *t2 = NULL;
    hr = CoCreateInstance(&CLSID_ComOld, NULL, CLSCTX_INPROC_SERVER, &IID_IComTest, (void **)&t2);
    CHECK(8, hr == S_OK && add(t2, 1, 1) == 2, "CoCreateInstance through TreatAs", hr);
    t2->lpVtbl->Release(t2);

    /* 9: unloading: not while an object, a factory or a lock lives */
    CoFreeUnusedLibraries();
    CHECK(9, server() != NULL, "kept while objects live", 0);
    t->lpVtbl->Release(t);
    IClassFactory_LockServer(f, TRUE);
    IClassFactory_Release(f);
    CoFreeUnusedLibraries();
    CHECK(9, server() != NULL, "kept while locked", 0);
    hr = CoGetClassObject(&CLSID_ComTest, CLSCTX_INPROC_SERVER, NULL, &IID_IClassFactory, (void **)&f);
    CHECK(9, hr == S_OK, "CoGetClassObject", hr);
    IClassFactory_LockServer(f, FALSE);
    IClassFactory_Release(f);
    CoFreeUnusedLibraries();
    CHECK(9, server() == NULL, "unloaded when it can be", 0);

    /* 10: ProgIDs */
    hr = CLSIDFromProgID(L"" COMTEST_PROGID, &c);
    CHECK(10, hr == S_OK && IsEqualGUID(&c, &CLSID_ComTest), "CLSIDFromProgID", hr);
    hr = CLSIDFromProgID(L"W98RW.NoSuchClass", &c);
    CHECK(10, hr == CO_E_CLASSSTRING && IsEqualGUID(&c, &CLSID_NULL), "CLSIDFromProgID of an unknown ProgID", hr);
    hr = CLSIDFromProgID(NULL, &c);
    CHECK(10, hr == E_INVALIDARG, "CLSIDFromProgID(NULL)", hr);
    hr = CLSIDFromString(L"" COMTEST_PROGID, &c);
    CHECK(10, hr == S_OK && IsEqualGUID(&c, &CLSID_ComTest), "CLSIDFromString of a ProgID", hr);
    hr = CLSIDFromString(NULL, &c);
    CHECK(10, hr == S_OK && IsEqualGUID(&c, &CLSID_NULL), "CLSIDFromString(NULL)", hr);
    LPOLESTR ps = NULL;
    hr = ProgIDFromCLSID(&CLSID_ComTest, &ps);
    CHECK(10, hr == S_OK && ps && !wcscmp(ps, L"" COMTEST_PROGID), "ProgIDFromCLSID", hr);
    CoTaskMemFree(ps);
    hr = ProgIDFromCLSID(&CLSID_ComNoServer, &ps);
    CHECK(10, hr == REGDB_E_CLASSNOTREG && !ps, "ProgIDFromCLSID without a ProgID", hr);
    hr = OleRegGetUserType(&CLSID_ComTest, USERCLASSTYPE_FULL, &ps);
    CHECK(10, hr == S_OK && ps && !wcscmp(ps, L"win98rw COM test"), "OleRegGetUserType", hr);
    CoTaskMemFree(ps);
    hr = OleRegGetUserType(&CLSID_NULL, USERCLASSTYPE_FULL, &ps);
    CHECK(10, hr == REGDB_E_CLASSNOTREG && !ps, "OleRegGetUserType of an unknown class", hr);

    /* 11: class objects of the program itself */
    hr = CoRegisterClassObject(&CLSID_ComLocal, (IUnknown *)&local_fac, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie);
    CHECK(11, hr == S_OK && cookie, "CoRegisterClassObject", hr);
    CHECK(11, local_refs == 1, "the class object is held", local_refs);
    DWORD cookie2 = 1;
    hr = CoRegisterClassObject(&CLSID_ComLocal, (IUnknown *)&local_fac, CLSCTX_INPROC_SERVER, REGCLS_SINGLEUSE, &cookie2);
    CHECK(11, hr == CO_E_OBJISREG && !cookie2, "registered twice", hr);
    hr = CoCreateInstance(&CLSID_ComLocal, NULL, CLSCTX_INPROC_SERVER, &IID_IComTest, (void **)&t);
    CHECK(11, hr == S_OK && add(t, 1, 2) == 1003, "object from a registered class object", hr);
    CHECK(11, local_refs == 1, "factory released after use", local_refs);
    hr = CoCreateInstance(&CLSID_ComLocal, NULL, CLSCTX_LOCAL_SERVER, &IID_IComTest, (void **)&t);
    CHECK(11, hr == REGDB_E_CLASSNOTREG, "registered for another context", hr);
    /* a registered class object comes before the registry */
    hr = CoRegisterClassObject(&CLSID_ComTest, (IUnknown *)&local_fac, CLSCTX_INPROC_SERVER, REGCLS_MULTIPLEUSE, &cookie2);
    CHECK(11, hr == S_OK, "CoRegisterClassObject over a registered server", hr);
    hr = CoCreateInstance(&CLSID_ComTest, NULL, CLSCTX_INPROC_SERVER, &IID_IComTest, (void **)&t);
    CHECK(11, hr == S_OK && add(t, 1, 2) == 1003 && server() == NULL, "registered class object first", hr);
    CHECK(11, CoRevokeClassObject(cookie2) == S_OK, "CoRevokeClassObject", 0);
    CHECK(11, CoRevokeClassObject(cookie) == S_OK, "CoRevokeClassObject", 0);
    CHECK(11, local_refs == 0, "class object released", local_refs);
    hr = CoRevokeClassObject(cookie);
    CHECK(11, hr == CO_E_OBJNOTREG, "revoked twice", hr);
    hr = CoCreateInstance(&CLSID_ComLocal, NULL, CLSCTX_INPROC_SERVER, &IID_IComTest, (void **)&t);
    CHECK(11, hr == REGDB_E_CLASSNOTREG, "revoked class", hr);
    /* one for a single use */
    hr = CoRegisterClassObject(&CLSID_ComLocal, (IUnknown *)&local_fac, CLSCTX_INPROC_SERVER, REGCLS_SINGLEUSE, &cookie);
    CHECK(11, hr == S_OK, "CoRegisterClassObject REGCLS_SINGLEUSE", hr);
    hr = CoCreateInstance(&CLSID_ComLocal, NULL, CLSCTX_INPROC_SERVER, &IID_IComTest, (void **)&t);
    CHECK(11, hr == S_OK, "single use", hr);
    hr = CoCreateInstance(&CLSID_ComLocal, NULL, CLSCTX_INPROC_SERVER, &IID_IComTest, (void **)&t);
    CHECK(11, hr == REGDB_E_CLASSNOTREG && local_refs == 0, "used up", hr);

    directx();

    /* 12: another thread */
    HANDLE th = CreateThread(NULL, 0, other_thread, NULL, 0, NULL);
    CHECK(12, th != NULL, "CreateThread", GetLastError());
    WaitForSingleObject(th, INFINITE);
    DWORD code = 99;
    GetExitCodeThread(th, &code);
    CloseHandle(th);
    CHECK(12, code == 0, "COM in another thread", thread_hr);

    /* 13: CoUninitialize: the unused server goes, COM is closed */
    CHECK(13, server() != NULL, "loaded by the thread", 0);
    CoUninitialize();
    CHECK(13, server() == NULL, "CoUninitialize frees unused servers", 0);
    hr = CoCreateInstance(&CLSID_ComTest, NULL, CLSCTX_INPROC_SERVER, &IID_IUnknown, &p);
    CHECK(13, hr == CO_E_NOTINITIALIZED, "after CoUninitialize", hr);
    CHECK(13, OleInitialize(NULL) == S_OK, "OleInitialize", 0);
    OleUninitialize();

    /* 26: the WebBrowser control (SHDOCVW.INF), embedded in place as
     * Winamp's Minibrowser does it */
    browser();

    storage();
    mfc_bits();
    conversions();
    typelibs();
    shell_bits();

    const char *ok = "COMTEST: PASS\r\n";
    fputs(ok, stdout);
    dbgcon(ok);
    return 0;
}
