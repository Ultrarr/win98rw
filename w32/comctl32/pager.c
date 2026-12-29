/* SysPager common control.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define RECALC (WM_USER + 99)
struct pager {
    HWND child;
    WCHAR *reply;
    COLORREF bg;
    int border, button, pos, alternate, width, height, last;
    int hot, pressed;
    BOOL shown[2], forward, sizing, pending, unicode;
};

static BOOL horizontal(HWND h) { return cc_style(h) & PGS_HORZ; }

/* On SE the buttons occupy the nonclient area. At an end only the
 * border takes space on that side. Across the axis the border is
 * inside the client area, on either side of the child. */
static void layout(HWND h, struct pager *p, RECT *r)
{
    BOOL hor = horizontal(h);
    int w = r->right - r->left, ht = r->bottom - r->top;
    int cx = imax(0, w - 2 * p->border), cy = imax(0, ht - 2 * p->border);
    NMPGCALCSIZE c = { .dwFlag = hor ? PGF_CALCWIDTH : PGF_CALCHEIGHT, .iWidth = cx, .iHeight = cy };
    if (!p->child || p->sizing)
        return;
    p->sizing = TRUE;
    cc_notify(h, PGN_CALCSIZE, &c.hdr);
    if (DATA(h) != p)
        return;
    p->sizing = FALSE;
    if (!p->child)
        return;
    p->width = hor ? imax(cx, imin(c.iWidth, 32767)) : cx;
    p->height = hor ? cy : imax(cy, imin(c.iHeight, 32767));
    int extent = hor ? p->width : p->height;
    int space = hor ? w : ht;
    p->last = imax(0, extent - space + p->button + p->border);
    p->pos = imin(p->pos, p->last);
    p->shown[0] = p->pos > 0;
    p->shown[1] = p->pos < p->last && (p->pos || extent > space - 2 * p->border);
    int start = p->shown[0] ? p->button : p->border;
    int end = p->shown[1] ? p->button : p->border;
    if (hor) {
        r->left = imin(r->right, r->left + start);
        r->right = imax(r->left, r->right - end);
    } else {
        r->top = imin(r->bottom, r->top + start);
        r->bottom = imax(r->top, r->bottom - end);
    }
}

static void place(HWND h, struct pager *p)
{
    BOOL hor = horizontal(h);
    if (p->child && GetParent(p->child) == h)
        SetWindowPos(p->child, HWND_TOP, hor ? -p->pos : p->border, hor ? p->border : -p->pos,
                     p->width, p->height, 0);
}

static void recalc(HWND h, struct pager *p)
{
    if (!p->child || p->sizing)
        return;
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE |
                 SWP_NOSIZE | SWP_FRAMECHANGED);
    if (DATA(h) == p)
        place(h, p);
}

static BOOL position(HWND h, struct pager *p, int pos)
{
    pos = imax(0, pos);
    if (p->child && pos != p->pos && pos <= (horizontal(h) ? p->width : p->height)) {
        p->pos = pos;
        recalc(h, p);
        return TRUE;
    }
    return FALSE;
}

static int state(struct pager *p, int i)
{
    if ((unsigned)i > 1 || !p->shown[i])
        return PGF_INVISIBLE;
    return PGF_NORMAL | (i == p->hot ? PGF_HOT : 0) | (i == p->pressed ? PGF_DEPRESSED : 0);
}

static void draw(HWND h, struct pager *p)
{
    RECT client, window;
    POINT origin = { 0 };
    BOOL hor = horizontal(h);
    GetClientRect(h, &client);
    GetWindowRect(h, &window);
    ClientToScreen(h, &origin);
    OffsetRect(&client, origin.x - window.left, origin.y - window.top);
    HDC dc = GetWindowDC(h);
    if (!dc)
        return;
    for (int i = 0; i < 2; i++) {
        RECT r = client;
        int size = p->shown[i] ? p->button : p->border;
        if (hor) {
            r.left = i ? r.right : r.left - size;
            r.right = r.left + size;
        } else {
            r.top = i ? r.bottom : r.top - size;
            r.bottom = r.top + size;
        }
        if (p->shown[i]) {
            UINT arrow = hor ? (i ? DFCS_SCROLLRIGHT : DFCS_SCROLLLEFT) : (i ? DFCS_SCROLLDOWN : DFCS_SCROLLUP);
            DrawFrameControl(dc, &r, DFC_SCROLL, arrow | (p->pressed == i ? DFCS_PUSHED : 0));
        } else if (size)
            cc_fill(dc, &r, p->bg);
    }
    ReleaseDC(h, dc);
}

static int hit(HWND h, struct pager *p, int x, int y)
{
    RECT r;
    GetClientRect(h, &r);
    BOOL hor = horizontal(h);
    int a = hor ? x : y, b = hor ? y : x, end = hor ? r.right : r.bottom;
    if (b < 0 || b >= (hor ? r.bottom : r.right))
        return -1;
    if (a < 0 && a >= -p->button && p->shown[0])
        return 0;
    if (a >= end && a < end + p->button && p->shown[1])
        return 1;
    return -1;
}

static void scroll(HWND h, struct pager *p)
{
    BOOL hor = horizontal(h);
    int i = p->pressed;
    if (i < 0 || !p->shown[i])
        return;
    NMPGSCROLL s = { 0 };
    GetClientRect(h, &s.rcParent);
    s.iDir = hor ? (i ? PGF_SCROLLRIGHT : PGF_SCROLLLEFT) : (i ? PGF_SCROLLDOWN : PGF_SCROLLUP);
    s.iXpos = hor ? p->pos : 0;
    s.iYpos = hor ? 0 : p->pos;
    s.iScroll = hor ? s.rcParent.right : s.rcParent.bottom;
    s.fwKeys = (GetKeyState(VK_SHIFT) < 0 ? PGK_SHIFT : 0) |
               (GetKeyState(VK_CONTROL) < 0 ? PGK_CONTROL : 0) |
               (GetKeyState(VK_MENU) < 0 ? PGK_MENU : 0);
    cc_notify(h, PGN_SCROLL, &s.hdr);
    if (DATA(h) == p && p->pressed == i && s.iScroll > 0)
        position(h, p, i ? imin(p->last, p->pos + imin(s.iScroll, p->last)) : p->pos - s.iScroll);
}

static void hover(HWND h, struct pager *p, int i)
{
    if (i == p->hot)
        return;
    p->hot = i;
    if (i < 0) {
        if (GetCapture() == h)
            ReleaseCapture();
        return;
    }
    SetCapture(h);
    if (DATA(h) != p)
        return;
    if (cc_style(h) & PGS_AUTOSCROLL) {
        p->pressed = i;
        SetTimer(h, 1, 100, NULL);
    }
    draw(h, p);
}

/* The caller's inline buffer holds the prefix of a long tooltip. Keep
 * the full reply alive until the next external reply or destruction. */
static WCHAR *reply(HWND h, struct pager *p, const char *s, WCHAR *buf, int cap)
{
    if (IS_INTRESOURCE(s) || s == LPSTR_TEXTCALLBACKA)
        return (WCHAR *)s;
    int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    if (!n)
        return NULL;
    if (n <= cap) {
        MultiByteToWideChar(CP_ACP, 0, s, -1, buf, n);
        return buf;
    }
    if (DATA(h) != p)
        return NULL;
    WCHAR *text = mem_alloc((unsigned)n * sizeof(WCHAR));
    if (!text)
        return NULL;
    MultiByteToWideChar(CP_ACP, 0, s, -1, text, n);
    if (cap)
        memcpy(buf, text, cap * sizeof(WCHAR));
    mem_free(p->reply);
    p->reply = text;
    return text;
}

/* The fixed-size ANSI notification structures have a different layout. */
static void fixed_text(char *dest, const WCHAR *src, int cap)
{
    int i = 0;
    while (i < cap - 1 && src[i])
        i++;
    if (i)
        WideCharToMultiByte(CP_ACP, 0, src, i, dest, cap - 1, NULL, NULL);
}

static LRESULT tooltip(HWND h, HWND parent, WPARAM wp, NMTTDISPINFOW *n)
{
    struct pager *p = DATA(h);
    NMTTDISPINFOA a = { .hdr = n->hdr, .hinst = n->hinst, .uFlags = n->uFlags, .lParam = n->lParam };
    a.hdr.code = TTN_GETDISPINFOA;
    a.lpszText = a.szText;
    fixed_text(a.szText, n->szText, sizeof a.szText);
    LRESULT ret = SendMessageA(parent, WM_NOTIFY, wp, (LPARAM)&a);
    a.szText[sizeof a.szText - 1] = 0;
    n->hinst = a.hinst;
    n->uFlags = a.uFlags;
    n->lParam = a.lParam;
    n->lpszText = reply(h, p, a.lpszText, n->szText, sizeof a.szText);
    return ret;
}

/* SE sends the original structure with ANSI pointers only for fields
 * selected by the mask. Keep the allocated strings separate from
 * pointers that the parent can change. */
static LRESULT relay_input(HWND h, HWND parent, WPARAM wp, NMHDR *hdr, void *first, void *second)
{
    struct pager *p = DATA(h);
    void *fields[] = { first, second };
    const WCHAR *saved[2];
    char *tmp[2] = { NULL, NULL };
    LRESULT ret = 0;
    /* Both const and mutable string fields occur in these structures. */
    for (int i = 0; i < 2; i++) {
        if (!fields[i])
            continue;
        memcpy(&saved[i], fields[i], sizeof saved[i]);
        if (IS_INTRESOURCE(saved[i]) || saved[i] == LPSTR_TEXTCALLBACKW)
            continue;
        tmp[i] = cc_ansi(saved[i]);
        if (!tmp[i])
            goto done;
        memcpy(fields[i], &tmp[i], sizeof tmp[i]);
    }
    BOOL format = hdr->code == DTN_FORMATA;
    ret = SendMessageA(parent, WM_NOTIFY, wp, (LPARAM)hdr);
    if (format) {
        NMDATETIMEFORMATW *n = (NMDATETIMEFORMATW *)hdr;
        if (n->pszDisplay == n->szDisplay) {
            char text[sizeof n->szDisplay / sizeof(WCHAR)];
            memcpy(text, n->szDisplay, sizeof text);
            text[sizeof text - 1] = 0;
            n->pszDisplay = reply(h, p, text, n->szDisplay, sizeof text);
        } else
            n->pszDisplay = reply(h, p, (const char *)n->pszDisplay, NULL, 0);
    }
done:
    for (int i = 0; i < 2; i++)
        if (tmp[i]) {
            memcpy(fields[i], &saved[i], sizeof saved[i]);
            mem_free(tmp[i]);
        }
    return ret;
}

/* SE asks children for Unicode and translates text on the way to an
 * ANSI parent. The parent can return a different pointer or capacity.
 * Only write into the original buffer, within its original bound. */
static LRESULT relay(HWND h, HWND parent, WPARAM wp, NMHDR *hdr)
{
    WCHAR **field = NULL;
    int *capacity = NULL;
    BOOL input = TRUE, empty = FALSE, present = TRUE;
    BOOL raw = hdr->code == LVN_GETDISPINFOW || hdr->code == TVN_GETINFOTIPW || hdr->code == TBN_GETINFOTIPW;
    UINT code = hdr->code;
    switch (code) {
    case TTN_GETDISPINFOW:
        return tooltip(h, parent, wp, (NMTTDISPINFOW *)hdr);
    case CBEN_ENDEDITW: {
        NMCBEENDEDITW *n = (NMCBEENDEDITW *)hdr;
        NMCBEENDEDITA a = { .hdr = *hdr, .fChanged = n->fChanged, .iNewSelection = n->iNewSelection,
                            .iWhy = n->iWhy };
        a.hdr.code = CBEN_ENDEDITA;
        fixed_text(a.szText, n->szText, sizeof a.szText);
        return SendMessageA(parent, WM_NOTIFY, wp, (LPARAM)&a);
    }
    case CBEN_DRAGBEGINW: {
        NMCBEDRAGBEGINW *n = (NMCBEDRAGBEGINW *)hdr;
        NMCBEDRAGBEGINA a = { .hdr = *hdr, .iItemid = n->iItemid };
        a.hdr.code = CBEN_DRAGBEGINA;
        fixed_text(a.szText, n->szText, sizeof a.szText);
        return SendMessageA(parent, WM_NOTIFY, wp, (LPARAM)&a);
    }
    case DTN_FORMATQUERYW:
        hdr->code = DTN_FORMATQUERYA;
        return relay_input(h, parent, wp, hdr, &((NMDATETIMEFORMATQUERYW *)hdr)->pszFormat, NULL);
    case DTN_WMKEYDOWNW:
        hdr->code = DTN_WMKEYDOWNA;
        return relay_input(h, parent, wp, hdr, &((NMDATETIMEWMKEYDOWNW *)hdr)->pszFormat, NULL);
    case DTN_USERSTRINGW:
        hdr->code = DTN_USERSTRINGA;
        return relay_input(h, parent, wp, hdr, &((NMDATETIMESTRINGW *)hdr)->pszUserString, NULL);
    case DTN_FORMATW:
        hdr->code = DTN_FORMATA;
        return relay_input(h, parent, wp, hdr, &((NMDATETIMEFORMATW *)hdr)->pszFormat, NULL);
    case LVN_ODFINDITEMW:
    case LVN_INCREMENTALSEARCHW: {
        NMLVFINDITEMW *n = (NMLVFINDITEMW *)hdr;
        hdr->code = code == LVN_ODFINDITEMW ? LVN_ODFINDITEMA : LVN_INCREMENTALSEARCHA;
        UINT mask = LVFI_STRING | LVFI_PARTIAL | LVFI_SUBSTRING;
        return relay_input(h, parent, wp, hdr, n->lvfi.flags & mask ? &n->lvfi.psz : NULL, NULL);
    }
    case TVN_SELCHANGINGW:
    case TVN_SELCHANGEDW:
    case TVN_ITEMEXPANDINGW:
    case TVN_ITEMEXPANDEDW:
    case TVN_BEGINDRAGW:
    case TVN_BEGINRDRAGW:
    case TVN_DELETEITEMW: {
        NMTREEVIEWW *n = (NMTREEVIEWW *)hdr;
        BOOL both = code == TVN_SELCHANGINGW || code == TVN_SELCHANGEDW;
        BOOL old = both || code == TVN_DELETEITEMW;
        BOOL next = code != TVN_DELETEITEMW;
        hdr->code = code - TVN_SELCHANGINGW + TVN_SELCHANGINGA;
        return relay_input(h, parent, wp, hdr,
                           old && (n->itemOld.mask & TVIF_TEXT) ? &n->itemOld.pszText : NULL,
                           next && (n->itemNew.mask & TVIF_TEXT) ? &n->itemNew.pszText : NULL);
    }
    case HDN_ITEMCHANGINGW:
    case HDN_ITEMCHANGEDW:
    case HDN_ITEMCLICKW:
    case HDN_ITEMDBLCLICKW:
    case HDN_DIVIDERDBLCLICKW:
    case HDN_BEGINTRACKW:
    case HDN_ENDTRACKW:
    case HDN_TRACKW: {
        HDITEMW *item = ((NMHEADERW *)hdr)->pitem;
        hdr->code = code - HDN_ITEMCHANGINGW + HDN_ITEMCHANGINGA;
        HD_TEXTFILTERW *filter = item && (item->mask & HDI_FILTER) && item->type == HDFT_ISSTRING ?
                                 item->pvFilter : NULL;
        return relay_input(h, parent, wp, hdr, item && (item->mask & HDI_TEXT) ? &item->pszText : NULL,
                           filter ? &filter->pszText : NULL);
    }
    case LVN_BEGINLABELEDITW:
    case LVN_ENDLABELEDITW:
    case LVN_GETDISPINFOW:
    case LVN_SETDISPINFOW: {
        LVITEMW *item = &((NMLVDISPINFOW *)hdr)->item;
        hdr->code = code == LVN_BEGINLABELEDITW ? LVN_BEGINLABELEDITA :
                    code == LVN_ENDLABELEDITW ? LVN_ENDLABELEDITA :
                    code == LVN_GETDISPINFOW ? LVN_GETDISPINFOA : LVN_SETDISPINFOA;
        input = code != LVN_GETDISPINFOW;
        present = item->mask & LVIF_TEXT;
        field = &item->pszText;
        capacity = &item->cchTextMax;
        break;
    }
    case TVN_BEGINLABELEDITW:
    case TVN_ENDLABELEDITW:
    case TVN_GETDISPINFOW:
    case TVN_SETDISPINFOW: {
        TVITEMW *item = &((NMTVDISPINFOW *)hdr)->item;
        hdr->code = code == TVN_BEGINLABELEDITW ? TVN_BEGINLABELEDITA :
                    code == TVN_ENDLABELEDITW ? TVN_ENDLABELEDITA :
                    code == TVN_GETDISPINFOW ? TVN_GETDISPINFOA : TVN_SETDISPINFOA;
        input = code != TVN_GETDISPINFOW;
        present = item->mask & TVIF_TEXT;
        field = &item->pszText;
        capacity = &item->cchTextMax;
        break;
    }
    case CBEN_GETDISPINFOW: {
        COMBOBOXEXITEMW *item = &((NMCOMBOBOXEXW *)hdr)->ceItem;
        hdr->code = CBEN_GETDISPINFOA;
        present = item->mask & CBEIF_TEXT;
        input = FALSE;
        field = &item->pszText;
        capacity = &item->cchTextMax;
        break;
    }
    case HDN_GETDISPINFOW: {
        NMHDDISPINFOW *info = (NMHDDISPINFOW *)hdr;
        hdr->code = HDN_GETDISPINFOA;
        field = &info->pszText;
        capacity = &info->cchTextMax;
        empty = TRUE;
        present = info->mask & HDI_TEXT;
        break;
    }
    case TBN_GETBUTTONINFOW: {
        NMTOOLBARW *info = (NMTOOLBARW *)hdr;
        hdr->code = TBN_GETBUTTONINFOA;
        field = &info->pszText;
        capacity = &info->cchText;
        empty = TRUE;
        break;
    }
    case LVN_GETINFOTIPW: {
        NMLVGETINFOTIPW *tip = (NMLVGETINFOTIPW *)hdr;
        hdr->code = LVN_GETINFOTIPA;
        field = &tip->pszText;
        capacity = &tip->cchTextMax;
        break;
    }
    case TVN_GETINFOTIPW: {
        NMTVGETINFOTIPW *tip = (NMTVGETINFOTIPW *)hdr;
        hdr->code = TVN_GETINFOTIPA;
        field = &tip->pszText;
        capacity = &tip->cchTextMax;
        input = FALSE;
        break;
    }
    case TBN_GETINFOTIPW: {
        NMTBGETINFOTIPW *tip = (NMTBGETINFOTIPW *)hdr;
        hdr->code = TBN_GETINFOTIPA;
        field = &tip->pszText;
        capacity = &tip->cchTextMax;
        input = FALSE;
        break;
    }
    default:
        return SendMessageA(parent, WM_NOTIFY, wp, (LPARAM)hdr);
    }
    if (!present) {
        *field = NULL;
        return SendMessageA(parent, WM_NOTIFY, wp, (LPARAM)hdr);
    }
    WCHAR *dest = *field;
    if ((!dest && !empty) || dest == LPSTR_TEXTCALLBACKW || (dest && IS_INTRESOURCE(dest)))
        return SendMessageA(parent, WM_NOTIFY, wp, (LPARAM)hdr);
    int n = *capacity;
    int chars = 0;
    if (input && dest) {
        while ((n <= 0 || chars < n) && dest[chars])
            chars++;
    }
    int len = chars ? WideCharToMultiByte(CP_ACP, 0, dest, chars, NULL, 0, NULL, NULL) : 0;
    int size = imax(1, imax(n, len));
    char *buf = mem_alloc((unsigned)size + 1);
    if (!buf)
        return 0;
    if (len)
        WideCharToMultiByte(CP_ACP, 0, dest, chars, buf, len, NULL, NULL);
    /* These output notifications expose the original buffer to the
     * ANSI parent. Keep a copy of the reply before widening in place. */
    if (!raw)
        *field = (WCHAR *)buf;
    LRESULT ret = SendMessageA(parent, WM_NOTIFY, wp, (LPARAM)hdr);
    char *answer = (char *)*field;
    *field = dest;
    n = imin(n, *capacity);
    if (dest && n > 0 && !IS_INTRESOURCE(answer) && answer != LPSTR_TEXTCALLBACKA) {
        int count = 0;
        while (count < n && answer[count])
            count++;
        if (answer != buf)
            memmove(buf, answer, count);
        int copied = count ? MultiByteToWideChar(CP_ACP, 0, buf, count, dest, n) : 0;
        /* SE can use the last slot for text. No terminator past it. */
        if (copied < n)
            dest[copied] = 0;
    }
    mem_free(buf);
    return ret;
}

LRESULT WINAPI pager_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct pager *p = DATA(h);
    if (!p && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        p = mem_alloc(sizeof *p);
        if (!p)
            return FALSE;
        p->button = 12;
        p->hot = p->pressed = -1;
        p->bg = GetSysColor(COLOR_BTNFACE);
        SET_DATA(h, p);
        break;
    case WM_CREATE:
    case WM_NOTIFYFORMAT: {
        if (m == WM_NOTIFYFORMAT && lp != NF_REQUERY)
            return lp == NF_QUERY ? NFR_UNICODE : 0;
        BOOL unicode = m == WM_CREATE ? cc_created(h, cc_parent(h)) : cc_notifyformat(h);
        if (DATA(h) == p)
            p->unicode = unicode;
        return m == WM_CREATE ? 0 : unicode ? NFR_UNICODE : NFR_ANSI;
    }
    case WM_NCDESTROY:
        SET_DATA(h, NULL);
        mem_free(p->reply);
        mem_free(p);
        break;
    case WM_NCCALCSIZE: {
        LRESULT ret = DefWindowProcA(h, m, wp, lp);
        layout(h, p, (RECT *)lp);
        return ret;
    }
    case WM_SIZE:
        place(h, p);
        return 0;
    case WM_NCPAINT:
        DefWindowProcA(h, m, wp, lp);
        draw(h, p);
        return 0;
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        cc_fill((HDC)wp, &r, p->bg);
        return 1;
    }
    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp) };
        ScreenToClient(h, &pt);
        if (hit(h, p, pt.x, pt.y) >= 0)
            return HTCLIENT;
        break;
    }
    case WM_MOUSEMOVE: {
        POINT pt = { GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp) };
        hover(h, p, hit(h, p, pt.x, pt.y));
        if (DATA(h) == p && p->forward && p->child && GetParent(p->child) == h) {
            MapWindowPoints(h, p->child, &pt, 1);
            SendMessageA(p->child, m, wp, MAKELPARAM(pt.x, pt.y));
        }
        return 0;
    }
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN: {
        int i = hit(h, p, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        if (i >= 0 && !(cc_style(h) & PGS_AUTOSCROLL)) {
            hover(h, p, i);
            if (DATA(h) != p)
                return 0;
            p->pressed = i;
            draw(h, p);
            SetTimer(h, 1, 100, NULL);
            scroll(h, p);
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == 1 && p->pressed >= 0) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(h, &pt);
            if (hit(h, p, pt.x, pt.y) == p->pressed)
                scroll(h, p);
        }
        return 0;
    case WM_LBUTTONUP:
        if (!(cc_style(h) & PGS_AUTOSCROLL)) {
            KillTimer(h, 1);
            p->pressed = -1;
            draw(h, p);
            hover(h, p, hit(h, p, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)));
        }
        return 0;
    case WM_CANCELMODE:
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED:
        KillTimer(h, 1);
        p->pressed = p->hot = -1;
        draw(h, p);
        cc_notify(h, NM_RELEASEDCAPTURE, NULL);
        return 0;
    case PGM_SETCHILD:
        if (lp && GetParent((HWND)lp) != h)
            return 0;
        if (GetCapture() == h)
            ReleaseCapture();
        if (DATA(h) != p)
            return 0;
        p->child = (HWND)lp;
        p->pos = p->alternate = 0;
        recalc(h, p);
        return 0;
    case PGM_RECALCSIZE:
        if (!p->pending)
            p->pending = PostMessageA(h, RECALC, 0, 0);
        return 0;
    case RECALC:
        p->pending = FALSE;
        recalc(h, p);
        return 0;
    case PGM_FORWARDMOUSE:
        p->forward = wp;
        return 0;
    case PGM_GETPOS: return p->pos;
    case PGM_SETPOS:
        /* On SE a repeated or out-of-range horizontal request swaps
         * the reported positions without laying out the child. A move
         * leaves the alternate intact. Vertical requests do neither. */
        if (!position(h, p, lp) && p->child && horizontal(h)) {
            int old = p->pos;
            p->pos = p->alternate;
            p->alternate = old;
        }
        return 0;
    case PGM_GETBKCOLOR: return p->bg;
    case PGM_GETBORDER: return p->border;
    case PGM_GETBUTTONSIZE: return p->button;
    case PGM_GETBUTTONSTATE: return state(p, lp);
    case PGM_SETBKCOLOR:
    case PGM_SETBORDER:
    case PGM_SETBUTTONSIZE: {
        LRESULT old;
        if (m == PGM_SETBKCOLOR)
            old = cc_swap(p->bg, cc_color(lp, COLOR_BTNFACE));
        else if (m == PGM_SETBORDER)
            old = cc_swap(p->border, imax(0, imin(lp, 32767)));
        else
            old = cc_swap(p->button, imax(12, imin(lp, 32767)));
        recalc(h, p);
        InvalidateRect(h, NULL, TRUE);
        return old;
    }
    case CCM_GETUNICODEFORMAT: return p->unicode;
    case CCM_SETUNICODEFORMAT: return cc_swap(p->unicode, !!wp);
    case WM_COMMAND:
    case WM_NOTIFY:
    case WM_DRAWITEM:
    case WM_MEASUREITEM: {
        HWND parent = cc_parent(h);
        if (m == WM_NOTIFY && parent && lp && !p->unicode)
            return relay(h, parent, wp, (NMHDR *)lp);
        return parent ? SendMessageA(parent, m, wp, lp) : 0;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}
