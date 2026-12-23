/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Where the two 32 KiB windows at A0000h of a banked GD5429 are, in the
 * kernel's hint page (vendor API 31Ch). The kernel writes it when VFlatD
 * moves them (kernel/vflat.h). GDI32 may move them itself while it draws
 * with interrupts off, and puts them back before anybody else can look
 * (w32/gdi32/bankwin.h). */
#ifndef W98RW_BANKWIN_VENDOR_H
#define W98RW_BANKWIN_VENDOR_H
struct w98rw_bankwin {
    unsigned base;                  /* VFlatD's linear range; 0: hands off, the chip is somebody else's */
    unsigned size;                  /* its bytes */
    unsigned mode;                  /* GR0B: with bit 5 GR9 and GR0A count in 16 KiB, else in 4 KiB */
    unsigned at[2];                 /* window n shows the frame buffer from at[n] - 1 on; 0: its pages are gone */
};
#endif
