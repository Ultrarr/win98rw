/* COMCTL32.DLL for win98rw: image lists.
 *
 * An image list keeps its images side by side in one bitmap compatible
 * with the screen, and (ILC_MASK) the masks side by side in a monochrome
 * bitmap: 1 = transparent. Where the mask is 1 the image is kept black,
 * so drawing is the classic two blits: the mask with SRCAND, the image
 * with SRCPAINT.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

struct _IMAGELIST {
    u32 magic;
    int cx, cy, n, cap, grow;
    UINT flags;
    HBITMAP img, mask;
    COLORREF bk;
    int overlay[16];
};
#define IL_MAGIC 0x4C4D4949u

static struct _IMAGELIST *IL(HIMAGELIST h)
{
    return h && h->magic == IL_MAGIC ? h : NULL;
}

static HBITMAP mk_bitmap(int w, int h, int mono)
{
    if (mono)
        return CreateBitmap(w, h, 1, 1, NULL);
    HDC s = GetDC(NULL);
    HBITMAP b = CreateCompatibleBitmap(s, w, h);
    ReleaseDC(NULL, s);
    return b;
}

/* room for at least need images */
static int reserve(struct _IMAGELIST *l, int need)
{
    if (need <= l->cap)
        return 1;
    int cap = l->cap + (l->grow > 0 ? l->grow : 4);
    if (cap < need)
        cap = need;
    HBITMAP img = mk_bitmap(cap * l->cx, l->cy, 0), mask = NULL;
    if (!img)
        return 0;
    if (l->flags & ILC_MASK)
        mask = mk_bitmap(cap * l->cx, l->cy, 1);
    HDC s = CreateCompatibleDC(NULL), d = CreateCompatibleDC(NULL);
    HGDIOBJ os = SelectObject(s, l->img), od = SelectObject(d, img);
    PatBlt(d, 0, 0, cap * l->cx, l->cy, BLACKNESS);
    if (l->n)
        BitBlt(d, 0, 0, l->n * l->cx, l->cy, s, 0, 0, SRCCOPY);
    if (mask) {
        SelectObject(s, l->mask);
        SelectObject(d, mask);
        PatBlt(d, 0, 0, cap * l->cx, l->cy, WHITENESS);
        if (l->n)
            BitBlt(d, 0, 0, l->n * l->cx, l->cy, s, 0, 0, SRCCOPY);
    }
    SelectObject(s, os);
    SelectObject(d, od);
    DeleteDC(s);
    DeleteDC(d);
    DeleteObject(l->img);
    if (l->mask)
        DeleteObject(l->mask);
    l->img = img;
    l->mask = mask;
    l->cap = cap;
    return 1;
}

EXPORT HIMAGELIST WINAPI ImageList_Create(int cx, int cy, UINT flags, int initial, int grow)
{
    if (cx <= 0 || cy <= 0)
        return NULL;
    struct _IMAGELIST *l = mem_alloc(sizeof *l);
    if (!l)
        return NULL;
    l->magic = IL_MAGIC;
    l->cx = cx;
    l->cy = cy;
    l->flags = flags;
    l->grow = grow > 0 ? grow : 4;
    l->bk = CLR_NONE;
    for (int i = 0; i < 16; i++)
        l->overlay[i] = -1;
    l->img = mk_bitmap(cx, cy, 0);
    if (flags & ILC_MASK)
        l->mask = mk_bitmap(cx, cy, 1);
    l->cap = 1;
    reserve(l, initial > 0 ? initial : 1);
    return l;
}

EXPORT BOOL WINAPI ImageList_Destroy(HIMAGELIST h)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return FALSE;
    DeleteObject(l->img);
    if (l->mask)
        DeleteObject(l->mask);
    l->magic = 0;
    mem_free(l);
    return TRUE;
}

EXPORT int WINAPI ImageList_GetImageCount(HIMAGELIST h) { struct _IMAGELIST *l = IL(h); return l ? l->n : 0; }
EXPORT BOOL WINAPI ImageList_SetImageCount(HIMAGELIST h, UINT n)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || !reserve(l, (int)n))
        return FALSE;
    l->n = (int)n;
    return TRUE;
}

EXPORT BOOL WINAPI ImageList_GetIconSize(HIMAGELIST h, int *cx, int *cy)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return FALSE;
    if (cx) *cx = l->cx;
    if (cy) *cy = l->cy;
    return TRUE;
}

EXPORT BOOL WINAPI ImageList_SetIconSize(HIMAGELIST h, int cx, int cy)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || cx <= 0 || cy <= 0)
        return FALSE;
    /* all images are dropped, as documented */
    DeleteObject(l->img);
    if (l->mask)
        DeleteObject(l->mask);
    l->cx = cx;
    l->cy = cy;
    l->n = 0;
    l->img = mk_bitmap(cx, cy, 0);
    l->mask = (l->flags & ILC_MASK) ? mk_bitmap(cx, cy, 1) : NULL;
    l->cap = 1;
    return TRUE;
}

EXPORT COLORREF WINAPI ImageList_SetBkColor(HIMAGELIST h, COLORREF c)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return CLR_NONE;
    COLORREF o = l->bk;
    l->bk = c;
    return o;
}
EXPORT COLORREF WINAPI ImageList_GetBkColor(HIMAGELIST h) { struct _IMAGELIST *l = IL(h); return l ? l->bk : CLR_NONE; }

/* puts bitmap (and mask, or a mask from the key colour) at slot i..i+k-1;
 * returns the number of images it held */
static int put(struct _IMAGELIST *l, int at, HBITMAP bm, HBITMAP mk, COLORREF key, int use_key)
{
    BITMAP b;
    if (!GetObjectA(bm, sizeof b, &b) || b.bmWidth <= 0)
        return 0;
    int k = b.bmWidth / l->cx;
    if (k < 1)
        k = 1;
    if (at < 0) {
        if (!reserve(l, l->n + k))
            return 0;
        at = l->n;
        l->n += k;
    }
    int w = k * l->cx, h = imin(b.bmHeight, l->cy);
    HDC s = CreateCompatibleDC(NULL), d = CreateCompatibleDC(NULL);
    HGDIOBJ os = SelectObject(s, bm), od = SelectObject(d, l->img);
    PatBlt(d, at * l->cx, 0, w, l->cy, BLACKNESS);
    BitBlt(d, at * l->cx, 0, w, h, s, 0, 0, SRCCOPY);
    if (l->mask) {
        SelectObject(d, l->mask);
        PatBlt(d, at * l->cx, 0, w, l->cy, WHITENESS);
        if (mk) {
            SelectObject(s, mk);
            BitBlt(d, at * l->cx, 0, w, h, s, 0, 0, SRCCOPY);
        } else if (use_key) {
            /* colour -> mono: pixels of the background colour become 1 */
            SetBkColor(s, key);
            BitBlt(d, at * l->cx, 0, w, h, s, 0, 0, SRCCOPY);
        } else {
            PatBlt(d, at * l->cx, 0, w, h, BLACKNESS);
        }
        /* keep the image black where it is transparent */
        HDC m = CreateCompatibleDC(NULL);
        HGDIOBJ om = SelectObject(m, l->mask);
        SelectObject(d, l->img);
        SetBkColor(d, RGB(255, 255, 255));
        SetTextColor(d, RGB(0, 0, 0));
        BitBlt(d, at * l->cx, 0, w, l->cy, m, at * l->cx, 0, 0x00220326);   /* DSna */
        SelectObject(m, om);
        DeleteDC(m);
    }
    SelectObject(s, os);
    SelectObject(d, od);
    DeleteDC(s);
    DeleteDC(d);
    return k;
}

EXPORT int WINAPI ImageList_Add(HIMAGELIST h, HBITMAP bm, HBITMAP mk)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || !bm)
        return -1;
    int first = l->n;
    return put(l, -1, bm, mk, 0, 0) ? first : -1;
}

EXPORT int WINAPI ImageList_AddMasked(HIMAGELIST h, HBITMAP bm, COLORREF key)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || !bm)
        return -1;
    int first = l->n;
    return put(l, -1, bm, NULL, key, key != CLR_NONE) ? first : -1;
}

EXPORT BOOL WINAPI ImageList_Replace(HIMAGELIST h, int i, HBITMAP bm, HBITMAP mk)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || i < 0 || i >= l->n)
        return FALSE;
    return put(l, i, bm, mk, 0, 0) > 0;
}

EXPORT int WINAPI ImageList_ReplaceIcon(HIMAGELIST h, int i, HICON icon)
{
    struct _IMAGELIST *l = IL(h);
    ICONINFO ii;
    if (!l || !icon || !GetIconInfo(icon, &ii))
        return -1;
    if (i < 0) {
        if (!reserve(l, l->n + 1))
            return -1;
        i = l->n++;
    } else if (i >= l->n) {
        return -1;
    }
    /* draw the icon into the slot, and its mask into the mask */
    HDC d = CreateCompatibleDC(NULL);
    HGDIOBJ od = SelectObject(d, l->img);
    PatBlt(d, i * l->cx, 0, l->cx, l->cy, BLACKNESS);
    DrawIconEx(d, i * l->cx, 0, icon, l->cx, l->cy, 0, NULL, DI_IMAGE);
    if (l->mask) {
        SelectObject(d, l->mask);
        PatBlt(d, i * l->cx, 0, l->cx, l->cy, WHITENESS);
        DrawIconEx(d, i * l->cx, 0, icon, l->cx, l->cy, 0, NULL, DI_MASK);
    }
    SelectObject(d, od);
    DeleteDC(d);
    if (ii.hbmColor)
        DeleteObject(ii.hbmColor);
    if (ii.hbmMask)
        DeleteObject(ii.hbmMask);
    return i;
}

EXPORT BOOL WINAPI ImageList_Remove(HIMAGELIST h, int i)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return FALSE;
    if (i == -1) {
        l->n = 0;
        return TRUE;
    }
    if (i < 0 || i >= l->n)
        return FALSE;
    HDC d = CreateCompatibleDC(NULL);
    HGDIOBJ od = SelectObject(d, l->img);
    int rest = (l->n - i - 1) * l->cx;
    if (rest)
        BitBlt(d, i * l->cx, 0, rest, l->cy, d, (i + 1) * l->cx, 0, SRCCOPY);
    if (l->mask) {
        SelectObject(d, l->mask);
        if (rest)
            BitBlt(d, i * l->cx, 0, rest, l->cy, d, (i + 1) * l->cx, 0, SRCCOPY);
    }
    SelectObject(d, od);
    DeleteDC(d);
    l->n--;
    return TRUE;
}

EXPORT BOOL WINAPI ImageList_SetOverlayImage(HIMAGELIST h, int i, int ov)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || ov < 1 || ov > 15)
        return FALSE;
    l->overlay[ov] = i;
    return TRUE;
}

static void draw1(struct _IMAGELIST *l, int i, HDC dc, int x, int y, int w, int h, COLORREF bk, UINT style)
{
    HDC s = CreateCompatibleDC(dc);
    HGDIOBJ os;
    if (style & ILD_MASK) {
        os = SelectObject(s, l->mask ? l->mask : l->img);
        if (l->mask)
            BitBlt(dc, x, y, w, h, s, i * l->cx, 0, SRCCOPY);
        else
            PatBlt(dc, x, y, w, h, BLACKNESS);
        SelectObject(s, os);
        DeleteDC(s);
        return;
    }
    int transparent = l->mask && (bk == CLR_NONE || (style & ILD_TRANSPARENT));
    if (l->mask && !transparent && bk != CLR_NONE && bk != CLR_DEFAULT) {
        HBRUSH b = CreateSolidBrush(bk);
        RECT r = { x, y, x + w, y + h };
        FillRect(dc, &r, b);
        DeleteObject(b);
        transparent = 1;
    }
    if (transparent) {
        COLORREF ot = SetTextColor(dc, RGB(0, 0, 0)), ok = SetBkColor(dc, RGB(255, 255, 255));
        os = SelectObject(s, l->mask);
        BitBlt(dc, x, y, w, h, s, i * l->cx, 0, SRCAND);
        SelectObject(s, l->img);
        BitBlt(dc, x, y, w, h, s, i * l->cx, 0, SRCPAINT);
        SetTextColor(dc, ot);
        SetBkColor(dc, ok);
    } else {
        os = SelectObject(s, l->img);
        BitBlt(dc, x, y, w, h, s, i * l->cx, 0, SRCCOPY);
    }
    if (style & (ILD_SELECTED | ILD_FOCUS)) {
        /* a 50% highlight: every other pixel in the selection colour */
        static const WORD pat[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
        HBITMAP pb = CreateBitmap(8, 8, 1, 1, pat);
        HBRUSH br = CreatePatternBrush(pb);
        HGDIOBJ ob = SelectObject(dc, br);
        COLORREF ot = SetTextColor(dc, GetSysColor(COLOR_HIGHLIGHT)), ok = SetBkColor(dc, RGB(0, 0, 0));
        if (l->mask) {
            /* only where the image is: brush AND not mask */
            SelectObject(s, l->mask);
            BitBlt(dc, x, y, w, h, s, i * l->cx, 0, 0x00E20746);   /* DSPDxax */
        } else {
            PatBlt(dc, x, y, w, h, PATINVERT);
        }
        SetTextColor(dc, ot);
        SetBkColor(dc, ok);
        SelectObject(dc, ob);
        DeleteObject(br);
        DeleteObject(pb);
    }
    SelectObject(s, os);
    DeleteDC(s);
}

EXPORT BOOL WINAPI ImageList_DrawEx(HIMAGELIST h, int i, HDC dc, int x, int y, int w, int hh, COLORREF bk, COLORREF fg, UINT style)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || i < 0 || i >= l->n)
        return FALSE;
    if (!w) w = l->cx;
    if (!hh) hh = l->cy;
    draw1(l, i, dc, x, y, imin(w, l->cx), imin(hh, l->cy), bk == CLR_DEFAULT ? l->bk : bk, style);
    int ov = (style & ILD_OVERLAYMASK) >> 8;
    if (ov > 0 && ov < 16 && l->overlay[ov] >= 0 && l->overlay[ov] < l->n)
        draw1(l, l->overlay[ov], dc, x, y, imin(w, l->cx), imin(hh, l->cy), CLR_NONE, ILD_TRANSPARENT);
    return TRUE;
}

EXPORT BOOL WINAPI ImageList_Draw(HIMAGELIST h, int i, HDC dc, int x, int y, UINT style)
{
    return ImageList_DrawEx(h, i, dc, x, y, 0, 0, CLR_DEFAULT, CLR_DEFAULT, style);
}

EXPORT BOOL WINAPI ImageList_DrawIndirect(IMAGELISTDRAWPARAMS *p)
{
    if (!p)
        return FALSE;
    return ImageList_DrawEx(p->himl, p->i, p->hdcDst, p->x, p->y, p->cx, p->cy, p->rgbBk, p->rgbFg, p->fStyle);
}

EXPORT HICON WINAPI ImageList_GetIcon(HIMAGELIST h, int i, UINT flags)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || i < 0 || i >= l->n)
        return NULL;
    HBITMAP c = mk_bitmap(l->cx, l->cy, 0), m = mk_bitmap(l->cx, l->cy, 1);
    HDC s = CreateCompatibleDC(NULL), d = CreateCompatibleDC(NULL);
    HGDIOBJ os = SelectObject(s, l->img), od = SelectObject(d, c);
    BitBlt(d, 0, 0, l->cx, l->cy, s, i * l->cx, 0, SRCCOPY);
    SelectObject(d, m);
    if (l->mask) {
        SelectObject(s, l->mask);
        BitBlt(d, 0, 0, l->cx, l->cy, s, i * l->cx, 0, SRCCOPY);
    } else {
        PatBlt(d, 0, 0, l->cx, l->cy, BLACKNESS);
    }
    SelectObject(s, os);
    SelectObject(d, od);
    DeleteDC(s);
    DeleteDC(d);
    ICONINFO ii = { TRUE, 0, 0, m, c };
    HICON r = CreateIconIndirect(&ii);
    DeleteObject(c);
    DeleteObject(m);
    return r;
}

EXPORT BOOL WINAPI ImageList_GetImageInfo(HIMAGELIST h, int i, IMAGEINFO *ii)
{
    struct _IMAGELIST *l = IL(h);
    if (!l || !ii || i < 0 || i >= l->n)
        return FALSE;
    ii->hbmImage = l->img;
    ii->hbmMask = l->mask;
    SetRect(&ii->rcImage, i * l->cx, 0, (i + 1) * l->cx, l->cy);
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
        l = ImageList_Create(cx, cx, ILC_COLOR | ILC_MASK, 1, grow);
        if (l)
            ImageList_ReplaceIcon(l, -1, (HICON)img);
        DestroyIcon((HICON)img);
        return l;
    }
    BITMAP b;
    GetObjectA(img, sizeof b, &b);
    if (cx <= 0)
        cx = b.bmHeight;
    l = ImageList_Create(cx, b.bmHeight, ILC_COLOR | (key != CLR_NONE ? ILC_MASK : 0), b.bmWidth / cx, grow);
    if (l) {
        if (key == CLR_DEFAULT) {
            /* the top left pixel is the background */
            HDC d = CreateCompatibleDC(NULL);
            HGDIOBJ o = SelectObject(d, img);
            key = GetPixel(d, 0, 0);
            SelectObject(d, o);
            DeleteDC(d);
        }
        ImageList_AddMasked(l, (HBITMAP)img, key);
    }
    DeleteObject(img);
    return l;
}

EXPORT HIMAGELIST WINAPI ImageList_Duplicate(HIMAGELIST h)
{
    struct _IMAGELIST *l = IL(h);
    if (!l)
        return NULL;
    HIMAGELIST c = ImageList_Create(l->cx, l->cy, l->flags, l->n, l->grow);
    if (c && l->n) {
        ImageList_Add(c, l->img, l->mask);
        c->n = l->n;
    }
    if (c)
        c->bk = l->bk;
    return c;
}

/* drag images are not shown; the calls succeed so programs go on */
EXPORT BOOL WINAPI ImageList_BeginDrag(HIMAGELIST h, int i, int x, int y) { return IL(h) != NULL; }
EXPORT void WINAPI ImageList_EndDrag(void) { }
EXPORT BOOL WINAPI ImageList_DragEnter(HWND h, int x, int y) { return TRUE; }
EXPORT BOOL WINAPI ImageList_DragLeave(HWND h) { return TRUE; }
EXPORT BOOL WINAPI ImageList_DragMove(int x, int y) { return TRUE; }
EXPORT BOOL WINAPI ImageList_DragShowNolock(BOOL s) { return TRUE; }
EXPORT BOOL WINAPI ImageList_SetDragCursorImage(HIMAGELIST h, int i, int x, int y) { return TRUE; }
EXPORT HIMAGELIST WINAPI ImageList_GetDragImage(POINT *p, POINT *hot) { return NULL; }
EXPORT HIMAGELIST WINAPI ImageList_Merge(HIMAGELIST a, int i, HIMAGELIST b, int j, int dx, int dy)
{
    struct _IMAGELIST *la = IL(a);
    if (!la || i < 0 || i >= la->n)
        return NULL;
    HIMAGELIST r = ImageList_Create(la->cx, la->cy, la->flags, 1, 1);
    HICON ic = ImageList_GetIcon(a, i, 0);
    if (r && ic)
        ImageList_ReplaceIcon(r, -1, ic);
    if (ic)
        DestroyIcon(ic);
    return r;
}
EXPORT BOOL WINAPI ImageList_Copy(HIMAGELIST d, int id, HIMAGELIST s, int is, UINT f)
{
    HICON ic = ImageList_GetIcon(s, is, 0);
    if (!ic)
        return FALSE;
    BOOL r = ImageList_ReplaceIcon(d, id, ic) >= 0;
    DestroyIcon(ic);
    return r;
}
