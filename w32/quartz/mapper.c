/* QUARTZ.DLL for win98rw: the filter mapper (CLSID_FilterMapper,
 * IFilterMapper). Filters register themselves with it when an installer
 * calls their DllRegisterServer (Intel's Indeo codecs of DirectX Media do,
 * and do not check that the class is there).
 *
 * The registry layout is the documented one ("Layout of the Registry Keys"
 * of the DirectShow documentation), as filters registered in Windows 98 SE
 * have it:
 *   HKCR\Filter\{filter}                     = name
 *   HKCR\CLSID\{filter}                      = name, Merit
 *   HKCR\CLSID\{filter}\Pins\<pin>           Direction, IsRendered,
 *                      AllowedZero, AllowedMany, ConnectsToFilter/-Pin
 *   HKCR\CLSID\{filter}\Pins\<pin>\Types\{major}\{subtype}
 * Our graph plays files through MCI and loads no filters, so there is
 * nothing to match: EnumMatchingFilters says E_NOTIMPL (our choice).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "quartz.h"

struct mapper {
    IFilterMapper i;
    LONG refs;
};

/* HRESULT of a registry call */
static HRESULT hr(LONG e) { return e ? HRESULT_FROM_WIN32(e) : S_OK; }

static HRESULT set_text(HKEY k, const char *value, LPCWSTR text)
{
    char t[260];
    if (!WideCharToMultiByte(CP_ACP, 0, text, -1, t, sizeof t, NULL, NULL))
        return E_INVALIDARG;
    return hr(RegSetValueExA(k, value, 0, REG_SZ, (const BYTE *)t, strlen(t) + 1));
}

static HRESULT set_num(HKEY k, const char *value, DWORD n)
{
    return hr(RegSetValueExA(k, value, 0, REG_DWORD, (const BYTE *)&n, sizeof n));
}

/* the key HKCR\CLSID\{filter}\Pins\<pin>, made with `make` */
static HRESULT pin_key(const CLSID *filter, LPCWSTR pin, int make, HKEY *k)
{
    char id[40], name[128], key[260];
    if (!pin)
        return E_POINTER;
    if (!WideCharToMultiByte(CP_ACP, 0, pin, -1, name, sizeof name, NULL, NULL))
        return E_INVALIDARG;
    qz_guid_text(id, filter);
    snprintf_(key, sizeof key, "CLSID\\%s\\Pins\\%s", id, name);
    return hr(make ? RegCreateKeyA(HKEY_CLASSES_ROOT, key, k) : RegOpenKeyA(HKEY_CLASSES_ROOT, key, k));
}

static HRESULT WINAPI fm_qi(IFilterMapper *s, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    if (!memcmp(iid, &IID_IUnknown, sizeof(IID)) || !memcmp(iid, &IID_IFilterMapper, sizeof(IID))) {
        *out = s;
        IFilterMapper_AddRef(s);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI fm_addref(IFilterMapper *s) { return InterlockedIncrement(&((struct mapper *)s)->refs); }
static ULONG WINAPI fm_release(IFilterMapper *s)
{
    LONG n = InterlockedDecrement(&((struct mapper *)s)->refs);
    if (!n) {
        mem_free(s);
        InterlockedDecrement(&qz_objects);
    }
    return n;
}

static HRESULT WINAPI fm_filter(IFilterMapper *s, CLSID filter, LPCWSTR name, DWORD merit)
{
    char id[40], key[96];
    HKEY k;
    if (!name)
        return E_POINTER;
    qz_guid_text(id, &filter);
    snprintf_(key, sizeof key, "Filter\\%s", id);
    HRESULT r = hr(RegCreateKeyA(HKEY_CLASSES_ROOT, key, &k));
    if (FAILED(r))
        return r;
    r = set_text(k, NULL, name);
    RegCloseKey(k);
    if (FAILED(r))
        return r;
    snprintf_(key, sizeof key, "CLSID\\%s", id);
    r = hr(RegCreateKeyA(HKEY_CLASSES_ROOT, key, &k));
    if (FAILED(r))
        return r;
    r = set_text(k, NULL, name);
    if (SUCCEEDED(r))
        r = set_num(k, "Merit", merit);
    RegCloseKey(k);
    return r;
}

/* one more object of a registered filter, under an id of its own */
static HRESULT WINAPI fm_instance(IFilterMapper *s, CLSID filter, LPCWSTR name, CLSID *mrid)
{
    char id[40], key[96];
    HKEY k;
    if (!name || !mrid)
        return E_POINTER;
    HMODULE ole = LoadLibraryA("OLE32.DLL");
    HRESULT(WINAPI * make)(GUID *) = ole ? (void *)GetProcAddress(ole, "CoCreateGuid") : NULL;
    HRESULT r = make ? make(mrid) : E_FAIL;
    if (ole)
        FreeLibrary(ole);
    if (FAILED(r))
        return r;
    qz_guid_text(id, mrid);
    snprintf_(key, sizeof key, "Filter\\%s", id);
    r = hr(RegCreateKeyA(HKEY_CLASSES_ROOT, key, &k));
    if (FAILED(r))
        return r;
    r = set_text(k, NULL, name);
    if (SUCCEEDED(r)) {
        qz_guid_text(id, &filter);
        r = hr(RegSetValueExA(k, "CLSID", 0, REG_SZ, (const BYTE *)id, strlen(id) + 1));
    }
    RegCloseKey(k);
    return r;
}

static HRESULT WINAPI fm_pin(IFilterMapper *s, CLSID filter, LPCWSTR name, BOOL rendered, BOOL output, BOOL zero,
                             BOOL many, CLSID to_filter, LPCWSTR to_pin)
{
    static const CLSID none;
    HKEY k;
    HRESULT r = pin_key(&filter, name, 1, &k);
    if (FAILED(r))
        return r;
    r = set_num(k, "Direction", output != 0);
    if (SUCCEEDED(r))
        r = set_num(k, "IsRendered", rendered != 0);
    if (SUCCEEDED(r))
        r = set_num(k, "AllowedZero", zero != 0);
    if (SUCCEEDED(r))
        r = set_num(k, "AllowedMany", many != 0);
    if (SUCCEEDED(r) && memcmp(&to_filter, &none, sizeof none)) {
        char id[40];
        qz_guid_text(id, &to_filter);
        r = hr(RegSetValueExA(k, "ConnectsToFilter", 0, REG_SZ, (const BYTE *)id, strlen(id) + 1));
    }
    if (SUCCEEDED(r) && to_pin)
        r = set_text(k, "ConnectsToPin", to_pin);
    RegCloseKey(k);
    return r;
}

static HRESULT WINAPI fm_pin_type(IFilterMapper *s, CLSID filter, LPCWSTR name, CLSID major, CLSID sub)
{
    char a[40], b[40], key[96];
    HKEY pin, k;
    HRESULT r = pin_key(&filter, name, 0, &pin);
    if (FAILED(r))
        return r;
    qz_guid_text(a, &major);
    qz_guid_text(b, &sub);
    snprintf_(key, sizeof key, "Types\\%s\\%s", a, b);
    r = hr(RegCreateKeyA(pin, key, &k));
    if (SUCCEEDED(r))
        RegCloseKey(k);
    RegCloseKey(pin);
    return r;
}

/* Windows 98's RegDeleteKey takes the subkeys with it */
static HRESULT WINAPI fm_del_pin(IFilterMapper *s, CLSID filter, LPCWSTR name)
{
    char id[40], pin[128], key[260];
    if (!name)
        return E_POINTER;
    if (!WideCharToMultiByte(CP_ACP, 0, name, -1, pin, sizeof pin, NULL, NULL))
        return E_INVALIDARG;
    qz_guid_text(id, &filter);
    snprintf_(key, sizeof key, "CLSID\\%s\\Pins\\%s", id, pin);
    return hr(RegDeleteKeyA(HKEY_CLASSES_ROOT, key));
}

static HRESULT WINAPI fm_del_instance(IFilterMapper *s, CLSID mrid)
{
    char id[40], key[96];
    qz_guid_text(id, &mrid);
    snprintf_(key, sizeof key, "Filter\\%s", id);
    return hr(RegDeleteKeyA(HKEY_CLASSES_ROOT, key));
}

/* the class itself (InprocServer32) stays: DllUnregisterServer has it */
static HRESULT WINAPI fm_del_filter(IFilterMapper *s, CLSID filter)
{
    char id[40], key[96];
    HKEY k;
    HRESULT r = fm_del_instance(s, filter);
    qz_guid_text(id, &filter);
    snprintf_(key, sizeof key, "CLSID\\%s", id);
    if (!RegOpenKeyA(HKEY_CLASSES_ROOT, key, &k)) {
        RegDeleteKeyA(k, "Pins");
        RegDeleteValueA(k, "Merit");
        RegCloseKey(k);
    }
    return r;
}

static HRESULT WINAPI fm_match(IFilterMapper *s, IEnumRegFilters **out, DWORD merit, BOOL in, CLSID in_major,
                               CLSID in_sub, BOOL render, BOOL outp, CLSID out_major, CLSID out_sub)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    return E_NOTIMPL;
}

static const IFilterMapperVtbl fm_vtbl = {
    fm_qi, fm_addref, fm_release, fm_filter, fm_instance, fm_pin, fm_pin_type, fm_del_filter, fm_del_instance,
    fm_del_pin, fm_match,
};

HRESULT mapper_create(REFIID iid, void **out)
{
    struct mapper *m = mem_alloc(sizeof *m);
    if (!m)
        return E_OUTOFMEMORY;
    m->i.lpVtbl = (IFilterMapperVtbl *)&fm_vtbl;
    m->refs = 1;
    InterlockedIncrement(&qz_objects);
    HRESULT r = fm_qi(&m->i, iid, out);
    fm_release(&m->i);
    return r;
}
