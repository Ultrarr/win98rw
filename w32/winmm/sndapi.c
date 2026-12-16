/* The card for our DSOUND.DLL (win98rw exports): DirectSound opens the
 * card at its primary format and mixes into the ring itself, on a thread
 * of its own (docs/directx/dsound.md, "The mixer's thread").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"

DWORD ext_pid;                          /* the process DirectSound opened the card for */

static int pcm(const WAVEFORMATEX *f, struct pcm *p)
{
    if (!f || f->wFormatTag != WAVE_FORMAT_PCM)
        return 0;
    p->rate = f->nSamplesPerSec;
    p->bits = f->wBitsPerSample;
    p->ch = f->nChannels;
    return 1;
}

EXPORT BOOL WINAPI W98RW_SndSupports(const WAVEFORMATEX *f)
{
    struct pcm p;
    return card_probe() && pcm(f, &p) && card_supports(&p);
}

EXPORT LPCSTR WINAPI W98RW_SndName(void) { return card_probe() ? card.name : NULL; }

/* The driver behind the card (W98RW_SOUND's names: sb, wss, ac97, spk,
 * wdm, native), NULL without a card. DSOUND reports DSCAPS_EMULDRIVER
 * only for "native", where the ring goes through a Windows 98 wave
 * driver's buffers; the others play the ring itself, as a DirectSound
 * driver plays its DMA buffer. */
EXPORT LPCSTR WINAPI W98RW_SndDriver(void) { return card_probe() ? card.drv->id : NULL; }

/* Opens the card at format f for this process. pump is not called (it
 * was, from WINMM's pump, until DirectSound got a thread of its own); the
 * argument stays for the export's signature. */
EXPORT MMRESULT WINAPI W98RW_SndOpen(const WAVEFORMATEX *f, void (WINAPI *pump)(void))
{
    struct pcm p;
    if (!pcm(f, &p))
        return WAVERR_BADFORMAT;
    MMRESULT r = card_open(&p);
    if (r)
        return r;
    (void)pump;
    ext_pid = me();
    pump_soon();
    return MMSYSERR_NOERROR;
}

EXPORT VOID WINAPI W98RW_SndClose(void)
{
    if (ext_pid == me()) {
        ext_pid = 0;
        card_close();
    }
}

/* ring bytes the card took since the open */
EXPORT DWORD WINAPI W98RW_SndPlayed(void)
{
    card_update();
    return card.played;
}

/* ring bytes the hardware played since the open: W98RW_SndPlayed less
 * what a driver was handed ahead of its hardware (WDM); the same on the
 * chips that play the ring themselves */
EXPORT DWORD WINAPI W98RW_SndHeard(void)
{
    card_update();
    u32 a = card.open && card.drv->ahead ? card.drv->ahead() : 0;
    return card.played - a;
}

EXPORT LPBYTE WINAPI W98RW_SndRing(LPDWORD size, LPDWORD guard)
{
    if (size)
        *size = card.ring_size;
    if (guard)
        *guard = card.guard;
    return card.open ? card.ring : NULL;
}

EXPORT VOID WINAPI W98RW_SndPause(BOOL on) { card_pause(on ? 1 : 0); }

void ext_process_end(DWORD pid)
{
    if (ext_pid && ext_pid == pid) {
        ext_pid = 0;
        card_close();
    }
}
