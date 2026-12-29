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

#define OBJ_FILE (DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH)
#define OBJ_DATA (DMUS_OBJ_MEMORY | DMUS_OBJ_STREAM)    /* where it is now: not kept */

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

static const struct com_if l_ifs[] = { { &IID_IDirectMusicLoader, 0 }, { &IID_IDirectMusicLoader8, 0 }, { NULL, 0 } };
static void l_end(struct loader *l)
{
    while (l->list) {
        struct entry *e = l->list;
        l->list = e->next;
        com_drop(e->obj);
        mem_free(e);
    }
    DeleteCriticalSection(&l->cs);
}
COM_OBJECT(l, IDirectMusicLoader8, struct loader)

/* is an object of class c one of those asked for? */
static int in_class(REFGUID asked, REFGUID c)
{
    return same_guid(asked, &GUID_DirectMusicAllTypes) || same_guid(c, asked);
}

static void forget(struct entry *e)     /* the cached object; what is known of it stays */
{
    com_set(&e->obj, NULL);
    e->d.dwValidData &= ~DMUS_OBJ_LOADED;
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
    if (d->dwValidData & OBJ_FILE)
        return (e->dwValidData & OBJ_FILE) && wieq(d->wszFileName, e->wszFileName);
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
    struct entry *e = mem_alloc(sizeof *e);
    if (!e)
        return NULL;
    desc_init(&e->d, NULL);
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
    desc_init(&od, NULL);
    IDirectMusicObject_GetDescriptor(obj, &od);
    DMUS_OBJECTDESC give = *d;
    give.dwValidData &= ~OBJ_DATA;
    if (od.dwValidData & DMUS_OBJ_OBJECT)
        give.dwValidData &= ~DMUS_OBJ_OBJECT;   /* the file's GUID wins */
    IDirectMusicObject_SetDescriptor(obj, &give);
    od.dwValidData = 0;
    IDirectMusicObject_GetDescriptor(obj, &od);
    desc_copy(d, &od);
    *out = obj;
    return S_OK;
}

/* where to load it from: the stream or memory given, else a file (named,
 * or known from SetObject/ScanDirectory). No stream for the default GM
 * collection without its file: a fresh collection is our built-in set. */
static HRESULT source(struct loader *l, const DMUS_OBJECTDESC *d, const struct entry *e, IStream **s)
{
    IDirectMusicLoader *us = (IDirectMusicLoader *)&l->iface;
    char path[MAX_PATH];
    *s = NULL;
    if (d->dwValidData & DMUS_OBJ_STREAM) {
        *s = com_ref(d->pStream);
        return S_OK;
    }
    if (d->dwValidData & DMUS_OBJ_MEMORY)
        return stream_new(us, NULL, d->pbMemData, (u64)d->llMemLength, s);
    DMUS_OBJECTDESC f = *d;
    if (!(f.dwValidData & OBJ_FILE) && e && (e->d.dwValidData & OBJ_FILE)) {
        wcopy(f.wszFileName, e->d.wszFileName, DMUS_MAX_FILENAME);
        f.dwValidData |= e->d.dwValidData & OBJ_FILE;
    }
    if (f.dwValidData & OBJ_FILE)
        full_name(l, &f, path);
    else if (!(d->dwValidData & DMUS_OBJ_OBJECT) || !same_guid(&d->guidObject, &GUID_DefaultGMCollection))
        return DMUS_E_LOADER_NOFILENAME;
    else if (!gm_path(path))
        return S_OK;
    /* A cached streaming wave keeps its file open. It has no external
     * references and must not keep this loader alive through the file. */
    return stream_new(same_guid(&d->guidClass, &CLSID_DirectSoundWave) ? NULL : us, path, NULL, 0, s);
}

static HRESULT WINAPI l_get(IDirectMusicLoader8 *t, LPDMUS_OBJECTDESC dd, REFIID r, LPVOID *o)
{
    struct loader *l = ld(t);
    if (!dd || !o)
        return E_POINTER;
    *o = NULL;
    DMUS_OBJECTDESC d;
    desc_init(&d, NULL);
    desc_copy(&d, dd);
    if (!(d.dwValidData & DMUS_OBJ_CLASS))
        return DMUS_E_LOADER_NOCLASSID;
    struct entry *e = NULL;
    IStream *s;
    {
        HOLD(&l->cs);
        if (!(d.dwValidData & OBJ_DATA) || (d.dwValidData & DMUS_OBJ_OBJECT))
            e = find(l, &d);
        if (e && e->obj)
            return IDirectMusicObject_QueryInterface(e->obj, r, o);
        HRESULT hr = source(l, &d, e, &s);
        if (hr != S_OK)
            return hr;
    }
    IDirectMusicObject *obj;            /* not locked: objects load what they refer to through us */
    HRESULT hr = load_from(l, &d, s, &obj);
    com_drop(s);
    if (hr != S_OK)
        return hr;
    if ((d.dwValidData & DMUS_OBJ_OBJECT) && same_guid(&d.guidClass, &CLSID_DirectMusicCollection) &&
        same_guid(&dd->guidObject, &GUID_DefaultGMCollection) && (dd->dwValidData & DMUS_OBJ_OBJECT)) {
        d.guidObject = GUID_DefaultGMCollection;    /* it answers to that GUID from now on */
        DMUS_OBJECTDESC g;
        desc_init(&g, NULL);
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
            c->d.dwValidData &= ~OBJ_DATA;
            c->d.dwValidData |= DMUS_OBJ_LOADED;
            c->obj = com_ref(obj);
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
    HOLD(&l->cs);
    struct entry *e = find(l, d);
    if (e)
        desc_copy(&e->d, d);
    else
        e = entry_add(l, d);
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
    HOLD(&l->cs);
    if (clear) {
        /* forget what was known of files of the class (not loaded objects) */
        for (struct entry **q = &l->list; *q;) {
            struct entry *e = *q;
            if (!e->obj && in_class(c, &e->d.guidClass)) {
                *q = e->next;
                mem_free(e);
            } else
                q = &e->next;
        }
    }
    struct dir *d = NULL;
    for (u32 i = 0; i < l->ndirs; i++)
        if (same_guid(&l->dirs[i].cls, c))
            d = &l->dirs[i];
    if (same_guid(c, &GUID_DirectMusicAllTypes)) {      /* one directory for all classes */
        l->ndirs = 0;
        d = NULL;
    }
    if (!d && l->ndirs < sizeof l->dirs / sizeof l->dirs[0])
        d = &l->dirs[l->ndirs++];
    HRESULT hr = S_OK;
    if (d) {
        if (d->path[0] && !stricmp_(d->path, p))
            hr = S_FALSE;
        d->cls = *c;
        strncpy_(d->path, p, sizeof d->path);
    }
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
        desc_init(&d, NULL);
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
    desc_init(&d, NULL);
    IDirectMusicObject_GetDescriptor(o, &d);
    HOLD(&l->cs);
    struct entry *e = find(l, &d);
    if (e && e->obj == o)
        return S_FALSE;
    if (!e && !(e = entry_add(l, &d)))
        return E_OUTOFMEMORY;
    com_set(&e->obj, o);
    return S_OK;
}

static HRESULT WINAPI l_release_obj(IDirectMusicLoader8 *t, IDirectMusicObject *o)
{
    struct loader *l = ld(t);
    if (!o)
        return E_POINTER;
    HOLD(&l->cs);
    for (struct entry *e = l->list; e; e = e->next)
        if (e->obj == o) {
            forget(e);
            return S_OK;
        }
    return S_FALSE;
}

static HRESULT WINAPI l_clear(IDirectMusicLoader8 *t, REFGUID c)
{
    struct loader *l = ld(t);
    HOLD(&l->cs);
    for (struct entry *e = l->list; e; e = e->next)
        if (e->obj && in_class(c, &e->d.guidClass))
            forget(e);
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
    HOLD(&l->cs);
    for (struct entry *e = l->list; e; e = e->next)
        if (in_class(c, &e->d.guidClass) && !i--) {
            DWORD size = d->dwSize;
            memset(d, 0, size < sizeof *d ? size : sizeof *d);
            d->dwSize = size;
            desc_copy(d, &e->d);
            return S_OK;
        }
    return S_FALSE;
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
    desc_init(&d, NULL);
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
    struct loader *l = mem_alloc(sizeof *l);
    if (!l)
        return E_OUTOFMEMORY;
    l->iface.lpVtbl = (IDirectMusicLoader8Vtbl *)&loader_vt;
    l->ref = 1;
    InitializeCriticalSection(&l->cs);
    com_add();
    HRESULT hr = l_qi(&l->iface, r, o);
    l_release(&l->iface);
    return hr;
}

/* ========================================================= the DLL */

const struct com_class com_classes[] = {
    COM_CLASS(&CLSID_DirectMusicLoader, loader_create),
};
const unsigned com_nclasses = sizeof com_classes / sizeof com_classes[0];

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
