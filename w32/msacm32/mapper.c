/* The wave mapper: waveOut for formats the sound card cannot take (ADPCM,
 * G.711, MPEG Layer III: what our drivers decode to PCM), as the
 * Windows sound mapper does with the ACM. WINMM hands us a waveOutOpen
 * of such a format on WAVE_MAPPER (or with WAVE_MAPPED, and without
 * WAVE_FORMAT_DIRECT), then every call on the handle it returns, through
 * wodMessage, the entry of a wave output driver in the DDK (WODM_OPEN
 * puts our instance in *dwUser; WINMM hands it to the program as the
 * handle).
 *
 * Each header the program writes is converted whole (ADPCM's
 * blocks are independent, a last short one is decoded too; the Layer III
 * driver keeps what it needs for the next header) into a PCM buffer of
 * ours, written to a PCM stream that WINMM plays. When that buffer is
 * done, so is the program's header: WOM_DONE through DriverCallback, in
 * the order written. Pause, restart, reset and loops act on the PCM
 * stream; the position is its position in samples, in the program's
 * units.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "acm.h"
#include <mmddk.h>

#define MAP_MAGIC 0x50414D57u           /* "WMAP" */

struct wmap {
    u32 magic;
    HWAVEOUT out;                       /* the PCM stream */
    HACMSTREAM acm;
    union wfx src;
    WAVEFORMATEX pcm;
    DWORD cbflags;
    DWORD_PTR cb, inst;
    LONG queued;                        /* the program's headers not done */
    int fresh;                          /* the next one starts a new stream */
};

struct pcmbuf {                         /* a converted header */
    WAVEHDR h;
    WAVEHDR *app;
};

static void tell(struct wmap *m, UINT msg, DWORD_PTR p)
{
    DriverCallback(m->cb, HIWORD(m->cbflags), (HDRVR)m, msg, m->inst, p, 0);
}

static void done(struct wmap *m, WAVEHDR *app)
{
    app->dwFlags = (app->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
    InterlockedDecrement(&m->queued);
    tell(m, WOM_DONE, (DWORD_PTR)app);
}

static void CALLBACK pcm_done(HWAVEOUT h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    struct wmap *m = (struct wmap *)inst;
    if (msg != WOM_DONE || !m || m->magic != MAP_MAGIC || !p1)
        return;
    struct pcmbuf *b = (struct pcmbuf *)((WAVEHDR *)p1)->dwUser;
    WAVEHDR *app = b->app;
    mem_free(b);
    done(m, app);
}

static MMRESULT open_map(DWORD_PTR *user, const WAVEOPENDESC *d, DWORD flags)
{
    const WAVEFORMATEX *f = (const WAVEFORMATEX *)d->lpFormat;
    if (!f || f->wFormatTag == WAVE_FORMAT_PCM || wfx_size(f) > MAX_WFX)
        return WAVERR_BADFORMAT;
    WAVEFORMATEX pcm;
    memset(&pcm, 0, sizeof pcm);
    pcm.wFormatTag = WAVE_FORMAT_PCM;
    if (acmFormatSuggest(NULL, (LPWAVEFORMATEX)f, &pcm, sizeof pcm, ACM_FORMATSUGGESTF_WFORMATTAG) ||
        acmStreamOpen(NULL, NULL, (LPWAVEFORMATEX)f, &pcm, NULL, 0, 0, ACM_STREAMOPENF_QUERY))
        return WAVERR_BADFORMAT;
    UINT dev = d->uMappedDeviceID;
    if (flags & WAVE_FORMAT_QUERY)
        return waveOutOpen(NULL, dev, &pcm, 0, 0, WAVE_FORMAT_QUERY);
    struct wmap *m = mem_alloc(sizeof *m);
    if (!m)
        return MMSYSERR_NOMEM;
    memcpy(&m->src, f, wfx_size(f));
    m->pcm = pcm;
    m->cbflags = flags;
    m->cb = d->dwCallback;
    m->inst = d->dwInstance;
    m->magic = MAP_MAGIC;
    MMRESULT r = acmStreamOpen(&m->acm, NULL, &m->src.w, &m->pcm, NULL, 0, 0, ACM_STREAMOPENF_NONREALTIME);
    if (!r)
        r = waveOutOpen(&m->out, dev, &m->pcm, (DWORD_PTR)pcm_done, (DWORD_PTR)m, CALLBACK_FUNCTION);
    if (r) {
        if (m->acm)
            acmStreamClose(m->acm, 0);
        mem_free(m);
        return r == ACMERR_NOTPOSSIBLE ? WAVERR_BADFORMAT : r;
    }
    *user = (DWORD_PTR)m;
    tell(m, WOM_OPEN, 0);
    return MMSYSERR_NOERROR;
}

static MMRESULT write_map(struct wmap *m, WAVEHDR *app)
{
    if (!app || !app->lpData)
        return MMSYSERR_INVALPARAM;
    if (!(app->dwFlags & WHDR_PREPARED))
        return WAVERR_UNPREPARED;
    if (app->dwFlags & WHDR_INQUEUE)
        return WAVERR_STILLPLAYING;
    DWORD n = 0;
    if (app->dwBufferLength && acmStreamSize(m->acm, app->dwBufferLength, &n, ACM_STREAMSIZEF_SOURCE))
        n = 0;
    struct pcmbuf *b = mem_alloc(sizeof *b + n + 4);
    if (!b)
        return MMSYSERR_NOMEM;
    b->app = app;
    u8 *out = (u8 *)(b + 1);
    if (n) {
        ACMSTREAMHEADER a;
        memset(&a, 0, sizeof a);
        a.cbStruct = sizeof a;
        a.pbSrc = (LPBYTE)app->lpData;
        a.cbSrcLength = app->dwBufferLength;
        a.pbDst = out;
        a.cbDstLength = n;
        if (!acmStreamPrepareHeader(m->acm, &a, 0)) {
            if (acmStreamConvert(m->acm, &a, ACM_STREAMCONVERTF_END | (m->fresh ? ACM_STREAMCONVERTF_START : 0)))
                a.cbDstLengthUsed = 0;
            m->fresh = 0;
            acmStreamUnprepareHeader(m->acm, &a, 0);
        }
        n = a.cbDstLengthUsed;
    }
    app->dwFlags = (app->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    InterlockedIncrement(&m->queued);
    b->h.lpData = (LPSTR)out;
    b->h.dwBufferLength = n;
    b->h.dwFlags = app->dwFlags & (WHDR_BEGINLOOP | WHDR_ENDLOOP);
    b->h.dwLoops = app->dwLoops;
    b->h.dwUser = (DWORD_PTR)b;
    if (!n || waveOutPrepareHeader(m->out, &b->h, sizeof b->h) || waveOutWrite(m->out, &b->h, sizeof b->h)) {
        mem_free(b);                    /* nothing to play: done now */
        done(m, app);
    }
    return MMSYSERR_NOERROR;
}

static MMRESULT position(struct wmap *m, MMTIME *t, UINT size)
{
    if (!t || size < sizeof(MMTIME))
        return MMSYSERR_INVALPARAM;
    MMTIME s;
    s.wType = TIME_SAMPLES;
    MMRESULT r = waveOutGetPosition(m->out, &s, sizeof s);
    if (r)
        return r;
    u32 n = s.u.sample, rate = m->src.w.nSamplesPerSec;
    if (rate != m->pcm.nSamplesPerSec && m->pcm.nSamplesPerSec)
        n = (u32)((u64)n * rate / m->pcm.nSamplesPerSec);
    if (t->wType == TIME_SAMPLES)
        t->u.sample = n;
    else if (t->wType == TIME_MS)
        t->u.ms = rate ? (u32)((u64)n * 1000 / rate) : 0;
    else {
        /* in whole blocks when the format says how many samples one holds
         * (wSamplesPerBlock after the WAVEFORMATEX, as in both ADPCMs) */
        const WAVEFORMATEX *w = &m->src.w;
        u32 spb = m->src.w.wBitsPerSample == 4 && w->cbSize >= 2 ? *(const WORD *)(m->src.b + sizeof(WAVEFORMATEX)) : 0;
        t->wType = TIME_BYTES;
        t->u.cb = spb ? (n + spb - 1) / spb * w->nBlockAlign : rate ? (u32)((u64)n * w->nAvgBytesPerSec / rate) : 0;
    }
    return MMSYSERR_NOERROR;
}

/* WINMM's calls, as a wave output driver gets them: user is our stream */
EXPORT DWORD WINAPI wodMessage(UINT dev, UINT msg, DWORD_PTR user, DWORD_PTR a, DWORD_PTR b)
{
    if (msg == WODM_OPEN)
        return open_map((DWORD_PTR *)user, (const WAVEOPENDESC *)a, (DWORD)b);
    struct wmap *m = (struct wmap *)user;
    if (!m || m->magic != MAP_MAGIC)
        return MMSYSERR_INVALHANDLE;
    WAVEHDR *p = (WAVEHDR *)a;
    switch (msg) {
    case WODM_CLOSE:
        if (m->queued)
            return WAVERR_STILLPLAYING;
        waveOutClose(m->out);
        acmStreamClose(m->acm, 0);
        tell(m, WOM_CLOSE, 0);
        m->magic = 0;
        mem_free(m);
        return MMSYSERR_NOERROR;
    case WODM_PREPARE:
    case WODM_UNPREPARE:
        if (!p || b < sizeof(WAVEHDR) || (msg == WODM_PREPARE && !p->lpData))
            return MMSYSERR_INVALPARAM;
        if (p->dwFlags & WHDR_INQUEUE)
            return WAVERR_STILLPLAYING;
        p->dwFlags = msg == WODM_PREPARE ? p->dwFlags | WHDR_PREPARED : p->dwFlags & ~WHDR_PREPARED;
        return MMSYSERR_NOERROR;
    case WODM_WRITE:
        return b < sizeof(WAVEHDR) ? MMSYSERR_INVALPARAM : write_map(m, p);
    case WODM_PAUSE:
        return waveOutPause(m->out);
    case WODM_RESTART:
        return waveOutRestart(m->out);
    case WODM_RESET:
        m->fresh = 1;
        return waveOutReset(m->out);
    case WODM_BREAKLOOP:
        return waveOutBreakLoop(m->out);
    case WODM_GETPOS:
        return position(m, (MMTIME *)a, (UINT)b);
    }
    return MMSYSERR_NOTSUPPORTED;
}
