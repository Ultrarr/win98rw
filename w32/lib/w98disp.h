/* The display driver interface between our GDI32.DLL and DDRAW.DLL: the
 * video modes of the card, setting one for DirectDraw while GDI steps
 * aside, the display start (page flipping) and the DAC. GDI32 exports the
 * functions (w32/gdi32/ddi.c); DDRAW.DLL's HEL finds them with
 * GetProcAddress. Our own interface, not a Windows one.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98DISP_H
#define W98DISP_H

#define W98RW_MODE_NOVGA 1      /* the DAC is not VGA compatible: VBE 4F09 */
#define W98RW_MODE_13H   2      /* VGA mode 13h at A0000h, 64 KiB, no panning */
#define W98RW_MODE_X     4      /* VGA unchained 256 colours (Mode X): four planes at A0000h */

/* one video mode. bpp is 8, 16, 24 or 32; a 5-5-5 mode is 16 with those
 * masks, as DirectDraw describes it. num: the VBE mode number, 13h for VGA
 * mode 13h. */
struct w98rw_mode {
    WORD w, h, bpp, num;
    DWORD pitch;
    DWORD rmask, gmask, bmask;
    DWORD flags;                /* W98RW_MODE_* */
    DWORD phys;                 /* frame buffer (physical) */
};

/* the mode on the screen now */
#define W98RW_DISP_PAN   1      /* the display start can move (VBE 4F07) */
#define W98RW_DISP_DD    2      /* DirectDraw set it */
#define W98RW_DISP_SHADOW 4     /* fb is system memory: W98RW_DispUpdate shows a part of it (Mode X) */
struct w98rw_disp {
    int w, h, bpp, pitch;
    DWORD rmask, gmask, bmask;
    BYTE *fb;                   /* the visible page (display start 0) */
    DWORD vram_size;            /* bytes from fb on that the card has */
    DWORD flags;                /* W98RW_DISP_* */
};

/* GDI32 exports:
 *   int  W98RW_DispModes(struct w98rw_mode *out, int max)    how many modes; copies up to max
 *   BOOL W98RW_DispInfo(struct w98rw_disp *d)                 the current mode
 *   BOOL W98RW_DispSetMode(const struct w98rw_mode *m, struct w98rw_disp *d)
 *        takes the display for DirectDraw and sets m; m NULL gives it back to
 *        GDI (then USER32's W98RW_UserScreenRestored repaints the desktop)
 *   BOOL W98RW_DispSetStart(DWORD offset)                     display start, bytes from fb
 *   void W98RW_DispSetPalette(int first, int n, const PALETTEENTRY *e)   the DAC
 *   void W98RW_DispUpdate(const RECT *r)        W98RW_DISP_SHADOW: copies r (NULL: all)
 *        of the linear fb to the screen
 */
typedef int (WINAPI *W98RW_DISPMODES)(struct w98rw_mode *, int);
typedef BOOL (WINAPI *W98RW_DISPINFO)(struct w98rw_disp *);
typedef BOOL (WINAPI *W98RW_DISPSETMODE)(const struct w98rw_mode *, struct w98rw_disp *);
typedef BOOL (WINAPI *W98RW_DISPSETSTART)(DWORD);
typedef void (WINAPI *W98RW_DISPSETPALETTE)(int, int, const PALETTEENTRY *);
typedef void (WINAPI *W98RW_DISPUPDATE)(const RECT *);
#endif
