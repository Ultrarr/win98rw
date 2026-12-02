/* GDI32.DLL for win98rw: the BitBLT engine of the NeoMagic MagicMedia
 * chips (NM2200 of the VAIO PCG-C1X, NM2230, NM2360, NM2380), for
 * accel.c.
 *
 * Written from the register descriptions in the free drivers (Linux
 * include/video/neomagic.h and drivers/video/fbdev/neofb.c, GPL; X.org
 * xf86-video-neomagic, neo_2200.c, neo_cursor.c, MIT licence) as descriptions of the
 * hardware; no vendor driver code was looked at. No emulator in CI has
 * these chips: accel.c's check at start-up keeps what does not draw as it
 * should away from the screen, and chiptest checks this file against a
 * model on the host.
 *
 * The registers are memory-mapped at PCI BAR 1, mapped uncached with the
 * kernel's 40Ch, after the extended registers are unlocked (GR09 = 26h):
 *   00 BLTSTAT: reading, bit 0 busy; written, the depth in bits 24-25
 *      (1 8 bpp, 2 16, 3 24)
 *   04 BLTCNTL: 1 destination bottom to top, 2 right to left, 4 source
 *      colour transparency (source pixels equal to XPCOLOR are not
 *      written), 8 the source is FGCOLOR, 10h source bottom to top, ROP in
 *      bits 16-19 (Ch copy), 80000000h linear addresses
 *   08 XPCOLOR, 0C FGCOLOR
 *   14 PITCH in bytes: the same in bits 16-31 and 0-15 (the chip is only
 *      ever given one: copies need the same pitch on both sides)
 *   24 SRCSTART, 2C DSTSTART: byte addresses (of the last pixel when
 *      going right to left and up)
 *   30 XYEXT: height in bits 16-31, width in pixels in 0-15; starts it
 * Copies wider than 64 pixels are done in strips of 64: X.org's driver
 * found the engine copies some of those wrong near the ends of the lines.
 * Fills and copies at 8 and 16 bpp, copies at 24 bpp as bytes.
 *
 * The hardware cursor (64x64), at 1000h in the same registers:
 *   1000 CURSCNTL 1 shown, 1004 CURSX, 1008 CURSY
 *   100C CURSBGCOLOR, 1010 CURSFGCOLOR: 00BBGGRRh
 *   1014 CURSMEMPOS where the image is, in KiB: bits 0-3 in 8-11, bits
 *        4-11 in 0-7
 * The image: 64 rows of 16 bytes, two planes of 8 bytes, the leftmost
 * pixel in bit 7. With A the first plane and B the second, B = 0, A = 0
 * is transparent, B = 1 A = 0 the foreground colour (white), B = 1 A = 1
 * the background (black); X.org never uses B = 0 A = 1, which is taken
 * as the inverted screen (to be checked). So B = NOT AND and A = NOT
 * (AND XOR XOR). 1 KiB below the end of the memory. The chip cannot place
 * it on a stretched panel (GR25 bits 1-2, a 640x480 mode on the C1X's
 * 1024x480 screen): GDI draws it then.
 *
 * The video overlay, in the graphics controller's registers (port 3CEh;
 * the NM2200's and later chips' layout in X.org's neo_video.c):
 *   GRB0 03h shown (02h hidden), the source format in bits 4-5 (0 YUY2)
 *   GRB1-B3 the first and last screen columns: bits 8-11 of the first in
 *       B1 bits 0-3, of the last in bits 4-7, the low bytes in B2 and B3
 *   GRB4-B6 the rows, the same way
 *   GRB7-B9 the source's byte offset (bits 16-23, 8-15, 0-7)
 *   GRBA-BB its pitch in bytes; GRBC 2Eh; GRBD 02h, GRBE 00h, GRBF 02h
 *   GRC0-C1, C2-C3 source pixels per screen pixel in 4.12 (1000h: 1:1;
 *       it only enlarges)
 *   GRC5-C7 the colour key, red, green and blue as the screen holds them
 * then GR0A 21h, SR08 A0h, GR0A 01h (what X.org writes after a change).
 * Only YUY2, only at 15 bpp and more, only through the key, and not on a
 * stretched panel.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")

#ifndef CHIP_HOST                   /* chiptest models the ports and the engine */
static inline void outb_(u16 p, u8 v) { __asm__ volatile("outb %0, %w1" :: "a"(v), "Nd"(p)); }
static inline u8 inb_(u16 p) { u8 v; __asm__ volatile("inb %w1, %0" : "=a"(v) : "Nd"(p)); return v; }
#define chip_written(r) ((void)0)
#endif

#define BLTSTAT     0x00
#define BLTCNTL     0x04
#define XPCOLOR     0x08
#define FGCOLOR     0x0C
#define PITCH       0x14
#define SRCSTART    0x24
#define DSTSTART    0x2C
#define XYEXT       0x30
#define CURSCNTL    0x1000
#define CURSX       0x1004
#define CURSY       0x1008
#define CURSBGCOLOR 0x100C
#define CURSFGCOLOR 0x1010
#define CURSMEMPOS  0x1014

#define LINEAR      0x80000000u
#define COPY        0x000C0000u
#define DEC         0x13u           /* both Y and X backwards */

static volatile u32 *regs;

static void wr(u32 r, u32 v) { regs[r / 4] = v; chip_written(r); }
static u8 gr(u8 i) { outb_(0x3CE, i); return inb_(0x3CF); }
static void grw(u8 i, u8 v) { outb_(0x3CE, i); outb_(0x3CF, v); }
static void srw(u8 i, u8 v) { outb_(0x3C4, i); outb_(0x3C5, v); }
static int n_busy(void) { return regs[BLTSTAT / 4] & 1; }

static void idle(void)
{
    for (int i = 0; i < 1000000 && n_busy(); i++)
        ;
}

static void start(int bypp, u32 cntl, DWORD pitch)
{
    idle();
    wr(BLTSTAT, (u32)bypp << 24);
    wr(BLTCNTL, cntl);
    wr(PITCH, pitch << 16 | pitch);
}

static BOOL n_fill(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color)
{
    if (bypp > 2 || w > 0xFFFF || h > 0xFFFF || pitch > 0xFFFF)
        return FALSE;
    start(bypp, LINEAR | COPY | 8, pitch);
    wr(FGCOLOR, color);
    wr(DSTSTART, off);
    wr(XYEXT, (u32)h << 16 | (u32)w);
    return TRUE;
}

static BOOL n_copy(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h,
                   DWORD flags, DWORD key)
{
    int keyed = (flags & W98RW_ACCEL_SRCKEY) != 0;
    if (bypp > 2 && !keyed) {
        w *= bypp;
        bypp = 1;
    }
    if (bypp > 2 || dpitch != spitch || w > 0xFFFF || h > 0xFFFF || dpitch > 0xFFFF)
        return FALSE;
    u32 pitch = dpitch, wb = (u32)(w * bypp), cntl = LINEAR | COPY | (keyed ? 4 : 0);
    int back = doff > soff, strips = (w + 63) / 64, rtl = 0;
    /* overlapping: the strips in the order that reads each one's source
     * before another's destination covers it. The destination is r bytes
     * to the right of the source in the columns, or pitch - r to the left;
     * a rectangle more than half the pitch wide can be both: the CPU then. */
    DWORD lo = back ? soff : doff, hi = back ? doff : soff;
    if (strips > 1 && hi <= lo + (DWORD)(h - 1) * pitch + wb - 1) {
        u32 r = (hi - lo) % pitch;
        if (!back)
            r = (pitch - r) % pitch;
        int right = r && r < wb, left = r && pitch - r < wb;
        if (right && left)
            return FALSE;
        rtl = right;
    }
    if (back)
        cntl |= DEC;
    start(bypp, cntl, pitch);
    if (keyed)
        wr(XPCOLOR, key);
    for (int k = 0; k < strips; k++) {
        int s = rtl ? strips - 1 - k : k;
        u32 x = (u32)s * 64, sw = (u32)w - x < 64 ? (u32)w - x : 64;
        u32 d = doff + x * (u32)bypp, o = soff + x * (u32)bypp;
        if (back) {
            d += (u32)(h - 1) * pitch + (sw - 1) * (u32)bypp;
            o += (u32)(h - 1) * pitch + (sw - 1) * (u32)bypp;
        }
        if (k)
            idle();
        wr(SRCSTART, o);
        wr(DSTSTART, d);
        wr(XYEXT, (u32)h << 16 | sw);
    }
    return TRUE;
}

static u32 cur_at;

static void n_cur_load(u8 *img, const u8 *andm, const u8 *xorm)
{
    for (int y = 0; y < 64; y++)
        for (int i = 0; i < 8; i++) {
            int in = y < 32 && i < 4;
            u8 an = in ? andm[y * 4 + i] : 0xFF, xo = in ? xorm[y * 4 + i] : 0;
            img[y * 16 + i] = (u8)~(an ^ xo);
            img[y * 16 + 8 + i] = (u8)~an;
        }
    wr(CURSBGCOLOR, 0);
    wr(CURSFGCOLOR, 0xFFFFFF);
    u32 k = cur_at >> 10;
    wr(CURSMEMPOS, (k & 0xF) << 8 | (k >> 4 & 0xFF));
}

static int n_cur_set(int x, int y, int show)
{
    if (show && (gr(0x25) & 0x06)) {
        wr(CURSCNTL, 0);            /* a stretched panel */
        return 0;
    }
    wr(CURSX, (u32)x);
    wr(CURSY, (u32)y);
    wr(CURSCNTL, show ? 1 : 0);
    return 1;
}

/* the key's colour channel under mask m of a 15/16-bit screen pixel */
static u8 chan(u32 key, u32 m)
{
    int lo = 0;
    while (m && !(m >> lo & 1))
        lo++;
    return (u8)((key & m) >> lo);
}

static int n_ovl_set(const struct w98rw_ovl *o)
{
    if (!o || (gr(0x25) & 0x06)) {
        grw(0xB0, 0x02);
        grw(0x0A, 0x21);
        srw(0x08, 0xA0);
        return !o;
    }
    if (o->bpp < 15 || o->fourcc != W98RW_FOURCC_YUY2 || o->hscale > 0x10000 || o->vscale > 0x10000)
        return 0;
    u8 r, g, b;
    if (o->bpp == 15)
        r = chan(o->key, 0x7C00), g = chan(o->key, 0x03E0), b = chan(o->key, 0x001F);
    else if (o->bpp == 16)
        r = chan(o->key, 0xF800), g = chan(o->key, 0x07E0), b = chan(o->key, 0x001F);
    else
        r = (u8)(o->key >> 16), g = (u8)(o->key >> 8), b = (u8)o->key;
    int x1 = o->dx, x2 = o->dx + o->dw - 1, y1 = o->dy, y2 = o->dy + o->dh - 1;
    u32 h = o->hscale >> 4, v = o->vscale >> 4;
    grw(0xBC, 0x2E);
    grw(0xB1, (u8)((x2 >> 4 & 0xF0) | (x1 >> 8 & 0x0F)));
    grw(0xB2, (u8)x1);
    grw(0xB3, (u8)x2);
    grw(0xB4, (u8)((y2 >> 4 & 0xF0) | (y1 >> 8 & 0x0F)));
    grw(0xB5, (u8)y1);
    grw(0xB6, (u8)y2);
    grw(0xB7, (u8)(o->off >> 16));
    grw(0xB8, (u8)(o->off >> 8));
    grw(0xB9, (u8)o->off);
    grw(0xBA, (u8)(o->pitch >> 8));
    grw(0xBB, (u8)o->pitch);
    grw(0xBD, 0x02);
    grw(0xBE, 0x00);
    grw(0xBF, 0x02);
    grw(0xC0, (u8)(h >> 8));
    grw(0xC1, (u8)h);
    grw(0xC2, (u8)(v >> 8));
    grw(0xC3, (u8)v);
    grw(0xC5, r);
    grw(0xC6, g);
    grw(0xC7, b);
    grw(0xB0, 0x03);
    grw(0x0A, 0x21);
    srw(0x08, 0xA0);
    grw(0x0A, 0x01);
    return 1;
}

int neomagic_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o)
{
    if (p->vendor != 0x10C8)
        return 0;
    const char *name;
    switch (p->device) {
    case 0x0005: name = "NeoMagic MagicMedia 256AV (NM2200)"; break;
    case 0x0025: name = "NeoMagic MagicMedia 256AV+ (NM2230)"; break;
    case 0x0006: name = "NeoMagic MagicMedia 256ZX (NM2360)"; break;
    case 0x0016: name = "NeoMagic MagicMedia 256XL+ (NM2380)"; break;
    default: return 0;
    }
    u32 vram = vbe_vram_bytes(), mmio = p->bar[1] & ~0xFu;
    if (vram < 65536 || !mmio || (p->bar[1] & 1))
        return 0;
    outb_(0x3CE, 0x09);
    outb_(0x3CF, 0x26);             /* unlock the extended registers */
    regs = kdrv_map(mmio, 8192, 0);
    if (!regs)
        return 0;
    strncpy_(a->name, name, sizeof a->name);
    a->fill_bpp = 0x06;             /* 8, 16 bpp */
    a->copy_bpp = 0x0E;
    a->srckey_bpp = 0x06;
    a->max_wbytes = 0xFFFF;
    a->max_h = 0xFFFF;
    a->max_pitch = 0xFFFF;
    a->vram_size = vram;
    cur_at = vram - 1024;
    o->cur_off = cur_at;
    o->cur_load = n_cur_load;
    o->cur_set = n_cur_set;
    a->ovl_fourcc[0] = W98RW_FOURCC_YUY2;
    a->ovl_nfourcc = 1;
    a->ovl_min_stretch = 1000;
    a->ovl_max_stretch = 16000;
    a->ovl_max_w = 1024;
    a->ovl_align = 16;
    o->ovl_set = n_ovl_set;
    o->fill = n_fill;
    o->copy = n_copy;
    o->busy = n_busy;
    return 1;
}
