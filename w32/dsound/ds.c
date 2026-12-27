/* DirectSound objects, IDirectSound(8), and the card they share;
 * DirectSoundCreate(8), enumeration and the COM classes.
 * Semantics follow the DirectX SDK documentation and Wine's dsound tests.
 * Our choices: the primary format starts at 22.05 kHz 16-bit stereo (the
 * documented default is 8-bit) where the card has it. Deferred 3D
 * settings and window focus are Windows 98 SE's (docs/directx/dsound.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "ds.h"
#include "../lib/ahead.h"

struct dscard card;
struct sndapi snd;

int snd_load(void)
{
    if (snd.open)
        return 1;
    HMODULE m = LoadLibraryA("WINMM.DLL");
    if (!m)
        return 0;
    struct sndshare *(WINAPI *share)(void) = (void *)GetProcAddress(m, "W98RW_SndShare");
    if (!share)
        return 0;
    snd.share = share();
    card.pid = GetCurrentProcessId();
    snd.reopen = (void *)GetProcAddress(m, "W98RW_SndReopen");
    snd.give = (void *)GetProcAddress(m, "W98RW_SndGive");
    snd.add = (void *)GetProcAddress(m, "W98RW_SndAdd");
    snd.silence = (void *)GetProcAddress(m, "W98RW_SndSilence");
    snd.take = (void *)GetProcAddress(m, "W98RW_SndTake");
    snd.level = (void *)GetProcAddress(m, "W98RW_SndLevel");
    snd.supports = (void *)GetProcAddress(m, "W98RW_SndSupports");
    snd.name = (void *)GetProcAddress(m, "W98RW_SndName");
    snd.close = (void *)GetProcAddress(m, "W98RW_SndClose");
    snd.played = (void *)GetProcAddress(m, "W98RW_SndPlayed");
    snd.heard = (void *)GetProcAddress(m, "W98RW_SndHeard");
    if (!snd.heard)
        snd.heard = snd.played;
    snd.ring = (void *)GetProcAddress(m, "W98RW_SndRing");
    snd.pause = (void *)GetProcAddress(m, "W98RW_SndPause");
    snd.open = (void *)GetProcAddress(m, "W98RW_SndOpen");
    snd.driver = (void *)GetProcAddress(m, "W98RW_SndDriver");
    snd.format = (void *)GetProcAddress(m, "W98RW_SndFormat");
    snd.unlock = (void *)GetProcAddress(m, "W98RW_SndUnlock");
    snd.lock = snd.unlock ? (void *)GetProcAddress(m, "W98RW_SndLock") : NULL;
    snd.buf = (void *)GetProcAddress(m, "W98RW_SndBuf");
    snd.ahead = (void *)GetProcAddress(m, "W98RW_SndAhead");
    if (!snd.supports || !snd.name || !snd.close || !snd.played || !snd.ring || !snd.pause)
        snd.open = NULL;
    return snd.open != NULL;
}

/* First in a call that will look for the card, wait: made by the program's
 * own code (DLL_WAITS), and nothing is held or changed yet */
static void snd_ahead(int wait)
{
    if (!wait || card.devs)
        return;
    load_ahead(wait, "WINMM.DLL");
    if (snd_load() && snd.ahead)
        snd.ahead();
}

/* The card is opened by the first DirectSound object of the process and
 * closed by the last; the others share it (and its format). Another
 * process may have opened it before: this one's sound is added then. */
static HRESULT open_card(struct dsdev *d, const WAVEFORMATEX *want)
{
    if (d->open)
        return DS_OK;
    if (!card.users) {
        nearest_hw(want, &card.want);
        card.wants = 0;
        MMRESULT r = mix_open(&card.want, 0);
        if (r)
            return r == MMSYSERR_ALLOCATED ? DSERR_ALLOCATED : DSERR_NODRIVER;
        if (snd.share->users == 1)
            card.want = card.pfmt;      /* the driver's primary may have only some formats */
        mix_run(1);
    }
    card.users++;
    d->open = 1;
    return DS_OK;
}

static void close_card(struct dsdev *d)
{
    if (snd.level)
        snd.level(d, 0, 0);
    d->slot = NULL;
    if (!d->open)
        return;
    d->open = 0;
    if (--card.users)
        return;
    mix_run(0);
    snd.close();
    hw_forget();
    card.ring = NULL;
}

/* ======================================================== IDirectSound */

#define DEV(p) ((struct dsdev *)(p))

static HRESULT WINAPI d_qi(void *self, REFIID iid, void **out)
{
    struct dsdev *d = DEV(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (is_unknown(iid)) {     /* a count of its own, as on Windows */
        InterlockedIncrement(&d->unkref);
        *out = &d->vtunk;
    } else if (same_guid(iid, &IID_IDirectSound) || (same_guid(iid, &IID_IDirectSound8) && d->is8)) {
        InterlockedIncrement(&d->ref);
        *out = d;
    } else
        return E_NOINTERFACE;
    InterlockedIncrement(&d->all);
    return S_OK;
}

static ULONG WINAPI d_addref(void *self)
{
    InterlockedIncrement(&DEV(self)->all);
    return (ULONG)InterlockedIncrement(&DEV(self)->ref);
}

void dev_release_check(struct dsdev *d)
{
    if (d->all > 0 || d->bufs)
        return;
    for (struct dsdev **p = &card.devs; *p; p = &(*p)->next)
        if (*p == d) {
            *p = d->next;
            break;
        }
    mem_free(d);
    com_del();
}

/* one of the counts goes down; the last reference closes the card */
static ULONG dev_drop(struct dsdev *d, LONG *count)
{
    if (*count <= 0)
        return 0;
    LONG r = InterlockedDecrement(count);
    if (InterlockedDecrement(&d->all) > 0)
        return (ULONG)r;
    /* the buffers the program still holds stop working (DSERR_BUFFERLOST) */
    for (struct dsbuf *b = d->bufs; b; b = b->next) {
        if (b->hw)
            hw_stop(b);
        b->playing = 0;
    }
    close_card(d);
    if (d->primary && d->primary->ref <= 0)
        free_buf(d->primary);           /* which frees d when no buffer is left */
    else
        dev_release_check(d);
    return (ULONG)r;
}
static ULONG WINAPI d_release(void *self)
{
    LOCKED;
    return dev_drop(DEV(self), &DEV(self)->ref);
}

#define DEVUNK(p) OBJ(struct dsdev, vtunk, p)
static HRESULT WINAPI du_qi(void *self, REFIID iid, void **out) { return d_qi(DEVUNK(self), iid, out); }
static ULONG WINAPI du_addref(void *self)
{
    InterlockedIncrement(&DEVUNK(self)->all);
    return (ULONG)InterlockedIncrement(&DEVUNK(self)->unkref);
}
static ULONG WINAPI du_release(void *self)
{
    LOCKED;
    return dev_drop(DEVUNK(self), &DEVUNK(self)->unkref);
}
static const void *const devunk_vt[] = { du_qi, du_addref, du_release };

/* A new object has these too, before it has a primary buffer: its 3D buffers
 * are placed without one. */
static void listener_defaults(struct dsdev *d)
{
    memset(&d->lis, 0, sizeof d->lis);
    d->lis.dwSize = sizeof d->lis;
    d->lis.flDistanceFactor = DS3D_DEFAULTDISTANCEFACTOR;
    d->lis.flRolloffFactor = DS3D_DEFAULTROLLOFFFACTOR;
    d->lis.flDopplerFactor = DS3D_DEFAULTDOPPLERFACTOR;
    d->lis.vOrientFront.z = 1;
    d->lis.vOrientTop.y = 1;
}

static HRESULT WINAPI d_create(void *self, LPCDSBUFFERDESC desc, LPLPDIRECTSOUNDBUFFER out, IUnknown *outer)
{
    LOCKED;
    struct dsdev *d = DEV(self);
    if (!out || !desc || (desc->dwSize != sizeof(DSBUFFERDESC) && desc->dwSize != sizeof(DSBUFFERDESC1)) || outer)
        return DSERR_INVALIDPARAM;
    *out = NULL;
    if (!d->inited)
        return DSERR_UNINITIALIZED;
    DWORD fl = desc->dwFlags;
    if (fl & DSBCAPS_PRIMARYBUFFER) {
        if (desc->dwBufferBytes || desc->lpwfxFormat ||
            (fl & (DSBCAPS_CTRLFREQUENCY | DSBCAPS_CTRLPOSITIONNOTIFY | DSBCAPS_CTRLFX)))
            return DSERR_INVALIDPARAM;
        if (!d->primary) {
            d->primary = new_buf(d, fl & (DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN | DSBCAPS_CTRL3D));
            if (!d->primary)
                return DSERR_OUTOFMEMORY;
            d->primary->primary = 1;
            d->primary->frame = card.pfmt.nBlockAlign;
            listener_defaults(d);
        } else {
            InterlockedIncrement(&d->primary->ref);
            d->primary->flags |= fl & (DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN | DSBCAPS_CTRL3D);
        }
        *out = (LPDIRECTSOUNDBUFFER)d->primary;
        return DS_OK;
    }
    const WAVEFORMATEX *f = desc->lpwfxFormat;
    HRESULT e = fmt_check(f, 0);
    if (e != DS_OK)
        return e;
    if (desc->dwBufferBytes < DSBSIZE_MIN || desc->dwBufferBytes > DSBSIZE_MAX)
        return DSERR_INVALIDPARAM;
    /* DirectSound 8 wants 3D buffers mono and without pan; the older
     * interfaces take both (the pan then adds to the 3D position) */
    if ((fl & DSBCAPS_CTRL3D) && d->is8 && ((fl & DSBCAPS_CTRLPAN) || f->nChannels != 1))
        return DSERR_INVALIDPARAM;
    if ((fl & DSBCAPS_LOCHARDWARE) && (fl & DSBCAPS_LOCSOFTWARE))
        return DSERR_INVALIDPARAM;
    if (desc->dwSize == sizeof(DSBUFFERDESC1) && d->is8)
        return DSERR_INVALIDPARAM;
    /* effects: a format they take (our choice: PCM of 8 or 16 bits or
     * float, one or two channels), and at least DSBSIZE_FX_MIN ms */
    if (fl & DSBCAPS_CTRLFX) {
        if (!fx_format_ok(f, fmt_float(f)))
            return DSERR_INVALIDPARAM;
        if ((u64)desc->dwBufferBytes * 1000 < (u64)f->nAvgBytesPerSec * DSBSIZE_FX_MIN)
            return DSERR_BUFFERTOOSMALL;
    }
    struct dsbuf *b = new_buf(d, fl & ~(DWORD)DSBCAPS_LOCHARDWARE);
    if (!b)
        return DSERR_OUTOFMEMORY;
    b->data = mem_alloc(sizeof *b->data);
    u32 frame = f->nBlockAlign, size = (desc->dwBufferBytes + frame - 1) / frame * frame;    /* rounded up, as DirectSound does */
    if (!size)
        size = frame;
    if (!b->data) {
        count_drop(b, &b->ref);
        return DSERR_OUTOFMEMORY;
    }
    b->data->ref = 1;
    b->data->size = size;
    memcpy(&b->fmt, f, 16);
    b->fmt.wFormatTag = WAVE_FORMAT_PCM;
    b->fmt.cbSize = 0;
    if (f->wFormatTag != WAVE_FORMAT_PCM)
        b->xf_n = fmt_keep(&b->xf, f);
    b->isfloat = (u8)fmt_float(f);
    b->frame = frame;
    b->frames = size / frame;
    b->freq = f->nSamplesPerSec;
    /* guid3DAlgorithm: any algorithm is ours */
    if ((fl & DSBCAPS_LOCDEFER) || !hw_new(b, size)) {
        if (fl & DSBCAPS_LOCHARDWARE)
            e = (fl & DSBCAPS_CTRLPOSITIONNOTIFY) && hw_card() ? DSERR_CONTROLUNAVAIL : DSERR_INVALIDCALL;
        else if (!(b->data->mem = mem_alloc(size)))
            e = DSERR_OUTOFMEMORY;
        if (e != DS_OK) {
            count_drop(b, &b->ref);
            return e;
        }
        if (f->wBitsPerSample == 8)
            memset(b->data->mem, 0x80, size);
    }
    if (fl & DSBCAPS_CTRL3D)
        buf_3d(b);
    *out = (LPDIRECTSOUNDBUFFER)b;
    return DS_OK;
}

static HRESULT WINAPI d_getcaps(void *self, LPDSCAPS c)
{
    struct dsdev *d = DEV(self);
    if (!d->inited)
        return DSERR_UNINITIALIZED;
    if (!c || c->dwSize < sizeof *c)
        return DSERR_INVALIDPARAM;
    DWORD sz = c->dwSize;
    memset(c, 0, sizeof *c);
    c->dwSize = sz;
    WAVEFORMATEX t;
    /* a card we play ourselves is a DirectSound driver, as SB16.VXD is on
     * Windows 98: the primary buffer is the ring the chip plays (Quake II
     * takes DSCAPS_EMULDRIVER for "no DirectSound driver" and leaves for
     * waveOut). Only the path through wave headers is emulation. */
    LPCSTR drv = snd.driver ? snd.driver() : NULL;
    DWORD fl = (!drv || !strcmp_(drv, "native") ? DSCAPS_EMULDRIVER : 0) | DSCAPS_CONTINUOUSRATE | DSCAPS_SECONDARYMONO | DSCAPS_SECONDARYSTEREO |
               DSCAPS_SECONDARY8BIT | DSCAPS_SECONDARY16BIT;
    static const u32 rates[] = { 11025, 22050, 44100, 48000 };     /* 11025: the PC speaker */
    for (u32 i = 0; i < 4; i++)
        for (int bits = 8; bits <= 16; bits += 8)
            for (int ch = 1; ch <= 2; ch++) {
                pcm(&t, rates[i], bits, ch);
                if (snd.supports(&t))
                    fl |= (bits == 8 ? DSCAPS_PRIMARY8BIT : DSCAPS_PRIMARY16BIT) |
                          (ch == 1 ? DSCAPS_PRIMARYMONO : DSCAPS_PRIMARYSTEREO);
            }
    c->dwFlags = fl;
    c->dwMinSecondarySampleRate = DSBFREQUENCY_MIN;
    c->dwMaxSecondarySampleRate = DSBFREQUENCY_MAX;
    c->dwPrimaryBuffers = 1;
    hw_caps(c);
    return DS_OK;
}

static HRESULT WINAPI d_duplicate(void *self, LPDIRECTSOUNDBUFFER src, LPLPDIRECTSOUNDBUFFER out)
{
    LOCKED;
    struct dsdev *d = DEV(self);
    struct dsbuf *s = (struct dsbuf *)src;
    if (!src || !out)
        return DSERR_INVALIDPARAM;
    *out = NULL;
    if (s->primary || (s->flags & DSBCAPS_CTRLFX))     /* a buffer with effects has no duplicates */
        return DSERR_INVALIDCALL;
    struct dsbuf *b = new_buf(d, s->flags);
    if (!b)
        return DSERR_OUTOFMEMORY;
    b->data = s->data;
    b->data->ref++;
    b->fmt = s->fmt;
    b->xf = s->xf;
    b->xf_n = s->xf_n;
    b->isfloat = s->isfloat;
    b->frame = s->frame;
    b->frames = s->frames;
    b->freq = s->freq;
    b->vol = s->vol;
    b->pan = s->pan;
    b->p3d = s->p3d;
    if (s->hw)
        hw_dup(b);
    if (b->flags & DSBCAPS_CTRL3D)
        buf_3d(b);
    *out = (LPDIRECTSOUNDBUFFER)b;
    return DS_OK;
}

static HRESULT WINAPI d_setcoop(void *self, HWND h, DWORD level)
{
    LOCKED;
    struct dsdev *d = DEV(self);
    if (level < DSSCL_NORMAL || level > DSSCL_WRITEPRIMARY)
        return DSERR_INVALIDPARAM;
    if (!d->inited)
        return DSERR_UNINITIALIZED;
    if (!h)
        return DSERR_INVALIDPARAM;
    /* the window's thread counts from now on, also when the window goes */
    DWORD was = d->tid;
    d->tid = window_thread(h);
    int writes = level == DSSCL_WRITEPRIMARY && d->level != DSSCL_WRITEPRIMARY;
    if (writes && !focus_has(d)) {
        d->tid = was;
        return DSERR_OTHERAPPHASPRIO;
    }
    mix_update();
    if (level != DSSCL_WRITEPRIMARY)
        d->lost = 0;
    d->level = level;
    d->slot = snd.level(d, d->tid, level);
    if (writes) {
        ring_program();
        if (d->primary)
            d->primary->lost = 0;
    }
    mix_update();                       /* the sound buffers are lost, or the mixer has the ring again */
    return DS_OK;
}

/* Compact: there is no card memory to move; it needs the priority level */
static HRESULT WINAPI d_compact(void *self)
{
    struct dsdev *d = DEV(self);
    if (!d->inited)
        return DSERR_UNINITIALIZED;
    return d->level < DSSCL_PRIORITY ? DSERR_PRIOLEVELNEEDED : DS_OK;
}

static HRESULT WINAPI d_getspeaker(void *self, LPDWORD v)
{
    if (!DEV(self)->inited)
        return DSERR_UNINITIALIZED;
    if (!v)
        return DSERR_INVALIDPARAM;
    *v = DEV(self)->speaker;
    return DS_OK;
}

static HRESULT WINAPI d_setspeaker(void *self, DWORD v) { DEV(self)->speaker = v; return DS_OK; }

static int our_guid(LPCGUID g)
{
    static const GUID none;
    return !g || same_guid(g, &none) || same_guid(g, &DSDEVID_DefaultPlayback) ||
           same_guid(g, &DSDEVID_DefaultVoicePlayback) || same_guid(g, &W98RW_DSDEV);
}

static HRESULT WINAPI d_init(void *self, LPCGUID g)
{
    snd_ahead(DLL_WAITS());
    struct dsdev *d = DEV(self);
    if (d->inited)
        return DSERR_ALREADYINITIALIZED;
    if (!our_guid(g))
        return DSERR_NODRIVER;
    if (!snd_load() || !snd.name())
        return DSERR_NODRIVER;
    WAVEFORMATEX f;
    pcm(&f, 22050, 16, 2);
    HRESULT r = open_card(d, &f);
    if (r)
        return r;
    d->inited = 1;
    d->speaker = DSSPEAKER_COMBINED(DSSPEAKER_STEREO, DSSPEAKER_GEOMETRY_WIDE);
    return DS_OK;
}

static HRESULT WINAPI d_verify(void *self, LPDWORD c)
{
    if (!DEV(self)->inited)
        return DSERR_UNINITIALIZED;
    if (!c)
        return DSERR_INVALIDPARAM;
    *c = DS_UNCERTIFIED;
    return DS_OK;
}

static const void *const dev_vt[] = {
    d_qi, d_addref, d_release, d_create, d_getcaps, d_duplicate, d_setcoop, d_compact,
    d_getspeaker, d_setspeaker, d_init, d_verify,
};

static struct dsdev *new_dev(int is8)
{
    struct dsdev *d = mem_alloc(sizeof *d);
    if (d) {
        d->vt = dev_vt;
        d->vtunk = devunk_vt;
        d->ref = 1;
        d->all = 1;
        d->is8 = (u8)is8;
        listener_defaults(d);
        com_add();
        LOCKED;
        d->next = card.devs;
        card.devs = d;
    }
    return d;
}

static HRESULT create(LPCGUID g, void **out, int is8)
{
    if (!out)
        return DSERR_INVALIDPARAM;
    *out = NULL;
    struct dsdev *d = new_dev(is8);
    if (!d)
        return DSERR_OUTOFMEMORY;
    HRESULT r = d_init(d, g);
    if (r) {
        d_release(d);
        return r;
    }
    *out = d;
    return DS_OK;
}

EXPORT HRESULT WINAPI DirectSoundCreate(LPCGUID g, LPDIRECTSOUND *out, LPUNKNOWN outer)
{
    snd_ahead(DLL_WAITS());
    return outer ? DSERR_NOAGGREGATION : create(g, (void **)out, 0);
}

EXPORT HRESULT WINAPI DirectSoundCreate8(LPCGUID g, LPDIRECTSOUND8 *out, LPUNKNOWN outer)
{
    snd_ahead(DLL_WAITS());
    return outer ? DSERR_NOAGGREGATION : create(g, (void **)out, 1);
}

EXPORT HRESULT WINAPI DirectSoundEnumerateA(LPDSENUMCALLBACKA cb, LPVOID ctx)
{
    snd_ahead(DLL_WAITS());
    if (!cb)
        return DSERR_INVALIDPARAM;
    if (!snd_load() || !snd.name())
        return DS_OK;
    if (cb(NULL, "Primary Sound Driver", "", ctx))
        cb((LPGUID)&W98RW_DSDEV, snd.name(), "WINMM.DLL", ctx);
    return DS_OK;
}

EXPORT HRESULT WINAPI DirectSoundEnumerateW(LPDSENUMCALLBACKW cb, LPVOID ctx)
{
    snd_ahead(DLL_WAITS());
    if (!cb)
        return DSERR_INVALIDPARAM;
    if (!snd_load() || !snd.name())
        return DS_OK;
    WCHAR name[64];
    const char *n = snd.name();
    unsigned i = 0;
    for (; n[i] && i < 63; i++)
        name[i] = (u8)n[i];
    name[i] = 0;
    if (cb(NULL, L"Primary Sound Driver", L"", ctx))
        cb((LPGUID)&W98RW_DSDEV, name, L"WINMM.DLL", ctx);
    return DS_OK;
}

EXPORT HRESULT WINAPI GetDeviceID(LPCGUID src, LPGUID dst)
{
    static const GUID none;
    snd_ahead(DLL_WAITS());
    if (!src || !dst)
        return DSERR_INVALIDPARAM;
    /* names no device, though the calls that open one take it as the default */
    if (same_guid(src, &none))
        return DSERR_NODRIVER;
    if (our_guid(src) && snd_load() && snd.name())
        *dst = W98RW_DSDEV;
    else if (cap_guid(src) && waveInGetNumDevs())
        *dst = W98RW_DSCDEV;
    else
        return DSERR_NODRIVER;
    return DS_OK;
}

/* ------------------------------------------------------ the COM classes */

/* the program calls Initialize */
static HRESULT ds_new(int is8, REFIID iid, void **out)
{
    struct dsdev *d = new_dev(is8);
    if (!d)
        return E_OUTOFMEMORY;
    HRESULT r = d_qi(d, iid, out);
    d_release(d);
    return r;
}
static HRESULT ds_new1(REFIID iid, void **out) { return ds_new(0, iid, out); }
static HRESULT ds_new8(REFIID iid, void **out) { return ds_new(1, iid, out); }

const struct com_class com_classes[] = {
    COM_CLASS(&CLSID_DirectSound, ds_new1),
    COM_CLASS(&CLSID_DirectSound8, ds_new8),
    COM_CLASS(&CLSID_DirectSoundCapture, cap_new),
    COM_CLASS(&CLSID_DirectSoundCapture8, cap_new8),
    COM_CLASS(&CLSID_DirectSoundFullDuplex, duplex_new),
};
const unsigned com_nclasses = sizeof com_classes / sizeof com_classes[0];

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        InitializeCriticalSection(&ds_cs);
        InitializeCriticalSection(&cap_cs);
    }
    if (why == DLL_PROCESS_DETACH && card.users) {
        mix_run(0);
        snd.close();
        card.users = 0;
    }
    return TRUE;
}
