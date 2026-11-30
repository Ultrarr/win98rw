/* waveOut on the sound card's ring buffer (sb.c).
 *
 * One stream at a time, as on a Windows 98 card without a DirectSound
 * driver: a second open gets MMSYSERR_ALLOCATED. Headers queue in the
 * program's memory (lpNext); the pump copies them into the ring ahead of
 * the play position, converting the sample format if the card cannot
 * play it (16 to 8 bits, stereo to mono on older DSPs), and returns a
 * header (WHDR_DONE, WOM_DONE) once the card has played its last byte.
 * The position counts the program's data the card played; gaps from
 * underruns do not count.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

#define WOUT_MAGIC 0x54554F57u          /* "WOUT" */

struct wout {
    u32 magic;
    DWORD pid;
    struct pcm app, hw;
    u32 app_frame, hw_frame;
    DWORD cbflags;
    DWORD_PTR cb, inst;
    WAVEHDR *head, *tail;               /* queued, in the program's memory */
    WAVEHDR *cur;                       /* being copied into the ring */
    u32 cur_off;
    WAVEHDR *loop;                      /* WHDR_BEGINLOOP header of the loop running */
    DWORD loops_left;
    u32 gaps, pos_base;                 /* ring bytes not of the program's data */
    u8 paused;
};

static struct wout *open_w;             /* the stream on the card */

static struct wout *wo(HWAVEOUT h)
{
    struct wout *w = (struct wout *)h;
    if (!w || w != open_w || w->magic != WOUT_MAGIC)
        return NULL;
    return w;
}

int wave_busy(void) { return open_w && open_w->pid == me(); }

/* ------------------------------------------------------------ copying */

static int smp(const u8 *p, int bits) { return bits == 8 ? (p[0] - 128) << 8 : *(const short *)p; }

/* n app frames from src into the ring, converted */
static void put_frames(struct wout *w, const u8 *src, u32 n)
{
    if (w->app.bits == w->hw.bits && w->app.ch == w->hw.ch) {
        ring_put(src, n * w->app_frame);
        return;
    }
    u8 tmp[512];
    u32 per = sizeof tmp / w->hw_frame;
    while (n) {
        u32 k = n < per ? n : per;
        u8 *d = tmp;
        for (u32 i = 0; i < k; i++, src += w->app_frame) {
            int l = smp(src, w->app.bits), r = w->app.ch == 2 ? smp(src + w->app.bits / 8, w->app.bits) : l;
            if (w->hw.ch == 1)
                l = (l + r) / 2;
            for (u32 c = 0; c < w->hw.ch; c++) {
                int v = c ? r : l;
                if (w->hw.bits == 8)
                    *d++ = (u8)((v >> 8) + 128);
                else {
                    *(short *)d = (short)v;
                    d += 2;
                }
            }
        }
        ring_put(tmp, k * w->hw_frame);
        n -= k;
    }
}

static void fill(struct wout *w)
{
    if (!w->cur || w->paused)
        return;
    w->gaps += ring_resync();           /* after an underrun, start just ahead of the card */
    while (w->cur) {
        WAVEHDR *h = w->cur;
        if (!w->cur_off && (h->dwFlags & WHDR_BEGINLOOP) && !w->loop) {
            w->loop = h;
            w->loops_left = h->dwLoops ? h->dwLoops - 1 : 0;
        }
        u32 len = h->dwBufferLength / w->app_frame * w->app_frame;
        u32 frames = (len - w->cur_off) / w->app_frame, room = ring_space() / w->hw_frame;
        u32 k = frames < room ? frames : room;
        if (k) {
            put_frames(w, (const u8 *)h->lpData + w->cur_off, k);
            w->cur_off += k * w->app_frame;
        }
        if (w->cur_off < len)
            break;                      /* the ring is full */
        h->reserved = card.written;     /* done once the card has played this far */
        w->cur_off = 0;
        if ((h->dwFlags & WHDR_ENDLOOP) && w->loop) {
            if (w->loops_left) {
                w->loops_left--;
                w->cur = w->loop;
                continue;
            }
            w->loop = NULL;
        }
        w->cur = h->lpNext;
    }
}

#define MAX_DONE 64

/* Takes the played headers off the queue; their callbacks come after. */
static u32 complete(struct wout *w, WAVEHDR **done)
{
    u32 n = 0;
    while (w->head && w->head != w->cur && w->head != w->loop && n < MAX_DONE &&
           (int)(card.played - w->head->reserved) >= 0) {
        WAVEHDR *h = w->head;
        w->head = h->lpNext;
        if (!w->head)
            w->tail = NULL;
        h->dwFlags = (h->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
        done[n++] = h;
    }
    return n;
}

static void deliver(struct wout *w, WAVEHDR **done, u32 n)
{
    DWORD fl = w->cbflags;
    DWORD_PTR cb = w->cb, inst = w->inst;
    for (u32 i = 0; i < n; i++)
        notify(fl, cb, inst, (HANDLE)w, WOM_DONE, (DWORD_PTR)done[i], 0);
}

void wave_pump(void)
{
    struct wout *w = open_w;
    if (!w || w->pid != me())
        return;
    sb_update();
    fill(w);
    ring_fill_silence();
    WAVEHDR *done[MAX_DONE];
    u32 n = complete(w, done);
    deliver(w, done, n);
}

/* -------------------------------------------------------------- API */

static int pick_hw(const struct pcm *a, struct pcm *hw)
{
    *hw = *a;
    if (sb_supports(hw))
        return 1;
    hw->bits = 8;
    if (sb_supports(hw))
        return 1;
    hw->ch = 1;
    return sb_supports(hw);
}

static int pcm_of(const WAVEFORMATEX *f, struct pcm *p)
{
    if (!f)
        return 0;
    if (f->wFormatTag != WAVE_FORMAT_PCM && f->wFormatTag != WAVE_FORMAT_EXTENSIBLE)
        return 0;
    if (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22) {
        const u8 *sub = (const u8 *)f + sizeof(WAVEFORMATEX) + 6;   /* SubFormat GUID: PCM is 1 */
        if (sub[0] != 1 || sub[1] || sub[2] || sub[3])
            return 0;
    }
    p->rate = f->nSamplesPerSec;
    p->bits = f->wBitsPerSample;
    p->ch = f->nChannels;
    return (p->bits == 8 || p->bits == 16) && (p->ch == 1 || p->ch == 2) && p->rate &&
           f->nBlockAlign == pcm_frame(p);
}

static int dev_ok(UINT id) { return (id == 0 || id == WAVE_MAPPER) && sb_probe(); }

EXPORT UINT WINAPI waveOutGetNumDevs(void) { return sb_probe() ? 1 : 0; }

static void caps(WAVEOUTCAPSA *c, UINT id)
{
    memset(c, 0, sizeof *c);
    c->wMid = MM_CREATIVE;
    c->wPid = card.dsp_major >= 4 ? MM_CREATIVE_SBP16_WAVEOUT : MM_CREATIVE_SBPRO_WAVEOUT;
    c->vDriverVersion = 0x0400;
    if (id == WAVE_MAPPER)
        strncpy_(c->szPname, "Sound Mapper", sizeof c->szPname);
    else
        snprintf_(c->szPname, sizeof c->szPname, "%s Wave Out", card.name);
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
        if (pick_hw(&p, &hw))
            c->dwFormats |= fm[i].f;
    }
    c->wChannels = card.dsp_major >= 3 ? 2 : 1;
    c->dwSupport = WAVECAPS_SAMPLEACCURATE | (card.dsp_major >= 3 ? WAVECAPS_VOLUME | WAVECAPS_LRVOLUME : 0);
}

EXPORT MMRESULT WINAPI waveOutGetDevCapsA(UINT_PTR id, LPWAVEOUTCAPSA c, UINT n)
{
    if (!c)
        return MMSYSERR_INVALPARAM;
    struct wout *w = wo((HWAVEOUT)id);
    if (w)
        id = 0;
    if (!dev_ok((UINT)id))
        return MMSYSERR_BADDEVICEID;
    WAVEOUTCAPSA a;
    caps(&a, (UINT)id);
    memcpy(c, &a, n < sizeof a ? n : sizeof a);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutGetDevCapsW(UINT_PTR id, LPWAVEOUTCAPSW c, UINT n)
{
    if (!c)
        return MMSYSERR_INVALPARAM;
    WAVEOUTCAPSA a;
    MMRESULT r = waveOutGetDevCapsA(id, &a, sizeof a);
    if (r)
        return r;
    WAVEOUTCAPSW wc;
    wc.wMid = a.wMid;
    wc.wPid = a.wPid;
    wc.vDriverVersion = a.vDriverVersion;
    wide_from(wc.szPname, a.szPname, MAXPNAMELEN);
    wc.dwFormats = a.dwFormats;
    wc.wChannels = a.wChannels;
    wc.wReserved1 = 0;
    wc.dwSupport = a.dwSupport;
    memcpy(c, &wc, n < sizeof wc ? n : sizeof wc);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutOpen(LPHWAVEOUT ph, UINT id, LPCWAVEFORMATEX f, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    if (ph && !(flags & WAVE_FORMAT_QUERY))
        *ph = NULL;
    if (!dev_ok(id))
        return sb_probe() ? MMSYSERR_BADDEVICEID : MMSYSERR_NODRIVER;
    struct pcm app, hw;
    if (!pcm_of(f, &app) || !pick_hw(&app, &hw))
        return WAVERR_BADFORMAT;
    if (flags & WAVE_FORMAT_QUERY)
        return MMSYSERR_NOERROR;
    if (!ph)
        return MMSYSERR_INVALPARAM;
    struct wout *w = mem_alloc(sizeof *w);
    if (!w)
        return MMSYSERR_NOMEM;
    MMRESULT r = sb_open(&hw);
    if (r) {
        mem_free(w);
        return r;
    }
    w->magic = WOUT_MAGIC;
    w->pid = me();
    w->app = app;
    w->hw = hw;
    w->app_frame = pcm_frame(&app);
    w->hw_frame = pcm_frame(&hw);
    w->cbflags = flags;
    w->cb = cb;
    w->inst = inst;
    open_w = w;
    *ph = (HWAVEOUT)w;
    pump_soon();
    notify(flags, cb, inst, (HANDLE)w, WOM_OPEN, 0, 0);
    return MMSYSERR_NOERROR;
}

static void drop(struct wout *w)
{
    sb_close();
    open_w = NULL;
    w->magic = 0;
    mem_free(w);
}

EXPORT MMRESULT WINAPI waveOutClose(HWAVEOUT h)
{
    struct wout *w = wo(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    wave_pump();
    if (w->head)
        return WAVERR_STILLPLAYING;
    DWORD fl = w->cbflags;
    DWORD_PTR cb = w->cb, inst = w->inst;
    drop(w);
    notify(fl, cb, inst, (HANDLE)h, WOM_CLOSE, 0, 0);
    return MMSYSERR_NOERROR;
}

/* KERNEL32: a process ended (its memory is going away) */
EXPORT VOID WINAPI W98RW_ProcessEnd(DWORD pid)
{
    if (open_w && open_w->pid == pid)
        drop(open_w);
    extern void timers_process_end(DWORD pid), sound_process_end(DWORD pid), ext_process_end(DWORD pid);
    ext_process_end(pid);
    timers_process_end(pid);
    sound_process_end(pid);
}

EXPORT MMRESULT WINAPI waveOutPrepareHeader(HWAVEOUT h, LPWAVEHDR p, UINT n)
{
    if (!wo(h))
        return MMSYSERR_INVALHANDLE;
    if (!p || n < sizeof(WAVEHDR) || !p->lpData)
        return MMSYSERR_INVALPARAM;
    if (p->dwFlags & WHDR_INQUEUE)
        return WAVERR_STILLPLAYING;
    p->dwFlags |= WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutUnprepareHeader(HWAVEOUT h, LPWAVEHDR p, UINT n)
{
    if (!wo(h))
        return MMSYSERR_INVALHANDLE;
    if (!p || n < sizeof(WAVEHDR))
        return MMSYSERR_INVALPARAM;
    if (p->dwFlags & WHDR_INQUEUE)
        return WAVERR_STILLPLAYING;
    p->dwFlags &= ~WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutWrite(HWAVEOUT h, LPWAVEHDR p, UINT n)
{
    struct wout *w = wo(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    if (!p || n < sizeof(WAVEHDR) || !p->lpData)
        return MMSYSERR_INVALPARAM;
    if (!(p->dwFlags & WHDR_PREPARED))
        return WAVERR_UNPREPARED;
    if (p->dwFlags & WHDR_INQUEUE)
        return WAVERR_STILLPLAYING;
    p->dwFlags = (p->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    p->lpNext = NULL;
    p->reserved = 0;
    if (w->tail)
        w->tail->lpNext = p;
    else
        w->head = p;
    w->tail = p;
    if (!w->cur) {
        w->cur = p;
        w->cur_off = 0;
    }
    pump_soon();
    wave_pump();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutPause(HWAVEOUT h)
{
    struct wout *w = wo(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    sb_pause(1);
    w->paused = 1;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutRestart(HWAVEOUT h)
{
    struct wout *w = wo(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    sb_pause(0);
    w->paused = 0;
    wave_pump();
    return MMSYSERR_NOERROR;
}

static u32 pos_hw(struct wout *w)
{
    u32 end = (int)(card.played - card.written) > 0 ? card.written : card.played;
    u32 p = end - w->gaps - w->pos_base;
    return (int)p > 0 ? p : 0;          /* the card is still before the first data */
}

EXPORT MMRESULT WINAPI waveOutReset(HWAVEOUT h)
{
    struct wout *w = wo(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    sb_pause(0);
    w->paused = 0;
    sb_update();
    /* drop what is in the ring after the card's position */
    u32 want = card.played + card.guard;
    if ((int)(card.written - want) > 0) {
        card.written = card.silenced = want;
        ring_fill_silence();
    }
    w->pos_base = card.written - w->gaps;   /* what follows counts from zero */
    WAVEHDR *done[MAX_DONE];
    u32 n = 0;
    while (w->head) {
        WAVEHDR *p = w->head;
        w->head = p->lpNext;
        p->dwFlags = (p->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
        if (n < MAX_DONE)
            done[n++] = p;
    }
    w->tail = w->cur = w->loop = NULL;
    w->cur_off = 0;
    deliver(w, done, n);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutBreakLoop(HWAVEOUT h)
{
    struct wout *w = wo(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    w->loops_left = 0;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutGetPosition(HWAVEOUT h, LPMMTIME t, UINT n)
{
    struct wout *w = wo(h);
    if (!w)
        return MMSYSERR_INVALHANDLE;
    if (!t || n < sizeof(MMTIME))
        return MMSYSERR_INVALPARAM;
    sb_update();
    u32 frames = pos_hw(w) / w->hw_frame;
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

EXPORT MMRESULT WINAPI waveOutGetVolume(HWAVEOUT h, LPDWORD v)
{
    if (!v)
        return MMSYSERR_INVALPARAM;
    if (!wo(h) && !dev_ok((UINT)(UINT_PTR)h))
        return MMSYSERR_INVALHANDLE;
    *v = card.vol_wave;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutSetVolume(HWAVEOUT h, DWORD v)
{
    if (!wo(h) && !dev_ok((UINT)(UINT_PTR)h))
        return MMSYSERR_INVALHANDLE;
    card.vol_wave = card.dsp_major >= 3 ? v : (v & 0xFFFF) * 0x10001u;
    sb_mixer_apply();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutGetID(HWAVEOUT h, LPUINT id)
{
    if (!wo(h))
        return MMSYSERR_INVALHANDLE;
    if (!id)
        return MMSYSERR_INVALPARAM;
    *id = 0;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutMessage(HWAVEOUT h, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI waveOutGetPitch(HWAVEOUT h, LPDWORD p) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI waveOutSetPitch(HWAVEOUT h, DWORD p) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI waveOutGetPlaybackRate(HWAVEOUT h, LPDWORD p) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI waveOutSetPlaybackRate(HWAVEOUT h, DWORD p) { return MMSYSERR_NOTSUPPORTED; }
