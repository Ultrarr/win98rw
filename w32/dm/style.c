/* DMIME.DLL: the style header used by a segment's style references.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmime.h"

struct style {
    IDirectMusicStyle8 iface;
    LONG ref;
    struct dmobj o;
    DMUS_TIMESIGNATURE sig;
    double tempo;
};

static const struct com_if st_ifs[] = {
    { &IID_IDirectMusicStyle, 0 }, { &IID_IDirectMusicStyle8, 0 },
    DMOBJ_IFS(struct style, o), { NULL, 0 },
};
static void st_end(struct style *s) {}
COM_OBJECT(st, IDirectMusicStyle8, struct style)
COM_GET(st_signature, IDirectMusicStyle8, DMUS_TIMESIGNATURE, ((struct style *)t)->sig)
COM_GET(st_tempo, IDirectMusicStyle8, double, ((struct style *)t)->tempo)

/* No bands, motifs, patterns or chord maps exposed yet. */
static HRESULT WINAPI st_enum(IDirectMusicStyle8 *t, DWORD i, WCHAR *name) { return S_FALSE; }
static HRESULT WINAPI st_pattern(IDirectMusicStyle8 *t, DWORD i, DWORD type, WCHAR *name) { return S_FALSE; }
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
static HRESULT WINAPI st_length(IDirectMusicStyle8 *t, DWORD type, DWORD level, DWORD *lo, DWORD *hi)
{
    return E_NOTIMPL;
}
static const IDirectMusicStyle8Vtbl st_vt = {
    st_qi, st_addref, st_release, st_band, st_enum, st_default, st_enum, st_motif,
    st_default_map, st_enum, st_map, st_signature, st_length, st_tempo, st_pattern,
};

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
