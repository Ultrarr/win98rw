/* W98GL.DLL: pixel rectangles and bitmaps, to and from the buffers.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

/* ---- the raster position */

static void raster_vertex(struct gl *c, const struct vtx *v)
{
    float *p = c->s.cur.rpos;
    c->s.cur.rvalid = !v->out;
    if (v->out)
        return;
    set4(p, v->r.x + 0.5f, (float)c->d->h - v->r.y - 0.5f, v->r.z, v->clip[3]);
    if (c->d->ci)
        c->s.cur.rindex = v->r.col[0];
    else
        for (int i = 0; i < 4; i++)
            c->s.cur.rcolor[i] = v->r.col[i] * (1 / 255.0f);
    copy4(c->s.cur.rtex, c->need_tex ? v->tex : c->s.cur.tex);
    const float *e = c->mv[c->mvtop].m;
    c->s.cur.rdist = fabsf_(e[2] * v->obj[0] + e[6] * v->obj[1] + e[10] * v->obj[2] + e[14] * v->obj[3]);
}

void raster_pos(struct gl *c, float x, float y, float z, float w)
{
    struct vtx v;
    OUTSIDE(c);
    if (c->dirty & (D_MATRIX | D_LIGHT))
        vertex_derive(c);
    vtx_make(c, &v, x, y, z, w);
    raster_vertex(c, &v);
}
#define F(v) ((float)(v))
#define RASTERPOS(T, t)                                                                                              \
    GLF(void, RasterPos2##t)(T x, T y) { raster_pos(cur(), F(x), F(y), 0, 1); }                                      \
    GLF(void, RasterPos2##t##v)(const T *v) { raster_pos(cur(), F(v[0]), F(v[1]), 0, 1); }                           \
    GLF(void, RasterPos3##t)(T x, T y, T z) { raster_pos(cur(), F(x), F(y), F(z), 1); }                              \
    GLF(void, RasterPos3##t##v)(const T *v) { raster_pos(cur(), F(v[0]), F(v[1]), F(v[2]), 1); }                     \
    GLF(void, RasterPos4##t)(T x, T y, T z, T w) { raster_pos(cur(), F(x), F(y), F(z), F(w)); }                      \
    GLF(void, RasterPos4##t##v)(const T *v) { raster_pos(cur(), F(v[0]), F(v[1]), F(v[2]), F(v[3])); }
RASTERPOS(GLfloat, f)
RASTERPOS(GLdouble, d)
RASTERPOS(GLshort, s)
RASTERPOS(GLint, i)

/* the fragments' values at the raster position */
static void raster_rv(const struct gl *c, struct rv *v)
{
    memset(v, 0, sizeof *v);
    for (int i = 0; i < 4; i++)
        v->col[i] = c->d->ci ? c->s.cur.rindex : c->s.cur.rcolor[i] * 255;
    v->z = c->s.cur.rpos[2];
    v->w = 1;
    v->u[0] = c->s.cur.rtex[0];
    v->v[0] = c->s.cur.rtex[1];
    v->spc[3] = on(c, E_FOG) ? fog_at(c, c->s.cur.rdist) : 255;
}

/* what feedback and selection get instead; 0: draw */
static int instead(struct gl *c, GLenum token)
{
    if (c->rmode == GL_RENDER)
        return 0;
    if (c->rmode == GL_SELECT) {
        select_hit(c, c->s.cur.rpos[2]);
        return 1;
    }
    struct vtx v;
    memset(&v, 0, sizeof v);
    raster_rv(c, &v.r);
    v.r.x = c->s.cur.rpos[0] - 0.5f;
    v.r.y = (float)c->d->h - c->s.cur.rpos[1] - 0.5f;
    v.clip[3] = c->s.cur.rpos[3];
    copy4(v.tex, c->s.cur.rtex);
    feedback(c, (float)token);
    feedback_vertex(c, &v);
    return 1;
}

/* ---- reading */

void read_argb(struct gl *c, int x, int y, int n, DWORD *o)
{
    const struct drawable *d = c->d;
    const struct surface *s = &d->back;
    if (!d->dbl || c->s.pixel.read == GL_FRONT || c->s.pixel.read == GL_FRONT_LEFT || c->s.pixel.read == GL_LEFT)
        s = &d->front;
    y = d->h - 1 - y;
    if (y < 0 || y >= d->h || !s->bits) {
        memset(o, 0, (unsigned)n * 4);
        return;
    }
    while (n > 0 && x < 0) {
        *o++ = 0;
        x++;
        n--;
    }
    int k = imax(0, imin(n, d->w - x));
    unpack_row(d, s->bits + y * s->pitch + x * d->px, k, o);
    if (n > k)
        memset(o + k, 0, (unsigned)(n - k) * 4);
}

static void read_depth(const struct drawable *d, int x, int y, int n, int stencil, float *o)
{
    y = d->h - 1 - y;
    for (int i = 0; i < n; i++, x++) {
        o[i] = stencil ? 0 : 1;
        if (!d->z || x < 0 || x >= d->w || y < 0 || y >= d->h)
            continue;
        const BYTE *p = d->z + y * d->zpitch + x * d->zbytes;
        DWORD v = d->zbytes == 2 ? *(const WORD *)p : *(const DWORD *)p;
        if (stencil)
            o[i] = d->zbytes == 2 ? 0 : (float)(int)(v & 255);
        else
            o[i] = d->zbytes == 2 ? (float)(int)v * (1 / 65535.0f) : (float)(int)(v >> 8) * (1 / 16777215.0f);
    }
}

static void read_index(struct gl *c, int x, int y, int n, float *o)
{
    const struct drawable *d = c->d;
    const struct surface *s = d->dbl && c->s.pixel.read != GL_FRONT ? &d->back : &d->front;
    y = d->h - 1 - y;
    for (int i = 0; i < n; i++, x++)
        o[i] = s->bits && x >= 0 && x < d->w && y >= 0 && y < d->h ? (float)s->bits[y * s->pitch + x] : 0;
}

static void argb_floats(const DWORD *a, int n, float *v)
{
    const float u = 1 / 255.0f;
    for (int i = 0; i < n; i++, v += 4)
        set4(v, (float)(int)(a[i] >> 16 & 255) * u, (float)(int)(a[i] >> 8 & 255) * u, (float)(int)(a[i] & 255) * u,
             (float)(int)(a[i] >> 24) * u);
}

static DWORD floats_argb(const float *v)
{
    return (DWORD)f2i(clamp01(v[3]) * 255) << 24 | (DWORD)f2i(clamp01(v[0]) * 255) << 16 | (DWORD)f2i(clamp01(v[1]) * 255) << 8 |
           (DWORD)f2i(clamp01(v[2]) * 255);
}

static void depth_transfer(const struct gl *c, float *v, int n)
{
    if (c->s.pixel.dscale != 1 || c->s.pixel.dbias != 0)
        for (int i = 0; i < n; i++)
            v[i] = clamp01(v[i] * c->s.pixel.dscale + c->s.pixel.dbias);
}

/* whether the buffers have what a format asks for */
static int format_fits(struct gl *c, GLenum f, int drawing)
{
    int color = f != GL_COLOR_INDEX && f != GL_STENCIL_INDEX && f != GL_DEPTH_COMPONENT;
    if ((c->d->ci && color && drawing) || (!c->d->ci && f == GL_COLOR_INDEX && !drawing)) {
        gl_err(c, GL_INVALID_OPERATION);
        return 0;
    }
    return 1;
}

GLF(void, ReadPixels)(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (w < 0 || h < 0)
        FAIL(c, GL_INVALID_VALUE);
    if (!image_check(c, format, type) || !format_fits(c, format, 0))
        return;
    if (format != GL_DEPTH_COMPONENT && format != GL_STENCIL_INDEX)
        read_surface(c);
    const struct store *s = &c->cl.pack;
    int plain = transfer_plain(c) && type == GL_UNSIGNED_BYTE && !c->d->ci;
    DWORD px[CHUNK];
    float v[CHUNK * 4], in[CHUNK];
    for (int j = 0; j < h; j++) {
        BYTE *o = (BYTE *)image_row(s, p, w, format, type, j);
        for (int i = 0, m; i < w; i += m) {
            m = imin(w - i, CHUNK);
            if (format == GL_DEPTH_COMPONENT || format == GL_STENCIL_INDEX) {
                read_depth(c->d, x + i, y + j, m, format == GL_STENCIL_INDEX, v);
                if (format == GL_DEPTH_COMPONENT)
                    depth_transfer(c, v, m);
                else
                    transfer_index(c, v, m, 1);
            } else if (c->d->ci) {
                read_index(c, x + i, y + j, m, in);
                transfer_index(c, in, m, 0);
                if (format == GL_COLOR_INDEX)
                    memcpy(v, in, (unsigned)m * 4);
                else
                    index_rgba(c, in, v, m);
            } else {
                read_argb(c, x + i, y + j, m, px);
                if (plain && (format == GL_RGBA || format == GL_BGRA_EXT || format == GL_RGB || format == GL_BGR_EXT)) {
                    int k = elements(format), rgb = format == GL_RGBA || format == GL_RGB;
                    BYTE *q = o + (i + s->skip_pixels) * k;
                    for (int t = 0; t < m; t++, q += k) {
                        q[rgb ? 0 : 2] = (BYTE)(px[t] >> 16);
                        q[1] = (BYTE)(px[t] >> 8);
                        q[rgb ? 2 : 0] = (BYTE)px[t];
                        if (k == 4)
                            q[3] = (BYTE)(px[t] >> 24);
                    }
                    continue;
                }
                argb_floats(px, m, v);
                transfer_rgba(c, v, m);
            }
            row_put(s, o, i, m, format, type, v);
        }
    }
}

/* ---- drawing */

/* the columns or rows (upward) that element i covers from a on */
static void covers(float a, float zoom, int i, int *from, int *to)
{
    float p = a + zoom * (float)i, q = a + zoom * (float)(i + 1);
    if (p > q) {
        float t = p;
        p = q;
        q = t;
    }
    *from = -ifloor(0.5f - p);
    *to = -ifloor(0.5f - q);
}

static void row_span(struct gl *c, const struct rv *v, int x, int y, int n, const DWORD *colors)
{
    const RECT *k = &c->sw.clip;
    if (y < k->top || y >= k->bottom)
        return;
    int skip = imax(0, k->left - x);
    n = imin(n, k->right - x) - skip;
    if (n > 0)
        draw_colors(c, x + skip, y, n, v, colors + skip);
}

/* one row of a rectangle: v has a value or a colour for each element */
static void draw_row(struct gl *c, GLenum format, const DWORD *v, const float *f, int w, int j)
{
    struct rv r;
    raster_rv(c, &r);
    int y0, y1, x0, x1;
    float zx = c->s.pixel.zoomx, ax = c->s.cur.rpos[0];
    covers(c->s.cur.rpos[1], c->s.pixel.zoomy, j, &y0, &y1);
    for (int y = y0; y < y1; y++) {
        int row = c->d->h - 1 - y;
        if (row < c->sw.clip.top || row >= c->sw.clip.bottom)
            continue;
        if (v && zx == 1) {
            covers(ax, 1, 0, &x0, &x1);
            row_span(c, &r, x0, row, w, v);
            continue;
        }
        for (int i = 0; i < w; i++) {
            covers(ax, zx, i, &x0, &x1);
            if (x1 <= c->sw.clip.left || x0 >= c->sw.clip.right)
                continue;
            if (format == GL_STENCIL_INDEX) {
                DWORD m = c->s.stencil.write & 255;
                for (int x = imax(x0, c->sw.clip.left); x < imin(x1, c->sw.clip.right); x++) {
                    DWORD *z = (DWORD *)(c->d->z + row * c->d->zpitch) + x;
                    *z = (*z & ~m) | ((DWORD)f2i(f[i]) & m);
                }
            } else if (format == GL_DEPTH_COMPONENT) {
                r.z = f[i];
                draw_run(c, x0, row, x1 - x0, &r);
            } else {
                x0 = imax(x0, c->sw.clip.left);
                x1 = imin(x1, c->sw.clip.right);
                for (DWORD t[CHUNK]; x0 < x1; x0 += CHUNK) {
                    int m = imin(CHUNK, x1 - x0);
                    for (int q = 0; q < m; q++)
                        t[q] = v[i];
                    row_span(c, &r, x0, row, m, t);
                }
            }
        }
    }
}

GLF(void, DrawPixels)(GLsizei w, GLsizei h, GLenum format, GLenum type, const GLvoid *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (w < 0 || h < 0)
        FAIL(c, GL_INVALID_VALUE);
    if (!image_check(c, format, type) || !format_fits(c, format, 1) || !c->s.cur.rvalid || instead(c, GL_DRAW_PIXEL_TOKEN) || !w || !h)
        return;
    if (format == GL_STENCIL_INDEX && !need_stencil(c))
        return;
    if (!ready(c) && format != GL_STENCIL_INDEX)
        return;
    DWORD *v = mem_alloc_raw((unsigned)w * 20);
    if (!v)
        FAIL(c, GL_OUT_OF_MEMORY);
    float *f = (float *)(v + w);
    const struct store *s = &c->cl.unpack;
    for (int j = 0; j < h; j++) {
        const BYTE *q = image_row(s, p, w, format, type, j);
        if (format == GL_STENCIL_INDEX || format == GL_DEPTH_COMPONENT) {
            row_get(s, q, 0, w, format, type, f);
            if (format == GL_DEPTH_COMPONENT)
                depth_transfer(c, f, w);
            else
                transfer_index(c, f, w, 1);
            draw_row(c, format, NULL, f, w, j);
            continue;
        }
        if (format == GL_COLOR_INDEX) {
            row_get(s, q, 0, w, format, type, f);
            transfer_index(c, f, w, 0);
            for (int i = 0; i < w; i++) {
                float t[4];
                if (c->d->ci) {
                    v[i] = (DWORD)f2i(f[i]);
                } else {
                    index_rgba(c, &f[i], t, 1);
                    v[i] = floats_argb(t);
                }
            }
        } else if (!transfer_plain(c) || !row_argb(s, q, 0, w, format, type, v)) {
            row_get(s, q, 0, w, format, type, f);
            transfer_rgba(c, f, w);
            for (int i = 0; i < w; i++)
                v[i] = floats_argb(f + i * 4);
        }
        draw_row(c, format, v, NULL, w, j);
    }
    mem_free(v);
    if (c->sw.t.bits == c->d->front.bits)
        flush_front(c, 0);
}

GLF(void, CopyPixels)(GLint x, GLint y, GLsizei w, GLsizei h, GLenum type)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (type != GL_COLOR && type != GL_DEPTH && type != GL_STENCIL)
        FAIL(c, GL_INVALID_ENUM);
    if (w < 0 || h < 0)
        FAIL(c, GL_INVALID_VALUE);
    if (!c->s.cur.rvalid || instead(c, GL_COPY_PIXEL_TOKEN) || !w || !h)
        return;
    if (type == GL_STENCIL && !need_stencil(c))
        return;
    if (type == GL_COLOR)
        read_surface(c);
    if (!ready(c) && type != GL_STENCIL)
        return;
    int area = w * h;                           /* all is read first: the places may overlap */
    DWORD *v = mem_alloc_raw((unsigned)area * 4 + (unsigned)w * 16);
    if (!v)
        FAIL(c, GL_OUT_OF_MEMORY);
    float *f = (float *)(v + area);
    for (int j = 0; j < h; j++) {
        float *t = (float *)(v + j * w);
        if (type != GL_COLOR) {
            read_depth(c->d, x, y + j, w, type == GL_STENCIL, t);
            if (type == GL_DEPTH)
                depth_transfer(c, t, w);
            else
                transfer_index(c, t, w, 1);
        } else if (c->d->ci) {
            read_index(c, x, y + j, w, t);
            transfer_index(c, t, w, 0);
            for (int i = 0; i < w; i++)
                v[j * w + i] = (DWORD)f2i(t[i]);
        } else {
            read_argb(c, x, y + j, w, v + j * w);
            if (!transfer_plain(c)) {
                argb_floats(v + j * w, w, f);
                transfer_rgba(c, f, w);
                for (int i = 0; i < w; i++)
                    v[j * w + i] = floats_argb(f + i * 4);
            }
        }
    }
    GLenum as = type == GL_COLOR ? GL_RGBA : type == GL_DEPTH ? GL_DEPTH_COMPONENT : GL_STENCIL_INDEX;
    for (int j = 0; j < h; j++)
        draw_row(c, as, type == GL_COLOR ? v + j * w : NULL, (float *)(v + j * w), w, j);
    mem_free(v);
}

GLF(void, Bitmap)(GLsizei w, GLsizei h, GLfloat ox, GLfloat oy, GLfloat mx, GLfloat my, const GLubyte *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (w < 0 || h < 0)
        FAIL(c, GL_INVALID_VALUE);
    if (!c->s.cur.rvalid)
        return;
    if (!instead(c, GL_BITMAP_TOKEN) && w && h && p && ready(c)) {
        const struct store *s = &c->cl.unpack;
        struct rv r;
        raster_rv(c, &r);
        int x0 = ifloor(c->s.cur.rpos[0] - ox), y0 = ifloor(c->s.cur.rpos[1] - oy);
        for (int j = 0; j < h; j++) {
            const BYTE *q = image_row(s, p, w, GL_COLOR_INDEX, GL_BITMAP, j);
            int row = c->d->h - 1 - (y0 + j), from = -1;
            if (row < c->sw.clip.top || row >= c->sw.clip.bottom)
                continue;
            for (int i = 0; i <= w; i++) {
                int b = i + s->skip_pixels, set = i < w && (q[b >> 3] >> (s->lsb ? b & 7 : 7 - (b & 7)) & 1);
                if (set && from < 0)
                    from = i;
                if (!set && from >= 0) {
                    draw_run(c, x0 + from, row, i - from, &r);
                    from = -1;
                }
            }
        }
        if (c->sw.t.bits == c->d->front.bits)
            flush_front(c, 0);
    }
    c->s.cur.rpos[0] += mx;
    c->s.cur.rpos[1] += my;
}
