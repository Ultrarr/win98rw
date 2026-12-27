/* waveIn on the card's recording ring (card.c, the drivers' rec_*).
 *
 * One stream at a time. The chip records into its own ring in DOS memory
 * from waveInStart on; the pump (as for waveOut: KERNEL32's idle hook and
 * our calls) copies what it wrote into the program's headers, converting
 * the format when the card records another one (8 to 16 bits, stereo to
 * mono, the rate by linear interpolation), and returns each header once
 * it is full (WHDR_DONE, WIM_DATA). Data that comes while no header is
 * queued is lost, as on Windows. A chip that cannot play and record at
 * once (card.drv->duplex 0) is recorded only while nothing plays: then
 * waveInOpen gets MMSYSERR_ALLOCATED, and waveOutOpen while we record.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../lib/ahead.h"

#define WIN_MAGIC 0x4E494957u           /* "WIIN" */

static struct wave *open_i;

static struct wave *wi(HWAVEIN h)
{
    struct wave *w = (struct wave *)h;
    if (!w || w != open_i || w->magic != WIN_MAGIC)
        return NULL;
    return w;
}

int wavein_busy(void) { return open_i && open_i->pid == me() && open_i->running; }

/* ------------------------------------------------------------ copying */

static void put(struct wave *w, u8 **dst, int a, int b)
{
    if (w->app.ch == 1)
        a = (a + b) / 2;
    for (u32 c = 0; c < w->app.ch; c++) {
        int v = c ? b : a;
        if (w->app.bits == 8)
            *(*dst)++ = (u8)((v >> 8) + 128);
        else {
            *(short *)*dst = (short)v;
            *dst += 2;
        }
    }
}

/* Up to n card frames from src into dst (room app frames); returns the
 * card frames taken, *made the app frames written. With another rate the
 * app frames lie between the last card frame taken (prev) and the next
 * one, at ph (16.16); a card frame is taken once ph passes it. */
static u32 take(struct wave *w, const u8 *src, u32 n, u8 *dst, u32 room, u32 *made)
{
    *made = 0;
    if (w->step == 0x10000 && w->app.bits == w->hw.bits && w->app.ch == w->hw.ch) {
        u32 k = n < room ? n : room;
        memcpy(dst, src, k * w->app_frame);
        *made = k;
        return k;
    }
    u32 used = 0;
    while (used < n) {
        int l = pcm_smp(src, w->hw.bits), r = w->hw.ch == 2 ? pcm_smp(src + w->hw.bits / 8, w->hw.bits) : l;
        if (w->step == 0x10000) {
            if (!room)
                break;
            put(w, &dst, l, r);
            room--;
            ++*made;
        } else if (w->ph < 0x10000) {
            if (!room)
                break;
            int f = (int)(w->ph >> 1);
            put(w, &dst, w->prev[0] + (((l - w->prev[0]) * f) >> 15), w->prev[1] + (((r - w->prev[1]) * f) >> 15));
            w->ph += w->step;
            room--;
            ++*made;
            continue;                   /* the same card frame may give more */
        } else {
            w->ph -= 0x10000;
            w->prev[0] = l;
            w->prev[1] = r;
        }
        used++;
        src += w->hw_frame;
    }
    return used;
}

/* the recorded data into the headers; full ones onto done */
static u32 fill(struct wave *w, WAVEHDR **done)
{
    u32 n = 0;
    stream_update(&rec);
    u32 avail = rec.done - w->read, r = rec.ring_size;
    if (avail > r - r / 8) {            /* the chip went round on us: keep the newest half */
        u32 drop = (avail - r / 2) / w->hw_frame * w->hw_frame;
        w->read += drop;
        w->lost += drop;
        avail -= drop;
    }
    while (avail >= w->hw_frame && n < WAVE_DONE) {
        WAVEHDR *h = w->head;
        if (!h) {                       /* nowhere to put it */
            u32 k = avail / w->hw_frame * w->hw_frame;
            w->read += k;
            w->lost += k;
            break;
        }
        u32 len = h->dwBufferLength / w->app_frame * w->app_frame;
        u32 room = (len - h->dwBytesRecorded) / w->app_frame, made = 0;
        if (room) {
            u32 o = w->read % r, seg = (r - o < avail ? r - o : avail) / w->hw_frame;
            u32 k = take(w, rec.ring + o, seg, (u8 *)h->lpData + h->dwBytesRecorded, room, &made);
            h->dwBytesRecorded += made * w->app_frame;
            w->read += k * w->hw_frame;
            avail -= k * w->hw_frame;
            room -= made;
        }
        if (!room) {                    /* full: on to the next header */
            done[n++] = wave_pop(w);
        }
    }
    return n;
}

/* the header that fills up next, or the ring that must be read */
u32 wavein_next(void)
{
    struct wave *w = open_i;
    if (!w || w->pid != me() || !w->running)
        return NEVER;
    u32 ms = ring_look(&rec);
    if (w->head) {
        u32 left = (w->head->dwBufferLength - w->head->dwBytesRecorded) / w->app_frame;
        u32 t = (u32)((u64)left * 1000 / w->app.rate) + 1;
        if (t < ms)
            ms = t;
    }
    return ms;
}

void wavein_pump(void)
{
    struct wave *w = open_i;
    if (!w || w->pid != me() || !w->running)
        return;
    WAVEHDR *done[WAVE_DONE];
    u32 n = fill(w, done);
    wave_deliver(w, WIM_DATA, done, n);
}

/* app frames recorded by the chip in this run */
static u32 run_frames(struct wave *w)
{
    if (!w->running)
        return 0;
    u32 hw = (rec.done - w->run_start) / w->hw_frame;
    return w->step == 0x10000 ? hw : (u32)((u64)hw * w->app.rate / w->hw.rate);
}

/* -------------------------------------------------------------- API */

static int dev_ok(UINT id) { return (id == 0 || id == WAVE_MAPPER) && card_probe() && card.drv->records; }

EXPORT UINT WINAPI waveInGetNumDevs(void)
{
    CARD_AHEAD();
    return card_probe() && card.drv->records ? 1 : 0;
}

EXPORT MMRESULT WINAPI waveInGetDevCapsA(UINT_PTR id, LPWAVEINCAPSA c, UINT n)
{
    CARD_AHEAD();
    if (!c)
        return MMSYSERR_INVALPARAM;
    if (wi((HWAVEIN)id))
        id = 0;
    if (!dev_ok((UINT)id))
        return MMSYSERR_BADDEVICEID;
    WAVEOUTCAPSA a;
    wave_caps(&a, (UINT)id, card.in_name, "In", rec_card_supports);
    a.wChannels = 2;
    return caps_copy(c, n, &a, sizeof(WAVEINCAPSA));
}

EXPORT MMRESULT WINAPI waveInGetDevCapsW(UINT_PTR id, LPWAVEINCAPSW c, UINT n)
{
    CARD_AHEAD();
    if (!c)
        return MMSYSERR_INVALPARAM;
    WAVEINCAPSA a;
    return caps_wide(waveInGetDevCapsA(id, &a, sizeof a), c, n, &a, sizeof a);
}

EXPORT MMRESULT WINAPI waveInOpen(LPHWAVEIN ph, UINT id, LPCWAVEFORMATEX f, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    CARD_AHEAD();
    if (ph && !(flags & WAVE_FORMAT_QUERY))
        *ph = NULL;
    if (!dev_ok(id))
        return card_probe() ? MMSYSERR_BADDEVICEID : MMSYSERR_NODRIVER;
    struct pcm app, hw;
    if (!pcm_of(f, &app) || !pick_format(&app, &hw, rec_card_supports))
        return WAVERR_BADFORMAT;
    if (flags & WAVE_FORMAT_QUERY)
        return MMSYSERR_NOERROR;
    if (!ph)
        return MMSYSERR_INVALPARAM;
    struct wave *w = mem_alloc(sizeof *w);
    if (!w)
        return MMSYSERR_NOMEM;
    MMRESULT r = rec_claim();
    if (r) {
        mem_free(w);
        return r;
    }
    wave_init(w, WIN_MAGIC, &app, &hw, cb, inst, flags);
    w->step = (u32)((u64)hw.rate * 0x10000 / app.rate);
    open_i = w;
    *ph = (HWAVEIN)w;
    notify(flags, cb, inst, (HANDLE)w, WIM_OPEN, 0, 0);
    return MMSYSERR_NOERROR;
}

static void drop(struct wave *w)
{
    rec_release();
    open_i = NULL;
    w->magic = 0;
    mem_free(w);
}

PROCESS_END void wavein_process_end(DWORD pid)
{
    if (open_i && open_i->pid == pid)
        drop(open_i);
}

EXPORT MMRESULT WINAPI waveInClose(HWAVEIN h)
{
    struct wave *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    if (w->head)
        return WAVERR_STILLPLAYING;
    DWORD fl = w->cbflags;
    DWORD_PTR cb = w->cb, inst = w->inst;
    drop(w);
    notify(fl, cb, inst, (HANDLE)h, WIM_CLOSE, 0, 0);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveInPrepareHeader(HWAVEIN h, LPWAVEHDR p, UINT n)
{
    return wi(h) ? wave_prepare(p, n, 1) : MMSYSERR_INVALHANDLE;
}

EXPORT MMRESULT WINAPI waveInUnprepareHeader(HWAVEIN h, LPWAVEHDR p, UINT n)
{
    return wi(h) ? wave_prepare(p, n, 0) : MMSYSERR_INVALHANDLE;
}

EXPORT MMRESULT WINAPI waveInAddBuffer(HWAVEIN h, LPWAVEHDR p, UINT n)
{
    struct wave *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    MMRESULT r = wave_check(p, n);
    if (r)
        return r;
    p->dwBytesRecorded = 0;
    wave_queue(w, p);
    pump_soon();                        /* not from here: a WIM_DATA callback may be adding it */
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveInStart(HWAVEIN h)
{
    struct wave *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    if (w->running)
        return MMSYSERR_NOERROR;
    MMRESULT r = rec_card_start(&w->hw);
    if (r)
        return r;
    w->read = w->run_start = rec.done;
    w->ph = 0;
    w->prev[0] = w->prev[1] = 0;
    w->running = 1;
    pump_soon();
    return MMSYSERR_NOERROR;
}

/* the chip stops; what is recorded goes into the headers first */
static void halt(struct wave *w, WAVEHDR **done, u32 *n)
{
    *n = 0;
    if (!w->running)
        return;
    *n = fill(w, done);
    w->pos_before += run_frames(w);
    rec_card_stop();
    w->running = 0;
}

EXPORT MMRESULT WINAPI waveInStop(HWAVEIN h)
{
    struct wave *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    WAVEHDR *done[WAVE_DONE + 1];
    u32 n;
    halt(w, done, &n);
    /* the header being filled comes back with what it has */
    if (w->head && w->head->dwBytesRecorded)
        done[n++] = wave_pop(w);
    wave_deliver(w, WIM_DATA, done, n);
    return MMSYSERR_NOERROR;
}

static MMRESULT waveInReset_now(HWAVEIN h)
{
    struct wave *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    WAVEHDR *done[WAVE_DONE];
    u32 n;
    halt(w, done, &n);
    wave_deliver(w, WIM_DATA, done, n);
    w->pos_before = 0;
    wave_return_all(w, WIM_DATA);
    return MMSYSERR_NOERROR;
}

/* the headers come back before the call returns, as on Windows */
EXPORT MMRESULT WINAPI waveInReset(HWAVEIN h)
{
    cb_sync(1);
    MMRESULT r = waveInReset_now(h);
    cb_sync(0);
    return r;
}

EXPORT MMRESULT WINAPI waveInGetPosition(HWAVEIN h, LPMMTIME t, UINT n)
{
    struct wave *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    if (!t || n < sizeof(MMTIME))
        return MMSYSERR_INVALPARAM;
    wavein_pump();                      /* a program that polls the position gets its headers */
    stream_update(&rec);
    u32 frames = w->pos_before + run_frames(w);
    return wave_position(w, frames, t);
}

EXPORT MMRESULT WINAPI waveInGetID(HWAVEIN h, LPUINT id) { return id_answer(wi(h) != NULL, id, 0); }

EXPORT MMRESULT WINAPI waveInMessage(HWAVEIN h, UINT m, DWORD_PTR a, DWORD_PTR b)
{
    return wi(h) ? MMSYSERR_NOTSUPPORTED : MMSYSERR_INVALHANDLE;
}
