/* GDI32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GDI_H
#define GDI_H
#define _GDI32_
#include "../lib/advreg.h"
#include "../lib/bytes.h"
#include "../../common/vendor/bankwin.h"
#include "../lib/w98disp.h"
#include "../lib/w98text.h"

/* names and settings (names.c) */
int env_is(const char *name, char c);       /* the variable's value starts with c */
int path_join(char *out, unsigned n, const char *dir, const char *file);    /* 0: more than n bytes */
int path_own(char *dir);                    /* GDI32.DLL's directory (MAX_PATH bytes); 0: not known */
int path_ends(const char *path, const char *ext);
HANDLE file_open(const char *path);         /* to read; others may write it */
/* The registry (advreg.h): GDI32's data is every process's, so the
 * functions are looked up for each use. */

/* PALETTEENTRY to RGBQUAD and back, the fourth byte 0: red and blue change places */
static inline u32 swap_rb(const void *e) { return __builtin_bswap32(*(const u32 *)e) >> 8; }
#define pe_quad(e) ((RGBQUAD){ (e).peBlue, (e).peGreen, (e).peRed, 0 })
/* the bytes of a row of a DIB */
static inline int dib_pitch(int w, int bpp) { return (w * bpp + 31) / 32 * 4; }
/* takes e out of a list */
#define LIST_DROP(head, e) do { __typeof__(&(head)) p_ = &(head); \
        while (*p_ && *p_ != (e)) p_ = &(*p_)->next; \
        if (*p_) *p_ = (e)->next; } while (0)
/* the corners of r in order */
static inline void rc_order(RECT *r)
{
    rc_set(r, imin(r->left, r->right), imin(r->top, r->bottom), imax(r->left, r->right), imax(r->top, r->bottom));
}

/* a surface: the screen, a bitmap or a DIB. Pixels are bpp 1, 4, 8, 16
 * (5-5-5, or 5-6-5 with masks), 24 or 32. pal holds the colours of 1/4/8
 * bpp surfaces; the screen and screen-compatible bitmaps share the
 * hardware palette (screen_pal). */
struct surf {
    int w, h, bpp, pitch;
    u8 *bits;               /* top row first; bottom-up DIBs: bits + (h-1)*|pitch| with pitch < 0 */
    int owned;              /* bits allocated by us, 2: in pages of their own */
    int is_screen;          /* the frame buffer itself */
    int pal_is_screen;      /* colours are the hardware palette */
    int npal;
    RGBQUAD pal[256];
    u32 table;              /* pal's number: no other table, nor this one before a change, has it (surf_colors). 0: none,
                             * for a DIB of the program's */
    u32 rmask, gmask, bmask; /* 16/32 bpp */
    int is_dib;             /* a DIB section: GetObject returns DIBSECTION */
    int plain;              /* one bit: a DIB's own two colours, never the DC's */
    int even_green;         /* RGB555 rows to go to RGB565 with the new bit of green 0 (SetDIBits, SetDIBitsToDevice) */
    BITMAPINFOHEADER bih;   /* for DIB sections */
    HANDLE section;
    u32 pal_gen;            /* the screen palette generation of xlat */
    u8 xlat[256];           /* own index -> screen index */
    /* a copy in video memory (drvbmp.c) */
    u32 drawn;              /* goes up whenever the pixels may change */
    u32 want_at;            /* drawn, when */
    int want;               /* so many pixels had been drawn from it since */
    short dev;              /* 1 + the copy's place, 0: none */
    u32 chip;               /* the driver's bitmap that has the pixels, which are in video memory: bits and
                             * pitch are of them there; 0: in our memory. Never the screen's */
    int gain;               /* what they would have saved there of late (drv_weigh) */
};

/* the usual colour masks of a depth: x, a surface or a video mode */
#define SET_MASKS(x, bpp) do { const int b_ = (bpp); \
        (x)->rmask = b_ >= 24 ? 0xFF0000 : b_ == 16 ? 0xF800 : b_ == 15 ? 0x7C00 : 0; \
        (x)->gmask = b_ >= 24 ? 0x00FF00 : b_ == 16 ? 0x07E0 : b_ == 15 ? 0x03E0 : 0; \
        (x)->bmask = b_ >= 24 ? 0x0000FF : b_ >= 15 ? 0x001F : 0; } while (0)
/* a depth the screen can have */
static inline int screen_depth(int bpp) { return bpp == 8 || bpp == 16 || bpp == 24 || bpp == 32; }

/* the display (disp.c) */
extern struct surf screen;
extern RGBQUAD screen_pal[256];
void disp_default_pal(void);
void disp_static_pal(RGBQUAD *q);    /* the desktop's 256 colours */
extern u32 screen_pal_gen;
extern int screen_ready;
extern u8 font16[256 * 16], font8[256 * 8];
void disp_init(void);       /* sets the video mode on first use */
void disp_exit(void);
void disp_set_pal(int first, int n, const RGBQUAD *e);
int screen_index(COLORREF c);   /* nearest hardware palette entry */
void cursor_hide(void);         /* before drawing on the screen */
void cursor_process_end(DWORD pid);
void cursor_update(void);       /* DirectDraw took the display or gave it back */

/* a Windows 98 display driver as the screen (drv.c) */
extern int drv_on;
extern char drv_name[];      /* its file, "" when none was started */
extern int drv_banked;      /* the driver's primary is banked VRAM made linear by VFlatD */
int drv_init(void);
void disp_ask_mode(int w, int h, int bpp); /* the mode the VDD describes to ValidateMode; w 0: the desktop's */
void disp_reg_mode(int on); /* the asked mode in the registry while the driver sets it */
int drv_by_hand(void);       /* W98RW_DISPLAY names a driver */
int drv_reenable(int bpp);
int drv_reenable_mode(int w, int h, int bpp, int resume);
int drv_validate(int w, int h, int bpp);
int drv_can_resume(void);
int drv_set_palette(int first, int n, const RGBQUAD *pal);
int disp_hosted(void);
int disp_driver_modes(const struct w98rw_mode **list);  /* disp.c: -1 none */
BOOL WINAPI W98RW_DispGamma(BOOL set, void *ramp);
int drv_escape(int code, int n, const void *in, int no, void *out);
void disp_moved(void);              /* disp.c: screen.bits has a new address */
void drv_exit(void);
void drv_sync(void);              /* before the CPU touches the screen */
void drv_switch(int on);          /* a full-screen DOS program: off, back on */
/* May the driver draw on s? The CPU does after drv_sync. */
static inline int on_chip(const struct surf *s) { return s->is_screen || s->chip; }
int drv_can(u32 code, int tile); /* ask it for a ROP3 without a source, plain brush (drv_plain) or 8 x 8 (1)? */
/* The kind of a plain brush of the pixel value v, for drv_can. A chip that fills
 * bytes, as the GD5429 at 24 bits, knows greys only there: what it leaves to the
 * engine for other colours must not keep it from them. */
static inline int drv_plain(u32 v)
{
    return screen.bpp == 24 && (v & 0xFFFFFF) != (v & 0xFF) * 0x10101u ? 3 : 0;
}
int drv_can_line(void);           /* does the chip draw lines? */
#define LINE_POINTS 64            /* in one call */
int drv_lines(struct surf *s, const RECT *clip, const POINT *p, int n, u32 v, int rop2);    /* a polyline; 0: draw it yourself */
#define UPRIGHT_MIN 80              /* rows: the least that pays for the call */
int drv_upright(struct surf *s, const RECT *r, u32 v, int rop2);  /* a rectangle one pixel wide as a line; 0: not so */
#define DRV_RECTANGLE 6            /* Output's OS_RECTANGLE and OS_ELLIPSE */
#define DRV_ELLIPSE 7
int drv_can_shape(int kind);
/* one in box: a pen's colour or NULL, a plain brush's or an 8 x 8 one's
 * number and pixels (drv_tile) or neither; 0: draw it yourself */
int drv_shape(struct surf *s, int kind, const RECT *clip, const RECT *box, const u32 *pen, const u32 *solid, u32 look, const u8 *px, int rop2);
int drv_fill(struct surf *s, const RECT *r, u32 v, u32 code);   /* 0: draw it yourself */
extern u32 drv_fills;                  /* the number of the last drv_fill or drv_tile */
int drv_again(const RECT *r, u32 n);   /* it once more, in r; 0: draw it yourself */
int drv_tile_known(u32 look);           /* has the driver a brush for a pattern with this number (struct brush_fill)? */
int drv_tile(const RECT *r, u32 look, const u8 *px, u32 code);  /* px: its pixels, NULL if it is known */
int drv_can_copy(u32 code);     /* ask it for a ROP3 of a surface's pixels and others of the same surface? */
int drv_copy(struct surf *s, int dx, int dy, int sx, int sy, int w, int h, u32 code);   /* 0: draw it yourself */
/* bitmaps in video memory (drvbmp.c) */
struct devbmp;
int drv_can_src(u32 code);        /* ask it for a ROP3 of the source and the screen? */
struct devbmp *drv_cached(struct surf *s, int pixels, u32 code);    /* a copy of s, NULL: none (yet) */
int drv_copied(const struct surf *s);         /* its copy still holds */
struct devbmp *drv_scratch(struct surf **v, int *w, int *h);        /* room for w x h pixels, to be written after drv_sync */
int drv_blt_again(struct surf *s, const RECT *to, int sx, int sy, u32 code);
void drv_dev_blt(struct surf *d, struct devbmp *b, const RECT *to, int sx, int sy, u32 code);
void drv_chip_blt(struct surf *d, struct surf *s, const RECT *to, int sx, int sy, u32 code);  /* both on_chip */
void drv_weigh_(struct surf *s, int gain, int covered);
void drv_leave(struct surf *s);   /* the pixels back to our memory: the CPU has much to do with them */
/* Before an operation on s that is gain bytes' worth of writing over the
 * bus cheaper with the pixels in video memory (less than 0: dearer): they
 * move when it pays. covered: it leaves nothing of what was there. */
#define DRV_READ 13               /* so much dearer than writing it is to read video memory, */
#define DRV_BYTES 4               /* and to write bytes one by one */
static inline void drv_weigh(struct surf *s, int gain, int covered)
{
    if (drv_on && s->owned && !s->is_dib && !s->is_screen)
        drv_weigh_(s, gain, covered);
}
void drv_dev_forget(struct surf *s);
void drv_dev_reset(void);         /* none there any more; while the card still has our mode */
void drv_dev_ddraw(void);         /* this process uses DirectDraw, whose memory it is now */
void drv_dev_mode(void);          /* the driver is about to set a mode */
struct face;
/* our own drivers for the chips' 2D accelerators (accel.c; DX-5) */
extern int accel_on;
extern int screen_away;             /* a full-screen DOS VM has the display (accel.c) */
void accel_init(void);
void accel_sync(void);                       /* before the CPU touches the card's memory */
int accel_fill(const RECT *r, u32 v);        /* a screen rectangle; 0: draw it yourself */
int accel_copy(int dx, int dy, int sx, int sy, int w, int h);   /* screen to screen */
/* Bits given two colours by the chip: h rows of w pixels (bit 7 of a byte
 * is the leftmost), pitch bytes apart, at (x, y) of the screen, at most
 * ACCEL_ROWS_BYTES in all, a row's in whole bytes. clear: only the ones
 * are drawn. 0: draw it yourself */
#define ACCEL_ROWS_BYTES 4088
int accel_expands(int bypp);
int accel_expand(int x, int y, int w, int h, const u8 *rows, int pitch, u32 fg, u32 bg, int clear);
/* the chip's hardware cursor, the 32x32 image in masks as cursor_ops'
 * cur_load takes them, its top left at (x, y); 0: draw it yourself */
int accel_cursor(const u8 *andm, const u8 *xorm, int x, int y, int show);
void accel_cursor_lost(void);                /* a mode was set: load it again */
int accel_set_start(DWORD off);              /* 0: use VBE 4F07 */
struct pci_dev {
    int bus, dev, fn;
    u16 vendor, device;
    u8 rev, irq;
    u32 bar[6];
};
u32 pci_read(int bus, int dev, int fn, int reg);
void pci_write(int bus, int dev, int fn, int reg, u32 v);
/* what a chip file provides: register programming only, called under the
 * lock with rectangles accel.c has checked */
struct accel_ops {
    BOOL (*fill)(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD color);
    BOOL (*copy)(DWORD doff, DWORD dpitch, DWORD soff, DWORD spitch, int bypp, int w, int h, DWORD flags, DWORD key);
    /* optional, with bit n of expand_bpp for n bytes a pixel: draws from
     * bits in the card's memory at src, each row in whole bytes and right
     * behind the one above; clear: the zeros leave what is there */
    u32 expand_bpp;
    BOOL (*expand)(DWORD off, DWORD pitch, int bypp, int w, int h, DWORD src, DWORD fg, DWORD bg, int clear);
    int (*busy)(void);
    void (*ready)(u8 *vram);    /* optional: the memory is mapped now */
    /* optional, a hardware cursor of at least 32x32 pixels, its image in
     * the 1 KiB at cur_off in the card's memory (accel.c keeps the
     * blitter and DirectDraw below it): cur_load writes it there and sets the chip's colours (black, white)
     * and where the image is; masks of 32 rows of 4 bytes, the leftmost
     * pixel in bit 7, as a Windows cursor: AND 1 XOR 0 transparent, 1 1
     * the screen inverted, 0 0 black, 0 1 white; what the chip has past
     * 32x32 is transparent. cur_set: the image's top left (x, y >= 0) and
     * whether it shows; 0 if the chip cannot show it in this mode (GDI
     * draws it then). */
    u32 cur_off;
    void (*cur_load)(u8 *img, const u8 *andm, const u8 *xorm);
    int (*cur_set)(int x, int y, int show);
    /* optional, the video overlay: shows o (accel.c checked that it is in
     * the card's memory and inside the chip's limits it set in the
     * w98rw_accel), NULL hides it; 0 if it cannot show it in this mode */
    int (*ovl_set)(const struct w98rw_ovl *o);
    /* optional, the display start (DirectDraw's flips): the byte offset of
     * the first pixel shown, a multiple of the mode's pitch; 0 if the chip
     * cannot start there (the VBE call is tried then) */
    int (*set_start)(DWORD off);
};
int cirrus_vlb_identify(u32 *linear_segment);
int cirrus_vlb_probe(u32 phys, struct w98rw_accel *a, struct accel_ops *o);
int cirrus_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int radeon_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int mach64_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int ct_vlb_identify(u32 *linear_base);
int ct_vlb_probe(u32 phys, struct w98rw_accel *a, struct accel_ops *o);
int ct_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
int neomagic_probe(const struct pci_dev *p, struct w98rw_accel *a, struct accel_ops *o);
void *kdrv_map(u32 phys, u32 size, u32 cache);   /* device memory (vendor API 40Ch); cache 0 uncached */
void dac_load(int first, int n, const RGBQUAD *pal);
extern int dac_vga;

/* real mode calls and memory (KERNEL32's W98RW_* functions) */
struct rm {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed));
extern int (WINAPI *rm_int)(int, void *);
int vbe_call(struct rm *r);     /* ddi.c: a function of the VESA BIOS; 0: it failed */
void bios_mode(u32 mode);       /* INT 10h, AH 0 */
extern void *(WINAPI *xfer)(WORD *, DWORD *);
extern void *(WINAPI *map_phys)(DWORD, DWORD);

/* the display driver part: video modes for GDI and DirectDraw (ddi.c) */
extern struct w98rw_mode vbe_modes[];
extern int vbe_nmodes;
extern u16 vbe_ver;
extern int dd_follow;           /* ...and GDI draws on the screen in DirectDraw's mode */
int disp_follow(const struct w98rw_mode *k);    /* disp.c: GDI takes DirectDraw's mode k */
void disp_unfollow(void);                       /* disp.c: back to the desktop's mode (not set yet) */
extern int dd_owned;            /* DirectDraw has the display: GDI draws into a shadow */
void vbe_scan(void);
void mode_add(struct w98rw_mode *l, int *n, int most, const struct w98rw_mode *m);  /* into a sorted list, unless it is there */
u32 card_vram(u32 least);       /* the card's memory as far as it can be mapped, but at least so much */
int vbe_set(const struct w98rw_mode *m);
extern int bank_dirty;
void bank_flush(void);
int bank_desktop(void);
const struct w98rw_mode *disp_find(int w, int h, int bpp);   /* disp.c: a desktop mode */
#define VBE_MAP_MAX (64u << 20)   /* the most of the card's memory vbe_map maps */
void accel_vlb_leave(void);
void accel_vlb_banked(void);
u32 accel_vlb_vram(u8 *fb, u32 size);
void accel_vlb_mode(const struct w98rw_mode *m, u8 *fb);
extern const struct w98rw_mode *desk_mode;  /* disp.c: the desktop's VBE mode */
u8 *vbe_map(const struct w98rw_mode *m);
int vbe_mapped_span(u32 phys, u8 *fb, u32 size);
u32 vbe_phys(const struct w98rw_mode *m);
u32 vbe_vram_bytes(void);       /* the card's memory (VBE 4F00h) */
void vbe_set_vram_bytes(u32 n); /* less: a chip driver keeps the end for itself */

/* objects (obj.c) */
enum { O_FREE, O_PEN, O_BRUSH, O_FONT, O_BITMAP, O_PAL, O_RGN, O_DC, O_MEMDC, O_EMF, O_WMF, O_CSPACE };
/* style: PS_SOLID..PS_INSIDEFRAME (and what CreatePen took past them);
 * width: logical, 0 for a cosmetic pen; wy: LOGPEN's lopnWidth.y;
 * ext: ExtCreatePen's type, end cap and join bits */
/* fx, fy: a pen of a metafile that is played, which may be stretched one way:
 * its width and height in 1/16 unit; 0: of another pen */
struct pen { int style, width; COLORREF color; int wy; DWORD ext; int fx, fy; };
/* own: the pattern goes with it; dib: the DIB it was made from, for metafiles */
/* given: what GetObject answers. unfit: a pattern under 8 pixels wide or
 * high, which a DC does not take. bits: a DIB pattern's, 0 for a bitmap's */
struct brush { int style; COLORREF color; HBITMAP pattern; int hatch; int own, unfit, bits; LOGBRUSH given; struct brush_dib *dib; };
struct brush_dib { u32 size, hdr, use; u8 data[]; };     /* hdr: up to the bits; use: DIB_RGB_COLORS... */
/* a raster font: a font resource of a .FON file, or a BIOS character set */
struct face {
    const u8 *fnt, *bios;       /* the font resource; or BIOS glyphs (8 wide, h bytes each) */
    u32 len, file;              /* resource size, the file it is from (font.c) */
    int ver, table, esize;      /* format 200h/300h, character table offset, entry size */
    int h, ascent, ilead, elead, weight, italic, charset, pitchfam, pixw, avgw, maxw, points;
    int first, last, defch, brk;
    int removed;                /* RemoveFontResource */
    char name[LF_FACESIZE];
    struct gtab *gt;            /* font.c: where each of the 256 characters is, made on first use */
    struct ttinst *tt;          /* ttf.c: a TrueType font at one size (fnt and bios NULL) */
    int over;                   /* the most a glyph (TrueType: made so far) reaches past its advance */
    struct big *big;            /* enlarge.c: a raster font enlarged, or made bold or italic (fnt and bios NULL) */
    int under;                  /* TrueType: the most a glyph made so far reaches left of its origin */
    int hang;                   /* tmOverhang: what a string and a character's width have on top of the advances */
    int aspx, aspy;             /* tmDigitizedAspectX and Y */
    int uline, uthick, sline, sthick;   /* TrueType: the first row of the underline and the strikeout, and their rows */
    int large;                  /* its characters do not fit struct gtab: they are drawn in parts (struct shape) */
    int cs, sn;                 /* text at an angle (docs/cleanroom/rotated-text.md): its cosine and sine by 10000; both 0: upright */
    u8 *file_data;              /* what to free when its file goes */
};
/* a face's characters, looked up once: the width of the bits, the advance
 * (the same for raster fonts; a TrueType glyph may reach past it), the
 * rows that have ink (top to bot - 1; equal: none) and the bits (NULL:
 * none). A TrueType face's glyphs are made when a string first needs
 * them (face_prep); W_ASK in w for one that starts left of its origin
 * (tt_cols). */
#define W_ASK 255
struct gtab {
    u8 w[256], adv[256], top[256], bot[256];
    const u8 *bits[256];
    int clean;              /* there are no bits right of a character's columns */
};
/* A glyph of a face at an angle: what gtab.bits points at. The bitmap's
 * rows from the top, (w + 7) / 8 bytes each; its top left corner lies left
 * pixels right of the origin on the baseline and top above it. */
struct tglyph { s16 left, top, w, h; u8 bits[]; };
/* A character of a large face: its place as in struct tglyph, and its
 * bitmap in the same rows if that is kept. If not (NULL), shape_rows makes
 * the part that is drawn. */
struct shape { int adv, left, top, w, h; const u8 *bits; };
static inline int turned(const struct face *f) { return f->cs | f->sn; }
static inline int turn_mul(int v, int t)        /* v pixels by a sine or cosine; a half rounds away from 0 */
{
    if (iabs(v) > 0x7FFFFFFF / 10000 - 1)
        return (int)(((s64)v * t + ((v < 0) != (t < 0) ? -5000 : 5000)) / 10000);
    v *= t;
    return (v < 0 ? v - 5000 : v + 5000) / 10000;
}
struct font { LOGFONTA lf; const struct face *face;
              int sh, sw, sflip; const struct face *sface; };      /* the face for device height sh and width sw (mapping modes) */
void font_init(void);
int font_load_named(const char *name);  /* the fonts added from a file: in the usual folders if name has no path */
int font_is_tt(const char *path);       /* .TTF and .TTC */
void font_enum_lf(ENUMLOGFONTA *e, const struct face *f, int precision, const char *name, const char *full, const char *style);
const struct face *font_match(const LOGFONTA *lf);
int glyph(const struct face *f, u8 c, const u8 **bits);  /* width; bits: columns of 8 pixels, h bytes each */
const struct gtab *face_glyphs(const struct face *f);   /* NULL (a width or height over 255): ask glyph() */
void face_metrics(const struct face *f, const struct font *ft, TEXTMETRICA *tm);
int glyph_adv(const struct face *f, u8 c);              /* the advance of byte c */

/* raster fonts enlarged, bold and italic (enlarge.c) */
const struct face *big_face(const struct face *base, int sx, int sy, int bold, int italic);
const struct gtab *big_table(const struct face *f);     /* face_glyphs of such a face: no bits before big_prep */
void big_prep(const struct face *f, const u8 *s, int n);
int big_adv(const struct face *f, u8 c);                /* the advance in a large one */
void big_rows(const struct face *f, u8 c, int x, int y, int n, int pitch, u8 *to);      /* a part of its bitmap, as tt_shape_rows */
const struct face *big_base(const struct face *f);      /* the font as it is in its file */
void big_drop(const struct face *base);
/* Memory for the characters of one face: taken bit by bit, given back all
 * at once. *bytes counts it for the face, *total for all of its kind. */
struct chunk { struct chunk *next; unsigned used, size; u8 d[]; };
u8 *pool_take(struct chunk **pool, unsigned n, u32 *bytes, u32 *total);
void pool_drop(struct chunk **pool);

/* TrueType fonts (ttf.c) */
void tt_init(void);                                     /* font_init: the Fonts key, W98TTF.DLL */
int tt_add(const char *path);                           /* AddFontResource of a .TTF/.TTC: faces added */
int tt_remove(const char *path);
int tt_has(const char *path);           /* a font of this file is there */
struct ttdesc {                         /* a .TTF file's font, in its own units (fot.c) */
    char family[LF_FACESIZE], style[LF_FACESIZE], full[LF_FULLFACESIZE];
    int upem, ascent, descent, gap, weight, italic, pitchfam, avg, max;
};
int tt_describe(const char *path, struct ttdesc *d);
int fot_font(const char *path, const u8 *d, u32 len, char *out);    /* the font a .FOT file is for */
int tt_system(void);                                    /* TrueType stands in for the system's raster faces */
#define TT_NAMED (-0x7FFFFFFF)
const struct face *tt_match(const LOGFONTA *lf, int *score);   /* NULL: no TrueType font */
int tt_available(void);
int tt_made(const struct face *f, const u8 *s, int n);  /* the glyphs of s are there */
const struct gtab *tt_table(const struct face *f);       /* face_glyphs of a TrueType face */
void tt_prep(const struct face *f, const u8 *s, int n);  /* make the glyphs of s */
static inline void face_prep(const struct face *f, const char *s, int n)
{
    if (f->tt)
        tt_prep(f, (const u8 *)s, n);
}
/* The glyphs of s that are not made yet come into the disk cache; other
 * threads may run meanwhile. Only from an API that the program's own code
 * called (GDI_WAITS), before it has looked at anything it goes on with.
 * 0 if all the glyphs are made already. */
int tt_ahead(const struct face *f, const u8 *s, int n);
#define GDI_WAITS() ((u32)__builtin_return_address(0) < 0xB8000000u)   /* below the shared arena, as K32_WAITS */
/* The timer switches no threads in GDI32. If it found the thread's quantum
 * over (or a thread of a higher priority due) during a call that the
 * program's own code made, the others run as the call's last act: with
 * GDI_TURN at the top of a function, once its result is there and nothing
 * is left to do but return (obj.c). The function must be one of its own
 * (EXPORT_TURN): inlined into another it would take that one's caller for
 * its own. */
extern const volatile u32 *gdi_owed;    /* KERNEL32's W98RW_TurnAddr */
extern const volatile struct w98rw_bankwin *gdi_windows;       /* its W98RW_BankWindows, or NULL */
extern void (WINAPI *k32_turn)(void);   /* W98RW_TakeTurn; both from disp_init */
void gdi_turn(void);
static inline __attribute__((always_inline)) int turn_due(void) { return gdi_owed && *gdi_owed; }
static inline __attribute__((always_inline)) void turn_end(const int *program)
{
    if (*program && turn_due())
        gdi_turn();
}
#define GDI_TURN const int turn_ __attribute__((cleanup(turn_end))) = GDI_WAITS()
#define EXPORT_TURN __attribute__((noinline)) EXPORT
int tt_family(const char *name);        /* it is a TrueType font or stands for one */
int tt_enum(LPCSTR face, int charset, int ex, FONTENUMPROCA fn, LPARAM lp, int *r);
void tt_metrics(const struct face *f, TEXTMETRICA *tm);
DWORD tt_glyph_outline(const struct face *f, UINT ch, UINT fmt, LPGLYPHMETRICS gm, DWORD n, LPVOID buf, const MAT2 *mat);
const struct shape *tt_shape(const struct face *f, u8 ch);       /* a character of a large face, valid until the next */
const u8 *tt_shape_bits(const struct face *f, u8 ch);   /* its whole bitmap, NULL if it is too large to keep */
int tt_shape_rows(const struct face *f, u8 ch, int x, int y, int n, int pitch, u8 *to);  /* else the part of it there; to is all 0 */
int tt_reach(const struct face *f, u8 ch);
int tt_left(const struct face *f, u8 ch);     /* where the ink of a glyph made before starts, not of a large font */
int tt_cols(const struct face *f, u8 ch, int *lead);     /* the columns of a glyph made before, *lead of them left of the origin */
int tt_abc(const struct face *f, UINT ch, ABC *abc);
struct gpal {
    int n;
    PALETTEENTRY e[256];
    /* 15-bit colour -> screen index as realized (32 KiB), 4 KiB of "known" bits,
     * then the last colours of colour tables and the last table (PAL_TABLE_LAST, struct pal_last, obj.c) */
    u8 *map15, *bg_map15;
    /* pal_place (obj.c): where the entries go in the hardware palette */
    u8 mapped, realized;    /* PAL_FRONT, PAL_BEHIND: where RealizePalette met it last */
    int map_nostatic;       /* for these static colours, */
    u32 map_gen;            /* looked at when the hardware palette was this one */
    u8 slot[256], own[256]; /* an entry's place; the entry brings its colour there */
    /* realized in the background: the places it found, on this hardware palette */
    u8 bg_mapped, bg_slot[256];
    u32 bg_gen;
    u32 hw[256];            /* the colours at the places in use */
};
struct dc;
int pal_nostatic(void);         /* SetSystemPaletteUse(SYSPAL_NOSTATIC) is in force */
u32 pal_screen_index(const struct dc *d, COLORREF c);   /* where c lands with d's palette realized; ~0: no own palette */
const u8 *pal_cells(const struct dc *d);
u32 pal_table_index(const struct dc *d, COLORREF c);    /* the same for a colour of a colour table */
void pal_table_indexes(const struct dc *d, struct surf *src, u32 *map);    /* for all pixels of src */
int pal_stays(const struct dc *d, u32 *map);         /* what a stretch of such a bitmap onto itself makes of its indexes; 0: nothing */
void pal_view(const struct dc *d, RGBQUAD *q);        /* the 256 colours of a bitmap like the 8-bit screen in d */
int pal_colors(const struct dc *d, RGBQUAD *q, int most);     /* how many entries its palette has; into q if there are not more */
void pal_words(const struct dc *d, const RGBQUAD *q, int n, int screen, WORD *w);      /* GetDIBits' table with DIB_PAL_COLORS */
void pal_claim(int all);        /* a DirectDraw palette is on the screen, or gone */
struct gobj {
    u8 type, stock;
    u32 pid;                    /* the process it goes with; 0: none (W98RW_GdiShare) */
    u32 serial;                 /* no other object ever had it: a handle used again is another object */
    union {
        struct pen pen;
        struct brush brush;
        struct font font;
        struct surf *bmp;
        struct gpal *pal;
        struct area *rgn;
        struct dc *dc;
        LOGCOLORSPACEA *cspace; /* icm.c */
        void *meta;             /* meta.c: an enhanced or Windows metafile */
    } u;
};
/* objects grow on demand (w32/lib/dyntab.h) up to MAX_OBJ: a handle stays a
 * 16-bit value, as Windows 98's are (obj.c) */
#define MAX_OBJ 15360
extern struct dyntab obj_tab;
#define objs ((struct gobj *)obj_tab.base)
extern int obj_top;                     /* no object from here on was ever used */
struct gobj *obj_get(HGDIOBJ h, int type);   /* NULL if not that type */
HGDIOBJ obj_new(int type);
void obj_free(struct gobj *o);
HGDIOBJ stock(int i);

/* Any number of rectangles (region.c), as a region in bands from top to
 * bottom, but for a DC's eff, which has them in the order of vis. Memory
 * that is all 0 is an empty area too. */
#define AREA_OWN 4
struct area {
    int n, cap;
    RECT *r;                    /* own, or on the heap */
    RECT box;                   /* around them (a polygon's: around its points) */
    RECT own[AREA_OWN];
};
void area_init(struct area *a);
void area_free(struct area *a);
int area_room(struct area *a, int n);                      /* for n rectangles in all; 0: no memory */
int area_put(struct area *a, int l, int t, int r, int b);   /* appended if not empty; 0: no memory */
void area_band(struct area *a, int *above, int *band);      /* the rectangles appended since *band are a whole band */
void area_fit(struct area *a);                              /* box from the rectangles */
void area_rect(struct area *a, int l, int t, int r, int b);
int area_copy(struct area *d, const struct area *s);
void area_off(struct area *a, int dx, int dy);
int area_hit(const struct area *a, int x, int y);
int area_kind(const struct area *a);                        /* NULLREGION... */
int area_combine(struct area *d, const struct area *a, const struct area *b, int mode);     /* mode: RGN_AND..RGN_DIFF */
int area_combine_rect(struct area *d, int l, int t, int r, int b, int mode);
struct area *rgn(HRGN h);                                   /* NULL: not a region */

struct dc {
    HGDIOBJ self;
    struct surf *s;
    HGDIOBJ pen, brush, font, bitmap, pal;
    int pal_bg;                 /* SelectPalette with bForceBackground */
    HBITMAP def_bitmap;
    int org_x, org_y;           /* surface position of device (0,0) */
    int bounds;                 /* SetBoundsRect: BOUNDS_... */
    RECT bounds_rc;             /* device coordinates */
    int vp_x, vp_y, win_x, win_y; /* viewport and window origins */
    int wex, wey, vex, vey;     /* window and viewport extents (SetMapMode) */
    double squeeze;             /* a metafile plays: its picture's width scale by its height scale; else 0 */
    struct font sfont;          /* the selected font at the scaled height (cur_font) */
    int has_clip;
    struct area *meta;          /* SetMetaRgn's region, NULL: none */
    COLORREF text, bk;
    int bkmode, rop2, align, stretch, mapmode, relabs, polyfill;
    int arcdir;                 /* SetArcDirection (0: counterclockwise) */
    struct gpath *path;         /* BeginPath..EndPath (path.c) */
    int path_open;              /* drawing goes into the path */
    POINT cur;
    int brush_x, brush_y;       /* SetBrushOrgEx: for the next brush that is selected */
    int sel_x, sel_y;           /* the selected brush's own */
    int extra;                  /* character extra spacing */
    int jextra, jbreaks;        /* SetTextJustification: device units over so many break characters */
    int jat;                    /* how many of those the texts since then had, modulo jbreaks */
    HWND hwnd;                  /* set by USER32 */
    enum { USER_NOT, USER_LENT, USER_HELD, USER_RESTS } user;   /* a DC of USER32's (W98RW_GdiHoldDC) */
    /* A window DC's visible part follows the windows: USER32 counts every
     * change of their places (vis_gen) and recomputes vis on the DC's next
     * use (W98RW_GdiTrackVis, dc_get) */
    int vis_track, vis_client, vis_has_clip;
    u32 vis_gen;
    u32 over_gen;               /* when over was asked, 0: never */
    int over;                   /* its window lies under one with a picture (gdi_over) */
    RECT vis_clip;              /* screen; BeginPaint's update rectangle */
    FLOAT miter;                /* SetMiterLimit */
    HANDLE cspace;              /* SetColorSpace (NULL: the default one) */
    const char *profile;        /* SetICMProfile (NULL: the default one) */
    int saved;                  /* SaveDC level */
    struct mfrec *mf;           /* meta.c: a metafile DC's recorder */
    enum { REC_NONE, REC_EMF, REC_WMF } rec;    /* a metafile DC: nothing is drawn */
    struct dc *save_next;
    /* the lists stay last: obj.c zeroes and copies a DC only up to here */
    struct rl vis;              /* visible part, surface coordinates */
    struct vis_part *part;      /* vis is only what is inside it, or NULL (W98RW_GdiVisPart) */
    struct area clip;           /* the application's clip region (device coordinates) */
    struct area eff;            /* vis & clip & meta: what drawing may touch */
    struct area bands;          /* line_bands: eff as one region in bands, */
    int bands_kind;             /* if this is not 0 (BANDS_...) */
    u32 eff_gen;                /* goes up when eff is made anew */
};
enum { BANDS_EFF = 1, BANDS_FEW, BANDS_MANY };
enum { BOUNDS_ON = 1, BOUNDS_SET };     /* drawing is added to bounds_rc; there is something in it */
struct vis_part { int n; RECT r[1]; };    /* from the DC's (0,0) */
struct dc *dc_get(HDC h);
void dc_update(struct dc *d);           /* recompute eff */
const struct area *line_bands(struct dc *d);    /* what a line is clipped to (pen.c) */
/* USER32 keeps the picture under a dialog or menu (CS_SAVEBITS): drawing in
 * the windows below makes a part of it untrue, also where the clipping lets
 * nothing through. Every call that draws tells the rectangle it may touch,
 * in surface coordinates (NULL: it does not know), before it looks at eff. */
extern const volatile u32 *gdi_pictures;    /* how many USER32 has; never NULL */
void gdi_over_(struct dc *d, const RECT *r);
void gdi_over_picture(struct dc *d, const RECT *r);
void bounds_add(struct dc *d, const RECT *r);
/* somebody wants to know what is drawn */
static inline int gdi_told(const struct dc *d)
{
    return *gdi_pictures | (u32)(d->bounds & BOUNDS_ON);
}
static inline void gdi_over(struct dc *d, const RECT *r)
{
    if (gdi_told(d))
        gdi_over_(d, r);
}
void gdi_over_points(struct dc *d, const POINT *p, int n);

/* metafile recording (meta.c): the drawing and attribute calls tell a
 * metafile DC's recorder what they were asked, in logical coordinates */
enum {
    MFO_MOVETO, MFO_LINETO, MFO_RECTANGLE, MFO_ELLIPSE, MFO_ROUNDRECT, MFO_ARC, MFO_CHORD,
    MFO_PIE, MFO_ARCTO, MFO_SETPIXEL, MFO_EXTFLOODFILL, MFO_SETBKCOLOR, MFO_SETTEXTCOLOR,
    MFO_SETBKMODE, MFO_SETROP2, MFO_SETTEXTALIGN, MFO_SETPOLYFILLMODE, MFO_SETSTRETCHBLTMODE,
    MFO_SETMAPMODE, MFO_SETMAPPERFLAGS, MFO_SETTEXTCHAREXTRA, MFO_SETTEXTJUSTIFICATION,
    MFO_SETRELABS, MFO_SETWINDOWORG, MFO_SETWINDOWEXT, MFO_SETVIEWPORTORG, MFO_SETVIEWPORTEXT,
    MFO_SCALEWINDOWEXT, MFO_SCALEVIEWPORTEXT, MFO_SETBRUSHORG, MFO_SAVEDC, MFO_RESTOREDC,
    MFO_INTERSECTCLIP, MFO_EXCLUDECLIP, MFO_OFFSETCLIP, MFO_SETMETARGN, MFO_SETARCDIRECTION, MFO_BEGINPATH,
    MFO_ENDPATH, MFO_CLOSEFIGURE, MFO_FLATTENPATH, MFO_WIDENPATH, MFO_ABORTPATH,
    MFO_SELECTCLIPPATH, MFO_FILLPATH, MFO_STROKEANDFILLPATH, MFO_STROKEPATH,
    MFO_REALIZEPALETTE, MFO_POLYLINE, MFO_POLYGON, MFO_POLYLINETO, MFO_POLYBEZIER,
    MFO_POLYBEZIERTO, MFO_SETMITERLIMIT, MFO_OFFSETWINDOWORG, MFO_OFFSETVIEWPORTORG
};
struct mfrec;
void mf_op(struct dc *d, int op, int a0, int a1, int a2, int a3, int a4, int a5, int a6, int a7);
/* A Windows metafile's DC keeps nothing but the records: every call says
 * TRUE after its record and nothing else happens, and the calls that ask
 * for the DC's state fail (docs/cleanroom/metafile-dc.md). */
#define MF_IS_WMF(d) ((d)->rec == REC_WMF)
#define MF_REC(d, call) do { if ((d)->mf) { call; if (MF_IS_WMF(d)) return 1; } } while (0)
#define MF0(d, op) MF_REC(d, mf_op(d, op, 0, 0, 0, 0, 0, 0, 0, 0))
#define MF1(d, op, a) MF_REC(d, mf_op(d, op, (int)(a), 0, 0, 0, 0, 0, 0, 0))
#define MF2(d, op, a, b) MF_REC(d, mf_op(d, op, (int)(a), (int)(b), 0, 0, 0, 0, 0, 0))
#define MF3(d, op, a, b, c) MF_REC(d, mf_op(d, op, (int)(a), (int)(b), (int)(c), 0, 0, 0, 0, 0))
#define MF4(d, op, a, b, c, e) MF_REC(d, mf_op(d, op, (int)(a), (int)(b), (int)(c), (int)(e), 0, 0, 0, 0))
#define MF(d, call) MF_REC(d, call)
void mf_select(struct dc *d, HGDIOBJ h);
void mf_restored(struct dc *d);                 /* RestoreDC gave d the objects it has */
#define MF_TEXTOUT 0x80000000                   /* an ETO_ flag of mf_text: TextOut, not ExtTextOut */
extern struct mfrec *mf_recorders;
void text_steps(struct dc *d, const char *s, UINT n, const INT *dx, INT *to, SIZE *cell);
void mf_deleted(HGDIOBJ h);                     /* an object is gone: recorders forget it */
void mf_poly(struct dc *d, int op, const POINT *p, int n);
void mf_polypoly(struct dc *d, int polygon, const POINT *p, const int *counts, int npoly);
void mf_polydraw(struct dc *d, const POINT *p, const BYTE *t, int n);
void mf_text(struct dc *d, int x, int y, UINT opt, const RECT *rc, const char *s, UINT n, const INT *dx);
void mf_comment(struct dc *d, UINT n, const BYTE *p);
void mf_blt(struct dc *d, int x, int y, int w, int h, HDC hs, int sx, int sy, int sw, int sh, DWORD rop, int how);
enum { MF_PATBLT, MF_BITBLT, MF_STRETCHBLT };   /* how */
void mf_stretchdib(struct dc *d, int x, int y, int w, int h, int sx, int sy, int sw, int sh,
                   const void *bits, const BITMAPINFO *bmi, UINT usage, DWORD rop);
void mf_dibtodev(struct dc *d, int x, int y, int w, int h, int sx, int sy, UINT start, UINT lines,
                 const void *bits, const BITMAPINFO *bmi, UINT usage);
void mf_fill(struct dc *d, const RECT *rc, HBRUSH b);
void mf_rgn(struct dc *d, int op, HRGN r, HBRUSH b, int w, int h);
enum { MF_FILLRGN = 71, MF_FRAMERGN, MF_INVERTRGN, MF_PAINTRGN };       /* op */
void mf_escape(struct dc *d, int code, int n, const void *in);
void mf_cliprgn(struct dc *d, HRGN r, int mode);
void mf_dc_deleted(struct dc *d);
void mf_lose_file(struct gobj *o);      /* it is another process's, which closes the file's handle */
int mf_is_wmf(const struct dc *d);
/* a recorded call that draws through other GDI calls: those are not recorded again */
#define MF_QUIET(d, T, call) __extension__ ({ struct mfrec *mfq_ = (d)->mf; (d)->mf = NULL; \
                                              T mfr_ = (call); (d)->mf = mfq_; mfr_; })

/* drawing (draw.c): coordinates are surface coordinates */
static inline struct pen *cur_pen(struct dc *d)
{
    struct gobj *o = obj_get(d->pen, O_PEN);
    return o ? &o->u.pen : NULL;
}
u32 px_color(struct surf *s, COLORREF c);
COLORREF dc_rgb(const struct dc *d, COLORREF c);        /* c without a PALETTEINDEX, for a surface that is not the 8-bit screen's */
u32 dc_color(struct dc *d, COLORREF c);       /* c as a pixel of d: the palette screen's matching */
int static_index(COLORREF c);
u32 bmp_color(struct surf *dst, COLORREF c, int table);   /* a bitmap's colour c (table: from a colour table) on dst */   /* the static colour Windows 98 takes for an RGB colour */
void surf_colors(struct surf *s);  /* dib.c: after a change of its pal */
void own_forget(void);          /* a surface with a colour table came, went or got other colours */
COLORREF px_rgb(struct surf *s, u32 v);
u32 px_get(struct surf *s, int x, int y);
void px_put(struct surf *s, int x, int y, u32 v);
static inline u32 bpp_mask(int bpp) { return bpp >= 32 ? 0xFFFFFF : bpp == 24 ? 0xFFFFFF : (1u << bpp) - 1; }

/* binary raster operation: code-1 is the truth table, bit (P << 1 | D) */
static inline u32 rop2_apply(int code, u32 p, u32 d)
{
    u32 t = (u32)(code - 1) & 15, r = 0;
    if (t & 1) r |= ~p & ~d;
    if (t & 2) r |= ~p & d;
    if (t & 4) r |= p & ~d;
    if (t & 8) r |= p & d;
    return r;
}
#define ROW_CHUNK 128               /* pixels per call of the row helpers */
void src_pixels(struct surf *s, int sy, int sx, int n, const u32 *map, u32 *out);  /* map: for <= 8 bpp, or NULL */
void conv_pixels(struct surf *dst, struct surf *src, int blt, u32 *v, int n);     /* from more than 8 bpp */
void pal_map(struct surf *dst, struct surf *src, u32 *map);     /* dib.c: src's colour table as pixels of dst */
const u32 *pal_table(struct surf *dst, struct surf *src, u32 *room);    /* the same, where it is kept or in room: until others run (a turn) */
int dib_row(struct surf *dst, u8 *q, struct surf *src, const u8 *p, int n, int get);     /* scale.inc */
int indexed(const struct surf *dst, const struct surf *src);
void index_rows(u8 *q, int dp, int bpp, const struct surf *src, const u8 *p, int sx, int n, int h, const u32 *map);
int blit_shared(const struct surf *dst, const struct surf *src);     /* they have memory in common */
int pal_row(const struct dc *d, u8 *q, const struct surf *src, const u8 *p, int n);
void pal_pixels(const struct dc *d, struct surf *src, u32 *v, int n);       /* the same for pixel values */
void vga_row(u8 *q, const struct surf *src, const u8 *p, int n);       /* to 4 bits, the 16 VGA colours in their usual order */
void px_row_put(struct surf *d, int y, int x, int n, const u32 *v);
void fill_rect(struct dc *d, const RECT *r, u32 v, int rop2);
void fill_rects(struct dc *d, const RECT *rc, int n, u32 v, int rop2);
/* A long picture call in parts. When the others are due (turn_due) the
 * drawing stops between two rows and says so in more; rows counts the
 * destination's rows that are done, from the bottom with up. The call then gives the turn away
 * (part_turn) and starts again from its handles, past those rows: what it
 * had looked up before does not count any more. part_turn answers 0 if a
 * handle no longer names the same object, or a DC has another bitmap: the
 * call ends there, as if that had happened right after it. */
struct part { int rows, more, up; };
int part_turn(struct part *p, HDC dst, HDC src, HBITMAP b);
/* A long call that draws from its own copy of the work (points, edges, the
 * rows still to do) goes on with it after a turn, on what the DC's
 * handle names then: d is looked up again, and the copy, in surface
 * coordinates of the call's start, lies (ox, oy) off if the window moved.
 * draw_turn answers 0, d is NULL and the call ends if the DC or its
 * bitmap is another one, or the screen has another mode. */
struct turns { HDC h; int on, ox, oy; struct dc *d; };
static inline void turns_init(struct turns *t, HDC h, struct dc *d, int program)
{
    t->h = h;
    t->d = d;
    t->on = program && !d->mf;
    t->ox = t->oy = 0;
}
int draw_turn(struct turns *t);
static inline int turns_due(const struct turns *t) { return t && t->on && turn_due(); }
void brush_rect(struct dc *d, const RECT *r, HBRUSH b, DWORD rop, struct part *part);  /* rop: ternary, with D and P */
void shape_rect(struct dc *d, const RECT *r, HBRUSH b);         /* a region's rectangle, PATCOPY */
void blit(struct dc *dd, int dx, int dy, int dw, int dh, struct surf *src, struct dc *sdc,
          int sx, int sy, int sw, int sh, DWORD rop, struct part *part);     /* part: NULL, all at once */
BOOL stretch_blit(struct dc *d, int dx, int dy, int dw, int dh, struct surf *src, struct dc *sdc,
                  int sx, int sy, int sw, int sh, DWORD rop, struct part *part);
/* obj.c: exact scaling for blits and mapping modes */
u32 scale_div(u32 a, u32 b, u32 d, u32 *rem);
int mdiv(int a, int n, int dn);
/* logical to device (relative to the DC's origin), lengths, and back */
static inline int lpx(struct dc *d, int x) { return (d->wex == d->vex ? x - d->win_x : mdiv(x - d->win_x, d->vex, d->wex)) + d->vp_x; }
static inline int lpy(struct dc *d, int y) { return (d->wey == d->vey ? y - d->win_y : mdiv(y - d->win_y, d->vey, d->wey)) + d->vp_y; }
/* draw.c's primitives in surface coordinates, for curve.c */
void gdi_begin(struct dc *d);
void gdi_chip(struct surf *s);      /* instead, before the display driver draws */
/* a brush that repeats after 8 pixels and rows: bit k of made, line[k] is
 * two periods of it from an x that is a multiple of 8, in the surface's rows
 * that are k mod 8 (brush_line) */
struct brush_lines {
    u8 made, line[8][2 * 8 * 4] __attribute__((aligned(4)));
    u32 ink[2];                 /* a one-bit pattern's colours, when made is not 0 */
};
struct brush_fill {
    struct surf *pattern;
    u32 solid;
    int empty, dither;
    int bits;                   /* struct brush's */
    const u8 *gaps;             /* a hatch that leaves the pixels between its lines: its 8 rows, in solid */
    int x, y;                   /* the brush's origin in the DC */
    const u8 *hatch;            /* with dither 8, instead of tile: its 8 rows, in solid on bk */
    u32 bk;
    u32 tile[64];               /* 4x4 (dither 4) or 8x8 (dither 8) */
    u32 look;                   /* the number of what it looks like (brush_look), 0: none */
    struct brush_lines own;     /* when the look has none for it any more */
};
const RECT *gdi_hit(const struct dc *d, const RECT *r, int x, int y);   /* the visible rectangle with the pixel, r if it still is */
void gdi_plot(struct dc *d, int x, int y, u32 v);    /* one pixel, clipped, in the DC's ROP2 */
/* pen.c: lines as Windows 98 draws them, and its polygon fill */
struct stroke {
    struct dc *d;
    struct turns *t;            /* NULL: draws all at once */
    int w, k, opaque, failed;   /* device width; the style counter */
    int chip;                   /* the display driver may be drawing: wait before the CPU does */
    u32 fg, bg, mask;
    u32 keep, flip;             /* a solid pen makes q & keep ^ flip of pixel q */
    struct brush_fill ink;
    int vx0, vy0, vx1, vy1;
    const RECT *r;              /* the visible rectangle the last line was in */
    int nn;                     /* the nib (wide pens) */
    POINT nib[16];
    POINT *pts;                 /* wide: the segments' ends, two each */
    int np, cap_p;
};
int pen_width(struct dc *d, const struct pen *p);
int stroke_begin(struct dc *d, struct stroke *s);   /* 0: nothing to draw */
int stroke_start(struct dc *d, struct stroke *s, const POINT *p, int n);    /* the same; p: the pen goes along them */
int stroke_turn(struct stroke *s);                  /* the others' turn, if it is due; 0: the DC is gone */
int stroke_solid(const struct stroke *s);
int stroke_driver(struct stroke *s, const POINT *p, int n);   /* a polyline by the display driver, all or (0) nothing */
void stroke_seg(struct stroke *s, int x0, int y0, int x1, int y1);
int stroke_segs(struct stroke *s, const POINT *p, int n);
void stroke_end(struct stroke *s);
void stroke_pixel(struct stroke *s, int x, int y);   /* 1-pixel pens */
void stroke_pixels(struct stroke *s, const POINT *p, int n);
void stroke_poly(struct dc *d, const POINT *p, int n, int closed, struct turns *t);
void prepare_brush(struct dc *d, HBRUSH hb, struct brush_fill *f);
void prepare_shape(struct dc *d, HBRUSH hb, struct brush_fill *f);  /* for shapes and regions: a hatch follows the background mode */
void gdi_span(struct dc *d, const struct brush_fill *f, int x0, int x1, int y); /* x1 excluded */
struct span { int x0, x1, y; };
void gdi_spans(struct dc *d, const struct brush_fill *f, const struct span *v, int n);         /* none over another */
POINT *gdi_ell_ring(const RECT *q, int cw, int ch, int *count, const u16 **rows_edge);   /* mem_free it */
void gdi_styled_ring(struct dc *d, int l, int t, int r, int b, int cw, int ch);
double gdi_pseudo(double x, double y);
BOOL gdi_rounded(struct turns *go, int l, int t, int r, int b, int cw, int ch, int inside);  /* inside: without the pen */
void gdi_ring(struct dc *d, int l, int t, int r, int b, int cw, int ch, const struct pen *p, int w);
int area_first(const struct area *a, int y);        /* in bands from top to bottom: the first rectangle that ends below row y */
/* Are eff's rectangles in bands from top to bottom? Then none from clip_first
 * on ends above that row, and all after one that begins too low do so. */
static inline int clip_ordered(const struct dc *d) { return d->vis.n == 1; }
static inline int clip_first(const struct dc *d, int y) { return d->eff.n < 8 || !clip_ordered(d) ? 0 : area_first(&d->eff, y); }
void gdi_vis_box(struct dc *d, int *x0, int *y0, int *x1, int *y1);   /* draw.c: what drawing can touch */
/* path.c: a path, in 1/16 of a device pixel, relative to the DC's origin */
struct gpath {
    int n, cap, lent;           /* lent: p and t are not on the heap */
    POINT *p;
    BYTE *t;                    /* PT_MOVETO / PT_LINETO / PT_BEZIERTO, | PT_CLOSEFIGURE */
};
int gpath_put(struct gpath *g, int x, int y, BYTE t);           /* 0: out of memory */
struct turns;
int widen_figure(struct gpath *g, POINT *p, int n, int closed, int w, int h, DWORD ext, FLOAT miter, struct turns *t);  /* widen.c */
void path_free(struct dc *d);
int path_copy(struct dc *to, const struct dc *from);
int path_add(struct dc *d, const POINT *p, int n, int close);   /* logical points, a new figure */
int path_again(struct dc *d);
int path_lineto(struct dc *d, int x, int y);
/* curve.c */
BOOL gdi_arcto(HDC h, int l, int t, int r, int b, int x1, int y1, int x2, int y2);
BOOL gdi_anglearc(HDC h, int x, int y, DWORD r, FLOAT start, FLOAT sweep);
BOOL gdi_polydraw(HDC h, const POINT *p, const BYTE *t, int n);
static inline double sq_root(double x)
{
    double r;
    __asm__("fsqrt" : "=t"(r) : "0"(x));
    return r;
}
void fill_polys(struct dc *d, const POINT *dev, const INT *counts, int npoly, struct turns *t);  /* surface coordinates */
void fill98(struct dc *d, const POINT *p, const INT *counts, int npoly, int mode, const struct brush_fill *f,
            struct stroke *s, struct turns *t);     /* s: f is this pen's ink, else the DC's brush */
int polygon_area(struct area *a, const POINT *p, const INT *counts, int npoly, int mode);      /* what fill98 fills; 0: no memory */
int gdi_ell_area(struct area *a, int l, int t, int r, int b, int cw, int ch);                  /* what a brush fills; cw < 0: an ellipse */
int gdi_ring_area(struct area *a, const RECT *q, const u16 *edge);
int ellipse_points(struct dc *d, int l, int t, int r, int b, POINT *out, int max);

static inline int lx(struct dc *d, int x) { return lpx(d, x) + d->org_x; }
static inline int ly(struct dc *d, int y) { return lpy(d, y) + d->org_y; }
static inline int lwx(struct dc *d, int w) { return d->wex == d->vex ? w : mdiv(w, d->vex, d->wex); }
static inline int lwy(struct dc *d, int h) { return d->wey == d->vey ? h : mdiv(h, d->vey, d->wey); }
static inline int dpx(struct dc *d, int x) { return (d->wex == d->vex ? x - d->vp_x : mdiv(x - d->vp_x, d->wex, d->vex)) + d->win_x; }
static inline int dpy(struct dc *d, int y) { return (d->wey == d->vey ? y - d->vp_y : mdiv(y - d->vp_y, d->wey, d->vey)) + d->win_y; }
static inline int dwx(struct dc *d, int w) { return d->wex == d->vex ? w : mdiv(w, d->wex, d->vex); }
static inline int dwy(struct dc *d, int h) { return d->wey == d->vey ? h : mdiv(h, d->wey, d->vey); }
/* A font's lengths go to logical units as Windows 98 has them: as the
 * distance of two points, the first at the viewport's (0, 0) */
static inline int twx(struct dc *d, int w) { return d->wex == d->vex ? w : mdiv(w - d->vp_x, d->wex, d->vex) - mdiv(-d->vp_x, d->wex, d->vex); }
static inline int twy(struct dc *d, int h) { return d->wey == d->vey ? h : mdiv(h - d->vp_y, d->wey, d->vey) - mdiv(-d->vp_y, d->wey, d->vey); }
static inline int scaled(struct dc *d) { return d->wex != d->vex || d->wey != d->vey; }
/* a logical rectangle in device units of the surface, ordered */
static __attribute__((noinline, unused)) void lrect_scaled(struct dc *d, RECT *r, int l, int t, int ri, int b)
{
    int L = lx(d, l), T = ly(d, t), R = lx(d, ri), B = ly(d, b);
    r->left = L < R ? L : R; r->right = L < R ? R : L;
    r->top = T < B ? T : B; r->bottom = T < B ? B : T;
}
static inline __attribute__((always_inline)) void lrect(struct dc *d, RECT *r, int l, int t, int ri, int b)
{
    if (scaled(d)) {
        lrect_scaled(d, r, l, t, ri, b);
        return;
    }
    /* MM_TEXT and the like: an offset */
    int ox = d->vp_x - d->win_x + d->org_x, oy = d->vp_y - d->win_y + d->org_y;
    r->left = (l < ri ? l : ri) + ox; r->right = (l < ri ? ri : l) + ox;
    r->top = (t < b ? t : b) + oy; r->bottom = (t < b ? b : t) + oy;
}

/* DIBs (dib.c) */
struct surf *surf_new(int w, int h, int bpp, const RGBQUAD *pal, int npal);
void surf_free(struct surf *s);
int surf_from_bmi(struct surf *s, const BITMAPINFO *bmi, const void *bits, UINT usage, struct dc *d);

/* RLE4 and RLE8 DIBs (compat.c): expanded to an 8-bit BI_RGB copy */
struct rle_dib {
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    u8 *bits;
};
static inline int rle_is(const BITMAPINFO *b)
{
    return b && b->bmiHeader.biSize >= sizeof(BITMAPINFOHEADER) &&
           (b->bmiHeader.biCompression == BI_RLE8 || b->bmiHeader.biCompression == BI_RLE4);
}
int rle_expand(struct rle_dib *r, const BITMAPINFO *bmi, const void *bits, UINT usage);   /* 0: bad */
void rle_free(struct rle_dib *r);
#endif
