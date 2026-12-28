/* Our DSOUND.DLL: DirectSound 1 to 8 with the software mixer (the HEL),
 * on the card WINMM opens for us (W98RW_Snd* in w32/winmm/sndapi.c).
 * A private DLL (each process has its own copy and state); what the
 * processes share is WINMM's (struct sndshare).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DS_H
#define DS_H
#include <windows.h>
#include <mmsystem.h>
#include <dsound.h>
#include <mediaobj.h>
#ifndef E_PROP_ID_UNSUPPORTED
#define E_PROP_ID_UNSUPPORTED ((HRESULT)0x80070490)
#endif
#ifndef WAVE_FORMAT_EXTENSIBLE
#define WAVE_FORMAT_EXTENSIBLE 0xFFFE
#endif
#include "../lib/com.h"
#include "../lib/sndshare.h"

#define DS_MAXLOCK 32

/* WAVEFORMATEXTENSIBLE as the DirectX 8 SDK defines it (mmreg.h/ksmedia.h). */
typedef struct {
    WAVEFORMATEX Format;
    union { WORD wValidBitsPerSample; WORD wSamplesPerBlock; WORD wReserved; } Samples;
    DWORD dwChannelMask;
    GUID SubFormat;
} DSWAVEFMTX;

typedef signed int s32;

/* defined in ds.c (INITGUID): our playback and capture devices (made up
 * for win98rw), and the sample types and format of KS and DMO */
DEFINE_GUID(W98RW_DSDEV, 0x77393872, 0x7773, 0x4453, 0x8B, 0x31, 0x36, 0x00, 0x00, 0x00, 0x00, 0x01);
DEFINE_GUID(W98RW_DSCDEV, 0x77393872, 0x7773, 0x4453, 0x8B, 0x31, 0x36, 0x00, 0x00, 0x00, 0x00, 0x02);
DEFINE_GUID(SUBTYPE_PCM, 0x00000001, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71);
DEFINE_GUID(SUBTYPE_FLOAT, 0x00000003, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71);
DEFINE_GUID(TYPE_AUDIO, 0x73647561, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71);
DEFINE_GUID(FORMAT_WAVE, 0x05589F81, 0xC356, 0x11CE, 0xBF, 0x01, 0x00, 0xAA, 0x00, 0x55, 0x59, 0x5A);
#define WAVE_FORMAT_FLOAT_ 3            /* WAVE_FORMAT_IEEE_FLOAT */

/* The 3D settings that wait for CommitDeferredSettings, one bit for each
 * method that sets one (dsbuf.dset, dsdev.dset) */
enum { D3_CONE = 1, D3_CONEOR = 2, D3_CONEVOL = 4, D3_MAX = 8, D3_MIN = 16, D3_MODE = 32, D3_POS = 64, D3_VEL = 128 };
enum { DL_DIST = 1, DL_DOP = 2, DL_OR = 4, DL_POS = 8, DL_ROLL = 16, DL_VEL = 32 };
#define D3_ALL 0xFFu
#define DL_ALL 0x3Fu

struct dsdata {                         /* buffer memory, shared by duplicates */
    LONG ref;
    u8 *mem;
    u32 size;
    u32 hw;                             /* the driver's buffer that mem belongs to, 0: mem is ours */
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
    u8 lost;                            /* a program has written the primary buffer since (until Restore) */
    u8 isfloat;                         /* 32-bit float samples */
    u8 lk_lost;                         /* more locks than kept */
    u32 nlk, lk_off[DS_MAXLOCK], lk_n[DS_MAXLOCK];     /* locked pieces (buf.c lock_*) */
    LONG vol, pan;
    DWORD freq;
    u32 pos, frac;                      /* mix position: frame and 1/65536 */
    u32 start_pos, started_at;          /* where and when (ring bytes) Play began */
    u32 end_at;                         /* ring position where the data ended */
    u32 last_play;                      /* play cursor at the last notification check */
    DSBPOSITIONNOTIFY notify[MAX_NOTIFY];
    u32 nnotify;
    DS3DBUFFER p3d, d3d;                /* what is heard; what CommitDeferredSettings sets of it */
    u32 dset;                           /* which of d3d wait for it: D3_* */
    s32 g3l, g3r;                       /* 3D gains, Q15 */
    u8 acquired;                        /* DSBCAPS_LOCDEFER: given its resources (AcquireResources, Play) */
    /* DirectSound 8 effects (fx.c) */
    struct dsfx *fx;                    /* nfx of them */
    u32 nfx;
    u8 *fxmem;                          /* the data after the effects, what the mixer reads */
    u32 fx_next;                        /* the next frame the effects process */
    /* a buffer that the card's driver mixes (hw.c) */
    u32 hw;                             /* its name, 0: the mixer mixes this one */
    u8 hw_heard, hw_told;               /* the volume it has: with the focus; at all */
    LONG hw_all;                        /* and with this one of the primary buffer */
    u32 hw_sides, hw_db;
};

struct dsdev {
    const void *const *vt;              /* IDirectSound8 */
    const void *const *vtunk;           /* IUnknown: a count of its own */
    LONG ref, unkref;
    LONG all;                           /* both: the device goes at 0 */
    u8 is8, open, inited;               /* open: it holds the card (card.users) */
    DWORD level, speaker;               /* level: 0 until SetCooperativeLevel */
    DWORD tid;                          /* the thread of its window: heard while that has the foreground */
    u8 lost;                            /* DSSCL_WRITEPRIMARY: the primary went with the foreground (until Restore) */
    struct sndobj *slot;                /* what the other processes see of it, or NULL */
    struct dsdev *next;                 /* card.devs */
    struct dsbuf *bufs, *primary;
    DS3DLISTENER lis, dlis;             /* as p3d and d3d of a buffer */
    u32 dset;                           /* DL_* */
};

/* The card and the mixer, one per process: every DirectSound object of
 * the process plays through it (each one's buffers are mixed together),
 * as several DirectSound objects on one device share its primary buffer
 * on Windows. With other processes it shares snd.share. */
struct dscard {
    struct dsdev *devs;                 /* the DirectSound objects, inited ones first opened */
    u32 users;                          /* objects that hold the card */
    WAVEFORMATEX pfmt;                  /* the card's format */
    WAVEFORMATEX want;                  /* this process's, which the card gets when it leads (mix_sync) */
    u8 wants;                           /* the program set it */
    u8 held;                            /* a program had the ring at the last look */
    DWORD pid;                          /* ours */
    u32 epoch;                          /* the opening of the card that ring and mixed belong to */
    DSWAVEFMTX afmt;                    /* the format the program set on the primary buffer (afmt_n bytes) */
    u32 afmt_n;
    u32 hw_frame;
    /* the mixer */
    u8 *ring;
    DWORD ring_size, guard;
    u32 mixed;                          /* ring bytes mixed since the open */
    u32 heard;                          /* ring bytes the hardware had played at the last look */
    u32 lead;                           /* bytes to stay ahead of the card */
    u8 nearest;                         /* 486: no interpolation */
};

extern struct dscard card;

/* Threads of a process preempt each other in program code, and DSOUND is
 * program code (a private DLL). Its methods hold ds_cs. The mixer
 * thread tries the same lock and skips a busy tick. */
extern CRITICAL_SECTION ds_cs;
static inline void ds_lock(void) { EnterCriticalSection(&ds_cs); }
static inline void ds_unlock(void) { LeaveCriticalSection(&ds_cs); }
/* in a method: the lock is held from here to the return */
#define LOCKED HOLD(&ds_cs)

/* a buffer from the pointer to one of its interfaces */
#define BUF(p) ((struct dsbuf *)(p))
#define BUF3D(p) OBJ(struct dsbuf, vt3d, p)
#define BUFNOT(p) OBJ(struct dsbuf, vtnot, p)
#define BUFKS(p) OBJ(struct dsbuf, vtks, p)

/* ds.c */
void dev_release_check(struct dsdev *d);        /* frees it without references and buffers */

/* dsfmt.c */
void pcm(WAVEFORMATEX *f, u32 rate, int bits, int ch);
int fmt_float(const WAVEFORMATEX *f);
HRESULT fmt_check(const WAVEFORMATEX *f, int primary);
u32 fmt_keep(DSWAVEFMTX *dst, const WAVEFORMATEX *f);
void nearest_hw(const WAVEFORMATEX *f, WAVEFORMATEX *o);
HRESULT format_out(const WAVEFORMATEX *src, DWORD n, LPWAVEFORMATEX f, DWORD size, LPDWORD written);

/* buf.c */
struct dsbuf *new_buf(struct dsdev *d, DWORD flags);
void free_buf(struct dsbuf *b);
HRESULT WINAPI b_qi(void *self, REFIID iid, void **out);
ULONG count_drop(struct dsbuf *b, LONG *count);
int notify_ok(DWORD n, LPCDSBPOSITIONNOTIFY p, u32 size);

/* fx.c */
int fx_format_ok(const WAVEFORMATEX *f, int isfloat);
HRESULT fx_set(struct dsbuf *b, DWORD n, LPDSEFFECTDESC d, LPDWORD res);
HRESULT fx_getobj(struct dsbuf *b, REFGUID g, DWORD idx, REFGUID iid, LPVOID *out);
HRESULT fx_acquire(struct dsbuf *b, DWORD flags, DWORD n, LPDWORD res);
void fx_release(struct dsbuf *b);
void fx_ahead(struct dsbuf *b, u32 need);       /* effects over the next `need` frames */
void fx_restart(struct dsbuf *b, int play);

/* capture.c */
extern CRITICAL_SECTION cap_cs;
int cap_guid(LPCGUID g);                /* names the capture device */
HRESULT cap_new(REFIID iid, void **out);
HRESULT cap_new8(REFIID iid, void **out);
HRESULT duplex_new(REFIID iid, void **out);

void primary_plays(struct dsbuf *b, int on);    /* for the mixer */
void ring_program(void);                /* a program is about to write the ring */

/* IUnknown of a buffer's other interfaces: the k-th count of iref */
#define BUF_UNKNOWN(pre, OF, k) \
    static HRESULT WINAPI pre##_qi(void *self, REFIID iid, void **out) { return b_qi(OF(self), iid, out); } \
    static ULONG WINAPI pre##_addref(void *self) { return (ULONG)InterlockedIncrement(&OF(self)->iref[k]); } \
    static ULONG WINAPI pre##_release(void *self) { return count_drop(OF(self), &OF(self)->iref[k]); }

/* ds3d.c */
extern const void *const b3d_vt[], *const lis_vt[];
void buf_3d(struct dsbuf *b);           /* g3l/g3r from the 3D parameters */

/* hw.c */
int hw_card(void);                      /* the card's driver has buffers of its own */
int hw_caps(LPDSCAPS c);
int hw_new(struct dsbuf *b, u32 size);  /* its data in the driver's memory; 0: ours to do */
void hw_dup(struct dsbuf *b);
void hw_acquire(struct dsbuf *b);
void hw_free(struct dsbuf *b);
void hw_free_data(struct dsdata *m);
void hw_forget(void);
void hw_poll(struct dsbuf *b, LPDWORD play, LPDWORD write);
HRESULT hw_play(struct dsbuf *b, int looping);
void hw_stop(struct dsbuf *b);
void hw_setpos(struct dsbuf *b);        /* to b->pos */
HRESULT hw_setfreq(struct dsbuf *b, u32 hz);
void hw_wrote(struct dsbuf *b, u32 off, u32 n);
void hw_volume(struct dsbuf *b);

/* mix.c */
s32 db_gain(LONG mb);
LONG gain_db(s32 g);
void buf_gains(const struct dsbuf *b, s32 *l, s32 *r);
int buf_heard(const struct dsbuf *b);   /* it has the focus it needs */
void mix_run(int on);
int mix_open(const WAVEFORMATEX *f, int again);  /* the card, or again in another format; MMSYSERR_* */
const struct sndobj *ring_writer(void); /* a program that writes the primary buffer is in front */
int focus_has(const struct dsdev *d);   /* the foreground window is of the thread of d's window */
DWORD window_thread(HWND h);            /* 0: none */
void mix_update(void);                  /* the foreground, the other programs, and mix up to the lead */
void mix_look(void);                    /* only where the card is, unless there is more to do */
void mix_watch(void);                   /* only who has the card, for a buffer the mixer has nothing to do with */
u32 buf_play_cursor(const struct dsbuf *b);    /* frames, at the last look */
void buf_signal_stop(struct dsbuf *b);
void buf_signal_start(struct dsbuf *b);   /* Play: notifications at the start position */

/* WINMM's card (w32/winmm/sndapi.c), looked up at load */
struct sndapi {
    VOID (WINAPI *ahead)(void);         /* the search for the card, others may run */
    BOOL (WINAPI *supports)(const WAVEFORMATEX *f);
    LPCSTR (WINAPI *name)(void);
    MMRESULT (WINAPI *open)(const WAVEFORMATEX *f, void (WINAPI *pump)(void));
    MMRESULT (WINAPI *reopen)(const WAVEFORMATEX *f);
    VOID (WINAPI *close)(void);
    VOID (WINAPI *give)(void);          /* a bound driver to the process that waits for it */
    VOID (WINAPI *add)(DWORD epoch, DWORD at, const BYTE *src, DWORD n);
    VOID (WINAPI *silence)(void);
    VOID (WINAPI *take)(void);          /* the ring back from a program that wrote it */
    struct sndobj *(WINAPI *level)(const void *obj, DWORD tid, DWORD level);
    struct sndshare *share;             /* set as soon as open is */
    DWORD (WINAPI *played)(void);       /* where the mixer may write from */
    DWORD (WINAPI *heard)(void);        /* what the hardware played; played without one */
    LPBYTE (WINAPI *ring)(LPDWORD size, LPDWORD guard);
    VOID (WINAPI *pause)(BOOL on);
    LPCSTR (WINAPI *driver)(void);      /* may be NULL */
    BOOL (WINAPI *lock)(DWORD off, DWORD n);    /* round writes into the ring; may be NULL */
    VOID (WINAPI *format)(LPWAVEFORMATEX f);    /* what the card opened at; may be NULL */
    VOID (WINAPI *unlock)(void);        /* after a lock that said TRUE */
    DWORD (WINAPI *buf)(DWORD op, DWORD name, DWORD d, DWORD s, DWORD out[3]);     /* the driver's sound buffers; may be NULL */
};
extern struct sndapi snd;
int snd_load(void);
#endif
