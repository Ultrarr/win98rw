/* DMIME.DLL: playing the patterns of a style, a motif or a pattern track.
 *
 * A track plays a few hundred ticks at a time. The player keeps the
 * pattern it is in and what each part of it plays, so that the pieces
 * join. It picks a pattern when one ends or a command starts, from the
 * groove level, the rhythm of the chords and the order the command asks
 * for; and a variation of a part each time the part starts over, from
 * the chord. The rules are SE's as docs/directx/dmusic.md describes them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pattern.h"
#include "pitch.h"

#define LEVEL_DEFAULT 62                /* the groove level without a command track */

struct vary {                           /* what a part reference plays */
    MUSIC_TIME since;                   /* when it chose, -1: not yet */
    u32 used;                           /* variations already played (random row) */
    signed char now;                    /* the variation, -1: none */
    u8 started;
};

struct player {
    struct score *score;
    const struct pattern *only;
    const struct pattern *pat;          /* NULL: silent until end */
    MUSIC_TIME start, end;
    MUSIC_TIME cmd_end;                 /* the next command */
    struct vary *v;
    u8 *used;                           /* patterns already played (random row) */
    u8 started, fresh;                  /* a pattern was picked for this command; the command is new */
};

/* The sequence of the C library's rand(), from the same start in every
 * process, as SE's choices are. */
u32 dm_rand(void)
{
    static LONG seed = 1;
    seed = seed * 214013 + 2531011;
    return (u32)seed >> 16 & 0x7FFF;
}

struct player *player_new(void) { return mem_alloc(sizeof(struct player)); }
static void forget(struct player *pl)
{
    score_drop(pl->score);
    mem_free(pl->v);
    mem_free(pl->used);
    memset(pl, 0, sizeof *pl);
}
void player_free(struct player *pl)
{
    if (pl)
        forget(pl);
    mem_free(pl);
}

/* ------------------------------------------------------------ what is in force */

/* a parameter at a segment time: of the segment itself, or of what the
 * performance plays then */
static HRESULT param(const struct playing *c, REFGUID g, MUSIC_TIME mt, MUSIC_TIME *next, void *v)
{
    MUSIC_TIME n = 0;
    HRESULT hr = DMUS_E_TRACK_NOT_FOUND;
    if (c->from_perf)
        hr = IDirectMusicPerformance_GetParam(c->out.p, g, c->out.group, DMUS_SEG_ANYTRACK, mt + c->offset, &n, v);
    else if (c->seg)
        hr = IDirectMusicSegment_GetParam(c->seg, g, c->out.group, DMUS_SEG_ANYTRACK, mt, &n, v);
    if (next)
        *next = SUCCEEDED(hr) && n > 0 ? mt + n : MT_MAX;
    return hr;
}

static const DMUS_CHORD_KEY *chord_at(struct playing *c, MUSIC_TIME mt)
{
    if (mt >= c->key_from && mt < c->key_to)
        return &c->key;
    c->key_from = mt;
    if (FAILED(param(c, &GUID_ChordParam, mt, &c->key_to, &c->key))) {
        /* no chords: C major, an octave up */
        memset(&c->key, 0, sizeof c->key);
        c->key.bKey = 12;
        c->key.dwScale = 0xAB5AB5;
        c->key.bSubChordCount = 1;
        c->key.SubChordList[0] = (DMUS_SUBCHORD){ 0x91, 0xAB5AB5, 0xFFFFFF, 0xFFFFFFFF, 12, 0 };
    }
    return &c->key;
}

const DMUS_SUBCHORD *chord_level(const DMUS_CHORD_KEY *k, unsigned level)
{
    for (u32 i = 0; i < k->bSubChordCount && i < DMUS_MAXSUBCHORD; i++)
        if (level < 32 && k->SubChordList[i].dwLevels >> level & 1)
            return &k->SubChordList[i];
    return &k->SubChordList[0];
}
struct pitch_chord chord_pitch(const DMUS_CHORD_KEY *k, unsigned level)
{
    const DMUS_SUBCHORD *s = chord_level(k, level);
    struct pitch_chord p = { 0, 0, 0, 0, k->bKey };
    if (k->bSubChordCount)
        p = (struct pitch_chord){ s->dwChordPattern, s->dwScalePattern, s->bChordRoot, s->bScaleRoot, k->bKey };
    return p;
}

/* ------------------------------------------------------------ choosing */

/* the ways to choose the next pattern (DMUS_PATTERNT_TYPES); variations
 * have the same but for REPEAT */
enum { ORDER_RANDOM, ORDER_REPEAT, ORDER_NEXT, ORDER_START, ORDER_OTHER, ORDER_ROW };

/* one at random of the n that ok allows and not (NULL: nothing) does not */
static int draw(const u8 *ok, const u8 *not, int except, int n)
{
    u32 count = 0;
    for (int i = 0; i < n; i++)
        count += ok[i] && !(not && not[i]) && i != except;
    if (!count)
        return -1;
    u32 k = dm_rand() % count;
    for (int i = 0; i < n; i++)
        if (ok[i] && !(not && not[i]) && i != except && !k--)
            return i;
    return -1;
}
/* last: the one before, -1: none; apart: a new row does not start with it */
static int pick(const u8 *ok, int n, int order, int last, u8 *used, int apart)
{
    int i;
    switch (order) {
    case ORDER_REPEAT:
        if (last >= 0 && ok[last])
            return last;
        break;
    case ORDER_START:
        if (last < 0)
            break;
        /* fallthrough */
    case ORDER_NEXT:
        for (i = 1; i <= n; i++)
            if (ok[(last + i) % n])
                return (last + i) % n;
        return -1;
    case ORDER_OTHER:
        if ((i = draw(ok, NULL, last, n)) >= 0)
            return i;
        break;
    case ORDER_ROW:
        if ((i = draw(ok, used, -1, n)) < 0) {
            memset(used, 0, (u32)n);
            i = apart ? draw(ok, NULL, last, n) : -1;
            if (i < 0)
                i = draw(ok, NULL, -1, n);
        }
        if (i >= 0)
            used[i] = 1;
        return i;
    }
    return draw(ok, NULL, -1, n);
}

static u32 bits(u32 v)
{
    u32 n = 0;
    for (; v; v &= v - 1)
        n++;
    return n;
}

/* ------------------------------------------------------------ patterns */

u32 emb_of(BYTE command)
{
    switch (command) {
    case DMUS_COMMANDT_FILL:
        return DMUS_EMBELLISHT_FILL;
    case DMUS_COMMANDT_INTRO:
        return DMUS_EMBELLISHT_INTRO;
    case DMUS_COMMANDT_BREAK:
        return DMUS_EMBELLISHT_BREAK;
    case DMUS_COMMANDT_END:
        return DMUS_EMBELLISHT_END;
    }
    return DMUS_EMBELLISHT_NORMAL;
}

int groove_level(IDirectMusicPerformance *p, int level)
{
    char master = 0;
    if (p->lpVtbl->GetGlobalParam)
        IDirectMusicPerformance_GetGlobalParam(p, &GUID_PerfMasterGrooveLevel, &master, 1);
    level += master;
    return level < 1 ? 1 : level > 100 ? 100 : level;
}

static DMUS_COMMAND_PARAM_2 command_at(const struct playing *c, MUSIC_TIME mt, MUSIC_TIME *next)
{
    DMUS_COMMAND_PARAM_2 cmd;
    if (FAILED(param(c, &GUID_CommandParam2, mt, next, &cmd)))
        cmd = (DMUS_COMMAND_PARAM_2){ 0, DMUS_COMMANDT_GROOVE, LEVEL_DEFAULT, 0, 0 };
    return cmd;
}

/* how well a pattern takes the chords from at on: 0 not (a chord falls on
 * a beat it does not allow), else less for each beat it allows for nothing */
static u32 rhythm_fit(const struct playing *c, const struct pattern *p, MUSIC_TIME at)
{
    u32 fit = 0x10000;
    for (u32 i = 0; i < p->h.wNbrMeasures; i++) {
        DMUS_RHYTHM_PARAM r = { { 0, p->h.timeSig.bBeatsPerMeasure, p->h.timeSig.bBeat, p->h.timeSig.wGridsPerBeat }, 0 };
        if (FAILED(param(c, &GUID_RhythmParam, at + (MUSIC_TIME)i * p->measure, NULL, &r)))
            return fit;
        if (r.dwRhythmPattern & ~p->rhythm[i])
            return 0;
        fit -= bits(p->rhythm[i] & ~r.dwRhythmPattern);
    }
    return fit;
}

/* Marks in ok the patterns that may start at at. They have the kind and
 * the groove level (within range / 2 of it), and lead to the level in
 * force after them; without such, less is asked. Of those the chords'
 * rhythm allows the longest and closest, when it allows any. */
static void candidates(const struct player *pl, const struct playing *c, MUSIC_TIME at, u32 emb, int level, int range,
                       u8 *ok)
{
    const struct score *s = pl->score;
    int lo = level - range / 2, hi = level + range / 2, any = 0, dest = 0;
    u32 i = 0;
    enum { LEVEL = 1, DEST = 2, KIND = 4 };
    lo = lo < 1 ? 1 : lo;
    hi = hi > 100 ? 100 : hi;
    for (const struct pattern *p = s->patterns; p; p = p->next, i++) {
        ok[i] = 0;
        if (p->h.wEmbellishment != emb)
            continue;
        ok[i] = KIND;
        if (p->h.bGrooveTop < lo || p->h.bGrooveBottom > hi)
            continue;
        ok[i] |= LEVEL;
        any = 1;
        int to = groove_level(c->out.p, command_at(c, at + p->length, NULL).bGrooveLevel);
        if (to >= p->h.bDestGrooveBottom && to <= p->h.bDestGrooveTop) {
            ok[i] |= DEST;
            dest = 1;
        }
    }
    u8 want = dest ? DEST : any ? LEVEL : emb ? 0 : KIND;
    MUSIC_TIME len = 0, left = MT_MAX;
    u32 best = 0;
    DMUS_RHYTHM_PARAM r = { { 0, 4, 4, 4 }, 0 };
    int chords = SUCCEEDED(param(c, &GUID_RhythmParam, at, NULL, &r));
    if (c->seg && SUCCEEDED(IDirectMusicSegment_GetLength(c->seg, &left)))
        left -= at;
    i = 0;
    for (const struct pattern *p = s->patterns; p; p = p->next, i++) {
        ok[i] = (ok[i] & want) != 0;
        if (!ok[i] || !chords || p->length > left)
            continue;
        u32 fit = rhythm_fit(c, p, at);
        if (fit && (p->length > len || (p->length == len && fit > best))) {
            len = p->length;
            best = fit;
        }
    }
    i = 0;
    if (best)
        for (const struct pattern *p = s->patterns; p; p = p->next, i++)
            if (ok[i])
                ok[i] = p->length == len && rhythm_fit(c, p, at) == best;
}

static int find(const u8 *ok, u32 n)
{
    for (u32 i = 0; i < n; i++)
        if (ok[i])
            return 1;
    return 0;
}

/* the pattern that starts at at */
static const struct pattern *choose(struct player *pl, struct playing *c, MUSIC_TIME at)
{
    if (pl->only)
        return pl->only;
    u32 n = pl->score->npatterns;
    u8 *ok = pl->used + n;
    int last = -1;
    DMUS_COMMAND_PARAM_2 cmd = command_at(c, at, &pl->cmd_end);
    if (pl->fresh) {                    /* a command starts its order anew */
        pl->started = 0;
        memset(pl->used, 0, n);
    }
    if (!cmd.bCommand && !cmd.bGrooveLevel && pl->pat)
        return pl->pat;
    int level = groove_level(c->out.p, cmd.bGrooveLevel);
    u32 emb = emb_of(cmd.bCommand);
    if (emb && pl->fresh) {             /* a fill and its like are played once */
        candidates(pl, c, at, emb, level, cmd.bGrooveRange, ok);
        if (!find(ok, n))
            emb = 0;
    } else
        emb = 0;
    if (!emb)
        candidates(pl, c, at, 0, level, cmd.bGrooveRange, ok);
    if (pl->started) {
        last = 0;
        for (const struct pattern *p = pl->score->patterns; p && p != pl->pat; p = p->next)
            last++;
    }
    int i = pick(ok, (int)n, cmd.bRepeatMode, last, pl->used, 1);
    pl->started = !emb;
    const struct pattern *p = pl->score->patterns;
    while (i > 0) {
        p = p->next;
        i--;
    }
    return i ? NULL : p;
}

static void next_pattern(struct player *pl, struct playing *c, MUSIC_TIME at, MUSIC_TIME last)
{
    const struct pattern *was = pl->pat;
    pl->pat = choose(pl, c, at);
    pl->fresh = 0;
    pl->start = at;
    MUSIC_TIME len = pl->pat ? pl->pat->length : MT_MAX;
    pl->end = len < last - at ? at + len : last;
    if (pl->end >= pl->cmd_end && !pl->only) {
        pl->end = pl->cmd_end;
        pl->fresh = 1;
    }
    for (u32 i = 0; i < pl->score->max_refs; i++) {
        if (pl->pat != was)
            pl->v[i] = (struct vary){ -1, 0, -1, 0 };
        pl->v[i].since = -1;
    }
}

/* Puts the player where it is at from, as if it had played from the
 * start of the style or, later, of the command in force. */
static int locate(struct player *pl, struct playing *c, struct score *s, const struct pattern *only, MUSIC_TIME first,
                  MUSIC_TIME last, MUSIC_TIME from)
{
    if (pl->score != s) {
        forget(pl);
        pl->v = mem_alloc(s->max_refs * sizeof *pl->v + 1);
        pl->used = mem_alloc(s->npatterns * 2 + 1);
        if (!pl->v || !pl->used) {
            forget(pl);
            return 0;
        }
        pl->score = score_ref(s);
    }
    pl->only = only;
    pl->pat = NULL;
    pl->started = 0;
    pl->fresh = 1;
    pl->cmd_end = MT_MAX;
    if (!only) {
        DMUS_COMMAND_PARAM_2 cmd = command_at(c, from, NULL);
        if (from + cmd.mtTime > first && cmd.mtTime < 0)
            first = from + cmd.mtTime;
    } else if (from - first >= only->length)
        first = from - (from - first) % only->length;
    do {
        next_pattern(pl, c, first, last);
        first = pl->end;
    } while (first <= from && first < last);
    return 1;
}

/* ------------------------------------------------------------ variations */

/* the variations of a part that go with the chord at at: all that are
 * set (any) when none does */
static u32 allowed(struct playing *c, const struct part *part, MUSIC_TIME at, int *any)
{
    u32 all = 0, fit = 0, want = 0;
    for (u32 i = 0; i < 32; i++) {
        DWORD v = part->h.dwVariationChoices[i];
        if (!(v & (DMUS_VARIATIONF_MAJOR | DMUS_VARIATIONF_MINOR | DMUS_VARIATIONF_OTHER)))
            continue;
        all |= 1u << i;
        if (!(v & DMUS_VARIATIONF_DMUS_MODE)) {
            if ((v & 0xFFFF) == 0xFFFF) /* the format before DirectMusic: any chord */
                fit |= 1u << i;
            continue;
        }
        if (!want) {
            const DMUS_CHORD_KEY *k = chord_at(c, at);
            u32 scale = k->dwScale & 0xFFF, key = k->bKey, root = 0, third = 0, notes = 0, degree;
            MUSIC_TIME next = c->key_to;
            if (k->bSubChordCount) {
                root = k->SubChordList[0].bChordRoot;
                third = k->SubChordList[0].dwChordPattern;      /* of its lower octave */
            }
            for (u32 j = 0; j < k->bSubChordCount && j < DMUS_MAXSUBCHORD; j++) {
                u32 p = k->SubChordList[j].dwChordPattern;
                p = ((p | p >> 12) & 0xFFF) << k->SubChordList[j].bChordRoot % 12;
                notes |= (p | p >> 12) & 0xFFF;
            }
            root = (root + 132 - key % 12) % 12;
            if (!scale)
                scale = 0xAB5;
            degree = bits(scale & ((1u << root) - 1));
            want = scale >> root & 1 ? DMUS_VARIATIONF_ROOT_SCALE : DMUS_VARIATIONF_ROOT_FLAT;
            if (degree >= bits(scale) || degree > 6)
                degree = 0;
            want |= 1u << (degree + ((third & 0x91) == 0x91 ? 0 : (third & 0x89) == 0x89 ? 7 : 14));
            want |= bits(notes) < 4 ? DMUS_VARIATIONF_TYPE_TRIAD
                                    : bits(notes) == 4 ? DMUS_VARIATIONF_TYPE_6AND7 : DMUS_VARIATIONF_TYPE_COMPLEX;
            if (next != MT_MAX) {
                k = chord_at(c, next);
                root = ((k->bSubChordCount ? k->SubChordList[0].bChordRoot : 0) + 132u - key % 12) % 12;
            }
            want |= !root ? DMUS_VARIATIONF_DEST_TO1 : root == 7 ? DMUS_VARIATIONF_DEST_TO5 : DMUS_VARIATIONF_DEST_OTHER;
        }
        if ((v & want) == want)
            fit |= 1u << i;
    }
    *any = !fit;
    return fit ? fit : all;
}

static void choose_variation(struct player *pl, struct playing *c, const struct part_ref *r, u32 i, MUSIC_TIME at)
{
    static const u8 order[] = { ORDER_NEXT, ORDER_RANDOM, ORDER_START, ORDER_OTHER, ORDER_ROW };
    struct vary *v = &pl->v[i];
    if (r->lead != i) {
        v->now = pl->v[r->lead].now;
        return;
    }
    u8 ok[32], used[32];
    int any;
    u32 mask = allowed(c, r->part, at, &any);
    if (any && v->now < 0)
        v->now = 0;                     /* as if the first had played, as SE has it */
    for (u32 k = 0; k < 32; k++) {
        ok[k] = mask >> k & 1;
        used[k] = v->used >> k & 1;
    }
    v->now = (signed char)pick(ok, 32, r->mode < sizeof order ? order[r->mode] : ORDER_NEXT, v->now, used, 0);
    v->used = 0;
    for (u32 k = 0; k < 32; k++)
        v->used |= (u32)used[k] << k;
}

/* does the part change its variation at a marker at local time t? */
static int marker(struct playing *c, const struct part *part, u32 variation, MUSIC_TIME base, MUSIC_TIME t)
{
    const DMUS_IO_STYLEMARKER *m = part->marks.p;
    if (!(part->h.dwFlags & DMUS_PARTF_USE_MARKERS))
        return 0;
    for (u32 i = 0; i < part->marks.n; i++) {
        const WORD both = DMUS_MARKERF_START | DMUS_MARKERF_STOP;
        if (grid_time(part, m[i].mtGridStart) != t || !(m[i].dwVariation & variation) ||
            (m[i].wMarkerFlags & both) != both)
            continue;
        if (!(part->h.dwFlags & DMUS_PARTF_ALIGN_CHORDS) && !(m[i].wMarkerFlags & DMUS_MARKERF_CHORD_ALIGN))
            return 1;
        chord_at(c, base + t - 1);
        return c->key_to == base + t;
    }
    return 0;
}

/* ------------------------------------------------------------ messages */

/* a random offset within a range as files store it (StoredRangeToActualRange) */
static int random_in(BYTE stored)
{
    int r = stored <= 190 ? stored : stored <= 212 ? (stored - 190) * 5 + 190
            : stored <= 232 ? (stored - 212) * 10 + 300 : (stored - 232) * 50 + 500;
    return r ? (int)(dm_rand() % (u32)r) - r / 2 : 0;
}

/* the channel a mute track gives, 0: the channel is silent */
static int channel(const struct playing *c, MUSIC_TIME mt, DWORD *pch)
{
    DMUS_MUTE_PARAM m = { *pch, *pch, FALSE };
    if (SUCCEEDED(param(c, &GUID_MuteParam, mt, NULL, &m)) && !m.fMute)
        *pch = m.dwPChannelMap;
    return !m.fMute;
}

static BYTE mode_of(const struct part *part, const DMUS_IO_STYLENOTE *n)
{
    return n->bPlayModeFlags == DMUS_PLAYMODE_NONE ? part->h.bPlayModeFlags : n->bPlayModeFlags;
}
static int pitch(struct playing *c, const struct part_ref *r, const DMUS_IO_STYLENOTE *n, MUSIC_TIME at)
{
    struct pitch_chord p = chord_pitch(chord_at(c, at), r->level);
    int midi;
    return pitch_to_midi(&p, mode_of(r->part, n), n->wMusicValue, &midi) <= PITCH_DOWN ? midi : -1;
}

/* How far a note moves so that it, and those it is inverted with, are
 * between the lowest and the highest note of the part: whole octaves. The
 * lowest counts more. */
static int inversion(struct playing *c, const struct part_ref *r, u32 i, u32 variation, MUSIC_TIME at)
{
    const DMUS_IO_STYLENOTE *all = r->part->notes.p, *n = &all[i];
    int lower = r->part->h.bInvertLower, low = 128, high = 0, shift = 0;
    if ((!lower && r->part->h.bInvertUpper == 127) || mode_of(r->part, n) == DMUS_PLAYMODE_FIXED ||
        !chord_level(chord_at(c, at), r->level)->dwInversionPoints)
        return 0;
    while (i && all[i - 1].mtGridStart == n->mtGridStart)
        i--;
    for (; i < r->part->notes.n && all[i].mtGridStart == n->mtGridStart; i++) {
        if (!(all[i].dwVariation & variation) ||
            (&all[i] != n && (!n->bInversionID || all[i].bInversionID != n->bInversionID)))
            continue;
        int midi = pitch(c, r, &all[i], at);
        if (midi >= 0 && midi < low)
            low = midi;
        if (midi > high)
            high = midi;
    }
    while (low + shift < lower)
        shift += 12;
    while (high + shift > r->part->h.bInvertUpper && low + shift - 12 >= lower)
        shift -= 12;
    return shift;
}

struct place {                          /* where in a part an event is */
    WORD measure;
    BYTE beat, grid;
};
static struct place place(const struct part *p, MUSIC_TIME grid)
{
    u32 beat = (u32)grid / p->h.timeSig.wGridsPerBeat;
    return (struct place){ (WORD)(beat / p->h.timeSig.bBeatsPerMeasure), (BYTE)(beat % p->h.timeSig.bBeatsPerMeasure),
                           (BYTE)((u32)grid % p->h.timeSig.wGridsPerBeat) };
}

/* the first item of a list at or after a time of the part */
static u32 first_item(const struct part *p, const struct list *l, u32 sz, MUSIC_TIME t)
{
    u32 lo = 0, hi = l->n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (grid_time(p, *(const MUSIC_TIME *)((const u8 *)l->p + mid * sz)) < t)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void send_note(struct playing *c, const struct part_ref *r, u32 i, u32 variation, MUSIC_TIME at)
{
    const DMUS_IO_STYLENOTE *n = (const DMUS_IO_STYLENOTE *)r->part->notes.p + i;
    MUSIC_TIME mt = at + n->nTimeOffset;
    DWORD pch = r->pch;
    if (!channel(c, at, &pch))
        return;
    /* the chord is that of the note's place, without its offset; a note
     * the chord does not have is sent as 0, as SE does */
    int midi = pitch(c, r, n, at), shift = midi < 0 ? 0 : inversion(c, r, i, variation, at);
    if (midi < 0)
        midi = 0;
    if (midi + shift < 0 || midi + shift > 127)
        shift = 0;
    DMUS_NOTE_PMSG *m = pmsg_new(&c->out, sizeof *m);
    if (!m)
        return;
    struct place w = place(r->part, n->mtGridStart);
    mt += random_in(n->bTimeRange);
    m->mtDuration = n->mtDuration + random_in(n->bDurRange);
    if (m->mtDuration < 1)
        m->mtDuration = 1;
    int vel = n->bVelocity + random_in(n->bVelRange);
    m->bVelocity = (BYTE)(vel < 1 ? 1 : vel > 127 ? 127 : vel);
    m->wMusicValue = n->wMusicValue;
    m->wMeasure = w.measure;
    m->bBeat = w.beat;
    m->bGrid = w.grid;
    m->nOffset = n->nTimeOffset;
    m->bFlags = DMUS_NOTEF_NOTEON | n->bNoteFlags;
    m->bTimeRange = n->bTimeRange;
    m->bDurRange = n->bDurRange;
    m->bVelRange = n->bVelRange;
    m->bPlayModeFlags = mode_of(r->part, n);
    m->bSubChordLevel = r->level;
    m->bMidiValue = (BYTE)(midi + shift);
    m->cTranspose = (char)shift;
    track_send(&c->out, (DMUS_PMSG *)m, mt + c->offset, pch, DMUS_PMSGT_NOTE);
}

static void send_curve(struct playing *c, const struct part_ref *r, const DMUS_IO_STYLECURVE *v, MUSIC_TIME at)
{
    MUSIC_TIME mt = at + v->nTimeOffset;
    DWORD pch = r->pch;
    DMUS_CURVE_PMSG *m;
    if (!channel(c, at, &pch) || !(m = pmsg_new(&c->out, sizeof *m)))
        return;
    struct place w = place(r->part, v->mtGridStart);
    m->mtDuration = v->mtDuration;
    m->mtResetDuration = v->mtResetDuration;
    m->nStartValue = v->nStartValue;
    m->nEndValue = v->nEndValue;
    m->nResetValue = v->nResetValue;
    m->wMeasure = w.measure;
    m->bBeat = w.beat;
    m->bGrid = w.grid;
    m->nOffset = v->nTimeOffset;
    m->bType = v->bEventType;
    m->bCurveShape = v->bCurveShape;
    m->bCCData = v->bCCData;
    m->bFlags = v->bFlags;
    m->wParamType = v->wParamType;
    m->wMergeIndex = v->wMergeIndex;
    track_send(&c->out, (DMUS_PMSG *)m, mt + c->offset, pch, DMUS_PMSGT_CURVE);
}

/* ------------------------------------------------------------ playing */

/* [from, to) of the pattern the player is in, in pieces that end where a
 * part starts over or may change its variation */
static void play_pattern(struct player *pl, struct playing *c, MUSIC_TIME from, MUSIC_TIME to)
{
    const struct part_ref *r;
    while (from < to) {
        MUSIC_TIME end = to;
        u32 i = 0;
        for (r = pl->pat->refs; r; r = r->next, i++) {
            const struct part *p = r->part;
            MUSIC_TIME base = from - (from - pl->start) % p->length;
            struct vary *v = &pl->v[i];
            if (v->since != base ||
                (from > base && v->now >= 0 && marker(c, p, 1u << v->now, base, from - base))) {
                v->since = base;
                choose_variation(pl, c, r, i, from);
            }
            if (p->length < end - base)
                end = base + p->length;
            const DMUS_IO_STYLEMARKER *m = p->marks.p;
            if (p->h.dwFlags & DMUS_PARTF_USE_MARKERS)
                for (u32 k = 0; k < p->marks.n; k++) {
                    MUSIC_TIME t = grid_time(p, m[k].mtGridStart);
                    if (t > from - base && t < end - base)
                        end = base + t;
                }
        }
        i = 0;
        for (r = pl->pat->refs; r; r = r->next, i++) {
            const struct part *p = r->part;
            MUSIC_TIME base = pl->v[i].since;
            if (pl->v[i].now < 0)
                continue;
            u32 variation = 1u << pl->v[i].now;
            const DMUS_IO_STYLENOTE *n = p->notes.p;
            for (u32 k = first_item(p, &p->notes, sizeof *n, from - base);
                 k < p->notes.n && grid_time(p, n[k].mtGridStart) < end - base; k++)
                if (n[k].dwVariation & variation)
                    send_note(c, r, k, variation, base + grid_time(p, n[k].mtGridStart));
            const DMUS_IO_STYLECURVE *v = p->curves.p;
            for (u32 k = first_item(p, &p->curves, sizeof *v, from - base);
                 k < p->curves.n && grid_time(p, v[k].mtGridStart) < end - base; k++)
                if (v[k].dwVariation & variation)
                    send_curve(c, r, &v[k], base + grid_time(p, v[k].mtGridStart));
        }
        from = end;
    }
}

void player_play(struct player *pl, struct playing *c, struct score *s, const struct pattern *only, MUSIC_TIME first,
                 MUSIC_TIME last, MUSIC_TIME from, MUSIC_TIME to, int restart)
{
    if (!s->npatterns || from < first)
        return;
    if ((restart || pl->score != s || pl->end < from) && !locate(pl, c, s, only, first, last, from))
        return;
    while (from < to) {
        if (from >= pl->end)
            next_pattern(pl, c, from, last);
        MUSIC_TIME end = pl->end < to ? pl->end : to;
        if (end <= from)
            break;
        if (pl->pat)
            play_pattern(pl, c, from, end);
        from = end;
    }
}
