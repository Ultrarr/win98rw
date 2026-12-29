/* Shared parts of our DirectMusic DLLs (see dm.h): creating objects
 * of the other DLLs, RIFF chunks, object descriptors, the system clock.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dm.h"

void *mem_grow(void *p, u32 n)
{
    if (!p)
        return mem_alloc(n);
    return HeapReAlloc(mem_heap(), HEAP_ZERO_MEMORY, p, n ? n : 1);
}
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
    { &CLSID_DirectMusicBand, "DMIME.DLL" },
    { &CLSID_DirectSoundWave, "DMIME.DLL" },
    { &CLSID_DirectMusicWaveTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicStyle, "DMIME.DLL" },
    { &CLSID_DirectMusicStyleTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicChordTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicBandTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicCommandTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicMuteTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicMotifTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicPatternTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicSignPostTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicChordMapTrack, "DMIME.DLL" },
    { &CLSID_DirectMusicChordMap, "DMIME.DLL" },
    { &CLSID_DirectMusicComposer, "DMIME.DLL" },
};

HRESULT dm_create(REFCLSID c, REFIID r, void **out)
{
    *out = NULL;
    for (unsigned i = 0; i < com_nclasses; i++)       /* one of ours */
        if (same_guid(c, com_classes[i].clsid))
            return com_classes[i].create(r, out);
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
            if (!get || get(c, &com_iid_factory, (void **)&f) != S_OK)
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

REFERENCE_TIME dm_now(IReferenceClock *c)
{
    REFERENCE_TIME t = 0;
    return c && IReferenceClock_GetTime(c, &t) == S_OK ? t : dm_sysclock();
}

/* IReferenceClock on the system clock; AdviseTime and AdvisePeriodic
 * are answered by a thread of the clock's own */
struct sysclock {
    IReferenceClock iface;
    LONG ref;
};

static const struct com_if ck_ifs[] = { { &IID_IReferenceClock, 0 }, { NULL, 0 } };
static void ck_end(struct sysclock *c) { }
COM_OBJECT(ck, IReferenceClock, struct sysclock)
COM_GET(ck_time, IReferenceClock, REFERENCE_TIME, dm_sysclock())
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
    struct sysclock *c = mem_alloc(sizeof *c);
    if (!c)
        return NULL;
    c->iface.lpVtbl = (IReferenceClockVtbl *)&ck_vt;
    c->ref = 1;
    com_add();
    return &c->iface;
}

HRESULT dm_property(IUnknown *u, KSPROPERTY *p, ULONG plen, void *data, ULONG n, ULONG *ret)
{
    IKsControl *k;
    if (IUnknown_QueryInterface(u, &IID_IKsControl, (void **)&k) != S_OK)
        return DMUS_E_UNKNOWN_PROPERTY;
    HRESULT hr = IKsControl_KsProperty(k, p, plen, data, n, ret);
    IKsControl_Release(k);
    return hr;
}

IDirectSound *dm_new_dsound(HWND hwnd)
{
    HMODULE m = LoadLibraryA("DSOUND.DLL");
    HRESULT (WINAPI *create)(LPCGUID, IDirectSound **, IUnknown *) =
        m ? (void *)GetProcAddress(m, "DirectSoundCreate") : NULL;
    IDirectSound *ds = NULL;
    if (!create || FAILED(create(NULL, &ds, NULL)))
        return NULL;
    if (!hwnd) {                        /* USER32 only if the program has it */
        HMODULE u = GetModuleHandleA("USER32.DLL");
        HWND (WINAPI *desk)(void) = u ? (void *)GetProcAddress(u, "GetDesktopWindow") : NULL;
        hwnd = desk ? desk() : (HWND)1; /* no window: DirectSound refuses NULL */
    }
    IDirectSound_SetCooperativeLevel(ds, hwnd, DSSCL_PRIORITY);
    return ds;
}

/* ---------------------------------------------------------- strings */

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
        u8 *m = mem_alloc(n + 2);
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
    u8 *m = mem_alloc(n + 2);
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

int info_name(const struct chunk *info, WCHAR *name, unsigned max)
{
    struct chunk c;
    if (!riff_find(info, FCC('I', 'N', 'A', 'M'), 0, &c))
        return 0;
    char a[DMUS_MAX_NAME];
    unsigned n = c.size < max - 1 ? c.size : max - 1;
    memcpy(a, c.data, n);
    a[n] = 0;
    atow(name, a, max);
    return 1;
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
            if (info_name(&c, d->wszName, DMUS_MAX_NAME))
                d->dwValidData |= DMUS_OBJ_NAME;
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

void desc_init(DMUS_OBJECTDESC *d, const GUID *clsid)
{
    memset(d, 0, sizeof *d);
    d->dwSize = sizeof *d;
    if (clsid) {
        d->guidClass = *clsid;
        d->dwValidData = DMUS_OBJ_CLASS;
    }
}

/* ---------------------------- IDirectMusicObject and IPersistStream */

static IUnknown *of_obj(IDirectMusicObject *t) { return OBJ(struct dmobj, obj, t)->of; }
static HRESULT WINAPI o_qi(IDirectMusicObject *t, REFIID r, void **out) { return IUnknown_QueryInterface(of_obj(t), r, out); }
static ULONG WINAPI o_addref(IDirectMusicObject *t) { return IUnknown_AddRef(of_obj(t)); }
static ULONG WINAPI o_release(IDirectMusicObject *t) { return IUnknown_Release(of_obj(t)); }
COM_GET(o_getdesc, IDirectMusicObject, DMUS_OBJECTDESC, OBJ(struct dmobj, obj, t)->desc)
static HRESULT WINAPI o_setdesc(IDirectMusicObject *t, DMUS_OBJECTDESC *d)
{
    struct dmobj *o = OBJ(struct dmobj, obj, t);
    if (!d)
        return E_POINTER;
    desc_copy(&o->desc, d);
    o->desc.dwValidData &= ~(DMUS_OBJ_MEMORY | DMUS_OBJ_STREAM);
    return S_OK;
}
static HRESULT WINAPI o_parse(IDirectMusicObject *t, IStream *s, DMUS_OBJECTDESC *d)
{
    const struct dmobj_kind *k = OBJ(struct dmobj, obj, t)->kind;
    u8 *mem;
    u32 size;
    if (!s || !d)
        return E_POINTER;
    HRESULT hr = stream_read_all(s, &mem, &size);
    if (FAILED(hr))
        return k->unreadable ? k->unreadable : hr;
    desc_init(d, NULL);
    hr = k->parse(mem, size, d);
    if (SUCCEEDED(hr)) {
        d->guidClass = *k->clsid;
        d->dwValidData |= DMUS_OBJ_CLASS;
    }
    mem_free(mem);
    return hr;
}
static const IDirectMusicObjectVtbl obj_vt = { o_qi, o_addref, o_release, o_getdesc, o_setdesc, o_parse };

static IUnknown *of_ps(IPersistStream *t) { return OBJ(struct dmobj, ps, t)->of; }
static HRESULT WINAPI ps_qi(IPersistStream *t, REFIID r, void **out) { return IUnknown_QueryInterface(of_ps(t), r, out); }
static ULONG WINAPI ps_addref(IPersistStream *t) { return IUnknown_AddRef(of_ps(t)); }
static ULONG WINAPI ps_release(IPersistStream *t) { return IUnknown_Release(of_ps(t)); }
COM_GET(ps_class, IPersistStream, CLSID, *OBJ(struct dmobj, ps, t)->kind->clsid)
static HRESULT WINAPI ps_dirty(IPersistStream *t) { return S_FALSE; }
static HRESULT WINAPI ps_load(IPersistStream *t, IStream *s)
{
    struct dmobj *o = OBJ(struct dmobj, ps, t);
    u8 *mem;
    u32 size;
    if (!s)
        return E_POINTER;
    if (o->load_stream) {
        HRESULT hr = o->load_stream(o->of, s);
        if (hr != S_FALSE)
            return hr;
    }
    HRESULT hr = stream_read_all(s, &mem, &size);
    if (FAILED(hr))
        return hr;
    hr = o->kind->load(o->of, &mem, size, s);
    mem_free(mem);
    return hr;
}
static HRESULT WINAPI ps_save(IPersistStream *t, IStream *s, BOOL clear) { return E_NOTIMPL; }
static HRESULT WINAPI ps_size(IPersistStream *t, ULARGE_INTEGER *n) { return E_NOTIMPL; }
static const IPersistStreamVtbl ps_vt = { ps_qi, ps_addref, ps_release, ps_class, ps_dirty, ps_load, ps_save, ps_size };

void dmobj_init(struct dmobj *o, void *of, const struct dmobj_kind *kind)
{
    o->obj.lpVtbl = (IDirectMusicObjectVtbl *)&obj_vt;
    o->ps.lpVtbl = (IPersistStreamVtbl *)&ps_vt;
    o->of = of;
    o->kind = kind;
    desc_init(&o->desc, kind->clsid);
}

