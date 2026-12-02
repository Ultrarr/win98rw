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
 * And for the video overlay (OV0), as X.org's driver up to 6.14
 * (radeon_video.c, MIT) sets it up, a description of the hardware:
 *   0008 CLOCK_CNTL_INDEX, 000C CLOCK_CNTL_DATA: PLL register 08h
 *        VCLK_ECP_CNTL, bits 8-9 the ECP clock divider the scaler's
 *        horizontal step is counted in (read only; dummy reads after the
 *        index for the RV200, a pause after the data for the RV100)
 *   0148 MC_FB_LOCATION      bits 0-15: where the memory starts, in 64 KiB
 *   0400 OV0_Y_X_START, 0404 OV0_Y_X_END: the screen rectangle, x + 8 in
 *        bits 0-11, y in 16-27 (twice y on a double-scanned mode), the
 *        end exclusive
 *   0410 OV0_REG_LOAD_CNTL   1 locks the registers (8 reads back when
 *        locked), 0 lets the scaler take them at the next frame
 *   0420 OV0_SCALE_CNTL      bit 30 on, 31 reset, 8-11 the format (Bh
 *        YUY2, Ch UYVY), 12 adaptive deinterlace, 15 smart switch, 16-22
 *        burst, 24 double buffer
 *   0424 OV0_V_INC           source rows per screen row, 12.20
 *   0428 OV0_P1_V_ACCUM_INIT, 042C P23_V_ACCUM_INIT, 0488 P1_H_ACCUM_INIT,
 *        048C P23_H_ACCUM_INIT: where the filters start
 *   0430 OV0_P1_BLANK_LINES_AT_TOP  source rows - 1 in bits 16-27
 *   043C OV0_BASE_ADDR       the memory's start, 4 MiB aligned
 *   0440-0454 OV0_VID_BUF0-5_BASE_ADRS  the picture, bytes from the base
 *   0460, 0464 OV0_VID_BUF_PITCH0/1_VALUE  bytes per row
 *   0480 OV0_H_INC           source pixels per screen pixel, 4.12, scaled
 *        by 2^ECP divider: luma in bits 0-15, chroma / 2 in 16-31
 *   0484 OV0_STEP_BY         bits 0-2 luma, 8-10 chroma: 1, or 2 and up
 *        to skip pixels (each halves the H_INC)
 *   0494-049C OV0_P1/P2/P3_X_START_END  the first source pixel in bits
 *        16-27, the last in 0-11 (chroma: halves)
 *   04A0 OV0_FILTER_CNTL 0, 04B0-04C0 OV0_FOUR_TAP_COEF_0-4: the filter
 *   04EC, 04F0 OV0_GRAPHICS_KEY_CLR_LOW/HIGH, 00RRGGBBh (8 bits each)
 *   04F4 OV0_KEY_CNTL        20h: where the screen is the key, 10h: all
 *   0D20-0D34 OV0_LIN_TRANS_A-F  YUV to RGB, 0D40-0D54 the gamma: 1.0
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
#define CLOCK_CNTL_INDEX    0x0008
#define CLOCK_CNTL_DATA     0x000C
#define MC_FB_LOCATION      0x0148
#define OV0_Y_X_START       0x0400
#define OV0_Y_X_END         0x0404
#define OV0_EXCLUSIVE_HORZ  0x0408
#define OV0_REG_LOAD_CNTL   0x0410
#define OV0_SCALE_CNTL      0x0420
#define OV0_V_INC           0x0424
#define OV0_P1_V_ACCUM_INIT 0x0428
#define OV0_P23_V_ACCUM_INIT 0x042C
#define OV0_P1_BLANK_LINES_AT_TOP  0x0430
#define OV0_P23_BLANK_LINES_AT_TOP 0x0434
#define OV0_BASE_ADDR       0x043C
#define OV0_VID_BUF0_BASE_ADRS 0x0440    /* to BUF5 at 0454 */
#define OV0_VID_BUF_PITCH0_VALUE 0x0460
#define OV0_VID_BUF_PITCH1_VALUE 0x0464
#define OV0_AUTO_FLIP_CNTL  0x0470
#define OV0_H_INC           0x0480
#define OV0_STEP_BY         0x0484
#define OV0_P1_H_ACCUM_INIT 0x0488
#define OV0_P23_H_ACCUM_INIT 0x048C
#define OV0_P1_X_START_END  0x0494
#define OV0_P2_X_START_END  0x0498
#define OV0_P3_X_START_END  0x049C
#define OV0_FILTER_CNTL     0x04A0
#define OV0_FOUR_TAP_COEF_0 0x04B0
#define OV0_GRAPHICS_KEY_CLR_LOW  0x04EC
#define OV0_GRAPHICS_KEY_CLR_HIGH 0x04F0
#define OV0_KEY_CNTL        0x04F4
#define OV0_TEST            0x04F8
#define OV0_LIN_TRANS_A     0x0D20
#define OV0_GAMMA_000_00F   0x0D40
#define VCLK_ECP_CNTL       0x08        /* PLL */

#define GMC_PITCH_OFFSET    0x00000003u     /* source and destination from the registers */
#define GMC_BRUSH_SOLID     0x000000D0u
#define GMC_BRUSH_NONE      0x000000F0u
#define GMC_SRC_COLOR       0x00003000u
#define GMC_SRC_MEMORY      0x02000000u
#define GMC_CLR_CMP_DIS     0x10000000u
#define GMC_WR_MSK_DIS      0x40000000u
#define ROP3_SRCCOPY        0x00CC0000u
#define ROP3_PATCOPY        0x00F00000u

#ifndef CHIP_HOST                   /* chiptest models the overlay's register lock */
#define chip_written(r) ((void)0)
#endif

static volatile u32 *mmio;          /* in the shared arena: every process */
static int flushed;                 /* the 2D cache was flushed since the last blit */
static int r100;                    /* the first Radeon: its own YUV matrix */

static u32 rd(u32 r) { return mmio[r / 4]; }
static void wr(u32 r, u32 v) { mmio[r / 4] = v; chip_written(r); }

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

/* ------------------------------------------------- the overlay */

/* the filter for shrinking, from X.org's table (rows for 0.50, 0.55, ...
 * 1.00 screen pixels per source pixel; below 0.50 the same as 0.50) */
static const signed char taps[11][5][4] = {
    { {7, 16, 9, 0}, {7, 16, 9, 0}, {5, 15, 11, 1}, {4, 15, 12, 1}, {3, 13, 13, 3} },
    { {7, 18, 7, 0}, {6, 17, 9, 0}, {4, 17, 11, 0}, {3, 15, 13, 1}, {1, 15, 15, 1} },
    { {7, 18, 8, -1}, {6, 17, 10, -1}, {4, 17, 11, 0}, {2, 17, 13, 0}, {1, 15, 15, 1} },
    { {7, 18, 8, -1}, {6, 17, 10, -1}, {4, 17, 12, -1}, {2, 17, 13, 0}, {0, 16, 16, 0} },
    { {7, 20, 7, -2}, {5, 20, 9, -2}, {3, 19, 12, -2}, {1, 18, 14, -1}, {0, 16, 16, 0} },
    { {6, 22, 6, -2}, {4, 21, 9, -2}, {1, 21, 12, -2}, {0, 19, 15, -2}, {-1, 17, 17, -1} },
    { {5, 23, 5, -1}, {3, 23, 8, -2}, {0, 23, 12, -3}, {-1, 21, 15, -3}, {-2, 18, 18, -2} },
    { {4, 25, 4, -1}, {1, 25, 8, -2}, {0, 23, 11, -2}, {-2, 22, 15, -3}, {-3, 19, 19, -3} },
    { {3, 26, 3, 0}, {0, 26, 7, -1}, {-2, 25, 11, -2}, {-3, 23, 15, -3}, {-3, 19, 19, -3} },
    { {1, 30, 1, 0}, {-1, 28, 5, 0}, {-3, 26, 10, -1}, {-3, 23, 14, -2}, {-3, 19, 19, -3} },
    { {0, 32, 0, 0}, {-2, 29, 5, 0}, {-3, 27, 9, -1}, {-4, 24, 14, -2}, {-3, 19, 19, -3} },
};

static int ovl_on, ecp;

/* the overlay's registers go through the command FIFO too */
static void wrf(u32 r, u32 v)
{
    fifo(1);
    wr(r, v);
}

static u32 pll(u32 i)
{
    ((volatile u8 *)mmio)[CLOCK_CNTL_INDEX] = (u8)(i & 0x3F);
    (void)rd(CLOCK_CNTL_DATA);      /* the RV200's PLL reads need these */
    (void)rd(CRTC_GEN_CNTL);
    u32 v = rd(CLOCK_CNTL_DATA);
    Sleep(5);                       /* the RV100 can hang on the next access without */
    return v;
}

/* once, before the first picture: the scaler's other registers as
 * X.org's driver resets them (gamma 1.0, BT.601) */
static void ovl_reset(void)
{
    static const u32 lin[2][6] = {
        { 0x12A20000u, 0x198A190Eu, 0x12A2F9DAu, 0xF2FE0442u, 0x12A22046u, 0x175F },
        { 0x12A00000u, 0x1990190Eu, 0x12A0F9C0u, 0xF3000442u, 0x12A02040u, 0x175F },
    };
    static const u32 gamma[6] = { 0x01000000u, 0x01000020u, 0x01000040u, 0x01000080u, 0x01000100u, 0x01000100u };
    wrf(OV0_SCALE_CNTL, 0x80000000u);
    wrf(OV0_AUTO_FLIP_CNTL, 0);
    wrf(OV0_EXCLUSIVE_HORZ, 0);
    wrf(OV0_FILTER_CNTL, 0);
    wrf(OV0_TEST, 0);
    for (int i = 0; i < 6; i++) {
        wrf(OV0_LIN_TRANS_A + 4 * (u32)i, lin[r100][i]);
        wrf(OV0_GAMMA_000_00F + 4 * (u32)i, gamma[i]);
    }
    wrf(OV0_SCALE_CNTL, 0);
}

static int r_ovl_set(const struct w98rw_ovl *o)
{
    static int reset;
    if (!o) {
        wrf(OV0_SCALE_CNTL, 0);
        ovl_on = 0;
        return 1;
    }
    /* the source from the 16 bytes below it: the pixels before it skipped */
    u32 left = (o->off & 15) / 2, off = o->off & ~15u;
    if (o->bpp < 15 || (o->pitch & 15) || (u32)o->sw + left > 1536 || o->sh > 2048)
        return 0;
    if (!reset) {
        ovl_reset();
        reset = 1;
    }
    if (!ovl_on)                    /* a new mode may have a new divider */
        ecp = (int)(pll(VCLK_ECP_CNTL) >> 8 & 3);
    u32 crtc = rd(CRTC_GEN_CNTL);
    int ymul = crtc & 1 ? 2 : 1, vshift = 20 + (crtc & 2 ? 1 : 0) - (crtc & 1 ? 1 : 0);
    /* horizontal: halve the step and skip pixels while it is 2 or more */
    u32 h = 1u << (12 + ecp), step = 1;
    while (((u64)h * o->hscale >> 16) >= 2u << 12 && step < 4) {
        step++;
        h >>= 1;
    }
    u32 hinc = (u32)((u64)h * o->hscale >> 16);
    if (hinc >= 2u << 12 || !hinc)
        return 0;
    u32 vinc = (u32)((u64)o->vscale << (vshift - 16));
    /* the filter for the step left after skipping (1000: one to one) */
    u32 dsr = (1000u << 12) / hinc;
    int ts = dsr >= 1000 ? 10 : dsr < 500 ? 0 : (int)(dsr - 500) / 50;
    u32 tmp = (left << 16 & 0x3FFFF) + 0x28000 + (hinc << 3);
    u32 p1h = (tmp << 4 & 0x000F8000u) | (tmp << 12 & 0xF0000000u);
    tmp = (left << 15 & 0x1FFFF) + 0x28000 + (hinc << 2);
    u32 p23h = (tmp << 4 & 0x000F8000u) | (tmp << 12 & 0x70000000u);
    u32 p1v = (0x18000u << 4 & 0x03FF8000u) | 3;
    u32 fb = (rd(MC_FB_LOCATION) & 0xFFFF) << 16, base = fb & ~0x3FFFFFu;
    off += fb - base;
    u32 k = o->key, r, g, b;
    if (o->bpp == 15) { r = (k >> 10 & 31) << 3; g = (k >> 5 & 31) << 3; b = (k & 31) << 3; }
    else if (o->bpp == 16) { r = (k >> 11 & 31) << 3; g = (k >> 5 & 63) << 2; b = (k & 31) << 3; }
    else { r = k >> 16 & 255; g = k >> 8 & 255; b = k & 255; }
    u32 key = r << 16 | g << 8 | b;

    wrf(OV0_REG_LOAD_CNTL, 1);
    for (int i = 0; i < 1000000 && !(rd(OV0_REG_LOAD_CNTL) & 8); i++)
        ;
    wrf(OV0_H_INC, hinc | (hinc >> 1) << 16);
    wrf(OV0_STEP_BY, step | step << 8);
    wrf(OV0_Y_X_START, ((u32)o->dx + 8) | (u32)o->dy * (u32)ymul << 16);
    wrf(OV0_Y_X_END, ((u32)(o->dx + o->dw) + 8) | (u32)(o->dy + o->dh) * (u32)ymul << 16);
    for (int i = 0; i < 5; i++) {
        const signed char *c = taps[ts][i];
        wrf(OV0_FOUR_TAP_COEF_0 + 4 * (u32)i, ((u32)c[0] & 0xF) | ((u32)c[1] & 0x7F) << 8 |
           ((u32)c[2] & 0x7F) << 16 | ((u32)c[3] & 0xF) << 24);
    }
    wrf(OV0_V_INC, vinc);
    wrf(OV0_P1_BLANK_LINES_AT_TOP, 0xFFF | (u32)(o->sh - 1) << 16);
    wrf(OV0_P23_BLANK_LINES_AT_TOP, 0x7FF);
    wrf(OV0_VID_BUF_PITCH0_VALUE, o->pitch);
    wrf(OV0_VID_BUF_PITCH1_VALUE, o->pitch);
    wrf(OV0_P1_X_START_END, ((u32)o->sw + left - 1) | left << 16);
    u32 uvw = ((u32)o->sw + 1) / 2, luv = left / 2;
    wrf(OV0_P2_X_START_END, (uvw + luv - 1) | luv << 16);
    wrf(OV0_P3_X_START_END, (uvw + luv - 1) | luv << 16);
    wrf(OV0_BASE_ADDR, base);
    for (u32 i = 0; i < 6; i++)
        wrf(OV0_VID_BUF0_BASE_ADRS + 4 * i, off);
    wrf(OV0_P1_V_ACCUM_INIT, p1v);
    wrf(OV0_P1_H_ACCUM_INIT, p1h);
    wrf(OV0_P23_V_ACCUM_INIT, 0);
    wrf(OV0_P23_H_ACCUM_INIT, p23h);
    wrf(OV0_GRAPHICS_KEY_CLR_LOW, key);
    wrf(OV0_GRAPHICS_KEY_CLR_HIGH, 0xFF000000u | key);
    wrf(OV0_KEY_CNTL, o->flags & W98RW_OVL_KEY ? 0x20 : 0x10);
    wrf(OV0_SCALE_CNTL, 0x41009000u | 0x7Fu << 16 | (o->fourcc == W98RW_FOURCC_UYVY ? 0xC00u : 0xB00u));
    wrf(OV0_REG_LOAD_CNTL, 0);
    ovl_on = 1;
    return 1;
}

int radeon_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o)
{
    if (p->vendor != 0x1002)
        return 0;
    const char *name;
    switch (p->device) {
    case 0x5144: case 0x5145: case 0x5146: case 0x5147: name = "ATI Radeon (R100)"; r100 = 1; break;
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
    /* the overlay, if its registers hold what is written (QEMU has none) */
    u32 was = rd(OV0_VID_BUF_PITCH0_VALUE);
    wr(OV0_VID_BUF_PITCH0_VALUE, 0x1230);
    if (rd(OV0_VID_BUF_PITCH0_VALUE) == 0x1230) {
        o->ovl_set = r_ovl_set;
        a->ovl_fourcc[0] = W98RW_FOURCC_YUY2;
        a->ovl_fourcc[1] = W98RW_FOURCC_UYVY;
        a->ovl_nfourcc = 2;
        a->ovl_min_stretch = 250;
        a->ovl_max_stretch = 16000;
        a->ovl_max_w = 1528;       /* 1536 from the 16 bytes below the picture */
        a->ovl_align = 2;
        a->ovl_nokey = 1;
    }
    wr(OV0_VID_BUF_PITCH0_VALUE, was);
    return 1;
}
