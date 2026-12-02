/* COMTEST.EXE - COM activation in OLE32: CoInitialize counts, finding an
 * in-process server in the registry (COMTDLL.DLL registers itself, as
 * REGSVR32 would make it), loading it once, unloading it when it says it
 * can go, the errors for classes without a server, ProgIDs, TreatAs,
 * CoCreateInstanceEx, class objects registered by the program itself, and
 * another thread; then the DirectX classes the registry names
 * (DIRECTX.INF): DirectDraw, DirectSound, DirectPlay and DirectPlay 8 by
 * CLSID, the DirectX version in the registry, in DSETUP.DLL and in the
 * DLLs' version resources. Prints "COMTEST: PASS"; the exit code is the number of
 * the failed check. /T also sends the result line to the QEMU debug
 * console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <mmsystem.h>
#include <ddraw.h>
#include <dsound.h>
#include <dplay.h>
#include <dplobby.h>
#include <dplay8.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "comtest.h"

static int testmode;

static void dbgcon(const char *s)
{
    if (testmode)
        for (; *s; s++)
            __asm__ volatile("outb %0, $0xe9" :: "a"(*s));
}

static void fail(int n, const char *what, long got)
{
    char b[200];
    snprintf(b, sizeof b, "COMTEST: FAIL %d: %s (got %lx)\r\n", n, what, got);
    fputs(b, stdout);
    dbgcon(b);
    exit(n);
}

#define CHECK(n, cond, what, got) do { if (!(cond)) fail(n, what, (long)(got)); } while (0)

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
    HMODULE h = LoadLibraryA(name);
    if (!h)
        return 0;
    GetModuleFileNameA(h, path, sizeof path);
    FreeLibrary(h);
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

    const char *ok = "COMTEST: PASS\r\n";
    fputs(ok, stdout);
    dbgcon(ok);
    return 0;
}
