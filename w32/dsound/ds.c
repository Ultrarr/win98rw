/* DirectSound objects: IDirectSound(8), sound buffers (primary and
 * secondary, IDirectSoundBuffer8), IDirectSound3DBuffer and
 * IDirectSound3DListener, IDirectSoundNotify; DirectSoundCreate(8),
 * enumeration, the class factory, and capture answering "no driver".
 * Semantics follow the DirectX SDK documentation and Wine's dsound tests.
 * Our choices: the primary format starts at 22.05 kHz 16-bit stereo (the
 * documented default is 8-bit) where the card has it; deferred 3D
 * settings apply at once; window focus does not mute buffers.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "ds.h"
#include "../lib/ahead.h"

struct dscard card;
struct sndapi snd;

/* our device's GUID (made up for win98rw) */
DEFINE_GUID(W98RW_DSDEV, 0x77393872, 0x7773, 0x4453, 0x8B, 0x31, 0x36, 0x00, 0x00, 0x00, 0x00, 0x01);
DEFINE_GUID(IID_IUnknown_, 0x00000000, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);
DEFINE_GUID(IID_IClassFactory_, 0x00000001, 0x0000, 0x0000, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46);

static const GUID ds_guid_null;
static int same(REFGUID a, const GUID *b) { return !memcmp(a, b, sizeof(GUID)); }

int snd_load(void)
{
    if (snd.open)
        return 1;
    HMODULE m = LoadLibraryA("WINMM.DLL");
    if (!m)
        return 0;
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

static void *zalloc(u32 n) { return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, n); }
static void zfree(void *p) { if (p) HeapFree(GetProcessHeap(), 0, p); }

static void pcm(WAVEFORMATEX *f, u32 rate, int bits, int ch)
{
    f->wFormatTag = WAVE_FORMAT_PCM;
    f->nChannels = (WORD)ch;
    f->nSamplesPerSec = rate;
    f->wBitsPerSample = (WORD)bits;
    f->nBlockAlign = (WORD)(ch * bits / 8);
    f->nAvgBytesPerSec = rate * f->nBlockAlign;
    f->cbSize = 0;
}

/* A PCM format a buffer takes, as DirectSound 8 checks it: 8, 16, 24 or
 * 32 bits, 1 to 8 channels, as WAVEFORMATEX (one or two channels only:
 * more need WAVEFORMATEXTENSIBLE; the primary then says DSERR_ALLOCATED)
 * or WAVEFORMATEXTENSIBLE with the PCM subformat and no more valid bits
 * than bits. The card plays the nearest it can and the mixer converts. */
static const GUID ks_pcm = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
static const GUID ks_float = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
#define WAVE_FORMAT_FLOAT_ 3            /* WAVE_FORMAT_IEEE_FLOAT */
/* 1 for 32-bit float samples (a format fmt_check took) */
static int fmt_float(const WAVEFORMATEX *f)
{
    return f->wFormatTag == WAVE_FORMAT_FLOAT_ ||
           (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && !memcmp(&((const DSWAVEFMTX *)f)->SubFormat, &ks_float, sizeof(GUID)));
}
static HRESULT fmt_check(const WAVEFORMATEX *f, int primary)
{
    if (!f)
        return DSERR_INVALIDPARAM;
    /* the primary takes any format tag (GetFormat gives it back; the card
     * plays PCM of its size) */
    if (!primary && f->wFormatTag != WAVE_FORMAT_PCM && f->wFormatTag != WAVE_FORMAT_EXTENSIBLE &&
        f->wFormatTag != WAVE_FORMAT_FLOAT_)
        return DSERR_INVALIDPARAM;
    if (f->wFormatTag == WAVE_FORMAT_FLOAT_ && (f->wBitsPerSample != 32 || f->nChannels > 2))
        return DSERR_INVALIDPARAM;
    if (!(f->wBitsPerSample == 8 || f->wBitsPerSample == 16 || f->wBitsPerSample == 24 || f->wBitsPerSample == 32) ||
        f->nChannels < 1 || f->nChannels > 8 ||
        f->nSamplesPerSec < DSBFREQUENCY_MIN || f->nSamplesPerSec > DSBFREQUENCY_MAX ||
        f->nBlockAlign != f->nChannels * f->wBitsPerSample / 8 || !f->nAvgBytesPerSec)
        return DSERR_INVALIDPARAM;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE) {
        const DSWAVEFMTX *x = (const DSWAVEFMTX *)f;
        int fl = !memcmp(&x->SubFormat, &ks_float, sizeof(GUID));
        if (f->cbSize < sizeof(DSWAVEFMTX) - sizeof(WAVEFORMATEX) || (memcmp(&x->SubFormat, &ks_pcm, sizeof(GUID)) && !fl) ||
            (fl && f->wBitsPerSample != 32) || x->Samples.wValidBitsPerSample > f->wBitsPerSample)
            return DSERR_INVALIDPARAM;
    } else if (f->nChannels > 2) {
        return primary ? DSERR_ALLOCATED : DSERR_INVALIDPARAM;
    }
    return DS_OK;
}

/* the program's format as GetFormat gives it back: the WAVEFORMATEX, or
 * the whole WAVEFORMATEXTENSIBLE; returns its size */
static u32 fmt_keep(DSWAVEFMTX *dst, const WAVEFORMATEX *f)
{
    u32 n = f->wFormatTag == WAVE_FORMAT_EXTENSIBLE ? sizeof(WAVEFORMATEX) + f->cbSize : sizeof(WAVEFORMATEX);
    if (n > sizeof *dst)
        n = sizeof *dst;
    memcpy(dst, f, n);
    if (f->wFormatTag != WAVE_FORMAT_EXTENSIBLE)
        dst->Format.cbSize = 0;
    return n;
}

/* the card format closest to f: the same, else more bits and channels
 * before fewer, the lowest rate above f's before the highest below (an
 * AC'97 codec without variable rate plays only 48 kHz 16-bit stereo) */
static int try_at(const WAVEFORMATEX *f, u32 rate, WAVEFORMATEX *o)
{
    static const u8 bc[][2] = { { 0, 0 }, { 16, 0 }, { 16, 2 }, { 8, 0 }, { 8, 2 }, { 16, 1 }, { 8, 1 } };
    for (u32 j = 0; j < sizeof bc / sizeof bc[0]; j++) {
        pcm(o, rate, bc[j][0] ? bc[j][0] : f->wBitsPerSample, bc[j][1] ? bc[j][1] : f->nChannels);
        if (snd.supports(o))
            return 1;
    }
    return 0;
}

static void nearest_hw(const WAVEFORMATEX *f, WAVEFORMATEX *o)
{
    static const u32 rates[] = { 8000, 11025, 16000, 22050, 32000, 44100, 48000 };
    const u32 n = sizeof rates / sizeof rates[0], r = f->nSamplesPerSec;
    if (try_at(f, r, o))
        return;
    for (u32 i = 0; i < n; i++)
        if (rates[i] > r && try_at(f, rates[i], o))
            return;
    for (u32 i = n; i--;)
        if (rates[i] < r && try_at(f, rates[i], o))
            return;
    pcm(o, 22050, 8, 1);
}

/* The card is opened by the first DirectSound object of the process and
 * closed by the last; the others share it (and its format). */
static HRESULT card_open(const WAVEFORMATEX *want)
{
    WAVEFORMATEX f;
    nearest_hw(want, &f);
    MMRESULT r = snd.open(&f, NULL);   /* we mix on our own thread (mix_run) */
    if (r)
        return r == MMSYSERR_ALLOCATED ? DSERR_ALLOCATED : DSERR_NODRIVER;
    if (snd.format)
        snd.format(&f);                 /* the driver's primary may have only some formats */
    card.pfmt = f;
    mix_init();
    mix_run(1);
    return DS_OK;
}

static HRESULT open_card(struct dsdev *d, const WAVEFORMATEX *want)
{
    if (d->open)
        return DS_OK;
    if (!card.users) {
        HRESULT r = card_open(want);
        if (r)
            return r;
    }
    card.users++;
    d->open = 1;
    return DS_OK;
}

static void close_card(struct dsdev *d)
{
    if (!d->open)
        return;
    d->open = 0;
    if (--card.users)
        return;
    mix_run(0);
    snd.close();
    card.ring = NULL;
}

/* the card in another format (the primary buffer's SetFormat): every
 * object's playing buffers go on from where they are */
static HRESULT card_reformat(const WAVEFORMATEX *f)
{
    mix_run(0);
    snd.close();
    card.ring = NULL;
    HRESULT r = card_open(f);
    if (r) {                            /* the objects lose the card (DSERR_BUFFERLOST) */
        for (struct dsdev *x = card.devs; x; x = x->next)
            x->open = 0;
        card.users = 0;
        return r;
    }
    for (struct dsdev *x = card.devs; x; x = x->next)
        for (struct dsbuf *b = x->bufs; b; b = b->next)
            b->started_at = card.mixed;
    return DS_OK;
}

/* ===================================================== sound buffers */

#define BUF(p) ((struct dsbuf *)(p))
#define BUF3D(p) ((struct dsbuf *)((char *)(p) - offsetof_(vt3d)))
#define BUFNOT(p) ((struct dsbuf *)((char *)(p) - offsetof_(vtnot)))
#define BUFKS(p) ((struct dsbuf *)((char *)(p) - offsetof_(vtks)))
#define offsetof_(f) __builtin_offsetof(struct dsbuf, f)

extern const void *const buf_vt[], *const b3d_vt[], *const lis_vt[], *const not_vt[], *const ks_vt[];
static void dev_release_check(struct dsdev *d);

static HRESULT WINAPI b_qi(void *self, REFIID iid, void **out)
{
    struct dsbuf *b = BUF(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (same(iid, &IID_IUnknown_) || same(iid, &IID_IDirectSoundBuffer) ||
        (same(iid, &IID_IDirectSoundBuffer8) && !b->primary && b->dev->is8))
        *out = &b->vt;
    else if (same(iid, &IID_IDirectSound3DBuffer) && !b->primary && (b->flags & DSBCAPS_CTRL3D))
        *out = &b->vt3d;
    else if (same(iid, &IID_IDirectSound3DListener) && b->primary && (b->flags & DSBCAPS_CTRL3D))
        *out = &b->vt3d;
    else if (same(iid, &IID_IDirectSoundNotify) && !b->primary && (b->flags & DSBCAPS_CTRLPOSITIONNOTIFY))
        *out = &b->vtnot;
    else if (same(iid, &IID_IKsPropertySet) && (!b->primary || (b->flags & DSBCAPS_CTRL3D)))   /* the listener too */
        *out = &b->vtks;
    if (!*out)
        return E_NOINTERFACE;
    InterlockedIncrement(*out == &b->vt3d ? &b->iref[0] : *out == &b->vtnot ? &b->iref[1] :
                         *out == &b->vtks ? &b->iref[2] : &b->ref);
    return S_OK;
}

static ULONG WINAPI b_addref(void *self) { return (ULONG)InterlockedIncrement(&BUF(self)->ref); }

static void unlink_buf(struct dsbuf *b)
{
    struct dsdev *d = b->dev;
    for (struct dsbuf **p = &d->bufs; *p; p = &(*p)->next)
        if (*p == b) {
            *p = b->next;
            break;
        }
    if (d->primary == b)
        d->primary = NULL;
}

static void free_buf(struct dsbuf *b)
{
    struct dsdev *d = b->dev;
    unlink_buf(b);
    fx_release(b);
    if (b->data && --b->data->ref <= 0) {
        zfree(b->data->mem);
        zfree(b->data);
    }
    zfree(b);
    dev_release_check(d);
}

/* One interface's count down by one (each interface of a buffer counts
 * its own references, as in DirectSound 8); the buffer goes when all are
 * at 0. */
static ULONG drop_u(struct dsbuf *b, LONG *c)
{
    if (*c <= 0)
        return 0;
    LONG r = InterlockedDecrement(c);
    if (r > 0)
        return (ULONG)r;
    if (b->ref > 0 || b->iref[0] > 0 || b->iref[1] > 0 || b->iref[2] > 0)
        return 0;
    /* the primary buffer stays with its device, which gives it out again
     * (a program may AddRef it after its last Release, as on Windows) */
    if (b->primary && b->dev->all > 0)
        return 0;
    free_buf(b);
    return 0;
}
static ULONG drop(struct dsbuf *b, LONG *c)
{
    ds_lock();
    ULONG r = drop_u(b, c);
    ds_unlock();
    return r;
}
static ULONG WINAPI b_release(void *self) { return drop(BUF(self), &BUF(self)->ref); }

static HRESULT WINAPI b_getcaps(void *self, LPDSBCAPS c)
{
    struct dsbuf *b = BUF(self);
    if (!c || c->dwSize < sizeof *c)
        return DSERR_INVALIDPARAM;
    c->dwFlags = b->flags;
    if (!b->primary)
        c->dwFlags |= DSBCAPS_LOCSOFTWARE;
    else if (b->dev->open && snd.driver) {
        LPCSTR drv = snd.driver();
        if (drv && !strcmp_(drv, "dsound"))
            c->dwFlags |= DSBCAPS_LOCHARDWARE;
    }
    c->dwBufferBytes = b->primary ? card.ring_size : b->data->size;
    c->dwUnlockTransferRate = 0;
    c->dwPlayCpuOverhead = 0;
    return DS_OK;
}

static HRESULT WINAPI b_getpos_u(void *self, LPDWORD play, LPDWORD write)
{
    struct dsbuf *b = BUF(self);
    struct dsdev *d = b->dev;
    if (b->primary) {
        if (!d->open)
            return DSERR_BUFFERLOST;
        u32 p = snd.heard(), w = snd.played();
        mix_update();
        if (play)
            *play = p % card.ring_size;
        if (write)
            *write = (d->level == DSSCL_WRITEPRIMARY ? w + card.guard : card.mixed) % card.ring_size;
        return DS_OK;
    }
    mix_update();
    if (play)
        *play = buf_play_cursor(b) * b->frame;
    if (write)
        *write = (b->playing && !b->ending ? b->pos : buf_play_cursor(b)) * b->frame;
    return DS_OK;
}
static HRESULT WINAPI b_getpos(void *self, LPDWORD play, LPDWORD write)
{
    ds_lock();
    HRESULT r = b_getpos_u(self, play, write);
    ds_unlock();
    return r;
}

static HRESULT WINAPI b_getformat(void *self, LPWAVEFORMATEX f, DWORD size, LPDWORD written)
{
    struct dsbuf *b = BUF(self);
    const WAVEFORMATEX *src = b->primary ? &card.pfmt : &b->fmt;
    DWORD n = sizeof(WAVEFORMATEX);
    if ((b->primary && card.afmt_n && b->dev->level != DSSCL_WRITEPRIMARY) || (!b->primary && b->xf_n)) {
        src = b->primary ? &card.afmt.Format : &b->xf.Format;
        n = b->primary ? card.afmt_n : b->xf_n;
        if (f) {
            if (size < 16)
                return DSERR_INVALIDPARAM;
            memcpy(f, src, size < n ? size : n);
            n = size < n ? size : n;
        }
        if (written)
            *written = n;
        return DS_OK;
    }
    if (!f && !written)
        return DSERR_INVALIDPARAM;
    if (f) {
        if (size < 16)
            return DSERR_INVALIDPARAM;
        memcpy(f, src, size < n ? size : n);
        if (size >= n)
            f->cbSize = 0;
        n = size < n ? size : n;
    }
    if (written)
        *written = n;
    return DS_OK;
}

static HRESULT WINAPI b_getvolume(void *self, LPLONG v)
{
    struct dsbuf *b = BUF(self);
    if (!v)
        return DSERR_INVALIDPARAM;
    if (!(b->flags & DSBCAPS_CTRLVOLUME))
        return DSERR_CONTROLUNAVAIL;
    *v = b->primary ? card.master : b->vol;
    return DS_OK;
}

static HRESULT WINAPI b_getpan(void *self, LPLONG v)
{
    struct dsbuf *b = BUF(self);
    if (!v)
        return DSERR_INVALIDPARAM;
    if (!(b->flags & DSBCAPS_CTRLPAN))
        return DSERR_CONTROLUNAVAIL;
    *v = b->pan;
    return DS_OK;
}

static HRESULT WINAPI b_getfreq(void *self, LPDWORD v)
{
    struct dsbuf *b = BUF(self);
    if (!v)
        return DSERR_INVALIDPARAM;
    if (!(b->flags & DSBCAPS_CTRLFREQUENCY))
        return DSERR_CONTROLUNAVAIL;
    *v = b->primary ? card.pfmt.nSamplesPerSec : b->freq;
    return DS_OK;
}

static HRESULT WINAPI b_getstatus_u(void *self, LPDWORD s)
{
    struct dsbuf *b = BUF(self);
    if (!s)
        return DSERR_INVALIDPARAM;
    mix_update();
    *s = 0;
    if (b->primary) {
        /* playing while the program asked for it or a sound buffer plays */
        int on = b->pplay;
        for (struct dsbuf *o = b->dev->bufs; o && !on; o = o->next)
            on = !o->primary && o->playing;
        if (on)
            *s = DSBSTATUS_PLAYING | DSBSTATUS_LOOPING;
    } else if (b->playing)
        *s = DSBSTATUS_PLAYING | (b->looping ? DSBSTATUS_LOOPING : 0);
    if (!b->primary && (b->flags & DSBCAPS_LOCDEFER) && b->acquired)
        *s |= DSBSTATUS_LOCSOFTWARE;    /* where it plays, once it has its resources */
    if (!b->dev->open)
        *s |= DSBSTATUS_BUFFERLOST;
    return DS_OK;
}
static HRESULT WINAPI b_getstatus(void *self, LPDWORD s)
{
    ds_lock();
    HRESULT r = b_getstatus_u(self, s);
    ds_unlock();
    return r;
}

static HRESULT WINAPI b_initialize(void *self, LPDIRECTSOUND ds, LPCDSBUFFERDESC desc) { return DSERR_ALREADYINITIALIZED; }

/* Locked pieces of a sound buffer, as DirectSound keeps them: a piece
 * may not be locked twice, and Unlock takes a piece by its start (the
 * size passed is not looked at). Past DS_MAXLOCK pieces nothing more is
 * kept and Unlock takes any pointer. */
static int lock_overlaps(struct dsbuf *b, u32 off, u32 n, u32 size)
{
    u32 a1 = off, e1 = off + n <= size ? off + n : size;
    u32 e2 = off + n > size ? off + n - size : 0;      /* the wrapped piece [0, e2) */
    for (u32 i = 0; i < b->nlk && !b->primary; i++) {
        u32 a = b->lk_off[i], e = a + b->lk_n[i];
        if ((a < e1 && a1 < e) || (a < e2))
            return 1;
    }
    return 0;
}
static void lock_add(struct dsbuf *b, u32 off, u32 n)
{
    if (b->primary)                     /* the card's ring: not kept */
        return;
    if (b->nlk < DS_MAXLOCK) {
        b->lk_off[b->nlk] = off;
        b->lk_n[b->nlk++] = n;
    } else {
        b->lk_lost = 1;
    }
}
/* 0 when p starts no locked piece; the piece is unlocked */
static int lock_take(struct dsbuf *b, const u8 *mem, u32 size, const void *p)
{
    u32 off = (u32)((const u8 *)p - mem);
    if ((const u8 *)p >= mem && off < size)
        for (u32 i = 0; i < b->nlk; i++)
            if (b->lk_off[i] == off) {
                b->lk_off[i] = b->lk_off[--b->nlk];
                b->lk_n[i] = b->lk_n[b->nlk];
                return 1;
            }
    return b->lk_lost;
}

static HRESULT WINAPI b_lock_u(void *self, DWORD off, DWORD n, LPVOID *p1, LPDWORD n1, LPVOID *p2, LPDWORD n2, DWORD flags)
{
    struct dsbuf *b = BUF(self);
    struct dsdev *d = b->dev;
    u8 *mem;
    u32 size;
    int prim = 0;
    if (!p1 || !n1) {
        if (p1)
            *p1 = NULL;
        return DSERR_INVALIDPARAM;
    }
    if (b->primary) {
        if (d->level != DSSCL_WRITEPRIMARY)
            return DSERR_PRIOLEVELNEEDED;
        if (!d->open)
            return DSERR_BUFFERLOST;
        mem = card.ring;
        size = card.ring_size;
        prim = 1;
    } else {
        mem = b->data->mem;
        size = b->data->size;
    }
    if (flags & DSBLOCK_FROMWRITECURSOR) {
        DWORD w;
        b_getpos(self, NULL, &w);
        off = w;
    }
    if (flags & DSBLOCK_ENTIREBUFFER)
        n = size;
    if (off >= size || n > size || !n || lock_overlaps(b, off, n, size)) {
        /* a refused lock gives back no pointers */
        *p1 = NULL;
        *n1 = 0;
        if (p2)
            *p2 = NULL;
        if (n2)
            *n2 = 0;
        return DSERR_INVALIDPARAM;
    }
    if (prim && snd.lock)
        snd.lock(off, n);               /* b_unlock ends it */
    *p1 = mem + off;
    if (off + n <= size) {
        *n1 = n;
        if (p2)
            *p2 = NULL;
        if (n2)
            *n2 = 0;
        lock_add(b, off, n);
    } else {
        *n1 = size - off;
        if (p2)
            *p2 = mem;
        if (n2)
            *n2 = n - (size - off);
        lock_add(b, off, size - off);
        lock_add(b, 0, n - (size - off));
    }
    return DS_OK;
}
static HRESULT WINAPI b_lock(void *self, DWORD off, DWORD n, LPVOID *p1, LPDWORD n1, LPVOID *p2, LPDWORD n2, DWORD flags)
{
    ds_lock();
    HRESULT r = b_lock_u(self, off, n, p1, n1, p2, n2, flags);
    ds_unlock();
    return r;
}

static HRESULT WINAPI b_play_u(void *self, DWORD r1, DWORD prio, DWORD flags)
{
    struct dsbuf *b = BUF(self);
    struct dsdev *d = b->dev;
    if (!d->open)
        return DSERR_BUFFERLOST;
    if (b->primary) {
        if (!(flags & DSBPLAY_LOOPING))
            return DSERR_INVALIDPARAM;
        b->pplay = 1;
        snd.pause(FALSE);
        return DS_OK;
    }
    if (d->level == DSSCL_WRITEPRIMARY)
        return DSERR_INVALIDCALL;
    mix_update();
    b->looping = (flags & DSBPLAY_LOOPING) != 0;
    if (!b->playing || b->ending) {
        if (b->ending)
            b->pos = 0;
        b->ending = 0;
        b->playing = 1;
        b->start_pos = b->pos;
        b->started_at = card.mixed;
        b->last_play = b->pos * b->frame;
        if (b->flags & DSBCAPS_CTRL3D)
            buf_3d(b);
        b->acquired = 1;
        if (b->nfx)
            fx_restart(b, 1);
        buf_signal_start(b);
    }
    mix_update();
    return DS_OK;
}
static HRESULT WINAPI b_play(void *self, DWORD r1, DWORD prio, DWORD flags)
{
    ds_lock();
    HRESULT r = b_play_u(self, r1, prio, flags);
    ds_unlock();
    return r;
}

static HRESULT WINAPI b_setpos_u(void *self, DWORD pos)
{
    struct dsbuf *b = BUF(self);
    if (b->primary)
        return DSERR_INVALIDCALL;
    if (pos >= b->data->size)
        return DSERR_INVALIDPARAM;
    mix_update();
    b->pos = pos / b->frame;
    b->frac = 0;
    b->ending = 0;
    b->start_pos = b->pos;
    b->started_at = card.mixed;
    b->last_play = b->pos * b->frame;
    if (b->nfx)
        fx_restart(b, 0);
    return DS_OK;
}
static HRESULT WINAPI b_setpos(void *self, DWORD pos)
{
    ds_lock();
    HRESULT r = b_setpos_u(self, pos);
    ds_unlock();
    return r;
}

static HRESULT WINAPI b_setformat_u(void *self, LPCWAVEFORMATEX f)
{
    struct dsbuf *b = BUF(self);
    struct dsdev *d = b->dev;
    if (!b->primary)
        return DSERR_INVALIDCALL;
    HRESULT e = fmt_check(f, 1);
    if (e != DS_OK)
        return e;
    if (d->level < DSSCL_PRIORITY)
        return DSERR_PRIOLEVELNEEDED;
    /* the card gets the nearest of its own formats (at most 16 bits,
     * 2 channels). GetFormat gives the program's format back when the
     * card plays it or when it is one the card has no like of (wider,
     * float, extensible); a plain PCM rate the card lacks reads back as
     * the card's own format */
    WAVEFORMATEX want, n;
    pcm(&want, f->nSamplesPerSec, f->wBitsPerSample > 16 ? 16 : f->wBitsPerSample, f->nChannels > 2 ? 2 : f->nChannels);
    nearest_hw(&want, &n);
    int plain = f->wFormatTag == WAVE_FORMAT_PCM && f->wBitsPerSample <= 16 && f->nChannels <= 2;
    if (plain && (n.nSamplesPerSec != f->nSamplesPerSec || n.wBitsPerSample != f->wBitsPerSample ||
                  n.nChannels != f->nChannels))
        card.afmt_n = 0;
    else
        card.afmt_n = fmt_keep(&card.afmt, f);
    if (!memcmp(&n, &card.pfmt, sizeof n))
        return DS_OK;
    e = card_reformat(&n);
    if (plain && memcmp(&n, &card.pfmt, sizeof n))
        card.afmt_n = 0;                /* the card stayed in a format of its own */
    return e;
}
static HRESULT WINAPI b_setformat(void *self, LPCWAVEFORMATEX f)
{
    ds_lock();
    HRESULT r = b_setformat_u(self, f);
    ds_unlock();
    return r;
}

static HRESULT WINAPI b_setvolume(void *self, LONG v)
{
    struct dsbuf *b = BUF(self);
    if (!(b->flags & DSBCAPS_CTRLVOLUME))
        return DSERR_CONTROLUNAVAIL;
    if (v > DSBVOLUME_MAX || v < DSBVOLUME_MIN)
        return DSERR_INVALIDPARAM;
    if (b->primary)
        card.master = v;
    else
        b->vol = v;
    return DS_OK;
}

static HRESULT WINAPI b_setpan(void *self, LONG v)
{
    struct dsbuf *b = BUF(self);
    if (!(b->flags & DSBCAPS_CTRLPAN))
        return DSERR_CONTROLUNAVAIL;
    if (v > DSBPAN_RIGHT || v < DSBPAN_LEFT)
        return DSERR_INVALIDPARAM;
    b->pan = v;
    return DS_OK;
}

static HRESULT WINAPI b_setfreq_u(void *self, DWORD v)
{
    struct dsbuf *b = BUF(self);
    if (b->primary || !(b->flags & DSBCAPS_CTRLFREQUENCY))
        return DSERR_CONTROLUNAVAIL;
    if (v == DSBFREQUENCY_ORIGINAL)
        v = b->fmt.nSamplesPerSec;
    if (v < DSBFREQUENCY_MIN || v > DSBFREQUENCY_MAX)
        return DSERR_INVALIDPARAM;
    mix_update();
    b->freq = v;
    return DS_OK;
}
static HRESULT WINAPI b_setfreq(void *self, DWORD v)
{
    ds_lock();
    HRESULT r = b_setfreq_u(self, v);
    ds_unlock();
    return r;
}

static HRESULT WINAPI b_stop_u(void *self)
{
    struct dsbuf *b = BUF(self);
    if (b->primary) {
        b->pplay = 0;
        if (b->dev->level == DSSCL_WRITEPRIMARY && b->dev->open)
            snd.pause(TRUE);
        return DS_OK;
    }
    mix_update();
    if (b->playing) {
        u32 p = buf_play_cursor(b);
        b->pos = b->ending ? 0 : p;
        b->frac = 0;
        b->playing = b->ending = 0;
        buf_signal_stop(b);
    }
    return DS_OK;
}
static HRESULT WINAPI b_stop(void *self)
{
    ds_lock();
    HRESULT r = b_stop_u(self);
    ds_unlock();
    return r;
}

/* Unlock: each pointer given must start a locked piece; the first that
 * does not ends the call with DSERR_INVALIDPARAM */
static HRESULT WINAPI b_unlock(void *self, LPVOID p1, DWORD n1, LPVOID p2, DWORD n2)
{
    struct dsbuf *b = BUF(self);
    HRESULT r = DS_OK;
    ds_lock();
    if (b->primary) {
        if (snd.unlock && b->dev->open && b->dev->level == DSSCL_WRITEPRIMARY)
            snd.unlock();
        ds_unlock();
        return DS_OK;
    }
    if ((p1 && !lock_take(b, b->data->mem, b->data->size, p1)) || (p2 && !lock_take(b, b->data->mem, b->data->size, p2)))
        r = DSERR_INVALIDPARAM;
    ds_unlock();
    return r;
}
static HRESULT WINAPI b_restore(void *self) { return DS_OK; }
static HRESULT WINAPI b_setfx(void *self, DWORD n, LPDSEFFECTDESC d, LPDWORD r)
{
    ds_lock();
    HRESULT e = fx_set(BUF(self), n, d, r);
    ds_unlock();
    return e;
}
static HRESULT WINAPI b_acquire(void *self, DWORD f, DWORD n, LPDWORD r)
{
    ds_lock();
    HRESULT e = fx_acquire(BUF(self), f, n, r);
    ds_unlock();
    return e;
}
static HRESULT WINAPI b_getobj(void *self, REFGUID g, DWORD i, REFGUID iid, LPVOID *o)
{
    ds_lock();
    HRESULT e = fx_getobj(BUF(self), g, i, iid, o);
    ds_unlock();
    return e;
}

const void *const buf_vt[] = {
    b_qi, b_addref, b_release, b_getcaps, b_getpos, b_getformat, b_getvolume, b_getpan, b_getfreq,
    b_getstatus, b_initialize, b_lock, b_play, b_setpos, b_setformat, b_setvolume, b_setpan,
    b_setfreq, b_stop, b_unlock, b_restore, b_setfx, b_acquire, b_getobj,
};

/* ----------------------------------------------------- IDirectSoundNotify */

static HRESULT WINAPI n_qi(void *self, REFIID iid, void **out) { return b_qi(BUFNOT(self), iid, out); }
static ULONG WINAPI n_addref(void *self) { return (ULONG)InterlockedIncrement(&BUFNOT(self)->iref[1]); }
static ULONG WINAPI n_release(void *self) { return drop(BUFNOT(self), &BUFNOT(self)->iref[1]); }

static HRESULT WINAPI n_set_u(void *self, DWORD n, LPCDSBPOSITIONNOTIFY p)
{
    struct dsbuf *b = BUFNOT(self);
    if (n > MAX_NOTIFY || (n && !p))
        return DSERR_INVALIDPARAM;
    if (b->playing)
        return DSERR_INVALIDCALL;
    for (DWORD i = 0; i < n; i++)
        if (p[i].dwOffset != (DWORD)DSBPN_OFFSETSTOP && p[i].dwOffset >= b->data->size)
            return DSERR_INVALIDPARAM;
    memcpy(b->notify, p, n * sizeof *p);
    b->nnotify = n;
    return DS_OK;
}
static HRESULT WINAPI n_set(void *self, DWORD n, LPCDSBPOSITIONNOTIFY p)
{
    ds_lock();
    HRESULT r = n_set_u(self, n, p);
    ds_unlock();
    return r;
}

const void *const not_vt[] = { n_qi, n_addref, n_release, n_set };

/* ------------------------------------------------------ IKsPropertySet */

/* No driver property sets (EAX, I3DL2, ...): a program asks and goes on
 * without them, as on a card whose driver has none. */
static HRESULT WINAPI k_qi(void *self, REFIID iid, void **out) { return b_qi(BUFKS(self), iid, out); }
static ULONG WINAPI k_addref(void *self) { return (ULONG)InterlockedIncrement(&BUFKS(self)->iref[2]); }
static ULONG WINAPI k_release(void *self) { return drop(BUFKS(self), &BUFKS(self)->iref[2]); }
static HRESULT WINAPI k_get(void *self, REFGUID set, ULONG id, LPVOID inst, ULONG ninst, LPVOID data, ULONG n,
                            ULONG *got)
{
    if (got)
        *got = 0;
    return E_PROP_ID_UNSUPPORTED;
}
static HRESULT WINAPI k_set(void *self, REFGUID set, ULONG id, LPVOID inst, ULONG ninst, LPVOID data, ULONG n)
{
    return E_PROP_ID_UNSUPPORTED;
}
static HRESULT WINAPI k_query(void *self, REFGUID set, ULONG id, ULONG *support)
{
    if (support)
        *support = 0;
    return E_PROP_ID_UNSUPPORTED;
}
const void *const ks_vt[] = { k_qi, k_addref, k_release, k_get, k_set, k_query };

/* ------------------------------------------------- IDirectSound3DBuffer */

static HRESULT WINAPI t_qi(void *self, REFIID iid, void **out) { return b_qi(BUF3D(self), iid, out); }
static ULONG WINAPI t_addref(void *self) { return (ULONG)InterlockedIncrement(&BUF3D(self)->iref[0]); }
static ULONG WINAPI t_release(void *self) { return drop(BUF3D(self), &BUF3D(self)->iref[0]); }
#define B3 (&BUF3D(self)->p3d)
#define DONE3 do { ds_lock(); buf_3d(BUF3D(self)); ds_unlock(); return DS_OK; } while (0)
static HRESULT WINAPI t_getall(void *self, LPDS3DBUFFER p)
{
    if (!p || p->dwSize < sizeof *p)
        return DSERR_INVALIDPARAM;
    *p = *B3;
    return DS_OK;
}
static HRESULT WINAPI t_getcone(void *self, LPDWORD i, LPDWORD o)
{
    if (i) *i = B3->dwInsideConeAngle;
    if (o) *o = B3->dwOutsideConeAngle;
    return DS_OK;
}
static HRESULT WINAPI t_getconeor(void *self, LPD3DVECTOR v) { if (!v) return DSERR_INVALIDPARAM; *v = B3->vConeOrientation; return DS_OK; }
static HRESULT WINAPI t_getconevol(void *self, LPLONG v) { if (!v) return DSERR_INVALIDPARAM; *v = B3->lConeOutsideVolume; return DS_OK; }
static HRESULT WINAPI t_getmax(void *self, LPD3DVALUE v) { if (!v) return DSERR_INVALIDPARAM; *v = B3->flMaxDistance; return DS_OK; }
static HRESULT WINAPI t_getmin(void *self, LPD3DVALUE v) { if (!v) return DSERR_INVALIDPARAM; *v = B3->flMinDistance; return DS_OK; }
static HRESULT WINAPI t_getmode(void *self, LPDWORD v) { if (!v) return DSERR_INVALIDPARAM; *v = B3->dwMode; return DS_OK; }
static HRESULT WINAPI t_getpos(void *self, LPD3DVECTOR v) { if (!v) return DSERR_INVALIDPARAM; *v = B3->vPosition; return DS_OK; }
static HRESULT WINAPI t_getvel(void *self, LPD3DVECTOR v) { if (!v) return DSERR_INVALIDPARAM; *v = B3->vVelocity; return DS_OK; }
static HRESULT WINAPI t_setall(void *self, LPCDS3DBUFFER p, DWORD a)
{
    if (!p || p->dwSize < sizeof *p)
        return DSERR_INVALIDPARAM;
    *B3 = *p;
    B3->dwSize = sizeof *p;
    DONE3;
}
static HRESULT WINAPI t_setcone(void *self, DWORD i, DWORD o, DWORD a)
{
    if (i > 360 || o > 360)
        return DSERR_INVALIDPARAM;
    B3->dwInsideConeAngle = i;
    B3->dwOutsideConeAngle = o;
    DONE3;
}
static HRESULT WINAPI t_setconeor(void *self, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a)
{
    B3->vConeOrientation.x = x; B3->vConeOrientation.y = y; B3->vConeOrientation.z = z;
    DONE3;
}
static HRESULT WINAPI t_setconevol(void *self, LONG v, DWORD a)
{
    if (v > 0 || v < DSBVOLUME_MIN)
        return DSERR_INVALIDPARAM;
    B3->lConeOutsideVolume = v;
    DONE3;
}
static HRESULT WINAPI t_setmax(void *self, D3DVALUE v, DWORD a) { if (v <= 0) return DSERR_INVALIDPARAM; B3->flMaxDistance = v; DONE3; }
static HRESULT WINAPI t_setmin(void *self, D3DVALUE v, DWORD a) { if (v <= 0) return DSERR_INVALIDPARAM; B3->flMinDistance = v; DONE3; }
static HRESULT WINAPI t_setmode(void *self, DWORD v, DWORD a) { if (v > DS3DMODE_DISABLE) return DSERR_INVALIDPARAM; B3->dwMode = v; DONE3; }
static HRESULT WINAPI t_setpos(void *self, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a)
{
    B3->vPosition.x = x; B3->vPosition.y = y; B3->vPosition.z = z;
    DONE3;
}
static HRESULT WINAPI t_setvel(void *self, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a)
{
    B3->vVelocity.x = x; B3->vVelocity.y = y; B3->vVelocity.z = z;
    return DS_OK;
}

const void *const b3d_vt[] = {
    t_qi, t_addref, t_release, t_getall, t_getcone, t_getconeor, t_getconevol, t_getmax, t_getmin,
    t_getmode, t_getpos, t_getvel, t_setall, t_setcone, t_setconeor, t_setconevol, t_setmax, t_setmin,
    t_setmode, t_setpos, t_setvel,
};

/* ----------------------------------------------- IDirectSound3DListener */

#define LIS (&BUF3D(self)->dev->lis)
static void relisten(struct dsdev *d)
{
    for (struct dsbuf *b = d->bufs; b; b = b->next)
        if (!b->primary && (b->flags & DSBCAPS_CTRL3D))
            buf_3d(b);
}
#define DONEL do { ds_lock(); relisten(BUF3D(self)->dev); ds_unlock(); return DS_OK; } while (0)
static HRESULT WINAPI l_getall(void *self, LPDS3DLISTENER p)
{
    if (!p || p->dwSize < sizeof *p)
        return DSERR_INVALIDPARAM;
    *p = *LIS;
    return DS_OK;
}
static HRESULT WINAPI l_getdist(void *self, LPD3DVALUE v) { if (!v) return DSERR_INVALIDPARAM; *v = LIS->flDistanceFactor; return DS_OK; }
static HRESULT WINAPI l_getdop(void *self, LPD3DVALUE v) { if (!v) return DSERR_INVALIDPARAM; *v = LIS->flDopplerFactor; return DS_OK; }
static HRESULT WINAPI l_getor(void *self, LPD3DVECTOR f, LPD3DVECTOR t)
{
    if (!f || !t)
        return DSERR_INVALIDPARAM;
    *f = LIS->vOrientFront;
    *t = LIS->vOrientTop;
    return DS_OK;
}
static HRESULT WINAPI l_getpos(void *self, LPD3DVECTOR v) { if (!v) return DSERR_INVALIDPARAM; *v = LIS->vPosition; return DS_OK; }
static HRESULT WINAPI l_getroll(void *self, LPD3DVALUE v) { if (!v) return DSERR_INVALIDPARAM; *v = LIS->flRolloffFactor; return DS_OK; }
static HRESULT WINAPI l_getvel(void *self, LPD3DVECTOR v) { if (!v) return DSERR_INVALIDPARAM; *v = LIS->vVelocity; return DS_OK; }
static HRESULT WINAPI l_setall(void *self, LPCDS3DLISTENER p, DWORD a)
{
    if (!p || p->dwSize < sizeof *p)
        return DSERR_INVALIDPARAM;
    *LIS = *p;
    LIS->dwSize = sizeof *p;
    DONEL;
}
static HRESULT WINAPI l_setdist(void *self, D3DVALUE v, DWORD a) { if (v <= 0) return DSERR_INVALIDPARAM; LIS->flDistanceFactor = v; DONEL; }
static HRESULT WINAPI l_setdop(void *self, D3DVALUE v, DWORD a) { if (v < 0 || v > 10) return DSERR_INVALIDPARAM; LIS->flDopplerFactor = v; return DS_OK; }
/* The front and top vectors must be numbers, not zero and not parallel. */
static HRESULT WINAPI l_setor(void *self, D3DVALUE xf, D3DVALUE yf, D3DVALUE zf, D3DVALUE xt, D3DVALUE yt, D3DVALUE zt, DWORD a)
{
    if (xf != xf || yf != yf || zf != zf || xt != xt || yt != yt || zt != zt)
        return DSERR_INVALIDPARAM;
    D3DVALUE cx = yf * zt - zf * yt, cy = zf * xt - xf * zt, cz = xf * yt - yf * xt;
    if (cx == 0 && cy == 0 && cz == 0)  /* a zero vector also gives a zero cross product */
        return DSERR_INVALIDPARAM;
    LIS->vOrientFront.x = xf; LIS->vOrientFront.y = yf; LIS->vOrientFront.z = zf;
    LIS->vOrientTop.x = xt; LIS->vOrientTop.y = yt; LIS->vOrientTop.z = zt;
    DONEL;
}
static HRESULT WINAPI l_setpos(void *self, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a)
{
    LIS->vPosition.x = x; LIS->vPosition.y = y; LIS->vPosition.z = z;
    DONEL;
}
static HRESULT WINAPI l_setroll(void *self, D3DVALUE v, DWORD a) { if (v < 0 || v > 10) return DSERR_INVALIDPARAM; LIS->flRolloffFactor = v; DONEL; }
static HRESULT WINAPI l_setvel(void *self, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a)
{
    LIS->vVelocity.x = x; LIS->vVelocity.y = y; LIS->vVelocity.z = z;
    return DS_OK;
}
static HRESULT WINAPI l_commit(void *self) { return DS_OK; }

const void *const lis_vt[] = {
    t_qi, t_addref, t_release, l_getall, l_getdist, l_getdop, l_getor, l_getpos, l_getroll, l_getvel,
    l_setall, l_setdist, l_setdop, l_setor, l_setpos, l_setroll, l_setvel, l_commit,
};

/* ======================================================== IDirectSound */

#define DEV(p) ((struct dsdev *)(p))

static HRESULT WINAPI d_qi(void *self, REFIID iid, void **out)
{
    struct dsdev *d = DEV(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (same(iid, &IID_IUnknown_)) {     /* a count of its own, as on Windows */
        InterlockedIncrement(&d->unkref);
        *out = &d->vtunk;
    } else if (same(iid, &IID_IDirectSound) || (same(iid, &IID_IDirectSound8) && d->is8)) {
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

static void dev_release_check(struct dsdev *d)
{
    if (d->all > 0 || d->bufs)
        return;
    for (struct dsdev **p = &card.devs; *p; p = &(*p)->next)
        if (*p == d) {
            *p = d->next;
            break;
        }
    zfree(d);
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
    for (struct dsbuf *b = d->bufs; b; b = b->next)
        b->playing = 0;
    close_card(d);
    if (d->primary && d->primary->ref <= 0)
        free_buf(d->primary);           /* which frees d when no buffer is left */
    else
        dev_release_check(d);
    return (ULONG)r;
}
static ULONG WINAPI d_release(void *self)
{
    ds_lock();
    ULONG r = dev_drop(DEV(self), &DEV(self)->ref);
    ds_unlock();
    return r;
}

#define DEVUNK(p) ((struct dsdev *)((char *)(p) - __builtin_offsetof(struct dsdev, vtunk)))
static HRESULT WINAPI du_qi(void *self, REFIID iid, void **out) { return d_qi(DEVUNK(self), iid, out); }
static ULONG WINAPI du_addref(void *self)
{
    InterlockedIncrement(&DEVUNK(self)->all);
    return (ULONG)InterlockedIncrement(&DEVUNK(self)->unkref);
}
static ULONG WINAPI du_release(void *self)
{
    ds_lock();
    ULONG r = dev_drop(DEVUNK(self), &DEVUNK(self)->unkref);
    ds_unlock();
    return r;
}
static const void *const devunk_vt[] = { du_qi, du_addref, du_release };

static struct dsbuf *new_buf(struct dsdev *d, DWORD flags)
{
    struct dsbuf *b = zalloc(sizeof *b);
    if (!b)
        return NULL;
    b->vt = buf_vt;
    b->vt3d = (flags & DSBCAPS_PRIMARYBUFFER) ? lis_vt : b3d_vt;
    b->vtnot = not_vt;
    b->vtks = ks_vt;
    b->ref = 1;
    b->dev = d;
    b->flags = flags;
    b->g3l = b->g3r = 32768;
    b->p3d.dwSize = sizeof b->p3d;
    b->p3d.flMinDistance = DS3D_DEFAULTMINDISTANCE;
    b->p3d.flMaxDistance = DS3D_DEFAULTMAXDISTANCE;
    b->p3d.dwInsideConeAngle = DS3D_DEFAULTCONEANGLE;
    b->p3d.dwOutsideConeAngle = DS3D_DEFAULTCONEANGLE;
    b->p3d.vConeOrientation.z = 1;
    b->p3d.dwMode = DS3DMODE_NORMAL;
    b->next = d->bufs;
    d->bufs = b;
    return b;
}

static HRESULT WINAPI d_create_u(void *self, LPCDSBUFFERDESC desc, LPLPDIRECTSOUNDBUFFER out, IUnknown *outer)
{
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
            d->lis.dwSize = sizeof d->lis;
            d->lis.flDistanceFactor = DS3D_DEFAULTDISTANCEFACTOR;
            d->lis.flRolloffFactor = DS3D_DEFAULTROLLOFFFACTOR;
            d->lis.flDopplerFactor = DS3D_DEFAULTDOPPLERFACTOR;
            d->lis.vOrientFront.z = 1;
            d->lis.vOrientTop.y = 1;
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
    if (fl & DSBCAPS_LOCHARDWARE)
        return DSERR_INVALIDCALL;       /* no hardware secondary buffers */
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
    struct dsbuf *b = new_buf(d, fl);
    if (!b)
        return DSERR_OUTOFMEMORY;
    b->data = zalloc(sizeof *b->data);
    u32 frame = f->nBlockAlign, size = (desc->dwBufferBytes + frame - 1) / frame * frame;    /* rounded up, as DirectSound does */
    if (!size)
        size = frame;
    if (b->data)
        b->data->mem = zalloc(size);
    if (!b->data || !b->data->mem) {
        b_release(b);
        return DSERR_OUTOFMEMORY;
    }
    if (f->wBitsPerSample == 8)
        memset(b->data->mem, 0x80, size);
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
    *out = (LPDIRECTSOUNDBUFFER)b;
    return DS_OK;
}
static HRESULT WINAPI d_create(void *self, LPCDSBUFFERDESC desc, LPLPDIRECTSOUNDBUFFER out, IUnknown *outer)
{
    ds_lock();
    HRESULT r = d_create_u(self, desc, out, outer);
    ds_unlock();
    return r;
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
    return DS_OK;
}

static HRESULT WINAPI d_duplicate_u(void *self, LPDIRECTSOUNDBUFFER src, LPLPDIRECTSOUNDBUFFER out)
{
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
    *out = (LPDIRECTSOUNDBUFFER)b;
    return DS_OK;
}
static HRESULT WINAPI d_duplicate(void *self, LPDIRECTSOUNDBUFFER src, LPLPDIRECTSOUNDBUFFER out)
{
    ds_lock();
    HRESULT r = d_duplicate_u(self, src, out);
    ds_unlock();
    return r;
}

static HRESULT WINAPI d_setcoop_u(void *self, HWND h, DWORD level)
{
    struct dsdev *d = DEV(self);
    if (level < DSSCL_NORMAL || level > DSSCL_WRITEPRIMARY)
        return DSERR_INVALIDPARAM;
    if (!d->inited)
        return DSERR_UNINITIALIZED;
    if (level == DSSCL_WRITEPRIMARY && d->level != DSSCL_WRITEPRIMARY) {
        mix_update();
        for (struct dsdev *x = card.devs; x; x = x->next)     /* the program writes the card's ring */
            for (struct dsbuf *b = x->bufs; b; b = b->next)
                b->playing = b->ending = 0;
    } else if (level != DSSCL_WRITEPRIMARY && d->level == DSSCL_WRITEPRIMARY && d->open) {
        card.mixed = snd.played() + card.guard;
        card.mixed = (card.mixed + card.hw_frame - 1) / card.hw_frame * card.hw_frame;
        card.silenced = card.mixed;         /* the program's own data after it goes */
    }
    d->level = level;
    d->hwnd = h;
    return DS_OK;
}
static HRESULT WINAPI d_setcoop(void *self, HWND h, DWORD level)
{
    ds_lock();
    HRESULT r = d_setcoop_u(self, h, level);
    ds_unlock();
    return r;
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
    return !g || same(g, &ds_guid_null) || same(g, &DSDEVID_DefaultPlayback) ||
           same(g, &DSDEVID_DefaultVoicePlayback) || same(g, &W98RW_DSDEV);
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
    struct dsdev *d = zalloc(sizeof *d);
    if (d) {
        d->vt = dev_vt;
        d->vtunk = devunk_vt;
        d->ref = 1;
        d->all = 1;
        d->is8 = (u8)is8;
        d->level = DSSCL_NORMAL;
        ds_lock();
        d->next = card.devs;
        card.devs = d;
        ds_unlock();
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
    if (!dst)
        return DSERR_INVALIDPARAM;
    if (src && (same(src, &DSDEVID_DefaultCapture) || same(src, &DSDEVID_DefaultVoiceCapture) ||
                cap_guid_ours(src))) {
        *dst = *cap_device_guid();
        return DS_OK;
    }
    if (!our_guid(src))
        return DSERR_INVALIDPARAM;
    if (src && !same(src, &DSDEVID_DefaultPlayback) && !same(src, &DSDEVID_DefaultVoicePlayback) &&
        !same(src, &W98RW_DSDEV))
        return DSERR_INVALIDPARAM;
    *dst = W98RW_DSDEV;
    return DS_OK;
}

/* ------------------------------------------------------ class factory */

struct factory { const void *const *vt; int kind; };   /* 0, 8: DirectSound; 1, 9: capture; 2: full duplex */

static HRESULT WINAPI f_qi(void *self, REFIID iid, void **out)
{
    if (!out)
        return E_POINTER;
    if (same(iid, &IID_IUnknown_) || same(iid, &IID_IClassFactory_)) {
        *out = self;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI f_addref(void *self) { return 2; }
static ULONG WINAPI f_release(void *self) { return 1; }
static HRESULT WINAPI f_create(void *self, IUnknown *outer, REFIID iid, void **out)
{
    if (!out)
        return DSERR_INVALIDPARAM;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    int kind = ((struct factory *)self)->kind;
    if (kind & 1)
        return cap_new(iid, out, kind == 9);
    if (kind == 2)
        return duplex_new(iid, out);
    struct dsdev *d = new_dev(kind == 8);   /* the program calls Initialize */
    if (!d)
        return E_OUTOFMEMORY;
    HRESULT r = d_qi(d, iid, out);
    d_release(d);
    return r;
}
static HRESULT WINAPI f_lock(void *self, BOOL l) { return S_OK; }
static const void *const fac_vt[] = { f_qi, f_addref, f_release, f_create, f_lock };
static struct factory fac7 = { fac_vt, 0 }, fac8 = { fac_vt, 8 }, facc = { fac_vt, 1 }, facc8 = { fac_vt, 9 },
                      facfd = { fac_vt, 2 };

EXPORT HRESULT WINAPI DllGetClassObject(REFCLSID c, REFIID iid, LPVOID *out)
{
    if (!out)
        return DSERR_INVALIDPARAM;
    *out = NULL;
    if (same(c, &CLSID_DirectSound))
        return f_qi(&fac7, iid, out);
    if (same(c, &CLSID_DirectSound8))
        return f_qi(&fac8, iid, out);
    if (same(c, &CLSID_DirectSoundCapture))
        return f_qi(&facc, iid, out);
    if (same(c, &CLSID_DirectSoundCapture8))
        return f_qi(&facc8, iid, out);
    if (same(c, &CLSID_DirectSoundFullDuplex))
        return f_qi(&facfd, iid, out);
    return CLASS_E_CLASSNOTAVAILABLE;
}

EXPORT HRESULT WINAPI DllCanUnloadNow(void) { return card.devs ? S_FALSE : S_OK; }

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        InitializeCriticalSection(&ds_cs);
    if (why == DLL_PROCESS_DETACH && card.users) {
        mix_run(0);
        snd.close();
        card.users = 0;
    }
    return TRUE;
}
