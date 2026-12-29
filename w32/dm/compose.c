/* DMIME.DLL: the composer (CLSID_DirectMusicComposer): segments from a
 * style, a chord map and a template or a shape, transitions between
 * segments. What it decides about chords is in harmony.c. The rules were
 * found by watching Windows 98 SE, see docs/directx/dmusic.md, "The composer".
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "track.h"
#include "chordmap.h"

struct composer {
    IDirectMusicComposer iface;
    LONG ref;
};
static const struct com_if co_ifs[] = {
    { &IID_IDirectMusicComposer, 0 }, { &IID_IDirectMusicComposer8, 0 }, { NULL, 0 },
};
static void co_end(struct composer *c) {}
COM_OBJECT(co, IDirectMusicComposer, struct composer)

/* rand() of the C library, on its own: what is composed does not change
 * how the style then plays */
static unsigned rnd(void)
{
    static LONG seed = 1;
    seed = seed * 214013 + 2531011;
    return (u32)seed >> 16 & 0x7FFF;
}

/* ------------------------------------------------------------ putting a segment together */

struct maker {
    IDirectMusicSegment *s;
    HRESULT hr;
};

static struct maker maker_new(MUSIC_TIME length)
{
    struct maker m = { NULL, S_OK };
    m.hr = seg_create(&IID_IDirectMusicSegment, (void **)&m.s);
    if (SUCCEEDED(m.hr))
        IDirectMusicSegment_SetLength(m.s, length);
    return m;
}
static HRESULT maker_done(struct maker *m, IDirectMusicSegment **out)
{
    if (FAILED(m->hr)) {
        com_drop(m->s);
        return m->hr;
    }
    seg_bands_first(seg_from(m->s));
    *out = m->s;
    return S_OK;
}
static void fail(struct maker *m, HRESULT hr)
{
    if (SUCCEEDED(m->hr) && FAILED(hr))
        m->hr = hr;
}
static void put_track(struct maker *m, IDirectMusicTrack *t)
{
    if (!t)
        fail(m, E_OUTOFMEMORY);
    else if (SUCCEEDED(m->hr))
        fail(m, IDirectMusicSegment_InsertTrack(m->s, t, 1));
    com_drop(t);
}
/* a track of the list's items, which it takes over */
static void put_list(struct maker *m, u32 kind, struct list *l)
{
    put_track(m, SUCCEEDED(m->hr) ? track_of_list(kind, l) : NULL);
    list_free(kind, l);
}
static void *add(struct maker *m, struct list *l, u32 kind)
{
    void *e = SUCCEEDED(m->hr) ? item_insert(l, item_size[kind], l->n) : NULL;
    if (!e)
        fail(m, E_OUTOFMEMORY);
    return e;
}

static void put_style(struct maker *m, struct list *l, MUSIC_TIME mt, IDirectMusicStyle *st)
{
    struct style_ref *e = add(m, l, TK_STYLE);
    if (e)
        *e = (struct style_ref){ mt, com_ref(st) };
}
static void put_map(struct maker *m, IDirectMusicChordMap *map)
{
    struct list l = { 0 };
    struct map_ref *e = add(m, &l, TK_MAP);
    if (e)
        e->map = com_ref(map);
    put_list(m, TK_MAP, &l);
}
static void put_tempo(struct maker *m, double tempo)
{
    struct list l = { 0 };
    DMUS_IO_TEMPO_ITEM *e = add(m, &l, TK_TEMPO);
    if (e)
        e->dblTempo = tempo;
    put_list(m, TK_TEMPO, &l);
}
/* the style's instruments, if it has any */
static void put_band(struct maker *m, IDirectMusicStyle *st)
{
    IDirectMusicBand *b = NULL;
    if (IDirectMusicStyle_GetDefaultBand(st, &b) != S_OK || !b)
        return;
    put_track(m, band_track(b, 0, 0));
    IDirectMusicBand_Release(b);
}
static void put_command(struct maker *m, struct list *l, MUSIC_TIME mt, BYTE command, BYTE level)
{
    struct command *e = add(m, l, TK_COMMAND);
    if (e)
        *e = (struct command){ mt, { command, level, 0, 0 } };
}

struct meter {
    MUSIC_TIME beat, bar;
    unsigned beats;
};
static struct meter meter_of(IDirectMusicStyle *st)
{
    DMUS_TIMESIGNATURE sig = { 0, 4, 4, 4 };
    if (FAILED(IDirectMusicStyle_GetTimeSignature(st, &sig)) || !sig.bBeatsPerMeasure)
        sig = (DMUS_TIMESIGNATURE){ 0, 4, 4, 4 };
    MUSIC_TIME beat = 4 * DMUS_PPQ / (sig.bBeat ? sig.bBeat : 256);
    return (struct meter){ beat, beat * sig.bBeatsPerMeasure, sig.bBeatsPerMeasure };
}

/* what a segment has at a time: 0, it has none (out is as it was) */
static int param_at(IDirectMusicSegment *s, const GUID *g, MUSIC_TIME mt, void *out)
{
    return s && IDirectMusicSegment_GetParam(s, g, 0xFFFFFFFF, 0, mt, NULL, out) == S_OK;
}
static int has_track(IDirectMusicSegment *s, const CLSID *c)
{
    IDirectMusicTrack *t = NULL;
    int has = IDirectMusicSegment_GetTrack(s, c, 0xFFFFFFFF, 0, &t) == S_OK && t;
    com_drop(t);
    return has;
}
static struct list *seg_list(IDirectMusicSegment *s, const CLSID *c, u32 kind, IDirectMusicTrack **t)
{
    *t = NULL;
    IDirectMusicSegment_GetTrack(s, c, 0xFFFFFFFF, 0, t);
    return track_list(*t, kind);
}

/* ------------------------------------------------------------ chords for signposts */

struct progression {
    struct maker *m;
    const struct cmap *map;
    struct meter meter;
    unsigned activity;
    struct list chords;                         /* struct chord */
    struct {
        unsigned want, sign;
    } known[32];                                /* the signpost chosen for a mark */
    unsigned nknown;
    /* the way to a signpost */
    unsigned nsteps, ncad, cad[2];              /* beats after the last signpost */
    struct harmony_step steps[HARMONY_MAX_BEATS + 1];
    struct harmony_search work;
};

static void put_chord(struct progression *p, unsigned beat, const DMUS_CHORD_KEY *k)
{
    struct chord *e = add(p->m, &p->chords, TK_CHORD);
    if (!e)
        return;
    e->mt = p->chords.n == 1 ? 0 : beat * p->meter.beat;        /* the first one holds from the start */
    e->key = *k;
    e->key.wMeasure = beat / p->meter.beats;
    e->key.bBeat = beat % p->meter.beats;
}

/* Finds the way from one signpost to another: the cadence before the
 * second if the template asks for it, the graph's chords up to there.
 * 0: the graph has none, and the first chord holds. */
static int way(struct progression *p, const struct signpost *from, const struct signpost *to, unsigned beats,
               int cadence)
{
    unsigned bar = p->meter.beats, n = cadence ? to->cadences : 0, span = 0;
    if (n == 1)
        span = beats > bar ? bar : beats / 2;
    else if (n)
        span = beats > 2 * bar && rnd() & 1 ? 2 * bar : beats > bar ? bar : beats / 2;
    if (span < n)
        n = span = 0;
    p->ncad = n;
    p->cad[0] = beats - span;
    p->cad[1] = beats - span / 2;
    const DMUS_SUBCHORD *a = &from->chord.SubChordList[0], *b = &(n ? &to->cad[0] : &to->chord)->SubChordList[0];
    struct harmony_entry ea = { a->dwChordPattern, 0, 0, a->bChordRoot, 0 };
    struct harmony_entry eb = { b->dwChordPattern, 0, 0, b->bChordRoot, 0 };
    struct harmony_graph g = { p->map->entries, p->map->links, p->map->nentries };
    p->nsteps = harmony_path(&p->work, &g, &ea, &eb, beats - span, bar, p->activity, rnd, p->steps);
    return p->nsteps != 0;
}

/* The signpost of the chord map for a mark. The same mark always gets
 * the same one; a new mark gets one that the graph leads to, if any. */
static const struct signpost *choose(struct progression *p, const struct signpost *from, unsigned chords, unsigned beats)
{
    unsigned want = chords & 0xFFFF & ~DMUS_SIGNPOSTF_CADENCE, count = p->map->nsigns;
    int cadence = !!(chords & DMUS_SIGNPOSTF_CADENCE);
    const struct signpost *signs = p->map->signs, *any = NULL;
    if (!want || !count)
        return NULL;
    for (unsigned i = 0; i < p->nknown; i++)
        if (p->known[i].want == want) {
            any = &signs[p->known[i].sign];
            if (from)
                way(p, from, any, beats, cadence);
            return any;
        }
    unsigned start = rnd() % count;
    int found = 0;
    for (unsigned k = 0; k < count && !found; k++) {
        const struct signpost *s = &signs[(start + k) % count];
        if (!(s->chords & want))
            continue;
        if (!any)
            any = s;
        if (!from)
            break;
        if ((found = way(p, from, s, beats, cadence)))
            any = s;
    }
    if (any && from && !found)
        way(p, from, any, beats, cadence);
    if (any && p->nknown < sizeof p->known / sizeof p->known[0]) {
        p->known[p->nknown].want = want;
        p->known[p->nknown++].sign = any - signs;
    }
    return any;
}

/* the chords for signposts in time order, into p->chords */
static void progress(struct progression *p, const DMUS_IO_SIGNPOST *marks, u32 n)
{
    const struct signpost *from = NULL, *to;
    unsigned at = 0;
    for (u32 i = 0; i < n; i++) {
        unsigned beat = marks[i].wMeasure * p->meter.beats;
        if ((from && beat <= at) || !(to = choose(p, from, marks[i].dwChords, beat - at)))
            continue;
        if (from) {
            if (!p->nsteps)
                put_chord(p, at, &from->chord);
            for (unsigned k = 0; k + 1 < p->nsteps; k++)
                put_chord(p, at + p->steps[k].beat, &p->map->chords[p->steps[k].entry]);
            for (unsigned k = 0; k < p->ncad; k++)
                put_chord(p, at + p->cad[k], &to->cad[k]);
        }
        from = to;
        at = beat;
    }
    if (from)
        put_chord(p, at, &from->chord);
}

/* a chord track for the signposts; 0: none of them fits the chord map */
static int put_chords(struct maker *m, const struct cmap *map, struct meter meter, unsigned activity,
                      const DMUS_IO_SIGNPOST *marks, u32 n)
{
    struct progression *p = mem_alloc(sizeof *p);
    if (!p) {
        fail(m, E_OUTOFMEMORY);
        return 0;
    }
    p->m = m;
    p->map = map;
    p->meter = meter;
    p->activity = activity;
    progress(p, marks, n);
    int any = p->chords.n != 0;
    if (any)
        put_list(m, TK_CHORD, &p->chords);
    mem_free(p);
    return any;
}

/* ------------------------------------------------------------ templates and shapes */

static void drop_track(IDirectMusicSegment *s, const CLSID *c)
{
    IDirectMusicTrack *t = NULL;
    while (IDirectMusicSegment_GetTrack(s, c, 0xFFFFFFFF, 0, &t) == S_OK && t) {
        HRESULT hr = IDirectMusicSegment_RemoveTrack(s, t);
        com_drop(t);
        t = NULL;
        if (hr != S_OK)
            break;
    }
}

static HRESULT WINAPI co_template(IDirectMusicComposer *t, IDirectMusicStyle *style, IDirectMusicSegment *tpl,
                                  WORD activity, IDirectMusicChordMap *map, IDirectMusicSegment **out)
{
    if (!out || !tpl)
        return E_POINTER;
    *out = NULL;
    IDirectMusicStyle *st = com_ref(style);
    IDirectMusicChordMap *cm = com_ref(map);
    IDirectMusicTrack *signs = NULL;
    struct maker m = { NULL, S_OK };
    int any = 0;
    if (!st)
        param_at(tpl, &GUID_IDirectMusicStyle, 0, &st);
    if (!cm)
        param_at(tpl, &GUID_IDirectMusicChordMap, 0, &cm);
    const struct cmap *c = cmap_from(cm);
    MUSIC_TIME length = 0;
    double tempo = 120;
    if (!st || !c) {
        m.hr = E_INVALIDARG;
        goto done;
    }
    /* the template's own tracks stay, but for what is given here */
    IDirectMusicSegment_GetLength(tpl, &length);
    fail(&m, IDirectMusicSegment_Clone(tpl, 0, length, &m.s));
    if (FAILED(m.hr))
        goto done;
    IDirectMusicSegment_SetRepeats(m.s, 0);
    drop_track(m.s, &CLSID_DirectMusicChordTrack);
    if (style)
        drop_track(m.s, &CLSID_DirectMusicStyleTrack);
    if (map)
        drop_track(m.s, &CLSID_DirectMusicChordMapTrack);
    const struct list *marks = seg_list(m.s, &CLSID_DirectMusicSignPostTrack, TK_SIGN, &signs);
    if (marks)
        any = put_chords(&m, c, meter_of(st), activity, marks->p, marks->n);
    if (style) {
        struct list l = { 0 };
        put_style(&m, &l, 0, style);
        put_list(&m, TK_STYLE, &l);
    }
    if (map)
        put_map(&m, map);
    if (!has_track(m.s, &CLSID_DirectMusicTempoTrack) && IDirectMusicStyle_GetTempo(st, &tempo) == S_OK)
        put_tempo(&m, tempo);
    if (!has_track(m.s, &CLSID_DirectMusicBandTrack))
        put_band(&m, st);
done:
    com_drop(signs);
    com_drop(st);
    com_drop(cm);
    HRESULT hr = maker_done(&m, out);
    return hr == S_OK && !any ? S_FALSE : hr;
}

struct shape {
    unsigned measures, shape, intro, ending;
};
/* the commands and signposts of a shape */
static void lay_out(struct maker *m, const struct shape *s, MUSIC_TIME bar, struct list *commands, struct list *marks)
{
    struct harmony_plan p = { 0 };
    u32 room = 2 * s->measures + 4;
    p.commands = mem_alloc(room * sizeof *p.commands);
    p.signs = mem_alloc(room * sizeof *p.signs);
    if (p.commands && p.signs)
        harmony_shape(&p, s->measures, s->shape, s->intro, s->ending, rnd);
    else
        fail(m, E_OUTOFMEMORY);
    for (u32 i = 0; i < p.ncommands; i++)
        put_command(m, commands, p.commands[i].measure * bar, p.commands[i].command, p.commands[i].level);
    for (u32 i = 0; i < p.nsigns; i++) {
        DMUS_IO_SIGNPOST *e = add(m, marks, TK_SIGN);
        if (e)
            *e = (DMUS_IO_SIGNPOST){ p.signs[i].measure * bar, p.signs[i].chords, p.signs[i].measure };
    }
    mem_free(p.commands);
    mem_free(p.signs);
}

static HRESULT WINAPI co_shape_template(IDirectMusicComposer *t, WORD measures, WORD shape, BOOL intro, BOOL end,
                                        WORD ending, IDirectMusicSegment **out)
{
    struct shape s = { measures, shape, !!intro, end ? ending : 0 };
    struct list commands = { 0 }, marks = { 0 };
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!measures || (end && (!ending || ending > measures - s.intro)))
        return E_INVALIDARG;
    MUSIC_TIME bar = 4 * DMUS_PPQ;              /* there is no style yet: four quarters */
    struct maker m = maker_new(measures * bar);
    lay_out(&m, &s, bar, &commands, &marks);
    put_list(&m, TK_COMMAND, &commands);
    put_list(&m, TK_SIGN, &marks);
    return maker_done(&m, out);
}

/* the measures of the style's pattern for a command at a level, 0: it has none */
static unsigned embellishment(IDirectMusicStyle *st, DWORD command, DWORD level)
{
    DWORD lo = 0, hi = 0;
    if (IDirectMusicStyle_GetEmbellishmentLength(st, command, level, &lo, &hi) != S_OK || !lo)
        return 0;
    return lo + rnd() % (hi - lo + 1);
}

static HRESULT WINAPI co_shape(IDirectMusicComposer *t, IDirectMusicStyle *st, WORD measures, WORD shape, WORD activity,
                               BOOL intro, BOOL end, IDirectMusicChordMap *map, IDirectMusicSegment **out)
{
    const struct cmap *c = cmap_from(map);
    if (!out || !st || !map)
        return E_POINTER;
    *out = NULL;
    if (!c || !measures)
        return E_INVALIDARG;
    struct shape s = { measures, shape, 0, 0 };
    if (intro)
        s.intro = embellishment(st, DMUS_COMMANDT_INTRO, 62);
    if (s.intro > measures)
        s.intro = measures;
    if (end)
        s.ending = embellishment(st, DMUS_COMMANDT_END, 62);
    if (s.ending > measures - s.intro)
        s.ending = measures - s.intro;
    struct meter meter = meter_of(st);
    struct maker m = maker_new(measures * meter.bar);
    struct list commands = { 0 }, marks = { 0 }, styles = { 0 };
    double tempo = 120;
    IDirectMusicStyle_GetTempo(st, &tempo);
    put_band(&m, st);
    put_tempo(&m, tempo);
    put_style(&m, &styles, 0, st);
    put_list(&m, TK_STYLE, &styles);
    put_map(&m, map);
    lay_out(&m, &s, meter.bar, &commands, &marks);
    put_list(&m, TK_COMMAND, &commands);
    if (SUCCEEDED(m.hr))
        put_chords(&m, c, meter, activity, marks.p, marks.n);
    list_free(TK_SIGN, &marks);
    return maker_done(&m, out);
}

/* ------------------------------------------------------------ transitions */

/* the chord where a segment is; a major seventh when it has none */
static DMUS_CHORD_KEY chord_at(IDirectMusicSegment *s, MUSIC_TIME mt)
{
    static const DMUS_CHORD_KEY none = { { 'M', '7' }, 0, 0, 1, { { 0x891, 0xAB5AB5, 0xFFFFFF, 0xFFFFFFFF, 12, 0 } },
                                         0xAB5AB5, 12, 0 };
    DMUS_CHORD_KEY k;
    if (!param_at(s, &GUID_ChordParam, mt, &k))
        k = none;
    return k;
}

static HRESULT transition(IDirectMusicSegment *from, IDirectMusicSegment *to, MUSIC_TIME mt, WORD command, DWORD flags,
                          IDirectMusicChordMap *map, IDirectMusicSegment **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!to && flags & DMUS_COMPOSEF_MODULATE)
        return E_INVALIDARG;
    IDirectMusicStyle *sf = NULL, *st = NULL;
    param_at(from, &GUID_IDirectMusicStyle, mt, &sf);
    param_at(to, &GUID_IDirectMusicStyle, 0, &st);
    if (!sf && !st)
        return S_OK;                            /* nothing to play it with */
    int intro = command == DMUS_COMMANDT_INTRO || command == DMUS_COMMANDT_ENDANDINTRO;
    int first = command != DMUS_COMMANDT_INTRO; /* something of the segment left comes first */
    if (intro && !st) {                         /* only pToSeg has intros */
        command = first ? DMUS_COMMANDT_END : DMUS_COMMANDT_GROOVE;
        intro = 0;
        first = 1;
    }
    if (first && !sf) {                         /* and only the segment left the others */
        command = intro ? DMUS_COMMANDT_INTRO : DMUS_COMMANDT_GROOVE;
        first = !intro;
    }
    DMUS_COMMAND_PARAM now = { DMUS_COMMANDT_GROOVE, 62, 0, 0 };
    param_at(from, &GUID_CommandParam, mt, &now);
    IDirectMusicStyle *sty = sf ? sf : st;      /* that of the first part */
    unsigned lead = flags & DMUS_COMPOSEF_LONG ? 1 : 0, body = 0, tail = 0;
    if (first) {
        int end = command == DMUS_COMMANDT_END || command == DMUS_COMMANDT_ENDANDINTRO;
        body = 1;
        if (end || flags & DMUS_COMPOSEF_ENTIRE_TRANSITION)
            body = embellishment(sty, end ? DMUS_COMMANDT_END : command, now.bGrooveLevel);
        if (!body)
            body = 1;
    } else if (!lead)
        sty = st;
    if (intro) {
        tail = flags & DMUS_COMPOSEF_ENTIRE_TRANSITION ? embellishment(st, DMUS_COMMANDT_INTRO, now.bGrooveLevel) : 1;
        if (!tail)
            tail = 1;
    }
    struct meter a = meter_of(sty), b = intro ? meter_of(st) : a;
    MUSIC_TIME at = lead * a.bar, turn = at + body * a.bar;
    struct maker m = maker_new(turn + tail * b.bar);
    struct list l = { 0 };
    DMUS_TEMPO_PARAM tempo = { 0, 120 };
    int own = first || lead;                    /* it starts with the segment left */
    if (!(own && param_at(from, &GUID_TempoParam, mt, &tempo)) && !param_at(to, &GUID_TempoParam, 0, &tempo))
        IDirectMusicStyle_GetTempo(sty, &tempo.dblTempo);
    put_band(&m, sty);
    put_tempo(&m, tempo.dblTempo);
    put_style(&m, &l, 0, sty);
    if (intro && turn && st != sty)
        put_style(&m, &l, turn, st);
    put_list(&m, TK_STYLE, &l);
    if (map)
        put_map(&m, map);
    if (lead)
        put_command(&m, &l, 0, DMUS_COMMANDT_GROOVE, now.bGrooveLevel);
    if (first && !(lead && command == DMUS_COMMANDT_GROOVE))
        put_command(&m, &l, at, command == DMUS_COMMANDT_ENDANDINTRO ? DMUS_COMMANDT_END : command, now.bGrooveLevel);
    if (intro)
        put_command(&m, &l, turn, DMUS_COMMANDT_INTRO, now.bGrooveLevel);
    put_list(&m, TK_COMMAND, &l);
    if (own) {
        struct chord *e = add(&m, &l, TK_CHORD);
        if (e)
            e->key = chord_at(from ? from : to, from ? mt : 0);
    }
    if (intro) {
        struct chord *e = add(&m, &l, TK_CHORD);
        if (e)
            *e = (struct chord){ turn, chord_at(to, 0) };
    }
    for (u32 i = 0; i < l.n; i++) {             /* where they are now */
        struct chord *e = (struct chord *)l.p + i;
        e->key.wMeasure = e->mt / a.bar;
        e->key.bBeat = 0;
    }
    put_list(&m, TK_CHORD, &l);
    com_drop(sf);
    com_drop(st);
    return maker_done(&m, out);
}
static HRESULT WINAPI co_transition(IDirectMusicComposer *t, IDirectMusicSegment *from, IDirectMusicSegment *to,
                                    MUSIC_TIME mt, WORD command, DWORD flags, IDirectMusicChordMap *map,
                                    IDirectMusicSegment **out)
{
    return transition(from, to, mt, command, flags, map, out);
}

/* where in its segment a segment state is at a performance time */
static MUSIC_TIME segment_time(IDirectMusicSegmentState *ss, IDirectMusicSegment *s, MUSIC_TIME mt)
{
    MUSIC_TIME start = 0, point = 0, length = 1, a = 0, b = 0;
    IDirectMusicSegmentState_GetStartTime(ss, &start);
    IDirectMusicSegmentState_GetStartPoint(ss, &point);
    IDirectMusicSegment_GetLength(s, &length);
    IDirectMusicSegment_GetLoopPoints(s, &a, &b);
    if (b <= a)
        b = length;
    MUSIC_TIME at = mt > start ? mt - start + point : point;
    return at >= b && b > a ? a + (at - b) % (b - a) : at;
}

/* the DMUS_SEGF_ flags for those of the composer; a measure when they
 * name no boundary */
static DWORD play_flags(DWORD f)
{
    static const struct {
        DWORD from, to;
    } map[] = {
        { DMUS_COMPOSEF_ALIGN, DMUS_SEGF_ALIGN }, { DMUS_COMPOSEF_GRID, DMUS_SEGF_GRID },
        { DMUS_COMPOSEF_BEAT, DMUS_SEGF_BEAT }, { DMUS_COMPOSEF_MEASURE, DMUS_SEGF_MEASURE },
        { DMUS_COMPOSEF_AFTERPREPARETIME, DMUS_SEGF_AFTERPREPARETIME },
        { DMUS_COMPOSEF_VALID_START_BEAT, DMUS_SEGF_VALID_START_BEAT },
        { DMUS_COMPOSEF_VALID_START_GRID, DMUS_SEGF_VALID_START_GRID },
        { DMUS_COMPOSEF_VALID_START_TICK, DMUS_SEGF_VALID_START_TICK },
        { DMUS_COMPOSEF_VALID_START_MEASURE, DMUS_SEGF_VALID_START_MEASURE },
        { DMUS_COMPOSEF_SEGMENTEND, DMUS_SEGF_SEGMENTEND }, { DMUS_COMPOSEF_MARKER, DMUS_SEGF_MARKER },
        { DMUS_COMPOSEF_DEFAULT, DMUS_SEGF_DEFAULT }, { DMUS_COMPOSEF_NOINVALIDATE, DMUS_SEGF_NOINVALIDATE },
        { DMUS_COMPOSEF_USE_AUDIOPATH, DMUS_SEGF_USE_AUDIOPATH },
    };
    DWORD to = 0;
    for (u32 i = 0; i < sizeof map / sizeof map[0]; i++)
        if (f & map[i].from)
            to |= map[i].to;
    if (!(f & (DMUS_COMPOSEF_IMMEDIATE | DMUS_COMPOSEF_GRID | DMUS_COMPOSEF_BEAT | DMUS_COMPOSEF_SEGMENTEND |
               DMUS_COMPOSEF_MARKER | DMUS_COMPOSEF_DEFAULT)))
        to |= DMUS_SEGF_MEASURE;
    return to;
}

static HRESULT WINAPI co_auto(IDirectMusicComposer *t, IDirectMusicPerformance *perf, IDirectMusicSegment *to,
                              WORD command, DWORD flags, IDirectMusicChordMap *map, IDirectMusicSegment **ptrans,
                              IDirectMusicSegmentState **pto, IDirectMusicSegmentState **pstate)
{
    if (ptrans)
        *ptrans = NULL;
    if (pto)
        *pto = NULL;
    if (pstate)
        *pstate = NULL;
    if (!perf)
        return E_POINTER;
    if (!to && flags & DMUS_COMPOSEF_MODULATE)
        return E_INVALIDARG;
    struct perf *p = perf_from((IUnknown *)perf);
    REFERENCE_TIME rt = 0;
    MUSIC_TIME now = 0, start = 0, length = 0;
    DWORD f = play_flags(flags);
    HRESULT hr = IDirectMusicPerformance_GetQueueTime(perf, &rt);
    if (FAILED(hr))
        return hr;
    if (p)
        IDirectMusicPerformance8_GetResolvedTime(perf_iface(p), rt, &rt, f);
    IDirectMusicPerformance_ReferenceToMusicTime(perf, rt, &now);

    IDirectMusicSegmentState *ss = NULL, *st = NULL;
    IDirectMusicSegment *from = NULL, *trans = NULL;
    MUSIC_TIME mt = 0;
    if (IDirectMusicPerformance_GetSegmentState(perf, &ss, now) == S_OK && ss &&
        SUCCEEDED(IDirectMusicSegmentState_GetSegment(ss, &from)) && from)
        mt = segment_time(ss, from, now);
    com_drop(ss);
    hr = transition(from, to, mt, command, flags, map, &trans);
    com_drop(from);
    if (SUCCEEDED(hr) && trans) {
        hr = IDirectMusicPerformance_PlaySegment(perf, trans, f, 0, &st);
        if (SUCCEEDED(hr)) {
            IDirectMusicSegmentState_GetStartTime(st, &start);
            IDirectMusicSegment_GetLength(trans, &length);
            f = 0;
        }
    }
    /* a music time of 0 would mean now */
    if (SUCCEEDED(hr) && to)
        hr = IDirectMusicPerformance_PlaySegment(perf, to, f, st ? start + length : 0, pto);
    if (SUCCEEDED(hr) && ptrans)
        *ptrans = trans;
    else
        com_drop(trans);
    if (SUCCEEDED(hr) && pstate)
        *pstate = st;
    else
        com_drop(st);
    return hr;
}

/* ------------------------------------------------------------ another chord map */

/* Each chord becomes the new palette's chord on its root, which moves
 * with the scale's if that is asked for. A segment that plays has the
 * new chords from then on. */
static HRESULT WINAPI co_change(IDirectMusicComposer *t, IDirectMusicSegment *s, BOOL track_scale,
                                IDirectMusicChordMap *map)
{
    const struct cmap *c = cmap_from(map);
    if (!s || !map)
        return E_POINTER;
    if (!c)
        return E_INVALIDARG;
    IDirectMusicTrack *tc, *tm;
    IDirectMusicStyle *st = NULL;
    struct list *chords = seg_list(s, &CLSID_DirectMusicChordTrack, TK_CHORD, &tc);
    struct list *maps = seg_list(s, &CLSID_DirectMusicChordMapTrack, TK_MAP, &tm);
    HRESULT hr = DMUS_E_NOT_FOUND;
    if (chords && maps && maps->n && param_at(s, &GUID_IDirectMusicStyle, 0, &st)) {
        const struct cmap *old = cmap_from(((struct map_ref *)maps->p)[0].map);
        int up = track_scale && old ? (int)(c->scale >> 24) - (int)(old->scale >> 24) : 0;
        for (u32 i = 0; i < chords->n; i++) {
            DMUS_CHORD_KEY *k = &((struct chord *)chords->p)[i].key;
            u32 root = (k->SubChordList[0].bChordRoot + up + 24) % 24;
            DMUS_CHORD_KEY n = root < c->npalette ? c->palette[root] : *k;
            n.wMeasure = k->wMeasure;
            n.bBeat = k->bBeat;
            n.bFlags = k->bFlags;
            n.dwScale = c->scale & 0xFFFFFF;
            n.bKey = c->scale >> 24;
            *k = n;
        }
        hr = IDirectMusicTrack_SetParam(tm, &GUID_IDirectMusicChordMap, 0, map);
    }
    com_drop(st);
    com_drop(tc);
    com_drop(tm);
    return hr;
}

static const IDirectMusicComposerVtbl co_vt = {
    co_qi, co_addref, co_release, co_template, co_shape, co_transition, co_auto, co_shape_template, co_change,
};
HRESULT composer_create(REFIID r, void **out)
{
    struct composer *c = mem_alloc(sizeof *c);
    if (!c)
        return E_OUTOFMEMORY;
    c->iface.lpVtbl = (IDirectMusicComposerVtbl *)&co_vt;
    c->ref = 1;
    com_add();
    HRESULT hr = co_qi(&c->iface, r, out);
    co_release(&c->iface);
    return hr;
}
