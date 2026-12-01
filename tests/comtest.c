/* COMTEST.EXE - COM activation in OLE32: CoInitialize counts, finding an
 * in-process server in the registry (COMTDLL.DLL registers itself, as
 * REGSVR32 would make it), loading it once, unloading it when it says it
 * can go, the errors for classes without a server, ProgIDs, TreatAs,
 * CoCreateInstanceEx, class objects registered by the program itself, and
 * another thread. Prints "COMTEST: PASS"; the exit code is the number of
 * the failed check. /T also sends the result line to the QEMU debug
 * console.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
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
