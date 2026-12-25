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
#include "d3di.h"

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

/* v scaled to the length len into o (may be v); a zero v leaves o alone */
static inline void to_length(float o[3], const float v[3], float len)
{
    float l2 = dot3(v, v);
    if (l2 > 0) {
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

void geom_update(struct device *d)
{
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

static inline DWORD rd32(const BYTE *p) { DWORD v; memcpy(&v, p, 4); return v; }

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

static DWORD process_single(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes, int light)
{
    const float (*m)[4] = (const float (*)[4])&d->m_clip;
    const float (*wv)[4] = (const float (*)[4])&d->m_wv;
    const DWORD *rs = d->rs;
    const float *e = d->edge;
    DWORD and_ = 0xFFFF;
    struct texout to[2];
    int tneed = texout_setup(d, s, to);
    int plain_tex = 1;                  /* stage n takes set n as it is */
    for (int st = 0; st < 2 && !d->sets_given; st++)
        if (to[st].gen || to[st].m || (d->tss[st][D3DTSS_TEXCOORDINDEX] & 0xFFFF) != (DWORD)st)
            plain_tex = 0;
    int nb = d->nblend;
    DWORD posf = s->fvf & D3DFVF_POSITION_MASK;
    int nw = nb > 1 && posf >= D3DFVF_XYZB1 && posf <= D3DFVF_XYZB5 ? (int)((posf - D3DFVF_XYZB1) / 2 + 1) : 0;
    const float (*pf)[4] = (const float (*)[4])&d->m_pf;
    int fog = rs[D3DRENDERSTATE_FOGENABLE] && rs[D3DRENDERSTATE_FOGVERTEXMODE] != D3DFOG_NONE &&
              rs[D3DRENDERSTATE_FOGTABLEMODE] == D3DFOG_NONE;
    int range_fog = rs[D3DRENDERSTATE_RANGEFOGENABLE];
    float fog_start = as_float(rs[D3DRENDERSTATE_FOGSTART]), fog_end = as_float(rs[D3DRENDERSTATE_FOGEND]);
    float fog_dens = as_float(rs[D3DRENDERSTATE_FOGDENSITY]);
    /* material sources */
    int cv = rs[D3DRENDERSTATE_COLORVERTEX] && d->ver == 7;        /* before DirectX 7 lit vertices take the material only */
    int src_d = cv ? (int)rs[D3DRENDERSTATE_DIFFUSEMATERIALSOURCE] : 0;
    int src_s = cv ? (int)rs[D3DRENDERSTATE_SPECULARMATERIALSOURCE] : 0;
    int src_a = cv ? (int)rs[D3DRENDERSTATE_AMBIENTMATERIALSOURCE] : 0;
    int src_e = cv ? (int)rs[D3DRENDERSTATE_EMISSIVEMATERIALSOURCE] : 0;
    int spec_on = rs[D3DRENDERSTATE_SPECULARENABLE] && d->mat.power > 0;
    int local = rs[D3DRENDERSTATE_LOCALVIEWER];
    int norm = rs[D3DRENDERSTATE_NORMALIZENORMALS];
    float amb[4];
    unpack(rs[D3DRENDERSTATE_AMBIENT], amb);
    if (d->drv->color_model == D3DCOLOR_MONO)
        mono3(amb);

    for (DWORD i = 0; i < n; i++) {
        DWORD k = first + i;
        const float *p = (const float *)(s->pos + k * s->pos_s);
        float x = p[0], y = p[1], z = p[2];
        float cx, cy, cz, cw;
        float pc[3] = { 0, 0, 0 }, nn[3] = { 0, 0, 0 };
        int have_pc = 0;
        float bw[4];
        if (nb > 1) {
            /* blended: camera-space position, the weights' sum of each matrix's */
            float rest = 1;
            for (int b = 0; b < nb - 1; b++) {
                bw[b] = b < nw ? p[3 + b] : 0;
                rest -= bw[b];
            }
            bw[nb - 1] = rest;
            for (int b = 0; b < nb; b++) {
                const float (*w)[4] = (const float (*)[4])&d->m_wvn[b];
                for (int j = 0; j < 3; j++)
                    pc[j] += bw[b] * ROW(w, x, y, z, j);
            }
            have_pc = 1;
            cx = ROW(pf, pc[0], pc[1], pc[2], 0);
            cy = ROW(pf, pc[0], pc[1], pc[2], 1);
            cz = ROW(pf, pc[0], pc[1], pc[2], 2);
            cw = ROW(pf, pc[0], pc[1], pc[2], 3);
        } else {
            cx = ROW(m, x, y, z, 0);
            cy = ROW(m, x, y, z, 1);
            cz = ROW(m, x, y, z, 2);
            cw = ROW(m, x, y, z, 3);
        }
        struct tlv *t = &out[i];
        WORD c = 0;
        for (int u = 0; u < d->nuplanes; u++) {
            const float *pl = d->uplane[u];
            if (cx * pl[0] + cy * pl[1] + cz * pl[2] + cw * pl[3] < 0)
                c |= (WORD)(C_USER0 << u);
        }
        if (cx < e[0] * cw) c |= C_LEFT;
        if (cx > e[1] * cw) c |= C_RIGHT;
        if (cy > e[3] * cw) c |= C_TOP;
        if (cy < e[2] * cw) c |= C_BOTTOM;
        if (cz < 0) c |= C_FRONT;
        if (cz > cw) c |= C_BACK;
        codes[i] = c;
        and_ &= c;
        /* clip space is kept in x/y/z/rhw until the screen mapping, which
         * needs w > 0; clipped vertices are mapped after clipping */
        t->x = cx; t->y = cy; t->z = cz; t->rhw = cw;

        DWORD vd = s->diffuse ? rd32(s->diffuse + k * s->diffuse_s) : 0xFFFFFFFF;
        DWORD vs = s->specular ? rd32(s->specular + k * s->specular_s) : 0;
        if ((light || fog || tneed) && !have_pc) {
            pc[0] = ROW(wv, x, y, z, 0);
            pc[1] = ROW(wv, x, y, z, 1);
            pc[2] = ROW(wv, x, y, z, 2);
        }
        if ((light || (tneed & 2)) && s->normal) {
            const float *q = (const float *)(s->normal + k * s->normal_s);
            if (nb > 1) {
                for (int b = 0; b < nb; b++)
                    for (int j = 0; j < 3; j++)
                        nn[j] += bw[b] * (q[0] * d->m_nrmn[b][0][j] + q[1] * d->m_nrmn[b][1][j] +
                                          q[2] * d->m_nrmn[b][2][j]);
            } else {
                for (int j = 0; j < 3; j++)
                    nn[j] = q[0] * d->m_nrm[0][j] + q[1] * d->m_nrm[1][j] + q[2] * d->m_nrm[2][j];
            }
            if (norm || (tneed & 2))
                to_length(nn, nn, 1);
        }
        if (light) {
            float cd[4], cs[4], md[4], ms[4], ma[4], me[4];
            unpack(vd, cd);
            unpack(vs, cs);
            const D3DMATERIAL7 *mt = &d->mat;
            #define MSRC(o, src, mc) do { if ((src) == D3DMCS_COLOR1 && s->diffuse) memcpy(o, cd, 16); \
                else if ((src) == D3DMCS_COLOR2 && s->specular) memcpy(o, cs, 16); \
                else { o[0] = mc.r; o[1] = mc.g; o[2] = mc.b; o[3] = mc.a; } } while (0)
            MSRC(md, src_d, mt->diffuse);
            MSRC(ms, src_s, mt->specular);
            MSRC(ma, src_a, mt->ambient);
            MSRC(me, src_e, mt->emissive);
            float ad[3] = { 0, 0, 0 }, aa[3] = { 0, 0, 0 }, as[3] = { 0, 0, 0 };
            float view[3] = { 0, 0, -1 };
            if (local && spec_on)
                to_length(view, pc, -1);
            for (int li = 0; li < d->nactive; li++) {
                const struct alight *a = &d->alights[li];
                float L[3], att = 1;
                if (a->type == D3DLIGHT_DIRECTIONAL) {
                    L[0] = a->dir[0]; L[1] = a->dir[1]; L[2] = a->dir[2];
                } else {
                    L[0] = a->pos[0] - pc[0]; L[1] = a->pos[1] - pc[1]; L[2] = a->pos[2] - pc[2];
                    float d2 = dot3(L, L);
                    if (d2 > a->range2)
                        continue;
                    float dist = sqrtf_(d2);
                    if (dist > 0) {
                        float il = 1.0f / dist;
                        L[0] *= il; L[1] *= il; L[2] *= il;
                    }
                    float den = a->att0 + a->att1 * dist + a->att2 * d2;
                    att = den > 0 ? 1.0f / den : 1;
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
                for (int j = 0; j < 3; j++)
                    aa[j] += a->ambient[j] * att;
                float nl = dot3(nn, L);
                if (nl <= 0)
                    continue;
                for (int j = 0; j < 3; j++)
                    ad[j] += a->diffuse[j] * nl * att;
                if (spec_on) {
                    float h[3] = { L[0] + view[0], L[1] + view[1], L[2] + view[2] };
                    float hl = dot3(h, h);
                    if (hl > 0) {
                        float nh = dot3(nn, h) / sqrtf_(hl);
                        if (nh > 0) {
                            float f = powf_(nh, d->mat.power) * att;
                            for (int j = 0; j < 3; j++)
                                as[j] += a->specular[j] * f;
                        }
                    }
                }
            }
            float r = me[0] + ma[0] * (amb[0] + aa[0]) + md[0] * ad[0];
            float gg = me[1] + ma[1] * (amb[1] + aa[1]) + md[1] * ad[1];
            float b = me[2] + ma[2] * (amb[2] + aa[2]) + md[2] * ad[2];
            vd = rgba_to_d3dcolor(r, gg, b, md[3]);
            vs = spec_on ? rgba_to_d3dcolor(ms[0] * as[0], ms[1] * as[1], ms[2] * as[2], 1) : 0xFF000000;
        } else if (!s->specular)
            vs = 0;                     /* also where the fog is not from here */
        if (fog) {
            float dist = range_fog ? sqrtf_(dot3(pc, pc)) : pc[2];
            vs = (vs & 0xFFFFFF) | (DWORD)f2i(fog_factor(rs[D3DRENDERSTATE_FOGVERTEXMODE], fog_start, fog_end, fog_dens, dist) * 255.0f) << 24;
        }
        t->diffuse = vd;
        t->specular = vs;
        if (plain_tex)
            plain_uv(t, s, k);
        else {
            texout_vertex(&to[0], s, k, pc, nn, local, &t->u0, &t->v0);
            texout_vertex(&to[1], s, k, pc, nn, local, &t->u1, &t->v1);
        }
        if (!c) {
            float iw = 1.0f / cw;
            t->x = (cx + cw) * iw * d->vp_scale[0] + d->vp_low[0];
            t->y = (cy + cw) * iw * d->vp_scale[1] + d->vp_low[1];
            t->z = cz * iw * d->vp_scale[2] + d->vp_off[2];
            t->rhw = iw;
        }
    }
    return n ? and_ : 0;
}

DWORD geom_process(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, WORD *codes, int light)
{
    WORD cw = fpu_single();
    DWORD r = process_single(d, s, first, n, out, codes, light);
    fpu_back(cw);
    return r;
}

/* ------------------------------------------------------------ clipping */

/* a vertex still in clip space (code != 0) or already on the screen */
struct cv {
    float x, y, z, w;
    float col[8];                       /* diffuse BGRA, specular BGRA (0..255) */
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
    for (int i = 0; i < 4; i++) {
        o->col[i] = (float)((t->diffuse >> (i * 8)) & 255);
        o->col[4 + i] = (float)((t->specular >> (i * 8)) & 255);
    }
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
    DWORD a = 0, b = 0;
    for (int i = 0; i < 4; i++) {
        /* cut off, not rounded, as Windows 98 SE does */
        a |= (DWORD)clampf(c->col[i], 0, 255) << (i * 8);
        b |= (DWORD)clampf(c->col[4 + i], 0, 255) << (i * 8);
    }
    t->diffuse = a;
    t->specular = b;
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

static void lerp(struct cv *o, const struct cv *a, const struct cv *b, float t)
{
    const float *pa = (const float *)a, *pb = (const float *)b;
    float *po = (float *)o;
    for (unsigned i = 0; i < sizeof *o / sizeof(float); i++)
        po[i] = pa[i] + (pb[i] - pa[i]) * t;
    /* Windows 98 SE cuts the colour to whole steps at every plane */
    for (int i = 0; i < 8; i++)
        o->col[i] = (float)(int)o->col[i];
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
        int m = 0, beyond = 0;
        for (int i = 0; i < n; i++) {
            float dist = plane_dist(d, &src[i], p);
            /* on the screen z = 1 is outside, as in geom_screen_code */
            beyond |= dist < 0 || (dist == 0 && p == 5 && d->tl_screen);
        }
        if (!beyond)
            continue;
        for (int i = 0; i < n && m < 19; i++) {
            struct cv *a = &src[(first + i) % n], *b = &src[(first + i + 1) % n];
            float da = plane_dist(d, a, p), db = plane_dist(d, b, p);
            if ((da >= 0) != (db >= 0)) {
                struct cv *c = &dst[m++];
                /* from the vertex inside to the one outside, as SE: the
                 * other way the colour can be cut one step lower */
                if (da >= 0)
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
            if (db >= 0)
                dst[m++] = *b;
        }
        n = m;
        first = n > 2 ? n - 2 : 0;
        cur ^= 1;
    }
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++)
        from_cv(d, &buf[cur][(first + i) % n], &out[i]);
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
