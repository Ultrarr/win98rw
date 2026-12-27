/* D3DIM.DLL for win98rw: the DrawPrimitives2 command buffer.
 *
 * State changes become D3DDP2OP_RENDERSTATE / TEXTURESTAGESTATE commands
 * (only when the value the driver has differs), viewports and clears their
 * own commands; pipe.c adds the primitives. pipe_flush sends the buffer
 * with the vertices to the driver's DrawPrimitives2, or, for a driver from
 * before it, has legacy.c send what waits.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but states and draw calls come by the thousand */
#include "pipe.h"

void pipe_init(struct device *d)
{
    d->cmd = d->legacy ? NULL : mem_alloc(CMD_MAX);
    d->cmd_max = d->cmd ? CMD_MAX : 0;
    d->cmd_lcl.lpGbl = &d->cmd_gbl;
    d->cmd_lcl.ddsCaps.dwCaps = DDSCAPS_EXECUTEBUFFER | DDSCAPS_SYSTEMMEMORY;
    d->cmd_gbl.fpVidMem = (FLATPTR)d->cmd;
    d->cmd_gbl.dwLinearSize = d->cmd_max;
    d->last_cmd = ~0u;
    memset(d->drs, 0xFF, sizeof d->drs);        /* nothing known: everything is sent once */
    memset(d->dtss, 0xFF, sizeof d->dtss);
    memset(d->settled, 0xFF, sizeof d->settled);
    d->stages_on = ~0u;
    d->tci_ours = -1;
    d->winfo[0] = d->winfo[1] = -1;
    memset(d->winfo_of, 0xFF, sizeof d->winfo_of);
}

void pipe_free(struct device *d)
{
    mem_free(d->cmd);
    mem_free(d->tl);
    mem_free(d->vout);
    mem_free(d->batch);
    mem_free(d->clipc);
    mem_free(d->idx);
    mem_free(d->ridx);
}

static BYTE *cmd_space(struct device *d, DWORD len)
{
    if (d->cmd_len + len > d->cmd_max)
        pipe_flush(d, NULL, 0, 0);
    if (len > d->cmd_max)
        return NULL;
    BYTE *p = d->cmd + d->cmd_len;
    d->cmd_len += len;
    return p;
}

D3DHAL_DP2COMMAND *begin_cmd(struct device *d, BYTE op, WORD count, DWORD len)
{
    BYTE *p = cmd_space(d, sizeof(D3DHAL_DP2COMMAND) + len);
    if (!p)
        return NULL;
    D3DHAL_DP2COMMAND *c = (D3DHAL_DP2COMMAND *)p;
    c->bCommand = op;
    c->bReserved = 0;
    c->wPrimitiveCount = count;
    d->last_cmd = (DWORD)(p - d->cmd);
    return c;
}

void pipe_cmd(struct device *d, BYTE op, WORD count, const void *data, DWORD len)
{
    typedef WORD __attribute__((may_alias)) part;
    D3DHAL_DP2COMMAND *c = begin_cmd(d, op, count, len);
    for (DWORD i = 0; c && i < len / 2; i++)    /* a few numbers */
        ((part *)(c + 1))[i] = ((const part *)data)[i];
}

/* A state and its value. States one after the other share a command. */
static inline __attribute__((always_inline)) void append_state(struct device *d, BYTE op, DWORD state, DWORD value)
{
    typedef DWORD __attribute__((may_alias, aligned(2))) part;
    D3DHAL_DP2COMMAND *c = (D3DHAL_DP2COMMAND *)(d->cmd + d->last_cmd);
    if (d->last_cmd < d->cmd_len && c->bCommand == op && d->cmd_len + 8 <= d->cmd_max && c->wStateCount < 0xFFFF) {
        part *to = (part *)(d->cmd + d->cmd_len);
        d->cmd_len += 8;
        c->wStateCount++;
        to[0] = state;
        to[1] = value;
    } else {
        DWORD both[2] = { state, value };
        pipe_cmd(d, op, 1, both, sizeof both);
    }
}

/* A display driver hears only of the states it can act upon: not of
 * numbers without a meaning and those of the transformation and lighting done here. */
static int rs_for_driver(DWORD rs)
{
    static const BYTE range[][2] = {
        { D3DRENDERSTATE_TEXTUREHANDLE, D3DRENDERSTATE_TEXTUREADDRESS },
        { D3DRENDERSTATE_TEXTUREMAG, D3DRENDERSTATE_TEXTUREMIN },
        { D3DRENDERSTATE_TEXTUREMAPBLEND, D3DRENDERSTATE_TEXTUREMAPBLEND },
        { D3DRENDERSTATE_BORDERCOLOR, D3DRENDERSTATE_MIPMAPLODBIAS },
        { D3DRENDERSTATE_ANISOTROPY, D3DRENDERSTATE_ANISOTROPY },
        { D3DRENDERSTATE_TEXTUREPERSPECTIVE, D3DRENDERSTATE_TEXTUREPERSPECTIVE },
        { D3DRENDERSTATE_ZENABLE, D3DRENDERSTATE_LASTPIXEL },
        { D3DRENDERSTATE_SRCBLEND, D3DRENDERSTATE_DESTBLEND },
        { D3DRENDERSTATE_CULLMODE, D3DRENDERSTATE_COLORKEYENABLE },
        { D3DRENDERSTATE_ZBIAS, D3DRENDERSTATE_RANGEFOGENABLE },
        { D3DRENDERSTATE_STENCILENABLE, D3DRENDERSTATE_TEXTUREFACTOR },
        { D3DRENDERSTATE_STIPPLEPATTERN00, D3DRENDERSTATE_STIPPLEPATTERN31 },
        { RS_SCENECAPTURE, RS_SCENECAPTURE },
        { D3DRENDERSTATE_WRAP0, D3DRENDERSTATE_WRAP7 },
    };
    static BYTE known[RS_MAX];          /* 1: no, 2: yes */
    if (!known[rs]) {
        BYTE k = 1;
        for (unsigned i = 0; i < sizeof range / sizeof *range; i++)
            if (rs >= range[i][0] && rs <= range[i][1])
                k = 2;
        known[rs] = k;
    }
    return known[rs] - 1;
}

void pipe_rs(struct device *d, DWORD rs, DWORD v)
{
    if (rs >= RS_MAX || d->drs[rs] == v)
        return;
    d->drs[rs] = v;
    d->same = 0;
    if (d->legacy || (d->drv->native && !rs_for_driver(rs)))
        return;
    append_state(d, D3DDP2OP_RENDERSTATE, rs, v);               /* D3DHAL_DP2RENDERSTATE */
}

static void send_tss(struct device *d, DWORD stage, DWORD t, DWORD v)
{
    if (d->dtss[stage][t] == v)
        return;
    d->dtss[stage][t] = v;
    d->stale |= STALE_TEXTURE;
    if (d->legacy)
        return;
    if (d->drv->native && (stage >= d->drv->caps.wMaxTextureBlendStages ||
                           t > D3DTSS_TEXTURETRANSFORMFLAGS))
        return;
    append_state(d, D3DDP2OP_TEXTURESTAGESTATE, stage | t << 16, v);    /* D3DHAL_DP2TEXTURESTAGESTATE */
}

void pipe_texmap(struct device *d, DWORD stage, DWORD h) { send_tss(d, stage, D3DTSS_TEXTUREMAP, h); }

/* The texture of a DrawPrimitives2 display driver waits for the draw
 * call: only then is it known where the driver finds it (hal.c). */
void pipe_tss(struct device *d, DWORD stage, DWORD t, DWORD v)
{
    if (stage >= STAGES || t >= TSS_MAX)
        return;
    d->same = 0;
    if (t == D3DTSS_TEXTUREMAP) {
        d->texmap[stage] = v;
        if (d->drv->native)
            return;
    }
    send_tss(d, stage, t, v);
}

struct device *batching;

void pipe_wait(struct device *d) { batching = d; }

/* DirectDraw is about to touch the surface, or any (NULL) */
void pipe_surface_use(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    if (batching && (!l || hal_in_batch(batching, l)))
        pipe_flush(batching, NULL, 0, 0);
}

/* verts NULL: what waits, with its vertices */
HRESULT pipe_flush(struct device *d, const void *verts, DWORD fvf, DWORD nverts)
{
    int drawn = d->batch_drawn;
    d->batch_drawn = 0;
    d->same = 0;
    /* an execute-buffer driver has read them when it returns: they can be
     * used again, for the next triangles of the execute buffer */
    if (d->kept.base == d->batch && !d->legacy)
        d->kept.base = NULL;
    if (batching == d) {
        batching = NULL;
        hal_batch_sent();
    }
    if (d->legacy)
        return legacy_flush(d);
    if (!d->cmd_len)
        return D3D_OK;
    if (d->drv->native && !fvf && !drawn) {
        /* BASE.DRV refuses a buffer of states alone (CANTLOCKSURFACE)
         * without the address and format of vertices */
        static const D3DTLVERTEX none;
        verts = &none;
        fvf = D3DFVF_TLVERTEX;
    } else if (d->batch && (!fvf || verts == d->batch)) {
        verts = d->batch;
        fvf = d->batch_fvf;
        nverts = d->batch_n;
    }
    D3DHAL_DRAWPRIMITIVES2DATA dp;
    memset(&dp, 0, sizeof dp);
    dp.dwhContext = d->ctx;
    dp.dwFlags = D3DHALDP2_USERMEMVERTICES;
    dp.dwVertexType = fvf;
    dp.lpDDCommands = &d->cmd_lcl;
    dp.dwCommandLength = d->cmd_len;
    dp.lpVertices = (void *)verts;
    dp.dwVertexLength = nverts;
    dp.lpdwRStates = d->drs;
    const DWORD size = fvf ? fvf_size(fvf) : 0;
    dp.dwVertexSize = size;
    d->cmd_len = 0;
    d->last_cmd = ~0u;
    d->drv->DrawPrimitives2(&dp);
    /* a display driver takes nothing while a flip to the target waits: it is
     * asked again and again, and the clock now and then */
    if (d->drv->native && dp.ddrval == DDERR_WASSTILLDRAWING) {
        DWORD start = GetTickCount(), n = 0;
        do {
            if (!(++n & 63)) {
                if (GetTickCount() - start >= 5000)
                    break;
                Sleep(0);
            }
            dp.dwVertexSize = size;     /* ddrval has its place */
            d->drv->DrawPrimitives2(&dp);
        } while (dp.ddrval == DDERR_WASSTILLDRAWING);
    }
    if (FAILED(dp.ddrval)) {
        TRACE("DrawPrimitives2 failed %x at offset %u\n", (unsigned)dp.ddrval, (unsigned)dp.dwErrorOffset);
        return dp.ddrval;
    }
    return D3D_OK;
}

/* Append clipped rectangles directly to the DP2 buffer. Start a new
 * command after each flush, even for a list larger than CMD_MAX. */
HRESULT pipe_clear(struct device *d, DWORD n, const D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil)
{
    RECT vpr = { (LONG)d->vp.dwX, (LONG)d->vp.dwY, (LONG)(d->vp.dwX + d->vp.dwWidth), (LONG)(d->vp.dwY + d->vp.dwHeight) };
    D3DRECT whole = { { vpr.left }, { vpr.top }, { vpr.right }, { vpr.bottom } };
    if (!n || !r) {
        n = 1;
        r = &whole;
    }
    const DWORD header = offsetof(D3DHAL_DP2CLEAR, Rects);
    D3DHAL_DP2COMMAND *cmd = NULL;
    /* an execute-buffer driver has no command for it */
    int fills = d->drv->display && !d->drv->native;
    if (d->drv->native) {
        HRESULT hr = hal_target_now(d);
        if (FAILED(hr))
            return hr;
    }
    if (!fills && d->cmd_max < sizeof *cmd + header + sizeof(RECT))
        return DDERR_OUTOFMEMORY;
    for (DWORD i = 0; i < n; i++) {
        RECT a = { r[i].x1, r[i].y1, r[i].x2, r[i].y2 }, clipped;
        if (!rc_and(&clipped, &a, &vpr))
            continue;
        if (fills) {
            HRESULT hr = hal_clear(d, &clipped, flags, color, z, stencil);
            if (FAILED(hr))
                return hr;
            continue;
        }
        DWORD need = sizeof(RECT) + (cmd ? 0 : sizeof *cmd + header);
        if (d->cmd_max - d->cmd_len < need) {
            HRESULT hr = pipe_flush(d, NULL, 0, 0);
            if (FAILED(hr))
                return hr;
            cmd = NULL;
        }
        if (!cmd) {
            cmd = begin_cmd(d, D3DDP2OP_CLEAR, 0, header);
            D3DHAL_DP2CLEAR *c = (D3DHAL_DP2CLEAR *)(cmd + 1);
            c->dwFlags = flags;
            c->dwFillColor = color;
            c->dvFillDepth = clampf(z, 0, 1);
            c->dwFillStencil = stencil;
        }
        *(RECT *)(d->cmd + d->cmd_len) = clipped;
        d->cmd_len += sizeof clipped;
        cmd->wPrimitiveCount++;
    }
    /* It waits for the draws, before the scene too, as on Windows 98 SE:
     * the driver waits in it for the page that was just shown, and by the
     * first draw that has mostly happened. */
    if (d->drv->native && (d->in_scene || !(d->rt->ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE))) {
        hal_mark(d);
        return D3D_OK;
    }
    return pipe_flush(d, NULL, 0, 0);
}
