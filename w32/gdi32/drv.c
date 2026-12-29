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
static u32 busy;                    /* the accelerator may still be drawing: on this object of the driver's last */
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
#define DE_VRAM 0x8000
#define DE_BANKEDVRAM 0x4000     /* VFlatD makes the banked frame buffer look linear */
#define DE_BEGIN 36

/* the physical brush of the DIB engine, solid, one per palette index */
#define BRUSH_BYTES 334
#define BRUSH_FG 4
#define BRUSH_MONO 14                   /* 8 rows of 4 bytes, the pattern in the first */
#define BRUSH_BITS 78
#define PATTERNMONO 4                   /* in the first byte: the brush is a one-bit pattern */
struct mode16 { short rop2, bkmode; u32 bk, text; short rest[10]; } __attribute__((packed));      /* DRAWMODE */
static u32 brush16[256];
#define WIDES 8
static struct wide {                /* the last ones of a single colour above 8 bits a pixel */
    u8 *mem;
    u32 brush16, v;
    int bpp;                        /* 0: no colour yet */
} wides[WIDES];
/* 8 x 8 patterns that were drawn, each at its number (brush_look) mod 8; the last one is for those without */
#define TILES 8
static struct tile {
    u32 look, brush16;
    u8 *mem;
    u32 mode;                       /* the DRAWMODE for it: mono_mode with ink, or dmode */
    u32 ink[2];                     /* the pixel values for its bits 0 and 1 there */
} tiles[TILES + 1];
static int tile_form;               /* are all alike but for the pixels? 0: not known yet, 1: as form, -1: no */
static u8 form[BRUSH_BYTES + 64];
/* A pattern of two values as a one-bit one: 8 bytes for the chip in place
 * of 64 or 128. The driver takes the two values from the DRAWMODE. */
static int tile_mono;               /* 0: not known yet, 1: as mono_form, 2: and the chip has drawn one right, -1: no */
static u8 mono_form[BRUSH_BYTES + 64];
static u32 mono_mode;               /* that DRAWMODE */
static struct mode16 *mono_dm;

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
#define FAR16(p) hi(p), lo(p)       /* a far pointer among a call's WORDs */

/* A call of the driver, during which GDI32 makes no other (drv_sync) */
static u32 drv16(u32 fn, const u16 *a, int n)
{
    in_call++;
    u32 r = call16(fn, a, n, NULL);
    in_call--;
    return r;
}

static u32 engine_count(void) { return engine_draws ? *engine_draws : 0; }

/* For the calls that every figure makes: two WORD arguments as they lie on
 * the 16-bit stack, the later one first */
static inline u32 words(int later, int earlier) { return (u32)earlier << 16 | (u16)later; }

/* before the CPU touches the frame buffer */
void drv_sync(void)
{
    accel_sync();                   /* our own chip driver's blitter (accel.c) */
    u32 at = busy;
    if (!at || in_call || screen_away)
        return;
    busy = 0;
    if (!begin_acc)
        return;
    /* wFlags, bottom, right, top, left, lpDevice */
    u32 a[4] = { 1u << 16, words((u16)screen.h, (u16)screen.w), 0, at };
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

/* a selector's limit; 0: not a valid one */
static u32 sel_limit(u16 sel)
{
    u32 limit;
    u8 ok;
    __asm__("lsll %2,%0; setz %1" : "=r"(limit), "=q"(ok) : "r"((u32)sel) : "cc");
    return ok ? limit : 0;
}

u32 drv_dev16(const struct surf *s) { return s->is_screen ? pdev : s->chip; }

HOT int bitblt(u32 to, int dx, int dy, u32 src, int sx, int sy, int w, int h, u32 rop, u32 brush, u32 mode)
{
    u32 a[8] = { mode, brush, rop, words(h, w), words(sy, sx), src, words(dy, dx), to };
    in_call++;
    u16 r = (u16)call_args(fn_bitblt, a, 8, 0);
    in_call--;
    busy = to;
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
    if (ok && engine_count() == before)
        h->engine = 0;
    else if (w <= NARROW_MAX)
        h->narrow = (u8)w;
    else
        return ++h->engine == ENGINE_MAX;
    return 0;
}

/* The last fill of the screen that the chip did, for one like it elsewhere
 * (drv_again). Whoever writes into a brush or changes the mode forgets it. */
static struct {
    struct handed *h;               /* NULL: none */
    u32 brush, mode, rop;
    const struct tile *mono;        /* whose ink its mode has */
} again;
u32 drv_fills;                      /* counts what goes in there */

HOT int brush_blt(const struct surf *s, const RECT *r, u32 code, int tile, u32 brush, u32 mode, struct handed *h)
{
    u32 before = engine_count();
    int w = r->right - r->left;
    int ok = bitblt(drv_dev16(s), r->left, r->top, 0, 0, 0, w, r->bottom - r->top, rops[rop_no(code)], brush, mode);
    again.h = ok && s->is_screen && engine_count() == before ? h : NULL;
    drv_fills++;
    again.brush = brush;
    again.mode = mode;
    again.rop = rops[rop_no(code)];
    again.mono = NULL;
    if (note_engine(h, w, ok, before) && (code == 0xF0 || code == 0x55))
        dbgout("gdi: rop %x with %s brush at %d bpp: not by the chip\n", code, tile ? "a pattern" : "a plain", screen.bpp);
    return ok;
}

/* the two values of a one-bit pattern where the driver looks for them */
static void ink_to(struct mode16 *dm, const struct tile *t)
{
    dm->text = t->ink[0];
    dm->bk = t->ink[1];
}

/* The last fill once more, in r, if it is still number n of drv_fills. 0: not, or the chip does not do
 * this one: the long way */
int drv_again(const RECT *r, u32 n)
{
    struct handed *h = again.h;
    const int w = r->right - r->left;
    if (!h || n != drv_fills || screen_away || !drv_on || !wide_enough(h, w))
        return 0;
    if (again.mono)
        ink_to(mono_dm, again.mono);
    u32 before = engine_count();
    int ok = bitblt(pdev, r->left, r->top, 0, 0, 0, w, r->bottom - r->top, again.rop, again.brush, again.mode);
    if (!ok || engine_count() != before) {
        again.h = NULL;
        note_engine(h, w, ok, before);
    }
    return ok;
}

/* RealizeObject: the driver's object at out for GDI's at in; its size, 0: refused */
static u32 realize_object(int style, u32 in, u32 out)
{
    u16 a[9] = { FAR16(pdev), (u16)style, FAR16(in), FAR16(out), 0, 0 };
    return drv16(fn_realize, a, 9);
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
    return (u16)realize_object(2 /* OBJ_BRUSH */, lb16, out);
}

/* the driver's brush from 8 rows of 8 pixels, one after the other, or of
 * one bit each (bpp 1), a WORD a row */
static int realize_bits(const u8 *px, int bpp, u32 out)
{
    static struct bitmap8 {
        struct w16bitmap b;
        u8 px[8 * 8 * 4];
    } bm;
    static u32 bm16;
    if (!bm16)
        bm16 = map_ls(&bm, sizeof bm);
    const unsigned bytes = bpp == 1 ? 2 : (unsigned)bpp;     /* a row */
    bm.b.w = bm.b.h = 8;
    bm.b.widthbytes = (u16)bytes;
    bm.b.planes = 1;
    bm.b.bpp = (u8)bpp;
    bm.b.bits = bm16 + (u32)__builtin_offsetof(struct bitmap8, px);
    bm.b.widthplanes = 8 * bytes;
    memcpy(bm.px, px, 8 * bytes);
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

static int solid_own;               /* the driver's solid brushes are not the engine's */
static void put_solid(u8 *b, u32 v)
{
    const unsigned bypp = (unsigned)screen.bpp / 8;
    memcpy(b + BRUSH_FG, &v, 4);
    for (u8 *p = b + BRUSH_BITS, *e = p + 64 * bypp; p < e; p += bypp)
        memcpy(p, &v, bypp);
}

/* A solid brush of the pixel value v at out (memory b, BRUSH_BYTES + 64).
 * The DIB engine's brush gets the value itself, so no colour is converted.
 * Some drivers return a brush of their own size, or keep notes for the chip
 * behind the engine's bytes (ATI2DRAA.DRV): brushes of two colours then
 * differ in other bytes too, and the colour cannot be changed afterwards.
 * Those get the colour, and when it did not come out as the value, a pattern of it. */
static int realize_solid(u8 *b, u32 out, u32 v)
{
    static int own_bpp;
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
        solid_own = n != BRUSH_BYTES;
        for (int i = 0; i < (int)sizeof white; i++)
            if (white[i] != b[i] && (i < BRUSH_FG || i >= BRUSH_FG + 4) && (i < BRUSH_BITS || i >= BRUSH_BITS + 64 * bypp))
                solid_own = 1;
        own_bpp = screen.bpp;
        if (solid_own)
            dbgout("gdi: the display driver has its own brush format (%x)\n", n);
    }
    if (solid_own) {
        u32 c = physical_colour(v);
        u8 px[64 * 4];
        memcpy(lb + 2, &c, 4);
        if (realize(lb, out) == BRUSH_BYTES && !memcmp(b + BRUSH_FG, &v, (unsigned)bypp) &&
            !memcmp(b + BRUSH_BITS, &v, (unsigned)bypp))
            return 1;
        for (int i = 0; i < 64; i++)
            memcpy(px + i * bypp, &v, (unsigned)bypp);
        return realize_bits(px, screen.bpp, out);
    }
    if (!realize(lb, out))
        return 0;
    put_solid(b, v);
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
    struct wide *w = &wides[(v ^ v >> 5 ^ v >> 13) % WIDES];
    if (w->bpp && w->v == v)
        return w->brush16;
    if (!w->mem) {
        w->mem = mem_alloc(BRUSH_BYTES + 64);
        w->brush16 = map_ls(w->mem, BRUSH_BYTES + 64);
    }
    again.h = NULL;
    if (w->bpp && !solid_own) {     /* the driver has made it in this mode, only the colour is another */
        put_solid(w->mem, w->v = v);
        return w->brush16;
    }
    w->bpp = 0;
    if (!realize_solid(w->mem, w->brush16, v))
        return 0;
    w->v = v;
    w->bpp = screen.bpp;
    return w->brush16;
}

/* A rectangle of the surface under one pixel value; 0: draw it yourself */
int drv_fill(struct surf *s, const RECT *r, u32 v, u32 code)
{
    struct handed *h = handed_for(r, code, drv_plain(v));
    u32 b = !h ? 0 : screen.bpp == 8 ? brush16[v & 0xFF] ? brush16[v & 0xFF] : brush_for(v) : wide_for(v);
    return b && brush_blt(s, r, code, 0, b, dmode, h);
}

int drv_tile_known(u32 look) { return look && tiles[look % TILES].look == look; }

/* RealizeObject takes longer than a small rectangle. So GDI32 looks once in a
 * mode what the driver makes of three patterns, with 64, two and one values:
 * where only the pixels differ, it puts others there itself. */
static int learn_tiles(struct tile *t)
{
    const int bytes = 64 * (screen.bpp / 8);
    u8 px[64 * 4];
    for (int k = 0; k < 3; k++) {
        for (int i = 0; i < bytes; i++)
            px[i] = (u8)(k == 0 ? i * 37 + 1 : k == 1 && (i / (screen.bpp / 8) & 1) ? 0 : 0x55);
        memset(t->mem, 0, sizeof form);
        if (!realize_bits(px, screen.bpp, t->brush16) || memcmp(t->mem + BRUSH_BITS, px, (unsigned)bytes))
            return 0;
        memset(t->mem + BRUSH_BITS, 0, (unsigned)bytes);
        if (!k)
            memcpy(form, t->mem, sizeof form);
        else if (memcmp(form, t->mem, sizeof form))
            return 0;
    }
    return 1;
}

/* The same for patterns of one bit, two of them: the pixels, which are of the
 * engine's own colours, and the one-bit rows may differ. */
static int learn_mono(struct tile *t)
{
    const unsigned bytes = 64 * ((unsigned)screen.bpp / 8);
    if (!mono_dm) {
        mono_dm = mem_alloc(sizeof *mono_dm);
        mono_mode = map_ls(mono_dm, sizeof *mono_dm);
        mono_dm->rop2 = R2_COPYPEN;
        mono_dm->bkmode = OPAQUE;
    }
    for (int k = 0; k < 2; k++) {
        u16 rows[8];
        for (int i = 0; i < 8; i++)
            rows[i] = (u8)(k ? 1 << i : 0x35 + i * 0x4B);
        memset(t->mem, 0, sizeof mono_form);
        if (!realize_bits((u8 *)rows, 1, t->brush16) || !(t->mem[0] & PATTERNMONO))
            return 0;
        for (int i = 0; i < 8; i++) {
            u8 *m = t->mem + BRUSH_MONO + 4 * i;
            if (*m != (u8)rows[i])
                return 0;
            *m = 0;
        }
        memset(t->mem + BRUSH_BITS, 0, bytes);
        if (!k)
            memcpy(mono_form, t->mem, sizeof mono_form);
        else if (memcmp(mono_form, t->mem, sizeof mono_form))
            return 0;
    }
    return 1;
}

/* V2000.DRV takes a brush where the last one was for the same, whatever its
 * pixels are now: a new pattern goes to memory of its own. */
static u32 last_tile;
static void another_place(struct tile *t)
{
    static struct tile spare;
    if (t->mem && t->brush16 == last_tile) {
        struct tile was = *t;
        *t = spare;
        spare = was;
    }
    if (!t->mem) {
        t->mem = mem_alloc(sizeof form);
        t->brush16 = map_ls(t->mem, sizeof form);
    }
}

/* Has the pattern two values? Its bits, 1 for ink[1] */
#define TWO_VALUES(read, bypp) do { \
        for (int y = 0; y < 8; y++) { \
            unsigned bits = 0; \
            for (int x = 0; x < 8; x++, px += bypp) { \
                const u32 v = read; \
                bits <<= 1; \
                if (v == a) \
                    continue; \
                if (v != b) { \
                    if (b != a) \
                        return 0; \
                    b = v; \
                } \
                bits |= 1; \
            } \
            rows[y] = (u8)bits; \
        } \
    } while (0)
static int two_values(const u8 *px, u8 rows[8], u32 ink[2])
{
    u32 a, b;
    if (screen.bpp == 8) {
        a = b = *px;
        TWO_VALUES(*px, 1);
    } else if (screen.bpp == 16) {
        a = b = *(const u16 *)px;
        TWO_VALUES(*(const u16 *)px, 2);
    } else {
        return 0;                       /* no chip was seen that has patterns of these */
    }
    ink[0] = a;
    ink[1] = b;
    return a != b;
}

/* The physical brush of the pattern with this number, or NULL: px has its
 * pixels, (y & 7) * 8 + (x & 7) at the place (x, y) of the screen, NULL when the driver
 * has made it before. It makes it from a bitmap, as from GDI. may: a one-bit
 * pattern may be the first (drv_tile looks what the chip makes of it). */
static struct tile *tile_for(u32 look, const u8 *px, int may)
{
    struct tile *t = &tiles[look ? look % TILES : TILES];
    if (drv_tile_known(look)) {
        last_tile = t->brush16;
        return t;
    }
    t->look = 0;
    again.h = NULL;
    if (!px)
        return NULL;
    another_place(t);
    if (!tile_form) {
        tile_form = learn_tiles(t) ? 1 : -1;
        if (tile_form < 0)
            dbgout("gdi: the display driver makes each pattern itself\n");
        else
            tile_mono = learn_mono(t) ? 1 : -1;
        last_tile = t->brush16;
        another_place(t);
    }
    t->mode = dmode;
    if (tile_form > 0) {
        u8 rows[8] = { 0 };
        int mono = tile_mono > 0 && two_values(px, rows, t->ink);
        if (mono && tile_mono == 1 && !may)
            mono = 0, look = 0;     /* the next time perhaps */
        memcpy(t->mem, mono ? mono_form : form, sizeof form);
        memcpy(t->mem + BRUSH_BITS, px, 64u * (unsigned)(screen.bpp / 8));      /* also for the engine */
        if (mono) {
            t->mode = mono_mode;
            for (int i = 0; i < 8; i++)
                t->mem[BRUSH_MONO + 4 * i] = rows[i];
        }
    } else if (!realize_bits(px, screen.bpp, t->brush16)) {
        return NULL;
    }
    t->look = look;
    last_tile = t->brush16;
    return t;
}

/* The first one-bit pattern of a mode is read back, up to 8 x 8 pixels of it:
 * a chip that gets it wrong gets no others. old: what was there */
static void corner(const RECT *r, u32 *px)
{
    drv_sync();
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            *px++ = r->left + x < r->right && r->top + y < r->bottom ? px_get(&screen, r->left + x, r->top + y) : 0;
}

static int mono_right(const RECT *r, const struct tile *t, const u32 *old, u32 code)
{
    const unsigned bypp = (unsigned)screen.bpp / 8;
    u32 now[64], wrong = 0;
    corner(r, now);
    for (int y = 0; y < imin(8, r->bottom - r->top); y++)
        for (int x = 0; x < imin(8, r->right - r->left); x++) {
            u32 v = 0;
            memcpy(&v, t->mem + BRUSH_BITS + (unsigned)(((r->top + y) & 7) * 8 + ((r->left + x) & 7)) * bypp, bypp);
            wrong |= now[y * 8 + x] ^ v ^ (code == 0x5A ? old[y * 8 + x] : 0);
        }
    return !(wrong & bpp_mask(screen.bpp));
}

/* A rectangle of the screen under such a pattern; 0: draw it yourself. In
 * its own bitmaps S3MM.DRV has the pattern start at the screen's (0,0). */
int drv_tile(const RECT *r, u32 look, const u8 *px, u32 code)
{
    struct handed *h = handed_for(r, code, 1);
    const int may = code == 0xF0 || code == 0x5A;
    struct tile *t = h ? tile_for(look, px, may) : NULL;
    if (!t)
        return 0;
    if (t->mode == dmode)
        return brush_blt(&screen, r, code, 1, t->brush16, dmode, h);
    ink_to(mono_dm, t);
    if (tile_mono == 2) {
        int ok = brush_blt(&screen, r, code, 1, t->brush16, mono_mode, h);
        again.mono = t;
        return ok;
    }
    u32 old[64], before = engine_count();
    corner(r, old);
    int ok = brush_blt(&screen, r, code, 1, t->brush16, mono_mode, h);
    again.h = NULL;
    if (!ok || engine_count() != before)
        return ok;
    if (mono_right(r, t, old, code)) {
        tile_mono = 2;
        return 1;
    }
    dbgout("gdi: one-bit patterns at %d bpp: wrong by the chip\n", screen.bpp);
    if (code == 0x5A)                   /* twice is not at all */
        brush_blt(&screen, r, code, 1, t->brush16, mono_mode, h);
    again.h = NULL;
    t->look = 0;
    tile_mono = -1;
    return 0;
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

static int can_output(int refused) { return fn_output && screen.bpp != 32 && refused < ENGINE_MAX; }
int drv_can_line(void) { return drv_on && !screen_away && can_output(line_refused); }

/* after an Output: ok, and whether to ask for such figures (what) again */
static int drawn(int ok, int *refused, const char *what)
{
    *refused = ok ? 0 : *refused + 1;
    if (*refused == ENGINE_MAX)
        dbgout("gdi: %s at %d bpp: not by the chip\n", what, screen.bpp);
    return ok;
}

static int realize_pen(u32 colour)
{
    memset(la->pen, 0, sizeof la->pen);
    memcpy(la->lp + 6, &colour, 4);
    return (u16)realize_object(1 /* OBJ_PEN */, LA(lp), LA(pen)) == PEN_BYTES;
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
    u32 before = engine_count();
    u32 to = drv_dev16(s), a[7] = { LA(clip), LA(dm), brush, pen, LA(pt), words(n, style), to };
    in_call++;
    u16 r = (u16)call_args(fn_output, a, 7, 0);
    in_call--;
    busy = to;
    return r && r != 0xFFFF && engine_count() == before;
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
    return drawn(output(s, 18 /* OS_POLYLINE */, n, LA(pen), 0, rop2), &line_refused, "lines");
}

/* An upright line as such a polyline, on a card with banks, where it takes
 * the CPU through many of them. CIRRUSMM.DRV has the chip fill it, though it
 * refuses other lines and rectangles as narrow. */
static int upright_refused;

int drv_upright(struct surf *s, const RECT *r, u32 v, int rop2)
{
    if (!drv_banked || !can_output(upright_refused) || r->bottom - r->top < UPRIGHT_MIN)
        return 0;
    if (!pen_ready(v)) {
        upright_refused = ENGINE_MAX;
        return 0;
    }
    la->pt[0][0] = la->pt[1][0] = (short)r->left;
    la->pt[0][1] = (short)r->top;
    la->pt[1][1] = (short)r->bottom;
    clip_to(r);
    return drawn(output(s, 18 /* OS_POLYLINE */, 2, LA(pen), 0, rop2), &upright_refused, "upright lines");
}

/* Whole rectangles and ellipses, as DRV_RECTANGLE and DRV_ELLIPSE */
static int shape_refused[2];

int drv_can_shape(int kind)
{
    return drv_on && !screen_away && can_output(shape_refused[kind != DRV_RECTANGLE]);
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
        if ((u16)realize_object(1, np16, np16 + sizeof np->lp) != PEN_BYTES)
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

int drv_shape(struct surf *s, int kind, const RECT *clip, const RECT *box, const u32 *pen, const u32 *solid, u32 tile, const u8 *px, int rop2)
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
    const struct tile *t = px || tile ? tile_for(tile, px, 0) : NULL;
    if (t && t->mode != dmode) {
        ink_to((struct mode16 *)la->dm, t);
        la->dm[1] = OPAQUE;
    }
    u32 brush = px || tile ? t ? t->brush16 : 0 : !solid ? hollow_brush() : screen.bpp == 8 ? brush_for(*solid) : wide_for(*solid);
    u32 pen16 = pen ? LA(pen) : null_pen();
    if (!brush || !pen16)
        return 0;
    la->pt[0][0] = (short)box->left; la->pt[0][1] = (short)box->top;
    /* a rectangle ends before its second point, an ellipse on it */
    int on = kind == DRV_ELLIPSE;
    la->pt[1][0] = (short)(box->right - on); la->pt[1][1] = (short)(box->bottom - on);
    clip_to(clip);
    return drawn(output(s, kind, 2, pen16, brush, rop2), refused, on ? "ellipses" : "rectangles") &&
           (!look || outline_right(s, x, y, *pen));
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
    u32 dev = drv_dev16(s), before = engine_count();
    if (code == 0xCC) {
        bitblt(dev, dx, dy, dev, sx, sy, w, h, src_rops[0xC], 0, dmode);
        return 1;
    }
    struct handed *k = wide_enough(&handed[FROM_ITSELF][code & 15], w);
    if (!k)
        return 0;
    int ok = bitblt(dev, dx, dy, dev, sx, sy, w, h, src_rops[code & 15], 0, dmode);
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
    return realize_object(5 /* OBJ_PBITMAP */, bm16, out);
}

void drv_unbitmap(u32 p16) { realize_object(-5, p16, p16); }

/* Where the driver has put a bitmap of h rows of row bytes: the pixels, and
 * the pitch; NULL if the CPU cannot use them there. S3MM.DRV has them behind
 * the screen in rows as long as the screen's, ATI2DRAA.DRV through a selector
 * of its own in rows only as long as the chip needs. */
u8 *drv_bits(const u8 *hdr, int row, int h, int *pitch)
{
    u16 sel = *(const u16 *)(hdr + DE_BITSSEL);
    u32 off = *(const u32 *)(hdr + DE_BITSOFF);
    int p = *(const int *)(hdr + DE_DELTA), of_screen = sel == *(const u16 *)(pdev_mem + DE_BITSSEL);
    if (*(const u16 *)hdr != 0x5250 || hdr[9] != screen.bpp || (!of_screen && !(*(const u16 *)(hdr + DE_FLAGS) & DE_VRAM)) ||
        p < row || p > 0x10000)
        return NULL;
    u32 limit = sel_limit(sel), bytes = (u32)p * (u32)(h - 1) + (u32)row;
    if (!limit || off > limit || limit - off < bytes - 1)
        return NULL;
    u8 *base = map_sl((u32)sel << 16);
    *pitch = p;
    return base ? base + off : NULL;
}

int drv_from(const struct surf *d, u32 src16, const RECT *to, int sx, int sy, u32 rop)
{
    u32 before = engine_count();
    bitblt(drv_dev16(d), to->left, to->top, src16, sx, sy, to->right - to->left, to->bottom - to->top, rop, 0, dmode);
    return engine_count() == before;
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
    if (!sel_limit(sel) || !(base + off) || base + off < base || base + off > 0xFFFFFFFFu - bytes)
        return NULL;
    return (u8 *)(base + off);
}

/* DirectDraw's start moves the window through which the CPU sees the tiled
 * screen of the 3dfx cards. The driver writes the new address into its
 * PDEVICE, where the DIB engine reads it at each call. Asking for the
 * selector's base goes to the kernel, too slow for each escape (3dfx's
 * OpenGL): only for an address not seen yet, or with again. */
static void follow_primary(int again)
{
    static u32 seen_sel = ~0u, seen_off;
    u32 sel = *(const u16 *)(pdev_mem + DE_BITSSEL), off = *(const u32 *)(pdev_mem + DE_BITSOFF);
    if (!again && sel == seen_sel && off == seen_off)
        return;
    seen_sel = sel;
    seen_off = off;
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
    if (!screen_depth(bpp) || !w || !h || pitch < w * (bpp / 8) ||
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
    SET_MASKS(&screen, bpp == 16 && !rgb565 ? 15 : bpp);
    screen.pal_is_screen = bpp == 8;
    screen.npal = bpp == 8 ? 256 : 0;
    begin_acc = *(const u32 *)(pdev_mem + DE_BEGIN);
    line_refused = upright_refused = pen_bpp = shape_refused[0] = shape_refused[1] = 0;
    for (int i = 0; i <= TILES; i++)
        tiles[i].look = 0;
    for (int i = 0; i < WIDES; i++)
        wides[i].bpp = 0;
    tile_form = tile_mono = 0;
    again.h = NULL;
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
    u16 a[4] = { FAR16(pdev), FAR16(driver_info) };
    drv_dev_mode();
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
    u16 a[2] = { FAR16(vm16) };
    drv_sync();
    disp_ask_mode(w, h, bpp);
    int r = (u16)drv16(fn_validate, a, 2);
    disp_ask_mode(0, 0, 0);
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
    u16 a[5] = { FAR16(pdev), (u16)set, FAR16(p) };
    drv_sync();
    u16 ok = (u16)drv16(fn_gamma, a, 5);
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
    static u32 buf[256], buf16;         /* a game turns its colours every frame: mapped once */
    if (!drv_on || screen_away || !fn_setpal || !map_ls || n <= 0)
        return 0;
    if (!buf16 && !(buf16 = map_ls(buf, sizeof buf)))
        return 0;
    /* red, green, blue, flags: GDI's order for SetPalette. A driver
     * that keeps them through DIB_SetPaletteExt gets them blue first in
     * its colour table from DIBENG (docs/cleanroom/win16-display.md) */
    for (int i = 0; i < n; i++)
        buf[i] = swap_rb(&pal[i]);
    u16 a[4] = { (u16)first, (u16)n, FAR16(buf16) };
    drv_sync();
    drv16(fn_setpal, a, 4);
    return 1;
}

/* ------------------------------------------- which driver to start */

char drv_name[MAX_PATH];            /* the driver's file, "" when there is none */

/* HKEY_DYN_DATA\win98rw\Display (kernel/dispdrv.c): what the kernel
 * found in the display adapter's driver key and is ready for GDI */
static int installed(const char *value, char *out, DWORD n)
{
    struct reg r;
    return reg_find(&r) && reg_text(&r, HKEY_DYN_DATA, DISPDRV_KEY, value, out, n) && out[0];
}

/* The kernel's directory, which is not always GetWindowsDirectory's: both
 * sides must mean the same marker, and the same SYSTEM. */
static int sts_path(char *out)
{
    char dir[MAX_PATH];
    return installed(DISPDRV_DIR, dir, sizeof dir) && path_join(out, MAX_PATH, dir, DISPDRV_STS);
}

/* The installed driver starts: DISPDRV.STS is on the disk until it has
 * shown that it works. The file still there from an earlier desktop of
 * this session: that one did not get so far. */
static int start_begin(void)
{
    char path[MAX_PATH], mark[256];
    DWORD n = 0;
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
    DWORD len = strlen(mark);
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
    } else if (installed(DISPDRV_DRIVER, file, sizeof file) && installed(DISPDRV_DIR, dir, sizeof dir) &&
               path_join(sys, sizeof sys, dir, "SYSTEM") && path_join(drv_name, sizeof drv_name, sys, file) && start_begin()) {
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

static int enable(const char *name)
{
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
        init(env_is("W98RW_W16TRACE", '1')))
        return 0;
    u16 m = load(name);
    char dir[MAX_PATH], path[MAX_PATH];
    if (!m && path_base(name) == name && GetSystemDirectoryA(dir, sizeof dir) && path_join(path, sizeof path, dir, name))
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
    u16 a[9] = { FAR16(pi), 1 };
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
    u16 b[9] = { FAR16(pdev), 0 };
    int set = (u16)try16(fn_enable, b, 9);
    if (!set || !read_primary(0, 0, 0, 0)) {
        const u16 *d16 = (const u16 *)pdev_mem;
        dbgout("gdi: display driver %s: Enable failed (%u), PDEVICE %x %ux%u, %u bpp, row %u, bits %x:%x\n", name, set,
               d16[0], d16[1], d16[2], pdev_mem[9], d16[3], *(const u16 *)(pdev_mem + DE_BITSSEL), *(const u32 *)(pdev_mem + DE_BITSOFF));
        if (set && fn_disable) {        /* a mode GDI cannot draw in */
            u16 d[2] = { FAR16(pdev) };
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
    bitblt(pdev, 0, 0, pdev, 1, 0, 1, 1, 0x00CC0020, 0, dmode);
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
    /* lpOutput, lpInput, wFunction, lpDevice */
    u32 a[4] = { words(0, lo(po)), words(hi(po), lo(pi)), words(hi(pi), code), pdev };
    in_call++;
    u32 r = call_args(fn_control, a, 4, 1);
    in_call--;
    return (short)r;
}

/* Win32 buffers use a block the driver can reach, up to 4 KiB each way.
 * Escape, which has no output size, gets no output back. */
#define ESC_MAX 4096

/* the DWORDs of v from number o to n, eight in a line, 0 for those past the end */
static void esc_dump(int code, const char *what, const u32 *v, int n, int o)
{
    #define V(i) (o + (i) < n ? v[o + (i)] : 0)
    for (; v && o < n; o += 8)
        dbgout("gdi: escape %x %s +%x: %x %x %x %x %x %x %x %x\n", code, what, o * 4, V(0), V(1), V(2), V(3), V(4), V(5), V(6), V(7));
    #undef V
}

/* W98RW_ESCTRACE=1: each escape a 32-bit caller sends the display
 * driver, with the first input and output DWORDs (docs/cleanroom/ati-base.md),
 * the buffers an ATI 7306h request points to (size, pointer pairs at
 * DWORDs 2-3 and 4-5) after the call, and the rest of a long reply */
static void esc_trace(int code, int n, const u32 *in, int no, const u32 *out, int r)
{
    static int on = -1;
    if (on < 0)
        on = env_is("W98RW_ESCTRACE", '1');
    if (!on)
        return;
    const int ni = in ? n / 4 : 0, nout = out ? no / 4 : 0;
    for (int k = 2; code == 0x7306 && k < 6 && k + 2 <= ni; k += 2) {
        char what[24];
        const u32 len = in[k], *p = (const u32 *)in[k + 1];
        if (!p || !len || len > 64 || (u32)p < 0x10000u || IsBadReadPtr(p, len))
            continue;
        snprintf_(what, sizeof what, "buffer %x", (u32)p);
        esc_dump(code, what, p, (int)len / 4, 0);
    }
    esc_dump(code, "out", out, imin(nout, 70), 6);
    u32 iv[6] = { 0 }, ov[6] = { 0 };
    memcpy(iv, in, (unsigned)imin(ni, 6) * 4);
    memcpy(ov, out, (unsigned)imin(nout, 6) * 4);
    dbgout("gdi: escape %x in %d [%x %x %x %x %x %x] out %d -> %d [%x %x %x %x %x %x]\n", code, n, iv[0], iv[1],
           iv[2], iv[3], iv[4], iv[5], no, r, ov[0], ov[1], ov[2], ov[3], ov[4], ov[5]);
}

/* Control takes no counts and may read and write past ours, a path's
 * length at the most: this much more of the caller's memory goes along */
#define ESC_SLACK 264
int drv_escape(int code, int n, const void *in, int no, void *out)
{
    static u8 *buf;
    static u32 buf16;
    static int in_used, out_used;   /* the last calls' bytes, not cleared yet */
    if (!fn_control || n < 0 || n > ESC_MAX || no < 0 || no > ESC_MAX)
        return 0;
    if (!buf) {
        buf = mem_alloc(2 * ESC_MAX);
        buf16 = map_ls(buf, 2 * ESC_MAX);
    }
    if (code == 3075 /* DCICOMMAND: DirectDraw */)
        drv_dev_ddraw();
    /* SE lets Control read on in the caller's memory: Rendition's
     * VeriteGL passes 4 for a number with a program's name behind it. As
     * much more as can be read. Only the last call's bytes that this one
     * does not cover are cleared: 3dfx's OpenGL sends hundreds of escapes
     * for each frame. */
    int nin = 0, nout = 0;
    if (in) {
        nin = imin(n + ESC_SLACK, ESC_MAX);
        while (nin > n && IsBadReadPtr(in, (UINT)nin))
            nin = imax(n, (int)(((u32)in + (u32)nin - 1) & ~0xFFFu) - (int)(u32)in);
        memcpy(buf, in, (u32)nin);
    }
    if (in_used > nin)
        memset(buf + nin, 0, (u32)(in_used - nin));
    in_used = nin;
    if (out && no)
        memcpy(buf + ESC_MAX, out, (u32)(nout = no));
    if (out_used > nout)
        memset(buf + ESC_MAX + nout, 0, (u32)(out_used - nout));
    out_used = nout;
    u32 pi = in ? buf16 : 0, po = out ? buf16 + ESC_MAX : 0;
    int r = W98RW_GdiEscape16(code, pi, po);
    follow_primary(code == 3075);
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
        u16 a[2] = { FAR16(pdev) };
        call16(fn_disable, a, 2, NULL);
    }
    drv_on = 0;
    if (start_open && !in_call)
        start_ended();
}
