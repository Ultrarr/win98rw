/* GDI32.DLL for win98rw: the display driver's calls that drv.c makes for
 * drvbmp.c. A bitmap in video memory is an object of the driver's.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#define ENGINE_MAX 4                /* what the DIB engine did so often is not asked for any more in this mode */

extern const u32 src_rops[16];       /* the dwords of the operations of source and screen, by the code's low digit; 0: none */
int drv_devbits(void);              /* the driver keeps bitmaps in video memory, in this mode */
int drv_ddraw_ends(void);           /* no program uses DirectDraw any more: the driver hears of it once */
u32 drv_map(void *p, u32 len);      /* a far pointer to memory; 0: none */
void drv_unmap(u32 p16);
u32 drv_bitmap(int w, int h, u32 out);      /* RealizeObject: the size, 0 or 80000000h: refused; out 0: only asks */
void drv_unbitmap(u32 p16);
u32 drv_dev16(const struct surf *s);        /* the driver's object of a surface on_chip */
u8 *drv_bits(const u8 *hdr, int row, int h, int *pitch);     /* its pixels if they are in video memory, or NULL */
int drv_from(const struct surf *d, u32 src16, const RECT *to, int sx, int sy, u32 rop);  /* BitBlt; 0: the engine did it */
