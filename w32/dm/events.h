/* Track data shared by the SMF reader and DMIME.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef DMIME_EVENTS_H
#define DMIME_EVENTS_H

/* What a track plays: items that start with their music time, in order. A
 * sequence (struct sevt), tempos (DMUS_IO_TEMPO_ITEM), time signatures
 * (DMUS_IO_TIMESIGNATURE_ITEM), system exclusive messages (struct sysx),
 * the rest as in track.h. */
enum { TK_SEQ, TK_TEMPO, TK_SIG, TK_SYSEX, TK_BAND, TK_CHORD, TK_STYLE, TK_WAVE,
       TK_COMMAND, TK_MUTE, TK_MOTIF, TK_PATTERN, TK_SIGN, TK_MAP, TK_KINDS };
struct list {
    void *p;
    u32 n;
};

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

static inline void free_sysex(struct sysx *events, u32 n)
{
    for (u32 i = 0; i < n; i++)
        mem_free(events[i].data);
}

/* list_part copied pointers from the source. Until each allocation
 * succeeds only the preceding events belong to the clone. */
static inline int clone_sysex(struct list *copy)
{
    struct sysx *e = copy->p;
    for (u32 i = 0; i < copy->n; i++) {
        u8 *data = mem_alloc(e[i].len);
        if (!data) {
            copy->n = i;
            return 0;
        }
        memcpy(data, e[i].data, e[i].len);
        e[i].data = data;
    }
    return 1;
}
#endif
