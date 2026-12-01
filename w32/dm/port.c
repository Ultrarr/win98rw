/* DirectMusic ports (IDirectMusicPort, IDirectMusicPortDownload,
 * IKsControl, IDirectMusicThru): the software synthesizer of DMSYNTH.DLL
 * playing into DirectSound, and the MIDI outputs of WINMM (our FM
 * synthesizer and the MPU-401) as "emulated" ports, which play timed
 * events from a thread of their own. DLS instruments are downloaded to
 * the synthesizer in the DirectMusic download format (dls.c builds it).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "dmusic.h"

/* the GUIDs of the MIDI ports: this one with the last byte 1, 2 ...
 * (made up for win98rw) */
const GUID GUID_W98RW_MidiPortBase = { 0x77393872, 0x6d70, 0x4f72, { 0x8b, 0x31, 0x36, 0, 0, 0, 0, 0 } };

struct pwave {                          /* a wave of a collection on this port */
    struct pwave *next;
    struct coll *c;
    u32 index, dlid, refs;
    HANDLE h;
    void *keep;                         /* the buffer, when the synth kept it */
};

struct mev {                            /* a timed event for a MIDI port */
    struct mev *next;
    REFERENCE_TIME at;
    u32 n;
    u8 *big;
    u8 m[4];
};

struct port {
    IDirectMusicPort iface;
    IDirectMusicPortDownload pdl;
    IKsControl ks;
    IDirectMusicThru thru;
    LONG ref;
    struct port *next;
    struct dmusic *dm;
    int midi;                           /* WINMM device, -1 for the synthesizer */
    DMUS_PORTCAPS caps;
    DMUS_PORTPARAMS8 params;
    u8 active;
    CRITICAL_SECTION cs;
    /* the synthesizer */
    IDirectMusicSynth8 *synth;
    IDirectMusicSynthSink *sink;
    LONG dlid;
    struct pwave *waves;
    /* a MIDI port */
    HMIDIOUT h;
    struct mev *q;
    HANDLE thread, wake, stop;
};

struct port *port_next(struct port *p) { return p->next; }
struct port **port_link(struct port *p) { return &p->next; }

static struct port *po(IDirectMusicPort *t) { return (struct port *)t; }
static struct port *po_dl(IDirectMusicPortDownload *t) { return (struct port *)((u8 *)t - offsetof(struct port, pdl)); }
static struct port *po_ks(IKsControl *t) { return (struct port *)((u8 *)t - offsetof(struct port, ks)); }
static struct port *po_thru(IDirectMusicThru *t) { return (struct port *)((u8 *)t - offsetof(struct port, thru)); }

/* ------------------------------------------------------- port caps */

static const WCHAR synth_desc[] = L"win98rw Software Synth";

void synth_port_caps(DMUS_PORTCAPS *c)
{
    DWORD size = c->dwSize;
    memset(c, 0, sizeof *c);
    c->dwSize = size;
    c->dwFlags = DMUS_PC_DLS | DMUS_PC_DLS2 | DMUS_PC_SOFTWARESYNTH | DMUS_PC_DIRECTSOUND |
                 DMUS_PC_GMINHARDWARE | DMUS_PC_SHAREABLE | DMUS_PC_AUDIOPATH | DMUS_PC_WAVE;
    c->guidPort = CLSID_DirectMusicSynth;
    c->dwClass = DMUS_PC_OUTPUTCLASS;
    c->dwType = DMUS_PORT_USER_MODE_SYNTH;
    c->dwMemorySize = DMUS_PC_SYSTEMMEMORY;
    c->dwMaxChannelGroups = 64;
    c->dwMaxVoices = 64;
    c->dwMaxAudioChannels = 2;
    c->dwEffectFlags = DMUS_EFFECT_REVERB;
    wcopy(c->wszDescription, synth_desc, DMUS_MAX_DESCRIPTION);
}

u32 midi_port_count(void)
{
    UINT n = midiOutGetNumDevs();
    return n > MIDI_PORTS_MAX ? MIDI_PORTS_MAX : n;
}

void midi_port_caps(u32 i, DMUS_PORTCAPS *c)
{
    DWORD size = c->dwSize;
    memset(c, 0, sizeof *c);
    c->dwSize = size;
    MIDIOUTCAPSA m;
    memset(&m, 0, sizeof m);
    midiOutGetDevCapsA(i, &m, sizeof m);
    c->dwFlags = DMUS_PC_EXTERNAL | (m.wTechnology == MOD_FMSYNTH ? DMUS_PC_GMINHARDWARE : 0);
    c->guidPort = GUID_W98RW_MidiPortBase;
    c->guidPort.Data4[7] = (BYTE)(i + 1);
    c->dwClass = DMUS_PC_OUTPUTCLASS;
    c->dwType = DMUS_PORT_WINMM_DRIVER;
    c->dwMaxChannelGroups = 1;
    c->dwMaxVoices = m.wVoices ? m.wVoices : 16;
    c->dwMaxAudioChannels = 0;
    char d[DMUS_MAX_DESCRIPTION];
    snprintf_(d, sizeof d, "%s [Emulated]", m.szPname);
    atow(c->wszDescription, d, DMUS_MAX_DESCRIPTION);
}

int midi_port_index(REFGUID g)
{
    GUID b = *g;
    u32 i = b.Data4[7];
    b.Data4[7] = 0;
    if (!same_guid(&b, &GUID_W98RW_MidiPortBase) || !i || i > midi_port_count())
        return -1;
    return (int)i - 1;
}

int midi_port_find(int fm)
{
    for (u32 i = 0; i < midi_port_count(); i++) {
        MIDIOUTCAPSA m;
        if (midiOutGetDevCapsA(i, &m, sizeof m) == 0 && (m.wTechnology == MOD_FMSYNTH) == !!fm)
            return (int)i;
    }
    return midi_port_count() ? 0 : -1;
}

/* ------------------------------------------------- the MIDI thread */

static REFERENCE_TIME master_now(struct port *p)
{
    REFERENCE_TIME t;
    if (!p->dm->master || IReferenceClock_GetTime(p->dm->master, &t) != S_OK)
        t = dm_sysclock();
    return t;
}

static void midi_send(struct port *p, const struct mev *e)
{
    if (!p->h)
        return;
    if (!e->big) {
        DWORD m = e->m[0] | (DWORD)e->m[1] << 8 | (DWORD)e->m[2] << 16;
        midiOutShortMsg(p->h, m);
        return;
    }
    MIDIHDR h;
    memset(&h, 0, sizeof h);
    h.lpData = (LPSTR)e->big;
    h.dwBufferLength = h.dwBytesRecorded = e->n;
    if (midiOutPrepareHeader(p->h, &h, sizeof h) == 0) {
        midiOutLongMsg(p->h, &h, sizeof h);
        for (int i = 0; i < 200 && !(h.dwFlags & MHDR_DONE); i++)
            Sleep(1);
        midiOutUnprepareHeader(p->h, &h, sizeof h);
    }
}

static DWORD WINAPI midi_thread(LPVOID arg)
{
    struct port *p = arg;
    HANDLE w[2] = { p->stop, p->wake };
    DWORD wait = 10;
    while (WaitForMultipleObjects(2, w, FALSE, wait) != WAIT_OBJECT_0) {
        for (;;) {
            EnterCriticalSection(&p->cs);
            struct mev *e = p->q;
            REFERENCE_TIME now = master_now(p);
            if (!e || e->at > now + 5000) {     /* due within half a millisecond */
                LONGLONG d = e ? (e->at - now) / 10000 : 20;
                wait = d < 1 ? 1 : d > 20 ? 20 : (DWORD)d;
                LeaveCriticalSection(&p->cs);
                break;
            }
            p->q = e->next;
            LeaveCriticalSection(&p->cs);
            midi_send(p, e);
            dm_free(e->big);
            dm_free(e);
        }
    }
    return 0;
}

static void midi_flush(struct port *p)
{
    EnterCriticalSection(&p->cs);
    while (p->q) {
        struct mev *e = p->q;
        p->q = e->next;
        dm_free(e->big);
        dm_free(e);
    }
    LeaveCriticalSection(&p->cs);
}

static HRESULT midi_activate(struct port *p, BOOL on)
{
    if (on) {
        if (midiOutOpen(&p->h, (UINT)p->midi, 0, 0, CALLBACK_NULL) != 0) {
            p->h = NULL;
            return DMUS_E_CANNOT_OPEN_PORT;
        }
        p->stop = CreateEventA(NULL, TRUE, FALSE, NULL);
        p->wake = CreateEventA(NULL, FALSE, FALSE, NULL);
        DWORD id;
        p->thread = CreateThread(NULL, 0, midi_thread, p, 0, &id);
        if (p->thread)
            SetThreadPriority(p->thread, THREAD_PRIORITY_TIME_CRITICAL);
        return S_OK;
    }
    SetEvent(p->stop);
    WaitForSingleObject(p->thread, 2000);
    CloseHandle(p->thread);
    CloseHandle(p->stop);
    CloseHandle(p->wake);
    p->thread = p->stop = p->wake = NULL;
    midi_flush(p);
    if (p->h) {
        midiOutReset(p->h);
        midiOutClose(p->h);
        p->h = NULL;
    }
    return S_OK;
}

/* -------------------------------------------------------- the port */

static HRESULT WINAPI p_qi(IDirectMusicPort *t, REFIID r, void **o)
{
    struct port *p = po(t);
    if (!o)
        return E_POINTER;
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicPort))
        *o = &p->iface;
    else if (same_guid(r, &IID_IDirectMusicPortDownload) && p->synth)
        *o = &p->pdl;
    else if (same_guid(r, &IID_IKsControl))
        *o = &p->ks;
    else if (same_guid(r, &IID_IDirectMusicThru))
        *o = &p->thru;
    else {
        *o = NULL;
        return E_NOINTERFACE;
    }
    InterlockedIncrement(&p->ref);
    return S_OK;
}
static ULONG WINAPI p_addref(IDirectMusicPort *t) { return (ULONG)InterlockedIncrement(&po(t)->ref); }

static void wave_release(struct port *p, struct pwave *w)
{
    if (--w->refs)
        return;
    for (struct pwave **q = &p->waves; *q; q = &(*q)->next)
        if (*q == w) {
            *q = w->next;
            break;
        }
    if (p->synth && w->h)
        IDirectMusicSynth8_Unload(p->synth, w->h, NULL, NULL);
    dm_free(w->keep);
    coll_release(w->c);
    dm_free(w);
}

static ULONG WINAPI p_release(IDirectMusicPort *t)
{
    struct port *p = po(t);
    LONG r = InterlockedDecrement(&p->ref);
    if (!r) {
        if (p->active)
            port_activate(p, FALSE);
        dmusic_port_gone(p->dm, p);
        while (p->waves) {
            p->waves->refs = 1;
            wave_release(p, p->waves);
        }
        if (p->synth) {
            IDirectMusicSynth8_Close(p->synth);
            IDirectMusicSynth8_SetSynthSink(p->synth, NULL);
            IDirectMusicSynth8_Release(p->synth);
        }
        if (p->sink)
            IDirectMusicSynthSink_Release(p->sink);
        IDirectMusic8_Release(&p->dm->iface);
        DeleteCriticalSection(&p->cs);
        dm_free(p);
        dm_obj_del();
    }
    return (ULONG)r;
}

static HRESULT WINAPI p_play(IDirectMusicPort *t, LPDIRECTMUSICBUFFER b)
{
    struct port *p = po(t);
    if (!b)
        return E_POINTER;
    if (!p->active)
        return DMUS_E_SYNTHINACTIVE;
    LPBYTE data;
    DWORD used;
    REFERENCE_TIME start;
    IDirectMusicBuffer_GetRawBufferPtr(b, &data);
    IDirectMusicBuffer_GetUsedBytes(b, &used);
    if (!used)
        return S_OK;
    IDirectMusicBuffer_GetStartTime(b, &start);
    if (p->synth)
        return IDirectMusicSynth8_PlayBuffer(p->synth, start, data, used);
    /* a MIDI port: into the queue, by time */
    for (u32 pos = 0; pos + sizeof(DMUS_EVENTHEADER) <= used;) {
        const DMUS_EVENTHEADER *h = (const DMUS_EVENTHEADER *)(data + pos);
        u32 n = h->cbEvent;
        pos += DMUS_EVENT_SIZE(n);
        if (!n || pos > used || h->dwChannelGroup > 1)
            continue;                   /* one channel group: 1 (0 is all) */
        struct mev *e = dm_alloc(sizeof *e);
        if (!e)
            break;
        e->at = start + h->rtDelta;
        e->n = n;
        const u8 *d = (const u8 *)(h + 1);
        if (n <= 3 && d[0] != 0xF0)
            memcpy(e->m, d, n);
        else {
            e->big = dm_alloc(n);
            if (!e->big) {
                dm_free(e);
                continue;
            }
            memcpy(e->big, d, n);
        }
        EnterCriticalSection(&p->cs);
        struct mev **q = &p->q;
        while (*q && (*q)->at <= e->at)
            q = &(*q)->next;
        e->next = *q;
        *q = e;
        LeaveCriticalSection(&p->cs);
    }
    if (p->wake)
        SetEvent(p->wake);
    return S_OK;
}

static HRESULT WINAPI p_readnotify(IDirectMusicPort *t, HANDLE h) { return DMUS_E_PORT_NOT_CAPTURE; }
static HRESULT WINAPI p_read(IDirectMusicPort *t, LPDIRECTMUSICBUFFER b) { return DMUS_E_PORT_NOT_CAPTURE; }

/* a downloaded instrument */
struct dlinst {
    IDirectMusicDownloadedInstrument iface;
    LONG ref;
    struct port *p;
    HANDLE h;
    void *keep;
    u32 nw;
    struct pwave *w[128];
    u8 loaded;
};

static HRESULT WINAPI di_qi(IDirectMusicDownloadedInstrument *t, REFIID r, void **o)
{
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicDownloadedInstrument)) {
        InterlockedIncrement(&((struct dlinst *)t)->ref);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI di_addref(IDirectMusicDownloadedInstrument *t) { return (ULONG)InterlockedIncrement(&((struct dlinst *)t)->ref); }

static void dl_unload(struct dlinst *d)
{
    if (!d->loaded)
        return;
    struct port *p = d->p;
    EnterCriticalSection(&p->cs);
    if (d->h && p->synth)
        IDirectMusicSynth8_Unload(p->synth, d->h, NULL, NULL);
    for (u32 i = 0; i < d->nw; i++)
        wave_release(p, d->w[i]);
    LeaveCriticalSection(&p->cs);
    dm_free(d->keep);
    d->keep = NULL;
    d->h = NULL;
    d->nw = 0;
    d->loaded = 0;
}

static ULONG WINAPI di_release(IDirectMusicDownloadedInstrument *t)
{
    struct dlinst *d = (struct dlinst *)t;
    LONG r = InterlockedDecrement(&d->ref);
    if (!r) {
        dl_unload(d);
        p_release(&d->p->iface);
        dm_free(d);
        dm_obj_del();
    }
    return (ULONG)r;
}
static const IDirectMusicDownloadedInstrumentVtbl dlinst_vt = { di_qi, di_addref, di_release };

static u32 wave_dlid(void *ctx, u32 wave)
{
    struct dlinst *d = ctx;
    for (u32 i = 0; i < d->nw; i++)
        if (d->w[i]->index == wave)
            return d->w[i]->dlid;
    return 0xFFFFFFFF;
}

static HRESULT WINAPI p_download(IDirectMusicPort *t, IDirectMusicInstrument *in, IDirectMusicDownloadedInstrument **out,
                                 DMUS_NOTERANGE *r, DWORD nr)
{
    struct port *p = po(t);
    if (!in || !out)
        return E_POINTER;
    *out = NULL;
    if (!p->synth)
        return DMUS_E_NOT_DOWNLOADED_TO_PORT;
    struct instr *i = instr_from(in);
    if (!i)
        return E_INVALIDARG;
    struct dlinst *d = dm_alloc(sizeof *d);
    if (!d)
        return E_OUTOFMEMORY;
    d->iface.lpVtbl = (IDirectMusicDownloadedInstrumentVtbl *)&dlinst_vt;
    d->ref = 1;
    d->p = p;
    d->loaded = 1;
    p_addref(t);
    dm_obj_add();
    HRESULT hr = S_OK;
    if (i->c->builtin || i->index == ~0u) {
        /* the built-in GM set: the synthesizer has these already */
        *out = &d->iface;
        return S_OK;
    }
    DWORD append = 1;
    IDirectMusicSynth8_GetAppend(p->synth, &append);
    u32 idx[128];
    u32 n = dls_inst_waves(i->c, i->index, r, nr, idx, 128);
    EnterCriticalSection(&p->cs);
    for (u32 k = 0; k < n && hr == S_OK; k++) {
        struct pwave *w = p->waves;
        while (w && !(w->c == i->c && w->index == idx[k]))
            w = w->next;
        if (!w) {
            w = dm_alloc(sizeof *w);
            void *buf = NULL;
            if (w) {
                w->c = i->c;
                w->index = idx[k];
                w->dlid = (u32)InterlockedIncrement(&p->dlid);
                buf = dls_wave_buffer(i->c, idx[k], w->dlid, append);
            }
            BOOL free = TRUE;
            if (!buf || IDirectMusicSynth8_Download(p->synth, &w->h, buf, &free) != S_OK) {
                dm_free(buf);
                dm_free(w);
                hr = DMUS_E_BADWAVE;
                break;
            }
            if (free)
                dm_free(buf);
            else
                w->keep = buf;
            coll_addref(i->c);
            w->next = p->waves;
            p->waves = w;
        }
        w->refs++;
        d->w[d->nw++] = w;
    }
    if (hr == S_OK) {
        u32 id = (u32)InterlockedIncrement(&p->dlid);
        void *buf = dls_inst_buffer(i->c, i->index, i->patch, id, r, nr, wave_dlid, d);
        BOOL free = TRUE;
        if (!buf)
            hr = DMUS_E_BADINSTRUMENT;
        else if ((hr = IDirectMusicSynth8_Download(p->synth, &d->h, buf, &free)) != S_OK)
            dm_free(buf);
        else if (free)
            dm_free(buf);
        else
            d->keep = buf;
    }
    LeaveCriticalSection(&p->cs);
    if (hr != S_OK) {
        di_release(&d->iface);
        return hr;
    }
    *out = &d->iface;
    return S_OK;
}

static HRESULT WINAPI p_unload(IDirectMusicPort *t, IDirectMusicDownloadedInstrument *di)
{
    if (!di)
        return E_POINTER;
    if (di->lpVtbl != (IDirectMusicDownloadedInstrumentVtbl *)&dlinst_vt || ((struct dlinst *)di)->p != po(t))
        return DMUS_E_NOT_DOWNLOADED_TO_PORT;
    struct dlinst *d = (struct dlinst *)di;
    if (!d->loaded)
        return DMUS_E_NOT_DOWNLOADED_TO_PORT;
    dl_unload(d);
    return S_OK;
}

static HRESULT WINAPI p_latclock(IDirectMusicPort *t, IReferenceClock **c)
{
    struct port *p = po(t);
    if (!c)
        return E_POINTER;
    if (p->synth)
        return IDirectMusicSynth8_GetLatencyClock(p->synth, c);
    *c = p->dm->master;
    IReferenceClock_AddRef(*c);
    return S_OK;
}

static HRESULT WINAPI p_stats(IDirectMusicPort *t, LPDMUS_SYNTHSTATS s)
{
    struct port *p = po(t);
    if (!s)
        return E_POINTER;
    if (!p->synth)
        return E_NOTIMPL;
    return IDirectMusicSynth8_GetRunningStats(p->synth, s);
}

static HRESULT WINAPI p_compact(IDirectMusicPort *t) { return S_OK; }

static HRESULT WINAPI p_caps(IDirectMusicPort *t, LPDMUS_PORTCAPS c)
{
    if (!c)
        return E_POINTER;
    if (c->dwSize != sizeof *c)
        return E_INVALIDARG;
    *c = po(t)->caps;
    return S_OK;
}

static HRESULT WINAPI p_ioctl(IDirectMusicPort *t, DWORD code, LPVOID in, DWORD nin, LPVOID out, DWORD nout,
                              LPDWORD ret, LPOVERLAPPED ov)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI p_setgroups(IDirectMusicPort *t, DWORD n)
{
    struct port *p = po(t);
    if (!n)
        return E_INVALIDARG;
    if (!p->synth)
        return n == 1 ? S_OK : E_INVALIDARG;
    HRESULT hr = IDirectMusicSynth8_SetNumChannelGroups(p->synth, n);
    if (SUCCEEDED(hr))
        p->params.dwChannelGroups = n > 64 ? 64 : n;
    return hr;
}

static HRESULT WINAPI p_getgroups(IDirectMusicPort *t, LPDWORD n)
{
    if (!n)
        return E_POINTER;
    *n = po(t)->synth ? po(t)->params.dwChannelGroups : 1;
    return S_OK;
}

HRESULT port_activate(struct port *p, BOOL on)
{
    if (!on == !p->active)
        return S_FALSE;
    HRESULT hr;
    if (p->synth) {
        if (on) {
            IDirectSound *ds = dmusic_dsound(p->dm);
            if (!ds)
                return DMUS_E_DSOUND_NOT_SET;
            IDirectMusicSynthSink_SetDirectSound(p->sink, ds, NULL);
            IDirectSound_Release(ds);
        }
        hr = IDirectMusicSynth8_Activate(p->synth, on);
        if (hr == S_FALSE)
            hr = S_OK;
    } else
        hr = midi_activate(p, on);
    if (SUCCEEDED(hr))
        p->active = (u8)!!on;
    return hr;
}

static HRESULT WINAPI p_activate(IDirectMusicPort *t, BOOL on) { return port_activate(po(t), on); }

static HRESULT WINAPI p_setprio(IDirectMusicPort *t, DWORD g, DWORD c, DWORD pr)
{
    struct port *p = po(t);
    return p->synth ? IDirectMusicSynth8_SetChannelPriority(p->synth, g, c, pr) : E_NOTIMPL;
}

static HRESULT WINAPI p_getprio(IDirectMusicPort *t, DWORD g, DWORD c, LPDWORD pr)
{
    struct port *p = po(t);
    return p->synth ? IDirectMusicSynth8_GetChannelPriority(p->synth, g, c, pr) : E_NOTIMPL;
}

static HRESULT WINAPI p_setds(IDirectMusicPort *t, LPDIRECTSOUND ds, LPDIRECTSOUNDBUFFER b)
{
    struct port *p = po(t);
    if (!p->synth)
        return E_NOTIMPL;
    if (p->active)
        return DMUS_E_ALREADY_ACTIVATED;
    return IDirectMusicSynthSink_SetDirectSound(p->sink, ds, b);
}

static HRESULT WINAPI p_format(IDirectMusicPort *t, LPWAVEFORMATEX f, LPDWORD fsize, LPDWORD bsize)
{
    struct port *p = po(t);
    if (!fsize)
        return E_POINTER;
    if (!p->synth)
        return E_NOTIMPL;
    HRESULT hr = IDirectMusicSynth8_GetFormat(p->synth, f, fsize);
    if (hr == S_OK && bsize) {
        DWORD n = 0;
        IDirectMusicSynthSink_GetDesiredBufferSize(p->sink, &n);
        *bsize = n * (p->params.dwAudioChannels ? p->params.dwAudioChannels : 2) * 2;
    }
    return hr;
}

static const IDirectMusicPortVtbl port_vt = {
    p_qi, p_addref, p_release, p_play, p_readnotify, p_read, p_download, p_unload, p_latclock, p_stats,
    p_compact, p_caps, p_ioctl, p_setgroups, p_getgroups, p_activate, p_setprio, p_getprio, p_setds, p_format,
};

/* ------------------------------------------- IDirectMusicPortDownload */

struct dlbuf {
    IDirectMusicDownload iface;
    LONG ref;
    struct dlbuf *next;
    u8 *mem;
    u32 size, dlid;
    HANDLE h;
    u8 loaded;
};

static HRESULT WINAPI db_qi(IDirectMusicDownload *t, REFIID r, void **o)
{
    if (is_unknown(r) || same_guid(r, &IID_IDirectMusicDownload)) {
        InterlockedIncrement(&((struct dlbuf *)t)->ref);
        *o = t;
        return S_OK;
    }
    *o = NULL;
    return E_NOINTERFACE;
}
static ULONG WINAPI db_addref(IDirectMusicDownload *t) { return (ULONG)InterlockedIncrement(&((struct dlbuf *)t)->ref); }
static ULONG WINAPI db_release(IDirectMusicDownload *t)
{
    struct dlbuf *b = (struct dlbuf *)t;
    LONG r = InterlockedDecrement(&b->ref);
    if (!r) {
        dm_free(b->mem);
        dm_free(b);
        dm_obj_del();
    }
    return (ULONG)r;
}
static HRESULT WINAPI db_get(IDirectMusicDownload *t, void **p, DWORD *n)
{
    struct dlbuf *b = (struct dlbuf *)t;
    if (!p || !n)
        return E_POINTER;
    *p = b->mem;
    *n = b->size;
    return S_OK;
}
static const IDirectMusicDownloadVtbl dlbuf_vt = { db_qi, db_addref, db_release, db_get };

static HRESULT WINAPI pd_qi(IDirectMusicPortDownload *t, REFIID r, void **o) { return p_qi(&po_dl(t)->iface, r, o); }
static ULONG WINAPI pd_addref(IDirectMusicPortDownload *t) { return p_addref(&po_dl(t)->iface); }
static ULONG WINAPI pd_release(IDirectMusicPortDownload *t) { return p_release(&po_dl(t)->iface); }
static HRESULT WINAPI pd_getbuf(IDirectMusicPortDownload *t, DWORD id, IDirectMusicDownload **o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    return DMUS_E_NOT_DOWNLOADED_TO_PORT;
}
static HRESULT WINAPI pd_alloc(IDirectMusicPortDownload *t, DWORD size, IDirectMusicDownload **o)
{
    if (!o)
        return E_POINTER;
    *o = NULL;
    if (!size)
        return E_INVALIDARG;
    struct dlbuf *b = dm_alloc(sizeof *b);
    if (!b || !(b->mem = dm_alloc(size))) {
        dm_free(b);
        return E_OUTOFMEMORY;
    }
    b->iface.lpVtbl = (IDirectMusicDownloadVtbl *)&dlbuf_vt;
    b->ref = 1;
    b->size = size;
    dm_obj_add();
    *o = &b->iface;
    return S_OK;
}
static HRESULT WINAPI pd_dlid(IDirectMusicPortDownload *t, DWORD *start, DWORD n)
{
    struct port *p = po_dl(t);
    if (!start)
        return E_POINTER;
    if (!n)
        return E_INVALIDARG;
    EnterCriticalSection(&p->cs);
    *start = (DWORD)p->dlid + 1;
    p->dlid += (LONG)n;
    LeaveCriticalSection(&p->cs);
    return S_OK;
}
static HRESULT WINAPI pd_append(IDirectMusicPortDownload *t, DWORD *a)
{
    return IDirectMusicSynth8_GetAppend(po_dl(t)->synth, a);
}
static HRESULT WINAPI pd_download(IDirectMusicPortDownload *t, IDirectMusicDownload *d)
{
    struct port *p = po_dl(t);
    if (!d)
        return E_POINTER;
    if (d->lpVtbl != (IDirectMusicDownloadVtbl *)&dlbuf_vt)
        return E_INVALIDARG;
    struct dlbuf *b = (struct dlbuf *)d;
    if (b->loaded)
        return DMUS_E_ALREADY_DOWNLOADED;
    BOOL free = TRUE;
    HRESULT hr = IDirectMusicSynth8_Download(p->synth, &b->h, b->mem, &free);
    if (hr == S_OK) {
        b->loaded = 1;
        db_addref(d);                   /* held while downloaded */
    }
    return hr;
}
static HRESULT WINAPI pd_unload(IDirectMusicPortDownload *t, IDirectMusicDownload *d)
{
    struct port *p = po_dl(t);
    if (!d)
        return E_POINTER;
    if (d->lpVtbl != (IDirectMusicDownloadVtbl *)&dlbuf_vt || !((struct dlbuf *)d)->loaded)
        return DMUS_E_NOT_DOWNLOADED_TO_PORT;
    struct dlbuf *b = (struct dlbuf *)d;
    IDirectMusicSynth8_Unload(p->synth, b->h, NULL, NULL);
    b->loaded = 0;
    db_release(d);
    return S_OK;
}
static const IDirectMusicPortDownloadVtbl pdl_vt = {
    pd_qi, pd_addref, pd_release, pd_getbuf, pd_alloc, pd_dlid, pd_append, pd_download, pd_unload,
};

/* --------------------------------------------------------- IKsControl */

static HRESULT WINAPI pk_qi(IKsControl *t, REFIID r, void **o) { return p_qi(&po_ks(t)->iface, r, o); }
static ULONG WINAPI pk_addref(IKsControl *t) { return p_addref(&po_ks(t)->iface); }
static ULONG WINAPI pk_release(IKsControl *t) { return p_release(&po_ks(t)->iface); }
static HRESULT WINAPI pk_prop(IKsControl *t, PKSPROPERTY pr, ULONG pl, LPVOID d, ULONG n, ULONG *ret)
{
    struct port *p = po_ks(t);
    if (!pr || pl < sizeof *pr)
        return E_INVALIDARG;
    if (p->synth) {
        IKsControl *k;
        if (IDirectMusicSynth8_QueryInterface(p->synth, &IID_IKsControl, (void **)&k) != S_OK)
            return DMUS_E_UNKNOWN_PROPERTY;
        HRESULT hr = IKsControl_KsProperty(k, pr, pl, d, n, ret);
        IKsControl_Release(k);
        return hr;
    }
    if (same_guid(&pr->Set, &GUID_DMUS_PROP_GM_Hardware) && (pr->Flags & KSPROPERTY_TYPE_GET)) {
        if (n < sizeof(DWORD))
            return E_INVALIDARG;
        *(DWORD *)d = (p->caps.dwFlags & DMUS_PC_GMINHARDWARE) != 0;
        if (ret)
            *ret = sizeof(DWORD);
        return S_OK;
    }
    return DMUS_E_UNKNOWN_PROPERTY;
}
static HRESULT WINAPI pk_method(IKsControl *t, PKSMETHOD m, ULONG ml, LPVOID d, ULONG n, ULONG *r) { return DMUS_E_UNKNOWN_PROPERTY; }
static HRESULT WINAPI pk_event(IKsControl *t, PKSEVENT e, ULONG el, LPVOID d, ULONG n, ULONG *r) { return DMUS_E_UNKNOWN_PROPERTY; }
static const IKsControlVtbl pks_vt = { pk_qi, pk_addref, pk_release, pk_prop, pk_method, pk_event };

/* MIDI thru needs an input port; we have none */
static HRESULT WINAPI pt_qi(IDirectMusicThru *t, REFIID r, void **o) { return p_qi(&po_thru(t)->iface, r, o); }
static ULONG WINAPI pt_addref(IDirectMusicThru *t) { return p_addref(&po_thru(t)->iface); }
static ULONG WINAPI pt_release(IDirectMusicThru *t) { return p_release(&po_thru(t)->iface); }
static HRESULT WINAPI pt_thru(IDirectMusicThru *t, DWORD sg, DWORD sc, DWORD dg, DWORD dc, LPDIRECTMUSICPORT d)
{
    return DMUS_E_PORT_NOT_CAPTURE;
}
static const IDirectMusicThruVtbl thru_vt = { pt_qi, pt_addref, pt_release, pt_thru };

/* ---------------------------------------------------------- creating */

HRESULT port_create(struct dmusic *d, REFCLSID g, DMUS_PORTPARAMS8 *pp, IDirectMusicPort **out)
{
    *out = NULL;
    int midi = midi_port_index(g);
    if (midi < 0 && !same_guid(g, &CLSID_DirectMusicSynth))
        return E_NOINTERFACE;
    struct port *p = dm_alloc(sizeof *p);
    if (!p)
        return E_OUTOFMEMORY;
    p->iface.lpVtbl = (IDirectMusicPortVtbl *)&port_vt;
    p->pdl.lpVtbl = (IDirectMusicPortDownloadVtbl *)&pdl_vt;
    p->ks.lpVtbl = (IKsControlVtbl *)&pks_vt;
    p->thru.lpVtbl = (IDirectMusicThruVtbl *)&thru_vt;
    p->ref = 1;
    p->midi = midi;
    p->dm = d;
    IDirectMusic8_AddRef(&d->iface);
    InitializeCriticalSection(&p->cs);
    dm_obj_add();
    p->caps.dwSize = sizeof p->caps;
    HRESULT hr = S_OK;
    if (midi >= 0) {
        midi_port_caps((u32)midi, &p->caps);
        /* one channel group, no audio: what the caller asked for beyond that is cut */
        DWORD v = pp->dwValidParams;
        if ((v & DMUS_PORTPARAMS_CHANNELGROUPS) && pp->dwChannelGroups != 1) {
            pp->dwChannelGroups = 1;
            hr = S_FALSE;
        }
        if ((v & DMUS_PORTPARAMS_AUDIOCHANNELS) || (v & DMUS_PORTPARAMS_SAMPLERATE) || (v & DMUS_PORTPARAMS_VOICES))
            hr = S_FALSE;
        p->params.dwChannelGroups = 1;
    } else {
        synth_port_caps(&p->caps);
        HRESULT h1 = dm_create(&CLSID_DirectMusicSynth, &IID_IDirectMusicSynth8, (void **)&p->synth);
        HRESULT h2 = h1 == S_OK ? dm_create(&CLSID_DirectMusicSynthSink, &IID_IDirectMusicSynthSink, (void **)&p->sink) : h1;
        if (h1 != S_OK || h2 != S_OK) {
            p_release(&p->iface);
            return h1 != S_OK ? h1 : h2;
        }
        DMUS_PORTPARAMS8 q;
        memset(&q, 0, sizeof q);
        memcpy(&q, pp, pp->dwSize < sizeof q ? pp->dwSize : sizeof q);
        q.dwSize = sizeof q;
        if (pp->dwSize < sizeof q)
            q.dwValidParams &= ~DMUS_PORTPARAMS_FEATURES;
        hr = IDirectMusicSynth8_Open(p->synth, (LPDMUS_PORTPARAMS)&q);
        if (FAILED(hr)) {
            p_release(&p->iface);
            return hr;
        }
        DWORD size = pp->dwSize;
        memcpy(pp, &q, size < sizeof q ? size : sizeof q);
        pp->dwSize = size;
        p->params = q;
        IDirectMusicSynth8_SetMasterClock(p->synth, d->master);
        IDirectMusicSynth8_SetSynthSink(p->synth, p->sink);
    }
    EnterCriticalSection(&d->cs);
    p->next = d->ports;
    d->ports = p;
    LeaveCriticalSection(&d->cs);
    *out = &p->iface;
    return hr;
}
