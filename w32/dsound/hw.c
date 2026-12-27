/* Sound buffers that the card's DirectSound driver mixes itself (hardware
 * buffers): they start at once, where the software mixer's sound waits
 * behind what is mixed ahead. The driver's objects stay in the kernel
 * (kernel/dsound.c); a buffer has the name of its one in hw, and its memory is
 * the driver's. What the driver does not do is ours: the end of a sound, the
 * focus, the primary buffer's volume and the 3D position (as volume and
 * pan). Which buffers become hardware ones is as on Windows 98 SE
 * (docs/directx/dsound.md "Hardware buffers").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "ds.h"
#include "../../common/vendor/drivers.h"

/* the driver's DSDDESC_* */
#define DONTNEEDSECONDARYLOCK 0x10
#define DONTNEEDWRITELEAD 0x20

static struct {
    u8 known;
    u32 needs, min_rate, max_rate;
} drv;

static u32 call(u32 op, u32 name, u32 d, u32 s)
{
    DWORD out[3];
    return snd.buf(op, name, d, s, out);
}

/* a DirectSound driver plays our primary; what never changes of it */
int hw_card(void)
{
    DWORD o[3];
    LPCSTR id = snd.buf && snd.driver && card.users ? snd.driver() : NULL;
    if (!id || strcmp_(id, "dsound"))
        return 0;
    if (!drv.known && !snd.buf(W98RW_DS_CAPS, 0, 0, 0, o)) {
        drv.min_rate = o[1];
        drv.max_rate = o[2];
        if (!snd.buf(W98RW_DS_CAPS, W98RW_DS_CAPS_NEEDS, 0, 0, o)) {
            drv.needs = o[0];
            drv.known = 1;
        }
    }
    return drv.known;
}

/* DSCAPS from dwMinSecondarySampleRate to dwMaxContigFreeHwMemBytes, which
 * are the driver's; 0: it mixes nothing */
int hw_caps(LPDSCAPS c)
{
    DWORD o[3], *to = &c->dwMinSecondarySampleRate;
    if (!hw_card() || snd.buf(W98RW_DS_CAPS, 0, 0, 0, o))
        return 0;
    for (u32 i = 0; i < 18; i += 3)
        if (snd.buf(W98RW_DS_CAPS, i + 1, 0, 0, (DWORD *)(to + i)))
            return 0;
    return c->dwMaxHwMixingAllBuffers != 0;
}

/* a buffer of b's format and flags may be the driver's */
static int hw_fits(const struct dsbuf *b)
{
    return hw_card() && !(b->flags & (DSBCAPS_LOCSOFTWARE | DSBCAPS_CTRLPOSITIONNOTIFY | DSBCAPS_CTRLFX)) &&
           !b->xf_n && !b->isfloat && (b->fmt.wBitsPerSample == 8 || b->fmt.wBitsPerSample == 16) &&
           b->fmt.nChannels <= 2 && b->fmt.nSamplesPerSec >= drv.min_rate && b->fmt.nSamplesPerSec <= drv.max_rate;
}

/* the driver's own state of a new voice, from b's */
static void hw_set_up(struct dsbuf *b)
{
    b->hw_told = 0;                     /* no volume yet */
    if (b->freq != b->fmt.nSamplesPerSec || b->hw != b->data->hw)
        call(W98RW_DS_BUF_RATE, b->hw, b->freq, 0);
}

/* b's data in memory of the driver's, `size` silent bytes */
int hw_new(struct dsbuf *b, u32 size)
{
    DWORD o[3];
    u32 flags = (b->flags & DSBCAPS_STATIC) | DSBCAPS_LOCHARDWARE | DSBCAPS_CTRLFREQUENCY | DSBCAPS_CTRLPAN |
                DSBCAPS_CTRLVOLUME;
    if (!hw_fits(b) || snd.buf(W98RW_DS_BUF_NEW, b->fmt.nSamplesPerSec, size,
                               flags << 16 | (u32)b->fmt.wBitsPerSample << 8 | b->fmt.nChannels, o))
        return 0;
    b->hw = b->data->hw = o[0];
    b->data->mem = (u8 *)o[1];
    hw_set_up(b);
    return 1;
}

/* a duplicate, where the driver has a voice left */
void hw_dup(struct dsbuf *b)
{
    DWORD o[3];
    if (!b->data->hw || snd.buf(W98RW_DS_BUF_DUP, b->data->hw, 0, 0, o))
        return;
    b->hw = o[0];
    hw_set_up(b);
}

/* DSBCAPS_LOCDEFER: its place is chosen at the first Play or AcquireResources */
void hw_acquire(struct dsbuf *b)
{
    struct dsdata *m = b->data;
    u8 *old = m->mem;
    if (b->hw || b->playing || m->ref != 1 || b->nlk || b->lk_lost || !hw_new(b, m->size))
        return;
    if (b->flags & DSBCAPS_CTRL3D)
        buf_3d(b);
    memcpy(m->mem, old, m->size);
    mem_free(old);
    hw_wrote(b, 0, m->size);
    if (b->pos)
        hw_setpos(b);
}

/* The voice goes; the memory with the last buffer that has it. */
void hw_free(struct dsbuf *b)
{
    if (b->hw && b->hw != b->data->hw)
        call(W98RW_DS_BUF_FREE, b->hw, 0, 0);
    else if (b->hw && b->data->ref > 0)
        hw_stop(b);
    b->hw = 0;
}

void hw_free_data(struct dsdata *m)
{
    if (m->hw)
        call(W98RW_DS_BUF_FREE, m->hw, 0, 0);
    else
        mem_free(m->mem);
}

/* the card is closed, and the driver's buffers went with it */
void hw_forget(void)
{
    drv.known = 0;
    for (struct dsdev *d = card.devs; d; d = d->next)
        for (struct dsbuf *b = d->bufs; b; b = b->next)
            if (b->data && b->data->hw) {
                b->data->hw = 0;
                b->data->mem = NULL;    /* its buffers are lost: nothing reads it */
            }
    for (struct dsdev *d = card.devs; d; d = d->next)
        for (struct dsbuf *b = d->bufs; b; b = b->next)
            if (b->hw)
                b->hw = b->playing = 0;
}

/* Where the driver is, in bytes; it also finds the end: a sound that does not
 * loop stops there with its cursor at the size */
void hw_poll(struct dsbuf *b, LPDWORD play, LPDWORD write)
{
    DWORD o[3];
    u32 size = b->data->size, p = b->pos * b->frame, w = p;
    if (b->playing && !snd.buf(W98RW_DS_BUF_POS, b->hw, 0, 0, o)) {
        p = o[0];
        w = o[1];
        if (p >= size && !b->looping) {
            call(W98RW_DS_BUF_STOP, b->hw, 0, 0);
            b->playing = 0;
            b->pos = 0;
            hw_setpos(b);
            p = w = 0;
        } else {
            p %= size;
            b->pos = p / b->frame;
            if (!(drv.needs & DONTNEEDWRITELEAD))
                w += (b->freq + 50) / 100 * b->frame;       /* 10 ms */
            w %= size;
        }
    }
    if (play)
        *play = p;
    if (write)
        *write = w;
}

HRESULT hw_play(struct dsbuf *b, int looping)
{
    hw_poll(b, NULL, NULL);
    if (b->playing && b->looping == looping)
        return DS_OK;
    hw_volume(b);
    u32 e = call(W98RW_DS_BUF_PLAY, b->hw, looping, 0);
    if (e && b->playing) {              /* YDSXG.VXD changes it only from a stop */
        call(W98RW_DS_BUF_STOP, b->hw, 0, 0);
        e = call(W98RW_DS_BUF_PLAY, b->hw, looping, 0);
    }
    b->looping = (u8)looping;
    b->playing = !e;
    return !e ? DS_OK : (HRESULT)e < 0 ? (HRESULT)e : DSERR_GENERIC;
}

void hw_stop(struct dsbuf *b)
{
    hw_poll(b, NULL, NULL);
    if (!b->playing)
        return;
    call(W98RW_DS_BUF_STOP, b->hw, 0, 0);
    hw_poll(b, NULL, NULL);             /* where it stopped, or that it had ended */
    b->playing = 0;
}

void hw_setpos(struct dsbuf *b) { call(W98RW_DS_BUF_SETPOS, b->hw, b->pos * b->frame, 0); }

HRESULT hw_setfreq(struct dsbuf *b, u32 hz)
{
    u32 e = call(W98RW_DS_BUF_RATE, b->hw, hz, 0);
    return !e ? DS_OK : (HRESULT)e < 0 ? (HRESULT)e : DSERR_GENERIC;
}

/* the program wrote n bytes from off, round the end */
void hw_wrote(struct dsbuf *b, u32 off, u32 n)
{
    if (!(drv.needs & DONTNEEDSECONDARYLOCK) && n)
        call(W98RW_DS_BUF_WROTE, b->data->hw, off, n < b->data->size ? n : b->data->size);
}

/* The volume as the driver takes it, when it is another one than before: that
 * of each side, FFFFh being all of it, and the same as volume and pan in
 * hundredths of a dB. */
void hw_volume(struct dsbuf *b)
{
    s32 l = 0, r = 0;
    LONG vol = DSBVOLUME_MIN, pan = 0, all = snd.share->volume;
    b->hw_heard = (u8)buf_heard(b);
    b->hw_all = all;
    if (b->hw_heard) {
        buf_gains(b, &l, &r);
        l = l * db_gain(all) >> 15;
        r = r * db_gain(all) >> 15;
        vol = b->vol + all;
        pan = b->pan;
        if (b->flags & DSBCAPS_CTRL3D) {
            vol = gain_db(l > r ? l : r);
            pan = gain_db(r) - gain_db(l);
        }
        if (vol < DSBVOLUME_MIN)
            vol = DSBVOLUME_MIN;
    }
    u32 sides = (u32)(l < 32768 ? l * 2 : 0xFFFF) | (u32)(r < 32768 ? r * 2 : 0xFFFF) << 16;
    u32 db = (u16)vol | (u32)pan << 16;
    if (b->hw_told && sides == b->hw_sides && db == b->hw_db)
        return;
    b->hw_told = 1;
    b->hw_sides = sides;
    b->hw_db = db;
    call(W98RW_DS_BUF_VOLUME, b->hw, sides, db);
}
