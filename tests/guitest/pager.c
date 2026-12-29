/* SysPager sizes, buttons and scroll requests against Windows 98 SE.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "guitest.h"
#include <commctrl.h>
#ifdef ALONE
#define RECORDS_ALONE
#endif
#define RECORDS_CHECK 303
#include "records.h"

static int extent, requests;
static LRESULT CALLBACK pager_parent(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NOTIFYFORMAT)
        return NFR_ANSI;
    if (m == WM_NOTIFY) {
        NMHDR *hdr = (NMHDR *)lp;
        if (hdr->code == LVN_ENDLABELEDITA) {
            NMLVDISPINFOA *n = (NMLVDISPINFOA *)hdr;
            if (wp != 34 || hdr->idFrom != 34 || n->item.cchTextMax != 16 ||
                lstrcmpA(n->item.pszText, "input"))
                fail(303, "pager notification input");
            lstrcpyA(n->item.pszText, "reply");
            return 19;
        }
        if (hdr->code == PGN_CALCSIZE) {
            NMPGCALCSIZE *c = (NMPGCALCSIZE *)hdr;
            P4(" calc %d %d %dx%d", hdr->idFrom, c->dwFlag, c->iWidth, c->iHeight);
            if (c->dwFlag == PGF_CALCWIDTH)
                c->iWidth = extent;
            else
                c->iHeight = extent;
        } else if (hdr->code == PGN_SCROLL) {
            NMPGSCROLL *s = (NMPGSCROLL *)hdr;
            P4(" scroll %d %d at %d,%d ", s->iDir, s->iScroll, s->iXpos, s->iYpos);
            put_rect(&s->rcParent);
            s->iScroll = 7;
            requests++;
        }
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

static void geometry(HWND h, HWND child)
{
    RECT r;
    GetClientRect(h, &r);
    put(" client ");
    put_rect(&r);
    GetWindowRect(child, &r);
    MapWindowPoints(NULL, h, (POINT *)&r, 2);
    put(" child ");
    put_rect(&r);
    P4(" pos %d buttons %d %d visible %d", Pager_GetPos(h), Pager_GetButtonState(h, 0),
       Pager_GetButtonState(h, 1), IsWindowVisible(child));
    end_rec();
}

/* WM_NOTIFY has a Unicode payload even on SendMessageA. SE changes
 * the code in place and copies an ANSI parent's reply back to UTF-16. */
static void notify_text(HWND h, HWND child)
{
    WCHAR text[16] = L"input";
    NMLVDISPINFOW n = { .hdr = { child, 34, LVN_ENDLABELEDITW } };
    n.item.mask = LVIF_TEXT;
    n.item.pszText = text;
    n.item.cchTextMax = 16;
    if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&n) != 19 || n.hdr.code != LVN_ENDLABELEDITA ||
        n.item.pszText != text || lstrcmpW(text, L"reply"))
        fail(303, "pager notification text");
}

static void exercise(HWND parent, DWORD style)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    extent = 220;
    HWND h = CreateWindowA(WC_PAGESCROLLERA, "", WS_VISIBLE | WS_CHILD | style,
                           20, 20, 100, 60, parent, (HMENU)99, inst, NULL);
    if (!h)
        fail(303, "create SysPager");
    HWND child = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE, 2, 3, 300, 200, h, (HMENU)34, inst, NULL);
    HWND other = CreateWindowA("STATIC", "", WS_CHILD, 2, 3, 300, 200, h, NULL, inst, NULL);
    if (!child || !other)
        fail(303, "create SysPager children");
    P4("style %d defaults %d %d %d", style, Pager_GetBorder(h), Pager_GetButtonSize(h),
       Pager_GetBkColor(h) == GetSysColor(COLOR_BTNFACE));
    P2(" color %d %d", Pager_SetBkColor(h, RGB(1, 2, 3)) == GetSysColor(COLOR_BTNFACE),
       Pager_GetBkColor(h) == RGB(1, 2, 3));
    Pager_SetChild(h, child);
    geometry(h, child);
    P1("set %d", Pager_SetPos(h, 34));
    geometry(h, child);
    P1("end %d", Pager_SetPos(h, 200));
    geometry(h, child);
    P1("start %d", Pager_SetPos(h, -1));
    geometry(h, child);
    P2("set %d %d", Pager_SetBorder(h, 3), Pager_SetButtonSize(h, 16));
    geometry(h, child);
    Pager_SetPos(h, 20);
    geometry(h, child);
    notify_text(h, child);
    Pager_SetChild(h, other);
    geometry(h, other);
    extent = 41;
    Pager_RecalcSize(h);
    pump();
    geometry(h, other);
    Pager_SetChild(h, NULL);
    DestroyWindow(h);
}

/* Send the same mouse and timer messages without waiting for a physical
 * click or timer tick. The parent overrides the page step with 7 pixels. */
static void buttons(HWND parent, DWORD style)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    extent = 220;
    requests = 0;
    HWND h = CreateWindowA(WC_PAGESCROLLERA, "", WS_VISIBLE | WS_CHILD | style,
                           20, 20, 100, 60, parent, (HMENU)99, inst, NULL);
    HWND child = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE, 0, 0, 100, 60, h, NULL, inst, NULL);
    if (!h || !child)
        fail(303, "create SysPager for scrolling");
    Pager_SetChild(h, child);
    LPARAM point = style & PGS_HORZ ? MAKELPARAM(93, 20) : MAKELPARAM(30, 53);
    POINT saved, screen = { LOWORD(point), HIWORD(point) };
    GetCursorPos(&saved);
    ClientToScreen(h, &screen);
    SetCursorPos(screen.x, screen.y);
    SendMessageA(h, WM_MOUSEMOVE, 0, point);
    P2(" hover %d %d", Pager_GetButtonState(h, 1), GetCapture() == h);
    SendMessageA(h, WM_LBUTTONDOWN, MK_LBUTTON, point);
    geometry(h, child);
    SendMessageA(h, WM_TIMER, 1, 0);
    geometry(h, child);
    SendMessageA(h, WM_LBUTTONUP, 0, point);
    P1("requests %d", requests);
    if (GetCapture() == h)
        ReleaseCapture();
    SetCursorPos(saved.x, saved.y);
    DestroyWindow(h);
}

void test_pager(void)
{
    HMODULE mod = LoadLibraryA("COMCTL32.DLL");
    BOOL (WINAPI *init)(const INITCOMMONCONTROLSEX *) = (void *)GetProcAddress(mod, "InitCommonControlsEx");
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_PAGESCROLLER_CLASS };
    if (!init || !init(&ic))
        fail(303, "pager classes");
    HINSTANCE inst = GetModuleHandleA(NULL);
    WNDCLASSA wc = { 0 };
    wc.lpfnWndProc = pager_parent;
    wc.hInstance = inst;
    wc.lpszClassName = "PagerParent";
    RegisterClassA(&wc);
    HWND parent = CreateWindowA(wc.lpszClassName, "", WS_POPUP | WS_VISIBLE, 0, 0, 240, 140,
                                NULL, NULL, inst, NULL);
    if (!parent)
        fail(303, "pager parent");
    exercise(parent, PGS_HORZ);
    exercise(parent, PGS_VERT);
    group("pager sizes", 0xFCB4253A);
    buttons(parent, PGS_HORZ);
    buttons(parent, PGS_VERT);
    buttons(parent, PGS_HORZ | PGS_AUTOSCROLL);
    group("pager scrolling", 0x03A994EC);
    DestroyWindow(parent);
    UnregisterClassA(wc.lpszClassName, inst);
    FreeLibrary(mod);
}
#ifdef ALONE
RECORDS_MAIN("PAGETEST", test_pager)
#endif
