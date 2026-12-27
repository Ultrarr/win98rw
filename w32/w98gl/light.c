/* W98GL.DLL: lights and materials, fog and generated texture coordinates.
 *
 * The products of the lights' and materials' colours are made once
 * (light_derive), so that a vertex needs only the geometric factors.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

/* ---- parameters */

static void store_color(float *d, const float *s) { copy4(d, s); }

/* values of a parameter given as integers: colours run from -1 to 1 */
static void from_ints(GLenum p, const GLint *v, float *f)
{
    int n = param_count(p), color = (p >= GL_AMBIENT && p <= GL_SPECULAR) || p == GL_EMISSION || p == GL_AMBIENT_AND_DIFFUSE ||
                                    p == GL_LIGHT_MODEL_AMBIENT;
    for (int i = 0; i < n; i++)
        f[i] = color ? (2 * (float)v[i] + 1) * (1 / 4294967295.0f) : (float)v[i];
}

GLF(void, Lightfv)(GLenum light, GLenum p, const GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (light < GL_LIGHT0 || light >= GL_LIGHT0 + MAXLIGHT)
        FAIL(c, GL_INVALID_ENUM);
    struct gl_light *l = &c->s.light.l[light - GL_LIGHT0];
    const float *m = c->mv[c->mvtop].m;
    switch (p) {
    case GL_AMBIENT: store_color(l->ambient, v); break;
    case GL_DIFFUSE: store_color(l->diffuse, v); break;
    case GL_SPECULAR: store_color(l->specular, v); break;
    case GL_POSITION: mat_vec(l->pos, m, v); break;
    case GL_SPOT_DIRECTION:
        for (int i = 0; i < 3; i++)
            l->spot[i] = m[i] * v[0] + m[4 + i] * v[1] + m[8 + i] * v[2];
        break;
    case GL_SPOT_EXPONENT:
        if (v[0] < 0 || v[0] > 128)
            FAIL(c, GL_INVALID_VALUE);
        l->spot_exp = v[0];
        break;
    case GL_SPOT_CUTOFF:
        if ((v[0] < 0 || v[0] > 90) && v[0] != 180)
            FAIL(c, GL_INVALID_VALUE);
        l->cutoff = v[0];
        l->cos_cut = -1;
        if (v[0] != 180) {
            float a = v[0] * 0.0174532925f;
            __asm__("fcos" : "=t"(l->cos_cut) : "0"(a));
        }
        break;
    case GL_CONSTANT_ATTENUATION: case GL_LINEAR_ATTENUATION: case GL_QUADRATIC_ATTENUATION:
        if (v[0] < 0)
            FAIL(c, GL_INVALID_VALUE);
        l->att[p - GL_CONSTANT_ATTENUATION] = v[0];
        break;
    default: FAIL(c, GL_INVALID_ENUM);
    }
    c->dirty |= D_LIGHT;
}
GLF(void, Lightf)(GLenum light, GLenum p, GLfloat v)
{
    if (p < GL_SPOT_EXPONENT || p > GL_QUADRATIC_ATTENUATION)
        FAIL(cur(), GL_INVALID_ENUM);
    s_Lightfv(light, p, &v);
}
GLF(void, Lighti)(GLenum light, GLenum p, GLint v) { s_Lightf(light, p, (float)v); }
GLF(void, Lightiv)(GLenum light, GLenum p, const GLint *v)
{
    float f[4];
    from_ints(p, v, f);
    s_Lightfv(light, p, f);
}

GLF(void, LightModelfv)(GLenum p, const GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (p == GL_LIGHT_MODEL_AMBIENT)
        store_color(c->s.light.ambient, v);
    else if (p == GL_LIGHT_MODEL_LOCAL_VIEWER)
        c->s.light.local = v[0] != 0;
    else if (p == GL_LIGHT_MODEL_TWO_SIDE)
        c->s.light.two = v[0] != 0;
    else
        FAIL(c, GL_INVALID_ENUM);
    c->dirty |= D_LIGHT;
}
GLF(void, LightModelf)(GLenum p, GLfloat v)
{
    if (p == GL_LIGHT_MODEL_AMBIENT)
        FAIL(cur(), GL_INVALID_ENUM);
    s_LightModelfv(p, &v);
}
GLF(void, LightModeli)(GLenum p, GLint v) { s_LightModelf(p, (float)v); }
GLF(void, LightModeliv)(GLenum p, const GLint *v)
{
    float f[4];
    from_ints(p, v, f);
    s_LightModelfv(p, f);
}

/* allowed between Begin and End */
GLF(void, Materialfv)(GLenum face, GLenum p, const GLfloat *v)
{
    struct gl *c = cur();
    if (face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK)
        FAIL(c, GL_INVALID_ENUM);
    if (p == GL_SHININESS && (v[0] < 0 || v[0] > 128))
        FAIL(c, GL_INVALID_VALUE);
    for (int i = 0; i < 2; i++) {
        struct gl_material *m = &c->s.light.m[i];
        if (face == (i ? GL_FRONT : GL_BACK))
            continue;
        switch (p) {
        case GL_AMBIENT: store_color(m->ambient, v); break;
        case GL_DIFFUSE: store_color(m->diffuse, v); break;
        case GL_AMBIENT_AND_DIFFUSE: store_color(m->ambient, v); store_color(m->diffuse, v); break;
        case GL_SPECULAR: store_color(m->specular, v); break;
        case GL_EMISSION: store_color(m->emission, v); break;
        case GL_SHININESS: m->shine = v[0]; break;
        case GL_COLOR_INDEXES: m->index[0] = v[0]; m->index[1] = v[1]; m->index[2] = v[2]; break;
        default: FAIL(c, GL_INVALID_ENUM);
        }
    }
    if (on(c, E_COLOR_MATERIAL))
        color_material(c);                      /* what follows the colour keeps doing so */
    c->dirty |= D_LIGHT;
}
GLF(void, Materialf)(GLenum face, GLenum p, GLfloat v)
{
    if (p != GL_SHININESS)
        FAIL(cur(), GL_INVALID_ENUM);
    s_Materialfv(face, p, &v);
}
GLF(void, Materiali)(GLenum face, GLenum p, GLint v) { s_Materialf(face, p, (float)v); }
GLF(void, Materialiv)(GLenum face, GLenum p, const GLint *v)
{
    float f[4];
    from_ints(p, v, f);
    s_Materialfv(face, p, f);
}

void color_material(struct gl *c)
{
    const float *k = c->s.cur.color;
    for (int i = 0; i < 2; i++) {
        struct gl_material *m = &c->s.light.m[i];
        if (c->s.light.cm_face == (i ? GL_FRONT : GL_BACK))
            continue;
        GLenum w = c->s.light.cm_mode;
        if (w == GL_AMBIENT || w == GL_AMBIENT_AND_DIFFUSE)
            copy4(m->ambient, k);
        if (w == GL_DIFFUSE || w == GL_AMBIENT_AND_DIFFUSE)
            copy4(m->diffuse, k);
        if (w == GL_SPECULAR)
            copy4(m->specular, k);
        if (w == GL_EMISSION)
            copy4(m->emission, k);
    }
    c->dirty |= D_LIGHT;
}

GLF(void, ColorMaterial)(GLenum face, GLenum m)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if ((face != GL_FRONT && face != GL_BACK && face != GL_FRONT_AND_BACK) ||
        (m != GL_AMBIENT && m != GL_DIFFUSE && m != GL_SPECULAR && m != GL_EMISSION && m != GL_AMBIENT_AND_DIFFUSE))
        FAIL(c, GL_INVALID_ENUM);
    c->s.light.cm_face = face;
    c->s.light.cm_mode = m;
    if (on(c, E_COLOR_MATERIAL))
        color_material(c);
}

/* ---- lighting */

static void unit(float *v)
{
    float l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (l > 0) {
        l = 1 / sqrtf_(l);
        v[0] *= l; v[1] *= l; v[2] *= l;
    }
}

void light_derive(struct gl *c)
{
    const struct state *s = &c->s;
    c->nlights = 0;
    for (int i = 0; i < MAXLIGHT; i++)
        if (on(c, E_LIGHT0 + i))
            c->lights[c->nlights++] = i;
    for (int f = 0; f <= s->light.two; f++) {
        const struct gl_material *m = &s->light.m[f];
        for (int k = 0; k < 3; k++) {
            c->base[f][k] = (m->emission[k] + m->ambient[k] * s->light.ambient[k]) * 255;
            for (int j = 0; j < c->nlights; j++) {
                const struct gl_light *l = &s->light.l[c->lights[j]];
                c->lamb[f][j][k] = m->ambient[k] * l->ambient[k] * 255;
                c->ldif[f][j][k] = m->diffuse[k] * l->diffuse[k] * 255;
                c->lspec[f][j][k] = m->specular[k] * l->specular[k] * 255;
            }
        }
    }
    for (int j = 0; j < c->nlights; j++) {
        const struct gl_light *l = &s->light.l[c->lights[j]];
        float *p = c->spos[j], *h = c->shalf[j];
        copy4(p, l->pos);
        if (p[3] == 0) {
            unit(p);
            h[0] = p[0]; h[1] = p[1]; h[2] = p[2] + 1;      /* for a far viewer */
            unit(h);
        } else {
            float k = 1 / p[3];
            p[0] *= k; p[1] *= k; p[2] *= k;
        }
    }
}

static inline float dot(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

/* one side; n points to it. In index mode the sums of diffuse and
 * specular light go to d and p. */
static void side(struct gl *c, const struct vtx *v, const float *n, int f, float *o, float *id, float *is)
{
    const struct gl_material *m = &c->s.light.m[f];
    float r = c->base[f][0], g = c->base[f][1], b = c->base[f][2];
    for (int j = 0; j < c->nlights; j++) {
        const struct gl_light *l = &c->s.light.l[c->lights[j]];
        float dir[3], att = 1;
        const float *d = c->spos[j];
        if (d[3] != 0) {
            float iw = v->eye[3] == 1 || v->eye[3] == 0 ? 1 : 1 / v->eye[3];
            for (int k = 0; k < 3; k++)
                dir[k] = c->spos[j][k] - v->eye[k] * iw;
            float d2 = dot(dir, dir), len = sqrtf_(d2);
            if (len > 0) {
                float il = 1 / len;
                dir[0] *= il; dir[1] *= il; dir[2] *= il;
            }
            if (l->att[1] != 0 || l->att[2] != 0 || l->att[0] != 1) {
                att = l->att[0] + l->att[1] * len + l->att[2] * d2;
                att = att > 0 ? 1 / att : 1;
            }
            d = dir;
            if (l->cutoff != 180) {
                float sp[3] = { l->spot[0], l->spot[1], l->spot[2] };
                unit(sp);
                float k = -dot(dir, sp);
                if (k < l->cos_cut || k <= 0)
                    continue;
                if (l->spot_exp != 0)
                    att *= powf_(k, l->spot_exp);
            }
        }
        const float *a = c->lamb[f][j], *q = c->ldif[f][j], *s = c->lspec[f][j];
        r += a[0] * att; g += a[1] * att; b += a[2] * att;
        float k = dot(n, d);
        if (k <= 0)
            continue;
        if (id)
            *id += k * att * (l->diffuse[0] * 0.30f + l->diffuse[1] * 0.59f + l->diffuse[2] * 0.11f);
        k *= att;
        r += q[0] * k; g += q[1] * k; b += q[2] * k;
        if (s[0] == 0 && s[1] == 0 && s[2] == 0 && !is)
            continue;
        float h[3];
        const float *hh = c->shalf[j];
        if (d == dir || c->s.light.local) {
            h[0] = d[0]; h[1] = d[1]; h[2] = d[2];
            if (c->s.light.local) {
                float e[3] = { -v->eye[0], -v->eye[1], -v->eye[2] };
                unit(e);
                h[0] += e[0]; h[1] += e[1]; h[2] += e[2];
            } else {
                h[2] += 1;
            }
            unit(h);
            hh = h;
        }
        k = dot(n, hh);
        if (k <= 0)
            continue;
        k = m->shine == 0 ? att : powf_(k, m->shine) * att;
        if (is)
            *is += k * (l->specular[0] * 0.30f + l->specular[1] * 0.59f + l->specular[2] * 0.11f);
        r += s[0] * k; g += s[1] * k; b += s[2] * k;
    }
    o[0] = clampf(r, 0, 255);
    o[1] = clampf(g, 0, 255);
    o[2] = clampf(b, 0, 255);
    o[3] = clamp01(m->diffuse[3]) * 255;
}

void light_vertex(struct gl *c, struct vtx *v)
{
    if (c->dirty & D_LIGHT) {                   /* a material or colour since the last vertex */
        light_derive(c);
        c->dirty &= ~D_LIGHT;
    }
    float d = 0, s = 0, t;
    for (int f = 0; f <= c->s.light.two; f++) {
        float back[3] = { -v->normal[0], -v->normal[1], -v->normal[2] }, *o = f ? v->back : v->r.col;
        side(c, v, f ? back : v->normal, f, o, c->d->ci ? &d : NULL, c->d->ci ? &s : NULL);
        if (!c->d->ci)
            continue;
        const float *k = c->s.light.m[f].index;
        s = clamp01(s);
        t = k[0] + d * (1 - s) * (k[1] - k[0]) + s * (k[2] - k[0]);
        t = clampf(t < k[2] ? t : k[2], 0, 255);
        set4(o, t, t, t, 0);
        d = s = 0;
    }
}

/* ---- fog */

float fog_at(const struct gl *c, float z)
{
    float f, e;
    switch (c->s.fog.mode) {
    case GL_LINEAR:
        e = c->s.fog.end - c->s.fog.start;
        f = e != 0 ? (c->s.fog.end - z) / e : 1;
        break;
    case GL_EXP2:
        e = c->s.fog.density * z;
        f = expf_(-e * e);
        break;
    default: f = expf_(-c->s.fog.density * z); break;
    }
    return clamp01(f) * 255;
}

/* ---- generated texture coordinates */

void texgen_vertex(struct gl *c, struct vtx *v)
{
    float sx = 0, sy = 0;
    if ((c->texgen & 1 && c->s.tex.gen[0].mode == GL_SPHERE_MAP) || (c->texgen & 2 && c->s.tex.gen[1].mode == GL_SPHERE_MAP)) {
        float u[3] = { v->eye[0], v->eye[1], v->eye[2] };
        unit(u);
        float k = 2 * dot(v->normal, u), r[3];
        for (int i = 0; i < 3; i++)
            r[i] = u[i] - v->normal[i] * k;
        float m = sqrtf_(r[0] * r[0] + r[1] * r[1] + (r[2] + 1) * (r[2] + 1)) * 2;
        if (m != 0) {
            sx = r[0] / m + 0.5f;
            sy = r[1] / m + 0.5f;
        }
    }
    for (int i = 0; i < 4; i++) {
        const struct texgen *g = &c->s.tex.gen[i];
        if (!(c->texgen >> i & 1))
            continue;
        if (g->mode == GL_SPHERE_MAP) {
            v->tex[i] = i ? sy : sx;
            continue;
        }
        const float *p = g->mode == GL_OBJECT_LINEAR ? v->obj : v->eye, *k = g->mode == GL_OBJECT_LINEAR ? g->obj : g->eye;
        v->tex[i] = p[0] * k[0] + p[1] * k[1] + p[2] * k[2] + p[3] * k[3];
    }
}

GLF(void, TexGenfv)(GLenum k, GLenum p, const GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (k < GL_S || k > GL_Q)
        FAIL(c, GL_INVALID_ENUM);
    struct texgen *g = &c->s.tex.gen[k - GL_S];
    if (p == GL_TEXTURE_GEN_MODE) {
        GLenum m = (GLenum)f2i(v[0]);
        if ((m != GL_EYE_LINEAR && m != GL_OBJECT_LINEAR && m != GL_SPHERE_MAP) || (m == GL_SPHERE_MAP && k >= GL_R))
            FAIL(c, GL_INVALID_ENUM);
        g->mode = m;
        c->dirty |= D_MATRIX;
    } else if (p == GL_OBJECT_PLANE) {
        copy4(g->obj, v);
    } else if (p == GL_EYE_PLANE) {
        float inv[16];
        mat_inv(inv, c->mv[c->mvtop].m);
        for (int i = 0; i < 4; i++)
            g->eye[i] = v[0] * inv[i * 4] + v[1] * inv[i * 4 + 1] + v[2] * inv[i * 4 + 2] + v[3] * inv[i * 4 + 3];
    } else {
        FAIL(c, GL_INVALID_ENUM);
    }
}
GLF(void, TexGenf)(GLenum k, GLenum p, GLfloat v)
{
    if (p != GL_TEXTURE_GEN_MODE)
        FAIL(cur(), GL_INVALID_ENUM);
    s_TexGenfv(k, p, &v);
}
GLF(void, TexGeni)(GLenum k, GLenum p, GLint v) { s_TexGenf(k, p, (float)v); }
GLF(void, TexGend)(GLenum k, GLenum p, GLdouble v) { s_TexGenf(k, p, (float)v); }
GLF(void, TexGeniv)(GLenum k, GLenum p, const GLint *v)
{
    float f[4] = { (float)v[0] };
    for (int i = 1; p != GL_TEXTURE_GEN_MODE && i < 4; i++)
        f[i] = (float)v[i];
    s_TexGenfv(k, p, f);
}
GLF(void, TexGendv)(GLenum k, GLenum p, const GLdouble *v)
{
    float f[4] = { (float)v[0] };
    for (int i = 1; p != GL_TEXTURE_GEN_MODE && i < 4; i++)
        f[i] = (float)v[i];
    s_TexGenfv(k, p, f);
}
