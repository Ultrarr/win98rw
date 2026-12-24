/* Adapter helpers shared by the D3D8 and D3D9 front ends. Include after
 * the DLL's own SDK header so presentation parameters have the right layout.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef D3DC_ADAPTER_H
#define D3DC_ADAPTER_H

static int display_fmt(DWORD f);    /* each version accepts different display formats */

#define MAX_MODES 256
static struct be_mode modes[MAX_MODES];

static UINT load_modes(void)
{
    static int count;
    if (!count)
        count = be_modes(modes, MAX_MODES);
    return (UINT)count;
}

/* A mode's 16-bit format says little: SetDisplayMode takes a depth, and
 * the back end converts to the format the screen has. So a mode of either
 * serves both, as Microsoft documents for EnumAdapterModes. */
static int mode_serves(const struct be_mode *m, DWORD f)
{
    return m->fmt == f || ((f == D3DFMT_R5G6B5 || f == D3DFMT_X1R5G5B5) &&
                           (m->fmt == D3DFMT_R5G6B5 || m->fmt == D3DFMT_X1R5G5B5));
}

/* a full-screen device of this display format can be created */
static int full_screen_fmt(DWORD f)
{
    if (!display_fmt(f))
        return 0;
    for (UINT i = 0, n = load_modes(); i < n; i++)
        if (mode_serves(&modes[i], f))
            return 1;
    return 0;
}

/* a device of this display format can be created, full screen or in a window */
static int adapter_fmt(DWORD f)
{
    struct be_mode m;
    return full_screen_fmt(f) || (display_fmt(f) && be_desktop(&m) && m.fmt == f);
}

static HRESULT copy_mode(D3DDISPLAYMODE *out, const struct be_mode *m)
{
    out->Width = m->w;
    out->Height = m->h;
    out->RefreshRate = m->refresh;
    out->Format = m->fmt ? (D3DFORMAT)m->fmt : D3DFMT_P8;
    return D3D_OK;
}

static HRESULT adapter_desktop(UINT a, D3DDISPLAYMODE *out)
{
    struct be_mode m;
    if (a || !out)
        return D3DERR_INVALIDCALL;
    if (!be_desktop(&m))
        return D3DERR_NOTAVAILABLE;
    return copy_mode(out, &m);
}

static DWORD display_for_back(DWORD back)
{
    if (back == D3DFMT_A8R8G8B8)
        return D3DFMT_X8R8G8B8;
    if (back == D3DFMT_A1R5G5B5)
        return D3DFMT_X1R5G5B5;
    return back;
}

static int back_ok(DWORD disp, DWORD back)
{
    return back == disp || display_for_back(back) == disp;
}

static HRESULT check_device_type(UINT a, D3DDEVTYPE t, D3DFORMAT disp, D3DFORMAT back, WINBOOL windowed)
{
    if (a)
        return D3DERR_INVALIDCALL;
    struct be_caps c;
    if (t != D3DDEVTYPE_HAL || !be_get_caps(&c) || !display_fmt(disp) || !back_ok(disp, back))
        return D3DERR_NOTAVAILABLE;
    if (windowed) {
        struct be_mode m;
        if (!be_desktop(&m) || m.fmt != (DWORD)disp)
            return D3DERR_NOTAVAILABLE;
    } else if (!full_screen_fmt(disp))
        return D3DERR_NOTAVAILABLE;     /* a GD5429 has no mode of 32 bits */
    return D3D_OK;
}

static HRESULT check_vertex_processing(DWORD flags)
{
    DWORD vp = flags & (D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_HARDWARE_VERTEXPROCESSING |
                        D3DCREATE_MIXED_VERTEXPROCESSING);
    if (vp != D3DCREATE_SOFTWARE_VERTEXPROCESSING && vp != D3DCREATE_HARDWARE_VERTEXPROCESSING &&
        vp != D3DCREATE_MIXED_VERTEXPROCESSING)
        return D3DERR_INVALIDCALL;
    if (vp != D3DCREATE_SOFTWARE_VERTEXPROCESSING) {
        struct be_caps c;
        if (!be_get_caps(&c) || !(c.dev_caps & D3DDEVCAPS_HWTRANSFORMANDLIGHT)) {
            DCTRACE("CreateDevice: no hardware vertex processing (flags %x)\n", (unsigned)flags);
            return D3DERR_INVALIDCALL;
        }
    }
    return D3D_OK;
}

static HRESULT setup_backbuffer(D3DPRESENT_PARAMETERS *pp, HWND focus, DWORD flags, D3DSWAPEFFECT max_swap,
                                struct be_params *p)
{
    memset(p, 0, sizeof *p);
    p->focus = focus;
    p->hwnd = pp->hDeviceWindow ? pp->hDeviceWindow : focus;
    p->windowed = pp->Windowed != 0;
    if (!p->hwnd)
        return D3DERR_INVALIDCALL;
    if (pp->BackBufferCount > 3 || pp->MultiSampleType != D3DMULTISAMPLE_NONE ||
        pp->SwapEffect < D3DSWAPEFFECT_DISCARD || pp->SwapEffect > max_swap)
        return D3DERR_INVALIDCALL;
    if (p->windowed) {
        struct be_mode m;
        if (!be_desktop(&m))
            return D3DERR_NOTAVAILABLE;
        RECT r = { 0 };
        GetClientRect(p->hwnd, &r);
        if (!pp->BackBufferWidth)
            pp->BackBufferWidth = r.right > 0 ? (UINT)r.right : 1;
        if (!pp->BackBufferHeight)
            pp->BackBufferHeight = r.bottom > 0 ? (UINT)r.bottom : 1;
        if (pp->BackBufferFormat == D3DFMT_UNKNOWN)
            pp->BackBufferFormat = (D3DFORMAT)m.fmt;
        if (!m.fmt || !back_ok(m.fmt, pp->BackBufferFormat))
            return D3DERR_NOTAVAILABLE;     /* an 8-bit desktop cannot take a windowed device */
        p->fmt = m.fmt;
    } else {
        if (!pp->BackBufferWidth || !pp->BackBufferHeight)
            return D3DERR_INVALIDCALL;
        DWORD disp = display_for_back(pp->BackBufferFormat);
        if (!display_fmt(disp))
            return D3DERR_INVALIDCALL;
        p->fmt = disp;
        p->refresh = pp->FullScreen_RefreshRateInHz;
    }
    if (!pp->BackBufferCount)
        pp->BackBufferCount = 1;
    p->w = pp->BackBufferWidth;
    p->h = pp->BackBufferHeight;
    p->backbuffers = (int)pp->BackBufferCount;
    p->lockable = (pp->Flags & D3DPRESENTFLAG_LOCKABLE_BACKBUFFER) != 0;
    p->multithread = (flags & D3DCREATE_MULTITHREADED) != 0;
    p->fpu_preserve = (flags & D3DCREATE_FPU_PRESERVE) != 0;
    return D3D_OK;
}

#endif
