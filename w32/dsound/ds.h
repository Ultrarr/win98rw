/* Our DSOUND.DLL: DirectSound 1 to 8 with the software mixer (the HEL),
 * on the card WINMM opens for us (W98RW_Snd* in w32/winmm/sndapi.c).
 * A private DLL (each process has its own copy and state); one process
 * at a time has the card.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DS_H
#define DS_H
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#ifndef E_PROP_ID_UNSUPPORTED
#define E_PROP_ID_UNSUPPORTED ((HRESULT)0x80070490)
#endif
#ifndef WAVE_FORMAT_EXTENSIBLE
#define WAVE_FORMAT_EXTENSIBLE 0xFFFE
#endif
#include "../lib/mini.h"

#define DS_MAXLOCK 32

/* WAVEFORMATEXTENSIBLE as the DirectX 8 SDK defines it (mmreg.h/ksmedia.h). */
typedef struct {
    WAVEFORMATEX Format;
    union { WORD wValidBitsPerSample; WORD wSamplesPerBlock; WORD wReserved; } Samples;
    DWORD dwChannelMask;
    GUID SubFormat;
} DSWAVEFMTX;

typedef signed int s32;

struct dsdata {                         /* buffer memory, shared by duplicates */
    LONG ref;
    u8 *mem;
    u32 size;
};

#define MAX_NOTIFY 64u

struct dsbuf {
    const void *const *vt;              /* IDirectSoundBuffer8 */
    const void *const *vt3d;            /* IDirectSound3DBuffer or IDirectSound3DListener */
    const void *const *vtnot;           /* IDirectSoundNotify */
    const void *const *vtks;            /* IKsPropertySet: no property sets */
    LONG ref;
    LONG iref[3];                       /* the counts of vt3d, vtnot, vtks (each its own) */
    u8 pplay;                           /* the primary: Play called (until Stop) */
    struct dsdev *dev;
    struct dsbuf *next;
    struct dsdata *data;
    WAVEFORMATEX fmt;
    DSWAVEFMTX xf;                      /* a WAVEFORMATEXTENSIBLE format as the program gave it */
    u32 xf_n;                           /* its size, 0 for plain WAVEFORMATEX */
    u32 frame, frames;                  /* bytes per frame, frames in the buffer */
    DWORD flags;
    u8 primary, playing, looping, ending;
    u8 isfloat;                         /* 32-bit float samples */
    u8 lk_lost;                         /* more locks than kept */
    u32 nlk, lk_off[DS_MAXLOCK], lk_n[DS_MAXLOCK];     /* locked pieces (ds.c lock_*) */
    LONG vol, pan;
    DWORD freq;
    u32 pos, frac;                      /* mix position: frame and 1/65536 */
    u32 start_pos, started_at;          /* where and when (ring bytes) Play began */
    u32 end_at;                         /* ring position where the data ended */
    u32 last_play;                      /* play cursor at the last notification check */
    DSBPOSITIONNOTIFY notify[MAX_NOTIFY];
    u32 nnotify;
    DS3DBUFFER p3d;
    s32 g3l, g3r;                       /* 3D gains, Q15 */
};

struct dsdev {
    const void *const *vt;              /* IDirectSound8 */
    const void *const *vtunk;           /* IUnknown: a count of its own */
    LONG ref, unkref;
    LONG all;                           /* both: the device goes at 0 */
    u8 is8, open, inited;
    DWORD level, speaker;
    HWND hwnd;
    struct dsbuf *bufs, *primary;
    WAVEFORMATEX pfmt;                  /* the card's format */
    DSWAVEFMTX afmt;          /* the format the program set on the primary buffer (afmt_n bytes) */
    u32 afmt_n;
    u32 hw_frame;
    LONG master;                        /* primary buffer volume */
    DS3DLISTENER lis;
    /* the mixer */
    u8 *ring;
    DWORD ring_size, guard;
    u32 mixed;                          /* ring bytes mixed since the open */
    u32 lead;                           /* bytes to stay ahead of the card */
    u32 silenced;                       /* the ring is mixed data or silence up to here */
    u8 nearest;                         /* 486: no interpolation */
};

extern struct dsdev *the_dev;

/* Threads of a process preempt each other in program code, and DSOUND is
 * program code (a private DLL): its methods and the mixer (run from
 * WINMM's pump, in whichever thread yields) hold ds_cs. */
extern CRITICAL_SECTION ds_cs;
static inline void ds_lock(void) { EnterCriticalSection(&ds_cs); }
static inline void ds_unlock(void) { LeaveCriticalSection(&ds_cs); }

/* capture.c */
int cap_guid_ours(LPCGUID g);
const GUID *cap_device_guid(void);
HRESULT cap_new(REFIID iid, void **out, int is8);
HRESULT duplex_new(REFIID iid, void **out);

/* mix.c */
void mix_init(struct dsdev *d);
void WINAPI ds_pump(void);
void mix_update(struct dsdev *d);       /* mix up to the lead now */
u32 buf_play_cursor(struct dsbuf *b);   /* frames */
s32 db_gain(LONG mb);                   /* hundredths of dB (<= 0) to Q15 */
void buf_3d(struct dsbuf *b);           /* g3l/g3r from the 3D parameters */
void buf_signal_stop(struct dsbuf *b);

/* WINMM's card (w32/winmm/sndapi.c), looked up at load */
struct sndapi {
    BOOL (WINAPI *supports)(const WAVEFORMATEX *f);
    LPCSTR (WINAPI *name)(void);
    MMRESULT (WINAPI *open)(const WAVEFORMATEX *f, void (WINAPI *pump)(void));
    VOID (WINAPI *close)(void);
    DWORD (WINAPI *played)(void);
    LPBYTE (WINAPI *ring)(LPDWORD size, LPDWORD guard);
    VOID (WINAPI *pause)(BOOL on);
    LPCSTR (WINAPI *driver)(void);      /* may be NULL */
};
extern struct sndapi snd;
int snd_load(void);
#endif
