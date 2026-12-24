/* QUARTZ.DLL for win98rw: the filter graph manager (docs/directx/video.md).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef QUARTZ_H
#define QUARTZ_H
#define COBJMACROS
#include "../lib/com.h"
#include <stddef.h>
#include <dshow.h>
#include <digitalv.h>

#define MAX_EVENTS 32

/* One filter graph manager: the interfaces a program asks the graph for,
 * over one MCI device that plays the file RenderFile gave it. */
struct graph {
    IGraphBuilder gb;
    IMediaFilter mf;
    IMediaControl mc;
    IMediaEventEx me;
    IMediaSeeking ms;
    IMediaPosition mp;
    IBasicAudio ba;
    IVideoWindow vw;
    IBasicVideo bv;
    LONG ref;
    CRITICAL_SECTION cs;

    /* the file */
    UINT dev;                   /* MCI device ID, 0 = nothing rendered */
    int video;                  /* it has a picture (avivideo) */
    int vw_src, vh_src;         /* the picture's size */
    DWORD length;               /* ms */
    DWORD frame_us;             /* time of one frame, microseconds */
    WCHAR name[MAX_PATH];

    /* playing */
    OAFilterState state;
    DWORD stop_ms;              /* where a run ends */
    int done;                   /* the run reached stop_ms (EC_COMPLETE sent) */
    long volume, balance;       /* IBasicAudio, hundredths of a dB */

    /* events: a manual-reset event set while the queue holds any */
    struct { long code; LONG_PTR p1, p2; } ev[MAX_EVENTS];
    int nev;
    HANDLE ev_handle, complete;
    HWND notify_wnd;            /* IMediaEventEx::SetNotifyWindow */
    long notify_msg;
    LONG_PTR notify_data;
    long notify_flags;
    DWORD no_default;           /* CancelDefaultHandling: bit 0 EC_COMPLETE */

    /* the thread that takes MCI's notifications */
    HANDLE thread;
    DWORD thread_id;
    HWND mci_wnd;
    HANDLE thread_ready;

    /* the video window (window.c) */
    HWND wnd;
    HWND owner, drain;
    long style, exstyle;
    int auto_show, full;
    RECT keep_rect;             /* before full screen mode */
    long keep_style;
    HWND keep_owner;
    RECT src, dst;              /* source and destination, left/top/width/height */
    int default_src, default_dst;
    int cursor_hidden;
    COLORREF border;
};

#define G(p, f) OBJ(struct graph, f, p)

extern IMAGE_DOS_HEADER __ImageBase;
#define MODULE ((HINSTANCE)&__ImageBase)

/* mapper.c */
HRESULT mapper_create(REFIID iid, void **out);

/* graph.c */
HRESULT graph_create(REFIID iid, void **out);
void graph_event(struct graph *g, long code, LONG_PTR p1, LONG_PTR p2);
MCIERROR graph_mci(struct graph *g, UINT m, DWORD f, void *p);

/* window.c */
extern const IVideoWindowVtbl vw_vtbl;
extern const IBasicVideoVtbl bv_vtbl;
HRESULT window_create(struct graph *g);
void window_show(struct graph *g);
void window_destroy(struct graph *g);

/* IDispatch for the automation interfaces: no type information */
HRESULT WINAPI disp_count(void *self, UINT *n);
HRESULT WINAPI disp_info(void *self, UINT i, LCID l, ITypeInfo **t);
HRESULT WINAPI disp_ids(void *self, REFIID iid, LPOLESTR *names, UINT n, LCID l, DISPID *ids);
HRESULT WINAPI disp_invoke(void *self, DISPID id, REFIID iid, LCID l, WORD f, DISPPARAMS *p, VARIANT *r, EXCEPINFO *e,
                           UINT *a);
#define DISPATCH(T)                                                                      \
    .GetTypeInfoCount = (HRESULT(WINAPI *)(T *, UINT *))disp_count,                      \
    .GetTypeInfo = (HRESULT(WINAPI *)(T *, UINT, LCID, ITypeInfo **))disp_info,          \
    .GetIDsOfNames = (HRESULT(WINAPI *)(T *, REFIID, LPOLESTR *, UINT, LCID, DISPID *))disp_ids, \
    .Invoke = (HRESULT(WINAPI *)(T *, DISPID, REFIID, LCID, WORD, DISPPARAMS *, VARIANT *, EXCEPINFO *, UINT *))disp_invoke

#endif
