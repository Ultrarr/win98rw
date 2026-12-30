/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ------------------------------------------------------ default procedure */

static LRESULT nc_lbutton(struct wnd *w, int hit, LPARAM lp)
{
    switch (hit) {
    /* the caption moves the window, the sizing border sizes it: as
     * Windows, through WM_SYSCOMMAND (SC_MOVE + HTCAPTION, SC_SIZE + the
     * WMSZ_ edge), which a program may take for itself */
    case HTCAPTION:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_MOVE + HTCAPTION, lp);
        return 0;
    case HTLEFT: case HTRIGHT: case HTTOP: case HTBOTTOM:
    case HTTOPLEFT: case HTTOPRIGHT: case HTBOTTOMLEFT: case HTBOTTOMRIGHT:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_SIZE + (hit - HTLEFT + WMSZ_LEFT), lp);
        return 0;
    case HTCLOSE:
        if (!sysmenu_no_close(w->h))
            button_track(w, hit, SC_CLOSE, lp);
        return 0;
    case HTHELP:
        button_track(w, hit, SC_CONTEXTHELP, lp);
        return 0;
    case HTSYSMENU:                     /* the title bar icon: the system menu */
        SendMessageA(w->h, WM_SYSCOMMAND, SC_KEYMENU, ' ');
        return 0;
    case HTMAXBUTTON:
        if (w->style & WS_MAXIMIZEBOX)
            button_track(w, hit, (w->style & WS_MAXIMIZE) ? SC_RESTORE : SC_MAXIMIZE, lp);
        return 0;
    case HTMINBUTTON:
        if (w->style & WS_MINIMIZEBOX)
            button_track(w, hit, SC_MINIMIZE, lp);
        return 0;
    case HTMENU:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_MOUSEMENU, lp);
        return 0;
    case HTVSCROLL:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_VSCROLL + HTVSCROLL, lp);
        return 0;
    case HTHSCROLL:
        SendMessageA(w->h, WM_SYSCOMMAND, SC_HSCROLL + HTHSCROLL, lp);
        return 0;
    }
    return 0;
}

/* Printing uses the caller's DC. The origin of a child is relative to
 * the entire window, even when its frame was not requested. */
static void print_children(struct wnd *w, HDC dc)
{
    HWND h = w->h, few[16], *list = few;
    int n = 0;
    for (struct wnd *c = w->child; c; c = c->next)
        n++;
    if (n > 16 && !(list = mem_alloc_raw((unsigned)n * sizeof *list)))
        return;
    /* Back to front. A procedure can change the child list. */
    int count = 0;
    for (struct wnd *c = w->child; c && count < n; c = c->next)
        list[count++] = c->h;
    while (count && W(h) == w) {
        struct wnd *c = W(list[--count]);
        if (!c || c->parent != w || !ISVIS(c))
            continue;
        int saved = SaveDC(dc);
        if (!saved)
            break;
        OffsetWindowOrgEx(dc, w->wr.left - c->wr.left, w->wr.top - c->wr.top, NULL);
        IntersectClipRect(dc, 0, 0, rc_w(&c->wr), rc_h(&c->wr));
        SendMessageA(c->h, WM_PRINT, (WPARAM)dc, PRF_NONCLIENT | PRF_CLIENT | PRF_ERASEBKGND | PRF_CHILDREN);
        RestoreDC(dc, saved);
    }
    if (list != few)
        mem_free(list);
}

static LRESULT print_window(struct wnd *w, HDC dc, LPARAM flags)
{
    HWND h = w->h;
    if ((flags & PRF_CHECKVISIBLE) && !visible_chain(w))
        return 0;
    if ((flags & PRF_NONCLIENT) && !EqualRect(&w->wr, &w->cr)) {
        int saved = SaveDC(dc);
        if (!saved)
            return 0;
        nc_draw_all(w, CAP_AS_IS, w->text, dc);
        RestoreDC(dc, saved);
        if (W(h) != w)
            return 1;
    }
    if (flags & PRF_CLIENT) {
        int saved = SaveDC(dc);
        if (!saved)
            return 0;
        if (flags & PRF_NONCLIENT)
            OffsetWindowOrgEx(dc, w->wr.left - w->cr.left, w->wr.top - w->cr.top, NULL);
        IntersectClipRect(dc, 0, 0, rc_w(&w->cr), rc_h(&w->cr));
        if (flags & PRF_ERASEBKGND)
            SendMessageA(h, WM_ERASEBKGND, (WPARAM)dc, 0);
        if (W(h) == w)
            SendMessageA(h, WM_PRINTCLIENT, (WPARAM)dc, flags);
        RestoreDC(dc, saved);
        if ((flags & PRF_CHILDREN) && W(h) == w)
            print_children(w, dc);
    }
    return 1;
}

EXPORT LRESULT WINAPI DefWindowProcA(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    switch (m) {
    case WM_NCCREATE:
        if (lp && ((CREATESTRUCTA *)lp)->lpszName && !IS_INTRESOURCE(((CREATESTRUCTA *)lp)->lpszName))
            wnd_set_text(w, ((CREATESTRUCTA *)lp)->lpszName);
        return TRUE;
    case WM_NCCALCSIZE: {
        RECT *r = wp ? &((NCCALCSIZE_PARAMS *)lp)->rgrc[0] : (RECT *)lp;
        if (r) {
            RECT c;
            std_client(w, r, &c);
            *r = c;
            w->std_frame = 1;
        }
        return 0;
    }
    case WM_NCPAINT:
        nc_draw(w, wp > 1 ? (HRGN)wp : NULL, CAP_AS_IS);
        return 0;
    case WM_NCACTIVATE:
        /* the caption is drawn as wParam says, here (no WM_NCPAINT, as in Windows);
         * not when the whole frame is about to be drawn anyway (a window being
         * shown by its own thread: SetWindowPos draws it before it returns),
         * and not when it looks so already */
        if ((!has_caption(w) || w->cap_on != (wp != 0) || w->iconic) && visible_chain(w) && !EqualRect(&w->wr, &w->cr) &&
            !(w->need_nc && (w->upd.whole || !w->upd.n) && w->tid == GetCurrentThreadId()))
            nc_draw(w, NULL, wp ? CAP_ACTIVE : CAP_INACTIVE);
        return TRUE;
    case WM_NCHITTEST:
        return hit_test(w, (short)LOWORD(lp), (short)HIWORD(lp));
    case WM_NCLBUTTONDOWN:
        return nc_lbutton(w, (int)wp, lp);
    case WM_NCLBUTTONDBLCLK:
        if (wp == HTVSCROLL || wp == HTHSCROLL)
            return nc_lbutton(w, (int)wp, lp);
        if (wp == HTSYSMENU && !sysmenu_no_close(h))
            SendMessageA(h, WM_SYSCOMMAND, SC_CLOSE, lp);
        if (wp == HTCAPTION && (w->style & WS_MAXIMIZEBOX))
            SendMessageA(h, WM_SYSCOMMAND, (w->style & WS_MAXIMIZE) ? SC_RESTORE : SC_MAXIMIZE, lp);
        return 0;
    case WM_ERASEBKGND: {
        HBRUSH b = w->cls->wc.hbrBackground;
        if (!b)
            return 0;
        if ((u32)b <= COLOR_MENUBAR + 1)
            b = sysbrush((int)(u32)b - 1);
        RECT r;
        GetClientRect(h, &r);
        FillRect((HDC)wp, &r, b);
        return 1;
    }
    case WM_PRINT:
        return print_window(w, (HDC)wp, lp);
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETTEXT:
        /* SE clears the caption but reports failure for an atom. */
        wnd_set_text(w, IS_INTRESOURCE(lp) ? NULL : (const char *)lp);
        if (has_caption(w)) {
            nc_paint(w);
        }
        if (w->shell)
            shell_notify(HSHELL_REDRAW, h);
        if ((w = W(h)) != NULL && !w->quiet && !w->destroying)
            ev(EVENT_OBJECT_NAMECHANGE, h, OBJID_WINDOW, 0);
        return !lp || !IS_INTRESOURCE(lp);
    case WM_GETTEXT: {
        if (!wp || !lp)
            return 0;
        strncpy_((char *)lp, w->text, (unsigned)wp);
        return (LRESULT)strlen((char *)lp);
    }
    case WM_GETTEXTLENGTH:
        return (LRESULT)strlen(w->text);
    case WM_SETREDRAW:                  /* only marked: a window that is not visible is not drawn */
        w->style = wp ? w->style | WS_VISIBLE : w->style & ~WS_VISIBLE;
        vis_gen++;
        return 0;
    case WM_SETICON: {
        HICON old = w->icon[wp == ICON_BIG];
        w->icon[wp == ICON_BIG] = (HICON)lp;
        /* Redraw the caption without calling back for WM_NCPAINT or text. */
        if (has_caption(w) && nc_hears(w))
            nc_draw_all(w, w->cap_on ? CAP_ACTIVE : CAP_INACTIVE, w->text, NULL);
        if (w->shell)
            shell_notify(HSHELL_REDRAW, h);
        return (LRESULT)old;
    }
    case WM_GETICON:                    /* ICON_SMALL2 falls back on the big one and the class's */
        if (wp == ICON_BIG || wp == ICON_SMALL)
            return (LRESULT)w->icon[wp == ICON_BIG];
        return (LRESULT)(w->icon[0] ? w->icon[0] : w->icon[1] ? w->icon[1] : w->cls->wc.hIconSm);
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_SYSCOMMAND:
        if ((w->style & WS_DISABLED) || hooks_cbt(HCBT_SYSCOMMAND, wp, lp) || !(w = W(h)))
            return 0;
        switch (wp & 0xFFF0) {
        case SC_CLOSE: SendMessageA(h, WM_CLOSE, 0, 0); break;
        case SC_MINIMIZE: ShowWindow(h, SW_MINIMIZE); break;
        case SC_MAXIMIZE: ShowWindow(h, SW_MAXIMIZE); break;
        case SC_RESTORE: ShowWindow(h, SW_RESTORE); break;
        case SC_KEYMENU: case SC_MOUSEMENU: menu_sys_command(w, wp, lp); break;
        case SC_MOVE: case SC_SIZE: size_move(w, wp, lp); break;
        case SC_VSCROLL: sb_track(w, SB_VERT, (short)LOWORD(lp), (short)HIWORD(lp)); break;
        case SC_HSCROLL: sb_track(w, SB_HORZ, (short)LOWORD(lp), (short)HIWORD(lp)); break;
        case SC_CONTEXTHELP: help_mode(w); break;
        }
        return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_F4 && (lp & (1 << 29))) {
            if (!sysmenu_no_close(GetAncestor(h, GA_ROOT)))
                SendMessageA(GetAncestor(h, GA_ROOT), WM_SYSCOMMAND, SC_CLOSE, 0);
        }
        else if (wp == VK_F10) {
            f10_down = 1;               /* the menu bar as it goes up, also after a shortcut menu */
            if (GetKeyState(VK_SHIFT) & 0x8000)
                SendMessageA(h, WM_CONTEXTMENU, (WPARAM)h, (LPARAM)-1);
        }
        return 0;
    case WM_SYSKEYUP: case WM_KEYUP:    /* Alt alone or F10: the menu bar, or the title bar's icon */
        if ((wp == VK_MENU && alt_released) || (wp == VK_F10 && f10_down)) {
            alt_released = f10_down = 0;
            SendMessageA(GetAncestor(h, GA_ROOT), WM_SYSCOMMAND, SC_KEYMENU, 0);
        } else if (wp == VK_APPS && m == WM_KEYUP)
            PostMessageA(h, WM_CONTEXTMENU, (WPARAM)h, (LPARAM)-1);
        return 0;
    /* A right click (or the Menu key, or Shift+F10 above) asks the window
     * for its shortcut menu; a child that does not show one passes the
     * request to its parent. */
    case WM_RBUTTONUP: {
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        ClientToScreen(h, &pt);
        SendMessageA(h, WM_CONTEXTMENU, (WPARAM)h, MAKELPARAM(pt.x, pt.y));
        return 0;
    }
    case WM_NCRBUTTONDOWN:
        if (wp == HTCAPTION) {
            MSG m;
            SetCapture(h);
            while (W(h) && GetCapture() == h) {
                if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE) && !(mouse_buttons_down() & 2))
                    break;
                if (!GetMessageA(&m, NULL, 0, 0)) {
                    PostQuitMessage((int)m.wParam);
                    if (GetCapture() == h)
                        ReleaseCapture();
                    return 0;
                }
                if (m.message == WM_RBUTTONUP || m.message == WM_NCRBUTTONUP) {
                    lp = MAKELPARAM(m.pt.x, m.pt.y);
                    break;
                }
                DispatchMessageA(&m);
            }
            if (GetCapture() == h) {
                ReleaseCapture();
                if (W(h) == w)
                    SendMessageA(h, WM_CONTEXTMENU, (WPARAM)h, lp);
            }
        }
        return 0;
    case WM_NCRBUTTONUP:
        if (wp != HTCAPTION && wp != HTSYSMENU)
            SendMessageA(h, WM_CONTEXTMENU, (WPARAM)h, lp);
        return 0;
    case WM_CONTEXTMENU:
        if (ISCHILD(w) && W((HWND)wp) && GetParent(h))
            SendMessageA(GetParent(h), WM_CONTEXTMENU, (WPARAM)h, lp);
        return 0;
    case WM_SYSCHAR:
        if (wp == '-')                  /* the system menu of the MDI child it is in */
            for (struct wnd *k = w; ISCHILD(k); k = k->parent)
                if (k->parent->mdi) {
                    if (!(k->style & WS_SYSMENU))
                        break;          /* its frame's menu bar has it */
                    SendMessageA(k->h, WM_SYSCOMMAND, SC_KEYMENU, '-');
                    return 0;
                }
        if (wp != VK_RETURN && wp != VK_ESCAPE && wp != VK_TAB)
            SendMessageA(GetAncestor(h, GA_ROOT), WM_SYSCOMMAND, SC_KEYMENU, (LPARAM)(u8)wp);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && !w->iconic)
            SetFocus(h);
        return 0;
    case WM_MOUSEACTIVATE:
        if (ISCHILD(w) && w->parent != desktop)
            return SendMessageA(w->parent->h, WM_MOUSEACTIVATE, wp, lp);
        if (LOWORD(lp) == HTCAPTION && HIWORD(lp) == WM_LBUTTONDOWN)
            return MA_NOACTIVATE;
        return MA_ACTIVATE;
    case WM_SETCURSOR: {
        if (ISCHILD(w) && w->parent != desktop && SendMessageA(w->parent->h, WM_SETCURSOR, wp, lp))
            return TRUE;
        /* the client: the class's pointer (none: the program sets it);
         * a frame: the resize arrows; elsewhere the arrow */
        LPCSTR id;
        UINT by = HIWORD(lp);
        switch ((short)LOWORD(lp)) {
        case HTERROR:                   /* a disabled window */
            if (by == WM_LBUTTONDOWN || by == WM_RBUTTONDOWN || by == WM_MBUTTONDOWN)
                MessageBeep(0);
            id = IDC_ARROW;
            break;
        case HTCLIENT: {                /* the window under the pointer is wp's, not ours if asked by a child */
            struct wnd *t = W((HWND)wp) ? W((HWND)wp) : w;
            if (t->cls->wc.hCursor) {
                SetCursor(t->cls->wc.hCursor);
                return TRUE;
            }
            return FALSE;
        }
        case HTLEFT: case HTRIGHT: id = IDC_SIZEWE; break;
        case HTTOP: case HTBOTTOM: id = IDC_SIZENS; break;
        case HTTOPLEFT: case HTBOTTOMRIGHT: id = IDC_SIZENWSE; break;
        case HTTOPRIGHT: case HTBOTTOMLEFT: id = IDC_SIZENESW; break;
        default: id = IDC_ARROW; break;
        }
        SetCursor(LoadCursorA(NULL, id));
        return TRUE;
    }
    case WM_WINDOWPOSCHANGING: {
        /* a new size keeps within the window's tracking limits */
        WINDOWPOS *p = (WINDOWPOS *)lp;
        if (!(p->flags & SWP_NOSIZE) && has_minmax(w->style)) {
            MINMAXINFO mm;
            minmax_ask(w, &mm);
            minmax_clamp(&mm, &p->cx, &p->cy);
        }
        return 0;
    }
    case WM_WINDOWPOSCHANGED: {
        /* the client area moved: WM_MOVE; then if it changed size: WM_SIZE */
        WINDOWPOS *p = (WINDOWPOS *)lp;
        if (!(p->flags & SWP_NOCLIENTMOVE))
            send_place(w);
        if ((p->flags & (SWP_NOCLIENTSIZE | SWP_STATECHANGED)) != SWP_NOCLIENTSIZE && (w = W(h)) != NULL)
            send_size(w);
        return 0;
    }
    case WM_CTLCOLORMSGBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG: case WM_CTLCOLORSCROLLBAR: case WM_CTLCOLORSTATIC: {
        int edit = m == WM_CTLCOLOREDIT || m == WM_CTLCOLORLISTBOX;
        SetTextColor((HDC)wp, syscolor(COLOR_WINDOWTEXT));
        SetBkColor((HDC)wp, syscolor(edit ? COLOR_WINDOW : COLOR_BTNFACE));
        return (LRESULT)sysbrush(edit ? COLOR_WINDOW : COLOR_BTNFACE);
    }
    case WM_SHOWWINDOW:                     /* its owner's (ShowOwnedPopups) */
        if (lp == SW_PARENTCLOSING && !wp)
            ShowWindow(h, SW_HIDE);
        else if (lp == SW_PARENTOPENING && wp)
            ShowWindow(h, SW_SHOWNOACTIVATE);
        return 0;
    case WM_CANCELMODE:                     /* the menu loop ends, the capture goes */
        menu_cancel(h);
        if (W(h) == w)
            sb_cancel(w);
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_GETMINMAXINFO:
        return 0;
    case WM_NOTIFYFORMAT:
        return lp == NF_QUERY ? NFR_ANSI : 0;
    case WM_QUERYENDSESSION: case WM_QUERYOPEN:
        return TRUE;
    case WM_GETFONT:
        return 0;
    case WM_KEYF1:
        help_send(h, HELPINFO_WINDOW, ISCHILD(w) ? GetDlgCtrlID(h) : 0, h);
        return 0;
    case WM_HELP: {                     /* on to the parent or the owner; lParam is this process's */
        HWND up = GetParent(h);
        struct wnd *t = up ? W(up) : NULL;
        return t && t->pid == w->pid ? SendMessageA(up, WM_HELP, wp, lp) : 0;
    }
    case WM_KEYDOWN: case WM_CHAR:
        return 0;
    }
    return 0;
}

EXPORT LRESULT WINAPI CallWindowProcA(WNDPROC p, HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    return p ? p(h, m, wp, lp) : 0;
}
