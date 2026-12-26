/* D3DIM.DLL for win98rw: devices, IDirect3DDevice 1, 2, 3 and 7.
 *
 * One device object serves the version it was made for. Its state is kept
 * in the DirectX 7 form (render states, texture stage states, transforms,
 * one D3DVIEWPORT7, one D3DMATERIAL7, lights by index); the older
 * interfaces' objects and states are translated into it:
 *
 * - D3DRENDERSTATE_TEXTUREHANDLE, TEXTUREMAPBLEND, TEXTUREADDRESS, the
 *   filter states, WRAPU/V become stage 0's texture and stage states
 *   (MODULATE takes the texture's alpha only when it has one, as the SDK
 *   describes);
 * - light states become render states and the material of a handle;
 * - the lights of the current viewport become lights 0..n.
 *
 * Drivers then only see the DirectX 7 states (pipe.c).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

const IDirect3DDeviceVtbl dev1_vt;
const IDirect3DDevice2Vtbl dev2_vt;
const IDirect3DDevice3Vtbl dev3_vt;
const IDirect3DDevice7Vtbl dev7_vt;

static inline __attribute__((always_inline)) struct device *device_of(void *iface)
{
    if (!iface)
        return NULL;
    const void *vt = *(const void **)iface;
    if (vt == &dev7_vt) return CONTAINING_RECORD(iface, struct device, i7);
    if (vt == &dev3_vt) return CONTAINING_RECORD(iface, struct device, i3);
    if (vt == &dev2_vt) return CONTAINING_RECORD(iface, struct device, i2);
    if (vt == &dev1_vt) return CONTAINING_RECORD(iface, struct device, i1);
    return NULL;
}
struct device *dev_from(void *iface) { return device_of(iface); }
#define DEV(i) dev_from(i)

static void *dev_iface(struct device *d)
{
    switch (d->ver) {
    case 1: return &d->i1;
    case 2: return &d->i2;
    case 3: return &d->i3;
    default: return &d->i7;
    }
}

/* -------------------------------------------------------------- states */

static void default_states(struct device *d)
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

/* The texture's states from before the texture stages. A DrawPrimitives2
 * driver gets them from the old interfaces as they are (D3DPROBE, "old
 * filter"): it decides what they mean, and the texture stages keep their
 * values, so that setting a stage to the value it has does nothing. */
static int before_stages(DWORD rs)
{
    switch (rs) {
    case D3DRENDERSTATE_TEXTUREADDRESS:
    case D3DRENDERSTATE_TEXTUREADDRESSU:
    case D3DRENDERSTATE_TEXTUREADDRESSV:
    case D3DRENDERSTATE_TEXTUREMAG:
    case D3DRENDERSTATE_TEXTUREMIN:
    case D3DRENDERSTATE_TEXTUREMAPBLEND:
    case D3DRENDERSTATE_BORDERCOLOR:
    case D3DRENDERSTATE_MIPMAPLODBIAS:
    case D3DRENDERSTATE_ANISOTROPY:
        return 1;
    }
    return 0;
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
    d->rs[rs] = v;
    if (d->drv->native && d->ver < 7 && before_stages(rs)) {
        pipe_rs(d, rs, v);
        return;
    }
    switch (rs) {
    case D3DRENDERSTATE_TEXTUREHANDLE:
        d->tex_handle = v;
        legacy_texture(d);
        if (d->drv->native && d->ver < 7) {
            if (!d->by_handle)
                d->drs[D3DRENDERSTATE_TEXTUREHANDLE] = ~0u;
            d->by_handle = 1;
            return;                     /* sent by hal_before_draw */
        }
        legacy_blend(d);
        return;
    case D3DRENDERSTATE_TEXTUREMAPBLEND:
        legacy_blend(d);
        return;
    case D3DRENDERSTATE_TEXTUREADDRESS:
        dev_set_tss(d, 0, D3DTSS_ADDRESSU, v);
        dev_set_tss(d, 0, D3DTSS_ADDRESSV, v);
        return;
    case D3DRENDERSTATE_TEXTUREADDRESSU: dev_set_tss(d, 0, D3DTSS_ADDRESSU, v); return;
    case D3DRENDERSTATE_TEXTUREADDRESSV: dev_set_tss(d, 0, D3DTSS_ADDRESSV, v); return;
    case D3DRENDERSTATE_TEXTUREMAG: dev_set_tss(d, 0, D3DTSS_MAGFILTER, mag_of(v)); return;
    case D3DRENDERSTATE_TEXTUREMIN: min_of(d, v); return;
    case D3DRENDERSTATE_BORDERCOLOR: dev_set_tss(d, 0, D3DTSS_BORDERCOLOR, v); return;
    case D3DRENDERSTATE_MIPMAPLODBIAS: dev_set_tss(d, 0, D3DTSS_MIPMAPLODBIAS, v); return;
    case D3DRENDERSTATE_ANISOTROPY: dev_set_tss(d, 0, D3DTSS_MAXANISOTROPY, v); return;
    case D3DRENDERSTATE_WRAPU:
    case D3DRENDERSTATE_WRAPV: {
        DWORD w = (d->rs[D3DRENDERSTATE_WRAPU] ? D3DWRAP_U : 0) | (d->rs[D3DRENDERSTATE_WRAPV] ? D3DWRAP_V : 0);
        d->rs[D3DRENDERSTATE_WRAP0] = w;
        pipe_rs(d, D3DRENDERSTATE_WRAP0, w);
        return;
    }
    case D3DRENDERSTATE_CLIPPLANEENABLE:
    case D3DRENDERSTATE_VERTEXBLEND:
        d->dirty |= DIRTY_XFORM;
        break;
    case D3DRENDERSTATE_AMBIENT:
    case D3DRENDERSTATE_LIGHTING:
    case D3DRENDERSTATE_COLORVERTEX:
    case D3DRENDERSTATE_LOCALVIEWER:
    case D3DRENDERSTATE_NORMALIZENORMALS:
    case D3DRENDERSTATE_DIFFUSEMATERIALSOURCE:
    case D3DRENDERSTATE_SPECULARMATERIALSOURCE:
    case D3DRENDERSTATE_AMBIENTMATERIALSOURCE:
    case D3DRENDERSTATE_EMISSIVEMATERIALSOURCE:
    case D3DRENDERSTATE_FOGVERTEXMODE:
    case D3DRENDERSTATE_RANGEFOGENABLE:
        d->dirty |= DIRTY_LIGHTS;
        break;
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
    d->tss[stage][t] = v;
    d->settled[stage][t] = ~0u;
    if (t == D3DTSS_COLOROP || t == D3DTSS_TEXCOORDINDEX)
        d->short_stages = ~0u;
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
    DWORD h = 0;
    if (tex) {
        LPDDRAWI_DDRAWSURFACE_LCL l = d->ver == 7 ? dd_lcl(tex) : tex_lcl_of(tex);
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
    if (tex == d->tex[stage] && h == d->texmap[stage] && !d->by_handle)
        return D3D_OK;
    if (tex)
        IUnknown_AddRef(tex);
    if (d->tex[stage])
        IUnknown_Release(d->tex[stage]);
    d->tex[stage] = tex;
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

void dev_set_viewport7(struct device *d, const D3DVIEWPORT7 *vp)
{
    d->vp = *vp;
    d->dirty |= DIRTY_VP;
    D3DHAL_DP2VIEWPORTINFO vi = { vp->dwX, vp->dwY, vp->dwWidth, vp->dwHeight };
    pipe_cmd(d, D3DDP2OP_VIEWPORTINFO, 1, &vi, sizeof vi);
    D3DHAL_DP2ZRANGE zr = { vp->dvMinZ, vp->dvMaxZ };
    if (!d->drv->native || zr.dvMinZ != d->zrange[0] || zr.dvMaxZ != d->zrange[1])
        pipe_cmd(d, D3DDP2OP_ZRANGE, 1, &zr, sizeof zr);
    d->zrange[0] = zr.dvMinZ;
    d->zrange[1] = zr.dvMaxZ;
}

/* all of the render target */
static void whole_target(struct device *d)
{
    D3DVIEWPORT7 vp = { 0, 0, d->rt->lpGbl->wWidth, d->rt->lpGbl->wHeight, 0, 1 };
    dev_set_viewport7(d, &vp);
}

void dev_viewport_changed(struct device *d, struct viewport *v)
{
    D3DVIEWPORT7 vp;
    vp_to7(v, &vp);
    d->cur_vp = v;
    dev_set_viewport7(d, &vp);
}

static void light2_to7(const D3DLIGHT2 *s, D3DLIGHT7 *o)
{
    memset(o, 0, sizeof *o);
    o->dltType = s->dltType == D3DLIGHT_PARALLELPOINT ? D3DLIGHT_DIRECTIONAL : s->dltType;
    o->dcvDiffuse = s->dcvColor;
    if (!(s->dwSize == sizeof(D3DLIGHT2) && (s->dwFlags & D3DLIGHT_NO_SPECULAR)))
        o->dcvSpecular = s->dcvColor;
    o->dvPosition = s->dvPosition;
    o->dvDirection = s->dvDirection;
    if (s->dltType == D3DLIGHT_PARALLELPOINT) {
        /* light from the position towards the origin (our reading of the SDK) */
        o->dvDirection.x = -s->dvPosition.x;
        o->dvDirection.y = -s->dvPosition.y;
        o->dvDirection.z = -s->dvPosition.z;
    }
    o->dvRange = s->dvRange > 0 ? s->dvRange : LIGHT_RANGE_MAX;
    o->dvFalloff = s->dvFalloff;
    o->dvAttenuation0 = s->dvAttenuation0;
    o->dvAttenuation1 = s->dvAttenuation1;
    o->dvAttenuation2 = s->dvAttenuation2;
    if (!o->dvAttenuation0 && !o->dvAttenuation1 && !o->dvAttenuation2)
        o->dvAttenuation0 = 1;
    o->dvTheta = s->dvTheta;
    o->dvPhi = s->dvPhi;
}

static int light_slot(struct device *d, DWORD i)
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

void dev_lights_from_viewport(struct device *d)
{
    for (int i = 0; i < d->nlights; i++)
        d->lights[i].enabled = 0;
    if (d->cur_vp) {
        DWORD i = 0;
        for (struct light *l = d->cur_vp->lights; l; l = l->next) {
            if (!(l->l.dwFlags & D3DLIGHT_ACTIVE))
                continue;
            if (!light_slot(d, i))
                break;
            light2_to7(&l->l, &d->lights[i].l);
            d->lights[i].enabled = d->lights[i].set = 1;
            i++;
        }
    }
    d->dirty |= DIRTY_LIGHTS;
}

void dev_make_current(struct device *d, struct viewport *v)
{
    IDirect3DViewport3_AddRef(&v->iface);           /* DeleteViewport drops it */
    if (d->cur_vp)
        IDirect3DViewport3_Release(&d->cur_vp->iface);
    dev_viewport_changed(d, v);
    dev_lights_from_viewport(d);
}

/* --------------------------------------------------------------- clear */

HRESULT dev_clear(struct device *d, DWORD n, const D3DRECT *r, DWORD flags, DWORD color, float z, DWORD stencil)
{
    if (!flags || (flags & ~(D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)))
        return DDERR_INVALIDPARAMS;
    if ((flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && !d->zb)
        return D3DERR_ZBUFFER_NOTPRESENT;
    if ((flags & D3DCLEAR_STENCIL) && !(d->zb->lpGbl->ddpfSurface.dwFlags & DDPF_STENCILBUFFER))
        return D3DERR_STENCILBUFFER_NOTPRESENT;
    if (targets_lost(d))
        return DDERR_SURFACELOST;
    return pipe_clear(d, n, r, flags, color, z, stencil);
}

/* ------------------------------------------------------------ creation */

static int target_ok(LPDDRAWI_DDRAWSURFACE_LCL l, int ver)
{
    DDPIXELFORMAT *f = &l->lpGbl->ddpfSurface;
    if (f->dwFlags & DDPF_PALETTEINDEXED8) {
        if (f->dwRGBBitCount != 8)          /* 8-bit palettized: Ramp and the software devices */
            return 0;
    } else if (!(f->dwFlags & DDPF_RGB) ||
               (f->dwRGBBitCount != 16 && f->dwRGBBitCount != 24 && f->dwRGBBitCount != 32))
        return 0;
    if (ver == 7 && !(l->ddsCaps.dwCaps & DDSCAPS_3DDEVICE))
        return 0;
    return 1;
}

static void find_zbuffer(struct device *d)
{
    d->zb = NULL;
    d->zbuf = NULL;
    IDirectDrawSurface7 *s7, *z = NULL;
    if (FAILED(IUnknown_QueryInterface(d->target, &IID_IDirectDrawSurface7, (void **)&s7)))
        return;
    DDSCAPS2 caps = { DDSCAPS_ZBUFFER, 0, 0, { 0 } };
    if (SUCCEEDED(IDirectDrawSurface7_GetAttachedSurface(s7, &caps, &z))) {
        d->zb = dd_lcl(z);
        d->zbuf = (IUnknown *)z;
        IDirectDrawSurface7_Release(z);     /* the attachment keeps it */
    }
    IDirectDrawSurface7_Release(s7);
}

static HRESULT context_create(struct device *d)
{
    if (d->drv->display) {
        HRESULT hr = hal_target_ok(d->drv, d->rt, d->zb);
        if (FAILED(hr))
            return hr;
        if (!d->drv->native)
            return legacy_create(d);
        hr = hal_context(d);
        if (FAILED(hr))
            return hr;
    } else {
        tex_handle(d->rt);
        if (d->zb)
            tex_handle(d->zb);
    }
    D3DHAL_CONTEXTCREATEDATA cc;
    memset(&cc, 0, sizeof cc);
    cc.lpDDLcl = d->rt->lpSurfMore->lpDD_lcl;
    cc.lpDDSLcl = d->rt;
    cc.lpDDSZLcl = d->zb;
    /* a DirectX 7 driver gets the render states here, and in dwhContext
     * the version of the interface: 3 for DirectX 7, 0 for DirectX 3 */
    if (d->drv->native) {
        cc.dwPID = (DWORD)d->drs;
        cc.dwhContext = d->ver == 7 ? 3 : (ULONG_PTR)d->ver - 1;
    } else
        cc.dwPID = GetCurrentProcessId();
    DWORD rc = d->drv->ContextCreate(&cc);
    HRESULT hr = hal_result(rc, cc.ddrval);
    if (d->drv->native)
        TRACE("HAL ContextCreate %x context %x\n", hr, cc.dwhContext);
    d->ctx = cc.dwhContext;
    return hr;
}

static void context_destroy(struct device *d)
{
    if (d->legacy) {
        legacy_destroy(d);
        d->legacy = NULL;
        return;
    }
    D3DHAL_CONTEXTDESTROYDATA cd = { d->ctx, DD_OK };
    d->drv->ContextDestroy(&cd);
}

static struct device *devices;

/* no device works on the surfaces but the display driver's */
int dev_all_native(void)
{
    const struct device *d = devices;
    while (d && d->drv->native)
        d = d->next;
    return !d;
}

/* A new device tells a display driver its first render states, but not
 * these: they are only sent when a program changes them, as on Windows. */
static int rs_at_start(DWORD rs)
{
    switch (rs) {
    case RS_SCENECAPTURE:
    case D3DRENDERSTATE_ANTIALIAS:
    case D3DRENDERSTATE_MONOENABLE:
    case D3DRENDERSTATE_ROP2:
    case D3DRENDERSTATE_PLANEMASK:
    case D3DRENDERSTATE_SUBPIXEL:
    case D3DRENDERSTATE_SUBPIXELX:
    case D3DRENDERSTATE_STIPPLEENABLE:
    case D3DRENDERSTATE_EDGEANTIALIAS:
        return 0;
    }
    return rs < D3DRENDERSTATE_STIPPLEPATTERN00 || rs > D3DRENDERSTATE_STIPPLEPATTERN31;
}

HRESULT dev_create(struct d3d *d3d, int ver, IUnknown *d3d_iface, REFCLSID guid, IUnknown *surf, void **out)
{
    const struct d3d_driver *drv = drv_find(guid, ver);
    if (!drv)
        return ver == 7 ? DDERR_INVALIDPARAMS : DDERR_INVALIDDIRECTDRAWGUID;
    LPDDRAWI_DDRAWSURFACE_LCL rt = dd_lcl(surf);
    if (!rt)
        return DDERR_INVALIDPARAMS;
    if (!target_ok(rt, ver))
        return (rt->ddsCaps.dwCaps & DDSCAPS_3DDEVICE) || ver != 7 ? DDERR_INVALIDPIXELFORMAT : DDERR_INVALIDCAPS;
    struct device *d = mem_alloc(sizeof *d);
    if (!d)
        return DDERR_OUTOFMEMORY;
    d->i1.lpVtbl = (IDirect3DDeviceVtbl *)&dev1_vt;
    d->i2.lpVtbl = (IDirect3DDevice2Vtbl *)&dev2_vt;
    d->i3.lpVtbl = (IDirect3DDevice3Vtbl *)&dev3_vt;
    d->i7.lpVtbl = (IDirect3DDevice7Vtbl *)&dev7_vt;
    d->ref = 1;
    d->ver = ver;
    d->d3d = d3d;
    d->drv = drv;
    d->d3d_iface = d3d_iface;
    IUnknown_AddRef(d3d_iface);
    d->target = surf;
    IUnknown_AddRef(surf);
    d->rt = rt;
    find_zbuffer(d);
    HRESULT hr = context_create(d);
    if (FAILED(hr)) {
        IUnknown_Release(surf);
        IUnknown_Release(d3d_iface);
        mem_free(d);
        return hr;
    }
    fpu_for_device(d);
    pipe_init(d);
    default_states(d);
    mat_identity(&d->world);
    mat_identity(&d->view);
    mat_identity(&d->proj);
    for (int i = 0; i < 3; i++)
        mat_identity(&d->world_n[i]);
    for (int i = 0; i < 8; i++)
        mat_identity(&d->texm[i]);
    d->mat.power = 0;
    if (d->drv->native) {
        d->zrange[1] = 1;               /* what the driver starts with */
        D3DHAL_DP2WINFO w = { 1, 1 };
        pipe_cmd(d, D3DDP2OP_WINFO, 1, &w, sizeof w);
    }
    /* everything to the driver once */
    static const BYTE last[] = { D3DRENDERSTATE_TEXTUREMAG, D3DRENDERSTATE_TEXTUREMIN, D3DRENDERSTATE_TEXTUREMAPBLEND };
    for (DWORD i = 1; i < RS_MAX; i++)
        if (i != D3DRENDERSTATE_TEXTUREHANDLE && i != D3DRENDERSTATE_TEXTUREMAPBLEND &&
            !(d->drv->native && (i == D3DRENDERSTATE_TEXTUREMAG || i == D3DRENDERSTATE_TEXTUREMIN))) {
            d->drs[i] = d->drv->native && !rs_at_start(i) ? d->rs[i] : ~d->rs[i];
            pipe_rs(d, i, d->rs[i]);
        }
    for (DWORD s = 0; s < STAGES; s++)
        for (DWORD t = 1; t < TSS_MAX; t++)
            pipe_tss(d, s, t, d->tss[s][t]);
    for (int i = 0; i < 3 && d->drv->native && ver < 7; i++)
        pipe_rs(d, last[i], d->rs[last[i]]);
    whole_target(d);
    d->dirty = ~0;
    TRACE("device %p version %d (%s) on %ux%u %u bits%s\n", d, ver, drv->name, rt->lpGbl->wWidth,
          rt->lpGbl->wHeight, rt->lpGbl->ddpfSurface.dwRGBBitCount, d->zb ? " with a z-buffer" : "");
    d->next = devices;
    devices = d;
    *out = dev_iface(d);
    return D3D_OK;
}

static void free_block(struct stateblock *b)
{
    if (b)
        mem_free(b->lights);
    mem_free(b);
}

static void forget_texture(struct stateblock *b, LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    for (int i = 0; i < STAGES; i++)
        if (b->tex[i] && dd_lcl(b->tex[i]) == lcl)
            b->tex[i] = NULL;
}

/* A state block has no reference to its textures, as on Windows 98. One
 * that goes away leaves no texture in the block. */
void dev_surface_gone(LPDDRAWI_DDRAWSURFACE_LCL lcl)
{
    for (struct device *d = devices; d; d = d->next) {
        for (struct stateblock *b = d->blocks; b; b = b->next)
            forget_texture(b, lcl);
        if (d->recording)
            forget_texture(d->recording, lcl);
    }
}

void dev_forget_handle(DWORD h)
{
    for (struct device *d = devices; d; d = d->next) {
        if (!d->drv->native)
            continue;
        for (DWORD i = 0; i < STAGES; i++)
            if (d->dtss[i][D3DTSS_TEXTUREMAP] == h)
                pipe_texmap(d, i, 0);
        if (d->drs[D3DRENDERSTATE_TEXTUREHANDLE] == h)
            pipe_rs(d, D3DRENDERSTATE_TEXTUREHANDLE, 0);
        pipe_flush(d, NULL, 0, 0);
    }
}

/* The driver and its contexts outlive a process that leaves its devices
 * behind. */
void dev_all_contexts_gone(void)
{
    pipe_wait(NULL);
    for (; devices; devices = devices->next)
        if (devices->drv->display)
            context_destroy(devices);
}

static void dev_destroy(struct device *d)
{
    TRACE("device %p goes\n", d);
    if (d->batch_drawn && !targets_lost(d))
        pipe_flush(d, NULL, 0, 0);
    for (struct device **p = &devices; *p; p = &(*p)->next)
        if (*p == d) {
            *p = d->next;
            break;
        }
    for (int i = 0; i < STAGES; i++)
        if (d->tex[i])
            IUnknown_Release(d->tex[i]);
    if (d->cur_vp) {
        struct viewport *v = d->cur_vp;
        d->cur_vp = NULL;
        IDirect3DViewport3_Release(&v->iface);
    }
    while (d->viewports) {
        struct viewport *v = d->viewports;
        d->viewports = v->next_in_dev;
        v->dev = NULL;
        IDirect3DViewport3_Release(&v->iface);
    }
    while (d->blocks) {
        struct stateblock *b = d->blocks;
        d->blocks = b->next;
        free_block(b);
    }
    free_block(d->recording);
    context_destroy(d);
    pipe_free(d);
    mem_free(d->lights);
    mem_free(d->matrices);
    mem_free(d->beg_v);
    mem_free(d->beg_i);
    IUnknown_Release(d->target);
    if (d->asked)
        IUnknown_Release(d->asked);
    IUnknown_Release(d->d3d_iface);
    mem_free(d);
}

/* ------------------------------------------------------------ IUnknown */

static HRESULT WINAPI d_QueryInterface(void *This, REFIID riid, void **out)
{
    struct device *d = DEV(This);
    if (!out)
        return E_POINTER;
    *out = NULL;
    static const GUID *const ids[] = { NULL, &IID_IDirect3DDevice, &IID_IDirect3DDevice2, &IID_IDirect3DDevice3,
                                       NULL, NULL, NULL, &IID_IDirect3DDevice7 };
    /* the device's own interface, whichever of its interfaces was asked
     * (LEGO Rock Raiders asks the IDirect3DDevice2 that Direct3D Retained
     * Mode gives for IDirect3DDevice3) */
    if (IsEqualGUID(riid, &IID_IUnknown) || IsEqualGUID(riid, ids[d->ver])) {
        d->ref++;
        *out = dev_iface(d);
        return S_OK;
    }
    /* a device of a newer interface also answers for the older ones (but
     * not DX7): a version 3 device is a version 2 and 1 device too, as
     * Direct3D Retained Mode expects */
    if (d->ver != 7 && ((d->ver >= 2 && IsEqualGUID(riid, &IID_IDirect3DDevice2)) ||
                        IsEqualGUID(riid, &IID_IDirect3DDevice))) {
        d->ref++;
        *out = IsEqualGUID(riid, &IID_IDirect3DDevice2) ? (void *)&d->i2 : (void *)&d->i1;
        return S_OK;
    }
    /* Direct3D 1: the device is part of its surface */
    if (d->ver == 1)
        return IUnknown_QueryInterface(d->target, riid, out);
    return E_NOINTERFACE;
}

static ULONG WINAPI d_AddRef(void *This) { return (ULONG)++DEV(This)->ref; }

static ULONG WINAPI d_Release(void *This)
{
    struct device *d = DEV(This);
    if (d->ref <= 0)
        return 0;
    ULONG r = (ULONG)--d->ref;
    if (!r)
        dev_destroy(d);
    return r;
}

/* ---------------------------------------------------------------- caps */

static HRESULT WINAPI d_GetCaps(void *This, D3DDEVICEDESC *hal, D3DDEVICEDESC *hel)
{
    struct device *d = DEV(This);
    if (!hal || !hel)
        return DDERR_INVALIDPARAMS;
    DWORD hs = hal->dwSize, es = hel->dwSize;
    if ((hs != DESC_SIZE_V1 && hs != DESC_SIZE_V2 && hs != DESC_SIZE_V3) ||
        (es != DESC_SIZE_V1 && es != DESC_SIZE_V2 && es != DESC_SIZE_V3))
        return DDERR_INVALIDPARAMS;
    caps_pair(d->drv, hal, hs, hel, es);
    return D3D_OK;
}

static HRESULT WINAPI d7_GetCaps(IDirect3DDevice7 *This, D3DDEVICEDESC7 *desc)
{
    if (!desc)
        return DDERR_INVALIDPARAMS;
    *desc = DEV(This)->drv->caps;
    return D3D_OK;
}

static HRESULT texture_formats(struct device *d, LPD3DENUMPIXELFORMATSCALLBACK cb, LPD3DENUMTEXTUREFORMATSCALLBACK old, void *ctx)
{
    if (!cb && !old)
        return DDERR_INVALIDPARAMS;
    return d->drv->display ? hal_formats(cb, old, ctx) : enum_texture_formats(cb, old, ctx);
}

static HRESULT WINAPI d_EnumTextureFormatsOld(void *This, LPD3DENUMTEXTUREFORMATSCALLBACK cb, void *ctx)
{
    return texture_formats(DEV(This), NULL, cb, ctx);
}

static HRESULT WINAPI d_EnumTextureFormats(void *This, LPD3DENUMPIXELFORMATSCALLBACK cb, void *ctx)
{
    return texture_formats(DEV(This), cb, NULL, ctx);
}

static HRESULT WINAPI d_GetStats(void *This, D3DSTATS *s)
{
    if (!s || s->dwSize != sizeof *s)
        return DDERR_INVALIDPARAMS;
    *s = DEV(This)->stats;
    s->dwSize = sizeof *s;
    return D3D_OK;
}

static HRESULT WINAPI d_GetDirect3D(void *This, IUnknown **out)
{
    struct device *d = DEV(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    /* the Direct3D interface of the version called: a version 3 device
     * asked through its IDirect3DDevice gives IDirect3D */
    const void *vt = *(const void **)This;
    int ver = vt == &dev1_vt ? 1 : vt == &dev2_vt ? 2 : vt == &dev3_vt ? 3 : 7;
    *out = d3d_iface(d->d3d, ver);
    IUnknown_AddRef(*out);
    return D3D_OK;
}

/* --------------------------------------------------------------- scene */

static HRESULT WINAPI d_BeginScene(void *This)
{
    struct device *d = DEV(This);
    if (d->in_scene)
        return D3DERR_SCENE_IN_SCENE;
    if (dd_lost(d->rt))
        return DDERR_SURFACELOST;
    if (d->drv->display) {
        HRESULT hr = hal_scene(d, D3DHAL_SCENE_CAPTURE_START);
        if (FAILED(hr))
            return hr;
    }
    d->in_scene = 1;
    d->scene_failed = 0;
    return D3D_OK;
}

static HRESULT WINAPI d_EndScene(void *This)
{
    struct device *d = DEV(This);
    if (!d->in_scene)
        return D3DERR_SCENE_NOT_IN_SCENE;
    d->in_scene = 0;
    /* a DirectX 7 driver gets the end of the scene with the last draws */
    HRESULT hr = d->drv->native ? D3D_OK : pipe_flush(d, NULL, 0, 0);
    if (d->drv->display) {
        HRESULT end = hal_scene(d, D3DHAL_SCENE_CAPTURE_END);
        return FAILED(hr) ? hr : end;
    }
    return SUCCEEDED(hr) && d->scene_failed ? D3DERR_SCENE_END_FAILED : hr;
}

/* -------------------------------------------------------- render target */

static HRESULT set_target(struct device *d, IUnknown *surf)
{
    LPDDRAWI_DDRAWSURFACE_LCL l = dd_lcl(surf);
    if (!l)
        return DDERR_INVALIDPARAMS;
    if (!target_ok(l, d->ver)) {
        /* Windows takes the reference all the same and GetRenderTarget
         * answers the surface (a program releases it as often as Wine's
         * test does); drawing stays on the last good target */
        IUnknown_AddRef(surf);
        if (d->asked)
            IUnknown_Release(d->asked);
        d->asked = surf;
        return DDERR_INVALIDPIXELFORMAT;
    }
    if (d->asked) {
        IUnknown_Release(d->asked);
        d->asked = NULL;
    }
    if (d->drv->display) {
        HRESULT hr = hal_target_ok(d->drv, l, NULL);
        if (FAILED(hr))
            return hr;
    }
    pipe_flush(d, NULL, 0, 0);
    /* an execute-buffer driver draws to the target of its context */
    int again = d->legacy && l != d->rt;
    if (again && d->in_scene)
        hal_scene(d, D3DHAL_SCENE_CAPTURE_END);
    if (again)
        context_destroy(d);
    IUnknown_AddRef(surf);
    IUnknown_Release(d->target);
    d->target = surf;
    d->rt = l;
    find_zbuffer(d);
    if (again) {
        HRESULT hr = context_create(d);
        if (FAILED(hr))
            return hr;
        if (d->in_scene)
            hal_scene(d, D3DHAL_SCENE_CAPTURE_START);
    } else if (d->drv->native) {
        HRESULT hr = hal_context(d);
        if (FAILED(hr))
            return hr;
    }
    if (!d->legacy) {
        D3DHAL_DP2SETRENDERTARGET t = { tex_handle(d->rt), d->zb ? tex_handle(d->zb) : 0 };
        pipe_cmd(d, D3DDP2OP_SETRENDERTARGET, 1, &t, sizeof t);
        d->sent_rt = t.hRenderTarget;
        d->sent_zb = t.hZBuffer;
    }
    if (d->ver == 7)
        whole_target(d);
    return pipe_flush(d, NULL, 0, 0);
}

static HRESULT WINAPI d_SetRenderTarget(void *This, IUnknown *surf, DWORD flags)
{
    if (!surf)
        return DDERR_INVALIDPARAMS;
    return set_target(DEV(This), surf);
}

static HRESULT WINAPI d_GetRenderTarget(void *This, IUnknown **out)
{
    struct device *d = DEV(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = d->asked ? d->asked : d->target;
    IUnknown_AddRef(*out);
    return D3D_OK;
}

/* -------------------------------------------------------------- states */

static inline __attribute__((always_inline)) HRESULT get_rs(struct device *d, D3DRENDERSTATETYPE s, DWORD *v)
{
    if (!v || (DWORD)s >= RS_MAX)
        return DDERR_INVALIDPARAMS;
    if (s == D3DRENDERSTATE_TEXTUREHANDLE)
        *v = d->tex_handle;
    else
        *v = d->rs[s];
    return D3D_OK;
}
/* programs ask very often: a method for each interface */
#define GET_RENDER_STATE(name, i)                                                       \
static HRESULT WINAPI name(void *This, D3DRENDERSTATETYPE s, DWORD *v)                  \
{                                                                                       \
    return get_rs(CONTAINING_RECORD(This, struct device, i), s, v);                     \
}
GET_RENDER_STATE(d2_GetRenderState, i2)
GET_RENDER_STATE(d3_GetRenderState, i3)
GET_RENDER_STATE(d7_GetRenderState, i7)

static HRESULT WINAPI d_SetRenderState(void *This, D3DRENDERSTATETYPE s, DWORD v)
{
    struct device *d = device_of(This);
    if ((DWORD)s >= RS_MAX || !s)
        return DDERR_INVALIDPARAMS;
    if (s == D3DRENDERSTATE_TEXTUREHANDLE && v && !tex_lcl(v))
        return DDERR_INVALIDPARAMS;
    dev_set_rs(d, s, v);
    return D3D_OK;
}

static HRESULT WINAPI d_GetLightState(void *This, D3DLIGHTSTATETYPE s, DWORD *v)
{
    if (!v || (DWORD)s >= 16 || !s)
        return DDERR_INVALIDPARAMS;
    *v = DEV(This)->lightstate[s];
    return D3D_OK;
}

static HRESULT WINAPI d_SetLightState(void *This, D3DLIGHTSTATETYPE s, DWORD v)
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

static HRESULT WINAPI d_SetTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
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
    d->dirty |= DIRTY_XFORM | DIRTY_LIGHTS;
    return D3D_OK;
}

static HRESULT WINAPI d_GetTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
{
    D3DMATRIX *src = transform_of(DEV(This), t);
    if (!m || !src)
        return DDERR_INVALIDPARAMS;
    *m = *src;
    return D3D_OK;
}

/* changes the device even while a state block records, as on Windows 98 */
static HRESULT WINAPI d_MultiplyTransform(void *This, D3DTRANSFORMSTATETYPE t, D3DMATRIX *m)
{
    struct device *d = DEV(This);
    D3DMATRIX *dst = transform_of(d, t);
    if (!m || !dst)
        return DDERR_INVALIDPARAMS;
    mat_mul(dst, m, dst);
    d->dirty |= DIRTY_XFORM | DIRTY_LIGHTS;
    return D3D_OK;
}

static HRESULT WINAPI d_SetClipStatus(void *This, D3DCLIPSTATUS *s)
{
    if (!s)
        return DDERR_INVALIDPARAMS;
    DEV(This)->clipstatus = *s;
    return D3D_OK;
}

static HRESULT WINAPI d_GetClipStatus(void *This, D3DCLIPSTATUS *s)
{
    if (!s)
        return DDERR_INVALIDPARAMS;
    *s = DEV(This)->clipstatus;
    return D3D_OK;
}

/* ------------------------------------------------------------- drawing */

static HRESULT draw_fvf(struct device *d, D3DPRIMITIVETYPE pt, DWORD fvf, const void *v, DWORD nv,
                        const WORD *idx, DWORD ni, DWORD flags)
{
    if (!v || !nv)
        return nv ? DDERR_INVALIDPARAMS : D3D_OK;
    if (idx == NULL && ni)
        return DDERR_INVALIDPARAMS;
    if (pipe_draw_short(d, pt, fvf, v, nv, idx, ni, 0))
        return D3D_OK;
    struct vsrc s;
    if (!vsrc_from_fvf(&s, fvf, v, 0))
        return DDERR_INVALIDPARAMS;
    return pipe_draw(d, pt, &s, nv, idx, ni, flags);
}

static HRESULT WINAPI d2_DrawPrimitive(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v, DWORD n, DWORD flags)
{
    DWORD fvf = fvf_of_vt(vt);
    if (!fvf)
        return DDERR_INVALIDPARAMS;
    return draw_fvf(DEV(This), pt, fvf, v, n, NULL, 0, flags);
}

static HRESULT WINAPI d2_DrawIndexedPrimitive(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v,
                                              DWORD nv, WORD *idx, DWORD ni, DWORD flags)
{
    DWORD fvf = fvf_of_vt(vt);
    if (!fvf)
        return DDERR_INVALIDPARAMS;
    return draw_fvf(DEV(This), pt, fvf, v, nv, idx, ni, flags);
}

static HRESULT WINAPI d_DrawPrimitive(void *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD n, DWORD flags)
{
    return draw_fvf(DEV(This), pt, fvf, v, n, NULL, 0, flags);
}

static HRESULT WINAPI d_DrawIndexedPrimitive(void *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD nv,
                                             WORD *idx, DWORD ni, DWORD flags)
{
    return draw_fvf(DEV(This), pt, fvf, v, nv, idx, ni, flags);
}

static HRESULT WINAPI d_DrawPrimitiveStrided(void *This, D3DPRIMITIVETYPE pt, DWORD fvf,
                                             D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD nv, DWORD flags)
{
    struct vsrc s;
    if (!sd || !vsrc_from_strided(&s, fvf, sd))
        return DDERR_INVALIDPARAMS;
    return pipe_draw(DEV(This), pt, &s, nv, NULL, 0, flags);
}

static HRESULT WINAPI d_DrawIndexedPrimitiveStrided(void *This, D3DPRIMITIVETYPE pt, DWORD fvf,
                                                    D3DDRAWPRIMITIVESTRIDEDDATA *sd, DWORD nv, WORD *idx, DWORD ni, DWORD flags)
{
    struct vsrc s;
    if (!sd || !idx || !vsrc_from_strided(&s, fvf, sd))
        return DDERR_INVALIDPARAMS;
    return pipe_draw(DEV(This), pt, &s, nv, idx, ni, flags);
}

static HRESULT draw_vb(struct device *d, D3DPRIMITIVETYPE pt, void *vbi, DWORD start, DWORD nv,
                       const WORD *idx, DWORD ni, DWORD flags)
{
    struct vbuf *b = vb_from(vbi);
    if (!b || start + nv > b->desc.dwNumVertices)
        return DDERR_INVALIDPARAMS;
    if (b->locked)
        return D3DERR_VERTEXBUFFERLOCKED;
    if (!b->codes && pipe_draw_short(d, pt, b->desc.dwFVF, b->data + start * b->stride, nv, idx, ni, 1))
        return D3D_OK;
    struct vsrc s;
    vsrc_from_fvf(&s, b->desc.dwFVF, b->data + start * b->stride, b->stride);
    s.buffer = 1;
    s.codes = b->codes ? b->codes + start : NULL;
    return pipe_draw(d, pt, &s, nv, idx, ni, flags);
}

static HRESULT WINAPI d_DrawPrimitiveVB(void *This, D3DPRIMITIVETYPE pt, void *vb, DWORD start, DWORD nv, DWORD flags)
{
    return draw_vb(device_of(This), pt, vb, start, nv, NULL, 0, flags);
}

static HRESULT WINAPI d3_DrawIndexedPrimitiveVB(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, IDirect3DVertexBuffer *vb,
                                                WORD *idx, DWORD ni, DWORD flags)
{
    struct vbuf *b = vb_from(vb);
    if (!b || !idx)
        return DDERR_INVALIDPARAMS;
    return draw_vb(device_of(This), pt, vb, 0, b->desc.dwNumVertices, idx, ni, flags);
}

static HRESULT WINAPI d7_DrawIndexedPrimitiveVB(IDirect3DDevice7 *This, D3DPRIMITIVETYPE pt, IDirect3DVertexBuffer7 *vb,
                                                DWORD start, DWORD nv, WORD *idx, DWORD ni, DWORD flags)
{
    if (!idx)
        return DDERR_INVALIDPARAMS;
    return draw_vb(device_of(This), pt, vb, start, nv, idx, ni, flags);
}

static HRESULT WINAPI d_ComputeSphereVisibility(void *This, D3DVECTOR *c, D3DVALUE *r, DWORD n, DWORD flags, DWORD *res)
{
    struct device *d = DEV(This);
    if (!c || !r || !res)
        return DDERR_INVALIDPARAMS;
    geom_update(d);
    /* each sphere against the six planes of the clip volume, in clip space */
    const float (*m)[4] = (const float (*)[4])&d->m_clip;
    /* the radius in clip space, from the length of the first column */
    float sx = sqrtf_(m[0][0] * m[0][0] + m[1][0] * m[1][0] + m[2][0] * m[2][0]);
    float sw = sqrtf_(m[0][3] * m[0][3] + m[1][3] * m[1][3] + m[2][3] * m[2][3]);
    for (DWORD i = 0; i < n; i++) {
        float x = c[i].x, y = c[i].y, z = c[i].z;
        float cx = ROW(m, x, y, z, 0), cy = ROW(m, x, y, z, 1), cz = ROW(m, x, y, z, 2), cw = ROW(m, x, y, z, 3);
        float rr = r[i] * (sx + sw);
        DWORD f = 0, all = 0;
        float dist[6] = { cw + cx, cw - cx, cw - cy, cw + cy, cz, cw - cz };
        static const DWORD bit[6] = { D3DCLIP_LEFT, D3DCLIP_RIGHT, D3DCLIP_TOP, D3DCLIP_BOTTOM, D3DCLIP_FRONT, D3DCLIP_BACK };
        for (int k = 0; k < 6; k++) {
            if (dist[k] < rr)
                f |= bit[k];
            if (dist[k] < -rr)
                all |= bit[k] << 12;
        }
        res[i] = f | all;
    }
    return D3D_OK;
}

/* ------------------------------------------------------------ textures */

static HRESULT WINAPI d_GetTexture(void *This, DWORD stage, IUnknown **out)
{
    struct device *d = DEV(This);
    if (!out || stage >= STAGES)
        return DDERR_INVALIDPARAMS;
    *out = d->tex[stage];
    if (*out)
        IUnknown_AddRef(*out);
    return D3D_OK;
}

static HRESULT WINAPI d_SetTexture(void *This, DWORD stage, IUnknown *tex)
{
    return dev_set_texture(device_of(This), stage, tex);
}

static HRESULT WINAPI d_GetTextureStageState(void *This, DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD *v)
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
    if (!d->recording && t != D3DTSS_ADDRESS && t != D3DTSS_TEXTUREMAP && d->dtss[stage][t] == v)
        d->settled[stage][t] = v;
    return D3D_OK;
}

/* Games set the whole stage for every draw call. A value that is there
 * already, for the driver too, ends here with nothing put on the stack:
 * one function for each interface that has the method. */
#define SET_STAGE_STATE(name, i)                                                                                   \
static __attribute__((naked)) HRESULT WINAPI name(void *This, DWORD stage, D3DTEXTURESTAGESTATETYPE t, DWORD v)     \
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

static HRESULT WINAPI d_ValidateDevice(void *This, DWORD *passes)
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

static HRESULT WINAPI d_SwapTextureHandles(void *This, void *t1, void *t2)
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

/* ---------------------------------------------------------- viewports */

static HRESULT WINAPI d_AddViewport(void *This, void *vpi)
{
    struct device *d = DEV(This);
    struct viewport *v = vp_from(vpi);
    if (!v)
        return DDERR_INVALIDPARAMS;
    if (v->dev)
        return DDERR_INVALIDPARAMS;
    IDirect3DViewport3_AddRef(&v->iface);
    v->dev = d;
    v->next_in_dev = d->viewports;
    d->viewports = v;
    return D3D_OK;
}

static HRESULT WINAPI d_DeleteViewport(void *This, void *vpi)
{
    struct device *d = DEV(This);
    struct viewport *v = vp_from(vpi);
    if (!v || v->dev != d)
        return DDERR_INVALIDPARAMS;
    for (struct viewport **p = &d->viewports; *p; p = &(*p)->next_in_dev)
        if (*p == v) {
            *p = v->next_in_dev;
            break;
        }
    if (d->cur_vp == v) {
        d->cur_vp = NULL;
        IDirect3DViewport3_Release(&v->iface);      /* the current viewport's reference */
    }
    v->dev = NULL;
    IDirect3DViewport3_Release(&v->iface);
    return D3D_OK;
}

static HRESULT WINAPI d_NextViewport(void *This, void *ref, void **out, DWORD flags)
{
    struct device *d = DEV(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    struct viewport *v = NULL;
    switch (flags) {
    case D3DNEXT_HEAD: v = d->viewports; break;
    case D3DNEXT_TAIL: for (v = d->viewports; v && v->next_in_dev; v = v->next_in_dev) ; break;
    case D3DNEXT_NEXT:
        if (!vp_from(ref))
            return DDERR_INVALIDPARAMS;
        v = vp_from(ref)->next_in_dev;
        break;
    default: return DDERR_INVALIDPARAMS;
    }
    if (!v)
        return D3DERR_NOVIEWPORTS;
    IDirect3DViewport3_AddRef(&v->iface);
    *out = &v->iface;
    return D3D_OK;
}

static HRESULT WINAPI d_SetCurrentViewport(void *This, void *vpi)
{
    struct device *d = DEV(This);
    struct viewport *v = vp_from(vpi);
    if (!v || v->dev != d)
        return DDERR_INVALIDPARAMS;
    if (d->cur_vp == v)
        return D3D_OK;
    dev_make_current(d, v);
    return D3D_OK;
}

static HRESULT WINAPI d_GetCurrentViewport(void *This, void **out)
{
    struct device *d = DEV(This);
    if (!out)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (!d->cur_vp)
        return D3DERR_NOCURRENTVIEWPORT;
    IDirect3DViewport3_AddRef(&d->cur_vp->iface);
    *out = &d->cur_vp->iface;
    return D3D_OK;
}

/* ------------------------------------------------- Begin/Vertex/End */

static HRESULT begin(struct device *d, D3DPRIMITIVETYPE pt, DWORD fvf, int indexed, void *v, DWORD nv)
{
    if (d->beg_active)
        return D3DERR_INBEGIN;
    DWORD vs = fvf_size(fvf);
    if (!vs)
        return DDERR_INVALIDPARAMS;
    if (indexed) {
        if (nv > 0xFFFFFFFFu / vs)
            return DDERR_OUTOFMEMORY;
        DWORD size = vs * nv;
        if (size > d->beg_maxv) {
            mem_free(d->beg_v);
            d->beg_v = mem_alloc(size);
            d->beg_maxv = d->beg_v ? size : 0;
        }
        if (!d->beg_v && size)
            return DDERR_OUTOFMEMORY;
        memcpy(d->beg_v, v, size);
    }
    /* only now: after a failure there is nothing to End */
    d->beg_active = 1;
    d->beg_indexed = indexed;
    d->beg_pt = pt;
    d->beg_fvf = fvf;
    d->beg_nv = indexed ? nv : 0;
    d->beg_ni = 0;
    return D3D_OK;
}

static HRESULT WINAPI d2_Begin(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, DWORD flags)
{
    return begin(DEV(This), pt, fvf_of_vt(vt), 0, NULL, 0);
}

static HRESULT WINAPI d3_Begin(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, DWORD fvf, DWORD flags)
{
    return begin(DEV(This), pt, fvf, 0, NULL, 0);
}

static HRESULT WINAPI d2_BeginIndexed(IDirect3DDevice2 *This, D3DPRIMITIVETYPE pt, D3DVERTEXTYPE vt, void *v, DWORD nv, DWORD flags)
{
    if (!v)
        return DDERR_INVALIDPARAMS;
    return begin(DEV(This), pt, fvf_of_vt(vt), 1, v, nv);
}

static HRESULT WINAPI d3_BeginIndexed(IDirect3DDevice3 *This, D3DPRIMITIVETYPE pt, DWORD fvf, void *v, DWORD nv, DWORD flags)
{
    if (!v)
        return DDERR_INVALIDPARAMS;
    return begin(DEV(This), pt, fvf, 1, v, nv);
}

static HRESULT WINAPI d_Vertex(void *This, void *v)
{
    struct device *d = DEV(This);
    if (!d->beg_active || d->beg_indexed)
        return D3DERR_NOTINBEGIN;
    DWORD vs = fvf_size(d->beg_fvf);
    if ((d->beg_nv + 1) * vs > d->beg_maxv) {
        DWORD m = d->beg_maxv ? d->beg_maxv * 2 : vs * 64;
        BYTE *n = mem_grow(d->beg_v, d->beg_nv * vs, m);
        if (!n)
            return DDERR_OUTOFMEMORY;
        d->beg_v = n;
        d->beg_maxv = m;
    }
    memcpy(d->beg_v + d->beg_nv * vs, v, vs);
    d->beg_nv++;
    return D3D_OK;
}

static HRESULT WINAPI d_Index(void *This, WORD i)
{
    struct device *d = DEV(This);
    if (!d->beg_active || !d->beg_indexed)
        return D3DERR_NOTINBEGIN;
    if (d->beg_ni + 1 > d->beg_maxi) {
        DWORD m = d->beg_maxi ? d->beg_maxi * 2 : 256;
        WORD *n = mem_grow(d->beg_i, d->beg_ni * 2, m * 2);
        if (!n)
            return DDERR_OUTOFMEMORY;
        d->beg_i = n;
        d->beg_maxi = m;
    }
    d->beg_i[d->beg_ni++] = i;
    return D3D_OK;
}

static HRESULT WINAPI d_End(void *This, DWORD flags)
{
    struct device *d = DEV(This);
    if (!d->beg_active)
        return D3DERR_NOTINBEGIN;
    d->beg_active = 0;
    if (!d->beg_nv)
        return D3D_OK;
    return draw_fvf(d, d->beg_pt, d->beg_fvf, d->beg_v, d->beg_nv, d->beg_indexed ? d->beg_i : NULL,
                    d->beg_indexed ? d->beg_ni : 0, flags);
}

/* ---------------------------------------------------------- Direct3D 1 */

static HRESULT WINAPI d1_Initialize(IDirect3DDevice *This, IDirect3D *d3d, GUID *g, D3DDEVICEDESC *desc)
{
    return D3D_OK;
}

static HRESULT WINAPI d1_CreateExecuteBuffer(IDirect3DDevice *This, D3DEXECUTEBUFFERDESC *desc,
                                             IDirect3DExecuteBuffer **out, IUnknown *outer)
{
    if (!out || !desc)
        return DDERR_INVALIDPARAMS;
    *out = NULL;
    if (outer)
        return CLASS_E_NOAGGREGATION;
    return exe_create(DEV(This), desc, out);
}

static HRESULT WINAPI d1_Execute(IDirect3DDevice *This, IDirect3DExecuteBuffer *eb, IDirect3DViewport *vp, DWORD flags)
{
    struct device *d = DEV(This);
    struct viewport *v = vp_from(vp);
    if (!eb || !v)
        return DDERR_INVALIDPARAMS;
    return exe_execute(d, eb, v, flags);
}

static HRESULT WINAPI d1_Pick(IDirect3DDevice *This, IDirect3DExecuteBuffer *eb, IDirect3DViewport *vp, DWORD flags, D3DRECT *r)
{
    return D3D_OK;
}

static HRESULT WINAPI d1_GetPickRecords(IDirect3DDevice *This, DWORD *count, D3DPICKRECORD *recs)
{
    if (count)
        *count = 0;
    return D3D_OK;
}

static HRESULT WINAPI d1_CreateMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE *h)
{
    struct device *d = DEV(This);
    if (!h)
        return DDERR_INVALIDPARAMS;
    D3DMATRIX *n = mem_grow(d->matrices, (unsigned)d->nmatrices * sizeof *n, (unsigned)(d->nmatrices + 1) * sizeof *n);
    if (!n)
        return DDERR_OUTOFMEMORY;
    d->matrices = n;
    mat_identity(&n[d->nmatrices]);
    *h = (DWORD)++d->nmatrices;
    return D3D_OK;
}

D3DMATRIX *dev_matrix(struct device *d, DWORD h)
{
    return h && (int)h <= d->nmatrices ? &d->matrices[h - 1] : NULL;
}

static HRESULT WINAPI d1_SetMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h, D3DMATRIX *m)
{
    D3DMATRIX *dst = dev_matrix(DEV(This), h);
    if (!dst || !m)
        return DDERR_INVALIDPARAMS;
    *dst = *m;
    return D3D_OK;
}

static HRESULT WINAPI d1_GetMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h, D3DMATRIX *m)
{
    D3DMATRIX *src = dev_matrix(DEV(This), h);
    if (!src || !m)
        return DDERR_INVALIDPARAMS;
    *m = *src;
    return D3D_OK;
}

static HRESULT WINAPI d1_DeleteMatrix(IDirect3DDevice *This, D3DMATRIXHANDLE h)
{
    return dev_matrix(DEV(This), h) ? D3D_OK : DDERR_INVALIDPARAMS;
}

/* ---------------------------------------------------------- Direct3D 7 */

static HRESULT WINAPI d7_Clear(IDirect3DDevice7 *This, DWORD n, D3DRECT *r, DWORD flags, D3DCOLOR color, D3DVALUE z, DWORD stencil)
{
    if (n && !r)
        return DDERR_INVALIDPARAMS;
    return dev_clear(DEV(This), n, r, flags, color, z, stencil);
}

static HRESULT WINAPI d7_SetViewport(IDirect3DDevice7 *This, D3DVIEWPORT7 *vp)
{
    struct device *d = DEV(This);
    if (!vp)
        return DDERR_INVALIDPARAMS;
    if (vp->dwX + vp->dwWidth > d->rt->lpGbl->wWidth || vp->dwY + vp->dwHeight > d->rt->lpGbl->wHeight)
        return DDERR_INVALIDPARAMS;
    if (d->recording) {
        d->recording->vp = *vp;
        d->recording->has_vp = 1;
        return D3D_OK;
    }
    dev_set_viewport7(d, vp);
    return D3D_OK;
}

static HRESULT WINAPI d7_GetViewport(IDirect3DDevice7 *This, D3DVIEWPORT7 *vp)
{
    if (!vp)
        return DDERR_INVALIDPARAMS;
    *vp = DEV(This)->vp;
    return D3D_OK;
}

static HRESULT WINAPI d7_SetMaterial(IDirect3DDevice7 *This, D3DMATERIAL7 *m)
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

static HRESULT WINAPI d7_GetMaterial(IDirect3DDevice7 *This, D3DMATERIAL7 *m)
{
    if (!m)
        return DDERR_INVALIDPARAMS;
    *m = DEV(This)->mat;
    return D3D_OK;
}

/* light i, NULL if the program never set it */
static struct light7 *light_at(struct device *d, DWORD i)
{
    return (int)i < d->nlights && d->lights[i].set ? &d->lights[i] : NULL;
}

/* the block's entry of light i, a new one if it has none; NULL: no memory */
static struct blocklight *block_light(struct stateblock *b, DWORD i)
{
    for (int k = 0; k < b->nlights; k++)
        if (b->lights[k].i == i)
            return &b->lights[k];
    if (b->nlights == b->maxlights) {
        int n = b->maxlights + 8;
        struct blocklight *l = mem_grow(b->lights, (unsigned)b->nlights * sizeof *l, (unsigned)n * sizeof *l);
        if (!l)
            return NULL;
        b->lights = l;
        b->maxlights = n;
    }
    struct blocklight *l = &b->lights[b->nlights++];
    memset(l, 0, sizeof *l);
    l->i = i;
    return l;
}

static HRESULT WINAPI d7_SetLight(IDirect3DDevice7 *This, DWORD i, D3DLIGHT7 *l)
{
    struct device *d = DEV(This);
    if (!l || l->dltType < D3DLIGHT_POINT || l->dltType > D3DLIGHT_DIRECTIONAL)
        return DDERR_INVALIDPARAMS;
    if (l->dltType != D3DLIGHT_DIRECTIONAL && (l->dvRange < 0 || l->dvRange > LIGHT_RANGE_MAX))
        return DDERR_INVALIDPARAMS;
    if (d->recording) {
        struct blocklight *b = block_light(d->recording, i);
        if (!b)
            return DDERR_OUTOFMEMORY;
        b->l = *l;
        b->has_l = 1;
        return D3D_OK;
    }
    if (!light_slot(d, i))
        return DDERR_OUTOFMEMORY;
    d->lights[i].l = *l;
    d->lights[i].set = 1;
    d->dirty |= DIRTY_LIGHTS;
    return D3D_OK;
}

static HRESULT WINAPI d7_GetLight(IDirect3DDevice7 *This, DWORD i, D3DLIGHT7 *l)
{
    struct light7 *from = light_at(DEV(This), i);
    if (!l || !from)
        return DDERR_INVALIDPARAMS;
    *l = from->l;
    return D3D_OK;
}

static HRESULT WINAPI d7_LightEnable(IDirect3DDevice7 *This, DWORD i, BOOL on)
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
    if (!light_at(d, i)) {
        /* enabling a light never set makes the default light (SDK) */
        if (!light_slot(d, i))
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

static HRESULT WINAPI d7_GetLightEnable(IDirect3DDevice7 *This, DWORD i, BOOL *on)
{
    struct light7 *l = light_at(DEV(This), i);
    if (!on || !l)
        return DDERR_INVALIDPARAMS;
    *on = l->enabled ? 128 : 0;      /* any non-zero value; Windows gives 128 */
    return D3D_OK;
}

static HRESULT WINAPI d7_SetClipPlane(IDirect3DDevice7 *This, DWORD i, D3DVALUE *p)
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

static HRESULT WINAPI d7_GetClipPlane(IDirect3DDevice7 *This, DWORD i, D3DVALUE *p)
{
    struct device *d = DEV(This);
    if (!p || i >= 6)
        return DDERR_INVALIDPARAMS;
    memcpy(p, d->clipplane[i], sizeof d->clipplane[i]);
    return D3D_OK;
}

/* a managed texture: have the driver make it ready now (a texture blit
   with no destination, as the DDK describes it) */
static HRESULT WINAPI d7_PreLoad(IDirect3DDevice7 *This, IDirectDrawSurface7 *s)
{
    struct device *d = dev_from(This);
    LPDDRAWI_DDRAWSURFACE_LCL l = s ? dd_lcl(s) : NULL;
    if (!l)
        return DDERR_INVALIDPARAMS;
    DWORD prio, lod;
    if (!dd_managed(l, &prio, &lod))
        return D3D_OK;
    if (d->drv->display) {
        hal_next_draw();
        return hal_texture(d, l, d->legacy ? DDSCAPS_LOCALVIDMEM : 0, &l);
    }
    D3DHAL_DP2TEXBLT b;
    memset(&b, 0, sizeof b);
    b.dwDDSrcSurface = tex_handle(l);
    b.rSrc.right = l->lpGbl->wWidth;
    b.rSrc.bottom = l->lpGbl->wHeight;
    pipe_cmd(d, D3DDP2OP_TEXBLT, 1, &b, sizeof b);
    return pipe_flush(d, NULL, 0, 0);
}

static HRESULT WINAPI d7_Load(IDirect3DDevice7 *This, IDirectDrawSurface7 *dst, POINT *dp, IDirectDrawSurface7 *src,
                              RECT *sr, DWORD flags)
{
    if (!dst || !src)
        return DDERR_INVALIDPARAMS;
    DDSURFACEDESC2 sd;
    sd.dwSize = sizeof sd;
    IDirectDrawSurface7_GetSurfaceDesc(src, &sd);
    RECT r = { 0, 0, (LONG)sd.dwWidth, (LONG)sd.dwHeight };
    if (sr)
        r = *sr;
    POINT p = { 0, 0 };
    if (dp)
        p = *dp;
    if (hal_load(dev_from(This), dd_lcl(dst), p, dd_lcl(src), &r))
        return D3D_OK;
    /* the top level, then the mipmap levels that both have, halving */
    IDirectDrawSurface7 *d = dst, *s = src;
    IDirectDrawSurface7_AddRef(d);
    IDirectDrawSurface7_AddRef(s);
    HRESULT hr = D3D_OK;
    for (;;) {
        RECT dr = { p.x, p.y, p.x + (r.right - r.left), p.y + (r.bottom - r.top) };
        if (dr.right > dr.left && dr.bottom > dr.top)
            hr = IDirectDrawSurface7_Blt(d, &dr, s, &r, DDBLT_WAIT, NULL);
        if (FAILED(hr) || !mips_down(&d, &s))
            break;
        r.left /= 2; r.top /= 2; r.right = (r.right + 1) / 2; r.bottom = (r.bottom + 1) / 2;
        p.x /= 2; p.y /= 2;
    }
    IDirectDrawSurface7_Release(d);
    IDirectDrawSurface7_Release(s);
    return hr;
}

static HRESULT WINAPI d7_GetInfo(IDirect3DDevice7 *This, DWORD id, void *info, DWORD size)
{
    return S_FALSE;         /* the retail runtime has no statistics */
}

/* state blocks */

static struct stateblock *block(struct device *d, DWORD h)
{
    for (struct stateblock *b = d->blocks; b; b = b->next)
        if (b->handle == h)
            return b;
    return NULL;
}

static HRESULT add_block(struct device *d, struct stateblock *b, DWORD *h)
{
    b->handle = *h = ++d->next_block;
    b->next = d->blocks;
    d->blocks = b;
    return D3D_OK;
}

static HRESULT WINAPI d7_BeginStateBlock(IDirect3DDevice7 *This)
{
    struct device *d = DEV(This);
    if (d->recording)
        return D3DERR_INBEGINSTATEBLOCK;
    d->recording = mem_alloc(sizeof *d->recording);
    memset(d->settled, 0xFF, sizeof d->settled);        /* the block gets every state */
    return d->recording ? D3D_OK : DDERR_OUTOFMEMORY;
}

static HRESULT WINAPI d7_EndStateBlock(IDirect3DDevice7 *This, DWORD *h)
{
    struct device *d = DEV(This);
    if (!h)
        return DDERR_INVALIDPARAMS;
    if (!d->recording)
        return D3DERR_NOTINBEGINSTATEBLOCK;
    struct stateblock *b = d->recording;
    d->recording = NULL;
    return add_block(d, b, h);
}

/* Applies what the block holds, or captures it from the device. A light
 * the device does not have cannot be captured: the block keeps what it had
 * of it. */
static HRESULT run_block(struct device *d, struct stateblock *b, int apply)
{
    for (DWORD i = 0; i < RS_MAX; i++)
        if (b->rs_mask[i / 32] & (1u << (i % 32))) {
            if (apply)
                dev_set_rs(d, i, b->rs[i]);
            else
                b->rs[i] = d->rs[i];
        }
    for (DWORD s = 0; s < STAGES; s++)
        for (DWORD t = 0; t < TSS_MAX; t++)
            if (b->tss_mask[s] & (1u << t)) {
                if (apply)
                    dev_set_tss(d, s, t, b->tss[s][t]);
                else
                    b->tss[s][t] = d->tss[s][t];
            }
    for (DWORD t = 0; t < 24; t++)
        if (b->trans_mask & (1u << t))
            (apply ? d_SetTransform : d_GetTransform)(&d->i7, t, &b->trans[t]);
    if (b->has_mat) {
        if (apply) {
            d->mat = b->mat;
            d->dirty |= DIRTY_LIGHTS;
        } else
            b->mat = d->mat;
    }
    if (b->has_vp) {
        if (apply)
            dev_set_viewport7(d, &b->vp);
        else
            b->vp = d->vp;
    }
    for (DWORD s = 0; s < STAGES; s++)
        if (b->tex_mask & (1u << s)) {
            if (apply)
                dev_set_texture(d, s, b->tex[s]);
            else
                b->tex[s] = d->tex[s];
        }
    for (DWORD i = 0; i < 6; i++)
        if (b->clip_mask & (1u << i))
            (apply ? d7_SetClipPlane : d7_GetClipPlane)(&d->i7, i, b->clip[i]);
    HRESULT hr = D3D_OK;
    for (int k = 0; k < b->nlights; k++) {
        struct blocklight *l = &b->lights[k];
        if (apply) {
            if (l->has_l)
                d7_SetLight(&d->i7, l->i, &l->l);
            if (l->has_on)
                d7_LightEnable(&d->i7, l->i, l->on);
        } else {
            struct light7 *from = light_at(d, l->i);
            if (!from) {
                hr = D3DERR_LIGHT_SET_FAILED;
                continue;
            }
            l->l = from->l;
            l->on = from->enabled;
        }
    }
    return hr;
}

static HRESULT use_block(struct device *d, DWORD h, int apply)
{
    struct stateblock *b = block(d, h);
    if (d->recording)
        return D3DERR_INBEGINSTATEBLOCK;
    if (!b)
        return D3DERR_INVALIDSTATEBLOCK;
    return run_block(d, b, apply);
}

static HRESULT WINAPI d7_ApplyStateBlock(IDirect3DDevice7 *This, DWORD h) { return use_block(DEV(This), h, 1); }
static HRESULT WINAPI d7_CaptureStateBlock(IDirect3DDevice7 *This, DWORD h) { return use_block(DEV(This), h, 0); }

static HRESULT WINAPI d7_DeleteStateBlock(IDirect3DDevice7 *This, DWORD h)
{
    struct device *d = DEV(This);
    if (d->recording)
        return D3DERR_INBEGINSTATEBLOCK;
    for (struct stateblock **p = &d->blocks; *p; p = &(*p)->next)
        if ((*p)->handle == h) {
            struct stateblock *b = *p;
            *p = b->next;
            free_block(b);
            return D3D_OK;
        }
    return D3DERR_INVALIDSTATEBLOCK;
}

/* the render states of each type (D3DRENDERSTATETYPE); D3DSBT_ALL has both */
static const BYTE block_pixel[] = {
    2, 4, 7, 8, 9, 10, 14, 15, 16, 19, 20, 23, 24, 25, 26, 27, 33, 36, 37, 38, 40, 41, 47, 52, 53, 54, 55,
    56, 57, 58, 59, 60, 128, 129, 130, 131, 132, 133, 134, 135, 144,
};
static const BYTE block_vertex[] = {
    9, 22, 28, 29, 34, 35, 36, 37, 38, 48, 136, 137, 138, 139, 140, 141, 142, 143, 145, 146, 147, 148,
    151, 152,
};

static void mark(DWORD *mask, const BYTE *l, int n)
{
    for (int i = 0; i < n; i++)
        mask[l[i] / 32] |= 1u << (l[i] % 32);
}

static HRESULT WINAPI d7_CreateStateBlock(IDirect3DDevice7 *This, D3DSTATEBLOCKTYPE type, DWORD *h)
{
    struct device *d = DEV(This);
    if (!h || type < D3DSBT_ALL || type > D3DSBT_VERTEXSTATE)
        return DDERR_INVALIDPARAMS;
    if (d->recording)
        return D3DERR_INBEGINSTATEBLOCK;
    struct stateblock *b = mem_alloc(sizeof *b);
    if (!b)
        return DDERR_OUTOFMEMORY;
    /* what Windows 98 SE with DirectX 8.1 restores */
    int pixel = type != D3DSBT_VERTEXSTATE, vertex = type != D3DSBT_PIXELSTATE, all = type == D3DSBT_ALL;
    if (pixel)
        mark(b->rs_mask, block_pixel, sizeof block_pixel);
    if (vertex)
        mark(b->rs_mask, block_vertex, sizeof block_vertex);
    for (int s = 0; s < STAGES; s++)
        b->tss_mask[s] = pixel ? (2u << D3DTSS_TEXTURETRANSFORMFLAGS) - 2
                               : 1u << D3DTSS_TEXCOORDINDEX | 1u << D3DTSS_TEXTURETRANSFORMFLAGS;
    if (all) {
        b->trans_mask = 1u << D3DTRANSFORMSTATE_WORLD | 1u << D3DTRANSFORMSTATE_VIEW | 1u << D3DTRANSFORMSTATE_PROJECTION |
                        7u << D3DTRANSFORMSTATE_WORLD1 | 0xFFu << D3DTRANSFORMSTATE_TEXTURE0;
        b->has_mat = b->has_vp = 1;
        b->tex_mask = (1u << STAGES) - 1;
        b->clip_mask = 0x3F;
    }
    /* the lights there are now: later ones do not join on Capture */
    for (int i = 0; vertex && i < d->nlights; i++) {
        if (!d->lights[i].set)
            continue;
        struct blocklight *l = block_light(b, (DWORD)i);
        if (!l) {
            free_block(b);
            return DDERR_OUTOFMEMORY;
        }
        l->has_l = all;
        l->has_on = 1;
    }
    run_block(d, b, 0);
    return add_block(d, b, h);
}

/* --------------------------------------------------------------- tables */

#define COMMON .QueryInterface = (void *)d_QueryInterface, .AddRef = (void *)d_AddRef, .Release = (void *)d_Release, \
    .BeginScene = (void *)d_BeginScene, .EndScene = (void *)d_EndScene, .GetDirect3D = (void *)d_GetDirect3D
#define IN_1_2_3 .GetCaps = (void *)d_GetCaps, .GetStats = (void *)d_GetStats, .AddViewport = (void *)d_AddViewport, \
    .DeleteViewport = (void *)d_DeleteViewport, .NextViewport = (void *)d_NextViewport
#define IN_1_2 .SwapTextureHandles = (void *)d_SwapTextureHandles, .EnumTextureFormats = (void *)d_EnumTextureFormatsOld
#define IN_2_3 .SetCurrentViewport = (void *)d_SetCurrentViewport, .GetCurrentViewport = (void *)d_GetCurrentViewport, \
    .Vertex = (void *)d_Vertex, .Index = (void *)d_Index, .End = (void *)d_End, \
    .GetLightState = (void *)d_GetLightState, .SetLightState = (void *)d_SetLightState
#define IN_2_3_7 .SetRenderTarget = (void *)d_SetRenderTarget, .GetRenderTarget = (void *)d_GetRenderTarget, \
    .SetRenderState = (void *)d_SetRenderState, \
    .SetTransform = (void *)d_SetTransform, .GetTransform = (void *)d_GetTransform, \
    .MultiplyTransform = (void *)d_MultiplyTransform, .SetClipStatus = (void *)d_SetClipStatus, \
    .GetClipStatus = (void *)d_GetClipStatus
#define IN_3_7 .EnumTextureFormats = (void *)d_EnumTextureFormats, .DrawPrimitive = (void *)d_DrawPrimitive, \
    .DrawIndexedPrimitive = (void *)d_DrawIndexedPrimitive, .DrawPrimitiveStrided = (void *)d_DrawPrimitiveStrided, \
    .DrawIndexedPrimitiveStrided = (void *)d_DrawIndexedPrimitiveStrided, .DrawPrimitiveVB = (void *)d_DrawPrimitiveVB, \
    .ComputeSphereVisibility = (void *)d_ComputeSphereVisibility, .GetTexture = (void *)d_GetTexture, \
    .SetTexture = (void *)d_SetTexture, .GetTextureStageState = (void *)d_GetTextureStageState, \
    .ValidateDevice = (void *)d_ValidateDevice

const IDirect3DDeviceVtbl dev1_vt = {
    COMMON, IN_1_2_3, IN_1_2,
    .Initialize = d1_Initialize, .CreateExecuteBuffer = d1_CreateExecuteBuffer, .Execute = d1_Execute, .Pick = d1_Pick,
    .GetPickRecords = d1_GetPickRecords, .CreateMatrix = d1_CreateMatrix, .SetMatrix = d1_SetMatrix,
    .GetMatrix = d1_GetMatrix, .DeleteMatrix = d1_DeleteMatrix,
};

const IDirect3DDevice2Vtbl dev2_vt = {
    COMMON, IN_1_2_3, IN_1_2, IN_2_3, IN_2_3_7,
    .GetRenderState = (void *)d2_GetRenderState, .Begin = d2_Begin, .BeginIndexed = d2_BeginIndexed, .DrawPrimitive = d2_DrawPrimitive,
    .DrawIndexedPrimitive = d2_DrawIndexedPrimitive,
};

const IDirect3DDevice3Vtbl dev3_vt = {
    COMMON, IN_1_2_3, IN_2_3, IN_2_3_7, IN_3_7,
    .GetRenderState = (void *)d3_GetRenderState, .Begin = d3_Begin, .BeginIndexed = d3_BeginIndexed, .DrawIndexedPrimitiveVB = d3_DrawIndexedPrimitiveVB,
    .SetTextureStageState = (void *)d3_SetTextureStageState,
};

const IDirect3DDevice7Vtbl dev7_vt = {
    COMMON, IN_2_3_7, IN_3_7,
    .GetCaps = d7_GetCaps, .Clear = d7_Clear, .SetViewport = d7_SetViewport, .GetViewport = d7_GetViewport,
    .SetMaterial = d7_SetMaterial, .GetMaterial = d7_GetMaterial, .SetLight = d7_SetLight, .GetLight = d7_GetLight,
    .BeginStateBlock = d7_BeginStateBlock, .EndStateBlock = d7_EndStateBlock, .PreLoad = d7_PreLoad,
    .DrawIndexedPrimitiveVB = d7_DrawIndexedPrimitiveVB, .ApplyStateBlock = d7_ApplyStateBlock,
    .CaptureStateBlock = d7_CaptureStateBlock, .DeleteStateBlock = d7_DeleteStateBlock,
    .CreateStateBlock = d7_CreateStateBlock, .Load = d7_Load, .LightEnable = d7_LightEnable,
    .GetLightEnable = d7_GetLightEnable, .SetClipPlane = d7_SetClipPlane, .GetClipPlane = d7_GetClipPlane,
    .GetRenderState = (void *)d7_GetRenderState, .GetInfo = d7_GetInfo, .SetTextureStageState = (void *)d7_SetTextureStageState,
};
