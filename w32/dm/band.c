/* DMIME.DLL: bands (CLSID_DirectMusicBand), the instruments of
 * performance channels: read from 'DMBD' forms, sent as messages, and
 * downloaded to the ports that play them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "track.h"

struct inst {
    DMUS_IO_INSTRUMENT v;
    IDirectMusicCollection *coll;       /* its own DLS file, NULL: the usual one */
};
struct band {
    IDirectMusicBand iface;
    LONG ref;
    struct dmobj o;
    struct inst *ins;
    u32 n;
    IDirectMusicCollection *coll;       /* given for all with GUID_ConnectToDLSCollection */
    struct dl *dls;
};

static void clear(struct band *b)
{
    for (u32 i = 0; i < b->n; i++)
        com_drop(b->ins[i].coll);
    mem_free(b->ins);
    b->ins = NULL;
    b->n = 0;
}
static const struct com_if b_ifs[] = { { &IID_IDirectMusicBand, 0 }, DMOBJ_IFS(struct band, o), { NULL, 0 } };
static void b_end(struct band *b)
{
    dl_drop(&b->dls, NULL);
    clear(b);
    com_drop(b->coll);
}
COM_OBJECT(b, IDirectMusicBand, struct band)

static const IDirectMusicBandVtbl band_vt;
static struct band *band_from(IDirectMusicBand *b)
{
    return b && b->lpVtbl == &band_vt ? (struct band *)b : NULL;
}

/* ------------------------------------------------------------ downloads */

struct dl {                             /* an instrument downloaded for a program */
    struct dl *next;
    struct perf *p;
    IDirectMusicPort *port;
    IDirectMusicDownloadedInstrument *di;
    u32 patch;
};

IDirectMusicCollection *gm_collection(void)
{
    IDirectMusicLoader8 *l;
    IDirectMusicCollection *c = NULL;
    if (FAILED(dm_create(&CLSID_DirectMusicLoader, &IID_IDirectMusicLoader8, (void **)&l)))
        return NULL;
    DMUS_OBJECTDESC d;
    desc_init(&d, &CLSID_DirectMusicCollection);
    d.dwValidData |= DMUS_OBJ_OBJECT;
    d.guidObject = GUID_DefaultGMCollection;
    IDirectMusicLoader8_GetObject(l, &d, &IID_IDirectMusicCollection, (void **)&c);
    IDirectMusicLoader8_Release(l);
    return c;
}

HRESULT dl_add(struct dl **list, struct perf *p, IDirectMusicCollection *c, DWORD pch, u32 patch, u32 as)
{
    IDirectMusicPerformance8 *pi = perf_iface(p);
    IDirectMusicPort *port = NULL, *pp = NULL;
    IDirectMusicInstrument *ins = NULL;
    DWORD grp, mch;
    HRESULT hr = S_OK;
    IDirectMusicPerformance8_PChannelInfo(pi, pch, &port, &grp, &mch);
    if (!port)
        return S_OK;
    struct dl *d;
    for (d = *list; d && !(d->port == port && d->patch == as); d = d->next)
        ;
    if (!d && FAILED(IDirectMusicCollection_GetInstrument(c, patch, &ins)) && (patch & 0xFFFF00))
        IDirectMusicCollection_GetInstrument(c, patch & 0x800000FFu, &ins);     /* the GM one */
    if (ins && as != patch)
        IDirectMusicInstrument_SetPatch(ins, as);
    if (ins && (d = mem_alloc(sizeof *d))) {
        hr = IDirectMusicPerformance8_DownloadInstrument(pi, ins, pch, &d->di, NULL, 0, &pp, &grp, &mch);
        com_drop(pp);
        if (SUCCEEDED(hr)) {
            d->p = p;
            d->port = com_ref(port);
            d->patch = as;
            d->next = *list;
            *list = d;
        } else {
            mem_free(d);
            hr = S_FALSE;
        }
    }
    com_drop(ins);
    IDirectMusicPort_Release(port);
    return hr;
}

int dl_drop(struct dl **list, struct perf *p)
{
    int any = 0;
    for (struct dl **pp = list; *pp;) {
        struct dl *d = *pp;
        if (p && d->p != p) {
            pp = &d->next;
            continue;
        }
        *pp = d->next;
        IDirectMusicPort_UnloadInstrument(d->port, d->di);
        IDirectMusicDownloadedInstrument_Release(d->di);
        IDirectMusicPort_Release(d->port);
        mem_free(d);
        any = 1;
    }
    return any;
}

static u32 program(const DMUS_IO_INSTRUMENT *v)
{
    return v->dwFlags & DMUS_IO_INST_ASSIGN_PATCH ? v->dwAssignPatch : v->dwPatch;
}

HRESULT band_download(IDirectMusicBand *of, struct perf *p)
{
    struct band *b = band_from(of);
    if (!b)
        return S_OK;
    IDirectMusicCollection *gm = NULL;
    HRESULT res = S_OK;
    for (u32 i = 0; i < b->n; i++) {
        const DMUS_IO_INSTRUMENT *v = &b->ins[i].v;
        if (!(v->dwFlags & DMUS_IO_INST_PATCH))
            continue;
        IDirectMusicCollection *c = b->ins[i].coll ? b->ins[i].coll : b->coll;
        if (!c || (v->dwFlags & DMUS_IO_INST_USE_DEFAULT_GM_SET)) {
            if (!gm && !(gm = gm_collection()))
                return DMUS_E_NOT_FOUND;
            c = gm;
        }
        if (dl_add(&b->dls, p, c, v->dwPChannel, v->dwPatch, program(v)) != S_OK)
            res = S_FALSE;
    }
    com_drop(gm);
    return res;
}
void band_unload(IDirectMusicBand *of, struct perf *p)
{
    struct band *b = band_from(of);
    if (b)
        dl_drop(&b->dls, p);
}
void band_connect(IDirectMusicBand *of, IDirectMusicCollection *c)
{
    struct band *b = band_from(of);
    if (b)
        com_set(&b->coll, c);
}

/* ------------------------------------------------------------ messages */

static void send_midi(const struct sender *o, MUSIC_TIME at, DWORD pch, BYTE controller, BYTE value)
{
    DMUS_MIDI_PMSG *m = pmsg_new(o, sizeof *m);
    if (!m)
        return;
    m->bStatus = 0xB0;
    m->bByte1 = controller;
    m->bByte2 = value;
    track_send(o, (DMUS_PMSG *)m, at, pch, DMUS_PMSGT_MIDI);
}

/* What a band sets, from its last instrument to its first as SE does:
 * for each only what its flags name. */
void band_play(IDirectMusicBand *of, const struct sender *o, MUSIC_TIME at)
{
    struct band *b = band_from(of);
    for (u32 i = b ? b->n : 0; i--;) {
        const DMUS_IO_INSTRUMENT *v = &b->ins[i].v;
        DWORD pch = v->dwPChannel;
        if (v->dwFlags & DMUS_IO_INST_PATCH) {
            DMUS_PATCH_PMSG *m = pmsg_new(o, sizeof *m);
            if (!m)
                return;
            u32 patch = program(v);
            m->byInstrument = patch & 127;
            if (v->dwFlags & (DMUS_IO_INST_BANKSELECT | DMUS_IO_INST_ASSIGN_PATCH)) {
                m->byMSB = patch >> 16 & 127;
                m->byLSB = patch >> 8 & 127;
            }
            track_send(o, (DMUS_PMSG *)m, at, pch, DMUS_PMSGT_PATCH);
        }
        if (v->dwFlags & DMUS_IO_INST_TRANSPOSE) {
            DMUS_TRANSPOSE_PMSG *m = pmsg_new(o, sizeof *m);
            if (!m)
                return;
            m->nTranspose = v->nTranspose;
            track_send(o, (DMUS_PMSG *)m, at, pch, DMUS_PMSGT_TRANSPOSE);
        }
        if (v->dwFlags & DMUS_IO_INST_VOLUME)
            send_midi(o, at, pch, 7, v->bVolume);
        if (v->dwFlags & DMUS_IO_INST_PAN)
            send_midi(o, at, pch, 10, v->bPan);
        if (v->dwFlags & DMUS_IO_INST_CHANNEL_PRIORITY) {
            DMUS_CHANNEL_PRIORITY_PMSG *m = pmsg_new(o, sizeof *m);
            if (!m)
                return;
            m->dwChannelPriority = v->dwChannelPriority;
            track_send(o, (DMUS_PMSG *)m, at, pch, DMUS_PMSGT_CHANNEL_PRIORITY);
        }
        if (v->dwFlags & DMUS_IO_INST_PITCHBENDRANGE) {
            DMUS_CURVE_PMSG *m = pmsg_new(o, sizeof *m);        /* registered parameter 0 */
            if (!m)
                return;
            m->bType = DMUS_CURVET_RPNCURVE;
            m->bCurveShape = DMUS_CURVES_INSTANT;
            m->nEndValue = (short)(v->nPitchBendRange << 7);
            track_send(o, (DMUS_PMSG *)m, at, pch, DMUS_PMSGT_CURVE);
        }
    }
}

/* ------------------------------------------------------------ the object */

/* a new segment of one tick with the band at its start */
static HRESULT WINAPI b_segment(IDirectMusicBand *t, IDirectMusicSegment **out)
{
    if (!out)
        return E_POINTER;
    *out = NULL;
    IDirectMusicTrack *track = band_track(t, 0, 0);
    if (!track)
        return E_OUTOFMEMORY;
    HRESULT hr = seg_create(&IID_IDirectMusicSegment, (void **)out);
    if (SUCCEEDED(hr))
        hr = IDirectMusicSegment_InsertTrack(*out, track, 1);
    if (FAILED(hr)) {
        com_drop(*out);
        *out = NULL;
    }
    IDirectMusicTrack_Release(track);
    return hr;
}
static HRESULT WINAPI b_download(IDirectMusicBand *t, IDirectMusicPerformance *perf)
{
    if (!perf)
        return E_POINTER;
    struct perf *p = perf_from((IUnknown *)perf);
    return p ? band_download(t, p) : E_INVALIDARG;
}
static HRESULT WINAPI b_unload(IDirectMusicBand *t, IDirectMusicPerformance *perf)
{
    if (!perf)
        return E_POINTER;
    struct perf *p = perf_from((IUnknown *)perf);
    if (!p)
        return E_INVALIDARG;
    return dl_drop(&((struct band *)t)->dls, p) ? S_OK : S_FALSE;
}
static const IDirectMusicBandVtbl band_vt = { b_qi, b_addref, b_release, b_segment, b_download, b_unload };

static HRESULT parse(const u8 *mem, u32 size, DMUS_OBJECTDESC *d)
{
    struct chunk c;
    if (!riff_open(mem, size, &c) || c.id != ID_RIFF || c.type != DMUS_FOURCC_BAND_FORM)
        return DMUS_E_UNSUPPORTED_STREAM;
    desc_from_riff(&c, d);
    return S_OK;
}

static HRESULT read(struct band *b, const struct chunk *form, IStream *src)
{
    struct chunk list, ins, c;
    u32 pos = 0, n = 0;
    clear(b);
    desc_from_riff(form, &b->o.desc);
    if (!riff_find(form, ID_LIST, DMUS_FOURCC_INSTRUMENTS_LIST, &list))
        return S_OK;
    while (riff_next(&list, &pos, &ins))
        n++;
    if (!(b->ins = mem_alloc(n * sizeof *b->ins + 1)))
        return E_OUTOFMEMORY;
    pos = 0;
    while (riff_next(&list, &pos, &ins)) {
        struct inst *i = &b->ins[b->n];
        if (ins.id != ID_LIST || ins.type != DMUS_FOURCC_INSTRUMENT_LIST ||
            !riff_find(&ins, DMUS_FOURCC_INSTRUMENT_CHUNK, 0, &c) ||
            c.size < offsetof(DMUS_IO_INSTRUMENT, dwFlags) + sizeof i->v.dwFlags)
            continue;
        chunk_get(&c, &i->v, sizeof i->v);
        b->n++;
        /* without its file the band still plays, on the instruments there are */
        if (riff_find(&ins, ID_LIST, DMUS_FOURCC_REF_LIST, &c) &&
            load_reference(src, &ins, &CLSID_DirectMusicCollection, &IID_IDirectMusicCollection,
                           (void **)&i->coll) == E_OUTOFMEMORY)
            return E_OUTOFMEMORY;
    }
    return S_OK;
}
static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    struct chunk c;
    if (!riff_open(*mem, size, &c) || c.id != ID_RIFF || c.type != DMUS_FOURCC_BAND_FORM)
        return DMUS_E_CHUNKNOTFOUND;
    return read(of, &c, src);
}
static const struct dmobj_kind band_kind = { &CLSID_DirectMusicBand, 0, parse, load };

static struct band *band_new(void)
{
    struct band *b = mem_alloc(sizeof *b);
    if (!b)
        return NULL;
    b->iface.lpVtbl = (IDirectMusicBandVtbl *)&band_vt;
    dmobj_init(&b->o, b, &band_kind);
    b->ref = 1;
    com_add();
    return b;
}
HRESULT band_create(REFIID r, void **out)
{
    struct band *b = band_new();
    if (!b)
        return E_OUTOFMEMORY;
    HRESULT hr = b_qi(&b->iface, r, out);
    b_release(&b->iface);
    return hr;
}
HRESULT band_load(const struct chunk *form, IStream *src, IDirectMusicBand **out)
{
    struct band *b = band_new();
    *out = NULL;
    if (!b)
        return E_OUTOFMEMORY;
    HRESULT hr = read(b, form, src);
    if (FAILED(hr))
        b_release(&b->iface);
    else
        *out = &b->iface;
    return hr;
}
const WCHAR *band_name(IDirectMusicBand *of)
{
    struct band *b = band_from(of);
    return b ? b->o.desc.wszName : L"";
}
