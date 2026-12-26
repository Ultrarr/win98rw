/* D3D8/D3D9 core: the state on its way to the back end, in the numbers of
 * DirectX 7. The setters (state.c) only note what changed. What a draw call
 * or another one needs is sent before it: programs set far more than they
 * draw with, and often what was there already.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but every draw call comes through here */
#include "core.h"

#define BIT(s) (1u << ((s) % 32))

/* the render states that DirectX 7 has too, all below 153 */
static const DWORD rs_7[5] = {
    BIT(RS_ZENABLE) | BIT(RS_FILLMODE) | BIT(RS_SHADEMODE) | BIT(RS_LINEPATTERN) | BIT(RS_ZWRITEENABLE) |
        BIT(RS_ALPHATESTENABLE) | BIT(RS_LASTPIXEL) | BIT(RS_SRCBLEND) | BIT(RS_DESTBLEND) | BIT(RS_CULLMODE) |
        BIT(RS_ZFUNC) | BIT(RS_ALPHAREF) | BIT(RS_ALPHAFUNC) | BIT(RS_DITHERENABLE) | BIT(RS_ALPHABLENDENABLE) |
        BIT(RS_FOGENABLE) | BIT(RS_SPECULARENABLE),
    BIT(RS_FOGCOLOR) | BIT(RS_FOGTABLEMODE) | BIT(RS_FOGSTART) | BIT(RS_FOGEND) | BIT(RS_FOGDENSITY) |
        BIT(RS_EDGEANTIALIAS) | BIT(RS_ZBIAS) | BIT(RS_RANGEFOGENABLE) | BIT(RS_STENCILENABLE) |
        BIT(RS_STENCILFAIL) | BIT(RS_STENCILZFAIL) | BIT(RS_STENCILPASS) | BIT(RS_STENCILFUNC) |
        BIT(RS_STENCILREF) | BIT(RS_STENCILMASK) | BIT(RS_STENCILWRITEMASK) | BIT(RS_TEXTUREFACTOR),
    0,
    0,
    0xFF * BIT(RS_WRAP0) | BIT(RS_CLIPPING) | BIT(RS_LIGHTING) | BIT(RS_AMBIENT) | BIT(RS_FOGVERTEXMODE) |
        BIT(RS_COLORVERTEX) | BIT(RS_LOCALVIEWER) | BIT(RS_NORMALIZENORMALS) | BIT(RS_DIFFUSEMATERIALSOURCE) |
        BIT(RS_SPECULARMATERIALSOURCE) | BIT(RS_AMBIENTMATERIALSOURCE) | BIT(RS_EMISSIVEMATERIALSOURCE) |
        BIT(RS_VERTEXBLEND) | BIT(RS_CLIPPLANEENABLE),
};

static void send_rs(struct dc_dev *d, DWORD s, DWORD v)
{
    if (s == RS_VERTEXBLEND && v > 3)
        v = 0;
    if (d->sent.rs[s] == v && !d->sent.none)
        return;
    d->sent.rs[s] = v;
    be_rs(d->be, s, v);
}

static void send_render_states(struct dc_dev *d)
{
    for (DWORD w = 0; w < sizeof rs_7 / sizeof rs_7[0]; w++) {
        for (DWORD bits = d->changes.rs[w] & rs_7[w]; bits; bits &= bits - 1) {
            DWORD s = w * 32 + (DWORD)__builtin_ctz(bits);
            send_rs(d, s, d->st.rs[s]);
        }
        d->changes.rs[w] = 0;
    }
    if (d->ver == 9 && (d->changes.rs[RS_DEPTHBIAS / 32] & BIT(RS_DEPTHBIAS))) {
        /* the D3D9 float bias as a DX7 z bias (0..16, larger is nearer) */
        float f = -as_f(d->st.rs[RS_DEPTHBIAS]) * 65536.0f;
        int z = f > 16 ? 16 : f < 0 ? 0 : (int)f;
        send_rs(d, RS_ZBIAS, (DWORD)z);
    }
    d->changes.rs[RS_DEPTHBIAS / 32] = 0;
}

static void send_tss(struct dc_dev *d, DWORD st, DWORD t, DWORD v)
{
    if (d->sent.tss[st][t] == v && !d->sent.none)
        return;
    d->sent.tss[st][t] = v;
    be_tss(d->be, st, t, v);
}

/* the stage states that DirectX 7 has under the same numbers */
#define TSS_7 (((2u << TSS_TEXCOORDINDEX) - 2) | TSS_BIT(TSS_BUMPENVLSCALE) | TSS_BIT(TSS_BUMPENVLOFFSET) | \
               TSS_BIT(TSS_TEXTURETRANSFORMFLAGS))

static void send_stages(struct dc_dev *d)
{
    /* sampler states are stage states there; the third address mode is not there */
    static const BYTE to7[DC_SAMP] = {
        [SS_ADDRESSU] = TSS7_ADDRESSU, [SS_ADDRESSV] = TSS7_ADDRESSV, [SS_BORDERCOLOR] = TSS7_BORDERCOLOR,
        [SS_MAGFILTER] = TSS7_MAGFILTER, [SS_MINFILTER] = TSS7_MINFILTER, [SS_MIPFILTER] = TSS7_MIPFILTER,
        [SS_MIPMAPLODBIAS] = TSS7_MIPMAPLODBIAS, [SS_MAXMIPLEVEL] = TSS7_MAXMIPLEVEL,
        [SS_MAXANISOTROPY] = TSS7_MAXANISOTROPY,
    };
    for (DWORD st = 0; st < DC_STAGES; st++) {
        for (DWORD bits = d->changes.tss[st] & TSS_7; bits; bits &= bits - 1) {
            DWORD t = (DWORD)__builtin_ctz(bits);
            send_tss(d, st, t, d->st.tss[st][t]);
        }
        d->changes.tss[st] = 0;
        for (DWORD bits = d->changes.samp[st] & ((1u << DC_SAMP) - 1); bits; bits &= bits - 1) {
            DWORD t = (DWORD)__builtin_ctz(bits), v = d->st.samp[st][t];
            if (t == SS_MAGFILTER || t == SS_MINFILTER)
                v = v < 2 ? 1 : v != 3 ? 2 : t == SS_MAGFILTER ? 5 : 3;     /* point, linear, anisotropic */
            else if (t == SS_MIPFILTER)
                v = v > 2 ? 3 : v + 1;
            if (to7[t])
                send_tss(d, st, to7[t], v);
        }
        d->changes.samp[st] = 0;
    }
}

void dc_send_textures(struct dc_dev *d)
{
    if (!(d->changes.what & CH_TEX))
        return;
    d->changes.what &= ~(DWORD)CH_TEX;
    for (DWORD st = 0, bits = d->changes.tex; st < DC_STAGES; st++, bits >>= 1) {
        if (!(bits & 1))
            continue;
        const struct dc_res *r = d->st.tex[st] ? d->ops->res_of(d->st.tex[st]) : NULL;
        be_surf *s = r ? r->surf : NULL;
        if (s != d->sent.tex[st]) {
            be_texture(d->be, st, s);
            d->sent.tex[st] = s;
        }
    }
    d->changes.tex = 0;
}

static void send_transforms(struct dc_dev *d)
{
    static const BYTE to7[16] = { 1, 4, 5, 6, 2, 3, 0, 0, 16, 17, 18, 19, 20, 21, 22, 23 };
    for (DWORD w = 0, bits = d->changes.transform; w < sizeof to7 && bits; w++, bits >>= 1)
        if ((bits & 1) && to7[w])
            be_transform(d->be, to7[w], transform_ptr(&d->st, w));
    d->changes.transform = 0;
}

static void send_lights(struct dc_dev *d)
{
    for (int i = 0; i < d->st.nlights; i++) {
        struct dc_light *l = &d->st.lights[i];
        if (!l->changed)
            continue;
        l->changed = 0;
        be_light(d->be, (DWORD)i, l->l);
        be_light_enable(d->be, (DWORD)i, l->on);
    }
}

void send_changes(struct dc_dev *d, DWORD what)
{
    what &= d->changes.what;
    if (what & CH_TEX)
        dc_send_textures(d);
    d->changes.what &= ~what;
    if (what & CH_RS)
        send_render_states(d);
    if (what & CH_STAGES)
        send_stages(d);
    if (what & CH_TRANSFORM)
        send_transforms(d);
    if (what & CH_VIEWPORT)
        be_viewport(d->be, d->st.viewport);
    if (what & CH_MATERIAL)
        be_material(d->be, d->st.material);
    if (what & CH_LIGHTS)
        send_lights(d);
    if (what & CH_CLIP) {
        for (DWORD i = 0; i < 6; i++)
            if (d->changes.clip & (1u << i))
                be_clip_plane(d->be, i, d->st.clip[i]);
        d->changes.clip = 0;
    }
    if (!d->changes.what)
        d->sent.none = 0;
}

HRESULT dc_clear(struct dc_dev *d, DWORD n, const RECT *r, DWORD flags, DWORD color, float z, DWORD stencil)
{
    sync(d, CH_VIEWPORT);
    return be_clear(d->be, n, r, flags, color, z, stencil);
}

HRESULT dc_validate(struct dc_dev *d, DWORD *passes)
{
    sync(d, CH_ALL);
    return be_validate(d->be, passes);
}
