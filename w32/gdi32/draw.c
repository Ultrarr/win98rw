/* GDI32.DLL for win98rw: pixels, lines, shapes, text and BitBlt.
 * Everything is clipped to the DC's effective region (struct dc.eff) in
 * surface coordinates; logical coordinates only get an offset (MM_TEXT).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "pix16.h"
#include "pix24.h"
#include "../lib/ahead.h"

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
 * bits takes the nearest of the 16 VGA colours and C0C0C0 with the upper
 * five bits of every channel, theirs too, a tie going to the first of
 * 808080, C0C0C0, the dark colours from entry 6 down, the bright ones from
 * 255 down, black. */
static const u8 bmp_order[16] = { 248, 7, 6, 5, 4, 3, 2, 1, 255, 254, 253, 252, 251, 250, 249, 0 };

static int bmp_static(COLORREF c, int table)
{
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    int best = 0, cut = table ? 0 : 3;
    u32 bd = ~0u;
    for (int k = 0; k < (table ? 20 : 16); k++) {
        int i = table ? static_entry(k) : bmp_order[k];
        const RGBQUAD *q = &screen_pal[i];
        int dr = (r >> cut) - (q->rgbRed >> cut), dg = (g >> cut) - (q->rgbGreen >> cut), db = (b >> cut) - (q->rgbBlue >> cut);
        u32 d = (u32)(dr * dr + dg * dg + db * db);
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* The nearest of those 16 without a search. They are the corners of two
 * cubes (0/16 and 0/31 a channel) and 24 24 24, so each channel picks its
 * side of a cube alone. What is left is which of the three is nearest:
 * how much further than the dark corner the bright one and C0C0C0 are is
 * a sum over the channels. usable: the entries have their usual colours. */
static struct { u32 gen; int usable; int bright[32], grey[32]; } near16;

static void near16_init(void)
{
    near16.gen = screen_pal_gen + 1;
    near16.usable = 1;
    for (int i = 0; i < 8; i++) {
        const RGBQUAD *q = &screen_pal[i == 7 ? 248 : i], *w = &screen_pal[i ? 248 + i : 0];
        near16.usable &= q->rgbRed == (i & 1 ? 128 : 0) && q->rgbGreen == (i & 2 ? 128 : 0) && q->rgbBlue == (i & 4 ? 128 : 0) &&
                         w->rgbRed == (i & 1 ? 255 : 0) && w->rgbGreen == (i & 2 ? 255 : 0) && w->rgbBlue == (i & 4 ? 255 : 0);
    }
    near16.usable &= screen_pal[7].rgbRed == 192 && screen_pal[7].rgbGreen == 192 && screen_pal[7].rgbBlue == 192;
    for (int v = 0; v < 32; v++) {
        int dark = v > 8 ? v - 16 : v, bright = v > 15 ? v - 31 : v;
        near16.bright[v] = bright * bright - dark * dark;
        near16.grey[v] = (v - 24) * (v - 24) - dark * dark;
    }
}

/* r << 16 | g << 8 | b, as in a DIB; near16.usable */
static inline u32 near16_of(u32 rgb)
{
    u32 r = rgb >> 19 & 31, g = rgb >> 11 & 31, b = rgb >> 3 & 31;
    u32 k = (r + 24) >> 5 | (g + 24) >> 5 << 1 | (b + 24) >> 5 << 2;
    int grey = near16.grey[r] + near16.grey[g] + near16.grey[b];
    int bright = near16.bright[r] + near16.bright[g] + near16.bright[b], best = 0;
    if (k == 7)
        k = 248;
    if (grey < 0 || (!grey && k != 248)) {      /* a tie: in the order of bmp_order */
        best = grey;
        k = 7;
    }
    if (bright < best)
        k = 248 + (r >> 4 | g >> 4 << 1 | b >> 4 << 2);
    return k;
}

/* Windows 98 SE on a surface of 1 bit: a colour goes by R + 2G + B, from 508
 * on it is white, on a DIB section the lighter of its two colours. */
static u32 mono_light(const struct surf *dst, COLORREF c)
{
#define LIGHT(R, G, B) ((R) + 2 * (G) + (B))
    int white = LIGHT(GetRValue(c), GetGValue(c), GetBValue(c)) >= 508;
    const RGBQUAD *p = dst->pal;
    if (dst->plain && LIGHT(p[0].rgbRed, p[0].rgbGreen, p[0].rgbBlue) > LIGHT(p[1].rgbRed, p[1].rgbGreen, p[1].rgbBlue))
        return (u32)!white;
    return (u32)white;
#undef LIGHT
}

/* At 16 bpp Windows 98 SE rounds a drawing colour down: half a step less,
 * not below 0, then the upper bits (CLRPROBE; 128 is 15 of 31, 255 is 31).
 * So do SetPixel, pens, text, hatches, the two colours of a monochrome
 * bitmap and the colour tables of the others. The pixels of a bitmap with
 * more colours keep their upper bits, and a solid brush is dithered. */
static u32 point_pixel(struct surf *s, COLORREF c)
{
    if (s->bpp == 16) {
        int r = GetRValue(c) - 4;
        int g = GetGValue(c) - (s->gmask == 0x7E0 ? 2 : 4);
        int b = GetBValue(c) - 4;
        c = RGB(r > 0 ? r : 0, g > 0 ? g : 0, b > 0 ? b : 0);
    }
    if (s->bpp == 1 && !s->plain)
        return mono_light(s, c);
    return px_color(s, c);
}

/* What the upper byte of a colour says to a surface that is not the 8-bit
 * screen's, on Windows 98 SE: 01h, PALETTEINDEX: the colour of that entry of
 * the DC's palette, entry 0 for one it does not have; 10h, DIBINDEX: the
 * lower bits are the pixel (dc_color); anything else: an RGB colour. */
#define DIB_PIXEL 0x10
COLORREF dc_rgb(const struct dc *d, COLORREF c)
{
    if (c >> 24 == DIB_PIXEL)
        return c;
    if (c >> 24 == 1) {
        const struct gobj *o = obj_get(d->pal ? d->pal : GetStockObject(DEFAULT_PALETTE), O_PAL);
        if (o && o->u.pal->n) {
            const PALETTEENTRY *e = &o->u.pal->e[(int)(c & 0xFFFF) < o->u.pal->n ? c & 0xFFFF : 0];
            return RGB(e->peRed, e->peGreen, e->peBlue);
        }
    }
    return c & 0xFFFFFF;
}

/* the 8-bit screen with its static colours (not SYSPAL_NOSTATIC) */
static int static_screen(const struct surf *s)
{
    return s->bpp == 8 && s->pal_is_screen && !pal_nostatic();
}

/* c as a pixel of DC d. On the 8-bit screen: PALETTEINDEX picks an entry
 * of the DC's logical palette where RealizePalette puts it (with the
 * default palette entries 0-19 are the static colours, the rest black);
 * PALETTERGB the entry of the logical palette nearest to the colour as it is; a plain RGB colour
 * a static colour (static_index). */
u32 dc_color(struct dc *d, COLORREF c)
{
    if (!static_screen(d->s)) {
        if ((c & 0x03000000) && d->s->bpp == 8 && d->s->pal_is_screen) {    /* SYSPAL_NOSTATIC */
            u32 v = c & 0x02000000 ? pal_table_index(d, c) : pal_screen_index(d, c);
            if (v != ~0u)
                return v;
        }
        if (c >> 24 && !(d->s->bpp == 8 && d->s->pal_is_screen)) {
            c = dc_rgb(d, c);
            if (c >> 24)
                return d->s->bpp < 24 ? c & ((1u << d->s->bpp) - 1) : c & 0xFFFFFF;
        }
        return point_pixel(d->s, c);
    }
    if (c & 0x03000000) {
        u32 v = c & 0x02000000 ? pal_table_index(d, c) : pal_screen_index(d, c);
        if (v != ~0u)
            return v;
        if (c & 0x01000000)
            return (c & 0xFFFF) < 20 ? (u32)static_entry((int)(c & 0xFFFF)) : 0;
    }
    return (u32)static_index(c & 0xFFFFFF);
}

/* A bitmap of up to 8 bits a pixel with a colour table of its own, as
 * Windows 98 SE finds its entries (docs/cleanroom/colours.md): a pixel of
 * more than 8 bits takes the entry nearest to the middle of its 15-bit
 * cell, a colour of another table the entry nearest to itself, the first
 * one on a tie. SE makes the table of all cells first (half a second on a
 * 486); here a cell is searched for when a pixel first asks for it, and
 * only among the entries that can be nearest somewhere in the 32x32x32
 * colours around it, its box. The tables of the last two destinations are
 * kept, by their colours. */
#define BOX_POOL 16384
struct own_cells {
    int n;
    u32 used;
    RGBQUAD pal[256];
    u16 at[512], many[512];     /* a box's entries in pool; many 0: not made yet */
    int top;                    /* of pool */
    u8 pool[BOX_POOL];
    u8 map[32768];              /* by r << 10 | g << 5 | b, five bits each; 0: entry 0 or not asked yet */
    u8 ok[4096];                /* the cells that were asked */
};
static struct own_cells *own_kept[2];
static const struct surf *own_dst;      /* the surface own_now is of, NULL: look */
static struct own_cells *own_now;
static u32 own_used;
/* by a difference + 255: its square, and those of the least and the greatest
 * difference to a colour of a box when it is the one to the box's middle */
static u32 square[511], box_least[511], box_most[511];

/* a surface with a colour table came, went or got other colours */
void own_forget(void) { own_dst = NULL; }

/* the cells of dst (up to 8 bits a pixel, a table of its own), NULL: no
 * memory */
static struct own_cells *own_of(const struct surf *dst)
{
    if (own_dst == dst)
        return own_now;
    int k = 0;
    for (; k < 2; k++)
        if (own_kept[k] && own_kept[k]->n == dst->npal && !memcmp(own_kept[k]->pal, dst->pal, (unsigned)dst->npal * 4))
            break;
    if (k == 2) {
        k = own_kept[0] && (!own_kept[1] || own_kept[1]->used < own_kept[0]->used);
        struct own_cells *o = own_kept[k];
        if (!o && !(o = own_kept[k] = mem_alloc_raw(sizeof *o)))
            return NULL;
        for (int i = square[0] ? 256 : -255; i < 256; i++) {
            int a = i < 0 ? -i : i;
            square[i + 255] = (u32)(i * i);
            box_least[i + 255] = a > 16 ? (u32)((a - 16) * (a - 16)) : 0;
            box_most[i + 255] = (u32)((a + 16) * (a + 16));
        }
        o->n = dst->npal;
        o->top = 0;
        memcpy(o->pal, dst->pal, (unsigned)dst->npal * 4);
        memset(o->many, 0, sizeof o->many);
        memset(o->map, 0, sizeof o->map + sizeof o->ok);
    }
    own_kept[k]->used = ++own_used;
    own_dst = dst;
    return own_now = own_kept[k];
}

/* The entries for a box: those not further from its nearest colour than
 * some entry is from its furthest one. */
static __attribute__((noinline)) void own_box(struct own_cells *o, u32 box)
{
    int r = (int)(box >> 6) * 32 + 16, g = (int)(box >> 3 & 7) * 32 + 16, b = (int)(box & 7) * 32 + 16;
    u32 least[256], bound = ~0u;
    for (int i = 0; i < o->n; i++) {
        const RGBQUAD *q = &o->pal[i];
        int dr = q->rgbRed - r + 255, dg = q->rgbGreen - g + 255, db = q->rgbBlue - b + 255;
        u32 most = box_most[dr] + box_most[dg] + box_most[db];
        least[i] = box_least[dr] + box_least[dg] + box_least[db];
        if (most < bound)
            bound = most;
    }
    if (o->top > BOX_POOL - 256) {      /* full: all boxes are made again */
        o->top = 0;
        memset(o->many, 0, sizeof o->many);
    }
    int top = o->top;
    o->at[box] = (u16)top;
    for (int i = 0; i < o->n; i++)
        if (least[i] <= bound)
            o->pool[top++] = (u8)i;
    o->many[box] = (u16)(top - o->top);
    o->top = top;
}

/* the entry of a cell */
static u32 own_ask(void *what, u32 cell)
{
    struct own_cells *o = what;
    if (o->map[cell] || (o->ok[cell >> 3] & 1 << (cell & 7)) || !o->n)
        return o->map[cell];
    u32 box = (cell >> 6 & 0x1C0) | (cell >> 4 & 0x38) | (cell >> 2 & 7), best = ~0u, to = 0;
    if (!o->many[box])
        own_box(o, box);
    const u32 *sr = square + 255 - ((cell >> 7 & 0xF8) | 4), *sg = square + 255 - ((cell >> 2 & 0xF8) | 4),
              *sb = square + 255 - ((cell << 3 & 0xF8) | 4);
    const u8 *p = o->pool + o->at[box];
    for (int k = o->many[box]; k > 0; k--) {
        u32 i = *p++;
        const RGBQUAD *q = &o->pal[i];
        u32 d = sr[q->rgbRed] + sg[q->rgbGreen] + sb[q->rgbBlue];
        if (d < best) {
            best = d;
            to = i;
        }
    }
    o->ok[cell >> 3] |= (u8)(1 << (cell & 7));
    return o->map[cell] = (u8)to;
}

static int own_table(const struct surf *s) { return s->bpp <= 8 && !s->pal_is_screen; }

static u32 own_color(const struct surf *dst, COLORREF c, int table)
{
    if (table)
        return nearest(dst->pal, dst->npal, c);
    struct own_cells *o = own_of(dst);
    if (o)
        return own_ask(o, (u32)(GetRValue(c) >> 3 << 10 | GetGValue(c) >> 3 << 5 | GetBValue(c) >> 3));
    return nearest(dst->pal, dst->npal, (c & 0xF8F8F8) | 0x040404);
}

/* c, a colour of a bitmap (table: from its colour table), as a pixel of
 * dst */
u32 bmp_color(struct surf *dst, COLORREF c, int table)
{
    if (own_table(dst))
        return own_color(dst, c, table);
    if (!static_screen(dst))
        return table ? point_pixel(dst, c) : px_color(dst, c);
    c &= 0xFFFFFF;
    if (table)
        return (u32)bmp_static(c, 1);
    if (near16.gen != screen_pal_gen + 1)
        near16_init();
    return near16.usable ? near16_of((u32)GetRValue(c) << 16 | GetGValue(c) << 8 | GetBValue(c)) : (u32)bmp_static(c, 0);
}

/* Windows 98 SE dithers a solid RGB brush on the 8-bit screen in an 8 by
 * 8 tile of static colours (CLRPROBE: all of its 1536 colours). Each
 * position has a rank from 0 to 63. A colour with no channel above 80h
 * mixes the 0/80h colours: a channel v is 80h on the 2 * ((v + 1) / 4)
 * lowest ranks. A brighter colour, whose largest channel is m, gives the
 * nb = 2 * ((m - 127) / 4) lowest ranks to the 0/FFh colours and the rest
 * to the 0/80h ones: a channel is 80h on as many ranks more, and what it
 * would have above 64 of both together, halved, makes it FFh. */
static const u8 rank8[64] = {
    63, 31, 55, 23, 61, 29, 53, 21, 15, 47, 7, 39, 13, 45, 5, 37,
    51, 19, 59, 27, 49, 17, 57, 25, 3, 35, 11, 43, 1, 33, 9, 41,
    60, 28, 52, 20, 62, 30, 54, 22, 12, 44, 4, 36, 14, 46, 6, 38,
    48, 16, 56, 24, 50, 18, 58, 26, 0, 32, 8, 40, 2, 34, 10, 42,
};

static int brush_tile8(COLORREF c, u32 *solid, u32 tile[64])
{
    *solid = (u32)static_index(c);
    int r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    const RGBQUAD *q = &screen_pal[*solid];
    if (q->rgbRed == r && q->rgbGreen == g && q->rgbBlue == b)
        return 0;                               /* a static colour itself */
    int m = r > g ? r : g;
    m = m > b ? m : b;
    int nb = m > 128 ? 2 * ((m - 127) >> 2) : 0;
    /* In the order of the ranks the colour changes where a channel's part
     * ends: v is FFh on the first bright[] ranks of nb, 80h on those from nb to half[] */
    const int v[3] = { r, g, b };
    int bright[3], half[3];
    for (int i = 0; i < 3; i++) {
        bright[i] = (v[i] - 127 + 2 * nb) >> 2;
        half[i] = nb + 2 * ((v[i] + 1) >> 2);
    }
    u8 of[64];
    int same = 1;
    for (int from = 0, to; from < 64; from = to) {
        const int *ends = from < nb ? bright : half, level = from < nb ? 255 : 128;
        to = from < nb ? nb : 64;
        for (int i = 0; i < 3; i++)
            if (ends[i] > from && ends[i] < to)
                to = ends[i];
        const u8 px = (u8)static_index(RGB(ends[0] > from ? level : 0, ends[1] > from ? level : 0, ends[2] > from ? level : 0));
        for (int i = from; i < to; i++)
            of[i] = px;
        same &= px == of[0];
    }
    if (same) {
        *solid = of[0];
        return 0;
    }
    for (int i = 0; i < 64; i++)
        tile[i] = of[rank8[i]];
    return 8;
}

/* GetPixel gives the next step for each nonzero channel, clamped at white:
 * SetPixel makes the same pixel of it. */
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

/* What text needs besides text8 and textw: the pixels of a surface of 1 or
 * 4 bits, and of a character that is cut off. The desktop draws
 * neither, so the linker keeps this together behind FRAME_CODE and the first
 * text brings it in (text_code_ahead). At most 4 KiB, wherever it begins. */
#define PIXEL_TEXT_ENTRY __attribute__((section(".text$fr_za")))
#define PIXEL_TEXT __attribute__((section(".text$fr_zm")))
#define PIXEL_TEXT_PAGES 2

PIXEL_TEXT_ENTRY void px_put(struct surf *s, int x, int y, u32 v)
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

/* A ternary raster operation, bit (P << 2 | S << 1 | D) of the code, as
 * the exclusive or of the products of its inputs that it takes:
 * k[0] ^ D k[1] ^ S k[2] ^ SD k[3] ^ P k[4] ^ PD k[5] ^ PS k[6] ^ PSD k[7],
 * each k all ones or 0. It works on any number of pixels at a time. */
struct rop { u32 code, k[8]; };

static void rop_set(struct rop *r, u32 code)
{
    r->code = code & 0xFF;
    for (int i = 0; i < 8; i++)
        r->k[i] = code >> i & 1 ? ~0u : 0;
    for (int b = 1; b < 8; b <<= 1)
        for (int i = 0; i < 8; i++)
            if (i & b)
                r->k[i] ^= r->k[i ^ b];
}

static inline u32 rop_do(const struct rop *r, u32 p, u32 s, u32 d)
{
    const u32 *k = r->k;
    return k[0] ^ (d & k[1]) ^ (s & (k[2] ^ (d & k[3]))) ^
           (p & (k[4] ^ (d & k[5]) ^ (s & (k[6] ^ (d & k[7])))));
}

/* a binary one with the pen or brush: bit (P << 1 | D) of code - 1 */
static u32 rop2_code(int rop2)
{
    u32 t = (u32)(rop2 - 1) & 15;
    return (t & 3) * 5 | (t >> 2) * 0x50;
}

static int uses_src(u32 code) { return ((code >> 2) ^ code) & 0x33; }
/* the ROP2 of a ROP3 without a source */
static int rop2_of(u32 code) { return (int)((code & 3) | (code >> 2 & 12)) + 1; }

const RECT *gdi_hit(const struct dc *d, const RECT *r, int x, int y)
{
    if (r && rc_in(r, x, y))
        return r;
    for (int i = 0; i < d->eff.n; i++)
        if (rc_in(&d->eff.r[i], x, y))
            return &d->eff.r[i];
    return NULL;
}

static void begin(struct dc *d)
{
    d->s->drawn++;
    if (on_chip(d->s)) {
        if (d->s->is_screen)
            cursor_hide();
        drv_sync();
    }
}

/* before the driver's: the CPU does not wait for the chip */
void gdi_chip(struct surf *s)
{
    s->drawn++;
    if (s->is_screen)
        cursor_hide();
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
 * of pixel pairs (16 bpp) or pixels (32 bpp); at 24 bpp four pixels at a time. */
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
        fill24(p + x * 3, s->pitch, w, h, v);
    }
}

typedef u32 __attribute__((may_alias, aligned(1))) dword_;
typedef u16 __attribute__((may_alias, aligned(1))) half_;

/* q = q & a ^ v for the bits of a rectangle, x its edges in bits: a and v
 * hold the pixels of a dword, from the left edge on. The edges of a surface
 * of less than 8 bits a pixel can lie inside a byte. Long rows go a dword at a
 * time from a dword boundary. */
static void combine_bits(struct surf *s, int left, int right, int top, int bottom, u32 a, u32 v)
{
    int first = left >> 3, end = right >> 3, h = bottom - top;
    u8 lead = left & 7 ? (u8)(0xFF >> (left & 7)) : 0, tail = (u8)~(0xFF >> (right & 7));
    u8 *line = row(s, top) + first;
    if (h <= 0 || left >= right)
        return;
    if (lead && first == end)           /* all in one byte */
        lead &= tail, tail = 0, end++;
    if (!lead && !tail && end - first <= 4 && end - first != 3) {   /* carets and the sides of frames */
        int n = end - first;
        do {
            if (n == 1) *line = (u8)((*line & a) ^ v);
            else if (n == 2) *(u16 *)line = (u16)((*(u16 *)line & a) ^ v);
            else *(dword_ *)line = (*(dword_ *)line & a) ^ v;
            line += s->pitch;
        } while (--h);
        return;
    }
    for (; h > 0; h--, line += s->pitch) {
        u8 *p = line;
        int n = end - first;
        u32 av = a, vv = v;
        if (lead) {
            *p = (u8)((*p & (av | ~(u32)lead)) ^ (vv & lead));
            p++, n--;
        }
        if (n >= 32)
            for (; (u32)p & 3; p++, n--) {
                *p = (u8)((*p & av) ^ vv);
                av = av >> 8 | av << 24;
                vv = vv >> 8 | vv << 24;
            }
        int k = n >> 2;
        n &= 3;
        if (av == ~0u) {
            for (; k >= 4; k -= 4, p += 16) {
                ((dword_ *)p)[0] ^= vv;
                ((dword_ *)p)[1] ^= vv;
                ((dword_ *)p)[2] ^= vv;
                ((dword_ *)p)[3] ^= vv;
            }
            for (; k > 0; k--, p += 4)
                *(dword_ *)p ^= vv;
        } else {
            for (; k >= 4; k -= 4, p += 16) {
                ((dword_ *)p)[0] = (((dword_ *)p)[0] & av) ^ vv;
                ((dword_ *)p)[1] = (((dword_ *)p)[1] & av) ^ vv;
                ((dword_ *)p)[2] = (((dword_ *)p)[2] & av) ^ vv;
                ((dword_ *)p)[3] = (((dword_ *)p)[3] & av) ^ vv;
            }
            for (; k > 0; k--, p += 4)
                *(dword_ *)p = (*(dword_ *)p & av) ^ vv;
        }
        for (; n > 0; n--, p++) {
            *p = (u8)((*p & av) ^ vv);
            av >>= 8;
            vv >>= 8;
        }
        if (tail)
            *p = (u8)((*p & (av | ~(u32)tail)) ^ (vv & tail));
    }
}

/* the same with pixels of 24 bits: four of them are three dwords */
static void combine24(struct surf *s, const RECT *r, u32 a, u32 v)
{
    u32 a3[3] = { (a & 0xFFFFFF) | a << 24, (a >> 8 & 0xFFFF) | a << 16, (a >> 16 & 0xFF) | (a & 0xFFFFFF) << 8 };
    u32 v3[3] = { (v & 0xFFFFFF) | v << 24, (v >> 8 & 0xFFFF) | v << 16, (v >> 16 & 0xFF) | (v & 0xFFFFFF) << 8 };
    for (int y = r->top; y < r->bottom; y++) {
        u8 *p = row(s, y) + r->left * 3;
        int n = r->right - r->left;
        for (; n >= 4; n -= 4, p += 12) {
            ((dword_ *)p)[0] = (((dword_ *)p)[0] & a3[0]) ^ v3[0];
            ((dword_ *)p)[1] = (((dword_ *)p)[1] & a3[1]) ^ v3[1];
            ((dword_ *)p)[2] = (((dword_ *)p)[2] & a3[2]) ^ v3[2];
        }
        for (int i = 0; i < n * 3; i++)
            p[i] = (u8)((p[i] & ((u8 *)a3)[i]) ^ ((u8 *)v3)[i]);
    }
}

/* A visible rectangle under one pixel value and an operation without a
 * source, which is q & a ^ v then. */
PIXEL_TEXT static void combine_rect(struct surf *s, const RECT *r, u32 solid, const struct rop *rop)
{
    u32 p = solid;
    switch (s->bpp) {
    case 1: p = p & 1 ? ~0u : 0; break;
    case 4: p = (p & 15) * 0x11111111u; break;
    case 8: p = (u8)p * 0x01010101u; break;
    case 16: p = (p & 0xFFFF) * 0x10001u; break;
    case 24:
        if ((p & 0xFFFFFF) != (p & 0xFF) * 0x10101u && (rop->k[4] | rop->k[5])) {
            combine24(s, r, rop->k[1] ^ (p & rop->k[5]), rop->k[0] ^ (p & rop->k[4]));
            return;
        }
        p = (u8)p * 0x01010101u;
        break;
    }
    u32 a = rop->k[1] ^ (p & rop->k[5]), v = rop->k[0] ^ (p & rop->k[4]);
    combine_bits(s, r->left * s->bpp, r->right * s->bpp, r->top, r->bottom, a, v);
}

static void brush_row(struct dc *d, const struct brush_fill *f, const struct rop *rop, int x, int y, int n);

/* so many pixels, or 4 rows, are worth a call into the driver of the chip */
#define CHIP_PIXELS 64

/* A rectangle worth a call into the display driver, which it fills with v:
 * the short way when one visible rectangle holds the DC. 0: not so */
static int fill_quick(struct dc *d, const RECT *rc, u32 v, u32 code)
{
    RECT x;
    if (!on_chip(d->s) || d->eff.n != 1 || !drv_can(code, drv_plain(v)) || !rc_and(&x, rc, &d->eff.r[0]) ||
        (x.bottom - x.top < 4 && (x.right - x.left) * (x.bottom - x.top) < CHIP_PIXELS))
        return 0;
    gdi_over(d, rc);
    gdi_chip(d->s);
    return drv_fill(d->s, &x, v, code);
}

void fill_rects(struct dc *d, const RECT *rc, int n, u32 v, int rop2)
{
    struct surf *s = d->s;
    int copy8 = rop2 == R2_COPYPEN && s->bpp == 8;
    int drv = on_chip(s) && drv_can(rop2_code(rop2), drv_plain(v));
    int hw = drv || (!drv_on && accel_on && s->is_screen && rop2 == R2_COPYPEN);
    if (rop2 == R2_NOP)
        return;
    if (gdi_told(d))
        for (int i = 0; i < n; i++)
            gdi_over(d, &rc[i]);
    if (hw)
        gdi_chip(s);                /* the CPU waits for the blitter only when it draws */
    else
        begin(d);
    struct rop rop;
    if (!copy8 && (rop2 != R2_COPYPEN || s->bpp < 16))      /* pixels that are combined or shared */
        rop_set(&rop, rop2_code(rop2));
    int many = d->eff.n >= 8 && clip_ordered(d);
    for (; n > 0; n--, rc++)
        for (int i = many ? area_first(&d->eff, rc->top) : 0; i < d->eff.n; i++) {
            RECT x;
            if (!rc_and(&x, &d->eff.r[i], rc)) {
                if (many && d->eff.r[i].top >= rc->bottom)
                    break;
                continue;
            }
            if (hw && (x.bottom - x.top >= 4 || (x.right - x.left) * (x.bottom - x.top) >= CHIP_PIXELS)) {
                if (drv ? drv_fill(s, &x, v, rop2_code(rop2)) : accel_fill(&x, v))
                    continue;
                if (drv && x.right - x.left == 1 && drv_upright(s, &x, v, rop2))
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
            combine_rect(s, &x, v, &rop);
        }
}
void fill_rect(struct dc *d, const RECT *rc, u32 v, int rop2) { fill_rects(d, rc, 1, v, rop2); }

static void plot(struct dc *d, int x, int y, u32 v)
{
    if (area_hit(&d->eff, x, y)) {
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
static int brush_tile16(struct surf *s, COLORREF c, u32 *solid, u32 tile[16])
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

/* A solid brush on a black and white one-bit surface: as many of the 64
 * pixels of an 8 by 8 tile are white as the colour is light, green
 * counting twice. A surface of two other colours takes the nearest. */
static int brush_tile1(struct surf *s, COLORREF c, u32 *solid, u32 tile[64])
{
    static const u8 four[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };   /* which four pixels turn white first */
    const RGBQUAD *p = s->pal;
    int zero = p[0].rgbRed | p[0].rgbGreen | p[0].rgbBlue, white = zero ? 0 : 1;
    if (s->npal != 2 || (p[white].rgbRed & p[white].rgbGreen & p[white].rgbBlue) != 255
        || p[!white].rgbRed || p[!white].rgbGreen || p[!white].rgbBlue)
        return 0;
    int n = (GetRValue(c) + 2 * GetGValue(c) + GetBValue(c) + 4) / 16;
    if (n == 0 || n == 64) {
        *solid = (u32)(n ? white : !white);
        return 0;
    }
    for (int i = 0; i < 64; i++) {
        int x = i & 7, y = i >> 3;
        int rank = 4 * four[(y & 3) * 4 + (x & 3)] + (x >> 2 == y >> 2 ? y >> 2 : 2 + (y >> 2));
        int k = (x ^ (y & 1) * 2) & 3;
        int on = n == 16 ? !k : n == 48 ? k != 2 : rank < n;      /* a quarter and three have tiles of their own */
        tile[i] = (u32)(on ? white : !white);
    }
    return 8;
}

/* The hatches as Windows 98 draws them (docs/cleanroom/hatches.md), the
 * left pixel in the top bit */
static const u8 hatches[HS_DIAGCROSS + 1][8] = {
    { 0, 0, 0, 0, 0xFF, 0, 0, 0 },                              /* HS_HORIZONTAL */
    { 8, 8, 8, 8, 8, 8, 8, 8 },                                 /* HS_VERTICAL */
    { 0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01 },         /* HS_FDIAGONAL */
    { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80 },         /* HS_BDIAGONAL */
    { 8, 8, 8, 8, 0xFF, 8, 8, 8 },                              /* HS_CROSS */
    { 0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81 },         /* HS_DIAGCROSS */
};

/* A pattern with DIB_PAL_COLORS: its colours come from the palette that
 * the DC has when it draws; black past the palette's end */
static void pattern_palette(struct dc *d, struct surf *p, const struct brush_dib *b)
{
    struct gobj *o = obj_get(d->pal, O_PAL);
    const struct gpal *g = o ? o->u.pal : NULL;
    const WORD *entry = (const WORD *)(b->data + ((const BITMAPINFOHEADER *)b->data)->biSize);
    int n = imin(p->npal, (int)((const u8 *)(b->data + b->hdr) - (const u8 *)entry) / 2);
    for (int i = 0; i < n; i++) {
        int k = entry[i];
        p->pal[i] = g && k < (int)g->n ? pe_quad(g->e[k]) : (RGBQUAD){ 0 };
    }
    surf_colors(p);
}

/* The last few solid brushes as this screen or bitmap shows them: programs
 * draw with the same ones again and again, and a dithered one takes 64
 * colours to look up. Only for 8 bits a pixel with the static colours and
 * for 16. */
struct solid_brush {
    COLORREF c;
    u32 key;                        /* the format: 0: nothing here */
    int dither;                     /* as in struct brush_fill */
    u32 solid, tile[64];
};

static const struct solid_brush *solid_brush(struct surf *s, COLORREF c)
{
    static struct solid_brush last[8];
    u32 key;
    if (c & 0xFF000000)
        return NULL;
    if (s->bpp == 16)
        key = s->gmask << 2 | 1;
    else if (static_screen(s))
        key = screen_pal_gen << 2 | 2;
    else
        return NULL;
    struct solid_brush *b = &last[(c + (c >> 7) + (c >> 14)) & 7];
    if (b->c != c || b->key != key) {
        b->solid = s->bpp == 16 ? point_pixel(s, c) : 0;
        b->dither = s->bpp == 16 ? brush_tile16(s, c, &b->solid, b->tile) ? 4 : 0 : brush_tile8(c, &b->solid, b->tile);
        b->c = c;
        b->key = key;
    }
    return b;
}

/* a brush's colour: PALETTEINDEX is looked up first, so that it is dithered too */
static COLORREF brush_rgb(const struct dc *d, COLORREF c)
{
    return c >> 24 && !(d->s->bpp == 8 && d->s->pal_is_screen) ? dc_rgb(d, c) : c;
}

/* a brush that is one pixel value on d: 1 and *v */
static int brush_plain(struct dc *d, HBRUSH hb, u32 *v)
{
    struct gobj *o = obj_get(hb, O_BRUSH);
    if (!o || o->u.brush.style != BS_SOLID || o->u.brush.unfit)
        return 0;
    const struct solid_brush *b = solid_brush(d->s, brush_rgb(d, o->u.brush.color));
    if (!b || b->dither)
        return 0;
    *v = b->solid;
    return 1;
}

/* What a brush that repeats after 8 pixels and rows looks like on a surface,
 * the last few of them, each at its number mod 8: programs draw with the same
 * ones again and again, and to make one takes longer than a small rectangle.
 * The number tells mix_line and the display driver's brushes (drv_tile)
 * what they have made of it. */
#define LOOKS 8
static struct look {
    u32 number;                     /* 0: nothing here */
    struct look_key {
        u32 what, kind;             /* a colour or the brush's serial number */
        u32 text, bk;               /* the DC's, where they matter */
        u32 place;                  /* of the brush's origin in the period */
        u32 form, red, green, gen;  /* the surface's format, the screen's palette */
    } key;
    struct brush_lines lines;
} looks[LOOKS];

static inline int same_look(const struct look_key *a, const struct look_key *b)
{
    const u32 *p = (const u32 *)a, *q = (const u32 *)b;
    u32 v = 0;
#pragma GCC unroll 16
    for (unsigned i = 0; i < sizeof *a / 4; i++)
        v |= p[i] ^ q[i];
    return !v;
}

static struct look *brush_look(const struct dc *d, const struct gobj *o, int x, int y)
{
    static u32 newest;
    const struct surf *s = d->s;
    const struct brush *b = &o->u.brush;
    struct look_key k;
    if (s->bpp < 8 || (s->bpp == 8 && !s->pal_is_screen))
        return NULL;
    k.text = k.bk = 0;
    k.kind = (u32)b->style << 8;
    k.what = b->color;
    if (b->style == BS_HATCHED) {
        k.kind |= (u32)b->hatch;
        k.bk = d->bk;
    } else if (b->style == BS_PATTERN) {
        const struct gobj *p = obj_get(b->pattern, O_BITMAP);
        if (!p || (8 % p->u.bmp->w) || (8 % p->u.bmp->h) || (b->dib && b->dib->use == DIB_PAL_COLORS))
            return NULL;            /* the last looks as the DC's palette says */
        k.what = o->serial;
        k.text = d->text;
        k.bk = d->bk;
    } else if (b->style != BS_SOLID) {
        return NULL;
    }
    if (s->bpp == 8 && ((k.text | k.bk | (b->style == BS_PATTERN ? 0 : k.what)) & 0xFF000000))
        return NULL;                /* the same: an entry of it */
    k.place = (u32)((d->org_x + x) & 7) | (u32)((d->org_y + y) & 7) << 3;
    k.form = (u32)s->bpp | (u32)pal_nostatic() << 8;
    k.red = s->rmask;
    k.green = s->gmask;
    k.gen = screen_pal_gen;
    for (int i = 0; i < LOOKS; i++) {
        struct look *l = &looks[(newest - (u32)i) % LOOKS];
        if (l->key.what == k.what && l->number && same_look(&l->key, &k))
            return l;
    }
    if (!++newest)
        newest++;
    struct look *l = &looks[newest % LOOKS];
    l->number = newest;
    l->key = k;
    l->lines.made = 0;
    return l;
}

static u32 look_number(const struct dc *d, const struct gobj *o, const struct brush_fill *f)
{
    const struct look *l = brush_look(d, o, f->x, f->y);
    return l ? l->number : 0;
}

/* Prepare the brush once per primitive. Its phase always comes from the
 * destination, even when the caller clips or reverses a scan line. */
void prepare_brush(struct dc *d, HBRUSH hb, struct brush_fill *f)
{
    struct gobj *o = obj_get(hb, O_BRUSH);
    if (o && o->u.brush.unfit)          /* drawing goes on with the DC's own */
        o = obj_get(hb = d->brush, O_BRUSH);
    struct brush *b = o ? &o->u.brush : NULL;
    f->empty = !b || b->style == BS_NULL;
    f->own.made = 0;
    f->look = 0;
    f->hatch = NULL;
    f->pattern = NULL;
    f->dither = 0;
    f->gaps = NULL;
    f->x = hb == d->brush ? d->sel_x : d->brush_x;
    f->y = hb == d->brush ? d->sel_y : d->brush_y;
    f->solid = 0;
    if (!b)
        return;
    const COLORREF color = brush_rgb(d, b->color);
    const struct solid_brush *known = b->style == BS_SOLID ? solid_brush(d->s, color) : NULL;
    if (known) {
        f->solid = known->solid;
        f->dither = known->dither;
        if (f->dither) {
            memcpy(f->tile, known->tile, (unsigned)(f->dither * f->dither) * sizeof f->tile[0]);
            f->look = look_number(d, o, f);
        }
        return;
    }
    f->solid = dc_color(d, b->color);
    if (b->style == BS_HATCHED) {
        u32 bk = dc_color(d, d->bk);
        if (bk == f->solid)
            return;
        f->hatch = hatches[b->hatch];
        f->bk = bk;
        f->dither = 8;
        f->look = look_number(d, o, f);
        return;
    }
    if (b->style == BS_PATTERN) {
        struct gobj *bmp = obj_get(b->pattern, O_BITMAP);
        if (bmp) {
            f->pattern = bmp->u.bmp;
            if (f->pattern->w > 8 || f->pattern->h > 8) {   /* no brush of the driver's: the origin is the DC's now */
                f->x = d->brush_x;
                f->y = d->brush_y;
            }
        }
        f->bits = b->bits;
        f->look = look_number(d, o, f);
        if (bmp && b->dib && b->dib->use == DIB_PAL_COLORS && b->bits <= 8)
            pattern_palette(d, bmp->u.bmp, b->dib);
    } else if (b->style == BS_SOLID && d->s->bpp == 1) {
        if (!(color >> 24))
            f->dither = brush_tile1(d->s, color, &f->solid, f->tile);
    }
}

/* Shapes, paths and regions leave the pixels between a hatch's lines
 * under a transparent background; PatBlt and the blits never do. */
void prepare_shape(struct dc *d, HBRUSH hb, struct brush_fill *f)
{
    struct gobj *o = d->bkmode == TRANSPARENT ? obj_get(hb, O_BRUSH) : NULL;
    prepare_brush(d, hb, f);
    if (o && o->u.brush.style == BS_HATCHED) {
        f->gaps = hatches[o->u.brush.hatch];
        f->look = 0;
        f->dither = 8;
    }
}

/* the pixel of a pattern's bitmap that lies at (x, y) */
static u32 pattern_px(struct dc *d, const struct brush_fill *f, int x, int y)
{
    int tx = (int)((unsigned)x - d->org_x - f->x);
    int ty = (int)((unsigned)y - d->org_y - f->y);
    struct surf *p = f->pattern;
    return px_get(p, (tx % p->w + p->w) % p->w, (ty % p->h + p->h) % p->h);
}

static u32 brush_px(struct dc *d, const struct brush_fill *f, int x, int y)
{
    if (!f->pattern && !f->dither)
        return f->solid;
    int tx = (int)((unsigned)x - d->org_x - f->x);
    int ty = (int)((unsigned)y - d->org_y - f->y);
    if (f->hatch)
        return f->hatch[ty & 7] << (tx & 7) & 0x80 ? f->solid : f->bk;
    if (f->dither == 8)
        return f->tile[(ty & 7) * 8 + (tx & 7)];
    if (f->dither)
        return f->tile[(ty & 3) * 4 + (tx & 3)];
    struct surf *p = f->pattern;
    u32 v = pattern_px(d, f, x, y);
    if (p->bpp == 1) {
        /* Only the driver's 8x8 tile takes the DC colours between
         * monochrome DDBs. Larger patterns keep their bits. */
        COLORREF c = v ? d->bk : d->text;
        if (!f->bits && d->s->bpp == 1 && !d->s->plain) {
            if (p->w > 8 || p->h > 8)
                return v;
            if (c >> 24 == 1 && d->pal == stock(DEFAULT_PALETTE))
                return (c & 0xffff) < 20 ? c & 1 : 0;
        }
        return dc_color(d, c);
    }
    return f->bits ? bmp_color(d->s, px_rgb(p, v), f->bits <= 8) : px_color(d->s, px_rgb(p, v));
}

/* The next rows of a call in parts, [*lo, *hi) being what is left: band
 * pixels of them, from the bottom if the call goes that way. */
static void band_take(int *lo, int *hi, int up, int w, int band, int *top, int *bottom)
{
    int n = imax(1, band / imax(1, w));
    *top = *lo;
    *bottom = *hi;
    if (*hi - *lo <= n) {
        *lo = *hi;
    } else if (up) {
        *top = *hi -= n;
    } else {
        *bottom = *lo += n;
    }
}
/* rows that are drawn a dword at a time: some 3 ms on a 486 */
#define BAND_ROWS 8192

/* A row of pixels in the surface's own format, PACKED bytes at most at a
 * time, combined a dword at a time. For 8 bits a pixel and more. */
#define PACKED 512
static void pack_put(u8 *p, int i, int bypp, u32 v)
{
    switch (bypp) {
    case 1: p[i] = (u8)v; break;
    case 2: ((u16 *)p)[i] = (u16)v; break;
    case 3: p += i * 3; p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); break;
    default: ((u32 *)p)[i] = v; break;
    }
}

/* The brush in a row, two periods of eight pixels from an x that is a multiple
 * of 8 on, if it repeats after 8 pixels and rows; else NULL. Made when it is
 * first asked for: f's DC stays the same until the next prepare_brush. */
static const u8 *brush_line(struct dc *d, const struct brush_fill *f, int y, int bypp)
{
    struct look *l = &looks[f->look % LOOKS];
    struct brush_lines *m = f->look && l->number == f->look ? &l->lines : (struct brush_lines *)&f->own;
    const int k = y & 7;
    u8 *line = m->line[k];
    if (m->made >> k & 1)
        return line;
    if (f->gaps || (!f->dither && (!f->pattern || (8 % f->pattern->w) || (8 % f->pattern->h))))
        return NULL;
    if (f->hatch) {
        const int bits = f->hatch[(k - d->org_y - f->y) & 7], tx = -d->org_x - f->x;
        for (int i = 0; i < 8; i++)
            pack_put(line, i, bypp, bits << ((tx + i) & 7) & 0x80 ? f->solid : f->bk);
    } else if (f->dither) {
        const int last = f->dither == 8 ? 7 : 3, tx = -d->org_x - f->x;
        const u32 *from = &f->tile[((k - d->org_y - f->y) & last) * (last + 1)];
        for (int i = 0; i < 8; i++)
            pack_put(line, i, bypp, from[(tx + i) & last]);
    } else {
        int mono = f->pattern->bpp == 1;
        if (mono && !m->made) {         /* its two colours are looked up once */
            m->ink[0] = dc_color(d, d->text);
            m->ink[1] = dc_color(d, d->bk);
        }
        for (int i = 0; i < 8; i++)
            pack_put(line, i, bypp, mono ? m->ink[pattern_px(d, f, i, k)] : brush_px(d, f, i, k));
    }
    memcpy(line + 8 * bypp, line, 8u * (unsigned)bypp);
    m->made |= (u8)(1 << k);
    return line;
}

/* bytes of such a line to q, from its byte at < 8 * bypp on */
static void line_put(u8 *q, const u8 *line, int at, int bytes, int bypp)
{
    const int period = 8 * bypp;
    const dword_ *v = (const dword_ *)(line + at);
    if (bypp <= 2 && bytes >= 32) {
        const u32 a = v[0], b = v[1], c = bypp == 1 ? a : v[2], e = bypp == 1 ? b : v[3];
        for (; bytes >= 32; bytes -= 32, q += 32) {
            dword_ *w = (dword_ *)q;
            w[0] = a; w[1] = b; w[2] = c; w[3] = e;
            w[4] = a; w[5] = b; w[6] = c; w[7] = e;
        }
    }
    for (; bytes >= period; bytes -= period, q += period) {
        dword_ *w = (dword_ *)q;
        w[0] = v[0]; w[1] = v[1];
        if (bypp == 1)
            continue;
        w[2] = v[2]; w[3] = v[3];
        if (bypp == 2)
            continue;
        w[4] = v[4]; w[5] = v[5];
        if (bypp == 3)
            continue;
        w[6] = v[6]; w[7] = v[7];
    }
    const u8 *p = (const u8 *)v;
    for (; bytes >= 4; bytes -= 4, q += 4, p += 4)
        *(dword_ *)q = *(const dword_ *)p;
    if (bytes & 2) {
        *(half_ *)q = *(const half_ *)p;
        q += 2, p += 2;
    }
    if (bytes & 1)
        *q = *p;
}

/* A visible rectangle of the surface in the brush; 0: it is none of those */
static int lines_put(struct dc *d, const struct brush_fill *f, const RECT *x)
{
    struct surf *s = d->s;
    const int bypp = s->bpp / 8, bytes = (x->right - x->left) * bypp, at = (x->left & 7) * bypp;
    const u8 *line[8];
    if (!bypp)
        return 0;
    for (int y = x->top; y < x->bottom && y < x->top + 8; y++)
        if (!(line[y & 7] = brush_line(d, f, y, bypp)))
            return 0;
    u8 *q = row(s, x->top) + x->left * bypp;
    int y = x->top;
    if (bytes >= 4 && bytes <= 8) {     /* one or two stores a row, which may overlap */
        for (; y < x->bottom; y++, q += s->pitch) {
            const u8 *p = line[y & 7] + at;
            *(dword_ *)q = *(const dword_ *)p;
            if (bytes > 4)
                *(dword_ *)(q + bytes - 4) = *(const dword_ *)(p + bytes - 4);
        }
    } else if (bytes < 4) {
        for (; y < x->bottom; y++, q += s->pitch) {
            const u8 *p = line[y & 7] + at;
            if (bytes >= 2)
                *(half_ *)q = *(const half_ *)p;
            if (bytes & 1)
                q[bytes - 1] = p[bytes - 1];
        }
    }
    for (; y < x->bottom; y++, q += s->pitch)
        line_put(q, line[y & 7], at, bytes, bypp);
    return 1;
}

/* the brush's n pixels from (x, y): one period of it, repeated */
static void brush_pack(struct dc *d, const struct brush_fill *f, int x, int y, int n, int bypp, u8 *out)
{
    const u8 *line = f->pattern || f->dither ? brush_line(d, f, y, bypp) : NULL;
    if (line) {
        line_put(out, line, (x & 7) * bypp, n * bypp, bypp);
        return;
    }
    int period = f->dither ? f->dither : f->pattern ? f->pattern->w : 1, k = imin(n, period);
    for (int i = 0; i < k; i++)
        pack_put(out, i, bypp, brush_px(d, f, x + i, y));
    int i = k * bypp, bytes = n * bypp;
    int one = i, back = one;            /* whole periods, four bytes or more */
    while (back < 4)
        back += one;
    for (; i < bytes && i < back; i++)
        out[i] = out[i - one];
    for (; i + 4 <= bytes; i += 4)
        *(dword_ *)(out + i) = *(dword_ *)(out + i - back);
    for (; i < bytes; i++)
        out[i] = out[i - back];
}

/* q = rop(p, s, q) for so many bytes; mask: the bits of a dword that a
 * pixel keeps. s: NULL when the operation has no source. */
static void rop_bytes(u8 *q, const u8 *p, const u8 *s, int bytes, const struct rop *rop, u32 mask)
{
    int i = 0;
    if (s)
        for (; i + 4 <= bytes; i += 4)
            *(dword_ *)(q + i) = rop_do(rop, *(const dword_ *)(p + i), *(const dword_ *)(s + i), *(dword_ *)(q + i)) & mask;
    else {
        u32 k0 = rop->k[0], k1 = rop->k[1], k4 = rop->k[4], k5 = rop->k[5];
        for (; i + 4 <= bytes; i += 4) {
            u32 v = *(dword_ *)(q + i), b = *(const dword_ *)(p + i);
            *(dword_ *)(q + i) = (k0 ^ (v & k1) ^ (b & (k4 ^ (v & k5)))) & mask;
        }
    }
    for (; i < bytes; i++)
        q[i] = (u8)rop_do(rop, p[i], s ? s[i] : 0, q[i]);
}

#include "draw/mix.inc"
#include "draw/mixcode.inc"

/* n pixels from (x, y), all visible: the brush under an operation without
 * a source */
static void brush_row(struct dc *d, const struct brush_fill *f, const struct rop *rop, int x, int y, int n)
{
    struct surf *s = d->s;
    int bypp = s->bpp / 8, copy = rop->code == 0xF0;
    if (f->gaps) {
        int tx = (int)((unsigned)x - d->org_x - f->x);
        u8 bits = f->gaps[((unsigned)y - d->org_y - f->y) & 7];
        if (bits == 0xFF) {
            struct brush_fill line;
            line.pattern = NULL;
            line.dither = line.own.made = 0;
            line.gaps = NULL;
            line.solid = f->solid;
            brush_row(d, &line, rop, x, y, n);
        } else if (bits) {
            u32 m = bpp_mask(s->bpp);
            for (; n > 0; n--, x++, tx++)
                if (bits << (tx & 7) & 0x80)
                    px_put(s, x, y, copy ? f->solid : rop_do(rop, f->solid, 0, px_get(s, x, y)) & m);
        }
        return;
    }
    if (!bypp) {
        u32 m = bpp_mask(s->bpp);
        for (; n > 0; n--, x++) {
            u32 p = brush_px(d, f, x, y);
            px_put(s, x, y, copy ? p : rop_do(rop, p, 0, px_get(s, x, y)) & m);
        }
        return;
    }
    u32 buf[PACKED / 4];
    u8 *q = row(s, y) + x * bypp;
    int most = PACKED / bypp, same = !f->pattern && !f->dither;
    const u8 *line = copy && !same ? brush_line(d, f, y, bypp) : NULL;
    if (line) {
        line_put(q, line, (x & 7) * bypp, n * bypp, bypp);
        return;
    }
    const struct mix *m = copy ? NULL : mix_line(d, f, rop, y, bypp, n * bypp);
    if (m) {
        mix_row(q, NULL, x, n, bypp, m);
        return;
    }
    for (int done = 0; done < n; done += most, q += most * bypp) {
        int k = imin(n - done, most);
        if (!done || !same)
            brush_pack(d, f, x + done, y, k, bypp, (u8 *)buf);
        if (copy)
            memcpy(q, buf, (unsigned)(k * bypp));
        else
            rop_bytes(q, (u8 *)buf, NULL, k * bypp, rop, bypp == 4 ? 0xFFFFFF : ~0u);
    }
}

static void fill_brush(struct dc *d, const RECT *rc, const struct brush_fill *f, u32 code, struct part *part);
static int tile_quick(struct dc *d, const RECT *rc, HBRUSH hb, u32 code);
static int tile_fits(const RECT *x);

/* What the last fill by the display driver came from. Charts, tables and
 * selections make many alike, and to find the brush again takes longer
 * than the chip's part. */
static struct fill_key {
    const struct dc *d;
    HBRUSH hb;
    u32 serial, code;
    int tile;                       /* an 8 x 8 one: the rest matters too */
    COLORREF text, bk;
    int x, y;                       /* of the brush's origin on the screen */
    u32 gen;                        /* the palette at 8 bits */
    int nostatic;
    u32 n;                          /* drv_fills */
} filled;

/* the brush's origin */
static inline int fill_x(const struct dc *d, HBRUSH hb) { return d->org_x + (hb == d->brush ? d->sel_x : d->brush_x); }
static inline int fill_y(const struct dc *d, HBRUSH hb) { return d->org_y + (hb == d->brush ? d->sel_y : d->brush_y); }

static void fill_note(struct dc *d, HBRUSH hb, u32 code, int tile)
{
    const struct gobj *o = obj_get(hb, O_BRUSH);
    filled.d = NULL;                    /* not so again */
    if (!o || !d->s->is_screen)
        return;
    filled = (struct fill_key){ d, hb, o->serial, code, tile, d->text, d->bk, fill_x(d, hb), fill_y(d, hb),
                                screen_pal_gen, pal_nostatic(), drv_fills };
}

/* 1: done. Before brush_rect, whose way is the long one. */
static __attribute__((noinline)) int fill_again(struct dc *d, const RECT *rc, HBRUSH hb, u32 code)
{
    const struct gobj *o;
    RECT x;
    if (filled.d != d || filled.hb != hb || filled.code != code || d->eff.n != 1 || !d->s->is_screen ||
        !(o = obj_get(hb, O_BRUSH)) || o->serial != filled.serial)
        return 0;
    if (d->s->bpp == 8 && (filled.gen != screen_pal_gen || filled.nostatic != pal_nostatic()))
        return 0;
    if (filled.tile && (filled.text != d->text || filled.bk != d->bk || filled.x != fill_x(d, hb) || filled.y != fill_y(d, hb)))
        return 0;
    if (!rc_and(&x, rc, &d->eff.r[0]) ||
        (filled.tile ? !tile_fits(&x) : x.bottom - x.top < 4 && (x.right - x.left) * (x.bottom - x.top) < CHIP_PIXELS))
        return 0;
    gdi_over(d, rc);
    gdi_chip(d->s);
    return drv_again(&x, filled.n);
}

void brush_rect(struct dc *d, const RECT *rc, HBRUSH hb, DWORD rop, struct part *part)
{
    u32 code = rop >> 16 & 0xFF;
    if (code == 0x00 || code == 0xFF) { /* every bit, whatever colour an index has: RGB555's spare one too */
        fill_rect(d, rc, code ? ~0u >> (d->s->bpp < 32 ? 32 - d->s->bpp : 0) : 0, R2_COPYPEN);
        return;
    }
    struct brush_fill f;
    const int no_source = !uses_src(code);
    if ((code == 0xF0 || (no_source && code != 0x55 && on_chip(d->s))) && brush_plain(d, hb, &f.solid)) {
        if (fill_quick(d, rc, f.solid, code)) {
            fill_note(d, hb, code, 0);
            return;
        }
        if (code == 0xF0) {
            fill_rect(d, rc, f.solid, R2_COPYPEN);
            return;
        }
    }
    if (code == 0x55) {                 /* the brush does not matter */
        if (fill_quick(d, rc, 0, code))
            return;
        f.pattern = NULL;
        f.dither = f.empty = f.own.made = 0;
        f.gaps = NULL;
        f.solid = 0;
    } else {
        if (no_source && tile_quick(d, rc, hb, code)) {
            fill_note(d, hb, code, 1);
            return;
        }
        prepare_brush(d, hb, &f);
    }
    fill_brush(d, rc, &f, code, part);
}

/* n pixels in a row or a column, step bytes apart, four a turn: v != 0 is put in by XOR */
static void grey_line(u8 *p, int step, int n, int bypp, u32 v)
{
#define LINE(put) do { \
        for (; n >= 4; n -= 4) { \
            put; p += step; put; p += step; put; p += step; put; p += step; \
        } \
        for (; n > 0; n--, p += step) { \
            put; \
        } \
    } while (0)
    if (bypp == 1)
        LINE(*p ^= (u8)v);
    else if (bypp == 2)
        LINE(*(u16 *)p ^= (u16)v);
    else if (bypp == 3)
        LINE((*(u16 *)p ^= (u16)v, p[2] ^= (u8)(v >> 16)));
    else
        LINE(*(u32 *)p = (*(u32 *)p & 0xFFFFFF) ^ v);
#undef LINE
}

/* USER32's DrawFocusRect: PATINVERT with an 8 x 8 grey brush, whose pixels
 * alternate between the DC's text and background colours */
static void grey_xor(struct dc *d, const RECT *rc, const u32 px[2])
{
    struct surf *s = d->s;
    for (int i = 0; i < d->eff.n; i++) {
        RECT x;
        if (!rc_and(&x, &d->eff.r[i], rc))
            continue;
        int phase = x.left - d->org_x - d->brush_x + x.top - d->org_y - d->brush_y, bypp = s->bpp / 8;
        int w = x.right - x.left;
        if (w == 1 && bypp) {              /* the upright sides: every other row in the one colour, then in the other */
            for (int k = 0; k < 2 && x.top + k < x.bottom; k++)
                if (px[(phase + k) & 1])
                    grey_line(row(s, x.top + k) + x.left * bypp, 2 * s->pitch, (x.bottom - x.top - k + 1) / 2, bypp,
                              px[(phase + k) & 1]);
            continue;
        }
        for (int y = x.top; y < x.bottom; y++, phase++) {
            u32 a = px[phase & 1], b = px[~phase & 1];
            if (bypp == 1 || bypp == 2) {       /* as whole dwords */
                u32 v = bypp == 1 ? ((a & 0xFF) | (b & 0xFF) << 8) * 0x10001u : (a & 0xFFFF) | b << 16;
                combine_bits(s, x.left * s->bpp, x.right * s->bpp, y, y + 1, ~0u, v);
                continue;
            }
            for (int k = 0; k < 2; k++) {       /* every other pixel in the one colour, then in the other */
                u32 v = k ? b : a;
                if (!v)
                    continue;
                if (bypp)
                    grey_line(row(s, y) + (x.left + k) * bypp, 2 * bypp, (x.right - x.left - k + 1) / 2, bypp, v);
                else
                    for (int at = x.left + k; at < x.right; at += 2)
                        px_put(s, at, y, px_get(s, at, y) ^ v);
            }
        }
    }
}

void shape_rect(struct dc *d, const RECT *rc, HBRUSH hb)
{
    struct brush_fill f;
    prepare_shape(d, hb, &f);
    fill_brush(d, rc, &f, 0xF0, NULL);
}

/* The brush as the 8 x 8 pixels that a display driver takes, where they
 * lie on the screen: 0, it does not repeat after 8 or has gaps. */
static int brush_tile(struct dc *d, const struct brush_fill *f, u8 px[8 * 8 * 4])
{
    const int bypp = d->s->bpp / 8, bytes = 8 * bypp;
    for (int k = 0; k < 8; k++) {
        const u8 *line = brush_line(d, f, k, bypp);
        if (!line)
            return 0;
        memcpy(px + k * bytes, line, (unsigned)bytes);
    }
    return 1;
}

/* the smallest rectangle for which a pattern is worth the driver's call */
#define TILE_ROWS 8
#define TILE_PIXELS 256

static int tile_fits(const RECT *x)
{
    int h = x->bottom - x->top;
    return h >= TILE_ROWS && h * (x->right - x->left) >= TILE_PIXELS;
}

/* As fill_quick: a rectangle of the screen under a pattern that the driver
 * knows. 0: not so */
static int tile_quick(struct dc *d, const RECT *rc, HBRUSH hb, u32 code)
{
    RECT x;
    const struct gobj *o;
    if (!d->s->is_screen || d->eff.n != 1 || !drv_can(code, 1) || !rc_and(&x, rc, &d->eff.r[0]) || !tile_fits(&x) ||
        !(o = obj_get(hb, O_BRUSH)) || o->u.brush.unfit)
        return 0;
    const int own = hb == d->brush;
    const struct look *l = brush_look(d, o, own ? d->sel_x : d->brush_x, own ? d->sel_y : d->brush_y);
    if (!l || !drv_tile_known(l->number))
        return 0;
    gdi_over(d, rc);
    cursor_hide();
    return drv_tile(&x, l->number, NULL, code);
}

/* The parts of rc on the screen that the display driver fills; the others
 * are left in *rest. 1: nothing is left. */
static int fill_driver(struct dc *d, const RECT *rc, const struct brush_fill *f, u32 code, struct area *rest)
{
    u8 px[8 * 8 * 4];
    int ready = 0;
    rest->n = 0;
    for (int i = 0; i < d->eff.n; i++) {
        RECT x;
        if (!rc_and(&x, &d->eff.r[i], rc))
            continue;
        if (tile_fits(&x) && drv_can(code, 1)) {
            if (!ready)
                ready = brush_tile(d, f, px) ? 1 : -1;
            if (ready > 0) {
                cursor_hide();
                if (drv_tile(&x, f->look, px, code))
                    continue;
            }
        }
        area_put(rest, x.left, x.top, x.right, x.bottom);
    }
    return !rest->n;
}

static void fill_brush(struct dc *d, const RECT *rc, const struct brush_fill *f, u32 code, struct part *part)
{
    if (f->empty && (code == 0xF0 || code == 0x5A))
        return;
    int plain = !f->pattern && !f->dither && !f->gaps, no_source = !uses_src(code);
    if (plain && (code == 0xF0 || (on_chip(d->s) && no_source && drv_can(code, drv_plain(f->solid))))) {
        fill_rect(d, rc, f->solid, rop2_of(code));
        return;
    }
    if (!part || !part->rows)
        gdi_over(d, rc);
    static struct area rest;              /* no turn is given before it is used up */
    const struct area *todo = &d->eff;
    if (!plain && d->s->is_screen && no_source && drv_can(code, 1)) {
        if (fill_driver(d, rc, f, code, &rest))
            return;
        todo = &rest;
        part = NULL;                    /* only what is small is left, or the driver's first refusals */
    }
    begin(d);
    struct rop r;
    rop_set(&r, code);
    RECT band;
    band = d->eff.box;
    int lo = imax(rc->top + (part ? part->rows : 0), band.top), hi = imin(rc->bottom, band.bottom);
    band = *rc;
    while (lo < hi) {
        int top = lo, bottom = hi;
        if (part)
            band_take(&lo, &hi, 0, rc->right - rc->left, BAND_ROWS, &top, &bottom);
        else
            lo = hi;
        band.top = top;
        band.bottom = bottom;
        int ordered = todo == &d->eff && clip_ordered(d);
        for (int i = ordered ? clip_first(d, band.top) : 0; i < todo->n; i++) {
            RECT x;
            if (ordered && todo->r[i].top >= band.bottom)
                break;
            if (!rc_and(&x, &todo->r[i], &band))
                continue;
            if (plain && no_source) {
                combine_rect(d->s, &x, f->solid, &r);
                continue;
            }
            if (code == 0xF0 && !f->gaps && lines_put(d, f, &x))
                continue;
            for (int y = x.top; y < x.bottom; y++)
                brush_row(d, f, &r, x.left, y, x.right - x.left);
        }
        if (part && lo < hi && turn_due()) {
            part->rows = lo - rc->top;
            part->more = 1;
            return;
        }
    }
}

/* SetPixel and GetNearestColor on a monochrome DDB return the blue
 * byte of an RGB request in the high byte, except that blue 255 gives
 * back the request itself. GetPixel reads the actual black or white. */
static COLORREF point_answer(struct surf *s, COLORREF c, u32 v)
{
    COLORREF rgb = point_rgb(s, v);
    if (s->bpp == 1 && !s->plain && !(c >> 24))
        return GetBValue(c) == 255 ? c : rgb | (c & 0xFF0000) << 8;
    return rgb;
}

EXPORT_TURN COLORREF WINAPI SetPixel(HDC h, int x, int y, COLORREF c)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    MF3(d, MFO_SETPIXEL, x, y, c);
    begin(d);
    u32 v = dc_color(d, c);
    int X = lx(d, x), Y = ly(d, y);
    if (gdi_told(d)) {
        RECT at = { X, Y, X + 1, Y + 1 };
        gdi_over(d, &at);
    }
    if (!area_hit(&d->eff, X, Y))
        return CLR_INVALID;
    px_put(d->s, X, Y, v);
    return point_answer(d->s, c, v);
}
EXPORT_TURN BOOL WINAPI SetPixelV(HDC h, int x, int y, COLORREF c) { GDI_TURN; return SetPixel(h, x, y, c) != CLR_INVALID; }

#define PIXEL_READ 32               /* waiting for the chip, and one from video memory (drv_weigh) */

EXPORT_TURN COLORREF WINAPI GetPixel(HDC h, int x, int y)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    if (MF_IS_WMF(d))
        return 0;
    int X = lx(d, x), Y = ly(d, y);
    if (!area_hit(&d->eff, X, Y))
        return CLR_INVALID;
    drv_weigh(d->s, -PIXEL_READ, 0);
    begin(d);
    return point_rgb(d->s, px_get(d->s, X, Y));
}

EXPORT COLORREF WINAPI GetNearestColor(HDC h, COLORREF c)
{
    struct dc *d = dc_get(h);
    if (!d)
        return CLR_INVALID;
    if (MF_IS_WMF(d))
        return 0;
    return point_answer(d->s, c, dc_color(d, c));
}

/* Share the inline pixel and raster operation helpers above. */
#include "draw/shapes.inc"
#include "draw/text.inc"
#include "draw/scale.inc"
#include "draw/rowcode.inc"
#include "draw/blit.inc"

/* the first pixel from x to end (excluded) that is v (is) or is not v */
static int px_find(struct surf *s, int y, int x, int end, u32 v, int is)
{
    if (s->bpp == 8) {
        const u8 *p = row(s, y);
        u8 b = (u8)v;
        if (is) {
            while (x < end && p[x] != b)
                x++;
            return x;
        }
        while (x < end && ((u32)(p + x) & 3) && p[x] == b)
            x++;
        if (((u32)(p + x) & 3) == 0)
            while (x + 4 <= end && *(const dword_ *)(p + x) == b * 0x01010101u)
                x += 4;
        while (x < end && p[x] == b)
            x++;
        return x;
    }
    if (s->bpp == 16) {
        const u16 *p = (const u16 *)row(s, y);
        u32 bits = s->gmask == 0x3E0 ? 0x7FFF : 0xFFFF;     /* WHITENESS sets the spare one */
        v &= bits;
        while (x < end && ((p[x] & bits) == v) != is)
            x++;
        return x;
    }
    while (x < end && (px_get(s, x, y) == v) != is)
        x++;
    return x;
}

/* What a flood fill looks for: pixels that are the colour (same) or are
 * not, inside the clipping region. Coordinates are those of the fill's
 * start, turns.ox and oy off the surface's. */
struct flood { struct turns t; u32 key; int same; const RECT *r; };

/* the first pixel from x to end that belongs to the area (in) or does not */
static int flood_find(struct flood *f, int x, int end, int y, int in)
{
    struct dc *d = f->t.d;
    x += f->t.ox;
    end += f->t.ox;
    y += f->t.oy;
    while (x < end) {
        f->r = gdi_hit(d, f->r, x, y);
        if (f->r) {
            int stop = imin(end, f->r->right);
            x = px_find(d->s, y, x, stop, f->key, in ? f->same : !f->same);
            if (x < stop)
                break;
            continue;
        }
        if (!in)
            break;
        /* outside: on to where the next visible rectangle begins */
        int next = end;
        for (int i = 0; i < d->eff.n; i++) {
            const RECT *r = &d->eff.r[i];
            if (y >= r->top && y < r->bottom && r->left > x)
                next = imin(next, r->left);
        }
        x = next;
    }
    return x - f->t.ox;
}

static int flood_in(struct flood *f, int x, int y) { return flood_find(f, x, x + 1, y, 1) == x; }

/* Flood fill with the brush: FLOODFILLBORDER fills out to the colour c,
 * FLOODFILLSURFACE the area of colour c around the point; inside the
 * clipping region only. Run by run, with a mark per pixel so a brush of
 * the same colour does not fill forever. A run is all of the area that
 * its row has there, so none meets a marked pixel on its way: only its
 * first pixel is looked up. */
EXPORT_TURN BOOL WINAPI ExtFloodFill(HDC h, int x, int y, COLORREF c, UINT t)
{
    GDI_TURN;
    struct dc *d = dc_get(h);
    if (!d || (t != FLOODFILLBORDER && t != FLOODFILLSURFACE))
        return FALSE;
    MF4(d, MFO_EXTFLOODFILL, x, y, c, t);
    int X = lx(d, x), Y = ly(d, y), w = d->s->w, ht = d->s->h;
    gdi_over(d, NULL);
    if (!area_hit(&d->eff, X, Y) || X < 0 || Y < 0 || X >= w || Y >= ht)
        return FALSE;
    drv_leave(d->s);
    begin(d);
    struct flood fl = { .key = dc_color(d, c), .same = t == FLOODFILLSURFACE };
    turns_init(&fl.t, h, d, turn_);
    struct brush_fill f;
    prepare_shape(d, d->brush, &f);
    if (!flood_in(&fl, X, Y))
        return FALSE;
    unsigned pitch = ((unsigned)w + 7) / 8;
    u8 *done = mem_alloc(pitch * (unsigned)ht);
    struct { int x, y; } *st = mem_alloc_raw(4096 * sizeof *st);
    if (!done || !st) {
        mem_free(done);
        mem_free(st);
        return FALSE;
    }
    #define DONE(m, px) ((m)[(px) >> 3] >> ((px) & 7) & 1)
    int n = 0;
    st[n].x = X; st[n++].y = Y;
    while (n) {
        n--;
        int py = st[n].y, l = st[n].x;
        u8 *m = done + (unsigned)py * pitch;
        if (DONE(m, l) || !flood_in(&fl, l, py))
            continue;
        int r = flood_find(&fl, l + 1, w, py, 0) - 1;
        while (l > 0 && flood_in(&fl, l - 1, py))
            l--;
        for (int i = l; i <= r;) {
            if (!(i & 7) && i + 7 <= r) {
                m[i >> 3] = 0xFF;
                i += 8;
            } else {
                m[i >> 3] |= (u8)(1u << (i & 7));
                i++;
            }
        }
        /* the rows above and below: one seed per run */
        for (int ny = py - 1; ny <= py + 1; ny += 2) {
            if (ny < 0 || ny >= ht)
                continue;
            m = done + (unsigned)ny * pitch;
            for (int i = l; i <= r;) {
                if (DONE(m, i)) {           /* filled, whatever its colour is now */
                    i += !(i & 7) && m[i >> 3] == 0xFF ? 8 : 1;
                    continue;
                }
                i = flood_find(&fl, i, r + 1, ny, 1);
                if (i > r)
                    break;
                if (DONE(m, i))
                    continue;
                if (n < 4096) {
                    st[n].x = i; st[n++].y = ny;
                }
                i = flood_find(&fl, i + 1, r + 1, ny, 0);
            }
        }
        gdi_span(fl.t.d, &f, l + fl.t.ox, r + 1 + fl.t.ox, py + fl.t.oy);
        if (n && turns_due(&fl.t)) {
            if (!draw_turn(&fl.t))
                break;
            d = fl.t.d;
            fl.key = dc_color(d, c);
            fl.r = NULL;
            prepare_shape(d, d->brush, &f);
        }
    }
    #undef DONE
    mem_free(st);
    mem_free(done);
    return TRUE;
}
EXPORT BOOL WINAPI FloodFill(HDC h, int x, int y, COLORREF c) { return ExtFloodFill(h, x, y, c, FLOODFILLBORDER); }
