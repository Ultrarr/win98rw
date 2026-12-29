/* MSIMG32.DLL for win98rw: AlphaBlend, TransparentBlt and GradientFill,
 * as docs/cleanroom/msimg32.md describes them.
 *
 * Everything goes through GDI32's documented calls. The pixels of a DIB
 * section of 16, 24 or 32 bits are used where they are; those of every
 * other surface are copied to a canvas, a small DIB section of the
 * process, in the surface's own format, a band of rows at a time, and the
 * result back with BitBlt, which clips it, takes the cursor away and finds
 * the palette's colours. The DLL is loaded into each process, so the two
 * canvases are the process's own and stay for its next call.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _GDI32_                         /* wingdi.h declares our exports as imports of ours otherwise */
#include "../lib/mini.h"

#define RUN static inline __attribute__((always_inline))

enum fmt { F_NONE, F555, F565, F24, F32, CUBE };
/* F_NONE: only GDI32 knows these pixels. CUBE: one byte a pixel, 36 red +
 * 6 green + blue with six levels of each. */

RUN int step(int fmt) { return fmt == F32 ? 4 : fmt == F24 ? 3 : fmt == CUBE ? 1 : 2; }   /* bytes of a pixel */

/* ------------------------------------------------------------ canvases */
#define BAND 16384                      /* pixels of a band, and of a canvas that is kept */
static struct canvas {
    HDC dc;
    HBITMAP bmp;
    u8 *bits;                           /* the top row */
    int fmt, w, h, pitch;
} canvases[2];                          /* of the source, of the destination */
static CRITICAL_SECTION lock;

static void canvas_free(struct canvas *c)
{
    if (c->dc)
        DeleteDC(c->dc);
    if (c->bmp)
        DeleteObject(c->bmp);
    memset(c, 0, sizeof *c);
}
static struct canvas *canvas_get(int which, int fmt, int w, int h)
{
    struct canvas *c = &canvases[which];
    if (c->bmp && c->fmt == fmt && c->w >= w && c->h >= h)
        return c;
    canvas_free(c);
    struct { BITMAPINFOHEADER h; DWORD mask[256]; } bi;
    memset(&bi, 0, sizeof bi.h);
    w = (w + 31) & ~31;
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = w;
    bi.h.biHeight = -h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)(step(fmt) * 8);
    if (fmt == F565) {
        bi.h.biCompression = BI_BITFIELDS;
        bi.mask[0] = 0xF800; bi.mask[1] = 0x7E0; bi.mask[2] = 0x1F;
    } else if (fmt == CUBE) {
        for (unsigned i = 0; i < 256; i++)
            bi.mask[i] = i < 216 ? i / 36 * 0x330000 + i / 6 % 6 * 0x3300 + i % 6 * 0x33 : 0;
    }
    c->dc = CreateCompatibleDC(NULL);
    c->bmp = c->dc ? CreateDIBSection(c->dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&c->bits, NULL, 0) : NULL;
    if (!c->bmp || !c->bits) {
        canvas_free(c);
        return NULL;
    }
    SelectObject(c->dc, c->bmp);
    c->fmt = fmt;
    c->w = w;
    c->h = h;
    c->pitch = w * step(fmt);
    return c;
}
static void canvas_done(void)           /* what a call needed beyond a band goes */
{
    for (int i = 0; i < 2; i++)
        if (canvases[i].w * canvases[i].h > BAND * 2)
            canvas_free(&canvases[i]);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        InitializeCriticalSection(&lock);
    } else if (why == DLL_PROCESS_DETACH && !r) {       /* FreeLibrary; at the process's end GDI32 cleans up */
        canvas_free(&canvases[0]);
        canvas_free(&canvases[1]);
        DeleteCriticalSection(&lock);
    }
    return TRUE;
}

/* ------------------------------------------------------ the two sides */
struct side {
    HDC dc;
    int saved;                          /* RestoreDC's number, 0: the mapping mode was MM_TEXT */
    int ox, oy;                         /* logical = device coordinate - these */
    int mem, bpp, fmt, w, h;            /* fmt also for the canvas of a surface without bits */
    u8 *bits;                           /* a DIB section's top row, else NULL */
    int pitch;
    DIBSECTION ds;                      /* of a memory DC */
};

/* 0 with the answer's error set: not a DC that has pixels */
static int side_open(struct side *s, HDC dc)
{
    s->dc = dc;
    s->saved = 0;
    s->bits = NULL;
    const DWORD t = GetObjectType(dc);
    if (t != OBJ_DC && t != OBJ_MEMDC) {
        if (!t)
            SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
    s->mem = t == OBJ_MEMDC;
    if (s->mem) {
        memset(&s->ds, 0, sizeof s->ds);
        GetObjectA(GetCurrentObject(dc, OBJ_BITMAP), sizeof s->ds, &s->ds);
        s->bpp = s->ds.dsBm.bmBitsPixel;
        s->w = s->ds.dsBm.bmWidth;
        s->h = s->ds.dsBm.bmHeight;
    } else {
        s->bpp = GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES);
        s->w = s->h = 0;
    }
    const int direct = s->mem && s->ds.dsBm.bmBits;
    const DWORD *m = s->ds.dsBitfields;
    const int fields = direct && s->ds.dsBmih.biCompression == BI_BITFIELDS;
    s->fmt = F_NONE;
    if (s->bpp == 32)
        s->fmt = !fields || (m[0] == 0xFF0000 && m[1] == 0xFF00 && m[2] == 0xFF) ? F32 : F_NONE;
    else if (s->bpp == 24)
        s->fmt = F24;
    else if (s->bpp == 16 && fields)
        s->fmt = m[1] == 0x7E0 && m[0] == 0xF800 ? F565 : m[1] == 0x3E0 && m[0] == 0x7C00 ? F555 : F_NONE;
    else if (s->bpp == 16)
        s->fmt = !direct && GetNearestColor(dc, RGB(0, 4, 0)) ? F565 : F555;
    if (direct && s->fmt) {
        s->pitch = s->ds.dsBm.bmWidthBytes;
        s->bits = s->ds.dsBm.bmBits;
        if (s->ds.dsBmih.biHeight > 0) {
            s->bits += (s->h - 1) * s->pitch;
            s->pitch = -s->pitch;
        }
    }
    return 1;
}
/* From here on the DC counts in pixels; r, its logical rectangle, becomes
 * one of device coordinates. A mapping that turns it over does not turn
 * the picture. */
static void side_text(struct side *s, RECT *r)
{
    LPtoDP(s->dc, (POINT *)r, 2);
    if (r->left > r->right) { const int t = r->left; r->left = r->right; r->right = t; }
    if (r->top > r->bottom) { const int t = r->top; r->top = r->bottom; r->bottom = t; }
    if (GetMapMode(s->dc) != MM_TEXT) {
        s->saved = SaveDC(s->dc);
        SetMapMode(s->dc, MM_TEXT);
        SetWindowOrgEx(s->dc, 0, 0, NULL);
        SetViewportOrgEx(s->dc, 0, 0, NULL);
    }
    POINT o = { 0, 0 };
    LPtoDP(s->dc, &o, 1);
    s->ox = o.x;
    s->oy = o.y;
}
static void side_close(struct side *s)
{
    if (s->saved)
        RestoreDC(s->dc, s->saved);
}
/* where the destination may change, of r; 0: nowhere */
static int side_clip(struct side *s, RECT *c, const RECT *r)
{
    RECT b;
    const int kind = GetClipBox(s->dc, &b);
    rc_off(&b, s->ox, s->oy);
    if (kind == ERROR || kind == NULLREGION || !rc_and(c, &b, r))
        return 0;
    if (kind != SIMPLEREGION)
        s->bits = NULL;                 /* BitBlt cuts the shape out */
    return 1;
}
static int canvas_fmt(const struct side *s) { return s->fmt == F555 || s->fmt == F565 ? s->fmt : F32; }

/* rows of pixels in memory */
struct rows { u8 *p; int pitch, fmt; };

/* the band y0..y1 of clip c of the destination, to be changed */
static struct canvas *band_open(const struct side *d, int fmt, struct rows *o, const RECT *c, int y0, int y1, int read)
{
    static struct canvas none;
    if (d->bits) {
        o->fmt = d->fmt;
        o->pitch = d->pitch;
        o->p = d->bits + y0 * d->pitch + c->left * step(d->fmt);
        return &none;
    }
    struct canvas *v = canvas_get(1, fmt, c->right - c->left, y1 - y0);
    if (!v)
        return NULL;
    if (read)
        BitBlt(v->dc, 0, 0, c->right - c->left, y1 - y0, d->dc, c->left - d->ox, y0 - d->oy, SRCCOPY);
    o->fmt = v->fmt;
    o->pitch = v->pitch;
    o->p = v->bits;
    return v;
}
static void band_close(const struct side *d, struct canvas *v, const RECT *c, int y0, int y1)
{
    if (v->dc)
        BitBlt(d->dc, c->left - d->ox, y0 - d->oy, c->right - c->left, y1 - y0, v->dc, 0, 0, SRCCOPY);
}
static int band_rows(const RECT *c) { return imax(BAND / (c->right - c->left), 1); }

/* ------------------------------------------------ the pictures' pixels */
RUN u32 load(const u8 *p, int fmt) { return fmt == F32 ? *(const u32 *)p : fmt == F24 ? *(const u16 *)p | (u32)p[2] << 16 : *(const u16 *)p; }
RUN void store(u8 *p, int fmt, u32 v)
{
    if (fmt == F32) {
        *(u32 *)p = v;
    } else {
        *(u16 *)p = (u16)v;
        if (fmt == F24)
            p[2] = (u8)(v >> 16);
    }
}
/* pixels of each format as 32 bits, the new low bits 0, and back */
RUN u32 widen(u32 v, int fmt)
{
    if (fmt == F565)
        return (v & 0xF800) << 8 | (v & 0x7E0) << 5 | (v & 0x1F) << 3;
    if (fmt == F555)
        return (v & 0x7C00) << 9 | (v & 0x3E0) << 6 | (v & 0x1F) << 3;
    return v;
}
RUN u32 narrow(u32 v, int fmt)
{
    if (fmt == F565)
        return (v >> 8 & 0xF800) | (v >> 5 & 0x7E0) | (v >> 3 & 0x1F);
    if (fmt == F555)
        return (v >> 9 & 0x7C00) | (v >> 6 & 0x3E0) | (v >> 3 & 0x1F);
    return v;
}

/* R(v) = v / 255, rounded, of two products at a time: bits 0-15 and 16-31 */
RUN u32 round2(u32 t)
{
    t += 0x800080;
    return (t + (t >> 8 & 0xFF00FF)) >> 8 & 0xFF00FF;
}
/* R(s * a + d * (255 - a)) of two channels: 255 d + a (s - d) is the same
 * sum in one multiplication, whatever its halves borrow on the way */
RUN u32 mix2(u32 s, u32 d, u32 a) { return round2((d << 8) - d + (s - d) * a); }
RUN u32 mix_const(u32 s, u32 d, u32 a) { return mix2(s & 0xFF00FF, d & 0xFF00FF, a) | mix2(s >> 8 & 0xFF00FF, d >> 8 & 0xFF00FF, a) << 8; }
/* Two pixels of the same 16-bit format: a becomes one of 0..31, and each
 * field (s a + d (31 - a)) / 31, rounded; six bits of green count a twice,
 * of 63. The sums stay below 1024 and 4096: blue in bits 0-9, red 10-19,
 * green 20-31. They are linear in the pixels' bits, so each byte of a
 * pixel has its part of them in a table, that of the last a and format. */
static struct { int a, fmt; u32 part[4][256]; } mix16;
static void mix16_for(u32 a, int fmt)
{
    if (mix16.a == (int)a && mix16.fmt == fmt)
        return;
    mix16.a = (int)a;
    mix16.fmt = fmt;
    const u32 k = (a * 31 + 130) / 255;
    const int six = fmt == F565;
    for (int i = 0; i < 4; i++) {           /* the source's low and high byte, the destination's */
        const u32 f = i < 2 ? k : 31 - k, g = six ? i < 2 ? 2 * k : 63 - 2 * k : f;
        u32 *t = mix16.part[i];
        t[0] = i ? 0 : 16 | 16 << 10 | (six ? 32u : 16u) << 20;
        for (int b = 0; b < 8; b++) {
            const int at = b + (i & 1) * 8;
            const u32 one = at < 5 ? f << at : at < 10 + six ? g << (at - 5) << 20 : at < 15 + six ? f << (at - 10 - six) << 10 : 0;
            for (int j = 0; j < 1 << b; j++)
                t[(1 << b) + j] = t[j] + one;
        }
    }
}
RUN u32 mix16_pixel(const u8 *s, const u8 *d, int fmt)
{
    u32 t = mix16.part[0][s[0]] + mix16.part[1][s[1]] + mix16.part[2][d[0]] + mix16.part[3][d[1]];
    const u32 g = t >> 20;
    t = (t + (t >> 5 & 0x7C1F)) >> 5;
    if (fmt == F565)
        return (t & 0x1F) | (t & 0x7C00) << 1 | (g + (g >> 6)) >> 6 << 5;
    return (t & 0x7C1F) | (g + (g >> 5)) >> 5 << 5;
}
RUN u32 add_cut(u32 a, u32 b)           /* sums of two channels, at most 255 */
{
    const u32 t = a + b, o = t & 0x1000100;
    return (t | (o - (o >> 8))) & 0xFF00FF;
}

RUN void blend_row(u8 *d, const u8 *s, int n, u32 a, int df, int sf)
{
    for (; n; n--, d += step(df), s += step(sf)) {
        if (df == sf && sf <= F565) {
            *(u16 *)d = (u16)mix16_pixel(s, d, sf);
            continue;
        }
        const u32 p = sf == F32 ? load(s, sf) : widen(load(s, sf), sf) | 0xFF000000;
        store(d, df, narrow(a == 255 ? p : mix_const(p, widen(load(d, df), df), a), df));
    }
}
/* s + R(d * (255 - the source's alpha)), each channel at most 255 */
RUN void over_row(u8 *d, const u8 *s, int n, u32 a, int df)
{
    for (; n; n--, d += step(df), s += 4) {
        u32 p = *(const u32 *)s;
        if (a != 255)
            p = round2((p & 0xFF00FF) * a) | round2((p >> 8 & 0xFF00FF) * a) << 8;
        const u32 k = ~p >> 24;
        if (k) {
            if (!p)
                continue;
            const u32 q = widen(load(d, df), df);
            const u32 o = (q >> 8 & 0xFF00FF) * k + 0x800080;
            const u32 r = round2((q & 0xFF00FF) * k) | ((o + (o >> 8 & 0xFF00FF)) & 0xFF00FF00), t = p + r;
            /* a channel above its alpha can go beyond 255: it carries into the next */
            if (__builtin_expect((p ^ r ^ t) & 0x1010100, 0))
                p = add_cut(p & 0xFF00FF, r & 0xFF00FF) | add_cut(p >> 8 & 0xFF00FF, r >> 8 & 0xFF00FF) << 8;
            else
                p = t;
        }
        store(d, df, narrow(p, df));
    }
}
RUN void key_row(u8 *d, const u8 *s, int n, u32 key, u32 mask, int df, int sf)
{
    for (; n; n--, d += step(df), s += step(sf)) {
        const u32 p = load(s, sf);
        if ((p & mask) != key)
            store(d, df, df == sf && df != F555 ? p : narrow(widen(p, sf), df));
    }
}
/* One loop for each pair of formats. */
#define PAIRS(X) switch (d->fmt * 8 + s->fmt) { \
    X(F555, F555) X(F555, F565) X(F555, F24) X(F555, F32) X(F565, F555) X(F565, F565) X(F565, F24) X(F565, F32) \
    X(F24, F555) X(F24, F565) X(F24, F24) X(F24, F32) X(F32, F555) X(F32, F565) X(F32, F24) X(F32, F32) }
#define EACH_ROW(call) for (; h > 0; h--, dp += d->pitch, sp += s->pitch) call; break;
static void blend_rows(const struct rows *d, const struct rows *s, int n, int h, u32 a, int px)
{
    u8 *dp = d->p;
    const u8 *sp = s->p;
    if (!px && d->fmt == s->fmt && s->fmt <= F565)
        mix16_for(a, s->fmt);
    if (px && a == 255)
        switch (d->fmt) {
        case F555: EACH_ROW(over_row(dp, sp, n, 255, F555))
        case F565: EACH_ROW(over_row(dp, sp, n, 255, F565))
        case F24: EACH_ROW(over_row(dp, sp, n, 255, F24))
        case F32: EACH_ROW(over_row(dp, sp, n, 255, F32))
        }
    else if (px)
        switch (d->fmt) {
        case F555: EACH_ROW(over_row(dp, sp, n, a, F555))
        case F565: EACH_ROW(over_row(dp, sp, n, a, F565))
        case F24: EACH_ROW(over_row(dp, sp, n, a, F24))
        case F32: EACH_ROW(over_row(dp, sp, n, a, F32))
        }
    else
#define X(df, sf) case df * 8 + sf: EACH_ROW(blend_row(dp, sp, n, a, df, sf))
        PAIRS(X)
#undef X
}
static void key_rows(const struct rows *d, const struct rows *s, int n, int h, u32 key, u32 mask)
{
    u8 *dp = d->p;
    const u8 *sp = s->p;
#define X(df, sf) case df * 8 + sf: EACH_ROW(key_row(dp, sp, n, key, mask, df, sf))
    PAIRS(X)
#undef X
}

/* ------------------------------------- AlphaBlend and TransparentBlt */
struct copy {
    struct side d, s;
    RECT dr, sr, c;                     /* device coordinates; c: what is drawn */
    int same;                           /* one surface is both */
};
static void copy_close(struct copy *k)
{
    side_close(&k->s);
    side_close(&k->d);
}
/* COPY_FAILS also when there is nothing to draw, unless only the clip
 * region leaves nothing */
enum { COPY_FAILS, COPY_DRAWS, COPY_HIDDEN };
static int copy_open(struct copy *k, HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, int sw, int sh)
{
    if (!side_open(&k->d, d) || !s || !side_open(&k->s, s))
        return COPY_FAILS;
    k->same = k->d.mem == k->s.mem && (!k->d.mem || GetCurrentObject(d, OBJ_BITMAP) == GetCurrentObject(s, OBJ_BITMAP));
    rc_set(&k->dr, x, y, x + w, y + h);
    rc_set(&k->sr, sx, sy, sx + sw, sy + sh);
    side_text(&k->d, &k->dr);
    side_text(&k->s, &k->sr);
    if (rc_empty(&k->dr) || rc_empty(&k->sr)
        || (k->s.mem && (k->sr.left < 0 || k->sr.top < 0 || k->sr.right > k->s.w || k->sr.bottom > k->s.h))
        || (k->d.mem && (k->dr.left >= k->d.w || k->dr.top >= k->d.h || k->dr.right <= 0 || k->dr.bottom <= 0))) {
        copy_close(k);
        return COPY_FAILS;
    }
    if (side_clip(&k->d, &k->c, &k->dr))
        return COPY_DRAWS;
    copy_close(k);
    return COPY_HIDDEN;
}
static int stretched(const struct copy *k)
{
    return k->dr.right - k->dr.left != k->sr.right - k->sr.left || k->dr.bottom - k->dr.top != k->sr.bottom - k->sr.top;
}
/* the source's pixels for c->left.., y0.. of the destination, drawn there on to */
static void source_draw(const struct copy *k, HDC to, int y0, int w, int h)
{
    const struct side *s = &k->s;
    const int x = k->dr.left - k->c.left, y = k->dr.top - y0;
    if (!stretched(k)) {
        BitBlt(to, 0, 0, w, h, s->dc, k->sr.left - x - s->ox, k->sr.top - y - s->oy, SRCCOPY);
        return;
    }
    SelectClipRgn(to, NULL);            /* the canvas can be larger than the band */
    IntersectClipRect(to, 0, 0, w, h);
    SetStretchBltMode(to, COLORONCOLOR);
    StretchBlt(to, x, y, k->dr.right - k->dr.left, k->dr.bottom - k->dr.top,
               s->dc, k->sr.left - s->ox, k->sr.top - s->oy, k->sr.right - k->sr.left, k->sr.bottom - k->sr.top, SRCCOPY);
    SelectClipRgn(to, NULL);
}
static int source_rows(const struct copy *k, struct rows *o, int y0, int y1, int opaque)
{
    const struct side *s = &k->s;
    if (s->bits && !k->same && !stretched(k)) {
        o->fmt = s->fmt;
        o->pitch = s->pitch;
        o->p = s->bits + (y0 - k->dr.top + k->sr.top) * s->pitch + (k->c.left - k->dr.left + k->sr.left) * step(s->fmt);
        return 1;
    }
    const int w = k->c.right - k->c.left;
    struct canvas *v = canvas_get(0, canvas_fmt(s), w, y1 - y0);
    if (!v)
        return 0;
    source_draw(k, v->dc, y0, w, y1 - y0);
    o->fmt = v->fmt;
    o->pitch = v->pitch;
    o->p = v->bits;
    if (k->d.bpp == 32 && s->bpp != 32 && v->fmt == F32 && opaque)     /* these have no fourth byte: it counts as 255 */
        for (int y = 0; y < y1 - y0; y++)
            for (int x = 0; x < w; x++)
                v->bits[y * v->pitch + x * 4 + 3] = 0xFF;
    return 1;
}
/* key: TransparentBlt's, of a source pixel under mask; else a and px */
static BOOL copy_bands(struct copy *k, int keyed, u32 key, u32 mask, u32 a, int px)
{
    const RECT *c = &k->c;
    /* a surface drawn on itself is read whole before it changes */
    const int n = k->same ? c->bottom - c->top : band_rows(c);
    for (int y = c->top; y < c->bottom; y += n) {
        const int e = imin(y + n, c->bottom);
        struct rows d, s;
        struct canvas *v;
        if (!source_rows(k, &s, y, e, !keyed) || !(v = band_open(&k->d, canvas_fmt(&k->d), &d, c, y, e, 1)))
            return FALSE;
        if (keyed)
            key_rows(&d, &s, c->right - c->left, e - y, key, mask);
        else
            blend_rows(&d, &s, c->right - c->left, e - y, a, px);
        band_close(&k->d, v, c, y, e);
    }
    return TRUE;
}

EXPORT BOOL WINAPI AlphaBlend(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, int sw, int sh, BLENDFUNCTION f)
{
    struct copy k;
    if (f.BlendOp != AC_SRC_OVER || f.BlendFlags || f.AlphaFormat > AC_SRC_ALPHA || w < 0 || h < 0 || sw < 0 || sh < 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    const int can = copy_open(&k, d, x, y, w, h, s, sx, sy, sw, sh);
    if (can != COPY_DRAWS)
        return can == COPY_HIDDEN;
    BOOL ok = TRUE;
    if (f.AlphaFormat && k.s.bpp != 32) {
        SetLastError(ERROR_INVALID_PARAMETER);
        ok = FALSE;
    } else if (f.SourceConstantAlpha) {
        EnterCriticalSection(&lock);
        ok = copy_bands(&k, 0, 0, 0, f.SourceConstantAlpha, f.AlphaFormat);
        canvas_done();
        LeaveCriticalSection(&lock);
    }
    copy_close(&k);
    return ok;
}

/* The pixels of a destination of 1, 4 or 8 bits that show the key keep
 * their very index, so the rows are put together from three copies in its
 * own format: raw pixels, whatever the palette is. */
struct raw { HDC dc; HBITMAP bmp; HGDIOBJ old; u8 *bits; int pitch; };
static void raw_free(struct raw *r)
{
    if (r->dc) {
        SelectObject(r->dc, r->old);
        DeleteDC(r->dc);
    }
    if (r->bmp)
        DeleteObject(r->bmp);
    mem_free(r->bits);
}
static int raw_make(struct raw *r, const struct side *d, int w, int h)
{
    const HDC like = d->dc;
    memset(r, 0, sizeof *r);
    r->pitch = (w * d->bpp + 15) / 16 * 2;
    r->dc = CreateCompatibleDC(like);
    if (d->mem && d->ds.dsBm.bmBits) {          /* a DIB section with the same colours */
        struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
        memset(&bi, 0, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = w;
        bi.h.biHeight = -h;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = (WORD)d->bpp;
        GetDIBColorTable(like, 0, 1u << d->bpp, bi.c);
        void *bits;
        r->bmp = CreateDIBSection(like, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &bits, NULL, 0);
    } else {
        r->bmp = CreateCompatibleBitmap(like, w, h);
    }
    r->bits = mem_alloc_raw((unsigned)(r->pitch * h));
    if (!r->dc || !r->bmp || !r->bits)
        return 0;
    r->old = SelectObject(r->dc, r->bmp);
    SelectPalette(r->dc, GetCurrentObject(like, OBJ_PAL), TRUE);
    return 1;
}
/* the destination's own pixels to one, and what was drawn in the other */
static void raw_get(struct raw *to, struct raw *from, const struct side *d, const RECT *c, int y, int w, int h)
{
    BitBlt(to->dc, 0, 0, w, h, d->dc, c->left - d->ox, y - d->oy, SRCCOPY);
    GetBitmapBits(from->bmp, from->pitch * h, from->bits);
    GetBitmapBits(to->bmp, to->pitch * h, to->bits);
}
static void raw_put(struct raw *to, const struct side *d, const RECT *c, int y, int w, int h)
{
    SetBitmapBits(to->bmp, (DWORD)(to->pitch * h), to->bits);
    BitBlt(d->dc, c->left - d->ox, y - d->oy, w, h, to->dc, 0, 0, SRCCOPY);
}
RUN void raw_point(struct raw *to, const struct raw *from, int x, int y, int bpp)
{
    const int at = y * to->pitch + (x * bpp >> 3);
    const u8 m = (u8)(((1 << bpp) - 1) << (8 - bpp - (x * bpp & 7)));
    if (bpp == 8)
        to->bits[at] = from->bits[at];
    else
        to->bits[at] = (u8)((to->bits[at] & ~m) | (from->bits[at] & m));
}
static BOOL key_indices(struct copy *k, u32 key, u32 mask)
{
    const RECT *c = &k->c;
    const int w = c->right - c->left, bpp = k->d.bpp, n = k->same ? c->bottom - c->top : band_rows(c);
    BOOL ok = TRUE;
    for (int y = c->top; ok && y < c->bottom; y += n) {
        const int h = imin(n, c->bottom - y);
        struct raw to = { 0 }, from = { 0 };
        struct rows s;
        ok = source_rows(k, &s, y, y + h, 0) && raw_make(&to, &k->d, w, h) && raw_make(&from, &k->d, w, h);
        if (ok) {
            source_draw(k, from.dc, y, w, h);
            raw_get(&to, &from, &k->d, c, y, w, h);
            for (int i = 0; i < h; i++) {
                const u8 *sp = s.p + i * s.pitch;
                for (int x = 0; x < w; x++, sp += step(s.fmt))
                    if ((load(sp, s.fmt) & mask) != key)
                        raw_point(&to, &from, x, i, bpp);
            }
            raw_put(&to, &k->d, c, y, w, h);
        }
        raw_free(&to);
        raw_free(&from);
    }
    return ok;
}

/* the channel at a bit of a colour without its lowest low bits, rounded
 * down as SetPixel does (docs/cleanroom/colours.md) */
static u32 key16(u32 color, int at, int low)
{
    const u32 v = color >> at & 0xFF, half = 1u << (low - 1);
    return (v < half ? 0 : v - half) >> low;
}
EXPORT BOOL WINAPI TransparentBlt(HDC d, int x, int y, int w, int h, HDC s, int sx, int sy, int sw, int sh, UINT color)
{
    struct copy k;
    if (w < 0 || h < 0 || sw < 0 || sh < 0)
        return FALSE;
    const int can = copy_open(&k, d, x, y, w, h, s, sx, sy, sw, sh);
    if (can != COPY_DRAWS)
        return can == COPY_HIDDEN;
    /* the colour as the source's pixels have it */
    const int f = canvas_fmt(&k.s);
    if (color >> 24 == 1 || k.s.bpp <= 8)
        color = GetNearestColor(s, color);
    u32 key = key16(color, 0, 3) << (f == F565 ? 11 : 10) | key16(color, 8, f == F565 ? 2 : 3) << 5 | key16(color, 16, 3);
    if (f == F32)
        key = (color & 0xFF) << 16 | (color & 0xFF00) | (color >> 16 & 0xFF);
    const u32 mask = f == F32 ? 0xFFFFFF : f == F565 ? 0xFFFF : 0x7FFF;
    EnterCriticalSection(&lock);
    BOOL ok = k.d.bpp <= 8 ? key_indices(&k, key & mask, mask) : copy_bands(&k, 1, key & mask, mask, 0, 0);
    canvas_done();
    LeaveCriticalSection(&lock);
    copy_close(&k);
    return ok;
}

/* ------------------------------------------------------- GradientFill */

/* a quotient rounded down */
static s64 floor_div(s64 a, s64 b)
{
    if (b < 0) {
        a = -a;
        b = -b;
    }
    const s64 q = a / b;
    return a % b < 0 ? q - 1 : q;
}

/* What a colour of 16-bit channels is on the point x, y of a window or bitmap. At 16
 * bits a 4 x 4 pattern is added, at 8 and less each channel is one of six
 * levels by an 8 x 8 pattern and GDI32 finds the palette's colour. */
static const u8 dither4[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
static const u8 dither8[8][8] = {
    { 4, 36, 12, 44, 6, 38, 14, 46 }, { 52, 20, 60, 28, 54, 22, 62, 30 }, { 8, 40, 0, 32, 10, 42, 2, 34 }, { 56, 24, 48, 16, 58, 26, 50, 18 },
    { 7, 39, 15, 47, 5, 37, 13, 45 }, { 55, 23, 63, 31, 53, 21, 61, 29 }, { 11, 43, 3, 35, 9, 41, 1, 33 }, { 59, 27, 51, 19, 57, 25, 49, 17 } };

struct color { u32 r, g, b, a; };       /* channels in bits 16-31 or 15-30 */
/* What a 16-bit channel v and the 4 x 4 pattern's M become, shifted to its
 * place in a pixel: (v + 128 M) / 2048, or (v + 64 M) / 1024 for the six
 * bits of green, but not above the field. Only the upper bits of v count. */
static struct { int fmt; u16 r[528], g[1040], b[528]; } fields;
/* The same for the cube: v / 256 in 64ths of a level's 51, and what that
 * and the 8 x 8 pattern's M are for each channel. */
static struct { u16 part[256]; u8 r[384], g[384], b[384]; } levels;
static void fields_for(int fmt)
{
    if (fmt == CUBE && !levels.b[383]) {
        for (int i = 0; i < 256; i++)
            levels.part[i] = (u16)(i * 64 / 51);
        for (int i = 0; i < 384; i++) {
            const int v = imin(i >> 6, 5);
            levels.r[i] = (u8)(v * 36);
            levels.g[i] = (u8)(v * 6);
            levels.b[i] = (u8)v;
        }
    }
    if ((fmt != F565 && fmt != F555) || fields.fmt == fmt)
        return;
    fields.fmt = fmt;
    const int six = fmt == F565;
    for (int i = 0; i < 528; i++) {
        const int v = imin(i >> 4, 31);
        fields.r[i] = (u16)(v << (10 + six));
        fields.b[i] = (u16)v;
    }
    for (int i = 0; i < (six ? 1040 : 528); i++)
        fields.g[i] = (u16)(imin(i >> 4, six ? 63 : 31) << 5);
}
RUN void span(u8 *p, int n, struct color c, const struct color *by, int sh, const u32 *t, int how)
{
    for (int i = 0; i < n; i++, p += step(how)) {
        if (how == F565 || how == F555) {
            const u32 m = t[i & 3];
            *(u16 *)p = (u16)(fields.r[(c.r >> (sh + 7)) + m] | fields.g[(c.g >> (sh + (how == F565 ? 6 : 7))) + m] | fields.b[(c.b >> (sh + 7)) + m]);
        } else if (how == CUBE) {
            const u32 m = t[i & 7];
            *p = (u8)(levels.r[levels.part[c.r >> (sh + 8)] + m] + levels.g[levels.part[c.g >> (sh + 8)] + m] + levels.b[levels.part[c.b >> (sh + 8)] + m]);
        } else {
            store(p, how, (how == F32 ? (c.a >> (sh + 8)) << 24 : 0) | (c.r >> (sh + 8)) << 16 | (c.g >> sh & 0xFF00) | c.b >> (sh + 8));
        }
        c.r += by->r;
        c.g += by->g;
        c.b += by->b;
        if (how == F32)
            c.a += by->a;
    }
}
static void pattern(u32 t[8], int how, int x, int y)
{
    for (int i = 0; i < 8; i++)
        t[i] = how == CUBE ? dither8[y & 7][(x + i) & 7] : dither4[y & 3][(x + i) & 3];
}
static void draw_span(u8 *p, int n, const struct color *c, const struct color *by, int sh, int how, int x, int y)
{
    u32 t[8];
    if (how != F24 && how != F32)
        pattern(t, how, x, y);
    fields_for(how);
    switch (how) {
    case F555: span(p, n, *c, by, sh, t, F555); break;
    case F565: span(p, n, *c, by, sh, t, F565); break;
    case F24: span(p, n, *c, by, sh, t, F24); break;
    case F32: span(p, n, *c, by, sh, t, F32); break;
    case CUBE: span(p, n, *c, by, sh, t, CUBE); break;
    }
}
static void row_copy(u8 *d, const u8 *s, int n)
{
    int c = n >> 2;
    __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(c) : : "memory");
    for (n &= 3; n; n--)
        *d++ = *s++;
}

struct fill {
    struct side d;
    int mapped;                         /* the mapping mode is not MM_TEXT */
};
static u32 channel(const TRIVERTEX *v, int i) { return (&v->Red)[i]; }

/* the steps of a channel from a to b in n points, and its value at the
 * i-th, 16.16; the last can fall short of 0 by the step's rounding */
static void ramp(u32 *at, u32 *by, u32 a, u32 b, int n, int i)
{
    s64 st = floor_div(((s64)b - a) << 16, n);
    if (((s64)a << 16) + st * (n - 1) < 0)
        st++;
    *by = (u32)st;
    *at = (a << 16) + (u32)st * (u32)i;
}
/* after a shape's points are mapped, the DC counts in pixels until side_close */
static void fill_text(struct fill *f)
{
    if (f->mapped) {
        RECT r = { 0, 0, 0, 0 };
        side_text(&f->d, &r);
    }
}
static BOOL fill_rect(struct fill *f, const TRIVERTEX *a, const TRIVERTEX *b, int down)
{
    /* sorted before they are mapped: a mapping that turns the axis over
     * leaves nothing to draw, as on Windows 98 */
    RECT r = { imin(a->x, b->x), imin(a->y, b->y), imax(a->x, b->x), imax(a->y, b->y) }, c;
    if (down ? a->y > b->y : a->x > b->x) {
        const TRIVERTEX *t = a;
        a = b;
        b = t;
    }
    LPtoDP(f->d.dc, (POINT *)&r, 2);
    if (rc_empty(&r))
        return TRUE;
    fill_text(f);
    if (!side_clip(&f->d, &c, &r))
        return TRUE;
    struct color at, by;
    const struct color still = { 0, 0, 0, 0 };
    for (int i = 0; i < 4; i++)
        ramp((u32 *)&at + i, (u32 *)&by + i, channel(a, i), channel(b, i), down ? r.bottom - r.top : r.right - r.left, down ? c.top - r.top : c.left - r.left);
    const int w = c.right - c.left, n = f->d.bits ? c.bottom - c.top : band_rows(&c);
    const int how = f->d.bits ? f->d.fmt : f->d.bpp > 8 ? canvas_fmt(&f->d) : CUBE, period = how == F565 || how == F555 ? 4 : how == CUBE ? 8 : 1;
    /* rows that repeat: across, all of one phase of the pattern */
    for (int y = c.top; y < c.bottom; y += n) {
        const int e = imin(y + n, c.bottom);
        struct rows o;
        struct canvas *v = band_open(&f->d, how, &o, &c, y, e, 0);
        if (!v)
            return FALSE;
        u8 *q = o.p;
        for (int i = y; i < e; i++, q += o.pitch) {
            if (!down && i - y >= period) {
                row_copy(q, q - period * o.pitch, w * step(o.fmt));
                continue;
            }
            /* down, a row repeats its first points: whole patterns, and whole words */
            const int m = down ? imin(w, how == CUBE ? 8 : how == F32 ? 1 : 4) : w;
            draw_span(q, m, &at, down ? &still : &by, 16, how, c.left, i);
            if (m < w)
                row_copy(q + m * step(o.fmt), q, (w - m) * step(o.fmt));       /* what it copies it reads again */
            if (down) {
                at.r += by.r; at.g += by.g; at.b += by.b; at.a += by.a;
            }
        }
        band_close(&f->d, v, &c, y, e);
    }
    return TRUE;
}

/* An edge: the first point at or right of it in each row, x + (rem + ..)/dy */
struct edge { int x, rem, dy, step, frac; };
static void edge_start(struct edge *e, const POINT *a, const POINT *b, int y)       /* a above b */
{
    const int dx = b->x - a->x;
    e->dy = b->y - a->y;
    const s64 n = (s64)dx * (y - a->y) + e->dy - 1;
    const s64 q = floor_div(n, e->dy);
    e->x = a->x + (int)q;
    e->rem = (int)(n - q * e->dy);
    e->step = (int)floor_div(dx, e->dy);
    e->frac = dx - e->step * e->dy;
}
static inline void edge_down(struct edge *e)
{
    e->x += e->step;
    if ((e->rem += e->frac) >= e->dy) {
        e->rem -= e->dy;
        e->x++;
    }
}
#define FAR_OUT (1 << 27)                   /* coordinates beyond this do not fit the sums */
/* A canvas of CUBE pixels goes to a destination of 8 bits and less without
 * those that are NOTHING: there it keeps its own index. */
#define NOTHING 255
static BOOL cube_put(const struct side *d, const struct canvas *v, const RECT *c, int y, int h)
{
    const int w = c->right - c->left;
    struct raw to = { 0 }, from = { 0 };
    const BOOL ok = raw_make(&to, d, w, h) && raw_make(&from, d, w, h);
    if (ok) {
        BitBlt(from.dc, 0, 0, w, h, v->dc, 0, 0, SRCCOPY);
        raw_get(&to, &from, d, c, y, w, h);
        for (int i = 0; i < h; i++) {
            const u8 *p = v->bits + i * v->pitch;
            int a = 0, b = w;               /* a triangle has one span in each row */
            while (a < b && p[a] == NOTHING)
                a++;
            while (b > a && p[b - 1] == NOTHING)
                b--;
            if (d->bpp == 8)
                row_copy(to.bits + i * to.pitch + a, from.bits + i * from.pitch + a, b - a);
            else
                for (; a < b; a++)
                    raw_point(&to, &from, a, i, d->bpp);
        }
        raw_put(&to, d, c, y, w, h);
    }
    raw_free(&to);
    raw_free(&from);
    return ok;
}
static u32 in_range(u32 v) { return v >> 31 ? v >= 0xC0000000u ? 0 : 0x7FFFFFFF : v; }
static BOOL fill_triangle(struct fill *f, const TRIVERTEX *v0, const TRIVERTEX *v1, const TRIVERTEX *v2)
{
    const TRIVERTEX *v[3] = { v0, v1, v2 };
    POINT p[3];
    for (int i = 0; i < 3; i++) {
        p[i].x = v[i]->x;
        p[i].y = v[i]->y;
    }
    LPtoDP(f->d.dc, p, 3);
    for (int i = 0; i < 3; i++)
        if (p[i].x < -FAR_OUT || p[i].x > FAR_OUT || p[i].y < -FAR_OUT || p[i].y > FAR_OUT)
            return FALSE;
    /* from the top down */
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2 - i; j++)
            if (p[j].y > p[j + 1].y) {
                const POINT t = p[j]; p[j] = p[j + 1]; p[j + 1] = t;
                const TRIVERTEX *u = v[j]; v[j] = v[j + 1]; v[j + 1] = u;
            }
    const s64 x1 = p[1].x - p[0].x, y1 = p[1].y - p[0].y, x2 = p[2].x - p[0].x, y2 = p[2].y - p[0].y, area = x1 * y2 - x2 * y1;
    RECT r = { imin(p[0].x, imin(p[1].x, p[2].x)), p[0].y, imax(p[0].x, imax(p[1].x, p[2].x)), p[2].y }, c;
    if (!area)
        return TRUE;
    fill_text(f);
    if (!side_clip(&f->d, &c, &r))
        return TRUE;
    /* The channels' plane. The values inside are 0..65535; 15 bits of
     * fraction fill 31, and what goes over between is lost again. A
     * sixteenth more makes up for the slopes' rounding. */
    struct color o, dx, dy;
    for (int i = 0; i < 4; i++) {
        const s64 a = channel(v[0], i), c1 = channel(v[1], i) - a, c2 = channel(v[2], i) - a;
        const u32 sx = (u32)floor_div(((c1 * y2 - c2 * y1) << 16) + area, area * 2), sy = (u32)floor_div(((c2 * x1 - c1 * x2) << 16) + area, area * 2);
        ((u32 *)&dx)[i] = sx;
        ((u32 *)&dy)[i] = sy;
        ((u32 *)&o)[i] = ((u32)a << 15) + 2048 + sy * (u32)(c.top - p[0].y) - sx * (u32)p[0].x;
    }
    struct edge longer, shorter = { 0 };
    edge_start(&longer, &p[0], &p[2], c.top);
    const int left = area > 0;          /* the long edge is the left one */
    int part = -1;
    const int how = f->d.bits ? f->d.fmt : f->d.bpp > 8 ? canvas_fmt(&f->d) : CUBE;
    const int n = band_rows(&c);
    for (int y = c.top; y < c.bottom; y += n) {
        const int e = imin(y + n, c.bottom);
        struct rows q;
        struct canvas *cv = band_open(&f->d, how, &q, &c, y, e, how != CUBE);
        if (!cv)
            return FALSE;
        if (how == CUBE)
            memset(cv->bits, NOTHING, (unsigned)(cv->pitch * (e - y)));
        for (int i = y; i < e; i++, q.p += q.pitch) {
            const int now = i >= p[1].y;
            if (now != part) {
                part = now;
                edge_start(&shorter, &p[now], &p[now + 1], i);
            }
            const int l = imax(left ? longer.x : shorter.x, c.left), g = imin(left ? shorter.x : longer.x, c.right);
            if (l < g) {
                struct color at;
                for (int k = 0; k < 4; k++)
                    ((u32 *)&at)[k] = ((u32 *)&o)[k] + ((u32 *)&dx)[k] * (u32)l;
                /* rounded slopes can leave the range of the colours far from the first corner */
                struct color by = dx;
                for (int k = 0; k < 4; k++) {
                    u32 *a = (u32 *)&at + k, *b = (u32 *)&by + k;
                    const u32 last = *a + *b * (u32)(g - l - 1);
                    if ((int)(*a | last) < 0) {
                        *a = in_range(*a);
                        *b = g - l > 1 ? (u32)((int)(in_range(last) - *a) / (g - l - 1)) : 0;
                    }
                }
                draw_span(q.p + (l - c.left) * step(q.fmt), g - l, &at, &by, 15, how, l, i);
            }
            edge_down(&longer);
            edge_down(&shorter);
            for (int k = 0; k < 4; k++)
                ((u32 *)&o)[k] += ((u32 *)&dy)[k];
        }
        if (how != CUBE)
            band_close(&f->d, cv, &c, y, e);
        else if (!cube_put(&f->d, cv, &c, y, e - y))
            return FALSE;
    }
    return TRUE;
}

EXPORT BOOL WINAPI GradientFill(HDC d, PTRIVERTEX v, ULONG nv, PVOID mesh, ULONG n, ULONG mode)
{
    struct fill f;
    const DWORD type = GetObjectType(d);
    if (mode > GRADIENT_FILL_TRIANGLE || (!mesh && n) || (type != OBJ_DC && type != OBJ_MEMDC) || !side_open(&f.d, d))
        return FALSE;
    if (!v || nv < 2)
        return TRUE;
    /* a fault must not leave the lock taken */
    const ULONG bytes = mode == GRADIENT_FILL_TRIANGLE ? sizeof(GRADIENT_TRIANGLE) : sizeof(GRADIENT_RECT);
    if (nv > ~0u / sizeof *v || n > ~0u / bytes || IsBadReadPtr(v, nv * sizeof *v) || IsBadReadPtr(mesh, n * bytes))
        return FALSE;
    RECT none = { 0, 0, 0, 0 };
    f.mapped = GetMapMode(d) != MM_TEXT;
    if (!f.mapped)
        side_text(&f.d, &none);
    u8 *bits = f.d.bits;
    BOOL ok = TRUE;
    const ULONG *m = mesh;
    const int each = mode == GRADIENT_FILL_TRIANGLE ? 3 : 2;
    EnterCriticalSection(&lock);
    for (ULONG i = 0; ok && i < n; i++, m += each) {
        if (m[0] >= nv || m[1] >= nv || (each == 3 && m[2] >= nv)) {
            ok = each == 3;             /* a rectangle without its points fails, a triangle is left out */
            continue;
        }
        f.d.bits = bits;
        ok = each == 3 ? fill_triangle(&f, &v[m[0]], &v[m[1]], &v[m[2]]) : fill_rect(&f, &v[m[0]], &v[m[1]], mode == GRADIENT_FILL_RECT_V);
        side_close(&f.d);
        f.d.saved = 0;
    }
    canvas_done();
    LeaveCriticalSection(&lock);
    return ok;
}

/* DLL's own business on Windows 98: a switch for its DirectDraw path, and
 * the start the loader does */
EXPORT void WINAPI vSetDdrawflag(void) { }
EXPORT BOOL WINAPI DllInitialize(HINSTANCE h, DWORD why, LPVOID r) { return TRUE; }
