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

/* a packed DIB (header, colours, bits) of size bytes to a bitmap. The
 * header is a BITMAPINFOHEADER, one of the longer ones, which start like
 * it, or OS/2's BITMAPCOREHEADER with 3-byte colours; it is not trusted:
 * the DIB may come from any file. */
static HBITMAP packed_dib(const void *dib, DWORD size, int dibsection)
{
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
    } else if (hs >= sizeof bi.h && hs <= size) {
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
    int rle = bi.h.biCompression == BI_RLE8 || bi.h.biCompression == BI_RLE4;
    if (rle && (!bi.h.biSizeImage || bi.h.biSizeImage > size - at))
        bi.h.biSizeImage = size - at;   /* where the decoder stops */
    BYTE *tmp;
    const BYTE *bits = padded(p + at, size - at, rle ? bi.h.biSizeImage : row * (DWORD)h, &tmp);
    if (!bits)
        return NULL;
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
    return b;
}

EXPORT HBITMAP WINAPI LoadBitmapA(HINSTANCE h, LPCSTR name)
{
    if (!h)
        return NULL;                    /* OBM_* system bitmaps: none yet */
    HRSRC r = FindResourceA(h, name, (LPCSTR)RT_BITMAP);
    const void *p = r ? LoadResource(h, r) : NULL;
    return p ? packed_dib(p, SizeofResource(h, r), 0) : NULL;
}

EXPORT HBITMAP WINAPI LoadBitmapW(HINSTANCE h, LPCWSTR name)
{
    HRSRC r = h ? FindResourceW(h, name, (LPCWSTR)RT_BITMAP) : NULL;
    const void *p = r ? LoadResource(h, r) : NULL;
    return p ? packed_dib(p, SizeofResource(h, r), 0) : NULL;
}

/* a whole file in memory (freed with mem_free) */
static BYTE *read_file(LPCSTR name, DWORD *size)
{
    HANDLE f = CreateFileA(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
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
/* cbits: a cursor's 32x32 AND and XOR masks for GDI32 (W98RW_GdiCursorShape);
 * ani: an animated cursor's steps (the icon itself is its first frame) */
#define ANI_MAX 64
struct ani {
    int steps, frames;
    u8 *bits;                           /* 256 bytes a frame */
    short hx[ANI_MAX], hy[ANI_MAX];     /* each frame's hot spot */
    u8 frame[ANI_MAX];                  /* each step's frame */
    WORD ms[ANI_MAX];                   /* and how long it shows */
};
struct icon { int used, shared, w, h, hx, hy, cursor; HBITMAP color, mask; HINSTANCE inst; u32 id; DWORD pid; u8 *cbits; struct ani *ani; };
#define MAX_ICONS 8192                  /* the handles are below 6A000h */
#define ICON_BASE 0x62000u
#define STOCK_BASE 0x61000u
static struct dyntab icon_tab = DYNTAB_INIT(struct icon, MAX_ICONS);
#define icons ((struct icon *)icon_tab.base)
static void ani_free(struct ani *a);
static HCURSOR ani_load(const BYTE *f, DWORD size);

static struct icon *I(HICON h)
{
    u32 i = ((u32)h - ICON_BASE) / 4;
    return (u32)h >= ICON_BASE && !((u32)h & 3) && i < icon_tab.cap && icons[i].used ? &icons[i] : NULL;
}
static int stock_id(HICON h) { return (u32)h >= STOCK_BASE && (u32)h < ICON_BASE ? 0x7000 + ((u32)h & 0xFFF) : 0; }

static HICON new_icon(HBITMAP color, HBITMAP mask, int w, int h, int cursor, int hx, int hy)
{
    u32 i = 0;
    while (i < icon_tab.cap && icons[i].used)
        i++;
    if (i < icon_tab.cap || dyntab_grow(&icon_tab, i + 1)) {
        struct icon x = { 1, 0, w, h, hx, hy, cursor, color, mask, NULL, 0, 0, NULL, NULL };
        icons[i] = x;
        return (HICON)(ICON_BASE + i * 4);
    }
    DeleteObject(color);
    DeleteObject(mask);
    return NULL;
}

EXPORT HICON WINAPI CreateIconFromResourceEx(PBYTE bits, DWORD size, BOOL icon, DWORD ver, int cx, int cy, UINT f)
{
    int hx = 0, hy = 0;
    if (!bits || size < 44)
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
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    memcpy(&bi, bh, bh->biSize + nc * 4);
    bi.h.biHeight = h;
    bi.h.biSizeImage = 0;
    struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } mi = { { sizeof(BITMAPINFOHEADER), w, h, 1, 1, BI_RGB, 0, 0, 0, 2, 0 },
                                                        { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } } };
    HDC dc = GetDC(NULL);
    HBITMAP color = CreateDIBitmap(dc, &bi.h, CBM_INIT, xorb, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
    HBITMAP mask = CreateDIBitmap(dc, &mi.h, CBM_INIT, andb, (BITMAPINFO *)&mi, DIB_RGB_COLORS);
    ReleaseDC(NULL, dc);
    if (!color || !mask) {
        DeleteObject(color);
        DeleteObject(mask);
        mem_free(tmp);
        return NULL;
    }
    HICON r = new_icon(color, mask, w, h, !icon, hx, hy);
    struct icon *ic = I(r);
    if (ic && !icon && (ic->cbits = mem_alloc(256))) {
        /* GDI32's pointer: 1 bit, 32x32 at most, top down; a colour
         * cursor's pixels are black or white by their brightness */
        int bpp = bh->biBitCount, xs = ((w * bpp + 31) / 32) * 4, as = ((w + 31) / 32) * 4;
        const RGBQUAD *pal = (const RGBQUAD *)(bits + bh->biSize);
        for (int y = 0; y < 32; y++)
            for (int x = 0; x < 32; x++) {
                u8 bit = (u8)(0x80 >> (x & 7));
                if (x >= w || y >= h) {
                    ic->cbits[y * 4 + x / 8] |= bit;
                    continue;
                }
                const BYTE *xr = xorb + (h - 1 - y) * xs, *ar = andb + (h - 1 - y) * as;
                int on;
                if (bpp == 1 || bpp == 4 || bpp == 8) {
                    int v = bpp == 1 ? (xr[x / 8] >> (7 - (x & 7))) & 1
                          : bpp == 4 ? (xr[x / 2] >> ((x & 1) ? 0 : 4)) & 15 : xr[x];
                    RGBQUAD c = v < nc ? pal[v] : (RGBQUAD){ 0, 0, 0, 0 };
                    on = c.rgbRed + c.rgbGreen + c.rgbBlue >= 384;
                } else {
                    const BYTE *p = xr + x * (bpp / 8);
                    on = bpp >= 24 ? p[0] + p[1] + p[2] >= 384 : (*(const WORD *)p & 0x7FFF) >= 0x4000;
                }
                if ((ar[x / 8] >> (7 - (x & 7))) & 1)
                    ic->cbits[y * 4 + x / 8] |= bit;
                if (on)
                    ic->cbits[128 + y * 4 + x / 8] |= bit;
            }
    }
    mem_free(tmp);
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

/* an icon from a module, shared: loading it twice gives the same handle */
static HICON load_image(HINSTANCE inst, LPCSTR name, int cx, int cy, int shared, int cursor);
static HICON load_icon(HINSTANCE inst, LPCSTR name, int cx, int cy, int shared)
{
    return load_image(inst, name, cx, cy, shared, 0);
}

/* an icon or a cursor from a module, shared: loading it twice gives the same handle */
static HICON load_image(HINSTANCE inst, LPCSTR name, int cx, int cy, int shared, int cursor)
{
    /* every program's EXE is at the same address: its icons are its own */
    DWORD pid = IS_PRIVATE(inst) ? ME() : 0;
    if (shared && IS_INTRESOURCE(name))
        for (u32 i = 0; i < icon_tab.cap; i++)
            if (icons[i].used && icons[i].shared && icons[i].inst == inst && icons[i].id == (u32)name &&
                icons[i].pid == pid && icons[i].cursor == cursor && icons[i].w == (cx ? cx : 32))
                return (HICON)(ICON_BASE + i * 4);
    HICON h = NULL;
    DWORD was = GetLastError();
    HRSRC r = cursor ? FindResourceA(inst, name, (LPCSTR)RT_ANICURSOR) : NULL;   /* an animated one first */
    if (cursor && !r)
        SetLastError(was);              /* that there is none is no error */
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
    if (ic && IS_INTRESOURCE(name)) {
        ic->shared = shared;
        ic->inst = inst;
        ic->id = (u32)name;
        ic->pid = pid;
    }
    return h;
}

/* the icons from a process's own modules go when it ends */
PROCESS_END void icons_end(DWORD pid)
{
    for (u32 i = 0; i < icon_tab.cap; i++)
        if (icons[i].used && icons[i].pid == pid) {
            DeleteObject(icons[i].color);
            DeleteObject(icons[i].mask);
            mem_free(icons[i].cbits);
            ani_free(icons[i].ani);
            icons[i].used = 0;
        }
}

/* the system icons (LoadIcon(NULL, IDI_*)) are USER32's own resources,
 * 32512 to 32517 as in Windows (user32.rc); loaded at first use, 32x32 and
 * 16x16. Without them the GDI drawings of draw_stock_icon stand in. */
static struct icon *stock_icon(int id, int size)
{
    static HINSTANCE user;
    if (!user)
        user = GetModuleHandleA("USER32.DLL");
    if (id < 0x7F00 || id > 0x7F05)
        id = 0x7F00;
    int s = size <= 16 ? 16 : 32;
    return I(load_icon(user, MAKEINTRESOURCEA(id), s, s, 1));
}

/* an icon loaded from a resource, again at another size: what Windows
 * draws on title bars and task buttons from a program's 32x32 icon. The
 * same icon if there is no better image (or the module is another
 * process's). */
static struct icon *icon_at_size(struct icon *ic, int cx, int cy)
{
    if (!ic->id || ic->cursor || (ic->w == cx && ic->h == cy) || (ic->pid && ic->pid != ME()))
        return ic;
    struct icon *o = I(load_icon(ic->inst, MAKEINTRESOURCEA(ic->id), cx, cy, 1));
    return o && o->w == cx ? o : ic;
}

/* RegisterClass: the small icon of a class that names only a big one */
HICON icon_small_of(HICON big)
{
    struct icon *ic = I(big);
    if (!ic)
        return big;                     /* a system icon: drawn at any size */
    struct icon *s = icon_at_size(ic, 16, 16);
    return s == ic ? big : (HICON)(ICON_BASE + (u32)(s - icons) * 4);
}

EXPORT HICON WINAPI LoadIconA(HINSTANCE h, LPCSTR name)
{
    if (!h)
        return (HICON)(STOCK_BASE + (IS_INTRESOURCE(name) ? (u32)name & 0xFFF : 0xF00));
    return load_icon(h, name, 32, 32, 1);
}

EXPORT HICON WINAPI LoadIconW(HINSTANCE h, LPCWSTR name)
{
    if (IS_INTRESOURCE(name))
        return LoadIconA(h, (LPCSTR)name);
    char a[64];
    int k = WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL);
    a[k ? k - 1 : 0] = 0;
    return LoadIconA(h, a);
}

/* a .ICO file: like a group, with file offsets instead of ids */
static HICON ico_file(LPCSTR name, int cx, int cy)
{
    DWORD size;
    BYTE *f = read_file(name, &size);
    if (!f)
        return NULL;
    HICON h = NULL;
    const WORD *d = (const WORD *)f;
    if (size >= 6 && d[1] == 1 && 6u + d[2] * 16u <= size) {
        /* rewrite the 16-byte entries as 14-byte group entries numbered 0.. */
        BYTE *g = mem_alloc(6 + d[2] * 14);
        memcpy(g, f, 6);
        for (int i = 0; i < d[2]; i++) {
            memcpy(g + 6 + i * 14, f + 6 + i * 16, 12);
            *(WORD *)(g + 6 + i * 14 + 12) = (WORD)i;
        }
        int i = LookupIconIdFromDirectoryEx(g, TRUE, cx, cy, 0);
        mem_free(g);
        if (i >= 0) {
            DWORD len = *(DWORD *)(f + 6 + i * 16 + 8), off = *(DWORD *)(f + 6 + i * 16 + 12);
            if (off < size && len <= size - off)
                h = CreateIconFromResourceEx(f + off, len, TRUE, 0x30000, cx, cy, 0);
        }
    }
    mem_free(f);
    return h;
}

static HCURSOR cur_file(LPCSTR name);

EXPORT HANDLE WINAPI LoadImageA(HINSTANCE h, LPCSTR name, UINT type, int cx, int cy, UINT f)
{
    if (f & LR_LOADFROMFILE)
        file_ahead(DLL_WAITS(), name, 0, AHEAD_WHOLE);
    if (type == IMAGE_BITMAP) {
        if (!(f & LR_LOADFROMFILE)) {
            HRSRC r = h ? FindResourceA(h, name, (LPCSTR)RT_BITMAP) : NULL;
            const void *p = r ? LoadResource(h, r) : NULL;
            return p ? packed_dib(p, SizeofResource(h, r), (f & LR_CREATEDIBSECTION) != 0) : NULL;
        }
        DWORD size;
        BYTE *p = read_file(name, &size);
        HBITMAP b = NULL;
        if (p && size > 14 && p[0] == 'B' && p[1] == 'M')
            b = packed_dib(p + 14, size - 14, (f & LR_CREATEDIBSECTION) != 0);
        mem_free(p);
        return b;
    }
    if (type == IMAGE_ICON) {
        if ((f & LR_DEFAULTSIZE) && !cx) cx = 32;
        if ((f & LR_DEFAULTSIZE) && !cy) cy = 32;
        if (f & LR_LOADFROMFILE)
            return ico_file(name, cx, cy);
        if (!h)
            return LoadIconA(NULL, name);
        return load_icon(h, name, cx ? cx : 32, cy ? cy : 32, (f & LR_SHARED) != 0);
    }
    if (type == IMAGE_CURSOR) {
        if (f & LR_LOADFROMFILE)
            return cur_file(name);
        return LoadCursorA(h, name);
    }
    return NULL;
}

EXPORT HANDLE WINAPI LoadImageW(HINSTANCE h, LPCWSTR name, UINT type, int cx, int cy, UINT f)
{
    if (IS_INTRESOURCE(name))
        return LoadImageA(h, (LPCSTR)name, type, cx, cy, f);
    char a[260];
    int k = WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL);
    a[k ? k - 1 : 0] = 0;
    return LoadImageA(h, a, type, cx, cy, f);
}

/* a copy of part of a bitmap in the screen format */
static HBITMAP copy_part(HBITMAP src, int y, int w, int h)
{
    HDC dc = GetDC(NULL), s = CreateCompatibleDC(dc), d = CreateCompatibleDC(dc);
    HBITMAP b = CreateCompatibleBitmap(dc, w, h);
    HGDIOBJ os = SelectObject(s, src), od = SelectObject(d, b);
    BitBlt(d, 0, 0, w, h, s, 0, y, SRCCOPY);
    SelectObject(s, os);
    SelectObject(d, od);
    DeleteDC(s);
    DeleteDC(d);
    ReleaseDC(NULL, dc);
    return b;
}

EXPORT HICON WINAPI CreateIconIndirect(ICONINFO *ii)
{
    BITMAP bm;
    if (!ii || !ii->hbmMask || !GetObjectA(ii->hbmMask, sizeof bm, &bm))
        return NULL;
    int w = bm.bmWidth, h = ii->hbmColor ? bm.bmHeight : bm.bmHeight / 2;
    HBITMAP color = ii->hbmColor ? copy_part(ii->hbmColor, 0, w, h) : copy_part(ii->hbmMask, h, w, h);
    HBITMAP mask = copy_part(ii->hbmMask, 0, w, h);
    return new_icon(color, mask, w, h, !ii->fIcon, ii->xHotspot, ii->yHotspot);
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
    struct icon *ic = I(h);
    if (!ic)
        return h;
    return new_icon(copy_part(ic->color, 0, ic->w, ic->h), copy_part(ic->mask, 0, ic->w, ic->h), ic->w, ic->h,
                    ic->cursor, ic->hx, ic->hy);
}

EXPORT BOOL WINAPI DestroyIcon(HICON h)
{
    struct icon *ic = I(h);
    if (!ic)
        return stock_id(h) != 0;
    if (ic->shared)
        return TRUE;                    /* LoadIcon's icons live as long as the program */
    DeleteObject(ic->color);
    DeleteObject(ic->mask);
    mem_free(ic->cbits);
    ani_free(ic->ani);
    ic->used = 0;
    return TRUE;
}

EXPORT BOOL WINAPI GetIconInfo(HICON h, ICONINFO *ii)
{
    struct icon *ic = I(h);
    memset(ii, 0, sizeof *ii);
    ii->fIcon = TRUE;
    if (!ic && stock_id(h))
        ic = stock_icon(stock_id(h), 32);
    if (!ic)
        return stock_id(h) != 0;
    ii->fIcon = !ic->cursor;
    ii->xHotspot = ic->cursor ? (DWORD)ic->hx : (DWORD)ic->w / 2;
    ii->yHotspot = ic->cursor ? (DWORD)ic->hy : (DWORD)ic->h / 2;
    ii->hbmColor = copy_part(ic->color, 0, ic->w, ic->h);
    ii->hbmMask = copy_part(ic->mask, 0, ic->w, ic->h);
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
    if (ic && (cx != w || cy != ht)) {
        ic = icon_at_size(ic, cx, cy);
        w = ic->w, ht = ic->h;
    }
    if (!(f & DI_NORMAL))
        f |= DI_NORMAL;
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
        HMODULE g = GetModuleHandleA("GDI32.DLL");
        draw_icon = g ? (void *)GetProcAddress(g, "W98RW_GdiDrawIcon") : NULL;
    }
    if (ic && !off && (f & DI_NORMAL) == DI_NORMAL && cx == w && cy == ht && draw_icon &&
        draw_icon(tgt, tx, ty, ic->color, ic->mask))
        return TRUE;
    if (ic) {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, ic->mask);
        /* made smaller it loses lines; the DC's own way (ANDed together) is for text */
        int mode = SetStretchBltMode(tgt, COLORONCOLOR);
        if (f & DI_MASK)
            StretchBlt(tgt, tx, ty, cx, cy, m, 0, 0, w, ht, (f & DI_IMAGE) ? SRCAND : SRCCOPY);
        SelectObject(m, ic->color);
        if (f & DI_IMAGE)
            StretchBlt(tgt, tx, ty, cx, cy, m, 0, 0, w, ht, (f & DI_MASK) ? SRCINVERT : SRCCOPY);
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

EXPORT_TURN BOOL WINAPI DrawIcon(HDC dc, int x, int y, HICON h)
{
    USER_TURN;
    return DrawIconEx(dc, x, y, h, 0, 0, 0, NULL, DI_NORMAL);
}

EXPORT HANDLE WINAPI CopyImage(HANDLE h, UINT type, int cx, int cy, UINT f)
{
    if (type == IMAGE_ICON || type == IMAGE_CURSOR) {
        /* at another size: the resource's image of that size when the
         * icon came from one (this process's module), else the same image */
        struct icon *ic = I(h);
        if (ic && cx > 0 && cy > 0 && (cx != ic->w || cy != ic->h))
            h = (HICON)(ICON_BASE + (u32)(icon_at_size(ic, cx, cy) - icons) * 4);
        return CopyIcon(h);
    }
    if (type == IMAGE_BITMAP) {
        BITMAP bm;
        if (!GetObjectA(h, sizeof bm, &bm))
            return NULL;
        return copy_part(h, 0, bm.bmWidth, bm.bmHeight);
    }
    return NULL;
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
 * Windows gives them; an unknown one gives the arrow */
static HCURSOR sys_cursor(u32 id)
{
    static HINSTANCE user;
    if (!user)
        user = GetModuleHandleA("USER32.DLL");
    HCURSOR h = load_image(user, MAKEINTRESOURCEA(id), 32, 32, 1, 1);
    return h ? h : id != 32512 ? load_image(user, MAKEINTRESOURCEA(32512), 32, 32, 1, 1) : NULL;
}

EXPORT HCURSOR WINAPI LoadCursorA(HINSTANCE h, LPCSTR name)
{
    if (!h)
        return sys_cursor(IS_INTRESOURCE(name) ? (u32)name & 0xFFFF : 32512);
    HCURSOR c = load_image(h, name, 32, 32, 1, 1);
    return c ? c : sys_cursor(32512);   /* as before: programs get at least the arrow */
}

EXPORT HCURSOR WINAPI LoadCursorW(HINSTANCE h, LPCWSTR name)
{
    if (IS_INTRESOURCE(name))
        return LoadCursorA(h, (LPCSTR)name);
    char a[64];
    int k = WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL);
    a[k ? k - 1 : 0] = 0;
    return LoadCursorA(h, a);
}

/* a cursor from the bytes of a .CUR file (or a .ICO one: hot spot 0, 0) */
static HCURSOR cur_data(const BYTE *c, DWORD size)
{
    const WORD *d = (const WORD *)c;
    if (!c || size < 22 || (d[1] != 1 && d[1] != 2) || !d[2])
        return NULL;
    /* the first image; the hotspot is in the entry, ahead of the bits in a resource */
    DWORD len = *(DWORD *)(c + 14), off = *(DWORD *)(c + 18);
    BYTE *r = off < size && len <= size - off ? mem_alloc(len + 4) : NULL;
    if (!r)
        return NULL;
    *(WORD *)r = d[1] == 2 ? *(WORD *)(c + 10) : 0;
    *(WORD *)(r + 2) = d[1] == 2 ? *(WORD *)(c + 12) : 0;
    memcpy(r + 4, c + off, len);
    HCURSOR h = CreateIconFromResourceEx(r, len + 4, FALSE, 0x30000, 0, 0, 0);
    mem_free(r);
    return h;
}

static void ani_free(struct ani *a)
{
    if (a) {
        mem_free(a->bits);
        mem_free(a);
    }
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
        HCURSOR h = cur_data(fr[i], flen[i]);
        struct icon *ic = I(h);
        ok[i] = ic && ic->cbits && a->bits;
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
static HCURSOR cur_file(LPCSTR name)
{
    DWORD size;
    BYTE *f = read_file(name, &size);
    if (!f)
        return NULL;
    HCURSOR h = size >= 12 && !memcmp(f, "RIFF", 4) ? ani_load(f, size) : cur_data(f, size);
    mem_free(f);
    return h;
}

EXPORT HCURSOR WINAPI LoadCursorFromFileA(LPCSTR name) { return cur_file(name); }

/* the pointer, for every process (USER32 is one copy): GDI32 draws it.
 * An animated one moves to its next step whenever a thread looks for
 * messages (cursor_tick, from msg.c) and its time has come. */
static HCURSOR cur_cursor;
static int cur_none, cur_step;
static DWORD cur_due;

static void cursor_show(struct icon *ic)
{
    if (!gdi_cursor_shape)
        return;
    struct ani *a = ic ? ic->ani : NULL;
    if (a) {
        int k = a->frame[cur_step];
        gdi_cursor_shape(a->bits + k * 256, a->bits + k * 256 + 128, a->hx[k], a->hy[k]);
    } else if (ic && ic->cbits)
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
    HBITMAP color = copy_part(from->color, 0, from->w, from->h), mask = copy_part(from->mask, 0, from->w, from->h);
    u8 *bits = from->cbits ? mem_alloc(256) : NULL;
    struct ani *a = NULL;
    if (bits)
        memcpy(bits, from->cbits, 256);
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
    DeleteObject(ic->color);
    DeleteObject(ic->mask);
    mem_free(ic->cbits);
    ani_free(ic->ani);
    ic->color = color;
    ic->mask = mask;
    ic->cbits = bits;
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
    if (ic && ic != from && (from->cbits || from->ani))     /* an icon has no pointer's shape: TRUE and no change */
        cursor_put(ic, from);
    return TRUE;
}

/* SPI_SETCURSORS */
void cursors_back(void)
{
    HINSTANCE user = GetModuleHandleA("USER32.DLL");
    for (int i = 0; i < MAX_ICONS; i++) {
        struct icon *ic = &icons[i];
        if (!ic->used || !ic->cursor || !ic->shared || ic->inst != user)
            continue;
        HCURSOR own = load_image(user, MAKEINTRESOURCEA(ic->id), 32, 32, 0, 1);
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
    struct icon *ic = I(r);
    if (ic && (ic->cbits = mem_alloc(256))) {
        int stride = ((w + 15) / 16) * 2;
        for (int yy = 0; yy < 32; yy++)
            for (int xx = 0; xx < 32; xx++) {
                u8 bit = (u8)(0x80 >> (xx & 7));
                int in = xx < w && yy < h;
                if (!in || ((const u8 *)a)[yy * stride + xx / 8] & bit)
                    ic->cbits[yy * 4 + xx / 8] |= bit;
                if (in && ((const u8 *)b)[yy * stride + xx / 8] & bit)
                    ic->cbits[128 + yy * 4 + xx / 8] |= bit;
            }
    }
    return r;
}

EXPORT BOOL WINAPI DestroyCursor(HCURSOR c) { return c == cur_cursor ? FALSE : DestroyIcon(c); }
