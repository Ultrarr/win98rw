/* D3DIM.DLL for win98rw: the geometry pipeline for devices without
 * hardware transform and lighting (all of ours): transform, lighting,
 * vertex fog, clip codes, screen mapping, clipping.
 *
 * As the SDK describes it (row vectors, Direct3D's left-handed camera
 * space): clip = v * world * view * projection; inside is -w <= x <= w,
 * -w <= y <= w, 0 <= z <= w; screen x = X + (1 + x/w) * W/2,
 * y = Y + (1 - y/w) * H/2, z = minZ + z/w * (maxZ - minZ), rhw = 1/w.
 * The DirectX 3/5/6 viewports (D3DVIEWPORT scales, D3DVIEWPORT2 clip
 * volumes) are folded into one more matrix after the projection, so the
 * rest is the DirectX 7 pipeline.
 *
 * x and y are clipped at a guard band: a wide one for the software
 * rasterizer, a display driver's own if it has one.
 * The execute-buffer HAL gets viewport-clipped geometry. Both clip z
 * exactly. Lighting is in camera space.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but every vertex goes through here */
#include "d3di.h"

/* the bits in transform_single's order */
#define C_LEFT 1
#define C_RIGHT 2
#define C_TOP 4
#define C_BOTTOM 8
#define C_FRONT 16
#define C_BACK 32
#define C_USER0 64                      /* user clip plane i: C_USER0 << i */

static void viewport_fixup(struct device *d, D3DMATRIX *f)
{
    mat_identity(f);
    struct viewport *v = d->ver < 7 ? d->cur_vp : NULL;
    if (!v || !v->set)
        return;
    float (*m)[4] = (float (*)[4])f;
    const D3DVIEWPORT2 *p = &v->vp2;
    if (v->v2) {
        float cw = p->dvClipWidth ? p->dvClipWidth : 2, ch = p->dvClipHeight ? p->dvClipHeight : 2;
        m[0][0] = 2 / cw;
        m[3][0] = -2 * p->dvClipX / cw - 1;
        m[1][1] = 2 / ch;
        m[3][1] = 1 - 2 * p->dvClipY / ch;
    } else {
        float w = p->dwWidth ? (float)p->dwWidth : 1, h = p->dwHeight ? (float)p->dwHeight : 1;
        m[0][0] = 2 * v->v1.dvScaleX / w;
        m[1][1] = 2 * v->v1.dvScaleY / h;
    }
    float dz = p->dvMaxZ - p->dvMinZ;
    if (dz <= 0) dz = 1;
    m[2][2] = 1 / dz;
    m[3][2] = -p->dvMinZ / dz;
}

/* The Ramp device lights in one channel: a light only has an intensity,
   taken as the luminance of its colour, which then scales the material. */
static void mono3(float o[3])
{
    float y = o[0] * 0.299f + o[1] * 0.587f + o[2] * 0.114f;
    o[0] = o[1] = o[2] = y;
}

/* the bits of a float: its sign and its size against another one of the
 * same sign compare as whole numbers, without the FPU's flags */
static inline int bits(float f) { return ((union { float f; int i; }){ f }).i; }

/* v scaled to the length len into o (may be v); a zero v leaves o alone */
static inline void to_length(float o[3], const float v[3], float len)
{
    float l2 = dot3(v, v);
    if (bits(l2) > 0) {
        float k = len / sqrtf_(l2);
        o[0] = v[0] * k; o[1] = v[1] * k; o[2] = v[2] * k;
    }
}

static float fcos_(float a) { float c; __asm__("fcos" : "=t"(c) : "0"(a)); return c; }

static void light_color(struct device *d, float o[3], const D3DCOLORVALUE *c)
{
    o[0] = c->r; o[1] = c->g; o[2] = c->b;
    if (d->drv->color_model == D3DCOLOR_MONO)
        mono3(o);
}

static void lights_update(struct device *d)
{
    int n = 0;
    for (int i = 0; i < d->nlights; i++)
        if (d->lights[i].enabled)
            n++;
    mem_free(d->alights);
    d->alights = n ? mem_alloc((unsigned)n * sizeof *d->alights) : NULL;
    d->nactive = 0;
    if (!d->alights)
        return;
    const float (*v)[4] = (const float (*)[4])&d->view;
    for (int i = 0; i < d->nlights; i++) {
        if (!d->lights[i].enabled)
            continue;
        const D3DLIGHT7 *l = &d->lights[i].l;
        struct alight *a = &d->alights[d->nactive++];
        const D3DVECTOR *p = &l->dvPosition, *r = &l->dvDirection;
        a->type = l->dltType;
        /* world space -> camera space */
        for (int k = 0; k < 3; k++) {
            a->pos[k] = ROW(v, p->x, p->y, p->z, k);
            a->dir[k] = r->x * v[0][k] + r->y * v[1][k] + r->z * v[2][k];
        }
        to_length(a->dir, a->dir, -1);  /* towards the light */
        light_color(d, a->diffuse, &l->dcvDiffuse);
        light_color(d, a->specular, &l->dcvSpecular);
        light_color(d, a->ambient, &l->dcvAmbient);
        a->ambient_on = a->ambient[0] != 0 || a->ambient[1] != 0 || a->ambient[2] != 0;
        a->range2 = l->dvRange * l->dvRange;
        a->att0 = l->dvAttenuation0;
        a->att1 = l->dvAttenuation1;
        a->att2 = l->dvAttenuation2;
        a->cos_theta = fcos_(l->dvTheta * 0.5f);        /* of the half angles */
        a->cos_phi = fcos_(l->dvPhi * 0.5f);
        a->falloff = l->dvFalloff;
    }
}

/* Windows 98 SE computes with the FPU in single precision, and the last
 * digits decide about colours and edges (D3DPROBE, "plain side"). A device
 * sets that mode for the program (fpu_for_device), but it can come back
 * from it, or draw in another thread. */
static WORD fpu_single(void)
{
    WORD cw, now;
    __asm__ volatile("fnstcw %0" : "=m"(cw));
    if (cw & 0x300) {
        now = cw & ~0x300;
        __asm__ volatile("fldcw %0" :: "m"(now));
    }
    return cw;
}

static void fpu_back(WORD cw)
{
    if (cw & 0x300)
        __asm__ volatile("fldcw %0" :: "m"(cw));
}

/* CreateDevice leaves the thread's FPU in single precision, unless the
 * program asked for DDSCL_FPUPRESERVE. It does not with a driver from
 * before DrawPrimitives2, and such a driver may need the digits: in single
 * precision Matrox's MGAXDD32.DLL has every vertex at 0,0. */
void fpu_for_device(const struct device *d)
{
    if (d->legacy)
        return;
    LPDDRAWI_DIRECTDRAW_LCL dd = d->rt->lpSurfMore ? d->rt->lpSurfMore->lpDD_lcl : NULL;
    if (!dd || !(dd->dwLocalFlags & DDRAWILCL_FPUPRESERVE))
        fpu_single();
}

/* the guard band of a display driver, in pixels; 0: it has none */
int geom_guard(const struct device *d, struct rectf *r)
{
    const D3DDEVICEDESC7 *c = &d->drv->caps;
    *r = (struct rectf){ c->dvGuardBandLeft, c->dvGuardBandTop, c->dvGuardBandRight, c->dvGuardBandBottom };
    return d->drv->native && r->left < r->right && r->top < r->bottom;
}

/* The material of the light state handle, which the program may have
 * changed. Only the lighting asks for it. */
static void material_now(struct device *d)
{
    if (d->ver >= 7)
        return;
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

void geom_update(struct device *d)
{
    material_now(d);
    if (d->dirty & (DIRTY_XFORM | DIRTY_VP)) {
        D3DMATRIX f;
        mat_mul(&d->m_wv, &d->world, &d->view);
        viewport_fixup(d, &f);
        mat_mul(&d->m_pf, &d->proj, &f);
        mat_mul(&d->m_clip, &d->m_wv, &d->m_pf);
        if (!mat_invert3(d->m_nrm, &d->m_wv)) {
            memset(d->m_nrm, 0, sizeof d->m_nrm);
            d->m_nrm[0][0] = d->m_nrm[1][1] = d->m_nrm[2][2] = 1;
        }
        /* vertex blending: one matrix more than weights (DirectX 7 only) */
        DWORD vb = d->ver == 7 ? d->rs[D3DRENDERSTATE_VERTEXBLEND] : 0;
        d->nblend = vb >= D3DVBLEND_1WEIGHT && vb <= D3DVBLEND_3WEIGHTS ? (int)vb + 1 : 1;
        if (d->nblend > 1) {
            d->m_wvn[0] = d->m_wv;
            memcpy(d->m_nrmn[0], d->m_nrm, sizeof d->m_nrm);
            for (int k = 1; k < d->nblend; k++) {
                mat_mul(&d->m_wvn[k], &d->world_n[k - 1], &d->view);
                if (!mat_invert3(d->m_nrmn[k], &d->m_wvn[k]))
                    memcpy(d->m_nrmn[k], d->m_nrm, sizeof d->m_nrm);
            }
        }
        /* user clip planes (world space) into clip space: a world point x
         * is x_clip * inverse(view * projection * fix-up), so the plane
         * becomes that inverse times the plane */
        d->nuplanes = 0;
        DWORD en = d->ver == 7 ? d->rs[D3DRENDERSTATE_CLIPPLANEENABLE] & 63 : 0;
        if (en) {
            D3DMATRIX vpf, inv;
            mat_mul(&vpf, &d->view, &d->m_pf);
            if (mat_invert4(&inv, &vpf)) {
                const float (*mi)[4] = (const float (*)[4])&inv;
                for (int i = 0; i < 6; i++) {
                    if (!(en & (1u << i)))
                        continue;
                    const float *pl = d->clipplane[i];
                    float *o = d->uplane[d->nuplanes];
                    for (int j = 0; j < 4; j++)
                        o[j] = mi[j][0] * pl[0] + mi[j][1] * pl[1] + mi[j][2] * pl[2] + mi[j][3] * pl[3];
                    d->uplane_idx[d->nuplanes++] = i;
                }
            }
        }
        float hw = d->vp.dwWidth * 0.5f, hh = d->vp.dwHeight * 0.5f;
        d->vp_scale[0] = hw;
        d->vp_off[0] = d->vp.dwX + hw;
        d->vp_scale[1] = -hh;
        d->vp_off[1] = d->vp.dwY + hh;
        /* x and y are taken from the left and the bottom, 0 to 2w, as SE
         * does: the last digits differ from those from the centre */
        d->vp_low[0] = d->vp_off[0] - d->vp_scale[0];
        d->vp_low[1] = d->vp_off[1] - d->vp_scale[1];
        d->vp_scale[2] = d->vp.dvMaxZ - d->vp.dvMinZ;
        d->vp_off[2] = d->vp.dvMinZ;
        /* The software rasterizer clips x and y far outside, a display
         * driver at the guard band that it names (Savage4), else at the
         * viewport: adding the viewport centre to a wide guard can
         * overflow the Rage Pro's signed quarter-pixel coordinates. */
        struct rectf r;
        float big = hw > hh ? hw : hh, wide = big > 0 ? clampf(8000.0f / big, 1, 64) : 1;
        d->edge[0] = d->edge[2] = d->drv->display ? -1 : -wide;
        d->edge[1] = d->edge[3] = d->drv->display ? 1 : wide;
        if (big > 0 && geom_guard(d, &r)) {
            d->edge[0] = (r.left - d->vp_off[0]) / d->vp_scale[0];
            d->edge[1] = (r.right - d->vp_off[0]) / d->vp_scale[0];
            d->edge[2] = (r.bottom - d->vp_off[1]) / d->vp_scale[1];
            d->edge[3] = (r.top - d->vp_off[1]) / d->vp_scale[1];
        }
    }
    if (d->dirty & (DIRTY_LIGHTS | DIRTY_XFORM))
        lights_update(d);
    d->dirty = 0;
}

static inline DWORD rd32(const BYTE *p) { return *(const DWORD __attribute__((may_alias)) *)p; }

static inline void unpack(DWORD c, float o[4])
{
    static const float k = 1.0f / 255.0f;
    o[0] = (float)((c >> 16) & 255) * k;
    o[1] = (float)((c >> 8) & 255) * k;
    o[2] = (float)(c & 255) * k;
    o[3] = (float)(c >> 24) * k;
}

static float as_float(DWORD v) { float f; memcpy(&f, &v, 4); return f; }


/* what one texture stage's coordinates are made of (stages 0 and 1, the
 * two our vertices carry) */
struct texout {
    int set;                            /* the vertex's coordinate set, or -1 */
    DWORD gen;                          /* D3DTSS_TCI_* (high word of TEXCOORDINDEX) */
    const float (*m)[4];                /* texture matrix, or NULL */
    int count, proj;                    /* TEXTURETRANSFORMFLAGS */
};

static int texout_setup(struct device *d, const struct vsrc *s, struct texout to[2])
{
    int need = 0;                       /* 1: camera-space position, 2: and the normal */
    d->sets_given = d->drv->native;     /* unless a stage's are generated or transformed */
    for (int st = 0; st < 2; st++) {
        struct texout *o = &to[st];
        DWORD tci = d->tss[st][D3DTSS_TEXCOORDINDEX];
        o->gen = d->ver == 7 ? tci & 0xFFFF0000 : 0;
        o->set = (int)(tci & 0xFFFF);
        if (o->gen || o->set >= s->ntex)
            o->set = -1;
        DWORD f = d->ver == 7 ? d->tss[st][D3DTSS_TEXTURETRANSFORMFLAGS] : 0;
        o->count = (int)(f & 0xFF);
        o->proj = (f & D3DTTFF_PROJECTED) != 0;
        o->m = o->count >= 1 && o->count <= 4 ? (const float (*)[4])&d->texm[st] : NULL;
        if (o->gen == D3DTSS_TCI_CAMERASPACEPOSITION)
            need |= 1;
        else if (o->gen == D3DTSS_TCI_CAMERASPACENORMAL || o->gen == D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR)
            need |= 3;
        if (o->gen || o->m || (tci & 0xFFFF) > 1)
            d->sets_given = 0;
    }
    return need;
}

/* the coordinates of stage st for vertex k: from its set or generated,
 * through the texture matrix; projected ones are divided here, per
 * vertex (our choice: our vertices carry two coordinates) */
static void texout_vertex(const struct texout *o, const struct vsrc *s, DWORD k, const float pc[3], const float nn[3],
                          int local, float *u, float *v)
{
    float in[4] = { 0, 0, 0, 0 };
    if (o->gen == D3DTSS_TCI_CAMERASPACEPOSITION) {
        in[0] = pc[0]; in[1] = pc[1]; in[2] = pc[2]; in[3] = 1;
    } else if (o->gen == D3DTSS_TCI_CAMERASPACENORMAL) {
        in[0] = nn[0]; in[1] = nn[1]; in[2] = nn[2]; in[3] = 1;
    } else if (o->gen == D3DTSS_TCI_CAMERASPACEREFLECTIONVECTOR) {
        /* R = 2 (E.N) N - E, E towards the eye */
        float e[3] = { 0, 0, -1 };
        if (local)
            to_length(e, pc, -1);
        float en = dot3(e, nn);
        for (int j = 0; j < 3; j++)
            in[j] = 2 * en * nn[j] - e[j];
        in[3] = 1;
    } else if (o->set >= 0) {
        const float *t = (const float *)(s->tex[o->set] + k * s->tex_s[o->set]);
        int dim = s->tex_dim[o->set];
        for (int j = 0; j < dim; j++)
            in[j] = t[j];
        if (dim < 4)
            in[dim] = 1;                /* the element after the last is 1 (2D: u v 1 0) */
    }
    if (!o->m) {
        *u = in[0];
        *v = in[1];
        return;
    }
    float r[4];
    for (int j = 0; j < 4; j++)
        r[j] = in[0] * o->m[0][j] + in[1] * o->m[1][j] + in[2] * o->m[2][j] + in[3] * o->m[3][j];
    *u = r[0];
    *v = o->count > 1 ? r[1] : 0;
    if (o->proj && o->count > 1) {
        float q = r[o->count - 1];
        if (q != 0) {
            float iq = 1.0f / q;
            *u *= iq;
            if (o->count > 2)
                *v *= iq;
        }
    }
}

/* where a colour of the lighting is read for every vertex: in the vertex's
 * colours c1 and c2 (used1, used2: they are needed), or the material's */
static const float *material_source(int src, const struct vsrc *s, const D3DCOLORVALUE *mat, const float *c1,
                                    const float *c2, int *used1, int *used2)
{
    if (src == D3DMCS_COLOR1 && s->diffuse) {
        *used1 = 1;
        return c1;
    }
    if (src == D3DMCS_COLOR2 && s->specular) {
        *used2 = 1;
        return c2;
    }
    return &mat->r;
}

#define SIGN(f, to) ((DWORD)bits(f) >> 31 << (to))

/* 0..1 as 0..255 to the nearest, as rgba_to_d3dcolor: 1.5 * 2^23 moves the
 * whole number to the low bits of the mantissa */
static inline DWORD to_255(float f)
{
    int i = bits(f);
    return i <= 0 ? 0 : i >= 0x3F800000 ? 255 : (DWORD)bits(f * 255.0f + 12582912.0f) & 255;
}

static inline DWORD to_color(float r, float g, float b)
{
    return to_255(r) << 16 | to_255(g) << 8 | to_255(b);
}

/* the position in camera space of a vertex with nb matrices, and the
 * weight of each */
static void blend_position(const struct device *d, const struct vsrc *s, const float *p, float pc[3], float bw[4])
{
    DWORD posf = s->fvf & D3DFVF_POSITION_MASK;
    int nb = d->nblend, nw = posf >= D3DFVF_XYZB1 && posf <= D3DFVF_XYZB5 ? (int)((posf - D3DFVF_XYZB1) / 2 + 1) : 0;
    float rest = 1;
    for (int b = 0; b < nb - 1; b++) {
        bw[b] = b < nw ? p[3 + b] : 0;
        rest -= bw[b];
    }
    bw[nb - 1] = rest;
    pc[0] = pc[1] = pc[2] = 0;
    for (int b = 0; b < nb; b++) {
        const float (*w)[4] = (const float (*)[4])&d->m_wvn[b];
        for (int j = 0; j < 3; j++)
            pc[j] += bw[b] * ROW(w, p[0], p[1], p[2], j);
    }
}

/* A vector times a matrix, in the order of ROW. In assembler because the
 * Pentium starts an addition or multiplication every cycle but needs three
 * for the result, and GCC computes one coordinate after the other. */
#define FPU_CLOBBER "memory", "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)"
#define MUL(v, m) "flds " v "(%0)\n\tfmuls " m "(%1)\n\t"

static inline void mul_row4(const float *p, const float (*m)[4], float *o)
{
#define ADD4 "fxch %%st(3)\n\tfaddp %%st, %%st(7)\n\tfaddp %%st, %%st(4)\n\tfaddp %%st, %%st(4)\n\tfaddp %%st, %%st(1)\n\t"
    __asm__ volatile(MUL("0", "0") MUL("0", "4") MUL("0", "8") MUL("0", "12")
                     MUL("4", "16") MUL("4", "20") MUL("4", "24") MUL("4", "28") ADD4
                     MUL("8", "32") MUL("8", "36") MUL("8", "40") MUL("8", "44") ADD4
                     "fadds 60(%1)\n\tfxch %%st(1)\n\tfadds 56(%1)\n\tfxch %%st(2)\n\t"
                     "fadds 52(%1)\n\tfxch %%st(3)\n\tfadds 48(%1)\n\tfxch %%st(1)\n\t"
                     "fstps 12(%2)\n\tfstps (%2)\n\tfstps 8(%2)\n\tfstps 4(%2)"
                     :: "r"(p), "r"(m), "r"(o) : FPU_CLOBBER);
#undef ADD4
}

#define ADD3 "fxch %%st(2)\n\tfaddp %%st, %%st(5)\n\tfaddp %%st, %%st(3)\n\tfaddp %%st, %%st(1)\n\t"
static inline void mul_row3(const float *p, const float (*m)[4], float *o)
{
    __asm__ volatile(MUL("0", "0") MUL("0", "4") MUL("0", "8")
                     MUL("4", "16") MUL("4", "20") MUL("4", "24") ADD3
                     MUL("8", "32") MUL("8", "36") MUL("8", "40") ADD3
                     "fadds 56(%1)\n\tfxch %%st(1)\n\tfadds 52(%1)\n\tfxch %%st(2)\n\tfadds 48(%1)\n\t"
                     "fxch %%st(1)\n\tfstps 8(%2)\n\tfstps (%2)\n\tfstps 4(%2)"
                     :: "r"(p), "r"(m), "r"(o) : FPU_CLOBBER);
}

/* a normal: a matrix of three rows of three */
static inline void mul_normal(const float *p, const float (*m)[3], float *o)
{
    __asm__ volatile(MUL("0", "0") MUL("0", "4") MUL("0", "8")
                     MUL("4", "12") MUL("4", "16") MUL("4", "20") ADD3
                     MUL("8", "24") MUL("8", "28") MUL("8", "32") ADD3
                     "fxch %%st(2)\n\tfstps (%2)\n\tfstps 4(%2)\n\tfstps 8(%2)"
                     :: "r"(p), "r"(m), "r"(o) : FPU_CLOBBER);
}

/* From clip space to the screen: k holds the scales of x, y, z and what is
 * added to them. The caller has begun 1/w (iw), which a Pentium computes
 * beside whole numbers. */
static inline void to_viewport(struct tlv *t, float iw, const float k[6])
{
    __asm__ volatile("flds (%1)\n\tfadds 12(%1)\n\tflds 4(%1)\n\tfadds 12(%1)\n\tflds 8(%1)\n\t"
                     "fmul %%st(3), %%st\n\tfxch %%st(1)\n\tfmul %%st(3), %%st\n\tfxch %%st(2)\n\tfmul %%st(3), %%st\n\t"
                     "fxch %%st(1)\n\tfmuls 8(%2)\n\tfxch %%st(1)\n\tfmuls (%2)\n\tfxch %%st(2)\n\tfmuls 4(%2)\n\t"
                     "fxch %%st(1)\n\tfadds 20(%2)\n\tfxch %%st(2)\n\tfadds 12(%2)\n\tfxch %%st(1)\n\tfadds 16(%2)\n\t"
                     "fxch %%st(2)\n\tfstps 8(%1)\n\tfstps (%1)\n\tfstps 4(%1)\n\tfsts 12(%1)"
                     : "+t"(iw) : "r"(t), "r"(k)
                     : "memory", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)", "st(6)", "st(7)");
}

/* Positions and clip codes. A vertex with a code stays in clip space in
 * x/y/z/rhw: the screen mapping needs w > 0, and comes after the clipping */
static DWORD transform_single(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, WORD *codes)
{
    int blend = d->nblend > 1;
    const float (*m)[4] = (const float (*)[4])(blend ? &d->m_pf : &d->m_clip);
    float e0 = d->edge[0], e1 = d->edge[1], e2 = d->edge[2], e3 = d->edge[3];
    /* no side lies inside the viewport: -w <= x, y <= w and 0 <= z <= w is enough */
    int wide = e0 <= -1 && e1 >= 1 && e2 <= -1 && e3 >= 1 && !d->nuplanes;
    /* the sides are the viewport's: the signs of w - |x| and so on show without the FPU */
    int plain = e0 == -1 && e1 == 1 && e2 == -1 && e3 == 1 && !d->nuplanes;
    const float k[6] = { d->vp_scale[0], d->vp_scale[1], d->vp_scale[2], d->vp_low[0], d->vp_low[1], d->vp_off[2] };
    const BYTE *pos = s->pos + first * s->pos_s;
    DWORD and_ = 0xFFFF;
    for (DWORD i = 0; i < n; i++, t++, pos += s->pos_s) {
        const float *p = (const float *)pos;
        float pc[3], bw[4], iw;
        if (blend) {
            blend_position(d, s, p, pc, bw);
            p = pc;
        }
        mul_row4(p, m, &t->x);
        __asm__ volatile("fld1\n\tfdivs %1" : "=t"(iw) : "m"(t->rhw));
        typedef DWORD __attribute__((may_alias)) word;
        const word *b = (const word *)t;
        if (wide && (int)b[3] > 0 && (b[0] & 0x7FFFFFFF) <= b[3] && (b[1] & 0x7FFFFFFF) <= b[3] && b[2] <= b[3]) {
            codes[i] = 0;
            and_ = 0;
            to_viewport(t, iw, k);
            continue;
        }
        if (plain && (int)b[3] > 0) {
            DWORD w = b[3], c = 0;
            if ((b[0] & 0x7FFFFFFF) > w)
                c = (int)b[0] < 0 ? 1 : 2;
            if ((b[1] & 0x7FFFFFFF) > w)
                c |= (int)b[1] < 0 ? 8 : 4;
            if ((int)b[2] > (int)w)
                c |= 32;
            else if (b[2] > 0x80000000)
                c |= 16;
            if (c) {
                codes[i] = (WORD)c;
                and_ &= c;
                continue;
            }
        }
        float cx = t->x, cy = t->y, cz = t->z, cw = t->rhw;
        /* a side's bit is the sign of the distance; + 0 makes -0 inside */
        DWORD c = SIGN(cx - e0 * cw, 0) | SIGN(e1 * cw - cx, 1) | SIGN(e3 * cw - cy, 2) | SIGN(cy - e2 * cw, 3) |
                  SIGN(cz + 0.0f, 4) | SIGN(cw - cz, 5);
        for (int u = 0; u < d->nuplanes; u++) {
            const float *pl = d->uplane[u];
            if (cx * pl[0] + cy * pl[1] + cz * pl[2] + cw * pl[3] < 0)
                c |= C_USER0 << u;
        }
        codes[i] = (WORD)c;
        and_ &= c;
        if (!c)
            to_viewport(t, iw, k);
    }
    return n ? and_ : 0;
}

/* The light that a vertex gets, as sums over the lights: for the ambient,
 * diffuse and specular colour. Point lights cost two divisions and a root:
 * a light behind the surface that has no ambient part gives nothing and
 * is left before them. */
struct sums { float a[3], d[3], s[3]; };

static void light_vertex(const struct device *d, const float pc[3], const float nn[3], const float view[3], int spec_on,
                         struct sums *o)
{
    o->a[0] = o->a[1] = o->a[2] = o->d[0] = o->d[1] = o->d[2] = o->s[0] = o->s[1] = o->s[2] = 0;
    for (const struct alight *a = d->alights, *end = a + d->nactive; a < end; a++) {
        float L[3], att = 1, nl;
        if (a->type == D3DLIGHT_DIRECTIONAL) {
            L[0] = a->dir[0]; L[1] = a->dir[1]; L[2] = a->dir[2];
            nl = dot3(nn, L);
        } else {
            L[0] = a->pos[0] - pc[0]; L[1] = a->pos[1] - pc[1]; L[2] = a->pos[2] - pc[2];
            float d2 = dot3(L, L);
            if (bits(d2) > bits(a->range2))
                continue;
            nl = dot3(nn, L);
            if (bits(nl) <= 0 && !a->ambient_on)
                continue;
            float dist = sqrtf_(d2);
            if (bits(dist) > 0) {
                float il = 1.0f / dist;
                L[0] *= il; L[1] *= il; L[2] *= il;
                nl = dot3(nn, L);
            }
            float den = a->att0 + a->att1 * dist + a->att2 * d2;
            att = bits(den) > 0 ? 1.0f / den : 1;
            if (a->type == D3DLIGHT_SPOT) {
                /* the spot axis points away from the light: a->dir is its negation */
                float rho = dot3(L, a->dir);
                if (rho <= a->cos_phi)
                    continue;
                if (rho < a->cos_theta) {
                    float t2 = (rho - a->cos_phi) / (a->cos_theta - a->cos_phi);
                    att *= a->falloff == 1.0f ? t2 : powf_(t2, a->falloff);
                }
            }
        }
        if (a->ambient_on) {
            o->a[0] += a->ambient[0] * att;
            o->a[1] += a->ambient[1] * att;
            o->a[2] += a->ambient[2] * att;
        }
        if (bits(nl) <= 0)
            continue;
        o->d[0] += a->diffuse[0] * nl * att;
        o->d[1] += a->diffuse[1] * nl * att;
        o->d[2] += a->diffuse[2] * nl * att;
        if (spec_on) {
            float h[3] = { L[0] + view[0], L[1] + view[1], L[2] + view[2] };
            float hl = dot3(h, h);
            if (hl > 0) {
                float nh = dot3(nn, h) / sqrtf_(hl);
                if (nh > 0) {
                    float f = powf_(nh, d->mat.power) * att;
                    for (int j = 0; j < 3; j++)
                        o->s[j] += a->specular[j] * f;
                }
            }
        }
    }
}

/* bits for a number in memory: not through the FPU */
static inline int raw(const void *p) { return *(const int __attribute__((may_alias)) *)p; }

/* The angle to a light: the product of two directions, and 0 when it is not positive */
static inline int facing(const float *n, const float *l, float *nl)
{
    __asm__ volatile("flds (%0)\n\tfmuls (%1)\n\tflds 4(%0)\n\tfmuls 4(%1)\n\tflds 8(%0)\n\tfmuls 8(%1)\n\t"
                     "fxch %%st(2)\n\tfaddp %%st, %%st(1)\n\tfaddp %%st, %%st(1)\n\tfstps (%2)"
                     :: "r"(n), "r"(l), "r"(nl) : "memory", "st", "st(1)", "st(2)");
    return raw(nl) > 0;
}

/* A normal of length one. Rotated normals mostly have it already, but for
 * the last bits: 1 / root is known for the squares next to 1. */
static void unit_normal(float n[3])
{
    enum { FROM = 0x3F7FFFF0, KNOWN = 32 };
    static float k[KNOWN];
    float l2;
    facing(n, n, &l2);
    DWORD i = (DWORD)raw(&l2) - FROM;
    if (i < KNOWN) {
        int b = raw(&k[i]);
        if (!b)
            k[i] = 1.0f / sqrtf_(l2);
        if (b != 0x3F800000) {
            n[0] *= k[i]; n[1] *= k[i]; n[2] *= k[i];
        }
    } else
        to_length(n, n, 1);
}

/* o = a + b * c for three numbers, and by one number for all three */
static inline void add_mul3(float *o, const float *a, const float *b, const float *c)
{
    __asm__ volatile("flds (%2)\n\tfmuls (%3)\n\tflds 4(%2)\n\tfmuls 4(%3)\n\tflds 8(%2)\n\tfmuls 8(%3)\n\t"
                     "fxch %%st(2)\n\tfadds (%1)\n\tfxch %%st(1)\n\tfadds 4(%1)\n\tfxch %%st(2)\n\tfadds 8(%1)\n\t"
                     "fxch %%st(1)\n\tfstps (%0)\n\tfstps 8(%0)\n\tfstps 4(%0)"
                     :: "r"(o), "r"(a), "r"(b), "r"(c) : "memory", "st", "st(1)", "st(2)");
}
static inline void add_mul1(float *o, const float *b, const float *c)
{
    __asm__ volatile("flds (%2)\n\tflds (%1)\n\tfmul %%st(1), %%st\n\tflds 4(%1)\n\tfmul %%st(2), %%st\n\tflds 8(%1)\n\tfmulp %%st, %%st(3)\n\t"
                     "fxch %%st(1)\n\tfadds (%0)\n\tfxch %%st(1)\n\tfadds 4(%0)\n\tfxch %%st(2)\n\tfadds 8(%0)\n\t"
                     "fxch %%st(1)\n\tfstps (%0)\n\tfstps 8(%0)\n\tfstps 4(%0)"
                     :: "r"(o), "r"(b), "r"(c) : "memory", "st", "st(1)", "st(2)");
}

/* Roots and powers for the light by tables: right to five digits, where a
 * colour needs three. The FPU takes 100 clocks for a root and a division. */
static float root_t[512], part_t[256], log_t[256][2], exp_t[256];

static __attribute__((noinline)) void light_tables(void)
{
    union { DWORD i; float f; } u;
    for (int i = 255; i >= 0; i--) {    /* each entry is for the middle of its numbers */
        float log;
        u.i = 0x3F804000 + (i << 15);
        part_t[i] = 1.0f / u.f;
        /* the logarithm to the base 2 is a line here: number * [0] + [1] */
        __asm__("fld1\n\tfxch %%st(1)\n\tfyl2x" : "=t"(log) : "0"(u.f));
        log_t[i][0] = 1.442695f / u.f;
        log_t[i][1] = log - 1.442695f;
        exp_t[i] = powf_(2.0f, (float)i / 256.0f);
    }
    for (int i = 511; i >= 0; i--) {
        u.i = 0x40004000 + (i << 15);
        root_t[i] = 1.0f / sqrtf_(u.f);
    }
}

/* The first guess of 1 / root of a number > 0: the exponent halved. One
 * step of Newton's method makes it exact enough. */
static inline DWORD root_guess(const float *x)
{
    DWORD i = (DWORD)raw(x);
    return (DWORD)raw(&root_t[i >> 15 & 511]) - (((i >> 24) - 64) << 23);
}
static inline float by_root(const float *x)
{
    union { DWORD i; float f; } y = { root_guess(x) };
    return y.f * (1.5f - 0.5f * *x * y.f * y.f);
}

/* What a point light at a distance gives. In: the square of the distance
 * and the angle times the distance; out: n1 the angle, att the attenuation.
 * by = 1 / distance: guess * (1.5 - .5 * square * guess^2)
 * den = att0 + att2 * square + att1 * square * by; the same way 1 / den. */
struct point { float square, angle; union { DWORD i; float f; } guess; float by, n1, den, att; };
static inline void point_light(struct point *v, const float *att)
{
    static const float k[3] = { 0.5f, 1.5f, 2.0f };
    v->guess.i = root_guess(&v->square);
    __asm__ volatile("flds 8(%0)\n\tflds 8(%1)\n\tfmuls (%0)\n\tfxch %%st(1)\n\tfmul %%st(0)\n\tflds 4(%1)\n\tfmuls (%0)\n\t"
                     "fxch %%st(2)\n\tfadds (%1)\n\tfxch %%st(1)\n\tfmuls (%0)\n\tfmuls (%2)\n\tfsubrs 4(%2)\n\t"
                     "fmuls 8(%0)\n\tfsts 12(%0)\n\tfmul %%st, %%st(2)\n\tfmuls 4(%0)\n\tfxch %%st(1)\n\t"
                     "faddp %%st, %%st(2)\n\tfstps 16(%0)\n\tfstps 20(%0)"
                     :: "r"(v), "r"(att), "r"(k) : "memory", "st", "st(1)", "st(2)");
    int i = raw(&v->den);
    v->att = 1;
    if (i > 0) {
        v->guess.i = (DWORD)raw(&part_t[i >> 15 & 255]) - (((DWORD)i >> 23) - 127) * 0x800000;
        __asm__ volatile("flds 20(%0)\n\tfmuls 8(%0)\n\tfsubrs 8(%1)\n\tfmuls 8(%0)\n\tfstps 24(%0)"
                         :: "r"(v), "r"(k) : "memory", "st");
    }
}

/* (n / root of h2) to the power p, for n, h2 > 0; 0 when it is less than
 * 2^-16. The logarithm of the quotient: that of n less half of h2's. */
static inline float shine(const float *n, const float *h2, const float *p)
{
    static const float k[5] = { -0.5f, 49152.0f, 0.693147f, 1.0f };
    DWORD i = (DWORD)raw(n), j = (DWORD)raw(h2);
    struct { DWORD a, b; int e; union { DWORD i; float f; } v, k; } w =
        { (i & 0x7FFFFF) | 0x3F800000, (j & 0x7FFFFF) | 0x3F800000, 127 + (int)(j >> 23) - 2 * (int)(i >> 23), {0}, {0} };
    __asm__ volatile("flds (%0)\n\tfmuls (%1)\n\tflds 4(%0)\n\tfmuls (%2)\n\tfildl 8(%0)\n\tfadds 4(%2)\n\t"
                     "fxch %%st(2)\n\tfadds 4(%1)\n\tfxch %%st(1)\n\tfaddp %%st, %%st(2)\n\tfxch %%st(1)\n\t"
                     "fmuls (%4)\n\tfaddp %%st, %%st(1)\n\tfmuls (%3)\n\tfsts 12(%0)\n\tfadds 4(%4)\n\tfstps 16(%0)"
                     :: "r"(&w), "r"(log_t[i >> 15 & 255]), "r"(log_t[j >> 15 & 255]), "r"(p), "r"(k)
                     : "memory", "st", "st(1)", "st(2)");
    if (w.v.i > 0xC1800000)
        return 0;
    int q = (int)w.k.i - 0x47400000;    /* the last bit of w.k is 1/256 */
    w.a = (DWORD)raw(&exp_t[q & 255]) + ((DWORD)(q >> 8) << 23);
    float r;
    __asm__ volatile("flds 16(%1)\n\tfsubs 4(%2)\n\tfsubrs 12(%1)\n\tfmuls 8(%2)\n\tfadds 12(%2)\n\tfmuls (%1)"
                     : "=t"(r) : "r"(&w), "r"(k) : "memory");
    return r;
}

/* The light when not all is directional or there are highlights: sums for
 * the diffuse and the specular colour. The light's direction and the half
 * vector are not worked out: with the viewer's direction V and the light's
 * L, both of length one, n * (L + V) = n * L + n * V and the square of
 * L + V is 2 + 2 * L * V. */
struct shiny { float power; int on, local; };
static __attribute__((noinline)) void add_lights(float *sum, float *spec, const struct device *d, const float *pos,
                                                 const float *nn, const struct shiny *hi)
{
    float pc[3], V[3] = { 0, 0, -1 }, nv = 0;
    mul_row3(pos, (const float (*)[4])&d->m_wv, pc);
    if (hi->on) {
        if (hi->local) {
            float p2;
            facing(pc, pc, &p2);
            if (raw(&p2) > 0) {
                float k = -by_root(&p2);
                V[0] = pc[0] * k; V[1] = pc[1] * k; V[2] = pc[2] * k;
            }
        }
        facing(nn, V, &nv);
    }
    for (const struct alight *a = d->alights, *end = a + d->nactive; a < end; a++) {
        float L[3], f, lv;
        struct point v;
        const float *to = a->dir;
        if (a->type == D3DLIGHT_DIRECTIONAL) {
            if (!facing(nn, a->dir, &f))
                continue;
            v.n1 = f;
            v.att = 1;
        } else {
            __asm__ volatile("flds (%0)\n\tfsubs (%1)\n\tflds 4(%0)\n\tfsubs 4(%1)\n\tflds 8(%0)\n\tfsubs 8(%1)\n\t"
                             "fxch %%st(2)\n\tfstps (%2)\n\tfstps 4(%2)\n\tfstps 8(%2)"
                             :: "r"(a->pos), "r"(pc), "r"(L) : "memory", "st", "st(1)", "st(2)");
            __asm__ volatile("flds (%1)\n\tfmuls (%0)\n\tflds 4(%1)\n\tfmuls 4(%0)\n\tflds 8(%1)\n\tfmuls 8(%0)\n\t"
                             "flds (%1)\n\tfmul %%st(0)\n\tflds 4(%1)\n\tfmul %%st(0)\n\tflds 8(%1)\n\tfmul %%st(0)\n\t"
                             "fxch %%st(2)\n\tfaddp %%st, %%st(1)\n\tfxch %%st(4)\n\tfaddp %%st, %%st(3)\n\tfaddp %%st, %%st(3)\n\t"
                             "faddp %%st, %%st(1)\n\tfxch %%st(1)\n\tfstps (%2)\n\tfstps 4(%2)"
                             :: "r"(nn), "r"(L), "r"(&v) : "memory", "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)");
            if (raw(&v.square) > raw(&a->range2) || raw(&v.angle) <= 0)
                continue;
            point_light(&v, &a->att0);
            f = v.n1 * v.att;
            to = L;
        }
        add_mul1(sum, a->diffuse, &f);
        if (!hi->on)
            continue;
        facing(to, V, &lv);
        float h2 = 2.0f + 2.0f * (to == L ? lv * v.by : lv), nh = v.n1 + nv;
        if (raw(&h2) > 0 && raw(&nh) > 0) {
            float g = shine(&nh, &h2, &hi->power);
            if (raw(&g)) {
                g *= v.att;
                add_mul1(spec, a->specular, &g);
            }
        }
    }
}

/* to_color; the three at once when all are between 0 and 1 */
static inline DWORD to_color3(float *c)
{
    static const float to[2] = { 255.0f, 12582912.0f };
    const DWORD most = 0x3F7FFFFF;
    typedef DWORD __attribute__((may_alias)) word;
    const word *w = (const word *)c;
    if (w[0] - 1 < most && w[1] - 1 < most && w[2] - 1 < most) {
        __asm__ volatile("flds (%0)\n\tfmuls (%1)\n\tflds 4(%0)\n\tfmuls (%1)\n\tflds 8(%0)\n\tfmuls (%1)\n\t"
                         "fxch %%st(2)\n\tfadds 4(%1)\n\tfxch %%st(1)\n\tfadds 4(%1)\n\tfxch %%st(2)\n\tfadds 4(%1)\n\t"
                         "fxch %%st(1)\n\tfstps (%0)\n\tfstps 8(%0)\n\tfstps 4(%0)"
                         :: "r"(c), "r"(to) : "memory", "st", "st(1)", "st(2)");
        return (w[0] & 255) << 16 | (w[1] & 255) << 8 | (w[2] & 255);
    }
    return to_color(c[0], c[1], c[2]);
}

/* The usual vertex: one matrix, directional and point lights or
 * none, linear fog by the depth or none, texture coordinates as given.
 * All of the light but the angle is worked out before the loop, and whole
 * numbers are moved while the FPU divides. */
struct simple {
    const float *md, *ma, *me, *ms;     /* the material; cd: the vertex's colour */
    float *cd, *cs;
    int from_v1, from_v2, norm, light, points, fog;
    struct shiny hi;                    /* highlights */
    const float *amb;
    float fog_end, fog_range;
    const BYTE *uv0, *uv1;
    DWORD uv0_s, uv1_s;
};

/* Directional lights turned back by the normals' matrix once, so that no
 * normal has to go through it: the angle is the same dot product. Returns
 * whether the matrix leaves the lengths of normals in proportion; *k: by how
 * much it shrinks them. */
static int turn_lights(const struct device *d, float *k)
{
    const float (*m)[3] = (const float (*)[3])d->m_nrm;
    for (int i = 0; i < d->nactive; i++)
        for (int j = 0; j < 3; j++)
            d->alights[i].back[j] = dot3(m[j], d->alights[i].dir);
    float s = dot3(m[0], m[0]), off = s * 1e-5f;
    if (!(s > 0 && fabsf_(dot3(m[1], m[1]) - s) < off && fabsf_(dot3(m[2], m[2]) - s) < off &&
          fabsf_(dot3(m[0], m[1])) < off && fabsf_(dot3(m[0], m[2])) < off && fabsf_(dot3(m[1], m[2])) < off))
        return 0;
    *k = 1 / sqrtf_(s);
    return 1;
}

/* The vertices a shade_simple loop goes through */
struct walk {
    const BYTE *pos, *normal, *dif, *spe, *uv0, *uv1;
    DWORD normal_s, dif_s, spe_s;
};

static struct walk walk_from(const struct vsrc *s, DWORD first, const struct simple *q)
{
    static const float none[3];
    static const DWORD white = 0xFFFFFFFF, black = 0;
    struct walk w = { s->pos + first * s->pos_s, (const BYTE *)none, (const BYTE *)&white, (const BYTE *)&black, q->uv0, q->uv1, 0, 0, 0 };
    if (s->normal)
        w.normal = s->normal + first * (w.normal_s = s->normal_s);
    if (s->diffuse)
        w.dif = s->diffuse + first * (w.dif_s = s->diffuse_s);
    if (s->specular)
        w.spe = s->specular + first * (w.spe_s = s->specular_s);
    return w;
}

/* One vertex's colours, fog and texture coordinates go out, then the next one */
static inline __attribute__((always_inline)) void put(struct walk *w, const struct vsrc *s, const struct simple *q,
                                                      const float (*wv)[4], struct tlv *t, DWORD vd, DWORD vs)
{
    typedef DWORD __attribute__((may_alias)) word;
    const word *a = (const word *)w->uv0, *b = (const word *)w->uv1;
    word *o = (word *)&t->u0;
    if (q->fog) {
        const float *p = (const float *)w->pos;
        float f = q->fog_end - ROW(wv, p[0], p[1], p[2], 2);
        __asm__ volatile("fdivs %1" : "+t"(f) : "m"(q->fog_range));
        t->diffuse = vd;
        o[0] = a[0]; o[1] = a[1]; o[2] = b[0]; o[3] = b[1];
        t->specular = (vs & 0xFFFFFF) | to_255(f) << 24;
    } else {
        t->diffuse = vd;
        t->specular = vs;
        o[0] = a[0]; o[1] = a[1]; o[2] = b[0]; o[3] = b[1];
    }
    w->pos += s->pos_s; w->normal += w->normal_s; w->dif += w->dif_s; w->spe += w->spe_s;
    w->uv0 += q->uv0_s; w->uv1 += q->uv1_s;
}

/* The colour the lights leave where none shines, times by */
static void dark_side(float dark[3], const struct device *d, const struct simple *q, float by)
{
    for (int j = 0; j < 3; j++) {
        float a = q->amb[j];
        for (int i = 0; i < d->nactive; i++)
            if (d->alights[i].ambient_on)
                a += d->alights[i].ambient[j];
        dark[j] = (q->me[j] + q->ma[j] * a) * by;
    }
}

/* Directional lights without highlights. Vertices in a row with the same
 * normal and colours (a billboard, a flat wall) are lit once. */
static __attribute__((noinline)) void shade_far(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t,
                                                const struct simple *q)
{
    typedef DWORD __attribute__((may_alias)) word;
    static const float round = 12582912.0f;
    const int zero = 0x4B400000;        /* its bits: a colour is added at their end */
    const struct alight *lights = d->alights, *end = lights + (s->normal ? d->nactive : 0);
    struct walk w = walk_from(s, first, q);
    float dark[3], shine[3], even = 1;
    int proportional = turn_lights(d, &even), known = 0, coloured = q->from_v1 | q->from_v2;
    DWORD k0 = 0, k1 = 0, k2 = 0, kd = 0, ks = 0, lit = 0, alpha = to_255(q->md[3]) << 24;
    dark_side(dark, d, q, 255.0f);
    for (int j = 0; j < 3; j++)
        shine[j] = q->md[j] * 255.0f;
    if (!q->norm)
        even = 1;
    for (struct tlv *e = t + n; t < e; t++) {
        const word *b = (const word *)w.normal;
        if (coloured) {
            DWORD vd = *(const word *)w.dif, vs = *(const word *)w.spe;
            if (!known || (q->from_v1 && vd != kd) || (q->from_v2 && vs != ks)) {
                known = 0;
                kd = vd; ks = vs;
                if (q->from_v1)
                    unpack(vd, q->cd);
                if (q->from_v2)
                    unpack(vs, q->cs);
                dark_side(dark, d, q, 255.0f);
                for (int j = 0; j < 3; j++)
                    shine[j] = q->md[j] * 255.0f;
                alpha = to_255(q->md[3]) << 24;
            }
        }
        if (!known || b[0] != k0 || b[1] != k1 || b[2] != k2) {
            const float *p = (const float *)w.normal, *v = p;
            float sum[3] = { 0, 0, 0 }, nn[3], c[3], nl, l2, k = even;
            known = 1;
            k0 = b[0]; k1 = b[1]; k2 = b[2];
            if (q->norm) {
                if (!proportional) {
                    mul_normal(p, d->m_nrm, nn);
                    v = nn;
                }
                facing(v, v, &l2);
                /* a length that is off by less than 1/65536 shows in no colour */
                if ((DWORD)raw(&l2) - 0x3F7FFF00 > 0x180 && raw(&l2) > 0)
                    k /= sqrtf_(l2);
            }
            for (const struct alight *a = lights; a < end; a++)
                if (facing(p, a->back, &nl)) {
                    nl *= k;
                    add_mul1(sum, a->diffuse, &nl);
                }
            /* c = dark + shine * sum, as whole numbers */
            __asm__ volatile("flds (%2)\n\tfmuls (%3)\n\tflds 4(%2)\n\tfmuls 4(%3)\n\tflds 8(%2)\n\tfmuls 8(%3)\n\t"
                             "fxch %%st(2)\n\tfadds (%1)\n\tfxch %%st(1)\n\tfadds 4(%1)\n\tfxch %%st(2)\n\tfadds 8(%1)\n\t"
                             "fxch %%st(1)\n\tfadds (%4)\n\tfxch %%st(2)\n\tfadds (%4)\n\tfxch %%st(1)\n\tfadds (%4)\n\t"
                             "fxch %%st(2)\n\tfstps (%0)\n\tfstps 4(%0)\n\tfstps 8(%0)"
                             :: "r"(c), "r"(dark), "r"(shine), "r"(sum), "r"(&round) : "memory", "st", "st(1)", "st(2)");
            int cr = raw(&c[0]) - zero, cg = raw(&c[1]) - zero, cb = raw(&c[2]) - zero;
            if ((DWORD)(cr | cg | cb) > 255) {
                /* the bits, not the differences: far below zero these overflow */
                cr = raw(&c[0]) < zero ? 0 : cr > 255 ? 255 : cr;
                cg = raw(&c[1]) < zero ? 0 : cg > 255 ? 255 : cg;
                cb = raw(&c[2]) < zero ? 0 : cb > 255 ? 255 : cb;
            }
            lit = (DWORD)(cr << 16 | cg << 8 | cb) | alpha;
        }
        put(&w, s, q, (const float (*)[4])&d->m_wv, t, lit, 0xFF000000);
    }
}

/* Point lights and highlights, or no light at all */
static __attribute__((noinline)) void shade_simple(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t,
                                                   const struct simple *q)
{
    typedef DWORD __attribute__((may_alias)) word;
    struct walk w = walk_from(s, first, q);
    DWORD alpha = to_255(q->md[3]) << 24;
    float base[3];
    if (q->light) {
        if (!raw(&root_t[0]))
            light_tables();
        dark_side(base, d, q, 1);
    }
    for (struct tlv *e = t + n; t < e; t++) {
        DWORD vd = *(const word *)w.dif, vs = *(const word *)w.spe;
        if (q->light) {
            float nn[3] = { 0, 0, 0 }, sum[3] = { 0, 0, 0 }, spec[3] = { 0, 0, 0 }, c[3];
            if (s->normal) {
                mul_normal((const float *)w.normal, d->m_nrm, nn);
                if (q->norm)
                    unit_normal(nn);
            }
            add_lights(sum, spec, d, (const float *)w.pos, nn, &q->hi);
            if (q->from_v1)
                unpack(vd, q->cd);
            if (q->from_v2)
                unpack(vs, q->cs);
            if (q->from_v1 | q->from_v2) {
                dark_side(base, d, q, 1);
                alpha = to_255(q->md[3]) << 24;
            }
            add_mul3(c, base, q->md, sum);
            vd = to_color3(c) | alpha;
            vs = 0xFF000000;
            if (q->hi.on) {
                c[0] = q->ms[0] * spec[0]; c[1] = q->ms[1] * spec[1]; c[2] = q->ms[2] * spec[2];
                vs |= to_color3(c);
            }
        } else if (!s->specular)
            vs = 0;
        put(&w, s, q, (const float (*)[4])&d->m_wv, t, vd, vs);
    }
}

/* Colours, fog and texture coordinates */
static void shade_single(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, int light)
{
    const float (*wv)[4] = (const float (*)[4])&d->m_wv;
    const DWORD *rs = d->rs;
    struct texout to[2];
    int tneed = texout_setup(d, s, to);
    int sets_as_given = 1;              /* stage n takes set n as it is */
    for (int st = 0; st < 2 && !d->sets_given; st++)
        if (to[st].gen || to[st].m || (d->tss[st][D3DTSS_TEXCOORDINDEX] & 0xFFFF) != (DWORD)st)
            sets_as_given = 0;
    /* and both sets are missing or have two numbers */
    typedef DWORD __attribute__((may_alias)) word;
    static const DWORD no_uv[2];
    const BYTE *uv0 = (const BYTE *)no_uv, *uv1 = uv0;
    DWORD uv0_s = 0, uv1_s = 0;
    if (s->ntex > 0)
        uv0 = s->tex[0] + first * (uv0_s = s->tex_s[0]);
    if (s->ntex > 1)
        uv1 = s->tex[1] + first * (uv1_s = s->tex_s[1]);
    int plain_tex = sets_as_given && (s->ntex < 1 || s->tex_dim[0] > 1) && (s->ntex < 2 || s->tex_dim[1] > 1);
    int nb = d->nblend;
    int fog = rs[D3DRENDERSTATE_FOGENABLE] && rs[D3DRENDERSTATE_FOGVERTEXMODE] != D3DFOG_NONE &&
              rs[D3DRENDERSTATE_FOGTABLEMODE] == D3DFOG_NONE;
    int range_fog = rs[D3DRENDERSTATE_RANGEFOGENABLE];
    float fog_start = as_float(rs[D3DRENDERSTATE_FOGSTART]), fog_end = as_float(rs[D3DRENDERSTATE_FOGEND]);
    float fog_dens = as_float(rs[D3DRENDERSTATE_FOGDENSITY]);
    int fog_linear = rs[D3DRENDERSTATE_FOGVERTEXMODE] == D3DFOG_LINEAR && fog_end != fog_start;
    float fog_range = fog_end - fog_start;
    /* material sources */
    int cv = rs[D3DRENDERSTATE_COLORVERTEX] && d->ver == 7;        /* before DirectX 7 lit vertices take the material only */
    int src_d = cv ? (int)rs[D3DRENDERSTATE_DIFFUSEMATERIALSOURCE] : 0;
    int src_s = cv ? (int)rs[D3DRENDERSTATE_SPECULARMATERIALSOURCE] : 0;
    int src_a = cv ? (int)rs[D3DRENDERSTATE_AMBIENTMATERIALSOURCE] : 0;
    int src_e = cv ? (int)rs[D3DRENDERSTATE_EMISSIVEMATERIALSOURCE] : 0;
    float cd[4], cs[4];                 /* the vertex's two colours */
    int from_v1 = 0, from_v2 = 0;
    const float *md = material_source(src_d, s, &d->mat.diffuse, cd, cs, &from_v1, &from_v2);
    const float *ms = material_source(src_s, s, &d->mat.specular, cd, cs, &from_v1, &from_v2);
    const float *ma = material_source(src_a, s, &d->mat.ambient, cd, cs, &from_v1, &from_v2);
    const float *me = material_source(src_e, s, &d->mat.emissive, cd, cs, &from_v1, &from_v2);
    int spec_on = rs[D3DRENDERSTATE_SPECULARENABLE] && d->mat.power > 0;
    int local = rs[D3DRENDERSTATE_LOCALVIEWER];
    int norm = rs[D3DRENDERSTATE_NORMALIZENORMALS];
    float amb[4];
    unpack(rs[D3DRENDERSTATE_AMBIENT], amb);
    if (d->drv->color_model == D3DCOLOR_MONO)
        mono3(amb);
    int need_pc = fog || tneed || nb > 1 || (light && local && spec_on);
    for (int i = 0; light && i < d->nactive; i++)
        need_pc |= d->alights[i].type != D3DLIGHT_DIRECTIONAL;
    int easy = 1, points = 0;    /* the lights are for shade_simple */
    for (int i = 0; light && i < d->nactive; i++)
        if (d->alights[i].type != D3DLIGHT_DIRECTIONAL) {
            points = 1;
            easy &= d->alights[i].type == D3DLIGHT_POINT && !d->alights[i].ambient_on;
        }
    if (plain_tex && !tneed && nb <= 1 && (!light || easy) && (!fog || (fog_linear && !range_fog))) {
        struct simple q = { md, ma, me, ms, cd, cs, from_v1, from_v2, norm, light, points, fog, { d->mat.power, spec_on && light, local }, amb,
                            fog_end, fog_range, uv0, uv1, uv0_s, uv1_s };
        (light && !points && !q.hi.on ? shade_far : shade_simple)(d, s, first, n, t, &q);
        return;
    }
    DWORD alpha = to_255(md[3]) << 24;  /* unless it is the vertex's */
    int need_n = (light || (tneed & 2)) && s->normal;
    float pc[3] = { 0, 0, 0 }, nn[3] = { 0, 0, 0 }, bw[4];
    for (DWORD k = first; k < first + n; k++, t++) {
        DWORD vd = s->diffuse ? rd32(s->diffuse + k * s->diffuse_s) : 0xFFFFFFFF;
        DWORD vs = s->specular ? rd32(s->specular + k * s->specular_s) : 0;
        if (need_pc) {
            const float *p = (const float *)(s->pos + k * s->pos_s);
            if (nb > 1)
                blend_position(d, s, p, pc, bw);
            else
                mul_row3(p, wv, pc);
        }
        if (need_n) {
            const float *q = (const float *)(s->normal + k * s->normal_s);
            if (nb > 1) {
                nn[0] = nn[1] = nn[2] = 0;
                for (int b = 0; b < nb; b++)
                    for (int j = 0; j < 3; j++)
                        nn[j] += bw[b] * (q[0] * d->m_nrmn[b][0][j] + q[1] * d->m_nrmn[b][1][j] +
                                          q[2] * d->m_nrmn[b][2][j]);
            } else
                mul_normal(q, d->m_nrm, nn);
            if (norm || (tneed & 2))
                unit_normal(nn);
        }
        if (light) {
            if (from_v1)
                unpack(vd, cd);
            if (from_v2)
                unpack(vs, cs);
            float view[3] = { 0, 0, -1 };
            if (local && spec_on)
                to_length(view, pc, -1);
            struct sums l;
            light_vertex(d, pc, nn, view, spec_on, &l);
            float r = me[0] + ma[0] * (amb[0] + l.a[0]) + md[0] * l.d[0];
            float g = me[1] + ma[1] * (amb[1] + l.a[1]) + md[1] * l.d[1];
            float b = me[2] + ma[2] * (amb[2] + l.a[2]) + md[2] * l.d[2];
            vd = to_color(r, g, b) | (md == &d->mat.diffuse.r ? alpha : to_255(md[3]) << 24);
            vs = spec_on ? to_color(ms[0] * l.s[0], ms[1] * l.s[1], ms[2] * l.s[2]) | 0xFF000000 : 0xFF000000;
        } else if (!s->specular)
            vs = 0;                     /* also where the fog is not from here */
        if (fog) {
            float dist = range_fog ? sqrtf_(dot3(pc, pc)) : pc[2];
            float f = fog_linear ? (fog_end - dist) / fog_range
                                 : fog_factor(rs[D3DRENDERSTATE_FOGVERTEXMODE], fog_start, fog_end, fog_dens, dist);
            vs = (vs & 0xFFFFFF) | to_255(f) << 24;
        }
        t->diffuse = vd;
        t->specular = vs;
        if (plain_tex) {
            const word *a = (const word *)uv0, *b = (const word *)uv1;
            word *o = (word *)&t->u0;
            o[0] = a[0]; o[1] = a[1]; o[2] = b[0]; o[3] = b[1];
            uv0 += uv0_s;
            uv1 += uv1_s;
        } else if (sets_as_given)
            plain_uv(t, s, k);
        else {
            texout_vertex(&to[0], s, k, pc, nn, local, &t->u0, &t->v0);
            texout_vertex(&to[1], s, k, pc, nn, local, &t->u1, &t->v1);
        }
    }
}

/* the clip bits that all the vertices share: with any, nothing is seen */
DWORD geom_transform(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes)
{
    WORD cw = fpu_single();
    DWORD r = transform_single(d, s, first, n, out, codes);
    fpu_back(cw);
    return r;
}

void geom_shade(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, int light)
{
    WORD cw = fpu_single();
    shade_single(d, s, first, n, out, light);
    fpu_back(cw);
}

DWORD geom_process(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes, int light)
{
    DWORD r = geom_transform(d, s, first, n, out, codes);
    geom_shade(d, s, first, n, out, light);
    return r;
}

/* ------------------------------------------------------------ clipping */

/* a vertex still in clip space (code != 0) or already on the screen */
struct cv {
    float x, y, z, w;
    DWORD col[2];                       /* diffuse, specular */
    float u0, v0, u1, v1;
};

/* a vertex that geom_process left in clip space, wherever it lands */
static void to_screen_single(struct device *d, struct tlv *t)
{
    float iw = t->rhw != 0 ? 1.0f / t->rhw : 2097152.0f;        /* in the eye's plane 2^21, as SE */
    t->x = (t->x + t->rhw) * iw * d->vp_scale[0] + d->vp_low[0];
    t->y = (t->y + t->rhw) * iw * d->vp_scale[1] + d->vp_low[1];
    t->z = t->z * iw * d->vp_scale[2] + d->vp_off[2];
    t->rhw = iw;
}

void geom_to_screen(struct device *d, struct tlv *t)
{
    WORD cw = fpu_single();
    to_screen_single(d, t);
    fpu_back(cw);
}

/* the clip codes of a vertex on the screen; depth: with a depth buffer */
WORD geom_screen_code(const struct tlv *t, const struct rectf *r, int depth)
{
    return (WORD)((t->x < r->left ? C_LEFT : 0) | (t->x > r->right ? C_RIGHT : 0) | (t->y < r->top ? C_TOP : 0) |
                  (t->y > r->bottom ? C_BOTTOM : 0) | (depth && t->z < 0 ? C_FRONT : 0) | (depth && t->z >= 1 ? C_BACK : 0));
}

static void to_cv(struct device *d, const struct tlv *t, WORD code, struct cv *o)
{
    if (code && !d->tl_screen) {
        o->x = t->x + t->rhw; o->y = t->y + t->rhw; o->z = t->z; o->w = t->rhw;
    } else {
        /* back from the screen to clip space */
        float w = 1.0f / t->rhw;
        o->w = w;
        o->x = (t->x - d->vp_low[0]) / d->vp_scale[0] * w;
        o->y = (t->y - d->vp_low[1]) / d->vp_scale[1] * w;
        o->z = d->vp_scale[2] ? (t->z - d->vp_off[2]) / d->vp_scale[2] * w : 0;
    }
    o->col[0] = t->diffuse;
    o->col[1] = t->specular;
    o->u0 = t->u0; o->v0 = t->v0; o->u1 = t->u1; o->v1 = t->v1;
}

static void from_cv(struct device *d, const struct cv *c, struct tlv *t)
{
    float iw = c->w > 1e-20f ? 1.0f / c->w : 1e20f;
    t->x = c->x * iw * d->vp_scale[0] + d->vp_low[0];
    t->y = c->y * iw * d->vp_scale[1] + d->vp_low[1];
    if (d->drv->display) {
        /* A program can write over the vertices of a buffer, and their clip
         * codes stay: what is still outside then is drawn at the edge
         * (D3DPROBE, "buffer written outside"). */
        t->x = clampf(t->x, d->edge[0] * d->vp_scale[0] + d->vp_off[0], d->edge[1] * d->vp_scale[0] + d->vp_off[0]);
        t->y = clampf(t->y, d->edge[3] * d->vp_scale[1] + d->vp_off[1], d->edge[2] * d->vp_scale[1] + d->vp_off[1]);
    }
    t->z = (d->tl_screen ? c->z * iw : clampf(c->z * iw, 0, 1)) * d->vp_scale[2] + d->vp_off[2];
    t->rhw = iw;
    t->diffuse = c->col[0];
    t->specular = c->col[1];
    t->u0 = c->u0; t->v0 = c->v0; t->u1 = c->u1; t->v1 = c->v1;
}

static float plane_dist(const struct device *d, const struct cv *v, int p)
{
    if (p >= 6) {
        const float *pl = d->uplane[p - 6];
        return (v->x - v->w) * pl[0] + (v->y - v->w) * pl[1] + v->z * pl[2] + v->w * pl[3];
    }
    switch (p) {
    case 0: return v->x - (d->edge[0] + 1) * v->w;    /* left */
    case 1: return (d->edge[1] + 1) * v->w - v->x;    /* right */
    case 2: return (d->edge[3] + 1) * v->w - v->y;    /* top */
    case 3: return v->y - (d->edge[2] + 1) * v->w;    /* bottom */
    case 4: return v->z;                    /* front */
    default: return v->w - v->z;            /* back */
    }
}

/* (int)f for |f| < 2^23, without two changes of the FPU's rounding mode */
static inline int cut(float f)
{
    DWORD v = ((union { float f; DWORD v; }){ f }).v;
    int e = 150 - (int)(v >> 23 & 255);
    int m = e > 31 ? 0 : (int)(((v & 0x7FFFFF) | 0x800000) >> e);
    return (int)v < 0 ? -m : m;
}

/* Windows 98 SE cuts the colour to whole steps at every plane */
static DWORD lerp_color(DWORD a, DWORD b, float t)
{
    if (a == b)
        return a;
    DWORD c = 0;
    for (int i = 0; i < 32; i += 8) {
        int va = (int)(a >> i & 255), vb = (int)(b >> i & 255);
        if (va != vb)
            va = cut((float)va + (float)(vb - va) * t);
        c |= (DWORD)(va & 255) << i;
    }
    return c;
}

static void lerp(struct cv *o, const struct cv *a, const struct cv *b, float t)
{
#define LERP(m) o->m = a->m + (b->m - a->m) * t
    LERP(x); LERP(y); LERP(z); LERP(w);
    LERP(u0); LERP(v0); LERP(u1); LERP(v1);
#undef LERP
    o->col[0] = lerp_color(a->col[0], b->col[0], t);
    o->col[1] = lerp_color(a->col[1], b->col[1], t);
}

/* The order of the planes and of the vertices, and the cut colours, are
 * those of Windows 98 SE: a fan of other triangles, or other roundings,
 * give other pixels (D3DPROBE, "outside", "clipped" and "far slope").
 * Each plane takes the edges from the first one on and emits the point on
 * the plane and the end of the edge; the next plane, and the result,
 * begin with the last two of these vertices. A plane that has nothing
 * beyond it any more is left out: it does not turn the order. */
static int clip_tri_single(struct device *d, struct tlv *in[3], const WORD codes[3], struct tlv *out, int max)
{
    static const BYTE order[6] = { 4, 5, 0, 1, 3, 2 };  /* front, back, left, right, bottom, top */
    struct cv buf[2][20];                /* 3 vertices, one more per plane */
    int n = 3, cur = 0, first = 0;
    for (int i = 0; i < 3; i++)
        to_cv(d, in[i], codes[i], &buf[0][i]);
    WORD all = codes[0] | codes[1] | codes[2];
    for (int k = 0; k < 6 + d->nuplanes && n >= 3; k++) {
        int p = k < 6 ? order[k] : k;
        if (!(all & (1 << p)))
            continue;
        struct cv *src = buf[cur], *dst = buf[cur ^ 1];
        float dist[20];
        int m = 0, beyond = 0;
        for (int i = 0; i < n; i++) {
            dist[i] = plane_dist(d, &src[i], p) + 0.0f;         /* + 0 makes -0 inside */
            /* on the screen z = 1 is outside, as in geom_screen_code */
            beyond |= bits(dist[i]) < 0 || (!bits(dist[i]) && p == 5 && d->tl_screen);
        }
        if (!beyond)
            continue;
        struct cv *a, *b = &src[first];
        for (int i = 0; i < n && m < 19; i++) {
            a = b;
            b = b == &src[n - 1] ? src : b + 1;
            float da = dist[a - src], db = dist[b - src];
            if ((bits(da) ^ bits(db)) < 0) {
                struct cv *c = &dst[m++];
                /* from the vertex inside to the one outside, as SE: the
                 * other way the colour can be cut one step lower */
                if (bits(da) >= 0)
                    lerp(c, a, b, da / (da - db));
                else
                    lerp(c, b, a, db / (db - da));
                /* on the plane, not a rounding beside it */
                switch (p) {
                case 0: c->x = (d->edge[0] + 1) * c->w; break;
                case 1: c->x = (d->edge[1] + 1) * c->w; break;
                case 2: c->y = (d->edge[3] + 1) * c->w; break;
                case 3: c->y = (d->edge[2] + 1) * c->w; break;
                case 4: c->z = 0; break;
                case 5: c->z = c->w; break;
                }
            }
            if (bits(db) >= 0)
                dst[m++] = *b;
        }
        n = m;
        first = n > 2 ? n - 2 : 0;
        cur ^= 1;
    }
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++)
        from_cv(d, &buf[cur][first + i < n ? first + i : first + i - n], &out[i]);
    return n;
}

int geom_clip_tri(struct device *d, struct tlv *in[3], const WORD codes[3], struct tlv *out, int max)
{
    WORD cw = fpu_single();
    int r = clip_tri_single(d, in, codes, out, max);
    fpu_back(cw);
    return r;
}

static void clip_line_single(struct device *d, struct tlv *ta, struct tlv *tb, WORD ca, WORD cb, struct tlv *out, int *n)
{
    struct cv a, b;
    to_cv(d, ta, ca, &a);
    to_cv(d, tb, cb, &b);
    float t0 = 0, t1 = 1;
    for (int p = 0; p < 6 + d->nuplanes; p++) {
        if (!((ca | cb) & (1 << p)))
            continue;
        float da = plane_dist(d, &a, p), db = plane_dist(d, &b, p);
        if (da < 0 && db < 0) {
            *n = 0;
            return;
        }
        if (da < 0) {
            float t = da / (da - db);
            if (t > t0) t0 = t;
        } else if (db < 0) {
            float t = da / (da - db);
            if (t < t1) t1 = t;
        }
    }
    if (t0 > t1) {
        *n = 0;
        return;
    }
    struct cv a2, b2;
    lerp(&a2, &a, &b, t0);
    lerp(&b2, &a, &b, t1);
    from_cv(d, &a2, &out[0]);
    from_cv(d, &b2, &out[1]);
    *n = 2;
}

void geom_clip_line(struct device *d, struct tlv *ta, struct tlv *tb, WORD ca, WORD cb, struct tlv *out, int *n)
{
    WORD cw = fpu_single();
    clip_line_single(d, ta, tb, ca, cb, out, n);
    fpu_back(cw);
}
