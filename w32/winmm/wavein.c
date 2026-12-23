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

struct win {
    u32 magic;
    DWORD pid;
    struct pcm app, hw;
    u32 app_frame, hw_frame;
    DWORD cbflags;
    DWORD_PTR cb, inst;
    WAVEHDR *head, *tail;               /* queued, in the program's memory */
    u8 running;
    u32 read;                           /* rec.got up to which we took the data */
    u32 run_start;                      /* rec.got when this run started */
    u32 pos_before;                     /* app frames of the runs before (since open or reset) */
    u32 lost;                           /* ring bytes the program did not take in time */
    u32 step, ph;                       /* card frames per app frame, 16.16; phase */
    int prev[2];
};

static struct win *open_i;

static struct win *wi(HWAVEIN h)
{
    struct win *w = (struct win *)h;
    if (!w || w != open_i || w->magic != WIN_MAGIC)
        return NULL;
    return w;
}

int wavein_busy(void) { return open_i && open_i->pid == me() && open_i->running; }

/* ------------------------------------------------------------ copying */

static void put(struct win *w, u8 **dst, int a, int b)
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
static u32 take(struct win *w, const u8 *src, u32 n, u8 *dst, u32 room, u32 *made)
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

#define MAX_DONE 64

/* the recorded data into the headers; full ones onto done */
static u32 fill(struct win *w, WAVEHDR **done)
{
    u32 n = 0;
    rec_update();
    u32 avail = rec.got - w->read, r = rec.ring_size;
    if (avail > r - r / 8) {            /* the chip went round on us: keep the newest half */
        u32 drop = (avail - r / 2) / w->hw_frame * w->hw_frame;
        w->read += drop;
        w->lost += drop;
        avail -= drop;
    }
    while (avail >= w->hw_frame && n < MAX_DONE) {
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
            w->head = h->lpNext;
            if (!w->head)
                w->tail = NULL;
            h->dwFlags = (h->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
            done[n++] = h;
        }
    }
    return n;
}

static void deliver(struct win *w, WAVEHDR **done, u32 n)
{
    DWORD fl = w->cbflags;
    DWORD_PTR cb = w->cb, inst = w->inst;
    for (u32 i = 0; i < n; i++)
        notify(fl, cb, inst, (HANDLE)w, WIM_DATA, (DWORD_PTR)done[i], 0);
}

void wavein_pump(void)
{
    struct win *w = open_i;
    if (!w || w->pid != me() || !w->running)
        return;
    WAVEHDR *done[MAX_DONE];
    u32 n = fill(w, done);
    deliver(w, done, n);
}

/* app frames recorded by the chip in this run */
static u32 run_frames(struct win *w)
{
    if (!w->running)
        return 0;
    u32 hw = (rec.got - w->run_start) / w->hw_frame;
    return w->step == 0x10000 ? hw : (u32)((u64)hw * w->app.rate / w->hw.rate);
}

/* -------------------------------------------------------------- API */

static int dev_ok(UINT id) { return (id == 0 || id == WAVE_MAPPER) && card_probe() && card.drv->rec_start; }

EXPORT UINT WINAPI waveInGetNumDevs(void)
{
    CARD_AHEAD();
    return card_probe() && card.drv->rec_start ? 1 : 0;
}

static void caps(WAVEINCAPSA *c, UINT id)
{
    memset(c, 0, sizeof *c);
    c->wMid = card.mid;
    c->wPid = card.pid_wave;
    c->vDriverVersion = 0x0400;
    if (id == WAVE_MAPPER)
        strncpy_(c->szPname, "Sound Mapper", sizeof c->szPname);
    else if (card.in_name[0])
        strncpy_(c->szPname, card.in_name, sizeof c->szPname);
    else
        snprintf_(c->szPname, sizeof c->szPname, "%s Wave In", card.name);
    static const struct { DWORD f; u32 rate; u16 bits, ch; } fm[] = {
        { WAVE_FORMAT_1M08, 11025, 8, 1 }, { WAVE_FORMAT_1S08, 11025, 8, 2 },
        { WAVE_FORMAT_1M16, 11025, 16, 1 }, { WAVE_FORMAT_1S16, 11025, 16, 2 },
        { WAVE_FORMAT_2M08, 22050, 8, 1 }, { WAVE_FORMAT_2S08, 22050, 8, 2 },
        { WAVE_FORMAT_2M16, 22050, 16, 1 }, { WAVE_FORMAT_2S16, 22050, 16, 2 },
        { WAVE_FORMAT_4M08, 44100, 8, 1 }, { WAVE_FORMAT_4S08, 44100, 8, 2 },
        { WAVE_FORMAT_4M16, 44100, 16, 1 }, { WAVE_FORMAT_4S16, 44100, 16, 2 },
    };
    for (u32 i = 0; i < sizeof fm / sizeof fm[0]; i++) {
        struct pcm p = { fm[i].rate, fm[i].bits, fm[i].ch }, hw;
        if (pick_format(&p, &hw, rec_card_supports))
            c->dwFormats |= fm[i].f;
    }
    c->wChannels = 2;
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
    WAVEINCAPSA a;
    caps(&a, (UINT)id);
    memcpy(c, &a, n < sizeof a ? n : sizeof a);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveInGetDevCapsW(UINT_PTR id, LPWAVEINCAPSW c, UINT n)
{
    CARD_AHEAD();
    if (!c)
        return MMSYSERR_INVALPARAM;
    WAVEINCAPSA a;
    MMRESULT r = waveInGetDevCapsA(id, &a, sizeof a);
    if (r)
        return r;
    WAVEINCAPSW wc;
    wc.wMid = a.wMid;
    wc.wPid = a.wPid;
    wc.vDriverVersion = a.vDriverVersion;
    wide_from(wc.szPname, a.szPname, MAXPNAMELEN);
    wc.dwFormats = a.dwFormats;
    wc.wChannels = a.wChannels;
    wc.wReserved1 = 0;
    memcpy(c, &wc, n < sizeof wc ? n : sizeof wc);
    return MMSYSERR_NOERROR;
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
    struct win *w = mem_alloc(sizeof *w);
    if (!w)
        return MMSYSERR_NOMEM;
    MMRESULT r = rec_claim();
    if (r) {
        mem_free(w);
        return r;
    }
    memset(w, 0, sizeof *w);
    w->magic = WIN_MAGIC;
    w->pid = me();
    w->app = app;
    w->hw = hw;
    w->app_frame = pcm_frame(&app);
    w->hw_frame = pcm_frame(&hw);
    w->step = (u32)((u64)hw.rate * 0x10000 / app.rate);
    w->cbflags = flags;
    w->cb = cb;
    w->inst = inst;
    open_i = w;
    *ph = (HWAVEIN)w;
    notify(flags, cb, inst, (HANDLE)w, WIM_OPEN, 0, 0);
    return MMSYSERR_NOERROR;
}

static void drop(struct win *w)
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
    struct win *w = wi(h);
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
    if (!wi(h))
        return MMSYSERR_INVALHANDLE;
    if (!p || n < sizeof(WAVEHDR) || !p->lpData)
        return MMSYSERR_INVALPARAM;
    if (p->dwFlags & WHDR_INQUEUE)
        return WAVERR_STILLPLAYING;
    p->dwFlags |= WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveInUnprepareHeader(HWAVEIN h, LPWAVEHDR p, UINT n)
{
    if (!wi(h))
        return MMSYSERR_INVALHANDLE;
    if (!p || n < sizeof(WAVEHDR))
        return MMSYSERR_INVALPARAM;
    if (p->dwFlags & WHDR_INQUEUE)
        return WAVERR_STILLPLAYING;
    p->dwFlags &= ~WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveInAddBuffer(HWAVEIN h, LPWAVEHDR p, UINT n)
{
    struct win *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    if (!p || n < sizeof(WAVEHDR) || !p->lpData)
        return MMSYSERR_INVALPARAM;
    if (!(p->dwFlags & WHDR_PREPARED))
        return WAVERR_UNPREPARED;
    if (p->dwFlags & WHDR_INQUEUE)
        return WAVERR_STILLPLAYING;
    p->dwFlags = (p->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    p->dwBytesRecorded = 0;
    p->lpNext = NULL;
    if (w->tail)
        w->tail->lpNext = p;
    else
        w->head = p;
    w->tail = p;
    pump_soon();                        /* not from here: a WIM_DATA callback may be adding it */
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveInStart(HWAVEIN h)
{
    struct win *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    if (w->running)
        return MMSYSERR_NOERROR;
    MMRESULT r = rec_card_start(&w->hw);
    if (r)
        return r;
    w->read = w->run_start = rec.got;
    w->ph = 0;
    w->prev[0] = w->prev[1] = 0;
    w->running = 1;
    pump_soon();
    return MMSYSERR_NOERROR;
}

/* the chip stops; what is recorded goes into the headers first */
static void halt(struct win *w, WAVEHDR **done, u32 *n)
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
    struct win *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    WAVEHDR *done[MAX_DONE + 1];
    u32 n;
    halt(w, done, &n);
    /* the header being filled comes back with what it has */
    if (w->head && w->head->dwBytesRecorded) {
        WAVEHDR *p = w->head;
        w->head = p->lpNext;
        if (!w->head)
            w->tail = NULL;
        p->dwFlags = (p->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
        done[n++] = p;
    }
    deliver(w, done, n);
    return MMSYSERR_NOERROR;
}

static MMRESULT waveInReset_now(HWAVEIN h)
{
    struct win *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    WAVEHDR *done[MAX_DONE];
    u32 n;
    halt(w, done, &n);
    deliver(w, done, n);
    n = 0;
    while (w->head) {
        WAVEHDR *p = w->head;
        w->head = p->lpNext;
        p->dwFlags = (p->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
        if (n < MAX_DONE)
            done[n++] = p;
    }
    w->tail = NULL;
    w->pos_before = 0;
    deliver(w, done, n);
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
    struct win *w = wi(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    if (!t || n < sizeof(MMTIME))
        return MMSYSERR_INVALPARAM;
    wavein_pump();                      /* a program that polls the position gets its headers */
    rec_update();
    u32 frames = w->pos_before + run_frames(w);
    switch (t->wType) {
    case TIME_SAMPLES:
        t->u.sample = frames;
        break;
    case TIME_MS:
        t->u.ms = (u32)((u64)frames * 1000 / w->app.rate);
        break;
    default:
        t->wType = TIME_BYTES;
        t->u.cb = frames * w->app_frame;
    }
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveInGetID(HWAVEIN h, LPUINT id)
{
    if (!wi(h))
        return MMSYSERR_INVALHANDLE;
    if (!id)
        return MMSYSERR_INVALPARAM;
    *id = 0;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveInMessage(HWAVEIN h, UINT m, DWORD_PTR a, DWORD_PTR b)
{
    return wi(h) ? MMSYSERR_NOTSUPPORTED : MMSYSERR_INVALHANDLE;
}
