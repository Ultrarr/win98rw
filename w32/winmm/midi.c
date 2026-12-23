/* midiOut: the FM synthesizer (fm.c) and an MPU-401 in UART mode (the
 * Sound Blaster 16's MIDI port and the wave table daughterboards on it).
 * The FM synthesizer comes first, when there is one, and the MIDI mapper
 * (MIDI_MAPPER) plays on the first device; W98RW_MIDI=mpu puts the port
 * first. Without an FM synthesizer the PC speaker plays one note at a
 * time (spk.c), last. With a WDM sound driver (wdm.c) its MIDI pin is the
 * one device, if it has one: the chips are the driver's. Among a native
 * driver's devices the mapper takes the first synthesizer, as Windows 98
 * maps to its internal instrument and not to an external port.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../lib/drvmod.h"
#include "../lib/ahead.h"
#include "../drivers/audio.h"

#define MOUT_MAGIC 0x54554F4Du          /* "MOUT" */
static struct mout {
    u32 magic;
    DWORD pid, cbflags;
    DWORD_PTR cb, inst;
    u8 running;                         /* running status */
    u8 kind;                            /* K_FM, K_MPU, K_SPK, K_WDM or K_N16 + i */
} mo[8];
enum { K_FM = 1, K_MPU, K_SPK, K_WDM, K_N16 };   /* K_N16 + i: native device i (drv16.c) */
#define NMO 8
static u8 kinds[8], ndev, listed, mapped;  /* mapped: the mapper's device */
static int n16(int k) { return k >= K_N16 ? k - K_N16 : -1; }

static const struct midi_driver *fm, *uart, *speaker;

static void list_devices(void)
{
    if (listed || card.probing)
        return;
    listed = 1;
    if (wdm_midi_probe()) {
        kinds[ndev++] = K_WDM;
        return;
    }
    char e[8];
    int mpu_first = env_get("W98RW_MIDI", e, sizeof e) && (e[0] | 0x20) == 'm';
    int nn = n16_midi_count();          /* a native driver's devices: the chips are its own */
    if (nn) {
        for (int i = 0; i < nn && ndev < sizeof kinds; i++)
            kinds[ndev++] = (u8)(K_N16 + i);
        for (u8 i = 0; i < ndev; i++) {
            MIDIOUTCAPSA c;
            n16_midi_caps(i, &c);
            if ((c.wTechnology == MOD_MIDIPORT) == mpu_first) {
                mapped = i;
                break;
            }
        }
        return;
    }
    fm = load_driver("SOUND\\RWOPL.DLL", "W98RW_Midi1", &audio_services, NULL);
    card_probe();                     /* BLASTER's P field for the UART */
    uart = load_driver("SOUND\\RWMPU.DLL", "W98RW_Midi1", &audio_services, NULL);
    if (!fm)
        speaker = load_driver("SOUND\\RWSPK.DLL", "W98RW_Midi1", &audio_services, NULL);
    if (mpu_first && uart)
        kinds[ndev++] = K_MPU;
    if (fm)
        kinds[ndev++] = K_FM;
    if (!mpu_first && uart)
        kinds[ndev++] = K_MPU;
    if (speaker)
        kinds[ndev++] = K_SPK;
}

/* what list_devices reads, before it (CARD_AHEAD's rules): the card's
 * drivers, then those of the synthesizers unless the devices are a driver's own */
static void midi_ahead(void)
{
    static const char *const files[] = { "SOUND\\RWOPL.DLL", "SOUND\\RWMPU.DLL", "SOUND\\RWSPK.DLL" };
    if (!card.probed) {
        code_ahead(card_ahead, 2);
        card_ahead();
    }
    for (u32 i = 0; i < 3 && !listed && !(card.present && (card.drv == &wdm_drv || card.drv == &drv16_drv)); i++)
        driver_ahead(files[i]);
}
#define MIDI_AHEAD() (DLL_WAITS() && !listed ? midi_ahead() : (void)0)

static int dev_kind(UINT id)            /* 0: no such device */
{
    list_devices();
    if (id == MIDI_MAPPER || id == (UINT)-1)
        id = mapped;
    return id < ndev ? kinds[id] : 0;
}

/* a midiOut handle, or a stream's (mstream.c): the device it plays on */
static struct mout *mh(HMIDIOUT h)
{
    struct mstrm *st = mstream_of((HANDLE)h);
    if (st)
        h = mstream_out(st);
    for (int i = 0; i < NMO; i++)
        if ((struct mout *)h == &mo[i] && mo[i].magic == MOUT_MAGIC)
            return &mo[i];
    return NULL;
}

EXPORT UINT WINAPI midiOutGetNumDevs(void)
{
    MIDI_AHEAD();
    list_devices();
    return ndev;
}

EXPORT MMRESULT WINAPI midiOutGetDevCapsA(UINT_PTR id, LPMIDIOUTCAPSA c, UINT n)
{
    MIDI_AHEAD();
    if (!c)
        return MMSYSERR_INVALPARAM;
    struct mout *h = mh((HMIDIOUT)id);
    int k = h ? h->kind : dev_kind((UINT)id);
    if (!k)
        return MMSYSERR_BADDEVICEID;
    int map = !h && (UINT)id == MIDI_MAPPER;
    MIDIOUTCAPSA m;
    memset(&m, 0, sizeof m);
    m.wMid = MM_CREATIVE;
    m.wPid = k == K_FM ? (fm->opl3() ? MM_CREATIVE_FMSYNTH_STEREO : MM_CREATIVE_FMSYNTH_MONO) : MM_CREATIVE_MIDIOUT;
    if (k == K_SPK) {
        m.wMid = MM_MICROSOFT;
        m.wPid = MM_MSFT_GENERIC_MIDISYNTH;
    }
    m.vDriverVersion = 0x0400;
    strncpy_(m.szPname, map ? "MIDI Mapper" : k == K_FM ? (fm->opl3() ? "OPL3 FM Synth" : "OPL2 FM Synth") :
                        k == K_SPK ? "PC Speaker MIDI" : "MPU-401", sizeof m.szPname);
    m.wTechnology = map ? MOD_MAPPER : k == K_FM ? MOD_FMSYNTH : k == K_SPK ? MOD_SQSYNTH : MOD_MIDIPORT;
    if (k == K_FM) {
        m.wVoices = m.wNotes = (WORD)fm->voices();
        m.dwSupport = MIDICAPS_VOLUME | (fm->opl3() ? MIDICAPS_LRVOLUME : 0);
    }
    if (k == K_SPK)
        m.wVoices = m.wNotes = 1;
    if (k == K_WDM) {
        m.wMid = MM_MICROSOFT;
        m.wPid = MM_MSFT_GENERIC_MIDISYNTH;
        if (!map) {
            strncpy_(m.szPname, wdm_midi_name(), sizeof m.szPname);
            m.wTechnology = (WORD)wdm_midi_tech();
        }
        m.wVoices = m.wNotes = (WORD)wdm_midi_voices();
        m.dwSupport = wdm_midi_has_volume() ? MIDICAPS_VOLUME | MIDICAPS_LRVOLUME : 0;
    }
    m.wChannelMask = 0xFFFF;
    if (n16(k) >= 0) {
        n16_midi_caps(n16(k), &m);
        if (map) {
            strncpy_(m.szPname, "MIDI Mapper", sizeof m.szPname);
            m.wTechnology = MOD_MAPPER;
        }
    }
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
    MIDI_AHEAD();
    if (ph)
        *ph = NULL;
    int k = dev_kind(id);
    if (!k)
        return ndev ? MMSYSERR_BADDEVICEID : MIDIERR_NODEVICE;
    if (!ph)
        return MMSYSERR_INVALPARAM;
    struct mout *m = &mo[k - 1];
    if (m->magic)
        return MMSYSERR_ALLOCATED;
    if (k == K_FM && !arb_take())
        return MMSYSERR_ALLOCATED;      /* a DOS VM has the card (and its OPL) */
    if (k == K_WDM) {
        MMRESULT r = (MMRESULT)wdm_midi_open();
        if (r)
            return r;
    }
    if (n16(k) >= 0) {
        MMRESULT r = (MMRESULT)n16_midi_open(n16(k));
        if (r)
            return r;
    }
    m->magic = MOUT_MAGIC;
    m->kind = (u8)k;
    m->pid = me();
    m->cbflags = flags;
    m->cb = cb;
    m->inst = inst;
    m->running = 0;
    if (k == K_FM)
        fm->reset();
    if (k == K_SPK)
        speaker->all_off();
    *ph = (HMIDIOUT)m;
    notify(flags, cb, inst, (HANDLE)m, MOM_OPEN, 0, 0);
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutClose(HMIDIOUT h)
{
    if (mstream_of((HANDLE)h))
        return midiStreamClose((HMIDISTRM)h);
    struct mout *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    m->magic = 0;
    if (m->kind == K_FM) {
        fm->all_off();
        arb_give();
    }
    if (m->kind == K_SPK)
        speaker->all_off();
    if (m->kind == K_WDM)
        wdm_midi_close();
    if (n16(m->kind) >= 0)
        n16_midi_close(n16(m->kind));
    notify(m->cbflags, m->cb, m->inst, (HANDLE)h, MOM_CLOSE, 0, 0);
    return MMSYSERR_NOERROR;
}

PROCESS_END void midi_process_end(DWORD pid)
{
    for (int i = 0; i < NMO; i++)
        if (mo[i].magic && mo[i].pid == pid) {
            mo[i].magic = 0;
            if (n16(mo[i].kind) >= 0)
                n16_midi_drop(n16(mo[i].kind));
            if (mo[i].kind == K_WDM)
                wdm_midi_close();
            if (mo[i].kind == K_FM)
                fm->all_off();
            if (mo[i].kind == K_SPK)
                speaker->all_off();
        }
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
    if (m->kind == K_FM || m->kind == K_SPK) {
        void (*f)(u8, u8, u8) = m->kind == K_FM ? fm->msg : speaker->msg;
        if (b[0] & 0x80)
            f(b[0], b[1], b[2]);
        else
            f(m->running, b[0], b[1]);
        return MMSYSERR_NOERROR;
    }
    if (n16(m->kind) >= 0) {             /* the whole message, status first */
        u32 w = b[0] & 0x80 ? msg : (u32)m->running | msg << 8, len = msg_len((u8)w);
        n16_midi_short(n16(m->kind), w & (len == 1 ? 0xFF : len == 2 ? 0xFFFF : 0xFFFFFF));
        return MMSYSERR_NOERROR;
    }
    if (m->kind == K_WDM) {
        u8 full[3] = { m->running, b[0], b[1] };
        wdm_midi_send(b[0] & 0x80 ? b : full, b[0] & 0x80 ? n : n + 1);
        return MMSYSERR_NOERROR;
    }
    for (; i < n; i++)
        uart->put(b[i]);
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

/* A system exclusive: to the port as it is; of them the FM synthesizer
 * knows GM System On, which resets it. */
void midi_long(HMIDIOUT h, const u8 *d, u32 n)
{
    struct mout *m = mh(h);
    if (!m)
        return;
    if (m->kind == K_SPK) {
        speaker->all_off();
    } else if (n16(m->kind) >= 0) {
        n16_midi_long(n16(m->kind), d, n);
    } else if (m->kind == K_WDM) {
        wdm_midi_send(d, n);
    } else if (m->kind == K_FM) {
        static const u8 gm_on[6] = { 0xF0, 0x7E, 0x7F, 0x09, 0x01, 0xF7 };
        if (n >= 6 && !memcmp(d, gm_on, 5))
            fm->reset();
    } else {
        for (u32 i = 0; i < n; i++)
            uart->put(d[i]);
    }
    m->running = 0;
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
    midi_long((HMIDIOUT)m, (const u8 *)p->lpData, p->dwBufferLength);
    p->dwFlags |= MHDR_DONE;
    notify(m->cbflags, m->cb, m->inst, (HANDLE)h, MOM_DONE, (DWORD_PTR)p, 0);
    return MMSYSERR_NOERROR;
}

static MMRESULT midiOutReset_now(HMIDIOUT h)
{
    if (mstream_of((HANDLE)h))
        midiStreamStop((HMIDISTRM)h);
    struct mout *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (m->kind == K_SPK)
        speaker->all_off();
    if (n16(m->kind) >= 0) {
        n16_midi_reset(n16(m->kind));
        m->running = 0;
        return MMSYSERR_NOERROR;
    }
    for (u8 c = 0; c < 16 && m->kind != K_SPK; c++) {   /* all notes off, sustain off */
        if (m->kind == K_FM) {
            fm->msg((u8)(0xB0 | c), 64, 0);
            fm->msg((u8)(0xB0 | c), 123, 0);
            continue;
        }
        if (m->kind == K_WDM) {
            u8 off[6] = { (u8)(0xB0 | c), 123, 0, (u8)(0xB0 | c), 64, 0 };
            wdm_midi_send(off, 6);
            continue;
        }
        uart->put((u8)(0xB0 | c)); uart->put(123); uart->put(0);
        uart->put((u8)(0xB0 | c)); uart->put(64); uart->put(0);
    }
    m->running = 0;
    return MMSYSERR_NOERROR;
}

/* the headers come back before the call returns, as on Windows */
EXPORT MMRESULT WINAPI midiOutReset(HMIDIOUT h)
{
    cb_sync(1);
    MMRESULT r = midiOutReset_now(h);
    cb_sync(0);
    return r;
}

/* the FM synthesizer has a volume; a handle or a device ID */
static int vol_kind(HMIDIOUT h)
{
    struct mout *m = mh(h);
    return m ? m->kind : dev_kind((UINT)(UINT_PTR)h);
}

EXPORT MMRESULT WINAPI midiOutGetVolume(HMIDIOUT h, LPDWORD v)
{
    int k = vol_kind(h);
    if (!k)
        return MMSYSERR_INVALHANDLE;
    if (!v && k)
        return MMSYSERR_INVALPARAM;
    if (n16(k) >= 0) {
        u32 x = 0;
        MMRESULT r = (MMRESULT)n16_midi_get_volume(n16(k), &x);
        if (!r)
            *v = x;
        return r;
    }
    if (k != K_FM && !(k == K_WDM && wdm_midi_has_volume()))
        return MMSYSERR_NOTSUPPORTED;
    *v = k == K_WDM ? wdm_midi_get_volume() : fm->get_volume();
    return MMSYSERR_NOERROR;
}

EXPORT MMRESULT WINAPI midiOutSetVolume(HMIDIOUT h, DWORD v)
{
    int k = vol_kind(h);
    if (!k)
        return MMSYSERR_INVALHANDLE;
    if (n16(k) >= 0)
        return (MMRESULT)n16_midi_set_volume(n16(k), v);
    if (k == K_WDM && wdm_midi_has_volume()) {
        wdm_midi_set_volume(v);
        return MMSYSERR_NOERROR;
    }
    if (k != K_FM)
        return MMSYSERR_NOTSUPPORTED;
    fm->set_volume(fm->opl3() ? v : (v & 0xFFFF) | v << 16);
    return MMSYSERR_NOERROR;
}
EXPORT MMRESULT WINAPI midiOutCachePatches(HMIDIOUT h, UINT b, LPWORD p, UINT f) { return MMSYSERR_NOTSUPPORTED; }
EXPORT MMRESULT WINAPI midiOutCacheDrumPatches(HMIDIOUT h, UINT b, LPWORD p, UINT f) { return MMSYSERR_NOTSUPPORTED; }
/* a native driver gets its own messages (DRV_USER and up) */
EXPORT MMRESULT WINAPI midiOutMessage(HMIDIOUT h, UINT m, DWORD_PTR a, DWORD_PTR b)
{
    struct mout *o = mh(h);
    if (!o)
        return MMSYSERR_INVALHANDLE;
    if (n16(o->kind) >= 0)
        return (MMRESULT)n16_midi_message(n16(o->kind), m, (u32)a, (u32)b);
    return MMSYSERR_NOTSUPPORTED;
}

EXPORT MMRESULT WINAPI midiOutGetID(HMIDIOUT h, LPUINT id)
{
    struct mout *m = mh(h);
    if (!m)
        return MMSYSERR_INVALHANDLE;
    if (!id)
        return MMSYSERR_INVALPARAM;
    *id = 0;
    for (UINT i = 0; i < ndev; i++)
        if (kinds[i] == m->kind)
            *id = i;
    return MMSYSERR_NOERROR;
}
