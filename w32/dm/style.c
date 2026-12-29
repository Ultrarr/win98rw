/* DMIME.DLL: style objects (CLSID_DirectMusicStyle): patterns (pattern.c,
 * played by player.c), motifs as segments, bands, chord maps.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "pattern.h"

struct style {
    IDirectMusicStyle8 iface;
    LONG ref;
    struct dmobj o;
    struct score *score;                /* NULL: nothing loaded yet */
    IDirectMusicBand **bands;           /* in the order of the file */
    u32 nbands;
    IDirectMusicChordMap **maps;        /* in the order of the file */
    u32 nmaps;
};
static struct style *st(IDirectMusicStyle8 *t) { return (struct style *)t; }

static const struct com_if st_ifs[] = {
    { &IID_IDirectMusicStyle, 0 }, { &IID_IDirectMusicStyle8, 0 },
    DMOBJ_IFS(struct style, o), { NULL, 0 },
};
static void drop_bands(IDirectMusicBand **bands, u32 n)
{
    while (n--)
        com_drop(bands[n]);
    mem_free(bands);
}
static void drop_maps(IDirectMusicChordMap **maps, u32 n)
{
    while (n--)
        com_drop(maps[n]);
    mem_free(maps);
}
static void st_end(struct style *s)
{
    drop_maps(s->maps, s->nmaps);
    score_drop(s->score);
    drop_bands(s->bands, s->nbands);
}
COM_OBJECT(st, IDirectMusicStyle8, struct style)

static HRESULT WINAPI st_signature(IDirectMusicStyle8 *t, DMUS_TIMESIGNATURE *sig)
{
    if (!sig)
        return E_POINTER;
    if (!st(t)->score)
        return DMUS_E_NOT_INIT;
    *sig = st(t)->score->sig;
    return S_OK;
}
static HRESULT WINAPI st_tempo(IDirectMusicStyle8 *t, double *tempo)
{
    if (!tempo)
        return E_POINTER;
    if (!st(t)->score)
        return DMUS_E_NOT_INIT;
    *tempo = st(t)->score->tempo;
    return S_OK;
}

static const struct pattern *first(const struct style *s) { return s->score ? s->score->patterns : NULL; }

static HRESULT WINAPI st_pattern(IDirectMusicStyle8 *t, DWORD i, DWORD type, WCHAR *name)
{
    if (!name)
        return E_POINTER;
    if (type > 1)
        return E_INVALIDARG;
    for (const struct pattern *p = first(st(t)); p; p = p->next)
        if ((DWORD)is_motif(p) == type && !i--) {
            wcopy(name, p->name, DMUS_MAX_NAME);
            return S_OK;
        }
    return S_FALSE;
}
static HRESULT WINAPI st_enummotif(IDirectMusicStyle8 *t, DWORD i, WCHAR *name) { return st_pattern(t, i, 1, name); }

/* A motif as a segment of its own: its band, if it has one, a tick ahead
 * of what the motif track plays. */
static HRESULT motif_segment(struct score *score, const struct pattern *p, IDirectMusicSegment **out)
{
    IDirectMusicSegment *s;
    HRESULT hr = seg_create(&IID_IDirectMusicSegment, (void **)&s);
    if (FAILED(hr))
        return hr;
    struct seg *seg = seg_from(s);
    const DMUS_IO_MOTIFSETTINGS *m = &p->motif;
    seg->length = p->length;
    seg->repeats = m->dwRepeats;
    seg->resolution = m->dwResolution;
    if (m->mtPlayStart > 0 && m->mtPlayStart < p->length)
        seg->start = m->mtPlayStart;
    if (m->mtLoopStart >= 0 && m->mtLoopEnd > m->mtLoopStart && m->mtLoopEnd <= p->length) {
        seg->loop_start = m->mtLoopStart;
        seg->loop_end = m->mtLoopEnd;
    }
    wcopy(seg->o.desc.wszName, p->name, DMUS_MAX_NAME);
    seg->o.desc.dwValidData |= DMUS_OBJ_NAME;
    IDirectMusicTrack *tracks[2] = { p->band ? band_track(p->band, -64, 0) : NULL, motif_track(score, p) };
    if (!tracks[1] || (p->band && !tracks[0]))
        hr = E_OUTOFMEMORY;
    for (u32 i = 0; i < 2; i++) {
        if (tracks[i] && SUCCEEDED(hr))
            hr = IDirectMusicSegment_InsertTrack(s, tracks[i], 1);
        com_drop(tracks[i]);
    }
    if (FAILED(hr))
        IDirectMusicSegment_Release(s);
    else
        *out = s;
    return hr;
}
/* what is not there is S_FALSE and leaves the pointer alone, as in SE */
static HRESULT WINAPI st_motif(IDirectMusicStyle8 *t, WCHAR *name, IDirectMusicSegment **s)
{
    if (!name || !s)
        return E_POINTER;
    for (const struct pattern *p = first(st(t)); p; p = p->next)
        if (is_motif(p) && wieq(p->name, name))
            return motif_segment(st(t)->score, p, s);
    return S_FALSE;
}

/* SE lists the bands from the last in the file to the first */
static HRESULT WINAPI st_enumband(IDirectMusicStyle8 *t, DWORD i, WCHAR *name)
{
    struct style *s = st(t);
    if (!name)
        return E_POINTER;
    if (i >= s->nbands)
        return S_FALSE;
    wcopy(name, band_name(s->bands[s->nbands - 1 - i]), DMUS_MAX_NAME);
    return S_OK;
}
static HRESULT WINAPI st_band(IDirectMusicStyle8 *t, WCHAR *name, IDirectMusicBand **b)
{
    struct style *s = st(t);
    if (!name || !b)
        return E_POINTER;
    for (u32 i = s->nbands; i--;)
        if (wieq(band_name(s->bands[i]), name)) {
            *b = com_ref(s->bands[i]);
            return S_OK;
        }
    return S_FALSE;
}
static HRESULT WINAPI st_default(IDirectMusicStyle8 *t, IDirectMusicBand **b)
{
    if (!b)
        return E_POINTER;
    if (!st(t)->nbands)
        return S_FALSE;
    *b = com_ref(st(t)->bands[0]);
    return S_OK;
}

static HRESULT WINAPI st_enummap(IDirectMusicStyle8 *t, DWORD i, WCHAR *name)
{
    struct style *s = st(t);
    if (!name)
        return E_POINTER;
    if (i >= s->nmaps)
        return S_FALSE;
    wcopy(name, chordmap_name(s->maps[i]), DMUS_MAX_NAME);
    return S_OK;
}
static HRESULT WINAPI st_map(IDirectMusicStyle8 *t, WCHAR *name, IDirectMusicChordMap **m)
{
    struct style *s = st(t);
    if (!name || !m)
        return E_POINTER;
    for (u32 i = 0; i < s->nmaps; i++)
        if (wieq(chordmap_name(s->maps[i]), name)) {
            *m = com_ref(s->maps[i]);
            return S_OK;
        }
    return S_FALSE;
}
static HRESULT WINAPI st_default_map(IDirectMusicStyle8 *t, IDirectMusicChordMap **m)
{
    if (!m)
        return E_POINTER;
    if (!st(t)->nmaps)
        return S_FALSE;
    *m = com_ref(st(t)->maps[0]);
    return S_OK;
}

/* the shortest and longest pattern a command could play; only grooves
 * have a level */
static HRESULT WINAPI st_length(IDirectMusicStyle8 *t, DWORD type, DWORD level, DWORD *lo, DWORD *hi)
{
    if (!lo || !hi)
        return E_POINTER;
    *lo = *hi = 0;
    u32 emb = emb_of((BYTE)type);
    for (const struct pattern *p = first(st(t)); p; p = p->next) {
        if (p->h.wEmbellishment != emb || (type && !emb) ||
            (!emb && (level < p->h.bGrooveBottom || level > p->h.bGrooveTop)))
            continue;
        DWORD n = p->h.wNbrMeasures;
        if (!*lo || n < *lo)
            *lo = n;
        if (n > *hi)
            *hi = n;
    }
    return *hi ? S_OK : S_FALSE;
}
static const IDirectMusicStyle8Vtbl st_vt = {
    st_qi, st_addref, st_release, st_band, st_enumband, st_default, st_enummotif, st_motif,
    st_default_map, st_enummap, st_map, st_signature, st_length, st_tempo, st_pattern,
};
struct score *style_score(IDirectMusicStyle *s)
{
    return s && s->lpVtbl == (const IDirectMusicStyleVtbl *)&st_vt ? ((struct style *)s)->score : NULL;
}

/* ------------------------------------------------------------ loading */

static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    if (!riff_open(mem, size, &c) || c.id != ID_RIFF || c.type != DMUS_FOURCC_STYLE_FORM)
        return DMUS_E_UNSUPPORTED_STREAM;
    desc_from_riff(&c, d);
    return S_OK;
}

static HRESULT read_bands(const struct chunk *form, IStream *src, IDirectMusicBand ***out, u32 *n)
{
    struct chunk c;
    u32 pos = 0, count = 0;
    while (riff_next(form, &pos, &c))
        count += c.id == ID_RIFF && c.type == DMUS_FOURCC_BAND_FORM;
    *n = 0;
    if (!(*out = mem_alloc(count * sizeof **out + 1)))
        return E_OUTOFMEMORY;
    pos = 0;
    while (riff_next(form, &pos, &c))
        if (c.id == ID_RIFF && c.type == DMUS_FOURCC_BAND_FORM) {
            HRESULT hr = band_load(&c, src, &(*out)[*n]);
            if (FAILED(hr))
                return hr;
            ++*n;
        }
    return S_OK;
}

/* The chord maps a style names. One whose file is missing is left out:
 * the style plays without it. */
static HRESULT read_maps(const struct chunk *form, IStream *src, IDirectMusicChordMap ***out, u32 *n)
{
    struct chunk list, c;
    u32 pos = 0;
    *n = 0;
    *out = NULL;
    if (!riff_find(form, ID_LIST, DMUS_FOURCC_STYLE_PERS_REF_LIST, &list))
        return S_OK;
    while (riff_next(&list, &pos, &c)) {
        IDirectMusicChordMap *m = NULL;
        if (c.id != ID_LIST || c.type != DMUS_FOURCC_REF_LIST)
            continue;
        /* load_reference looks for the list inside an item */
        struct chunk item = { ID_LIST, 0, c.size + 12, c.data - 12 };
        if (FAILED(load_reference(src, &item, &CLSID_DirectMusicChordMap, &IID_IDirectMusicChordMap, (void **)&m)))
            continue;
        IDirectMusicChordMap **more = mem_grow(*out, (*n + 1) * sizeof *more);
        if (!more) {
            com_drop(m);
            return E_OUTOFMEMORY;
        }
        *out = more;
        more[(*n)++] = m;
    }
    return S_OK;
}

/* A style that fails to load stays what it was; what plays from the old
 * one keeps it. */
static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    struct style *s = of;
    struct chunk c;
    struct score *score;
    IDirectMusicBand **bands;
    IDirectMusicChordMap **maps = NULL;
    u32 n, nmaps = 0;
    if (!riff_open(*mem, size, &c) || c.id != ID_RIFF || c.type != DMUS_FOURCC_STYLE_FORM)
        return DMUS_E_INVALIDFILE;
    HRESULT hr = score_load(&c, src, &score);
    if (FAILED(hr))
        return hr;
    hr = read_bands(&c, src, &bands, &n);
    if (SUCCEEDED(hr))
        hr = read_maps(&c, src, &maps, &nmaps);
    if (FAILED(hr)) {
        score_drop(score);
        drop_bands(bands, bands ? n : 0);
        drop_maps(maps, nmaps);
        return hr;
    }
    st_end(s);
    s->score = score;
    s->bands = bands;
    s->nbands = n;
    s->maps = maps;
    s->nmaps = nmaps;
    desc_from_riff(&c, &s->o.desc);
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
