/* W98GL.DLL: Begin to End, the current vertex values, and a vertex on its
 * way from the program's coordinates to the window.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

/* ---- derived from matrices and switches, before the first vertex */

static void normal_matrix(struct gl *c)
{
    float inv[16];
    if (!mat_inv(inv, c->mv[c->mvtop].m))
        memcpy(inv, identity, sizeof inv);
    for (int r = 0; r < 3; r++)                 /* the inverse, transposed */
        for (int k = 0; k < 3; k++)
            c->nrm[r * 3 + k] = inv[r * 4 + k];
}

void vertex_derive(struct gl *c)
{
    struct state *s = &c->s;
    if (c->dirty & D_MATRIX) {
        const struct matrix *m = &c->mv[c->mvtop], *p = &c->proj[c->ptop];
        if (m->ident)
            c->mvp = *p;
        else if (p->ident)
            c->mvp = *m;
        else
            mat_mul4(c->mvp.m, p->m, m->m);
        c->mvp.ident = m->ident && p->ident;
        c->vs[0] = (float)s->view.w * 0.5f;
        c->vs[1] = (float)s->view.h * -0.5f;
        c->vs[2] = (s->view.f - s->view.n) * 0.5f;
        /* pixel centres at whole numbers. As on Windows 98 a centre on a
         * polygon's left edge is out and one on its right edge in. */
        c->vo[0] = (float)s->view.x + c->vs[0] - 0.5f + EDGE;
        c->vo[1] = (float)(c->d->h - s->view.y) + c->vs[1] - 0.5f;
        c->vo[2] = (s->view.f + s->view.n) * 0.5f;
    }
    c->user = 0;
    for (int i = 0; i < MAXCLIP; i++)
        c->user |= on(c, E_CLIP0 + i) << i;
    c->lit = on(c, E_LIGHTING);
    c->texgen = 0;
    for (int i = 0; i < 4; i++)
        c->texgen |= on(c, E_GEN_S + i) << i;
    int sphere = (c->texgen & 1 && s->tex.gen[0].mode == GL_SPHERE_MAP) || (c->texgen & 2 && s->tex.gen[1].mode == GL_SPHERE_MAP);
    c->need_tex = !c->d->ci && (on(c, E_TEXTURE_1D) || on(c, E_TEXTURE_2D) || c->rmode == GL_FEEDBACK);
    if (!c->need_tex)
        c->texgen = sphere = 0;
    c->need_normal = c->lit || sphere;
    c->need_eye = c->lit || c->texgen || c->user;
    c->need_z = on(c, E_FOG);
    if (c->need_normal && c->dirty & D_MATRIX)
        normal_matrix(c);
    if (c->lit && c->dirty & D_LIGHT)
        light_derive(c);
    c->dirty &= ~(D_MATRIX | D_LIGHT);          /* a switch turned on later sets them again */
}

/* ---- one vertex */

static inline DWORD outcode(const float *v, float w)
{
    return (DWORD)(v[0] < -w) | (DWORD)(v[0] > w) << 1 | (DWORD)(v[1] < -w) << 2 | (DWORD)(v[1] > w) << 3;
}

static inline DWORD bits_of(float f)
{
    union { float f; DWORD u; } x = { f };
    return x.u;
}

/* Triangles may reach this many times the volume's half width to a side
 * before they are cut: the rasterizer has room for that. */
#define GUARD 4

/* the window coordinates and outcodes from the clip coordinates */
void vtx_window(struct gl *c, struct vtx *v)
{
    float w = v->clip[3], z = v->clip[2];
    /* inside, as most are? The bits of positive floats order as they do */
    const DWORD m = 0x7FFFFFFF, most = bits_of(w);
    v->out = v->wide = 0;
    if (most - bits_of(1e-20f) >= 0x7F800000 - bits_of(1e-20f) || (bits_of(v->clip[0]) & m) > most || (bits_of(v->clip[1]) & m) > most ||
        (bits_of(z) & m) > most) {
        DWORD o = outcode(v->clip, w), deep = (DWORD)(z < -w) << 4 | (DWORD)(z > w) << 5;
        v->out = o | deep;
        v->wide = o ? outcode(v->clip, w * GUARD) | deep : deep;
        if (!(w > 1e-20f)) {
            v->wide |= 16;
            v->out |= 16;
        }
        if (v->wide)
            return;
    }
    float k = 1 / w;
    v->r.x = v->clip[0] * k * c->vs[0] + c->vo[0];
    v->r.y = v->clip[1] * k * c->vs[1] + c->vo[1];
    v->r.z = z * k * c->vs[2] + c->vo[2];
    v->r.w = k;
    if (c->need_tex) {
        float q = v->tex[3];
        if (q == 1 || q == 0) {
            v->r.u[0] = v->tex[0];
            v->r.v[0] = v->tex[1];
        } else {                                /* q divides per pixel, as w does */
            float i = 1 / q;
            v->r.u[0] = v->tex[0] * i;
            v->r.v[0] = v->tex[1] * i;
            v->r.w = k * q;
        }
    }
}

static inline void user_planes(struct gl *c, struct vtx *v)
{
    for (int i = 0; i < MAXCLIP; i++)
        if (c->user >> i & 1) {
            const float *p = c->s.trans.clip[i];
            if (p[0] * v->eye[0] + p[1] * v->eye[1] + p[2] * v->eye[2] + p[3] * v->eye[3] < 0) {
                v->out |= 64u << i;
                v->wide |= 64u << i;
            }
        }
}

void vtx_make(struct gl *c, struct vtx *v, float x, float y, float z, float w)
{
    const float *m = c->mvp.m;
    v->obj[0] = x; v->obj[1] = y; v->obj[2] = z; v->obj[3] = w;
    if (w == 1) {
        v->clip[0] = m[0] * x + m[4] * y + m[8] * z + m[12];
        v->clip[1] = m[1] * x + m[5] * y + m[9] * z + m[13];
        v->clip[2] = m[2] * x + m[6] * y + m[10] * z + m[14];
        v->clip[3] = m[3] * x + m[7] * y + m[11] * z + m[15];
    } else {
        mat_vec(v->clip, m, v->obj);
    }
    if (c->need_eye) {
        const struct matrix *e = &c->mv[c->mvtop];
        if (e->ident)
            copy4(v->eye, v->obj);
        else
            mat_vec(v->eye, e->m, v->obj);
    }
    if (c->need_normal) {
        const float *n = c->s.cur.normal, *k = c->nrm;
        float a = k[0] * n[0] + k[1] * n[1] + k[2] * n[2], b = k[3] * n[0] + k[4] * n[1] + k[5] * n[2];
        float d = k[6] * n[0] + k[7] * n[1] + k[8] * n[2];
        if (on(c, E_NORMALIZE)) {
            float l = a * a + b * b + d * d;
            if (l > 0) {
                l = 1 / sqrtf_(l);
                a *= l; b *= l; d *= l;
            }
        }
        v->normal[0] = a; v->normal[1] = b; v->normal[2] = d;
    }
    if (c->lit) {
        light_vertex(c, v);
    } else if (c->d->ci) {
        v->r.col[0] = v->r.col[1] = v->r.col[2] = clampf(c->s.cur.index, 0, 255);
        v->r.col[3] = 0;
    } else {
        copy4(v->r.col, c->ccol);
    }
    if (c->need_tex) {
        copy4(v->tex, c->s.cur.tex);
        if (c->texgen)
            texgen_vertex(c, v);
        const struct matrix *t = &c->texm[c->ttop];
        if (!t->ident)
            mat_vec(v->tex, t->m, v->tex);
    }
    v->r.spc[3] = 255;
    if (c->need_z) {
        const float *e = c->mv[c->mvtop].m;
        v->r.spc[3] = fog_at(c, fabsf_(e[2] * x + e[6] * y + e[10] * z + e[14] * w));
    }
    v->edge = 1;
    vtx_window(c, v);
    if (c->user)
        user_planes(c, v);
}

/* ---- primitives */

GLF(void, Begin)(GLenum mode)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (mode > GL_POLYGON)
        FAIL(c, GL_INVALID_ENUM);
    if (c->dirty) {
        if (c->dirty & D_RASTER)
            raster_derive(c);
        vertex_derive(c);
    }
    c->inside = (int)mode + 1;
    c->vn = 0;
    stip_reset(c);
}

static struct vtx *poly_slot(struct gl *c)
{
    if (c->vn == c->polymax) {
        int n = c->polymax ? c->polymax * 2 : 32;
        struct vtx *p = mem_alloc((unsigned)n * sizeof *p);
        if (!p)
            return NULL;
        if (c->poly) {
            memcpy(p, c->poly, (unsigned)c->vn * sizeof *p);
            mem_free(c->poly);
        }
        c->poly = p;
        c->polymax = n;
    }
    return &c->poly[c->vn];
}

void vertex4(struct gl *c, float x, float y, float z, float w)
{
    struct vtx *b = c->vb, *v, *p[4];
    int n = c->vn;
#define MAKE(slot) (v = (slot), vtx_make(c, v, x, y, z, w))
    switch (c->inside - 1) {
    case GL_POINTS:
        MAKE(&b[0]);
        prim_point(c, v);
        return;
    case GL_LINES:
        MAKE(&b[n]);
        if (!n) {
            c->vn = 1;
            return;
        }
        c->vn = 0;
        stip_reset(c);
        prim_line(c, &b[0], &b[1], &b[1]);
        return;
    case GL_LINE_STRIP: case GL_LINE_LOOP:      /* slot 2: a loop's first */
        MAKE(&b[n & 1]);
        if (n)
            prim_line(c, &b[(n & 1) ^ 1], v, v);
        else
            b[2] = *v;
        c->vn++;
        return;
    case GL_TRIANGLES:
        MAKE(&b[n]);
        v->edge = c->s.cur.edge;
        if (n < 2) {
            c->vn++;
            return;
        }
        c->vn = 0;
        p[0] = &b[0]; p[1] = &b[1]; p[2] = v;
        prim_poly(c, p, 3, v);
        return;
    case GL_TRIANGLE_STRIP:
        MAKE(&b[n % 3]);
        c->vn++;
        if (n < 2)
            return;
        p[n & 1] = &b[(n + 1) % 3];             /* n - 2 */
        p[~n & 1] = &b[(n + 2) % 3];
        p[2] = v;
        prim_poly(c, p, 3, v);
        return;
    case GL_TRIANGLE_FAN:
        MAKE(&b[n ? 1 + (n & 1) : 0]);
        c->vn++;
        if (n < 2)
            return;
        p[0] = &b[0]; p[1] = &b[1 + (~n & 1)]; p[2] = v;
        prim_poly(c, p, 3, v);
        return;
    case GL_QUADS:
        MAKE(&b[n]);
        v->edge = c->s.cur.edge;
        if (n < 3) {
            c->vn++;
            return;
        }
        c->vn = 0;
        for (int i = 0; i < 4; i++)
            p[i] = &b[i];
        prim_poly(c, p, 4, v);
        return;
    case GL_QUAD_STRIP:
        MAKE(&b[n & 3]);
        c->vn++;
        if (n < 3 || !(n & 1))
            return;
        p[0] = &b[(n + 1) & 3]; p[1] = &b[(n + 2) & 3]; p[2] = v; p[3] = &b[(n + 3) & 3];
        prim_poly(c, p, 4, v);
        return;
    case GL_POLYGON:
        if (!(v = poly_slot(c)))
            FAIL(c, GL_OUT_OF_MEMORY);
        vtx_make(c, v, x, y, z, w);
        v->edge = c->s.cur.edge;
        c->vn++;
        return;
    }
#undef MAKE
}

GLF(void, End)(void)
{
    struct gl *c = cur();
    if (!c->inside)
        FAIL(c, GL_INVALID_OPERATION);
    int mode = c->inside - 1, n = c->vn;
    if (mode == GL_LINE_LOOP && n > 1) {
        prim_line(c, &c->vb[(n - 1) & 1], &c->vb[2], &c->vb[2]);
    } else if (mode == GL_POLYGON && n > 2) {
        struct vtx *few[32], **p = n <= 32 ? few : mem_alloc((unsigned)n * sizeof *p);
        if (p) {
            for (int i = 0; i < n; i++)
                p[i] = &c->poly[i];
            prim_poly(c, p, n, p[0]);
            if (p != few)
                mem_free(p);
        }
    }
    c->inside = 0;
    if (c->sw.t.bits == c->d->front.bits)
        flush_front(c, 0);
}

/* ---- the current values. A colour is kept twice: as set and, for
 * vertices, cut to 0..1 and times 255. */

static inline void color(struct gl *c, float r, float g, float b, float a)
{
    set4(c->s.cur.color, r, g, b, a);
    set4(c->ccol, clamp01(r) * 255, clamp01(g) * 255, clamp01(b) * 255, clamp01(a) * 255);
    if (on(c, E_COLOR_MATERIAL))
        color_material(c);
}
static inline void color_bytes(struct gl *c, DWORD r, DWORD g, DWORD b, DWORD a)
{
    const float k = 1 / 255.0f;
    float fr = (float)(int)r, fg = (float)(int)g, fb = (float)(int)b, fa = (float)(int)a;
    set4(c->ccol, fr, fg, fb, fa);
    set4(c->s.cur.color, fr * k, fg * k, fb * k, fa * k);
    if (on(c, E_COLOR_MATERIAL))
        color_material(c);
}

/* integers to 0..1 or -1..1 */
#define N_f(v) (v)
#define N_d(v) ((float)(v))
#define N_b(v) ((2 * (float)(v) + 1) * (1 / 255.0f))
#define N_s(v) ((2 * (float)(v) + 1) * (1 / 65535.0f))
#define N_i(v) ((2 * (float)(v) + 1) * (1 / 4294967295.0f))
#define N_us(v) ((float)(v) * (1 / 65535.0f))
#define N_ui(v) ((float)(v) * (1 / 4294967295.0f))

#define COLOR(T, t)                                                                                               \
    GLF(void, Color3##t)(T r, T g, T b) { color(cur(), N_##t(r), N_##t(g), N_##t(b), 1); }                        \
    GLF(void, Color3##t##v)(const T *v) { color(cur(), N_##t(v[0]), N_##t(v[1]), N_##t(v[2]), 1); }               \
    GLF(void, Color4##t)(T r, T g, T b, T a) { color(cur(), N_##t(r), N_##t(g), N_##t(b), N_##t(a)); }            \
    GLF(void, Color4##t##v)(const T *v) { color(cur(), N_##t(v[0]), N_##t(v[1]), N_##t(v[2]), N_##t(v[3])); }
COLOR(GLfloat, f)
COLOR(GLdouble, d)
COLOR(GLbyte, b)
COLOR(GLshort, s)
COLOR(GLint, i)
COLOR(GLushort, us)
COLOR(GLuint, ui)
GLF(void, Color3ub)(GLubyte r, GLubyte g, GLubyte b) { color_bytes(cur(), r, g, b, 255); }
GLF(void, Color3ubv)(const GLubyte *v) { color_bytes(cur(), v[0], v[1], v[2], 255); }
GLF(void, Color4ub)(GLubyte r, GLubyte g, GLubyte b, GLubyte a) { color_bytes(cur(), r, g, b, a); }
GLF(void, Color4ubv)(const GLubyte *v) { color_bytes(cur(), v[0], v[1], v[2], v[3]); }

#define INDEX(T, t)                                                       \
    GLF(void, Index##t)(T i) { cur()->s.cur.index = (float)i; }           \
    GLF(void, Index##t##v)(const T *i) { cur()->s.cur.index = (float)*i; }
INDEX(GLfloat, f)
INDEX(GLdouble, d)
INDEX(GLshort, s)
INDEX(GLint, i)
INDEX(GLubyte, ub)

GLF(void, EdgeFlag)(GLboolean e) { cur()->s.cur.edge = !!e; }
GLF(void, EdgeFlagv)(const GLboolean *e) { cur()->s.cur.edge = !!*e; }

static inline void normal(float x, float y, float z)
{
    struct gl *c = cur();
    c->s.cur.normal[0] = x;
    c->s.cur.normal[1] = y;
    c->s.cur.normal[2] = z;
}
#define NORMAL(T, t)                                                                      \
    GLF(void, Normal3##t)(T x, T y, T z) { normal(N_##t(x), N_##t(y), N_##t(z)); }        \
    GLF(void, Normal3##t##v)(const T *v) { normal(N_##t(v[0]), N_##t(v[1]), N_##t(v[2])); }
NORMAL(GLfloat, f)
NORMAL(GLdouble, d)
NORMAL(GLbyte, b)
NORMAL(GLshort, s)
NORMAL(GLint, i)

#define F(v) ((float)(v))
static inline void texcoord(float s, float t, float r, float q) { set4(cur()->s.cur.tex, s, t, r, q); }
#define TEXCOORD(T, t)                                                                           \
    GLF(void, TexCoord1##t)(T s) { texcoord(F(s), 0, 0, 1); }                                    \
    GLF(void, TexCoord1##t##v)(const T *v) { texcoord(F(v[0]), 0, 0, 1); }                       \
    GLF(void, TexCoord2##t)(T s, T u) { texcoord(F(s), F(u), 0, 1); }                            \
    GLF(void, TexCoord2##t##v)(const T *v) { texcoord(F(v[0]), F(v[1]), 0, 1); }                 \
    GLF(void, TexCoord3##t)(T s, T u, T r) { texcoord(F(s), F(u), F(r), 1); }                    \
    GLF(void, TexCoord3##t##v)(const T *v) { texcoord(F(v[0]), F(v[1]), F(v[2]), 1); }           \
    GLF(void, TexCoord4##t)(T s, T u, T r, T q) { texcoord(F(s), F(u), F(r), F(q)); }            \
    GLF(void, TexCoord4##t##v)(const T *v) { texcoord(F(v[0]), F(v[1]), F(v[2]), F(v[3])); }
TEXCOORD(GLfloat, f)
TEXCOORD(GLdouble, d)
TEXCOORD(GLshort, s)
TEXCOORD(GLint, i)

#define VERTEX(T, t)                                                                                              \
    GLF(void, Vertex2##t)(T x, T y) { vertex4(cur(), F(x), F(y), 0, 1); }                                         \
    GLF(void, Vertex2##t##v)(const T *v) { vertex4(cur(), F(v[0]), F(v[1]), 0, 1); }                              \
    GLF(void, Vertex3##t)(T x, T y, T z) { vertex4(cur(), F(x), F(y), F(z), 1); }                                 \
    GLF(void, Vertex3##t##v)(const T *v) { vertex4(cur(), F(v[0]), F(v[1]), F(v[2]), 1); }                        \
    GLF(void, Vertex4##t)(T x, T y, T z, T w) { vertex4(cur(), F(x), F(y), F(z), F(w)); }                         \
    GLF(void, Vertex4##t##v)(const T *v) { vertex4(cur(), F(v[0]), F(v[1]), F(v[2]), F(v[3])); }                  \
    GLF(void, Rect##t)(T x1, T y1, T x2, T y2) { rect(F(x1), F(y1), F(x2), F(y2)); }                              \
    GLF(void, Rect##t##v)(const T *a, const T *b) { rect(F(a[0]), F(a[1]), F(b[0]), F(b[1])); }

static void rect(float x1, float y1, float x2, float y2)
{
    struct gl *c = cur();
    OUTSIDE(c);
    s_Begin(GL_POLYGON);
    vertex4(c, x1, y1, 0, 1);
    vertex4(c, x2, y1, 0, 1);
    vertex4(c, x2, y2, 0, 1);
    vertex4(c, x1, y2, 0, 1);
    s_End();
}
VERTEX(GLfloat, f)
VERTEX(GLdouble, d)
VERTEX(GLshort, s)
VERTEX(GLint, i)
