/* What the wave and MIDI devices share, playing and recording: the capability
 * structures and their Unicode forms, device ids, the headers programs
 * prepare, and a wave stream's queue of them (wave.c, wavein.c).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

/* ------------------------------------------------------- capabilities */

MMRESULT caps_copy(void *to, UINT n, const void *caps, u32 size)
{
    memcpy(to, caps, n < size ? n : size);
    return MMSYSERR_NOERROR;
}

/* Every xxxCAPSA starts with the ids, the version and the name, and the
 * rest of it is the same in xxxCAPSW. r: the answer of the A function
 * that filled caps. */
MMRESULT caps_wide(MMRESULT r, void *to, UINT n, const void *caps, u32 size)
{
    struct head { WORD mid, pid; MMVERSION ver; };
    struct wide { struct head h; WCHAR name[MAXPNAMELEN]; u8 rest[16]; } w;
    const u32 at = sizeof(struct head), rest = size - at - MAXPNAMELEN;
    if (r)
        return r;
    if (!to)
        return MMSYSERR_INVALPARAM;
    memcpy(&w.h, caps, at);
    wide_from(w.name, (const char *)caps + at, MAXPNAMELEN);
    memcpy(w.rest, (const u8 *)caps + at + MAXPNAMELEN, rest);
    return caps_copy(to, n, &w, sizeof w - sizeof w.rest + rest);
}

MMRESULT id_answer(int ok, UINT *id, UINT v)
{
    if (!ok)
        return MMSYSERR_INVALHANDLE;
    if (!id)
        return MMSYSERR_INVALPARAM;
    *id = v;
    return MMSYSERR_NOERROR;
}

/* ------------------------------------------------------- MIDI headers */

MMRESULT midi_prepare(MIDIHDR *p, UINT n)
{
    if (!p || n < 4 * sizeof(DWORD) + sizeof(void *) * 2 || !p->lpData)
        return MMSYSERR_INVALPARAM;
    p->dwFlags |= MHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

MMRESULT midi_unprepare(MIDIHDR *p)
{
    if (!p)
        return MMSYSERR_INVALPARAM;
    if (p->dwFlags & MHDR_INQUEUE)
        return MIDIERR_STILLPLAYING;
    p->dwFlags &= ~MHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

/* ------------------------------------------------------- wave streams */

MMRESULT wave_prepare(WAVEHDR *p, UINT n, int on)
{
    if (!p || n < sizeof *p || (on && !p->lpData))
        return MMSYSERR_INVALPARAM;
    if (p->dwFlags & WHDR_INQUEUE)
        return WAVERR_STILLPLAYING;
    p->dwFlags = on ? p->dwFlags | WHDR_PREPARED : p->dwFlags & ~WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

void wave_init(struct wave *w, u32 magic, const struct pcm *app, const struct pcm *hw, DWORD_PTR cb, DWORD_PTR inst,
               DWORD flags)
{
    w->magic = magic;
    w->pid = me();
    w->app = *app;
    w->hw = *hw;
    w->app_frame = pcm_frame(app);
    w->hw_frame = pcm_frame(hw);
    w->cbflags = flags;
    w->cb = cb;
    w->inst = inst;
}

/* may the program queue this header */
MMRESULT wave_check(const WAVEHDR *p, UINT n)
{
    if (!p || n < sizeof *p || !p->lpData)
        return MMSYSERR_INVALPARAM;
    if (!(p->dwFlags & WHDR_PREPARED))
        return WAVERR_UNPREPARED;
    return p->dwFlags & WHDR_INQUEUE ? WAVERR_STILLPLAYING : MMSYSERR_NOERROR;
}

void wave_queue(struct wave *w, WAVEHDR *p)
{
    p->dwFlags = (p->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    p->lpNext = NULL;
    if (w->tail)
        w->tail->lpNext = p;
    else
        w->head = p;
    w->tail = p;
}

/* the first header leaves the queue, done */
WAVEHDR *wave_pop(struct wave *w)
{
    WAVEHDR *p = w->head;
    w->head = p->lpNext;
    if (!w->head)
        w->tail = NULL;
    p->dwFlags = (p->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
    return p;
}

/* WOM_DONE or WIM_DATA for each of done; a callback may close the stream */
void wave_deliver(struct wave *w, UINT msg, WAVEHDR **done, u32 n)
{
    DWORD fl = w->cbflags;
    DWORD_PTR cb = w->cb, inst = w->inst;
    for (u32 i = 0; i < n; i++)
        notify(fl, cb, inst, (HANDLE)w, msg, (DWORD_PTR)done[i], 0);
}

/* a reset: every header comes back (past WAVE_DONE of them without its message) */
void wave_return_all(struct wave *w, UINT msg)
{
    WAVEHDR *done[WAVE_DONE];
    u32 n = 0;
    while (w->head) {
        WAVEHDR *p = wave_pop(w);
        if (n < WAVE_DONE)
            done[n++] = p;
    }
    wave_deliver(w, msg, done, n);
}

/* xxxGetPosition's answer */
MMRESULT wave_position(const struct wave *w, u32 frames, MMTIME *t)
{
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

/* What a wave device's capabilities have for both directions. own: the
 * native driver's name of the device, "" if none. WAVEINCAPS is the same
 * without dwSupport. */
void wave_caps(WAVEOUTCAPSA *c, UINT id, const char *own, const char *kind, int (*ok)(const struct pcm *))
{
    memset(c, 0, sizeof *c);
    c->wMid = card.mid;
    c->wPid = card.pid_wave;
    c->vDriverVersion = 0x0400;
    if (id == WAVE_MAPPER)
        strncpy_(c->szPname, "Sound Mapper", sizeof c->szPname);
    else if (own[0])
        strncpy_(c->szPname, own, sizeof c->szPname);
    else
        snprintf_(c->szPname, sizeof c->szPname, "%s Wave %s", card.name, kind);
    /* the WAVE_FORMAT_ bits from 0 up: by the rate, then 8 bits before 16,
     * then mono before stereo */
    for (u32 i = 0; i < 12; i++) {
        struct pcm p = { 11025u << i / 4, i & 2 ? 16 : 8, i & 1 ? 2 : 1 }, hw;
        if (pick_format(&p, &hw, ok))
            c->dwFormats |= 1u << i;
    }
}
