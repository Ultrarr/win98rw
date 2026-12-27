/* W98GL.DLL: evaluators: curves and surfaces of Bezier's kind.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

enum { MAXORDER = 30 };
enum { K_COLOR, K_INDEX, K_NORMAL, K_TEX1, K_TEX2, K_TEX3, K_TEX4, K_VERTEX3, K_VERTEX4 };
const BYTE map_size[9] = { 4, 1, 3, 1, 2, 3, 4, 3, 4 };

void eval_free(struct gl *c)
{
    for (int i = 0; i < 9; i++) {
        if (c->m1[i].p)
            mem_free(c->m1[i].p);
        if (c->m2[i].p)
            mem_free(c->m2[i].p);
    }
}

static inline float number(const void *p, int i, int dbl) { return dbl ? (float)((const double *)p)[i] : ((const float *)p)[i]; }

static void map1(GLenum t, float u1, float u2, int stride, int order, const void *p, int dbl)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (t < GL_MAP1_COLOR_4 || t > GL_MAP1_VERTEX_4)
        FAIL(c, GL_INVALID_ENUM);
    struct map1 *m = &c->m1[t - GL_MAP1_COLOR_4];
    int k = map_size[t - GL_MAP1_COLOR_4];
    if (u1 == u2 || stride < k || order < 1 || order > MAXORDER)
        FAIL(c, GL_INVALID_VALUE);
    float *q = mem_alloc_raw((unsigned)(order * k) * 4);
    if (!q)
        FAIL(c, GL_OUT_OF_MEMORY);
    for (int i = 0; i < order * k; i++)
        q[i] = number(p, i / k * stride + i % k, dbl);
    if (m->p)
        mem_free(m->p);
    *m = (struct map1){ order, k, u1, u2, q };
}
GLF(void, Map1f)(GLenum t, GLfloat a, GLfloat b, GLint s, GLint o, const GLfloat *p) { map1(t, a, b, s, o, p, 0); }
GLF(void, Map1d)(GLenum t, GLdouble a, GLdouble b, GLint s, GLint o, const GLdouble *p) { map1(t, (float)a, (float)b, s, o, p, 1); }

static void map2(GLenum t, float u1, float u2, int us, int uo, float v1, float v2, int vs, int vo, const void *p, int dbl)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (t < GL_MAP2_COLOR_4 || t > GL_MAP2_VERTEX_4)
        FAIL(c, GL_INVALID_ENUM);
    struct map2 *m = &c->m2[t - GL_MAP2_COLOR_4];
    int k = map_size[t - GL_MAP2_COLOR_4];
    if (u1 == u2 || v1 == v2 || us < k || vs < k || uo < 1 || uo > MAXORDER || vo < 1 || vo > MAXORDER)
        FAIL(c, GL_INVALID_VALUE);
    float *q = mem_alloc_raw((unsigned)(uo * vo * k) * 4), *o = q;
    if (!q)
        FAIL(c, GL_OUT_OF_MEMORY);
    for (int i = 0; i < uo; i++)
        for (int j = 0; j < vo; j++)
            for (int n = 0; n < k; n++)
                *o++ = number(p, i * us + j * vs + n, dbl);
    if (m->p)
        mem_free(m->p);
    *m = (struct map2){ uo, vo, k, u1, u2, v1, v2, q };
}
GLF(void, Map2f)(GLenum t, GLfloat a, GLfloat b, GLint us, GLint uo, GLfloat d, GLfloat e, GLint vs, GLint vo, const GLfloat *p)
{
    map2(t, a, b, us, uo, d, e, vs, vo, p, 0);
}
GLF(void, Map2d)(GLenum t, GLdouble a, GLdouble b, GLint us, GLint uo, GLdouble d, GLdouble e, GLint vs, GLint vo, const GLdouble *p)
{
    map2(t, (float)a, (float)b, us, uo, (float)d, (float)e, vs, vo, p, 1);
}

/* The point at t (0..1) of n control points of k numbers, by Horner's rule
 * on the Bernstein polynomials; d, if not NULL: the derivative. */
static void curve(const float *p, int n, int step, int k, float t, float *o, float *d)
{
    float s = 1 - t;
    if (d) {
        float a[4], b[4];
        if (n < 2) {
            for (int i = 0; i < k; i++)
                d[i] = 0;
        } else {                                /* the difference of the two curves of one order less */
            curve(p, n - 1, step, k, t, a, NULL);
            curve(p + step, n - 1, step, k, t, b, NULL);
            for (int i = 0; i < k; i++)
                d[i] = (b[i] - a[i]) * (float)(n - 1);
        }
    }
    for (int i = 0; i < k; i++)
        o[i] = p[i];
    float w = 1, binom = 1;
    for (int j = 1; j < n; j++) {
        w *= t;
        binom = binom * (float)(n - j) / (float)j;
        p += step;
        for (int i = 0; i < k; i++)
            o[i] = o[i] * s + binom * w * p[i];
    }
}

static void surface(const struct map2 *m, float u, float v, float *o, float *du, float *dv)
{
    float row[MAXORDER][4], drow[MAXORDER][4];
    int k = m->k;
    u = (u - m->u1) / (m->u2 - m->u1);
    v = (v - m->v1) / (m->v2 - m->v1);
    for (int i = 0; i < m->uorder; i++)
        curve(m->p + i * m->vorder * k, m->vorder, k, k, v, row[i], dv ? drow[i] : NULL);
    curve(row[0], m->uorder, 4, k, u, o, du);
    if (dv)
        curve(drow[0], m->uorder, 4, k, u, dv, NULL);
}

static void normal_of(const float *p, const float *du, const float *dv, int four, float *n)
{
    float a[3], b[3];
    for (int i = 0; i < 3; i++) {
        a[i] = four ? du[i] * p[3] - p[i] * du[3] : du[i];
        b[i] = four ? dv[i] * p[3] - p[i] * dv[3] : dv[i];
    }
    n[0] = a[1] * b[2] - a[2] * b[1];
    n[1] = a[2] * b[0] - a[0] * b[2];
    n[2] = a[0] * b[1] - a[1] * b[0];
    float l = n[0] * n[0] + n[1] * n[1] + n[2] * n[2];
    if (l > 0) {
        l = 1 / sqrtf_(l);
        n[0] *= l; n[1] *= l; n[2] *= l;
    }
}

/* A vertex from the maps that are on. The program's current values are
 * there again afterwards. */
static void eval(struct gl *c, int two, float u, float v)
{
    int e = two ? E_MAP2 : E_MAP1;
    float keep[4 + 1 + 3 + 4], kept[4], o[4], du[4], dv[4];
    memcpy(keep, c->s.cur.color, sizeof keep);
    copy4(kept, c->ccol);
#define AT(n) (two ? surface(&c->m2[n], u, v, o, NULL, NULL) :                                              \
               curve(c->m1[n].p, c->m1[n].order, c->m1[n].k, c->m1[n].k, (u - c->m1[n].u1) / (c->m1[n].u2 - c->m1[n].u1), o, NULL))
#define HAS(n) (on(c, e + (n)) && (two ? c->m2[n].p : c->m1[n].p))
    if (HAS(K_COLOR)) {
        AT(K_COLOR);
        s_Color4fv(o);
    }
    if (HAS(K_INDEX)) {
        AT(K_INDEX);
        c->s.cur.index = o[0];
    }
    if (HAS(K_NORMAL)) {
        AT(K_NORMAL);
        s_Normal3fv(o);
    }
    for (int k = K_TEX4; k >= K_TEX1; k--)
        if (HAS(k)) {
            AT(k);
            float *t = c->s.cur.tex;
            t[1] = t[2] = 0;
            t[3] = 1;
            memcpy(t, o, (unsigned)map_size[k] * 4);
            break;
        }
    int k = HAS(K_VERTEX4) ? K_VERTEX4 : HAS(K_VERTEX3) ? K_VERTEX3 : 0;
    if (k) {
        o[3] = 1;
        if (two && on(c, E_AUTO_NORMAL)) {
            surface(&c->m2[k], u, v, o, du, dv);
            normal_of(o, du, dv, k == K_VERTEX4, c->s.cur.normal);
        } else {
            AT(k);
        }
        vertex4(c, o[0], o[1], o[2], k == K_VERTEX4 ? o[3] : 1);
    }
    memcpy(c->s.cur.color, keep, sizeof keep);
    copy4(c->ccol, kept);
#undef AT
#undef HAS
}

GLF(void, EvalCoord1f)(GLfloat u) { eval(cur(), 0, u, 0); }
GLF(void, EvalCoord1fv)(const GLfloat *u) { eval(cur(), 0, *u, 0); }
GLF(void, EvalCoord1d)(GLdouble u) { eval(cur(), 0, (float)u, 0); }
GLF(void, EvalCoord1dv)(const GLdouble *u) { eval(cur(), 0, (float)*u, 0); }
GLF(void, EvalCoord2f)(GLfloat u, GLfloat v) { eval(cur(), 1, u, v); }
GLF(void, EvalCoord2fv)(const GLfloat *u) { eval(cur(), 1, u[0], u[1]); }
GLF(void, EvalCoord2d)(GLdouble u, GLdouble v) { eval(cur(), 1, (float)u, (float)v); }
GLF(void, EvalCoord2dv)(const GLdouble *u) { eval(cur(), 1, (float)u[0], (float)u[1]); }

GLF(void, MapGrid1f)(GLint n, GLfloat a, GLfloat b)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (n < 1)
        FAIL(c, GL_INVALID_VALUE);
    c->s.grid.n1 = n;
    c->s.grid.u1 = a;
    c->s.grid.u2 = b;
}
GLF(void, MapGrid1d)(GLint n, GLdouble a, GLdouble b) { s_MapGrid1f(n, (float)a, (float)b); }
GLF(void, MapGrid2f)(GLint nu, GLfloat a, GLfloat b, GLint nv, GLfloat d, GLfloat e)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (nu < 1 || nv < 1)
        FAIL(c, GL_INVALID_VALUE);
    c->s.grid.n2u = nu;
    c->s.grid.n2v = nv;
    c->s.grid.u21 = a;
    c->s.grid.u22 = b;
    c->s.grid.v21 = d;
    c->s.grid.v22 = e;
}
GLF(void, MapGrid2d)(GLint nu, GLdouble a, GLdouble b, GLint nv, GLdouble d, GLdouble e)
{
    s_MapGrid2f(nu, (float)a, (float)b, nv, (float)d, (float)e);
}

static float grid(float a, float b, int n, int i) { return i == n ? b : a + (b - a) / (float)n * (float)i; }
static float grid_u(const struct gl *c, int i) { return grid(c->s.grid.u21, c->s.grid.u22, c->s.grid.n2u, i); }
static float grid_v(const struct gl *c, int i) { return grid(c->s.grid.v21, c->s.grid.v22, c->s.grid.n2v, i); }

GLF(void, EvalPoint1)(GLint i)
{
    struct gl *c = cur();
    eval(c, 0, grid(c->s.grid.u1, c->s.grid.u2, c->s.grid.n1, i), 0);
}
GLF(void, EvalPoint2)(GLint i, GLint j)
{
    struct gl *c = cur();
    eval(c, 1, grid_u(c, i), grid_v(c, j));
}
GLF(void, EvalMesh1)(GLenum mode, GLint a, GLint b)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (mode != GL_POINT && mode != GL_LINE)
        FAIL(c, GL_INVALID_ENUM);
    s_Begin(mode == GL_POINT ? GL_POINTS : GL_LINE_STRIP);
    for (int i = a; i <= b; i++)
        s_EvalPoint1(i);
    s_End();
}
GLF(void, EvalMesh2)(GLenum mode, GLint a, GLint b, GLint d, GLint e)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (mode != GL_POINT && mode != GL_LINE && mode != GL_FILL)
        FAIL(c, GL_INVALID_ENUM);
    if (mode == GL_FILL) {
        for (int i = a; i < b; i++) {
            s_Begin(GL_QUAD_STRIP);
            for (int j = d; j <= e; j++) {
                s_EvalPoint2(i, j);
                s_EvalPoint2(i + 1, j);
            }
            s_End();
        }
        return;
    }
    if (mode == GL_POINT)
        s_Begin(GL_POINTS);
    for (int j = d; j <= e; j++) {
        if (mode == GL_LINE)
            s_Begin(GL_LINE_STRIP);
        for (int i = a; i <= b; i++)
            s_EvalPoint2(i, j);
        if (mode == GL_LINE)
            s_End();
    }
    for (int i = a; mode == GL_LINE && i <= b; i++) {
        s_Begin(GL_LINE_STRIP);
        for (int j = d; j <= e; j++)
            s_EvalPoint2(i, j);
        s_End();
    }
    if (mode == GL_POINT)
        s_End();
}

/* ---- questions */

static int map_value(struct gl *c, GLenum t, GLenum q, int i, float *v)
{
    int two = t >= GL_MAP2_COLOR_4, k = (int)(t - (two ? GL_MAP2_COLOR_4 : GL_MAP1_COLOR_4));
    if (k < 0 || k > 8 || q < GL_COEFF || q > GL_DOMAIN) {
        gl_err(c, GL_INVALID_ENUM);
        return 0;
    }
    /* a map never set: order 1, one point */
    static const float first[9][4] = { { 1, 1, 1, 1 }, { 1 }, { 0, 0, 1 }, { 0 }, { 0 }, { 0 }, { 0, 0, 0, 1 }, { 0 }, { 0, 0, 0, 1 } };
    const struct map1 *a = &c->m1[k];
    const struct map2 *b = &c->m2[k];
    int uo = two ? b->uorder : a->order, vo = two ? b->vorder : 1;
    const float *p = two ? b->p : a->p;
    if (!p) {
        uo = vo = 1;
        p = first[k];
    }
    if (q == GL_COEFF) {
        if (i >= uo * vo * map_size[k])
            return 0;
        *v = p[i];
    } else if (q == GL_ORDER) {
        if (i > two)
            return 0;
        *v = (float)(i ? vo : uo);
    } else {
        static const float unit[4] = { 0, 1, 0, 1 };
        if (i >= (two ? 4 : 2))
            return 0;
        *v = p == first[k] ? unit[i] : two ? (&b->u1)[i] : (&a->u1)[i];
    }
    return 1;
}
#define GETMAP(T, t, conv)                                              \
    GLF(void, GetMap##t##v)(GLenum target, GLenum q, T *v)              \
    {                                                                   \
        struct gl *c = cur();                                           \
        float f;                                                        \
        OUTSIDE(c);                                                     \
        for (int i = 0; map_value(c, target, q, i, &f); i++)            \
            v[i] = (T)conv(f);                                          \
    }
GETMAP(GLfloat, f, )
GETMAP(GLdouble, d, )
GETMAP(GLint, i, f2i)
