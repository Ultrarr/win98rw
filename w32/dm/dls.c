/* DLS collections (CLSID_DirectMusicCollection: IDirectMusicCollection,
 * IDirectMusicObject, IPersistStream) and their instruments, from DLS
 * Level 1 and Level 2 files (RIFF 'DLS ': colh, lins/ins/lrgn/rgn(2)/
 * lart(lar2)/art1(art2), ptbl, wvpl/wave), and the download buffers the
 * ports give to the synthesizer. The default GM collection, when no
 * GM.DLS is installed, is an empty collection whose instruments download
 * as nothing: the synthesizer then plays its built-in set.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmusic.h"
#include <dls2.h>

static struct coll *co(IDirectMusicCollection *t) { return (struct coll *)t; }

static void c_end(struct coll *c)
{
    mem_free(c->mem);
    mem_free(c->inst);
    mem_free(c->wave);
    c->mem = NULL;
    c->inst = NULL;
    c->wave = NULL;
    c->ninst = c->nwave = 0;
}

/* ------------------------------------------------------ instruments */

static const IDirectMusicInstrumentVtbl instr_vt;

struct instr *instr_from(IDirectMusicInstrument *i)
{
    return i && i->lpVtbl == (IDirectMusicInstrumentVtbl *)&instr_vt ? (struct instr *)i : NULL;
}

static struct instr *in(IDirectMusicInstrument *t) { return (struct instr *)t; }
static const struct com_if i_ifs[] = { { &IID_IDirectMusicInstrument, 0 }, { NULL, 0 } };
static void i_end(struct instr *i) { com_drop(i->c); }
COM_OBJECT(i, IDirectMusicInstrument, struct instr)
COM_GET(i_getpatch, IDirectMusicInstrument, DWORD, in(t)->patch)
static HRESULT WINAPI i_setpatch(IDirectMusicInstrument *t, DWORD p)
{
    if ((p & 0x7F808080) != 0 && (p & ~(F_INSTRUMENT_DRUMS | 0x7F7F7F)))
        return DMUS_E_INVALIDPATCH;
    in(t)->patch = p;
    return S_OK;
}
static const IDirectMusicInstrumentVtbl instr_vt = { i_qi, i_addref, i_release, i_getpatch, i_setpatch };

static HRESULT instr_new(struct coll *c, u32 index, u32 patch, IDirectMusicInstrument **o)
{
    struct instr *i = mem_alloc(sizeof *i);
    if (!i)
        return E_OUTOFMEMORY;
    i->iface.lpVtbl = (IDirectMusicInstrumentVtbl *)&instr_vt;
    i->ref = 1;
    i->c = com_ref(c);
    i->index = index;
    i->patch = patch;
    com_add();
    *o = &i->iface;
    return S_OK;
}

/* ------------------------------------------------------- collection */

static const struct com_if c_ifs[] = {
    { &IID_IDirectMusicCollection, 0 }, DMOBJ_IFS(struct coll, o), { NULL, 0 },
};
COM_OBJECT(c, IDirectMusicCollection, struct coll)

static int gm_patch(u32 p)                  /* bank 0 (melodic or drums) */
{
    return !(p & 0x7F7F00);
}

static HRESULT WINAPI c_getinst(IDirectMusicCollection *t, DWORD patch, IDirectMusicInstrument **o)
{
    struct coll *c = co(t);
    if (!o)
        return E_POINTER;
    *o = NULL;
    for (u32 i = 0; i < c->ninst; i++)
        if (c->inst[i].patch == patch)
            return instr_new(c, i, patch, o);
    if (c->builtin && gm_patch(patch))
        return instr_new(c, ~0u, patch, o);
    return DMUS_E_INVALIDPATCH;
}

static HRESULT WINAPI c_enuminst(IDirectMusicCollection *t, DWORD i, DWORD *patch, LPWSTR name, DWORD n)
{
    struct coll *c = co(t);
    if (!patch)
        return E_POINTER;
    if (c->builtin) {
        if (i > 128)
            return S_FALSE;
        *patch = i < 128 ? i : F_INSTRUMENT_DRUMS;
        if (name && n)
            name[0] = 0;
        return S_OK;
    }
    if (i >= c->ninst)
        return S_FALSE;
    *patch = c->inst[i].patch;
    if (name && n)
        wcopy(name, c->inst[i].name, n);
    return S_OK;
}

static const IDirectMusicCollectionVtbl coll_vt = { c_qi, c_addref, c_release, c_getinst, c_enuminst };

/* -------------------------------------------------- loading a file */

/* the descriptor of a DLS file */
static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk dls, id;
    if (!riff_open(mem, size, &dls) || dls.type != FOURCC_DLS)
        return DMUS_E_NOTADLSCOL;
    desc_from_riff(&dls, d);
    if (riff_find(&dls, FOURCC_DLID, 0, &id) && id.size >= sizeof(GUID)) {
        memcpy(&d->guidObject, id.data, sizeof(GUID));
        d->dwValidData |= DMUS_OBJ_OBJECT;
    }
    return S_OK;
}

/* the instruments and waves of the file in c->mem */
static HRESULT coll_index(struct coll *c)
{
    struct chunk dls, ch;
    HRESULT hr = parse(c->mem, c->size, &c->o.desc);
    if (FAILED(hr))
        return hr;
    riff_open(c->mem, c->size, &dls);
    struct chunk lins, ptbl, wvpl;
    if (!riff_find(&dls, ID_LIST, FOURCC_LINS, &lins))
        return DMUS_E_NOTADLSCOL;
    u32 n = 0, pos = 0;
    while (riff_next(&lins, &pos, &ch))
        n += ch.id == ID_LIST && ch.type == FOURCC_INS;
    c->inst = mem_alloc((n ? n : 1) * sizeof *c->inst);
    if (!c->inst)
        return E_OUTOFMEMORY;
    pos = 0;
    while (riff_next(&lins, &pos, &ch)) {
        if (ch.id != ID_LIST || ch.type != FOURCC_INS)
            continue;
        struct cinst *ci = &c->inst[c->ninst];
        struct chunk h, info;
        if (!riff_find(&ch, FOURCC_INSH, 0, &h) || h.size < sizeof(INSTHEADER))
            continue;
        INSTHEADER ih;
        chunk_get(&h, &ih, sizeof ih);
        u32 bank = ih.Locale.ulBank;
        ci->patch = ((bank >> 8) & 0x7F) << 16 | (bank & 0x7F) << 8 | (ih.Locale.ulInstrument & 0x7F) |
                    (bank & F_INSTRUMENT_DRUMS);
        ci->ins = ch;
        if (riff_find(&ch, ID_LIST, FCC('I', 'N', 'F', 'O'), &info))
            info_name(&info, ci->name, 64);
        c->ninst++;
    }
    /* the wave pool, in the pool table's order */
    if (riff_find(&dls, FOURCC_PTBL, 0, &ptbl) && riff_find(&dls, ID_LIST, FOURCC_WVPL, &wvpl) &&
        ptbl.size >= sizeof(POOLTABLE)) {
        POOLTABLE pt;
        chunk_get(&ptbl, &pt, sizeof pt);
        u32 cues = pt.cCues, max = (ptbl.size - pt.cbSize) / sizeof(POOLCUE);
        if (pt.cbSize > ptbl.size)
            cues = 0;
        if (cues > max)
            cues = max;
        c->wave = mem_alloc((cues ? cues : 1) * sizeof *c->wave);
        if (!c->wave)
            return E_OUTOFMEMORY;
        for (u32 i = 0; i < cues; i++) {
            u32 off = rd32(ptbl.data + pt.cbSize + i * sizeof(POOLCUE));
            struct chunk all = { 0, 0, wvpl.size, wvpl.data };
            u32 p = off;
            struct chunk w;
            if (off < wvpl.size && riff_next(&all, &p, &w) && w.id == ID_LIST && w.type == FOURCC_wave)
                c->wave[i] = w;
            c->nwave = i + 1;
        }
    }
    c->o.desc.guidClass = CLSID_DirectMusicCollection;
    c->o.desc.dwValidData |= DMUS_OBJ_CLASS | DMUS_OBJ_LOADED;
    return S_OK;
}

static HRESULT load(void *of, u8 **mem, u32 size, IStream *s)
{
    struct coll *c = of;
    c_end(c);
    c->builtin = 0;
    c->mem = *mem;
    c->size = size;
    *mem = NULL;
    HRESULT hr = coll_index(c);
    if (hr != S_OK)
        c_end(c);
    return hr;
}
static const struct dmobj_kind coll_kind = { &CLSID_DirectMusicCollection, DMUS_E_CHUNKNOTFOUND, parse, load };

HRESULT collection_create(REFIID r, void **o)
{
    struct coll *c = mem_alloc(sizeof *c);
    if (!c)
        return E_OUTOFMEMORY;
    c->iface.lpVtbl = (IDirectMusicCollectionVtbl *)&coll_vt;
    dmobj_init(&c->o, c, &coll_kind);
    c->ref = 1;
    /* until something is loaded, this is the built-in GM set (what the
     * loader hands out for GUID_DefaultGMCollection without a GM.DLS) */
    c->builtin = 1;
    com_add();
    HRESULT hr = c_qi(&c->iface, r, o);
    c_release(&c->iface);
    return hr;
}

/* --------------------------------------------- download buffers */

struct bld {
    u8 *mem;
    u32 size, cap, n;
    u32 off[1024];
};

static u32 add(struct bld *b, const void *d, u32 len)
{
    if (b->n >= 1024)
        return 0;
    u32 at = (b->size + 3) & ~3u;
    if (at + len > b->cap) {
        u32 cap = (at + len) * 2 + 256;
        u8 *m = mem_grow(b->mem, cap);
        if (!m)
            return 0;
        b->mem = m;
        b->cap = cap;
    }
    if (d)
        memcpy(b->mem + at, d, len);
    else
        memset(b->mem + at, 0, len);
    b->off[b->n] = at;
    b->size = at + len;
    return b->n++;
}

static void *finish(struct bld *b, DWORD type, u32 dlid)
{
    u32 head = sizeof(DMUS_DOWNLOADINFO) + b->n * sizeof(ULONG);
    head = (head + 7) & ~7u;
    u8 *m = mem_alloc(head + b->size);
    if (m) {
        DMUS_DOWNLOADINFO *i = (DMUS_DOWNLOADINFO *)m;
        i->dwDLType = type;
        i->dwDLId = dlid;
        i->dwNumOffsetTableEntries = b->n;
        i->cbSize = head + b->size;
        ULONG *o = (ULONG *)(i + 1);
        for (u32 k = 0; k < b->n; k++)
            o[k] = head + b->off[k];
        memcpy(m + head, b->mem, b->size);
    }
    mem_free(b->mem);
    mem_free(b);
    return m;
}

void *dls_wave_buffer(struct coll *c, u32 w, u32 dlid, u32 append)
{
    if (w >= c->nwave || !c->wave[w].data)
        return NULL;
    struct chunk fmt, data;
    if (!riff_find(&c->wave[w], FCC('f', 'm', 't', ' '), 0, &fmt) || fmt.size < 16 ||
        !riff_find(&c->wave[w], FCC('d', 'a', 't', 'a'), 0, &data))
        return NULL;
    struct bld *b = mem_alloc(sizeof *b);
    if (!b)
        return NULL;
    DMUS_WAVE wv;
    memset(&wv, 0, sizeof wv);
    memcpy(&wv.WaveformatEx, fmt.data, 16);
    wv.WaveformatEx.cbSize = 0;
    wv.ulWaveDataIdx = 1;
    add(b, &wv, sizeof wv);
    u32 frame = wv.WaveformatEx.nBlockAlign ? wv.WaveformatEx.nBlockAlign : 1;
    u32 i = add(b, NULL, sizeof(ULONG) + data.size + append * frame);
    DMUS_WAVEDATA *wd = (DMUS_WAVEDATA *)(b->mem + b->off[i]);
    wd->cbSize = data.size;
    memcpy(wd->byData, data.data, data.size);
    if (b->n != 2) {
        mem_free(b->mem);
        mem_free(b);
        return NULL;
    }
    return finish(b, DMUS_DOWNLOADINFO_WAVE, dlid);
}

static int in_ranges(const RGNHEADER *h, const DMUS_NOTERANGE *r, u32 nr)
{
    if (!nr || !r)
        return 1;
    for (u32 i = 0; i < nr; i++)
        if (h->RangeKey.usLow <= r[i].dwHighNote && h->RangeKey.usHigh >= r[i].dwLowNote)
            return 1;
    return 0;
}

/* the regions of an instrument in the ranges r with a wave of c, one by one */
static int next_region(struct coll *c, u32 index, const DMUS_NOTERANGE *r, u32 nr, u32 *pos, struct chunk *rgn,
                       RGNHEADER *h, WAVELINK *link)
{
    struct chunk lrgn, ch, cl;
    if (!riff_find(&c->inst[index].ins, ID_LIST, FOURCC_LRGN, &lrgn))
        return 0;
    while (riff_next(&lrgn, pos, rgn)) {
        if (rgn->id != ID_LIST || (rgn->type != FOURCC_RGN && rgn->type != FOURCC_RGN2) ||
            !riff_find(rgn, FOURCC_RGNH, 0, &ch) || !riff_find(rgn, FOURCC_WLNK, 0, &cl) || cl.size < sizeof *link)
            continue;
        chunk_get(&ch, h, sizeof *h);
        chunk_get(&cl, link, sizeof *link);
        if (in_ranges(h, r, nr) && link->ulTableIndex < c->nwave)
            return 1;
    }
    return 0;
}

u32 dls_inst_waves(struct coll *c, u32 index, const DMUS_NOTERANGE *r, u32 nr, u32 *idx, u32 max)
{
    if (index >= c->ninst)
        return 0;
    u32 n = 0, pos = 0;
    struct chunk rgn;
    RGNHEADER rh;
    WAVELINK wl;
    while (next_region(c, index, r, nr, &pos, &rgn, &rh, &wl)) {
        u32 k = 0;
        while (k < n && idx[k] != wl.ulTableIndex)
            k++;
        if (k == n && n < max)
            idx[n++] = wl.ulTableIndex;
    }
    return n;
}

/* an articulation list (lart/lar2) as DMUS_ARTICULATION2 items */
static u32 add_art(struct bld *b, const struct chunk *parent)
{
    struct chunk list;
    if (!riff_find(parent, ID_LIST, FOURCC_LAR2, &list) && !riff_find(parent, ID_LIST, FOURCC_LART, &list))
        return 0;
    u32 first = 0, prev = 0, pos = 0;
    struct chunk a;
    while (riff_next(&list, &pos, &a)) {
        if ((a.id != FOURCC_ART1 && a.id != FOURCC_ART2) || a.size < sizeof(CONNECTIONLIST))
            continue;
        CONNECTIONLIST cl;
        chunk_get(&a, &cl, sizeof cl);
        if (cl.cbSize > a.size || cl.cConnections > (a.size - cl.cbSize) / sizeof(CONNECTION))
            continue;
        DMUS_ARTICULATION2 ar;
        memset(&ar, 0, sizeof ar);
        u32 ai = add(b, &ar, sizeof ar);
        CONNECTIONLIST out = { sizeof(CONNECTIONLIST), cl.cConnections };
        u32 li = add(b, NULL, sizeof out + cl.cConnections * sizeof(CONNECTION));
        if (!ai || !li)
            return first;
        memcpy(b->mem + b->off[li], &out, sizeof out);
        memcpy(b->mem + b->off[li] + sizeof out, a.data + cl.cbSize, cl.cConnections * sizeof(CONNECTION));
        ((DMUS_ARTICULATION2 *)(b->mem + b->off[ai]))->ulArtIdx = li;
        if (prev)
            ((DMUS_ARTICULATION2 *)(b->mem + b->off[prev]))->ulNextArtIdx = ai;
        else
            first = ai;
        prev = ai;
    }
    return first;
}

void *dls_inst_buffer(struct coll *c, u32 index, u32 patch, u32 dlid, const DMUS_NOTERANGE *r, u32 nr,
                      u32 (*wave_dlid)(void *ctx, u32 wave), void *ctx)
{
    if (index >= c->ninst)
        return NULL;
    struct bld *b = mem_alloc(sizeof *b);
    if (!b)
        return NULL;
    DMUS_INSTRUMENT di;
    memset(&di, 0, sizeof di);
    di.ulPatch = patch;
    add(b, &di, sizeof di);
    u32 prev = 0, pos = 0;
    struct chunk rgn, s;
    RGNHEADER rh;
    WAVELINK wl;
    while (next_region(c, index, r, nr, &pos, &rgn, &rh, &wl)) {
        u32 ri = add(b, NULL, sizeof(DMUS_REGION));
        if (!ri)
            break;
        DMUS_REGION *dr = (DMUS_REGION *)(b->mem + b->off[ri]);
        dr->RangeKey = rh.RangeKey;
        dr->RangeVelocity = rh.RangeVelocity;
        dr->fusOptions = rh.fusOptions;
        dr->usKeyGroup = rh.usKeyGroup;
        dr->WaveLink = wl;
        dr->WaveLink.ulTableIndex = wave_dlid(ctx, wl.ulTableIndex);
        /* the region's sample settings, else the wave's own */
        if (riff_find(&rgn, FOURCC_WSMP, 0, &s) || riff_find(&c->wave[wl.ulTableIndex], FOURCC_WSMP, 0, &s)) {
            WSMPL ws;
            chunk_get(&s, &ws, sizeof ws);
            dr->WSMP = ws;
            dr->WSMP.cbSize = sizeof ws;
            if (ws.cSampleLoops && ws.cbSize <= s.size && s.size - ws.cbSize >= sizeof(WLOOP)) {
                memcpy(&dr->WLOOP[0], s.data + ws.cbSize, sizeof(WLOOP));
                dr->WSMP.cSampleLoops = 1;
            } else
                dr->WSMP.cSampleLoops = 0;
        } else {
            dr->WSMP.cbSize = sizeof(WSMPL);
            dr->WSMP.usUnityNote = 60;
        }
        u32 art = add_art(b, &rgn);
        dr = (DMUS_REGION *)(b->mem + b->off[ri]);      /* add() may have moved it */
        dr->ulRegionArtIdx = art;
        if (prev)
            ((DMUS_REGION *)(b->mem + b->off[prev]))->ulNextRegionIdx = ri;
        else
            ((DMUS_INSTRUMENT *)(b->mem + b->off[0]))->ulFirstRegionIdx = ri;
        prev = ri;
    }
    u32 g = add_art(b, &c->inst[index].ins);
    ((DMUS_INSTRUMENT *)(b->mem + b->off[0]))->ulGlobalArtIdx = g;
    return finish(b, DMUS_DOWNLOADINFO_INSTRUMENT2, dlid);
}
