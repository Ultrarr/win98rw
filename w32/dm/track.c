/* DMIME.DLL: the tracks (IDirectMusicTrack8 + IPersistStream) of
 * sequences, tempos, time signatures, system exclusive messages, bands,
 * chords, commands, mutes, styles, motifs, patterns, waves, chord maps
 * and signposts, loaded
 * from a segment file (trackld.c) or made from a standard MIDI file
 * (smf.c). Play sends the performance messages of a stretch of the
 * segment, stamped through the performance's graph; chords, commands and
 * mutes are asked for with GetParam by the tracks that need them.
 *
 * A sequence track made from a MIDI file also carries its program
 * changes with their banks, and does what the band track of such a
 * segment does: GUID_Download and GUID_Unload send the instruments those
 * programs need, from the collection given with GUID_ConnectToDLSCollection
 * or else the default GM collection, to the ports that play them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "track.h"
#include "variation.h"

const u32 item_size[TK_KINDS] = {
    [TK_SEQ] = sizeof(struct sevt),
    [TK_TEMPO] = sizeof(DMUS_IO_TEMPO_ITEM),
    [TK_SIG] = sizeof(DMUS_IO_TIMESIGNATURE_ITEM),
    [TK_SYSEX] = sizeof(struct sysx),
    [TK_BAND] = sizeof(struct band_item),
    [TK_CHORD] = sizeof(struct chord),
    [TK_STYLE] = sizeof(struct style_ref),
    [TK_WAVE] = sizeof(struct wave_item),
    [TK_COMMAND] = sizeof(struct command),
    [TK_MUTE] = sizeof(DMUS_IO_MUTE),
    [TK_MOTIF] = sizeof(struct motif_item),
    [TK_PATTERN] = sizeof(struct motif_item),
    [TK_SIGN] = sizeof(DMUS_IO_SIGNPOST),       /* only the composer reads them */
    [TK_MAP] = sizeof(struct map_ref),
};

struct tstate {
    u32 pass, seed;                     /* a wave track's variation choices for this playback */
    DWORD group;                        /* the track's in its segment */
    struct player *pl;                  /* of a style, motif or pattern track */
};

static struct track *tk(IDirectMusicTrack8 *t) { return (struct track *)t; }

static const struct com_if t_ifs[] = {
    { &IID_IDirectMusicTrack, 0 }, { &IID_IDirectMusicTrack8, 0 },
    { &IID_IPersistStream, offsetof(struct track, o.ps) }, { &IID_IPersist, offsetof(struct track, o.ps) },
    { NULL, 0 },
};
void list_free(u32 kind, struct list *l)
{
    if (kind == TK_SYSEX)
        free_sysex(l->p, l->n);
    if (kind == TK_STYLE)
        for (u32 i = 0; i < l->n; i++)
            com_drop(((struct style_ref *)l->p)[i].style);
    if (kind == TK_MAP)
        for (u32 i = 0; i < l->n; i++)
            com_drop(((struct map_ref *)l->p)[i].map);
    if (kind == TK_WAVE)
        for (u32 i = 0; i < l->n; i++)
            com_drop(((struct wave_item *)l->p)[i].wave);
    if (kind == TK_BAND)
        for (u32 i = 0; i < l->n; i++)
            com_drop(((struct band_item *)l->p)[i].band);
    if (kind == TK_MOTIF || kind == TK_PATTERN)
        for (u32 i = 0; i < l->n; i++)
            score_drop(((struct motif_item *)l->p)[i].score);
    mem_free(l->p);
    l->p = NULL;
    l->n = 0;
}
void track_clear(struct track *k)
{
    list_free(k->kind, &k->a);
    list_free(TK_SEQ, &k->cv);
    k->patches = 0;
}
static void t_end(struct track *k)
{
    dl_drop(&k->dls, NULL);
    com_drop(k->coll);
    track_clear(k);
}
COM_OBJECT(t, IDirectMusicTrack8, struct track)

static HRESULT WINAPI t_init(IDirectMusicTrack8 *t, IDirectMusicSegment *s) { return S_OK; }
static HRESULT download(struct track *k, IUnknown *to);
static HRESULT WINAPI t_initplay(IDirectMusicTrack8 *t, IDirectMusicSegmentState *ss, IDirectMusicPerformance *p,
                                 void **data, DWORD vid, DWORD flags)
{
    struct tstate *s = mem_alloc(sizeof *s);
    if (!s)
        return E_OUTOFMEMORY;
    struct track *k = tk(t);
    if ((k->kind == TK_STYLE || k->kind == TK_MOTIF || k->kind == TK_PATTERN) && !(s->pl = player_new())) {
        mem_free(s);
        return E_OUTOFMEMORY;
    }
    s->seed = GetTickCount() ^ (u32)(uintptr_t)s;
    s->group = 0xFFFFFFFF;
    IDirectMusicSegment *seg = NULL;
    if (ss && SUCCEEDED(IDirectMusicSegmentState_GetSegment(ss, &seg)) && seg) {
        if (FAILED(IDirectMusicSegment_GetTrackGroup(seg, (IDirectMusicTrack *)t, &s->group)))
            s->group = 0xFFFFFFFF;
        IDirectMusicSegment_Release(seg);
    }
    if (k->autodl && (k->patches || k->kind == TK_BAND))
        download(tk(t), (IUnknown *)p);
    *data = s;
    return S_OK;
}
static HRESULT WINAPI t_endplay(IDirectMusicTrack8 *t, void *data)
{
    if (data)
        player_free(((struct tstate *)data)->pl);
    mem_free(data);
    return S_OK;
}

/* ------------------------------------------------------------ playing */

void track_send(const struct sender *s, DMUS_PMSG *m, MUSIC_TIME mt, u32 pch, DWORD type)
{
    m->mtTime = mt;
    m->dwFlags = DMUS_PMSGF_MUSICTIME | (type == DMUS_PMSGT_CURVE ? DMUS_PMSGF_DX8 : 0);
    m->dwPChannel = pch;
    m->dwVirtualTrackID = s->vid;
    m->dwType = type;
    m->dwGroupID = s->group;
    if (s->g)
        IDirectMusicGraph_StampPMsg(s->g, m);
    if (FAILED(IDirectMusicPerformance_SendPMsg(s->p, m)))
        IDirectMusicPerformance_FreePMsg(s->p, m);
}
void *pmsg_new(const struct sender *s, u32 n)
{
    DMUS_PMSG *m = NULL;
    return SUCCEEDED(IDirectMusicPerformance_AllocPMsg(s->p, n, &m)) ? m : NULL;
}

/* the first index with a time at or after mt */
static u32 first_at(const struct list *l, u32 sz, MUSIC_TIME mt)
{
    u32 lo = 0, hi = l->n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (*item_time(l, sz, mid) < mt)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo;
}

static void play_seq(struct track *t, const struct sender *to, MUSIC_TIME a, MUSIC_TIME b, MUSIC_TIME o)
{
    const struct sevt *ev = t->a.p;
    for (u32 i = first_at(&t->a, sizeof *ev, a); i < t->a.n && ev[i].mt < b; i++) {
        const struct sevt *e = &ev[i];
        MUSIC_TIME at = e->mt + e->off + o;
        u8 kind = e->st & 0xF0;
        if (e->patch) {
            DMUS_PATCH_PMSG *m = pmsg_new(to, sizeof *m);
            if (!m)
                return;
            m->byInstrument = e->b1;
            m->byMSB = e->msb;
            m->byLSB = e->lsb;
            track_send(to, (DMUS_PMSG *)m, at, e->pch, DMUS_PMSGT_PATCH);
        } else if (kind == 0x90) {
            DMUS_NOTE_PMSG *m = pmsg_new(to, sizeof *m);
            if (!m)
                return;
            m->mtDuration = e->dur > 0 ? e->dur : 1;
            m->wMusicValue = e->b1;
            m->bMidiValue = e->b1;
            m->bVelocity = e->b2;
            m->bFlags = DMUS_NOTEF_NOTEON;
            m->bPlayModeFlags = DMUS_PLAYMODE_FIXED;
            m->nOffset = e->off;
            track_send(to, (DMUS_PMSG *)m, at, e->pch, DMUS_PMSGT_NOTE);
        } else {
            DMUS_MIDI_PMSG *m = pmsg_new(to, sizeof *m);
            if (!m)
                return;
            m->bStatus = kind;
            m->bByte1 = e->b1;
            m->bByte2 = e->b2;
            track_send(to, (DMUS_PMSG *)m, at, e->pch, DMUS_PMSGT_MIDI);
        }
    }
    const DMUS_IO_CURVE_ITEM *cv = t->cv.p;
    for (u32 i = first_at(&t->cv, CURVE_SIZE, a); i < t->cv.n && cv[i].mtStart < b; i++) {
        const DMUS_IO_CURVE_ITEM *c = &cv[i];
        DMUS_CURVE_PMSG *m = pmsg_new(to, sizeof *m);
        if (!m)
            return;
        m->mtDuration = c->mtDuration;
        m->mtResetDuration = c->mtResetDuration;
        m->nStartValue = c->nStartValue;
        m->nEndValue = c->nEndValue;
        m->nResetValue = c->nResetValue;
        m->nOffset = c->nOffset;
        m->bType = c->bType;
        m->bCurveShape = c->bCurveShape;
        m->bCCData = c->bCCData;
        m->bFlags = c->bFlags;
        m->wParamType = c->wParamType;
        m->wMergeIndex = c->wMergeIndex;
        track_send(to, (DMUS_PMSG *)m, c->mtStart + c->nOffset + o, c->dwPChannel, DMUS_PMSGT_CURVE);
    }
}

/* The i-th event at time at. */
static void play_item(const struct track *t, u32 i, const struct sender *to, MUSIC_TIME at,
                      const struct tstate *state)
{
    if (t->kind == TK_TEMPO) {
        DMUS_TEMPO_PMSG *m = pmsg_new(to, sizeof *m);
        if (!m)
            return;
        m->dblTempo = ((DMUS_IO_TEMPO_ITEM *)t->a.p)[i].dblTempo;
        track_send(to, (DMUS_PMSG *)m, at, 0, DMUS_PMSGT_TEMPO);
    } else if (t->kind == TK_WAVE) {
        const struct wave_item *e = (struct wave_item *)t->a.p + i;
        u32 seed = (state ? state->seed : 0) ^ e->group;
        if (!(e->item_mask & variation_bit(e->part_mask, state ? state->pass : 0, e->mode, seed)))
            return;
        DMUS_WAVE_PMSG *m = pmsg_new(to, sizeof *m);
        if (!m)
            return;
        m->punkUser = com_ref(e->wave);
        m->bFlags = e->flags & (DMUS_WAVEF_STREAMING | DMUS_WAVEF_IGNORELOOPS | DMUS_WAVEF_NOINVALIDATE);
        m->rtStartOffset = e->offset;
        m->rtDuration = e->duration;
        m->lVolume = e->volume;
        track_send(to, (DMUS_PMSG *)m, at, e->pch, DMUS_PMSGT_WAVE);
    } else if (t->kind == TK_SIG) {
        const DMUS_IO_TIMESIGNATURE_ITEM *e = (DMUS_IO_TIMESIGNATURE_ITEM *)t->a.p + i;
        DMUS_TIMESIG_PMSG *m = pmsg_new(to, sizeof *m);
        if (!m)
            return;
        m->bBeatsPerMeasure = e->bBeatsPerMeasure;
        m->bBeat = e->bBeat;
        m->wGridsPerBeat = e->wGridsPerBeat;
        track_send(to, (DMUS_PMSG *)m, at, 0, DMUS_PMSGT_TIMESIG);
    } else {
        const struct sysx *e = (struct sysx *)t->a.p + i;
        DMUS_SYSEX_PMSG *m = pmsg_new(to, offsetof(DMUS_SYSEX_PMSG, abData) + e->len);
        if (!m)
            return;
        m->dwLen = e->len;
        memcpy(m->abData, e->data, e->len);
        track_send(to, (DMUS_PMSG *)m, at, e->pch, DMUS_PMSGT_SYSEX);
    }
}

#define RESTART (DMUS_TRACKF_START | DMUS_TRACKF_SEEK | DMUS_TRACKF_LOOP | DMUS_TRACKF_FLUSH)

/* The bands of [a, b), and when play starts at a those that belong to an
 * earlier beat, a tick ahead of the notes. */
static void play_bands(const struct track *k, const struct sender *to, MUSIC_TIME a, MUSIC_TIME b, MUSIC_TIME o,
                       int restart)
{
    const struct band_item *e = k->a.p;
    u32 i = first_at(&k->a, sizeof *e, a);
    if (restart)
        for (u32 n = 0; n < i; n++)
            band_play(e[n].band, to, (e[n].logical < a ? a - 1 : e[n].mt) + o);
    for (; i < k->a.n && e[i].mt < b; i++)
        band_play(e[i].band, to, e[i].mt + o);
}

static void send_sig(const struct sender *to, const DMUS_TIMESIGNATURE *sig, MUSIC_TIME at, DWORD pch)
{
    DMUS_TIMESIG_PMSG *m = pmsg_new(to, sizeof *m);
    if (!m)
        return;
    m->bBeatsPerMeasure = sig->bBeatsPerMeasure;
    m->bBeat = sig->bBeat;
    m->wGridsPerBeat = sig->wGridsPerBeat;
    track_send(to, (DMUS_PMSG *)m, at, pch, DMUS_PMSGT_TIMESIG);
}

/* A style, motif or pattern track. restart: 1 play starts here, 2 it goes
 * back to here (Invalidate), which repeats the time signature. */
static void play_styles(const struct track *k, struct tstate *state, const struct sender *to,
                        IDirectMusicSegmentState *ss, MUSIC_TIME a, MUSIC_TIME b, MUSIC_TIME o, int restart)
{
    struct playing c = { .out = *to, .offset = o, .from_perf = (u8)ss_follows(ss) };
    u32 sz = item_size[k->kind], i = first_at(&k->a, sz, a);
    if (ss)
        IDirectMusicSegmentState_GetSegment(ss, &c.seg);
    if (i && (i == k->a.n || *item_time(&k->a, sz, i) > a))
        i--;                            /* the one in force at a */
    for (; i < k->a.n && *item_time(&k->a, sz, i) < b; i++) {
        MUSIC_TIME first = *item_time(&k->a, sz, i), last = i + 1 < k->a.n ? *item_time(&k->a, sz, i + 1) : MT_MAX;
        MUSIC_TIME from = a > first ? a : first, to_mt = b < last ? b : last;
        const struct pattern *only = NULL;
        struct score *s;
        if (k->kind == TK_STYLE)
            s = style_score(((struct style_ref *)k->a.p)[i].style);
        else {
            const struct motif_item *m = (struct motif_item *)k->a.p + i;
            s = m->score;
            only = m->pattern;
        }
        if (!s || from >= to_mt)
            continue;
        if ((restart || from == first) && k->kind != TK_MOTIF && !k->off)
            send_sig(to, &s->sig, from + o, 0);
        player_play(state->pl, &c, s, only, first, last, from, to_mt, (restart & 1) || from == first);
        restart = 0;
    }
    com_drop(c.seg);
}

static HRESULT WINAPI t_play(IDirectMusicTrack8 *t, void *data, MUSIC_TIME a, MUSIC_TIME b, MUSIC_TIME o, DWORD flags,
                             IDirectMusicPerformance *p, IDirectMusicSegmentState *ss, DWORD vid)
{
    struct track *k = tk(t);
    struct tstate *state = data;
    if (!p)
        return E_POINTER;
    if (state) {
        if (flags & DMUS_TRACKF_START)
            state->pass = 0;
        else if (flags & DMUS_TRACKF_LOOP)
            state->pass++;
    }
    if ((flags & DMUS_TRACKF_PLAY_OFF) || k->kind == TK_MUTE)
        return S_OK;
    if (k->kind == TK_CHORD || k->kind == TK_COMMAND) {
        u32 sz = item_size[k->kind];
        for (u32 i = first_at(&k->a, sz, a); ss && i < k->a.n && *item_time(&k->a, sz, i) < b; i++) {
            const struct command *e = k->a.p;
            int emb = k->kind == TK_COMMAND && e[i].c.bCommand;
            track_notify(ss, k->kind == TK_CHORD ? &GUID_NOTIFICATION_CHORD : &GUID_NOTIFICATION_COMMAND,
                         emb ? DMUS_NOTIFICATION_EMBELLISHMENT : DMUS_NOTIFICATION_GROOVE,
                         *item_time(&k->a, sz, i) + o);
        }
        return S_OK;
    }
    IDirectMusicGraph *g = NULL;
    IDirectMusicPerformance_QueryInterface(p, &IID_IDirectMusicGraph, (void **)&g);
    struct sender to = { p, g, vid, 0xFFFFFFFF };
    int restart = (flags & RESTART) != 0;
    if (k->kind == TK_SEQ)
        play_seq(k, &to, a, b, o);
    else if (k->kind == TK_BAND || k->kind == TK_STYLE || k->kind == TK_MOTIF || k->kind == TK_PATTERN) {
        if (state)
            to.group = state->group;
        if (k->kind == TK_BAND)
            play_bands(k, &to, a, b, o, restart);
        else if (state)
            play_styles(k, state, &to, ss, a, b, o, restart | (flags & DMUS_TRACKF_FLUSH ? 2 : 0));
    } else if (!k->off) {
        u32 sz = item_size[k->kind], i = first_at(&k->a, sz, a);
        /* starting part way: the tempo or time signature in force there */
        if (restart && (k->kind == TK_TEMPO || k->kind == TK_SIG) && i > 0 &&
            (i == k->a.n || *item_time(&k->a, sz, i) > a))
            play_item(k, i - 1, &to, a + o, NULL);
        for (; i < k->a.n && *item_time(&k->a, sz, i) < b; i++)
            play_item(k, i, &to, *item_time(&k->a, sz, i) + o, k->kind == TK_WAVE ? state : NULL);
    }
    if (g)
        IDirectMusicGraph_Release(g);
    return S_OK;
}

/* ------------------------------------------------------------ parameters */

static int one_of(REFGUID g, const GUID *const *list)
{
    for (; *list; list++)
        if (same_guid(g, *list))
            return 1;
    return 0;
}

/* what the tracks of each kind know */
static const GUID *const dl_params[] = {
    &GUID_Download, &GUID_Unload, &GUID_DownloadToAudioPath, &GUID_UnloadFromAudioPath, &GUID_ConnectToDLSCollection,
    &GUID_StandardMIDIFile, &GUID_Enable_Auto_Download, &GUID_Disable_Auto_Download, NULL,
};
static const GUID *const band_params[] = { &GUID_BandParam, &GUID_IDirectMusicBand, &GUID_Clear_All_Bands, NULL };
static const GUID *const tempo_params[] = { &GUID_TempoParam, &GUID_DisableTempo, &GUID_EnableTempo, NULL };
static const GUID *const sig_params[] = { &GUID_TimeSignature, &GUID_DisableTimeSig, &GUID_EnableTimeSig, NULL };
static const GUID *const style_params[] = { &GUID_IDirectMusicStyle, NULL };
static const GUID *const chord_params[] = { &GUID_ChordParam, &GUID_RhythmParam, NULL };
static const GUID *const command_params[] = { &GUID_CommandParam, &GUID_CommandParam2, &GUID_CommandParamNext, NULL };
static const GUID *const map_params[] = { &GUID_IDirectMusicChordMap, NULL };
static const GUID *const mute_params[] = { &GUID_MuteParam, NULL };
static const GUID *const motif_params[] = { &GUID_DisableTimeSig, &GUID_EnableTimeSig, &GUID_Valid_Start_Time, NULL };

static HRESULT WINAPI t_supported(IDirectMusicTrack8 *t, REFGUID g)
{
    struct track *k = tk(t);
    int ok = 0;
    if (!g)
        return E_POINTER;
    switch (k->kind) {
    case TK_SEQ:
        ok = k->patches && one_of(g, dl_params);
        break;
    case TK_BAND:
        ok = one_of(g, dl_params) || one_of(g, band_params);
        break;
    case TK_STYLE:
        ok = one_of(g, style_params) || one_of(g, sig_params);
        break;
    case TK_CHORD:
        ok = one_of(g, chord_params);
        break;
    case TK_TEMPO:
        ok = one_of(g, tempo_params);
        break;
    case TK_SIG:
    case TK_PATTERN:
        ok = one_of(g, sig_params) || (k->kind == TK_PATTERN && same_guid(g, &GUID_Valid_Start_Time));
        break;
    case TK_COMMAND:
        ok = one_of(g, command_params);
        break;
    case TK_MUTE:
        ok = one_of(g, mute_params);
        break;
    case TK_MOTIF:
        ok = one_of(g, motif_params);
        break;
    case TK_MAP:
        ok = one_of(g, map_params);
        break;
    }
    return ok ? S_OK : DMUS_E_TYPE_UNSUPPORTED;
}

/* the beats of a measure on which chords start; next is the first change
 * past the end of the measure */
static HRESULT get_rhythm(const struct list *l, MUSIC_TIME mt, MUSIC_TIME *next, DMUS_RHYTHM_PARAM *r)
{
    const struct chord *e = l->p;
    if (!r->TimeSig.bBeat || !r->TimeSig.bBeatsPerMeasure)
        return E_INVALIDARG;
    MUSIC_TIME beat = 4 * DMUS_PPQ / r->TimeSig.bBeat, len = beat * r->TimeSig.bBeatsPerMeasure;
    MUSIC_TIME start = mt >= 0 ? mt - mt % len : 0;
    u32 i = first_at(l, sizeof *e, start);
    r->dwRhythmPattern = 0;
    for (; i < l->n && e[i].mt - start < len; i++)
        if ((e[i].mt - start) / beat < 32)
            r->dwRhythmPattern |= 1u << (e[i].mt - start) / beat;
    while (i < l->n && e[i].mt - start == len)
        i++;
    if (next)
        *next = i < l->n ? e[i].mt - mt : 0;
    return S_OK;
}

/* A command with the level 0 keeps the level before it. Before the first
 * command there is a groove of the middle level. */
static HRESULT get_command(const struct list *l, REFGUID g, MUSIC_TIME mt, MUSIC_TIME *next, void *v)
{
    const struct command *e = l->p;
    u32 i = mt == MT_MAX ? l->n : first_at(l, sizeof *e, mt + 1);
    DMUS_COMMAND_PARAM_2 c = { 0, DMUS_COMMANDT_GROOVE, 62, 0, 0 };
    if (next)
        *next = i < l->n ? e[i].mt - mt : 0;
    if (same_guid(g, &GUID_CommandParamNext)) {
        if (i == l->n)
            return DMUS_E_NOT_FOUND;
        i++;
        if (next)
            *next = i < l->n ? e[i].mt - mt : 0;
    }
    if (i--) {
        BYTE level = 62;
        for (u32 n = i + 1; n--;)
            if (e[n].c.bGrooveLevel) {
                level = e[n].c.bGrooveLevel;
                break;
            }
        c = (DMUS_COMMAND_PARAM_2){ e[i].mt - mt, e[i].c.bCommand, level, e[i].c.bGrooveRange, e[i].c.bRepeatMode };
    }
    if (same_guid(g, &GUID_CommandParam))
        *(DMUS_COMMAND_PARAM *)v = (DMUS_COMMAND_PARAM){ c.bCommand, c.bGrooveLevel, c.bGrooveRange, c.bRepeatMode };
    else
        *(DMUS_COMMAND_PARAM_2 *)v = c;
    return S_OK;
}

static HRESULT get_mute(const struct list *l, MUSIC_TIME mt, MUSIC_TIME *next, DMUS_MUTE_PARAM *v)
{
    const DMUS_IO_MUTE *e = l->p;
    v->dwPChannelMap = v->dwPChannel;
    v->fMute = FALSE;
    if (next)
        *next = 0;
    for (u32 i = 0; i < l->n; i++) {
        if (e[i].dwPChannel != v->dwPChannel)
            continue;
        if (e[i].mtTime > mt) {
            if (next)
                *next = e[i].mtTime - mt;
            break;
        }
        v->dwPChannelMap = e[i].dwPChannelMap;
        v->fMute = e[i].dwPChannelMap == 0xFFFFFFFF;
    }
    return S_OK;
}

/* bands go by the beat they belong to, and next is a segment time, not
 * the distance to it: SE's answers */
static HRESULT get_band(const struct list *l, MUSIC_TIME mt, MUSIC_TIME *next, DMUS_BAND_PARAM *v)
{
    const struct band_item *e = l->p, *best = NULL;
    MUSIC_TIME after = MT_MAX;
    for (u32 i = 0; i < l->n; i++)
        if (e[i].logical > mt)
            after = e[i].logical < after ? e[i].logical : after;
        else if (!best || e[i].logical >= best->logical)
            best = &e[i];
    if (next)
        *next = after == MT_MAX ? 0 : after;
    if (!best)
        return DMUS_E_NOT_FOUND;
    *v = (DMUS_BAND_PARAM){ best->mt, com_ref(best->band) };
    return S_OK;
}

static HRESULT WINAPI t_getparam(IDirectMusicTrack8 *t, REFGUID g, MUSIC_TIME mt, MUSIC_TIME *next, void *v)
{
    struct track *k = tk(t);
    if (!g || !v)
        return E_POINTER;
    if (t_supported(t, g) != S_OK || k->kind == TK_SEQ ||
        same_guid(g, &GUID_DisableTempo) || same_guid(g, &GUID_EnableTempo) ||
        same_guid(g, &GUID_DisableTimeSig) || same_guid(g, &GUID_EnableTimeSig) ||
        (k->kind == TK_BAND && !same_guid(g, &GUID_BandParam)))
        return DMUS_E_GET_UNSUPPORTED;
    if (same_guid(g, &GUID_Valid_Start_Time))
        return DMUS_E_NOT_FOUND;        /* motifs may start anywhere */
    if (k->kind == TK_BAND)
        return get_band(&k->a, mt, next, v);
    if (k->kind == TK_COMMAND)
        return get_command(&k->a, g, mt, next, v);
    if (k->kind == TK_MUTE)
        return get_mute(&k->a, mt, next, v);
    if (k->kind == TK_CHORD && same_guid(g, &GUID_RhythmParam))
        return get_rhythm(&k->a, mt, next, v);
    /* the item in force at mt; times are from there */
    u32 sz = item_size[k->kind], i = mt == MT_MAX ? k->a.n : first_at(&k->a, sz, mt + 1);
    if (next)
        *next = i < k->a.n ? *item_time(&k->a, sz, i) - mt : 0;
    if (!i--)
        return DMUS_E_NOT_FOUND;
    if (k->kind == TK_STYLE) {
        const struct style_ref *e = (struct style_ref *)k->a.p + i;
        if (same_guid(g, &GUID_IDirectMusicStyle))
            *(IDirectMusicStyle **)v = com_ref(e->style);
        else {
            HRESULT hr = IDirectMusicStyle_GetTimeSignature(e->style, (DMUS_TIMESIGNATURE *)v);
            if (FAILED(hr))
                return hr;
            ((DMUS_TIMESIGNATURE *)v)->mtTime = e->mt - mt;
        }
    } else if (k->kind == TK_PATTERN) {
        *(DMUS_TIMESIGNATURE *)v = ((struct motif_item *)k->a.p)[i].score->sig;
        ((DMUS_TIMESIGNATURE *)v)->mtTime = -mt;
    } else if (k->kind == TK_MAP) {
        *(IDirectMusicChordMap **)v = com_ref(((struct map_ref *)k->a.p)[i].map);
    } else if (k->kind == TK_CHORD) {
        *(DMUS_CHORD_KEY *)v = ((const struct chord *)k->a.p)[i].key;
    } else if (k->kind == TK_TEMPO) {
        const DMUS_IO_TEMPO_ITEM *e = (DMUS_IO_TEMPO_ITEM *)k->a.p + i;
        DMUS_TEMPO_PARAM *r = v;
        r->mtTime = e->lTime - mt;
        r->dblTempo = e->dblTempo;
    } else {
        const DMUS_IO_TIMESIGNATURE_ITEM *e = (DMUS_IO_TIMESIGNATURE_ITEM *)k->a.p + i;
        DMUS_TIMESIGNATURE *r = v;
        r->mtTime = e->lTime - mt;
        r->bBeatsPerMeasure = e->bBeatsPerMeasure;
        r->bBeat = e->bBeat;
        r->wGridsPerBeat = e->wGridsPerBeat;
    }
    return S_OK;
}

void *item_insert(struct list *l, u32 sz, u32 i)
{
    if (l->n >= 0x7fffffffu / sz)
        return NULL;
    u8 *p = mem_grow(l->p, (l->n + 1) * sz);
    if (!p)
        return NULL;
    l->p = p;
    memmove(p + (i + 1) * sz, p + i * sz, (l->n - i) * sz);
    memset(p + i * sz, 0, sz);
    l->n++;
    return p + i * sz;
}
/* The item that starts at mt, or a new one there, so that the list stays
 * ordered for first_at(). */
static void *item_at(struct list *l, u32 sz, MUSIC_TIME mt)
{
    u32 i = mt == MT_MAX ? l->n : first_at(l, sz, mt + 1);
    if (i && *item_time(l, sz, i - 1) == mt)
        return item_time(l, sz, i - 1);
    MUSIC_TIME *e = item_insert(l, sz, i);
    if (e)
        *e = mt;
    return e;
}

static HRESULT set_chord(struct list *l, MUSIC_TIME mt, const DMUS_CHORD_KEY *key)
{
    if (!key)
        return E_POINTER;
    if (key->bSubChordCount > DMUS_MAXSUBCHORD)
        return E_INVALIDARG;
    struct chord *e = item_at(l, sizeof *e, mt);
    if (!e)
        return E_OUTOFMEMORY;
    e->key = *key;
    return S_OK;
}
static HRESULT set_command(struct list *l, MUSIC_TIME mt, REFGUID g, const void *v)
{
    if (!v)
        return E_POINTER;
    if (same_guid(g, &GUID_CommandParamNext))
        return DMUS_E_SET_UNSUPPORTED;
    struct command *e = item_at(l, sizeof *e, mt);
    if (!e)
        return E_OUTOFMEMORY;
    const DMUS_COMMAND_PARAM_2 *c = v;
    e->c = same_guid(g, &GUID_CommandParam)
               ? *(const DMUS_COMMAND_PARAM *)v
               : (DMUS_COMMAND_PARAM){ c->bCommand, c->bGrooveLevel, c->bGrooveRange, c->bRepeatMode };
    return S_OK;
}
static HRESULT set_mute(struct list *l, MUSIC_TIME mt, const DMUS_MUTE_PARAM *v)
{
    if (!v)
        return E_POINTER;
    u32 i = mt == MT_MAX ? l->n : first_at(l, sizeof(DMUS_IO_MUTE), mt + 1);
    DMUS_IO_MUTE *e = item_insert(l, sizeof *e, i);     /* the last one at a time counts */
    if (!e)
        return E_OUTOFMEMORY;
    *e = (DMUS_IO_MUTE){ mt, v->dwPChannel, v->fMute ? 0xFFFFFFFF : v->dwPChannelMap };
    return S_OK;
}
static HRESULT set_band(struct list *l, MUSIC_TIME mt, MUSIC_TIME physical, IDirectMusicBand *b)
{
    if (!b)
        return E_POINTER;
    struct band_item *e = item_at(l, sizeof *e, physical);
    if (!e)
        return E_OUTOFMEMORY;
    e->logical = mt;
    com_set(&e->band, b);
    return S_OK;
}

static HRESULT set_map(struct list *l, MUSIC_TIME mt, IDirectMusicChordMap *m)
{
    if (!m)
        return E_POINTER;
    struct map_ref *e = item_at(l, sizeof *e, mt);
    if (!e)
        return E_OUTOFMEMORY;
    com_set(&e->map, m);
    return S_OK;
}

static HRESULT download(struct track *k, IUnknown *to)
{
    struct perf *p = perf_from(to);
    HRESULT res = S_OK;
    if (!p)
        return E_INVALIDARG;
    if (k->kind == TK_BAND) {
        for (u32 i = 0; i < k->a.n; i++) {
            HRESULT hr = band_download(((struct band_item *)k->a.p)[i].band, p);
            if (hr != S_OK)
                res = hr;
        }
        return res;
    }
    IDirectMusicCollection *c = com_ref(k->coll);
    if (!c && !(c = gm_collection()))
        return DMUS_E_NOT_FOUND;
    for (u32 i = 0; i < k->a.n; i++) {
        const struct sevt *e = (struct sevt *)k->a.p + i;
        if (!e->patch)
            continue;
        u32 patch = (u32)e->msb << 16 | (u32)e->lsb << 8 | e->b1;
        if ((e->pch & 15) == 9)
            patch |= 0x80000000u;
        if (dl_add(&k->dls, p, c, e->pch, patch, patch) != S_OK)
            res = S_FALSE;
    }
    IDirectMusicCollection_Release(c);
    return res;
}

static HRESULT WINAPI t_setparam(IDirectMusicTrack8 *t, REFGUID g, MUSIC_TIME mt, void *v)
{
    struct track *k = tk(t);
    struct band_item *b = k->kind == TK_BAND ? k->a.p : NULL;
    if (!g)
        return E_POINTER;
    if (t_supported(t, g) != S_OK || same_guid(g, &GUID_RhythmParam) || same_guid(g, &GUID_IDirectMusicStyle) ||
        same_guid(g, &GUID_Valid_Start_Time) || (k->kind == TK_PATTERN && same_guid(g, &GUID_TimeSignature)))
        return DMUS_E_SET_UNSUPPORTED;
    if (k->kind == TK_CHORD)
        return set_chord(&k->a, mt, v);
    if (k->kind == TK_COMMAND)
        return set_command(&k->a, mt, g, v);
    if (k->kind == TK_MAP)
        return set_map(&k->a, mt, v);
    if (k->kind == TK_MUTE)
        return set_mute(&k->a, mt, v);
    if (same_guid(g, &GUID_BandParam))
        return v ? set_band(&k->a, mt, ((DMUS_BAND_PARAM *)v)->mtTimePhysical, ((DMUS_BAND_PARAM *)v)->pBand) : E_POINTER;
    if (same_guid(g, &GUID_IDirectMusicBand))
        return set_band(&k->a, mt, mt, v);
    if (same_guid(g, &GUID_Clear_All_Bands))
        list_free(TK_BAND, &k->a);
    else if (same_guid(g, &GUID_DisableTempo) || same_guid(g, &GUID_DisableTimeSig))
        k->off = 1;
    else if (same_guid(g, &GUID_EnableTempo) || same_guid(g, &GUID_EnableTimeSig))
        k->off = 0;
    else if (same_guid(g, &GUID_Download) || same_guid(g, &GUID_DownloadToAudioPath))
        return v ? download(k, v) : E_POINTER;
    else if (same_guid(g, &GUID_Unload) || same_guid(g, &GUID_UnloadFromAudioPath)) {
        struct perf *p = v ? perf_from(v) : NULL;
        if (!p)
            return E_INVALIDARG;
        dl_drop(&k->dls, p);
        for (u32 i = 0; b && i < k->a.n; i++)
            band_unload(b[i].band, p);
    } else if (same_guid(g, &GUID_ConnectToDLSCollection)) {
        com_set(&k->coll, NULL);
        if (v)
            IUnknown_QueryInterface((IUnknown *)v, &IID_IDirectMusicCollection, (void **)&k->coll);
        for (u32 i = 0; b && i < k->a.n; i++)
            band_connect(b[i].band, k->coll);
    } else if (same_guid(g, &GUID_Enable_Auto_Download))
        k->autodl = 1;
    else if (same_guid(g, &GUID_Disable_Auto_Download))
        k->autodl = 0;
    return S_OK;                        /* GUID_StandardMIDIFile: banks are kept as they are */
}

/* chords and commands are the notifications a track makes itself */
static HRESULT makes(const struct track *k, REFGUID g)
{
    if (!g)
        return E_POINTER;
    return (k->kind == TK_CHORD && same_guid(g, &GUID_NOTIFICATION_CHORD)) ||
           (k->kind == TK_COMMAND && same_guid(g, &GUID_NOTIFICATION_COMMAND)) ? S_OK : E_NOTIMPL;
}
static HRESULT WINAPI t_addnote(IDirectMusicTrack8 *t, REFGUID g) { return makes(tk(t), g); }
static HRESULT WINAPI t_remnote(IDirectMusicTrack8 *t, REFGUID g) { return makes(tk(t), g); }

/* kinds whose item in force at the start of a part belongs to it */
static int holds(u32 kind) { return kind == TK_CHORD || kind == TK_COMMAND || kind == TK_MOTIF || kind == TK_PATTERN || kind == TK_MAP; }

/* Times in the copy are relative to a. What holds at a already
 * continues from zero unless something new starts exactly there. */
static int list_part(struct list *to, const struct list *from, u32 sz, MUSIC_TIME a, MUSIC_TIME b, int hold)
{
    u32 start = first_at(from, sz, a), end = first_at(from, sz, b);
    if (hold && start && a < b && (start == from->n || *item_time(from, sz, start) > a))
        start--;
    if (start >= end)
        return 1;
    if (!(to->p = mem_alloc((end - start) * sz)))
        return 0;
    to->n = end - start;
    memcpy(to->p, item_time(from, sz, start), to->n * sz);
    for (u32 i = 0; i < to->n; i++) {
        MUSIC_TIME *mt = item_time(to, sz, i);
        *mt = *mt < a ? 0 : *mt - a;
    }
    return 1;
}

static struct track *track_new(u32 kind);
static HRESULT WINAPI t_clone(IDirectMusicTrack8 *t, MUSIC_TIME a, MUSIC_TIME b, IDirectMusicTrack **out)
{
    struct track *k = tk(t), *n;
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (b <= a)
        b = MT_MAX;
    if (!(n = track_new(k->kind)))
        return E_OUTOFMEMORY;
    if (!list_part(&n->cv, &k->cv, CURVE_SIZE, a, b, 0) ||
        !list_part(&n->a, &k->a, item_size[k->kind], a, b, holds(k->kind)) ||
        (k->kind == TK_SYSEX && !clone_sysex(&n->a))) {
        t_release(&n->iface);
        return E_OUTOFMEMORY;
    }
    if (k->kind == TK_STYLE)
        for (u32 i = 0; i < n->a.n; i++)
            IDirectMusicStyle_AddRef(((struct style_ref *)n->a.p)[i].style);
    if (k->kind == TK_MAP)
        for (u32 i = 0; i < n->a.n; i++)
            IDirectMusicChordMap_AddRef(((struct map_ref *)n->a.p)[i].map);
    if (k->kind == TK_WAVE)
        for (u32 i = 0; i < n->a.n; i++)
            IUnknown_AddRef(((struct wave_item *)n->a.p)[i].wave);
    if (k->kind == TK_BAND)
        for (u32 i = 0; i < n->a.n; i++)
            IDirectMusicBand_AddRef(((struct band_item *)n->a.p)[i].band);
    if (k->kind == TK_MOTIF || k->kind == TK_PATTERN)
        for (u32 i = 0; i < n->a.n; i++)
            score_ref(((struct motif_item *)n->a.p)[i].score);
    n->patches = k->patches;
    n->autodl = k->autodl;
    n->off = k->off;
    *out = (IDirectMusicTrack *)&n->iface;
    return S_OK;
}

/* DX8: reference time play is not used by our segments, which play in
 * music time; the times pass through */
static HRESULT WINAPI t_playex(IDirectMusicTrack8 *t, void *data, REFERENCE_TIME a, REFERENCE_TIME b,
                               REFERENCE_TIME o, DWORD flags, IDirectMusicPerformance *p, IDirectMusicSegmentState *ss,
                               DWORD vid)
{
    return t_play(t, data, (MUSIC_TIME)a, (MUSIC_TIME)b, (MUSIC_TIME)o, flags & ~DMUS_TRACKF_CLOCK, p, ss, vid);
}
static HRESULT WINAPI t_getparamex(IDirectMusicTrack8 *t, REFGUID g, REFERENCE_TIME rt, REFERENCE_TIME *next, void *v,
                                   void *data, DWORD flags)
{
    MUSIC_TIME n = 0;
    HRESULT hr = t_getparam(t, g, (MUSIC_TIME)rt, &n, v);
    if (next)
        *next = n;
    return hr;
}
static HRESULT WINAPI t_setparamex(IDirectMusicTrack8 *t, REFGUID g, REFERENCE_TIME rt, void *v, void *data,
                                   DWORD flags)
{
    return t_setparam(t, g, (MUSIC_TIME)rt, v);
}
static HRESULT WINAPI t_compose(IDirectMusicTrack8 *t, IUnknown *c, DWORD grp, IDirectMusicTrack **out) { return E_NOTIMPL; }
static HRESULT WINAPI t_join(IDirectMusicTrack8 *t, IDirectMusicTrack *n, MUSIC_TIME mt, IUnknown *c, DWORD grp,
                             IDirectMusicTrack **out)
{
    return E_NOTIMPL;
}

static const IDirectMusicTrack8Vtbl track_vt = {
    t_qi, t_addref, t_release, t_init, t_initplay, t_endplay, t_play, t_getparam, t_setparam, t_supported,
    t_addnote, t_remnote, t_clone, t_playex, t_getparamex, t_setparamex, t_compose, t_join,
};

/* ------------------------------------------------------------ creation */

static struct track *track_new(u32 kind)
{
    struct track *t = mem_alloc(sizeof *t);
    if (!t)
        return NULL;
    t->iface.lpVtbl = (IDirectMusicTrack8Vtbl *)&track_vt;
    dmobj_init(&t->o, t, &track_kind[kind]);
    t->ref = 1;
    t->kind = kind;
    com_add();
    return t;
}
static HRESULT create(u32 kind, REFIID r, void **out)
{
    struct track *t = track_new(kind);
    if (!t)
        return E_OUTOFMEMORY;
    HRESULT hr = t_qi(&t->iface, r, out);
    t_release(&t->iface);
    return hr;
}
HRESULT seqtrack_create(REFIID r, void **out) { return create(TK_SEQ, r, out); }
HRESULT tempotrack_create(REFIID r, void **out) { return create(TK_TEMPO, r, out); }
HRESULT timesigtrack_create(REFIID r, void **out) { return create(TK_SIG, r, out); }
HRESULT sysextrack_create(REFIID r, void **out) { return create(TK_SYSEX, r, out); }
HRESULT wavetrack_create(REFIID r, void **out) { return create(TK_WAVE, r, out); }
HRESULT styletrack_create(REFIID r, void **out) { return create(TK_STYLE, r, out); }
HRESULT chordtrack_create(REFIID r, void **out) { return create(TK_CHORD, r, out); }
HRESULT bandtrack_create(REFIID r, void **out) { return create(TK_BAND, r, out); }
HRESULT commandtrack_create(REFIID r, void **out) { return create(TK_COMMAND, r, out); }
HRESULT mutetrack_create(REFIID r, void **out) { return create(TK_MUTE, r, out); }
HRESULT motiftrack_create(REFIID r, void **out) { return create(TK_MOTIF, r, out); }
HRESULT patterntrack_create(REFIID r, void **out) { return create(TK_PATTERN, r, out); }
HRESULT signposttrack_create(REFIID r, void **out) { return create(TK_SIGN, r, out); }
HRESULT chordmaptrack_create(REFIID r, void **out) { return create(TK_MAP, r, out); }

/* a track of a kind with one item, which goes to *item zeroed */
static IDirectMusicTrack *track_one(u32 kind, void **item)
{
    struct track *t = track_new(kind);
    if (t && !(*item = item_insert(&t->a, item_size[kind], 0))) {
        t_release(&t->iface);
        t = NULL;
    }
    return (IDirectMusicTrack *)t;
}
IDirectMusicTrack *band_track(IDirectMusicBand *b, MUSIC_TIME mt, MUSIC_TIME logical)
{
    struct band_item *e;
    IDirectMusicTrack *t = track_one(TK_BAND, (void **)&e);
    if (t)
        *e = (struct band_item){ mt, logical, com_ref(b) };
    return t;
}
IDirectMusicTrack *motif_track(struct score *s, const struct pattern *p)
{
    struct motif_item *e;
    IDirectMusicTrack *t = track_one(TK_MOTIF, (void **)&e);
    if (t)
        *e = (struct motif_item){ 0, score_ref(s), p };
    return t;
}

IDirectMusicTrack *track_of_list(u32 kind, struct list *l)
{
    struct track *t = track_new(kind);
    if (!t)
        return NULL;
    t->a = *l;
    l->p = NULL;
    l->n = 0;
    return (IDirectMusicTrack *)&t->iface;
}
struct list *track_list(IDirectMusicTrack *t, u32 kind)
{
    struct track *k = (struct track *)t;
    return t && t->lpVtbl == (const IDirectMusicTrackVtbl *)&track_vt && k->kind == kind ? &k->a : NULL;
}

IDirectMusicTrack *track_from_smf(u32 kind, struct smf *s)
{
    struct track *t = s->l[kind].n ? (struct track *)track_of_list(kind, &s->l[kind]) : NULL;
    if (!t)
        return NULL;
    if (kind == TK_SEQ)
        for (u32 i = 0; i < t->a.n && !t->patches; i++)
            t->patches = ((struct sevt *)t->a.p)[i].patch;
    return (IDirectMusicTrack *)&t->iface;
}
