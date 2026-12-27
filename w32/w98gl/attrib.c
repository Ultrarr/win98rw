/* W98GL.DLL: state that is only stored, and the attribute stacks.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

/* each switch and the group it is saved with */
static const struct { WORD cap; int bit; } caps[E_COUNT] = {
    [E_ALPHA_TEST] = { GL_ALPHA_TEST, GL_COLOR_BUFFER_BIT }, [E_AUTO_NORMAL] = { GL_AUTO_NORMAL, GL_EVAL_BIT },
    [E_BLEND] = { GL_BLEND, GL_COLOR_BUFFER_BIT }, [E_COLOR_LOGIC_OP] = { GL_COLOR_LOGIC_OP, GL_COLOR_BUFFER_BIT },
    [E_COLOR_MATERIAL] = { GL_COLOR_MATERIAL, GL_LIGHTING_BIT }, [E_CULL_FACE] = { GL_CULL_FACE, GL_POLYGON_BIT },
    [E_DEPTH_TEST] = { GL_DEPTH_TEST, GL_DEPTH_BUFFER_BIT }, [E_DITHER] = { GL_DITHER, GL_COLOR_BUFFER_BIT },
    [E_FOG] = { GL_FOG, GL_FOG_BIT }, [E_INDEX_LOGIC_OP] = { GL_INDEX_LOGIC_OP, GL_COLOR_BUFFER_BIT },
    [E_LIGHTING] = { GL_LIGHTING, GL_LIGHTING_BIT }, [E_LINE_SMOOTH] = { GL_LINE_SMOOTH, GL_LINE_BIT },
    [E_LINE_STIPPLE] = { GL_LINE_STIPPLE, GL_LINE_BIT }, [E_NORMALIZE] = { GL_NORMALIZE, GL_TRANSFORM_BIT },
    [E_POINT_SMOOTH] = { GL_POINT_SMOOTH, GL_POINT_BIT }, [E_POLYGON_OFFSET_FILL] = { GL_POLYGON_OFFSET_FILL, GL_POLYGON_BIT },
    [E_POLYGON_OFFSET_LINE] = { GL_POLYGON_OFFSET_LINE, GL_POLYGON_BIT },
    [E_POLYGON_OFFSET_POINT] = { GL_POLYGON_OFFSET_POINT, GL_POLYGON_BIT }, [E_POLYGON_SMOOTH] = { GL_POLYGON_SMOOTH, GL_POLYGON_BIT },
    [E_POLYGON_STIPPLE] = { GL_POLYGON_STIPPLE, GL_POLYGON_BIT }, [E_SCISSOR_TEST] = { GL_SCISSOR_TEST, GL_SCISSOR_BIT },
    [E_STENCIL_TEST] = { GL_STENCIL_TEST, GL_STENCIL_BUFFER_BIT }, [E_TEXTURE_1D] = { GL_TEXTURE_1D, GL_TEXTURE_BIT },
    [E_TEXTURE_2D] = { GL_TEXTURE_2D, GL_TEXTURE_BIT }, [E_GEN_S] = { GL_TEXTURE_GEN_S, GL_TEXTURE_BIT },
    [E_GEN_T] = { GL_TEXTURE_GEN_T, GL_TEXTURE_BIT }, [E_GEN_R] = { GL_TEXTURE_GEN_R, GL_TEXTURE_BIT },
    [E_GEN_Q] = { GL_TEXTURE_GEN_Q, GL_TEXTURE_BIT },
};

int enable_of(GLenum cap)
{
    if (cap >= GL_LIGHT0 && cap < GL_LIGHT0 + MAXLIGHT)
        return (int)(cap - GL_LIGHT0) + E_LIGHT0;
    if (cap >= GL_CLIP_PLANE0 && cap < GL_CLIP_PLANE0 + MAXCLIP)
        return (int)(cap - GL_CLIP_PLANE0) + E_CLIP0;
    if (cap >= GL_MAP1_COLOR_4 && cap <= GL_MAP1_VERTEX_4)
        return (int)(cap - GL_MAP1_COLOR_4) + E_MAP1;
    if (cap >= GL_MAP2_COLOR_4 && cap <= GL_MAP2_VERTEX_4)
        return (int)(cap - GL_MAP2_COLOR_4) + E_MAP2;
    for (int i = 0; i < E_LIGHT0; i++)
        if (caps[i].cap == cap)
            return i;
    return -1;
}

static int group_of(int e)
{
    return e < E_LIGHT0 ? caps[e].bit : e < E_CLIP0 ? GL_LIGHTING_BIT : e < E_MAP1 ? GL_TRANSFORM_BIT : GL_EVAL_BIT;
}

static void enable(GLenum cap, int v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (cap >= GL_VERTEX_ARRAY && cap <= GL_EDGE_FLAG_ARRAY) {
        static const BYTE a[] = { A_VERTEX, A_NORMAL, A_COLOR, A_INDEX, A_TEX, A_EDGE };
        c->cl.a[a[cap - GL_VERTEX_ARRAY]].on = v;
        return;
    }
    int e = enable_of(cap);
    if (e < 0)
        FAIL(c, GL_INVALID_ENUM);
    if (c->s.en[e] == v)
        return;
    c->s.en[e] = (BYTE)v;
    c->dirty = D_ALL;
    if (e == E_COLOR_MATERIAL && v)
        color_material(c);
}
GLF(void, Enable)(GLenum cap) { enable(cap, 1); }
GLF(void, Disable)(GLenum cap) { enable(cap, 0); }

GLF(GLboolean, IsEnabled)(GLenum cap)
{
    struct gl *c = cur();
    OUTSIDE0(c);
    if (cap >= GL_VERTEX_ARRAY && cap <= GL_EDGE_FLAG_ARRAY) {
        static const BYTE a[] = { A_VERTEX, A_NORMAL, A_COLOR, A_INDEX, A_TEX, A_EDGE };
        return (GLboolean)c->cl.a[a[cap - GL_VERTEX_ARRAY]].on;
    }
    int e = enable_of(cap);
    if (e < 0) {
        gl_err(c, GL_INVALID_ENUM);
        return 0;
    }
    return c->s.en[e];
}

/* ---- single values */

#define SETTER(name, args, check, error, set, d) \
GLF(void, name) args { struct gl *c = cur(); OUTSIDE(c); if (!(check)) FAIL(c, error); struct state *s = &c->s; set; (void)s; c->dirty |= d; }
#define IS_FUNC(f) ((f) >= GL_NEVER && (f) <= GL_ALWAYS)
#define IS_FACE(f) ((f) == GL_FRONT || (f) == GL_BACK || (f) == GL_FRONT_AND_BACK)

static int is_blend(GLenum f, int src)
{
    return f == GL_ZERO || f == GL_ONE || (f >= GL_SRC_ALPHA && f <= GL_ONE_MINUS_DST_ALPHA) ||
           (src ? f == GL_DST_COLOR || f == GL_ONE_MINUS_DST_COLOR || f == GL_SRC_ALPHA_SATURATE
                : f == GL_SRC_COLOR || f == GL_ONE_MINUS_SRC_COLOR);
}
static int is_sop(GLenum o)
{
    return o == GL_KEEP || o == GL_ZERO || o == GL_REPLACE || o == GL_INCR || o == GL_DECR || o == GL_INVERT;
}

SETTER(CullFace, (GLenum f), IS_FACE(f), GL_INVALID_ENUM, s->poly.cull = f, 0)
SETTER(FrontFace, (GLenum f), f == GL_CW || f == GL_CCW, GL_INVALID_ENUM, s->poly.front = f, 0)
SETTER(PointSize, (GLfloat f), f > 0, GL_INVALID_VALUE, s->point.size = f, 0)
SETTER(LineWidth, (GLfloat f), f > 0, GL_INVALID_VALUE, s->line.width = f, 0)
SETTER(LineStipple, (GLint f, GLushort p), 1, 0, (s->line.factor = f < 1 ? 1 : f > 256 ? 256 : f, s->line.pattern = p), 0)
SETTER(PolygonOffset, (GLfloat f, GLfloat u), 1, 0, (s->poly.factor = f, s->poly.units = u), 0)
SETTER(ShadeModel, (GLenum m), m == GL_FLAT || m == GL_SMOOTH, GL_INVALID_ENUM, s->light.shade = m, D_RASTER)
SETTER(AlphaFunc, (GLenum f, GLclampf r), IS_FUNC(f), GL_INVALID_ENUM, (s->cbuf.afunc = f, s->cbuf.aref = clamp01(r)), D_RASTER)
SETTER(BlendFunc, (GLenum a, GLenum b), is_blend(a, 1) && is_blend(b, 0), GL_INVALID_ENUM, (s->cbuf.sblend = a, s->cbuf.dblend = b), D_RASTER)
SETTER(LogicOp, (GLenum o), o >= GL_CLEAR && o <= GL_SET, GL_INVALID_ENUM, s->cbuf.logic = o, D_RASTER)
SETTER(StencilFunc, (GLenum f, GLint r, GLuint m), IS_FUNC(f), GL_INVALID_ENUM,
       (s->stencil.func = f, s->stencil.ref = clamp_byte(r), s->stencil.mask = m), D_RASTER)
SETTER(StencilOp, (GLenum f, GLenum z, GLenum p), is_sop(f) && is_sop(z) && is_sop(p), GL_INVALID_ENUM,
       (s->stencil.fail = f, s->stencil.zfail = z, s->stencil.zpass = p), D_RASTER)
SETTER(StencilMask, (GLuint m), 1, 0, s->stencil.write = m, D_RASTER)
SETTER(DepthFunc, (GLenum f), IS_FUNC(f), GL_INVALID_ENUM, s->depth.func = f, D_RASTER)
SETTER(DepthMask, (GLboolean m), 1, 0, s->depth.write = !!m, D_RASTER)
SETTER(ColorMask, (GLboolean r, GLboolean g, GLboolean b, GLboolean a), 1, 0,
       (s->cbuf.mask[0] = !!r, s->cbuf.mask[1] = !!g, s->cbuf.mask[2] = !!b, s->cbuf.mask[3] = !!a), D_RASTER)
SETTER(IndexMask, (GLuint m), 1, 0, s->cbuf.imask = m, D_RASTER)
SETTER(ClearColor, (GLclampf r, GLclampf g, GLclampf b, GLclampf a), 1, 0, set4(s->cbuf.clear, clamp01(r), clamp01(g), clamp01(b), clamp01(a)), 0)
SETTER(ClearIndex, (GLfloat i), 1, 0, s->cbuf.clear_index = i, 0)
SETTER(ClearDepth, (GLclampd d), 1, 0, s->depth.clear = clamp01((float)d), 0)
SETTER(ClearStencil, (GLint v), 1, 0, s->stencil.clear = v, 0)
SETTER(ClearAccum, (GLfloat r, GLfloat g, GLfloat b, GLfloat a), 1, 0,
       set4(s->acc_clear, clampf(r, -1, 1), clampf(g, -1, 1), clampf(b, -1, 1), clampf(a, -1, 1)), 0)
SETTER(Scissor, (GLint x, GLint y, GLsizei w, GLsizei h), w >= 0 && h >= 0, GL_INVALID_VALUE,
       (s->scissor.x = x, s->scissor.y = y, s->scissor.w = w, s->scissor.h = h), D_RASTER)
SETTER(DepthRange, (GLclampd n, GLclampd f), 1, 0, (s->view.n = clamp01((float)n), s->view.f = clamp01((float)f)), D_MATRIX)
SETTER(ListBase, (GLuint b), 1, 0, s->list_base = b, 0)
SETTER(PixelZoom, (GLfloat x, GLfloat y), 1, 0, (s->pixel.zoomx = x, s->pixel.zoomy = y), 0)
SETTER(Hint, (GLenum t, GLenum m), t >= GL_PERSPECTIVE_CORRECTION_HINT && t <= GL_FOG_HINT && m >= GL_DONT_CARE && m <= GL_NICEST,
       GL_INVALID_ENUM, s->hint[t - GL_PERSPECTIVE_CORRECTION_HINT] = m, D_RASTER)

GLF(void, Viewport)(GLint x, GLint y, GLsizei w, GLsizei h)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (w < 0 || h < 0)
        FAIL(c, GL_INVALID_VALUE);
    drawable_size(c);
    c->s.view.x = x;
    c->s.view.y = y;
    c->s.view.w = imin(w, MAXVIEW);
    c->s.view.h = imin(h, MAXVIEW);
    c->dirty |= D_MATRIX | D_RASTER;
}

GLF(void, PolygonMode)(GLenum f, GLenum m)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (!IS_FACE(f) || m < GL_POINT || m > GL_FILL)
        FAIL(c, GL_INVALID_ENUM);
    if (f != GL_BACK)
        c->s.poly.mode[0] = m;
    if (f != GL_FRONT)
        c->s.poly.mode[1] = m;
}

/* the buffers a context can name: no stereo, no auxiliary ones */
static int buffer_ok(struct gl *c, GLenum b, int read)
{
    int back = b == GL_BACK || b == GL_BACK_LEFT, front = b == GL_FRONT || b == GL_FRONT_LEFT || b == GL_LEFT;
    if (!((b >= GL_FRONT_LEFT && b <= GL_AUX3) || (!read && b == GL_NONE)) || (read && b == GL_FRONT_AND_BACK)) {
        gl_err(c, GL_INVALID_ENUM);
        return 0;
    }
    if (front || (back && c->d->dbl) || (!read && (b == GL_NONE || b == GL_FRONT_AND_BACK)))
        return 1;
    gl_err(c, GL_INVALID_OPERATION);
    return 0;
}
GLF(void, DrawBuffer)(GLenum b)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (!buffer_ok(c, b, 0))
        return;
    c->s.cbuf.draw = b;
    c->dirty |= D_RASTER;
}
GLF(void, ReadBuffer)(GLenum b)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (buffer_ok(c, b, 1))
        c->s.pixel.read = b;
}

GLF(void, Fogfv)(GLenum p, const GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    switch (p) {
    case GL_FOG_MODE:
        if (v[0] != GL_EXP && v[0] != GL_EXP2 && v[0] != GL_LINEAR)
            FAIL(c, GL_INVALID_ENUM);
        c->s.fog.mode = (GLenum)f2i(v[0]);
        break;
    case GL_FOG_DENSITY:
        if (v[0] < 0)
            FAIL(c, GL_INVALID_VALUE);
        c->s.fog.density = v[0];
        break;
    case GL_FOG_START: c->s.fog.start = v[0]; break;
    case GL_FOG_END: c->s.fog.end = v[0]; break;
    case GL_FOG_INDEX: c->s.fog.index = v[0]; break;
    case GL_FOG_COLOR:
        for (int i = 0; i < 4; i++)
            c->s.fog.color[i] = clamp01(v[i]);
        break;
    default: FAIL(c, GL_INVALID_ENUM);
    }
    c->dirty |= D_RASTER;
}
GLF(void, Fogf)(GLenum p, GLfloat v)
{
    struct gl *c = cur();
    if (p == GL_FOG_COLOR)
        FAIL(c, GL_INVALID_ENUM);
    s_Fogfv(p, &v);
}
GLF(void, Fogi)(GLenum p, GLint v) { s_Fogf(p, (float)v); }
GLF(void, Fogiv)(GLenum p, const GLint *v)
{
    float f[4];
    if (p != GL_FOG_COLOR) {
        s_Fogf(p, (float)v[0]);
        return;
    }
    for (int i = 0; i < 4; i++)
        f[i] = (float)v[i] * (1 / 2147483647.0f);
    s_Fogfv(p, f);
}

GLF(void, ClipPlane)(GLenum p, const GLdouble *e)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (p < GL_CLIP_PLANE0 || p >= GL_CLIP_PLANE0 + MAXCLIP)
        FAIL(c, GL_INVALID_ENUM);
    float inv[16], v[4] = { (float)e[0], (float)e[1], (float)e[2], (float)e[3] };
    mat_inv(inv, c->mv[c->mvtop].m);
    for (int i = 0; i < 4; i++)         /* a row times the inverse */
        c->s.trans.clip[p - GL_CLIP_PLANE0][i] = v[0] * inv[i * 4] + v[1] * inv[i * 4 + 1] + v[2] * inv[i * 4 + 2] + v[3] * inv[i * 4 + 3];
    c->dirty |= D_MATRIX;
}

GLF(GLenum, GetError)(void)
{
    struct gl *c = cur();
    OUTSIDE0(c);
    GLenum e = c->error;
    c->error = 0;
    return e;
}

/* ---- the attribute stacks */

void tex_bind(struct gl_texture **slot, struct gl_texture *t)
{
    if (t)
        t->refs++;
    if (*slot && !--(*slot)->refs)
        tex_free(*slot);
    *slot = t;
}

GLF(void, PushAttrib)(GLbitfield mask)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (c->nattr == ATTRDEPTH)
        FAIL(c, GL_STACK_OVERFLOW);
    struct saved *v = c->attr[c->nattr];
    if (!v && !(v = c->attr[c->nattr] = mem_alloc(sizeof *v)))
        FAIL(c, GL_OUT_OF_MEMORY);
    c->nattr++;
    v->mask = mask;
    v->s = c->s;
    for (int i = 0; i < 2; i++) {
        c->s.tex.bound[i]->refs++;
        v->tp[i] = c->s.tex.bound[i]->p;
    }
}

void state_copy(struct gl *c, const struct state *s, DWORD m)
{
    for (int i = 0; i < E_COUNT; i++)
        if (m & (DWORD)(group_of(i) | GL_ENABLE_BIT))
            c->s.en[i] = s->en[i];
#define BACK(bit, field) do { if (m & bit) c->s.field = s->field; } while (0)
    BACK(GL_CURRENT_BIT, cur);
    BACK(GL_POINT_BIT, point);
    BACK(GL_LINE_BIT, line);
    BACK(GL_POLYGON_BIT, poly);
    if (m & GL_POLYGON_STIPPLE_BIT)
        memcpy(c->s.stipple, s->stipple, sizeof c->s.stipple);
    BACK(GL_PIXEL_MODE_BIT, pixel);
    BACK(GL_LIGHTING_BIT, light);
    BACK(GL_FOG_BIT, fog);
    BACK(GL_DEPTH_BUFFER_BIT, depth);
    if (m & GL_ACCUM_BUFFER_BIT)
        copy4(c->s.acc_clear, s->acc_clear);
    BACK(GL_STENCIL_BUFFER_BIT, stencil);
    BACK(GL_VIEWPORT_BIT, view);
    BACK(GL_TRANSFORM_BIT, trans);
    BACK(GL_COLOR_BUFFER_BIT, cbuf);
    if (m & GL_HINT_BIT)
        memcpy(c->s.hint, s->hint, sizeof c->s.hint);
    BACK(GL_EVAL_BIT, grid);
    BACK(GL_LIST_BIT, list_base);
    BACK(GL_SCISSOR_BIT, scissor);
#undef BACK
    if (m & GL_TEXTURE_BIT) {
        memcpy(c->s.tex.gen, s->tex.gen, sizeof c->s.tex.gen);
        c->s.tex.env = s->tex.env;
        copy4(c->s.tex.env_color, s->tex.env_color);
    }
    for (int i = 0; i < 4; i++)
        c->ccol[i] = clamp01(c->s.cur.color[i]) * 255;
    c->dirty = D_ALL;
}

GLF(void, PopAttrib)(void)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (!c->nattr)
        FAIL(c, GL_STACK_UNDERFLOW);
    struct saved *v = c->attr[--c->nattr];
    DWORD m = v->mask;
    state_copy(c, &v->s, m);
    for (int i = 0; i < 2; i++) {
        struct gl_texture *t = v->s.tex.bound[i];
        if (m & GL_TEXTURE_BIT) {
            t->p = v->tp[i];
            t->dirty = 1;
            tex_bind(&c->s.tex.bound[i], t);
        }
        tex_bind(&t, NULL);
    }
}

GLF(void, PushClientAttrib)(GLbitfield mask)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (c->ncattr == ATTRDEPTH)
        FAIL(c, GL_STACK_OVERFLOW);
    struct saved_client *v = c->cattr[c->ncattr];
    if (!v && !(v = c->cattr[c->ncattr] = mem_alloc(sizeof *v)))
        FAIL(c, GL_OUT_OF_MEMORY);
    c->ncattr++;
    v->mask = mask;
    v->c = c->cl;
}
GLF(void, PopClientAttrib)(void)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (!c->ncattr)
        FAIL(c, GL_STACK_UNDERFLOW);
    struct saved_client *v = c->cattr[--c->ncattr];
    if (v->mask & GL_CLIENT_PIXEL_STORE_BIT) {
        c->cl.pack = v->c.pack;
        c->cl.unpack = v->c.unpack;
    }
    if (v->mask & GL_CLIENT_VERTEX_ARRAY_BIT)
        memcpy(c->cl.a, v->c.a, sizeof c->cl.a);
}

/* ---- a new context */

void state_init(struct gl *c, int dbl)
{
    struct state *s = &c->s;
    s->en[E_DITHER] = 1;
    set4(s->cur.color, 1, 1, 1, 1);
    set4(c->ccol, 255, 255, 255, 255);
    s->cur.index = 1;
    s->cur.normal[2] = 1;
    s->cur.tex[3] = s->cur.rpos[3] = s->cur.rindex = s->cur.rtex[3] = 1;
    set4(s->cur.rcolor, 1, 1, 1, 1);
    s->cur.edge = s->cur.rvalid = 1;
    s->point.size = s->line.width = 1;
    s->line.factor = 1;
    s->line.pattern = 0xFFFF;
    s->poly.mode[0] = s->poly.mode[1] = GL_FILL;
    s->poly.cull = GL_BACK;
    s->poly.front = GL_CCW;
    memset(s->stipple, 0xFF, sizeof s->stipple);
    set4(s->pixel.scale, 1, 1, 1, 1);
    s->pixel.dscale = s->pixel.zoomx = s->pixel.zoomy = 1;
    s->pixel.read = s->cbuf.draw = dbl ? GL_BACK : GL_FRONT;
    for (int i = 0; i < MAXLIGHT; i++) {
        struct gl_light *l = &s->light.l[i];
        l->ambient[3] = 1;
        set4(l->diffuse, !i, !i, !i, 1);
        copy4(l->specular, l->diffuse);
        l->pos[2] = 1;
        l->spot[2] = -1;
        l->cutoff = 180;
        l->cos_cut = -1;
        l->att[0] = 1;
    }
    for (int i = 0; i < 2; i++) {
        struct gl_material *m = &s->light.m[i];
        set4(m->ambient, 0.2f, 0.2f, 0.2f, 1);
        set4(m->diffuse, 0.8f, 0.8f, 0.8f, 1);
        m->specular[3] = m->emission[3] = 1;
        m->index[1] = m->index[2] = 1;
    }
    set4(s->light.ambient, 0.2f, 0.2f, 0.2f, 1);
    s->light.shade = GL_SMOOTH;
    s->light.cm_face = GL_FRONT_AND_BACK;
    s->light.cm_mode = GL_AMBIENT_AND_DIFFUSE;
    s->fog.mode = GL_EXP;
    s->fog.density = s->fog.end = 1;
    s->depth.func = GL_LESS;
    s->depth.clear = 1;
    s->depth.write = 1;
    s->stencil.func = GL_ALWAYS;
    s->stencil.fail = s->stencil.zfail = s->stencil.zpass = GL_KEEP;
    s->stencil.mask = s->stencil.write = 0xFFFFFFFF;
    s->view.f = 1;
    s->trans.mode = GL_MODELVIEW;
    s->cbuf.afunc = GL_ALWAYS;
    s->cbuf.sblend = GL_ONE;
    s->cbuf.dblend = GL_ZERO;
    s->cbuf.logic = GL_COPY;
    memset(s->cbuf.mask, 1, 4);
    s->cbuf.imask = 0xFFFFFFFF;
    for (int i = 0; i < 5; i++)
        s->hint[i] = GL_DONT_CARE;
    s->grid.n1 = s->grid.n2u = s->grid.n2v = 1;
    s->grid.u2 = s->grid.u22 = s->grid.v22 = 1;
    for (int i = 0; i < 4; i++) {
        s->tex.gen[i].mode = GL_EYE_LINEAR;
        if (i < 2)
            s->tex.gen[i].obj[i] = s->tex.gen[i].eye[i] = 1;
    }
    s->tex.env = GL_MODULATE;
    for (int i = 0; i < 2; i++) {
        c->def[i] = NULL;
        struct gl_texture *t = tex_new(0);
        if (t)
            t->dim = i + 1;
        tex_bind(&c->def[i], t);
        s->tex.bound[i] = NULL;
        tex_bind(&s->tex.bound[i], t);
    }
    c->mv[0].ident = c->proj[0].ident = c->texm[0].ident = 1;
    memcpy(c->mv[0].m, identity, sizeof identity);
    memcpy(c->proj[0].m, identity, sizeof identity);
    memcpy(c->texm[0].m, identity, sizeof identity);
    for (int i = 0; i < 10; i++)
        c->maps[i].n = 1;
    c->cl.pack.align = c->cl.unpack.align = 4;
    static const BYTE size[ARRAYS] = { [A_VERTEX] = 4, [A_NORMAL] = 3, [A_COLOR] = 4, [A_INDEX] = 1, [A_TEX] = 4, [A_EDGE] = 1 };
    for (int i = 0; i < ARRAYS; i++) {
        c->cl.a[i].size = size[i];
        c->cl.a[i].type = GL_FLOAT;
    }
    c->rmode = GL_RENDER;
    c->fbtype = GL_2D;
    c->dirty = D_ALL;
}
