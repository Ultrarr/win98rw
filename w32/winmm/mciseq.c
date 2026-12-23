/* MCI: mciSendCommand and mciSendString, and the two device types WINMM
 * has built in: the MIDI sequencer plays Standard MIDI Files (format 0
 * and 1, and RIFF RMID) through a MIDI stream (mstream.c) on the MIDI
 * mapper, and waveaudio plays PCM .WAV files through waveOut. Other
 * device types go to installable MCI drivers (mcidrv.c; "avivideo" is
 * our MCIAVI32.DLL) and "cdaudio" to mcicda.c. A command string that
 * names a file nobody opened opens it for that command (play: until the
 * end of the play), as Windows does.
 *
 * A file is read whole into the process's heap; its tracks are merged by
 * time, and a play builds one stream buffer from the position to the end:
 * first the controllers, programs, tempos and system exclusives before the
 * position (so a seek sounds right), then the events. The end of the
 * buffer is the end of the play: the MCI notification goes out then.
 * A .WAV file is read whole too, and a play is one wave header over its
 * data from the position to the end.
 * Written from the MCI command reference of the Windows SDK and the
 * Standard MIDI File 1.0 specification; Wine for the sequencer's defaults
 * (song pointer as the time format of PPQN files).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include <digitalv.h>
#include "mci.h"

#define MAX_MCI 8
enum { E_SHORT, E_TEMPO, E_SYSEX };
struct ev { u32 tick, msg, aux; u16 track; u8 kind; };    /* sysex: msg = length, aux = offset */
struct tempo { u32 tick, tempo; u64 us; };

static struct seq {
    MCIDEVICEID id;                     /* 0: free */
    DWORD pid;
    char alias[64], file[MAX_PATH];
    u8 *data;
    u32 size;
    struct ev *ev;
    u32 nev;
    struct tempo *tm;
    u32 ntm;
    u16 division;
    u32 len;                            /* ticks */
    u32 fmt;                            /* the MCI time format */
    u32 pos, to;                        /* ticks: the position (or the play's start), the play's end */
    DWORD mode;                         /* MCI_MODE_STOP, _PLAY, _PAUSE */
    HMIDISTRM st;
    MIDIHDR hdr;
    u8 *buf;
    HWND wnd;                           /* a notification is owed to it */
    u8 owed;
    u8 wave;                            /* waveaudio: len, pos and to are bytes of the data */
    u8 autoclose;                       /* opened by a command string: closes after it */
    WAVEFORMATEX wf;
    const u8 *pcm;                      /* the data chunk, in data */
    HWAVEOUT wo;
    WAVEHDR wh;
} seq[MAX_MCI];

static void *alloc(u32 n) { return HeapAlloc(GetProcessHeap(), 0, n); }
static void release(void *p)
{
    if (p)
        HeapFree(GetProcessHeap(), 0, p);
}

static struct seq *dev(MCIDEVICEID id)
{
    for (int i = 0; i < MAX_MCI; i++)
        if (seq[i].id && seq[i].id == id && seq[i].pid == me())
            return &seq[i];
    return NULL;
}

static void post(HWND w, UINT flag, MCIDEVICEID id)
{
    static BOOL (WINAPI *pm)(HWND, UINT, WPARAM, LPARAM);
    if (!pm)
        pm = (void *)user32("PostMessageA");
    if (pm && w)
        pm(w, MM_MCINOTIFY, flag, id);
}

/* a new command that notifies supersedes the old notification; stop,
 * seek and close abort it */
static void owe(struct seq *s, DWORD flags, DWORD_PTR cb, UINT old_gets)
{
    if (s->owed && (flags & MCI_NOTIFY || old_gets == MCI_NOTIFY_ABORTED))
        post(s->wnd, flags & MCI_NOTIFY ? MCI_NOTIFY_SUPERSEDED : old_gets, s->id);
    if (flags & MCI_NOTIFY || old_gets == MCI_NOTIFY_ABORTED)
        s->owed = 0;
    if (flags & MCI_NOTIFY) {
        s->wnd = (HWND)cb;
        s->owed = 1;
    }
}

static void done_now(struct seq *s, DWORD flags, DWORD_PTR cb)
{
    if (flags & MCI_NOTIFY)
        post((HWND)cb, MCI_NOTIFY_SUCCESSFUL, s->id);
}

/* ------------------------------------------------------------ the file */

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static u32 le32(const u8 *p) { return (u32)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0]; }

static int varlen(const u8 *p, u32 end, u32 *at, u32 *v)
{
    *v = 0;
    for (int i = 0; i < 4 && *at < end; i++) {
        u8 b = p[(*at)++];
        *v = *v << 7 | (b & 127);
        if (!(b & 128))
            return 1;
    }
    return 0;
}

/* merge sort by time; events of the same time keep their order */
static void sort(struct ev *a, struct ev *t, u32 n)
{
    for (u32 w = 1; w < n; w *= 2) {
        for (u32 lo = 0; lo < n; lo += 2 * w) {
            u32 mid = lo + w < n ? lo + w : n, hi = lo + 2 * w < n ? lo + 2 * w : n, i = lo, j = mid, k = lo;
            while (i < mid && j < hi)
                t[k++] = a[j].tick < a[i].tick ? a[j++] : a[i++];
            while (i < mid)
                t[k++] = a[i++];
            while (j < hi)
                t[k++] = a[j++];
        }
        memcpy(a, t, n * sizeof *a);
    }
}

static MCIERROR parse(struct seq *s)
{
    const u8 *p = s->data;
    u32 n = s->size, at = 0;
    if (n >= 12 && !memcmp(p, "RIFF", 4) && !memcmp(p + 8, "RMID", 4)) {   /* RIFF MIDI: its "data" chunk */
        for (at = 12; at + 8 <= n; at += 8 + ((le32(p + at + 4) + 1) & ~1u))
            if (!memcmp(p + at, "data", 4)) {
                n = at + 8 + le32(p + at + 4) < n ? at + 8 + le32(p + at + 4) : n;
                at += 8;
                break;
            }
    }
    if (at + 14 > n || memcmp(p + at, "MThd", 4) || be32(p + at + 4) < 6)
        return MCIERR_INVALID_FILE;
    u32 ntrk = (u32)p[at + 10] << 8 | p[at + 11];
    s->division = (u16)(p[at + 12] << 8 | p[at + 13]);
    if (!s->division)
        return MCIERR_INVALID_FILE;
    at += 8 + be32(p + at + 4);
    u32 cap = n / 2 + 16;
    s->ev = alloc(cap * sizeof *s->ev);
    if (!s->ev)
        return MCIERR_OUT_OF_MEMORY;
    s->nev = 0;
    s->len = 0;
    for (u32 t = 0; t < ntrk && at + 8 <= n; t++) {
        u32 l = be32(p + at + 4), end = at + 8 + l < n ? at + 8 + l : n;
        if (memcmp(p + at, "MTrk", 4)) {    /* an unknown chunk */
            at = end;
            t--;
            continue;
        }
        u32 i = at + 8, tick = 0, d;
        u8 run = 0;
        while (i < end && varlen(p, end, &i, &d) && i < end) {
            tick += d;
            u8 b = p[i];
            struct ev e = { tick, 0, 0, (u16)t, E_SHORT };
            if (b == 0xFF) {            /* meta: the tempo and the end of the track count */
                if (i + 2 > end)
                    break;
                u8 type = p[i + 1];
                i += 2;
                u32 ml;
                if (!varlen(p, end, &i, &ml) || i + ml > end)
                    break;
                if (type == 0x51 && ml >= 3) {
                    e.kind = E_TEMPO;
                    e.msg = (u32)p[i] << 16 | p[i + 1] << 8 | p[i + 2];
                } else if (type == 0x2F) {
                    i = end;
                }
                i += ml;
                if (e.kind != E_TEMPO)
                    continue;
            } else if (b == 0xF0 || b == 0xF7) {    /* system exclusive (F7: the rest of one) */
                i++;
                u32 sl;
                if (!varlen(p, end, &i, &sl) || i + sl > end)
                    break;
                run = 0;
                i += sl;
                if (b != 0xF0 || !sl || sl >= 0xFFFF)
                    continue;
                /* sent with its F0; the length sits between: keep a copy */
                e.kind = E_SYSEX;
                e.msg = sl + 1;
                u8 *c = alloc(sl + 1);
                if (!c)
                    continue;
                c[0] = 0xF0;
                memcpy(c + 1, p + i - sl, sl);
                e.aux = (u32)(UINT_PTR)c;
            } else {
                if (b & 0x80) {
                    run = b;
                    i++;
                } else if (!run) {
                    break;
                }
                u32 dl = (run & 0xE0) == 0xC0 ? 1 : 2;
                if (i + dl > end)
                    break;
                e.msg = run | (u32)p[i] << 8 | (dl == 2 ? (u32)p[i + 1] << 16 : 0);
                i += dl;
            }
            if (s->nev == cap)
                break;
            s->ev[s->nev++] = e;
        }
        if (tick > s->len)
            s->len = tick;
        at = end;
    }
    struct ev *tmp = alloc(s->nev * sizeof *tmp + 1);
    if (!tmp)
        return MCIERR_OUT_OF_MEMORY;
    sort(s->ev, tmp, s->nev);
    release(tmp);
    /* the tempo map */
    u32 nt = 1;
    for (u32 i = 0; i < s->nev; i++)
        nt += s->ev[i].kind == E_TEMPO;
    s->tm = alloc(nt * sizeof *s->tm);
    if (!s->tm)
        return MCIERR_OUT_OF_MEMORY;
    s->tm[0] = (struct tempo){ 0, 500000, 0 };
    s->ntm = 1;
    for (u32 i = 0; i < s->nev; i++)
        if (s->ev[i].kind == E_TEMPO) {
            struct tempo *l = &s->tm[s->ntm - 1];
            u64 us = l->us + (u64)(s->ev[i].tick - l->tick) * l->tempo / s->division;
            if (s->ev[i].tick == l->tick)
                l->tempo = s->ev[i].msg;
            else
                s->tm[s->ntm++] = (struct tempo){ s->ev[i].tick, s->ev[i].msg, us };
        }
    return 0;
}

static int smpte(struct seq *s) { return (s->division & 0x8000) != 0; }

static u64 us_at(struct seq *s, u32 tick)
{
    if (smpte(s)) {
        u32 fps = (u32)(-(signed char)(s->division >> 8)), tpf = s->division & 0xFF;
        if (fps == 29)
            fps = 30;
        return fps && tpf ? (u64)tick * 1000000 / (fps * tpf) : 0;
    }
    struct tempo *t = s->tm;
    for (u32 i = 1; i < s->ntm && s->tm[i].tick <= tick; i++)
        t = &s->tm[i];
    return t->us + (u64)(tick - t->tick) * t->tempo / s->division;
}

static u32 tick_at(struct seq *s, u64 us)
{
    if (smpte(s)) {
        u32 lo = 0, hi = s->len;        /* few such files: a search will do */
        while (lo < hi) {
            u32 m = lo + (hi - lo + 1) / 2;
            if (us_at(s, m) <= us)
                lo = m;
            else
                hi = m - 1;
        }
        return lo;
    }
    struct tempo *t = s->tm;
    for (u32 i = 1; i < s->ntm && s->tm[i].us <= us; i++)
        t = &s->tm[i];
    return t->tick + (u32)((us - t->us) * s->division / t->tempo);
}

/* waveaudio: the time format to bytes and back */
static u32 wave_in(struct seq *s, u32 v)
{
    u32 al = s->wf.nBlockAlign;
    u64 b = s->fmt == MCI_FORMAT_BYTES ? v / al * al : s->fmt == MCI_FORMAT_SAMPLES ? (u64)v * al
            : (u64)v * s->wf.nSamplesPerSec / 1000 * al;
    return b > 0xFFFFFFFFu ? 0xFFFFFFFFu : (u32)b;
}

static u32 wave_out(struct seq *s, u32 b)
{
    u32 al = s->wf.nBlockAlign;
    if (!al)
        return 0;
    return s->fmt == MCI_FORMAT_BYTES ? b : s->fmt == MCI_FORMAT_SAMPLES ? b / al
           : (u32)((u64)(b / al) * 1000 / s->wf.nSamplesPerSec);
}

static u32 to_ticks(struct seq *s, u32 v)
{
    if (s->wave)
        return s->data ? wave_in(s, v) : 0;
    if (s->fmt == MCI_SEQ_FORMAT_SONGPTR && !smpte(s))
        return (u32)((u64)v * s->division / 4);
    return tick_at(s, (u64)v * 1000);
}

static u32 from_ticks(struct seq *s, u32 t)
{
    if (s->wave)
        return wave_out(s, t);
    if (s->fmt == MCI_SEQ_FORMAT_SONGPTR && !smpte(s))
        return (u32)(((u64)t * 4 + s->division / 2) / s->division);
    return (u32)((us_at(s, t) + 500) / 1000);
}

static void unload(struct seq *s)
{
    if (s->ev)
        for (u32 i = 0; i < s->nev; i++)
            if (s->ev[i].kind == E_SYSEX)
                release((void *)(UINT_PTR)s->ev[i].aux);
    release(s->ev);
    release(s->tm);
    release(s->data);
    s->ev = NULL;
    s->tm = NULL;
    s->data = NULL;
    s->nev = s->ntm = 0;
}

/* RIFF WAVE: the format, then the data; PCM only, as waveOut plays */
static MCIERROR parse_wave(struct seq *s)
{
    const u8 *p = s->data;
    u32 at = 12, end = s->size, have_fmt = 0;
    if (end < 12 || memcmp(p, "RIFF", 4) || memcmp(p + 8, "WAVE", 4))
        return MCIERR_INVALID_FILE;
    while (at + 8 <= end) {
        u32 n = le32(p + at + 4), body = at + 8;
        if (n > end - body)
            n = end - body;
        if (!memcmp(p + at, "fmt ", 4) && n >= 16) {
            memcpy(&s->wf, p + body, 16);
            s->wf.cbSize = 0;
            have_fmt = 1;
        } else if (!memcmp(p + at, "data", 4) && have_fmt) {
            const WAVEFORMATEX *f = &s->wf;
            if (f->wFormatTag != WAVE_FORMAT_PCM || !f->nBlockAlign || !f->nSamplesPerSec)
                return MCIERR_INVALID_FILE;
            s->pcm = p + body;
            s->len = n / f->nBlockAlign * f->nBlockAlign;
            return 0;
        }
        at = body + ((n + 1) & ~1u);
    }
    return MCIERR_INVALID_FILE;
}

static MCIERROR load(struct seq *s, const char *path)
{
    HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE)
        return MCIERR_FILE_NOT_FOUND;
    DWORD n = GetFileSize(f, NULL), got = 0;
    s->data = n != INVALID_FILE_SIZE && n ? alloc(n) : NULL;
    if (!s->data || !ReadFile(f, s->data, n, &got, NULL) || got != n) {
        CloseHandle(f);
        unload(s);
        return s->data ? MCIERR_INVALID_FILE : MCIERR_OUT_OF_MEMORY;
    }
    CloseHandle(f);
    s->size = n;
    MCIERROR r = s->wave ? parse_wave(s) : parse(s);
    if (r)
        unload(s);
    return r;
}

/* ------------------------------------------------------------ playing */

static u32 now_tick(struct seq *s)
{
    if (s->wave) {
        if (s->mode == MCI_MODE_STOP || !s->wo)
            return s->pos;
        MMTIME t = { .wType = TIME_BYTES };
        waveOutGetPosition(s->wo, &t, sizeof t);
        u32 b = s->pos + t.u.cb / s->wf.nBlockAlign * s->wf.nBlockAlign;
        return b < s->to ? b : s->to;
    }
    if (s->mode == MCI_MODE_STOP || !s->st)
        return s->pos;
    MMTIME t = { .wType = TIME_MS };
    midiStreamPosition(s->st, &t, sizeof t);
    u32 k = tick_at(s, us_at(s, s->pos) + (u64)t.u.ms * 1000);
    return k < s->to ? k : s->to;
}

static void close_stream(struct seq *s)
{
    if (s->wo) {
        HWAVEOUT wo = s->wo;
        s->wo = NULL;                   /* the headers waveOutReset gives back are not ours any more */
        waveOutReset(wo);
        waveOutUnprepareHeader(wo, &s->wh, sizeof s->wh);
        waveOutClose(wo);
    }
    if (!s->st)
        return;
    HMIDISTRM st = s->st;
    s->st = NULL;
    midiStreamStop(st);
    midiOutUnprepareHeader((HMIDIOUT)st, &s->hdr, sizeof s->hdr);
    midiStreamClose(st);
    release(s->buf);
    s->buf = NULL;
}

/* through to the end of the play */
static void ended(struct seq *s)
{
    s->mode = MCI_MODE_STOP;
    s->pos = s->to;
    close_stream(s);
    if (s->owed) {
        s->owed = 0;
        post(s->wnd, MCI_NOTIFY_SUCCESSFUL, s->id);
    }
    if (s->autoclose) {
        unload(s);
        mci_id_free(s->id);
        s->id = 0;
    }
}

static void CALLBACK seq_cb(HMIDISTRM h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    struct seq *s = (struct seq *)inst;
    if (msg == MOM_DONE && s->id && s->st == h && s->mode != MCI_MODE_STOP)
        ended(s);
}

static void CALLBACK wave_cb(HWAVEOUT h, UINT msg, DWORD_PTR inst, DWORD_PTR p1, DWORD_PTR p2)
{
    struct seq *s = (struct seq *)inst;
    if (msg == WOM_DONE && s->id && s->wo == h && s->mode != MCI_MODE_STOP)
        ended(s);
}

static MCIERROR play_wave(struct seq *s, u32 from, u32 to)
{
    close_stream(s);
    s->pos = from;
    s->to = to;
    if (from == to) {                   /* nothing to play: done now */
        s->mode = MCI_MODE_PLAY;
        ended(s);
        return 0;
    }
    MMRESULT r = waveOutOpen(&s->wo, WAVE_MAPPER, &s->wf, (DWORD_PTR)wave_cb, (DWORD_PTR)s, CALLBACK_FUNCTION);
    if (r) {
        s->wo = NULL;
        return r == MMSYSERR_ALLOCATED ? MCIERR_WAVE_OUTPUTSINUSE : MCIERR_WAVE_OUTPUTSUNSUITABLE;
    }
    memset(&s->wh, 0, sizeof s->wh);
    s->wh.lpData = (LPSTR)(s->pcm + from);
    s->wh.dwBufferLength = to - from;
    waveOutPrepareHeader(s->wo, &s->wh, sizeof s->wh);
    s->mode = MCI_MODE_PLAY;
    waveOutWrite(s->wo, &s->wh, sizeof s->wh);
    return 0;
}

static void pause_(struct seq *s)
{
    if (s->wo)
        waveOutPause(s->wo);
    else
        midiStreamPause(s->st);
}

static void restart(struct seq *s)
{
    if (s->wo)
        waveOutRestart(s->wo);
    else
        midiStreamRestart(s->st);
}

static void put_ev(u8 **o, u32 delta, u32 ev, const u8 *ld, u32 ll)
{
    DWORD *d = (DWORD *)*o;
    d[0] = delta;
    d[1] = 0;
    d[2] = ev;
    *o += 12;
    if (ev & MEVT_F_LONG) {
        memcpy(*o, ld, ll);
        *o += (ll + 3) & ~3u;
    }
}

static MCIERROR play(struct seq *s, u32 from, u32 to)
{
    if (s->wave)
        return play_wave(s, from, to);
    close_stream(s);
    s->pos = from;
    s->to = to;
    /* what comes before the start sets the scene; notes do not */
    u32 size = 12;
    for (u32 i = 0; i < s->nev && s->ev[i].tick < to; i++) {
        struct ev *e = &s->ev[i];
        if (e->tick < from && e->kind == E_SHORT && (e->msg & 0xE0) == 0x80)
            continue;
        size += 12 + (e->kind == E_SYSEX ? (e->msg + 3) & ~3u : 0);
    }
    s->buf = alloc(size);
    if (!s->buf)
        return MCIERR_OUT_OF_MEMORY;
    u8 *o = s->buf;
    u32 last = from;
    for (u32 i = 0; i < s->nev && s->ev[i].tick < to; i++) {
        struct ev *e = &s->ev[i];
        if (e->tick < from && e->kind == E_SHORT && (e->msg & 0xE0) == 0x80)
            continue;
        u32 delta = e->tick > last ? e->tick - last : 0;
        if (e->tick > last)
            last = e->tick;
        if (e->kind == E_SHORT)
            put_ev(&o, delta, MEVT_SHORTMSG << 24 | e->msg, NULL, 0);
        else if (e->kind == E_TEMPO)
            put_ev(&o, delta, (u32)MEVT_TEMPO << 24 | e->msg, NULL, 0);
        else
            put_ev(&o, delta, MEVT_F_LONG | e->msg, (const u8 *)(UINT_PTR)e->aux, e->msg);
    }
    put_ev(&o, to > last ? to - last : 0, (u32)MEVT_NOP << 24, NULL, 0);    /* the rest of the song */

    UINT id = MIDI_MAPPER;
    MMRESULT r = midiStreamOpen(&s->st, &id, 1, (DWORD_PTR)seq_cb, (DWORD_PTR)s, CALLBACK_FUNCTION);
    if (r) {
        s->st = NULL;
        release(s->buf);
        s->buf = NULL;
        return r == MMSYSERR_ALLOCATED ? MCIERR_SEQ_PORT_INUSE : MCIERR_SEQ_NOMIDIPRESENT;
    }
    if (!smpte(s)) {
        MIDIPROPTIMEDIV td = { sizeof td, s->division };
        midiStreamProperty(s->st, (LPBYTE)&td, MIDIPROP_SET | MIDIPROP_TIMEDIV);
    }
    MIDIPROPTEMPO tp = { sizeof tp, 500000 };
    midiStreamProperty(s->st, (LPBYTE)&tp, MIDIPROP_SET | MIDIPROP_TEMPO);
    memset(&s->hdr, 0, sizeof s->hdr);
    s->hdr.lpData = (LPSTR)s->buf;
    s->hdr.dwBufferLength = s->hdr.dwBytesRecorded = (DWORD)(o - s->buf);
    midiOutPrepareHeader((HMIDIOUT)s->st, &s->hdr, sizeof s->hdr);
    midiStreamOut(s->st, &s->hdr, sizeof s->hdr);
    s->mode = MCI_MODE_PLAY;
    midiStreamRestart(s->st);
    return 0;
}

static void stop(struct seq *s)
{
    if (s->mode != MCI_MODE_STOP) {
        s->pos = now_tick(s);
        s->mode = MCI_MODE_STOP;
    }
    close_stream(s);
}

PROCESS_END void mci_process_end(DWORD pid)
{
    for (int i = 0; i < MAX_MCI; i++)
        if (seq[i].id && seq[i].pid == pid)
            mci_id_free(seq[i].id), seq[i].id = 0;              /* the heap and the stream go with the process */
    mcidrv_process_end(pid);
    mcicda_process_end(pid);
}

/* ------------------------------------------------------- the commands */

static int is_midi_name(const char *f)
{
    const char *x = NULL;
    for (const char *p = f; *p; p++)
        if (*p == '.')
            x = p;
    return x && (!stricmp_(x, ".mid") || !stricmp_(x, ".midi") || !stricmp_(x, ".rmi") || !stricmp_(x, ".kar"));
}

static int is_wave_name(const char *f)
{
    const char *x = NULL;
    for (const char *p = f; *p; p++)
        if (*p == '.')
            x = p;
    return x && !stricmp_(x, ".wav");
}

static MCIERROR do_open(DWORD f, MCI_OPEN_PARMSA *o)
{
    if (!o)
        return MCIERR_NULL_PARAMETER_BLOCK;
    int wave;
    if (f & MCI_OPEN_TYPE) {
        int ok;
        if (f & MCI_OPEN_TYPE_ID) {
            WORD t = LOWORD((DWORD_PTR)o->lpstrDeviceType);
            ok = t == MCI_DEVTYPE_SEQUENCER || t == MCI_DEVTYPE_WAVEFORM_AUDIO;
            wave = t == MCI_DEVTYPE_WAVEFORM_AUDIO;
        } else {
            wave = o->lpstrDeviceType && !stricmp_(o->lpstrDeviceType, "waveaudio");
            ok = wave || (o->lpstrDeviceType && !stricmp_(o->lpstrDeviceType, "sequencer"));
        }
        if (!ok)
            return MCIERR_DEVICE_NOT_INSTALLED;
    } else if (f & MCI_OPEN_ELEMENT && o->lpstrElementName && is_midi_name(o->lpstrElementName)) {
        wave = 0;
    } else if (f & MCI_OPEN_ELEMENT && o->lpstrElementName && is_wave_name(o->lpstrElementName)) {
        wave = 1;
    } else {
        return MCIERR_DEVICE_NOT_INSTALLED;
    }
    if (f & MCI_OPEN_ALIAS && o->lpstrAlias)
        for (int i = 0; i < MAX_MCI; i++)
            if (seq[i].id && seq[i].pid == me() && !stricmp_(seq[i].alias, o->lpstrAlias))
                return MCIERR_DUPLICATE_ALIAS;
    struct seq *s = NULL;
    for (int i = 0; i < MAX_MCI && !s; i++)
        if (!seq[i].id)
            s = &seq[i];
    if (!s)
        return MCIERR_OUT_OF_MEMORY;
    memset(s, 0, sizeof *s);
    s->pid = me();
    s->wave = (u8)wave;
    if (f & MCI_OPEN_ELEMENT && o->lpstrElementName && o->lpstrElementName[0]) {
        MCIERROR r = load(s, o->lpstrElementName);
        if (r)
            return r;
        strncpy_(s->file, o->lpstrElementName, sizeof s->file);
    }
    strncpy_(s->alias, f & MCI_OPEN_ALIAS && o->lpstrAlias ? o->lpstrAlias : s->file[0] ? s->file
                       : wave ? "waveaudio" : "sequencer", sizeof s->alias);
    s->fmt = s->data && !wave && !smpte(s) ? MCI_SEQ_FORMAT_SONGPTR : MCI_FORMAT_MILLISECONDS;
    s->mode = MCI_MODE_STOP;
    s->id = mci_id_new();
    if (!s->id) {
        unload(s);
        return MCIERR_OUT_OF_MEMORY;
    }
    o->wDeviceID = s->id;
    done_now(s, f, o->dwCallback);
    return 0;
}

static MCIERROR do_close(struct seq *s, DWORD f, DWORD_PTR cb)
{
    stop(s);
    owe(s, 0, 0, MCI_NOTIFY_ABORTED);
    done_now(s, f, cb);
    unload(s);
    mci_id_free(s->id);
    s->id = 0;
    return 0;
}

static MCIDEVICEID by_name(const char *n);

static MCIERROR cmd(MCIDEVICEID id, UINT m, DWORD f, DWORD_PTR p)
{
    if (m == MCI_OPEN) {
        MCI_OPEN_PARMSA *o = (MCI_OPEN_PARMSA *)p;
        char type[64];
        if (!o)
            return MCIERR_NULL_PARAMETER_BLOCK;
        mci_open_type(f, o, type, sizeof type);
        if (!type[0])
            return f & MCI_OPEN_TYPE ? MCIERR_DEVICE_NOT_INSTALLED : MCIERR_EXTENSION_NOT_FOUND;
        if (f & MCI_OPEN_ALIAS && o->lpstrAlias && by_name(o->lpstrAlias))
            return MCIERR_DUPLICATE_ALIAS;
        if (!stricmp_(type, "sequencer") || !stricmp_(type, "waveaudio"))
            return do_open(f, o);
        if (!stricmp_(type, "cdaudio"))
            return mcicda_open(f, o);
        return mcidrv_open(f, o, type);
    }
    if (m == MCI_BREAK && !mcidrv_owns(id))   /* our own devices: waits end with the play */
        return dev(id) || mcicda_owns(id) ? 0 : MCIERR_INVALID_DEVICE_ID;
    if (m == MCI_CLOSE && id == MCI_ALL_DEVICE_ID) {
        for (int i = 0; i < MAX_MCI; i++)
            if (seq[i].id && seq[i].pid == me())
                do_close(&seq[i], 0, 0);
        mcidrv_close_all();
        mcicda_close_all();
        return 0;
    }
    if (mcidrv_owns(id))
        return mcidrv_cmd(id, m, f, p, 0);
    if (mcicda_owns(id))
        return mcicda_cmd(id, m, f, p);
    struct seq *s = dev(id);
    if (!s)
        return MCIERR_INVALID_DEVICE_ID;
    DWORD_PTR cb = p ? ((MCI_GENERIC_PARMS *)p)->dwCallback : 0;
    if (f & MCI_NOTIFY && !p)
        return MCIERR_NULL_PARAMETER_BLOCK;
    switch (m) {
    case MCI_CLOSE:
        return do_close(s, f, cb);
    case MCI_PLAY: {
        if (!s->data)
            return MCIERR_UNSUPPORTED_FUNCTION;
        MCI_PLAY_PARMS *pp = (MCI_PLAY_PARMS *)p;
        u32 from = f & MCI_FROM && pp ? to_ticks(s, pp->dwFrom) : now_tick(s);
        u32 to = f & MCI_TO && pp ? to_ticks(s, pp->dwTo) : s->len;
        if (from > s->len || to > s->len || to < from)
            return MCIERR_OUTOFRANGE;
        if (s->mode == MCI_MODE_PAUSE && !(f & (MCI_FROM | MCI_TO))) {
            owe(s, f, cb, 0);           /* play while paused: go on */
            s->mode = MCI_MODE_PLAY;
            restart(s);
        } else {
            owe(s, f, cb, MCI_NOTIFY_ABORTED);
            MCIERROR r = play(s, from, to);
            if (r) {
                s->owed = 0;
                return r;
            }
        }
        if (f & MCI_WAIT)
            while (s->id && s->mode == MCI_MODE_PLAY)
                Sleep(10);              /* the pump plays meanwhile */
        return 0;
    }
    case MCI_STOP:
        stop(s);
        owe(s, 0, 0, MCI_NOTIFY_ABORTED);
        done_now(s, f, cb);
        return 0;
    case MCI_PAUSE:
        if (s->mode == MCI_MODE_PLAY) {
            pause_(s);
            s->mode = MCI_MODE_PAUSE;
        }
        done_now(s, f, cb);
        return 0;
    case MCI_RESUME:
        if (s->mode == MCI_MODE_PAUSE) {
            s->mode = MCI_MODE_PLAY;
            restart(s);
        }
        done_now(s, f, cb);
        return 0;
    case MCI_SEEK: {
        MCI_SEEK_PARMS *sp = (MCI_SEEK_PARMS *)p;
        u32 t = f & MCI_SEEK_TO_START ? 0 : f & MCI_SEEK_TO_END ? s->len : sp && f & MCI_TO ? to_ticks(s, sp->dwTo) : ~0u;
        if (t == ~0u)
            return MCIERR_MISSING_PARAMETER;
        if (t > s->len)
            return MCIERR_OUTOFRANGE;
        stop(s);
        owe(s, 0, 0, MCI_NOTIFY_ABORTED);
        s->pos = t;
        done_now(s, f, cb);
        return 0;
    }
    case MCI_SET: {
        MCI_SET_PARMS *sp = (MCI_SET_PARMS *)p;
        if (f & MCI_SET_TIME_FORMAT) {
            if (!sp)
                return MCIERR_NULL_PARAMETER_BLOCK;
            DWORD tf = sp->dwTimeFormat;
            if (tf != MCI_FORMAT_MILLISECONDS &&
                (s->wave ? tf != MCI_FORMAT_BYTES && tf != MCI_FORMAT_SAMPLES : tf != MCI_SEQ_FORMAT_SONGPTR || smpte(s)))
                return MCIERR_BAD_TIME_FORMAT;
            s->fmt = sp->dwTimeFormat;
        } else if (f & ~(MCI_NOTIFY | MCI_WAIT)) {
            return MCIERR_UNSUPPORTED_FUNCTION;
        }
        done_now(s, f, cb);
        return 0;
    }
    case MCI_STATUS: {
        MCI_STATUS_PARMS *sp = (MCI_STATUS_PARMS *)p;
        if (!sp)
            return MCIERR_NULL_PARAMETER_BLOCK;
        if (!(f & MCI_STATUS_ITEM))
            return MCIERR_MISSING_PARAMETER;
        DWORD i = sp->dwItem;
        if (s->wave && i >= MCI_WAVE_STATUS_FORMATTAG && i <= MCI_WAVE_STATUS_BITSPERSAMPLE) {
            if (!s->data)               /* the device-specific items share their numbers */
                return MCIERR_UNSUPPORTED_FUNCTION;
            const WAVEFORMATEX *w = &s->wf;
            sp->dwReturn = i == MCI_WAVE_STATUS_FORMATTAG ? w->wFormatTag : i == MCI_WAVE_STATUS_CHANNELS ? w->nChannels
                           : i == MCI_WAVE_STATUS_SAMPLESPERSEC ? w->nSamplesPerSec
                           : i == MCI_WAVE_STATUS_AVGBYTESPERSEC ? w->nAvgBytesPerSec
                           : i == MCI_WAVE_STATUS_BLOCKALIGN ? w->nBlockAlign : w->wBitsPerSample;
            done_now(s, f, cb);
            return 0;
        }
        switch (i) {
        case MCI_STATUS_LENGTH: sp->dwReturn = from_ticks(s, s->len); break;
        case MCI_STATUS_POSITION: sp->dwReturn = f & MCI_STATUS_START ? 0 : from_ticks(s, now_tick(s)); break;
        case MCI_STATUS_NUMBER_OF_TRACKS: sp->dwReturn = 1; break;
        case MCI_STATUS_CURRENT_TRACK: sp->dwReturn = 1; break;
        case MCI_STATUS_MODE: sp->dwReturn = s->data ? s->mode : MCI_MODE_NOT_READY; break;
        case MCI_STATUS_MEDIA_PRESENT: sp->dwReturn = s->data != NULL; break;
        case MCI_STATUS_READY: sp->dwReturn = TRUE; break;
        case MCI_STATUS_TIME_FORMAT: sp->dwReturn = s->fmt; break;
        case MCI_SEQ_STATUS_TEMPO:      /* beats a minute */
            if (s->wave)
                return MCIERR_UNSUPPORTED_FUNCTION;
            sp->dwReturn = s->tm ? 60000000 / s->tm[0].tempo : 120;
            break;
        case MCI_SEQ_STATUS_DIVTYPE:
            if (s->wave)
                return MCIERR_UNSUPPORTED_FUNCTION;
            sp->dwReturn = smpte(s) ? MCI_SEQ_DIV_SMPTE_30 : MCI_SEQ_DIV_PPQN;
            break;
        default:
            return MCIERR_UNSUPPORTED_FUNCTION;
        }
        done_now(s, f, cb);
        return 0;
    }
    case MCI_GETDEVCAPS: {
        MCI_GETDEVCAPS_PARMS *gp = (MCI_GETDEVCAPS_PARMS *)p;
        if (!gp)
            return MCIERR_NULL_PARAMETER_BLOCK;
        switch (gp->dwItem) {
        case MCI_GETDEVCAPS_DEVICE_TYPE: gp->dwReturn = s->wave ? MCI_DEVTYPE_WAVEFORM_AUDIO : MCI_DEVTYPE_SEQUENCER; break;
        case MCI_GETDEVCAPS_HAS_AUDIO:
        case MCI_GETDEVCAPS_USES_FILES:
        case MCI_GETDEVCAPS_COMPOUND_DEVICE:
        case MCI_GETDEVCAPS_CAN_PLAY: gp->dwReturn = TRUE; break;
        case MCI_GETDEVCAPS_CAN_RECORD:
        case MCI_GETDEVCAPS_HAS_VIDEO:
        case MCI_GETDEVCAPS_CAN_EJECT:
        case MCI_GETDEVCAPS_CAN_SAVE: gp->dwReturn = FALSE; break;
        default: return MCIERR_UNSUPPORTED_FUNCTION;
        }
        done_now(s, f, cb);
        return 0;
    }
    case MCI_INFO: {
        MCI_INFO_PARMSA *ip = (MCI_INFO_PARMSA *)p;
        if (!ip || !ip->lpstrReturn || !ip->dwRetSize)
            return MCIERR_NULL_PARAMETER_BLOCK;
        if (f & MCI_INFO_PRODUCT)
            strncpy_(ip->lpstrReturn, s->wave ? "win98rw wave audio" : "win98rw MIDI sequencer", ip->dwRetSize);
        else if (f & MCI_INFO_FILE)
            strncpy_(ip->lpstrReturn, s->file, ip->dwRetSize);
        else
            return MCIERR_MISSING_PARAMETER;
        done_now(s, f, cb);
        return 0;
    }
    }
    return MCIERR_UNSUPPORTED_FUNCTION;
}

EXPORT MCIERROR WINAPI mciSendCommandA(MCIDEVICEID id, UINT m, DWORD_PTR f, DWORD_PTR p)
{
    return cmd(id, m, (DWORD)f, p);
}

/* the strings of MCI_OPEN and MCI_INFO are wide; the rest is the same */
EXPORT MCIERROR WINAPI mciSendCommandW(MCIDEVICEID id, UINT m, DWORD_PTR f, DWORD_PTR p)
{
    if (m != MCI_OPEN && mcidrv_owns(id))
        return mcidrv_cmd(id, m, (DWORD)f, p, 1);
    if (m == MCI_OPEN && p) {
        MCI_DGV_OPEN_PARMSW *w = (MCI_DGV_OPEN_PARMSW *)p;
        char type[64], el[MAX_PATH], al[64];
        MCI_DGV_OPEN_PARMSA a = { w->dwCallback, 0, NULL, NULL, NULL, 0, NULL };
        if (f & (MCI_DGV_OPEN_WS | MCI_DGV_OPEN_PARENT))
            a.dwStyle = w->dwStyle, a.hWndParent = w->hWndParent;
        if (f & MCI_OPEN_TYPE_ID)
            a.lpstrDeviceType = (LPSTR)w->lpstrDeviceType;
        else if (w->lpstrDeviceType)
            ansi_from(type, w->lpstrDeviceType, sizeof type), a.lpstrDeviceType = type;
        if (w->lpstrElementName)
            ansi_from(el, w->lpstrElementName, sizeof el), a.lpstrElementName = el;
        if (w->lpstrAlias)
            ansi_from(al, w->lpstrAlias, sizeof al), a.lpstrAlias = al;
        MCIERROR r = cmd(id, m, (DWORD)f, (DWORD_PTR)&a);
        w->wDeviceID = a.wDeviceID;
        return r;
    }
    if (m == MCI_INFO && p) {
        MCI_INFO_PARMSW *w = (MCI_INFO_PARMSW *)p;
        char b[MAX_PATH];
        MCI_INFO_PARMSA a = { w->dwCallback, b, sizeof b };
        MCIERROR r = cmd(id, m, (DWORD)f, (DWORD_PTR)&a);
        if (!r && w->lpstrReturn)
            wide_from(w->lpstrReturn, b, w->dwRetSize);
        return r;
    }
    return cmd(id, m, (DWORD)f, p);
}

/* ------------------------------------------------- the command strings */

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int eq(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (lower(*a) != lower(*b))
            return 0;
    return !*a && !*b;
}

static u32 tokens(char *s, char **t, u32 max)
{
    u32 n = 0;
    while (*s && n < max) {
        while (*s == ' ' || *s == '\t')
            s++;
        if (!*s)
            break;
        if (*s == '"') {
            t[n++] = ++s;
            while (*s && *s != '"')
                s++;
        } else {
            t[n++] = s;
            while (*s && *s != ' ' && *s != '\t')
                s++;
        }
        if (*s)
            *s++ = 0;
    }
    return n;
}

static int dot(const char *s)
{
    for (; *s; s++)
        if (*s == '.' || *s == '\\')
            return 1;
    return 0;
}

static int number(const char *s, DWORD *v)
{
    u32 r = 0;
    if (!*s)
        return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return 0;
        r = r * 10 + (u32)(*s - '0');
    }
    *v = r;
    return 1;
}

static MCIDEVICEID by_name(const char *n)
{
    for (int i = 0; i < MAX_MCI; i++)
        if (seq[i].id && seq[i].pid == me() && (eq(seq[i].alias, n) || eq(seq[i].file, n)))
            return seq[i].id;
    MCIDEVICEID id = mcidrv_by_name(n);
    return id ? id : mcicda_by_name(n);
}

EXPORT MCIDEVICEID WINAPI mciGetDeviceIDA(LPCSTR n)
{
    if (!n)
        return 0;
    return eq(n, "all") ? MCI_ALL_DEVICE_ID : by_name(n);
}

EXPORT MCIDEVICEID WINAPI mciGetDeviceIDW(LPCWSTR n)
{
    char a[MAX_PATH];
    if (!n)
        return 0;
    ansi_from(a, n, sizeof a);
    return mciGetDeviceIDA(a);
}

static const char *mode_name(DWORD m)
{
    switch (m) {
    case MCI_MODE_PLAY: return "playing";
    case MCI_MODE_PAUSE: return "paused";
    case MCI_MODE_NOT_READY: return "not ready";
    default: return "stopped";
    }
}

static MCIERROR command(MCIDEVICEID id, char **t, u32 n, DWORD f, HWND cbw, char *out, u32 on);

EXPORT MCIERROR WINAPI mciSendStringA(LPCSTR cmdline, LPSTR ret, UINT rn, HWND cbw)
{
    if (ret && rn)
        ret[0] = 0;
    if (!cmdline)
        return MCIERR_MISSING_COMMAND_STRING;
    char line[512], *t[16];
    strncpy_(line, cmdline, sizeof line);
    u32 n = tokens(line, t, 16);
    if (n < 2)
        return n ? MCIERR_MISSING_DEVICE_NAME : MCIERR_MISSING_COMMAND_STRING;
    DWORD f = 0;
    char out[MAX_PATH] = "";
    for (u32 i = 2; i < n; i++) {       /* wait and notify go anywhere */
        if (eq(t[i], "wait"))
            f |= MCI_WAIT, t[i] = "";
        else if (eq(t[i], "notify"))
            f |= MCI_NOTIFY, t[i] = "";
    }
    MCIERROR r;
    if (eq(t[0], "open")) {
        MCI_DGV_OPEN_PARMSA o = { (DWORD_PTR)cbw, 0, NULL, NULL, NULL, 0, NULL };
        char *bang = NULL;
        for (char *p = t[1]; *p; p++)
            if (*p == '!')
                bang = p;
        if (bang) {                     /* type!file */
            *bang = 0;
            o.lpstrDeviceType = t[1];
            o.lpstrElementName = bang + 1;
            f |= MCI_OPEN_TYPE | MCI_OPEN_ELEMENT;
        } else if (!dot(t[1])) {        /* a device type: "open avivideo" */
            o.lpstrDeviceType = t[1];
            f |= MCI_OPEN_TYPE;
        } else {
            o.lpstrElementName = t[1];
            f |= MCI_OPEN_ELEMENT;
        }
        for (u32 i = 2; i + 1 < n; i++) {
            if (eq(t[i], "type"))
                o.lpstrDeviceType = t[++i], f |= MCI_OPEN_TYPE;
            else if (eq(t[i], "alias"))
                o.lpstrAlias = t[++i], f |= MCI_OPEN_ALIAS;
            else if (eq(t[i], "style")) {
                DWORD v;
                const char *w = t[++i];
                o.dwStyle = eq(w, "child") ? WS_CHILD : eq(w, "popup") ? WS_POPUP : eq(w, "overlapped") ? WS_OVERLAPPEDWINDOW
                          : number(w, &v) ? v : 0;
                f |= MCI_DGV_OPEN_WS;
            } else if (eq(t[i], "parent")) {
                DWORD v;
                if (number(t[++i], &v))
                    o.hWndParent = (HWND)(DWORD_PTR)v, f |= MCI_DGV_OPEN_PARENT;
            }
        }
        r = cmd(0, MCI_OPEN, f, (DWORD_PTR)&o);
        if (!r)
            snprintf_(out, sizeof out, "%u", o.wDeviceID);
    } else {
        MCIDEVICEID id = eq(t[1], "all") ? MCI_ALL_DEVICE_ID : by_name(t[1]);
        struct seq *auto_s = NULL;
        if (!id && (is_midi_name(t[1]) || is_wave_name(t[1])) && !eq(t[0], "close")) {
            /* a file nobody opened: open it for this command */
            MCI_OPEN_PARMSA o = { 0, 0, NULL, t[1], NULL };
            r = cmd(0, MCI_OPEN, MCI_OPEN_ELEMENT, (DWORD_PTR)&o);
            if (r)
                return r;
            id = o.wDeviceID;
            auto_s = dev(id);
        }
        if (!id)
            return MCIERR_INVALID_DEVICE_NAME;
        r = command(id, t, n, f, cbw, out, sizeof out);
        if (auto_s && auto_s->id == id) {
            if (auto_s->mode == MCI_MODE_PLAY)
                auto_s->autoclose = 1;  /* closes at the end of the play */
            else
                cmd(id, MCI_CLOSE, 0, 0);
        }
    }
    if (!r && ret && rn)
        strncpy_(ret, out, rn);
    return r;
}

/* a command string on an open device */
static MCIERROR command(MCIDEVICEID id, char **t, u32 n, DWORD f, HWND cbw, char *out, u32 on)
{
    MCIERROR r;
    {
        const char *c = t[0];
        if (mcidrv_owns(id)) {
            r = mcidrv_string(id, t, n, f, out, on, cbw);
        } else if (mcicda_owns(id)) {
            r = mcicda_string(id, t, n, f, out, on, cbw);
        } else if (eq(c, "close")) {
            MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
            r = cmd(id, MCI_CLOSE, f, (DWORD_PTR)&g);
        } else if (id == MCI_ALL_DEVICE_ID) {
            return MCIERR_CANNOT_USE_ALL;
        } else if (eq(c, "play")) {
            MCI_PLAY_PARMS pp = { (DWORD_PTR)cbw, 0, 0 };
            for (u32 i = 2; i + 1 < n; i++) {
                if (eq(t[i], "from") && number(t[i + 1], &pp.dwFrom))
                    f |= MCI_FROM, i++;
                else if (eq(t[i], "to") && number(t[i + 1], &pp.dwTo))
                    f |= MCI_TO, i++;
            }
            r = cmd(id, MCI_PLAY, f, (DWORD_PTR)&pp);
        } else if (eq(c, "stop") || eq(c, "pause") || eq(c, "resume")) {
            MCI_GENERIC_PARMS g = { (DWORD_PTR)cbw };
            r = cmd(id, eq(c, "stop") ? MCI_STOP : eq(c, "pause") ? MCI_PAUSE : MCI_RESUME, f, (DWORD_PTR)&g);
        } else if (eq(c, "seek")) {
            MCI_SEEK_PARMS sp = { (DWORD_PTR)cbw, 0 };
            if (n > 3 && eq(t[2], "to") && eq(t[3], "start"))
                f |= MCI_SEEK_TO_START;
            else if (n > 3 && eq(t[2], "to") && eq(t[3], "end"))
                f |= MCI_SEEK_TO_END;
            else if (n > 3 && eq(t[2], "to") && number(t[3], &sp.dwTo))
                f |= MCI_TO;
            r = cmd(id, MCI_SEEK, f, (DWORD_PTR)&sp);
        } else if (eq(c, "set")) {
            MCI_SET_PARMS sp = { (DWORD_PTR)cbw, 0, 0 };
            if (n > 4 && eq(t[2], "time") && eq(t[3], "format")) {
                f |= MCI_SET_TIME_FORMAT;
                if (eq(t[4], "ms") || eq(t[4], "milliseconds"))
                    sp.dwTimeFormat = MCI_FORMAT_MILLISECONDS;
                else if (eq(t[4], "songpointer") || (n > 5 && eq(t[4], "song") && eq(t[5], "pointer")))
                    sp.dwTimeFormat = MCI_SEQ_FORMAT_SONGPTR;
                else if (eq(t[4], "bytes"))
                    sp.dwTimeFormat = MCI_FORMAT_BYTES;
                else if (eq(t[4], "samples"))
                    sp.dwTimeFormat = MCI_FORMAT_SAMPLES;
                else
                    return MCIERR_BAD_TIME_FORMAT;
            } else {
                return MCIERR_UNSUPPORTED_FUNCTION;
            }
            r = cmd(id, MCI_SET, f, (DWORD_PTR)&sp);
        } else if (eq(c, "status")) {
            MCI_STATUS_PARMS sp = { (DWORD_PTR)cbw, 0, 0, 0 };
            const char *a = n > 2 ? t[2] : "", *b = n > 3 ? t[3] : "";
            f |= MCI_STATUS_ITEM;
            int kind = 0;               /* 0 number, 1 mode, 2 bool, 3 time format */
            if (eq(a, "mode"))
                sp.dwItem = MCI_STATUS_MODE, kind = 1;
            else if (eq(a, "length"))
                sp.dwItem = MCI_STATUS_LENGTH;
            else if (eq(a, "position")) {
                sp.dwItem = MCI_STATUS_POSITION;
                if (eq(b, "start"))
                    f |= MCI_STATUS_START;
            } else if (eq(a, "ready"))
                sp.dwItem = MCI_STATUS_READY, kind = 2;
            else if (eq(a, "media") && eq(b, "present"))
                sp.dwItem = MCI_STATUS_MEDIA_PRESENT, kind = 2;
            else if (eq(a, "time") && eq(b, "format"))
                sp.dwItem = MCI_STATUS_TIME_FORMAT, kind = 3;
            else if (eq(a, "number") && n > 4 && eq(t[4], "tracks"))
                sp.dwItem = MCI_STATUS_NUMBER_OF_TRACKS;
            else if (eq(a, "current") && eq(b, "track"))
                sp.dwItem = MCI_STATUS_CURRENT_TRACK;
            else if (eq(a, "tempo"))
                sp.dwItem = MCI_SEQ_STATUS_TEMPO;
            else
                return MCIERR_UNSUPPORTED_FUNCTION;
            r = cmd(id, MCI_STATUS, f, (DWORD_PTR)&sp);
            if (!r) {
                if (kind == 1)
                    strncpy_(out, mode_name(sp.dwReturn), on);
                else if (kind == 2)
                    strncpy_(out, sp.dwReturn ? "true" : "false", on);
                else if (kind == 3)
                    strncpy_(out, sp.dwReturn == MCI_SEQ_FORMAT_SONGPTR ? "song pointer" : sp.dwReturn == MCI_FORMAT_BYTES ? "bytes"
                                  : sp.dwReturn == MCI_FORMAT_SAMPLES ? "samples" : "milliseconds", on);
                else
                    snprintf_(out, on, "%u", (u32)sp.dwReturn);
            }
        } else if (eq(c, "capability")) {
            MCI_GETDEVCAPS_PARMS gp = { (DWORD_PTR)cbw, 0, 0 };
            const char *a = n > 2 ? t[2] : "", *b = n > 3 ? t[3] : "";
            if (eq(a, "device") && eq(b, "type")) {
                r = 0;
                struct seq *d = dev(id);
                strncpy_(out, d && d->wave ? "waveaudio" : "sequencer", on);
            } else {
                gp.dwItem = eq(a, "can") ? (eq(b, "play") ? MCI_GETDEVCAPS_CAN_PLAY : eq(b, "record") ? MCI_GETDEVCAPS_CAN_RECORD
                                            : eq(b, "eject") ? MCI_GETDEVCAPS_CAN_EJECT : eq(b, "save") ? MCI_GETDEVCAPS_CAN_SAVE : 0)
                          : eq(a, "has") ? (eq(b, "audio") ? MCI_GETDEVCAPS_HAS_AUDIO : eq(b, "video") ? MCI_GETDEVCAPS_HAS_VIDEO : 0)
                          : eq(a, "uses") ? MCI_GETDEVCAPS_USES_FILES
                          : eq(a, "compound") ? MCI_GETDEVCAPS_COMPOUND_DEVICE : 0;
                if (!gp.dwItem)
                    return MCIERR_UNSUPPORTED_FUNCTION;
                r = cmd(id, MCI_GETDEVCAPS, f | MCI_GETDEVCAPS_ITEM, (DWORD_PTR)&gp);
                if (!r)
                    strncpy_(out, gp.dwReturn ? "true" : "false", on);
            }
        } else if (eq(c, "info")) {
            char b[MAX_PATH];
            MCI_INFO_PARMSA ip = { (DWORD_PTR)cbw, b, sizeof b };
            const char *a = n > 2 ? t[2] : "";
            f |= eq(a, "product") ? MCI_INFO_PRODUCT : eq(a, "file") ? MCI_INFO_FILE : 0;
            r = cmd(id, MCI_INFO, f, (DWORD_PTR)&ip);
            if (!r)
                strncpy_(out, b, on);
        } else {
            return MCIERR_UNRECOGNIZED_COMMAND;
        }
    }
    return r;
}

EXPORT MCIERROR WINAPI mciSendStringW(LPCWSTR c, LPWSTR ret, UINT n, HWND cb)
{
    char a[512], r[MAX_PATH] = "";
    if (ret && n)
        ret[0] = 0;
    if (!c)
        return MCIERR_MISSING_COMMAND_STRING;
    ansi_from(a, c, sizeof a);
    MCIERROR e = mciSendStringA(a, r, sizeof r, cb);
    if (!e && ret && n)
        wide_from(ret, r, n);
    return e;
}

EXPORT BOOL WINAPI mciExecute(LPCSTR c) { return mciSendStringA(c, NULL, 0, NULL) == 0; }

EXPORT BOOL WINAPI mciGetErrorStringA(MCIERROR e, LPSTR b, UINT n)
{
    static const struct { MCIERROR e; const char *s; } t[] = {
        { MCIERR_DEVICE_NOT_INSTALLED, "This device type is not installed." },
        { MCIERR_INVALID_DEVICE_ID, "No device is open with this ID." },
        { MCIERR_INVALID_DEVICE_NAME, "No device is open with this name or alias." },
        { MCIERR_UNRECOGNIZED_COMMAND, "The device does not know this command." },
        { MCIERR_FILE_NOT_FOUND, "The file was not found." },
        { MCIERR_INVALID_FILE, "The file is not a MIDI file the sequencer can play." },
        { MCIERR_OUTOFRANGE, "The position is past the end of the file." },
        { MCIERR_BAD_TIME_FORMAT, "The sequencer has no such time format." },
        { MCIERR_UNSUPPORTED_FUNCTION, "The device cannot do this." },
        { MCIERR_DUPLICATE_ALIAS, "A device is already open under this alias." },
        { MCIERR_MISSING_PARAMETER, "The command needs a parameter." },
        { MCIERR_SEQ_PORT_INUSE, "The MIDI device is in use." },
        { MCIERR_SEQ_NOMIDIPRESENT, "There is no MIDI device." },
        { MCIERR_OUT_OF_MEMORY, "Out of memory." },
        { MCIERR_EXTENSION_NOT_FOUND, "No device type is known for this file extension." },
        { MCIERR_BAD_CONSTANT, "The command has a word the device does not know." },
        { MCIERR_BAD_INTEGER, "The command needs a number here." },
        { MCIERR_MISSING_DEVICE_NAME, "The command needs a device name." },
        { MCIERR_CANNOT_USE_ALL, "This command cannot be sent to all devices." },
        { MCIERR_NULL_PARAMETER_BLOCK, "The parameter block is missing." },
    };
    if (!b || !n)
        return FALSE;
    const char *s = "The command failed.";
    for (u32 i = 0; i < sizeof t / sizeof t[0]; i++)
        if (t[i].e == e)
            s = t[i].s;
    strncpy_(b, s, n);
    return TRUE;
}

EXPORT BOOL WINAPI mciGetErrorStringW(MCIERROR e, LPWSTR b, UINT n)
{
    char a[80];
    if (!b || !n || !mciGetErrorStringA(e, a, sizeof a))
        return FALSE;
    wide_from(b, a, n);
    return TRUE;
}
