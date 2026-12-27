/* D3DIM.DLL for win98rw: the state of a device and the methods that set it.
 *
 * It is kept in the DirectX 7 form (render states, texture stage states,
 * transforms, one D3DVIEWPORT7, one D3DMATERIAL7, lights by index), and the
 * states of the older interfaces are translated into it:
 *
 * - D3DRENDERSTATE_TEXTUREHANDLE, TEXTUREMAPBLEND, TEXTUREADDRESS, the
 *   filter states, WRAPU/V become stage 0's texture and stage states
 *   (MODULATE takes the texture's alpha only when it has one, as the SDK
 *   describes);
 * - light states become render states and the material of a handle.
 *
 * Drivers then only see the DirectX 7 states (cmd.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but games set states thousands of times in a frame */
#include "methods.h"

void dev_default_states(struct device *d)
{
    DWORD *r = d->rs;
    memset(r, 0, sizeof d->rs);
    r[D3DRENDERSTATE_TEXTUREADDRESS] = D3DTADDRESS_WRAP;
    r[D3DRENDERSTATE_TEXTUREPERSPECTIVE] = TRUE;
    r[D3DRENDERSTATE_ZENABLE] = d->zb ? D3DZB_TRUE : D3DZB_FALSE;
    r[D3DRENDERSTATE_FILLMODE] = D3DFILL_SOLID;
    r[D3DRENDERSTATE_SHADEMODE] = D3DSHADE_GOURAUD;
    r[D3DRENDERSTATE_ROP2] = R2_COPYPEN;
    r[D3DRENDERSTATE_PLANEMASK] = 0xFFFFFFFF;
    r[D3DRENDERSTATE_ZWRITEENABLE] = TRUE;
    r[D3DRENDERSTATE_LASTPIXEL] = TRUE;
    r[D3DRENDERSTATE_TEXTUREMAG] = D3DFILTER_NEAREST;
    r[D3DRENDERSTATE_TEXTUREMIN] = D3DFILTER_NEAREST;
    r[D3DRENDERSTATE_SRCBLEND] = D3DBLEND_ONE;
    r[D3DRENDERSTATE_DESTBLEND] = D3DBLEND_ZERO;
    r[D3DRENDERSTATE_TEXTUREMAPBLEND] = D3DTBLEND_MODULATE;
    r[D3DRENDERSTATE_CULLMODE] = D3DCULL_CCW;
    r[D3DRENDERSTATE_ZFUNC] = D3DCMP_LESSEQUAL;
    r[D3DRENDERSTATE_ALPHAFUNC] = D3DCMP_ALWAYS;
    r[D3DRENDERSTATE_SPECULARENABLE] = d->ver < 7;
    r[D3DRENDERSTATE_FOGTABLEEND] = 0x3F800000;          /* 1.0f */
    r[D3DRENDERSTATE_FOGTABLEDENSITY] = 0x3F800000;
    r[D3DRENDERSTATE_TEXTUREADDRESSU] = D3DTADDRESS_WRAP;
    r[D3DRENDERSTATE_TEXTUREADDRESSV] = D3DTADDRESS_WRAP;
    r[D3DRENDERSTATE_ANISOTROPY] = 1;
    r[D3DRENDERSTATE_STENCILFAIL] = D3DSTENCILOP_KEEP;
    r[D3DRENDERSTATE_STENCILZFAIL] = D3DSTENCILOP_KEEP;
    r[D3DRENDERSTATE_STENCILPASS] = D3DSTENCILOP_KEEP;
    r[D3DRENDERSTATE_STENCILFUNC] = D3DCMP_ALWAYS;
    r[D3DRENDERSTATE_STENCILMASK] = 0xFFFFFFFF;
    r[D3DRENDERSTATE_STENCILWRITEMASK] = 0xFFFFFFFF;
    r[D3DRENDERSTATE_TEXTUREFACTOR] = 0xFFFFFFFF;
    r[D3DRENDERSTATE_CLIPPING] = TRUE;
    r[D3DRENDERSTATE_LIGHTING] = TRUE;
    r[D3DRENDERSTATE_COLORVERTEX] = TRUE;
    r[D3DRENDERSTATE_LOCALVIEWER] = TRUE;
    r[D3DRENDERSTATE_DIFFUSEMATERIALSOURCE] = D3DMCS_COLOR1;
    r[D3DRENDERSTATE_SPECULARMATERIALSOURCE] = D3DMCS_COLOR2;
    r[D3DRENDERSTATE_AMBIENTMATERIALSOURCE] = D3DMCS_MATERIAL;
    r[D3DRENDERSTATE_EMISSIVEMATERIALSOURCE] = D3DMCS_MATERIAL;
    for (int s = 0; s < STAGES; s++) {
        DWORD *t = d->tss[s];
        memset(t, 0, sizeof d->tss[s]);
        t[D3DTSS_COLOROP] = s ? D3DTOP_DISABLE : D3DTOP_MODULATE;
        t[D3DTSS_COLORARG1] = D3DTA_TEXTURE;
        t[D3DTSS_COLORARG2] = D3DTA_CURRENT;
        t[D3DTSS_ALPHAOP] = s ? D3DTOP_DISABLE : D3DTOP_SELECTARG1;
        t[D3DTSS_ALPHAARG1] = D3DTA_TEXTURE;
        t[D3DTSS_ALPHAARG2] = D3DTA_CURRENT;
        t[D3DTSS_ADDRESS] = t[D3DTSS_ADDRESSU] = t[D3DTSS_ADDRESSV] = D3DTADDRESS_WRAP;
        t[D3DTSS_MAGFILTER] = D3DTFG_POINT;
        t[D3DTSS_MINFILTER] = D3DTFN_POINT;
        t[D3DTSS_MIPFILTER] = D3DTFP_NONE;
        t[D3DTSS_MAXANISOTROPY] = 1;
    }
    d->lightstate[D3DLIGHTSTATE_COLORMODEL] = D3DCOLOR_RGB;
    d->lightstate[D3DLIGHTSTATE_FOGEND] = 0x3F800000;
    d->lightstate[D3DLIGHTSTATE_FOGDENSITY] = 0x3F800000;
    d->lightstate[D3DLIGHTSTATE_COLORVERTEX] = TRUE;
}

/* the texture of stage 0 for the old interfaces' texture handle */
static void legacy_texture(struct device *d)
{
    LPDDRAWI_DDRAWSURFACE_LCL l = tex_lcl(d->tex_handle);
    pipe_tss(d, 0, D3DTSS_TEXTUREMAP, l ? d->tex_handle : 0);
}

/* TEXTUREMAPBLEND as stage states (the SDK's table); MODULATE's alpha
 * depends on the texture, so this runs again when the texture changes */
static void legacy_blend(struct device *d)
{
    DWORD cop, aop;
    LPDDRAWI_DDRAWSURFACE_LCL l = tex_lcl(d->texmap[0]);
    int tex_alpha = l && (l->lpGbl->ddpfSurface.dwFlags & DDPF_ALPHAPIXELS);
    switch (d->rs[D3DRENDERSTATE_TEXTUREMAPBLEND]) {
    case D3DTBLEND_DECAL:
    case D3DTBLEND_COPY:
        cop = D3DTOP_SELECTARG1; aop = D3DTOP_SELECTARG1; break;
    case D3DTBLEND_DECALALPHA:
        cop = D3DTOP_BLENDTEXTUREALPHA; aop = D3DTOP_SELECTARG2; break;
    case D3DTBLEND_MODULATEALPHA:
        cop = D3DTOP_MODULATE; aop = D3DTOP_MODULATE; break;
    case D3DTBLEND_ADD:
        cop = D3DTOP_ADD; aop = D3DTOP_SELECTARG2; break;
    case D3DTBLEND_MODULATE:
    default:
        cop = D3DTOP_MODULATE; aop = tex_alpha ? D3DTOP_SELECTARG1 : D3DTOP_SELECTARG2; break;
    }
    const DWORD *t = d->tss[0];         /* mostly another texture of the same kind */
    if (!d->recording && t[D3DTSS_COLOROP] == cop && t[D3DTSS_ALPHAOP] == aop && t[D3DTSS_COLORARG1] == D3DTA_TEXTURE &&
        t[D3DTSS_COLORARG2] == D3DTA_CURRENT && t[D3DTSS_ALPHAARG1] == D3DTA_TEXTURE &&
        t[D3DTSS_ALPHAARG2] == D3DTA_CURRENT)
        return;
    dev_set_tss(d, 0, D3DTSS_COLOROP, cop);
    dev_set_tss(d, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev_set_tss(d, 0, D3DTSS_COLORARG2, D3DTA_CURRENT);
    dev_set_tss(d, 0, D3DTSS_ALPHAOP, aop);
    dev_set_tss(d, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev_set_tss(d, 0, D3DTSS_ALPHAARG2, D3DTA_CURRENT);
}

/* The last word of a filter's name is the filter in a mipmap, LINEARMIP
 * the blend of two mipmaps (D3DPROBE, "old filter", on Windows 98 SE) */
static DWORD mag_of(DWORD f) { return f == D3DFILTER_NEAREST || f == D3DFILTER_MIPNEAREST || f == D3DFILTER_LINEARMIPNEAREST ? D3DTFG_POINT : D3DTFG_LINEAR; }

static void min_of(struct device *d, DWORD f)
{
    DWORD mn = D3DTFN_POINT, mp = D3DTFP_NONE;
    switch (f) {
    case D3DFILTER_LINEAR: mn = D3DTFN_LINEAR; break;
    case D3DFILTER_MIPNEAREST: mp = D3DTFP_POINT; break;
    case D3DFILTER_MIPLINEAR: mn = D3DTFN_LINEAR; mp = D3DTFP_POINT; break;
    case D3DFILTER_LINEARMIPNEAREST: mp = D3DTFP_LINEAR; break;
    case D3DFILTER_LINEARMIPLINEAR: mn = D3DTFN_LINEAR; mp = D3DTFP_LINEAR; break;
    }
    dev_set_tss(d, 0, D3DTSS_MINFILTER, mn);
    dev_set_tss(d, 0, D3DTSS_MIPFILTER, mp);
}

/* What else a render state changes than what the driver has */
enum {
    RS_LIGHTS = DIRTY_LIGHTS,
    RS_XFORM = DIRTY_XFORM,
    RS_SHADE = DIRTY_SHADE,
    /* The texture's states from before the texture stages. A DrawPrimitives2
     * driver gets them from the old interfaces as they are (D3DPROBE, "old
     * filter"): it decides what they mean, and the texture stages keep their
     * values, so that setting a stage to the value it has does nothing. */
    RS_STAGE = 0x40,
    RS_WRAP = 0x80,
};
static const BYTE rs_kind[RS_MAX] = {
    [D3DRENDERSTATE_TEXTUREHANDLE] = RS_STAGE,
    [D3DRENDERSTATE_TEXTUREADDRESS] = RS_STAGE,
    [D3DRENDERSTATE_TEXTUREADDRESSU] = RS_STAGE,
    [D3DRENDERSTATE_TEXTUREADDRESSV] = RS_STAGE,
    [D3DRENDERSTATE_TEXTUREMAG] = RS_STAGE,
    [D3DRENDERSTATE_TEXTUREMIN] = RS_STAGE,
    [D3DRENDERSTATE_TEXTUREMAPBLEND] = RS_STAGE,
    [D3DRENDERSTATE_BORDERCOLOR] = RS_STAGE,
    [D3DRENDERSTATE_MIPMAPLODBIAS] = RS_STAGE,
    [D3DRENDERSTATE_ANISOTROPY] = RS_STAGE,
    [D3DRENDERSTATE_WRAPU] = RS_WRAP,
    [D3DRENDERSTATE_WRAPV] = RS_WRAP,
    [D3DRENDERSTATE_CLIPPLANEENABLE] = RS_XFORM,
    [D3DRENDERSTATE_VERTEXBLEND] = RS_XFORM,
    [D3DRENDERSTATE_AMBIENT] = RS_LIGHTS,
    [D3DRENDERSTATE_LIGHTING] = RS_LIGHTS,
    [D3DRENDERSTATE_COLORVERTEX] = RS_LIGHTS,
    [D3DRENDERSTATE_LOCALVIEWER] = RS_LIGHTS,
    [D3DRENDERSTATE_NORMALIZENORMALS] = RS_LIGHTS,
    [D3DRENDERSTATE_DIFFUSEMATERIALSOURCE] = RS_LIGHTS,
    [D3DRENDERSTATE_SPECULARMATERIALSOURCE] = RS_LIGHTS,
    [D3DRENDERSTATE_AMBIENTMATERIALSOURCE] = RS_LIGHTS,
    [D3DRENDERSTATE_EMISSIVEMATERIALSOURCE] = RS_LIGHTS,
    [D3DRENDERSTATE_FOGVERTEXMODE] = RS_LIGHTS,
    [D3DRENDERSTATE_RANGEFOGENABLE] = RS_LIGHTS,
    [D3DRENDERSTATE_SPECULARENABLE] = RS_SHADE,
    [D3DRENDERSTATE_FOGENABLE] = RS_SHADE,
    [D3DRENDERSTATE_FOGTABLEMODE] = RS_SHADE,
    [D3DRENDERSTATE_FOGSTART] = RS_SHADE,
    [D3DRENDERSTATE_FOGEND] = RS_SHADE,
    [D3DRENDERSTATE_FOGDENSITY] = RS_SHADE,
};

/* a texture's state of the old interfaces, as the stage 0 states it means */
static void old_texture_state(struct device *d, DWORD rs, DWORD v)
{
    switch (rs) {
    case D3DRENDERSTATE_TEXTUREMAPBLEND: legacy_blend(d); break;
    case D3DRENDERSTATE_TEXTUREADDRESS:
        dev_set_tss(d, 0, D3DTSS_ADDRESSU, v);
        dev_set_tss(d, 0, D3DTSS_ADDRESSV, v);
        break;
    case D3DRENDERSTATE_TEXTUREADDRESSU: dev_set_tss(d, 0, D3DTSS_ADDRESSU, v); break;
    case D3DRENDERSTATE_TEXTUREADDRESSV: dev_set_tss(d, 0, D3DTSS_ADDRESSV, v); break;
    case D3DRENDERSTATE_TEXTUREMAG: dev_set_tss(d, 0, D3DTSS_MAGFILTER, mag_of(v)); break;
    case D3DRENDERSTATE_TEXTUREMIN: min_of(d, v); break;
    case D3DRENDERSTATE_BORDERCOLOR: dev_set_tss(d, 0, D3DTSS_BORDERCOLOR, v); break;
    case D3DRENDERSTATE_MIPMAPLODBIAS: dev_set_tss(d, 0, D3DTSS_MIPMAPLODBIAS, v); break;
    case D3DRENDERSTATE_ANISOTROPY: dev_set_tss(d, 0, D3DTSS_MAXANISOTROPY, v); break;
    }
}

void dev_set_rs(struct device *d, DWORD rs, DWORD v)
{
    if (rs >= RS_MAX)
        return;
    if (d->recording) {
        d->recording->rs[rs] = v;
        d->recording->rs_mask[rs / 32] |= 1u << (rs % 32);
        return;
    }
    DWORD kind = rs_kind[rs];
    int by_driver = d->drv->native && d->ver < 7;
    if (d->rs[rs] != v) {
        d->rs[rs] = v;
        if (kind & RS_STAGE)
            d->stale |= STALE_TEXTURE;
        else if (d->legacy && legacy_place[rs]) {
            DWORD i = legacy_place[rs] - 1u;
            d->changed[i / 32] |= 1u << (i % 32);
            d->stale |= STALE_REST;
        }
        d->dirty |= (int)kind & (DIRTY_LIGHTS | DIRTY_XFORM | DIRTY_SHADE);
    } else if (d->drs[rs] == v && (!(kind & (RS_STAGE | RS_WRAP)) || (by_driver && rs != D3DRENDERSTATE_TEXTUREHANDLE)))
        return;                         /* there already, for the driver too */
    if (rs == D3DRENDERSTATE_TEXTUREHANDLE) {
        if (by_driver && d->by_handle && d->tex_handle == v && d->texmap[0] == v)
            return;
        d->tex_handle = v;
        legacy_texture(d);
        if (!by_driver)
            legacy_blend(d);
        else if (!d->by_handle) {       /* sent by hal_before_draw */
            d->drs[D3DRENDERSTATE_TEXTUREHANDLE] = ~0u;
            d->by_handle = 1;
        }
        return;
    }
    if (kind & RS_STAGE && !by_driver) {
        old_texture_state(d, rs, v);
        return;
    }
    if (kind & RS_WRAP) {
        v = (d->rs[D3DRENDERSTATE_WRAPU] ? D3DWRAP_U : 0) | (d->rs[D3DRENDERSTATE_WRAPV] ? D3DWRAP_V : 0);
        d->rs[rs = D3DRENDERSTATE_WRAP0] = v;
    }
    pipe_rs(d, rs, v);
}

void dev_set_tss(struct device *d, DWORD stage, DWORD t, DWORD v)
{
    if (stage >= STAGES || t >= TSS_MAX)
        return;
    if (d->recording) {
        d->recording->tss[stage][t] = v;
        d->recording->tss_mask[stage] |= 1u << t;
        return;
    }
    /* a stage that goes on or off: shading_from_states and stages_count count them */
    if (t == D3DTSS_COLOROP && (v == D3DTOP_DISABLE) != (d->tss[stage][t] == D3DTOP_DISABLE)) {
        d->dirty |= DIRTY_SHADE;
        d->stages_on = ~0u;
    }
    d->tss[stage][t] = v;
    d->settled[stage][t] = ~0u;
    if (t == D3DTSS_TEXCOORDINDEX)
        d->tci_ours = -1;
    if (t == D3DTSS_TEXCOORDINDEX || t == D3DTSS_TEXTURETRANSFORMFLAGS)
        d->dirty |= DIRTY_SHADE;
    if (t == D3DTSS_ADDRESSU || t == D3DTSS_ADDRESSV)
        d->settled[stage][D3DTSS_ADDRESS] = ~0u;
    if (t == D3DTSS_ADDRESS) {
        d->settled[stage][D3DTSS_ADDRESSU] = d->settled[stage][D3DTSS_ADDRESSV] = ~0u;
        d->tss[stage][D3DTSS_ADDRESSU] = d->tss[stage][D3DTSS_ADDRESSV] = v;
        pipe_tss(d, stage, D3DTSS_ADDRESSU, v);
        pipe_tss(d, stage, D3DTSS_ADDRESSV, v);
        return;
    }
    pipe_tss(d, stage, t, v);
}

HRESULT dev_set_texture(struct device *d, DWORD stage, IUnknown *tex)
{
    if (stage >= STAGES)
        return DDERR_INVALIDPARAMS;
    if (tex == d->tex[stage] && !d->by_handle && !d->recording &&
        d->texmap[stage] == (tex ? d->tex_l[stage]->lpSurfMore->dwSurfaceHandle : 0))
        return D3D_OK;                  /* it is there, by the same handle */
    DWORD h = 0;
    LPDDRAWI_DDRAWSURFACE_LCL l = NULL;
    if (tex) {
        l = d->ver == 7 ? dd_lcl(tex) : tex_lcl_of(tex);
        if (!l)
            return DDERR_INVALIDPARAMS;
        h = tex_handle(l);
        if (!h)
            return DDERR_OUTOFMEMORY;
    }
    if (d->recording) {
        d->recording->tex[stage] = tex;
        d->recording->tex_mask |= 1u << stage;
        return D3D_OK;
    }
    if (tex)
        IUnknown_AddRef(tex);
    if (d->tex[stage])
        IUnknown_Release(d->tex[stage]);
    d->tex[stage] = tex;
    d->tex_l[stage] = l;
    if (stage < 2 && !d->drv->display) {
        d->cubes &= ~(1 << stage);
        if (l && (l->lpSurfMore->ddsCapsEx.dwCaps2 & DDSCAPS2_CUBEMAP))
            d->cubes |= 1 << stage;
    }
    if (!stage && d->by_handle) {
        d->by_handle = 0;
        d->dtss[0][D3DTSS_TEXTUREMAP] = ~0u;
    }
    pipe_tss(d, stage, D3DTSS_TEXTUREMAP, h);
    return D3D_OK;
}

void dev_set_lightstate(struct device *d, DWORD s, DWORD v)
{
    if (s >= 16)
        return;
    d->lightstate[s] = v;
    switch (s) {
    case D3DLIGHTSTATE_MATERIAL: d->dirty |= DIRTY_MAT; break;
    case D3DLIGHTSTATE_AMBIENT: dev_set_rs(d, D3DRENDERSTATE_AMBIENT, v); break;
    case D3DLIGHTSTATE_FOGMODE: dev_set_rs(d, D3DRENDERSTATE_FOGVERTEXMODE, v); break;
    case D3DLIGHTSTATE_FOGSTART: dev_set_rs(d, D3DRENDERSTATE_FOGSTART, v); break;
    case D3DLIGHTSTATE_FOGEND: dev_set_rs(d, D3DRENDERSTATE_FOGEND, v); break;
    case D3DLIGHTSTATE_FOGDENSITY: dev_set_rs(d, D3DRENDERSTATE_FOGDENSITY, v); break;
    case D3DLIGHTSTATE_COLORVERTEX: dev_set_rs(d, D3DRENDERSTATE_COLORVERTEX, v); break;
    }
}

/* -------------------------------------------- viewports and lights */

RECT viewport_drawn(const struct device *d)
{
    DWORD w = d->rt->lpGbl->wWidth, h = d->rt->lpGbl->wHeight;
    RECT r;
    r.left = (LONG)(d->vp.dwX < w ? d->vp.dwX : w);
    r.top = (LONG)(d->vp.dwY < h ? d->vp.dwY : h);
    r.right = (LONG)(d->vp.dwWidth < w - (DWORD)r.left ? (DWORD)r.left + d->vp.dwWidth : w);
    r.bottom = (LONG)(d->vp.dwHeight < h - (DWORD)r.top ? (DWORD)r.top + d->vp.dwHeight : h);
    return r;
}

void dev_set_viewport7(struct device *d, const D3DVIEWPORT7 *vp)
{
    d->vp = *vp;
    d->dirty |= DIRTY_VP;
    D3DHAL_DP2VIEWPORTINFO vi = { vp->dwX, vp->dwY, vp->dwWidth, vp->dwHeight };
    if (d->drv->display && viewport_over(d)) {      /* the software rasterizer looks itself */
        RECT r = viewport_drawn(d);
        vi = (D3DHAL_DP2VIEWPORTINFO){ (DWORD)r.left, (DWORD)r.top, (DWORD)(r.right - r.left), (DWORD)(r.bottom - r.top) };
    }
    pipe_cmd(d, D3DDP2OP_VIEWPORTINFO, 1, &vi, sizeof vi);
    D3DHAL_DP2ZRANGE zr = { vp->dvMinZ, vp->dvMaxZ };
    if (!d->drv->native || zr.dvMinZ != d->zrange[0] || zr.dvMaxZ != d->zrange[1])
        pipe_cmd(d, D3DDP2OP_ZRANGE, 1, &zr, sizeof zr);
    d->zrange[0] = zr.dvMinZ;
    d->zrange[1] = zr.dvMaxZ;
}

int dev_light_slot(struct device *d, DWORD i)
{
    if ((int)i >= d->nlights) {
        if (i > 4096)
            return 0;
        int n = (int)i + 8;
        struct light7 *l = mem_grow(d->lights, (unsigned)d->nlights * sizeof *l, (unsigned)n * sizeof *l);
        if (!l)
            return 0;
        d->lights = l;
        d->nlights = n;
    }
    return 1;
}

/* ----------------------------------------------------- their methods */

HRESULT WINAPI d_GetRenderState(void *This, D3DRENDERSTATETYPE s, DWORD *v)
{
    if (!v || (DWORD)s >= RS_MAX)
        return DDERR_INVALIDPARAMS;
    const struct device *d = DEV(This);
    *v = s == D3DRENDERSTATE_TEXTUREHANDLE ? d->tex_handle : d->rs[s];
    return D3D_OK;
}

HRESULT WINAPI d_SetRenderState(void *This, D3DRENDERSTATETYPE s, DWORD v)
{
    struct device *d = DEV(This);
    if ((DWORD)s >= RS_MAX || !s)
        return DDERR_INVALIDPARAMS;
    if (s == D3DRENDERSTATE_TEXTUREHANDLE && v && !tex_lcl(v))
        return DDERR_INVALIDPARAMS;
    dev_set_rs(d, s, v);
    return D3D_OK;
}

HRESULT WINAPI d_GetLightState(void *This, D3DLIGHTSTATETYPE s, DWORD *v)
{
    if (!v || (DWORD)s >= 16 || !s)
        return DDERR_INVALIDPARAMS;
    *v = DEV(This)->lightstate[s];
    return D3D_OK;
}

HRESULT WINAPI d_SetLightState(void *This, D3DLIGHTSTATETYPE s, DWORD v)
{
    if ((DWORD)s >= 16 || !s)
        return DDERR_INVALIDPARAMS;
    if (s == D3DLIGHTSTATE_MATERIAL && v && !mat_by_handle(v))
        return DDERR_INVALIDPARAMS;
    dev_set_lightstate(DEV(This), s, v);
    return D3D_OK;
}

static D3DMATRIX *transform_of(struct device *d, D3DTRANSFORMSTATETYPE t)
{
    switch (t) {
    case D3DTRANSFORMSTATE_WORLD: return &d->world;
    case D3DTRANSFORMSTATE_VIEW: return &d->view;
    case D3DTRANSFORMSTATE_PROJECTION: return &d->proj;
    case D3DTRANSFORMSTATE_WORLD1: case D3DTRANSFORMSTATE_WORLD2: case D3DTRANSFORMSTATE_WORLD3:
        return &d->world_n[t - D3DTRANSFORMSTATE_WORLD1];
    default:
        if (t >= D3DTRANSFORMSTATE_TEXTURE0 && t <= D3DTRANSFORMSTATE_TEXTURE7)
            return &d->texm[t - D3DTRANSFORMSTATE_TEXTURE0];
        return NULL;
    }
}

static int transform_dirt(D3DTRANSFORMSTATETYPE t)
{
    return t == D3DTRANSFORMSTATE_WORLD ? DIRTY_WORLD : t == D3DTRANSFORMSTATE_VIEW ? DIRTY_XFORM | DIRTY_LIGHTS : DIRTY_XFORM;
}

HRESULT WINAPI d_SetTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
{
    struct device *d = DEV(This);
    D3DMATRIX *dst = transform_of(d, t);
    if (!m || !dst)
        return DDERR_INVALIDPARAMS;
    if (d->recording) {
        d->recording->trans[t] = *m;
        d->recording->trans_mask |= 1u << t;
        return D3D_OK;
    }
    *dst = *m;
    d->dirty |= transform_dirt(t);
    d->same = 0;                        /* the W range */
    return D3D_OK;
}

HRESULT WINAPI d_GetTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
{
    D3DMATRIX *src = transform_of(DEV(This), t);
    if (!m || !src)
        return DDERR_INVALIDPARAMS;
    *m = *src;
    return D3D_OK;
}

/* changes the device even while a state block records, as on Windows 98 */
HRESULT WINAPI d_MultiplyTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
{
    struct device *d = DEV(This);
    D3DMATRIX *dst = transform_of(d, t);
    if (!m || !dst)
        return DDERR_INVALIDPARAMS;
    mat_mul(dst, m, dst);
    d->dirty |= transform_dirt(t);
    d->same = 0;                        /* the W range */
    return D3D_OK;
}

HRESULT WINAPI d_SetClipStatus(void *This, D3DCLIPSTATUS *s)
{
    if (!s)
        return DDERR_INVALIDPARAMS;
    DEV(This)->clipstatus = *s;
    return D3D_OK;
}

HRESULT WINAPI d_GetClipStatus(void *This, D3DCLIPSTATUS *s)
{
    if (!s)
        return DDERR_INVALIDPARAMS;
    *s = DEV(This)->clipstatus;
    return D3D_OK;
}

/* ------------------------------------------------------------ textures */

HRESULT WINAPI d_GetTexture(void *This, DWORD stage, IUnknown **out)
{
    struct device *d = DEV(This);
    if (!out || stage >= STAGES)
        return DDERR_INVALIDPARAMS;
    *out = d->tex[stage];
    if (*out)
        IUnknown_AddRef(*out);
    return D3D_OK;
}

HRESULT WINAPI d_SetTexture(void *This, DWORD stage, IUnknown *tex)
{
    return dev_set_texture(DEV(This), stage, tex);
}

HRESULT WINAPI d_GetTextureStageState(void *This, DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD *v)
{
    struct device *d = DEV(This);
    if (!v || stage >= STAGES || (DWORD)t >= TSS_MAX)
        return DDERR_INVALIDPARAMS;
    *v = d->tss[stage][t];
    return D3D_OK;
}

static __attribute__((noinline)) HRESULT WINAPI set_stage_state(void *This, DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD v)
{
    if (stage >= STAGES || (DWORD)t >= TSS_MAX || !t)
        return DDERR_INVALIDPARAMS;
    struct device *d = DEV(This);
    dev_set_tss(d, stage, t, v);
    const DWORD *sent = d->dtss[stage];
    if (!d->recording && t != D3DTSS_TEXTUREMAP &&
        (t == D3DTSS_ADDRESS ? sent[D3DTSS_ADDRESSU] == v && sent[D3DTSS_ADDRESSV] == v : sent[t] == v))
        d->settled[stage][t] = v;
    return D3D_OK;
}

/* Games set the whole stage for every draw call. A value that is there
 * already, for the driver too, ends here with nothing put on the stack:
 * one function for each interface that has the method. */
#define SET_STAGE_STATE(name, i)                                                                                   \
__attribute__((naked)) HRESULT WINAPI name(void *This, DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD v)     \
{                                                                                                                  \
    __asm__("movl 8(%%esp), %%eax\n\tmovl 12(%%esp), %%ecx\n\t"                                                   \
            "cmpl %0, %%eax\n\tjae 1f\n\tcmpl %1, %%ecx\n\tjae 1f\n\t"                                             \
            "shll %2, %%eax\n\tmovl 16(%%esp), %%edx\n\taddl %%ecx, %%eax\n\tmovl 4(%%esp), %%ecx\n\t"           \
            "cmpl $-1, %%edx\n\tje 1f\n\tcmpl %%edx, %c3(%%ecx,%%eax,4)\n\tjne 1f\n\txorl %%eax, %%eax\n\tret $16\n" \
            "1:\n\tjmp %c4"                                                                                        \
            :: "i"(STAGES), "i"(TSS_MAX), "i"(5), "i"(offsetof(struct device, settled) - offsetof(struct device, i)), \
               "i"(set_stage_state));                                                                              \
}
_Static_assert(TSS_MAX == 1 << 5, "the shift in SET_STAGE_STATE");
SET_STAGE_STATE(d3_SetTextureStageState, i3)
SET_STAGE_STATE(d7_SetTextureStageState, i7)

HRESULT WINAPI d_ValidateDevice(void *This, DWORD *passes)
{
    struct device *d = DEV(This);
    if (d->legacy) {
        HRESULT hr = legacy_validate(d);
        if (passes)
            *passes = SUCCEEDED(hr);
        return hr;
    }
    if (passes)
        *passes = 1;
    if (d->drv->native)
        return hal_validate(d, passes);
    /* everything the software device takes, it draws in one pass */
    for (int s = 0; s < STAGES; s++) {
        DWORD op = d->tss[s][D3DTSS_COLOROP];
        if (op == D3DTOP_DISABLE)
            break;
        if (op == D3DTOP_BUMPENVMAP || op == D3DTOP_BUMPENVMAPLUMINANCE)
            return D3DERR_UNSUPPORTEDCOLOROPERATION;
    }
    if (pipe_texture_unreadable(d))
        return DDERR_INVALIDPARAMS;
    return D3D_OK;
}

HRESULT WINAPI d_SwapTextureHandles(void *This, void *t1, void *t2)
{
    LPDDRAWI_DDRAWSURFACE_LCL a = tex_lcl_of(t1), b = tex_lcl_of(t2);
    if (!a || !b)
        return DDERR_INVALIDPARAMS;
    HRESULT hr = tex_swap_handles(a, b);
    struct device *d = DEV(This);
    if (SUCCEEDED(hr) && (d->tex_handle == a->lpSurfMore->dwSurfaceHandle ||
                          d->tex_handle == b->lpSurfMore->dwSurfaceHandle))
        legacy_blend(d);
    return hr;
}

/* ------------------- viewport, material, lights and planes of Direct3D 7 */

HRESULT WINAPI d7_SetViewport(IDirect3DDevice7 *This, D3DVIEWPORT7 *vp)
{
    struct device *d = DEV(This);
    if (!vp)
        return DDERR_INVALIDPARAMS;
    DWORD w = d->rt->lpGbl->wWidth, h = d->rt->lpGbl->wHeight;
    if (vp->dwX > w || vp->dwWidth > w - vp->dwX || vp->dwY > h || vp->dwHeight > h - vp->dwY)
        return DDERR_INVALIDPARAMS;
    /* a range without a depth gets a thin one, as on SE (DDRULES, targets) */
    D3DVIEWPORT7 v = *vp;
    if (v.dvMaxZ <= v.dvMinZ)
        v.dvMaxZ = v.dvMinZ + 0.001f;
    if (d->recording) {
        d->recording->vp = v;
        d->recording->has_vp = 1;
        return D3D_OK;
    }
    dev_set_viewport7(d, &v);
    return D3D_OK;
}

HRESULT WINAPI d7_GetViewport(IDirect3DDevice7 *This, D3DVIEWPORT7 *vp)
{
    if (!vp)
        return DDERR_INVALIDPARAMS;
    *vp = DEV(This)->vp;
    return D3D_OK;
}

HRESULT WINAPI d7_SetMaterial(IDirect3DDevice7 *This, D3DMATERIAL7 *m)
{
    struct device *d = DEV(This);
    if (!m)
        return DDERR_INVALIDPARAMS;
    if (d->recording) {
        d->recording->mat = *m;
        d->recording->has_mat = 1;
        return D3D_OK;
    }
    d->mat = *m;
    d->dirty |= DIRTY_LIGHTS;
    return D3D_OK;
}

HRESULT WINAPI d7_GetMaterial(IDirect3DDevice7 *This, D3DMATERIAL7 *m)
{
    if (!m)
        return DDERR_INVALIDPARAMS;
    *m = DEV(This)->mat;
    return D3D_OK;
}

/* light i, NULL if the program never set it */
struct light7 *dev_light(struct device *d, DWORD i)
{
    return (int)i < d->nlights && d->lights[i].set ? &d->lights[i] : NULL;
}

HRESULT WINAPI d7_SetLight(IDirect3DDevice7 *This, DWORD i, D3DLIGHT7 *l)
{
    struct device *d = DEV(This);
    if (!l || l->dltType < D3DLIGHT_POINT || l->dltType > D3DLIGHT_DIRECTIONAL)
        return DDERR_INVALIDPARAMS;
    if (l->dvRange < 0 || l->dvRange > LIGHT_RANGE_MAX)
        return DDERR_INVALIDPARAMS;
    if (l->dltType == D3DLIGHT_SPOT &&
        (l->dvAttenuation0 < 0 || l->dvAttenuation1 < 0 || l->dvAttenuation2 < 0 ||
         l->dvTheta < 0 || l->dvTheta > l->dvPhi || l->dvPhi > 3.1415927f))
        return DDERR_INVALIDPARAMS;     /* DDRULES, lights */
    if (d->recording) {
        struct blocklight *b = block_light(d->recording, i);
        if (!b)
            return DDERR_OUTOFMEMORY;
        b->l = *l;
        b->has_l = 1;
        return D3D_OK;
    }
    if (!dev_light_slot(d, i))
        return DDERR_OUTOFMEMORY;
    d->lights[i].l = *l;
    d->lights[i].set = 1;
    d->dirty |= DIRTY_LIGHTS;
    return D3D_OK;
}

HRESULT WINAPI d7_GetLight(IDirect3DDevice7 *This, DWORD i, D3DLIGHT7 *l)
{
    struct light7 *from = dev_light(DEV(This), i);
    if (!l || !from)
        return DDERR_INVALIDPARAMS;
    *l = from->l;
    return D3D_OK;
}

HRESULT WINAPI d7_LightEnable(IDirect3DDevice7 *This, DWORD i, BOOL on)
{
    struct device *d = DEV(This);
    if (d->recording) {
        struct blocklight *b = block_light(d->recording, i);
        if (!b)
            return DDERR_OUTOFMEMORY;
        b->on = on != 0;
        b->has_on = 1;
        return D3D_OK;
    }
    if (!dev_light(d, i)) {
        /* enabling a light never set makes the default light (SDK) */
        if (!dev_light_slot(d, i))
            return DDERR_OUTOFMEMORY;
        D3DLIGHT7 *l = &d->lights[i].l;
        memset(l, 0, sizeof *l);
        l->dltType = D3DLIGHT_DIRECTIONAL;
        l->dcvDiffuse.r = l->dcvDiffuse.g = l->dcvDiffuse.b = 1;
        l->dvDirection.z = 1;
        d->lights[i].set = 1;
    }
    d->lights[i].enabled = on != 0;
    d->dirty |= DIRTY_LIGHTS;
    return D3D_OK;
}

HRESULT WINAPI d7_GetLightEnable(IDirect3DDevice7 *This, DWORD i, BOOL *on)
{
    struct light7 *l = dev_light(DEV(This), i);
    if (!on || !l)
        return DDERR_INVALIDPARAMS;
    *on = l->enabled ? 128 : 0;      /* any non-zero value; Windows gives 128 */
    return D3D_OK;
}

HRESULT WINAPI d7_SetClipPlane(IDirect3DDevice7 *This, DWORD i, D3DVALUE *p)
{
    struct device *d = DEV(This);
    if (!p || i >= 6)
        return DDERR_INVALIDPARAMS;
    if (d->recording) {
        memcpy(d->recording->clip[i], p, sizeof d->recording->clip[i]);
        d->recording->clip_mask |= 1u << i;
        return D3D_OK;
    }
    memcpy(d->clipplane[i], p, sizeof d->clipplane[i]);
    d->dirty |= DIRTY_XFORM;
    return D3D_OK;
}

HRESULT WINAPI d7_GetClipPlane(IDirect3DDevice7 *This, DWORD i, D3DVALUE *p)
{
    struct device *d = DEV(This);
    if (!p || i >= 6)
        return DDERR_INVALIDPARAMS;
    memcpy(p, d->clipplane[i], sizeof d->clipplane[i]);
    return D3D_OK;
}
