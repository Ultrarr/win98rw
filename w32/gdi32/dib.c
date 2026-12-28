/* GDI32.DLL for win98rw: bitmaps, DIB sections and device-independent
 * bitmap transfers (SetDIBitsToDevice, StretchDIBits, Get/SetDIBits).
 * Device-dependent bitmaps are kept like DIBs (rows padded to 4 bytes);
 * Get/SetBitmapBits convert to the 2-byte padding Windows uses for them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "../lib/ahead.h"

#define SHARED_ARENA 0x08000000u       /* VirtualAlloc: every process sees it */
#define SURF_PAGES 2                    /* surf.owned: bits from VirtualAlloc */

static const RGBQUAD vga16[16] = {
    {0, 0, 0, 0}, {0, 0, 128, 0}, {0, 128, 0, 0}, {0, 128, 128, 0}, {128, 0, 0, 0}, {128, 0, 128, 0},
    {128, 128, 0, 0}, {192, 192, 192, 0}, {128, 128, 128, 0}, {0, 0, 255, 0}, {0, 255, 0, 0},
    {0, 255, 255, 0}, {255, 0, 0, 0}, {255, 0, 255, 0}, {255, 255, 0, 0}, {255, 255, 255, 0},
};

/* A DIB section's bits come in whole pages, as Windows gives them (memory of
 * its own): a program that writes a little past the end of its DIB, as
 * Wine's tests do, writes into the rest of its page and not into the heap.
 * Large ones have pages of their own, each of which the kernel clears when it
 * is first touched. */
#define SECTION_OWN 0x80000u            /* our choice: from so many bytes on, 4 ms to clear on a 486 */
static u8 *section_bits(u32 len, int *owned)
{
    len = (len + 0xFFF) & ~0xFFFu;
    if (len < SECTION_OWN)
        return mem_alloc(len);
    *owned = SURF_PAGES;
    return VirtualAlloc(NULL, len, MEM_COMMIT | SHARED_ARENA, PAGE_READWRITE);
}

void surf_colors(struct surf *s)
{
    static u32 last;
    if (!++last)
        last++;
    s->table = last;
}

/* Before a call of the program's makes a bitmap: memory for it */
static void bits_room(int wait, int w, int h, int bpp)
{
    if (w > 0 && h > 0 && w <= 16384 && h <= 16384)
        room_ahead(wait, (DWORD)(dib_pitch(w, bpp) * h));
}

/* fill: what its bits are at first */
enum { BITS_CLEAR, BITS_RAW, BITS_SECTION };
static struct surf *surf_make(int w, int h, int bpp, const RGBQUAD *pal, int npal, int fill)
{
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return NULL;
    struct surf *s = mem_alloc(sizeof *s);
    if (!s)
        return NULL;
    own_forget();
    s->w = w; s->h = h; s->bpp = bpp;
    s->pitch = dib_pitch(w, bpp);
    u32 len = (u32)(s->pitch * h);
    s->owned = 1;
    s->bits = fill == BITS_SECTION ? section_bits(len, &s->owned) : fill == BITS_RAW ? mem_alloc_raw(len) : mem_alloc(len);
    if (!s->bits) {
        mem_free(s);
        return NULL;
    }
    SET_MASKS(s, bpp == 16 ? 15 : bpp);
    if (bpp <= 8) {
        if (pal) {
            s->npal = npal;
            memcpy(s->pal, pal, (unsigned)npal * sizeof *pal);
        } else if (bpp == 1) {
            s->npal = 2;
            s->pal[1].rgbRed = s->pal[1].rgbGreen = s->pal[1].rgbBlue = 255;
        } else if (bpp == 4) {
            s->npal = 16;
            memcpy(s->pal, vga16, sizeof vga16);
        } else {
            s->npal = 256;
            s->pal_is_screen = 1;
        }
        surf_colors(s);
    }
    return s;
}

struct surf *surf_new(int w, int h, int bpp, const RGBQUAD *pal, int npal)
{
    return surf_make(w, h, bpp, pal, npal, BITS_CLEAR);
}

void surf_free(struct surf *s)
{
    if (!s || s == &screen)
        return;
    drv_dev_forget(s);
    u8 *bits = s->pitch < 0 ? s->bits + (s->h - 1) * s->pitch : s->bits;
    if (s->owned == SURF_PAGES)
        VirtualFree(bits, 0, MEM_RELEASE);
    else if (s->owned)
        mem_free(bits);
    mem_free(s);
}

/* describe DIB bits as a surface (no copy) */
int surf_from_bmi(struct surf *s, const BITMAPINFO *bmi, const void *bits, UINT usage, struct dc *d)
{
    const BITMAPINFOHEADER *h = &bmi->bmiHeader;
    memset(s, 0, sizeof *s);
    own_forget();
    const BITMAPCOREHEADER *core = h->biSize == sizeof *core ? (const void *)h : NULL;
    const int w = core ? core->bcWidth : h->biWidth, ht = core ? core->bcHeight : h->biHeight;
    s->bpp = core ? core->bcBitCount : h->biBitCount;
    if (w <= 0 || !ht || (!core && h->biCompression != BI_RGB && h->biCompression != BI_BITFIELDS))
        return 0;
    if (s->bpp != 1 && s->bpp != 4 && s->bpp != 8 && s->bpp != 16 && s->bpp != 24 && s->bpp != 32)
        return 0;
    s->w = w;
    s->h = ht < 0 ? -ht : ht;
    int pitch = dib_pitch(w, s->bpp);
    if (ht < 0) {
        s->pitch = pitch;
        s->bits = (u8 *)bits;
    } else {
        s->pitch = -pitch;
        s->bits = (u8 *)bits + (s->h - 1) * pitch;
    }
    const u8 *ct = (const u8 *)h + h->biSize;
    s->plain = s->bpp == 1;
    if (s->bpp <= 8) {
        int n = !core && h->biClrUsed ? (int)h->biClrUsed : 1 << s->bpp;
        if (n > 256) n = 256;
        s->npal = n;
        for (int i = 0; i < n; i++) {
            if (usage == DIB_PAL_COLORS) {
                u16 idx = ((const u16 *)ct)[i];
                struct gobj *o = d ? obj_get(d->pal, O_PAL) : NULL;
                if (o && idx < o->u.pal->n)
                    s->pal[i] = pe_quad(o->u.pal->e[idx]);
            } else if (core)
                s->pal[i] = (RGBQUAD){ ct[i * 3], ct[i * 3 + 1], ct[i * 3 + 2], 0 };
            else
                s->pal[i] = ((const RGBQUAD *)ct)[i];
        }
    } else {
        SET_MASKS(s, s->bpp == 16 ? 15 : s->bpp);
        if (s->bpp == 16 && h->biCompression == BI_BITFIELDS) {
            const u32 *m = (const u32 *)(h + 1);        /* in a larger header too */
            s->rmask = m[0]; s->gmask = m[1]; s->bmask = m[2];
        }
    }
    return 1;
}

/* The pixels Windows 98 SE knows by masks: 5:5:5 and 5:6:5 of 16 bits, 8:8:8
 * of 32. Any other DIB is refused, by what draws one too. */
static int dib_known(const BITMAPINFO *bmi)
{
    const BITMAPINFOHEADER *h = &bmi->bmiHeader;
    if (h->biSize < sizeof *h || h->biCompression != BI_BITFIELDS)
        return 1;
    const u32 *m = (const u32 *)(h + 1);
    if (h->biBitCount == 32)
        return m[0] == 0xFF0000 && m[1] == 0xFF00 && m[2] == 0xFF;
    return h->biBitCount == 16 && m[2] == 0x1F && ((m[0] == 0x7C00 && m[1] == 0x3E0) || (m[0] == 0xF800 && m[1] == 0x7E0));
}

static HBITMAP bmp_handle(struct surf *s)
{
    if (!s)
        return NULL;
    HGDIOBJ h = obj_new(O_BITMAP);
    if (!h) {
        surf_free(s);
        return NULL;
    }
    obj_get(h, 0)->u.bmp = s;
    return h;
}

static struct surf *bmp(HBITMAP h)
{
    struct gobj *o = obj_get(h, O_BITMAP);
    return o ? o->u.bmp : NULL;
}

/* Windows pads device-dependent bitmap rows to 2 bytes */
static void ddb_copy(struct surf *s, void *buf, LONG n, int to_surf)
{
    int wb = ((s->w * s->bpp + 15) / 16) * 2;
    u8 *b = buf;
    drv_leave(s);
    s->drawn += (u32)to_surf;
    for (int y = 0; y < s->h && (y + 1) * wb <= n; y++) {
        if (to_surf)
            memcpy(s->bits + y * s->pitch, b + y * wb, (unsigned)wb);
        else
            memcpy(b + y * wb, s->bits + y * s->pitch, (unsigned)wb);
    }
}

EXPORT_TURN HBITMAP WINAPI CreateBitmap(int w, int h, UINT planes, UINT bpp, const void *bits)
{
    GDI_TURN;
    disp_init();
    if (planes != 1 || (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32))
        bpp = bpp > 1 ? 8 : 1;
    if (!w || !h) { w = 1; h = 1; bpp = 1; }
    bits_room(turn_, iabs(w), iabs(h), (int)bpp);
    struct surf *s = surf_new(iabs(w), iabs(h), (int)bpp, NULL, 0);
    if (s && bpp == 16 && screen.bpp == 16) {   /* a device bitmap: the screen's format */
        s->rmask = screen.rmask; s->gmask = screen.gmask; s->bmask = screen.bmask;
    }
    if (s && bits)
        ddb_copy(s, (void *)bits, 0x7FFFFFFF, 1);
    return bmp_handle(s);
}

EXPORT HBITMAP WINAPI CreateBitmapIndirect(const BITMAP *b)
{
    return CreateBitmap(b->bmWidth, b->bmHeight, b->bmPlanes, b->bmBitsPixel, b->bmBits);
}

EXPORT_TURN HBITMAP WINAPI CreateCompatibleBitmap(HDC h, int w, int ht)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || MF_IS_WMF(d))
        return NULL;
    if (!w || !ht)
        return CreateBitmap(1, 1, 1, 1, NULL);
    bits_room(turn_, iabs(w), iabs(ht), d->s->bpp);
    if (!(d = dc_get(h)))               /* others have run */
        return NULL;
    struct surf *s = d->s;
    if (d->def_bitmap && s->bpp == 1)
        return CreateBitmap(w, ht, 1, 1, NULL);
    struct surf *n = surf_new(iabs(w), iabs(ht), s->bpp, s->pal_is_screen ? NULL : s->pal, s->npal);
    if (n && s->bpp == 16) { n->rmask = s->rmask; n->gmask = s->gmask; n->bmask = s->bmask; }
    return bmp_handle(n);
}
EXPORT HBITMAP WINAPI CreateDiscardableBitmap(HDC h, int w, int ht) { return CreateCompatibleBitmap(h, w, ht); }

EXPORT_TURN LONG WINAPI GetBitmapBits(HBITMAP h, LONG n, void *b)
{
    GDI_TURN;
    struct surf *s = bmp(h);
    if (!s)
        return 0;
    int wb = ((s->w * s->bpp + 15) / 16) * 2;
    if (!b)
        return wb * s->h;
    ddb_copy(s, b, n, 0);
    return imin(n, wb * s->h);
}

EXPORT_TURN LONG WINAPI SetBitmapBits(HBITMAP h, DWORD n, const void *b)
{
    GDI_TURN;
    struct surf *s = bmp(h);
    if (!s || !b)
        return 0;
    ddb_copy(s, (void *)b, (LONG)n, 1);
    return (LONG)n;
}

EXPORT BOOL WINAPI GetBitmapDimensionEx(HBITMAP h, SIZE *s) { s->cx = s->cy = 0; return bmp(h) != NULL; }
EXPORT BOOL WINAPI SetBitmapDimensionEx(HBITMAP h, int x, int y, SIZE *s) { if (s) s->cx = s->cy = 0; return bmp(h) != NULL; }

EXPORT_TURN HBITMAP WINAPI CreateDIBSection(HDC h, const BITMAPINFO *bmi, UINT usage, void **bits, HANDLE sec, DWORD off)
{
    GDI_TURN;
    disp_init();
    struct surf t;
    u8 dummy[4];
    if (bits)
        *bits = NULL;
    if (!bmi || !dib_known(bmi) || !surf_from_bmi(&t, bmi, dummy, usage, dc_get(h)))
        return NULL;
    bits_room(turn_, t.w, t.h, t.bpp);
    struct surf *s = surf_make(t.w, t.h, t.bpp, t.bpp <= 8 ? t.pal : NULL, t.npal, BITS_SECTION);
    if (!s)
        return NULL;
    s->is_dib = 1;
    s->plain = t.plain;
    s->rmask = t.rmask; s->gmask = t.gmask; s->bmask = t.bmask;
    s->bih = bmi->bmiHeader;
    s->bih.biSizeImage = (DWORD)(s->pitch * s->h);
    /* GetObject names the colours the table has, not the 0 that stands for
     * all of them: Age of Empires' setup fills as many palette indices of
     * its next DIB section */
    s->bih.biClrUsed = s->bpp <= 8 ? (DWORD)(t.npal ? t.npal : 1 << s->bpp) : 0;
    s->section = sec;
    if (bmi->bmiHeader.biHeight > 0) {      /* bottom-up: the first row in memory is the bottom */
        s->bits += (s->h - 1) * s->pitch;
        s->pitch = -s->pitch;
    }
    HBITMAP result = bmp_handle(s);    /* frees the surface on failure */
    if (result && bits)
        *bits = s->pitch < 0 ? s->bits + (s->h - 1) * s->pitch : s->bits;
    return result;
}

/* The colours of the DC's bitmap. Windows answers only for a DIB
 * section; for a screen-compatible bitmap we give the hardware palette
 * (our choice): Winamp builds its palette with this call from the
 * bitmaps it loaded and would otherwise realize what was on its stack. */
EXPORT UINT WINAPI GetDIBColorTable(HDC h, UINT first, UINT n, RGBQUAD *c)
{
    struct dc *d = dc_get(h);
    if (!d || !c || d->s->bpp > 8 || d->s->is_screen)
        return 0;
    const RGBQUAD *p = d->s->pal_is_screen ? screen_pal : d->s->pal;
    UINT k = 0;
    for (; k < n && first + k < (UINT)d->s->npal; k++)
        c[k] = p[first + k];
    return k;
}

EXPORT UINT WINAPI SetDIBColorTable(HDC h, UINT first, UINT n, const RGBQUAD *c)
{
    struct dc *d = dc_get(h);
    if (!d || !d->s->is_dib || d->s->bpp > 8)
        return 0;
    UINT k = 0;
    for (; k < n && first + k < (UINT)d->s->npal; k++)
        d->s->pal[first + k] = c[k];
    surf_colors(d->s);
    own_forget();
    return k;
}

/* rows start..start+lines of the DIB onto (x, y, w, h) of the DC */
EXPORT_TURN int WINAPI StretchDIBits(HDC h, int x, int y, int w, int ht, int sx, int sy, int sw, int sh,
                                     const void *bits, const BITMAPINFO *bmi, UINT usage, DWORD rop)
{
    GDI_TURN;
    struct dc *md = dc_get(h);
    if (md && md->mf) {
        mf_stretchdib(md, x, y, w, ht, sx, sy, sw, sh, bits, bmi, usage, rop);
        return MF_QUIET(md, int, StretchDIBits(h, x, y, w, ht, sx, sy, sw, sh, bits, bmi, usage, rop));
    }
    if (rle_is(bmi)) {
        struct rle_dib r;
        int n = rle_expand(&r, bmi, bits, usage) ? StretchDIBits(h, x, y, w, ht, sx, sy, sw, sh, r.bits, (BITMAPINFO *)&r.bi, usage, rop) : 0;
        rle_free(&r);
        return n;
    }
    struct part part = { 0 };
    do {
        struct dc *d = dc_get(h);
        struct surf s;
        if (!d || !bits || !bmi || !dib_known(bmi) || !surf_from_bmi(&s, bmi, bits, usage, d))
            return 0;
        int X = lx(d, x), Y = ly(d, y);
        stretch_blit(d, X, Y, lx(d, x + w) - X, ly(d, y + ht) - Y, &s, NULL, sx, sy, sw, sh, rop, turn_ ? &part : NULL);
    } while (part.more && part_turn(&part, h, NULL, NULL));
    return sh;
}

/* What SetDIBitsToDevice draws of a DIB, as Windows 98 SE
 * (docs/cleanroom/dib-rows.md). Scan lines count from the bottom of the
 * picture, of a top-down DIB too. */
struct dib_part {
    int n;                      /* rows, not more than 0: none */
    int y;                      /* the first one's place below the call's y */
    int top;                    /* the first one in the DIB, from the top, whose memory starts at bits */
};
#define SCANS_MAX 0x1FFFFFFF    /* sums of three stay in an int */

static inline int scans(DWORD n) { return n > SCANS_MAX ? SCANS_MAX : (int)n; }

static inline struct dib_part dib_part(int full, int sy, DWORD ht, UINT start, UINT lines)
{
    struct dib_part p = { 0 };
    if ((ht | start | lines) > SCANS_MAX) {
        ht = (DWORD)scans(ht);
        start = (UINT)scans(start);
        lines = (UINT)scans(lines);
    }
    if ((u32)sy + SCANS_MAX > 2 * SCANS_MAX)
        return p;
    if (start && (int)start > sy) {     /* a band: its place is that in the whole picture */
        p.n = imin((int)lines, (int)ht);
        p.top = full - p.n;
        p.y = p.top - (int)start;
    } else {
        p.n = imin((int)ht, (int)(start + lines) - sy);
        p.top = full - sy - p.n + (int)start;
    }
    return p;
}

/* Of a top-down DIB these rows can lie behind the lines given. Windows 98 SE
 * reads them there too, and draws nothing if it cannot. */
static inline int dib_part_readable(const struct surf *s, const struct dib_part *p, UINT lines, const void *bits)
{
    if (s->pitch < 0 || (UINT)(p->top + p->n) <= lines)
        return 1;
    int from = imax(p->top, scans(lines)), to = imin(p->top + p->n, s->h);
    return from >= to || !IsBadReadPtr((const u8 *)bits + from * s->pitch, (UINT)((to - from) * s->pitch));
}

/* The answer is the rows of the part. For a bottom-up DIB on the screen it
 * is the height of the DIB, or 0 if the last visible rectangle of the part
 * has nothing of it. */
static int dib_part_answer(struct dc *d, int x, int y, int w, int sx, const struct surf *s, const struct dib_part *p)
{
    int n = p->n;
    if (!d->s->is_screen || s->pitch > 0)
        return n;
    const RECT *v = d->eff.r;
    if (d->eff.n == 1 && x >= v->left && y >= v->top && x < v->right && y < v->bottom && (u32)sx < (u32)s->w && (u32)p->top < (u32)s->h && w > 0)
        return s->h;                    /* the first pixel is seen */
    RECT part, dib, r;
    rc_set(&part, x, y, x + w, y + n);
    rc_set(&dib, x - sx, y - p->top, x - sx + s->w, y - p->top + s->h);
    for (int i = 0; i < d->eff.n; i++)
        if (rc_and(&r, &d->eff.r[i], &part))
            n = rc_and(&r, &r, &dib) ? s->h : 0;
    return n;
}

EXPORT_TURN int WINAPI SetDIBitsToDevice(HDC h, int x, int y, DWORD w, DWORD ht, int sx, int sy, UINT start, UINT lines,
                                         const void *bits, const BITMAPINFO *bmi, UINT usage)
{
    GDI_TURN;
    struct dc *md = dc_get(h);
    /* A short top-down band can draw rows beyond the first 'lines'
     * in memory. Store those rows in the WMF, as for an EMF below. */
    int wmf = md && md->mf && MF_IS_WMF(md);
    if (wmf && bmi && bits && (bmi->bmiHeader.biSize < sizeof(BITMAPINFOHEADER) ||
        bmi->bmiHeader.biSize > sizeof(BITMAPV5HEADER) || bmi->bmiHeader.biHeight >= 0 ||
        lines >= 0u - (u32)bmi->bmiHeader.biHeight || rle_is(bmi))) {
        mf_dibtodev(md, x, y, (int)w, (int)ht, sx, sy, start, lines, bits, bmi, usage);
        return (int)lines;
    }
    if (md && md->mf && bmi && bits && bmi->bmiHeader.biSize >= sizeof(BITMAPINFOHEADER) &&
        bmi->bmiHeader.biSize <= sizeof(BITMAPV5HEADER) && !rle_is(bmi)) {
        /* Record only the rows that are drawn, as a self-contained DIB. */
        struct { BITMAPV5HEADER h; RGBQUAD c[259]; } b;
        const BITMAPINFOHEADER *bh = &bmi->bmiHeader;
        u32 hs = bh->biSize, nc = bh->biClrUsed ? bh->biClrUsed : bh->biBitCount <= 8 ? 1u << bh->biBitCount : 0;
        u32 tail = (nc > 256 ? 256 : nc) * (usage == DIB_PAL_COLORS ? 2 : 4) + (bh->biCompression == BI_BITFIELDS ? 12 : 0);
        struct surf s;
        if (!surf_from_bmi(&s, bmi, bits, usage, md))
            return 0;
        struct dib_part p = dib_part(s.h, sy, ht, start, lines);
        int top = imax(p.top, 0), n = imin(p.top + p.n, s.h) - top;
        if (n > 0 && dib_part_readable(&s, &p, lines, bits)) {
            memcpy(&b, bmi, hs);
            memcpy((u8 *)&b + hs, (const u8 *)bmi + hs, tail);
            b.h.bV5Height = s.pitch < 0 ? n : -n;
            b.h.bV5SizeImage = 0;
            int dest = y + p.y + top - p.top;
            const u8 *rows = s.bits + (s.pitch < 0 ? top + n - 1 : top) * s.pitch;
            if (wmf)
                mf_dibtodev(md, x, dest, (int)w, n, sx, 0, 0, (UINT)n, rows, (BITMAPINFO *)&b, usage);
            else
                mf_stretchdib(md, x, dest, (int)w, n, sx, 0, (int)w, n, rows, (BITMAPINFO *)&b, usage, SRCCOPY);
        }
        if (wmf)
            return (int)lines;
        return MF_QUIET(md, int, SetDIBitsToDevice(h, x, y, w, ht, sx, sy, start, lines, bits, bmi, usage));
    }
    if (rle_is(bmi)) {
        struct rle_dib r;
        int n = rle_expand(&r, bmi, bits, usage) ? SetDIBitsToDevice(h, x, y, w, ht, sx, sy, start, lines, r.bits, (BITMAPINFO *)&r.bi, usage) : 0;
        rle_free(&r);
        return n;
    }
    struct part part = { 0 };
    int answer;
    do {
        struct dc *d = dc_get(h);
        struct surf s;
        if (!d || !bits || !bmi || !dib_known(bmi) || !surf_from_bmi(&s, bmi, bits, usage, d))
            return 0;
        struct dib_part p = dib_part(s.h, sy, ht, start, lines);
        if (p.n <= 0)
            return p.n;
        if (!dib_part_readable(&s, &p, lines, bits))
            return 0;
        s.even_green = 1;
        int X = lx(d, x), Y = ly(d, y) + p.y;
        answer = dib_part_answer(d, X, Y, (int)w, sx, &s, &p);
        blit(d, X, Y, (int)w, p.n, &s, NULL, sx, p.top, (int)w, p.n, SRCCOPY, turn_ ? &part : NULL);
    } while (part.more && part_turn(&part, h, NULL, NULL));
    return answer;
}

/* A palette source's colours in dst's. The last two tables are kept: a
 * program's icon has its 32x32 and 16x16 images, each with a palette of its
 * own, and both come again at its next start; a long picture comes in
 * bands (256 nearest-colour searches each time otherwise). A thread that
 * finds the tables in use by another makes its own. A table that had the
 * same colours the last time is known by its number: to compare 256 colours
 * takes as long as to draw a picture of 16x16. */
struct pal_entry {
    int ok, sbpp, npal, dbpp, dnpal;    /* dnpal: -1 the screen's colours */
    u32 gen, gmask;
    u32 table, dtable;                  /* surf.table of the last two that had these colours, 0: not known */
    RGBQUAD pal[256], dpal[256];
    u32 map[256];
};
static struct { volatile LONG busy; int next; struct pal_entry e[2]; } pal_cache;

/* s, whose colours are the n of pal, has those of a kept table */
static int same_colors(u32 *table, const RGBQUAD *kept, const struct surf *s, const RGBQUAD *pal, int n)
{
    u32 number = pal == s->pal ? s->table : 0;
    if (number && number == *table)
        return 1;
    if (memcmp(kept, pal, (unsigned)n * 4))
        return 0;
    if (number)
        *table = number;
    return 1;
}

const u32 *pal_table(struct surf *dst, struct surf *src, u32 *room)
{
    int n = 1 << src->bpp, npal = src->pal_is_screen ? n : src->npal;
    const RGBQUAD *pal = src->pal_is_screen ? screen_pal : src->pal;
    int dnpal = dst->bpp > 8 || dst->pal_is_screen ? -1 : dst->npal;
    struct pal_entry *e = NULL;
    if (npal > 256 || __sync_lock_test_and_set(&pal_cache.busy, 1)) {
        for (int i = 0; i < n; i++)
            room[i] = bmp_color(dst, px_rgb(src, (u32)i), 1);
        return room;
    }
    for (int k = 0; k < 2 && !e; k++) {
        struct pal_entry *c = &pal_cache.e[k];
        if (c->ok && c->sbpp == src->bpp && c->npal == npal && c->dbpp == dst->bpp && c->dnpal == dnpal &&
            c->gmask == dst->gmask && c->gen == screen_pal_gen && same_colors(&c->table, c->pal, src, pal, npal) &&
            (dnpal < 0 || same_colors(&c->dtable, c->dpal, dst, dst->pal, dnpal)))
            e = c;
    }
    if (!e) {
        e = &pal_cache.e[pal_cache.next];
        pal_cache.next ^= 1;
        for (int i = 0; i < n; i++)
            e->map[i] = bmp_color(dst, px_rgb(src, (u32)i), 1);
        e->ok = 1;
        e->sbpp = src->bpp;
        e->npal = npal;
        e->dbpp = dst->bpp;
        e->dnpal = dnpal;
        e->gmask = dst->gmask;
        e->gen = screen_pal_gen;
        e->table = e->dtable = 0;
        memcpy(e->pal, pal, (unsigned)npal * 4);
        if (dnpal > 0)
            memcpy(e->dpal, dst->pal, (unsigned)dnpal * 4);
    }
    __sync_lock_release(&pal_cache.busy);
    return e->map;
}

void pal_map(struct surf *dst, struct surf *src, u32 *map)
{
    const u32 *t = pal_table(dst, src, map);
    if (t != map)
        memcpy(map, t, (4u << src->bpp));
}

/* n rows of src from y on into dst (row 0 is dst's row dy0), converted to
 * dst's colours (a table for palette sources; the same value when both
 * have the same colours). d: on a 256-colour screen's bitmap the palette of
 * that DC counts, if it has its own (CLRPROBE), as when a blit draws the DIB. stop: it ends between two rows when the others
 * are due. The answer is the row it got to. */
static int convert_rows(const struct dc *d, struct surf *dst, int dy0, struct surf *src, int y, int n, int stop)
{
    u32 map[256], v[ROW_CHUNK];
    own_forget();
    int pal = src->bpp <= 8;
    int same = pal ? src->bpp == dst->bpp && src->pal_is_screen == dst->pal_is_screen &&
                     !memcmp(src->pal, dst->pal, (unsigned)src->npal * 4)
                   : src->bpp == dst->bpp && src->gmask == dst->gmask;
    int own = d && !same && dst->bpp == 8 && dst->pal_is_screen && pal_screen_index(d, 0) != ~0u;
    if (pal && own)
        pal_table_indexes(d, src, map);
    else if (pal && !same)
        pal_map(dst, src, map);
    else if (pal)
        for (int i = 0; i < 1 << src->bpp; i++)
            map[i] = (u32)i;
    int w = dst->w < src->w ? dst->w : src->w, index = pal && indexed(dst, src);
    for (int first = y; y < n; y++) {
        if (stop && y > first && turn_due())
            break;
        if (y >= src->h || dy0 + y < 0 || dy0 + y >= dst->h)
            continue;
        if (!pal && own && pal_row(d, dst->bits + (dy0 + y) * dst->pitch, src, src->bits + y * src->pitch, w))
            continue;
        if (!pal && !same && !own && dib_row(dst, dst->bits + (dy0 + y) * dst->pitch, src, src->bits + y * src->pitch, w, 0))
            continue;
        if (index) {
            index_rows(dst->bits + (dy0 + y) * dst->pitch, 0, dst->bpp, src, src->bits + y * src->pitch, 0, w, 1, map);
            continue;
        }
        for (int x = 0; x < w; x += ROW_CHUNK) {
            int k = w - x < ROW_CHUNK ? w - x : ROW_CHUNK;
            src_pixels(src, y, x, k, pal ? map : NULL, v);
            if (own && !pal)
                pal_pixels(d, src, v, k);
            else if (!pal && !same)
                conv_pixels(dst, src, 0, v, k);
            px_row_put(dst, dy0 + y, x, k, v);
        }
    }
    return y;
}

/* wait: the program's own code called, so others may run in between. The
 * bitmap is looked up again then; it may have been deleted.
 * from_top: the first line of a top-down DIB is the bitmap's first row. */
static int set_dibits(HDC h, HBITMAP hb, UINT start, UINT lines, const void *bits, const BITMAPINFO *bmi, UINT usage, int wait, int from_top)
{
    if (rle_is(bmi)) {
        struct rle_dib r;
        int n = rle_expand(&r, bmi, bits, usage) ? set_dibits(h, hb, start, lines, r.bits, (BITMAPINFO *)&r.bi, usage, 0, from_top) : 0;
        rle_free(&r);
        return n;
    }
    struct surf *b = bmp(hb), s;
    if (!b || !bits || !dib_known(bmi) || !surf_from_bmi(&s, bmi, bits, usage, dc_get(h)))
        return 0;
    int full = s.h;
    /* only the DIB's own rows: the answer is how many there were */
    if (start >= (UINT)full)
        return 0;
    if (lines > (UINT)full - start)
        lines = (UINT)full - start;
    if (b->is_screen)
        cursor_hide();
    drv_weigh(b, -DRV_BYTES * (int)lines * imin(s.w, b->w) * (b->bpp / 8), 0);
    drv_sync();
    /* start counts from the bottom, of a top-down DIB too (docs/cleanroom/dib-rows.md) */
    int to = from_top && s.pitch > 0 ? (int)start : full - (int)start - (int)lines;
    s.h = (int)lines;
    s.even_green = 1;
    if (s.pitch < 0)
        s.bits = (u8 *)bits + (s.h - 1) * (-s.pitch);
    if (b->is_screen)
        wait = 0;
    struct part part = { 0 };
    b->drawn++;
    while ((part.rows = convert_rows(dc_get(h), b, to, &s, part.rows, s.h, wait)) < s.h) {
        if (!part_turn(&part, NULL, NULL, hb))
            break;
        b = bmp(hb);
        b->drawn++;
        drv_sync();
    }
    return (int)lines;
}

/* Windows 98 SE's SetDIBits fails for a bitmap lower than the DIB, and for
 * one of another width, unless their rows have as many bytes; it counts
 * those of the bitmap up to a word (docs/cleanroom/dib-rows.md). */
static int dib_fits(const struct surf *b, const BITMAPINFO *bmi)
{
    const BITMAPINFOHEADER *h = &bmi->bmiHeader;
    int core = h->biSize == sizeof(BITMAPCOREHEADER);
    const BITMAPCOREHEADER *c = (const void *)h;
    int w = core ? c->bcWidth : h->biWidth, ht = core ? c->bcHeight : h->biHeight, bpp = core ? c->bcBitCount : h->biBitCount;
    return b->h >= (ht < 0 ? -ht : ht) && (b->w == w || (b->w * b->bpp + 15) / 16 * 2 == dib_pitch(w, bpp));
}

EXPORT_TURN int WINAPI SetDIBits(HDC h, HBITMAP hb, UINT start, UINT lines, const void *bits, const BITMAPINFO *bmi, UINT usage)
{
    GDI_TURN;
    struct surf *b = bmp(hb);
    if (b && bits && bmi && !dib_fits(b, bmi)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return set_dibits(h, hb, start, lines, bits, bmi, usage, turn_, 0);
}

/* What GetDIBits makes of a bitmap of more than 8 bits when it is asked for
 * 8, as Windows 98 SE (docs/cleanroom/colours.md): the upper 3, 3 and 2 bits
 * of red, green and blue are the pixel, in a table that is always this. */
static void rgb332_table(RGBQUAD *ct)
{
    static const u8 eight[8] = { 0, 32, 64, 96, 128, 160, 192, 255 }, four[4] = { 0, 64, 128, 255 };
    for (int i = 0; i < 256; i++)
        ct[i] = (RGBQUAD){ four[i & 3], eight[i >> 2 & 7], eight[i >> 5], 0 };
}

/* what each byte of a 16-bit pixel adds to that: [0] the lower one */
static void rgb332_bytes(const struct surf *b, u8 part[2][256])
{
    int red = b->gmask == 0x7E0 ? 8 : 7, green = b->gmask == 0x7E0 ? 6 : 5;
    for (u32 k = 0; k < 2; k++)
        for (u32 i = 0; i < 256; i++) {
            u32 v = i << 8 * k;
            part[k][i] = (u8)((v >> red & 0xE0) | (v >> green & 0x1C) | (v >> 3 & 3));
        }
}

static void rgb332_row(u8 *q, const u8 part[2][256], const u8 *p, int bypp, int n)
{
    if (bypp == 2) {
#pragma GCC unroll 4
        for (int i = 0; i < n; i++)
            q[i] = part[0][p[i * 2]] | part[1][p[i * 2 + 1]];
        return;
    }
#pragma GCC unroll 4
    for (int i = 0; i < n; i++, p += bypp)
        q[i] = (u8)((p[2] & 0xE0) | (p[1] >> 3 & 0x1C) | p[0] >> 6);
}

/* One bit of a pixel of more than 8 bits, as Windows 98 SE: white from
 * red + 2 green + blue = 508 on, with the lower three bits of a 16-bit
 * pixel's channels set. 4 * 127.
 * part: what each byte of a 16-bit pixel adds to that. */
#define GREY_WHITE 508

static void grey_bytes(const struct surf *b, u16 part[2][256])
{
    int six = b->gmask == 0x7E0;
    for (u32 k = 0; k < 2; k++)
        for (u32 i = 0; i < 256; i++) {
            u32 v = i << 8 * k;
            part[k][i] = (u16)((v >> (six ? 11 : 10) & 31) * 8 + (v >> (six ? 6 : 5) & 31) * 16 + (v & 31) * 8 + (k ? 0 : 7 * 4));
        }
}

/* k pixels of p as the lower bits */
static inline __attribute__((always_inline)) u32 grey_bits(const u16 part[2][256], const u8 *p, const int bypp, int k)
{
    u32 v = 0;
#pragma GCC unroll 8
    for (int i = 0; i < k; i++, p += bypp) {
        int grey = bypp == 2 ? part[0][p[0]] + part[1][p[1]] : p[2] + 2 * p[1] + p[0];
        v = v * 2 + ((u32)(GREY_WHITE - 1 - grey) >> 31);
    }
    return v;
}

/* v, k bits, are the first pixels in a byte */
static void put_bits(u8 *q, u32 v, int k) { *q = (u8)((*q & 0xFF >> k) | v << (8 - k)); }

static void grey_row(u8 *q, const u16 part[2][256], const u8 *p, int bypp, int n)
{
    if (bypp == 2)
        for (; n >= 8; n -= 8, p += 16)
            *q++ = (u8)grey_bits(part, p, 2, 8);
    else if (bypp == 3)
        for (; n >= 8; n -= 8, p += 24)
            *q++ = (u8)grey_bits(part, p, 3, 8);
    else
        for (; n >= 8; n -= 8, p += 32)
            *q++ = (u8)grey_bits(part, p, 4, 8);
    if (n > 0)
        put_bits(q, bypp == 2 ? grey_bits(part, p, 2, n) : bypp == 3 ? grey_bits(part, p, 3, n) : grey_bits(part, p, 4, n), n);
}

/* n pixels of 8 bits by a table to 1 or 4 */
static void pack_row(u8 *q, int bpp, const u8 *p, int n, const u32 *map)
{
    if (bpp == 4) {
        for (; n >= 2; n -= 2, p += 2)
            *q++ = (u8)(map[p[0]] << 4 | map[p[1]]);
        if (n > 0)
            put_bits(q, map[*p], 4);
        return;
    }
    for (int k; n > 0; n -= k, p += k, q++) {
        u32 v = 0;
        k = imin(n, 8);
#pragma GCC unroll 8
        for (int i = 0; i < k; i++)
            v = v * 2 + map[p[i]];
        put_bits(q, v, k);
    }
}

/* The colours that GetDIBits gives the pixels of b in a DIB of bpp bits, in
 * q (256), and what they are. own: b's colours, if it has up to 8 bits. */
enum {
    AS_THEY_ARE,        /* the same pixels, b's own colours */
    CUT_332,            /* 3, 3 and 2 bits */
    VGA_16,
    BLACK_WHITE,
    NEAREST,            /* the few colours of the DC's palette, *n of them */
};
static int dib_colors(const struct dc *d, const struct surf *b, int bpp, UINT usage, const RGBQUAD *own, RGBQUAD *q, int *n)
{
    static const RGBQUAD black_white[2] = { { 0, 0, 0, 0 }, { 255, 255, 255, 0 } };
    /* a bitmap of one bit without colours of its own is black and white on the
     * screen's bitmap */
    int bare = b->bpp == 1 && !b->is_dib && bpp > 1;
    int screen8 = b->pal_is_screen || (bare && screen.bpp == 8);
    *n = 1 << bpp;
    memset(q, 0, 256 * sizeof *q);
    if (b->bpp <= bpp && !bare) {
        memcpy(q, own, (unsigned)(1 << b->bpp) * sizeof *q);
        return AS_THEY_ARE;
    }
    if (bpp == 8) {     /* black is the first and white the last */
        if (screen8)
            q[255] = black_white[1];
        else
            rgb332_table(q);
        return CUT_332;
    }
    if (bpp == 1) {
        memcpy(q, black_white, sizeof black_white);
        return BLACK_WHITE;
    }
    if (usage == DIB_PAL_COLORS && screen8 && (*n = pal_colors(d, q, 16)) <= 16)
        return NEAREST;
    *n = 16;
    memcpy(q, vga16, sizeof vga16);
    return VGA_16;
}

EXPORT_TURN int WINAPI GetDIBits(HDC h, HBITMAP hb, UINT start, UINT lines, void *bits, BITMAPINFO *bmi, UINT usage)
{
    GDI_TURN;
    struct surf *b = bmp(hb);
    if (!b || !bmi || usage > DIB_PAL_COLORS)
        return 0;
    BITMAPINFOHEADER *hd = &bmi->bmiHeader;
    BITMAPCOREHEADER *core = hd->biSize == sizeof(BITMAPCOREHEADER) ? (BITMAPCOREHEADER *)hd : NULL;
    int bpp = core ? core->bcBitCount : hd->biBitCount;
    if (!bpp) {
        /* fill in the header only, a new one at that. The screen's masks
         * come with the next call: OpenGL drivers ask for them this way */
        if (core || bits) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return 0;
        }
        hd->biWidth = b->w;
        hd->biHeight = b->h;
        hd->biPlanes = 1;
        hd->biBitCount = (WORD)b->bpp;
        hd->biCompression = b->bpp == 16 || b->bpp == 32 ? BI_BITFIELDS : BI_RGB;
        hd->biSizeImage = (DWORD)(dib_pitch(b->w, b->bpp) * b->h);
        hd->biClrUsed = 0;
        return b->h;
    }
    if (!core && hd->biCompression == BI_BITFIELDS && (bpp == 16 || bpp == 32)) {
        /* the masks are GDI's to say: a bitmap's own ones, or the usual */
        u32 *mask = (u32 *)((u8 *)hd + hd->biSize);
        int own16 = bpp == 16 && b->bpp == 16;
        mask[0] = own16 ? b->rmask : bpp == 16 ? 0x7C00 : 0xFF0000;
        mask[1] = own16 ? b->gmask : bpp == 16 ? 0x3E0 : 0xFF00;
        mask[2] = own16 ? b->bmask : bpp == 16 ? 0x1F : 0xFF;
    }
    RGBQUAD q[256], own[256];
    int how = AS_THEY_ARE, colors = 0;
    if (b->pal_is_screen)
        pal_view(dc_get(h), own);
    else if (b->bpp <= 8)
        memcpy(own, b->pal, sizeof own);
    if (bpp == 1 || bpp == 4 || bpp == 8) {     /* the whole table, whatever biClrUsed says */
        u8 *ct = (u8 *)hd + hd->biSize;
        int n = 1 << bpp;
        how = dib_colors(dc_get(h), b, bpp, usage, own, q, &colors);
        if (usage == DIB_PAL_COLORS)
            pal_words(dc_get(h), q, n, bpp == 8 && b->pal_is_screen, (WORD *)ct);
        else if (!core)
            memcpy(ct, q, (unsigned)n * sizeof *q);
        else
            for (int i = 0; i < n; i++)
                memcpy(ct + i * 3, &q[i], 3);
    }
    if (!lines) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (!bits) {        /* the colours above, and the size the program allocates by */
        int w = !core && hd->biWidth ? iabs(hd->biWidth) : b->w, ht = !core && hd->biHeight ? iabs(hd->biHeight) : b->h;
        if (!core && (hd->biCompression == BI_RGB || hd->biCompression == BI_BITFIELDS))
            hd->biSizeImage = (DWORD)(dib_pitch(w, bpp) * ht);
        return b->h;
    }
    if (!core) {
        hd->biWidth = hd->biWidth ? hd->biWidth : b->w;
        if (!hd->biHeight) hd->biHeight = b->h;
    }
    struct surf s;
    if (!surf_from_bmi(&s, bmi, bits, DIB_RGB_COLORS, NULL))
        return 0;
    if (s.bpp <= 8) {           /* the table is there for the program only */
        memcpy(s.pal, q, sizeof q);
        s.npal = colors;
    }
    if (b->is_screen)
        cursor_hide();
    drv_sync();
    int full = s.h, copied = 0;
    if (start >= (UINT)full)
        return 0;
    if (lines > (UINT)full - start)
        lines = (UINT)full - start;
    drv_weigh(b, -DRV_READ * imin((int)lines, b->h) * imin(s.w, b->w) * (b->bpp / 8), 0);
    struct surf t = s;
    t.w = imin(s.w, b->w);
    int from = (int)start;
    t.h = (int)lines;
    if (core || hd->biHeight > 0) {
        t.bits = (u8 *)bits + (t.h - 1) * (-s.pitch);
        from = full - (int)start - (int)lines;
    }
    int wait = turn_ && !b->is_screen, same = t.bpp <= 8 && how == AS_THEY_ARE;
    int cut = how == CUT_332 && b->bpp > 8, grey = how == BLACK_WHITE && b->bpp > 8;
    union { u8 cut[2][256]; u16 grey[2][256]; } part2;
    if (cut && b->bpp == 16)
        rgb332_bytes(b, part2.cut);
    if (grey && b->bpp == 16)
        grey_bytes(b, part2.grey);
    u32 map[256], v[ROW_CHUNK];
    for (int i = 0; b->bpp <= 8 && i < 1 << b->bpp; i++) {
        COLORREF c = RGB(own[i].rgbRed, own[i].rgbGreen, own[i].rgbBlue);
        map[i] = same ? (u32)i : how == CUT_332 ? (i ? 255 : 0) :
                 how == BLACK_WHITE && b->pal_is_screen ? 2 * GetRValue(c) + 5 * GetGValue(c) + GetBValue(c) >= 1020 : px_color(&t, c);
    }
    struct part part = { 0 };
    for (int y = 0; y < (int)lines; y++) {
        if (wait && y && turn_due()) {      /* the bitmap may be gone afterwards */
            if (!part_turn(&part, NULL, NULL, hb))
                break;
            b = bmp(hb);
            drv_sync();
        }
        if (from + y < 0 || from + y >= b->h)
            continue;
        copied++;
        u8 *q = t.bits + y * t.pitch;
        const u8 *p = b->bits + (from + y) * b->pitch;
        if (cut)
            rgb332_row(q, part2.cut, p, b->bpp / 8, t.w);
        else if (grey)
            grey_row(q, part2.grey, p, b->bpp / 8, t.w);
        else if (how == VGA_16 && b->bpp > 8)
            vga_row(q, b, p, t.w);
        else if (same && b->bpp == 8)
            memcpy(q, p, (unsigned)t.w);
        else if (b->bpp == 8 && t.bpp < 8)
            pack_row(q, t.bpp, p, t.w, map);
        else if (indexed(&t, b))
            index_rows(q, 0, t.bpp, b, p, 0, t.w, 1, map);
        else if (b->bpp <= 8 || !dib_row(&t, q, b, p, t.w, 1))
            for (int x = 0, k; x < t.w; x += k) {
                k = imin(t.w - x, ROW_CHUNK);
                src_pixels(b, from + y, x, k, map, v);
                if (b->bpp > 8)
                    conv_pixels(&t, b, 0, v, k);
                px_row_put(&t, y, x, k, v);
            }
    }
    return copied;          /* the scan lines there were in the bitmap */
}

EXPORT_TURN HBITMAP WINAPI CreateDIBitmap(HDC h, const BITMAPINFOHEADER *hd, DWORD init, const void *bits, const BITMAPINFO *bmi, UINT usage)
{
    GDI_TURN;
    disp_init();
    int w = hd->biWidth, ht = hd->biHeight < 0 ? -hd->biHeight : hd->biHeight;
    HBITMAP b;
    bits_room(turn_, w, ht, screen.bpp);
    struct dc *d = dc_get(h);
    int init_bits = (init & CBM_INIT) && bits && bmi;
    struct surf t;
    /* bits that fill all of it: no need to clear it before */
    int fills = 0;
    if (init_bits && !rle_is(bmi)) {
        if (!dib_known(bmi) || !surf_from_bmi(&t, bmi, bits, usage, d))
            return NULL;
        fills = t.w >= w && t.h == ht;
    }
    if (hd->biBitCount == 1 && (!d || (d->def_bitmap && d->s->bpp == 1)))
        b = CreateBitmap(w, ht, 1, 1, NULL);
    else {
        struct surf *s = surf_make(w, ht, screen.bpp, NULL, 0, fills ? BITS_RAW : BITS_CLEAR);
        if (s && screen.bpp == 16) {
            s->rmask = screen.rmask; s->gmask = screen.gmask; s->bmask = screen.bmask;
        }
        b = bmp_handle(s);
    }
    if (b && init_bits)
        set_dibits(h, b, 0, (UINT)ht, bits, bmi, usage, turn_, 1);
    return b;
}

/* USER32: a bitmap like the screen for the picture under a window
 * (w32/user32/wnd/saves.inc). It has pages of its own, which go back to the
 * system with it: a heap keeps what was freed for its next blocks. */
EXPORT HBITMAP WINAPI W98RW_GdiPicture(int w, int h)
{
    disp_init();
    struct surf *s = mem_alloc(sizeof *s);
    if (!s)
        return NULL;
    s->w = w; s->h = h; s->bpp = screen.bpp;
    s->pitch = dib_pitch(w, s->bpp);
    s->rmask = screen.rmask; s->gmask = screen.gmask; s->bmask = screen.bmask;
    if (s->bpp == 8) {
        s->npal = 256;
        s->pal_is_screen = 1;
    }
    s->bits = VirtualAlloc(NULL, (u32)(s->pitch * h), MEM_COMMIT | SHARED_ARENA, PAGE_READWRITE);
    if (!s->bits) {
        mem_free(s);
        return NULL;
    }
    s->owned = SURF_PAGES;
    return bmp_handle(s);
}

/* A bitmap on memory that someone else owns, for DirectDraw's GetDC on a
 * surface: bmi gives the size, depth, masks and colours (biHeight is
 * ignored: rows run top down, pitch bytes apart). screen_pal: an 8 bpp
 * surface uses the hardware palette, like a screen-compatible bitmap.
 * DeleteObject frees only the description. */
EXPORT HBITMAP WINAPI W98RW_GdiWrapBits(const BITMAPINFO *bmi, void *bits, LONG pitch, BOOL screen_pal)
{
    disp_init();
    struct surf t;
    u8 dummy[4];
    if (!bmi || !bits || !surf_from_bmi(&t, bmi, dummy, DIB_RGB_COLORS, NULL))
        return NULL;
    struct surf *s = mem_alloc(sizeof *s);
    if (!s)
        return NULL;
    *s = t;
    s->bits = bits;
    s->pitch = (int)pitch;
    s->owned = 0;
    s->is_dib = 1;
    s->bih = bmi->bmiHeader;
    s->bih.biHeight = -s->h;
    s->bih.biSizeImage = (DWORD)(iabs(s->pitch) * s->h);
    if (s->bpp == 8 && screen_pal) {
        s->pal_is_screen = 1;
        s->npal = 256;
    }
    return bmp_handle(s);
}
