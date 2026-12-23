/* USER32.DLL for win98rw: the multiple document interface.
 *
 * An MDICLIENT window holds MDI child windows, which are ordinary captioned
 * child windows. The client knows the active child and numbers the children
 * from the idFirstChild of its CLIENTCREATESTRUCT; the first nine are in the
 * frame's "Window" menu, and the frame's WM_COMMAND for one of those ids
 * activates that child. A maximized child has its icon and its buttons in
 * the frame's menu bar and its title in the frame's. What Windows 98 SE does
 * was measured with GUITEST's MDITEST (docs/testing/win32.md, "MDI windows").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define WM_MDICALCCHILDSCROLL 0x3F      /* posted: the scroll bars once more */
#define ARRANGE 1                       /* its wParam: the minimized children */
#define LISTED 9                        /* children in the Window menu; then "More Windows..." */
#define UNIT 8                          /* pixels for one step of the scroll bars */
#define GONE ((HWND)(UINT_PTR)-1)       /* the maximized child was destroyed: the next one is maximized */
#define KEEP (SWP_NOMOVE | SWP_NOSIZE)
#define NEW_FRAME (KEEP | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED)

struct mdi {
    HWND active;
    HWND maxed;                     /* the child in the frame's menu bar and title */
    int busy;                       /* WM_CHILDACTIVATE is not to change the active one */
    int calc;                       /* WM_MDICALCCHILDSCROLL is on its way */
    int own_styles;                 /* MDIS_ALLCHILDSTYLES */
    int bars;                       /* created with scroll bars: they come when needed */
    HMENU window_menu;
    UINT first;
    int made;                       /* for the default places */
    int n, cap;
    HWND *kids;                     /* kids[i] has the id first + i */
    char *title;                    /* the frame's own while a child is maximized */
};

/* the MDI state of an MDI client window (kept in struct wnd: the
 * program may use the window's extra bytes); NULL for any other window */
static struct mdi *M(HWND client)
{
    struct wnd *w = client ? W(client) : NULL;
    return w ? (struct mdi *)w->mdi : NULL;
}

static DWORD style_of(HWND h) { return (DWORD)GetWindowLongA(h, GWL_STYLE); }
static int index_of(struct mdi *m, HWND h)
{
    int i = m->n;
    while (--i >= 0 && m->kids[i] != h)
        ;
    return i;
}
static void ask_scroll(HWND client, struct mdi *m);
static void new_frame(HWND h) { SetWindowPos(h, NULL, 0, 0, 0, 0, NEW_FRAME); }

/* ------------------------------------------------------ the Window menu */

/* one line: a number and the title, whose & are no mnemonics */
static void item_text(int i, HWND kid, char *s, int n)
{
    char t[256];
    int k = wsprintfA(s, "&%d ", i + 1);
    GetWindowTextA(kid, t, sizeof t);
    for (const char *p = t; *p && k < n - 2; p++) {
        if (*p == '&')
            s[k++] = '&';
        s[k++] = *p;
    }
    s[k] = 0;
}

/* a disabled child is not in the menu, a hidden one only without
 * MDIS_ALLCHILDSTYLES */
static int in_menu(struct mdi *m, HWND h)
{
    DWORD s = style_of(h);
    return !(s & WS_DISABLED) && (!m->own_styles || (s & WS_VISIBLE));
}

/* how many children the menu shows: the others are last */
static int listed(struct mdi *m)
{
    int k = 0;
    while (k < m->n && in_menu(m, m->kids[k]))
        k++;
    return k;
}

static void menu_clear(struct mdi *m)
{
    HMENU w = m->window_menu;
    int at = 0, n = GetMenuItemCount(w);
    while (at < n && (GetSubMenu(w, at) || GetMenuItemID(w, at) - m->first > LISTED ||
                      (GetMenuState(w, (UINT)at, MF_BYPOSITION) & MF_SEPARATOR)))
        at++;
    if (at >= n)
        return;
    while (at < GetMenuItemCount(w) && GetMenuItemID(w, at) - m->first <= LISTED)
        DeleteMenu(w, (UINT)at, MF_BYPOSITION);
    if (at && (GetMenuState(w, (UINT)at - 1, MF_BYPOSITION) & MF_SEPARATOR))
        DeleteMenu(w, (UINT)at - 1, MF_BYPOSITION);
}

static void menu_check(struct mdi *m)
{
    for (int i = 0; i < LISTED && i < m->n; i++)
        CheckMenuItem(m->window_menu, m->first + (UINT)i, m->kids[i] == m->active ? MF_CHECKED : MF_UNCHECKED);
}

/* WM_MDIREFRESHMENU: the children that are not in the menu go to the end,
 * its list is made again */
static void menu_refresh(struct mdi *m)
{
    int k = 0;
    for (int i = 0; i < m->n; i++)
        if (in_menu(m, m->kids[i])) {
            HWND h = m->kids[i];
            for (int j = i; j > k; j--)
                m->kids[j] = m->kids[j - 1];
            m->kids[k++] = h;
        }
    int at = m->active ? index_of(m, m->active) : -1;
    if (at >= LISTED && at < k) {       /* the active one is always in the list */
        m->kids[at] = m->kids[LISTED - 1];
        m->kids[LISTED - 1] = m->active;
    }
    for (int i = 0; i < m->n; i++) {
        struct wnd *w = W(m->kids[i]);
        if (w)
            w->menu = (HMENU)(UINT_PTR)(m->first + (UINT)i);
    }
    if (!m->window_menu || !IsMenu(m->window_menu))
        return;
    menu_clear(m);
    if (k)
        AppendMenuA(m->window_menu, MF_SEPARATOR, 0, NULL);
    for (int i = 0; i < k && i < LISTED; i++) {
        char s[300];
        item_text(i, m->kids[i], s, sizeof s);
        AppendMenuA(m->window_menu, MF_STRING, m->first + (UINT)i, s);
    }
    if (k > LISTED)
        AppendMenuA(m->window_menu, MF_STRING, m->first + LISTED, ui_text(UI_MORE_WINDOWS, 0));
    menu_check(m);
}

/* ------------------------------------------- the maximized child's frame */

/* "Frame - [child]"; a frame without a title stays without one */
static void show_title(HWND frame, struct mdi *m)
{
    char t[600];
    const char *own = m->title ? m->title : "";
    if (!W(frame))
        return;
    strncpy_(t, own, 300);
    if (*own && IsWindow(m->maxed) && GetWindowTextLengthA(m->maxed)) {
        int n = (int)strlen(t);
        memcpy(t + n, " - [", 4);
        n += 4;
        n += GetWindowTextA(m->maxed, t + n, 256);
        t[n] = ']';
        t[n + 1] = 0;
    }
    DefWindowProcA(frame, WM_SETTEXT, 0, (LPARAM)t);
}

static void keep_title(struct mdi *m, const char *s)
{
    int n = (int)strlen(s);
    char *t = mem_alloc((unsigned)n + 1);
    if (t)
        memcpy(t, s, (unsigned)n + 1);
    mem_free(m->title);
    m->title = t;
}

/* The icon and the buttons go into the menu bar; the child has no
 * WS_SYSMENU meanwhile. One without it stays out of the bar. */
static void bar_add(HWND frame, struct mdi *m)
{
    struct wnd *k = W(m->maxed);
    HMENU bar = GetMenu(frame);
    if (!k || !bar || !(k->style & WS_SYSMENU))
        return;
    menu_mdi_add(bar, k);
    k->style &= ~WS_SYSMENU;
    k->mdi_bar = 1;
}

static void bar_remove(HWND frame, struct mdi *m)
{
    struct wnd *k = W(m->maxed);
    HMENU bar = GetMenu(frame);
    if (bar)
        menu_mdi_remove(bar);
    if (k && k->mdi_bar) {
        k->mdi_bar = 0;
        k->style |= WS_SYSMENU;
    }
}

/* h was maximized (WM_SIZE): the one before it is restored first */
static void child_maxed(HWND client, struct mdi *m, HWND h)
{
    HWND frame = GetParent(client), old = m->maxed;
    if (old == h)
        return;
    if (old) {
        int is = IsWindow(old);
        if (is)
            SendMessageA(old, WM_SETREDRAW, FALSE, 0);
        bar_remove(frame, m);
        m->maxed = h;
        if (is) {
            new_frame(old);
            ShowWindow(old, SW_SHOWNOACTIVATE);
            SendMessageA(old, WM_SETREDRAW, TRUE, 0);
        }
    } else {
        int n = GetWindowTextLengthA(frame);
        char *t = mem_alloc((unsigned)n + 1);
        if (t) {
            GetWindowTextA(frame, t, n + 1);
            keep_title(m, t);
            mem_free(t);
        }
    }
    if (M(client) != m)
        return;
    m->maxed = h;
    bar_add(frame, m);
    show_title(frame, m);
    if (style_of(h) & WS_VISIBLE)
        new_frame(h);
    new_frame(frame);
}

static void child_not_maxed(HWND client, struct mdi *m)
{
    HWND frame = GetParent(client), h = m->maxed;
    if (!h)
        return;
    bar_remove(frame, m);
    m->maxed = NULL;
    show_title(frame, m);
    mem_free(m->title);
    m->title = NULL;
    if (W(h))
        new_frame(h);
    new_frame(frame);
}

/* the place of a maximized child: its frame is outside of the client area */
static void max_place(HWND client, HWND h, RECT *r)
{
    struct wnd *w = W(h);
    GetClientRect(client, r);
    if (w)
        AdjustWindowRectEx(r, w->style, FALSE, w->exstyle);
}

/* ---------------------------------------------------- the active child */

static int frame_active(HWND client)
{
    HWND a = GetActiveWindow();
    return a && (a == GetParent(client) || IsChild(a, client));
}

/* h becomes the active child: something activated its window, or the focus
 * went to it */
static void now_active(HWND client, struct mdi *m, HWND h)
{
    HWND old = m->active;
    if (m->busy || old == h || !IsWindowEnabled(h) || index_of(m, h) < 0)
        return;
    int on = frame_active(client);
    if (old && IsWindow(old)) {
        SendMessageA(old, WM_NCACTIVATE, FALSE, 0);
        SendMessageA(old, WM_MDIACTIVATE, (WPARAM)old, (LPARAM)h);
    } else
        old = NULL;
    if (M(client) != m || !W(h))
        return;
    m->active = h;
    if (m->maxed && m->maxed != h) {    /* the new one is maximized instead, if it can be */
        if (style_of(h) & WS_MAXIMIZEBOX)
            ShowWindow(h, SW_MAXIMIZE);
        else if (IsWindow(m->maxed)) {
            m->busy++;
            ShowWindow(m->maxed, SW_RESTORE);
            m->busy--;
        } else
            child_not_maxed(client, m);
        if (M(client) != m || !W(h))
            return;
    }
    int at = index_of(m, h);
    if (at >= LISTED && at < listed(m))
        menu_refresh(m);
    else
        menu_check(m);
    SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, KEEP | SWP_NOACTIVATE);
    if (on) {
        SendMessageA(h, WM_NCACTIVATE, TRUE, 0);
        if (GetFocus() == client)
            SendMessageA(client, WM_SETFOCUS, (WPARAM)client, 0);
        else
            SetFocus(client);
    }
    SendMessageA(h, WM_MDIACTIVATE, (WPARAM)old, (LPARAM)h);
}

/* the visible, enabled child after from in the Z order, or before it */
static HWND next_of(HWND client, HWND from, int prev)
{
    HWND h = from;
    for (;;) {
        h = GetWindow(h, prev ? GW_HWNDPREV : GW_HWNDNEXT);
        if (!h)
            h = GetWindow(from, prev ? GW_HWNDLAST : GW_HWNDFIRST);
        if (!h || h == from)
            return NULL;
        if ((style_of(h) & (WS_VISIBLE | WS_DISABLED)) == WS_VISIBLE)
            return h;
    }
}

/* WM_MDINEXT: the next one comes to the top and from goes to the bottom;
 * the previous one only comes to the top. The client is not drawn between
 * a maximized child and the next. */
static int go_next(HWND client, struct mdi *m, HWND from, int prev)
{
    HWND h = next_of(client, from, prev);
    int hide = m->maxed && (style_of(client) & WS_VISIBLE);
    if (!h)
        return 0;
    if (hide)
        DefWindowProcA(client, WM_SETREDRAW, FALSE, 0);
    HDWP d = prev ? NULL : BeginDeferWindowPos(2);
    if (d) {
        d = DeferWindowPos(d, h, HWND_TOP, 0, 0, 0, 0, KEEP);
        d = DeferWindowPos(d, from, HWND_BOTTOM, 0, 0, 0, 0, KEEP | SWP_NOACTIVATE);
        EndDeferWindowPos(d);
    } else
        SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, KEEP);
    if (hide)
        ShowWindow(client, SW_SHOWNA);
    return 1;
}

/* --------------------------------------------------- made and destroyed */

static HWND create_child(HWND client, struct mdi *m, const MDICREATESTRUCTA *cs, DWORD ex)
{
    RECT r;
    int x = cs->x, y = cs->y, cx = cs->cx, cy = cs->cy;
    /* A client with MDIS_ALLCHILDSTYLES (MFC's) takes the child's styles as
     * they are, and one created hidden is neither shown nor activated: the
     * program does both when the child is ready. */
    DWORD style = cs->style;
    if (m->own_styles) {
        if (style & WS_POPUP)
            return NULL;
    } else
        style = (style & ~WS_POPUP) | WS_VISIBLE | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    style |= WS_CHILD | WS_CLIPSIBLINGS;
    if (m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : 16;
        HWND *k = mem_alloc((unsigned)cap * sizeof *k);
        if (!k)
            return NULL;
        if (m->kids)
            memcpy(k, m->kids, (unsigned)m->n * sizeof *k);
        mem_free(m->kids);
        m->kids = k;
        m->cap = cap;
    }
    /* a new visible child ends the maximized state of the active one */
    if ((style & WS_VISIBLE) && IsWindow(m->maxed)) {
        HWND old = m->maxed;
        int quiet = (style & WS_MAXIMIZE) != 0;
        if (quiet)
            SendMessageA(old, WM_SETREDRAW, FALSE, 0);
        ShowWindow(old, SW_RESTORE);
        if (quiet && W(old))
            SendMessageA(old, WM_SETREDRAW, TRUE, 0);
    }
    if (M(client) != m)
        return NULL;
    /* the default place and size leave the title bars of a cascade free */
    GetClientRect(client, &r);
    int step = arrange_step(), steps = r.bottom / (3 * step);
    if (x == (int)CW_USEDEFAULT)
        x = y = m->made % (steps + 1) * step;
    else if (y == (int)CW_USEDEFAULT)
        y = -32768;                     /* only with a default x (Windows 98 SE) */
    if (cx == (int)CW_USEDEFAULT || !cx)
        cx = r.right - steps * step;
    if (cy == (int)CW_USEDEFAULT || !cy)
        cy = r.bottom - steps * step;
    m->busy++;                          /* it may be activated below */
    HWND h = create_window(ex | WS_EX_MDICHILD, cs->szClass, cs->szTitle, style, x, y, cx, cy, client,
                           (HMENU)(UINT_PTR)(m->first + (UINT)m->n), cs->hOwner, (LPVOID)cs);
    if (M(client) != m)
        return NULL;
    m->busy--;
    if (!h)
        return NULL;
    m->made++;
    if (index_of(m, h) < 0)
        return NULL;
    if (!(style & WS_VISIBLE))
        return h;
    if (listed(m) <= LISTED + 1)
        SendMessageA(client, WM_MDIREFRESHMENU, 0, 0);
    if (!(style & WS_MINIMIZE) || !m->active)
        SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, KEEP | SWP_SHOWWINDOW);
    if ((style & WS_MAXIMIZE) && W(h) && M(client) == m && m->maxed == h) {
        new_frame(h);
        new_frame(GetParent(client));
    }
    return W(h) ? h : NULL;
}

/* CreateWindowEx with WS_EX_MDICHILD: the client's work, as for
 * WM_MDICREATE, so the child gets a MDICREATESTRUCT in lpCreateParams.
 * 0 if the parent is no MDI client. */
int mdi_create_ex(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int cx, int cy, HWND client,
                  HINSTANCE inst, LPVOID param, HWND *made)
{
    struct mdi *m = M(client);
    if (!m)
        return 0;
    MDICREATESTRUCTA cs = {cls, title, inst, x, y, cx, cy, style, (LPARAM)param};
    *made = create_child(client, m, &cs, ex);
    return 1;
}

static void forget(struct mdi *m, HWND h)
{
    int i = index_of(m, h);
    if (i < 0)
        return;
    for (m->n--; i < m->n; i++) {
        struct wnd *w = W(m->kids[i] = m->kids[i + 1]);
        if (w)
            w->menu = (HMENU)(UINT_PTR)(m->first + (UINT)i);
    }
}

/* WM_MDIDESTROY: the next one is activated first; the last one is hidden */
static void destroy_child(HWND client, struct mdi *m, HWND h)
{
    if (m->active == h && !go_next(client, m, h, 0)) {
        ShowWindow(h, SW_HIDE);
        if (M(client) != m)
            return;
        if (m->maxed == h)
            child_not_maxed(client, m);
        SendMessageA(h, WM_NCACTIVATE, FALSE, 0);
        SendMessageA(h, WM_MDIACTIVATE, (WPARAM)h, 0);
        if (M(client) != m)
            return;
        m->active = NULL;
        if (frame_active(client))
            SetFocus(client);
    }
    if (M(client) != m)
        return;
    forget(m, h);
    SendMessageA(client, WM_MDIREFRESHMENU, 0, 0);
    struct wnd *w = W(h);
    if (w && M(client) == m)            /* its ID follows the last one in the menu */
        w->menu = (HMENU)(UINT_PTR)(m->first + (UINT)listed(m));
    DestroyWindow(h);
    ask_scroll(client, M(client));
}

/* ------------------------------------------------------ the scroll bars */

static void ask_scroll(HWND client, struct mdi *m)
{
    if (m && m->bars && !m->calc)
        m->calc = PostMessageA(client, WM_MDICALCCHILDSCROLL, 0, 0);
}

/* The bars come when a child reaches out of the client area and go when
 * none does, or one is maximized. Their range is all of the children and
 * the client area, which is at 0. */
static void calc_scroll(HWND client, struct mdi *m)
{
    struct wnd *w = W(client);
    RECT all, r;
    int maxed = 0, horz = 0, vert = 0;
    rc_set(&all, 0, 0, 0, 0);
    for (struct wnd *k = w->child; k; k = k->next) {
        if (!ISVIS(k))
            continue;
        r = k->wr;
        rc_off(&r, -w->cr.left, -w->cr.top);
        maxed |= (k->style & WS_MAXIMIZE) != 0;
        all.left = imin(all.left, r.left);
        all.top = imin(all.top, r.top);
        all.right = imax(all.right, r.right);
        all.bottom = imax(all.bottom, r.bottom);
    }
    int cx = w->cr.right - w->cr.left, cy = w->cr.bottom - w->cr.top;
    int bx = GetSystemMetrics(SM_CXVSCROLL), by = GetSystemMetrics(SM_CYHSCROLL);
    if (w->style & WS_VSCROLL)
        cx += bx;
    if (w->style & WS_HSCROLL)
        cy += by;
    for (int i = 0; i < 2 && !maxed; i++) {     /* one bar may make the other one needed */
        if (!horz && (all.left < 0 || all.right > cx))
            horz = 1, cy -= by;
        if (!vert && (all.top < 0 || all.bottom > cy))
            vert = 1, cx -= bx;
    }
    SCROLLINFO h = { sizeof h, SIF_ALL, -((UNIT - 1 - all.left) / UNIT), 0, (UINT)((cx + UNIT - 1) / UNIT), 0, 0 };
    SCROLLINFO v = { sizeof v, SIF_ALL, -((UNIT - 1 - all.top) / UNIT), 0, (UINT)((cy + UNIT - 1) / UNIT), 0, 0 };
    h.nMax = imax((all.right + UNIT - 1) / UNIT, (int)h.nPage - 1);
    v.nMax = imax((all.bottom + UNIT - 1) / UNIT, (int)v.nPage - 1);
    sb_set_both(client, horz ? &h : NULL, vert ? &v : NULL);
    (void)m;
}

/* WM_HSCROLL, WM_VSCROLL: a line is three steps, a page one step less than
 * the page of the bar. The thumb moves the children when it is let go. The
 * end of it all makes the range anew. */
static void scroll(HWND client, struct mdi *m, int bar, WPARAM wp)
{
    SCROLLINFO s = { sizeof s, SIF_ALL, 0, 0, 0, 0, 0 };
    if (!(style_of(client) & (bar == SB_VERT ? WS_VSCROLL : WS_HSCROLL)) || !GetScrollInfo(client, bar, &s))
        return;
    int to = s.nPos, page = imax((int)s.nPage - 1, 1);
    switch (LOWORD(wp)) {
    case SB_LINEUP: to -= 3; break;
    case SB_LINEDOWN: to += 3; break;
    case SB_PAGEUP: to -= page; break;
    case SB_PAGEDOWN: to += page; break;
    case SB_THUMBPOSITION: to = (short)HIWORD(wp); break;
    case SB_TOP: to = s.nMin; break;
    case SB_BOTTOM: to = s.nMax; break;
    case SB_ENDSCROLL: calc_scroll(client, m); return;
    default: return;
    }
    to = imax(imin(to, s.nMax - (int)s.nPage + 1), s.nMin);
    if (to == s.nPos)
        return;
    int by = (s.nPos - to) * UNIT;
    int calc = m->calc;
    SetScrollPos(client, bar, to, TRUE);
    m->calc = 1;                        /* the WM_MOVE of the children asks for nothing new */
    ScrollWindow(client, bar == SB_HORZ ? by : 0, bar == SB_VERT ? by : 0, NULL, NULL);
    if (M(client) == m)
        m->calc = calc;
}

EXPORT void WINAPI CalcChildScroll(HWND client, UINT bar)
{
    struct mdi *m = M(client);
    (void)bar;
    if (m)
        calc_scroll(client, m);
}

/* ------------------------------------------------------- "More Windows..." */

static INT_PTR CALLBACK more_proc(HWND d, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND list = GetDlgItem(d, 100);
    if (msg == WM_INITDIALOG) {
        struct mdi *m = (struct mdi *)lp;
        int k = listed(m);
        for (int i = 0; i < k; i++) {
            char t[256];
            GetWindowTextA(m->kids[i], t, sizeof t);
            SendMessageA(list, LB_ADDSTRING, 0, (LPARAM)t);
            SendMessageA(list, LB_SETITEMDATA, (WPARAM)i, (LPARAM)m->kids[i]);
        }
        SendMessageA(list, LB_SETCURSEL, (WPARAM)(k - 1), 0);
        SetFocus(list);
        return FALSE;
    }
    if (msg != WM_COMMAND)
        return FALSE;
    if (LOWORD(wp) == IDOK || (LOWORD(wp) == 100 && HIWORD(wp) == LBN_DBLCLK)) {
        LRESULT at = SendMessageA(list, LB_GETCURSEL, 0, 0);
        EndDialog(d, at < 0 ? 0 : SendMessageA(list, LB_GETITEMDATA, (WPARAM)at, 0));
    } else if (LOWORD(wp) == IDCANCEL)
        EndDialog(d, 0);
    return TRUE;
}

static WORD *put_text(WORD *p, const char *s)
{
    return p + MultiByteToWideChar(CP_ACP, 0, s, -1, (WCHAR *)p, 64);
}

static HWND more_windows(HWND frame, struct mdi *m)
{
    static const struct { DWORD style, ex; short x, y, cx, cy; WORD id, cls; int text; } it[] = {
        { LBS_NOTIFY | WS_BORDER, 0, 6, 6, 128, 92, 100, 0x83, -1 },
        { BS_DEFPUSHBUTTON | WS_TABSTOP, 0, 22, 106, 40, 14, IDOK, 0x80, UI_OK },
        { BS_PUSHBUTTON | WS_TABSTOP, 0, 78, 106, 40, 14, IDCANCEL, 0x80, UI_CANCEL },
    };
    DWORD room[128];
    memset(room, 0, sizeof room);
    DLGTEMPLATE *t = (DLGTEMPLATE *)room;
    t->style = DS_MODALFRAME | DS_SETFONT | DS_CENTERMOUSE | WS_POPUP | WS_VISIBLE | WS_CAPTION | WS_SYSMENU;
    t->cdit = 3;
    t->cx = 143;
    t->cy = 123;
    WORD *p = (WORD *)(t + 1) + 2;      /* no menu, the usual class */
    p = put_text(p, ui_text(UI_SELECT_WINDOW, 0));
    *p++ = 8;
    p = put_text(p, "MS Sans Serif");
    for (int i = 0; i < 3; i++) {
        p = (WORD *)(((UINT_PTR)p + 3) & ~3u);
        DLGITEMTEMPLATE *d = (DLGITEMTEMPLATE *)p;
        d->style = WS_CHILD | WS_VISIBLE | it[i].style;
        d->dwExtendedStyle = it[i].ex;
        d->x = it[i].x; d->y = it[i].y; d->cx = it[i].cx; d->cy = it[i].cy;
        d->id = it[i].id;
        p = (WORD *)(d + 1);
        *p++ = 0xFFFF;
        *p++ = it[i].cls;
        p = put_text(p, it[i].text < 0 ? "" : ui_text(it[i].text, 0));
        *p++ = 0;
    }
    return (HWND)DialogBoxIndirectParamA(NULL, t, frame, more_proc, (LPARAM)m);
}

/* --------------------------------------------------------- the procedures */

static LRESULT set_menu(HWND client, struct mdi *m, HMENU bar, HMENU window)
{
    HWND frame = GetParent(client);
    struct wnd *f = W(frame);
    HMENU old = GetMenu(frame);
    if (!f)
        return 0;
    if (m->maxed)
        bar_remove(frame, m);
    if (bar)
        f->menu = bar;                  /* the program calls DrawMenuBar */
    else if (window != m->window_menu)  /* the same bar with another Window menu */
        menu_swap_popup(old, m->window_menu, window);
    if (window != m->window_menu) {
        if (m->window_menu)
            menu_clear(m);
        m->window_menu = window;
        menu_refresh(m);
    }
    if (m->maxed) {
        bar_add(frame, m);
        if (W(m->maxed))
            new_frame(m->maxed);
    }
    return (LRESULT)old;
}

static LRESULT CALLBACK client_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    struct mdi *m = M(h);
    if (!m && msg != WM_NCCREATE)
        return msg >= WM_MDICREATE && msg <= WM_MDIREFRESHMENU ? 0 : DefWindowProcA(h, msg, wp, lp);
    switch (msg) {
    case WM_NCCREATE: {
        CLIENTCREATESTRUCT *cc = ((CREATESTRUCTA *)lp)->lpCreateParams;
        struct wnd *w = W(h);
        if (m || !(m = mem_alloc(sizeof *m)))
            return FALSE;
        w->mdi = m;
        if (cc)
            m->window_menu = cc->hWindowMenu, m->first = cc->idFirstChild;
        m->own_styles = (w->style & MDIS_ALLCHILDSTYLES) != 0;
        m->bars = (w->style & (WS_HSCROLL | WS_VSCROLL)) != 0;
        w->style &= ~(WS_HSCROLL | WS_VSCROLL);
        break;
    }
    case WM_NCDESTROY:
        W(h)->mdi = NULL;
        mem_free(m->kids);
        mem_free(m->title);
        mem_free(m);
        break;
    case WM_MDICREATE:
        return (LRESULT)create_child(h, m, (const MDICREATESTRUCTA *)lp, 0);
    case WM_MDIDESTROY:
        if (index_of(m, (HWND)wp) >= 0)
            destroy_child(h, m, (HWND)wp);
        return 0;
    case WM_MDIACTIVATE:
        if ((HWND)wp != m->active && index_of(m, (HWND)wp) >= 0)
            SetWindowPos((HWND)wp, HWND_TOP, 0, 0, 0, 0, KEEP);
        return 0;
    case WM_MDIGETACTIVE:
        if (lp)
            *(BOOL *)lp = m->maxed != NULL;
        return (LRESULT)m->active;
    case WM_MDINEXT:
        if (!wp)
            wp = (WPARAM)m->active;
        if (wp && index_of(m, (HWND)wp) >= 0)
            go_next(h, m, (HWND)wp, lp != 0);
        return 0;
    case WM_MDIMAXIMIZE: ShowWindow((HWND)wp, SW_MAXIMIZE); return 0;
    case WM_MDIRESTORE: ShowWindow((HWND)wp, SW_RESTORE); return 0;
    case WM_MDITILE: return arrange_windows(h, (UINT)wp, NULL, 0, NULL, 1);
    case WM_MDICASCADE: return arrange_windows(h, (UINT)wp, NULL, 0, NULL, 0);
    case WM_MDIICONARRANGE: PostMessageA(h, WM_MDICALCCHILDSCROLL, ARRANGE, 0); return 0;
    case WM_MDISETMENU: return set_menu(h, m, (HMENU)wp, (HMENU)lp);
    case WM_MDIREFRESHMENU: menu_refresh(m); return (LRESULT)GetMenu(GetParent(h));
    case WM_MDICALCCHILDSCROLL:
        if (wp == ARRANGE) {
            ArrangeIconicWindows(h);
            return 0;
        }
        m->calc = 1;                    /* the WM_SIZE for a bar asks for nothing new */
        calc_scroll(h, m);
        if ((m = M(h)) != NULL)
            m->calc = 0;
        return 0;
    case WM_HSCROLL: scroll(h, m, SB_HORZ, wp); return 0;
    case WM_VSCROLL: scroll(h, m, SB_VERT, wp); return 0;
    case WM_SIZE:
        if (IsWindow(m->maxed)) {       /* a maximized child keeps filling the client */
            RECT r;
            max_place(h, m->maxed, &r);
            SetWindowPos(m->maxed, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ask_scroll(h, M(h));
        break;
    case WM_NCACTIVATE:
        if (m->active)
            SendMessageA(m->active, WM_NCACTIVATE, wp, lp);
        return TRUE;
    case WM_SETFOCUS:
        if (m->active && !IsIconic(m->active))
            SetFocus(m->active);
        return 0;
    case WM_PARENTNOTIFY:
        if (LOWORD(wp) == WM_CREATE) {
            struct wnd *k = W((HWND)lp);
            if (k && (k->exstyle & WS_EX_MDICHILD) && m->n < m->cap && index_of(m, k->h) < 0)
                m->kids[m->n++] = k->h;
        } else if (LOWORD(wp) == WM_DESTROY) {  /* also without WM_MDIDESTROY */
            forget(m, (HWND)lp);
            if (m->active == (HWND)lp)
                m->active = NULL;
            if (m->maxed == (HWND)lp) {         /* the frame shows it until another one is active */
                menu_swap_popup(GetMenu(GetParent(h)), W((HWND)lp) ? W((HWND)lp)->sysmenu : NULL, NULL);
                m->maxed = GONE;
            }
        }
        return 0;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

void mdi_register(void)
{
    register_builtin("MDIClient", client_proc, 0, 22, (HBRUSH)(COLOR_APPWORKSPACE + 1));
}

EXPORT HWND WINAPI CreateMDIWindowA(LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int cx, int cy,
                                    HWND client, HINSTANCE inst, LPARAM lp)
{
    MDICREATESTRUCTA cs = {cls, title, inst, x, y, cx, cy, style, lp};
    struct mdi *m = M(client);
    return m ? create_child(client, m, &cs, 0) : NULL;
}

EXPORT LRESULT WINAPI DefFrameProcA(HWND h, HWND client, UINT msg, WPARAM wp, LPARAM lp)
{
    struct mdi *m = client ? M(client) : NULL;
    if (m)
        switch (msg) {
        case WM_COMMAND: {
            UINT i = LOWORD(wp) - m->first;
            if (i == LISTED && listed(m) > LISTED) {
                HWND k = more_windows(h, m);
                if (k && M(client) == m)
                    SendMessageA(client, WM_MDIACTIVATE, (WPARAM)k, 0);
                return 0;
            }
            if (i < LISTED && i < (UINT)m->n) {
                SendMessageA(client, WM_MDIACTIVATE, (WPARAM)m->kids[i], 0);
                return 0;
            }
            /* the menu bar's part that is the maximized child's */
            if (m->maxed && IsWindow(m->maxed))
                switch (LOWORD(wp)) {
                case SC_SIZE: case SC_MOVE: case SC_MINIMIZE: case SC_MAXIMIZE: case SC_NEXTWINDOW: case SC_PREVWINDOW:
                case SC_CLOSE: case SC_RESTORE:
                    return SendMessageA(m->maxed, WM_SYSCOMMAND, LOWORD(wp), lp);
                }
            break;
        }
        case WM_SETTEXT:
            if (!m->maxed)
                break;
            keep_title(m, lp ? (const char *)lp : "");
            show_title(h, m);
            return TRUE;
        case WM_NCACTIVATE:
            SendMessageA(client, WM_NCACTIVATE, wp, lp);
            break;
        }
    if (client)
        switch (msg) {
        case WM_SETFOCUS:
            SetFocus(client);
            return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED)
                MoveWindow(client, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
            return 0;
        }
    return DefWindowProcA(h, msg, wp, lp);
}

EXPORT LRESULT WINAPI DefMDIChildProcA(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND client = GetParent(h);
    struct mdi *m = M(client);
    if (!m)
        return DefWindowProcA(h, msg, wp, lp);
    switch (msg) {
    case WM_CHILDACTIVATE:
        now_active(client, m, h);
        return 0;
    case WM_SETFOCUS:
        now_active(client, m, h);
        break;
    case WM_CLOSE:
        SendMessageA(client, WM_MDIDESTROY, (WPARAM)h, 0);
        return 0;
    case WM_SETTEXT: {
        LRESULT r = DefWindowProcA(h, msg, wp, lp);
        int i = index_of(m, h);
        if (i >= 0 && i < LISTED && i < listed(m)) {
            char s[300];
            item_text(i, h, s, sizeof s);
            if (GetMenuState(m->window_menu, m->first + (UINT)i, MF_BYCOMMAND) != (UINT)-1)
                ModifyMenuA(m->window_menu, m->first + (UINT)i, MF_BYCOMMAND | MF_STRING, m->first + (UINT)i, s);
            menu_check(m);
        }
        if (m->maxed == h)
            show_title(GetParent(client), m);
        return r;
    }
    case WM_SYSCOMMAND:
        switch (wp & 0xFFF0) {
        case SC_NEXTWINDOW: case SC_PREVWINDOW:
            SendMessageA(client, WM_MDINEXT, (WPARAM)h, (wp & 0xFFF0) == SC_PREVWINDOW);
            return 0;
        case SC_MOVE: case SC_SIZE:
            if (m->maxed == h)
                return 0;
            break;
        case SC_MAXIMIZE:
            if (m->maxed == h)          /* it is already: the frame */
                return SendMessageA(GetParent(client), msg, wp, lp);
            break;
        }
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        RECT r;
        LRESULT res = DefWindowProcA(h, msg, wp, lp);
        max_place(client, h, &r);
        mm->ptMaxPosition.x = r.left;
        mm->ptMaxPosition.y = r.top;
        mm->ptMaxSize.x = r.right - r.left;
        mm->ptMaxSize.y = r.bottom - r.top;
        return res;
    }
    case WM_SIZE:
        if (wp == SIZE_MAXIMIZED)
            child_maxed(client, m, h);
        else if (m->maxed == h)
            child_not_maxed(client, m);
        ask_scroll(client, M(client));
        break;
    case WM_MOVE:
        ask_scroll(client, m);
        break;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

/* Ctrl+F4, Ctrl+F6, Ctrl+Tab and with Shift: the active child's */
EXPORT BOOL WINAPI TranslateMDISysAccel(HWND client, LPMSG msg)
{
    struct mdi *m = M(client);
    WPARAM cmd;
    if (!m || !msg || !m->active || (msg->message != WM_KEYDOWN && msg->message != WM_SYSKEYDOWN) ||
        GetKeyState(VK_CONTROL) >= 0 || GetKeyState(VK_MENU) < 0)
        return FALSE;
    if (msg->wParam == VK_F4)
        cmd = SC_CLOSE;
    else if (msg->wParam == VK_F6 || msg->wParam == VK_TAB)
        cmd = GetKeyState(VK_SHIFT) < 0 ? SC_PREVWINDOW : SC_NEXTWINDOW;
    else
        return FALSE;
    SendMessageA(m->active, WM_SYSCOMMAND, cmd, (LPARAM)msg->wParam);
    return TRUE;
}
