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
static struct coll *co_obj(IDirectMusicObject *t) { return (struct coll *)((u8 *)t - offsetof(struct coll, obj)); }
static struct coll *co_ps(IPersistStream *t) { return (struct coll *)((u8 *)t - offsetof(struct coll, ps)); }

void coll_addref(struct coll *c) { InterlockedIncrement(&c->ref); }

static void coll_clear(struct coll *c)
{
    dm_free(c->mem);
    dm_free(c->inst);
    dm_free(c->wave);
    c->mem = NULL;
    c->inst = NULL;
    c->wave = NULL;
    c->ninst = c->nwave = 0;
}

void coll_release(struct coll *c)
{
    if (!InterlockedDecrement(&c->ref)) {
        coll_clear(c);
        dm_free(c);
        dm_obj_del();
    }
}

/* ------------------------------------------------------ instruments */

static const IDirectMusicInstrumentVtbl instr_vt;

struct instr *instr_from(IDirectMusicInstrument *i)
{
    return i && i->lpVtbl == (IDirectMusicInstrumentVtbl *)&instr_vt ? (struct instr *)i : NULL;
}

static HRESULT WINAPI i_qi(IDirectMusicInstrument *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicInstrument)) {
        InterlockedIncrement(&((struct instr *)t)->ref);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI i_addref(IDirectMusicInstrument *t) { return (ULONG)InterlockedIncrement(&((struct instr *)t)->ref); }
static ULONG WINAPI i_release(IDirectMusicInstrument *t)
{
    struct instr *i = (struct instr *)t;
    LONG r = InterlockedDecrement(&i->ref);
    if (!r) {
        coll_release(i->c);
        dm_free(i);
        dm_obj_del();
    }
    return (ULONG)r;
}
static HRESULT WINAPI i_getpatch(IDirectMusicInstrument *t, DWORD *p)
{
    if (!p)
        return E_POINTER;
    *p = ((struct instr *)t)->patch;
    return S_OK;
}
static HRESULT WINAPI i_setpatch(IDirectMusicInstrument *t, DWORD p)
{
    if ((p & 0x7F808080) != 0 && (p & ~(F_INSTRUMENT_DRUMS | 0x7F7F7F)))
        return DMUS_E_INVALIDPATCH;
    ((struct instr *)t)->patch = p;
    return S_OK;
}
static const IDirectMusicInstrumentVtbl instr_vt = { i_qi, i_addref, i_release, i_getpatch, i_setpatch };

static HRESULT instr_new(struct coll *c, u32 index, u32 patch, IDirectMusicInstrument **o)
{
    struct instr *i = dm_alloc(sizeof *i);
    if (!i)
        return E_OUTOFMEMORY;
    i->iface.lpVtbl = (IDirectMusicInstrumentVtbl *)&instr_vt;
    i->ref = 1;
    i->c = c;
    i->index = index;
    i->patch = patch;
    coll_addref(c);
    dm_obj_add();
    *o = &i->iface;
    return S_OK;
}

/* ------------------------------------------------------- collection */

static HRESULT WINAPI c_qi(IDirectMusicCollection *t, REFIID r, void **o)
{
    struct coll *c = co(t);
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicCollection))
        *o = &c->iface;
    else if (same_guid(r, &IID_IDirectMusicObject))
        *o = &c->obj;
    else if (same_guid(r, &IID_IPersistStream) || same_guid(r, &IID_IPersist))
        *o = &c->ps;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    coll_addref(c);
    return S_OK;
}
static ULONG WINAPI c_addref(IDirectMusicCollection *t) { return (ULONG)InterlockedIncrement(&co(t)->ref); }
static ULONG WINAPI c_release(IDirectMusicCollection *t)
{
    struct coll *c = co(t);
    LONG r = c->ref - 1;
    coll_release(c);
    return (ULONG)r;
}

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

static void ansi_name(WCHAR *d, const struct chunk *info, unsigned n)
{
    struct chunk c;
    if (riff_find(info, FCC('I', 'N', 'A', 'M'), 0, &c)) {
        char a[64];
        unsigned k = c.size < sizeof a - 1 ? c.size : sizeof a - 1;
        memcpy(a, c.data, k);
        a[k] = 0;
        atow(d, a, n);
    }
}

static HRESULT parse(struct coll *c)
{
    struct chunk dls, ch;
    if (!riff_open(c->mem, c->size, &dls) || dls.type != FOURCC_DLS)
        return DMUS_E_NOTADLSCOL;
    desc_from_riff(&dls, &c->desc);
    if (riff_find(&dls, FOURCC_DLID, 0, &ch) && ch.size >= sizeof(GUID)) {
        memcpy(&c->desc.guidObject, ch.data, sizeof(GUID));
        c->desc.dwValidData |= DMUS_OBJ_OBJECT;
    }
    struct chunk lins, ptbl, wvpl;
    if (!riff_find(&dls, ID_LIST, FOURCC_LINS, &lins))
        return DMUS_E_NOTADLSCOL;
    u32 n = 0, pos = 0;
    while (riff_next(&lins, &pos, &ch))
        n += ch.id == ID_LIST && ch.type == FOURCC_INS;
    c->inst = dm_alloc((n ? n : 1) * sizeof *c->inst);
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
            ansi_name(ci->name, &info, 64);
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
        c->wave = dm_alloc((cues ? cues : 1) * sizeof *c->wave);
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
    c->desc.guidClass = CLSID_DirectMusicCollection;
    c->desc.dwValidData |= DMUS_OBJ_CLASS | DMUS_OBJ_LOADED;
    return S_OK;
}

static HRESULT WINAPI ps_qi(IPersistStream *t, REFIID r, void **o) { return c_qi(&co_ps(t)->iface, r, o); }
static ULONG WINAPI ps_addref(IPersistStream *t) { return c_addref(&co_ps(t)->iface); }
static ULONG WINAPI ps_release(IPersistStream *t) { return c_release(&co_ps(t)->iface); }
static HRESULT WINAPI ps_classid(IPersistStream *t, CLSID *c)
{
    if (!c)
        return E_POINTER;
    *c = CLSID_DirectMusicCollection;
    return S_OK;
}
static HRESULT WINAPI ps_dirty(IPersistStream *t) { return S_FALSE; }
static HRESULT WINAPI ps_load(IPersistStream *t, IStream *s)
{
    struct coll *c = co_ps(t);
    if (!s)
        return E_POINTER;
    coll_clear(c);
    c->builtin = 0;
    HRESULT hr = stream_read_all(s, &c->mem, &c->size);
    if (hr != S_OK)
        return hr;
    hr = parse(c);
    if (hr != S_OK)
        coll_clear(c);
    return hr;
}
static HRESULT WINAPI ps_save(IPersistStream *t, IStream *s, BOOL clear) { return E_NOTIMPL; }
static HRESULT WINAPI ps_size(IPersistStream *t, ULARGE_INTEGER *n) { return E_NOTIMPL; }
static const IPersistStreamVtbl coll_ps_vt = { ps_qi, ps_addref, ps_release, ps_classid, ps_dirty, ps_load, ps_save, ps_size };

/* IDirectMusicObject */
static HRESULT WINAPI o_qi(IDirectMusicObject *t, REFIID r, void **o) { return c_qi(&co_obj(t)->iface, r, o); }
static ULONG WINAPI o_addref(IDirectMusicObject *t) { return c_addref(&co_obj(t)->iface); }
static ULONG WINAPI o_release(IDirectMusicObject *t) { return c_release(&co_obj(t)->iface); }
static HRESULT WINAPI o_getdesc(IDirectMusicObject *t, LPDMUS_OBJECTDESC d)
{
    struct coll *c = co_obj(t);
    if (!d)
        return E_POINTER;
    DWORD size = d->dwSize;
    memset(d, 0, sizeof *d);
    d->dwSize = size;
    desc_copy(d, &c->desc);
    d->dwValidData &= ~(DMUS_OBJ_MEMORY | DMUS_OBJ_STREAM);
    return S_OK;
}
static HRESULT WINAPI o_setdesc(IDirectMusicObject *t, LPDMUS_OBJECTDESC d)
{
    if (!d)
        return E_POINTER;
    desc_copy(&co_obj(t)->desc, d);
    co_obj(t)->desc.dwValidData &= ~(DMUS_OBJ_MEMORY | DMUS_OBJ_STREAM);
    return S_OK;
}
static HRESULT WINAPI o_parse(IDirectMusicObject *t, LPSTREAM s, LPDMUS_OBJECTDESC d)
{
    if (!s || !d)
        return E_POINTER;
    u8 *mem;
    u32 size;
    if (stream_read_all(s, &mem, &size) != S_OK)
        return DMUS_E_CHUNKNOTFOUND;
    struct chunk dls, ch;
    HRESULT hr = DMUS_E_NOTADLSCOL;
    if (riff_open(mem, size, &dls) && dls.type == FOURCC_DLS) {
        d->dwValidData = 0;
        desc_from_riff(&dls, d);
        if (riff_find(&dls, FOURCC_DLID, 0, &ch) && ch.size >= sizeof(GUID)) {
            memcpy(&d->guidObject, ch.data, sizeof(GUID));
            d->dwValidData |= DMUS_OBJ_OBJECT;
        }
        d->guidClass = CLSID_DirectMusicCollection;
        d->dwValidData |= DMUS_OBJ_CLASS;
        hr = S_OK;
    }
    dm_free(mem);
    return hr;
}
static const IDirectMusicObjectVtbl coll_obj_vt = { o_qi, o_addref, o_release, o_getdesc, o_setdesc, o_parse };

HRESULT collection_create(REFIID r, void **o)
{
    struct coll *c = dm_alloc(sizeof *c);
    if (!c)
        return E_OUTOFMEMORY;
    c->iface.lpVtbl = (IDirectMusicCollectionVtbl *)&coll_vt;
    c->obj.lpVtbl = (IDirectMusicObjectVtbl *)&coll_obj_vt;
    c->ps.lpVtbl = (IPersistStreamVtbl *)&coll_ps_vt;
    c->ref = 1;
    c->desc.dwSize = sizeof c->desc;
    c->desc.guidClass = CLSID_DirectMusicCollection;
    c->desc.dwValidData = DMUS_OBJ_CLASS;
    /* until something is loaded, this is the built-in GM set (what the
     * loader hands out for GUID_DefaultGMCollection without a GM.DLS) */
    c->builtin = 1;
    dm_obj_add();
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
        u8 *m = dm_realloc(b->mem, cap);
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
    u8 *m = dm_alloc(head + b->size);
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
    dm_free(b->mem);
    dm_free(b);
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
    struct bld *b = dm_alloc(sizeof *b);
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
        dm_free(b->mem);
        dm_free(b);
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

/* the regions of an instrument, one by one */
static int next_region(const struct chunk *ins, u32 *pos, struct chunk *rgn)
{
    struct chunk lrgn;
    if (!riff_find(ins, ID_LIST, FOURCC_LRGN, &lrgn))
        return 0;
    while (riff_next(&lrgn, pos, rgn))
        if (rgn->id == ID_LIST && (rgn->type == FOURCC_RGN || rgn->type == FOURCC_RGN2))
            return 1;
    return 0;
}

u32 dls_inst_waves(struct coll *c, u32 index, const DMUS_NOTERANGE *r, u32 nr, u32 *idx, u32 max)
{
    if (index >= c->ninst)
        return 0;
    u32 n = 0, pos = 0;
    struct chunk rgn, h, l;
    while (next_region(&c->inst[index].ins, &pos, &rgn)) {
        RGNHEADER rh;
        if (!riff_find(&rgn, FOURCC_RGNH, 0, &h) || !riff_find(&rgn, FOURCC_WLNK, 0, &l) || l.size < sizeof(WAVELINK))
            continue;
        chunk_get(&h, &rh, sizeof rh);
        if (!in_ranges(&rh, r, nr))
            continue;
        u32 w = ((const WAVELINK *)l.data)->ulTableIndex;
        if (w >= c->nwave)
            continue;
        u32 k = 0;
        while (k < n && idx[k] != w)
            k++;
        if (k == n && n < max)
            idx[n++] = w;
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
    struct bld *b = dm_alloc(sizeof *b);
    if (!b)
        return NULL;
    const struct chunk *ins = &c->inst[index].ins;
    DMUS_INSTRUMENT di;
    memset(&di, 0, sizeof di);
    di.ulPatch = patch;
    add(b, &di, sizeof di);
    u32 prev = 0, pos = 0;
    struct chunk rgn, h, l, s;
    while (next_region(ins, &pos, &rgn)) {
        RGNHEADER rh;
        if (!riff_find(&rgn, FOURCC_RGNH, 0, &h) || !riff_find(&rgn, FOURCC_WLNK, 0, &l) || l.size < sizeof(WAVELINK))
            continue;
        chunk_get(&h, &rh, sizeof rh);
        if (!in_ranges(&rh, r, nr))
            continue;
        WAVELINK wl;
        chunk_get(&l, &wl, sizeof wl);
        if (wl.ulTableIndex >= c->nwave)
            continue;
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
    u32 g = add_art(b, ins);
    ((DMUS_INSTRUMENT *)(b->mem + b->off[0]))->ulGlobalArtIdx = g;
    return finish(b, DMUS_DOWNLOADINFO_INSTRUMENT2, dlid);
}
