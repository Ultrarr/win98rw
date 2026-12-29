/* DMIME.DLL: chord maps (CLSID_DirectMusicChordMap) from the files of
 * DirectX 7 and 8 ('DMPR') and of the first DirectMusic ('REPs').
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "chordmap.h"

static struct cmap *cm(IDirectMusicChordMap *t) { return (struct cmap *)t; }

static const struct com_if cm_ifs[] = {
    { &IID_IDirectMusicChordMap, 0 }, DMOBJ_IFS(struct cmap, o), { NULL, 0 },
};
static void cm_clear(struct cmap *m)
{
    mem_free(m->palette);
    mem_free(m->chords);
    mem_free(m->entries);
    mem_free(m->links);
    mem_free(m->signs);
    m->palette = m->chords = NULL;
    m->entries = NULL;
    m->links = NULL;
    m->signs = NULL;
    m->npalette = m->nentries = m->nlinks = m->nsigns = 0;
    m->scale = 0;
}
static void cm_end(struct cmap *m) { cm_clear(m); }
COM_OBJECT(cm, IDirectMusicChordMap, struct cmap)
COM_GET(cm_scale, IDirectMusicChordMap, DWORD, cm(t)->scale)

static const IDirectMusicChordMapVtbl cm_vt = { cm_qi, cm_addref, cm_release, cm_scale };
struct cmap *cmap_from(IDirectMusicChordMap *m) { return m && m->lpVtbl == &cm_vt ? cm(m) : NULL; }

const WCHAR *chordmap_name(IDirectMusicChordMap *m)
{
    return cmap_from(m) ? cm(m)->o.desc.wszName : L"";
}

/* one more element of an array; NULL: no memory */
static void *more(void **a, u32 *n, u32 size)
{
    void *p = *n < 0x7fffffffu / size - 1 ? mem_grow(*a, (*n + 1) * size) : NULL;
    if (!p)
        return NULL;
    *a = p;
    return (u8 *)p + (*n)++ * size;
}

static HRESULT add_link(struct cmap *m, u32 weight, u32 min, u32 max, u32 to)
{
    struct harmony_link *l = more((void **)&m->links, &m->nlinks, sizeof *l);
    if (!l)
        return E_OUTOFMEMORY;
    *l = (struct harmony_link){ weight, min, max, to };
    m->entries[m->nentries - 1].nlinks++;
    return S_OK;
}
static HRESULT add_entry(struct cmap *m, const DMUS_CHORD_KEY *k, u32 flags, u32 id, u16 **ids)
{
    DMUS_CHORD_KEY *chords = mem_grow(m->chords, (m->nentries + 1) * sizeof *chords);
    if (chords)
        m->chords = chords;
    u16 *more_ids = mem_grow(*ids, (m->nentries + 1) * sizeof **ids);
    if (more_ids)
        *ids = more_ids;
    struct harmony_entry *e = chords && more_ids ? more((void **)&m->entries, &m->nentries, sizeof *e) : NULL;
    if (!e)
        return E_OUTOFMEMORY;
    chords[m->nentries - 1] = *k;
    more_ids[m->nentries - 1] = id;
    *e = (struct harmony_entry){ k->SubChordList[0].dwChordPattern, m->nlinks, 0, k->SubChordList[0].bChordRoot, flags };
    return S_OK;
}
/* links name the entries by their identifiers; those that lead nowhere go */
static void resolve(struct cmap *m, const u16 *ids)
{
    u32 n = 0;
    for (u32 i = 0; i < m->nentries; i++) {
        struct harmony_entry *e = &m->entries[i];
        u32 from = e->first, count = e->nlinks;
        e->first = n;
        e->nlinks = 0;
        for (u32 k = from; k < from + count; k++)
            for (u32 to = 0; to < m->nentries; to++)
                if (ids[to] == m->links[k].to) {
                    m->links[n] = m->links[k];
                    m->links[n++].to = to;
                    e->nlinks++;
                    break;
                }
    }
}
static void key_init(const struct cmap *m, DMUS_CHORD_KEY *k)
{
    memset(k, 0, sizeof *k);
    k->dwScale = m->scale & 0xFFFFFF;
    k->bKey = m->scale >> 24;
}

/* ------------------------------------------------------------ 'DMPR' */

struct reader {
    struct cmap *m;
    struct chunk subs;                  /* 'chdt' */
    u32 stride;
    u16 *ids;                           /* of the entries */
};

static HRESULT read_chord(const struct reader *r, const struct chunk *list, DMUS_CHORD_KEY *k)
{
    struct chunk c;
    key_init(r->m, k);
    if (riff_find(list, DMUS_FOURCC_CHORDNAME_CHUNK, 0, &c)) {
        chunk_get(&c, k->wszName, sizeof k->wszName);
        k->wszName[15] = 0;
    }
    if (!riff_find(list, DMUS_FOURCC_SUBCHORDID_CHUNK, 0, &c) || c.size < 2)
        return DMUS_E_INVALIDFILE;
    for (u32 i = 0; i < c.size / 2 && i < 4; i++) {
        u32 at = 2 + rd16(c.data + i * 2) * r->stride;
        DMUS_IO_CHORDMAP_SUBCHORD s = { 0 };
        if (at > r->subs.size || r->subs.size - at < r->stride)
            return DMUS_E_INVALIDFILE;
        memcpy(&s, r->subs.data + at, r->stride < sizeof s ? r->stride : sizeof s);
        k->SubChordList[k->bSubChordCount++] = (DMUS_SUBCHORD){ s.dwChordPattern, s.dwScalePattern, s.dwInvertPattern,
                                                               s.dwLevels, s.bChordRoot, s.bScaleRoot };
    }
    return S_OK;
}
#define CHORD_LIST FCC('c', 'h', 'r', 'd')
static int is_list(const struct chunk *c, u32 type) { return c->id == ID_LIST && c->type == type; }

static HRESULT read_palette(struct reader *r, const struct chunk *list)
{
    struct chunk c;
    u32 pos = 0;
    while (riff_next(list, &pos, &c)) {
        if (!is_list(&c, CHORD_LIST))
            continue;
        DMUS_CHORD_KEY *k = more((void **)&r->m->palette, &r->m->npalette, sizeof *k);
        HRESULT hr = k ? read_chord(r, &c, k) : E_OUTOFMEMORY;
        if (FAILED(hr))
            return hr;
    }
    return S_OK;
}
static HRESULT read_graph(struct reader *r, const struct chunk *list)
{
    struct chunk entry, c;
    u32 pos = 0;
    while (riff_next(list, &pos, &entry)) {
        DMUS_IO_CHORDENTRY h = { 0 };
        DMUS_CHORD_KEY k;
        if (!is_list(&entry, DMUS_FOURCC_CHORDENTRY_LIST))
            continue;
        if (!riff_find(&entry, DMUS_FOURCC_CHORDENTRY_CHUNK, 0, &c) || c.size < 6)
            return DMUS_E_INVALIDFILE;
        chunk_get(&c, &h, sizeof h);
        if (!riff_find(&entry, ID_LIST, CHORD_LIST, &c))
            return DMUS_E_INVALIDFILE;
        HRESULT hr = read_chord(r, &c, &k);
        if (SUCCEEDED(hr))
            hr = add_entry(r->m, &k, h.dwFlags, h.wConnectionID, &r->ids);
        if (FAILED(hr))
            return hr;
        if (!riff_find(&entry, DMUS_FOURCC_NEXTCHORDSEQ_CHUNK, 0, &c) || c.size < 2)
            continue;
        u32 size = rd16(c.data);
        if (size < 12)
            continue;
        for (u32 at = 2; at + size <= c.size; at += size) {
            const u8 *l = c.data + at;
            hr = add_link(r->m, rd16(l + 4), rd16(l + 6), rd16(l + 8), rd16(l + 10));
            if (FAILED(hr))
                return hr;
        }
    }
    return S_OK;
}
static HRESULT read_signs(struct reader *r, const struct chunk *list)
{
    struct chunk item, c, cade;
    u32 pos = 0;
    while (riff_next(list, &pos, &item)) {
        if (!is_list(&item, DMUS_FOURCC_SIGNPOSTITEM_LIST))
            continue;
        struct signpost *s = more((void **)&r->m->signs, &r->m->nsigns, sizeof *s);
        if (!s)
            return E_OUTOFMEMORY;
        if (!riff_find(&item, FCC('s', 'p', 's', 'h'), 0, &c) || c.size < 4 ||
            !riff_find(&item, ID_LIST, CHORD_LIST, &cade))
            return DMUS_E_INVALIDFILE;
        s->chords = rd32(c.data);
        DWORD flags = c.size >= 8 ? rd32(c.data + 4) : 0;
        HRESULT hr = read_chord(r, &cade, &s->chord);
        u32 cp = 0, want = !!(flags & DMUS_SPOSTCADENCEF_1) + !!(flags & DMUS_SPOSTCADENCEF_2);
        if (SUCCEEDED(hr) && riff_find(&item, ID_LIST, DMUS_FOURCC_CADENCE_LIST, &cade))
            while (SUCCEEDED(hr) && s->cadences < want && riff_next(&cade, &cp, &c))
                if (is_list(&c, CHORD_LIST))
                    hr = read_chord(r, &c, &s->cad[s->cadences++]);
        if (FAILED(hr))
            return hr;
    }
    return S_OK;
}

static HRESULT load_form(struct cmap *m, const struct chunk *form)
{
    static const struct {
        u32 type;
        HRESULT (*read)(struct reader *r, const struct chunk *list);
    } part[] = {
        { DMUS_FOURCC_CHORDPALETTE_LIST, read_palette },
        { DMUS_FOURCC_CHORDMAP_LIST, read_graph },
        { DMUS_FOURCC_SIGNPOST_LIST, read_signs },
    };
    struct reader r = { .m = m };
    struct chunk c;
    DMUS_IO_CHORDMAP h = { .dwFlags = 0 };
    if (!riff_find(form, DMUS_FOURCC_IOCHORDMAP_CHUNK, 0, &c) || c.size < offsetof(DMUS_IO_CHORDMAP, dwFlags))
        return DMUS_E_INVALIDFILE;
    chunk_get(&c, &h, sizeof h);
    m->scale = h.dwScalePattern;
    if (riff_find(form, FCC('c', 'h', 'd', 't'), 0, &r.subs) && r.subs.size > 2)
        r.stride = rd16(r.subs.data);
    if (r.stride < offsetof(DMUS_IO_CHORDMAP_SUBCHORD, wCFlags))
        return DMUS_E_INVALIDFILE;
    HRESULT hr = S_OK;
    for (u32 i = 0; i < sizeof part / sizeof part[0] && SUCCEEDED(hr); i++)
        if (riff_find(form, ID_LIST, part[i].type, &c))
            hr = part[i].read(&r, &c);
    if (SUCCEEDED(hr))
        resolve(m, r.ids);
    mem_free(r.ids);
    return hr;
}

/* ------------------------------------------------------------ 'REPs' */

/* The first DirectMusic's chord maps are not described anywhere. This is
 * what the file of the DirectX 8 SDK shows. Sizes are big-endian, the rest
 * is little-endian. After the header come the 24 chords of the palette,
 * then the chunks 'NECs' (a chord of the graph, with its links in 'LXNs')
 * and 'PNSs' (a signpost). A chord takes 42 bytes: the pattern, the name
 * in ANSI at 4, the root at 17, the scale's pattern at 26. */
enum { OLD_CHORD = 42, OLD_PALETTE = 160 };
#define OLD_FORM FCC('R', 'E', 'P', 's')
static int is_old(const u8 *p, u32 size)
{
    return size >= OLD_PALETTE + 24 * OLD_CHORD && rd32(p) == OLD_FORM;
}

static void old_chord(const struct cmap *m, const u8 *p, DMUS_CHORD_KEY *k)
{
    char name[9] = "";
    key_init(m, k);
    memcpy(name, p + 4, 8);
    atow(k->wszName, name, 16);
    k->bSubChordCount = 1;
    k->SubChordList[0] = (DMUS_SUBCHORD){ rd32(p), rd32(p + 26), 0xFFFFFF, 0xFFFFFFFF, p[17], 0 };
}
static void old_name(const u8 *p, DMUS_OBJECTDESC *d)
{
    char name[21] = "";
    memcpy(name, p + 32, 20);
    atow(d->wszName, name, DMUS_MAX_NAME);
    d->dwValidData |= DMUS_OBJ_NAME;
}

static HRESULT load_old(struct cmap *m, const u8 *p, u32 size)
{
    u16 *ids = NULL;
    HRESULT hr = S_OK;
    DMUS_CHORD_KEY k;
    m->scale = rd32(p + 28) & 0xFFFFFF;
    if (!(m->palette = mem_alloc(24 * sizeof *m->palette)))
        return E_OUTOFMEMORY;
    for (m->npalette = 0; m->npalette < 24; m->npalette++)
        old_chord(m, p + OLD_PALETTE + m->npalette * OLD_CHORD, &m->palette[m->npalette]);
    /* what is between the palette and the graph has no size of its own */
    u32 at = OLD_PALETTE + 24 * OLD_CHORD;
    while (at + 8 <= size && rd32(p + at) != FCC('N', 'E', 'C', 's') && rd32(p + at) != FCC('P', 'N', 'S', 's'))
        at++;
    for (u32 n; SUCCEEDED(hr) && at + 8 <= size; at += 8 + n) {
        const u8 *c = p + at + 8;
        n = be32(p + at + 4);
        if (n > size - at - 8)
            break;
        if (rd32(p + at) == FCC('N', 'E', 'C', 's') && n >= 48) {
            old_chord(m, c + 8, &k);
            hr = add_entry(m, &k, rd32(c + 42), rd16(c + 46), &ids);
            if (n >= 60 && rd32(c + 48) == FCC('L', 'X', 'N', 's'))
                for (u32 l = 60; SUCCEEDED(hr) && l + 16 <= n; l += 16)
                    hr = add_link(m, rd16(c + l + 4), rd16(c + l + 6), rd16(c + l + 8), rd16(c + l + 10));
        } else if (rd32(p + at) == FCC('P', 'N', 'S', 's') && n >= 138) {
            struct signpost *s = more((void **)&m->signs, &m->nsigns, sizeof *s);
            if (!s) {
                hr = E_OUTOFMEMORY;
                break;
            }
            u32 flags = rd32(c + 134);
            s->chords = rd32(c + 130);
            old_chord(m, c + 12, &s->chord);
            for (u32 i = 0; i < 2; i++)
                if (flags & (DMUS_SPOSTCADENCEF_1 << i))
                    old_chord(m, c + 12 + (i + 1) * OLD_CHORD, &s->cad[s->cadences++]);
        }
    }
    if (SUCCEEDED(hr))
        resolve(m, ids);
    mem_free(ids);
    return hr;
}

/* ------------------------------------------------------------ loading */

static void name_of(const struct chunk *form, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    desc_from_riff(form, d);
    if (!(d->dwValidData & DMUS_OBJ_NAME) && riff_find(form, DMUS_FOURCC_IOCHORDMAP_CHUNK, 0, &c)) {
        WCHAR name[20] = { 0 };
        chunk_get(&c, name, sizeof name);
        name[19] = 0;
        wcopy(d->wszName, name, DMUS_MAX_NAME);
        d->dwValidData |= DMUS_OBJ_NAME;
    }
}
static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    if (is_old(mem, size)) {
        old_name(mem, d);
        return S_OK;
    }
    if (!riff_open(mem, size, &c) || c.id != ID_RIFF || c.type != DMUS_FOURCC_CHORDMAP_FORM)
        return DMUS_E_UNSUPPORTED_STREAM;
    name_of(&c, d);
    return S_OK;
}
static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    struct cmap *m = of;
    struct chunk c;
    HRESULT hr;
    cm_clear(m);
    if (is_old(*mem, size)) {
        old_name(*mem, &m->o.desc);
        hr = load_old(m, *mem, size);
    } else if (!riff_open(*mem, size, &c) || c.id != ID_RIFF || c.type != DMUS_FOURCC_CHORDMAP_FORM)
        return DMUS_E_UNSUPPORTED_STREAM;
    else {
        name_of(&c, &m->o.desc);
        hr = load_form(m, &c);
    }
    if (FAILED(hr))
        cm_clear(m);
    return hr;
}
static const struct dmobj_kind cm_kind = { &CLSID_DirectMusicChordMap, 0, parse, load };

HRESULT chordmap_create(REFIID r, void **out)
{
    struct cmap *m = mem_alloc(sizeof *m);
    if (!m)
        return E_OUTOFMEMORY;
    m->iface.lpVtbl = (IDirectMusicChordMapVtbl *)&cm_vt;
    dmobj_init(&m->o, m, &cm_kind);
    m->ref = 1;
    com_add();
    HRESULT hr = cm_qi(&m->iface, r, out);
    cm_release(&m->iface);
    return hr;
}
