/* DMIME.DLL: reading the patterns of a style ('DMST') or of a pattern
 * track ('DMPT'): parts with their notes, curves and markers, and
 * patterns that put parts on performance channels.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pattern.h"

static void free_parts(struct part *part)
{
    while (part) {
        struct part *next = part->next;
        mem_free(part->notes.p);
        mem_free(part->curves.p);
        mem_free(part->marks.p);
        mem_free(part);
        part = next;
    }
}
struct score *score_ref(struct score *s)
{
    if (s)
        InterlockedIncrement(&s->ref);
    return s;
}
void score_drop(struct score *s)
{
    if (!s || InterlockedDecrement(&s->ref))
        return;
    while (s->patterns) {
        struct pattern *p = s->patterns;
        s->patterns = p->next;
        while (p->refs) {
            struct part_ref *r = p->refs;
            p->refs = r->next;
            mem_free(r);
        }
        com_drop(p->band);
        mem_free(p->rhythm);
        mem_free(p);
    }
    free_parts(s->parts);
    mem_free(s);
}

static MUSIC_TIME length(DMUS_IO_TIMESIG sig, WORD measures)
{
    if (!sig.bBeat || !sig.wGridsPerBeat)
        return 0;
    u64 n = (u64)(4 * DMUS_PPQ / sig.bBeat) * sig.bBeatsPerMeasure * measures;
    return n <= MT_MAX ? (MUSIC_TIME)n : 0;
}

static MUSIC_TIME *at_item(const struct list *l, u32 sz, u32 i) { return (MUSIC_TIME *)((u8 *)l->p + i * sz); }

/* A chunk of notes, curves or markers: the size of an item, then the
 * items, at least min bytes each (DirectX 8 added fields), sorted by
 * their grid for the player. */
static HRESULT read_items(const struct chunk *form, u32 id, struct list *l, u32 min, u32 sz)
{
    struct chunk c;
    if (!riff_find(form, id, 0, &c))
        return S_OK;
    if (c.size < 4)
        return DMUS_E_INVALIDFILE;
    u32 stride = rd32(c.data), n;
    if (stride < min || (c.size - 4) % stride)
        return DMUS_E_INVALIDFILE;
    n = (c.size - 4) / stride;
    if (n > 0x7FFFFFFFu / sz || !(l->p = mem_alloc(n * sz + 1)))
        return E_OUTOFMEMORY;
    for (u32 i = 0; i < n; i++) {
        u32 k = i;
        const u8 *item = c.data + 4 + i * stride;
        while (k && *at_item(l, sz, k - 1) > (MUSIC_TIME)rd32(item))
            k--;
        memmove(at_item(l, sz, k + 1 <= n ? k + 1 : k), at_item(l, sz, k), (i - k) * sz);
        memset(at_item(l, sz, k), 0, sz);
        memcpy(at_item(l, sz, k), item, stride < sz ? stride : sz);
    }
    l->n = n;
    return S_OK;
}

static HRESULT read_part(struct score *s, const struct chunk *form)
{
    struct chunk h;
    if (!riff_find(form, DMUS_FOURCC_PART_CHUNK, 0, &h) || h.size < offsetof(DMUS_IO_STYLEPART, bPad))
        return DMUS_E_INVALIDFILE;
    struct part *part = mem_alloc(sizeof *part);
    if (!part)
        return E_OUTOFMEMORY;
    part->next = s->parts;
    s->parts = part;
    chunk_get(&h, &part->h, sizeof part->h);
    part->length = length(part->h.timeSig, part->h.wNbrMeasures);
    if (!part->length)
        return DMUS_E_INVALIDFILE;
    part->beat = 4 * DMUS_PPQ / part->h.timeSig.bBeat;
    HRESULT hr = read_items(form, DMUS_FOURCC_NOTE_CHUNK, &part->notes, offsetof(DMUS_IO_STYLENOTE, bNoteFlags),
                            sizeof(DMUS_IO_STYLENOTE));
    if (SUCCEEDED(hr))
        hr = read_items(form, DMUS_FOURCC_CURVE_CHUNK, &part->curves, offsetof(DMUS_IO_STYLECURVE, wParamType),
                        sizeof(DMUS_IO_STYLECURVE));
    if (SUCCEEDED(hr))
        hr = read_items(form, DMUS_FOURCC_MARKER_CHUNK, &part->marks, offsetof(DMUS_IO_STYLEMARKER, wMarkerFlags) + 2,
                        sizeof(DMUS_IO_STYLEMARKER));
    return hr;
}

static HRESULT read_ref(const struct score *s, struct pattern *pat, struct part_ref ***tail, const struct chunk *list)
{
    struct chunk h;
    DMUS_IO_PARTREF ref;
    if (!riff_find(list, DMUS_FOURCC_PARTREF_CHUNK, 0, &h) || h.size < offsetof(DMUS_IO_PARTREF, wPad))
        return DMUS_E_INVALIDFILE;
    chunk_get(&h, &ref, sizeof ref);
    const struct part *part = s->parts;
    while (part && !same_guid(&part->h.guidPartID, &ref.guidPartID))
        part = part->next;
    if (!part)
        return S_OK;
    struct part_ref *r = mem_alloc(sizeof *r);
    if (!r)
        return E_OUTOFMEMORY;
    r->part = part;
    r->level = ref.bSubChordLevel;
    r->mode = ref.bRandomVariation;
    r->lock = ref.bVariationLockID;
    r->pch = h.size >= sizeof ref ? ref.dwPChannel : ref.wLogicalPartID;
    r->lead = pat->nrefs;
    if (r->lock) {
        u32 k = 0;
        for (const struct part_ref *o = pat->refs; o; o = o->next, k++)
            if (o->lock == r->lock) {
                r->lead = k;
                break;
            }
    }
    pat->nrefs++;
    **tail = r;
    *tail = &r->next;
    return S_OK;
}

static HRESULT read_pattern(struct score *s, struct pattern *pat, const struct chunk *form, IStream *src)
{
    struct chunk h, item;
    if (!riff_find(form, DMUS_FOURCC_PATTERN_CHUNK, 0, &h) || h.size < offsetof(DMUS_IO_PATTERN, bDestGrooveBottom))
        return DMUS_E_INVALIDFILE;
    pat->h.bDestGrooveTop = 100;
    chunk_get(&h, &pat->h, h.size < sizeof pat->h ? offsetof(DMUS_IO_PATTERN, bDestGrooveBottom) : sizeof pat->h);
    pat->length = length(pat->h.timeSig, pat->h.wNbrMeasures);
    if (!pat->length)
        return DMUS_E_INVALIDFILE;
    pat->measure = pat->length / pat->h.wNbrMeasures;
    DMUS_OBJECTDESC d;
    desc_init(&d, NULL);
    desc_from_riff(form, &d);
    wcopy(pat->name, d.wszName, DMUS_MAX_NAME);
    if (!(pat->rhythm = mem_alloc(pat->h.wNbrMeasures * sizeof *pat->rhythm)))
        return E_OUTOFMEMORY;
    if (riff_find(form, DMUS_FOURCC_RHYTHM_CHUNK, 0, &h))
        memcpy(pat->rhythm, h.data, h.size < pat->h.wNbrMeasures * 4u ? h.size & ~3u : pat->h.wNbrMeasures * 4u);
    pat->motif.dwResolution = DMUS_SEGF_BEAT;
    if (riff_find(form, DMUS_FOURCC_MOTIFSETTINGS_CHUNK, 0, &h))
        chunk_get(&h, &pat->motif, sizeof pat->motif);
    if (riff_find(form, ID_RIFF, DMUS_FOURCC_BAND_FORM, &h)) {
        HRESULT hr = band_load(&h, src, &pat->band);
        if (FAILED(hr))
            return hr;
    }
    /* a pattern track keeps its parts here, in front of what uses them */
    struct part_ref **tail = &pat->refs;
    u32 pos = 0;
    while (riff_next(form, &pos, &item)) {
        HRESULT hr = S_OK;
        if (item.id == ID_LIST && item.type == DMUS_FOURCC_PART_LIST)
            hr = read_part(s, &item);
        else if (item.id == ID_LIST && item.type == DMUS_FOURCC_PARTREF_LIST)
            hr = read_ref(s, pat, &tail, &item);
        if (FAILED(hr))
            return hr;
    }
    if (pat->nrefs > s->max_refs)
        s->max_refs = pat->nrefs;
    return S_OK;
}

static HRESULT read_score(struct score *s, const struct chunk *form, IStream *src)
{
    struct chunk c;
    DMUS_IO_STYLE io;
    if (!riff_find(form, DMUS_FOURCC_STYLE_CHUNK, 0, &c) || c.size < sizeof io)
        return DMUS_E_INVALIDFILE;
    chunk_get(&c, &io, sizeof io);
    s->tempo = io.dblTempo;
    s->sig = (DMUS_TIMESIGNATURE){ 0, io.timeSig.bBeatsPerMeasure, io.timeSig.bBeat, io.timeSig.wGridsPerBeat };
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
        s->npatterns++;
        HRESULT hr = read_pattern(s, pat, &c, src);
        if (FAILED(hr))
            return hr;
    }
    return S_OK;
}

HRESULT score_load(const struct chunk *form, IStream *src, struct score **out)
{
    struct score *s = mem_alloc(sizeof *s);
    *out = NULL;
    if (!s)
        return E_OUTOFMEMORY;
    s->ref = 1;
    HRESULT hr = read_score(s, form, src);
    if (FAILED(hr))
        score_drop(s);
    else
        *out = s;
    return hr;
}
