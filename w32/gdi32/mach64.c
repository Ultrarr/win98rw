/* GDI32.DLL for win98rw: the 2D engine of the ATI Mach64 GT family (3D
 * Rage Pro, Rage LT Pro, Rage XL, Rage Mobility M1/P/L: the VAIO
 * PCG-C1VP and PCG-Z505LE have a Rage Mobility M1), for accel.c.
 *
 * Written from the register descriptions in ATI's public Mach64 register
 * reference and in the free drivers' sources (Linux include/video/mach64.h
 * and drivers/video/fbdev/aty, X.org xf86-video-mach64; GPL) as
 * descriptions of the hardware; no vendor driver code was looked at.
 * There is no emulator of these chips in CI: accel.c's check at start-up
 * keeps whatever does not draw as it should away from the screen.
 *
 * Registers (block 0, memory-mapped): in the auxiliary register aperture
 * (PCI BAR 2) at 400h, else in the last 1 KiB of the first 8 MiB of the
 * frame buffer aperture (BAR 0 + 7FFC00h); mapped uncached with the
 * kernel's 40Ch. Used:
 *   0A0 BUS_CNTL (error acknowledge bits 21, 23), 0D0 GEN_TEST_CNTL (bit
 *       8 enables the engine: cleared and set again, a reset)
 *   100 DST_OFF_PITCH   \ offset / 8 bytes in bits 0-19, pitch / 8
 *   180 SRC_OFF_PITCH   / pixels in bits 22-31
 *   10C DST_Y_X, 18C SRC_Y_X: x in bits 16-31, y in 0-15
 *   118 DST_HEIGHT_WIDTH (width 16-31, height 0-15; starts the blit),
 *   198 SRC_HEIGHT1_WIDTH1
 *   130 DST_CNTL: 1 left to right, 2 top to bottom, 20h last pixel
 *   1B4 SRC_CNTL, 1FC SCALE_3D_CNTL (0: no 3D), 288 PAT_CNTL
 *   2A8 SC_LEFT_RIGHT, 2B4 SC_TOP_BOTTOM: the scissors
 *   2C4 DP_FRGD_CLR, 2C8 DP_WRITE_MASK
 *   2D0 DP_PIX_WIDTH: destination (bits 0-3), source (8-11), host (16-19)
 *       2 8 bpp, 4 16, 6 32; bit 24 byte order LSB first
 *   2D4 DP_MIX: foreground mix 7 (the source) in bits 16-20, background 3
 *   2D8 DP_SRC: foreground source 1 (DP_FRGD_CLR) or 3 (the blit source)
 *       in bits 8-10
 *   300 CLR_CMP_CLR, 304 CLR_CMP_MASK, 308 CLR_CMP_CNTL: function 5
 *       (equal: not drawn) on the source (bit 24), the source key
 *   310 FIFO_STAT: a bit for each used entry of 16; 320 CONTEXT_MASK
 *   338 GUI_STAT: bit 0 busy
 * and for the hardware cursor (64x64, 2 bits a pixel):
 *   060 CUR_CLR0, 064 CUR_CLR1: colours 0 and 1, RRGGBBxxh (xx: the
 *       palette index at 8 bpp)
 *   068 CUR_OFFSET (in 8-byte units), 06C CUR_HORZ_VERT_POSN (x in bits
 *       0-10, y in 16-26), 070 CUR_HORZ_VERT_OFF (first column and row
 *       shown: 0); 0D0 GEN_TEST_CNTL bit 7 shows it
 *   the image: 64 rows of 16 bytes, four pixels a byte, the leftmost in
 *   bits 0-1: 0 colour 0, 1 colour 1, 2 transparent, 3 the screen inverted
 *   (so AND << 1 | XOR of a Windows cursor); 4 KiB below the end of the
 *   memory, where the register block of an 8 MiB card without an
 *   auxiliary aperture also is
 * Offsets are in 8-byte units, so a rectangle is given as (x, 0) from the
 * 8-byte boundary below it, and pitches must be multiples of 8 pixels.
 * Copies without a key are done as bytes (8 bpp, any depth); fills at 8,
 * 16 and 32 bpp (24 would need the engine's rotation, not done).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")

#define CUR_CLR0            0x060
#define CUR_CLR1            0x064
#define CUR_OFFSET          0x068
#define CUR_HORZ_VERT_POSN  0x06C
#define CUR_HORZ_VERT_OFF   0x070
#define BUS_CNTL            0x0A0
#define GEN_TEST_CNTL       0x0D0
#define DST_OFF_PITCH       0x100
#define DST_Y_X             0x10C
#define DST_HEIGHT_WIDTH    0x118
#define DST_CNTL            0x130
#define SRC_OFF_PITCH       0x180
#define SRC_Y_X             0x18C
#define SRC_HEIGHT1_WIDTH1  0x198
#define SRC_CNTL            0x1B4
#define SCALE_3D_CNTL       0x1FC
#define PAT_CNTL            0x288
#define SC_LEFT_RIGHT       0x2A8
#define SC_TOP_BOTTOM       0x2B4
#define DP_FRGD_CLR         0x2C4
#define DP_WRITE_MASK       0x2C8
#define DP_PIX_WIDTH        0x2D0
#define DP_MIX              0x2D4
#define DP_SRC              0x2D8
#define CLR_CMP_CLR         0x300
#define CLR_CMP_MASK        0x304
#define CLR_CMP_CNTL        0x308
#define FIFO_STAT           0x310
#define CONTEXT_MASK        0x320
#define GUI_STAT            0x338

static volatile u32 *regs;          /* block 0, in the shared arena */

static u32 rd(u32 r) { return regs[r / 4]; }
static void wr(u32 r, u32 v) { regs[r / 4] = v; }

/* n free entries in the 16-entry command FIFO */
static void fifo(int n)
{
    for (int i = 0; i < 1000000; i++) {
        u32 used = rd(FIFO_STAT) & 0xFFFF;
        int top = 0;
        while (used >> top)
            top++;
        if (16 - top >= n)
            return;
    }
}

static int m_busy(void) { return (rd(FIFO_STAT) & 0xFFFF) || (rd(GUI_STAT) & 1); }

static const u8 width_of[5] = { 0, 2, 4, 0, 6 };

/* the engine's offset/pitch and (x, y) of a rectangle at off */
static int place(DWORD off, DWORD pitch, int bypp, u32 *op, u32 *yx)
{
    u32 ppx = pitch / (u32)bypp, base = off & ~7u, rem = off - base;
    if (pitch % (u32)bypp || ppx & 7 || ppx / 8 > 0x3FF || rem % (u32)bypp || base / 8 > 0xFFFFF)
        return 0;
    *op = ppx / 8 << 22 | base / 8;
    *yx = rem / (u32)bypp << 16;
    return 1;
}

static void pix_width(int bypp)
{
    u32 w = width_of[bypp];
    wr(DP_PIX_WIDTH, w | w << 8 | w << 16 | 0x01000000u);
}

static BOOL m_fill(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color)
{
    u32 op, yx;
    if (!width_of[bypp] || !place(off, pitch, bypp, &op, &yx) || w > 0x1FF0 || h > 0x7FFF)
        return FALSE;
    fifo(9);
    pix_width(bypp);
    wr(DP_MIX, 0x00070003);
    wr(DP_SRC, 0x00000100);             /* the foreground colour */
    wr(DP_FRGD_CLR, color);
    wr(CLR_CMP_CNTL, 0);
    wr(DST_CNTL, 0x23);
    wr(DST_OFF_PITCH, op);
    wr(DST_Y_X, yx);
    wr(DST_HEIGHT_WIDTH, (u32)w << 16 | (u32)h);
    return TRUE;
}

static BOOL m_copy(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h,
                   DWORD flags, DWORD key)
{
    int keyed = (flags & W98RW_ACCEL_SRCKEY) != 0;
    if (!keyed) {
        w *= bypp;
        bypp = 1;
    } else if (!width_of[bypp])
        return FALSE;
    u32 dop, dyx, sop, syx;
    if (!place(doff, dpitch, bypp, &dop, &dyx) || !place(soff, spitch, bypp, &sop, &syx) || w > 0x1FF0 ||
        h > 0x7FFF)
        return FALSE;
    u32 dx = dyx >> 16, sx = syx >> 16, dy = 0, sy = 0, dir = 0x23;
    /* overlapping, with the destination after the source: from the last pixel */
    if (doff > soff && doff <= soff + (DWORD)(h - 1) * spitch + (DWORD)(w * bypp)) {
        dir = 0x20;
        dx += (u32)w - 1; sx += (u32)w - 1;
        dy = sy = (u32)h - 1;
    }
    if (dx > 0x1FFF || sx > 0x1FFF || dy > 0x7FFF)
        return FALSE;
    fifo(14);
    pix_width(bypp);
    wr(DP_MIX, 0x00070003);
    wr(DP_SRC, 0x00000300);             /* the blit source */
    if (keyed) {
        wr(CLR_CMP_CLR, key);
        wr(CLR_CMP_MASK, 0xFFFFFFFFu);
        wr(CLR_CMP_CNTL, 0x01000005u);  /* source pixels equal to the colour are not drawn */
    } else
        wr(CLR_CMP_CNTL, 0);
    wr(SRC_CNTL, 0);
    wr(DST_CNTL, dir);
    wr(SRC_OFF_PITCH, sop);
    wr(DST_OFF_PITCH, dop);
    wr(SRC_Y_X, sx << 16 | sy);
    wr(SRC_HEIGHT1_WIDTH1, (u32)w << 16 | (u32)h);
    wr(DST_Y_X, dx << 16 | dy);
    wr(DST_HEIGHT_WIDTH, (u32)w << 16 | (u32)h);
    return TRUE;
}

static u32 cur_at;

static void m_cur_load(u8 *img, const u8 *andm, const u8 *xorm)
{
    for (int y = 0; y < 64; y++)
        for (int b = 0; b < 16; b++) {
            u32 v = 0xAA;           /* transparent */
            if (y < 32 && b < 8) {
                u32 sh = (b & 1) * 4, an = (u32)andm[y * 4 + b / 2] << sh, xo = (u32)xorm[y * 4 + b / 2] << sh;
                v = 0;
                for (int k = 0; k < 4; k++)
                    v |= ((an >> (7 - k) & 1) << 1 | (xo >> (7 - k) & 1)) << (2 * k);
            }
            img[y * 16 + b] = (u8)v;
        }
    fifo(5);
    wr(CUR_CLR0, 0);
    wr(CUR_CLR1, 0xFFFFFFFFu);
    wr(CUR_OFFSET, cur_at / 8);
    wr(CUR_HORZ_VERT_OFF, 0);
}

static int m_cur_set(int x, int y, int show)
{
    fifo(2);
    wr(CUR_HORZ_VERT_POSN, (u32)y << 16 | (u32)x);
    wr(GEN_TEST_CNTL, (rd(GEN_TEST_CNTL) & ~0x80u) | (show ? 0x80u : 0));
    return 1;
}

int mach64_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o)
{
    if (p->vendor != 0x1002)
        return 0;
    const char *name;
    switch (p->device) {
    case 0x4742: case 0x4744: case 0x4749: case 0x4750: case 0x4751: name = "ATI 3D Rage Pro"; break;
    case 0x4C42: case 0x4C44: case 0x4C49: case 0x4C50: case 0x4C51: name = "ATI Rage LT Pro"; break;
    case 0x4752: case 0x4753: case 0x474C: case 0x474D: case 0x474E: case 0x474F: case 0x4754: case 0x4755:
        name = "ATI Rage XL"; break;
    case 0x4C4D: case 0x4C4E: case 0x4C52: case 0x4C53: name = "ATI Rage Mobility"; break;
    default: return 0;
    }
    u32 vram = vbe_vram_bytes(), bar0 = p->bar[0] & ~0xFu, bar2 = p->bar[2];
    if (vram < 65536 || !bar0)
        return 0;
    /* block 0: in the auxiliary aperture, else at the end of the first 8 MiB */
    u8 *page = (bar2 && !(bar2 & 1)) ? kdrv_map(bar2 & ~0xFu, 4096, 0) : kdrv_map(bar0 + 0x7FF000u, 4096, 0);
    if (!page)
        return 0;
    regs = (volatile u32 *)(page + ((bar2 && !(bar2 & 1)) ? 0x400 : 0xC00));
    /* reset the engine, acknowledge old errors, a known state */
    wr(GEN_TEST_CNTL, rd(GEN_TEST_CNTL) & ~0x100u);
    wr(GEN_TEST_CNTL, rd(GEN_TEST_CNTL) | 0x100u);
    wr(BUS_CNTL, rd(BUS_CNTL) | 0x00A00000u);
    fifo(8);
    wr(CONTEXT_MASK, 0xFFFFFFFFu);
    wr(SCALE_3D_CNTL, 0);
    wr(PAT_CNTL, 0);
    wr(SC_LEFT_RIGHT, 0x1FFF0000u);     /* right 1FFFh, left 0 */
    wr(SC_TOP_BOTTOM, 0x7FFF0000u);
    wr(DP_WRITE_MASK, 0xFFFFFFFFu);
    wr(CLR_CMP_CNTL, 0);
    wr(SRC_CNTL, 0);
    strncpy_(a->name, name, sizeof a->name);
    if (vram > (8u << 20))
        vram = 8u << 20;            /* offsets reach 8 MiB */
    a->fill_bpp = 0x16;
    a->copy_bpp = 0x1E;
    a->srckey_bpp = 0x16;
    a->max_wbytes = 0x1FF0;         /* the scissors end at x = 1FFFh */
    a->max_h = 0x7FFF;
    a->max_pitch = 0x3FF * 8;
    a->vram_size = vram;
    cur_at = vram - 4096;
    o->cur_off = cur_at;
    o->cur_load = m_cur_load;
    o->cur_set = m_cur_set;
    o->fill = m_fill;
    o->copy = m_copy;
    o->busy = m_busy;
    return 1;
}
