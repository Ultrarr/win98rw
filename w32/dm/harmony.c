/* DMIME.DLL: shapes and chord progressions for the composer.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "harmony.h"

enum { GROOVE, FILL, INTRO, BREAK, END };       /* DMUS_COMMANDT_ */
enum { ROOT = 0x100, CADENCE = 0x8000 };        /* DMUS_SIGNPOSTF_ */
enum { FALLING, LEVEL, LOOPABLE, LOUD, QUIET, PEAKING, RANDOM, RISING, SONG };
#define MIDDLE 2                                /* of the levels */
static const unsigned char levels[] = { 12, 37, 62, 87 };

static unsigned half(unsigned n) { return (n + 1) / 2; }

/* ------------------------------------------------------------ shapes */

/* the groove levels a shape goes through in so many measures */
static unsigned zones(unsigned char *z, unsigned shape, unsigned measures, harmony_rand rnd)
{
    static const unsigned char peak[] = { 0, 1, 2, 3, 2, 1 }, song[] = { 1, 3, 2, 3 };
    unsigned n = measures <= 4 ? 1 : measures <= 8 ? 2 : measures <= 24 ? 3 : 4, i;
    switch (shape) {
    case FALLING:
        n = n > 3 ? 3 : n;
        for (i = 0; i < n; i++)
            z[i] = 3 - i;
        return n;
    case RISING:
        for (i = 0; i < n; i++)
            z[i] = (n > 3 ? 0 : 1) + i;
        return n;
    case PEAKING:
        if (n <= 2) {
            z[0] = MIDDLE + (n == 1 ? rnd() & 1 : 0);
            return 1;
        }
        n = n == 3 ? 4 : 6;
        memcpy(z, n == 4 ? peak + 1 : peak, n);
        return n;
    case SONG:
        if (n < 4) {
            z[0] = MIDDLE;
            return 1;
        }
        memcpy(z, song, sizeof song);
        return sizeof song;
    case QUIET:
        z[0] = 0;
        z[1] = 1;
        z[2] = rnd() & 1;
        z[3] = 1;
        return n;
    case RANDOM:
        for (i = 0; i < n * 2 - 1; i++)
            do
                z[i] = rnd() % 4;
            while (i && z[i] == z[i - 1]);
        return i;
    case LOUD:
        z[0] = z[2] = z[3] = 3;
        z[1] = rnd() & 1 ? 2 : 3;
        return n;
    default:                                    /* level and loopable */
        z[0] = z[2] = MIDDLE;
        z[1] = MIDDLE + (rnd() & 1);
        return n < 3 ? 1 : 3;
    }
}

/* mostly the tonic, now and then with a cadence before it */
static unsigned sign_chords(harmony_rand rnd)
{
    static const unsigned char letter[] = { 1, 1, 1, 4, 4, 2, 0x10 };
    unsigned r = rnd() % 16, c = r < sizeof letter ? letter[r] : ROOT;
    return rnd() % 5 < 2 ? c | CADENCE : c;
}

static void command(struct harmony_plan *p, unsigned measure, unsigned c, unsigned level)
{
    p->commands[p->ncommands++] = (struct harmony_command){ measure, c, level };
}
static void sign(struct harmony_plan *p, unsigned measure, unsigned chords)
{
    p->signs[p->nsigns++] = (struct harmony_sign){ measure, chords };
}

void harmony_shape(struct harmony_plan *p, unsigned measures, unsigned shape, unsigned intro, unsigned ending,
                   harmony_rand rnd)
{
    unsigned char z[8];
    unsigned body = measures - intro - ending, at = intro, n, level = levels[MIDDLE];
    p->ncommands = p->nsigns = 0;
    sign(p, 0, measures == 1 ? ROOT : sign_chords(rnd) & ~CADENCE);
    if (intro)
        command(p, 0, INTRO, level);
    if (measures == 1)
        z[0] = MIDDLE, n = 1;
    else
        n = zones(z, shape, body, rnd);
    if (n > body)
        n = body;
    for (unsigned i = 0; i < n; i++) {
        /* whole phrases of four measures when there are enough */
        unsigned end = intro + body * (i + 1) / n, next = levels[z[i + 1 < n ? i + 1 : i]];
        if (i + 1 < n && body >= n * 4)
            end = intro + (body * (i + 1) / n + 2) / 4 * 4;
        if (i + 1 == n)
            end = intro + body;
        if (!i || levels[z[i]] != level) {
            level = levels[z[i]];
            command(p, at, GROOVE, level);
        }
        for (unsigned m = at; m < end; m += 4)
            if (m > intro)                      /* the intro's chord goes on */
                sign(p, m, sign_chords(rnd));
        /* the last measure before the level changes may lead over */
        if (next != level && end - at > 1 && rnd() & 1)
            command(p, end - 1, next > level || rnd() & 1 ? FILL : BREAK, level);
        at = end;
    }
    if (ending) {
        command(p, at, END, level);
        if (at && ending > 1)
            sign(p, at, ROOT | CADENCE);
    }
    if (shape == LOOPABLE)                      /* on to where it starts */
        sign(p, measures, p->signs[0].chords);
    else if (!ending && p->signs[p->nsigns - 1].measure < measures - 1)
        sign(p, measures - 1, ROOT);
}

/* ------------------------------------------------------------ the chord graph */

int harmony_same(unsigned pattern_a, unsigned root_a, unsigned pattern_b, unsigned root_b)
{
    return pattern_a == pattern_b && root_a % 12 == root_b % 12;
}

static int on_the_beat(const struct harmony_search *s, unsigned beat)
{
    beat %= s->bar;
    return !beat || beat == half(s->bar);
}

static unsigned walk(struct harmony_search *s, unsigned at, unsigned beat, unsigned n)
{
    const struct harmony_entry *e = &s->g->entries[at];
    unsigned tried = 0, *dead = &s->dead[beat][at >> 5 & 7];
    s->out[n] = (struct harmony_step){ at, beat };
    if (at < 256 && *dead >> (at & 31) & 1)
        return 0;
    if (!s->budget)
        return 0;
    s->budget--;
    /* the links in a random order that prefers the heavy ones */
    for (unsigned left = e->nlinks > 32 ? 32 : e->nlinks; left; left--) {
        unsigned sum = 0, i, pick;
        for (i = 0; i < e->nlinks && i < 32; i++)
            if (!(tried >> i & 1))
                sum += s->g->links[e->first + i].weight + 1;
        pick = (s->rnd() << 15 | s->rnd()) % sum;
        for (i = 0;; i++) {
            if (tried >> i & 1)
                continue;
            unsigned w = s->g->links[e->first + i].weight + 1;
            if (pick < w)
                break;
            pick -= w;
        }
        tried |= 1u << i;
        const struct harmony_link *l = &s->g->links[e->first + i];
        const struct harmony_entry *next = &s->g->entries[l->to];
        unsigned lo = l->min > s->lo ? l->min : s->lo, hi = l->max < s->hi ? l->max : s->hi, rest = s->beats - beat;
        if (!lo)
            lo = 1;
        if (hi > rest)
            hi = rest;
        if (lo > hi)
            continue;
        if (rest <= hi && next->flags & HARMONY_END &&
            harmony_same(next->pattern, next->root, s->to->pattern, s->to->root)) {
            s->out[n + 1] = (struct harmony_step){ l->to, s->beats };
            return n + 2;
        }
        /* changes in the middle of a measure or at its start first */
        unsigned count = hi - lo + 1, from = s->rnd() % count;
        for (int off = 0; off < 2; off++)
            for (unsigned k = 0; k < count; k++) {
                unsigned d = lo + (from + k) % count;
                if (d == rest || on_the_beat(s, beat + d) == off)
                    continue;
                unsigned r = walk(s, l->to, beat + d, n + 1);
                if (r)
                    return r;
            }
    }
    if (s->budget && at < 256)
        *dead |= 1u << (at & 31);
    return 0;
}

unsigned harmony_path(struct harmony_search *s, const struct harmony_graph *g, const struct harmony_entry *from,
                      const struct harmony_entry *to, unsigned beats, unsigned bar, unsigned activity, harmony_rand rnd, struct harmony_step *out)
{
    if (!beats || !bar || beats >= HARMONY_MAX_BEATS || !g->nentries)
        return 0;
    unsigned h = bar / 2 ? bar / 2 : 1;
    memset(s, 0, sizeof *s);
    s->g = g;
    s->to = to;
    s->beats = beats;
    s->bar = bar;
    s->lo = activity == 0 ? 1 : activity == 1 ? h : activity == 2 ? bar : bar * 2;
    s->hi = activity == 0 ? half(bar) : activity == 1 ? bar : activity == 2 ? bar * 2 : bar * 4;
    if (s->lo > beats)
        s->lo = beats;
    s->rnd = rnd;
    s->out = out;
    s->budget = 20000;
    for (unsigned i = g->nentries; i--;) {      /* the last in the file first, as SE */
        const struct harmony_entry *e = &g->entries[i];
        unsigned n;
        if (e->flags & HARMONY_START && harmony_same(e->pattern, e->root, from->pattern, from->root) &&
            (n = walk(s, i, 0, 0)))
            return n;
    }
    return 0;
}
