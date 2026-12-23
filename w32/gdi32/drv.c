/* GDI32.DLL for win98rw: a Windows 98 display driver as the screen.
 * The driver installed for the display adapter (its driver key's
 * DEFAULT\drv; the kernel has loaded its mini-VDD, kernel/dispdrv.c), or
 * the one W98RW_DISPLAY=CIRRUSMM.DRV names by hand, is any 16-bit display
 * minidriver, loaded with W16HOST.DLL. GDI32 enables it instead of
 * setting a VESA mode: the driver sets the mode, and GDI32 hands it
 * screen to screen copies and fills: solid, dithered and patterned, with
 * the raster operations that have no source. What the driver only passes
 * on to the DIB engine GDI32 stops asking for (drv_can). W98RW_DISPLAY=OFF:
 * no driver. In 8-bit modes the driver also gets plain strings (ExtTextOut
 * with a FONTINFO made from our .FON fonts). Everything else GDI32
 * draws into the frame buffer itself, after the driver's BeginAccess has
 * waited for the accelerator. W98RW_W16TRACE=1 logs the driver's calls.
 * The driver's memory is in the shared arena (W16HOST allocates there),
 * so every process draws through the same enabled driver.
 * Specification: docs/cleanroom/win16-display.md, sections 5 and 6.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#include "../../common/dispdrv.h"

int drv_on;
int drv_banked;
static u32 fn_reenable, fn_gamma, fn_validate, fn_setpal, driver_info;
static u8 gdiinfo[256];            /* refreshed by ReEnable */
static int busy;                    /* the accelerator may still be drawing */
static int in_call;
static int start_open;              /* DISPDRV.STS is there: the start has not ended */
static DWORD start_tick;
#define START_MS 3000

static u32 (WINAPI *call16)(u32, const u16 *, int, void *);
static u32 (WINAPI *map_ls)(const void *, u32);
static void (WINAPI *unmap_ls)(u32);
static void *(WINAPI *map_sl)(u32);
static void (WINAPI *screen_switch)(int);
static u32 fn_bitblt, fn_realize, fn_disable, fn_text, fn_control;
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
 * kind of brush, plain or 8 x 8, and by the operation (its ROP2 - 1). */
static volatile u32 *engine_draws;
static struct handed {
    u8 engine;                      /* how many times in a row the engine did it */
    u8 narrow;                      /* up to this width it always does (CIRRUSMM.DRV: 8 pixels) */
} handed[2][16];
#define ENGINE_MAX 4                /* so often: not asked for any more in this mode */
#define NARROW_MIN 7                /* no call for less: the CPU is quicker, if it need not wait for the chip */
#define NARROW_MAX 32

static u16 hi(u32 v) { return (u16)(v >> 16); }
static u16 lo(u32 v) { return (u16)v; }

static u32 brush_for(u32 index)
{
    index &= 0xFF;
    if (brush16[index])
        return brush16[index];
    u8 *b = mem_alloc(BRUSH_BYTES + 64);
    static u8 lb[16];               /* LOGBRUSH: BS_SOLID, black */
    u32 pb = map_ls(b, BRUSH_BYTES + 64), pl = map_ls(lb, sizeof lb);
    u16 a[9] = { hi(pdev), lo(pdev), 2, hi(pl), lo(pl), hi(pb), lo(pb), 0, 0 };
    in_call++;
    u32 n = call16(fn_realize, a, 9, NULL);
    in_call--;
    if ((u16)n != BRUSH_BYTES)
        dbgout("gdi: display driver brush of %u bytes\n", (u16)n);
    *(u32 *)(b + BRUSH_FG) = index;
    memset(b + BRUSH_BITS, (int)index, 64);
    brush16[index] = pb;
    return pb;
}

/* before the CPU touches the frame buffer */
void drv_sync(void)
{
    accel_sync();                   /* our own chip driver's blitter (accel.c) */
    if (!busy || in_call || screen_away)
        return;
    busy = 0;
    if (!begin_acc)
        return;
    u16 a[7] = { hi(pdev), lo(pdev), 0, 0, (u16)screen.w, (u16)screen.h, 1 };
    in_call++;
    call16(begin_acc, a, 7, NULL);
    in_call--;
}

/* A full-screen DOS program gets the chip (on 0) or has given it back.
 * The driver hears of it as from Windows' VDD: chips like the S3 Trio64
 * need it before ReEnable, which waits for a drawing engine that is off
 * in the VGA modes. */
void drv_switch(int on)
{
    if (on)
        busy = 0;                   /* nothing of ours is drawing */
    else
        drv_sync();                 /* the last blit ends first */
    in_call++;
    if (screen_switch)
        screen_switch(on);
    in_call--;
}

static int bitblt(int dx, int dy, u32 src, int sx, int sy, int w, int h, u32 rop, u32 brush)
{
    u16 a[16] = { hi(pdev), lo(pdev), (u16)dx, (u16)dy, hi(src), lo(src), (u16)sx, (u16)sy,
                  (u16)w, (u16)h, hi(rop), lo(rop), hi(brush), lo(brush), hi(dmode), lo(dmode) };
    in_call++;
    u16 r = (u16)call16(fn_bitblt, a, 16, NULL);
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

static struct handed *handed_for(const RECT *r, u32 code, int tile)
{
    struct handed *h = &handed[tile][rop_no(code)];
    return r->right - r->left > (busy ? h->narrow : imax(h->narrow, NARROW_MIN)) ? h : NULL;
}

static int brush_blt(const RECT *r, u32 code, int tile, u32 brush, struct handed *h)
{
    u32 before = engine_draws ? *engine_draws : 0;
    int w = r->right - r->left;
    int ok = bitblt(r->left, r->top, 0, 0, 0, w, r->bottom - r->top, rops[rop_no(code)], brush);
    if (ok && (!engine_draws || *engine_draws == before))
        h->engine = 0;
    else if (w <= NARROW_MAX)
        h->narrow = (u8)w;
    else if (++h->engine == ENGINE_MAX && (code == 0xF0 || code == 0x55))
        dbgout("gdi: rop %x with %s brush at %d bpp: not by the chip\n", code, tile ? "a pattern" : "a plain", screen.bpp);
    return ok;
}

/* the driver's physical brush for a LOGBRUSH */
static int realize(const void *logbrush, u32 out)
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
    return (u16)n != 0;
}

static u32 wide_for(u32 v)
{
    if (!wide_brush) {
        wide_brush = mem_alloc(BRUSH_BYTES + 64);
        wide16 = map_ls(wide_brush, BRUSH_BYTES + 64);
    }
    u32 *fg = (u32 *)(wide_brush + BRUSH_FG);
    if (wide_bpp == screen.bpp && *fg == v)
        return wide16;
    if (wide_bpp != screen.bpp) {
        static const u8 black[16];      /* LOGBRUSH: BS_SOLID, black */
        if (!realize(black, wide16))
            return 0;
        wide_bpp = screen.bpp;
    }
    *fg = v;
    int bypp = screen.bpp / 8;
    for (int i = 0; i < 64; i++)
        memcpy(wide_brush + BRUSH_BITS + i * bypp, &v, (unsigned)bypp);
    return wide16;
}

/* A rectangle of the screen under one pixel value; 0: draw it yourself */
int drv_fill(const RECT *r, u32 v, u32 code)
{
    struct handed *h = handed_for(r, code, 0);
    u32 b = !h ? 0 : screen.bpp == 8 ? brush_for(v) : wide_for(v);
    return b && brush_blt(r, code, 0, b, h);
}

/* The same under 8 x 8 pixel values, px[y & 7][x & 7] at the place (x, y)
 * of the screen. The driver makes its brush from a bitmap, as from GDI. */
int drv_tile(const RECT *r, const u32 px[64], u32 code)
{
    static struct {
        u16 type, w, h, widthbytes;
        u8 planes, bpp;
        u32 bits, widthplanes, pdevice;
        u16 rest[5];
        u8 px[8 * 8 * 4];
    } __attribute__((packed)) bm;
    static u32 bm16;
    struct handed *h = handed_for(r, code, 1);
    if (!h)
        return 0;
    if (tile_bpp != screen.bpp || memcmp(px, tile_px, sizeof tile_px)) {
        if (!tile16) {
            tile16 = map_ls(mem_alloc(BRUSH_BYTES + 64), BRUSH_BYTES + 64);
            bm16 = map_ls(&bm, sizeof bm);
        }
        int bypp = screen.bpp / 8;
        bm.w = bm.h = 8;
        bm.widthbytes = (u16)(8 * bypp);
        bm.planes = 1;
        bm.bpp = (u8)screen.bpp;
        bm.bits = bm16 + (u32)__builtin_offsetof(__typeof__(bm), px);
        bm.widthplanes = 8u * 8 * (u32)bypp;
        for (int i = 0; i < 64; i++)
            memcpy(bm.px + i * bypp, &px[i], (unsigned)bypp);
        u8 lb[16] = { BS_PATTERN };
        memcpy(lb + 2, &bm16, 4);
        tile_bpp = 0;
        if (!realize(lb, tile16))
            return 0;
        memcpy(tile_px, px, sizeof tile_px);
        tile_bpp = screen.bpp;
    }
    return brush_blt(r, code, 1, tile16, h);
}

void drv_copy(int dx, int dy, int sx, int sy, int w, int h)
{
    bitblt(dx, dy, pdev, sx, sy, w, h, 0x00CC0020, 0);
}

/* GDI's realized raster font (FONTINFO) for a face: the .FNT header from
 * dfType on in the 3.0 layout, the character table of 6-byte entries with
 * offsets from the start of the FONTINFO, then the glyphs (made bold the
 * way draw_text makes them, when bold) */
#define FI_HEAD 82
static u32 font_for(struct face *f, int bold)
{
    if (f->drv_font[bold])
        return f->drv_font[bold] == 1 ? 0 : f->drv_font[bold];
    f->drv_font[bold] = 1;
    if (!f->fnt)
        return 0;
    int nc = f->last - f->first + 1, h = f->h;
    u32 size = FI_HEAD + (u32)(nc + 1) * 6;
    for (int c = f->first; c <= f->last; c++) {
        const u8 *g;
        size += (u32)((glyph(f, (u8)c, &g) + 7) / 8 * h);
    }
    if (size > 0xFFF0)
        return 0;
    u8 *fi = mem_alloc(size);
    memcpy(fi, f->fnt + 66, f->ver == 0x300 ? FI_HEAD : 52);
    if (f->ver != 0x300)
        *(u32 *)(fi + 52) = (f->pixw ? 0x0001 : 0x0002) | 0x0010;   /* DFF_FIXED/PROPORTIONAL, DFF_1COLOR */
    *(u32 *)(fi + 35) = 0;                                          /* dfDevice */
    *(u32 *)(fi + 39) = 0;                                          /* dfFace */
    u32 pf = map_ls(fi, size), off = FI_HEAD + (u32)(nc + 1) * 6;
    *(u32 *)(fi + 47) = off;                                        /* dfBitsOffset */
    *(u32 *)(fi + 43) = pf + off;                                   /* dfBitsPointer */
    for (int c = f->first; c <= f->last; c++) {
        const u8 *g;
        int w = glyph(f, (u8)c, &g), cols = (w + 7) / 8;
        u8 *e = fi + FI_HEAD + (c - f->first) * 6;
        *(u16 *)e = (u16)w;
        *(u32 *)(e + 2) = off;
        if (g)
            memcpy(fi + off, g, (u32)(cols * h));
        if (g && bold)
            for (int k = cols - 1; k >= 0; k--)
                for (int r = 0; r < h; r++) {
                    u8 *b = fi + off + k * h + r;
                    *b |= (u8)(*b >> 1);
                    if (k && (g[(k - 1) * h + r] & 1))
                        *b |= 0x80;
                    if (k == cols - 1)
                        *b &= (u8)(0xFF00u >> (w - k * 8));
                }
        off += (u32)(cols * h);
    }
    *(u32 *)(fi + FI_HEAD + nc * 6 + 2) = off;
    f->drv_font[bold] = pf;
    return pf;
}

/* the arguments of a text call, where the driver can reach them */
static struct textargs {
    u8 s[DRV_TEXT_MAX];
    short adv[DRV_TEXT_MAX];
    short clip[4];
    struct {
        short rop2, bkmode;
        u32 bkcolor, textcolor;
        short tbreakextra, breakextra, breakerr, breakrem, breakcount, charextra;
        u32 lbkcolor, ltextcolor, icm;
        short stretchmode;
        u32 miter;
    } __attribute__((packed)) dm;
    short xform[16];
} *ta;
static u32 ta16;

int drv_text(const RECT *clip, int x, int y, const char *s, int n, const short *adv, u32 index,
             const struct face *cf, int bold)
{
    struct face *f = (struct face *)cf;
    if (!fn_text || n <= 0 || n > DRV_TEXT_MAX)
        return 0;
    u32 font = font_for(f, bold);
    if (!font)
        return 0;
    if (!ta) {
        ta = mem_alloc(sizeof *ta);
        ta16 = map_ls(ta, sizeof *ta);
    }
    memcpy(ta->s, s, (u32)n);
    memcpy(ta->adv, adv, (u32)n * 2);
    ta->clip[0] = (short)clip->left;
    ta->clip[1] = (short)clip->top;
    ta->clip[2] = (short)clip->right;
    ta->clip[3] = (short)clip->bottom;
    memset(&ta->dm, 0, sizeof ta->dm);
    ta->dm.rop2 = R2_COPYPEN;
    ta->dm.bkmode = TRANSPARENT;
    ta->dm.textcolor = ta->dm.ltextcolor = index & 0xFF;
    ta->xform[0] = (short)f->h;
    ta->xform[1] = (short)f->avgw;
    ta->xform[4] = (short)(bold ? FW_BOLD : f->weight);
    u32 ps = ta16 + (u32)__builtin_offsetof(struct textargs, s), pa = ta16 + (u32)__builtin_offsetof(struct textargs, adv);
    u32 pc = ta16 + (u32)__builtin_offsetof(struct textargs, clip), pd = ta16 + (u32)__builtin_offsetof(struct textargs, dm);
    u32 px = ta16 + (u32)__builtin_offsetof(struct textargs, xform);
    u16 a[20] = { hi(pdev), lo(pdev), (u16)x, (u16)y, hi(pc), lo(pc), hi(ps), lo(ps), (u16)n,
                  hi(font), lo(font), hi(pd), lo(pd), hi(px), lo(px), hi(pa), lo(pa), 0, 0, 0 };
    in_call++;
    call16(fn_text, a, 20, NULL);
    in_call--;
    busy = 1;
    return 1;
}

/* Enable and ReEnable both describe the new primary in the PDEVICE.
 * Validate the entire new format before publishing any part of it.
 * A depth of zero accepts the driver's initial mode. */
static int read_primary(int w0, int h0, int depth, int resume)
{
    if (*(const u16 *)pdev_mem != 0x5250)
        return 0;
    int w = *(const u16 *)(pdev_mem + 2), h = *(const u16 *)(pdev_mem + 4);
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
    u16 sel = *(const u16 *)(pdev_mem + DE_BITSSEL);
    u32 off = *(const u32 *)(pdev_mem + DE_BITSOFF);
    u8 *base = map_sl((u32)sel << 16);
    if (!base || (u32)base + off < (u32)base || (u32)base + off > 0xFFFFFFFFu - (u32)(pitch * h))
        return 0;
    screen.w = w;
    screen.h = h;
    screen.pitch = pitch;
    screen.bits = base + off;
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
    memset(handed, 0, sizeof handed);     /* the chip may do other things in this mode */
    dbgout("gdi: driver primary %dx%dx%d, deFlags %x\n", w, h, bpp, flags);
    drv_banked = (flags & DE_BANKEDVRAM) != 0;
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
    return fn_reenable && (u16)call16(fn_reenable, a, 4, NULL) && read_primary(w, h, bpp, resume);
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

int drv_init(void)
{
    if (!choose())
        return 0;
    if (enable(drv_name)) {
        start_tick = GetTickCount();
        return 1;
    }
    if (start_open) {
        dbgout("gdi: the installed display driver %s did not start: VBE instead\n", drv_name);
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
    map_ls = (void *)GetProcAddress(h, "W16_MapLS");
    unmap_ls = (void *)GetProcAddress(h, "W16_UnMapLS");
    map_sl = (void *)GetProcAddress(h, "W16_MapSL");
    screen_switch = (void *)GetProcAddress(h, "W16_ScreenSwitch");
    volatile u32 *(WINAPI *draws)(void) = (void *)GetProcAddress(h, "W16_EngineDraws");
    engine_draws = draws ? draws() : NULL;
    if (!init || !load || !proc || !call16 || !map_ls || !map_sl ||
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
    fn_bitblt = proc(m, (const char *)1);
    fn_disable = proc(m, (const char *)4);
    fn_realize = proc(m, (const char *)10);
    fn_text = proc(m, (const char *)14);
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
    if (!call16(fn_enable, a, 9, NULL))
        return 0;
    u32 size = *(const u16 *)(gdiinfo + 26);
    if (size < 0x30 || size > 0x4000)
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
    int set = (u16)call16(fn_enable, b, 9, NULL);
    if (!set || !read_primary(0, 0, 0, 0)) {
        dbgout("gdi: display driver %s: Enable failed\n", name);
        if (set && fn_disable) {        /* a mode GDI cannot draw in */
            u16 d[2] = { hi(pdev), lo(pdev) };
            call16(fn_disable, d, 2, NULL);
        }
        return 0;
    }
    drv_on = 1;
    /* One screen to screen copy (a pixel of the fresh, black screen onto
     * its neighbour) leaves the blitter's source pitch set. A driver that
     * colour-expands text from video memory does not set it, as the chip
     * ignores it then, but QEMU's Cirrus refuses any blit from video
     * memory with a source pitch of 0. */
    drv_copy(0, 0, 1, 0, 1, 1);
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
    memset(buf, 0, 2 * ESC_MAX);
    if (in && n)
        memcpy(buf, in, (u32)n);
    if (out && no)
        memcpy(buf + ESC_MAX, out, (u32)no);
    u32 pi = in ? buf16 : 0, po = out ? buf16 + ESC_MAX : 0;
    int r = W98RW_GdiEscape16(code, pi, po);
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
    if (fn_disable) {
        u16 a[2] = { hi(pdev), lo(pdev) };
        call16(fn_disable, a, 2, NULL);
    }
    drv_on = 0;
    if (start_open && !in_call)
        start_ended();
}
