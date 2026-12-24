/* USER32.DLL for win98rw: what programs ask about windows (their frame,
 * title bar, thread, module), and small calls about one: flashing, bringing
 * it to the front, the desktop's paint, the start of a drag.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* a visible child, disabled or transparent ones too; a group box only when
 * there is nothing else, then the lowest */
EXPORT HWND WINAPI RealChildWindowFromPoint(HWND h, POINT p)
{
    struct wnd *w = W(h), *group = NULL;
    if (!w)
        return NULL;
    p.x += w->cr.left;
    p.y += w->cr.top;
    if (!PtInRect(&w->wr, p))
        return NULL;
    for (struct wnd *c = w->child; c; c = c->next) {
        if (!ISVIS(c) || !PtInRect(&c->wr, p))
            continue;
        if (!is_groupbox(c))
            return c->h;
        group = c;
    }
    return group ? group->h : h;
}
EXPORT UINT WINAPI RealGetWindowClassA(HWND h, LPSTR out, UINT n) { return (UINT)GetClassNameA(h, out, (int)n); }
#undef RealGetWindowClass
EXPORT UINT WINAPI RealGetWindowClass(HWND h, LPSTR out, UINT n) { return RealGetWindowClassA(h, out, n); }

EXPORT UINT WINAPI GetWindowModuleFileNameA(HWND h, LPSTR out, UINT n)
{
    struct wnd *w = W(h);
    if (!w)
        return fail(ERROR_INVALID_WINDOW_HANDLE);
    /* only the caller's own modules can be named (as Windows 98) */
    if (w->pid != GetCurrentProcessId())
        return 0;
    return GetModuleFileNameA(w->inst, out, n);
}

EXPORT BOOL WINAPI AnyPopup(void)
{
    for (struct wnd *w = desktop->child; w; w = w->next)
        if (ISVIS(w) && (w->owner || (w->style & WS_POPUP)))
            return TRUE;
    return FALSE;
}

EXPORT BOOL WINAPI GetWindowInfo(HWND h, PWINDOWINFO wi)
{
    struct wnd *w = W(h);
    if (!w || !wi)
        return fail(ERROR_INVALID_WINDOW_HANDLE);
    wi->rcWindow = w->wr;
    wi->rcClient = w->cr;
    wi->dwStyle = w->style;
    wi->dwExStyle = w->exstyle;
    wi->dwWindowStatus = GetActiveWindow() == h ? WS_ACTIVECAPTION : 0;
    wi->cxWindowBorders = (UINT)(w->cr.left - w->wr.left);
    wi->cyWindowBorders = (UINT)(w->wr.bottom - w->cr.bottom);
    wi->atomWindowType = w->cls ? w->cls->atom : 0;
    wi->wCreatorVersion = 0x0400;
    return TRUE;
}

EXPORT BOOL WINAPI GetTitleBarInfo(HWND h, PTITLEBARINFO ti)
{
    struct wnd *w = W(h);
    if (!w || !ti || ti->cbSize != sizeof *ti)
        return fail(ERROR_INVALID_PARAMETER);
    memset(ti->rgstate, 0, sizeof ti->rgstate);
    ti->rcTitleBar = w->wr;
    if ((w->style & WS_CAPTION) != WS_CAPTION) {
        ti->rcTitleBar.bottom = ti->rcTitleBar.top;
        ti->rgstate[0] = STATE_SYSTEM_INVISIBLE;
        for (int i = 2; i < 6; i++)
            ti->rgstate[i] = STATE_SYSTEM_INVISIBLE;
        return TRUE;
    }
    int bx = (int)GetSystemMetrics(w->style & WS_THICKFRAME ? SM_CXFRAME : SM_CXDLGFRAME);
    int by = (int)GetSystemMetrics(w->style & WS_THICKFRAME ? SM_CYFRAME : SM_CYDLGFRAME);
    int cap = (int)GetSystemMetrics(w->exstyle & WS_EX_TOOLWINDOW ? SM_CYSMCAPTION : SM_CYCAPTION) - 1;
    ti->rcTitleBar.left += bx;
    ti->rcTitleBar.right -= bx;
    ti->rcTitleBar.top += by;
    ti->rcTitleBar.bottom = ti->rcTitleBar.top + cap;
    ti->rgstate[0] = GetActiveWindow() == h ? STATE_SYSTEM_FOCUSABLE : 0;
    ti->rgstate[2] = w->style & WS_MINIMIZEBOX ? 0 : STATE_SYSTEM_INVISIBLE;   /* minimize */
    ti->rgstate[3] = w->style & WS_MAXIMIZEBOX ? 0 : STATE_SYSTEM_INVISIBLE;   /* maximize */
    ti->rgstate[4] = STATE_SYSTEM_INVISIBLE;                                   /* help */
    ti->rgstate[5] = w->style & WS_SYSMENU ? 0 : STATE_SYSTEM_INVISIBLE;       /* close */
    return TRUE;
}

EXPORT BOOL WINAPI GetGUIThreadInfo(DWORD tid, LPGUITHREADINFO gi)
{
    if (!gi || gi->cbSize != sizeof *gi)
        return fail(ERROR_INVALID_PARAMETER);
    memset(&gi->flags, 0, sizeof *gi - sizeof gi->cbSize);
    HWND fg = GetForegroundWindow();
    if (tid && fg && GetWindowThreadProcessId(fg, NULL) != tid && tid != GetCurrentThreadId())
        return TRUE;
    gi->hwndActive = tid == GetCurrentThreadId() ? GetActiveWindow() : fg;
    gi->hwndFocus = GetFocus();
    gi->hwndCapture = GetCapture();
    gi->hwndMenuOwner = menu_owner(tid ? tid : GetCurrentThreadId(), &gi->flags);
    POINT cp;
    if (GetCaretPos(&cp) && gi->hwndFocus) {
        gi->hwndCaret = gi->hwndFocus;
        gi->flags |= GUI_CARETBLINKING;
        gi->rcCaret.left = gi->rcCaret.right = cp.x;
        gi->rcCaret.top = gi->rcCaret.bottom = cp.y;
    }
    return TRUE;
}

/* the items that a column of a list box has room for */
EXPORT DWORD WINAPI GetListBoxInfo(HWND h)
{
    struct wnd *w = W(h);
    if (!w || !w->cls || w->cls->wc.lpfnWndProc != listbox_proc)
        return fail(ERROR_INVALID_WINDOW_HANDLE);
    return (DWORD)list_rows(w);
}

/* Windows 98 asks the taskbar for this; the caller's own Alt+Tab list is
 * not shown by ours, so there is none to describe: FALSE and no error
 * set, as there. Its name has no A on Windows 98; the header adds one. */
EXPORT BOOL WINAPI GetAltTabInfoA(HWND h, int i, PALTTABINFO a, LPSTR t, UINT n)
{
    (void)h; (void)i; (void)a; (void)t; (void)n;
    return FALSE;
}
#undef GetAltTabInfo
EXPORT BOOL WINAPI GetAltTabInfo(HWND h, int i, PALTTABINFO a, LPSTR t, UINT n) { return GetAltTabInfoA(h, i, a, t, n); }

EXPORT BOOL WINAPI FlashWindowEx(PFLASHWINFO f)
{
    if (!f || f->cbSize != sizeof *f)
        return fail(ERROR_INVALID_PARAMETER);
    return FlashWindow(f->hwnd, f->dwFlags != FLASHW_STOP);    /* once */
}

EXPORT VOID WINAPI SwitchToThisWindow(HWND h, BOOL alt)
{
    (void)alt;
    if (IsIconic(h))
        ShowWindow(h, SW_RESTORE);
    SetForegroundWindow(h);
}

/* no animation: the window simply appears where it goes (Windows 98
 * also skips it when the user has turned window animation off) */
EXPORT BOOL WINAPI DrawAnimatedRects(HWND h, int id, const RECT *from, const RECT *to)
{
    (void)h; (void)id; (void)from; (void)to;
    return TRUE;
}

EXPORT_TURN BOOL WINAPI PaintDesktop(HDC dc)
{
    USER_TURN;
    RECT r;
    if (GetClipBox(dc, &r) == ERROR)
        return FALSE;
    FillRect(dc, &r, GetSysColorBrush(COLOR_DESKTOP));
    return TRUE;
}

/* the mouse moves more than SM_CXDRAG/SM_CYDRAG from p with the left
 * button down: TRUE; the button goes up or Esc: FALSE */
EXPORT BOOL WINAPI DragDetect(HWND h, POINT p)
{
    /* p is in h's client area, whatever the documentation says (SE): the
     * place in the messages is compared with it as it is */
    int dx = GetSystemMetrics(SM_CXDRAG), dy = GetSystemMetrics(SM_CYDRAG);
    MSG m;
    if (GetKeyState(VK_LBUTTON) >= 0 && GetKeyState(VK_RBUTTON) >= 0 && GetKeyState(VK_MBUTTON) >= 0)
        return FALSE;                   /* nothing is held: no release would end the wait */
    SetCapture(h);
    for (;;) {
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            break;
        }
        if (m.message == WM_LBUTTONUP)
            break;
        if (m.message == WM_MOUSEMOVE) {
            if (iabs((short)LOWORD(m.lParam) - p.x) >= dx || iabs((short)HIWORD(m.lParam) - p.y) >= dy) {
                ReleaseCapture();
                return TRUE;
            }
        } else if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE)
            break;
        else
            DispatchMessageA(&m);
    }
    ReleaseCapture();
    return FALSE;
}

EXPORT int WINAPI EnumPropsExA(HWND h, PROPENUMPROCEXA fn, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w || !fn)
        return -1;
    int r = -1;
    for (int i = w->nprops - 1; i >= 0; i--)    /* the callback may remove the one it is given */
        if (i < w->nprops) {
            r = fn(h, (LPSTR)(u32)w->props[i].a, w->props[i].v, lp);
            if (!r)
                break;
        }
    return r;
}
static BOOL CALLBACK enum_props_cb(HWND h, LPSTR s, HANDLE v, ULONG_PTR lp)
{
    return ((PROPENUMPROCA)lp)(h, s, v);
}
EXPORT int WINAPI EnumPropsA(HWND h, PROPENUMPROCA fn)
{
    return EnumPropsExA(h, enum_props_cb, (LPARAM)fn);
}

EXPORT BOOL WINAPI AnimateWindow(HWND h, DWORD t, DWORD f)
{
    ShowWindow(h, (f & AW_HIDE) ? SW_HIDE : (f & AW_ACTIVATE) ? SW_SHOW : SW_SHOWNA);
    return TRUE;
}
