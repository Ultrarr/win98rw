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
 * x and y are clipped against a guard band several times the viewport
 * (the rasterizer cuts to the viewport itself, cheaper than clipping);
 * z is clipped exactly. Lighting is in camera space.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "d3di.h"

#define C_LEFT 1
#define C_RIGHT 2
#define C_TOP 4
#define C_BOTTOM 8
#define C_FRONT 16
#define C_BACK 32

static void viewport_fixup(struct device *d, D3DMATRIX *f)
{
    mat_identity(f);
    struct viewport *v = d->ver < 7 ? d->cur_vp : NULL;
    if (!v || !v->set)
        return;
    float (*m)[4] = (float (*)[4])f;
    float dz;
    if (v->v2) {
        const D3DVIEWPORT2 *p = &v->vp2;
        float cw = p->dvClipWidth ? p->dvClipWidth : 2, ch = p->dvClipHeight ? p->dvClipHeight : 2;
        m[0][0] = 2 / cw;
        m[3][0] = -2 * p->dvClipX / cw - 1;
        m[1][1] = 2 / ch;
        m[3][1] = 1 - 2 * p->dvClipY / ch;
        dz = p->dvMaxZ - p->dvMinZ;
        if (dz <= 0) dz = 1;
        m[2][2] = 1 / dz;
        m[3][2] = -p->dvMinZ / dz;
    } else {
        const D3DVIEWPORT *p = &v->v1;
        float w = p->dwWidth ? (float)p->dwWidth : 1, h = p->dwHeight ? (float)p->dwHeight : 1;
        m[0][0] = 2 * p->dvScaleX / w;
        m[1][1] = 2 * p->dvScaleY / h;
        dz = p->dvMaxZ - p->dvMinZ;
        if (dz <= 0) dz = 1;
        m[2][2] = 1 / dz;
        m[3][2] = -p->dvMinZ / dz;
    }
}

static void color3(float o[3], const D3DCOLORVALUE *c) { o[0] = c->r; o[1] = c->g; o[2] = c->b; }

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
        a->type = l->dltType;
        float p[3] = { l->dvPosition.x, l->dvPosition.y, l->dvPosition.z };
        float r[3] = { l->dvDirection.x, l->dvDirection.y, l->dvDirection.z };
        /* world space -> camera space */
        for (int k = 0; k < 3; k++) {
            a->pos[k] = p[0] * v[0][k] + p[1] * v[1][k] + p[2] * v[2][k] + v[3][k];
            a->dir[k] = r[0] * v[0][k] + r[1] * v[1][k] + r[2] * v[2][k];
        }
        float len = sqrtf_(a->dir[0] * a->dir[0] + a->dir[1] * a->dir[1] + a->dir[2] * a->dir[2]);
        if (len > 0)
            for (int k = 0; k < 3; k++)
                a->dir[k] = -a->dir[k] / len;           /* towards the light */
        color3(a->diffuse, &l->dcvDiffuse);
        color3(a->specular, &l->dcvSpecular);
        color3(a->ambient, &l->dcvAmbient);
        a->range2 = l->dvRange * l->dvRange;
        a->att0 = l->dvAttenuation0;
        a->att1 = l->dvAttenuation1;
        a->att2 = l->dvAttenuation2;
        /* cos of the half angles */
        float th = l->dvTheta * 0.5f, ph = l->dvPhi * 0.5f;
        float c;
        __asm__("fcos" : "=t"(c) : "0"(th));
        a->cos_theta = c;
        __asm__("fcos" : "=t"(c) : "0"(ph));
        a->cos_phi = c;
        a->falloff = l->dvFalloff;
    }
}

void geom_update(struct device *d)
{
    if (d->dirty & (DIRTY_XFORM | DIRTY_VP)) {
        D3DMATRIX f;
        mat_mul(&d->m_wv, &d->world, &d->view);
        mat_mul(&d->m_clip, &d->m_wv, &d->proj);
        viewport_fixup(d, &f);
        mat_mul(&d->m_clip, &d->m_clip, &f);
        if (!mat_invert3(d->m_nrm, &d->m_wv)) {
            memset(d->m_nrm, 0, sizeof d->m_nrm);
            d->m_nrm[0][0] = d->m_nrm[1][1] = d->m_nrm[2][2] = 1;
        }
        float hw = d->vp.dwWidth * 0.5f, hh = d->vp.dwHeight * 0.5f;
        d->vp_scale[0] = hw;
        d->vp_off[0] = d->vp.dwX + hw;
        d->vp_scale[1] = -hh;
        d->vp_off[1] = d->vp.dwY + hh;
        d->vp_scale[2] = d->vp.dvMaxZ - d->vp.dvMinZ;
        d->vp_off[2] = d->vp.dvMinZ;
        /* the guard band: the rasterizer takes coordinates up to +-8192 */
        float big = hw > hh ? hw : hh;
        d->guard = big > 0 ? 8000.0f / big : 1;
        if (d->guard > 64)
            d->guard = 64;
        if (d->guard < 1)
            d->guard = 1;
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

static float fog_factor(struct device *d, float dist)
{
    float f = 1;
    float start, end, dens;
    memcpy(&start, &d->rs[D3DRENDERSTATE_FOGSTART], 4);
    memcpy(&end, &d->rs[D3DRENDERSTATE_FOGEND], 4);
    memcpy(&dens, &d->rs[D3DRENDERSTATE_FOGDENSITY], 4);
    switch (d->rs[D3DRENDERSTATE_FOGVERTEXMODE]) {
    case D3DFOG_LINEAR: f = end != start ? (end - dist) / (end - start) : 1; break;
    case D3DFOG_EXP: f = expf_(-dens * dist); break;
    case D3DFOG_EXP2: f = expf_(-(dens * dist) * (dens * dist)); break;
    }
    return clampf(f, 0, 1);
}

DWORD geom_process(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, BYTE *codes, int light)
{
    const float (*m)[4] = (const float (*)[4])&d->m_clip;
    const float (*wv)[4] = (const float (*)[4])&d->m_wv;
    float g = d->guard;
    DWORD and_ = 0xFF;
    int fog = d->rs[D3DRENDERSTATE_FOGENABLE] && d->rs[D3DRENDERSTATE_FOGVERTEXMODE] != D3DFOG_NONE &&
              d->rs[D3DRENDERSTATE_FOGTABLEMODE] == D3DFOG_NONE;
    int range_fog = d->rs[D3DRENDERSTATE_RANGEFOGENABLE];
    /* material sources */
    int cv = d->rs[D3DRENDERSTATE_COLORVERTEX];
    int src_d = cv ? (int)d->rs[D3DRENDERSTATE_DIFFUSEMATERIALSOURCE] : 0;
    int src_s = cv ? (int)d->rs[D3DRENDERSTATE_SPECULARMATERIALSOURCE] : 0;
    int src_a = cv ? (int)d->rs[D3DRENDERSTATE_AMBIENTMATERIALSOURCE] : 0;
    int src_e = cv ? (int)d->rs[D3DRENDERSTATE_EMISSIVEMATERIALSOURCE] : 0;
    if (d->ver < 7) {
        /* DirectX 6 and older: lit vertices take the material only */
        src_d = src_s = src_a = src_e = 0;
    }
    int spec_on = d->rs[D3DRENDERSTATE_SPECULARENABLE] && d->mat.power > 0;
    int local = d->rs[D3DRENDERSTATE_LOCALVIEWER];
    int norm = d->rs[D3DRENDERSTATE_NORMALIZENORMALS];
    float amb[4];
    unpack(d->rs[D3DRENDERSTATE_AMBIENT], amb);

    for (DWORD i = 0; i < n; i++) {
        DWORD k = first + i;
        const float *p = (const float *)(s->pos + k * s->pos_s);
        float x = p[0], y = p[1], z = p[2];
        float cx = x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0];
        float cy = x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1];
        float cz = x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2];
        float cw = x * m[0][3] + y * m[1][3] + z * m[2][3] + m[3][3];
        struct tlv *t = &out[i];
        BYTE c = 0;
        float gw = g * cw;
        if (cx < -gw) c |= C_LEFT;
        if (cx > gw) c |= C_RIGHT;
        if (cy > gw) c |= C_TOP;
        if (cy < -gw) c |= C_BOTTOM;
        if (cz < 0) c |= C_FRONT;
        if (cz > cw) c |= C_BACK;
        codes[i] = c;
        and_ &= c;
        /* clip space is kept in x/y/z/rhw until the screen mapping, which
         * needs w > 0; clipped vertices are mapped after clipping */
        t->x = cx; t->y = cy; t->z = cz; t->rhw = cw;

        DWORD vd = s->diffuse ? rd32(s->diffuse + k * s->diffuse_s) : 0xFFFFFFFF;
        DWORD vs = s->specular ? rd32(s->specular + k * s->specular_s) : 0;
        float pc[3] = { 0, 0, 0 };
        if (light || fog) {
            pc[0] = x * wv[0][0] + y * wv[1][0] + z * wv[2][0] + wv[3][0];
            pc[1] = x * wv[0][1] + y * wv[1][1] + z * wv[2][1] + wv[3][1];
            pc[2] = x * wv[0][2] + y * wv[1][2] + z * wv[2][2] + wv[3][2];
        }
        if (light) {
            float nn[3] = { 0, 0, 0 };
            if (s->normal) {
                const float *q = (const float *)(s->normal + k * s->normal_s);
                for (int j = 0; j < 3; j++)
                    nn[j] = q[0] * d->m_nrm[0][j] + q[1] * d->m_nrm[1][j] + q[2] * d->m_nrm[2][j];
                if (norm) {
                    float l2 = nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2];
                    if (l2 > 0) {
                        float il = 1.0f / sqrtf_(l2);
                        nn[0] *= il; nn[1] *= il; nn[2] *= il;
                    }
                }
            }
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
            if (local && spec_on) {
                float l2 = pc[0] * pc[0] + pc[1] * pc[1] + pc[2] * pc[2];
                if (l2 > 0) {
                    float il = -1.0f / sqrtf_(l2);
                    view[0] = pc[0] * il; view[1] = pc[1] * il; view[2] = pc[2] * il;
                }
            }
            for (int li = 0; li < d->nactive; li++) {
                const struct alight *a = &d->alights[li];
                float L[3], att = 1;
                if (a->type == D3DLIGHT_DIRECTIONAL) {
                    L[0] = a->dir[0]; L[1] = a->dir[1]; L[2] = a->dir[2];
                } else {
                    L[0] = a->pos[0] - pc[0]; L[1] = a->pos[1] - pc[1]; L[2] = a->pos[2] - pc[2];
                    float d2 = L[0] * L[0] + L[1] * L[1] + L[2] * L[2];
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
                        float rho = L[0] * a->dir[0] + L[1] * a->dir[1] + L[2] * a->dir[2];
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
                float nl = nn[0] * L[0] + nn[1] * L[1] + nn[2] * L[2];
                if (nl <= 0)
                    continue;
                for (int j = 0; j < 3; j++)
                    ad[j] += a->diffuse[j] * nl * att;
                if (spec_on) {
                    float h[3] = { L[0] + view[0], L[1] + view[1], L[2] + view[2] };
                    float hl = h[0] * h[0] + h[1] * h[1] + h[2] * h[2];
                    if (hl > 0) {
                        float nh = (nn[0] * h[0] + nn[1] * h[1] + nn[2] * h[2]) / sqrtf_(hl);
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
            vs = 0xFF000000;            /* no specular, no fog yet */
        if (fog) {
            float dist = range_fog ? sqrtf_(pc[0] * pc[0] + pc[1] * pc[1] + pc[2] * pc[2]) : pc[2];
            vs = (vs & 0xFFFFFF) | (DWORD)f2i(fog_factor(d, dist) * 255.0f) << 24;
        }
        t->diffuse = vd;
        t->specular = vs;
        const float *t0 = s->ntex > 0 ? (const float *)(s->tex[0] + k * s->tex_s[0]) : NULL;
        const float *t1 = s->ntex > 1 ? (const float *)(s->tex[1] + k * s->tex_s[1]) : NULL;
        t->u0 = t0 ? t0[0] : 0;
        t->v0 = t0 && s->tex_dim[0] > 1 ? t0[1] : 0;
        t->u1 = t1 ? t1[0] : 0;
        t->v1 = t1 && s->tex_dim[1] > 1 ? t1[1] : 0;
        if (!c) {
            float iw = 1.0f / cw;
            t->x = cx * iw * d->vp_scale[0] + d->vp_off[0];
            t->y = cy * iw * d->vp_scale[1] + d->vp_off[1];
            t->z = cz * iw * d->vp_scale[2] + d->vp_off[2];
            t->rhw = iw;
        }
    }
    return n ? and_ : 0;
}

/* ------------------------------------------------------------ clipping */

/* a vertex still in clip space (code != 0) or already on the screen */
struct cv {
    float x, y, z, w;
    float col[8];                       /* diffuse BGRA, specular BGRA (0..255) */
    float u0, v0, u1, v1;
};

static void to_cv(struct device *d, const struct tlv *t, BYTE code, struct cv *o)
{
    if (code) {
        o->x = t->x; o->y = t->y; o->z = t->z; o->w = t->rhw;
    } else {
        /* back from the screen to clip space */
        float w = 1.0f / t->rhw;
        o->w = w;
        o->x = (t->x - d->vp_off[0]) / d->vp_scale[0] * w;
        o->y = (t->y - d->vp_off[1]) / d->vp_scale[1] * w;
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
    t->x = c->x * iw * d->vp_scale[0] + d->vp_off[0];
    t->y = c->y * iw * d->vp_scale[1] + d->vp_off[1];
    t->z = clampf(c->z * iw, 0, 1) * d->vp_scale[2] + d->vp_off[2];
    t->rhw = iw;
    DWORD a = 0, b = 0;
    for (int i = 0; i < 4; i++) {
        a |= (DWORD)f2i(clampf(c->col[i], 0, 255)) << (i * 8);
        b |= (DWORD)f2i(clampf(c->col[4 + i], 0, 255)) << (i * 8);
    }
    t->diffuse = a;
    t->specular = b;
    t->u0 = c->u0; t->v0 = c->v0; t->u1 = c->u1; t->v1 = c->v1;
}

static float plane_dist(const struct cv *v, int p, float g)
{
    switch (p) {
    case 0: return v->x + g * v->w;         /* left */
    case 1: return g * v->w - v->x;         /* right */
    case 2: return g * v->w - v->y;         /* top */
    case 3: return v->y + g * v->w;         /* bottom */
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
}

int geom_clip_tri(struct device *d, struct tlv *in[3], const BYTE codes[3], struct tlv *out, int max)
{
    struct cv buf[2][16];
    int n = 3, cur = 0;
    for (int i = 0; i < 3; i++)
        to_cv(d, in[i], codes[i], &buf[0][i]);
    BYTE all = codes[0] | codes[1] | codes[2];
    for (int p = 0; p < 6 && n >= 3; p++) {
        if (!(all & (1 << p)))
            continue;
        struct cv *src = buf[cur], *dst = buf[cur ^ 1];
        int m = 0;
        for (int i = 0; i < n && m < 14; i++) {
            struct cv *a = &src[i], *b = &src[(i + 1) % n];
            float da = plane_dist(a, p, d->guard), db = plane_dist(b, p, d->guard);
            if (da >= 0)
                dst[m++] = *a;
            if ((da >= 0) != (db >= 0))
                lerp(&dst[m++], a, b, da / (da - db));
        }
        n = m;
        cur ^= 1;
    }
    if (n > max)
        n = max;
    for (int i = 0; i < n; i++)
        from_cv(d, &buf[cur][i], &out[i]);
    return n;
}

void geom_clip_line(struct device *d, struct tlv *ta, struct tlv *tb, BYTE ca, BYTE cb, struct tlv *out, int *n)
{
    struct cv a, b;
    to_cv(d, ta, ca, &a);
    to_cv(d, tb, cb, &b);
    float t0 = 0, t1 = 1;
    for (int p = 0; p < 6; p++) {
        float da = plane_dist(&a, p, d->guard), db = plane_dist(&b, p, d->guard);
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
