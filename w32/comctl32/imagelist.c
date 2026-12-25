/* COMCTL32.DLL for win98rw: image lists.
 *
 * An image list keeps its images in a sheet four images wide: a DIB section
 * of the depth asked for (four bits when none is), or for ILC_COLORDDB a
 * bitmap of the screen. With ILC_MASK the masks are in a second sheet, a
 * monochrome bitmap: 1 = transparent. Where the mask is 1 the image has the
 * list's background colour, or black without one, so an image on its own
 * background is one copy. What Windows 98 SE does was taken from
 * tests/guitest/commctl.c, which checks it.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define IL_TILES 4
struct _IMAGELIST {
    u32 magic;
    int cx, cy, n, cap, grow;
    UINT flags;
    HBITMAP img, mask;
    int bpp;                    /* of the DIB section, 0 for a screen bitmap */
    u8 *bits;                   /* its pixels, bottom row first */
    int table_set;              /* the first bitmap gave the list its colours */
    COLORREF bk;
    int overlay[16];
    int common;                 /* every process uses it (W98RW_ImageListShare) */
    LONG sheet;                 /* another number for each new img and mask */
};
#define IL_MAGIC 0x4C4D4949u
#define ROP_DSna 0x00220326     /* black where the source is white */
#define ROP_DPa  0x00A000C9
#define ROP_DPo  0x00FA0089

/* the image list behind a handle, NULL for anything else: programs pass
 * handles they never made or have destroyed */
static struct _IMAGELIST *IL(HIMAGELIST h)
{
    return !((u32)h & 3) && !IsBadReadPtr(h, sizeof *h) && h->magic == IL_MAGIC ? h : NULL;
}

/* A memory DC with a bitmap in it. */
struct mdc { HDC dc; HGDIOBJ old; };
static struct mdc with(HBITMAP b)
{
    struct mdc m = { CreateCompatibleDC(NULL), NULL };
    m.old = SelectObject(m.dc, b);
    return m;
}
static void done(struct mdc m)
{
    SelectObject(m.dc, m.old);
    DeleteDC(m.dc);
}

/* DCs that keep the sheets of a list selected from one image to the next
 * (struct il_hold, cc.h). The sheets may have changed since. */
static void hold(struct il_hold *k, struct _IMAGELIST *l)
{
    if (k->img && k->sheet == l->sheet)
        return;
    if (!k->img)
        k->img = CreateCompatibleDC(NULL);
    SelectObject(k->img, l->img);
    if (l->mask) {
        if (!k->mask)
            k->mask = CreateCompatibleDC(NULL);
        SelectObject(k->mask, l->mask);
    }
    k->sheet = l->sheet;
}
void il_release(struct il_hold *k)
{
    if (k->img)
        DeleteDC(k->img);
    if (k->mask)
        DeleteDC(k->mask);
    k->img = k->mask = NULL;
}

static int col_of(struct _IMAGELIST *l, int i) { return i % IL_TILES * l->cx; }
static int row_of(struct _IMAGELIST *l, int i) { return i / IL_TILES * l->cy; }
static int rows_for(int cap) { return cap > 0 ? (cap + IL_TILES - 1) / IL_TILES : 1; }
static COLORREF under(const struct _IMAGELIST *l) { return l->bk == CLR_NONE || l->bk == CLR_DEFAULT ? 0 : l->bk; }
static u32 stride_of(int w, int bpp) { return ((u32)w * (u32)bpp + 31) / 32 * 4; }

/* ---- sheets ---- */

/* the colours of a list with 4 or 8 bits before a bitmap brings its own */
static void default_table(int bpp, RGBQUAD *q)
{
    static const u32 vga[16] = { 0x000000, 0x800000, 0x008000, 0x808000, 0x000080, 0x800080, 0x008080, 0xC0C0C0,
                                 0x808080, 0xFF0000, 0x00FF00, 0xFFFF00, 0x0000FF, 0xFF00FF, 0x00FFFF, 0xFFFFFF };
    if (bpp == 4) {
        memcpy(q, vga, sizeof vga);
        return;
    }
    PALETTEENTRY e[256];
    HPALETTE p = CreateHalftonePalette(NULL);
    memset(e, 0, sizeof e);
    GetPaletteEntries(p, 0, 256, e);
    DeleteObject(p);
    for (int i = 0; i < 256; i++) {
        q[i].rgbRed = e[i].peRed;
        q[i].rgbGreen = e[i].peGreen;
        q[i].rgbBlue = e[i].peBlue;
        q[i].rgbReserved = 0;
    }
}

static HBITMAP dib_sheet(int w, int h, int bpp, const RGBQUAD *table, u8 **bits)
{
    struct { BITMAPINFOHEADER h; RGBQUAD q[256]; } bi;
    memset(&bi.h, 0, sizeof bi.h);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = w;
    bi.h.biHeight = h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bpp;
    if (bpp <= 8)
        memcpy(bi.q, table, sizeof(RGBQUAD) << bpp);
    HBITMAP b = CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)bits, NULL, 0);
    return b;
}

static LONG sheets;             /* the last number given to a pair of sheets */

static void free_sheets(struct _IMAGELIST *l)
{
    if (l->img)
        DeleteObject(l->img);
    if (l->mask)
        DeleteObject(l->mask);
}

/* new sheets with room for cap images, the images there are kept; the old
 * sheets go unless they are another list's */
static int resize(struct _IMAGELIST *l, int cap, int leave)
{
    int w = l->cx * IL_TILES, h = l->cy * rows_for(cap);
    int keep = l->n < cap ? l->n : cap;
    HBITMAP img, mask = NULL;
    u8 *bits = NULL;
    if (l->bpp) {
        RGBQUAD q[256];
        if (l->bpp <= 8) {
            if (l->img) {
                struct mdc m = with(l->img);
                GetDIBColorTable(m.dc, 0, 1u << l->bpp, q);
                done(m);
            } else {
                default_table(l->bpp, q);
            }
        }
        img = dib_sheet(w, h, l->bpp, q, &bits);
    } else {
        HDC s = GetDC(NULL);
        img = CreateCompatibleBitmap(s, w, h);
        ReleaseDC(NULL, s);
    }
    if (!img)
        return 0;
    if (l->flags & ILC_MASK && !(mask = CreateBitmap(w, h, 1, 1, NULL))) {
        DeleteObject(img);
        return 0;
    }
    struct mdc d = with(img), s = { NULL, NULL };
    PatBlt(d.dc, 0, 0, w, h, BLACKNESS);
    int old = keep ? rows_for(keep) * l->cy : 0;
    if (old) {
        s = with(l->img);
        BitBlt(d.dc, 0, 0, w, old, s.dc, 0, 0, SRCCOPY);
    }
    if (mask) {
        SelectObject(d.dc, mask);
        PatBlt(d.dc, 0, 0, w, h, WHITENESS);
        if (old) {
            SelectObject(s.dc, l->mask);
            BitBlt(d.dc, 0, 0, w, old, s.dc, 0, 0, SRCCOPY);
        }
    }
    if (old)
        done(s);
    done(d);
    if (!leave)
        free_sheets(l);
    l->img = img;
    l->mask = mask;
    if (l->common) {
        cc_share(img);
        cc_share(mask);
    }
    l->sheet = InterlockedIncrement(&sheets);
    l->bits = bits;
    l->cap = cap;
    return 1;
}

/* room for k more images: a list is made larger when it gets full */
static int reserve(struct _IMAGELIST *l, int k)
{
    if (l->n + k < l->cap)
        return 1;
    return resize(l, l->cap + (k > l->grow ? k : l->grow) + 1, 0);
}

/* the pixel value of a colour in the list's DIB section */
static u32 pixel_for(struct _IMAGELIST *l, COLORREF c)
{
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    if (l->bpp > 16)
        return (u32)(r << 16 | g << 8 | b);
    if (l->bpp == 16)
        return (u32)(r >> 3 << 10 | g >> 3 << 5 | b >> 3);
    RGBQUAD q[256];
    struct mdc m = with(l->img);
    int n = (int)GetDIBColorTable(m.dc, 0, 1u << l->bpp, q), best = 0;
    u32 least = ~0u;
    done(m);
    for (int i = 0; i < n; i++) {
        int dr = q[i].rgbRed - r, dg = q[i].rgbGreen - g, db = q[i].rgbBlue - b;
        u32 dist = (u32)(dr * dr + dg * dg + db * db);
        if (dist < least) {
            least = dist;
            best = i;
        }
    }
    return (u32)best;
}

/* The pixels of images i to i + k - 1 that the mask leaves out get the
 * list's background. A DIB section's are written themselves: with colours
 * of its own no index need be black, which raster operations rely on. */
static void paint_under(struct _IMAGELIST *l, int i, int k)
{
    if (!l->mask || k <= 0 || !l->cx || !l->cy)
        return;
    struct mdc m = with(l->mask);
    int top = row_of(l, i), w = l->cx * IL_TILES;
    if (!l->bpp) {
        struct mdc d = with(l->img);
        for (; k > 0; k--, i++) {
            int x = col_of(l, i), y = row_of(l, i);
            SetTextColor(d.dc, 0);
            SetBkColor(d.dc, RGB(255, 255, 255));
            BitBlt(d.dc, x, y, l->cx, l->cy, m.dc, x, y, ROP_DSna);
            SetBkColor(d.dc, under(l));
            BitBlt(d.dc, x, y, l->cx, l->cy, m.dc, x, y, SRCPAINT);
        }
        done(d);
        done(m);
        return;
    }
    static const RGBQUAD bw[2] = { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } };
    int h = row_of(l, i + k - 1) + l->cy - top;
    u8 *mb;
    HBITMAP copy = dib_sheet(w, h, 1, bw, &mb);
    if (copy) {
        struct mdc c = with(copy);
        BitBlt(c.dc, 0, 0, w, h, m.dc, 0, top, SRCCOPY);
        GdiFlush();
        u32 v = pixel_for(l, under(l)), ms = stride_of(w, 1), s = stride_of(w, l->bpp);
        int all = rows_for(l->cap) * l->cy;
        for (; k > 0; k--, i++)
            for (int y = 0; y < l->cy; y++) {
                const u8 *mr = mb + (u32)(h - 1 - (row_of(l, i) - top) - y) * ms;
                u8 *r = l->bits + (u32)(all - 1 - row_of(l, i) - y) * s;
                for (int x = col_of(l, i), e = x + l->cx; x < e; x++) {
                    if (!(mr[x >> 3] & 0x80 >> (x & 7)))
                        continue;
                    switch (l->bpp) {
                    case 4: r[x >> 1] = (u8)(x & 1 ? (r[x >> 1] & 0xF0) | v : (r[x >> 1] & 0x0F) | v << 4); break;
                    case 8: r[x] = (u8)v; break;
                    case 16: ((WORD *)r)[x] = (WORD)v; break;
                    case 24: r[3 * x] = (u8)v; r[3 * x + 1] = (u8)(v >> 8); r[3 * x + 2] = (u8)(v >> 16); break;
                    default: ((u32 *)r)[x] = v;
                    }
                }
            }
        done(c);
        DeleteObject(copy);
    }
    done(m);
}

/* ---- the list ---- */

EXPORT HIMAGELIST WINAPI ImageList_Create(int cx, int cy, UINT flags, int initial, int grow)
{
    UINT kind = flags & 0xFE;
    int bpp = kind == ILC_COLORDDB ? 0 : kind ? (int)kind : 4;
    /* 100h, 800h (ILC_PALETTE), 2000h and 8000h are taken and change nothing */
    if (flags & ~0xA9FFu || (bpp && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32))
        return NULL;
    if (cx < 0 || cy < 0 || (bpp && (!cx || !cy)))
        return NULL;
    struct _IMAGELIST *l = mem_alloc(sizeof *l);
    if (!l)
        return NULL;
    l->magic = IL_MAGIC;
    l->cx = cx;
    l->cy = cy;
    l->flags = flags;
    l->bpp = bpp;
    l->grow = (WORD)(((grow > 1 ? grow : 1) + 3) & ~3);
    l->bk = CLR_NONE;
    for (int i = 0; i < 16; i++)
        l->overlay[i] = -1;
    if (!resize(l, (initial > 0 ? initial : 0) + 1, 0)) {
        mem_free(l);
        return NULL;
    }
    return l;
}

/* SHELL32: its system image lists do not go with the process that asked
 * for them first or added an icon */
EXPORT void WINAPI W98RW_ImageListShare(HIMAGELIST h)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return;
    l->common = 1;
    cc_share(l->img);
    cc_share(l->mask);
}

EXPORT BOOL WINAPI ImageList_Destroy(HIMAGELIST h)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return FALSE;
    free_sheets(l);
    l->magic = 0;
    mem_free(l);
    return TRUE;
}

EXPORT int WINAPI ImageList_GetImageCount(HIMAGELIST h) { struct _IMAGELIST *l = IL(h); return l ? l->n : 0; }
EXPORT BOOL WINAPI ImageList_SetImageCount(HIMAGELIST h, UINT n)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || n > 0xFFFF || !resize(l, (int)n + 1, 0))
        return FALSE;
    l->n = (int)n;
    return TRUE;
}

EXPORT BOOL WINAPI ImageList_GetIconSize(HIMAGELIST h, int *cx, int *cy)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || !cx || !cy)
        return FALSE;
    *cx = l->cx;
    *cy = l->cy;
    return TRUE;
}

/* all images are dropped, as documented */
static BOOL empty(struct _IMAGELIST *l)
{
    l->n = 0;
    return resize(l, l->grow, 0) != 0;
}

EXPORT BOOL WINAPI ImageList_SetIconSize(HIMAGELIST h, int cx, int cy)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || cx < 0 || cy < 0 || (l->bpp && (!cx || !cy)) || (cx == l->cx && cy == l->cy))
        return FALSE;
    l->cx = cx;
    l->cy = cy;
    return empty(l);
}

EXPORT BOOL WINAPI ImageList_SetFlags(HIMAGELIST h, UINT flags)
{
    struct _IMAGELIST *l = IL(h);
    HIMAGELIST c = l ? ImageList_Create(l->cx, l->cy, flags, 0, l->grow) : NULL;
    if (!c)
        return FALSE;
    DeleteObject(l->img);
    if (l->mask)
        DeleteObject(l->mask);
    l->img = c->img;
    l->mask = c->mask;
    l->sheet = c->sheet;
    l->bits = c->bits;
    l->bpp = c->bpp;
    l->cap = c->cap;
    l->flags = flags;
    l->n = l->table_set = 0;
    c->magic = 0;
    mem_free(c);
    return TRUE;
}

EXPORT COLORREF WINAPI ImageList_SetBkColor(HIMAGELIST h, COLORREF c)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return CLR_NONE;
    COLORREF o = l->bk;
    l->bk = c;
    if (c != o)
        paint_under(l, 0, l->n);
    return o;
}
EXPORT COLORREF WINAPI ImageList_GetBkColor(HIMAGELIST h) { struct _IMAGELIST *l = IL(h); return l ? l->bk : CLR_NONE; }

/* Puts k images of a bitmap, side by side in it, into images at and on. The
 * mask is a bitmap of its own, or the pixels of a colour: those are then
 * made black in the program's bitmap too, as documented. */
static void put(struct _IMAGELIST *l, int at, int k, HBITMAP bm, int height, HBITMAP mk, COLORREF key, int use_key)
{
    int h = imin(height, l->cy);
    struct mdc s = with(bm), d = with(l->img);
    if (l->bpp && l->bpp <= 8 && !l->table_set && !l->n) {
        /* an empty list takes the colours of a bitmap that has some */
        RGBQUAD q[256];
        DIBSECTION ds;
        if (GetObjectA(bm, sizeof ds, &ds) == sizeof ds && ds.dsBmih.biSize &&
            (ds.dsBm.bmBitsPixel == 4 || ds.dsBm.bmBitsPixel == 8)) {
            UINT got = GetDIBColorTable(s.dc, 0, 1u << ds.dsBm.bmBitsPixel, q);
            SetDIBColorTable(d.dc, 0, got < 1u << l->bpp ? got : 1u << l->bpp, q);
            l->table_set = 1;
        }
    }
    for (int i = 0; i < k; i++) {
        int x = col_of(l, at + i), y = row_of(l, at + i);
        if (h < l->cy)
            PatBlt(d.dc, x, y + h, l->cx, l->cy - h, BLACKNESS);
        BitBlt(d.dc, x, y, l->cx, h, s.dc, i * l->cx, 0, SRCCOPY);
    }
    if (l->mask) {
        SelectObject(d.dc, l->mask);
        if (mk)
            SelectObject(s.dc, mk);
        else if (use_key)       /* pixels of the background colour become 1 */
            SetBkColor(s.dc, key == CLR_DEFAULT ? GetPixel(s.dc, 0, 0) : key & 0xFFFFFF);
        for (int i = 0; i < k; i++) {
            int x = col_of(l, at + i), y = row_of(l, at + i);
            if (h < l->cy)
                PatBlt(d.dc, x, y + h, l->cx, l->cy - h, WHITENESS);
            if (mk || use_key)
                BitBlt(d.dc, x, y, l->cx, h, s.dc, i * l->cx, 0, SRCCOPY);
            else
                PatBlt(d.dc, x, y, l->cx, h, BLACKNESS);
        }
        if (use_key) {
            SetBkColor(s.dc, RGB(255, 255, 255));
            SetTextColor(s.dc, 0);
            for (int i = 0; i < k; i++)
                BitBlt(s.dc, i * l->cx, 0, l->cx, h, d.dc, col_of(l, at + i), row_of(l, at + i), ROP_DSna);
        }
    }
    done(s);
    done(d);
    paint_under(l, at, k);
}

static int append(struct _IMAGELIST *l, HBITMAP bm, HBITMAP mk, COLORREF key, int use_key)
{
    BITMAP b;
    if (!l || !bm || !l->cx || !GetObjectA(bm, sizeof b, &b))
        return -1;
    int k = b.bmWidth / l->cx, first = l->n;
    if (k < 1)
        return -1;
    if (!reserve(l, k))
        return -1;
    put(l, first, k, bm, b.bmHeight, mk, key, use_key);
    l->n += k;
    return first;
}

EXPORT int WINAPI ImageList_Add(HIMAGELIST h, HBITMAP bm, HBITMAP mk)
{
    return append(IL(h), bm, mk, 0, 0);
}

EXPORT int WINAPI ImageList_AddMasked(HIMAGELIST h, HBITMAP bm, COLORREF key)
{
    return append(IL(h), bm, NULL, key, 1);
}

EXPORT BOOL WINAPI ImageList_Replace(HIMAGELIST h, int i, HBITMAP bm, HBITMAP mk)
{
    struct _IMAGELIST *l = IL(h);
    BITMAP b;
    if (!l || !bm || i < 0 || i >= l->n || !GetObjectA(bm, sizeof b, &b))
        return FALSE;
    put(l, i, 1, bm, b.bmHeight, mk, 0, 0);
    return TRUE;
}

EXPORT int WINAPI ImageList_ReplaceIcon(HIMAGELIST h, int i, HICON icon)
{
    struct _IMAGELIST *l = IL(h);
    ICONINFO ii;
    if (!l || !icon || i < -1 || i >= l->n || !GetIconInfo(icon, &ii))
        return -1;
    if (ii.hbmColor)
        DeleteObject(ii.hbmColor);
    if (ii.hbmMask)
        DeleteObject(ii.hbmMask);
    if (i < 0) {
        if (!reserve(l, 1))
            return -1;
        i = l->n++;
    }
    /* the icon drawn on the list's background, and its mask into the mask */
    int x = col_of(l, i), y = row_of(l, i);
    struct mdc d = with(l->img);
    RECT r = { x, y, x + l->cx, y + l->cy };
    HBRUSH b = CreateSolidBrush(under(l));
    FillRect(d.dc, &r, b);
    DeleteObject(b);
    DrawIconEx(d.dc, x, y, icon, l->cx, l->cy, 0, NULL, DI_NORMAL);
    if (l->mask) {
        SelectObject(d.dc, l->mask);
        DrawIconEx(d.dc, x, y, icon, l->cx, l->cy, 0, NULL, DI_MASK);
    }
    done(d);
    return i;
}
#undef ImageList_AddIcon
EXPORT int WINAPI ImageList_AddIcon(HIMAGELIST h, HICON icon) { return ImageList_ReplaceIcon(h, -1, icon); }

EXPORT BOOL WINAPI ImageList_Remove(HIMAGELIST h, int i)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return FALSE;
    if (i == -1)
        return empty(l);
    if (i < 0 || i >= l->n)
        return FALSE;
    for (int m = 0; m < (l->mask ? 2 : 1); m++) {
        struct mdc d = with(m ? l->mask : l->img);
        for (int k = i; k < l->n - 1;) {
            /* the images after it in its row at once, then the first of the next */
            int run = IL_TILES - 1 - k % IL_TILES;
            if (run > l->n - 1 - k)
                run = l->n - 1 - k;
            if (!run)
                run = 1;
            BitBlt(d.dc, col_of(l, k), row_of(l, k), run * l->cx, l->cy, d.dc, col_of(l, k + 1), row_of(l, k + 1), SRCCOPY);
            k += run;
        }
        done(d);
    }
    l->n--;
    return TRUE;
}

EXPORT BOOL WINAPI ImageList_SetOverlayImage(HIMAGELIST h, int i, int ov)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || !l->mask || i < 0 || i >= l->n || ov < 1 || ov > 15)
        return FALSE;
    l->overlay[ov] = i;
    return TRUE;
}

/* ---- drawing ---- */

/* Every second pixel in a colour (ILD_BLEND50), or three of four
 * (ILD_BLEND25); or'ed gives the first pattern in white instead. */
static void blend(HDC dc, int w, int h, UINT style, COLORREF c, int or_only)
{
    static const WORD half[8] = { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 };
    static const WORD most[8] = { 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD, 0x77, 0xDD };
    HBITMAP pb = CreateBitmap(8, 8, 1, 1, or_only || style & ILD_BLEND50 ? half : most);
    HBRUSH br = CreatePatternBrush(pb);
    HGDIOBJ o = SelectObject(dc, br);
    if (!or_only) {
        SetTextColor(dc, RGB(255, 255, 255));
        SetBkColor(dc, 0);
        PatBlt(dc, 0, 0, w, h, ROP_DPa);
    }
    SetTextColor(dc, 0);
    SetBkColor(dc, c);
    PatBlt(dc, 0, 0, w, h, ROP_DPo);
    SelectObject(dc, o);
    DeleteObject(br);
    DeleteObject(pb);
    SetBkColor(dc, RGB(255, 255, 255));
}

/* Draws w x h pixels of the sheet, selected in from, from (sx, sy): image and mask lie next to
 * each other's, so more than an image is what follows it, as on Windows 98. */
static void draw(struct _IMAGELIST *l, const struct il_hold *from, int sx, int sy, HDC dc, int x, int y, int w, int h, COLORREF bk, COLORREF fg, UINT style, DWORD rop)
{
    if (w <= 0 || h <= 0)
        return;
    int mix = (style & (ILD_BLEND25 | ILD_BLEND50)) != 0;
    if (bk == CLR_DEFAULT)
        bk = l->bk;
    if (fg == CLR_DEFAULT)
        fg = GetSysColor(COLOR_HIGHLIGHT);
    if (!l->mask && fg == CLR_NONE)
        fg = under(l);
    if ((style & (ILD_ROP | ILD_IMAGE)) != (ILD_ROP | ILD_IMAGE) || !l->mask)
        rop = SRCCOPY;
    COLORREF ot = SetTextColor(dc, 0), ob = SetBkColor(dc, RGB(255, 255, 255));
    if (!l->mask || style & ILD_IMAGE) {
        /* the image as it is */
        if (mix && fg != CLR_NONE) {
            HBITMAP t = CreateCompatibleBitmap(dc, w, h);
            struct mdc m = with(t);
            BitBlt(m.dc, 0, 0, w, h, from->img, sx, sy, SRCCOPY);
            blend(m.dc, w, h, style, fg, 0);
            BitBlt(dc, x, y, w, h, m.dc, 0, 0, SRCCOPY);
            done(m);
            DeleteObject(t);
        } else {
            BitBlt(dc, x, y, w, h, from->img, sx, sy, rop);
        }
    } else {
        /* with no colour to blend with it is what is there already */
        int holes = mix && fg == CLR_NONE;
        int clear = bk == CLR_NONE || style & ILD_TRANSPARENT || holes;
        HDC mask = from->mask;
        HBITMAP hm = NULL;
        struct mdc n = { NULL, NULL };
        int mx = sx, my = sy;
        if (holes) {
            hm = CreateBitmap(w, h, 1, 1, NULL);
            n = with(hm);
            BitBlt(n.dc, 0, 0, w, h, mask, sx, sy, SRCCOPY);
            blend(n.dc, w, h, style, RGB(255, 255, 255), 1);
            mask = n.dc;
            mx = my = 0;
        }
        if (style & ILD_MASK) {
            BitBlt(dc, x, y, w, h, mask, mx, my, clear ? SRCAND : SRCCOPY);
        } else if (!clear && !mix && bk == l->bk) {
            BitBlt(dc, x, y, w, h, from->img, sx, sy, SRCCOPY);
        } else if (clear && !mix && !under(l)) {
            BitBlt(dc, x, y, w, h, mask, mx, my, SRCAND);
            BitBlt(dc, x, y, w, h, from->img, sx, sy, SRCPAINT);
        } else {
            HBITMAP t = CreateCompatibleBitmap(dc, w, h);
            struct mdc m = with(t);
            BitBlt(m.dc, 0, 0, w, h, from->img, sx, sy, SRCCOPY);
            if (mix && !holes)
                blend(m.dc, w, h, style, fg, 0);
            SetTextColor(m.dc, 0);
            BitBlt(m.dc, 0, 0, w, h, mask, mx, my, ROP_DSna);
            if (clear) {
                BitBlt(dc, x, y, w, h, mask, mx, my, SRCAND);
                BitBlt(dc, x, y, w, h, m.dc, 0, 0, SRCPAINT);
            } else {
                SetBkColor(m.dc, bk);
                BitBlt(m.dc, 0, 0, w, h, mask, mx, my, SRCPAINT);
                BitBlt(dc, x, y, w, h, m.dc, 0, 0, SRCCOPY);
            }
            done(m);
            DeleteObject(t);
        }
        if (hm) {
            done(n);
            DeleteObject(hm);
        }
    }
    SetTextColor(dc, ot);
    SetBkColor(dc, ob);
}

static BOOL draw_held(struct il_hold *from, const IMAGELISTDRAWPARAMS *p)
{
    struct _IMAGELIST *l = IL(p->himl);
    if (!l || p->i < 0 || p->i >= l->n)
        return FALSE;
    hold(from, l);
    draw(l, from, col_of(l, p->i) + p->xBitmap, row_of(l, p->i) + p->yBitmap, p->hdcDst, p->x, p->y,
         p->cx ? p->cx : l->cx - p->xBitmap, p->cy ? p->cy : l->cy - p->yBitmap, p->rgbBk, p->rgbFg, p->fStyle, p->dwRop);
    int ov = (int)(p->fStyle & ILD_OVERLAYMASK) >> 8;
    if (ov && l->overlay[ov] >= 0 && l->overlay[ov] < l->n) {
        int i = l->overlay[ov];
        draw(l, from, col_of(l, i), row_of(l, i), p->hdcDst, p->x, p->y, l->cx, l->cy, CLR_NONE, CLR_NONE,
             ILD_TRANSPARENT | (p->fStyle & ILD_MASK), 0);
    }
    return TRUE;
}

EXPORT BOOL WINAPI ImageList_DrawIndirect(IMAGELISTDRAWPARAMS *p)
{
    if (!p || p->cbSize != IMAGELISTDRAWPARAMS_V3_SIZE)
        return FALSE;
    struct il_hold from = { 0, NULL, NULL };
    BOOL ok = draw_held(&from, p);
    il_release(&from);
    return ok;
}

BOOL il_draw(struct il_hold *from, HIMAGELIST h, int i, HDC dc, int x, int y, int w, int hh, COLORREF bk, COLORREF fg, UINT style)
{
    IMAGELISTDRAWPARAMS p;
    memset(&p, 0, sizeof p);
    p.cbSize = IMAGELISTDRAWPARAMS_V3_SIZE;
    p.himl = h;
    p.i = i;
    p.hdcDst = dc;
    p.x = x;
    p.y = y;
    p.cx = w;
    p.cy = hh;
    p.rgbBk = bk;
    p.rgbFg = fg;
    p.fStyle = style;
    p.dwRop = SRCCOPY;
    return draw_held(from, &p);
}

EXPORT BOOL WINAPI ImageList_DrawEx(HIMAGELIST h, int i, HDC dc, int x, int y, int w, int hh, COLORREF bk, COLORREF fg, UINT style)
{
    struct il_hold from = { 0, NULL, NULL };
    BOOL ok = il_draw(&from, h, i, dc, x, y, w, hh, bk, fg, style);
    il_release(&from);
    return ok;
}

EXPORT BOOL WINAPI ImageList_Draw(HIMAGELIST h, int i, HDC dc, int x, int y, UINT style)
{
    return ImageList_DrawEx(h, i, dc, x, y, 0, 0, CLR_DEFAULT, CLR_DEFAULT, style);
}

/* ---- images out of the list ---- */

EXPORT HICON WINAPI ImageList_GetIcon(HIMAGELIST h, int i, UINT flags)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || i < 0 || i >= l->n)
        return NULL;
    HDC sc = GetDC(NULL);
    HBITMAP c = CreateCompatibleBitmap(sc, l->cx, l->cy), m = CreateBitmap(l->cx, l->cy, 1, 1, NULL);
    ReleaseDC(NULL, sc);
    struct mdc d = with(c);
    PatBlt(d.dc, 0, 0, l->cx, l->cy, BLACKNESS);
    ImageList_Draw(h, i, d.dc, 0, 0, flags | ILD_TRANSPARENT);
    SelectObject(d.dc, m);
    PatBlt(d.dc, 0, 0, l->cx, l->cy, l->mask ? WHITENESS : BLACKNESS);
    if (l->mask)
        ImageList_Draw(h, i, d.dc, 0, 0, (flags & ILD_OVERLAYMASK) | ILD_MASK | ILD_TRANSPARENT);
    done(d);
    ICONINFO ii = { TRUE, 0, 0, m, c };
    HICON r = CreateIconIndirect(&ii);
    DeleteObject(c);
    DeleteObject(m);
    return r;
}

EXPORT BOOL WINAPI ImageList_GetImageRect(HIMAGELIST h, int i, RECT *r)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || !r || i < 0 || i >= l->n)
        return FALSE;
    SetRect(r, col_of(l, i), row_of(l, i), col_of(l, i) + l->cx, row_of(l, i) + l->cy);
    return TRUE;
}

EXPORT BOOL WINAPI ImageList_GetImageInfo(HIMAGELIST h, int i, IMAGEINFO *ii)
{
    if (!ii || !ImageList_GetImageRect(h, i, &ii->rcImage))
        return FALSE;
    ii->hbmImage = h->img;
    ii->hbmMask = h->mask;
    return TRUE;
}

EXPORT HIMAGELIST WINAPI ImageList_LoadImageA(HINSTANCE inst, LPCSTR name, int cx, int grow, COLORREF key, UINT type, UINT flags)
{
    if (type != IMAGE_BITMAP && type != IMAGE_ICON)
        return NULL;
    HANDLE img = LoadImageA(inst, name, type, 0, 0, flags);
    if (!img)
        return NULL;
    HIMAGELIST l;
    if (type == IMAGE_ICON) {
        l = ImageList_Create(cx, cx, ILC_COLORDDB | ILC_MASK, 1, grow);
        if (l)
            ImageList_ReplaceIcon(l, -1, (HICON)img);
        DestroyIcon((HICON)img);
        return l;
    }
    DIBSECTION ds;
    int dib = GetObjectA(img, sizeof ds, &ds) == sizeof ds && ds.dsBmih.biSize;
    if (cx <= 0)
        cx = ds.dsBm.bmHeight;
    UINT depth = !dib ? ILC_COLORDDB : ds.dsBm.bmBitsPixel < 4 ? ILC_COLOR4 : ds.dsBm.bmBitsPixel;
    l = ImageList_Create(cx, ds.dsBm.bmHeight, depth | (key != CLR_NONE ? ILC_MASK : 0), ds.dsBm.bmWidth / cx, grow);
    if (l && key == CLR_NONE)
        ImageList_Add(l, (HBITMAP)img, NULL);
    else if (l)
        ImageList_AddMasked(l, (HBITMAP)img, key);
    DeleteObject(img);
    return l;
}
#undef ImageList_LoadImage
EXPORT HIMAGELIST WINAPI ImageList_LoadImage(HINSTANCE inst, LPCSTR name, int cx, int grow, COLORREF key, UINT type, UINT flags)
{
    return ImageList_LoadImageA(inst, name, cx, grow, key, type, flags);
}

/* Windows 98 has it, though its LoadImageW takes only resource ids and
 * names it can write in the ANSI code page */
EXPORT HIMAGELIST WINAPI ImageList_LoadImageW(HINSTANCE inst, LPCWSTR name, int cx, int grow, COLORREF key, UINT type, UINT flags)
{
    char a[MAX_PATH];
    if (IS_INTRESOURCE(name))
        return ImageList_LoadImageA(inst, (LPCSTR)name, cx, grow, key, type, flags);
    if (!WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL))
        return NULL;
    return ImageList_LoadImageA(inst, a, cx, grow, key, type, flags);
}

EXPORT HIMAGELIST WINAPI ImageList_Duplicate(HIMAGELIST h)
{
    struct _IMAGELIST *l = IL(h), *c;
    if (!l || !(c = mem_alloc(sizeof *c)))
        return NULL;
    *c = *l;
    c->common = 0;
    if (!resize(c, l->cap, 1)) {
        mem_free(c);
        return NULL;
    }
    return c;
}

EXPORT BOOL WINAPI ImageList_Copy(HIMAGELIST hd, int id, HIMAGELIST hs, int is, UINT f)
{
    struct _IMAGELIST *l = IL(hd);
    if (!l || hd != hs || id < 0 || id >= l->n || is < 0 || is >= l->n || f & ~(UINT)ILCF_SWAP)
        return FALSE;
    if (id == is)
        return TRUE;
    for (int m = 0; m < (l->mask ? 2 : 1); m++) {
        struct mdc d = with(m ? l->mask : l->img);
        int dx = col_of(l, id), dy = row_of(l, id), sx = col_of(l, is), sy = row_of(l, is);
        BitBlt(d.dc, dx, dy, l->cx, l->cy, d.dc, sx, sy, f ? SRCINVERT : SRCCOPY);
        if (f) {                /* three exclusive ors swap */
            BitBlt(d.dc, sx, sy, l->cx, l->cy, d.dc, dx, dy, SRCINVERT);
            BitBlt(d.dc, dx, dy, l->cx, l->cy, d.dc, sx, sy, SRCINVERT);
        }
        done(d);
    }
    return TRUE;
}

/* One image out of two, the second at (dx, dy) of the first. The list has
 * the larger of the two depths, that of the screen before all others. An image without a mask is copied in and,
 * as on Windows 98, leaves the new mask as it is. */
EXPORT HIMAGELIST WINAPI ImageList_Merge(HIMAGELIST a, int i, HIMAGELIST b, int j, int dx, int dy)
{
    struct _IMAGELIST *l[2] = { IL(a), IL(b) }, *r;
    if (!l[0] || !l[1])
        return NULL;
    int ax = dx < 0 ? -dx : 0, ay = dy < 0 ? -dy : 0, bx = dx > 0 ? dx : 0, by = dy > 0 ? dy : 0;
    UINT da = l[0]->flags & 0xFE, db = l[1]->flags & 0xFE;
    if (da == ILC_COLOR16 && db == ILC_COLORDDB)
        db = da;                /* the one pair in which the screen's depth does not win */
    r = ImageList_Create(imax(ax + l[0]->cx, bx + l[1]->cx), imax(ay + l[0]->cy, by + l[1]->cy), (da > db ? da : db) | ILC_MASK, 0, 1);
    if (!r)
        return NULL;
    r->n = 1;
    for (int k = 0; k < 2; k++) {
        int n = k ? j : i, x = k ? bx : ax, y = k ? by : ay;
        if (n < 0 || n >= l[k]->n)
            continue;
        struct mdc d = with(r->img);
        ImageList_DrawEx(l[k], n, d.dc, x, y, 0, 0, CLR_NONE, CLR_NONE, ILD_TRANSPARENT);
        SelectObject(d.dc, r->mask);
        if (l[k]->mask)
            ImageList_DrawEx(l[k], n, d.dc, x, y, 0, 0, CLR_NONE, CLR_NONE, ILD_MASK | ILD_TRANSPARENT);
        done(d);
    }
    return r;
}

/* ---- dragging ----
 * One image at a time in a process, drawn on a window's DC over what is
 * there, which is kept to be put back. */
static struct {
    HIMAGELIST il, first;       /* what is dragged; before the cursor was added */
    POINT at, hot;
    HWND w;
    int in, shown;              /* entered a window; drawn in it */
    DWORD pid;                  /* whose drag it is */
    HBITMAP save;               /* what the image covers */
    RECT r;                     /* and where */
} drag;

/* moves the image to drag.at, or takes it away; what changes is put
 * together off the screen */
static void drag_paint(int show)
{
    RECT n = { 0, 0, 0, 0 }, u;
    if (!drag.in || (!show && !drag.shown))
        return;
    if (show) {
        n.left = drag.at.x - drag.hot.x;
        n.top = drag.at.y - drag.hot.y;
        n.right = n.left + drag.il->cx;
        n.bottom = n.top + drag.il->cy;
    }
    HDC dc = GetDCEx(drag.w, NULL, DCX_WINDOW | DCX_CACHE | DCX_LOCKWINDOWUPDATE);
    RECT part[2] = { drag.shown ? drag.r : n, n };
    RECT both;
    int apart = drag.shown && show && !IntersectRect(&both, &drag.r, &n);
    for (int k = 0; k < (apart ? 2 : 1); k++) {
        if (apart)
            u = part[k];
        else if (drag.shown && show)
            UnionRect(&u, &drag.r, &n);
        else
            u = part[0];
        int w = u.right - u.left, h = u.bottom - u.top;
        HBITMAP t = CreateCompatibleBitmap(dc, w, h);
        struct mdc m = with(t), s = with(drag.save);
        BitBlt(m.dc, 0, 0, w, h, dc, u.left, u.top, SRCCOPY);
        if (drag.shown)
            BitBlt(m.dc, drag.r.left - u.left, drag.r.top - u.top, drag.r.right - drag.r.left, drag.r.bottom - drag.r.top, s.dc, 0, 0, SRCCOPY);
        if (drag.shown) {
            SelectObject(s.dc, s.old);
            DeleteObject(drag.save);
            drag.save = NULL;
            drag.shown = 0;
        }
        if (show && (!apart || k)) {
            drag.save = CreateCompatibleBitmap(dc, drag.il->cx, drag.il->cy);
            SelectObject(s.dc, drag.save);
            BitBlt(s.dc, 0, 0, drag.il->cx, drag.il->cy, m.dc, n.left - u.left, n.top - u.top, SRCCOPY);
            ImageList_DrawEx(drag.il, 0, m.dc, n.left - u.left, n.top - u.top, 0, 0, CLR_NONE, CLR_NONE, ILD_NORMAL);
            drag.r = n;
            drag.shown = 1;
        }
        BitBlt(dc, u.left, u.top, w, h, m.dc, 0, 0, SRCCOPY);
        done(s);
        done(m);
        DeleteObject(t);
    }
    ReleaseDC(drag.w, dc);
}

/* KERNEL32: a process ended, in a drag perhaps: others may drag again */
PROCESS_END_ENTRY EXPORT void WINAPI W98RW_ProcessEnd(DWORD pid)
{
    if (!drag.il || drag.pid != pid)
        return;
    if (drag.il != drag.first)
        ImageList_Destroy(drag.first);
    ImageList_Destroy(drag.il);
    memset(&drag, 0, sizeof drag);
}

EXPORT BOOL WINAPI ImageList_BeginDrag(HIMAGELIST h, int i, int x, int y)
{
    struct _IMAGELIST *l = IL(h), *r;
    if (!l || drag.il || !(r = ImageList_Create(l->cx, l->cy, l->flags, 1, 1)))
        return FALSE;
    r->n = 1;
    if (i >= 0 && i < l->n) {
        struct mdc d = with(r->img);
        ImageList_DrawEx(l, i, d.dc, 0, 0, 0, 0, CLR_NONE, CLR_NONE, ILD_TRANSPARENT);
        if (r->mask) {
            SelectObject(d.dc, r->mask);
            ImageList_DrawEx(l, i, d.dc, 0, 0, 0, 0, CLR_NONE, CLR_NONE, ILD_MASK | ILD_TRANSPARENT);
        }
        done(d);
    }
    drag.il = drag.first = r;
    drag.pid = GetCurrentProcessId();
    drag.hot.x = x;
    drag.hot.y = y;
    if (drag.in)
        drag_paint(1);
    return TRUE;
}
EXPORT void WINAPI ImageList_EndDrag(void)
{
    if (!drag.il)
        return;
    drag_paint(0);
    if (drag.il != drag.first)
        ImageList_Destroy(drag.first);
    ImageList_Destroy(drag.il);
    drag.il = drag.first = NULL;
}
EXPORT BOOL WINAPI ImageList_DragEnter(HWND h, int x, int y)
{
    if (drag.in)
        return FALSE;
    drag.w = h ? h : GetDesktopWindow();
    drag.in = 1;
    drag.at.x = x;
    drag.at.y = y;
    if (drag.il)
        drag_paint(1);
    return TRUE;
}
EXPORT BOOL WINAPI ImageList_DragLeave(HWND h)
{
    if (!h)
        h = GetDesktopWindow();
    if (!drag.in || drag.w != h)
        return FALSE;
    drag_paint(0);
    drag.in = 0;
    return TRUE;
}
EXPORT BOOL WINAPI ImageList_DragMove(int x, int y)
{
    drag.at.x = x;
    drag.at.y = y;
    if (drag.shown)
        drag_paint(1);
    return TRUE;
}
EXPORT BOOL WINAPI ImageList_DragShowNolock(BOOL s)
{
    if (!drag.il)
        return FALSE;
    if (!s != !drag.shown)
        drag_paint(s);
    return TRUE;
}
EXPORT BOOL WINAPI ImageList_SetDragCursorImage(HIMAGELIST h, int i, int x, int y)
{
    if (!drag.il)
        return TRUE;
    HIMAGELIST m = ImageList_Merge(drag.first, 0, h, i, x, y);
    if (!m)
        return FALSE;
    int shown = drag.shown;
    drag_paint(0);
    if (drag.il != drag.first)
        ImageList_Destroy(drag.il);
    drag.il = m;
    if (shown)
        drag_paint(1);
    return TRUE;
}
EXPORT HIMAGELIST WINAPI ImageList_GetDragImage(POINT *p, POINT *hot)
{
    if (p)
        *p = drag.at;
    if (hot)
        *hot = drag.hot;
    return drag.il;
}

/* ---- streams (docs/cleanroom/imagelist-stream.md) ---- */

#pragma pack(push, 2)
struct ilhead {
    WORD magic, version, count, max, grow, cx, cy;
    COLORREF bk;
    WORD flags;
    SHORT ovls[4];
};
struct bmhead {
    BITMAPFILEHEADER f;
    BITMAPINFOHEADER i;
};
#pragma pack(pop)

static int s_read(IStream *s, void *p, ULONG n)
{
    ULONG got = 0;
    return SUCCEEDED(s->lpVtbl->Read(s, p, n, &got)) && got == n;
}
static int s_write(IStream *s, const void *p, ULONG n)
{
    ULONG put = 0;
    return s->lpVtbl->Write(s, p, n, &put) == S_OK && put == n;
}

/* One bitmap file from the stream, copied image by image into a sheet
 * (image i at column i % cols, row i / cols of the file). As on Windows 98
 * a stream that ends within the pixels gives the images there are. */
static int read_sheet(IStream *s, struct _IMAGELIST *l, HBITMAP into, int n)
{
    struct bmhead h;
    RGBQUAD q[256];
    memset(q, 0, sizeof q);
    if (!s_read(s, &h, sizeof h) || h.f.bfType != 0x4D42 || h.i.biSize != sizeof h.i || h.i.biCompression != BI_RGB)
        return 0;
    int w = h.i.biWidth, ht = h.i.biHeight, bpp = h.i.biBitCount, cols = w / l->cx;
    if (cols < 1 || ht < l->cy || w > 0x7FFF || ht > 0x100000 || (u32)w * (u32)ht > 0x1000000)
        return 0;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
        return 0;
    if (bpp <= 8 && !s_read(s, q, (h.i.biClrUsed && h.i.biClrUsed < 1u << bpp ? h.i.biClrUsed : 1u << bpp) * 4))
        return 0;
    u8 *bits;
    HBITMAP b = dib_sheet(w, ht, bpp, q, &bits);
    if (!b)
        return 0;
    memset(bits, 0, stride_of(w, bpp) * (u32)ht);
    s_read(s, bits, stride_of(w, bpp) * (u32)ht);
    struct mdc f = with(b), d = with(into);
    if (into == l->img && l->bpp && l->bpp <= 8 && bpp <= 8 && bpp > 1) {
        SetDIBColorTable(d.dc, 0, 1u << (bpp < l->bpp ? bpp : l->bpp), q);
        l->table_set = 1;
    }
    for (int i = 0; i < n && i / cols * l->cy + l->cy <= ht; i++)
        BitBlt(d.dc, col_of(l, i), row_of(l, i), l->cx, l->cy, f.dc, i % cols * l->cx, i / cols * l->cy, SRCCOPY);
    done(f);
    done(d);
    DeleteObject(b);
    return 1;
}

EXPORT HIMAGELIST WINAPI ImageList_Read(LPSTREAM s)
{
    struct ilhead hd;
    if (!s || !s_read(s, &hd, sizeof hd) || hd.magic != 0x4C49 || hd.version != 0x0101 || !hd.cx || !hd.cy)
        return NULL;
    struct _IMAGELIST *l = ImageList_Create((SHORT)hd.cx, (SHORT)hd.cy, hd.flags, 0, hd.grow);
    if (!l)
        return NULL;
    if (!resize(l, hd.max > hd.count ? hd.max : hd.count + 1, 0) || !read_sheet(s, l, l->img, hd.count)) {
        ImageList_Destroy(l);
        return NULL;
    }
    if (l->mask && !read_sheet(s, l, l->mask, hd.count)) {
        /* no masks: all there */
        struct mdc d = with(l->mask);
        PatBlt(d.dc, 0, 0, l->cx * IL_TILES, rows_for(l->cap) * l->cy, BLACKNESS);
        done(d);
    }
    l->n = hd.count;
    l->bk = hd.bk;
    for (int i = 0; i < 4; i++)
        l->overlay[i + 1] = hd.ovls[i];
    return l;
}

/* a sheet as a bitmap file; the size in its header is that of the headers
 * alone, as Windows 98 writes it */
static int write_sheet(IStream *s, struct _IMAGELIST *l, HBITMAP from, int bpp)
{
    int w = l->cx * IL_TILES, h = l->cy * rows_for(l->cap);
    RGBQUAD q[256];
    memset(q, 0, sizeof q);
    struct mdc d = with(from);
    if (bpp == 1)
        q[1].rgbRed = q[1].rgbGreen = q[1].rgbBlue = 255;
    else if (from == l->img && l->bpp == bpp && bpp <= 8)
        GetDIBColorTable(d.dc, 0, 1u << bpp, q);
    else if (bpp <= 8)
        default_table(bpp, q);
    u32 size = stride_of(w, bpp) * (u32)h, table = bpp <= 8 ? 4u << bpp : 0;
    struct bmhead f;
    memset(&f, 0, sizeof f);
    f.f.bfType = 0x4D42;
    f.f.bfSize = f.f.bfOffBits = sizeof f + table;
    f.i.biSize = sizeof f.i;
    f.i.biWidth = w;
    f.i.biHeight = h;
    f.i.biPlanes = 1;
    f.i.biBitCount = (WORD)bpp;
    f.i.biSizeImage = size;
    int ok = s_write(s, &f, sizeof f) && (!table || s_write(s, q, table));
    if (ok && l->bpp == bpp) {
        GdiFlush();
        ok = s_write(s, l->bits, size);
    } else if (ok) {
        u8 *bits;
        HBITMAP t = dib_sheet(w, h, bpp, q, &bits);
        ok = t != NULL;
        if (t) {
            struct mdc m = with(t);
            BitBlt(m.dc, 0, 0, w, h, d.dc, 0, 0, SRCCOPY);
            GdiFlush();
            ok = s_write(s, bits, size);
            done(m);
            DeleteObject(t);
        }
    }
    done(d);
    return ok;
}

EXPORT BOOL WINAPI ImageList_Write(HIMAGELIST h, LPSTREAM s)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || !s || !l->cx || !l->cy)
        return FALSE;
    struct ilhead hd = { 0x4C49, 0x0101, (WORD)l->n, (WORD)l->cap, (WORD)l->grow,
                         (WORD)l->cx, (WORD)l->cy, l->bk, (WORD)l->flags, { 0 } };
    for (int i = 0; i < 4; i++)
        hd.ovls[i] = (SHORT)l->overlay[i + 1];
    int bpp = l->bpp;
    if (!bpp) {                         /* a list of the screen's bitmaps */
        HDC dc = GetDC(NULL);
        bpp = GetDeviceCaps(dc, BITSPIXEL);
        ReleaseDC(NULL, dc);
    }
    return s_write(s, &hd, sizeof hd) && write_sheet(s, l, l->img, bpp) &&
           (!l->mask || write_sheet(s, l, l->mask, 1));
}
