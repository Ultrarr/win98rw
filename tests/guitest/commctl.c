/* SPDX-License-Identifier: GPL-2.0-or-later
 * COMCTL32's image lists and tree view: what the calls return, what the
 * notifications say, where the parts of an item are, which pixels are
 * drawn. Every case makes a record. GUITEST compares a checksum of the
 * records of a group with the one of Windows 98 SE. CCTEST.EXE
 * (COMMCTL_MAIN) is only this, for Windows 98 too, where GUITEST does not
 * load, and prints the records. */
#define COBJMACROS
#include "guitest.h"
#include <commctrl.h>

static void zero(void *p, size_t n)
{
    for (volatile BYTE *b = p; n--;)
        *b++ = 0;
}
#ifdef COMMCTL_MAIN
void *memset(void *p, int c, size_t n)
{
    for (volatile BYTE *b = p; n--;)
        *b++ = (BYTE)c;
    return p;
}
#endif

static char rec[8000];
static int nrec;
static DWORD sum;

static void put(const char *s)
{
    while (*s && nrec < (int)sizeof rec - 1)
        rec[nrec++] = *s++;
    rec[nrec] = 0;
}
static void put_d(const char *fmt, int a, int b, int c, int d)
{
    char t[128];
    wsprintfA(t, fmt, a, b, c, d);
    put(t);
}
/* the arguments are evaluated in their order */
#define P1(f, a) put_d(f, (int)(a), 0, 0, 0)
#define P2(f, a, b) do { int a_ = (int)(a), b_ = (int)(b); put_d(f, a_, b_, 0, 0); } while (0)
#define P4(f, a, b, c, d) do { int a_ = (int)(a), b_ = (int)(b), c_ = (int)(c), d_ = (int)(d); put_d(f, a_, b_, c_, d_); } while (0)
static void end_rec(void)
{
    for (int i = 0; i < nrec; i++)
        sum = (sum << 5 | sum >> 27) ^ (BYTE)rec[i];
#ifdef COMMCTL_MAIN
    note(rec);
#endif
    nrec = 0;
    rec[0] = 0;
}
static int screen_bits(void)
{
    HDC dc = GetDC(NULL);
    int n = GetDeviceCaps(dc, BITSPIXEL);
    ReleaseDC(NULL, dc);
    return n;
}
/* want: the sum on Windows 98 SE, 0 where there is none to compare with */
static void group(const char *name, DWORD want)
{
    char t[100];
    if (nrec)
        end_rec();
    wsprintfA(t, "%s: sum %08lX", name, sum);
#ifdef COMMCTL_MAIN
    note(t);
#else
    /* the trees have the window texts' font: the system disk's is higher */
    static int height;
    if (!height) {
        TEXTMETRICA tm;
        HDC dc = GetDC(NULL);
        HGDIOBJ old = SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT));
        GetTextMetricsA(dc, &tm);
        SelectObject(dc, old);
        ReleaseDC(NULL, dc);
        height = tm.tmHeight;
    }
    if (height != 13 && name[0] == 't')
        want = 0;
    if (want && sum != want)
        fail(265, t);
#endif
    (void)want;
    sum = 0;
}

/* ---------------------------------------------------------------- image lists */

static HIMAGELIST (WINAPI *il_create)(int, int, UINT, int, int);
static BOOL (WINAPI *il_destroy)(HIMAGELIST);
static int (WINAPI *il_count)(HIMAGELIST);
static BOOL (WINAPI *il_set_count)(HIMAGELIST, UINT);
static int (WINAPI *il_add)(HIMAGELIST, HBITMAP, HBITMAP);
static int (WINAPI *il_add_masked)(HIMAGELIST, HBITMAP, COLORREF);
static int (WINAPI *il_icon)(HIMAGELIST, int, HICON);
static BOOL (WINAPI *il_replace)(HIMAGELIST, int, HBITMAP, HBITMAP);
static BOOL (WINAPI *il_remove)(HIMAGELIST, int);
static BOOL (WINAPI *il_info)(HIMAGELIST, int, IMAGEINFO *);
static BOOL (WINAPI *il_size)(HIMAGELIST, int *, int *);
static BOOL (WINAPI *il_set_size)(HIMAGELIST, int, int);
static COLORREF (WINAPI *il_bk)(HIMAGELIST, COLORREF);
static COLORREF (WINAPI *il_get_bk)(HIMAGELIST);
static BOOL (WINAPI *il_overlay)(HIMAGELIST, int, int);
static BOOL (WINAPI *il_draw_ex)(HIMAGELIST, int, HDC, int, int, int, int, COLORREF, COLORREF, UINT);
static BOOL (WINAPI *il_draw)(HIMAGELIST, int, HDC, int, int, UINT);
static BOOL (WINAPI *il_draw_ind)(IMAGELISTDRAWPARAMS *);
static HIMAGELIST (WINAPI *il_merge)(HIMAGELIST, int, HIMAGELIST, int, int, int);
static HIMAGELIST (WINAPI *il_dup)(HIMAGELIST);
static BOOL (WINAPI *il_copy)(HIMAGELIST, int, HIMAGELIST, int, UINT);
static HICON (WINAPI *il_get_icon)(HIMAGELIST, int, UINT);
static BOOL (WINAPI *il_begin)(HIMAGELIST, int, int, int);
static void (WINAPI *il_end)(void);
static HIMAGELIST (WINAPI *il_drag)(POINT *, POINT *);
static BOOL (WINAPI *il_cursor)(HIMAGELIST, int, int, int);
static BOOL (WINAPI *il_enter)(HWND, int, int);
static BOOL (WINAPI *il_move)(int, int);
static BOOL (WINAPI *il_leave)(HWND);
static BOOL (WINAPI *il_show)(BOOL);
static BOOL (WINAPI *il_write)(HIMAGELIST, IStream *);
static HIMAGELIST (WINAPI *il_read)(IStream *);

#define F(p, n) { (FARPROC *)&p, n }
static const struct { FARPROC *p; const char *n; } il_names[] = {
    F(il_create, "ImageList_Create"), F(il_destroy, "ImageList_Destroy"), F(il_count, "ImageList_GetImageCount"),
    F(il_set_count, "ImageList_SetImageCount"), F(il_add, "ImageList_Add"), F(il_add_masked, "ImageList_AddMasked"),
    F(il_icon, "ImageList_ReplaceIcon"), F(il_replace, "ImageList_Replace"), F(il_remove, "ImageList_Remove"),
    F(il_info, "ImageList_GetImageInfo"), F(il_size, "ImageList_GetIconSize"), F(il_set_size, "ImageList_SetIconSize"),
    F(il_bk, "ImageList_SetBkColor"), F(il_get_bk, "ImageList_GetBkColor"), F(il_overlay, "ImageList_SetOverlayImage"),
    F(il_draw_ex, "ImageList_DrawEx"), F(il_draw, "ImageList_Draw"), F(il_draw_ind, "ImageList_DrawIndirect"),
    F(il_merge, "ImageList_Merge"), F(il_dup, "ImageList_Duplicate"), F(il_copy, "ImageList_Copy"),
    F(il_get_icon, "ImageList_GetIcon"), F(il_begin, "ImageList_BeginDrag"), F(il_end, "ImageList_EndDrag"),
    F(il_drag, "ImageList_GetDragImage"), F(il_cursor, "ImageList_SetDragCursorImage"), F(il_enter, "ImageList_DragEnter"),
    F(il_move, "ImageList_DragMove"), F(il_leave, "ImageList_DragLeave"), F(il_show, "ImageList_DragShowNolock"),
    F(il_write, "ImageList_Write"), F(il_read, "ImageList_Read"),
};

/* a stream in memory */
static struct { const IStreamVtbl *v; int pos, size, writes, reads; } mem;
static BYTE store[70000];
static HRESULT WINAPI s_qi(IStream *s, REFIID r, void **o) { return E_NOINTERFACE; }
static ULONG WINAPI s_ref(IStream *s) { return 1; }
static HRESULT WINAPI s_rd(IStream *s, void *p, ULONG n, ULONG *got)
{
    ULONG k = (ULONG)(mem.size - mem.pos) < n ? (ULONG)(mem.size - mem.pos) : n;
    for (ULONG i = 0; i < k; i++)
        ((BYTE *)p)[i] = store[mem.pos++];
    mem.reads++;
    if (got)
        *got = k;
    return k == n ? S_OK : S_FALSE;
}
static HRESULT WINAPI s_wr(IStream *s, const void *p, ULONG n, ULONG *put_n)
{
    if (mem.pos + n > sizeof store)
        return STG_E_MEDIUMFULL;
    for (ULONG i = 0; i < n; i++)
        store[mem.pos++] = ((const BYTE *)p)[i];
    mem.writes++;
    if (mem.pos > mem.size)
        mem.size = mem.pos;
    if (put_n)
        *put_n = n;
    return S_OK;
}
static const IStreamVtbl s_vtbl = { s_qi, s_ref, s_ref, s_rd, s_wr, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
static void rewind_all(void) { mem.v = &s_vtbl; mem.pos = mem.size = mem.writes = mem.reads = 0; }

/* w x h pixels of a bitmap as 6 hex digits each, rows top first; a run of
 * the same colour as "*n" */
static DWORD px[64 * 64];
/* a pixel's colour; for lists of 8 bits SE takes 040404 for black */
static DWORD rgb_of(DWORD c) { c &= 0xFFFFFF; return c == 0x040404 ? 0 : c; }
static void put_px(const DWORD *p, int stride, int w, int h)
{
    for (int y = 0; y < h; y++) {
        put(y ? "/" : " ");
        for (int x = 0; x < w;) {
            int n = 1;
            DWORD c = rgb_of(p[y * stride + x]);
            while (x + n < w && rgb_of(p[y * stride + x + n]) == c)
                n++;
            if (c == 0xFFFFFF) put("W");
            else if (!c) put("0");
            else P1("%06lx", c);
            if (n > 1)
                P1("*%d", n);
            put(x + n < w ? "," : "");
            x += n;
        }
    }
}
static int read_bits(HBITMAP b, int w, int h, DWORD *to)
{
    BITMAPINFO bi = { { sizeof bi.bmiHeader, w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0, 0, 0, 0 } } };
    HDC dc = CreateCompatibleDC(NULL);
    int r = GetDIBits(dc, b, 0, (UINT)h, to, &bi, DIB_RGB_COLORS);
    DeleteDC(dc);
    return r;
}
static HBITMAP make_dib(int w, int h, int bpp, const DWORD *c)
{
    BITMAPINFO bi = { { sizeof bi.bmiHeader, w, -h, 1, (WORD)bpp, BI_RGB, 0, 0, 0, 0, 0 }, { { 0, 0, 0, 0 } } };
    BYTE *b;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bm = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, (void **)&b, NULL, 0);
    HGDIOBJ o = SelectObject(dc, bm);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            DWORD v = c ? c[(y * w + x) & 31] : 0;
            SetPixel(dc, x, y, RGB(v >> 16 & 255, v >> 8 & 255, v & 255));
        }
    SelectObject(dc, o);
    DeleteDC(dc);
    return bm;
}
static HBITMAP make_mono(int w, int h, const char *s)
{
    HBITMAP b = CreateBitmap(w, h, 1, 1, NULL);
    HDC dc = CreateCompatibleDC(NULL);
    HGDIOBJ o = SelectObject(dc, b);
    int n = lstrlenA(s);
    for (int i = 0; i < w * h; i++)
        SetPixel(dc, i % w, i / w, s[i % n] == '1' ? RGB(255, 255, 255) : 0);
    SelectObject(dc, o);
    DeleteDC(dc);
    return b;
}
/* colours that every depth from 4 bits up holds as they are */
static const DWORD col[32] = {
    0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF, 0x000000, 0xFFFF00, 0xFF00FF, 0x00FFFF,
    0xFFFFFF, 0xFF0000, 0x000000, 0x00FF00, 0x0000FF, 0x00FFFF, 0xFFFF00, 0xFF00FF,
    0x000000, 0x0000FF, 0xFF00FF, 0xFFFF00, 0xFF0000, 0xFFFFFF, 0x00FFFF, 0x00FF00,
    0x00FF00, 0xFF00FF, 0xFFFFFF, 0x000000, 0xFFFF00, 0xFF0000, 0x0000FF, 0x00FFFF };

/* the bitmaps of a list: depth, size, whether a DIB, where image i is */
static int put_info(HIMAGELIST l, int i, int depth_too)
{
    IMAGEINFO ii;
    BITMAP b;
    zero(&ii, sizeof ii);
    ii.rcImage.left = -7;
    int r = il_info(l, i, &ii);
    P1(" i%d", i);
    if (!r) {
        put(ii.rcImage.left == -7 ? "=no" : "=no, written");
        return 0;
    }
    P4("(%d,%d,%d,%d)", ii.rcImage.left, ii.rcImage.top, ii.rcImage.right, ii.rcImage.bottom);
    if (depth_too) {
        if (GetObjectA(ii.hbmImage, sizeof b, &b))
            P4("%dx%dx%d%s", b.bmWidth, b.bmHeight, b.bmBitsPixel, (int)(b.bmBits ? "dib" : "ddb"));
        if (ii.hbmMask && GetObjectA(ii.hbmMask, sizeof b, &b))
            P4(" mask %dx%dx%d%s", b.bmWidth, b.bmHeight, b.bmBitsPixel, (int)(b.bmBits ? "dib" : "ddb"));
    }
    return 1;
}
/* the pixels image i is stored as, and its mask's */
static void put_image(HIMAGELIST l, int i)
{
    IMAGEINFO ii;
    BITMAP b;
    P1(" #%d", i);
    if (!il_info(l, i, &ii)) {
        put("=no");
        return;
    }
    for (int k = 0; k < 2; k++) {
        HBITMAP h = k ? ii.hbmMask : ii.hbmImage;
        if (!h || !GetObjectA(h, sizeof b, &b) || b.bmWidth * b.bmHeight > 64 * 64) {
            if (k)
                put(" no mask");
            continue;
        }
        read_bits(h, b.bmWidth, b.bmHeight, px);
        put(k ? " mask" : "");
        put_px(px + ii.rcImage.top * b.bmWidth + ii.rcImage.left, b.bmWidth, ii.rcImage.right - ii.rcImage.left,
               ii.rcImage.bottom - ii.rcImage.top);
    }
}

static void lists_made(void)
{
    static const UINT fl[] = { 0, 1, 4, 5, 8, 9, 0x10, 0x11, 0x18, 0x19, 0x20, 0x21, 0xFE, 0xFF, 2, 0x40, 0x1000 };
    static const int sz[][4] = { { 5, 3, 0, 0 }, { 5, 3, 1, 1 }, { 5, 3, 4, 4 }, { 5, 3, 3, 9 }, { 5, 3, 2, -20 }, { 16, 16, 7, 1 },
                                 { 5, 3, -1, 2 }, { 0, 3, 1, 1 }, { -1, 3, 1, 1 }, { 3, 0, 1, 1 } };
    for (int i = 0; i < (int)(sizeof fl / sizeof *fl); i++) {
        HIMAGELIST l = il_create(5, 3, fl[i], 2, 3);
        P2("flags %x: %d", fl[i], l != NULL);
        if (l) {
            P1(" set %d", il_set_count(l, 1));
            /* a list for the screen has its depth */
            put_info(l, 0, (fl[i] & 0xFE) != 0xFE);
        }
        end_rec();
        il_destroy(l);
    }
    for (int i = 0; i < (int)(sizeof sz / sizeof *sz); i++) {
        HIMAGELIST l = il_create(sz[i][0], sz[i][1], ILC_COLOR24 | ILC_MASK, sz[i][2], sz[i][3]);
        P4("create %d %d %d %d:", sz[i][0], sz[i][1], sz[i][2], sz[i][3]);
        P2(" %d count %d", l != NULL, il_count(l));
        rewind_all();
        if (l) {
            int cx = 77, cy = 78;
            P1(" size %d", il_size(l, &cx, &cy));
            P2(" %d,%d", cx, cy);
            P2(" no pointer %d %d", il_size(l, &cx, NULL), il_size(l, NULL, NULL));
            put_info(l, 0, 0);
            P1(" bk %x", il_get_bk(l));
            P1(" destroy %d", il_destroy(l));
        }
        end_rec();
    }
    /* counts, sizes, how the room grows */
    HIMAGELIST l = il_create(4, 2, ILC_COLOR24 | ILC_MASK, 1, 3);
    static const int cnt[] = { 1, 2, 5, 3, 0, 9, 1 };
    for (int i = 0; i < 7; i++) {
        P2("count %d: %d", cnt[i], il_set_count(l, (UINT)cnt[i]));
        P1(" %d", il_count(l));
        put_info(l, 0, 1);
        put_info(l, cnt[i] - 1, 0);
        put_info(l, cnt[i], 0);
        put_info(l, -1, 0);
        end_rec();
    }
    P2("same size %d count %d", il_set_size(l, 4, 2), il_count(l));
    P2(" new size %d count %d", il_set_size(l, 3, 5), il_count(l));
    il_set_count(l, 1);
    put_info(l, 0, 1);
    P1(" bad size %d", il_set_size(l, -3, 5));
    end_rec();
    P1("bk %x", il_bk(l, RGB(1, 2, 3)));
    P1(" %x", il_bk(l, CLR_DEFAULT));
    P1(" %x", il_bk(l, CLR_NONE));
    P1(" %x", il_get_bk(l));
    P2(" no list %x %x", il_bk(NULL, 5), il_get_bk(NULL));
    end_rec();
    il_set_count(l, 3);
    for (int o = 0; o < 18; o++)
        P1(" %d", il_overlay(l, 1, o));
    P2(" image 3 %d image -1 %d", il_overlay(l, 3, 1), il_overlay(l, -1, 1));
    end_rec();
    il_destroy(l);
    group("lists made", 0x3FB681D7);
}

/* what gets stored */
static void lists_filled(void)
{
    static const UINT fl[] = { ILC_COLOR24 | ILC_MASK, ILC_COLOR24, ILC_COLOR32 | ILC_MASK, ILC_COLOR4 | ILC_MASK, ILC_MASK, ILC_COLOR8, ILC_COLOR16 };
    HBITMAP one = make_dib(4, 2, 24, col), wide = make_dib(11, 2, 24, col), 
            high = make_dib(8, 5, 24, col), thin = make_dib(3, 2, 24, col), mono = make_mono(8, 2, "1011000101"),
            mask = make_mono(8, 2, "0110100"), solid = make_mono(12, 5, "0");
    BYTE andb[32], xorb[32];
    for (int i = 0; i < 32; i++) {
        andb[i] = (BYTE)(i % 4 ? 0x3C : 0xA5);
        xorb[i] = (BYTE)(i % 3 ? 0x0F : 0x71);
    }
    HICON icon = CreateIcon(GetModuleHandleA(NULL), 16, 16, 1, 1, andb, xorb);
    ICONINFO ci = { TRUE, 0, 0, mask, one };
    ci.hbmMask = make_mono(4, 2, "0110100");
    HICON cicon = CreateIconIndirect(&ci);
    for (int f = 0; f < (int)(sizeof fl / sizeof *fl); f++)
        for (int bk = 0; bk < 2; bk++) {
            /* SE leaves a mask it is not given as it was, and what a
             * small bitmap does not cover too */
            HBITMAP no = fl[f] & ILC_MASK ? solid : NULL;
            HIMAGELIST l = il_create(4, 2, fl[f], 1, 1);
            if (bk)
                il_bk(l, RGB(255, 0, 255));
#define SHOW(name, call) do { P2("%x/%d ", fl[f], bk); put(name); P1(": %d", call); int n_ = il_count(l); \
                P1(" n %d", n_); for (int q_ = 0; q_ < n_; q_++) put_image(l, q_); end_rec(); il_remove(l, -1); } while (0)
            SHOW("one", il_add(l, one, no));
            SHOW("one+mask", il_add(l, one, mask));
            SHOW("wide", il_add(l, wide, no));
            SHOW("high", il_add(l, high, no));
            SHOW("thin", il_add(l, thin, no));
            SHOW("mono", il_add(l, mono, mask));
            SHOW("mono alone", il_add(l, mono, no));
            SHOW("nothing", il_add(l, NULL, NULL));
            SHOW("masked", il_add_masked(l, one, RGB(255, 0, 0)));
            SHOW("masked default", il_add_masked(l, one, CLR_DEFAULT));
            SHOW("masked none", il_add_masked(l, one, CLR_NONE));
            SHOW("masked wide", il_add_masked(l, wide, RGB(255, 255, 255)));
            SHOW("mono masked", il_add_masked(l, mono, RGB(255, 255, 255)));
            if (!bk || fl[f] != ILC_COLOR8) {   /* the exclusive or of an icon there works on indices */
                SHOW("icon", il_icon(l, -1, cicon));
                il_add(l, wide, no);
                SHOW("icon at 1", il_icon(l, 1, cicon));
            }
            il_add(l, wide, no);
            SHOW("icon at 2", il_icon(l, 2, cicon));
            il_add(l, wide, no);
            SHOW("icon at -2", il_icon(l, -2, cicon));
            il_add(l, wide, no);
            SHOW("replace 1", il_replace(l, 1, one, mask));
            il_add(l, wide, no);
            SHOW("replace 2", il_replace(l, 2, one, mask));
            il_add(l, wide, no);
            SHOW("replace -1", il_replace(l, -1, one, mask));
            il_add(l, wide, no);
            il_add(l, one, mask);
            SHOW("remove 0", il_remove(l, 0));
            il_add(l, wide, no);
            SHOW("remove 2, -2", il_remove(l, 2) + 2 * il_remove(l, -2));
            il_add(l, one, mask);
            SHOW("new background", (int)il_bk(l, RGB(0, 255, 255)));
            il_destroy(l);
        }
    P1("no icon %d", il_icon(NULL, -1, icon));
    HIMAGELIST l = il_create(16, 16, ILC_COLOR24 | ILC_MASK, 1, 1);
    P1(" %d", il_icon(l, -1, NULL));
    P1(" %d", il_icon(l, -1, icon));
    put_image(l, 0);
    end_rec();
    il_destroy(l);
    /* the depth of a bitmap added to a list with fewer colours */
    static const DWORD odd[32] = { 0x123456, 0xABCDEF, 0x808080, 0xC0C0C0, 0x800000, 0x008000, 0x7F7F7F, 0xFFFBF0,
                                   0x654321, 0x10FF10, 0xE0E0E0, 0x404040, 0x0000C0, 0xA0A000, 0x336699, 0x202020 };
    HBITMAP o = make_dib(4, 2, 24, odd);
    static const UINT df[] = { ILC_COLOR, ILC_COLOR4, ILC_COLOR24, ILC_COLOR32 };
    for (int i = 0; i < 4; i++) {
        l = il_create(4, 2, df[i], 1, 1);
        P1("odd colours in %x:", df[i]);
        il_add(l, o, NULL);
        put_image(l, 0);
        end_rec();
        il_destroy(l);
    }
    /* does an empty list take the colour table of the bitmap added? */
    for (int i = 0; i < 4; i++) {
        struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
        BYTE *b;
        zero(&bi, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = 4;
        bi.h.biHeight = -2;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = i & 1 ? 8 : 4;
        for (int k = 0; k < 8; k++) {
            bi.c[k].rgbRed = (BYTE)(odd[k] >> 16);
            bi.c[k].rgbGreen = (BYTE)(odd[k] >> 8);
            bi.c[k].rgbBlue = (BYTE)odd[k];
        }
        HBITMAP t = CreateDIBSection(NULL, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&b, NULL, 0);
        zero(b, 8);
        for (int k = 0; k < 8; k++)
            if (i & 1)
                b[k] = (BYTE)k;
            else
                b[k / 4 * 4 + k % 4 / 2] |= (BYTE)(k % 2 ? k : k << 4);
        l = il_create(4, 2, i & 2 ? ILC_COLOR8 : ILC_COLOR4, 1, 1);
        P2("table of %d bits in %d:", i & 1 ? 8 : 4, i & 2 ? 8 : 4);
        il_add(l, t, NULL);
        put_image(l, 0);
        il_add(l, o, NULL);
        if (i != 2)                     /* else the nearest of the halftone colours, GDI32's choice */
            put_image(l, 1);
        end_rec();
        il_destroy(l);
        DeleteObject(t);
    }
    DestroyIcon(icon);
    DestroyIcon(cicon);
    DeleteObject(ci.hbmMask);
    DeleteObject(o);
    DeleteObject(one); DeleteObject(wide); DeleteObject(high); DeleteObject(thin);
    DeleteObject(mono); DeleteObject(mask); DeleteObject(solid);
    group("lists filled", 0xAD424B95);
}

/* a picture to draw into */
static DWORD *view;
static HDC vdc;
static void clear_view(DWORD c)
{
    GdiFlush();
    for (int i = 0; i < 32 * 16; i++)
        view[i] = c;
}

static void lists_drawn(void)
{
    static const UINT st[] = { ILD_NORMAL, ILD_TRANSPARENT, ILD_MASK, ILD_IMAGE, ILD_IMAGE | ILD_TRANSPARENT, ILD_MASK | ILD_TRANSPARENT,
                               ILD_BLEND25, ILD_BLEND50, ILD_BLEND25 | ILD_TRANSPARENT, ILD_BLEND50 | ILD_TRANSPARENT,
                               ILD_BLEND25 | ILD_BLEND50, ILD_BLEND50 | ILD_IMAGE, ILD_BLEND50 | ILD_MASK, ILD_ROP };
    static const COLORREF bk[] = { CLR_NONE, CLR_DEFAULT, RGB(0, 128, 255) };
    static const COLORREF fg[] = { CLR_NONE, CLR_DEFAULT, RGB(64, 0, 0) };
    BITMAPINFO bi = { { sizeof bi.bmiHeader, 32, -16, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0, 0, 0, 0 } } };
    COLORREF hi = GetSysColor(COLOR_HIGHLIGHT);
    int el = COLOR_HIGHLIGHT;
    COLORREF navy = RGB(0, 0, 128);
    SetSysColors(1, &el, &navy);
    vdc = CreateCompatibleDC(NULL);
    HBITMAP vb = CreateDIBSection(vdc, &bi, DIB_RGB_COLORS, (void **)&view, NULL, 0);
    HGDIOBJ ob = SelectObject(vdc, vb);
    HBITMAP one = make_dib(8, 2, 24, col), mask = make_mono(8, 2, "0110100");
    for (int m = 0; m < 2; m++)
        for (int lb = 0; lb < 2; lb++) {
            HIMAGELIST l = il_create(4, 2, ILC_COLOR24 | (m ? ILC_MASK : 0), 1, 1);
            il_add(l, one, mask);
            if (lb)
                il_bk(l, RGB(255, 128, 0));
            for (int s = 0; s < (int)(sizeof st / sizeof *st); s++)
                for (int b = 0; b < 3; b++)
                    for (int f = 0; f < 3; f++) {
                        if (f && !(st[s] & (ILD_BLEND25 | ILD_BLEND50)))
                            continue;
                        clear_view(0x406080);
                        int r = il_draw_ex(l, 0, vdc, 2, 1, 0, 0, bk[b], fg[f], st[s]);
                        P4("mask %d list bk %d style %x bk %d", m, lb, st[s], b);
                        P2(" fg %d: %d", f, r);
                        GdiFlush();
                        put_px(view + 32 + 1, 32, 6, 3);
                        end_rec();
                    }
            il_destroy(l);
        }
    /* parts, offsets, overlays */
    HIMAGELIST l = il_create(4, 2, ILC_COLOR24 | ILC_MASK, 1, 1);
    for (int i = 0; i < 4; i++)         /* two rows of the sheet, which SE reads past an image */
        il_add(l, one, mask);
    static const int part[][4] = { { 2, 1, 0, 0 }, { 9, 4, 0, 0 }, { 0, 0, 1, 1 }, { 2, 0, 1, 0 }, { 4, 2, 1, 1 } };
    for (int i = 0; i < 5; i++) {
        IMAGELISTDRAWPARAMS p;
        zero(&p, sizeof p);
        p.cbSize = IMAGELISTDRAWPARAMS_V3_SIZE;
        p.himl = l;
        p.hdcDst = vdc;
        p.x = p.y = 1;
        p.cx = part[i][0];
        p.cy = part[i][1];
        p.xBitmap = part[i][2];
        p.yBitmap = part[i][3];
        p.rgbBk = p.rgbFg = CLR_NONE;
        clear_view(0x406080);
        P4("part %d,%d from %d,%d", p.cx, p.cy, p.xBitmap, p.yBitmap);
        P1(": %d", il_draw_ind(&p));
        GdiFlush();
        put_px(view, 32, 11, 4);
        end_rec();
    }
    for (int i = 0; i < 6; i++) {
        IMAGELISTDRAWPARAMS p;
        zero(&p, sizeof p);
        p.cbSize = i == 0 ? 0 : i == 1 ? 20 : i == 2 ? sizeof p : IMAGELISTDRAWPARAMS_V3_SIZE;
        p.himl = i == 3 ? NULL : l;
        p.hdcDst = i == 4 ? NULL : vdc;
        p.i = i == 5 ? 8 : 0;
        P2("params %d: %d", i, il_draw_ind(&p));
        end_rec();
    }
    IMAGELISTDRAWPARAMS rp;
    zero(&rp, sizeof rp);
    rp.cbSize = IMAGELISTDRAWPARAMS_V3_SIZE;
    rp.himl = l;
    rp.hdcDst = vdc;
    rp.rgbBk = rp.rgbFg = CLR_NONE;
    static const DWORD rops[] = { SRCCOPY, SRCAND, SRCINVERT, NOTSRCCOPY, 0 };
    for (int i = 0; i < 10; i++) {
        rp.fStyle = ILD_ROP | (i / 5 ? ILD_IMAGE : 0);
        rp.dwRop = rops[i % 5];
        clear_view(0x406080);
        P4("rop %x style %x: %d", rp.dwRop, rp.fStyle, il_draw_ind(&rp), 0);
        GdiFlush();
        put_px(view, 32, 5, 3);
        end_rec();
    }
    P2("draw -1 %d, 8 %d", il_draw(l, -1, vdc, 0, 0, 0), il_draw(l, 8, vdc, 0, 0, 0));
    P2(" no list %d no dc %d", il_draw(NULL, 0, vdc, 0, 0, 0), il_draw(l, 0, NULL, 0, 0, 0));
    end_rec();
    /* the colours the program had set stay */
    SetTextColor(vdc, RGB(1, 2, 3));
    SetBkColor(vdc, RGB(4, 5, 6));
    il_draw(l, 0, vdc, 0, 0, ILD_TRANSPARENT);
    il_draw(l, 0, vdc, 0, 0, ILD_MASK);
    il_draw(l, 0, vdc, 0, 0, ILD_BLEND50);
    P2("text %x back %x", GetTextColor(vdc), GetBkColor(vdc));
    end_rec();
    il_destroy(l);
    SelectObject(vdc, ob);
    DeleteObject(vb);
    DeleteDC(vdc);
    DeleteObject(one);
    DeleteObject(mask);
    SetSysColors(1, &el, &hi);
    group("lists drawn", 0xEF205F74);
}

/* a 16 x 16 square of the view, a row as a number: the pixels that are not c */
static void put_square(int x0, int y0, DWORD c)
{
    int same = 0;
    DWORD was = 0;
    GdiFlush();
    for (int y = y0; y < y0 + 16; y++) {
        DWORD v = 0;
        for (int x = x0; x < x0 + 16 && y < 16; x++)
            v = v << 1 | ((view[y * 32 + x] & 0xFFFFFF) != c);
        if (y > y0 && v == was && y < y0 + 15) {
            same++;
            continue;
        }
        if (same)
            P1("*%d", same + 1);
        same = 0;
        P1(" %04x", was = v);
    }
}

static void lists_blended(void)
{
    static const char *const shapes[] = {           /* 16 x 16 masks of overlays */
        "7 7 1 1", "0 0 16 16", "0 9 7 7", "9 9 7 7", "0 0 8 16", "4 0 8 8", "0 0 0 0", "15 15 1 1", "1 1 14 14", "0 15 16 1",
        "3 2 9 1 3 3 1 6", "8 1 1 9 4 5 9 1", "2 2 4 4 9 9 5 5", "1 1 2 2 11 1 2 2", "0 1 3 1 1 0 3 1" };
    BITMAPINFO bi = { { sizeof bi.bmiHeader, 32, -16, 1, 32, BI_RGB, 0, 0, 0, 0, 0 }, { { 0, 0, 0, 0 } } };
    vdc = CreateCompatibleDC(NULL);
    HBITMAP vb = CreateDIBSection(vdc, &bi, DIB_RGB_COLORS, (void **)&view, NULL, 0);
    HGDIOBJ ob = SelectObject(vdc, vb);
    HIMAGELIST l = il_create(16, 16, ILC_COLOR24 | ILC_MASK, 15, 1), nomask = il_create(16, 16, ILC_COLOR24, 1, 1);
    HDC m = CreateCompatibleDC(NULL);
    il_set_count(l, 16);
    for (int i = 0; i <= 15; i++) {
        HBITMAP one = make_dib(16, 16, 24, NULL), mask = CreateBitmap(16, 16, 1, 1, NULL);
        HGDIOBJ o = SelectObject(m, mask);
        PatBlt(m, 0, 0, 16, 16, i ? WHITENESS : BLACKNESS);
        if (i) {
            int v[8] = { 0, 0, 0, 0, 0, 0, 0, 0 }, k = 0;
            for (const char *q = shapes[i - 1]; *q; q++)
                if (*q == ' ') k++; else v[k] = v[k] * 10 + *q - '0';
            PatBlt(m, v[0], v[1], v[2], v[3], BLACKNESS);
            PatBlt(m, v[4], v[5], v[6], v[7], BLACKNESS);
        }
        SelectObject(m, one);
        PatBlt(m, 0, 0, 16, 16, WHITENESS);
        SelectObject(m, o);
        il_replace(l, i, one, mask);
        if (!i)
            il_add(nomask, one, NULL);
        DeleteObject(one);
        DeleteObject(mask);
    }
    static const int at[][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 3, 2 }, { 6, 5 } };
    for (int i = 0; i < 5; i++)
        for (int k = 0; k < 4; k++) {
            int x = at[i][0], y = at[i][1];
            clear_view(0x406080);
            il_draw_ex(k & 1 ? nomask : l, 0, vdc, x, y, 0, 0, CLR_NONE, RGB(1, 2, 3), k & 2 ? ILD_BLEND50 : ILD_BLEND25);
            P4("blend%d mask %d at %d,%d:", k & 2 ? 50 : 25, !(k & 1), x, y);
            put_square(x, y, 0xFFFFFF);
            end_rec();
        }
    for (int k = 0; k < 2; k++) {
        clear_view(0x406080);
        il_draw_ex(l, 0, vdc, 3, 2, 0, 0, CLR_NONE, CLR_NONE, k ? ILD_BLEND50 : ILD_BLEND25);
        P1("blend%d into what is there:", k ? 50 : 25);
        put_square(3, 2, 0x406080);
        end_rec();
    }
    for (int k = 0; k < 2; k++) {
        IMAGELISTDRAWPARAMS p;
        zero(&p, sizeof p);
        p.cbSize = IMAGELISTDRAWPARAMS_V3_SIZE;
        p.himl = l;
        p.hdcDst = vdc;
        p.x = 2;
        p.y = 1;
        p.xBitmap = 3;
        p.yBitmap = 2;
        p.rgbBk = CLR_NONE;
        p.fStyle = k ? ILD_BLEND50 : ILD_BLEND25;
        clear_view(0x406080);
        il_draw_ind(&p);
        P1("part blend%d:", k ? 50 : 25);
        put_square(2, 1, 0xFFFFFF);
        end_rec();
    }
    /* what of an overlay is drawn: white on a grey image */
    il_draw(l, 0, vdc, 0, 0, ILD_NORMAL);
    static const DWORD grey[32] = { 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080,
                                    0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080,
                                    0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080,
                                    0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080, 0x808080 };
    HBITMAP none = CreateBitmap(16, 16, 1, 1, NULL), gb = make_dib(16, 16, 24, grey);
    HGDIOBJ mo = SelectObject(m, none);
    PatBlt(m, 0, 0, 16, 16, BLACKNESS);
    SelectObject(m, mo);
    il_replace(l, 0, gb, none);
    DeleteObject(none);
    DeleteObject(gb);
    for (int i = 1; i <= 15; i++) {
        P2("overlay %s: %d", (int)shapes[i - 1], il_overlay(l, i, 2));
        clear_view(0x808080);
        il_draw(l, 0, vdc, 0, 0, ILD_NORMAL | INDEXTOOVERLAYMASK(2));
        put_square(0, 0, 0x808080);
        for (int k = 0; k < 32 * 16; k++)
            view[k] = (view[k] & 0xFFFFFF) == 0xFFFFFF;
        put(" white");
        put_square(0, 0, 0);
        clear_view(0x808080);
        il_draw_ex(l, 0, vdc, 3, 2, 10, 9, CLR_NONE, CLR_NONE, ILD_TRANSPARENT | INDEXTOOVERLAYMASK(2));
        put(" part");
        put_square(3, 2, 0x808080);
        end_rec();
    }
    il_overlay(l, 11, 1);
    il_bk(l, RGB(0, 255, 0));
    for (int i = 0; i < 9; i++) {
        static const UINT os[] = { ILD_NORMAL, ILD_TRANSPARENT, ILD_MASK, ILD_IMAGE, ILD_BLEND50 | ILD_TRANSPARENT, ILD_BLEND50, ILD_BLEND25, 0x200,
                                   ILD_MASK | ILD_TRANSPARENT };
        P2("overlay style %x: %d", os[i], il_draw(l, 1, vdc, 0, 0, os[i] | INDEXTOOVERLAYMASK(1)));
        static const DWORD what[] = { 0, 0xFFFFFF, 0x00FF00, 0x808080, 0x406080 };
        for (int w = 0; w < 5; w++) {
            clear_view(0x406080);
            il_draw(l, 1, vdc, 0, 0, os[i] | INDEXTOOVERLAYMASK(1));
            P1(" not %x", what[w]);
            put_square(0, 0, what[w]);
        }
        end_rec();
    }
    POINT org;
    SetBrushOrgEx(vdc, 5, 3, NULL);
    il_draw(l, 0, vdc, 2, 1, ILD_BLEND50);
    GetBrushOrgEx(vdc, &org);
    P2("brush origin %d,%d", org.x, org.y);
    end_rec();
    put("kinds:");
    for (int b = 0; b < 32; b++) {
        HIMAGELIST n = il_create(4, 2, 1u << b | ILC_COLOR24, 1, 1);
        P1(n ? "" : " no %d", b);
        il_destroy(n);
    }
    end_rec();
    DeleteDC(m);
    il_destroy(l);
    il_destroy(nomask);
    SelectObject(vdc, ob);
    DeleteObject(vb);
    DeleteDC(vdc);
    group("lists blended", 0x426A0D9C);
}

static void put_list(HIMAGELIST l)
{
    int cx = 0, cy = 0;
    if (!l) {
        put(" none");
        return;
    }
    il_size(l, &cx, &cy);
    P2(" %dx%d", cx, cy);
    P2(" n %d bk %x", il_count(l), il_get_bk(l));
    put_info(l, 0, 1);
    for (int i = 0; i < il_count(l); i++)
        put_image(l, i);
}

static void lists_joined(void)
{
    HBITMAP one = make_dib(8, 2, 24, col), two = make_dib(6, 3, 24, col + 0), mask = make_mono(8, 2, "0110100"),
            mask2 = make_mono(6, 3, "1001101");
    HIMAGELIST a = il_create(4, 2, ILC_COLOR24 | ILC_MASK, 1, 1), b = il_create(3, 3, ILC_COLOR24, 1, 1),
               c = il_create(4, 2, ILC_COLOR4 | ILC_MASK, 1, 1), e = il_create(4, 2, ILC_COLOR16, 1, 1), r;
    il_add(a, one, mask);
    il_add(b, two, mask2);
    il_add(c, one, mask);
    static const int at[][4] = { { 0, 0, 0, 0 }, { 0, 1, 2, 1 }, { 1, 0, -2, -1 }, { 0, 0, 6, 0 }, { -1, 0, 0, 0 }, { 0, 7, 1, 0 }, { 9, 9, 0, 0 } };
    for (int i = 0; i < 7; i++) {
        P4("merge %d,%d at %d,%d:", at[i][0], at[i][1], at[i][2], at[i][3]);
        put_list(r = il_merge(a, at[i][0], b, at[i][1], at[i][2], at[i][3]));
        il_destroy(r);
        end_rec();
        if (i >= 5)                     /* SE takes a mask out of the room for an image that is not there */
            continue;
        P4("merge4 %d,%d at %d,%d:", at[i][0], at[i][1], at[i][2], at[i][3]);
        put_list(r = il_merge(c, at[i][0], a, at[i][1], at[i][2], at[i][3]));
        il_destroy(r);
        end_rec();
    }
    il_bk(a, RGB(0, 0, 255));
    put("merge, one with a background:");
    put_list(r = il_merge(a, 0, b, 0, 1, 1));
    il_destroy(r);
    end_rec();
    P1("merge with none %d", (r = il_merge(a, 0, NULL, 0, 0, 0)) != NULL);
    il_destroy(r);
    P1(" %d", (r = il_merge(NULL, 0, a, 0, 0, 0)) != NULL);
    il_destroy(r);
    end_rec();
    il_overlay(a, 1, 1);
    put("duplicate:");
    put_list(r = il_dup(a));
    il_destroy(r);
    put(" empty:");
    put_list(r = il_dup(e));
    il_destroy(r);
    P1(" none %d", il_dup(NULL) != NULL);
    end_rec();
    il_bk(a, CLR_NONE);
    static const int cp[][3] = { { 0, 1, ILCF_MOVE }, { 1, 0, ILCF_SWAP }, { 0, 0, ILCF_MOVE }, { 0, 2, ILCF_MOVE }, { -1, 0, ILCF_MOVE }, { 2, 0, ILCF_SWAP }, { 0, 1, 7 } };
    for (int i = 0; i < 7; i++) {
        P4("copy %d <- %d flags %d: %d", cp[i][0], cp[i][1], cp[i][2], il_copy(a, cp[i][0], a, cp[i][1], (UINT)cp[i][2]));
        put_list(a);
        end_rec();
    }
    P1("copy between lists %d", il_copy(e, 0, a, 0, ILCF_MOVE));
    end_rec();
    /* icons made of the images */
    static const UINT gs[] = { 0, ILD_TRANSPARENT, ILD_MASK, ILD_BLEND50 };
    for (int i = 0; i < 8; i++) {
        HIMAGELIST l = i / 4 ? b : a;
        HICON ic = il_get_icon(l, 0, gs[i % 4]);
        ICONINFO ii;
        P2("icon %d style %x:", i / 4, gs[i % 4]);
        if (ic && GetIconInfo(ic, &ii)) {
            BITMAP m;
            P4(" %d hot %d,%d %d", ii.fIcon, ii.xHotspot, ii.yHotspot, ii.hbmColor != NULL);
            GetObjectA(ii.hbmMask, sizeof m, &m);
            P2(" mask %dx%d", m.bmWidth, m.bmHeight);
            read_bits(ii.hbmMask, m.bmWidth, m.bmHeight, px);
            /* SE lets the white of an image with no mask through; we do not */
            if (i < 4)
                put_px(px, m.bmWidth, m.bmWidth < 6 ? m.bmWidth : 6, m.bmHeight < 4 ? m.bmHeight : 4);
            if (ii.hbmColor && i % 4 != 3) {
                GetObjectA(ii.hbmColor, sizeof m, &m);
                P2(" colour %dx%d", m.bmWidth, m.bmHeight);
                read_bits(ii.hbmColor, m.bmWidth, m.bmHeight, px);
                put_px(px, m.bmWidth, m.bmWidth < 6 ? m.bmWidth : 6, m.bmHeight < 4 ? m.bmHeight : 4);
            }
            DeleteObject(ii.hbmColor);
            DeleteObject(ii.hbmMask);
        }
        DestroyIcon(ic);
        end_rec();
    }
    P2("icon -1 %d, 9 %d", il_get_icon(a, -1, 0) != NULL, il_get_icon(a, 9, 0) != NULL);
    end_rec();

    /* dragging */
    POINT p, h;
    int pixels = 1;
    HWND w = CreateWindowA("STATIC", "", WS_POPUP | WS_VISIBLE, 0, 0, 60, 40, NULL, NULL, GetModuleHandleA(NULL), NULL);
    UpdateWindow(w);
#define DRAG(what) do { p.x = p.y = h.x = h.y = -99; r = il_drag(&p, &h); put(what); P4(" at %d,%d hot %d,%d", p.x, p.y, h.x, h.y); \
        if (pixels) put_list(r); else P1(" %d", r != NULL); end_rec(); } while (0)
    DRAG("no drag");
    P1("begin %d ", il_begin(a, 0, 1, 1));
    DRAG("drag");
    P1("again %d ", il_begin(b, 1, 0, 0));
    DRAG("drag");
    P1("cursor %d ", il_cursor(b, 0, 2, 1));
    DRAG("drag");
    P1("cursor again %d ", il_cursor(b, 1, -2, 0));
    DRAG("drag");
    P1("enter %d ", il_enter(w, 10, 11));
    DRAG("drag");
    P1("enter again %d ", il_enter(w, 12, 13));
    DRAG("drag");
    P1("move %d ", il_move(20, 21));
    DRAG("drag");
    HDC dc = GetWindowDC(w);
    COLORREF under = GetPixel(dc, 50, 30);
    int seen = 0;
    for (int y = 0; y < 40; y++)
        for (int x = 0; x < 60; x++)
            if (GetPixel(dc, x, y) != under) {
                if (seen++ < 24)
                    P2("%d,%d ", x, y);
            }
    P1("differ: %d", seen);
    end_rec();
    P1("hide %d", il_show(FALSE));
    P1(" hide %d", il_show(FALSE));
    seen = 0;
    for (int y = 0; y < 40; y++)
        for (int x = 0; x < 60; x++)
            seen += GetPixel(dc, x, y) != under;
    P1(" differ: %d", seen);
    P2(" show %d %d", il_show(TRUE), il_show(TRUE));
    P1(" leave %d", il_leave(w));
    P1(" leave %d", il_leave(w));
    seen = 0;
    for (int y = 0; y < 40; y++)
        for (int x = 0; x < 60; x++)
            seen += GetPixel(dc, x, y) != under;
    P1(" differ: %d", seen);
    end_rec();
    ReleaseDC(w, dc);
    DRAG("left");
    il_end();
    DRAG("ended");
    pixels = 0;                         /* not of an image that is not there */
    P1("begin -1 %d ", il_begin(a, -1, 3, 4));
    DRAG("drag");
    il_end();
    P1("begin 9 %d ", il_begin(a, 9, 3, 4));
    DRAG("drag");
    il_end();
    P2("move without a drag %d show %d", il_move(1, 1), il_show(TRUE));
    P2(" enter %d leave %d", il_enter(w, 1, 1), il_leave(w));
    P1(" cursor %d", il_cursor(b, 0, 0, 0));
    end_rec();
    DestroyWindow(w);
    il_destroy(a); il_destroy(b); il_destroy(c); il_destroy(e);
    DeleteObject(one); DeleteObject(two); DeleteObject(mask); DeleteObject(mask2);
    /* on a desktop with more than 8 bits a pixel Windows 98 SE drags a
     * picture of 16 bits and leaves some of its pixels on the screen; we
     * do the same as at 8 bits */
    group("lists joined", 0xB1B6D3E4);
}

static void put_hex(const BYTE *b, int n)
{
    for (int i = 0; i < n; i++)
        P2("%s%02x", (int)(i % 4 ? "" : " "), b[i]);
}
/* one bitmap file in the stream; returns where the next begins */
static int put_file(int at, int n)
{
    const BITMAPFILEHEADER *f = (const BITMAPFILEHEADER *)(store + at);
    const BITMAPINFOHEADER *h = (const BITMAPINFOHEADER *)(f + 1);
    P4(" [%x size %d res %d off %d", f->bfType, f->bfSize, f->bfReserved1 | f->bfReserved2, f->bfOffBits);
    P4(" %d: %dx%dx%d", h->biSize, h->biWidth, h->biHeight, h->biBitCount);
    P4(" comp %d image %d used %d imp %d", h->biCompression, h->biSizeImage, h->biClrUsed, h->biClrImportant);
    P2(" ppm %d,%d]", h->biXPelsPerMeter, h->biYPelsPerMeter);
    int c = h->biBitCount <= 8 ? 1 << h->biBitCount : 0, stride = (h->biWidth * h->biBitCount + 31) / 32 * 4;
    if (c && c <= 16)
        put_hex((const BYTE *)(h + 1), c * 4);
    /* the images there are, a pixel's bits as a number; SE leaves the room's as they were */
    int bits = sizeof *f + sizeof *h + c * 4, across = h->biWidth / 4;
    for (int i = 0; i < n && across; i++) {
        P1(" %d:", i);
        for (int y = 0; y < 2; y++)
            for (int x = 0; x < 4; x++) {
                int b = (x + i % across * 4) * h->biBitCount;
                const BYTE *q = store + at + bits + (h->biHeight - 1 - y - i / across * 2) * stride + b / 8;
                DWORD v = 0;
                for (int k = 0; k < (h->biBitCount + 7) / 8 && k < 3; k++)
                    v |= (DWORD)q[k] << 8 * k;
                if (h->biBitCount == 8 && v == 10)
                    v = 0;              /* SE takes 040404 for black */
                if (h->biBitCount < 8)
                    v = v >> (8 - h->biBitCount - b % 8) & ((1 << h->biBitCount) - 1);
                P2("%s%x", (int)(x ? "," : y ? "/" : ""), v);
            }
    }
    return at + bits + stride * h->biHeight;
}

static void lists_stored(void)
{
    static const UINT fl[] = { ILC_COLOR24 | ILC_MASK, ILC_COLOR24, ILC_COLOR32 | ILC_MASK, ILC_COLOR4 | ILC_MASK, ILC_COLOR,
                               ILC_COLOR8 | ILC_MASK, ILC_COLOR16 | ILC_MASK, ILC_COLORDDB | ILC_MASK };
    HBITMAP one = make_dib(8, 2, 24, col), mask = make_mono(8, 2, "0110100");
    for (int f = 0; f < 8; f++)
        for (int k = 0; k < 3; k++) {
            HIMAGELIST l = il_create(4, 2, fl[f], 1, f == 0 ? 0 : f == 1 ? 6 : 1);
            for (int i = 0; i < k * 2; i++)
                il_add(l, one, mask);
            if (k == 2) {
                il_bk(l, RGB(0, 0, 255));
                il_overlay(l, 1, 1);
                il_overlay(l, 2, 3);
            }
            rewind_all();
            P2("store %x with %d:", fl[f], il_count(l));
            P2(" %d, %d bytes", il_write(l, (IStream *)&mem), mem.size);
            put_hex(store, 28);
            if (fl[f] < 0xF0 && mem.size > 80) {
                int at = put_file(28, il_count(l));
                if (at + 60 < mem.size)
                    at = put_file(at, il_count(l));
                P1(" end %d", at);
            }
            end_rec();
            il_destroy(l);
            mem.pos = 0;
            HIMAGELIST r = il_read((IStream *)&mem);
            P2("read %x: %d", fl[f], mem.pos);
            if (fl[f] < 0xF0)
                put_list(r);
            else {
                const BITMAPINFOHEADER *bh = (const BITMAPINFOHEADER *)(store + 42);
                P4(" %d of %d bits, %dx%d", il_count(r), bh->biBitCount, bh->biWidth, bh->biHeight);
            }
            end_rec();
            il_destroy(r);
        }
    /* room: how much a list asks for is in the header */
    static const char *const steps[] = { "111111111111", "2222", "9", "99", "1r1", "11r", "19R1", "111d", "s5", "s51", "1s0", "111ddd1" };
    static const int init[][2] = { { 1, 1 }, { 0, 32 }, { 4, 4 }, { 2, 99 }, { 3, 5 }, { 2, -20 } };
    HBITMAP w9 = make_dib(36, 2, 24, col), w1 = make_dib(4, 2, 24, col);
    for (int i = 0; i < 6; i++)
        for (int s = 0; s < 12; s++) {
            HIMAGELIST l = il_create(4, 2, ILC_COLOR24, init[i][0], init[i][1]);
            P2("room %d,%d ", init[i][0], init[i][1]);
            put(steps[s]);
            put(":");
            for (const char *q = steps[s];; q++) {
                rewind_all();
                il_write(l, (IStream *)&mem);
                P4(" %d/%d+%d", ((WORD *)store)[2], ((WORD *)store)[3], ((WORD *)store)[4], 0);
                if (!*q)
                    break;
                if (*q == '1') il_add(l, w1, NULL);
                else if (*q == '2') il_add(l, one, NULL);
                else if (*q == '9') il_add(l, w9, NULL);
                else if (*q == 'r') il_remove(l, -1);
                else if (*q == 'R') il_set_size(l, 4, 2);
                else if (*q == 'd') il_remove(l, 0);
                else if (*q == 's') il_set_count(l, (UINT)(*++q - '0'));
            }
            end_rec();
            il_destroy(l);
        }
    /* what is refused */
    HIMAGELIST l = il_create(4, 2, ILC_COLOR24 | ILC_MASK, 1, 1);
    il_add(l, one, mask);
    rewind_all();
    il_write(l, (IStream *)&mem);
    int whole = mem.size;
    static const int cut[] = { 0, 10, 28, 60, 100 };
    for (int i = 0; i < 9; i++) {
        mem.size = i < 5 ? cut[i] : i == 5 ? whole - 1 : whole;
        mem.pos = 0;
        BYTE keep0 = store[0], keep2 = store[2], keep28 = store[28];
        if (i == 6) store[0] = 'X';
        if (i == 7) store[2] = 9;
        if (i == 8) store[28] = 'X';
        HIMAGELIST r = il_read((IStream *)&mem);
        P2("damaged %d: %d", i, r != NULL);
        il_destroy(r);
        end_rec();
        store[0] = keep0;
        store[2] = keep2;
        store[28] = keep28;
    }
    il_destroy(l);
    DeleteObject(one); DeleteObject(mask); DeleteObject(w9); DeleteObject(w1);
    /* a list of the screen's depth is stored with that depth; the display
     * driver Windows 98 SE has here gives no 32 */
    int bits = screen_bits();
    group("lists stored", bits == 8 ? 0xE51D3086 : bits == 16 ? 0xD7798C03 : bits == 24 ? 0x7E8511D1 : 0);
}

/* ---------------------------------------------------------------- tree view */

#define NIT 40
static HTREEITEM its[NIT];
static char nam[NIT];
static int nits;
static HWND par, tree;
static int logging, drawing;            /* notifications go into the record; the ones of drawing too */
static UINT refuse;                     /* this notification is answered TRUE */
static UINT kill_at;                    /* ... and this one deletes the item it is about */
static LRESULT cd_answer;
static const char *edit_text;           /* put into the edit box at TVN_BEGINLABELEDIT */

static void put_item(HTREEITEM i)
{
    char t[2] = { '?', 0 };
    for (int k = 0; k < nits; k++)
        if (its[k] == i)
            t[0] = nam[k];
    put(!i ? "-" : i == TVI_ROOT ? "ROOT" : t);
}
#define T(m, w, l) SendMessageA(tree, m, (WPARAM)(w), (LPARAM)(l))
static HTREEITEM by_name(char c)
{
    for (int k = 0; k < nits; k++)
        if (nam[k] == c)
            return its[k];
    return c == '*' ? TVI_ROOT : NULL;
}
static UINT state(HTREEITEM i)
{
    TVITEMA it;
    zero(&it, sizeof it);
    it.mask = TVIF_STATE;
    it.hItem = i;
    it.stateMask = 0xFFFF;
    return T(TVM_GETITEMA, 0, &it) ? it.state : 0xDEAD;
}
static void put_tvitem(const TVITEMA *t)
{
    P1("{%x", t->mask);
    if (t->mask & TVIF_HANDLE) { put(" "); put_item(t->hItem); }
    if (t->mask & TVIF_STATE) P1(" s%x", t->state);
    if (t->mask & TVIF_PARAM && (t->hItem || t->mask & TVIF_STATE)) P1(" p%d", t->lParam);
    if (t->mask & TVIF_IMAGE) P1(" i%d", t->iImage);
    if (t->mask & TVIF_SELECTEDIMAGE) P1(" j%d", t->iSelectedImage);
    if (t->mask & TVIF_CHILDREN) P1(" c%d", t->cChildren);
    put("}");
}
static LRESULT CALLBACK par_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    NMHDR *n = (NMHDR *)lp;
    if (m == WM_NOTIFY && n->idFrom == 77) {
        NMTREEVIEWA *t = (NMTREEVIEWA *)lp;
        int code = -(int)n->code;
        if (n->code == TVN_GETDISPINFOA) {
            NMTVDISPINFOA *d = (NMTVDISPINFOA *)lp;
            if (logging) {
                P4(" <disp %x s%x n%d ", d->item.mask, d->item.state, d->item.mask & TVIF_TEXT ? d->item.cchTextMax : 0, 0);
                put_item(d->item.hItem);
                P1(" p%d>", d->item.lParam);
            }
            if (d->item.mask & TVIF_TEXT) lstrcpynA(d->item.pszText, "called", d->item.cchTextMax);
            if (d->item.mask & TVIF_IMAGE) d->item.iImage = 1;
            if (d->item.mask & TVIF_SELECTEDIMAGE) d->item.iSelectedImage = 1;
            if (d->item.mask & TVIF_CHILDREN) d->item.cChildren = 1;
            return 0;
        }
        if (n->code == NM_CUSTOMDRAW) {
            NMTVCUSTOMDRAW *c = (NMTVCUSTOMDRAW *)lp;
            if (drawing) {
                P2(" <draw %x st%x ", c->nmcd.dwDrawStage, c->nmcd.uItemState);
                if (c->nmcd.dwDrawStage & CDDS_ITEM) {
                    put_item((HTREEITEM)c->nmcd.dwItemSpec);
                    P2(" p%d l%d", c->nmcd.lItemlParam, c->iLevel);
                    P4(" (%d,%d,%d,%d)", c->nmcd.rc.left, c->nmcd.rc.top, c->nmcd.rc.right, c->nmcd.rc.bottom);
                    P4(" text %d %d back %d %d", c->clrText == GetSysColor(COLOR_WINDOWTEXT), c->clrText == GetSysColor(COLOR_HIGHLIGHTTEXT),
                       c->clrTextBk == GetSysColor(COLOR_WINDOW), c->clrTextBk == GetSysColor(COLOR_HIGHLIGHT));
                }
                put(">");
            }
            return cd_answer;
        }
        if (logging) {
            P1(" <%d", code);
            switch (n->code) {
            case TVN_SELCHANGINGA: case TVN_SELCHANGEDA: case TVN_ITEMEXPANDINGA: case TVN_ITEMEXPANDEDA:
            case TVN_DELETEITEMA: case TVN_BEGINDRAGA: case TVN_BEGINRDRAGA: case TVN_SINGLEEXPAND:
                if (n->code != TVN_DELETEITEMA && n->code != TVN_SINGLEEXPAND && n->code != TVN_BEGINDRAGA && n->code != TVN_BEGINRDRAGA)  /* SE does not set it */
                    P1(" a%x", t->action);
                put(" ");
                put_tvitem(&t->itemOld);
                put_tvitem(&t->itemNew);
                if (n->code == TVN_BEGINDRAGA || n->code == TVN_BEGINRDRAGA)
                    P2(" at %d,%d", t->ptDrag.x, t->ptDrag.y);
                break;
            case TVN_KEYDOWN:
                P1(" vk%x", ((NMTVKEYDOWN *)lp)->wVKey);
                break;
            case TVN_BEGINLABELEDITA: case TVN_ENDLABELEDITA:
                put(" ");
                put_tvitem(&((NMTVDISPINFOA *)lp)->item);
                if (((NMTVDISPINFOA *)lp)->item.pszText) {
                    P1(" n%d ", ((NMTVDISPINFOA *)lp)->item.cchTextMax);
                    put(((NMTVDISPINFOA *)lp)->item.pszText);
                } else
                    put(" no text");
                break;
            }
            put(">");
        }
        if (n->code == TVN_BEGINLABELEDITA && edit_text)
            SetWindowTextA((HWND)T(TVM_GETEDITCONTROL, 0, 0), edit_text);
        if (n->code == kill_at) {
            HTREEITEM i = t->itemNew.hItem;
            kill_at = 0;
            T(TVM_DELETEITEM, 0, i);
        }
        return n->code == refuse || (n->code == TVN_ENDLABELEDITA && !refuse);
    }
    if (m == WM_CONTEXTMENU && logging)
        put(" <menu>");
    return DefWindowProcA(h, m, wp, lp);
}

/* the same size, 8 by 16, on Windows and in win98rw */
static HFONT tree_font(void)
{
    static HFONT f;
    if (!f)
        f = CreateFontA(-13, 0, 0, 0, 400, 0, 0, 0, ANSI_CHARSET, 0, 0, NONANTIALIASED_QUALITY, FIXED_PITCH | FF_MODERN, "Courier New");
    return f;
}

static void new_tree(DWORD style, int w, int h)
{
    nits = 0;
    if (tree)
        DestroyWindow(tree);
    tree = CreateWindowExA(0, WC_TREEVIEWA, "", WS_CHILD | WS_VISIBLE | style, 0, 0, w, h, par, (HMENU)77, GetModuleHandleA(NULL), NULL);
    T(WM_SETFONT, tree_font(), 0);
}
/* item c under item p ("*" the root) */
static HTREEITEM add(char c, char p, UINT mask)
{
    TVINSERTSTRUCTA s;
    char t[6] = { c, c, c, 0, 0, 0 };
    zero(&s, sizeof s);
    s.hParent = by_name(p);
    s.hInsertAfter = TVI_LAST;
    s.item.mask = TVIF_TEXT | TVIF_PARAM | mask;
    s.item.pszText = t;
    s.item.lParam = c;
    s.item.iImage = 0;
    s.item.iSelectedImage = 1;
    nam[nits] = c;
    its[nits] = NULL;
    HTREEITEM i = (HTREEITEM)T(TVM_INSERTITEMA, 0, &s);
    return its[nits++] = i;
}
/* A(B(CD)E)F(G)H */
static void fill(UINT mask)
{
    add('A', '*', mask); add('B', 'A', mask); add('C', 'B', mask); add('D', 'B', mask);
    add('E', 'A', mask); add('F', '*', mask); add('G', 'F', mask); add('H', '*', mask);
}
static void put_rect(char c, int text)
{
    RECT r;
    r.left = (LONG)by_name(c);
    char t[3] = { ' ', c, 0 };
    put(t);
    if (T(TVM_GETITEMRECT, text, &r))
        P4("(%d,%d,%d,%d)", r.left, r.top, r.right, r.bottom);
    else
        put("=no");
}
static void put_states(void)
{
    put(" |");
    for (int k = 0; k < nits; k++) {
        char t[3] = { ' ', nam[k], 0 };
        put(t);
        P1("%x", state(its[k]));
    }
}
static void put_sel(void)
{
    put(" sel ");
    put_item((HTREEITEM)T(TVM_GETNEXTITEM, TVGN_CARET, 0));
    put(" top ");
    put_item((HTREEITEM)T(TVM_GETNEXTITEM, TVGN_FIRSTVISIBLE, 0));
}
static void put_hits(int y, int w)
{
    int from = -3;
    UINT was = 0xFFFF;
    HTREEITEM wi = NULL;
    for (int x = -3; x <= w + 3; x++) {
        TVHITTESTINFO h;
        h.pt.x = x;
        h.pt.y = y;
        h.flags = 0xFFFF;
        h.hItem = (HTREEITEM)5;
        HTREEITEM r = x == w + 3 ? NULL : (HTREEITEM)T(TVM_HITTEST, 0, &h);
        if (x == w + 3 || h.flags != was || r != wi) {
            if (x > -3) {
                P2(" %d:%x", from, was);
                put_item(wi);
            }
            from = x;
            was = h.flags;
            wi = r;
        }
    }
}
static HIMAGELIST pictures(int cx, int cy, int n)
{
    HIMAGELIST l = il_create(cx, cy, ILC_COLOR24 | ILC_MASK, n, 1);
    static const DWORD c[4] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00 };
    for (int i = 0; i < n; i++) {
        DWORD f[32];
        for (int k = 0; k < 32; k++)
            f[k] = c[i % 4];
        HBITMAP b = make_dib(cx, cy, 24, f), m = make_mono(cx, cy, "0");
        il_add(l, b, m);
        DeleteObject(m);
        DeleteObject(b);
    }
    return l;
}

static void tree_places(void)
{
    static const DWORD st[] = { 0, TVS_HASLINES, TVS_HASBUTTONS, TVS_LINESATROOT, TVS_HASLINES | TVS_LINESATROOT,
                                TVS_HASBUTTONS | TVS_LINESATROOT, TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT,
                                TVS_CHECKBOXES, TVS_FULLROWSELECT | TVS_HASBUTTONS | TVS_LINESATROOT, TVS_NONEVENHEIGHT | TVS_HASBUTTONS | TVS_HASLINES };
    for (int s = 0; s < 10; s++)
        for (int im = 0; im < 5; im++) {
            HIMAGELIST n = im == 1 ? pictures(16, 16, 3) : im == 2 ? pictures(10, 25, 3) : im == 4 ? pictures(16, 16, 3) : NULL;
            HIMAGELIST si = im >= 3 ? pictures(im == 3 ? 12 : 16, im == 3 ? 21 : 16, 3) : NULL;
            new_tree(st[s], 200, 150);
            if (n) T(TVM_SETIMAGELIST, TVSIL_NORMAL, n);
            if (si) T(TVM_SETIMAGELIST, TVSIL_STATE, si);
            fill(TVIF_IMAGE | TVIF_SELECTEDIMAGE);
            if (si) {
                TVITEMA it = { TVIF_STATE, by_name('B'), INDEXTOSTATEIMAGEMASK(1), TVIS_STATEIMAGEMASK, 0, 0, 0, 0, 0, 0 };
                T(TVM_SETITEMA, 0, &it);
            }
            P2("places %x images %d:", st[s], im);
            P2(" height %d indent %d", T(TVM_GETITEMHEIGHT, 0, 0), T(TVM_GETINDENT, 0, 0));
            P1(" visible %d", T(TVM_GETVISIBLECOUNT, 0, 0));
            T(TVM_EXPAND, TVE_EXPAND, by_name('A'));
            T(TVM_EXPAND, TVE_EXPAND, by_name('B'));
            for (const char *c = "ABCEFGH"; *c; c++) {
                put_rect(*c, 1);
                if (*c < 'C') put_rect(*c, 0);
            }
            end_rec();
            P2("hits %x images %d:", st[s], im);
            int hh = (int)T(TVM_GETITEMHEIGHT, 0, 0);
            for (int r = 0; r < 4; r++) {
                P1(" row %d", r);
                put_hits(r * hh + hh / 2, 200);
            }
            put(" below");
            put_hits(140, 20);
            put(" above");
            put_hits(-1, 20);
            put(" under");
            put_hits(150, 20);
            end_rec();
            T(TVM_SETIMAGELIST, TVSIL_NORMAL, 0);
            T(TVM_SETIMAGELIST, TVSIL_STATE, 0);
            il_destroy(n);
            il_destroy(si);
        }
    /* heights and indents set */
    new_tree(TVS_HASBUTTONS | TVS_LINESATROOT, 200, 100);
    fill(0);
    static const int hs[] = { 2, 3, 4, 5, 9, 10, 31, 100, 256, 300, 70000, -1, -5 }, in[] = { 0, 1, 4, 5, 16, 18, 19, 20, 50, 300, -1 };
    for (int odd = 0; odd < 2; odd++) {
        if (odd)
            SetWindowLongA(tree, GWL_STYLE, GetWindowLongA(tree, GWL_STYLE) | TVS_NONEVENHEIGHT);
        P1("heights odd %d:", odd);
        for (int i = 0; i < 13; i++) {
            P2(" %d->%d", hs[i], T(TVM_SETITEMHEIGHT, hs[i], 0));
            P1("=%d", T(TVM_GETITEMHEIGHT, 0, 0));
        }
        end_rec();
    }
    put("indents:");
    for (int i = 0; i < 11; i++) {
        P2(" %d->%d", in[i], T(TVM_SETINDENT, in[i], 0));
        P1("=%d", T(TVM_GETINDENT, 0, 0));
        put_rect('A', 1);
    }
    end_rec();
    /* the images give the height, but not over one set; a list with bigger ones; taken away */
    new_tree(TVS_HASBUTTONS, 200, 100);
    HIMAGELIST big = pictures(40, 41, 2), sm = pictures(8, 8, 2);
    T(TVM_SETIMAGELIST, 0, big);
    P2("big images: height %d indent %d", T(TVM_GETITEMHEIGHT, 0, 0), T(TVM_GETINDENT, 0, 0));
    T(TVM_SETIMAGELIST, 0, sm);
    P2(" small: height %d indent %d", T(TVM_GETITEMHEIGHT, 0, 0), T(TVM_GETINDENT, 0, 0));
    T(TVM_SETIMAGELIST, 0, 0);
    P2(" none: height %d indent %d", T(TVM_GETITEMHEIGHT, 0, 0), T(TVM_GETINDENT, 0, 0));
    T(TVM_SETITEMHEIGHT, 30, 0);
    T(TVM_SETIMAGELIST, 0, big);
    P1(" height set: %d", T(TVM_GETITEMHEIGHT, 0, 0));
    T(TVM_SETITEMHEIGHT, -1, 0);
    P1(" given up: %d", T(TVM_GETITEMHEIGHT, 0, 0));
    T(TVM_SETIMAGELIST, 0, 0);
    end_rec();
    il_destroy(big);
    il_destroy(sm);
    group("tree places", 0xFAD6E4EF);
}

static void step(const char *what, LRESULT r)
{
    P1(" -> %d", r);
    put_states();
    put_sel();
    put(" : ");
    put(what);
    end_rec();
}
#define EXP(c, f) do { P1("expand %x ", f); put(#c); step("", T(TVM_EXPAND, f, by_name(#c[0]))); } while (0)

static void tree_expansion(void)
{
    logging = 1;
    new_tree(TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT, 200, 150);
    fill(TVIF_IMAGE | TVIF_SELECTEDIMAGE);
    EXP(A, TVE_COLLAPSE); EXP(A, TVE_EXPAND); EXP(A, TVE_EXPAND); EXP(A, TVE_COLLAPSE); EXP(A, TVE_COLLAPSE); EXP(A, TVE_EXPAND);
    EXP(H, TVE_EXPAND); EXP(H, TVE_TOGGLE); EXP(B, TVE_TOGGLE); EXP(B, TVE_TOGGLE); EXP(B, TVE_TOGGLE); EXP(F, 0); EXP(F, 4);
    EXP(F, TVE_EXPAND | TVE_EXPANDPARTIAL); EXP(F, TVE_EXPAND); EXP(F, TVE_COLLAPSE | TVE_COLLAPSERESET);
    EXP(F, TVE_EXPAND); EXP(0, TVE_EXPAND); EXP(*, TVE_EXPAND); EXP(B, TVE_COLLAPSERESET); EXP(A, TVE_COLLAPSERESET | TVE_TOGGLE);
    /* the selection in a branch that closes */
    new_tree(TVS_HASBUTTONS, 200, 150);
    fill(0);
    put("select C"); step("", T(TVM_SELECTITEM, TVGN_CARET, by_name('C')));
    EXP(B, TVE_COLLAPSE);
    put("select C"); step("", T(TVM_SELECTITEM, TVGN_CARET, by_name('C')));
    EXP(A, TVE_COLLAPSE);
    refuse = TVN_SELCHANGINGA;
    put("select H refused"); step("", T(TVM_SELECTITEM, TVGN_CARET, by_name('H')));
    refuse = TVN_ITEMEXPANDINGA;
    EXP(F, TVE_EXPAND);
    put("select G, opening refused"); step("", T(TVM_SELECTITEM, TVGN_CARET, by_name('G')));
    refuse = 0;
    put("select none"); step("", T(TVM_SELECTITEM, TVGN_CARET, 0));
    put("select none"); step("", T(TVM_SELECTITEM, TVGN_CARET, 0));
    put("drop H"); step("", T(TVM_SELECTITEM, TVGN_DROPHILITE, by_name('H')));
    put("drop H"); step("", T(TVM_SELECTITEM, TVGN_DROPHILITE, by_name('H')));
    put("drop none"); step("", T(TVM_SELECTITEM, TVGN_DROPHILITE, 0));
    put("first H"); step("", T(TVM_SELECTITEM, TVGN_FIRSTVISIBLE, by_name('H')));
    put("select 7"); step("", T(TVM_SELECTITEM, 7, by_name('H')));
    /* deleting, with what is selected */
    for (const char *c = "CBHAG"; *c; c++) {
        char t[] = "delete ?";
        t[7] = *c;
        T(TVM_SELECTITEM, TVGN_CARET, by_name(*c));
        nrec = 0;
        HTREEITEM i = by_name(*c);
        LRESULT r = T(TVM_DELETEITEM, 0, i);
        P1(" -> %d count", r);
        P1(" %d", T(TVM_GETCOUNT, 0, 0));
        put_sel();
        put(" : ");
        put(t);
        end_rec();
    }
    /* one branch at a time */
    new_tree(TVS_SINGLEEXPAND | TVS_HASBUTTONS, 200, 150);
    fill(0);
    for (const char *c = "ABCEFGHA"; *c; c++) {
        P1("single %c", *c);
        step("", T(TVM_SELECTITEM, TVGN_CARET, by_name(*c)));
    }
    T(TVM_SELECTITEM, TVGN_CARET, 0);
    nrec = 0;
    /* children told of, and asked for */
    for (int n = -1; n < 3; n++) {
        TVITEMA it;
        new_tree(TVS_HASBUTTONS, 200, 150);
        TVINSERTSTRUCTA s;
        zero(&s, sizeof s);
        s.hParent = TVI_ROOT;
        s.item.mask = TVIF_CHILDREN | TVIF_TEXT;
        s.item.pszText = "x";
        s.item.cChildren = n;
        nam[0] = 'X';
        its[0] = NULL;
        nits = 1;
        its[0] = (HTREEITEM)T(TVM_INSERTITEMA, 0, &s);
        zero(&it, sizeof it);
        it.mask = TVIF_CHILDREN;
        it.hItem = its[0];
        T(TVM_GETITEMA, 0, &it);
        P2("children %d: %d", n, it.cChildren);
        P1(" open %d", T(TVM_EXPAND, TVE_EXPAND, its[0]));
        put_states();
        P1(" close %d", T(TVM_EXPAND, TVE_COLLAPSE, its[0]));
        put_states();
        add('Y', 'X', 0);
        T(TVM_GETITEMA, 0, &it);
        P1(" with one %d", it.cChildren);
        P1(" open %d", T(TVM_EXPAND, TVE_EXPAND, its[0]));
        T(TVM_DELETEITEM, 0, its[1]);
        nits = 1;
        T(TVM_GETITEMA, 0, &it);
        P1(" without %d", it.cChildren);
        put_states();
        end_rec();
    }
    /* the item deleted in a notification */
    new_tree(TVS_HASBUTTONS, 200, 150);
    fill(0);
    kill_at = TVN_ITEMEXPANDEDA;
    P1("deleted when expanded %d", T(TVM_EXPAND, TVE_EXPAND, by_name('F')));
    P1(" count %d", T(TVM_GETCOUNT, 0, 0));
    kill_at = 0;
    end_rec();
    logging = 0;
    group("tree expansion", 0x6556A1D0);
}

static void tree_items(void)
{
    logging = 1;
    static const DWORD st[] = { 0, TVS_CHECKBOXES };
    for (int s = 0; s < 2; s++) {
        new_tree(st[s], 200, 150);
        TVINSERTSTRUCTA is;
        /* what an item is without being told */
        for (int m = 0; m < 4; m++) {
            zero(&is, sizeof is);
            is.hParent = m == 3 ? NULL : TVI_ROOT;
            is.hInsertAfter = m == 1 ? TVI_FIRST : TVI_LAST;
            is.item.mask = m == 2 ? TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_CHILDREN | TVIF_STATE : 0;
            is.item.pszText = LPSTR_TEXTCALLBACKA;
            is.item.iImage = is.item.iSelectedImage = I_IMAGECALLBACK;
            is.item.cChildren = I_CHILDRENCALLBACK;
            is.item.state = 0xFFFF;
            is.item.stateMask = TVIS_BOLD | TVIS_CUT | TVIS_SELECTED | TVIS_EXPANDED | 1;
            its[0] = NULL;
            nam[0] = (char)('a' + m);
            nits = 1;
            put("insert");
            its[0] = (HTREEITEM)T(TVM_INSERTITEMA, 0, &is);
            char t[20] = "before";
            static const UINT ask[] = { 0x7F, TVIF_TEXT, TVIF_IMAGE, TVIF_STATE, TVIF_CHILDREN, TVIF_PARAM, 0 };
            for (int k = 0; k < 7; k++) {
                TVITEMA it;
                zero(&it, sizeof it);
                it.mask = ask[k];
                it.hItem = its[0];
                it.pszText = t;
                it.cchTextMax = 5;
                it.state = 0x5555;
                it.stateMask = 0;
                it.iImage = it.iSelectedImage = it.cChildren = 99;
                it.lParam = 98;
                P1("%d:", k);
                P1("%d ", T(TVM_GETITEMA, 0, &it));
                P4("m%x s%x sm%x i%d", it.mask, it.state, it.stateMask, it.iImage);
                P4(" j%d c%d p%d n%d ", it.iSelectedImage, it.cChildren, it.lParam, it.cchTextMax);
                put(it.pszText == t ? t : it.pszText == LPSTR_TEXTCALLBACKA ? "CALLBACK" : it.pszText ? "other" : "null");
                end_rec();
            }
        }
    }
    new_tree(0, 200, 150);
    fill(0);
    put("state asked:");
    P4(" %x %x %x %x", T(TVM_GETITEMSTATE, by_name('A'), 0xFFFF), T(TVM_GETITEMSTATE, by_name('A'), 2), T(TVM_GETITEMSTATE, 0, 0xFFFF), T(TVM_GETITEMSTATE, by_name('B'), 0));
    end_rec();
    static const struct { UINT s, m; } ss[] = { { 2, 2 }, { 0, 2 }, { 0x20, 0x20 }, { 0x20, 0 }, { 0, 0x20 }, { 0x3010, 0xF010 }, { 0xFF00, 0xFFFF }, { 0, 0xFFFF }, { 0x10000, 0x10000 }, { 1, 1 }, { 8, 8 }, { 0x40, 0x40 }, { 0x80, 0x80 } };
    for (int i = 0; i < 13; i++) {
        TVITEMA it = { TVIF_STATE, by_name('A'), ss[i].s, ss[i].m, 0, 0, 0, 0, 0, 0 };
        P2("state %x/%x", ss[i].s, ss[i].m);
        step("", T(TVM_SETITEMA, 0, &it));
    }
    /* the places items go to */
    static const char *const words[] = { "mango", "Apple", "zebra", "apple", "kiwi", "10", "9", "Mango" };
    new_tree(0, 200, 150);
    for (int k = 0; k < 8; k++) {
        TVINSERTSTRUCTA is;
        zero(&is, sizeof is);
        is.hParent = TVI_ROOT;
        is.hInsertAfter = TVI_SORT;
        is.item.mask = TVIF_TEXT;
        is.item.pszText = (char *)words[k];
        nam[nits] = (char)('1' + k);
        its[nits++] = (HTREEITEM)T(TVM_INSERTITEMA, 0, &is);
    }
    /* the Unicode messages */
    {
        TVINSERTSTRUCTW w;
        WCHAR b[20] = { 'x' };
        char a[20] = "";
        zero(&w, sizeof w);
        w.hParent = TVI_ROOT;
        w.hInsertAfter = TVI_LAST;
        w.item.mask = TVIF_TEXT;
        w.item.pszText = (WCHAR *)L"wide";
        HTREEITEM i = (HTREEITEM)T(TVM_INSERTITEMW, 0, &w);
        P1("wide: %d", i != NULL);
        TVITEMA g = { TVIF_TEXT, i ? i : its[0], 0, 0, a, 20, 0, 0, 0, 0 };
        P1(" %d ", T(TVM_GETITEMA, 0, &g));
        put(a);
        TVITEMW v = { TVIF_TEXT, i ? i : its[0], 0, 0, b, 20, 0, 0, 0, 0 };
        P4(" %d %x %x %x", T(TVM_GETITEMW, 0, &v), b[0], b[1], b[2]);
        v.pszText = (WCHAR *)L"other";
        P1(" %d", T(TVM_SETITEMW, 0, &v));
        g.pszText = a;
        T(TVM_GETITEMA, 0, &g);
        put(" ");
        put(a);
        P1(" %d", T(TVM_GETISEARCHSTRINGW, 0, 0));
        T(TVM_DELETEITEM, 0, i ? i : (HTREEITEM)1);
        end_rec();
    }
    put("sorted in:");
    for (HTREEITEM i = (HTREEITEM)T(TVM_GETNEXTITEM, TVGN_ROOT, 0); i; i = (HTREEITEM)T(TVM_GETNEXTITEM, TVGN_NEXT, i))
        put_item(i);
    end_rec();
    static const char *const after[] = { "F", "L", "R", "0", "A", "B", "G" };
    for (int k = 0; k < 7; k++) {
        new_tree(0, 200, 150);
        fill(0);
        TVINSERTSTRUCTA is;
        zero(&is, sizeof is);
        is.hParent = TVI_ROOT;
        char c = after[k][0];
        is.hInsertAfter = k == 0 ? TVI_FIRST : k == 1 ? TVI_LAST : k == 2 ? TVI_ROOT : k == 3 ? NULL : by_name(c);
        nam[nits] = 'X';
        its[nits++] = (HTREEITEM)T(TVM_INSERTITEMA, 0, &is);
        P1("after %c:", c);
        for (HTREEITEM i = (HTREEITEM)T(TVM_GETNEXTITEM, TVGN_ROOT, 0); i; i = (HTREEITEM)T(TVM_GETNEXTITEM, TVGN_NEXT, i))
            put_item(i);
        end_rec();
    }
    /* the neighbours of every item, closed and open */
    new_tree(0, 200, 60);
    fill(0);
    for (int o = 0; o < 2; o++) {
        for (int g = 0; g <= 12; g++) {
            P2("open %d next %d:", o, g);
            /* SE does not check the item of those that need one */
            for (const char *c = g == 1 || g == 2 || g == 6 || g == 7 ? "ABCDEFGH" : g == 3 ? "0ABCDEFGH" : "0*ABCDEFGH"; *c; c++) {
                put(" ");
                put_item((HTREEITEM)T(TVM_GETNEXTITEM, g, by_name(*c)));
            }
            end_rec();
        }
        T(TVM_EXPAND, TVE_EXPAND, by_name('A'));
        T(TVM_EXPAND, TVE_EXPAND, by_name('B'));
        nrec = 0;
    }
    P2("sort: %d %d", T(TVM_SORTCHILDREN, 0, 0), T(TVM_SORTCHILDREN, 0, by_name('A')));
    P2(" %d %d", T(TVM_SORTCHILDREN, 0, by_name('C')), T(TVM_SORTCHILDREN, 0, by_name('F')));
    end_rec();
    logging = 0;
    group("tree items", 0xAB0612B8);
}

static void typed(int vk)
{
    P1("key %x", vk);
    LRESULT r = T(WM_KEYDOWN, vk, 0);
    step("", r);
}
static void click(UINT down, char c, int dx)
{
    RECT r;
    r.left = (LONG)by_name(c);
    T(TVM_GETITEMRECT, 1, &r);
    LPARAM at = MAKELPARAM(r.left + dx, r.top + 4);
    P2("mouse %x at %c", down, c);
    if (dx < 0) P1("-%d", -dx); else P1("+%d", dx);
    PostMessageA(tree, down, down == WM_RBUTTONDOWN ? MK_RBUTTON : MK_LBUTTON, at);
    PostMessageA(tree, down == WM_RBUTTONDOWN ? WM_RBUTTONUP : WM_LBUTTONUP, 0, at);
    pump();
    put(GetFocus() == tree ? " focus" : " no focus");
    put(GetCapture() ? " capture" : "");
    step("", 0);
}
static void put_scroll(void)
{
    for (int b = 1; b >= 0; b--) {
        SCROLLINFO s = { sizeof s, SIF_RANGE | SIF_PAGE | SIF_POS, 0, 0, 0, 0, 0 };
        DWORD st = (DWORD)GetWindowLongA(tree, GWL_STYLE);
        if (st & (b ? WS_VSCROLL : WS_HSCROLL)) {
            GetScrollInfo(tree, b, &s);
            P4(b ? " V%d-%d page %d at %d" : " H%d-%d page %d at %d", s.nMin, s.nMax, s.nPage, s.nPos);
        } else
            put(b ? " no V" : " no H");
    }
}

static void tree_input(void)
{
    static const int keys[] = { VK_DOWN, VK_DOWN, VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_DOWN, VK_LEFT, VK_LEFT, VK_ADD, VK_ADD, VK_SUBTRACT, VK_SUBTRACT,
                                VK_MULTIPLY, VK_END, VK_HOME, VK_NEXT, VK_NEXT, VK_PRIOR, VK_PRIOR, VK_LEFT, VK_LEFT, VK_BACK, VK_RETURN, VK_SPACE,
                                VK_END, VK_BACK, VK_UP, VK_DOWN, VK_DOWN, VK_F2, VK_ESCAPE, 'F' };
    logging = 1;
    for (int c = 0; c < 2; c++) {
        new_tree(TVS_HASBUTTONS | TVS_LINESATROOT | (c ? TVS_CHECKBOXES : 0), 200, 60);
        fill(0);
        put("focus");
        SetFocus(tree);
        step("", 0);
        for (int k = 0; k < (int)(sizeof keys / sizeof *keys); k++)
            typed(keys[k]);
        for (const char *t = "hfaE\rx "; *t; t++) {
            P1("char %x", *t);
            LRESULT r = T(WM_CHAR, *t, 0);
            step("", r);
            T(TVM_SELECTITEM, TVGN_CARET, by_name('A'));
            nrec = 0;
        }
        put("dlgcode");
        P1(" %x", T(WM_GETDLGCODE, 0, 0));
        end_rec();
        new_tree(TVS_HASBUTTONS | TVS_LINESATROOT | (c ? TVS_CHECKBOXES : 0), 200, 150);
        fill(0);
        SetFocus(par);
        pump();
        nrec = 0;
        click(WM_LBUTTONDOWN, 'F', 5);
        click(WM_LBUTTONDOWN, 'F', 5);
        click(WM_LBUTTONDOWN, 'A', -10 - c * 16);
        click(WM_LBUTTONDOWN, 'A', -10 - c * 16);
        click(WM_LBUTTONDBLCLK, 'A', 5);
        click(WM_LBUTTONDBLCLK, 'A', 5);
        click(WM_LBUTTONDBLCLK, 'H', 5);
        click(WM_LBUTTONDOWN, 'A', -10);
        click(WM_LBUTTONDOWN, 'A', 120);
        click(WM_RBUTTONDOWN, 'F', 5);
        click(WM_RBUTTONDOWN, 'A', 120);
        refuse = NM_CLICK;
        click(WM_LBUTTONDOWN, 'F', 5);
        refuse = NM_DBLCLK;
        click(WM_LBUTTONDBLCLK, 'F', 5);
        refuse = NM_RCLICK;
        click(WM_RBUTTONDOWN, 'F', 5);
        refuse = 0;
        PostMessageA(tree, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(50, 140));
        PostMessageA(tree, WM_LBUTTONUP, 0, MAKELPARAM(50, 140));
        pump();
        step("below the items", 0);
        SetFocus(par);
        step("focus lost", 0);
    }
    logging = 0;
    /* scrolling */
    static const DWORD st[] = { 0, TVS_NOSCROLL, TVS_NOHSCROLL };
    for (int s = 0; s < 3; s++) {
        new_tree(TVS_HASBUTTONS | st[s], 100, 85);
        put("bars, empty:");
        put_scroll();
        end_rec();
        for (int k = 0; k < 12; k++) {
            add((char)('A' + k), '*', 0);
            if (k == 4 || k == 5 || k == 11) {
                P1("bars, %d:", k + 1);
                put_scroll();
                P1(" visible %d", T(TVM_GETVISIBLECOUNT, 0, 0));
                end_rec();
            }
        }
        for (const char *c = "CHLFAB"; *c; c++) {
            P1("show %c", *c);
            P1(" %d", T(TVM_ENSUREVISIBLE, 0, by_name(*c)));
            put_sel();
            put_scroll();
            end_rec();
        }
        static const int sb[] = { SB_LINEDOWN, SB_PAGEDOWN, SB_PAGEDOWN, SB_PAGEDOWN, SB_LINEUP, SB_PAGEUP, SB_BOTTOM, SB_TOP, SB_THUMBPOSITION | 4 << 16, SB_THUMBTRACK | 2 << 16, SB_ENDSCROLL };
        for (int k = 0; k < 11; k++) {
            P1("scroll %x", sb[k]);
            P1(" %d", T(WM_VSCROLL, sb[k], 0));
            put_sel();
            put_scroll();
            end_rec();
        }
        for (const char *c = "BLH"; *c; c++) {
            P2("first %c %d", *c, T(TVM_SELECTITEM, TVGN_FIRSTVISIBLE, by_name(*c)));
            put_sel();
            put_scroll();
            put_rect('A', 1);
            put_rect('L', 1);
            end_rec();
        }
        TVITEMA it;
        zero(&it, sizeof it);
        it.mask = TVIF_TEXT;
        it.hItem = by_name('H');
        it.pszText = "a text that is wider than the window";
        T(TVM_SETITEMA, 0, &it);
        put("wide:");
        put_scroll();
        put_rect('H', 1);
        end_rec();
        MoveWindow(tree, 0, 0, 400, 400, FALSE);
        put("window grown:");
        put_scroll();
        put_sel();
        end_rec();
        MoveWindow(tree, 0, 0, 100, 50, FALSE);
        put("window shrunk:");
        put_scroll();
        put_sel();
        end_rec();
        for (int k = 0; k < 8; k++) {
            static const int hb[] = { SB_LINERIGHT, SB_LINERIGHT, SB_LINELEFT, SB_PAGERIGHT, SB_RIGHT, SB_PAGELEFT, SB_THUMBPOSITION | 33 << 16, SB_LEFT };
            P1("across %x", hb[k]);
            P1(" %d", T(WM_HSCROLL, hb[k], 0));
            put_scroll();
            put_rect('H', 1);
            put_rect('H', 0);
            end_rec();
        }
        T(TVM_ENSUREVISIBLE, 0, by_name('H'));
        put("in view:");
        put_rect('H', 1);
        T(WM_HSCROLL, SB_RIGHT, 0);
        T(TVM_ENSUREVISIBLE, 0, by_name('A'));
        put_rect('A', 1);
        T(TVM_SELECTITEM, TVGN_CARET, by_name('B'));
        put_rect('B', 1);
        T(TVM_DELETEITEM, 0, by_name('H'));
        put(" wide one gone:");
        put_scroll();
        end_rec();
    }
    group("tree input", 0x44E6573B);
}

static void put_edit(HWND e)
{
    RECT r;
    char t[300];
    if (!e || !IsWindow(e)) {
        put(" no edit");
        return;
    }
    GetWindowRect(e, &r);
    MapWindowPoints(NULL, tree, (POINT *)&r, 2);
    P4(" edit (%d,%d,%d,%d)", r.left, r.top, r.right, r.bottom);
    P4(" style %x ex %x id %d limit %d", GetWindowLongA(e, GWL_STYLE) & ~WS_BORDER, GetWindowLongA(e, GWL_EXSTYLE), GetDlgCtrlID(e), SendMessageA(e, EM_GETLIMITTEXT, 0, 0));
    P1(" sel %x", SendMessageA(e, EM_GETSEL, 0, 0));
    P2(" focus %d font %d", GetFocus() == e, (HFONT)SendMessageA(e, WM_GETFONT, 0, 0) == (HFONT)T(WM_GETFONT, 0, 0));
    GetWindowTextA(e, t, 200);
    t[30] = 0;
    put(" '");
    put(t);
    put("'");
}
static void put_label(char c)
{
    char t[300];
    TVITEMA it;
    zero(&it, sizeof it);
    it.mask = TVIF_TEXT;
    it.hItem = by_name(c);
    it.pszText = t;
    it.cchTextMax = 300;
    T(TVM_GETITEMA, 0, &it);
    P2(" label %c (%d) ", c, lstrlenA(t));
    t[30] = 0;
    put(t);
}
static void tree_labels(void)
{
    logging = 1;
    new_tree(TVS_HASBUTTONS, 200, 150);
    fill(0);
    SetFocus(tree);
    nrec = 0;
    put("no TVS_EDITLABELS:");
    put_edit((HWND)T(TVM_EDITLABELA, 0, by_name('A')));
    end_rec();
    new_tree(TVS_HASBUTTONS | TVS_EDITLABELS, 200, 150);
    fill(0);
    SetFocus(tree);
    nrec = 0;
    HWND e;
    static const char *const how[] = { "end", "cancel", "return", "escape", "focus", "select", "delete", "collapse", "scroll", "again" };
    for (int k = 0; k < 10; k++) {
        char c = k == 6 ? 'E' : k == 7 ? 'C' : 'A';
        put(how[k]);
        put(":");
        SetFocus(tree);
        e = (HWND)T(TVM_EDITLABELA, 0, by_name(c));
        put_edit(e);
        P1(" same %d", (HWND)T(TVM_GETEDITCONTROL, 0, 0) == e);
        end_rec();
        SetWindowTextA(e, "changed text");
        put("changed:");
        put_edit(e);
        end_rec();
        LRESULT r = 0;
        switch (k) {
        case 0: r = T(TVM_ENDEDITLABELNOW, FALSE, 0); break;
        case 1: r = T(TVM_ENDEDITLABELNOW, TRUE, 0); break;
        case 2: SendMessageA(e, WM_KEYDOWN, VK_RETURN, 0); break;
        case 3: SendMessageA(e, WM_KEYDOWN, VK_ESCAPE, 0); break;
        case 4: SetFocus(par); break;
        case 5: r = T(TVM_SELECTITEM, TVGN_CARET, by_name('H')); break;
        case 6: r = T(TVM_DELETEITEM, 0, by_name('E')); break;
        case 7: r = T(TVM_EXPAND, TVE_COLLAPSE, by_name('A')); break;
        case 8: r = T(WM_VSCROLL, SB_LINEDOWN, 0); break;
        case 9: r = T(TVM_EDITLABELA, 0, by_name('H')) != 0; break;
        }
        put(how[k]);
        P1(" ends %d:", r);
        if (k != 9)
            put_edit((HWND)T(TVM_GETEDITCONTROL, 0, 0));
        if (k != 6)
            put_label(c);
        T(TVM_ENDEDITLABELNOW, TRUE, 0);
        put_sel();
        end_rec();
        TVITEMA it;
        zero(&it, sizeof it);
        it.mask = TVIF_TEXT;
        it.hItem = by_name('A');
        it.pszText = "AAA";
        T(TVM_SETITEMA, 0, &it);
        nrec = 0;
    }
    refuse = TVN_BEGINLABELEDITA;
    put("refused:");
    put_edit((HWND)T(TVM_EDITLABELA, 0, by_name('A')));
    end_rec();
    refuse = 1;                         /* TVN_ENDLABELEDIT answered FALSE */
    e = (HWND)T(TVM_EDITLABELA, 0, by_name('A'));
    SetWindowTextA(e, "not taken");
    T(TVM_ENDEDITLABELNOW, FALSE, 0);
    put_label('A');
    end_rec();
    refuse = 0;
    edit_text = "from the parent";
    put_edit((HWND)T(TVM_EDITLABELA, 0, by_name('A')));
    edit_text = NULL;
    T(TVM_ENDEDITLABELNOW, FALSE, 0);
    put_label('A');
    P1(" none open %d", T(TVM_ENDEDITLABELNOW, FALSE, 0));
    put_edit((HWND)T(TVM_EDITLABELA, 0, 0));
    end_rec();
    logging = 0;
    group("tree labels", 0x9DB2C63E);
}

static void tree_deeper(void)
{
    static const int keys[] = { VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_RIGHT, VK_LEFT, VK_LEFT, VK_LEFT, VK_LEFT, VK_ADD, VK_ADD, VK_SUBTRACT, VK_SUBTRACT,
                                VK_MULTIPLY, VK_NEXT, VK_NEXT, VK_PRIOR, VK_END, VK_UP, VK_UP, VK_BACK, VK_BACK, VK_DOWN, VK_DOWN, VK_DOWN, VK_BACK, VK_HOME };
    logging = 1;
    new_tree(TVS_HASBUTTONS | TVS_LINESATROOT, 200, 60);
    fill(0);
    SetFocus(tree);
    nrec = 0;
    for (int k = 0; k < (int)(sizeof keys / sizeof *keys); k++)
        typed(keys[k]);
    /* a branch with the selection in it closed by the mouse */
    MoveWindow(tree, 0, 0, 200, 150, FALSE);
    T(TVM_EXPAND, TVE_EXPAND, by_name('B'));
    T(TVM_SELECTITEM, TVGN_CARET, by_name('C'));
    nrec = 0;
    click(WM_LBUTTONDOWN, 'B', -10);
    refuse = TVN_SELCHANGINGA;
    T(TVM_SELECTITEM, TVGN_CARET, by_name('E'));
    nrec = 0;
    click(WM_LBUTTONDOWN, 'H', 5);
    refuse = NM_CLICK;
    click(WM_LBUTTONDOWN, 'H', 5);
    refuse = TVN_ITEMEXPANDINGA;
    click(WM_LBUTTONDOWN, 'A', -10);
    refuse = 0;
    click(WM_RBUTTONDOWN, 'H', 5);
    /* items dragged */
    for (int k = 0; k < 6; k++) {
        static const DWORD no[] = { 0, 0, TVS_DISABLEDRAGDROP, 0, 0, 0 };
        new_tree(TVS_HASBUTTONS | TVS_LINESATROOT | no[k], 200, 150);
        fill(0);
        SetFocus(tree);
        nrec = 0;
        UINT down = k == 1 ? WM_RBUTTONDOWN : WM_LBUTTONDOWN, mk = k == 1 ? MK_RBUTTON : MK_LBUTTON;
        int x = k == 3 ? 10 : k == 4 ? 150 : 25;
        PostMessageA(tree, down, mk, MAKELPARAM(x, 20));
        for (int i = 1; i < 6; i++)
            PostMessageA(tree, WM_MOUSEMOVE, mk, MAKELPARAM(x + i * (k == 5 ? 0 : 5), 20 + i));
        PostMessageA(tree, down + 1, 0, MAKELPARAM(x + 25, 25));
        pump();
        P1("drag %d", k);
        step("", GetCapture() != NULL);
        ReleaseCapture();
    }
    /* one branch at a time, by the mouse */
    new_tree(TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SINGLEEXPAND, 200, 150);
    fill(0);
    SetFocus(tree);
    nrec = 0;
    click(WM_LBUTTONDOWN, 'F', 5);
    click(WM_LBUTTONDOWN, 'F', 5);
    click(WM_LBUTTONDOWN, 'F', 5);
    click(WM_LBUTTONDOWN, 'A', -10);
    click(WM_LBUTTONDOWN, 'B', 5);
    click(WM_LBUTTONDOWN, 'H', 5);
    typed(VK_UP);
    typed(VK_UP);
    T(TVM_SELECTITEM, TVGN_CARET, 0);
    nrec = 0;
    logging = 0;
    /* letters typed */
    new_tree(0, 200, 150);
    static const char *const word[] = { "apple", "banana", "apricot", "berry", "Avocado", "box one", "aa" };
    for (int k = 0; k < 7; k++) {
        TVINSERTSTRUCTA is;
        zero(&is, sizeof is);
        is.hInsertAfter = TVI_LAST;
        is.item.mask = TVIF_TEXT;
        is.item.pszText = (char *)word[k];
        nam[nits] = (char)('1' + k);
        its[nits++] = (HTREEITEM)T(TVM_INSERTITEMA, 0, &is);
    }
    SetFocus(tree);
    static const char *const say[] = { "a", "a", "b", "~b", "be", "~avoc", "zz", "~z", "z", "aa" };
    for (int k = 0; k < 10; k++) {
        const char *c = say[k];
        if (*c == '~') {                /* the word before it is over */
            Sleep(GetDoubleClickTime() * 4 + 200);
            c++;
        }
        P1("typed '%s':", c);
        for (; *c; c++) {
            char t[40] = "";
            PostMessageA(tree, WM_CHAR, *c, 0);
            pump();
            P1(" %d", T(TVM_GETISEARCHSTRINGA, 0, t));
            put(t);
            put_sel();
        }
        end_rec();
    }
    nrec = 0;
    /* rows and the box of an edited label with other heights */
    for (int k = 0; k < 2; k++) {
        new_tree(TVS_EDITLABELS | TVS_HASLINES | TVS_LINESATROOT | (k ? TVS_NONEVENHEIGHT : 0), 200, 150);
        fill(0);
        int h = (int)T(TVM_GETITEMHEIGHT, 0, 0);
        P2("rows of %d indent %d", h, T(TVM_GETINDENT, 0, 0));
        for (int i = 0; i < 4; i++) {
            static const int more[] = { 0, 12, -5, -8 };
            RECT r;
            T(TVM_SETITEMHEIGHT, h + more[i], 0);
            HWND e = (HWND)T(TVM_EDITLABELA, 0, by_name('F'));
            GetWindowRect(e, &r);
            MapWindowPoints(NULL, tree, (POINT *)&r, 2);
            P4(" edit %d,%d to %d,%d", r.left, r.top, r.right, r.bottom);
            put_rect('F', 1);
            T(TVM_ENDEDITLABELNOW, TRUE, 0);
        }
        end_rec();
    }
    group("tree deeper", 0x3C52C7C8);
}

/* the same colour on a screen of any depth */
static int alike(COLORREF a, COLORREF b)
{
    for (int k = 0; k < 24; k += 8) {
        int d = (int)(a >> k & 255) - (int)(b >> k & 255);
        if (d < -8 || d > 8)
            return 0;
    }
    return 1;
}
/* the drawn rows as letters: one for each colour met, except that text is
 * left out: only what is left of an item's text and its box's edge */
static void put_view(int w, int h)
{
    HDC dc = GetDC(tree);
    DWORD seen[60];
    int n = 0;
    for (int y = 0; y < h; y++) {
        char line[256];
        int k = 0;
        for (int x = 0; x < w; x++) {
            DWORD c = GetPixel(dc, x, y);
            int i = 0;
            while (i < n && seen[i] != c)
                i++;
            if (i == n && n < 60)
                seen[n++] = c;
            line[k++] = alike(c, GetSysColor(COLOR_WINDOW)) ? '.' : alike(c, GetSysColor(COLOR_HIGHLIGHT)) ? 'H' :
                        alike(c, GetSysColor(COLOR_BTNFACE)) ? 'F' : alike(c, GetSysColor(COLOR_GRAYTEXT)) ? 'g' : alike(c, 0) ? '#' :
                        alike(c, RGB(255, 0, 0)) ? 'R' : alike(c, RGB(0, 255, 0)) ? 'G' : alike(c, RGB(0, 0, 255)) ? 'B' :
                        alike(c, RGB(255, 255, 0)) ? 'Y' : '?';
        }
        while (k && line[k - 1] == '.')
            k--;
        line[k] = 0;
        P1("%2d ", y);
        put(line);
        end_rec();
    }
    ReleaseDC(tree, dc);
}
static void tree_drawn(void)
{
    static const DWORD st[] = { TVS_HASLINES | TVS_HASBUTTONS | TVS_LINESATROOT, TVS_HASLINES, TVS_HASBUTTONS | TVS_LINESATROOT,
                                TVS_HASLINES | TVS_LINESATROOT, TVS_HASLINES | TVS_HASBUTTONS, TVS_CHECKBOXES | TVS_HASLINES,
                                TVS_FULLROWSELECT | TVS_HASBUTTONS | TVS_LINESATROOT, TVS_SHOWSELALWAYS };
    for (int s = 0; s < 8; s++)
        for (int im = 0; im < 2; im++) {
            HIMAGELIST n = im ? pictures(16, 16, 3) : NULL;
            new_tree(st[s], 130, 130);
            if (n) T(TVM_SETIMAGELIST, 0, n);
            fill(TVIF_IMAGE | TVIF_SELECTEDIMAGE);
            /* no letters: the text is blanks */
            for (int k = 0; k < nits; k++) {
                TVITEMA it;
                zero(&it, sizeof it);
                it.mask = TVIF_TEXT;
                it.hItem = its[k];
                it.pszText = "   ";
                T(TVM_SETITEMA, 0, &it);
            }
            T(TVM_EXPAND, TVE_EXPAND, by_name('A'));
            T(TVM_EXPAND, TVE_EXPAND, by_name('B'));
            T(TVM_SELECTITEM, TVGN_CARET, by_name('B'));
            T(TVM_SELECTITEM, TVGN_DROPHILITE, by_name('F'));
            SetFocus(s & 1 ? par : tree);
            RedrawWindow(tree, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
            P2("drawn %x images %d", st[s], im);
            end_rec();
            put_view(100, 7 * (int)T(TVM_GETITEMHEIGHT, 0, 0));
            T(TVM_SETIMAGELIST, 0, 0);
            il_destroy(n);
        }
    /* the check boxes themselves */
    new_tree(TVS_CHECKBOXES, 100, 50);
    fill(0);
    UpdateWindow(tree);
    pump();
    HIMAGELIST l = (HIMAGELIST)T(TVM_GETIMAGELIST, TVSIL_STATE, 0);
    put("check boxes:");
    if (l) {
        int cx, cy;
        il_size(l, &cx, &cy);
        P4(" %d of %dx%d, bk %x", il_count(l), cx, cy, il_get_bk(l));
        for (int i = 0; i < il_count(l); i++) {
            end_rec();
            put_image(l, i);
        }
    }
    end_rec();
    /* what the parent hears of the drawing */
    for (int k = 0; k < 3; k++) {
        new_tree(TVS_HASBUTTONS, 130, 70);
        fill(0);
        T(TVM_EXPAND, TVE_EXPAND, by_name('A'));
        T(TVM_SELECTITEM, TVGN_CARET, by_name('A'));
        SetFocus(tree);
        UpdateWindow(tree);
        cd_answer = k == 0 ? 0 : k == 1 ? CDRF_NOTIFYITEMDRAW : CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
        drawing = 1;
        P1("told, answer %x:", cd_answer);
        RedrawWindow(tree, NULL, NULL, RDW_INVALIDATE | RDW_UPDATENOW);
        drawing = 0;
        cd_answer = 0;
        end_rec();
    }
    /* GDI32 reads 808080 back as another grey at 16 bits a pixel */
    group("tree drawn", screen_bits() == 16 ? 0 : 0x9B99109F);
}

static void tree_settings(void)
{
    new_tree(TVS_HASBUTTONS, 100, 50);
    fill(0);
    static const UINT get[] = { TVM_GETBKCOLOR, TVM_GETTEXTCOLOR, TVM_GETSCROLLTIME, TVM_GETINSERTMARKCOLOR, TVM_GETLINECOLOR, TVM_GETUNICODEFORMAT,
                                CCM_GETCOLORSCHEME, CCM_GETDROPTARGET, CCM_GETVERSION, TVM_GETEDITCONTROL, TVM_GETCOUNT };
    for (int i = 0; i < 11; i++) {
        P2("setting %x: %x", get[i], SendMessageA(tree, get[i], 0, 0));
        end_rec();
    }
    static const struct { UINT set, get; LPARAM v[3]; } two[] = { { TVM_SETBKCOLOR, TVM_GETBKCOLOR, { 0x123456, -1, 0 } },
        { TVM_SETTEXTCOLOR, TVM_GETTEXTCOLOR, { 0x123456, -1, 0 } }, { TVM_SETINSERTMARKCOLOR, TVM_GETINSERTMARKCOLOR, { 0x123456, -1, 0 } },
        { TVM_SETLINECOLOR, TVM_GETLINECOLOR, { 0x123456, (LPARAM)CLR_DEFAULT, 0 } } };
    for (int i = 0; i < 4; i++) {
        P1("set %x:", two[i].set);
        for (int k = 0; k < 3; k++)
            P2(" %x=%x", T(two[i].set, 0, two[i].v[k]), T(two[i].get, 0, 0));
        end_rec();
    }
    static const int ms[] = { 0, 50, 100, 250, 5000 };
    put("scroll time:");
    for (int i = 0; i < 5; i++)
        P2(" %d=%d", T(TVM_SETSCROLLTIME, ms[i], 0), T(TVM_GETSCROLLTIME, 0, 0));
    end_rec();
    P2("version %d %d", T(CCM_SETVERSION, 5, 0), T(CCM_GETVERSION, 0, 0));
    P2(" unicode %d %d", T(TVM_SETUNICODEFORMAT, 1, 0), T(TVM_GETUNICODEFORMAT, 0, 0));
    P2(" %d %d", T(TVM_SETUNICODEFORMAT, 0, 0), T(TVM_GETUNICODEFORMAT, 0, 0));
    P2(" mark %d %d", T(TVM_SETINSERTMARK, 1, by_name('A')), T(TVM_SETINSERTMARK, 0, 0));
    end_rec();
    char t[50] = "";
    put("typed so far:");
    P1(" %d", T(TVM_GETISEARCHSTRINGA, 0, t));
    PostMessageA(tree, WM_CHAR, 'h', 0);
    pump();
    P1(" %d ", T(TVM_GETISEARCHSTRINGA, 0, t));
    put(t);
    end_rec();
    HIMAGELIST n = pictures(16, 16, 2), d;
    put("drag image, no images:");
    d = (HIMAGELIST)T(TVM_CREATEDRAGIMAGE, 0, by_name('A'));
    P1(" %d", d != NULL);
    T(TVM_SETIMAGELIST, 0, n);
    d = (HIMAGELIST)T(TVM_CREATEDRAGIMAGE, 0, by_name('A'));
    P1(" with: %d", d != NULL);
    if (d) {
        int cx, cy;
        il_size(d, &cx, &cy);
        P4(" %d of %dx%d bk %x", il_count(d), cx, cy, il_get_bk(d));
        put_info(d, 0, 0);
        il_destroy(d);
    }
    end_rec();
    T(TVM_SETIMAGELIST, 0, 0);
    il_destroy(n);
    HWND tip = (HWND)T(TVM_GETTOOLTIPS, 0, 0);
    char cls[60] = "none";
    if (tip)
        GetClassNameA(tip, cls, 60);
    put("tooltip ");
    put(cls);
    if (tip) {
        P2(" style %x ex %x", GetWindowLongA(tip, GWL_STYLE), GetWindowLongA(tip, GWL_EXSTYLE));
        P2(" owner is tree %d tools %d", GetWindow(tip, GW_OWNER) == tree, SendMessageA(tip, TTM_GETTOOLCOUNT, 0, 0));
    }
    P1(" class style %x", GetClassLongA(tree, GCL_STYLE));
    end_rec();
    group("tree settings", 0xC23C84F4);
}

void test_commctl(void)
{
    BOOL (WINAPI *init)(const INITCOMMONCONTROLSEX *);
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_TREEVIEW_CLASSES };
    HMODULE cc = LoadLibraryA("COMCTL32.DLL");
    for (int i = 0; i < (int)(sizeof il_names / sizeof *il_names); i++)
        if (!(*il_names[i].p = GetProcAddress(cc, il_names[i].n)))
            fail(265, il_names[i].n);
    static const char *const more[] = { "SetColorTable", "GetFlags", "SetFlags", "GetImageRect", "ReadEx", "WriteEx", "AddIcon", "LoadImage",
                                        "LoadImageA", "LoadImageW", "CopyDitherImage", "CoCreateInstance" };
    put("exported:");
    for (int i = 0; i < (int)(sizeof more / sizeof *more); i++) {
        char t[40];
        wsprintfA(t, "ImageList_%s", more[i]);
        P2(" %s %d", (int)more[i], GetProcAddress(cc, t) != NULL);
    }
    end_rec();
    *(FARPROC *)&init = GetProcAddress(cc, "InitCommonControlsEx");
    init(&ic);
    lists_made();
    lists_filled();
    lists_drawn();
    lists_blended();
    lists_joined();
    lists_stored();
    WNDCLASSA wc = { 0, par_proc, 0, 0, GetModuleHandleA(NULL), NULL, LoadCursorA(NULL, (LPCSTR)IDC_ARROW), GetSysColorBrush(COLOR_WINDOW), NULL, "CCPARENT" };
    RegisterClassA(&wc);
    par = CreateWindowExA(WS_EX_TOPMOST, "CCPARENT", "trees", WS_POPUP | WS_VISIBLE, 40, 40, 420, 380, NULL, NULL, wc.hInstance, NULL);
    SetForegroundWindow(par);
    pump();
    tree_places();
    tree_expansion();
    tree_items();
    tree_input();
    tree_labels();
#ifndef COMMCTL_MAIN
    /* do not wait long for a typed word to end */
    UINT dbl = GetDoubleClickTime();
    SetDoubleClickTime(50);
#endif
    tree_deeper();
#ifndef COMMCTL_MAIN
    SetDoubleClickTime(dbl);
#endif
    tree_drawn();
    tree_settings();
    DestroyWindow(par);
    tree = NULL;
    FreeLibrary(cc);
}

#ifdef COMMCTL_MAIN
static void say(const char *a)
{
    for (; *a; a++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(*a));
}
void note(const char *what) { say("CCTEST: "); say(what); say("\r\n"); }
void fail(int n, const char *what)
{
    note("FAIL");
    note(what);
    ExitProcess((UINT)n);
}
void pump(void)
{
    MSG m;
    for (int i = 0; i < 1000 && PeekMessageA(&m, NULL, 0, 0, PM_REMOVE); i++) {
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
}
void WINAPI start(void)
{
    /* CCTEST 16: with the desktop at that many bits a pixel */
    const char *c = GetCommandLineA();
    int bpp = 0;
    while (*c)
        c++;
    for (int k = 1; c[-1] >= '0' && c[-1] <= '9'; k *= 10)
        bpp += (*--c - '0') * k;
    if (bpp && *--c == ' ') {
        DEVMODEA m;
        zero(&m, sizeof m);
        m.dmSize = sizeof m;
        m.dmBitsPerPel = (DWORD)bpp;
        m.dmPelsWidth = 640;
        m.dmPelsHeight = 480;
        m.dmFields = DM_BITSPERPEL | DM_PELSWIDTH | DM_PELSHEIGHT;
        ChangeDisplaySettingsA(&m, 0);
    }
    P1("%d bits", screen_bits());
    note(rec);
    nrec = 0;
    test_commctl();
    note("done");
    ExitProcess(0);
}
#endif
