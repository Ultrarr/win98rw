/* USER32.DLL for win98rw: resources: strings, bitmaps and icons.
 * Icons are a colour bitmap and an AND mask, both in the screen format, drawn
 * with SRCAND then SRCINVERT. The system icons (IDI_*) are drawn with GDI.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "../lib/ahead.h"

/* ----------------------------------------------------------------- strings */

static const WCHAR *find_string(HINSTANCE h, UINT id, int *len)
{
    HRSRC r = FindResourceA(h, MAKEINTRESOURCEA((id >> 4) + 1), (LPCSTR)RT_STRING);
    const WCHAR *p = r ? LoadResource(h, r) : NULL;
    if (!p)
        return NULL;
    for (UINT i = 0; i < (id & 15); i++)
        p += *p + 1;
    *len = *p;
    return *p ? p + 1 : NULL;
}

EXPORT int WINAPI LoadStringA(HINSTANCE h, UINT id, LPSTR buf, int n)
{
    int len = 0;
    const WCHAR *s = find_string(h, id, &len);
    if (!buf || n <= 0)
        return 0;
    if (!s) {
        buf[0] = 0;
        return 0;
    }
    if (len > n - 1)
        len = n - 1;
    int k = len ? WideCharToMultiByte(CP_ACP, 0, s, len, buf, n - 1, NULL, NULL) : 0;
    buf[k] = 0;
    return k;
}

EXPORT int WINAPI LoadStringW(HINSTANCE h, UINT id, LPWSTR buf, int n)
{
    int len = 0;
    const WCHAR *s = find_string(h, id, &len);
    if (!buf)
        return 0;
    if (!n) {                           /* a read-only pointer to the string */
        *(const WCHAR **)buf = s;
        return s ? len : 0;
    }
    if (!s)
        len = 0;
    if (len > n - 1)
        len = n - 1;
    memcpy(buf, s, (unsigned)len * 2);
    buf[len] = 0;
    return len;
}

/* ----------------------------------------------------------------- bitmaps */

/* the entries of a DIB's colour table; -1 when it cannot have that many */
static int dib_colors(const BITMAPINFOHEADER *bh)
{
    if (bh->biBitCount <= 8) {
        DWORD max = 1u << bh->biBitCount;
        return !bh->biClrUsed ? (int)max : bh->biClrUsed <= 256 ? (int)bh->biClrUsed : -1;
    }
    return bh->biCompression == BI_BITFIELDS ? 3 : 0;
}

/* the bytes of a row, 0 when the size makes no sense */
static DWORD dib_row(int w, int h, int bpp)
{
    if (w <= 0 || h <= 0 || w > 0xFFFF || h > 0xFFFF)
        return 0;
    DWORD row = (((DWORD)w * (DWORD)bpp + 31) / 32) * 4;
    return row <= 0x7FFFFFFF / (DWORD)h ? row : 0;
}

/* need bytes at p, of which only have are there: p itself, or a copy in
 * *tmp with zeros for the rest. NULL when there is nothing at all. */
static const BYTE *padded(const BYTE *p, DWORD have, DWORD need, BYTE **tmp)
{
    *tmp = NULL;
    if (need <= have)
        return p;
    if (!have || !(*tmp = mem_alloc(need)))
        return NULL;
    memcpy(*tmp, p, have);
    return *tmp;
}

/* ---------------------------------------------------------------- pictures */

/* What a copy is made as (measured on Windows 98 SE, docs/testing/win32.md
 * "Icons and pictures"): AS_MONO: 1 bit; AS_IS: 1 bit stays 1 bit, the
 * screen's depth gives a device bitmap, any other depth a DIB section of
 * the same depth; AS_DIB: a DIB section, with 24 bits for all above 8. */
enum { AS_MONO, AS_IS, AS_DIB };

struct dib { BITMAPINFOHEADER h; RGBQUAD c[256]; };

/* rows y to y + h of b as a bottom-up DIB of bpp bits (mem_free) */
static BYTE *dib_of(HBITMAP b, const BITMAP *bm, int y, int h, int bpp, struct dib *bi)
{
    memset(bi, 0, sizeof *bi);
    bi->h.biSize = sizeof bi->h;
    bi->h.biWidth = bm->bmWidth;
    bi->h.biHeight = bm->bmHeight;
    bi->h.biPlanes = 1;
    bi->h.biBitCount = (WORD)bpp;
    DWORD row = dib_row(bm->bmWidth, h, bpp);
    BYTE *p = row ? mem_alloc(row * (DWORD)h) : NULL;
    if (!p)
        return NULL;
    HDC dc = GetDC(NULL);
    int n = GetDIBits(dc, b, (UINT)(bm->bmHeight - y - h), (UINT)h, p, (BITMAPINFO *)bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    if (n)
        return p;
    mem_free(p);
    return NULL;
}

/* rows y to y + h of b in 1 bit: a 1-bit picture's own bits, whatever its
 * colours; of a deeper one white is what is bright, green counting twice */
static HBITMAP mono_of(HBITMAP b, const BITMAP *bm, int y, int h)
{
    int one = bm->bmBitsPixel * bm->bmPlanes == 1, w = bm->bmWidth, out = ((w + 15) / 16) * 2;
    struct dib bi;
    BYTE *p = dib_of(b, bm, y, h, one ? 1 : 24, &bi), *q = p ? mem_alloc((DWORD)(out * h)) : NULL;
    HBITMAP r = NULL;
    if (q) {
        int row = (int)dib_row(w, h, one ? 1 : 24);
        for (int i = 0; i < h; i++) {
            const BYTE *s = p + (h - 1 - i) * row;
            BYTE *d = q + i * out;
            if (one)
                memcpy(d, s, (unsigned)(w + 7) / 8);
            else
                for (int x = 0; x < w; x++, s += 3)
                    if (s[0] + 2 * s[1] + s[2] >= 512)
                        d[x / 8] |= (BYTE)(0x80 >> (x & 7));
        }
        r = CreateBitmap(w, h, 1, 1, q);
    }
    mem_free(p);
    mem_free(q);
    return r;
}

/* rows y to y + sh of src at the size of b, as Windows sizes pictures of
 * 24 or 32 bits: half the size is the mean of 2 by 2 pixels, else each
 * pixel is between its neighbours, the edges staying the edges. To less
 * than half Windows only picks pixels; here it is halved first. */
static void smooth(HBITMAP b, int w, int h, HBITMAP src, const BITMAP *bm, int y, int sh)
{
    struct dib bi;
    int sw = bm->bmWidth, row = (int)dib_row(sw, sh, 24), out = (int)dib_row(w, h, 24);
    BYTE *p = dib_of(src, bm, y, sh, 24, &bi), *q = p && out ? mem_alloc((DWORD)(out * h)) : NULL;
    for (; q && sw >= 2 * w && sh >= 2 * h; sw /= 2, sh /= 2)
        for (int i = 0; i < sh / 2; i++) {
            const BYTE *a = p + 2 * i * row;
            BYTE *d = p + i * row;
            for (int x = 0; x < sw / 2; x++, a += 3)
                for (int c = 0; c < 3; c++, a++)
                    *d++ = (BYTE)((a[0] + a[3] + a[row] + a[row + 3]) >> 2);
        }
    for (int i = 0; q && i < h; i++) {
        int at = h > 1 ? i * (sh - 1) % (h - 1) * 256 / (h - 1) : 0;
        const BYTE *a = p + (h > 1 ? i * (sh - 1) / (h - 1) : 0) * row, *n = at ? a + row : a;
        BYTE *d = q + i * out;
        for (int x = 0; x < w; x++, d += 3) {
            int k = w > 1 ? x * (sw - 1) / (w - 1) : 0, f = w > 1 ? x * (sw - 1) % (w - 1) * 256 / (w - 1) : 0;
            const BYTE *l = a + 3 * k, *m = n + 3 * k;
            int next = f ? 3 : 0;
            for (int c = 0; c < 3; c++) {
                int u = (l[c] * (256 - f) + l[c + next] * f) >> 8, v = (m[c] * (256 - f) + m[c + next] * f) >> 8;
                d[c] = (BYTE)((u * (256 - at) + v * at) >> 8);
            }
        }
    }
    if (q) {
        bi.h.biWidth = w;
        bi.h.biHeight = h;
        bi.h.biSizeImage = 0;
        HDC dc = GetDC(NULL);
        SetDIBits(dc, b, 0, (UINT)h, q, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
        ReleaseDC(NULL, dc);
    }
    mem_free(p);
    mem_free(q);
}

/* s, its rows from sy on, sw by sh, onto w by h of the bitmap d from dy on */
static void onto(HBITMAP d, int dy, int w, int h, HBITMAP s, int sy, int sw, int sh, int mode)
{
    HDC sd = CreateCompatibleDC(NULL), dd = CreateCompatibleDC(NULL);
    HGDIOBJ os = SelectObject(sd, s), od = SelectObject(dd, d);
    SetStretchBltMode(dd, mode);
    StretchBlt(dd, 0, dy, w, h, sd, 0, sy, sw, sh, SRCCOPY);    /* or BitBlt, at the same size */
    SelectObject(sd, os);
    SelectObject(dd, od);
    DeleteDC(sd);
    DeleteDC(dd);
}

/* a new bitmap: rows y to y + sh of src at the size w by h */
static HBITMAP picture(HBITMAP src, int y, int sh, int w, int h, int as)
{
    BITMAP bm;
    if (!src || !GetObjectA(src, sizeof bm, &bm) || w <= 0 || h <= 0 || sh <= 0)
        return NULL;
    int bpp = bm.bmBitsPixel * bm.bmPlanes, same = w == bm.bmWidth && h == sh;
    if (as == AS_IS && bpp == 1)
        as = AS_MONO;
    if (as == AS_MONO && same)
        return mono_of(src, &bm, y, sh);
    if (as == AS_MONO) {
        /* 1 bit: its bits, then the size, where black wins; else the size first */
        HBITMAP t = bpp == 1 ? mono_of(src, &bm, y, sh) : picture(src, y, sh, w, h, AS_DIB), b = NULL;
        if (!t)
            return NULL;
        if (bpp != 1 && GetObjectA(t, sizeof bm, &bm))
            b = mono_of(t, &bm, 0, h);
        else if (bpp == 1 && (b = CreateBitmap(w, h, 1, 1, NULL)) != NULL)
            onto(b, 0, w, h, t, 0, bm.bmWidth, sh, BLACKONWHITE);
        DeleteObject(t);
        return b;
    }
    HDC dc = GetDC(NULL);
    HBITMAP b;
    if (as == AS_IS && bpp == GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES))
        b = CreateCompatibleBitmap(dc, w, h);
    else {
        struct dib bi;
        void *to;
        if (bpp <= 8) {                 /* its colours, by one of its rows */
            BYTE *p = dib_of(src, &bm, 0, 1, bpp, &bi);
            mem_free(p);
        } else
            memset(&bi, 0, sizeof bi);
        bi.h.biSize = sizeof bi.h;
        bi.h.biWidth = w;
        bi.h.biHeight = h;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = (WORD)(bpp <= 8 ? bpp : as == AS_DIB || bpp == 24 ? 24 : bpp);
        bi.h.biCompression = BI_RGB;
        bi.h.biSizeImage = 0;
        b = CreateDIBSection(dc, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &to, NULL, 0);
    }
    ReleaseDC(NULL, dc);
    if (b && !same && bpp >= 24)
        smooth(b, w, h, src, &bm, y, sh);
    else if (b)
        onto(b, 0, w, h, src, y, bm.bmWidth, sh, bpp == 1 ? BLACKONWHITE : COLORONCOLOR);
    return b;
}

/* LoadImage: the bitmap just made as f and the size asked for want it */
static HBITMAP sized(HBITMAP b, UINT f, int cx, int cy)
{
    BITMAP bm;
    if (!b || !GetObjectA(b, sizeof bm, &bm))
        return b;
    int w = cx > 0 ? cx : bm.bmWidth, h = cy > 0 ? cy : bm.bmHeight, dib = (f & LR_CREATEDIBSECTION) != 0;
    int mono = (f & LR_MONOCHROME) && !dib;
    if (w == bm.bmWidth && h == bm.bmHeight && !mono)
        return b;
    HBITMAP r = picture(b, 0, bm.bmHeight, w, h, mono ? AS_MONO : dib && bm.bmBitsPixel != 32 ? AS_DIB : AS_IS);
    DeleteObject(b);
    return r;
}

/* LoadImage's LR_LOADTRANSPARENT (the first pixel's colour becomes the
 * window's) and LR_LOADMAP3DCOLORS (three greys, the 3D colours) */
static void map_colors(RGBQUAD *c, int bpp, BYTE first, UINT f)
{
    static const struct { BYTE grey, to; } map[3] = { { 128, COLOR_3DSHADOW }, { 192, COLOR_3DFACE }, { 223, COLOR_3DLIGHT } };
    int n = 1 << bpp;
    for (int i = 0; i < n && (f & LR_LOADMAP3DCOLORS); i++)
        for (int k = 0; k < 3; k++)
            if (c[i].rgbRed == map[k].grey && c[i].rgbGreen == map[k].grey && c[i].rgbBlue == map[k].grey) {
                COLORREF to = syscolor(map[k].to);
                c[i] = (RGBQUAD){ GetBValue(to), GetGValue(to), GetRValue(to), 0 };
                break;
            }
    if (f & LR_LOADTRANSPARENT) {
        COLORREF to = syscolor((f & LR_LOADMAP3DCOLORS) ? COLOR_3DFACE : COLOR_WINDOW);
        c[first >> (8 - bpp)] = (RGBQUAD){ GetBValue(to), GetGValue(to), GetRValue(to), 0 };
    }
}

/* a packed DIB (header, colours, bits) of size bytes to a bitmap. The
 * header is a BITMAPINFOHEADER, one of the longer ones, which start like
 * it, or OS/2's BITMAPCOREHEADER with 3-byte colours; it is not trusted:
 * the DIB may come from any file. bits_at: where the bits are (0: after the
 * colours). f and cx, cy are LoadImage's. */
static HBITMAP packed_dib(const void *dib, DWORD size, DWORD bits_at, UINT f, int cx, int cy)
{
    int dibsection = (f & LR_CREATEDIBSECTION) != 0;
    const BYTE *p = dib;
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    if (size < sizeof(BITMAPCOREHEADER))
        return NULL;
    memset(&bi, 0, sizeof bi);
    DWORD hs = *(const DWORD *)p, at = hs;
    if (hs == sizeof(BITMAPCOREHEADER)) {
        const BITMAPCOREHEADER *c = dib;
        bi.h.biWidth = c->bcWidth;
        bi.h.biHeight = c->bcHeight;
        bi.h.biPlanes = 1;
        bi.h.biBitCount = c->bcBitCount;
        int n = c->bcBitCount <= 8 ? 1 << c->bcBitCount : 0;
        if ((size - at) / 3 < (DWORD)n)
            return NULL;
        for (int i = 0; i < n; i++, at += 3) {
            bi.c[i].rgbBlue = p[at];
            bi.c[i].rgbGreen = p[at + 1];
            bi.c[i].rgbRed = p[at + 2];
        }
    } else if ((hs == 40 || hs == 52 || hs == 56 || hs == 64 || hs == 108 || hs == 124) && hs <= size) {
        memcpy(&bi.h, p, sizeof bi.h);
        int n = dib_colors(&bi.h);
        /* the longer headers have the three masks inside */
        if (bi.h.biBitCount > 8 && n && hs >= sizeof bi.h + 12)
            memcpy(bi.c, p + sizeof bi.h, 12);
        else {
            if (n < 0 || (size - at) / 4 < (DWORD)n)
                return NULL;
            memcpy(bi.c, p + at, (unsigned)n * 4);
            at += (DWORD)n * 4;
        }
    } else
        return NULL;
    bi.h.biSize = sizeof bi.h;
    int h = bi.h.biHeight < 0 ? -bi.h.biHeight : bi.h.biHeight;
    DWORD row = dib_row(bi.h.biWidth, h, bi.h.biBitCount);
    if (!row)
        return NULL;
    if (bits_at > at && bits_at < size)
        at = bits_at;
    int rle = bi.h.biCompression == BI_RLE8 || bi.h.biCompression == BI_RLE4;
    if (rle && (!bi.h.biSizeImage || bi.h.biSizeImage > size - at))
        bi.h.biSizeImage = size - at;   /* where the decoder stops */
    BYTE *tmp;
    const BYTE *bits = padded(p + at, size - at, rle ? bi.h.biSizeImage : row * (DWORD)h, &tmp);
    if (!bits)
        return NULL;
    if (bi.h.biBitCount <= 8 && !rle)
        map_colors(bi.c, bi.h.biBitCount, bits[0], f);
    HDC dc = GetDC(NULL);
    HBITMAP b;
    if (dibsection) {
        /* of an RLE one an uncompressed section, filled by GDI32's decoder */
        DWORD comp = bi.h.biCompression;
        void *to = NULL;
        if (rle)
            bi.h.biCompression = BI_RGB;
        b = CreateDIBSection(dc, (const BITMAPINFO *)&bi, DIB_RGB_COLORS, &to, NULL, 0);
        bi.h.biCompression = comp;
        if (b && rle)
            SetDIBits(dc, b, 0, (UINT)h, bits, (const BITMAPINFO *)&bi, DIB_RGB_COLORS);
        else if (b && to)
            memcpy(to, bits, row * (DWORD)h);
    } else
        b = CreateDIBitmap(dc, &bi.h, CBM_INIT, bits, (const BITMAPINFO *)&bi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    mem_free(tmp);
    return sized(b, f, cx, cy);
}

static HBITMAP res_bitmap(HINSTANCE h, HRSRC r, UINT f, int cx, int cy)
{
    const void *p = r ? LoadResource(h, r) : NULL;
    return p ? packed_dib(p, SizeofResource(h, r), 0, f, cx, cy) : NULL;
}

/* no module: OBM_* system bitmaps, none yet */
EXPORT HBITMAP WINAPI LoadBitmapA(HINSTANCE h, LPCSTR name)
{
    return res_bitmap(h, h ? FindResourceA(h, name, (LPCSTR)RT_BITMAP) : NULL, 0, 0, 0);
}

EXPORT HBITMAP WINAPI LoadBitmapW(HINSTANCE h, LPCWSTR name)
{
    return res_bitmap(h, h ? FindResourceW(h, name, (LPCWSTR)RT_BITMAP) : NULL, 0, 0, 0);
}

static int name_alone(LPCSTR s)
{
    while (*s && *s != '\\' && *s != '/' && *s != ':')
        s++;
    return !*s;
}

/* a whole file in memory (freed with mem_free). A name alone is looked for
 * like a program: in the Windows directories and on the PATH too. */
static BYTE *read_file(LPCSTR name, DWORD *size)
{
    char found[MAX_PATH];
    DWORD was = GetLastError();
    HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE && name_alone(name) &&
        (DWORD)(SearchPathA(NULL, name, NULL, sizeof found, found, NULL) - 1) < sizeof found - 1) {
        f = CreateFileA(found, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (f != INVALID_HANDLE_VALUE)
            SetLastError(was);
    }
    if (f == INVALID_HANDLE_VALUE)
        return NULL;
    DWORD n = GetFileSize(f, NULL), got = 0;
    BYTE *p = n != INVALID_FILE_SIZE && n ? mem_alloc(n) : NULL;
    if (p && (!ReadFile(f, p, n, &got, NULL) || got != n)) {
        mem_free(p);
        p = NULL;
    }
    CloseHandle(f);
    *size = n;
    return p;
}

/* ------------------------------------------------------------------- icons */

/* inst and id: the resource it was loaded from (0: made some other way).
 * pid: the process whose own module (EXE or private DLL) it came from; it
 * goes when that process ends. 0: a system DLL's or made by a program. */
/* mask: 1 bit, the AND mask; color: the picture. An icon of 1 bit has no
 * color: its mask is twice as high, the XOR mask below the AND one, as in
 * Windows. rw: the width of the resource's picture it was scaled from.
 * cbits: a cursor's 32x32 AND and XOR masks for GDI32
 * (W98RW_GdiCursorShape), made when the pointer first shows it;
 * ani: an animated cursor's steps (the icon itself is its first frame) */
#define ANI_MAX 64
struct ani {
    int steps, frames;
    u8 *bits;                           /* 256 bytes a frame */
    short hx[ANI_MAX], hy[ANI_MAX];     /* each frame's hot spot */
    u8 frame[ANI_MAX];                  /* each step's frame */
    WORD ms[ANI_MAX];                   /* and how long it shows */
};
struct icon { int used, shared, w, h, hx, hy, cursor, rw; HBITMAP color, mask; HINSTANCE inst; u32 id; DWORD pid; u8 *cbits; struct ani *ani; };
#define MAX_ICONS 8192                  /* the handles are below 6A000h */
#define ICON_BASE 0x62000u
#define STOCK_BASE 0x61000u
static struct dyntab icon_tab = DYNTAB_INIT(struct icon, MAX_ICONS);
#define icons ((struct icon *)icon_tab.base)
static HICON handle_of(struct icon *ic) { return (HICON)(ICON_BASE + (u32)(ic - icons) * 4); }

static void ani_free(struct ani *a)
{
    if (a) {
        mem_free(a->bits);
        mem_free(a);
    }
}
/* what an icon holds goes; its place in the table stays taken */
static void icon_free(struct icon *ic)
{
    if (ic->color)
        DeleteObject(ic->color);
    DeleteObject(ic->mask);
    mem_free(ic->cbits);
    ani_free(ic->ani);
}

static HCURSOR ani_load(const BYTE *f, DWORD size);

static struct icon *I(HICON h)
{
    u32 i = ((u32)h - ICON_BASE) / 4;
    return (u32)h >= ICON_BASE && !((u32)h & 3) && i < icon_tab.cap && icons[i].used ? &icons[i] : NULL;
}
static int stock_id(HICON h) { return (u32)h >= STOCK_BASE && (u32)h < ICON_BASE ? 0x7000 + ((u32)h & 0xFFF) : 0; }

/* color: NULL for an icon of 1 bit, whose mask then has both halves */
static HICON new_icon(HBITMAP color, HBITMAP mask, int w, int h, int cursor, int hx, int hy)
{
    u32 i = 0;
    while (mask && i < icon_tab.cap && icons[i].used)
        i++;
    if (mask && (i < icon_tab.cap || dyntab_grow(&icon_tab, i + 1))) {
        struct icon x = { 1, 0, w, h, hx, hy, cursor, w, color ? gdi_share(color) : NULL, gdi_share(mask), NULL, 0, 0, NULL, NULL };
        icons[i] = x;
        return handle_of(&icons[i]);
    }
    if (color)
        DeleteObject(color);
    if (mask)
        DeleteObject(mask);
    return NULL;
}

/* one mask above the other; both go */
static HBITMAP both_masks(HBITMAP a, HBITMAP x, int w, int h)
{
    HBITMAP b = a && x ? CreateBitmap(w, 2 * h, 1, 1, NULL) : NULL;
    if (b) {
        onto(b, 0, w, h, a, 0, w, h, COLORONCOLOR);
        onto(b, h, w, h, x, 0, w, h, COLORONCOLOR);
    }
    if (a)
        DeleteObject(a);
    if (x)
        DeleteObject(x);
    return b;
}

/* an icon like ic at another size, or in 1 bit */
static HICON icon_like(struct icon *ic, int w, int h, int mono, int cursor, int hx, int hy)
{
    HBITMAP a = picture(ic->mask, 0, ic->h, w, h, AS_MONO), x;
    if (ic->color && !mono) {
        if (!(x = picture(ic->color, 0, ic->h, w, h, AS_IS))) {
            DeleteObject(a);
            return NULL;
        }
        return new_icon(x, a, w, h, cursor, hx, hy);
    }
    x = ic->color ? picture(ic->color, 0, ic->h, w, h, AS_MONO) : picture(ic->mask, ic->h, ic->h, w, h, AS_MONO);
    return new_icon(NULL, both_masks(a, x, w, h), w, h, cursor, hx, hy);
}

EXPORT HICON WINAPI CreateIconFromResourceEx(PBYTE bits, DWORD size, BOOL icon, DWORD ver, int cx, int cy, UINT f)
{
    int hx = 0, hy = 0;
    if (!bits || size < 44 || ver < 0x20000)
        return NULL;
    if (!icon) {
        hx = ((WORD *)bits)[0];
        hy = ((WORD *)bits)[1];
        bits += 4;
    }
    size -= icon ? 0 : 4;
    const BITMAPINFOHEADER *bh = (const void *)bits;
    if (bh->biSize != sizeof *bh || bh->biCompression != BI_RGB)
        return NULL;                    /* PNG icons are Vista's */
    int w = bh->biWidth, h = bh->biHeight / 2, nc = dib_colors(bh);
    DWORD row = dib_row(w, h, bh->biBitCount), at = bh->biSize + (DWORD)nc * 4;
    if (nc < 0 || !row || at > size)
        return NULL;
    DWORD masks = row * (DWORD)h;
    BYTE *tmp;
    const BYTE *xorb = padded(bits + at, size - at, masks + dib_row(w, h, 1) * (DWORD)h, &tmp);
    if (!xorb)
        return NULL;
    const BYTE *andb = xorb + masks;
    struct dib bi;
    memcpy(&bi, bh, bh->biSize + nc * 4);
    bi.h.biHeight = h;
    bi.h.biSizeImage = 0;
    struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } mi = { { sizeof(BITMAPINFOHEADER), w, h, 1, 1, BI_RGB, 0, 0, 0, 2, 0 },
                                                        { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } } };
    /* black and white in this order: an icon of 1 bit; other colours, the
     * screen's depth */
    int mono = bh->biBitCount == 1 && nc == 2 && !(*(DWORD *)&bi.c[0] & 0xFFFFFF) && (*(DWORD *)&bi.c[1] & 0xFFFFFF) == 0xFFFFFF;
    HDC dc = GetDC(NULL);
    HBITMAP color = mono ? CreateBitmap(w, h, 1, 1, NULL)
                         : CreateDIBitmap(dc, &bi.h, CBM_INIT, xorb, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
    HBITMAP mask = CreateBitmap(w, h, 1, 1, NULL);
    if (mono && color)
        SetDIBits(dc, color, 0, (UINT)h, xorb, (BITMAPINFO *)&mi, DIB_RGB_COLORS);
    if (mask)
        SetDIBits(dc, mask, 0, (UINT)h, andb, (BITMAPINFO *)&mi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    mem_free(tmp);
    if (!color || !mask) {
        if (color)
            DeleteObject(color);
        if (mask)
            DeleteObject(mask);
        return NULL;
    }
    int tw = cx > 0 ? cx : (f & LR_DEFAULTSIZE) ? 32 : w, th = cy > 0 ? cy : (f & LR_DEFAULTSIZE) ? 32 : h;
    if (!mono && (f & LR_MONOCHROME)) {
        HBITMAP x = picture(color, 0, h, w, h, AS_MONO);
        DeleteObject(color);
        color = x;
        mono = 1;
    }
    HICON r = mono ? new_icon(NULL, both_masks(mask, color, w, h), w, h, !icon, hx, hy)
                   : new_icon(color, mask, w, h, !icon, hx, hy);
    if (r && (tw != w || th != h)) {    /* the hot spot goes with the picture, to the nearest */
        HICON s = icon_like(I(r), tw, th, 0, !icon, (2 * hx * tw + w) / (2 * w), (2 * hy * th + h) / (2 * h));
        icon_free(I(r));
        I(r)->used = 0;
        r = s;
    }
    struct icon *ic = I(r);
    if (ic) {
        ic->rw = w;
        if (f & LR_SHARED)
            ic->shared = 1, ic->pid = ME();
    }
    return r;
}

EXPORT HICON WINAPI CreateIconFromResource(PBYTE bits, DWORD size, BOOL icon, DWORD ver)
{
    return CreateIconFromResourceEx(bits, size, icon, ver, 0, 0, 0);
}

/* the colour depth icons are picked for: the screen's, at most 8 bits
 * (a 16-colour screen takes the 16-colour images, which do not dither) */
static int icon_depth(void)
{
    HDC dc = GetDC(NULL);
    int bpp = dc ? GetDeviceCaps(dc, BITSPIXEL) * GetDeviceCaps(dc, PLANES) : 8;
    ReleaseDC(NULL, dc);
    return bpp <= 1 ? 1 : bpp <= 4 ? 4 : 8;
}

/* the best image in a group: the size asked for, then the most colours up
 * to the screen's depth (at most 8 bits) */
EXPORT int WINAPI LookupIconIdFromDirectoryEx(PBYTE dir, BOOL icon, int cx, int cy, UINT f)
{
    const WORD *d = (const WORD *)dir;
    int n = d[2], best = -1, best_score = 0x7FFFFFFF, depth = icon_depth();
    if (!cx) cx = 32;
    if (!cy) cy = 32;
    for (int i = 0; i < n; i++) {
        const BYTE *e = dir + 6 + i * 14;
        int w = icon ? (e[0] ? e[0] : 256) : *(const WORD *)e;
        int h = icon ? (e[1] ? e[1] : 256) : *(const WORD *)(e + 2) / 2;
        int bpp = *(const WORD *)(e + 6);
        if (icon && !bpp)
            bpp = e[2] == 2 ? 1 : e[2] == 16 ? 4 : 8;
        int score = (w > cx ? w - cx : cx - w) * 100 + (h > cy ? h - cy : cy - h) * 100 + (bpp <= depth ? depth - bpp : 40 + bpp);
        if (score < best_score) {
            best_score = score;
            best = *(const WORD *)(e + 12);
        }
    }
    return best;
}

EXPORT int WINAPI LookupIconIdFromDirectory(PBYTE dir, BOOL icon) { return LookupIconIdFromDirectoryEx(dir, icon, 32, 32, 0); }

/* an icon or a cursor from a module, shared: loading it twice gives the same handle */
static HICON load_image(HINSTANCE inst, LPCSTR name, int cx, int cy, int shared, int cursor)
{
    if (!cx) cx = 32;
    if (!cy) cy = 32;
    /* every program's EXE is at the same address: its icons are its own */
    DWORD pid = IS_PRIVATE(inst) ? ME() : 0;
    if (shared && IS_INTRESOURCE(name))
        for (u32 i = 0; i < icon_tab.cap; i++)
            if (icons[i].used && icons[i].shared && icons[i].inst == inst && icons[i].id == (u32)name &&
                icons[i].pid == pid && icons[i].cursor == cursor && icons[i].w == cx)
                return handle_of(&icons[i]);
    HICON h = NULL;
    DWORD was = GetLastError();         /* what there is none of is no error */
    HRSRC r = cursor ? FindResourceA(inst, name, (LPCSTR)RT_ANICURSOR) : NULL;   /* an animated one first */
    if (r) {
        BYTE *a = LoadResource(inst, r);
        h = a ? ani_load(a, SizeofResource(inst, r)) : NULL;
    }
    if (!h) {
        r = FindResourceA(inst, name, (LPCSTR)(cursor ? RT_GROUP_CURSOR : RT_GROUP_ICON));
        BYTE *dir = r ? LoadResource(inst, r) : NULL;
        int id = dir ? LookupIconIdFromDirectoryEx(dir, !cursor, cx, cy, 0) : -1;
        r = id >= 0 ? FindResourceA(inst, MAKEINTRESOURCEA(id), (LPCSTR)(cursor ? RT_CURSOR : RT_ICON)) : NULL;
        BYTE *p = r ? LoadResource(inst, r) : NULL;
        h = p ? CreateIconFromResourceEx(p, SizeofResource(inst, r), !cursor, 0x30000, cx, cy, 0) : NULL;
    }
    struct icon *ic = I(h);
    SetLastError(was);
    if (ic && IS_INTRESOURCE(name)) {
        ic->shared = shared;
        ic->inst = inst;
        ic->id = (u32)name;
        ic->pid = pid;
    }
    return h;
}
static HICON load_icon(HINSTANCE inst, LPCSTR name, int cx, int cy, int shared)
{
    return load_image(inst, name, cx, cy, shared, 0);
}

static void cursor_lost(HCURSOR c);

/* The icons from a process's own modules go when it ends. Those it made
 * (CreateIcon) stay, as on Windows 98 SE (tools/apiprobe/owner.c). */
PROCESS_END void icons_end(DWORD pid)
{
    for (u32 i = 0; i < icon_tab.cap; i++)
        if (icons[i].used && icons[i].pid == pid) {
            cursor_lost(handle_of(&icons[i]));
            icon_free(&icons[i]);
            icons[i].used = 0;
        }
}

/* the system icons (LoadIcon(NULL, IDI_*)) are USER32's own resources,
 * 32512 to 32517 as in Windows (user32.rc); loaded at first use, 32x32 and
 * 16x16. Without them the GDI drawings of draw_stock_icon stand in. */
static struct icon *stock_icon(int id, int size)
{
    if (id < 0x7F00 || id > 0x7F05)
        id = 0x7F00;
    int s = size <= 16 ? 16 : 32;
    return I(load_icon(USER_INST, MAKEINTRESOURCEA(id), s, s, 1));
}

/* an icon loaded from a resource, again at another size: what Windows
 * draws on title bars and task buttons from a program's 32x32 icon. The
 * same icon if there is no image of that size (or the module is another
 * process's). */
static struct icon *icon_at_size(struct icon *ic, int cx, int cy)
{
    if (!ic->id || ic->cursor || (ic->w == cx && ic->h == cy) || (ic->pid && ic->pid != ME()))
        return ic;
    struct icon *o = I(load_icon(ic->inst, MAKEINTRESOURCEA(ic->id), cx, cy, 1));
    return o && o->rw == cx ? o : ic;
}

/* RegisterClass: the small icon of a class that names only a big one */
HICON icon_small_of(HICON big)
{
    struct icon *ic = I(big);
    if (!ic)
        return big;                     /* a system icon: drawn at any size */
    struct icon *s = icon_at_size(ic, 16, 16);
    return s == ic ? big : handle_of(s);
}

EXPORT HICON WINAPI LoadIconA(HINSTANCE h, LPCSTR name)
{
    if (!h)
        return (u32)name >= 0x7F00 && (u32)name <= 0x7F05 ? (HICON)(STOCK_BASE + ((u32)name & 0xFFF)) : NULL;
    return load_icon(h, name, 32, 32, 1);
}

/* a resource's name in the ANSI code page: a number as it is, else b */
LPCSTR res_name(LPCWSTR name, char *b, int size)
{
    if (IS_INTRESOURCE(name))
        return (LPCSTR)name;
    int k = WideCharToMultiByte(CP_ACP, 0, name, -1, b, size, NULL, NULL);
    b[k ? k - 1 : 0] = 0;
    return b;
}
EXPORT HICON WINAPI LoadIconW(HINSTANCE h, LPCWSTR name)
{
    char a[64];
    return LoadIconA(h, res_name(name, a, sizeof a));
}

/* a .ICO file (a .CUR one is the same but for its hot spots): like a
 * group, with file offsets instead of ids */
static HICON ico_file(LPCSTR name, int cx, int cy, UINT f)
{
    DWORD size;
    BYTE *p = read_file(name, &size);
    if (!p)
        return NULL;
    HICON h = NULL;
    const WORD *d = (const WORD *)p;
    if (size >= 6 && (d[1] == 1 || d[1] == 2) && 6u + d[2] * 16u <= size) {
        /* rewrite the 16-byte entries as 14-byte group entries numbered 0.. */
        BYTE *g = mem_alloc(6 + d[2] * 14);
        if (g)
            memcpy(g, p, 6);
        for (int i = 0; g && i < d[2]; i++) {
            memcpy(g + 6 + i * 14, p + 6 + i * 16, 12);
            if (d[1] == 2)
                *(DWORD *)(g + 6 + i * 14 + 4) = 0;
            *(WORD *)(g + 6 + i * 14 + 12) = (WORD)i;
        }
        int i = g ? LookupIconIdFromDirectoryEx(g, TRUE, cx, cy, 0) : -1;
        mem_free(g);
        if (i >= 0) {
            DWORD len = *(DWORD *)(p + 6 + i * 16 + 8), off = *(DWORD *)(p + 6 + i * 16 + 12);
            if (off < size && len <= size - off)
                h = CreateIconFromResourceEx(p + off, len, TRUE, 0x30000, cx, cy, f & (LR_MONOCHROME | LR_SHARED));
        }
    }
    mem_free(p);
    return h;
}

static HCURSOR cur_file(LPCSTR name, int cx, int cy, UINT f);

EXPORT HANDLE WINAPI LoadImageA(HINSTANCE h, LPCSTR name, UINT type, int cx, int cy, UINT f)
{
    if (f & LR_LOADFROMFILE)
        file_ahead(DLL_WAITS(), name, 0, AHEAD_WHOLE);
    if (type == IMAGE_BITMAP) {
        if (!(f & LR_LOADFROMFILE))
            return res_bitmap(h, h ? FindResourceA(h, name, (LPCSTR)RT_BITMAP) : NULL, f, cx, cy);
        DWORD size;
        BYTE *p = read_file(name, &size);
        HBITMAP b = NULL;
        if (p && size > 14 && p[0] == 'B' && p[1] == 'M')
            b = packed_dib(p + 14, size - 14, *(DWORD *)(p + 10) - 14, f, cx, cy);
        mem_free(p);
        return b;
    }
    if (type != IMAGE_ICON && type != IMAGE_CURSOR)
        return NULL;
    if ((f & LR_DEFAULTSIZE) && !cx) cx = 32;
    if ((f & LR_DEFAULTSIZE) && !cy) cy = 32;
    if (f & LR_LOADFROMFILE)
        return type == IMAGE_ICON ? ico_file(name, cx, cy, f) : cur_file(name, cx, cy, f);
    HICON r = type == IMAGE_CURSOR ? h ? load_image(h, name, cx, cy, (f & LR_SHARED) != 0, 1) : LoadCursorA(NULL, name)
            : h ? load_icon(h, name, cx, cy, (f & LR_SHARED) != 0) : LoadIconA(NULL, name);
    if (r && (f & LR_MONOCHROME) && I(r) && I(r)->color) {
        struct icon *ic = I(r);
        HICON m = icon_like(ic, ic->w, ic->h, 1, ic->cursor, ic->hx, ic->hy);
        if (!ic->shared)
            DestroyIcon(r);
        r = m;
    }
    return r;
}

EXPORT HANDLE WINAPI LoadImageW(HINSTANCE h, LPCWSTR name, UINT type, int cx, int cy, UINT f)
{
    char a[260];
    return LoadImageA(h, res_name(name, a, sizeof a), type, cx, cy, f);
}

EXPORT HICON WINAPI CreateIconIndirect(ICONINFO *ii)
{
    BITMAP mb, cb;
    if (!ii || !ii->hbmMask || !GetObjectA(ii->hbmMask, sizeof mb, &mb))
        return NULL;
    int cur = !ii->fIcon, hx = (int)ii->xHotspot, hy = (int)ii->yHotspot;
    if (!ii->hbmColor) {                /* both masks in one bitmap */
        int w = mb.bmWidth, h = mb.bmHeight / 2;
        if (mb.bmBitsPixel * mb.bmPlanes == 1)
            return new_icon(NULL, picture(ii->hbmMask, 0, mb.bmHeight, w, mb.bmHeight, AS_MONO), w, h, cur, hx, hy);
        return new_icon(picture(ii->hbmMask, h, h, w, h, AS_IS), picture(ii->hbmMask, 0, h, w, h, AS_MONO), w, h, cur, hx, hy);
    }
    if (!GetObjectA(ii->hbmColor, sizeof cb, &cb))
        return NULL;
    /* the icon has the colour's size; of the mask what is there */
    int w = cb.bmWidth, h = cb.bmHeight;
    HBITMAP mask = picture(ii->hbmMask, 0, mb.bmHeight, mb.bmWidth, mb.bmHeight, AS_MONO);
    if (mask && (mb.bmWidth != w || mb.bmHeight != h)) {
        HBITMAP m = CreateBitmap(w, h, 1, 1, NULL);
        if (m)
            onto(m, 0, mb.bmWidth < w ? mb.bmWidth : w, mb.bmHeight < h ? mb.bmHeight : h, mask, 0,
                 mb.bmWidth < w ? mb.bmWidth : w, mb.bmHeight < h ? mb.bmHeight : h, COLORONCOLOR);
        DeleteObject(mask);
        mask = m;
    }
    HBITMAP color = picture(ii->hbmColor, 0, h, w, h, AS_IS);
    if (cb.bmBitsPixel * cb.bmPlanes == 1)
        return new_icon(NULL, both_masks(mask, color, w, h), w, h, cur, hx, hy);
    if (!color) {
        if (mask)
            DeleteObject(mask);
        return NULL;
    }
    return new_icon(color, mask, w, h, cur, hx, hy);
}

EXPORT HICON WINAPI CreateIcon(HINSTANCE inst, int w, int h, BYTE planes, BYTE bpp, const BYTE *andb, const BYTE *xorb)
{
    ICONINFO ii = { TRUE, 0, 0, CreateBitmap(w, h, 1, 1, andb), CreateBitmap(w, h, planes, bpp, xorb) };
    HICON r = CreateIconIndirect(&ii);
    DeleteObject(ii.hbmMask);
    DeleteObject(ii.hbmColor);
    return r;
}

EXPORT HICON WINAPI CopyIcon(HICON h)
{
    struct icon *ic = stock_id(h) ? stock_icon(stock_id(h), 32) : I(h);
    return ic ? icon_like(ic, ic->w, ic->h, 0, ic->cursor, ic->hx, ic->hy) : NULL;
}

static HCURSOR sys_cursor(u32 id);

/* A system icon is not destroyed (FALSE), a shared one stays (TRUE), and
 * what is no icon is no error. The pointer shown can go: the arrow is in
 * its place. */
EXPORT BOOL WINAPI DestroyIcon(HICON h)
{
    struct icon *ic = I(h);
    if (!ic)
        return h && !stock_id(h);
    if (ic->shared)
        return ic->inst != USER_INST;   /* LoadIcon's icons live as long as the program */
    int shown = h == GetCursor();
    icon_free(ic);
    ic->used = 0;
    if (shown) {
        cursor_lost(h);
        SetCursor(sys_cursor(32512));
    }
    return TRUE;
}

/* DrawState draws an icon at its own size, whatever it is asked for */
void icon_size(HICON h, int *cx, int *cy)
{
    struct icon *ic = I(h);
    *cx = ic ? ic->w : 32;
    *cy = ic ? ic->h : 32;
}

EXPORT BOOL WINAPI GetIconInfo(HICON h, ICONINFO *ii)
{
    struct icon *ic = stock_id(h) ? stock_icon(stock_id(h), 32) : I(h);
    if (!ic || !ii)
        return FALSE;
    memset(ii, 0, sizeof *ii);
    ii->fIcon = !ic->cursor;
    ii->xHotspot = ic->cursor ? (DWORD)ic->hx : (DWORD)ic->w / 2;
    ii->yHotspot = ic->cursor ? (DWORD)ic->hy : (DWORD)ic->h / 2;
    BITMAP m;
    if (GetObjectA(ic->mask, sizeof m, &m))
        ii->hbmMask = picture(ic->mask, 0, m.bmHeight, m.bmWidth, m.bmHeight, AS_MONO);
    if (ic->color)
        ii->hbmColor = picture(ic->color, 0, ic->h, ic->w, ic->h, AS_IS);
    return TRUE;
}

EXPORT_TURN BOOL WINAPI DrawIconEx(HDC dc, int x, int y, HICON h, int cx, int cy, UINT step, HBRUSH bg, UINT f)
{
    USER_TURN;
    struct icon *ic = I(h);
    int id = stock_id(h);
    if (!ic && !id)
        return FALSE;
    if (!ic)
        ic = stock_icon(id, cx ? cx : 32);
    int w = ic ? ic->w : 32, ht = ic ? ic->h : 32;
    if (!cx) cx = (f & DI_DEFAULTSIZE) ? 32 : w;
    if (!cy) cy = (f & DI_DEFAULTSIZE) ? 32 : ht;
    if (bg)
        f |= DI_NORMAL;                 /* the brush: the whole icon always */
    else if (!(f & DI_NORMAL))
        return TRUE;                    /* neither the mask nor the image */
    if (ic && (cx != w || cy != ht)) {
        ic = icon_at_size(ic, cx, cy);
        w = ic->w, ht = ic->h;
    }
    HDC tgt = dc;
    HDC off = NULL;
    HBITMAP ob = NULL;
    HGDIOBJ oo = NULL;
    if (bg) {                           /* draw on the brush, flicker-free, then copy */
        off = CreateCompatibleDC(dc);
        ob = CreateCompatibleBitmap(dc, cx, cy);
        oo = SelectObject(off, ob);
        RECT r = { 0, 0, cx, cy };
        FillRect(off, &r, bg);
        tgt = off;
    }
    int tx = bg ? 0 : x, ty = bg ? 0 : y;
    /* the usual case, an icon at its size: GDI32 does it in one pass */
    static BOOL (WINAPI *draw_icon)(HDC, int, int, HBITMAP, HBITMAP);
    static int draw_icon_looked;
    if (!draw_icon_looked) {
        draw_icon_looked = 1;
        draw_icon = GDI_PROC("GdiDrawIcon");
    }
    if (ic && ic->color && !off && (f & DI_NORMAL) == DI_NORMAL && cx == w && cy == ht && draw_icon &&
        draw_icon(tgt, tx, ty, ic->color, ic->mask))
        return TRUE;
    if (ic) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, ic->mask);
        /* made smaller it loses lines; the DC's own way (ANDed together) is
         * for text and, in Windows, for an icon of 1 bit */
        int mode = SetStretchBltMode(tgt, ic->color ? COLORONCOLOR : BLACKONWHITE);
        COLORREF text = GetTextColor(tgt), back = GetBkColor(tgt);
        int own = text != RGB(0, 0, 0) || back != RGB(255, 255, 255);
        if (own)                        /* what the bits of a mask become */
            SetTextColor(tgt, RGB(0, 0, 0)), SetBkColor(tgt, RGB(255, 255, 255));
        if (f & DI_MASK)
            StretchBlt(tgt, tx, ty, cx, cy, m, 0, 0, w, ht, (f & DI_IMAGE) ? SRCAND : SRCCOPY);
        if (ic->color)
            SelectObject(m, ic->color);
        if (f & DI_IMAGE)
            StretchBlt(tgt, tx, ty, cx, cy, m, 0, ic->color ? 0 : ht, w, ht, (f & DI_MASK) ? SRCINVERT : SRCCOPY);
        if (own)
            SetTextColor(tgt, text), SetBkColor(tgt, back);
        SetStretchBltMode(tgt, mode);
        SelectObject(m, o);
        DeleteDC(m);
    } else
        draw_stock_icon(tgt, tx, ty, id);
    if (off) {
        BitBlt(dc, x, y, cx, cy, off, 0, 0, SRCCOPY);
        SelectObject(off, oo);
        DeleteObject(ob);
        DeleteDC(off);
    }
    return TRUE;
}

/* always the system's icon size, whatever the icon's */
EXPORT_TURN BOOL WINAPI DrawIcon(HDC dc, int x, int y, HICON h)
{
    USER_TURN;
    return DrawIconEx(dc, x, y, h, 0, 0, 0, NULL, DI_NORMAL | DI_DEFAULTSIZE);
}

EXPORT HANDLE WINAPI CopyImage(HANDLE h, UINT type, int cx, int cy, UINT f)
{
    HANDLE r = NULL;
    if (type == IMAGE_ICON || type == IMAGE_CURSOR) {
        struct icon *ic = stock_id(h) ? stock_icon(stock_id(h), cx ? cx : 32) : I(h);
        if (!ic)
            return NULL;
        int w = cx > 0 ? cx : (f & LR_DEFAULTSIZE) ? 32 : ic->w, ht = cy > 0 ? cy : (f & LR_DEFAULTSIZE) ? 32 : ic->h;
        int mono = (f & LR_MONOCHROME) && ic->color, cur = type == IMAGE_CURSOR, hx = ic->hx, hy = ic->hy;
        if (!mono && w == ic->w && ht == ic->h) {
            if ((f & LR_COPYRETURNORG) && ic->cursor == cur)
                return h;
            if (!ic->cursor)
                hx = w / 2, hy = ht / 2;
        } else {
            /* at another size the resource's image of that size, when it
             * came from one of this process's. It is an icon then, not a
             * cursor, as in Windows 98 SE. */
            if (w != ic->w || ht != ic->h)
                ic = icon_at_size(ic, w, ht);
            cur = 0;
        }
        r = icon_like(ic, w, ht, mono, cur, hx, hy);
        if (r && (f & LR_COPYDELETEORG))
            DestroyIcon(h);
    } else if (type == IMAGE_BITMAP) {
        BITMAP bm;
        if (!h || !GetObjectA(h, sizeof bm, &bm))
            return NULL;
        r = picture(h, 0, bm.bmHeight, cx > 0 ? cx : bm.bmWidth, cy > 0 ? cy : bm.bmHeight,
                    (f & LR_CREATEDIBSECTION) ? AS_DIB : (f & LR_MONOCHROME) ? AS_MONO : AS_IS);
        if (r && (f & LR_COPYDELETEORG))
            DeleteObject(h);
    }
    return r;
}

/* --------------------------------------------------------- the system icons */

static void shape(HDC dc, COLORREF fill, COLORREF line, int ellipse, const POINT *pt, int n, int x, int y)
{
    HBRUSH b = CreateSolidBrush(fill);
    HPEN p = CreatePen(PS_SOLID, 1, line);
    HGDIOBJ ob = SelectObject(dc, b), op = SelectObject(dc, p);
    if (ellipse)
        Ellipse(dc, x + 2, y + 2, x + 30, y + 30);
    else
        Polygon(dc, pt, n);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(b);
    DeleteObject(p);
}

static void glyph(HDC dc, int x, int y, const char *s, COLORREF c)
{
    int obk = SetBkMode(dc, TRANSPARENT);
    COLORREF oc = SetTextColor(dc, c);
    HGDIOBJ of = SelectObject(dc, GetStockObject(SYSTEM_FONT));
    /* bold: twice, one pixel apart */
    TextOutA(dc, x, y, s, 1);
    TextOutA(dc, x + 1, y, s, 1);
    SelectObject(dc, of);
    SetTextColor(dc, oc);
    SetBkMode(dc, obk);
}

void draw_stock_icon(HDC dc, int x, int y, int id)
{
    switch (id) {
    case 0x7F01: {                      /* IDI_HAND: a red disc with a white cross */
        shape(dc, RGB(255, 0, 0), RGB(0, 0, 0), 1, NULL, 0, x, y);
        HPEN p = CreatePen(PS_SOLID, 3, RGB(255, 255, 255));
        HGDIOBJ op = SelectObject(dc, p);
        MoveToEx(dc, x + 10, y + 10, NULL);
        LineTo(dc, x + 21, y + 21);
        MoveToEx(dc, x + 21, y + 10, NULL);
        LineTo(dc, x + 10, y + 21);
        SelectObject(dc, op);
        DeleteObject(p);
        break;
    }
    case 0x7F02:                        /* IDI_QUESTION */
        shape(dc, RGB(255, 255, 255), RGB(0, 0, 0), 1, NULL, 0, x, y);
        glyph(dc, x + 12, y + 8, "?", RGB(0, 0, 255));
        break;
    case 0x7F03: {                      /* IDI_EXCLAMATION: a yellow triangle */
        POINT t[3] = { { x + 16, y + 2 }, { x + 30, y + 29 }, { x + 2, y + 29 } };
        shape(dc, RGB(255, 255, 0), RGB(0, 0, 0), 0, t, 3, x, y);
        glyph(dc, x + 12, y + 11, "!", RGB(0, 0, 0));
        break;
    }
    case 0x7F04:                        /* IDI_ASTERISK: information */
        shape(dc, RGB(255, 255, 255), RGB(0, 0, 0), 1, NULL, 0, x, y);
        glyph(dc, x + 12, y + 8, "i", RGB(0, 0, 255));
        break;
    case 0x7F05: {                      /* IDI_WINLOGO: four panes */
        static const COLORREF c[4] = { RGB(255, 0, 0), RGB(0, 128, 0), RGB(0, 0, 255), RGB(255, 255, 0) };
        for (int i = 0; i < 4; i++) {
            RECT r = { x + 4 + (i & 1) * 13, y + 4 + (i >> 1) * 13, x + 16 + (i & 1) * 13, y + 16 + (i >> 1) * 13 };
            HBRUSH b = CreateSolidBrush(c[i]);
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
        break;
    }
    default: {                          /* IDI_APPLICATION: a small window */
        RECT r = { x + 3, y + 5, x + 29, y + 27 };
        FillRect(dc, &r, (HBRUSH)GetStockObject(WHITE_BRUSH));
        FrameRect(dc, &r, (HBRUSH)GetStockObject(BLACK_BRUSH));
        RECT t = { x + 4, y + 6, x + 28, y + 10 };
        HBRUSH b = CreateSolidBrush(RGB(0, 0, 128));
        FillRect(dc, &t, b);
        DeleteObject(b);
    }
    }
}

/* ----------------------------------------------------------------- cursors */

/* LoadCursor(NULL, IDC_*): USER32's resources (user32.rc), with the ids
 * Windows gives them. Only 32631 lacks a picture here and uses the arrow. */
static HCURSOR sys_cursor(u32 id)
{
    if (id < 32512 || id > 32651)
        return NULL;
    HCURSOR h = load_image(USER_INST, MAKEINTRESOURCEA(id), 32, 32, 1, 1);
    if (!h && id == 32631)
        h = load_image(USER_INST, MAKEINTRESOURCEA(32512), 32, 32, 1, 1);
    return h;
}

EXPORT HCURSOR WINAPI LoadCursorA(HINSTANCE h, LPCSTR name)
{
    if (!h)
        return IS_INTRESOURCE(name) ? sys_cursor((u32)name) : NULL;
    return load_image(h, name, 32, 32, 1, 1);
}

EXPORT HCURSOR WINAPI LoadCursorW(HINSTANCE h, LPCWSTR name)
{
    char a[64];
    return LoadCursorA(h, res_name(name, a, sizeof a));
}

/* a cursor from the bytes of a .CUR file (or a .ICO one, whose planes and
 * bits are taken for the hot spot, as in Windows) */
static HCURSOR cur_data(const BYTE *c, DWORD size, int cx, int cy, UINT f)
{
    const WORD *d = (const WORD *)c;
    if (!c || size < 22 || (d[1] != 1 && d[1] != 2) || !d[2])
        return NULL;
    /* the first image; the hotspot is in the entry, ahead of the bits in a resource */
    DWORD len = *(DWORD *)(c + 14), off = *(DWORD *)(c + 18);
    BYTE *r = off < size && len <= size - off ? mem_alloc(len + 4) : NULL;
    if (!r)
        return NULL;
    *(DWORD *)r = *(DWORD *)(c + 10);
    memcpy(r + 4, c + off, len);
    HCURSOR h = CreateIconFromResourceEx(r, len + 4, FALSE, 0x30000, cx, cy, f & (LR_MONOCHROME | LR_SHARED));
    mem_free(r);
    return h;
}

/* the pointer's shape for GDI32: 1 bit, 32x32 from the top left corner, and
 * outside a smaller cursor nothing; colours become black or white */
static u8 *cursor_bits(struct icon *ic)
{
    if (ic->cbits)
        return ic->cbits;
    HBITMAP x = ic->color ? picture(ic->color, 0, ic->h, ic->w, ic->h, AS_MONO) : NULL;
    int row = ((ic->w + 15) / 16) * 2, n = row * ic->h;
    u8 *m = mem_alloc((unsigned)n * 2), *to = mem_alloc(256);
    if (m && to) {
        GetBitmapBits(ic->mask, ic->color ? n : 2 * n, m);
        if (x)
            GetBitmapBits(x, n, m + n);
        for (int y = 0; y < 32; y++)
            for (int k = 0; k < 32; k++) {
                u8 bit = (u8)(0x80 >> (k & 7));
                int in = k < ic->w && y < ic->h;
                if (!in || m[y * row + k / 8] & bit)
                    to[y * 4 + k / 8] |= bit;
                if (in && m[n + y * row + k / 8] & bit)
                    to[128 + y * 4 + k / 8] |= bit;
            }
        ic->cbits = to;
    } else
        mem_free(to);
    mem_free(m);
    if (x)
        DeleteObject(x);
    return ic->cbits;
}

/* an animated cursor: a RIFF "ACON" file (or RT_ANICURSOR resource) with
 * a header ("anih": frames, steps, the rate in 1/60 s, flags), the frames
 * as .CUR or .ICO files ("icon" chunks in a LIST "fram"), and optionally
 * each step's rate ("rate") and frame ("seq "). The handle is the first
 * frame's cursor with the steps attached; SetCursor plays them. */
static HCURSOR ani_load(const BYTE *f, DWORD size)
{
    if (size < 12 || memcmp(f, "RIFF", 4) || memcmp(f + 8, "ACON", 4))
        return NULL;
    DWORD end = *(const DWORD *)(f + 4);
    end = end < size - 8 ? end + 8 : size;
    const DWORD *hdr = NULL, *rate = NULL, *seq = NULL;
    DWORD nrate = 0, nseq = 0, nf = 0, flen[ANI_MAX];
    const BYTE *fr[ANI_MAX];
    for (DWORD at = 12; at + 8 <= end; ) {
        DWORD len = *(const DWORD *)(f + at + 4);
        const BYTE *p = f + at + 8;
        if (len > end - at - 8)
            break;
        if (!memcmp(f + at, "LIST", 4) && len >= 4) {
            at += 12;                   /* the chunks inside, in turn */
            continue;
        }
        if (!memcmp(f + at, "anih", 4) && len >= 36)
            hdr = (const DWORD *)p;
        else if (!memcmp(f + at, "rate", 4))
            rate = (const DWORD *)p, nrate = len / 4;
        else if (!memcmp(f + at, "seq ", 4))
            seq = (const DWORD *)p, nseq = len / 4;
        else if (!memcmp(f + at, "icon", 4) && nf < ANI_MAX)
            fr[nf] = p, flen[nf++] = len;
        at += 8 + ((len + 1) & ~1u);
    }
    if (!nf || (hdr && !(hdr[8] & 1)))
        return NULL;                    /* no frames, or raw bitmaps (not AF_ICON) */
    struct ani *a = mem_alloc(sizeof *a);
    if (!a)
        return NULL;
    memset(a, 0, sizeof *a);
    a->bits = mem_alloc(nf * 256);
    HCURSOR first = NULL;
    int ok[ANI_MAX];
    for (DWORD i = 0; i < nf; i++) {
        HCURSOR h = cur_data(fr[i], flen[i], 0, 0, 0);
        struct icon *ic = I(h);
        ok[i] = ic && a->bits && cursor_bits(ic);
        if (ok[i]) {
            memcpy(a->bits + i * 256, ic->cbits, 256);
            a->hx[i] = (short)ic->hx;
            a->hy[i] = (short)ic->hy;
        }
        if (!first)
            first = h;
        else if (h)
            DestroyIcon(h);
        if (!i && !ok[0])
            break;
    }
    struct icon *ic = I(first);
    if (!ic || !ok[0]) {
        DestroyIcon(first);
        ani_free(a);
        return NULL;
    }
    DWORD steps = hdr && hdr[2] ? hdr[2] : nf, jif = hdr && hdr[7] ? hdr[7] : 10;
    if (steps > ANI_MAX)
        steps = ANI_MAX;
    a->frames = (int)nf;
    a->steps = (int)steps;
    for (DWORD i = 0; i < steps; i++) {
        DWORD k = seq && i < nseq ? seq[i] : i % nf;
        a->frame[i] = (u8)(k < nf && ok[k] ? k : 0);
        DWORD j = rate && i < nrate && rate[i] ? rate[i] : jif;
        DWORD ms = j * 1000 / 60;
        a->ms[i] = (WORD)(ms < 16 ? 16 : ms > 60000 ? 60000 : ms);
    }
    if (steps > 1)
        ic->ani = a;
    else
        ani_free(a);
    return first;
}

/* a .CUR file, or an animated .ANI one */
static HCURSOR cur_file(LPCSTR name, int cx, int cy, UINT f)
{
    DWORD size;
    BYTE *p = read_file(name, &size);
    if (!p)
        return NULL;
    HCURSOR h = size >= 12 && !memcmp(p, "RIFF", 4) ? ani_load(p, size) : cur_data(p, size, cx, cy, f);
    mem_free(p);
    return h;
}

EXPORT HCURSOR WINAPI LoadCursorFromFileA(LPCSTR name) { return cur_file(name, 0, 0, 0); }

/* the pointer, for every process (USER32 is one copy): GDI32 draws it.
 * An animated one moves to its next step whenever a thread looks for
 * messages (cursor_tick, from msg.c) and its time has come. */
static HCURSOR cur_cursor;
static int cur_none, cur_step;
static DWORD cur_due;

/* c goes with its process: its shape stays until the next SetCursor, which
 * must not take a new cursor with the same handle for the one shown */
static void cursor_lost(HCURSOR c)
{
    if (c != cur_cursor)
        return;
    cur_cursor = NULL;
    cur_none = 0;
    cur_due = 0;
}

static void cursor_show(struct icon *ic)
{
    if (!gdi_cursor_shape)
        return;
    struct ani *a = ic ? ic->ani : NULL;
    if (a) {
        int k = a->frame[cur_step];
        gdi_cursor_shape(a->bits + k * 256, a->bits + k * 256 + 128, a->hx[k], a->hy[k]);
    } else if (ic && cursor_bits(ic))
        gdi_cursor_shape(ic->cbits, ic->cbits + 128, ic->hx, ic->hy);
    else
        gdi_cursor_shape(NULL, NULL, 0, 0);
}

/* the arrow and the starting pointer, for start feedback (msg.c) */
static HCURSOR fb_arrow, fb_start;
static int fb_shown;

EXPORT HCURSOR WINAPI SetCursor(HCURSOR c)
{
    if (c && (fb_shown || start_feedback())) {
        if (!fb_arrow) {
            fb_arrow = sys_cursor(32512);
            fb_start = sys_cursor(32650);
        }
        fb_shown = start_feedback();
        if (c == fb_arrow && fb_shown)
            c = fb_start;
        else if (c == fb_start && cur_cursor == fb_start && !fb_shown)
            c = fb_arrow;
    }
    if (c && !I(c) && !stock_id(c))
        return NULL;                    /* no cursor: nothing changes */
    HCURSOR o = cur_cursor;
    if (c == o && !cur_none == !!c)
        return o;
    cur_cursor = c;
    struct icon *ic = I(c);
    static u8 hidden[256];
    if (!hidden[0])
        memset(hidden, 0xFF, 128);
    cur_none = !c;
    cur_step = 0;
    cur_due = ic && ic->ani ? (GetTickCount() + ic->ani->ms[0]) | 1 : 0;
    if (!c) {
        if (gdi_cursor_shape)
            gdi_cursor_shape(hidden, hidden + 128, 0, 0);   /* SetCursor(NULL): no pointer */
    } else
        cursor_show(ic);
    ev(EVENT_OBJECT_NAMECHANGE, NULL, OBJID_CURSOR, 0);
    return o;
}

/* The shape of a system cursor becomes c's, for every program; the handle
 * stays, and c is still the caller's. Which ones Windows 98 SE lets go:
 * the arrow, the bar, the hourglass, the cross, the up arrow, 32641 (it
 * says TRUE and changes nothing), and 32649 to 32651. */
static void cursor_put(struct icon *ic, struct icon *from)
{
    int mh = from->color ? from->h : 2 * from->h;
    HBITMAP color = from->color ? picture(from->color, 0, from->h, from->w, from->h, AS_IS) : NULL;
    HBITMAP mask = picture(from->mask, 0, mh, from->w, mh, AS_MONO);
    struct ani *a = NULL;
    if (!mask)
        return;
    if (from->ani && (a = mem_alloc(sizeof *a)) != NULL) {
        *a = *from->ani;
        a->bits = mem_alloc((unsigned)a->frames * 256);
        if (a->bits)
            memcpy(a->bits, from->ani->bits, (unsigned)a->frames * 256);
        else {
            mem_free(a);
            a = NULL;
        }
    }
    icon_free(ic);
    ic->color = color ? gdi_share(color) : NULL;
    ic->mask = gdi_share(mask);
    ic->cbits = NULL;
    ic->w = from->w;
    ic->h = from->h;
    ic->ani = a;
    ic->hx = from->hx;
    ic->hy = from->hy;
    if (I(cur_cursor) == ic) {          /* the pointer has it now */
        cur_step = 0;
        cur_due = a ? (GetTickCount() + a->ms[0]) | 1 : 0;
        cursor_show(ic);
    }
}

EXPORT BOOL WINAPI SetSystemCursor(HCURSOR c, DWORD id)
{
    struct icon *from = stock_id(c) ? stock_icon(stock_id(c), 32) : I(c);
    if (!from || !((id >= 32512 && id <= 32516) || id == 32641 || (id >= 32649 && id <= 32651)))
        return FALSE;
    struct icon *ic = id == 32641 ? NULL : I(sys_cursor(id));
    if (ic && ic != from && from->cursor)     /* an icon has no pointer's shape: TRUE and no change */
        cursor_put(ic, from);
    return TRUE;
}

/* SPI_SETCURSORS */
void cursors_back(void)
{
    for (u32 i = 0; i < icon_tab.cap; i++) {
        struct icon *ic = &icons[i];
        if (!ic->used || !ic->cursor || !ic->shared || ic->inst != USER_INST)
            continue;
        HCURSOR own = load_image(USER_INST, MAKEINTRESOURCEA(ic->id), 32, 32, 0, 1);
        if (I(own)) {
            cursor_put(ic, I(own));
            I(own)->shared = 0;
            DestroyIcon(own);
        }
    }
}

/* the animated pointer's next step if it is time: how many ms until the
 * one after (INFINITE: the pointer is not animated) */
DWORD cursor_tick(void)
{
    if (fb_shown && !start_feedback()) {
        fb_shown = 0;                   /* the program is up: the arrow again */
        if (cur_cursor == fb_start)
            SetCursor(fb_arrow);
    }
    DWORD due = cur_due;
    if (!due)
        return INFINITE;
    struct icon *ic = I(cur_cursor);
    struct ani *a = ic ? ic->ani : NULL;
    if (!a) {
        cur_due = 0;
        return INFINITE;
    }
    DWORD now = GetTickCount();
    int left = (int)(due - now);
    if (left > 0)
        return (DWORD)left;
    int s = cur_step + 1 < a->steps ? cur_step + 1 : 0;
    cur_step = s;
    /* late by more than a step (nobody looked): from now, not catching up */
    cur_due = (left < -(int)a->ms[s] ? now + a->ms[s] : due + a->ms[s]) | 1;
    cursor_show(ic);
    return a->ms[s];
}

EXPORT HCURSOR WINAPI GetCursor(void) { return cur_cursor; }

/* masks of rows of ((w + 15) / 16) * 2 bytes, top down */
EXPORT HCURSOR WINAPI CreateCursor(HINSTANCE inst, int x, int y, int w, int h, const void *a, const void *b)
{
    if (w <= 0 || h <= 0 || !a || !b)
        return NULL;
    HBITMAP mask = CreateBitmap(w, h, 1, 1, a), color = CreateBitmap(w, h, 1, 1, b);
    ICONINFO ii = { FALSE, (DWORD)x, (DWORD)y, mask, color };
    HCURSOR r = CreateIconIndirect(&ii);
    DeleteObject(mask);
    DeleteObject(color);
    return r;
}

EXPORT BOOL WINAPI DestroyCursor(HCURSOR c) { return DestroyIcon(c); }
