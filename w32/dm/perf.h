/* The performance, between perf.c (time, messages, segment states),
 * perfif.c (its interface) and apath.c (its audiopaths). Everything here
 * is called with the performance's lock held.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef PERF_H
#define PERF_H
#include "dmime.h"

#define MAX_PORTS 8
#define MAX_TEMPO 64
#define MAX_NOTES 64                    /* notifications waiting for the application */
#define TICK_MS 10

struct pport {
    IDirectMusicPort *port;
    IDirectMusicBuffer *buf;
    IReferenceClock *lat;               /* its latency clock */
    DWORD groups;
    u8 dirty;
};

struct pmap {                           /* a performance channel */
    u8 used, port;
    u8 mch;
    short transpose;                    /* semitones, from a band */
    DWORD group;
};

struct tpt {
    MUSIC_TIME mt;
    REFERENCE_TIME rt;
    double tempo;                       /* of the music */
    double eff;                         /* times the master tempo */
};

struct gparam {
    struct gparam *next;
    GUID g;
    DWORD size;
    u8 data[];
};

struct apath {
    IDirectMusicAudioPath iface;
    LONG ref;
    struct apath *next;
    struct perf *p;                     /* NULL once the performance closed */
    u32 base, count;
    LONG vol, vol_from, vol_to;
    REFERENCE_TIME ramp_at, ramp_len;
    u8 active, ramping;
};

/* messages in a row */
struct pmq {
    struct pm *first, *last;
};

struct perf {
    IDirectMusicPerformance8 iface;
    IDirectMusicGraph graph;            /* StampPMsg through the whole chain */
    IDirectMusicTool tool;              /* the output tool */
    LONG ref;
    CRITICAL_SECTION cs;
    IDirectMusic8 *dm;
    IDirectSound *ds;
    IReferenceClock *clock;
    struct pport ports[MAX_PORTS];
    u32 nports;
    IDirectMusicPort *defport;          /* made by AddPort(NULL) or for audiopaths */
    struct pmap *map;
    u32 nmap;
    struct tpt tm[MAX_TEMPO];
    u32 ntm;
    float master_tempo;
    LONG master_vol;
    char groove;
    BOOL autodl;
    struct gparam *gparams;
    DWORD prepare_ms, bumper_ms;
    struct pmq queue;                   /* by reference time */
    struct pmq imm;                     /* for immediate tools */
    struct pmq notes;                   /* notifications for the application */
    u32 nnotes;
    struct segstate *states;
    struct segstate *cur;               /* whose tracks are playing (on the thread) */
    HANDLE thread, wake;
    DWORD tid;
    volatile LONG quit;
    HANDLE notify;
    REFERENCE_TIME notify_keep;
    struct gset ntypes;
    IDirectMusicGraph *ugraph;          /* SetGraph */
    struct apath *paths, *defpath;
    u32 next_pch;                       /* for the next audiopath */
    DWORD tracks;                       /* the last virtual track ID */
    LONG applied_vol;
    DMUS_AUDIOPARAMS aparams;
    u8 music_on, inited;
};

static inline struct perf *pf(IDirectMusicPerformance8 *t) { return (struct perf *)t; }
static inline DMUS_PMSG *msg_of(struct pm *h) { return (DMUS_PMSG *)(h + 1); }
static inline int ours_tool(struct perf *p, IDirectMusicTool *t) { return t == &p->tool; }

/* perf.c: time */
REFERENCE_TIME perf_now(struct perf *p);
REFERENCE_TIME mt2rt(struct perf *p, MUSIC_TIME mt);
MUSIC_TIME rt2mt(struct perf *p, REFERENCE_TIME rt);
void tpt_add(struct perf *p, MUSIC_TIME mt, REFERENCE_TIME rt, double tempo);
void master_tempo_set(struct perf *p, float f);
REFERENCE_TIME latency(struct perf *p);
REFERENCE_TIME queue_time(struct perf *p);
MUSIC_TIME time_resolve(struct perf *p, MUSIC_TIME mt, DWORD flags);

/* messages; the magic of one that waits in a queue */
#define PM_QUEUED 0x51554555u
struct pm *q_take(struct pmq *q);
DMUS_PMSG *pm_alloc(u32 cb);
void pm_free(struct perf *p, DMUS_PMSG *m);
HRESULT pm_stamp(struct perf *p, DMUS_PMSG *m);
HRESULT pm_send(struct perf *p, DMUS_PMSG *m);
struct pm *note_take(struct perf *p);
HRESULT wave_play(struct perf *p, DMUS_WAVE_PMSG *m);
HRESULT out_process(struct perf *p, DMUS_PMSG *m);

/* the ports and their channels */
struct pmap *pmap(struct perf *p, DWORD pch);
void port_flush(struct pport *pp);
void port_flush_all(struct perf *p);
void out_short1(struct perf *p, struct pmap *m, REFERENCE_TIME rt, u8 st, u8 b1, u8 b2);
void apply_volume(struct perf *p);

/* segment states, and the thread that plays them */
void stop_state(struct perf *p, struct segstate *ss, MUSIC_TIME at);
void rewind_state(struct perf *p, struct segstate *ss, MUSIC_TIME at);
MUSIC_TIME ss_origin(const struct segstate *ss);
MUSIC_TIME ss_end(struct segstate *ss);
struct segstate *ss_primary(struct perf *p, MUSIC_TIME mt);
DWORD WINAPI perf_thread(void *arg);

/* perfif.c */
HRESULT ugraph(struct perf *p);

/* apath.c */
struct apath *path_new(struct perf *p, DWORD pchs);
extern const IDirectMusicAudioPathVtbl path_vt;
#endif
