/* USER32.DLL for win98rw: the multiple document interface.
 *
 * An MDICLIENT window holds MDI child windows, which are ordinary
 * captioned child windows. The client tracks the active child, keeps a
 * maximized child filling it, and numbers the children from the
 * idFirstChild of its CLIENTCREATESTRUCT (the frame's WM_COMMAND for one
 * of those ids activates that child). There is no window list in the
 * "Window" menu and no menu bar merging of a maximized child's buttons.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

#define MAX_KIDS 64

struct mdi {
    HWND active;
    int swapping;                   /* the maximized state goes from one child to another */
    HMENU frame_menu, window_menu;
    UINT first;
    int n;
    HWND kids[MAX_KIDS];            /* creation order: kids[i] has id first + i */
};

/* the MDI state of an MDI client window (kept in struct wnd: the
 * program may use the window's extra bytes); NULL for any other window */
static struct mdi *M(HWND client)
{
    struct wnd *w = client ? W(client) : NULL;
    return w ? (struct mdi *)w->mdi : NULL;
}

static void forget(struct mdi *m, HWND h)
{
    int i, j = 0;
    for (i = 0; i < m->n; i++)
        if (m->kids[i] != h && IsWindow(m->kids[i])) {
            m->kids[j] = m->kids[i];
            if (j != i)
                SetWindowLongA(m->kids[j], GWL_ID, m->first + j);
            j++;
        }
    m->n = j;
    if (m->active == h)
        m->active = NULL;
}

static void mdi_activate(HWND client, struct mdi *m, HWND h)
{
    HWND old = m->active;
    if (old && !IsWindow(old))
        old = m->active = NULL;
    /* restored or maximized below, a child gets WM_CHILDACTIVATE and asks
     * to be the active one: two maximized children would do it for ever */
    if (old == h || m->swapping)
        return;
    int maxed = old && (GetWindowLongA(old, GWL_STYLE) & WS_MAXIMIZE);
    m->active = h;
    if (old)
        SendMessageA(old, WM_NCACTIVATE, FALSE, 0), SendMessageA(old, WM_MDIACTIVATE, (WPARAM)old, (LPARAM)h);
    if (h) {
        SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        if (maxed) {
            m->swapping = 1;
            ShowWindow(old, SW_RESTORE), ShowWindow(h, SW_MAXIMIZE);
            m->swapping = 0;
        }
        SendMessageA(h, WM_NCACTIVATE, TRUE, 0);
        SendMessageA(h, WM_MDIACTIVATE, (WPARAM)old, (LPARAM)h);
        if (GetFocus() != h && !IsChild(h, GetFocus()))
            SetFocus(h);
    }
    (void)client;
}

static HWND next_of(struct mdi *m, HWND from, int prev)
{
    int i, k = -1;
    if (!m->n)
        return NULL;
    for (i = 0; i < m->n; i++)
        if (m->kids[i] == from)
            k = i;
    if (k < 0)
        return m->kids[0];
    return m->kids[(k + (prev ? m->n - 1 : 1)) % m->n];
}

static HWND create_child(HWND client, struct mdi *m, const MDICREATESTRUCTA *cs, DWORD ex)
{
    RECT r;
    GetClientRect(client, &r);
    int x = cs->x, y = cs->y, cx = cs->cx, cy = cs->cy;
    int step = GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYFRAME);
    if (x == (int)CW_USEDEFAULT)
        x = y = (m->n % 8) * step;
    if (cx == (int)CW_USEDEFAULT || !cx)
        cx = r.right * 3 / 4, cy = r.bottom * 3 / 4;
    if (m->n >= MAX_KIDS)
        return NULL;
    /* A client with MDIS_ALLCHILDSTYLES (MFC's) takes the child's styles as
     * they are, and one created hidden is neither shown nor activated: the
     * program does both when the child is ready. */
    DWORD style = cs->style | WS_CHILD | WS_CLIPSIBLINGS;
    if (!(GetWindowLongA(client, GWL_STYLE) & MDIS_ALLCHILDSTYLES))
        style |= WS_VISIBLE | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    int maxed = (style & WS_MAXIMIZE) || (m->active && (GetWindowLongA(m->active, GWL_STYLE) & WS_MAXIMIZE));
    style &= ~(WS_MAXIMIZE | WS_POPUP);
    UINT id = m->first + m->n;
    HWND h = create_window(ex | WS_EX_MDICHILD, cs->szClass, cs->szTitle, style & ~WS_VISIBLE, x, y, cx, cy,
                           client, (HMENU)(UINT_PTR)id, cs->hOwner, (LPVOID)cs);
    if (!h)
        return NULL;
    m->kids[m->n++] = h;
    if (!(style & WS_VISIBLE))
        return h;
    if (maxed)
        ShowWindow(h, SW_MAXIMIZE);
    else if (style & WS_MINIMIZE)
        ShowWindow(h, SW_SHOWMINNOACTIVE);
    else
        ShowWindow(h, SW_SHOW);
    mdi_activate(client, m, h);
    return h;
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

static void arrange(HWND client, struct mdi *m, int tile)
{
    RECT r;
    int i, n = 0, step = GetSystemMetrics(SM_CYCAPTION) + GetSystemMetrics(SM_CYFRAME);
    GetClientRect(client, &r);
    for (i = 0; i < m->n; i++)
        if (IsWindowVisible(m->kids[i]) && !IsIconic(m->kids[i]))
            n++;
    int k = 0;
    for (i = 0; i < m->n; i++) {
        HWND h = m->kids[i];
        if (!IsWindowVisible(h) || IsIconic(h))
            continue;
        if (GetWindowLongA(h, GWL_STYLE) & WS_MAXIMIZE)
            ShowWindow(h, SW_RESTORE);
        if (tile)
            MoveWindow(h, 0, r.bottom * k / n, r.right, r.bottom / n, TRUE);
        else
            MoveWindow(h, k * step, k * step, r.right * 3 / 4, r.bottom * 3 / 4, TRUE);
        k++;
    }
}

static LRESULT CALLBACK client_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    struct mdi *m = M(h);
    switch (msg) {
    case WM_NCCREATE:
        m = mem_alloc(sizeof *m);
        if (!m)
            return FALSE;
        W(h)->mdi = m;
        {
            CREATESTRUCTA *c = (CREATESTRUCTA *)lp;
            CLIENTCREATESTRUCT *cc = c->lpCreateParams;
            if (cc)
                m->window_menu = cc->hWindowMenu, m->first = cc->idFirstChild;
            if (c->hwndParent)
                m->frame_menu = GetMenu(c->hwndParent);
        }
        break;
    case WM_NCDESTROY:
        if (m)
            mem_free(m), W(h)->mdi = NULL;
        break;
    case WM_MDICREATE:
        return m ? (LRESULT)create_child(h, m, (const MDICREATESTRUCTA *)lp, 0) : 0;
    case WM_MDIDESTROY:
        if (m && IsChild(h, (HWND)wp)) {
            HWND d = (HWND)wp;
            if (m->active == d) {
                HWND n = next_of(m, d, 0);
                forget(m, d);
                mdi_activate(h, m, n != d ? n : NULL);
            } else
                forget(m, d);
            DestroyWindow(d);
        }
        return 0;
    case WM_MDIACTIVATE:
        if (m && IsChild(h, (HWND)wp))
            mdi_activate(h, m, (HWND)wp);
        return 0;
    case WM_MDIGETACTIVE:
        if (!m)
            return 0;
        if (m->active && !IsWindow(m->active))
            forget(m, m->active);
        if (lp)
            *(BOOL *)lp = m->active && (GetWindowLongA(m->active, GWL_STYLE) & WS_MAXIMIZE);
        return (LRESULT)m->active;
    case WM_MDINEXT:
        if (m) {
            HWND n = next_of(m, wp ? (HWND)wp : m->active, lp != 0);
            if (n)
                mdi_activate(h, m, n);
        }
        return 0;
    case WM_MDIMAXIMIZE: ShowWindow((HWND)wp, SW_MAXIMIZE); return 0;
    case WM_MDIRESTORE: ShowWindow((HWND)wp, SW_RESTORE); return 0;
    case WM_MDITILE: if (m) arrange(h, m, 1); return TRUE;
    case WM_MDICASCADE: if (m) arrange(h, m, 0); return TRUE;
    case WM_MDIICONARRANGE: return 0;
    case WM_MDISETMENU:
        if (!m)
            return 0;
        {
            HMENU old = m->frame_menu;
            if (wp && (HMENU)wp != old) {
                m->frame_menu = (HMENU)wp;
                SetMenu(GetParent(h), (HMENU)wp);
            }
            if (lp)
                m->window_menu = (HMENU)lp;
            return (LRESULT)old;
        }
    case WM_MDIREFRESHMENU:
        return m ? (LRESULT)m->frame_menu : 0;
    case WM_SIZE:
        if (m && m->active && IsWindow(m->active) && (GetWindowLongA(m->active, GWL_STYLE) & WS_MAXIMIZE)) {
            /* a maximized child keeps filling the client */
            ShowWindow(m->active, SW_RESTORE);
            ShowWindow(m->active, SW_MAXIMIZE);
        }
        break;
    case WM_SETFOCUS:
        if (m && m->active && IsWindow(m->active))
            SetFocus(m->active);
        return 0;
    case WM_PARENTNOTIFY:
        if (m && LOWORD(wp) == WM_DESTROY)
            forget(m, (HWND)lp);
        break;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

void mdi_register(void)
{
    register_builtin("MDIClient", client_proc, 0, sizeof(void *), (HBRUSH)(COLOR_APPWORKSPACE + 1));
}

EXPORT HWND WINAPI CreateMDIWindowA(LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int cx, int cy,
                                    HWND client, HINSTANCE inst, LPARAM lp)
{
    MDICREATESTRUCTA cs = {cls, title, inst, x, y, cx, cy, style, lp};
    return (HWND)SendMessageA(client, WM_MDICREATE, 0, (LPARAM)&cs);
}

EXPORT LRESULT WINAPI DefFrameProcA(HWND h, HWND client, UINT msg, WPARAM wp, LPARAM lp)
{
    struct mdi *m = client ? M(client) : NULL;
    switch (msg) {
    case WM_COMMAND:
        if (m && LOWORD(wp) >= m->first && LOWORD(wp) < m->first + (UINT)m->n && !HIWORD(wp)) {
            mdi_activate(client, m, m->kids[LOWORD(wp) - m->first]);
            return 0;
        }
        break;
    case WM_SETFOCUS:
        if (client) {
            SetFocus(client);
            return 0;
        }
        break;
    case WM_SIZE:
        if (client) {
            MoveWindow(client, 0, 0, LOWORD(lp), HIWORD(lp), TRUE);
            return 0;
        }
        break;
    case WM_NCACTIVATE:
        if (m && m->active && IsWindow(m->active))
            SendMessageA(m->active, WM_NCACTIVATE, wp, 0);
        break;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

EXPORT LRESULT WINAPI DefMDIChildProcA(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    HWND client = GetParent(h);
    switch (msg) {
    case WM_CHILDACTIVATE:
    case WM_SETFOCUS:
        if (client && (HWND)SendMessageA(client, WM_MDIGETACTIVE, 0, 0) != h)
            SendMessageA(client, WM_MDIACTIVATE, (WPARAM)h, 0);
        break;
    case WM_CLOSE:
        SendMessageA(client, WM_MDIDESTROY, (WPARAM)h, 0);
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_NEXTWINDOW || (wp & 0xFFF0) == SC_PREVWINDOW) {
            SendMessageA(client, WM_MDINEXT, 0, (wp & 0xFFF0) == SC_PREVWINDOW);
            return 0;
        }
        break;
    case WM_GETMINMAXINFO:
    case WM_MENUCHAR:
        break;
    }
    return DefWindowProcA(h, msg, wp, lp);
}
