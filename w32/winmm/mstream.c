/* MIDI streams (midiStream*): buffers of MIDIEVENTs played on a midiOut
 * device at their own tempo. The pump plays the events that are due; a
 * stream keeps a clock of its own that runs only while it plays.
 *
 * A stream opens paused, as on Windows, and starts on midiStreamRestart.
 * Its time division starts at 480 ticks per quarter note and its tempo at
 * 500000 us per quarter note (120 beats a minute). The handle also works
 * with midiOutShortMsg, midiOutPrepareHeader and the like (midi.c asks
 * mstream_of).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

#define MSTRM_MAGIC 0x4D525453u         /* "STRM" */
#define MAX_STRM 4

static struct mstrm {
    u32 magic;
    DWORD pid, cbflags;
    DWORD_PTR cb, inst;
    HMIDIOUT out;
    u32 tempo, timediv;
    u8 running, starved;
    MIDIHDR *head, *tail;               /* the queue, linked through lpNext */
    u32 ticks;                          /* ticks played */
    u64 clk;                            /* stream time in us, while playing */
    u64 base;                           /* stream time of the last event played */
    u32 last_ms;
} strm[MAX_STRM];

struct mstrm *mstream_of(HANDLE h)
{
    for (int i = 0; i < MAX_STRM; i++)
        if ((HANDLE)&strm[i] == h && strm[i].magic == MSTRM_MAGIC)
            return &strm[i];
    return NULL;
}

HMIDIOUT mstream_out(struct mstrm *s) { return s->out; }

int streams_busy(void)
{
    DWORD pid = me();
    for (int i = 0; i < MAX_STRM; i++)
        if (strm[i].magic == MSTRM_MAGIC && strm[i].pid == pid && strm[i].running && strm[i].head)
            return 1;
    return 0;
}

static void tick_clock(struct mstrm *s)
{
    u32 now = now_ms();
    if (s->running)
        s->clk += (u64)(now - s->last_ms) * 1000;
    s->last_ms = now;
}

static u64 us_of(struct mstrm *s, u32 ticks)
{
    u32 td = s->timediv;
    if (td & 0x8000) {                  /* SMPTE: frames a second and ticks a frame */
        u32 fps = (u32)(-(signed char)(td >> 8)), tpf = td & 0xFF;
        if (fps == 29)
            fps = 30;
        return fps && tpf ? (u64)ticks * 1000000 / (fps * tpf) : 0;
    }
    return td ? (u64)ticks * s->tempo / (td & 0x7FFF) : 0;
}

/* ms until the next event of this process's streams */
u32 streams_next(void)
{
    DWORD pid = me();
    u32 best = NEVER;
    for (int i = 0; i < MAX_STRM; i++) {
        struct mstrm *s = &strm[i];
        if (s->magic != MSTRM_MAGIC || s->pid != pid || !s->running || !s->head)
            continue;
        const MIDIHDR *h = s->head;
        u32 off = (u32)h->dwReserved[0], ms = 1;
        if (!s->starved && off + 12 <= h->dwBytesRecorded) {
            u64 due = s->base + us_of(s, *(const DWORD *)(h->lpData + off));
            u64 now = s->clk + (u64)(now_ms() - s->last_ms) * 1000;
            if (due > now)
                ms = due - now > 1000000 ? 1000 : ((u32)(due - now) + 999) / 1000;
        }
        if (ms < best)
            best = ms;
    }
    return best;
}

static void notes_off(struct mstrm *s)
{
    for (u32 c = 0; c < 16; c++) {
        midiOutShortMsg(s->out, 0xB0 | c | 64 << 8);        /* sustain off */
        midiOutShortMsg(s->out, 0xB0 | c | 123 << 8);       /* all notes off */
    }
}

static void done(struct mstrm *s, MIDIHDR *h)
{
    h->dwFlags = (h->dwFlags & ~MHDR_INQUEUE) | MHDR_DONE;
    notify(s->cbflags, s->cb, s->inst, (HANDLE)s, MOM_DONE, (DWORD_PTR)h, 0);
}

/* Plays what is due; returns when the next event lies ahead. */
static void play(struct mstrm *s)
{
    tick_clock(s);
    while (s->running && s->head) {
        MIDIHDR *h = s->head;
        u32 off = (u32)h->dwReserved[0];
        if (off + 12 > h->dwBytesRecorded) {    /* the buffer is through */
            s->head = (MIDIHDR *)h->lpNext;
            if (!s->head) {
                s->tail = NULL;
                s->starved = 1;
            }
            done(s, h);
            continue;
        }
        if (s->starved) {               /* the program came late: carry on from now */
            s->base = s->clk;
            s->starved = 0;
        }
        const DWORD *e = (const DWORD *)(h->lpData + off);
        u64 due = s->base + us_of(s, e[0]);
        if (due > s->clk)
            break;
        DWORD ev = e[2];
        u32 size = 12;
        if (ev & MEVT_F_LONG)
            size += (MEVT_EVENTPARM(ev) + 3) & ~3u;
        u8 type = MEVT_EVENTTYPE(ev) & 0x3F;
        if (ev & MEVT_F_LONG) {         /* system exclusive; comments and versions are skipped */
            if (type == (MEVT_LONGMSG & 0x3F) && off + size <= h->dwBytesRecorded)
                midi_long(s->out, (const u8 *)(e + 3), MEVT_EVENTPARM(ev));
        } else if (type == MEVT_SHORTMSG) {
            midiOutShortMsg(s->out, MEVT_EVENTPARM(ev));
        } else if (type == MEVT_TEMPO && MEVT_EVENTPARM(ev)) {
            s->tempo = MEVT_EVENTPARM(ev);
        }
        s->base = due;
        s->ticks += e[0];
        h->dwReserved[0] = off + size;
        if (ev & MEVT_F_CALLBACK) {
            h->dwOffset = off;
            notify(s->cbflags, s->cb, s->inst, (HANDLE)s, MOM_POSITIONCB, (DWORD_PTR)h, 0);
        }
    }
}

void stream_pump(void)
{
    DWORD pid = me();
    for (int i = 0; i < MAX_STRM; i++)
        if (strm[i].magic == MSTRM_MAGIC && strm[i].pid == pid && strm[i].running)
            play(&strm[i]);
}

EXPORT MMRESULT WINAPI midiStreamOpen(LPHMIDISTRM ph, LPUINT dev, DWORD n, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    if (ph)
        *ph = NULL;
    if (!ph || !dev || n != 1)
        return MMSYSERR_INVALPARAM;
    struct mstrm *s = NULL;
    for (int i = 0; i < MAX_STRM && !s; i++)
        if (strm[i].magic != MSTRM_MAGIC)
            s = &strm[i];
    if (!s)
        return MMSYSERR_NOMEM;
    HMIDIOUT out;
    MMRESULT r = midiOutOpen(&out, *dev, 0, 0, CALLBACK_NULL);
    if (r)
        return r;
    memset(s, 0, sizeof *s);
    s->magic = MSTRM_MAGIC;
    s->pid = me();
    s->cbflags = flags;
    s->cb = cb;
    s->inst = inst;
    s->out = out;
    s->tempo = 500000;
    s->timediv = 480;
    s->starved = 1;
    s->last_ms = now_ms();
    *ph = (HMIDISTRM)s;
    notify(flags, cb, inst, (HANDLE)s, MOM_OPEN, 0, 0);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiStreamOut(HMIDISTRM hs, LPMIDIHDR h, UINT n)
{
    struct mstrm *s = mstream_of(hs);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    if (!h || n < sizeof(MIDIHDR) || !h->lpData || h->dwBytesRecorded > h->dwBufferLength ||
        (h->dwBytesRecorded & 3))
        return MMSYSERR_INVALPARAM;
    if (!(h->dwFlags & MHDR_PREPARED))
        return MIDIERR_UNPREPARED;
    if (h->dwFlags & MHDR_INQUEUE)
        return MIDIERR_STILLPLAYING;
    h->dwFlags = (h->dwFlags & ~MHDR_DONE) | MHDR_INQUEUE | MHDR_ISSTRM;
    h->dwReserved[0] = 0;
    h->lpNext = NULL;
    if (s->tail)
        s->tail->lpNext = h;
    else
        s->head = h;
    s->tail = h;
    pump_soon();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiStreamRestart(HMIDISTRM hs)
{
    struct mstrm *s = mstream_of(hs);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    if (!s->running) {
        tick_clock(s);
        s->running = 1;
        pump_soon();
    }
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiStreamPause(HMIDISTRM hs)
{
    struct mstrm *s = mstream_of(hs);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    if (s->running) {
        tick_clock(s);
        s->running = 0;
        notes_off(s);
    }
    return MMSYSERR_NOERROR;
}

/* Every buffer comes back, and the stream starts again from 0, paused. */
EXPORT MMRESULT WINAPI midiStreamStop(HMIDISTRM hs)
{
    struct mstrm *s = mstream_of(hs);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    s->running = 0;
    notes_off(s);
    while (s->head) {
        MIDIHDR *h = s->head;
        s->head = (MIDIHDR *)h->lpNext;
        done(s, h);
    }
    s->tail = NULL;
    s->ticks = 0;
    s->clk = s->base = 0;
    s->starved = 1;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiStreamPosition(HMIDISTRM hs, LPMMTIME t, UINT n)
{
    struct mstrm *s = mstream_of(hs);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    if (!t || n < sizeof(MMTIME))
        return MMSYSERR_INVALPARAM;
    if (s->running)
        play(s);
    if (t->wType == TIME_TICKS) {
        t->u.ticks = s->ticks;
    } else {
        t->wType = TIME_MS;
        t->u.ms = (DWORD)(s->clk / 1000);
    }
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiStreamProperty(HMIDISTRM hs, LPBYTE p, DWORD f)
{
    struct mstrm *s = mstream_of(hs);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    DWORD what = f & ~(MIDIPROP_GET | MIDIPROP_SET);
    if (!p || !(f & (MIDIPROP_GET | MIDIPROP_SET)) || (f & MIDIPROP_GET && f & MIDIPROP_SET) ||
        (what != MIDIPROP_TEMPO && what != MIDIPROP_TIMEDIV) || ((DWORD *)p)[0] < 8)
        return MMSYSERR_INVALPARAM;
    DWORD *v = &((DWORD *)p)[1];
    if (s->running)
        play(s);                        /* the change counts from now */
    if (what == MIDIPROP_TEMPO) {
        if (f & MIDIPROP_GET)
            *v = s->tempo;
        else if (*v)
            s->tempo = *v;
    } else {
        if (f & MIDIPROP_GET)
            *v = s->timediv;
        else if (*v & 0xFFFF)
            s->timediv = *v & 0xFFFF;
    }
    pump_soon();                        /* the next event may be due sooner now */
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiStreamClose(HMIDISTRM hs)
{
    struct mstrm *s = mstream_of(hs);
    if (!s)
        return MMSYSERR_INVALHANDLE;
    midiStreamStop(hs);
    midiOutClose(s->out);
    s->magic = 0;
    notify(s->cbflags, s->cb, s->inst, (HANDLE)s, MOM_CLOSE, 0, 0);
    return MMSYSERR_NOERROR;
}

PROCESS_END void streams_process_end(DWORD pid)
{
    for (int i = 0; i < MAX_STRM; i++)
        if (strm[i].magic == MSTRM_MAGIC && strm[i].pid == pid)
            strm[i].magic = 0;          /* midi.c closes its device */
}
