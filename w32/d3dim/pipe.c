/* D3DIM.DLL for win98rw: the DrawPrimitives2 command builder and the
 * drawing path. The execute-buffer HAL uses the same state and TL
 * vertices, with no DP2 buffer. legacy.c submits them synchronously.
 *
 * State changes become D3DDP2OP_RENDERSTATE / TEXTURESTAGESTATE commands
 * (only when the value the driver has differs), viewports and clears their
 * own commands; a draw call adds its primitive command and sends the
 * buffer to the driver's DrawPrimitives2 with the vertices:
 *
 * - transformed vertices (D3DFVF_XYZRHW) go to the driver as they are, in
 *   the program's memory (D3DHALDP2_USERMEMVERTICES), with the program's
 *   primitive; indexed strips and fans become indexed triangle lists (but
 *   not for a display driver);
 * - untransformed vertices go through the geometry pipeline (geom.c) into
 *   our transformed vertices; triangles crossing the clip volume are
 *   clipped, the rest are sent as INDEXEDTRIANGLELIST2 (lines as
 *   INDEXEDLINELIST, points as POINTS).
 *
 * The software driver gets every draw call at once: it gains nothing from
 * batching, and the program may lock the target any time. For a display
 * driver draw calls gather in one command buffer, as with Windows 98 SE
 * (docs/cleanroom/d3dhal.md, "Batches"): each call of the driver may wait
 * for the card. What sends them: the end of the scene, vertices of
 * another format, a full buffer, and DirectDraw touching a surface that
 * they use (pipe_surface_use).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* as geom.c: the copies of vertices for the driver */
#include "d3di.h"
#ifdef __MMX__
#include <mmintrin.h>
#endif

#define CMD_MAX 65536
#define BATCH_MAX 65536         /* bytes of vertices that wait, as with Windows 98 SE */
#define BATCH_DRAW 128          /* a program's transformed vertices: more are not copied but drawn at once.
                                 * SE's limit lies between 120 and 150 */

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
    d->short_stages = ~0u;
    d->winfo[0] = d->winfo[1] = -1;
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

static D3DHAL_DP2COMMAND *begin_cmd(struct device *d, BYTE op, WORD count, DWORD len)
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
    D3DHAL_DP2COMMAND *c = begin_cmd(d, op, count, len);
    if (c && len)
        memcpy(c + 1, data, len);
}

/* Adjacent fixed-size records of one kind share a DP2 command. */
static void append_record(struct device *d, BYTE op, const void *data, DWORD len)
{
    if (d->last_cmd < d->cmd_len && d->cmd[d->last_cmd] == op &&
        d->cmd_len + len <= d->cmd_max) {
        D3DHAL_DP2COMMAND *c = (D3DHAL_DP2COMMAND *)(d->cmd + d->last_cmd);
        if (c->wStateCount < 0xFFFF) {
            typedef DWORD __attribute__((may_alias)) part;
            const part *from = data;    /* a record is one or two DWORDs */
            for (DWORD i = 0; i < len / 4; i++)
                ((part *)(d->cmd + d->cmd_len))[i] = from[i];
            d->cmd_len += len;
            c->wStateCount++;
            return;
        }
    }
    pipe_cmd(d, op, 1, data, len);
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
    if (d->legacy || (d->drv->native && !rs_for_driver(rs)))
        return;
    D3DHAL_DP2RENDERSTATE s;
    s.RenderState = (D3DRENDERSTATETYPE)rs;
    s.dwState = v;
    append_record(d, D3DDP2OP_RENDERSTATE, &s, sizeof s);
}

static void send_tss(struct device *d, DWORD stage, DWORD t, DWORD v)
{
    if (d->dtss[stage][t] == v)
        return;
    d->dtss[stage][t] = v;
    if (d->legacy)
        return;
    if (d->drv->native && (stage >= d->drv->caps.wMaxTextureBlendStages ||
                           t > D3DTSS_TEXTURETRANSFORMFLAGS))
        return;
    D3DHAL_DP2TEXTURESTAGESTATE s = { (WORD)stage, (WORD)t, v };
    append_record(d, D3DDP2OP_TEXTURESTAGESTATE, &s, sizeof s);
}

void pipe_texmap(struct device *d, DWORD stage, DWORD h) { send_tss(d, stage, D3DTSS_TEXTUREMAP, h); }

/* The texture of a DrawPrimitives2 display driver waits for the draw
 * call: only then is it known where the driver finds it (hal.c). */
void pipe_tss(struct device *d, DWORD stage, DWORD t, DWORD v)
{
    if (stage >= STAGES || t >= TSS_MAX)
        return;
    if (t == D3DTSS_TEXTUREMAP) {
        d->texmap[stage] = v;
        if (d->drv->native)
            return;
    }
    send_tss(d, stage, t, v);
}

/* the device whose commands wait for more, or NULL */
static struct device *batching;

void pipe_wait(struct device *d) { batching = d; }

/* DirectDraw is about to touch the surface, or any (NULL) */
void pipe_surface_use(LPDDRAWI_DDRAWSURFACE_LCL l)
{
    if (batching && (!l || hal_in_batch(l)))
        pipe_flush(batching, NULL, 0, 0);
}

/* verts NULL: what waits, with its vertices */
HRESULT pipe_flush(struct device *d, const void *verts, DWORD fvf, DWORD nverts)
{
    int drawn = d->batch_drawn;
    d->batch_drawn = 0;
    if (batching == d) {
        batching = NULL;
        hal_batch_sent();
    }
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
    dp.dwVertexSize = fvf ? fvf_size(fvf) : 0;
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
            dp.ddrval = DD_OK;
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

/* ------------------------------------------------------------- vertices */

/* the position with its rhw or blending weights */
static DWORD pos_size(DWORD fvf)
{
    DWORD p = fvf & D3DFVF_POSITION_MASK;
    return p == D3DFVF_XYZ ? 12 : p == D3DFVF_XYZRHW ? 16 : p ? 16 + (p - D3DFVF_XYZB1) * 2 : 0;
}

DWORD fvf_size(DWORD fvf)
{
    if (fvf == D3DFVF_TLVERTEX)
        return sizeof(D3DTLVERTEX);
    DWORD s = pos_size(fvf);
    int nt = fvf_tex_count(fvf);
    if (!s || nt > 8)
        return 0;
    if (fvf & D3DFVF_NORMAL) s += 12;
    if (fvf & D3DFVF_RESERVED1) s += 4;
    if (fvf & D3DFVF_DIFFUSE) s += 4;
    if (fvf & D3DFVF_SPECULAR) s += 4;
    if (!(fvf >> 16))
        return s + (DWORD)nt * 8;       /* two numbers in every set */
    for (int i = 0; i < nt; i++)
        s += (DWORD)fvf_tex_dim(fvf, i) * 4;
    return s;
}

DWORD fvf_of_vt(D3DVERTEXTYPE vt)
{
    switch (vt) {
    case D3DVT_VERTEX: return D3DFVF_VERTEX;
    case D3DVT_LVERTEX: return D3DFVF_LVERTEX;
    case D3DVT_TLVERTEX: return D3DFVF_TLVERTEX;
    default: return 0;
    }
}

int vsrc_from_fvf(struct vsrc *s, DWORD fvf, const void *v, DWORD stride)
{
    DWORD size = fvf_size(fvf);
    if (!size)
        return 0;
    if (!stride)
        stride = size;
    memset(s, 0, sizeof *s);
    s->fvf = fvf;
    const BYTE *p = v;
    s->pos = p;
    s->pos_s = stride;
    p += pos_size(fvf);
    if (fvf & D3DFVF_NORMAL) { s->normal = p; s->normal_s = stride; p += 12; }
    if (fvf & D3DFVF_RESERVED1) p += 4;
    if (fvf & D3DFVF_DIFFUSE) { s->diffuse = p; s->diffuse_s = stride; p += 4; }
    if (fvf & D3DFVF_SPECULAR) { s->specular = p; s->specular_s = stride; p += 4; }
    s->ntex = fvf_tex_count(fvf);
    for (int i = 0; i < s->ntex; i++) {
        s->tex[i] = p;
        s->tex_s[i] = stride;
        s->tex_dim[i] = fvf_tex_dim(fvf, i);
        p += s->tex_dim[i] * 4;
    }
    return 1;
}

int vsrc_from_strided(struct vsrc *s, DWORD fvf, const D3DDRAWPRIMITIVESTRIDEDDATA *sd)
{
    if (!fvf_size(fvf) || !sd->position.lpvData)
        return 0;
    memset(s, 0, sizeof *s);
    s->fvf = fvf;
    s->pos = sd->position.lpvData; s->pos_s = sd->position.dwStride;
    if (fvf & D3DFVF_NORMAL) { s->normal = sd->normal.lpvData; s->normal_s = sd->normal.dwStride; }
    if (fvf & D3DFVF_DIFFUSE) { s->diffuse = sd->diffuse.lpvData; s->diffuse_s = sd->diffuse.dwStride; }
    if (fvf & D3DFVF_SPECULAR) { s->specular = sd->specular.lpvData; s->specular_s = sd->specular.dwStride; }
    s->ntex = fvf_tex_count(fvf);
    for (int i = 0; i < s->ntex; i++) {
        s->tex[i] = sd->textureCoords[i].lpvData;
        s->tex_s[i] = sd->textureCoords[i].dwStride;
        s->tex_dim[i] = fvf_tex_dim(fvf, i);
    }
    if ((fvf & D3DFVF_NORMAL && !s->normal) || (fvf & D3DFVF_DIFFUSE && !s->diffuse) ||
        (fvf & D3DFVF_SPECULAR && !s->specular))
        return 0;
    return 1;
}

static DWORD prim_count(D3DPRIMITIVETYPE pt, DWORD nv)
{
    switch (pt) {
    case D3DPT_POINTLIST: return nv;
    case D3DPT_LINELIST: return nv / 2;
    case D3DPT_LINESTRIP: return nv > 1 ? nv - 1 : 0;
    case D3DPT_TRIANGLELIST: return nv / 3;
    case D3DPT_TRIANGLESTRIP:
    case D3DPT_TRIANGLEFAN: return nv > 2 ? nv - 2 : 0;
    default: return 0;
    }
}

/* ------------------------------------------------------------ buffers */

int pipe_tl_reserve(struct device *d, DWORD n)
{
    if (n <= d->tl_max)
        return 1;
    DWORD m = n + 1024;
    struct tlv *t = mem_grow(d->tl, d->tl_max * sizeof *t, m * sizeof *t);
    if (!t)
        return 0;
    d->tl = t;
    WORD *c = mem_grow(d->clipc, d->tl_max * sizeof *c, m * sizeof *c);
    if (!c)
        return 0;
    d->clipc = c;
    d->tl_max = m;
    return 1;
}

static int grow_idx(struct device *d, DWORD n)
{
    if (n <= d->idx_max)
        return 1;
    DWORD m = n + 1024;
    WORD *w = mem_grow(d->idx, d->idx_max * 2, m * 2);
    if (!w)
        return 0;
    d->idx = w;
    d->idx_max = m;
    return 1;
}

/* Room for a draw call's vertices behind those that wait. The draw's
 * commands count from d->vstart, and their base is d->batch. NULL: they
 * go to the driver from where they are; nothing waits then. */
static BYTE *batch_room(struct device *d, DWORD fvf, DWORD nv)
{
    DWORD size = fvf_size(fvf);
    if (!d->batch_drawn)
        d->batch_n = 0;
    if (!d->batch)
        d->batch = mem_alloc(BATCH_MAX);
    if (d->batch_drawn && (fvf != d->batch_fvf || (d->batch_n + nv) * size > BATCH_MAX)) {
        pipe_flush(d, NULL, 0, 0);
        d->batch_n = 0;
    }
    d->vstart = 0;
    if (!d->batch || nv * size > BATCH_MAX)
        return NULL;
    d->batch_fvf = fvf;
    d->vstart = d->batch_n;
    d->batch_n += nv;
    return d->batch + d->vstart * size;
}

/* a draw call's commands are complete */
static HRESULT draw_done(struct device *d, const void *base, DWORD fvf, DWORD nv)
{
    if (!d->batch || base != d->batch || !d->in_scene)
        return pipe_flush(d, base, fvf, nv);
    d->batch_drawn = 1;
    hal_mark(d);
    return D3D_OK;
}

typedef DWORD __attribute__((may_alias, aligned(2))) two;      /* indices */
#ifdef __MMX__
typedef __m64 __attribute__((may_alias, aligned(2))) four;
#endif

static __attribute__((noinline)) void renumber(WORD *to, const WORD *from, DWORD n, DWORD first)
{
    const WORD *end = from + n;
#ifdef __MMX__
    if (n >= 12) {
        const __m64 all = _mm_set1_pi16((short)first);
        for (const WORD *e = end - 3; from < e; from += 4, to += 4)
            *(four *)to = _mm_sub_pi16(*(const four *)from, all);
        _mm_empty();
    }
#endif
    for (DWORD both = first * 0x10001; from + 1 < end; from += 2, to += 2)
        *(two *)to = *(const two *)from - both;         /* none is less than first: nothing is borrowed */
    if (from < end)
        *to = (WORD)(*from - first);
}

/* the lowest and the highest of the indices */
static __attribute__((noinline)) void index_range(const WORD *p, DWORD n, DWORD *low, DWORD *high)
{
    DWORD lo = 65535, hi = 0;
    const WORD *end = p + n;
#ifdef __MMX__
    if (n >= 12) {
        /* without pminuw and pmaxuw: what a - b leaves, or 0 */
        __m64 l = *(const four *)p, h = l;
        p += 4;
        for (const WORD *e = end - 3; p < e; p += 4) {
            __m64 v = *(const four *)p;
            l = _mm_sub_pi16(l, _mm_subs_pu16(l, v));
            h = _mm_add_pi16(v, _mm_subs_pu16(h, v));
        }
        union { __m64 m; WORD w[4]; } a = { l }, b = { h };
        _mm_empty();
        for (int i = 0; i < 4; i++) {
            if (a.w[i] < lo) lo = a.w[i];
            if (b.w[i] > hi) hi = b.w[i];
        }
    }
#endif
    for (; p + 1 < end; p += 2) {
        DWORD v = *(const two *)p, w = v >> 16;
        v &= 0xFFFF;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        if (w < lo) lo = w;
        if (w > hi) hi = w;
    }
    if (p < end) {
        if (*p < lo) lo = *p;
        if (*p > hi) hi = *p;
    }
    *low = lo;
    *high = hi;
}

/* Every part of a draw call must carry the same vertices. The implicit
 * flush in cmd_space is for state changes and what waited before them. */
static HRESULT draw_indexed(struct device *d, D3DPRIMITIVETYPE pt, const WORD *ix, DWORD np,
                            const void *base, DWORD fvf, DWORD nv)
{
    if (d->legacy)
        return legacy_draw(d, pt, ix, np, nv);
    if (!d->cmd_max)
        return DDERR_OUTOFMEMORY;
    if (pt == D3DPT_POINTLIST) {
        /* Each POINTS record describes a run of consecutive vertices. */
        for (DWORD i = 0; i < np; ) {
            DWORD j = i + 1;
            while (j < np && ix[j] == ix[j - 1] + 1 && j - i < 0xFFFF)
                j++;
            D3DHAL_DP2POINTS p = { (WORD)(j - i), (WORD)(ix[i] + d->vstart) };
            if (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + sizeof p) {
                HRESULT hr = pipe_flush(d, base, fvf, nv);
                if (FAILED(hr))
                    return hr;
            }
            append_record(d, D3DDP2OP_POINTS, &p, sizeof p);
            i = j;
        }
        return draw_done(d, base, fvf, nv);
    }

    /* a strip or a fan as one, as Windows 98 SE sends it */
    if (d->drv->native && (pt == D3DPT_TRIANGLESTRIP || pt == D3DPT_TRIANGLEFAN)) {
        DWORD len = sizeof(D3DHAL_DP2STARTVERTEX) + (np + 2) * sizeof(WORD);
        if (np && sizeof(D3DHAL_DP2COMMAND) + len <= CMD_MAX) {
            if (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + len) {
                HRESULT hr = pipe_flush(d, base, fvf, nv);
                if (FAILED(hr))
                    return hr;
            }
            D3DHAL_DP2COMMAND *c = begin_cmd(d, pt == D3DPT_TRIANGLESTRIP ? D3DDP2OP_INDEXEDTRIANGLESTRIP
                                                                          : D3DDP2OP_INDEXEDTRIANGLEFAN, (WORD)np, len);
            if (!c)
                return DDERR_OUTOFMEMORY;
            D3DHAL_DP2STARTVERTEX *s = (D3DHAL_DP2STARTVERTEX *)(c + 1);
            s->wVStart = (WORD)d->vstart;
            renumber((WORD *)(s + 1), ix, np + 2, 0);
            return draw_done(d, base, fvf, nv);
        }
    }

    int lines = pt == D3DPT_LINELIST || pt == D3DPT_LINESTRIP;
    BYTE op = lines ? D3DDP2OP_INDEXEDLINELIST : D3DDP2OP_INDEXEDTRIANGLELIST2;
    DWORD prefix = lines ? 0 : sizeof(D3DHAL_DP2STARTVERTEX);
    DWORD stride = lines ? 2 : 3;
    DWORD header = sizeof(D3DHAL_DP2COMMAND) + prefix;
    const DWORD room = CMD_MAX - sizeof(D3DHAL_DP2COMMAND);
    DWORD limit = lines ? room / (2 * sizeof(WORD)) : (room - sizeof(D3DHAL_DP2STARTVERTEX)) / (3 * sizeof(WORD));
    for (DWORD first = 0; first < np; ) {
        DWORD n = np - first < limit ? np - first : limit;
        DWORD bytes = n * stride * sizeof(WORD);
        if (d->cmd_max - d->cmd_len < header + bytes) {
            HRESULT hr = pipe_flush(d, base, fvf, nv);
            if (FAILED(hr))
                return hr;
        }
        D3DHAL_DP2COMMAND *cmd = begin_cmd(d, op, (WORD)n, prefix + bytes);
        if (!cmd)
            return DDERR_OUTOFMEMORY;
        if (!lines)
            ((D3DHAL_DP2STARTVERTEX *)(cmd + 1))->wVStart = (WORD)d->vstart;
        WORD *out = (WORD *)((BYTE *)(cmd + 1) + prefix);
        if (pt == D3DPT_LINELIST || pt == D3DPT_TRIANGLELIST)
            renumber(out, ix + first * stride, n * stride, 0);
        else {
            for (DWORD i = first; i < first + n; i++) {
                DWORD v[3];
                if (lines)
                    line_of(pt, ix, i, v);
                else
                    tri_of(pt, ix, i, v);
                *out++ = (WORD)v[0];
                *out++ = (WORD)v[1];
                if (!lines)
                    *out++ = (WORD)v[2];
            }
        }
        /* this command has no start vertex */
        for (WORD *o = (WORD *)((BYTE *)(cmd + 1) + prefix), *e = o + n * stride; lines && d->vstart && o < e; o++)
            *o = (WORD)(*o + d->vstart);
        first += n;
    }
    return draw_done(d, base, fvf, nv);
}

/* ------------------------------------------------------- material, etc */

/* the W buffer's range from the projection matrix (as the SDK describes
 * it: w where z/w is 0 and where it is 1), for the driver */
static void send_winfo(struct device *d)
{
    const D3DMATRIX *p = &d->proj;
    float wn = 0, wf = 1;
    if (p->_33 != 0 && p->_33 != p->_34) {
        float zn = -p->_43 / p->_33, zf = (p->_44 - p->_43) / (p->_33 - p->_34);
        wn = zn * p->_34 + p->_44;
        wf = zf * p->_34 + p->_44;
    }
    if (!(wf > wn)) {
        wn = 0;
        wf = 1;
    }
    if (wn == d->winfo[0] && wf == d->winfo[1])
        return;
    d->winfo[0] = wn;
    d->winfo[1] = wf;
    D3DHAL_DP2WINFO w = { wn, wf };
    pipe_cmd(d, D3DDP2OP_WINFO, 1, &w, sizeof w);
}

static HRESULT before_draw(struct device *d)
{
    if (batching && batching != d)
        pipe_flush(batching, NULL, 0, 0);
    if (d->rs[D3DRENDERSTATE_ZENABLE] == D3DZB_USEW)
        send_winfo(d);
    return d->drv->native ? hal_before_draw(d) : D3D_OK;
}

/* ------------------------------------------------------------- drawing */

/* TEXCOORDINDEX for the driver: the program's own for its transformed
 * vertices and where we only pass its sets on; for ours, stage n's coordinates are set n (geom.c made them) */
static void route_tci(struct device *d, int ours)
{
    if (ours)
        d->short_stages = ~0u;
    for (DWORD st = 0; st < 2; st++)
        pipe_tss(d, st, D3DTSS_TEXCOORDINDEX, ours && !d->sets_given ? st : d->tss[st][D3DTSS_TEXCOORDINDEX]);
}

/* vertices for the driver, with the program's primitive */
static HRESULT draw_whole(struct device *d, D3DPRIMITIVETYPE pt, const WORD *idx, DWORD np,
                          const void *base, DWORD fvf, DWORD nv)
{
    if (idx)
        return draw_indexed(d, pt, idx, np, base, fvf, nv);
    if (pt == D3DPT_POINTLIST) {
        D3DHAL_DP2POINTS p = { (WORD)nv, (WORD)d->vstart };
        pipe_cmd(d, D3DDP2OP_POINTS, 1, &p, sizeof p);
    } else {
        BYTE op;
        switch (pt) {
        case D3DPT_LINELIST:      op = D3DDP2OP_LINELIST; break;
        case D3DPT_LINESTRIP:     op = D3DDP2OP_LINESTRIP; break;
        case D3DPT_TRIANGLELIST:  op = D3DDP2OP_TRIANGLELIST; break;
        case D3DPT_TRIANGLESTRIP: op = D3DDP2OP_TRIANGLESTRIP; break;
        case D3DPT_TRIANGLEFAN:   op = D3DDP2OP_TRIANGLEFAN; break;
        default: return DDERR_INVALIDPARAMS;
        }
        WORD start = (WORD)d->vstart;
        pipe_cmd(d, op, (WORD)np, &start, sizeof start);
    }
    return draw_done(d, base, fvf, nv);
}

static int near_far(const struct device *d) { return d->drv->display && !d->drv->far_is_far && d->zb; }
/* a float's bits: two that are not negative compare as whole numbers */
static inline int bits(float f) { return ((union { float f; int i; }){ f }).i; }
static inline int at_far(float z) { return bits(z) > 0x3F7FFF00 && bits(z) <= 0x3F800000; }

/* a program's transformed vertices for the batch, those at the far plane
 * drawn a little nearer (bound_far) */
#define COPY_NEAR(bytes, rest)                                  \
    for (; v < end; v += (bytes) / 4, o += (bytes) / 4) {       \
        DWORD x = v[0], y = v[1], z = v[2], w = v[3];           \
        if (z - from_z <= 0xFF)                                 \
            z = 0x3F7FFF00;                                     \
        o[0] = x; o[1] = y; o[2] = z; o[3] = w;                 \
        rest                                                    \
    }
static __attribute__((noinline)) void copy_near(void *to, const void *from, DWORD nv, DWORD size, int mend)
{
    typedef DWORD __attribute__((may_alias)) part;
    part *o = to;
    const part *v = from, *end = v + nv * (size / 4);
    DWORD from_z = mend ? 0x3F7FFF01 : 0xFFFFFF00;
    if (size == 32)
        COPY_NEAR(32, x = v[4]; y = v[5]; z = v[6]; w = v[7]; o[4] = x; o[5] = y; o[6] = z; o[7] = w;)
    else if (size == 28)
        COPY_NEAR(28, x = v[4]; y = v[5]; z = v[6]; o[4] = x; o[5] = y; o[6] = z;)
    else if (size == 36)
        COPY_NEAR(36, x = v[4]; y = v[5]; z = v[6]; w = v[7]; o[4] = x; o[5] = y; o[6] = z; o[7] = w; o[8] = v[8];)
    else if (size == 40)
        COPY_NEAR(40, x = v[4]; y = v[5]; z = v[6]; w = v[7]; o[4] = x; o[5] = y; o[6] = z; o[7] = w;
                      x = v[8]; y = v[9]; o[8] = x; o[9] = y;)
    else
        COPY_NEAR(size, for (DWORD i = 4; i < size / 4; i++) o[i] = v[i];)
}
#undef COPY_NEAR

static HRESULT draw_tl(struct device *d, D3DPRIMITIVETYPE pt, const struct vsrc *s, DWORD nv,
                       const WORD *idx, DWORD ni)
{
    route_tci(d, 0);
    DWORD np = prim_count(pt, idx ? ni : nv);
    if (!np)
        return D3D_OK;
    if (d->legacy)
        return legacy_draw(d, pt, idx, np, nv);
    const void *base = s->pos;
    if (d->drv->native && base != d->batch && base != d->vout) {
        BYTE *p = nv <= BATCH_DRAW ? batch_room(d, s->fvf, nv) : NULL;
        if (p) {
            copy_near(p, base, nv, s->pos_s, near_far(d));
            base = d->batch;
        } else {
            if (d->batch_drawn)
                pipe_flush(d, NULL, 0, 0);
            d->vstart = 0;
        }
    }
    return draw_whole(d, pt, idx, np, base, s->fvf, nv);
}

#define POLY_MAX 20

/* the polygon of a triangle cut by the clip volume, a fan; for flat
 * shading all its vertices get the colour of the triangle's first one */
static int clip_polygon(struct device *d, const DWORD v[3], struct tlv *poly)
{
    struct tlv *in[3] = { &d->tl[v[0]], &d->tl[v[1]], &d->tl[v[2]] };
    WORD codes[3] = { d->clipc[v[0]], d->clipc[v[1]], d->clipc[v[2]] };
    int n = geom_clip_tri(d, in, codes, poly, POLY_MAX);
    if (d->rs[D3DRENDERSTATE_SHADEMODE] == D3DSHADE_FLAT)
        for (int i = 0; i < n; i++) {
            poly[i].diffuse = in[0]->diffuse;
            poly[i].specular = in[0]->specular;
        }
    return n;
}

/* the same as triangles of new vertices at the end of d->tl */
static DWORD clip_tri(struct device *d, DWORD v[3], DWORD *ntl, WORD *out)
{
    struct tlv poly[POLY_MAX];
    int n = clip_polygon(d, v, poly);
    if (n < 3 || *ntl + (DWORD)n > 65535 || !pipe_tl_reserve(d, *ntl + (DWORD)n))
        return 0;
    DWORD base = *ntl;
    for (int i = 0; i < n; i++) {
        d->tl[base + i] = poly[i];
        d->clipc[base + i] = 0;
    }
    *ntl += (DWORD)n;
    for (int i = 1; i + 1 < n; i++) {
        out[(i - 1) * 3] = (WORD)(base + i);
        out[(i - 1) * 3 + 1] = (WORD)(base + i + 1);
        out[(i - 1) * 3 + 2] = (WORD)base;
    }
    return (DWORD)n - 2;
}

/* Rage Pro takes z = 1 for nearer than 0.9. For its drivers the far
 * plane is the last step of a 16-bit depth buffer, in our copy of the
 * vertices, after clipping (GAMES.md, "Porsche menu depth"). A driver
 * that lists its depth formats is for a newer card and gets z as it is,
 * as Windows 98 SE sends it to all. */
#define FAR_Z (65535.0f / 65536.0f)

static void bound_far(struct device *d, DWORD nv)
{
    if (near_far(d))
        for (DWORD i = 0; i < nv; i++)
            if (at_far(d->tl[i].z))
                d->tl[i].z = FAR_Z;
}

/* What the driver's copy of d->tl has, as with Windows 98 SE: no more
 * coordinate sets than the driver's caps name (Banshee: one), and those
 * of the program. The caps also say whether the driver takes vertices
 * without the colours that a draw has no use for (Savage4 draws them
 * with other roundings). */
static void vertices_have(struct device *d, int diffuse, int specular, int sets)
{
    int max = (int)(d->drv->caps.dwFVFCaps & D3DFVFCAPS_TEXCOORDCOUNTMASK);
    if (sets > 2)
        sets = 2;
    if (sets > max)
        sets = max;
    d->vout_fvf = D3DFVF_XYZRHW | (diffuse ? D3DFVF_DIFFUSE : 0) | (specular ? D3DFVF_SPECULAR : 0) |
                  (DWORD)sets << D3DFVF_TEXCOUNT_SHIFT;
}

static BYTE *vertex_out(const struct device *d, const struct tlv *t, BYTE *p)
{
    typedef DWORD __attribute__((may_alias)) bits;      /* the numbers as they are, not through the FPU */
    DWORD sets = (d->vout_fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
    const bits *s = (const bits *)t;
    bits *o = (bits *)p;
    o[0] = s[0];
    o[1] = s[1];
    o[2] = s[2];
    o[3] = s[3];
    if (at_far(t->z) && near_far(d))
        ((float *)p)[2] = FAR_Z;
    o += 4;
    if (d->vout_fvf & D3DFVF_DIFFUSE)
        *o++ = t->diffuse;
    if (d->vout_fvf & D3DFVF_SPECULAR)
        *o++ = t->specular;
    for (s = (const bits *)&t->u0; sets; sets--, s += 2, o += 2) {
        o[0] = s[0];
        o[1] = s[1];
    }
    return (BYTE *)o;
}

/* vertex_out for all of d->tl: the two layouts with both colours that most
 * draws have in one loop each */
static void vertices_copy(const struct device *d, DWORD nv, BYTE *p)
{
    typedef DWORD __attribute__((may_alias)) bits_;
    const struct tlv *t = d->tl, *e = t + nv;
    DWORD both = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_SPECULAR, two = d->vout_fvf == (both | D3DFVF_TEX2);
    if (!two && d->vout_fvf != (both | D3DFVF_TEX1)) {
        while (t < e)
            p = vertex_out(d, t++, p);
        return;
    }
    int far_ = near_far(d);
    for (; t < e; t++) {
        const bits_ *s = (const bits_ *)t;
        bits_ *o = (bits_ *)p;
        DWORD z = s[2];
        if ((int)z > 0x3F7FFF00 && (int)z <= 0x3F800000 && far_)
            z = 0x3F7FFF00;             /* FAR_Z */
        o[0] = s[0]; o[1] = s[1]; o[2] = z; o[3] = s[3];
        o[4] = s[4]; o[5] = s[5]; o[6] = s[6]; o[7] = s[7];
        p += 32;
        if (two) {
            o[8] = s[8]; o[9] = s[9];
            p += 8;
        }
    }
}

/* d->tl for a DrawPrimitives2 display driver. A copy, as the triangles
 * still to be clipped need the vertices as they are. Gives the base of
 * the draw's commands (batch_room). */
static const void *vertices_out(struct device *d, DWORD nv)
{
    DWORD size = nv * fvf_size(d->vout_fvf);
    BYTE *b = batch_room(d, d->vout_fvf, nv);
    if (b) {
        vertices_copy(d, nv, b);
        return d->batch;
    }
    if (d->batch_drawn)
        pipe_flush(d, NULL, 0, 0);
    if (size > d->vout_max) {
        BYTE *p = mem_grow(d->vout, 0, size + 32768);
        if (!p)
            return NULL;
        d->vout = p;
        d->vout_max = size + 32768;
    }
    vertices_copy(d, nv, d->vout);
    return d->vout;
}

static HRESULT draw_ours(struct device *d, D3DPRIMITIVETYPE pt, const WORD *idx, DWORD np, DWORD nv)
{
    if (d->drv->native) {
        const void *v = vertices_out(d, nv);
        return v ? draw_whole(d, pt, idx, np, v, d->vout_fvf, nv) : DDERR_OUTOFMEMORY;
    }
    bound_far(d, nv);
    return draw_indexed(d, pt, idx, np, d->tl, TLV_FVF, nv);
}

/* A polygon in the command stream itself, as Windows 98 SE sends each
 * clipped triangle. The vertices begin at a multiple of four bytes. */
static HRESULT fan_in_stream(struct device *d, const struct tlv *poly, int n, const void *base, DWORD nv)
{
    DWORD fvf = d->vout_fvf, size = fvf_size(fvf), len = sizeof(D3DHAL_DP2TRIANGLEFAN_IMM) + 3 + (DWORD)n * size;
    if (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + len) {
        HRESULT hr = pipe_flush(d, base, fvf, nv);
        if (FAILED(hr))
            return hr;
    }
    DWORD pad = -(d->cmd_len + sizeof(D3DHAL_DP2COMMAND) + sizeof(D3DHAL_DP2TRIANGLEFAN_IMM)) & 3;
    BYTE *p = (BYTE *)begin_cmd(d, D3DDP2OP_TRIANGLEFAN_IMM, (WORD)(n - 2), len - 3 + pad);
    if (!p)
        return DDERR_OUTOFMEMORY;
    p += sizeof(D3DHAL_DP2COMMAND);
    memset(p, 0xFF, sizeof(D3DHAL_DP2TRIANGLEFAN_IMM));     /* dwEdgeFlags */
    p += sizeof(D3DHAL_DP2TRIANGLEFAN_IMM);
    memset(p, 0, pad);
    p += pad;
    for (int i = 0; i < n; i++)
        p = vertex_out(d, &poly[i], p);
    return D3D_OK;
}

/* the triangles between two clipped ones */
static HRESULT list_in_stream(struct device *d, DWORD nidx, const void *base, DWORD fvf, DWORD nv)
{
    if (!nidx)
        return D3D_OK;
    DWORD bytes = nidx * sizeof(WORD), len = sizeof(D3DHAL_DP2STARTVERTEX) + bytes;
    if (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + len) {
        HRESULT hr = pipe_flush(d, base, fvf, nv);
        if (FAILED(hr))
            return hr;
    }
    D3DHAL_DP2COMMAND *c = begin_cmd(d, D3DDP2OP_INDEXEDTRIANGLELIST2, (WORD)(nidx / 3), len);
    if (!c)
        return DDERR_OUTOFMEMORY;
    D3DHAL_DP2STARTVERTEX *s = (D3DHAL_DP2STARTVERTEX *)(c + 1);
    s->wVStart = (WORD)d->vstart;
    memcpy(s + 1, d->idx, bytes);
    return D3D_OK;
}

/* Triangles of d->tl, some of them clipped, for a DrawPrimitives2 display
 * driver: in their order, the clipped ones as fans. */
static HRESULT draw_clipped(struct device *d, D3DPRIMITIVETYPE pt, DWORD np, DWORD nv, const WORD *idx)
{
    const DWORD run = 3 * 4096;         /* indices in one command */
    DWORD fvf = d->vout_fvf, k = 0;
    const void *base = vertices_out(d, nv);
    if (!base || !grow_idx(d, run))
        return DDERR_OUTOFMEMORY;
    HRESULT hr = D3D_OK;
    for (DWORD t = 0; t < np && SUCCEEDED(hr); t++) {
        DWORD v[3];
        tri_of(pt, idx, t, v);
        WORD c0 = d->clipc[v[0]], c1 = d->clipc[v[1]], c2 = d->clipc[v[2]];
        if (c0 & c1 & c2)
            continue;
        if (c0 | c1 | c2) {
            struct tlv poly[POLY_MAX];
            int n = clip_polygon(d, v, poly);
            if (n < 3)
                continue;
            hr = list_in_stream(d, k, base, fvf, nv);
            k = 0;
            if (SUCCEEDED(hr))
                hr = fan_in_stream(d, poly, n, base, nv);
            continue;
        }
        d->idx[k++] = (WORD)v[0];
        d->idx[k++] = (WORD)v[1];
        d->idx[k++] = (WORD)v[2];
        if (k == run) {
            hr = list_in_stream(d, k, base, fvf, nv);
            k = 0;
        }
    }
    if (SUCCEEDED(hr))
        hr = list_in_stream(d, k, base, fvf, nv);
    return FAILED(hr) ? hr : draw_done(d, base, fvf, nv);
}

/* ours: geom.c made the texture coordinates, one set for each stage */
static HRESULT draw_tlv(struct device *d, D3DPRIMITIVETYPE pt, DWORD nv, const WORD *idx, DWORD ni, int ours)
{
    route_tci(d, ours);
    DWORD np = prim_count(pt, idx ? ni : nv);
    DWORD ntl = nv;
    if (d->drv->native) {
        typedef DWORD __attribute__((may_alias)) pair;
        const pair *c = (const pair *)d->clipc;
        DWORD any = nv & 1 ? d->clipc[nv - 1] : 0;
        for (const pair *e = c + nv / 2; c < e; c++)
            any |= *c;
        if (!any)
            return np ? draw_ours(d, pt, idx, np, nv) : D3D_OK;
        if (pt >= D3DPT_TRIANGLELIST)
            return draw_clipped(d, pt, np, nv, idx);
    }
    if (pt == D3DPT_POINTLIST) {
        if (!grow_idx(d, np))
            return DDERR_OUTOFMEMORY;
        DWORD k = 0;
        for (DWORD i = 0; i < np; i++) {
            DWORD v = idx ? idx[i] : i;
            if (!d->clipc[v])
                d->idx[k++] = (WORD)v;
        }
        return draw_ours(d, D3DPT_POINTLIST, d->idx, k, ntl);
    } else if (pt == D3DPT_LINELIST || pt == D3DPT_LINESTRIP) {
        if (!grow_idx(d, np * 2) || !pipe_tl_reserve(d, nv + np * 2))
            return DDERR_OUTOFMEMORY;
        DWORD k = 0;
        for (DWORD l = 0; l < np; l++) {
            DWORD v[2];
            line_of(pt, idx, l, v);
            WORD ca = d->clipc[v[0]], cb = d->clipc[v[1]];
            if (ca & cb)
                continue;
            if (ca | cb) {
                struct tlv o[2];
                int n = 0;
                geom_clip_line(d, &d->tl[v[0]], &d->tl[v[1]], ca, cb, o, &n);
                if (n != 2 || ntl + 2 > 65535)
                    continue;
                d->tl[ntl] = o[0];
                d->tl[ntl + 1] = o[1];
                v[0] = ntl;
                v[1] = ntl + 1;
                ntl += 2;
            }
            d->idx[k++] = (WORD)v[0];
            d->idx[k++] = (WORD)v[1];
        }
        return draw_ours(d, D3DPT_LINELIST, d->idx, k / 2, ntl);
    } else {
        if (!grow_idx(d, np * 3 + 32))
            return DDERR_OUTOFMEMORY;
        DWORD k = 0;
        for (DWORD t = 0; t < np; t++) {
            DWORD v[3];
            tri_of(pt, idx, t, v);
            WORD c0 = d->clipc[v[0]], c1 = d->clipc[v[1]], c2 = d->clipc[v[2]];
            if (c0 & c1 & c2)
                continue;
            if (c0 | c1 | c2) {
                /* room for up to 18 triangles of the clipped polygon */
                if (!grow_idx(d, k + 64))
                    break;
                k += clip_tri(d, v, &ntl, d->idx + k) * 3;
                continue;
            }
            if (!grow_idx(d, k + 3))
                break;
            d->idx[k++] = (WORD)v[0];
            d->idx[k++] = (WORD)v[1];
            d->idx[k++] = (WORD)v[2];
        }
        return draw_ours(d, D3DPT_TRIANGLELIST, d->idx, k / 3, ntl);
    }
}

/* Is there a FourCC texture on a stage in use? The software device lists
 * no such format. Windows 98 SE takes it in SetTexture and in the draw
 * call, draws nothing and fails in EndScene. */
int pipe_texture_unreadable(struct device *d)
{
    for (int s = 0; s < STAGES && d->tss[s][D3DTSS_COLOROP] != D3DTOP_DISABLE; s++) {
        LPDDRAWI_DDRAWSURFACE_LCL l = !d->tex[s] ? NULL : d->ver == 7 ? dd_lcl(d->tex[s]) : tex_lcl_of(d->tex[s]);
        if (l && (l->lpGbl->ddpfSurface.dwFlags & DDPF_FOURCC))
            return 1;
    }
    return 0;
}

int targets_lost(struct device *d)
{
    if (d->sound.rt == d->rt && d->sound.zb == d->zb && d->sound.changes == dd_changes->textures)
        return 0;
    if (dd_lost(d->rt) || (d->zb && dd_lost(d->zb)))
        return 1;
    d->sound.rt = d->rt;
    d->sound.zb = d->zb;
    d->sound.changes = dd_changes->textures;
    return 0;
}

/* a display driver takes as many coordinate sets as its caps say, of two
 * numbers each */
static int fvf_for_driver(struct device *d, DWORD fvf)
{
    int n = fvf_tex_count(fvf);
    return n <= (int)(d->drv->caps.dwFVFCaps & D3DFVFCAPS_TEXCOORDCOUNTMASK) && !(fvf >> 16) &&
           !(fvf & D3DFVF_RESERVED1);
}

/* a program's transformed vertices in our layout */
static void copy_tl(struct device *d, const struct vsrc *s, DWORD nv)
{
    for (DWORD i = 0; i < nv; i++) {
        struct tlv *t = &d->tl[i];
        memcpy(t, s->pos + i * s->pos_s, 16);
        t->diffuse = s->diffuse ? *(const DWORD *)(s->diffuse + i * s->diffuse_s) : 0xFFFFFFFF;
        t->specular = s->specular ? *(const DWORD *)(s->specular + i * s->specular_s) : 0xFF000000;
        plain_uv(t, s, i);
    }
}

/* Mostly every vertex is inside: that shows without the FPU. *r: what they
 * are clipped at, *depth: at the near and far planes too. */
static int all_inside(const struct device *d, const void *pos, DWORD nv, DWORD size, struct rectf *r, int *depth)
{
    if (!geom_guard(d, r))
        *r = (struct rectf){ (float)d->vp.dwX, (float)d->vp.dwY, (float)(d->vp.dwX + d->vp.dwWidth),
                             (float)(d->vp.dwY + d->vp.dwHeight) };
    *depth = d->zb && d->rs[D3DRENDERSTATE_ZENABLE];
    int x0 = r->left > 0 ? bits(r->left) : 0, y0 = r->top > 0 ? bits(r->top) : 0, x1 = bits(r->right), y1 = bits(r->bottom);
    int z1 = *depth ? 0x3F7FFFFF : 0x7F800000;
    for (const BYTE *p = pos, *end = p + nv * size; p < end; p += size) {
        const int __attribute__((may_alias)) *b = (const int __attribute__((may_alias)) *)p;
        if (b[0] < x0 || b[0] > x1 || b[1] < y0 || b[1] > y1 || b[2] < 0 || b[2] > z1 || b[3] <= 0 || b[3] > 0x7F800000)
            return 0;
    }
    return 1;
}

/* Clip a program's transformed vertices for a display driver, as Windows
 * 98 SE does: at the viewport or the driver's guard band, and in depth
 * only with a depth buffer.
 * There z = 1 is outside, so that a flat polygon in the far plane is not
 * drawn (D3DPROBE, "far"). < 0: nothing is left, 0: nothing to clip. */
static int clip_tl(struct device *d, const struct vsrc *s, DWORD nv, const WORD *idx, DWORD ni)
{
    struct tlv v;
    WORD all = 0xFFFF, any = 0;
    struct rectf r;
    int depth;
    if (all_inside(d, s->pos, nv, s->pos_s, &r, &depth))
        return 0;
    for (DWORD i = 0; i < nv; i++) {
        memcpy(&v, s->pos + i * s->pos_s, 16);
        WORD c = geom_screen_code(&v, &r, depth);
        d->clipc[i] = c;
        if (idx)
            continue;
        if (!(v.rhw > 0))
            return 0;                   /* no way back to clip space */
        all &= c;
        any |= c;
    }
    /* the vertices between the indexed ones may hold anything */
    for (DWORD i = 0; idx && i < ni; i++) {
        memcpy(&v, s->pos + idx[i] * s->pos_s, 16);
        if (!(v.rhw > 0))
            return 0;
        all &= d->clipc[idx[i]];
        any |= d->clipc[idx[i]];
    }
    return all ? -1 : any != 0;
}

/* Leave out the vertices before the first indexed one and after the last.
 * Half-Life draws two triangles at a time from a buffer of 32768 vertices,
 * the unused ones not even filled in. 0: an index is past the end, or there
 * is no memory; then nothing changes. */
static int vertices_in_use(struct device *d, struct vsrc *s, DWORD *nv, const WORD **idx, DWORD ni)
{
    DWORD lo, hi;
    index_range(*idx, ni, &lo, &hi);
    if (!ni || hi >= *nv)
        return 0;
    if (lo) {
        if (ni > d->ridx_max) {
            WORD *w = mem_grow(d->ridx, d->ridx_max * sizeof *w, (ni + 1024) * sizeof *w);
            if (!w)
                return 0;
            d->ridx = w;
            d->ridx_max = ni + 1024;
        }
        renumber(d->ridx, *idx, ni, lo);
        *idx = d->ridx;
        s->pos += lo * s->pos_s;
        if (s->codes) s->codes += lo;
        if (s->normal) s->normal += lo * s->normal_s;
        if (s->diffuse) s->diffuse += lo * s->diffuse_s;
        if (s->specular) s->specular += lo * s->specular_s;
        for (int i = 0; i < s->ntex; i++)
            if (s->tex[i]) s->tex[i] += lo * s->tex_s[i];
    }
    *nv = hi - lo + 1;
    return 1;
}

/* Vertices that ProcessVertices left in clip space (objects.c, process).
 * Returns 0 where the draw uses none of them. */
static int copy_coded(struct device *d, const struct vsrc *s, DWORD nv, const WORD *idx, DWORD ni)
{
    WORD any = 0;
    for (DWORD i = 0; i < (idx ? ni : nv); i++)
        any |= s->codes[idx ? idx[i] : i];
    if (!any)
        return 0;
    geom_update(d);
    copy_tl(d, s, nv);
    for (DWORD i = 0; i < nv; i++) {
        struct tlv *t = &d->tl[i];
        if ((d->clipc[i] = s->codes[i])) {
            t->x = 2 * t->x - t->rhw;
            t->y = 2 * t->y - t->rhw;
        }
    }
    return 1;
}

/* Many small draw calls with a program's transformed vertices, from a
 * vertex buffer or not, by indices or in their order (idx NULL), with little or nothing between them but another texture: the
 * vertices in use and the primitive go behind those that wait. 0: nothing drawn, pipe_draw has to. */
int pipe_draw_short(struct device *d, D3DPRIMITIVETYPE pt, DWORD fvf, const BYTE *v, DWORD n, const WORD *idx, DWORD ni,
                    int buffer)
{
    BYTE op;
    switch (pt) {
    case D3DPT_TRIANGLELIST:  op = idx ? D3DDP2OP_INDEXEDTRIANGLELIST2 : D3DDP2OP_TRIANGLELIST; break;
    case D3DPT_TRIANGLESTRIP: op = idx ? D3DDP2OP_INDEXEDTRIANGLESTRIP : D3DDP2OP_TRIANGLESTRIP; break;
    case D3DPT_TRIANGLEFAN:   op = idx ? D3DDP2OP_INDEXEDTRIANGLEFAN : D3DDP2OP_TRIANGLEFAN; break;
    default: return 0;
    }
    if (!idx)
        ni = n;
    if (ni < 3 || ni > 16384 || (batching && batching != d) || !d->batch || !d->in_scene ||
        d->rs[D3DRENDERSTATE_ZENABLE] == D3DZB_USEW)
        return 0;
    if (fvf != d->short_fvf) {
        if ((fvf & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW || !d->drv->native || !fvf_for_driver(d, fvf))
            return 0;
        d->short_fvf = fvf;
        d->short_size = fvf_size(fvf);
    }
    DWORD np = ni - 2;
    if (pt == D3DPT_TRIANGLELIST) {
        np = ni / 3;
        ni = np * 3;
    }
    if (d->short_stages == ~0u) {
        route_tci(d, 0);
        DWORD on = 0, all = d->drv->caps.wMaxTextureBlendStages;
        if (all > STAGES)
            all = STAGES;
        while (on < all && d->tss[on][D3DTSS_COLOROP] != D3DTOP_DISABLE)
            on++;
        for (DWORD i = on; i < all; i++)
            pipe_texmap(d, i, 0);
        d->short_stages = on;
    }
    DWORD lo, hi, size = d->short_size;
    if (idx) {
        index_range(idx, ni, &lo, &hi);
    } else {
        lo = 0;
        hi = ni - 1;
    }
    DWORD nv = hi - lo + 1;
    if (hi >= n || nv > BATCH_DRAW)
        return 0;
    struct rectf r;
    int depth;
    if (!buffer && d->rs[D3DRENDERSTATE_CLIPPING] && !all_inside(d, v + lo * size, nv, size, &r, &depth))
        return 0;
    if (!hal_short_draw(d))
        return 0;
    DWORD len = sizeof(D3DHAL_DP2COMMAND) + sizeof(D3DHAL_DP2STARTVERTEX) + (idx ? ni * sizeof(WORD) : 0);
    if (d->batch_drawn && (d->batch_fvf != fvf || (d->batch_n + nv) * size > BATCH_MAX || d->cmd_len + len > d->cmd_max))
        pipe_flush(d, NULL, 0, 0);
    if (d->cmd_len + len > d->cmd_max)
        return 0;
    DWORD at = d->batch_drawn ? d->batch_n : 0;
    d->batch_fvf = fvf;
    d->batch_drawn = 1;
    d->stats.dwVerticesProcessed += n;
    if (batching == d)
        hal_short_mark(d);
    else
        hal_mark(d);
    struct { D3DHAL_DP2COMMAND c; D3DHAL_DP2STARTVERTEX s; } __attribute__((packed)) *c = (void *)(d->cmd + d->cmd_len);
    c->c.bCommand = op;
    c->c.bReserved = 0;
    c->c.wPrimitiveCount = (WORD)np;
    c->s.wVStart = (WORD)at;
    d->last_cmd = d->cmd_len;
    d->cmd_len += len;
    d->batch_n = at + nv;
    if (idx)
        renumber((WORD *)(c + 1), idx, ni, lo);
    copy_near(d->batch + at * size, v + lo * size, nv, size, near_far(d));
    return 1;
}

HRESULT pipe_draw(struct device *d, D3DPRIMITIVETYPE pt, const struct vsrc *s, DWORD nv,
                  const WORD *idx, DWORD ni, DWORD flags)
{
    if (pt < D3DPT_POINTLIST || pt > D3DPT_TRIANGLEFAN)
        return DDERR_INVALIDPARAMS;
    if (nv > 65535)
        return DDERR_INVALIDPARAMS;
    if (targets_lost(d))
        return DDERR_SURFACELOST;
    if (!d->drv->display && pipe_texture_unreadable(d)) {
        d->scene_failed = 1;
        return D3D_OK;
    }
    HRESULT hr = before_draw(d);
    if (FAILED(hr))
        return hr;
    d->stats.dwVerticesProcessed += nv;
    struct vsrc used = *s;
    int in_range = !idx || vertices_in_use(d, &used, &nv, &idx, ni);
    s = &used;
    if ((s->fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) {
        if (s->codes) {
            if (!in_range)
                return ni ? DDERR_INVALIDPARAMS : D3D_OK;
            if (!pipe_tl_reserve(d, nv))
                return DDERR_OUTOFMEMORY;
            if (copy_coded(d, s, nv, idx, ni)) {
                vertices_have(d, s->diffuse != NULL, s->specular != NULL, s->ntex);
                return draw_tlv(d, pt, nv, idx, ni, 0);
            }
        }
        if (d->drv->display && !s->buffer && d->rs[D3DRENDERSTATE_CLIPPING] && nv) {
            if (!pipe_tl_reserve(d, nv))
                return DDERR_OUTOFMEMORY;
            if (!in_range)
                return ni ? DDERR_INVALIDPARAMS : D3D_OK;
            int clip = clip_tl(d, s, nv, idx, ni);
            if (clip < 0)
                return D3D_OK;
            if (clip) {
                geom_update(d);
                copy_tl(d, s, nv);
                vertices_have(d, s->diffuse != NULL, s->specular != NULL, s->ntex);
                d->tl_screen = 1;
                hr = draw_tlv(d, pt, nv, idx, ni, 0);
                d->tl_screen = 0;
                return hr;
            }
        }
        /* what goes to the batch is mended there (copy_near) */
        int far_ = 0, plain = !d->legacy && s->pos_s == fvf_size(s->fvf) &&
                              (!d->drv->native || fvf_for_driver(d, s->fvf));
        int look = near_far(d) && !(plain && d->drv->native && d->batch && nv <= BATCH_DRAW);
        for (DWORD i = 0; look && i < nv && !far_; i++)
            far_ = at_far(((const float *)(s->pos + i * s->pos_s))[2]);
        if (far_ || !plain) {
            /* strided, padded, or more than the driver takes: copy into our layout */
            if (!pipe_tl_reserve(d, nv))
                return DDERR_OUTOFMEMORY;
            copy_tl(d, s, nv);
            struct vsrc t;
            if (d->drv->native) {
                vertices_have(d, s->diffuse != NULL, s->specular != NULL, s->ntex);
                const void *v = vertices_out(d, nv);
                if (!v)
                    return DDERR_OUTOFMEMORY;
                vsrc_from_fvf(&t, d->vout_fvf, v, 0);
            } else {
                bound_far(d, nv);
                vsrc_from_fvf(&t, TLV_FVF, d->tl, 0);
            }
            return draw_tl(d, pt, &t, nv, idx, ni);
        }
        return draw_tl(d, pt, s, nv, idx, ni);
    }
    /* untransformed */
    if (!in_range)
        return ni ? DDERR_INVALIDPARAMS : D3D_OK;
    if (!pipe_tl_reserve(d, nv))
        return DDERR_OUTOFMEMORY;
    geom_update(d);
    int light;
    if (d->ver == 7)
        light = d->rs[D3DRENDERSTATE_LIGHTING] != 0;
    else
        light = (s->fvf & D3DFVF_NORMAL) && !(flags & D3DDP_DONOTLIGHT);
    if (geom_transform(d, s, 0, nv, d->tl, d->clipc) && !(flags & D3DDP_DONOTCLIP))
        return D3D_OK;                              /* all outside one plane */
    geom_shade(d, s, 0, nv, d->tl, light);
    if (flags & D3DDP_DONOTCLIP || !d->rs[D3DRENDERSTATE_CLIPPING])
        memset(d->clipc, 0, nv * sizeof *d->clipc);
    int all_ = (d->drv->caps.dwFVFCaps & D3DFVFCAPS_DONOTSTRIPELEMENTS) != 0;
    int sets = d->sets_given ? s->ntex : d->tss[1][D3DTSS_COLOROP] == D3DTOP_DISABLE ? 1 : 2;
    vertices_have(d, all_ || light || s->diffuse,
                  all_ || s->specular || d->rs[D3DRENDERSTATE_FOGENABLE] || (light && d->rs[D3DRENDERSTATE_SPECULARENABLE]),
                  all_ && !sets ? 1 : sets);
    return draw_tlv(d, pt, nv, idx, ni, 1);
}

HRESULT pipe_draw_processed(struct device *d, D3DPRIMITIVETYPE pt, DWORD nv, const WORD *idx, DWORD ni)
{
    if (targets_lost(d))
        return DDERR_SURFACELOST;
    HRESULT hr = before_draw(d);
    if (FAILED(hr))
        return hr;
    vertices_have(d, 1, 1, 2);
    return draw_tlv(d, pt, nv, idx, ni, 1);
}

