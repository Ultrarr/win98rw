/* GDI32.DLL for win98rw: pixels, lines, shapes, text and BitBlt.
 * Everything is clipped to the DC's effective region (struct dc.eff) in
 * surface coordinates; logical coordinates only get an offset (MM_TEXT).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

/* --------------------------------------------------------------- pixels */

static u32 nearest(const RGBQUAD *p, int n, COLORREF c)
{
    u32 best = 0, bd = ~0u;
    for (int i = 0; i < n; i++) {
        int dr = GetRValue(c) - p[i].rgbRed, dg = GetGValue(c) - p[i].rgbGreen, db = GetBValue(c) - p[i].rgbBlue;
        u32 d = (u32)(dr * dr + dg * dg + db * db);
        if (d < bd) { bd = d; best = (u32)i; if (!d) break; }
    }
    return best;
}

u32 px_color(struct surf *s, COLORREF c)
{
    switch (s->bpp) {
    case 1: case 4: case 8:
        if (s->pal_is_screen)
            return (u32)screen_index(c);
        if (c & 0x01000000)
            return (c & 0xFF) % (u32)(s->npal ? s->npal : 1);
        return nearest(s->pal, s->npal, c);
    case 16:
        if (s->gmask == 0x7E0)
            return (u32)(GetRValue(c) >> 3) << 11 | (u32)(GetGValue(c) >> 2) << 5 | (u32)(GetBValue(c) >> 3);
        return (u32)(GetRValue(c) >> 3) << 10 | (u32)(GetGValue(c) >> 3) << 5 | (u32)(GetBValue(c) >> 3);
    default:
        return (u32)GetRValue(c) << 16 | (u32)GetGValue(c) << 8 | GetBValue(c);
    }
}

COLORREF px_rgb(struct surf *s, u32 v)
{
    switch (s->bpp) {
    case 1: case 4: case 8: {
        const RGBQUAD *p = s->pal_is_screen ? screen_pal : s->pal;
        if (!s->pal_is_screen && v >= (u32)s->npal)
            return 0;
        return RGB(p[v].rgbRed, p[v].rgbGreen, p[v].rgbBlue);
    }
    case 16:
        if (s->gmask == 0x7E0)
            return RGB((v >> 11 & 31) * 255 / 31, (v >> 5 & 63) * 255 / 63, (v & 31) * 255 / 31);
        return RGB((v >> 10 & 31) * 255 / 31, (v >> 5 & 31) * 255 / 31, (v & 31) * 255 / 31);
    default:
        return RGB(v >> 16 & 255, v >> 8 & 255, v & 255);
    }
}

/* At 16 bpp the Windows 98 pixel APIs use the next step for each
 * nonzero channel, clamped at white. SetPixel rounds to a step before
 * subtracting one. Bitmap transfers have a different conversion. */
static u32 point_pixel(struct surf *s, COLORREF c)
{
    if (s->bpp == 16) {
        int r = GetRValue(c) - 4;
        int g = GetGValue(c) - (s->gmask == 0x7E0 ? 2 : 4);
        int b = GetBValue(c) - 4;
        c = RGB(r > 0 ? r : 0, g > 0 ? g : 0, b > 0 ? b : 0);
    }
    return px_color(s, c);
}

static unsigned point_channel(unsigned v, unsigned shift)
{
    unsigned c = v ? (v + 1) << shift : 0;
    return c < 256 ? c : 255;
}

static COLORREF point_rgb(struct surf *s, u32 v)
{
    if (s->bpp != 16)
        return px_rgb(s, v);
    int rgb565 = s->gmask == 0x7E0;
    return RGB(point_channel(v >> (rgb565 ? 11 : 10) & 31, 3),
               point_channel(v >> 5 & (rgb565 ? 63 : 31), rgb565 ? 2 : 3),
               point_channel(v & 31, 3));
}

/* BitBlt into a true-colour bitmap repeats the low bit of each
 * source channel in the vacated positions. */
static unsigned blt_channel(unsigned v, unsigned shift)
{
    return (v << shift) | ((v & 1) ? (1u << shift) - 1 : 0);
}

static u32 blt_rgb16(struct surf *s, u32 v)
{
    int rgb565 = s->gmask == 0x7E0;
    return blt_channel(v >> (rgb565 ? 11 : 10) & 31, 3) << 16 |
           blt_channel(v >> 5 & (rgb565 ? 63 : 31), rgb565 ? 2 : 3) << 8 |
           blt_channel(v & 31, 3);
}

static inline u8 *row(struct surf *s, int y) { return s->bits + y * s->pitch; }

u32 px_get(struct surf *s, int x, int y)
{
    u8 *p = row(s, y);
    switch (s->bpp) {
    case 1: return p[x >> 3] >> (7 - (x & 7)) & 1;
    case 4: return x & 1 ? p[x >> 1] & 15 : p[x >> 1] >> 4;
    case 8: return p[x];
    case 16: return ((u16 *)p)[x];
    case 24: return (u32)p[x * 3] | (u32)p[x * 3 + 1] << 8 | (u32)p[x * 3 + 2] << 16;
    default: return ((u32 *)p)[x] & 0xFFFFFF;
    }
}

void px_put(struct surf *s, int x, int y, u32 v)
{
    u8 *p = row(s, y);
    switch (s->bpp) {
    case 1: if (v & 1) p[x >> 3] |= (u8)(0x80 >> (x & 7)); else p[x >> 3] &= (u8)~(0x80 >> (x & 7)); break;
    case 4: if (x & 1) p[x >> 1] = (u8)((p[x >> 1] & 0xF0) | (v & 15)); else p[x >> 1] = (u8)((p[x >> 1] & 15) | (v & 15) << 4); break;
    case 8: p[x] = (u8)v; break;
    case 16: ((u16 *)p)[x] = (u16)v; break;
    case 24: p[x * 3] = (u8)v; p[x * 3 + 1] = (u8)(v >> 8); p[x * 3 + 2] = (u8)(v >> 16); break;
    default: ((u32 *)p)[x] = v; break;
    }
}

static u32 bpp_mask(int bpp) { return bpp >= 32 ? 0xFFFFFF : bpp == 24 ? 0xFFFFFF : (1u << bpp) - 1; }

/* binary raster operation: code-1 is the truth table, bit (P << 1 | D) */
static inline u32 rop2_apply(int code, u32 p, u32 d)
{
    u32 t = (u32)(code - 1) & 15, r = 0;
    if (t & 1) r |= ~p & ~d;
    if (t & 2) r |= ~p & d;
    if (t & 4) r |= p & ~d;
    if (t & 8) r |= p & d;
    return r;
}

/* ternary raster operation: bit (P << 2 | S << 1 | D) of the code */
static inline u32 rop3_apply(u32 code, u32 p, u32 s, u32 d)
{
    u32 r = 0;
    for (int i = 0; i < 8; i++)
        if (code & (1u << i))
            r |= (i & 4 ? p : ~p) & (i & 2 ? s : ~s) & (i & 1 ? d : ~d);
    return r;
}

static void begin(struct dc *d)
{
    if (d->s->is_screen) {
        cursor_hide();
        drv_sync();
    }
}

/* A solid w x h block of an 8-bit surface. Columns one or two pixels
 * wide (the sides of frames and 3D edges) are a store per row; wider rows
 * are REP STOSD, started at a dword boundary when the row is long, with
 * the last 1-3 bytes covered by one overlapping dword store. */
static void fill8(u8 *p, int pitch, int w, int h, u32 v)
{
    u32 v4 = (u8)v * 0x01010101u;
    if (w <= 0 || h <= 0)
        return;
    if (w == 1) {
        do { *p = (u8)v4; p += pitch; } while (--h);
        return;
    }
    if (w < 4) {
        do { *(u16 *)p = (u16)v4; p[w - 1] = (u8)v4; p += pitch; } while (--h);
        return;
    }
    if (w < 12) {
        do {
            *(u32 *)p = v4;
            if (w > 8)
                *(u32 *)(p + 4) = v4;
            *(u32 *)(p + w - 4) = v4;
            p += pitch;
        } while (--h);
        return;
    }
    do {
        u8 *q = p;
        unsigned n = (unsigned)w, a, c;
        if (w >= 32 && ((u32)p & 3)) {
            *(u32 *)p = v4;
            q = (u8 *)(((u32)p + 3) & ~3u);
            n -= (unsigned)(q - p);
        }
        __asm__ volatile("rep stosl" : "=&D"(a), "=&c"(c) : "0"(q), "1"(n >> 2), "a"(v4) : "memory");
        if (n & 3)
            *(u32 *)(p + w - 4) = v4;
        p += pitch;
    } while (--h);
}

/* A solid w x h block at (x, y) of a 16, 24 or 32-bit surface: REP STOSD
 * of pixel pairs (16 bpp) or pixels (32 bpp); 24 bpp byte by byte. */
static void fill_wide(struct surf *s, int x, int y, int w, int h, u32 v)
{
    if (w <= 0 || h <= 0)
        return;
    u8 *p = row(s, y);
    unsigned a, c;
    if (s->bpp == 16) {
        u32 v2 = (v & 0xFFFF) * 0x10001u;
        do {
            u16 *q = (u16 *)p + x;
            int n = w;
            if ((u32)q & 2) { *q++ = (u16)v; n--; }
            __asm__ volatile("rep stosl" : "=&D"(a), "=&c"(c) : "0"(q), "1"(n >> 1), "a"(v2) : "memory");
            if (n & 1) q[n - 1] = (u16)v;
            p += s->pitch;
        } while (--h);
    } else if (s->bpp == 32) {
        do {
            __asm__ volatile("rep stosl" : "=&D"(a), "=&c"(c) : "0"((u32 *)p + x), "1"(w), "a"(v) : "memory");
            p += s->pitch;
        } while (--h);
    } else {
        do {
            u8 *q = p + x * 3;
            for (int i = 0; i < w; i++, q += 3) {
                q[0] = (u8)v; q[1] = (u8)(v >> 8); q[2] = (u8)(v >> 16);
            }
            p += s->pitch;
        } while (--h);
    }
}

void fill_rect(struct dc *d, const RECT *rc, u32 v, int rop2)
{
    struct surf *s = d->s;
    int copy8 = rop2 == R2_COPYPEN && s->bpp == 8;
    int hw = (drv_on && s->is_screen && copy8) || (accel_on && s->is_screen && rop2 == R2_COPYPEN);
    if (rop2 == R2_NOP)
        return;
    if (hw)
        cursor_hide();              /* the CPU waits for the blitter only when it draws */
    else
        begin(d);
    u32 m = bpp_mask(s->bpp);
    for (int i = 0; i < d->eff.n; i++) {
        RECT x;
        if (!rc_and(&x, &d->eff.r[i], rc))
            continue;
        if (hw && (x.bottom - x.top >= 4 || (x.right - x.left) * (x.bottom - x.top) >= 64)) {
            if (drv_on) {
                drv_fill(&x, v);
                continue;
            }
            if (accel_fill(&x, v))
                continue;
        }
        if (hw)
            drv_sync();
        if (copy8) {
            fill8(row(s, x.top) + x.left, s->pitch, x.right - x.left, x.bottom - x.top, v);
            continue;
        }
        if (rop2 == R2_COPYPEN && s->bpp >= 16) {
            fill_wide(s, x.left, x.top, x.right - x.left, x.bottom - x.top, v);
            continue;
        }
        for (int y = x.top; y < x.bottom; y++)
            for (int xx = x.left; xx < x.right; xx++)
                px_put(s, xx, y, rop2 == R2_COPYPEN ? v : rop2_apply(rop2, v, px_get(s, xx, y)) & m);
    }
}

static void plot(struct dc *d, int x, int y, u32 v)
{
    if (rl_hit(&d->eff, x, y)) {
        struct surf *s = d->s;
        px_put(s, x, y, d->rop2 == R2_COPYPEN ? v : rop2_apply(d->rop2, v, px_get(s, x, y)) & bpp_mask(s->bpp));
    }
}

/* Win98 dithers a solid brush on a 16-bit surface. Each position
 * in the 4 by 4 tile has a threshold from 0 to 7. Six-bit green
 * uses the same order with pairs of thresholds sharing a level. */
static unsigned brush_level(unsigned v, unsigned shift, unsigned threshold)
{
    unsigned step = 1u << shift;
    if (v == 255)
        return v >> shift;
    if (v < step)
        return v > threshold;
    if (v < 2 * step)
        return 1;
    return (v - threshold - 1) >> shift;
}

static u32 brush_colour16(COLORREF c, int rgb565, unsigned threshold)
{
    unsigned r = brush_level(GetRValue(c), 3, threshold);
    unsigned g = brush_level(GetGValue(c), rgb565 ? 2 : 3, threshold >> rgb565);
    unsigned b = brush_level(GetBValue(c), 3, threshold);
    return r << (rgb565 ? 11 : 10) | g << 5 | b;
}

/* Keep the fast solid fill when every threshold gives the same pixel. */
static int brush_tile16(struct surf *s, COLORREF c, u32 *solid, u16 tile[16])
{
    static const u8 order[16] = { 0, 6, 1, 7, 4, 2, 5, 3, 1, 7, 0, 6, 5, 3, 4, 2 };
    int rgb565 = s->gmask == 0x7E0;
    /* A colour that rounds to black skips dithering altogether. */
    if (!point_pixel(s, c)) {
        *solid = 0;
        return 0;
    }
    u16 shade[8];
    shade[0] = brush_colour16(c, rgb565, 0);
    shade[7] = brush_colour16(c, rgb565, 7);
    if (shade[0] == shade[7]) {
        *solid = shade[0];
        return 0;
    }
    for (unsigned i = 1; i < 7; i++)
        shade[i] = brush_colour16(c, rgb565, i);
    for (int i = 0; i < 16; i++)
        tile[i] = shade[order[i]];
    return 1;
}

/* Prepare the brush once per primitive. Its phase always comes from the
 * destination, even when the caller clips or reverses a scan line. */
void prepare_brush(struct dc *d, HBRUSH hb, struct brush_fill *f)
{
    struct gobj *o = obj_get(hb, O_BRUSH);
    struct brush *b = o ? &o->u.brush : NULL;
    f->empty = !b || b->style == BS_NULL;
    f->pattern = NULL;
    f->dither = 0;
    f->solid = b ? px_color(d->s, b->color) : 0;
    if (!b)
        return;
    if (b->style == BS_PATTERN) {
        struct gobj *bmp = obj_get(b->pattern, O_BITMAP);
        if (bmp)
            f->pattern = bmp->u.bmp;
    } else if (b->style == BS_SOLID && d->s->bpp == 16)
        f->dither = brush_tile16(d->s, b->color, &f->solid, f->tile);
}

static u32 brush_px(struct dc *d, const struct brush_fill *f, int x, int y)
{
    if (!f->pattern && !f->dither)
        return f->solid;
    int tx = (int)((unsigned)x - d->org_x - d->brush_x);
    int ty = (int)((unsigned)y - d->org_y - d->brush_y);
    if (f->dither)
        return f->tile[(ty & 3) * 4 + (tx & 3)];
    struct surf *p = f->pattern;
    int px = (tx % p->w + p->w) % p->w, py = (ty % p->h + p->h) % p->h;
    u32 v = px_get(p, px, py);
    if (p->bpp == 1)
        return px_color(d->s, v ? d->bk : d->text);
    return px_color(d->s, px_rgb(p, v));
}

void brush_rect(struct dc *d, const RECT *rc, HBRUSH hb, DWORD rop)
{
    u32 code = rop >> 16 & 0xFF;
    if (code == 0x00) { fill_rect(d, rc, px_color(d->s, RGB(0, 0, 0)), R2_COPYPEN); return; }
    if (code == 0xFF) { fill_rect(d, rc, px_color(d->s, RGB(255, 255, 255)), R2_COPYPEN); return; }
    struct brush_fill f;
    prepare_brush(d, hb, &f);
    if (f.empty && (code == 0xF0 || code == 0x5A))
        return;
    if (code == 0xF0 && !f.pattern && !f.dither) {
        fill_rect(d, rc, f.solid, R2_COPYPEN);
        return;
    }
    begin(d);
    u32 m = bpp_mask(d->s->bpp);
    for (int i = 0; i < d->eff.n; i++) {
        RECT x;
        if (!rc_and(&x, &d->eff.r[i], rc))
            continue;
        for (int y = x.top; y < x.bottom; y++)
            for (int xx = x.left; xx < x.right; xx++) {
                u32 p = brush_px(d, &f, xx, y);
                px_put(d->s, xx, y, code == 0xF0 ? p : rop3_apply(code, p, 0, px_get(d->s, xx, y)) & m);
            }
    }
}

EXPORT COLORREF WINAPI SetPixel(HDC h, int x, int y, COLORREF c)
{
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    MF3(d, MFO_SETPIXEL, x, y, c);
    begin(d);
    u32 v = point_pixel(d->s, c);
    int X = lx(d, x), Y = ly(d, y);
    if (!rl_hit(&d->eff, X, Y))
        return CLR_INVALID;
    px_put(d->s, X, Y, v);
    return point_rgb(d->s, v);
}
EXPORT BOOL WINAPI SetPixelV(HDC h, int x, int y, COLORREF c) { return SetPixel(h, x, y, c) != CLR_INVALID; }

EXPORT COLORREF WINAPI GetPixel(HDC h, int x, int y)
{
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    int X = lx(d, x), Y = ly(d, y);
    if (!rl_hit(&d->eff, X, Y))
        return CLR_INVALID;
    begin(d);
    return point_rgb(d->s, px_get(d->s, X, Y));
}

EXPORT COLORREF WINAPI GetNearestColor(HDC h, COLORREF c)
{
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    return point_rgb(d->s, point_pixel(d->s, c));
}

/* ---------------------------------------------------------------- lines */

void gdi_begin(struct dc *d) { begin(d); }
void gdi_plot(struct dc *d, int x, int y, u32 v) { plot(d, x, y, v); }

static struct pen *cur_pen(struct dc *d)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    return o ? &o->u.pen : NULL;
}

/* one line on its own (LineTo): the style starts again */
static void line(struct dc *d, int x0, int y0, int x1, int y1)
{
    struct stroke s;
    if (stroke_begin(d, &s)) {
        stroke_seg(&s, x0, y0, x1, y1);
        stroke_end(&s);
    }
}

EXPORT BOOL WINAPI MoveToEx(HDC h, int x, int y, POINT *o)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF2(d, MFO_MOVETO, x, y);
    if (o) *o = d->cur;
    d->cur.x = x; d->cur.y = y;
    if (d->path_open)
        d->path_open = 2;           /* the next line starts a figure here */
    return TRUE;
}

EXPORT BOOL WINAPI LineTo(HDC h, int x, int y)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF2(d, MFO_LINETO, x, y);
    if (d->path_open) {
        if (!path_lineto(d, x, y))
            return FALSE;
    } else {
        line(d, lx(d, d->cur.x), ly(d, d->cur.y), lx(d, x), ly(d, y));
    }
    d->cur.x = x; d->cur.y = y;
    return TRUE;
}

EXPORT BOOL WINAPI Polyline(HDC h, const POINT *p, int n)
{
    struct dc *d = dc_get(h);
    if (!d || n < 2)
        return FALSE;
    MF(d, mf_poly(d, MFO_POLYLINE, p, n));
    if (d->path_open)
        return path_add(d, p, n, 0);
    struct stroke s;
    if (stroke_begin(d, &s)) {
        for (int i = 1; i < n; i++)
            stroke_seg(&s, lx(d, p[i - 1].x), ly(d, p[i - 1].y), lx(d, p[i].x), ly(d, p[i].y));
        stroke_end(&s);
    }
    return TRUE;
}

static BOOL lines_to(HDC h, const POINT *p, DWORD n)
{
    for (DWORD i = 0; i < n; i++)
        if (!LineTo(h, p[i].x, p[i].y))
            return FALSE;
    return TRUE;
}
EXPORT BOOL WINAPI PolylineTo(HDC h, const POINT *p, DWORD n)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (!d->mf)
        return lines_to(h, p, n);
    mf_poly(d, MFO_POLYLINETO, p, (int)n);
    return MF_QUIET(d, BOOL, lines_to(h, p, n));
}

static BOOL polylines(HDC h, const POINT *p, const DWORD *c, DWORD n)
{
    for (DWORD i = 0; i < n; p += c[i], i++)
        Polyline(h, p, (int)c[i]);
    return TRUE;
}
EXPORT BOOL WINAPI PolyPolyline(HDC h, const POINT *p, const DWORD *c, DWORD n)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (!d->mf)
        return polylines(h, p, c, n);
    mf_polypoly(d, 0, p, (const int *)c, (int)n);
    return MF_QUIET(d, BOOL, polylines(h, p, c, n));
}

/* --------------------------------------------------------------- shapes */

/* the rows [*y0, *y1) and columns [*x0, *x1) drawing can touch: shapes
 * walk only those, so a shape far larger than the surface (coordinates
 * from a mapping mode or a metafile) costs no more than one that fits */
void gdi_vis_box(struct dc *d, int *x0, int *y0, int *x1, int *y1)
{
    RECT b;
    rl_box(&d->eff, &b);
    *x0 = b.left; *y0 = b.top; *x1 = b.right; *y1 = b.bottom;
}

void gdi_span(struct dc *d, const struct brush_fill *f, int x0, int x1, int y)
{
    struct surf *s = d->s;
    int rop2 = d->rop2;
    if (f->empty || rop2 == R2_NOP || x0 >= x1)
        return;
    u32 m = bpp_mask(s->bpp);
    int solid = rop2 == R2_COPYPEN && !f->pattern && !f->dither;
    for (int i = 0; i < d->eff.n; i++) {
        const RECT *r = &d->eff.r[i];
        if (y < r->top || y >= r->bottom)
            continue;
        int a = imax(x0, r->left), b = imin(x1, r->right);
        if (a >= b)
            continue;
        if (solid && s->bpp == 8) {
            fill8(row(s, y) + a, s->pitch, b - a, 1, f->solid);
            continue;
        }
        if (solid && s->bpp >= 16) {
            fill_wide(s, a, y, b - a, 1, f->solid);
            continue;
        }
        for (int x = a; x < b; x++) {
            u32 v = brush_px(d, f, x, y);
            u32 o = rop2 == R2_COPYPEN ? v : rop2_apply(rop2, v, px_get(s, x, y)) & m;
            px_put(s, x, y, o);
        }
    }
}

EXPORT BOOL WINAPI Rectangle(HDC h, int l, int t, int r, int b)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF4(d, MFO_RECTANGLE, l, t, r, b);
    if (d->path_open) {
        POINT q[4] = { { l, t }, { r - 1, t }, { r - 1, b - 1 }, { l, b - 1 } };
        return path_add(d, q, 4, 1);
    }
    begin(d);
    RECT q;
    lrect(d, &q, l, t, r, b);
    int L = q.left, T = q.top, R = q.right, B = q.bottom;
    struct brush_fill f;
    prepare_brush(d, d->brush, &f);
    int vx0, vy0, vx1, vy1;
    gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
    struct pen *p = cur_pen(d);
    if (!p || p->style == PS_NULL) {
        for (int y = imax(T, vy0); y < imin(B - 1, vy1); y++)
            gdi_span(d, &f, L, R - 1, y);
        return TRUE;
    }
    for (int y = imax(T + 1, vy0); y < imin(B - 1, vy1); y++)
        gdi_span(d, &f, L + 1, R - 1, y);
    int w = pen_width(d, p);
    if (w > 1) {
        /* a wide pen: a frame with square corners whatever the nib,
         * centred on the outline or (PS_INSIDEFRAME) inside the box */
        int a = w / 2, c = w - a, ol, ot, or_, ob, il, it, ir, ib;
        if (p->style == PS_INSIDEFRAME) {
            ol = L; ot = T; or_ = R; ob = B;
            il = L + w; it = T + w; ir = R - w; ib = B - w;
        } else {
            ol = L - a; ot = T - a; or_ = R - 1 + c; ob = B - 1 + c;
            il = L + c; it = T + c; ir = R - 1 - a; ib = B - 1 - a;
        }
        struct brush_fill ink = { 0 };
        ink.solid = px_color(d->s, p->color);
        for (int y = imax(ot, vy0); y < imin(ob, vy1); y++) {
            if (y < it || y >= ib || il >= ir) {
                gdi_span(d, &ink, ol, or_, y);
            } else {
                gdi_span(d, &ink, ol, il, y);
                gdi_span(d, &ink, ir, or_, y);
            }
        }
        return TRUE;
    }
    /* one pixel: a polyline round the box, the style running on */
    POINT o[4] = { { L, T }, { R - 1, T }, { R - 1, B - 1 }, { L, B - 1 } };
    stroke_poly(d, o, 4, 1);
    return TRUE;
}


/* Record the leftmost pixel on each row of one quadrant. Start at the
 * end of the longer axis, swapping the walk for wide ellipses. The
 * midpoint between the two possible next pixels decides the minor step.
 * Use doubled coordinates for the midpoint, so no division is needed. */
static void ellipse_edge(u16 *edge, int rx, int ry)
{
    if (!rx || !ry) {
        memset(edge, 0, (ry + 1) * sizeof *edge);
        return;
    }
    int swap = rx > ry, a = imin(rx, ry), b = imax(rx, ry);
    u64 aa = a * a, bb = b * b, limit = 4 * aa * bb;
    int x = 0, y = b, previous = -1;
    for (;;) {
        int row = swap ? a - x : b - y;
        if (!swap || row != previous)
            edge[row] = swap ? b - y : a - x;
        previous = row;
        if (x == a && !y)
            break;
        if (bb * x < aa * y || !y) {
            x++;
            if (y && 4 * bb * x * x + aa * (2 * y - 1) * (2 * y - 1) > limit)
                y--;
        } else {
            y--;
            if (x < a && bb * (2 * x + 1) * (2 * x + 1) + 4 * aa * y * y < limit)
                x++;
        }
    }
    /* A horizontal run turning straight down shares its last pixel
     * with the next row. Leave that pixel to the vertical run. */
    for (int i = 1; i < ry; i++)
        if (edge[i - 1] > edge[i] + 1 && edge[i] == edge[i + 1])
            edge[i]++;
}

static int inset(const u16 *edge, int ry, int row, int last)
{
    return edge[imin(ry, imin(row, last - row))];
}

/* The rows of an ellipse in the box l, t, r, b: its outline and what it
 * encloses (outline), or what a brush fills (brush: no right or bottom
 * edge); cw, ch: the corner ellipse of a rounded rectangle (cw < 0: the
 * whole box). Wide pens draw the ring between two of them. */
struct ell_rows { int l, t, r, b, ry, last, brush; u16 *edge, local[128]; };

static int er_init(struct ell_rows *e, int l, int t, int r, int b, int brush, int cw, int ch)
{
    e->edge = NULL;
    e->l = l; e->t = t; e->r = r; e->b = b; e->brush = brush;
    u32 w = (u32)r - l, h = (u32)b - t;
    if (r - l < 2 || b - t < 2 || w > 0xFFFF || h > 0xFFFF)
        return 0;
    int rx = (w - 1) / 2;
    e->ry = (h - 1) / 2;
    e->last = h - 1;
    if (cw >= 0) {                      /* a rounded rectangle's corners */
        rx = imin(rx, cw / 2);
        e->ry = imin(e->ry, imax(ch, 0) / 2);
        if (!rx || !e->ry)
            rx = e->ry = 0;
    }
    e->edge = e->ry < 128 ? e->local : mem_alloc_raw((e->ry + 1) * sizeof *e->edge);
    if (!e->edge)
        return 0;
    ellipse_edge(e->edge, rx, e->ry);
    return 1;
}

static void er_free(struct ell_rows *e)
{
    if (e->edge && e->edge != e->local)
        mem_free(e->edge);
    e->edge = NULL;
}

static int er_span(const struct ell_rows *e, int y, int *x0, int *x1)
{
    int i = y - e->t;
    if (!e->edge || i < 0 || i > e->last || (e->brush && i == e->last))
        return 0;
    int off = inset(e->edge, e->ry, i, e->last);
    if (e->brush)
        off = imax(off, inset(e->edge, e->ry, i + 1, e->last) - 1);
    *x0 = e->l + off;
    *x1 = e->brush ? e->r - 1 - off : e->r - off;
    return *x0 < *x1;
}

/* A wide pen's outline of an ellipse (cw < 0) or a rounded rectangle
 * (corners cw x ch, logical): the ring between the brush areas w/2 out
 * and in (corners grown and shrunk by w), or for PS_INSIDEFRAME between
 * the outline of the box and the outline w further in (corners shrunk
 * by 2w). */
void gdi_ring(struct dc *d, int l, int t, int r, int b, int cw, int ch, const struct pen *p, int w)
{
    RECT q;
    lrect(d, &q, l, t, r, b);
    if (cw >= 0) {
        cw = iabs(lwx(d, cw));
        ch = iabs(lwy(d, ch));
    }
    int a = w / 2, c = w - a, ell = cw < 0;
    struct ell_rows out, in;
    int ok;
    if (p->style == PS_INSIDEFRAME)
        ok = er_init(&out, q.left, q.top, q.right, q.bottom, 0, cw, ch) &&
             er_init(&in, q.left + w, q.top + w, q.right - w, q.bottom - w, 0,
                     ell ? -1 : imax(0, cw - 2 * w), ell ? -1 : imax(0, ch - 2 * w));
    else
        ok = er_init(&out, q.left - a, q.top - a, q.right + c, q.bottom + c, 1,
                     ell ? -1 : cw + w, ell ? -1 : ch + w) &&
             er_init(&in, q.left + c, q.top + c, q.right - a, q.bottom - a, 1,
                     ell ? -1 : imax(0, cw - w), ell ? -1 : imax(0, ch - w));
    if (ok) {
        struct brush_fill ink = { 0 };
        ink.solid = px_color(d->s, p->color);
        int vx0, vy0, vx1, vy1;
        gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
        begin(d);
        for (int y = imax(vy0, out.t); y < imin(vy1, out.b); y++) {
            int x0, x1, i0, i1;
            if (!er_span(&out, y, &x0, &x1))
                continue;
            if (er_span(&in, y, &i0, &i1)) {
                gdi_span(d, &ink, x0, i0, y);
                gdi_span(d, &ink, i1, x1, y);
            } else {
                gdi_span(d, &ink, x0, x1, y);
            }
        }
    }
    er_free(&out);
    er_free(&in);
}

/* Zero corner dimensions select an ellipse. The same quadrant reflected
 * at both ends leaves any extra rows and columns in the straight sides. */
BOOL gdi_rounded(struct dc *d, int l, int t, int r, int b, int cw, int ch)
{
    RECT q;
    lrect(d, &q, l, t, r, b);
    int vx0, vy0, vx1, vy1;
    gdi_vis_box(d, &vx0, &vy0, &vx1, &vy1);
    int top = imax(q.top, vy0), bottom = imin(q.bottom, vy1);
    if (top >= bottom || q.left >= vx1 || q.right <= vx0)
        return TRUE;
    u32 w = (u32)q.right - q.left, h = (u32)q.bottom - q.top;
    if (w < 2 || h < 2)
        return TRUE;
    int rx = (w - 1) / 2, ry = (h - 1) / 2;
    if (cw) {
        rx = imin(rx, iabs(lwx(d, cw) / 2));
        ry = imin(ry, iabs(lwy(d, ch) / 2));
    }
    /* Bound the table and midpoint products to Win9x coordinate sizes. */
    if (rx > 32767 || ry > 32767 || h > 0x7fffffff)
        return FALSE;
    u16 local[128], *edge = ry < 128 ? local : mem_alloc_raw((ry + 1) * sizeof *edge);
    if (!edge)
        return FALSE;
    ellipse_edge(edge, rx, ry);
    begin(d);
    struct pen *p = cur_pen(d);
    int pen = p && p->style != PS_NULL;
    struct brush_fill fill, ink = { 0 };
    prepare_brush(d, d->brush, &fill);
    if (pen)
        ink.solid = px_color(d->s, p->color);
    int last = h - 1;
    for (int y = top; y < bottom; y++) {
        int i = y - q.top, off = inset(edge, ry, i, last);
        int next = i < last ? inset(edge, ry, i + 1, last) : 0;
        /* The brush excludes the right and bottom edges. Paint it before
         * the outline even with a pen selected, as visible under XOR. */
        if (i < last) {
            int start = imax(off, next - 1);
            gdi_span(d, &fill, q.left + start, q.right - 1 - start, y);
        }
        if (!pen)
            continue;
        int left = q.left + off, right = q.right - off;
        int prev = i ? inset(edge, ry, i - 1, last) : 0;
        int inner = imax(off + 1, imax(prev, next));
        if (!i || i == last || q.left + inner >= q.right - inner) {
            gdi_span(d, &ink, left, right, y);
        } else {
            gdi_span(d, &ink, left, q.left + inner, y);
            gdi_span(d, &ink, q.right - inner, right, y);
        }
    }
    if (edge != local)
        mem_free(edge);
    return TRUE;
}

/* The pixels of the 1-pixel outline Ellipse (or RoundRect with device
 * corners cw x ch, cw > 0) draws in the device box q, in order
 * counterclockwise on screen, starting from the right: sorted by the
 * angle of each pixel's centre about the centre of the box. Windows 98
 * draws 1-pixel arcs, pies and chords as parts of it. */
POINT *gdi_ell_ring(const RECT *q, int cw, int ch, int *count)
{
    *count = 0;
    u32 w = (u32)q->right - q->left, h = (u32)q->bottom - q->top;
    if (q->right - q->left < 2 || q->bottom - q->top < 2 || w > 0xFFFF || h > 0xFFFF)
        return NULL;
    int rx = (w - 1) / 2, ry = (h - 1) / 2, last = h - 1;
    if (cw > 0) {
        rx = imin(rx, cw / 2);
        ry = imin(ry, ch / 2);
    }
    u16 *edge = mem_alloc_raw((ry + 1) * sizeof *edge);
    struct rp { double k; POINT p; } *v = mem_alloc_raw(2 * (w + h + 4) * sizeof *v);
    if (!edge || !v) {
        mem_free(edge);
        mem_free(v);
        return NULL;
    }
    ellipse_edge(edge, rx, ry);
    double cx = (q->left + q->right) / 2.0, cy = (q->top + q->bottom) / 2.0;
    int n = 0;
    for (int i = 0; i <= last; i++) {
        int off = inset(edge, ry, i, last);
        int prev = i ? inset(edge, ry, i - 1, last) : 0, next = i < last ? inset(edge, ry, i + 1, last) : 0;
        int inner = imax(off + 1, imax(prev, next));
        int a0 = q->left + off, a1 = q->left + inner, b0 = q->right - inner, b1 = q->right - off;
        if (!i || i == last || a1 >= b0) {
            a1 = b1;
            b0 = b1;
        }
        for (int pass = 0; pass < 2; pass++)
            for (int x = pass ? b0 : a0; x < (pass ? b1 : a1); x++) {
                v[n].p.x = x;
                v[n].p.y = q->top + i;
                v[n++].k = gdi_pseudo(x + 0.5 - cx, cy - (q->top + i + 0.5));
            }
    }
    mem_free(edge);
    /* Shell sort by angle (gaps 3k+1) */
    int gap = 1;
    while (gap < n / 3)
        gap = 3 * gap + 1;
    for (; gap > 0; gap /= 3)
        for (int i = gap; i < n; i++) {
            struct rp t = v[i];
            int j = i;
            for (; j >= gap && v[j - gap].k > t.k; j -= gap)
                v[j] = v[j - gap];
            v[j] = t;
        }
    POINT *out = (POINT *)v;            /* POINTs packed over the front of it */
    for (int i = 0; i < n; i++)
        out[i] = v[i].p;
    *count = n;
    return out;
}

EXPORT BOOL WINAPI Ellipse(HDC h, int l, int t, int r, int b)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF4(d, MFO_ELLIPSE, l, t, r, b);
    if (d->path_open) {
        POINT q[256];
        return path_add(d, q, ellipse_points(d, l, t, r, b, q, 256), 1);
    }
    struct pen *p = cur_pen(d);
    int w = p && p->style != PS_NULL ? pen_width(d, p) : 1;
    if (w <= 1 && p && p->style >= PS_DASH && p->style <= PS_DASHDOTDOT) {
        HGDIOBJ keep = d->pen;
        d->pen = GetStockObject(NULL_PEN);
        gdi_rounded(d, l, t, r, b, 0, 0);
        d->pen = keep;
        gdi_styled_ring(d, l, t, r, b, 0, 0);
        return TRUE;
    }
    if (w <= 1)
        return gdi_rounded(d, l, t, r, b, 0, 0);
    /* a wide pen: the brush inside, then a ring */
    HGDIOBJ keep = d->pen;
    d->pen = GetStockObject(NULL_PEN);
    gdi_rounded(d, l, t, r, b, 0, 0);
    d->pen = keep;
    gdi_ring(d, l, t, r, b, -1, -1, p, w);
    return TRUE;
}


/* polygons in the fill mode, several as one area (holes where ALTERNATE
 * says so), then their outlines */
EXPORT BOOL WINAPI PolyPolygon(HDC h, const POINT *pt, const INT *c, int n)
{
    struct dc *d = dc_get(h);
    if (!d || !pt || !c || n < 1)
        return FALSE;
    int total = 0;
    for (int k = 0; k < n; k++) {
        if (c[k] < 2)
            return FALSE;
        total += c[k];
    }
    MF(d, mf_polypoly(d, 1, pt, c, n));
    if (d->path_open) {
        for (int k = 0; k < n; pt += c[k], k++)
            if (!path_add(d, pt, c[k], 1))
                return FALSE;
        return TRUE;
    }
    POINT *p = mem_alloc_raw((unsigned)total * sizeof *p);
    if (!p)
        return FALSE;
    for (int i = 0; i < total; i++) {
        p[i].x = lx(d, pt[i].x);
        p[i].y = ly(d, pt[i].y);
    }
    begin(d);
    fill_polys(d, p, c, n);
    const POINT *q = p;
    for (int k = 0; k < n; q += c[k], k++)
        stroke_poly(d, q, c[k], 1);
    mem_free(p);
    return TRUE;
}

EXPORT BOOL WINAPI Polygon(HDC h, const POINT *pt, int n)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (!d->mf)
        return PolyPolygon(h, pt, &n, 1);
    if (n >= 2)
        mf_poly(d, MFO_POLYGON, pt, n);
    return MF_QUIET(d, BOOL, PolyPolygon(h, pt, &n, 1));
}

EXPORT BOOL WINAPI PatBlt(HDC h, int x, int y, int w, int hh, DWORD rop)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF(d, mf_blt(d, x, y, w, hh, NULL, 0, 0, 0, 0, rop, 0));
    if (w < 0) { x += w; w = -w; }
    if (hh < 0) { y += hh; hh = -hh; }
    RECT r;
    lrect(d, &r, x, y, x + w, y + hh);
    brush_rect(d, &r, d->brush, rop);
    return TRUE;
}

/* USER32's FillRect and FrameRect: a rectangle (logical coordinates) in
 * brush b, without selecting the brush into the DC and back */
EXPORT BOOL WINAPI W98RW_GdiFill(HDC h, const RECT *rc, HBRUSH b)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    MF(d, mf_fill(d, rc, 1, b, PATCOPY));
    RECT r;
    lrect(d, &r, rc->left, rc->top, rc->right, rc->bottom);
    if (r.left > r.right) { int t = r.left; r.left = r.right; r.right = t; }
    if (r.top > r.bottom) { int t = r.top; r.top = r.bottom; r.bottom = t; }
    brush_rect(d, &r, b, PATCOPY);
    return TRUE;
}

/* FillRect and FrameRect are in USER32; these are GDI's region fills */
static int rgn_rects(HRGN r, RECT *out)
{
    int n = 0;
    extern int WINAPI W98RW_GdiRgnRects(HRGN, RECT *, int);
    n = W98RW_GdiRgnRects(r, out, RL_MAX);
    return n < 0 ? 0 : imin(n, RL_MAX);
}

EXPORT BOOL WINAPI FillRgn(HDC h, HRGN r, HBRUSH b)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    RECT rc[RL_MAX];
    int n = rgn_rects(r, rc);
    MF(d, mf_fill(d, rc, n, b, PATCOPY));
    for (int i = 0; i < n; i++) {
        RECT x = rc[i];
        lrect(d, &x, x.left, x.top, x.right, x.bottom);
        brush_rect(d, &x, b, PATCOPY);
    }
    return TRUE;
}
EXPORT BOOL WINAPI PaintRgn(HDC h, HRGN r) { struct dc *d = dc_get(h); return d && FillRgn(h, r, d->brush); }
EXPORT BOOL WINAPI InvertRgn(HDC h, HRGN r)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    RECT rc[RL_MAX];
    int n = rgn_rects(r, rc);
    MF(d, mf_fill(d, rc, n, NULL, DSTINVERT));
    for (int i = 0; i < n; i++) {
        RECT x = rc[i];
        lrect(d, &x, x.left, x.top, x.right, x.bottom);
        brush_rect(d, &x, d->brush, DSTINVERT);
    }
    return TRUE;
}
EXPORT BOOL WINAPI FrameRgn(HDC h, HRGN r, HBRUSH b, int w, int hh)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    RECT rc[RL_MAX];
    int n = rgn_rects(r, rc);
    for (int i = 0; d->mf && i < n; i++) {
        RECT a = rc[i], e[4];
        e[0] = a; e[0].bottom = a.top + hh;
        e[1] = a; e[1].top = a.bottom - hh;
        e[2] = a; e[2].right = a.left + w;
        e[3] = a; e[3].left = a.right - w;
        mf_fill(d, e, 4, b, PATCOPY);
    }
    for (int i = 0; i < n; i++) {
        RECT a = rc[i], e;
        lrect(d, &a, a.left, a.top, a.right, a.bottom);
        e = a; e.bottom = e.top + hh; brush_rect(d, &e, b, PATCOPY);
        e = a; e.top = e.bottom - hh; brush_rect(d, &e, b, PATCOPY);
        e = a; e.right = e.left + w; brush_rect(d, &e, b, PATCOPY);
        e = a; e.left = e.right - w; brush_rect(d, &e, b, PATCOPY);
    }
    return TRUE;
}

/* ----------------------------------------------------------------- text */

static struct font *cur_font(struct dc *d)
{
    struct gobj *o = obj_get(d->font, O_FONT);
    if (!o)
        o = obj_get(stock(SYSTEM_FONT), O_FONT);
    struct font *f = &o->u.font;
    if (!scaled(d) || !f->lf.lfHeight)
        return f;
    /* the height is in logical units: the face for its device height,
     * kept with the font for the next DC with the same scale */
    int h = iabs(lwy(d, f->lf.lfHeight));
    if (h < 1)
        h = 1;
    if (f->lf.lfHeight < 0)
        h = -h;
    if (!f->sface || f->sh != h) {
        LOGFONTA lf = f->lf;
        lf.lfHeight = h;
        if (lf.lfWidth)
            lf.lfWidth = iabs(lwx(d, lf.lfWidth));
        f->sface = font_match(&lf);
        f->sh = h;
    }
    d->sfont = *f;
    d->sfont.face = f->sface ? f->sface : f->face;
    return &d->sfont;
}

/* glyph row bits (MSB = leftmost pixel) -> byte masks of 8 pixels */
static u32 xm[256][2];
static int xm_ok;
static void xm_init(void)
{
    for (u32 v = 0; v < 256; v++)
        for (u32 b = 0; b < 8; b++)
            if (v & (0x80u >> b))
                xm[v][b / 4] |= 0xFFu << (b % 4 * 8);
    xm_ok = 1;
}

/* The advance of c (its bits may reach further for a TrueType glyph).
 * A TrueType face's glyphs are made before (face_prep): its table is
 * then read as it is. */
static inline int char_w(const struct face *fc, u8 c)
{
    return fc->tt && fc->gt ? fc->gt->adv[c] : glyph_adv(fc, c);
}

/* how far the bits of c reach from its origin */
static int char_ink(const struct face *fc, u8 c)
{
    const struct gtab *gt = face_glyphs(fc);
    const u8 *g;
    return gt ? gt->w[c] : glyph(fc, c, &g);
}

static int text_width(struct dc *d, const struct face *fc, const char *s, int n, const INT *dx)
{
    const struct gtab *gt = dx ? NULL : face_glyphs(fc);
    int w = 0;
    if (gt) {
        for (int i = 0; i < n; i++)
            w += gt->adv[(u8)s[i]];
        return w + n * d->extra;
    }
    for (int i = 0; i < n; i++)
        w += dx ? dx[i] : char_w(fc, (u8)s[i]) + d->extra;
    return w;
}

/* the display driver draws a string with its accelerator: a plain string
 * on the screen, through at most a few visible rectangles */
static int drv_draw_text(struct dc *d, struct font *f, int x, int y, const char *s, int n, const INT *dx, const RECT *clip)
{
    const struct face *fc = f->face;
    if (!drv_on || !d->s->is_screen || d->s->bpp != 8 || d->rop2 != R2_COPYPEN || !fc->fnt ||
        n <= 0 || n > DRV_TEXT_MAX || f->lf.lfUnderline || f->lf.lfStrikeOut)
        return 0;
    short adv[DRV_TEXT_MAX];
    int x1 = x, right = x;
    for (int i = 0; i < n; i++) {
        int gw = char_w(fc, (u8)s[i]);
        adv[i] = (short)(dx ? dx[i] : gw + d->extra);
        right = imax(right, x1 + gw);
        x1 += adv[i];
        right = imax(right, x1);
    }
    RECT box, part[4], v;
    rc_set(&box, x, y, right, y + fc->h);
    int np = 0;
    for (int k = 0; k < d->eff.n; k++)
        if (rc_and(&v, &d->eff.r[k], &box) && (!clip || rc_and(&v, &v, clip))) {
            if (np == 4)
                return 0;
            part[np++] = v;
        }
    cursor_hide();
    for (int k = 0; k < np; k++)
        if (!drv_text(&part[k], x, y, s, n, adv, px_color(d->s, d->text), fc, f->bold))
            return 0;           /* the font or the string, so the first call */
    return 1;
}

/* one pixel of text or of an underline, already inside the clip */
static inline void text_px(struct dc *d, int x, int y, u32 v)
{
    struct surf *s = d->s;
    px_put(s, x, y, d->rop2 == R2_COPYPEN ? v : rop2_apply(d->rop2, v, px_get(s, x, y)) & bpp_mask(s->bpp));
}

/* n rows of eight glyph pixels (one byte of col each, cut to the columns
 * in cm) in the color f4 on an 8-bit surface: two masked dword writes
 * per row, xm turns the glyph bits into byte masks */
static __attribute__((noinline)) void glyph8(u8 *o, int pitch, const u8 *col, int n, u32 cm, u32 f4)
{
    do {
        u32 bits = *col++ & cm;
        if (bits) {
            u32 a = *(u32 *)o, b = *(u32 *)(o + 4);
            *(u32 *)o = a ^ ((a ^ f4) & xm[bits][0]);
            *(u32 *)(o + 4) = b ^ ((b ^ f4) & xm[bits][1]);
        }
        o += pitch;
    } while (--n);
}

/* The pixels of a glyph byte (bit 7 leftmost) at q in the colour f on a 16
 * or 32-bit surface: a store for each pixel with ink, no read (reading the
 * frame buffer is slow), four pixels per switch. */
#define NIB(T, q, n, f) do { switch (n) { \
    case 1: q[3] = f; break; case 2: q[2] = f; break; case 3: q[2] = f; q[3] = f; break; \
    case 4: q[1] = f; break; case 5: q[1] = f; q[3] = f; break; case 6: q[1] = f; q[2] = f; break; \
    case 7: q[1] = f; q[2] = f; q[3] = f; break; case 8: q[0] = f; break; case 9: q[0] = f; q[3] = f; break; \
    case 10: q[0] = f; q[2] = f; break; case 11: q[0] = f; q[2] = f; q[3] = f; break; \
    case 12: q[0] = f; q[1] = f; break; case 13: q[0] = f; q[1] = f; q[3] = f; break; \
    case 14: q[0] = f; q[1] = f; q[2] = f; break; case 15: q[0] = f; q[1] = f; q[2] = f; q[3] = f; break; \
    } } while (0)
static inline __attribute__((always_inline)) void put_bits(u8 *o, int bpp, u32 bits, u32 f)
{
    if (bpp == 16) {
        u16 *q = (u16 *)o, v = (u16)f;
        NIB(u16, q, bits >> 4, v);
        q += 4;
        NIB(u16, q, bits & 15, v);
    } else {
        u32 *q = (u32 *)o;
        NIB(u32, q, bits >> 4, f);
        q += 4;
        NIB(u32, q, bits & 15, f);
    }
}

/* What text8 needs of a string and of where it goes */
struct t8 {
    u8 *org;                    /* the pixel (0, y) of the surface */
    const struct gtab *gt;
    int pitch, extra, left, right, wide, r0, r1;
    u32 f4;
};

/* The usual text: characters of at most eight columns that lie whole
 * between the columns left and right of an 8-bit surface, with the face's
 * own spacing. Draws those of s it can, only the rows that have ink (the
 * loop of glyph8), and returns their number; *px goes along. */
static __attribute__((noinline)) int text8(const struct t8 *t, const u8 *s, int n, int *px)
{
    const struct gtab *gt = t->gt;
    int x = *px, i;
    for (i = 0; i < n; i++) {
        u32 c = s[i];
        int w = gt->w[c];
        if (x < t->left || x + w > t->right || x > t->wide || w > 8)
            break;
        int a = gt->top[c], b = gt->bot[c];
        if (a < t->r0) a = t->r0;
        if (b > t->r1) b = t->r1;
        if (a < b) {
            const u8 *col = gt->bits[c] + a;
            u8 *o = t->org + a * t->pitch + x;
            u32 cm = (0xFF00u >> w) & 0xFF, f4 = t->f4;
            int k = b - a, pitch = t->pitch;
            do {
                u32 bits = *col++ & cm;
                if (bits) {
                    u32 p0 = *(u32 *)o, p1 = *(u32 *)(o + 4);
                    *(u32 *)o = p0 ^ ((p0 ^ f4) & xm[bits][0]);
                    *(u32 *)(o + 4) = p1 ^ ((p1 ^ f4) & xm[bits][1]);
                }
                o += pitch;
            } while (--k);
        }
        x += gt->adv[c] + t->extra;
    }
    *px = x;
    return i;
}

/* text8 for 16 and 32-bit surfaces (t->f4 is the colour) */
static __attribute__((noinline)) int textw(const struct t8 *t, int bpp, const u8 *s, int n, int *px)
{
    const struct gtab *gt = t->gt;
    int x = *px, i, sh = bpp == 16 ? 1 : 2;
    for (i = 0; i < n; i++) {
        u32 c = s[i];
        int w = gt->w[c];
        if (x < t->left || x + w > t->right || x > t->wide || w > 8)
            break;
        int a = gt->top[c], b = gt->bot[c];
        if (a < t->r0) a = t->r0;
        if (b > t->r1) b = t->r1;
        if (a < b) {
            const u8 *col = gt->bits[c] + a;
            u8 *o = t->org + a * t->pitch + (x << sh);
            u32 cm = (0xFF00u >> w) & 0xFF;
            int k = b - a, pitch = t->pitch;
            do {
                u32 bits = *col++ & cm;
                if (bits)
                    put_bits(o, bpp, bits, t->f4);
                o += pitch;
            } while (--k);
        }
        x += gt->adv[c] + t->extra;
    }
    *px = x;
    return i;
}

/* The rows r0..r1 of one glyph at (gx, y), cut to the columns e->left to
 * e->right: where the surface is 8 bits per pixel and the eight pixels of
 * a glyph byte lie on it, glyph8 or (bold: made up by smearing each row
 * one pixel to the right) the same here; elsewhere pixel by pixel. */
static void glyph_rows(struct dc *d, const u8 *g, int w, int h, int gx, int y, int r0, int r1,
                       const RECT *e, u32 fg, int fast, int bold)
{
    struct surf *sf = d->s;
    u32 f4 = (u8)fg * 0x01010101u;
    for (int c0 = 0; c0 < w; c0 += 8) {
        int px = gx + c0, cw = imin(8, w - c0);
        u32 cm = (0xFF00u >> cw) & 0xFF;
        if (px < e->left) {
            if (e->left - px >= 8)
                continue;
            cm &= 0xFFu >> (e->left - px);
        }
        if (px + 8 > e->right) {
            if (px >= e->right)
                break;
            cm &= 0xFFu << (px + 8 - e->right);
        }
        const u8 *col = g + (c0 / 8) * h;
        if (fast && px >= 0 && px + 8 <= sf->w) {
            u8 *o = row(sf, y + r0) + px;
            if (!bold) {
                glyph8(o, sf->pitch, col + r0, r1 - r0, cm, f4);
                continue;
            }
            for (int r = r0; r < r1; r++, o += sf->pitch) {
                u32 bits = col[r];
                bits |= bits >> 1;
                if (c0 && (col[r - h] & 1))
                    bits |= 0x80;
                bits &= cm;
                if (!bits)
                    continue;
                u32 m0 = xm[bits][0], m1 = xm[bits][1];
                if (m0)
                    *(u32 *)o ^= (*(u32 *)o ^ f4) & m0;
                if (m1)
                    *(u32 *)(o + 4) ^= (*(u32 *)(o + 4) ^ f4) & m1;
            }
            continue;
        }
        int wide = d->rop2 == R2_COPYPEN && (sf->bpp == 16 || sf->bpp == 32);
        for (int r = r0; r < r1; r++) {
            u32 bits = col[r];
            if (bold) {
                bits |= bits >> 1;
                if (c0 && (col[r - h] & 1))
                    bits |= 0x80;
            }
            bits &= cm;
            if (wide && bits) {             /* 16 and 32 bpp: stores, no read */
                put_bits(row(sf, y + r) + px * (sf->bpp / 8), sf->bpp, bits, fg);
                continue;
            }
            for (int c = 0; bits; bits = (bits << 1) & 0xFF, c++)
                if (bits & 0x80)
                    text_px(d, px + c, y + r, fg);
        }
    }
}

/* the part of a string inside e, one rectangle of the clip */
static void text_part(struct dc *d, struct font *f, int x, int y, const char *s, int n, const INT *dx, const RECT *e, u32 fg)
{
    const struct face *fc = f->face;
    const struct gtab *gt = face_glyphs(fc);
    struct surf *sf = d->s;
    int h = fc->h, fast = d->rop2 == R2_COPYPEN && sf->bpp == 8;
    int wide = d->rop2 == R2_COPYPEN && (sf->bpp == 16 || sf->bpp == 32);
    int r0 = imax(0, e->top - y), r1 = imin(h, e->bottom - y);
    int uy = f->lf.lfUnderline ? y + fc->ascent + 1 : -1, sy = f->lf.lfStrikeOut ? y + fc->ascent / 2 + 1 : -1;
    int lines = (uy >= e->top && uy < e->bottom) || (sy >= e->top && sy < e->bottom);
    int extra = d->extra;
    if (gt && (fast || wide) && !f->bold && !lines && !dx && r0 < r1) {
        /* text8 (textw) draws what it can; a character cut by e or wider
         * than eight columns goes through glyph_rows */
        struct t8 t = { sf->bits + y * sf->pitch, gt, sf->pitch, extra, e->left, e->right, sf->w - 8, r0, r1,
                        fast ? (u8)fg * 0x01010101u : fg };
        for (int i = 0; i < n && x < e->right; i++) {
            i += fast ? text8(&t, (const u8 *)s + i, n - i, &x) : textw(&t, sf->bpp, (const u8 *)s + i, n - i, &x);
            if (i >= n)
                break;
            u8 c = (u8)s[i];
            int w = gt->w[c], a = imax(r0, gt->top[c]), b = imin(r1, gt->bot[c]);
            if (a < b && x + w > e->left && x < e->right)
                glyph_rows(d, gt->bits[c], w, h, x, y, a, b, e, fg, fast, 0);
            x += gt->adv[c] + extra;
        }
        return;
    }
    for (int i = 0; i < n && x < e->right; i++) {
        u8 c = (u8)s[i];
        const u8 *g;
        int w = glyph(fc, c, &g);
        int adv = dx ? dx[i] : char_w(fc, c) + extra;
        if (g && r0 < r1 && x + w > e->left)
            glyph_rows(d, g, w, h, x, y, r0, r1, e, fg, fast, f->bold);
        for (int k = 0; k < 2; k++) {
            int ly_ = k ? sy : uy;
            if (ly_ >= e->top && ly_ < e->bottom)
                for (int cc = imax(x, e->left); cc < imin(x + adv, e->right); cc++)
                    text_px(d, cc, ly_, fg);
        }
        x += adv;
    }
}

/* The string (w: its width) is drawn once for each rectangle of the
 * visible region it touches, cut to that rectangle (and to clip): rows
 * and columns are clipped per glyph, never pixel by pixel. */
static void draw_text(struct dc *d, struct font *f, int x, int y, const char *s, int n, const INT *dx, int w, const RECT *clip)
{
    const struct face *fc = f->face;
    if (n <= 0)
        return;
    if (drv_draw_text(d, f, x, y, s, n, dx, clip))
        return;
    begin(d);
    if (!xm_ok)
        xm_init();
    u32 fg = px_color(d->s, d->text);
    int right = x + w;
    const struct gtab *gt = fc->tt ? face_glyphs(fc) : NULL;
    if (gt && !dx && d->extra >= 0) {   /* TrueType: the bits may reach past the advance */
        if (fc->over)
            for (int i = 0, x1 = x; i < n; i++) {
                u8 c = (u8)s[i];
                if (x1 + gt->w[c] > right)
                    right = x1 + gt->w[c];
                x1 += gt->adv[c] + d->extra;
            }
    } else if (dx || d->extra < 0 || fc->tt) {   /* a glyph may reach past the next one's start */
        int x1 = x;
        right = x;
        for (int i = 0; i < n; i++) {
            int gw = char_ink(fc, (u8)s[i]);
            right = imax(right, x1 + gw);
            x1 += dx ? dx[i] : char_w(fc, (u8)s[i]) + d->extra;
            right = imax(right, x1);
        }
    }
    RECT box, e;
    rc_set(&box, x, y, right, y + imax(fc->h, fc->ascent + 2));
    for (int k = 0; k < d->eff.n; k++)
        if (rc_and(&e, &d->eff.r[k], &box) && (!clip || rc_and(&e, &e, clip)))
            text_part(d, f, x, y, s, n, dx, &e, fg);
}

/* SetTextJustification: the advances of s with the extra space given to
 * its spaces (device units); 0 when s has none */
static int justify(struct dc *d, const struct face *fc, const char *s, int n, INT *out)
{
    int spaces = 0;
    for (int i = 0; i < n; i++)
        spaces += s[i] == ' ';
    if (!spaces)
        return 0;
    int each = d->jextra / d->jbreaks, rest = d->jextra % d->jbreaks, k = 0;
    for (int i = 0; i < n; i++) {
        out[i] = char_w(fc, (u8)s[i]) + d->extra;
        if (s[i] == ' ' && k < d->jbreaks) {
            out[i] += each + (k < rest ? 1 : 0);
            k++;
        }
    }
    return 1;
}

EXPORT BOOL WINAPI ExtTextOutA(HDC h, int x, int y, UINT opt, const RECT *rc, LPCSTR s, UINT n, const INT *dx)
{
    struct dc *d = dc_get(h);
    if (!d)
        return FALSE;
    if (!s)
        n = 0;
    MF(d, mf_text(d, h, x, y, opt, rc, s, n, dx));
    struct font *f = cur_font(d);
    face_prep(f->face, s, (int)n);
    if (d->align & TA_UPDATECP) { x = d->cur.x; y = d->cur.y; }
    INT sdx[512];
    if (dx && scaled(d) && n <= 512) {    /* the spacing is logical too */
        for (UINT i = 0; i < n; i++)
            sdx[i] = lwx(d, dx[i]);
        dx = sdx;
    }
    if (!dx && d->jbreaks && n <= 512 && justify(d, f->face, s, (int)n, sdx))
        dx = sdx;
    int w = text_width(d, f->face, s, (int)n, dx);
    int X = lx(d, x), Y = ly(d, y);
    switch (d->align & (TA_LEFT | TA_RIGHT | TA_CENTER)) {
    case TA_RIGHT: X -= w; break;
    case TA_CENTER: X -= w / 2; break;
    }
    if ((d->align & TA_BASELINE) == TA_BASELINE) Y -= f->face->ascent;
    else if (d->align & TA_BOTTOM) Y -= f->face->h;
    RECT box, cl;
    if (rc)
        lrect(d, &cl, rc->left, rc->top, rc->right, rc->bottom);
    if (rc && (opt & ETO_OPAQUE))
        fill_rect(d, &cl, px_color(d->s, d->bk), R2_COPYPEN);
    if (d->bkmode == OPAQUE && !(opt & ETO_OPAQUE)) {
        rc_set(&box, X, Y, X + w, Y + f->face->h);
        if (rc && (opt & ETO_CLIPPED))
            rc_and(&box, &box, &cl);
        fill_rect(d, &box, px_color(d->s, d->bk), R2_COPYPEN);
    }
    draw_text(d, f, X, Y, s, (int)n, dx, w, rc && (opt & ETO_CLIPPED) ? &cl : NULL);
    if (d->align & TA_UPDATECP) {
        if ((d->align & (TA_LEFT | TA_RIGHT | TA_CENTER)) == TA_LEFT)
            d->cur.x += dwx(d, w);
        else if ((d->align & (TA_LEFT | TA_RIGHT | TA_CENTER)) == TA_RIGHT)
            d->cur.x -= dwx(d, w);
    }
    return TRUE;
}

EXPORT BOOL WINAPI TextOutA(HDC h, int x, int y, LPCSTR s, int n) { return ExtTextOutA(h, x, y, 0, NULL, s, (UINT)n, NULL); }

EXPORT BOOL WINAPI GetTextExtentPoint32A(HDC h, LPCSTR s, int n, SIZE *sz)
{
    struct dc *d = dc_get(h);
    if (!d || !sz || n < 0 || (n && !s))
        return FALSE;
    face_prep(cur_font(d)->face, s, n);
    INT jdx[512];
    const INT *dx = d->jbreaks && n <= 512 && justify(d, cur_font(d)->face, s, n, jdx) ? jdx : NULL;
    sz->cx = iabs(dwx(d, text_width(d, cur_font(d)->face, s, n, dx)));
    sz->cy = iabs(dwy(d, cur_font(d)->face->h));
    return TRUE;
}
EXPORT BOOL WINAPI GetTextExtentPointA(HDC h, LPCSTR s, int n, SIZE *sz) { return GetTextExtentPoint32A(h, s, n, sz); }
EXPORT BOOL WINAPI GetTextExtentExPointA(HDC h, LPCSTR s, int n, int max, int *fit, int *dx, SIZE *sz)
{
    struct dc *d = dc_get(h);
    if (!d || n < 0 || (n && !s))
        return FALSE;
    const struct face *fc = cur_font(d)->face;
    face_prep(fc, s, n);
    int x = 0, k = 0;
    for (int i = 0; i < n; i++) {
        x += char_w(fc, (u8)s[i]) + d->extra;
        int lxw = iabs(dwx(d, x));
        if (lxw <= max)
            k = i + 1;
        if (dx)
            dx[i] = lxw;
    }
    if (fit)
        *fit = k;
    return GetTextExtentPoint32A(h, s, n, sz);
}

/* the Unicode ones of Windows 98: through the ANSI code page */
static char *w_to_a(LPCWSTR s, int n, char *buf, int size)
{
    if (n <= 0 || !s)
        return buf;
    if (n > size)
        n = size;
    WideCharToMultiByte(CP_ACP, 0, s, n, buf, n, NULL, NULL);
    return buf;
}
EXPORT BOOL WINAPI ExtTextOutW(HDC h, int x, int y, UINT opt, const RECT *rc, LPCWSTR s, UINT n, const INT *dx)
{
    char b[512];
    if (n > sizeof b) n = sizeof b;
    return ExtTextOutA(h, x, y, opt, rc, w_to_a(s, (int)n, b, sizeof b), n, dx);
}
EXPORT BOOL WINAPI TextOutW(HDC h, int x, int y, LPCWSTR s, int n) { return ExtTextOutW(h, x, y, 0, NULL, s, (UINT)n, NULL); }
EXPORT BOOL WINAPI GetTextExtentPoint32W(HDC h, LPCWSTR s, int n, SIZE *sz)
{
    char b[512];
    if (n > (int)sizeof b) n = sizeof b;
    return GetTextExtentPoint32A(h, w_to_a(s, n, b, sizeof b), n, sz);
}
EXPORT BOOL WINAPI GetTextExtentPointW(HDC h, LPCWSTR s, int n, SIZE *sz) { return GetTextExtentPoint32W(h, s, n, sz); }

EXPORT BOOL WINAPI GetTextMetricsA(HDC h, TEXTMETRICA *tm)
{
    struct dc *d = dc_get(h);
    if (!d || !tm)
        return FALSE;
    struct font *f = cur_font(d);
    face_metrics(f->face, f, tm);
    if (scaled(d)) {                /* in logical units */
        tm->tmHeight = iabs(dwy(d, tm->tmHeight));
        tm->tmAscent = iabs(dwy(d, tm->tmAscent));
        tm->tmDescent = iabs(dwy(d, tm->tmDescent));
        tm->tmInternalLeading = iabs(dwy(d, tm->tmInternalLeading));
        tm->tmExternalLeading = iabs(dwy(d, tm->tmExternalLeading));
        tm->tmAveCharWidth = iabs(dwx(d, tm->tmAveCharWidth));
        tm->tmMaxCharWidth = iabs(dwx(d, tm->tmMaxCharWidth));
        tm->tmOverhang = iabs(dwx(d, tm->tmOverhang));
    }
    return TRUE;
}

EXPORT BOOL WINAPI GetCharWidthA(HDC h, UINT a, UINT b, INT *w)
{
    struct dc *d = dc_get(h);
    if (!d || !w || b < a)
        return FALSE;
    char all[256];
    for (UINT i = a; i <= b && i - a < 256; i++)
        all[i - a] = (char)i;
    face_prep(cur_font(d)->face, all, (int)imin((int)(b - a + 1), 256));
    for (UINT i = a; i <= b; i++)
        w[i - a] = iabs(dwx(d, char_w(cur_font(d)->face, (u8)i)));
    return TRUE;
}
EXPORT BOOL WINAPI GetCharWidth32A(HDC h, UINT a, UINT b, INT *w) { return GetCharWidthA(h, a, b, w); }
EXPORT BOOL WINAPI GetCharABCWidthsA(HDC h, UINT a, UINT b, ABC *w)
{
    struct dc *d = dc_get(h);
    if (!d || !w || b < a)
        return FALSE;
    const struct face *fc = cur_font(d)->face;
    for (UINT i = a; i <= b; i++) {
        if (fc->tt && tt_abc(fc, i, &w[i - a]))
            continue;
        w[i - a].abcA = 0; w[i - a].abcB = (UINT)char_w(fc, (u8)i); w[i - a].abcC = 0;
    }
    return TRUE;
}
/* GetGlyphOutlineA. TrueType fonts: ttf.c. Raster fonts have no outlines:
 * GGO_METRICS and GGO_BITMAP (the glyph as it is drawn, rows from the
 * top, each a whole number of DWORDs) are answered from the bitmap, the
 * transformation in lpmat2 is not applied, and the other formats fail
 * with GDI_ERROR (our choice; Windows 98 answers only for TrueType
 * fonts). A synthesized bold glyph is reported as the normal one. */
EXPORT DWORD WINAPI GetGlyphOutlineA(HDC h, UINT ch, UINT fmt, LPGLYPHMETRICS gm, DWORD n, LPVOID buf,
                                     const MAT2 *mat)
{
    struct dc *d = dc_get(h);
    if (d && gm && cur_font(d)->face->tt)
        return tt_glyph_outline(cur_font(d)->face, ch, fmt, gm, n, buf);
    fmt &= ~(UINT)(GGO_GLYPH_INDEX | GGO_UNHINTED);
    if (!d || !gm || (fmt != GGO_METRICS && fmt != GGO_BITMAP))
        return GDI_ERROR;
    const struct face *fc = cur_font(d)->face;
    const u8 *bits;
    int w = glyph(fc, (u8)ch, &bits), hgt = fc->h;
    gm->gmBlackBoxX = (UINT)(w ? w : 1);
    gm->gmBlackBoxY = (UINT)(hgt ? hgt : 1);
    gm->gmptGlyphOrigin.x = 0;
    gm->gmptGlyphOrigin.y = fc->ascent;
    gm->gmCellIncX = (short)w;
    gm->gmCellIncY = 0;
    if (fmt == GGO_METRICS)
        return 0;
    DWORD pitch = ((gm->gmBlackBoxX + 31) / 32) * 4, size = pitch * gm->gmBlackBoxY;
    if (!n || !buf)
        return size;
    if (n < size)
        return GDI_ERROR;
    u8 *o = buf;
    memset(o, 0, size);
    for (int y = 0; bits && y < hgt; y++)
        for (int c = 0; c < (w + 7) / 8; c++)   /* glyph bits: columns of 8 pixels, h bytes each */
            o[y * pitch + c] = bits[c * hgt + y];
    return size;
}

EXPORT int WINAPI GetTextFaceA(HDC h, int n, LPSTR s)
{
    struct dc *d = dc_get(h);
    if (!d)
        return 0;
    const char *f = cur_font(d)->face->name;
    if (!s)
        return (int)strlen(f) + 1;
    strncpy_(s, f, (unsigned)n);
    return (int)strlen(s);
}
EXPORT int WINAPI GetTextCharset(HDC h)
{
    struct dc *d = dc_get(h);
    return d ? cur_font(d)->face->charset : DEFAULT_CHARSET;
}
EXPORT DWORD WINAPI GetFontLanguageInfo(HDC h) { return 0; }
EXPORT DWORD WINAPI SetMapperFlags(HDC h, DWORD f) { struct dc *d = dc_get(h); if (!d) return GDI_ERROR; MF1(d, MFO_SETMAPPERFLAGS, f); return 0; }

/* ------------------------------------------------------------------ blits */

static int uses_src(u32 code) { return ((code >> 2) ^ code) & 0x33; }
static int uses_brush(u32 code) { return ((code >> 4) ^ code) & 0x0F; }

/* The unstretched blits with the raster operations icons, masks and
 * bitmaps use (SRCCOPY, SRCAND, SRCINVERT, SRCPAINT) onto an 8, 16 or 32
 * bit surface: a row at a time instead of a pixel at a time. */
static int fast_dst(int bpp) { return bpp == 8 || bpp == 16 || bpp == 32; }
static int fast_rop(u32 code) { return code == 0xCC || code == 0x88 || code == 0x66 || code == 0xEE; }

/* n source pixels of row sy from sx, through map when there is one
 * (ROW_CHUNK at most, gdi.h) */
void src_pixels(struct surf *s, int sy, int sx, int n, const u32 *map, u32 *out)
{
    const u8 *p = row(s, sy);
    int i;
    switch (s->bpp) {
    case 1:
        for (i = 0; i < n; i++, sx++) out[i] = p[sx >> 3] >> (7 - (sx & 7)) & 1;
        break;
    case 4:
        for (i = 0; i < n; i++, sx++) out[i] = sx & 1 ? p[sx >> 1] & 15 : p[sx >> 1] >> 4;
        break;
    case 8:
        for (i = 0; i < n; i++) out[i] = p[sx + i];
        break;
    case 16:
        for (i = 0; i < n; i++) out[i] = ((const u16 *)p)[sx + i];
        break;
    case 24:
        for (i = 0, p += sx * 3; i < n; i++, p += 3) out[i] = (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16;
        break;
    default:
        for (i = 0; i < n; i++) out[i] = ((const u32 *)p)[sx + i] & 0xFFFFFF;
        break;
    }
    if (map && s->bpp <= 8)
        for (i = 0; i < n; i++) out[i] = map[out[i]];
}

/* n pixel values onto row y of d from x */
void px_row_put(struct surf *d, int y, int x, int n, const u32 *v)
{
    u8 *p = row(d, y);
    int i;
    switch (d->bpp) {
    case 8:
        for (i = 0; i < n; i++) p[x + i] = (u8)v[i];
        break;
    case 16:
        for (i = 0; i < n; i++) ((u16 *)p)[x + i] = (u16)v[i];
        break;
    case 24:
        for (i = 0, p += x * 3; i < n; i++, p += 3) p[0] = (u8)v[i], p[1] = (u8)(v[i] >> 8), p[2] = (u8)(v[i] >> 16);
        break;
    case 32:
        for (i = 0; i < n; i++) ((u32 *)p)[x + i] = v[i];
        break;
    default:
        for (i = 0; i < n; i++) px_put(d, x + i, y, v[i]);
        break;
    }
}

static void blit_row(struct surf *ds, int y, int x, int n, struct surf *src, int sy, int sx,
                     const u32 *map, u32 code, int back)
{
    u32 v[ROW_CHUNK];
    u8 *d = row(ds, y);
    /* a copy within one row to the right goes from the right end */
    int step = back ? -ROW_CHUNK : ROW_CHUNK;
    int off = back ? ((n - 1) / ROW_CHUNK) * ROW_CHUNK : 0;
    for (; off >= 0 && off < n; off += step) {
        int k = n - off < ROW_CHUNK ? n - off : ROW_CHUNK, dx = x + off;
        src_pixels(src, sy, sx + off, k, map, v);
        switch (ds->bpp) {
#define ROP_LOOP(T, M)                                                                  \
        {                                                                               \
            T *q = (T *)d + dx;                                                         \
            switch (code) {                                                             \
            case 0xCC: for (int i = 0; i < k; i++) q[i] = (T)(v[i] & (M)); break;       \
            case 0x88: for (int i = 0; i < k; i++) q[i] = (T)(q[i] & v[i] & (M)); break; \
            case 0x66: for (int i = 0; i < k; i++) q[i] = (T)((q[i] ^ v[i]) & (M)); break; \
            default:   for (int i = 0; i < k; i++) q[i] = (T)((q[i] | v[i]) & (M)); break; \
            }                                                                           \
            break;                                                                      \
        }
        case 8: ROP_LOOP(u8, 0xFFu)
        case 16: ROP_LOOP(u16, 0xFFFFu)
        default: ROP_LOOP(u32, 0xFFFFFFu)
#undef ROP_LOOP
        }
    }
}

/* Keep the quotient and remainder of offset * src / dst. Start at the
 * clipped edge, but measure the offset from the full destination. */
struct blit_axis {
    int pos, step;
    u32 rem, delta;
};

static struct blit_axis blit_start(int offset, int src, int dst, int flip, int back)
{
    if (flip)
        offset = dst - 1 - offset;
    int reverse = flip != back;
    if (src == dst)
        return (struct blit_axis){ offset, reverse ? -1 : 1, 0, 0 };

    u32 rem = 0;
    int pos = offset ? (int)scale_div(offset, src, dst, &rem) : 0;
    int stride = reverse ? -src : src;
    int step = stride / dst, delta = stride % dst;
    /* Round a negative step down so both directions use the same carry. */
    if (delta < 0) {
        step--;
        delta += dst;
    }
    return (struct blit_axis){ pos, step, rem, (u32)delta };
}

static inline void blit_advance(struct blit_axis *a, u32 dst)
{
    a->pos += a->step;
    a->rem += a->delta;
    if (a->rem >= dst) {
        a->rem -= dst;
        a->pos++;
    }
}

/* StretchBlt involving a 16-bit bitmap on Windows 98. When
 * both extents differ by at most one, GDI copies and drops or repeats
 * the last pixel. Otherwise X and Y round opposite ways at a boundary.
 * Keep the phase of the full rectangle when starting at a clipped edge. */
static struct blit_axis stretch_axis16(int offset, int src, int dst, int horizontal, int simple)
{
    struct blit_axis a = blit_start(offset, src, dst, 0, 0);
    if (src == dst)
        return a;
    int bias;
    if (simple)
        bias = src < dst ? src - 1 : 0;
    else if (src < dst)
        bias = imax(0, src / 2 - horizontal);
    else
        bias = imin(src - 1, src - dst / 2 - !horizontal);
    a.rem += bias;
    a.pos += a.rem / (u32)dst;
    a.rem %= (u32)dst;
    return a;
}

/* In a reduction each sample ends a group. The distance from the
 * previous endpoint is the integer step plus the carry into this one.
 * An expanded pixel always has a single source. */
static inline int sample_count(const struct blit_axis *a)
{
    return imax(1, a->step + (a->rem < a->delta));
}

/* Pixel transfers can use bits outside COLORREF. Keep the fourth byte
 * of a 32-bit DIB until conversion and the raster operation are done. */
static inline u32 transfer_pixel(const u8 *p, int x, int bpp)
{
    if (bpp == 16)
        return ((const u16 *)p)[x];
    if (bpp == 32)
        return ((const u32 *)p)[x];
    p += x * 3;
    return p[0] | p[1] << 8 | p[2] << 16;
}

static u32 combine16(struct surf *src, int x, int y, int w, int h, int mode)
{
    int left = imax(0, x - w + 1), top = imax(0, y - h + 1);
    u32 v = mode == BLACKONWHITE ? ~0u : 0;
    for (int j = top; j <= y; j++) {
        const u8 *p = row(src, j);
        if (mode == BLACKONWHITE) {
            for (int i = left; i <= x; i++) v &= transfer_pixel(p, i, src->bpp);
        } else {
            for (int i = left; i <= x; i++) v |= transfer_pixel(p, i, src->bpp);
        }
    }
    return v;
}

enum {
    MIRROR_X = 1, MIRROR_Y = 2,
    COPY_EDGES = 4, PACKED_COPY = 8,
    SHARED_DIB = 16, LOWER_CLIPS_FIRST = 32
};

/* A group ends at the sampled pixel, except that reflection makes
 * the sampled column the left edge. Reject incomplete reflected or
 * in-place groups before reading them. */
static int group16(struct surf *src, int x, int y, int w, int h, int mirror,
                   int same, int mode, u32 *value)
{
    if (mirror & MIRROR_X) {
        if (w > src->w - x)
            return 0;
        x += w - 1;
    }
    if ((same || mirror) && (x < w - 1 || y < h - 1))
        return 0;
    *value = combine16(src, x, y, w, h, mode);
    return 1;
}

/* A raster stretch to 32 bpp carries colour from the preceding sample
 * across rows and holes. Reconstruct just the pixel before this span
 * in the full logical rectangle, without reading the destination. */
static u32 previous_rgb16(struct surf *src, int sx, int sy, int sw, int sh,
                          int dw, int dh, int x, int y, int mirror, int mode)
{
    if (!x) {
        if (!y)
            return 0;
        x = dw;
        y--;
    }
    struct blit_axis u = stretch_axis16(x - 1, sw, dw, 1, 0);
    struct blit_axis v = stretch_axis16(mirror & MIRROR_Y ? dh - 1 - y : y, sh, dh, 0, 0);
    int xx = sx + (mirror & MIRROR_X ? sw - 1 - u.pos : u.pos), yy = sy + v.pos;
    if ((u32)xx >= (u32)src->w || (u32)yy >= (u32)src->h)
        return 0;
    u32 pixel;
    if (mode) {
        if (!group16(src, xx, yy, sample_count(&u), sample_count(&v), mirror, 0, mode, &pixel))
            return 0;
    } else {
        pixel = ((const u16 *)row(src, yy))[xx];
    }
    return blt_rgb16(src, pixel);
}

/* Unscaled conversions between 32-bit RGB and RGB555 map the spare
 * bit to bit 24 in either direction. Raster stretches use colour
 * bits only. Conversion precedes the raster operation. */
static u32 convert16(struct surf *src, struct surf *dst, u32 value, int simple)
{
    if (src->bpp != 16) {
        u32 red = (value >> 8) & 0xF800, blue = (value >> 3) & 31;
        if (dst->gmask == 0x7E0)
            return red | ((value >> 5) & 0x7E0) | blue;
        u32 spare = simple ? (value >> 9) & 0x8000 : 0;
        return spare | (red >> 1) | ((value >> 6) & 0x3E0) | blue;
    }
    if (dst->bpp != 16) {
        u32 spare = simple && src->gmask == 0x3E0 ? (value & 0x8000) << 9 : 0;
        return spare | blt_rgb16(src, value);
    }
    /* On conversion to RGB565 a raster stretch repeats the old low
     * green bit. A row copy leaves the new bit clear. */
    if (src->gmask == 0x7E0)
        return ((value >> 1) & 0x7FE0) | (value & 31);
    return ((value & 0x7FE0) << 1) | (value & 31) | (simple ? 0 : value & 32);
}

static void stretch16(struct dc *dd, const RECT *clip, int dx, int dy, int dw, int dh,
                      struct surf *src, int sx, int sy, int sw, int sh,
                      u32 code, const struct brush_fill *brush, int same, int flags)
{
    int mirror = flags & (MIRROR_X | MIRROR_Y);
    int simple = flags & COPY_EDGES, direct = flags & PACKED_COPY;
    int combine = !simple && !direct && (sw > dw || sh > dh) &&
                  (dd->stretch == BLACKONWHITE || dd->stretch == WHITEONBLACK);
    int convert = src->gmask != dd->s->gmask;
    int carry = dd->s->bpp == 32 && !simple;
    u32 mask = simple || direct || src->gmask == 0x7E0 ? 0xFFFF : 0x7FFF;
    struct blit_axis start = stretch_axis16(clip->left - dx, sw, dw, 1, simple);
    /* SE reverses the destination rows before sampling, but reverses
     * the source columns after sampling. Keep both accumulators forward
     * so the reduction groups still end at the same relative samples. */
    int up = mirror & MIRROR_Y;
    int top = up ? dy + dh - clip->bottom : clip->top - dy;
    struct blit_axis v = stretch_axis16(top, sh, dh, 0, simple);
    /* A packed SRCCOPY starts with the vertical rounding rule in the
     * first column. At an odd visible X it emits its first word twice. */
    int first = start.pos;
    if (direct && clip->left == dx && sw > dw)
        first = (sw - 1 - dw / 2) / dw;
    int repeat = direct && (clip->left & 1);
    for (int i = 0; i < clip->bottom - clip->top; i++, blit_advance(&v, dh)) {
        int y = up ? clip->bottom - 1 - i : clip->top + i;
        int yy = sy + v.pos;
        if ((u32)yy >= (u32)src->h)
            continue;
        const u8 *s = row(src, yy);
        u8 *d = row(dd->s, y);
        struct blit_axis u = start;
        int paired = (flags & SHARED_DIB) && s == d;
        u16 even = 0;
        u32 prev = carry ? previous_rgb16(src, sx, sy, sw, sh, dw, dh, clip->left - dx,
                                          y - dy, mirror, combine ? dd->stretch : 0) : 0;
        for (int x = clip->left; x < clip->right; x++) {
            /* On a shared scan line SE reads an aligned pair before
             * writing either word. Only the second read can see a word
             * we just replaced, and only if it selects the first one. */
            if (paired && !(x & 1))
                even = ((u16 *)d)[x];
            int leading = x - clip->left <= repeat;
            if (!leading)
                blit_advance(&u, dw);
            int col = leading ? first : u.pos;
            int xx = sx + (mirror & MIRROR_X ? sw - 1 - col : col);
            if ((u32)xx >= (u32)src->w)
                continue;
            u32 value;
            if (combine) {
                if (!group16(src, xx, yy, sample_count(&u), sample_count(&v),
                             mirror, same, dd->stretch, &value))
                    continue;
            } else {
                value = paired && (x & 1) && x > clip->left && xx == x - 1 ?
                        even : transfer_pixel(s, xx, src->bpp);
            }
            value = convert ? convert16(src, dd->s, value, simple) : value & mask;
            if (carry) {
                /* Within each pair SE carries green then red from the
                 * previous converted pixel, before the raster op. */
                value |= (prev << (((x - dx) & 1) ? 8 : 16)) & 0xFF000000u;
                prev = value;
            }
            if (code != 0xCC) {
                u32 p = brush ? brush_px(dd, brush, x, y) : 0;
                value = rop3_apply(code, p, value, transfer_pixel(d, x, dd->s->bpp));
            }
            if (dd->s->bpp == 16)
                ((u16 *)d)[x] = (u16)value;
            else
                px_put(dd->s, x, y, value);
        }
    }
}

/* src (may be the same surface as dd's) at sx..sx+sw, stretched to dx..dx+dw
 * on dd (all surface coordinates; negative sizes mirror) */
void blit(struct dc *dd, int dx, int dy, int dw, int dh, struct surf *src, struct dc *sdc,
          int sx, int sy, int sw, int sh, DWORD rop)
{
    u32 code = rop >> 16 & 0xFF;
    if (!uses_src(code)) {
        RECT r;
        rc_set(&r, imin(dx, dx + dw), imin(dy, dy + dh), imax(dx, dx + dw), imax(dy, dy + dh));
        brush_rect(dd, &r, dd->brush, rop);
        return;
    }
    if (!dw || !dh || !sw || !sh)
        return;
    int fx = (dw < 0) != (sw < 0), fy = (dh < 0) != (sh < 0);
    if (dw < 0) { dx += dw; dw = -dw; }
    if (dh < 0) { dy += dh; dh = -dh; }
    if (sw < 0) { sx += sw; sw = -sw; }
    if (sh < 0) { sy += sh; sh = -sh; }
    struct surf *ds = dd->s;
    if ((drv_on || accel_on) && src == ds && ds->is_screen && code == 0xCC && dw == sw && dh == sh && !fx && !fy &&
        dd->eff.n == 1) {
        RECT x, full;
        rc_set(&full, dx, dy, dx + dw, dy + dh);
        if (rc_and(&x, &dd->eff.r[0], &full)) {
            cursor_hide();
            int ax = sx + (x.left - dx), ay = sy + (x.top - dy);
            if (ax >= 0 && ay >= 0 && ax + (x.right - x.left) <= ds->w && ay + (x.bottom - x.top) <= ds->h) {
                if (!drv_on && accel_copy(x.left, x.top, ax, ay, x.right - x.left, x.bottom - x.top))
                    return;
                if (drv_on) {
                    drv_copy(x.left, x.top, ax, ay, x.right - x.left, x.bottom - x.top);
                    return;
                }
            }
        }
    }
    begin(dd);
    if (src->is_screen && !ds->is_screen)
        cursor_hide();
    drv_sync();
    /* the source pixel -> destination pixel table for palette sources */
    u32 map[256];
    int use_map = src->bpp <= 8;
    int raw = (src->bpp == ds->bpp && src->bpp <= 8 && src->pal_is_screen && ds->pal_is_screen) ||
              (src->bpp == ds->bpp && src->bpp > 8 && src->gmask == ds->gmask);
    if (use_map && !raw) {
        int n = 1 << src->bpp;
        /* a DC with a palette of its own: the source's colours as that
         * palette realized shows them */
        int own = ds->bpp == 8 && ds->pal_is_screen && !src->pal_is_screen && src->bpp > 1 &&
                  pal_screen_index(dd->pal, 0) != ~0u;
        for (int i = 0; i < n; i++) {
            if (src->bpp == 1 && ds->bpp != 1)
                map[i] = px_color(ds, i ? dd->bk : dd->text);
            else if (own)
                map[i] = pal_screen_index(dd->pal, px_rgb(src, (u32)i));
            else
                map[i] = px_color(ds, px_rgb(src, (u32)i));
        }
    }
    COLORREF sbk = sdc ? sdc->bk : RGB(255, 255, 255);
    struct brush_fill f;
    int with_brush = uses_brush(code);
    if (with_brush)
        prepare_brush(dd, dd->brush, &f);
    u32 m = bpp_mask(ds->bpp);
    int stretch = dw != sw || dh != sh;
    /* The Win98 stretch path feeds colour bits to the raster operation.
     * A plain copy or an unscaled blit keeps the spare bit of RGB555. */
    u32 raw_mask = stretch && code != 0xCC && src->bpp == 16 && src->gmask == 0x03E0 ? 0x7FFF : ~0u;
    /* overlapping copies on one surface go in the right direction */
    int back_y = src == ds && dy > sy, back_x = src == ds && dx > sx;
    for (int i = 0; i < dd->eff.n; i++) {
        RECT x, full;
        rc_set(&full, dx, dy, dx + dw, dy + dh);
        if (!rc_and(&x, &dd->eff.r[i], &full))
            continue;
        /* Unscaled rows share the same horizontal clipping. Skip the
         * scaling accumulators entirely, including for bottom-up copies. */
        int copy = code == 0xCC && raw && ds->bpp >= 8;
        if (!stretch && !fx && (copy || ((raw || use_map) && fast_dst(ds->bpp) && fast_rop(code)))) {
            int a = x.left, b = x.right, sa = sx + (a - dx);
            if (sa < 0) { a -= sa; sa = 0; }
            if (sa + (b - a) > src->w) b = a + (src->w - sa);
            if (a >= b)
                continue;
            int bytes = ds->bpp / 8;
            for (int yi = 0; yi < x.bottom - x.top; yi++) {
                int y = back_y ? x.bottom - 1 - yi : x.top + yi;
                int syy = sy + (fy ? dh - 1 - (y - dy) : y - dy);
                if (syy < 0 || syy >= src->h)
                    continue;
                if (copy)
                    memmove(row(ds, y) + a * bytes, row(src, syy) + sa * bytes, (unsigned)((b - a) * bytes));
                else
                    blit_row(ds, y, a, b - a, src, syy, sa, raw ? NULL : map, code, back_x);
            }
            continue;
        }
        struct blit_axis first_x = blit_start((back_x ? x.right - 1 : x.left) - dx, sw, dw, fx, back_x);
        struct blit_axis v = blit_start((back_y ? x.bottom - 1 : x.top) - dy, sh, dh, fy, back_y);
        for (int yi = 0; yi < x.bottom - x.top; yi++, blit_advance(&v, dh)) {
            int y = back_y ? x.bottom - 1 - yi : x.top + yi;
            int syy = sy + v.pos;
            if (syy < 0 || syy >= src->h)
                continue;
            struct blit_axis u = first_x;
            for (int xi = 0; xi < x.right - x.left; xi++, blit_advance(&u, dw)) {
                int xx = back_x ? x.right - 1 - xi : x.left + xi;
                int sxx = sx + u.pos;
                if (sxx < 0 || sxx >= src->w)
                    continue;
                u32 sv = px_get(src, sxx, syy), s;
                if (raw) s = sv & raw_mask;
                else if (use_map) s = map[sv];
                else if (ds->bpp == 1) s = px_rgb(src, sv) == sbk ? 1 : 0;
                else if (src->bpp == 16 && ds->bpp >= 24) s = blt_rgb16(src, sv);
                else s = px_color(ds, px_rgb(src, sv));
                if (code != 0xCC) {
                    u32 p = with_brush ? brush_px(dd, &f, xx, y) : 0;
                    s = rop3_apply(code, p, s, px_get(ds, xx, y)) & m;
                }
                px_put(ds, xx, y, s);
            }
        }
    }
}

/* When a DIB is also its own destination, a later span may read earlier
 * writes. Order the clip rectangles without modifying the DC's region. */
static void dib_clip_order(const struct rl *region, u8 *order, int lower_first)
{
    for (int i = 0; i < region->n; i++) {
        const RECT *r = &region->r[i];
        int j = i;
        while (j) {
            const RECT *prev = &region->r[order[j - 1]];
            if (prev->top == r->top ? prev->left <= r->left :
                lower_first ? prev->top > r->top : prev->top < r->top)
                break;
            order[j] = order[j - 1];
            j--;
        }
        order[j] = (u8)i;
    }
}

/* On one surface even SRCCOPY uses the raster operation sampler. All
 * visible rectangles read the original source, including where they
 * overlap earlier writes. Preserve only the part inside the bitmap. */
static BOOL blit16(struct dc *d, int dx, int dy, int dw, int dh, struct surf *src,
                   int sx, int sy, int sw, int sh, DWORD rop, int flags)
{
    int same = src == d->s && !(flags & SHARED_DIB);
    struct surf *saved = NULL;
    RECT bounds = { 0, 0, src->w, src->h }, from = { sx, sy, sx + sw, sy + sh };
    RECT to = { dx, dy, dx + dw, dy + dh }, visible, overlap;
    rl_box(&d->eff, &visible);
    if (!rc_and(&to, &to, &visible) || !rc_and(&from, &from, &bounds))
        return TRUE;
    int stretch = (flags & (MIRROR_X | MIRROR_Y | SHARED_DIB)) || dw != sw || dh != sh;
    /* A single unscaled rectangle already has an overlap-safe walk. */
    if (same && (stretch || d->eff.n > 1) && rc_and(&overlap, &from, &to)) {
        int w = from.right - from.left, h = from.bottom - from.top;
        saved = surf_new(w, h, 16, NULL, 0);
        if (!saved)
            return FALSE;
        saved->rmask = src->rmask;
        saved->gmask = src->gmask;
        saved->bmask = src->bmask;
        begin(d);
        for (int y = 0; y < h; y++)
            memcpy(row(saved, y), row(src, from.top + y) + 2 * from.left, 2 * w);
        src = saved;
        sx -= from.left;
        sy -= from.top;
    }
    if (!stretch && src->gmask == d->s->gmask) {
        blit(d, dx, dy, dw, dh, src, d, sx, sy, sw, sh, rop);
        surf_free(saved);
        return TRUE;
    }
    if (!saved)
        begin(d);
    if (src->is_screen && !d->s->is_screen) {
        cursor_hide();
        drv_sync();
    }
    u32 code = rop >> 16 & 0xFF;
    struct brush_fill f;
    int with_brush = uses_brush(code);
    if (with_brush)
        prepare_brush(d, d->brush, &f);
    u8 order[RL_MAX];
    int reorder = (flags & SHARED_DIB) && d->eff.n > 1;
    if (reorder)
        dib_clip_order(&d->eff, order, flags & LOWER_CLIPS_FIRST);
    for (int i = 0; i < d->eff.n; i++) {
        RECT clip;
        if (rc_and(&clip, &to, &d->eff.r[reorder ? order[i] : i]))
            stretch16(d, &clip, dx, dy, dw, dh, src, sx, sy, sw, sh, code, with_brush ? &f : NULL, same, flags);
    }
    surf_free(saved);
    return TRUE;
}

/* A size change of at most one pixel on each axis uses ordinary blits.
 * Each reads the bitmap left by the preceding call, including the corner
 * when both dimensions grow. All component blits are unscaled. */
static BOOL blit_edges16(struct dc *d, int dx, int dy, int dw, int dh,
                         int sx, int sy, int sw, int sh, DWORD rop, int flags)
{
    int w = imin(sw, dw), h = imin(sh, dh);
    if (!blit16(d, dx, dy, w, h, d->s, sx, sy, w, h, rop, flags))
        return FALSE;
    if (dw > w && !blit16(d, dx + w, dy, 1, h, d->s, sx + w - 1, sy, 1, h, rop, flags))
        return FALSE;
    if (dh > h && !blit16(d, dx, dy + h, w, 1, d->s, sx, sy + h - 1, w, 1, rop, flags))
        return FALSE;
    if (dw > w && dh > h)
        return blit16(d, dx + w, dy + h, 1, 1, d->s, sx + w - 1, sy + h - 1, 1, 1, rop, flags);
    return TRUE;
}

/* A negative extent includes its starting pixel on the stretch path.
 * For StretchBlt alone, equal signed sizes use the BitBlt bounds. */
static int extent16(int *origin, int size, int stretch)
{
    if (size >= 0)
        return size;
    *origin += size + stretch;
    return (int)(0u - (u32)size);
}

static int standard16(struct surf *s)
{
    return s->bpp == 16 && (s->gmask == 0x03E0 || s->gmask == 0x07E0);
}

/* A raw DIB supplies pixels without a source DC. On SE the
 * 16-bit DIB path measures Y from the bottom in both storage orders. */
BOOL stretch_blit(struct dc *d, int dx, int dy, int dw, int dh, struct surf *src, struct dc *sdc,
                  int sx, int sy, int sw, int sh, DWORD rop)
{
    int dib = src && !sdc;
    int stretch = dw != sw || dh != sh;
    u32 code = rop >> 16 & 0xFF;
    if (src && (dib || stretch || src->gmask != d->s->gmask || (src == d->s && d->eff.n > 1)) &&
        uses_src(code) && ((standard16(src) && (standard16(d->s) || d->s->bpp >= 24)) ||
                           (standard16(d->s) && src->bpp >= 24))) {
        int mirror = ((dw < 0) != (sw < 0) ? MIRROR_X : 0) |
                     ((dh < 0) != (sh < 0) ? MIRROR_Y : 0);
        int positive = dw > 0 && dh > 0 && sw > 0 && sh > 0;
        /* StretchDIBits rejects a fully clipped destination before
         * negative extents move the right or bottom edge by one.
         * StretchBlt tests only the adjusted rectangle. */
        if (dib && (dw < 0 || dh < 0)) {
            RECT bounds;
            rl_box(&d->eff, &bounds);
            if ((dw < 0 && dx <= bounds.left) || (dh < 0 && dy <= bounds.top))
                return TRUE;
        }
        if (dib)
            sy = src->h - sy - sh;
        int include = dib || stretch;
        dw = extent16(&dx, dw, include);
        dh = extent16(&dy, dh, include);
        sw = extent16(&sx, sw, include);
        sh = extent16(&sy, sh, include);
        if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0)
            return TRUE;
        /* Positive raw copies take the packed path even at a one-pixel
         * change. Equal sizes still copy whole rows. */
        int packed = !mirror && src != d->s && src->gmask == d->s->gmask &&
                     code == 0xCC && d->stretch != HALFTONE;
        int simple = !mirror && iabs(dw - sw) <= 1 && iabs(dh - sh) <= 1 &&
                     !(dib && positive && packed && stretch);
        int flags = mirror | (simple ? COPY_EDGES : packed ? PACKED_COPY : 0);
        /* A raw pointer can name the selected DIB itself. SE preserves
         * the original for the raster sampler. Row and packed copies
         * instead read earlier writes, including across clip spans. */
        if (dib && src->gmask == d->s->gmask && src->bits == d->s->bits && src->pitch == d->s->pitch &&
            src->w == d->s->w && src->h == d->s->h) {
            src = d->s;
            if (simple || packed) {
                flags |= SHARED_DIB;
                if (simple ? (positive && !stretch) || dy > sy : positive)
                    flags |= LOWER_CLIPS_FIRST;
            }
        }
        if (src == d->s && stretch && simple)
            return blit_edges16(d, dx, dy, dw, dh, sx, sy, sw, sh, rop, flags);
        return blit16(d, dx, dy, dw, dh, src, sx, sy, sw, sh, rop, flags);
    }
    if (dib && src->pitch < 0)
        sy = src->h - sy - sh;
    blit(d, dx, dy, dw, dh, src, sdc, sx, sy, sw, sh, rop);
    return TRUE;
}

EXPORT BOOL WINAPI StretchBlt(HDC hd, int x, int y, int w, int h, HDC hs, int sx, int sy, int sw, int sh, DWORD rop)
{
    struct dc *d = dc_get(hd);
    if (!d)
        return FALSE;
    struct dc *s = dc_get(hs);
    if (!s && uses_src(rop >> 16 & 0xFF))
        return FALSE;
    MF(d, mf_blt(d, x, y, w, h, s ? hs : NULL, sx, sy, sw, sh, rop, sw != w || sh != h));
    int X = lx(d, x), Y = ly(d, y), SX = s ? lx(s, sx) : 0, SY = s ? ly(s, sy) : 0;
    int dw = lx(d, x + w) - X, dh = ly(d, y + h) - Y;
    int iw = s ? lx(s, sx + sw) - SX : sw, ih = s ? ly(s, sy + sh) - SY : sh;
    return stretch_blit(d, X, Y, dw, dh, s ? s->s : NULL, s, SX, SY, iw, ih, rop);
}

/* win98rw, for USER32's DrawIconEx: an icon at its own size, the mask
 * ANDed and the colour XORed in one pass, as the two blits would. Only
 * where both bitmaps are already in the surface's format (what
 * CreateIconFromResource makes for the screen) or the mask has 1 bit;
 * FALSE: the caller blits. */
EXPORT BOOL WINAPI W98RW_GdiDrawIcon(HDC h, int x, int y, HBITMAP color, HBITMAP mask)
{
    struct dc *d = dc_get(h);
    struct gobj *co = obj_get(color, O_BITMAP), *mo = obj_get(mask, O_BITMAP);
    if (!d || d->mf || !co || !mo)
        return FALSE;
    struct surf *ds = d->s, *c = co->u.bmp, *m = mo->u.bmp;
    int w = c->w, ht = c->h;
    if (!fast_dst(ds->bpp) || c->bpp != ds->bpp || m->w < w || m->h < ht || (m->bpp != 1 && m->bpp != ds->bpp))
        return FALSE;
    if (ds->bpp <= 8 ? !(c->pal_is_screen && ds->pal_is_screen && (m->bpp == 1 || m->pal_is_screen))
                     : c->gmask != ds->gmask || (m->bpp != 1 && m->gmask != ds->gmask))
        return FALSE;
    int X = lx(d, x), Y = ly(d, y);
    if (lx(d, x + w) - X != w || ly(d, y + ht) - Y != ht)
        return FALSE;                   /* a mapping mode that scales or mirrors */
    begin(d);
    u32 all = bpp_mask(ds->bpp);
    for (int i = 0; i < d->eff.n; i++) {
        RECT r, full;
        rc_set(&full, X, Y, X + w, Y + ht);
        if (!rc_and(&r, &d->eff.r[i], &full))
            continue;
        int a = r.left - X, n = r.right - r.left;
        for (int yy = r.top; yy < r.bottom; yy++) {
            const u8 *cr = row(c, yy - Y), *mr = row(m, yy - Y);
            u8 *q = row(ds, yy);
            if (ds->bpp == 8 && m->bpp == 1) {
                cr += a, q += r.left;
                for (int k = 0, sx = a; k < n; k++, sx++)
                    q[k] = (u8)(((mr[sx >> 3] << (sx & 7)) & 0x80 ? q[k] : 0) ^ cr[k]);
            } else if (ds->bpp == 8) {
                cr += a, mr += a, q += r.left;
                for (int k = 0; k < n; k++)
                    q[k] = (u8)((q[k] & mr[k]) ^ cr[k]);
            } else
                for (int k = 0; k < n; k++) {
                    int sx = a + k, dx = r.left + k;
                    u32 mv = m->bpp == 1 ? (mr[sx >> 3] >> (7 - (sx & 7)) & 1 ? all : 0)
                           : ds->bpp == 16 ? ((const u16 *)mr)[sx] : ((const u32 *)mr)[sx];
                    if (ds->bpp == 16)
                        ((u16 *)q)[dx] = (u16)((((u16 *)q)[dx] & mv) ^ ((const u16 *)cr)[sx]);
                    else
                        ((u32 *)q)[dx] = ((((u32 *)q)[dx] & mv) ^ ((const u32 *)cr)[sx]) & 0xFFFFFF;
                }
        }
    }
    return TRUE;
}

/* Windows 98 answers a BitBlt that worked with the number of rows, not
 * with TRUE (the 16-bit GDI's result comes back as it is): MechWarrior 2's
 * shell checks that its test blit of a 640x480 DIB section answered 480 */
EXPORT BOOL WINAPI BitBlt(HDC hd, int x, int y, int w, int h, HDC hs, int sx, int sy, DWORD rop)
{
    BOOL r = StretchBlt(hd, x, y, w, h, hs, sx, sy, w, h, rop);
    return r && h ? (h < 0 ? -h : h) : r;
}

EXPORT BOOL WINAPI MaskBlt(HDC hd, int x, int y, int w, int h, HDC hs, int sx, int sy, HBITMAP m, int mx, int my, DWORD rop)
{
    return BitBlt(hd, x, y, w, h, hs, sx, sy, rop & 0xFFFFFF);
}

/* Flood fill with the brush: FLOODFILLBORDER fills out to the colour c,
 * FLOODFILLSURFACE the area of colour c around the point; inside the
 * clipping region only. Scan line by scan line, with a mark per pixel so
 * a brush of the same colour does not fill forever. */
EXPORT BOOL WINAPI ExtFloodFill(HDC h, int x, int y, COLORREF c, UINT t)
{
    struct dc *d = dc_get(h);
    if (!d || (t != FLOODFILLBORDER && t != FLOODFILLSURFACE))
        return FALSE;
    MF4(d, MFO_EXTFLOODFILL, x, y, c, t);
    int X = lx(d, x), Y = ly(d, y);
    struct surf *sf = d->s;
    if (!rl_hit(&d->eff, X, Y) || X < 0 || Y < 0 || X >= sf->w || Y >= sf->h)
        return FALSE;
    begin(d);
    u32 key = px_color(sf, c);
    struct brush_fill f;
    prepare_brush(d, d->brush, &f);
    #define INSIDE(px, py) (rl_hit(&d->eff, px, py) && \
        ((px_get(sf, px, py) == key) == (t == FLOODFILLSURFACE)))
    if (!INSIDE(X, Y))
        return FALSE;
    u32 bytes = ((u32)sf->w * (u32)sf->h + 7) / 8;
    u8 *done = mem_alloc(bytes);
    struct { int x, y; } *st = mem_alloc_raw(4096 * sizeof *st);
    if (!done || !st) {
        mem_free(done);
        mem_free(st);
        return FALSE;
    }
    #define DONE(px, py) (done[((u32)(py) * (u32)sf->w + (u32)(px)) >> 3] & (1u << (((u32)(py) * (u32)sf->w + (u32)(px)) & 7)))
    #define MARK(px, py) (done[((u32)(py) * (u32)sf->w + (u32)(px)) >> 3] |= (u8)(1u << (((u32)(py) * (u32)sf->w + (u32)(px)) & 7)))
    int n = 0;
    st[n].x = X; st[n++].y = Y;
    while (n) {
        n--;
        int px = st[n].x, py = st[n].y;
        if (DONE(px, py) || !INSIDE(px, py))
            continue;
        int l = px, r = px;
        while (l > 0 && !DONE(l - 1, py) && INSIDE(l - 1, py))
            l--;
        while (r + 1 < sf->w && !DONE(r + 1, py) && INSIDE(r + 1, py))
            r++;
        for (int i = l; i <= r; i++)
            MARK(i, py);
        /* the rows above and below: one seed per run */
        for (int dy = -1; dy <= 1; dy += 2) {
            int ny = py + dy;
            if (ny < 0 || ny >= sf->h)
                continue;
            int in = 0;
            for (int i = l; i <= r; i++) {
                int ok = !DONE(i, ny) && INSIDE(i, ny);
                if (ok && !in && n < 4096) {
                    st[n].x = i; st[n++].y = ny;
                }
                in = ok;
            }
        }
        gdi_span(d, &f, l, r + 1, py);
    }
    #undef INSIDE
    #undef DONE
    #undef MARK
    mem_free(st);
    mem_free(done);
    return TRUE;
}
EXPORT BOOL WINAPI FloodFill(HDC h, int x, int y, COLORREF c) { return ExtFloodFill(h, x, y, c, FLOODFILLBORDER); }
/* escapes go to the display driver's Control when one is loaded (the
 * DirectDraw escapes, docs/cleanroom/ddhal.md); otherwise none is known */
EXPORT int WINAPI ExtEscape(HDC h, int code, int n, LPCSTR in, int no, LPSTR out)
{
    return drv_on ? drv_escape(code, n, in, no, out) : 0;
}
EXPORT int WINAPI Escape(HDC h, int code, int n, LPCSTR in, void *out) { return ExtEscape(h, code, n, in, 0, out); }
