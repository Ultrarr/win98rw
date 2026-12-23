/* GDI32.DLL for win98rw: bitmaps, DIB sections and device-independent
 * bitmap transfers (SetDIBitsToDevice, StretchDIBits, Get/SetDIBits).
 * Device-dependent bitmaps are kept like DIBs (rows padded to 4 bytes);
 * Get/SetBitmapBits convert to the 2-byte padding Windows uses for them.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

#define SHARED_ARENA 0x08000000u       /* VirtualAlloc: every process sees it */
#define SURF_PAGES 2                    /* surf.owned: bits from VirtualAlloc */

static const RGBQUAD vga16[16] = {
    {0, 0, 0, 0}, {0, 0, 128, 0}, {0, 128, 0, 0}, {0, 128, 128, 0}, {128, 0, 0, 0}, {128, 0, 128, 0},
    {128, 128, 0, 0}, {192, 192, 192, 0}, {128, 128, 128, 0}, {0, 0, 255, 0}, {0, 255, 0, 0},
    {0, 255, 255, 0}, {255, 0, 0, 0}, {255, 0, 255, 0}, {255, 255, 0, 0}, {255, 255, 255, 0},
};

/* raw: its bits are not cleared */
static struct surf *surf_make(int w, int h, int bpp, const RGBQUAD *pal, int npal, int raw)
{
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384)
        return NULL;
    struct surf *s = mem_alloc(sizeof *s);
    if (!s)
        return NULL;
    own_forget();
    s->w = w; s->h = h; s->bpp = bpp;
    s->pitch = ((w * bpp + 31) / 32) * 4;
    s->bits = raw ? mem_alloc_raw((unsigned)(s->pitch * h)) : mem_alloc((unsigned)(s->pitch * h));
    if (!s->bits) {
        mem_free(s);
        return NULL;
    }
    s->owned = 1;
    if (bpp == 16) { s->rmask = 0x7C00; s->gmask = 0x3E0; s->bmask = 0x1F; }
    if (bpp == 32 || bpp == 24) { s->rmask = 0xFF0000; s->gmask = 0xFF00; s->bmask = 0xFF; }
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
    }
    return s;
}

struct surf *surf_new(int w, int h, int bpp, const RGBQUAD *pal, int npal)
{
    return surf_make(w, h, bpp, pal, npal, 0);
}

void surf_free(struct surf *s)
{
    if (!s || s == &screen)
        return;
    drv_dev_forget(s);
    if (s->owned == SURF_PAGES)
        VirtualFree(s->bits, 0, MEM_RELEASE);
    else if (s->owned)
        mem_free(s->pitch < 0 ? s->bits + (s->h - 1) * s->pitch : s->bits);
    mem_free(s);
}

/* describe DIB bits as a surface (no copy) */
int surf_from_bmi(struct surf *s, const BITMAPINFO *bmi, const void *bits, UINT usage, struct dc *d)
{
    const BITMAPINFOHEADER *h = &bmi->bmiHeader;
    memset(s, 0, sizeof *s);
    own_forget();
    int w = h->biWidth, ht = h->biHeight;
    if (h->biSize == sizeof(BITMAPCOREHEADER)) {
        const BITMAPCOREHEADER *c = (const void *)h;
        w = c->bcWidth; ht = c->bcHeight;
        s->bpp = c->bcBitCount;
    } else
        s->bpp = h->biBitCount;
    if (w <= 0 || !ht || (h->biSize != sizeof(BITMAPCOREHEADER) && h->biCompression != BI_RGB && h->biCompression != BI_BITFIELDS))
        return 0;
    if (s->bpp != 1 && s->bpp != 4 && s->bpp != 8 && s->bpp != 16 && s->bpp != 24 && s->bpp != 32)
        return 0;
    s->w = w;
    s->h = ht < 0 ? -ht : ht;
    int pitch = ((w * s->bpp + 31) / 32) * 4;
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
        int n = h->biSize != sizeof(BITMAPCOREHEADER) && h->biClrUsed ? (int)h->biClrUsed : 1 << s->bpp;
        if (n > 256) n = 256;
        s->npal = n;
        for (int i = 0; i < n; i++) {
            if (usage == DIB_PAL_COLORS) {
                u16 idx = ((const u16 *)ct)[i];
                struct gobj *o = d ? obj_get(d->pal, O_PAL) : NULL;
                if (o && idx < o->u.pal->n) {
                    s->pal[i].rgbRed = o->u.pal->e[idx].peRed;
                    s->pal[i].rgbGreen = o->u.pal->e[idx].peGreen;
                    s->pal[i].rgbBlue = o->u.pal->e[idx].peBlue;
                }
            } else if (h->biSize == sizeof(BITMAPCOREHEADER)) {
                s->pal[i].rgbBlue = ct[i * 3]; s->pal[i].rgbGreen = ct[i * 3 + 1]; s->pal[i].rgbRed = ct[i * 3 + 2];
            } else
                s->pal[i] = ((const RGBQUAD *)ct)[i];
        }
    } else if (s->bpp == 16) {
        s->rmask = 0x7C00; s->gmask = 0x3E0; s->bmask = 0x1F;
        if (h->biCompression == BI_BITFIELDS) {
            s->rmask = ((const u32 *)ct)[0]; s->gmask = ((const u32 *)ct)[1]; s->bmask = ((const u32 *)ct)[2];
        }
    } else {
        s->rmask = 0xFF0000; s->gmask = 0xFF00; s->bmask = 0xFF;
    }
    return 1;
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
    if (!d)
        return NULL;
    if (!w || !ht)
        return CreateBitmap(1, 1, 1, 1, NULL);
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
    if (!bmi || !surf_from_bmi(&t, bmi, dummy, usage, dc_get(h)))
        return NULL;
    struct surf *s = surf_new(t.w, t.h, t.bpp, t.bpp <= 8 ? t.pal : NULL, t.npal);
    if (!s)
        return NULL;
    /* the bits in whole pages, as Windows gives them (memory of its own):
     * a program that writes a little past the end of its DIB, as Wine's
     * tests do, writes into the rest of its page and not into the heap */
    u32 len = (u32)(s->pitch * s->h), pages = (len + 0xFFF) & ~0xFFFu;
    if (pages != len) {
        u8 *nb = mem_alloc(pages);
        if (!nb) {
            surf_free(s);
            return NULL;
        }
        mem_free(s->bits);
        s->bits = nb;
    }
    s->is_dib = 1;
    s->plain = t.plain;
    s->pal_is_screen = 0;
    if (t.bpp <= 8) { s->npal = t.npal; memcpy(s->pal, t.pal, sizeof t.pal); }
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
    if (bits)
        *bits = s->pitch < 0 ? s->bits + (s->h - 1) * s->pitch : s->bits;
    return bmp_handle(s);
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
        if (!d || !bits || !bmi || !surf_from_bmi(&s, bmi, bits, usage, d))
            return 0;
        int X = lx(d, x), Y = ly(d, y);
        stretch_blit(d, X, Y, lx(d, x + w) - X, ly(d, y + ht) - Y, &s, NULL, sx, sy, sw, sh, rop, turn_ ? &part : NULL);
    } while (part.more && part_turn(&part, h, NULL, NULL));
    return sh;
}

EXPORT_TURN int WINAPI SetDIBitsToDevice(HDC h, int x, int y, DWORD w, DWORD ht, int sx, int sy, UINT start, UINT lines,
                                         const void *bits, const BITMAPINFO *bmi, UINT usage)
{
    GDI_TURN;
    struct dc *md = dc_get(h);
    if (md && md->mf && bmi && bits && bmi->bmiHeader.biSize >= sizeof(BITMAPINFOHEADER) &&
        bmi->bmiHeader.biSize <= sizeof(BITMAPV5HEADER) && !rle_is(bmi)) {
        /* recorded as a StretchDIBits of the band: a DIB of the lines given */
        struct { BITMAPV5HEADER h; RGBQUAD c[259]; } b;
        const BITMAPINFOHEADER *bh = &bmi->bmiHeader;
        u32 hs = bh->biSize, nc = bh->biClrUsed ? bh->biClrUsed : bh->biBitCount <= 8 ? 1u << bh->biBitCount : 0;
        u32 tail = (nc > 256 ? 256 : nc) * (usage == DIB_PAL_COLORS ? 2 : 4) + (bh->biCompression == BI_BITFIELDS ? 12 : 0);
        memcpy(&b, bmi, hs);
        memcpy((u8 *)&b + hs, (const u8 *)bmi + hs, tail);
        b.h.bV5Height = bmi->bmiHeader.biHeight < 0 ? -(LONG)lines : (LONG)lines;
        b.h.bV5SizeImage = 0;
        mf_stretchdib(md, x, y, (int)w, (int)ht, sx, sy - (int)start, (int)w, (int)ht, bits, (BITMAPINFO *)&b, usage, SRCCOPY);
        return MF_QUIET(md, int, SetDIBitsToDevice(h, x, y, w, ht, sx, sy, start, lines, bits, bmi, usage));
    }
    if (rle_is(bmi)) {
        struct rle_dib r;
        int n = rle_expand(&r, bmi, bits, usage) ? SetDIBitsToDevice(h, x, y, w, ht, sx, sy, start, lines, r.bits, (BITMAPINFO *)&r.bi, usage) : 0;
        rle_free(&r);
        return n;
    }
    struct part part = { 0 };
again:;
    struct dc *d = dc_get(h);
    struct surf s;
    if (!d || !bits || !bmi || !surf_from_bmi(&s, bmi, bits, usage, d))
        return 0;
    /* only scan lines start..start+lines are in bits, and only the DIB's own */
    int full = s.h;
    if (start >= (UINT)full)
        return 0;
    if (lines > (UINT)full - start)
        lines = (UINT)full - start;
    s.even_green = 1;
    if (bmi->bmiHeader.biHeight > 0) {
        int pitch = -s.pitch;
        s.h = (int)lines;
        s.bits = (u8 *)bits + (s.h - 1) * pitch;
        int top = full - sy - (int)ht;                      /* in the full DIB, from the top */
        int first = full - (int)start - (int)lines;         /* top row present in bits */
        blit(d, lx(d, x), ly(d, y), (int)w, (int)ht, &s, NULL, sx, top - first, (int)w, (int)ht, SRCCOPY,
             turn_ ? &part : NULL);
    } else {
        s.h = (int)lines;
        blit(d, lx(d, x), ly(d, y), (int)w, (int)ht, &s, NULL, sx, sy - (int)start, (int)w, (int)ht, SRCCOPY,
             turn_ ? &part : NULL);
    }
    if (part.more && part_turn(&part, h, NULL, NULL))
        goto again;
    return (int)lines;
}

/* A palette source's colours in dst's. The last two tables are kept: a
 * program's icon has its 32x32 and 16x16 images, each with a palette of its
 * own, and both come again at its next start; a long picture comes in
 * bands (256 nearest-colour searches each time otherwise). A thread that
 * finds the tables in use by another makes its own. */
struct pal_entry {
    int ok, sbpp, npal, dbpp, dnpal;    /* dnpal: -1 the screen's colours */
    u32 gen, gmask;
    RGBQUAD pal[256], dpal[256];
    u32 map[256];
};
static struct { volatile LONG busy; int next; struct pal_entry e[2]; } pal_cache;

void pal_map(struct surf *dst, struct surf *src, u32 *map)
{
    int n = 1 << src->bpp, npal = src->pal_is_screen ? n : src->npal;
    const RGBQUAD *pal = src->pal_is_screen ? screen_pal : src->pal;
    int dnpal = dst->bpp > 8 || dst->pal_is_screen ? -1 : dst->npal;
    struct pal_entry *e = NULL;
    if (npal > 256 || __sync_lock_test_and_set(&pal_cache.busy, 1)) {
        for (int i = 0; i < n; i++)
            map[i] = bmp_color(dst, px_rgb(src, (u32)i), 1);
        return;
    }
    for (int k = 0; k < 2 && !e; k++) {
        struct pal_entry *c = &pal_cache.e[k];
        if (c->ok && c->sbpp == src->bpp && c->npal == npal && c->dbpp == dst->bpp && c->dnpal == dnpal &&
            c->gmask == dst->gmask && c->gen == screen_pal_gen && !memcmp(c->pal, pal, (unsigned)npal * 4) &&
            (dnpal < 0 || !memcmp(c->dpal, dst->pal, (unsigned)dnpal * 4)))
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
        memcpy(e->pal, pal, (unsigned)npal * 4);
        if (dnpal > 0)
            memcpy(e->dpal, dst->pal, (unsigned)dnpal * 4);
    }
    memcpy(map, e->map, (unsigned)n * 4);
    __sync_lock_release(&pal_cache.busy);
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
        for (int i = 0; i < 1 << src->bpp; i++)
            map[i] = pal_table_index(d, px_rgb(src, (u32)i));
    else if (pal && !same)
        pal_map(dst, src, map);
    else if (pal)
        for (int i = 0; i < 1 << src->bpp; i++)
            map[i] = (u32)i;
    int w = dst->w < src->w ? dst->w : src->w;
    for (int first = y; y < n; y++) {
        if (stop && y > first && turn_due())
            break;
        if (y >= src->h || dy0 + y < 0 || dy0 + y >= dst->h)
            continue;
        if (!pal && own && pal_row(d, dst->bits + (dy0 + y) * dst->pitch, src, src->bits + y * src->pitch, w))
            continue;
        if (!pal && !same && !own && direct_row(dst, dst->bits + (dy0 + y) * dst->pitch, src, src->bits + y * src->pitch, w))
            continue;
        if (pal && dst->bpp == 8 && (src->bpp == 8 || src->bpp == 1)) {   /* icons and masks on 256 colours */
            const u8 *sp = src->bits + y * src->pitch;
            u8 *dp = dst->bits + (dy0 + y) * dst->pitch;
            if (src->bpp == 8)
                map_row(dp, sp, w, map);
            else
                for (int x = 0; x < w; x++)
                    dp[x] = (u8)map[sp[x >> 3] >> (7 - (x & 7)) & 1];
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
 * bitmap is looked up again then; it may have been deleted. */
static int set_dibits(HDC h, HBITMAP hb, UINT start, UINT lines, const void *bits, const BITMAPINFO *bmi, UINT usage, int wait)
{
    if (rle_is(bmi)) {
        struct rle_dib r;
        int n = rle_expand(&r, bmi, bits, usage) ? set_dibits(h, hb, start, lines, r.bits, (BITMAPINFO *)&r.bi, usage, 0) : 0;
        rle_free(&r);
        return n;
    }
    struct surf *b = bmp(hb), s;
    if (!b || !bits || !surf_from_bmi(&s, bmi, bits, usage, dc_get(h)))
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
    int to = (int)start;
    s.h = (int)lines;
    s.even_green = 1;
    if (bmi->bmiHeader.biHeight > 0) {
        /* bottom-up: bits hold rows full-start-lines .. full-start-1 */
        s.bits = (u8 *)bits + (s.h - 1) * (-s.pitch);
        to = full - (int)start - (int)lines;
    }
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

EXPORT_TURN int WINAPI SetDIBits(HDC h, HBITMAP hb, UINT start, UINT lines, const void *bits, const BITMAPINFO *bmi, UINT usage)
{
    GDI_TURN;
    return set_dibits(h, hb, start, lines, bits, bmi, usage, turn_);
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

EXPORT_TURN int WINAPI GetDIBits(HDC h, HBITMAP hb, UINT start, UINT lines, void *bits, BITMAPINFO *bmi, UINT usage)
{
    GDI_TURN;
    struct surf *b = bmp(hb);
    if (!b || !bmi)
        return 0;
    BITMAPINFOHEADER *hd = &bmi->bmiHeader;
    if (!bits && !hd->biBitCount) {
        /* fill in the header only */
        hd->biWidth = b->w;
        hd->biHeight = b->h;
        hd->biPlanes = 1;
        hd->biBitCount = (WORD)b->bpp;
        hd->biCompression = BI_RGB;
        hd->biSizeImage = (DWORD)(((b->w * b->bpp + 31) / 32) * 4 * b->h);
        hd->biClrUsed = 0;
        return b->h;
    }
    int cut = b->bpp > 8 && hd->biBitCount == 8 && usage == DIB_RGB_COLORS;     /* 3, 3 and 2 bits */
    if (hd->biBitCount <= 8 && usage == DIB_RGB_COLORS) {
        RGBQUAD *ct = (RGBQUAD *)((u8 *)hd + hd->biSize);
        int n = 1 << hd->biBitCount;
        if (b->bpp <= hd->biBitCount) {         /* its own colours, the first of the table */
            const RGBQUAD *p = b->pal_is_screen ? screen_pal : b->pal;
            for (int i = 0; i < n; i++)
                ct[i] = i < 1 << b->bpp ? p[i] : (RGBQUAD){ 0 };
        } else if (cut) {
            rgb332_table(ct);
        } else if (hd->biBitCount == 1) {
            memset(ct, 0, 8);
            ct[1].rgbRed = ct[1].rgbGreen = ct[1].rgbBlue = 255;
        } else {
            memcpy(ct, vga16, sizeof vga16);    /* 4 bpp from another depth: the 16 VGA colours */
        }
    }
    if (!bits) {        /* the colours above, and the size the program allocates by */
        int w = hd->biWidth ? iabs(hd->biWidth) : b->w, ht = hd->biHeight ? iabs(hd->biHeight) : b->h;
        if (hd->biCompression == BI_RGB || hd->biCompression == BI_BITFIELDS)
            hd->biSizeImage = (DWORD)(((w * hd->biBitCount + 31) / 32) * 4 * ht);
        return b->h;
    }
    hd->biWidth = hd->biWidth ? hd->biWidth : b->w;
    if (!hd->biHeight) hd->biHeight = b->h;
    struct surf s;
    if (!surf_from_bmi(&s, bmi, bits, usage, dc_get(h)))
        return 0;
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
    if (hd->biHeight > 0) {
        t.bits = (u8 *)bits + (t.h - 1) * (-s.pitch);
        from = full - (int)start - (int)lines;
    }
    int wait = turn_ && !b->is_screen, same = t.bpp <= 8 && (b->bpp == t.bpp || (b->bpp < t.bpp && usage == DIB_RGB_COLORS));
    u8 part332[2][256];
    if (cut && b->bpp == 16)
        rgb332_bytes(b, part332);
    int vga = b->bpp > 8 && t.bpp == 4 && usage == DIB_RGB_COLORS;
    u32 map[256], v[ROW_CHUNK];
    for (int i = 0; b->bpp <= 8 && i < 1 << b->bpp; i++)
        map[i] = same ? (u32)i : px_color(&t, px_rgb(b, (u32)i));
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
            rgb332_row(q, part332, p, b->bpp / 8, t.w);
        else if (same && b->bpp == 8)
            memcpy(q, p, (unsigned)t.w);
        else if (b->bpp <= 8 || !direct_row(&t, q, b, p, t.w))
            for (int x = 0, k; x < t.w; x += k) {
                k = imin(t.w - x, ROW_CHUNK);
                src_pixels(b, from + y, x, k, map, v);
                if (vga)
                    vga_pixels(b, v, k);
                else if (b->bpp > 8)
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
    struct dc *d = dc_get(h);
    int init_bits = (init & CBM_INIT) && bits && bmi;
    struct surf t;
    /* bits that fill all of it: no need to clear it before */
    int fills = init_bits && !rle_is(bmi) && surf_from_bmi(&t, bmi, bits, usage, d) && t.w >= w && t.h == ht;
    if (hd->biBitCount == 1 && (!d || (d->def_bitmap && d->s->bpp == 1)))
        b = CreateBitmap(w, ht, 1, 1, NULL);
    else {
        struct surf *s = surf_make(w, ht, screen.bpp, NULL, 0, fills);
        if (s && screen.bpp == 16) {
            s->rmask = screen.rmask; s->gmask = screen.gmask; s->bmask = screen.bmask;
        }
        b = bmp_handle(s);
    }
    if (b && init_bits)
        set_dibits(h, b, 0, (UINT)ht, bits, bmi, usage, turn_);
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
    s->pitch = ((w * s->bpp + 31) / 32) * 4;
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
