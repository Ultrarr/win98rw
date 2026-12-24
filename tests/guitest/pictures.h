/* SPDX-License-Identifier: GPL-2.0-or-later
 * How a control looks, every pixel, as text for a record (records.h). The
 * colours of the system are set to ones of the 20 that each palette has,
 * none of them another one's opposite. The file that includes this has a
 * letter for each in PAINTED; a small letter is an inverted colour. */
#ifndef PICTURES_H
#define PICTURES_H

static const struct paint { char c; int index; COLORREF set; } paints[] = { PAINTED };
enum { PAINTS = sizeof paints / sizeof paints[0] };
static DWORD seen_as[2][PAINTS];            /* on this screen, and inverted there */

static void read_pixels(HDC dc, HBITMAP bm, int cx, int cy, DWORD *bits)
{
    BITMAPINFO bi;
    zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = cx;
    bi.bmiHeader.biHeight = -cy;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    GetDIBits(dc, bm, 0, (UINT)cy, bits, &bi, DIB_RGB_COLORS);
}

static void set_paints(COLORREF light, COLORREF track)
{
    int index[PAINTS];
    COLORREF c[PAINTS];
    for (int i = 0; i < PAINTS; i++) {
        index[i] = paints[i].index;
        c[i] = index[i] == COLOR_BTNHIGHLIGHT ? light : index[i] == COLOR_SCROLLBAR ? track : paints[i].set;
    }
    SetSysColors(PAINTS, index, c);
    pump();
    HDC dc = GetDC(NULL), mem = CreateCompatibleDC(dc);
    for (int i = 0; i < 2 * PAINTS; i++) {
        HBITMAP bm = CreateCompatibleBitmap(dc, 1, 1);
        HGDIOBJ old = SelectObject(mem, bm);
        SetPixel(mem, 0, 0, c[i % PAINTS]);
        if (i >= PAINTS)
            PatBlt(mem, 0, 0, 1, 1, DSTINVERT);
        SelectObject(mem, old);
        read_pixels(dc, bm, 1, 1, &seen_as[i / PAINTS][i % PAINTS]);
        DeleteObject(bm);
    }
    DeleteDC(mem);
    ReleaseDC(NULL, dc);
}

static char paint_of(DWORD c)
{
    for (int i = 0; i < 2 * PAINTS; i++)
        if (!((seen_as[i / PAINTS][i % PAINTS] ^ c) & 0xFFFFFF))
            return (char)(paints[i % PAINTS].c + (i < PAINTS ? 0 : 'a' - 'A'));
    return '?';
}

/* The rows from top to bottom, each after a "/": runs of a colour with
 * their length, two colours in turn as "PU~length"; "=" is the row above
 * again, "-" the one above that. */
static void picture(HWND h, const RECT *bar)
{
    enum { MOST = 100 };
    static char row[3][MOST];
    static DWORD bits[MOST * MOST];
    int cx = bar->right - bar->left, cy = bar->bottom - bar->top, same = 0;
    char last = 0;
    RECT w;
    GetWindowRect(h, &w);
    HDC dc = GetWindowDC(h), mem = CreateCompatibleDC(dc);
    HBITMAP bm = CreateCompatibleBitmap(dc, cx, cy);
    HGDIOBJ old = SelectObject(mem, bm);
    BitBlt(mem, 0, 0, cx, cy, dc, bar->left - w.left, bar->top - w.top, SRCCOPY);
    SelectObject(mem, old);
    read_pixels(dc, bm, cx, cy, bits);
    DeleteObject(bm);
    DeleteDC(mem);
    ReleaseDC(h, dc);
    for (int y = 0; y <= cy; y++) {
        char *r = row[y % 3], how = 0;
        if (y < cy) {
            for (int x = 0; x < cx; x++)
                r[x] = paint_of(bits[y * cx + x]);
            for (int back = 2; back; back--) {
                int x = 0;
                while (y >= back && x < cx && r[x] == row[(y + 3 - back) % 3][x])
                    x++;
                if (x == cx)
                    how = back == 1 ? '=' : '-';
            }
        }
        if (same && how != last) {
            char t[2] = { last, 0 };
            put(t);
            if (same > 1)
                P1("%d", same);
            same = 0;
        }
        last = how;
        if (how) {
            same++;
            continue;
        }
        put(y < cy ? "/" : "");
        for (int x = 0, n; y < cy && x < cx; x += n) {
            char t[4] = { r[x], 0, 0, 0 };
            for (n = 1; x + n < cx && r[x + n] == r[x]; n++)
                ;
            if (n == 1) {
                while (x + n < cx && r[x + n] != r[x + n - 1] && (n < 2 || r[x + n] == r[x + n - 2]))
                    n++;
                if (n > 3)
                    t[1] = r[x + 1], t[2] = '~';
                else
                    n = 1;
            }
            put(t);
            if (n > 1)
                P1("%d", n);
        }
    }
}

#endif
