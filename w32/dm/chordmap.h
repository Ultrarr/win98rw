/* A chord map (chordmap.c), as the composer uses it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DM_CHORDMAP_H
#define DM_CHORDMAP_H
#include "dmime.h"
#include "harmony.h"

struct signpost {
    DWORD chords, cadences;             /* DMUS_SIGNPOSTF_; how many of cad there are */
    DMUS_CHORD_KEY chord, cad[2];
};
struct cmap {
    IDirectMusicChordMap iface;
    LONG ref;
    struct dmobj o;
    DWORD scale;                        /* the pattern, its root in the top byte */
    DMUS_CHORD_KEY *palette;            /* a chord for each root, 0..23 */
    u32 npalette;
    DMUS_CHORD_KEY *chords;             /* of the graph's entries */
    struct harmony_entry *entries;
    struct harmony_link *links;
    struct signpost *signs;
    u32 nentries, nlinks, nsigns;
};
struct cmap *cmap_from(IDirectMusicChordMap *m);        /* NULL: not one of ours */
#endif
