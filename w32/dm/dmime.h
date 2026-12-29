/* DMIME.DLL inside: the performance (perf.c), tool graphs (graph.c),
 * segments and segment states (seg.c), standard MIDI files (smf.c) and
 * the tracks (track.c, trackld.c), styles (style.c, pattern.c, player.c),
 * music values (pitch.c), chord maps (chordmap.c) and the composer
 * (compose.c, harmony.c), bands (band.c), PCM wave playback (wave.c). See docs/directx/dmusic.md.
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

#include "events.h"
void list_free(u32 kind, struct list *l);

HRESULT seqtrack_create(REFIID r, void **out);
HRESULT tempotrack_create(REFIID r, void **out);
HRESULT timesigtrack_create(REFIID r, void **out);
HRESULT sysextrack_create(REFIID r, void **out);
HRESULT wave_create(REFIID r, void **out);
IUnknown *wave_region(IUnknown *source, DWORD first, DWORD last);
HRESULT wavetrack_create(REFIID r, void **out);
HRESULT style_create(REFIID r, void **out);
/* where and as what a track sends its messages */
struct sender {
    IDirectMusicPerformance *p;
    IDirectMusicGraph *g;               /* the performance's, NULL: none */
    DWORD vid, group;                   /* the track's number and group */
};
void *pmsg_new(const struct sender *s, u32 size);       /* NULL: no memory */
void track_send(const struct sender *s, DMUS_PMSG *m, MUSIC_TIME mt, u32 pch, DWORD type);
HRESULT styletrack_create(REFIID r, void **out);
HRESULT chordtrack_create(REFIID r, void **out);
HRESULT bandtrack_create(REFIID r, void **out);
HRESULT commandtrack_create(REFIID r, void **out);
HRESULT mutetrack_create(REFIID r, void **out);
HRESULT motiftrack_create(REFIID r, void **out);
HRESULT patterntrack_create(REFIID r, void **out);
HRESULT signposttrack_create(REFIID r, void **out);
HRESULT chordmaptrack_create(REFIID r, void **out);
HRESULT chordmap_create(REFIID r, void **out);
const WCHAR *chordmap_name(IDirectMusicChordMap *m);
HRESULT composer_create(REFIID r, void **out);
/* a band track with one band, sent at mt; NULL: no memory */
IDirectMusicTrack *band_track(IDirectMusicBand *b, MUSIC_TIME mt, MUSIC_TIME logical);

/* the object a 'DMRF' list in item names, from the loader src belongs to */
HRESULT load_reference(IStream *src, const struct chunk *item, REFCLSID cls, REFIID iid, void **out);

/* ------------------------------------------------------------ music values */

struct pitch_chord;
/* the subchord of a level, or the first; a chord as pitch.h wants it */
const DMUS_SUBCHORD *chord_level(const DMUS_CHORD_KEY *k, unsigned level);
struct pitch_chord chord_pitch(const DMUS_CHORD_KEY *k, unsigned level);
/* a command's groove level with the performance's master level, 1..100 */
int groove_level(IDirectMusicPerformance *p, int level);

/* ------------------------------------------------------------ bands */

struct perf;
HRESULT band_create(REFIID r, void **out);
HRESULT band_load(const struct chunk *form, IStream *src, IDirectMusicBand **out);
const WCHAR *band_name(IDirectMusicBand *b);
void band_play(IDirectMusicBand *b, const struct sender *o, MUSIC_TIME at);
HRESULT band_download(IDirectMusicBand *b, struct perf *p);
void band_unload(IDirectMusicBand *b, struct perf *p);          /* NULL: from all */
void band_connect(IDirectMusicBand *b, IDirectMusicCollection *c);
/* instruments downloaded for something: patch of c, played as program as */
struct dl;
IDirectMusicCollection *gm_collection(void);
HRESULT dl_add(struct dl **list, struct perf *p, IDirectMusicCollection *c, DWORD pch, u32 patch, u32 as);
int dl_drop(struct dl **list, struct perf *p);                  /* p NULL: all; 0: there were none */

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
void seg_bands_first(struct seg *s);                    /* band tracks come first, as in SE */

struct apath;
struct segstate {
    IDirectMusicSegmentState8 iface;
    LONG ref;
    struct segstate *next;              /* in the performance's list */
    struct perf *p;                     /* NULL once the performance closed */
    struct seg *seg;                    /* holds a reference */
    struct apath *path;                 /* NULL: the default */
    struct played {
        IDirectMusicTrack *t;
        void *data;
        DWORD vid;                      /* its virtual track ID */
    } tr[SEG_MAX_TRACKS];
    u32 ntr;
    MUSIC_TIME start;                   /* performance time it starts at */
    MUSIC_TIME played;                  /* performance time it is played up to */
    MUSIC_TIME seek;                    /* segment time played up to */
    MUSIC_TIME stop;                    /* performance time to stop at: MT_MAX none */
    MUSIC_TIME end;                     /* performance time it ended at, once done */
    DWORD repeats;                      /* left */
    DWORD flags;                        /* DMUS_SEGF_ */
    MUSIC_TIME pass;                    /* segment time this pass (repeat) started from */
    u8 primary, done, first, looped, flushed;
};
DWORD track_ids(struct perf *p, u32 n);                 /* n new virtual track IDs, after the result */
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
/* a notification of a track of ss, if one is wanted */
void track_notify(IDirectMusicSegmentState *ss, REFGUID g, DWORD opt, MUSIC_TIME mt);
int ss_follows(IDirectMusicSegmentState *ss);           /* a secondary segment, playing beside a primary one */
struct perf *perf_from(IUnknown *u);    /* the performance behind a performance or audiopath, NULL: none */
IDirectMusicPerformance8 *perf_iface(struct perf *p);
#endif
