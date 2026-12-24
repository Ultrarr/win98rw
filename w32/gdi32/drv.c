/* GDI32.DLL for win98rw: a Windows 98 display driver as the screen.
 * The driver installed for the display adapter (its driver key's
 * DEFAULT\drv; the kernel has loaded its mini-VDD, kernel/dispdrv.c), or
 * the one W98RW_DISPLAY=CIRRUSMM.DRV names by hand, is any 16-bit display
 * minidriver, loaded with W16HOST.DLL. GDI32 enables it instead of
 * setting a VESA mode: the driver sets the mode, and GDI32 hands it
 * screen to screen copies with any raster operation and fills: solid,
 * dithered and patterned, in all operations too, solid lines one pixel wide,
 * and rectangles and ellipses under such a pen. What the driver only passes on to the DIB engine GDI32 stops
 * asking for (drv_can, drv_can_copy, drv_can_line, drv_can_shape). What comes from a
 * bitmap goes through video memory (drvbmp.c). W98RW_DISPLAY=OFF: no driver.
 * Everything else, text too, GDI32 draws into the frame buffer itself,
 * after the driver's BeginAccess has waited for the accelerator.
 * W98RW_W16TRACE=1 logs the driver's calls.
 * The driver's memory is in the shared arena (W16HOST allocates there),
 * so every process draws through the same enabled driver.
 * Specification: docs/cleanroom/win16-display.md, sections 5 and 6.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "drv.h"
#include "../../common/dispdrv.h"

int drv_on;
int drv_banked;
static u32 fn_reenable, fn_gamma, fn_validate, fn_setpal, fn_setcursor, driver_info;
static u8 gdiinfo[256];            /* refreshed by ReEnable */
static int busy;                    /* the accelerator may still be drawing */
static int in_call;
static int start_open;              /* DISPDRV.STS is there: the start has not ended */
static DWORD start_tick;
#define START_MS 3000

static u32 (WINAPI *call16)(u32, const u16 *, int, void *);
static u32 (WINAPI *call_args)(u32, const u32 *, int, int);
static u32 (WINAPI *map_ls)(const void *, u32);
static void (WINAPI *unmap_ls)(u32);
static void *(WINAPI *map_sl)(u32);
static void (WINAPI *screen_switch)(int);
static int (WINAPI *destroy_driver)(void);
static u32 fn_bitblt, fn_realize, fn_disable, fn_control, fn_output;
static u32 pdev, dmode, begin_acc;
static u8 *pdev_mem;

/* DIBENGINE (dibeng.h) */
#define DE_DELTA 14
#define DE_BITSOFF 22
#define DE_BITSSEL 26
#define DE_FLAGS 28
#define DE_565 0x0040
#define DE_BANKEDVRAM 0x4000     /* VFlatD makes the banked frame buffer look linear */
#define DE_BEGIN 36

/* the physical brush of the DIB engine, solid, one per palette index */
#define BRUSH_BYTES 334
#define BRUSH_FG 4
#define BRUSH_BITS 78
static u32 brush16[256];
static u8 *wide_brush;              /* one of a single colour above 8 bits a pixel */
static u32 wide16;
static int wide_bpp;
static u32 tile16;                  /* an 8 x 8 pattern, the last one drawn */
static int tile_bpp;
static u32 tile_px[64];

/* Whether the chip does an operation is not in the GDIINFO: a driver
 * hands what it cannot do to the DIB engine, which is slower than GDI32's
 * own loops. W16HOST counts what the engine draws on the screen. By the
 * kind of brush, plain (drv_plain) or 8 x 8, and by the operation (its ROP2 - 1), or of
 * a copy of the screen onto itself (the low digit of its code). */
#define FROM_ITSELF 2
static volatile u32 *engine_draws;
static struct handed {
    u8 engine;                      /* how many times in a row the engine did it */
    u8 narrow;                      /* up to this width it always does (CIRRUSMM.DRV: 8 pixels) */
} handed[4][16];
#define NARROW_MIN 7                /* no call for less: the CPU is quicker, if it need not wait for the chip */
#define NARROW_MAX 32

/* GDI's bitmap in memory (type 0) as a driver takes it */
struct w16bitmap {
    u16 type, w, h, widthbytes;
    u8 planes, bpp;
    u32 bits, widthplanes, pdevice;
    u16 rest[5];
} __attribute__((packed));

static u16 hi(u32 v) { return (u16)(v >> 16); }
static u16 lo(u32 v) { return (u16)v; }

/* For the calls that every figure makes: two WORD arguments as they lie on
 * the 16-bit stack, the later one first */
static inline u32 words(int later, int earlier) { return (u32)earlier << 16 | (u16)later; }

/* before the CPU touches the frame buffer */
void drv_sync(void)
{
    accel_sync();                   /* our own chip driver's blitter (accel.c) */
    if (!busy || in_call || screen_away)
        return;
    busy = 0;
    if (!begin_acc)
        return;
    /* wFlags, bottom, right, top, left, lpDevice */
    u32 a[4] = { 1u << 16, words((u16)screen.h, (u16)screen.w), 0, pdev };
    in_call++;
    call_args(begin_acc, a, 4, 1);
    in_call--;
}

/* A full-screen DOS program gets the chip (on 0) or has given it back.
 * The driver hears of it as from Windows' VDD: chips like the S3 Trio64
 * need it before ReEnable, which waits for a drawing engine that is off
 * in the VGA modes. */
void drv_switch(int on)
{
    if (on) {
        busy = 0;                   /* nothing of ours is drawing */
    } else {
        drv_sync();                 /* the last blit ends first */
        drv_dev_reset();
    }
    in_call++;
    if (screen_switch)
        screen_switch(on);
    in_call--;
}

#define HOT static inline __attribute__((always_inline))    /* in every small figure's way */

u32 drv_dev16(const struct surf *s) { return s->is_screen ? pdev : s->chip; }

HOT int bitblt(u32 to, int dx, int dy, u32 src, int sx, int sy, int w, int h, u32 rop, u32 brush)
{
    u32 a[8] = { dmode, brush, rop, words(h, w), words(sy, sx), src, words(dy, dx), to };
    in_call++;
    u16 r = (u16)call_args(fn_bitblt, a, 8, 0);
    in_call--;
    busy = 1;
    return r != 0;
}

/* The 16 raster operations of a brush and the destination, by ROP2 - 1:
 * drivers compare the whole dword. */
static const u32 rops[16] = {
    0x00000042, 0x000500A9, 0x000A0329, 0x000F0001, 0x00500325, 0x00550009, 0x005A0049, 0x005F00E9,
    0x00A000C9, 0x00A50065, 0x00AA0029, 0x00AF0229, 0x00F00021, 0x00F50225, 0x00FA0089, 0x00FF0062,
};
static int rop_no(u32 code) { return (int)((code & 3) | (code >> 2 & 12)); }

/* Is the driver to be asked for this operation without a source (a ROP3
 * code), under a plain brush or an 8 x 8 one? At 32 bits a pixel an
 * inversion would set the byte that GDI32 keeps 0. */
int drv_can(u32 code, int tile)
{
    return drv_on && !screen_away && (screen.bpp != 32 || code == 0xF0) && handed[tile][rop_no(code)].engine < ENGINE_MAX;
}

HOT struct handed *wide_enough(struct handed *h, int w)
{
    return w > (busy ? h->narrow : imax(h->narrow, NARROW_MIN)) ? h : NULL;
}

HOT struct handed *handed_for(const RECT *r, u32 code, int tile)
{
    return wide_enough(&handed[tile][rop_no(code)], r->right - r->left);
}

/* after a call w pixels wide: did the chip do it? before: *engine_draws then.
 * 1: the engine did it once too often, just now */
HOT int note_engine(struct handed *h, int w, int ok, u32 before)
{
    if (ok && (!engine_draws || *engine_draws == before))
        h->engine = 0;
    else if (w <= NARROW_MAX)
        h->narrow = (u8)w;
    else
        return ++h->engine == ENGINE_MAX;
    return 0;
}

HOT int brush_blt(const struct surf *s, const RECT *r, u32 code, int tile, u32 brush, struct handed *h)
{
    u32 before = engine_draws ? *engine_draws : 0;
    int w = r->right - r->left;
    int ok = bitblt(drv_dev16(s), r->left, r->top, 0, 0, 0, w, r->bottom - r->top, rops[rop_no(code)], brush);
    if (note_engine(h, w, ok, before) && (code == 0xF0 || code == 0x55))
        dbgout("gdi: rop %x with %s brush at %d bpp: not by the chip\n", code, tile ? "a pattern" : "a plain", screen.bpp);
    return ok;
}

/* the driver's physical brush for a LOGBRUSH; 0 for a refusal. The DIB engine
 * returns the size of its brush, MGAPDX64.DRV with its own format 8001h. */
static u32 realize(const void *logbrush, u32 out)
{
    static u8 lb[16];
    static u32 lb16;
    if (!lb16)
        lb16 = map_ls(lb, sizeof lb);
    memcpy(lb, logbrush, sizeof lb);
    u16 a[9] = { hi(pdev), lo(pdev), 2, hi(lb16), lo(lb16), hi(out), lo(out), 0, 0 };
    in_call++;
    u32 n = call16(fn_realize, a, 9, NULL);
    in_call--;
    return (u16)n;
}

/* the driver's brush from 8 x 8 pixel values */
static int realize_bits(const u32 px[64], u32 out)
{
    static struct bitmap8 {
        struct w16bitmap b;
        u8 px[8 * 8 * 4];
    } bm;
    static u32 bm16;
    if (!bm16)
        bm16 = map_ls(&bm, sizeof bm);
    int bypp = screen.bpp / 8;
    bm.b.w = bm.b.h = 8;
    bm.b.widthbytes = (u16)(8 * bypp);
    bm.b.planes = 1;
    bm.b.bpp = (u8)screen.bpp;
    bm.b.bits = bm16 + (u32)__builtin_offsetof(struct bitmap8, px);
    bm.b.widthplanes = 8u * 8 * (u32)bypp;
    for (int i = 0; i < 64; i++)
        memcpy(bm.px + i * bypp, &px[i], (unsigned)bypp);
    u8 lb[16] = { BS_PATTERN };
    memcpy(lb + 2, &bm16, 4);
    return realize(lb, out) != 0;
}

/* the COLORREF that is the pixel value v: a palette index at 8 bits (FF in
 * the high byte), else its red, green and blue */
static u32 physical_colour(u32 v)
{
    if (screen.bpp == 8)
        return 0xFF000000u | (v & 0xFF);
    u32 out = 0;
    const u32 masks[3] = { screen.rmask, screen.gmask, screen.bmask };
    for (int i = 0; i < 3 && masks[i]; i++) {
        u32 top = masks[i] >> __builtin_ctz(masks[i]), c = (v & masks[i]) >> __builtin_ctz(masks[i]);
        out |= (c * 255 + top / 2) / top << 8 * i;
    }
    return out;
}

/* A solid brush of the pixel value v at out (memory b, BRUSH_BYTES + 64).
 * The DIB engine's brush gets the value itself, so no colour is converted.
 * Some drivers return a brush of their own size, or keep notes for the chip
 * behind the engine's bytes (ATI2DRAA.DRV): brushes of two colours then
 * differ in other bytes too, and the colour cannot be changed afterwards.
 * Those get the colour, and when it did not come out as the value, a pattern of it. */
static int realize_solid(u8 *b, u32 out, u32 v)
{
    static int own_bpp, own;
    int bypp = screen.bpp / 8;
    u8 lb[16] = { 0 };                  /* LOGBRUSH: BS_SOLID, black */
    if (own_bpp != screen.bpp) {
        u8 white[BRUSH_BYTES + 64];
        memset(b, 0, sizeof white);
        memset(lb + 2, 0xFF, 3);
        realize(lb, out);
        memcpy(white, b, sizeof white);
        memset(b, 0, sizeof white);
        memset(lb + 2, 0, 3);
        u32 n = realize(lb, out);
        if (!n)
            return 0;
        own = n != BRUSH_BYTES;
        for (int i = 0; i < (int)sizeof white; i++)
            if (white[i] != b[i] && (i < BRUSH_FG || i >= BRUSH_FG + 4) && (i < BRUSH_BITS || i >= BRUSH_BITS + 64 * bypp))
                own = 1;
        own_bpp = screen.bpp;
        if (own)
            dbgout("gdi: the display driver has its own brush format (%x)\n", n);
    }
    if (own) {
        u32 c = physical_colour(v), px[64];
        memcpy(lb + 2, &c, 4);
        if (realize(lb, out) == BRUSH_BYTES && !memcmp(b + BRUSH_FG, &v, (unsigned)bypp) &&
            !memcmp(b + BRUSH_BITS, &v, (unsigned)bypp))
            return 1;
        for (int i = 0; i < 64; i++)
            px[i] = v;
        return realize_bits(px, out);
    }
    if (!realize(lb, out))
        return 0;
    memcpy(b + BRUSH_FG, &v, 4);
    for (int i = 0; i < 64; i++)
        memcpy(b + BRUSH_BITS + i * bypp, &v, (unsigned)bypp);
    return 1;
}

static u32 brush_for(u32 index)
{
    index &= 0xFF;
    if (!brush16[index]) {
        u8 *b = mem_alloc(BRUSH_BYTES + 64);
        u32 b16 = map_ls(b, BRUSH_BYTES + 64);
        if (!realize_solid(b, b16, index))
            return 0;
        brush16[index] = b16;
    }
    return brush16[index];
}

static u32 wide_for(u32 v)
{
    static u32 wide_v;
    if (!wide_brush) {
        wide_brush = mem_alloc(BRUSH_BYTES + 64);
        wide16 = map_ls(wide_brush, BRUSH_BYTES + 64);
    }
    if (wide_bpp == screen.bpp && wide_v == v)
        return wide16;
    wide_bpp = 0;
    if (!realize_solid(wide_brush, wide16, v))
        return 0;
    wide_v = v;
    wide_bpp = screen.bpp;
    return wide16;
}

/* A rectangle of the surface under one pixel value; 0: draw it yourself */
int drv_fill(struct surf *s, const RECT *r, u32 v, u32 code)
{
    struct handed *h = handed_for(r, code, drv_plain(v));
    u32 b = !h ? 0 : screen.bpp == 8 ? brush16[v & 0xFF] ? brush16[v & 0xFF] : brush_for(v) : wide_for(v);
    return b && brush_blt(s, r, code, 0, b, h);
}

/* The physical brush of 8 x 8 pixel values, px[y & 7][x & 7] at the place
 * (x, y) of the screen, or 0. The driver makes it from a bitmap, as from GDI. */
static u32 tile_for(const u32 px[64])
{
    if (tile_bpp == screen.bpp && !memcmp(px, tile_px, sizeof tile_px))
        return tile16;
    if (!tile16)
        tile16 = map_ls(mem_alloc(BRUSH_BYTES + 64), BRUSH_BYTES + 64);
    tile_bpp = 0;
    if (!realize_bits(px, tile16))
        return 0;
    memcpy(tile_px, px, sizeof tile_px);
    tile_bpp = screen.bpp;
    return tile16;
}

/* A rectangle of the screen under such a pattern; 0: draw it yourself. In
 * its own bitmaps S3MM.DRV has the pattern start at the screen's (0,0). */
int drv_tile(const RECT *r, const u32 px[64], u32 code)
{
    struct handed *h = handed_for(r, code, 1);
    u32 b = h ? tile_for(px) : 0;
    return b && brush_blt(&screen, r, code, 1, b, h);
}

/* Solid lines one pixel wide go to the driver's Output as a polyline of
 * up to LINE_POINTS points (the last is left out, as in GDI). Drivers of chips
 * without a line engine hand it to the DIB engine, which refuses: GDI32's
 * own loop is quicker. */
#define PEN_BYTES 12
#define PEN_COLOUR 8                    /* where the engine's has its pixel value */
#define PEN_ALL (PEN_BYTES + 32)        /* with what a driver writes behind it */
static struct lineargs {
    short pt[LINE_POINTS][2], clip[4];
    u8 lp[10];                      /* LOGPEN: PS_SOLID, one pixel, black */
    u8 pen[PEN_ALL];                /* the engine's physical pen: its colour is the last dword */
    short dm[24];                   /* DRAWMODE */
} *la;
static u32 la16;
static int line_refused, pen_bpp;
#define LA(f) (la16 + (u32)__builtin_offsetof(struct lineargs, f))

int drv_can_line(void)
{
    return drv_on && !screen_away && fn_output && screen.bpp != 32 && line_refused < ENGINE_MAX;
}

static int realize_pen(u32 colour)
{
    u16 a[9] = { hi(pdev), lo(pdev), 1, hi(LA(lp)), lo(LA(lp)), hi(LA(pen)), lo(LA(pen)), 0, 0 };
    memset(la->pen, 0, sizeof la->pen);
    memcpy(la->lp + 6, &colour, 4);
    in_call++;
    u32 size = call16(fn_realize, a, 9, NULL);
    in_call--;
    return (u16)size == PEN_BYTES;
}

/* four bytes of pixels of the value v */
static u32 pixels(u32 v)
{
    return screen.bpp == 8 ? (v & 0xFF) * 0x01010101u : screen.bpp == 16 ? (v & 0xFFFF) * 0x10001u : v;
}

/* What the driver makes of a black and a white pen in this mode: the engine's
 * has a flag for black at offset 4 and the pixel value in the last dword, where
 * GDI32 puts others. MGA.DRV (Matrox Impression) returns the same size, but
 * writes the value once more behind it, in all bytes, and its chip takes that. */
static u32 pens[2][PEN_ALL / 4];
static int pen_own;
static u32 pen_value;

static void colour_pen(u32 *p, const u32 *white, u32 v)
{
    p[PEN_COLOUR / 4] = v;
    for (int i = PEN_BYTES / 4; pen_own && i < PEN_ALL / 4; i++)
        if (white[i] == pixels(white[PEN_COLOUR / 4]))
            p[i] = pixels(v);
}

/* 0: pens that GDI32 cannot colour, which a blue one shows */
static int learn_pens(void)
{
    u32 blue[PEN_ALL / 4], try[PEN_ALL / 4];
    if (!realize_pen(0x800000))
        return 0;
    memcpy(blue, la->pen, PEN_ALL);
    if (!realize_pen(0xFFFFFF))
        return 0;
    memcpy(pens[1], la->pen, PEN_ALL);
    if (!realize_pen(0))
        return 0;
    memcpy(pens[0], la->pen, PEN_ALL);
    pen_value = 0;
    pen_own = memcmp(pens[0] + PEN_BYTES / 4, pens[1] + PEN_BYTES / 4, PEN_ALL - PEN_BYTES) != 0;
    if (!pen_own)
        return 1;
    memcpy(try, pens[1], PEN_ALL);
    colour_pen(try, pens[1], blue[PEN_COLOUR / 4]);
    int known = !memcmp(try, blue, PEN_ALL);
    dbgout("gdi: the display driver has its own pen format%s\n", known ? "" : ", unknown");
    return known;
}

/* la is there and its pen is one of this mode's in colour v; 0: a pen of
 * the driver's own that GDI32 does not know */
static int pen_ready(u32 v)
{
    if (!la) {
        la = mem_alloc(sizeof *la);
        la16 = map_ls(la, sizeof *la);
        la->dm[1] = TRANSPARENT;
    }
    if (pen_bpp != screen.bpp) {
        pen_bpp = 0;
        if (!learn_pens())
            return 0;
        pen_bpp = screen.bpp;
    }
    if (v != pen_value) {
        memcpy(la->pen, pens[v != 0], PEN_ALL);
        if (v)
            colour_pen((u32 *)la->pen, pens[1], v);
        pen_value = v;
    }
    return 1;
}

/* Output with la's points, clip rectangle and drawing mode: whether the
 * driver drew it without the engine */
static int output(const struct surf *s, int style, int n, u32 pen, u32 brush, int rop2)
{
    la->dm[0] = (short)rop2;
    u32 before = engine_draws ? *engine_draws : 0;
    u32 a[7] = { LA(clip), LA(dm), brush, pen, LA(pt), words(n, style), drv_dev16(s) };
    in_call++;
    u16 r = (u16)call_args(fn_output, a, 7, 0);
    in_call--;
    busy = 1;
    return r && r != 0xFFFF && (!engine_draws || *engine_draws == before);
}

static void clip_to(const RECT *clip)
{
    la->clip[0] = (short)clip->left; la->clip[1] = (short)clip->top;
    la->clip[2] = (short)clip->right; la->clip[3] = (short)clip->bottom;
}

int drv_lines(struct surf *s, const RECT *clip, const POINT *p, int n, u32 v, int rop2)
{
    if (!pen_ready(v)) {
        line_refused = ENGINE_MAX;
        return 0;
    }
    for (int i = 0; i < n; i++) {
        la->pt[i][0] = (short)p[i].x;
        la->pt[i][1] = (short)p[i].y;
    }
    clip_to(clip);
    if (output(s, 18 /* OS_POLYLINE */, n, LA(pen), 0, rop2)) {
        line_refused = 0;
        return 1;
    }
    if (++line_refused == ENGINE_MAX)
        dbgout("gdi: lines at %d bpp: not by the chip\n", screen.bpp);
    return 0;
}

/* An upright line as such a polyline, on a card with banks, where it takes
 * the CPU through many of them. CIRRUSMM.DRV has the chip fill it, though it
 * refuses other lines and rectangles as narrow. */
static int upright_refused;

int drv_upright(struct surf *s, const RECT *r, u32 v, int rop2)
{
    if (!drv_banked || !fn_output || screen.bpp == 32 || upright_refused >= ENGINE_MAX || r->bottom - r->top < UPRIGHT_MIN)
        return 0;
    if (!pen_ready(v)) {
        upright_refused = ENGINE_MAX;
        return 0;
    }
    la->pt[0][0] = la->pt[1][0] = (short)r->left;
    la->pt[0][1] = (short)r->top;
    la->pt[1][1] = (short)r->bottom;
    clip_to(r);
    if (output(s, 18 /* OS_POLYLINE */, 2, LA(pen), 0, rop2)) {
        upright_refused = 0;
        return 1;
    }
    if (++upright_refused == ENGINE_MAX)
        dbgout("gdi: upright lines at %d bpp: not by the chip\n", screen.bpp);
    return 0;
}

/* Whole rectangles and ellipses, as DRV_RECTANGLE and DRV_ELLIPSE */
static int shape_refused[2];

int drv_can_shape(int kind)
{
    return drv_on && !screen_away && fn_output && screen.bpp != 32 && shape_refused[kind != DRV_RECTANGLE] < ENGINE_MAX;
}

/* The brush of a figure without an inside. The DDK also allows a null
 * pointer, but CIRRUSMM.DRV then fills a rectangle with the last pattern. */
static u32 hollow_brush(void)
{
    static u32 hollow16;
    static int hollow_bpp;
    if (!hollow16)
        hollow16 = map_ls(mem_alloc(BRUSH_BYTES + 64), BRUSH_BYTES + 64);
    if (hollow_bpp != screen.bpp) {
        static const u8 lb[16] = { BS_HOLLOW };
        if (!realize(lb, hollow16))
            return 0;
        hollow_bpp = screen.bpp;
    }
    return hollow16;
}

/* The pen of a figure without an outline, for the same reason: a program
 * that drew a rectangle ended in CIRRUSMM.DRV on a GD5429. */
static u32 null_pen(void)
{
    static struct { u8 lp[10], pen[PEN_BYTES + 32]; } *np;
    static u32 np16;
    static int null_bpp;
    if (!np) {
        np = mem_alloc(sizeof *np);
        np16 = map_ls(np, sizeof *np);
        np->lp[0] = PS_NULL;
    }
    if (null_bpp != screen.bpp) {
        u32 out = np16 + sizeof np->lp;
        u16 a[9] = { hi(pdev), lo(pdev), 1, hi(np16), lo(np16), hi(out), lo(out), 0, 0 };
        in_call++;
        u32 size = call16(fn_realize, a, 9, NULL);
        in_call--;
        if ((u16)size != PEN_BYTES)
            return 0;
        null_bpp = screen.bpp;
    }
    return np16 + sizeof np->lp;
}

/* CIRRUSMM.DRV on a GD5429 draws a rectangle's outline at 16 bpp in the low
 * byte of the pen's colour alone. So the first outline of a mode whose colour
 * shows that is read back, and a chip that gets it wrong draws no others. */
static int outline_bpp, outline_wrong;

static int bytes_differ(u32 v)
{
    return screen.bpp == 16 ? (v & 255) != v >> 8 : screen.bpp > 16 && v != (v & 255) * 0x10101;
}

static int outline_right(struct surf *s, int x, int y, u32 v)
{
    drv_sync();
    outline_bpp = screen.bpp;
    outline_wrong = px_get(s, x, y) != v;
    if (outline_wrong)
        dbgout("gdi: outlines at %d bpp: in wrong colours by the chip\n", screen.bpp);
    return !outline_wrong;
}

int drv_shape(struct surf *s, int kind, const RECT *clip, const RECT *box, const u32 *pen, const u32 *solid, const u32 *px, int rop2)
{
    int *refused = &shape_refused[kind != DRV_RECTANGLE];
    if (!pen_ready(pen ? *pen : 0)) {
        *refused = ENGINE_MAX;
        return 0;
    }
    int look = 0, x = box->left, y = box->top;
    if (pen && kind == DRV_RECTANGLE && bytes_differ(*pen)) {
        look = outline_bpp != screen.bpp;
        if (look ? rop2 != R2_COPYPEN || x < clip->left || y < clip->top || x >= clip->right || y >= clip->bottom : outline_wrong)
            return 0;
    }
    u32 brush = px ? tile_for(px) : !solid ? hollow_brush() : screen.bpp == 8 ? brush_for(*solid) : wide_for(*solid);
    u32 pen16 = pen ? LA(pen) : null_pen();
    if (!brush || !pen16)
        return 0;
    la->pt[0][0] = (short)box->left; la->pt[0][1] = (short)box->top;
    /* a rectangle ends before its second point, an ellipse on it */
    int on = kind == DRV_ELLIPSE;
    la->pt[1][0] = (short)(box->right - on); la->pt[1][1] = (short)(box->bottom - on);
    clip_to(clip);
    if (output(s, kind, 2, pen16, brush, rop2)) {
        *refused = 0;
        return !look || outline_right(s, x, y, *pen);
    }
    if (++*refused == ENGINE_MAX)
        dbgout("gdi: %s at %d bpp: not by the chip\n", kind == DRV_RECTANGLE ? "rectangles" : "ellipses", screen.bpp);
    return 0;
}

/* Is the driver to be asked to combine a surface's pixels with others of the
 * same one (a ROP3 code without a brush)? At 32 bits a pixel an operation that
 * makes ones of two zeros would set the byte that GDI32 keeps 0. */
int drv_can_copy(u32 code)
{
    return drv_on && !screen_away && (code == 0xCC || (src_rops[code & 15] && (code & 15) == code >> 4 &&
           (screen.bpp != 32 || !(code & 1)) && handed[FROM_ITSELF][code & 15].engine < ENGINE_MAX));
}

/* A copy on one surface, in the driver's order if the two parts overlap; 0:
 * draw it yourself (never for SRCCOPY) */
int drv_copy(struct surf *s, int dx, int dy, int sx, int sy, int w, int h, u32 code)
{
    u32 dev = drv_dev16(s), before = engine_draws ? *engine_draws : 0;
    if (code == 0xCC) {
        bitblt(dev, dx, dy, dev, sx, sy, w, h, src_rops[0xC], 0);
        return 1;
    }
    struct handed *k = wide_enough(&handed[FROM_ITSELF][code & 15], w);
    if (!k)
        return 0;
    int ok = bitblt(dev, dx, dy, dev, sx, sy, w, h, src_rops[code & 15], 0);
    if (note_engine(k, w, ok, before) && code == 0x66)
        dbgout("gdi: SRCINVERT of the screen onto itself at %d bpp: not by the chip\n", screen.bpp);
    return ok;
}

/* --------------------------------------- bitmaps in video memory (drvbmp.c) */

#define RC_DEVBITS 0x8000

int drv_devbits(void)
{
    return !in_call && unmap_ls && map_sl && (*(const u16 *)(gdiinfo + 38) & RC_DEVBITS) &&
           (screen.bpp == 8 || screen.bpp == 16);
}

int drv_ddraw_ends(void)
{
    if (!destroy_driver)
        return 0;
    drv_sync();
    in_call++;
    int r = destroy_driver();
    in_call--;
    return r;
}

u32 drv_map(void *p, u32 len) { return map_ls(p, len); }
void drv_unmap(u32 p16) { unmap_ls(p16); }

static u32 realize_bitmap(int style, u32 in, u32 out)
{
    u16 a[9] = { hi(pdev), lo(pdev), (u16)style, hi(in), lo(in), hi(out), lo(out), 0, 0 };
    in_call++;
    u32 r = call16(fn_realize, a, 9, NULL);
    in_call--;
    return r;
}

u32 drv_bitmap(int w, int h, u32 out)
{
    static struct w16bitmap bm;
    static u32 bm16;
    if (!bm16)
        bm16 = map_ls(&bm, sizeof bm);
    int bypp = screen.bpp / 8;
    memset(&bm, 0, sizeof bm);
    bm.w = (u16)w;
    bm.h = (u16)h;
    bm.widthbytes = (u16)((w * bypp + 1) & ~1);
    bm.planes = 1;
    bm.bpp = (u8)screen.bpp;
    bm.widthplanes = (u32)bm.widthbytes * (u32)h;
    return realize_bitmap(5 /* OBJ_PBITMAP */, bm16, out);
}

void drv_unbitmap(u32 p16) { realize_bitmap(-5, p16, p16); }

u8 *drv_bits(const u8 *hdr)
{
    if (*(const u16 *)hdr != 0x5250 || hdr[9] != screen.bpp || *(const int *)(hdr + DE_DELTA) != screen.pitch ||
        *(const u16 *)(hdr + DE_BITSSEL) != *(const u16 *)(pdev_mem + DE_BITSSEL))
        return NULL;
    u8 *base = map_sl((u32)*(const u16 *)(hdr + DE_BITSSEL) << 16);
    return base ? base + *(const u32 *)(hdr + DE_BITSOFF) : NULL;
}

int drv_from(const struct surf *d, u32 src16, const RECT *to, int sx, int sy, u32 rop)
{
    u32 before = engine_draws ? *engine_draws : 0;
    bitblt(drv_dev16(d), to->left, to->top, src16, sx, sy, to->right - to->left, to->bottom - to->top, rop, 0);
    return !engine_draws || *engine_draws == before;
}

static int sel_valid(u16 sel)
{
    u32 limit;
    u8 ok;
    __asm__("lsll %2,%0; setz %1" : "=r"(limit), "=q"(ok) : "r"((u32)sel) : "cc");
    return ok;
}

static u32 try16(u32 fn, const u16 *a, int n);

/* Win98rw draws the pointer itself. The chip's own can be on after a mode
 * set, with whatever shape is in its memory: VERITE.DRV leaves a black
 * square in the corner. SetCursor with no shape takes it off (DDK). */
static void hide_cursor(void)
{
    u16 a[2] = { 0, 0 };
    if (fn_setcursor)
        try16(fn_setcursor, a, 2);
}

/* Enable and ReEnable both describe the new primary in the PDEVICE.
 * Validate the entire new format before publishing any part of it.
 * A depth of zero accepts the driver's initial mode. */
/* The CPU's address of the screen, from the PDEVICE; NULL if there is none.
 * A base of 0 is a flat selector with the linear address in the offset
 * (3dfx), or no selector at all. */
static u8 *primary_bits(u32 bytes)
{
    u16 sel = *(const u16 *)(pdev_mem + DE_BITSSEL);
    u32 off = *(const u32 *)(pdev_mem + DE_BITSOFF);
    u32 base = (u32)map_sl((u32)sel << 16);
    if (!sel_valid(sel) || !(base + off) || base + off < base || base + off > 0xFFFFFFFFu - bytes)
        return NULL;
    return (u8 *)(base + off);
}

/* DirectDraw's start moves the window through which the CPU sees the tiled
 * screen of the 3dfx cards. The driver writes the new address into its
 * PDEVICE, where the DIB engine reads it at each call. */
static void follow_primary(void)
{
    u8 *bits = drv_on ? primary_bits((u32)(screen.pitch * screen.h)) : NULL;
    if (!bits || bits == screen.bits)
        return;
    dbgout("gdi: the driver moved the frame buffer from %x to %x\n", (u32)screen.bits, (u32)bits);
    screen.bits = bits;
    disp_moved();
}

static int read_primary(int w0, int h0, int depth, int resume)
{
    if (*(const u16 *)pdev_mem != 0x5250)
        return 0;
    int w = *(const u16 *)(pdev_mem + 2), h = *(const u16 *)(pdev_mem + 4);
    /* MGAPDX64.DRV's surface is all of the video memory, 8737 rows; the
     * mode is what the GDIINFO says (dpHorzRes, dpVertRes) */
    int sw = *(const u16 *)(gdiinfo + 8), sh = *(const u16 *)(gdiinfo + 10);
    if (sw && sw < w)
        w = sw;
    if (sh && sh < h)
        h = sh;
    int bpp = pdev_mem[9], pitch = *(const int *)(pdev_mem + DE_DELTA);
    if (!pitch)
        pitch = *(const u16 *)(pdev_mem + 6);
    if ((bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32) || !w || !h || pitch < w * (bpp / 8) ||
        pitch > 0x7FFFFFFF / h)
        return 0;
    if (depth && (bpp != depth || w != w0 || h != h0))
        return 0;
    u16 flags = *(const u16 *)(pdev_mem + DE_FLAGS);
    int rgb565 = (flags & DE_565) != 0;
    if (resume && (pitch != screen.pitch || (bpp == 16 && rgb565 != (screen.gmask == 0x07E0))))
        return 0;
    u8 *bits = primary_bits((u32)(pitch * h));
    if (!bits)
        return 0;
    screen.w = w;
    screen.h = h;
    screen.pitch = pitch;
    screen.bits = bits;
    screen.bpp = bpp;
    if (bpp >= 24) {
        screen.rmask = 0xFF0000;
        screen.gmask = 0x00FF00;
        screen.bmask = 0x0000FF;
    } else {
        screen.rmask = bpp == 8 ? 0 : rgb565 ? 0xF800 : 0x7C00;
        screen.gmask = bpp == 8 ? 0 : rgb565 ? 0x07E0 : 0x03E0;
        screen.bmask = bpp == 8 ? 0 : 0x001F;
    }
    screen.pal_is_screen = bpp == 8;
    screen.npal = bpp == 8 ? 256 : 0;
    begin_acc = *(const u32 *)(pdev_mem + DE_BEGIN);
    line_refused = upright_refused = pen_bpp = shape_refused[0] = shape_refused[1] = 0;
    memset(handed, 0, sizeof handed);     /* the chip may do other things in this mode */
    dbgout("gdi: driver primary %dx%dx%d, deFlags %x\n", w, h, bpp, flags);
    drv_banked = (flags & DE_BANKEDVRAM) != 0;
    hide_cursor();
    return 1;
}

/* ReEnable refreshes the existing GDIINFO and PDEVICE (KB Q141486).
 * A return from DirectDraw requires the exact previous format. */
int drv_reenable(int bpp)
{
    return drv_reenable_mode(screen.w, screen.h, bpp, bpp == screen.bpp);
}

/* ReEnable at w x h x bpp, which VDD_GET_DISPLAY_CONFIG must already
 * report. resume: the pitch and colour layout must stay as they are. */
int drv_reenable_mode(int w, int h, int bpp, int resume)
{
    u16 a[4] = { hi(pdev), lo(pdev), hi(driver_info), lo(driver_info) };
    drv_dev_reset();
    disp_reg_mode(1);
    int set = fn_reenable && (u16)call16(fn_reenable, a, 4, NULL);
    disp_reg_mode(0);
    return set && read_primary(w, h, bpp, resume);
}

/* The driver's ValidateMode (exported by name, ordinal 700 by
 * convention) with a DISPVALMODE of four Win16 UINTs: size, depth,
 * width, height. VALMODE_YES 0, WRONGDRV 1, NOMEM 2, NODAC 3, UNKNOWN 4;
 * -1 when the driver has no such export. Windows calls it whether or
 * not the driver is the current one, so the call needs no PDEVICE. */
int drv_validate(int w, int h, int bpp)
{
    static u16 vm[4];
    static u32 vm16;
    if (!fn_validate)
        return -1;
    if (!vm16)
        vm16 = map_ls(vm, sizeof vm);
    if (!vm16)
        return -1;
    vm[0] = sizeof vm;
    vm[1] = (u16)bpp;
    vm[2] = (u16)w;
    vm[3] = (u16)h;
    u16 a[2] = { hi(vm16), lo(vm16) };
    drv_sync();
    in_call++;
    u16 r = (u16)call16(fn_validate, a, 2, NULL);
    in_call--;
    return r;
}

int drv_can_resume(void) { return fn_reenable != 0; }

/* DDIGammaRamp(PDEVICE, set, ramp). The function can be present at
 * both depths. Check dpCaps1 in the current GDIINFO for each call. */
EXPORT BOOL WINAPI W98RW_DispGamma(BOOL set, void *ramp)
{
    if (!drv_on || screen_away || (dd_owned && !dd_follow) ||
        !fn_gamma || !unmap_ls || !(gdiinfo[94] & 0x20)) /* C1_GAMMA_RAMP */
        return FALSE;
    if (!ramp)
        return !set;
    u16 buf[3][256];
    if (set)
        memcpy(buf, ramp, sizeof buf);
    else
        memset(buf, 0, sizeof buf);
    u32 p = map_ls(buf, sizeof buf);
    if (!p)
        return FALSE;
    u16 a[5] = { hi(pdev), lo(pdev), (u16)set, hi(p), lo(p) };
    drv_sync();
    in_call++;
    u16 ok = (u16)call16(fn_gamma, a, 5, NULL);
    in_call--;
    unmap_ls(p);
    if (ok && !set)
        memcpy(ramp, buf, sizeof buf);
    return ok != 0;
}

/* SetPalette(start, count, lpColors): the colours into the hardware,
 * as Windows 98's GDI gives them to the display driver. A chip whose
 * DAC is not reached through the VGA ports in its own modes (the Mach64
 * family) needs this. 0: no driver, or it has no SetPalette. */
int drv_set_palette(int first, int n, const RGBQUAD *pal)
{
    if (!drv_on || screen_away || !fn_setpal || !unmap_ls || n <= 0)
        return 0;
    /* red, green, blue, flags: GDI's order for SetPalette. A driver
     * that keeps them through DIB_SetPaletteExt gets them blue first in
     * its colour table from DIBENG (docs/cleanroom/win16-display.md) */
    u8 buf[256 * 4];
    for (int i = 0; i < n; i++) {
        buf[i * 4] = pal[i].rgbRed;
        buf[i * 4 + 1] = pal[i].rgbGreen;
        buf[i * 4 + 2] = pal[i].rgbBlue;
        buf[i * 4 + 3] = 0;
    }
    u32 p = map_ls(buf, (u32)n * 4);
    if (!p)
        return 0;
    u16 a[4] = { (u16)first, (u16)n, hi(p), lo(p) };
    drv_sync();
    in_call++;
    call16(fn_setpal, a, 4, NULL);
    in_call--;
    unmap_ls(p);
    return 1;
}

/* ------------------------------------------- which driver to start */

char drv_name[MAX_PATH];            /* the driver's file, "" when there is none */

/* HKEY_DYN_DATA\win98rw\Display (kernel/dispdrv.c): what the kernel
 * found in the display adapter's driver key and is ready for GDI */
static int installed(const char *value, char *out, DWORD n)
{
    HMODULE a = LoadLibraryA("ADVAPI32.DLL");
    LONG (WINAPI *open)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY) = a ? (void *)GetProcAddress(a, "RegOpenKeyExA") : NULL;
    LONG (WINAPI *query)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD) = a ? (void *)GetProcAddress(a, "RegQueryValueExA") : NULL;
    LONG (WINAPI *close)(HKEY) = a ? (void *)GetProcAddress(a, "RegCloseKey") : NULL;
    HKEY k;
    if (!open || !query || !close || open(HKEY_DYN_DATA, DISPDRV_KEY, 0, KEY_READ, &k))
        return 0;
    DWORD type = 0, cb = n - 1;
    LONG r = query(k, value, NULL, &type, (BYTE *)out, &cb);
    close(k);
    if (r || type != REG_SZ)
        return 0;
    out[cb < n ? cb : n - 1] = 0;
    return out[0] != 0;
}

static int join(char *out, unsigned n, const char *dir, const char *file)
{
    unsigned i = 0;
    for (; *dir && i + 1 < n; dir++)
        out[i++] = *dir;
    if (i && out[i - 1] != '\\' && i + 1 < n)
        out[i++] = '\\';
    for (; *file && i + 1 < n; file++)
        out[i++] = *file;
    out[i] = 0;
    return !*file;
}

/* The kernel's directory, which is not always GetWindowsDirectory's: both
 * sides must mean the same marker, and the same SYSTEM. */
static int sts_path(char *out)
{
    char dir[MAX_PATH];
    return installed(DISPDRV_DIR, dir, sizeof dir) && join(out, MAX_PATH, dir, DISPDRV_STS);
}

/* The installed driver starts: DISPDRV.STS is on the disk until it has
 * shown that it works. The file still there from an earlier desktop of
 * this session: that one did not get so far. */
static int start_begin(void)
{
    char path[MAX_PATH], mark[256];
    DWORD n = 0, len;
    if (!sts_path(path) || !installed(DISPDRV_MARK, mark, sizeof mark))
        return 0;
    if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
        dbgout("gdi: the last start with %s did not finish: VBE instead\n", drv_name);
        return 0;
    }
    HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        dbgout("gdi: cannot write %s: %s not started\n", path, drv_name);
        return 0;
    }
    for (len = 0; mark[len]; len++)
        ;
    int ok = WriteFile(f, mark, len, &n, NULL) && n == len && FlushFileBuffers(f);
    ok = CloseHandle(f) && ok;
    if (!ok) {
        dbgout("gdi: cannot write %s: %s not started\n", path, drv_name);
        DeleteFileA(path);
    }
    start_open = ok;
    return ok;
}

/* It works (it still runs START_MS after Enable, or the desktop ended), or it
 * refused and VBE has taken over: nothing to remember. */
static void start_ended(void)
{
    char path[MAX_PATH];
    start_open = 0;
    if (sts_path(path))
        DeleteFileA(path);
}

/* USER32's message loops call this, at least once a second while idle */
EXPORT void WINAPI W98RW_GdiPoll(void)
{
    if (start_open && drv_on && !in_call && GetTickCount() - start_tick > START_MS)
        start_ended();
}

int drv_by_hand(void)
{
    char v[MAX_PATH];
    return GetEnvironmentVariableA("W98RW_DISPLAY", v, sizeof v) && lstrcmpiA(v, "AUTO") && lstrcmpiA(v, "OFF");
}

/* The driver of W98RW_DISPLAY, or the installed one: 1 and drv_name */
static int choose(void)
{
    char dir[MAX_PATH], sys[MAX_PATH], file[64];
    DWORD n = GetEnvironmentVariableA("W98RW_DISPLAY", drv_name, sizeof drv_name);
    if (n && n < sizeof drv_name && lstrcmpiA(drv_name, "AUTO")) {
        if (lstrcmpiA(drv_name, "OFF"))
            return 1;
    } else if (installed(DISPDRV_DRIVER, file, sizeof file) && installed(DISPDRV_DIR, dir, sizeof dir - 7) &&
               join(sys, sizeof sys, dir, "SYSTEM") && join(drv_name, sizeof drv_name, sys, file) && start_begin()) {
        return 1;
    }
    drv_name[0] = 0;
    return 0;
}

static int enable(const char *name);

/* Enable's calls: a driver that crashes in them is given up for VBE */
static int crashed;
static u32 (WINAPI *try_call)(u32, const u16 *, int, int *);
static u32 try16(u32 fn, const u16 *a, int n)
{
    int fault = 0;
    u32 r = try_call ? try_call(fn, a, n, &fault) : call16(fn, a, n, NULL);
    crashed |= fault;
    return r;
}

int drv_init(void)
{
    if (!choose())
        return 0;
    disp_reg_mode(1);
    int on = enable(drv_name);
    disp_reg_mode(0);
    if (on) {
        start_tick = GetTickCount();
        return 1;
    }
    if (start_open) {
        dbgout("gdi: the installed display driver %s %s: VBE instead\n", drv_name,
               crashed ? "crashed" : "did not start");
        if (crashed)
            start_open = 0;             /* DISPDRV.STS stays: not tried again */
        else
            start_ended();
    }
    drv_name[0] = 0;
    return 0;
}

static int has_dir(const char *p)
{
    for (; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            return 1;
    return 0;
}

static int enable(const char *name)
{
    char tr[8];
    HMODULE h = LoadLibraryA("W16HOST.DLL");
    if (!h)
        return 0;
    int (WINAPI *init)(int) = (void *)GetProcAddress(h, "W16_Init");
    u16 (WINAPI *load)(const char *) = (void *)GetProcAddress(h, "W16_LoadModule");
    u32 (WINAPI *proc)(u16, const char *) = (void *)GetProcAddress(h, "W16_GetProcAddress");
    call16 = (void *)GetProcAddress(h, "W16_CallProc");
    call_args = (void *)GetProcAddress(h, "W16_CallArgs");
    try_call = (void *)GetProcAddress(h, "W16_TryCallProc");
    map_ls = (void *)GetProcAddress(h, "W16_MapLS");
    unmap_ls = (void *)GetProcAddress(h, "W16_UnMapLS");
    map_sl = (void *)GetProcAddress(h, "W16_MapSL");
    screen_switch = (void *)GetProcAddress(h, "W16_ScreenSwitch");
    destroy_driver = (void *)GetProcAddress(h, "W16_DDDestroyDriver");
    volatile u32 *(WINAPI *draws)(void) = (void *)GetProcAddress(h, "W16_EngineDraws");
    engine_draws = draws ? draws() : NULL;
    if (!init || !load || !proc || !call16 || !call_args || !map_ls || !map_sl ||
        init(GetEnvironmentVariableA("W98RW_W16TRACE", tr, sizeof tr) == 1 && tr[0] == '1'))
        return 0;
    u16 m = load(name);
    char dir[MAX_PATH], path[MAX_PATH];
    if (!m && !has_dir(name) && GetSystemDirectoryA(dir, sizeof dir) && join(path, sizeof path, dir, name))
        m = load(path);                 /* W98RW_DISPLAY with a bare name: WINDOWS\SYSTEM too */
    if (!m) {
        dbgout("gdi: display driver %s not loaded\n", name);
        return 0;
    }
    u32 fn_enable = proc(m, (const char *)5);
    fn_reenable = proc(m, (const char *)31);
    fn_gamma = proc(m, (const char *)32);
    fn_setpal = proc(m, (const char *)22);
    fn_validate = proc(m, "ValidateMode");
    fn_setcursor = proc(m, (const char *)102);
    fn_bitblt = proc(m, (const char *)1);
    fn_disable = proc(m, (const char *)4);
    fn_realize = proc(m, (const char *)10);
    fn_output = proc(m, (const char *)8);
    fn_control = proc(m, (const char *)3);
    if (!fn_enable || !fn_bitblt || !fn_realize)
        return 0;
    /* Windows passes NULL for the device type, output file and mode
     * on both calls for the primary display. A device name here can
     * make a minidriver reject the first InquireInfo. */
    static short dm[16] = { 13 };   /* DRAWMODE: R2_COPYPEN */
    u32 pi = map_ls(gdiinfo, sizeof gdiinfo);
    driver_info = pi;
    dmode = map_ls(dm, sizeof dm);
    u16 a[9] = { hi(pi), lo(pi), 1 };
    if (!try16(fn_enable, a, 9))
        return 0;
    u32 size = *(const u16 *)(gdiinfo + 26);
    if (size < 0x30)                /* any WORD else: 18552 bytes for a TGUI9440 */
        return 0;
    /* ReEnable reuses this selector. Allow for a full 8 bpp bitmap
     * description. Some drivers need more than the palette alone. */
    if (fn_reenable && *(const u16 *)(gdiinfo + 12) != 8)
        size += sizeof(BITMAPINFOHEADER) + 256 * sizeof(RGBQUAD);
    pdev_mem = mem_alloc(size);
    if (!pdev_mem)
        return 0;
    pdev = map_ls(pdev_mem, size);
    if (!pdev)
        return 0;
    u16 b[9] = { hi(pdev), lo(pdev), 0 };
    int set = (u16)try16(fn_enable, b, 9);
    if (!set || !read_primary(0, 0, 0, 0)) {
        const u16 *d16 = (const u16 *)pdev_mem;
        dbgout("gdi: display driver %s: Enable failed (%u), PDEVICE %x %ux%u, %u bpp, row %u, bits %x:%x\n", name, set,
               d16[0], d16[1], d16[2], pdev_mem[9], d16[3], *(const u16 *)(pdev_mem + DE_BITSSEL), *(const u32 *)(pdev_mem + DE_BITSOFF));
        if (set && fn_disable) {        /* a mode GDI cannot draw in */
            u16 d[2] = { hi(pdev), lo(pdev) };
            try16(fn_disable, d, 2);
        }
        return 0;
    }
    drv_on = 1;
    /* One screen to screen copy (a pixel of the fresh, black screen onto
     * its neighbour) leaves the blitter's source pitch set. A driver that
     * colour-expands text from video memory does not set it, as the chip
     * ignores it then, but QEMU's Cirrus refuses any blit from video
     * memory with a source pitch of 0. */
    bitblt(pdev, 0, 0, pdev, 1, 0, 1, 1, 0x00CC0020, 0);
    dbgout("gdi: display driver %s, %dx%dx%d, frame buffer at %x\n", name, screen.w, screen.h,
           screen.bpp, (u32)screen.bits);
    return 1;
}

/* Control(lpDevice, wFunction, lpInput, lpOutput). For Win16 callers
 * the original pointers are already valid for the driver. In particular
 * a nested Escape must leave the outer Win32 transfer buffer alone. */
EXPORT int WINAPI W98RW_GdiEscape16(int code, u32 pi, u32 po)
{
    if (!drv_on || !fn_control)
        return 0;
    drv_sync();
    u16 a[7] = { hi(pdev), lo(pdev), (u16)code, hi(pi), lo(pi), hi(po), lo(po) };
    in_call++;
    int r = (short)call16(fn_control, a, 7, NULL);
    in_call--;
    return r;
}

/* Win32 buffers use a block the driver can reach, up to 4 KiB each way.
 * Escape, which has no output size, gets no output back. */
#define ESC_MAX 4096
static void esc_trace_more(int code, int n, const void *in, int no, const void *out);

/* W98RW_ESCTRACE=1: each escape a 32-bit caller sends the display
 * driver, with the first input and output DWORDs (docs/cleanroom/ati-base.md) */
static void esc_trace(int code, int n, const void *in, int no, const void *out, int r)
{
    static int on = -1;
    if (on < 0) {
        char t[4];
        on = GetEnvironmentVariableA("W98RW_ESCTRACE", t, sizeof t) == 1 && t[0] == '1';
    }
    if (!on)
        return;
    esc_trace_more(code, n, in, no, out);
    const u32 *a = in, *b = out;
    u32 iv[6] = { 0 }, ov[6] = { 0 };
    for (int i = 0; i < 6 && a && (i + 1) * 4 <= n; i++)
        iv[i] = a[i];
    for (int i = 0; i < 6 && b && (i + 1) * 4 <= no; i++)
        ov[i] = b[i];
    dbgout("gdi: escape %x in %d [%x %x %x %x %x %x] out %d -> %d [%x %x %x %x %x %x]\n", code, n, iv[0], iv[1],
           iv[2], iv[3], iv[4], iv[5], no, r, ov[0], ov[1], ov[2], ov[3], ov[4], ov[5]);
}

/* the buffers an ATI 7306h request points to (size, pointer pairs at
 * DWORDs 2-3 and 4-5), after the call, and the rest of a long reply */
static void esc_trace_more(int code, int n, const void *in, int no, const void *out)
{
    const u32 *a = in;
    for (int k = 2; code == 0x7306 && a && k + 1 < 6 && (k + 2) * 4 <= n; k += 2) {
        u32 len = a[k], p = a[k + 1];
        if (!p || !len || len > 64 || p < 0x10000u || IsBadReadPtr((void *)p, len))
            continue;
        const u32 *v = (const u32 *)p;
        for (u32 o = 0; o < len / 4; o += 8)
            dbgout("gdi: escape %x buffer %x +%x: %x %x %x %x %x %x %x %x\n", code, p, o * 4, v[o],
                   o + 1 < len / 4 ? v[o + 1] : 0, o + 2 < len / 4 ? v[o + 2] : 0, o + 3 < len / 4 ? v[o + 3] : 0,
                   o + 4 < len / 4 ? v[o + 4] : 0, o + 5 < len / 4 ? v[o + 5] : 0, o + 6 < len / 4 ? v[o + 6] : 0,
                   o + 7 < len / 4 ? v[o + 7] : 0);
    }
    const u32 *b = out;
    for (int o = 6; b && (o + 1) * 4 <= no && o < 64; o += 8)
        dbgout("gdi: escape %x out +%x: %x %x %x %x %x %x %x %x\n", code, o * 4, b[o], (o + 2) * 4 <= no ? b[o + 1] : 0,
               (o + 3) * 4 <= no ? b[o + 2] : 0, (o + 4) * 4 <= no ? b[o + 3] : 0, (o + 5) * 4 <= no ? b[o + 4] : 0,
               (o + 6) * 4 <= no ? b[o + 5] : 0, (o + 7) * 4 <= no ? b[o + 6] : 0, (o + 8) * 4 <= no ? b[o + 7] : 0);
}

int drv_escape(int code, int n, const void *in, int no, void *out)
{
    static u8 *buf;
    static u32 buf16;
    if (!fn_control || n < 0 || n > ESC_MAX || no < 0 || no > ESC_MAX)
        return 0;
    if (!buf) {
        buf = mem_alloc(2 * ESC_MAX);
        buf16 = map_ls(buf, 2 * ESC_MAX);
    }
    if (code == 3075 /* DCICOMMAND: DirectDraw */)
        drv_dev_ddraw();
    memset(buf, 0, 2 * ESC_MAX);
    if (in && n)
        memcpy(buf, in, (u32)n);
    if (out && no)
        memcpy(buf + ESC_MAX, out, (u32)no);
    u32 pi = in ? buf16 : 0, po = out ? buf16 + ESC_MAX : 0;
    int r = W98RW_GdiEscape16(code, pi, po);
    follow_primary();
    if (out && no)
        memcpy(out, buf + ESC_MAX, (u32)no);
    esc_trace(code, n, in, no, out, r);
    return r;
}

void drv_exit(void)
{
    if (!drv_on)
        return;
    drv_sync();
    drv_dev_reset();
    if (fn_disable) {
        u16 a[2] = { hi(pdev), lo(pdev) };
        call16(fn_disable, a, 2, NULL);
    }
    drv_on = 0;
    if (start_open && !in_call)
        start_ended();
}
