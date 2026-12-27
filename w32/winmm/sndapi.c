/* The card for our DSOUND.DLL (win98rw exports): DirectSound opens the
 * card at its primary format and mixes into the ring itself, on a thread
 * of its own (docs/directx/dsound.md, "The mixer's thread"), in as many
 * processes as like to ("Several programs").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "winmm.h"
#include "../../common/vendor/drivers.h"
#include "../lib/ahead.h"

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

/* ------------------------------------------- several programs at once
 * As on Windows 98 SE every process may open DirectSound and all are
 * heard. Each one's DSOUND mixes its own buffers; WINMM opens the card
 * once, adds the second program's sound to what the first one wrote and
 * keeps the table of them (w32/lib/sndshare.h). Nothing interrupts a
 * function here, so each is one step for the others. The card itself
 * belongs to all of them: waveOut gets MMSYSERR_ALLOCATED until the last
 * one closes it. */

struct sndshare share;
static u32 heard_at;                    /* a bound driver: what its owner saw last (W98RW_SndHeard) */

EXPORT struct sndshare *WINAPI W98RW_SndShare(void) { return &share; }

static u8 *ring_base(void) { return drv16_primary ? drv16_primary : playing.ring; }

/* n bytes from at on: src, or silence without it; add: to what is there */
static void ring_write(u32 at, const u8 *src, u32 n, int add)
{
    u32 r = playing.ring_size, o = at % r;
    int locked = n && drv16_lock_primary(o, n);
    while (n) {
        u32 k = n < r - o ? n : r - o;
        u8 *d = ring_base() + o;
        if (!src)
            memset(d, playing.hw.bits == 8 ? 0x80 : 0, k);
        else if (!add)
            memcpy(d, src, k);
        else if (playing.hw.bits == 8)
            for (u32 i = 0; i < k; i++) {
                int v = d[i] + src[i] - 128;
                d[i] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
        else
            for (u32 i = 0; i < k / 2; i++) {
                int v = ((short *)d)[i] + ((const short *)src)[i];
                ((short *)d)[i] = (short)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
            }
        if (src)
            src += k;
        n -= k;
        o = 0;
    }
    if (locked)
        drv16_unlock_primary();
}

/* the first byte after the guard, on a whole frame */
static u32 first_free(void)
{
    u32 f = pcm_frame(&playing.hw);
    return (playing.done + card.guard + f - 1) / f * f;
}

/* the card's ring starts anew */
static void ring_starts(void)
{
    share.open = 1;
    share.epoch++;
    share.wants = share.foreign = 0;
    heard_at = 0;
    stream_update(&playing);
    share.written = first_free();
    share.silenced = playing.done + playing.ring_size;
    ring_write(0, NULL, playing.ring_size, 0);
}

static MMRESULT ring_open(const struct pcm *f)
{
    MMRESULT r = card_open(f, 1);
    if (!r)
        ring_starts();
    return r;
}

static void ring_close(void)
{
    share.open = 0;
    card_close();
}

/* This process opens DirectSound: the card at format f, or as it is when
 * another process has it open (W98RW_SndFormat says how). pump is not
 * called (it was, from WINMM's pump, until DirectSound got a thread of its
 * own); the argument stays for the export's signature. */
EXPORT MMRESULT WINAPI W98RW_SndOpen(const WAVEFORMATEX *f, void (WINAPI *pump)(void))
{
    struct pcm p;
    DWORD pid = me();
    u32 i = 0;
    (void)pump;
    if (!pcm(f, &p))
        return WAVERR_BADFORMAT;
    while (i < share.users && share.pids[i] != pid)
        i++;
    if (i == SND_PROCS)
        return MMSYSERR_ALLOCATED;
    MMRESULT r = share.open ? MMSYSERR_NOERROR : ring_open(&p);
    if (r)
        return r;
    if (!share.users) {
        share.volume = 0;
        share.leader = pid;
    }
    if (i == share.users)
        share.pids[share.users++] = pid;
    return MMSYSERR_NOERROR;
}

/* Only the process that opened the card may close it while it lives: its
 * mixer writes a VxD's ring directly, which goes with the card, and a bound
 * driver's handles are its own. DOS memory stays where it is. */
static int owners(void) { return card.drv->bound || drv16_primary; }

/* another process may be writing the ring itself, at any moment */
static int ring_written(void)
{
    for (u32 i = 0; i < share.nobjs; i++)
        if (share.objs[i].level == SND_WRITEPRIMARY && share.objs[i].pid != me())
            return 1;
    return 0;
}

/* As W98RW_SndReopen while a DirectSound driver's own sound buffers live, of
 * any process: closing the card would take them. The driver may refuse;
 * then the format stays, as with a driver that has only one. 0: there are none */
static int ring_reformat(const struct pcm *f)
{
    if (card_reformat(f) < 0)
        return 0;
    ring_starts();
    return 1;
}

static struct pcm wanted;               /* the format share.wants waits for */

/* The card in format f, for all. MMSYSERR_ALLOCATED: to be asked again,
 * its owner must close it first (W98RW_SndGive), or a program may still
 * write a VxD's ring. If the format fails, it opens in the old one again. */
EXPORT MMRESULT WINAPI W98RW_SndReopen(const WAVEFORMATEX *f)
{
    struct pcm p, old = playing.hw;
    int was = (int)share.open;
    if (!pcm(f, &p))
        return WAVERR_BADFORMAT;
    if (was && drv16_primary && ring_written())
        return MMSYSERR_ALLOCATED;
    if (was && owners() && playing.owner != me()) {
        share.wants = me();
        wanted = p;
        return MMSYSERR_ALLOCATED;
    }
    if (was && ring_reformat(&p))
        return MMSYSERR_NOERROR;
    if (was)
        ring_close();
    MMRESULT r = ring_open(&p);
    if (r && was)
        ring_open(&old);
    return r;
}

/* the owner closes the card for the process that wants it */
EXPORT VOID WINAPI W98RW_SndGive(void)
{
    if (share.open && share.wants && playing.owner == me() && !ring_reformat(&wanted))
        ring_close();
}

/* n bytes of a process's sound at ring byte at: added to what the others
 * mixed there already. epoch: of the opening it was mixed for */
EXPORT VOID WINAPI W98RW_SndAdd(DWORD epoch, DWORD at, const BYTE *src, DWORD n)
{
    if (!share.open || epoch != share.epoch || share.foreign || n > playing.ring_size)
        return;
    if ((int)(at - share.written) > 0)
        share.written = at;             /* silence up to there */
    u32 k = share.written - at;
    if (k > n)
        k = n;
    ring_write(at, src, k, 1);
    ring_write(at + k, src + k, n - k, 0);
    share.written += n - k;
}

/* silence behind the sound, up to the guard behind the card's position */
EXPORT VOID WINAPI W98RW_SndSilence(void)
{
    if (!share.open || share.foreign)
        return;
    u32 r = playing.ring_size, lim = playing.done + r - card.guard;
    u32 from = (int)(share.written - share.silenced) > 0 ? share.written : share.silenced;
    if ((int)(lim - from) <= 0)
        return;
    if (lim - from > r)
        from = lim - r;
    ring_write(from, NULL, lim - from, 0);
    share.silenced = lim;
}

/* the mixers have the ring again after a program wrote it: its sound goes */
EXPORT VOID WINAPI W98RW_SndTake(void)
{
    if (!share.open || !share.foreign)
        return;
    share.foreign = 0;
    card_pause(0);
    stream_update(&playing);
    share.written = share.silenced = first_free();
    W98RW_SndSilence();
}

/* A DirectSound object of this process has a level and the thread of its
 * window; level 0: the object goes. Returns its entry, NULL: none is free */
EXPORT struct sndobj *WINAPI W98RW_SndLevel(const void *obj, DWORD tid, DWORD level)
{
    struct sndobj *o = NULL;
    DWORD pid = me();
    for (u32 i = 0; i < SND_OBJS; i++) {
        struct sndobj *e = &share.objs[i];
        if (e->pid == pid && e->obj == obj) {
            o = e;
            break;
        }
        if (!e->pid && !o)
            o = e;
    }
    if (!o || (!level && !o->pid))
        return NULL;
    if (!level) {
        memset(o, 0, sizeof *o);
        return NULL;
    }
    if (!o->pid)
        o->playing = 0;
    o->pid = pid;
    o->obj = obj;
    o->tid = tid;
    o->level = level;
    if (o - share.objs >= (int)share.nobjs)
        share.nobjs = (u32)(o - share.objs) + 1;
    return o;
}

/* a process closed DirectSound or ended; the others go on */
static void user_gone(DWORD pid)
{
    u32 i = 0;
    while (i < share.users && share.pids[i] != pid)
        i++;
    if (i == share.users)
        return;
    share.pids[i] = share.pids[--share.users];
    drv16_buf(W98RW_DS_BUF_FREE, 0, pid, 0, (u32[3]){0});
    for (u32 k = 0; k < share.nobjs; k++)
        if (share.objs[k].pid == pid)
            memset(&share.objs[k], 0, sizeof share.objs[k]);
    while (share.nobjs && !share.objs[share.nobjs - 1].pid)
        share.nobjs--;
    if (share.leader == pid)
        share.leader = 0;               /* the next mixer that looks takes it */
    if (share.wants == pid)
        share.wants = 0;
    if (!share.users || (share.open && card.drv->bound && playing.owner == pid)) {
        if (share.open)
            ring_close();               /* a user left opens it again (mix_sync) */
    } else if (share.open && playing.owner == pid) {
        playing.owner = share.pids[0];
    }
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

EXPORT VOID WINAPI W98RW_SndClose(void) { user_gone(me()); }

/* Whoever looks at the card's position drives it: a driver that is handed
 * pieces takes them in the call. Only a bound one waits for its owner,
 * whose mixer comes by every 10 ms, and a VxD's ring needs nobody. */
static void look(void)
{
    if (share.open && !owners())
        playing.owner = me();
    stream_update(&playing);
    share.played = playing.done;
}

/* ring bytes the card took since the open */
EXPORT DWORD WINAPI W98RW_SndPlayed(void)
{
    look();
    return playing.done;
}

/* ring bytes the hardware played since the open: W98RW_SndPlayed less
 * what a driver was handed ahead of its hardware (WDM); the same on the
 * chips that play the ring themselves */
EXPORT DWORD WINAPI W98RW_SndHeard(void)
{
    look();
    if (playing.owner == me() || !card.drv->bound)
        heard_at = card_heard();
    return heard_at;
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

/* The sound buffers that a DirectSound driver mixes itself (W98RW_DS_CAPS and
 * W98RW_DS_BUF_*, kernel/dsound.c). A new one is the caller's. Returns 0, or
 * the driver's HRESULT or a Win32 error */
EXPORT DWORD WINAPI W98RW_SndBuf(DWORD op, DWORD name, DWORD d, DWORD s, DWORD out[3])
{
    if (op < W98RW_DS_CAPS || (op == W98RW_DS_BUF_FREE && !name) || !share.open)
        return ERROR_INVALID_PARAMETER;
    u32 r = drv16_buf(op, name, op == W98RW_DS_BUF_DUP ? me() : d, s, (u32 *)out);
    if (!r && op == W98RW_DS_BUF_NEW) {
        u32 o[3];
        drv16_buf(W98RW_DS_BUF_OWNER, out[0], me(), 0, o);
    }
    return r;
}

EXPORT VOID WINAPI W98RW_SndPause(BOOL on) { card_pause(on ? 1 : 0); }

PROCESS_END void ext_process_end(DWORD pid)
{
    if (share.users)
        user_gone(pid);
}
