/* FreeType's monochrome rasterizer for W98TTF.DLL, with Windows 98's
 * answer for glyphs at an angle (docs/cleanroom/rotated-text.md): the centre
 * of a pixel that lies exactly on an edge belongs to the glyph, but not
 * where that is the left edge of a span and slopes. FreeType counts it in
 * on both sides, and once more by columns. Its sources are not changed:
 * the functions that set a span's pixels get other names as they are
 * compiled, and those here are in their places.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define FT_MAKE_OPTION_SINGLE_OBJECT

int w98ttf_slopes;                      /* the glyph is at an angle (ttf.c) */

struct black_TWorker_;
static void Vertical_Sweep_Span(struct black_TWorker_ *worker, int y, signed long x1, signed long x2);
static void Horizontal_Sweep_Span(struct black_TWorker_ *worker, int y, signed long x1, signed long x2);
/* with arguments these are FreeType's definitions, without them the uses */
#define Vertical_Sweep_Span(...) row_span_ft(__VA_ARGS__)
#define Horizontal_Sweep_Span(...) column_span_ft(__VA_ARGS__)
#include "ftraster.c"
#undef Vertical_Sweep_Span
#undef Horizontal_Sweep_Span

/* the centres of the pixels of row y are at whole numbers of x1 and x2 */
static void Vertical_Sweep_Span(RAS_ARGS Int y, FT_F26Dot6 x1, FT_F26Dot6 x2)
{
    if (w98ttf_slopes && !FRAC(x1) && x2 - x1 >= ras.precision)
        x1++;
    row_span_ft(RAS_VARS y, x1, x2);
}

/* column y: it adds pixels only where an edge meets their centres */
static void Horizontal_Sweep_Span(RAS_ARGS Int y, FT_F26Dot6 x1, FT_F26Dot6 x2)
{
    if (!w98ttf_slopes)
        column_span_ft(RAS_VARS y, x1, x2);
}

#include "ftrend1.c"
