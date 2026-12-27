/* D3D8/D3D9 core: the device's state in D3D9 numbering, as the program sets it.
 * Nothing goes to the back end here: a setter notes what changed, and sync.c
 * sends it before the next call that needs it.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but programs call these all the time */
#include "core.h"

float *transform_ptr(struct dc_state *s, DWORD w)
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

static void set_identity(float *m)
{
    memset(m, 0, 64);
    m[0] = m[5] = m[10] = m[15] = 1;
}

float (*all_worlds(struct dc_state *s))[16]
{
    if (!s->worlds && (s->worlds = mem_alloc(256 * sizeof *s->worlds)) != NULL)
        for (int i = 0; i < 256; i++)
            set_identity(s->worlds[i]);
    return s->worlds;
}

void dc_record_rs(struct dc_dev *d, DWORD s, DWORD v)
{
    d->recording->s.rs[s] = v;
    d->recording->m.rs[s / 32] |= 1u << (s % 32);
}

void dc_record_tss(struct dc_dev *d, DWORD st, DWORD t, DWORD v)
{
    d->recording->s.tss[st][t] = v;
    d->recording->m.tss[st] |= TSS_BIT(t);
}

void dc_record_samp(struct dc_dev *d, DWORD st, DWORD t, DWORD v)
{
    d->recording->s.samp[st][t] = v;
    d->recording->m.samp[st] |= 1u << t;
}

/* the state was set, with bits in one of the masks of the changes */
static inline void changed(struct dc_dev *d, DWORD what, DWORD *mask, DWORD bits)
{
    if (mask)
        *mask |= bits;
    d->changes.what |= what;
}

/* D3DTS_WORLDMATRIX(4) and on: programs may set them, and get them back */
static __attribute__((noinline)) void set_far_world(struct dc_dev *d, DWORD i, const float *m)
{
    float (*w)[16] = i < 256 ? all_worlds(target(d)) : NULL;
    if (!w)
        return;
    memcpy(w[i], m, 64);
    if (d->recording)
        d->recording->m.worlds[i / 32] |= 1u << (i % 32);
}

void dc_set_transform(struct dc_dev *d, DWORD w, const float *m)
{
    if (w >= DCT_WORLDS) {
        set_far_world(d, w - DCT_WORLDS, m);
        return;
    }
    float *p = transform_ptr(target(d), w);
    if (!p)
        return;
    memcpy(p, m, 64);
    if (d->recording) {
        d->recording->m.transform |= 1u << w;
        return;
    }
    changed(d, CH_TRANSFORM, &d->changes.transform, 1u << w);
}

const float *dc_get_transform(struct dc_dev *d, DWORD w)
{
    static const float identity[16] = { [0] = 1, [5] = 1, [10] = 1, [15] = 1 };
    if (w >= DCT_WORLDS)
        return d->st.worlds && w < DCT_WORLDS + 256 ? d->st.worlds[w - DCT_WORLDS] : identity;
    return transform_ptr(&d->st, w);
}

void dc_set_vs_handle(struct dc_dev *d, DWORD h)
{
    target(d)->vs_handle = h;
    if (d->recording)
        d->recording->m.vs_handle = 1;
}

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

/* of the layout of D3DLIGHT7, in floats */
#define LIGHT_DIRECTION_Z 18
#define LIGHT_RANGE 19
#define LIGHT_RANGE_MAX 1.8446743e19f       /* the square root of the largest float (SDK) */

HRESULT dc_set_light(struct dc_dev *d, DWORD i, const float *l)
{
    DWORD type;
    memcpy(&type, l, 4);
    if (type < 1 || type > 3 || (!d->recording && type != 3 && !(l[LIGHT_RANGE] >= 0 && l[LIGHT_RANGE] <= LIGHT_RANGE_MAX)))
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
    s->changed = 1;
    changed(d, CH_LIGHTS, NULL, 0);
    return DC_OK;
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
        s->l[LIGHT_DIRECTION_Z] = 1;
        s->set = 1;
    }
    s->on = on != 0;
    if (d->recording) {
        d->recording->m.lights = 1;
        return DC_OK;
    }
    s->changed = 1;
    changed(d, CH_LIGHTS, NULL, 0);
    return DC_OK;
}

HRESULT dc_get_light_enable(struct dc_dev *d, DWORD i, BOOL *on)
{
    struct dc_light *s = light_slot(&d->st, i, 0);
    if (!s || !s->set)
        return DC_INVALIDCALL;
    *on = s->on ? 128 : 0;              /* as Direct3D 8 and 9 on Windows return */
    return DC_OK;
}

void dc_set_material(struct dc_dev *d, const float *m)
{
    memcpy(target(d)->material, m, sizeof d->st.material);
    if (d->recording) {
        d->recording->m.material = 1;
        return;
    }
    changed(d, CH_MATERIAL, NULL, 0);
}

HRESULT dc_set_viewport(struct dc_dev *d, const DWORD *vp)
{
    memcpy(target(d)->viewport, vp, sizeof d->st.viewport);
    if (d->recording) {
        d->recording->m.viewport = 1;
        return DC_OK;
    }
    changed(d, CH_VIEWPORT, NULL, 0);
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
    changed(d, CH_CLIP, &d->changes.clip, 1u << i);
}

void hold(struct dc_dev *d, void **slot, void *obj)
{
    if (*slot == obj)
        return;
    if (obj)
        d->ops->addref(obj);
    if (*slot)
        d->ops->release(*slot);
    *slot = obj;
}

HRESULT dc_set_texture(struct dc_dev *d, DWORD st, void *tex)
{
    if (st >= DC_STAGES)
        return d->ver == 9 ? DC_OK : DC_INVALIDCALL;
    if (d->recording) {
        hold(d, &d->recording->s.tex[st], tex);
        d->recording->m.tex |= 1u << st;
    } else if (d->st.tex[st] != tex) {
        hold(d, &d->st.tex[st], tex);
        changed(d, CH_TEX, &d->changes.tex, 1u << st);
    }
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
        d->recording->m.streams |= 1u << n;
}

/* what SetStreamSource without a buffer leaves in Direct3D 8 */
DWORD dc_stream_stride(struct dc_dev *d, DWORD n) { return target(d)->stride[n]; }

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
    target(d)->fvf = fvf;
    if (d->recording)
        d->recording->m.fvf = 1;
}

/* what a declaration and a shader slot of a state holds */
void set_decl(struct dc_decl **slot, struct dc_decl *x)
{
    if (*slot == x)
        return;
    if (x)
        x->ref++;
    dc_decl_unref(*slot);
    *slot = x;
}

void set_vs(struct dc_vs **slot, struct dc_vs *v)
{
    if (*slot == v)
        return;
    if (v)
        v->ref++;
    dc_vs_unref(*slot);
    *slot = v;
}

void dc_decl_unref(struct dc_decl *x)
{
    if (x && --x->ref <= 0) {
        mem_free(x->obj);
        mem_free(x);
    }
}

void dc_vs_unref(struct dc_vs *v)
{
    if (v && --v->ref <= 0) {
        vs_free(v);
        dc_decl_unref(v->decl);
        mem_free(v->obj);
        mem_free(v);
    }
}

void dc_set_scissor(struct dc_dev *d, const DWORD *r)
{
    memcpy(target(d)->scissor, r, sizeof d->st.scissor);
    if (d->recording)
        d->recording->m.scissor = 1;
}

void dc_set_decl(struct dc_dev *d, struct dc_decl *decl)
{
    set_decl(&target(d)->decl, decl);
    if (d->recording)
        d->recording->m.decl = 1;
}

void dc_set_vs(struct dc_dev *d, struct dc_vs *vs)
{
    set_vs(&target(d)->vs, vs);
    if (d->recording)
        d->recording->m.vs = 1;
}

/* registers reg.. of a kind of constant in c (0 float, 1 int, 2 bool), NULL
 * if there are not so many; size gets their bytes */
static void *vs_constants(struct vs_consts *c, int kind, DWORD reg, DWORD count, DWORD *size)
{
    DWORD max = kind ? 16 : VS_CONSTS;
    if (reg >= max || count > max - reg)
        return NULL;
    *size = count * (kind == 2 ? 4 : 16);
    return kind == 0 ? (void *)c->f[reg] : kind == 1 ? (void *)c->i[reg] : (void *)&c->b[reg];
}

HRESULT dc_set_vsc(struct dc_dev *d, int kind, DWORD reg, const void *v, DWORD count)
{
    DWORD size;
    void *p = vs_constants(&target(d)->vsc, kind, reg, count, &size);
    if (!p)
        return DC_INVALIDCALL;
    memcpy(p, v, size);
    if (d->recording) {
        struct dc_mask *m = &d->recording->m;
        DWORD *bits = kind == 0 ? m->vsc_f : kind == 1 ? &m->vsc_i : &m->vsc_b;
        for (DWORD i = reg; i < reg + count; i++)
            bits[i / 32] |= 1u << (i % 32);
        m->vsc = 1;
    }
    return DC_OK;
}

HRESULT dc_get_vsc(struct dc_dev *d, int kind, DWORD reg, void *v, DWORD count)
{
    DWORD size;
    const void *p = vs_constants(&d->st.vsc, kind, reg, count, &size);
    if (!p)
        return DC_INVALIDCALL;
    memcpy(v, p, size);
    return DC_OK;
}

void state_release(struct dc_dev *d, struct dc_state *s)
{
    for (int i = 0; i < DC_STAGES; i++)
        hold(d, &s->tex[i], NULL);
    for (int i = 0; i < DC_STREAMS; i++)
        hold(d, &s->vb[i], NULL);
    hold(d, &s->ib, NULL);
    set_decl(&s->decl, NULL);
    set_vs(&s->vs, NULL);
    mem_free(s->lights);
    s->lights = NULL;
    s->nlights = 0;
    mem_free(s->worlds);
    s->worlds = NULL;
}

void dc_release_all(struct dc_dev *d)
{
    state_release(d, &d->st);
    memset(d->sent.tex, 0, sizeof d->sent.tex);
}

/* ------------------------------------------------------------- defaults */

/* after CreateDevice and Reset */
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
        r[RS_ADAPTIVETESS_Z] = F1;
        r[RS_CCW_STENCILFAIL] = r[RS_CCW_STENCILZFAIL] = r[RS_CCW_STENCILPASS] = 1;
        r[RS_CCW_STENCILFUNC] = 8;
        r[RS_COLORWRITEENABLE1] = r[RS_COLORWRITEENABLE2] = r[RS_COLORWRITEENABLE3] = 15;
        r[RS_BLENDFACTOR] = 0xFFFFFFFF;
        r[RS_SRCBLENDALPHA] = 2;
        r[RS_DESTBLENDALPHA] = 1;
        r[RS_BLENDOPALPHA] = 1;
    }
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
        DWORD *s = d->st.samp[st];
        memset(s, 0, sizeof d->st.samp[st]);
        s[SS_ADDRESSU] = s[SS_ADDRESSV] = s[SS_ADDRESSW] = 1;
        s[SS_MAGFILTER] = s[SS_MINFILTER] = 1;
        s[SS_MAXANISOTROPY] = 1;
        hold(d, &d->st.tex[st], NULL);
    }
    for (DWORD w = 0; w < 16; w++) {
        float *m = transform_ptr(&d->st, w);
        if (m)
            set_identity(m);
    }
    mem_free(d->st.worlds);
    d->st.worlds = NULL;
    memset(d->st.material, 0, sizeof d->st.material);
    memset(d->st.clip, 0, sizeof d->st.clip);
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
    d->st.vs_handle = 0;
    set_decl(&d->st.decl, NULL);
    set_vs(&d->st.vs, NULL);
    memset(&d->st.vsc, 0, sizeof d->st.vsc);
    /* all of it goes to the back end, whose device is new too */
    d->sent.none = 1;
    memset(&d->changes, 0xFF, sizeof d->changes);
}

