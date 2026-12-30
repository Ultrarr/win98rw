/* USER32.DLL for win98rw: the dialog class, its keyboard interface
 * (IsDialogMessage), the loop of a modal dialog, the dialog item helpers
 * and directory lists in a dialog. Templates: dlg.c.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* ---------------------------------------------------------------- dialogs
 * The dialog class keeps its DLGPROC, result and default button in the
 * window's extra bytes, after DWL_MSGRESULT, DWL_DLGPROC and DWL_USER. */

#define PUSH_BUTTON (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)
static void hide_default(HWND dlg, HWND at);
static void show_default(HWND dlg, HWND from, HWND to);
static void focus_on(HWND c);

EXPORT LRESULT WINAPI DefDlgProcA(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    DLGPROC p = (DLGPROC)GetWindowLongA(h, DWL_DLGPROC);
    if (p) {
        SetWindowLongA(h, DWL_MSGRESULT, 0);
        INT_PTR r = p(h, m, wp, lp);
        if (!W(h))
            return 0;
        if (r) {
            switch (m) {
            case WM_CTLCOLORMSGBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
            case WM_CTLCOLORDLG: case WM_CTLCOLORSCROLLBAR: case WM_CTLCOLORSTATIC:
            case WM_COMPAREITEM: case WM_VKEYTOITEM: case WM_CHARTOITEM: case WM_QUERYDRAGICON: case WM_INITDIALOG:
                return r;
            }
            return GetWindowLongA(h, DWL_MSGRESULT);
        }
    }
    switch (m) {
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        HBRUSH b = (HBRUSH)SendMessageA(h, WM_CTLCOLORDLG, wp, (LPARAM)h);
        FillRect((HDC)wp, &r, b ? b : sysbrush(COLOR_BTNFACE));
        return 1;
    }
    case WM_CLOSE: {
        HWND c = GetDlgItem(h, IDCANCEL);
        if (!c || IsWindowEnabled(c))
            PostMessageA(h, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), (LPARAM)c);
        return 0;
    }
    case WM_GETFONT:
        return GetWindowLongA(h, DWL_FONT_);
    case DM_GETDEFID: {
        if (dlg_ended(h))
            return 0;
        int id = GetWindowLongA(h, DWL_DEFID_);
        return MAKELONG(id ? id : IDOK, DC_HASDEFID);
    }
    case DM_SETDEFID: {
        int was = GetWindowLongA(h, DWL_DEFID_);
        HWND to = GetDlgItem(h, (int)LOWORD(wp));
        if (to)
            show_default(h, GetDlgItem(h, was ? was : IDOK), to);
        if (!W(h))
            return TRUE;
        if (to)
            ev(EVENT_OBJECT_DEFACTIONCHANGE, h, OBJID_WINDOW, 0);
        SetWindowLongA(h, DWL_DEFID_, (LONG)wp);
        return TRUE;
    }
    case WM_NEXTDLGCTL: {
        HWND n = LOWORD(lp) ? (HWND)wp : GetNextDlgTabItem(h, GetFocus(), wp != 0);
        if (n)
            dlg_go_to(h, n);
        return 0;
    }
    case WM_ACTIVATE: {                 /* the focus comes back where it was; no button has the thick border meanwhile */
        HWND f = GetFocus();
        if (LOWORD(wp) == WA_INACTIVE) {
            if (!w->dlg_focus && f && IsChild(h, f)) {
                w->dlg_focus = f;
                hide_default(h, f);
            }
        } else {
            HWND c = w->dlg_focus;
            w->dlg_focus = NULL;
            if (c && IsWindowEnabled(c) && IsChild(h, c) && !w->iconic) {
                if (f != c)
                    show_default(h, f && W(f)->tid == MET() ? f : NULL, c);
                SetFocus(c);
            }
        }
        return 0;
    }
    case WM_SHOWWINDOW:                 /* a dialog about to go already looks inactive */
        if (!wp) {
            HWND f = GetFocus();
            if (f && IsChild(h, f)) {
                w->dlg_focus = f;
                hide_default(h, f);
            }
        }
        break;
    case WM_SETFOCUS:                   /* a dialog does not keep the focus */
        if (!dlg_ended(h))
            dlg_first_focus(h);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

EXPORT BOOL WINAPI EndDialog(HWND h, INT_PTR r)
{
    if (!W(h))
        return FALSE;
    struct wnd *w = W(h);
    HWND owner = ISCHILD(w) ? w->parent != desktop ? w->parent->h : NULL : GetWindow(h, GW_OWNER);
    SetWindowLongA(h, DWL_RESULT_, (LONG)r);
    SetWindowWord(h, DWL_ENDED_, DLG_ENDED);
    if (owner)                          /* also that of one that is not modal */
        EnableWindow(owner, TRUE);
    if (GetFocus() && IsChild(h, GetFocus()))
        SetFocus(h);
    /* without WM_SHOWWINDOW */
    set_state(h, SWP_HIDEWINDOW);
    if (GetActiveWindow() == h) {
        if (owner)
            SetActiveWindow(owner);
        else                            /* nothing is active until DestroyWindow, and nobody is told */
            activate_none(h);
    }
    PostMessageA(h, WM_NULL, 0, 0);     /* a loop that waits looks again */
    return TRUE;
}

static int tabbable(struct wnd *c)
{
    return (c->style & WS_TABSTOP) && ISVIS(c) && !(c->style & WS_DISABLED);
}

/* the controls in tab order; a visible child with WS_EX_CONTROLPARENT
 * (a property sheet page) stands for its own controls */
static int tab_list(struct wnd *d, struct wnd **list, int n)
{
    for (struct wnd *s = d->child; s && n < 256; s = s->next) {
        if ((s->exstyle & WS_EX_CONTROLPARENT) && ISVIS(s) && !(s->style & WS_DISABLED) && s->child)
            n = tab_list(s, list, n);
        else
            list[n++] = s;
    }
    return n;
}

/* The part of the dialog that ctl's keys go around in: the dialog, or,
 * for a control below a window without WS_EX_CONTROLPARENT, that window */
static struct wnd *key_root(struct wnd *d, struct wnd *c)
{
    struct wnd *p = c;
    while (p && p != d && p->parent && (p == c || (p->exstyle & WS_EX_CONTROLPARENT)))
        p = p->parent;
    return p ? p : d;
}

/* When Tab has nowhere to go: ctl itself. Without one, the first control in
 * any state, but not a window for other controls that is hidden or disabled;
 * the dialog, if it is empty. A window without a parent counts as none. */
EXPORT HWND WINAPI GetNextDlgTabItem(HWND dlg, HWND ctl, BOOL prev)
{
    struct wnd *d = W(dlg), *c = ctl == dlg ? NULL : W(ctl);
    if (c && (!c->parent || c->parent == desktop))
        c = NULL;
    if (!d || (c ? !IsChild(dlg, ctl) : prev))
        return NULL;
    struct wnd *list[256];
    int n = tab_list(c ? key_root(d, c) : d, list, 0), at = -1;
    for (int i = 0; i < n; i++)
        if (list[i] == c)
            at = i;
    for (int k = 1; k <= n; k++) {
        int i = at < 0 ? (prev ? n - k : k - 1) : ((at + (prev ? -k : k)) % n + n) % n;
        if (tabbable(list[i]))
            return list[i]->h;
    }
    if (c)
        return ctl;
    for (int i = 0; i < n; i++)
        if (!(list[i]->exstyle & WS_EX_CONTROLPARENT) || (ISVIS(list[i]) && !(list[i]->style & WS_DISABLED)))
            return list[i]->h;
    return n ? NULL : dlg;
}

/* The controls are a ring: a group goes from a control with WS_GROUP to the
 * one before the next such control, over the end of the dialog too. The
 * first controls without WS_GROUP belong to the last group. */
EXPORT HWND WINAPI GetNextDlgGroupItem(HWND dlg, HWND ctl, BOOL prev)
{
    struct wnd *d = W(dlg), *c = ctl == dlg ? NULL : W(ctl), *list[256];
    if (!d || (c ? !IsChild(dlg, ctl) : prev))
        return NULL;
    int n = tab_list(c ? key_root(d, c) : d, list, 0), at = c ? -1 : n - 1;
    for (int i = 0; i < n; i++)
        if (list[i] == c)
            at = i;
    if (at < 0)
        return ctl;
    int first = at, len = 1;
    if (c)
        for (int k = 0; k < n && !(list[first]->style & WS_GROUP); k++)
            first = (first + n - 1) % n;
    else
        first = 0;
    while (len < n && (!c || !(list[(first + len) % n]->style & WS_GROUP)))
        len++;
    int in = (at - first + n) % n;              /* its place in the group */
    for (int k = 1; k < len + !c; k++) {
        struct wnd *w = list[(first + ((prev ? in - k : in + k) + len) % len) % n];
        if (ISVIS(w) && !(w->style & WS_DISABLED))
            return w->h;
    }
    return ctl;
}

/* WM_INITDIALOG's TRUE and the dialog's own WM_SETFOCUS: the first control
 * for Tab, or the first of all (a disabled one does not get the focus), an
 * edit with its text selected */
static void focus_on(HWND c)
{
    if (SendMessageA(c, WM_GETDLGCODE, 0, 0) & DLGC_HASSETSEL)
        SendMessageA(c, EM_SETSEL, 0, -2);
    if (W(c))
        SetFocus(c);
}

HWND dlg_first_control(HWND dlg)
{
    HWND c = GetNextDlgTabItem(dlg, NULL, FALSE);
    return c ? c : GetWindow(dlg, GW_CHILD);
}

void dlg_first_focus(HWND dlg)
{
    HWND c = dlg_first_control(dlg);
    focus_on(c ? c : dlg);
}

static HWND default_button(HWND dlg, int *id)
{
    LRESULT d = SendMessageA(dlg, DM_GETDEFID, 0, 0);
    *id = HIWORD(d) == DC_HASDEFID ? LOWORD(d) : IDOK;
    return GetDlgItem(dlg, *id);
}

/* no push button has the thick border any more; the controls are asked
 * once around, from at on */
static void hide_default(HWND dlg, HWND at)
{
    struct wnd *d = W(dlg), *list[256];
    HWND h[256];
    int n = d ? tab_list(d, list, 0) : 0, from = 0;
    for (int i = 0; i < n; i++) {
        h[i] = list[i]->h;
        if (h[i] == at)
            from = i;
    }
    for (int k = 0; k < n; k++) {
        HWND c = h[(from + k) % n];
        if (W(c) && (SendMessageA(c, WM_GETDLGCODE, 0, 0) & DLGC_DEFPUSHBUTTON) && W(c))
            SendMessageA(c, BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
    }
}

/* The thick border as the focus goes from one control to the other (either
 * may be NULL): to a push button that gets it, else to the dialog's default
 * button. The questions come in the order of Windows 98 SE. */
static void show_default(HWND dlg, HWND from, HWND to)
{
    LRESULT now = to ? SendMessageA(to, WM_GETDLGCODE, 0, 0) : 0;
    LRESULT was = from && W(from) ? SendMessageA(from, WM_GETDLGCODE, 0, 0) : 0;
    if ((now | was) & PUSH_BUTTON)
        hide_default(dlg, to);
    if (!(now & DLGC_UNDEFPUSHBUTTON)) {
        if (!W(dlg))
            return;
        LRESULT d = SendMessageA(dlg, DM_GETDEFID, 0, 0);
        to = HIWORD(d) == DC_HASDEFID ? GetDlgItem(dlg, LOWORD(d)) : NULL;
        if (!to || !(SendMessageA(to, WM_GETDLGCODE, 0, 0) & DLGC_UNDEFPUSHBUTTON))
            return;
    }
    if (W(to))
        SendMessageA(to, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
}

/* A key of the dialog moves the focus to c. (SetFocus alone does not move
 * the thick border.) */
void dlg_go_to(HWND dlg, HWND c)
{
    HWND from = GetFocus();
    focus_on(c);
    if (W(dlg))
        show_default(dlg, from && IsChild(dlg, from) ? from : NULL, c);
}

static HWND dlg_mnemonic(struct wnd *d, int ch)
{
    ch = (u8)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(u8)ch);
    for (struct wnd *c = d->child; c; c = c->next) {
        if (!ISVIS(c) || (c->style & WS_DISABLED))
            continue;
        if (c->exstyle & WS_EX_CONTROLPARENT) {
            HWND r = dlg_mnemonic(c, ch);
            if (r)
                return r;
            continue;
        }
        if (c->cls->wc.lpfnWndProc == edit_proc || c->cls->wc.lpfnWndProc == listbox_proc ||
            c->cls->wc.lpfnWndProc == combo_proc)
            continue;
        if ((c->style & SS_NOPREFIX) && c->cls->wc.lpfnWndProc == static_proc)
            continue;
        for (const char *s = c->text; *s; s++)
            if (s[0] == '&' && s[1] != '&') {
                int k = (u8)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(u8)s[1]);
                if (k == ch)
                    return c->h;
                break;
            } else if (s[0] == '&')
                s++;
    }
    return NULL;
}

EXPORT BOOL WINAPI IsDialogMessageA(HWND dlg, MSG *msg)
{
    struct wnd *d = W(dlg);
    if (!d || !msg || (msg->hwnd != dlg && !IsChild(dlg, msg->hwnd)))
        return FALSE;
    if ((msg->message == WM_CHAR || msg->message == WM_SYSCHAR) && msg->wParam > ' ' && msg->wParam != 127) {
        /* mnemonics: Alt+letter always, a plain letter when the focus does not take characters */
        LRESULT code = SendMessageA(msg->hwnd, WM_GETDLGCODE, msg->wParam, (LPARAM)msg);
        if (msg->message == WM_SYSCHAR || !(code & (DLGC_WANTCHARS | DLGC_WANTALLKEYS | DLGC_WANTMESSAGE))) {
            HWND c = dlg_mnemonic(d, (int)(u8)msg->wParam);
            if (c) {
                LRESULT cc = SendMessageA(c, WM_GETDLGCODE, 0, 0);
                if (cc & DLGC_STATIC) {             /* a label: the control after it */
                    HWND n = GetNextDlgTabItem(dlg, c, FALSE);
                    if (n)
                        dlg_go_to(dlg, n);
                } else if (cc & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)) {
                    /* pressed without the focus */
                    SendMessageA(c, BM_SETSTATE, TRUE, 0);
                    SendMessageA(c, BM_SETSTATE, FALSE, 0);
                    if (W(c))
                        SendMessageA(GetParent(c), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(c), BN_CLICKED), (LPARAM)c);
                } else {
                    /* the click comes once, from BM_CLICK */
                    if (cc & DLGC_RADIOBUTTON)
                        SendMessageA(c, BM_SETDONTCLICK_, TRUE, 0);
                    dlg_go_to(dlg, c);
                    if (cc & DLGC_RADIOBUTTON)
                        SendMessageA(c, BM_SETDONTCLICK_, FALSE, 0);
                    if (cc & DLGC_BUTTON)
                        SendMessageA(c, BM_CLICK, TRUE, 0);
                }
                return TRUE;
            }
            if (msg->message == WM_SYSCHAR)
                return TRUE;
        }
    }
    if (msg->message == WM_KEYDOWN || msg->message == WM_CHAR) {
        LRESULT code = SendMessageA(msg->hwnd, WM_GETDLGCODE, msg->wParam, (LPARAM)msg);
        int want_all = (code & DLGC_WANTALLKEYS) || (code & DLGC_WANTMESSAGE);
        int shift = (GetKeyState(VK_SHIFT) & 0x80) != 0;
        switch (msg->wParam) {
        case VK_TAB:
            if (want_all || (code & DLGC_WANTTAB))
                break;
            if (msg->message == WM_KEYDOWN) {
                HWND n = GetNextDlgTabItem(dlg, GetFocus(), shift);
                if (n)
                    dlg_go_to(dlg, n);
            }
            return TRUE;
        case VK_RETURN:
            if (want_all)
                break;
            if (msg->message == WM_KEYDOWN) {
                int id;
                HWND b;
                if ((b = GetFocus()) != NULL && (SendMessageA(b, WM_GETDLGCODE, 0, 0) & DLGC_DEFPUSHBUTTON))
                    b = msg->hwnd, id = GetDlgCtrlID(b);
                else
                    b = default_button(dlg, &id);
                if (!b || IsWindowEnabled(b))
                    SendMessageA(dlg, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)b);
            }
            return TRUE;
        case VK_ESCAPE:
            if (want_all)
                break;
            if (msg->message == WM_KEYDOWN) {
                HWND c = GetDlgItem(dlg, IDCANCEL);
                SendMessageA(dlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), (LPARAM)c);
            }
            return TRUE;
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
            if (msg->message != WM_KEYDOWN || want_all || (code & DLGC_WANTARROWS))
                break;
            {
                HWND n = GetNextDlgGroupItem(dlg, msg->hwnd, msg->wParam == VK_LEFT || msg->wParam == VK_UP);
                if (msg->hwnd == dlg) {
                    /* A key addressed to the dialog starts at the first
                     * group item. SE moves focus but does not click it.
                     * With no previous item the dialog gets the key. */
                    if (!n)
                        break;
                    SendMessageA(n, WM_GETDLGCODE, msg->wParam, (LPARAM)msg);
                    if (W(n))
                        focus_on(n);
                    if (W(dlg) && W(n))
                        show_default(dlg, dlg, n);
                } else if (n && n != msg->hwnd) {
                    dlg_go_to(dlg, n);
                    if ((SendMessageA(n, WM_GETDLGCODE, 0, 0) & DLGC_RADIOBUTTON) &&
                        (GetWindowLongA(n, GWL_STYLE) & 0xF) == BS_AUTORADIOBUTTON && !SendMessageA(n, BM_GETCHECK, 0, 0))
                        SendMessageA(n, BM_CLICK, TRUE, 0);
                }
            }
            return TRUE;
        }
    }
    TranslateMessage(msg);
    DispatchMessageA(msg);
    return TRUE;
}

/* The owner of a modal dialog is disabled before the dialog is made; its
 * WM_INITDIALOG finds it so, and no window with the focus. 0: no owner; 1:
 * disabled now; 2: it was already. EndDialog enables it in either case, a
 * dialog that is not made only what it disabled. */
int dlg_lock_owner(HWND owner)
{
    if (!owner)
        return 0;
    if (!IsWindowEnabled(owner))
        return 2;
    EnableWindow(owner, FALSE);
    return 1;
}

/* The loop of a modal dialog. It is shown when the queue has nothing for the
 * thread, and with idle the owner hears then (WM_ENTERIDLE) that it waits.
 * EndDialog enables the owner; a dialog destroyed without it, or a
 * WM_QUIT, leaves it disabled, as in Windows 98. */
INT_PTR modal_loop(HWND dlg, HWND owner, int idle)
{
    MSG m;
    int quit = 0;
    if (GetCapture())
        ReleaseCapture();
    /* Windows 98 SE tells of the start only when there is something to do */
    if (ev_hooks && PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE) && m.message != WM_QUIT)
        ev(EVENT_SYSTEM_DIALOGSTART, dlg, OBJID_WINDOW, 0);
    while (W(dlg) && !dlg_ended(dlg)) {
        if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE)) {
            if (!(W(dlg)->style & WS_VISIBLE)) {
                ShowWindow(dlg, SW_SHOW);
                UpdateWindow(dlg);
            }
            if (idle && owner && W(dlg))
                SendMessageA(owner, WM_ENTERIDLE, MSGF_DIALOGBOX, (LPARAM)dlg);
            if (!W(dlg) || dlg_ended(dlg))
                break;
        }
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            quit = 1;
            break;
        }
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (!W(dlg))
        return 0;
    INT_PTR r = quit ? LOWORD(GetWindowLongA(dlg, DWL_DEFID_)) : GetWindowLongA(dlg, DWL_RESULT_);
    if (quit && !r)
        r = IDOK;                       /* Windows 98 has the default button's ID there */
    ev(EVENT_SYSTEM_DIALOGEND, dlg, OBJID_WINDOW, 0);
    DestroyWindow(dlg);
    return r;
}

/* ------------------------------------------------------ dialog item helpers */

EXPORT LRESULT WINAPI SendDlgItemMessageA(HWND h, int id, UINT m, WPARAM wp, LPARAM lp)
{
    HWND c = GetDlgItem(h, id);
    return c ? SendMessageA(c, m, wp, lp) : 0;
}
EXPORT BOOL WINAPI SetDlgItemTextA(HWND h, int id, LPCSTR s) { HWND c = GetDlgItem(h, id); return c && SetWindowTextA(c, s); }
EXPORT UINT WINAPI GetDlgItemTextA(HWND h, int id, LPSTR s, int n)
{
    HWND c = GetDlgItem(h, id);
    if (!c) {
        if (n > 0) s[0] = 0;
        return 0;
    }
    return (UINT)GetWindowTextA(c, s, n);
}
EXPORT BOOL WINAPI SetDlgItemInt(HWND h, int id, UINT v, BOOL sign)
{
    char b[16];
    snprintf_(b, sizeof b, sign ? "%d" : "%u", v);
    return SetDlgItemTextA(h, id, b);
}
EXPORT UINT WINAPI GetDlgItemInt(HWND h, int id, BOOL *ok, BOOL sign)
{
    char b[32], *p = b;
    GetDlgItemTextA(h, id, b, sizeof b);
    while (*p == ' ') p++;
    int neg = 0;
    if (*p == '-' && sign) neg = 1, p++;
    if (*p < '0' || *p > '9') {
        if (ok) *ok = FALSE;
        return 0;
    }
    UINT v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (UINT)(*p++ - '0');
    if (ok) *ok = TRUE;
    return neg ? (UINT)-(int)v : v;
}
EXPORT BOOL WINAPI CheckDlgButton(HWND h, int id, UINT c) { SendDlgItemMessageA(h, id, BM_SETCHECK, c, 0); return TRUE; }
EXPORT UINT WINAPI IsDlgButtonChecked(HWND h, int id) { return (UINT)SendDlgItemMessageA(h, id, BM_GETCHECK, 0, 0); }
EXPORT BOOL WINAPI CheckRadioButton(HWND h, int first, int last, int id)
{
    for (int i = first; i <= last; i++)
        SendDlgItemMessageA(h, i, BM_SETCHECK, i == id, 0);
    return TRUE;
}
EXPORT LONG WINAPI GetDialogBaseUnits(void) { return MAKELONG(8, 16); }
EXPORT BOOL WINAPI MapDialogRect(HWND h, RECT *r)
{
    /* the dialog's own base units (its template font), else the system font's */
    LONG b = W(h) && W(h)->nextra >= DWL_BASE_ + 4 ? GetWindowLongA(h, DWL_BASE_) : 0;
    int bx = LOWORD(b) ? LOWORD(b) : 8, by = HIWORD(b) ? HIWORD(b) : 16;
    r->left = (r->left * bx + 2) / 4; r->right = (r->right * bx + 2) / 4;    /* as dlg.c dlu_x */
    r->top = (r->top * by + 4) / 8; r->bottom = (r->bottom * by + 4) / 8;
    return TRUE;
}

/* ------------------------------------------- directory lists
 * DlgDirList and DlgDirListComboBox fill a list or combo box with the
 * files of a path (LB_DIR / CB_DIR, list.c), change to its directory and
 * show the directory in a static control; DlgDirSelectEx reads the
 * selection back: "[dir]" and "[-c-]" mean a directory or a drive. */
static int dir_list(HWND dlg, LPSTR path, int id, int idstatic, UINT attr, int combo)
{
    HWND c = id ? GetDlgItem(dlg, id) : NULL;
    char spec[MAX_PATH] = "*.*";
    if (path && *path) {
        char *last = NULL;
        for (char *p = path; *p; p++)
            if (*p == '\\' || *p == '/' || *p == ':')
                last = p;
        const char *file = last ? last + 1 : path;
        int wild = 0;
        for (const char *p = file; *p; p++)
            wild |= *p == '*' || *p == '?';
        if (!wild && *file) {               /* must be a directory */
            if (!SetCurrentDirectoryA(path))
                return fail(ERROR_NO_WILDCARD_CHARACTERS);
            file = "";
        } else if (last) {
            char dir[MAX_PATH];
            unsigned n = (unsigned)(last - path) + (*last == ':' ? 1 : 0);
            if (n >= sizeof dir)
                return FALSE;
            memcpy(dir, path, n);
            dir[n] = 0;
            if (!n)
                dir[0] = '\\', dir[1] = 0;
            if (!SetCurrentDirectoryA(dir))
                return FALSE;
        }
        if (*file)
            strncpy_(spec, file, sizeof spec);
        CharUpperA(spec);
        lstrcpyA(path, spec);
    }
    if ((attr & ~DDL_POSTMSGS) == DDL_DRIVES)
        attr |= DDL_EXCLUSIVE;
    if (c) {
        SendMessageA(c, combo ? CB_RESETCONTENT : LB_RESETCONTENT, 0, 0);
        SendMessageA(c, combo ? CB_DIR : LB_DIR, attr & ~DDL_POSTMSGS, (LPARAM)spec);
    }
    if (idstatic) {
        char cwd[MAX_PATH];
        GetCurrentDirectoryA(sizeof cwd, cwd);
        CharLowerA(cwd);
        SetDlgItemTextA(dlg, idstatic, cwd);
    }
    return TRUE;
}

EXPORT int WINAPI DlgDirListA(HWND d, LPSTR path, int id, int st, UINT attr) { return dir_list(d, path, id, st, attr, 0); }
EXPORT int WINAPI DlgDirListComboBoxA(HWND d, LPSTR path, int id, int st, UINT attr) { return dir_list(d, path, id, st, attr, 1); }

static BOOL dir_select(HWND dlg, LPSTR out, int n, int id, int combo)
{
    HWND c = GetDlgItem(dlg, id);
    char t[MAX_PATH];
    int i = (int)SendMessageA(c, combo ? CB_GETCURSEL : LB_GETCURSEL, 0, 0);
    if (!c || i < 0 || SendMessageA(c, combo ? CB_GETLBTEXT : LB_GETTEXT, (WPARAM)i, (LPARAM)t) <= 0)
        return FALSE;
    int len = lstrlenA(t);
    BOOL dir = FALSE;
    if (t[0] == '[' && len > 2 && t[len - 1] == ']') {
        dir = TRUE;
        if (t[1] == '-' && len == 5) {      /* [-c-] */
            t[0] = t[2];
            t[1] = ':';
            t[2] = 0;
        } else {
            memmove(t, t + 1, (unsigned)len - 2);
            t[len - 2] = '\\';
            t[len - 1] = 0;
        }
    } else {                                /* a name without a point gets one, as on SE */
        const char *p = t;
        while (*p && *p != '.')
            p++;
        if (!*p && len + 1 < (int)sizeof t)
            lstrcpyA(t + len, ".");
    }
    if (out && n > 0)
        lstrcpynA(out, t, n);
    return dir;
}

EXPORT BOOL WINAPI DlgDirSelectExA(HWND d, LPSTR out, int n, int id) { return dir_select(d, out, n, id, 0); }
EXPORT BOOL WINAPI DlgDirSelectComboBoxExA(HWND d, LPSTR out, int n, int id) { return dir_select(d, out, n, id, 1); }
