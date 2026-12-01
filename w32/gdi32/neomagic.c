/* GDI32.DLL for win98rw: the BitBLT engine of the NeoMagic MagicMedia
 * chips (NM2200 of the VAIO PCG-C1X, NM2230, NM2360, NM2380), for
 * accel.c.
 *
 * Written from the register descriptions in the free drivers (Linux
 * include/video/neomagic.h and drivers/video/fbdev/neofb.c, GPL; X.org
 * xf86-video-neomagic, neo_2200.c, MIT licence) as descriptions of the
 * hardware; no vendor driver code was looked at. No emulator in CI has
 * these chips: accel.c's check at start-up keeps what does not draw as it
 * should away from the screen, and chiptest checks this file against a
 * model on the host.
 *
 * The registers are memory-mapped at PCI BAR 1, mapped uncached with the
 * kernel's 406h, after the extended registers are unlocked (GR09 = 26h):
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
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")

#ifndef CHIP_HOST                   /* chiptest models the ports and the engine */
static inline void outb_(u16 p, u8 v) { __asm__ volatile("outb %0, %w1" :: "a"(v), "Nd"(p)); }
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

#define LINEAR      0x80000000u
#define COPY        0x000C0000u
#define DEC         0x13u           /* both Y and X backwards */

static volatile u32 *regs;

static void wr(u32 r, u32 v) { regs[r / 4] = v; chip_written(r); }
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
    regs = kdrv_map(mmio, 4096, 0);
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
    o->fill = n_fill;
    o->copy = n_copy;
    o->busy = n_busy;
    return 1;
}
