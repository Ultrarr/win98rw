/* W98GL.DLL: textures. Every level is kept as 32-bit ARGB, whatever its
 * internal format, in the way the texture environment wants it: a missing
 * colour is white, a missing alpha is 255. A paletted texture keeps its
 * indices too.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

#define COLOR_INDEX1_EXT 0x80E2
#define COLOR_INDEX16_EXT 0x80E7

/* ---- objects */

struct gl_texture *tex_new(DWORD name)
{
    struct gl_texture *t = mem_alloc(sizeof *t);
    if (!t)
        return NULL;
    t->name = name;
    t->p.min = GL_NEAREST_MIPMAP_LINEAR;
    t->p.mag = GL_LINEAR;
    t->p.wraps = t->p.wrapt = GL_REPEAT;
    t->p.priority = 1;
    t->dirty = 1;
    return t;
}

static void level_free(struct texlevel *l)
{
    if (l->argb)
        mem_free(l->argb);
    if (l->idx)
        mem_free(l->idx);
    memset(l, 0, sizeof *l);
}

void tex_free(struct gl_texture *t)
{
    for (int i = 0; i < TEXLEVELS; i++)
        level_free(&t->lev[i]);
    if (t->pal)
        mem_free(t->pal);
    mem_free(t);
}

static int is_power(int v) { return v > 0 && !(v & (v - 1)); }

/* the levels for the rasterizer, and whether there are all that the filter needs */
static void tex_finish(struct gl_texture *t)
{
    int w = t->lev[0].w, h = t->lev[0].h, n = 0;
    t->dirty = 0;
    t->complete = 0;
    if (!w)
        return;
    int all = t->p.min == GL_NEAREST || t->p.min == GL_LINEAR ? 1 : TEXLEVELS;
    for (; n < all; n++) {
        const struct texlevel *l = &t->lev[n];
        struct swlevel *s = &t->sw.lev[n];
        if (l->w != w || l->h != h || l->internal != t->lev[0].internal || l->border != t->lev[0].border || !l->argb)
            return;
        s->argb = l->argb;
        s->w = w;
        s->h = h;
        s->wmask = w - 1;
        s->hmask = h - 1;
        s->lw = __builtin_ctz((unsigned)w);
        if (w == 1 && h == 1) {
            n++;
            break;
        }
        w = imax(1, w >> 1);
        h = imax(1, h >> 1);
    }
    t->sw.nlev = n;
    t->sw.pow2 = t->sw.valid = 1;
    t->complete = 1;
}

struct gl_texture *tex_use(struct gl *c)
{
    for (int d = 1; d >= 0; d--)
        if (on(c, d ? E_TEXTURE_2D : E_TEXTURE_1D)) {
            struct gl_texture *t = c->s.tex.bound[d];
            if (t->dirty)
                tex_finish(t);
            return t->complete ? t : NULL;
        }
    return NULL;
}

static void changed(struct gl *c, struct gl_texture *t)
{
    t->dirty = 1;
    c->dirty |= D_RASTER;
}

GLF(void, GenTextures)(GLsizei n, GLuint *o)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    if (!n)
        return;
    DWORD first = map_free_range(&c->sh->tex, n);
    for (int i = 0; i < n; i++) {
        struct gl_texture *t = tex_new(first + (DWORD)i);
        if (!t)
            FAIL(c, GL_OUT_OF_MEMORY);
        t->refs = 1;                            /* the name's */
        map_set(&c->sh->tex, t->name, t);
        o[i] = t->name;
    }
}

GLF(void, BindTexture)(GLenum target, GLuint name)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (target != GL_TEXTURE_1D && target != GL_TEXTURE_2D)
        FAIL(c, GL_INVALID_ENUM);
    int d = target == GL_TEXTURE_2D;
    struct gl_texture *t = name ? map_get(&c->sh->tex, name) : c->def[d];
    if (!t) {
        if (!(t = tex_new(name)))
            FAIL(c, GL_OUT_OF_MEMORY);
        t->refs = 1;
        map_set(&c->sh->tex, name, t);
    }
    if (!t->dim)
        t->dim = d + 1;
    else if (t->dim != d + 1)
        FAIL(c, GL_INVALID_OPERATION);
    if (c->s.tex.bound[d] == t)
        return;
    tex_bind(&c->s.tex.bound[d], t);
    c->dirty |= D_RASTER;
}

GLF(void, DeleteTextures)(GLsizei n, const GLuint *names)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    for (int i = 0; i < n; i++) {
        struct gl_texture *t = names[i] ? map_get(&c->sh->tex, names[i]) : NULL;
        if (!t)
            continue;
        for (int d = 0; d < 2; d++)
            if (c->s.tex.bound[d] == t)
                tex_bind(&c->s.tex.bound[d], c->def[d]);
        map_set(&c->sh->tex, names[i], NULL);
        tex_bind(&t, NULL);
        c->dirty |= D_RASTER;
    }
}

GLF(GLboolean, IsTexture)(GLuint name)
{
    struct gl *c = cur();
    OUTSIDE0(c);
    struct gl_texture *t = name ? map_get(&c->sh->tex, name) : NULL;
    return t && t->dim;
}

GLF(GLboolean, AreTexturesResident)(GLsizei n, const GLuint *names, GLboolean *r)
{
    struct gl *c = cur();
    OUTSIDE0(c);
    for (int i = 0; i < n; i++)
        if (!names[i] || !map_get(&c->sh->tex, names[i])) {
            gl_err(c, GL_INVALID_VALUE);
            return 0;
        }
    (void)r;                                    /* left alone when all are */
    return n >= 0;
}

GLF(void, PrioritizeTextures)(GLsizei n, const GLuint *names, const GLclampf *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (n < 0)
        FAIL(c, GL_INVALID_VALUE);
    for (int i = 0; i < n; i++) {
        struct gl_texture *t = names[i] ? map_get(&c->sh->tex, names[i]) : NULL;
        if (t)
            t->p.priority = clamp01(p[i]);
    }
}

/* ---- parameters */

static struct gl_texture *target(struct gl *c, GLenum t)
{
    if (t == GL_TEXTURE_1D || t == GL_TEXTURE_2D)
        return c->s.tex.bound[t == GL_TEXTURE_2D];
    gl_err(c, GL_INVALID_ENUM);
    return NULL;
}

GLF(void, TexParameterfv)(GLenum k, GLenum p, const GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    struct gl_texture *t = target(c, k);
    if (!t)
        return;
    GLenum e = v[0] >= 0 && v[0] < 65536 ? (GLenum)f2i(v[0]) : 0;
    switch (p) {
    case GL_TEXTURE_MIN_FILTER:
        if (e != GL_NEAREST && e != GL_LINEAR && (e < GL_NEAREST_MIPMAP_NEAREST || e > GL_LINEAR_MIPMAP_LINEAR))
            FAIL(c, GL_INVALID_ENUM);
        t->p.min = e;
        break;
    case GL_TEXTURE_MAG_FILTER:
        if (e != GL_NEAREST && e != GL_LINEAR)
            FAIL(c, GL_INVALID_ENUM);
        t->p.mag = e;
        break;
    case GL_TEXTURE_WRAP_S: case GL_TEXTURE_WRAP_T:
        if (e != GL_CLAMP && e != GL_REPEAT)
            FAIL(c, GL_INVALID_ENUM);
        *(p == GL_TEXTURE_WRAP_S ? &t->p.wraps : &t->p.wrapt) = e;
        break;
    case GL_TEXTURE_BORDER_COLOR:
        for (int i = 0; i < 4; i++)
            t->p.border[i] = clamp01(v[i]);
        break;
    case GL_TEXTURE_PRIORITY: t->p.priority = clamp01(v[0]); break;
    default: FAIL(c, GL_INVALID_ENUM);
    }
    changed(c, t);
}
GLF(void, TexParameterf)(GLenum k, GLenum p, GLfloat v)
{
    if (p == GL_TEXTURE_BORDER_COLOR)
        FAIL(cur(), GL_INVALID_ENUM);
    s_TexParameterfv(k, p, &v);
}
GLF(void, TexParameteri)(GLenum k, GLenum p, GLint v) { s_TexParameterf(k, p, (float)v); }
GLF(void, TexParameteriv)(GLenum k, GLenum p, const GLint *v)
{
    float f[4] = { (float)v[0] };
    for (int i = 0; p == GL_TEXTURE_BORDER_COLOR && i < 4; i++)
        f[i] = (2 * (float)v[i] + 1) * (1 / 4294967295.0f);
    s_TexParameterfv(k, p, f);
}

GLF(void, TexEnvfv)(GLenum t, GLenum p, const GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (t != GL_TEXTURE_ENV)
        FAIL(c, GL_INVALID_ENUM);
    if (p == GL_TEXTURE_ENV_MODE) {
        GLenum e = v[0] >= 0 && v[0] < 65536 ? (GLenum)f2i(v[0]) : 0;
        if (e != GL_MODULATE && e != GL_DECAL && e != GL_BLEND && e != GL_REPLACE)
            FAIL(c, GL_INVALID_ENUM);
        c->s.tex.env = e;
    } else if (p == GL_TEXTURE_ENV_COLOR) {
        for (int i = 0; i < 4; i++)
            c->s.tex.env_color[i] = clamp01(v[i]);
    } else {
        FAIL(c, GL_INVALID_ENUM);
    }
    c->dirty |= D_RASTER;
}
GLF(void, TexEnvf)(GLenum t, GLenum p, GLfloat v)
{
    if (p != GL_TEXTURE_ENV_MODE)
        FAIL(cur(), GL_INVALID_ENUM);
    s_TexEnvfv(t, p, &v);
}
GLF(void, TexEnvi)(GLenum t, GLenum p, GLint v) { s_TexEnvf(t, p, (float)v); }
GLF(void, TexEnviv)(GLenum t, GLenum p, const GLint *v)
{
    float f[4] = { (float)v[0] };
    for (int i = 0; p == GL_TEXTURE_ENV_COLOR && i < 4; i++)
        f[i] = (2 * (float)v[i] + 1) * (1 / 4294967295.0f);
    s_TexEnvfv(t, p, f);
}

/* ---- images */

static GLenum base_of(int f)
{
    switch (f) {
    case 1: case GL_LUMINANCE: case GL_LUMINANCE4: case GL_LUMINANCE8: case GL_LUMINANCE12: case GL_LUMINANCE16: return GL_LUMINANCE;
    case 2: case GL_LUMINANCE_ALPHA: case GL_LUMINANCE4_ALPHA4: case GL_LUMINANCE6_ALPHA2: case GL_LUMINANCE8_ALPHA8:
    case GL_LUMINANCE12_ALPHA4: case GL_LUMINANCE12_ALPHA12: case GL_LUMINANCE16_ALPHA16: return GL_LUMINANCE_ALPHA;
    case 3: case GL_RGB: case GL_R3_G3_B2: case GL_RGB4: case GL_RGB5: case GL_RGB8: case GL_RGB10: case GL_RGB12: case GL_RGB16:
        return GL_RGB;
    case 4: case GL_RGBA: case GL_RGBA2: case GL_RGBA4: case GL_RGB5_A1: case GL_RGBA8: case GL_RGB10_A2: case GL_RGBA12: case GL_RGBA16:
        return GL_RGBA;
    case GL_ALPHA: case GL_ALPHA4: case GL_ALPHA8: case GL_ALPHA12: case GL_ALPHA16: return GL_ALPHA;
    case GL_INTENSITY: case GL_INTENSITY4: case GL_INTENSITY8: case GL_INTENSITY12: case GL_INTENSITY16: return GL_INTENSITY;
    }
    return f >= COLOR_INDEX1_EXT && f <= COLOR_INDEX16_EXT ? GL_RGBA : 0;
}
static int is_paletted(int f) { return f >= COLOR_INDEX1_EXT && f <= COLOR_INDEX16_EXT; }

/* red green blue alpha to what the texture keeps */
static void to_base(GLenum base, DWORD *o, int n)
{
    switch (base) {
    case GL_ALPHA:
        for (int i = 0; i < n; i++) o[i] |= 0xFFFFFF;
        break;
    case GL_LUMINANCE:
        for (int i = 0; i < n; i++) o[i] = 0xFF000000 | (o[i] >> 16 & 255) * 0x10101;
        break;
    case GL_LUMINANCE_ALPHA:
        for (int i = 0; i < n; i++) o[i] = (o[i] & 0xFF000000) | (o[i] >> 16 & 255) * 0x10101;
        break;
    case GL_INTENSITY:
        for (int i = 0; i < n; i++) o[i] = (o[i] >> 16 & 255) * 0x1010101;
        break;
    case GL_RGB:
        for (int i = 0; i < n; i++) o[i] |= 0xFF000000;
        break;
    }
}

static void to_argb(const float *v, int n, DWORD *o)
{
    for (int i = 0; i < n; i++, v += 4)
        o[i] = (DWORD)f2i(clamp01(v[3]) * 255) << 24 | (DWORD)f2i(clamp01(v[0]) * 255) << 16 | (DWORD)f2i(clamp01(v[1]) * 255) << 8 |
               (DWORD)f2i(clamp01(v[2]) * 255);
}

static void from_argb(const DWORD *a, int n, float *v)
{
    const float u = 1 / 255.0f;
    for (int i = 0; i < n; i++, v += 4)
        set4(v, (float)(a[i] >> 16 & 255) * u, (float)(a[i] >> 8 & 255) * u, (float)(a[i] & 255) * u, (float)(a[i] >> 24) * u);
}

static void palette_apply(struct gl_texture *t, struct texlevel *l)
{
    if (!l->idx)
        return;
    int n = l->w * l->h;
    for (int i = 0; i < n; i++)
        l->argb[i] = t->pal && l->idx[i] < t->npal ? t->pal[l->idx[i]] : 0xFF000000;
}

/* a rectangle of an image into a level; skip: the border */
static void fill(struct gl *c, struct gl_texture *t, struct texlevel *l, int x, int y, int w, int h, int skip, int row, int rows, GLenum format, GLenum type,
                 const void *pixels)
{
    const struct store *s = &c->cl.unpack;
    int plain = transfer_plain(c);
    float in[CHUNK], v[CHUNK * 4];
    for (int j = 0; j < h; j++) {
        const BYTE *p = image_row(s, pixels, row, format, type, j + (rows > 1 ? skip : 0));
        DWORD *o = l->argb + (y + j) * l->w + x;
        if (l->idx) {
            BYTE *k = l->idx + (y + j) * l->w + x;
            for (int i = 0, m; i < w; i += m) {
                m = imin(w - i, CHUNK);
                row_get(s, p, i + skip, m, format, type, in);
                transfer_index(c, in, m, 0);
                for (int q = 0; q < m; q++)
                    k[i + q] = (BYTE)f2i(in[q]);
            }
            continue;
        }
        if (!plain || !row_argb(s, p, skip, w, format, type, o))
            for (int i = 0, m; i < w; i += m) {
                m = imin(w - i, CHUNK);
                if (format == GL_COLOR_INDEX) {
                    row_get(s, p, i + skip, m, format, type, in);
                    transfer_index(c, in, m, 0);
                    index_rgba(c, in, v, m);
                } else {
                    row_get(s, p, i + skip, m, format, type, v);
                    transfer_rgba(c, v, m);
                }
                to_argb(v, m, o + i);
            }
        to_base(l->base, o, w);
    }
    palette_apply(t, l);
}

/* checks of an image; the level and its size without border, or 0 */
static int image_ok(struct gl *c, int level, int internal, int w, int h, int border, int two)
{
    if (level < 0 || level >= TEXLEVELS || (border != 0 && border != 1) || !base_of(internal)) {
        gl_err(c, GL_INVALID_VALUE);
        return 0;
    }
    int iw = w - 2 * border, ih = two ? h - 2 * border : 1;
    if (w < 0 || h < 0 || (w && !is_power(iw)) || (h && !is_power(ih))) {
        gl_err(c, GL_INVALID_VALUE);
        return 0;
    }
    return iw <= MAXTEX >> level && ih <= MAXTEX >> level ? 1 : -1;
}

static struct texlevel *level_new(struct gl *c, struct gl_texture *t, int level, int internal, int w, int h, int border, int two)
{
    struct texlevel *l = &t->lev[level];
    w -= 2 * border;
    h = two ? h - 2 * border : 1;
    /* the memory of the level it replaces serves again */
    if (l->w != w || l->h != h || !l->argb || !l->idx != !is_paletted(internal)) {
        level_free(l);
        changed(c, t);
        if (w <= 0 || h <= 0)
            return NULL;
        l->argb = mem_alloc_raw((unsigned)(w * h) * 4);
        if (is_paletted(internal))
            l->idx = mem_alloc((unsigned)(w * h));
        if (!l->argb || (is_paletted(internal) && !l->idx)) {
            level_free(l);
            gl_err(c, GL_OUT_OF_MEMORY);
            return NULL;
        }
    }
    l->w = w;
    l->h = h;
    l->internal = internal;
    l->border = border;
    l->base = base_of(internal);
    changed(c, t);
    return l;
}

static void image(GLenum t, int two, int level, int internal, int w, int h, int border, GLenum format, GLenum type, const void *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    int proxy = t == (two ? GL_PROXY_TEXTURE_2D : GL_PROXY_TEXTURE_1D);
    if (!proxy && t != (two ? GL_TEXTURE_2D : GL_TEXTURE_1D))
        FAIL(c, GL_INVALID_ENUM);
    if (!image_check(c, format, type))
        return;
    if (format == GL_STENCIL_INDEX || format == GL_DEPTH_COMPONENT)
        FAIL(c, GL_INVALID_ENUM);
    if (is_paletted(internal) && format != GL_COLOR_INDEX)
        FAIL(c, GL_INVALID_OPERATION);
    int ok = image_ok(c, level, internal, w, h, border, two);
    if (proxy) {
        if (!ok)
            return;
        struct texlevel *l = &c->prox[two][level];
        memset(l, 0, sizeof *l);
        if (ok > 0) {
            l->w = w - 2 * border;
            l->h = two ? h - 2 * border : 1;
            l->internal = internal;
            l->border = border;
            l->base = base_of(internal);
        }
        return;
    }
    if (ok <= 0) {
        if (ok < 0)
            gl_err(c, GL_INVALID_VALUE);
        return;
    }
    struct gl_texture *x = c->s.tex.bound[two];
    struct texlevel *l = level_new(c, x, level, internal, w, h, border, two);
    if (!l)
        return;
    if (p)
        fill(c, x, l, 0, 0, l->w, l->h, border, w, h, format, type, p);
    else
        palette_apply(x, l);
}
GLF(void, TexImage1D)(GLenum t, GLint level, GLint internal, GLsizei w, GLint border, GLenum format, GLenum type, const GLvoid *p)
{
    image(t, 0, level, internal, w, 1, border, format, type, p);
}
GLF(void, TexImage2D)(GLenum t, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const GLvoid *p)
{
    image(t, 1, level, internal, w, h, border, format, type, p);
}

/* the level a part of which changes; x and y become those without the border */
static struct texlevel *part(struct gl *c, GLenum t, int two, int level, int *x, int *y, int *w, int *h)
{
    if (t != (two ? GL_TEXTURE_2D : GL_TEXTURE_1D)) {
        gl_err(c, GL_INVALID_ENUM);
        return NULL;
    }
    if (level < 0 || level >= TEXLEVELS || *w < 0 || *h < 0) {
        gl_err(c, GL_INVALID_VALUE);
        return NULL;
    }
    struct texlevel *l = &c->s.tex.bound[two]->lev[level];
    if (!l->w) {
        gl_err(c, GL_INVALID_OPERATION);
        return NULL;
    }
    int b = l->border;
    if (*x < -b || *y < -b || *x + *w > l->w + b || *y + *h > l->h + (two ? b : 0)) {
        gl_err(c, GL_INVALID_VALUE);
        return NULL;
    }
    changed(c, c->s.tex.bound[two]);
    return l;
}

static void sub_image(GLenum t, int two, int level, int x, int y, int w, int h, GLenum format, GLenum type, const void *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (!image_check(c, format, type))
        return;
    if (format == GL_STENCIL_INDEX || format == GL_DEPTH_COMPONENT)
        FAIL(c, GL_INVALID_ENUM);
    struct texlevel *l = part(c, t, two, level, &x, &y, &w, &h);
    if (!l || !w || !h || !p)
        return;
    if (l->idx && format != GL_COLOR_INDEX)
        FAIL(c, GL_INVALID_OPERATION);
    int row = w;
    const struct store *u = &c->cl.unpack;
    struct store own = *u;
    /* the border's texels are left out */
    if (x < 0) { own.skip_pixels -= x; w += x; x = 0; if (!own.row) own.row = row; }
    if (y < 0) { own.skip_rows -= y; h += y; y = 0; }
    w = imin(w, l->w - x);
    h = imin(h, l->h - y);
    if (w <= 0 || h <= 0)
        return;
    struct store keep = *u;
    c->cl.unpack = own;
    fill(c, c->s.tex.bound[two], l, x, y, w, h, 0, row, h, format, type, p);
    c->cl.unpack = keep;
}
GLF(void, TexSubImage1D)(GLenum t, GLint level, GLint x, GLsizei w, GLenum format, GLenum type, const GLvoid *p)
{
    sub_image(t, 0, level, x, 0, w, 1, format, type, p);
}
GLF(void, TexSubImage2D)(GLenum t, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const GLvoid *p)
{
    sub_image(t, 1, level, x, y, w, h, format, type, p);
}

/* from the colour buffer */
static void copy_rows(struct gl *c, struct texlevel *l, int x, int y, int sx, int sy, int w, int h)
{
    for (int j = 0; j < h; j++) {
        DWORD *o = l->argb + (y + j) * l->w + x;
        read_argb(c, sx, sy + j, w, o);
        if (!transfer_plain(c)) {
            float v[CHUNK * 4];
            for (int i = 0, m; i < w; i += m) {
                m = imin(w - i, CHUNK);
                from_argb(o + i, m, v);
                transfer_rgba(c, v, m);
                to_argb(v, m, o + i);
            }
        }
        to_base(l->base, o, w);
    }
}
static void copy_image(GLenum t, int two, int level, GLenum internal, int x, int y, int w, int h, int border)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (t != (two ? GL_TEXTURE_2D : GL_TEXTURE_1D) || !base_of((int)internal) || is_paletted((int)internal) || internal < 5)
        FAIL(c, GL_INVALID_ENUM);
    if (c->d->ci)
        FAIL(c, GL_INVALID_OPERATION);
    int ok = image_ok(c, level, (int)internal, w, h, border, two);
    if (ok < 0)
        gl_err(c, GL_INVALID_VALUE);
    if (ok <= 0)
        return;
    struct texlevel *l = level_new(c, c->s.tex.bound[two], level, (int)internal, w, h, border, two);
    if (l)
        copy_rows(c, l, 0, 0, x + border, y + (two ? border : 0), l->w, l->h);
}
GLF(void, CopyTexImage1D)(GLenum t, GLint level, GLenum internal, GLint x, GLint y, GLsizei w, GLint border)
{
    copy_image(t, 0, level, internal, x, y, w, 1, border);
}
GLF(void, CopyTexImage2D)(GLenum t, GLint level, GLenum internal, GLint x, GLint y, GLsizei w, GLsizei h, GLint border)
{
    copy_image(t, 1, level, internal, x, y, w, h, border);
}
static void copy_sub(GLenum t, int two, int level, int tx, int ty, int x, int y, int w, int h)
{
    struct gl *c = cur();
    OUTSIDE(c);
    struct texlevel *l = part(c, t, two, level, &tx, &ty, &w, &h);
    if (!l)
        return;
    if (c->d->ci || l->idx)
        FAIL(c, GL_INVALID_OPERATION);
    if (tx < 0) { x -= tx; w += tx; tx = 0; }
    if (ty < 0) { y -= ty; h += ty; ty = 0; }
    copy_rows(c, l, tx, ty, x, y, imin(w, l->w - tx), imin(h, l->h - ty));
}
GLF(void, CopyTexSubImage1D)(GLenum t, GLint level, GLint tx, GLint x, GLint y, GLsizei w) { copy_sub(t, 0, level, tx, 0, x, y, w, 1); }
GLF(void, CopyTexSubImage2D)(GLenum t, GLint level, GLint tx, GLint ty, GLint x, GLint y, GLsizei w, GLsizei h)
{
    copy_sub(t, 1, level, tx, ty, x, y, w, h);
}

/* ---- questions */

GLF(void, GetTexImage)(GLenum t, GLint level, GLenum format, GLenum type, GLvoid *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    struct gl_texture *x = target(c, t);
    if (!x || !image_check(c, format, type))
        return;
    if (format == GL_STENCIL_INDEX || format == GL_DEPTH_COMPONENT)
        FAIL(c, GL_INVALID_ENUM);
    if (level < 0 || level >= TEXLEVELS)
        FAIL(c, GL_INVALID_VALUE);
    const struct texlevel *l = &x->lev[level];
    if (format == GL_COLOR_INDEX && l->w && !l->idx)
        FAIL(c, GL_INVALID_OPERATION);
    float v[CHUNK * 4];
    int b = l->border, wide = l->w + 2 * b;
    for (int j = 0; j < l->h; j++) {
        BYTE *o = (BYTE *)image_row(&c->cl.pack, p, wide, format, type, j + (t == GL_TEXTURE_2D ? b : 0));
        const DWORD *q = l->argb + j * l->w;
        for (int i = 0, m; i < l->w; i += m) {
            m = imin(l->w - i, CHUNK);
            for (int k = 0; k < m; k++) {
                if (format == GL_COLOR_INDEX) {
                    v[k] = (float)l->idx[j * l->w + i + k];
                    continue;
                }
                float *f = &v[k * 4];
                from_argb(&q[i + k], 1, f);
                /* one that is grey counts as red */
                if (l->base == GL_LUMINANCE || l->base == GL_LUMINANCE_ALPHA || l->base == GL_INTENSITY)
                    f[1] = f[2] = 0;
                if (l->base == GL_ALPHA)
                    f[0] = f[1] = f[2] = 0;
                if (l->base == GL_INTENSITY)
                    f[3] = 1;
            }
            row_put(&c->cl.pack, o, i + b, m, format, type, v);
        }
    }
}

/* bits of red green blue alpha luminance intensity */
static int size_of(const struct texlevel *l, int what)
{
    static const struct { GLenum base; BYTE bits; } has[] = { { GL_ALPHA, 8 }, { GL_LUMINANCE, 16 }, { GL_LUMINANCE_ALPHA, 24 }, { GL_INTENSITY, 32 },
                                                              { GL_RGB, 7 }, { GL_RGBA, 15 } };
    for (int i = 0; l->w && !l->idx && i < COUNT(has); i++)
        if (has[i].base == l->base)
            return has[i].bits >> what & 1 ? 8 : 0;
    return 0;
}

GLF(void, GetTexLevelParameterfv)(GLenum t, GLint level, GLenum p, GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (level < 0 || level >= TEXLEVELS)
        FAIL(c, GL_INVALID_VALUE);
    const struct texlevel *l;
    if (t == GL_PROXY_TEXTURE_1D || t == GL_PROXY_TEXTURE_2D) {
        l = &c->prox[t == GL_PROXY_TEXTURE_2D][level];
    } else {
        struct gl_texture *x = target(c, t);
        if (!x)
            return;
        l = &x->lev[level];
    }
    int b = l->border;
    switch (p) {
    case GL_TEXTURE_WIDTH: *v = l->w ? (float)(l->w + 2 * b) : 0; break;
    case GL_TEXTURE_HEIGHT: *v = l->w ? (float)(l->h + (t == GL_TEXTURE_2D || t == GL_PROXY_TEXTURE_2D ? 2 * b : 0)) : 0; break;
    case GL_TEXTURE_INTERNAL_FORMAT: *v = l->w ? (float)l->internal : 1; break;
    case GL_TEXTURE_BORDER: *v = (float)b; break;
    case GL_TEXTURE_RED_SIZE: *v = (float)size_of(l, 0); break;
    case GL_TEXTURE_GREEN_SIZE: *v = (float)size_of(l, 1); break;
    case GL_TEXTURE_BLUE_SIZE: *v = (float)size_of(l, 2); break;
    case GL_TEXTURE_ALPHA_SIZE: *v = (float)size_of(l, 3); break;
    case GL_TEXTURE_LUMINANCE_SIZE: *v = (float)size_of(l, 4); break;
    case GL_TEXTURE_INTENSITY_SIZE: *v = (float)size_of(l, 5); break;
    default: FAIL(c, GL_INVALID_ENUM);
    }
}
GLF(void, GetTexLevelParameteriv)(GLenum t, GLint level, GLenum p, GLint *v)
{
    float f = -1;
    s_GetTexLevelParameterfv(t, level, p, &f);
    if (f >= 0)
        *v = f2i(f);
}

static int parameter(struct gl *c, GLenum t, GLenum p, float *v)
{
    struct gl_texture *x = target(c, t);
    if (!x)
        return 0;
    switch (p) {
    case GL_TEXTURE_MIN_FILTER: *v = (float)x->p.min; return 1;
    case GL_TEXTURE_MAG_FILTER: *v = (float)x->p.mag; return 1;
    case GL_TEXTURE_WRAP_S: *v = (float)x->p.wraps; return 1;
    case GL_TEXTURE_WRAP_T: *v = (float)x->p.wrapt; return 1;
    case GL_TEXTURE_PRIORITY: *v = x->p.priority; return 1;
    case GL_TEXTURE_RESIDENT: *v = 1; return 1;
    case GL_TEXTURE_BORDER_COLOR: copy4(v, x->p.border); return 4;
    }
    gl_err(c, GL_INVALID_ENUM);
    return 0;
}
GLF(void, GetTexParameterfv)(GLenum t, GLenum p, GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    parameter(c, t, p, v);
}
GLF(void, GetTexParameteriv)(GLenum t, GLenum p, GLint *v)
{
    struct gl *c = cur();
    float f[4];
    OUTSIDE(c);
    int n = parameter(c, t, p, f);
    for (int i = 0; i < n; i++)
        v[i] = n == 4 || p == GL_TEXTURE_PRIORITY ? f2i(clampf(f[i], -1, 1) * 2147483520.0f) : f2i(f[i]);
}

/* ---- GL_EXT_paletted_texture: the names wglGetProcAddress knows */

static void WINAPI color_sub_table(GLenum t, GLsizei start, GLsizei n, GLenum format, GLenum type, const GLvoid *p)
{
    struct gl *c = cur();
    if (!c)                                     /* no table stands in for these */
        return;
    OUTSIDE(c);
    struct gl_texture *x = target(c, t);
    if (!x || !image_check(c, format, type))
        return;
    if (start < 0 || n < 0 || start + n > x->npal)
        FAIL(c, GL_INVALID_VALUE);
    for (int i = 0, m; i < n; i += m) {
        float v[CHUNK * 4];
        m = imin(n - i, CHUNK);
        row_get(&c->cl.unpack, image_row(&c->cl.unpack, p, n, format, type, 0), i, m, format, type, v);
        to_argb(v, m, x->pal + start + i);
        to_base(base_of(x->palfmt), x->pal + start + i, m);
    }
    for (int i = 0; i < TEXLEVELS; i++)
        palette_apply(x, &x->lev[i]);
    changed(c, x);
}
static void WINAPI color_table(GLenum t, GLenum internal, GLsizei n, GLenum format, GLenum type, const GLvoid *p)
{
    struct gl *c = cur();
    if (!c)                                     /* no table stands in for these */
        return;
    OUTSIDE(c);
    struct gl_texture *x = target(c, t);
    if (!x || !image_check(c, format, type))
        return;
    if (!base_of((int)internal))
        FAIL(c, GL_INVALID_ENUM);
    if (!is_power(n) || n > 65536)
        FAIL(c, GL_INVALID_VALUE);
    DWORD *q = mem_alloc((unsigned)n * 4);
    if (!q)
        FAIL(c, GL_OUT_OF_MEMORY);
    if (x->pal)
        mem_free(x->pal);
    x->pal = q;
    x->npal = n;
    x->palfmt = (int)internal;
    color_sub_table(t, 0, n, format, type, p);
}
static void WINAPI get_color_table(GLenum t, GLenum format, GLenum type, GLvoid *p)
{
    struct gl *c = cur();
    if (!c)                                     /* no table stands in for these */
        return;
    OUTSIDE(c);
    struct gl_texture *x = target(c, t);
    if (!x || !image_check(c, format, type))
        return;
    for (int i = 0; i < x->npal; i++) {
        float v[4];
        from_argb(&x->pal[i], 1, v);
        row_put(&c->cl.pack, (BYTE *)image_row(&c->cl.pack, p, x->npal, format, type, 0), i, 1, format, type, v);
    }
}
static void WINAPI get_color_table_iv(GLenum t, GLenum p, GLint *v)
{
    struct gl *c = cur();
    if (!c)                                     /* no table stands in for these */
        return;
    OUTSIDE(c);
    struct gl_texture *x = target(c, t);
    if (!x)
        return;
    GLenum b = base_of(x->palfmt);
    if (p == 0x80D8)                            /* GL_COLOR_TABLE_FORMAT_EXT .. ALPHA_SIZE_EXT */
        *v = x->npal ? x->palfmt : GL_RGBA;
    else if (p == 0x80D9)
        *v = x->npal;
    else if (p >= 0x80DA && p <= 0x80DD)
        *v = x->npal && (p == 0x80DD ? b == GL_RGBA : b == GL_RGB || b == GL_RGBA) ? 8 : 0;
    else
        gl_err(c, GL_INVALID_ENUM);
}
static void WINAPI get_color_table_fv(GLenum t, GLenum p, GLfloat *v)
{
    GLint i = -1;
    get_color_table_iv(t, p, &i);
    if (i >= 0)
        *v = (float)i;
}

static void WINAPI add_swap_hint(GLint x, GLint y, GLsizei w, GLsizei h) { (void)x; (void)y; (void)w; (void)h; }

void *tex_ext(const char *name)
{
    static const struct { const char *n; void *f; } t[] = {
        { "glColorTableEXT", color_table },       { "glColorSubTableEXT", color_sub_table },
        { "glGetColorTableEXT", get_color_table }, { "glGetColorTableParameterivEXT", get_color_table_iv },
        { "glGetColorTableParameterfvEXT", get_color_table_fv }, { "glAddSwapHintRectWIN", add_swap_hint },
    };
    for (int i = 0; i < COUNT(t); i++)
        if (!strcmp_(name, t[i].n))
            return t[i].f;
    return NULL;
}
