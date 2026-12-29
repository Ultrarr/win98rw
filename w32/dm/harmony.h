/* What the composer (compose.c) decides: the grooves and signposts of a
 * shape, and a way through the chord graph of a chord map. No COM here:
 * tests/host/harmonytest.c runs it. See docs/directx/dmusic.md, "The composer".
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DM_HARMONY_H
#define DM_HARMONY_H

typedef unsigned (*harmony_rand)(void);         /* 0..32767 */

/* ------------------------------------------------------------ shapes */

struct harmony_command {
    unsigned measure;
    unsigned char command, level;               /* DMUS_COMMANDT_, 1..100 */
};
struct harmony_sign {
    unsigned measure, chords;                   /* DMUS_SIGNPOSTF_ */
};
struct harmony_plan {                           /* room for 2 * measures + 4 of each */
    struct harmony_command *commands;
    struct harmony_sign *signs;
    unsigned ncommands, nsigns;
};
/* intro and ending are lengths in measures, 0: none; together no more
 * than measures, which is at least 1. An unknown shape is a level one. */
void harmony_shape(struct harmony_plan *p, unsigned measures, unsigned shape, unsigned intro, unsigned ending,
                   harmony_rand rnd);

/* ------------------------------------------------------------ the chord graph */

struct harmony_link {
    unsigned short weight, min, max, to;        /* beats the chord before it lasts; to: an entry's index */
};
#define HARMONY_START 2                         /* DMUS_IO_CHORDENTRY flags */
#define HARMONY_END 4
struct harmony_entry {
    unsigned pattern, first, nlinks;            /* its links in the graph's */
    unsigned char root, flags;
};
struct harmony_graph {
    const struct harmony_entry *entries;
    const struct harmony_link *links;
    unsigned nentries;
};
struct harmony_step {
    unsigned entry, beat;
};
#define HARMONY_MAX_BEATS 256
struct harmony_search {                         /* harmony_path's workspace */
    const struct harmony_graph *g;
    const struct harmony_entry *to;
    unsigned beats, bar, lo, hi, budget;
    harmony_rand rnd;
    struct harmony_step *out;
    unsigned dead[HARMONY_MAX_BEATS][8];        /* entries that lead nowhere from a beat */
};
/* the same chord wherever its octave is */
int harmony_same(unsigned pattern_a, unsigned root_a, unsigned pattern_b, unsigned root_b);
/* A way from one chord to the other in this many beats. Returns the
 * number of steps, the first at beat 0 and the last at the end (room for
 * beats + 1), 0: there is none. bar: beats of a measure; activity 0..3:
 * chords last about half a bar, a bar, one or two bars, two bars or more. */
unsigned harmony_path(struct harmony_search *s, const struct harmony_graph *g, const struct harmony_entry *from,
                      const struct harmony_entry *to, unsigned beats, unsigned bar, unsigned activity, harmony_rand rnd, struct harmony_step *out);
#endif
