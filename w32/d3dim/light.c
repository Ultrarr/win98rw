/* D3DIM.DLL for win98rw: the colours, the fog and the texture coordinates
 * of vertices. Lighting is in camera space, as the SDK describes it.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma GCC optimize("O2")      /* the DLL is built for size, but every vertex goes through here */
#include "geom.h"

/* The Ramp device lights in one channel: a light only has an intensity,
   taken as the luminance of its colour, which then scales the material. */
static void mono3(float o[3])
{
    float y = o[0] * 0.299f + o[1] * 0.587f + o[2] * 0.114f;
    o[0] = o[1] = o[2] = y;
}

static float fcos_(float a) { float c; __asm__("fcos" : "=t"(c) : "0"(a)); return c; }

static void light_color(struct device *d, float o[3], const D3DCOLORVALUE *c)
{
    o[0] = c->r; o[1] = c->g; o[2] = c->b;
    if (d->drv->color_model == D3DCOLOR_MONO)
        mono3(o);
}

void lights_update(struct device *d)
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

/* the coordinates of stage st for vertex k, from its set or generated */
static inline __attribute__((always_inline)) void texout_in(const struct texout *o, const struct vsrc *s, DWORD k, const float pc[3],
                                                            const float nn[3], int local, float in[4])
{
    in[0] = in[1] = in[2] = in[3] = 0;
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
}

static inline __attribute__((always_inline)) void texout_by(const struct texout *o, const float in[4], float r[4])
{
    for (int j = 0; j < 4; j++)
        r[j] = in[0] * o->m[0][j] + in[1] * o->m[1][j] + in[2] * o->m[2][j] + in[3] * o->m[3][j];
}

/* both of them, through the texture matrix; projected ones are divided
 * here, per vertex (our choice: our vertices carry two coordinates) */
static void texout_vertex(const struct texout *o, const struct vsrc *s, DWORD k, const float pc[3], const float nn[3],
                          int local, float *u, float *v)
{
    float in[4];
    texout_in(o, s, k, pc, nn, local, in);
    if (!o->m) {
        *u = in[0];
        *v = in[1];
        return;
    }
    float r[4];
    texout_by(o, in, r);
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

/* 0..1 as 0..255 to the nearest, as rgba_to_d3dcolor: 1.5 * 2^23 moves the
 * whole number to the low bits of the mantissa */
static inline DWORD to_255(float f)
{
    int i = bits(f);
    return i <= 0 ? 0 : i >= 0x3F800000 ? 255 : (DWORD)bits(f * 255.0f + 12582912.0f) & 255;
}

/* bits for a number in memory: not through the FPU */
static inline int raw(const void *p) { return *(const int __attribute__((may_alias)) *)p; }

/* The product of two directions, and 0 when it is not positive */
static inline int facing(const float *n, const float *l, float *nl)
{
    __asm__ volatile("flds (%0)\n\tfmuls (%1)\n\tflds 4(%0)\n\tfmuls 4(%1)\n\tflds 8(%0)\n\tfmuls 8(%1)\n\t"
                     "fxch %%st(2)\n\tfaddp %%st, %%st(1)\n\tfaddp %%st, %%st(1)\n\tfstps (%2)"
                     :: "r"(n), "r"(l), "r"(nl) : "memory", "st", "st(1)", "st(2)");
    return raw(nl) > 0;
}

/* o = a + b * c for three numbers, and by one number for all three. The
 * colour ones add 1.5 * 2^23 to the sum, for pack */
#define BY3 "flds 8(%2)\n\tfmuls 8(%3)\n\tflds (%2)\n\tfmuls (%3)\n\tflds 4(%2)\n\tfmuls 4(%3)\n\t"
#define BY1 "flds (%3)\n\tflds (%2)\n\tfmul %%st(1), %%st\n\tflds 4(%2)\n\tfmul %%st(2), %%st\n\tflds 8(%2)\n\tfmulp %%st, %%st(3)\n\t"
#define SUM3 "fxch %%st(1)\n\tfadds (%1)\n\tfxch %%st(1)\n\tfadds 4(%1)\n\tfxch %%st(2)\n\tfadds 8(%1)\n\tfxch %%st(1)\n\t"
#define STORE "fstps (%0)\n\tfstps 8(%0)\n\tfstps 4(%0)"
#define ROUND "fadds %4\n\tfxch %%st(2)\n\tfadds %4\n\tfxch %%st(1)\n\tfadds %4\n\tfxch %%st(2)\n\t" \
              "fstps (%0)\n\tfstps 4(%0)\n\tfstps 8(%0)"
#define ADD_MUL(name, by, store)                                                                                        \
    static inline void name(float *o, const float *a, const float *b, const float *c)                                  \
    {                                                                                                                   \
        __asm__ volatile(by SUM3 store :: "r"(o), "r"(a), "r"(b), "r"(c), "m"(round1)                                   \
                         : "memory", "st", "st(1)", "st(2)");                                                           \
    }
static const float round1 = 12582912.0f;
ADD_MUL(add_mul1, BY1, STORE)
ADD_MUL(add_mul3, BY3, STORE)
ADD_MUL(colour_mul1, BY1, ROUND)
ADD_MUL(colour_mul3, BY3, ROUND)

/* o = a * k */
static inline void mul1(float *o, const float *a, const float *k)
{
    __asm__ volatile("flds (%2)\n\tflds (%1)\n\tfmul %%st(1), %%st\n\tflds 4(%1)\n\tfmul %%st(2), %%st\n\tfxch %%st(2)\n\tfmuls 8(%1)\n\t"
                     "fxch %%st(1)\n\tfstps (%0)\n\tfstps 8(%0)\n\tfstps 4(%0)"
                     :: "r"(o), "r"(a), "r"(k) : "memory", "st", "st(1)", "st(2)");
}

/* Roots and quotients for the light by tables: right to five digits, where a
 * colour needs three. The FPU takes 100 clocks for a root and a division. */
static float root_t[512], part_t[256];

static __attribute__((noinline)) void light_tables(void)
{
    union { DWORD i; float f; } u;
    for (int i = 255; i >= 0; i--) {    /* each entry is for the middle of its numbers */
        u.i = 0x3F804000 + (i << 15);
        part_t[i] = 1.0f / u.f;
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

/* A light in the middle of a model often does not fade: one root */
static inline void point_even(struct point *v)
{
    static const float k[2] = { 0.5f, 1.5f };
    v->guess.i = root_guess(&v->square);
    __asm__ volatile("flds 8(%0)\n\tfmul %%st(0)\n\tfmuls (%0)\n\tfmuls (%1)\n\tfsubrs 4(%1)\n\tfmuls 8(%0)\n\tfsts 12(%0)\n\t"
                     "fmuls 4(%0)\n\tfstps 16(%0)"
                     :: "r"(v), "r"(k) : "memory", "st");
}

/* ----------------------------------------------------------- highlights */

/* x to the power of a material, for 0 < x <= 1. x is the product of a
 * normal with a vector that has to be made as long as one; its square needs a
 * quotient for that and no root, so the table goes by the square, between
 * cut2, below which nothing shows, and 1. A scene has a few materials: the
 * tables of the last ones stay. */
static struct gloss gloss_t[8];

static __attribute__((noinline)) const struct gloss *gloss_new(float power)
{
    static DWORD next;
    struct gloss *g = &gloss_t[next++ & 7];
    float half = power * 0.5f, cut2 = powf_(2.0f, -12.0f / half), step = (1 - cut2) * (1.0f / GLOSS);
    g->power = power;
    g->half = half;
    g->steep = half < 1;                /* no line anywhere near 0 */
    g->cut2 = cut2;
    g->per = 1 / step;
    g->low = cut2 / step;
    float below = 0;                    /* the slope at an entry: from its neighbours */
    float at = powf_(cut2, half);
    for (int i = 0; i <= GLOSS; i++) {
        float above = powf_(cut2 + (float)(i + 1) * step, half);
        g->t[i][0] = at;
        g->t[i][1] = i ? (above - below) * 0.5f : above - at;
        below = at;
        at = above;
    }
    return g;
}

const struct gloss *gloss_of(float power)
{
    for (int i = 0; i < 8; i++)
        if (raw(&gloss_t[i].power) == raw(&power))
            return &gloss_t[i];
    return gloss_new(power);
}

/* The highlight of a light: nl and nv are the normal's products with the
 * directions to the light and to the viewer, lv that of these two, whose sum
 * h has the square 2 + 2 lv. by is (n.h / |h|) to the power. 0: nothing
 * shows, as in most places of a model. */
struct high { float nl, nv, lv, nh, square, half2, least, guess, at, whole, by; };
static inline int highlight(struct high *h, const struct gloss *g)
{
    static const float two = 2.0f;
    __asm__ volatile("flds (%0)\n\tfadds 4(%0)\n\tflds 8(%0)\n\tfadd %%st(0)\n\tfxch %%st(1)\n\tfsts 12(%0)\n\tfmul %%st(0)\n\t"
                     "fxch %%st(1)\n\tfadds %2\n\tfsts 20(%0)\n\tfmuls (%1)\n\tfxch %%st(1)\n\tfstps 16(%0)\n\tfstps 24(%0)"
                     :: "r"(h), "r"(&g->cut2), "m"(two) : "memory", "st", "st(1)");
    int i = raw(&h->half2);
    if (raw(&h->nh) <= 0 || i <= 0 || raw(&h->square) <= raw(&h->least))
        return 0;
    *(int __attribute__((may_alias)) *)&h->guess = raw(&part_t[i >> 15 & 255]) - (int)(((DWORD)i >> 23) - 127) * 0x800000;
    if (!g->steep) {
        __asm__ volatile("flds 20(%0)\n\tfmuls 28(%0)\n\tfsubrs %2\n\tfmuls 28(%0)\n\tfmuls 16(%0)\n\tfmuls 4(%1)\n\tfsubs 8(%1)\n\t"
                         "fsts 32(%0)\n\tfadds %3\n\tfstps 36(%0)"
                         :: "r"(h), "r"(&g->cut2), "m"(two), "m"(round1) : "memory", "st");
        i = raw(&h->whole) - 0x4B400000;
        if ((DWORD)i <= GLOSS) {
            __asm__ volatile("flds 36(%0)\n\tfsubs %2\n\tfsubrs 32(%0)\n\tfmuls 4(%1)\n\tfadds (%1)\n\tfstps 40(%0)"
                             :: "r"(h), "r"(g->t[i]), "m"(round1) : "memory", "st");
            return 1;
        }
    }
    h->by = powf_(h->square / h->half2, g->half);       /* also for a normal longer than one */
    return 1;
}

/* ------------------------------------------------------------ the lights */

/* The lights where the vertices are, so that no vertex and no normal has to
 * go through a matrix: a world and view matrix that only turns, moves and
 * scales evenly by s leaves angles as they are, and distances are s times as
 * long. A normal's angle to a direction is then its product with the
 * direction turned back; without NORMALIZENORMALS a normal counts 1/s of its
 * length (shrink). in_view: the vertices are in camera space already.
 * Returns 0 when the matrix is not such a one. */
static int lights_turn(struct device *d, struct shading *q, int in_view)
{
    static const float same[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }, here[3];
    const float (*m)[3] = in_view ? same : (const float (*)[3])d->m_nrm;
    struct alight *a = d->alights, *end = a + d->nactive;
    q->shrink = 1;
    if (!q->norm && !q->points && !q->hi.on) {
        /* directions alone, with normals as they are, go with any matrix */
        for (; a < end; a++)
            for (int j = 0; j < 3; j++)
                facing(m[j], a->dir, &a->to[j]);
        return 1;
    }
    const float *at = in_view ? here : &d->m_wv._41;
    float s2 = dot3(m[0], m[0]), off = s2 * 1e-5f, s = 1;
    if (s2 <= 0 || fabsf_(dot3(m[1], m[1]) - s2) > off || fabsf_(dot3(m[2], m[2]) - s2) > off ||
        fabsf_(dot3(m[0], m[1])) > off || fabsf_(dot3(m[0], m[2])) > off || fabsf_(dot3(m[1], m[2])) > off)
        return 0;
    if (fabsf_(s2 - 1) > 2e-6f) {
        float len = sqrtf_(s2);
        s = 1 / len;
        if (!q->norm)
            q->shrink = len;
    }
    for (int j = 0; j < 3; j++)
        q->eye[j] = q->hi.local ? -dot3(m[j], at) : -m[j][2] * s;
    for (; a < end; a++) {
        for (int j = 0; j < 3; j++)
            a->to[j] = dot3(m[j], a->dir) * s;
        a->lv = dot3(a->to, q->eye);    /* for a far viewer */
        if (a->type == D3DLIGHT_DIRECTIONAL)
            continue;
        float away[3] = { a->pos[0] - at[0], a->pos[1] - at[1], a->pos[2] - at[2] };
        for (int j = 0; j < 3; j++)
            a->at[j] = dot3(m[j], away);
        a->near2 = a->range2 / (s * s);
        a->near2 = a->near2 < 3e38f ? a->near2 : 3e38f;
        a->fade[0] = a->att0;
        a->fade[1] = a->att1 * s;
        a->fade[2] = a->att2 * s * s;
    }
    return 1;
}

/* The colours take with them what is the same for all vertices: the
 * material and 255. No matrix changes them. */
static void lights_colour(struct device *d, struct shading *q)
{
    static const float whole = 255.0f;
    float md[3], ms[3], ma[3];
    if (!raw(&root_t[0]))
        light_tables();
    mul1(md, q->md, &whole);
    mul1(ms, q->ms, &whole);
    mul1(ma, q->ma, &whole);
    for (int j = 0; j < 3; j++)
        q->all[j] = q->amb[j];
    for (struct alight *a = d->alights, *end = a + d->nactive; a < end; a++) {
        /* what a light that does not fade is divided by goes in too */
        a->even = !raw(&a->att1) && !raw(&a->att2);
        float by = a->even && a->type != D3DLIGHT_DIRECTIONAL && a->att0 > 0 ? 1 / a->att0 : 1;
        for (int j = 0; j < 3; j++) {
            a->gives[j] = a->diffuse[j] * (q->tint ? 1 : md[j]) * by;
            if (q->hi.on)
                a->shines[j] = a->specular[j] * (q->tint > 1 ? 1 : ms[j]) * by;
            if (a->ambient_on)
                a->glows[j] = a->ambient[j] * (q->tint > 1 ? 1 : ma[j]) * by;
            if (a->type == D3DLIGHT_DIRECTIONAL)
                q->all[j] += a->ambient[j];
        }
    }
    /* what the vertices have where no light shines */
    for (int j = 0; j < 3; j++)
        q->dark[j] = q->tint > 1 ? 0 : q->me[j] * whole + ma[j] * q->all[j];
    q->alpha = to_255(q->md[3]) << 24;
    if (q->hi.on)
        q->gloss = gloss_of(q->hi.power);
}

/* Three colours as whole numbers in the last bits of floats, for 0 to 255
 * and with 1.5 * 2^23 added, into one number */
static inline DWORD pack(const float *c)
{
    const int zero = 0x4B400000;
    int r = raw(&c[0]) - zero, g = raw(&c[1]) - zero, b = raw(&c[2]) - zero;
    if ((DWORD)(r | g | b) > 255) {
        /* the bits, not the differences: far below zero these overflow */
        r = raw(&c[0]) < zero ? 0 : r > 255 ? 255 : r;
        g = raw(&c[1]) < zero ? 0 : g > 255 ? 255 : g;
        b = raw(&c[2]) < zero ? 0 : b > 255 ? 255 : b;
    }
    return (DWORD)(r << 16 | g << 8 | b);
}

/* a colour of a vertex as three floats, 0 to 255 */
static inline void bytes3(float o[3], DWORD c)
{
    int v[3] = { (int)(c >> 16 & 255), (int)(c >> 8 & 255), (int)(c & 255) };
    __asm__ volatile("fildl (%1)\n\tfildl 4(%1)\n\tfildl 8(%1)\n\tfxch %%st(2)\n\tfstps (%0)\n\tfstps 4(%0)\n\tfstps 8(%0)"
                     :: "r"(o), "r"(v) : "memory", "st", "st(1)", "st(2)");
}

/* a normal of length one, if it is not so already but for less than
 * 1/65536, which shows in no colour: n, or o */
static inline const float *unit(const float *n, float *o)
{
    float l2;
    facing(n, n, &l2);
    if ((DWORD)raw(&l2) - 0x3F7FFF00 <= 0x180 || raw(&l2) <= 0)
        return n;
    float k = by_root(&l2);
    mul1(o, n, &k);
    return o;
}

typedef DWORD __attribute__((may_alias)) word;
#define NEXT(p, by) ((p) = (void *)((BYTE *)(p) + (by)))

/* Directional lights without highlights, the most usual. Vertices in a row
 * with the same normal and colour (a billboard, a flat wall) are lit once. */
static inline __attribute__((always_inline)) void light_far(const struct device *d, const struct vsrc *s, DWORD first, DWORD n,
                                                            struct tlv *t, const struct shading *q, const int tint)
{
    static const DWORD none[3];
    const struct alight *lights = d->alights, *end = lights + d->nactive;
    const word *b = s->normal ? (const word *)(s->normal + first * s->normal_s) : none;
    const word *vc = tint ? (const word *)(s->diffuse + first * s->diffuse_s) : NULL;
    DWORD normal_s = s->normal ? s->normal_s : 0, k0 = ~b[0], k1 = 0, k2 = 0, kc = 0, lit = 0;
    static const float nothing[3];
    const float *start = tint ? nothing : q->dark, dark[3] = { q->dark[0] + round1, q->dark[1] + round1, q->dark[2] + round1 };
    const DWORD unlit = pack(dark);
    for (; n; n--, t++, NEXT(b, normal_s)) {
        DWORD c = tint ? *vc : 0;
        if (b[0] != k0 || b[1] != k1 || b[2] != k2 || (tint && c != kc)) {
            float sum[3], nn[3], nl[2];
            const float *p = (const float *)b, *from = start, *gives = NULL;
            k0 = b[0]; k1 = b[1]; k2 = b[2];
            if (q->norm)
                p = unit(p, nn);
            /* the last light waits in gives and nl[1], to be added with the rounding */
            for (const struct alight *a = lights; a < end; a++)
                if (facing(p, a->to, nl)) {
                    if (gives) {
                        add_mul1(sum, from, gives, &nl[1]);
                        from = sum;
                    }
                    gives = a->gives;
                    ((word *)nl)[1] = ((word *)nl)[0];
                }
            lit = unlit;
            if (tint)
                kc = c;
            if (gives) {
                if (tint) {
                    float vb[3];
                    bytes3(vb, c);
                    add_mul1(sum, from, gives, &nl[1]);
                    colour_mul3(sum, q->dark, vb, sum);
                } else
                    colour_mul1(sum, from, gives, &nl[1]);
                lit = pack(sum);
            }
            lit |= tint ? c & 0xFF000000 : q->alpha;
        }
        t->diffuse = lit;
        t->specular = 0xFF000000;
        if (tint)
            NEXT(vc, s->diffuse_s);
    }
}
static __attribute__((noinline)) void light_far_plain(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t,
                                                      const struct shading *q)
{
    light_far(d, s, first, n, t, q, 0);
}
static __attribute__((noinline)) void light_far_tint(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t,
                                                     const struct shading *q)
{
    light_far(d, s, first, n, t, q, 1);
}

/* Any lights: one after the other goes through a few vertices, whose sums
 * wait here. e: the direction to the viewer, nv: the normal's product with it. */
struct lit { float sum[3], spec[3], glow[3], n[3], e[3], nv; };

static void lit_start(const struct vsrc *s, DWORD first, DWORD n, struct lit *w, const struct shading *q)
{
    static const float none[3];
    const float *b = s->normal ? (const float *)(s->normal + first * s->normal_s) : none;
    const float *p = (const float *)(s->pos + first * s->pos_s);
    DWORD normal_s = s->normal ? s->normal_s : 0;
    int shorter = raw(&q->shrink) != 0x3F800000;
    for (; n; n--, w++, NEXT(b, normal_s), NEXT(p, s->pos_s)) {
        const word *dark = (const word *)q->dark;
        word *o = (word *)w;
        if (q->tint == 1)
            o[0] = o[1] = o[2] = 0;
        else {
            o[0] = dark[0]; o[1] = dark[1]; o[2] = dark[2];
        }
        o[3] = o[4] = o[5] = o[6] = o[7] = o[8] = 0;
        const float *v = b;
        if (q->norm)
            v = unit(v, w->n);
        else if (shorter) {
            mul1(w->n, v, &q->shrink);
            v = w->n;
        }
        if (v != w->n) {
            const word *from = (const word *)v;
            o[9] = from[0]; o[10] = from[1]; o[11] = from[2];
        }
        if (!q->hi.on)
            continue;
        const float *e = q->eye;
        if (q->hi.local) {
            float l[3], l2;
            __asm__ volatile("flds (%0)\n\tfsubs (%1)\n\tflds 4(%0)\n\tfsubs 4(%1)\n\tflds 8(%0)\n\tfsubs 8(%1)\n\t"
                             "fxch %%st(2)\n\tfstps (%2)\n\tfstps 4(%2)\n\tfstps 8(%2)"
                             :: "r"(e), "r"(p), "r"(l) : "memory", "st", "st(1)", "st(2)");
            if (facing(l, l, &l2)) {
                float by = by_root(&l2);
                mul1(w->e, l, &by);
            } else
                o[12] = o[13] = o[14] = 0;
            e = w->e;
        }
        facing(w->n, e, &w->nv);
    }
}

static void lit_direction(const struct alight *a, DWORD n, struct lit *w, const struct shading *q)
{
    struct high h;
    for (; n; n--, w++) {
        if (!facing(w->n, a->to, &h.nl))
            continue;
        add_mul1(w->sum, w->sum, a->gives, &h.nl);
        if (!q->hi.on)
            continue;
        h.nv = w->nv;
        h.lv = a->lv;
        if (q->hi.local)
            facing(w->e, a->to, &h.lv);
        if (highlight(&h, q->gloss))
            add_mul1(w->spec, w->spec, a->shines, &h.by);
    }
}

/* how much of a spot light comes to where rho is the cosine of the angle
 * between its axis and the direction to the vertex */
static float spot_part(const struct alight *a, float rho)
{
    if (rho <= a->cos_phi)
        return 0;
    if (rho >= a->cos_theta)
        return 1;
    float part = (rho - a->cos_phi) / (a->cos_theta - a->cos_phi);
    return a->falloff == 1.0f ? part : powf_(part, a->falloff);
}

/* The vector to a point light, its square and its product with the normal:
 * keep has the vector stored */
#define POINT_AT(keep0, keep1, keep2)                                                                                   \
    __asm__ volatile("flds (%0)\n\tfsubs (%1)\n\tflds 4(%0)\n\tfsubs 4(%1)\n\tflds 8(%0)\n\tfsubs 8(%1)\n\t"                   \
                     "fld %%st(2)\n\tfmul %%st(0)\n\tfld %%st(2)\n\tfmul %%st(0)\n\tfld %%st(2)\n\tfmul %%st(0)\n\t"           \
                     "fxch %%st(5)\n\t" keep0 "fmuls (%2)\n\tfxch %%st(4)\n\t" keep1 "fmuls 4(%2)\n\t"                 \
                     "fxch %%st(3)\n\t" keep2 "fmuls 8(%2)\n\tfxch %%st(1)\n\tfaddp %%st, %%st(2)\n\t"                 \
                     "fxch %%st(3)\n\tfaddp %%st, %%st(2)\n\tfaddp %%st, %%st(3)\n\tfaddp %%st, %%st(1)\n\t"           \
                     "fxch %%st(1)\n\tfstps (%3)\n\tfstps 4(%3)"                                                        \
                     :: "r"(a->at), "r"(p), "r"(w->n), "r"(&v) : "memory", "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)")

static void lit_point(const struct alight *a, const struct vsrc *s, DWORD first, DWORD n, struct lit *w)
{
    const float *p = (const float *)(s->pos + first * s->pos_s);
    int near2 = raw(&a->near2);
    for (; n; n--, w++, NEXT(p, s->pos_s)) {
        struct point v;
        POINT_AT("", "", "");
        if (raw(&v.square) > near2 || raw(&v.angle) <= 0)
            continue;
        if (a->even) {
            point_even(&v);
            add_mul1(w->sum, w->sum, a->gives, &v.n1);
        } else {
            point_light(&v, a->fade);
            float f = v.n1 * v.att;
            add_mul1(w->sum, w->sum, a->gives, &f);
        }
    }
}

/* the same for a spot light, one with an ambient colour, or highlights */
static void lit_place(const struct alight *a, const struct vsrc *s, DWORD first, DWORD n, struct lit *w, const struct shading *q)
{
    const float *p = (const float *)(s->pos + first * s->pos_s);
    for (; n; n--, w++, NEXT(p, s->pos_s)) {
        struct { struct point v; float l[3]; } u;
#define v u.v
        POINT_AT("fsts 28(%3)\n\t", "fsts 32(%3)\n\t", "fsts 36(%3)\n\t");
        if (raw(&v.square) > raw(&a->near2) || (raw(&v.angle) <= 0 && !a->ambient_on))
            continue;
        if (raw(&v.square) > 0)
            point_light(&v, a->fade);
        else {                          /* the light is in the vertex */
            v.by = v.n1 = 0;
            v.att = a->fade[0] > 0 ? 1 / a->fade[0] : 1;
        }
        if (a->even)
            v.att = 1;
        float lp;
        if (a->type == D3DLIGHT_SPOT) {
            facing(u.l, a->to, &lp);
            float part = spot_part(a, lp * v.by);
            if (!raw(&part))
                continue;
            v.att *= part;
        }
        if (a->ambient_on)
            add_mul1(w->glow, w->glow, a->glows, &v.att);
        if (raw(&v.n1) <= 0)
            continue;
        float f = v.n1 * v.att;
        add_mul1(w->sum, w->sum, a->gives, &f);
        if (!q->hi.on)
            continue;
        facing(u.l, q->hi.local ? w->e : q->eye, &lp);
        struct high h = { .nl = v.n1, .nv = w->nv, .lv = lp * v.by };
        if (highlight(&h, q->gloss)) {
            h.by *= v.att;
            add_mul1(w->spec, w->spec, a->shines, &h.by);
        }
#undef v
    }
}

/* the sums become colours */
static void lit_colours(const struct vsrc *s, DWORD k, DWORD n, struct lit *w, struct tlv *t, struct shading *q)
{
    for (; n; n--, k++, w++, t++) {
        DWORD c = q->tint && s->diffuse ? rd32(s->diffuse + k * s->diffuse_s) : 0xFFFFFFFF;
        float o[3];
        DWORD alpha = q->alpha, high = 0xFF000000;
        if (q->tint > 1) {
            unpack(c, q->cd);
            unpack(s->specular ? rd32(s->specular + k * s->specular_s) : 0, q->cs);
            for (int j = 0; j < 3; j++) {
                o[j] = (q->me[j] + q->ma[j] * (q->all[j] + w->glow[j]) + q->md[j] * w->sum[j]) * 255.0f + round1;
                w->spec[j] *= q->ms[j] * 255.0f;
            }
            alpha = to_255(q->md[3]) << 24;
        } else {
            if (q->tint) {
                float vb[3];
                bytes3(vb, c);
                add_mul3(o, q->dark, vb, w->sum);
                alpha = c & 0xFF000000;
            } else {
                o[0] = w->sum[0]; o[1] = w->sum[1]; o[2] = w->sum[2];
            }
            if (q->glow) {
                o[0] += w->glow[0]; o[1] += w->glow[1]; o[2] += w->glow[2];
            }
            o[0] += round1; o[1] += round1; o[2] += round1;
        }
        t->diffuse = pack(o) | alpha;
        if (q->hi.on) {
            o[0] = w->spec[0] + round1; o[1] = w->spec[1] + round1; o[2] = w->spec[2] + round1;
            high |= pack(o);
        }
        t->specular = high;
    }
}

/* The way to the viewer and the first light together: the root for the
 * vector's length is one long chain of products, each waiting for the last,
 * and the products of the light with the normal and the vector fit between.
 * v as for point_even; two gets both products, the second by the length. */
static inline void eye_and_light(struct point *v, const float *l, const float *n, const float *to, float *two)
{
    static const float k[2] = { 0.5f, 1.5f };
    v->guess.i = root_guess(&v->square);
    __asm__ volatile("flds 8(%0)\n\tfmul %%st(0)\n\tflds (%2)\n\tfmuls (%3)\n\tflds 4(%2)\n\tfmuls 4(%3)\n\t"
                     "fxch %%st(2)\n\tfmuls (%0)\n\tflds 8(%2)\n\tfmuls 8(%3)\n\tflds (%1)\n\tfmuls (%3)\n\t"
                     "fxch %%st(2)\n\tfmuls %5\n\tfxch %%st(4)\n\tfaddp %%st, %%st(3)\n\tflds 4(%1)\n\tfmuls 4(%3)\n\t"
                     "fxch %%st(4)\n\tfsubrs %6\n\tflds 8(%1)\n\tfmuls 8(%3)\n\tfxch %%st(2)\n\tfaddp %%st, %%st(4)\n\t"
                     "fmuls 8(%0)\n\tfxch %%st(4)\n\tfaddp %%st, %%st(2)\n\tfxch %%st(2)\n\tfstps (%4)\n\tfaddp %%st, %%st(1)\n\t"
                     "fxch %%st(1)\n\tfsts 12(%0)\n\tfmul %%st, %%st(1)\n\tfmuls 4(%0)\n\tfxch %%st(1)\n\tfstps 4(%4)\n\tfstps 16(%0)"
                     :: "r"(v), "r"(l), "r"(n), "r"(to), "r"(two), "m"(k[0]), "m"(k[1])
                     : "memory", "st", "st(1)", "st(2)", "st(3)", "st(4)", "st(5)");
}

/* Directional lights with highlights, one vertex after the other */
static __attribute__((noinline)) void light_high(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t,
                                                 const struct shading *q)
{
    static const float none[3];
    const struct alight *lights = d->alights, *end = lights + d->nactive;
    const float *b = s->normal ? (const float *)(s->normal + first * s->normal_s) : none;
    const float *p = (const float *)(s->pos + first * s->pos_s);
    const word *vc = q->tint && s->diffuse ? (const word *)(s->diffuse + first * s->diffuse_s) : NULL;
    DWORD normal_s = s->normal ? s->normal_s : 0;
    int shorter = raw(&q->shrink) != 0x3F800000;
    const float *start = q->tint ? none : q->dark, dark[3] = { q->dark[0] + round1, q->dark[1] + round1, q->dark[2] + round1 };
    const DWORD unlit = pack(dark);
    for (; n; n--, t++, NEXT(b, normal_s), NEXT(p, s->pos_s)) {
        struct { struct point v; float l[3]; } u;
        struct high h;
        float nn[3], sum[3], spec[3], nl, last, first_two[2];
        /* the last light, and its highlight, wait to be added with the rounding */
        const float *from = start, *gives = NULL, *high = none, *shines = NULL, *normal = b;
        if (q->norm)
            normal = unit(b, nn);
        else if (shorter) {
            mul1(nn, b, &q->shrink);
            normal = nn;
        }
        if (q->hi.local) {
#define v u.v
            const struct { float at[3]; } *a = (const void *)q->eye;
            const struct { const float *n; } to = { normal }, *w = &to;
            POINT_AT("fsts 28(%3)\n\t", "fsts 32(%3)\n\t", "fsts 36(%3)\n\t");
            if (raw(&v.square) > 0)
                eye_and_light(&v, u.l, normal, lights->to, first_two);
            else {
                v.by = v.n1 = first_two[1] = 0;
                facing(normal, lights->to, first_two);
            }
            h.nv = v.n1;
#undef v
        } else
            facing(normal, q->eye, &h.nv);
        for (const struct alight *a = lights; a < end; a++) {
            int again = q->hi.local && a == lights;     /* from eye_and_light */
            const word *is = again ? (const word *)first_two : (const word *)&nl;
            if (!again)
                facing(normal, a->to, &nl);
            if (raw(is) <= 0)
                continue;
            if (gives) {
                add_mul1(sum, from, gives, &last);
                from = sum;
            }
            gives = a->gives;
            *(word *)&h.nl = *(word *)&last = is[0];
            *(word *)&h.lv = again ? is[1] : *(const word *)&a->lv;
            if (q->hi.local && !again) {
                facing(u.l, a->to, &h.lv);
                h.lv *= u.v.by;
            }
            if (shines) {               /* h.by is the light's before */
                add_mul1(spec, high, shines, &h.by);
                high = spec;
                shines = NULL;
            }
            if (highlight(&h, q->gloss))
                shines = a->shines;
        }
        DWORD c = vc ? *vc : 0xFFFFFFFF, lit = unlit, shine = 0xFF000000;
        if (vc)
            NEXT(vc, s->diffuse_s);
        if (gives && vc) {
            float vb[3];
            bytes3(vb, c);
            add_mul1(sum, from, gives, &last);
            colour_mul3(sum, q->dark, vb, sum);
            lit = pack(sum);
        } else if (gives) {
            colour_mul1(sum, from, gives, &last);
            lit = pack(sum);
        }
        if (shines) {
            colour_mul1(spec, high, shines, &h.by);
            shine |= pack(spec);
        } else if (high == spec) {
            for (int j = 0; j < 3; j++)
                spec[j] += round1;
            shine |= pack(spec);
        }
        t->diffuse = lit | (vc ? c & 0xFF000000 : q->alpha);
        t->specular = shine;
    }
}
#undef POINT_AT

/* s: the vertices where the lights are (lights_turn) */
static void light_x87(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, struct shading *q)
{
    if (!q->points && q->tint < 2) {
        if (q->hi.on && d->nactive)
            light_high(d, s, first, n, t, q);
        else if (q->tint && s->diffuse)
            light_far_tint(d, s, first, n, t, q);
        else
            light_far_plain(d, s, first, n, t, q);
        return;
    }
    struct lit w[AT_ONCE];
    for (DWORD part; n; n -= part, first += part, t += part) {
        part = n < AT_ONCE ? n : AT_ONCE;
        lit_start(s, first, part, w, q);
        for (const struct alight *a = d->alights, *end = a + d->nactive; a < end; a++)
            if (a->type == D3DLIGHT_DIRECTIONAL)
                lit_direction(a, part, w, q);
            else if (a->type == D3DLIGHT_POINT && !q->hi.on && !a->ambient_on)
                lit_point(a, s, first, part, w);
            else
                lit_place(a, s, first, part, w, q);
        lit_colours(s, first, part, w, t, q);
    }
}

/* ------------------------------------------ fog and texture coordinates */

/* The fog goes into the specular colour's alpha. It is linear by the depth
 * mostly: one product, from 0 to 255. s: as the program gave it, or in
 * camera space (in_view) */
static inline void fog_put(struct tlv *t, const float *f)
{
    int i = raw(f) - 0x4B400000;
    if ((DWORD)i > 255)
        i = raw(f) < 0x4B400000 ? 0 : 255;
    ((BYTE *)&t->specular)[3] = (BYTE)i;
}

static __attribute__((noinline)) void fog_shade(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t,
                                                const struct shading *q, int in_view)
{
    const float *p = (const float *)(s->pos + first * s->pos_s);
    const float (*m)[4] = (const float (*)[4])&d->m_wv;
    float k[5];
    if (q->fog_linear && !q->range_fog) {
        for (int i = 0; i < 3; i++)
            k[i] = -(in_view ? (float)(i == 2) : m[i][2]) * q->fog_by;
        k[3] = (q->fog_end - (in_view ? 0 : m[3][2])) * q->fog_by;
        k[4] = round1;
        if (cpu_sse && n > 1) {
            fog_sse((const BYTE *)p, s->pos_s, n, t, k);
            return;
        }
        for (; n; n--, t++, NEXT(p, s->pos_s)) {
            float f;
            __asm__ volatile("flds (%0)\n\tfmuls (%1)\n\tflds 4(%0)\n\tfmuls 4(%1)\n\tflds 8(%0)\n\tfmuls 8(%1)\n\t"
                             "fxch %%st(2)\n\tfaddp %%st, %%st(1)\n\tfaddp %%st, %%st(1)\n\tfadds 12(%1)\n\tfadds 16(%1)\n\tfstps (%2)"
                             :: "r"(p), "r"(k), "r"(&f) : "memory", "st", "st(1)", "st(2)");
            fog_put(t, &f);
        }
        return;
    }
    DWORD mode = d->rs[D3DRENDERSTATE_FOGVERTEXMODE];
    for (; n; n--, t++, NEXT(p, s->pos_s)) {
        float pc[3], dist, f;
        const float *v = p;
        if (!in_view) {
            mul_row3(p, m, pc);
            v = pc;
        }
        dist = v[2];
        if (q->range_fog)
            dist = sqrtf_(dot3(v, v));
        f = q->fog_linear ? (q->fog_end - dist) * q->fog_by
                          : fog_factor(mode, q->fog_start, q->fog_end, q->fog_dens, dist) * 255.0f;
        f += round1;
        fog_put(t, &f);
    }
}

/* Coordinates through a texture matrix, or generated; view: the vertices in
 * camera space, with normals of length one, when a stage asks for them */
static __attribute__((noinline)) void sets_shade(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t,
                                                 const struct shading *q, const struct vsrc *view)
{
    static const float none[3];
    for (DWORD k = 0; k < n; k++, t++) {
        const float *pc = view ? (const float *)(view->pos + k * view->pos_s) : none;
        const float *nn = view && view->normal ? (const float *)(view->normal + k * view->normal_s) : none;
        texout_vertex(&q->to[0], s, first + k, pc, nn, q->hi.local, &t->u0, &t->v0);
        texout_vertex(&q->to[1], s, first + k, pc, nn, q->hi.local, &t->u1, &t->v1);
    }
}

/* A few vertices in camera space: for world and view matrices that change
 * angles, for several of them, and for generated texture coordinates */
struct in_view { float pos[3], n[3], unit[3]; };

static void to_view(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct in_view *o, int made)
{
    for (DWORD k = first; n; n--, k++, o++) {
        const float *p = (const float *)(s->pos + k * s->pos_s), *b = s->normal ? (const float *)(s->normal + k * s->normal_s) : NULL;
        o->n[0] = o->n[1] = o->n[2] = 0;
        if (d->nblend > 1) {
            float bw[4];
            blend_position(d, s, p, o->pos, bw);
            for (int m = 0; b && m < d->nblend; m++)
                for (int j = 0; j < 3; j++)
                    o->n[j] += bw[m] * (b[0] * d->m_nrmn[m][0][j] + b[1] * d->m_nrmn[m][1][j] + b[2] * d->m_nrmn[m][2][j]);
        } else {
            mul_row3(p, (const float (*)[4])&d->m_wv, o->pos);
            if (b)
                mul_normal(b, (const float (*)[3])d->m_nrm, o->n);
        }
        if (made) {
            o->unit[0] = o->unit[1] = o->unit[2] = 0;
            to_length(o->unit, o->n, 1);
        }
    }
}

/* Three coordinates for the stages with cube maps: a direction, so a
 * projection by the fourth one changes nothing. */
static void cubes_single(struct device *d, const struct vsrc *s, DWORD n)
{
    static const float none[3];
    const struct shading *q = &d->shade;
    struct in_view o[AT_ONCE];
    if (!d->normals && q->tneed)
        normals_update(d);
    for (DWORD k = 0; k < n; k++) {
        const struct in_view *v = &o[k % AT_ONCE];
        if (q->tneed && v == o)
            to_view(d, s, k, n - k < AT_ONCE ? n - k : AT_ONCE, o, 1);
        for (int st = 0; st < 2; st++) {
            const struct texout *to = &q->to[st];
            d->tw[k][st] = 0;
            if (!(d->cubes >> st & 1))
                continue;
            float in[4], r[4], *uv = st ? &d->tl[k].u1 : &d->tl[k].u0;
            texout_in(to, s, k, q->tneed ? v->pos : none, q->tneed ? v->unit : none, q->hi.local, in);
            if (to->m)
                texout_by(to, in, r);
            int have = to->m ? to->count : 3;
            for (int j = 0; j < 3; j++)
                *(j < 2 ? &uv[j] : &d->tw[k][st]) = j < have ? (to->m ? r : in)[j] : 0;
        }
    }
}

void geom_cubes(struct device *d, const struct vsrc *s, DWORD n)
{
    WORD cw = fpu_single();
    cubes_single(d, s, n);
    fpu_back(cw);
}

static void shading_from_states(struct device *d, const struct vsrc *s, int light)
{
    struct shading *q = &d->shade;
    const DWORD *rs = d->rs;
    d->turned = d->coloured = 0;
    q->fvf = s->fvf;
    q->light = light;
    q->tneed = texout_setup(d, s, q->to);
    q->sets_as_given = 1;               /* stage n takes set n as it is, or is off */
    int used = d->sets_given ? 0 : d->legacy || d->tss[1][D3DTSS_COLOROP] == D3DTOP_DISABLE ? 1 : 2;
    for (int st = 0; st < used; st++)
        if (q->to[st].gen || q->to[st].m || (d->tss[st][D3DTSS_TEXCOORDINDEX] & 0xFFFF) != (DWORD)st)
            q->sets_as_given = 0;
    /* and both sets are missing or have two numbers */
    q->plain_tex = q->sets_as_given && (s->ntex < 1 || s->tex_dim[0] > 1) && (s->ntex < 2 || s->tex_dim[1] > 1);

    q->fog = rs[D3DRENDERSTATE_FOGENABLE] && rs[D3DRENDERSTATE_FOGVERTEXMODE] != D3DFOG_NONE &&
             rs[D3DRENDERSTATE_FOGTABLEMODE] == D3DFOG_NONE;
    q->range_fog = rs[D3DRENDERSTATE_RANGEFOGENABLE] != 0;
    q->fog_start = as_float(rs[D3DRENDERSTATE_FOGSTART]);
    q->fog_end = as_float(rs[D3DRENDERSTATE_FOGEND]);
    q->fog_dens = as_float(rs[D3DRENDERSTATE_FOGDENSITY]);
    q->fog_linear = rs[D3DRENDERSTATE_FOGVERTEXMODE] == D3DFOG_LINEAR && q->fog_end != q->fog_start;
    q->fog_by = 255.0f / (q->fog_linear ? q->fog_end - q->fog_start : 1);

    /* material sources */
    int cv = rs[D3DRENDERSTATE_COLORVERTEX] && d->ver == 7;        /* before DirectX 7 lit vertices take the material only */
    q->from_v1 = q->from_v2 = 0;
#define FROM(state, part) material_source(cv ? (int)rs[state] : 0, s, &d->mat.part, q->cd, q->cs, &q->from_v1, &q->from_v2)
    q->md = FROM(D3DRENDERSTATE_DIFFUSEMATERIALSOURCE, diffuse);
    q->hi = (struct shiny){ d->mat.power, light && rs[D3DRENDERSTATE_SPECULARENABLE] && d->mat.power > 0,
                            rs[D3DRENDERSTATE_LOCALVIEWER] != 0 };
    /* without highlights the vertices' second colour, the usual source, is not looked at */
    q->ms = q->hi.on ? FROM(D3DRENDERSTATE_SPECULARMATERIALSOURCE, specular) : &d->mat.specular.r;
    q->ma = FROM(D3DRENDERSTATE_AMBIENTMATERIALSOURCE, ambient);
    q->me = FROM(D3DRENDERSTATE_EMISSIVEMATERIALSOURCE, emissive);
#undef FROM
    q->norm = rs[D3DRENDERSTATE_NORMALIZENORMALS] != 0;
    unpack(rs[D3DRENDERSTATE_AMBIENT], q->amb);
    if (d->drv->color_model == D3DCOLOR_MONO)
        mono3(q->amb);

    q->tint = !(q->from_v1 | q->from_v2) ? 0 :
              q->md == q->cd && q->ma == &d->mat.ambient.r && q->me == &d->mat.emissive.r && q->ms == &d->mat.specular.r ? 1 : 2;
    q->points = q->glow = 0;
    for (int i = 0; light && i < d->nactive; i++)
        if (d->alights[i].type != D3DLIGHT_DIRECTIONAL) {
            q->points = 1;
            q->glow |= d->alights[i].ambient_on;
        }

    /* what geom.c can copy on its way */
    q->carry = 0;
    if (q->plain_tex && s->ntex && d->nblend < 2) {
        q->carry = CARRY_UV0 | (s->ntex > 1 ? CARRY_UV1 : 0);
        if (!light && s->diffuse)
            q->carry |= CARRY_DIFFUSE | (s->specular ? CARRY_SPECULAR : 0);
    }
}

int geom_shading(struct device *d, const struct vsrc *s, int light)
{
    struct shading *q = &d->shade;
    if (q->fvf != s->fvf || q->light != light)
        shading_from_states(d, s, light);
    DWORD by = s->pos_s;
    q->carried = q->carry && s->tex_s[0] == by && (!(q->carry & CARRY_UV1) || s->tex_s[1] == by) &&
                 (!(q->carry & CARRY_DIFFUSE) || s->diffuse_s == by) && (!(q->carry & CARRY_SPECULAR) || s->specular_s == by)
                 ? q->carry : 0;
    return q->carried;
}

/* the colours of vertices without light, and the coordinates as they are,
 * where geom.c has not copied them */
static __attribute__((noinline)) void copy_rest(const struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t,
                                                int colours, int sets)
{
    for (DWORD k = first; n; n--, k++, t++) {
        if (colours) {
            t->diffuse = s->diffuse ? rd32(s->diffuse + k * s->diffuse_s) : 0xFFFFFFFF;
            t->specular = s->specular ? rd32(s->specular + k * s->specular_s) : 0;
        }
        if (sets)
            plain_uv(t, s, k);
    }
}

static void light(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t)
{
    (cpu_sse && d->shade.tint < 2 && n > 1 ? light_sse : light_x87)(d, s, first, n, t, &d->shade);
}

/* Colours, fog and texture coordinates, but for what geom_transform has
 * copied for the same vertices */
static void shade_single(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *t, int lit)
{
    struct shading *q = &d->shade;
    int colours = !lit && !(q->carried & CARRY_DIFFUSE), sets = q->sets_as_given && !(q->carried & CARRY_UV0);
    if (colours || sets)
        copy_rest(d, s, first, n, t, colours, sets);
    if (!d->normals && (lit || q->tneed))
        normals_update(d);
    if (lit && !d->coloured) {
        lights_colour(d, q);
        d->coloured = 1;
    }
    if (lit && !d->turned)
        d->turned = d->nblend < 2 && lights_turn(d, q, 0) ? 1 : 1 + lights_turn(d, q, 1);
    int view = (lit && d->turned == 2) || (q->fog && d->nblend > 1), made = !q->sets_as_given;
    if (!view && !(made && q->tneed)) {
        if (lit)
            light(d, s, first, n, t);
        if (made)
            sets_shade(d, s, first, n, t, q, NULL);
        if (q->fog)
            fog_shade(d, s, first, n, t, q, 0);
        return;
    }
    struct in_view o[AT_ONCE];
    struct vsrc v = *s, u;
    v.pos = (const BYTE *)o->pos;
    v.pos_s = v.normal_s = sizeof *o;
    if (s->normal)
        v.normal = (const BYTE *)o->n;
    u = v;
    if (s->normal)
        u.normal = (const BYTE *)o->unit;
    for (DWORD part; n; n -= part, first += part, t += part) {
        part = n < AT_ONCE ? n : AT_ONCE;
        to_view(d, s, first, part, o, made);
        if (s->diffuse)
            v.diffuse = s->diffuse + first * s->diffuse_s;
        if (s->specular)
            v.specular = s->specular + first * s->specular_s;
        if (lit) {
            if (d->turned == 2)
                light(d, &v, 0, part, t);
            else
                light(d, s, first, part, t);
        }
        if (made)
            sets_shade(d, s, first, part, t, q, &u);
        if (q->fog)
            fog_shade(d, &v, 0, part, t, q, 1);
    }
}

void geom_shade(struct device *d, const struct vsrc *s, DWORD first, DWORD n, struct tlv *out, int light)
{
    WORD cw = fpu_single();
    shade_single(d, s, first, n, out, light);
    fpu_back(cw);
}
