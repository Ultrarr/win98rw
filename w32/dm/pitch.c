/* Music values and MIDI notes under a chord. See docs/directx/dmusic.md
 * ("Notes under a chord") for the rules and how they were found.
 *
 * A music value is an octave, a position in the chord, scale steps above
 * it and an accidental, four bits each. The octave and the accidental are
 * signed: E and F are the octaves -2 and -1, 9 to F the accidentals -7 to
 * -1.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pitch.h"

#define MAJOR 0xAB5
#define BITS 32                         /* the scale is known up to here */
#define NOWHERE (-1000)

struct value {
    int octave, chord, steps, accidental;
};

static struct value unpack(unsigned v)
{
    struct value r = { v >> 12 & 15, v >> 8 & 15, v >> 4 & 7, v & 15 };
    if (r.octave >= 14)
        r.octave -= 16;
    if (r.accidental > 8)
        r.accidental -= 16;
    return r;
}

/* What a value that is a note counts from. Both roots together are the
 * chord's an octave down. */
static int note_root(const struct pitch_chord *c, unsigned mode)
{
    if ((mode & (PM_KEY | PM_CHORD)) == (PM_KEY | PM_CHORD))
        return c->root - 12;
    return mode & PM_CHORD ? c->root : mode & PM_KEY ? c->key : 0;
}

/* the notes of the scale, bit 0 a C */
static unsigned scale_notes(const struct pitch_chord *c)
{
    unsigned s = c->scale & 0xFFF, p = 0;
    if (!s)
        s = MAJOR;
    for (unsigned i = 0; i < BITS; i++)
        if (s >> ((i + 24 - c->scale_root % 12) % 12) & 1)
            p |= 1u << i;
    return p;
}

static int in_scale(unsigned scale, int n) { return n < 0 || n >= BITS || (scale >> n & 1); }

/* the note n steps up the scale; past its end every other half step */
static int climb(unsigned scale, int at, int steps)
{
    while (steps-- > 0) {
        int n = at + 1;
        while (n < BITS && (n < 0 || !(scale >> n & 1)))
            n++;
        at = n < BITS ? n : at < BITS ? at + 2 : at + 1;
    }
    return at;
}

static int by_size(int *n, int count)   /* sorts, for a handful */
{
    for (int i = 1; i < count; i++)
        for (int k = i; k > 0 && n[k - 1] > n[k]; k--) {
            int t = n[k];
            n[k] = n[k - 1];
            n[k - 1] = t;
        }
    return count;
}

/* The notes of the chord above the octave's base. With the key as the
 * root (a pedal point) it is the inversion whose first note is nearest
 * the key, the upper one of two equally near. */
static int chord_notes(const struct pitch_chord *c, unsigned mode, int root, int *out)
{
    int n = 0;
    for (int i = 0; i < 24; i++)
        if (c->chord >> i & 1)
            out[n++] = i;
    if (!n)
        out[n++] = 0;
    if ((mode & PM_CHORD) || !(mode & PM_KEY)) {
        for (int i = 0; i < n; i++)
            out[i] += root;
        return n;
    }
    int octave = out[n - 1] < 12 ? 12 : 24, notes[24], best = 1000;
    for (int turn = 0; turn < octave; turn += 12) {
        for (int i = 0; i < n; i++) {
            notes[i] = 0;
            for (int k = 0, seen = 0; k < 24; k++)
                if (c->chord >> k & 1 && seen++ == i)
                    notes[i] = k;
            notes[i] = ((notes[i] + c->root - c->key + turn) % octave + octave) % octave;
        }
        by_size(notes, n);
        for (int down = 0; down < n; down++) {
            int first = down ? notes[n - down] - octave : notes[0], dist = first < 0 ? -first : first;
            if (dist >= best)
                continue;
            best = dist;
            for (int i = 0; i < n; i++)
                out[i] = root + (i < down ? notes[n - down + i] - octave : notes[i - down]);
        }
    }
    return n;
}

/* the note of a value before it is brought into the range of MIDI */
static int note_at(const struct pitch_chord *c, unsigned mode, struct value v)
{
    unsigned scale = scale_notes(c);
    int base = v.octave * 12, root = mode & PM_CHORD ? c->root : mode & PM_KEY ? c->key : 0;
    if (mode & PM_CHORD)
        base -= 12;
    if (root >= 12) {
        root -= 12;
        base += 12;
    }
    if (mode & PM_CHORD_STEPS) {
        int notes[24], n = chord_notes(c, mode, root, notes);
        if (v.chord < n) {
            int at = notes[v.chord];
            if (v.steps && !in_scale(scale, at))
                at = climb(scale, at, 1);
            return base + climb(scale, at, v.steps) + v.accidental;
        }
        if (!(mode & PM_SCALE_STEPS))
            return NOWHERE;
    }
    int at = in_scale(scale, root) ? root : climb(scale, root, 1);
    return base + climb(scale, at, v.chord * 2 + v.steps) + v.accidental;
}

enum pitch_result pitch_to_midi(const struct pitch_chord *c, unsigned mode, unsigned short value, int *midi)
{
    enum pitch_result r = PITCH_OK;
    int n;
    if (mode > 15)
        return PITCH_BAD;
    if (!(mode & (PM_SCALE_STEPS | PM_CHORD_STEPS)))   /* the value is a note */
        n = value + note_root(c, mode);
    else
        n = note_at(c, mode, unpack(value));
    if (n == NOWHERE || n == 0x1000)    /* SE has no note for this sum either */
        return PITCH_NONE;
    while (n < 0) {
        n += 12;
        r = PITCH_UP;
    }
    if (n > 127) {
        n -= (n - 127 + 11) / 12 * 12;
        r = PITCH_DOWN;
    }
    *midi = n;
    return r;
}

enum pitch_result pitch_from_midi(const struct pitch_chord *c, unsigned mode, unsigned midi, unsigned short *value)
{
    enum pitch_result r = PITCH_OK;
    int note = (int)midi, count = 16;
    if (mode > 15 || midi > 127)
        return PITCH_BAD;
    if (!(mode & (PM_SCALE_STEPS | PM_CHORD_STEPS))) {
        note -= note_root(c, mode);
        for (; note < 0; note += 12)
            r = PITCH_UP;
        *value = (unsigned short)note;
        return r;
    }
    if (!(mode & (PM_KEY | PM_CHORD)) && c->root)
        return PITCH_NONE;              /* chord notes without a root */
    struct pitch_chord k = *c;
    if ((mode & PM_KEY) && !(mode & PM_CHORD) && note < c->key) {
        note += 12;
        r = PITCH_UP;
    }
    if (mode & PM_CHORD_STEPS) {
        if (!(k.chord & 0xFFFFFF)) {    /* no chord: the triad of the scale */
            unsigned scale = scale_notes(c);
            int root = c->root % 12, at = in_scale(scale, root) ? root : climb(scale, root, 1);
            k.chord = 1u | 1u << (climb(scale, at, 2) - root) | 1u << (climb(scale, at, 4) - root);
        }
        count = 0;
        for (int i = 0; i < 24; i++)
            count += k.chord >> i & 1;
    }
    /* the highest octave, then chord note, then scale step not above the note */
    struct value v = { -3, 0, 0, 0 }, t;
    for (t = v; t.octave < 14; v = t) {
        t.octave++;
        if (note_at(&k, mode, t) > note)
            break;
    }
    struct value over = v;
    over.octave++;
    int top = note_at(&k, mode, over), next = NOWHERE;
    for (t = v; ++t.chord < count; v = t) {
        next = note_at(&k, mode, t);
        if (next > note || next >= top)
            break;
        next = NOWHERE;
    }
    for (t = v; ++t.steps < 8 && note_at(&k, mode, t) <= note; v = t)
        ;
    v.accidental = note - note_at(&k, mode, v);
    if (v.accidental && next == note + 1 && next < top)
        v = (struct value){ v.octave, v.chord + 1, 0, 15 };
    *value = (unsigned short)((v.octave & 15) << 12 | v.chord << 8 | v.steps << 4 | (v.accidental & 15));
    return r;
}
