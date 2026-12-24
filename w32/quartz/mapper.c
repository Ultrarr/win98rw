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
#include "../lib/guidstr.h"

struct mapper {
    IFilterMapper i;
    LONG ref;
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

static HRESULT set_guid(HKEY k, const char *value, const CLSID *g)
{
    char id[GUID_TEXT];
    guid_str(g, id);
    return hr(RegSetValueExA(k, value, 0, REG_SZ, (const BYTE *)id, sizeof id));
}

static HRESULT set_num(HKEY k, const char *value, DWORD n)
{
    return hr(RegSetValueExA(k, value, 0, REG_DWORD, (const BYTE *)&n, sizeof n));
}

/* "<under>\\{id}", under HKCR */
static void id_key(char key[96], const char *under, const CLSID *id)
{
    char t[GUID_TEXT];
    guid_str(id, t);
    snprintf_(key, 96, "%s\\%s", under, t);
}

/* that key made, with a name */
static HRESULT named_key(const char *under, const CLSID *id, LPCWSTR name, HKEY *k)
{
    char key[96];
    id_key(key, under, id);
    HRESULT r = hr(RegCreateKeyA(HKEY_CLASSES_ROOT, key, k));
    if (FAILED(r))
        return r;
    r = set_text(*k, NULL, name);
    if (FAILED(r))
        RegCloseKey(*k);
    return r;
}

/* "CLSID\\{filter}\\Pins\\<pin>", under HKCR */
static HRESULT pin_key(char key[260], const CLSID *filter, LPCWSTR pin)
{
    char id[96], name[128];
    if (!pin)
        return E_POINTER;
    if (!WideCharToMultiByte(CP_ACP, 0, pin, -1, name, sizeof name, NULL, NULL))
        return E_INVALIDARG;
    id_key(id, "CLSID", filter);
    snprintf_(key, 260, "%s\\Pins\\%s", id, name);
    return S_OK;
}

static const struct com_if fm_ifs[] = { { &IID_IFilterMapper, 0 }, { NULL, 0 } };
static void fm_end(struct mapper *m) { }
COM_OBJECT(fm, IFilterMapper, struct mapper)

static HRESULT WINAPI fm_filter(IFilterMapper *s, CLSID filter, LPCWSTR name, DWORD merit)
{
    HKEY k;
    if (!name)
        return E_POINTER;
    HRESULT r = named_key("Filter", &filter, name, &k);
    if (FAILED(r))
        return r;
    RegCloseKey(k);
    r = named_key("CLSID", &filter, name, &k);
    if (FAILED(r))
        return r;
    r = set_num(k, "Merit", merit);
    RegCloseKey(k);
    return r;
}

/* one more object of a registered filter, under an id of its own */
static HRESULT WINAPI fm_instance(IFilterMapper *s, CLSID filter, LPCWSTR name, CLSID *mrid)
{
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
    r = named_key("Filter", mrid, name, &k);
    if (FAILED(r))
        return r;
    r = set_guid(k, "CLSID", &filter);
    RegCloseKey(k);
    return r;
}

static HRESULT WINAPI fm_pin(IFilterMapper *s, CLSID filter, LPCWSTR name, BOOL rendered, BOOL output, BOOL zero,
                             BOOL many, CLSID to_filter, LPCWSTR to_pin)
{
    static const CLSID none;
    char key[260];
    HKEY k;
    HRESULT r = pin_key(key, &filter, name);
    if (SUCCEEDED(r))
        r = hr(RegCreateKeyA(HKEY_CLASSES_ROOT, key, &k));
    if (FAILED(r))
        return r;
    r = set_num(k, "Direction", output != 0);
    if (SUCCEEDED(r))
        r = set_num(k, "IsRendered", rendered != 0);
    if (SUCCEEDED(r))
        r = set_num(k, "AllowedZero", zero != 0);
    if (SUCCEEDED(r))
        r = set_num(k, "AllowedMany", many != 0);
    if (SUCCEEDED(r) && !same_guid(&to_filter, &none))
        r = set_guid(k, "ConnectsToFilter", &to_filter);
    if (SUCCEEDED(r) && to_pin)
        r = set_text(k, "ConnectsToPin", to_pin);
    RegCloseKey(k);
    return r;
}

static HRESULT WINAPI fm_pin_type(IFilterMapper *s, CLSID filter, LPCWSTR name, CLSID major, CLSID sub)
{
    char at[260], a[GUID_TEXT], b[GUID_TEXT], key[96];
    HKEY pin, k;
    HRESULT r = pin_key(at, &filter, name);
    if (SUCCEEDED(r))
        r = hr(RegOpenKeyA(HKEY_CLASSES_ROOT, at, &pin));
    if (FAILED(r))
        return r;
    guid_str(&major, a);
    guid_str(&sub, b);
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
    char key[260];
    HRESULT r = pin_key(key, &filter, name);
    return FAILED(r) ? r : hr(RegDeleteKeyA(HKEY_CLASSES_ROOT, key));
}

static HRESULT WINAPI fm_del_instance(IFilterMapper *s, CLSID mrid)
{
    char key[96];
    id_key(key, "Filter", &mrid);
    return hr(RegDeleteKeyA(HKEY_CLASSES_ROOT, key));
}

/* the class itself (InprocServer32) stays: DllUnregisterServer has it */
static HRESULT WINAPI fm_del_filter(IFilterMapper *s, CLSID filter)
{
    char key[96];
    HKEY k;
    HRESULT r = fm_del_instance(s, filter);
    id_key(key, "CLSID", &filter);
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
    m->ref = 1;
    com_add();
    HRESULT r = fm_qi(&m->i, iid, out);
    fm_release(&m->i);
    return r;
}
