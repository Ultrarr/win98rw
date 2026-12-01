/* COMTDLL.DLL - the in-process COM server COMTEST.EXE activates. It
 * serves CLSID_ComTest (an object with IComTest), counts its objects and
 * server locks for DllCanUnloadNow, and writes its classes into
 * HKEY_CLASSES_ROOT from DllRegisterServer as a REGSVR32-style server
 * does. ComTestCalls tells how often DllGetClassObject ran.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "comtest.h"

static LONG objects, locks, getco;

static int same(REFGUID a, REFGUID b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    return x[0] == y[0] && x[1] == y[1] && x[2] == y[2] && x[3] == y[3];
}

/* ------------------------------------------------------------ the object */

struct obj {
    IComTest iface;
    LONG ref;
};

static HRESULT STDMETHODCALLTYPE o_qi(IComTest *t, REFIID r, void **out)
{
    if (same(r, &IID_IUnknown) || same(r, &IID_IComTest)) {
        *out = t;
        t->lpVtbl->AddRef(t);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE o_addref(IComTest *t) { return InterlockedIncrement(&((struct obj *)t)->ref); }
static ULONG STDMETHODCALLTYPE o_release(IComTest *t)
{
    LONG n = InterlockedDecrement(&((struct obj *)t)->ref);
    if (!n) {
        HeapFree(GetProcessHeap(), 0, t);
        InterlockedDecrement(&objects);
    }
    return n;
}
static HRESULT STDMETHODCALLTYPE o_add(IComTest *t, int a, int b, int *r)
{
    *r = a + b;
    return S_OK;
}
static const IComTestVtbl obj_vt = { o_qi, o_addref, o_release, o_add };

/* ----------------------------------------------------------- the factory */

static HRESULT STDMETHODCALLTYPE f_qi(IClassFactory *t, REFIID r, void **out)
{
    if (same(r, &IID_IUnknown) || same(r, &IID_IClassFactory)) {
        *out = t;
        t->lpVtbl->AddRef(t);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
/* the factory is static; it counts as a lock while someone holds it, as
 * the SDK's samples do */
static ULONG STDMETHODCALLTYPE f_addref(IClassFactory *t) { return InterlockedIncrement(&locks) + 1; }
static ULONG STDMETHODCALLTYPE f_release(IClassFactory *t) { return InterlockedDecrement(&locks) + 1; }
static HRESULT STDMETHODCALLTYPE f_create(IClassFactory *t, IUnknown *outer, REFIID r, void **out)
{
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    struct obj *o = HeapAlloc(GetProcessHeap(), 0, sizeof *o);
    if (!o)
        return E_OUTOFMEMORY;
    o->iface.lpVtbl = &obj_vt;
    o->ref = 1;
    InterlockedIncrement(&objects);
    HRESULT hr = o_qi(&o->iface, r, out);
    o_release(&o->iface);
    return hr;
}
static HRESULT STDMETHODCALLTYPE f_lock(IClassFactory *t, BOOL lock)
{
    if (lock)
        InterlockedIncrement(&locks);
    else
        InterlockedDecrement(&locks);
    return S_OK;
}
static const IClassFactoryVtbl fac_vt = { f_qi, f_addref, f_release, f_create, f_lock };
static IClassFactory factory = { (IClassFactoryVtbl *)&fac_vt };

__declspec(dllexport) HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, void **out)
{
    InterlockedIncrement(&getco);
    *out = NULL;
    if (!same(c, &CLSID_ComTest))
        return CLASS_E_CLASSNOTAVAILABLE;
    return f_qi(&factory, r, out);
}

__declspec(dllexport) HRESULT WINAPI DllCanUnloadNow(void) { return objects || locks ? S_FALSE : S_OK; }

__declspec(dllexport) LONG ComTestCalls(void) { return getco; }

/* -------------------------------------------------------- registration */

static const char hexd[] = "0123456789ABCDEF";

static void guid_str(char *s, REFGUID g)
{
    const BYTE *d4 = g->Data4;
    DWORD v[3] = { g->Data1, g->Data2, g->Data3 };
    int w[3] = { 8, 4, 4 }, k = 0;
    s[k++] = '{';
    for (int p = 0; p < 3; p++) {
        for (int i = w[p] - 1; i >= 0; i--)
            s[k++] = hexd[(v[p] >> (i * 4)) & 15];
        s[k++] = '-';
    }
    for (int i = 0; i < 8; i++) {
        if (i == 2)
            s[k++] = '-';
        s[k++] = hexd[d4[i] >> 4];
        s[k++] = hexd[d4[i] & 15];
    }
    s[k++] = '}';
    s[k] = 0;
}

static LONG set(const char *pre, REFGUID g, const char *post, const char *name, const char *val)
{
    char key[160], gs[40];
    int k = 0;
    for (const char *p = pre; *p; p++)
        key[k++] = *p;
    if (g) {
        guid_str(gs, g);
        for (const char *p = gs; *p; p++)
            key[k++] = *p;
    }
    for (const char *p = post; *p; p++)
        key[k++] = *p;
    key[k] = 0;
    HKEY h;
    LONG e = RegCreateKeyA(HKEY_CLASSES_ROOT, key, &h);
    if (e)
        return e;
    if (val)
        e = RegSetValueExA(h, name, 0, REG_SZ, (const BYTE *)val, lstrlenA(val) + 1);
    RegCloseKey(h);
    return e;
}

__declspec(dllexport) HRESULT WINAPI DllRegisterServer(void)
{
    char gs[40];
    guid_str(gs, &CLSID_ComTest);
    LONG e = set("CLSID\\", &CLSID_ComTest, "", NULL, "win98rw COM test");
    e |= set("CLSID\\", &CLSID_ComTest, "\\InprocServer32", NULL, "COMTDLL.DLL");
    e |= set("CLSID\\", &CLSID_ComTest, "\\InprocServer32", "ThreadingModel", "Both");
    e |= set("CLSID\\", &CLSID_ComTest, "\\ProgID", NULL, COMTEST_PROGID);
    e |= set(COMTEST_PROGID, NULL, "", NULL, "win98rw COM test");
    e |= set(COMTEST_PROGID, NULL, "\\CLSID", NULL, gs);
    e |= set("CLSID\\", &CLSID_ComNoServer, "", NULL, "win98rw COM test without a server");
    e |= set("CLSID\\", &CLSID_ComNoDll, "\\InprocServer32", NULL, "NOSUCHCO.DLL");
    e |= set("CLSID\\", &CLSID_ComNoEntry, "\\InprocServer32", NULL, "W32TDLL.DLL");
    e |= set("CLSID\\", &CLSID_ComOld, "\\TreatAs", NULL, gs);
    return e ? E_FAIL : S_OK;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID reserved) { return TRUE; }
