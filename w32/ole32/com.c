/* OLE32.DLL for win98rw: COM activation. CoInitialize(Ex) and
 * CoUninitialize keep a count for each thread; CoGetClassObject finds a
 * class among the objects the process registered with
 * CoRegisterClassObject, then under HKEY_CLASSES_ROOT\CLSID\{...}\
 * InprocServer32 (and InprocHandler32), loads that DLL once per process
 * and asks its DllGetClassObject. CoFreeUnusedLibraries unloads the
 * servers whose DllCanUnloadNow says S_OK. ProgIDs are looked up in the
 * registry both ways. There are no out-of-process servers and no
 * marshalling.
 *
 * Behaviour follows the Platform SDK documentation of these calls; error
 * codes the documentation leaves open follow Wine's conformance tests
 * (dlls/ole32/tests/compobj.c). Choices of our own are marked "our
 * choice". OLE32 is a shared DLL (one copy for every process), so every
 * table entry carries the process id, and W98RW_ProcessEnd drops what a
 * finished process left behind. System DLLs are not preempted, so the
 * tables need no lock; the calls out to a server's code (DllGetClassObject,
 * DllCanUnloadNow, Release) can be, and the code looks at the tables again
 * after them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#define _OLE32_
#include "../lib/mini.h"
#include <objbase.h>
#include "../lib/ahead.h"

typedef HRESULT (WINAPI *getco_t)(REFCLSID, REFIID, void **);
typedef HRESULT (WINAPI *canunload_t)(void);

/* threads in COM: CoInitialize(Ex) counts */
#define MAX_APTS 64
static struct apt {
    DWORD tid, pid;
    LONG inits;
    DWORD model;            /* COINIT_APARTMENTTHREADED or COINIT_MULTITHREADED */
} apts[MAX_APTS];

/* in-process servers loaded by CoGetClassObject */
#define MAX_DLLS 48
static struct dll {
    DWORD pid;
    HMODULE h;
    getco_t get;
    canunload_t can;
    char name[MAX_PATH];
} dlls[MAX_DLLS];

/* CoRegisterClassObject */
#define MAX_REGS 48
static struct reg {
    DWORD pid, tid, cookie, ctx, flags;
    CLSID clsid;
    IUnknown *obj;
} regs[MAX_REGS];
static DWORD next_cookie;

static LONG server_refs;    /* CoAddRefServerProcess */

static struct apt *apt_of(DWORD tid)
{
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < MAX_APTS; i++)
        if (apts[i].inits && apts[i].tid == tid && apts[i].pid == pid)
            return &apts[i];
    return NULL;
}

/* Our choice: a class can be used by any thread of a process in which
 * some thread called CoInitialize(Ex), as if all of them were in one
 * multithreaded apartment. Windows 98 wants each thread to call it; the
 * looser rule only lets more programs work. */
static int process_in_com(void)
{
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < MAX_APTS; i++)
        if (apts[i].inits && apts[i].pid == pid)
            return 1;
    return 0;
}

/* ------------------------------------------------------ initialization */

EXPORT HRESULT WINAPI CoInitializeEx(LPVOID r, DWORD flags)
{
    DWORD model = flags & COINIT_APARTMENTTHREADED ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED;
    struct apt *a = apt_of(GetCurrentThreadId());
    if (a) {
        if (a->model != model)
            return RPC_E_CHANGED_MODE;
        a->inits++;
        return S_FALSE;
    }
    for (int i = 0; i < MAX_APTS; i++)
        if (!apts[i].inits) {
            apts[i].tid = GetCurrentThreadId();
            apts[i].pid = GetCurrentProcessId();
            apts[i].model = model;
            apts[i].inits = 1;
            return S_OK;
        }
    return E_OUTOFMEMORY;
}

EXPORT HRESULT WINAPI CoInitialize(LPVOID r) { return CoInitializeEx(r, COINIT_APARTMENTTHREADED); }

EXPORT HRESULT WINAPI OleInitialize(LPVOID r) { return CoInitializeEx(r, COINIT_APARTMENTTHREADED); }

static void free_unused(int all);

EXPORT void WINAPI CoUninitialize(void)
{
    DWORD tid = GetCurrentThreadId(), pid = GetCurrentProcessId();
    struct apt *a = apt_of(tid);
    if (!a || --a->inits > 0)
        return;
    a->tid = a->pid = 0;
    /* the class objects this thread registered are revoked */
    for (int i = 0; i < MAX_REGS; i++)
        if (regs[i].obj && regs[i].pid == pid && regs[i].tid == tid) {
            IUnknown *o = regs[i].obj;
            regs[i].obj = NULL;
            IUnknown_Release(o);
        }
    /* Our choice: when the last thread leaves COM, only the servers that
     * say they can be unloaded are freed. Windows 98 frees all of them,
     * which breaks programs that still hold an object. */
    if (!process_in_com())
        free_unused(0);
}

EXPORT void WINAPI OleUninitialize(void) { CoUninitialize(); }

/* ------------------------------------------------- the server registry */

static void guid_key(char *out, const char *pre, REFGUID g, const char *post)
{
    WCHAR w[40];
    StringFromGUID2(g, w, 40);
    char s[40];
    for (int i = 0; i < 39; i++)
        s[i] = (char)w[i];
    snprintf_(out, 200, "%s%s%s", pre, s, post);
}

/* the default value of HKCR\sub as a string; ERROR_* */
static LONG read_default(const char *sub, char *out, DWORD size)
{
    HKEY k;
    LONG e = RegOpenKeyExA(HKEY_CLASSES_ROOT, sub, 0, KEY_READ, &k);
    if (e != ERROR_SUCCESS)
        return e;
    DWORD type = 0, n = size - 1;
    e = RegQueryValueExA(k, NULL, NULL, &type, (BYTE *)out, &n);
    RegCloseKey(k);
    if (e != ERROR_SUCCESS)
        return e;
    if (type != REG_SZ && type != REG_EXPAND_SZ)
        return ERROR_INVALID_DATA;
    out[n < size ? n : size - 1] = 0;
    return out[0] ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
}

static struct dll *dll_of(HMODULE h, DWORD pid)
{
    for (int i = 0; i < MAX_DLLS; i++)
        if (dlls[i].h == h && dlls[i].pid == pid)
            return &dlls[i];
    return NULL;
}

/* the server DLL `name` loaded in this process: from the table, or loaded
 * now (CO_E_DLLNOTFOUND if it cannot be, CO_E_ERRORINDLL without
 * DllGetClassObject; MSDN names both for CoGetClassObject) */
static HRESULT get_dll(const char *name, getco_t *get)
{
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < MAX_DLLS; i++)
        if (dlls[i].h && dlls[i].pid == pid && !stricmp_(dlls[i].name, name)) {
            *get = dlls[i].get;
            return S_OK;
        }
    /* the flag: the program's DLL of that name, not the system's (KERNEL32) */
    HMODULE h = LoadLibraryExA(name, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!h)
        return CO_E_DLLNOTFOUND;
    getco_t g = (getco_t)(void *)GetProcAddress(h, "DllGetClassObject");
    if (!g) {
        FreeLibrary(h);
        return CO_E_ERRORINDLL;
    }
    /* the same module under another name (a path, other case) */
    struct dll *d = dll_of(h, pid);
    if (d) {
        FreeLibrary(h);
        *get = d->get;
        return S_OK;
    }
    for (int i = 0; i < MAX_DLLS; i++)
        if (!dlls[i].h) {
            dlls[i].pid = pid;
            dlls[i].h = h;
            dlls[i].get = g;
            dlls[i].can = (canunload_t)(void *)GetProcAddress(h, "DllCanUnloadNow");
            strncpy_(dlls[i].name, name, sizeof dlls[i].name);
            *get = g;
            return S_OK;
        }
    /* table full: the DLL stays loaded for good, not in the table */
    *get = g;
    return S_OK;
}

/* the class from the server named under CLSID\{c}\<what> */
static HRESULT from_server(REFCLSID c, const char *what, REFIID riid, void **out)
{
    char key[200], name[MAX_PATH];
    guid_key(key, "CLSID\\", c, what);
    if (read_default(key, name, sizeof name) != ERROR_SUCCESS)
        return REGDB_E_CLASSNOTREG;
    getco_t get;
    HRESULT hr = get_dll(name, &get);
    if (FAILED(hr))
        return hr;
    return get(c, riid, out);
}

static struct reg *registered(REFCLSID c, DWORD ctx)
{
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < MAX_REGS; i++)
        if (regs[i].obj && regs[i].pid == pid && (regs[i].ctx & ctx) && IsEqualGUID(&regs[i].clsid, c))
            return &regs[i];
    return NULL;
}

/* the program asks for class c: what loading its server will read */
static void server_ahead(int wait, REFCLSID c, DWORD ctx)
{
    char key[200], name[MAX_PATH];
    if (!wait || !c || !(ctx & CLSCTX_INPROC_SERVER) || !process_in_com() || registered(c, ctx))
        return;
    guid_key(key, "CLSID\\", c, "\\InprocServer32");
    if (read_default(key, name, sizeof name) == ERROR_SUCCESS)
        load_ahead(wait, name);
}

EXPORT HRESULT WINAPI CoGetClassObject(REFCLSID c, DWORD ctx, LPVOID info, REFIID riid, LPVOID *out)
{
    server_ahead(DLL_WAITS(), c, ctx);
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    if (!c || !riid)
        return E_INVALIDARG;
    if (!process_in_com())
        return CO_E_NOTINITIALIZED;
    struct reg *r = registered(c, ctx);
    if (r) {
        IUnknown *o = r->obj;
        IUnknown_AddRef(o);
        if (r->flags == REGCLS_SINGLEUSE) {     /* used once, then gone */
            r->obj = NULL;
            IUnknown_Release(o);
        }
        HRESULT hr = IUnknown_QueryInterface(o, riid, out);
        IUnknown_Release(o);
        return hr;
    }
    HRESULT hr = REGDB_E_CLASSNOTREG;
    if (ctx & CLSCTX_INPROC_SERVER) {
        hr = from_server(c, "\\InprocServer32", riid, out);
        if (SUCCEEDED(hr))
            return hr;
    }
    if (ctx & CLSCTX_INPROC_HANDLER) {
        HRESULT h2 = from_server(c, "\\InprocHandler32", riid, out);
        if (SUCCEEDED(h2))
            return h2;
        if (hr == REGDB_E_CLASSNOTREG)
            hr = h2;
    }
    /* Our choice: there are no local (EXE) or remote servers; such a
     * class is reported as not registered. */
    return hr;
}

EXPORT HRESULT WINAPI CoGetTreatAsClass(REFCLSID c, LPCLSID out)
{
    if (!c || !out)
        return E_INVALIDARG;
    *out = *c;
    char key[200], s[64];
    guid_key(key, "CLSID\\", c, "\\TreatAs");
    if (read_default(key, s, sizeof s) != ERROR_SUCCESS)
        return S_FALSE;
    WCHAR w[64];
    int i = 0;
    for (; s[i] && i < 63; i++)
        w[i] = (u8)s[i];
    w[i] = 0;
    CLSID t;
    if (FAILED(CLSIDFromString(w, &t)))
        return S_FALSE;
    *out = t;
    return S_OK;
}

EXPORT HRESULT WINAPI CoTreatAsClass(REFCLSID old, REFCLSID nw)
{
    char key[200];
    guid_key(key, "CLSID\\", old, "");
    HKEY k;
    if (RegOpenKeyExA(HKEY_CLASSES_ROOT, key, 0, KEY_ALL_ACCESS, &k) != ERROR_SUCCESS)
        return REGDB_E_CLASSNOTREG;
    LONG e;
    if (!nw || IsEqualGUID(old, nw) || IsEqualGUID(nw, &CLSID_NULL)) {
        e = RegDeleteKeyA(k, "TreatAs");
        e = ERROR_SUCCESS;
    } else {
        char s[200];
        guid_key(s, "", nw, "");
        e = RegSetValueA(k, "TreatAs", REG_SZ, s, strlen(s) + 1);
    }
    RegCloseKey(k);
    return e == ERROR_SUCCESS ? S_OK : REGDB_E_WRITEREGDB;
}

EXPORT HRESULT WINAPI CoCreateInstanceEx(REFCLSID c, LPUNKNOWN outer, DWORD ctx, COSERVERINFO *info,
                                         DWORD n, MULTI_QI *res)
{
    server_ahead(DLL_WAITS(), c, ctx);
    if (!n || !res)
        return E_INVALIDARG;
    for (DWORD i = 0; i < n; i++) {
        res[i].pItf = NULL;
        res[i].hr = E_NOINTERFACE;
    }
    CLSID cls;
    CoGetTreatAsClass(c, &cls);
    IClassFactory *f;
    HRESULT hr = CoGetClassObject(&cls, ctx, NULL, &IID_IClassFactory, (void **)&f);
    if (FAILED(hr))
        return hr;
    IUnknown *u = NULL;
    hr = IClassFactory_CreateInstance(f, outer, res[0].pIID, (void **)&u);
    IClassFactory_Release(f);
    if (FAILED(hr))
        return hr;
    if (!u)
        return E_UNEXPECTED;
    res[0].pItf = u;
    res[0].hr = S_OK;
    DWORD got = 1;
    for (DWORD i = 1; i < n; i++) {
        res[i].hr = IUnknown_QueryInterface(u, res[i].pIID, (void **)&res[i].pItf);
        if (SUCCEEDED(res[i].hr))
            got++;
    }
    return got == n ? S_OK : CO_S_NOTALLINTERFACES;
}

EXPORT HRESULT WINAPI CoCreateInstance(REFCLSID c, LPUNKNOWN outer, DWORD ctx, REFIID riid, LPVOID *out)
{
    server_ahead(DLL_WAITS(), c, ctx);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!c || !riid)
        return E_INVALIDARG;
    MULTI_QI q = { riid, NULL, S_OK };
    HRESULT hr = CoCreateInstanceEx(c, outer, ctx, NULL, 1, &q);
    *out = q.pItf;
    return hr;
}

/* ----------------------------------------------- registered class objects */

/* calls between apartments never wait here (one apartment per process),
 * so a message filter would never be asked: keep none */
EXPORT HRESULT WINAPI CoRegisterMessageFilter(LPMESSAGEFILTER f, LPMESSAGEFILTER *old)
{
    if (old)
        *old = NULL;
    return S_OK;
}

EXPORT HRESULT WINAPI CoRegisterClassObject(REFCLSID c, LPUNKNOWN obj, DWORD ctx, DWORD flags, LPDWORD cookie)
{
    if (!cookie || !obj || !c)
        return E_INVALIDARG;
    *cookie = 0;
    if (!process_in_com())
        return CO_E_NOTINITIALIZED;
    if (registered(c, ctx) && !(flags & REGCLS_MULTIPLEUSE))
        return CO_E_OBJISREG;
    for (int i = 0; i < MAX_REGS; i++)
        if (!regs[i].obj) {
            regs[i].pid = GetCurrentProcessId();
            regs[i].tid = GetCurrentThreadId();
            regs[i].ctx = ctx;
            regs[i].flags = flags;
            regs[i].clsid = *c;
            regs[i].cookie = ++next_cookie ? next_cookie : ++next_cookie;
            regs[i].obj = obj;
            IUnknown_AddRef(obj);
            *cookie = regs[i].cookie;
            return S_OK;
        }
    return E_OUTOFMEMORY;
}

EXPORT HRESULT WINAPI CoRevokeClassObject(DWORD cookie)
{
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < MAX_REGS; i++)
        if (regs[i].obj && regs[i].pid == pid && regs[i].cookie == cookie) {
            IUnknown *o = regs[i].obj;
            regs[i].obj = NULL;
            IUnknown_Release(o);
            return S_OK;
        }
    return CO_E_OBJNOTREG;
}

EXPORT HRESULT WINAPI CoSuspendClassObjects(void) { return S_OK; }
EXPORT HRESULT WINAPI CoResumeClassObjects(void) { return S_OK; }
EXPORT ULONG WINAPI CoAddRefServerProcess(void) { return (ULONG)InterlockedIncrement(&server_refs); }
EXPORT ULONG WINAPI CoReleaseServerProcess(void) { return server_refs > 0 ? (ULONG)InterlockedDecrement(&server_refs) : 0; }

/* -------------------------------------------------- unloading servers */

/* frees this process's servers: all of them, or those whose
 * DllCanUnloadNow says S_OK */
static void free_unused(int all)
{
    DWORD pid = GetCurrentProcessId();
    for (int i = 0; i < MAX_DLLS; i++) {
        if (!dlls[i].h || dlls[i].pid != pid)
            continue;
        HMODULE h = dlls[i].h;
        if (!all && (!dlls[i].can || dlls[i].can() != S_OK))
            continue;
        if (dlls[i].h != h || dlls[i].pid != pid)  /* changed while the server ran */
            continue;
        dlls[i].h = NULL;
        dlls[i].pid = 0;
        FreeLibrary(h);
    }
}

EXPORT void WINAPI CoFreeUnusedLibraries(void) { free_unused(0); }
EXPORT void WINAPI CoFreeUnusedLibrariesEx(DWORD delay, DWORD r) { free_unused(0); }
EXPORT void WINAPI CoFreeAllLibraries(void) { free_unused(1); }

EXPORT HINSTANCE WINAPI CoLoadLibrary(LPOLESTR name, BOOL autofree)
{
    char a[MAX_PATH];
    if (!name || !WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL))
        return NULL;
    return LoadLibraryExA(a, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
}

EXPORT void WINAPI CoFreeLibrary(HINSTANCE h)
{
    struct dll *d = dll_of(h, GetCurrentProcessId());
    if (d) {
        d->h = NULL;
        d->pid = 0;
    }
    FreeLibrary(h);
}

/* --------------------------------------------------------------- ProgIDs */

EXPORT HRESULT WINAPI CLSIDFromProgID(LPCOLESTR prog, LPCLSID c)
{
    if (!prog || !c)
        return E_INVALIDARG;
    *c = CLSID_NULL;
    char a[300], key[320], s[64];
    if (!WideCharToMultiByte(CP_ACP, 0, prog, -1, a, 256, NULL, NULL))
        return CO_E_CLASSSTRING;
    snprintf_(key, sizeof key, "%s\\CLSID", a);
    if (read_default(key, s, sizeof s) != ERROR_SUCCESS)
        return CO_E_CLASSSTRING;
    WCHAR w[64];
    int i = 0;
    for (; s[i] && i < 63; i++)
        w[i] = (u8)s[i];
    w[i] = 0;
    return CLSIDFromString(w, c) == S_OK ? S_OK : CO_E_CLASSSTRING;
}

EXPORT HRESULT WINAPI CLSIDFromProgIDEx(LPCOLESTR prog, LPCLSID c) { return CLSIDFromProgID(prog, c); }

/* s as a wide string in task memory */
static HRESULT co_wide(const char *s, LPOLESTR *out)
{
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    if (n <= 0)
        return E_UNEXPECTED;
    *out = CoTaskMemAlloc(n * sizeof(WCHAR));
    if (!*out)
        return E_OUTOFMEMORY;
    MultiByteToWideChar(CP_ACP, 0, s, -1, *out, n);
    return S_OK;
}

EXPORT HRESULT WINAPI ProgIDFromCLSID(REFCLSID c, LPOLESTR *out)
{
    if (!out)
        return E_INVALIDARG;
    *out = NULL;
    if (!c)
        return E_INVALIDARG;
    char key[200], s[256];
    guid_key(key, "CLSID\\", c, "\\ProgID");
    if (read_default(key, s, sizeof s) != ERROR_SUCCESS)
        return REGDB_E_CLASSNOTREG;
    return co_wide(s, out);
}

/* a class's name for people: the full one (its CLSID key's default value),
 * the short one or the program's (its AuxUserType\\2 and \\3 keys) */
EXPORT HRESULT WINAPI OleRegGetUserType(REFCLSID c, DWORD form, LPOLESTR *out)
{
    static const char *const sub[] = { "", "\\AuxUserType\\2", "\\AuxUserType\\3" };
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!c || form < USERCLASSTYPE_FULL || form > USERCLASSTYPE_APPNAME)
        return E_INVALIDARG;
    char key[200], s[256];
    HKEY k;
    guid_key(key, "CLSID\\", c, "");
    if (RegOpenKeyExA(HKEY_CLASSES_ROOT, key, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return REGDB_E_CLASSNOTREG;
    RegCloseKey(k);
    guid_key(key, "CLSID\\", c, sub[form - USERCLASSTYPE_FULL]);
    if (read_default(key, s, sizeof s) != ERROR_SUCCESS)
        return REGDB_E_READREGDB;
    return co_wide(s, out);
}

/* ------------------------------------------------------ process end */

/* KERNEL32 calls this when a process ends: its servers are gone with its
 * memory, so their entries are only dropped (nothing of the process may be
 * called any more) */
EXPORT void WINAPI W98RW_ProcessEnd(DWORD pid)
{
    for (int i = 0; i < MAX_APTS; i++)
        if (apts[i].pid == pid)
            apts[i].inits = 0, apts[i].tid = apts[i].pid = 0;
    for (int i = 0; i < MAX_DLLS; i++)
        if (dlls[i].pid == pid)
            dlls[i].h = NULL, dlls[i].pid = 0;
    for (int i = 0; i < MAX_REGS; i++)
        if (regs[i].pid == pid)
            regs[i].obj = NULL, regs[i].pid = 0;
}

/* no DCOM security: there is nothing remote to set it for */
EXPORT HRESULT WINAPI CoSetProxyBlanket(IUnknown *p, DWORD authn, DWORD authz, OLECHAR *name, DWORD level, DWORD imp,
                                        RPC_AUTH_IDENTITY_HANDLE id, DWORD caps)
{
    return p ? S_OK : E_INVALIDARG;
}

EXPORT HRESULT WINAPI CoQueryProxyBlanket(IUnknown *p, DWORD *authn, DWORD *authz, OLECHAR **name, DWORD *level,
                                          DWORD *imp, RPC_AUTH_IDENTITY_HANDLE *id, DWORD *caps)
{
    return E_NOINTERFACE;       /* not a proxy: every object here is in the caller's process */
}

/* DCOM's process-wide security: accepted, and nothing to enforce */
EXPORT HRESULT WINAPI CoInitializeSecurity(PSECURITY_DESCRIPTOR sd, LONG n, SOLE_AUTHENTICATION_SERVICE *svc, void *r1,
                                           DWORD authn, DWORD imp, void *list, DWORD caps, void *r3)
{
    return S_OK;
}

/* a server asking about the call it is serving: there is never a remote
 * caller, so there is no call context to impersonate */
EXPORT HRESULT WINAPI CoGetCallContext(REFIID riid, void **out)
{
    if (out)
        *out = NULL;
    return RPC_E_CALL_COMPLETE;
}
EXPORT HRESULT WINAPI CoImpersonateClient(void) { return RPC_E_CALL_COMPLETE; }
EXPORT HRESULT WINAPI CoRevertToSelf(void) { return RPC_E_CALL_COMPLETE; }
EXPORT BOOL WINAPI CoIsHandlerConnected(LPUNKNOWN p) { return TRUE; }
