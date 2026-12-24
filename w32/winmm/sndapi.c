/* The card for our DSOUND.DLL (win98rw exports): DirectSound opens the
 * card at its primary format and mixes into the ring itself, on a thread
 * of its own (docs/directx/dsound.md, "The mixer's thread").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../lib/ahead.h"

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

/* DSOUND, in a call the program's own code made, before it holds or
 * changes anything: the search for the card while others may run */
EXPORT VOID WINAPI W98RW_SndAhead(void)
{
    code_ahead(card_ahead, 2);
    card_ahead();
}

EXPORT BOOL WINAPI W98RW_SndSupports(const WAVEFORMATEX *f)
{
    struct pcm p;
    return card_probe() && pcm(f, &p) && card_supports(&p);
}

EXPORT LPCSTR WINAPI W98RW_SndName(void) { return card_probe() ? card.name : NULL; }

/* DSOUND reports DSCAPS_EMULDRIVER for "native" only while we feed a
 * wave driver. A registered HAL plays the ring itself. */
EXPORT LPCSTR WINAPI W98RW_SndDriver(void)
{
    if (drv16_primary)
        return "dsound";
    return card_probe() ? card.drv->id : NULL;
}

/* Opens the card at format f for this process. pump is not called (it
 * was, from WINMM's pump, until DirectSound got a thread of its own); the
 * argument stays for the export's signature. */
EXPORT MMRESULT WINAPI W98RW_SndOpen(const WAVEFORMATEX *f, void (WINAPI *pump)(void))
{
    struct pcm p;
    if (!pcm(f, &p))
        return WAVERR_BADFORMAT;
    MMRESULT r = card_open(&p, 1);
    if (r)
        return r;
    (void)pump;
    ext_pid = me();
    pump_soon();
    return MMSYSERR_NOERROR;
}

/* the format the card really has since the open: a DirectSound VxD may
 * have fewer than the wave driver */
EXPORT VOID WINAPI W98RW_SndFormat(LPWAVEFORMATEX f)
{
    memset(f, 0, sizeof *f);
    f->wFormatTag = WAVE_FORMAT_PCM;
    f->nChannels = (WORD)playing.hw.ch;
    f->nSamplesPerSec = playing.hw.rate;
    f->wBitsPerSample = (WORD)playing.hw.bits;
    f->nBlockAlign = (WORD)pcm_frame(&playing.hw);
    f->nAvgBytesPerSec = playing.hw.rate * f->nBlockAlign;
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
    stream_update(&playing);
    return playing.done;
}

/* ring bytes the hardware played since the open: W98RW_SndPlayed less
 * what a driver was handed ahead of its hardware (WDM); the same on the
 * chips that play the ring themselves */
EXPORT DWORD WINAPI W98RW_SndHeard(void)
{
    stream_update(&playing);
    return card_heard();
}

EXPORT LPBYTE WINAPI W98RW_SndRing(LPDWORD size, LPDWORD guard)
{
    if (size)
        *size = playing.ring_size;
    if (guard)
        *guard = card.guard;
    if (drv16_primary)
        return drv16_primary;
    return playing.open ? playing.ring : NULL;
}

/* Round each write into the ring: some sound VxDs want their primary
 * locked. TRUE: SndUnlock is due after the write. */
EXPORT BOOL WINAPI W98RW_SndLock(DWORD off, DWORD n) { return drv16_lock_primary(off, n); }
EXPORT VOID WINAPI W98RW_SndUnlock(void) { drv16_unlock_primary(); }

EXPORT VOID WINAPI W98RW_SndPause(BOOL on) { card_pause(on ? 1 : 0); }

PROCESS_END void ext_process_end(DWORD pid)
{
    if (ext_pid && ext_pid == pid) {
        ext_pid = 0;
        card_close();
    }
}
