/* DMIME.DLL: the performance (CLSID_DirectMusicPerformance,
 * IDirectMusicPerformance8): time, messages and segment states. Its
 * interface is in perfif.c, its audiopaths in apath.c.
 *
 * A thread of the performance wakes every 10 ms. It plays the segment
 * states up to the prepare time ahead (1 s by default): their tracks
 * send performance messages, which are stamped through the segment's
 * graph, the performance's graph and at last the output tool, and wait
 * in a queue sorted by reference time. Messages are handed to their
 * tool when due (immediate tools at once, queue tools once inside the
 * latency of the ports plus the bumper, at-time tools on time). The
 * output tool turns them into MIDI for the port that performance
 * channel is mapped to, or into notifications for the application.
 *
 * Music time follows a tempo map: points of (music time, reference
 * time, tempo), a new one for each tempo message as it is sent. The
 * tempo track of a segment plays first in each stretch, so the messages
 * of the other tracks are timed with the tempo already in force.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "perf.h"

/* ============================================================ time */

REFERENCE_TIME perf_now(struct perf *p) { return dm_now(p->clock); }

static const struct tpt *tpt_mt(struct perf *p, MUSIC_TIME mt)
{
    u32 i = p->ntm - 1;
    while (i > 0 && p->tm[i].mt > mt)
        i--;
    return &p->tm[i];
}
static const struct tpt *tpt_rt(struct perf *p, REFERENCE_TIME rt)
{
    u32 i = p->ntm - 1;
    while (i > 0 && p->tm[i].rt > rt)
        i--;
    return &p->tm[i];
}
REFERENCE_TIME mt2rt(struct perf *p, MUSIC_TIME mt)
{
    const struct tpt *t = tpt_mt(p, mt);
    return t->rt + (REFERENCE_TIME)((double)(mt - t->mt) * REFT_PER_MIN / (t->eff * DMUS_PPQ));
}
MUSIC_TIME rt2mt(struct perf *p, REFERENCE_TIME rt)
{
    const struct tpt *t = tpt_rt(p, rt);
    double m = (double)(rt - t->rt) * t->eff * DMUS_PPQ / REFT_PER_MIN;
    return t->mt + (MUSIC_TIME)(m < 0 ? m - 0.5 : m + 0.5);
}
void tpt_add(struct perf *p, MUSIC_TIME mt, REFERENCE_TIME rt, double tempo)
{
    if (p->ntm == MAX_TEMPO) {
        memmove(&p->tm[0], &p->tm[1], (MAX_TEMPO - 1) * sizeof p->tm[0]);
        p->ntm--;
    }
    struct tpt *t = &p->tm[p->ntm++];
    t->mt = mt;
    t->rt = rt;
    t->tempo = tempo;
    t->eff = tempo * p->master_tempo;
    if (t->eff < 1.0)
        t->eff = 1.0;
}
/* a tempo from music time mt on: later points are replaced */
static void tempo_set(struct perf *p, MUSIC_TIME mt, double tempo)
{
    if (!(tempo > 0.0))
        return;
    REFERENCE_TIME rt = mt2rt(p, mt);
    while (p->ntm > 1 && p->tm[p->ntm - 1].mt >= mt)
        p->ntm--;
    if (p->ntm == 1 && p->tm[0].mt >= mt)
        p->ntm = 0;
    tpt_add(p, mt, rt, tempo);
}
/* the master tempo changes from now on: the later points keep their
 * music times and tempos and get new reference times */
void master_tempo_set(struct perf *p, float f)
{
    if (!(f >= DMUS_MASTERTEMPO_MIN && f <= DMUS_MASTERTEMPO_MAX))
        return;
    REFERENCE_TIME rn = perf_now(p);
    MUSIC_TIME mn = rt2mt(p, rn);
    struct tpt later[MAX_TEMPO];
    u32 nl = 0;
    double cur = tpt_mt(p, mn)->tempo;
    while (p->ntm > 1 && p->tm[p->ntm - 1].mt > mn)
        later[nl++] = p->tm[--p->ntm];
    p->master_tempo = f;
    tpt_add(p, mn, rn, cur);
    while (nl--)
        tpt_add(p, later[nl].mt, mt2rt(p, later[nl].mt), later[nl].tempo);
}

REFERENCE_TIME latency(struct perf *p)
{
    REFERENCE_TIME n = perf_now(p), best = n;
    for (u32 i = 0; i < p->nports; i++) {
        REFERENCE_TIME t;
        if (p->ports[i].lat && SUCCEEDED(IReferenceClock_GetTime(p->ports[i].lat, &t)) && t > best)
            best = t;
    }
    return best;
}
REFERENCE_TIME queue_time(struct perf *p) { return latency(p) + (REFERENCE_TIME)p->bumper_ms * 10000; }

/* ============================================================ messages */

static void q_add(struct pmq *q, struct pm *h)
{
    h->next = NULL;
    if (q->last)
        q->last->next = h;
    else
        q->first = h;
    q->last = h;
}
struct pm *q_take(struct pmq *q)
{
    struct pm *h = q->first;
    if (h) {
        if (!(q->first = h->next))
            q->last = NULL;
        h->next = NULL;
    }
    return h;
}
static void q_find_last(struct pmq *q)      /* after messages were taken from the middle */
{
    q->last = NULL;
    for (struct pm *h = q->first; h; h = h->next)
        q->last = h;
}

DMUS_PMSG *pm_alloc(u32 cb)
{
    struct pm *h = mem_alloc(sizeof *h + cb);
    if (!h)
        return NULL;
    h->magic = PM_MAGIC;
    DMUS_PMSG *m = msg_of(h);
    m->dwSize = cb;
    return m;
}
void pm_free(struct perf *p, DMUS_PMSG *m)
{
    struct pm *h = pm_of(m);
    if (!ours_tool(p, m->pTool))
        com_drop(m->pTool);
    if (m->pGraph != &p->graph)
        com_drop(m->pGraph);
    com_drop(m->punkUser);
    h->magic = 0;
    mem_free(h);
}

static void enqueue(struct perf *p, DMUS_PMSG *m)
{
    struct pm *h = pm_of(m);
    h->magic = PM_QUEUED;
    if (m->dwFlags & DMUS_PMSGF_TOOL_IMMEDIATE) {
        q_add(&p->imm, h);
        SetEvent(p->wake);
        return;
    }
    if (!p->queue.last || msg_of(p->queue.last)->rtTime <= m->rtTime) {
        q_add(&p->queue, h);
        return;
    }
    struct pm **pp = &p->queue.first;
    while (*pp && msg_of(*pp)->rtTime <= m->rtTime)
        pp = &(*pp)->next;
    h->next = *pp;
    *pp = h;
}

static struct segstate *cur_ss(struct perf *p) { return GetCurrentThreadId() == p->tid ? p->cur : NULL; }

/* a message from the tracks of the state playing: its state, and the
 * channels of the audiopath it plays on */
static void tag(struct perf *p, DMUS_PMSG *m)
{
    struct pm *h = pm_of(m);
    if (h->tagged)
        return;
    h->tagged = 1;
    if (!h->ss)
        h->ss = cur_ss(p);
    if (h->ss && h->ss->path && m->dwPChannel < h->ss->path->count)
        m->dwPChannel += h->ss->path->base;
}

/* the next tool for m: after its present one in the segment's graph,
 * then the performance's graph, then the output tool */
HRESULT pm_stamp(struct perf *p, DMUS_PMSG *m)
{
    struct pm *h = pm_of(m);
    tag(p, m);
    struct graph *gs[2] = { h->ss && h->ss->seg ? graph_from(h->ss->seg->graph) : NULL, graph_from(p->ugraph) };
    u32 gi = 0, at = 0;
    if (m->pTool) {
        if (ours_tool(p, m->pTool))
            return DMUS_S_LAST_TOOL;
        gi = 2;
        for (u32 k = 0; k < 2; k++) {
            int i = gs[k] ? graph_index(gs[k], m->pTool) : -1;
            if (i >= 0) {
                gi = k;
                at = (u32)i + 1;
                break;
            }
        }
        IDirectMusicTool_Release(m->pTool);
        m->pTool = NULL;
    }
    IDirectMusicTool *n = NULL;
    for (; gi < 2 && !n; gi++, at = 0)
        if (gs[gi])
            n = graph_tool(gs[gi], at, m);
    DWORD dt = DMUS_PMSGF_TOOL_QUEUE;
    if (n) {
        IDirectMusicTool_AddRef(n);
        IDirectMusicTool_GetMsgDeliveryType(n, &dt);
    } else
        n = &p->tool;
    m->pTool = n;
    m->pGraph = &p->graph;
    m->dwFlags = (m->dwFlags & ~TOOL_FLAGS) | (dt & TOOL_FLAGS);
    return S_OK;
}

HRESULT pm_send(struct perf *p, DMUS_PMSG *m)
{
    struct pm *h = pm_of(m);
    if (h->magic == PM_QUEUED)
        return DMUS_E_ALREADY_SENT;
    if (h->magic != PM_MAGIC)
        return E_INVALIDARG;
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    tag(p, m);
    if ((m->dwFlags & DMUS_PMSGF_REFTIME) && !(m->dwFlags & DMUS_PMSGF_MUSICTIME))
        m->mtTime = rt2mt(p, m->rtTime);
    else if (m->dwFlags & DMUS_PMSGF_MUSICTIME && !(m->dwFlags & DMUS_PMSGF_LOCKTOREFTIME))
        m->rtTime = mt2rt(p, m->mtTime);
    else if (!(m->dwFlags & (DMUS_PMSGF_REFTIME | DMUS_PMSGF_MUSICTIME))) {
        m->rtTime = perf_now(p);
        m->mtTime = rt2mt(p, m->rtTime);
    }
    m->dwFlags |= DMUS_PMSGF_REFTIME | DMUS_PMSGF_MUSICTIME;
    if (!m->pTool)
        pm_stamp(p, m);
    if (m->dwType == DMUS_PMSGT_TEMPO && m->dwSize >= sizeof(DMUS_TEMPO_PMSG))
        tempo_set(p, m->mtTime, ((DMUS_TEMPO_PMSG *)m)->dblTempo);
    enqueue(p, m);
    return S_OK;
}

/* ============================================================ output */

struct pmap *pmap(struct perf *p, DWORD pch) { return pch < p->nmap && p->map[pch].used ? &p->map[pch] : NULL; }
static int broadcast(DWORD pch) { return pch >= DMUS_PCHANNEL_ALL; }

void port_flush(struct pport *pp)
{
    if (pp->dirty) {
        IDirectMusicPort_PlayBuffer(pp->port, pp->buf);
        IDirectMusicBuffer_Flush(pp->buf);
        pp->dirty = 0;
    }
}

void out_short1(struct perf *p, struct pmap *m, REFERENCE_TIME rt, u8 st, u8 b1, u8 b2)
{
    struct pport *pp = &p->ports[m->port];
    DWORD msg = (DWORD)(st | m->mch) | (DWORD)b1 << 8 | (DWORD)b2 << 16;
    if (IDirectMusicBuffer_PackStructured(pp->buf, rt, m->group, msg) == DMUS_E_BUFFER_FULL) {
        port_flush(pp);
        IDirectMusicBuffer_PackStructured(pp->buf, rt, m->group, msg);
    }
    pp->dirty = 1;
}
static void out_short(struct perf *p, DWORD pch, REFERENCE_TIME rt, u8 st, u8 b1, u8 b2)
{
    if (broadcast(pch)) {
        for (u32 i = 0; i < p->nmap; i++)
            if (p->map[i].used)
                out_short1(p, &p->map[i], rt, st, b1, b2);
        return;
    }
    struct pmap *m = pmap(p, pch);
    if (m)
        out_short1(p, m, rt, st, b1, b2);
}
static void out_long(struct perf *p, DWORD pch, REFERENCE_TIME rt, u8 *d, DWORD n)
{
    for (u32 k = 0; k < p->nports; k++) {
        struct pmap *m = broadcast(pch) ? NULL : pmap(p, pch);
        if (!broadcast(pch) && (!m || m->port != k))
            continue;
        struct pport *pp = &p->ports[k];
        DWORD grp = m ? m->group : 1;
        if (IDirectMusicBuffer_PackUnstructured(pp->buf, rt, grp, n, d) == DMUS_E_BUFFER_FULL) {
            port_flush(pp);
            IDirectMusicBuffer_PackUnstructured(pp->buf, rt, grp, n, d);
        }
        pp->dirty = 1;
    }
}

/* curve shapes on 0..1024 */
static s32 shape(u8 s, s32 f)
{
    switch (s) {
    case DMUS_CURVES_EXP:
        return f * f >> 10;
    case DMUS_CURVES_LOG:
        return 1024 - ((1024 - f) * (1024 - f) >> 10);
    case DMUS_CURVES_SINE:
        return (3 * f * f >> 10) - (2 * (f * f >> 10) * f >> 10);
    default:
        return f;
    }
}

static void curve_value(struct perf *p, DMUS_CURVE_PMSG *c, s32 v)
{
    REFERENCE_TIME rt = c->rtTime;
    switch (c->bType) {
    case DMUS_CURVET_PBCURVE:
        v = v < 0 ? 0 : v > 16383 ? 16383 : v;
        out_short(p, c->dwPChannel, rt, 0xE0, (u8)(v & 0x7F), (u8)(v >> 7));
        return;
    case DMUS_CURVET_CCCURVE:
    case DMUS_CURVET_MATCURVE:
    case DMUS_CURVET_PATCURVE:
        v = v < 0 ? 0 : v > 127 ? 127 : v;
        if (c->bType == DMUS_CURVET_CCCURVE)
            out_short(p, c->dwPChannel, rt, 0xB0, c->bCCData, (u8)v);
        else if (c->bType == DMUS_CURVET_MATCURVE)
            out_short(p, c->dwPChannel, rt, 0xD0, (u8)v, 0);
        else
            out_short(p, c->dwPChannel, rt, 0xA0, c->bCCData, (u8)v);
        return;
    case DMUS_CURVET_RPNCURVE:
    case DMUS_CURVET_NRPNCURVE: {
        int rpn = c->bType == DMUS_CURVET_RPNCURVE;
        v = v < 0 ? 0 : v > 16383 ? 16383 : v;
        out_short(p, c->dwPChannel, rt, 0xB0, rpn ? 101 : 99, (u8)(c->wParamType >> 7 & 0x7F));
        out_short(p, c->dwPChannel, rt, 0xB0, rpn ? 100 : 98, (u8)(c->wParamType & 0x7F));
        out_short(p, c->dwPChannel, rt, 0xB0, 6, (u8)(v >> 7));
        out_short(p, c->dwPChannel, rt, 0xB0, 38, (u8)(v & 0x7F));
        return;
    }
    }
}

/* a curve sends its values in steps of a 32nd note until it ends */
static HRESULT out_curve(struct perf *p, DMUS_CURVE_PMSG *c)
{
    struct pm *h = pm_of((DMUS_PMSG *)c);
    if (!h->pad) {
        h->pad = 1;
        c->mtOriginalStart = c->mtTime;
    }
    MUSIC_TIME d = c->mtDuration, t = c->mtTime - c->mtOriginalStart;
    if (c->bCurveShape == DMUS_CURVES_INSTANT || d <= 0 || t >= d) {
        curve_value(p, c, c->nEndValue);
        return DMUS_S_FREE;
    }
    s32 f = (s32)((s64)t * 1024 / d);
    curve_value(p, c, c->nStartValue + ((c->nEndValue - c->nStartValue) * shape(c->bCurveShape, f) >> 10));
    MUSIC_TIME step = DMUS_PPQ / 8;
    c->mtTime = t + step < d ? c->mtTime + step : c->mtOriginalStart + d;
    c->rtTime = mt2rt(p, c->mtTime);
    return DMUS_S_REQUEUE;
}

static int note_wanted(struct perf *p, struct segstate *ss, REFGUID g)
{
    return gset_has(&p->ntypes, g) || (ss && ss->seg && gset_has(&ss->seg->notes, g));
}

int gset_has(const struct gset *s, REFGUID g)
{
    for (u32 i = 0; i < s->n; i++)
        if (same_guid(&s->g[i], g))
            return (int)i + 1;
    return 0;
}
HRESULT gset_add(struct gset *s, REFGUID g)
{
    if (gset_has(s, g))
        return S_FALSE;
    if (s->n == sizeof s->g / sizeof s->g[0])
        return E_OUTOFMEMORY;
    s->g[s->n++] = *g;
    return S_OK;
}
int gset_del(struct gset *s, REFGUID g)
{
    int i = gset_has(s, g);
    if (i)
        s->g[i - 1] = s->g[--s->n];
    return i;
}

void port_flush_all(struct perf *p)
{
    for (u32 i = 0; i < p->nports; i++)
        port_flush(&p->ports[i]);
}

/* the oldest notification waiting for the application */
struct pm *note_take(struct perf *p)
{
    struct pm *h = q_take(&p->notes);
    if (h)
        p->nnotes--;
    return h;
}

HRESULT out_process(struct perf *p, DMUS_PMSG *m)
{
    switch (m->dwType) {
    case DMUS_PMSGT_NOTE: {
        DMUS_NOTE_PMSG *n = (DMUS_NOTE_PMSG *)m;
        if (n->bFlags & DMUS_NOTEF_NOTEON) {
            struct pmap *ch = pmap(p, m->dwPChannel);
            int key = (n->bMidiValue & 0x7F) + (ch ? ch->transpose : 0);
            pm_of(m)->pad = (u16)(key < 0 ? (key + 132) % 12 : key > 127 ? 116 + (key - 116) % 12 : key);
            out_short(p, m->dwPChannel, m->rtTime, 0x90, (u8)pm_of(m)->pad, n->bVelocity & 0x7F);
            /* the same message comes back as the note off */
            n->bFlags &= ~DMUS_NOTEF_NOTEON;
            m->mtTime += n->mtDuration > 0 ? n->mtDuration : 1;
            m->rtTime = mt2rt(p, m->mtTime);
            return DMUS_S_REQUEUE;
        }
        out_short(p, m->dwPChannel, m->rtTime, 0x80, (u8)pm_of(m)->pad, 0);
        return DMUS_S_FREE;
    }
    case DMUS_PMSGT_MIDI: {
        DMUS_MIDI_PMSG *n = (DMUS_MIDI_PMSG *)m;
        if (n->bStatus < 0xF0)
            out_short(p, m->dwPChannel, m->rtTime, n->bStatus & 0xF0, n->bByte1 & 0x7F, n->bByte2 & 0x7F);
        return DMUS_S_FREE;
    }
    case DMUS_PMSGT_WAVE:
        return wave_play(p, (DMUS_WAVE_PMSG *)m);
    case DMUS_PMSGT_PATCH: {
        DMUS_PATCH_PMSG *n = (DMUS_PATCH_PMSG *)m;
        out_short(p, m->dwPChannel, m->rtTime, 0xB0, 0, n->byMSB & 0x7F);
        out_short(p, m->dwPChannel, m->rtTime, 0xB0, 32, n->byLSB & 0x7F);
        out_short(p, m->dwPChannel, m->rtTime, 0xC0, n->byInstrument & 0x7F, 0);
        return DMUS_S_FREE;
    }
    case DMUS_PMSGT_TRANSPOSE: {
        struct pmap *ch = pmap(p, m->dwPChannel);
        if (ch)
            ch->transpose = ((DMUS_TRANSPOSE_PMSG *)m)->nTranspose;
        return DMUS_S_FREE;
    }
    case DMUS_PMSGT_CHANNEL_PRIORITY: {
        struct pmap *ch = pmap(p, m->dwPChannel);
        if (ch)
            IDirectMusicPort_SetChannelPriority(p->ports[ch->port].port, ch->group, ch->mch,
                                                ((DMUS_CHANNEL_PRIORITY_PMSG *)m)->dwChannelPriority);
        return DMUS_S_FREE;
    }
    case DMUS_PMSGT_CURVE:
        return out_curve(p, (DMUS_CURVE_PMSG *)m);
    case DMUS_PMSGT_SYSEX: {
        DMUS_SYSEX_PMSG *n = (DMUS_SYSEX_PMSG *)m;
        if (n->dwLen && n->dwLen <= m->dwSize - offsetof(DMUS_SYSEX_PMSG, abData))
            out_long(p, m->dwPChannel, m->rtTime, n->abData, n->dwLen);
        return DMUS_S_FREE;
    }
    case DMUS_PMSGT_NOTIFICATION: {
        DMUS_NOTIFICATION_PMSG *n = (DMUS_NOTIFICATION_PMSG *)m;
        if (!note_wanted(p, pm_of(m)->ss, &n->guidNotificationType))
            return DMUS_S_FREE;
        struct pm *h = pm_of(m);
        h->magic = PM_MAGIC;
        q_add(&p->notes, h);
        if (++p->nnotes > MAX_NOTES)
            pm_free(p, msg_of(note_take(p)));
        if (p->notify)
            SetEvent(p->notify);
        return S_OK;
    }
    }
    return DMUS_S_FREE;                 /* tempo, time signature and the rest: done */
}

/* ============================================================ notifications */

static void notify(struct perf *p, struct segstate *ss, REFGUID g, DWORD opt, MUSIC_TIME mt, DWORD f1, DWORD f2)
{
    if (!note_wanted(p, ss, g))
        return;
    DMUS_NOTIFICATION_PMSG *n = (DMUS_NOTIFICATION_PMSG *)pm_alloc(sizeof *n);
    if (!n)
        return;
    n->mtTime = mt;
    n->rtTime = mt2rt(p, mt);
    n->dwFlags = DMUS_PMSGF_MUSICTIME | DMUS_PMSGF_REFTIME | DMUS_PMSGF_TOOL_ATTIME;
    n->dwType = DMUS_PMSGT_NOTIFICATION;
    n->dwPChannel = 0;
    n->pTool = &p->tool;
    n->pGraph = &p->graph;
    n->guidNotificationType = *g;
    n->dwNotificationOption = opt;
    n->dwField1 = f1;
    n->dwField2 = f2;
    n->punkUser = com_ref(ss);
    pm_of((DMUS_PMSG *)n)->ss = ss;
    pm_of((DMUS_PMSG *)n)->tagged = 1;
    enqueue(p, (DMUS_PMSG *)n);
}

/* of a track that plays in ss (dmime.h) */
void track_notify(IDirectMusicSegmentState *t, REFGUID g, DWORD opt, MUSIC_TIME mt)
{
    struct segstate *ss = (struct segstate *)t;
    if (ss->p)
        notify(ss->p, ss, g, opt, mt, 0, 0);
}
int ss_follows(IDirectMusicSegmentState *t)
{
    struct segstate *ss = (struct segstate *)t;
    return ss && ss->p && !ss->primary;
}

/* ============================================================ segment states */

static int playing(struct perf *p, struct segstate *except)
{
    for (struct segstate *s = p->states; s; s = s->next)
        if (s != except && !s->done)
            return 1;
    return 0;
}

static void finish(struct perf *p, struct segstate *ss, int abort, MUSIC_TIME end)
{
    if (ss->done)
        return;
    MUSIC_TIME almost = end - DMUS_PPQ > ss->start ? end - DMUS_PPQ : ss->start;
    ss->done = 1;
    ss->end = end;
    if (!ss->first) {
        if (!abort)
            notify(p, ss, &GUID_NOTIFICATION_SEGMENT, DMUS_NOTIFICATION_SEGALMOSTEND, almost, 0, 0);
        notify(p, ss, &GUID_NOTIFICATION_SEGMENT, abort ? DMUS_NOTIFICATION_SEGABORT : DMUS_NOTIFICATION_SEGEND, end, 0,
               0);
    }
    segstate_endplay(ss);
    if (p->music_on && !playing(p, ss)) {
        p->music_on = 0;
        notify(p, ss, &GUID_NOTIFICATION_PERFORMANCE, DMUS_NOTIFICATION_MUSICALMOSTEND, almost, 0, 0);
        notify(p, ss, &GUID_NOTIFICATION_PERFORMANCE, DMUS_NOTIFICATION_MUSICSTOPPED, end, 0, 0);
    }
}

/* Taken back by Invalidate: what the tracks will send again. The notes
 * that sound go on, and so do those that ask for it. */
static int replayed(const DMUS_PMSG *m)
{
    if (m->dwType == DMUS_PMSGT_NOTE) {
        BYTE f = ((const DMUS_NOTE_PMSG *)m)->bFlags;
        return (f & DMUS_NOTEF_NOTEON) && !(f & DMUS_NOTEF_NOINVALIDATE);
    }
    if (m->dwType == DMUS_PMSGT_NOTIFICATION) {
        const GUID *g = &((const DMUS_NOTIFICATION_PMSG *)m)->guidNotificationType;
        return !same_guid(g, &GUID_NOTIFICATION_SEGMENT) && !same_guid(g, &GUID_NOTIFICATION_PERFORMANCE);
    }
    return 1;
}

/* what a state's tracks sent for time at or after mt is taken back; the
 * notes already sounding end at mt instead (again: the tracks play that
 * time once more) */
static void flush_ss(struct perf *p, struct segstate *ss, MUSIC_TIME mt, int again)
{
    struct pmq keep = { NULL, NULL };
    struct pm *h;
    for (struct pm **pp = &p->queue.first; (h = *pp);) {
        DMUS_PMSG *m = msg_of(h);
        if (h->ss != ss || m->mtTime < mt || (again ? !replayed(m) : m->dwType == DMUS_PMSGT_NOTIFICATION)) {
            pp = &h->next;
            continue;
        }
        *pp = h->next;
        if (m->dwType == DMUS_PMSGT_NOTE && !(((DMUS_NOTE_PMSG *)m)->bFlags & DMUS_NOTEF_NOTEON)) {
            m->mtTime = mt;
            m->rtTime = mt2rt(p, mt);
            q_add(&keep, h);
        } else
            pm_free(p, m);
    }
    q_find_last(&p->queue);
    while ((h = q_take(&keep)))
        enqueue(p, msg_of(h));
}

void stop_state(struct perf *p, struct segstate *ss, MUSIC_TIME at)
{
    if (ss->done)
        return;
    if (at < ss->start)
        at = ss->start;
    flush_ss(p, ss, at, 0);
    if (ss->first || ss->played >= at)
        finish(p, ss, 1, at);
    else
        ss->stop = at;
}

DWORD track_ids(struct perf *p, u32 n)
{
    p->tracks += n;
    return p->tracks - n;
}

/* Plays a state again from performance time at on, not further back than
 * the start of the pass it is in. */
void rewind_state(struct perf *p, struct segstate *ss, MUSIC_TIME at)
{
    MUSIC_TIME back = ss->played - at;
    if (ss->done || ss->first || back <= 0)
        return;
    if (back > ss->seek - ss->pass)
        back = ss->seek - ss->pass;
    ss->seek -= back;
    ss->played -= back;
    ss->flushed = 1;
    flush_ss(p, ss, ss->played, 1);
}

static void timesig(struct perf *p, struct segstate *ss, MUSIC_TIME segt, DMUS_TIMESIGNATURE *ts)
{
    ts->bBeatsPerMeasure = 4;
    ts->bBeat = 4;
    ts->wGridsPerBeat = 4;
    if (ss && ss->seg)
        IDirectMusicSegment8_GetParam(&ss->seg->iface, &GUID_TimeSignature, 0xFFFFFFFF, 0, segt, NULL, ts);
    if (!ts->bBeat || ts->bBeat > 64)
        ts->bBeat = 4;
    if (!ts->bBeatsPerMeasure)
        ts->bBeatsPerMeasure = 4;
    if (!ts->wGridsPerBeat)
        ts->wGridsPerBeat = 1;
}

static void beats(struct perf *p, struct segstate *ss, MUSIC_TIME lo, MUSIC_TIME hi, MUSIC_TIME off)
{
    if (!ss->primary || !note_wanted(p, ss, &GUID_NOTIFICATION_MEASUREANDBEAT))
        return;
    DMUS_TIMESIGNATURE ts;
    timesig(p, ss, lo, &ts);
    MUSIC_TIME bl = DMUS_PPQ * 4 / ts.bBeat;
    for (MUSIC_TIME k = (lo + bl - 1) / bl; k * bl < hi; k++)
        notify(p, ss, &GUID_NOTIFICATION_MEASUREANDBEAT, DMUS_NOTIFICATION_MEASUREBEAT, k * bl + off,
               (DWORD)(k % ts.bBeatsPerMeasure), (DWORD)(k / ts.bBeatsPerMeasure));
}

/* the part of a segment that repeats */
static MUSIC_TIME loop_from(const struct seg *s) { return s->loop_end ? s->loop_start : 0; }
static MUSIC_TIME loop_to(const struct seg *s) { return s->loop_end ? s->loop_end : s->length; }
/* the performance time of a state's segment time 0, as it plays now */
MUSIC_TIME ss_origin(const struct segstate *ss) { return (ss->first ? ss->start : ss->played) - ss->seek; }

static void ss_play(struct perf *p, struct segstate *ss, MUSIC_TIME target)
{
    struct seg *s = ss->seg;
    if (ss->done || ss->start >= target)
        return;
    if (ss->first) {
        ss->played = ss->start;
        if (!p->music_on) {
            p->music_on = 1;
            notify(p, ss, &GUID_NOTIFICATION_PERFORMANCE, DMUS_NOTIFICATION_MUSICSTARTED, ss->start, 0, 0);
        }
        notify(p, ss, &GUID_NOTIFICATION_SEGMENT, DMUS_NOTIFICATION_SEGSTART, ss->start, 0, 0);
    }
    MUSIC_TIME lstart = loop_from(s), lend = loop_to(s);
    for (int guard = 0; guard < 256 && ss->played < target && !ss->done; guard++) {
        MUSIC_TIME pass_end = ss->repeats && ss->seek < lend ? lend : s->length;
        MUSIC_TIME hi = ss->seek + (target - ss->played);
        if (hi > pass_end)
            hi = pass_end;
        if (ss->stop != MT_MAX && hi > ss->seek + (ss->stop - ss->played))
            hi = ss->seek + (ss->stop - ss->played);
        if (hi > ss->seek) {
            DWORD fl = ss->first ? DMUS_TRACKF_START | (ss->seek ? DMUS_TRACKF_SEEK : 0) : ss->looped ? DMUS_TRACKF_LOOP : 0;
            if (ss->flushed)
                fl |= DMUS_TRACKF_FLUSH;
            MUSIC_TIME off = ss->played - ss->seek;
            p->cur = ss;
            for (u32 i = 0; i < ss->ntr; i++)
                IDirectMusicTrack_Play(ss->tr[i].t, ss->tr[i].data, ss->seek, hi, off, fl,
                                       (IDirectMusicPerformance *)&p->iface, (IDirectMusicSegmentState *)&ss->iface,
                                       ss->tr[i].vid);
            p->cur = NULL;
            beats(p, ss, ss->seek, hi, off);
            ss->played += hi - ss->seek;
            ss->seek = hi;
        }
        ss->first = 0;
        ss->looped = 0;
        ss->flushed = 0;
        if (ss->stop != MT_MAX && ss->played >= ss->stop) {
            finish(p, ss, 1, ss->stop);
            break;
        }
        if (ss->seek >= pass_end) {
            if (ss->repeats && pass_end == lend && lend > lstart) {
                if (ss->repeats != DMUS_SEG_REPEAT_INFINITE)
                    ss->repeats--;
                ss->seek = ss->pass = lstart;
                ss->looped = 1;
                notify(p, ss, &GUID_NOTIFICATION_SEGMENT, DMUS_NOTIFICATION_SEGLOOP, ss->played, 0, 0);
            } else {
                finish(p, ss, 0, ss->played);
                break;
            }
        }
    }
}

/* where a state will end, MT_MAX if it loops for ever */
MUSIC_TIME ss_end(struct segstate *ss)
{
    struct seg *s = ss->seg;
    if (ss->done)
        return ss->end;
    if (ss->stop != MT_MAX)
        return ss->stop;
    if (ss->repeats == DMUS_SEG_REPEAT_INFINITE)
        return MT_MAX;
    s64 e = (s64)ss_origin(ss) + s->length + (s64)ss->repeats * (loop_to(s) - loop_from(s));
    return e > MT_MAX ? MT_MAX : (MUSIC_TIME)e;
}

struct segstate *ss_primary(struct perf *p, MUSIC_TIME mt)
{
    struct segstate *best = NULL;
    for (struct segstate *s = p->states; s; s = s->next)
        if (s->primary && s->start <= mt && (!s->done || mt < s->end) && (!best || s->start >= best->start))
            best = s;
    return best;
}

/* mt moved up to a grid, beat or measure boundary of the primary
 * segment playing then */
MUSIC_TIME time_resolve(struct perf *p, MUSIC_TIME mt, DWORD flags)
{
    if (!(flags & (DMUS_SEGF_MEASURE | DMUS_SEGF_BEAT | DMUS_SEGF_GRID)))
        return mt;
    struct segstate *ss = ss_primary(p, mt);
    if (!ss)
        return mt;
    MUSIC_TIME zero = ss_origin(ss), rel = mt - zero;
    DMUS_TIMESIGNATURE ts;
    timesig(p, ss, rel, &ts);
    MUSIC_TIME unit = DMUS_PPQ * 4 / ts.bBeat;
    if (flags & DMUS_SEGF_MEASURE)
        unit *= ts.bBeatsPerMeasure;
    else if (!(flags & DMUS_SEGF_BEAT))
        unit = unit / ts.wGridsPerBeat > 0 ? unit / ts.wGridsPerBeat : 1;
    if (rel <= 0)
        return mt;
    return zero + (rel + unit - 1) / unit * unit;
}

/* ============================================================ the thread */

void apply_volume(struct perf *p)
{
    LONG v = p->master_vol + (p->defpath ? p->defpath->vol : 0);
    if (v < DMUS_VOLUME_MIN)
        v = DMUS_VOLUME_MIN;
    if (v == p->applied_vol)
        return;
    p->applied_vol = v;
    for (u32 i = 0; i < p->nports; i++) {
        KSPROPERTY pr = { .Set = GUID_DMUS_PROP_Volume, .Id = 0, .Flags = KSPROPERTY_TYPE_SET };
        ULONG got;
        dm_property((IUnknown *)p->ports[i].port, &pr, sizeof pr, &v, sizeof v, &got);
    }
}

static void ramps(struct perf *p, REFERENCE_TIME n)
{
    for (struct apath *a = p->paths; a; a = a->next) {
        if (!a->ramping)
            continue;
        REFERENCE_TIME t = n - a->ramp_at;
        if (t >= a->ramp_len) {
            a->vol = a->vol_to;
            a->ramping = 0;
        } else
            a->vol = a->vol_from + (LONG)((s64)(a->vol_to - a->vol_from) * t / a->ramp_len);
    }
    apply_volume(p);
}

static void deliver(struct perf *p, REFERENCE_TIME n, REFERENCE_TIME lead)
{
    for (int round = 0; round < 4; round++) {
        struct pmq due = p->imm;
        struct pm *h;
        p->imm = (struct pmq){ NULL, NULL };
        for (struct pm **pp = &p->queue.first; (h = *pp);) {
            DMUS_PMSG *m = msg_of(h);
            if (m->rtTime > lead)
                break;
            int at = (m->dwFlags & DMUS_PMSGF_TOOL_ATTIME) ||
                     ((m->dwType == DMUS_PMSGT_NOTIFICATION || m->dwType == DMUS_PMSGT_WAVE) &&
                      ours_tool(p, m->pTool));
            if (at && m->rtTime > n) {
                pp = &h->next;
                continue;
            }
            *pp = h->next;
            q_add(&due, h);
        }
        q_find_last(&p->queue);
        if (!due.first)
            break;
        while ((h = q_take(&due))) {
            h->magic = PM_MAGIC;
            DMUS_PMSG *m = msg_of(h);
            HRESULT hr;
            if (!m->pTool)
                hr = DMUS_S_FREE;
            else if (ours_tool(p, m->pTool))
                hr = out_process(p, m);
            else
                hr = IDirectMusicTool_ProcessPMsg(m->pTool, (IDirectMusicPerformance *)&p->iface, m);
            if (hr == DMUS_S_REQUEUE)
                enqueue(p, m);
            else if (hr == DMUS_S_FREE || FAILED(hr))
                pm_free(p, m);
        }
    }
    port_flush_all(p);
}

static void tick(struct perf *p)
{
    REFERENCE_TIME n = perf_now(p), lead = queue_time(p);
    MUSIC_TIME target = rt2mt(p, n + (REFERENCE_TIME)p->prepare_ms * 10000);
    for (struct segstate *s = p->states; s; s = s->next)
        ss_play(p, s, target);
    deliver(p, n, lead);
    ramps(p, n);
    /* states over: out of the list */
    MUSIC_TIME mn = rt2mt(p, n);
    for (struct segstate **pp = &p->states; *pp;) {
        struct segstate *s = *pp;
        if (s->done && s->end <= mn) {
            *pp = s->next;
            s->next = NULL;
            IDirectMusicSegmentState8_Release(&s->iface);
        } else
            pp = &s->next;
    }
    /* notifications not picked up in time */
    while (p->notes.first && p->notify_keep && msg_of(p->notes.first)->rtTime + p->notify_keep < n)
        pm_free(p, msg_of(note_take(p)));
}

DWORD WINAPI perf_thread(void *arg)
{
    struct perf *p = arg;
    while (!p->quit) {
        WaitForSingleObject(p->wake, TICK_MS);
        if (p->quit)
            break;
        EnterCriticalSection(&p->cs);
        tick(p);
        LeaveCriticalSection(&p->cs);
    }
    return 0;
}

/* ============================================================ the DLL */

const struct com_class com_classes[] = {
    COM_CLASS(&CLSID_DirectMusicPerformance, perf_create),
    COM_CLASS(&CLSID_DirectMusicSegment, seg_create),
    COM_CLASS(&CLSID_DirectMusicGraph, graph_create),
    COM_CLASS(&CLSID_DirectMusicSeqTrack, seqtrack_create),
    COM_CLASS(&CLSID_DirectMusicTempoTrack, tempotrack_create),
    COM_CLASS(&CLSID_DirectMusicTimeSigTrack, timesigtrack_create),
    COM_CLASS(&CLSID_DirectMusicSysExTrack, sysextrack_create),
    COM_CLASS(&CLSID_DirectSoundWave, wave_create),
    COM_CLASS(&CLSID_DirectMusicWaveTrack, wavetrack_create),
    COM_CLASS(&CLSID_DirectMusicStyle, style_create),
    COM_CLASS(&CLSID_DirectMusicStyleTrack, styletrack_create),
    COM_CLASS(&CLSID_DirectMusicChordTrack, chordtrack_create),
    COM_CLASS(&CLSID_DirectMusicBandTrack, bandtrack_create),
    COM_CLASS(&CLSID_DirectMusicBand, band_create),
    COM_CLASS(&CLSID_DirectMusicCommandTrack, commandtrack_create),
    COM_CLASS(&CLSID_DirectMusicMuteTrack, mutetrack_create),
    COM_CLASS(&CLSID_DirectMusicMotifTrack, motiftrack_create),
    COM_CLASS(&CLSID_DirectMusicPatternTrack, patterntrack_create),
    COM_CLASS(&CLSID_DirectMusicSignPostTrack, signposttrack_create),
    COM_CLASS(&CLSID_DirectMusicChordMapTrack, chordmaptrack_create),
    COM_CLASS(&CLSID_DirectMusicChordMap, chordmap_create),
    COM_CLASS(&CLSID_DirectMusicComposer, composer_create),
};
const unsigned com_nclasses = sizeof com_classes / sizeof com_classes[0];

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
