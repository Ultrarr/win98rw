/* The tracks of DMIME.DLL: what they hold (track.c plays it, trackld.c
 * reads it from segment files).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DM_TRACK_H
#define DM_TRACK_H
#include "pattern.h"

struct wave_item {
    MUSIC_TIME mt, duration;
    DWORD pch;
    LONG volume;
    REFERENCE_TIME offset;
    DWORD part_mask, item_mask, flags, mode, group;
    IUnknown *wave;
};
struct style_ref {
    MUSIC_TIME mt;
    IDirectMusicStyle *style;
};
struct chord {
    MUSIC_TIME mt;
    DMUS_CHORD_KEY key;
};
struct command {
    MUSIC_TIME mt;
    DMUS_COMMAND_PARAM c;
};
struct band_item {
    MUSIC_TIME mt;                      /* when it is sent */
    MUSIC_TIME logical;                 /* the beat it belongs to */
    IDirectMusicBand *band;
};
struct map_ref {
    MUSIC_TIME mt;
    IDirectMusicChordMap *map;
};
struct motif_item {                     /* a motif or pattern track has one */
    MUSIC_TIME mt;
    struct score *score;
    const struct pattern *pattern;      /* of the score */
};

struct track {
    IDirectMusicTrack8 iface;
    LONG ref;
    struct dmobj o;                     /* IPersistStream only */
    u32 kind;
    struct list a;                      /* the items of its kind */
    struct list cv;                     /* a sequence's curves, DMUS_IO_CURVE_ITEM */
    u8 off;                             /* GUID_DisableTempo / _DisableTimeSig */
    u8 patches;                         /* the sequence has program changes with banks */
    u8 autodl;                          /* GUID_Enable_Auto_Download */
    IDirectMusicCollection *coll;       /* GUID_ConnectToDLSCollection */
    struct dl *dls;
};

/* a new track of a kind that takes the list, which it leaves empty; NULL:
 * no memory */
IDirectMusicTrack *track_of_list(u32 kind, struct list *l);
/* what a track of ours of this kind holds, NULL: it is another */
struct list *track_list(IDirectMusicTrack *t, u32 kind);

extern const u32 item_size[TK_KINDS];
#define CURVE_SIZE ((u32)sizeof(DMUS_IO_CURVE_ITEM))
static inline MUSIC_TIME *item_time(const struct list *l, u32 sz, u32 i) { return (MUSIC_TIME *)((u8 *)l->p + i * sz); }

void track_clear(struct track *k);
/* makes room for an item before index i and gives it zeroed; NULL: no memory */
void *item_insert(struct list *l, u32 sz, u32 i);
extern const struct dmobj_kind track_kind[TK_KINDS];
#endif
