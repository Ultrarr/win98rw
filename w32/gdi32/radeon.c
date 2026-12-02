/* GDI32.DLL for win98rw: the 2D engine of the ATI Radeon R100 family
 * (Radeon, Radeon 7000/VE (RV100, QEMU's ati-vga model rv100), Radeon
 * 7500 (RV200), Mobility M6 and M7: the VAIO C1MW and the Flybook), for
 * accel.c.
 *
 * Written from the register descriptions in ATI's public Radeon register
 * reference and in the free drivers' headers (X.org xf86-video-ati
 * radeon_reg.h) and from QEMU's emulation (hw/display/ati.c, ati_2d.c,
 * GPL-2.0-or-later) as descriptions of the hardware; no vendor driver
 * code was looked at.
 *
 * The registers are memory-mapped (PCI BAR 2), mapped uncached through
 * the kernel (vendor API 40Ch). Used:
 *   0E40 RBBM_STATUS         bits 0-6 free command FIFO entries, 31 busy
 *   1428 SRC_PITCH_OFFSET    \ pitch / 64 in bits 22-29, offset / 1 KiB
 *   142C DST_PITCH_OFFSET    / in bits 0-21
 *   1434 SRC_Y_X, 1438 DST_Y_X, 143C DST_HEIGHT_WIDTH (starts the blit)
 *   146C DP_GUI_MASTER_CNTL  pitch/offset from the registers above (bits
 *        0-1), brush (4-7: Dh solid, Fh none), destination type (8-11: 2
 *        8 bpp, 4 16, 6 32), source colour (12-13 = 3), ROP3 (16-23),
 *        source from memory (24-26 = 2), no colour compare (28), no write
 *        mask (30)
 *   147C DP_BRUSH_FRGD_CLR   the fill colour
 *   15C0 CLR_CMP_CNTL, 15C4 CLR_CMP_CLR_SRC, 15CC CLR_CMP_MASK: the
 *        source colour key (a source pixel equal to the colour is skipped)
 *   16C0 DP_CNTL             1 left to right, 2 top to bottom
 *   16CC DP_WRITE_MASK, 16E8 DEFAULT_SC_BOTTOM_RIGHT, 16EC SC_TOP_LEFT,
 *   16F0 SC_BOTTOM_RIGHT     no clipping
 *   342C RB2D_DSTCACHE_CTLSTAT  Fh flushes the 2D cache, bit 31 busy
 * and for the hardware cursor (64x64, monochrome):
 *   0050 CRTC_GEN_CNTL       bit 16 the cursor shown, bits 20-22 its
 *        format (0: monochrome)
 *   0260 CUR_OFFSET          where the image is, bytes into the memory
 *   0264 CUR_HORZ_VERT_POSN  x in bits 16-29, y in 0-11
 *   0268 CUR_HORZ_VERT_OFF   the image's first column and row shown (0)
 *   026C CUR_CLR0, 0270 CUR_CLR1: colours 0 and 1, 00RRGGBBh
 * The image is 64 rows of 16 bytes: 8 bytes of AND mask, then 8 of XOR
 * mask, the leftmost pixel in bit 7 of the first byte, as a Windows
 * cursor (AND 0: colour XOR; AND 1: transparent, or inverted if XOR).
 * Offsets in the registers are in 1 KiB units and pitches in 64 bytes,
 * so a rectangle is given as (x, y) from the 1 KiB boundary below it;
 * pitches that are not a multiple of 64 bytes go to the CPU. Copies
 * without a key are done as bytes (8 bpp, any depth, 24 bpp too); the
 * engine has no 24-bit fills. QEMU has no colour compare: accel.c's check
 * at start-up finds that and leaves keyed copies to the CPU.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "gdi.h"
#pragma GCC optimize("Os")

#define CRTC_GEN_CNTL       0x0050
#define CUR_OFFSET          0x0260
#define CUR_HORZ_VERT_POSN  0x0264
#define CUR_HORZ_VERT_OFF   0x0268
#define CUR_CLR0            0x026C
#define CUR_CLR1            0x0270
#define RBBM_STATUS         0x0E40
#define SRC_PITCH_OFFSET    0x1428
#define DST_PITCH_OFFSET    0x142C
#define SRC_Y_X             0x1434
#define DST_Y_X             0x1438
#define DST_HEIGHT_WIDTH    0x143C
#define DP_GUI_MASTER_CNTL  0x146C
#define DP_BRUSH_FRGD_CLR   0x147C
#define CLR_CMP_CNTL        0x15C0
#define CLR_CMP_CLR_SRC     0x15C4
#define CLR_CMP_MASK        0x15CC
#define DP_CNTL             0x16C0
#define DP_WRITE_MASK       0x16CC
#define DEFAULT_SC_BOTTOM_RIGHT 0x16E8
#define SC_TOP_LEFT         0x16EC
#define SC_BOTTOM_RIGHT     0x16F0
#define RB2D_DSTCACHE_CTLSTAT 0x342C

#define GMC_PITCH_OFFSET    0x00000003u     /* source and destination from the registers */
#define GMC_BRUSH_SOLID     0x000000D0u
#define GMC_BRUSH_NONE      0x000000F0u
#define GMC_SRC_COLOR       0x00003000u
#define GMC_SRC_MEMORY      0x02000000u
#define GMC_CLR_CMP_DIS     0x10000000u
#define GMC_WR_MSK_DIS      0x40000000u
#define ROP3_SRCCOPY        0x00CC0000u
#define ROP3_PATCOPY        0x00F00000u

static volatile u32 *mmio;          /* in the shared arena: every process */
static int flushed;                 /* the 2D cache was flushed since the last blit */

static u32 rd(u32 r) { return mmio[r / 4]; }
static void wr(u32 r, u32 v) { mmio[r / 4] = v; }

static void fifo(u32 n)
{
    for (int i = 0; i < 1000000 && (rd(RBBM_STATUS) & 0x7F) < n; i++)
        ;
}

static int r_busy(void)
{
    if (rd(RBBM_STATUS) & 0x80000000u)
        return 1;
    if (!flushed) {
        wr(RB2D_DSTCACHE_CTLSTAT, 0xF);
        flushed = 1;
    }
    return (rd(RB2D_DSTCACHE_CTLSTAT) & 0x80000000u) != 0;
}

static const u8 dtype[5] = { 0, 2, 4, 0, 6 };

/* a rectangle at off as the engine wants it: pitch and 1 KiB offset, (x, y) in pixels */
static int place(DWORD off, DWORD pitch, int bypp, u32 *po, u32 *yx)
{
    if (pitch & 63 || pitch > 255 * 64)
        return 0;
    u32 base = off & ~1023u, rem = off - base, x = rem % pitch, y = rem / pitch;
    if (x % (u32)bypp)
        return 0;
    x /= (u32)bypp;
    *po = pitch / 64 << 22 | base >> 10;
    *yx = y << 16 | x;
    return 1;
}

static void scissors(void)
{
    fifo(4);
    wr(DEFAULT_SC_BOTTOM_RIGHT, 0x1FFF1FFFu);
    wr(SC_TOP_LEFT, 0);
    wr(SC_BOTTOM_RIGHT, 0x1FFF1FFFu);
    wr(DP_WRITE_MASK, 0xFFFFFFFFu);
}

static BOOL r_fill(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color)
{
    u32 po, yx;
    if (!dtype[bypp] || !place(off, pitch, bypp, &po, &yx) || (yx & 0xFFFF) + (u32)w > 0x3FFF ||
        (yx >> 16) + (u32)h > 0x3FFF)
        return FALSE;
    fifo(6);
    wr(DP_GUI_MASTER_CNTL, GMC_PITCH_OFFSET | GMC_BRUSH_SOLID | (u32)dtype[bypp] << 8 | GMC_SRC_COLOR |
       ROP3_PATCOPY | GMC_SRC_MEMORY | GMC_CLR_CMP_DIS | GMC_WR_MSK_DIS);
    wr(DP_BRUSH_FRGD_CLR, color);
    wr(DP_CNTL, 3);
    wr(DST_PITCH_OFFSET, po);
    wr(DST_Y_X, yx);
    wr(DST_HEIGHT_WIDTH, (u32)h << 16 | (u32)w);
    flushed = 0;
    return TRUE;
}

static BOOL r_copy(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h,
                   DWORD flags, DWORD key)
{
    int keyed = (flags & W98RW_ACCEL_SRCKEY) != 0;
    if (!keyed) {                       /* bytes: any depth */
        w *= bypp;
        bypp = 1;
    } else if (!dtype[bypp])
        return FALSE;
    u32 dpo, dyx, spo, syx;
    if (!place(doff, dpitch, bypp, &dpo, &dyx) || !place(soff, spitch, bypp, &spo, &syx))
        return FALSE;
    u32 dx = dyx & 0xFFFF, dy = dyx >> 16, sx = syx & 0xFFFF, sy = syx >> 16;
    if (dx + (u32)w > 0x3FFF || sx + (u32)w > 0x3FFF || dy + (u32)h > 0x3FFF || sy + (u32)h > 0x3FFF)
        return FALSE;
    u32 dir = 3;
    /* overlapping, with the destination after the source: from the last pixel */
    if (doff > soff && doff <= soff + (DWORD)(h - 1) * spitch + (DWORD)(w * bypp)) {
        dir = 0;
        dx += (u32)w - 1; dy += (u32)h - 1;
        sx += (u32)w - 1; sy += (u32)h - 1;
    }
    fifo(11);
    if (keyed) {
        wr(CLR_CMP_CNTL, 0x01000004u);  /* source pixels equal to the colour are not drawn */
        wr(CLR_CMP_CLR_SRC, key);
        wr(CLR_CMP_MASK, 0xFFFFFFFFu);
    }
    wr(DP_GUI_MASTER_CNTL, GMC_PITCH_OFFSET | GMC_BRUSH_NONE | (u32)dtype[bypp] << 8 | GMC_SRC_COLOR |
       ROP3_SRCCOPY | GMC_SRC_MEMORY | (keyed ? 0 : GMC_CLR_CMP_DIS) | GMC_WR_MSK_DIS);
    wr(DP_CNTL, dir);
    wr(SRC_PITCH_OFFSET, spo);
    wr(DST_PITCH_OFFSET, dpo);
    wr(SRC_Y_X, sy << 16 | sx);
    wr(DST_Y_X, dy << 16 | dx);
    wr(DST_HEIGHT_WIDTH, (u32)h << 16 | (u32)w);
    flushed = 0;
    return TRUE;
}

static u32 cur_at;

static void r_cur_load(u8 *img, const u8 *andm, const u8 *xorm)
{
    for (int y = 0; y < 64; y++)
        for (int i = 0; i < 8; i++) {
            int in = y < 32 && i < 4;
            img[y * 16 + i] = in ? andm[y * 4 + i] : 0xFF;
            img[y * 16 + 8 + i] = in ? xorm[y * 4 + i] : 0;
        }
    wr(CUR_CLR0, 0);
    wr(CUR_CLR1, 0xFFFFFF);
    wr(CUR_OFFSET, cur_at);
    wr(CUR_HORZ_VERT_OFF, 0);
}

static int r_cur_set(int x, int y, int show)
{
    wr(CUR_HORZ_VERT_POSN, (u32)x << 16 | (u32)y);
    u32 g = rd(CRTC_GEN_CNTL) & ~0x00710000u;
    wr(CRTC_GEN_CNTL, g | (show ? 0x00010000u : 0));
    return 1;
}

int radeon_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o)
{
    if (p->vendor != 0x1002)
        return 0;
    const char *name;
    switch (p->device) {
    case 0x5144: case 0x5145: case 0x5146: case 0x5147: name = "ATI Radeon (R100)"; break;
    case 0x5159: case 0x515A: name = "ATI Radeon 7000 (RV100)"; break;
    case 0x4C59: case 0x4C5A: name = "ATI Radeon Mobility M6"; break;
    case 0x5157: case 0x5158: name = "ATI Radeon 7500 (RV200)"; break;
    case 0x4C57: case 0x4C58: name = "ATI Radeon Mobility M7"; break;
    default: return 0;
    }
    u32 vram = vbe_vram_bytes(), regs = p->bar[2] & ~0xFu;
    if (vram < 65536 || !regs || (p->bar[2] & 1))
        return 0;
    mmio = (volatile u32 *)kdrv_map(regs, 0x4000, 0);
    if (!mmio)
        return 0;
    strncpy_(a->name, name, sizeof a->name);
    scissors();
    a->fill_bpp = 0x16;             /* 8, 16, 32 bpp */
    a->copy_bpp = 0x1E;
    a->srckey_bpp = 0x16;
    a->max_wbytes = 0x3FFF;
    a->max_h = 0x3FFF;
    a->max_pitch = 255 * 64;
    /* QEMU refuses a blit whose next row would pass the end of the memory:
     * the top 16 KiB (the widest pitch) go to the CPU */
    a->vram_size = vram - 16384;
    /* the cursor in those 16 KiB, or below what GDI32 maps */
    cur_at = (vram < VBE_MAP_MAX ? vram : VBE_MAP_MAX) - 16384;
    o->cur_off = cur_at;
    o->cur_load = r_cur_load;
    o->cur_set = r_cur_set;
    o->fill = r_fill;
    o->copy = r_copy;
    o->busy = r_busy;
    return 1;
}
