/* W98TTF.DLL, the TrueType rasterizer GDI32 loads when there are TrueType
 * fonts (w32/w98ttf/ttf.c, FreeType inside). GDI32 finds the functions
 * with GetProcAddress. The DLL lives in the shared arena: a face opened by
 * one process is used by all; it opens the font file only for the length
 * of a call (handles belong to one process).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98TTF_H
#define W98TTF_H

/* flags of W98TT_Glyph and W98TT_Outline */
#define W98TT_BOLD      1       /* made up: one pixel wider strokes, one pixel more advance */
#define W98TT_ITALIC    2       /* made up: slanted like an oblique */
#define W98TT_UNHINTED  4       /* no hinting (GGO_UNHINTED) */
#define W98TT_INDEX     8       /* code is a glyph index, not a character */
#define W98TT_SYMBOL    16      /* a byte of the symbol character set (F000h + code) */

/* The ppem of every call: pixels an em, and above them those across where
 * they are others (0: the same) */
#define W98TT_SIZE(ppem, xppem) ((ppem) | (xppem) << 16)
/* made up italic: how far the top of the em leans to the right for its
 * width of w pixels; whole pixels, rounded down */
#define W98TT_LEAN(w) ((w) * 87 >> 8)

/* A glyph drawn at an angle: hinted at size, then its points go through
 * the matrix (16.16, y up: x' = xx x + xy y, y' = yx x + yy y) */
struct w98tt_turn {
    int size;                   /* W98TT_SIZE */
    int xx, xy, yx, yy;
};

/* a glyph as the monochrome rasterizer made it; bits stay valid until
 * the next call */
struct w98tt_glyph {
    int adv;                    /* advance in pixels (hinted) */
    int left, top;              /* bitmap's top left from the origin on the baseline (top: up) */
    int w, h, pitch;            /* bitmap size; pitch bytes a row (> 0: top row first) */
    const unsigned char *bits;  /* 1 bit a pixel, bit 7 leftmost */
    int index;                  /* the glyph index */
    long lin_adv;               /* unhinted advance, 16.16 pixels */
};

/* an outline in 26.6 pixels (y up), as FreeType keeps it: valid until the
 * next call, and the caller may change the points */
struct w98tt_outline {
    int n_contours, n_points;
    short *ends;                /* the last point of each contour */
    long *xy;                   /* x, y of each point */
    char *tags;                 /* bit 0: on the curve; else bit 1: cubic control (never in TrueType) */
    int adv;                    /* advance in pixels */
};

typedef void (WINAPI *w98tt_read_t)(const char *path, DWORD pos, DWORD n);     /* KERNEL32's W98RW_FileAhead */
/* the file's blocks with the glyphs of n characters go through read, which
 * may let others run: the caller holds nothing. Composite glyphs' parts
 * are not looked for. */
typedef void (WINAPI *w98tt_ahead_t)(void *face, int flags, const unsigned short *codes, int n, w98tt_read_t read);
typedef void *(WINAPI *w98tt_open_t)(const char *path, int index);
typedef int (WINAPI *w98tt_glyph_t)(void *face, int ppem, int flags, unsigned code, struct w98tt_glyph *g);
typedef int (WINAPI *w98tt_outline_t)(void *face, int ppem, int flags, unsigned code, struct w98tt_outline *o);
/* the same at an angle, the bitmap or (g NULL) the outline; adv and lin_adv are along the baseline, at t->size */
typedef int (WINAPI *w98tt_turned_t)(void *face, const struct w98tt_turn *t, int flags, unsigned code,
                                     struct w98tt_glyph *g, struct w98tt_outline *o);
/* The same glyph (t NULL: upright, at size) without its bits (g->bits NULL), however large it is */
typedef int (WINAPI *w98tt_shape_t)(void *face, int size, const struct w98tt_turn *t, int flags, unsigned code, struct w98tt_glyph *g);
/* A part of the bitmap of the glyph of the last w98tt_shape_t call, before any other call: h rows of w
 * pixels, the first pixel left and top from the origin as in w98tt_glyph. bits is all 0 before. */
typedef int (WINAPI *w98tt_rows_t)(void *face, int left, int top, int w, int h, int pitch, unsigned char *bits);
typedef void (WINAPI *w98tt_hold_t)(void *face, int on);   /* keep the file open across calls (one process) */
typedef int (WINAPI *w98tt_kern_t)(void *face, int ppem, unsigned left, unsigned right);   /* pixels */
typedef unsigned (WINAPI *w98tt_index_t)(void *face, int flags, unsigned code);   /* the glyph index of a character, 0: none */
#endif
