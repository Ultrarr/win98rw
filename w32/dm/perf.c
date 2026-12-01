/* DMIME.DLL: the performance (CLSID_DirectMusicPerformance,
 * IDirectMusicPerformance8) and its audiopaths.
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
#include "dmime.h"

#define MAX_PORTS 8
#define MAX_TEMPO 64
#define MAX_NOTES 64                    /* notifications waiting for the application */
#define TICK_MS 10

struct pport {
    IDirectMusicPort *port;
    IDirectMusicBuffer *buf;
    IReferenceClock *lat;
    DWORD groups;
    u8 dirty;
};

struct pmap {                           /* a performance channel */
    u8 used, port;
    u8 mch;
    DWORD group;
};

struct tpt {
    MUSIC_TIME mt;
    REFERENCE_TIME rt;
    double tempo;                       /* of the music */
    double eff;                         /* times the master tempo */
};

struct gparam {
    struct gparam *next;
    GUID g;
    DWORD size;
    u8 data[];
};

struct apath {
    IDirectMusicAudioPath iface;
    LONG ref;
    struct apath *next;
    struct perf *p;                     /* NULL once the performance closed */
    u32 base, count;
    LONG vol, vol_from, vol_to;
    REFERENCE_TIME ramp_at, ramp_len;
    u8 active, ramping;
};

struct perf {
    IDirectMusicPerformance8 iface;
    IDirectMusicGraph graph;            /* StampPMsg through the whole chain */
    IDirectMusicTool tool;              /* the output tool */
    LONG ref;
    CRITICAL_SECTION cs;
    IDirectMusic8 *dm;
    IDirectSound *ds;
    IReferenceClock *clock;
    struct pport ports[MAX_PORTS];
    u32 nports;
    IDirectMusicPort *defport;          /* made by AddPort(NULL) or for audiopaths */
    struct pmap *map;
    u32 nmap;
    struct tpt tm[MAX_TEMPO];
    u32 ntm;
    float master_tempo;
    LONG master_vol;
    char groove;
    BOOL autodl;
    struct gparam *gparams;
    DWORD prepare_ms, bumper_ms;
    struct pm *queue, *qtail;           /* by reference time */
    struct pm *imm, *itail;             /* for immediate tools */
    struct pm *notes, *ntail;           /* notifications for the application */
    u32 nnotes;
    struct segstate *states;
    struct segstate *cur;               /* whose tracks are playing (on the thread) */
    HANDLE thread, wake;
    DWORD tid;
    volatile LONG quit;
    HANDLE notify;
    REFERENCE_TIME notify_keep;
    GUID ntype[8];
    u32 nntype;
    IDirectMusicGraph *ugraph;          /* SetGraph */
    struct apath *paths, *defpath;
    u32 next_pch;                       /* for the next audiopath */
    LONG applied_vol;
    DMUS_AUDIOPARAMS aparams;
    u8 music_on, closed, inited;
};

static const IDirectMusicPerformance8Vtbl perf_vt;
static const IDirectMusicAudioPathVtbl path_vt;
static struct perf *pf(IDirectMusicPerformance8 *t) { return (struct perf *)t; }
static struct perf *pf_graph(IDirectMusicGraph *t) { return (struct perf *)((u8 *)t - offsetof(struct perf, graph)); }
static struct perf *pf_tool(IDirectMusicTool *t) { return (struct perf *)((u8 *)t - offsetof(struct perf, tool)); }
IDirectMusicPerformance8 *perf_iface(struct perf *p) { return &p->iface; }

struct perf *perf_from(IUnknown *u)
{
    if (!u)
        return NULL;
    if (u->lpVtbl == (void *)&perf_vt)
        return (struct perf *)u;
    if (u->lpVtbl == (void *)&path_vt)
        return ((struct apath *)u)->p;
    return NULL;
}

static ULONG WINAPI p_addref(IDirectMusicPerformance8 *t);
static ULONG WINAPI p_release(IDirectMusicPerformance8 *t);
static HRESULT WINAPI p_free(IDirectMusicPerformance8 *t, DMUS_PMSG *m);

/* ============================================================ time */

static REFERENCE_TIME now(struct perf *p)
{
    REFERENCE_TIME r = 0;
    if (!p->clock || FAILED(IReferenceClock_GetTime(p->clock, &r)))
        r = dm_sysclock();
    return r;
}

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
static REFERENCE_TIME mt2rt(struct perf *p, MUSIC_TIME mt)
{
    const struct tpt *t = tpt_mt(p, mt);
    return t->rt + (REFERENCE_TIME)((double)(mt - t->mt) * REFT_PER_MIN / (t->eff * DMUS_PPQ));
}
static MUSIC_TIME rt2mt(struct perf *p, REFERENCE_TIME rt)
{
    const struct tpt *t = tpt_rt(p, rt);
    double m = (double)(rt - t->rt) * t->eff * DMUS_PPQ / REFT_PER_MIN;
    return t->mt + (MUSIC_TIME)(m < 0 ? m - 0.5 : m + 0.5);
}
static void tpt_add(struct perf *p, MUSIC_TIME mt, REFERENCE_TIME rt, double tempo)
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
    if (p->ntm == 1 && p->tm[0].mt >= mt) {
        p->ntm = 0;
    }
    tpt_add(p, mt, rt, tempo);
}
/* the master tempo changes from now on: the later points keep their
 * music times and tempos and get new reference times */
static void master_tempo_set(struct perf *p, float f)
{
    if (!(f >= DMUS_MASTERTEMPO_MIN && f <= DMUS_MASTERTEMPO_MAX))
        return;
    REFERENCE_TIME rn = now(p);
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

static REFERENCE_TIME latency(struct perf *p)
{
    REFERENCE_TIME n = now(p), best = n;
    for (u32 i = 0; i < p->nports; i++) {
        REFERENCE_TIME t;
        if (p->ports[i].lat && SUCCEEDED(IReferenceClock_GetTime(p->ports[i].lat, &t)) && t > best)
            best = t;
    }
    return best;
}
static REFERENCE_TIME queue_time(struct perf *p) { return latency(p) + (REFERENCE_TIME)p->bumper_ms * 10000; }

/* ============================================================ messages */

#define PM_QUEUED 0x51554555u

static DMUS_PMSG *pm_alloc(u32 cb)
{
    struct pm *h = dm_alloc(sizeof *h + cb);
    if (!h)
        return NULL;
    h->magic = PM_MAGIC;
    DMUS_PMSG *m = (DMUS_PMSG *)(h + 1);
    m->dwSize = cb;
    return m;
}
static int ours_tool(struct perf *p, IDirectMusicTool *t) { return t == &p->tool; }
static void pm_free(struct perf *p, DMUS_PMSG *m)
{
    struct pm *h = pm_of(m);
    if (m->pTool && !ours_tool(p, m->pTool))
        IDirectMusicTool_Release(m->pTool);
    if (m->pGraph && m->pGraph != &p->graph)
        IDirectMusicGraph_Release(m->pGraph);
    if (m->punkUser)
        IUnknown_Release(m->punkUser);
    h->magic = 0;
    dm_free(h);
}

static void enqueue(struct perf *p, DMUS_PMSG *m)
{
    struct pm *h = pm_of(m);
    h->magic = PM_QUEUED;
    h->next = NULL;
    if (m->dwFlags & DMUS_PMSGF_TOOL_IMMEDIATE) {
        if (p->itail)
            p->itail->next = h;
        else
            p->imm = h;
        p->itail = h;
        SetEvent(p->wake);
        return;
    }
    if (!p->qtail || ((DMUS_PMSG *)(p->qtail + 1))->rtTime <= m->rtTime) {
        if (p->qtail)
            p->qtail->next = h;
        else
            p->queue = h;
        p->qtail = h;
        return;
    }
    struct pm **pp = &p->queue;
    while (*pp && ((DMUS_PMSG *)(*pp + 1))->rtTime <= m->rtTime)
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
static HRESULT stamp(struct perf *p, DMUS_PMSG *m)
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
            n = graph_tool(gs[gi], at, m, NULL);
    DWORD dt = DMUS_PMSGF_TOOL_QUEUE;
    if (n) {
        IDirectMusicTool_AddRef(n);
        IDirectMusicTool_GetMsgDeliveryType(n, &dt);
    } else
        n = &p->tool;
    m->pTool = n;
    m->pGraph = &p->graph;
    m->dwFlags = (m->dwFlags & ~(DMUS_PMSGF_TOOL_IMMEDIATE | DMUS_PMSGF_TOOL_QUEUE | DMUS_PMSGF_TOOL_ATTIME)) |
                 (dt & (DMUS_PMSGF_TOOL_IMMEDIATE | DMUS_PMSGF_TOOL_QUEUE | DMUS_PMSGF_TOOL_ATTIME));
    return S_OK;
}

static HRESULT pm_send(struct perf *p, DMUS_PMSG *m)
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
        m->rtTime = now(p);
        m->mtTime = rt2mt(p, m->rtTime);
    }
    m->dwFlags |= DMUS_PMSGF_REFTIME | DMUS_PMSGF_MUSICTIME;
    if (!m->pTool)
        stamp(p, m);
    if (m->dwType == DMUS_PMSGT_TEMPO && m->dwSize >= sizeof(DMUS_TEMPO_PMSG))
        tempo_set(p, m->mtTime, ((DMUS_TEMPO_PMSG *)m)->dblTempo);
    enqueue(p, m);
    return S_OK;
}

/* ============================================================ output */

static struct pmap *pmap(struct perf *p, DWORD pch) { return pch < p->nmap && p->map[pch].used ? &p->map[pch] : NULL; }
static int broadcast(DWORD pch) { return pch >= DMUS_PCHANNEL_ALL; }

static void port_flush(struct pport *pp)
{
    if (pp->dirty) {
        IDirectMusicPort_PlayBuffer(pp->port, pp->buf);
        IDirectMusicBuffer_Flush(pp->buf);
        pp->dirty = 0;
    }
}

static void out_short1(struct perf *p, struct pmap *m, REFERENCE_TIME rt, u8 st, u8 b1, u8 b2)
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
    for (u32 i = 0; i < p->nntype; i++)
        if (same_guid(&p->ntype[i], g))
            return 1;
    if (ss && ss->seg)
        for (u32 i = 0; i < ss->seg->nntype; i++)
            if (same_guid(&ss->seg->ntype[i], g))
                return 1;
    return 0;
}

static HRESULT out_process(struct perf *p, DMUS_PMSG *m)
{
    switch (m->dwType) {
    case DMUS_PMSGT_NOTE: {
        DMUS_NOTE_PMSG *n = (DMUS_NOTE_PMSG *)m;
        if (n->bFlags & DMUS_NOTEF_NOTEON) {
            out_short(p, m->dwPChannel, m->rtTime, 0x90, n->bMidiValue & 0x7F, n->bVelocity & 0x7F);
            /* the same message comes back as the note off */
            n->bFlags &= ~DMUS_NOTEF_NOTEON;
            m->mtTime += n->mtDuration > 0 ? n->mtDuration : 1;
            m->rtTime = mt2rt(p, m->mtTime);
            return DMUS_S_REQUEUE;
        }
        out_short(p, m->dwPChannel, m->rtTime, 0x80, n->bMidiValue & 0x7F, 0);
        return DMUS_S_FREE;
    }
    case DMUS_PMSGT_MIDI: {
        DMUS_MIDI_PMSG *n = (DMUS_MIDI_PMSG *)m;
        if (n->bStatus < 0xF0)
            out_short(p, m->dwPChannel, m->rtTime, n->bStatus & 0xF0, n->bByte1 & 0x7F, n->bByte2 & 0x7F);
        return DMUS_S_FREE;
    }
    case DMUS_PMSGT_PATCH: {
        DMUS_PATCH_PMSG *n = (DMUS_PATCH_PMSG *)m;
        out_short(p, m->dwPChannel, m->rtTime, 0xB0, 0, n->byMSB & 0x7F);
        out_short(p, m->dwPChannel, m->rtTime, 0xB0, 32, n->byLSB & 0x7F);
        out_short(p, m->dwPChannel, m->rtTime, 0xC0, n->byInstrument & 0x7F, 0);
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
        h->next = NULL;
        if (p->ntail)
            p->ntail->next = h;
        else
            p->notes = h;
        p->ntail = h;
        if (++p->nnotes > MAX_NOTES) {
            struct pm *o = p->notes;
            p->notes = o->next;
            p->nnotes--;
            pm_free(p, (DMUS_PMSG *)(o + 1));
        }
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
    if (ss) {
        n->punkUser = (IUnknown *)&ss->iface;
        IUnknown_AddRef(n->punkUser);
    }
    pm_of((DMUS_PMSG *)n)->ss = ss;
    pm_of((DMUS_PMSG *)n)->tagged = 1;
    enqueue(p, (DMUS_PMSG *)n);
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
    ss->done = 1;
    ss->aborted = (u8)abort;
    ss->end = end;
    if (!ss->first) {
        if (!abort) {
            MUSIC_TIME a = end - DMUS_PPQ > ss->start ? end - DMUS_PPQ : ss->start;
            notify(p, ss, &GUID_NOTIFICATION_SEGMENT, DMUS_NOTIFICATION_SEGALMOSTEND, a, 0, 0);
        }
        notify(p, ss, &GUID_NOTIFICATION_SEGMENT, abort ? DMUS_NOTIFICATION_SEGABORT : DMUS_NOTIFICATION_SEGEND, end, 0,
               0);
    }
    segstate_endplay(ss);
    if (p->music_on && !playing(p, ss)) {
        p->music_on = 0;
        notify(p, ss, &GUID_NOTIFICATION_PERFORMANCE, DMUS_NOTIFICATION_MUSICALMOSTEND,
               end - DMUS_PPQ > ss->start ? end - DMUS_PPQ : ss->start, 0, 0);
        notify(p, ss, &GUID_NOTIFICATION_PERFORMANCE, DMUS_NOTIFICATION_MUSICSTOPPED, end, 0, 0);
    }
}

/* what a state's tracks sent for time at or after mt is taken back; the
 * notes already sounding end at mt instead */
static void flush_ss(struct perf *p, struct segstate *ss, MUSIC_TIME mt)
{
    struct pm *keep = NULL, **kt = &keep;
    for (struct pm **pp = &p->queue; *pp;) {
        struct pm *h = *pp;
        DMUS_PMSG *m = (DMUS_PMSG *)(h + 1);
        if (h->ss != ss || m->mtTime < mt || m->dwType == DMUS_PMSGT_NOTIFICATION) {
            pp = &h->next;
            continue;
        }
        *pp = h->next;
        if (m->dwType == DMUS_PMSGT_NOTE && !(((DMUS_NOTE_PMSG *)m)->bFlags & DMUS_NOTEF_NOTEON)) {
            m->mtTime = mt;
            m->rtTime = mt2rt(p, mt);
            h->next = NULL;
            *kt = h;
            kt = &h->next;
        } else
            pm_free(p, m);
    }
    p->qtail = NULL;
    for (struct pm *h = p->queue; h; h = h->next)
        p->qtail = h;
    while (keep) {
        struct pm *h = keep;
        keep = h->next;
        enqueue(p, (DMUS_PMSG *)(h + 1));
    }
}

static void stop_state(struct perf *p, struct segstate *ss, MUSIC_TIME at)
{
    if (ss->done)
        return;
    if (at < ss->start)
        at = ss->start;
    flush_ss(p, ss, at);
    if (ss->first || ss->played >= at)
        finish(p, ss, 1, at);
    else
        ss->stop = at;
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
    MUSIC_TIME lstart = s->loop_end ? s->loop_start : 0, lend = s->loop_end ? s->loop_end : s->length;
    u8 looped = 0;
    for (int guard = 0; guard < 256 && ss->played < target && !ss->done; guard++) {
        MUSIC_TIME pass_end = ss->repeats && ss->seek < lend ? lend : s->length;
        MUSIC_TIME hi = ss->seek + (target - ss->played);
        if (hi > pass_end)
            hi = pass_end;
        if (ss->stop != MT_MAX && hi > ss->seek + (ss->stop - ss->played))
            hi = ss->seek + (ss->stop - ss->played);
        if (hi > ss->seek) {
            DWORD fl = ss->first ? DMUS_TRACKF_START | (ss->seek ? DMUS_TRACKF_SEEK : 0) : looped ? DMUS_TRACKF_LOOP : 0;
            MUSIC_TIME off = ss->played - ss->seek;
            p->cur = ss;
            for (u32 i = 0; i < ss->ntr; i++)
                IDirectMusicTrack_Play(ss->tr[i].t, ss->tr[i].data, ss->seek, hi, off, fl,
                                       (IDirectMusicPerformance *)&p->iface, (IDirectMusicSegmentState *)&ss->iface,
                                       i + 1);
            p->cur = NULL;
            beats(p, ss, ss->seek, hi, off);
            ss->played += hi - ss->seek;
            ss->seek = hi;
        }
        ss->first = 0;
        looped = 0;
        if (ss->stop != MT_MAX && ss->played >= ss->stop) {
            finish(p, ss, 1, ss->stop);
            break;
        }
        if (ss->seek >= pass_end) {
            if (ss->repeats && pass_end == lend && lend > lstart) {
                if (ss->repeats != DMUS_SEG_REPEAT_INFINITE)
                    ss->repeats--;
                ss->seek = lstart;
                looped = 1;
                notify(p, ss, &GUID_NOTIFICATION_SEGMENT, DMUS_NOTIFICATION_SEGLOOP, ss->played, 0, 0);
            } else {
                finish(p, ss, 0, ss->played);
                break;
            }
        }
    }
}

/* where a state will end, MT_MAX if it loops for ever */
static MUSIC_TIME ss_end(struct segstate *ss)
{
    struct seg *s = ss->seg;
    if (ss->done)
        return ss->end;
    if (ss->stop != MT_MAX)
        return ss->stop;
    if (ss->repeats == DMUS_SEG_REPEAT_INFINITE)
        return MT_MAX;
    MUSIC_TIME lstart = s->loop_end ? s->loop_start : 0, lend = s->loop_end ? s->loop_end : s->length;
    MUSIC_TIME at = (ss->first ? ss->start : ss->played) - ss->seek;
    s64 e = (s64)at + s->length + (s64)ss->repeats * (lend - lstart);
    return e > MT_MAX ? MT_MAX : (MUSIC_TIME)e;
}

static struct segstate *primary(struct perf *p, MUSIC_TIME mt)
{
    struct segstate *best = NULL;
    for (struct segstate *s = p->states; s; s = s->next)
        if (s->primary && s->start <= mt && (!s->done || mt < s->end) && (!best || s->start >= best->start))
            best = s;
    return best;
}

/* mt moved up to a grid, beat or measure boundary of the primary
 * segment playing then */
static MUSIC_TIME resolve(struct perf *p, MUSIC_TIME mt, DWORD flags)
{
    if (!(flags & (DMUS_SEGF_MEASURE | DMUS_SEGF_BEAT | DMUS_SEGF_GRID)))
        return mt;
    struct segstate *ss = primary(p, mt);
    if (!ss)
        return mt;
    MUSIC_TIME origin = ss->first ? ss->start - ss->seek : ss->played - ss->seek;
    DMUS_TIMESIGNATURE ts;
    timesig(p, ss, mt - origin, &ts);
    MUSIC_TIME unit = DMUS_PPQ * 4 / ts.bBeat;
    if (flags & DMUS_SEGF_MEASURE)
        unit *= ts.bBeatsPerMeasure;
    else if (!(flags & DMUS_SEGF_BEAT))
        unit = unit / ts.wGridsPerBeat > 0 ? unit / ts.wGridsPerBeat : 1;
    MUSIC_TIME rel = mt - origin;
    if (rel <= 0)
        return mt;
    return origin + (rel + unit - 1) / unit * unit;
}

/* ============================================================ the thread */

static void apply_volume(struct perf *p)
{
    LONG v = p->master_vol + (p->defpath ? p->defpath->vol : 0);
    if (v < DMUS_VOLUME_MIN)
        v = DMUS_VOLUME_MIN;
    if (v == p->applied_vol)
        return;
    p->applied_vol = v;
    for (u32 i = 0; i < p->nports; i++) {
        IKsControl *k;
        if (FAILED(IDirectMusicPort_QueryInterface(p->ports[i].port, &IID_IKsControl, (void **)&k)))
            continue;
        KSPROPERTY pr = { .Set = GUID_DMUS_PROP_Volume, .Id = 0, .Flags = KSPROPERTY_TYPE_SET };
        ULONG got;
        IKsControl_KsProperty(k, &pr, sizeof pr, &v, sizeof v, &got);
        IKsControl_Release(k);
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
        struct pm *due = p->imm, **dt;
        p->imm = p->itail = NULL;
        dt = &due;
        while (*dt)
            dt = &(*dt)->next;
        for (struct pm **pp = &p->queue; *pp;) {
            struct pm *h = *pp;
            DMUS_PMSG *m = (DMUS_PMSG *)(h + 1);
            if (m->rtTime > lead)
                break;
            int at = (m->dwFlags & DMUS_PMSGF_TOOL_ATTIME) ||
                     (m->dwType == DMUS_PMSGT_NOTIFICATION && ours_tool(p, m->pTool));
            if (at && m->rtTime > n) {
                pp = &h->next;
                continue;
            }
            *pp = h->next;
            h->next = NULL;
            *dt = h;
            dt = &h->next;
        }
        p->qtail = NULL;
        for (struct pm *h = p->queue; h; h = h->next)
            p->qtail = h;
        if (!due)
            break;
        while (due) {
            struct pm *h = due;
            due = h->next;
            h->magic = PM_MAGIC;
            h->next = NULL;
            DMUS_PMSG *m = (DMUS_PMSG *)(h + 1);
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
    for (u32 i = 0; i < p->nports; i++)
        port_flush(&p->ports[i]);
}

static void tick(struct perf *p)
{
    REFERENCE_TIME n = now(p), lead = queue_time(p);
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
    while (p->notes && p->notify_keep &&
           ((DMUS_PMSG *)(p->notes + 1))->rtTime + p->notify_keep < n) {
        struct pm *h = p->notes;
        p->notes = h->next;
        if (!p->notes)
            p->ntail = NULL;
        p->nnotes--;
        pm_free(p, (DMUS_PMSG *)(h + 1));
    }
}

static DWORD WINAPI perf_thread(void *arg)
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

/* ============================================================ IDirectMusicPerformance8 */

static HRESULT WINAPI p_qi(IDirectMusicPerformance8 *t, REFIID r, void **o)
{
    struct perf *p = pf(t);
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicPerformance) ||
        same_guid(r, &IID_IDirectMusicPerformance2) || same_guid(r, &IID_IDirectMusicPerformance8))
        *o = &p->iface;
    else if (same_guid(r, &IID_IDirectMusicGraph))
        *o = &p->graph;
    else if (same_guid(r, &IID_IDirectMusicTool))
        *o = &p->tool;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&p->ref);
    return S_OK;
}
static ULONG WINAPI p_addref(IDirectMusicPerformance8 *t) { return (ULONG)InterlockedIncrement(&pf(t)->ref); }
static HRESULT WINAPI p_closedown(IDirectMusicPerformance8 *t);
static ULONG WINAPI p_release(IDirectMusicPerformance8 *t)
{
    struct perf *p = pf(t);
    LONG r = InterlockedDecrement(&p->ref);
    if (!r) {
        p_closedown(t);
        DeleteCriticalSection(&p->cs);
        dm_free(p);
        dm_obj_del();
    }
    return (ULONG)r;
}

static HRESULT start(struct perf *p, IDirectMusic **pdm, IDirectSound *ds, HWND hwnd)
{
    if (p->inited)
        return DMUS_E_ALREADY_INITED;
    HRESULT hr;
    if (pdm && *pdm)
        hr = IDirectMusic_QueryInterface(*pdm, &IID_IDirectMusic8, (void **)&p->dm);
    else
        hr = dm_create(&CLSID_DirectMusic, &IID_IDirectMusic8, (void **)&p->dm);
    if (FAILED(hr))
        return hr;
    if (pdm && !*pdm) {
        *pdm = (IDirectMusic *)p->dm;
        IDirectMusic8_AddRef(p->dm);
    }
    if (ds) {
        p->ds = ds;
        IDirectSound_AddRef(ds);
    }
    IDirectMusic8_SetDirectSound(p->dm, ds, hwnd);
    IDirectMusic8_GetMasterClock(p->dm, NULL, &p->clock);
    p->ntm = 0;
    tpt_add(p, 0, now(p), 120.0);
    p->wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    p->thread = CreateThread(NULL, 0, perf_thread, p, 0, &p->tid);
    if (p->thread)
        SetThreadPriority(p->thread, THREAD_PRIORITY_HIGHEST);
    p->inited = 1;
    p->closed = 0;
    return S_OK;
}

static HRESULT WINAPI p_init(IDirectMusicPerformance8 *t, IDirectMusic **pdm, LPDIRECTSOUND ds, HWND h)
{
    struct perf *p = pf(t);
    EnterCriticalSection(&p->cs);
    HRESULT hr = start(p, pdm, ds, h);
    LeaveCriticalSection(&p->cs);
    return hr;
}

static HRESULT WINAPI p_addport(IDirectMusicPerformance8 *t, IDirectMusicPort *port);
static HRESULT play(struct perf *p, IDirectMusicSegment *sg, DWORD flags, __int64 when, struct apath *path,
                    IUnknown *from, IDirectMusicSegmentState **out)
{
    struct seg *s = seg_from(sg);
    if (out)
        *out = NULL;
    if (!sg)
        return E_POINTER;
    if (!s)
        return E_INVALIDARG;
    if (!p->inited)
        return DMUS_E_NO_MASTER_CLOCK;
    EnterCriticalSection(&p->cs);
    if (!p->nports && FAILED(p_addport(&p->iface, NULL))) {   /* DirectX 6 programs that skip AddPort */
        LeaveCriticalSection(&p->cs);
        return DMUS_E_NO_AUDIOPATH;
    }
    MUSIC_TIME q = rt2mt(p, queue_time(p)), at;
    if (!when)
        at = q;
    else if (flags & DMUS_SEGF_REFTIME)
        at = rt2mt(p, when);
    else
        at = (MUSIC_TIME)when;
    if (at < q)
        at = q;
    if (flags & DMUS_SEGF_DEFAULT)
        flags |= s->resolution & (DMUS_SEGF_MEASURE | DMUS_SEGF_BEAT | DMUS_SEGF_GRID | DMUS_SEGF_SEGMENTEND);
    int prim = !(flags & DMUS_SEGF_SECONDARY);
    if (prim && (flags & DMUS_SEGF_QUEUE)) {
        for (struct segstate *o = p->states; o; o = o->next)
            if (o->primary && !o->done && ss_end(o) > at)
                at = ss_end(o);
    } else if (flags & DMUS_SEGF_SEGMENTEND) {
        struct segstate *o = primary(p, at);
        if (o && ss_end(o) != MT_MAX)
            at = ss_end(o);
    } else
        at = resolve(p, at, flags);
    struct segstate *ss;
    HRESULT hr = segstate_new(s, p, flags, &ss);
    if (FAILED(hr)) {
        LeaveCriticalSection(&p->cs);
        return hr;
    }
    ss->start = at;
    ss->played = at;
    ss->primary = (u8)prim;
    ss->path = path;
    if (p->autodl)
        IDirectMusicSegment8_SetParam(&s->iface, &GUID_Download, 0xFFFFFFFF, DMUS_SEG_ALLTRACKS, 0,
                                      (IUnknown *)&p->iface);
    /* a new primary segment takes over from the one playing; one played
     * in place of another (PlaySegmentEx pFrom) ends that one */
    for (struct segstate *o = p->states; o; o = o->next) {
        int replace = prim && o->primary && !(flags & DMUS_SEGF_QUEUE);
        if (from && ((IUnknown *)&o->iface == from || (IUnknown *)&o->seg->iface == from))
            replace = 1;
        if (replace)
            stop_state(p, o, at);
    }
    struct segstate **pp = &p->states;
    while (*pp)
        pp = &(*pp)->next;
    *pp = ss;
    if (out) {
        *out = (IDirectMusicSegmentState *)&ss->iface;
        IDirectMusicSegmentState8_AddRef(&ss->iface);
    }
    LeaveCriticalSection(&p->cs);
    SetEvent(p->wake);
    return S_OK;
}

static HRESULT WINAPI p_play(IDirectMusicPerformance8 *t, IDirectMusicSegment *s, DWORD f, __int64 when,
                             IDirectMusicSegmentState **out)
{
    return play(pf(t), s, f, when, NULL, NULL, out);
}

static HRESULT stop(struct perf *p, struct seg *s, IDirectMusicSegmentState *st, MUSIC_TIME mt, DWORD flags)
{
    if (!p->inited)
        return S_OK;
    EnterCriticalSection(&p->cs);
    MUSIC_TIME q = rt2mt(p, queue_time(p));
    MUSIC_TIME at = mt > q ? resolve(p, mt, flags) : resolve(p, q, flags);
    for (struct segstate *o = p->states; o; o = o->next) {
        if (st && (IDirectMusicSegmentState *)&o->iface != st)
            continue;
        if (s && o->seg != s)
            continue;
        stop_state(p, o, at);
    }
    LeaveCriticalSection(&p->cs);
    return S_OK;
}

static HRESULT WINAPI p_stop(IDirectMusicPerformance8 *t, IDirectMusicSegment *s, IDirectMusicSegmentState *st,
                             MUSIC_TIME mt, DWORD flags)
{
    if (s && !seg_from(s))
        return S_OK;
    return stop(pf(t), seg_from(s), st, mt, flags);
}

static HRESULT WINAPI p_getss(IDirectMusicPerformance8 *t, IDirectMusicSegmentState **o, MUSIC_TIME mt)
{
    struct perf *p = pf(t);
    if (!o)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    struct segstate *ss = primary(p, mt);
    *o = ss ? (IDirectMusicSegmentState *)&ss->iface : NULL;
    if (ss)
        IDirectMusicSegmentState8_AddRef(&ss->iface);
    LeaveCriticalSection(&p->cs);
    return ss ? S_OK : DMUS_E_NOT_FOUND;
}

static HRESULT WINAPI p_setprep(IDirectMusicPerformance8 *t, DWORD ms)
{
    pf(t)->prepare_ms = ms < 100 ? 100 : ms > 10000 ? 10000 : ms;
    return S_OK;
}
static HRESULT WINAPI p_getprep(IDirectMusicPerformance8 *t, DWORD *ms)
{
    if (!ms)
        return E_POINTER;
    *ms = pf(t)->prepare_ms;
    return S_OK;
}
static HRESULT WINAPI p_setbump(IDirectMusicPerformance8 *t, DWORD ms)
{
    pf(t)->bumper_ms = ms > 1000 ? 1000 : ms;
    return S_OK;
}
static HRESULT WINAPI p_getbump(IDirectMusicPerformance8 *t, DWORD *ms)
{
    if (!ms)
        return E_POINTER;
    *ms = pf(t)->bumper_ms;
    return S_OK;
}

static HRESULT WINAPI p_send(IDirectMusicPerformance8 *t, DMUS_PMSG *m)
{
    struct perf *p = pf(t);
    if (!m)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    HRESULT hr = pm_send(p, m);
    LeaveCriticalSection(&p->cs);
    return hr;
}

static HRESULT WINAPI p_m2r(IDirectMusicPerformance8 *t, MUSIC_TIME mt, REFERENCE_TIME *rt)
{
    struct perf *p = pf(t);
    if (!rt)
        return E_POINTER;
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    EnterCriticalSection(&p->cs);
    *rt = mt2rt(p, mt);
    LeaveCriticalSection(&p->cs);
    return S_OK;
}
static HRESULT WINAPI p_r2m(IDirectMusicPerformance8 *t, REFERENCE_TIME rt, MUSIC_TIME *mt)
{
    struct perf *p = pf(t);
    if (!mt)
        return E_POINTER;
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    EnterCriticalSection(&p->cs);
    *mt = rt2mt(p, rt);
    LeaveCriticalSection(&p->cs);
    return S_OK;
}

static HRESULT WINAPI p_isplaying(IDirectMusicPerformance8 *t, IDirectMusicSegment *s, IDirectMusicSegmentState *st)
{
    struct perf *p = pf(t);
    if (!s && !st)
        return E_POINTER;
    if (!p->inited)
        return S_FALSE;
    HRESULT hr = S_FALSE;
    EnterCriticalSection(&p->cs);
    MUSIC_TIME mn = rt2mt(p, now(p));
    for (struct segstate *o = p->states; o; o = o->next) {
        if ((st && (IDirectMusicSegmentState *)&o->iface != st) || (s && (IDirectMusicSegment *)&o->seg->iface != s))
            continue;
        if (!o->done || mn < o->end)
            hr = S_OK;
    }
    LeaveCriticalSection(&p->cs);
    return hr;
}

static HRESULT WINAPI p_gettime(IDirectMusicPerformance8 *t, REFERENCE_TIME *rt, MUSIC_TIME *mt)
{
    struct perf *p = pf(t);
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    EnterCriticalSection(&p->cs);
    REFERENCE_TIME n = now(p);
    if (rt)
        *rt = n;
    if (mt)
        *mt = rt2mt(p, n);
    LeaveCriticalSection(&p->cs);
    return S_OK;
}

static HRESULT WINAPI p_alloc(IDirectMusicPerformance8 *t, ULONG cb, DMUS_PMSG **o)
{
    if (!o)
        return E_POINTER;
    if (cb < sizeof(DMUS_PMSG) || cb > 0x100000)
        return E_INVALIDARG;
    *o = pm_alloc(cb);
    return *o ? S_OK : E_OUTOFMEMORY;
}
static HRESULT WINAPI p_free(IDirectMusicPerformance8 *t, DMUS_PMSG *m)
{
    struct perf *p = pf(t);
    if (!m)
        return E_POINTER;
    struct pm *h = pm_of(m);
    if (h->magic == PM_QUEUED)
        return DMUS_E_CANNOT_FREE;
    if (h->magic != PM_MAGIC)
        return E_INVALIDARG;
    pm_free(p, m);
    return S_OK;
}

static HRESULT WINAPI p_getgraph(IDirectMusicPerformance8 *t, IDirectMusicGraph **g)
{
    struct perf *p = pf(t);
    if (!g)
        return E_POINTER;
    *g = p->ugraph;
    if (!p->ugraph)
        return DMUS_E_NOT_FOUND;
    IDirectMusicGraph_AddRef(p->ugraph);
    return S_OK;
}
static HRESULT WINAPI p_setgraph(IDirectMusicPerformance8 *t, IDirectMusicGraph *g)
{
    struct perf *p = pf(t);
    EnterCriticalSection(&p->cs);
    if (g)
        IDirectMusicGraph_AddRef(g);
    if (p->ugraph)
        IDirectMusicGraph_Release(p->ugraph);
    p->ugraph = g;
    LeaveCriticalSection(&p->cs);
    return S_OK;
}

static HRESULT WINAPI p_sethandle(IDirectMusicPerformance8 *t, HANDLE h, REFERENCE_TIME keep)
{
    struct perf *p = pf(t);
    p->notify = h;
    p->notify_keep = keep ? keep : 20000000;
    return S_OK;
}
static HRESULT WINAPI p_getnote(IDirectMusicPerformance8 *t, DMUS_NOTIFICATION_PMSG **o)
{
    struct perf *p = pf(t);
    if (!o)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    struct pm *h = p->notes;
    if (h) {
        p->notes = h->next;
        if (!p->notes)
            p->ntail = NULL;
        p->nnotes--;
        h->next = NULL;
    }
    LeaveCriticalSection(&p->cs);
    *o = h ? (DMUS_NOTIFICATION_PMSG *)(h + 1) : NULL;
    return h ? S_OK : S_FALSE;
}
static HRESULT WINAPI p_addnote(IDirectMusicPerformance8 *t, REFGUID g)
{
    struct perf *p = pf(t);
    if (!g)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    HRESULT hr = S_OK;
    u32 i;
    for (i = 0; i < p->nntype && !same_guid(&p->ntype[i], g); i++)
        ;
    if (i < p->nntype)
        hr = S_FALSE;
    else if (p->nntype == 8)
        hr = E_OUTOFMEMORY;
    else
        p->ntype[p->nntype++] = *g;
    LeaveCriticalSection(&p->cs);
    return hr;
}
static HRESULT WINAPI p_remnote(IDirectMusicPerformance8 *t, REFGUID g)
{
    struct perf *p = pf(t);
    if (!g)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    HRESULT hr = S_FALSE;
    for (u32 i = 0; i < p->nntype; i++)
        if (same_guid(&p->ntype[i], g)) {
            p->ntype[i] = p->ntype[--p->nntype];
            hr = S_OK;
            break;
        }
    LeaveCriticalSection(&p->cs);
    return hr;
}

/* ------------------------------------------------------------ ports and channels */

static int port_index(struct perf *p, IDirectMusicPort *port)
{
    for (u32 i = 0; i < p->nports; i++)
        if (p->ports[i].port == port)
            return (int)i;
    return -1;
}

static HRESULT add_port(struct perf *p, IDirectMusicPort *port)
{
    if (port_index(p, port) >= 0)
        return S_FALSE;
    if (p->nports == MAX_PORTS)
        return E_OUTOFMEMORY;
    struct pport *pp = &p->ports[p->nports];
    DMUS_BUFFERDESC bd;
    memset(&bd, 0, sizeof bd);
    bd.dwSize = sizeof bd;
    bd.cbBuffer = 4096;
    HRESULT hr = IDirectMusic8_CreateMusicBuffer(p->dm, &bd, &pp->buf, NULL);
    if (FAILED(hr))
        return hr;
    pp->port = port;
    IDirectMusicPort_AddRef(port);
    IDirectMusicPort_GetLatencyClock(port, &pp->lat);
    pp->groups = 1;
    IDirectMusicPort_GetNumChannelGroups(port, &pp->groups);
    IDirectMusicPort_Activate(port, TRUE);
    p->nports++;
    p->applied_vol = 0x7FFFFFFF;        /* send the volume again */
    apply_volume(p);
    return S_OK;
}

static int map_grow(struct perf *p, u32 n)
{
    if (n <= p->nmap)
        return 1;
    n = (n + 15) & ~15u;
    struct pmap *m = dm_realloc(p->map, n * sizeof *m);
    if (!m)
        return 0;
    p->map = m;
    p->nmap = n;
    return 1;
}

static HRESULT assign(struct perf *p, DWORD pch, IDirectMusicPort *port, DWORD group, DWORD mch)
{
    int i = port_index(p, port);
    if (i < 0)
        return E_INVALIDARG;
    if (pch >= 0x10000 || mch > 15 || !group)
        return E_INVALIDARG;
    if (!map_grow(p, pch + 1))
        return E_OUTOFMEMORY;
    p->map[pch].used = 1;
    p->map[pch].port = (u8)i;
    p->map[pch].group = group;
    p->map[pch].mch = (u8)mch;
    return S_OK;
}

static HRESULT default_port(struct perf *p, DWORD groups)
{
    if (p->defport) {
        DWORD have = 1;
        IDirectMusicPort_GetNumChannelGroups(p->defport, &have);
        if (groups > have)
            IDirectMusicPort_SetNumChannelGroups(p->defport, groups);
        int i = port_index(p, p->defport);
        if (i >= 0)
            IDirectMusicPort_GetNumChannelGroups(p->defport, &p->ports[i].groups);
        return S_OK;
    }
    DMUS_PORTPARAMS8 pp;
    memset(&pp, 0, sizeof pp);
    pp.dwSize = sizeof pp;
    pp.dwValidParams = DMUS_PORTPARAMS_CHANNELGROUPS;
    pp.dwChannelGroups = groups;
    if (p->aparams.dwValidData & DMUS_AUDIOPARAMS_VOICES) {
        pp.dwValidParams |= DMUS_PORTPARAMS_VOICES;
        pp.dwVoices = p->aparams.dwVoices;
    }
    if (p->aparams.dwValidData & DMUS_AUDIOPARAMS_SAMPLERATE) {
        pp.dwValidParams |= DMUS_PORTPARAMS_SAMPLERATE;
        pp.dwSampleRate = p->aparams.dwSampleRate;
    }
    GUID g;
    memset(&g, 0, sizeof g);
    if (p->aparams.dwValidData & DMUS_AUDIOPARAMS_DEFAULTSYNTH)
        g = p->aparams.clsidDefaultSynth;
    HRESULT hr = IDirectMusic8_CreatePort(p->dm, &g, &pp, &p->defport, NULL);
    if (FAILED(hr))
        return hr;
    hr = add_port(p, p->defport);
    return FAILED(hr) ? hr : S_OK;
}

static HRESULT WINAPI p_addport(IDirectMusicPerformance8 *t, IDirectMusicPort *port)
{
    struct perf *p = pf(t);
    if (!p->inited)
        return DMUS_E_NOT_INIT;
    EnterCriticalSection(&p->cs);
    HRESULT hr;
    if (!port) {
        hr = default_port(p, 1);
        if (SUCCEEDED(hr)) {
            for (u32 c = 0; c < 16; c++)
                assign(p, c, p->defport, 1, c);
            if (p->next_pch < 16)
                p->next_pch = 16;
        }
    } else
        hr = add_port(p, port);
    LeaveCriticalSection(&p->cs);
    return hr;
}

static HRESULT WINAPI p_remport(IDirectMusicPerformance8 *t, IDirectMusicPort *port)
{
    struct perf *p = pf(t);
    EnterCriticalSection(&p->cs);
    int i = port_index(p, port);
    if (i < 0) {
        LeaveCriticalSection(&p->cs);
        return E_INVALIDARG;
    }
    struct pport *pp = &p->ports[i];
    port_flush(pp);
    IDirectMusicBuffer_Release(pp->buf);
    if (pp->lat)
        IReferenceClock_Release(pp->lat);
    IDirectMusicPort_Release(pp->port);
    for (u32 k = 0; k < p->nmap; k++)
        if (p->map[k].used && p->map[k].port == i)
            p->map[k].used = 0;
        else if (p->map[k].used && p->map[k].port > i)
            p->map[k].port--;
    memmove(pp, pp + 1, (p->nports - (u32)i - 1) * sizeof *pp);
    p->nports--;
    if (port == p->defport) {
        IDirectMusicPort_Release(p->defport);
        p->defport = NULL;
    }
    LeaveCriticalSection(&p->cs);
    return S_OK;
}

static HRESULT WINAPI p_assignblock(IDirectMusicPerformance8 *t, DWORD block, IDirectMusicPort *port, DWORD group)
{
    struct perf *p = pf(t);
    if (!port)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    HRESULT hr = S_OK;
    for (u32 c = 0; c < 16 && SUCCEEDED(hr); c++)
        hr = assign(p, block * 16 + c, port, group, c);
    LeaveCriticalSection(&p->cs);
    return hr;
}
static HRESULT WINAPI p_assign(IDirectMusicPerformance8 *t, DWORD pch, IDirectMusicPort *port, DWORD group, DWORD mch)
{
    struct perf *p = pf(t);
    if (!port)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    HRESULT hr = assign(p, pch, port, group, mch);
    LeaveCriticalSection(&p->cs);
    return hr;
}
static HRESULT WINAPI p_pchinfo(IDirectMusicPerformance8 *t, DWORD pch, IDirectMusicPort **port, DWORD *group,
                                DWORD *mch)
{
    struct perf *p = pf(t);
    EnterCriticalSection(&p->cs);
    struct pmap *m = pmap(p, pch);
    if (m) {
        if (port) {
            *port = p->ports[m->port].port;
            IDirectMusicPort_AddRef(*port);
        }
        if (group)
            *group = m->group;
        if (mch)
            *mch = m->mch;
    }
    LeaveCriticalSection(&p->cs);
    return m ? S_OK : E_INVALIDARG;
}

static HRESULT WINAPI p_download(IDirectMusicPerformance8 *t, IDirectMusicInstrument *ins, DWORD pch,
                                 IDirectMusicDownloadedInstrument **di, DMUS_NOTERANGE *r, DWORD nr,
                                 IDirectMusicPort **port, DWORD *group, DWORD *mch)
{
    struct perf *p = pf(t);
    if (!ins || !di)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    struct pmap *m = pmap(p, pch);
    IDirectMusicPort *pt = m ? p->ports[m->port].port : NULL;
    DWORD g = m ? m->group : 0, c = m ? m->mch : 0;
    if (pt)
        IDirectMusicPort_AddRef(pt);
    LeaveCriticalSection(&p->cs);
    if (!pt)
        return E_INVALIDARG;
    HRESULT hr = IDirectMusicPort_DownloadInstrument(pt, ins, di, r, nr);
    if (SUCCEEDED(hr)) {
        if (port) {
            *port = pt;
            IDirectMusicPort_AddRef(pt);
        }
        if (group)
            *group = g;
        if (mch)
            *mch = c;
    }
    IDirectMusicPort_Release(pt);
    return hr;
}

static HRESULT WINAPI p_invalidate(IDirectMusicPerformance8 *t, MUSIC_TIME mt, DWORD f) { return S_OK; }

static HRESULT WINAPI p_getparam(IDirectMusicPerformance8 *t, REFGUID g, DWORD groups, DWORD i, MUSIC_TIME mt,
                                 MUSIC_TIME *next, void *v)
{
    struct perf *p = pf(t);
    if (!g || !v)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    struct segstate *ss = p->ntm ? primary(p, mt) : NULL;
    HRESULT hr = DMUS_E_NOT_FOUND;
    if (ss) {
        MUSIC_TIME origin = ss->first ? ss->start - ss->seek : ss->played - ss->seek;
        hr = IDirectMusicSegment8_GetParam(&ss->seg->iface, g, groups, i, mt - origin, next, v);
    }
    LeaveCriticalSection(&p->cs);
    return hr;
}
static HRESULT WINAPI p_setparam(IDirectMusicPerformance8 *t, REFGUID g, DWORD groups, DWORD i, MUSIC_TIME mt, void *v)
{
    struct perf *p = pf(t);
    if (!g)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    struct segstate *ss = p->ntm ? primary(p, mt) : NULL;
    HRESULT hr = DMUS_E_NOT_FOUND;
    if (ss)
        hr = IDirectMusicSegment8_SetParam(&ss->seg->iface, g, groups, i, mt - (ss->played - ss->seek), v);
    LeaveCriticalSection(&p->cs);
    return hr;
}

static HRESULT WINAPI p_getglobal(IDirectMusicPerformance8 *t, REFGUID g, void *v, DWORD n)
{
    struct perf *p = pf(t);
    if (!g || !v)
        return E_POINTER;
    if (same_guid(g, &GUID_PerfMasterTempo) && n >= sizeof(float))
        *(float *)v = p->master_tempo;
    else if (same_guid(g, &GUID_PerfMasterVolume) && n >= sizeof(LONG))
        *(LONG *)v = p->master_vol;
    else if (same_guid(g, &GUID_PerfMasterGrooveLevel) && n >= 1)
        *(char *)v = p->groove;
    else if (same_guid(g, &GUID_PerfAutoDownload) && n >= sizeof(BOOL))
        *(BOOL *)v = p->autodl;
    else {
        EnterCriticalSection(&p->cs);
        struct gparam *e;
        for (e = p->gparams; e && !same_guid(&e->g, g); e = e->next)
            ;
        if (e)
            memcpy(v, e->data, n < e->size ? n : e->size);
        LeaveCriticalSection(&p->cs);
        return e ? S_OK : E_INVALIDARG;
    }
    return S_OK;
}
static HRESULT WINAPI p_setglobal(IDirectMusicPerformance8 *t, REFGUID g, void *v, DWORD n)
{
    struct perf *p = pf(t);
    if (!g || !v)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    HRESULT hr = S_OK;
    if (same_guid(g, &GUID_PerfMasterTempo) && n >= sizeof(float)) {
        if (p->ntm)
            master_tempo_set(p, *(float *)v);
        else
            p->master_tempo = *(float *)v;
    } else if (same_guid(g, &GUID_PerfMasterVolume) && n >= sizeof(LONG)) {
        LONG x = *(LONG *)v;
        p->master_vol = x < DMUS_VOLUME_MIN ? DMUS_VOLUME_MIN : x > DMUS_VOLUME_MAX ? DMUS_VOLUME_MAX : x;
        apply_volume(p);
    } else if (same_guid(g, &GUID_PerfMasterGrooveLevel) && n >= 1)
        p->groove = *(char *)v;
    else if (same_guid(g, &GUID_PerfAutoDownload) && n >= sizeof(BOOL))
        p->autodl = *(BOOL *)v;
    else if (n > 4096)
        hr = E_INVALIDARG;
    else {
        struct gparam **pp = &p->gparams;
        while (*pp && !same_guid(&(*pp)->g, g))
            pp = &(*pp)->next;
        struct gparam *e = dm_alloc(sizeof *e + n);
        if (!e)
            hr = E_OUTOFMEMORY;
        else {
            e->g = *g;
            e->size = n;
            memcpy(e->data, v, n);
            if (*pp) {
                e->next = (*pp)->next;
                dm_free(*pp);
            }
            *pp = e;
        }
    }
    LeaveCriticalSection(&p->cs);
    return hr;
}

static HRESULT WINAPI p_getlatency(IDirectMusicPerformance8 *t, REFERENCE_TIME *rt)
{
    struct perf *p = pf(t);
    if (!rt)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    *rt = latency(p);
    LeaveCriticalSection(&p->cs);
    return S_OK;
}
static HRESULT WINAPI p_getqueue(IDirectMusicPerformance8 *t, REFERENCE_TIME *rt)
{
    struct perf *p = pf(t);
    if (!rt)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    *rt = queue_time(p);
    LeaveCriticalSection(&p->cs);
    return S_OK;
}
static HRESULT WINAPI p_adjust(IDirectMusicPerformance8 *t, REFERENCE_TIME d)
{
    struct perf *p = pf(t);
    EnterCriticalSection(&p->cs);
    for (u32 i = 0; i < p->ntm; i++)
        p->tm[i].rt += d;
    LeaveCriticalSection(&p->cs);
    return S_OK;
}

static HRESULT WINAPI p_closedown(IDirectMusicPerformance8 *t)
{
    struct perf *p = pf(t);
    if (!p->inited)
        return S_OK;
    p->quit = 1;
    if (p->thread) {
        SetEvent(p->wake);
        WaitForSingleObject(p->thread, 5000);
        CloseHandle(p->thread);
        p->thread = NULL;
    }
    EnterCriticalSection(&p->cs);
    struct pm *lists[3] = { p->queue, p->imm, p->notes };
    for (u32 k = 0; k < 3; k++)
        while (lists[k]) {
            struct pm *h = lists[k];
            lists[k] = h->next;
            pm_free(p, (DMUS_PMSG *)(h + 1));
        }
    p->queue = p->qtail = p->imm = p->itail = p->notes = p->ntail = NULL;
    p->nnotes = 0;
    /* the ports hear the end of every note */
    for (u32 c = 0; c < p->nmap; c++)
        if (p->map[c].used) {
            out_short1(p, &p->map[c], 0, 0xB0, 123, 0);
            out_short1(p, &p->map[c], 0, 0xB0, 120, 0);
        }
    for (u32 i = 0; i < p->nports; i++)
        port_flush(&p->ports[i]);
    while (p->states) {
        struct segstate *s = p->states;
        p->states = s->next;
        segstate_endplay(s);
        s->done = 1;
        s->p = NULL;
        IDirectMusicSegmentState8_Release(&s->iface);
    }
    for (struct apath *a = p->paths; a; a = a->next)
        a->p = NULL;
    p->paths = NULL;
    struct apath *dp = p->defpath;
    p->defpath = NULL;
    for (u32 i = 0; i < p->nports; i++) {
        IDirectMusicBuffer_Release(p->ports[i].buf);
        if (p->ports[i].lat)
            IReferenceClock_Release(p->ports[i].lat);
        IDirectMusicPort_Release(p->ports[i].port);
    }
    p->nports = 0;
    if (p->defport) {
        IDirectMusicPort_Activate(p->defport, FALSE);
        IDirectMusicPort_Release(p->defport);
        p->defport = NULL;
    }
    dm_free(p->map);
    p->map = NULL;
    p->nmap = 0;
    while (p->gparams) {
        struct gparam *e = p->gparams;
        p->gparams = e->next;
        dm_free(e);
    }
    if (p->ugraph)
        IDirectMusicGraph_Release(p->ugraph);
    p->ugraph = NULL;
    if (p->clock)
        IReferenceClock_Release(p->clock);
    p->clock = NULL;
    if (p->ds)
        IDirectSound_Release(p->ds);
    p->ds = NULL;
    if (p->dm)
        IDirectMusic8_Release(p->dm);
    p->dm = NULL;
    if (p->wake)
        CloseHandle(p->wake);
    p->wake = NULL;
    p->ntm = 0;
    p->inited = 0;
    p->closed = 1;
    p->quit = 0;
    LeaveCriticalSection(&p->cs);
    if (dp)
        IDirectMusicAudioPath_Release(&dp->iface);
    return S_OK;
}

static HRESULT WINAPI p_resolved(IDirectMusicPerformance8 *t, REFERENCE_TIME rt, REFERENCE_TIME *out, DWORD f)
{
    struct perf *p = pf(t);
    if (!out)
        return E_POINTER;
    if (!p->ntm)
        return DMUS_E_NO_MASTER_CLOCK;
    EnterCriticalSection(&p->cs);
    REFERENCE_TIME lo = 0;
    if (f & DMUS_TIME_RESOLVE_AFTERPREPARETIME)
        lo = now(p) + (REFERENCE_TIME)p->prepare_ms * 10000;
    else if (f & DMUS_TIME_RESOLVE_AFTERQUEUETIME)
        lo = queue_time(p);
    else if (f & DMUS_TIME_RESOLVE_AFTERLATENCYTIME)
        lo = latency(p);
    if (rt < lo)
        rt = lo;
    MUSIC_TIME mt = rt2mt(p, rt);
    struct segstate *o = (f & DMUS_TIME_RESOLVE_SEGMENTEND) ? primary(p, mt) : NULL;
    if (o && ss_end(o) != MT_MAX)
        mt = ss_end(o);
    else
        mt = resolve(p, mt, f);
    *out = mt2rt(p, mt);
    LeaveCriticalSection(&p->cs);
    return S_OK;
}

static HRESULT WINAPI p_midi2music(IDirectMusicPerformance8 *t, BYTE v, DMUS_CHORD_KEY *c, BYTE mode, BYTE lvl, WORD *o)
{
    return E_NOTIMPL;
}
static HRESULT WINAPI p_music2midi(IDirectMusicPerformance8 *t, WORD v, DMUS_CHORD_KEY *c, BYTE mode, BYTE lvl, BYTE *o)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI p_time2rhythm(IDirectMusicPerformance8 *t, MUSIC_TIME mt, DMUS_TIMESIGNATURE *ts, WORD *meas,
                                    BYTE *beat, BYTE *grid, short *off)
{
    if (!ts || !meas || !beat || !grid || !off)
        return E_POINTER;
    if (!ts->bBeat || !ts->bBeatsPerMeasure || !ts->wGridsPerBeat)
        return E_INVALIDARG;
    MUSIC_TIME bl = DMUS_PPQ * 4 / ts->bBeat, gl = bl / ts->wGridsPerBeat ? bl / ts->wGridsPerBeat : 1;
    MUSIC_TIME ml = bl * ts->bBeatsPerMeasure, r = mt - ts->mtTime;
    if (r < 0)
        r = 0;
    *meas = (WORD)(r / ml);
    r %= ml;
    *beat = (BYTE)(r / bl);
    r %= bl;
    *grid = (BYTE)(r / gl);
    *off = (short)(r % gl);
    return S_OK;
}
static HRESULT WINAPI p_rhythm2time(IDirectMusicPerformance8 *t, WORD meas, BYTE beat, BYTE grid, short off,
                                    DMUS_TIMESIGNATURE *ts, MUSIC_TIME *mt)
{
    if (!ts || !mt)
        return E_POINTER;
    if (!ts->bBeat || !ts->bBeatsPerMeasure || !ts->wGridsPerBeat)
        return E_INVALIDARG;
    MUSIC_TIME bl = DMUS_PPQ * 4 / ts->bBeat, gl = bl / ts->wGridsPerBeat ? bl / ts->wGridsPerBeat : 1;
    *mt = ts->mtTime + meas * bl * ts->bBeatsPerMeasure + beat * bl + grid * gl + off;
    return S_OK;
}

/* ------------------------------------------------------------ DirectX 8 */

static struct apath *path_new(struct perf *p, DWORD pchs);

static HRESULT WINAPI p_stdpath(IDirectMusicPerformance8 *t, DWORD type, DWORD pchs, BOOL act,
                                IDirectMusicAudioPath **out);
static HRESULT WINAPI p_setdefpath(IDirectMusicPerformance8 *t, IDirectMusicAudioPath *a);

static IDirectSound *make_dsound(HWND hwnd)
{
    HMODULE m = LoadLibraryA("DSOUND.DLL");
    if (!m)
        return NULL;
    HRESULT(WINAPI * create)(LPCGUID, IDirectSound **, IUnknown *) =
        (HRESULT(WINAPI *)(LPCGUID, IDirectSound **, IUnknown *))(void *)GetProcAddress(m, "DirectSoundCreate");
    IDirectSound *ds = NULL;
    if (create && SUCCEEDED(create(NULL, &ds, NULL))) {
        if (!hwnd) {                    /* USER32 only if the program has it */
            HMODULE u = GetModuleHandleA("USER32.DLL");
            HWND(WINAPI * desk)(void) = u ? (HWND(WINAPI *)(void))(void *)GetProcAddress(u, "GetDesktopWindow") : NULL;
            hwnd = desk ? desk() : NULL;
        }
        IDirectSound_SetCooperativeLevel(ds, hwnd, DSSCL_PRIORITY);
    }
    return ds;
}

static HRESULT WINAPI p_initaudio(IDirectMusicPerformance8 *t, IDirectMusic **pdm, IDirectSound **pds, HWND hwnd,
                                  DWORD type, DWORD pchs, DWORD flags, DMUS_AUDIOPARAMS *ap)
{
    struct perf *p = pf(t);
    if (p->inited)
        return DMUS_E_ALREADY_INITED;
    if (ap) {
        u32 n = ap->dwSize && ap->dwSize < sizeof p->aparams ? ap->dwSize : sizeof p->aparams;
        memcpy(&p->aparams, ap, n);
    }
    /* asked for a DirectSound and given none: ours, which the caller
     * gets a reference to */
    IDirectSound *ds = pds ? *pds : NULL;
    int made = 0;
    if (pds && !ds) {
        ds = make_dsound(hwnd);
        made = ds != NULL;
    }
    EnterCriticalSection(&p->cs);
    HRESULT hr = start(p, pdm, ds, hwnd);
    LeaveCriticalSection(&p->cs);
    if (made) {
        if (SUCCEEDED(hr))
            *pds = ds;
        else
            IDirectSound_Release(ds);
    }
    if (FAILED(hr))
        return hr;
    if (type) {
        IDirectMusicAudioPath *a;
        hr = p_stdpath(t, type, pchs ? pchs : 16, TRUE, &a);
        if (FAILED(hr))
            return hr;
        p_setdefpath(t, a);
        IDirectMusicAudioPath_Release(a);
    }
    return S_OK;
}

static HRESULT WINAPI p_playex(IDirectMusicPerformance8 *t, IUnknown *src, WCHAR *name, IUnknown *tr, DWORD flags,
                               __int64 when, IDirectMusicSegmentState **out, IUnknown *from, IUnknown *path)
{
    struct perf *p = pf(t);
    IDirectMusicSegment *s;
    if (!src)
        return E_POINTER;
    if (FAILED(IUnknown_QueryInterface(src, &IID_IDirectMusicSegment, (void **)&s)))
        return E_INVALIDARG;
    struct apath *a = path && path->lpVtbl == (void *)&path_vt ? (struct apath *)path : NULL;
    if (!a && !(flags & DMUS_SEGF_USE_AUDIOPATH))
        a = p->defpath;
    HRESULT hr = play(p, s, flags, when, a, from, out);
    IDirectMusicSegment_Release(s);
    return hr;
}

static HRESULT WINAPI p_stopex(IDirectMusicPerformance8 *t, IUnknown *obj, __int64 when, DWORD flags)
{
    struct perf *p = pf(t);
    MUSIC_TIME mt = 0;
    if (when) {
        EnterCriticalSection(&p->cs);
        mt = (flags & DMUS_SEGF_REFTIME) && p->ntm ? rt2mt(p, when) : (MUSIC_TIME)when;
        LeaveCriticalSection(&p->cs);
    }
    if (!obj)
        return stop(p, NULL, NULL, mt, flags);
    IDirectMusicSegment *s;
    IDirectMusicSegmentState *ss;
    if (SUCCEEDED(IUnknown_QueryInterface(obj, &IID_IDirectMusicSegmentState, (void **)&ss))) {
        HRESULT hr = stop(p, NULL, ss, mt, flags);
        IDirectMusicSegmentState_Release(ss);
        return hr;
    }
    if (SUCCEEDED(IUnknown_QueryInterface(obj, &IID_IDirectMusicSegment, (void **)&s))) {
        HRESULT hr = seg_from(s) ? stop(p, seg_from(s), NULL, mt, flags) : S_OK;
        IDirectMusicSegment_Release(s);
        return hr;
    }
    if (obj->lpVtbl == (void *)&path_vt) {
        struct apath *a = (struct apath *)obj;
        EnterCriticalSection(&p->cs);
        for (struct segstate *o = p->states; o; o = o->next)
            if (o->path == a || (!o->path && a == p->defpath))
                stop(p, NULL, (IDirectMusicSegmentState *)&o->iface, mt, flags);
        LeaveCriticalSection(&p->cs);
        return S_OK;
    }
    return E_INVALIDARG;
}

static HRESULT WINAPI p_clone(IDirectMusicPerformance8 *t, DMUS_PMSG *src, DMUS_PMSG **out)
{
    struct perf *p = pf(t);
    if (!src || !out)
        return E_POINTER;
    DMUS_PMSG *m = pm_alloc(src->dwSize);
    if (!m)
        return E_OUTOFMEMORY;
    memcpy(m, src, src->dwSize);
    pm_of(m)->ss = pm_of(src)->ss;
    pm_of(m)->tagged = pm_of(src)->tagged;
    if (m->pTool && !ours_tool(p, m->pTool))
        IDirectMusicTool_AddRef(m->pTool);
    if (m->pGraph && m->pGraph != &p->graph)
        IDirectMusicGraph_AddRef(m->pGraph);
    if (m->punkUser)
        IUnknown_AddRef(m->punkUser);
    *out = m;
    return S_OK;
}

static HRESULT WINAPI p_mkpath(IDirectMusicPerformance8 *t, IUnknown *cfg, BOOL act, IDirectMusicAudioPath **out)
{
    /* audiopath configurations are not read yet: a standard stereo path */
    return p_stdpath(t, DMUS_APATH_DYNAMIC_STEREO, 64, act, out);
}

static HRESULT WINAPI p_stdpath(IDirectMusicPerformance8 *t, DWORD type, DWORD pchs, BOOL act,
                                IDirectMusicAudioPath **out)
{
    struct perf *p = pf(t);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!p->inited)
        return DMUS_E_NOT_INIT;
    if (type != DMUS_APATH_SHARED_STEREOPLUSREVERB && type != DMUS_APATH_DYNAMIC_3D &&
        type != DMUS_APATH_DYNAMIC_MONO && type != DMUS_APATH_DYNAMIC_STEREO)
        return E_INVALIDARG;
    if (!pchs)
        pchs = 1;
    EnterCriticalSection(&p->cs);
    u32 blocks = (pchs + 15) / 16, base = (p->next_pch + 15) & ~15u;
    DWORD have = 0;
    if (p->defport)
        IDirectMusicPort_GetNumChannelGroups(p->defport, &have);
    HRESULT hr = default_port(p, have + blocks);
    struct apath *a = NULL;
    if (SUCCEEDED(hr)) {
        int i = port_index(p, p->defport);
        DWORD groups = i >= 0 ? p->ports[i].groups : 1;
        for (u32 b = 0; b < blocks; b++)
            for (u32 c = 0; c < 16; c++)
                assign(p, base + b * 16 + c, p->defport, (have + b) % groups + 1, c);
        p->next_pch = base + blocks * 16;
        a = path_new(p, pchs);
        if (!a)
            hr = E_OUTOFMEMORY;
        else {
            a->base = base;
            a->active = (u8)(act != FALSE);
        }
    }
    LeaveCriticalSection(&p->cs);
    if (a)
        *out = &a->iface;
    return hr;
}

static HRESULT WINAPI p_setdefpath(IDirectMusicPerformance8 *t, IDirectMusicAudioPath *ap)
{
    struct perf *p = pf(t);
    struct apath *a = ap && ap->lpVtbl == &path_vt ? (struct apath *)ap : NULL;
    if (ap && (!a || a->p != p))
        return E_INVALIDARG;
    EnterCriticalSection(&p->cs);
    if (a)
        IDirectMusicAudioPath_AddRef(ap);
    struct apath *old = p->defpath;
    p->defpath = a;
    apply_volume(p);
    LeaveCriticalSection(&p->cs);
    if (old)
        IDirectMusicAudioPath_Release(&old->iface);
    return S_OK;
}
static HRESULT WINAPI p_getdefpath(IDirectMusicPerformance8 *t, IDirectMusicAudioPath **out)
{
    struct perf *p = pf(t);
    if (!out)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    *out = p->defpath ? &p->defpath->iface : NULL;
    if (*out)
        IDirectMusicAudioPath_AddRef(*out);
    LeaveCriticalSection(&p->cs);
    return *out ? S_OK : DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI p_getparamex(IDirectMusicPerformance8 *t, REFGUID g, DWORD tid, DWORD groups, DWORD i,
                                   MUSIC_TIME mt, MUSIC_TIME *next, void *v)
{
    return p_getparam(t, g, groups, i, mt, next, v);
}

static const IDirectMusicPerformance8Vtbl perf_vt = {
    p_qi, p_addref, p_release, p_init, p_play, p_stop, p_getss, p_setprep, p_getprep, p_setbump, p_getbump,
    p_send, p_m2r, p_r2m, p_isplaying, p_gettime, p_alloc, p_free, p_getgraph, p_setgraph, p_sethandle,
    p_getnote, p_addnote, p_remnote, p_addport, p_remport, p_assignblock, p_assign, p_pchinfo, p_download,
    p_invalidate, p_getparam, p_setparam, p_getglobal, p_setglobal, p_getlatency, p_getqueue, p_adjust,
    p_closedown, p_resolved, p_midi2music, p_music2midi, p_time2rhythm, p_rhythm2time, p_initaudio, p_playex,
    p_stopex, p_clone, p_mkpath, p_stdpath, p_setdefpath, p_getdefpath, p_getparamex,
};

/* ------------------------------------------------------------ the graph and output tool faces */

static HRESULT WINAPI pg_qi(IDirectMusicGraph *t, REFIID r, void **o) { return p_qi(&pf_graph(t)->iface, r, o); }
static ULONG WINAPI pg_addref(IDirectMusicGraph *t) { return p_addref(&pf_graph(t)->iface); }
static ULONG WINAPI pg_release(IDirectMusicGraph *t) { return p_release(&pf_graph(t)->iface); }
static HRESULT WINAPI pg_stamp(IDirectMusicGraph *t, DMUS_PMSG *m)
{
    struct perf *p = pf_graph(t);
    if (!m)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    HRESULT hr = stamp(p, m);
    LeaveCriticalSection(&p->cs);
    return hr;
}
static HRESULT ugraph(struct perf *p)
{
    return p->ugraph ? S_OK : graph_create(&IID_IDirectMusicGraph, (void **)&p->ugraph);
}
static HRESULT WINAPI pg_insert(IDirectMusicGraph *t, IDirectMusicTool *tool, DWORD *pch, DWORD n, LONG at)
{
    struct perf *p = pf_graph(t);
    HRESULT hr = ugraph(p);
    return FAILED(hr) ? hr : IDirectMusicGraph_InsertTool(p->ugraph, tool, pch, n, at);
}
static HRESULT WINAPI pg_get(IDirectMusicGraph *t, DWORD i, IDirectMusicTool **o)
{
    struct perf *p = pf_graph(t);
    if (!p->ugraph) {
        if (o)
            *o = NULL;
        return DMUS_E_NOT_FOUND;
    }
    return IDirectMusicGraph_GetTool(p->ugraph, i, o);
}
static HRESULT WINAPI pg_remove(IDirectMusicGraph *t, IDirectMusicTool *tool)
{
    struct perf *p = pf_graph(t);
    return p->ugraph ? IDirectMusicGraph_RemoveTool(p->ugraph, tool) : DMUS_E_NOT_FOUND;
}
static const IDirectMusicGraphVtbl pgraph_vt = { pg_qi, pg_addref, pg_release, pg_stamp, pg_insert, pg_get, pg_remove };

static HRESULT WINAPI pt_qi(IDirectMusicTool *t, REFIID r, void **o) { return p_qi(&pf_tool(t)->iface, r, o); }
static ULONG WINAPI pt_addref(IDirectMusicTool *t) { return p_addref(&pf_tool(t)->iface); }
static ULONG WINAPI pt_release(IDirectMusicTool *t) { return p_release(&pf_tool(t)->iface); }
static HRESULT WINAPI pt_init(IDirectMusicTool *t, IDirectMusicGraph *g) { return S_OK; }
static HRESULT WINAPI pt_type(IDirectMusicTool *t, DWORD *d)
{
    if (!d)
        return E_POINTER;
    *d = DMUS_PMSGF_TOOL_QUEUE;
    return S_OK;
}
static HRESULT WINAPI pt_ntypes(IDirectMusicTool *t, DWORD *n)
{
    if (!n)
        return E_POINTER;
    *n = 0;
    return S_OK;
}
static HRESULT WINAPI pt_types(IDirectMusicTool *t, DWORD **a, DWORD n) { return E_NOTIMPL; }
static HRESULT WINAPI pt_process(IDirectMusicTool *t, IDirectMusicPerformance *perf, DMUS_PMSG *m)
{
    struct perf *p = pf_tool(t);
    if (!m)
        return E_POINTER;
    EnterCriticalSection(&p->cs);
    HRESULT hr = out_process(p, m);
    for (u32 i = 0; i < p->nports; i++)
        port_flush(&p->ports[i]);
    LeaveCriticalSection(&p->cs);
    return hr;
}
static HRESULT WINAPI pt_flush(IDirectMusicTool *t, IDirectMusicPerformance *perf, DMUS_PMSG *m, REFERENCE_TIME rt)
{
    return DMUS_S_FREE;
}
static const IDirectMusicToolVtbl ptool_vt = {
    pt_qi, pt_addref, pt_release, pt_init, pt_type, pt_ntypes, pt_types, pt_process, pt_flush,
};

HRESULT perf_create(REFIID r, void **out)
{
    struct perf *p = dm_alloc(sizeof *p);
    if (!p)
        return E_OUTOFMEMORY;
    p->iface.lpVtbl = (IDirectMusicPerformance8Vtbl *)&perf_vt;
    p->graph.lpVtbl = (IDirectMusicGraphVtbl *)&pgraph_vt;
    p->tool.lpVtbl = (IDirectMusicToolVtbl *)&ptool_vt;
    p->ref = 1;
    p->master_tempo = 1.0f;
    p->prepare_ms = 1000;
    p->bumper_ms = 50;
    p->applied_vol = 0x7FFFFFFF;
    InitializeCriticalSection(&p->cs);
    dm_obj_add();
    HRESULT hr = p_qi(&p->iface, r, out);
    p_release(&p->iface);
    return hr;
}

/* ============================================================ audiopaths */

static struct apath *ap_(IDirectMusicAudioPath *t) { return (struct apath *)t; }
static HRESULT WINAPI a_qi(IDirectMusicAudioPath *t, REFIID r, void **o)
{
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicAudioPath)) {
        *o = t;
        InterlockedIncrement(&ap_(t)->ref);
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI a_addref(IDirectMusicAudioPath *t) { return (ULONG)InterlockedIncrement(&ap_(t)->ref); }
static ULONG WINAPI a_release(IDirectMusicAudioPath *t)
{
    struct apath *a = ap_(t);
    LONG r = InterlockedDecrement(&a->ref);
    if (!r) {
        struct perf *p = a->p;
        if (p) {
            EnterCriticalSection(&p->cs);
            for (struct apath **pp = &p->paths; *pp; pp = &(*pp)->next)
                if (*pp == a) {
                    *pp = a->next;
                    break;
                }
            for (struct segstate *s = p->states; s; s = s->next)
                if (s->path == a)
                    s->path = NULL;
            LeaveCriticalSection(&p->cs);
        }
        dm_free(a);
        dm_obj_del();
    }
    return (ULONG)r;
}
static HRESULT WINAPI a_object(IDirectMusicAudioPath *t, DWORD pch, DWORD stage, DWORD buf, REFGUID g, DWORD i,
                               REFIID r, void **o)
{
    struct apath *a = ap_(t);
    struct perf *p = a->p;
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (!p)
        return DMUS_E_NOT_FOUND;
    switch (stage) {
    case DMUS_PATH_AUDIOPATH:
        return a_qi(t, r, o);
    case DMUS_PATH_PERFORMANCE:
        return p_qi(&p->iface, r, o);
    case DMUS_PATH_PERFORMANCE_GRAPH:
    case DMUS_PATH_AUDIOPATH_GRAPH: {
        EnterCriticalSection(&p->cs);
        HRESULT hr = ugraph(p);
        if (SUCCEEDED(hr))
            hr = IDirectMusicGraph_QueryInterface(p->ugraph, r, o);
        LeaveCriticalSection(&p->cs);
        return hr;
    }
    case DMUS_PATH_PORT: {
        EnterCriticalSection(&p->cs);
        struct pmap *m = pch == DMUS_PCHANNEL_ALL ? NULL : pmap(p, a->base + pch);
        IDirectMusicPort *pt = m ? p->ports[m->port].port : p->defport ? p->defport : p->nports ? p->ports[0].port : NULL;
        HRESULT hr = pt ? IDirectMusicPort_QueryInterface(pt, r, o) : DMUS_E_NOT_FOUND;
        LeaveCriticalSection(&p->cs);
        return hr;
    }
    }
    return DMUS_E_NOT_FOUND;
}
static HRESULT WINAPI a_activate(IDirectMusicAudioPath *t, BOOL on)
{
    struct apath *a = ap_(t);
    if (a->active == (on != FALSE))
        return S_FALSE;
    a->active = (u8)(on != FALSE);
    return S_OK;
}
static HRESULT WINAPI a_volume(IDirectMusicAudioPath *t, LONG v, DWORD ms)
{
    struct apath *a = ap_(t);
    struct perf *p = a->p;
    if (v < DMUS_VOLUME_MIN || v > 0)
        return E_INVALIDARG;
    if (!p)
        return DMUS_E_NOT_INIT;
    EnterCriticalSection(&p->cs);
    if (ms) {
        a->vol_from = a->vol;
        a->vol_to = v;
        a->ramp_at = now(p);
        a->ramp_len = (REFERENCE_TIME)ms * 10000;
        a->ramping = 1;
    } else {
        a->vol = v;
        a->ramping = 0;
        apply_volume(p);
    }
    LeaveCriticalSection(&p->cs);
    return S_OK;
}
static HRESULT WINAPI a_convert(IDirectMusicAudioPath *t, DWORD in, DWORD *out)
{
    struct apath *a = ap_(t);
    if (!out)
        return E_POINTER;
    *out = in < a->count ? a->base + in : in;
    return S_OK;
}
/* (void *): older mingw-w64 headers declare the index of the audiopath's
   GetObjectInPath as a WORD, newer ones (and the SDK) as a DWORD. */
static const IDirectMusicAudioPathVtbl path_vt = { a_qi, a_addref, a_release, (void *)a_object, a_activate, a_volume, a_convert };

static struct apath *path_new(struct perf *p, DWORD pchs)
{
    struct apath *a = dm_alloc(sizeof *a);
    if (!a)
        return NULL;
    a->iface.lpVtbl = (IDirectMusicAudioPathVtbl *)&path_vt;
    a->ref = 1;
    a->p = p;
    a->count = pchs;
    a->next = p->paths;
    p->paths = a;
    dm_obj_add();
    return a;
}

/* ============================================================ the DLL */

const struct dm_class dm_classes[] = {
    { &CLSID_DirectMusicPerformance, perf_create },
    { &CLSID_DirectMusicSegment, seg_create },
    { &CLSID_DirectMusicGraph, graph_create },
    { &CLSID_DirectMusicSeqTrack, seqtrack_create },
    { &CLSID_DirectMusicTempoTrack, tempotrack_create },
    { &CLSID_DirectMusicTimeSigTrack, timesigtrack_create },
    { &CLSID_DirectMusicSysExTrack, sysextrack_create },
};
const unsigned dm_nclasses = sizeof dm_classes / sizeof dm_classes[0];

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
