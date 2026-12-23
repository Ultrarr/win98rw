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

/* The three levels of the resource directory, for the A and W calls. As
 * on Windows 98 (docs/testing/win32.md#wide-character-calls): the types and names
 * found are passed as ids or copies of the strings, those the caller gave
 * as they were given; the result is the last one of the callback, FALSE
 * when there is nothing to enumerate, and the last error stays. */
enum { RES_TYPES, RES_NAMES, RES_LANGS };

static BOOL res_enum(int level, int wide, HMODULE h, const void *type, const void *name, void *fn, LONG_PTR p)
{
    u32 base;
    IMAGE_RESOURCE_DIRECTORY *root = res_root(h, &base), *d = root;
    if (d && level > RES_TYPES)
        d = subdir(root, find_entry(root, d, wide ? type : NULL, wide ? NULL : type));
    if (d && level > RES_NAMES)
        d = subdir(root, find_entry(root, d, wide ? name : NULL, wide ? NULL : name));
    if (!d)
        return FALSE;
    IMAGE_RESOURCE_DIRECTORY_ENTRY *e = (void *)(d + 1);
    int n = d->NumberOfNamedEntries + d->NumberOfIdEntries;
    BOOL r = FALSE;
    for (int i = 0; i < n; i++) {
        void *id = (void *)(u32)e[i].Id, *copy = NULL;
        if (e[i].NameIsString) {
            if (level == RES_LANGS)
                continue;
            IMAGE_RESOURCE_DIR_STRING_U *s = (void *)((u8 *)root + e[i].NameOffset);
            u32 size = (s->Length + 1u) * 2;
            id = copy = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, size);
            if (!copy)
                return FALSE;
            if (wide)
                memcpy(copy, s->NameString, s->Length * 2);
            else
                WideCharToMultiByte(CP_ACP, 0, s->NameString, s->Length, copy, size - 1, NULL, NULL);
        }
        if (level == RES_TYPES)
            r = ((ENUMRESTYPEPROCA)fn)(h, id, p);
        else if (level == RES_NAMES)
            r = ((ENUMRESNAMEPROCA)fn)(h, type, id, p);
        else
            r = ((ENUMRESLANGPROCA)fn)(h, type, name, (WORD)e[i].Id, p);
        if (copy)
            HeapFree(GetProcessHeap(), 0, copy);
        if (!r)
            break;
    }
    return r;
}

EXPORT BOOL WINAPI EnumResourceTypesA(HMODULE h, ENUMRESTYPEPROCA fn, LONG_PTR p)
{
    return res_enum(RES_TYPES, 0, h, NULL, NULL, fn, p);
}
EXPORT BOOL WINAPI EnumResourceTypesW(HMODULE h, ENUMRESTYPEPROCW fn, LONG_PTR p)
{
    return res_enum(RES_TYPES, 1, h, NULL, NULL, fn, p);
}
EXPORT BOOL WINAPI EnumResourceNamesA(HMODULE h, LPCSTR type, ENUMRESNAMEPROCA fn, LONG_PTR p)
{
    return res_enum(RES_NAMES, 0, h, type, NULL, fn, p);
}
EXPORT BOOL WINAPI EnumResourceNamesW(HMODULE h, LPCWSTR type, ENUMRESNAMEPROCW fn, LONG_PTR p)
{
    return res_enum(RES_NAMES, 1, h, type, NULL, fn, p);
}
EXPORT BOOL WINAPI EnumResourceLanguagesA(HMODULE h, LPCSTR type, LPCSTR name, ENUMRESLANGPROCA fn, LONG_PTR p)
{
    return res_enum(RES_LANGS, 0, h, type, name, fn, p);
}
EXPORT BOOL WINAPI EnumResourceLanguagesW(HMODULE h, LPCWSTR type, LPCWSTR name, ENUMRESLANGPROCW fn, LONG_PTR p)
{
    return res_enum(RES_LANGS, 1, h, type, name, fn, p);
}
