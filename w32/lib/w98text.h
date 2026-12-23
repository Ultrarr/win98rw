/* What USER32's DrawText asks GDI32 about a DC in one call: the font's
 * size and the widths of its characters. Our own interface, not a Windows
 * one (GDI32's W98RW_GdiTextInfo and W98RW_GdiTextLine, w32/gdi32/draw/text.inc).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef W98TEXT_H
#define W98TEXT_H

struct w98rw_text {
    int height, ascent, lead, ave;      /* as in TEXTMETRIC, logical units */
    int mapped;                         /* not MM_TEXT */
    int table;                          /* a string is as wide as its characters and extra for each */
    int extra;                          /* SetTextCharacterExtra, not negative with table */
    int line;                           /* W98RW_GdiTextLine draws what a pen would */
    unsigned char adv[256];             /* with table: the widths, 0: ask GetCharWidth32 */
};

#endif
