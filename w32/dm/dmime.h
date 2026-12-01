/* DMIME.DLL inside: the performance (perf.c), tool graphs (graph.c),
 * segments and segment states (seg.c), standard MIDI files (smf.c) and
 * the sequence, tempo, time signature and system exclusive tracks
 * (track.c). See docs/directx/dmusic.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DMIME_INT_H
#define DMIME_INT_H
#include "dm.h"
#include <dsound.h>

#define REFT_PER_MIN 600000000.0        /* 100 ns units in a minute */

/* ------------------------------------------------------------ graphs */

struct graph;
struct graph *graph_from(IDirectMusicGraph *g);         /* NULL: not one of ours */
HRESULT graph_create(REFIID r, void **out);
/* the first tool of g at or after index i that takes this message; its
 * index in *at. NULL: none */
IDirectMusicTool *graph_tool(struct graph *g, u32 i, const DMUS_PMSG *m, u32 *at);
int graph_index(struct graph *g, IDirectMusicTool *t);  /* -1: not in g */

/* ------------------------------------------------------------ tracks */

HRESULT seqtrack_create(REFIID r, void **out);
HRESULT tempotrack_create(REFIID r, void **out);
HRESULT timesigtrack_create(REFIID r, void **out);
HRESULT sysextrack_create(REFIID r, void **out);

/* what a standard MIDI file holds, for track.c to take over */
struct sevt {                           /* a sequence track event */
    MUSIC_TIME mt, dur;
    u32 pch;
    s16 off;
    u8 st, b1, b2;
    u8 patch;                           /* a program change with its bank: msb, lsb */
    u8 msb, lsb;
};
struct sysx {
    MUSIC_TIME mt;
    u32 pch, len;
    u8 *data;
};
struct smf {
    struct sevt *ev;
    u32 nev;
    DMUS_IO_TEMPO_ITEM *tempo;
    u32 ntempo;
    DMUS_IO_TIMESIGNATURE_ITEM *sig;
    u32 nsig;
    struct sysx *sx;
    u32 nsx;
    MUSIC_TIME length;
};
HRESULT smf_parse(const u8 *mem, u32 size, struct smf *out);
void smf_free(struct smf *s);
/* tracks made from one, which take its arrays (NULL when it has none) */
IDirectMusicTrack *seqtrack_from_smf(struct smf *s);
IDirectMusicTrack *tempotrack_from_smf(struct smf *s);
IDirectMusicTrack *timesigtrack_from_smf(struct smf *s);
IDirectMusicTrack *sysextrack_from_smf(struct smf *s);

/* ------------------------------------------------------------ segments */

#define SEG_MAX_TRACKS 32
struct seg {
    IDirectMusicSegment8 iface;
    IDirectMusicObject obj;
    IPersistStream ps;
    LONG ref;
    DMUS_OBJECTDESC desc;
    MUSIC_TIME length, start, loop_start, loop_end;
    DWORD repeats, resolution;
    struct {
        IDirectMusicTrack *t;
        GUID clsid;
        DWORD group, flags;
    } tr[SEG_MAX_TRACKS];
    u32 ntr;
    IDirectMusicGraph *graph;
    GUID ntype[8];                      /* notification types */
    u32 nntype;
};
struct seg *seg_from(IDirectMusicSegment *s);           /* NULL: not one of ours */
HRESULT seg_create(REFIID r, void **out);

struct perf;
struct apath;
struct segstate {
    IDirectMusicSegmentState8 iface;
    LONG ref;
    struct segstate *next;              /* in the performance's list */
    struct perf *p;                     /* NULL once the performance closed */
    struct seg *seg;                    /* holds a reference */
    struct apath *path;                 /* NULL: the default */
    struct {
        IDirectMusicTrack *t;
        void *data;
        DWORD group;
    } tr[SEG_MAX_TRACKS];
    u32 ntr;
    MUSIC_TIME start;                   /* performance time it starts at */
    MUSIC_TIME played;                  /* performance time it is played up to */
    MUSIC_TIME seek;                    /* segment time played up to */
    MUSIC_TIME stop;                    /* performance time to stop at: MT_MAX none */
    MUSIC_TIME end;                     /* performance time it ended at, once done */
    DWORD repeats;                      /* left */
    DWORD flags;                        /* DMUS_SEGF_ */
    u8 primary, done, first, aborted, almost;
};
HRESULT segstate_new(struct seg *s, struct perf *p, DWORD flags, struct segstate **out);
void segstate_endplay(struct segstate *ss);             /* tracks' EndPlay */

/* ------------------------------------------------------------ the performance */

/* a performance message as AllocPMsg hands it out has this in front */
struct pm {
    struct pm *next;
    struct segstate *ss;                /* sent by its tracks: flushed when it stops */
    u32 magic;
    u16 pad;                            /* a curve: started */
    u16 tagged;                         /* ss and the audiopath's channels applied */
};
#define PM_MAGIC 0x4D505744u
static inline struct pm *pm_of(DMUS_PMSG *m) { return (struct pm *)m - 1; }

HRESULT perf_create(REFIID r, void **out);
struct perf *perf_from(IUnknown *u);    /* the performance behind a performance or audiopath, NULL: none */
IDirectMusicPerformance8 *perf_iface(struct perf *p);
#endif
