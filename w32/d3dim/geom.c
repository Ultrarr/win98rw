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
 * exactly. Colours and lighting are in light.c.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but every vertex goes through here */
#include "geom.h"

/* the bits in transform_single's order */
#define C_LEFT 1
#define C_RIGHT 2
#define C_TOP 4
#define C_BOTTOM 8
#define C_FRONT 16
#define C_BACK 32
#define C_USER0 64                      /* user clip plane i: C_USER0 << i */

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
}

/* d = a * b; d may be one of the two */
void mat_mul(D3DMATRIX *d, const D3DMATRIX *a, const D3DMATRIX *b)
{
    float r[4][4];
    for (int i = 0; i < 4; i++)
        __asm__ volatile(MUL("0", "0") MUL("0", "4") MUL("0", "8") MUL("0", "12")
                         MUL("4", "16") MUL("4", "20") MUL("4", "24") MUL("4", "28") ADD4
                         MUL("8", "32") MUL("8", "36") MUL("8", "40") MUL("8", "44") ADD4
                         MUL("12", "48") MUL("12", "52") MUL("12", "56") MUL("12", "60") ADD4
                         "fxch %%st(3)\n\tfstps (%2)\n\tfxch %%st(1)\n\tfstps 4(%2)\n\tfstps 8(%2)\n\tfstps 12(%2)"
                         :: "r"((const float *)a + i * 4), "r"(b), "r"(r[i]) : FPU_CLOBBER);
    memcpy(d, r, sizeof r);
}
#undef ADD4

/* o = the point p by m */
void mat_point(const D3DMATRIX *m, const float *p, float *o) { mul_row4(p, (const float (*)[4])m, o); }

static void viewport_fixup(struct device *d, D3DMATRIX *f)
{
    mat_identity(f);
    struct viewport *v = d->ver < 7 ? d->cur_vp : NULL;
    if (!v || !v->set)
        return;
    float (*m)[4] = (float (*)[4])f;
    const D3DVIEWPORT2 *p = &v->map;
    if (!vp_maps(p))                    /* none has been set that does */
        return;
    float cw = p->dvClipWidth, ch = p->dvClipHeight, dz = p->dvMaxZ - p->dvMinZ;
    m[0][0] = 2 / cw;
    m[3][0] = -2 * p->dvClipX / cw - 1;
    m[1][1] = 2 / ch;
    m[3][1] = 1 - 2 * p->dvClipY / ch;
    m[2][2] = 1 / dz;
    m[3][2] = -p->dvMinZ / dz;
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

/* what the world matrix takes part in */
static void world_update(struct device *d)
{
    mat_mul(&d->m_wv, &d->world, &d->view);
    mat_mul(&d->m_clip, &d->m_wv, &d->m_pf);
    d->normals = 0;
}

void normals_update(struct device *d)
{
    d->normals = 1;
    if (!mat_invert3(d->m_nrm, &d->m_wv)) {
        memset(d->m_nrm, 0, sizeof d->m_nrm);
        d->m_nrm[0][0] = d->m_nrm[1][1] = d->m_nrm[2][2] = 1;
    }
}

void geom_update(struct device *d)
{
    material_now(d);
    if ((d->dirty & (DIRTY_XFORM | DIRTY_VP)) || ((d->dirty & DIRTY_WORLD) && d->nblend > 1)) {
        D3DMATRIX f;
        viewport_fixup(d, &f);
        mat_mul(&d->m_pf, &d->proj, &f);
        world_update(d);
        /* vertex blending: one matrix more than weights (DirectX 7 only) */
        DWORD vb = d->ver == 7 ? d->rs[D3DRENDERSTATE_VERTEXBLEND] : 0;
        d->nblend = vb >= D3DVBLEND_1WEIGHT && vb <= D3DVBLEND_3WEIGHTS ? (int)vb + 1 : 1;
        if (d->nblend > 1) {
            normals_update(d);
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
        d->vp_scale[2] = (d->vp.dvMaxZ < 1 ? d->vp.dvMaxZ : 1) - d->vp.dvMinZ;   /* see d7_SetViewport */
        if (d->vp_scale[2] < 0)
            d->vp_scale[2] = 0;
        d->vp_off[2] = d->vp.dvMinZ;
        /* The software rasterizer clips x and y far outside, a display
         * driver at the guard band that it names (Savage4), else at the
         * viewport: adding the viewport centre to a wide guard can
         * overflow the Rage Pro's signed quarter-pixel coordinates. */
        struct rectf r;
        float big = hw > hh ? hw : hh, wide = big > 0 ? clampf(8000.0f / big, 1, 64) : 1;
        d->edge[0] = d->edge[2] = d->drv->display ? -1 : -wide;
        d->edge[1] = d->edge[3] = d->drv->display ? 1 : wide;
        int bound = geom_guard(d, &r);
        if (!bound && d->drv->display && viewport_over(d)) {
            RECT on = viewport_drawn(d);
            r = (struct rectf){ (float)on.left, (float)on.top, (float)on.right, (float)on.bottom };
            bound = 1;
        }
        if (big > 0 && bound) {
            d->edge[0] = (r.left - d->vp_off[0]) / d->vp_scale[0];
            d->edge[1] = (r.right - d->vp_off[0]) / d->vp_scale[0];
            d->edge[2] = (r.bottom - d->vp_off[1]) / d->vp_scale[1];
            d->edge[3] = (r.top - d->vp_off[1]) / d->vp_scale[1];
        }
        const float *e = d->edge;
        d->xform = (struct xform){
            .m = (const float (*)[4])(d->nblend > 1 ? &d->m_pf : &d->m_clip),
            .k = { d->vp_scale[0], d->vp_scale[1], d->vp_scale[2], d->vp_low[0], d->vp_low[1], d->vp_off[2] },
            .easy = e[0] <= -1 && e[1] >= 1 && e[2] <= -1 && e[3] >= 1 && !d->nuplanes,
            .plain = e[0] == -1 && e[1] == 1 && e[2] == -1 && e[3] == 1 && !d->nuplanes,
        };
    } else if (d->dirty & DIRTY_WORLD) {
        world_update(d);                /* the usual change, one for each object of a scene */
    }
    if (d->dirty & DIRTY_LIGHTS)
        lights_update(d);
    if (d->dirty & (DIRTY_LIGHTS | DIRTY_SHADE | DIRTY_XFORM))
        d->shade.fvf = 0;
    if (d->dirty)
        d->turned = 0;
    if (d->dirty & ~(DIRTY_WORLD | DIRTY_VP))
        d->coloured = 0;
    d->dirty = 0;
}

#define SIGN(f, to) ((DWORD)bits(f) >> 31 << (to))

/* the position in camera space of a vertex with nb matrices, and the
 * weight of each */
void blend_position(const struct device *d, const struct vsrc *s, const float *p, float pc[3], float bw[4])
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

/* The clip code of a vertex in clip space. plain: the sides are the
 * viewport's, and the signs of w - |x| and so on show without the FPU */
static DWORD clip_code(const struct device *d, const struct tlv *t, int plain)
{
    typedef DWORD __attribute__((may_alias)) word;
    const word *b = (const word *)t;
    if (plain && (int)b[3] > 0) {
        DWORD w = b[3], c = 0;
        if ((b[0] & 0x7FFFFFFF) > w)
            c = (int)b[0] < 0 ? C_LEFT : C_RIGHT;
        if ((b[1] & 0x7FFFFFFF) > w)
            c |= (int)b[1] < 0 ? C_BOTTOM : C_TOP;
        if ((int)b[2] > (int)w)
            c |= C_BACK;
        else if (b[2] > 0x80000000)
            c |= C_FRONT;
        if (c)
            return c;
    }
    float cx = t->x, cy = t->y, cz = t->z, cw = t->rhw;
    /* a side's bit is the sign of the distance; + 0 makes -0 inside */
    DWORD c = SIGN(cx - d->edge[0] * cw, 0) | SIGN(d->edge[1] * cw - cx, 1) | SIGN(d->edge[3] * cw - cy, 2) |
              SIGN(cy - d->edge[2] * cw, 3) | SIGN(cz + 0.0f, 4) | SIGN(cw - cz, 5);
    for (int u = 0; u < d->nuplanes; u++) {
        const float *pl = d->uplane[u];
        if (cx * pl[0] + cy * pl[1] + cz * pl[2] + cw * pl[3] < 0)
            c |= C_USER0 << u;
    }
    return c;
}

/* A vertex that is not plainly inside: its code; on the screen without one.
 * It divides again: a division under way over a call would be stored first,
 * for every vertex, and nothing else could be done meanwhile. */
DWORD place_edge(const struct device *d, struct tlv *t, const struct xform *x)
{
    DWORD c = clip_code(d, t, x->plain);
    if (!c)
        to_viewport(t, 1.0f / t->rhw, x->k);
    return c;
}

/* Positions and clip codes. A vertex with a code stays in clip space in
 * x/y/z/rhw: the screen mapping needs w > 0, and comes after the clipping.
 * While the FPU divides for one vertex, its texture coordinates and, when
 * there is no light, its colours are copied: a loop for each of the usual
 * vertices (carry, CARRY_*). All of them have their elements at the same
 * distance from the position in every vertex. */
typedef DWORD __attribute__((may_alias)) word;
#define AT(e) ((const word *)(pos + (ptrdiff_t)(e)))
static inline __attribute__((always_inline)) DWORD transform_loop(const struct device *d, const struct vsrc *s, DWORD first, DWORD n,
                            struct tlv *t, WORD *codes, const struct xform *x, const int carry)
{
    const BYTE *pos = s->pos + first * s->pos_s;
    const ptrdiff_t uv0 = s->tex[0] - s->pos, uv1 = s->tex[1] - s->pos, dif = s->diffuse - s->pos, spe = s->specular - s->pos;
    DWORD and_ = 0xFFFF;
    for (WORD *end = codes + n; codes < end; codes++) {
        float iw;
        mul_row4((const float *)pos, x->m, &t->x);
        __asm__ volatile("fld1\n\tfdivs %1" : "=t"(iw) : "m"(t->rhw));
        word *o = (word *)t;
        if (carry & CARRY_UV0) {
            DWORD a = AT(uv0)[0], b = AT(uv0)[1];
            o[6] = a; o[7] = b;
        }
        if (carry & CARRY_UV1) {
            DWORD a = AT(uv1)[0], b = AT(uv1)[1];
            o[8] = a; o[9] = b;
        } else if (carry)
            o[8] = o[9] = 0;
        if (carry & CARRY_DIFFUSE)
            o[4] = *AT(dif);
        if (carry & CARRY_SPECULAR)
            o[5] = *AT(spe);
        else if (carry & CARRY_DIFFUSE)
            o[5] = 0;
        /* no side lies inside the viewport (easy): -w <= x, y <= w and 0 <= z <= w is
         * enough. Twice a float's bits, as whole numbers, are twice those of |x| */
        DWORD w = o[3];
        if (x->easy && (int)w > 0 && o[0] * 2 <= w * 2 && o[1] * 2 <= w * 2 && o[2] <= w) {
            *codes = 0;
            and_ = 0;
            to_viewport(t, iw, x->k);
        } else {
            DWORD c = place_edge(d, t, x);
            *codes = (WORD)c;
            and_ &= c;
        }
        pos += s->pos_s;
        t++;
    }
    return and_;
}
#undef AT

#define LOOP(c) case c: return transform_loop(d, s, first, n, t, codes, x, c)
static DWORD transform_x87(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, WORD *codes,
                           const struct xform *x, int carry)
{
    switch (carry) {
    LOOP(CARRY_UV0);
    LOOP(CARRY_UV0 | CARRY_UV1);
    LOOP(CARRY_UV0 | CARRY_DIFFUSE);
    LOOP(CARRY_UV0 | CARRY_DIFFUSE | CARRY_SPECULAR);
    LOOP(CARRY_UV0 | CARRY_UV1 | CARRY_DIFFUSE);
    LOOP(CARRY_UV0 | CARRY_UV1 | CARRY_DIFFUSE | CARRY_SPECULAR);
    default: return transform_loop(d, s, first, n, t, codes, x, 0);
    }
}
#undef LOOP

/* the same with the positions in several world matrices */
static DWORD transform_blend(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, WORD *codes,
                             const struct xform *x)
{
    float pc[AT_ONCE][3], bw[4];
    struct vsrc in_view = { .pos = (const BYTE *)pc, .pos_s = sizeof *pc };
    DWORD and_ = 0xFFFF;
    for (DWORD part; n; n -= part, first += part, codes += part, t += part) {
        part = n < AT_ONCE ? n : AT_ONCE;
        for (DWORD i = 0; i < part; i++)
            blend_position(d, s, (const float *)(s->pos + (first + i) * s->pos_s), pc[i], bw);
        and_ &= (cpu_sse && x->easy && part > 3 ? transform_sse : transform_x87)(d, &in_view, 0, part, t, codes, x, 0);
    }
    return and_;
}

/* the clip bits that all the vertices share: with any, nothing is seen */
DWORD geom_transform(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes, int light)
{
    if (!n)
        return 0;
    WORD cw = fpu_single();
    const struct xform *x = &d->xform;
    int carry = geom_shading(d, s, light);
    DWORD r = d->nblend > 1 ? transform_blend(d, s, first, n, out, codes, x) :
              (cpu_sse && x->easy && n > 3 ? transform_sse : transform_x87)(d, s, first, n, out, codes, x, carry);
    fpu_back(cw);
    return r;
}

DWORD geom_process(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes, int light)
{
    DWORD r = geom_transform(d, s, first, n, out, codes, light);
    geom_shade(d, s, first, n, out, light);
    return r;
}

/* The vertices of a draw into d->tl: in parts, whose vertices are still in
 * the processor's cache for the light. As long as all are outside one plane
 * the light waits; when it stays so, it is only needed for a draw without
 * clipping (always). Returns the clip bits that all of them share. */
DWORD geom_draw(struct device *d, const struct vsrc *s, DWORD n, int light, DWORD always)
{
    DWORD and_ = 0xFFFF, lit = 0;
    for (DWORD at = 0, part; at < n; at += part) {
        part = n - at < 64 ? n - at : 64;
        and_ &= geom_transform(d, s, at, part, d->tl + at, d->clipc + at, light);
        if (!and_) {
            geom_shade(d, s, lit, at + part - lit, d->tl + lit, light);
            lit = at + part;
        }
    }
    if (always && lit < n)
        geom_shade(d, s, lit, n - lit, d->tl + lit, light);
    return n ? and_ : 0;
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
