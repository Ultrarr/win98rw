/* APIPROBE, group icons: what an icon or a cursor made of bitmaps holds,
 * CopyImage, and handles that are none (docs/testing/win32.md, "Icons and
 * pictures").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include "probe.h"

static BYTE some[1024];

static HBITMAP mono(int w, int h) { return CreateBitmap(w, h, 1, 1, some); }

static HBITMAP coloured(int w, int h)
{
    HDC s = GetDC(0), d = CreateCompatibleDC(s);
    HBITMAP b = CreateCompatibleBitmap(s, w, h);
    HGDIOBJ o = SelectObject(d, b);
    PatBlt(d, 0, 0, w, h, WHITENESS);
    PatBlt(d, 0, 0, w / 2, h / 2, BLACKNESS);
    SelectObject(d, o);
    DeleteDC(d);
    ReleaseDC(0, s);
    return b;
}

static HBITMAP dib(int w, int h, int bits)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[256]; } bi;
    void *p;
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = w;
    bi.h.biHeight = h;
    bi.h.biPlanes = 1;
    bi.h.biBitCount = (WORD)bits;
    bi.c[1] = (RGBQUAD){ 255, 255, 255, 0 };
    HBITMAP b = CreateDIBSection(0, (BITMAPINFO *)&bi, DIB_RGB_COLORS, &p, 0, 0);
    if (b)
        memset(p, 0, (size_t)((w * bits + 31) / 32 * 4 * h));   /* Windows 98 does not clear it */
    return b;
}

/* "16x32x1", a bitmap of the desktop's depth as "s", a section with "d",
 * and how many of the pixels are not black (not where that depends on the
 * depth) */
static const char *shape(HBITMAP b, int count)
{
    static char out[4][48];
    static int turn;
    char *to = out[turn++ & 3];
    BITMAP m;
    if (!b)
        return "none";
    if (!GetObjectA(b, sizeof m, &m))
        return "bad";
    HDC s = GetDC(0), d = CreateCompatibleDC(s);
    int lit = 0, screen = GetDeviceCaps(s, BITSPIXEL);
    ReleaseDC(0, s);
    HGDIOBJ o = SelectObject(d, b);
    for (int y = 0; o && y < m.bmHeight; y++)
        for (int x = 0; x < m.bmWidth; x++)
            lit += GetPixel(d, x, y) != 0;
    SelectObject(d, o);
    DeleteDC(d);
    int n = wsprintfA(to, "%ldx%ld", m.bmWidth, m.bmHeight);
    n += m.bmBitsPixel == screen && screen > 1 && !m.bmBits ? wsprintfA(to + n, "xs") : wsprintfA(to + n, "x%d", m.bmBitsPixel);
    n += wsprintfA(to + n, m.bmBits ? "d" : "");
    if (count)
        wsprintfA(to + n, "/%d", lit);
    return to;
}

static void holds(const char *what, HICON h)
{
    ICONINFO i;
    if (!h) {
        say("API icons %s: none", what);
        return;
    }
    memset(&i, 0, sizeof i);
    if (!GetIconInfo(h, &i)) {
        say("API icons %s: no info", what);
        return;
    }
    const char *m = shape(i.hbmMask, 1), *c = shape(i.hbmColor, 1);
    say("API icons %s: icon %d hot %ld,%ld mask %s colour %s", what, i.fIcon, i.xHotspot, i.yHotspot, m, c);
    DeleteObject(i.hbmMask);
    if (i.hbmColor)
        DeleteObject(i.hbmColor);
}

static HICON made(int icon, HBITMAP mask, HBITMAP colour)
{
    ICONINFO i = { icon, 3, 4, mask, colour };
    HICON h = CreateIconIndirect(&i);
    if (mask)
        DeleteObject(mask);
    if (colour)
        DeleteObject(colour);
    return h;
}

void icons(void)
{
    char n[80];
    for (unsigned i = 0; i < sizeof some; i++)
        some[i] = (BYTE)(i * 37 + (i >> 3));
#define HOLDS(call) { HICON h = call; holds(#call, h); if (h) DestroyIcon(h); }
    HOLDS(CreateIcon(0, 16, 16, 1, 1, some, some + 64))
    HOLDS(CreateIcon(0, 32, 32, 1, 1, some, some + 128))
    HOLDS(CreateIcon(0, 17, 9, 1, 1, some, some + 64))
    HOLDS(CreateIcon(0, 0, 0, 1, 1, some, some + 64))
    HOLDS(CreateCursor(0, 5, 6, 32, 32, some, some + 128))
    HOLDS(CreateCursor(0, 5, 6, 16, 16, some, some + 128))
    HOLDS(made(1, mono(16, 32), 0))
    HOLDS(made(1, mono(16, 16), 0))
    HOLDS(made(0, mono(16, 32), 0))
    HOLDS(made(1, mono(16, 16), mono(16, 16)))
    HOLDS(made(1, mono(16, 16), coloured(16, 16)))
    HOLDS(made(0, mono(16, 16), coloured(16, 16)))
    HOLDS(made(1, 0, coloured(16, 16)))
    HOLDS(made(1, mono(16, 16), dib(16, 16, 1)))
#undef HOLDS

    /* CopyImage: a bitmap and an icon, by size and flags */
    static const UINT flags[] = { 0, LR_MONOCHROME, LR_CREATEDIBSECTION, LR_COPYRETURNORG, LR_COPYDELETEORG };
    for (int from = 0; from < 3; from++)
        for (unsigned f = 0; f < sizeof flags / sizeof *flags; f++)
            for (int size = 0; size <= 32; size += 16) {
                if (from == 1 && flags[f] == LR_CREATEDIBSECTION)
                    continue;               /* its depth goes by the desktop's */
                HBITMAP b = from == 0 ? mono(16, 16) : from == 1 ? coloured(16, 16) : dib(16, 16, 24);
                HBITMAP c = CopyImage(b, IMAGE_BITMAP, size, size, flags[f]);
                BITMAP m;
                say("API icons CopyImage %s %x to %d: %s same %d first left %d",
                    from == 0 ? "mono" : from == 1 ? "coloured" : "section", flags[f], size,
                    shape(c, from != 1 || size < 32 || flags[f] == LR_MONOCHROME), c == b,
                    GetObjectA(b, sizeof m, &m) != 0);
                if (c && c != b)
                    DeleteObject(c);
                if (flags[f] != LR_COPYDELETEORG)
                    DeleteObject(b);
            }
    for (unsigned f = 0; f < sizeof flags / sizeof *flags; f++)
        for (int size = 0; size <= 32; size += 16) {
            HICON h = made(1, mono(32, 32), coloured(32, 32)), c = CopyImage(h, IMAGE_ICON, size, size, flags[f]);
            wsprintfA(n, "CopyImage icon %x to %d, same %d", flags[f], size, c == h);
            holds(n, c);
            if (c && c != h)
                DestroyIcon(c);
            if (flags[f] != LR_COPYDELETEORG)
                DestroyIcon(h);
        }

    ICONINFO i;
    CURSORINFO c = { .cbSize = sizeof c };
#define CALL(call) { CLR; long v = (long)(call); const char *e = err(); say("API icons " #call ": %ld %s", v, e); }
    CALL(CopyIcon((HICON)0x1234))
    CALL(GetIconInfo((HICON)0x1234, &i))
    CALL(GetIconInfo(0, &i))
    CALL(DestroyIcon((HICON)0x1234))
    CALL(DestroyCursor((HCURSOR)0x1234))
    CALL(DestroyIcon(0))
    CALL(LoadCursorA(0, (LPCSTR)1))
    CALL(LoadIconA(0, (LPCSTR)1))
    CALL(GetCursorInfo(&c))
    c.cbSize = 3;
    CALL(GetCursorInfo(&c))
    HCURSOR h = CreateCursor(0, 5, 6, 32, 32, some, some + 128), was = SetCursor(h);
    CALL(GetCursor() == h)
    CALL(DestroyCursor(h))
    CALL(GetCursor() == h)
    SetCursor(was);
#undef CALL
}
