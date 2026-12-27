/* waveOut on the sound card's ring buffer (card.c).
 *
 * One stream at a time, as on a Windows 98 card without a DirectSound
 * driver: a second open gets MMSYSERR_ALLOCATED. Headers queue in the
 * program's memory (lpNext); the pump copies them into the ring ahead of
 * the play position, converting the sample format if the card cannot
 * play it (16 to 8 bits and stereo to mono on older DSPs, 8 to 16 bits
 * and mono to stereo for AC'97, and the rate by linear interpolation for
 * chips with fixed rates), and returns a
 * header (WHDR_DONE, WOM_DONE) once the card has played its last byte.
 * The position counts the program's data the card played; gaps from
 * underruns do not count.
 * Formats that are not PCM go to the wave mapper in MSACM32.DLL (on
 * WAVE_MAPPER or with WAVE_MAPPED, not with WAVE_FORMAT_DIRECT): a wave
 * driver (wodMessage) that converts through the ACM onto a PCM stream of
 * ours. Its instance is the handle the program gets.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../lib/ahead.h"
#include <mmddk.h>

#define WOUT_MAGIC 0x54554F57u          /* "WOUT" */

static struct wave *open_w;             /* the stream on the card */

static struct wave *wo(HWAVEOUT h)
{
    struct wave *w = (struct wave *)h;
    if (!w || w != open_w || w->magic != WOUT_MAGIC)
        return NULL;
    return w;
}

int wave_busy(void) { return open_w && open_w->pid == me(); }

/* streams of the wave mapper, per process (MSACM32 is private) */
typedef MMRESULT(WINAPI *mapper_fn)(UINT, UINT, DWORD_PTR, DWORD_PTR, DWORD_PTR);
static struct { HWAVEOUT h; DWORD pid; mapper_fn fn; } maps[4];

static __attribute__((noinline)) int mapped(HWAVEOUT h)
{
    for (u32 i = 0; i < 4; i++)
        if (h && maps[i].h == h && maps[i].pid == me())
            return (int)i + 1;
    return 0;
}

/* our stream or a mapper stream (volume, ID and caps are the card's) */
static __attribute__((noinline)) int any_out(HWAVEOUT h) { return wo(h) || mapped(h); }

/* a handle that is not our stream: the mapper's, or a bad one */
static __attribute__((noinline)) MMRESULT other(HWAVEOUT h, UINT m, DWORD_PTR a, DWORD_PTR b)
{
    int i = mapped(h);
    if (!i--)
        return MMSYSERR_INVALHANDLE;
    MMRESULT r = maps[i].fn(0, m, (DWORD_PTR)h, a, b);
    if (m == WODM_CLOSE && !r)
        maps[i].h = NULL;
    return r;
}

/* ------------------------------------------------------------ copying */

/* Up to n app frames from src into the ring, converted, as long as the
 * card frames they make fit in room; returns the app frames taken. With
 * another rate, each card frame lies between the previous app frame and
 * the current one, at ph (16.16). */
static u32 put_frames(struct wave *w, const u8 *src, u32 n, u32 room)
{
    int same_rate = w->step == 0x10000;
    if (same_rate && w->app.bits == w->hw.bits && w->app.ch == w->hw.ch) {
        u32 k = n < room ? n : room;
        ring_put(src, k * w->app_frame);
        return k;
    }
    u8 tmp[512];
    u32 per = sizeof tmp / w->hw_frame, used = 0, in_tmp = 0;
    while (used < n) {
        int l = pcm_smp(src, w->app.bits), r = w->app.ch == 2 ? pcm_smp(src + w->app.bits / 8, w->app.bits) : l;
        u32 outs = same_rate ? 1 : w->ph >= 0x10000 ? 0 : (0x10000 - w->ph + w->step - 1) / w->step;
        if (outs > room)
            break;
        room -= outs;
        for (u32 o = 0; o < outs; o++) {
            int a = l, b = r;
            if (!same_rate) {
                int f = (int)(w->ph >> 1);
                a = w->prev[0] + (((l - w->prev[0]) * f) >> 15);
                b = w->prev[1] + (((r - w->prev[1]) * f) >> 15);
                w->ph += w->step;
            }
            if (w->hw.ch == 1)
                a = (a + b) / 2;
            u8 *d = tmp + in_tmp * w->hw_frame;
            for (u32 c = 0; c < w->hw.ch; c++) {
                int v = c ? b : a;
                if (w->hw.bits == 8)
                    *d++ = (u8)((v >> 8) + 128);
                else {
                    *(short *)d = (short)v;
                    d += 2;
                }
            }
            if (++in_tmp == per) {
                ring_put(tmp, in_tmp * w->hw_frame);
                in_tmp = 0;
            }
        }
        if (!same_rate) {
            w->ph -= 0x10000;
            w->prev[0] = l;
            w->prev[1] = r;
        }
        used++;
        src += w->app_frame;
    }
    if (in_tmp)
        ring_put(tmp, in_tmp * w->hw_frame);
    return used;
}

static void fill(struct wave *w)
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
        u32 k = frames && room ? put_frames(w, (const u8 *)h->lpData + w->cur_off, frames, room) : 0;
        w->cur_off += k * w->app_frame;
        w->app_fed += k;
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

/* Takes the played headers off the queue; their callbacks come after.
 * Played means heard: a WDM driver holds what it was handed ahead of its
 * hardware (card_heard). */
static u32 heard;                        /* card_heard at the last look */
static u32 complete(struct wave *w, WAVEHDR **done)
{
    u32 n = 0;
    if (w->head)
        heard = card_heard();
    while (w->head && w->head != w->cur && w->head != w->loop && n < WAVE_DONE &&
           (int)(heard - w->head->reserved) >= 0)
        done[n++] = wave_pop(w);
    return n;
}

/* The next header that will have been played, or the ring that wants more
 * sound or silence. A device that is open with nothing left to play needs
 * nobody once the whole ring is silent (WDM: it plays on what it was handed). */
u32 wave_next(void)
{
    struct wave *w = open_w;
    if (!w || w->pid != me() || w->paused)
        return NEVER;
    if (!w->head && card.drv != &wdm_drv && (int)(card.silenced - card.written - playing.ring_size) >= 0)
        return NEVER;
    u32 ms = ring_look(&playing);
    if (w->head && w->head != w->cur && w->head != w->loop) {
        int left = (int)(w->head->reserved - heard);
        u32 t = left <= 0 ? 1 : (u32)((u64)(u32)left * 1000 / (w->hw.rate * w->hw_frame)) + 1;
        if (t < ms)
            ms = t;
    }
    return ms;
}

void wave_pump(void)
{
    struct wave *w = open_w;
    if (!w || w->pid != me())
        return;
    stream_update(&playing);
    u32 was = card.written;
    fill(w);
    ring_fill_silence();
    if (card.written != was && card.drv->reset)
        stream_update(&playing);                  /* a driver that takes data only gets it now */
    WAVEHDR *done[WAVE_DONE];
    u32 n = complete(w, done);
    wave_deliver(w, WOM_DONE, done, n);
}

/* -------------------------------------------------------------- API */

/* the card format for the app's: the same if the card plays it, else
 * the nearest the card plays (more bits and channels before fewer; the
 * lowest rate above the app's before the highest below) */
static int pick_at(const struct pcm *a, u32 rate, struct pcm *hw, int (*ok)(const struct pcm *))
{
    static const u16 bc[][2] = { { 0, 0 }, { 16, 0 }, { 16, 2 }, { 8, 0 }, { 8, 2 }, { 16, 1 }, { 8, 1 } };
    for (u32 j = 0; j < sizeof bc / sizeof bc[0]; j++) {
        hw->rate = rate;
        hw->bits = bc[j][0] ? bc[j][0] : a->bits;
        hw->ch = bc[j][1] ? bc[j][1] : a->ch;
        if (ok(hw))
            return 1;
    }
    return 0;
}

static const u16 rates[] = { 8000, 11025, 16000, 22050, 32000, 44100, 48000 };

int pick_format(const struct pcm *a, struct pcm *hw, int (*ok)(const struct pcm *))
{
    const u32 n = sizeof rates / sizeof rates[0];
    if (pick_at(a, a->rate, hw, ok))
        return 1;
    for (u32 i = 0; i < n; i++)
        if (rates[i] > a->rate && pick_at(a, rates[i], hw, ok))
            return 1;
    for (u32 i = n; i--;)
        if (rates[i] < a->rate && pick_at(a, rates[i], hw, ok))
            return 1;
    return 0;
}

static int pick_hw(const struct pcm *a, struct pcm *hw) { return pick_format(a, hw, card_supports); }

/* A WDM data range can include rates the pin refuses at open. Try
 * higher standard rates in order, using the normal waveOut converter.
 * A format query must not open a pin, and a direct open must not retry. */
static MMRESULT open_hw(const struct pcm *app, struct pcm *hw, DWORD flags)
{
    MMRESULT r = card_open(hw, 0);
    if (r != WAVERR_BADFORMAT || card.drv != &wdm_drv || (flags & WAVE_FORMAT_DIRECT))
        return r;
    u32 rejected = hw->rate;
    for (u32 i = 0; i < sizeof rates / sizeof rates[0]; i++) {
        if (rates[i] <= rejected || !pick_at(app, rates[i], hw, card_supports))
            continue;
        r = card_open(hw, 0);
        if (r != WAVERR_BADFORMAT)
            break;
    }
    return r;
}

int pcm_of(const WAVEFORMATEX *f, struct pcm *p)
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

static int dev_ok(UINT id) { return (id == 0 || id == WAVE_MAPPER) && card_probe(); }

EXPORT UINT WINAPI waveOutGetNumDevs(void)
{
    CARD_AHEAD();
    return card_probe() ? 1 : 0;
}

EXPORT MMRESULT WINAPI waveOutGetDevCapsA(UINT_PTR id, LPWAVEOUTCAPSA c, UINT n)
{
    CARD_AHEAD();
    if (!c)
        return MMSYSERR_INVALPARAM;
    if (any_out((HWAVEOUT)id))
        id = 0;
    if (!dev_ok((UINT)id))
        return MMSYSERR_BADDEVICEID;
    WAVEOUTCAPSA a;
    wave_caps(&a, (UINT)id, card.out_name, "Out", card_supports);
    a.wChannels = card.max_ch;
    a.dwSupport = WAVECAPS_SAMPLEACCURATE | (card.mix_steps ? WAVECAPS_VOLUME | WAVECAPS_LRVOLUME : 0);
    return caps_copy(c, n, &a, sizeof a);
}

EXPORT MMRESULT WINAPI waveOutGetDevCapsW(UINT_PTR id, LPWAVEOUTCAPSW c, UINT n)
{
    CARD_AHEAD();
    if (!c)
        return MMSYSERR_INVALPARAM;
    WAVEOUTCAPSA a;
    return caps_wide(waveOutGetDevCapsA(id, &a, sizeof a), c, n, &a, sizeof a);
}

EXPORT MMRESULT WINAPI waveOutOpen(LPHWAVEOUT ph, UINT id, LPCWAVEFORMATEX f, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    CARD_AHEAD();
    if (ph && !(flags & WAVE_FORMAT_QUERY))
        *ph = NULL;
    if (!dev_ok(id))
        return card_probe() ? MMSYSERR_BADDEVICEID : MMSYSERR_NODRIVER;
    struct pcm app, hw;
    if (!pcm_of(f, &app)) {
        /* not PCM: the mapper's, when it may take it */
        HMODULE m;
        mapper_fn fn;
        u32 i = 0;
        while (i < 3 && maps[i].h)
            i++;
        if (!f || (id != WAVE_MAPPER && !(flags & WAVE_MAPPED)) || flags & WAVE_FORMAT_DIRECT || maps[i].h ||
            !(m = LoadLibraryA("MSACM32")) || !(fn = (mapper_fn)(void *)GetProcAddress(m, "wodMessage")))
            return WAVERR_BADFORMAT;
        WAVEOPENDESC d = { NULL, (LPWAVEFORMAT)f, cb, inst, id, 0 };
        HWAVEOUT h = NULL;              /* the mapper's instance is the handle */
        MMRESULT r = fn(0, WODM_OPEN, (DWORD_PTR)&h, (DWORD_PTR)&d, flags);
        if (!r && h) {
            maps[i].h = *ph = h;
            maps[i].pid = me();
            maps[i].fn = fn;
        }
        return r;
    }
    if (!pick_hw(&app, &hw))
        return WAVERR_BADFORMAT;
    if (flags & WAVE_FORMAT_QUERY)
        return MMSYSERR_NOERROR;
    if (!ph)
        return MMSYSERR_INVALPARAM;
    struct wave *w = mem_alloc(sizeof *w);
    if (!w)
        return MMSYSERR_NOMEM;
    MMRESULT r = open_hw(&app, &hw, flags);
    if (r) {
        mem_free(w);
        return r;
    }
    wave_init(w, WOUT_MAGIC, &app, &hw, cb, inst, flags);
    w->step = (u32)((u64)app.rate * 0x10000 / hw.rate);
    open_w = w;
    *ph = (HWAVEOUT)w;
    pump_later();                       /* the thread starts with the first header */
    notify(flags, cb, inst, (HANDLE)w, WOM_OPEN, 0, 0);
    return MMSYSERR_NOERROR;
}

static void drop(struct wave *w)
{
    card_close();
    open_w = NULL;
    w->magic = 0;
    mem_free(w);
}

EXPORT MMRESULT WINAPI waveOutClose(HWAVEOUT h)
{
    struct wave *w = wo(h);
    if (!w)
        return other(h, WODM_CLOSE, 0, 0);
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
PROCESS_END_ENTRY EXPORT VOID WINAPI W98RW_ProcessEnd(DWORD pid)
{
    if (open_w && open_w->pid == pid)
        drop(open_w);
    for (u32 i = 0; i < 4; i++)
        if (maps[i].pid == pid)
            maps[i].h = NULL;
    ext_process_end(pid);
    cbq_process_end(pid);
    wavein_process_end(pid);
    timers_process_end(pid);
    sound_process_end(pid);
}

EXPORT MMRESULT WINAPI waveOutPrepareHeader(HWAVEOUT h, LPWAVEHDR p, UINT n)
{
    if (!wo(h))
        return other(h, WODM_PREPARE, (DWORD_PTR)p, n);
    return wave_prepare(p, n, 1);
}

EXPORT MMRESULT WINAPI waveOutUnprepareHeader(HWAVEOUT h, LPWAVEHDR p, UINT n)
{
    if (!wo(h))
        return other(h, WODM_UNPREPARE, (DWORD_PTR)p, n);
    return wave_prepare(p, n, 0);
}

EXPORT MMRESULT WINAPI waveOutWrite(HWAVEOUT h, LPWAVEHDR p, UINT n)
{
    struct wave *w = wo(h);
    if (!w)
        return other(h, WODM_WRITE, (DWORD_PTR)p, n);
    MMRESULT r = wave_check(p, n);
    if (r)
        return r;
    p->reserved = 0;
    wave_queue(w, p);
    if (!w->cur) {
        w->cur = p;
        w->cur_off = 0;
    }
    wave_pump();
    pump_soon();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutPause(HWAVEOUT h)
{
    struct wave *w = wo(h);
    if (!w)
        return other(h, WODM_PAUSE, 0, 0);
    card_pause(1);
    w->paused = 1;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutRestart(HWAVEOUT h)
{
    struct wave *w = wo(h);
    if (!w)
        return other(h, WODM_RESTART, 0, 0);
    card_pause(0);
    w->paused = 0;
    wave_pump();
    pump_soon();
    return MMSYSERR_NOERROR;
}

static u32 pos_hw(struct wave *w)
{
    u32 heard = card_heard();
    u32 end = (int)(heard - card.written) > 0 ? card.written : heard;
    u32 p = end - w->gaps - w->pos_base;
    return (int)p > 0 ? p : 0;          /* the card is still before the first data */
}

static MMRESULT waveOutReset_now(HWAVEOUT h)
{
    struct wave *w = wo(h);
    if (!w)
        return other(h, WODM_RESET, 0, 0);
    card_pause(0);
    w->paused = 0;
    stream_update(&playing);
    /* drop what is in the ring after the card's position, and what the
     * driver has of it */
    u32 want = playing.done + card.guard;
    if (card.drv->reset) {
        card.drv->reset();
        want = playing.done;
    }
    if ((int)(card.written - want) > 0) {
        card.written = card.silenced = want;
        ring_fill_silence();
    }
    w->pos_base = card.written - w->gaps;   /* what follows counts from zero */
    w->app_fed = 0;
    w->cur = w->loop = NULL;
    w->cur_off = 0;
    w->ph = 0;
    w->prev[0] = w->prev[1] = 0;
    wave_return_all(w, WOM_DONE);
    return MMSYSERR_NOERROR;
}

/* the headers come back before the call returns, as on Windows */
EXPORT MMRESULT WINAPI waveOutReset(HWAVEOUT h)
{
    cb_sync(1);
    MMRESULT r = waveOutReset_now(h);
    cb_sync(0);
    return r;
}

EXPORT MMRESULT WINAPI waveOutBreakLoop(HWAVEOUT h)
{
    struct wave *w = wo(h);
    if (!w)
        return other(h, WODM_BREAKLOOP, 0, 0);
    w->loops_left = 0;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutGetPosition(HWAVEOUT h, LPMMTIME t, UINT n)
{
    struct wave *w = wo(h);
    if (!w)
        return other(h, WODM_GETPOS, (DWORD_PTR)t, n);
    if (!t || n < sizeof(MMTIME))
        return MMSYSERR_INVALPARAM;
    stream_update(&playing);
    u32 frames = pos_hw(w) / w->hw_frame;
    if (w->step != 0x10000) {           /* card frames to the app's */
        frames = (u32)((u64)frames * w->app.rate / w->hw.rate);
        if (frames > w->app_fed)        /* the converter's last frame or two */
            frames = w->app_fed;
    }
    return wave_position(w, frames, t);
}

EXPORT MMRESULT WINAPI waveOutGetVolume(HWAVEOUT h, LPDWORD v)
{
    if (!v)
        return MMSYSERR_INVALPARAM;
    if (!any_out(h) && !dev_ok((UINT)(UINT_PTR)h))
        return MMSYSERR_INVALHANDLE;
    *v = card.vol[VOL_WAVE];
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutSetVolume(HWAVEOUT h, DWORD v)
{
    if (!any_out(h) && !dev_ok((UINT)(UINT_PTR)h))
        return MMSYSERR_INVALHANDLE;
    card.vol[VOL_WAVE] = card.max_ch == 2 ? v : (v & 0xFFFF) * 0x10001u;
    card_mixer_apply();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI waveOutGetID(HWAVEOUT h, LPUINT id) { return id_answer(any_out(h), id, 0); }
EXPORT MMRESULT WINAPI waveOutMessage(HWAVEOUT h, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI waveOutGetPitch(HWAVEOUT h, LPDWORD p) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI waveOutSetPitch(HWAVEOUT h, DWORD p) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI waveOutGetPlaybackRate(HWAVEOUT h, LPDWORD p) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI waveOutSetPlaybackRate(HWAVEOUT h, DWORD p) { return MMSYSERR_NOTSUPPORTED; }
