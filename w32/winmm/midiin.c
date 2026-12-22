/* midiIn: MIDI input through the MIDI input devices of a native Windows 98
 * sound driver (drv16.c, midMessage), the only kind there is. The driver
 * reports input with DriverCallback, at interrupt time on a real card:
 * midiin_from_driver only puts what it gets into a queue, and the pump
 * (or the API call that made the driver answer: open, reset, close)
 * hands it to the program as MIM_* messages, with the driver's time
 * stamps. A system exclusive fills the program's buffers in the order
 * they were added; the driver gets a 16-bit header of ours over each.
 * Specification: docs/cleanroom/mmsystem-drivers.md, section 5.3.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

#define MIN_MAGIC 0x4E494D4Du           /* "MMIN" */
#define NMI 2
#define NQB 32                          /* buffers queued on one device */
static struct min {
    u32 magic;
    DWORD pid, cbflags;
    DWORD_PTR cb, inst;
    u8 dev;
    u32 nq;                             /* buffers at the driver, oldest first */
    struct { MIDIHDR *h; u32 hp; } q[NQB];
} mi[NMI];

static u16 hdev_of(int i) { return (u16)(0x30 + i); }

static struct min *mh(HMIDIIN h)
{
    for (int i = 0; i < NMI; i++)
        if ((struct min *)h == &mi[i] && mi[i].magic == MIN_MAGIC && mi[i].pid == me())
            return &mi[i];
    return NULL;
}

/* ------------------------------------------- from the driver, queued */

#define NEVQ 256
static struct { volatile u32 ready; u16 hdev, msg; u32 p1, p2; } evq[NEVQ];
static volatile LONG ev_tail;           /* next free, reserved with an interlocked add */
static volatile u32 ev_head;

void WINAPI midiin_from_driver(u16 hdev, u16 msg, u32 user, u32 p1, u32 p2)
{
    (void)user;
    u32 t = (u32)InterlockedIncrement((LONG *)&ev_tail) - 1;
    if (t - ev_head >= NEVQ)            /* full: the oldest is still unread; drop this */
        return;
    u32 i = t % NEVQ;
    evq[i].hdev = hdev;
    evq[i].msg = msg;
    evq[i].p1 = p1;
    evq[i].p2 = p2;
    evq[i].ready = t + 1;
    pump_soon();
}

static void deliver(struct min *m, int dev, UINT msg, u32 p1, u32 p2)
{
    DWORD_PTR a = p1;
    if (msg == MIM_LONGDATA || msg == MIM_LONGERROR) {
        u32 k = 0;
        while (k < m->nq && m->q[k].hp != p1)
            k++;
        if (k == m->nq)
            return;                     /* not a buffer of this device */
        MIDIHDR *h = m->q[k].h;
        int rec = n16_midiin_done(dev, p1);
        h->dwBytesRecorded = rec > 0 ? (DWORD)rec : 0;
        h->dwFlags = (h->dwFlags & ~MHDR_INQUEUE) | MHDR_DONE;
        m->nq--;
        for (; k < m->nq; k++)
            m->q[k] = m->q[k + 1];
        a = (DWORD_PTR)h;
    }
    notify(m->cbflags, m->cb, m->inst, (HANDLE)m, msg, a, p2);
}

/* what the drivers reported, to this process's programs */
static void drain(void)
{
    for (;;) {
        u32 h = ev_head, i = h % NEVQ;
        if (h == (u32)ev_tail || evq[i].ready != h + 1)
            return;
        int dev = evq[i].hdev - 0x30;
        struct min *m = dev >= 0 && dev < NMI && mi[dev].magic ? &mi[dev] : NULL;
        if (m && m->pid != me())
            return;                     /* its process takes it */
        UINT msg = evq[i].msg;
        u32 p1 = evq[i].p1, p2 = evq[i].p2;
        ev_head = h + 1;
        if (m)
            deliver(m, dev, msg, p1, p2);
    }
}

void midiin_pump(void) { drain(); }

int midiin_busy(void)
{
    for (int i = 0; i < NMI; i++)
        if (mi[i].magic && mi[i].pid == me())
            return 1;
    return 0;
}

/* the calls after which the driver has answered at once (open, reset,
 * close): its messages reach the program before the call returns */
static void drain_now(void)
{
    cb_sync(1);
    drain();
    cb_sync(0);
}

/* ---------------------------------------------------------------- API */

EXPORT UINT WINAPI midiInGetNumDevs(void) { return (UINT)n16_midiin_count(); }

static int dev_of(UINT_PTR id)          /* a device number or a handle; -1 if neither */
{
    struct min *m = mh((HMIDIIN)id);
    if (m)
        return (int)(m - mi);
    return id < (UINT_PTR)n16_midiin_count() ? (int)id : -1;
}

EXPORT MMRESULT WINAPI midiInGetDevCapsA(UINT_PTR id, LPMIDIINCAPSA c, UINT n)
{
    int d = dev_of(id);
    if (d < 0)
        return MMSYSERR_BADDEVICEID;
    if (!c)
        return MMSYSERR_INVALPARAM;
    MIDIINCAPSA a;
    memset(&a, 0, sizeof a);
    n16_midiin_caps(d, &a);
    memcpy(c, &a, n < sizeof a ? n : sizeof a);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiInGetDevCapsW(UINT_PTR id, LPMIDIINCAPSW c, UINT n)
{
    MIDIINCAPSA a;
    MMRESULT r = midiInGetDevCapsA(id, &a, sizeof a);
    if (r)
        return r;
    if (!c)
        return MMSYSERR_INVALPARAM;
    MIDIINCAPSW w;
    memset(&w, 0, sizeof w);
    w.wMid = a.wMid;
    w.wPid = a.wPid;
    w.vDriverVersion = a.vDriverVersion;
    wide_from(w.szPname, a.szPname, MAXPNAMELEN);
    w.dwSupport = a.dwSupport;
    memcpy(c, &w, n < sizeof w ? n : sizeof w);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiInOpen(LPHMIDIIN ph, UINT id, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    if (ph)
        *ph = NULL;
    if (id >= (UINT)n16_midiin_count() || id >= NMI)
        return MMSYSERR_BADDEVICEID;
    if (!ph)
        return MMSYSERR_INVALPARAM;
    struct min *m = &mi[id];
    if (m->magic)
        return MMSYSERR_ALLOCATED;
    memset(m, 0, sizeof *m);
    m->magic = MIN_MAGIC;               /* before the driver's MIM_OPEN comes */
    m->pid = me();
    m->cbflags = flags;
    m->cb = cb;
    m->inst = inst;
    m->dev = (u8)id;
    MMRESULT r = (MMRESULT)n16_midiin_open((int)id, hdev_of((int)id));
    if (r) {
        m->magic = 0;
        return r;
    }
    *ph = (HMIDIIN)m;
    drain_now();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiInClose(HMIDIIN h)
{
    struct min *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    drain();
    if (m->nq)
        return MIDIERR_STILLPLAYING;
    MMRESULT r = (MMRESULT)n16_midiin_close(m->dev);
    if (r)
        return r;
    drain_now();                        /* the driver's MIM_CLOSE */
    m->magic = 0;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiInPrepareHeader(HMIDIIN h, LPMIDIHDR p, UINT n)
{
    if (!mh(h))
        return MMSYSERR_INVALHANDLE;
    if (!p || n < 4 * sizeof(DWORD) + sizeof(void *) * 2 || !p->lpData)
        return MMSYSERR_INVALPARAM;
    p->dwFlags |= MHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiInUnprepareHeader(HMIDIIN h, LPMIDIHDR p, UINT n)
{
    if (!mh(h))
        return MMSYSERR_INVALHANDLE;
    if (!p)
        return MMSYSERR_INVALPARAM;
    if (p->dwFlags & MHDR_INQUEUE)
        return MIDIERR_STILLPLAYING;
    p->dwFlags &= ~MHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiInAddBuffer(HMIDIIN h, LPMIDIHDR p, UINT n)
{
    struct min *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!p || !p->lpData || !p->dwBufferLength)
        return MMSYSERR_INVALPARAM;
    if (!(p->dwFlags & MHDR_PREPARED))
        return MIDIERR_UNPREPARED;
    if (p->dwFlags & MHDR_INQUEUE)
        return MIDIERR_STILLPLAYING;
    if (m->nq == NQB)
        return MMSYSERR_NOMEM;
    p->dwFlags = (p->dwFlags & ~MHDR_DONE) | MHDR_INQUEUE;
    p->dwBytesRecorded = 0;
    m->q[m->nq].h = p;                  /* listed first: the driver may fill it at once */
    m->q[m->nq].hp = 0;
    m->nq++;
    int err;
    u32 hp = n16_midiin_add(m->dev, p->lpData, p->dwBufferLength, &err);
    if (!hp) {
        m->nq--;
        p->dwFlags &= ~MHDR_INQUEUE;
        return (MMRESULT)err;
    }
    m->q[m->nq - 1].hp = hp;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiInStart(HMIDIIN h)
{
    struct min *m = mh(h);
    return m ? (MMRESULT)n16_midiin_start(m->dev) : MMSYSERR_INVALHANDLE;
}

EXPORT MMRESULT WINAPI midiInStop(HMIDIIN h)
{
    struct min *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    MMRESULT r = (MMRESULT)n16_midiin_stop(m->dev);
    drain_now();                        /* a system exclusive cut short comes back */
    return r;
}

/* the buffers come back done before the call returns, as on Windows */
EXPORT MMRESULT WINAPI midiInReset(HMIDIIN h)
{
    struct min *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    MMRESULT r = (MMRESULT)n16_midiin_reset(m->dev);
    drain_now();
    return r;
}

EXPORT MMRESULT WINAPI midiInGetID(HMIDIIN h, LPUINT id)
{
    struct min *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!id)
        return MMSYSERR_INVALPARAM;
    *id = m->dev;
    return MMSYSERR_NOERROR;
}

/* a native driver gets its own messages (DRV_USER and up) */
EXPORT MMRESULT WINAPI midiInMessage(HMIDIIN h, UINT msg, DWORD_PTR a, DWORD_PTR b)
{
    struct min *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    return (MMRESULT)n16_midiin_message(m->dev, msg, (u32)a, (u32)b);
}

/* a program ends with a device open: the driver lets it go */
PROCESS_END void midiin_process_end(DWORD pid)
{
    for (int i = 0; i < NMI; i++)
        if (mi[i].magic && mi[i].pid == pid) {
            n16_midiin_reset(i);
            n16_midiin_close(i);
            for (u32 k = 0; k < mi[i].nq; k++)
                n16_midiin_done(i, mi[i].q[k].hp);
            mi[i].magic = 0;
        }
}
