/* The composer's shapes and its way through a chord graph, without COM.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include "../../w32/dm/harmony.h"

#define LEN(a) (sizeof(a) / sizeof(a)[0])
enum { GROOVE, FILL, INTRO, BREAK, END, LOOPABLE = 2, LAST_SHAPE = 9 };

static unsigned seed = 1;
static unsigned rnd(void)
{
    seed = seed * 214013 + 2531011;
    return seed >> 16 & 0x7FFF;
}

/* Commands and signposts of every shape stay in order and inside the segment. */
static void check_shape(unsigned measures, unsigned shape, unsigned intro, unsigned ending)
{
    static struct harmony_command c[2 * 64 + 4];
    static struct harmony_sign s[2 * 64 + 4];
    struct harmony_plan p = { c, s, 0, 0 };
    unsigned level = 0;
    harmony_shape(&p, measures, shape, intro, ending, rnd);
    assert(p.ncommands && p.nsigns);
    assert(p.ncommands <= 2 * measures + 4 && p.nsigns <= 2 * measures + 4);
    assert(!c[0].measure && c[0].command == (intro ? INTRO : ending == measures ? END : GROOVE));
    for (unsigned i = 0; i < p.ncommands; i++) {
        assert(c[i].measure < measures && (!i || c[i].measure > c[i - 1].measure));
        assert(c[i].level >= 1 && c[i].level <= 100);
        if (c[i].command == GROOVE)
            level = c[i].level;
        else if (level)
            assert(c[i].level == level);
        assert(c[i].command != END || c[i].measure == measures - ending);
    }
    assert(!ending || c[p.ncommands - 1].command == END);
    assert(!s[0].measure);
    for (unsigned i = 0; i < p.nsigns; i++) {
        assert(s[i].chords & 0x7FFF);
        assert(!i || s[i].measure > s[i - 1].measure);
        assert(s[i].measure < measures + (shape == LOOPABLE));
    }
    if (shape == LOOPABLE)
        assert(s[p.nsigns - 1].measure == measures && s[p.nsigns - 1].chords == s[0].chords);
}

/* 0 starts, 1 and 2 follow each other in any number, 3 ends; 4 has no way out */
static const struct harmony_link links[] = {
    { 100, 1, 8, 1 }, { 1, 1, 8, 4 }, { 100, 1, 8, 2 }, { 50, 1, 8, 3 }, { 100, 1, 8, 1 }, { 50, 2, 3, 3 },
};
static const struct harmony_entry entries[] = {
    { 0x91, 0, 2, 0, HARMONY_START }, { 0x91, 2, 2, 5, 0 }, { 0x91, 4, 2, 7, 0 }, { 0x91, 6, 0, 0, HARMONY_END },
    { 0x89, 6, 0, 2, 0 },
};
static const struct harmony_graph graph = { entries, links, LEN(entries) };
static struct harmony_search work;
static struct harmony_step step[HARMONY_MAX_BEATS + 1];

static unsigned find(unsigned from, unsigned to, unsigned beats, unsigned bar, unsigned activity)
{
    return harmony_path(&work, &graph, &entries[from], &entries[to], beats, bar, activity, rnd, step);
}

static void check_path(unsigned beats, unsigned bar, unsigned activity)
{
    static const unsigned char half[] = { 0, 1, 1, 2, 2, 3, 3, 4 };
    unsigned h = bar > 1 ? bar / 2 : 1;
    unsigned lo[] = { 1, h, bar, bar * 2 }, hi[] = { half[bar], bar, bar * 2, bar * 4 };
    unsigned n = find(0, 3, beats, bar, activity);
    if (!n)
        return;
    assert(n >= 3 && n <= beats + 1);
    assert(step[0].entry == 0 && !step[0].beat && step[n - 1].entry == 3 && step[n - 1].beat == beats);
    for (unsigned i = 0; i + 1 < n; i++) {
        const struct harmony_entry *e = &entries[step[i].entry];
        const struct harmony_link *l = &links[e->first], *end = l + e->nlinks;
        unsigned d = step[i + 1].beat - step[i].beat;
        while (l < end && l->to != step[i + 1].entry)
            l++;
        assert(l < end);                        /* the graph allows it, for that long */
        assert(d >= l->min && d <= l->max && d >= lo[activity] && d <= hi[activity]);
    }
}

int main(void)
{
    for (unsigned measures = 1; measures <= 64; measures++)
        for (unsigned shape = 0; shape <= LAST_SHAPE; shape++)
            for (unsigned k = 0; k < 8; k++) {
                unsigned intro = k & 1, ending = k & 2 ? 1 + rnd() % measures : 0;
                if (intro + ending <= measures)
                    check_shape(measures, shape, intro, ending);
            }
    for (unsigned beats = 1; beats < HARMONY_MAX_BEATS; beats += beats < 40 ? 1 : 23)
        for (unsigned bar = 1; bar <= 7; bar++)
            for (unsigned activity = 0; activity < 4; activity++)
                check_path(beats, bar, activity);
    unsigned few = 0, many = 0;
    for (unsigned i = 0; i < 100; i++) {
        unsigned a = find(0, 3, 32, 4, 0), b = find(0, 3, 32, 4, 3);
        assert(a && b);
        many += a;
        few += b;
    }
    assert(many > 3 * few);
    /* there is no way */
    assert(!find(1, 3, 16, 4, 1));              /* does not start there */
    assert(!find(0, 1, 16, 4, 1));              /* does not end there */
    assert(!find(0, 3, 1, 4, 0));               /* too short for two links */
    assert(!find(0, 3, 0, 4, 0) && !find(0, 3, HARMONY_MAX_BEATS, 4, 0));
    assert(harmony_same(0x91, 14, 0x91, 2) && !harmony_same(0x91, 2, 0x89, 2) && !harmony_same(0x91, 2, 0x91, 3));
    puts("harmonytest: PASS");
    return 0;
}
