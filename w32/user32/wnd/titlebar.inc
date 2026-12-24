/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c: the title buttons under the mouse, and "What's this?" help. */

/* one button again, down or up */
static void button_draw(struct wnd *w, int hit, int down)
{
    struct caps c;
    caption_buttons(w, &c);
    HDC dc = dc_cache_for(w, WHOLE_WINDOW);
    gdi_cursor(mouse_x, mouse_y, 0);
    if (hit == HTCLOSE)
        title_button(dc, &c.close, DFCS_CAPTIONCLOSE, 1, down);
    else if (hit == HTHELP)
        title_button(dc, &c.help, DFCS_CAPTIONHELP, 1, down);
    else if (hit == HTMAXBUTTON)
        title_button(dc, &c.max, (w->style & WS_MAXIMIZE) ? DFCS_CAPTIONRESTORE : DFCS_CAPTIONMAX, 1, down);
    else
        title_button(dc, &c.min, w->iconic ? DFCS_CAPTIONRESTORE : DFCS_CAPTIONMIN, 1, down);
    DeleteDC(dc);
}

/* A press on a title button: it is down while the pointer is on it, and the
 * command comes when it is let go there. A program that sent the message
 * itself holds no button, which counts as letting go at once. */
static void button_track(struct wnd *w, int hit, WPARAM command, LPARAM lp)
{
    HWND h = w->h;
    POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
    int on = 1, done = 0;
    MSG m;
    SetCapture(h);
    button_draw(w, hit, 1);
    while (!done && W(h) && capture_w == w) {
        if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE) && !(mouse_buttons_down() & 1))
            break;
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            on = 0;
            break;
        }
        switch (m.message) {
        case WM_MOUSEMOVE: case WM_LBUTTONUP: case WM_NCMOUSEMOVE: case WM_NCLBUTTONUP: {     /* NC: from before the capture */
            p.x = (short)LOWORD(m.lParam); p.y = (short)HIWORD(m.lParam);
            if (m.message >= WM_MOUSEFIRST)
                ClientToScreen(m.hwnd, &p);
            done = m.message == WM_LBUTTONUP || m.message == WM_NCLBUTTONUP;
            if (!W(h))
                break;
            int now = hit_test(w, p.x, p.y) == hit;
            if (now != on)
                button_draw(w, hit, on = now);
            break;
        }
        case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
            break;
        default:
            DispatchMessageA(&m);
        }
    }
    if (!W(h))
        return;
    if (capture_w != w)                 /* taken away: no command */
        on = 0;
    else
        ReleaseCapture();
    if (on && W(h)) {
        button_draw(w, hit, 0);
        SendMessageA(h, WM_SYSCOMMAND, command, lp);
    } else if (W(h))
        nc_paint(w);
}

/* WM_HELP for a window or a menu item, with the pointer's place */
void help_send(HWND h, int type, int id, HANDLE item)
{
    HELPINFO hi = { sizeof hi, type, id, item, type == HELPINFO_WINDOW ? GetWindowContextHelpId((HWND)item) : 0, { 0, 0 } };
    GetCursorPos(&hi.MousePos);
    SendMessageA(h, WM_HELP, 0, (LPARAM)&hi);
}

static struct wnd *root_of(struct wnd *w)
{
    while (ISCHILD(w))
        w = w->parent;
    return w;
}

/* The click that ends the help mode. On a control it asks that for help; a
 * disabled one's parent is asked about it. Anywhere else, controls the mouse
 * goes through (static text, group boxes) among it, it is a usual click. */
static int help_click(struct wnd *w, POINT p)
{
    int hit;
    struct wnd *t = window_hit(p.x, p.y, 1, &hit);
    if (!t || root_of(t) != root_of(w))
        return 0;
    HWND item = t->h;
    POINT c = { p.x - t->cr.left, p.y - t->cr.top };
    HWND k = ChildWindowFromPointEx(t->h, c, CWP_SKIPINVISIBLE);
    if (k && k != t->h && !IsWindowEnabled(k))
        item = k;
    if (item == w->h)
        return 0;
    help_send(t->h, HELPINFO_WINDOW, GetDlgCtrlID(item), item);
    return 1;
}

/* SC_CONTEXTHELP: the pointer gets a question mark over the window until
 * the next click or Escape. The window hears WM_MOUSEMOVE with the place on
 * the screen, and the keys. */
static void help_mode(struct wnd *w)
{
    HWND h = w->h;
    HCURSOR help = LoadCursorA(NULL, IDC_HELP), arrow = LoadCursorA(NULL, IDC_ARROW);
    int click = 0;
    POINT p;
    MSG m;
    SetCapture(h);
    track_cursor = help;
    SetCursor(help);
    while (W(h) && capture_w == w) {
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            break;
        }
        if (m.message == WM_KEYDOWN && m.wParam == VK_ESCAPE)
            break;
        if (m.hwnd != h || m.message < WM_MOUSEFIRST || m.message > WM_MBUTTONDBLCLK) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
            continue;
        }
        p.x = (short)LOWORD(m.lParam); p.y = (short)HIWORD(m.lParam);
        ClientToScreen(h, &p);
        if (m.message == WM_MOUSEMOVE) {
            HWND under = WindowFromPoint(p);
            track_cursor = under && root_of(W(under)) == root_of(w) ? help : arrow;
            SetCursor(track_cursor);
            SendMessageA(h, WM_MOUSEMOVE, m.wParam, MAKELPARAM(p.x, p.y));
        } else if (m.message != WM_LBUTTONUP && m.message != WM_RBUTTONUP && m.message != WM_MBUTTONUP) {
            click = 1;
            break;
        }
    }
    track_cursor = NULL;
    if (W(h) && capture_w == w)
        ReleaseCapture();
    if (!W(h) || !click)
        return;
    if ((m.message == WM_LBUTTONDOWN || m.message == WM_LBUTTONDBLCLK) && help_click(w, p))
        return;
    mouse_again(&m, p);
}
