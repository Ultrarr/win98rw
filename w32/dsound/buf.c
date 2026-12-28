/* Sound buffers: the primary and the secondary ones (IDirectSoundBuffer8),
 * their IDirectSoundNotify and IKsPropertySet. The 3D interfaces are in
 * ds3d.c, the effects in fx.c.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"



HRESULT WINAPI b_qi(void *self, REFIID iid, void **out)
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

void free_buf(struct dsbuf *b)
{
    struct dsdev *d = b->dev;
    unlink_buf(b);
    fx_release(b);
    if (b->data) {
        hw_free(b);
        if (--b->data->ref <= 0) {
            hw_free_data(b->data);
            mem_free(b->data);
        }
    }
    mem_free(b);
    dev_release_check(d);
}

/* One interface's count down by one (each interface of a buffer counts
 * its own references, as in DirectSound 8); the buffer goes when all are
 * at 0. */
ULONG count_drop(struct dsbuf *b, LONG *c)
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
static ULONG WINAPI b_release(void *self) { return count_drop(BUF(self), &BUF(self)->ref); }

/* DSBCAPS_LOCDEFER before its first Play or AcquireResources */
static int hw_waits(const struct dsbuf *b) { return (b->flags & DSBCAPS_LOCDEFER) && !b->acquired; }

static HRESULT WINAPI b_getcaps(void *self, LPDSBCAPS c)
{
    struct dsbuf *b = BUF(self);
    if (!c || c->dwSize < sizeof *c)
        return DSERR_INVALIDPARAM;
    c->dwFlags = b->flags;
    if (!b->primary)                    /* none while the place is not chosen yet */
        c->dwFlags |= b->hw ? DSBCAPS_LOCHARDWARE : hw_waits(b) ? 0 : DSBCAPS_LOCSOFTWARE;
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
    if (b->hw)
        mix_watch();
    else
        mix_look();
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
        u32 p = card.heard, w = snd.share->played;
        if (play)
            *play = p % card.ring_size;
        if (write)
            *write = (d->level == DSSCL_WRITEPRIMARY ? w + card.guard : card.mixed) % card.ring_size;
        return DS_OK;
    }
    if (buf_lost(b))
        return DSERR_BUFFERLOST;
    if (b->hw) {
        hw_poll(b, play, write);
        return DS_OK;
    }
    if (play)
        *play = buf_play_cursor(b) * b->frame;
    if (write)
        *write = (b->playing && !b->ending ? b->pos : buf_play_cursor(b)) * b->frame;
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
    if (b->hw) {
        mix_watch();
        if (b->hw)
            hw_poll(b, NULL, NULL);
    } else {
        mix_look();
    }
    *s = 0;
    if (b->primary) {
        /* playing while a program asked for it (any, it is one buffer for
         * all of them) or a sound buffer plays */
        int on = b->pplay;
        for (u32 i = 0; i < snd.share->nobjs && !on; i++)
            on = snd.share->objs[i].playing != 0;
        for (struct dsbuf *o = b->dev->bufs; o && !on; o = o->next)
            if (!o->primary) {
                if (o->hw)
                    hw_poll(o, NULL, NULL);     /* it may have ended */
                on = o->playing;
            }
        if (on)
            *s = DSBSTATUS_PLAYING | DSBSTATUS_LOOPING;
    } else if (b->playing)
        *s = DSBSTATUS_PLAYING | (b->looping ? DSBSTATUS_LOOPING : 0);
    if (!b->primary && (b->flags & DSBCAPS_LOCDEFER) && b->acquired)
        *s |= b->hw ? DSBSTATUS_LOCHARDWARE : DSBSTATUS_LOCSOFTWARE;    /* where it plays, once it has its resources */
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
    if (hw_waits(b) && !(flags & DSBPLAY_LOCSOFTWARE))
        hw_acquire(b);
    if (b->hw) {
        b->acquired = 1;
        if (b->flags & DSBCAPS_CTRL3D)
            buf_3d(b);
        return hw_play(b, (flags & DSBPLAY_LOOPING) != 0);
    }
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
    if (b->hw)
        hw_setpos(b);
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
        hw_forget();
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
    LOCKED;
    struct dsbuf *b = BUF(self);
    if (!(b->flags & DSBCAPS_CTRLVOLUME))
        return DSERR_CONTROLUNAVAIL;
    if (v > DSBVOLUME_MAX || v < DSBVOLUME_MIN)
        return DSERR_INVALIDPARAM;
    if (b->primary)
        snd.share->volume = v;          /* one volume for all, as the sound card's mixer has */
    else
        b->vol = v;
    if (b->hw && b->playing)
        hw_volume(b);
    return DS_OK;
}

static HRESULT WINAPI b_setpan(void *self, LONG v)
{
    LOCKED;
    struct dsbuf *b = BUF(self);
    if (!(b->flags & DSBCAPS_CTRLPAN))
        return DSERR_CONTROLUNAVAIL;
    if (v > DSBPAN_RIGHT || v < DSBPAN_LEFT)
        return DSERR_INVALIDPARAM;
    b->pan = v;
    if (b->hw && b->playing)
        hw_volume(b);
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
    if (b->hw) {
        HRESULT e = hw_setfreq(b, v);
        if (e != DS_OK)
            return e;
    }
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
    if (b->hw) {
        hw_stop(b);
    } else if (b->playing) {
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
    if ((p1 && !lock_take(b, p1)) || (p2 && !lock_take(b, p2)))
        return DSERR_INVALIDPARAM;
    if (b->hw) {
        if (p1)
            hw_wrote(b, (u32)((const u8 *)p1 - b->data->mem), n1);
        if (p2)
            hw_wrote(b, 0, n2);
    }
    return DS_OK;
}
/* The program writes the ring from now on. What was mixed ahead goes, or it
 * would be heard once every round until the program has written over it. */
void ring_program(void)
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

static const void *const buf_vt[] = {
    b_qi, b_addref, b_release, b_getcaps, b_getpos, b_getformat, b_getvolume, b_getpan, b_getfreq,
    b_getstatus, b_initialize, b_lock, b_play, b_setpos, b_setformat, b_setvolume, b_setpan,
    b_setfreq, b_stop, b_unlock, b_restore, b_setfx, b_acquire, b_getobj,
};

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

static const void *const not_vt[] = { n_qi, n_addref, n_release, n_set };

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
static const void *const ks_vt[] = { k_qi, k_addref, k_release, k_get, k_set, k_query };

/* ---------------------------------------------------------- a new buffer */

struct dsbuf *new_buf(struct dsdev *d, DWORD flags)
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
