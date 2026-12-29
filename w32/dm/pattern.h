/* The patterns of a style, a motif or a pattern track (pattern.c) and
 * how they play (player.c). See docs/directx/dmusic.md, "Styles".
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DM_PATTERN_H
#define DM_PATTERN_H
#include "dmime.h"

struct part {
    struct part *next;
    DMUS_IO_STYLEPART h;
    MUSIC_TIME beat, length;
    struct list notes, curves, marks;   /* DMUS_IO_STYLENOTE, _STYLECURVE, _STYLEMARKER by grid */
};

struct part_ref {
    struct part_ref *next;
    const struct part *part;
    DWORD pch;
    u8 level, mode, lock;
    u32 lead;                           /* the first reference with the same lock: it chooses */
};

struct pattern {
    struct pattern *next;
    DMUS_IO_PATTERN h;
    MUSIC_TIME length, measure;
    WCHAR name[DMUS_MAX_NAME];
    u32 *rhythm;                        /* the beats chords may change on, by measure */
    struct part_ref *refs;
    u32 nrefs;
    IDirectMusicBand *band;             /* a motif's instruments, NULL: none */
    DMUS_IO_MOTIFSETTINGS motif;        /* the resolution is a beat unless the file says */
};

/* what a style file or a pattern track holds; shared by the style and
 * the motif tracks made from it, and never changed */
struct score {
    LONG ref;
    DMUS_TIMESIGNATURE sig;
    double tempo;
    struct part *parts;
    struct pattern *patterns;
    u32 npatterns, max_refs;
};

HRESULT score_load(const struct chunk *form, IStream *src, struct score **out);
struct score *score_ref(struct score *s);
void score_drop(struct score *s);
struct score *style_score(IDirectMusicStyle *s);        /* no reference; NULL: not ours or empty */
IDirectMusicTrack *motif_track(struct score *s, const struct pattern *p);

static inline MUSIC_TIME grid_time(const struct part *p, MUSIC_TIME grid)
{
    return (MUSIC_TIME)((s64)grid * p->beat / p->h.timeSig.wGridsPerBeat);
}
static inline int is_motif(const struct pattern *p) { return (p->h.wEmbellishment & DMUS_EMBELLISHT_MOTIF) != 0; }

/* One Play call of a track */
struct playing {
    struct sender out;
    IDirectMusicSegment *seg;
    MUSIC_TIME offset;                  /* performance time of segment time 0 */
    u8 from_perf;                       /* a secondary segment follows the primary's chords */
    /* the chord asked for last, and the segment times it holds for */
    DMUS_CHORD_KEY key;
    MUSIC_TIME key_from, key_to;
};

/* What a track remembers between Play calls */
struct player;
struct player *player_new(void);
void player_free(struct player *pl);
/* plays [from, to) of a score in force in [first, last); only: the one
 * pattern to repeat, NULL: the style chooses. restart: Play does not go
 * on where the last call ended */
void player_play(struct player *pl, struct playing *c, struct score *s, const struct pattern *only,
                 MUSIC_TIME first, MUSIC_TIME last, MUSIC_TIME from, MUSIC_TIME to, int restart);
u32 dm_rand(void);
u32 emb_of(BYTE command);                /* a command as a pattern's kind, 0: a groove or none has it */
#endif
