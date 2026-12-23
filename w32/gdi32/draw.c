/* GDI32.DLL for win98rw: pixels, lines, shapes, text and BitBlt.
 * Everything is clipped to the DC's effective region (struct dc.eff) in
 * surface coordinates; logical coordinates only get an offset (MM_TEXT).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"

/* --------------------------------------------------------------- pixels */

static u32 nearest(const RGBQUAD *p, int n, COLORREF c)
{
    u32 best = 0, bd = ~0u;
    for (int i = 0; i < n; i++) {
        int dr = GetRValue(c) - p[i].rgbRed, dg = GetGValue(c) - p[i].rgbGreen, db = GetBValue(c) - p[i].rgbBlue;
        u32 d = (u32)(dr * dr + dg * dg + db * db);
        if (d < bd) { bd = d; best = (u32)i; if (!d) break; }
    }
    return best;
}

u32 px_color(struct surf *s, COLORREF c)
{
    switch (s->bpp) {
    case 1: case 4: case 8:
        if (s->pal_is_screen)
            return (u32)screen_index(c);
        if (c & 0x01000000)
            return (c & 0xFF) % (u32)(s->npal ? s->npal : 1);
        return nearest(s->pal, s->npal, c);
    case 16:
        if (s->gmask == 0x7E0)
            return (u32)(GetRValue(c) >> 3) << 11 | (u32)(GetGValue(c) >> 2) << 5 | (u32)(GetBValue(c) >> 3);
        return (u32)(GetRValue(c) >> 3) << 10 | (u32)(GetGValue(c) >> 3) << 5 | (u32)(GetBValue(c) >> 3);
    default:
        return (u32)GetRValue(c) << 16 | (u32)GetGValue(c) << 8 | GetBValue(c);
    }
}

COLORREF px_rgb(struct surf *s, u32 v)
{
    switch (s->bpp) {
    case 1: case 4: case 8: {
        const RGBQUAD *p = s->pal_is_screen ? screen_pal : s->pal;
        if (!s->pal_is_screen && v >= (u32)s->npal)
            return 0;
        return RGB(p[v].rgbRed, p[v].rgbGreen, p[v].rgbBlue);
    }
    case 16:
        if (s->gmask == 0x7E0)
            return RGB((v >> 11 & 31) * 255 / 31, (v >> 5 & 63) * 255 / 63, (v & 31) * 255 / 31);
        return RGB((v >> 10 & 31) * 255 / 31, (v >> 5 & 31) * 255 / 31, (v & 31) * 255 / 31);
    default:
        return RGB(v >> 16 & 255, v >> 8 & 255, v & 255);
    }
}

/* ------------------------------------------- the 8-bit screen's colours */

/* Windows 98 SE on a palette screen (PALPROBE /D): a plain RGB colour
 * takes the nearest of the 16 VGA colours and light grey (entries 0-7 and
 * 248-255), Euclidean distance, the lower entry on a tie; an exact match
 * of any of the 20 static colours takes that one. The program's own
 * colours in entries 10-245 are not used, as they change with the
 * palette in the foreground. */
static int static_entry(int k) { return k < 10 ? k : 236 + k; }

static int static_find(COLORREF c)
{
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    for (int k = 0; k < 20; k++) {
        const RGBQUAD *q = &screen_pal[static_entry(k)];
        if (q->rgbRed == r && q->rgbGreen == g && q->rgbBlue == b)
            return static_entry(k);
    }
    int best = 0;
    u32 bd = ~0u;
    for (int k = 0; k < 20; k++) {
        if (k == 8 || k == 9 || k == 10 || k == 11)
            continue;                   /* c0dcc0 a6caf0 fffbf0 a0a0a4: exact matches only */
        const RGBQUAD *q = &screen_pal[static_entry(k)];
        int dr = r - q->rgbRed, dg = g - q->rgbGreen, db = b - q->rgbBlue;
        u32 d = (u32)(dr * dr + dg * dg + db * db);
        if (d < bd) { bd = d; best = static_entry(k); }
    }
    return best;
}

/* the last few answers: a text asks for its two colours each time */
int static_index(COLORREF c)
{
    static struct { u32 gen; COLORREF c; int k; } last[4];
    int i = (int)((c + (c >> 7)) & 3);
    if (last[i].gen != screen_pal_gen + 1 || last[i].c != c) {
        last[i].k = static_find(c);
        last[i].c = c;
        last[i].gen = screen_pal_gen + 1;
    }
    return last[i].k;
}

/* A bitmap's colours on the 8-bit screen with the default palette, as
 * Windows 98 SE draws them (PALPROBE /B): never dithered. The colour
 * table of a bitmap of up to 8 bits per pixel takes the nearest of all 20
 * static colours, the lower entry on a tie; a pixel of a bitmap with more
 * bits takes the nearest of the 16 VGA colours and C0C0C0, a tie going to
 * the first of 808080, C0C0C0, the dark colours from entry 6 down, the
 * bright ones from 255 down, black. */
static const u8 bmp_order[16] = { 248, 7, 6, 5, 4, 3, 2, 1, 255, 254, 253, 252, 251, 250, 249, 0 };
static struct { u32 key; u8 idx; } bmp_cache[1024];
static u32 bmp_gen;

static int bmp_static(COLORREF c, int table)
{
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    int best = 0;
    u32 bd = ~0u;
    for (int k = 0; k < (table ? 20 : 16); k++) {
        int i = table ? static_entry(k) : bmp_order[k];
        const RGBQUAD *q = &screen_pal[i];
        int dr = r - q->rgbRed, dg = g - q->rgbGreen, db = b - q->rgbBlue;
        u32 d = (u32)(dr * dr + dg * dg + db * db);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* the 8-bit screen with its static colours (not SYSPAL_NOSTATIC) */
static int static_screen(const struct surf *s)
{
    return s->bpp == 8 && s->pal_is_screen && !pal_nostatic();
}

/* c as a pixel of DC d. On the 8-bit screen: PALETTEINDEX picks an entry
 * of the DC's logical palette where RealizePalette puts it (with the
 * default palette entries 0-19 are the static colours, the rest black);
 * PALETTERGB the nearest entry of the logical palette; a plain RGB colour
 * a static colour (static_index). */
u32 dc_color(struct dc *d, COLORREF c)
{
    if (!static_screen(d->s)) {
        if ((c & 0x03000000) && d->s->bpp == 8 && d->s->pal_is_screen) {    /* SYSPAL_NOSTATIC */
            u32 v = pal_screen_index(d, c & 0x02000000 ? c & 0xFFFFFF : c);
            if (v != ~0u)
                return v;
        }
        return px_color(d->s, c);
    }
    if (c & 0x03000000) {
        u32 v = pal_screen_index(d, c & 0x02000000 ? c & 0xFFFFFF : c);
        if (v != ~0u)
            return v;
        if (c & 0x01000000)
            return (c & 0xFFFF) < 20 ? (u32)static_entry((int)(c & 0xFFFF)) : 0;
    }
    return (u32)static_index(c & 0xFFFFFF);
}

/* c, a colour of a bitmap (table: from its colour table), as a pixel of
 * dst */
u32 bmp_color(struct surf *dst, COLORREF c, int table)
{
    if (!static_screen(dst))
        return px_color(dst, c);
    c &= 0xFFFFFF;
    if (table)
        return (u32)bmp_static(c, 1);
    if (bmp_gen != screen_pal_gen + 1) {
        memset(bmp_cache, 0, sizeof bmp_cache);
        bmp_gen = screen_pal_gen + 1;
    }
    u32 h = (c * 2654435761u) >> 22, key = c | 0x80000000u;
    if (bmp_cache[h].key == key)
        return bmp_cache[h].idx;
    int i = bmp_static(c, 0);
    bmp_cache[h].key = key;
    bmp_cache[h].idx = (u8)i;
    return (u32)i;
}

/* Windows 98 SE dithers a solid RGB brush on the 8-bit screen in an 8 by
 * 8 tile of static colours (PALPROBE /D). Each position has a rank from 0
 * to 63. A colour with no channel above 80h mixes the 0/80h colours: a
 * channel v is 80h where the rank is below v/2. A brighter colour, whose
 * largest channel is m, gives the ranks below 64(m-128)/127 to the 0/FFh
 * colours and the rest to the 0/80h ones: with a = (255-m)/127 a channel
 * v takes a*min(128, v/a) from the dark part and the rest from the
 * bright part, each a threshold on the rank. */
static const u8 rank4[16] = { 15, 7, 13, 5, 3, 11, 1, 9, 12, 4, 14, 6, 0, 8, 2, 10 };
static const u8 rank2[4] = { 3, 1, 0, 2 };

static int dither_channel(int v, int m, int nb, int rank)
{
    int full = 127 * v >= 128 * (255 - m);      /* v/a reaches 128 */
    if (rank < nb) {
        int cnt = full ? 64 * (127 * v - 128 * (255 - m)) / (255 * 127) : 0;
        return rank < cnt ? 255 : 0;
    }
    return full || rank < nb + v / 2 ? 128 : 0;
}

static int brush_tile8(COLORREF c, u32 *solid, u16 tile[64])
{
    *solid = (u32)static_index(c);
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    const RGBQUAD *q = &screen_pal[*solid];
    if (q->rgbRed == r && q->rgbGreen == g && q->rgbBlue == b)
        return 0;                               /* a static colour itself */
    int m = r > g ? r : g;
    m = m > b ? m : b;
    int nb = m > 128 ? 64 * (m - 128) / 127 : 0;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            int rank = 4 * rank4[(y & 3) * 4 + (x & 3)] + rank2[(y >> 2) * 2 + (x >> 2)];
            int pr = dither_channel(r, m, nb, rank), pg = dither_channel(g, m, nb, rank),
                pb = dither_channel(b, m, nb, rank);
            tile[y * 8 + x] = (u16)static_index(RGB(pr, pg, pb));
        }
    for (int i = 1; i < 64; i++)
        if (tile[i] != tile[0])
            return 8;
    *solid = tile[0];
    return 0;
}

/* At 16 bpp the Windows 98 pixel APIs use the next step for each
 * nonzero channel, clamped at white. SetPixel rounds to a step before
 * subtracting one. Bitmap transfers have a different conversion. */
static u32 point_pixel(struct surf *s, COLORREF c)
{
    if (s->bpp == 16) {
        int r = GetRValue(c) - 4;
        int g = GetGValue(c) - (s->gmask == 0x7E0 ? 2 : 4);
        int b = GetBValue(c) - 4;
        c = RGB(r > 0 ? r : 0, g > 0 ? g : 0, b > 0 ? b : 0);
    }
    return px_color(s, c);
}

static unsigned point_channel(unsigned v, unsigned shift)
{
    unsigned c = v ? (v + 1) << shift : 0;
    return c < 256 ? c : 255;
}

static COLORREF point_rgb(struct surf *s, u32 v)
{
    if (s->bpp != 16)
        return px_rgb(s, v);
    int rgb565 = s->gmask == 0x7E0;
    return RGB(point_channel(v >> (rgb565 ? 11 : 10) & 31, 3),
               point_channel(v >> 5 & (rgb565 ? 63 : 31), rgb565 ? 2 : 3),
               point_channel(v & 31, 3));
}

/* BitBlt into a true-colour bitmap repeats the low bit of each
 * source channel in the vacated positions. */
static unsigned blt_channel(unsigned v, unsigned shift)
{
    return (v << shift) | ((v & 1) ? (1u << shift) - 1 : 0);
}

static u32 blt_rgb16(struct surf *s, u32 v)
{
    int rgb565 = s->gmask == 0x7E0;
    return blt_channel(v >> (rgb565 ? 11 : 10) & 31, 3) << 16 |
           blt_channel(v >> 5 & (rgb565 ? 63 : 31), rgb565 ? 2 : 3) << 8 |
           blt_channel(v & 31, 3);
}

static inline u8 *row(struct surf *s, int y) { return s->bits + y * s->pitch; }

u32 px_get(struct surf *s, int x, int y)
{
    u8 *p = row(s, y);
    switch (s->bpp) {
    case 1: return p[x >> 3] >> (7 - (x & 7)) & 1;
    case 4: return x & 1 ? p[x >> 1] & 15 : p[x >> 1] >> 4;
    case 8: return p[x];
    case 16: return ((u16 *)p)[x];
    case 24: return (u32)p[x * 3] | (u32)p[x * 3 + 1] << 8 | (u32)p[x * 3 + 2] << 16;
    default: return ((u32 *)p)[x] & 0xFFFFFF;
    }
}

void px_put(struct surf *s, int x, int y, u32 v)
{
    u8 *p = row(s, y);
    switch (s->bpp) {
    case 1: if (v & 1) p[x >> 3] |= (u8)(0x80 >> (x & 7)); else p[x >> 3] &= (u8)~(0x80 >> (x & 7)); break;
    case 4: if (x & 1) p[x >> 1] = (u8)((p[x >> 1] & 0xF0) | (v & 15)); else p[x >> 1] = (u8)((p[x >> 1] & 15) | (v & 15) << 4); break;
    case 8: p[x] = (u8)v; break;
    case 16: ((u16 *)p)[x] = (u16)v; break;
    case 24: p[x * 3] = (u8)v; p[x * 3 + 1] = (u8)(v >> 8); p[x * 3 + 2] = (u8)(v >> 16); break;
    default: ((u32 *)p)[x] = v; break;
    }
}

static u32 bpp_mask(int bpp) { return bpp >= 32 ? 0xFFFFFF : bpp == 24 ? 0xFFFFFF : (1u << bpp) - 1; }

/* binary raster operation: code-1 is the truth table, bit (P << 1 | D) */
static inline u32 rop2_apply(int code, u32 p, u32 d)
{
    u32 t = (u32)(code - 1) & 15, r = 0;
    if (t & 1) r |= ~p & ~d;
    if (t & 2) r |= ~p & d;
    if (t & 4) r |= p & ~d;
    if (t & 8) r |= p & d;
    return r;
}

/* ternary raster operation: bit (P << 2 | S << 1 | D) of the code */
static inline u32 rop3_apply(u32 code, u32 p, u32 s, u32 d)
{
    u32 r = 0;
    for (int i = 0; i < 8; i++)
        if (code & (1u << i))
            r |= (i & 4 ? p : ~p) & (i & 2 ? s : ~s) & (i & 1 ? d : ~d);
    return r;
}

static void begin(struct dc *d)
{
    if (d->s->is_screen) {
        cursor_hide();
        drv_sync();
    }
}

/* A solid w x h block of an 8-bit surface. Columns one or two pixels
 * wide (the sides of frames and 3D edges) are a store per row; wider rows
 * are REP STOSD, started at a dword boundary when the row is long, with
 * the last 1-3 bytes covered by one overlapping dword store. */
static void fill8(u8 *p, int pitch, int w, int h, u32 v)
{
    u32 v4 = (u8)v * 0x01010101u;
    if (w <= 0 || h <= 0)
        return;
    if (w == 1) {
        do { *p = (u8)v4; p += pitch; } while (--h);
        return;
    }
    if (w < 4) {
        do { *(u16 *)p = (u16)v4; p[w - 1] = (u8)v4; p += pitch; } while (--h);
        return;
    }
    if (w < 12) {
        do {
            *(u32 *)p = v4;
            if (w > 8)
                *(u32 *)(p + 4) = v4;
            *(u32 *)(p + w - 4) = v4;
            p += pitch;
        } while (--h);
        return;
    }
    do {
        u8 *q = p;
        unsigned n = (unsigned)w, a, c;
        if (w >= 32 && ((u32)p & 3)) {
            *(u32 *)p = v4;
            q = (u8 *)(((u32)p + 3) & ~3u);
            n -= (unsigned)(q - p);
        }
        __asm__ volatile("rep stosl" : "=&D"(a), "=&c"(c) : "0"(q), "1"(n >> 2), "a"(v4) : "memory");
        if (n & 3)
            *(u32 *)(p + w - 4) = v4;
        p += pitch;
    } while (--h);
}

/* A solid w x h block at (x, y) of a 16, 24 or 32-bit surface: REP STOSD
 * of pixel pairs (16 bpp) or pixels (32 bpp); 24 bpp byte by byte. */
static void fill_wide(struct surf *s, int x, int y, int w, int h, u32 v)
{
    if (w <= 0 || h <= 0)
        return;
    u8 *p = row(s, y);
    unsigned a, c;
    if (s->bpp == 16) {
        u32 v2 = (v & 0xFFFF) * 0x10001u;
        do {
            u16 *q = (u16 *)p + x;
            int n = w;
            if ((u32)q & 2) { *q++ = (u16)v; n--; }
            __asm__ volatile("rep stosl" : "=&D"(a), "=&c"(c) : "0"(q), "1"(n >> 1), "a"(v2) : "memory");
            if (n & 1) q[n - 1] = (u16)v;
            p += s->pitch;
        } while (--h);
    } else if (s->bpp == 32) {
        do {
            __asm__ volatile("rep stosl" : "=&D"(a), "=&c"(c) : "0"((u32 *)p + x), "1"(w), "a"(v) : "memory");
            p += s->pitch;
        } while (--h);
    } else {
        do {
            u8 *q = p + x * 3;
            for (int i = 0; i < w; i++, q += 3) {
                q[0] = (u8)v; q[1] = (u8)(v >> 8); q[2] = (u8)(v >> 16);
            }
            p += s->pitch;
        } while (--h);
    }
}

void fill_rect(struct dc *d, const RECT *rc, u32 v, int rop2)
{
    struct surf *s = d->s;
    int copy8 = rop2 == R2_COPYPEN && s->bpp == 8;
    int hw = (drv_on && !screen_away && s->is_screen && copy8) || (accel_on && s->is_screen && rop2 == R2_COPYPEN);
    if (rop2 == R2_NOP)
        return;
    if (hw)
        cursor_hide();              /* the CPU waits for the blitter only when it draws */
    else
        begin(d);
    u32 m = bpp_mask(s->bpp);
    for (int i = 0; i < d->eff.n; i++) {
        RECT x;
        if (!rc_and(&x, &d->eff.r[i], rc))
            continue;
        if (hw && (x.bottom - x.top >= 4 || (x.right - x.left) * (x.bottom - x.top) >= 64)) {
            if (drv_on) {
                drv_fill(&x, v);
                continue;
            }
            if (accel_fill(&x, v))
                continue;
        }
        if (hw)
            drv_sync();
        if (copy8) {
            fill8(row(s, x.top) + x.left, s->pitch, x.right - x.left, x.bottom - x.top, v);
            continue;
        }
        if (rop2 == R2_COPYPEN && s->bpp >= 16) {
            fill_wide(s, x.left, x.top, x.right - x.left, x.bottom - x.top, v);
            continue;
        }
        for (int y = x.top; y < x.bottom; y++)
            for (int xx = x.left; xx < x.right; xx++)
                px_put(s, xx, y, rop2 == R2_COPYPEN ? v : rop2_apply(rop2, v, px_get(s, xx, y)) & m);
    }
}

static void plot(struct dc *d, int x, int y, u32 v)
{
    if (rl_hit(&d->eff, x, y)) {
        struct surf *s = d->s;
        px_put(s, x, y, d->rop2 == R2_COPYPEN ? v : rop2_apply(d->rop2, v, px_get(s, x, y)) & bpp_mask(s->bpp));
    }
}

/* Win98 dithers a solid brush on a 16-bit surface. Each position
 * in the 4 by 4 tile has a threshold from 0 to 7. Six-bit green
 * uses the same order with pairs of thresholds sharing a level. */
static unsigned brush_level(unsigned v, unsigned shift, unsigned threshold)
{
    unsigned step = 1u << shift;
    if (v == 255)
        return v >> shift;
    if (v < step)
        return v > threshold;
    if (v < 2 * step)
        return 1;
    return (v - threshold - 1) >> shift;
}

static u32 brush_colour16(COLORREF c, int rgb565, unsigned threshold)
{
    unsigned r = brush_level(GetRValue(c), 3, threshold);
    unsigned g = brush_level(GetGValue(c), rgb565 ? 2 : 3, threshold >> rgb565);
    unsigned b = brush_level(GetBValue(c), 3, threshold);
    return r << (rgb565 ? 11 : 10) | g << 5 | b;
}

/* Keep the fast solid fill when every threshold gives the same pixel. */
static int brush_tile16(struct surf *s, COLORREF c, u32 *solid, u16 tile[16])
{
    static const u8 order[16] = { 0, 6, 1, 7, 4, 2, 5, 3, 1, 7, 0, 6, 5, 3, 4, 2 };
    int rgb565 = s->gmask == 0x7E0;
    /* A colour that rounds to black skips dithering altogether. */
    if (!point_pixel(s, c)) {
        *solid = 0;
        return 0;
    }
    u16 shade[8];
    shade[0] = brush_colour16(c, rgb565, 0);
    shade[7] = brush_colour16(c, rgb565, 7);
    if (shade[0] == shade[7]) {
        *solid = shade[0];
        return 0;
    }
    for (unsigned i = 1; i < 7; i++)
        shade[i] = brush_colour16(c, rgb565, i);
    for (int i = 0; i < 16; i++)
        tile[i] = shade[order[i]];
    return 1;
}

/* Prepare the brush once per primitive. Its phase always comes from the
 * destination, even when the caller clips or reverses a scan line. */
void prepare_brush(struct dc *d, HBRUSH hb, struct brush_fill *f)
{
    struct gobj *o = obj_get(hb, O_BRUSH);
    struct brush *b = o ? &o->u.brush : NULL;
    f->empty = !b || b->style == BS_NULL;
    f->pattern = NULL;
    f->dither = 0;
    f->solid = b ? dc_color(d, b->color) : 0;
    if (!b)
        return;
    if (b->style == BS_PATTERN) {
        struct gobj *bmp = obj_get(b->pattern, O_BITMAP);
        if (bmp)
            f->pattern = bmp->u.bmp;
    } else if (b->style == BS_SOLID && d->s->bpp == 16)
        f->dither = brush_tile16(d->s, b->color, &f->solid, f->tile) ? 4 : 0;
    else if (b->style == BS_SOLID && !(b->color & 0x03000000) && static_screen(d->s))
        f->dither = brush_tile8(b->color & 0xFFFFFF, &f->solid, f->tile);
}

static u32 brush_px(struct dc *d, const struct brush_fill *f, int x, int y)
{
    if (!f->pattern && !f->dither)
        return f->solid;
    int tx = (int)((unsigned)x - d->org_x - d->brush_x);
    int ty = (int)((unsigned)y - d->org_y - d->brush_y);
    if (f->dither == 8)
        return f->tile[(ty & 7) * 8 + (tx & 7)];
    if (f->dither)
        return f->tile[(ty & 3) * 4 + (tx & 3)];
    struct surf *p = f->pattern;
    int px = (tx % p->w + p->w) % p->w, py = (ty % p->h + p->h) % p->h;
    u32 v = px_get(p, px, py);
    if (p->bpp == 1)
        return dc_color(d, v ? d->bk : d->text);
    return px_color(d->s, px_rgb(p, v));
}

void brush_rect(struct dc *d, const RECT *rc, HBRUSH hb, DWORD rop)
{
    u32 code = rop >> 16 & 0xFF;
    if (code == 0x00) { fill_rect(d, rc, px_color(d->s, RGB(0, 0, 0)), R2_COPYPEN); return; }
    if (code == 0xFF) { fill_rect(d, rc, px_color(d->s, RGB(255, 255, 255)), R2_COPYPEN); return; }
    struct brush_fill f;
    prepare_brush(d, hb, &f);
    if (f.empty && (code == 0xF0 || code == 0x5A))
        return;
    if (code == 0xF0 && !f.pattern && !f.dither) {
        fill_rect(d, rc, f.solid, R2_COPYPEN);
        return;
    }
    begin(d);
    u32 m = bpp_mask(d->s->bpp);
    for (int i = 0; i < d->eff.n; i++) {
        RECT x;
        if (!rc_and(&x, &d->eff.r[i], rc))
            continue;
        for (int y = x.top; y < x.bottom; y++)
            for (int xx = x.left; xx < x.right; xx++) {
                u32 p = brush_px(d, &f, xx, y);
                px_put(d->s, xx, y, code == 0xF0 ? p : rop3_apply(code, p, 0, px_get(d->s, xx, y)) & m);
            }
    }
}

EXPORT_TURN COLORREF WINAPI SetPixel(HDC h, int x, int y, COLORREF c)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    MF3(d, MFO_SETPIXEL, x, y, c);
    begin(d);
    u32 v = d->s->bpp == 8 && d->s->pal_is_screen ? dc_color(d, c) : point_pixel(d->s, c);
    int X = lx(d, x), Y = ly(d, y);
    if (!rl_hit(&d->eff, X, Y))
        return CLR_INVALID;
    px_put(d->s, X, Y, v);
    return point_rgb(d->s, v);
}
EXPORT_TURN BOOL WINAPI SetPixelV(HDC h, int x, int y, COLORREF c) { GDI_TURN; return SetPixel(h, x, y, c) != CLR_INVALID; }

EXPORT_TURN COLORREF WINAPI GetPixel(HDC h, int x, int y)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    int X = lx(d, x), Y = ly(d, y);
    if (!rl_hit(&d->eff, X, Y))
        return CLR_INVALID;
    begin(d);
    return point_rgb(d->s, px_get(d->s, X, Y));
}

EXPORT COLORREF WINAPI GetNearestColor(HDC h, COLORREF c)
{
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    return point_rgb(d->s, static_screen(d->s) ? dc_color(d, c) : point_pixel(d->s, c));
}

/* Share the inline pixel and raster operation helpers above. */
#include "draw/shapes.inc"
#include "draw/text.inc"
#include "draw/blit.inc"

/* Flood fill with the brush: FLOODFILLBORDER fills out to the colour c,
 * FLOODFILLSURFACE the area of colour c around the point; inside the
 * clipping region only. Scan line by scan line, with a mark per pixel so
 * a brush of the same colour does not fill forever. */
EXPORT_TURN BOOL WINAPI ExtFloodFill(HDC h, int x, int y, COLORREF c, UINT t)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || (t != FLOODFILLBORDER && t != FLOODFILLSURFACE))
        return FALSE;
    MF4(d, MFO_EXTFLOODFILL, x, y, c, t);
    int X = lx(d, x), Y = ly(d, y);
    struct surf *sf = d->s;
    if (!rl_hit(&d->eff, X, Y) || X < 0 || Y < 0 || X >= sf->w || Y >= sf->h)
        return FALSE;
    begin(d);
    u32 key = dc_color(d, c);
    struct brush_fill f;
    prepare_brush(d, d->brush, &f);
    #define INSIDE(px, py) (rl_hit(&d->eff, px, py) && \
        ((px_get(sf, px, py) == key) == (t == FLOODFILLSURFACE)))
    if (!INSIDE(X, Y))
        return FALSE;
    u32 bytes = ((u32)sf->w * (u32)sf->h + 7) / 8;
    u8 *done = mem_alloc(bytes);
    struct { int x, y; } *st = mem_alloc_raw(4096 * sizeof *st);
    if (!done || !st) {
        mem_free(done);
        mem_free(st);
        return FALSE;
    }
    #define DONE(px, py) (done[((u32)(py) * (u32)sf->w + (u32)(px)) >> 3] & (1u << (((u32)(py) * (u32)sf->w + (u32)(px)) & 7)))
    #define MARK(px, py) (done[((u32)(py) * (u32)sf->w + (u32)(px)) >> 3] |= (u8)(1u << (((u32)(py) * (u32)sf->w + (u32)(px)) & 7)))
    int n = 0;
    st[n].x = X; st[n++].y = Y;
    while (n) {
        n--;
        int px = st[n].x, py = st[n].y;
        if (DONE(px, py) || !INSIDE(px, py))
            continue;
        int l = px, r = px;
        while (l > 0 && !DONE(l - 1, py) && INSIDE(l - 1, py))
            l--;
        while (r + 1 < sf->w && !DONE(r + 1, py) && INSIDE(r + 1, py))
            r++;
        for (int i = l; i <= r; i++)
            MARK(i, py);
        /* the rows above and below: one seed per run */
        for (int dy = -1; dy <= 1; dy += 2) {
            int ny = py + dy;
            if (ny < 0 || ny >= sf->h)
                continue;
            int in = 0;
            for (int i = l; i <= r; i++) {
                int ok = !DONE(i, ny) && INSIDE(i, ny);
                if (ok && !in && n < 4096) {
                    st[n].x = i; st[n++].y = ny;
                }
                in = ok;
            }
        }
        gdi_span(d, &f, l, r + 1, py);
    }
    #undef INSIDE
    #undef DONE
    #undef MARK
    mem_free(st);
    mem_free(done);
    return TRUE;
}
EXPORT BOOL WINAPI FloodFill(HDC h, int x, int y, COLORREF c) { return ExtFloodFill(h, x, y, c, FLOODFILLBORDER); }
/* escapes go to the display driver's Control when one is loaded (the
 * DirectDraw escapes, docs/cleanroom/ddhal.md); otherwise none is known */
EXPORT int WINAPI ExtEscape(HDC h, int code, int n, LPCSTR in, int no, LPSTR out)
{
    return drv_on ? drv_escape(code, n, in, no, out) : 0;
}
EXPORT int WINAPI Escape(HDC h, int code, int n, LPCSTR in, void *out) { return ExtEscape(h, code, n, in, 0, out); }
