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
static WCHAR *original;
static LRESULT CALLBACK pager_parent(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_NOTIFYFORMAT)
        return NFR_ANSI;
    if (m == WM_NOTIFY) {
        NMHDR *hdr = (NMHDR *)lp;
        if (hdr->code == LVN_GETDISPINFOA || hdr->code == TBN_GETINFOTIPA || hdr->code == TVN_GETINFOTIPA) {
            char **field = hdr->code == LVN_GETDISPINFOA ? &((NMLVDISPINFOA *)hdr)->item.pszText :
                           hdr->code == TBN_GETINFOTIPA ? &((NMTBGETINFOTIPA *)hdr)->pszText :
                                                         &((NMTVGETINFOTIPA *)hdr)->pszText;
            if (*field != (char *)original)
                fail(303, "pager output buffer");
            if (hdr->code == TVN_GETINFOTIPA)
                lstrcpyA(*field, "abc");
            else
                *field = "1234567";
            return 19;
        }
        if (hdr->code == LVN_ENDLABELEDITA) {
            NMLVDISPINFOA *n = (NMLVDISPINFOA *)hdr;
            if (wp != 34 || hdr->idFrom != 34 || n->item.cchTextMax != 16 ||
                lstrcmpA(n->item.pszText, "input"))
                fail(303, "pager notification input");
            lstrcpyA(n->item.pszText, "reply");
            return 19;
        }
        if (hdr->code == TTN_GETDISPINFOA) {
            NMTTDISPINFOA *n = (NMTTDISPINFOA *)hdr;
            if (n->lpszText != n->szText || lstrcmpA(n->szText, "tip"))
                fail(303, "pager tooltip input");
            if (n->lParam == 1)
                n->lpszText = MAKEINTRESOURCEA(57);
            else if (n->lParam == 2)
                n->lpszText = "012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789";
            else
                n->lpszText = "reply";
            n->uFlags |= TTF_DI_SETITEM;
            n->lParam = 87;
            return 19;
        }
        if (hdr->code == TVN_SELCHANGEDA || hdr->code == TVN_DELETEITEMA || hdr->code == TVN_ITEMEXPANDINGA) {
            NMTREEVIEWA *n = (NMTREEVIEWA *)hdr;
            if (lstrcmpA(n->itemOld.pszText, hdr->code == TVN_ITEMEXPANDINGA ? "o" : "old") ||
                lstrcmpA(n->itemNew.pszText, hdr->code == TVN_DELETEITEMA ? "n" : "new"))
                fail(303, "pager tree text");
            n->action = 21;
            return 19;
        }
        if (hdr->code == CBEN_ENDEDITA) {
            NMCBEENDEDITA *n = (NMCBEENDEDITA *)hdr;
            if (n->iWhy != 17 || lstrcmpA(n->szText, "edit"))
                fail(303, "pager combo edit");
            n->iWhy = 42;
            return 19;
        }
        if (hdr->code == CBEN_DRAGBEGINA) {
            NMCBEDRAGBEGINA *n = (NMCBEDRAGBEGINA *)hdr;
            if (n->iItemid != 19 || lstrcmpA(n->szText, "drag"))
                fail(303, "pager combo drag");
            n->iItemid = 33;
            return 19;
        }
        if (hdr->code == HDN_ITEMCHANGINGA) {
            HDITEMA *item = ((NMHEADERA *)hdr)->pitem;
            if (!item || lstrcmpA(item->pszText, "title"))
                fail(303, "pager header text");
            HD_TEXTFILTERA *f = item->pvFilter;
            if (!f || lstrcmpA(f->pszText, "filter"))
                fail(303, "pager header filter");
            item->cxy = 42;
            return 19;
        }
        if (hdr->code == LVN_ODFINDITEMA) {
            NMLVFINDITEMA *n = (NMLVFINDITEMA *)hdr;
            if (lstrcmpA(n->lvfi.psz, "find"))
                fail(303, "pager list search");
            return 19;
        }
        if (hdr->code == DTN_FORMATQUERYA) {
            NMDATETIMEFORMATQUERYA *n = (NMDATETIMEFORMATQUERYA *)hdr;
            if (lstrcmpA(n->pszFormat, "xxxx"))
                fail(303, "pager date format query");
            n->szMax.cx = 87;
            return 19;
        }
        if (hdr->code == DTN_FORMATA) {
            NMDATETIMEFORMATA *n = (NMDATETIMEFORMATA *)hdr;
            if (lstrcmpA(n->pszFormat, "xxxx"))
                fail(303, "pager date format");
            if (n->st.wYear == 1998)
                n->pszDisplay = "outside";
            else
                lstrcpyA(n->szDisplay, "inside");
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
    for (int i = 0; i < 3; i++) {
        WCHAR buf[] = L"testAB";
        original = buf;
        NMLVDISPINFOW l = { .hdr = { child, 34, LVN_GETDISPINFOW },
                             .item = { .mask = LVIF_TEXT, .pszText = buf, .cchTextMax = 4 } };
        NMTBGETINFOTIPW b = { .hdr = { child, 34, TBN_GETINFOTIPW }, .pszText = buf, .cchTextMax = 4 };
        NMTVGETINFOTIPW v = { .hdr = { child, 34, TVN_GETINFOTIPW }, .pszText = buf, .cchTextMax = 4 };
        NMHDR *msg = i == 0 ? &l.hdr : i == 1 ? &b.hdr : &v.hdr;
        if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)msg) != 19 ||
            lstrcmpW(buf, i == 2 ? L"abc" : L"1234AB") || buf[4] != 'A')
            fail(303, "pager text capacity");
        original = NULL;
    }
    WCHAR text[16] = L"input";
    NMLVDISPINFOW n = { .hdr = { child, 34, LVN_ENDLABELEDITW } };
    n.item.mask = LVIF_TEXT;
    n.item.pszText = text;
    n.item.cchTextMax = 16;
    if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&n) != 19 || n.hdr.code != LVN_ENDLABELEDITA ||
        n.item.pszText != text || lstrcmpW(text, L"reply"))
        fail(303, "pager notification text");
}

static void notify_more(HWND h, HWND child)
{
    for (int i = 0; i < 3; i++) {
        NMTTDISPINFOW n = { .hdr = { child, 34, TTN_GETDISPINFOW }, .szText = L"tip", .lParam = i };
        if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&n) != 19 || n.hdr.code != TTN_GETDISPINFOW ||
            !(n.uFlags & TTF_DI_SETITEM) || n.lParam != 87)
            fail(303, "pager tooltip notification");
        if (i == 0 && (n.lpszText != n.szText || lstrcmpW(n.szText, L"reply")))
            fail(303, "pager tooltip reply");
        if (i == 1 && (n.lpszText != MAKEINTRESOURCEW(57) || lstrcmpW(n.szText, L"tip")))
            fail(303, "pager tooltip resource");
        if (i == 2 && (!n.lpszText || n.lpszText == n.szText || lstrlenW(n.lpszText) != 90 ||
                       n.lpszText[89] != '9' || n.szText[0] != '0'))
            fail(303, "pager long tooltip");
    }
    const UINT codes[] = { TVN_SELCHANGEDW, TVN_DELETEITEMW, TVN_ITEMEXPANDINGW };
    const UINT ansi[] = { TVN_SELCHANGEDA, TVN_DELETEITEMA, TVN_ITEMEXPANDINGA };
    for (int i = 0; i < 3; i++) {
        WCHAR before[] = L"old", after[] = L"new";
        NMTREEVIEWW n = { .hdr = { child, 34, codes[i] } };
        n.itemOld.mask = n.itemNew.mask = TVIF_TEXT;
        n.itemOld.pszText = before;
        n.itemNew.pszText = after;
        if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&n) != 19 || n.hdr.code != ansi[i] ||
            n.itemOld.pszText != before || n.itemNew.pszText != after || n.action != 21)
            fail(303, "pager tree reply");
    }
    NMCBEENDEDITW ed = { .hdr = { child, 34, CBEN_ENDEDITW }, .szText = L"edit", .iWhy = 17 };
    if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&ed) != 19 || ed.hdr.code != CBEN_ENDEDITW || ed.iWhy != 17)
        fail(303, "pager combo edit reply");
    NMCBEDRAGBEGINW drag = { .hdr = { child, 34, CBEN_DRAGBEGINW }, .szText = L"drag", .iItemid = 19 };
    if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&drag) != 19 || drag.hdr.code != CBEN_DRAGBEGINW || drag.iItemid != 19)
        fail(303, "pager combo drag reply");
    WCHAR title[] = L"title", filter[] = L"filter";
    HD_TEXTFILTERW f = { .pszText = filter, .cchTextMax = 7 };
    HDITEMW item = { .mask = HDI_TEXT | HDI_FILTER, .pszText = title, .pvFilter = &f };
    NMHEADERW hd = { .hdr = { child, 34, HDN_ITEMCHANGINGW }, .pitem = &item };
    if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&hd) != 19 || hd.hdr.code != HDN_ITEMCHANGINGA ||
        item.cxy != 42 || item.pszText != title || f.pszText != filter)
        fail(303, "pager header reply");
    NMLVFINDITEMW fi = { .hdr = { child, 34, LVN_ODFINDITEMW } };
    fi.lvfi.flags = LVFI_STRING;
    fi.lvfi.psz = L"find";
    if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&fi) != 19 || fi.hdr.code != LVN_ODFINDITEMA)
        fail(303, "pager search reply");
    NMDATETIMEFORMATQUERYW q = { .nmhdr = { child, 34, DTN_FORMATQUERYW }, .pszFormat = L"xxxx" };
    if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&q) != 19 || q.nmhdr.code != DTN_FORMATQUERYA || q.szMax.cx != 87)
        fail(303, "pager date query reply");
    for (int i = 0; i < 2; i++) {
        NMDATETIMEFORMATW n = { .nmhdr = { child, 34, DTN_FORMATW }, .pszFormat = L"xxxx" };
        n.pszDisplay = n.szDisplay;
        n.st.wYear = 1998 + i;
        if (SendMessageA(h, WM_NOTIFY, 34, (LPARAM)&n) != 19 || n.nmhdr.code != DTN_FORMATA ||
            !n.pszDisplay || (n.pszDisplay == n.szDisplay) != i || lstrcmpW(n.pszDisplay, i ? L"inside" : L"outside"))
            fail(303, "pager date reply");
    }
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
    notify_more(h, child);
    Pager_SetChild(h, other);
    geometry(h, other);
    extent = 41;
    Pager_RecalcSize(h);
    pump();
    geometry(h, other);
    Pager_SetChild(h, NULL);
    DestroyWindow(h);
}

/* Selecting a hidden sibling brings it to the top without showing it.
 * Returning to the first child changes its Z order but not its size. */
static void switches(HWND parent, DWORD style)
{
    HINSTANCE inst = GetModuleHandleA(NULL);
    extent = 220;
    HWND h = CreateWindowA(WC_PAGESCROLLERA, "", WS_VISIBLE | WS_CHILD | style,
                           20, 20, 100, 60, parent, (HMENU)99, inst, NULL);
    HWND a = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE, 0, 0, 100, 60, h, NULL, inst, NULL);
    HWND b = CreateWindowA("STATIC", "", WS_CHILD, 0, 0, 100, 60, h, NULL, inst, NULL);
    if (!h || !a || !b)
        fail(303, "create SysPager for child switches");
    Pager_SetChild(h, a);
    Pager_SetChild(h, b);
    P2(" hidden %d %d", GetWindow(h, GW_CHILD) == b, IsWindowVisible(b));
    Pager_SetChild(h, a);
    P2(" visible %d %d", GetWindow(h, GW_CHILD) == a, IsWindowVisible(a));
    /* Observe both PGM_GETPOS and the child after a repeated request,
     * one beyond the content and a subsequent move. */
    static const int moves[] = { 20, 20, 221, 221, 30, 30, 0 };
    for (unsigned i = 0; i < sizeof moves / sizeof moves[0]; i++) {
        Pager_SetPos(h, moves[i]);
        geometry(h, a);
    }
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
    switches(parent, PGS_HORZ);
    switches(parent, PGS_VERT);
    group("pager switches", 0x9966159A);
    DestroyWindow(parent);
    UnregisterClassA(wc.lpszClassName, inst);
    FreeLibrary(mod);
}
#ifdef ALONE
RECORDS_MAIN("PAGETEST", test_pager)
#endif
