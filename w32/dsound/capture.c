/* DirectSound capture on WINMM's waveIn, as Windows 98 does it for a card
 * without a DirectSound capture driver (DSCCAPS_EMULDRIVER):
 * IDirectSoundCapture(8), IDirectSoundCaptureBuffer(8) with
 * IDirectSoundNotify, and IDirectSoundFullDuplex.
 *
 * The capture buffer's memory is cut into slices of about 10 ms, each a
 * wave header pointing into the buffer itself: WINMM records straight
 * into it, and each header that comes back full is queued again while
 * the buffer loops. The read cursor is the end of the data in the
 * memory (the header being filled counts up to its dwBytesRecorded), the
 * capture cursor WINMM's position. Notifications are checked whenever a
 * header comes back. Semantics follow the DirectX SDK documentation and
 * Wine's dsound capture tests.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"

/* the capture device: W98RW_DSDEV with the last byte 2 */
static const GUID W98RW_DSCDEV = { 0x77393872, 0x7773, 0x4453, { 0x8B, 0x31, 0x36, 0x00, 0x00, 0x00, 0x00, 0x02 } };
static const GUID IID_IUnknown__ = { 0x00000000, 0x0000, 0x0000, { 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46 } };

static int same(REFGUID a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }
static void *zalloc(u32 n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void zfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

#define MAX_SLICES 64

struct capbuf;
struct capdev {
    const void *const *vt;              /* IDirectSoundCapture */
    const void *const *vtunk;           /* IUnknown: a count of its own */
    LONG ref, unkref;
    LONG all;                           /* every reference, the buffer's too */
    u8 is8, inited;
    struct capbuf *buf;                 /* the one buffer (one waveIn stream) */
};

struct capbuf {
    const void *const *vt;              /* IDirectSoundCaptureBuffer8 */
    const void *const *vtnot;           /* IDirectSoundNotify */
    LONG ref, notref;                   /* each interface counts on its own */
    LONG all;                           /* the object goes when both are 0 */
    struct capdev *dev;
    WAVEFORMATEX fmt;
    u8 *mem;
    u32 size, slice, nslices;
    HWAVEIN wi;
    WAVEHDR hdr[MAX_SLICES];
    u8 capturing, looping;
    u8 stopping;                        /* Stop: headers still count, none goes back */
    u32 done;                           /* bytes of the buffer filled since Start (counts on) */
    u32 next;                           /* header to come back next */
    u32 last_read;                      /* read cursor at the last notification check */
    DSBPOSITIONNOTIFY notify[MAX_NOTIFY];
    u32 nnotify;
};

static CRITICAL_SECTION cap_cs;
static int cap_cs_ready;
static void lock(void)
{
    if (!cap_cs_ready) {
        InitializeCriticalSection(&cap_cs);
        cap_cs_ready = 1;
    }
    EnterCriticalSection(&cap_cs);
}
static void unlock(void) { LeaveCriticalSection(&cap_cs); }

static BOOL set_event(HANDLE h)
{
    static BOOL (WINAPI *set)(HANDLE);
    if (!set)
        set = (void *)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "SetEvent");
    return set && h ? set(h) : FALSE;
}

/* ------------------------------------------------------ the buffer */

#define CB(p) ((struct capbuf *)(p))
#define CBNOT(p) ((struct capbuf *)((char *)(p) - __builtin_offsetof(struct capbuf, vtnot)))

/* read cursor: the end of the data in the memory */
static u32 read_pos(struct capbuf *b)
{
    u32 r = b->done;
    if (b->capturing && b->next < b->nslices)
        r += b->hdr[b->next].dwBytesRecorded;
    return r;
}

static void check_notify(struct capbuf *b)
{
    u32 to = read_pos(b), from = b->last_read;
    b->last_read = to;
    if (to == from)
        return;
    u32 span = to - from, start = from % b->size;
    for (u32 i = 0; i < b->nnotify; i++) {
        u32 o = b->notify[i].dwOffset;
        if (o == (DWORD)DSBPN_OFFSETSTOP)
            continue;
        u32 d = (o + b->size - start) % b->size;   /* bytes from start to the offset */
        if (d < span || span >= b->size)
            set_event(b->notify[i].hEventNotify);
    }
}

static void signal_stop(struct capbuf *b)
{
    for (u32 i = 0; i < b->nnotify; i++)
        if (b->notify[i].dwOffset == (DWORD)DSBPN_OFFSETSTOP)
            set_event(b->notify[i].hEventNotify);
}

/* WINMM's WIM_DATA: a slice is full; while looping it goes back in the queue */
static void CALLBACK on_data(HWAVEIN h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    if (msg != WIM_DATA)
        return;
    struct capbuf *b = (struct capbuf *)inst;
    lock();
    WAVEHDR *hd = (WAVEHDR *)p1;
    if ((b->capturing || b->stopping) && b->next < b->nslices && hd == &b->hdr[b->next]) {
        b->done += hd->dwBytesRecorded;
        b->next++;
        if (b->next == b->nslices) {
            b->next = 0;
            if (!b->looping && b->capturing) {  /* full: capturing stops */
                b->capturing = 0;
                b->next = b->nslices;
                check_notify(b);
                signal_stop(b);
                unlock();
                return;
            }
        }
        if (b->looping && b->capturing)
            waveInAddBuffer(b->wi, hd, sizeof *hd);
        check_notify(b);
    }
    unlock();
}

static ULONG dev_drop(struct capdev *d, LONG *count);

static HRESULT WINAPI cb_qi(void *self, REFIID iid, void **out)
{
    struct capbuf *b = CB(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (same(iid, &IID_IUnknown__) || same(iid, &IID_IDirectSoundCaptureBuffer) ||
        (same(iid, &IID_IDirectSoundCaptureBuffer8) && b->dev->is8))
        *out = &b->vt;
    else if (same(iid, &IID_IDirectSoundNotify))
        *out = &b->vtnot;
    if (!*out)
        return E_NOINTERFACE;
    InterlockedIncrement(*out == &b->vtnot ? &b->notref : &b->ref);
    InterlockedIncrement(&b->all);
    return S_OK;
}

static ULONG WINAPI cb_addref(void *self)
{
    InterlockedIncrement(&CB(self)->all);
    return (ULONG)InterlockedIncrement(&CB(self)->ref);
}

/* Stop gives back the full headers and the one being filled through
 * on_data, still counted; Reset then the empty rest */
static void halt(struct capbuf *b)
{
    if (!b->wi)
        return;
    int was = b->capturing;
    b->capturing = 0;
    b->stopping = 1;
    unlock();
    waveInStop(b->wi);
    lock();
    b->stopping = 0;
    if (was)
        check_notify(b);
    unlock();
    waveInReset(b->wi);
    lock();
    if (was)
        signal_stop(b);
}

static ULONG buf_drop(struct capbuf *b, LONG *count)
{
    if (*count <= 0)
        return 0;
    LONG r = InterlockedDecrement(count);
    if (InterlockedDecrement(&b->all))
        return (ULONG)r;
    lock();
    halt(b);
    for (u32 i = 0; i < b->nslices; i++)
        waveInUnprepareHeader(b->wi, &b->hdr[i], sizeof b->hdr[i]);
    waveInClose(b->wi);
    struct capdev *d = b->dev;
    if (d->buf == b)
        d->buf = NULL;
    unlock();
    zfree(b->mem);
    zfree(b);
    dev_drop(d, NULL);                  /* the buffer held its device */
    return 0;
}

static ULONG WINAPI cb_release(void *self) { return buf_drop(CB(self), &CB(self)->ref); }

static HRESULT WINAPI cb_getcaps(void *self, LPDSCBCAPS c)
{
    struct capbuf *b = CB(self);
    if (!c || c->dwSize < sizeof *c)
        return DSERR_INVALIDPARAM;
    c->dwFlags = 0;
    c->dwBufferBytes = b->size;
    c->dwReserved = 0;
    return DS_OK;
}

static HRESULT WINAPI cb_getpos(void *self, LPDWORD cap, LPDWORD rd)
{
    struct capbuf *b = CB(self);
    if (!cap && !rd)
        return DSERR_INVALIDPARAM;
    lock();
    u32 r = read_pos(b), c = r;
    if (b->capturing) {
        MMTIME t;
        t.wType = TIME_BYTES;
        unlock();
        waveInGetPosition(b->wi, &t, sizeof t); /* also fills the headers */
        lock();
        r = read_pos(b);
        c = t.wType == TIME_BYTES && t.u.cb > r ? t.u.cb : r;
        if (c - r > b->size / 2)
            c = r;
    }
    if (cap)
        *cap = c % b->size;
    if (rd)
        *rd = r % b->size;
    unlock();
    return DS_OK;
}

static HRESULT WINAPI cb_getformat(void *self, LPWAVEFORMATEX f, DWORD size, LPDWORD written)
{
    struct capbuf *b = CB(self);
    DWORD n = sizeof(WAVEFORMATEX);
    if (!f && !written)
        return DSERR_INVALIDPARAM;
    if (f) {
        if (size < 16)
            return DSERR_INVALIDPARAM;
        memcpy(f, &b->fmt, size < n ? size : n);
        n = size < n ? size : n;
    }
    if (written)
        *written = n;
    return DS_OK;
}

static HRESULT WINAPI cb_getstatus(void *self, LPDWORD s)
{
    struct capbuf *b = CB(self);
    if (!s)
        return DSERR_INVALIDPARAM;
    lock();
    *s = b->capturing ? DSCBSTATUS_CAPTURING | (b->looping ? DSCBSTATUS_LOOPING : 0) : 0;
    unlock();
    return DS_OK;
}

static HRESULT WINAPI cb_init(void *self, LPDIRECTSOUNDCAPTURE d, LPCDSCBUFFERDESC desc) { return DSERR_ALREADYINITIALIZED; }

static HRESULT WINAPI cb_lock(void *self, DWORD off, DWORD n, LPVOID *p1, LPDWORD n1, LPVOID *p2, LPDWORD n2, DWORD flags)
{
    struct capbuf *b = CB(self);
    if (!p1 || !n1)
        return DSERR_INVALIDPARAM;
    if (flags & DSCBLOCK_ENTIREBUFFER) {
        off = 0;
        n = b->size;
    }
    if (off >= b->size || !n || n > b->size)
        return DSERR_INVALIDPARAM;
    u32 a = n < b->size - off ? n : b->size - off;
    *p1 = b->mem + off;
    *n1 = a;
    if (p2)
        *p2 = n > a ? b->mem : NULL;
    if (n2)
        *n2 = n > a ? n - a : 0;
    if (n > a && !p2)
        *n1 = a;
    return DS_OK;
}

static HRESULT WINAPI cb_start(void *self, DWORD flags)
{
    struct capbuf *b = CB(self);
    lock();
    if (b->capturing) {
        b->looping = (flags & DSCBSTART_LOOPING) != 0;
        unlock();
        return DS_OK;
    }
    b->looping = (flags & DSCBSTART_LOOPING) != 0;
    b->done = b->next = b->last_read = 0;
    for (u32 i = 0; i < b->nslices; i++)
        if (waveInAddBuffer(b->wi, &b->hdr[i], sizeof b->hdr[i])) {
            unlock();
            waveInReset(b->wi);
            return DSERR_GENERIC;
        }
    b->capturing = 1;
    MMRESULT r = waveInStart(b->wi);
    if (r) {
        b->capturing = 0;
        unlock();
        waveInReset(b->wi);
        return r == MMSYSERR_ALLOCATED ? DSERR_ALLOCATED : DSERR_GENERIC;
    }
    unlock();
    return DS_OK;
}

static HRESULT WINAPI cb_stop(void *self)
{
    struct capbuf *b = CB(self);
    lock();
    if (b->capturing)
        halt(b);
    unlock();
    return DS_OK;
}

static HRESULT WINAPI cb_unlock(void *self, LPVOID p1, DWORD n1, LPVOID p2, DWORD n2) { return DS_OK; }
static HRESULT WINAPI cb_getobj(void *self, REFGUID g, DWORD i, REFGUID iid, LPVOID *o)
{
    if (o)
        *o = NULL;
    return DSERR_OBJECTNOTFOUND;        /* no capture effects */
}
static HRESULT WINAPI cb_getfx(void *self, DWORD n, LPDWORD s) { return n ? DSERR_INVALIDPARAM : DS_OK; }

static const void *const cbuf_vt[] = {
    cb_qi, cb_addref, cb_release, cb_getcaps, cb_getpos, cb_getformat, cb_getstatus, cb_init,
    cb_lock, cb_start, cb_stop, cb_unlock, cb_getobj, cb_getfx,
};

static HRESULT WINAPI cn_qi(void *self, REFIID iid, void **out) { return cb_qi(CBNOT(self), iid, out); }
static ULONG WINAPI cn_addref(void *self)
{
    InterlockedIncrement(&CBNOT(self)->all);
    return (ULONG)InterlockedIncrement(&CBNOT(self)->notref);
}
static ULONG WINAPI cn_release(void *self) { return buf_drop(CBNOT(self), &CBNOT(self)->notref); }
static HRESULT WINAPI cn_set(void *self, DWORD n, LPCDSBPOSITIONNOTIFY p)
{
    struct capbuf *b = CBNOT(self);
    if (n > MAX_NOTIFY || (n && !p))
        return DSERR_INVALIDPARAM;
    for (u32 i = 0; i < n; i++)
        if (p[i].dwOffset != (DWORD)DSBPN_OFFSETSTOP && p[i].dwOffset >= b->size)
            return DSERR_INVALIDPARAM;
    lock();
    if (b->capturing) {
        unlock();
        return DSERR_INVALIDCALL;
    }
    memcpy(b->notify, p, n * sizeof *p);
    b->nnotify = n;
    unlock();
    return DS_OK;
}
static const void *const cnot_vt[] = { cn_qi, cn_addref, cn_release, cn_set };

/* ------------------------------------------------------ the device */

#define CD(p) ((struct capdev *)(p))
#define CDUNK(p) ((struct capdev *)((char *)(p) - __builtin_offsetof(struct capdev, vtunk)))

static ULONG dev_drop(struct capdev *d, LONG *count)
{
    LONG r = 0;
    if (count) {
        if (*count <= 0)
            return 0;
        r = InterlockedDecrement(count);
    }
    if (!InterlockedDecrement(&d->all))
        zfree(d);
    return (ULONG)r;
}

static HRESULT WINAPI cd_qi(void *self, REFIID iid, void **out)
{
    struct capdev *d = CD(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (same(iid, &IID_IUnknown__)) {
        *out = &d->vtunk;
        InterlockedIncrement(&d->unkref);
    } else if (same(iid, &IID_IDirectSoundCapture)) {
        *out = self;
        InterlockedIncrement(&d->ref);
    } else
        return E_NOINTERFACE;
    InterlockedIncrement(&d->all);
    return S_OK;
}

static ULONG WINAPI cd_addref(void *self)
{
    InterlockedIncrement(&CD(self)->all);
    return (ULONG)InterlockedIncrement(&CD(self)->ref);
}
static ULONG WINAPI cd_release(void *self) { return dev_drop(CD(self), &CD(self)->ref); }

static HRESULT WINAPI cu_qi(void *self, REFIID iid, void **out) { return cd_qi(CDUNK(self), iid, out); }
static ULONG WINAPI cu_addref(void *self)
{
    InterlockedIncrement(&CDUNK(self)->all);
    return (ULONG)InterlockedIncrement(&CDUNK(self)->unkref);
}
static ULONG WINAPI cu_release(void *self) { return dev_drop(CDUNK(self), &CDUNK(self)->unkref); }
static const void *const cunk_vt[] = { cu_qi, cu_addref, cu_release };

static int fmt_ok(const WAVEFORMATEX *f)
{
    return f && (f->wFormatTag == WAVE_FORMAT_PCM || f->wFormatTag == WAVE_FORMAT_EXTENSIBLE) &&
           (f->wBitsPerSample == 8 || f->wBitsPerSample == 16) && (f->nChannels == 1 || f->nChannels == 2) &&
           f->nSamplesPerSec >= 4000 && f->nSamplesPerSec <= 48000 &&
           f->nBlockAlign == f->nChannels * f->wBitsPerSample / 8;
}

static HRESULT WINAPI cd_create(void *self, LPCDSCBUFFERDESC desc, LPDIRECTSOUNDCAPTUREBUFFER *out, LPUNKNOWN outer)
{
    struct capdev *d = CD(self);
    if (!out)
        return DSERR_INVALIDPARAM;
    if (outer)
        return DSERR_NOAGGREGATION;     /* *out stays as it was, as in Win98 */
    *out = NULL;
    if (!d->inited)
        return DSERR_UNINITIALIZED;
    if (!desc || (desc->dwSize != sizeof(DSCBUFFERDESC) && desc->dwSize != sizeof(DSCBUFFERDESC1)) ||
        !desc->dwBufferBytes || !fmt_ok(desc->lpwfxFormat))
        return DSERR_INVALIDPARAM;
    if (desc->dwSize == sizeof(DSCBUFFERDESC) && desc->dwFXCount)
        return DSERR_INVALIDPARAM;      /* no capture effects */
    if (d->buf)
        return DSERR_ALLOCATED;
    const WAVEFORMATEX *f = desc->lpwfxFormat;
    u32 size = desc->dwBufferBytes / f->nBlockAlign * f->nBlockAlign;
    if (!size)
        return DSERR_INVALIDPARAM;
    struct capbuf *b = zalloc(sizeof *b);
    u8 *mem = b ? zalloc(size) : NULL;
    if (!mem) {
        zfree(b);
        return DSERR_OUTOFMEMORY;
    }
    b->vt = cbuf_vt;
    b->vtnot = cnot_vt;
    b->ref = 1;
    b->all = 1;
    b->dev = d;
    memcpy(&b->fmt, f, sizeof(PCMWAVEFORMAT));
    b->fmt.wFormatTag = WAVE_FORMAT_PCM;
    b->fmt.nAvgBytesPerSec = f->nSamplesPerSec * f->nBlockAlign;
    b->fmt.cbSize = 0;
    b->mem = mem;
    b->size = size;
    /* slices of 10 ms, at most MAX_SLICES */
    u32 slice = b->fmt.nAvgBytesPerSec / 100 / f->nBlockAlign * f->nBlockAlign;
    if (slice < f->nBlockAlign)
        slice = f->nBlockAlign;
    if ((size + slice - 1) / slice > MAX_SLICES)
        slice = (size / MAX_SLICES + f->nBlockAlign) / f->nBlockAlign * f->nBlockAlign;
    b->slice = slice;
    b->nslices = (size + slice - 1) / slice;
    MMRESULT r = waveInOpen(&b->wi, WAVE_MAPPER, &b->fmt, (DWORD_PTR)on_data, (DWORD_PTR)b, CALLBACK_FUNCTION);
    if (r) {
        zfree(mem);
        zfree(b);
        return r == MMSYSERR_ALLOCATED ? DSERR_ALLOCATED : r == WAVERR_BADFORMAT ? DSERR_BADFORMAT : DSERR_NODRIVER;
    }
    for (u32 i = 0; i < b->nslices; i++) {
        b->hdr[i].lpData = (LPSTR)(mem + i * slice);
        b->hdr[i].dwBufferLength = i + 1 < b->nslices ? slice : size - i * slice;
        waveInPrepareHeader(b->wi, &b->hdr[i], sizeof b->hdr[i]);
    }
    d->buf = b;
    InterlockedIncrement(&d->all);      /* the buffer keeps its device */
    *out = (LPDIRECTSOUNDCAPTUREBUFFER)b;
    return DS_OK;
}

static HRESULT WINAPI cd_getcaps(void *self, LPDSCCAPS c)
{
    if (!c || c->dwSize < sizeof *c)
        return DSERR_INVALIDPARAM;
    if (!CD(self)->inited)
        return DSERR_UNINITIALIZED;
    WAVEINCAPSA w;
    if (waveInGetDevCapsA(0, &w, sizeof w))
        return DSERR_NODRIVER;
    c->dwFlags = DSCCAPS_EMULDRIVER;
    c->dwFormats = w.dwFormats;
    c->dwChannels = w.wChannels;
    return DS_OK;
}

static int cap_guid(LPCGUID g)
{
    static const GUID null_guid;
    return !g || same(g, &null_guid) || same(g, &DSDEVID_DefaultCapture) || same(g, &DSDEVID_DefaultVoiceCapture) ||
           same(g, &W98RW_DSCDEV);
}

static HRESULT WINAPI cd_init(void *self, LPCGUID g)
{
    struct capdev *d = CD(self);
    if (d->inited)
        return DSERR_ALREADYINITIALIZED;
    if (!cap_guid(g) || !waveInGetNumDevs())
        return DSERR_NODRIVER;
    d->inited = 1;
    return DS_OK;
}

static const void *const cdev_vt[] = { cd_qi, cd_addref, cd_release, cd_create, cd_getcaps, cd_init };

static struct capdev *new_cap(int is8)
{
    struct capdev *d = zalloc(sizeof *d);
    if (d) {
        d->vt = cdev_vt;
        d->vtunk = cunk_vt;
        d->ref = 1;
        d->all = 1;
        d->is8 = (u8)is8;
    }
    return d;
}

static HRESULT cap_create(LPCGUID g, void **out, LPUNKNOWN outer, int is8)
{
    if (!out)
        return DSERR_INVALIDPARAM;
    if (outer)
        return DSERR_NOAGGREGATION;     /* *out stays as it was */
    *out = NULL;
    struct capdev *d = new_cap(is8);
    if (!d)
        return DSERR_OUTOFMEMORY;
    HRESULT r = cd_init(d, g);
    if (r) {
        zfree(d);
        return r;
    }
    *out = d;
    return DS_OK;
}

EXPORT HRESULT WINAPI DirectSoundCaptureCreate(LPCGUID g, LPDIRECTSOUNDCAPTURE *out, LPUNKNOWN outer)
{
    return cap_create(g, (void **)out, outer, 0);
}

EXPORT HRESULT WINAPI DirectSoundCaptureCreate8(LPCGUID g, LPDIRECTSOUNDCAPTURE8 *out, LPUNKNOWN outer)
{
    return cap_create(g, (void **)out, outer, 1);
}

EXPORT HRESULT WINAPI DirectSoundCaptureEnumerateA(LPDSENUMCALLBACKA cb, LPVOID ctx)
{
    if (!cb)
        return DSERR_INVALIDPARAM;
    WAVEINCAPSA w;
    if (!waveInGetNumDevs() || waveInGetDevCapsA(0, &w, sizeof w))
        return DS_OK;
    if (cb(NULL, "Primary Sound Capture Driver", "", ctx))
        cb((LPGUID)&W98RW_DSCDEV, w.szPname, "WINMM.DLL", ctx);
    return DS_OK;
}

EXPORT HRESULT WINAPI DirectSoundCaptureEnumerateW(LPDSENUMCALLBACKW cb, LPVOID ctx)
{
    if (!cb)
        return DSERR_INVALIDPARAM;
    WAVEINCAPSW w;
    if (!waveInGetNumDevs() || waveInGetDevCapsW(0, &w, sizeof w))
        return DS_OK;
    if (cb(NULL, L"Primary Sound Capture Driver", L"", ctx))
        cb((LPGUID)&W98RW_DSCDEV, w.szPname, L"WINMM.DLL", ctx);
    return DS_OK;
}

/* for GetDeviceID and the class factory in ds.c */
int cap_guid_ours(LPCGUID g) { return cap_guid(g) && g; }
const GUID *cap_device_guid(void) { return &W98RW_DSCDEV; }
HRESULT cap_new(REFIID iid, void **out, int is8)
{
    struct capdev *d = new_cap(is8);    /* the program calls Initialize */
    if (!d)
        return E_OUTOFMEMORY;
    HRESULT r = cd_qi(d, iid, out);
    cd_release(d);
    return r;
}

/* ------------------------------------------------------ full duplex */

struct duplex {
    const void *const *vt;
    LONG ref;
    LPDIRECTSOUND8 ds;
    LPDIRECTSOUNDCAPTURE8 dsc;
};

static HRESULT WINAPI fd_qi(void *self, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!same(iid, &IID_IUnknown__) && !same(iid, &IID_IDirectSoundFullDuplex))
        return E_NOINTERFACE;
    *out = self;
    InterlockedIncrement(&((struct duplex *)self)->ref);
    return S_OK;
}
static ULONG WINAPI fd_addref(void *self) { return (ULONG)InterlockedIncrement(&((struct duplex *)self)->ref); }
static ULONG WINAPI fd_release(void *self)
{
    struct duplex *x = self;
    LONG r = InterlockedDecrement(&x->ref);
    if (r)
        return (ULONG)r;
    if (x->dsc)
        IDirectSoundCapture_Release(x->dsc);
    if (x->ds)
        IDirectSound8_Release(x->ds);
    zfree(x);
    return 0;
}

static HRESULT WINAPI fd_init(void *self, LPCGUID cg, LPCGUID rg, LPCDSCBUFFERDESC cdesc, LPCDSBUFFERDESC rdesc,
                              HWND h, DWORD level, LPLPDIRECTSOUNDCAPTUREBUFFER8 cbuf, LPLPDIRECTSOUNDBUFFER8 rbuf)
{
    struct duplex *x = self;
    if (!cbuf || !rbuf)
        return DSERR_INVALIDPARAM;
    *cbuf = NULL;
    *rbuf = NULL;
    if (x->ds)
        return DSERR_ALREADYINITIALIZED;
    LPDIRECTSOUNDBUFFER b = NULL;
    LPDIRECTSOUNDCAPTUREBUFFER c = NULL;
    HRESULT r = DirectSoundCreate8(rg, &x->ds, NULL);
    if (!r)
        r = IDirectSound8_SetCooperativeLevel(x->ds, h, level);
    if (!r)
        r = IDirectSound8_CreateSoundBuffer(x->ds, rdesc, &b, NULL);
    if (!r)
        r = IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSoundBuffer8, (void **)rbuf);
    if (!r)
        r = DirectSoundCaptureCreate8(cg, &x->dsc, NULL);
    if (!r)
        r = IDirectSoundCapture_CreateCaptureBuffer(x->dsc, cdesc, &c, NULL);
    if (!r)
        r = IDirectSoundCaptureBuffer_QueryInterface(c, &IID_IDirectSoundCaptureBuffer8, (void **)cbuf);
    if (b)
        IDirectSoundBuffer_Release(b);
    if (c)
        IDirectSoundCaptureBuffer_Release(c);
    if (r) {
        if (*rbuf)
            IDirectSoundBuffer8_Release(*rbuf);
        if (*cbuf)
            IDirectSoundCaptureBuffer8_Release(*cbuf);
        *cbuf = NULL;
        *rbuf = NULL;
        if (x->dsc)
            IDirectSoundCapture_Release(x->dsc);
        if (x->ds)
            IDirectSound8_Release(x->ds);
        x->dsc = NULL;
        x->ds = NULL;
    }
    return r;
}

static const void *const fd_vt[] = { fd_qi, fd_addref, fd_release, fd_init };

static struct duplex *new_duplex(void)
{
    struct duplex *x = zalloc(sizeof *x);
    if (x) {
        x->vt = fd_vt;
        x->ref = 1;
    }
    return x;
}

HRESULT duplex_new(REFIID iid, void **out)
{
    struct duplex *x = new_duplex();
    if (!x)
        return E_OUTOFMEMORY;
    HRESULT r = fd_qi(x, iid, out);
    fd_release(x);
    return r;
}

EXPORT HRESULT WINAPI DirectSoundFullDuplexCreate(LPCGUID cg, LPCGUID rg, LPCDSCBUFFERDESC cdesc, LPCDSBUFFERDESC rdesc,
                                                  HWND h, DWORD level, LPDIRECTSOUNDFULLDUPLEX *out,
                                                  LPDIRECTSOUNDCAPTUREBUFFER8 *cbuf, LPDIRECTSOUNDBUFFER8 *rbuf,
                                                  LPUNKNOWN outer)
{
    if (!out || !cbuf || !rbuf)
        return DSERR_INVALIDPARAM;
    *out = NULL;
    if (outer)
        return DSERR_NOAGGREGATION;
    struct duplex *x = new_duplex();
    if (!x)
        return DSERR_OUTOFMEMORY;
    HRESULT r = fd_init(x, cg, rg, cdesc, rdesc, h, level, cbuf, rbuf);
    if (r) {
        fd_release(x);
        return r;
    }
    *out = (LPDIRECTSOUNDFULLDUPLEX)x;
    return DS_OK;
}
