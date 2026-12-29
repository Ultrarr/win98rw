/* DMIME.DLL: style objects and pattern accompaniment.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmime.h"
#include "variation.h"

struct part {
    struct part *next;
    DMUS_IO_STYLEPART header;
    DWORD enabled;
    MUSIC_TIME beat, length;
    u32 count;
    DMUS_IO_STYLENOTE notes[];
};

struct part_ref {
    struct part_ref *next;
    const struct part *part;
    DWORD channel;
    BYTE level, mode;
    DWORD group;
};

struct pattern {
    struct pattern *next;
    DMUS_IO_PATTERN header;
    MUSIC_TIME length;
    WCHAR name[DMUS_MAX_NAME];
    struct part_ref *refs;
};

struct score {
    struct part *parts;
    struct pattern *patterns;
};

static void clear_score(struct score *s)
{
    while (s->patterns) {
        struct pattern *p = s->patterns;
        s->patterns = p->next;
        while (p->refs) {
            struct part_ref *r = p->refs;
            p->refs = r->next;
            mem_free(r);
        }
        mem_free(p);
    }
    while (s->parts) {
        struct part *part = s->parts;
        s->parts = part->next;
        mem_free(part);
    }
}

static MUSIC_TIME length(DMUS_IO_TIMESIG sig, WORD measures)
{
    if (!sig.bBeat || !sig.wGridsPerBeat)
        return 0;
    u64 n = (u64)(4 * DMUS_PPQ / sig.bBeat) * sig.bBeatsPerMeasure * measures;
    return n <= MT_MAX ? (MUSIC_TIME)n : 0;
}

/* A note chunk starts with the on-disk stride. DX8 added a flags byte. */
static HRESULT read_part(struct score *s, const struct chunk *form)
{
    struct chunk h, notes;
    if (!riff_find(form, DMUS_FOURCC_PART_CHUNK, 0, &h) ||
        h.size < offsetof(DMUS_IO_STYLEPART, bPad))
        return DMUS_E_INVALIDFILE;
    if (!riff_find(form, DMUS_FOURCC_NOTE_CHUNK, 0, &notes))
        return S_OK;
    if (notes.size < 4)
        return DMUS_E_INVALIDFILE;
    u32 stride = rd32(notes.data);
    if (stride < offsetof(DMUS_IO_STYLENOTE, bNoteFlags) || (notes.size - 4) % stride)
        return DMUS_E_INVALIDFILE;
    u32 count = (notes.size - 4) / stride;
    if (count > (0x7fffffff - sizeof(struct part)) / sizeof(DMUS_IO_STYLENOTE))
        return E_OUTOFMEMORY;
    struct part *part = mem_alloc(sizeof *part + count * sizeof *part->notes);
    if (!part)
        return E_OUTOFMEMORY;
    part->next = s->parts;
    s->parts = part;
    chunk_get(&h, &part->header, sizeof part->header);
    part->length = length(part->header.timeSig, part->header.wNbrMeasures);
    if (!part->length)
        return DMUS_E_INVALIDFILE;
    part->beat = 4 * DMUS_PPQ / part->header.timeSig.bBeat;
    for (u32 i = 0; i < 32; i++)
        if (part->header.dwVariationChoices[i])
            part->enabled |= 1u << i;
    part->count = count;
    for (u32 i = 0; i < count; i++) {
        struct chunk note = { 0, 0, stride, notes.data + 4 + i * stride };
        chunk_get(&note, &part->notes[i], sizeof *part->notes);
    }
    return S_OK;
}

static HRESULT read_pattern(const struct score *s, struct pattern *pat, const struct chunk *form)
{
    struct chunk h, item;
    if (!riff_find(form, DMUS_FOURCC_PATTERN_CHUNK, 0, &h) ||
        h.size < offsetof(DMUS_IO_PATTERN, bDestGrooveBottom))
        return DMUS_E_INVALIDFILE;
    chunk_get(&h, &pat->header, sizeof pat->header);
    pat->length = length(pat->header.timeSig, pat->header.wNbrMeasures);
    if (!pat->length)
        return DMUS_E_INVALIDFILE;
    DMUS_OBJECTDESC d;
    desc_init(&d, NULL);
    desc_from_riff(form, &d);
    wcopy(pat->name, d.wszName, DMUS_MAX_NAME);
    struct part_ref **tail = &pat->refs;
    u32 pos = 0;
    while (riff_next(form, &pos, &item)) {
        if (item.id != ID_LIST || item.type != DMUS_FOURCC_PARTREF_LIST)
            continue;
        DMUS_IO_PARTREF ref;
        if (!riff_find(&item, DMUS_FOURCC_PARTREF_CHUNK, 0, &h) ||
            h.size < offsetof(DMUS_IO_PARTREF, wPad))
            return DMUS_E_INVALIDFILE;
        chunk_get(&h, &ref, sizeof ref);
        const struct part *part = s->parts;
        while (part && !same_guid(&part->header.guidPartID, &ref.guidPartID))
            part = part->next;
        if (!part)
            continue;
        struct part_ref *r = mem_alloc(sizeof *r);
        if (!r)
            return E_OUTOFMEMORY;
        r->part = part;
        r->level = ref.bSubChordLevel;
        r->mode = ref.bRandomVariation;
        r->group = ref.bVariationLockID ? ref.bVariationLockID : (pos | 0x80000000u);
        r->channel = h.size >= sizeof ref ? ref.dwPChannel : ref.wLogicalPartID;
        *tail = r;
        tail = &r->next;
    }
    return S_OK;
}

static HRESULT read_score(struct score *s, const struct chunk *form)
{
    struct chunk c;
    u32 pos = 0;
    while (riff_next(form, &pos, &c)) {
        if (c.id == ID_LIST && c.type == DMUS_FOURCC_PART_LIST) {
            HRESULT hr = read_part(s, &c);
            if (FAILED(hr))
                return hr;
        }
    }
    struct pattern **tail = &s->patterns;
    pos = 0;
    while (riff_next(form, &pos, &c)) {
        if (c.id != ID_LIST || c.type != DMUS_FOURCC_PATTERN_LIST)
            continue;
        struct pattern *pat = mem_alloc(sizeof *pat);
        if (!pat)
            return E_OUTOFMEMORY;
        *tail = pat;
        tail = &pat->next;
        HRESULT hr = read_pattern(s, pat, &c);
        if (FAILED(hr))
            return hr;
    }
    return S_OK;
}

struct style {
    IDirectMusicStyle8 iface;
    LONG ref;
    struct dmobj o;
    DMUS_TIMESIGNATURE sig;
    double tempo;
    struct score score;
};

static const struct com_if st_ifs[] = {
    { &IID_IDirectMusicStyle, 0 }, { &IID_IDirectMusicStyle8, 0 },
    DMOBJ_IFS(struct style, o), { NULL, 0 },
};
static void st_end(struct style *s) { clear_score(&s->score); }
COM_OBJECT(st, IDirectMusicStyle8, struct style)
COM_GET(st_signature, IDirectMusicStyle8, DMUS_TIMESIGNATURE, ((struct style *)t)->sig)
COM_GET(st_tempo, IDirectMusicStyle8, double, ((struct style *)t)->tempo)

/* No bands, motifs or chord maps exposed yet. */
static HRESULT WINAPI st_enum(IDirectMusicStyle8 *t, DWORD i, WCHAR *name) { return S_FALSE; }
static HRESULT WINAPI st_pattern(IDirectMusicStyle8 *t, DWORD i, DWORD type, WCHAR *name)
{
    if (!name)
        return E_POINTER;
    if (type > 1)
        return E_INVALIDARG;
    for (const struct pattern *p = ((struct style *)t)->score.patterns; p; p = p->next) {
        if (!!(p->header.wEmbellishment & DMUS_EMBELLISHT_MOTIF) != type)
            continue;
        if (!i--) {
            wcopy(name, p->name, DMUS_MAX_NAME);
            return S_OK;
        }
    }
    return S_FALSE;
}
static HRESULT WINAPI st_band(IDirectMusicStyle8 *t, WCHAR *name, IDirectMusicBand **b)
{
    if (!b)
        return E_POINTER;
    *b = NULL;
    return DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI st_default(IDirectMusicStyle8 *t, IDirectMusicBand **b) { return st_band(t, NULL, b); }
static HRESULT WINAPI st_motif(IDirectMusicStyle8 *t, WCHAR *name, IDirectMusicSegment **s)
{
    if (!s)
        return E_POINTER;
    *s = NULL;
    return DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI st_map(IDirectMusicStyle8 *t, WCHAR *name, IDirectMusicChordMap **m)
{
    if (!m)
        return E_POINTER;
    *m = NULL;
    return DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI st_default_map(IDirectMusicStyle8 *t, IDirectMusicChordMap **m) { return st_map(t, NULL, m); }
static int matches(const struct pattern *pat, DWORD type, DWORD level)
{
    return pat->header.wEmbellishment == type && pat->header.bGrooveBottom <= level &&
           level <= pat->header.bGrooveTop;
}

static HRESULT WINAPI st_length(IDirectMusicStyle8 *t, DWORD type, DWORD level, DWORD *lo, DWORD *hi)
{
    if (!lo || !hi)
        return E_POINTER;
    *lo = *hi = 0;
    for (const struct pattern *p = ((struct style *)t)->score.patterns; p; p = p->next) {
        if (!matches(p, type, level))
            continue;
        DWORD n = p->header.wNbrMeasures;
        if (!*lo || n < *lo)
            *lo = n;
        if (n > *hi)
            *hi = n;
    }
    return *hi ? S_OK : S_FALSE;
}
static const IDirectMusicStyle8Vtbl st_vt = {
    st_qi, st_addref, st_release, st_band, st_enum, st_default, st_enum, st_motif,
    st_default_map, st_enum, st_map, st_signature, st_length, st_tempo, st_pattern,
};

/* Fixed music values are MIDI notes, optionally relative to the key
 * or the subchord in force at this event. */
static int midi_value(const struct style_play *play, const struct part_ref *ref,
                      MUSIC_TIME at, BYTE mode, WORD value)
{
    if (mode == DMUS_PLAYMODE_FIXED)
        return value;
    if (mode != DMUS_PLAYMODE_FIXEDTOKEY && mode != DMUS_PLAYMODE_FIXEDTOCHORD)
        return -1;
    IDirectMusicSegment *seg = NULL;
    if (!play->state || IDirectMusicSegmentState_GetSegment(play->state, &seg) != S_OK || !seg)
        return value;
    DMUS_CHORD_KEY key;
    HRESULT hr = IDirectMusicSegment_GetParam(seg, &GUID_ChordParam, ~0u, 0, at, NULL, &key);
    IDirectMusicSegment_Release(seg);
    if (hr != S_OK)
        return value;
    if (mode == DMUS_PLAYMODE_FIXEDTOKEY)
        return value + key.bKey;
    for (u32 i = 0; i < key.bSubChordCount && i < DMUS_MAXSUBCHORD; i++)
        if (ref->level < 32 && (key.SubChordList[i].dwLevels & (1u << ref->level)))
            return value + key.SubChordList[i].bChordRoot;
    return value;
}

static void play_part(const struct style_play *play, const struct part_ref *ref,
                      s64 start, MUSIC_TIME from, MUSIC_TIME to, u32 pass)
{
    const struct part *part = ref->part;
    DWORD bit = variation_bit(part->enabled, pass, ref->mode, play->seed ^ ref->group);
    if (!bit)
        return;
    u32 grids = part->header.timeSig.wGridsPerBeat;
    for (u32 i = 0; i < part->count; i++) {
        const DMUS_IO_STYLENOTE *n = &part->notes[i];
        if (!(n->dwVariation & bit) || n->mtDuration <= 0)
            continue;
        s64 local = (s64)n->mtGridStart * part->beat / grids + n->nTimeOffset;
        s64 at = start + local, time = at + play->offset;
        if (local < 0 || local >= part->length || at < from || at >= to ||
            time < -2147483648LL || time > MT_MAX - n->mtDuration)
            continue;
        BYTE mode = n->bPlayModeFlags == DMUS_PLAYMODE_NONE ? part->header.bPlayModeFlags : n->bPlayModeFlags;
        int midi = midi_value(play, ref, (MUSIC_TIME)at, mode, n->wMusicValue);
        if (midi < 0 || midi > 127)
            continue;
        DMUS_PMSG *msg = NULL;
        if (FAILED(IDirectMusicPerformance_AllocPMsg(play->perf, sizeof(DMUS_NOTE_PMSG), &msg)) || !msg)
            return;
        DMUS_NOTE_PMSG *m = (DMUS_NOTE_PMSG *)msg;
        m->mtDuration = n->mtDuration;
        m->wMusicValue = n->wMusicValue;
        m->bMidiValue = (BYTE)midi;
        m->bVelocity = n->bVelocity;
        m->bPlayModeFlags = mode;
        m->bSubChordLevel = ref->level;
        m->nOffset = n->nTimeOffset;
        m->bFlags = DMUS_NOTEF_NOTEON;
        track_send(play->perf, play->graph, msg, (MUSIC_TIME)time, ref->channel, play->vid, DMUS_PMSGT_NOTE);
    }
}

/* Anchor the pattern to the style change. A split Play interval or a
 * seek must select the same variation as one long Play call. */
void style_play(IDirectMusicStyle *style, const struct style_play *play, MUSIC_TIME origin,
                MUSIC_TIME from, MUSIC_TIME to)
{
    if (style->lpVtbl != (void *)&st_vt)
        return;
    const struct pattern *patterns = ((struct style *)style)->score.patterns;
    if (!patterns)
        return;
    char adjustment = 0;
    if (play->perf->lpVtbl->GetGlobalParam)
        IDirectMusicPerformance_GetGlobalParam(play->perf, &GUID_PerfMasterGrooveLevel, &adjustment, 1);
    DWORD level = adjustment < 0 ? 0 : adjustment > 99 ? 100 : 1 + adjustment;
    s64 cycle = 0;
    u32 count = 0;
    for (const struct pattern *pat = patterns; pat; pat = pat->next) {
        if (matches(pat, DMUS_EMBELLISHT_NORMAL, level)) {
            cycle += pat->length;
            count++;
        }
    }
    if (!cycle)
        return;
    s64 round = ((s64)from - origin) / cycle;
    s64 at = origin + round * cycle;
    u32 pass = play->pass + (u32)round * count;
    while (at < to) {
        for (const struct pattern *pat = patterns; pat && at < to; pat = pat->next) {
            if (!matches(pat, DMUS_EMBELLISHT_NORMAL, level))
                continue;
            s64 end = at + pat->length;
            for (const struct part_ref *r = pat->refs; r && from < end; r = r->next) {
                MUSIC_TIME len = r->part->length;
                s64 pos = at + (at < from ? (from - at) / len * len : 0);
                for (; pos < end && pos < to; pos += len)
                    play_part(play, r, pos, from, end < to ? (MUSIC_TIME)end : to, pass);
            }
            at = end;
            pass++;
        }
    }
}

static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    if (!riff_open(mem, size, &c) || c.id != ID_RIFF || c.type != DMUS_FOURCC_STYLE_FORM)
        return DMUS_E_UNSUPPORTED_STREAM;
    desc_from_riff(&c, d);
    return S_OK;
}
static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    struct style *s = of;
    struct chunk c, h;
    DMUS_IO_STYLE io;
    if (!riff_open(*mem, size, &c) || c.id != ID_RIFF || c.type != DMUS_FOURCC_STYLE_FORM ||
        !riff_find(&c, DMUS_FOURCC_STYLE_CHUNK, 0, &h) || h.size < sizeof io)
        return DMUS_E_INVALIDFILE;
    chunk_get(&h, &io, sizeof io);
    struct score score = { 0 };
    HRESULT hr = read_score(&score, &c);
    if (FAILED(hr)) {
        clear_score(&score);
        return hr;
    }
    clear_score(&s->score);
    s->score = score;
    desc_from_riff(&c, &s->o.desc);
    s->tempo = io.dblTempo;
    s->sig = (DMUS_TIMESIGNATURE){ 0, io.timeSig.bBeatsPerMeasure, io.timeSig.bBeat, io.timeSig.wGridsPerBeat };
    return S_OK;
}
static const struct dmobj_kind style_kind = { &CLSID_DirectMusicStyle, 0, parse, load };

HRESULT style_create(REFIID r, void **out)
{
    struct style *s = mem_alloc(sizeof *s);
    if (!s)
        return E_OUTOFMEMORY;
    s->iface.lpVtbl = (IDirectMusicStyle8Vtbl *)&st_vt;
    dmobj_init(&s->o, s, &style_kind);
    s->ref = 1;
    com_add();
    HRESULT hr = st_qi(&s->iface, r, out);
    st_release(&s->iface);
    return hr;
}
