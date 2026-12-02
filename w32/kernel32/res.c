/* KERNEL32.DLL for win98rw: resources (FindResource, LoadResource, ...).
 * A resource handle points at its IMAGE_RESOURCE_DATA_ENTRY in the image.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

static IMAGE_RESOURCE_DIRECTORY *res_root(HMODULE h, u32 *base)
{
    struct module *m = h ? mod_by_base((u32)h) : exe_mod;
    if (!m)
        return NULL;
    IMAGE_NT_HEADERS *nt = (void *)(m->base + ((IMAGE_DOS_HEADER *)m->base)->e_lfanew);
    IMAGE_DATA_DIRECTORY *dd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_RESOURCE];
    if (!dd->VirtualAddress || !dd->Size)
        return NULL;
    *base = m->base;
    return (void *)(m->base + dd->VirtualAddress);
}

static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

/* a name is an id (< 0x10000), "#123" or a string compared without case */
static int is_id(const WCHAR *w, const char *a, u32 *id)
{
    u32 v = 0;
    if ((u32)(w ? (const void *)w : (const void *)a) < 0x10000) {
        *id = (u32)(w ? (const void *)w : (const void *)a);
        return 1;
    }
    int c = w ? w[0] : (u8)a[0];
    if (c != '#')
        return 0;
    for (int i = 1;; i++) {
        c = w ? w[i] : (u8)a[i];
        if (!c)
            break;
        if (c < '0' || c > '9')
            return 0;
        v = v * 10 + (c - '0');
    }
    *id = v;
    return 1;
}

static IMAGE_RESOURCE_DIRECTORY_ENTRY *find_entry(IMAGE_RESOURCE_DIRECTORY *root, IMAGE_RESOURCE_DIRECTORY *d,
                                                  const WCHAR *w, const char *a)
{
    IMAGE_RESOURCE_DIRECTORY_ENTRY *e = (void *)(d + 1);
    int named = d->NumberOfNamedEntries, n = named + d->NumberOfIdEntries;
    u32 id;
    if (is_id(w, a, &id)) {
        for (int i = named; i < n; i++)
            if (!e[i].NameIsString && e[i].Id == id)
                return &e[i];
        return NULL;
    }
    for (int i = 0; i < named; i++) {
        IMAGE_RESOURCE_DIR_STRING_U *s = (void *)((u8 *)root + e[i].NameOffset);
        int j = 0;
        for (; j < s->Length; j++) {
            int c = w ? w[j] : (u8)a[j];
            if (!c || upper(c) != upper(s->NameString[j]))
                break;
        }
        if (j == s->Length && !(w ? w[j] : a[j]))
            return &e[i];
    }
    return NULL;
}

static IMAGE_RESOURCE_DIRECTORY *subdir(IMAGE_RESOURCE_DIRECTORY *root, IMAGE_RESOURCE_DIRECTORY_ENTRY *e)
{
    return e && e->DataIsDirectory ? (void *)((u8 *)root + e->OffsetToDirectory) : NULL;
}

static HRSRC find(HMODULE h, const WCHAR *wt, const char *at, const WCHAR *wn, const char *an, WORD lang)
{
    u32 base;
    IMAGE_RESOURCE_DIRECTORY *root = res_root(h, &base);
    IMAGE_RESOURCE_DIRECTORY *d = root ? subdir(root, find_entry(root, root, wt, at)) : NULL;
    d = d ? subdir(root, find_entry(root, d, wn, an)) : NULL;
    if (!d) {
        SETERR(root ? ERROR_RESOURCE_NAME_NOT_FOUND : ERROR_RESOURCE_DATA_NOT_FOUND);
        return NULL;
    }
    /* the language asked for, for "neutral" (FindResource) the user's
     * language (GetUserDefaultLangID, nls.c); else one of the same primary
     * language, neutral, US English, any English, the first one */
    IMAGE_RESOURCE_DIRECTORY_ENTRY *e = (void *)(d + 1), *pick = NULL;
    int n = d->NumberOfNamedEntries + d->NumberOfIdEntries, best = 99;
    WORD want = lang ? lang : GetUserDefaultLangID();
    for (int i = 0; i < n; i++) {
        if (e[i].NameIsString)
            continue;
        WORD id = e[i].Id;
        int r = id == want ? 0 : PRIMARYLANGID(id) == PRIMARYLANGID(want) ? 1 : id == 0 ? 2 :
                id == 0x0409 ? 3 : PRIMARYLANGID(id) == LANG_ENGLISH ? 4 : 5;
        if (r < best)
            best = r, pick = &e[i];
    }
    if (!pick && n)
        pick = &e[0];
    if (!pick || pick->DataIsDirectory) {
        SETERR(ERROR_RESOURCE_LANG_NOT_FOUND);
        return NULL;
    }
    return (HRSRC)((u8 *)root + pick->OffsetToData);
}

EXPORT HRSRC WINAPI FindResourceExA(HMODULE h, LPCSTR type, LPCSTR name, WORD lang)
{
    return find(h, NULL, type, NULL, name, lang);
}

EXPORT HRSRC WINAPI FindResourceA(HMODULE h, LPCSTR name, LPCSTR type)
{
    return find(h, NULL, type, NULL, name, 0);
}

EXPORT HRSRC WINAPI FindResourceExW(HMODULE h, LPCWSTR type, LPCWSTR name, WORD lang)
{
    return find(h, type, NULL, name, NULL, lang);
}

EXPORT HRSRC WINAPI FindResourceW(HMODULE h, LPCWSTR name, LPCWSTR type)
{
    return find(h, type, NULL, name, NULL, 0);
}

EXPORT HGLOBAL WINAPI LoadResource(HMODULE h, HRSRC r)
{
    struct module *m = h ? mod_by_base((u32)h) : exe_mod;
    if (!m || !r)
        return NULL;
    return (HGLOBAL)(m->base + ((IMAGE_RESOURCE_DATA_ENTRY *)r)->OffsetToData);
}

EXPORT LPVOID WINAPI LockResource(HGLOBAL g) { return g; }
EXPORT BOOL WINAPI FreeResource(HGLOBAL g) { (void)g; return FALSE; }

EXPORT DWORD WINAPI SizeofResource(HMODULE h, HRSRC r)
{
    (void)h;
    return r ? ((IMAGE_RESOURCE_DATA_ENTRY *)r)->Size : 0;
}

/* EnumResourceNamesA: ids are passed as ids, strings as ASCII copies */
EXPORT BOOL WINAPI EnumResourceNamesA(HMODULE h, LPCSTR type, ENUMRESNAMEPROCA fn, LONG_PTR p)
{
    u32 base;
    IMAGE_RESOURCE_DIRECTORY *root = res_root(h, &base);
    IMAGE_RESOURCE_DIRECTORY *d = root ? subdir(root, find_entry(root, root, NULL, type)) : NULL;
    if (!d) {
        SETERR(ERROR_RESOURCE_TYPE_NOT_FOUND);
        return FALSE;
    }
    IMAGE_RESOURCE_DIRECTORY_ENTRY *e = (void *)(d + 1);
    int n = d->NumberOfNamedEntries + d->NumberOfIdEntries;
    for (int i = 0; i < n; i++) {
        char buf[64];
        LPSTR name;
        if (e[i].NameIsString) {
            IMAGE_RESOURCE_DIR_STRING_U *s = (void *)((u8 *)root + e[i].NameOffset);
            int l = s->Length < 63 ? s->Length : 63;
            for (int j = 0; j < l; j++)
                buf[j] = s->NameString[j] < 128 ? (char)s->NameString[j] : '?';
            buf[l] = 0;
            name = buf;
        } else
            name = (LPSTR)(u32)e[i].Id;
        if (!fn(h, type, name, p))
            break;
    }
    return TRUE;
}

EXPORT BOOL WINAPI EnumResourceLanguagesA(HMODULE h, LPCSTR type, LPCSTR name, ENUMRESLANGPROCA fn, LONG_PTR p)
{
    u32 base;
    IMAGE_RESOURCE_DIRECTORY *root = res_root(h, &base);
    IMAGE_RESOURCE_DIRECTORY *t = root ? subdir(root, find_entry(root, root, NULL, type)) : NULL;
    if (!t) {
        SETERR(ERROR_RESOURCE_TYPE_NOT_FOUND);
        return FALSE;
    }
    IMAGE_RESOURCE_DIRECTORY *d = subdir(root, find_entry(root, t, NULL, name));
    if (!d) {
        SETERR(ERROR_RESOURCE_NAME_NOT_FOUND);
        return FALSE;
    }
    IMAGE_RESOURCE_DIRECTORY_ENTRY *e = (void *)(d + 1);
    int n = d->NumberOfNamedEntries + d->NumberOfIdEntries;
    for (int i = 0; i < n; i++)
        if (!e[i].NameIsString && !fn(h, type, name, (WORD)e[i].Id, p))
            break;
    return TRUE;
}
