/* W98GL.DLL: the colour, depth, stencil and accumulation buffers of a
 * window or a bitmap, and their way to the screen.
 *
 * Colours are 16 bits a pixel in the screen's own order, 32 on screens of
 * 24 and 32 bits, and an index of 8 bits in colour index mode. A screen of
 * 256 colours gets 16-bit buffers too, cut to red 3, green 3, blue 2 bits
 * when they are shown: the program's palette has those colours.
 *
 * What is drawn to the window itself goes to a copy of it first and from
 * there to the screen, when the program asks for it (glFlush, glFinish)
 * and from time to time after glEnd.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gl.h"
#ifdef __MMX__
#include <mmintrin.h>
#endif

enum { SHOW_EVERY = 50 };                       /* ms */

static struct drawable *all;
extern CRITICAL_SECTION lock;

/* ---- surfaces */

static void surface_free(struct surface *s)
{
    if (s->dc) {
        SelectObject(s->dc, s->old);
        DeleteDC(s->dc);
        DeleteObject(s->bm);
    } else if (s->bits) {
        mem_free(s->bits);
    }
    memset(s, 0, sizeof *s);
}

static int surface_make(struct drawable *d, struct surface *s, int px)
{
    if (s->bits || !d->w || !d->h)
        return s->bits != NULL;
    s->pitch = (d->w * px + 3) & ~3;
    if (px == 1) {
        s->bits = mem_alloc((unsigned)(s->pitch * d->h));
        return s->bits != NULL;
    }
    struct { BITMAPINFOHEADER h; DWORD mask[3]; } b;
    memset(&b, 0, sizeof b);
    b.h.biSize = sizeof b.h;
    b.h.biWidth = d->w;
    b.h.biHeight = -d->h;
    b.h.biPlanes = 1;
    b.h.biBitCount = (WORD)(px * 8);
    if (px == 2) {
        b.h.biCompression = BI_BITFIELDS;
        b.mask[0] = d->is565 ? 0xF800 : 0x7C00;
        b.mask[1] = d->is565 ? 0x7E0 : 0x3E0;
        b.mask[2] = 0x1F;
    }
    void *bits = NULL;
    s->dc = CreateCompatibleDC(NULL);
    s->bm = CreateDIBSection(s->dc, (BITMAPINFO *)&b, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!s->bm) {
        if (s->dc)
            DeleteDC(s->dc);
        s->dc = NULL;
        return 0;
    }
    s->old = SelectObject(s->dc, s->bm);
    s->bits = bits;
    return 1;
}

/* red 3, green 3, blue 2 bits from the lowest up, dithered: each is
 * (value * its factor + 32 * (1 to 31)) >> 10 */
enum { RED3 = 231, GREEN3 = 114, BLUE2 = 99 };

static void to_332(const struct drawable *d, const struct surface *s, const RECT *r)
{
    static const BYTE order[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    WORD add[4][4] __attribute__((aligned(8)));
    for (int i = 0; i < 16; i++)
        add[i >> 2][i & 3] = (WORD)((order[i >> 2][i & 3] * 2 + 1) * 32);
    for (int y = r->top; y < r->bottom; y++) {
        const WORD *p = (const WORD *)(s->bits + y * s->pitch), *k = add[y & 3];
        BYTE *o = d->out8.bits + y * d->out8.pitch;
        int x = r->left & ~3;
#ifdef __MMX__
        const __m64 dd = *(const __m64 *)k, kr = _mm_set1_pi16(RED3), kg = _mm_set1_pi16(GREEN3), kb = _mm_set1_pi16(BLUE2),
                    five = _mm_set1_pi16(31), six = _mm_set1_pi16(63), green = _mm_set1_pi16(0x38), blue = _mm_set1_pi16(0xC0);
        for (; x + 4 <= r->right; x += 4) {
            __m64 v = *(const __m64 *)(p + x);
            __m64 a = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(_mm_srli_pi16(v, 11), kr), dd), 10);
            __m64 g = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(_mm_and_si64(_mm_srli_pi16(v, 5), six), kg), dd), 7);
            __m64 b = _mm_srli_pi16(_mm_add_pi16(_mm_mullo_pi16(_mm_and_si64(v, five), kb), dd), 4);
            v = _mm_or_si64(a, _mm_or_si64(_mm_and_si64(g, green), _mm_and_si64(b, blue)));
            *(int *)(o + x) = _mm_cvtsi64_si32(_mm_packs_pu16(v, v));
        }
#endif
        for (; x < r->right; x++) {
            DWORD v = p[x], t = k[x & 3];
            o[x] = (BYTE)(((v >> 11) * RED3 + t) >> 10 | ((((v >> 5 & 63) * GREEN3 + t) >> 7) & 0x38) | ((((v & 31) * BLUE2 + t) >> 4) & 0xC0));
        }
    }
#ifdef __MMX__
    _mm_empty();
#endif
}

/* a part of a buffer to the window or bitmap */
static void show(struct drawable *d, HDC dc, const struct surface *s, const RECT *r)
{
    if (!s->bits || r->left >= r->right || r->top >= r->bottom)
        return;
    if (d->px != 1 && d->bpp != 8) {
        BitBlt(dc, r->left, r->top, r->right - r->left, r->bottom - r->top, s->dc, r->left, r->top, SRCCOPY);
        return;
    }
    if (d->px != 1) {
        if (!surface_make(d, &d->out8, 1))
            return;
        to_332(d, s, r);
        s = &d->out8;
    }
    struct { BITMAPINFOHEADER h; union { WORD index[256]; RGBQUAD rgb[256]; } u; } b;
    memset(&b.h, 0, sizeof b.h);
    b.h.biSize = sizeof b.h;
    b.h.biWidth = s->pitch;
    b.h.biHeight = -(r->bottom - r->top);
    b.h.biPlanes = 1;
    b.h.biBitCount = 8;
    /* the numbers as they are: to a window through its palette, to a bitmap
     * with the bitmap's own colours */
    UINT use = !d->win && GetDIBColorTable(dc, 0, 256, b.u.rgb) == 256 ? DIB_RGB_COLORS : DIB_PAL_COLORS;
    for (int i = 0; use == DIB_PAL_COLORS && i < 256; i++)
        b.u.index[i] = (WORD)i;
    SetDIBitsToDevice(dc, r->left, r->top, (DWORD)(r->right - r->left), (DWORD)(r->bottom - r->top), r->left, 0, 0,
                      (UINT)(r->bottom - r->top), s->bits + r->top * s->pitch, (BITMAPINFO *)&b, use);
}

/* what is in the window becomes the copy's contents */
static void load_front(struct drawable *d, HDC dc)
{
    if (d->px != 1 && d->front.dc)
        BitBlt(d->front.dc, 0, 0, d->w, d->h, dc, 0, 0, SRCCOPY);
}

/* ---- drawables */

static void free_depth(struct drawable *d)
{
    if (d->z)
        mem_free(d->z);
    if (d->acc)
        mem_free(d->acc);
    d->z = NULL;
    d->acc = NULL;
    d->zbytes = d->zpitch = 0;
}

static void drawable_free(struct drawable *d)
{
    for (struct drawable **p = &all; *p; p = &(*p)->next)
        if (*p == d) {
            *p = d->next;
            break;
        }
    surface_free(&d->back);
    surface_free(&d->front);
    surface_free(&d->out8);
    free_depth(d);
    mem_free(d);
}

struct drawable *drawable_find(HDC dc)
{
    HWND w = WindowFromDC(dc);
    for (struct drawable *d = all; d; d = d->next)
        if (w ? d->win == w : d->mem == dc)
            return d;
    return NULL;
}

/* whether a 16-bit screen or bitmap has six bits of green */
int six_green(HDC dc)
{
    struct { BITMAPINFOHEADER h; DWORD mask[256]; } b;
    memset(&b, 0, sizeof b);
    b.h.biSize = sizeof b.h;
    HBITMAP m = CreateCompatibleBitmap(dc, 1, 1);
    int r = GetDIBits(dc, m, 0, 0, NULL, (BITMAPINFO *)&b, DIB_RGB_COLORS);
    if (r && b.h.biBitCount == 16)              /* the second call gives the masks, and 0 */
        GetDIBits(dc, m, 0, 0, NULL, (BITMAPINFO *)&b, DIB_RGB_COLORS);
    DeleteObject(m);
    return r && b.h.biCompression == BI_BITFIELDS && b.mask[1] == 0x7E0;
}

/* the size the buffers should have */
static void wanted(const struct drawable *d, int *w, int *h)
{
    if (d->win) {
        RECT r = { 0, 0, 0, 0 };
        GetClientRect(d->win, &r);
        *w = r.right;
        *h = r.bottom;
    } else {
        BITMAP b;
        memset(&b, 0, sizeof b);
        GetObjectA(d->membm, sizeof b, &b);
        *w = b.bmWidth;
        *h = b.bmHeight < 0 ? -b.bmHeight : b.bmHeight;
    }
}

struct drawable *drawable_get(HDC dc, int format)
{
    struct format f;
    if (!format_get(format, &f))
        return NULL;
    EnterCriticalSection(&lock);
    for (struct drawable *d = all, *n; d; d = n) {
        n = d->next;
        if (!d->refs && d->win && !IsWindow(d->win))
            drawable_free(d);
    }
    struct drawable *d = drawable_find(dc);
    if (d && d->format != format && !d->refs) {
        drawable_free(d);
        d = NULL;
    }
    if (!d && (d = mem_alloc(sizeof *d))) {
        d->win = WindowFromDC(dc);
        if (!d->win) {
            d->mem = dc;
            d->membm = GetCurrentObject(dc, OBJ_BITMAP);
        }
        d->format = format;
        d->dbl = !f.single;
        d->ci = f.ci;
        d->depth32 = f.depth32;
        d->bpp = f.bpp;
        d->px = f.ci ? 1 : f.bpp == 16 || f.bpp == 8 ? 2 : 4;
        d->is565 = f.bpp == 8 || (f.bpp == 16 && six_green(dc));
        d->next = all;
        all = d;
    }
    if (d)
        d->refs++;
    LeaveCriticalSection(&lock);
    return d;
}

void drawable_put(struct drawable *d)
{
    EnterCriticalSection(&lock);
    if (!--d->refs && (!d->win || !IsWindow(d->win)))
        drawable_free(d);
    LeaveCriticalSection(&lock);
}

void drawable_size(struct gl *c)
{
    struct drawable *d = c->d;
    int w, h;
    wanted(d, &w, &h);
    if (w == d->w && h == d->h && (d->dbl ? &d->back : &d->front)->bits)
        return;
    surface_free(&d->back);
    surface_free(&d->front);
    surface_free(&d->out8);
    free_depth(d);
    memset(&d->dirty, 0, sizeof d->dirty);
    d->w = w;
    d->h = h;
    c->dirty = D_ALL;
    if (surface_make(d, d->dbl ? &d->back : &d->front, d->px)) {
        if (!d->dbl)
            load_front(d, c->dc);
        return;
    }
    d->w = d->h = 0;                            /* no memory: nothing is drawn */
}

static struct surface *front(struct gl *c)
{
    struct drawable *d = c->d;
    if (!d->front.bits && surface_make(d, &d->front, d->px))
        load_front(d, c->dc);
    return &d->front;
}

struct surface *draw_surface(struct gl *c)
{
    switch (c->s.cbuf.draw) {
    case GL_NONE: return NULL;
    case GL_FRONT: case GL_FRONT_LEFT: case GL_LEFT: return front(c);
    default: return c->d->dbl ? &c->d->back : &c->d->front;
    }
}

struct surface *read_surface(struct gl *c)
{
    GLenum r = c->s.pixel.read;
    if (c->d->dbl && r != GL_FRONT && r != GL_FRONT_LEFT && r != GL_LEFT)
        return &c->d->back;
    struct surface *s = front(c);
    flush_front(c, 1);
    load_front(c->d, c->dc);                    /* others may have drawn there */
    return s;
}

void flush_front(struct gl *c, int now)
{
    struct drawable *d = c->d;
    if (d->dirty.left >= d->dirty.right)
        return;
    DWORD t = GetTickCount();
    if (!now && t - d->shown < SHOW_EVERY)
        return;
    show(d, c->dc, &d->front, &d->dirty);
    memset(&d->dirty, 0, sizeof d->dirty);
    d->shown = t;
}

void swap_buffers(struct drawable *d, HDC dc)
{
    RECT r = { 0, 0, d->w, d->h };
    if (!d->dbl)
        return;
    show(d, dc, &d->back, &r);
    if (d->front.bits && d->back.bits)          /* a copy of the window that someone drew to */
        memcpy(d->front.bits, d->back.bits, (unsigned)(d->back.pitch * d->h));
    memset(&d->dirty, 0, sizeof d->dirty);
}

/* ---- depth and stencil */

int need_depth(struct gl *c)
{
    struct drawable *d = c->d;
    if (d->z)
        return 1;
    int bytes = d->depth32 ? 4 : 2, pitch = (d->w * bytes + 3) & ~3;
    d->z = mem_alloc_raw((unsigned)(pitch * d->h));
    if (!d->z) {
        gl_err(c, GL_OUT_OF_MEMORY);
        return 0;
    }
    d->zbytes = bytes;
    d->zpitch = pitch;
    DWORD *p = (DWORD *)d->z, *e = p + (unsigned)(pitch * d->h) / 4;
    while (p < e)
        *p++ = bytes == 4 ? 0xFFFFFF00 : 0xFFFFFFFF;
    return 1;
}

int need_stencil(struct gl *c)
{
    struct drawable *d = c->d;
    if (!need_depth(c))
        return 0;
    if (d->zbytes == 4)
        return 1;
    int pitch = d->w * 4;
    BYTE *z = mem_alloc_raw((unsigned)(pitch * d->h));
    if (!z) {
        gl_err(c, GL_OUT_OF_MEMORY);
        return 0;
    }
    for (int y = 0; y < d->h; y++) {
        const WORD *s = (const WORD *)(d->z + y * d->zpitch);
        DWORD *o = (DWORD *)(z + y * pitch);
        for (int x = 0; x < d->w; x++)
            o[x] = (DWORD)s[x] << 16 | (DWORD)(s[x] >> 8) << 8;
    }
    mem_free(d->z);
    d->z = z;
    d->zbytes = 4;
    d->zpitch = pitch;
    c->dirty |= D_RASTER;
    return 1;
}

/* ---- clearing */

static inline void fill32(void *p, DWORD v, int n)
{
    __asm__ volatile("rep stosl" : "+D"(p), "+c"(n) : "a"(v) : "memory");
}

static void clear_color(struct gl *c)
{
    const struct swctx *w = &c->sw;
    const struct pipe *p = &c->p;
    RECT r = w->clip;
    int n = r.right - r.left;
    const float *k = c->s.cbuf.clear;
    DWORD v = 0xFF000000 | (DWORD)f2i(k[0] * 255) << 16 | (DWORD)f2i(k[1] * 255) << 8 | (DWORD)f2i(k[2] * 255);
    if (c->d->ci)
        v = (DWORD)f2i(clampf(c->s.cbuf.clear_index, 0, 255));
    for (int y = r.top; y < r.bottom; y++) {
        BYTE *o = w->t.bits + y * w->t.pitch + r.left * w->t.bpp;
        if (c->d->px == 4 || c->d->ci || p->pixmask != (c->d->is565 ? 0xFFFFu : 0x7FFFu)) {
            if (c->d->px == 4 && p->pixmask == 0xFFFFFF) {
                fill32(o, v & 0xFFFFFF, n);
                continue;
            }
            if (c->d->ci && p->pixmask == 255) {
                memset(o, (int)v, (unsigned)n);
                continue;
            }
            for (int i = 0; i < n; i++) {
                DWORD m = p->pixmask, a = c->d->ci ? v : pack_pixel(c, v, r.left + i, y);
                if (c->d->px == 1)
                    o[i] = (BYTE)((o[i] & ~m) | (a & m));
                else if (c->d->px == 2)
                    ((WORD *)o)[i] = (WORD)((((WORD *)o)[i] & ~m) | (a & m));
                else
                    ((DWORD *)o)[i] = (((DWORD *)o)[i] & ~m) | (a & m);
            }
            continue;
        }
        fill_one(c, (WORD *)o, v, r.left, y, n);
    }
}

static void clear_depth(struct gl *c, int depth, int stencil)
{
    struct drawable *d = c->d;
    RECT r = c->sw.clip;
    int n = r.right - r.left;
    float k = c->s.depth.clear;
    if (d->zbytes == 2) {
        DWORD v = (DWORD)f2i(k * 65535) * 0x10001;
        if (n == d->w) {
            fill32(d->z + r.top * d->zpitch, v, d->zpitch / 4 * (r.bottom - r.top));
            return;
        }
        for (int y = r.top; y < r.bottom; y++) {
            WORD *o = (WORD *)(d->z + y * d->zpitch) + r.left;
            fill32(o, v, n >> 1);
            if (n & 1)
                o[n - 1] = (WORD)v;
        }
        return;
    }
    DWORD sm = stencil ? c->s.stencil.write & 255 : 0, m = (depth ? 0xFFFFFF00 : 0) | sm;
    DWORD v = ((k >= 1 ? 0xFFFFFF00 : (DWORD)f2i(k * 1073741760.0f) << 2) & 0xFFFFFF00) | ((DWORD)c->s.stencil.clear & 255);
    for (int y = r.top; y < r.bottom; y++) {
        DWORD *o = (DWORD *)(d->z + y * d->zpitch) + r.left;
        if (m == 0xFFFFFFFF) {
            fill32(o, v, n);
            continue;
        }
        for (int i = 0; i < n; i++)
            o[i] = (o[i] & ~m) | (v & m);
    }
}

static short *accumulation(struct gl *c)
{
    struct drawable *d = c->d;
    if (!d->acc && !(d->acc = mem_alloc((unsigned)(d->w * d->h) * 8)))
        gl_err(c, GL_OUT_OF_MEMORY);
    return d->acc;
}

static short to_acc(float f) { return (short)f2i(clampf(f, -1, 1) * 32767); }

GLF(void, Clear)(GLbitfield m)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (m & ~(DWORD)(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_ACCUM_BUFFER_BIT))
        FAIL(c, GL_INVALID_VALUE);
    if (c->rmode != GL_RENDER)
        return;
    drawable_size(c);
    int depth = (m & GL_DEPTH_BUFFER_BIT) && c->s.depth.write;
    int stencil = m & GL_STENCIL_BUFFER_BIT && (c->s.stencil.write & 255);
    if (stencil && !(c->d->z && c->d->zbytes == 4)) {
        /* a buffer nobody uses yet is all 0 */
        if (c->s.stencil.clear & 255)
            need_stencil(c);
        else
            stencil = 0;
    }
    if (depth && !c->d->z && (!c->d->w || !need_depth(c)))
        depth = 0;
    raster_derive(c);
    const RECT *r = &c->sw.clip;
    if (!c->d->w || r->left >= r->right || r->top >= r->bottom)
        return;
    if (m & GL_COLOR_BUFFER_BIT && c->p.color) {
        clear_color(c);
        if (c->sw.t.bits == c->d->front.bits)
            touched(c, r->left, r->top, r->right, r->bottom);
    }
    if (depth || stencil)
        clear_depth(c, depth, stencil);
    if (m & GL_ACCUM_BUFFER_BIT && !c->d->ci && accumulation(c)) {
        short v[4];
        for (int i = 0; i < 4; i++)
            v[i] = to_acc(c->s.acc_clear[i]);
        for (int y = r->top; y < r->bottom; y++)
            for (int x = r->left; x < r->right; x++)
                memcpy(c->d->acc + (y * c->d->w + x) * 4, v, 8);
    }
}

GLF(void, Accum)(GLenum op, GLfloat f)
{
    struct gl *c = cur();
    OUTSIDE(c);
    if (op < GL_ACCUM || op > GL_ADD)
        FAIL(c, GL_INVALID_ENUM);
    if (c->d->ci)
        FAIL(c, GL_INVALID_OPERATION);
    raster_derive(c);
    RECT r = c->sw.clip;
    if (!c->d->w || c->rmode != GL_RENDER || r.left >= r.right || !accumulation(c))
        return;
    DWORD px[CHUNK];
    for (int y = r.top; y < r.bottom; y++)
        for (int x = r.left, m; x < r.right; x += m) {
            m = imin(r.right - x, CHUNK);
            short *a = c->d->acc + (y * c->d->w + x) * 4;
            if (op == GL_ACCUM || op == GL_LOAD) {
                read_argb(c, x, c->d->h - 1 - y, m, px);
                float k = f * 32767 / 255;
                for (int i = 0; i < m * 4; i++) {
                    static const BYTE sh[4] = { 16, 8, 0, 24 };
                    float v = (float)(int)(px[i >> 2] >> sh[i & 3] & 255) * k + (op == GL_ACCUM ? (float)a[i] : 0);
                    a[i] = (short)f2i(clampf(v, -32767, 32767));
                }
            } else if (op == GL_RETURN) {
                float k = f * 255 / 32767;
                for (int i = 0; i < m; i++) {
                    DWORD v[4];
                    for (int j = 0; j < 4; j++)
                        v[j] = (DWORD)f2i(clampf((float)a[i * 4 + j] * k, 0, 255));
                    px[i] = v[3] << 24 | v[0] << 16 | v[1] << 8 | v[2];
                }
                copy_argb(c, x, y, m, px);
            } else {
                for (int i = 0; i < m * 4; i++)
                    a[i] = (short)f2i(clampf(op == GL_MULT ? (float)a[i] * f : (float)a[i] + f * 32767, -32767, 32767));
            }
        }
}

GLF(void, Flush)(void)
{
    struct gl *c = cur();
    OUTSIDE(c);
    flush_front(c, 1);
}
GLF(void, Finish)(void) { s_Flush(); }
