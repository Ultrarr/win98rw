/* QUARTZ.DLL for win98rw: the COM server (class factory, registration)
 * and AMGetErrorText. Private to each process at 70800000h.
 *
 * Written from the DirectShow documentation; the class IDs are the
 * documented CLSID_FilterGraph, CLSID_FilterGraphNoThread and
 * CLSID_FilterMapper.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "quartz.h"

HINSTANCE qz_module;
LONG qz_objects;

static int same(REFIID a, REFIID b) { return !memcmp(a, b, sizeof(GUID)); }

/* ------------------------------------------------------- class factory */

static const IClassFactoryVtbl f_vtbl;
static IClassFactory factory = { (IClassFactoryVtbl *)&f_vtbl };          /* the graph */
static IClassFactory mapper_factory = { (IClassFactoryVtbl *)&f_vtbl };

static HRESULT WINAPI f_qi(IClassFactory *s, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    if (same(iid, &IID_IUnknown) || same(iid, &IID_IClassFactory)) {
        *out = s;
        InterlockedIncrement(&qz_objects);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI f_addref(IClassFactory *s) { InterlockedIncrement(&qz_objects); return 2; }
static ULONG WINAPI f_release(IClassFactory *s) { InterlockedDecrement(&qz_objects); return 1; }
static HRESULT WINAPI f_create(IClassFactory *s, IUnknown *outer, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return s == &mapper_factory ? mapper_create(iid, out) : graph_create(iid, out);
}
static HRESULT WINAPI f_lock(IClassFactory *s, BOOL lock)
{
    if (lock)
        InterlockedIncrement(&qz_objects);
    else
        InterlockedDecrement(&qz_objects);
    return S_OK;
}
static const IClassFactoryVtbl f_vtbl = { f_qi, f_addref, f_release, f_create, f_lock };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID cls, REFIID iid, LPVOID *out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (same(cls, &CLSID_FilterMapper))
        return f_qi(&mapper_factory, iid, out);
    if (!same(cls, &CLSID_FilterGraph) && !same(cls, &CLSID_FilterGraphNoThread))
        return CLASS_E_CLASSNOTAVAILABLE;
    return f_qi(&factory, iid, out);
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return qz_objects ? S_FALSE : S_OK; }

/* ------------------------------------------------------- registration */

void qz_guid_text(char *b, const GUID *g)
{
    snprintf_(b, 40, "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", (unsigned long)g->Data1, g->Data2,
              g->Data3, g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6],
              g->Data4[7]);
}

static HRESULT reg_class(const GUID *g, const char *desc, int on)
{
    char key[96], id[40], dll[MAX_PATH];
    qz_guid_text(id, g);
    snprintf_(key, sizeof key, "CLSID\\%s\\InprocServer32", id);
    if (!on) {
        RegDeleteKeyA(HKEY_CLASSES_ROOT, key);
        snprintf_(key, sizeof key, "CLSID\\%s", id);
        RegDeleteKeyA(HKEY_CLASSES_ROOT, key);
        return S_OK;
    }
    HKEY k;
    snprintf_(key, sizeof key, "CLSID\\%s", id);
    if (RegCreateKeyA(HKEY_CLASSES_ROOT, key, &k))
        return E_FAIL;
    RegSetValueExA(k, NULL, 0, REG_SZ, (const BYTE *)desc, strlen(desc) + 1);
    RegCloseKey(k);
    snprintf_(key, sizeof key, "CLSID\\%s\\InprocServer32", id);
    if (RegCreateKeyA(HKEY_CLASSES_ROOT, key, &k))
        return E_FAIL;
    if (!GetModuleFileNameA(qz_module, dll, sizeof dll))
        strncpy_(dll, "QUARTZ.DLL", sizeof dll);
    RegSetValueExA(k, NULL, 0, REG_SZ, (const BYTE *)dll, strlen(dll) + 1);
    RegSetValueExA(k, "ThreadingModel", 0, REG_SZ, (const BYTE *)"Both", 5);
    RegCloseKey(k);
    return S_OK;
}

EXPORT HRESULT WINAPI DllRegisterServer(void)
{
    HRESULT r = reg_class(&CLSID_FilterGraph, "Filter Graph", 1);
    if (SUCCEEDED(r))
        r = reg_class(&CLSID_FilterGraphNoThread, "Filter Graph no thread", 1);
    if (SUCCEEDED(r))
        r = reg_class(&CLSID_FilterMapper, "Filter Mapper", 1);
    return r;
}

EXPORT HRESULT WINAPI DllUnregisterServer(void)
{
    reg_class(&CLSID_FilterGraph, NULL, 0);
    reg_class(&CLSID_FilterGraphNoThread, NULL, 0);
    reg_class(&CLSID_FilterMapper, NULL, 0);
    return S_OK;
}

/* ------------------------------------------------------ AMGetErrorText */

static const struct {
    HRESULT r;
    const char *text;
} texts[] = {
    { S_OK, "The operation completed successfully." },
    { E_NOTIMPL, "Not implemented." },
    { E_NOINTERFACE, "No such interface supported." },
    { E_POINTER, "Invalid pointer." },
    { E_INVALIDARG, "An invalid parameter was passed to the function." },
    { E_OUTOFMEMORY, "Out of memory." },
    { E_ABORT, "The operation was aborted." },
    { E_FAIL, "Unspecified error." },
    { HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "The system cannot find the file specified." },
    { VFW_E_NOT_FOUND, "An object or name was not found." },
    { VFW_E_CANNOT_RENDER, "No combination of filters could be found to render the stream." },
    { VFW_E_UNSUPPORTED_STREAM, "The file format is invalid or the stream is not supported." },
    { VFW_E_WRONG_STATE, "The operation could not be performed because the filter is in the wrong state." },
    { VFW_E_NO_PALETTE_AVAILABLE, "There is no palette available for this video." },
};

EXPORT DWORD WINAPI AMGetErrorTextA(HRESULT r, LPSTR buf, DWORD n)
{
    if (!buf || !n)
        return 0;
    for (u32 i = 0; i < sizeof texts / sizeof texts[0]; i++)
        if (texts[i].r == r) {
            strncpy_(buf, texts[i].text, n);
            return strlen(buf);
        }
    return 0;
}

EXPORT DWORD WINAPI AMGetErrorTextW(HRESULT r, LPWSTR buf, DWORD n)
{
    char a[128];
    if (!buf || !n || !AMGetErrorTextA(r, a, sizeof a))
        return 0;
    int k = MultiByteToWideChar(CP_ACP, 0, a, -1, buf, (int)n);
    if (!k)
        buf[n - 1] = 0, k = (int)n;
    return (DWORD)(k - 1);
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        qz_module = h;
    return TRUE;
}
