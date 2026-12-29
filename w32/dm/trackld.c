/* DMIME.DLL: the tracks from their chunks in a segment file ('seqt',
 * 'tetr', 'tims', 'syex', 'DMBT', 'cord', 'sttr', 'wavt', 'cmnd',
 * 'mute', 'DMPT', 'pftr', 'sgnp').
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "track.h"

/* a list of fixed items after their size, copied into items of sz bytes */
static HRESULT items(struct list *l, const struct chunk *c, u32 sz)
{
    l->p = NULL;
    l->n = 0;
    if (c->size < 4)
        return S_OK;
    u32 isz = rd32(c->data);
    if (!isz || isz > 1024)
        return S_OK;
    u32 n = (c->size - 4) / isz;
    if (!n)
        return S_OK;
    if (n > 0x7fffffffu / sz || !(l->p = mem_alloc(n * sz)))
        return E_OUTOFMEMORY;
    for (u32 i = 0; i < n; i++)
        memcpy((u8 *)l->p + i * sz, c->data + 4 + i * isz, isz < sz ? isz : sz);
    l->n = n;
    return S_OK;
}

static HRESULT load_seq(struct track *t, const struct chunk *c)
{
    struct list l;
    HRESULT hr = items(&l, c, sizeof(DMUS_IO_SEQ_ITEM));
    if (FAILED(hr) || !l.n)
        return hr;
    const DMUS_IO_SEQ_ITEM *a = l.p;
    struct sevt *e;
    if (l.n > 0x7fffffffu / sizeof *e || !(e = mem_alloc(l.n * sizeof *e))) {
        mem_free(l.p);
        return E_OUTOFMEMORY;
    }
    t->a.p = e;
    t->a.n = l.n;
    for (u32 i = 0; i < t->a.n; i++, a++, e++) {
        e->mt = a->mtTime;
        e->dur = a->mtDuration;
        e->pch = a->dwPChannel;
        e->off = a->nOffset;
        e->st = a->bStatus;
        e->b1 = a->bByte1;
        e->b2 = a->bByte2;
    }
    mem_free(l.p);
    return S_OK;
}

/* Reserve one slot without changing the count. An item becomes
 * visible to Play and cleanup only after all its fields are ready. */
static int reserve_event(struct track *t, u32 *cap)
{
    if (t->a.n < *cap)
        return 1;
    u32 size = item_size[t->kind];
    u32 n = *cap ? *cap * 2 : 8;
    if (n <= *cap || n > 0x7fffffffu / size)
        return 0;
    void *events = mem_grow(t->a.p, n * size);
    if (!events)
        return 0;
    t->a.p = events;
    *cap = n;
    return 1;
}

/* first_at uses binary search. The file must already be ordered. */
static HRESULT ordered_slot(struct track *t, u32 *cap, MUSIC_TIME mt)
{
    if (t->a.n && *item_time(&t->a, item_size[t->kind], t->a.n - 1) > mt)
        return DMUS_E_INVALIDFILE;
    return reserve_event(t, cap) ? S_OK : E_OUTOFMEMORY;
}

static HRESULT load_sysex(struct track *t, const struct chunk *c)
{
    u32 cap = 0;
    for (u32 pos = 0; pos + 12 <= c->size;) {
        u32 len = rd32(c->data + pos + 8);
        if (len > c->size - pos - 12)
            break;
        if (!reserve_event(t, &cap))
            goto oom;
        struct sysx *e = (struct sysx *)t->a.p + t->a.n;
        e->mt = (MUSIC_TIME)rd32(c->data + pos);
        e->pch = rd32(c->data + pos + 4);
        e->len = len;
        e->data = mem_alloc(len);
        if (!e->data)
            goto oom;
        memcpy(e->data, c->data + pos + 12, len);
        t->a.n++;
        pos += 12 + len;
    }
    return S_OK;
oom:
    list_free(TK_SYSEX, &t->a);
    return E_OUTOFMEMORY;
}

/* Resolve a segment reference through the loader that owns the stream. */
HRESULT load_reference(IStream *src, const struct chunk *item, REFCLSID cls, REFIID iid, void **out)
{
    struct chunk form, c;
    DMUS_IO_REFERENCE h;
    if (!src || !riff_find(item, ID_LIST, DMUS_FOURCC_REF_LIST, &form) ||
        !riff_find(&form, DMUS_FOURCC_REF_CHUNK, 0, &c) || c.size < sizeof h)
        return DMUS_E_INVALIDFILE;
    chunk_get(&c, &h, sizeof h);
    if (!same_guid(&h.guidClassID, cls))
        return DMUS_E_INVALIDFILE;
    DMUS_OBJECTDESC desc;
    desc_init(&desc, cls);
    if ((h.dwValidData & DMUS_OBJ_OBJECT) && riff_find(&form, DMUS_FOURCC_GUID_CHUNK, 0, &c) && c.size >= sizeof(GUID)) {
        chunk_get(&c, &desc.guidObject, sizeof(GUID));
        desc.dwValidData |= DMUS_OBJ_OBJECT;
    }
    if ((h.dwValidData & DMUS_OBJ_FILENAME) && riff_find(&form, DMUS_FOURCC_FILE_CHUNK, 0, &c) &&
        c.size >= 2 && c.size <= sizeof desc.wszFileName && !(c.size & 1)) {
        chunk_get(&c, desc.wszFileName, sizeof desc.wszFileName);
        desc.wszFileName[DMUS_MAX_FILENAME - 1] = 0;
        desc.dwValidData |= DMUS_OBJ_FILENAME;
    }
    if (!(desc.dwValidData & (DMUS_OBJ_OBJECT | DMUS_OBJ_FILENAME)))
        return DMUS_E_NOT_FOUND;
    IDirectMusicLoader *l;
    HRESULT hr = stream_loader(src, &l);
    if (FAILED(hr))
        return hr;
    hr = IDirectMusicLoader_GetObject(l, &desc, iid, out);
    IDirectMusicLoader_Release(l);
    return hr;
}

/* Forward, music-time wave items. Parts are interleaved by start time. */
static HRESULT load_waves(struct track *t, const struct chunk *form, IStream *src)
{
    if (form->id != ID_LIST || form->type != DMUS_FOURCC_WAVETRACK_LIST)
        return DMUS_E_INVALIDFILE;
    struct chunk part, c, items, item;
    u32 pos = 0, cap = 0;
    DMUS_IO_WAVE_TRACK_HEADER header = { 0 };
    if (riff_find(form, DMUS_FOURCC_WAVETRACK_CHUNK, 0, &c))
        chunk_get(&c, &header, sizeof header);
    while (riff_next(form, &pos, &part)) {
        if (part.id != ID_LIST || part.type != DMUS_FOURCC_WAVEPART_LIST)
            continue;
        DMUS_IO_WAVE_PART_HEADER ph;
        if (!riff_find(&part, DMUS_FOURCC_WAVEPART_CHUNK, 0, &c) || c.size < 12 ||
            !riff_find(&part, ID_LIST, DMUS_FOURCC_WAVEITEM_LIST, &items))
            return DMUS_E_INVALIDFILE;
        chunk_get(&c, &ph, sizeof ph);
        u32 ip = 0;
        while (riff_next(&items, &ip, &item)) {
            if (item.id != ID_LIST || item.type != DMUS_FOURCC_WAVE_LIST)
                continue;
            DMUS_IO_WAVE_ITEM_HEADER h;
            if (!riff_find(&item, DMUS_FOURCC_WAVEITEM_CHUNK, 0, &c) ||
                c.size < offsetof(DMUS_IO_WAVE_ITEM_HEADER, mtLogicalTime))
                return DMUS_E_INVALIDFILE;
            chunk_get(&c, &h, sizeof h);
            if (h.rtTime < 0 || h.rtTime > MT_MAX || h.rtDuration <= 0 || h.rtDuration > MT_MAX - h.rtTime)
                return DMUS_E_INVALIDFILE;
            if (h.rtStartOffset < 0 || h.lPitch || !(ph.dwVariations & h.dwVariations))
                continue;
            if (!reserve_event(t, &cap))
                return E_OUTOFMEMORY;
            struct wave_item *events = t->a.p;
            IUnknown *wave = NULL;
            HRESULT hr = load_reference(src, &item, &CLSID_DirectSoundWave, &IID_IUnknown, (void **)&wave);
            if (FAILED(hr))
                return hr;
            if (h.dwLoopEnd && h.dwLoopStart <= h.dwLoopEnd) {
                IUnknown *region = wave_region(wave, h.dwLoopStart, h.dwLoopEnd);
                com_drop(wave);
                if (!region)
                    return E_OUTOFMEMORY;
                wave = region;
            }
            s64 vol = (s64)header.lVolume + ph.lVolume + h.lVolume;
            u32 i = t->a.n++;
            while (i && events[i - 1].mt > h.rtTime) {
                events[i] = events[i - 1];
                i--;
            }
            events[i] = (struct wave_item){ (MUSIC_TIME)h.rtTime, (MUSIC_TIME)h.rtDuration,
                ph.dwPChannel, vol < -10000 ? -10000 : vol > 0 ? 0 : (LONG)vol,
                h.rtStartOffset, ph.dwVariations, h.dwVariations, h.dwFlags, ph.dwFlags & 15,
                ph.dwLockToPart ? ph.dwLockToPart : (pos | 0x80000000u), wave };
        }
    }
    return S_OK;
}

static HRESULT load_styles(struct track *t, const struct chunk *form, IStream *src)
{
    if (form->id != ID_LIST || form->type != DMUS_FOURCC_STYLE_TRACK_LIST)
        return DMUS_E_INVALIDFILE;
    struct chunk item, time;
    u32 pos = 0, cap = 0;
    while (riff_next(form, &pos, &item)) {
        if (item.id != ID_LIST || item.type != DMUS_FOURCC_STYLE_REF_LIST)
            continue;
        if (!riff_find(&item, DMUS_FOURCC_TIME_STAMP_CHUNK, 0, &time) || time.size < 4)
            return DMUS_E_INVALIDFILE;
        MUSIC_TIME mt = (MUSIC_TIME)rd32(time.data);
        HRESULT hr = ordered_slot(t, &cap, mt);
        if (FAILED(hr))
            return hr;
        struct style_ref *events = t->a.p;
        IDirectMusicStyle *style = NULL;
        hr = load_reference(src, &item, &CLSID_DirectMusicStyle, &IID_IDirectMusicStyle, (void **)&style);
        if (FAILED(hr))
            return hr;
        events[t->a.n++] = (struct style_ref){ mt, style };
    }
    return S_OK;
}

static HRESULT load_maps(struct track *t, const struct chunk *form, IStream *src)
{
    struct chunk item, time;
    u32 pos = 0, cap = 0;
    if (form->id != ID_LIST || form->type != DMUS_FOURCC_PERS_TRACK_LIST)
        return DMUS_E_INVALIDFILE;
    while (riff_next(form, &pos, &item)) {
        if (item.id != ID_LIST || item.type != DMUS_FOURCC_PERS_REF_LIST)
            continue;
        if (!riff_find(&item, DMUS_FOURCC_TIME_STAMP_CHUNK, 0, &time) || time.size < 4)
            return DMUS_E_INVALIDFILE;
        MUSIC_TIME mt = (MUSIC_TIME)rd32(time.data);
        HRESULT hr = ordered_slot(t, &cap, mt);
        if (FAILED(hr))
            return hr;
        IDirectMusicChordMap *map = NULL;
        hr = load_reference(src, &item, &CLSID_DirectMusicChordMap, &IID_IDirectMusicChordMap, (void **)&map);
        if (FAILED(hr))
            return hr;
        ((struct map_ref *)t->a.p)[t->a.n++] = (struct map_ref){ mt, map };
    }
    return S_OK;
}

/* Each crdb stores a sized chord followed by a count, a record size
 * and that many subchords. Keep the data inline for track clones. */
#define SUBCHORD_MIN (offsetof(DMUS_IO_SUBCHORD, bScaleRoot) + 1)
static HRESULT load_chords(struct track *t, const struct chunk *form)
{
    if (form->id != ID_LIST || form->type != DMUS_FOURCC_CHORDTRACK_LIST)
        return DMUS_E_INVALIDFILE;
    struct chunk c;
    u32 scale = 0, pos = 0, cap = 0;
    if (riff_find(form, DMUS_FOURCC_CHORDTRACKHEADER_CHUNK, 0, &c) && c.size >= 4)
        scale = rd32(c.data);
    while (riff_next(form, &pos, &c)) {
        if (c.id != DMUS_FOURCC_CHORDTRACKBODY_CHUNK)
            continue;
        if (c.size < 12)
            return DMUS_E_INVALIDFILE;
        u32 size = rd32(c.data);
        if (size < offsetof(DMUS_IO_CHORD, bFlags) || size > c.size - 12)
            return DMUS_E_INVALIDFILE;
        DMUS_IO_CHORD h = { 0 };
        memcpy(&h, c.data + 4, size < sizeof h ? size : sizeof h);
        u32 count = rd32(c.data + 4 + size), stride = rd32(c.data + 8 + size);
        if (count > DMUS_MAXSUBCHORD || (count && (stride < SUBCHORD_MIN ||
            count > (c.size - size - 12) / stride)))
            return DMUS_E_INVALIDFILE;
        HRESULT hr = ordered_slot(t, &cap, h.mtTime);
        if (FAILED(hr))
            return hr;
        struct chord *events = t->a.p;
        struct chord *e = &events[t->a.n++];
        e->mt = h.mtTime;
        DMUS_CHORD_KEY *k = &e->key;
        memset(k, 0, sizeof *k);
        memcpy(k->wszName, h.wszName, sizeof k->wszName);
        k->wMeasure = h.wMeasure;
        k->bBeat = h.bBeat;
        k->bFlags = h.bFlags;
        k->bKey = scale >> 24;
        k->dwScale = scale & 0xffffff;
        k->bSubChordCount = count;
        for (u32 i = 0; i < count; i++)
            memcpy(&k->SubChordList[i], c.data + 12 + size + i * stride, SUBCHORD_MIN);
    }
    return S_OK;
}

/* DMBT holds timed DMBD forms. They are kept in the order they are sent
 * in, which is not always that of the beats they belong to. */
static HRESULT load_bands(struct track *t, const struct chunk *form, IStream *src)
{
    struct chunk c, bands, item, band;
    u32 pos = 0;
    if (form->id != ID_RIFF || form->type != DMUS_FOURCC_BANDTRACK_FORM)
        return DMUS_E_INVALIDFILE;
    t->autodl = riff_find(form, DMUS_FOURCC_BANDTRACK_CHUNK, 0, &c) && c.size >= 4 && rd32(c.data);
    if (!riff_find(form, ID_LIST, DMUS_FOURCC_BANDS_LIST, &bands))
        return S_OK;
    while (riff_next(&bands, &pos, &item)) {
        struct band_item b = { 0, 0, NULL };
        if (item.id != ID_LIST || item.type != DMUS_FOURCC_BAND_LIST)
            continue;
        if (riff_find(&item, DMUS_FOURCC_BANDITEM_CHUNK2, 0, &c) && c.size >= sizeof(DMUS_IO_BAND_ITEM_HEADER2)) {
            b.logical = (MUSIC_TIME)rd32(c.data);
            b.mt = (MUSIC_TIME)rd32(c.data + 4);
        } else if (riff_find(&item, DMUS_FOURCC_BANDITEM_CHUNK, 0, &c) && c.size >= 4)
            b.mt = b.logical = (MUSIC_TIME)rd32(c.data);
        else
            continue;
        if (!riff_find(&item, ID_RIFF, DMUS_FOURCC_BAND_FORM, &band))
            continue;
        HRESULT hr = band_load(&band, src, &b.band);
        if (FAILED(hr))
            return hr;
        const struct band_item *e = t->a.p;
        u32 i = t->a.n;
        while (i && e[i - 1].mt > b.mt)
            i--;
        struct band_item *at = item_insert(&t->a, sizeof b, i);
        if (!at) {
            IDirectMusicBand_Release(b.band);
            return E_OUTOFMEMORY;
        }
        *at = b;
    }
    return S_OK;
}

static HRESULT load_commands(struct track *t, const struct chunk *c)
{
    struct list l;
    HRESULT hr = items(&l, c, sizeof(DMUS_IO_COMMAND));
    const DMUS_IO_COMMAND *e = l.p;
    for (u32 i = 0; SUCCEEDED(hr) && i < l.n; i++) {
        struct command *n = item_insert(&t->a, sizeof *n, t->a.n);
        if (n)
            *n = (struct command){ e[i].mtTime, { e[i].bCommand, e[i].bGrooveLevel, e[i].bGrooveRange,
                                                  e[i].bRepeatMode } };
        else
            hr = E_OUTOFMEMORY;
    }
    mem_free(l.p);
    return hr;
}

/* A pattern track holds what a style with one pattern would. */
static HRESULT load_patterns(struct track *t, const struct chunk *form, IStream *src)
{
    struct score *s;
    if (form->id != ID_RIFF || form->type != DMUS_FOURCC_PATTERN_FORM)
        return DMUS_E_INVALIDFILE;
    HRESULT hr = score_load(form, src, &s);
    if (FAILED(hr))
        return hr;
    struct motif_item *e = s->patterns ? item_insert(&t->a, sizeof *e, 0) : NULL;
    if (!e) {
        hr = s->patterns ? E_OUTOFMEMORY : S_OK;
        score_drop(s);
        return hr;
    }
    e->score = s;
    e->pattern = s->patterns;
    return S_OK;
}

static HRESULT load(void *of, u8 **mem, u32 size, IStream *src)
{
    static const u32 id[TK_KINDS] = {
        DMUS_FOURCC_SEQ_TRACK, DMUS_FOURCC_TEMPO_TRACK, DMUS_FOURCC_TIMESIG_CHUNK, DMUS_FOURCC_SYSEX_TRACK,
        [TK_COMMAND] = DMUS_FOURCC_COMMANDTRACK_CHUNK, [TK_MUTE] = DMUS_FOURCC_MUTE_CHUNK,
        [TK_SIGN] = DMUS_FOURCC_SIGNPOST_TRACK_CHUNK,
    };
    struct track *t = of;
    struct chunk c, s;
    track_clear(t);
    if (size < 8)
        return DMUS_E_INVALIDFILE;
    riff_open(*mem, size, &c);
    if (t->kind == TK_WAVE)
        return load_waves(t, &c, src);
    if (t->kind == TK_STYLE)
        return load_styles(t, &c, src);
    if (t->kind == TK_MAP)
        return load_maps(t, &c, src);
    if (t->kind == TK_CHORD)
        return load_chords(t, &c);
    if (t->kind == TK_BAND)
        return load_bands(t, &c, src);
    if (t->kind == TK_PATTERN)
        return load_patterns(t, &c, src);
    if (t->kind == TK_MOTIF)
        return S_OK;                    /* only styles make them */
    if (t->kind == TK_SIG && c.id == ID_LIST && c.type == DMUS_FOURCC_TIMESIGTRACK_LIST) {
        if (!riff_find(&c, DMUS_FOURCC_TIMESIG_CHUNK, 0, &s))
            return S_OK;
        c = s;
    }
    if (c.id != id[t->kind])
        return DMUS_E_INVALIDFILE;
    if (t->kind == TK_SYSEX)
        return load_sysex(t, &c);
    if (t->kind == TK_COMMAND)
        return load_commands(t, &c);
    if (t->kind != TK_SEQ)
        return items(&t->a, &c, item_size[t->kind]);
    if (riff_find(&c, DMUS_FOURCC_SEQ_LIST, 0, &s) && FAILED(load_seq(t, &s)))
        return E_OUTOFMEMORY;
    if (riff_find(&c, DMUS_FOURCC_CURVE_LIST, 0, &s) && FAILED(items(&t->cv, &s, CURVE_SIZE))) {
        list_free(TK_SEQ, &t->a);
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

const struct dmobj_kind track_kind[TK_KINDS] = {
    { &CLSID_DirectMusicSeqTrack, 0, NULL, load }, { &CLSID_DirectMusicTempoTrack, 0, NULL, load },
    { &CLSID_DirectMusicTimeSigTrack, 0, NULL, load }, { &CLSID_DirectMusicSysExTrack, 0, NULL, load },
    { &CLSID_DirectMusicBandTrack, 0, NULL, load },
    { &CLSID_DirectMusicChordTrack, 0, NULL, load },
    { &CLSID_DirectMusicStyleTrack, 0, NULL, load },
    { &CLSID_DirectMusicWaveTrack, 0, NULL, load },
    { &CLSID_DirectMusicCommandTrack, 0, NULL, load },
    { &CLSID_DirectMusicMuteTrack, 0, NULL, load },
    { &CLSID_DirectMusicMotifTrack, 0, NULL, load },
    { &CLSID_DirectMusicPatternTrack, 0, NULL, load },
    { &CLSID_DirectMusicSignPostTrack, 0, NULL, load },
    { &CLSID_DirectMusicChordMapTrack, 0, NULL, load },
};

