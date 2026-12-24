/* The built-in DIBENG module: the DIB engine that Windows 95/98 display
 * minidrivers are built on, in 32-bit C behind 16-bit stubs. Drawing on
 * packed pixel surfaces of 1, 4, 8, 16, 24 and 32 bits per pixel: the
 * screen (a DIBENGINE header the minidriver fills) and memory bitmaps.
 * Specification: docs/cleanroom/win16-display.md, section 5.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

#define A(f, o) arg_w(f, o)
#define D(f, o) arg_d(f, o)

#define TYPE_DIBENG 0x5250          /* 'RP' */
#define TYPE_DIB 0x4449             /* 'ID': a DIB in memory */
#define DE_SELECTEDDIB 4
#define DE_MINIDRIVER 0x0001
#define DE_PALETTIZED 0x0002
#define DE_565 0x0040
#define DE_BUSY 0x0010
#define DE_VRAM 0x8000

struct dibengine {
    u16 type, width, height, widthbytes;
    u8 planes, bpp;
    u32 reserved1;
    s32 delta;
    segptr pdevice;
    u32 bitsoff;
    u16 bitssel, flags, version;
    segptr bmi;
    segptr begin_access, end_access;
    u32 driver_reserved;
} __attribute__((packed));

struct bitmap16 {                   /* GDI's physical bitmap (type 0) */
    s16 type;
    u16 width, height, widthbytes;
    u8 planes, bpp;
    segptr bits;
    u32 widthplanes;
    segptr pdevice;
    u16 segindex, scansegment, fillbytes, r4, r5;
} __attribute__((packed));

struct physbrush {                  /* the DDK's DIB_Brush1..32 */
    u8 flags, bpp;
    u16 style;
    u32 fg;
    u16 hatch;
    u32 bg;
    u8 mono[32], mask[32];
    u8 bits[256];
} __attribute__((packed));

struct physpen {
    u16 style;
    u8 flags, bpp;
    u32 mono, color;
} __attribute__((packed));

struct drawmode {
    s16 rop2, bkmode;
    u32 bkcolor, textcolor;
    s16 tbreakextra, breakextra, breakerr, breakrem, breakcount, charextra;
    u32 lbkcolor, ltextcolor;
} __attribute__((packed));

#define BR_SOLID 0x01               /* dp*BrushFlags COLORSOLID */
#define BR_MONOSOLID 0x02
#define LS_NOLINE 5

/* ------------------------------------------------------------- surfaces */

struct surf {
    u8 *bits;                       /* first scan line */
    s32 pitch;
    int w, h, bpp, is565;
    const u8 *pal;                  /* RGBQUAD colour table, or 0 */
    int ncolors;
    struct dibengine *de;           /* 0 for a GDI bitmap */
    segptr pdev;
    int dib;                        /* a packed DIB's bits: colours from pal */
    const u16 *xlat;                /* a DIB's colour indices -> physical, or 0 */
};

static segptr screen_pdev;          /* the last enabled display PDEVICE */
static u16 pal_xlat[256];
static int have_xlat;

static int get_surf(segptr pdev, struct surf *s)
{
    memset(s, 0, sizeof *s);
    s->pdev = pdev;
    void *p = w16_lin(pdev);
    if (!p)
        return 0;
    if (*(u16 *)p == TYPE_DIBENG) {
        struct dibengine *de = p;
        s->de = de;
        s->bits = (u8 *)(w16_sel_base(de->bitssel) + de->bitsoff);
        s->pitch = de->delta ? de->delta : de->widthbytes;
        s->w = de->width;
        s->h = de->height;
        s->bpp = de->bpp;
        s->is565 = (de->flags & DE_565) != 0;
        if (de->bmi && s->bpp <= 8) {
            const u8 *bi = w16_lin(de->bmi);
            s->pal = bi + *(u32 *)bi;
            s->ncolors = 1 << s->bpp;
        }
    } else if (*(s16 *)p == 0) {
        struct bitmap16 *bm = p;
        s->bits = w16_lin(bm->bits);
        s->pitch = bm->widthbytes;
        s->w = bm->width;
        s->h = bm->height;
        s->bpp = bm->bpp * bm->planes;
    } else {
        return 0;
    }
    return s->bits != 0 && s->bpp && (s->bpp == 1 || s->bpp == 4 || s->bpp == 8 ||
           s->bpp == 15 || s->bpp == 16 || s->bpp == 24 || s->bpp == 32);
}

static u8 *row(const struct surf *s, int y) { return s->bits + (s32)y * s->pitch; }

static u32 getpx(const struct surf *s, int x, int y)
{
    const u8 *r = row(s, y);
    switch (s->bpp) {
    case 1: return (r[x >> 3] >> (7 - (x & 7))) & 1;
    case 4: return (r[x >> 1] >> ((x & 1) ? 0 : 4)) & 15;
    case 8: return r[x];
    case 15: case 16: return ((const u16 *)r)[x];
    case 24: return r[x * 3] | (u32)r[x * 3 + 1] << 8 | (u32)r[x * 3 + 2] << 16;
    default: return ((const u32 *)r)[x];
    }
}

static void putpx(const struct surf *s, int x, int y, u32 v)
{
    u8 *r = row(s, y);
    switch (s->bpp) {
    case 1: {
        u8 m = (u8)(0x80 >> (x & 7));
        r[x >> 3] = (u8)(v & 1 ? r[x >> 3] | m : r[x >> 3] & ~m);
        break;
    }
    case 4:
        if (x & 1) r[x >> 1] = (u8)((r[x >> 1] & 0xF0) | (v & 15));
        else r[x >> 1] = (u8)((r[x >> 1] & 0x0F) | (v & 15) << 4);
        break;
    case 8: r[x] = (u8)v; break;
    case 15: case 16: ((u16 *)r)[x] = (u16)v; break;
    case 24: r[x * 3] = (u8)v; r[x * 3 + 1] = (u8)(v >> 8); r[x * 3 + 2] = (u8)(v >> 16); break;
    default: ((u32 *)r)[x] = v;
    }
}

static u32 pxmask(int bpp) { return bpp >= 32 ? 0xFFFFFFFFu : (1u << (bpp == 15 ? 16 : bpp)) - 1; }

/* --------------------------------------------------------------- colours */

static const u8 vga16[16][3] = {    /* the 16 VGA colours: R, G, B */
    { 0, 0, 0 }, { 128, 0, 0 }, { 0, 128, 0 }, { 128, 128, 0 }, { 0, 0, 128 },
    { 128, 0, 128 }, { 0, 128, 128 }, { 192, 192, 192 }, { 128, 128, 128 },
    { 255, 0, 0 }, { 0, 255, 0 }, { 255, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 },
    { 0, 255, 255 }, { 255, 255, 255 },
};

/* RGB (COLORREF 00BBGGRR) -> physical colour of surface s */
static u32 rgb_to_phys(const struct surf *s, u32 c)
{
    u32 r = c & 0xFF, g = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF;
    if ((c >> 24) == 1 && s->bpp <= 8)      /* PALETTEINDEX */
        return c & 0xFF;
    switch (s->bpp) {
    case 15: return (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
    case 16:
        if (s->is565)
            return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
        return (r >> 3) << 10 | (g >> 3) << 5 | b >> 3;
    case 24: case 32: return r << 16 | g << 8 | b;
    }
    /* palette devices: the nearest entry */
    int n = s->ncolors, best = 0;
    u32 bestd = 0xFFFFFFFFu;
    for (int i = 0; i < n || (!s->pal && i < 16 && i < (1 << s->bpp)); i++) {
        int pr, pg, pb;
        if (s->pal) {
            pb = s->pal[i * 4];
            pg = s->pal[i * 4 + 1];
            pr = s->pal[i * 4 + 2];
        } else if (s->bpp == 1) {
            pr = pg = pb = i ? 255 : 0;
        } else {
            pr = vga16[i][0];
            pg = vga16[i][1];
            pb = vga16[i][2];
        }
        int dr = pr - (int)r, dg = pg - (int)g, db = pb - (int)b;
        u32 d = (u32)(dr * dr * 3 + dg * dg * 4 + db * db * 2);
        if (d < bestd) {
            bestd = d;
            best = i;
            if (!d)
                break;
        }
    }
    return (u32)best;
}

static u32 phys_to_rgb(const struct surf *s, u32 p)
{
    u32 r, g, b;
    switch (s->bpp) {
    case 15: r = (p >> 10) & 31; g = (p >> 5) & 31; b = p & 31; return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16;
    case 16:
        if (s->is565) {
            r = (p >> 11) & 31; g = (p >> 5) & 63; b = p & 31;
            return (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2) << 16;
        }
        r = (p >> 10) & 31; g = (p >> 5) & 31; b = p & 31;
        return (r << 3 | r >> 2) | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2) << 16;
    case 24: case 32: return ((p >> 16) & 0xFF) | (p & 0xFF00) | (p & 0xFF) << 16;
    }
    p &= pxmask(s->bpp);
    if (s->pal && (int)p < s->ncolors)
        return s->pal[p * 4 + 2] | (u32)s->pal[p * 4 + 1] << 8 | (u32)s->pal[p * 4] << 16;
    if (s->bpp == 1)
        return p ? 0xFFFFFF : 0;
    return vga16[p & 15][0] | (u32)vga16[p & 15][1] << 8 | (u32)vga16[p & 15][2] << 16;
}

/* ----------------------------------------------------------- raster ops */

static u32 rop3(u8 rop, u32 p, u32 s, u32 d)
{
    switch (rop) {
    case 0x00: return 0;
    case 0xFF: return 0xFFFFFFFFu;
    case 0xCC: return s;
    case 0xF0: return p;
    case 0xAA: return d;
    case 0x55: return ~d;
    case 0x5A: return p ^ d;
    case 0x66: return s ^ d;
    case 0x88: return s & d;
    case 0xEE: return s | d;
    case 0x33: return ~s;
    case 0xBB: return ~s | d;
    case 0xC0: return p & s;
    }
    u32 r = 0;
    for (int k = 0; k < 8; k++)
        if (rop & (1 << k))
            r |= ((k & 4) ? p : ~p) & ((k & 2) ? s : ~s) & ((k & 1) ? d : ~d);
    return r;
}

/* a ROP2 (1-16) as a ROP3 of pattern and destination */
static u8 rop2to3(int r2)
{
    int c = (r2 - 1) & 15;
    u8 r = 0;
    for (int k = 0; k < 8; k++) {
        int pbit = (k >> 2) & 1, dbit = k & 1;
        if (c & (1 << (pbit << 1 | dbit)))
            r |= (u8)(1 << k);
    }
    return r;
}

static int uses_src(u8 rop) { return ((rop >> 2) & 0x33) != (rop & 0x33); }
static int uses_pat(u8 rop) { return ((rop >> 4) & 0x0F) != (rop & 0x0F); }

/* the brush's pixel at (x, y) of the destination */
static u32 brush_px(const struct physbrush *b, int bpp, int x, int y)
{
    if (!b)
        return 0;
    if (b->flags & BR_SOLID)
        return b->fg;
    const u8 *r = b->bits + (y & 7) * (bpp == 24 ? 24 : bpp == 1 || bpp == 4 ? 4 : bpp);
    x &= 7;
    switch (bpp) {
    case 1: return (r[0] >> (7 - x)) & 1;
    case 4: return (r[x >> 1] >> ((x & 1) ? 0 : 4)) & 15;
    case 8: return r[x];
    case 15: case 16: return ((const u16 *)r)[x];
    case 24: return r[x * 3] | (u32)r[x * 3 + 1] << 8 | (u32)r[x * 3 + 2] << 16;
    default: return ((const u32 *)r)[x];
    }
}

static void cur_exclude(const struct surf *d, int l, int t, int r, int b);
static void cur_unexclude(const struct surf *d);

/* around every access: the engine's software cursor is taken off the
 * rectangle, then the minidriver's own callbacks (hardware cursor,
 * accelerator) are called with FB_ACCESS */
static void begin_access(const struct surf *s, int l, int t, int r, int b)
{
    cur_exclude(s, l, t, r, b);
    if (!s->de || !s->de->begin_access || !(s->de->flags & DE_MINIDRIVER))
        return;
    u16 a[7] = { (u16)(s->pdev >> 16), (u16)s->pdev, (u16)l, (u16)t, (u16)r, (u16)b, 0x0001 };
    w16_call(s->de->begin_access, 0, a, 7);
}

static void end_access(const struct surf *s)
{
    if (s->de && s->de->end_access && (s->de->flags & DE_MINIDRIVER)) {
        u16 a[3] = { (u16)(s->pdev >> 16), (u16)s->pdev, 0x0001 };
        w16_call(s->de->end_access, 0, a, 3);
    }
    cur_unexclude(s);
}

static void clip_to(int *x, int *y, int *w, int *h, int *sx, int *sy, int W, int H)
{
    if (*x < 0) { *w += *x; if (sx) *sx -= *x; *x = 0; }
    if (*y < 0) { *h += *y; if (sy) *sy -= *y; *y = 0; }
    if (*x + *w > W) *w = W - *x;
    if (*y + *h > H) *h = H - *y;
}

/* fill a rectangle with brush/rop (no source) */
static void fill(const struct surf *d, int x, int y, int w, int h, u8 rop, const struct physbrush *b)
{
    clip_to(&x, &y, &w, &h, 0, 0, d->w, d->h);
    if (w <= 0 || h <= 0)
        return;
    u32 m = pxmask(d->bpp);
    for (int j = y; j < y + h; j++) {
        if (rop == 0xF0 && b && (b->flags & BR_SOLID) && d->bpp == 8) {
            memset(row(d, j) + x, (int)b->fg, (u32)w);
            continue;
        }
        for (int i = x; i < x + w; i++)
            putpx(d, i, j, rop3(rop, brush_px(b, d->bpp, i, j), 0, getpx(d, i, j)) & m);
    }
}

static int blt(segptr dst, int dx, int dy, segptr src, int sx, int sy, int w, int h,
               u8 rop, segptr brush, segptr dm)
{
    struct surf d, s;
    if (!get_surf(dst, &d))
        return 0;
    const struct physbrush *b = brush ? w16_lin(brush) : 0;
    const struct drawmode *mode = dm ? w16_lin(dm) : 0;
    int need_src = uses_src(rop);
    if (need_src && !get_surf(src, &s))
        return 0;
    if (need_src) {
        /* source clipping first, then destination */
        if (sx < 0) { dx -= sx; w += sx; sx = 0; }
        if (sy < 0) { dy -= sy; h += sy; sy = 0; }
        if (sx + w > s.w) w = s.w - sx;
        if (sy + h > s.h) h = s.h - sy;
    }
    clip_to(&dx, &dy, &w, &h, &sx, &sy, d.w, d.h);
    if (w <= 0 || h <= 0)
        return 1;
    int same = need_src && d.bits == s.bits && d.pitch == s.pitch;
    if (same)                       /* one access over source and destination */
        begin_access(&d, dx < sx ? dx : sx, dy < sy ? dy : sy, (dx > sx ? dx : sx) + w, (dy > sy ? dy : sy) + h);
    else
        begin_access(&d, dx, dy, dx + w, dy + h);
    if (!need_src) {
        fill(&d, dx, dy, w, h, rop, b);
        end_access(&d);
        return 1;
    }
    if (!same)
        begin_access(&s, sx, sy, sx + w, sy + h);
    u32 m = pxmask(d.bpp);
    /* mono <-> colour: 1 = background colour, 0 = text colour */
    u32 mono_bg = mode ? mode->bkcolor : m, mono_fg = mode ? mode->textcolor : 0;
    int convert = s.bpp != d.bpp;
    int ystep = 1, y0 = 0, y1 = h, xrev = 0;
    if (same && (dy > sy || (dy == sy && dx > sx))) {
        if (dy > sy) { ystep = -1; y0 = h - 1; y1 = -1; }
        else xrev = 1;
    }
    for (int j = y0; j != y1; j += ystep) {
        if (rop == 0xCC && !convert && d.bpp >= 8) {
            int bytes = d.bpp == 15 ? 2 : d.bpp / 8;
            memmove(row(&d, dy + j) + dx * bytes, row(&s, sy + j) + sx * bytes, (u32)(w * bytes));
            continue;
        }
        for (int k = 0; k < w; k++) {
            int i = xrev ? w - 1 - k : k;
            u32 sv = getpx(&s, sx + i, sy + j);
            if (convert) {
                if (s.bpp == 1)
                    sv = sv ? mono_bg : mono_fg;
                else if (d.bpp == 1)
                    sv = sv == (mode ? mode->bkcolor : 0) ? 1 : 0;
                else
                    sv = rgb_to_phys(&d, phys_to_rgb(&s, sv));
            }
            u32 pv = uses_pat(rop) ? brush_px(b, d.bpp, dx + i, dy + j) : 0;
            putpx(&d, dx + i, dy + j, rop3(rop, pv, sv, getpx(&d, dx + i, dy + j)) & m);
        }
    }
    if (!same)
        end_access(&s);
    end_access(&d);
    return 1;
}

/* ------------------------------------------------------------ functions */

/* What a display driver leaves to the engine on its screen: GDI32 then
 * does it itself (w32/gdi32/drv.c). */
static u32 engine_draws;
EXPORT u32 *WINAPI W16_EngineDraws(void) { return &engine_draws; }
static int count_draw(segptr pdev)
{
    const struct dibengine *de = w16_lin(pdev);
    int screen = de && de->type == TYPE_DIBENG && (de->flags & DE_MINIDRIVER);
    engine_draws += (u32)screen;
    return screen;
}

static u32 dib_bitblt(struct w16frame *f)
{
    u32 rop = D(f, 8);
    count_draw(D(f, 28));
    return blt(D(f, 28), (s16)A(f, 26), (s16)A(f, 24), D(f, 20), (s16)A(f, 18), (s16)A(f, 16),
               (s16)A(f, 14), (s16)A(f, 12), (u8)(rop >> 16), D(f, 4), D(f, 0));
}

static u32 colorinfo(segptr dev, u32 color, segptr out)
{
    struct surf s;
    if (!get_surf(dev, &s))
        return 0;
    if (!out)                       /* physical -> RGB */
        return phys_to_rgb(&s, color);
    u32 p = rgb_to_phys(&s, color);
    *(u32 *)w16_lin(out) = p;
    return phys_to_rgb(&s, p);
}

static u32 dib_colorinfo(struct w16frame *f) { return colorinfo(D(f, 8), D(f, 4), D(f, 0)); }

static u32 dib_control(struct w16frame *f)
{
    (void)f;
    return 0;                       /* no escapes of its own */
}

/* DIB_Enable starts with the same GDIINFO at every desktop depth.
 * The minidriver supplies the actual mode after this call. See the
 * Windows 98 SE observations under Initial GDIINFO in win16-display.md. */
static const s16 initial_info[55] = {
    0x400, 1,                       /* version, DT_RASDISPLAY */
    208, 156, 640, 480, 24, 1,     /* mm, pixels, depth, planes */
    -1, 100, 0, 0, 20,             /* brushes, pens, markers, fonts, colours */
    sizeof(struct dibengine),
    0, 0x23, 8, 0x2004, 1, (s16)0xEE99, /* curves, lines, polygons, text, clip, raster */
    36, 36, 51, 102,                /* aspect and style length */
    /* Window and viewport extents for the five fixed mapping modes */
    208 * 10, 156 * 10, 640, -480,   /* MM_LOMETRIC */
    208 * 100, 156 * 100, 640, -480, /* MM_HIMETRIC */
    325, 325, 254, -254,             /* MM_LOENGLISH */
    1625, 1625, 127, -127,           /* MM_HIENGLISH */
    2340, 2340, 127, -127,           /* MM_TWIPS */
    96, 96, 4, 0x110,                /* logical DPI at 44, dpCaps1 at 47 */
};

static u32 dib_enable(struct w16frame *f)
{
    segptr dev = D(f, 14);
    u16 style = A(f, 12);
    if (style & 1) {                /* InquireInfo: the engine's part of GDIINFO */
        s16 *gi = w16_lin(dev);
        if (!gi)
            return 0;
        memcpy(gi, initial_info, sizeof initial_info);
        return sizeof initial_info;
    }
    /* EnableDevice: the header becomes that of a DIB of one 24-bit pixel,
     * the engine's own, whatever it was. A driver may count on it and set
     * only the fields that are its screen's (Matrox's MGA.DRV). */
    struct dibengine *de = w16_lin(dev);
    static struct { u8 before[16]; BITMAPINFOHEADER h; u32 bits; } one = { { 0 }, { sizeof(BITMAPINFOHEADER), 1, 1, 1, 24, 0, 4, 0, 0, 0, 0 }, 0 };
    static segptr at;
    if (!at) {
        u16 sel = w16_sel_new((u32)&one, sizeof one - 1, 0);
        at = sel ? SEGPTR(sel, sizeof one.before) : 0;
    }
    if (de && at) {
        *de = (struct dibengine){ .type = TYPE_DIB, .width = 1, .height = 1, .widthbytes = 4, .planes = 1, .bpp = 24,
                                  .delta = 4, .bitsoff = OFFOF(at) + sizeof one.h, .bitssel = SELOF(at),
                                  .flags = DE_SELECTEDDIB, .version = 0x400, .bmi = at };
    }
    screen_pdev = dev;
    f->es = SELOF(dev);
    return 1;
}

static u32 dib_disable(struct w16frame *f)
{
    if (D(f, 0) == screen_pdev)
        screen_pdev = 0;
    return 1;
}

static u32 realize(segptr dev, s16 style, segptr in, segptr out)
{
    struct surf s;
    if (!get_surf(dev, &s))
        return 0;
    if (style < 0)                  /* deleting a realized object */
        return 1;
    if (style == OBJ_PEN) {
        if (!out)
            return sizeof(struct physpen);
        const u8 *lp = w16_lin(in);   /* LOGPEN: style, width (x, y), colour */
        struct physpen *p = w16_lin(out);
        memset(p, 0, sizeof *p);
        p->style = *(const u16 *)lp;
        p->bpp = (u8)s.bpp;
        p->color = rgb_to_phys(&s, *(const u32 *)(lp + 6));
        p->mono = (phys_to_rgb(&s, p->color) & 0xFFFFFF) == 0 ? 0 : 1;
        return sizeof(struct physpen);
    }
    if (style == OBJ_BRUSH) {
        if (!out)
            return sizeof(struct physbrush);
        const u8 *lb = w16_lin(in);   /* LOGBRUSH: style, colour, hatch, bk colour */
        struct physbrush *b = w16_lin(out);
        memset(b, 0, sizeof *b);
        b->style = *(const u16 *)lb;
        b->bpp = (u8)s.bpp;
        b->hatch = *(const u16 *)(lb + 6);
        b->fg = rgb_to_phys(&s, *(const u32 *)(lb + 2));
        b->bg = rgb_to_phys(&s, *(const u32 *)(lb + 8));
        int bpr = s.bpp == 24 ? 24 : s.bpp == 1 || s.bpp == 4 ? 4 : (s.bpp == 15 ? 16 : s.bpp);
        struct surf bs = s;         /* writes the 8x8 bits with putpx */
        bs.bits = b->bits;
        bs.pitch = bpr;
        u8 hatch[8];
        static const u8 hatches[6][8] = {
            { 0, 0, 0, 0xFF, 0, 0, 0, 0 },
            { 8, 8, 8, 8, 8, 8, 8, 8 },
            { 0x80, 0x40, 0x20, 0x10, 0x08, 0x04, 0x02, 0x01 },
            { 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80 },
            { 8, 8, 8, 0xFF, 8, 8, 8, 8 },
            { 0x81, 0x42, 0x24, 0x18, 0x18, 0x24, 0x42, 0x81 },
        };
        switch (b->style) {
        case BS_SOLID:
            b->flags = BR_SOLID | BR_MONOSOLID;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                    putpx(&bs, x, y, b->fg);
            break;
        case BS_HATCHED:
            memcpy(hatch, hatches[b->hatch < 6 ? b->hatch : 0], 8);
            for (int y = 0; y < 8; y++) {
                b->mono[y * 4] = hatch[y];
                b->mask[y * 4] = hatch[y];
                for (int x = 0; x < 8; x++)
                    putpx(&bs, x, y, (hatch[y] >> (7 - x)) & 1 ? b->fg : b->bg);
            }
            break;
        case BS_PATTERN: {          /* lbColor: a 16:16 pointer to a PBITMAP/DIBENGINE */
            struct surf ps;
            if (!get_surf(*(const u32 *)(lb + 2), &ps))
                break;
            if (ps.bpp == s.bpp && s.bpp >= 8 && ps.w >= 8 && ps.h >= 8) {
                for (int y = 0; y < 8; y++)
                    memcpy(row(&bs, y), row(&ps, y), (u32)bpr);
                break;
            }
            for (int y = 0; y < 8 && y < ps.h; y++)
                for (int x = 0; x < 8 && x < ps.w; x++) {
                    u32 v = getpx(&ps, x, y);
                    if (ps.bpp == 1)
                        v = v ? b->bg : b->fg;
                    else if (ps.bpp != s.bpp)
                        v = rgb_to_phys(&s, phys_to_rgb(&ps, v));
                    putpx(&bs, x, y, v);
                }
            break;
        }
        default:                    /* hollow */
            break;
        }
        return sizeof(struct physbrush);
    }
    return 0;                       /* fonts: GDI's own realization */
}

static u32 dib_realize(struct w16frame *f) { return realize(D(f, 14), (s16)A(f, 12), D(f, 8), D(f, 4)); }
static u32 dib_realize_ext(struct w16frame *f) { return realize(D(f, 18), (s16)A(f, 16), D(f, 12), D(f, 8)); }

static void hline(const struct surf *d, int x0, int x1, int y, u8 rop, const struct physbrush *b,
                  const s16 *clip)
{
    if (clip) {
        if (y < clip[1] || y >= clip[3])
            return;
        if (x0 < clip[0]) x0 = clip[0];
        if (x1 > clip[2]) x1 = clip[2];
    }
    if (x1 > x0)
        fill(d, x0, y, x1 - x0, 1, rop, b);
}

static void line(const struct surf *d, int x0, int y0, int x1, int y1, u8 rop, u32 color,
                 const s16 *clip)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx - dy;
    u32 m = pxmask(d->bpp);
    while (x0 != x1 || y0 != y1) {  /* the last point is not drawn */
        if (x0 >= 0 && y0 >= 0 && x0 < d->w && y0 < d->h &&
            (!clip || (x0 >= clip[0] && x0 < clip[2] && y0 >= clip[1] && y0 < clip[3])))
            putpx(d, x0, y0, rop3(rop, color, 0, getpx(d, x0, y0)) & m);
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
}

static u32 dib_output(struct w16frame *f)
{
    segptr dev = D(f, 24);
    u16 style = A(f, 22), n = A(f, 20);
    const s16 *pt = w16_lin(D(f, 16));
    const struct physpen *pen = D(f, 12) ? w16_lin(D(f, 12)) : 0;
    const struct physbrush *br = D(f, 8) ? w16_lin(D(f, 8)) : 0;
    const struct drawmode *dm = D(f, 4) ? w16_lin(D(f, 4)) : 0;
    const s16 *clip = D(f, 0) ? w16_lin(D(f, 0)) : 0;
    struct surf d;
    if (style == 80 || style == 81)  /* OS_BEGINNSCAN, OS_ENDNSCAN */
        return 1;
    if (!get_surf(dev, &d) || !pt)
        return 0;
    if (count_draw(dev))
        return (u32)-1;             /* a driver passes on what GDI32 draws quicker itself */
    u8 rop = rop2to3(dm ? dm->rop2 : 13);
    begin_access(&d, 0, 0, d.w, d.h);
    switch (style) {
    case 4:                         /* OS_SCANLINES: y, then x pairs */
        if (br && br->style != BS_HOLLOW)
            for (int i = 1; i + 1 < n + 1 && i < n; i++)
                hline(&d, pt[2 * i], pt[2 * i + 1], pt[1], rop, br, clip);
        break;
    case 6: {                       /* OS_RECTANGLE */
        int l = pt[0], t = pt[1], r = pt[2], b = pt[3];
        if (br && br->style != BS_HOLLOW)
            for (int y = t; y < b; y++)
                hline(&d, l, r, y, rop, br, clip);
        if (pen && pen->style != LS_NOLINE) {
            line(&d, l, t, r - 1, t, rop, pen->color, clip);
            line(&d, r - 1, t, r - 1, b - 1, rop, pen->color, clip);
            line(&d, r - 1, b - 1, l, b - 1, rop, pen->color, clip);
            line(&d, l, b - 1, l, t, rop, pen->color, clip);
        }
        break;
    }
    case 18:                        /* OS_POLYLINE */
        if (pen && pen->style != LS_NOLINE)
            for (int i = 0; i + 1 < n; i++)
                line(&d, pt[2 * i], pt[2 * i + 1], pt[2 * i + 2], pt[2 * i + 3], rop, pen->color, clip);
        break;
    default:
        end_access(&d);
        return (u32)-1;             /* GDI simulates the rest */
    }
    end_access(&d);
    return 1;
}

static u32 dib_pixel(struct w16frame *f)
{
    struct surf d;
    int x = (s16)A(f, 10), y = (s16)A(f, 8);
    if (!get_surf(D(f, 12), &d) || x < 0 || y < 0 || x >= d.w || y >= d.h)
        return 0x80000000u;
    u32 old = getpx(&d, x, y);
    if (D(f, 0)) {
        const struct drawmode *dm = w16_lin(D(f, 0));
        putpx(&d, x, y, rop3(rop2to3(dm->rop2), D(f, 4), 0, old) & pxmask(d.bpp));
    }
    return old;
}

static u32 dib_dibtodevice(struct w16frame *f)
{
    /* (dev, x, y, iScan, cScans, clip, dm, bits, info, translate) */
    struct surf d;
    if (!get_surf(D(f, 28), &d))
        return 0;
    const u8 *bi = w16_lin(D(f, 4));
    const u8 *bits = w16_lin(D(f, 8));
    if (!bi || !bits)
        return 0;
    s32 w = *(const s32 *)(bi + 4), h = *(const s32 *)(bi + 8);
    int bpp = *(const u16 *)(bi + 14), topdown = h < 0;
    if (topdown)
        h = -h;
    int x0 = (s16)A(f, 26), y0 = (s16)A(f, 24), first = A(f, 22), cnt = A(f, 20);
    const s16 *clip = D(f, 16) ? w16_lin(D(f, 16)) : 0;
    struct surf s;
    memset(&s, 0, sizeof s);
    s.bpp = bpp;
    s.w = w;
    s.h = h;
    s.pitch = ((w * bpp + 31) / 32) * 4;
    s.pal = bi + *(const u32 *)bi;
    s.ncolors = bpp <= 8 ? 1 << bpp : 0;
    if (bpp > 8)
        s.pal = 0;
    s.bits = (u8 *)bits;
    begin_access(&d, 0, 0, d.w, d.h);
    for (int k = 0; k < cnt; k++) {
        int sy = first + k;                     /* scan number counted from the bottom */
        int dy = y0 + (h - 1 - sy);
        if (topdown)
            dy = y0 + sy;
        if (dy < 0 || dy >= d.h || (clip && (dy < clip[1] || dy >= clip[3])))
            continue;
        for (int i = 0; i < w; i++) {
            int dx = x0 + i;
            if (dx < 0 || dx >= d.w || (clip && (dx < clip[0] || dx >= clip[2])))
                continue;
            u32 v = getpx(&s, i, k);
            if (bpp <= 8)
                v = s.pal ? rgb_to_phys(&d, s.pal[v * 4 + 2] | (u32)s.pal[v * 4 + 1] << 8 | (u32)s.pal[v * 4] << 16) : v;
            else
                v = rgb_to_phys(&d, phys_to_rgb(&s, v));
            putpx(&d, dx, dy, v);
        }
    }
    end_access(&d);
    return (u32)cnt;
}

/* ----------------------------------------------------------- stretching */

/* DRAWMODE's StretchBltMode (gdidefs.h), after ICMCXform */
#define DM_STRETCHMODE 36
#define SBM_AND 1
#define SBM_OR 2

/* a source pixel in the destination's format: DIB colour tables (or the
 * caller's translate table) for DIBs, the DRAWMODE's colours for mono to
 * colour as in BitBlt */
static u32 src_to_dst(const struct surf *d, const struct surf *s, u32 v, const struct drawmode *mode)
{
    if (s->xlat && s->bpp <= 8)
        return s->xlat[v & 0xFF] & pxmask(d->bpp);
    if (s->dib) {
        u32 rgb;
        if (s->bpp <= 8)
            rgb = (int)v < s->ncolors ? s->pal[v * 4 + 2] | (u32)s->pal[v * 4 + 1] << 8 | (u32)s->pal[v * 4] << 16 : 0;
        else
            rgb = phys_to_rgb(s, v);
        return rgb_to_phys(d, rgb);
    }
    if (s->bpp == d->bpp)
        return v;
    if (s->bpp == 1)
        return v ? (mode ? mode->bkcolor : pxmask(d->bpp)) : (mode ? mode->textcolor : 0);
    if (d->bpp == 1)
        return v == (mode ? mode->bkcolor : 0) ? 1 : 0;
    return rgb_to_phys(d, phys_to_rgb(s, v));
}

/* the source index of destination index i of n, for a source of sn */
static int map_px(int i, int n, int sn) { return (2 * i + 1) * sn / (2 * n); }

/* StretchBlt and StretchDIBits on surfaces: destination (dx, dy, dw, dh),
 * source (sx, sy, sw, sh), negative extents mirror; clip in destination
 * coordinates (right and bottom exclusive). Nearest pixel; when the
 * DRAWMODE asks for STRETCH_ANDSCANS (1) or STRETCH_ORSCANS (2), the source
 * pixels that fall on one destination pixel are ANDed or ORed. */
static int stretch(const struct surf *d, int dx, int dy, int dw, int dh, const struct surf *s,
                   int sx, int sy, int sw, int sh, u8 rop, const struct physbrush *b,
                   const struct drawmode *mode, const s16 *clip)
{
    if (!dw || !dh || !sw || !sh)
        return 1;
    int flipx = (dw < 0) != (sw < 0), flipy = (dh < 0) != (sh < 0);
    if (dw < 0) { dx += dw; dw = -dw; }
    if (dh < 0) { dy += dh; dh = -dh; }
    if (sw < 0) { sx += sw; sw = -sw; }
    if (sh < 0) { sy += sh; sh = -sh; }
    int r[4] = { dx, dy, dx + dw, dy + dh };
    if (clip) {
        if (clip[0] > r[0]) r[0] = clip[0];
        if (clip[1] > r[1]) r[1] = clip[1];
        if (clip[2] < r[2]) r[2] = clip[2];
        if (clip[3] < r[3]) r[3] = clip[3];
    }
    if (r[0] < 0) r[0] = 0;
    if (r[1] < 0) r[1] = 0;
    if (r[2] > d->w) r[2] = d->w;
    if (r[3] > d->h) r[3] = d->h;
    if (r[0] >= r[2] || r[1] >= r[3])
        return 1;
    int need_src = uses_src(rop), need_pat = uses_pat(rop);
    int smode = mode ? *(const s16 *)((const u8 *)mode + DM_STRETCHMODE) : 0;
    int combine = (smode == SBM_AND || smode == SBM_OR) && (sw > dw || sh > dh);
    u32 m = pxmask(d->bpp);
    static int xs[4096];            /* source column of each destination column */
    int cols = r[2] - r[0];
    if (cols > (int)(sizeof xs / sizeof xs[0]))
        return 0;
    for (int i = 0; i < cols; i++) {
        int k = r[0] + i - dx;
        xs[i] = sx + map_px(flipx ? dw - 1 - k : k, dw, sw);
    }
    int same = need_src && s->bits == d->bits;
    if (same)                       /* source and destination: all of it */
        begin_access(d, 0, 0, d->w, d->h);
    else
        begin_access(d, r[0], r[1], r[2], r[3]);
    if (need_src && !same)
        begin_access(s, sx, sy, sx + sw, sy + sh);
    for (int j = r[1]; j < r[3]; j++) {
        int k = j - dy;
        if (flipy)
            k = dh - 1 - k;
        int ys = sy + map_px(k, dh, sh), ye = ys + 1;
        if (combine && sh > dh) {
            ys = sy + k * sh / dh;
            ye = sy + (k + 1) * sh / dh;
            if (ye <= ys)
                ye = ys + 1;
        }
        for (int i = 0; i < cols; i++) {
            int x = r[0] + i;
            u32 sv = 0;
            if (need_src) {
                int xa = xs[i], xe = xa + 1;
                if (combine && sw > dw) {
                    int kk = x - dx;
                    if (flipx)
                        kk = dw - 1 - kk;
                    xa = sx + kk * sw / dw;
                    xe = sx + (kk + 1) * sw / dw;
                    if (xe <= xa)
                        xe = xa + 1;
                }
                if (xe - xa == 1 && ye - ys == 1) {
                    sv = (xa >= 0 && ys >= 0 && xa < s->w && ys < s->h) ? getpx(s, xa, ys) : 0;
                } else {
                    sv = smode == SBM_AND ? 0xFFFFFFFFu : 0;
                    for (int yy = ys; yy < ye; yy++)
                        for (int xx = xa; xx < xe; xx++) {
                            u32 v = (xx >= 0 && yy >= 0 && xx < s->w && yy < s->h) ? getpx(s, xx, yy) : 0;
                            sv = smode == SBM_AND ? sv & v : sv | v;
                        }
                    sv &= pxmask(s->bpp);
                }
                sv = src_to_dst(d, s, sv, mode);
            }
            u32 pv = need_pat ? brush_px(b, d->bpp, x, j) : 0;
            putpx(d, x, j, rop3(rop, pv, sv, getpx(d, x, j)) & m);
        }
    }
    if (need_src && !same)
        end_access(s);
    end_access(d);
    return 1;
}

/* DIB_StretchBlt(lpDestDev, wDestX, wDestY, wDestWidth, wDestHeight,
 * lpSrcDev, wSrcX, wSrcY, wSrcWidth, wSrcHeight, dwRop3, lpPBrush,
 * lpDrawMode, lpClipRect) */
static u32 dib_stretchblt(struct w16frame *f)
{
    struct surf d, s;
    u8 rop = (u8)(D(f, 12) >> 16);
    if (!get_surf(D(f, 36), &d))
        return 0;
    if (uses_src(rop) && !get_surf(D(f, 24), &s))
        return 0;
    if (!uses_src(rop))
        memset(&s, 0, sizeof s);
    return (u32)stretch(&d, (s16)A(f, 34), (s16)A(f, 32), (s16)A(f, 30), (s16)A(f, 28), &s,
                        (s16)A(f, 22), (s16)A(f, 20), (s16)A(f, 18), (s16)A(f, 16), rop,
                        D(f, 8) ? w16_lin(D(f, 8)) : 0, D(f, 4) ? w16_lin(D(f, 4)) : 0,
                        D(f, 0) ? w16_lin(D(f, 0)) : 0);
}

/* a packed DIB (BITMAPINFO + bits) as a source surface, top line first;
 * 0 for formats the engine leaves to GDI (RLE, unknown depths) */
static int dib_surf(struct surf *s, const u8 *bi, const u8 *bits, const u16 *xlat)
{
    memset(s, 0, sizeof *s);
    s32 w = *(const s32 *)(bi + 4), h = *(const s32 *)(bi + 8);
    int bpp = *(const u16 *)(bi + 14);
    u32 comp = *(const u32 *)(bi + 16), hsize = *(const u32 *)bi;
    if (w <= 0 || !h || (comp != 0 && comp != 3) || (comp == 3 && bpp != 16 && bpp != 32))
        return 0;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
        return 0;
    s->bpp = bpp;
    s->w = w;
    s->h = h < 0 ? -h : h;
    s->pitch = ((w * bpp + 31) / 32) * 4;
    s->bits = (u8 *)bits;
    if (h > 0) {                    /* bottom-up */
        s->bits += (s32)(s->h - 1) * s->pitch;
        s->pitch = -s->pitch;
    }
    s->dib = 1;
    if (bpp <= 8) {
        u32 used = hsize >= 36 ? *(const u32 *)(bi + 32) : 0;
        s->ncolors = used && used < (1u << bpp) ? (int)used : 1 << bpp;
        s->pal = bi + hsize;
        s->xlat = xlat;
    } else if (bpp == 16 && comp == 3) {
        s->is565 = *(const u32 *)(bi + hsize) == 0xF800;
    }
    return 1;
}

/* DIB_StretchDIBits(lpDestDev, fGet, wDestX, wDestY, wDestWidth,
 * wDestHeight, wSrcX, wSrcY, wSrcWidth, wSrcHeight, lpBits, lpInfo,
 * lpTranslate, dwRop3, lpPBrush, lpDrawMode, lpClipRect). The source
 * rectangle of a bottom-up DIB is counted from its bottom line, as in
 * GDI's StretchDIBits. Getting bits (fGet) and RLE DIBs return -1: GDI
 * does them itself (our choice). */
static u32 dib_stretchdibits(struct w16frame *f)
{
    struct surf d, s;
    if (A(f, 44))
        return (u32)-1;
    if (!get_surf(D(f, 46), &d))
        return 0;
    const u8 *bi = D(f, 20) ? w16_lin(D(f, 20)) : 0, *bits = D(f, 24) ? w16_lin(D(f, 24)) : 0;
    u8 rop = (u8)(D(f, 12) >> 16);
    if (!bi || !bits || !dib_surf(&s, bi, bits, D(f, 16) ? w16_lin(D(f, 16)) : 0))
        return (u32)-1;
    int sx = (s16)A(f, 34), sy = (s16)A(f, 32), sw = (s16)A(f, 30), sh = (s16)A(f, 28);
    if (*(const s32 *)(bi + 8) > 0) /* bottom-up: from the bottom line */
        sy = s.h - sy - sh;
    return (u32)stretch(&d, (s16)A(f, 42), (s16)A(f, 40), (s16)A(f, 38), (s16)A(f, 36), &s,
                        sx, sy, sw, sh, rop, D(f, 8) ? w16_lin(D(f, 8)) : 0,
                        D(f, 4) ? w16_lin(D(f, 4)) : 0, D(f, 0) ? w16_lin(D(f, 0)) : 0);
}

/* ---------------------------------------------------- bits and scanning */

#define SCAN_COLOR 0x0001           /* ScanLR: stop at the colour (else at any other) */
#define SCAN_LEFT 0x0002            /* ScanLR: towards x = 0 */

/* DIB_ScanLR(lpDestDev, X, Y, dwPhysColor, wStyle): the x of the first
 * pixel from (X, Y) on, to the right or left, that has (SCAN_COLOR) or
 * has not the colour; -1 if none, 8000h if (X, Y) is off the surface.
 * The starting pixel itself is tested (our choice). */
static u32 dib_scanlr(struct w16frame *f)
{
    struct surf d;
    int x = (s16)A(f, 8), y = (s16)A(f, 6), style = A(f, 0);
    if (!get_surf(D(f, 10), &d) || x < 0 || y < 0 || x >= d.w || y >= d.h)
        return 0x8000;
    u32 m = pxmask(d.bpp), c = D(f, 2) & m;
    int step = style & SCAN_LEFT ? -1 : 1, want = style & SCAN_COLOR;
    int found = -1;
    begin_access(&d, step < 0 ? 0 : x, y, step < 0 ? x + 1 : d.w, y + 1);
    for (int i = x; i >= 0 && i < d.w; i += step)
        if (((getpx(&d, i, y) & m) == c) == (want != 0)) {
            found = i;
            break;
        }
    end_access(&d);
    return (u16)found;
}

#define DBB_SET 1
#define DBB_GET 2
#define DBB_COPY 4

/* DIB_BitmapBits(lpDevice, fFlags, dwCount, lpBits): a memory bitmap's
 * bits as GDI's GetBitmapBits/SetBitmapBits see them (top line first,
 * lines of the bitmap's width in bytes): DBB_SET from lpBits, DBB_GET
 * into lpBits, DBB_COPY from the bitmap whose PDEVICE lpBits is. dwCount
 * is a byte count (our reading); returns the bytes copied. */
static u32 dib_bitmapbits(struct w16frame *f)
{
    struct surf d, s;
    u32 flags = D(f, 8), count = D(f, 4);
    if (!get_surf(D(f, 12), &d) || !D(f, 0))
        return 0;
    u32 wb = (u32)(d.pitch < 0 ? -d.pitch : d.pitch);
    if (d.de)
        wb = d.de->widthbytes;
    u32 total = wb * (u32)d.h;
    if (count > total)
        count = total;
    if (flags & DBB_COPY) {
        if (!get_surf(D(f, 0), &s) || s.bpp != d.bpp)
            return 0;
        u32 swb = s.de ? s.de->widthbytes : (u32)(s.pitch < 0 ? -s.pitch : s.pitch);
        int h = s.h < d.h ? s.h : d.h;
        u32 n = swb < wb ? swb : wb, done = 0;
        begin_access(&s, 0, 0, s.w, h);
        begin_access(&d, 0, 0, d.w, h);
        for (int y = 0; y < h && done < count; y++) {
            u32 k = count - done < n ? count - done : n;
            memmove(row(&d, y), row(&s, y), k);
            done += k;
        }
        end_access(&d);
        end_access(&s);
        return done;
    }
    if (!(flags & (DBB_SET | DBB_GET)))
        return 0;
    u8 *buf = w16_lin(D(f, 0));
    if (!buf)
        return 0;
    begin_access(&d, 0, 0, d.w, d.h);
    for (u32 done = 0, y = 0; done < count; y++) {
        u32 k = count - done < wb ? count - done : wb;
        if (flags & DBB_SET)
            memcpy(row(&d, (int)y), buf + done, k);
        else
            memcpy(buf + done, row(&d, (int)y), k);
        done += k;
    }
    end_access(&d);
    return count;
}

/* DIB_DibBlt(lpBitmap, fGet, iStart, cScans, lpDIBits, lpBitmapInfo,
 * lpDrawMode, lpTranslate) and DIB_DibBltExt (the same and the display's
 * PDEVICE): GDI's Get/SetDIBits on a device bitmap. Scans are counted
 * from the DIB's bottom line for a bottom-up DIB, from its top line for a
 * top-down one; lpDIBits holds scans iStart .. iStart + cScans - 1 in
 * that order. Setting converts through the DIB's colour table (or
 * lpTranslate); getting writes the colour table of an indexed DIB of the
 * bitmap's own depth (the bitmap's palette, or black and white at 1 bpp)
 * or the RGB values of a 16/24/32 bpp DIB; a 1 bpp DIB of a colour
 * bitmap gets 1 for the DRAWMODE's background colour and 0 otherwise.
 * A null lpDIBits only sets biSizeImage. Returns the scans copied; -1
 * for what the engine leaves to GDI (RLE, an indexed DIB of another
 * depth when getting: our choice). */
static u32 dibblt(segptr dev, int get, int start, int cnt, segptr bitsp, segptr bip, segptr dmp, segptr xlatp)
{
    struct surf d, s;
    if (!get_surf(dev, &d))
        return 0;
    u8 *bi = bip ? w16_lin(bip) : 0;
    if (!bi)
        return 0;
    s32 w = *(s32 *)(bi + 4), h = *(s32 *)(bi + 8);
    int bpp = *(u16 *)(bi + 14), topdown = h < 0;
    u32 comp = *(u32 *)(bi + 16), hsize = *(u32 *)bi;
    if (*(u16 *)(bi + 12) != 1 || (comp != 0 && comp != 3) || w <= 0 || !h)
        return (u32)-1;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32)
        return (u32)-1;
    if (topdown)
        h = -h;
    u32 pitch = (u32)((w * bpp + 31) / 32) * 4;
    if (!bitsp) {
        if (hsize >= 24)
            *(u32 *)(bi + 20) = pitch * (u32)h;
        return (u32)cnt;
    }
    u8 *bits = w16_lin(bitsp);
    if (!bits)
        return 0;
    if (start >= h)
        return 0;
    if (start + cnt > h)
        cnt = h - start;
    const struct drawmode *dm = dmp ? w16_lin(dmp) : 0;
    memset(&s, 0, sizeof s);
    s.bpp = bpp;
    s.w = w;
    s.h = cnt;
    s.pitch = (s32)pitch;
    s.bits = bits;
    s.dib = 1;
    u8 *pal = bi + hsize;
    if (bpp <= 8) {
        u32 used = hsize >= 36 ? *(u32 *)(bi + 32) : 0;
        s.ncolors = used && used < (1u << bpp) ? (int)used : 1 << bpp;
        s.pal = pal;
        s.xlat = !get && xlatp ? w16_lin(xlatp) : 0;
    } else if (bpp == 16 && comp == 3) {
        s.is565 = *(u32 *)pal == 0xF800;
    }
    if (get && bpp <= 8 && bpp != d.bpp && bpp != 1)
        return (u32)-1;
    if (get && bpp <= 8) {          /* the colour table the indices mean */
        int n = 1 << bpp;
        for (int i = 0; i < n; i++) {
            u32 rgb = bpp == 1 && d.bpp != 1 ? (i ? 0xFFFFFF : 0) : phys_to_rgb(&d, (u32)i);
            pal[i * 4] = (u8)(rgb >> 16);
            pal[i * 4 + 1] = (u8)(rgb >> 8);
            pal[i * 4 + 2] = (u8)rgb;
            pal[i * 4 + 3] = 0;
        }
        if (hsize >= 36)
            *(u32 *)(bi + 32) = 0;
    }
    int ww = w < d.w ? w : d.w;
    u32 m = pxmask(d.bpp);
    begin_access(&d, 0, 0, d.w, d.h);
    for (int k = 0; k < cnt; k++) {
        int scan = start + k, y = topdown ? scan : h - 1 - scan;
        if (y < 0 || y >= d.h)
            continue;
        if (get)
            memset(row(&s, k), 0, pitch);
        for (int x = 0; x < ww; x++) {
            if (!get) {
                putpx(&d, x, y, src_to_dst(&d, &s, getpx(&s, x, k), dm) & m);
                continue;
            }
            u32 v = getpx(&d, x, y);
            if (bpp == 1 && d.bpp != 1)
                v = v == (dm ? dm->bkcolor & m : m) ? 1 : 0;
            else if (bpp > 8) {
                u32 rgb = phys_to_rgb(&d, v);
                struct surf t = s;
                t.dib = 0;
                v = rgb_to_phys(&t, rgb);
            }
            putpx(&s, x, k, v);
        }
    }
    end_access(&d);
    return (u32)cnt;
}

static u32 dib_dibblt(struct w16frame *f)
{
    return dibblt(D(f, 22), A(f, 20), A(f, 18), A(f, 16), D(f, 12), D(f, 8), D(f, 4), D(f, 0));
}

static u32 dib_dibblt_ext(struct w16frame *f)
{
    return dibblt(D(f, 26), A(f, 24), A(f, 22), A(f, 20), D(f, 16), D(f, 12), D(f, 8), D(f, 4));
}

/* ------------------------------------------------------ software cursor */

/* The engine's own cursor, for minidrivers without a hardware one (they
 * forward SetCursor/MoveCursor/CheckCursor to the ...Ext functions). The
 * shape is GDI's CURSORSHAPE (Wine's CURSORICONINFO): hot spot x and y,
 * width, height, width bytes, planes and bits per pixel (bytes), then
 * the AND mask (1 bpp, rows of ((width + 15) / 16) * 2 bytes) and the XOR
 * mask (rows of width bytes: 1 bpp, or the screen's depth for a colour
 * cursor). The cursor is drawn into the surface with the pixels under it
 * saved; every access to that surface through the engine (and
 * DIB_BeginAccess with CURSOREXCLUDE) that touches its rectangle takes
 * it off until the last matching end. */
#define CUR_MAX 64
#define FB_ACCESS 0x0001
#define CURSOREXCLUDE 0x0008

static struct cursor {
    segptr pdev;                    /* the surface it is on */
    int set;                        /* a shape is set */
    int x, y;                       /* the hot spot's position */
    int hotx, hoty, w, h, bpp;      /* bpp 1: a monochrome XOR mask */
    int and_wb, xor_wb;
    int drawn, rx, ry, rw, rh;      /* drawn: where, the pixels under it saved */
    int excl;                       /* nesting of accesses */
    u8 and_[CUR_MAX * 8], xor_[CUR_MAX * CUR_MAX * 4];
    u8 save[CUR_MAX * CUR_MAX * 4];
} *cur;

static void cur_erase(const struct surf *d)
{
    if (!cur->drawn)
        return;
    struct surf sv = *d;
    sv.bits = cur->save;
    sv.pitch = CUR_MAX * 4;
    for (int j = 0; j < cur->rh; j++)
        for (int i = 0; i < cur->rw; i++)
            putpx(d, cur->rx + i, cur->ry + j, getpx(&sv, i, j));
    cur->drawn = 0;
}

static void cur_draw(const struct surf *d)
{
    if (!cur->set || cur->drawn || cur->excl || (d->de && (d->de->flags & DE_BUSY)))
        return;
    int x0 = cur->x - cur->hotx, y0 = cur->y - cur->hoty;
    int l = x0 < 0 ? 0 : x0, t = y0 < 0 ? 0 : y0;
    int r = x0 + cur->w > d->w ? d->w : x0 + cur->w, b = y0 + cur->h > d->h ? d->h : y0 + cur->h;
    if (l >= r || t >= b)
        return;
    struct surf sv = *d;
    sv.bits = cur->save;
    sv.pitch = CUR_MAX * 4;
    u32 m = pxmask(d->bpp), black = rgb_to_phys(d, 0), white = rgb_to_phys(d, 0xFFFFFF);
    u32 inv = d->bpp == 32 ? 0xFFFFFF : m;      /* inverting leaves 32 bpp's top byte */
    struct surf xs = *d;            /* the colour XOR mask, in the screen's format */
    xs.bits = cur->xor_;
    xs.pitch = cur->xor_wb;
    for (int j = t; j < b; j++)
        for (int i = l; i < r; i++) {
            int cx = i - x0, cy = j - y0;
            u32 old = getpx(d, i, j), v;
            putpx(&sv, i - l, j - t, old);
            int a = (cur->and_[cy * cur->and_wb + (cx >> 3)] >> (7 - (cx & 7))) & 1;
            if (cur->bpp == 1) {
                int xb = (cur->xor_[cy * cur->xor_wb + (cx >> 3)] >> (7 - (cx & 7))) & 1;
                v = a ? (xb ? old ^ inv : old) : (xb ? white : black);
            } else {
                u32 xv = getpx(&xs, cx, cy);
                v = a ? old ^ xv : xv;
            }
            putpx(d, i, j, v & m);
        }
    cur->rx = l;
    cur->ry = t;
    cur->rw = r - l;
    cur->rh = b - t;
    cur->drawn = 1;
}

static int cur_on(const struct surf *d) { return cur && cur->pdev && cur->pdev == d->pdev; }

static void cur_exclude(const struct surf *d, int l, int t, int r, int b)
{
    if (!cur_on(d))
        return;
    cur->excl++;
    if (cur->drawn && l < cur->rx + cur->rw && r > cur->rx && t < cur->ry + cur->rh && b > cur->ry)
        cur_erase(d);
}

static void cur_unexclude(const struct surf *d)
{
    if (!cur_on(d) || !cur->excl)
        return;
    if (!--cur->excl && !cur->drawn)
        cur_draw(d);
}

/* DIB_SetCursorExt(lpCursorShape, lpDevice): a null shape hides it */
static u32 dib_setcursor(struct w16frame *f)
{
    struct surf d;
    if (!get_surf(D(f, 0), &d))
        return 0;
    if (!cur && !(cur = mem_alloc(sizeof *cur)))
        return 0;
    if (cur->pdev && cur->pdev != d.pdev) {
        struct surf o;
        if (get_surf(cur->pdev, &o))
            cur_erase(&o);
        cur->drawn = 0;
        cur->excl = 0;
    }
    cur_erase(&d);
    cur->pdev = d.pdev;
    const u8 *cs = D(f, 4) ? w16_lin(D(f, 4)) : 0;
    cur->set = 0;
    if (!cs)
        return 0;
    int w = *(const s16 *)(cs + 4), h = *(const s16 *)(cs + 6), wb = *(const s16 *)(cs + 8);
    int bpp = cs[10] * cs[11];
    if (bpp != 1 && bpp != d.bpp)
        return 0;                   /* a colour cursor of another depth: none */
    if (w <= 0 || h <= 0 || w > CUR_MAX || h > CUR_MAX || wb <= 0 || wb > CUR_MAX * 4)
        return 0;
    cur->hotx = *(const s16 *)cs;
    cur->hoty = *(const s16 *)(cs + 2);
    cur->w = w;
    cur->h = h;
    cur->bpp = bpp;
    cur->and_wb = bpp == 1 ? wb : ((w + 15) / 16) * 2;
    cur->xor_wb = wb;
    memcpy(cur->and_, cs + 12, (u32)(cur->and_wb * h));
    memcpy(cur->xor_, cs + 12 + cur->and_wb * h, (u32)(wb * h));
    cur->set = 1;
    cur_draw(&d);
    return 0;
}

/* DIB_MoveCursorExt(absX, absY, lpDevice): the hot spot's new position */
static u32 dib_movecursor(struct w16frame *f)
{
    struct surf d;
    if (!cur || !get_surf(D(f, 0), &d) || cur->pdev != d.pdev)
        return 0;
    cur->x = (s16)A(f, 6);
    cur->y = (s16)A(f, 4);
    if (cur->excl)                  /* drawn again at the last end of access */
        return 0;
    cur_erase(&d);
    cur_draw(&d);
    return 0;
}

/* DIB_CheckCursorExt(lpDevice): GDI's timer; draws a cursor that an
 * access or a busy surface kept off */
static u32 dib_checkcursor(struct w16frame *f)
{
    struct surf d;
    if (cur && get_surf(D(f, 0), &d) && cur->pdev == d.pdev && !cur->excl)
        cur_draw(&d);
    return 0;
}

/* DIB_BeginAccess(lpDevice, left, top, right, bottom, flags) and
 * DIB_EndAccess(lpDevice, flags): minidrivers call them around their
 * own drawing, or use them as deBeginAccess/deEndAccess */
static u32 dib_beginaccess(struct w16frame *f)
{
    struct surf d;
    if ((A(f, 0) & CURSOREXCLUDE) && get_surf(D(f, 10), &d))
        cur_exclude(&d, (s16)A(f, 8), (s16)A(f, 6), (s16)A(f, 4), (s16)A(f, 2));
    return 0;
}

static u32 dib_endaccess(struct w16frame *f)
{
    struct surf d;
    if ((A(f, 0) & CURSOREXCLUDE) && get_surf(D(f, 2), &d))
        cur_unexclude(&d);
    return 0;
}

/* palette: the colour table of the screen's DIBENGINE (RGBQUADs) */
static u8 *screen_pal(segptr dev, int *n)
{
    struct surf s;
    if (!get_surf(dev ? dev : screen_pdev, &s) || !s.pal)
        return 0;
    *n = s.ncolors;
    return (u8 *)s.pal;
}

/* DIB_SetPalette(Ext) takes colours red, green, blue, flags (GDI's order
 * for a driver's SetPalette) and keeps them in the colour table blue first
 * (DIBColorEntry) with NONSTATIC set and MAPTOWHITE for a light colour,
 * R + 2G + B >= 508. DIB_GetPalette(Ext) gives red, green, blue, 0 back.
 * As Windows 98 SE's DIBENG (tools/dibprobe). */
#define DCE_NONSTATIC 0x80
#define DCE_MAPTOWHITE 0x01

static u32 setpal(u16 start, u16 n, segptr src, segptr dev, int get)
{
    int cnt;
    u8 *pal = screen_pal(dev, &cnt);
    u8 *p = w16_lin(src);
    if (!pal || !p)
        return 0;
    for (int i = 0; i < n && start + i < cnt; i++) {
        u8 *t = pal + (start + i) * 4, *c = p + i * 4;
        if (get) {
            c[0] = t[2]; c[1] = t[1]; c[2] = t[0]; c[3] = 0;
        } else {
            u8 r = c[0], g = c[1], b = c[2];
            t[0] = b; t[1] = g; t[2] = r;
            t[3] = DCE_NONSTATIC | (r + 2 * g + b >= 508 ? DCE_MAPTOWHITE : 0);
        }
    }
    return 0;
}

static u32 dib_setpal(struct w16frame *f) { return setpal(A(f, 6), A(f, 4), D(f, 0), 0, 0); }
static u32 dib_getpal(struct w16frame *f) { return setpal(A(f, 6), A(f, 4), D(f, 0), 0, 1); }
static u32 dib_setpal_ext(struct w16frame *f) { return setpal(A(f, 10), A(f, 8), D(f, 4), D(f, 0), 0); }
static u32 dib_getpal_ext(struct w16frame *f) { return setpal(A(f, 10), A(f, 8), D(f, 4), D(f, 0), 1); }

static u32 xlat(segptr p, int get)
{
    u16 *t = p ? w16_lin(p) : 0;
    if (!t) {                       /* NULL: identity */
        for (int i = 0; i < 256; i++)
            pal_xlat[i] = (u16)i;
        have_xlat = 0;
        return 0;
    }
    if (get)
        memcpy(t, pal_xlat, sizeof pal_xlat);
    else {
        memcpy(pal_xlat, t, sizeof pal_xlat);
        have_xlat = 1;
    }
    return 0;
}

/* It returns with ES = the screen PDEVICE's selector, as on Windows 98 SE.
 * Matrox's MGA.DRV writes the PDEVICE through it next (win16-display.md). */
static u32 dib_setxlat(struct w16frame *f)
{
    u32 r = xlat(D(f, 0), 0);
    if (screen_pdev)
        f->es = SELOF(screen_pdev);
    return r;
}
static u32 dib_getxlat(struct w16frame *f) { return xlat(D(f, 0), 1); }
static u32 dib_setxlat_ext(struct w16frame *f) { return xlat(D(f, 4), 0); }
static u32 dib_getxlat_ext(struct w16frame *f) { return xlat(D(f, 4), 1); }

static u32 dib_inquire(struct w16frame *f)
{
    u16 *ci = D(f, 0) ? w16_lin(D(f, 0)) : 0;   /* CURSORINFO: x and y rates */
    if (ci) {
        ci[0] = 1;
        ci[1] = 1;
    }
    return 4;
}

/* CreateDIBPDevice(lpInfo, lpDevice, lpBits, wFlags): a DIBENGINE header
 * for a DIB; the result goes in EAX too */
static u32 dib_create_pdev(struct w16frame *f)
{
    const u8 *bi = w16_lin(D(f, 10));
    struct dibengine *de = w16_lin(D(f, 6));
    segptr bits = D(f, 2);
    if (!bi || !de)
        return 0;
    s32 w = *(const s32 *)(bi + 4), h = *(const s32 *)(bi + 8);
    u16 bpp = *(const u16 *)(bi + 14);
    memset(de, 0, sizeof *de);
    de->type = TYPE_DIBENG;
    de->width = (u16)w;
    de->height = (u16)(h < 0 ? -h : h);
    de->widthbytes = (u16)(((w * bpp + 31) / 32) * 4);
    de->planes = 1;
    de->bpp = (u8)bpp;
    de->delta = de->widthbytes;
    de->bitssel = SELOF(bits);
    de->bitsoff = OFFOF(bits);
    /* bottom-up: start at the top line. A surface in video memory (VRAM,
     * a minidriver's screen) is top-down whatever the sign: BOXV9X gives
     * its frame buffer a positive height and draws top-down on Windows 98
     * (win16-display.md). */
    if (h > 0 && !(A(f, 0) & DE_VRAM)) {
        de->bitsoff += (u32)(h - 1) * de->widthbytes;
        de->delta = -(s32)de->widthbytes;
    }
    de->flags = A(f, 0);
    /* The masks say 5:6:5: the Rendition drivers leave FIVE6FIVE to us.
     * Without masks, or with those of 5:5:5, the caller's bit stays. */
    if (bpp == 16 && *(const u32 *)(bi + 16) == 3 && *(const u32 *)(bi + 40) == 0xF800)
        de->flags |= DE_565;
    de->version = 0x400;
    de->bmi = D(f, 10);
    de->pdevice = D(f, 6);
    f->eax = sizeof *de;
    return sizeof *de;
}

/* ----------------------------------------------------------------- text */

/* GDI's realized raster font (FONTINFO): the .FNT header from dfType on,
 * in the 3.0 layout (dfFlags .. dfReserved1 present), then the character
 * table of 6-byte entries (width, 32-bit offset of the glyph from the
 * start of the FONTINFO), one per character and one more after the last.
 * A glyph is columns of 8 pixels, dfPixHeight bytes each. */
#define FI_ASCENT 8
#define FI_HEIGHT 22
#define FI_FIRST 29
#define FI_LAST 30
#define FI_DEFAULT 31
#define FI_BREAK 32
#define FI_TABLE 82

#define ETO_OPAQUE_ 0x0002
#define TEXT_TRANSPARENT 0x0001     /* the string bitmap callback's flags */

struct rect16 { s16 left, top, right, bottom; } __attribute__((packed));

static u8 *mono_buf;                /* the laid out string, for the driver */
static segptr mono_ptr;
#define MONO_SIZE 0x8000

struct text {
    const u8 *fi;
    const u8 *s;
    const s16 *widths;
    int n, h, extra, brk_extra, brk;
    int width;                      /* the bitmap's width in pixels */
};

static int text_init(struct text *t, segptr font, segptr str, int n, segptr widths, const struct drawmode *dm)
{
    memset(t, 0, sizeof *t);
    t->fi = w16_lin(font);
    t->s = w16_lin(str);
    t->widths = widths ? w16_lin(widths) : 0;
    if (!t->fi || (n && !t->s) || (*(const u16 *)t->fi & 1))
        return 0;
    t->n = n;
    t->h = *(const u16 *)(t->fi + FI_HEIGHT);
    t->extra = dm ? dm->charextra : 0;
    t->brk_extra = dm ? dm->tbreakextra : 0;
    t->brk = t->fi[FI_BREAK] + t->fi[FI_FIRST];
    int x = 0, right = 0;
    for (int i = 0; i < n; i++) {
        int w = 0;
        u32 c = t->s[i];
        if (c < t->fi[FI_FIRST] || c > t->fi[FI_LAST])
            c = (u32)t->fi[FI_DEFAULT] + t->fi[FI_FIRST];
        if (c >= t->fi[FI_FIRST] && c <= t->fi[FI_LAST])
            w = *(const u16 *)(t->fi + FI_TABLE + (c - t->fi[FI_FIRST]) * 6);
        if (x + w > right)
            right = x + w;
        x += t->widths ? t->widths[i] : w + t->extra + (t->s[i] == t->brk ? t->brk_extra : 0);
        if (x > right)
            right = x;
    }
    t->width = right;
    return 1;
}

/* the string as a 1 bpp bitmap of h rows of wb bytes, leftmost pixel in
 * bit 7: the string's first pixel at bit start (negative: that many
 * pixels are cut off on the left), anything past wb bytes cut off */
static void text_layout(const struct text *t, u8 *out, int wb, int start)
{
    memset(out, 0, (u32)(wb * t->h));
    int x = start, h = t->h, end = wb * 8;
    for (int i = 0; i < t->n && x < end; i++) {
        u32 c = t->s[i];
        if (c < t->fi[FI_FIRST] || c > t->fi[FI_LAST])
            c = (u32)t->fi[FI_DEFAULT] + t->fi[FI_FIRST];
        int w = 0;
        if (c >= t->fi[FI_FIRST] && c <= t->fi[FI_LAST]) {
            const u8 *e = t->fi + FI_TABLE + (c - t->fi[FI_FIRST]) * 6;
            w = *(const u16 *)e;
            const u8 *g = t->fi + *(const u32 *)(e + 2);
            for (int c0 = 0; c0 < w; c0 += 8, g += h) {
                int px = x + c0, cw = w - c0 < 8 ? w - c0 : 8;
                if (px <= -8 || px >= end)
                    continue;
                u8 keep = (u8)(0xFF00u >> cw);
                if (px < 0) {           /* only its right part is in */
                    u8 *o = out;
                    for (int r = 0; r < h; r++, o += wb)
                        o[0] |= (u8)((g[r] & keep) << -px);
                    continue;
                }
                int sh = px & 7, two = sh && (px >> 3) + 1 < wb;
                u8 *o = out + (px >> 3);
                for (int r = 0; r < h; r++, o += wb) {
                    u8 v = g[r] & keep;
                    o[0] |= (u8)(v >> sh);
                    if (two)
                        o[1] |= (u8)(v << (8 - sh));
                }
            }
        }
        x += t->widths ? t->widths[i] : w + t->extra + (t->s[i] == t->brk ? t->brk_extra : 0);
    }
}

/* the visible part of the string's box: clip, opaque rectangle and surface */
static int text_clip(const struct surf *d, int x, int y, int w, int h, const struct rect16 *clip, int *r)
{
    r[0] = x; r[1] = y; r[2] = x + w; r[3] = y + h;
    if (clip) {
        if (clip->left > r[0]) r[0] = clip->left;
        if (clip->top > r[1]) r[1] = clip->top;
        if (clip->right < r[2]) r[2] = clip->right;
        if (clip->bottom < r[3]) r[3] = clip->bottom;
    }
    if (r[0] < 0) r[0] = 0;
    if (r[1] < 0) r[1] = 0;
    if (r[2] > d->w) r[2] = d->w;
    if (r[3] > d->h) r[3] = d->h;
    return r[0] < r[2] && r[1] < r[3];
}

/* the driver's callbacks run with the data segment it called us with */
static struct w16regs *cb_regs(struct w16regs *r, const struct w16frame *f)
{
    memset(r, 0, sizeof *r);
    r->ds = (u16)f->ds;
    r->es = (u16)f->es;
    return r;
}

static u32 text_draw(struct w16frame *f, segptr dev, int x, int y, segptr clipp, segptr str, s16 count,
                     segptr font, segptr dmp, segptr widths, segptr opaque, u16 options,
                     segptr cb_text, segptr cb_opaque)
{
    struct w16regs cr_regs;
    const struct drawmode *dm = dmp ? w16_lin(dmp) : 0;
    const struct rect16 *clip = clipp ? w16_lin(clipp) : 0;
    struct text t;
    int n = count < 0 ? -count : count;
    if (!text_init(&t, font, str, n, widths, dm))
        return 0;
    u32 extent = (u32)(u16)t.h << 16 | (u16)t.width;
    if (w16_trace)
        w16_log("text at %d,%d n=%d %dx%d opt=%x clip=%d,%d-%d,%d cb=%x,%x", x, y, count, t.width, t.h, options,
                clip ? clip->left : -1, clip ? clip->top : -1, clip ? clip->right : -1, clip ? clip->bottom : -1,
                cb_text, cb_opaque);
    if (count < 0)
        return extent;
    struct surf d;
    if (!get_surf(dev, &d))
        return 0;
    u32 m = pxmask(d.bpp);
    u32 fg = dm ? dm->textcolor & m : 0, bg = dm ? dm->bkcolor & m : m;
    int r[4];
    if (opaque && (options & ETO_OPAQUE_)) {
        const struct rect16 *op = w16_lin(opaque);
        if (op && text_clip(&d, op->left, op->top, op->right - op->left, op->bottom - op->top, clip, r)) {
            if (cb_opaque) {
                u16 a[8] = { SELOF(dev), OFFOF(dev), (u16)(bg >> 16), (u16)bg,
                             (u16)r[0], (u16)r[1], (u16)(r[2] - r[0]), (u16)(r[3] - r[1]) };
                w16_call(cb_opaque, cb_regs(&cr_regs, f), a, 8);
            } else {
                struct physbrush b;
                memset(&b, 0, sizeof b);
                b.flags = BR_SOLID;
                b.fg = bg;
                begin_access(&d, r[0], r[1], r[2], r[3]);
                fill(&d, r[0], r[1], r[2] - r[0], r[3] - r[1], 0xF0, &b);
                end_access(&d);
            }
        }
    }
    if (!n || !t.width || !text_clip(&d, x, y, t.width, t.h, clip, r))
        return extent;
    /* The bitmap holds the visible columns only, from r[0], whose screen
     * x & 7 is where in the first byte they start: a minidriver's colour
     * expansion takes the bitmap so, and is never handed one to clip. */
    int phase = r[0] & 7, wb = ((phase + r[2] - r[0] + 15) >> 4) << 1;
    if (!mono_buf) {
        mono_buf = mem_alloc(MONO_SIZE);
        mono_ptr = SEGPTR(w16_sel_new((u32)mono_buf, MONO_SIZE - 1, 0), 0);
    }
    if ((u32)(wb * t.h) > MONO_SIZE)
        return 0;
    text_layout(&t, mono_buf, wb, x - r[0] + phase);
    int transparent = !dm || dm->bkmode != 2;   /* OPAQUE */
    int top = r[1] - y;
    if (cb_text) {
        static struct rect16 cr;
        static segptr crp;
        if (!crp)
            crp = SEGPTR(w16_sel_new((u32)&cr, sizeof cr - 1, 0), 0);
        cr.left = (s16)r[0]; cr.top = (s16)r[1]; cr.right = (s16)r[2]; cr.bottom = (s16)r[3];
        segptr bm = mono_ptr + (u32)(top * wb);
        u16 a[15] = { SELOF(dev), OFFOF(dev), SELOF(bm), OFFOF(bm),
                      (u16)(transparent ? TEXT_TRANSPARENT : 0), (u16)(bg >> 16), (u16)bg,
                      (u16)(fg >> 16), (u16)fg, (u16)r[0], (u16)r[1], (u16)wb, (u16)(r[3] - r[1]),
                      SELOF(crp), OFFOF(crp) };
        w16_call(cb_text, cb_regs(&cr_regs, f), a, 15);
        return extent;
    }
    begin_access(&d, r[0], r[1], r[2], r[3]);
    for (int j = r[1]; j < r[3]; j++) {
        const u8 *src = mono_buf + (j - y) * wb;
        for (int i = r[0]; i < r[2]; i++) {
            int b = i - r[0] + phase, on = (src[b >> 3] >> (7 - (b & 7))) & 1;
            if (on)
                putpx(&d, i, j, fg);
            else if (!transparent)
                putpx(&d, i, j, bg);
        }
    }
    end_access(&d);
    return extent;
}

static u32 text_out(struct w16frame *f, int ext)
{
    int o = ext ? 8 : 0;
    return text_draw(f, D(f, o + 36), (s16)A(f, o + 34), (s16)A(f, o + 32), D(f, o + 28), D(f, o + 24),
                     (s16)A(f, o + 22), D(f, o + 18), D(f, o + 14), D(f, o + 6), D(f, o + 2), A(f, o),
                     ext ? D(f, 4) : 0, ext ? D(f, 0) : 0);
}

/* DIB_StrBlt(lpDestDev, x, y, lpClipRect, lpString, wCount, lpFontInfo,
 * lpDrawMode, lpTextXForm): the old text call, ExtTextOut without
 * widths, opaque rectangle or options; 80000000h on failure */
static u32 dib_strblt(struct w16frame *f)
{
    u32 r = text_draw(f, D(f, 26), (s16)A(f, 24), (s16)A(f, 22), D(f, 18), D(f, 14), (s16)A(f, 12),
                      D(f, 8), D(f, 4), 0, 0, 0, 0, 0);
    return r ? r : 0x80000000u;
}

/* DIB_GetCharWidth(lpDestDev, lpBuffer, wFirstChar, wLastChar,
 * lpFontInfo, lpDrawMode, lpFontTrans): the advance of each character of
 * the range, a WORD each; characters the font lacks get the default
 * character's. The glyph widths alone: GDI adds the DRAWMODE's extra
 * spacing (our choice). */
static u32 dib_getcharwidth(struct w16frame *f)
{
    u16 *out = D(f, 16) ? w16_lin(D(f, 16)) : 0;
    const u8 *fi = D(f, 8) ? w16_lin(D(f, 8)) : 0;
    u16 first = A(f, 14), last = A(f, 12);
    if (!out || !fi || last < first || (*(const u16 *)fi & 1))
        return 0;
    for (u32 c = first; c <= last; c++) {
        u32 k = c;
        if (k < fi[FI_FIRST] || k > fi[FI_LAST])
            k = (u32)fi[FI_DEFAULT] + fi[FI_FIRST];
        out[c - first] = k >= fi[FI_FIRST] && k <= fi[FI_LAST] ?
                         *(const u16 *)(fi + FI_TABLE + (k - fi[FI_FIRST]) * 6) : 0;
    }
    return 1;
}

static u32 dib_exttextout(struct w16frame *f) { return text_out(f, 0); }
static u32 dib_exttextout_ext(struct w16frame *f) { return text_out(f, 1); }

static u32 ret_one(struct w16frame *f) { (void)f; return 1; }
static u32 ret_zero(struct w16frame *f) { (void)f; return 0; }

#define E(o, n, name, fn) { o, n, name, fn, 0 }

static const struct w16entry dib_e[] = {
    E(1, 32, "DIB_BitBlt", dib_bitblt),
    E(2, 12, "DIB_ColorInfo", dib_colorinfo),
    E(3, 14, "DIB_Control", dib_control),
    E(4, 4, "DIB_Disable", dib_disable),
    E(5, 18, "DIB_Enable", dib_enable),
    E(6, 16, "DIB_EnumDFonts", ret_one),
    E(7, 14, "DIB_EnumObj", ret_one),
    E(8, 28, "DIB_Output", dib_output),
    E(9, 16, "DIB_Pixel", dib_pixel),
    E(10, 18, "DIB_RealizeObject", dib_realize),
    E(11, 30, "DIB_StrBlt", dib_strblt),
    E(12, 14, "DIB_ScanLR", dib_scanlr),
    E(13, 12, "DIB_DeviceMode", ret_one),
    E(14, 40, "DIB_ExtTextOut", dib_exttextout),
    E(15, 24, "DIB_GetCharWidth", dib_getcharwidth),
    E(16, 14, "DIB_DeviceBitmap", ret_zero),
    E(17, 28, "DIB_FastBorder", ret_zero),
    E(18, 12, "DIB_SetAttribute", ret_zero),
    E(19, 26, "DIB_DibBlt", dib_dibblt),
    E(20, 0, "DIB_CreateDIBitmap", ret_zero),
    E(21, 32, "DIB_DibToDevice", dib_dibtodevice),
    E(22, 8, "DIB_SetPalette", dib_setpal),
    E(23, 8, "DIB_GetPalette", dib_getpal),
    E(24, 4, "DIB_SetPaletteTranslate", dib_setxlat),
    E(25, 4, "DIB_GetPaletteTranslate", dib_getxlat),
    E(26, 12, "DIB_UpdateColors", ret_zero),
    E(27, 40, "DIB_StretchBlt", dib_stretchblt),
    E(28, 50, "DIB_StretchDIBits", dib_stretchdibits),
    E(29, 16, "DIB_SelectBitmap", ret_one),
    E(30, 16, "DIB_BitmapBits", dib_bitmapbits),
    E(101, 4, "DIB_Inquire", dib_inquire),
    E(102, 8, "DIB_SetCursorExt", dib_setcursor),
    E(103, 8, "DIB_MoveCursorExt", dib_movecursor),
    E(104, 4, "DIB_CheckCursorExt", dib_checkcursor),
    E(105, 14, "DIB_BeginAccess", dib_beginaccess),
    E(106, 6, "DIB_EndAccess", dib_endaccess),
    E(300, 14, "CreateDIBPDevice", dib_create_pdev),
    E(400, 22, "DIB_RealizeObjectExt", dib_realize_ext),
    E(401, 30, "DIB_DibBltExt", dib_dibblt_ext),
    E(402, 18, "DIB_EnumObjExt", ret_one),
    E(403, 48, "DIB_ExtTextOutExt", dib_exttextout_ext),
    E(404, 16, "DIB_UpdateColorsExt", ret_zero),
    E(405, 12, "DIB_SetPaletteExt", dib_setpal_ext),
    E(406, 12, "DIB_GetPaletteExt", dib_getpal_ext),
    E(407, 8, "DIB_SetPaletteTranslateExt", dib_setxlat_ext),
    E(408, 8, "DIB_GetPaletteTranslateExt", dib_getxlat_ext),
};

const struct w16builtin w16_dibeng = { "DIBENG", dib_e, sizeof dib_e / sizeof dib_e[0] };
