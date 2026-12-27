/* W98GL.DLL: pixels in the program's memory: formats, types, the pixel
 * store, and what glPixelTransfer and glPixelMap do to them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"

const struct store tight = { 0, 0, 0, 0, 0, 1 };

int elements(GLenum f)
{
    switch (f) {
    case GL_COLOR_INDEX: case GL_STENCIL_INDEX: case GL_DEPTH_COMPONENT: case GL_RED: case GL_GREEN: case GL_BLUE: case GL_ALPHA:
    case GL_LUMINANCE: return 1;
    case GL_LUMINANCE_ALPHA: return 2;
    case GL_RGB: case GL_BGR_EXT: return 3;
    case GL_RGBA: case GL_BGRA_EXT: return 4;
    }
    return 0;
}

int type_size(GLenum t)                         /* bytes; a bitmap: 0, unknown: -1 */
{
    switch (t) {
    case GL_BITMAP: return 0;
    case GL_BYTE: case GL_UNSIGNED_BYTE: return 1;
    case GL_SHORT: case GL_UNSIGNED_SHORT: return 2;
    case GL_INT: case GL_UNSIGNED_INT: case GL_FLOAT: return 4;
    }
    return -1;
}

int image_check(struct gl *c, GLenum format, GLenum type)
{
    int n = elements(format);
    if (!n || type_size(type) < 0 || (type == GL_BITMAP && format != GL_COLOR_INDEX && format != GL_STENCIL_INDEX)) {
        gl_err(c, GL_INVALID_ENUM);
        return 0;
    }
    return n;
}

/* from one row to the next */
static int stride(const struct store *s, int w, GLenum format, GLenum type)
{
    int k = type_size(type), n = s->row > 0 ? s->row : w;
    n = k ? n * k * elements(format) : (n + 7) >> 3;
    return (n + s->align - 1) & -s->align;      /* an element larger than the alignment divides n already */
}

int image_bytes(int w, int h, GLenum format, GLenum type, const struct store *s)
{
    return stride(s, w, format, type) * h;
}

const BYTE *image_row(const struct store *s, const void *p, int w, GLenum format, GLenum type, int y)
{
    return (const BYTE *)p + stride(s, w, format, type) * (s->skip_rows + y);
}

static inline WORD swap2(WORD v) { return (WORD)(v >> 8 | v << 8); }
static inline DWORD swap4(DWORD v) { return __builtin_bswap32(v); }

/* n numbers; with norm integers become 0..1 or -1..1 */
static void numbers_get(const struct store *s, const BYTE *p, int n, GLenum type, int norm, float *o)
{
    const WORD *w = (const WORD *)p;
    const DWORD *d = (const DWORD *)p;
    for (int i = 0; i < n; i++) {
        float v = 0;
        WORD x = 0;
        union { DWORD u; float f; } y = { 0 };
        if (type == GL_SHORT || type == GL_UNSIGNED_SHORT)
            x = s->swap ? swap2(w[i]) : w[i];
        else if (type == GL_INT || type == GL_UNSIGNED_INT || type == GL_FLOAT)
            y.u = s->swap ? swap4(d[i]) : d[i];
        switch (type) {
        case GL_UNSIGNED_BYTE: v = (float)p[i]; if (norm) v *= 1 / 255.0f; break;
        case GL_BYTE: v = (float)(signed char)p[i]; if (norm) v = (2 * v + 1) * (1 / 255.0f); break;
        case GL_UNSIGNED_SHORT: v = (float)x; if (norm) v *= 1 / 65535.0f; break;
        case GL_SHORT: v = (float)(short)x; if (norm) v = (2 * v + 1) * (1 / 65535.0f); break;
        case GL_UNSIGNED_INT: v = (float)y.u; if (norm) v *= 1 / 4294967295.0f; break;
        case GL_INT: v = (float)(int)y.u; if (norm) v = (2 * v + 1) * (1 / 4294967295.0f); break;
        default: v = y.f; break;
        }
        o[i] = v;
    }
}

static void numbers_put(const struct store *s, BYTE *p, int n, GLenum type, int norm, const float *in)
{
    for (int i = 0; i < n; i++) {
        float v = in[i];
        if (type == GL_FLOAT) {
            union { float f; DWORD u; } y = { v };
            ((DWORD *)p)[i] = s->swap ? swap4(y.u) : y.u;
            continue;
        }
        DWORD r;
        if (norm) {
            v = clamp01(v);
            switch (type) {
            case GL_UNSIGNED_BYTE: r = (DWORD)f2i(v * 255); break;
            case GL_BYTE: r = (DWORD)f2i(v * 127); break;
            case GL_UNSIGNED_SHORT: r = (DWORD)f2i(v * 65535); break;
            case GL_SHORT: r = (DWORD)f2i(v * 32767); break;
            case GL_INT: r = v >= 1 ? 0x7FFFFFFF : (DWORD)f2i(v * 2147483520.0f); break;
            default: r = v >= 1 ? 0xFFFFFFFF : (DWORD)f2i(v * 2147483520.0f) << 1; break;
            }
        } else {
            r = (DWORD)f2i(clampf(v, -2147483520.0f, 2147483520.0f));
        }
        switch (type_size(type)) {
        case 1: p[i] = (BYTE)r; break;
        case 2: ((WORD *)p)[i] = s->swap ? swap2((WORD)r) : (WORD)r; break;
        default: ((DWORD *)p)[i] = s->swap ? swap4(r) : r; break;
        }
    }
}

void row_get(const struct store *s, const BYTE *p, int skip, int n, GLenum format, GLenum type, float *o)
{
    skip += s->skip_pixels;
    if (type == GL_BITMAP) {
        for (int i = 0; i < n; i++) {
            int b = skip + i;
            o[i] = (float)(p[b >> 3] >> (s->lsb ? b & 7 : 7 - (b & 7)) & 1);
        }
        return;
    }
    int k = elements(format), index = format == GL_COLOR_INDEX || format == GL_STENCIL_INDEX, bytes = k * type_size(type);
    p += skip * bytes;
    if (k == 1 && (index || format == GL_DEPTH_COMPONENT)) {
        numbers_get(s, p, n, type, !index, o);
        return;
    }
    float v[CHUNK * 4];
    for (int m; n > 0; n -= m, p += m * bytes) {
        m = imin(n, CHUNK);
        numbers_get(s, p, m * k, type, 1, v);
        const float *q = v;
        for (int i = 0; i < m; i++, q += k, o += 4) {
            switch (format) {
            case GL_RED: set4(o, q[0], 0, 0, 1); break;
            case GL_GREEN: set4(o, 0, q[0], 0, 1); break;
            case GL_BLUE: set4(o, 0, 0, q[0], 1); break;
            case GL_ALPHA: set4(o, 0, 0, 0, q[0]); break;
            case GL_LUMINANCE: set4(o, q[0], q[0], q[0], 1); break;
            case GL_LUMINANCE_ALPHA: set4(o, q[0], q[0], q[0], q[1]); break;
            case GL_RGB: set4(o, q[0], q[1], q[2], 1); break;
            case GL_BGR_EXT: set4(o, q[2], q[1], q[0], 1); break;
            case GL_BGRA_EXT: set4(o, q[2], q[1], q[0], q[3]); break;
            default: copy4(o, q); break;
            }
        }
    }
}

void row_put(const struct store *s, BYTE *p, int skip, int n, GLenum format, GLenum type, const float *in)
{
    skip += s->skip_pixels;
    if (type == GL_BITMAP) {
        for (int i = 0; i < n; i++) {
            int b = skip + i, m = 1 << (s->lsb ? b & 7 : 7 - (b & 7));
            p[b >> 3] = (BYTE)(f2i(in[i]) & 1 ? p[b >> 3] | m : p[b >> 3] & ~m);
        }
        return;
    }
    int k = elements(format), index = format == GL_COLOR_INDEX || format == GL_STENCIL_INDEX, bytes = k * type_size(type);
    p += skip * bytes;
    if (k == 1 && (index || format == GL_DEPTH_COMPONENT)) {
        numbers_put(s, p, n, type, !index, in);
        return;
    }
    float v[CHUNK * 4];
    for (int m; n > 0; n -= m, p += m * bytes) {
        m = imin(n, CHUNK);
        float *q = v;
        for (int i = 0; i < m; i++, q += k, in += 4)
            switch (format) {
            case GL_RED: q[0] = in[0]; break;
            case GL_GREEN: q[0] = in[1]; break;
            case GL_BLUE: q[0] = in[2]; break;
            case GL_ALPHA: q[0] = in[3]; break;
            case GL_LUMINANCE: q[0] = in[0] + in[1] + in[2]; break;
            case GL_LUMINANCE_ALPHA: q[0] = in[0] + in[1] + in[2]; q[1] = in[3]; break;
            case GL_RGB: q[0] = in[0]; q[1] = in[1]; q[2] = in[2]; break;
            case GL_BGR_EXT: q[0] = in[2]; q[1] = in[1]; q[2] = in[0]; break;
            case GL_BGRA_EXT: q[0] = in[2]; q[1] = in[1]; q[2] = in[0]; q[3] = in[3]; break;
            default: copy4(q, in); break;
            }
        numbers_put(s, p, m * k, type, 1, v);
    }
}

int row_argb(const struct store *s, const BYTE *p, int skip, int n, GLenum format, GLenum type, DWORD *o)
{
    if (type != GL_UNSIGNED_BYTE || format == GL_COLOR_INDEX)
        return 0;
    p += (skip + s->skip_pixels) * elements(format);
    DWORD *e = o + n;
    switch (format) {
    case GL_RGBA:
        for (const DWORD *q = (const DWORD *)p; o != e; q++) {
            DWORD v = *q;
            *o++ = (v & 0xFF00FF00) | (v & 255) << 16 | (v >> 16 & 255);
        }
        return 1;
    case GL_BGRA_EXT: memcpy(o, p, (unsigned)n * 4); return 1;
    case GL_RGB:
        for (; o != e; p += 3)
            *o++ = 0xFF000000 | (DWORD)p[0] << 16 | (DWORD)p[1] << 8 | p[2];
        return 1;
    case GL_BGR_EXT:
        for (; o != e; p += 3)
            *o++ = 0xFF000000 | (DWORD)p[2] << 16 | (DWORD)p[1] << 8 | p[0];
        return 1;
    case GL_LUMINANCE:
        for (; o != e; p++)
            *o++ = 0xFF000000 | *p * 0x10101u;
        return 1;
    case GL_LUMINANCE_ALPHA:
        for (; o != e; p += 2)
            *o++ = (DWORD)p[1] << 24 | *p * 0x10101u;
        return 1;
    case GL_ALPHA:
        for (; o != e; p++)
            *o++ = (DWORD)*p << 24;
        return 1;
    }
    return 0;
}

/* ---- transfer */

int transfer_plain(const struct gl *c)
{
    for (int i = 0; i < 4; i++)
        if (c->s.pixel.scale[i] != 1 || c->s.pixel.bias[i] != 0)
            return 0;
    return !c->s.pixel.map_color;
}

/* c->maps by the names' order: I_TO_I, S_TO_S, I_TO_R G B A, R_TO_R G B A */
enum { M_II, M_SS, M_IR, M_RR = M_IR + 4 };

void transfer_rgba(const struct gl *c, float *v, int n)
{
    if (transfer_plain(c))
        return;
    for (int i = 0; i < n * 4; i++) {
        int k = i & 3;
        v[i] = v[i] * c->s.pixel.scale[k] + c->s.pixel.bias[k];
        if (c->s.pixel.map_color) {
            const struct pxmap *m = &c->maps[M_RR + k];
            v[i] = m->v[f2i(clamp01(v[i]) * (float)(m->n - 1))];
        }
    }
}

void transfer_index(const struct gl *c, float *v, int n, int stencil)
{
    int sh = c->s.pixel.shift, off = c->s.pixel.offset, map = stencil ? c->s.pixel.map_stencil : c->s.pixel.map_color;
    if (!sh && !off && !map)
        return;
    const struct pxmap *m = &c->maps[stencil ? M_SS : M_II];
    for (int i = 0; i < n; i++) {
        int k = f2i(v[i]);
        k = (sh >= 0 ? k << imin(sh, 31) : k >> imin(-sh, 31)) + off;
        v[i] = map ? m->v[k & (m->n - 1)] : (float)k;
    }
}

void index_rgba(const struct gl *c, const float *in, float *o, int n)
{
    for (int i = 0; i < n; i++, o += 4)
        for (int k = 0; k < 4; k++) {
            const struct pxmap *m = &c->maps[M_IR + k];
            o[k] = m->v[f2i(in[i]) & (m->n - 1)];
        }
}

/* ---- the calls */

static int *store_field(struct gl *c, GLenum p)
{
    struct store *s = p >= GL_PACK_SWAP_BYTES ? &c->cl.pack : &c->cl.unpack;
    switch (p >= GL_PACK_SWAP_BYTES ? p - GL_PACK_SWAP_BYTES + GL_UNPACK_SWAP_BYTES : p) {
    case GL_UNPACK_SWAP_BYTES: return &s->swap;
    case GL_UNPACK_LSB_FIRST: return &s->lsb;
    case GL_UNPACK_ROW_LENGTH: return &s->row;
    case GL_UNPACK_SKIP_ROWS: return &s->skip_rows;
    case GL_UNPACK_SKIP_PIXELS: return &s->skip_pixels;
    case GL_UNPACK_ALIGNMENT: return &s->align;
    }
    return NULL;
}

GLF(void, PixelStorei)(GLenum p, GLint v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    int *f = store_field(c, p);
    if (!f)
        FAIL(c, GL_INVALID_ENUM);
    if (v < 0 || ((p == GL_PACK_ALIGNMENT || p == GL_UNPACK_ALIGNMENT) && v != 1 && v != 2 && v != 4 && v != 8))
        FAIL(c, GL_INVALID_VALUE);
    if (p == GL_PACK_SWAP_BYTES || p == GL_UNPACK_SWAP_BYTES || p == GL_PACK_LSB_FIRST || p == GL_UNPACK_LSB_FIRST)
        v = !!v;
    *f = v;
}
GLF(void, PixelStoref)(GLenum p, GLfloat v) { s_PixelStorei(p, f2i(v)); }

GLF(void, PixelTransferf)(GLenum p, GLfloat v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    switch (p) {
    case GL_MAP_COLOR: c->s.pixel.map_color = v != 0; break;
    case GL_MAP_STENCIL: c->s.pixel.map_stencil = v != 0; break;
    case GL_INDEX_SHIFT: c->s.pixel.shift = f2i(v); break;
    case GL_INDEX_OFFSET: c->s.pixel.offset = f2i(v); break;
    case GL_RED_SCALE: c->s.pixel.scale[0] = v; break;
    case GL_RED_BIAS: c->s.pixel.bias[0] = v; break;
    case GL_GREEN_SCALE: c->s.pixel.scale[1] = v; break;
    case GL_GREEN_BIAS: c->s.pixel.bias[1] = v; break;
    case GL_BLUE_SCALE: c->s.pixel.scale[2] = v; break;
    case GL_BLUE_BIAS: c->s.pixel.bias[2] = v; break;
    case GL_ALPHA_SCALE: c->s.pixel.scale[3] = v; break;
    case GL_ALPHA_BIAS: c->s.pixel.bias[3] = v; break;
    case GL_DEPTH_SCALE: c->s.pixel.dscale = v; break;
    case GL_DEPTH_BIAS: c->s.pixel.dbias = v; break;
    default: FAIL(c, GL_INVALID_ENUM);
    }
}
GLF(void, PixelTransferi)(GLenum p, GLint v) { s_PixelTransferf(p, (float)v); }

GLF(void, PixelMapfv)(GLenum map, GLsizei n, const GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (map < GL_PIXEL_MAP_I_TO_I || map > GL_PIXEL_MAP_A_TO_A)
        FAIL(c, GL_INVALID_ENUM);
    int k = (int)(map - GL_PIXEL_MAP_I_TO_I);
    if (n < 1 || n > 256 || (k < M_RR && n & (n - 1)))
        FAIL(c, GL_INVALID_VALUE);
    struct pxmap *m = &c->maps[k];
    m->n = n;
    for (int i = 0; i < n; i++)
        m->v[i] = k < M_IR ? v[i] : clamp01(v[i]);
}
#define PIXELMAP(T, t, scale)                                                                             \
    GLF(void, PixelMap##t##v)(GLenum map, GLsizei n, const T *v)                                          \
    {                                                                                                     \
        float f[256];                                                                                     \
        int index = map <= GL_PIXEL_MAP_S_TO_S;                                                           \
        for (int i = 0; i < n && i < 256; i++)                                                            \
            f[i] = (float)v[i] * (index ? 1 : 1 / scale);                                                 \
        s_PixelMapfv(map, n, f);                                                                          \
    }                                                                                                     \
    GLF(void, GetPixelMap##t##v)(GLenum map, T *v)                                                        \
    {                                                                                                     \
        struct gl *c = cur();                                                                             \
        OUTSIDE(c);                                                                                       \
        if (map < GL_PIXEL_MAP_I_TO_I || map > GL_PIXEL_MAP_A_TO_A)                                       \
            FAIL(c, GL_INVALID_ENUM);                                                                     \
        const struct pxmap *m = &c->maps[map - GL_PIXEL_MAP_I_TO_I];                                      \
        for (int i = 0; i < m->n; i++)                                                                    \
            numbers_put(&tight, (BYTE *)&v[i], 1, sizeof(T) == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT, map > GL_PIXEL_MAP_S_TO_S, &m->v[i]); \
    }
PIXELMAP(GLuint, ui, 4294967295.0f)
PIXELMAP(GLushort, us, 65535.0f)
GLF(void, GetPixelMapfv)(GLenum map, GLfloat *v)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (map < GL_PIXEL_MAP_I_TO_I || map > GL_PIXEL_MAP_A_TO_A)
        FAIL(c, GL_INVALID_ENUM);
    const struct pxmap *m = &c->maps[map - GL_PIXEL_MAP_I_TO_I];
    memcpy(v, m->v, (unsigned)m->n * sizeof *v);
}

GLF(void, PolygonStipple)(const GLubyte *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    float v[32];
    for (int y = 0; y < 32; y++) {
        row_get(&c->cl.unpack, image_row(&c->cl.unpack, p, 32, GL_COLOR_INDEX, GL_BITMAP, y), 0, 32, GL_COLOR_INDEX, GL_BITMAP, v);
        DWORD r = 0;
        for (int x = 0; x < 32; x++)
            r = r << 1 | (v[x] != 0);
        c->s.stipple[y] = r;
    }
}
GLF(void, GetPolygonStipple)(GLubyte *p)
{
    struct gl *c = cur();
    OUTSIDE(c);
    float v[32];
    for (int y = 0; y < 32; y++) {
        for (int x = 0; x < 32; x++)
            v[x] = (float)(c->s.stipple[y] >> (31 - x) & 1);
        row_put(&c->cl.pack, (BYTE *)image_row(&c->cl.pack, p, 32, GL_COLOR_INDEX, GL_BITMAP, y), 0, 32, GL_COLOR_INDEX, GL_BITMAP, v);
    }
}
