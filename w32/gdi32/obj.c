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
static u32 obj_serial;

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
    objs[i].serial = ++obj_serial;
    objs[i].pid = GetCurrentProcessId();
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

/* KERNEL32's W98RW_TurnAddr and W98RW_TakeTurn (disp_init): what the timer
 * would do at the program's next instruction. Nothing of GDI32's may be
 * looked at again after it without being looked up again. */
const volatile u32 *gdi_owed;
const volatile struct w98rw_bankwin *gdi_windows;
void (WINAPI *k32_turn)(void);
void gdi_turn(void)
{
    if (k32_turn)
        k32_turn();
}

static u32 serial(HGDIOBJ h)
{
    struct gobj *o = obj_get(h, 0);
    return o ? o->serial : 0;
}

/* a DC and the bitmap selected into it */
static void part_ids(u32 id[4], HDC dst, HDC src, HBITMAP b)
{
    struct gobj *d = obj_get(dst, O_DC), *s = obj_get(src, O_DC);
    id[0] = d ? d->serial : 0;
    id[1] = d ? serial(d->u.dc->bitmap) : 0;
    id[2] = s ? s->serial : 0;
    id[3] = s ? serial(s->u.dc->bitmap) : serial(b);
}

int part_turn(struct part *p, HDC dst, HDC src, HBITMAP b)
{
    u32 was[4], is[4];
    p->more = 0;
    part_ids(was, dst, src, b);
    gdi_turn();
    own_forget();
    part_ids(is, dst, src, b);
    return !memcmp(was, is, sizeof is);
}

int draw_turn(struct turns *t)
{
    struct part p;
    struct dc *d = t->d;
    int ox = d->org_x, oy = d->org_y, w = d->s->w, h = d->s->h, bpp = d->s->bpp;
    t->d = NULL;
    if (!part_turn(&p, t->h, NULL, NULL))
        return 0;
    d = dc_get(t->h);
    if (!d || d->s->w != w || d->s->h != h || d->s->bpp != bpp)
        return 0;
    t->ox += d->org_x - ox;
    t->oy += d->org_y - oy;
    t->d = d;
    gdi_begin(d);
    return 1;
}

/* width: logical (0 draws one pixel); wy: what GetObject gives as
 * lopnWidth.y; ext: ExtCreatePen's type, end cap and join */
static HPEN new_pen(int style, int width, COLORREF c, int wy, DWORD ext)
{
    HGDIOBJ h = obj_new(O_PEN);
    if (h) {
        struct pen *p = &obj_get(h, 0)->u.pen;
        p->style = style & PS_STYLE_MASK; p->width = width; p->color = c;
        p->wy = wy; p->ext = ext; p->fx = p->fy = 0;
    }
    return h;
}

static HBRUSH new_brush(int style, COLORREF c, int hatch, HBITMAP pat)
{
    HGDIOBJ h = obj_new(O_BRUSH);
    if (h) {
        struct brush *b = &obj_get(h, 0)->u.brush;
        b->style = style; b->color = c; b->hatch = hatch; b->pattern = pat;
        b->own = b->unfit = b->bits = 0; b->dib = NULL;
        b->given.lbStyle = (UINT)style;
        b->given.lbColor = c;
        b->given.lbHatch = (ULONG_PTR)hatch;
    }
    return h;
}

static void font_fit(struct font *f)
{
    f->face = font_match(&f->lf);
    f->sface = NULL;
    f->sh = f->sw = f->sflip = 0;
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

static HPALETTE new_palette(int n)
{
    HGDIOBJ h = obj_new(O_PAL);
    if (!h)
        return NULL;
    struct gobj *o = obj_get(h, O_PAL);
    struct gpal *p = mem_alloc(sizeof *p);
    if (!p) {
        obj_free(o);
        return NULL;
    }
    p->n = n;
    o->u.pal = p;
    return h;
}

static int make_stock(void)
{
    if (stocks[WHITE_BRUSH])
        return 1;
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
    for (int i = WHITE_BRUSH; i <= NULL_PEN; i++)
        if (!stocks[i])
            goto failed;
    for (int i = OEM_FIXED_FONT; i <= DEFAULT_GUI_FONT; i++)
        if (i != DEFAULT_PALETTE && !stocks[i])
            goto failed;
    HPALETTE p = new_palette(20);
    if (!p)
        goto failed;
    struct gpal *gp = obj_get(p, O_PAL)->u.pal;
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
    return 1;

failed:
    /* Only pens, brushes and fonts so far. Leave the next call a fresh start. */
    for (int i = 0; i <= STOCK_LAST; i++)
        if (stocks[i]) {
            obj_free(obj_get(stocks[i], 0));
            stocks[i] = NULL;
        }
    return 0;
}

HGDIOBJ stock(int i) { return make_stock() ? stocks[i] : NULL; }

EXPORT HGDIOBJ WINAPI GetStockObject(int i)
{
    if (i < 0 || i > STOCK_LAST)
        return NULL;
    disp_init();
    return stock(i);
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
    if (!lb || s >= PS_USERSTYLE || lb->lbStyle != BS_SOLID)    /* Windows 98 takes no other brush */
        return NULL;
    int w = (style & PS_GEOMETRIC) ? (int)width : 0;
    return new_pen((int)s, w, lb->lbColor, w, style & ~PS_STYLE_MASK);
}
/* Windows 98 gives the stock brush for its colour, except dark gray */
EXPORT HBRUSH WINAPI CreateSolidBrush(COLORREF c)
{
    static const u8 st[] = { WHITE_BRUSH, LTGRAY_BRUSH, GRAY_BRUSH, BLACK_BRUSH };
    if (!make_stock())
        return NULL;
    for (int i = 0; i < 4; i++)
        if (obj_get(stocks[st[i]], O_BRUSH)->u.brush.color == c)
            return stocks[st[i]];
    return new_brush(BS_SOLID, c, 0, NULL);
}
/* a brush that draws one way and reads back another */
static HBRUSH brush_given(HBRUSH h, UINT style, COLORREF c, ULONG_PTR hatch)
{
    struct gobj *o = obj_get(h, O_BRUSH);
    if (o) {
        o->u.brush.given.lbStyle = style;
        o->u.brush.given.lbColor = c;
        o->u.brush.given.lbHatch = hatch;
    }
    return h;
}
/* any other number is taken too, and draws the plain colour */
EXPORT HBRUSH WINAPI CreateHatchBrush(int hatch, COLORREF c)
{
    if (hatch < 0 || hatch > HS_DIAGCROSS)
        return brush_given(new_brush(BS_SOLID, c, 0, NULL), BS_HATCHED, c, (ULONG_PTR)hatch);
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
    drv_leave(s);
    for (int y = 0; y < s->h; y++)
        memcpy(d->bits + y * d->pitch, s->bits + y * s->pitch, (unsigned)n);
    d->npal = s->npal;
    memcpy(d->pal, s->pal, sizeof d->pal);
    surf_colors(d);
    d->pal_is_screen = s->pal_is_screen;
    d->rmask = s->rmask; d->gmask = s->gmask; d->bmask = s->bmask;
    HBRUSH h = new_brush(BS_PATTERN, 0, 0, c);
    if (!h) {
        DeleteObject(c);
        return NULL;
    }
    struct brush *br = &obj_get(h, O_BRUSH)->u.brush;
    br->own = 1;
    br->unfit = d->w < 8 || d->h < 8;
    br->given.lbHatch = (ULONG_PTR)b;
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
        return brush_given(CreateSolidBrush(l->lbColor), BS_SOLID, l->lbColor, l->lbHatch);
    case BS_NULL:
        return new_brush(BS_NULL, l->lbColor, (int)l->lbHatch, NULL);
    case BS_PATTERN:
    case BS_PATTERN8X8:
        return pattern_copy((HBITMAP)l->lbHatch);
    case BS_DIBPATTERN:             /* lbColor: DIB_RGB_COLORS or DIB_PAL_COLORS */
    case BS_DIBPATTERN8X8:
        return CreateDIBPatternBrush((HGLOBAL)l->lbHatch, l->lbColor);
    case BS_DIBPATTERNPT:
        return CreateDIBPatternBrushPt((const void *)l->lbHatch, l->lbColor);
    case BS_INDEXED:
    case BS_MONOPATTERN:
    case BS_MONOPATTERN + 1:
    case BS_MONOPATTERN + 2:        /* taken by Windows 98, which draws them black */
        return brush_given(new_brush(BS_SOLID, 0, 0, NULL), l->lbStyle, 0, l->lbHatch);
    }
    return NULL;
}
/* a copy of a pattern's packed DIB as a metafile records it, its bits at
 * off; NULL: the metafile takes the bitmap */
static struct brush_dib *brush_dib(const void *p, u32 off, UINT use)
{
    const BITMAPINFOHEADER *h = p;
    if (h->biSize < sizeof *h || use > DIB_PAL_COLORS)  /* an old header has 3-byte colours */
        return NULL;
    u32 n = (((u32)h->biWidth * h->biBitCount + 31) / 32) * 4 * (u32)(h->biHeight < 0 ? -h->biHeight : h->biHeight);
    struct brush_dib *d = mem_alloc_raw(sizeof *d + off + n);
    if (!d)
        return NULL;
    d->size = off + n;
    d->hdr = off;
    d->use = use;
    memcpy(d->data, p, off + n);
    ((BITMAPINFOHEADER *)d->data)->biSizeImage = n;
    return d;
}
/* a packed DIB (header, colours, bits) as a pattern: the brush keeps
 * its own bitmap made from it */
EXPORT HBRUSH WINAPI CreateDIBPatternBrushPt(const void *p, UINT u)
{
    const BITMAPINFO *bi = p;
    if (!bi) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    const BITMAPINFOHEADER *h = &bi->bmiHeader;
    int core = h->biSize == sizeof(BITMAPCOREHEADER);
    /* no picture stored from the top, no compressed one; no error is set */
    if (u > DIB_PAL_COLORS || (!core && h->biSize < sizeof *h) || (!core && (h->biHeight < 0 || h->biWidth < 0))
        || (!core && (h->biCompression == BI_RLE8 || h->biCompression == BI_RLE4)))
        return NULL;
    const BITMAPCOREHEADER *ch = p;
    int w = core ? ch->bcWidth : h->biWidth, ht = core ? ch->bcHeight : h->biHeight, bpp = core ? ch->bcBitCount : h->biBitCount;
    u32 ncol = !core && h->biClrUsed ? h->biClrUsed : bpp <= 8 ? 1u << bpp : 0;
    u32 off = h->biSize + ncol * (u == DIB_PAL_COLORS ? 2 : core ? 3 : 4);
    int fields = !core && h->biCompression == BI_BITFIELDS;
    if (fields && h->biSize == sizeof *h)
        off += 12;
    /* With all of its colours: a brush may be drawn anywhere. Indices
     * into the DC's palette stay indices, for prepare_brush. */
    struct brush_dib *dib = brush_dib(p, off, u);
    int indexed = u == DIB_PAL_COLORS && bpp <= 8 && dib;
    HBITMAP bm = NULL;
    if (w && ht) {
        disp_init();
        bm = CreateBitmap(w, ht, 1, indexed ? 8 : 32, NULL);
        int ok = 0;
        if (bm && indexed) {
            struct surf *s = obj_get(bm, O_BITMAP)->u.bmp;
            int pitch = dib_pitch(w, bpp);
            for (int y = 0; y < ht; y++) {
                const u8 *from = (const u8 *)p + off + (ht - 1 - y) * pitch;
                for (int x = 0; x < w; x++) {
                    int at = x * bpp;
                    s->bits[y * s->pitch + x] = (u8)(from[at >> 3] >> (8 - bpp - (at & 7)) & ((1 << bpp) - 1));
                }
            }
            s->npal = 256;
            s->pal_is_screen = 0;
            memset(s->pal, 0, sizeof s->pal);
            surf_colors(s);
            ok = 1;
        } else if (bm) {
            HDC dc = CreateCompatibleDC(NULL);
            ok = SetDIBits(dc, bm, 0, (UINT)ht, (const u8 *)p + off, bi, u);
            DeleteDC(dc);
        }
        if (!ok) {
            if (bm)
                DeleteObject(bm);
            mem_free(dib);
            return NULL;
        }
        struct surf *s = obj_get(bm, O_BITMAP)->u.bmp;
        if (bpp == 16 && !fields)       /* five bits, the lowest repeated below them */
            for (int y = 0; y < s->h; y++)
                for (int x = 0; x < s->w; x++) {
                    u32 *v = (u32 *)(s->bits + y * s->pitch) + x;
                    *v = (*v & 0xF8F8F8) | (*v >> 3 & 0x010101) * 7;
                }
    }
    HBRUSH b = new_brush(BS_PATTERN, 0, 0, bm);
    if (!b) {
        if (bm)
            DeleteObject(bm);
        mem_free(dib);
        return NULL;
    }
    brush_given(b, BS_DIBPATTERN, u, 0);
    struct brush *br = &obj_get(b, 0)->u.brush;
    br->own = 1;
    br->unfit = w < 8 || ht < 8;
    br->bits = bpp;
    br->dib = dib;
    return b;
}
EXPORT HBRUSH WINAPI CreateDIBPatternBrush(HGLOBAL g, UINT u)
{
    if ((u32)g < 0x10000) {         /* not memory: some other object's handle */
        SetLastError(ERROR_INVALID_HANDLE);
        return NULL;
    }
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
    HPALETTE h = new_palette(lp->palNumEntries);
    if (!h)
        return NULL;
    struct gpal *p = obj_get(h, O_PAL)->u.pal;
    memcpy(p->e, lp->palPalEntry, (unsigned)p->n * sizeof p->e[0]);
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

/* the visible region inside the clip and meta regions */
static void visible(struct dc *d, struct area *e)
{
    if (d->vis.n == 1 && !d->has_clip && !d->meta) {        /* most DCs */
        const RECT *v = &d->vis.r[0];
        e->n = v->left < v->right && v->top < v->bottom;
        e->r[0] = *v;
        e->box = *v;
        if (!e->n)
            rc_set(&e->box, 0, 0, 0, 0);
        return;
    }
    e->n = 0;
    for (int i = 0; i < d->vis.n; i++) {
        const RECT *v = &d->vis.r[i];
        if (!d->has_clip) {
            area_put(e, v->left, v->top, v->right, v->bottom);
            continue;
        }
        for (int k = 0; k < d->clip.n; k++) {
            RECT c = d->clip.r[k], x;
            rc_off(&c, d->org_x, d->org_y);
            if (c.top >= v->bottom)
                break;
            if (rc_and(&x, &c, v))
                area_put(e, x.left, x.top, x.right, x.bottom);
        }
    }
    if (d->meta) {
        area_off(d->meta, d->org_x, d->org_y);
        area_fit(e);
        area_combine(e, e, d->meta, RGN_AND);
        area_off(d->meta, -d->org_x, -d->org_y);
    }
    rc_set(&e->box, 0, 0, 0, 0);
    for (int i = 0; i < e->n; i++)
        rc_union(&e->box, &e->box, &e->r[i]);
}

void dc_update(struct dc *d)
{
    d->bands_kind = 0;
    d->eff_gen++;
    if (d->rec)
        area_rect(&d->eff, 0, 0, 0, 0);
    else
        visible(d, &d->eff);
}

/* A DC is mostly its three lists of rectangles, which are filled as far
 * as they are used: only what is before them is zeroed, and a few freed
 * DCs are kept for the next GetDC or BeginPaint (there is one of those
 * per message that paints). */
#define DC_SPARE 4
static struct dc *dc_spare[DC_SPARE];
#define DC_RESTING 5                    /* window DCs that wait for the next GetDC (dc_rest) */
static HDC resting[DC_RESTING];
static int nresting;
static int dc_nspare;

static struct dc *dc_alloc(void)
{
    struct dc *d = dc_nspare ? dc_spare[--dc_nspare] : NULL;
    if (!d) {
        d = mem_alloc_raw(sizeof *d);
        if (!d)
            return NULL;
        area_init(&d->clip);
        area_init(&d->eff);
        area_init(&d->bands);
        d->part = NULL;
        d->eff_gen = 0;
    }
    memset(d, 0, __builtin_offsetof(struct dc, vis));
    d->vis.n = d->clip.n = d->eff.n = d->bands_kind = 0;
    return d;
}

static void meta_free(struct dc *d)
{
    if (d->meta) {
        area_free(d->meta);
        mem_free(d->meta);
        d->meta = NULL;
    }
}

/* to: a copy of from's fields */
static int meta_copy(struct dc *to, const struct dc *from)
{
    if (!from->meta)
        return 1;
    to->meta = mem_alloc_raw(sizeof *to->meta);
    if (!to->meta)
        return 0;
    area_init(to->meta);
    return area_copy(to->meta, from->meta);
}

static void dc_free(struct dc *d)
{
    path_free(d);
    meta_free(d);
    mem_free(d->part);
    d->part = NULL;
    if (dc_nspare < DC_SPARE) {
        dc_spare[dc_nspare++] = d;
        return;
    }
    area_free(&d->clip);
    area_free(&d->eff);
    area_free(&d->bands);
    mem_free(d);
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
    d->miter = 10;
}

static HDC dc_new(struct surf *s, int type)
{
    disp_init();
    if (!make_stock())
        return NULL;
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

/* The screen is the only device: "DISPLAY", or the name EnumDisplayDevices
 * gives, as the driver or, without a driver, as the device. A printer's
 * names give no DC (docs/cleanroom/no-printer.md). */
EXPORT HDC WINAPI CreateDCA(LPCSTR drv, LPCSTR dev, LPCSTR out, const DEVMODEA *dm)
{
    const char *name = drv ? drv : dev;
    if (!name)
        return NULL;
    if (stricmp_(name, "\\\\.\\DISPLAY1") && (!drv || stricmp_(drv, "DISPLAY"))) {
        if (drv && stricmp_(drv, "WINSPOOL") && drv[0] != '\\')
            SetLastError(ERROR_FILE_NOT_FOUND);     /* no such driver */
        return NULL;
    }
    disp_init();
    return dc_new(&screen, O_DC);
}
EXPORT HDC WINAPI CreateICA(LPCSTR drv, LPCSTR dev, LPCSTR out, const DEVMODEA *dm) { return CreateDCA(drv, dev, out, dm); }

static BOOL dc_destroy(HDC h);
static struct surf *mono1x1;

EXPORT HDC WINAPI CreateCompatibleDC(HDC h)
{
    struct dc *like = h ? dc_get(h) : NULL;
    if (h && (!like || MF_IS_WMF(like)))
        return NULL;
    if (!mono1x1) {
        mono1x1 = surf_new(1, 1, 1, NULL, 0);
        if (!mono1x1)
            return NULL;
    }
    HDC n = dc_new(mono1x1, O_MEMDC);
    if (!n)
        return NULL;
    struct dc *d = dc_get(n);
    HGDIOBJ b = obj_new(O_BITMAP);
    if (!b) {
        dc_destroy(n);
        return NULL;
    }
    obj_get(b, 0)->u.bmp = mono1x1;
    obj_get(b, 0)->stock = 1;
    d->bitmap = d->def_bitmap = b;
    return n;
}

static void saves_free(struct dc *d)
{
    while (d->save_next) {
        struct dc *n = d->save_next;
        d->save_next = n->save_next;
        dc_free(n);
    }
}

static BOOL dc_destroy(HDC h)
{
    struct gobj *o = obj_get(h, O_DC);
    if (!o)
        return FALSE;
    struct dc *d = o->u.dc;
    if (d->mf)
        mf_dc_deleted(d);
    if (d->user == USER_RESTS)
        for (int i = 0; i < nresting; i++)
            if (resting[i] == h) {
                resting[i] = resting[--nresting];
                break;
            }
    saves_free(d);
    if (d->def_bitmap)
        obj_free(obj_get(d->def_bitmap, 0));
    dc_free(d);
    obj_free(o);
    return TRUE;
}

/* A window's DC that comes back is kept for the next GetDC, as Windows 98
 * does: its handle stays a DC meanwhile, which shows nothing. No process
 * owns it. */
static BOOL dc_rest(HDC h)
{
    if (nresting >= DC_RESTING)
        return dc_destroy(h);
    struct gobj *o = obj_get(h, O_DC);
    struct dc *d = o->u.dc;
    saves_free(d);
    path_free(d);
    meta_free(d);
    mem_free(d->part);
    d->part = NULL;
    memset(d, 0, __builtin_offsetof(struct dc, vis));
    d->vis.n = d->clip.n = 0;
    d->self = h;
    d->s = &screen;
    dc_defaults(d);
    dc_update(d);
    d->user = USER_RESTS;
    /* A drawing call that yielded with this DC must stop even if the
     * next window has already borrowed the very same handle. */
    o->serial = ++obj_serial;
    o->pid = 0;
    resting[nresting++] = h;
    return TRUE;
}

EXPORT_TURN BOOL WINAPI DeleteDC(HDC h)
{
    GDI_TURN;
    struct gobj *o = obj_get(h, O_DC);
    switch (o ? o->u.dc->user : USER_NOT) {
    case USER_NOT: return o && mf_is_wmf(o->u.dc) ? FALSE : dc_destroy(h);     /* CloseMetaFile ends that one */
    case USER_LENT: return dc_rest(h);
    default: return TRUE;               /* GetDC's: nothing happens to it */
    }
}

/* USER32: a DC on the screen with its visible region (screen coordinates)
 * and the position of its (0,0). DeleteDC gives it back. */
EXPORT HDC WINAPI W98RW_GdiScreenDC(HWND hwnd)
{
    HDC h = nresting ? resting[--nresting] : CreateDCA("DISPLAY", NULL, NULL, NULL);
    struct gobj *o = obj_get(h, O_DC);
    if (!o)
        return NULL;
    o->u.dc->user = USER_LENT;
    o->u.dc->hwnd = hwnd;
    o->pid = GetCurrentProcessId();
    return h;
}

/* USER32: 1: a program gets this DC, so DeleteDC leaves it alone until it
 * comes back (0). -1: the window or the class that keeps it is gone.
 * FALSE: it was not a program's. */
EXPORT BOOL WINAPI W98RW_GdiHoldDC(HDC h, int how)
{
    struct gobj *o = obj_get(h, O_DC);
    if (!o)
        return FALSE;
    struct dc *d = o->u.dc;
    if (how < 0)
        return dc_destroy(h);
    if (how) {
        d->user = USER_HELD;
        return TRUE;
    }
    return d->user == USER_HELD && dc_rest(h);
}

FRAME_CODE static void vis_part_cut(struct dc *d)
{
    if (!d->part)
        return;
    struct rl in, all;
    unsigned lost = rl_lost;
    rl_copy(&all, &d->vis);
    in.n = d->part->n;
    for (int i = 0; i < in.n; i++) {
        in.r[i] = d->part->r[i];
        rc_off(&in.r[i], d->org_x, d->org_y);
    }
    rl_and_rl(&d->vis, &in);
    if (rl_lost != lost)                /* rather too much than over another window */
        rl_copy(&d->vis, &all);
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
    vis_part_cut(d);
    dc_update(d);
}

/* USER32: of the window's visible part only what is inside these
 * rectangles (screen coordinates), until the next W98RW_GdiTrackVis: an
 * update region or GetDCEx's region. It goes along with the window. */
FRAME_CODE EXPORT void WINAPI W98RW_GdiVisPart(HDC h, const RECT *r, int n)
{
    struct dc *d = dc_get(h);
    if (!d)
        return;
    mem_free(d->part);
    d->part = mem_alloc_raw(sizeof *d->part + (unsigned)n * sizeof *r);
    if (!d->part)
        return;
    d->part->n = n;
    for (int i = 0; i < n; i++) {
        d->part->r[i] = r[i];
        rc_off(&d->part->r[i], -d->org_x, -d->org_y);
    }
    vis_part_cut(d);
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
    meta_free(d);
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

/* USER32: how many pictures under windows it has, and what is told of the
 * drawing (gdi_over); without a rectangle it says if it wants to hear */
static const u32 no_pictures;
const volatile u32 *gdi_pictures = &no_pictures;
static int (WINAPI *pictures_hear)(HWND, const RECT *);
EXPORT void WINAPI W98RW_GdiOverHook(const volatile u32 *n, int (WINAPI *hear)(HWND, const RECT *))
{
    pictures_hear = hear;
    gdi_pictures = n;
}

/* SetBoundsRect: r in surface coordinates is added to what was drawn. NULL,
 * for lines one pixel wide, whose ends nobody looks at: all of the clip
 * region's box or, without one, of the surface, as on Windows 98. */
void bounds_add(struct dc *d, const RECT *r)
{
    RECT x, *b = &d->bounds_rc;
    if (!r && d->has_clip)
        x = d->clip.box;
    else {
        rc_set(&x, 0, 0, d->s->w, d->s->h);
        if (r)
            x = *r;
        rc_off(&x, -d->org_x, -d->org_y);
    }
    if (x.left >= x.right || x.top >= x.bottom)
        return;
    if (d->bounds & BOUNDS_SET)
        rc_set(&x, imin(x.left, b->left), imin(x.top, b->top), imax(x.right, b->right), imax(x.bottom, b->bottom));
    *b = x;
    d->bounds |= BOUNDS_SET;
}

/* 0: no DC. The rectangle is cut to the surface that the DC has now. */
EXPORT UINT WINAPI GetBoundsRect(HDC h, LPRECT r, UINT flags)
{
    struct dc *d = dc_get(h);
    if (!d)
        return 0;
    RECT x, all;
    rc_set(&all, -d->org_x, -d->org_y, d->s->w - d->org_x, d->s->h - d->org_y);
    int set = d->bounds & BOUNDS_SET && rc_and(&x, &d->bounds_rc, &all);
    if (!set)
        rc_set(&x, 0, 0, 0, 0);         /* Windows 98 leaves rubbish */
    else {
        x.left = dpx(d, x.left);
        x.top = dpy(d, x.top);
        x.right = dpx(d, x.right);
        x.bottom = dpy(d, x.bottom);
    }
    if (r)
        *r = x;
    if (flags & DCB_RESET)
        d->bounds &= ~BOUNDS_SET;
    return set ? DCB_SET : DCB_RESET;
}

/* The answer is the state before. SaveDC and RestoreDC do not know it. */
EXPORT UINT WINAPI SetBoundsRect(HDC h, const RECT *r, UINT flags)
{
    struct dc *d = dc_get(h);
    if (!d)
        return 0;
    UINT was = (d->bounds & BOUNDS_SET ? DCB_SET : DCB_RESET) | (d->bounds & BOUNDS_ON ? DCB_ENABLE : DCB_DISABLE);
    if (flags & DCB_ENABLE)
        d->bounds |= BOUNDS_ON;
    else if (flags & DCB_DISABLE)
        d->bounds &= ~BOUNDS_ON;
    if (flags & DCB_RESET)
        d->bounds &= ~BOUNDS_SET;
    if (r && flags & DCB_ACCUMULATE) {      /* DCB_SET is DCB_RESET and this */
        RECT x;
        lrect(d, &x, r->left, r->top, r->right, r->bottom);
        if (r->left < r->right && r->top < r->bottom)
            bounds_add(d, &x);
    }
    return was;
}

void gdi_over_(struct dc *d, const RECT *r)
{
    if (d->bounds & BOUNDS_ON)
        bounds_add(d, r);
    gdi_over_picture(d, r);
}

void gdi_over_picture(struct dc *d, const RECT *r)
{
    RECT box, x;
    if (!*gdi_pictures || !d->s->is_screen)
        return;
    if (d->vis_track) {
        if (!d->over_gen || d->over_gen != d->vis_gen) {
            d->over = pictures_hear(d->hwnd, NULL);
            d->over_gen = d->vis_gen;
        }
        if (!d->over)
            return;
    }
    if (r)
        box = *r;
    else
        rc_set(&box, 0, 0, d->s->w, d->s->h);
    if (d->has_clip) {
        x = d->clip.box;
        rc_off(&x, d->org_x, d->org_y);
        if (!d->clip.n || !rc_and(&box, &box, &x))
            return;
    }
    if (d->vis_track && d->vis_has_clip && !rc_and(&box, &box, &d->vis_clip))
        return;
    if (!d->part) {
        pictures_hear(d->hwnd, &box);
        return;
    }
    for (int i = 0; i < d->part->n; i++) {
        x = d->part->r[i];
        rc_off(&x, d->org_x, d->org_y);
        if (rc_and(&x, &x, &box))
            pictures_hear(d->hwnd, &x);
    }
}

/* the points of a line one pixel wide */
void gdi_over_points(struct dc *d, const POINT *p, int n)
{
    if (!gdi_told(d) || n < 1)
        return;
    if (d->bounds & BOUNDS_ON)
        bounds_add(d, NULL);
    RECT r = { p->x, p->y, p->x, p->y };
    for (; n > 0; n--, p++) {
        r.left = imin(r.left, p->x);
        r.top = imin(r.top, p->y);
        r.right = imax(r.right, p->x);
        r.bottom = imax(r.bottom, p->y);
    }
    r.right++;
    r.bottom++;
    gdi_over_(d, &r);
}

/* USER32: whether a window is the foreground window or inside it */
static BOOL (WINAPI *in_foreground)(HWND);
static void (WINAPI *palette_tell)(HWND);      /* sends WM_PALETTECHANGED */
EXPORT void WINAPI W98RW_GdiForegroundHook(BOOL (WINAPI *fn)(HWND), void (WINAPI *tell)(HWND))
{
    in_foreground = fn;
    palette_tell = tell;
}

/* the DC of window w (client area or whole window) follows the window
 * from now on; clip (screen coordinates) stays part of it */
EXPORT void WINAPI W98RW_GdiTrackVis(HDC h, HWND w, int client, const RECT *clip)
{
    struct gobj *o = obj_get(h, O_DC);
    struct dc *d = o ? o->u.dc : NULL;
    if (!d)
        return;
    d->hwnd = w;
    d->vis_track = 1;
    d->vis_client = client;
    d->vis_has_clip = clip != NULL;
    if (clip)
        d->vis_clip = *clip;
    if (d->part) {
        mem_free(d->part);
        d->part = NULL;
    }
    d->vis_gen = vis_gen ? *vis_gen : 0;
}

EXPORT_TURN HGDIOBJ WINAPI SelectObject(HDC h, HGDIOBJ o)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    struct gobj *g = obj_get(o, 0);
    if (!d || !g)
        return NULL;
    HGDIOBJ old = NULL;
    if (d->mf) {
        if (g->type == O_BITMAP)
            return NULL;            /* a metafile DC takes no bitmap */
        if (g->type != O_PAL)
            mf_select(d, o);
        if (MF_IS_WMF(d) && g->type == O_RGN)
            return (HGDIOBJ)NULLREGION;
    }
    switch (g->type) {
    case O_PEN: old = d->pen; d->pen = o; break;
    case O_BRUSH:
        if (g->u.brush.unfit)           /* WMF records the selection and reports success */
            return MF_IS_WMF(d) ? d->brush : NULL;
        old = d->brush;
        if (o != old) {                 /* the origin stays the brush's while it is selected */
            d->sel_x = d->brush_x;
            d->sel_y = d->brush_y;
        }
        d->brush = o;
        break;
    case O_FONT: old = d->font; d->font = o; break;
    case O_BITMAP:
        if (!d->def_bitmap)             /* only memory DCs take bitmaps */
            return NULL;
        old = d->bitmap; d->bitmap = o; d->s = g->u.bmp;
        {
            RECT r;
            rc_set(&r, 0, 0, d->s->w, d->s->h);
            if (!d->rec)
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

EXPORT_TURN BOOL WINAPI DeleteObject(HGDIOBJ h)
{
    GDI_TURN;
    struct gobj *o = obj_get(h, 0);
    if (!o || o->type == O_DC || o->type == O_MEMDC || o->type == O_EMF || o->type == O_WMF || o->type == O_CSPACE)
        return FALSE;
    if (o->stock)
        return TRUE;
    if (mf_recorders)               /* else its page is not read for nothing */
        mf_deleted(h);
    switch (o->type) {
    case O_BITMAP: surf_free(o->u.bmp); break;
    case O_BRUSH:
        if (o->u.brush.own && o->u.brush.pattern)
            DeleteObject(o->u.brush.pattern);
        mem_free(o->u.brush.dib);
        break;
    case O_PAL: mem_free(o->u.pal->map15); mem_free(o->u.pal->bg_map15); mem_free(o->u.pal); break;
    case O_RGN: area_free(o->u.rgn); mem_free(o->u.rgn); break;
    }
    obj_free(o);
    return TRUE;
}

/* An object that the system keeps for every process (USER32's brushes and
 * fonts, the clipboard's, a window's region) does not go with the one that
 * happened to make it. */
EXPORT HGDIOBJ WINAPI W98RW_GdiShare(HGDIOBJ h)
{
    struct gobj *o = obj_get(h, 0);
    if (!o)
        return h;
    o->pid = 0;
    if (o->type == O_BRUSH && o->u.brush.own && (o = obj_get(o->u.brush.pattern, 0)) != NULL)
        o->pid = 0;
    return h;
}

/* KERNEL32: process pid ended, its windows are gone. Every object it did
 * not delete goes, as the SDK says: the DCs first, since what is selected
 * into one stays in use. This may run in another process, which ended it. */
PROCESS_END_ENTRY EXPORT void WINAPI W98RW_ProcessEnd(DWORD pid)
{
    int files = pid == GetCurrentProcessId();   /* their handles are still ours to close */
    for (int i = 1; i < obj_top; i++) {
        struct gobj *o = &objs[i];
        if (o->type != O_DC && o->type != O_MEMDC)
            continue;
        if (o->pid == pid) {
            if (!files)
                mf_lose_file(o);
            dc_destroy(I2H(i));
            continue;
        }
        struct gobj *b = o->type == O_MEMDC ? obj_get(o->u.dc->bitmap, O_BITMAP) : NULL;
        if (b && !b->stock && b->pid == pid)
            SelectObject(I2H(i), o->u.dc->def_bitmap);
    }
    for (int i = 1; i < obj_top; i++) {
        struct gobj *o = &objs[i];
        if (o->type == O_FREE || o->pid != pid || o->stock)
            continue;
        HGDIOBJ h = I2H(i);
        if (!files && (o->type == O_EMF || o->type == O_WMF))
            mf_lose_file(o);
        switch (o->type) {
        case O_EMF: DeleteEnhMetaFile(h); break;
        case O_WMF: DeleteMetaFile(h); break;
        case O_CSPACE: DeleteColorSpace(h); break;
        default: DeleteObject(h);
        }
    }
}

EXPORT DWORD WINAPI GetObjectType(HGDIOBJ h)
{
    struct gobj *o = obj_get(h, 0);
    if (!o) {
        SetLastError(ERROR_INVALID_HANDLE);
        return 0;
    }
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
    if (!d || MF_IS_WMF(d))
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
    case O_CSPACE:
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    case O_PEN: {
        LOGPEN l;
        l.lopnStyle = (UINT)o->u.pen.style; l.lopnWidth.x = o->u.pen.width; l.lopnWidth.y = o->u.pen.wy; l.lopnColor = o->u.pen.color;
        if (!out) return sizeof l;
        memcpy(out, &l, (unsigned)imin(n, sizeof l));
        return imin(n, sizeof l);
    }
    case O_BRUSH: {
        if (!out) return sizeof(LOGBRUSH);
        memcpy(out, &o->u.brush.given, (unsigned)imin(n, sizeof(LOGBRUSH)));
        return imin(n, sizeof(LOGBRUSH));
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
            if (s->bih.biCompression == BI_BITFIELDS) {
                ds.dsBitfields[0] = s->rmask; ds.dsBitfields[1] = s->gmask; ds.dsBitfields[2] = s->bmask;
            }
            ds.dshSection = s->section;
        }
        /* Windows 98 SE fills a whole DIBSECTION for a device bitmap too,
         * with nothing after dsBm */
        int want = n >= (int)sizeof ds ? (int)sizeof ds : (int)sizeof(BITMAP);
        if (!out) return want;
        memcpy(out, &ds, (unsigned)imin(n, want));
        return imin(n, want);
    }
    }
    return 0;
}
EXPORT int WINAPI GetObjectW(HGDIOBJ h, int n, void *out) { return GetObjectA(h, n, out); }

EXPORT BOOL WINAPI UnrealizeObject(HGDIOBJ h)
{
    struct gobj *o = obj_get(h, 0);
    if (o && o->type == O_PAL)
        o->u.pal->realized = 0;             /* the next RealizePalette counts its entries again */
    return o != NULL;
}
EXPORT BOOL WINAPI GdiFlush(void)
{
    if (bank_dirty)
        bank_flush();
    return TRUE;
}
EXPORT DWORD WINAPI GdiSetBatchLimit(DWORD n) { return 1; }

/* --------------------------------------------------------------- state */

#define DC_OR(ret) struct dc *d = dc_get(h); if (!d) return ret
#define DC_ASK(ret) DC_OR(ret); if (MF_IS_WMF(d)) return ret

EXPORT COLORREF WINAPI SetTextColor(HDC h, COLORREF c) { DC_OR(CLR_INVALID); MF1(d, MFO_SETTEXTCOLOR, c); COLORREF o = d->text; d->text = c; return o; }
EXPORT COLORREF WINAPI GetTextColor(HDC h) { DC_ASK(CLR_INVALID); return d->text; }
EXPORT COLORREF WINAPI SetBkColor(HDC h, COLORREF c) { DC_OR(CLR_INVALID); MF1(d, MFO_SETBKCOLOR, c); COLORREF o = d->bk; d->bk = c; return o; }
EXPORT COLORREF WINAPI GetBkColor(HDC h) { DC_ASK(CLR_INVALID); return d->bk; }
EXPORT int WINAPI SetBkMode(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETBKMODE, m); int o = d->bkmode; d->bkmode = m; return o; }
EXPORT int WINAPI GetBkMode(HDC h) { DC_ASK(0); return d->bkmode; }
EXPORT int WINAPI SetROP2(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETROP2, m); int o = d->rop2; d->rop2 = m; return o; }
EXPORT int WINAPI GetROP2(HDC h) { DC_ASK(0); return d->rop2; }
EXPORT UINT WINAPI SetTextAlign(HDC h, UINT a) { DC_OR(GDI_ERROR); MF1(d, MFO_SETTEXTALIGN, a); UINT o = (UINT)d->align; d->align = (int)a; return o; }
EXPORT UINT WINAPI GetTextAlign(HDC h) { DC_ASK(GDI_ERROR); return (UINT)d->align; }
EXPORT int WINAPI SetStretchBltMode(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETSTRETCHBLTMODE, m); int o = d->stretch; d->stretch = m; return o; }
EXPORT int WINAPI GetStretchBltMode(HDC h) { DC_ASK(0); return d->stretch; }
EXPORT int WINAPI SetPolyFillMode(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETPOLYFILLMODE, m); int o = d->polyfill; d->polyfill = m; return o; }
EXPORT int WINAPI GetPolyFillMode(HDC h) { DC_ASK(0); return d->polyfill; }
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

/* The mapping modes: the metric and English ones have y growing upwards.
 * On the screen, in its bitmaps and in metafiles an inch is 96 pixels. In a
 * DC with a DIB section it is not: Windows 98 has the numbers of its DIB
 * engine there, 208 by 156 millimetres for 640 by 480 pixels, at every
 * screen size. The mode keeps its extents when another bitmap is selected.
 * MM_ISOTROPIC starts as MM_LOMETRIC each time it is set, MM_ANISOTROPIC
 * with the extents there are. */
EXPORT int WINAPI SetMapMode(HDC h, int m)
{
    static const struct { int inch; short dib[4]; } modes[] = {     /* from MM_LOMETRIC on */
        { 254, { 2080, 1560, 640, -480 } }, { 2540, { 20800, 15600, 640, -480 } },
        { 100, { 325, 325, 254, -254 } }, { 1000, { 1625, 1625, 127, -127 } }, { 1440, { 2340, 2340, 127, -127 } },
    };
    DC_OR(0);
    if (!MF_IS_WMF(d) && (m < MM_TEXT || m > MM_ANISOTROPIC))
        return 0;
    MF1(d, MFO_SETMAPMODE, m);
    int o = d->mapmode;
    d->mapmode = m;
    if (m == MM_ANISOTROPIC)
        return o;
    if (m == MM_TEXT) {
        d->wex = d->wey = d->vex = d->vey = 1;
        return o;
    }
    int k = m == MM_ISOTROPIC ? 0 : m - MM_LOMETRIC;
    if (d->s->is_dib) {
        d->wex = modes[k].dib[0];
        d->wey = modes[k].dib[1];
        d->vex = modes[k].dib[2];
        d->vey = modes[k].dib[3];
    } else {
        d->wex = modes[k].inch;
        d->wey = -modes[k].inch;
        d->vex = d->vey = 96;
    }
    return o;
}
EXPORT int WINAPI GetMapMode(HDC h) { DC_ASK(0); return d->mapmode; }
EXPORT int WINAPI SetTextCharacterExtra(HDC h, int e) { DC_OR(0x80000000); MF1(d, MFO_SETTEXTCHAREXTRA, e); int o = dwx(d, d->extra); d->extra = lwx(d, e); return o; }
EXPORT int WINAPI GetTextCharacterExtra(HDC h) { DC_OR(0x80000000); if (MF_IS_WMF(d)) return 0; return dwx(d, d->extra); }
EXPORT int WINAPI SetRelAbs(HDC h, int m) { DC_OR(0); MF1(d, MFO_SETRELABS, m); int o = d->relabs; d->relabs = m; return o; }
EXPORT BOOL WINAPI SetBrushOrgEx(HDC h, int x, int y, POINT *o)
{
    DC_OR(FALSE);
    if (o) { o->x = d->brush_x; o->y = d->brush_y; }
    MF2(d, MFO_SETBRUSHORG, x, y);
    d->brush_x = (short)x;          /* 16 bits of each, as on Windows 98 */
    d->brush_y = (short)y;
    return TRUE;
}
EXPORT BOOL WINAPI GetBrushOrgEx(HDC h, POINT *o) { DC_ASK(FALSE); o->x = d->brush_x; o->y = d->brush_y; return TRUE; }
EXPORT BOOL WINAPI GetCurrentPositionEx(HDC h, POINT *p) { DC_ASK(FALSE); *p = d->cur; return TRUE; }

#define ORG_FN(name, fx, fy, op, opoff) \
EXPORT BOOL WINAPI Set##name##OrgEx(HDC h, int x, int y, POINT *o) \
{ DC_OR(FALSE); if (o) { o->x = d->fx; o->y = d->fy; } MF2(d, op, x, y); d->fx = x; d->fy = y; return TRUE; } \
EXPORT BOOL WINAPI Get##name##OrgEx(HDC h, POINT *o) { DC_ASK(FALSE); o->x = d->fx; o->y = d->fy; return TRUE; } \
EXPORT BOOL WINAPI Offset##name##OrgEx(HDC h, int x, int y, POINT *o) \
{ \
    DC_OR(FALSE); \
    if (o) { o->x = d->fx; o->y = d->fy; } \
    if (MF_IS_WMF(d)) \
        MF2(d, opoff, x, y); \
    MF2(d, op, d->fx + x, d->fy + y); \
    d->fx += x; d->fy += y; \
    return TRUE; \
}
ORG_FN(Viewport, vp_x, vp_y, MFO_SETVIEWPORTORG, MFO_OFFSETVIEWPORTORG)
ORG_FN(Window, win_x, win_y, MFO_SETWINDOWORG, MFO_OFFSETWINDOWORG)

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
static void old_ext(const struct dc *d, int view, SIZE *o)
{
    if (o) {
        o->cx = view ? d->vex : d->wex;
        o->cy = view ? d->vey : d->wey;
    }
}
static BOOL set_ext(struct dc *d, int view, int x, int y)
{
    if (d->mapmode != MM_ISOTROPIC && d->mapmode != MM_ANISOTROPIC)
        return TRUE;                /* fixed in the other modes, and not an error */
    if (!x || !y)
        return FALSE;
    if (view) { d->vex = x; d->vey = y; }
    else { d->wex = x; d->wey = y; }
    iso_fix(d);
    return TRUE;
}
EXPORT BOOL WINAPI SetViewportExtEx(HDC h, int x, int y, SIZE *o) { DC_OR(FALSE); old_ext(d, 1, o); MF2(d, MFO_SETVIEWPORTEXT, x, y); return set_ext(d, 1, x, y); }
EXPORT BOOL WINAPI SetWindowExtEx(HDC h, int x, int y, SIZE *o) { DC_OR(FALSE); old_ext(d, 0, o); MF2(d, MFO_SETWINDOWEXT, x, y); return set_ext(d, 0, x, y); }
EXPORT BOOL WINAPI GetViewportExtEx(HDC h, SIZE *o) { DC_ASK(FALSE); o->cx = d->vex; o->cy = d->vey; return TRUE; }
EXPORT BOOL WINAPI GetWindowExtEx(HDC h, SIZE *o) { DC_ASK(FALSE); o->cx = d->wex; o->cy = d->wey; return TRUE; }
EXPORT BOOL WINAPI ScaleViewportExtEx(HDC h, int xn, int xd, int yn, int yd, SIZE *o)
{
    DC_OR(FALSE);
    if (!xd || !yd)
        return FALSE;
    old_ext(d, 1, o);
    MF4(d, MFO_SCALEVIEWPORTEXT, xn, xd, yn, yd);
    return set_ext(d, 1, mdiv(d->vex, xn, xd), mdiv(d->vey, yn, yd));
}
EXPORT BOOL WINAPI ScaleWindowExtEx(HDC h, int xn, int xd, int yn, int yd, SIZE *o)
{
    DC_OR(FALSE);
    if (!xd || !yd)
        return FALSE;
    old_ext(d, 0, o);
    MF4(d, MFO_SCALEWINDOWEXT, xn, xd, yn, yd);
    return set_ext(d, 0, mdiv(d->wex, xn, xd), mdiv(d->wey, yn, yd));
}
EXPORT BOOL WINAPI GetDCOrgEx(HDC h, POINT *p) { DC_ASK(FALSE); p->x = d->org_x; p->y = d->org_y; return TRUE; }

EXPORT BOOL WINAPI LPtoDP(HDC h, POINT *p, int n)
{
    DC_ASK(FALSE);
    for (int i = 0; i < n; i++) { p[i].x = lpx(d, p[i].x); p[i].y = lpy(d, p[i].y); }
    return TRUE;
}
EXPORT BOOL WINAPI DPtoLP(HDC h, POINT *p, int n)
{
    DC_ASK(FALSE);
    for (int i = 0; i < n; i++) { p[i].x = dpx(d, p[i].x); p[i].y = dpy(d, p[i].y); }
    return TRUE;
}

EXPORT int WINAPI SaveDC(HDC h)
{
    DC_OR(0);
    MF0(d, MFO_SAVEDC);
    struct dc *c = dc_alloc();
    if (!c)
        return 0;
    memcpy(c, d, __builtin_offsetof(struct dc, vis));
    if (!(path_copy(c, d) & meta_copy(c, d)) || !area_copy(&c->clip, &d->clip)) {
        dc_free(c);
        return 0;
    }
    d->save_next = c;
    return ++d->saved;
}

EXPORT_TURN BOOL WINAPI RestoreDC(HDC h, int level)
{
    GDI_TURN;
    DC_OR(FALSE);
    if (MF_IS_WMF(d))
        MF1(d, MFO_RESTOREDC, level);       /* any number */
    if (level < 0)
        level = d->saved + level + 1;
    if (level < 1 || level > d->saved)
        return FALSE;
    MF1(d, MFO_RESTOREDC, level - d->saved - 1);   /* relative, as metafiles keep it */
    while (d->saved >= level && d->save_next) {
        struct dc *c = d->save_next;
        int ox = d->org_x, oy = d->org_y, bounds = d->bounds;
        RECT bounds_rc = d->bounds_rc;
        HWND w = d->hwnd;
        path_free(d);
        meta_free(d);
        memcpy(d, c, __builtin_offsetof(struct dc, vis));   /* the visible region stays USER's */
        d->org_x = ox; d->org_y = oy; d->hwnd = w;
        d->bounds = bounds; d->bounds_rc = bounds_rc;
        area_copy(&d->clip, &c->clip);
        c->path = NULL;                 /* they are d's now */
        c->meta = NULL;
        struct gobj *b = obj_get(d->bitmap, O_BITMAP);
        if (b && d->def_bitmap)
            d->s = b->u.bmp;
        dc_free(c);
        dc_update(d);
    }
    if (d->mf)
        mf_restored(d);
    return TRUE;
}

/* ------------------------------------------------------------- clipping */

/* Without a clip region the calls that change it start from the whole
 * surface s, in device coordinates, not from what is visible of it. */
static void clip_all(struct dc *d, const struct surf *s)
{
    if (d->rec)
        s = &screen;
    if (!d->has_clip)
        area_rect(&d->clip, -d->org_x, -d->org_y, s->w - d->org_x, s->h - d->org_y);
    d->has_clip = 1;
}

/* What the program sees as visible. A metafile's DC draws nothing, but an
 * enhanced one shows the whole screen; a Windows metafile's has nothing. */
static const struct area *seen(struct dc *d)
{
    static struct area shown;           /* used up before a turn is given */
    if (!d->rec)
        return &d->eff;
    if (!shown.r)
        area_init(&shown);
    area_rect(&shown, 0, 0, 0, 0);
    if (d->rec == REC_EMF)
        visible(d, &shown);
    return &shown;
}

static int clip_done(struct dc *d)
{
    dc_update(d);
    return area_kind(seen(d));
}

/* The clip region becomes the DC's meta region, or cuts it: drawing stays
 * inside, and the DC has no clip region then. */
EXPORT int WINAPI SetMetaRgn(HDC h)
{
    DC_OR(ERROR);
    if (d->rec == REC_WMF)
        return ERROR;
    MF0(d, MFO_SETMETARGN);
    if (d->has_clip && !d->meta) {
        d->meta = mem_alloc_raw(sizeof *d->meta);
        if (!d->meta)
            return ERROR;
        area_init(d->meta);
        area_copy(d->meta, &d->clip);
    } else if (d->has_clip)
        area_combine(d->meta, d->meta, &d->clip, RGN_AND);
    d->has_clip = d->clip.n = 0;
    return clip_done(d);
}

/* r NULL takes the clip region away; what is no region changes nothing.
 * whole: SelectClipRgn, not ExtSelectClipRgn */
static int clip_select(struct dc *d, HRGN r, int mode, int whole)
{
    struct area *x = rgn(r);
    if (!x && (r || mode != RGN_COPY))
        return ERROR;
    if (MF_IS_WMF(d)) {
        if (!d->mf || !r || !whole)
            return ERROR;           /* only SelectClipRgn with a region is recorded */
        mf_cliprgn(d, r, mode);
        return NULLREGION;
    }
    MF(d, mf_cliprgn(d, r, mode));
    if (d->rec && !r && !d->has_clip)
        return NULLREGION;
    if (!x) {
        d->has_clip = d->clip.n = 0;    /* SaveDC need not copy its rectangles */
    } else if (mode == RGN_COPY) {
        d->has_clip = area_copy(&d->clip, x);
    } else {
        clip_all(d, d->s);
        /* modes that do not exist: 0 is like RGN_DIFF, from 6 on x does not count */
        if (mode < RGN_COPY)
            area_combine(&d->clip, &d->clip, x, mode < RGN_AND ? RGN_DIFF : mode);
    }
    return clip_done(d);
}

EXPORT_TURN int WINAPI SelectClipRgn(HDC h, HRGN r)
{
    GDI_TURN;
    DC_OR(ERROR);
    return clip_select(d, r, RGN_COPY, 1);
}
EXPORT_TURN int WINAPI ExtSelectClipRgn(HDC h, HRGN r, int mode)
{
    GDI_TURN;
    DC_OR(ERROR);
    return clip_select(d, r, mode, 0);
}

static int clip_rect(struct dc *d, int l, int t, int r, int b, int mode)
{
    clip_all(d, d->s);
    RECT rc;
    lrect(d, &rc, l, t, r, b);
    rc_off(&rc, -d->org_x, -d->org_y);
    area_combine_rect(&d->clip, rc.left, rc.top, rc.right, rc.bottom, mode);
    return clip_done(d);
}

EXPORT int WINAPI IntersectClipRect(HDC h, int l, int t, int r, int b)
{
    DC_OR(ERROR);
    MF4(d, MFO_INTERSECTCLIP, l, t, r, b);
    return clip_rect(d, l, t, r, b, RGN_AND);
}
EXPORT int WINAPI ExcludeClipRect(HDC h, int l, int t, int r, int b)
{
    DC_OR(ERROR);
    MF4(d, MFO_EXCLUDECLIP, l, t, r, b);
    return clip_rect(d, l, t, r, b, RGN_DIFF);
}
EXPORT int WINAPI OffsetClipRgn(HDC h, int x, int y)
{
    DC_OR(ERROR);
    MF2(d, MFO_OFFSETCLIP, x, y);
    clip_all(d, &screen);               /* also for a bitmap */
    area_off(&d->clip, x, y);
    return clip_done(d);
}
EXPORT int WINAPI GetClipBox(HDC h, RECT *r)
{
    DC_OR(ERROR);
    if (d->rec == REC_WMF)
        return ERROR;
    const struct area *a = seen(d);
    *r = a->box;
    if (a->n) {
        int l = dpx(d, r->left - d->org_x), t = dpy(d, r->top - d->org_y);
        int ri = dpx(d, r->right - d->org_x), b = dpy(d, r->bottom - d->org_y);
        rc_set(r, imin(l, ri), imin(t, b), imax(l, ri), imax(t, b));
    }
    return area_kind(a);
}

/* the region a DC's one is copied to; a handle of either that is wrong:
 * -1 and an error */
static struct area *clip_target(struct dc *d, HRGN r)
{
    struct area *x = d && d->rec != REC_WMF ? rgn(r) : NULL;
    if (!x)
        SetLastError(ERROR_INVALID_HANDLE);
    return x;
}

EXPORT int WINAPI GetClipRgn(HDC h, HRGN r)
{
    struct dc *d = dc_get(h);
    struct area *x = clip_target(d, r);
    if (!x)
        return -1;
    return d->has_clip && area_copy(x, &d->clip);
}
/* GetRandomRgn: 1 (CLIPRGN) gives the application's clip region, 2
 * (METARGN) the meta region, 3 (APIRGN) where both are, 4 (SYSRGN) the
 * visible region in device coordinates, as Windows 9x gives it (NT gives
 * screen coordinates). 1 if copied, 0 if there is none, -1 on error. */
EXPORT int WINAPI GetRandomRgn(HDC h, HRGN r, INT which)
{
    struct dc *d = dc_get(h);
    struct area *x = clip_target(d, r);
    if (!x)
        return -1;
    if (which == 1 || (which == 3 && !d->meta))
        return GetClipRgn(h, r);
    if (d->meta && which == 3 && d->has_clip)
        return area_combine(x, d->meta, &d->clip, RGN_AND);
    if (d->meta && (which == 2 || which == 3))
        return area_copy(x, d->meta);
    if (which != 4)
        return 0;
    area_rect(x, 0, 0, 0, 0);
    for (int i = 0; i < d->vis.n; i++)
        area_combine_rect(x, d->vis.r[i].left, d->vis.r[i].top, d->vis.r[i].right, d->vis.r[i].bottom, RGN_OR);
    area_off(x, -d->org_x, -d->org_y);
    return 1;
}
EXPORT int WINAPI GetMetaRgn(HDC h, HRGN r) { return GetRandomRgn(h, r, 2); }

EXPORT BOOL WINAPI PtVisible(HDC h, int x, int y) { DC_OR(FALSE); return area_hit(seen(d), lx(d, x), ly(d, y)); }
EXPORT BOOL WINAPI RectVisible(HDC h, const RECT *r)
{
    DC_OR(FALSE);
    RECT a;
    lrect(d, &a, r->left, r->top, r->right, r->bottom);
    const struct area *v = seen(d);
    for (int i = 0; i < v->n; i++) {
        RECT x;
        if (rc_and(&x, &a, &v->r[i]))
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
    if (d->mf)
        mf_select(d, p);
    d->pal = p;
    d->pal_bg = bg != 0;
    return o;
}

static int nostatic;

int pal_nostatic(void)
{
    return nostatic;
}
EXPORT DWORD W98RW_GdiPalettePid;    /* who put colours into the hardware palette last (USER32 reads it) */
static HPALETTE pal_cur;             /* the palette realized last */

static void pal_changed(struct gpal *p)
{
    mem_free(p->map15);
    p->map15 = NULL;
    p->mapped = p->realized = p->bg_mapped = 0;
}

/* The places of a logical palette's entries in the hardware palette, as
 * Windows 98 SE gives them (docs/cleanroom/palette-colours.md, PALPROBE
 * /R): entry by entry, a PC_EXPLICIT entry names a hardware entry itself;
 * one with exactly a static colour (black, white...) or the colour of an
 * earlier entry shares that place unless PC_NOCOLLAPSE or PC_RESERVED
 * says to keep it apart; the others take the next free place from 10 to
 * 245 (1 to 254 without static colours). When no place is left an entry
 * takes the nearest colour there is, a PC_RESERVED one entry 0. A palette
 * laid out like the hardware's keeps every entry's number, and
 * InstallShield 5's palette of static colours and black does not wipe
 * what its wizard panel realized. */
#define PAL_OWN 1               /* pal_place: the entry's colour goes into the hardware palette */

static u32 pe_rgb(const PALETTEENTRY *e) { return (u32)RGB(e->peRed, e->peGreen, e->peBlue); }
static u32 rq_rgb(const RGBQUAD *q) { return (u32)RGB(q->rgbRed, q->rgbGreen, q->rgbBlue); }
static u32 rq_all(const RGBQUAD *q) { u32 v; __builtin_memcpy(&v, q, sizeof v); return v; }
static int pal_is_static(int j) { return nostatic ? j == 0 || j == 255 : j < 10 || j >= 246; }

static void place(const struct gpal *p, u8 *used, u32 *hw, u8 *slot, u8 *own)
{
    /* hash chains of the hardware entries that can be shared */
    short head[64], next[256];
    memset(head, 0xFF, sizeof head);
#define PAL_HASH(c) (((c) ^ (c) >> 7 ^ (c) >> 14) & 63)
    for (int j = 255; j >= 0; j--) {
        if (!used[j])
            continue;
        u32 c = hw[j] = rq_rgb(&screen_pal[j]);
        next[j] = head[PAL_HASH(c)];
        head[PAL_HASH(c)] = (short)j;
    }
    int free_at = 0, left = 0;
    u8 late[256];
    for (int i = 0; i < p->n; i++) {
        const PALETTEENTRY *e = &p->e[i];
        u32 c = pe_rgb(e);
        own[i] = 0;
        if (e->peFlags & PC_EXPLICIT) {
            slot[i] = e->peRed;
            continue;
        }
        if (!(e->peFlags & (PC_NOCOLLAPSE | PC_RESERVED))) {
            int j = head[PAL_HASH(c)];
            while (j >= 0 && hw[j] != c)
                j = next[j];
            if (j >= 0) {
                slot[i] = (u8)j;
                continue;
            }
        }
        while (free_at < 256 && used[free_at])
            free_at++;
        if (free_at == 256) {
            slot[i] = 0;
            if (!(e->peFlags & PC_RESERVED))
                late[left++] = (u8)i;
            continue;
        }
        int j = free_at;
        used[j] = 1;
        hw[j] = c;
        slot[i] = (u8)j;
        own[i] = PAL_OWN;
        if (!(e->peFlags & PC_RESERVED)) {
            next[j] = head[PAL_HASH(c)];
            head[PAL_HASH(c)] = (short)j;
        }
    }
    for (int k = 0; k < left; k++) {
        const PALETTEENTRY *e = &p->e[late[k]];
        u32 bd = ~0u;
        for (int j = 0; j < 256 && bd; j++) {
            if (!used[j])
                continue;
            int dr = e->peRed - (int)GetRValue(hw[j]), dg = e->peGreen - (int)GetGValue(hw[j]);
            int db = e->peBlue - (int)GetBValue(hw[j]);
            u32 d = (u32)(dr * dr + dg * dg + db * db);
            if (d < bd) { bd = d; slot[late[k]] = (u8)j; }
        }
    }
}

/* the places in the foreground: only the static colours are taken */
static void pal_place(struct gpal *p)
{
    if (p->mapped && p->map_nostatic == nostatic) {
        if (p->map_gen == screen_pal_gen)
            return;
        /* the hardware palette changed: do the static colours differ? */
        int same = 1;
        for (int j = 0; j < 256 && same; j++)
            if (pal_is_static(j))
                same = rq_rgb(&screen_pal[j]) == p->hw[j];
        p->map_gen = screen_pal_gen;
        if (same)
            return;
        mem_free(p->map15);
        p->map15 = NULL;
    }
    u8 used[256];
    for (int j = 0; j < 256; j++)
        used[j] = (u8)pal_is_static(j);
    place(p, used, p->hw, p->slot, p->own);
    p->mapped = 1;
    p->map_nostatic = nostatic;
    p->map_gen = screen_pal_gen;
}

/* the entry of p nearest to c, the first of equals */
static u32 pal_entry(const struct gpal *p, COLORREF c)
{
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c), best = 0;
    u32 bd = ~0u;
    for (int i = 0; i < p->n && bd; i++) {
        int dg = g - p->e[i].peGreen;
        u32 d = (u32)(dg * dg);
        if (d >= bd)
            continue;
        int dr = r - p->e[i].peRed, db = b - p->e[i].peBlue;
        d += (u32)(dr * dr + db * db);
        if (d < bd) { bd = d; best = i; }
    }
    return (u32)best;
}

/* The last colours of colour tables and their places: colour | place << 24,
 * each at the hash of its colour. */
#define PAL_TABLE_LAST 1024
static u32 table_hash(u32 c) { return c * 0x9E3779B1u >> 22; }
_Static_assert(PAL_TABLE_LAST == 1 << (32 - 22), "table_hash");

/* The last whole colour table and its places: a video's frames have the same
 * one again and again. n: 0, none yet. */
struct pal_last {
    int n;
    RGBQUAD c[256];
    u8 at[256];
};
#define PAL_MAPS (32768 + 4096 + PAL_TABLE_LAST * 4)    /* what is before it in a palette's maps */

/* a palette's maps, NULL: no memory */
static u8 *pal_maps(u8 **map)
{
    if (!*map && (*map = mem_alloc(PAL_MAPS + sizeof(struct pal_last))))
        ((u32 *)(*map + 32768 + 4096))[0] = 1;      /* 0 there would be an answer */
    return *map;
}

/* DC d's palette is on the screen the one of the background */
static int pal_behind(const struct dc *d, const struct gpal *p) { return d->pal_bg && p->bg_mapped && d->s->is_screen; }

/* what pal_screen_index has answered in DC d so far, by the cells of 15 bits
 * (r << 10 | g << 5 | b): 0 is an answer or none yet. NULL: it has no
 * palette of its own, or no memory. */
const u8 *pal_cells(const struct dc *d)
{
    struct gpal *p = d->pal && d->pal != stock(DEFAULT_PALETTE) ? pal(d->pal) : NULL;
    if (!p || !p->n)
        return NULL;
    pal_place(p);
    return pal_maps(pal_behind(d, p) ? &p->bg_map15 : &p->map15);
}

/* The screen index colour c has in DC d, as if its palette were realized: the nearest of hp's entries where RealizePalette puts
 * them. Windows matches the colours of a DIB to the DC's logical palette
 * this way, so a program that converts its bitmaps before it realizes its
 * palette (Winamp) gets them right. ~0 for the default palette. */
static u32 pal_index(const struct dc *d, COLORREF c, int table)
{
    struct gpal *p = d->pal && d->pal != stock(DEFAULT_PALETTE) ? pal(d->pal) : NULL;
    if (!p || !p->n)
        return ~0u;
    pal_place(p);
    int bg = pal_behind(d, p);
    const u8 *slot = bg ? p->bg_slot : p->slot;
    u8 **map = bg ? &p->bg_map15 : &p->map15;
    if (c & 0x01000000)                     /* PALETTEINDEX */
        return slot[(int)(c & 0xFFFF) < p->n ? (int)(c & 0xFFFF) : 0];   /* past the end: entry 0, as SE */
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    u32 key = (u32)(r >> 3) << 10 | (u32)(g >> 3) << 5 | (u32)(b >> 3);
    if (!pal_maps(map))
        return (u32)screen_index(c & 0xFFFFFF);
    if (table) {        /* its colours are matched as they are */
        u32 *last = (u32 *)(*map + 32768 + 4096) + table_hash(c &= 0xFFFFFF);
        if ((*last & 0xFFFFFF) != c)
            *last = c | (u32)slot[pal_entry(p, c)] << 24;
        return *last >> 24;
    }
    u8 *ok = *map + 32768;
    if (ok[key >> 3] & (1 << (key & 7)))
        return (*map)[key];
    /* Windows 98 SE (PALPROBE /B): the nearest entry of the logical
     * palette alone, never a static colour, by plain distance from the
     * middle of the colour's 15-bit cell; the first entry on a tie */
    u32 best = slot[pal_entry(p, (c & 0xF8F8F8) | 0x040404)];
    (*map)[key] = (u8)best;
    ok[key >> 3] |= (u8)(1 << (key & 7));
    return best;
}

u32 pal_screen_index(const struct dc *d, COLORREF c) { return pal_index(d, c, 0); }
u32 pal_table_index(const struct dc *d, COLORREF c) { return pal_index(d, c & 0xFFFFFF, 1); }

/* the same for all pixels of src, a bitmap with a colour table, into map */
void pal_table_indexes(const struct dc *d, struct surf *src, u32 *map)
{
    struct gpal *p = d->pal ? pal(d->pal) : NULL;
    struct pal_last *l = NULL;
    const int n = 1 << src->bpp;
    if (n == 256 && src->npal == 256 && !src->pal_is_screen && p && pal_table_index(d, 0) != ~0u) {
        /* (the call has put the palette's maps in order) */
        u8 *maps = pal_behind(d, p) ? p->bg_map15 : p->map15;
        l = maps ? (struct pal_last *)(maps + PAL_MAPS) : NULL;
    }
    if (l && l->n && !memcmp(l->c, src->pal, sizeof l->c)) {
        for (int i = 0; i < 256; i++)
            map[i] = l->at[i];
        return;
    }
    for (int i = 0; i < n; i++)
        map[i] = pal_table_index(d, px_rgb(src, (u32)i));
    if (l) {
        l->n = 0;
        memcpy(l->c, src->pal, sizeof l->c);
        for (int i = 0; i < 256; i++)
            l->at[i] = (u8)map[i];
        l->n = 256;
    }
}

static const struct gpal *dc_palette(const struct dc *d)
{
    struct gpal *p = d && d->pal ? pal(d->pal) : NULL;
    return p && p->n ? p : pal(stock(DEFAULT_PALETTE));
}

/* The colours of a bitmap like the 8-bit screen under the DC's palette: its
 * entries where RealizePalette puts them. At the places it leaves alone SE
 * has black, here is what the screen shows. */
void pal_view(const struct dc *d, RGBQUAD *q)
{
    struct gpal *p = (struct gpal *)dc_palette(d);
    memcpy(q, screen_pal, sizeof screen_pal);
    if (p == pal(stock(DEFAULT_PALETTE)))
        return;
    pal_place(p);
    for (int i = 0; i < p->n; i++)
        if (p->own[i])
            q[p->slot[i]] = pe_quad(p->e[i]);
}

/* What a stretch of such a bitmap onto itself makes of its indexes in d:
 * those where the DC's palette has an entry stay, the others become its
 * first entry's. 1: some change. */
int pal_stays(const struct dc *d, u32 *map)
{
    struct gpal *p = (struct gpal *)dc_palette(d);
    int plain = p == pal(stock(DEFAULT_PALETTE)), n = 0;
    u8 stays[256] = { 0 };
    if (!plain)
        pal_place(p);
    const u8 *slot = pal_behind(d, p) ? p->bg_slot : p->slot;
    const u32 first = plain || !p->n ? 0 : slot[0];
    for (int i = 0; i < p->n; i++)
        stays[plain ? i < 10 ? i : 236 + i : slot[i]] = 1;
    for (int i = 0; i < 256; i++) {
        map[i] = stays[i] ? (u32)i : first;
        n += stays[i];
    }
    return n < 256;
}

int pal_colors(const struct dc *d, RGBQUAD *q, int most)
{
    const struct gpal *p = dc_palette(d);
    for (int i = 0; i < p->n && p->n <= most; i++)
        q[i] = pe_quad(p->e[i]);
    return p->n;
}

/* The colour table that GetDIBits writes with DIB_PAL_COLORS (docs/cleanroom/colours.md):
 * for each colour the nearest entry of the DC's palette. screen: they are
 * the 256 of the hardware palette, and each one says which entry
 * RealizePalette puts there, the first of several, 0 for none. */
void pal_words(const struct dc *d, const RGBQUAD *q, int n, int screen, WORD *w)
{
    struct gpal *p = (struct gpal *)dc_palette(d);
    if (screen) {
        memset(w, 0, 512);
        int own = p != pal(stock(DEFAULT_PALETTE));
        if (own)
            pal_place(p);
        for (int i = p->n - 1; i >= 0; i--)
            w[own ? p->slot[i] : i < 10 ? i : 236 + i] = (WORD)i;
        return;
    }
    /* 256 colours take 65536 distances: a picture fetched in strips asks again
     * for the same ones */
    static struct { volatile LONG busy; int n, palette; RGBQUAD q[256]; PALETTEENTRY e[256]; WORD w[256]; } last;
    int keep = n == 256 && !__sync_lock_test_and_set(&last.busy, 1);
    if (keep && last.n == n && last.palette == p->n && !memcmp(last.q, q, sizeof last.q) &&
        !memcmp(last.e, p->e, (unsigned)p->n * sizeof *p->e)) {
        memcpy(w, last.w, sizeof last.w);
    } else {
        for (int i = 0; i < n; i++)
            w[i] = (WORD)pal_entry(p, rq_rgb(&q[i]));
        if (keep) {
            last.n = n;
            last.palette = p->n;
            memcpy(last.q, q, sizeof last.q);
            memcpy(last.e, p->e, (unsigned)p->n * sizeof *p->e);
            memcpy(last.w, w, sizeof last.w);
        }
    }
    if (keep)
        __sync_lock_release(&last.busy);
}

/* the entries of q that differ from the hardware palette go there: the DAC
 * and the colour caches stay as they are when nothing changes (programs
 * realize their palette at every paint). 1: some did */
static int pal_load(const RGBQUAD *q)
{
    int lo = 0, hi = 255;
    while (lo < 256 && rq_all(&q[lo]) == rq_all(&screen_pal[lo])) lo++;
    if (lo == 256)
        return 0;
    while (rq_all(&q[hi]) == rq_all(&screen_pal[hi])) hi--;
    disp_set_pal(lo, hi - lo + 1, &q[lo]);
    W98RW_GdiPalettePid = GetCurrentProcessId();
    return 1;
}

/* The places in the hardware palette that belong to the palette in the
 * foreground (or DirectDraw's) and to those realized behind it since: a
 * palette in the background never changes them. */
static u8 claimed[256];
/* The palette whose claim that is, when nothing else has claimed a place
 * since, and screen_pal_gen then: to realize it again does nothing
 * (a video does so at every frame). */
static const struct gpal *settled;
static u32 settled_gen;

void pal_claim(int all)
{
    memset(claimed, all, sizeof claimed);
    settled = NULL;
}

/* A palette selected with bForceBackground (Smacker realizes a black one
 * so): its entries share the colours that are there and take only places
 * that belong to nobody. The number of entries whose place changed. */
static UINT realize_behind(struct gpal *p)
{
    if (p->bg_mapped && p->bg_gen == screen_pal_gen)
        return 0;
    u8 used[256], slot[256], own[256];
    u32 hw[256];
    for (int j = 0; j < 256; j++)
        used[j] = (u8)(claimed[j] || pal_is_static(j));
    place(p, used, hw, slot, own);
    if (!p->bg_mapped) {
        if (p->realized)
            memcpy(p->bg_slot, p->slot, sizeof p->bg_slot);
        else
            memset(p->bg_slot, 0, sizeof p->bg_slot);
    }
    RGBQUAD q[256];
    memcpy(q, screen_pal, sizeof q);
    UINT n = 0;
    for (int i = 0; i < p->n; i++) {
        n += slot[i] != p->bg_slot[i];
        p->bg_slot[i] = slot[i];
        if (own[i]) {
            claimed[slot[i]] = 1;
            settled = NULL;
            q[slot[i]] = pe_quad(p->e[i]);
        }
    }
    pal_load(q);
    mem_free(p->bg_map15);
    p->bg_map15 = NULL;
    p->bg_mapped = 1;
    p->bg_gen = screen_pal_gen;
    return n;
}

/* What RealizePalette returns when p is realized as how: every entry the
 * first time in front and after a change of the palette; its own colours
 * when it was behind and is in front now, or the other way; 0 again.
 * Programs repaint when it is not 0. */
enum { PAL_FRONT = 1, PAL_BEHIND };
static UINT realized_now(struct gpal *p, int how)
{
    int was = p->realized, n = 0;
    if (was == how)
        return 0;
    p->realized = (u8)how;
    if (!was && how == PAL_FRONT)
        return (UINT)p->n;
    for (int i = 0; i < p->n; i++)
        n += p->own[i];
    return (UINT)n;
}

/* the selected palette goes into the hardware palette, each entry where
 * pal_place puts it, as Windows does for the foreground window */
EXPORT UINT WINAPI RealizePalette(HDC h)
{
    DC_OR(GDI_ERROR);
    MF0(d, MFO_REALIZEPALETTE);
    struct gpal *p = pal(d->pal);
    if (!p || d->pal == stock(DEFAULT_PALETTE) || !d->s->pal_is_screen)
        return 0;
    /* a window behind the foreground one: its entries have the places they
     * would have in front, and nothing changes in the hardware palette
     * (InstallShield 5's full-screen window repaints with a black palette
     * under its wizard panel, whose picture keeps its colours) */
    int behind = d->hwnd && in_foreground && !in_foreground(d->hwnd);
    if (!behind && d->pal_bg)
        return d->s->is_screen ? realize_behind(p) : 0;
    if (!behind && p == settled && p->realized == PAL_FRONT && p->mapped && p->map_nostatic == nostatic &&
        settled_gen == screen_pal_gen) {
        pal_cur = d->pal;
        return 0;
    }
    pal_place(p);
    UINT n = realized_now(p, behind ? PAL_BEHIND : PAL_FRONT);
    if (behind)
        return n;
    RGBQUAD q[256];
    memcpy(q, screen_pal, sizeof q);
    pal_claim(0);
    for (int i = 0; i < p->n; i++)
        if (p->own[i])
            claimed[p->slot[i]] = 1, q[p->slot[i]] = pe_quad(p->e[i]);
    int changed = pal_load(q);
    p->map_gen = screen_pal_gen;    /* only its own entries changed, no static colour */
    settled = p;
    settled_gen = screen_pal_gen;
    pal_cur = d->pal;
    if (changed && d->hwnd && palette_tell)
        palette_tell(d->hwnd);
    return n;
}

/* USER32, when process pid ends: if it was the last to put its colours
 * into the hardware palette, the desktop gets its own palette back (as
 * Windows 98's desktop looks again after a 256-colour installer ends) and
 * 1 says that everything has to be repainted */
EXPORT int WINAPI W98RW_GdiPaletteProcessEnd(DWORD pid)
{
    cursor_process_end(pid);
    if (!W98RW_GdiPalettePid || pid != W98RW_GdiPalettePid)
        return 0;
    W98RW_GdiPalettePid = 0;
    nostatic = 0;
    pal_claim(0);
    if (!screen.pal_is_screen || screen.bpp != 8)
        return 0;
    disp_default_pal();
    return 1;
}
EXPORT UINT WINAPI SetSystemPaletteUse(HDC h, UINT u)
{
    UINT o = nostatic ? SYSPAL_NOSTATIC : SYSPAL_STATIC;
    int on = u == SYSPAL_NOSTATIC;
    if (nostatic && !on && screen.pal_is_screen && screen.bpp == 8) {
        /* the static colours come back at once, as on Windows 98 SE */
        RGBQUAD q[256], s[256];
        disp_static_pal(s);
        memcpy(q, screen_pal, sizeof q);
        for (int j = 0; j < 256; j++)
            if (j < 10 || j >= 246)
                q[j] = s[j];
        pal_load(q);
    }
    if (on != nostatic)
        pal_claim(0);
    nostatic = on;
    return o;
}
EXPORT UINT WINAPI GetSystemPaletteUse(HDC h) { return nostatic ? SYSPAL_NOSTATIC : SYSPAL_STATIC; }
EXPORT UINT WINAPI GetSystemPaletteEntries(HDC h, UINT first, UINT n, PALETTEENTRY *e)
{
    struct dc *d = dc_get(h);
    if (d && MF_IS_WMF(d))
        return 0;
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
/* AnimatePalette changes the PC_RESERVED entries among the n, in the
 * logical palette and, while it is the realized one, on the screen */
EXPORT BOOL WINAPI AnimatePalette(HPALETTE h, UINT first, UINT n, const PALETTEENTRY *e)
{
    struct gpal *p = pal(h);
    if (!p || h == stock(DEFAULT_PALETTE))
        return FALSE;
    int hw = pal_cur == h && W98RW_GdiPalettePid == GetCurrentProcessId() && p->realized;
    if (hw)
        pal_place(p);
    RGBQUAD q[256];
    memcpy(q, screen_pal, sizeof q);
    for (UINT k = 0; k < n && first + k < (UINT)p->n; k++) {
        PALETTEENTRY *o = &p->e[first + k];
        if (!(o->peFlags & PC_RESERVED))
            continue;
        *o = e[k];
        if (hw && p->own[first + k])
            q[p->slot[first + k]] = pe_quad(e[k]);
    }
    settled = NULL;                     /* its colours are to be loaded when it is realized */
    mem_free(p->map15);
    p->map15 = NULL;
    if (hw) {
        pal_load(q);
        p->map_gen = screen_pal_gen;
    }
    return TRUE;
}
EXPORT UINT WINAPI GetNearestPaletteIndex(HPALETTE h, COLORREF c)
{
    struct gpal *p = pal(h);
    if (!p || !p->n)
        return CLR_INVALID;
    return pal_entry(p, c);
}
EXPORT BOOL WINAPI UpdateColors(HDC h) { return TRUE; }

/* ----------------------------------------------------------- device caps */

EXPORT int WINAPI GetDeviceCaps(HDC h, int i)
{
    disp_init();
    struct dc *d = dc_get(h);
    if (h && !d)
        return 0;                       /* deleted, or no DC at all */
    if (d && MF_IS_WMF(d))
        return i == TECHNOLOGY ? DT_METAFILE : 0;
    struct surf *s = d ? d->s : &screen;
    if (d && d->def_bitmap)
        s = &screen;                    /* memory DCs report the display */
    switch (i) {
    case DRIVERVERSION: return 0x400;
    case TECHNOLOGY: return DT_RASDISPLAY;     /* an enhanced metafile's too */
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
    case COLORRES: return s->bpp <= 8 ? 18 : 0;     /* Windows 98 has VREFRESH and DESKTOPHORZRES 0 too */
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

/* Pixel formats belong to OpenGL (docs/cleanroom/opengl.md): OPENGL32.DLL
 * has these calls under names with wgl. It is private to each process and
 * GDI32's data is not, so its functions are looked up every time. */
static FARPROC opengl(const char *name)
{
    HMODULE m = GetModuleHandleA("OPENGL32.DLL");
    if (!m)
        m = LoadLibraryA("OPENGL32.DLL");
    return m ? GetProcAddress(m, name) : NULL;
}
EXPORT int WINAPI ChoosePixelFormat(HDC h, const PIXELFORMATDESCRIPTOR *pfd)
{
    int (WINAPI *f)(HDC, const PIXELFORMATDESCRIPTOR *) = (void *)opengl("wglChoosePixelFormat");
    return f ? f(h, pfd) : 0;
}
EXPORT int WINAPI GetPixelFormat(HDC h)
{
    int (WINAPI *f)(HDC) = (void *)opengl("wglGetPixelFormat");
    return f ? f(h) : 0;
}
EXPORT BOOL WINAPI SetPixelFormat(HDC h, int i, const PIXELFORMATDESCRIPTOR *pfd)
{
    BOOL (WINAPI *f)(HDC, int, const PIXELFORMATDESCRIPTOR *) = (void *)opengl("wglSetPixelFormat");
    return f && f(h, i, pfd);
}
EXPORT int WINAPI DescribePixelFormat(HDC h, int i, UINT n, LPPIXELFORMATDESCRIPTOR pfd)
{
    int (WINAPI *f)(HDC, int, UINT, LPPIXELFORMATDESCRIPTOR) = (void *)opengl("wglDescribePixelFormat");
    return f ? f(h, i, n, pfd) : 0;
}
EXPORT BOOL WINAPI SwapBuffers(HDC h)
{
    BOOL (WINAPI *f)(HDC) = (void *)opengl("wglSwapBuffers");
    return f && f(h);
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
