/* SPDX-License-Identifier: GPL-2.0-or-later
 * How combo boxes look: every pixel of the frame, the field and the button
 * of each kind at many heights and widths, at rest, disabled, with the
 * focus, dropped, and while the button is pressed and the mouse goes away
 * and comes back. The items have no text, so no font matters. GUITEST
 * compares a checksum of the records of a group with the one of Windows 98
 * SE. COMBOLK.EXE (ALONE) is only this, for Windows 98 too, where
 * GUITEST does not load, and prints the records.
 * docs/cleanroom/combo-boxes.md has the rules. */
#define WINVER 0x0400                   /* the NONCLIENTMETRICS of Windows 98 */
#include "guitest.h"
#ifdef ALONE
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 294
#include "records.h"

#define PAINTED \
    { 'P', COLOR_BTNFACE, RGB(192, 192, 192) },   { 'U', COLOR_BTNHIGHLIGHT, 0 }, \
    { 'Q', COLOR_BTNSHADOW, RGB(0, 128, 0) },     { 'V', COLOR_3DDKSHADOW, RGB(128, 0, 128) }, \
    { 'L', COLOR_3DLIGHT, RGB(128, 0, 0) },       { 'S', COLOR_BTNTEXT, RGB(255, 0, 0) }, \
    { 'B', COLOR_SCROLLBAR, 0 },                  { 'W', COLOR_WINDOW, RGB(192, 220, 192) }, \
    { 'F', COLOR_WINDOWFRAME, RGB(166, 202, 240) }, { 'H', COLOR_HIGHLIGHT, RGB(0, 0, 255) }, \
    { 'X', COLOR_WINDOWTEXT, RGB(255, 0, 255) },  { 'G', COLOR_GRAYTEXT, RGB(0, 128, 128) }, \
    { 'T', COLOR_HIGHLIGHTTEXT, RGB(128, 128, 128) },
#include "pictures.h"

static HWND parent, combo;
static int asked;                       /* the last WM_CTLCOLOR of the combo box itself */

static LRESULT CALLBACK parent_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m >= WM_CTLCOLORMSGBOX && m <= WM_CTLCOLORSTATIC && (HWND)l == combo)
        asked = (int)m;
    return DefWindowProcA(h, m, w, l);
}

/* Only what is painted at once counts while the button is pressed: the
 * list that comes makes Windows tell where the real mouse is. */
static void look(const char *when)
{
    COMBOBOXINFO i;
    RECT r;
    UpdateWindow(combo);
    zero(&i, sizeof i);
    i.cbSize = sizeof i;
    GetComboBoxInfo(combo, &i);
    HideCaret(i.hwndItem);
    GetWindowRect(combo, &r);
    put(when);
    P2(" %s%x ", SendMessageA(combo, CB_GETDROPPEDSTATE, 0, 0) ? "down " : "", i.stateButton);
    picture(combo, &r);
    ShowCaret(i.hwndItem);
}

static void mouse(UINT m, int x, int y) { SendMessageA(combo, m, m == WM_LBUTTONUP ? 0 : MK_LBUTTON, MAKELPARAM(x, y)); }

enum { STATES = 1, INTO_LIST = 2 };         /* what is done with it, else it is only looked at */

static void looks(DWORD style, DWORD ex, int cx, int high, int what)
{
    RECT r;
    combo = CreateWindowExA(ex, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | WS_VSCROLL | style, 10, 10, cx, 120, parent, (HMENU)5,
                            GetModuleHandleA(NULL), NULL);
    SendMessageA(combo, CB_SETITEMHEIGHT, (WPARAM)-1, high);
    for (int i = 0; i < 4; i++)
        SendMessageA(combo, CB_ADDSTRING, 0, (LPARAM)"");
    SendMessageA(combo, CB_SETCURSEL, 1, 0);
    P4("kind %d ex %x wide %d field %d:", style & 3, ex, cx, high);
    GetClientRect(combo, &r);
    P2(" %dx%d", r.right, r.bottom);
    const int x = r.right - 6, y = r.bottom / 2;
    if (ex || style & WS_BORDER)
        P2(" styles %x %x", GetWindowLongA(combo, GWL_STYLE), GetWindowLongA(combo, GWL_EXSTYLE));
    pump();
    look(" rest");
    P1(" by %x", asked);
    if (what & STATES) {
        EnableWindow(combo, FALSE);
        look(" disabled");
        P1(" by %x", asked);
        EnableWindow(combo, TRUE);
        SetFocus(combo);
        look(" focus");
        mouse(WM_LBUTTONDOWN, x, y);
        look(" pressed");
        mouse(WM_MOUSEMOVE, -15, y);
        look(" away");
        mouse(WM_MOUSEMOVE, 10, y);
        look(" on the field");
        mouse(WM_MOUSEMOVE, x, y);
        look(" back");
        mouse(WM_LBUTTONUP, x, y);
        look(" up");
        SendMessageA(combo, CB_SHOWDROPDOWN, FALSE, 0);
        look(" closed");
        SendMessageA(combo, CB_SHOWDROPDOWN, TRUE, 0);
        look(" shown");
        SendMessageA(combo, CB_SHOWDROPDOWN, FALSE, 0);
        mouse(WM_LBUTTONDOWN, x, y);
        mouse(WM_MOUSEMOVE, -15, y);
        mouse(WM_LBUTTONUP, -15, y);
        look(" up outside");
        SendMessageA(combo, CB_SHOWDROPDOWN, FALSE, 0);
        mouse(WM_LBUTTONDOWN, x, y);
        look(" pressed again");
        mouse(WM_LBUTTONUP, x, y);
        SetFocus(parent);
        look(" no focus");
        mouse(WM_LBUTTONDOWN, 10, y);
        look(" field pressed");
        mouse(WM_MOUSEMOVE, x, y);
        look(" to the button");
        mouse(WM_LBUTTONUP, x, y);
        SendMessageA(combo, CB_SHOWDROPDOWN, FALSE, 0);
        SetFocus(parent);
    }
    if (what & INTO_LIST) {
        SetFocus(combo);
        mouse(WM_LBUTTONDOWN, x, y);
        mouse(WM_MOUSEMOVE, x - 20, r.bottom + 8);
        look(" in the list");
        mouse(WM_MOUSEMOVE, x, y);
        look(" on the button");
        SendMessageA(combo, CB_SHOWDROPDOWN, FALSE, 0);
        SetFocus(parent);
    }
    end_rec();
    DestroyWindow(combo);
    pump();
}

void test_combolook(void)
{
    static const COLORREF lights[] = { RGB(255, 255, 255), RGB(192, 192, 192) };
    static const DWORD kinds[] = { CBS_SIMPLE, CBS_DROPDOWN, CBS_DROPDOWNLIST };
    static const int high[] = { 5, 8, 10, 13, 14, 15, 16, 17, 20, 25, 40 }, wide[] = { 26, 40 };
    int index[PAINTS];
    COLORREF was[PAINTS];
    NONCLIENTMETRICSA nc, m;
    WNDCLASSA c;
    zero(&c, sizeof c);
    c.lpfnWndProc = parent_proc;
    c.hInstance = GetModuleHandleA(NULL);
    c.hbrBackground = (HBRUSH)(COLOR_GRAYTEXT + 1);
    c.lpszClassName = "LOOKPARENT";
    RegisterClassA(&c);
    parent = CreateWindowExA(WS_EX_TOPMOST, "LOOKPARENT", "", WS_POPUP | WS_VISIBLE, 20, 20, 320, 240, NULL, NULL, c.hInstance, NULL);
    SetForegroundWindow(parent);
    pump();
    SetCursorPos(600, 440);
    pump();
    for (int i = 0; i < PAINTS; i++)
        was[i] = GetSysColor(index[i] = paints[i].index);
    for (int l = 0; l < 2; l++) {
        set_paints(lights[l], RGB(128, 128, 0));
        for (int k = 0; k < 3; k++) {
            for (int i = 0; i < (int)(sizeof high / sizeof high[0]); i++)
                looks(kinds[k], 0, 60, high[i], l && i != 4 ? 0 : STATES | INTO_LIST);
            for (int i = 0; i < (int)(sizeof wide / sizeof wide[0]); i++)
                looks(kinds[k], 0, wide[i], 13, k && !l ? STATES : 0);
        }
    }
    group("kinds, heights and widths", in_font(0xC3D37210));
    for (int k = 0; k < 3; k++) {
        looks(kinds[k], WS_EX_CLIENTEDGE, 60, 13, 0);
        looks(kinds[k], WS_EX_WINDOWEDGE, 60, 13, 0);
        looks(kinds[k] | WS_BORDER, 0, 60, 13, 0);
        looks(kinds[k] | WS_BORDER, WS_EX_CLIENTEDGE, 60, 13, 0);
    }
    group("with a border", in_font(0x8FE92D31));
    for (int k = 0; k < 3; k++) {
        for (int i = 4; i <= 24; i += i < 14 ? 2 : i == 17 ? 2 : 1)     /* 18: see combo-boxes.md */
            looks(kinds[k], 0, i, 13, 0);
        if (kinds[k] != CBS_DROPDOWNLIST)       /* else the focus is a line, with other traces */
            looks(kinds[k], 0, 12, 13, STATES);
    }
    group("narrow", in_font(0x53BC9F5B));
    for (int k = 0; k < 3; k++) {
        static const DWORD edge[] = { WS_EX_STATICEDGE, WS_EX_DLGMODALFRAME, WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE };
        for (int i = 0; i < 3; i++) {
            looks(kinds[k], edge[i], 60, 13, i < 2 ? STATES : 0);
            looks(kinds[k], edge[i], 20, 13, 0);
        }
    }
    group("with a frame", in_font(0x2D408AE7));

    for (int clip = 0; clip < 2; clip++) {      /* what was over it, or the program, spoilt the picture */
        for (int k = 0; k < 3; k++) {
            combo = CreateWindowExA(0, "COMBOBOX", "", WS_CHILD | WS_VISIBLE | kinds[k], 10, 10, 60, 120, parent, (HMENU)5,
                                    GetModuleHandleA(NULL), NULL);
            SendMessageA(combo, CB_SETITEMHEIGHT, (WPARAM)-1, 13);
            P2("kind %d again, clip %d:", kinds[k], clip);
            pump();
            if (clip)
                SetWindowLongA(parent, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN);
            HWND over = CreateWindowExA(WS_EX_TOPMOST, "STATIC", "", WS_POPUP | WS_VISIBLE, 40, 10, 30, 200, NULL, NULL,
                                        GetModuleHandleA(NULL), NULL);
            pump();
            UpdateWindow(over);
            DestroyWindow(over);
            pump();
            UpdateWindow(parent);
            look(" rest");
            HDC dc = GetDC(combo);
            PatBlt(dc, 0, 0, 100, 200, BLACKNESS);
            ReleaseDC(combo, dc);
            InvalidateRect(combo, NULL, TRUE);
            look(" shown");
            end_rec();
            SetWindowLongA(parent, GWL_STYLE, WS_POPUP | WS_VISIBLE);
            DestroyWindow(combo);
            pump();
        }
    }
    group("painted again", in_font(0x1D2D5007));

    zero(&nc, sizeof nc);
    nc.cbSize = sizeof nc;
    SystemParametersInfoA(SPI_GETNONCLIENTMETRICS, sizeof nc, &nc, 0);
    m = nc;
    for (int i = 0; i < 2; i++) {
        m.iScrollWidth = i ? 12 : 24;
        m.iScrollHeight = i ? 22 : 14;
        SystemParametersInfoA(SPI_SETNONCLIENTMETRICS, sizeof m, &m, 0);
        pump();
        for (int k = 1; k < 3; k++)
            for (int n = 10; n <= 30; n += 5)
                looks(kinds[k], 0, 60, n, STATES);
    }
    SystemParametersInfoA(SPI_SETNONCLIENTMETRICS, sizeof nc, &nc, 0);
    pump();
    group("other sizes of the system's bars", 0x817CEA30);
    SetSysColors(PAINTS, index, was);
    DestroyWindow(parent);
    pump();
}

#ifdef ALONE
RECORDS_MAIN("COMBOLK", test_combolook)
#endif
