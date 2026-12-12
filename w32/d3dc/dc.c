/* D3D8/D3D9 core: device state (D3D9 numbering), state blocks, and the
 * draw paths: fixed function through the back end's IDirect3DDevice7,
 * vertex shaders through vs.c, clipping and projection here.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3dc.h"

int dc_trace;

HRESULT dc_result(const char *method, HRESULT hr)
{
    if (SUCCEEDED(hr))
        return DC_OK;
    DCTRACE("%s failed (%x)\n", method, (unsigned)hr);
    return hr;
}

HRESULT dc_draw_result(const char *method, HRESULT hr)
{
    hr = dc_result(method, hr);
    if (hr == DC_OK || hr == DC_OUTOFMEMORY)
        return hr;
    return DC_INVALIDCALL;
}

/* render states (the numbers shared by DX7, 8 and 9) */
enum {
    RS_ZENABLE = 7, RS_FILLMODE = 8, RS_SHADEMODE = 9, RS_LINEPATTERN = 10, RS_ZWRITEENABLE = 14,
    RS_ALPHATESTENABLE = 15, RS_LASTPIXEL = 16, RS_SRCBLEND = 19, RS_DESTBLEND = 20, RS_CULLMODE = 22,
    RS_ZFUNC = 23, RS_ALPHAREF = 24, RS_ALPHAFUNC = 25, RS_DITHERENABLE = 26, RS_ALPHABLENDENABLE = 27,
    RS_FOGENABLE = 28, RS_SPECULARENABLE = 29, RS_ZVISIBLE = 30, RS_FOGCOLOR = 34, RS_FOGTABLEMODE = 35,
    RS_FOGSTART = 36, RS_FOGEND = 37, RS_FOGDENSITY = 38, RS_EDGEANTIALIAS = 40, RS_ZBIAS = 47,
    RS_RANGEFOGENABLE = 48, RS_STENCILENABLE = 52, RS_STENCILFAIL = 53, RS_STENCILZFAIL = 54,
    RS_STENCILPASS = 55, RS_STENCILFUNC = 56, RS_STENCILREF = 57, RS_STENCILMASK = 58,
    RS_STENCILWRITEMASK = 59, RS_TEXTUREFACTOR = 60, RS_WRAP0 = 128, RS_CLIPPING = 136, RS_LIGHTING = 137,
    RS_AMBIENT = 139, RS_FOGVERTEXMODE = 140, RS_COLORVERTEX = 141, RS_LOCALVIEWER = 142,
    RS_NORMALIZENORMALS = 143, RS_DIFFUSEMATERIALSOURCE = 145, RS_SPECULARMATERIALSOURCE = 146,
    RS_AMBIENTMATERIALSOURCE = 147, RS_EMISSIVEMATERIALSOURCE = 148, RS_VERTEXBLEND = 151,
    RS_CLIPPLANEENABLE = 152, RS_SOFTWAREVERTEXPROCESSING = 153, RS_POINTSIZE = 154, RS_POINTSIZE_MIN = 155,
    RS_POINTSPRITEENABLE = 156, RS_POINTSCALEENABLE = 157, RS_POINTSCALE_A = 158, RS_POINTSCALE_B = 159,
    RS_POINTSCALE_C = 160, RS_MULTISAMPLEANTIALIAS = 161, RS_MULTISAMPLEMASK = 162, RS_PATCHEDGESTYLE = 163,
    RS_PATCHSEGMENTS = 164, RS_POINTSIZE_MAX = 166, RS_INDEXEDVERTEXBLENDENABLE = 167,
    RS_COLORWRITEENABLE = 168, RS_TWEENFACTOR = 170, RS_BLENDOP = 171, RS_POSITIONDEGREE = 172,
    RS_NORMALDEGREE = 173, RS_SCISSORTESTENABLE = 174, RS_MINTESSELLATIONLEVEL = 178,
    RS_MAXTESSELLATIONLEVEL = 179, RS_COLORWRITEENABLE1 = 190, RS_COLORWRITEENABLE2 = 191,
    RS_COLORWRITEENABLE3 = 192, RS_BLENDFACTOR = 193, RS_SRGBWRITEENABLE = 194, RS_DEPTHBIAS = 195,
    RS_WRAP8 = 198, RS_SEPARATEALPHABLENDENABLE = 206, RS_SRCBLENDALPHA = 207, RS_DESTBLENDALPHA = 208,
    RS_BLENDOPALPHA = 209,
};
/* texture stage states */
enum { TSS_COLOROP = 1, TSS_COLORARG1, TSS_COLORARG2, TSS_ALPHAOP, TSS_ALPHAARG1, TSS_ALPHAARG2,
       TSS_BUMPENVMAT00, TSS_BUMPENVMAT01, TSS_BUMPENVMAT10, TSS_BUMPENVMAT11, TSS_TEXCOORDINDEX,
       TSS_BUMPENVLSCALE = 22, TSS_BUMPENVLOFFSET, TSS_TEXTURETRANSFORMFLAGS, TSS_COLORARG0 = 26,
       TSS_ALPHAARG0, TSS_RESULTARG, TSS_CONSTANT = 32 };
/* sampler states (D3D9) and the DX7 stage states they become */
enum { SS_ADDRESSU = 1, SS_ADDRESSV, SS_ADDRESSW, SS_BORDERCOLOR, SS_MAGFILTER, SS_MINFILTER, SS_MIPFILTER,
       SS_MIPMAPLODBIAS, SS_MAXMIPLEVEL, SS_MAXANISOTROPY };
enum { TSS7_ADDRESSU = 13, TSS7_ADDRESSV, TSS7_BORDERCOLOR, TSS7_MAGFILTER, TSS7_MINFILTER, TSS7_MIPFILTER,
       TSS7_MIPMAPLODBIAS, TSS7_MAXMIPLEVEL, TSS7_MAXANISOTROPY };

#define F1 0x3F800000u              /* 1.0f */

static float as_f(DWORD v) { union { DWORD u; float f; } x; x.u = v; return x.f; }

/* ------------------------------------------------------------ to the back end */

static int rs_to7(DWORD s)
{
    if (s >= 153)
        return 0;
    switch (s) {
    case RS_ZENABLE: case RS_FILLMODE: case RS_SHADEMODE: case RS_LINEPATTERN: case RS_ZWRITEENABLE:
    case RS_ALPHATESTENABLE: case RS_LASTPIXEL: case RS_SRCBLEND: case RS_DESTBLEND: case RS_CULLMODE:
    case RS_ZFUNC: case RS_ALPHAREF: case RS_ALPHAFUNC: case RS_DITHERENABLE: case RS_ALPHABLENDENABLE:
    case RS_FOGENABLE: case RS_SPECULARENABLE: case RS_FOGCOLOR: case RS_FOGTABLEMODE: case RS_FOGSTART:
    case RS_FOGEND: case RS_FOGDENSITY: case RS_EDGEANTIALIAS: case RS_ZBIAS: case RS_RANGEFOGENABLE:
    case RS_STENCILENABLE: case RS_STENCILFAIL: case RS_STENCILZFAIL: case RS_STENCILPASS:
    case RS_STENCILFUNC: case RS_STENCILREF: case RS_STENCILMASK: case RS_STENCILWRITEMASK:
    case RS_TEXTUREFACTOR: case RS_CLIPPING: case RS_LIGHTING: case RS_AMBIENT: case RS_FOGVERTEXMODE:
    case RS_COLORVERTEX: case RS_LOCALVIEWER: case RS_NORMALIZENORMALS: case RS_DIFFUSEMATERIALSOURCE:
    case RS_SPECULARMATERIALSOURCE: case RS_AMBIENTMATERIALSOURCE: case RS_EMISSIVEMATERIALSOURCE:
    case RS_VERTEXBLEND: case RS_CLIPPLANEENABLE:
        return 1;
    }
    return s >= RS_WRAP0 && s < RS_WRAP0 + 8;
}

static void apply_rs(struct dc_dev *d, DWORD s, DWORD v)
{
    if (s == RS_DEPTHBIAS && d->ver == 9) {
        /* the D3D9 float bias as a DX7 z bias (0..16, larger is nearer) */
        float f = -as_f(v) * 65536.0f;
        int z = f > 16 ? 16 : f < 0 ? 0 : (int)f;
        be_rs(d->be, RS_ZBIAS, (DWORD)z);
        return;
    }
    if (s == RS_VERTEXBLEND && v > 3)
        v = 0;
    if (rs_to7(s))
        be_rs(d->be, s, v);
}

static void apply_tss(struct dc_dev *d, DWORD st, DWORD t, DWORD v)
{
    if (t >= 1 && t <= TSS_TEXTURETRANSFORMFLAGS && (t <= TSS_TEXCOORDINDEX || t >= TSS_BUMPENVLSCALE))
        be_tss(d->be, st, t, v);
}

static void apply_samp(struct dc_dev *d, DWORD st, DWORD t, DWORD v)
{
    switch (t) {
    case SS_ADDRESSU: be_tss(d->be, st, TSS7_ADDRESSU, v); break;
    case SS_ADDRESSV: be_tss(d->be, st, TSS7_ADDRESSV, v); break;
    case SS_BORDERCOLOR: be_tss(d->be, st, TSS7_BORDERCOLOR, v); break;
    case SS_MAGFILTER: be_tss(d->be, st, TSS7_MAGFILTER, v == 2 || v > 3 ? 2 : v == 3 ? 5 : 1); break;
    case SS_MINFILTER: be_tss(d->be, st, TSS7_MINFILTER, v == 2 || v > 3 ? 2 : v == 3 ? 3 : 1); break;
    case SS_MIPFILTER: be_tss(d->be, st, TSS7_MIPFILTER, v > 2 ? 3 : v + 1); break;
    case SS_MIPMAPLODBIAS: be_tss(d->be, st, TSS7_MIPMAPLODBIAS, v); break;
    case SS_MAXMIPLEVEL: be_tss(d->be, st, TSS7_MAXMIPLEVEL, v); break;
    case SS_MAXANISOTROPY: be_tss(d->be, st, TSS7_MAXANISOTROPY, v); break;
    }
}

static void apply_transform(struct dc_dev *d, DWORD w, const float *m)
{
    static const BYTE to7[16] = { 1, 4, 5, 6, 2, 3, 0, 0, 16, 17, 18, 19, 20, 21, 22, 23 };
    if (w < 16 && to7[w])
        be_transform(d->be, to7[w], m);
}

static float *transform_ptr(struct dc_state *s, DWORD w)
{
    if (w <= DCT_WORLD3)
        return s->world[w];
    if (w == DCT_VIEW)
        return s->view;
    if (w == DCT_PROJ)
        return s->proj;
    if (w >= DCT_TEX0 && w < DCT_TEX0 + DC_STAGES)
        return s->texm[w - DCT_TEX0];
    return NULL;
}

/* ---------------------------------------------------------------- state */

static struct dc_state *target(struct dc_dev *d) { return d->recording ? &d->recording->s : &d->st; }

static void identity(float *m)
{
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1;
}

void dc_set_rs(struct dc_dev *d, DWORD s, DWORD v)
{
    if (s >= DC_RS)
        return;
    target(d)->rs[s] = v;
    if (d->recording) {
        d->recording->m.rs[s / 32] |= 1u << (s % 32);
        return;
    }
    apply_rs(d, s, v);
}

void dc_set_tss(struct dc_dev *d, DWORD st, DWORD t, DWORD v)
{
    if (st >= DC_STAGES || t >= DC_TSS)
        return;
    target(d)->tss[st][t] = v;
    if (d->recording) {
        d->recording->m.tss[st] |= 1u << t;
        return;
    }
    apply_tss(d, st, t, v);
}

void dc_set_samp(struct dc_dev *d, DWORD st, DWORD t, DWORD v)
{
    if (st >= DC_STAGES || t >= DC_SAMP)
        return;
    target(d)->samp[st][t] = v;
    if (d->recording) {
        d->recording->m.samp[st] |= 1u << t;
        return;
    }
    apply_samp(d, st, t, v);
}

void dc_set_transform(struct dc_dev *d, DWORD w, const float *m)
{
    float *p = transform_ptr(target(d), w);
    if (!p)
        return;
    memcpy(p, m, 64);
    if (d->recording) {
        d->recording->m.transform |= 1u << w;
        return;
    }
    apply_transform(d, w, m);
}

const float *dc_get_transform(struct dc_dev *d, DWORD w) { return transform_ptr(&d->st, w); }

static struct dc_light *light_slot(struct dc_state *s, DWORD i, int grow)
{
    if (i >= DC_LIGHTS_MAX)
        return NULL;
    if ((int)i >= s->nlights) {
        if (!grow)
            return NULL;
        int n = (int)i + 8;
        struct dc_light *l = mem_alloc(sizeof *l * (unsigned)n);
        if (!l)
            return NULL;
        if (s->lights) {
            memcpy(l, s->lights, sizeof *l * (unsigned)s->nlights);
            mem_free(s->lights);
        }
        s->lights = l;
        s->nlights = n;
    }
    return &s->lights[i];
}

HRESULT dc_set_light(struct dc_dev *d, DWORD i, const float *l)
{
    DWORD type;
    memcpy(&type, l, 4);
    if (type < 1 || type > 3)
        return DC_INVALIDCALL;
    struct dc_light *s = light_slot(target(d), i, 1);
    if (!s)
        return DC_OUTOFMEMORY;
    memcpy(s->l, l, sizeof s->l);
    s->set = 1;
    if (d->recording) {
        d->recording->m.lights = 1;
        return DC_OK;
    }
    return be_light(d->be, i, l);
}

HRESULT dc_get_light(struct dc_dev *d, DWORD i, float *l)
{
    struct dc_light *s = light_slot(&d->st, i, 0);
    if (!s || !s->set)
        return DC_INVALIDCALL;
    memcpy(l, s->l, sizeof s->l);
    return DC_OK;
}

HRESULT dc_light_enable(struct dc_dev *d, DWORD i, int on)
{
    struct dc_light *s = light_slot(target(d), i, 1);
    if (!s)
        return DC_OUTOFMEMORY;
    if (!s->set) {
        /* the default light: white, directional, along +z */
        memset(s->l, 0, sizeof s->l);
        DWORD dir = 3;
        memcpy(s->l, &dir, 4);
        s->l[1] = s->l[2] = s->l[3] = 1;
        s->l[22] = 1;                   /* Direction.z */
        s->set = 1;
        if (!d->recording)
            be_light(d->be, i, s->l);
    }
    s->on = on != 0;
    if (d->recording) {
        d->recording->m.lights = 1;
        return DC_OK;
    }
    return be_light_enable(d->be, i, on);
}

HRESULT dc_get_light_enable(struct dc_dev *d, DWORD i, BOOL *on)
{
    struct dc_light *s = light_slot(&d->st, i, 0);
    if (!s || !s->set)
        return DC_INVALIDCALL;
    *on = s->on ? 128 : 0;              /* what the reference runtime returns */
    if (d->ver == 9 && s->on)
        *on = TRUE;
    return DC_OK;
}

void dc_set_material(struct dc_dev *d, const float *m)
{
    memcpy(target(d)->material, m, sizeof d->st.material);
    if (d->recording) {
        d->recording->m.material = 1;
        return;
    }
    be_material(d->be, m);
}

HRESULT dc_set_viewport(struct dc_dev *d, const DWORD *vp)
{
    memcpy(target(d)->viewport, vp, sizeof d->st.viewport);
    if (d->recording) {
        d->recording->m.viewport = 1;
        return DC_OK;
    }
    be_viewport(d->be, vp);
    return DC_OK;
}

void dc_set_clip(struct dc_dev *d, DWORD i, const float *p)
{
    if (i >= 6)
        return;
    memcpy(target(d)->clip[i], p, 16);
    if (d->recording) {
        d->recording->m.clip |= 1 << i;
        return;
    }
    be_clip_plane(d->be, i, p);
}

static void hold(struct dc_dev *d, void **slot, void *obj)
{
    if (*slot == obj)
        return;
    if (obj)
        d->ops->addref(obj);
    if (*slot)
        d->ops->release(*slot);
    *slot = obj;
}

static void apply_texture(struct dc_dev *d, DWORD st, void *tex)
{
    be_surf *s = NULL;
    if (tex) {
        struct dc_res *r = d->ops->res_of(tex);
        if (r)
            s = r->surf;
    }
    if (s != d->be_tex[st]) {
        be_texture(d->be, st, s);
        d->be_tex[st] = s;
    }
}

HRESULT dc_set_texture(struct dc_dev *d, DWORD st, void *tex)
{
    if (st >= DC_STAGES)
        return d->ver == 9 ? DC_OK : DC_INVALIDCALL;
    hold(d, &target(d)->tex[st], tex);
    if (d->recording) {
        d->recording->m.tex |= 1u << st;
        return DC_OK;
    }
    apply_texture(d, st, tex);
    return DC_OK;
}

void dc_set_stream(struct dc_dev *d, DWORD n, void *vb, DWORD offset, DWORD stride)
{
    if (n >= DC_STREAMS)
        return;
    struct dc_state *s = target(d);
    hold(d, &s->vb[n], vb);
    s->soffset[n] = offset;
    s->stride[n] = stride;
    if (d->recording)
        d->recording->m.streams = 1;
}

void dc_set_indices(struct dc_dev *d, void *ib, int base)
{
    struct dc_state *s = target(d);
    hold(d, &s->ib, ib);
    s->base_vertex = base;
    if (d->recording)
        d->recording->m.indices = 1;
}

void dc_set_fvf(struct dc_dev *d, DWORD fvf)
{
    struct dc_state *s = target(d);
    s->fvf = fvf;
    if (d->recording) {
        d->recording->m.fvf = 1;
        return;
    }
    decl_from_fvf(&d->fvf_decl, fvf);
}

static void decl_ref(struct dc_decl *x, int add)
{
    if (!x)
        return;
    if (add)
        x->ref++;
    else if (--x->ref <= 0) {
        mem_free(x->obj);
        mem_free(x);
    }
}

void dc_decl_unref(struct dc_decl *x) { decl_ref(x, 0); }

void dc_set_scissor(struct dc_dev *d, const DWORD *r)
{
    memcpy(target(d)->scissor, r, sizeof d->st.scissor);
    if (d->recording)
        d->recording->m.scissor = 1;
}

/* Keep the original range of readable indices, but allocate only pages
 * that receive writes. A sparse palette number need not cost several MiB. */
#define PALETTE_LIMIT 4096
#define PALETTES_PER_PAGE 16
typedef PALETTEENTRY palette_entries[256];
struct dc_palettes {
    UINT count;
    palette_entries *pages[PALETTE_LIMIT / PALETTES_PER_PAGE];
};

static int has_palette(const struct dc_dev *d, UINT n)
{
    return d->palettes && n < PALETTE_LIMIT && n < d->palettes->count;
}

HRESULT dc_set_palette_entries(struct dc_dev *d, UINT n, const PALETTEENTRY *entries)
{
    if (!entries || n >= PALETTE_LIMIT)
        return DC_INVALIDCALL;
    if (!d->palettes)
        d->palettes = mem_alloc(sizeof *d->palettes);
    struct dc_palettes *p = d->palettes;
    if (!p)
        return DC_INVALIDCALL;
    UINT page = n / PALETTES_PER_PAGE;
    if (!p->pages[page]) {
        p->pages[page] = mem_alloc(sizeof(palette_entries) * PALETTES_PER_PAGE);
        if (!p->pages[page])
            return DC_INVALIDCALL;
    }
    memcpy(p->pages[page][n % PALETTES_PER_PAGE], entries, sizeof(palette_entries));
    if (n >= p->count)
        p->count = n + PALETTES_PER_PAGE;
    return DC_OK;
}

HRESULT dc_get_palette_entries(const struct dc_dev *d, UINT n, PALETTEENTRY *entries)
{
    if (!entries || !has_palette(d, n))
        return DC_INVALIDCALL;
    const palette_entries *page = d->palettes->pages[n / PALETTES_PER_PAGE];
    if (page)
        memcpy(entries, page[n % PALETTES_PER_PAGE], sizeof *page);
    else
        memset(entries, 0, sizeof *page);
    return DC_OK;
}

HRESULT dc_set_palette(struct dc_dev *d, UINT n)
{
    if (!has_palette(d, n))
        return DC_INVALIDCALL;
    target(d)->palette = n;
    if (d->recording)
        d->recording->m.palette = 1;
    return DC_OK;
}

void dc_set_decl(struct dc_dev *d, struct dc_decl *decl)
{
    struct dc_state *s = target(d);
    decl_ref(decl, 1);
    decl_ref(s->decl, 0);
    s->decl = decl;
    if (d->recording)
        d->recording->m.decl = 1;
}

static void vs_ref(struct dc_vs *v, int add)
{
    if (!v)
        return;
    if (add) {
        v->ref++;
    } else if (--v->ref <= 0) {
        vs_free(v);
        decl_ref(v->decl, 0);
        mem_free(v->obj);
        mem_free(v);
    }
}

void dc_vs_unref(struct dc_vs *v) { vs_ref(v, 0); }

void dc_set_vs(struct dc_dev *d, struct dc_vs *vs)
{
    struct dc_state *s = target(d);
    vs_ref(vs, 1);
    vs_ref(s->vs, 0);
    s->vs = vs;
    if (d->recording)
        d->recording->m.vs = 1;
}

HRESULT dc_set_vsc(struct dc_dev *d, int kind, DWORD reg, const void *v, DWORD count)
{
    struct dc_state *s = target(d);
    DWORD max = kind == 0 ? VS_CONSTS : 16;
    if (reg >= max || count > max - reg)
        return DC_INVALIDCALL;
    if (kind == 0)
        memcpy(s->vsc.f[reg], v, count * 16);
    else if (kind == 1)
        memcpy(s->vsc.i[reg], v, count * 16);
    else
        memcpy(&s->vsc.b[reg], v, count * 4);
    if (d->recording) {
        if (kind == 0)
            d->recording->m.vsc_f = 1;
        else
            d->recording->m.vsc_ib = 1;
    }
    return DC_OK;
}

HRESULT dc_get_vsc(struct dc_dev *d, int kind, DWORD reg, void *v, DWORD count)
{
    DWORD max = kind == 0 ? VS_CONSTS : 16;
    if (reg >= max || count > max - reg)
        return DC_INVALIDCALL;
    if (kind == 0)
        memcpy(v, d->st.vsc.f[reg], count * 16);
    else if (kind == 1)
        memcpy(v, d->st.vsc.i[reg], count * 16);
    else
        memcpy(v, &d->st.vsc.b[reg], count * 4);
    return DC_OK;
}

static void state_release(struct dc_dev *d, struct dc_state *s)
{
    for (int i = 0; i < DC_STAGES; i++)
        hold(d, &s->tex[i], NULL);
    for (int i = 0; i < DC_STREAMS; i++)
        hold(d, &s->vb[i], NULL);
    hold(d, &s->ib, NULL);
    decl_ref(s->decl, 0);
    s->decl = NULL;
    vs_ref(s->vs, 0);
    s->vs = NULL;
    mem_free(s->lights);
    s->lights = NULL;
    s->nlights = 0;
}

void dc_release_all(struct dc_dev *d)
{
    state_release(d, &d->st);
    memset(d->be_tex, 0, sizeof d->be_tex);
}

/* ------------------------------------------------------------- defaults */

void dc_defaults(struct dc_dev *d)
{
    DWORD *r = d->st.rs;
    memset(r, 0, sizeof d->st.rs);
    r[RS_ZENABLE] = d->params.zfmt ? 1 : 0;
    r[RS_FILLMODE] = 3;
    r[RS_SHADEMODE] = 2;
    r[RS_ZWRITEENABLE] = TRUE;
    r[RS_LASTPIXEL] = TRUE;
    r[RS_SRCBLEND] = 2;
    r[RS_DESTBLEND] = 1;
    r[RS_CULLMODE] = 3;
    r[RS_ZFUNC] = 4;
    r[RS_ALPHAFUNC] = 8;
    r[RS_FOGEND] = F1;
    r[RS_FOGDENSITY] = F1;
    r[RS_STENCILFAIL] = r[RS_STENCILZFAIL] = r[RS_STENCILPASS] = 1;
    r[RS_STENCILFUNC] = 8;
    r[RS_STENCILMASK] = r[RS_STENCILWRITEMASK] = 0xFFFFFFFF;
    r[RS_TEXTUREFACTOR] = 0xFFFFFFFF;
    r[RS_CLIPPING] = TRUE;
    r[RS_LIGHTING] = TRUE;
    r[RS_COLORVERTEX] = TRUE;
    r[RS_LOCALVIEWER] = TRUE;
    r[RS_DIFFUSEMATERIALSOURCE] = 1;
    r[RS_SPECULARMATERIALSOURCE] = 2;
    r[RS_SOFTWAREVERTEXPROCESSING] = d->swvp;
    r[RS_POINTSIZE] = F1;
    r[RS_POINTSIZE_MIN] = d->ver == 9 ? F1 : 0;
    r[RS_POINTSCALE_A] = F1;
    r[RS_MULTISAMPLEANTIALIAS] = TRUE;
    r[RS_MULTISAMPLEMASK] = 0xFFFFFFFF;
    r[RS_PATCHSEGMENTS] = d->ver == 8 ? F1 : 0;
    r[RS_POINTSIZE_MAX] = 0x3F800000;   /* 1.0: MaxPointSize of the caps */
    r[RS_COLORWRITEENABLE] = 15;
    r[RS_BLENDOP] = 1;
    if (d->ver == 9) {
        r[RS_POSITIONDEGREE] = 3;       /* D3DDEGREE_CUBIC */
        r[RS_NORMALDEGREE] = 1;
        r[RS_MINTESSELLATIONLEVEL] = F1;
        r[RS_MAXTESSELLATIONLEVEL] = F1;
        r[RS_COLORWRITEENABLE1] = r[RS_COLORWRITEENABLE2] = r[RS_COLORWRITEENABLE3] = 15;
        r[RS_BLENDFACTOR] = 0xFFFFFFFF;
        r[RS_SRCBLENDALPHA] = 2;
        r[RS_DESTBLENDALPHA] = 1;
        r[RS_BLENDOPALPHA] = 1;
    }
    for (DWORD s = 0; s < DC_RS; s++)
        if (rs_to7(s))
            apply_rs(d, s, r[s]);
    for (DWORD st = 0; st < DC_STAGES; st++) {
        DWORD *t = d->st.tss[st];
        memset(t, 0, sizeof d->st.tss[st]);
        t[TSS_COLOROP] = st ? 1 : 4;
        t[TSS_COLORARG1] = 2;
        t[TSS_COLORARG2] = 1;
        t[TSS_ALPHAOP] = st ? 1 : 2;
        t[TSS_ALPHAARG1] = 2;
        t[TSS_ALPHAARG2] = 1;
        t[TSS_TEXCOORDINDEX] = st;
        t[TSS_COLORARG0] = t[TSS_ALPHAARG0] = t[TSS_RESULTARG] = 1;
        for (DWORD k = 1; k < DC_TSS; k++)
            apply_tss(d, st, k, t[k]);
        DWORD *s = d->st.samp[st];
        memset(s, 0, sizeof d->st.samp[st]);
        s[SS_ADDRESSU] = s[SS_ADDRESSV] = s[SS_ADDRESSW] = 1;
        s[SS_MAGFILTER] = s[SS_MINFILTER] = 1;
        s[SS_MAXANISOTROPY] = 1;
        for (DWORD k = 1; k < DC_SAMP; k++)
            apply_samp(d, st, k, s[k]);
        hold(d, &d->st.tex[st], NULL);
        apply_texture(d, st, NULL);
    }
    for (int i = 0; i < 4; i++) {
        identity(d->st.world[i]);
        apply_transform(d, (DWORD)i, d->st.world[i]);
    }
    identity(d->st.view);
    identity(d->st.proj);
    apply_transform(d, DCT_VIEW, d->st.view);
    apply_transform(d, DCT_PROJ, d->st.proj);
    for (int i = 0; i < DC_STAGES; i++) {
        identity(d->st.texm[i]);
        apply_transform(d, DCT_TEX0 + (DWORD)i, d->st.texm[i]);
    }
    memset(d->st.material, 0, sizeof d->st.material);
    be_material(d->be, d->st.material);
    memset(d->st.clip, 0, sizeof d->st.clip);
    for (DWORD i = 0; i < 6; i++)
        be_clip_plane(d->be, i, d->st.clip[i]);
    for (int i = 0; i < d->st.nlights; i++)
        if (d->st.lights[i].on)
            be_light_enable(d->be, (DWORD)i, 0);
    mem_free(d->st.lights);
    d->st.lights = NULL;
    d->st.nlights = 0;
    DWORD vp[6] = { 0, 0, d->params.w, d->params.h, 0, F1 };
    dc_set_viewport(d, vp);
    d->st.scissor[0] = d->st.scissor[1] = 0;
    d->st.scissor[2] = d->params.w;
    d->st.scissor[3] = d->params.h;
    for (int i = 0; i < DC_STREAMS; i++) {
        hold(d, &d->st.vb[i], NULL);
        d->st.stride[i] = d->st.soffset[i] = 0;
        d->st.sfreq[i] = 1;
    }
    hold(d, &d->st.ib, NULL);
    d->st.base_vertex = 0;
    d->st.fvf = 0;
    decl_from_fvf(&d->fvf_decl, 0);
    decl_ref(d->st.decl, 0);
    d->st.decl = NULL;
    vs_ref(d->st.vs, 0);
    d->st.vs = NULL;
    memset(&d->st.vsc, 0, sizeof d->st.vsc);
}

HRESULT dc_init(struct dc_dev *d, const struct be_params *p, int ver, const struct dc_ops *ops)
{
    memset(d, 0, sizeof *d);
    d->ver = ver;
    d->ops = ops;
    d->params = *p;
    d->next_block = 1;
    HRESULT hr = be_open(&d->be, p);
    if (FAILED(hr))
        return hr;
    be_get_caps(&d->caps);
    dc_defaults(d);
    return DC_OK;
}

void dc_free(struct dc_dev *d)
{
    while (d->blocks) {
        struct dc_block *b = d->blocks;
        d->blocks = b->next;
        state_release(d, &b->s);
        mem_free(b);
    }
    if (d->recording) {
        state_release(d, &d->recording->s);
        mem_free(d->recording);
        d->recording = NULL;
    }
    dc_release_all(d);
    if (d->palettes) {
        for (UINT i = 0; i < PALETTE_LIMIT / PALETTES_PER_PAGE; i++)
            mem_free(d->palettes->pages[i]);
        mem_free(d->palettes);
        d->palettes = NULL;
    }
    be_close(d->be);
    d->be = NULL;
    mem_free(d->vout);
    mem_free(d->tl);
    mem_free(d->idx);
    mem_free(d->conv);
}

/* ---------------------------------------------------------- state blocks */

static const BYTE rs_pixel[] = {
    RS_ZENABLE, RS_FILLMODE, RS_SHADEMODE, RS_LINEPATTERN, RS_ZWRITEENABLE, RS_ALPHATESTENABLE, RS_LASTPIXEL,
    RS_SRCBLEND, RS_DESTBLEND, RS_ZFUNC, RS_ALPHAREF, RS_ALPHAFUNC, RS_DITHERENABLE, RS_FOGSTART, RS_FOGEND,
    RS_FOGDENSITY, RS_ALPHABLENDENABLE, RS_EDGEANTIALIAS, RS_ZBIAS, RS_STENCILENABLE, RS_STENCILFAIL,
    RS_STENCILZFAIL, RS_STENCILPASS, RS_STENCILFUNC, RS_STENCILREF, RS_STENCILMASK, RS_STENCILWRITEMASK,
    RS_TEXTUREFACTOR, RS_WRAP0, RS_WRAP0 + 1, RS_WRAP0 + 2, RS_WRAP0 + 3, RS_WRAP0 + 4, RS_WRAP0 + 5,
    RS_WRAP0 + 6, RS_WRAP0 + 7, RS_COLORWRITEENABLE, RS_BLENDOP, RS_SCISSORTESTENABLE, RS_COLORWRITEENABLE1,
    RS_COLORWRITEENABLE2, RS_COLORWRITEENABLE3, RS_BLENDFACTOR, RS_SRGBWRITEENABLE, RS_DEPTHBIAS,
    RS_SEPARATEALPHABLENDENABLE, RS_SRCBLENDALPHA, RS_DESTBLENDALPHA, RS_BLENDOPALPHA,
};
static const BYTE rs_vertex[] = {
    RS_SHADEMODE, RS_SPECULARENABLE, RS_CULLMODE, RS_FOGENABLE, RS_FOGCOLOR, RS_FOGTABLEMODE, RS_FOGSTART,
    RS_FOGEND, RS_FOGDENSITY, RS_RANGEFOGENABLE, RS_AMBIENT, RS_COLORVERTEX, RS_FOGVERTEXMODE, RS_CLIPPING,
    RS_LIGHTING, RS_NORMALIZENORMALS, RS_LOCALVIEWER, RS_EMISSIVEMATERIALSOURCE, RS_AMBIENTMATERIALSOURCE,
    RS_DIFFUSEMATERIALSOURCE, RS_SPECULARMATERIALSOURCE, RS_VERTEXBLEND, RS_CLIPPLANEENABLE,
    RS_SOFTWAREVERTEXPROCESSING, RS_POINTSIZE, RS_POINTSIZE_MIN, RS_POINTSPRITEENABLE, RS_POINTSCALEENABLE,
    RS_POINTSCALE_A, RS_POINTSCALE_B, RS_POINTSCALE_C, RS_MULTISAMPLEANTIALIAS, RS_MULTISAMPLEMASK,
    RS_PATCHEDGESTYLE, RS_PATCHSEGMENTS, RS_POINTSIZE_MAX, RS_INDEXEDVERTEXBLENDENABLE, RS_TWEENFACTOR,
    RS_POSITIONDEGREE, RS_NORMALDEGREE, RS_MINTESSELLATIONLEVEL, RS_MAXTESSELLATIONLEVEL,
};

static void mark_rs(struct dc_mask *m, const BYTE *l, int n)
{
    for (int i = 0; i < n; i++)
        m->rs[l[i] / 32] |= 1u << (l[i] % 32);
}

struct dc_block *dc_block_new(struct dc_dev *d, int type)
{
    struct dc_block *b = mem_alloc(sizeof *b);
    if (!b)
        return NULL;
    struct dc_mask *m = &b->m;
    if (type == 1) {
        memset(m->rs, 0xFF, sizeof m->rs);
        for (int i = 0; i < DC_STAGES; i++)
            m->tss[i] = m->samp[i] = 0xFFFFFFFE;
        m->tex = 0xFF;
        m->transform = 0xFF3F;
        m->viewport = m->material = m->lights = m->streams = m->indices = m->fvf = m->decl = m->vs = 1;
        m->vsc_f = m->vsc_ib = m->scissor = m->palette = 1;
        m->clip = 0x3F;
    } else if (type == 2) {
        mark_rs(m, rs_pixel, sizeof rs_pixel);
        for (int i = 0; i < DC_STAGES; i++) {
            m->tss[i] = 0xFFFFFFFE & ~(1u << TSS_TEXCOORDINDEX) & ~(1u << TSS_TEXTURETRANSFORMFLAGS);
            m->samp[i] = 0xFFFFFFFE;
        }
    } else if (type == 3) {
        mark_rs(m, rs_vertex, sizeof rs_vertex);
        for (int i = 0; i < DC_STAGES; i++)
            m->tss[i] = 1u << TSS_TEXCOORDINDEX | 1u << TSS_TEXTURETRANSFORMFLAGS;
        m->lights = m->vs = m->vsc_f = m->vsc_ib = m->fvf = m->decl = 1;
    }
    if (type)
        dc_block_capture(d, b);
    return b;
}

static void copy_lights(struct dc_state *dst, const struct dc_state *src)
{
    mem_free(dst->lights);
    dst->lights = NULL;
    dst->nlights = 0;
    if (src->nlights && (dst->lights = mem_alloc(sizeof *src->lights * (unsigned)src->nlights)) != NULL) {
        memcpy(dst->lights, src->lights, sizeof *src->lights * (unsigned)src->nlights);
        dst->nlights = src->nlights;
    }
}

void dc_block_capture(struct dc_dev *d, struct dc_block *b)
{
    const struct dc_state *s = &d->st;
    struct dc_state *o = &b->s;
    const struct dc_mask *m = &b->m;
    for (DWORD i = 0; i < DC_RS; i++)
        if (m->rs[i / 32] & (1u << (i % 32)))
            o->rs[i] = s->rs[i];
    for (int st = 0; st < DC_STAGES; st++) {
        for (DWORD t = 0; t < DC_TSS; t++)
            if (m->tss[st] & (1u << t))
                o->tss[st][t] = s->tss[st][t];
        for (DWORD t = 0; t < DC_SAMP; t++)
            if (m->samp[st] & (1u << t))
                o->samp[st][t] = s->samp[st][t];
        if (m->tex & (1u << st))
            hold(d, &o->tex[st], s->tex[st]);
    }
    for (DWORD w = 0; w < 16; w++)
        if (m->transform & (1u << w))
            memcpy(transform_ptr(o, w), transform_ptr((struct dc_state *)s, w), 64);
    if (m->viewport)
        memcpy(o->viewport, s->viewport, sizeof o->viewport);
    if (m->material)
        memcpy(o->material, s->material, sizeof o->material);
    for (int i = 0; i < 6; i++)
        if (m->clip & (1 << i))
            memcpy(o->clip[i], s->clip[i], 16);
    if (m->lights)
        copy_lights(o, s);
    if (m->streams)
        for (int i = 0; i < DC_STREAMS; i++) {
            hold(d, &o->vb[i], s->vb[i]);
            o->stride[i] = s->stride[i];
            o->soffset[i] = s->soffset[i];
            o->sfreq[i] = s->sfreq[i];
        }
    if (m->indices) {
        hold(d, &o->ib, s->ib);
        o->base_vertex = s->base_vertex;
    }
    if (m->fvf)
        o->fvf = s->fvf;
    if (m->decl) {
        decl_ref(s->decl, 1);
        decl_ref(o->decl, 0);
        o->decl = s->decl;
    }
    if (m->vs) {
        vs_ref(s->vs, 1);
        vs_ref(o->vs, 0);
        o->vs = s->vs;
    }
    if (m->vsc_f)
        memcpy(o->vsc.f, s->vsc.f, sizeof o->vsc.f);
    if (m->vsc_ib) {
        memcpy(o->vsc.i, s->vsc.i, sizeof o->vsc.i);
        memcpy(o->vsc.b, s->vsc.b, sizeof o->vsc.b);
    }
    if (m->scissor)
        memcpy(o->scissor, s->scissor, sizeof o->scissor);
    if (m->palette)
        o->palette = s->palette;
}

void dc_block_apply(struct dc_dev *d, struct dc_block *b)
{
    const struct dc_state *s = &b->s;
    const struct dc_mask *m = &b->m;
    for (DWORD i = 0; i < DC_RS; i++)
        if (m->rs[i / 32] & (1u << (i % 32)))
            dc_set_rs(d, i, s->rs[i]);
    for (DWORD st = 0; st < DC_STAGES; st++) {
        for (DWORD t = 1; t < DC_TSS; t++)
            if (m->tss[st] & (1u << t))
                dc_set_tss(d, st, t, s->tss[st][t]);
        for (DWORD t = 1; t < DC_SAMP; t++)
            if (m->samp[st] & (1u << t))
                dc_set_samp(d, st, t, s->samp[st][t]);
        if (m->tex & (1u << st))
            dc_set_texture(d, st, s->tex[st]);
    }
    for (DWORD w = 0; w < 16; w++)
        if (m->transform & (1u << w))
            dc_set_transform(d, w, transform_ptr((struct dc_state *)s, w));
    if (m->viewport)
        dc_set_viewport(d, s->viewport);
    if (m->material)
        dc_set_material(d, s->material);
    for (DWORD i = 0; i < 6; i++)
        if (m->clip & (1 << i))
            dc_set_clip(d, i, s->clip[i]);
    if (m->lights) {
        for (int i = 0; i < s->nlights; i++)
            if (s->lights[i].set) {
                dc_set_light(d, (DWORD)i, s->lights[i].l);
                dc_light_enable(d, (DWORD)i, s->lights[i].on);
            }
    }
    if (m->streams)
        for (DWORD i = 0; i < DC_STREAMS; i++) {
            dc_set_stream(d, i, s->vb[i], s->soffset[i], s->stride[i]);
            target(d)->sfreq[i] = s->sfreq[i];
        }
    if (m->indices)
        dc_set_indices(d, s->ib, s->base_vertex);
    if (m->fvf && (s->fvf || !m->decl))
        dc_set_fvf(d, s->fvf);
    if (m->decl && (s->decl || !s->fvf))
        dc_set_decl(d, s->decl);
    if (m->vs)
        dc_set_vs(d, s->vs);
    if (m->vsc_f)
        dc_set_vsc(d, 0, 0, s->vsc.f, VS_CONSTS);
    if (m->vsc_ib) {
        dc_set_vsc(d, 1, 0, s->vsc.i, 16);
        dc_set_vsc(d, 2, 0, s->vsc.b, 16);
    }
    if (m->scissor)
        memcpy(target(d)->scissor, s->scissor, sizeof s->scissor);
    if (m->palette)
        target(d)->palette = s->palette;
}

void dc_block_free(struct dc_dev *d, struct dc_block *b)
{
    if (!b)
        return;
    state_release(d, &b->s);
    mem_free(b);
}

HRESULT dc_begin_block(struct dc_dev *d)
{
    if (d->recording)
        return DC_INVALIDCALL;
    d->recording = dc_block_new(d, 0);
    return d->recording ? DC_OK : DC_OUTOFMEMORY;
}

struct dc_block *dc_end_block(struct dc_dev *d)
{
    struct dc_block *b = d->recording;
    d->recording = NULL;
    return b;
}

/* ---------------------------------------------------------------- drawing */

DWORD dc_prim_vertices(DWORD pt, DWORD n)
{
    switch (pt) {
    case 1: return n;                   /* points */
    case 2: return n * 2;               /* line list */
    case 3: return n ? n + 1 : 0;       /* line strip */
    case 4: return n * 3;               /* triangle list */
    case 5: case 6: return n ? n + 2 : 0;
    }
    return 0;
}

static int grow(void **p, DWORD *max, DWORD n, DWORD size)
{
    if (n <= *max)
        return 1;
    DWORD m = n + n / 2 + 64;
    void *q = mem_alloc_raw(m * size);
    if (!q)
        return 0;
    mem_free(*p);
    *p = q;
    *max = m;
    return 1;
}

/* where the vertex data of each stream is */
struct src {
    const BYTE *base[DC_STREAMS];
    DWORD stride[DC_STREAMS], size[DC_STREAMS];
};

static const struct dc_decl *cur_decl(struct dc_dev *d)
{
    if (d->st.vs && d->st.vs->decl)
        return d->st.vs->decl;          /* D3D8: the shader's own declaration */
    if (d->st.decl)
        return d->st.decl;
    return d->st.fvf ? &d->fvf_decl : NULL;
}

static int gather(struct dc_dev *d, const struct dc_decl *dl, struct src *s, const void *up, DWORD up_stride,
                  DWORD first, DWORD n)
{
    memset(s, 0, sizeof *s);
    for (int i = 0; i < dl->n; i++) {
        const struct dc_elem *e = &dl->e[i];
        int k = e->stream;
        if (k >= DC_STREAMS)
            return 0;
        if (!s->base[k]) {
            if (up) {
                if (k)
                    return 0;
                s->base[0] = up;
                s->stride[0] = up_stride;
                continue;
            }
            if (!d->st.vb[k])
                return 0;
            struct dc_res *r = d->ops->res_of(d->st.vb[k]);
            if (!r || !r->mem)
                return 0;
            s->base[k] = r->mem + d->st.soffset[k];
            s->stride[k] = d->st.stride[k];
            s->size[k] = r->size > d->st.soffset[k] ? r->size - d->st.soffset[k] : 0;
        }
        /* the last vertex must be inside the buffer */
        if (!up && n && (first + n - 1) * s->stride[k] + e->offset + (DWORD)decl_size(e->type) > s->size[k])
            return 0;
    }
    return 1;
}

/* the declaration's vertices in its fixed function FVF, packed */
static const BYTE *convert(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD first, DWORD n,
                           DWORD *stride)
{
    DWORD fvf = dl->fvf_mask;
    DWORD sz = fvf_stride(fvf);
    *stride = sz;
    if (!grow((void **)&d->conv, &d->conv_max, n * sz, 1))
        return NULL;
    struct dc_decl t;
    t.ref = 0;
    decl_from_fvf(&t, fvf);
    for (DWORD v = 0; v < n; v++) {
        BYTE *o = d->conv + v * sz;
        memset(o, 0, sz);
        for (int j = 0; j < t.n; j++) {
            const struct dc_elem *te = &t.e[j];
            const struct dc_elem *se = NULL;
            for (int i = 0; i < dl->n; i++)
                if (dl->e[i].usage == te->usage && dl->e[i].index == te->index) {
                    se = &dl->e[i];
                    break;
                }
            if (!se)
                continue;
            float f[4];
            decl_read(se, s->base[se->stream] + (first + v) * s->stride[se->stream] + se->offset, f);
            BYTE *p = o + te->offset;
            if (te->type == DT_D3DCOLOR) {
                if (se->type == DT_D3DCOLOR) {
                    memcpy(p, s->base[se->stream] + (first + v) * s->stride[se->stream] + se->offset, 4);
                } else {
                    DWORD c = 0;
                    for (int k = 0; k < 4; k++) {
                        float x = f[k] < 0 ? 0 : f[k] > 1 ? 1 : f[k];
                        DWORD b = (DWORD)(x * 255.0f + 0.5f);
                        c |= b << (k == 3 ? 24 : 16 - 8 * k);
                    }
                    memcpy(p, &c, 4);
                }
            } else if (te->type == DT_UBYTE4) {
                for (int k = 0; k < 4; k++)
                    p[k] = (BYTE)(int)f[k];
            } else {
                memcpy(p, f, (unsigned)decl_size(te->type));
            }
        }
    }
    return d->conv;
}

/* 16-bit indices relative to the first vertex of the range */
static const WORD *rebase(struct dc_dev *d, const void *idx, int idx32, DWORD ni, DWORD minv, DWORD nv)
{
    if (!grow((void **)&d->idx, &d->idx_max, ni + 1, 2))
        return NULL;
    for (DWORD i = 0; i < ni; i++) {
        DWORD v = idx32 ? ((const DWORD *)idx)[i] : ((const WORD *)idx)[i];
        v -= minv;
        d->idx[i] = (WORD)(v < nv ? v : 0);
    }
    return d->idx;
}

/* fixed function: everything goes to the DX7 device */
static HRESULT draw_fixed(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD pt, DWORD first,
                          DWORD nv, const WORD *idx, DWORD ni)
{
    const BYTE *v;
    DWORD stride, fvf;
    if (dl->fvf) {
        v = s->base[0] + first * s->stride[0];
        stride = s->stride[0];
        fvf = dl->fvf;
    } else {
        fvf = dl->fvf_mask;
        if (!(fvf & 0x400E))
            return DC_INVALIDCALL;      /* no position */
        v = convert(d, dl, s, first, nv, &stride);
        if (!v)
            return DC_OUTOFMEMORY;
    }
    return be_draw(d->be, pt, fvf & ~(DWORD)0x4000, v, stride, nv, idx, ni);
}

/* ------------------------------------------------------- the shader path */

#define TLV_MAX 65535

struct tl_out {
    DWORD fvf, stride;
    int ntex;
    float vx, vy, vw, vh, vz0, vz1;
    int fog;                    /* oFog written */
    DWORD planes;               /* user clip planes enabled */
};

struct cvert {                  /* a vertex being clipped: clip space and attributes */
    float o[VS_OUTS][4];
};

static inline DWORD to_color(const float *c)
{
    DWORD r = 0;
    for (int k = 0; k < 4; k++) {
        float x = c[k] < 0 ? 0 : c[k] > 1 ? 1 : c[k];
        DWORD b = (DWORD)(x * 255.0f + 0.5f);
        r |= b << (k == 3 ? 24 : 16 - 8 * k);
    }
    return r;
}

static void project(const struct tl_out *t, const float (*o)[4], BYTE *out)
{
    float *f = (float *)out;
    float w = o[O_POS][3];
    float rhw = w != 0 ? 1.0f / w : 1.0f;
    f[0] = t->vx + (1.0f + o[O_POS][0] * rhw) * t->vw;
    f[1] = t->vy + (1.0f - o[O_POS][1] * rhw) * t->vh;
    f[2] = t->vz0 + o[O_POS][2] * rhw * t->vz1;
    f[3] = rhw;
    DWORD *c = (DWORD *)(f + 4);
    c[0] = to_color(o[O_D0]);
    float fog[4] = { o[O_D1][0], o[O_D1][1], o[O_D1][2], t->fog ? o[O_FOG][0] : 1.0f };
    c[1] = to_color(fog);
    float *tc = f + 6;
    for (int i = 0; i < t->ntex; i++) {
        tc[0] = o[O_T0 + i][0];
        tc[1] = o[O_T0 + i][1];
        tc += 2;
    }
}

static DWORD clip_code(const float *p, DWORD planes, const float (*clip)[4])
{
    DWORD c = 0;
    float w = p[3];
    if (p[0] < -w) c |= 1;
    if (p[0] > w) c |= 2;
    if (p[1] < -w) c |= 4;
    if (p[1] > w) c |= 8;
    if (p[2] < 0) c |= 16;
    if (p[2] > w) c |= 32;
    for (int i = 0; planes; i++, planes >>= 1)
        if ((planes & 1) && clip[i][0] * p[0] + clip[i][1] * p[1] + clip[i][2] * p[2] + clip[i][3] * w < 0)
            c |= 64u << i;
    return c;
}

static float plane_dist(int k, const float *p, const float (*clip)[4])
{
    switch (k) {
    case 0: return p[0] + p[3];
    case 1: return p[3] - p[0];
    case 2: return p[1] + p[3];
    case 3: return p[3] - p[1];
    case 4: return p[2];
    case 5: return p[3] - p[2];
    }
    const float *c = clip[k - 6];
    return c[0] * p[0] + c[1] * p[1] + c[2] * p[2] + c[3] * p[3];
}

static void lerp_vert(struct cvert *o, const struct cvert *a, const struct cvert *b, float t, int nout)
{
    for (int r = 0; r < nout; r++)
        for (int k = 0; k < 4; k++)
            o->o[r][k] = a->o[r][k] + (b->o[r][k] - a->o[r][k]) * t;
}

/* clip a polygon (n <= 3 + planes) against the planes in codes; returns
 * the vertex count left in out */
static int clip_poly(struct cvert *in, int n, DWORD codes, struct cvert *out, const float (*clip)[4], int nout)
{
    struct cvert buf[2][24];
    struct cvert *cur = in, *nxt;
    int which = 0;
    for (int k = 0; k < 12 && n; k++) {
        if (!(codes & (1u << k)))
            continue;
        nxt = buf[which];
        which ^= 1;
        int m = 0;
        for (int i = 0; i < n && m < 22; i++) {
            const struct cvert *a = &cur[i], *b = &cur[(i + 1) % n];
            float da = plane_dist(k, a->o[O_POS], clip), db = plane_dist(k, b->o[O_POS], clip);
            if (da >= 0)
                nxt[m++] = *a;
            if ((da >= 0) != (db >= 0))
                lerp_vert(&nxt[m++], a, b, da / (da - db), nout);
        }
        cur = nxt;
        n = m;
    }
    for (int i = 0; i < n; i++)
        out[i] = cur[i];
    return n;
}

struct vbatch {
    struct dc_dev *d;
    struct tl_out t;
    DWORD *remap;               /* vertex -> tl index + 1 */
    DWORD *codes;
    DWORD ntl, nidx, n;
    DWORD pt;                   /* what we draw: 1 points, 2 lines, 4 triangles */
    int nout;
    HRESULT hr;
};

static void flush(struct vbatch *b)
{
    if (b->nidx) {
        HRESULT hr = be_draw(b->d->be, b->pt, b->t.fvf, b->d->tl, b->t.stride, b->ntl, b->d->idx, b->nidx);
        if (FAILED(hr))
            b->hr = hr;
    }
    b->ntl = b->nidx = 0;
    memset(b->remap, 0, b->n * sizeof(DWORD));
}

static int room(struct vbatch *b, DWORD verts, DWORD idx)
{
    if (b->ntl + verts > TLV_MAX)
        flush(b);
    if (!grow((void **)&b->d->tl, &b->d->tl_max, (b->ntl + verts) * b->t.stride, 1) ||
        !grow((void **)&b->d->idx, &b->d->idx_max, b->nidx + idx, 2)) {
        b->hr = DC_OUTOFMEMORY;
        return 0;
    }
    return 1;
}

static DWORD tl_of(struct vbatch *b, DWORD v)
{
    if (!b->remap[v]) {
        project(&b->t, b->d->vout[v], b->d->tl + b->ntl * b->t.stride);
        b->remap[v] = ++b->ntl;
    }
    return b->remap[v] - 1;
}

static void emit_prim(struct vbatch *b, const DWORD *v, int nv)
{
    DWORD c_and = ~0u, c_or = 0;
    for (int i = 0; i < nv; i++) {
        c_and &= b->codes[v[i]];
        c_or |= b->codes[v[i]];
    }
    if (c_and)
        return;                         /* all outside one plane */
    if (!c_or) {
        if (!room(b, (DWORD)nv, (DWORD)nv))
            return;
        DWORD t[3];
        for (int i = 0; i < nv; i++)
            t[i] = tl_of(b, v[i]);
        for (int i = 0; i < nv; i++)
            b->d->idx[b->nidx++] = (WORD)t[i];
        return;
    }
    if (nv == 1)
        return;
    struct cvert in[3], out[24];
    for (int i = 0; i < nv; i++)
        memcpy(in[i].o, b->d->vout[v[i]], sizeof in[i].o);
    int n = clip_poly(in, nv, c_or, out, (const float (*)[4])b->d->st.clip, b->nout);
    if (n < nv)
        return;
    DWORD np = nv == 2 ? 1 : (DWORD)(n - 2);
    if (!room(b, (DWORD)n, np * (DWORD)nv))
        return;
    DWORD first = b->ntl;
    for (int i = 0; i < n; i++)
        project(&b->t, (const float (*)[4])out[i].o, b->d->tl + (b->ntl++) * b->t.stride);
    if (nv == 2) {
        b->d->idx[b->nidx++] = (WORD)first;
        b->d->idx[b->nidx++] = (WORD)(first + (DWORD)n - 1);
    } else {
        for (int i = 1; i + 1 < n; i++) {
            b->d->idx[b->nidx++] = (WORD)first;
            b->d->idx[b->nidx++] = (WORD)(first + (DWORD)i);
            b->d->idx[b->nidx++] = (WORD)(first + (DWORD)i + 1);
        }
    }
}

/* the inputs of the shader: element -> register */
static int input_map(const struct dc_vs *vs, const struct dc_decl *dl, BYTE *reg)
{
    for (int i = 0; i < dl->n; i++) {
        reg[i] = 0xFF;
        if (vs->decl) {                 /* D3D8: the declaration names the registers */
            reg[i] = dl->e[i].reg;
            continue;
        }
        for (int r = 0; r < VS_INPUTS; r++)
            if (vs->in_usage[r] == dl->e[i].usage && vs->in_index[r] == dl->e[i].index) {
                reg[i] = (BYTE)r;
                break;
            }
    }
    return 1;
}

static HRESULT run_shader(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD first, DWORD n)
{
    struct dc_vs *vs = d->st.vs;
    if (!grow((void **)&d->vout, &d->vout_max, n, sizeof *d->vout))
        return DC_OUTOFMEMORY;
    struct vs_regs *R = mem_alloc_raw(sizeof *R);
    if (!R)
        return DC_OUTOFMEMORY;
    BYTE reg[DECL_MAX];
    input_map(vs, dl, reg);
    vs_prepare(vs, &d->st.vsc, R);
    if (vs->decl)                       /* D3D8: constants the declaration loads */
        for (int i = 0; i < vs->decl->nconst; i++)
            memcpy(R->r[R_CONST + vs->decl->const_base + i], vs->decl->defconst[i], 16);
    memset(R->r[R_IN], 0, sizeof(float) * 4 * VS_INPUTS);
    for (DWORD v = 0; v < n; v++) {
        for (int i = 0; i < dl->n; i++)
            if (reg[i] < VS_INPUTS) {
                const struct dc_elem *e = &dl->e[i];
                decl_read(e, s->base[e->stream] + (first + v) * s->stride[e->stream] + e->offset, R->r[R_IN + reg[i]]);
            }
        vs_exec(vs, R);
        memcpy(d->vout[v], R->r[R_OUT], sizeof d->vout[v]);
    }
    mem_free(R);
    return DC_OK;
}

static void tl_setup(struct dc_dev *d, struct tl_out *t)
{
    const DWORD *vp = d->st.viewport;
    t->vw = (float)vp[2] * 0.5f;
    t->vh = (float)vp[3] * 0.5f;
    t->vx = (float)vp[0];
    t->vy = (float)vp[1];
    t->vz0 = as_f(vp[4]);
    t->vz1 = as_f(vp[5]) - t->vz0;
    DWORD w = d->st.vs->out_written;
    t->ntex = 0;
    for (int i = 0; i < 8; i++)
        if (w & (1u << (O_T0 + i)))
            t->ntex = i + 1;
    t->fog = (w & (1u << O_FOG)) != 0;
    t->fvf = 0x004 | 0x040 | 0x080 | ((DWORD)t->ntex << 8);
    t->stride = 24 + 8 * (DWORD)t->ntex;
    t->planes = d->st.rs[RS_CLIPPLANEENABLE] & 0x3F;
}

static HRESULT draw_shader(struct dc_dev *d, const struct dc_decl *dl, const struct src *s, DWORD pt, DWORD first,
                           DWORD nv, const WORD *idx, DWORD ni)
{
    HRESULT hr = run_shader(d, dl, s, first, nv);
    if (FAILED(hr))
        return hr;
    struct vbatch b;
    memset(&b, 0, sizeof b);
    b.d = d;
    tl_setup(d, &b.t);
    b.n = nv;
    b.nout = O_T0 + b.t.ntex;
    b.remap = mem_alloc(nv * sizeof(DWORD) * 2 + 4);
    if (!b.remap)
        return DC_OUTOFMEMORY;
    b.codes = b.remap + nv;
    int clipping = d->st.rs[RS_CLIPPING] != 0;
    for (DWORD v = 0; v < nv; v++)
        b.codes[v] = clipping ? clip_code(d->vout[v][O_POS], b.t.planes, (const float (*)[4])d->st.clip) : 0;
    DWORD count = idx ? ni : nv;
    DWORD vv[3];
#define V(i) (idx ? idx[i] : (DWORD)(i))
    switch (pt) {
    case 1:
        b.pt = 1;
        for (DWORD i = 0; i < count; i++) { vv[0] = V(i); emit_prim(&b, vv, 1); }
        break;
    case 2: case 3:
        b.pt = 2;
        for (DWORD i = 0; i + 1 < count; i += pt == 2 ? 2 : 1) { vv[0] = V(i); vv[1] = V(i + 1); emit_prim(&b, vv, 2); }
        break;
    case 4:
        b.pt = 4;
        for (DWORD i = 0; i + 2 < count; i += 3) { vv[0] = V(i); vv[1] = V(i + 1); vv[2] = V(i + 2); emit_prim(&b, vv, 3); }
        break;
    case 5:
        b.pt = 4;
        for (DWORD i = 0; i + 2 < count; i++) {
            vv[0] = V(i + (i & 1)); vv[1] = V(i + 1 - (i & 1)); vv[2] = V(i + 2);
            emit_prim(&b, vv, 3);
        }
        break;
    case 6:
        b.pt = 4;
        for (DWORD i = 1; i + 1 < count; i++) { vv[0] = V(0); vv[1] = V(i); vv[2] = V(i + 1); emit_prim(&b, vv, 3); }
        break;
    }
#undef V
    flush(&b);
    mem_free(b.remap);
    return b.hr;
}

static HRESULT draw_range(struct dc_dev *d, DWORD pt, DWORD first, DWORD nv, const WORD *idx, DWORD ni,
                          const void *up, DWORD up_stride)
{
    const struct dc_decl *dl = cur_decl(d);
    if (!dl || !dl->n)
        return DC_INVALIDCALL;
    struct src s;
    if (!gather(d, dl, &s, up, up_stride, first, nv))
        return DC_INVALIDCALL;
    if (d->st.vs)
        return draw_shader(d, dl, &s, pt, first, nv, idx, ni);
    return draw_fixed(d, dl, &s, pt, first, nv, idx, ni);
}

/* non-indexed draws of more than 65535 vertices go in pieces */
static HRESULT draw_plain(struct dc_dev *d, DWORD pt, DWORD start, DWORD count, const void *up, DWORD up_stride)
{
    if (pt < 1 || pt > 6 || !count)
        return pt < 1 || pt > 6 ? DC_INVALIDCALL : DC_OK;
    DWORD nv = dc_prim_vertices(pt, count);
    if (nv <= 65535 || pt == 6)
        return nv > 65535 ? DC_INVALIDCALL : draw_range(d, pt, start, nv, NULL, 0, up, up_stride);
    /* lists in whole primitives, strips with overlap (an even number, to keep the winding) */
    DWORD per = pt == 1 ? 1 : pt == 2 ? 2 : pt == 4 ? 3 : 1;
    DWORD chunk = pt == 3 ? 60000 : pt == 5 ? 60000 : (60000 / per) * per;
    DWORD overlap = pt == 3 ? 1 : pt == 5 ? 2 : 0;
    DWORD pos = 0;
    HRESULT hr = DC_OK;
    while (pos + overlap < nv && SUCCEEDED(hr)) {
        DWORD n = nv - pos < chunk ? nv - pos : chunk;
        hr = draw_range(d, pt, start + pos, n, NULL, 0, up, up_stride);
        pos += n - overlap;
    }
    return hr;
}

static HRESULT check_scene(struct dc_dev *d)
{
    return d->in_scene ? DC_OK : DC_INVALIDCALL;
}

HRESULT dc_draw(struct dc_dev *d, DWORD pt, DWORD start, DWORD count)
{
    if (FAILED(check_scene(d)))
        return DC_INVALIDCALL;
    return draw_plain(d, pt, start, count, NULL, 0);
}

HRESULT dc_draw_up(struct dc_dev *d, DWORD pt, DWORD count, const void *v, DWORD stride)
{
    if (FAILED(check_scene(d)) || !v || !stride)
        return DC_INVALIDCALL;
    return draw_plain(d, pt, 0, count, v, stride);
}

static HRESULT draw_idx(struct dc_dev *d, DWORD pt, int base, DWORD minv, DWORD nv, DWORD count, const void *idx,
                        int idx32, const void *up, DWORD up_stride)
{
    if (pt < 1 || pt > 6)
        return DC_INVALIDCALL;
    if (!count || !nv)
        return DC_OK;
    if (nv > 65535)
        return DC_INVALIDCALL;
    DWORD ni = dc_prim_vertices(pt, count);
    const WORD *ix = rebase(d, idx, idx32, ni, minv, nv);
    if (!ix)
        return DC_OUTOFMEMORY;
    long first = (long)base + (long)minv;
    if (first < 0)
        return DC_INVALIDCALL;
    return draw_range(d, pt, (DWORD)first, nv, ix, ni, up, up_stride);
}

HRESULT dc_draw_indexed(struct dc_dev *d, DWORD pt, int base, DWORD minv, DWORD nv, DWORD start, DWORD count)
{
    if (FAILED(check_scene(d)) || !d->st.ib)
        return DC_INVALIDCALL;
    struct dc_res *r = d->ops->res_of(d->st.ib);
    if (!r || !r->mem)
        return DC_INVALIDCALL;
    int idx32 = r->fmt == FMT_INDEX32;
    DWORD isz = idx32 ? 4 : 2;
    if ((start + dc_prim_vertices(pt, count)) * isz > r->size)
        return DC_INVALIDCALL;
    return draw_idx(d, pt, base, minv, nv, count, r->mem + start * isz, idx32, NULL, 0);
}

HRESULT dc_draw_indexed_up(struct dc_dev *d, DWORD pt, DWORD minv, DWORD nv, DWORD count, const void *idx,
                           int idx32, const void *v, DWORD stride)
{
    if (FAILED(check_scene(d)) || !idx || !v || !stride)
        return DC_INVALIDCALL;
    return draw_idx(d, pt, 0, minv, nv, count, idx, idx32, v, stride);
}

/* ProcessVertices: through the shader (projected, not clipped) or the DX7
 * pipeline, into a vertex buffer with XYZRHW vertices */
HRESULT dc_process(struct dc_dev *d, DWORD src_start, DWORD dst_index, DWORD n, struct dc_res *dst, DWORD dst_fvf)
{
    const struct dc_decl *dl = cur_decl(d);
    if (!dl || !dst || !dst->mem || !n)
        return n ? DC_INVALIDCALL : DC_OK;
    if (!dst_fvf)
        dst_fvf = dst->fvf;
    DWORD ds = fvf_stride(dst_fvf);
    if ((dst_fvf & 0x400E) != 0x004 || !ds || (dst_index + n) * ds > dst->size || n > 65535)
        return DC_INVALIDCALL;
    struct src s;
    if (!gather(d, dl, &s, NULL, 0, src_start, n))
        return DC_INVALIDCALL;
    BYTE *out = dst->mem + dst_index * ds;
    if (!d->st.vs) {
        const BYTE *v;
        DWORD stride;
        if (dl->fvf) {
            v = s.base[0] + src_start * s.stride[0];
            stride = s.stride[0];
        } else {
            v = convert(d, dl, &s, src_start, n, &stride);
            if (!v)
                return DC_OUTOFMEMORY;
        }
        return be_process(d->be, dl->fvf ? dl->fvf : dl->fvf_mask, v, stride, n, dst_fvf, out, ds,
                          d->st.rs[RS_LIGHTING] != 0);
    }
    HRESULT hr = run_shader(d, dl, &s, src_start, n);
    if (FAILED(hr))
        return hr;
    struct tl_out t;
    tl_setup(d, &t);
    struct dc_decl od;
    od.ref = 0;
    decl_from_fvf(&od, dst_fvf);
    BYTE tmp[24 + 64];
    for (DWORD v = 0; v < n; v++) {
        t.ntex = 8;
        project(&t, d->vout[v], tmp);
        BYTE *o = out + v * ds;
        memcpy(o, tmp, 16);
        for (int i = 1; i < od.n; i++) {
            const struct dc_elem *e = &od.e[i];
            if (e->usage == DU_COLOR)
                memcpy(o + e->offset, tmp + 16 + 4 * e->index, 4);
            else if (e->usage == DU_TEXCOORD)
                memcpy(o + e->offset, d->vout[v][O_T0 + e->index], (unsigned)decl_size(e->type));
            else if (e->usage == DU_PSIZE)
                memcpy(o + e->offset, &d->vout[v][O_PTS][0], 4);
        }
    }
    return DC_OK;
}
