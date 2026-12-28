/* QUARTZ.DLL for win98rw: the filter graph manager (CLSID_FilterGraph).
 *
 * The graph a program builds with RenderFile is one MCI device: the
 * avivideo driver (MCIAVI32.DLL) for AVI, MPEG and WAV files, the
 * sequencer for MIDI, so a video plays the same way as `play intro.avi` (the sound card's clock,
 * late frames skipped, ACM for compressed sound). The graph manager is a
 * thin layer over that device: IMediaControl's states, IMediaSeeking's
 * 100 ns units, the event queue of IMediaEventEx with EC_COMPLETE when
 * the device says it played to the end, and the video window (window.c).
 * There are no filters a program can see or connect (our choice; see
 * docs/directx/video.md): EnumFilters lists none, and AddFilter, Connect,
 * Render and AddSourceFilter say E_NOTIMPL.
 *
 * Written from the DirectX Media SDK and DirectShow documentation of the
 * interfaces; error codes the documentation leaves open follow Wine's
 * conformance tests (dlls/quartz/tests/filtergraph.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "quartz.h"
#include "../lib/mciclock.h"

static const IGraphBuilderVtbl gb_vtbl;
static const IMediaFilterVtbl mf_vtbl;
static const IMediaControlVtbl mc_vtbl;
static const IMediaEventExVtbl me_vtbl;
static const IMediaSeekingVtbl ms_vtbl;
static const IMediaPositionVtbl mp_vtbl;
static const IBasicAudioVtbl ba_vtbl;

/* --------------------------------------------------------------- IUnknown */

#define FACE(field) offsetof(struct graph, field)
static const struct com_if gb_ifs[] = {
    { &IID_IGraphBuilder, 0 }, { &IID_IFilterGraph, 0 },
    { &IID_IMediaFilter, FACE(mf) }, { &IID_IPersist, FACE(mf) },
    { &IID_IMediaControl, FACE(mc) },
    { &IID_IMediaEvent, FACE(me) }, { &IID_IMediaEventEx, FACE(me) },
    { &IID_IMediaSeeking, FACE(ms) }, { &IID_IMediaPosition, FACE(mp) },
    { &IID_IBasicAudio, FACE(ba) }, { &IID_IVideoWindow, FACE(vw) }, { &IID_IBasicVideo, FACE(bv) },
    { NULL, 0 },
};

static void close_file(struct graph *g)
{
    if (g->dev) {
        MCI_GENERIC_PARMS p = { 0 };
        graph_mci(g, MCI_CLOSE, MCI_WAIT, &p);
        g->dev = 0;
    }
}

static void gb_end(struct graph *g)
{
    close_file(g);
    window_destroy(g);
    if (g->thread) {
        PostMessageA(g->mci_wnd, WM_CLOSE, 0, 0);
        WaitForSingleObject(g->thread, 5000);
        CloseHandle(g->thread);
    }
    if (g->thread_ready)
        CloseHandle(g->thread_ready);
    CloseHandle(g->ev_handle);
    CloseHandle(g->complete);
    DeleteCriticalSection(&g->cs);
}

COM_OBJECT(gb, IGraphBuilder, struct graph)
COM_FACE(mf, IMediaFilter, gb, struct graph, mf)
COM_FACE(mc, IMediaControl, gb, struct graph, mc)
COM_FACE(me, IMediaEventEx, gb, struct graph, me)
COM_FACE(ms, IMediaSeeking, gb, struct graph, ms)
COM_FACE(mp, IMediaPosition, gb, struct graph, mp)
COM_FACE(ba, IBasicAudio, gb, struct graph, ba)

/* IDispatch of the automation interfaces: no type library (our choice) */
HRESULT WINAPI disp_count(void *self, UINT *n)
{
    if (!n)
        return E_POINTER;
    *n = 0;
    return S_OK;
}
HRESULT WINAPI disp_info(void *self, UINT i, LCID l, ITypeInfo **t)
{
    if (t)
        *t = NULL;
    return E_NOTIMPL;
}
HRESULT WINAPI disp_ids(void *self, REFIID iid, LPOLESTR *names, UINT n, LCID l, DISPID *ids) { return E_NOTIMPL; }
HRESULT WINAPI disp_invoke(void *self, DISPID id, REFIID iid, LCID l, WORD f, DISPPARAMS *p, VARIANT *r, EXCEPINFO *e,
                           UINT *a)
{
    return E_NOTIMPL;
}
/* ------------------------------------------------------------------- MCI */

MCIERROR graph_mci(struct graph *g, UINT m, DWORD f, void *p) { return mciSendCommandA(g->dev, m, f, (DWORD_PTR)p); }

static int ask_status(struct graph *g, DWORD item, DWORD *v)
{
    MCI_STATUS_PARMS p = { 0 };
    p.dwItem = item;
    int ok = !graph_mci(g, MCI_STATUS, MCI_STATUS_ITEM, &p);
    *v = ok ? (DWORD)p.dwReturn : 0;
    return ok;
}

static DWORD status(struct graph *g, DWORD item)
{
    DWORD v;
    ask_status(g, item, &v);
    return v;
}

/* where the device is, in ms: the stop position once a run got there, 0
 * without a file. As in DirectShow the time goes on between the frames. */
static DWORD position(struct graph *g)
{
    DWORD v;
    if (!g->dev)
        return 0;
    if (g->done)
        return g->stop_ms;
    return ask_status(g, MCI_W98_STATUS_CLOCK, &v) ? v : status(g, MCI_STATUS_POSITION);
}

/* --------------------------------------------------------------- events */

void graph_event(struct graph *g, long code, LONG_PTR p1, LONG_PTR p2)
{
    HOLD(&g->cs);
    int queued = !(g->notify_flags & AM_MEDIAEVENT_NONOTIFY) && g->nev < MAX_EVENTS;
    if (queued) {
        g->ev[g->nev].code = code;
        g->ev[g->nev].p1 = p1;
        g->ev[g->nev].p2 = p2;
        g->nev++;
        if (g->notify_wnd)
            PostMessageA(g->notify_wnd, (UINT)g->notify_msg, 0, g->notify_data);
    }
    /* last: a thread that waits for one of these runs at once, and must find
     * the event and the message, and the end when it asks WaitForCompletion
     * without waiting */
    if (code == EC_COMPLETE || code == EC_USERABORT || code == EC_ERRORABORT)
        SetEvent(g->complete);
    if (queued)
        SetEvent(g->ev_handle);
}

/* a run got to its end */
static void complete(struct graph *g)
{
    EnterCriticalSection(&g->cs);
    int now = g->state == State_Running && !g->done;
    if (now)
        g->done = 1;
    LeaveCriticalSection(&g->cs);
    if (now)
        graph_event(g, EC_COMPLETE, S_OK, 0);
}

/* MCI's notifications come to a window of a thread of our own, so that
 * EC_COMPLETE is queued even while the program waits on the event handle
 * without taking messages */
static LRESULT CALLBACK notify_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    struct graph *g = (struct graph *)GetWindowLongA(w, GWL_USERDATA);
    if (m == MM_MCINOTIFY && g && wp == MCI_NOTIFY_SUCCESSFUL && (UINT)lp == g->dev) {
        complete(g);
        return 0;
    }
    if (m == WM_CLOSE) {
        DestroyWindow(w);
        return 0;
    }
    if (m == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, m, wp, lp);
}

static DWORD WINAPI notify_thread(void *arg)
{
    struct graph *g = arg;
    g->mci_wnd = CreateWindowExA(0, "QuartzNotify", "", WS_POPUP, 0, 0, 0, 0, NULL, NULL, MODULE, NULL);
    if (g->mci_wnd)
        SetWindowLongA(g->mci_wnd, GWL_USERDATA, (LONG)g);
    SetEvent(g->thread_ready);
    if (!g->mci_wnd)
        return 1;
    MSG msg;
    while (GetMessageA(&msg, NULL, 0, 0) > 0)
        DispatchMessageA(&msg);
    return 0;
}

static int start_thread(struct graph *g)
{
    static int registered;
    if (!registered) {
        WNDCLASSA c = { 0 };
        c.lpfnWndProc = notify_proc;
        c.hInstance = MODULE;
        c.lpszClassName = "QuartzNotify";
        if (!RegisterClassA(&c))
            return 0;
        registered = 1;
    }
    g->thread_ready = CreateEventA(NULL, TRUE, FALSE, NULL);
    g->thread = CreateThread(NULL, 0, notify_thread, g, 0, &g->thread_id);
    if (!g->thread)
        return 0;
    WaitForSingleObject(g->thread_ready, 5000);
    return g->mci_wnd != NULL;
}

/* ---------------------------------------------------------- playing */

/* the device plays from where it is to stop_ms; EC_COMPLETE at once if it
 * is there already */
static HRESULT play(struct graph *g)
{
    DWORD pos = status(g, MCI_STATUS_POSITION);
    if (g->done || pos >= g->stop_ms) {
        g->state = State_Running;
        complete(g);
        return S_OK;
    }
    MCI_DGV_PLAY_PARMS p = { 0 };
    DWORD f = MCI_NOTIFY;
    p.dwCallback = (DWORD_PTR)g->mci_wnd;
    if (g->stop_ms < g->length)
        p.dwTo = g->stop_ms, f |= MCI_TO;
    g->state = State_Running;
    return graph_mci(g, MCI_PLAY, f, &p) ? E_FAIL : S_OK;
}

static void halt(struct graph *g)
{
    MCI_GENERIC_PARMS p = { 0 };
    graph_mci(g, MCI_STOP, MCI_WAIT, &p);
}

/* a new current position (ms) and stop position */
static HRESULT set_positions(struct graph *g, DWORD cur, int set_cur, DWORD stop, int set_stop)
{
    if (!g->dev)
        return S_OK;
    HOLD(&g->cs);
    if (set_stop)
        g->stop_ms = stop > g->length ? g->length : stop;
    if (set_cur) {
        if (cur > g->length)
            cur = g->length;
        int running = g->state == State_Running;
        if (running && !g->done)
            halt(g);
        g->done = 0;
        ResetEvent(g->complete);
        MCI_SEEK_PARMS p = { 0 };
        if (cur >= g->length)
            graph_mci(g, MCI_SEEK, MCI_SEEK_TO_END | MCI_WAIT, &p);
        else
            p.dwTo = cur, graph_mci(g, MCI_SEEK, MCI_TO | MCI_WAIT, &p);
        if (running && cur >= g->stop_ms)
            complete(g);
        else if (running)
            play(g);
    } else if (set_stop && g->state == State_Running && !g->done) {
        play(g);                    /* the same run with the new end */
    }
    return S_OK;
}

/* ---------------------------------------------------------- IGraphBuilder */

/* whether MCI plays the file with its sequencer; avivideo opens all else
 * by what is in it */
static int is_midi(const char *name)
{
    static const char *const exts[] = { "mid", "midi", "rmi", "kar" };
    const char *x = "";
    for (; *name; name++)
        if (*name == '.')
            x = name + 1;
    for (unsigned i = 0; i < sizeof exts / sizeof exts[0]; i++)
        if (!lstrcmpiA(x, exts[i]))
            return 1;
    return 0;
}

static HRESULT open_file(struct graph *g, const char *name)
{
    MCI_DGV_OPEN_PARMSA o = { 0 };
    o.lpstrElementName = (LPSTR)name;
    o.lpstrDeviceType = (LPSTR)(is_midi(name) ? "sequencer" : "avivideo");
    MCIERROR e = mciSendCommandA(0, MCI_OPEN, MCI_OPEN_ELEMENT | MCI_OPEN_TYPE | MCI_WAIT, (DWORD_PTR)&o);
    if (e)
        return e == MCIERR_FILE_NOT_FOUND ? HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) : VFW_E_UNSUPPORTED_STREAM;
    g->dev = o.wDeviceID;
    MCI_SET_PARMS s = { 0 };
    s.dwTimeFormat = MCI_FORMAT_MILLISECONDS;
    graph_mci(g, MCI_SET, MCI_SET_TIME_FORMAT | MCI_WAIT, &s);
    g->length = status(g, MCI_STATUS_LENGTH);
    g->stop_ms = g->length;
    MCI_GETDEVCAPS_PARMS c = { 0 };
    c.dwItem = MCI_GETDEVCAPS_DEVICE_TYPE;
    g->video = !graph_mci(g, MCI_GETDEVCAPS, MCI_GETDEVCAPS_ITEM | MCI_WAIT, &c) &&
               c.dwReturn == MCI_DEVTYPE_DIGITAL_VIDEO;
    if (g->video) {
        MCI_DGV_RECT_PARMS r = { 0 };
        if (graph_mci(g, MCI_WHERE, MCI_DGV_WHERE_SOURCE | MCI_WAIT, &r) || r.rc.right <= 0 || r.rc.bottom <= 0)
            g->video = 0;           /* sound only */
        else {
            g->vw_src = r.rc.right;
            g->vh_src = r.rc.bottom;
            DWORD rate = status(g, MCI_DGV_STATUS_FRAME_RATE);     /* frames per 1000 s */
            g->frame_us = rate ? (DWORD)(1000000000ull / rate) : 0;
        }
    }
    return S_OK;
}

static HRESULT WINAPI gb_render_file(IGraphBuilder *s, LPCWSTR file, LPCWSTR list)
{
    struct graph *g = G(s, gb);
    if (!file)
        return E_POINTER;
    if (g->dev)
        return VFW_E_CANNOT_RENDER;     /* one file in a graph (our choice) */
    char name[MAX_PATH];
    if (!WideCharToMultiByte(CP_ACP, 0, file, -1, name, sizeof name, NULL, NULL))
        return E_INVALIDARG;
    if (GetFileAttributesA(name) == INVALID_FILE_ATTRIBUTES)
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    if (!g->thread && !start_thread(g))
        return E_OUTOFMEMORY;
    HRESULT r = open_file(g, name);
    if (FAILED(r))
        return r;
    for (int i = 0; i < MAX_PATH - 1 && file[i]; i++)
        g->name[i] = file[i];
    if (g->video && FAILED(window_create(g))) {
        close_file(g);
        return E_OUTOFMEMORY;
    }
    return S_OK;
}

/* an enumeration of no filters */
struct enumf {
    IEnumFilters i;
    LONG ref;
};
static const IEnumFiltersVtbl ef_vtbl;
static HRESULT new_enum(IEnumFilters **out)
{
    struct enumf *e = mem_alloc(sizeof *e);
    if (!e)
        return E_OUTOFMEMORY;
    e->i.lpVtbl = (IEnumFiltersVtbl *)&ef_vtbl;
    e->ref = 1;
    com_add();
    *out = &e->i;
    return S_OK;
}
static const struct com_if ef_ifs[] = { { &IID_IEnumFilters, 0 }, { NULL, 0 } };
static void ef_end(struct enumf *e) { }
COM_OBJECT(ef, IEnumFilters, struct enumf)
static HRESULT WINAPI ef_next(IEnumFilters *s, ULONG n, IBaseFilter **f, ULONG *got)
{
    if (got)
        *got = 0;
    return n ? S_FALSE : S_OK;
}
static HRESULT WINAPI ef_skip(IEnumFilters *s, ULONG n) { return n ? S_FALSE : S_OK; }
static HRESULT WINAPI ef_reset(IEnumFilters *s) { return S_OK; }
static HRESULT WINAPI ef_clone(IEnumFilters *s, IEnumFilters **out) { return out ? new_enum(out) : E_POINTER; }
static const IEnumFiltersVtbl ef_vtbl = { ef_qi, ef_addref, ef_release, ef_next, ef_skip, ef_reset, ef_clone };

static HRESULT WINAPI gb_add_filter(IGraphBuilder *s, IBaseFilter *f, LPCWSTR n) { return E_NOTIMPL; }
static HRESULT WINAPI gb_remove_filter(IGraphBuilder *s, IBaseFilter *f) { return E_NOTIMPL; }
static HRESULT WINAPI gb_enum_filters(IGraphBuilder *s, IEnumFilters **out) { return out ? new_enum(out) : E_POINTER; }
static HRESULT WINAPI gb_find(IGraphBuilder *s, LPCWSTR n, IBaseFilter **f)
{
    if (!f)
        return E_POINTER;
    *f = NULL;
    return VFW_E_NOT_FOUND;
}
static HRESULT WINAPI gb_connect_direct(IGraphBuilder *s, IPin *a, IPin *b, const AM_MEDIA_TYPE *t) { return E_NOTIMPL; }
static HRESULT WINAPI gb_reconnect(IGraphBuilder *s, IPin *p) { return E_NOTIMPL; }
static HRESULT WINAPI gb_disconnect(IGraphBuilder *s, IPin *p) { return E_NOTIMPL; }
static HRESULT WINAPI gb_default_sync(IGraphBuilder *s) { return S_OK; }
static HRESULT WINAPI gb_connect(IGraphBuilder *s, IPin *a, IPin *b) { return E_NOTIMPL; }
static HRESULT WINAPI gb_render(IGraphBuilder *s, IPin *p) { return E_NOTIMPL; }
static HRESULT WINAPI gb_add_source(IGraphBuilder *s, LPCWSTR f, LPCWSTR n, IBaseFilter **out)
{
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI gb_log(IGraphBuilder *s, DWORD_PTR f) { return S_OK; }
static HRESULT WINAPI gb_abort(IGraphBuilder *s) { return S_OK; }
static HRESULT WINAPI gb_continue(IGraphBuilder *s) { return S_OK; }

static const IGraphBuilderVtbl gb_vtbl = {
    gb_qi, gb_addref, gb_release, gb_add_filter, gb_remove_filter, gb_enum_filters, gb_find, gb_connect_direct,
    gb_reconnect, gb_disconnect, gb_default_sync, gb_connect, gb_render, gb_render_file, gb_add_source, gb_log,
    gb_abort, gb_continue,
};

/* ---------------------------------------------------------- IMediaControl */

static HRESULT run(struct graph *g)
{
    HOLD(&g->cs);
    HRESULT r = S_OK;
    if (g->dev && g->state != State_Running) {
        if (g->video && g->auto_show)
            window_show(g);
        r = play(g);
    }
    g->state = State_Running;
    return r;
}

static HRESULT pause(struct graph *g)
{
    HOLD(&g->cs);
    if (g->dev && g->state == State_Running && !g->done) {
        MCI_GENERIC_PARMS p = { 0 };
        graph_mci(g, MCI_PAUSE, MCI_WAIT, &p);
    }
    if (g->dev && g->video && g->auto_show)
        window_show(g);
    g->state = State_Paused;
    return S_OK;
}

/* Stop keeps the position, as the documentation says */
static HRESULT stop(struct graph *g)
{
    HOLD(&g->cs);
    if (g->dev && g->state == State_Running && !g->done)
        halt(g);
    g->state = State_Stopped;
    ResetEvent(g->complete);
    return S_OK;
}

static HRESULT WINAPI mc_run(IMediaControl *s) { return run(G(s, mc)); }
static HRESULT WINAPI mc_pause(IMediaControl *s) { return pause(G(s, mc)); }
static HRESULT WINAPI mc_stop(IMediaControl *s) { return stop(G(s, mc)); }
static HRESULT WINAPI mc_get_state(IMediaControl *s, LONG ms, OAFilterState *st)
{
    if (!st)
        return E_POINTER;
    *st = G(s, mc)->state;
    return S_OK;
}
static HRESULT WINAPI mc_render_file(IMediaControl *s, BSTR f) { return gb_render_file(&G(s, mc)->gb, f, NULL); }
static HRESULT WINAPI mc_filters(IMediaControl *s, IDispatch **out)
{
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI mc_add_source(IMediaControl *s, BSTR f, IDispatch **out) { return mc_filters(s, out); }

static const IMediaControlVtbl mc_vtbl = {
    mc_qi, mc_addref, mc_release, DISPATCH(IMediaControl), .Run = mc_run, .Pause = mc_pause, .Stop = mc_stop,
    .GetState = mc_get_state, .RenderFile = mc_render_file, .AddSourceFilter = mc_add_source,
    .get_FilterCollection = mc_filters, .get_RegFilterCollection = mc_filters, .StopWhenReady = mc_stop,
};

/* ----------------------------------------------------------- IMediaFilter */

COM_GET(mf_class, IMediaFilter, CLSID, CLSID_FilterGraph)
static HRESULT WINAPI mf_stop(IMediaFilter *s) { return stop(G(s, mf)); }
static HRESULT WINAPI mf_pause(IMediaFilter *s) { return pause(G(s, mf)); }
static HRESULT WINAPI mf_run(IMediaFilter *s, REFERENCE_TIME t) { return run(G(s, mf)); }
static HRESULT WINAPI mf_get_state(IMediaFilter *s, DWORD ms, FILTER_STATE *st)
{
    if (!st)
        return E_POINTER;
    *st = (FILTER_STATE)G(s, mf)->state;
    return S_OK;
}
/* the sound card is the clock whatever the program sets (our choice) */
static HRESULT WINAPI mf_set_sync(IMediaFilter *s, IReferenceClock *c) { return S_OK; }
static HRESULT WINAPI mf_get_sync(IMediaFilter *s, IReferenceClock **c)
{
    if (!c)
        return E_POINTER;
    *c = NULL;
    return S_OK;
}
static const IMediaFilterVtbl mf_vtbl = { mf_qi, mf_addref, mf_release, mf_class, mf_stop, mf_pause,
                                          mf_run, mf_get_state, mf_set_sync, mf_get_sync };

/* ---------------------------------------------------------- IMediaEventEx */

COM_GET(me_handle, IMediaEventEx, OAEVENT, (OAEVENT)G(t, me)->ev_handle)

static HRESULT WINAPI me_get(IMediaEventEx *s, LONG *code, LONG_PTR *p1, LONG_PTR *p2, LONG ms)
{
    struct graph *g = G(s, me);
    if (!code || !p1 || !p2)
        return E_POINTER;
    for (;;) {
        EnterCriticalSection(&g->cs);
        if (g->nev) {
            *code = g->ev[0].code;
            *p1 = g->ev[0].p1;
            *p2 = g->ev[0].p2;
            memmove(&g->ev[0], &g->ev[1], (unsigned)(g->nev - 1) * sizeof g->ev[0]);
            if (!--g->nev)
                ResetEvent(g->ev_handle);
            LeaveCriticalSection(&g->cs);
            return S_OK;
        }
        LeaveCriticalSection(&g->cs);
        if (!ms || WaitForSingleObject(g->ev_handle, ms < 0 ? INFINITE : (DWORD)ms) != WAIT_OBJECT_0)
            break;
        ms = 0;                     /* one more look, then give up */
    }
    *code = 0;
    *p1 = *p2 = 0;
    return E_ABORT;
}

static HRESULT WINAPI me_wait(IMediaEventEx *s, LONG ms, LONG *code)
{
    struct graph *g = G(s, me);
    if (!code)
        return E_POINTER;
    *code = 0;
    if (g->state != State_Running)
        return VFW_E_WRONG_STATE;
    if (WaitForSingleObject(g->complete, ms < 0 ? INFINITE : (DWORD)ms) != WAIT_OBJECT_0)
        return E_ABORT;
    *code = EC_COMPLETE;
    return S_OK;
}

static HRESULT WINAPI me_cancel(IMediaEventEx *s, LONG code) { return code == EC_COMPLETE ? S_OK : S_FALSE; }
static HRESULT WINAPI me_free(IMediaEventEx *s, LONG code, LONG_PTR p1, LONG_PTR p2) { return S_OK; }
static HRESULT WINAPI me_notify_window(IMediaEventEx *s, OAHWND w, LONG msg, LONG_PTR data)
{
    struct graph *g = G(s, me);
    if (w && !IsWindow((HWND)w))
        return E_INVALIDARG;
    HOLD(&g->cs);
    g->notify_wnd = (HWND)w;
    g->notify_msg = msg;
    g->notify_data = data;
    return S_OK;
}
static HRESULT WINAPI me_set_flags(IMediaEventEx *s, LONG f)
{
    struct graph *g = G(s, me);
    if (f & ~AM_MEDIAEVENT_NONOTIFY)
        return E_INVALIDARG;
    HOLD(&g->cs);
    g->notify_flags = f;
    if (f) {                        /* no events from now on, and none queued */
        g->nev = 0;
        ResetEvent(g->ev_handle);
    }
    return S_OK;
}
COM_GET(me_get_flags, IMediaEventEx, LONG, G(t, me)->notify_flags)

static const IMediaEventExVtbl me_vtbl = {
    me_qi, me_addref, me_release, DISPATCH(IMediaEventEx), .GetEventHandle = me_handle, .GetEvent = me_get,
    .WaitForCompletion = me_wait, .CancelDefaultHandling = me_cancel, .RestoreDefaultHandling = me_cancel,
    .FreeEventParams = me_free, .SetNotifyWindow = me_notify_window, .SetNotifyFlags = me_set_flags,
    .GetNotifyFlags = me_get_flags,
};

/* ---------------------------------------------------------- IMediaSeeking */

#define CAPS (AM_SEEKING_CanSeekAbsolute | AM_SEEKING_CanSeekForwards | AM_SEEKING_CanSeekBackwards | \
              AM_SEEKING_CanGetCurrentPos | AM_SEEKING_CanGetStopPos | AM_SEEKING_CanGetDuration)

static LONGLONG rt(DWORD ms) { return (LONGLONG)ms * 10000; }
static DWORD to_ms(LONGLONG t) { return t <= 0 ? 0 : t / 10000 > 0xffffffffll ? 0xffffffff : (DWORD)(t / 10000); }

COM_GET(ms_caps, IMediaSeeking, DWORD, CAPS)
static HRESULT WINAPI ms_check_caps(IMediaSeeking *s, DWORD *c)
{
    if (!c)
        return E_POINTER;
    DWORD want = *c;
    *c &= CAPS;
    return *c == want ? S_OK : *c ? S_FALSE : E_FAIL;
}
static HRESULT WINAPI ms_format_ok(IMediaSeeking *s, const GUID *f)
{
    if (!f)
        return E_POINTER;
    return same_guid(f, &TIME_FORMAT_MEDIA_TIME) ? S_OK : S_FALSE;
}
COM_GET(ms_preferred, IMediaSeeking, GUID, TIME_FORMAT_MEDIA_TIME)
static HRESULT WINAPI ms_set_format(IMediaSeeking *s, const GUID *f)
{
    if (!f)
        return E_POINTER;
    if (G(s, ms)->state == State_Running)
        return VFW_E_WRONG_STATE;
    return same_guid(f, &TIME_FORMAT_MEDIA_TIME) || same_guid(f, &TIME_FORMAT_NONE) ? S_OK : E_INVALIDARG;
}
COM_GET(ms_duration, IMediaSeeking, LONGLONG, rt(G(t, ms)->length))
COM_GET(ms_stop_pos, IMediaSeeking, LONGLONG, rt(G(t, ms)->stop_ms))
COM_GET(ms_current, IMediaSeeking, LONGLONG, rt(position(G(t, ms))))
static HRESULT WINAPI ms_convert(IMediaSeeking *s, LONGLONG *out, const GUID *of, LONGLONG in, const GUID *inf)
{
    if (!out)
        return E_POINTER;
    if ((of && !same_guid(of, &TIME_FORMAT_MEDIA_TIME)) || (inf && !same_guid(inf, &TIME_FORMAT_MEDIA_TIME)))
        return E_INVALIDARG;
    *out = in;
    return S_OK;
}

static DWORD new_pos(LONGLONG *t, DWORD how, DWORD now, int *set)
{
    LONGLONG v = *t;
    switch (how & AM_SEEKING_PositioningBitsMask) {
    case AM_SEEKING_AbsolutePositioning: *set = 1; break;
    case AM_SEEKING_RelativePositioning:
    case AM_SEEKING_IncrementalPositioning: *set = 1; v += rt(now); break;
    default: *set = 0; return now;
    }
    return to_ms(v);
}

static HRESULT WINAPI ms_set_positions(IMediaSeeking *s, LONGLONG *cur, DWORD cf, LONGLONG *stp, DWORD sf)
{
    struct graph *g = G(s, ms);
    int set_cur = 0, set_stop = 0;
    if ((cf & AM_SEEKING_PositioningBitsMask && !cur) || (sf & AM_SEEKING_PositioningBitsMask && !stp))
        return E_POINTER;
    DWORD now = position(g);
    DWORD c = cur ? new_pos(cur, cf & AM_SEEKING_PositioningBitsMask, now, &set_cur) : now;
    DWORD e = stp ? new_pos(stp, sf & AM_SEEKING_PositioningBitsMask, (cf & 3) == AM_SEEKING_IncrementalPositioning ? c : g->stop_ms, &set_stop) : g->stop_ms;
    HRESULT r = set_positions(g, c, set_cur, e, set_stop);
    if (cur && cf & AM_SEEKING_ReturnTime)
        *cur = rt(position(g));
    if (stp && sf & AM_SEEKING_ReturnTime)
        *stp = rt(g->stop_ms);
    return r;
}
static HRESULT WINAPI ms_get_positions(IMediaSeeking *s, LONGLONG *cur, LONGLONG *stp)
{
    struct graph *g = G(s, ms);
    if (cur)
        *cur = rt(position(g));
    if (stp)
        *stp = rt(g->stop_ms);
    return S_OK;
}
static HRESULT WINAPI ms_available(IMediaSeeking *s, LONGLONG *a, LONGLONG *b)
{
    if (a)
        *a = 0;
    if (b)
        *b = rt(G(s, ms)->length);
    return S_OK;
}
/* the device plays at the normal speed only */
static HRESULT WINAPI ms_set_rate(IMediaSeeking *s, double r)
{
    if (r <= 0)
        return E_INVALIDARG;
    return r == 1.0 ? S_OK : E_NOTIMPL;
}
COM_GET(ms_get_rate, IMediaSeeking, double, 1.0)
COM_GET(ms_preroll, IMediaSeeking, LONGLONG, 0)

static const IMediaSeekingVtbl ms_vtbl = {
    ms_qi, ms_addref, ms_release, ms_caps, ms_check_caps, ms_format_ok, ms_preferred, ms_preferred, ms_format_ok,
    ms_set_format, ms_duration, ms_stop_pos, ms_current, ms_convert, ms_set_positions, ms_get_positions,
    ms_available, ms_set_rate, ms_get_rate, ms_preroll,
};

/* --------------------------------------------------------- IMediaPosition */

static DWORD secs_ms(REFTIME t) { return t <= 0 ? 0 : t > 4000000.0 ? 0xffffffff : (DWORD)(t * 1000.0 + 0.5); }

COM_GET(mp_duration, IMediaPosition, REFTIME, G(t, mp)->length / 1000.0)
static HRESULT WINAPI mp_put_current(IMediaPosition *s, REFTIME t)
{
    struct graph *g = G(s, mp);
    return set_positions(g, secs_ms(t), 1, g->stop_ms, 0);
}
COM_GET(mp_get_current, IMediaPosition, REFTIME, position(G(t, mp)) / 1000.0)
COM_GET(mp_get_stop, IMediaPosition, REFTIME, G(t, mp)->stop_ms / 1000.0)
static HRESULT WINAPI mp_put_stop(IMediaPosition *s, REFTIME t) { return set_positions(G(s, mp), 0, 0, secs_ms(t), 1); }
COM_GET(mp_get_preroll, IMediaPosition, REFTIME, 0)
static HRESULT WINAPI mp_put_preroll(IMediaPosition *s, REFTIME t) { return S_OK; }
static HRESULT WINAPI mp_put_rate(IMediaPosition *s, double r) { return ms_set_rate(&G(s, mp)->ms, r); }
static HRESULT WINAPI mp_get_rate(IMediaPosition *s, double *r) { return ms_get_rate(&G(s, mp)->ms, r); }
COM_GET(mp_can_seek, IMediaPosition, LONG, OATRUE)

static const IMediaPositionVtbl mp_vtbl = {
    mp_qi, mp_addref, mp_release, DISPATCH(IMediaPosition), .get_Duration = mp_duration,
    .put_CurrentPosition = mp_put_current, .get_CurrentPosition = mp_get_current, .get_StopTime = mp_get_stop,
    .put_StopTime = mp_put_stop, .get_PrerollTime = mp_get_preroll, .put_PrerollTime = mp_put_preroll,
    .put_Rate = mp_put_rate, .get_Rate = mp_get_rate, .CanSeekForward = mp_can_seek, .CanSeekBackward = mp_can_seek,
};

/* ------------------------------------------------------------ IBasicAudio */

/* hundredths of a dB (-10000 to 0) to MCI's 0 to 1000: 1000 * 10^(v/2000) */
static DWORD db_to_level(long v)
{
    double x = v * (2.302585093 / 2000.0), e = 1, t = 1;
    int halve = 0;
    while (x < -0.5)
        x += 0.693147181, halve++;
    for (int k = 1; k < 12; k++)
        t *= x / k, e += t;
    while (halve--)
        e *= 0.5;
    return (DWORD)(e * 1000.0 + 0.5);
}

static HRESULT WINAPI ba_put_volume(IBasicAudio *s, LONG v)
{
    struct graph *g = G(s, ba);
    if (v < -10000 || v > 0)
        return E_INVALIDARG;
    if (!g->dev)
        return E_NOTIMPL;
    g->volume = v;
    MCI_DGV_SETAUDIO_PARMSA p = { 0 };
    p.dwItem = MCI_DGV_SETAUDIO_VOLUME;
    p.dwValue = db_to_level(v);
    graph_mci(g, MCI_SETAUDIO, MCI_DGV_SETAUDIO_ITEM | MCI_DGV_SETAUDIO_VALUE | MCI_WAIT, &p);
    return S_OK;
}
static HRESULT WINAPI ba_get_volume(IBasicAudio *s, LONG *v)
{
    if (!v)
        return E_POINTER;
    if (!G(s, ba)->dev)
        return E_NOTIMPL;
    *v = G(s, ba)->volume;
    return S_OK;
}
/* the balance is kept but both channels play at the same level (our choice) */
static HRESULT WINAPI ba_put_balance(IBasicAudio *s, LONG v)
{
    if (v < -10000 || v > 10000)
        return E_INVALIDARG;
    if (!G(s, ba)->dev)
        return E_NOTIMPL;
    G(s, ba)->balance = v;
    return S_OK;
}
static HRESULT WINAPI ba_get_balance(IBasicAudio *s, LONG *v)
{
    if (!v)
        return E_POINTER;
    if (!G(s, ba)->dev)
        return E_NOTIMPL;
    *v = G(s, ba)->balance;
    return S_OK;
}

static const IBasicAudioVtbl ba_vtbl = {
    ba_qi, ba_addref, ba_release, DISPATCH(IBasicAudio), .put_Volume = ba_put_volume, .get_Volume = ba_get_volume,
    .put_Balance = ba_put_balance, .get_Balance = ba_get_balance,
};

/* ------------------------------------------------------------------ new */

HRESULT graph_create(REFIID iid, void **out)
{
    struct graph *g = mem_alloc(sizeof *g);
    if (!g)
        return E_OUTOFMEMORY;
    g->gb.lpVtbl = (IGraphBuilderVtbl *)&gb_vtbl;
    g->mf.lpVtbl = (IMediaFilterVtbl *)&mf_vtbl;
    g->mc.lpVtbl = (IMediaControlVtbl *)&mc_vtbl;
    g->me.lpVtbl = (IMediaEventExVtbl *)&me_vtbl;
    g->ms.lpVtbl = (IMediaSeekingVtbl *)&ms_vtbl;
    g->mp.lpVtbl = (IMediaPositionVtbl *)&mp_vtbl;
    g->ba.lpVtbl = (IBasicAudioVtbl *)&ba_vtbl;
    g->vw.lpVtbl = (IVideoWindowVtbl *)&vw_vtbl;
    g->bv.lpVtbl = (IBasicVideoVtbl *)&bv_vtbl;
    g->ref = 1;
    InitializeCriticalSection(&g->cs);
    g->ev_handle = CreateEventA(NULL, TRUE, FALSE, NULL);
    g->complete = CreateEventA(NULL, TRUE, FALSE, NULL);
    g->state = State_Stopped;
    g->auto_show = 1;
    g->default_src = g->default_dst = 1;
    com_add();
    HRESULT r = gb_qi(&g->gb, iid, out);
    gb_release(&g->gb);
    return r;
}
