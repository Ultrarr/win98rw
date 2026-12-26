/* Whether the 16-bit pixels of a screen are 5-6-5, for the video DLLs: with
 * frames in the screen's own pixels GDI only copies.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef SCREEN565_H
#define SCREEN565_H
#include "mini.h"

/* the masks of such a bitmap (BI_BITFIELDS) */
static const DWORD masks_565[3] = { 0xF800, 0x7E0, 0x1F };

/* dc: a display DC of 16 bits, or NULL for the screen. Seen from a green
 * pixel in a bitmap of its kind. */
static inline int is_565(HDC dc)
{
    WORD green = 0;
    HDC s = dc ? dc : GetDC(NULL), m = CreateCompatibleDC(s);
    HBITMAP b = CreateCompatibleBitmap(s, 1, 1);
    if (m && b) {
        HGDIOBJ old = SelectObject(m, b);
        SetPixel(m, 0, 0, RGB(0, 255, 0));
        SelectObject(m, old);
        GetBitmapBits(b, sizeof green, &green);
    }
    if (b)
        DeleteObject(b);
    if (m)
        DeleteDC(m);
    if (!dc)
        ReleaseDC(NULL, s);
    return green == 0x7E0;
}
#endif
