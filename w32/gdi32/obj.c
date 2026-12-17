/* GDI32.DLL for win98rw: objects (pens, brushes, fonts, bitmaps, palettes,
 * regions), device contexts and their state, clipping, device caps.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

struct dyntab obj_tab = DYNTAB_INIT(struct gobj, MAX_OBJ);
int obj_top;
static HGDIOBJ stocks[STOCK_LAST + 1];

/* handles are small numbers like those of Windows 98 (16-bit values) */
#define H2I(h) ((((u32)(h)) - 0x1000) >> 2)
#define I2H(i) ((HGDIOBJ)(0x1000 + ((u32)(i) << 2)))

struct gobj *obj_get(HGDIOBJ h, int type)
{
    u32 i = H2I(h);
    if ((u32)h < 0x1000 || ((u32)h & 3) || i >= obj_tab.cap || objs[i].type == O_FREE)
        return NULL;
    if (type && objs[i].type != type && !(type == O_DC && objs[i].type == O_MEMDC))
        return NULL;
    return &objs[i];
}

/* no slot below this one is free: a new object takes the lowest free
 * slot without looking at the used ones before it */
static int obj_low = 1;

HGDIOBJ obj_new(int type)
{
    u32 i = (u32)obj_low;
    while (i < obj_tab.cap && objs[i].type != O_FREE)
        i++;
    if (i >= obj_tab.cap && !dyntab_grow(&obj_tab, i + 1)) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    memset(&objs[i], 0, sizeof objs[i]);
    objs[i].type = (u8)type;
    obj_low = (int)i + 1;
    if (obj_low > obj_top)
        obj_top = obj_low;
    return I2H(i);
}

void obj_free(struct gobj *o)
{
    o->type = O_FREE;
    if (o - objs < obj_low)
        obj_low = (int)(o - objs);
}

/* width: logical (0 draws one pixel); wy: what GetObject gives as
 * lopnWidth.y; ext: ExtCreatePen's type, end cap and join */
static HPEN new_pen(int style, int width, COLORREF c, int wy, DWORD ext)
{
    HGDIOBJ h = obj_new(O_PEN);
    if (h) {
        struct pen *p = &obj_get(h, 0)->u.pen;
        p->style = style & PS_STYLE_MASK; p->width = width; p->color = c;
        p->wy = wy; p->ext = ext;
    }
    return h;
}

static HBRUSH new_brush(int style, COLORREF c, int hatch, HBITMAP pat)
{
    HGDIOBJ h = obj_new(O_BRUSH);
    if (h) {
        struct brush *b = &obj_get(h, 0)->u.brush;
        b->style = style; b->color = c; b->hatch = hatch; b->pattern = pat;
    }
    return h;
}

static void font_fit(struct font *f)
{
    f->face = font_match(&f->lf);
    f->sface = NULL;
    f->sh = 0;
    f->bold = f->lf.lfWeight >= FW_SEMIBOLD && f->face->weight < FW_SEMIBOLD;
}

static HFONT new_font(const LOGFONTA *lf)
{
    HGDIOBJ h = obj_new(O_FONT);
    if (h) {
        struct font *f = &obj_get(h, 0)->u.font;
        f->lf = *lf;
        font_fit(f);
    }
    return h;
}

static void make_stock(void)
{
    if (stocks[WHITE_BRUSH])
        return;
    stocks[WHITE_BRUSH] = new_brush(BS_SOLID, RGB(255, 255, 255), 0, NULL);
    stocks[LTGRAY_BRUSH] = new_brush(BS_SOLID, RGB(192, 192, 192), 0, NULL);
    stocks[GRAY_BRUSH] = new_brush(BS_SOLID, RGB(128, 128, 128), 0, NULL);
    stocks[DKGRAY_BRUSH] = new_brush(BS_SOLID, RGB(64, 64, 64), 0, NULL);
    stocks[BLACK_BRUSH] = new_brush(BS_SOLID, RGB(0, 0, 0), 0, NULL);
    stocks[NULL_BRUSH] = new_brush(BS_NULL, 0, 0, NULL);
    stocks[WHITE_PEN] = new_pen(PS_SOLID, 0, RGB(255, 255, 255), 0, 0);
    stocks[BLACK_PEN] = new_pen(PS_SOLID, 0, RGB(0, 0, 0), 0, 0);
    stocks[NULL_PEN] = new_pen(PS_NULL, 0, 0, 0, 0);
    LOGFONTA lf;
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = 16; lf.lfWeight = FW_BOLD; lf.lfCharSet = ANSI_CHARSET;
    lf.lfPitchAndFamily = VARIABLE_PITCH | FF_SWISS;
    memcpy(lf.lfFaceName, "System", 7);
    stocks[SYSTEM_FONT] = new_font(&lf);
    lf.lfWeight = FW_NORMAL; lf.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    memcpy(lf.lfFaceName, "Terminal", 9);
    lf.lfCharSet = OEM_CHARSET;
    stocks[OEM_FIXED_FONT] = new_font(&lf);
    lf.lfCharSet = ANSI_CHARSET;
    memcpy(lf.lfFaceName, "Courier", 8);
    stocks[ANSI_FIXED_FONT] = new_font(&lf);
    stocks[SYSTEM_FIXED_FONT] = new_font(&lf);
    lf.lfPitchAndFamily = VARIABLE_PITCH | FF_SWISS;
    memcpy(lf.lfFaceName, "MS Sans Serif", 14);
    stocks[ANSI_VAR_FONT] = new_font(&lf);
    stocks[DEVICE_DEFAULT_FONT] = new_font(&lf);
    lf.lfHeight = -11;
    stocks[DEFAULT_GUI_FONT] = new_font(&lf);
    HGDIOBJ p = obj_new(O_PAL);
    struct gpal *gp = mem_alloc(sizeof *gp);
    obj_get(p, 0)->u.pal = gp;
    gp->n = 20;
    for (int i = 0; i < 20; i++) {
        int k = i < 10 ? i : 236 + i;
        gp->e[i].peRed = screen_pal[k].rgbRed;
        gp->e[i].peGreen = screen_pal[k].rgbGreen;
        gp->e[i].peBlue = screen_pal[k].rgbBlue;
    }
    stocks[DEFAULT_PALETTE] = p;
    for (int i = 0; i <= STOCK_LAST; i++)
        if (stocks[i])
            obj_get(stocks[i], 0)->stock = 1;
}

HGDIOBJ stock(int i) { make_stock(); return stocks[i]; }

EXPORT HGDIOBJ WINAPI GetStockObject(int i)
{
    if (i < 0 || i > STOCK_LAST)
        return NULL;
    disp_init();
    make_stock();
    return stocks[i];
}

/* ------------------------------------------------------------ creation */

EXPORT HPEN WINAPI CreatePen(int style, int width, COLORREF c) { return new_pen(style, width, c, 0, 0); }
EXPORT HPEN WINAPI CreatePenIndirect(const LOGPEN *l) { return new_pen((int)l->lopnStyle, l->lopnWidth.x, l->lopnColor, 0, 0); }
/* As on Windows 98: no PS_USERSTYLE, PS_ALTERNATE or styles past them,
 * and no hatched brush. A cosmetic pen is one pixel whatever the width;
 * a geometric one reads back its width in both lopnWidth fields. */
EXPORT HPEN WINAPI ExtCreatePen(DWORD style, DWORD width, const LOGBRUSH *lb, DWORD n, const DWORD *st)
{
    DWORD s = style & PS_STYLE_MASK;
    if (!lb || s == PS_USERSTYLE || s > PS_USERSTYLE || lb->lbStyle == BS_HATCHED)
        return NULL;
    int w = (style & PS_GEOMETRIC) ? (int)width : 0;
    return new_pen((int)s, w, lb->lbColor, w, style & ~PS_STYLE_MASK);
}
EXPORT HBRUSH WINAPI CreateSolidBrush(COLORREF c) { return new_brush(BS_SOLID, c, 0, NULL); }
/* hatches past HS_DIAGCROSS, up to HS_API_MAX, give a solid brush */
EXPORT HBRUSH WINAPI CreateHatchBrush(int hatch, COLORREF c)
{
    if (hatch < 0 || hatch >= 12)
        return NULL;
    if (hatch > HS_DIAGCROSS)
        return new_brush(BS_SOLID, c, 0, NULL);
    return new_brush(BS_HATCHED, c, hatch, NULL);
}
/* Windows keeps a copy of a pattern brush's bitmap: a program may delete
 * or change the bitmap once the brush is made */
static HBRUSH pattern_copy(HBITMAP b)
{
    struct gobj *o = obj_get(b, O_BITMAP);
    if (!o || !o->u.bmp)
        return NULL;
    struct surf *s = o->u.bmp;
    HBITMAP c = CreateBitmap(s->w, s->h, 1, (UINT)s->bpp, NULL);
    struct gobj *co = obj_get(c, O_BITMAP);
    if (!co || !co->u.bmp || co->u.bmp->bpp != s->bpp) {
        if (c)
            DeleteObject(c);
        return NULL;
    }
    struct surf *d = co->u.bmp;
    int n = (s->w * s->bpp + 7) / 8;
    for (int y = 0; y < s->h; y++)
        memcpy(d->bits + y * d->pitch, s->bits + y * s->pitch, (unsigned)n);
    d->npal = s->npal;
    memcpy(d->pal, s->pal, sizeof d->pal);
    d->pal_is_screen = s->pal_is_screen;
    d->rmask = s->rmask; d->gmask = s->gmask; d->bmask = s->bmask;
    HBRUSH h = new_brush(BS_PATTERN, 0, 0, c);
    if (!h) {
        DeleteObject(c);
        return NULL;
    }
    obj_get(h, O_BRUSH)->u.brush.own = 1;
    return h;
}
EXPORT HBRUSH WINAPI CreatePatternBrush(HBITMAP b) { return pattern_copy(b); }
EXPORT HBRUSH WINAPI CreateDIBPatternBrush(HGLOBAL g, UINT u);
EXPORT HBRUSH WINAPI CreateBrushIndirect(const LOGBRUSH *l)
{
    if (!l)
        return NULL;
    switch (l->lbStyle) {
    case BS_HATCHED:
        return CreateHatchBrush((int)l->lbHatch, l->lbColor);
    case BS_SOLID:
    case BS_NULL:
        return new_brush((int)l->lbStyle, l->lbColor, (int)l->lbHatch, NULL);
    case BS_PATTERN:
    case BS_PATTERN8X8:
        return pattern_copy((HBITMAP)l->lbHatch);
    case BS_DIBPATTERN:             /* lbColor: DIB_RGB_COLORS or DIB_PAL_COLORS */
        return CreateDIBPatternBrush((HGLOBAL)l->lbHatch, l->lbColor);
    case BS_DIBPATTERNPT:
        return CreateDIBPatternBrushPt((const void *)l->lbHatch, l->lbColor);
    }
    return NULL;                    /* BS_DIBPATTERN8X8, BS_MONOPATTERN, BS_INDEXED... */
}
/* a packed DIB (header, colours, bits) as a pattern: the brush keeps
 * its own bitmap made from it */
EXPORT HBRUSH WINAPI CreateDIBPatternBrushPt(const void *p, UINT u)
{
    const BITMAPINFO *bi = p;
    if (!bi || bi->bmiHeader.biSize < sizeof(BITMAPCOREHEADER) || u > DIB_PAL_COLORS + 1) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    const BITMAPINFOHEADER *h = &bi->bmiHeader;
    if (h->biSize >= sizeof(BITMAPINFOHEADER) && (h->biCompression == BI_RLE8 || h->biCompression == BI_RLE4))
        return NULL;                /* a pattern is not compressed */
    u32 ncol = h->biClrUsed ? h->biClrUsed : h->biBitCount <= 8 ? 1u << h->biBitCount : 0;
    u32 off = h->biSize + ncol * (u == DIB_PAL_COLORS ? 2 : 4);
    if (h->biCompression == BI_BITFIELDS && h->biSize == sizeof(BITMAPINFOHEADER))
        off += 12;
    HDC dc = CreateCompatibleDC(NULL);     /* the screen's format */
    HBITMAP bm = CreateDIBitmap(dc, h, CBM_INIT, (const u8 *)p + off, bi, u);
    DeleteDC(dc);
    if (!bm)
        return NULL;
    HBRUSH b = new_brush(BS_PATTERN, 0, 0, bm);
    if (!b) {
        DeleteObject(bm);
        return NULL;
    }
    obj_get(b, 0)->u.brush.own = 1;
    return b;
}
EXPORT HBRUSH WINAPI CreateDIBPatternBrush(HGLOBAL g, UINT u)
{
    HBRUSH b = CreateDIBPatternBrushPt(GlobalLock(g), u);
    GlobalUnlock(g);
    return b;
}
EXPORT HFONT WINAPI CreateFontIndirectA(const LOGFONTA *lf) { disp_init(); return new_font(lf); }
EXPORT HFONT WINAPI CreateFontA(int h, int w, int esc, int ori, int weight, DWORD it, DWORD ul, DWORD so,
                                DWORD cs, DWORD op, DWORD cp, DWORD q, DWORD pf, LPCSTR face)
{
    LOGFONTA lf;
    memset(&lf, 0, sizeof lf);
    lf.lfHeight = h; lf.lfWidth = w; lf.lfEscapement = esc; lf.lfOrientation = ori;
    lf.lfWeight = weight; lf.lfItalic = (BYTE)it; lf.lfUnderline = (BYTE)ul; lf.lfStrikeOut = (BYTE)so;
    lf.lfCharSet = (BYTE)cs; lf.lfOutPrecision = (BYTE)op; lf.lfClipPrecision = (BYTE)cp;
    lf.lfQuality = (BYTE)q; lf.lfPitchAndFamily = (BYTE)pf;
    if (face)
        strncpy_(lf.lfFaceName, face, LF_FACESIZE);
    return CreateFontIndirectA(&lf);
}

EXPORT HPALETTE WINAPI CreatePalette(const LOGPALETTE *lp)
{
    if (!lp || lp->palNumEntries > 256)
        return NULL;
    HGDIOBJ h = obj_new(O_PAL);
    if (!h)
        return NULL;
    struct gpal *p = mem_alloc(sizeof *p);
    p->n = lp->palNumEntries;
    memcpy(p->e, lp->palPalEntry, (unsigned)p->n * sizeof p->e[0]);
    obj_get(h, 0)->u.pal = p;
    return h;
}

/* Windows 98's halftone colours, measured with GetPaletteEntries.
 * The two end groups include greys and UI colours. The middle 204
 * entries give the order in a 6 by 6 by 6 cube, red varying fastest.
 * This order is visible both to indexed images and to palette lookup. */
static void halftone_entries(UINT first, UINT n, PALETTEENTRY *entries)
{
    static const PALETTEENTRY low[] = {
        { 4, 4, 4, 0 }, { 8, 8, 8, 0 }, { 12, 12, 12, 0 },
        { 17, 17, 17, 0 }, { 22, 22, 22, 0 }, { 28, 28, 28, 0 },
        { 34, 34, 34, 0 }, { 41, 41, 41, 0 }, { 85, 85, 85, 0 },
        { 77, 77, 77, 0 }, { 66, 66, 66, 0 }, { 57, 57, 57, 0 },
        { 255, 124, 128, 0 }, { 255, 80, 80, 0 }, { 214, 0, 147, 0 },
        { 204, 236, 255, 0 }, { 239, 214, 198, 0 }, { 231, 231, 214, 0 },
        { 173, 169, 144, 0 },
    };
    static const BYTE cube[] = {
          1,   2,   3,   4,   6,   7,   8,   9,  10,  11,  12,  13,
         14,  15,  16,  17,  18,  19,  20,  21,  22,  23,  24,  25,
         26,  27,  28,  29,  32,  33,  34,  36,  37,  38,  39,  40,
         41,  42,  43,  44,  45,  46,  47,  48,  49,  50,  51,  52,
         53,  54,  55,  56,  57,  58,  59,  60,  61,  62,  63,  64,
         65,  67,  68,  69,  70,  71,  72,  73,  74,  75,  76,  77,
         78,  79,  80,  81,  82,  83,  84,  85,  86,  87,  88,  90,
         91,  92,  93,  94,  95,  96,  97,  99, 100, 101, 102, 103,
        105, 106, 149, 184, 126, 117, 111, 112, 108, 115, 110, 118,
        113, 120, 121, 116, 123, 124, 119, 127, 128, 129, 130, 131,
        132, 133,  98, 135, 136, 137, 138, 139, 134, 141, 142, 143,
        144, 109, 146, 147, 148, 114, 151, 152, 153, 154, 155, 156,
        157, 122, 159, 160, 125, 162, 163, 164, 165, 166, 167, 168,
        169, 170, 171, 172, 173, 174, 175, 140, 177, 178, 179, 145,
        182, 183, 150, 187, 188, 189, 190, 191, 192, 193, 158, 195,
        196, 161, 198, 199, 200, 201, 202, 203, 204, 205, 206, 207,
        208, 209, 211, 176, 213, 214,  89, 104, 107, 194, 197, 212,
    };
    static const PALETTEENTRY high[] = {
        { 165, 0, 33, 0 }, { 95, 95, 95, 0 }, { 119, 119, 119, 0 },
        { 134, 134, 134, 0 }, { 150, 150, 150, 0 }, { 203, 203, 203, 0 },
        { 178, 178, 178, 0 }, { 215, 215, 215, 0 }, { 221, 221, 221, 0 },
        { 227, 227, 227, 0 }, { 234, 234, 234, 0 }, { 241, 241, 241, 0 },
        { 248, 248, 248, 0 },
    };
    PALETTEENTRY st[20];
    GetPaletteEntries(GetStockObject(DEFAULT_PALETTE), 0, 20, st);
    for (UINT i = first; i < first + n; i++, entries++) {
        if (i < 10)
            *entries = st[i];
        else if (i < 29)
            *entries = low[i - 10];
        else if (i < 233) {
            int v = cube[i - 29];
            *entries = (PALETTEENTRY){ (v % 6) * 51, (v / 6 % 6) * 51, (v / 36) * 51, 0 };
        } else if (i < 246)
            *entries = high[i - 233];
        else
            *entries = st[i - 236];
        if (i >= 10 && i < 246)
            entries->peFlags = PC_NOCOLLAPSE;
    }
}

/* A DIB section has its own colour table even on an indexed desktop.
 * A null DC asks for the full halftone palette at either depth. */
static int indexed_dc(const struct dc *d)
{
    return screen.bpp == 8 && !d->s->is_dib;
}

EXPORT HPALETTE WINAPI CreateHalftonePalette(HDC dc)
{
    struct dc *d = dc_get(dc);
    if (d && !indexed_dc(d))
        return GetStockObject(DEFAULT_PALETTE);
    struct { WORD ver, n; PALETTEENTRY e[256]; } lp;
    lp.ver = 0x300;
    lp.n = 256;
    halftone_entries(0, 256, lp.e);
    return CreatePalette((LOGPALETTE *)&lp);
}

/* ------------------------------------------------------------- regions */

static struct rl *rgn(HRGN h)
{
    struct gobj *o = obj_get(h, O_RGN);
    return o ? o->u.rgn : NULL;
}

static int rgn_kind(const struct rl *l)
{
    return !l->n ? NULLREGION : l->n == 1 ? SIMPLEREGION : COMPLEXREGION;
}

EXPORT HRGN WINAPI CreateRectRgn(int l, int t, int r, int b)
{
    HGDIOBJ h = obj_new(O_RGN);
    if (!h)
        return NULL;
    struct rl *x = mem_alloc_raw(sizeof *x);    /* rl_set: only the rectangles in use matter */
    if (!x) {
        obj_free(obj_get(h, 0));
        return NULL;
    }
    RECT rc;
    rc_set(&rc, imin(l, r), imin(t, b), imax(l, r), imax(t, b));
    rl_set(x, &rc);
    obj_get(h, 0)->u.rgn = x;
    return h;
}
EXPORT HRGN WINAPI CreateRectRgnIndirect(const RECT *r) { return CreateRectRgn(r->left, r->top, r->right, r->bottom); }
EXPORT HRGN WINAPI CreateEllipticRgn(int l, int t, int r, int b) { return CreateRectRgn(l, t, r, b); }
EXPORT HRGN WINAPI CreateRoundRectRgn(int l, int t, int r, int b, int w, int h) { return CreateRectRgn(l, t, r, b); }
EXPORT BOOL WINAPI SetRectRgn(HRGN h, int l, int t, int r, int b)
{
    struct rl *x = rgn(h);
    if (!x)
        return FALSE;
    RECT rc;
    rc_set(&rc, imin(l, r), imin(t, b), imax(l, r), imax(t, b));
    rl_set(x, &rc);
    return TRUE;
}

EXPORT int WINAPI CombineRgn(HRGN d, HRGN a, HRGN b, int mode)
{
    struct rl *xd = rgn(d), *xa = rgn(a), *xb = rgn(b);
    if (!xd || !xa || (mode != RGN_COPY && !xb))
        return ERROR;
    struct rl r;
    rl_copy(&r, xa);
    switch (mode) {
    case RGN_AND: rl_and_rl(&r, xb); break;
    case RGN_OR: rl_add(&r, xb); break;
    case RGN_DIFF: for (int i = 0; i < xb->n; i++) rl_sub(&r, &xb->r[i]); break;
    case RGN_XOR: {
        struct rl t;
        rl_copy(&t, xb);
        for (int i = 0; i < xa->n; i++) rl_sub(&t, &xa->r[i]);
        for (int i = 0; i < xb->n; i++) rl_sub(&r, &xb->r[i]);
        rl_add(&r, &t);
        break;
    }
    case RGN_COPY: break;
    default: return ERROR;
    }
    rl_copy(xd, &r);
    return rgn_kind(xd);
}
EXPORT int WINAPI OffsetRgn(HRGN h, int dx, int dy) { struct rl *x = rgn(h); if (!x) return ERROR; rl_off(x, dx, dy); return rgn_kind(x); }
EXPORT int WINAPI GetRgnBox(HRGN h, RECT *r) { struct rl *x = rgn(h); if (!x) return ERROR; rl_box(x, r); return rgn_kind(x); }
EXPORT BOOL WINAPI PtInRegion(HRGN h, int x, int y) { struct rl *l = rgn(h); return l && rl_hit(l, x, y); }
EXPORT BOOL WINAPI RectInRegion(HRGN h, const RECT *r)
{
    struct rl *l = rgn(h);
    if (!l)
        return FALSE;
    for (int i = 0; i < l->n; i++) {
        RECT x;
        if (rc_and(&x, &l->r[i], r))
            return TRUE;
    }
    return FALSE;
}
EXPORT BOOL WINAPI EqualRgn(HRGN a, HRGN b)
{
    struct rl *x = rgn(a), *y = rgn(b);
    if (!x || !y)
        return FALSE;
    struct rl t;
    rl_copy(&t, x);
    for (int i = 0; i < y->n; i++) rl_sub(&t, &y->r[i]);
    if (t.n) return FALSE;
    rl_copy(&t, y);
    for (int i = 0; i < x->n; i++) rl_sub(&t, &x->r[i]);
    return !t.n;
}

/* USER32 reads update regions through this */
EXPORT int WINAPI W98RW_GdiRgnRects(HRGN h, RECT *out, int max)
{
    struct rl *l = rgn(h);
    if (!l)
        return -1;
    int n = imin(l->n, max);
    memcpy(out, l->r, (unsigned)n * sizeof *out);
    return l->n;
}

/* ------------------------------------------------------- device contexts */

static const volatile u32 *vis_gen;     /* USER32's count of window changes */
static void (WINAPI *vis_refresh)(HDC h, HWND hwnd, int client, const RECT *clip);

struct dc *dc_get(HDC h)
{
    struct gobj *o = obj_get(h, O_DC);
    struct dc *d = o ? o->u.dc : NULL;
    if (d && d->vis_track && vis_gen && d->vis_gen != *vis_gen) {
        d->vis_gen = *vis_gen;          /* before: the refresh comes back here */
        vis_refresh(h, d->hwnd, d->vis_client, d->vis_has_clip ? &d->vis_clip : NULL);
    }
    return d;
}

void dc_update(struct dc *d)
{
    rl_copy(&d->eff, &d->vis);
    if (d->has_clip) {
        struct rl c;
        rl_copy(&c, &d->clip);
        rl_off(&c, d->org_x, d->org_y);
        rl_and_rl(&d->eff, &c);
    }
}

/* A DC is mostly its three lists of rectangles, which are filled as far
 * as they are used: only what is before them is zeroed, and a few freed
 * DCs are kept for the next GetDC or BeginPaint (there is one of those
 * per message that paints). */
#define DC_SPARE 4
static struct dc *dc_spare[DC_SPARE];
static int dc_nspare;

static void dc_copy(struct dc *d, const struct dc *s)
{
    memcpy(d, s, __builtin_offsetof(struct dc, vis));
    rl_copy(&d->vis, &s->vis);
    rl_copy(&d->clip, &s->clip);
    rl_copy(&d->eff, &s->eff);
}

static struct dc *dc_alloc(void)
{
    struct dc *d = dc_nspare ? dc_spare[--dc_nspare] : mem_alloc_raw(sizeof *d);
    if (!d)
        return NULL;
    memset(d, 0, __builtin_offsetof(struct dc, vis));
    d->vis.n = d->clip.n = d->eff.n = 0;
    return d;
}

static void dc_defaults(struct dc *d)
{
    d->pen = stock(BLACK_PEN);
    d->brush = stock(WHITE_BRUSH);
    d->font = stock(SYSTEM_FONT);
    d->pal = stock(DEFAULT_PALETTE);
    d->text = RGB(0, 0, 0);
    d->bk = RGB(255, 255, 255);
    d->bkmode = OPAQUE;
    d->rop2 = R2_COPYPEN;
    d->align = TA_LEFT | TA_TOP;
    d->stretch = BLACKONWHITE;
    d->mapmode = MM_TEXT;
    d->wex = d->wey = d->vex = d->vey = 1;
    d->polyfill = ALTERNATE;
}

static HDC dc_new(struct surf *s, int type)
{
    disp_init();
    make_stock();
    HGDIOBJ h = obj_new(type);
    if (!h)
        return NULL;
    struct dc *d = dc_alloc();
    if (!d) {
        obj_free(obj_get(h, 0));
        return NULL;
    }
    obj_get(h, 0)->u.dc = d;
    d->self = h;
    d->s = s;
    dc_defaults(d);
    RECT r;
    rc_set(&r, 0, 0, s->w, s->h);
    rl_set(&d->vis, &r);
    dc_update(d);
    return h;
}

EXPORT HDC WINAPI CreateDCA(LPCSTR drv, LPCSTR dev, LPCSTR out, const DEVMODEA *dm)
{
    disp_init();
    return dc_new(&screen, O_DC);
}
EXPORT HDC WINAPI CreateICA(LPCSTR drv, LPCSTR dev, LPCSTR out, const DEVMODEA *dm) { return CreateDCA(drv, dev, out, dm); }

static struct surf *mono1x1;

EXPORT HDC WINAPI CreateCompatibleDC(HDC h)
{
    if (!mono1x1)
        mono1x1 = surf_new(1, 1, 1, NULL, 0);
    HDC n = dc_new(mono1x1, O_MEMDC);
    if (!n)
        return NULL;
    struct dc *d = dc_get(n);
    HGDIOBJ b = obj_new(O_BITMAP);
    obj_get(b, 0)->u.bmp = mono1x1;
    obj_get(b, 0)->stock = 1;
    d->bitmap = d->def_bitmap = b;
    return n;
}

EXPORT BOOL WINAPI DeleteDC(HDC h)
{
    struct gobj *o = obj_get(h, O_DC);
    if (!o)
        return FALSE;
    struct dc *d = o->u.dc;
    if (d->mf)
        mf_dc_deleted(d);
    path_free(d);
    while (d->save_next) {
        struct dc *n = d->save_next;
        d->save_next = n->save_next;
        mem_free(n);
    }
    if (d->def_bitmap)
        obj_free(obj_get(d->def_bitmap, 0));
    if (dc_nspare < DC_SPARE)
        dc_spare[dc_nspare++] = d;
    else
        mem_free(d);
    obj_free(o);
    return TRUE;
}

/* USER32: a DC on the screen with its visible region (screen coordinates)
 * and the position of its (0,0) */
EXPORT HDC WINAPI W98RW_GdiScreenDC(HWND hwnd)
{
    HDC h = CreateDCA("DISPLAY", NULL, NULL, NULL);
    struct dc *d = dc_get(h);
    if (d)
        d->hwnd = hwnd;
    return h;
}

EXPORT void WINAPI W98RW_GdiSetVis(HDC h, int org_x, int org_y, const RECT *r, int n)
{
    struct dc *d = dc_get(h);
    if (!d)
        return;
    d->org_x = org_x;
    d->org_y = org_y;
    d->vis.n = 0;
    for (int i = 0; i < n && i < RL_MAX; i++)
        d->vis.r[d->vis.n++] = r[i];
    RECT all;
    rc_set(&all, 0, 0, d->s->w, d->s->h);
    rl_and(&d->vis, &all);
    dc_update(d);
}

EXPORT void WINAPI W98RW_GdiResetDC(HDC h)
{
    struct dc *d = dc_get(h);
    if (!d)
        return;
    dc_defaults(d);
    d->vp_x = d->vp_y = d->win_x = d->win_y = 0;
    d->has_clip = 0;
    d->cur.x = d->cur.y = 0;
    d->extra = 0;
    dc_update(d);
}

EXPORT HWND WINAPI W98RW_GdiDCWindow(HDC h) { struct dc *d = dc_get(h); return d ? d->hwnd : NULL; }

/* USER32: where its count of window changes is, and what recomputes a
 * window DC's visible part (it calls W98RW_GdiSetVis) */
EXPORT void WINAPI W98RW_GdiVisHook(const volatile u32 *gen, void (WINAPI *refresh)(HDC, HWND, int, const RECT *))
{
    vis_refresh = refresh;
    vis_gen = gen;
}

/* USER32: whether a window is the foreground window or inside it */
static BOOL (WINAPI *in_foreground)(HWND);
EXPORT void WINAPI W98RW_GdiForegroundHook(BOOL (WINAPI *fn)(HWND)) { in_foreground = fn; }

/* the DC of a window (client area or whole window) follows the window
 * from now on; clip (screen coordinates) stays part of it */
EXPORT void WINAPI W98RW_GdiTrackVis(HDC h, int client, const RECT *clip)
{
    struct gobj *o = obj_get(h, O_DC);
    struct dc *d = o ? o->u.dc : NULL;
    if (!d)
        return;
    d->vis_track = 1;
    d->vis_client = client;
    d->vis_has_clip = clip != NULL;
    if (clip)
        d->vis_clip = *clip;
    d->vis_gen = vis_gen ? *vis_gen : 0;
}

EXPORT HGDIOBJ WINAPI SelectObject(HDC h, HGDIOBJ o)
{
    struct dc *d = dc_get(h);
    struct gobj *g = obj_get(o, 0);
    if (!d || !g)
        return NULL;
    HGDIOBJ old = NULL;
    if (d->mf) {
        if (g->type == O_BITMAP)
            return NULL;            /* a metafile DC takes no bitmap */
        mf_select(d, o);
    }
    switch (g->type) {
    case O_PEN: old = d->pen; d->pen = o; break;
    case O_BRUSH: old = d->brush; d->brush = o; break;
    case O_FONT: old = d->font; d->font = o; break;
    case O_BITMAP:
        if (!d->def_bitmap)             /* only memory DCs take bitmaps */
            return NULL;
        old = d->bitmap; d->bitmap = o; d->s = g->u.bmp;
        {
            RECT r;
            rc_set(&r, 0, 0, d->s->w, d->s->h);
            rl_set(&d->vis, &r);
            dc_update(d);
        }
        break;
    case O_RGN:
        return (HGDIOBJ)(u32)SelectClipRgn(h, o);
    default:
        return NULL;
    }
    return old;
}

EXPORT BOOL WINAPI DeleteObject(HGDIOBJ h)
{
    struct gobj *o = obj_get(h, 0);
    if (!o || o->type == O_DC || o->type == O_MEMDC || o->type == O_EMF || o->type == O_WMF)
        return FALSE;
    if (o->stock)
        return TRUE;
    mf_deleted(h);
    switch (o->type) {
    case O_BITMAP: surf_free(o->u.bmp); break;
    case O_BRUSH:
        if (o->u.brush.own && o->u.brush.pattern)
            DeleteObject(o->u.brush.pattern);
        break;
    case O_PAL: mem_free(o->u.pal->map15); mem_free(o->u.pal); break;
    case O_RGN: mem_free(o->u.rgn); break;
    }
    obj_free(o);
    return TRUE;
}

EXPORT DWORD WINAPI GetObjectType(HGDIOBJ h)
{
    struct gobj *o = obj_get(h, 0);
    if (!o)
        return 0;
    switch (o->type) {
    case O_PEN: return OBJ_PEN;
    case O_BRUSH: return OBJ_BRUSH;
    case O_FONT: return OBJ_FONT;
    case O_BITMAP: return OBJ_BITMAP;
    case O_PAL: return OBJ_PAL;
    case O_RGN: return OBJ_REGION;
    case O_DC:
    case O_MEMDC:
        if (o->u.dc->mf)
            return mf_is_wmf(o->u.dc) ? OBJ_METADC : OBJ_ENHMETADC;
        return o->type == O_DC ? OBJ_DC : OBJ_MEMDC;
    case O_EMF: return OBJ_ENHMETAFILE;
    case O_WMF: return OBJ_METAFILE;
    }
    return 0;
}

EXPORT HGDIOBJ WINAPI GetCurrentObject(HDC h, UINT t)
{
    struct dc *d = dc_get(h);
    if (!d)
        return NULL;
    switch (t) {
    case OBJ_PEN: return d->pen;
    case OBJ_BRUSH: return d->brush;
    case OBJ_FONT: return d->font;
    case OBJ_BITMAP: return d->bitmap;
    case OBJ_PAL: return d->pal;
    }
    return NULL;
}

EXPORT int WINAPI GetObjectA(HGDIOBJ h, int n, void *out)
{
    struct gobj *o = obj_get(h, 0);
    if (!o)
        return 0;
    /* a buffer that cannot be written: 0, as on Windows 98 (no fault) */
    if (out && (n < 0 || IsBadWritePtr(out, n ? (UINT_PTR)n : 1)))
        return 0;
    switch (o->type) {
    case O_PEN: {
        LOGPEN l;
        l.lopnStyle = (UINT)o->u.pen.style; l.lopnWidth.x = o->u.pen.width; l.lopnWidth.y = o->u.pen.wy; l.lopnColor = o->u.pen.color;
        if (!out) return sizeof l;
        memcpy(out, &l, (unsigned)imin(n, sizeof l));
        return imin(n, sizeof l);
    }
    case O_BRUSH: {
        LOGBRUSH l;
        l.lbStyle = (UINT)o->u.brush.style; l.lbColor = o->u.brush.color;
        l.lbHatch = o->u.brush.style == BS_PATTERN ? (ULONG_PTR)o->u.brush.pattern : (ULONG_PTR)o->u.brush.hatch;
        if (!out) return sizeof l;
        memcpy(out, &l, (unsigned)imin(n, sizeof l));
        return imin(n, sizeof l);
    }
    case O_FONT:
        if (!out) return sizeof(LOGFONTA);
        memcpy(out, &o->u.font.lf, (unsigned)imin(n, sizeof(LOGFONTA)));
        return imin(n, sizeof(LOGFONTA));
    case O_PAL:
        if (out && n >= 2) *(WORD *)out = (WORD)o->u.pal->n;
        return 2;
    case O_BITMAP: {
        struct surf *s = o->u.bmp;
        DIBSECTION ds;
        memset(&ds, 0, sizeof ds);
        ds.dsBm.bmWidth = s->w; ds.dsBm.bmHeight = s->h;
        ds.dsBm.bmWidthBytes = ((s->w * s->bpp + 15) / 16) * 2;
        ds.dsBm.bmPlanes = 1; ds.dsBm.bmBitsPixel = (WORD)s->bpp;
        if (s->is_dib) {
            ds.dsBm.bmWidthBytes = iabs(s->pitch);
            ds.dsBm.bmBits = s->pitch < 0 ? s->bits + (s->h - 1) * s->pitch : s->bits;
            ds.dsBmih = s->bih;
            ds.dsBitfields[0] = s->rmask; ds.dsBitfields[1] = s->gmask; ds.dsBitfields[2] = s->bmask;
            ds.dshSection = s->section;
        }
        int want = s->is_dib && n >= (int)sizeof ds ? (int)sizeof ds : (int)sizeof(BITMAP);
        if (!out) return want;
        memcpy(out, &ds, (unsigned)imin(n, want));
        return imin(n, want);
    }
    }
    return 0;
}
EXPORT int WINAPI GetObjectW(HGDIOBJ h, int n, void *out) { return GetObjectA(h, n, out); }

EXPORT BOOL WINAPI UnrealizeObject(HGDIOBJ h) { return obj_get(h, 0) != NULL; }
EXPORT BOOL WINAPI GdiFlush(void)
{
    if (bank_dirty)
        bank_flush();
    return TRUE;
}
EXPORT DWORD WINAPI GdiSetBatchLimit(DWORD n) { return 1; }

/* --------------------------------------------------------------- state */

#define DC_OR(ret) struct dc *d = dc_get(h); if (!d) return ret

EXPORT COLORREF WINAPI SetTextColor(HDC h, COLORREF c) { DC_OR(CLR_INVALID); MF1(d, MFO_SETTEXTCOLOR, c); COLORREF o = d->text; d->text = c; return o; }
EXPORT COLORREF WINAPI GetTextColor(HDC h) { DC_OR(CLR_INVALID); return d->text; }
EXPORT COLORREF WINAPI SetBkColor(HDC h, COLORREF c) { DC_OR(CLR_INVALID); MF1(d, MFO_SETBKCOLOR, c); COLORREF o = d->bk; d->bk = c; return o; }
EXPORT COLORREF WINAPI GetBkColor(HDC h) { DC_OR(CLR_INVALID); return d->bk; }
EXPORT int WINAPI SetBkMode(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETBKMODE, m); int o = d->bkmode; d->bkmode = m; return o; }
EXPORT int WINAPI GetBkMode(HDC h) { DC_OR(0); return d->bkmode; }
EXPORT int WINAPI SetROP2(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETROP2, m); int o = d->rop2; d->rop2 = m; return o; }
EXPORT int WINAPI GetROP2(HDC h) { DC_OR(0); return d->rop2; }
EXPORT UINT WINAPI SetTextAlign(HDC h, UINT a) { DC_OR(GDI_ERROR); MF1(d, MFO_SETTEXTALIGN, a); UINT o = (UINT)d->align; d->align = (int)a; return o; }
EXPORT UINT WINAPI GetTextAlign(HDC h) { DC_OR(GDI_ERROR); return (UINT)d->align; }
EXPORT int WINAPI SetStretchBltMode(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETSTRETCHBLTMODE, m); int o = d->stretch; d->stretch = m; return o; }
EXPORT int WINAPI GetStretchBltMode(HDC h) { DC_OR(0); return d->stretch; }
EXPORT int WINAPI SetPolyFillMode(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETPOLYFILLMODE, m); int o = d->polyfill; d->polyfill = m; return o; }
EXPORT int WINAPI GetPolyFillMode(HDC h) { DC_OR(0); return d->polyfill; }
/* Quotient and remainder of a * b / d, with 0 < d <= 2^31. */
u32 scale_div(u32 a, u32 b, u32 d, u32 *rem)
{
    u32 product;
    if (!__builtin_mul_overflow(a, b, &product)) {
        *rem = product % d;
        return product / d;
    }

    /* An off-screen rectangle can have a very large clipped offset.
     * Double a/d one bit at a time, adding the terms selected by b.
     * Each sum of two remainders is at most 2*d - 2 and fits in u32. */
    u32 whole = a / d, part = a % d, q = 0, r = 0;
    while (b) {
        if (b & 1) {
            q += whole;
            r += part;
            if (r >= d) { r -= d; q++; }
        }
        b >>= 1;
        whole *= 2;
        part *= 2;
        if (part >= d) { part -= d; whole++; }
    }
    *rem = r;
    return q;
}

/* Magnitudes in unsigned arithmetic so INT_MIN is representable.
 * Mapping modes round to nearest, with ties away from zero. */
int mdiv(int a, int n, int dn)
{
    if (!dn) return a;
    u32 d = dn < 0 ? -(u32)dn : (u32)dn, rem;
    u32 q = scale_div(a < 0 ? -(u32)a : (u32)a, n < 0 ? -(u32)n : (u32)n, d, &rem);
    if (rem >= (d + 1) / 2)
        q++;
    return (int)(((a < 0) ^ (n < 0) ^ (dn < 0)) ? -q : q);
}

/* The mapping modes: the metric and English ones put one logical unit at
 * a fixed size by the device's HORZSIZE/VERTSIZE (millimetres) with y
 * growing upwards; the isotropic and anisotropic ones keep the extents
 * the program sets (starting from the previous mode's). */
EXPORT int WINAPI SetMapMode(HDC h, int m)
{
    DC_OR(0);
    if (m < MM_TEXT || m > MM_ANISOTROPIC)
        return 0;
    MF1(d, MFO_SETMAPMODE, m);
    int o = d->mapmode;
    d->mapmode = m;
    if (m == MM_ISOTROPIC || m == MM_ANISOTROPIC)
        return o;
    int hr = GetDeviceCaps(h, HORZRES), vr = GetDeviceCaps(h, VERTRES);
    int hs = GetDeviceCaps(h, HORZSIZE), vs = GetDeviceCaps(h, VERTSIZE);
    if (hs <= 0) hs = 1;
    if (vs <= 0) vs = 1;
    int k = 0, dk = 1;              /* logical units per millimetre = k / dk */
    switch (m) {
    case MM_LOMETRIC: k = 10; break;
    case MM_HIMETRIC: k = 100; break;
    case MM_LOENGLISH: k = 1000; dk = 254; break;
    case MM_HIENGLISH: k = 10000; dk = 254; break;
    case MM_TWIPS: k = 14400; dk = 254; break;
    }
    if (!k) {
        d->wex = d->wey = d->vex = d->vey = 1;
        return o;
    }
    d->wex = mdiv(hs, k, dk);
    d->wey = mdiv(vs, k, dk);
    d->vex = hr;
    d->vey = -vr;
    return o;
}
EXPORT int WINAPI GetMapMode(HDC h) { DC_OR(0); return d->mapmode; }
EXPORT int WINAPI SetTextCharacterExtra(HDC h, int e) { DC_OR(0x80000000); MF1(d, MFO_SETTEXTCHAREXTRA, e); int o = dwx(d, d->extra); d->extra = lwx(d, e); return o; }
EXPORT int WINAPI GetTextCharacterExtra(HDC h) { DC_OR(0x80000000); return dwx(d, d->extra); }
EXPORT int WINAPI SetRelAbs(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETRELABS, m); int o = d->relabs; d->relabs = m; return o; }
EXPORT BOOL WINAPI SetBrushOrgEx(HDC h, int x, int y, POINT *o)
{
    DC_OR(FALSE);
    MF2(d, MFO_SETBRUSHORG, x, y);
    if (o) { o->x = d->brush_x; o->y = d->brush_y; }
    d->brush_x = x; d->brush_y = y;
    return TRUE;
}
EXPORT BOOL WINAPI GetBrushOrgEx(HDC h, POINT *o) { DC_OR(FALSE); o->x = d->brush_x; o->y = d->brush_y; return TRUE; }
EXPORT BOOL WINAPI GetCurrentPositionEx(HDC h, POINT *p) { DC_OR(FALSE); *p = d->cur; return TRUE; }

#define ORG_FN(name, fx, fy, op) \
EXPORT BOOL WINAPI Set##name##OrgEx(HDC h, int x, int y, POINT *o) \
{ DC_OR(FALSE); MF2(d, op, x, y); if (o) { o->x = d->fx; o->y = d->fy; } d->fx = x; d->fy = y; return TRUE; } \
EXPORT BOOL WINAPI Get##name##OrgEx(HDC h, POINT *o) { DC_OR(FALSE); o->x = d->fx; o->y = d->fy; return TRUE; } \
EXPORT BOOL WINAPI Offset##name##OrgEx(HDC h, int x, int y, POINT *o) \
{ DC_OR(FALSE); MF2(d, op, d->fx + x, d->fy + y); if (o) { o->x = d->fx; o->y = d->fy; } d->fx += x; d->fy += y; return TRUE; }
ORG_FN(Viewport, vp_x, vp_y, MFO_SETVIEWPORTORG)
ORG_FN(Window, win_x, win_y, MFO_SETWINDOWORG)

/* MM_ISOTROPIC: the viewport extent shrinks on one axis so that a
 * logical unit is as wide as it is high, keeping its signs */
static void iso_fix(struct dc *d)
{
    if (d->mapmode != MM_ISOTROPIC || !d->wex || !d->wey)
        return;
    long long sx = (long long)iabs(d->vex) * iabs(d->wey), sy = (long long)iabs(d->vey) * iabs(d->wex);
    if (sx > sy) {
        int v = mdiv(iabs(d->vey), iabs(d->wex), iabs(d->wey));
        d->vex = d->vex < 0 ? -v : v;
    } else if (sy > sx) {
        int v = mdiv(iabs(d->vex), iabs(d->wey), iabs(d->wex));
        d->vey = d->vey < 0 ? -v : v;
    }
}
static BOOL set_ext(struct dc *d, int view, int x, int y, SIZE *o)
{
    if (o) { o->cx = view ? d->vex : d->wex; o->cy = view ? d->vey : d->wey; }
    if (d->mapmode != MM_ISOTROPIC && d->mapmode != MM_ANISOTROPIC)
        return TRUE;                /* fixed in the other modes, and not an error */
    if (!x || !y)
        return FALSE;
    if (view) { d->vex = x; d->vey = y; }
    else { d->wex = x; d->wey = y; }
    iso_fix(d);
    return TRUE;
}
EXPORT BOOL WINAPI SetViewportExtEx(HDC h, int x, int y, SIZE *o) { DC_OR(FALSE); MF2(d, MFO_SETVIEWPORTEXT, x, y); return set_ext(d, 1, x, y, o); }
EXPORT BOOL WINAPI SetWindowExtEx(HDC h, int x, int y, SIZE *o) { DC_OR(FALSE); MF2(d, MFO_SETWINDOWEXT, x, y); return set_ext(d, 0, x, y, o); }
EXPORT BOOL WINAPI GetViewportExtEx(HDC h, SIZE *o) { DC_OR(FALSE); o->cx = d->vex; o->cy = d->vey; return TRUE; }
EXPORT BOOL WINAPI GetWindowExtEx(HDC h, SIZE *o) { DC_OR(FALSE); o->cx = d->wex; o->cy = d->wey; return TRUE; }
EXPORT BOOL WINAPI ScaleViewportExtEx(HDC h, int xn, int xd, int yn, int yd, SIZE *o)
{
    DC_OR(FALSE);
    if (!xd || !yd)
        return FALSE;
    MF4(d, MFO_SCALEVIEWPORTEXT, xn, xd, yn, yd);
    return set_ext(d, 1, mdiv(d->vex, xn, xd), mdiv(d->vey, yn, yd), o);
}
EXPORT BOOL WINAPI ScaleWindowExtEx(HDC h, int xn, int xd, int yn, int yd, SIZE *o)
{
    DC_OR(FALSE);
    if (!xd || !yd)
        return FALSE;
    MF4(d, MFO_SCALEWINDOWEXT, xn, xd, yn, yd);
    return set_ext(d, 0, mdiv(d->wex, xn, xd), mdiv(d->wey, yn, yd), o);
}
EXPORT BOOL WINAPI GetDCOrgEx(HDC h, POINT *p) { DC_OR(FALSE); p->x = d->org_x; p->y = d->org_y; return TRUE; }

EXPORT BOOL WINAPI LPtoDP(HDC h, POINT *p, int n)
{
    DC_OR(FALSE);
    for (int i = 0; i < n; i++) { p[i].x = lpx(d, p[i].x); p[i].y = lpy(d, p[i].y); }
    return TRUE;
}
EXPORT BOOL WINAPI DPtoLP(HDC h, POINT *p, int n)
{
    DC_OR(FALSE);
    for (int i = 0; i < n; i++) { p[i].x = dpx(d, p[i].x); p[i].y = dpy(d, p[i].y); }
    return TRUE;
}

EXPORT int WINAPI SaveDC(HDC h)
{
    DC_OR(0);
    MF0(d, MFO_SAVEDC);
    struct dc *c = mem_alloc(sizeof *c);
    if (!c)
        return 0;
    dc_copy(c, d);
    d->save_next = c;
    return ++d->saved;
}

EXPORT BOOL WINAPI RestoreDC(HDC h, int level)
{
    DC_OR(FALSE);
    if (level < 0)
        level = d->saved + level + 1;
    if (level < 1 || level > d->saved)
        return FALSE;
    MF1(d, MFO_RESTOREDC, level - d->saved - 1);   /* relative, as metafiles keep it */
    while (d->saved >= level && d->save_next) {
        struct dc *c = d->save_next;
        struct rl vis;
        rl_copy(&vis, &d->vis);
        int ox = d->org_x, oy = d->org_y;
        HWND w = d->hwnd;
        struct gpath *path = d->path;
        int path_open = d->path_open;
        dc_copy(d, c);                  /* the visible region stays USER's, the path the DC's */
        rl_copy(&d->vis, &vis); d->org_x = ox; d->org_y = oy; d->hwnd = w;
        d->path = path; d->path_open = path_open;
        struct gobj *b = obj_get(d->bitmap, O_BITMAP);
        if (b && d->def_bitmap)
            d->s = b->u.bmp;
        mem_free(c);
        dc_update(d);
    }
    return TRUE;
}

/* ------------------------------------------------------------- clipping */

EXPORT int WINAPI SelectClipRgn(HDC h, HRGN r)
{
    DC_OR(ERROR);
    MF(d, mf_cliprgn(d, r, RGN_COPY));
    struct rl *x = rgn(r);
    if (!x)
        d->has_clip = 0;
    else {
        d->clip = *x;
        d->has_clip = 1;
    }
    dc_update(d);
    RECT box;
    rl_box(&d->eff, &box);
    return rgn_kind(&d->eff);
}
EXPORT int WINAPI ExtSelectClipRgn(HDC h, HRGN r, int mode)
{
    DC_OR(ERROR);
    if (mode == RGN_COPY || !d->has_clip)
        return SelectClipRgn(h, r);
    MF(d, mf_cliprgn(d, r, mode));
    struct rl *x = rgn(r);
    if (!x)
        return ERROR;
    if (mode == RGN_AND) rl_and_rl(&d->clip, x);
    else if (mode == RGN_OR) rl_add(&d->clip, x);
    else if (mode == RGN_DIFF) for (int i = 0; i < x->n; i++) rl_sub(&d->clip, &x->r[i]);
    dc_update(d);
    return rgn_kind(&d->eff);
}

static void clip_all(struct dc *d)
{
    if (d->has_clip)
        return;
    /* no clip region yet: start from the whole visible area, in device coordinates */
    rl_copy(&d->clip, &d->vis);
    rl_off(&d->clip, -d->org_x, -d->org_y);
    d->has_clip = 1;
}

EXPORT int WINAPI IntersectClipRect(HDC h, int l, int t, int r, int b)
{
    DC_OR(ERROR);
    MF4(d, MFO_INTERSECTCLIP, l, t, r, b);
    clip_all(d);
    RECT rc;
    lrect(d, &rc, l, t, r, b);
    rc_off(&rc, -d->org_x, -d->org_y);
    rl_and(&d->clip, &rc);
    dc_update(d);
    return rgn_kind(&d->eff);
}
EXPORT int WINAPI ExcludeClipRect(HDC h, int l, int t, int r, int b)
{
    DC_OR(ERROR);
    MF4(d, MFO_EXCLUDECLIP, l, t, r, b);
    clip_all(d);
    RECT rc;
    lrect(d, &rc, l, t, r, b);
    rc_off(&rc, -d->org_x, -d->org_y);
    rl_sub(&d->clip, &rc);
    dc_update(d);
    return rgn_kind(&d->eff);
}
EXPORT int WINAPI OffsetClipRgn(HDC h, int x, int y) { DC_OR(ERROR); MF2(d, MFO_OFFSETCLIP, x, y); if (d->has_clip) { rl_off(&d->clip, x, y); dc_update(d); } return rgn_kind(&d->eff); }
EXPORT int WINAPI GetClipBox(HDC h, RECT *r)
{
    DC_OR(ERROR);
    rl_box(&d->eff, r);
    int l = dpx(d, r->left - d->org_x), t = dpy(d, r->top - d->org_y);
    int ri = dpx(d, r->right - d->org_x), b = dpy(d, r->bottom - d->org_y);
    rc_set(r, imin(l, ri), imin(t, b), imax(l, ri), imax(t, b));
    return rgn_kind(&d->eff);
}
EXPORT int WINAPI GetClipRgn(HDC h, HRGN r)
{
    DC_OR(-1);
    struct rl *x = rgn(r);
    if (!x)
        return -1;
    if (!d->has_clip)
        return 0;
    rl_copy(x, &d->clip);
    return 1;
}
/* GetRandomRgn: 1 (CLIPRGN) and 3 (APIRGN) give the application's clip
 * region (there is no meta region, so 2 METARGN has none), 4 (SYSRGN) the
 * visible region in device coordinates, as Windows 9x gives it (NT gives
 * screen coordinates). 1 if copied, 0 if there is none, -1 on error. */
EXPORT int WINAPI GetRandomRgn(HDC h, HRGN r, INT which)
{
    DC_OR(-1);
    struct rl *x = rgn(r);
    if (!x)
        return -1;
    switch (which) {
    case 1: case 3:
        return GetClipRgn(h, r);
    case 2:
        return 0;
    case 4:
        rl_copy(x, &d->vis);
        rl_off(x, -d->org_x, -d->org_y);
        return 1;
    }
    return -1;
}

EXPORT BOOL WINAPI PtVisible(HDC h, int x, int y) { DC_OR(FALSE); return rl_hit(&d->eff, lx(d, x), ly(d, y)); }
EXPORT BOOL WINAPI RectVisible(HDC h, const RECT *r)
{
    DC_OR(FALSE);
    RECT a;
    lrect(d, &a, r->left, r->top, r->right, r->bottom);
    for (int i = 0; i < d->eff.n; i++) {
        RECT x;
        if (rc_and(&x, &a, &d->eff.r[i]))
            return TRUE;
    }
    return FALSE;
}

/* ------------------------------------------------------------- palettes */

static struct gpal *pal(HPALETTE h)
{
    struct gobj *o = obj_get(h, O_PAL);
    return o ? o->u.pal : NULL;
}

EXPORT HPALETTE WINAPI SelectPalette(HDC h, HPALETTE p, BOOL bg)
{
    DC_OR(NULL);
    if (!pal(p))
        return NULL;
    HPALETTE o = d->pal;
    d->pal = p;
    return o;
}

static int nostatic;

int pal_nostatic(void)
{
    return nostatic;
}
static DWORD pal_pid;                /* who put colours into the hardware palette last */

static void pal_changed(struct gpal *p)
{
    mem_free(p->map15);
    p->map15 = NULL;
}

/* The screen index colour c has in a DC with palette hp selected, as if hp
 * were realized: the nearest of the static colours and of hp's entries
 * where RealizePalette puts them. Windows matches the colours of a DIB to
 * the DC's logical palette this way, so a program that converts its
 * bitmaps before it realizes its palette (Winamp) gets them right. ~0 for
 * the default palette. */
/* Where logical entry i of p goes in the hardware palette: a PC_EXPLICIT
 * entry names a hardware entry itself; an entry with exactly a static
 * colour (black, white...) uses that static entry, as Windows matches it
 * unless PC_NOCOLLAPSE or PC_RESERVED says to keep it apart; the others
 * go to entry first + i. InstallShield 5 realizes a palette of the static
 * colours and black for its full-screen window: it must not wipe the
 * picture's colours that its wizard panel realized. */
static int pal_slot(const struct gpal *p, int i, int first)
{
    const PALETTEENTRY *e = &p->e[i];
    if (e->peFlags & PC_EXPLICIT)
        return (e->peRed | e->peGreen << 8) & 0xFF;
    if (!nostatic && !(e->peFlags & (PC_NOCOLLAPSE | PC_RESERVED)))
        for (int k = 0; k < 20; k++) {
            int j = k < 10 ? k : 236 + k;
            if (screen_pal[j].rgbRed == e->peRed && screen_pal[j].rgbGreen == e->peGreen &&
                screen_pal[j].rgbBlue == e->peBlue)
                return j;
        }
    return first + i;
}

u32 pal_screen_index(HGDIOBJ hp, COLORREF c)
{
    struct gpal *p = hp && hp != stock(DEFAULT_PALETTE) ? pal(hp) : NULL;
    if (!p || !p->n)
        return ~0u;
    int first = nostatic ? 0 : 10, n = imin(p->n, nostatic ? 256 : 236);
    if (c & 0x01000000)                     /* PALETTEINDEX */
        return (u32)pal_slot(p, (int)(c & 0xFFFF) < n ? (int)(c & 0xFFFF) : 0, first);   /* past the end: entry 0, as SE */
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    u32 key = (u32)(r >> 3) << 10 | (u32)(g >> 3) << 5 | (u32)(b >> 3);
    if (!p->map15 && !(p->map15 = mem_alloc(32768 + 4096)))
        return (u32)screen_index(c & 0xFFFFFF);
    u8 *ok = p->map15 + 32768;
    if (ok[key >> 3] & (1 << (key & 7)))
        return p->map15[key];
    u32 bd = ~0u;
    int best = 0;
    for (int i = 0; i < n && bd; i++) {
        if (pal_slot(p, i, first) != first + i)
            continue;                       /* a static or explicit one: the screen's colour counts */
        int dr = r - p->e[i].peRed, dg = g - p->e[i].peGreen, db = b - p->e[i].peBlue;
        u32 d = (u32)(dr * dr * 3 + dg * dg * 4 + db * db * 2);
        if (d < bd) { bd = d; best = first + i; }
    }
    for (int k = 0; k < 20 && !nostatic && bd; k++) {
        int i = k < 10 ? k : 236 + k;
        int dr = r - screen_pal[i].rgbRed, dg = g - screen_pal[i].rgbGreen, db = b - screen_pal[i].rgbBlue;
        u32 d = (u32)(dr * dr * 3 + dg * dg * 4 + db * db * 2);
        if (d < bd) { bd = d; best = i; }
    }
    p->map15[key] = (u8)best;
    ok[key >> 3] |= (u8)(1 << (key & 7));
    return (u32)best;
}

/* the selected palette goes into the hardware palette: entries 10-245
 * (0-255 after SetSystemPaletteUse(SYSPAL_NOSTATIC)), or where an entry
 * is already, as Windows does for the foreground window */
EXPORT UINT WINAPI RealizePalette(HDC h)
{
    DC_OR(GDI_ERROR);
    MF0(d, MFO_REALIZEPALETTE);
    struct gpal *p = pal(d->pal);
    if (!p || d->pal == stock(DEFAULT_PALETTE) || !d->s->pal_is_screen)
        return 0;
    /* a window behind the foreground one realizes in the background: its
     * colours map to what the hardware palette has, nothing changes there
     * (InstallShield 5's full-screen window repaints with a black palette
     * under its wizard panel, whose picture keeps its colours) */
    if (d->hwnd && in_foreground && !in_foreground(d->hwnd))
        return 0;
    RGBQUAD q[256];
    int first = nostatic ? 0 : 10, max = nostatic ? 256 : 236;
    int n = imin(p->n, max);
    for (int i = 0; i < n; i++) {
        if (pal_slot(p, i, first) != first + i) {
            q[i] = screen_pal[first + i];   /* it lands elsewhere: this hardware entry stays */
            continue;
        }
        q[i].rgbRed = p->e[i].peRed; q[i].rgbGreen = p->e[i].peGreen; q[i].rgbBlue = p->e[i].peBlue; q[i].rgbReserved = 0;
    }
    /* programs realize their palette at every paint: the DAC and the
     * colour caches stay as they are when nothing changes */
    if (memcmp(&screen_pal[first], q, (unsigned)n * sizeof q[0])) {
        disp_set_pal(first, n, q);
        pal_pid = GetCurrentProcessId();
    }
    return (UINT)p->n;              /* every entry of the logical palette, as Windows 98 SE */
}

/* USER32, when process pid ends: if it was the last to put its colours
 * into the hardware palette, the desktop gets its own palette back (as
 * Windows 98's desktop looks again after a 256-colour installer ends) and
 * 1 says that everything has to be repainted */
EXPORT int WINAPI W98RW_GdiPaletteProcessEnd(DWORD pid)
{
    if (!pal_pid || pid != pal_pid)
        return 0;
    pal_pid = 0;
    nostatic = 0;
    if (!screen.pal_is_screen || screen.bpp != 8)
        return 0;
    disp_default_pal();
    return 1;
}
EXPORT UINT WINAPI SetSystemPaletteUse(HDC h, UINT u)
{
    UINT o = nostatic ? SYSPAL_NOSTATIC : SYSPAL_STATIC;
    nostatic = u == SYSPAL_NOSTATIC;
    return o;
}
EXPORT UINT WINAPI GetSystemPaletteUse(HDC h) { return nostatic ? SYSPAL_NOSTATIC : SYSPAL_STATIC; }
EXPORT UINT WINAPI GetSystemPaletteEntries(HDC h, UINT first, UINT n, PALETTEENTRY *e)
{
    struct dc *d = dc_get(h);
    if (!d)
        return 0;
    if (!e)
        return 20;
    /* On a high-colour desktop a monochrome device bitmap supplies
     * one constant colour, independent of the starting index. */
    if (screen.bpp > 8 && !d->s->is_dib && d->s->bpp == 1) {
        if (n > 256)
            n = 256;
        for (UINT i = 0; i < n; i++)
            e[i] = (PALETTEENTRY){ 252, 252, 252, 0 };
        return n;
    }
    if (first >= 256)
        return 0;
    if (n > 256 - first)
        n = 256 - first;
    if (indexed_dc(d)) {
        for (UINT i = 0; i < n; i++) {
            RGBQUAD c = screen_pal[first + i];
            e[i] = (PALETTEENTRY){ c.rgbRed, c.rgbGreen, c.rgbBlue, 0 };
        }
    } else
        halftone_entries(first, n, e);
    return n;
}
EXPORT UINT WINAPI GetPaletteEntries(HPALETTE h, UINT first, UINT n, PALETTEENTRY *e)
{
    struct gpal *p = pal(h);
    if (!p)
        return 0;
    if (!e)
        return (UINT)p->n;
    UINT k = 0;
    for (; k < n && first + k < (UINT)p->n; k++)
        e[k] = p->e[first + k];
    return k;
}
EXPORT UINT WINAPI SetPaletteEntries(HPALETTE h, UINT first, UINT n, const PALETTEENTRY *e)
{
    struct gpal *p = pal(h);
    /* The stock palette is shared by every DC and process: it stays as it is. */
    if (!p || h == stock(DEFAULT_PALETTE))
        return 0;
    UINT k = 0;
    for (; k < n && first + k < (UINT)p->n; k++)
        p->e[first + k] = e[k];
    pal_changed(p);
    return k;
}
EXPORT BOOL WINAPI ResizePalette(HPALETTE h, UINT n)
{
    struct gpal *p = pal(h);
    /* a palette keeps at least one entry; the stock one keeps its size */
    if (!p || !n || n > 256 || h == stock(DEFAULT_PALETTE))
        return FALSE;
    for (UINT i = (UINT)p->n; i < n; i++)
        memset(&p->e[i], 0, sizeof p->e[i]);
    p->n = (int)n;
    pal_changed(p);
    return TRUE;
}
/* AnimatePalette changes realized entries in place, for palette effects */
EXPORT BOOL WINAPI AnimatePalette(HPALETTE h, UINT first, UINT n, const PALETTEENTRY *e)
{
    struct gpal *p = pal(h);
    if (!p)
        return FALSE;
    SetPaletteEntries(h, first, n, e);
    RGBQUAD q[256];
    int base = nostatic ? 0 : 10;
    UINT k = 0;
    for (; k < n && first + k < (UINT)p->n && base + first + k < 256; k++) {
        q[k].rgbRed = e[k].peRed; q[k].rgbGreen = e[k].peGreen; q[k].rgbBlue = e[k].peBlue; q[k].rgbReserved = 0;
    }
    disp_set_pal(base + (int)first, (int)k, q);
    pal_pid = GetCurrentProcessId();
    return TRUE;
}
EXPORT UINT WINAPI GetNearestPaletteIndex(HPALETTE h, COLORREF c)
{
    struct gpal *p = pal(h);
    if (!p || !p->n)
        return CLR_INVALID;
    UINT best = 0;
    u32 bd = ~0u;
    for (int i = 0; i < p->n; i++) {
        int dr = GetRValue(c) - p->e[i].peRed, dg = GetGValue(c) - p->e[i].peGreen, db = GetBValue(c) - p->e[i].peBlue;
        u32 dd = (u32)(dr * dr + dg * dg + db * db);
        if (dd < bd) { bd = dd; best = (UINT)i; }
    }
    return best;
}
EXPORT BOOL WINAPI UpdateColors(HDC h) { return TRUE; }

/* ----------------------------------------------------------- device caps */

EXPORT int WINAPI GetDeviceCaps(HDC h, int i)
{
    disp_init();
    struct dc *d = dc_get(h);
    struct surf *s = d ? d->s : &screen;
    if (d && d->def_bitmap)
        s = &screen;                    /* memory DCs report the display */
    switch (i) {
    case DRIVERVERSION: return 0x400;
    case TECHNOLOGY: return d && d->mf ? DT_METAFILE : DT_RASDISPLAY;
    case HORZSIZE: return s->w * 254 / 960;
    case VERTSIZE: return s->h * 254 / 960;
    case HORZRES: return s->w;
    case VERTRES: return s->h;
    case BITSPIXEL: return s->bpp;
    case PLANES: return 1;
    case NUMBRUSHES: return -1;
    case NUMPENS: return -1;
    case NUMFONTS: return 0;
    case NUMCOLORS: return s->bpp <= 8 ? 20 : -1;
    case CURVECAPS: return CC_CIRCLES | CC_ELLIPSES | CC_ROUNDRECT;
    case LINECAPS: return LC_POLYLINE | LC_POLYMARKER;
    case POLYGONALCAPS: return PC_POLYGON | PC_RECTANGLE | PC_SCANLINE;
    case TEXTCAPS: return TC_RA_ABLE;
    case CLIPCAPS: return CP_RECTANGLE | CP_REGION;
    case RASTERCAPS: return RC_BITBLT | RC_BITMAP64 | RC_DI_BITMAP | RC_DIBTODEV | RC_STRETCHBLT |
                            RC_STRETCHDIB | (s->bpp <= 8 ? RC_PALETTE : 0);
    case ASPECTX: case ASPECTY: return 36;
    case ASPECTXY: return 51;
    case LOGPIXELSX: case LOGPIXELSY: return 96;
    case SIZEPALETTE: return s->bpp <= 8 ? 256 : 0;
    case NUMRESERVED: return s->bpp <= 8 ? 20 : 0;
    case COLORRES: return s->bpp <= 8 ? 18 : 24;
    case VREFRESH: return 60;
    case DESKTOPHORZRES: return screen.w;
    case DESKTOPVERTRES: return screen.h;
    case BLTALIGNMENT: return 0;
    }
    return 0;
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_DETACH)
        disp_exit();
    return TRUE;
}

/* Pixel formats belong to OpenGL, which win98rw does not have: no formats
 * to choose, none set on any DC. */
EXPORT int WINAPI ChoosePixelFormat(HDC h, const PIXELFORMATDESCRIPTOR *pfd) { return 0; }
EXPORT int WINAPI GetPixelFormat(HDC h) { return 0; }
EXPORT BOOL WINAPI SetPixelFormat(HDC h, int f, const PIXELFORMATDESCRIPTOR *pfd)
{
    SetLastError(ERROR_INVALID_PIXEL_FORMAT);
    return FALSE;
}
EXPORT int WINAPI DescribePixelFormat(HDC h, int f, UINT n, LPPIXELFORMATDESCRIPTOR pfd) { return 0; }
EXPORT BOOL WINAPI SwapBuffers(HDC h)
{
    SetLastError(ERROR_INVALID_PIXEL_FORMAT);
    return FALSE;
}

/* GetRasterizerCaps: TrueType when there are TrueType fonts and W98TTF.DLL */
EXPORT BOOL WINAPI GetRasterizerCaps(LPRASTERIZER_STATUS rs, UINT n)
{
    if (!rs || n < sizeof(short))
        return FALSE;
    font_init();
    RASTERIZER_STATUS v = { sizeof v, (short)(tt_available() ? TT_AVAILABLE | TT_ENABLED : 0), 0 };
    memcpy(rs, &v, n < sizeof v ? n : sizeof v);
    return TRUE;
}
