/* DMIME.DLL inside: the performance (perf.c), tool graphs (graph.c),
 * segments and segment states (seg.c), standard MIDI files (smf.c) and
 * the sequence, tempo, time signature, system exclusive, band, chord,
 * style and wave tracks (track.c), PCM wave playback (wave.c). See docs/directx/dmusic.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DMIME_INT_H
#define DMIME_INT_H
#include "dm.h"

#define REFT_PER_MIN 600000000.0        /* 100 ns units in a minute */

#define TOOL_FLAGS (DMUS_PMSGF_TOOL_IMMEDIATE | DMUS_PMSGF_TOOL_QUEUE | DMUS_PMSGF_TOOL_ATTIME)

/* a set of notification types */
struct gset {
    u32 n;
    GUID g[8];
};
int gset_has(const struct gset *s, REFGUID g);
HRESULT gset_add(struct gset *s, REFGUID g);            /* S_FALSE: it was there */
int gset_del(struct gset *s, REFGUID g);                /* 0: it was not there */

/* ------------------------------------------------------------ graphs */

struct graph;
struct graph *graph_from(IDirectMusicGraph *g);         /* NULL: not one of ours */
HRESULT graph_create(REFIID r, void **out);
/* the first tool of g at or after index i that takes this message, NULL: none */
IDirectMusicTool *graph_tool(struct graph *g, u32 i, const DMUS_PMSG *m);
int graph_index(struct graph *g, IDirectMusicTool *t);  /* -1: not in g */

/* ------------------------------------------------------------ tracks */

/* What a track plays: items that start with their music time, in order. A
 * sequence (struct sevt), tempos (DMUS_IO_TEMPO_ITEM), time signatures
 * (DMUS_IO_TIMESIGNATURE_ITEM), system exclusive messages (struct sysx),
 * band changes (patch events in struct sevt). */
enum { TK_SEQ, TK_TEMPO, TK_SIG, TK_SYSEX, TK_BAND, TK_CHORD, TK_STYLE, TK_WAVE, TK_KINDS };
struct list {
    void *p;
    u32 n;
};
void list_free(u32 kind, struct list *l);

HRESULT seqtrack_create(REFIID r, void **out);
HRESULT tempotrack_create(REFIID r, void **out);
HRESULT timesigtrack_create(REFIID r, void **out);
HRESULT sysextrack_create(REFIID r, void **out);
HRESULT wave_create(REFIID r, void **out);
HRESULT wavetrack_create(REFIID r, void **out);
HRESULT style_create(REFIID r, void **out);
HRESULT styletrack_create(REFIID r, void **out);
HRESULT chordtrack_create(REFIID r, void **out);
HRESULT bandtrack_create(REFIID r, void **out);
int dl_param(REFGUID g);                 /* a parameter about downloading instruments? */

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
struct smf {                            /* what a standard MIDI file holds */
    struct list l[TK_KINDS];
    MUSIC_TIME length;
};
HRESULT smf_parse(const u8 *mem, u32 size, struct smf *out);
/* the track of one kind, which takes its list (NULL when that is empty) */
IDirectMusicTrack *track_from_smf(u32 kind, struct smf *s);

/* ------------------------------------------------------------ segments */

#define SEG_MAX_TRACKS 32
struct seg {
    IDirectMusicSegment8 iface;
    LONG ref;
    struct dmobj o;
    MUSIC_TIME length, start, loop_start, loop_end;
    DWORD repeats, resolution;
    struct segtrack {
        IDirectMusicTrack *t;
        GUID clsid;
        DWORD group, flags;
    } tr[SEG_MAX_TRACKS];
    u32 ntr;
    IDirectMusicGraph *graph;
    struct gset notes;                  /* notification types */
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
    } tr[SEG_MAX_TRACKS];
    u32 ntr;
    MUSIC_TIME start;                   /* performance time it starts at */
    MUSIC_TIME played;                  /* performance time it is played up to */
    MUSIC_TIME seek;                    /* segment time played up to */
    MUSIC_TIME stop;                    /* performance time to stop at: MT_MAX none */
    MUSIC_TIME end;                     /* performance time it ended at, once done */
    DWORD repeats;                      /* left */
    DWORD flags;                        /* DMUS_SEGF_ */
    u8 primary, done, first;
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
