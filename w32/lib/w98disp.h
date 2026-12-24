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
#define W98RW_MODE_BANK  8      /* VBE window A at A0000h, linear shadow */
#define W98RW_MODE_DRIVER 16    /* the hosted display driver sets it (ReEnable); pitch and masks are its guess */
#define W98RW_MODE_OTHERDRV 32  /* listed in the registry for another driver (VGA.DRV): needs a restart */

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
#define W98RW_DISP_SHADOW 4     /* fb is system memory: W98RW_DispUpdate shows a part of it (Mode X or banked VBE) */
#define W98RW_DISP_GDI   8      /* GDI draws on the screen in this mode too: windows show over it */
#define W98RW_DISP_DRIVER 16    /* fb belongs to the enabled Win16 display driver */
#define W98RW_DISP_BANKED 32    /* ... and is banked video memory that VFlatD makes linear (DIBENGINE BANKEDVRAM) */
struct w98rw_disp {
    int w, h, bpp, pitch;
    DWORD rmask, gmask, bmask;
    BYTE *fb;                   /* the visible page (display start 0) */
    DWORD vram_size;            /* bytes from fb on that the card has */
    DWORD flags;                /* W98RW_DISP_* */
};

/* GDI32 exports:
 *   int  W98RW_DispModes(struct w98rw_mode *out, int max)    how many modes; copies up to max
 *   int  W98RW_DispDriverModes(struct w98rw_mode *out, int max)
 *        the hosted display driver's desktop modes (registry MODES the
 *        driver validates), -1 without such a driver
 *   int  W98RW_DispValidate(int w, int h, int bpp)  the driver's ValidateMode:
 *        0 yes, 1-4 no, -1 no driver or export
 *   BOOL W98RW_DispInfo(struct w98rw_disp *d)                 the current mode
 *   BOOL W98RW_DispSetMode(const struct w98rw_mode *m, struct w98rw_disp *d)
 *        takes the display for DirectDraw and sets m; m NULL gives it back to
 *        GDI (then USER32's W98RW_UserScreenRestored repaints the desktop)
 *   BOOL W98RW_DispSetStart(DWORD offset)                     display start, bytes from fb
 *   void W98RW_DispSetPalette(int first, int n, const PALETTEENTRY *e)
 *        GDI's system palette and the DAC (only the DAC behind a shadow)
 *   void W98RW_DispSetDac(int first, int n, const PALETTEENTRY *e)
 *        exclusive 8-bit colours, DAC only. NULL restores GDI's colours
 *        when GDI draws on the screen.
 *   void W98RW_DispUpdate(const RECT *r)        W98RW_DISP_SHADOW: copies r (NULL: all)
 *        of the linear fb to the screen
 */
typedef int (WINAPI *W98RW_DISPMODES)(struct w98rw_mode *, int);
typedef int (WINAPI *W98RW_DISPVALIDATE)(int, int, int);
typedef BOOL (WINAPI *W98RW_DISPINFO)(struct w98rw_disp *);
typedef BOOL (WINAPI *W98RW_DISPSETMODE)(const struct w98rw_mode *, struct w98rw_disp *);
typedef BOOL (WINAPI *W98RW_DISPSETSTART)(DWORD);
typedef void (WINAPI *W98RW_DISPSETPALETTE)(int, int, const PALETTEENTRY *);
typedef void (WINAPI *W98RW_DISPSETDAC)(int, int, const PALETTEENTRY *);
typedef void (WINAPI *W98RW_DISPUPDATE)(const RECT *);
/* A NULL ramp on a read tests support in the current driver mode. */
typedef BOOL (WINAPI *W98RW_DISPGAMMA)(BOOL set, void *ramp);
/* around what DirectDraw reads or draws by itself: the software pointer is
 * off the rectangle (NULL: the screen) until each call Off has its On */
typedef void (WINAPI *W98RW_DISPPOINTEROFF)(const RECT *);
typedef void (WINAPI *W98RW_DISPPOINTERON)(void);

/* The chip's 2D accelerator (DX-5, w32/gdi32/accel.c): GDI32 drives it for
 * its own drawing, and DDRAW.DLL's chip driver (w32/ddraw/hal.c) for Blt.
 * Offsets and pitches are bytes in the card's memory; bypp is bytes per
 * pixel (1 to 4); fill_bpp, copy_bpp and srckey_bpp have bit bypp set for
 * each pixel size the chip does. The calls serialise the users (all
 * processes share GDI32) and return FALSE for what the chip cannot do;
 * the caller then draws with the CPU after sync. A copy may overlap
 * (the chip picks the direction). Nothing waits for the blitter to finish
 * except sync, so the CPU must call sync before it touches the card's
 * memory. */
#define W98RW_ACCEL_SRCKEY 1    /* copy: leave the destination where the source is key */
struct w98rw_ovl;
struct w98rw_accel {
    DWORD size;
    char name[40];              /* the chip, for logs and GetDeviceIdentifier */
    WORD vendor, device;        /* PCI ids */
    BYTE *vram;                 /* the card's memory, the same mapping as the modes' frame buffers */
    DWORD vram_size;            /* bytes the blitter reaches */
    DWORD fill_bpp, copy_bpp, srckey_bpp;
    DWORD max_wbytes, max_h, max_pitch;
    BOOL (WINAPI *fill)(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color);
    BOOL (WINAPI *copy)(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h,
                        DWORD flags, DWORD key);
    BOOL (WINAPI *busy)(void);
    void (WINAPI *sync)(void);
    /* the chip's video overlay, NULL without one (overlay below) */
    BOOL (WINAPI *overlay)(const struct w98rw_ovl *o);
    DWORD ovl_fourcc[2], ovl_nfourcc;   /* the formats it shows */
    DWORD ovl_min_stretch, ovl_max_stretch;     /* screen pixels per 1000 source pixels */
    DWORD ovl_max_w;                    /* the widest source, pixels */
    DWORD ovl_align;                    /* of the source's offset and pitch, bytes */
    DWORD ovl_nokey;                    /* TRUE: it can show without a colour key */
};
/* overlay(o) shows a YUV 4:2:2 picture from the card's memory scaled onto
 * the screen (o NULL: hides it); what the chip shows, inside the screen,
 * already clipped by the caller. FALSE: the chip cannot show it so (the
 * mode, the size). */
#define W98RW_OVL_KEY 1         /* only where the screen has the colour key */
#define W98RW_FOURCC_YUY2 0x32595559u
#define W98RW_FOURCC_UYVY 0x59565955u
struct w98rw_ovl {
    DWORD off, pitch;           /* the first source pixel shown (an even one), bytes a row */
    DWORD fourcc;
    int sw, sh;                 /* the source pixels shown */
    int dx, dy, dw, dh;         /* the screen rectangle they cover */
    DWORD hscale, vscale;       /* source pixels per screen pixel, 16.16 */
    DWORD flags, key;           /* W98RW_OVL_KEY; the key as a screen pixel */
    int bpp;                    /* the screen's bits a pixel */
};
/* GDI32 export: const struct w98rw_accel *W98RW_DispAccel(void), NULL
 * when there is no chip driver (or a Windows 98 display driver has the
 * screen, W98RW_DISPLAY) */
typedef const struct w98rw_accel *(WINAPI *W98RW_DISPACCEL)(void);
#endif
