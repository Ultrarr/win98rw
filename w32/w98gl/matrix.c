/* W98GL.DLL: matrices. Column-major as programs give them: m[4 * column + row].
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

const float identity[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

void mat_mul4(float *d, const float *a, const float *b)
{
    float r[16];
    for (int j = 0; j < 16; j += 4)
        for (int i = 0; i < 4; i++)
            r[j + i] = a[i] * b[j] + a[4 + i] * b[j + 1] + a[8 + i] * b[j + 2] + a[12 + i] * b[j + 3];
    memcpy(d, r, sizeof r);
}

void mat_vec(float *d, const float *m, const float *v)
{
    float x = v[0], y = v[1], z = v[2], w = v[3];
    for (int i = 0; i < 4; i++)
        d[i] = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i] * w;
}

/* by Gauss and Jordan; 0: singular, d is the identity */
int mat_inv(float *d, const float *m)
{
    float a[4][8];
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 4; k++) {
            a[r][k] = m[k * 4 + r];
            a[r][k + 4] = r == k;
        }
    for (int k = 0; k < 4; k++) {
        int p = k;
        for (int r = k + 1; r < 4; r++)
            if (fabsf_(a[r][k]) > fabsf_(a[p][k]))
                p = r;
        if (a[p][k] == 0) {
            memcpy(d, identity, sizeof identity);
            return 0;
        }
        if (p != k)
            for (int i = 0; i < 8; i++) {
                float t = a[p][i];
                a[p][i] = a[k][i];
                a[k][i] = t;
            }
        float f = 1 / a[k][k];
        for (int i = 0; i < 8; i++)
            a[k][i] *= f;
        for (int r = 0; r < 4; r++)
            if (r != k && (f = a[r][k]) != 0)
                for (int i = 0; i < 8; i++)
                    a[r][i] -= f * a[k][i];
    }
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 4; k++)
            d[k * 4 + r] = a[r][k + 4];
    return 1;
}

static struct matrix *top(struct gl *c)
{
    c->dirty |= D_MATRIX;
    return c->s.trans.mode == GL_MODELVIEW ? &c->mv[c->mvtop] : c->s.trans.mode == GL_PROJECTION ? &c->proj[c->ptop] : &c->texm[c->ttop];
}

static void set(struct matrix *t, const float *m)
{
    memcpy(t->m, m, sizeof t->m);
    t->ident = !memcmp(m, identity, sizeof t->m);
}

static void mult(struct gl *c, const float *m)
{
    struct matrix *t = top(c);
    if (t->ident) {
        set(t, m);
        return;
    }
    mat_mul4(t->m, t->m, m);
}

static void narrow(float *f, const GLdouble *d)
{
    for (int i = 0; i < 16; i++)
        f[i] = (float)d[i];
}

GLF(void, MatrixMode)(GLenum m)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (m != GL_MODELVIEW && m != GL_PROJECTION && m != GL_TEXTURE)
        FAIL(c, GL_INVALID_ENUM);
    c->s.trans.mode = m;
}

GLF(void, LoadIdentity)(void)
{
    struct gl *c = cur();
    OUTSIDE(c);
    set(top(c), identity);
}
GLF(void, LoadMatrixf)(const GLfloat *m)
{
    struct gl *c = cur();
    OUTSIDE(c);
    set(top(c), m);
}
GLF(void, LoadMatrixd)(const GLdouble *m)
{
    struct gl *c = cur();
    float f[16];
    OUTSIDE(c);
    narrow(f, m);
    set(top(c), f);
}
GLF(void, MultMatrixf)(const GLfloat *m)
{
    struct gl *c = cur();
    OUTSIDE(c);
    mult(c, m);
}
GLF(void, MultMatrixd)(const GLdouble *m)
{
    struct gl *c = cur();
    float f[16];
    OUTSIDE(c);
    narrow(f, m);
    mult(c, f);
}

GLF(void, PushMatrix)(void)
{
    struct gl *c = cur();
    OUTSIDE(c);
    struct matrix *t = top(c);
    GLenum m = c->s.trans.mode;
    int *n = m == GL_MODELVIEW ? &c->mvtop : m == GL_PROJECTION ? &c->ptop : &c->ttop;
    if (*n + 1 >= (m == GL_MODELVIEW ? MVDEPTH : m == GL_PROJECTION ? PDEPTH : TDEPTH))
        FAIL(c, GL_STACK_OVERFLOW);
    t[1] = t[0];
    ++*n;
}
GLF(void, PopMatrix)(void)
{
    struct gl *c = cur();
    OUTSIDE(c);
    top(c);
    GLenum m = c->s.trans.mode;
    int *n = m == GL_MODELVIEW ? &c->mvtop : m == GL_PROJECTION ? &c->ptop : &c->ttop;
    if (!*n)
        FAIL(c, GL_STACK_UNDERFLOW);
    --*n;
}

static void sincos_(double a, float *s, float *k)
{
    double x, y;
    __asm__("fsincos" : "=t"(y), "=u"(x) : "0"(a));
    *s = (float)x;
    *k = (float)y;
}

GLF(void, Rotatef)(GLfloat a, GLfloat x, GLfloat y, GLfloat z)
{
    struct gl *c = cur();
    OUTSIDE(c);
    float l = sqrtf_(x * x + y * y + z * z), s, k;
    if (l == 0)
        return;
    x /= l; y /= l; z /= l;
    sincos_((double)a * 0.017453292519943295, &s, &k);
    float t = 1 - k;
    const float m[16] = { x * x * t + k, x * y * t + z * s, x * z * t - y * s, 0, x * y * t - z * s, y * y * t + k, y * z * t + x * s, 0,
                          x * z * t + y * s, y * z * t - x * s, z * z * t + k, 0, 0, 0, 0, 1 };
    mult(c, m);
}
GLF(void, Rotated)(GLdouble a, GLdouble x, GLdouble y, GLdouble z) { s_Rotatef((float)a, (float)x, (float)y, (float)z); }

GLF(void, Scalef)(GLfloat x, GLfloat y, GLfloat z)
{
    struct gl *c = cur();
    OUTSIDE(c);
    struct matrix *t = top(c);
    for (int i = 0; i < 4; i++) {
        t->m[i] *= x;
        t->m[4 + i] *= y;
        t->m[8 + i] *= z;
    }
    t->ident = 0;
}
GLF(void, Scaled)(GLdouble x, GLdouble y, GLdouble z) { s_Scalef((float)x, (float)y, (float)z); }

GLF(void, Translatef)(GLfloat x, GLfloat y, GLfloat z)
{
    struct gl *c = cur();
    OUTSIDE(c);
    struct matrix *t = top(c);
    for (int i = 0; i < 4; i++)
        t->m[12 + i] += t->m[i] * x + t->m[4 + i] * y + t->m[8 + i] * z;
    t->ident = 0;
}
GLF(void, Translated)(GLdouble x, GLdouble y, GLdouble z) { s_Translatef((float)x, (float)y, (float)z); }

GLF(void, Frustum)(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (n <= 0 || f <= 0 || l == r || b == t || n == f)
        FAIL(c, GL_INVALID_VALUE);
    float m[16] = { 0 };
    m[0] = (float)(2 * n / (r - l));
    m[5] = (float)(2 * n / (t - b));
    m[8] = (float)((r + l) / (r - l));
    m[9] = (float)((t + b) / (t - b));
    m[10] = (float)(-(f + n) / (f - n));
    m[11] = -1;
    m[14] = (float)(-2 * f * n / (f - n));
    mult(c, m);
}
GLF(void, Ortho)(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (l == r || b == t || n == f)
        FAIL(c, GL_INVALID_VALUE);
    float m[16] = { 0 };
    m[0] = (float)(2 / (r - l));
    m[5] = (float)(2 / (t - b));
    m[10] = (float)(-2 / (f - n));
    m[12] = (float)(-(r + l) / (r - l));
    m[13] = (float)(-(t + b) / (t - b));
    m[14] = (float)(-(f + n) / (f - n));
    m[15] = 1;
    mult(c, m);
}
