/* DirectSound objects: IDirectSound(8), sound buffers (primary and
 * secondary, IDirectSoundBuffer8), IDirectSound3DBuffer and
 * IDirectSound3DListener, IDirectSoundNotify; DirectSoundCreate(8),
 * enumeration and the COM classes.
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
/* 1 for 32-bit float samples (a format fmt_check took) */
static int fmt_float(const WAVEFORMATEX *f)
{
    return f->wFormatTag == WAVE_FORMAT_FLOAT_ ||
           (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && same_guid(&((const DSWAVEFMTX *)f)->SubFormat, &SUBTYPE_FLOAT));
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
        int fl = same_guid(&x->SubFormat, &SUBTYPE_FLOAT);
        if (f->cbSize < sizeof(DSWAVEFMTX) - sizeof(WAVEFORMATEX) || (!fl && !same_guid(&x->SubFormat, &SUBTYPE_PCM)) ||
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
    card.ring = NULL;
}

/* ===================================================== sound buffers */

#define BUF(p) ((struct dsbuf *)(p))
#define BUF3D(p) OBJ(struct dsbuf, vt3d, p)
#define BUFNOT(p) OBJ(struct dsbuf, vtnot, p)
#define BUFKS(p) OBJ(struct dsbuf, vtks, p)

extern const void *const buf_vt[], *const b3d_vt[], *const lis_vt[], *const not_vt[], *const ks_vt[];
static void dev_release_check(struct dsdev *d);

static HRESULT WINAPI b_qi(void *self, REFIID iid, void **out)
{
    struct dsbuf *b = BUF(self);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (is_unknown(iid) || same_guid(iid, &IID_IDirectSoundBuffer) ||
        (same_guid(iid, &IID_IDirectSoundBuffer8) && !b->primary && b->dev->is8))
        *out = &b->vt;
    else if (same_guid(iid, &IID_IDirectSound3DBuffer) && !b->primary && (b->flags & DSBCAPS_CTRL3D))
        *out = &b->vt3d;
    else if (same_guid(iid, &IID_IDirectSound3DListener) && b->primary && (b->flags & DSBCAPS_CTRL3D))
        *out = &b->vt3d;
    else if (same_guid(iid, &IID_IDirectSoundNotify) && !b->primary && (b->flags & DSBCAPS_CTRLPOSITIONNOTIFY))
        *out = &b->vtnot;
    else if (same_guid(iid, &IID_IKsPropertySet) && (!b->primary || (b->flags & DSBCAPS_CTRL3D)))   /* the listener too */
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
        mem_free(b->data->mem);
        mem_free(b->data);
    }
    mem_free(b);
    dev_release_check(d);
}

/* One interface's count down by one (each interface of a buffer counts
 * its own references, as in DirectSound 8); the buffer goes when all are
 * at 0. */
static ULONG drop(struct dsbuf *b, LONG *c)
{
    LOCKED;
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

/* the card is gone, or the foreground of a program that writes the primary,
 * or another program wrote it */
static int primary_lost(struct dsdev *d)
{
    mix_update();                       /* looks at the foreground */
    return !d->open || d->lost || (d->primary && d->primary->lost) || !snd.share->open;
}

/* A sound buffer is lost when a program gets the primary buffer to write,
 * this one or another, and when such a program comes to the front again */
static int buf_lost(struct dsbuf *b)
{
    mix_update();
    return !b->dev->open || b->lost;
}

static HRESULT WINAPI b_getpos(void *self, LPDWORD play, LPDWORD write)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    struct dsdev *d = b->dev;
    if (b->primary) {
        if (primary_lost(d))
            return DSERR_BUFFERLOST;
        u32 p = snd.heard(), w = snd.played();
        if (play)
            *play = p % card.ring_size;
        if (write)
            *write = (d->level == DSSCL_WRITEPRIMARY ? w + card.guard : card.mixed) % card.ring_size;
        return DS_OK;
    }
    if (buf_lost(b))
        return DSERR_BUFFERLOST;
    if (play)
        *play = buf_play_cursor(b) * b->frame;
    if (write)
        *write = (b->playing && !b->ending ? b->pos : buf_play_cursor(b)) * b->frame;
    return DS_OK;
}

/* GetFormat: src (n bytes) into the program's f of `size` bytes */
HRESULT format_out(const WAVEFORMATEX *src, DWORD n, LPWAVEFORMATEX f, DWORD size, LPDWORD written)
{
    if ((!f && !written) || (f && size < 16))
        return DSERR_INVALIDPARAM;
    if (f) {
        n = size < n ? size : n;
        memcpy(f, src, n);
    }
    if (written)
        *written = n;
    return DS_OK;
}

static HRESULT WINAPI b_getformat(void *self, LPWAVEFORMATEX f, DWORD size, LPDWORD written)
{
    struct dsbuf *b = BUF(self);
    if (!b->primary)
        return b->xf_n ? format_out(&b->xf.Format, b->xf_n, f, size, written)
                       : format_out(&b->fmt, sizeof b->fmt, f, size, written);
    if (card.afmt_n && b->dev->level != DSSCL_WRITEPRIMARY)
        return format_out(&card.afmt.Format, card.afmt_n, f, size, written);
    return format_out(b->dev->level == DSSCL_WRITEPRIMARY ? &card.pfmt : &card.want, sizeof card.pfmt, f, size, written);
}

/* a control's value, for a buffer made with it */
#define GETCTL(fn, T, cap, value) \
    static HRESULT WINAPI fn(void *self, T *v) \
    { \
        struct dsbuf *b = BUF(self); \
        if (!v) \
            return DSERR_INVALIDPARAM; \
        if (!(b->flags & (cap))) \
            return DSERR_CONTROLUNAVAIL; \
        *v = (value); \
        return DS_OK; \
    }
GETCTL(b_getvolume, LONG, DSBCAPS_CTRLVOLUME, b->primary ? snd.share->volume : b->vol)
GETCTL(b_getpan, LONG, DSBCAPS_CTRLPAN, b->pan)
GETCTL(b_getfreq, DWORD, DSBCAPS_CTRLFREQUENCY, b->primary ? card.want.nSamplesPerSec : b->freq)

static HRESULT WINAPI b_getstatus(void *self, LPDWORD s)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    if (!s)
        return DSERR_INVALIDPARAM;
    mix_update();
    *s = 0;
    if (b->primary) {
        /* playing while a program asked for it (any, it is one buffer for
         * all of them) or a sound buffer plays */
        int on = b->pplay;
        for (u32 i = 0; i < snd.share->nobjs && !on; i++)
            on = snd.share->objs[i].playing != 0;
        for (struct dsbuf *o = b->dev->bufs; o && !on; o = o->next)
            on = !o->primary && o->playing;
        if (on)
            *s = DSBSTATUS_PLAYING | DSBSTATUS_LOOPING;
    } else if (b->playing)
        *s = DSBSTATUS_PLAYING | (b->looping ? DSBSTATUS_LOOPING : 0);
    if (!b->primary && (b->flags & DSBCAPS_LOCDEFER) && b->acquired)
        *s |= DSBSTATUS_LOCSOFTWARE;    /* where it plays, once it has its resources */
    if (!b->dev->open || b->lost || (b->primary && b->dev->lost))
        *s = b->primary || b->lost ? DSBSTATUS_BUFFERLOST : *s | DSBSTATUS_BUFFERLOST;
    return DS_OK;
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
static int lock_take(struct dsbuf *b, const void *p)
{
    u32 off = (u32)((const u8 *)p - b->data->mem);
    for (u32 i = 0; i < b->nlk; i++)
        if (b->lk_off[i] == off) {
            b->lk_off[i] = b->lk_off[--b->nlk];
            b->lk_n[i] = b->lk_n[b->nlk];
            return 1;
        }
    return b->lk_lost;
}

static HRESULT WINAPI b_lock(void *self, DWORD off, DWORD n, LPVOID *p1, LPDWORD n1, LPVOID *p2, LPDWORD n2, DWORD flags)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    struct dsdev *d = b->dev;
    u8 *mem;
    u32 size;
    if (!p1 || !n1) {
        if (p1)
            *p1 = NULL;
        return DSERR_INVALIDPARAM;
    }
    if (b->primary) {
        if (d->level != DSSCL_WRITEPRIMARY)
            return DSERR_PRIOLEVELNEEDED;
        if (primary_lost(d))
            return DSERR_BUFFERLOST;
        mem = card.ring;
        size = card.ring_size;
    } else if (buf_lost(b)) {
        *p1 = NULL;
        *n1 = 0;
        return DSERR_BUFFERLOST;
    } else {
        mem = b->data->mem;
        size = b->data->size;
    }
    if (flags & DSBLOCK_FROMWRITECURSOR)
        b_getpos(self, NULL, &off);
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
    if (b->primary && snd.lock)
        snd.lock(off, n);               /* b_unlock ends it */
    u32 a = n < size - off ? n : size - off, rest = n - a;     /* rest: from the buffer's start */
    *p1 = mem + off;
    *n1 = a;
    lock_add(b, off, a);
    if (p2)
        *p2 = rest ? mem : NULL;
    if (n2)
        *n2 = rest;
    if (rest)
        lock_add(b, 0, rest);
    return DS_OK;
}

/* Play and Stop of a primary buffer, for the other processes too */
void primary_plays(struct dsbuf *b, int on)
{
    b->pplay = (u8)on;
    if (b->dev->slot)
        b->dev->slot->playing = (DWORD)on;
}

static HRESULT WINAPI b_play(void *self, DWORD r1, DWORD prio, DWORD flags)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    struct dsdev *d = b->dev;
    if (!d->open || (b->primary && primary_lost(d)))
        return DSERR_BUFFERLOST;
    if (b->primary) {
        if (!(flags & DSBPLAY_LOOPING))
            return DSERR_INVALIDPARAM;
        primary_plays(b, 1);
        if (d->level == DSSCL_WRITEPRIMARY)
            snd.pause(FALSE);
        return DS_OK;
    }
    if (!d->level)
        return DSERR_PRIOLEVELNEEDED;
    if (buf_lost(b))
        return DSERR_BUFFERLOST;
    if (d->level == DSSCL_WRITEPRIMARY)
        return DSERR_INVALIDCALL;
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

static HRESULT WINAPI b_setpos(void *self, DWORD pos)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    if (b->primary)
        return DSERR_INVALIDCALL;
    if (pos >= b->data->size)
        return DSERR_INVALIDPARAM;
    if (buf_lost(b))
        return DSERR_BUFFERLOST;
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

static HRESULT WINAPI b_setformat(void *self, LPCWAVEFORMATEX f)
{
    LOCKED;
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
    card.want = n;
    card.wants = 1;
    mix_update();                       /* the program in front leads */
    if (snd.share->leader != card.pid || !snd.share->open || !memcmp(&n, &card.pfmt, sizeof n))
        return DS_OK;                   /* the card gets it when this program is in front */
    if (snd.share->foreign && d->level != DSSCL_WRITEPRIMARY)
        return DS_OK;
    MMRESULT r = mix_open(&n, 1);
    if (r == MMSYSERR_ALLOCATED)        /* soon: the driver is another process's */
        return DS_OK;
    if (r) {                            /* the objects lose the card (DSERR_BUFFERLOST) */
        for (struct dsdev *x = card.devs; x; x = x->next)
            x->open = 0;
        card.users = 0;
        mix_run(0);
        snd.close();
        card.ring = NULL;
        return r == MMSYSERR_ALLOCATED ? DSERR_ALLOCATED : DSERR_NODRIVER;
    }
    card.want = card.pfmt;
    if (d->level == DSSCL_WRITEPRIMARY && !d->lost)
        snd.share->foreign = 1;         /* the program goes on writing the ring */
    if (plain && memcmp(&n, &card.pfmt, sizeof n))
        card.afmt_n = 0;                /* the card stayed in a format of its own */
    return DS_OK;
}

static HRESULT WINAPI b_setvolume(void *self, LONG v)
{
    struct dsbuf *b = BUF(self);
    if (!(b->flags & DSBCAPS_CTRLVOLUME))
        return DSERR_CONTROLUNAVAIL;
    if (v > DSBVOLUME_MAX || v < DSBVOLUME_MIN)
        return DSERR_INVALIDPARAM;
    if (b->primary)
        snd.share->volume = v;          /* one volume for all, as the sound card's mixer has */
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

static HRESULT WINAPI b_setfreq(void *self, DWORD v)
{
    LOCKED;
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

static HRESULT WINAPI b_stop(void *self)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    if (b->primary) {
        if (primary_lost(b->dev))
            return DSERR_BUFFERLOST;
        primary_plays(b, 0);
        if (b->dev->level == DSSCL_WRITEPRIMARY)
            snd.pause(TRUE);
        return DS_OK;
    }
    if (buf_lost(b))
        return DSERR_BUFFERLOST;
    if (b->playing) {
        u32 p = buf_play_cursor(b);
        b->pos = b->ending ? 0 : p;
        b->frac = 0;
        b->playing = b->ending = 0;
        buf_signal_stop(b);
    }
    return DS_OK;
}

/* Unlock: each pointer given must start a locked piece; the first that
 * does not ends the call with DSERR_INVALIDPARAM */
static HRESULT WINAPI b_unlock(void *self, LPVOID p1, DWORD n1, LPVOID p2, DWORD n2)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    if (b->primary) {
        if (snd.unlock && b->dev->open && b->dev->level == DSSCL_WRITEPRIMARY)
            snd.unlock();
        return DS_OK;
    }
    return (p1 && !lock_take(b, p1)) || (p2 && !lock_take(b, p2)) ? DSERR_INVALIDPARAM : DS_OK;
}
/* The program writes the ring from now on. What was mixed ahead goes, or it
 * would be heard once every round until the program has written over it. */
static void ring_program(void)
{
    snd.share->foreign = 1;
    snd.take();
    snd.share->foreign = 1;
}

/* a primary lost with the foreground comes back only with it, a sound
 * buffer when no program that writes the primary is in front */
static HRESULT WINAPI b_restore(void *self)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    struct dsdev *d = b->dev;
    if (!b->primary) {
        if (buf_lost(b) && (!d->open || ring_writer()))
            return DSERR_BUFFERLOST;
        b->lost = 0;
        return DS_OK;
    }
    if (b->lost && !ring_writer())
        b->lost = 0;
    if (!d->lost)
        return b->lost ? DSERR_BUFFERLOST : DS_OK;
    if (!focus_has(d))
        return DSERR_BUFFERLOST;
    d->lost = 0;
    ring_program();
    mix_update();
    return DS_OK;
}
static HRESULT WINAPI b_setfx(void *self, DWORD n, LPDSEFFECTDESC d, LPDWORD r)
{
    LOCKED;
    return fx_set(BUF(self), n, d, r);
}
static HRESULT WINAPI b_acquire(void *self, DWORD f, DWORD n, LPDWORD r)
{
    LOCKED;
    return fx_acquire(BUF(self), f, n, r);
}
static HRESULT WINAPI b_getobj(void *self, REFGUID g, DWORD i, REFGUID iid, LPVOID *o)
{
    LOCKED;
    return fx_getobj(BUF(self), g, i, iid, o);
}

const void *const buf_vt[] = {
    b_qi, b_addref, b_release, b_getcaps, b_getpos, b_getformat, b_getvolume, b_getpan, b_getfreq,
    b_getstatus, b_initialize, b_lock, b_play, b_setpos, b_setformat, b_setvolume, b_setpan,
    b_setfreq, b_stop, b_unlock, b_restore, b_setfx, b_acquire, b_getobj,
};

/* IUnknown of a buffer's other interfaces: the k-th count of iref */
#define BUF_UNKNOWN(pre, OF, k) \
    static HRESULT WINAPI pre##_qi(void *self, REFIID iid, void **out) { return b_qi(OF(self), iid, out); } \
    static ULONG WINAPI pre##_addref(void *self) { return (ULONG)InterlockedIncrement(&OF(self)->iref[k]); } \
    static ULONG WINAPI pre##_release(void *self) { return drop(OF(self), &OF(self)->iref[k]); }
BUF_UNKNOWN(t, BUF3D, 0)
BUF_UNKNOWN(n, BUFNOT, 1)
BUF_UNKNOWN(k, BUFKS, 2)

/* ----------------------------------------------------- IDirectSoundNotify */


/* a program's notification positions, for a buffer of `size` bytes */
int notify_ok(DWORD n, LPCDSBPOSITIONNOTIFY p, u32 size)
{
    if (n > MAX_NOTIFY || (n && !p))
        return 0;
    for (DWORD i = 0; i < n; i++)
        if (p[i].dwOffset != (DWORD)DSBPN_OFFSETSTOP && p[i].dwOffset >= size)
            return 0;
    return 1;
}

static HRESULT WINAPI n_set(void *self, DWORD n, LPCDSBPOSITIONNOTIFY p)
{
    LOCKED;
    struct dsbuf *b = BUFNOT(self);
    if (!notify_ok(n, p, b->data->size))
        return DSERR_INVALIDPARAM;
    if (b->playing)
        return DSERR_INVALIDCALL;
    memcpy(b->notify, p, n * sizeof *p);
    b->nnotify = n;
    return DS_OK;
}

const void *const not_vt[] = { n_qi, n_addref, n_release, n_set };

/* ------------------------------------------------------ IKsPropertySet */

/* No driver property sets (EAX, I3DL2, ...): a program asks and goes on
 * without them, as on a card whose driver has none. */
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

/* A setting is heard at once with DS3D_IMMEDIATE. With DS3D_DEFERRED it
 * waits in the second copy, and the getters go on giving the old one. It
 * waits until CommitDeferredSettings even if the same setting is made at
 * once in between (Windows 98 SE). */
#define B3 (&BUF3D(self)->p3d)
#define APPLY_OK(a) ((a) == DS3D_IMMEDIATE || (a) == DS3D_DEFERRED)
/* a buffer's setting: `field = value` in the copy that `a` names */
#define SET3(a, bit, assign) \
    do { \
        LOCKED; \
        struct dsbuf *b_ = BUF3D(self); \
        DS3DBUFFER *p_ = (a) == DS3D_DEFERRED ? &b_->d3d : &b_->p3d; \
        assign; \
        if ((a) == DS3D_DEFERRED) \
            b_->dset |= (bit); \
        else \
            buf_3d(b_); \
        return DS_OK; \
    } while (0)
/* a method that gives one value; one that takes one, or a vector */
#define GET(fn, T, value) \
    static HRESULT WINAPI fn(void *self, T *v) { if (!v) return DSERR_INVALIDPARAM; *v = (value); return DS_OK; }
#define SETVAL(fn, T, ok, set, bit, field) \
    static HRESULT WINAPI fn(void *self, T v, DWORD a) \
    { \
        if (!(ok) || !APPLY_OK(a)) \
            return DSERR_INVALIDPARAM; \
        set(a, bit, p_->field = v); \
    }
#define SETVEC(fn, set, bit, field) \
    static HRESULT WINAPI fn(void *self, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a) \
    { \
        if (!APPLY_OK(a)) \
            return DSERR_INVALIDPARAM; \
        set(a, bit, set_vec(&p_->field, x, y, z)); \
    }
static void set_vec(D3DVECTOR *v, D3DVALUE x, D3DVALUE y, D3DVALUE z) { v->x = x; v->y = y; v->z = z; }

/* the settings that waited are heard from now on */
static void commit_buf(struct dsbuf *b)
{
    const DS3DBUFFER *n = &b->d3d;
    DS3DBUFFER *p = &b->p3d;
    u32 set = b->dset;
    if (set & D3_CONE) {
        p->dwInsideConeAngle = n->dwInsideConeAngle;
        p->dwOutsideConeAngle = n->dwOutsideConeAngle;
    }
    if (set & D3_CONEOR)
        p->vConeOrientation = n->vConeOrientation;
    if (set & D3_CONEVOL)
        p->lConeOutsideVolume = n->lConeOutsideVolume;
    if (set & D3_MAX)
        p->flMaxDistance = n->flMaxDistance;
    if (set & D3_MIN)
        p->flMinDistance = n->flMinDistance;
    if (set & D3_MODE)
        p->dwMode = n->dwMode;
    if (set & D3_POS)
        p->vPosition = n->vPosition;
    if (set & D3_VEL)
        p->vVelocity = n->vVelocity;
    b->dset = 0;
}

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
GET(t_getconeor, D3DVECTOR, B3->vConeOrientation)
GET(t_getconevol, LONG, B3->lConeOutsideVolume)
GET(t_getmax, D3DVALUE, B3->flMaxDistance)
GET(t_getmin, D3DVALUE, B3->flMinDistance)
GET(t_getmode, DWORD, B3->dwMode)
GET(t_getpos, D3DVECTOR, B3->vPosition)
GET(t_getvel, D3DVECTOR, B3->vVelocity)
static HRESULT WINAPI t_setall(void *self, LPCDS3DBUFFER p, DWORD a)
{
    if (!p || p->dwSize < sizeof *p || !APPLY_OK(a))
        return DSERR_INVALIDPARAM;
    SET3(a, D3_ALL, (*p_ = *p, p_->dwSize = sizeof *p));
}
static HRESULT WINAPI t_setcone(void *self, DWORD i, DWORD o, DWORD a)
{
    if (i > 360 || o > 360 || !APPLY_OK(a))
        return DSERR_INVALIDPARAM;
    SET3(a, D3_CONE, (p_->dwInsideConeAngle = i, p_->dwOutsideConeAngle = o));
}
SETVEC(t_setconeor, SET3, D3_CONEOR, vConeOrientation)
SETVAL(t_setconevol, LONG, v <= 0 && v >= DSBVOLUME_MIN, SET3, D3_CONEVOL, lConeOutsideVolume)
SETVAL(t_setmax, D3DVALUE, !(v <= 0), SET3, D3_MAX, flMaxDistance)
SETVAL(t_setmin, D3DVALUE, !(v <= 0), SET3, D3_MIN, flMinDistance)
SETVAL(t_setmode, DWORD, v <= DS3DMODE_DISABLE, SET3, D3_MODE, dwMode)
SETVEC(t_setpos, SET3, D3_POS, vPosition)
SETVEC(t_setvel, SET3, D3_VEL, vVelocity)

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
/* a listener's setting, as SET3 */
#define SETL(a, bit, assign) \
    do { \
        LOCKED; \
        struct dsdev *d_ = BUF3D(self)->dev; \
        DS3DLISTENER *p_ = (a) == DS3D_DEFERRED ? &d_->dlis : &d_->lis; \
        assign; \
        if ((a) == DS3D_DEFERRED) \
            d_->dset |= (bit); \
        else \
            relisten(d_); \
        return DS_OK; \
    } while (0)
static HRESULT WINAPI l_getall(void *self, LPDS3DLISTENER p)
{
    if (!p || p->dwSize < sizeof *p)
        return DSERR_INVALIDPARAM;
    *p = *LIS;
    return DS_OK;
}
GET(l_getdist, D3DVALUE, LIS->flDistanceFactor)
GET(l_getdop, D3DVALUE, LIS->flDopplerFactor)
static HRESULT WINAPI l_getor(void *self, LPD3DVECTOR f, LPD3DVECTOR t)
{
    if (!f || !t)
        return DSERR_INVALIDPARAM;
    *f = LIS->vOrientFront;
    *t = LIS->vOrientTop;
    return DS_OK;
}
GET(l_getpos, D3DVECTOR, LIS->vPosition)
GET(l_getroll, D3DVALUE, LIS->flRolloffFactor)
GET(l_getvel, D3DVECTOR, LIS->vVelocity)
static HRESULT WINAPI l_setall(void *self, LPCDS3DLISTENER p, DWORD a)
{
    if (!p || p->dwSize < sizeof *p || !APPLY_OK(a))
        return DSERR_INVALIDPARAM;
    SETL(a, DL_ALL, (*p_ = *p, p_->dwSize = sizeof *p));
}
SETVAL(l_setdist, D3DVALUE, !(v <= 0), SETL, DL_DIST, flDistanceFactor)
SETVAL(l_setdop, D3DVALUE, !(v < 0 || v > 10), SETL, DL_DOP, flDopplerFactor)
/* The front and top vectors must be numbers, not zero and not parallel. */
static HRESULT WINAPI l_setor(void *self, D3DVALUE xf, D3DVALUE yf, D3DVALUE zf, D3DVALUE xt, D3DVALUE yt, D3DVALUE zt, DWORD a)
{
    if (xf != xf || yf != yf || zf != zf || xt != xt || yt != yt || zt != zt || !APPLY_OK(a))
        return DSERR_INVALIDPARAM;
    D3DVALUE cx = yf * zt - zf * yt, cy = zf * xt - xf * zt, cz = xf * yt - yf * xt;
    if (cx == 0 && cy == 0 && cz == 0)  /* a zero vector also gives a zero cross product */
        return DSERR_INVALIDPARAM;
    SETL(a, DL_OR, (set_vec(&p_->vOrientFront, xf, yf, zf), set_vec(&p_->vOrientTop, xt, yt, zt)));
}
SETVEC(l_setpos, SETL, DL_POS, vPosition)
SETVAL(l_setroll, D3DVALUE, !(v < 0 || v > 10), SETL, DL_ROLL, flRolloffFactor)
SETVEC(l_setvel, SETL, DL_VEL, vVelocity)

/* what waits on the listener and on every buffer of its object, at one time */
static HRESULT WINAPI l_commit(void *self)
{
    LOCKED;
    struct dsdev *d = BUF3D(self)->dev;
    const DS3DLISTENER *n = &d->dlis;
    DS3DLISTENER *p = &d->lis;
    u32 set = d->dset;
    if (set & DL_DIST)
        p->flDistanceFactor = n->flDistanceFactor;
    if (set & DL_DOP)
        p->flDopplerFactor = n->flDopplerFactor;
    if (set & DL_OR) {
        p->vOrientFront = n->vOrientFront;
        p->vOrientTop = n->vOrientTop;
    }
    if (set & DL_POS)
        p->vPosition = n->vPosition;
    if (set & DL_ROLL)
        p->flRolloffFactor = n->flRolloffFactor;
    if (set & DL_VEL)
        p->vVelocity = n->vVelocity;
    d->dset = 0;
    for (struct dsbuf *b = d->bufs; b; b = b->next) {
        u32 waits = b->dset;
        commit_buf(b);
        if (!b->primary && (b->flags & DSBCAPS_CTRL3D) && (set || waits))
            buf_3d(b);
    }
    return DS_OK;
}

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

static void dev_release_check(struct dsdev *d)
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

static struct dsbuf *new_buf(struct dsdev *d, DWORD flags)
{
    struct dsbuf *b = mem_alloc(sizeof *b);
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
    b->lost = !(flags & DSBCAPS_PRIMARYBUFFER) && ring_writer();
    b->next = d->bufs;
    d->bufs = b;
    return b;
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
    b->data = mem_alloc(sizeof *b->data);
    u32 frame = f->nBlockAlign, size = (desc->dwBufferBytes + frame - 1) / frame * frame;    /* rounded up, as DirectSound does */
    if (!size)
        size = frame;
    if (b->data)
        b->data->mem = mem_alloc(size);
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
