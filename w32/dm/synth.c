/* DMSYNTH.DLL: the software synthesizer (CLSID_DirectMusicSynth,
 * IDirectMusicSynth8 and IKsControl) and its sink on DirectSound
 * (CLSID_DirectMusicSynthSink, IDirectMusicSynthSink), as the DirectX
 * DDK describes the pair: the synth takes timed MIDI through PlayBuffer
 * and downloads, and renders when the sink asks; the sink owns the
 * DirectSound buffer, the thread that keeps it filled and the mapping
 * between sample positions and reference time. The engine is in
 * syneng.c. See docs/directx/dmusic.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define INITGUID
#include "synth.h"
#include <dsound.h>

/* ============================================================ synth */

struct ev {
    struct ev *next;
    LONGLONG at;                        /* sample time */
    u32 group, n;
    u8 *big;                            /* system exclusive: its own memory */
    u8 m[4];
};

struct synth {
    IDirectMusicSynth8 iface;
    IKsControl ks;
    LONG ref;
    CRITICAL_SECTION cs;
    struct syn eng;
    u8 open, active;
    DMUS_PORTPARAMS8 params;
    IDirectMusicSynthSink *sink;
    IReferenceClock *master;
    struct ev *events, *spare;
    LONGLONG next;                      /* the next sample to render */
    LONG volume;                        /* 1/100 dB, GUID_DMUS_PROP_Volume */
    DWORD effects;
    /* statistics */
    u64 cpu_ticks, audio_frames;
    u32 peak;
};

static struct synth *syn_of(IDirectMusicSynth8 *t) { return (struct synth *)t; }
static struct synth *syn_ks(IKsControl *t) { return (struct synth *)((u8 *)t - offsetof(struct synth, ks)); }

static HRESULT WINAPI s_qi(IDirectMusicSynth8 *t, REFIID r, void **o)
{
    struct synth *s = syn_of(t);
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicSynth) || same_guid(r, &IID_IDirectMusicSynth8))
        *o = &s->iface;
    else if (same_guid(r, &IID_IKsControl))
        *o = &s->ks;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&s->ref);
    return S_OK;
}
static ULONG WINAPI s_addref(IDirectMusicSynth8 *t) { return (ULONG)InterlockedIncrement(&syn_of(t)->ref); }

static void ev_free_all(struct synth *s)
{
    struct ev *e = s->events;
    while (e) {
        struct ev *n = e->next;
        dm_free(e->big);
        e->big = NULL;
        e->next = s->spare;
        s->spare = e;
        e = n;
    }
    s->events = NULL;
}

static HRESULT WINAPI s_close(IDirectMusicSynth8 *t);

static ULONG WINAPI s_release(IDirectMusicSynth8 *t)
{
    struct synth *s = syn_of(t);
    LONG r = InterlockedDecrement(&s->ref);
    if (!r) {
        if (s->open)
            s_close(t);
        if (s->sink)
            IDirectMusicSynthSink_Release(s->sink);
        if (s->master)
            IReferenceClock_Release(s->master);
        ev_free_all(s);
        while (s->spare) {
            struct ev *n = s->spare->next;
            dm_free(s->spare);
            s->spare = n;
        }
        DeleteCriticalSection(&s->cs);
        dm_free(s);
        dm_obj_del();
    }
    return (ULONG)r;
}

static void apply_volume(struct synth *s)
{
    /* the port volume (DMUS_VOLUME_MIN .. MAX, 1/100 dB) on top of what
     * the GM master volume set */
    s32 cb = -s->volume / 10;
    s->eng.master = cb < -200 ? -200 : cb > 960 ? 960 : cb;
}

static HRESULT WINAPI s_open(IDirectMusicSynth8 *t, LPDMUS_PORTPARAMS p)
{
    struct synth *s = syn_of(t);
    if (s->open)
        return DMUS_E_ALREADYOPEN;
    DMUS_PORTPARAMS8 q;
    memset(&q, 0, sizeof q);
    q.dwSize = sizeof q;
    q.dwVoices = 32;
    q.dwChannelGroups = 1;
    q.dwAudioChannels = 2;
    q.dwSampleRate = 22050;
    q.dwEffectFlags = DMUS_EFFECT_REVERB;
    int changed = 0;
    if (p) {
        if (p->dwSize < sizeof(DMUS_PORTPARAMS7))
            return E_INVALIDARG;
        DWORD v = p->dwValidParams;
        if (v & DMUS_PORTPARAMS_VOICES)
            q.dwVoices = p->dwVoices;
        if (v & DMUS_PORTPARAMS_CHANNELGROUPS)
            q.dwChannelGroups = p->dwChannelGroups;
        if (v & DMUS_PORTPARAMS_AUDIOCHANNELS)
            q.dwAudioChannels = p->dwAudioChannels;
        if (v & DMUS_PORTPARAMS_SAMPLERATE)
            q.dwSampleRate = p->dwSampleRate;
        if (v & DMUS_PORTPARAMS_EFFECTS)
            q.dwEffectFlags = p->dwEffectFlags;
        if (v & DMUS_PORTPARAMS_SHARE)
            q.fShare = p->fShare;
        if (p->dwSize >= sizeof(DMUS_PORTPARAMS8) && (v & DMUS_PORTPARAMS_FEATURES))
            q.dwFeatures = p->dwFeatures;
        if (!q.dwVoices) { q.dwVoices = 1; changed = 1; }
        if (q.dwVoices > SYN_MAX_VOICES) { q.dwVoices = SYN_MAX_VOICES; changed = 1; }
        if (!q.dwChannelGroups) { q.dwChannelGroups = 1; changed = 1; }
        if (q.dwChannelGroups > SYN_MAX_GROUPS) { q.dwChannelGroups = SYN_MAX_GROUPS; changed = 1; }
        if (q.dwAudioChannels < 1 || q.dwAudioChannels > 2) { q.dwAudioChannels = 2; changed = 1; }
        if (q.dwSampleRate < 8000 || q.dwSampleRate > 48000) { q.dwSampleRate = 22050; changed = 1; }
        if (q.dwEffectFlags & ~DMUS_EFFECT_REVERB) { q.dwEffectFlags &= DMUS_EFFECT_REVERB; changed = 1; }
        /* tell the caller what it got */
        p->dwValidParams |= DMUS_PORTPARAMS_VOICES | DMUS_PORTPARAMS_CHANNELGROUPS |
                            DMUS_PORTPARAMS_AUDIOCHANNELS | DMUS_PORTPARAMS_SAMPLERATE | DMUS_PORTPARAMS_EFFECTS;
        p->dwVoices = q.dwVoices;
        p->dwChannelGroups = q.dwChannelGroups;
        p->dwAudioChannels = q.dwAudioChannels;
        p->dwSampleRate = q.dwSampleRate;
        p->dwEffectFlags = q.dwEffectFlags;
    }
    EnterCriticalSection(&s->cs);
    int ok = syn_init(&s->eng, q.dwSampleRate, q.dwAudioChannels, q.dwChannelGroups, q.dwVoices);
    if (ok) {
        s->params = q;
        s->open = 1;
        s->next = 0;
        apply_volume(s);
    } else
        syn_done(&s->eng);
    LeaveCriticalSection(&s->cs);
    if (!ok)
        return E_OUTOFMEMORY;
    return changed ? S_FALSE : S_OK;
}

static HRESULT WINAPI s_close(IDirectMusicSynth8 *t)
{
    struct synth *s = syn_of(t);
    if (!s->open)
        return DMUS_E_ALREADYCLOSED;
    if (s->active && s->sink)
        IDirectMusicSynthSink_Activate(s->sink, FALSE);
    s->active = 0;
    EnterCriticalSection(&s->cs);
    ev_free_all(s);
    syn_done(&s->eng);
    s->open = 0;
    LeaveCriticalSection(&s->cs);
    return S_OK;
}

static HRESULT WINAPI s_groups(IDirectMusicSynth8 *t, DWORD n)
{
    struct synth *s = syn_of(t);
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    if (!n)
        return E_INVALIDARG;
    EnterCriticalSection(&s->cs);
    syn_groups(&s->eng, n);
    s->params.dwChannelGroups = s->eng.ngroups;
    LeaveCriticalSection(&s->cs);
    return n > SYN_MAX_GROUPS ? S_FALSE : S_OK;
}

static HRESULT WINAPI s_download(IDirectMusicSynth8 *t, LPHANDLE h, LPVOID data, LPBOOL free)
{
    struct synth *s = syn_of(t);
    if (!h || !data || !free)
        return E_POINTER;
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    EnterCriticalSection(&s->cs);
    HRESULT hr = syn_download(&s->eng, data, h);
    LeaveCriticalSection(&s->cs);
    *free = TRUE;                       /* we keep copies */
    return hr;
}

static HRESULT WINAPI s_unload(IDirectMusicSynth8 *t, HANDLE h, HRESULT (CALLBACK *done)(HANDLE, HANDLE), HANDLE user)
{
    struct synth *s = syn_of(t);
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    EnterCriticalSection(&s->cs);
    HRESULT hr = syn_unload(&s->eng, h);
    LeaveCriticalSection(&s->cs);
    (void)done;                         /* the buffers were ours to copy: nothing to give back */
    (void)user;
    return hr;
}

static struct ev *ev_new(struct synth *s)
{
    struct ev *e = s->spare;
    if (e) {
        s->spare = e->next;
        return e;
    }
    return dm_alloc(sizeof *e);
}

static HRESULT WINAPI s_play(IDirectMusicSynth8 *t, REFERENCE_TIME rt, LPBYTE buf, DWORD cb)
{
    struct synth *s = syn_of(t);
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    if (!buf && cb)
        return E_POINTER;
    /* times to samples first, without our lock (the sink takes its own) */
    u32 pos = 0, n = 0;
    struct ev *list = NULL, **tail = &list;
    while (pos + sizeof(DMUS_EVENTHEADER) <= cb) {
        const DMUS_EVENTHEADER *h = (const DMUS_EVENTHEADER *)(buf + pos);
        u32 len = h->cbEvent, next = pos + DMUS_EVENT_SIZE(len);
        if (next > cb || !len)
            break;
        const u8 *d = buf + pos + sizeof *h;
        EnterCriticalSection(&s->cs);
        struct ev *e = ev_new(s);
        LeaveCriticalSection(&s->cs);
        if (!e)
            break;
        memset(e, 0, sizeof *e);
        LONGLONG at = 0;
        if (s->sink)
            IDirectMusicSynthSink_RefTimeToSample(s->sink, rt + h->rtDelta, &at);
        e->at = at;
        e->group = h->dwChannelGroup;
        if (len <= 4 && d[0] != 0xF0) {
            memcpy(e->m, d, len);
            e->n = len;
        } else {
            e->big = dm_alloc(len);
            if (e->big)
                memcpy(e->big, d, len);
            e->n = e->big ? len : 0;
        }
        *tail = e;
        tail = &e->next;
        pos = next;
        n++;
    }
    /* into our queue, sorted by time, after equal times (order kept) */
    EnterCriticalSection(&s->cs);
    while (list) {
        struct ev *e = list;
        list = e->next;
        struct ev **p = &s->events;
        while (*p && (*p)->at <= e->at)
            p = &(*p)->next;
        e->next = *p;
        *p = e;
    }
    LeaveCriticalSection(&s->cs);
    return S_OK;
}

static HRESULT WINAPI s_stats(IDirectMusicSynth8 *t, LPDMUS_SYNTHSTATS st)
{
    struct synth *s = syn_of(t);
    if (!st)
        return E_POINTER;
    if (st->dwSize != sizeof(DMUS_SYNTHSTATS) && st->dwSize != sizeof(DMUS_SYNTHSTATS8))
        return E_INVALIDARG;
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    EnterCriticalSection(&s->cs);
    st->dwValidStats = DMUS_SYNTHSTATS_VOICES | DMUS_SYNTHSTATS_TOTAL_CPU | DMUS_SYNTHSTATS_CPU_PER_VOICE |
                       DMUS_SYNTHSTATS_LOST_NOTES | DMUS_SYNTHSTATS_FREE_MEMORY | DMUS_SYNTHSTATS_PEAK_VOLUME;
    st->dwVoices = s->eng.voices_on;
    /* CPU time per audio time, in tenths of a per cent, since the last call */
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    u64 audio_ticks = s->audio_frames * (u64)f.QuadPart / s->eng.rate;
    st->dwTotalCPU = audio_ticks ? (DWORD)(s->cpu_ticks * 1000 / audio_ticks) : 0;
    st->dwCPUPerVoice = st->dwVoices ? st->dwTotalCPU / st->dwVoices : 0;
    st->dwLostNotes = s->eng.lost;
    st->dwFreeMemory = 16u << 20;
    st->lPeakVolume = 0;
    if (st->dwSize == sizeof(DMUS_SYNTHSTATS8))
        ((DMUS_SYNTHSTATS8 *)st)->dwSynthMemUse = 0;
    s->cpu_ticks = s->audio_frames = 0;
    s->eng.lost = 0;
    LeaveCriticalSection(&s->cs);
    return S_OK;
}

static const WCHAR synth_name[] = L"win98rw Software Synth";

static HRESULT WINAPI s_caps(IDirectMusicSynth8 *t, LPDMUS_PORTCAPS c)
{
    if (!c)
        return E_POINTER;
    if (c->dwSize != sizeof *c)
        return E_INVALIDARG;
    c->dwFlags = DMUS_PC_DLS | DMUS_PC_DLS2 | DMUS_PC_SOFTWARESYNTH | DMUS_PC_DIRECTSOUND |
                 DMUS_PC_GMINHARDWARE | DMUS_PC_SHAREABLE | DMUS_PC_AUDIOPATH | DMUS_PC_WAVE;
    c->guidPort = CLSID_DirectMusicSynth;
    c->dwClass = DMUS_PC_OUTPUTCLASS;
    c->dwType = DMUS_PORT_USER_MODE_SYNTH;
    c->dwMemorySize = DMUS_PC_SYSTEMMEMORY;
    c->dwMaxChannelGroups = SYN_MAX_GROUPS;
    c->dwMaxVoices = SYN_MAX_VOICES;
    c->dwMaxAudioChannels = 2;
    c->dwEffectFlags = 0;
    wcopy(c->wszDescription, synth_name, DMUS_MAX_DESCRIPTION);
    return S_OK;
}

static HRESULT WINAPI s_setclock(IDirectMusicSynth8 *t, IReferenceClock *c)
{
    struct synth *s = syn_of(t);
    if (!c)
        return E_POINTER;
    IReferenceClock_AddRef(c);
    if (s->master)
        IReferenceClock_Release(s->master);
    s->master = c;
    if (s->sink)
        IDirectMusicSynthSink_SetMasterClock(s->sink, c);
    return S_OK;
}

static HRESULT WINAPI s_latclock(IDirectMusicSynth8 *t, IReferenceClock **c)
{
    struct synth *s = syn_of(t);
    if (!c)
        return E_POINTER;
    *c = NULL;
    if (!s->sink)
        return DMUS_E_NOSYNTHSINK;
    return IDirectMusicSynthSink_GetLatencyClock(s->sink, c);
}

static HRESULT WINAPI s_activate(IDirectMusicSynth8 *t, BOOL on)
{
    struct synth *s = syn_of(t);
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    if (!s->sink)
        return DMUS_E_NOSYNTHSINK;
    if (!on == !s->active)
        return S_FALSE;
    if (on && !s->master)
        return DMUS_E_NO_MASTER_CLOCK;
    HRESULT hr = IDirectMusicSynthSink_Activate(s->sink, on);
    if (SUCCEEDED(hr))
        s->active = (u8)!!on;
    return hr;
}

static HRESULT WINAPI s_setsink(IDirectMusicSynth8 *t, IDirectMusicSynthSink *k)
{
    struct synth *s = syn_of(t);
    if (s->active)
        return DMUS_E_SYNTHACTIVE;
    if (k)
        IDirectMusicSynthSink_AddRef(k);
    if (s->sink)
        IDirectMusicSynthSink_Release(s->sink);
    s->sink = k;
    if (!k)
        return S_OK;
    HRESULT hr = IDirectMusicSynthSink_Init(k, (IDirectMusicSynth *)&s->iface);
    if (SUCCEEDED(hr) && s->master)
        IDirectMusicSynthSink_SetMasterClock(k, s->master);
    return hr;
}

static HRESULT WINAPI s_render(IDirectMusicSynth8 *t, short *buf, DWORD frames, LONGLONG pos)
{
    struct synth *s = syn_of(t);
    if (!buf)
        return E_POINTER;
    LARGE_INTEGER t0, t1;
    QueryPerformanceCounter(&t0);
    EnterCriticalSection(&s->cs);
    if (!s->open) {
        LeaveCriticalSection(&s->cs);
        memset(buf, 0, frames * (s->params.dwAudioChannels ? s->params.dwAudioChannels : 2) * 2);
        return DMUS_E_SYNTHNOTCONFIGURED;
    }
    u32 ch = s->eng.chans >= 2 ? 2 : 1;
    LONGLONG end = pos + frames;
    while (pos < end) {
        struct ev *e = s->events;
        LONGLONG upto = e && e->at < end ? (e->at > pos ? e->at : pos) : end;
        if (upto > pos) {
            u32 n = (u32)(upto - pos);
            syn_render(&s->eng, buf, n);
            buf += n * ch;
            pos = upto;
        }
        /* the events due now */
        while ((e = s->events) && e->at <= pos) {
            s->events = e->next;
            syn_midi(&s->eng, e->group, e->big ? e->big : e->m, e->n);
            dm_free(e->big);
            e->big = NULL;
            e->next = s->spare;
            s->spare = e;
        }
    }
    s->next = end;
    QueryPerformanceCounter(&t1);
    s->cpu_ticks += (u64)(t1.QuadPart - t0.QuadPart);
    s->audio_frames += frames;
    LeaveCriticalSection(&s->cs);
    return S_OK;
}

static HRESULT WINAPI s_setprio(IDirectMusicSynth8 *t, DWORD g, DWORD c, DWORD p)
{
    struct synth *s = syn_of(t);
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    if (!g || g > s->eng.ngroups || c > 15)
        return E_INVALIDARG;
    s->eng.ch[(g - 1) * 16 + c].priority = p;
    return S_OK;
}

static HRESULT WINAPI s_getprio(IDirectMusicSynth8 *t, DWORD g, DWORD c, LPDWORD p)
{
    struct synth *s = syn_of(t);
    if (!p)
        return E_POINTER;
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    if (!g || g > s->eng.ngroups || c > 15)
        return E_INVALIDARG;
    *p = s->eng.ch[(g - 1) * 16 + c].priority;
    if (!*p)
        *p = DAUD_STANDARD_VOICE_PRIORITY | (c == 9 ? DAUD_CHAN10_VOICE_PRIORITY_OFFSET : 15 - c - (c > 9));
    return S_OK;
}

static HRESULT WINAPI s_format(IDirectMusicSynth8 *t, LPWAVEFORMATEX f, LPDWORD size)
{
    struct synth *s = syn_of(t);
    if (!size)
        return E_POINTER;
    if (!s->open)
        return DMUS_E_SYNTHNOTCONFIGURED;
    if (!f) {
        *size = sizeof(WAVEFORMATEX);
        return S_OK;
    }
    WAVEFORMATEX w;
    w.wFormatTag = WAVE_FORMAT_PCM;
    w.nChannels = (WORD)s->params.dwAudioChannels;
    w.nSamplesPerSec = s->params.dwSampleRate;
    w.wBitsPerSample = 16;
    w.nBlockAlign = (WORD)(w.nChannels * 2);
    w.nAvgBytesPerSec = w.nSamplesPerSec * w.nBlockAlign;
    w.cbSize = 0;
    u32 n = *size < sizeof w ? *size : sizeof w;
    memcpy(f, &w, n);
    *size = n;
    return S_OK;
}

static HRESULT WINAPI s_append(IDirectMusicSynth8 *t, DWORD *a)
{
    if (!a)
        return E_POINTER;
    *a = 1;                             /* one guard sample after each wave */
    return S_OK;
}

/* DirectX 8 wave voices (streamed waves on the synth): not here yet */
static HRESULT WINAPI s_playvoice(IDirectMusicSynth8 *t, REFERENCE_TIME rt, DWORD id, DWORD g, DWORD c, DWORD dl,
                                  LONG pitch, LONG vol, SAMPLE_TIME st, SAMPLE_TIME ls, SAMPLE_TIME le)
{
    return E_NOTIMPL;
}
static HRESULT WINAPI s_stopvoice(IDirectMusicSynth8 *t, REFERENCE_TIME rt, DWORD id) { return E_NOTIMPL; }
static HRESULT WINAPI s_voicestate(IDirectMusicSynth8 *t, DWORD v[], DWORD n, DMUS_VOICE_STATE st[])
{
    return E_NOTIMPL;
}
static HRESULT WINAPI s_refresh(IDirectMusicSynth8 *t, DWORD dl, DWORD f) { return S_OK; }
static HRESULT WINAPI s_buses(IDirectMusicSynth8 *t, DWORD g, DWORD c, LPDWORD b, DWORD n) { return S_OK; }

static const IDirectMusicSynth8Vtbl synth_vt = {
    s_qi, s_addref, s_release, s_open, s_close, s_groups, s_download, s_unload, s_play, s_stats, s_caps,
    s_setclock, s_latclock, s_activate, s_setsink, s_render, s_setprio, s_getprio, s_format, s_append,
    s_playvoice, s_stopvoice, s_voicestate, s_refresh, s_buses,
};

/* ----------------------------------------------------- IKsControl */

static HRESULT WINAPI ks_qi(IKsControl *t, REFIID r, void **o) { return s_qi(&syn_ks(t)->iface, r, o); }
static ULONG WINAPI ks_addref(IKsControl *t) { return s_addref(&syn_ks(t)->iface); }
static ULONG WINAPI ks_release(IKsControl *t) { return s_release(&syn_ks(t)->iface); }

static HRESULT put_dword(void *data, ULONG n, ULONG *ret, DWORD v)
{
    if (n < sizeof(DWORD))
        return E_INVALIDARG;
    *(DWORD *)data = v;
    if (ret)
        *ret = sizeof(DWORD);
    return S_OK;
}

static HRESULT WINAPI ks_prop(IKsControl *t, PKSPROPERTY p, ULONG plen, LPVOID data, ULONG n, ULONG *ret)
{
    struct synth *s = syn_ks(t);
    if (!p || plen < sizeof *p)
        return E_INVALIDARG;
    if (ret)
        *ret = 0;
    int get = (p->Flags & KSPROPERTY_TYPE_GET) != 0, set = (p->Flags & KSPROPERTY_TYPE_SET) != 0;
    if (p->Flags & KSPROPERTY_TYPE_BASICSUPPORT)
        return DMUS_E_UNKNOWN_PROPERTY;
    const GUID *g = &p->Set;
    if (same_guid(g, &GUID_DMUS_PROP_GM_Hardware) || same_guid(g, &GUID_DMUS_PROP_GS_Hardware) ||
        same_guid(g, &GUID_DMUS_PROP_XG_Hardware) || same_guid(g, &GUID_DMUS_PROP_GS_Capable) ||
        same_guid(g, &GUID_DMUS_PROP_XG_Capable)) {
        if (!get)
            return DMUS_E_SET_UNSUPPORTED;
        return put_dword(data, n, ret, FALSE);
    }
    if (same_guid(g, &GUID_DMUS_PROP_DLS1) || same_guid(g, &GUID_DMUS_PROP_DLS2) ||
        same_guid(g, &GUID_DMUS_PROP_INSTRUMENT2) || same_guid(g, &GUID_DMUS_PROP_SynthSink_DSOUND)) {
        if (!get)
            return DMUS_E_SET_UNSUPPORTED;
        return put_dword(data, n, ret, TRUE);
    }
    if (same_guid(g, &GUID_DMUS_PROP_SynthSink_WAVE)) {
        if (!get)
            return DMUS_E_SET_UNSUPPORTED;
        return put_dword(data, n, ret, FALSE);
    }
    if (same_guid(g, &GUID_DMUS_PROP_Effects)) {
        if (set) {
            if (n < sizeof(DWORD))
                return E_INVALIDARG;
            s->effects = *(DWORD *)data & DMUS_EFFECT_REVERB;
            return S_OK;
        }
        return put_dword(data, n, ret, s->effects);
    }
    if (same_guid(g, &GUID_DMUS_PROP_Volume)) {
        if (set) {
            if (n < sizeof(LONG))
                return E_INVALIDARG;
            LONG v = *(LONG *)data;
            s->volume = v < DMUS_VOLUME_MIN ? DMUS_VOLUME_MIN : v > DMUS_VOLUME_MAX ? DMUS_VOLUME_MAX : v;
            if (s->open)
                apply_volume(s);
            return S_OK;
        }
        return put_dword(data, n, ret, (DWORD)s->volume);
    }
    if (same_guid(g, &GUID_DMUS_PROP_SamplePlaybackRate)) {
        if (!get)
            return DMUS_E_SET_UNSUPPORTED;
        return put_dword(data, n, ret, s->params.dwSampleRate);
    }
    if (same_guid(g, &GUID_DMUS_PROP_MemorySize)) {
        if (!get)
            return DMUS_E_SET_UNSUPPORTED;
        return put_dword(data, n, ret, 16u << 20);
    }
    if (same_guid(g, &GUID_DMUS_PROP_WriteLatency) || same_guid(g, &GUID_DMUS_PROP_WritePeriod)) {
        if (!s->sink)
            return DMUS_E_NOSYNTHSINK;
        IKsControl *k;
        if (IDirectMusicSynthSink_QueryInterface(s->sink, &IID_IKsControl, (void **)&k) != S_OK)
            return DMUS_E_UNKNOWN_PROPERTY;
        HRESULT hr = IKsControl_KsProperty(k, p, plen, data, n, ret);
        IKsControl_Release(k);
        return hr;
    }
    return DMUS_E_UNKNOWN_PROPERTY;
}
static HRESULT WINAPI ks_method(IKsControl *t, PKSMETHOD m, ULONG ml, LPVOID d, ULONG n, ULONG *r) { return DMUS_E_UNKNOWN_PROPERTY; }
static HRESULT WINAPI ks_event(IKsControl *t, PKSEVENT e, ULONG el, LPVOID d, ULONG n, ULONG *r) { return DMUS_E_UNKNOWN_PROPERTY; }
static const IKsControlVtbl synth_ks_vt = { ks_qi, ks_addref, ks_release, ks_prop, ks_method, ks_event };

static HRESULT synth_create(REFIID r, void **o)
{
    struct synth *s = dm_alloc(sizeof *s);
    if (!s)
        return E_OUTOFMEMORY;
    s->iface.lpVtbl = (IDirectMusicSynth8Vtbl *)&synth_vt;
    s->ks.lpVtbl = (IKsControlVtbl *)&synth_ks_vt;
    s->ref = 1;
    s->effects = DMUS_EFFECT_REVERB;
    InitializeCriticalSection(&s->cs);
    dm_obj_add();
    HRESULT hr = s_qi(&s->iface, r, o);
    s_release(&s->iface);
    return hr;
}

/* ============================================================= sink */

struct sink {
    IDirectMusicSynthSink iface;
    IKsControl ks;
    IReferenceClock clock;              /* the latency clock */
    LONG ref;
    CRITICAL_SECTION cs;
    IDirectMusicSynth *synth;           /* not counted: the synth holds us */
    IReferenceClock *master;
    IDirectSound *ds;
    IDirectSoundBuffer *buf;
    u8 own_buf, active;
    WAVEFORMATEX fmt;
    u32 frame, bytes;                   /* bytes per frame, buffer size */
    u32 latency_ms, period_ms;
    HANDLE thread, stop;
    LONGLONG written, played;           /* samples */
    DWORD last_play;
    REFERENCE_TIME rt0;                 /* reference time of sample 0 */
};

static struct sink *sk_of(IDirectMusicSynthSink *t) { return (struct sink *)t; }
static struct sink *sk_ks(IKsControl *t) { return (struct sink *)((u8 *)t - offsetof(struct sink, ks)); }
static struct sink *sk_clock(IReferenceClock *t) { return (struct sink *)((u8 *)t - offsetof(struct sink, clock)); }

static HRESULT WINAPI k_qi(IDirectMusicSynthSink *t, REFIID r, void **o)
{
    struct sink *k = sk_of(t);
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicSynthSink))
        *o = &k->iface;
    else if (same_guid(r, &IID_IKsControl))
        *o = &k->ks;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&k->ref);
    return S_OK;
}
static ULONG WINAPI k_addref(IDirectMusicSynthSink *t) { return (ULONG)InterlockedIncrement(&sk_of(t)->ref); }
static HRESULT WINAPI k_activate(IDirectMusicSynthSink *t, BOOL on);
static ULONG WINAPI k_release(IDirectMusicSynthSink *t)
{
    struct sink *k = sk_of(t);
    LONG r = InterlockedDecrement(&k->ref);
    if (!r) {
        if (k->active)
            k_activate(t, FALSE);
        if (k->buf)
            IDirectSoundBuffer_Release(k->buf);
        if (k->ds)
            IDirectSound_Release(k->ds);
        if (k->master)
            IReferenceClock_Release(k->master);
        DeleteCriticalSection(&k->cs);
        dm_free(k);
        dm_obj_del();
    }
    return (ULONG)r;
}

static HRESULT WINAPI k_init(IDirectMusicSynthSink *t, IDirectMusicSynth *s)
{
    struct sink *k = sk_of(t);
    k->synth = s;
    if (!s)
        return S_OK;
    DWORD n = sizeof k->fmt;
    if (IDirectMusicSynth_GetFormat(s, &k->fmt, &n) != S_OK) {
        memset(&k->fmt, 0, sizeof k->fmt);
        k->fmt.wFormatTag = WAVE_FORMAT_PCM;
        k->fmt.nChannels = 2;
        k->fmt.nSamplesPerSec = 22050;
        k->fmt.wBitsPerSample = 16;
        k->fmt.nBlockAlign = 4;
        k->fmt.nAvgBytesPerSec = 88200;
    }
    k->frame = k->fmt.nBlockAlign;
    return S_OK;
}

static HRESULT WINAPI k_setclock(IDirectMusicSynthSink *t, IReferenceClock *c)
{
    struct sink *k = sk_of(t);
    if (!c)
        return E_POINTER;
    IReferenceClock_AddRef(c);
    if (k->master)
        IReferenceClock_Release(k->master);
    k->master = c;
    return S_OK;
}

static HRESULT WINAPI k_latclock(IDirectMusicSynthSink *t, IReferenceClock **c)
{
    struct sink *k = sk_of(t);
    if (!c)
        return E_POINTER;
    InterlockedIncrement(&k->ref);
    *c = &k->clock;
    return S_OK;
}

static REFERENCE_TIME now(struct sink *k)
{
    REFERENCE_TIME t = 0;
    if (!k->master || IReferenceClock_GetTime(k->master, &t) != S_OK)
        t = dm_sysclock();
    return t;
}

static HRESULT WINAPI k_s2r(IDirectMusicSynthSink *t, LONGLONG s, REFERENCE_TIME *rt)
{
    struct sink *k = sk_of(t);
    if (!rt)
        return E_POINTER;
    u32 rate = k->fmt.nSamplesPerSec ? k->fmt.nSamplesPerSec : 22050;
    EnterCriticalSection(&k->cs);
    *rt = k->rt0 + s * 10000000 / rate;
    LeaveCriticalSection(&k->cs);
    return S_OK;
}

static HRESULT WINAPI k_r2s(IDirectMusicSynthSink *t, REFERENCE_TIME rt, LONGLONG *s)
{
    struct sink *k = sk_of(t);
    if (!s)
        return E_POINTER;
    u32 rate = k->fmt.nSamplesPerSec ? k->fmt.nSamplesPerSec : 22050;
    EnterCriticalSection(&k->cs);
    LONGLONG d = rt - k->rt0;
    *s = d <= 0 ? 0 : d * rate / 10000000;
    LeaveCriticalSection(&k->cs);
    return S_OK;
}

/* renders samples up to written + n into the buffer (k->cs held) */
static void fill(struct sink *k, u32 n)
{
    while (n) {
        u32 chunk = n;
        u32 off = (u32)((k->written * k->frame) % k->bytes);
        void *p1, *p2;
        DWORD n1, n2;
        if (IDirectSoundBuffer_Lock(k->buf, off, chunk * k->frame, &p1, &n1, &p2, &n2, 0) != DS_OK)
            return;
        u32 f1 = n1 / k->frame, f2 = p2 ? n2 / k->frame : 0;
        if (k->synth) {
            IDirectMusicSynth_Render(k->synth, p1, f1, k->written);
            if (f2)
                IDirectMusicSynth_Render(k->synth, p2, f2, k->written + f1);
        } else {
            memset(p1, 0, n1);
            if (p2)
                memset(p2, 0, n2);
        }
        IDirectSoundBuffer_Unlock(k->buf, p1, n1, p2, n2);
        k->written += f1 + f2;
        if (f1 + f2 >= n)
            break;
        n -= f1 + f2;
        if (!f1 && !f2)
            break;
    }
}

static void pump(struct sink *k)
{
    EnterCriticalSection(&k->cs);
    DWORD play = 0, wr = 0;
    if (k->buf && IDirectSoundBuffer_GetCurrentPosition(k->buf, &play, &wr) == DS_OK) {
        u32 rate = k->fmt.nSamplesPerSec;
        u32 d = (play + k->bytes - k->last_play) % k->bytes;
        k->last_play = play;
        k->played += d / k->frame;
        /* keep the clock mapping on the card's pace: the sample playing
         * now is at the master clock's now */
        REFERENCE_TIME t = now(k), want = k->rt0 + k->played * 10000000 / rate;
        LONGLONG drift = t - want;
        if (drift > 300000 || drift < -300000)          /* 30 ms */
            k->rt0 += drift;
        else
            k->rt0 += drift / 16;
        if (k->written < k->played)
            k->written = k->played;     /* we fell behind: skip */
        LONGLONG target = k->played + (LONGLONG)rate * k->latency_ms / 1000;
        LONGLONG room = k->played + k->bytes / k->frame - 1;
        if (target > room)
            target = room;
        if (target > k->written)
            fill(k, (u32)(target - k->written));
    }
    LeaveCriticalSection(&k->cs);
}

static DWORD WINAPI sink_thread(LPVOID p)
{
    struct sink *k = p;
    while (WaitForSingleObject(k->stop, k->period_ms) == WAIT_TIMEOUT)
        pump(k);
    return 0;
}

static HRESULT WINAPI k_activate(IDirectMusicSynthSink *t, BOOL on)
{
    struct sink *k = sk_of(t);
    if (!on == !k->active)
        return S_FALSE;
    if (!on) {
        SetEvent(k->stop);
        WaitForSingleObject(k->thread, 2000);
        CloseHandle(k->thread);
        CloseHandle(k->stop);
        k->thread = k->stop = NULL;
        EnterCriticalSection(&k->cs);
        if (k->buf) {
            IDirectSoundBuffer_Stop(k->buf);
            if (k->own_buf) {
                IDirectSoundBuffer_Release(k->buf);
                k->buf = NULL;
                k->own_buf = 0;
            }
        }
        k->active = 0;
        LeaveCriticalSection(&k->cs);
        return S_OK;
    }
    if (!k->synth)
        return DMUS_E_SYNTHNOTCONFIGURED;
    if (!k->ds)
        return DMUS_E_DSOUND_NOT_SET;
    if (!k->master)
        return DMUS_E_NO_MASTER_CLOCK;
    if (!k->frame) {
        k_init(t, k->synth);
        if (!k->frame)
            return DMUS_E_SYNTHNOTCONFIGURED;
    }
    EnterCriticalSection(&k->cs);
    if (!k->buf) {
        DSBUFFERDESC d;
        memset(&d, 0, sizeof d);
        d.dwSize = sizeof d;
        d.dwFlags = DSBCAPS_GETCURRENTPOSITION2 | DSBCAPS_GLOBALFOCUS | DSBCAPS_CTRLVOLUME;
        d.dwBufferBytes = (k->fmt.nAvgBytesPerSec / 2 + k->frame - 1) / k->frame * k->frame;     /* 0.5 s */
        d.lpwfxFormat = &k->fmt;
        HRESULT hr = IDirectSound_CreateSoundBuffer(k->ds, &d, &k->buf, NULL);
        if (hr != DS_OK) {
            k->buf = NULL;
            LeaveCriticalSection(&k->cs);
            return hr;
        }
        k->own_buf = 1;
    }
    DSBCAPS c;
    c.dwSize = sizeof c;
    IDirectSoundBuffer_GetCaps(k->buf, &c);
    k->bytes = c.dwBufferBytes / k->frame * k->frame;
    k->written = k->played = 0;
    k->last_play = 0;
    IDirectSoundBuffer_SetCurrentPosition(k->buf, 0);
    k->rt0 = now(k);
    fill(k, (u32)((u64)k->fmt.nSamplesPerSec * k->latency_ms / 1000));
    IDirectSoundBuffer_Play(k->buf, 0, 0, DSBPLAY_LOOPING);
    k->active = 1;
    LeaveCriticalSection(&k->cs);
    k->stop = CreateEventA(NULL, TRUE, FALSE, NULL);
    DWORD id;
    k->thread = CreateThread(NULL, 0, sink_thread, k, 0, &id);
    if (k->thread)
        SetThreadPriority(k->thread, THREAD_PRIORITY_TIME_CRITICAL);
    return S_OK;
}

static HRESULT WINAPI k_setds(IDirectMusicSynthSink *t, LPDIRECTSOUND ds, LPDIRECTSOUNDBUFFER b)
{
    struct sink *k = sk_of(t);
    if (k->active)
        return DMUS_E_SYNTHACTIVE;
    if (ds)
        IDirectSound_AddRef(ds);
    if (k->ds)
        IDirectSound_Release(k->ds);
    k->ds = ds;
    if (b)
        IDirectSoundBuffer_AddRef(b);
    if (k->buf)
        IDirectSoundBuffer_Release(k->buf);
    k->buf = b;
    k->own_buf = 0;
    return S_OK;
}

static HRESULT WINAPI k_bufsize(IDirectMusicSynthSink *t, LPDWORD n)
{
    struct sink *k = sk_of(t);
    if (!n)
        return E_POINTER;
    *n = (k->fmt.nSamplesPerSec ? k->fmt.nSamplesPerSec : 22050) / 2;
    return S_OK;
}

static const IDirectMusicSynthSinkVtbl sink_vt = {
    k_qi, k_addref, k_release, k_init, k_setclock, k_latclock, k_activate, k_s2r, k_r2s, k_setds, k_bufsize,
};

/* the latency clock: the time of the next sample the synth will render */
static HRESULT WINAPI lc_qi(IReferenceClock *t, REFIID r, void **o)
{
    if (is_unknown(r) || same_guid(r, &IID_IReferenceClock)) {
        IReferenceClock_AddRef(t);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI lc_addref(IReferenceClock *t) { return k_addref(&sk_clock(t)->iface); }
static ULONG WINAPI lc_release(IReferenceClock *t) { return k_release(&sk_clock(t)->iface); }
static HRESULT WINAPI lc_time(IReferenceClock *t, REFERENCE_TIME *p)
{
    struct sink *k = sk_clock(t);
    if (!p)
        return E_POINTER;
    if (!k->active) {
        *p = now(k) + (REFERENCE_TIME)k->latency_ms * 10000;
        return S_OK;
    }
    EnterCriticalSection(&k->cs);
    LONGLONG w = k->written;
    LeaveCriticalSection(&k->cs);
    k_s2r(&k->iface, w, p);
    REFERENCE_TIME n = now(k);
    if (*p < n)
        *p = n;
    return S_OK;
}
static HRESULT WINAPI lc_advise(IReferenceClock *t, REFERENCE_TIME b, REFERENCE_TIME s, HANDLE h, DWORD *c) { return E_NOTIMPL; }
static HRESULT WINAPI lc_periodic(IReferenceClock *t, REFERENCE_TIME b, REFERENCE_TIME p, HANDLE h, DWORD *c) { return E_NOTIMPL; }
static HRESULT WINAPI lc_unadvise(IReferenceClock *t, DWORD c) { return S_FALSE; }
/* (void *): see ck_vt in dmcom.c */
static const IReferenceClockVtbl latclock_vt = { lc_qi, lc_addref, lc_release, lc_time, (void *)lc_advise, (void *)lc_periodic, lc_unadvise };

static HRESULT WINAPI kks_qi(IKsControl *t, REFIID r, void **o) { return k_qi(&sk_ks(t)->iface, r, o); }
static ULONG WINAPI kks_addref(IKsControl *t) { return k_addref(&sk_ks(t)->iface); }
static ULONG WINAPI kks_release(IKsControl *t) { return k_release(&sk_ks(t)->iface); }
static HRESULT WINAPI kks_prop(IKsControl *t, PKSPROPERTY p, ULONG plen, LPVOID data, ULONG n, ULONG *ret)
{
    struct sink *k = sk_ks(t);
    if (!p || plen < sizeof *p)
        return E_INVALIDARG;
    int set = (p->Flags & KSPROPERTY_TYPE_SET) != 0;
    u32 *field = same_guid(&p->Set, &GUID_DMUS_PROP_WriteLatency) ? &k->latency_ms :
                 same_guid(&p->Set, &GUID_DMUS_PROP_WritePeriod) ? &k->period_ms : NULL;
    if (!field)
        return DMUS_E_UNKNOWN_PROPERTY;
    if (n < sizeof(DWORD))
        return E_INVALIDARG;
    if (set) {
        DWORD v = *(DWORD *)data;
        if (field == &k->latency_ms)
            v = v < 20 ? 20 : v > 400 ? 400 : v;
        else
            v = v < 2 ? 2 : v > 100 ? 100 : v;
        *field = v;
        return S_OK;
    }
    *(DWORD *)data = *field;
    if (ret)
        *ret = sizeof(DWORD);
    return S_OK;
}
static const IKsControlVtbl sink_ks_vt = { kks_qi, kks_addref, kks_release, kks_prop, ks_method, ks_event };

static u32 env_ms(const char *name, u32 def, u32 lo, u32 hi)
{
    char b[16];
    DWORD n = GetEnvironmentVariableA(name, b, sizeof b);
    if (!n || n >= sizeof b)
        return def;
    u32 v = 0;
    for (char *p = b; *p >= '0' && *p <= '9'; p++)
        v = v * 10 + (u32)(*p - '0');
    return v < lo ? lo : v > hi ? hi : v;
}

static HRESULT sink_create(REFIID r, void **o)
{
    struct sink *k = dm_alloc(sizeof *k);
    if (!k)
        return E_OUTOFMEMORY;
    k->iface.lpVtbl = (IDirectMusicSynthSinkVtbl *)&sink_vt;
    k->ks.lpVtbl = (IKsControlVtbl *)&sink_ks_vt;
    k->clock.lpVtbl = (IReferenceClockVtbl *)&latclock_vt;
    k->ref = 1;
    /* how far ahead of the card the synth renders: W98RW_DMLATENCY ms */
    k->latency_ms = env_ms("W98RW_DMLATENCY", 80, 20, 400);
    k->period_ms = 10;
    InitializeCriticalSection(&k->cs);
    dm_obj_add();
    HRESULT hr = k_qi(&k->iface, r, o);
    k_release(&k->iface);
    return hr;
}

/* ========================================================= the DLL */

const struct dm_class dm_classes[] = {
    { &CLSID_DirectMusicSynth, synth_create },
    { &CLSID_DirectMusicSynthSink, sink_create },
};
const unsigned dm_nclasses = 2;

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
