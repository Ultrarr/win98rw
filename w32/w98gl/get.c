/* W98GL.DLL: glGet and its relatives.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

/* the number of values a parameter given as a vector has */
int param_count(GLenum p)
{
    switch (p) {
    case GL_AMBIENT: case GL_DIFFUSE: case GL_SPECULAR: case GL_POSITION: case GL_EMISSION: case GL_AMBIENT_AND_DIFFUSE:
    case GL_LIGHT_MODEL_AMBIENT: case GL_FOG_COLOR: case GL_TEXTURE_ENV_COLOR: case GL_TEXTURE_BORDER_COLOR: case GL_OBJECT_PLANE:
    case GL_EYE_PLANE: return 4;
    case GL_SPOT_DIRECTION: case GL_COLOR_INDEXES: return 3;
    }
    return 1;
}

/* colours, normals and depths: as integers they use the whole range */
enum { PLAIN, UNIT };

/* the values of p in v; returns how many, 0: unknown */
static int value(struct gl *c, GLenum p, float *v, int *kind)
{
    const struct state *s = &c->s;
    const struct drawable *d = c->d;
    int e = enable_of(p), acc = d->bpp >= 24 ? 16 : d->bpp == 4 ? 5 : 11;
    *kind = PLAIN;
    if (e >= 0) {
        v[0] = s->en[e];
        return 1;
    }
#define ONE(name, x) case name: v[0] = (float)(x); return 1
#define TWO(name, x, y) case name: v[0] = (float)(x); v[1] = (float)(y); return 2
#define FOUR(name, a) case name: copy4(v, a); return 4
#define COLOR(name, a) case name: copy4(v, a); *kind = UNIT; return 4
    switch (p) {
    COLOR(GL_CURRENT_COLOR, s->cur.color);
    ONE(GL_CURRENT_INDEX, s->cur.index);
    case GL_CURRENT_NORMAL: memcpy(v, s->cur.normal, 12); *kind = UNIT; return 3;
    FOUR(GL_CURRENT_TEXTURE_COORDS, s->cur.tex);
    COLOR(GL_CURRENT_RASTER_COLOR, s->cur.rcolor);
    ONE(GL_CURRENT_RASTER_INDEX, s->cur.rindex);
    FOUR(GL_CURRENT_RASTER_TEXTURE_COORDS, s->cur.rtex);
    FOUR(GL_CURRENT_RASTER_POSITION, s->cur.rpos);
    ONE(GL_CURRENT_RASTER_POSITION_VALID, s->cur.rvalid);
    ONE(GL_CURRENT_RASTER_DISTANCE, s->cur.rdist);
    ONE(GL_POINT_SIZE, s->point.size);
    TWO(GL_POINT_SIZE_RANGE, 0.5f, 10);
    ONE(GL_POINT_SIZE_GRANULARITY, 0.125f);
    ONE(GL_LINE_WIDTH, s->line.width);
    TWO(GL_LINE_WIDTH_RANGE, 0.5f, 10);
    ONE(GL_LINE_WIDTH_GRANULARITY, 0.125f);
    ONE(GL_LINE_STIPPLE_PATTERN, s->line.pattern);
    ONE(GL_LINE_STIPPLE_REPEAT, s->line.factor);
    ONE(GL_LIST_MODE, c->making ? c->running ? GL_COMPILE_AND_EXECUTE : GL_COMPILE : 0);
    ONE(GL_MAX_LIST_NESTING, LISTDEPTH);
    ONE(GL_LIST_BASE, s->list_base);
    ONE(GL_LIST_INDEX, c->making ? c->making_name : 0);
    TWO(GL_POLYGON_MODE, s->poly.mode[0], s->poly.mode[1]);
    ONE(GL_EDGE_FLAG, s->cur.edge);
    ONE(GL_CULL_FACE_MODE, s->poly.cull);
    ONE(GL_FRONT_FACE, s->poly.front);
    ONE(GL_LIGHT_MODEL_LOCAL_VIEWER, s->light.local);
    ONE(GL_LIGHT_MODEL_TWO_SIDE, s->light.two);
    COLOR(GL_LIGHT_MODEL_AMBIENT, s->light.ambient);
    ONE(GL_SHADE_MODEL, s->light.shade);
    ONE(GL_COLOR_MATERIAL_FACE, s->light.cm_face);
    ONE(GL_COLOR_MATERIAL_PARAMETER, s->light.cm_mode);
    ONE(GL_FOG_INDEX, s->fog.index);
    ONE(GL_FOG_DENSITY, s->fog.density);
    ONE(GL_FOG_START, s->fog.start);
    ONE(GL_FOG_END, s->fog.end);
    ONE(GL_FOG_MODE, s->fog.mode);
    COLOR(GL_FOG_COLOR, s->fog.color);
    case GL_DEPTH_RANGE: v[0] = s->view.n; v[1] = s->view.f; *kind = UNIT; return 2;
    ONE(GL_DEPTH_WRITEMASK, s->depth.write);
    case GL_DEPTH_CLEAR_VALUE: v[0] = s->depth.clear; *kind = UNIT; return 1;
    ONE(GL_DEPTH_FUNC, s->depth.func);
    COLOR(GL_ACCUM_CLEAR_VALUE, s->acc_clear);
    ONE(GL_STENCIL_CLEAR_VALUE, s->stencil.clear);
    ONE(GL_STENCIL_FUNC, s->stencil.func);
    ONE(GL_STENCIL_VALUE_MASK, s->stencil.mask & 255);
    ONE(GL_STENCIL_FAIL, s->stencil.fail);
    ONE(GL_STENCIL_PASS_DEPTH_FAIL, s->stencil.zfail);
    ONE(GL_STENCIL_PASS_DEPTH_PASS, s->stencil.zpass);
    ONE(GL_STENCIL_REF, s->stencil.ref);
    ONE(GL_STENCIL_WRITEMASK, s->stencil.write & 255);
    ONE(GL_MATRIX_MODE, s->trans.mode);
    case GL_VIEWPORT: set4(v, (float)s->view.x, (float)s->view.y, (float)s->view.w, (float)s->view.h); return 4;
    ONE(GL_MODELVIEW_STACK_DEPTH, c->mvtop + 1);
    ONE(GL_PROJECTION_STACK_DEPTH, c->ptop + 1);
    ONE(GL_TEXTURE_STACK_DEPTH, c->ttop + 1);
    case GL_MODELVIEW_MATRIX: memcpy(v, c->mv[c->mvtop].m, 64); return 16;
    case GL_PROJECTION_MATRIX: memcpy(v, c->proj[c->ptop].m, 64); return 16;
    case GL_TEXTURE_MATRIX: memcpy(v, c->texm[c->ttop].m, 64); return 16;
    ONE(GL_ATTRIB_STACK_DEPTH, c->nattr);
    ONE(GL_CLIENT_ATTRIB_STACK_DEPTH, c->ncattr);
    ONE(GL_ALPHA_TEST_FUNC, s->cbuf.afunc);
    case GL_ALPHA_TEST_REF: v[0] = s->cbuf.aref; *kind = UNIT; return 1;
    ONE(GL_BLEND_DST, s->cbuf.dblend);
    ONE(GL_BLEND_SRC, s->cbuf.sblend);
    ONE(GL_LOGIC_OP_MODE, s->cbuf.logic);
    ONE(GL_AUX_BUFFERS, 0);
    ONE(GL_DRAW_BUFFER, s->cbuf.draw);
    ONE(GL_READ_BUFFER, s->pixel.read);
    case GL_SCISSOR_BOX: set4(v, (float)s->scissor.x, (float)s->scissor.y, (float)s->scissor.w, (float)s->scissor.h); return 4;
    ONE(GL_INDEX_CLEAR_VALUE, s->cbuf.clear_index);
    ONE(GL_INDEX_WRITEMASK, d->ci ? s->cbuf.imask & 255 : 0);
    COLOR(GL_COLOR_CLEAR_VALUE, s->cbuf.clear);
    case GL_COLOR_WRITEMASK: set4(v, s->cbuf.mask[0], s->cbuf.mask[1], s->cbuf.mask[2], s->cbuf.mask[3]); return 4;
    ONE(GL_INDEX_MODE, d->ci);
    ONE(GL_RGBA_MODE, !d->ci);
    ONE(GL_DOUBLEBUFFER, d->dbl);
    ONE(GL_STEREO, 0);
    ONE(GL_RENDER_MODE, c->rmode);
    case GL_PERSPECTIVE_CORRECTION_HINT: case GL_POINT_SMOOTH_HINT: case GL_LINE_SMOOTH_HINT: case GL_POLYGON_SMOOTH_HINT: case GL_FOG_HINT:
        v[0] = (float)s->hint[p - GL_PERSPECTIVE_CORRECTION_HINT];
        return 1;
    ONE(GL_MAP_COLOR, s->pixel.map_color);
    ONE(GL_MAP_STENCIL, s->pixel.map_stencil);
    ONE(GL_INDEX_SHIFT, s->pixel.shift);
    ONE(GL_INDEX_OFFSET, s->pixel.offset);
    ONE(GL_RED_SCALE, s->pixel.scale[0]);
    ONE(GL_RED_BIAS, s->pixel.bias[0]);
    ONE(GL_ZOOM_X, s->pixel.zoomx);
    ONE(GL_ZOOM_Y, s->pixel.zoomy);
    ONE(GL_GREEN_SCALE, s->pixel.scale[1]);
    ONE(GL_GREEN_BIAS, s->pixel.bias[1]);
    ONE(GL_BLUE_SCALE, s->pixel.scale[2]);
    ONE(GL_BLUE_BIAS, s->pixel.bias[2]);
    ONE(GL_ALPHA_SCALE, s->pixel.scale[3]);
    ONE(GL_ALPHA_BIAS, s->pixel.bias[3]);
    ONE(GL_DEPTH_SCALE, s->pixel.dscale);
    ONE(GL_DEPTH_BIAS, s->pixel.dbias);
    ONE(GL_MAX_EVAL_ORDER, 30);
    ONE(GL_MAX_LIGHTS, MAXLIGHT);
    ONE(GL_MAX_CLIP_PLANES, MAXCLIP);
    ONE(GL_MAX_TEXTURE_SIZE, MAXTEX);
    ONE(GL_MAX_PIXEL_MAP_TABLE, 256);
    ONE(GL_MAX_ATTRIB_STACK_DEPTH, ATTRDEPTH);
    ONE(GL_MAX_CLIENT_ATTRIB_STACK_DEPTH, ATTRDEPTH);
    ONE(GL_MAX_MODELVIEW_STACK_DEPTH, MVDEPTH);
    ONE(GL_MAX_NAME_STACK_DEPTH, NAMEDEPTH);
    ONE(GL_MAX_PROJECTION_STACK_DEPTH, PDEPTH);
    ONE(GL_MAX_TEXTURE_STACK_DEPTH, TDEPTH);
    TWO(GL_MAX_VIEWPORT_DIMS, MAXVIEW, MAXVIEW);
    ONE(GL_SUBPIXEL_BITS, 3);
    ONE(GL_INDEX_BITS, d->bpp > 8 ? 8 : d->bpp);
    ONE(GL_RED_BITS, d->bpp >= 24 ? 8 : d->bpp == 16 ? 5 : d->bpp == 8 ? 3 : 1);
    ONE(GL_GREEN_BITS, d->bpp >= 24 ? 8 : d->bpp == 16 ? 5 + d->is565 : d->bpp == 8 ? 3 : 1);
    ONE(GL_BLUE_BITS, d->bpp >= 24 ? 8 : d->bpp == 16 ? 5 : d->bpp == 8 ? 2 : 1);
    ONE(GL_ALPHA_BITS, 0);
    ONE(GL_DEPTH_BITS, d->depth32 ? 32 : 16);
    ONE(GL_STENCIL_BITS, 8);
    ONE(GL_ACCUM_RED_BITS, d->ci ? 0 : acc);
    ONE(GL_ACCUM_GREEN_BITS, d->ci ? 0 : d->bpp == 4 ? 6 : acc);
    ONE(GL_ACCUM_BLUE_BITS, d->ci ? 0 : d->bpp >= 24 ? 16 : d->bpp == 4 ? 5 : 10);
    ONE(GL_ACCUM_ALPHA_BITS, 0);
    ONE(GL_NAME_STACK_DEPTH, c->nnames);
    TWO(GL_MAP1_GRID_DOMAIN, s->grid.u1, s->grid.u2);
    ONE(GL_MAP1_GRID_SEGMENTS, s->grid.n1);
    case GL_MAP2_GRID_DOMAIN: set4(v, s->grid.u21, s->grid.u22, s->grid.v21, s->grid.v22); return 4;
    TWO(GL_MAP2_GRID_SEGMENTS, s->grid.n2u, s->grid.n2v);
    ONE(GL_FEEDBACK_BUFFER_SIZE, c->fbsize);
    ONE(GL_FEEDBACK_BUFFER_TYPE, c->fb ? c->fbtype : 0);
    ONE(GL_SELECTION_BUFFER_SIZE, c->selsize);
    ONE(GL_POLYGON_OFFSET_FACTOR, s->poly.factor);
    ONE(GL_POLYGON_OFFSET_UNITS, s->poly.units);
    ONE(GL_TEXTURE_BINDING_1D, s->tex.bound[0]->name);
    ONE(GL_TEXTURE_BINDING_2D, s->tex.bound[1]->name);
    ONE(GL_VERTEX_ARRAY, c->cl.a[A_VERTEX].on);
    ONE(GL_NORMAL_ARRAY, c->cl.a[A_NORMAL].on);
    ONE(GL_COLOR_ARRAY, c->cl.a[A_COLOR].on);
    ONE(GL_INDEX_ARRAY, c->cl.a[A_INDEX].on);
    ONE(GL_TEXTURE_COORD_ARRAY, c->cl.a[A_TEX].on);
    ONE(GL_EDGE_FLAG_ARRAY, c->cl.a[A_EDGE].on);
    ONE(GL_VERTEX_ARRAY_SIZE, c->cl.a[A_VERTEX].size);
    ONE(GL_VERTEX_ARRAY_TYPE, c->cl.a[A_VERTEX].type);
    ONE(GL_VERTEX_ARRAY_STRIDE, c->cl.a[A_VERTEX].stride);
    ONE(GL_NORMAL_ARRAY_TYPE, c->cl.a[A_NORMAL].type);
    ONE(GL_NORMAL_ARRAY_STRIDE, c->cl.a[A_NORMAL].stride);
    ONE(GL_COLOR_ARRAY_SIZE, c->cl.a[A_COLOR].size);
    ONE(GL_COLOR_ARRAY_TYPE, c->cl.a[A_COLOR].type);
    ONE(GL_COLOR_ARRAY_STRIDE, c->cl.a[A_COLOR].stride);
    ONE(GL_INDEX_ARRAY_TYPE, c->cl.a[A_INDEX].type);
    ONE(GL_INDEX_ARRAY_STRIDE, c->cl.a[A_INDEX].stride);
    ONE(GL_TEXTURE_COORD_ARRAY_SIZE, c->cl.a[A_TEX].size);
    ONE(GL_TEXTURE_COORD_ARRAY_TYPE, c->cl.a[A_TEX].type);
    ONE(GL_TEXTURE_COORD_ARRAY_STRIDE, c->cl.a[A_TEX].stride);
    ONE(GL_EDGE_FLAG_ARRAY_STRIDE, c->cl.a[A_EDGE].stride);
    }
    if (p >= GL_PIXEL_MAP_I_TO_I_SIZE && p <= GL_PIXEL_MAP_A_TO_A_SIZE) {
        v[0] = (float)c->maps[p - GL_PIXEL_MAP_I_TO_I_SIZE].n;
        return 1;
    }
    const struct store *t = p >= GL_PACK_SWAP_BYTES && p <= GL_PACK_ALIGNMENT ? &c->cl.pack
                            : p >= GL_UNPACK_SWAP_BYTES && p <= GL_UNPACK_ALIGNMENT ? &c->cl.unpack : NULL;
    if (t) {                                    /* the names go in the structure's order */
        v[0] = (float)(&t->swap)[(p & 15) - (GL_UNPACK_SWAP_BYTES & 15)];
        return 1;
    }
    return 0;
}
#undef COLOR

static int unit_int(float f) { return f2i(clampf(f, -1, 1) * 2147483520.0f) + (f >= 1 ? 127 : 0); }

#define GET(T, t, conv)                                                 \
    GLF(void, Get##t##v)(GLenum p, T *o)                                \
    {                                                                   \
        struct gl *c = cur();                                           \
        float v[16];                                                    \
        int kind;                                                       \
        OUTSIDE(c);                                                     \
        int n = value(c, p, v, &kind);                                  \
        if (!n)                                                         \
            FAIL(c, GL_INVALID_ENUM);                                   \
        for (int i = 0; i < n; i++)                                     \
            o[i] = (T)(conv);                                           \
    }
GET(GLfloat, Float, v[i])
GET(GLdouble, Double, v[i])
GET(GLboolean, Boolean, v[i] != 0)
GET(GLint, Integer, kind == UNIT ? unit_int(v[i]) : f2i(v[i]))

GLF(const GLubyte *, GetString)(GLenum n)
{
    struct gl *c = cur();
    OUTSIDE0(c);
    /* what programs compare to find out that there is no card */
    switch (n) {
    case GL_VENDOR: return (const GLubyte *)"Microsoft Corporation";
    case GL_RENDERER: return (const GLubyte *)"GDI Generic";
    case GL_VERSION: return (const GLubyte *)"1.1.0";
    case GL_EXTENSIONS: return (const GLubyte *)"GL_WIN_swap_hint GL_EXT_bgra GL_EXT_paletted_texture";
    }
    gl_err(c, GL_INVALID_ENUM);
    return NULL;
}

GLF(void, GetClipPlane)(GLenum p, GLdouble *o)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (p < GL_CLIP_PLANE0 || p >= GL_CLIP_PLANE0 + MAXCLIP)
        FAIL(c, GL_INVALID_ENUM);
    for (int i = 0; i < 4; i++)
        o[i] = c->s.trans.clip[p - GL_CLIP_PLANE0][i];
}

GLF(void, GetPointerv)(GLenum p, GLvoid **o)
{
    static const BYTE a[] = { A_VERTEX, A_NORMAL, A_COLOR, A_INDEX, A_TEX, A_EDGE };
    struct gl *c = cur();
    if (p >= GL_VERTEX_ARRAY_POINTER && p <= GL_EDGE_FLAG_ARRAY_POINTER)
        *o = (void *)c->cl.a[a[p - GL_VERTEX_ARRAY_POINTER]].p;
    else if (p == GL_FEEDBACK_BUFFER_POINTER)
        *o = c->fb;
    else if (p == GL_SELECTION_BUFFER_POINTER)
        *o = c->sel;
    else
        gl_err(c, GL_INVALID_ENUM);
}

/* ---- lights, materials, texture environment and coordinates: the values,
 * how many; as integers colours use the whole range */

static int light_value(struct gl *c, GLenum light, GLenum p, float *v)
{
    if (light < GL_LIGHT0 || light >= GL_LIGHT0 + MAXLIGHT)
        return 0;
    const struct gl_light *l = &c->s.light.l[light - GL_LIGHT0];
    switch (p) {
    case GL_AMBIENT: copy4(v, l->ambient); return 4;
    case GL_DIFFUSE: copy4(v, l->diffuse); return 4;
    case GL_SPECULAR: copy4(v, l->specular); return 4;
    case GL_POSITION: copy4(v, l->pos); return 4;
    case GL_SPOT_DIRECTION: memcpy(v, l->spot, 12); return 3;
    case GL_SPOT_EXPONENT: v[0] = l->spot_exp; return 1;
    case GL_SPOT_CUTOFF: v[0] = l->cutoff; return 1;
    case GL_CONSTANT_ATTENUATION: case GL_LINEAR_ATTENUATION: case GL_QUADRATIC_ATTENUATION:
        v[0] = l->att[p - GL_CONSTANT_ATTENUATION];
        return 1;
    }
    return 0;
}

static int material_value(struct gl *c, GLenum face, GLenum p, float *v)
{
    if (face != GL_FRONT && face != GL_BACK)
        return 0;
    const struct gl_material *m = &c->s.light.m[face == GL_BACK];
    switch (p) {
    case GL_AMBIENT: copy4(v, m->ambient); return 4;
    case GL_DIFFUSE: copy4(v, m->diffuse); return 4;
    case GL_SPECULAR: copy4(v, m->specular); return 4;
    case GL_EMISSION: copy4(v, m->emission); return 4;
    case GL_SHININESS: v[0] = m->shine; return 1;
    case GL_COLOR_INDEXES: memcpy(v, m->index, 12); return 3;
    }
    return 0;
}

static int env_value(struct gl *c, GLenum t, GLenum p, float *v)
{
    if (t == GL_TEXTURE_ENV && p == GL_TEXTURE_ENV_COLOR) {
        copy4(v, c->s.tex.env_color);
        return 4;
    }
    if (t != GL_TEXTURE_ENV || p != GL_TEXTURE_ENV_MODE)
        return 0;
    v[0] = (float)c->s.tex.env;
    return 1;
}

static int gen_value(struct gl *c, GLenum k, GLenum p, float *v)
{
    if (k < GL_S || k > GL_Q)
        return 0;
    const struct texgen *g = &c->s.tex.gen[k - GL_S];
    if (p == GL_TEXTURE_GEN_MODE) {
        v[0] = (float)g->mode;
        return 1;
    }
    if (p != GL_OBJECT_PLANE && p != GL_EYE_PLANE)
        return 0;
    copy4(v, p == GL_OBJECT_PLANE ? g->obj : g->eye);
    return 4;
}

#define GETTER(name, T, value, unit)                                            \
    GLF(void, Get##name)(GLenum a, GLenum p, T *o)                              \
    {                                                                           \
        struct gl *c = cur();                                                   \
        float v[4];                                                             \
        OUTSIDE(c);                                                             \
        int n = value(c, a, p, v), whole = (T)0.5f != 0;                        \
        if (!n)                                                                 \
            FAIL(c, GL_INVALID_ENUM);                                           \
        for (int i = 0; i < n; i++)                                             \
            o[i] = whole ? (T)v[i] : (T)((unit) ? unit_int(v[i]) : f2i(v[i]));  \
    }
#define IS_COLOR ((p >= GL_AMBIENT && p <= GL_SPECULAR) || p == GL_EMISSION)
GETTER(Lightfv, GLfloat, light_value, 0)
GETTER(Lightiv, GLint, light_value, IS_COLOR)
GETTER(Materialfv, GLfloat, material_value, 0)
GETTER(Materialiv, GLint, material_value, IS_COLOR)
GETTER(TexEnvfv, GLfloat, env_value, 0)
GETTER(TexEnviv, GLint, env_value, p == GL_TEXTURE_ENV_COLOR)
GETTER(TexGenfv, GLfloat, gen_value, 0)
GETTER(TexGendv, GLdouble, gen_value, 0)
GETTER(TexGeniv, GLint, gen_value, 0)
