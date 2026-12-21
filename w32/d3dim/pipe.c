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
 *   primitive; indexed strips and fans become indexed triangle lists;
 * - untransformed vertices go through the geometry pipeline (geom.c) into
 *   our transformed vertices; triangles crossing the clip volume are
 *   clipped, the rest are sent as INDEXEDTRIANGLELIST2 (lines as
 *   INDEXEDLINELIST, points as POINTS).
 *
 * Every draw call is sent at once (our choice: a software driver gains
 * nothing from batching, and the program may lock the target any time).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

#define CMD_MAX 65536

void pipe_init(struct device *d)
{
    d->cmd = d->legacy ? NULL : mem_alloc(CMD_MAX);
    d->cmd_max = d->cmd ? CMD_MAX : 0;
    d->cmd_lcl.lpGbl = &d->cmd_gbl;
    d->cmd_gbl.fpVidMem = (FLATPTR)d->cmd;
    d->cmd_gbl.dwLinearSize = d->cmd_max;
    d->last_cmd = ~0u;
    memset(d->drs, 0xFF, sizeof d->drs);        /* nothing known: everything is sent once */
    memset(d->dtss, 0xFF, sizeof d->dtss);
    d->winfo[0] = d->winfo[1] = -1;
}

void pipe_free(struct device *d)
{
    mem_free(d->cmd);
    mem_free(d->tl);
    mem_free(d->clipc);
    mem_free(d->idx);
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
            memcpy(d->cmd + d->cmd_len, data, len);
            d->cmd_len += len;
            c->wStateCount++;
            return;
        }
    }
    pipe_cmd(d, op, 1, data, len);
}

void pipe_rs(struct device *d, DWORD rs, DWORD v)
{
    if (rs >= RS_MAX || d->drs[rs] == v)
        return;
    d->drs[rs] = v;
    if (d->legacy)
        return;
    D3DHAL_DP2RENDERSTATE s;
    s.RenderState = (D3DRENDERSTATETYPE)rs;
    s.dwState = v;
    append_record(d, D3DDP2OP_RENDERSTATE, &s, sizeof s);
}

void pipe_tss(struct device *d, DWORD stage, DWORD t, DWORD v)
{
    if (stage >= STAGES || t >= TSS_MAX || d->dtss[stage][t] == v)
        return;
    d->dtss[stage][t] = v;
    if (d->legacy)
        return;
    D3DHAL_DP2TEXTURESTAGESTATE s = { (WORD)stage, (WORD)t, v };
    append_record(d, D3DDP2OP_TEXTURESTAGESTATE, &s, sizeof s);
}

HRESULT pipe_flush(struct device *d, const void *verts, DWORD fvf, DWORD nverts)
{
    if (!d->cmd_len)
        return D3D_OK;
    D3DHAL_DRAWPRIMITIVES2DATA dp;
    memset(&dp, 0, sizeof dp);
    dp.dwhContext = d->ctx;
    dp.dwFlags = D3DHALDP2_USERMEMVERTICES;
    dp.dwVertexType = fvf;
    dp.lpDDCommands = &d->cmd_lcl;
    dp.dwCommandOffset = 0;
    dp.dwCommandLength = d->cmd_len;
    dp.lpVertices = (void *)verts;
    dp.dwVertexOffset = 0;
    dp.dwVertexLength = nverts;
    dp.lpdwRStates = d->drs;
    dp.dwVertexSize = fvf ? fvf_size(fvf) : 0;
    d->cmd_len = 0;
    d->last_cmd = ~0u;
    d->drv->DrawPrimitives2(&dp);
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
    if (!d->legacy && d->cmd_max < sizeof *cmd + header + sizeof(RECT))
        return DDERR_OUTOFMEMORY;
    for (DWORD i = 0; i < n; i++) {
        RECT a = { r[i].x1, r[i].y1, r[i].x2, r[i].y2 }, clipped;
        if (!rc_and(&clipped, &a, &vpr))
            continue;
        if (d->legacy) {
            HRESULT hr = legacy_clear(d, &clipped, flags, color, z);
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
    return pipe_flush(d, NULL, 0, 0);
}

/* ------------------------------------------------------------- vertices */

DWORD fvf_size(DWORD fvf)
{
    DWORD s;
    switch (fvf & D3DFVF_POSITION_MASK) {
    case D3DFVF_XYZ: s = 12; break;
    case D3DFVF_XYZRHW: s = 16; break;
    case D3DFVF_XYZB1: s = 16; break;
    case D3DFVF_XYZB2: s = 20; break;
    case D3DFVF_XYZB3: s = 24; break;
    case D3DFVF_XYZB4: s = 28; break;
    case D3DFVF_XYZB5: s = 32; break;
    default: return 0;
    }
    if (fvf & D3DFVF_NORMAL) s += 12;
    if (fvf & D3DFVF_RESERVED1) s += 4;
    if (fvf & D3DFVF_DIFFUSE) s += 4;
    if (fvf & D3DFVF_SPECULAR) s += 4;
    int nt = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    if (nt > 8)
        return 0;
    for (int i = 0; i < nt; i++) {
        DWORD f = (fvf >> (16 + i * 2)) & 3;
        s += f == D3DFVF_TEXTUREFORMAT1 ? 4 : f == D3DFVF_TEXTUREFORMAT3 ? 12 : f == D3DFVF_TEXTUREFORMAT4 ? 16 : 8;
    }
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
    switch (fvf & D3DFVF_POSITION_MASK) {
    case D3DFVF_XYZRHW: p += 16; break;
    case D3DFVF_XYZ: p += 12; break;
    default: p += 12 + 4 * (((fvf & D3DFVF_POSITION_MASK) - D3DFVF_XYZB1) / 2 + 1); break;
    }
    if (fvf & D3DFVF_NORMAL) { s->normal = p; s->normal_s = stride; p += 12; }
    if (fvf & D3DFVF_RESERVED1) p += 4;
    if (fvf & D3DFVF_DIFFUSE) { s->diffuse = p; s->diffuse_s = stride; p += 4; }
    if (fvf & D3DFVF_SPECULAR) { s->specular = p; s->specular_s = stride; p += 4; }
    s->ntex = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    for (int i = 0; i < s->ntex; i++) {
        DWORD f = (fvf >> (16 + i * 2)) & 3;
        int dim = f == D3DFVF_TEXTUREFORMAT1 ? 1 : f == D3DFVF_TEXTUREFORMAT3 ? 3 : f == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
        s->tex[i] = p;
        s->tex_s[i] = stride;
        s->tex_dim[i] = dim;
        p += dim * 4;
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
    s->ntex = (int)((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
    for (int i = 0; i < s->ntex; i++) {
        DWORD f = (fvf >> (16 + i * 2)) & 3;
        s->tex[i] = sd->textureCoords[i].lpvData;
        s->tex_s[i] = sd->textureCoords[i].dwStride;
        s->tex_dim[i] = f == D3DFVF_TEXTUREFORMAT1 ? 1 : f == D3DFVF_TEXTUREFORMAT3 ? 3 : f == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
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
    struct tlv *t = mem_alloc(m * sizeof *t);
    WORD *c = mem_alloc(m * sizeof *c);
    if (!t || !c) {
        mem_free(t);
        mem_free(c);
        return 0;
    }
    if (d->tl) {
        memcpy(t, d->tl, d->tl_max * sizeof *t);
        memcpy(c, d->clipc, d->tl_max * sizeof *c);
        mem_free(d->tl);
        mem_free(d->clipc);
    }
    d->tl = t;
    d->clipc = c;
    d->tl_max = m;
    return 1;
}

static int grow_idx(struct device *d, DWORD n)
{
    if (n <= d->idx_max)
        return 1;
    DWORD m = n + 1024;
    WORD *w = mem_alloc(m * 2);
    if (!w)
        return 0;
    if (d->idx) {
        memcpy(w, d->idx, d->idx_max * 2);
        mem_free(d->idx);
    }
    d->idx = w;
    d->idx_max = m;
    return 1;
}

/* the vertices of triangle t, flat-shading vertex first, the winding of a
 * list (odd strip triangles are turned round) */
void tri_of(D3DPRIMITIVETYPE pt, const WORD *idx, DWORD t, DWORD v[3])
{
    DWORD a, b, c;
    switch (pt) {
    case D3DPT_TRIANGLESTRIP:
        a = t; b = t + 1; c = t + 2;
        if (t & 1) { DWORD x = b; b = c; c = x; }
        break;
    case D3DPT_TRIANGLEFAN:
        a = t + 1; b = t + 2; c = 0;
        break;
    default:
        a = t * 3; b = a + 1; c = a + 2;
        break;
    }
    if (idx) { a = idx[a]; b = idx[b]; c = idx[c]; }
    v[0] = a; v[1] = b; v[2] = c;
}

void line_of(D3DPRIMITIVETYPE pt, const WORD *idx, DWORD l, DWORD v[2])
{
    DWORD a = pt == D3DPT_LINESTRIP ? l : l * 2, b = a + 1;
    if (idx) { a = idx[a]; b = idx[b]; }
    v[0] = a; v[1] = b;
}

/* Every batch must carry the same vertices. The implicit flush in
 * cmd_space is for state changes and has no vertex stream. */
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
            D3DHAL_DP2POINTS p = { (WORD)(j - i), ix[i] };
            if (d->cmd_max - d->cmd_len < sizeof(D3DHAL_DP2COMMAND) + sizeof p) {
                HRESULT hr = pipe_flush(d, base, fvf, nv);
                if (FAILED(hr))
                    return hr;
            }
            append_record(d, D3DDP2OP_POINTS, &p, sizeof p);
            i = j;
        }
        return pipe_flush(d, base, fvf, nv);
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
            ((D3DHAL_DP2STARTVERTEX *)(cmd + 1))->wVStart = 0;
        WORD *out = (WORD *)((BYTE *)(cmd + 1) + prefix);
        if (pt == D3DPT_LINELIST || pt == D3DPT_TRIANGLELIST)
            memcpy(out, ix + first * stride, bytes);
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
        first += n;
    }
    return pipe_flush(d, base, fvf, nv);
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

static void before_draw(struct device *d)
{
    if (d->rs[D3DRENDERSTATE_ZENABLE] == D3DZB_USEW)
        send_winfo(d);
    if (d->ver < 7) {
        /* the material of the light state handle (it may have changed) */
        struct material *m = d->lightstate[D3DLIGHTSTATE_MATERIAL] ? mat_by_handle(d->lightstate[D3DLIGHTSTATE_MATERIAL]) : NULL;
        D3DMATERIAL7 n;
        memset(&n, 0, sizeof n);
        if (m) {
            n.diffuse = m->m.diffuse;
            n.ambient = m->m.ambient;
            n.specular = m->m.specular;
            n.emissive = m->m.emissive;
            n.power = m->m.power;
        }
        if (memcmp(&n, &d->mat, sizeof n)) {
            d->mat = n;
            d->dirty |= DIRTY_LIGHTS;
        }
    }
}

/* ------------------------------------------------------------- drawing */

/* TEXCOORDINDEX for the driver: the program's own for its transformed
 * vertices; for ours, stage n's coordinates are set n (geom.c made them) */
static void route_tci(struct device *d, int ours)
{
    for (DWORD st = 0; st < 2; st++)
        pipe_tss(d, st, D3DTSS_TEXCOORDINDEX, ours ? st : d->tss[st][D3DTSS_TEXCOORDINDEX]);
}

static HRESULT draw_tl(struct device *d, D3DPRIMITIVETYPE pt, const struct vsrc *s, DWORD nv,
                       const WORD *idx, DWORD ni)
{
    route_tci(d, 0);
    DWORD np = prim_count(pt, idx ? ni : nv);
    if (!np)
        return D3D_OK;
    if (d->legacy)
        return legacy_draw(d, pt, idx, np, nv);
    DWORD fvf = s->fvf;
    const void *base = s->pos;
    if (idx)
        return draw_indexed(d, pt, idx, np, base, fvf, nv);
    if (pt == D3DPT_POINTLIST) {
        D3DHAL_DP2POINTS p = { (WORD)nv, 0 };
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
        WORD start = 0;
        pipe_cmd(d, op, (WORD)np, &start, sizeof start);
    }
    return pipe_flush(d, base, fvf, nv);
}

/* the polygon of a triangle cut by the clip volume, as a fan of new
 * vertices at the end of d->tl; for flat shading they all get the colour
 * of the first vertex */
static DWORD clip_tri(struct device *d, DWORD v[3], DWORD *ntl, WORD *out)
{
    struct tlv poly[20];
    struct tlv *in[3] = { &d->tl[v[0]], &d->tl[v[1]], &d->tl[v[2]] };
    WORD codes[3] = { d->clipc[v[0]], d->clipc[v[1]], d->clipc[v[2]] };
    int n = geom_clip_tri(d, in, codes, poly, 20);
    DWORD fd = in[0]->diffuse, fs = in[0]->specular;
    if (n < 3 || *ntl + (DWORD)n > 65535 || !pipe_tl_reserve(d, *ntl + (DWORD)n))
        return 0;
    int flat = d->rs[D3DRENDERSTATE_SHADEMODE] == D3DSHADE_FLAT;
    DWORD base = *ntl;
    for (int i = 0; i < n; i++) {
        d->tl[base + i] = poly[i];
        if (flat) {
            d->tl[base + i].diffuse = fd;
            d->tl[base + i].specular = fs;
        }
        d->clipc[base + i] = 0;
    }
    *ntl += (DWORD)n;
    for (int i = 1; i + 1 < n; i++) {
        out[(i - 1) * 3] = (WORD)base;
        out[(i - 1) * 3 + 1] = (WORD)(base + i);
        out[(i - 1) * 3 + 2] = (WORD)(base + i + 1);
    }
    return (DWORD)n - 2;
}

static HRESULT draw_tlv(struct device *d, D3DPRIMITIVETYPE pt, DWORD nv, const WORD *idx, DWORD ni)
{
    route_tci(d, 1);
    DWORD np = prim_count(pt, idx ? ni : nv);
    DWORD ntl = nv;
    if (pt == D3DPT_POINTLIST) {
        if (!grow_idx(d, np))
            return DDERR_OUTOFMEMORY;
        DWORD k = 0;
        for (DWORD i = 0; i < np; i++) {
            DWORD v = idx ? idx[i] : i;
            if (!d->clipc[v])
                d->idx[k++] = (WORD)v;
        }
        return draw_indexed(d, D3DPT_POINTLIST, d->idx, k, d->tl, TLV_FVF, ntl);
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
        return draw_indexed(d, D3DPT_LINELIST, d->idx, k / 2, d->tl, TLV_FVF, ntl);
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
        return draw_indexed(d, D3DPT_TRIANGLELIST, d->idx, k / 3, d->tl, TLV_FVF, ntl);
    }
}

HRESULT pipe_draw(struct device *d, D3DPRIMITIVETYPE pt, const struct vsrc *s, DWORD nv,
                  const WORD *idx, DWORD ni, DWORD flags)
{
    if (pt < D3DPT_POINTLIST || pt > D3DPT_TRIANGLEFAN)
        return DDERR_INVALIDPARAMS;
    if (nv > 65535)
        return DDERR_INVALIDPARAMS;
    if (dd_lost(d->rt) || (d->zb && dd_lost(d->zb)))
        return DDERR_SURFACELOST;
    before_draw(d);
    d->stats.dwVerticesProcessed += nv;
    if ((s->fvf & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) {
        if (d->legacy || s->pos_s != fvf_size(s->fvf)) {
            /* strided or padded: copy into our layout */
            if (!pipe_tl_reserve(d, nv))
                return DDERR_OUTOFMEMORY;
            for (DWORD i = 0; i < nv; i++) {
                struct tlv *t = &d->tl[i];
                memcpy(t, s->pos + i * s->pos_s, 16);
                t->diffuse = s->diffuse ? *(const DWORD *)(s->diffuse + i * s->diffuse_s) : 0xFFFFFFFF;
                t->specular = s->specular ? *(const DWORD *)(s->specular + i * s->specular_s) : 0xFF000000;
                const float *a = s->ntex > 0 ? (const float *)(s->tex[0] + i * s->tex_s[0]) : NULL;
                const float *b = s->ntex > 1 ? (const float *)(s->tex[1] + i * s->tex_s[1]) : NULL;
                t->u0 = a ? a[0] : 0; t->v0 = a && s->tex_dim[0] > 1 ? a[1] : 0;
                t->u1 = b ? b[0] : 0; t->v1 = b && s->tex_dim[1] > 1 ? b[1] : 0;
                d->clipc[i] = 0;
            }
            struct vsrc t;
            vsrc_from_fvf(&t, TLV_FVF, d->tl, 0);
            return draw_tl(d, pt, &t, nv, idx, ni);
        }
        return draw_tl(d, pt, s, nv, idx, ni);
    }
    /* untransformed */
    if (idx)
        for (DWORD i = 0; i < ni; i++)
            if (idx[i] >= nv)
                return DDERR_INVALIDPARAMS;
    if (!pipe_tl_reserve(d, nv))
        return DDERR_OUTOFMEMORY;
    geom_update(d);
    int light;
    if (d->ver == 7)
        light = d->rs[D3DRENDERSTATE_LIGHTING] != 0;
    else
        light = (s->fvf & D3DFVF_NORMAL) && !(flags & D3DDP_DONOTLIGHT);
    DWORD all = geom_process(d, s, 0, nv, d->tl, d->clipc, light);
    if (all && !(flags & D3DDP_DONOTCLIP))
        return D3D_OK;                              /* all outside one plane */
    if (flags & D3DDP_DONOTCLIP || !d->rs[D3DRENDERSTATE_CLIPPING])
        memset(d->clipc, 0, nv * sizeof *d->clipc);
    return draw_tlv(d, pt, nv, idx, ni);
}

HRESULT pipe_draw_processed(struct device *d, D3DPRIMITIVETYPE pt, DWORD nv, const WORD *idx, DWORD ni)
{
    if (dd_lost(d->rt) || (d->zb && dd_lost(d->zb)))
        return DDERR_SURFACELOST;
    before_draw(d);
    return draw_tlv(d, pt, nv, idx, ni);
}

