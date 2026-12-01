/* DMLOADER.DLL: the DirectMusic loader (CLSID_DirectMusicLoader,
 * IDirectMusicLoader8) with its file and memory streams (IStream and
 * IDirectMusicGetLoader, so objects can load what they refer to), search
 * directories per class, ScanDirectory, the object cache, and the
 * default GM collection (the registry's GMFilePath, else the built-in
 * set). Windows 98 has no wide file calls, so names go through the ANSI
 * code page, as DirectMusic does there.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "dm.h"

/* ============================================================ loader */

struct entry {
    struct entry *next;
    DMUS_OBJECTDESC d;                  /* what is known: from SetObject, ScanDirectory, loading */
    IDirectMusicObject *obj;            /* the cached object */
};

struct dir {
    GUID cls;
    char path[MAX_PATH];
};

struct loader {
    IDirectMusicLoader8 iface;
    LONG ref;
    CRITICAL_SECTION cs;
    struct entry *list;
    struct dir dirs[24];
    u32 ndirs;
    GUID nocache[24];                   /* classes not cached */
    u32 nnocache;
    u8 nocache_all;
};

static struct loader *ld(IDirectMusicLoader8 *t) { return (struct loader *)t; }

static HRESULT WINAPI l_qi(IDirectMusicLoader8 *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicLoader) || same_guid(r, &IID_IDirectMusicLoader8)) {
        InterlockedIncrement(&ld(t)->ref);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI l_addref(IDirectMusicLoader8 *t) { return (ULONG)InterlockedIncrement(&ld(t)->ref); }
static ULONG WINAPI l_release(IDirectMusicLoader8 *t)
{
    struct loader *l = ld(t);
    LONG r = InterlockedDecrement(&l->ref);
    if (!r) {
        while (l->list) {
            struct entry *e = l->list;
            l->list = e->next;
            if (e->obj)
                IDirectMusicObject_Release(e->obj);
            dm_free(e);
        }
        DeleteCriticalSection(&l->cs);
        dm_free(l);
        dm_obj_del();
    }
    return (ULONG)r;
}

static int caching(struct loader *l, REFGUID c)
{
    if (l->nocache_all)
        return 0;
    for (u32 i = 0; i < l->nnocache; i++)
        if (same_guid(&l->nocache[i], c))
            return 0;
    return 1;
}

static const char *dir_of(struct loader *l, REFGUID c)
{
    for (u32 i = 0; i < l->ndirs; i++)
        if (same_guid(&l->dirs[i].cls, c))
            return l->dirs[i].path;
    for (u32 i = 0; i < l->ndirs; i++)
        if (same_guid(&l->dirs[i].cls, &GUID_DirectMusicAllTypes))
            return l->dirs[i].path;
    return NULL;
}

static int absolute(const char *p)
{
    return p[0] == '\\' || p[0] == '/' || (p[0] && p[1] == ':');
}

static void full_name(struct loader *l, const DMUS_OBJECTDESC *d, char *out)
{
    char f[MAX_PATH];
    wtoa(f, d->wszFileName, sizeof f);
    const char *dir = dir_of(l, &d->guidClass);
    if ((d->dwValidData & DMUS_OBJ_FULLPATH) || absolute(f) || !dir || !dir[0]) {
        strncpy_(out, f, MAX_PATH);
        return;
    }
    unsigned n = strlen(dir);
    snprintf_(out, MAX_PATH, n && (dir[n - 1] == '\\' || dir[n - 1] == '/') ? "%s%s" : "%s\\%s", dir, f);
}

/* does entry e describe the object d asks for? */
static int match(const DMUS_OBJECTDESC *e, const DMUS_OBJECTDESC *d)
{
    if ((d->dwValidData & DMUS_OBJ_CLASS) && (e->dwValidData & DMUS_OBJ_CLASS) &&
        !same_guid(&d->guidClass, &e->guidClass))
        return 0;
    if (d->dwValidData & DMUS_OBJ_OBJECT)
        return (e->dwValidData & DMUS_OBJ_OBJECT) && same_guid(&d->guidObject, &e->guidObject);
    if (d->dwValidData & (DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH))
        return (e->dwValidData & (DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH)) && wieq(d->wszFileName, e->wszFileName);
    if (d->dwValidData & DMUS_OBJ_NAME) {
        if (!(e->dwValidData & DMUS_OBJ_NAME) || !wieq(d->wszName, e->wszName))
            return 0;
        if ((d->dwValidData & DMUS_OBJ_CATEGORY) &&
            (!(e->dwValidData & DMUS_OBJ_CATEGORY) || !wieq(d->wszCategory, e->wszCategory)))
            return 0;
        return 1;
    }
    return 0;
}

static struct entry *find(struct loader *l, const DMUS_OBJECTDESC *d)
{
    for (struct entry *e = l->list; e; e = e->next)
        if (match(&e->d, d))
            return e;
    return NULL;
}

static struct entry *entry_add(struct loader *l, const DMUS_OBJECTDESC *d)
{
    struct entry *e = dm_alloc(sizeof *e);
    if (!e)
        return NULL;
    e->d.dwSize = sizeof e->d;
    desc_copy(&e->d, d);
    e->d.dwValidData &= ~(DMUS_OBJ_MEMORY | DMUS_OBJ_STREAM | DMUS_OBJ_LOADED);
    e->next = l->list;
    l->list = e;
    return e;
}

/* where Windows keeps GM.DLS: the registry's GMFilePath */
static int gm_path(char *out)
{
    HKEY k;
    char v[MAX_PATH];
    DWORD n = sizeof v, type;
    out[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\DirectMusic", 0, KEY_READ, &k))
        return 0;
    int ok = RegQueryValueExA(k, "GMFilePath", NULL, &type, (BYTE *)v, &n) == 0 && (type == REG_SZ || type == REG_EXPAND_SZ);
    RegCloseKey(k);
    if (!ok)
        return 0;
    v[sizeof v - 1] = 0;
    /* %SystemRoot% and %windir% */
    char *p = v;
    if (v[0] == '%') {
        char *e = v + 1;
        while (*e && *e != '%')
            e++;
        if (*e == '%') {
            char w[MAX_PATH];
            GetWindowsDirectoryA(w, sizeof w);
            snprintf_(out, MAX_PATH, "%s%s", w, e + 1);
            p = NULL;
        }
    }
    if (p)
        strncpy_(out, p, MAX_PATH);
    return GetFileAttributesA(out) != 0xFFFFFFFF;
}

static HRESULT load_from(struct loader *l, DMUS_OBJECTDESC *d, IStream *s, IDirectMusicObject **out)
{
    *out = NULL;
    IDirectMusicObject *obj;
    HRESULT hr = dm_create(&d->guidClass, &IID_IDirectMusicObject, (void **)&obj);
    if (hr != S_OK)
        return hr == REGDB_E_CLASSNOTREG ? DMUS_E_LOADER_FAILEDCREATE : hr;
    if (s) {
        IPersistStream *ps;
        hr = IDirectMusicObject_QueryInterface(obj, &IID_IPersistStream, (void **)&ps);
        if (hr == S_OK) {
            hr = IPersistStream_Load(ps, s);
            IPersistStream_Release(ps);
        }
        if (FAILED(hr)) {
            IDirectMusicObject_Release(obj);
            return hr;
        }
    }
    /* the object's own descriptor, with what we were told on top */
    DMUS_OBJECTDESC od;
    memset(&od, 0, sizeof od);
    od.dwSize = sizeof od;
    IDirectMusicObject_GetDescriptor(obj, &od);
    DMUS_OBJECTDESC give = *d;
    give.dwValidData &= ~(DMUS_OBJ_MEMORY | DMUS_OBJ_STREAM);
    if (od.dwValidData & DMUS_OBJ_OBJECT)
        give.dwValidData &= ~DMUS_OBJ_OBJECT;   /* the file's GUID wins */
    IDirectMusicObject_SetDescriptor(obj, &give);
    od.dwValidData = 0;
    IDirectMusicObject_GetDescriptor(obj, &od);
    desc_copy(d, &od);
    *out = obj;
    return S_OK;
}

static HRESULT WINAPI l_get(IDirectMusicLoader8 *t, LPDMUS_OBJECTDESC dd, REFIID r, LPVOID *o)
{
    struct loader *l = ld(t);
    if (!dd || !o)
        return E_POINTER;
    *o = NULL;
    DMUS_OBJECTDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    desc_copy(&d, dd);
    if (!(d.dwValidData & DMUS_OBJ_CLASS))
        return DMUS_E_LOADER_NOCLASSID;
    EnterCriticalSection(&l->cs);
    struct entry *e = (d.dwValidData & (DMUS_OBJ_MEMORY | DMUS_OBJ_STREAM)) && !(d.dwValidData & DMUS_OBJ_OBJECT)
                          ? NULL : find(l, &d);
    if (e && e->obj) {
        HRESULT hr = IDirectMusicObject_QueryInterface(e->obj, r, o);
        LeaveCriticalSection(&l->cs);
        return hr;
    }
    /* where to load it from: the stream or memory given, else a file
     * (named, or known from SetObject/ScanDirectory) */
    IStream *s = NULL;
    HRESULT hr = S_OK;
    if (d.dwValidData & DMUS_OBJ_STREAM) {
        s = d.pStream;
        if (s)
            IStream_AddRef(s);
    } else if (d.dwValidData & DMUS_OBJ_MEMORY) {
        hr = stream_new((IDirectMusicLoader *)&l->iface, NULL, d.pbMemData, (u64)d.llMemLength, &s);
    } else {
        DMUS_OBJECTDESC f = d;
        if (!(f.dwValidData & (DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH)) && e &&
            (e->d.dwValidData & (DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH))) {
            wcopy(f.wszFileName, e->d.wszFileName, DMUS_MAX_FILENAME);
            f.dwValidData |= e->d.dwValidData & (DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH);
        }
        char path[MAX_PATH];
        if (f.dwValidData & (DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH)) {
            full_name(l, &f, path);
            hr = stream_new((IDirectMusicLoader *)&l->iface, path, NULL, 0, &s);
        } else if ((d.dwValidData & DMUS_OBJ_OBJECT) && same_guid(&d.guidObject, &GUID_DefaultGMCollection)) {
            if (gm_path(path))
                hr = stream_new((IDirectMusicLoader *)&l->iface, path, NULL, 0, &s);
            /* else no stream: a fresh collection is our built-in set */
        } else
            hr = DMUS_E_LOADER_NOFILENAME;
    }
    if (hr != S_OK) {
        LeaveCriticalSection(&l->cs);
        return hr;
    }
    IDirectMusicObject *obj;
    LeaveCriticalSection(&l->cs);       /* objects load what they refer to through us */
    hr = load_from(l, &d, s, &obj);
    if (s)
        IStream_Release(s);
    if (hr != S_OK)
        return hr;
    if ((d.dwValidData & DMUS_OBJ_OBJECT) && same_guid(&d.guidClass, &CLSID_DirectMusicCollection) &&
        same_guid(&dd->guidObject, &GUID_DefaultGMCollection) && (dd->dwValidData & DMUS_OBJ_OBJECT)) {
        d.guidObject = GUID_DefaultGMCollection;    /* it answers to that GUID from now on */
        DMUS_OBJECTDESC g;
        memset(&g, 0, sizeof g);
        g.dwSize = sizeof g;
        g.dwValidData = DMUS_OBJ_OBJECT;
        g.guidObject = GUID_DefaultGMCollection;
        IDirectMusicObject_SetDescriptor(obj, &g);
    }
    EnterCriticalSection(&l->cs);
    if (caching(l, &d.guidClass)) {
        struct entry *c = e && !e->obj ? e : find(l, &d);
        if (!c || c->obj)
            c = entry_add(l, &d);
        else
            desc_copy(&c->d, &d);
        if (c) {
            c->d.dwValidData &= ~(DMUS_OBJ_MEMORY | DMUS_OBJ_STREAM);
            c->d.dwValidData |= DMUS_OBJ_LOADED;
            c->obj = obj;
            IDirectMusicObject_AddRef(obj);
        }
    }
    LeaveCriticalSection(&l->cs);
    hr = IDirectMusicObject_QueryInterface(obj, r, o);
    IDirectMusicObject_Release(obj);
    return hr;
}

static HRESULT WINAPI l_set(IDirectMusicLoader8 *t, LPDMUS_OBJECTDESC d)
{
    struct loader *l = ld(t);
    if (!d)
        return E_POINTER;
    EnterCriticalSection(&l->cs);
    struct entry *e = find(l, d);
    if (e)
        desc_copy(&e->d, d);
    else
        e = entry_add(l, d);
    LeaveCriticalSection(&l->cs);
    return e ? S_OK : E_OUTOFMEMORY;
}

static HRESULT WINAPI l_setdir(IDirectMusicLoader8 *t, REFGUID c, WCHAR *path, BOOL clear)
{
    struct loader *l = ld(t);
    char p[MAX_PATH];
    if (path)
        wtoa(p, path, sizeof p);
    else
        GetCurrentDirectoryA(sizeof p, p);
    if (GetFileAttributesA(p) == 0xFFFFFFFF)
        return DMUS_E_LOADER_BADPATH;
    EnterCriticalSection(&l->cs);
    if (clear) {
        /* forget what was known of files of the class (not loaded objects) */
        for (struct entry **q = &l->list; *q;) {
            struct entry *e = *q;
            if (!e->obj && (same_guid(c, &GUID_DirectMusicAllTypes) || same_guid(&e->d.guidClass, c))) {
                *q = e->next;
                dm_free(e);
            } else
                q = &e->next;
        }
    }
    struct dir *d = NULL;
    for (u32 i = 0; i < l->ndirs; i++)
        if (same_guid(&l->dirs[i].cls, c))
            d = &l->dirs[i];
    if (same_guid(c, &GUID_DirectMusicAllTypes))
        l->ndirs = 0, d = NULL;          /* one directory for all classes */
    if (!d && l->ndirs < sizeof l->dirs / sizeof l->dirs[0])
        d = &l->dirs[l->ndirs++];
    HRESULT hr = S_OK;
    if (d) {
        if (d->path[0] && !stricmp_(d->path, p))
            hr = S_FALSE;
        d->cls = *c;
        strncpy_(d->path, p, sizeof d->path);
    }
    LeaveCriticalSection(&l->cs);
    return hr;
}

static HRESULT WINAPI l_scan(IDirectMusicLoader8 *t, REFGUID c, WCHAR *ext, WCHAR *cachefile)
{
    struct loader *l = ld(t);
    if (!ext)
        return E_POINTER;
    if (same_guid(c, &GUID_DirectMusicAllTypes))
        return REGDB_E_CLASSNOTREG;
    char pattern[MAX_PATH], e[16];
    wtoa(e, ext, sizeof e);
    EnterCriticalSection(&l->cs);
    const char *dir = dir_of(l, c);
    snprintf_(pattern, sizeof pattern, "%s%s*.%s", dir ? dir : "", dir && dir[0] ? "\\" : "", e[0] == '*' ? "*" : e);
    LeaveCriticalSection(&l->cs);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return S_FALSE;
    IDirectMusicObject *probe;
    if (dm_create(c, &IID_IDirectMusicObject, (void **)&probe) != S_OK) {
        FindClose(h);
        return REGDB_E_CLASSNOTREG;
    }
    HRESULT hr = S_FALSE;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            continue;
        char path[MAX_PATH];
        snprintf_(path, sizeof path, "%s%s%s", dir ? dir : "", dir && dir[0] ? "\\" : "", fd.cFileName);
        IStream *s;
        if (stream_new((IDirectMusicLoader *)&l->iface, path, NULL, 0, &s) != S_OK)
            continue;
        DMUS_OBJECTDESC d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        if (IDirectMusicObject_ParseDescriptor(probe, s, &d) == S_OK) {
            d.guidClass = *c;
            d.dwValidData |= DMUS_OBJ_CLASS | DMUS_OBJ_FILENAME;
            atow(d.wszFileName, fd.cFileName, DMUS_MAX_FILENAME);
            EnterCriticalSection(&l->cs);
            struct entry *x = (d.dwValidData & DMUS_OBJ_OBJECT) ? find(l, &d) : NULL;
            if (x)
                desc_copy(&x->d, &d);
            else
                entry_add(l, &d);
            LeaveCriticalSection(&l->cs);
            hr = S_OK;
        }
        IStream_Release(s);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    IDirectMusicObject_Release(probe);
    return hr;
}

static HRESULT WINAPI l_cache(IDirectMusicLoader8 *t, IDirectMusicObject *o)
{
    struct loader *l = ld(t);
    if (!o)
        return E_POINTER;
    DMUS_OBJECTDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    IDirectMusicObject_GetDescriptor(o, &d);
    EnterCriticalSection(&l->cs);
    struct entry *e = find(l, &d);
    HRESULT hr = S_OK;
    if (e && e->obj == o)
        hr = S_FALSE;
    else {
        if (!e)
            e = entry_add(l, &d);
        if (e) {
            if (e->obj)
                IDirectMusicObject_Release(e->obj);
            e->obj = o;
            IDirectMusicObject_AddRef(o);
        } else
            hr = E_OUTOFMEMORY;
    }
    LeaveCriticalSection(&l->cs);
    return hr;
}

static HRESULT WINAPI l_release_obj(IDirectMusicLoader8 *t, IDirectMusicObject *o)
{
    struct loader *l = ld(t);
    if (!o)
        return E_POINTER;
    EnterCriticalSection(&l->cs);
    HRESULT hr = S_FALSE;
    for (struct entry *e = l->list; e; e = e->next)
        if (e->obj == o) {
            IDirectMusicObject_Release(o);
            e->obj = NULL;
            e->d.dwValidData &= ~DMUS_OBJ_LOADED;
            hr = S_OK;
            break;
        }
    LeaveCriticalSection(&l->cs);
    return hr;
}

static HRESULT WINAPI l_clear(IDirectMusicLoader8 *t, REFGUID c)
{
    struct loader *l = ld(t);
    EnterCriticalSection(&l->cs);
    for (struct entry *e = l->list; e; e = e->next)
        if (e->obj && (same_guid(c, &GUID_DirectMusicAllTypes) || same_guid(&e->d.guidClass, c))) {
            IDirectMusicObject_Release(e->obj);
            e->obj = NULL;
            e->d.dwValidData &= ~DMUS_OBJ_LOADED;
        }
    LeaveCriticalSection(&l->cs);
    return S_OK;
}

static HRESULT WINAPI l_enable(IDirectMusicLoader8 *t, REFGUID c, BOOL on)
{
    struct loader *l = ld(t);
    EnterCriticalSection(&l->cs);
    int was = caching(l, c);
    if (same_guid(c, &GUID_DirectMusicAllTypes)) {
        l->nocache_all = (u8)!on;
        l->nnocache = 0;
    } else if (on) {
        for (u32 i = 0; i < l->nnocache; i++)
            if (same_guid(&l->nocache[i], c))
                l->nocache[i] = l->nocache[--l->nnocache];
    } else if (was && l->nnocache < sizeof l->nocache / sizeof l->nocache[0])
        l->nocache[l->nnocache++] = *c;
    LeaveCriticalSection(&l->cs);
    if (!on)
        l_clear(t, c);
    return !was == !on ? S_FALSE : S_OK;
}

static HRESULT WINAPI l_enum(IDirectMusicLoader8 *t, REFGUID c, DWORD i, LPDMUS_OBJECTDESC d)
{
    struct loader *l = ld(t);
    if (!d)
        return E_POINTER;
    EnterCriticalSection(&l->cs);
    HRESULT hr = S_FALSE;
    for (struct entry *e = l->list; e; e = e->next)
        if (same_guid(c, &GUID_DirectMusicAllTypes) || same_guid(&e->d.guidClass, c)) {
            if (!i--) {
                DWORD size = d->dwSize;
                memset(d, 0, size < sizeof *d ? size : sizeof *d);
                d->dwSize = size;
                desc_copy(d, &e->d);
                hr = S_OK;
                break;
            }
        }
    LeaveCriticalSection(&l->cs);
    return hr;
}

static void WINAPI l_garbage(IDirectMusicLoader8 *t) { }

static HRESULT WINAPI l_release_unk(IDirectMusicLoader8 *t, IUnknown *u)
{
    IDirectMusicObject *o;
    if (!u)
        return E_POINTER;
    if (IUnknown_QueryInterface(u, &IID_IDirectMusicObject, (void **)&o) != S_OK)
        return E_FAIL;
    HRESULT hr = l_release_obj(t, o);
    IDirectMusicObject_Release(o);
    return hr;
}

static HRESULT WINAPI l_fromfile(IDirectMusicLoader8 *t, REFGUID c, REFIID r, WCHAR *path, void **o)
{
    if (!path || !o)
        return E_POINTER;
    DMUS_OBJECTDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    d.guidClass = *c;
    wcopy(d.wszFileName, path, DMUS_MAX_FILENAME);
    char a[MAX_PATH];
    wtoa(a, path, sizeof a);
    d.dwValidData = DMUS_OBJ_CLASS | (absolute(a) ? DMUS_OBJ_FULLPATH : DMUS_OBJ_FILENAME);
    return l_get(t, &d, r, o);
}

static const IDirectMusicLoader8Vtbl loader_vt = {
    l_qi, l_addref, l_release, l_get, l_set, l_setdir, l_scan, l_cache, l_release_obj, l_clear, l_enable,
    l_enum, l_garbage, l_release_unk, l_fromfile,
};

static HRESULT loader_create(REFIID r, void **o)
{
    struct loader *l = dm_alloc(sizeof *l);
    if (!l)
        return E_OUTOFMEMORY;
    l->iface.lpVtbl = (IDirectMusicLoader8Vtbl *)&loader_vt;
    l->ref = 1;
    InitializeCriticalSection(&l->cs);
    dm_obj_add();
    HRESULT hr = l_qi(&l->iface, r, o);
    l_release(&l->iface);
    return hr;
}

/* ========================================================= the DLL */

const struct dm_class dm_classes[] = {
    { &CLSID_DirectMusicLoader, loader_create },
};
const unsigned dm_nclasses = 1;

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
