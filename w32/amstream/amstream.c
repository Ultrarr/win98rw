/* AMSTREAM.DLL for win98rw: DirectShow's multimedia streams
 * (CLSID_AMMultiMediaStream), private to each process at 70C00000h.
 *
 * The way DirectDraw games of 1997-1999 show a video: open the file into
 * an IAMMultiMediaStream, take its primary video stream as an
 * IDirectDrawMediaStream, make a sample on a surface of their own, run
 * the stream and call IDirectDrawStreamSample::Update in their loop; each
 * call waits for the next frame's time, draws it into the surface and
 * returns, MS_S_ENDOFSTREAM after the last one. The sound, asked for with
 * AMMSF_ADDDEFAULTRENDERER, plays by itself.
 *
 * Here the frames come from AVIFIL32 (IGetFrame), in the pixels of the
 * surface if the decompressor can make them, and are copied into it. A
 * palettized surface, another size or a format the decompressor does not
 * have go through the surface's DC and DrawDib. The sound is
 * the file's MCI avivideo device with its video off. The clock is the
 * tick count from SetState(STREAMSTATE_RUN), the sound started with it
 * (our choice). A sample's Update is always done when it returns, even
 * with SSUPDATE_ASYNC (it then sets the event as well). There is no
 * filter graph behind the stream (GetFilterGraph and GetFilter say
 * E_NOTIMPL) and no audio media stream to read samples from (our choices;
 * see docs/directx/video.md).
 *
 * Written from the DirectX Media SDK documentation of the multimedia
 * streaming interfaces; error codes the documentation leaves open follow
 * Wine's conformance tests (dlls/amstream/tests/amstream.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define COBJMACROS
#include "../lib/com.h"
#include "../lib/dib.h"
#include <stddef.h>
#include <ddraw.h>
#include <mmstream.h>
#include <amstream.h>
#include <ddstream.h>
#include <vfw.h>
#include <digitalv.h>
#include <vfwmsgs.h>

extern const GUID IID_IDirectDraw, IID_IDirectDrawSurface;

struct mms;

/* the primary video stream: lives and dies with its multimedia stream */
struct vstream {
    IDirectDrawMediaStream i;
    struct mms *m;
    int added;
    IDirectDraw *dd;
    DDPIXELFORMAT pf;           /* SetFormat's, or 0 bits for the display's */
};

struct mms {
    IAMMultiMediaStream i;
    LONG ref;
    CRITICAL_SECTION cs;
    int inited;
    struct vstream v;
    int audio;                  /* AMMSF_ADDDEFAULTRENDERER for the sound */
    /* the file */
    PAVIFILE file;
    PAVISTREAM vs;
    PGETFRAME gf;
    int bpp, r565;              /* the format asked of it: bits, 5-6-5; 0 its own */
    int noclock;                /* AMMSF_NOCLOCK: every frame, as soon as it is asked for */
    LONG frames, next;          /* frames, the next one an Update gives */
    DWORD rate, scale, length;  /* length in ms */
    int vw, vh;
    UINT snd;                   /* MCI device for the sound */
    /* the clock */
    STREAM_STATE state;
    DWORD base_ms, t0;
    HANDLE eos;
};

#define MMS(s) ((struct mms *)(s))
#define VS(s) ((struct vstream *)(s))

static DWORD now_ms(struct mms *m) { return m->state == STREAMSTATE_RUN ? m->base_ms + (GetTickCount() - m->t0) : m->base_ms; }
static DWORD frame_ms(struct mms *m, LONG k) { return m->rate ? (DWORD)((u64)k * m->scale * 1000 / m->rate) : 0; }
static LONG ms_frame(struct mms *m, DWORD ms) { return m->scale ? (LONG)((u64)ms * m->rate / ((u64)m->scale * 1000)) : 0; }
static STREAM_TIME st(DWORD ms) { return (STREAM_TIME)ms * 10000; }

/* --------------------------------------------------------------- sound */

static void snd_cmd(struct mms *m, UINT msg, DWORD f, void *p)
{
    if (m->snd)
        mciSendCommandA(m->snd, msg, f | MCI_WAIT, (DWORD_PTR)p);
}

static void snd_open(struct mms *m, const char *name)
{
    MCI_DGV_OPEN_PARMSA o = { 0 };
    o.lpstrElementName = (LPSTR)name;
    o.lpstrDeviceType = (LPSTR)"avivideo";
    if (mciSendCommandA(0, MCI_OPEN, MCI_OPEN_ELEMENT | MCI_OPEN_TYPE | MCI_WAIT, (DWORD_PTR)&o))
        return;
    m->snd = o.wDeviceID;
    MCI_DGV_SET_PARMS s = { 0 };
    s.dwTimeFormat = MCI_FORMAT_MILLISECONDS;
    snd_cmd(m, MCI_SET, MCI_SET_TIME_FORMAT, &s);
    snd_cmd(m, MCI_SET, MCI_SET_VIDEO | MCI_SET_OFF, &s);
}

/* the sound from the clock's place on, while running */
static void snd_sync(struct mms *m)
{
    if (!m->snd)
        return;
    MCI_GENERIC_PARMS g = { 0 };
    snd_cmd(m, MCI_STOP, 0, &g);
    if (m->state == STREAMSTATE_RUN && m->base_ms < m->length) {
        MCI_DGV_PLAY_PARMS p = { 0 };
        p.dwFrom = m->base_ms;
        mciSendCommandA(m->snd, MCI_PLAY, MCI_FROM, (DWORD_PTR)&p);
    }
}

/* ------------------------------------------------------------- samples */

struct sample {
    IDirectDrawStreamSample i;
    LONG ref;
    struct mms *m;
    IDirectDrawSurface *surf;
    RECT r;
    STREAM_TIME start, end;
    HDRAWDIB dd;
};
static const IDirectDrawStreamSampleVtbl sample_vtbl;

static const struct com_if sm_ifs[] = {
    { &IID_IStreamSample, 0 }, { &IID_IDirectDrawStreamSample, 0 }, { NULL, 0 },
};
static void sm_end(struct sample *p)
{
    if (p->dd)
        DrawDibClose(p->dd);
    IDirectDrawSurface_Release(p->surf);
    IAMMultiMediaStream_Release(&p->m->i);
}
COM_OBJECT(sm, IDirectDrawStreamSample, struct sample)
COM_GET(sm_stream, IDirectDrawStreamSample, IMediaStream *, com_ref(&((struct sample *)t)->m->v.i))
static HRESULT WINAPI sm_times(IDirectDrawStreamSample *s, STREAM_TIME *a, STREAM_TIME *b, STREAM_TIME *c)
{
    struct sample *p = (struct sample *)s;
    if (a)
        *a = p->start;
    if (b)
        *b = p->end;
    if (c)
        *c = st(now_ms(p->m));
    return S_OK;
}
static HRESULT WINAPI sm_set_times(IDirectDrawStreamSample *s, const STREAM_TIME *a, const STREAM_TIME *b)
{
    return MS_E_INVALIDSTREAMTYPE;      /* a read stream sets its own */
}

/* whether we copy such pixels: 16 (5-5-5 or 5-6-5), 24 and 32 bits, blue lowest */
static int plain_rgb(const DDPIXELFORMAT *f)
{
    if (!(f->dwFlags & DDPF_RGB) || f->dwFlags & (DDPF_PALETTEINDEXED1 | DDPF_PALETTEINDEXED2 | DDPF_PALETTEINDEXED4 | DDPF_PALETTEINDEXED8))
        return 0;
    if (f->dwRGBBitCount == 16)
        return f->dwBBitMask == 0x1F && (f->dwGBitMask == 0x7E0 || f->dwGBitMask == 0x3E0);
    return (f->dwRGBBitCount == 24 || f->dwRGBBitCount == 32) && f->dwBBitMask == 0xFF && f->dwRBitMask == 0xFF0000;
}

/* the frames in pixels of the format f, or in the decompressor's own (NULL,
 * or if it cannot): 0 if there are none any more */
static int set_format(struct mms *m, const DDPIXELFORMAT *f)
{
    struct { BITMAPINFOHEADER h; DWORD mask[3]; } want = { .h = { .biSize = sizeof want.h, .biWidth = m->vw, .biHeight = m->vh, .biPlanes = 1 } };
    m->bpp = f ? (int)f->dwRGBBitCount : 0;
    m->r565 = f && f->dwRGBBitCount == 16 && f->dwGBitMask == 0x7E0;
    if (f) {
        want.h.biBitCount = (WORD)f->dwRGBBitCount;
        if (m->r565) {
            want.h.biCompression = BI_BITFIELDS;
            want.mask[0] = 0xF800, want.mask[1] = 0x7E0, want.mask[2] = 0x1F;
        }
        if (m->gf->lpVtbl->SetFormat(m->gf, &want.h, NULL, 0, 0, -1, -1) == AVIERR_OK)
            return 1;
    }
    return m->gf->lpVtbl->SetFormat(m->gf, NULL, NULL, 0, 0, -1, -1) == AVIERR_OK;
}

static const BYTE *dib_bits(const BITMAPINFOHEADER *bi)
{
    return (const BYTE *)bi + bi->biSize + dib_colours(bi) * sizeof(RGBQUAD);
}

/* the frame copied into the surface, of the same format and size; 0: not possible */
static int copy(struct sample *p, const BITMAPINFOHEADER *bi)
{
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (FAILED(IDirectDrawSurface_Lock(p->surf, &p->r, &d, DDLOCK_WAIT | DDLOCK_WRITEONLY, NULL)))
        return 0;
    int n = bi->biWidth * bi->biBitCount / 8, pitch = dib_pitch(bi->biWidth, bi->biBitCount), h = iabs(bi->biHeight);
    const BYTE *from = dib_bits(bi);
    BYTE *to = d.lpSurface;
    if (bi->biHeight > 0)
        from += (h - 1) * pitch, pitch = -pitch;
    for (int y = 0; y < h; y++, from += pitch, to += d.lPitch)
        memcpy(to, from, (unsigned)n);
    IDirectDrawSurface_Unlock(p->surf, d.lpSurface);
    return 1;
}

/* the frame into the sample's rectangle of its surface */
static HRESULT draw(struct sample *p, LONG k)
{
    struct mms *m = p->m;
    DDPIXELFORMAT f;
    memset(&f, 0, sizeof f);
    f.dwSize = sizeof f;
    int same = p->r.right - p->r.left == m->vw && p->r.bottom - p->r.top == m->vh &&
               SUCCEEDED(IDirectDrawSurface_GetPixelFormat(p->surf, &f)) && plain_rgb(&f);
    int r565 = same && f.dwRGBBitCount == 16 && f.dwGBitMask == 0x7E0;
    if (same && (m->bpp != (int)f.dwRGBBitCount || m->r565 != r565) && !set_format(m, &f))
        return E_FAIL;
    BITMAPINFOHEADER *bi = AVIStreamGetFrame(m->gf, k);
    if (!bi)
        return E_FAIL;
    if (same && bi->biBitCount == f.dwRGBBitCount && (bi->biCompression == BI_BITFIELDS) == r565 && copy(p, bi))
        return S_OK;
    HDC dc;
    HRESULT r = IDirectDrawSurface_GetDC(p->surf, &dc);
    if (FAILED(r))
        return r;
    if (!p->dd)
        p->dd = DrawDibOpen();
    DrawDibDraw(p->dd, dc, p->r.left, p->r.top, p->r.right - p->r.left, p->r.bottom - p->r.top, bi,
                (BYTE *)dib_bits(bi), 0, 0, bi->biWidth, iabs(bi->biHeight), 0);
    IDirectDrawSurface_ReleaseDC(p->surf, dc);
    return S_OK;
}

static HRESULT WINAPI sm_update(IDirectDrawStreamSample *s, DWORD f, HANDLE ev, PAPCFUNC apc, DWORD_PTR data)
{
    struct sample *p = (struct sample *)s;
    struct mms *m = p->m;
    if (f & ~(SSUPDATE_ASYNC | SSUPDATE_CONTINUOUS) || (apc && ev))
        return E_INVALIDARG;
    if (apc)
        return E_NOTIMPL;               /* no APCs in the kernel (our choice) */
    if (m->state != STREAMSTATE_RUN)
        return MS_E_NOTRUNNING;
    EnterCriticalSection(&m->cs);
    LONG k = m->next, late = m->gf && !m->noclock ? ms_frame(m, now_ms(m)) : 0;
    if (late > k)
        k = late;                       /* frames whose time has gone are left out */
    if (!m->gf || k >= m->frames) {
        m->next = m->frames;
        SetEvent(m->eos);
        LeaveCriticalSection(&m->cs);
        if (ev)
            SetEvent(ev);
        return MS_S_ENDOFSTREAM;
    }
    m->next = k + 1;
    LeaveCriticalSection(&m->cs);
    DWORD due = frame_ms(m, k);
    while (!m->noclock && m->state == STREAMSTATE_RUN && now_ms(m) < due) {
        DWORD left = due - now_ms(m);
        Sleep(left > 50 ? 40 : left > 1 ? left - 1 : 1);
    }
    EnterCriticalSection(&m->cs);
    HRESULT r = draw(p, k);
    LeaveCriticalSection(&m->cs);
    p->start = st(due);
    p->end = st(frame_ms(m, k + 1));
    if (ev)
        SetEvent(ev);
    return FAILED(r) ? r : S_OK;
}
static HRESULT WINAPI sm_status(IDirectDrawStreamSample *s, DWORD f, DWORD ms) { return S_OK; }
static HRESULT WINAPI sm_surface(IDirectDrawStreamSample *s, IDirectDrawSurface **out, RECT *r)
{
    struct sample *p = (struct sample *)s;
    if (out)
        *out = com_ref(p->surf);
    if (r)
        *r = p->r;
    return S_OK;
}
static HRESULT WINAPI sm_set_rect(IDirectDrawStreamSample *s, const RECT *r)
{
    if (!r)
        return E_POINTER;
    if (r->right <= r->left || r->bottom <= r->top)
        return E_INVALIDARG;
    ((struct sample *)s)->r = *r;
    return S_OK;
}
static const IDirectDrawStreamSampleVtbl sample_vtbl = {
    sm_qi, sm_addref, sm_release, sm_stream, sm_times, sm_set_times, sm_update, sm_status, sm_surface, sm_set_rect,
};

/* ---------------------------------------------------------- video stream */

static const struct com_if vs_ifs[] = {
    { &IID_IMediaStream, 0 }, { &IID_IDirectDrawMediaStream, 0 }, { NULL, 0 },
};
/* its references are the multimedia stream's */
static HRESULT WINAPI vs_qi(IDirectDrawMediaStream *s, REFIID iid, void **out)
{
    return com_query(s, &VS(s)->m->ref, vs_ifs, iid, out);
}
static ULONG WINAPI vs_addref(IDirectDrawMediaStream *s) { return IAMMultiMediaStream_AddRef(&VS(s)->m->i); }
static ULONG WINAPI vs_release(IDirectDrawMediaStream *s) { return IAMMultiMediaStream_Release(&VS(s)->m->i); }
COM_GET(vs_mms, IDirectDrawMediaStream, IMultiMediaStream *, com_ref(&VS(t)->m->i))
static HRESULT WINAPI vs_info(IDirectDrawMediaStream *s, MSPID *id, STREAM_TYPE *t)
{
    if (id)
        *id = MSPID_PrimaryVideo;
    if (t)
        *t = STREAMTYPE_READ;
    return S_OK;
}
static HRESULT WINAPI vs_same(IDirectDrawMediaStream *s, IMediaStream *o, DWORD f) { return E_NOTIMPL; }
static HRESULT WINAPI vs_shared(IDirectDrawMediaStream *s, IStreamSample *e, DWORD f, IStreamSample **out)
{
    if (out)
        *out = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI vs_eos(IDirectDrawMediaStream *s, DWORD f) { return MS_E_INVALIDSTREAMTYPE; }

/* the display's pixel format, or SetFormat's */
static void pixel_format(struct vstream *v, DDPIXELFORMAT *pf)
{
    if (v->pf.dwRGBBitCount) {
        *pf = v->pf;
        return;
    }
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (v->dd && SUCCEEDED(IDirectDraw_GetDisplayMode(v->dd, &d))) {
        *pf = d.ddpfPixelFormat;
        return;
    }
    memset(pf, 0, sizeof *pf);
    pf->dwSize = sizeof *pf;
    pf->dwFlags = DDPF_RGB;
    pf->dwRGBBitCount = 32;
    pf->dwRBitMask = 0xff0000, pf->dwGBitMask = 0xff00, pf->dwBBitMask = 0xff;
}

static void desc_of(struct vstream *v, DDSURFACEDESC *d)
{
    DWORD size = d->dwSize;
    memset(d, 0, size);
    d->dwSize = size;
    d->dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_CAPS;
    d->dwWidth = (DWORD)v->m->vw;
    d->dwHeight = (DWORD)v->m->vh;
    d->ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
    pixel_format(v, &d->ddpfPixelFormat);
}

static HRESULT WINAPI vs_get_format(IDirectDrawMediaStream *s, DDSURFACEDESC *cur, IDirectDrawPalette **pal,
                                    DDSURFACEDESC *want, DWORD *flags)
{
    struct vstream *v = VS(s);
    if (!v->m->vs)
        return MS_E_NOSTREAM;
    if ((cur && cur->dwSize < sizeof *cur) || (want && want->dwSize < sizeof *want))
        return E_INVALIDARG;
    if (cur)
        desc_of(v, cur);
    if (want)
        desc_of(v, want);
    if (pal)
        *pal = NULL;
    if (flags)
        *flags = 0;
    return S_OK;
}
static HRESULT WINAPI vs_set_format(IDirectDrawMediaStream *s, const DDSURFACEDESC *d, IDirectDrawPalette *pal)
{
    struct vstream *v = VS(s);
    if (!d)
        return E_POINTER;
    if (d->dwSize < sizeof *d)
        return E_INVALIDARG;
    if (d->dwFlags & DDSD_WIDTH && v->m->vs && (int)d->dwWidth != v->m->vw)
        return DDERR_INVALIDSURFACETYPE;
    if (d->dwFlags & DDSD_HEIGHT && v->m->vs && (int)d->dwHeight != v->m->vh)
        return DDERR_INVALIDSURFACETYPE;
    if (d->dwFlags & DDSD_PIXELFORMAT) {
        if (!(d->ddpfPixelFormat.dwFlags & DDPF_RGB))
            return DDERR_INVALIDSURFACETYPE;
        v->pf = d->ddpfPixelFormat;
    }
    return S_OK;
}
static HRESULT WINAPI vs_get_dd(IDirectDrawMediaStream *s, IDirectDraw **out)
{
    struct vstream *v = VS(s);
    if (!out)
        return E_POINTER;
    if (!v->dd) {
        if (FAILED(DirectDrawCreate(NULL, &v->dd, NULL))) {
            *out = NULL;
            return E_FAIL;
        }
        /* only our own: the program's object keeps its exclusive mode */
        IDirectDraw_SetCooperativeLevel(v->dd, NULL, DDSCL_NORMAL);
    }
    *out = com_ref(v->dd);
    return S_OK;
}
static HRESULT WINAPI vs_set_dd(IDirectDrawMediaStream *s, IDirectDraw *dd)
{
    com_set(&VS(s)->dd, dd);
    return S_OK;
}

static HRESULT WINAPI vs_create_sample(IDirectDrawMediaStream *s, IDirectDrawSurface *surf, const RECT *r, DWORD f,
                                       IDirectDrawStreamSample **out)
{
    struct vstream *v = VS(s);
    struct mms *m = v->m;
    if (!out)
        return E_POINTER;
    *out = NULL;
    DDSURFACEDESC d;
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    if (surf) {
        IDirectDrawSurface_AddRef(surf);
    } else {                            /* a surface of our own, the video's size */
        if (!m->vs)
            return MS_E_NOSTREAM;
        IDirectDraw *dd;
        if (FAILED(vs_get_dd(s, &dd)))
            return E_FAIL;
        desc_of(v, &d);
        HRESULT hr = IDirectDraw_CreateSurface(dd, &d, &surf, NULL);
        IDirectDraw_Release(dd);
        if (FAILED(hr))
            return hr;
    }
    memset(&d, 0, sizeof d);
    d.dwSize = sizeof d;
    IDirectDrawSurface_GetSurfaceDesc(surf, &d);
    RECT whole = { 0, 0, m->vs ? m->vw : (LONG)d.dwWidth, m->vs ? m->vh : (LONG)d.dwHeight };
    if (r && (r->left < 0 || r->top < 0 || r->right > (LONG)d.dwWidth || r->bottom > (LONG)d.dwHeight ||
              r->right <= r->left || r->bottom <= r->top)) {
        IDirectDrawSurface_Release(surf);
        return E_INVALIDARG;
    }
    struct sample *p = mem_alloc(sizeof *p);
    if (!p) {
        IDirectDrawSurface_Release(surf);
        return E_OUTOFMEMORY;
    }
    p->i.lpVtbl = (IDirectDrawStreamSampleVtbl *)&sample_vtbl;
    p->ref = 1;
    p->m = m;
    p->surf = surf;
    p->r = r ? *r : whole;
    IAMMultiMediaStream_AddRef(&m->i);
    com_add();
    *out = &p->i;
    return S_OK;
}
static HRESULT WINAPI vs_alloc(IDirectDrawMediaStream *s, DWORD f, IStreamSample **out)
{
    return vs_create_sample(s, NULL, NULL, 0, (IDirectDrawStreamSample **)out);
}
static HRESULT WINAPI vs_frame_time(IDirectDrawMediaStream *s, STREAM_TIME *t)
{
    struct mms *m = VS(s)->m;
    if (!t)
        return E_POINTER;
    if (!m->vs)
        return MS_E_NOSTREAM;
    *t = m->rate ? (STREAM_TIME)((u64)m->scale * 10000000 / m->rate) : 0;
    return S_OK;
}

static const IDirectDrawMediaStreamVtbl vstream_vtbl = {
    vs_qi, vs_addref, vs_release, vs_mms, vs_info, vs_same,
    (HRESULT(WINAPI *)(IDirectDrawMediaStream *, DWORD, IStreamSample **))vs_alloc, vs_shared, vs_eos,
    vs_get_format, vs_set_format, vs_get_dd, vs_set_dd, vs_create_sample, vs_frame_time,
};

/* ------------------------------------------------------ multimedia stream */

static void close_file(struct mms *m)
{
    if (m->snd) {
        MCI_GENERIC_PARMS g = { 0 };
        snd_cmd(m, MCI_CLOSE, 0, &g);
        m->snd = 0;
    }
    if (m->gf)
        AVIStreamGetFrameClose(m->gf);
    if (m->vs)
        AVIStreamRelease(m->vs);
    if (m->file)
        AVIFileRelease(m->file);
    m->gf = NULL, m->vs = NULL, m->file = NULL;
}

static const struct com_if m_ifs[] = {
    { &IID_IMultiMediaStream, 0 }, { &IID_IAMMultiMediaStream, 0 }, { NULL, 0 },
};
static void m_end(struct mms *m)
{
    m->state = STREAMSTATE_STOP;
    close_file(m);
    AVIFileExit();
    com_drop(m->v.dd);
    CloseHandle(m->eos);
    DeleteCriticalSection(&m->cs);
}
COM_OBJECT(m, IAMMultiMediaStream, struct mms)

static HRESULT WINAPI m_info(IAMMultiMediaStream *s, DWORD *f, STREAM_TYPE *t)
{
    if (f)
        *f = MMSSF_HASCLOCK | MMSSF_SUPPORTSEEK;
    if (t)
        *t = STREAMTYPE_READ;
    return S_OK;
}
static HRESULT WINAPI m_stream(IAMMultiMediaStream *s, REFMSPID id, IMediaStream **out)
{
    struct mms *m = MMS(s);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (!same_guid(id, &MSPID_PrimaryVideo) || !m->v.added)
        return MS_E_NOSTREAM;
    *out = com_ref(&m->v.i);
    return S_OK;
}
static HRESULT WINAPI m_enum(IAMMultiMediaStream *s, LONG i, IMediaStream **out)
{
    struct mms *m = MMS(s);
    if (!out)
        return E_POINTER;
    *out = NULL;
    if (i != 0 || !m->v.added)
        return S_FALSE;
    *out = com_ref(&m->v.i);
    return S_OK;
}
COM_GET(m_get_state, IAMMultiMediaStream, STREAM_STATE, MMS(t)->state)
static HRESULT WINAPI m_set_state(IAMMultiMediaStream *s, STREAM_STATE n)
{
    struct mms *m = MMS(s);
    if (n != STREAMSTATE_RUN && n != STREAMSTATE_STOP)
        return E_INVALIDARG;
    if (!m->inited)
        return MS_E_NOTINIT;
    HOLD(&m->cs);
    if (n != m->state) {
        if (n == STREAMSTATE_STOP)
            m->base_ms = now_ms(m);
        m->t0 = GetTickCount();
        m->state = n;
        snd_sync(m);
    }
    return S_OK;
}
COM_GET(m_time, IAMMultiMediaStream, STREAM_TIME, st(now_ms(MMS(t))))
static HRESULT WINAPI m_duration(IAMMultiMediaStream *s, STREAM_TIME *t)
{
    struct mms *m = MMS(s);
    if (!t)
        return E_POINTER;
    if (!m->file) {
        *t = 0;
        return S_FALSE;
    }
    *t = st(m->length);
    return S_OK;
}
static HRESULT WINAPI m_seek(IAMMultiMediaStream *s, STREAM_TIME t)
{
    struct mms *m = MMS(s);
    if (!m->file)
        return MS_E_NOSTREAM;
    HOLD(&m->cs);
    m->base_ms = t <= 0 ? 0 : t / 10000 > m->length ? m->length : (DWORD)(t / 10000);
    m->t0 = GetTickCount();
    m->next = ms_frame(m, m->base_ms);
    if (frame_ms(m, m->next) < m->base_ms)
        m->next++;
    ResetEvent(m->eos);
    snd_sync(m);
    return S_OK;
}
COM_GET(m_eos_handle, IAMMultiMediaStream, HANDLE, MMS(t)->eos)
static HRESULT WINAPI m_init(IAMMultiMediaStream *s, STREAM_TYPE t, DWORD f, IGraphBuilder *g)
{
    struct mms *m = MMS(s);
    if (t != STREAMTYPE_READ)
        return E_NOTIMPL;           /* reading only (our choice) */
    if (m->inited)
        return E_FAIL;
    m->inited = 1;
    return S_OK;
}
static HRESULT WINAPI m_graph(IAMMultiMediaStream *s, IGraphBuilder **g)
{
    if (!g)
        return E_POINTER;
    *g = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI m_filter(IAMMultiMediaStream *s, IMediaStreamFilter **f)
{
    if (!f)
        return E_POINTER;
    *f = NULL;
    return E_NOTIMPL;
}
static HRESULT WINAPI m_add(IAMMultiMediaStream *s, IUnknown *obj, const MSPID *id, DWORD f, IMediaStream **out)
{
    struct mms *m = MMS(s);
    if (out)
        *out = NULL;
    if (!m->inited)
        IAMMultiMediaStream_Initialize(s, STREAMTYPE_READ, 0, NULL);
    if (!id)
        return E_POINTER;
    if (same_guid(id, &MSPID_PrimaryAudio)) {
        if (!(f & AMMSF_ADDDEFAULTRENDERER))
            return E_NOTIMPL;       /* no audio media stream (our choice) */
        if (m->audio)
            return MS_E_PURPOSEID;
        m->audio = 1;
        return S_OK;
    }
    if (!same_guid(id, &MSPID_PrimaryVideo) || f & AMMSF_ADDDEFAULTRENDERER)
        return E_NOTIMPL;
    if (m->v.added)
        return MS_E_PURPOSEID;
    if (obj) {
        IDirectDraw *dd;
        if (FAILED(IUnknown_QueryInterface(obj, &IID_IDirectDraw, (void **)&dd)))
            return E_INVALIDARG;
        m->v.dd = dd;
    }
    m->v.added = 1;
    if (out)
        *out = com_ref(&m->v.i);
    return S_OK;
}

static HRESULT WINAPI m_open(IAMMultiMediaStream *s, LPCWSTR wname, DWORD f)
{
    struct mms *m = MMS(s);
    char name[MAX_PATH];
    if (!wname)
        return E_POINTER;
    if (!m->inited)
        IAMMultiMediaStream_Initialize(s, STREAMTYPE_READ, 0, NULL);
    if (m->file)
        return MS_E_SOURCEALREADYDEFINED;
    if (!WideCharToMultiByte(CP_ACP, 0, wname, -1, name, sizeof name, NULL, NULL))
        return E_INVALIDARG;
    if (GetFileAttributesA(name) == INVALID_FILE_ATTRIBUTES)
        return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    if (AVIFileOpenA(&m->file, name, OF_READ, NULL)) {
        m->file = NULL;
        return VFW_E_UNSUPPORTED_STREAM;
    }
    AVIFILEINFOA fi;
    if (AVIFileInfoA(m->file, &fi, sizeof fi) == 0)
        m->length = fi.dwRate ? (DWORD)((u64)fi.dwLength * fi.dwScale * 1000 / fi.dwRate) : 0;
    int render = (f & AMMSF_RENDERTYPEMASK) != AMMSF_NORENDER;
    if (render && m->v.added && AVIFileGetStream(m->file, &m->vs, streamtypeVIDEO, 0) == 0) {
        AVISTREAMINFOA si;
        AVIStreamInfoA(m->vs, &si, sizeof si);
        m->rate = si.dwRate, m->scale = si.dwScale;
        m->frames = AVIStreamLength(m->vs);
        m->vw = si.rcFrame.right - si.rcFrame.left;
        m->vh = si.rcFrame.bottom - si.rcFrame.top;
        m->gf = AVIStreamGetFrameOpen(m->vs, NULL);
        if (!m->gf) {
            close_file(m);
            return VFW_E_UNSUPPORTED_STREAM;
        }
    }
    PAVISTREAM as;
    if (render && (m->audio || (f & AMMSF_RENDERTYPEMASK) == AMMSF_RENDERALLSTREAMS) &&
        AVIFileGetStream(m->file, &as, streamtypeAUDIO, 0) == 0) {
        AVIStreamRelease(as);
        snd_open(m, name);
    }
    m->next = 0;
    m->base_ms = 0;
    m->noclock = (f & AMMSF_NOCLOCK) != 0;
    if (f & AMMSF_RUN)
        IAMMultiMediaStream_SetState(s, STREAMSTATE_RUN);
    return S_OK;
}
static HRESULT WINAPI m_moniker(IAMMultiMediaStream *s, IBindCtx *b, IMoniker *mk, DWORD f) { return E_NOTIMPL; }
static HRESULT WINAPI m_render(IAMMultiMediaStream *s, DWORD f) { return MMS(s)->file ? S_OK : E_NOTIMPL; }

static const IAMMultiMediaStreamVtbl mms_vtbl = {
    m_qi, m_addref, m_release, m_info, m_stream, m_enum, m_get_state, m_set_state, m_time, m_duration,
    m_seek, m_eos_handle, m_init, m_graph, m_filter, m_add, m_open, m_moniker, m_render,
};

static HRESULT mms_create(REFIID iid, void **out)
{
    struct mms *m = mem_alloc(sizeof *m);
    if (!m)
        return E_OUTOFMEMORY;
    m->i.lpVtbl = (IAMMultiMediaStreamVtbl *)&mms_vtbl;
    m->ref = 1;
    m->v.i.lpVtbl = (IDirectDrawMediaStreamVtbl *)&vstream_vtbl;
    m->v.m = m;
    InitializeCriticalSection(&m->cs);
    m->eos = CreateEventA(NULL, TRUE, FALSE, NULL);
    m->state = STREAMSTATE_STOP;
    AVIFileInit();
    com_add();
    HRESULT r = m_qi(&m->i, iid, out);
    m_release(&m->i);
    return r;
}

/* ------------------------------------------------------- the COM server */

const struct com_class com_classes[] = {
    COM_CLASS(&CLSID_AMMultiMediaStream, mms_create, .name = "MMStream Class"),
};
const unsigned com_nclasses = 1;

EXPORT HRESULT WINAPI DllRegisterServer(void) { return com_register(); }
EXPORT HRESULT WINAPI DllUnregisterServer(void) { return com_unregister(); }
EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
