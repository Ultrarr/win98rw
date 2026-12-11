/* DMUSIC.DLL: the DirectMusic object (CLSID_DirectMusic, IDirectMusic8),
 * the system master clock, music buffers (IDirectMusicBuffer) and the
 * classes of the DLL (DirectMusic, DLS collections). Ports are in
 * port.c, collections in dls.c. Semantics from the DirectX SDK
 * documentation; see docs/directx/dmusic.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "dmusic.h"

/* the GUID of the system clock (made up for win98rw) */
DEFINE_GUID(GUID_W98RW_SysClock, 0x77393872, 0x6d64, 0x4c6b, 0x8b, 0x31, 0x36, 0x00, 0x00, 0x00, 0x00, 0x01);

static struct dmusic *dm_of(IDirectMusic8 *t) { return (struct dmusic *)t; }

static HRESULT WINAPI d_qi(IDirectMusic8 *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusic) || same_guid(r, &IID_IDirectMusic2) ||
        same_guid(r, &IID_IDirectMusic8)) {
        InterlockedIncrement(&dm_of(t)->ref);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI d_addref(IDirectMusic8 *t) { return (ULONG)InterlockedIncrement(&dm_of(t)->ref); }
static ULONG WINAPI d_release(IDirectMusic8 *t)
{
    struct dmusic *d = dm_of(t);
    LONG r = InterlockedDecrement(&d->ref);
    if (!r) {
        if (d->ds)
            IDirectSound_Release(d->ds);
        if (d->master)
            IReferenceClock_Release(d->master);
        DeleteCriticalSection(&d->cs);
        dm_free(d);
        dm_obj_del();
    }
    return (ULONG)r;
}

static HRESULT WINAPI d_enumport(IDirectMusic8 *t, DWORD i, LPDMUS_PORTCAPS c)
{
    if (!c)
        return E_POINTER;
    if (c->dwSize != sizeof *c)
        return E_INVALIDARG;
    if (i == 0) {
        synth_port_caps(c);
        return S_OK;
    }
    if (i - 1 < midi_port_count()) {
        midi_port_caps(i - 1, c);
        return S_OK;
    }
    return S_FALSE;
}

static HRESULT WINAPI d_buffer(IDirectMusic8 *t, LPDMUS_BUFFERDESC bd, LPDIRECTMUSICBUFFER *b, LPUNKNOWN outer)
{
    if (!bd || !b)
        return E_POINTER;
    *b = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (bd->dwSize < sizeof *bd)
        return E_INVALIDARG;
    if (!null_guid(&bd->guidBufferFormat) &&
        !same_guid(&bd->guidBufferFormat, &KSDATAFORMAT_SUBTYPE_DIRECTMUSIC))
        return E_INVALIDARG;
    return mbuf_create(bd->cbBuffer, b);
}

static HRESULT WINAPI d_getdefault(IDirectMusic8 *t, LPGUID g);

static HRESULT WINAPI d_port(IDirectMusic8 *t, REFCLSID c, LPDMUS_PORTPARAMS pp, LPDIRECTMUSICPORT *p, LPUNKNOWN outer)
{
    struct dmusic *d = dm_of(t);
    if (!c || !pp || !p)
        return E_POINTER;
    *p = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    if (pp->dwSize != sizeof(DMUS_PORTPARAMS7) && pp->dwSize != sizeof(DMUS_PORTPARAMS8))
        return E_INVALIDARG;
    if (!d->master)
        return DMUS_E_NOT_INIT;
    GUID g = *c;
    if (null_guid(&g) || same_guid(&g, &GUID_Synth_Default))
        d_getdefault(t, &g);
    return port_create(d, &g, (DMUS_PORTPARAMS8 *)pp, p);
}

static HRESULT WINAPI d_enumclock(IDirectMusic8 *t, DWORD i, LPDMUS_CLOCKINFO ci)
{
    if (!ci)
        return E_POINTER;
    if (ci->dwSize != sizeof(DMUS_CLOCKINFO7) && ci->dwSize != sizeof(DMUS_CLOCKINFO8))
        return E_INVALIDARG;
    if (i)
        return S_FALSE;
    ci->ctType = DMUS_CLOCK_SYSTEM;
    ci->guidClock = GUID_W98RW_SysClock;
    wcopy(ci->wszDescription, L"System Clock", DMUS_MAX_DESCRIPTION);
    if (ci->dwSize == sizeof(DMUS_CLOCKINFO8))
        ci->dwFlags = 0;
    return S_OK;
}

static HRESULT WINAPI d_getclock(IDirectMusic8 *t, LPGUID g, IReferenceClock **c)
{
    struct dmusic *d = dm_of(t);
    if (g)
        *g = GUID_W98RW_SysClock;
    if (c) {
        *c = d->master;
        if (d->master)
            IReferenceClock_AddRef(d->master);
    }
    return S_OK;
}

static HRESULT WINAPI d_setclock(IDirectMusic8 *t, REFGUID g)
{
    struct dmusic *d = dm_of(t);
    if (d->ports)
        return DMUS_E_PORTS_OPEN;
    return same_guid(g, &GUID_W98RW_SysClock) ? S_OK : E_INVALIDARG;
}

static HRESULT WINAPI d_activate(IDirectMusic8 *t, BOOL on)
{
    struct dmusic *d = dm_of(t);
    if (!on == !d->active)
        return S_FALSE;
    d->active = (u8)!!on;
    EnterCriticalSection(&d->cs);
    for (struct port *p = d->ports; p; p = port_next(p))
        port_activate(p, on);
    LeaveCriticalSection(&d->cs);
    return S_OK;
}

static int cpu_has_mmx(void)
{
    u32 a, b;
    __asm__ volatile("pushfl\n\tpopl %0\n\tmovl %0, %1\n\txorl $0x200000, %0\n\tpushl %0\n\tpopfl\n\t"
                     "pushfl\n\tpopl %0\n\tpushl %1\n\tpopfl" : "=&r"(a), "=&r"(b));
    if (!((a ^ b) & 0x200000))
        return 0;
    u32 eax = 1, ebx, ecx = 0, edx;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(edx));
    return (edx >> 23) & 1;
}

/* The default port: the registry's DefaultOutputPort as on Windows, else
 * W98RW_DMPORT=auto|synth|fm|mpu, else our choice: the software synthesizer
 * where the CPU has MMX, and on a 486 or a Pentium without it the first
 * MIDI output (the FM synthesizer) when there is one. */
static HRESULT WINAPI d_getdefault(IDirectMusic8 *t, LPGUID g)
{
    if (!g)
        return E_POINTER;
    *g = CLSID_DirectMusicSynth;
    HKEY k;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\DirectMusic\\Defaults", 0, KEY_READ, &k) == 0) {
        char s[64];
        DWORD n = sizeof s, type;
        if (RegQueryValueExA(k, "DefaultOutputPort", NULL, &type, (BYTE *)s, &n) == 0 && type == REG_SZ) {
            WCHAR w[64];
            GUID x;
            atow(w, s, 64);
            if (CLSIDFromString(w, &x) == S_OK && (same_guid(&x, &CLSID_DirectMusicSynth) || midi_port_index(&x) >= 0)) {
                *g = x;
                RegCloseKey(k);
                return S_OK;
            }
        }
        RegCloseKey(k);
    }
    char e[8];
    DWORD n = GetEnvironmentVariableA("W98RW_DMPORT", e, sizeof e);
    int want = 0;                       /* 0 our choice, 1 synth, 2 a MIDI port */
    int mpu = n && n < sizeof e && !stricmp_(e, "mpu");
    if (n && n < sizeof e) {
        if (!stricmp_(e, "synth"))
            want = 1;
        else if (mpu || !stricmp_(e, "fm"))
            want = 2;
    }
    if (!want)
        want = cpu_has_mmx() ? 1 : 2;
    if (want == 2 && midi_port_count()) {
        int i = midi_port_find(!mpu);  /* mpu: the port that is not FM */
        *g = GUID_W98RW_MidiPortBase;
        g->Data4[7] = (BYTE)((i < 0 ? 0 : i) + 1);
    }
    return S_OK;
}

static HRESULT WINAPI d_setds(IDirectMusic8 *t, LPDIRECTSOUND ds, HWND h)
{
    struct dmusic *d = dm_of(t);
    EnterCriticalSection(&d->cs);
    if (d->ds && d->ports && ds != d->ds) {
        LeaveCriticalSection(&d->cs);
        return DMUS_E_DSOUND_ALREADY_SET;
    }
    if (ds)
        IDirectSound_AddRef(ds);
    if (d->ds)
        IDirectSound_Release(d->ds);
    d->ds = ds;
    d->own_ds = 0;
    d->hwnd = h;
    LeaveCriticalSection(&d->cs);
    return S_OK;
}

static HRESULT WINAPI d_extclock(IDirectMusic8 *t, IReferenceClock *c)
{
    struct dmusic *d = dm_of(t);
    if (!c)
        return E_POINTER;
    if (d->ports)
        return DMUS_E_PORTS_OPEN;
    IReferenceClock_AddRef(c);
    if (d->master)
        IReferenceClock_Release(d->master);
    d->master = c;
    return S_OK;
}

static const IDirectMusic8Vtbl dm_vt = {
    d_qi, d_addref, d_release, d_enumport, d_buffer, d_port, d_enumclock, d_getclock, d_setclock,
    d_activate, d_getdefault, d_setds, d_extclock,
};

/* The DirectSound the synthesizer plays into: the one the program gave,
 * else our own, made on first use with the priority level (as DirectMusic
 * does when SetDirectSound was not called or was given NULL). */
IDirectSound *dmusic_dsound(struct dmusic *d)
{
    EnterCriticalSection(&d->cs);
    if (!d->ds) {
        HMODULE m = LoadLibraryA("DSOUND.DLL");
        HRESULT (WINAPI *create)(LPCGUID, LPDIRECTSOUND *, LPUNKNOWN) =
            m ? (void *)GetProcAddress(m, "DirectSoundCreate") : NULL;
        IDirectSound *ds = NULL;
        if (create && create(NULL, &ds, NULL) == DS_OK) {
            HWND w = d->hwnd;
            if (!w) {
                HMODULE u = GetModuleHandleA("USER32.DLL");
                HWND (WINAPI *desk)(void) = u ? (void *)GetProcAddress(u, "GetDesktopWindow") : NULL;
                w = desk ? desk() : NULL;
            }
            IDirectSound_SetCooperativeLevel(ds, w, DSSCL_PRIORITY);
            d->ds = ds;
            d->own_ds = 1;
        }
    }
    IDirectSound *r = d->ds;
    if (r)
        IDirectSound_AddRef(r);
    LeaveCriticalSection(&d->cs);
    return r;
}

void dmusic_port_gone(struct dmusic *d, struct port *p)
{
    EnterCriticalSection(&d->cs);
    for (struct port **q = &d->ports; *q; q = port_link(*q))
        if (*q == p) {
            *q = port_next(p);
            break;
        }
    LeaveCriticalSection(&d->cs);
}

static HRESULT dmusic_create(REFIID r, void **o)
{
    struct dmusic *d = dm_alloc(sizeof *d);
    if (!d)
        return E_OUTOFMEMORY;
    d->iface.lpVtbl = (IDirectMusic8Vtbl *)&dm_vt;
    d->ref = 1;
    InitializeCriticalSection(&d->cs);
    d->master = dm_new_sysclock();
    dm_obj_add();
    HRESULT hr = d_qi(&d->iface, r, o);
    d_release(&d->iface);
    return hr;
}

/* ============================================================ buffers */

struct mbuf {
    IDirectMusicBuffer iface;
    LONG ref;
    u8 *data;
    u32 max, used, read;
    REFERENCE_TIME start;
};

static struct mbuf *mb_of(IDirectMusicBuffer *t) { return (struct mbuf *)t; }

static HRESULT WINAPI b_qi(IDirectMusicBuffer *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicBuffer)) {
        InterlockedIncrement(&mb_of(t)->ref);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI b_addref(IDirectMusicBuffer *t) { return (ULONG)InterlockedIncrement(&mb_of(t)->ref); }
static ULONG WINAPI b_release(IDirectMusicBuffer *t)
{
    struct mbuf *b = mb_of(t);
    LONG r = InterlockedDecrement(&b->ref);
    if (!r) {
        dm_free(b->data);
        dm_free(b);
        dm_obj_del();
    }
    return (ULONG)r;
}
static HRESULT WINAPI b_flush(IDirectMusicBuffer *t)
{
    struct mbuf *b = mb_of(t);
    b->used = b->read = 0;
    b->start = 0;
    return S_OK;
}
static HRESULT WINAPI b_total(IDirectMusicBuffer *t, LPREFERENCE_TIME p)
{
    struct mbuf *b = mb_of(t);
    if (!p)
        return E_POINTER;
    REFERENCE_TIME m = 0;
    for (u32 pos = 0; pos + sizeof(DMUS_EVENTHEADER) <= b->used;) {
        DMUS_EVENTHEADER *h = (DMUS_EVENTHEADER *)(b->data + pos);
        if (h->rtDelta > m)
            m = h->rtDelta;
        pos += DMUS_EVENT_SIZE(h->cbEvent);
    }
    *p = m;
    return S_OK;
}

static HRESULT pack(struct mbuf *b, REFERENCE_TIME rt, DWORD group, DWORD cb, const void *d, DWORD flags)
{
    u32 need = DMUS_EVENT_SIZE(cb);
    if (b->used + need > b->max)
        return DMUS_E_BUFFER_FULL;
    if (!b->used)
        b->start = rt;
    DMUS_EVENTHEADER *h = (DMUS_EVENTHEADER *)(b->data + b->used);
    memset(h, 0, need);
    h->cbEvent = cb;
    h->dwChannelGroup = group;
    h->rtDelta = rt - b->start;
    h->dwFlags = flags;
    memcpy(h + 1, d, cb);
    b->used += need;
    return S_OK;
}

static u32 msg_len(u8 status)
{
    if (status < 0x80)
        return 0;
    switch (status & 0xF0) {
    case 0xC0: case 0xD0: return 2;
    case 0xF0:
        return status == 0xF1 || status == 0xF3 ? 2 : status == 0xF2 ? 3 : 1;
    }
    return 3;
}

static HRESULT WINAPI b_packs(IDirectMusicBuffer *t, REFERENCE_TIME rt, DWORD group, DWORD msg)
{
    u32 n = msg_len((u8)msg);
    if (!n)
        return DMUS_E_INVALID_EVENT;
    return pack(mb_of(t), rt, group, n, &msg, DMUS_EVENT_STRUCTURED);
}
static HRESULT WINAPI b_packu(IDirectMusicBuffer *t, REFERENCE_TIME rt, DWORD group, DWORD cb, LPBYTE d)
{
    if (!d && cb)
        return E_POINTER;
    return pack(mb_of(t), rt, group, cb, d, 0);
}
static HRESULT WINAPI b_resetread(IDirectMusicBuffer *t) { mb_of(t)->read = 0; return S_OK; }
static HRESULT WINAPI b_next(IDirectMusicBuffer *t, LPREFERENCE_TIME rt, LPDWORD g, LPDWORD n, LPBYTE *d)
{
    struct mbuf *b = mb_of(t);
    if (b->read + sizeof(DMUS_EVENTHEADER) > b->used)
        return S_FALSE;
    DMUS_EVENTHEADER *h = (DMUS_EVENTHEADER *)(b->data + b->read);
    if (rt) *rt = b->start + h->rtDelta;
    if (g) *g = h->dwChannelGroup;
    if (n) *n = h->cbEvent;
    if (d) *d = (LPBYTE)(h + 1);
    b->read += DMUS_EVENT_SIZE(h->cbEvent);
    return S_OK;
}
static HRESULT WINAPI b_raw(IDirectMusicBuffer *t, LPBYTE *d) { if (!d) return E_POINTER; *d = mb_of(t)->data; return S_OK; }
static HRESULT WINAPI b_start(IDirectMusicBuffer *t, LPREFERENCE_TIME rt)
{
    if (!rt)
        return E_POINTER;
    if (!mb_of(t)->used)
        return DMUS_E_BUFFER_EMPTY;
    *rt = mb_of(t)->start;
    return S_OK;
}
static HRESULT WINAPI b_used(IDirectMusicBuffer *t, LPDWORD n) { if (!n) return E_POINTER; *n = mb_of(t)->used; return S_OK; }
static HRESULT WINAPI b_max(IDirectMusicBuffer *t, LPDWORD n) { if (!n) return E_POINTER; *n = mb_of(t)->max; return S_OK; }
static HRESULT WINAPI b_format(IDirectMusicBuffer *t, LPGUID g)
{
    if (!g)
        return E_POINTER;
    *g = KSDATAFORMAT_SUBTYPE_DIRECTMUSIC;
    return S_OK;
}
static HRESULT WINAPI b_setstart(IDirectMusicBuffer *t, REFERENCE_TIME rt) { mb_of(t)->start = rt; return S_OK; }
static HRESULT WINAPI b_setused(IDirectMusicBuffer *t, DWORD n)
{
    struct mbuf *b = mb_of(t);
    if (n > b->max)
        return DMUS_E_BUFFER_FULL;
    b->used = n;
    return S_OK;
}

static const IDirectMusicBufferVtbl buf_vt = {
    b_qi, b_addref, b_release, b_flush, b_total, b_packs, b_packu, b_resetread, b_next, b_raw, b_start,
    b_used, b_max, b_format, b_setstart, b_setused,
};

HRESULT mbuf_create(DWORD size, IDirectMusicBuffer **out)
{
    *out = NULL;
    if (size < 32)
        size = 32;
    struct mbuf *b = dm_alloc(sizeof *b);
    if (!b)
        return E_OUTOFMEMORY;
    b->data = dm_alloc(size);
    if (!b->data) {
        dm_free(b);
        return E_OUTOFMEMORY;
    }
    b->iface.lpVtbl = (IDirectMusicBufferVtbl *)&buf_vt;
    b->ref = 1;
    b->max = size;
    dm_obj_add();
    *out = &b->iface;
    return S_OK;
}

/* ========================================================= the DLL */

const struct dm_class dm_classes[] = {
    { &CLSID_DirectMusic, dmusic_create },
    { &CLSID_DirectMusicCollection, collection_create },
};
const unsigned dm_nclasses = 2;

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
