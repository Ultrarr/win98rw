/* D3D8/D3D9 core: state blocks.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "core.h"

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

/* what D3DSBT_PIXELSTATE and D3DSBT_VERTEXSTATE hold is in the SDK */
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

/* the numbers of the bits of a mask, one after the other */
#define EACH_BIT(i, mask) (DWORD m_ = (mask), i; m_ && (i = (DWORD)__builtin_ctz(m_), 1); m_ &= m_ - 1)
#define SAMP_BITS ((1u << DC_SAMP) - 2)

static DWORD tss_of_bit(DWORD bit) { return bit ? bit : 32; }       /* TSS_BIT */

void dc_block_capture(struct dc_dev *d, struct dc_block *b)
{
    const struct dc_state *s = &d->st;
    struct dc_state *o = &b->s;
    const struct dc_mask *m = &b->m;
    for (DWORD w = 0; w < DC_RS / 32; w++)
        for EACH_BIT(i, m->rs[w])
            o->rs[w * 32 + i] = s->rs[w * 32 + i];
    for (int st = 0; st < DC_STAGES; st++) {
        for EACH_BIT(i, m->tss[st])
            o->tss[st][tss_of_bit(i)] = s->tss[st][tss_of_bit(i)];
        for EACH_BIT(t, m->samp[st] & SAMP_BITS)
            o->samp[st][t] = s->samp[st][t];
    }
    for EACH_BIT(st, m->tex)
        hold(d, &o->tex[st], s->tex[st]);
    for EACH_BIT(w, m->transform)
        memcpy(transform_ptr(o, w), transform_ptr((struct dc_state *)s, w), 64);
    if (m->viewport)
        memcpy(o->viewport, s->viewport, sizeof o->viewport);
    if (m->material)
        memcpy(o->material, s->material, sizeof o->material);
    for EACH_BIT(i, (DWORD)m->clip)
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
    if (m->decl)
        set_decl(&o->decl, s->decl);
    if (m->vs)
        set_vs(&o->vs, s->vs);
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
    for (DWORD w = 0; w < DC_RS / 32; w++)
        for EACH_BIT(i, m->rs[w])
            dc_set_rs(d, w * 32 + i, s->rs[w * 32 + i]);
    for (DWORD st = 0; st < DC_STAGES; st++) {
        for EACH_BIT(i, m->tss[st])
            dc_set_tss(d, st, tss_of_bit(i), s->tss[st][tss_of_bit(i)]);
        for EACH_BIT(t, m->samp[st] & SAMP_BITS)
            dc_set_samp(d, st, t, s->samp[st][t]);
    }
    for EACH_BIT(st, m->tex)
        dc_set_texture(d, st, s->tex[st]);
    for EACH_BIT(w, m->transform)
        dc_set_transform(d, w, transform_ptr((struct dc_state *)s, w));
    if (m->viewport)
        dc_set_viewport(d, s->viewport);
    if (m->material)
        dc_set_material(d, s->material);
    for EACH_BIT(i, (DWORD)m->clip)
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

