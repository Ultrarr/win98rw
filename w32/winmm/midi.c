/* midiOut on an MPU-401 in UART mode (the Sound Blaster 16's MIDI port and
 * the wave table daughterboards on it). The FM synthesizer as a MIDI
 * device comes later (docs/directx/plan.md, DX-0 WINMM). The MIDI mapper
 * (MIDI_MAPPER) is the port itself.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" :: "a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }

#define MOUT_MAGIC 0x54554F4Du          /* "MOUT" */
static struct mout {
    u32 magic;
    DWORD pid, cbflags;
    DWORD_PTR cb, inst;
    u8 running;                         /* running status */
} mo;
static u8 mpu_state;                    /* 0 not probed, 1 present, 2 absent */
static u16 mpu;

static int mpu_ready(void)              /* may write: DRR (bit 6) clear */
{
    for (u32 i = 0; i < 30000; i++) {
        u8 s = inb((u16)(mpu + 1));
        if (!(s & 0x80))
            (void)inb(mpu);             /* drop incoming data, or the port stalls */
        if (!(s & 0x40))
            return 1;
    }
    return 0;
}

static int mpu_cmd(u8 c)
{
    if (!mpu_ready())
        return 0;
    outb((u16)(mpu + 1), c);
    for (u32 i = 0; i < 30000; i++)
        if (!(inb((u16)(mpu + 1)) & 0x80) && inb(mpu) == 0xFE)
            return 1;
    return 0;
}

int mpu_probe(void)
{
    if (mpu_state)
        return mpu_state == 1;
    mpu_state = 2;
    sb_probe();                         /* BLASTER's P field, or 330h */
    mpu = card.mpu ? card.mpu : 0x330;
    if (!mpu_cmd(0xFF) && !mpu_cmd(0xFF))   /* reset (a port in UART mode ignores the first) */
        return 0;
    mpu_cmd(0x3F);                      /* UART mode */
    mpu_state = 1;
    dbgout("winmm: MPU-401 at %x\n", mpu);
    return 1;
}

static void put(u8 b)
{
    if (mpu_ready())
        outb(mpu, b);
}

static struct mout *mh(HMIDIOUT h)
{
    return (struct mout *)h == &mo && mo.magic == MOUT_MAGIC ? &mo : NULL;
}

static int dev_ok(UINT id) { return (id == 0 || id == MIDI_MAPPER) && mpu_probe(); }

EXPORT UINT WINAPI midiOutGetNumDevs(void) { return mpu_probe() ? 1 : 0; }

EXPORT MMRESULT WINAPI midiOutGetDevCapsA(UINT_PTR id, LPMIDIOUTCAPSA c, UINT n)
{
    if (!c)
        return MMSYSERR_INVALPARAM;
    if (!mh((HMIDIOUT)id) && !dev_ok((UINT)id))
        return MMSYSERR_BADDEVICEID;
    MIDIOUTCAPSA m;
    memset(&m, 0, sizeof m);
    m.wMid = MM_CREATIVE;
    m.wPid = MM_CREATIVE_MIDIOUT;
    m.vDriverVersion = 0x0400;
    strncpy_(m.szPname, id == MIDI_MAPPER ? "MIDI Mapper" : "MPU-401", sizeof m.szPname);
    m.wTechnology = id == MIDI_MAPPER ? MOD_MAPPER : MOD_MIDIPORT;
    m.wChannelMask = 0xFFFF;
    memcpy(c, &m, n < sizeof m ? n : sizeof m);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutGetDevCapsW(UINT_PTR id, LPMIDIOUTCAPSW c, UINT n)
{
    MIDIOUTCAPSA a;
    MMRESULT r = midiOutGetDevCapsA(id, &a, sizeof a);
    if (r)
        return r;
    MIDIOUTCAPSW w;
    memset(&w, 0, sizeof w);
    w.wMid = a.wMid;
    w.wPid = a.wPid;
    w.vDriverVersion = a.vDriverVersion;
    wide_from(w.szPname, a.szPname, MAXPNAMELEN);
    w.wTechnology = a.wTechnology;
    w.wChannelMask = a.wChannelMask;
    memcpy(c, &w, n < sizeof w ? n : sizeof w);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutOpen(LPHMIDIOUT ph, UINT id, DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    if (ph)
        *ph = NULL;
    if (!dev_ok(id))
        return mpu_probe() ? MMSYSERR_BADDEVICEID : MIDIERR_NODEVICE;
    if (!ph)
        return MMSYSERR_INVALPARAM;
    if (mo.magic)
        return MMSYSERR_ALLOCATED;
    mo.magic = MOUT_MAGIC;
    mo.pid = me();
    mo.cbflags = flags;
    mo.cb = cb;
    mo.inst = inst;
    mo.running = 0;
    *ph = (HMIDIOUT)&mo;
    notify(flags, cb, inst, (HANDLE)&mo, MOM_OPEN, 0, 0);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutClose(HMIDIOUT h)
{
    struct mout *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    m->magic = 0;
    notify(m->cbflags, m->cb, m->inst, (HANDLE)h, MOM_CLOSE, 0, 0);
    return MMSYSERR_NOERROR;
}

void midi_process_end(DWORD pid)
{
    if (mo.magic && mo.pid == pid)
        mo.magic = 0;
}

static u32 msg_len(u8 s)
{
    if (s < 0xF0)
        return (s & 0xE0) == 0xC0 ? 2 : 3;
    if (s == 0xF1 || s == 0xF3)
        return 2;
    return s == 0xF2 ? 3 : 1;
}

EXPORT MMRESULT WINAPI midiOutShortMsg(HMIDIOUT h, DWORD msg)
{
    struct mout *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    u8 b[3] = { (u8)msg, (u8)(msg >> 8), (u8)(msg >> 16) };
    u32 n, i = 0;
    if (b[0] & 0x80) {
        n = msg_len(b[0]);
        if (b[0] < 0xF0)
            m->running = b[0];
        else if (b[0] < 0xF8)
            m->running = 0;
    } else {                            /* running status: the data bytes only */
        if (!m->running)
            return MMSYSERR_INVALPARAM;
        n = msg_len(m->running) - 1;
    }
    for (; i < n; i++)
        put(b[i]);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutPrepareHeader(HMIDIOUT h, LPMIDIHDR p, UINT n)
{
    if (!mh(h))
        return MMSYSERR_INVALHANDLE;
    if (!p || n < 4 * sizeof(DWORD) + sizeof(void *) * 2 || !p->lpData)
        return MMSYSERR_INVALPARAM;
    p->dwFlags |= MHDR_PREPARED;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutUnprepareHeader(HMIDIOUT h, LPMIDIHDR p, UINT n)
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

/* System exclusive and other long messages: sent at once */
EXPORT MMRESULT WINAPI midiOutLongMsg(HMIDIOUT h, LPMIDIHDR p, UINT n)
{
    struct mout *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!p || !p->lpData)
        return MMSYSERR_INVALPARAM;
    if (!(p->dwFlags & MHDR_PREPARED))
        return MIDIERR_UNPREPARED;
    p->dwFlags &= ~MHDR_DONE;
    for (DWORD i = 0; i < p->dwBufferLength; i++)
        put((u8)p->lpData[i]);
    m->running = 0;
    p->dwFlags |= MHDR_DONE;
    notify(m->cbflags, m->cb, m->inst, (HANDLE)h, MOM_DONE, (DWORD_PTR)p, 0);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutReset(HMIDIOUT h)
{
    struct mout *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    for (u8 c = 0; c < 16; c++) {       /* all notes off, sustain off */
        put((u8)(0xB0 | c)); put(123); put(0);
        put((u8)(0xB0 | c)); put(64); put(0);
    }
    m->running = 0;
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutGetVolume(HMIDIOUT h, LPDWORD v) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI midiOutSetVolume(HMIDIOUT h, DWORD v) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI midiOutCachePatches(HMIDIOUT h, UINT b, LPWORD p, UINT f) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI midiOutCacheDrumPatches(HMIDIOUT h, UINT b, LPWORD p, UINT f) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI midiOutMessage(HMIDIOUT h, UINT m, DWORD_PTR a, DWORD_PTR b) { return MMSYSERR_NOTSUPPORTED; }

EXPORT MMRESULT WINAPI midiOutGetID(HMIDIOUT h, LPUINT id)
{
    if (!mh(h))
        return MMSYSERR_INVALHANDLE;
    if (!id)
        return MMSYSERR_INVALPARAM;
    *id = 0;
    return MMSYSERR_NOERROR;
}
