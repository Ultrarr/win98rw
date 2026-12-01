/* Shared parts of our DirectMusic DLLs (see dm.h): the class factory,
 * DllGetClassObject/DllCanUnloadNow, creating objects of the other DLLs,
 * RIFF chunks, object descriptors, the system clock.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dm.h"

LONG dm_objects;

static const GUID iid_unknown = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
static const GUID iid_classfactory = { 0x00000001, 0x0000, 0x0000, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };
int is_unknown(REFIID r) { return same_guid(r, &iid_unknown); }

void *dm_alloc(u32 n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n ? n : 1); }
void *dm_realloc(void *p, u32 n)
{
    if (!p)
        return dm_alloc(n);
    return HeapReAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, p, n ? n : 1);
}
void dm_free(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

/* ------------------------------------------------------ class factory */

struct factory {
    IClassFactory iface;
    LONG ref;
    const struct dm_class *cls;
};

static HRESULT WINAPI cf_qi(IClassFactory *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &iid_classfactory)) {
        IClassFactory_AddRef(t);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI cf_addref(IClassFactory *t) { return (ULONG)InterlockedIncrement(&((struct factory *)t)->ref); }
static ULONG WINAPI cf_release(IClassFactory *t)
{
    struct factory *f = (struct factory *)t;
    LONG r = InterlockedDecrement(&f->ref);
    if (!r) {
        dm_free(f);
        dm_obj_del();
    }
    return (ULONG)r;
}
static HRESULT WINAPI cf_create(IClassFactory *t, IUnknown *outer, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return ((struct factory *)t)->cls->create(r, o);
}
static HRESULT WINAPI cf_lock(IClassFactory *t, BOOL l)
{
    if (l)
        dm_obj_add();
    else
        dm_obj_del();
    return S_OK;
}
static const IClassFactoryVtbl cf_vt = { cf_qi, cf_addref, cf_release, cf_create, cf_lock };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    for (unsigned i = 0; i < dm_nclasses; i++)
        if (same_guid(c, dm_classes[i].clsid)) {
            if (!is_unknown(r) && !same_guid(r, &iid_classfactory))
                return E_NOINTERFACE;
            struct factory *f = dm_alloc(sizeof *f);
            if (!f)
                return E_OUTOFMEMORY;
            f->iface.lpVtbl = (IClassFactoryVtbl *)&cf_vt;
            f->ref = 1;
            f->cls = &dm_classes[i];
            dm_obj_add();
            *o = f;
            return S_OK;
        }
    return CLASS_E_CLASSNOTAVAILABLE;
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return dm_objects ? S_FALSE : S_OK; }

/* --------------------------------------------- objects of other DLLs */

/* Which of our DLLs serves a class: used when OLE32 cannot find it in the
 * registry (before the classes are registered, and on systems without
 * the entries). */
static const struct { const GUID *c; const char *dll; } where[] = {
    { &CLSID_DirectMusic, "DMUSIC.DLL" },
    { &CLSID_DirectMusicCollection, "DMUSIC.DLL" },
    { &CLSID_DirectMusicSynth, "DMSYNTH.DLL" },
    { &CLSID_DirectMusicSynthSink, "DMSYNTH.DLL" },
    { &CLSID_DirectMusicLoader, "DMLOADER.DLL" },
    { &CLSID_DirectMusicContainer, "DMLOADER.DLL" },
    { &CLSID_DirectMusicPerformance, "DMIME.DLL" },
    { &CLSID_DirectMusicSegment, "DMIME.DLL" },
    { &CLSID_DirectMusicSegmentState, "DMIME.DLL" },
    { &CLSID_DirectMusicGraph, "DMIME.DLL" },
    { &CLSID_DirectMusicTempoTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicSeqTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicSysExTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicTimeSigTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicMarkerTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicParamControlTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicLyricsTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicSegmentTriggerTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicAudioPathConfig, "DMIME.DLL" },
    { &CLSID_DirectMusicBand, "DMBAND.DLL" },
    { &CLSID_DirectMusicBandTrack, "DMBAND.DLL" },
};

HRESULT dm_create(REFCLSID c, REFIID r, void **out)
{
    *out = NULL;
    for (unsigned i = 0; i < dm_nclasses; i++)       /* one of ours */
        if (same_guid(c, dm_classes[i].clsid))
            return dm_classes[i].create(r, out);
    HRESULT hr = CoCreateInstance(c, NULL, CLSCTX_INPROC_SERVER, r, out);
    if (hr != REGDB_E_CLASSNOTREG && hr != CLASS_E_CLASSNOTAVAILABLE)
        return hr;
    for (unsigned i = 0; i < sizeof where / sizeof where[0]; i++)
        if (same_guid(c, where[i].c)) {
            HMODULE m = LoadLibraryA(where[i].dll);
            if (!m)
                return hr;
            HRESULT (WINAPI *get)(REFCLSID, REFIID, void **) = (void *)GetProcAddress(m, "DllGetClassObject");
            IClassFactory *f;
            if (!get || get(c, &iid_classfactory, (void **)&f) != S_OK)
                return hr;
            hr = IClassFactory_CreateInstance(f, NULL, r, out);
            IClassFactory_Release(f);
            return hr;                  /* the DLL stays loaded */
        }
    return hr;
}

/* ------------------------------------------------------------- time */

REFERENCE_TIME dm_sysclock(void)
{
    LARGE_INTEGER q, f;
    if (!QueryPerformanceCounter(&q) || !QueryPerformanceFrequency(&f) || !f.QuadPart)
        return (REFERENCE_TIME)GetTickCount() * 10000;
    u64 n = (u64)q.QuadPart, hz = (u64)f.QuadPart;
    return (REFERENCE_TIME)((n / hz) * 10000000 + (n % hz) * 10000000 / hz);
}

/* IReferenceClock on the system clock; AdviseTime and AdvisePeriodic
 * are answered by a thread of the clock's own */
struct sysclock {
    IReferenceClock iface;
    LONG ref;
};

static HRESULT WINAPI ck_qi(IReferenceClock *t, REFIID r, void **o)
{
    if (is_unknown(r) || same_guid(r, &IID_IReferenceClock)) {
        IReferenceClock_AddRef(t);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI ck_addref(IReferenceClock *t) { return (ULONG)InterlockedIncrement(&((struct sysclock *)t)->ref); }
static ULONG WINAPI ck_release(IReferenceClock *t)
{
    struct sysclock *c = (struct sysclock *)t;
    LONG r = InterlockedDecrement(&c->ref);
    if (!r) {
        dm_free(c);
        dm_obj_del();
    }
    return (ULONG)r;
}
static HRESULT WINAPI ck_time(IReferenceClock *t, REFERENCE_TIME *p)
{
    if (!p)
        return E_POINTER;
    *p = dm_sysclock();
    return S_OK;
}
static HRESULT WINAPI ck_advise(IReferenceClock *t, REFERENCE_TIME b, REFERENCE_TIME s, HANDLE h, DWORD *c)
{
    return E_NOTIMPL;
}
static HRESULT WINAPI ck_periodic(IReferenceClock *t, REFERENCE_TIME b, REFERENCE_TIME p, HANDLE h, DWORD *c)
{
    return E_NOTIMPL;
}
static HRESULT WINAPI ck_unadvise(IReferenceClock *t, DWORD c) { return S_FALSE; }
/* (void *): newer mingw-w64 headers declare the advise handles and cookies
   as DWORD_PTR (strmif.h), older ones as HANDLE and DWORD (dmusicc.h). */
static const IReferenceClockVtbl ck_vt = { ck_qi, ck_addref, ck_release, ck_time, (void *)ck_advise, (void *)ck_periodic, ck_unadvise };

IReferenceClock *dm_new_sysclock(void)
{
    struct sysclock *c = dm_alloc(sizeof *c);
    if (!c)
        return NULL;
    c->iface.lpVtbl = (IReferenceClockVtbl *)&ck_vt;
    c->ref = 1;
    dm_obj_add();
    return &c->iface;
}

/* ---------------------------------------------------------- strings */

unsigned wlen(const WCHAR *s)
{
    unsigned n = 0;
    while (s && s[n])
        n++;
    return n;
}

void wcopy(WCHAR *d, const WCHAR *s, unsigned n)
{
    unsigned i = 0;
    for (; s && s[i] && i + 1 < n; i++)
        d[i] = s[i];
    if (n)
        d[i] = 0;
}

static WCHAR wlow(WCHAR c) { return c >= 'A' && c <= 'Z' ? (WCHAR)(c + 32) : c; }
int wieq(const WCHAR *a, const WCHAR *b)
{
    for (;; a++, b++) {
        if (wlow(*a) != wlow(*b))
            return 0;
        if (!*a)
            return 1;
    }
}

void wtoa(char *d, const WCHAR *s, unsigned n)
{
    if (!n)
        return;
    int k = WideCharToMultiByte(CP_ACP, 0, s, -1, d, (int)n, NULL, NULL);
    if (k <= 0)
        d[0] = 0;
    d[n - 1] = 0;
}

void atow(WCHAR *d, const char *s, unsigned n)
{
    if (!n)
        return;
    int k = MultiByteToWideChar(CP_ACP, 0, s, -1, d, (int)n);
    if (k <= 0)
        d[0] = 0;
    d[n - 1] = 0;
}

/* ------------------------------------------------------------- RIFF */

int riff_next(const struct chunk *parent, u32 *pos, struct chunk *c)
{
    if (*pos + 8 > parent->size)
        return 0;
    const u8 *p = parent->data + *pos;
    c->id = rd32(p);
    u32 n = rd32(p + 4), left = parent->size - *pos - 8;
    if (n > left)
        n = left;                       /* a cut file: take what is there */
    c->data = p + 8;
    c->size = n;
    c->type = 0;
    if ((c->id == ID_RIFF || c->id == ID_LIST) && n >= 4) {
        c->type = rd32(c->data);
        c->data += 4;
        c->size -= 4;
    }
    *pos += 8 + n + (n & 1);
    return 1;
}

int riff_find(const struct chunk *parent, u32 id, u32 type, struct chunk *c)
{
    u32 pos = 0;
    while (riff_next(parent, &pos, c))
        if (c->id == id && (!type || c->type == type))
            return 1;
    return 0;
}

int riff_open(const u8 *mem, u32 size, struct chunk *c)
{
    struct chunk all = { 0, 0, size, mem };
    u32 pos = 0;
    if (!riff_next(&all, &pos, c))
        return 0;
    return c->id == ID_RIFF;
}

void chunk_get(const struct chunk *c, void *d, u32 n)
{
    memset(d, 0, n);
    memcpy(d, c->data, c->size < n ? c->size : n);
}

HRESULT stream_read_all(IStream *s, u8 **mem, u32 *size)
{
    *mem = NULL;
    *size = 0;
    LARGE_INTEGER zero = { .QuadPart = 0 };
    ULARGE_INTEGER here, end;
    u32 n;
    if (IStream_Seek(s, zero, STREAM_SEEK_CUR, &here) == S_OK &&
        IStream_Seek(s, zero, STREAM_SEEK_END, &end) == S_OK) {
        LARGE_INTEGER back = { .QuadPart = (LONGLONG)here.QuadPart };
        IStream_Seek(s, back, STREAM_SEEK_SET, NULL);
        if (end.QuadPart < here.QuadPart || end.QuadPart - here.QuadPart > 0x7FFFFFFF)
            return E_FAIL;
        n = (u32)(end.QuadPart - here.QuadPart);
        u8 *m = dm_alloc(n + 2);
        if (!m)
            return E_OUTOFMEMORY;
        ULONG got = 0;
        IStream_Read(s, m, n, &got);
        *mem = m;
        *size = got;
        return S_OK;
    }
    /* a stream that cannot seek: read a RIFF header, then the rest */
    u8 h[8];
    ULONG got = 0;
    if (IStream_Read(s, h, 8, &got) != S_OK || got != 8)
        return E_FAIL;
    n = rd32(h + 4) + 8;
    u8 *m = dm_alloc(n + 2);
    if (!m)
        return E_OUTOFMEMORY;
    memcpy(m, h, 8);
    IStream_Read(s, m + 8, n - 8, &got);
    *mem = m;
    *size = got + 8;
    return S_OK;
}

/* -------------------------------------------------------- descriptors */

static void wfield(WCHAR *d, const struct chunk *c, unsigned max)
{
    unsigned n = c->size / 2 < max - 1 ? c->size / 2 : max - 1;
    memcpy(d, c->data, n * 2);
    d[n] = 0;
}

static void unfo(const struct chunk *list, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    if (riff_find(list, DMUS_FOURCC_UNAM_CHUNK, 0, &c)) {
        wfield(d->wszName, &c, DMUS_MAX_NAME);
        d->dwValidData |= DMUS_OBJ_NAME;
    }
}

void desc_from_riff(const struct chunk *form, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    u32 pos = 0;
    while (riff_next(form, &pos, &c)) {
        if (c.id == DMUS_FOURCC_GUID_CHUNK && c.size >= sizeof(GUID)) {
            memcpy(&d->guidObject, c.data, sizeof(GUID));
            d->dwValidData |= DMUS_OBJ_OBJECT;
        } else if (c.id == DMUS_FOURCC_VERSION_CHUNK && c.size >= 8) {
            d->vVersion.dwVersionMS = rd32(c.data);
            d->vVersion.dwVersionLS = rd32(c.data + 4);
            d->dwValidData |= DMUS_OBJ_VERSION;
        } else if (c.id == DMUS_FOURCC_CATEGORY_CHUNK) {
            wfield(d->wszCategory, &c, DMUS_MAX_CATEGORY);
            d->dwValidData |= DMUS_OBJ_CATEGORY;
        } else if (c.id == ID_LIST && c.type == DMUS_FOURCC_UNFO_LIST) {
            unfo(&c, d);
        } else if (c.id == ID_LIST && c.type == FCC('I', 'N', 'F', 'O') && !(d->dwValidData & DMUS_OBJ_NAME)) {
            struct chunk n;             /* DLS files: INFO/INAM, ANSI */
            if (riff_find(&c, FCC('I', 'N', 'A', 'M'), 0, &n)) {
                char a[DMUS_MAX_NAME];
                unsigned k = n.size < DMUS_MAX_NAME - 1 ? n.size : DMUS_MAX_NAME - 1;
                memcpy(a, n.data, k);
                a[k] = 0;
                atow(d->wszName, a, DMUS_MAX_NAME);
                d->dwValidData |= DMUS_OBJ_NAME;
            }
        }
    }
}

void desc_copy(DMUS_OBJECTDESC *d, const DMUS_OBJECTDESC *s)
{
    DWORD v = s->dwValidData;
    if (v & DMUS_OBJ_OBJECT)
        d->guidObject = s->guidObject;
    if (v & DMUS_OBJ_CLASS)
        d->guidClass = s->guidClass;
    if (v & DMUS_OBJ_NAME)
        wcopy(d->wszName, s->wszName, DMUS_MAX_NAME);
    if (v & DMUS_OBJ_CATEGORY)
        wcopy(d->wszCategory, s->wszCategory, DMUS_MAX_CATEGORY);
    if (v & (DMUS_OBJ_FILENAME | DMUS_OBJ_FULLPATH))
        wcopy(d->wszFileName, s->wszFileName, DMUS_MAX_FILENAME);
    if (v & DMUS_OBJ_VERSION)
        d->vVersion = s->vVersion;
    if (v & DMUS_OBJ_DATE)
        d->ftDate = s->ftDate;
    if (v & DMUS_OBJ_MEMORY) {
        d->llMemLength = s->llMemLength;
        d->pbMemData = s->pbMemData;
    }
    if (v & DMUS_OBJ_STREAM)
        d->pStream = s->pStream;
    d->dwValidData |= v;
}

HRESULT ref_load(const struct chunk *refs, IStream *src, REFIID r, void **out)
{
    *out = NULL;
    DMUS_OBJECTDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    struct chunk c;
    u32 pos = 0;
    while (riff_next(refs, &pos, &c)) {
        if (c.id == DMUS_FOURCC_REF_CHUNK && c.size >= sizeof(GUID)) {
            memcpy(&d.guidClass, c.data, sizeof(GUID));
            d.dwValidData |= DMUS_OBJ_CLASS;
        } else if (c.id == DMUS_FOURCC_GUID_CHUNK && c.size >= sizeof(GUID)) {
            memcpy(&d.guidObject, c.data, sizeof(GUID));
            d.dwValidData |= DMUS_OBJ_OBJECT;
        } else if (c.id == DMUS_FOURCC_NAME_CHUNK || c.id == DMUS_FOURCC_FILE_CHUNK ||
                   c.id == DMUS_FOURCC_CATEGORY_CHUNK) {
            WCHAR *w = c.id == DMUS_FOURCC_NAME_CHUNK ? d.wszName :
                       c.id == DMUS_FOURCC_FILE_CHUNK ? d.wszFileName : d.wszCategory;
            unsigned max = c.id == DMUS_FOURCC_FILE_CHUNK ? DMUS_MAX_FILENAME :
                           c.id == DMUS_FOURCC_NAME_CHUNK ? DMUS_MAX_NAME : DMUS_MAX_CATEGORY;
            wfield(w, &c, max);
            d.dwValidData |= c.id == DMUS_FOURCC_NAME_CHUNK ? DMUS_OBJ_NAME :
                             c.id == DMUS_FOURCC_FILE_CHUNK ? DMUS_OBJ_FILENAME : DMUS_OBJ_CATEGORY;
        } else if (c.id == DMUS_FOURCC_VERSION_CHUNK && c.size >= 8) {
            d.vVersion.dwVersionMS = rd32(c.data);
            d.vVersion.dwVersionLS = rd32(c.data + 4);
            d.dwValidData |= DMUS_OBJ_VERSION;
        }
    }
    if (!src)
        return DMUS_E_LOADER_NOCLASSID;
    IDirectMusicGetLoader *gl;
    if (IStream_QueryInterface(src, &IID_IDirectMusicGetLoader, (void **)&gl) != S_OK)
        return DMUS_E_LOADER_FAILEDOPEN;
    IDirectMusicLoader *l;
    HRESULT hr = IDirectMusicGetLoader_GetLoader(gl, &l);
    IDirectMusicGetLoader_Release(gl);
    if (hr != S_OK)
        return hr;
    hr = IDirectMusicLoader_GetObject(l, &d, r, out);
    IDirectMusicLoader_Release(l);
    return hr;
}
