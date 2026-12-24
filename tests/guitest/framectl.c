/* SPDX-License-Identifier: GPL-2.0-or-later
 * What DrawFrameControl draws: each kind with each state at many sizes,
 * pixel by pixel, a letter for each system colour. Every picture makes a
 * record. GUITEST compares a checksum of the records of a group with the
 * one of Windows 98 SE. FRAMECTL.EXE (FRAMECTL_MAIN) is only this, for Windows
 * 98 too, where GUITEST does not load, and prints the records:
 *   <type> <state> <width>x<height>: =<answer> [<rectangle after it>] <rows, with the number of equal pixels>
 * The sizes left out are those where the shapes differ a little from
 * Windows 98's: docs/cleanroom/frame-controls.md. */
#include "guitest.h"
#ifdef FRAMECTL_MAIN
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 283
#include "records.h"

enum { SIDE = 48, AT = 5 };             /* the picture, the control in it */
#define NOTHING 0xFE01FE

static HDC mem;
static DWORD *px;

static char letter(DWORD p)
{
    static const struct { char c, index; } of[] = {
        { 'P', COLOR_BTNFACE }, { 'Q', COLOR_BTNSHADOW }, { 'U', COLOR_BTNHIGHLIGHT }, { 'S', COLOR_BTNTEXT },
        { 'V', COLOR_3DDKSHADOW }, { 'W', COLOR_3DLIGHT }, { 'H', 26 /* COLOR_HOTLIGHT */ },
    };
    if (p == NOTHING)
        return '.';
    for (int i = 0; i < (int)(sizeof of / sizeof of[0]); i++)
        if (GetSysColor(of[i].index) == RGB(p >> 16 & 255, p >> 8 & 255, p & 255))
            return of[i].c;
    return '?';
}

static void pic(UINT type, UINT state, int w, int h)
{
    RECT r;
    for (int i = 0; i < SIDE * SIDE; i++)
        px[i] = NOTHING;
    SetRect(&r, AT, AT, AT + w, AT + h);
    int ok = DrawFrameControl(mem, &r, type, state);
    GdiFlush();
    P4("%d %x %dx%d:", type, state, w, h);
    P1(" =%d", ok);
    P4(" [%d %d %d %d]", r.left - AT, r.top - AT, r.right - AT, r.bottom - AT);
    for (int y = 0; y < SIDE; y++) {
        const DWORD *p = px + y * SIDE;
        int n = 0;
        while (n < SIDE && p[n] == NOTHING)
            n++;
        if (n == SIDE)
            continue;                   /* a row with nothing in it */
        P1(" %d", y - AT);
        for (int x = 0; x < SIDE; x += n) {
            char t[2] = { letter(p[x]), 0 };
            for (n = 1; x + n < SIDE && p[x + n] == p[x]; n++)
                ;
            put(t);
            if (n > 1)
                P1("%d", n);
        }
    }
    end_rec();
}

static void squares(UINT type, UINT state, int from, int to)
{
    for (int n = from; n <= to; n++)
        pic(type, state, n, n);
}

void test_framectl(void)
{
    static const UINT states[] = {
        DFCS_INACTIVE, DFCS_PUSHED, DFCS_CHECKED, DFCS_FLAT, DFCS_MONO, DFCS_TRANSPARENT, DFCS_HOT, DFCS_ADJUSTRECT,
        DFCS_INACTIVE | DFCS_PUSHED, DFCS_INACTIVE | DFCS_CHECKED, DFCS_PUSHED | DFCS_CHECKED, DFCS_INACTIVE | DFCS_HOT,
        DFCS_FLAT | DFCS_MONO, DFCS_FLAT | DFCS_PUSHED, DFCS_MONO | DFCS_CHECKED, DFCS_ADJUSTRECT | DFCS_FLAT,
    };
    enum { STATES = sizeof states / sizeof states[0] };
    BITMAPINFO bi;
    zero(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = SIDE;
    bi.bmiHeader.biHeight = -SIDE;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    mem = CreateCompatibleDC(NULL);
    HBITMAP b = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, (void **)&px, NULL, 0);
    HGDIOBJ old = SelectObject(mem, b);

    for (UINT k = 0; k < 4; k++)
        squares(DFC_CAPTION, k, 11, 36);
    squares(DFC_CAPTION, DFCS_CAPTIONHELP, 8, 17);
    group("title buttons", 0x61443528);
    for (UINT k = 0; k < 4; k++)
        squares(DFC_SCROLL, k, 9, 35);
    squares(DFC_SCROLL, DFCS_SCROLLCOMBOBOX, 9, 35);
    group("scroll buttons", 0xCE526DB3);
    squares(DFC_SCROLL, DFCS_SCROLLSIZEGRIP, 6, 35);
    pic(DFC_SCROLL, DFCS_SCROLLSIZEGRIP, 20, 13);
    pic(DFC_SCROLL, DFCS_SCROLLSIZEGRIP, 13, 20);
    group("size grip", 0x60D0B236);
    squares(DFC_BUTTON, DFCS_BUTTONCHECK | DFCS_CHECKED, 9, 19);
    squares(DFC_BUTTON, DFCS_BUTTON3STATE | DFCS_CHECKED, 9, 19);
    for (UINT k = 1; k < 5; k++)
        for (int n = 12; n <= 16; n += n == 13 ? 3 : 1) {
            pic(DFC_BUTTON, k, n, n);
            pic(DFC_BUTTON, k | DFCS_CHECKED, n, n);
        }
    group("check boxes and radio buttons", 0x4DCA564E);
    squares(DFC_BUTTON, DFCS_BUTTONPUSH, 5, 36);
    squares(DFC_BUTTON, DFCS_BUTTONPUSH | DFCS_CHECKED, 5, 36);
    group("push buttons", 0xDE10B8A7);
    for (UINT k = 0; k < 3; k++)
        squares(DFC_MENU, k, 4, 32);
    for (UINT k = 0; k < 4; k++)
        squares(DFC_POPUPMENU, k, 7, 32);
    squares(DFC_MENU, 8, 6, 32);
    squares(DFC_MENU, 16, 6, 32);
    group("menu signs", 0xDB4AACE8);
    for (UINT t = DFC_CAPTION; t <= DFC_POPUPMENU; t++)
        for (UINT k = 0; k < 32; k++) {
            pic(t, k, 13, 13);
            if (k != 4 || t != DFC_POPUPMENU)
                pic(t, k | DFCS_INACTIVE, 16, 16);
        }
    group("every kind", 0x7EF3D7BC);
    for (UINT t = DFC_CAPTION; t <= DFC_POPUPMENU; t++)
        for (UINT k = 0; k <= 16; k = k < 5 ? k + 1 : k == 5 ? 8 : k * 2)
            for (int i = 0; i < STATES; i++) {
                pic(t, k | states[i], 13, 13);
                if (k == 4 && t == DFC_POPUPMENU)
                    continue;           /* the sign of 13 pixels is the largest that is the same */
                if (t == DFC_BUTTON && k == DFCS_BUTTON3STATE && (states[i] & DFCS_CHECKED))
                    continue;           /* Windows 98 fills some of the ground around such a box */
                pic(t, k | states[i], 20, 16);
                pic(t, k | states[i], 12, 18);
            }
    group("states", 0x41D008CC);
    pic(0, 0, 16, 16);
    pic(6, DFCS_PUSHED | DFCS_ADJUSTRECT, 16, 16);
    group("no such type", 0xBFDCA8D4);

    SelectObject(mem, old);
    DeleteObject(b);
    DeleteDC(mem);
}

#ifdef FRAMECTL_MAIN
RECORDS_MAIN("FRAMECTL", test_framectl)
#endif
