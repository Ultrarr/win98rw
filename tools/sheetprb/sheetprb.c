/* SHEETPRB.EXE: what property sheets and wizards of COMCTL32 do, step by
 * step, for a comparison of Windows 98 SE and win98rw
 * (docs/testing/win32.md, "Property sheets and wizards"). Prints to port E9h
 * and to C:\SHEETPRB.LOG: every notification and callback in its order, and
 * after each step the sheet's buttons, focus, default button and page.
 *   SHEETPRB [N[-[M]]]    only case N, or N to M, or all from N on
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define WIN32_LEAN_AND_MEAN
#define _WIN32_IE 0x0600
#include <windows.h>
#include <commctrl.h>
#include <shlwapi.h>
#include <prsht.h>
#include <stdarg.h>

#ifndef PSCB_BUTTONPRESSED
#define PSCB_BUTTONPRESSED 3
#endif
#define NCODES 14
static HINSTANCE inst;
static HANDLE logf = INVALID_HANDLE_VALUE;
static HWND sheet;                      /* from PSCB_INITIALIZED */
static int quiet;                       /* no page messages but notifications */
static LONG accel;                      /* result of PSN_TRANSLATEACCELERATOR */
static LONG res[8][NCODES];             /* DWL_MSGRESULT for page, code */
static char has[8][NCODES];             /* and whether it is given */
static int focus_id;                    /* PSN_QUERYINITIALFOCUS: this control */
static UINT post[8][3];                 /* posted at PSCB_INITIALIZED (modal cases) */
static int nposts;
static int set_buttons[8];              /* PSM_SETWIZBUTTONS at PSN_SETACTIVE, -1: none */
static int button_result;               /* of PSCB_BUTTONPRESSED */
static int create_result = 1;           /* of PSPCB_CREATE */
static int only, last;                  /* cases only..last (0: all) */
static int which;                       /* print what a page finds selected at each message */
static int subclass;                    /* print the sheet's messages from PSCB_INITIALIZED on */
static WNDPROC old_proc;

static void zero(void *p, unsigned n)
{
    for (volatile char *c = p; n--;)
        *c++ = 0;
}

static void say(const char *f, ...)
{
    char t[1024];
    va_list a;
    va_start(a, f);
    int n = wvsprintfA(t, f, a);
    va_end(a);
    t[n++] = '\r';
    t[n++] = '\n';
    for (int i = 0; i < n; i++)
        __asm__ volatile("outb %0, $0xe9" :: "a"(t[i]));
    DWORD w;
    if (logf != INVALID_HANDLE_VALUE)
        WriteFile(logf, t, (DWORD)n, &w, NULL);
}

static const char *const names[NCODES] = { "SETACTIVE", "KILLACTIVE", "APPLY", "RESET", "4", "HELP", "WIZBACK",
    "WIZNEXT", "WIZFINISH", "QUERYCANCEL", "GETOBJECT", "11", "TRANSLATEACCEL", "QUERYINITIALFOCUS" };

static int idx(HWND s) { HWND p = (HWND)SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0);
    return p ? (int)GetWindowLongA(p, DWL_USER) : -1; }

/* the tab, the current page and the caption at a message to page p */
static void selected(HWND s, int p, const char *what)
{
    char t[64];
    if (!which)
        return;
    GetWindowTextA(s, t, sizeof t);
    say("  page %d %s: tab %ld, current page %d, '%s'", p, what,
        (long)SendMessageA((HWND)SendMessageA(s, PSM_GETTABCONTROL, 0, 0), TCM_GETCURSEL, 0, 0), idx(s), t);
}

static INT_PTR CALLBACK page_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int p = (int)GetWindowLongA(h, DWL_USER);
    if (m == WM_INITDIALOG) {
        PROPSHEETPAGEA *g = (PROPSHEETPAGEA *)lp;
        p = (int)g->lParam;
        SetWindowLongA(h, DWL_USER, p);
        say("  page %d WM_INITDIALOG focus ctl %d, size %lu flags %lx style %lx visible %d sheet visible %d", p,
            wp ? GetDlgCtrlID((HWND)wp) : -1, g->dwSize, g->dwFlags, GetWindowLongA(h, GWL_STYLE),
            IsWindowVisible(h), IsWindowVisible(GetParent(h)));
        selected(GetParent(h), p, "WM_INITDIALOG");
        return TRUE;
    }
    if (m == WM_NOTIFY) {
        PSHNOTIFY *n = (PSHNOTIFY *)lp;
        UINT c = PSN_FIRST - n->hdr.code;
        if (c < NCODES)
            selected(GetParent(h), p, names[c]);
        if (c < NCODES) {
            const char *who = n->hdr.hwndFrom == GetParent(h) ? "sheet" : "?";
            if (c == 12) {
                MSG *t = (MSG *)n->lParam;
                say("  page %d PSN_%s msg %x wp %x", p, names[c], t ? t->message : 0, t ? t->wParam : 0);
                if (accel) {
                    SetWindowLongA(h, DWL_MSGRESULT, accel);
                    return TRUE;
                }
            } else if (c == 13) {
                say("  page %d PSN_%s given %d", p, names[c], n->lParam ? GetDlgCtrlID((HWND)n->lParam) : 0);
            } else {
                say("  page %d PSN_%s from %s id %u wp %u lParam %ld, page %s, focus %d", p, names[c], who,
                    n->hdr.idFrom, wp, n->lParam, IsWindowVisible(h) ? "visible" : "hidden",
                    GetFocus() ? GetDlgCtrlID(GetFocus()) : -1);
            }
            if (c == 0 && set_buttons[p] >= 0)
                SendMessageA(GetParent(h), PSM_SETWIZBUTTONS, 0, set_buttons[p]);
            if (c == 13 && focus_id) {
                SetWindowLongA(h, DWL_MSGRESULT, (LONG)GetDlgItem(h, focus_id));
                return TRUE;
            }
            if (has[p][c]) {
                SetWindowLongA(h, DWL_MSGRESULT, res[p][c]);
                return TRUE;
            }
        } else if (n->hdr.code <= PSN_FIRST && n->hdr.code >= PSN_LAST) {
            say("  page %d PSN -%u", p, c);
        }
        return FALSE;
    }
    if (m == PSM_QUERYSIBLINGS) {
        say("  page %d QUERYSIBLINGS %u %ld", p, wp, lp);
        SetWindowLongA(h, DWL_MSGRESULT, p == (int)wp ? 77 : 0);
        return TRUE;
    }
    if (m == WM_COMMAND)
        say("  page %d WM_COMMAND id %d code %d", p, LOWORD(wp), HIWORD(wp));
    if (quiet)
        return FALSE;
    if (m == WM_SHOWWINDOW)
        say("  page %d WM_SHOWWINDOW %u %ld", p, wp, lp);
    if (m == WM_DESTROY)
        say("  page %d WM_DESTROY", p);
    return FALSE;
}

static UINT CALLBACK page_cb(HWND h, UINT m, PROPSHEETPAGEA *p)
{
    say("  callback page %ld %s hwnd %d", p->lParam, m == PSPCB_ADDREF ? "ADDREF" : m == PSPCB_RELEASE ? "RELEASE" :
        m == PSPCB_CREATE ? "CREATE" : "?", h != NULL);
    return m == PSPCB_CREATE ? (UINT)create_result : 1;
}

static LRESULT CALLBACK spy(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_WINDOWPOSCHANGING || m == WM_WINDOWPOSCHANGED) {
        WINDOWPOS *w = (WINDOWPOS *)lp;
        say("  sheet %s flags %x %dx%d", m == WM_WINDOWPOSCHANGING ? "WINDOWPOSCHANGING" : "WINDOWPOSCHANGED", w->flags,
            w->cx, w->cy);
    } else if (m == WM_STYLECHANGING || m == WM_STYLECHANGED) {
        STYLESTRUCT *t = (STYLESTRUCT *)lp;
        say("  sheet STYLE%s %d %lx to %lx", m == WM_STYLECHANGING ? "CHANGING" : "CHANGED", (int)wp, t->styleOld,
            t->styleNew);
    } else if (m == WM_SETTEXT) {
        say("  sheet SETTEXT '%s'", (char *)lp);
    } else if (m != WM_GETICON && m != WM_GETTEXT && m != WM_PAINT && m != WM_ERASEBKGND && m != WM_SETCURSOR &&
               (m < WM_NCCREATE || m > WM_NCMBUTTONDBLCLK) && (m < WM_MOUSEFIRST || m > WM_MOUSEWHEEL) &&
               m != 0x281 && m != 0x282 && m != 0x30F && (m < WM_CTLCOLORMSGBOX || m > WM_CTLCOLORSTATIC) &&
               m != WM_SETFONT && m != WM_GETFONT && m != WM_ENTERIDLE) {
        say("  sheet message %x wp %x", m, m == WM_SETFOCUS || m == WM_KILLFOCUS || m == WM_ACTIVATEAPP ? 0 : wp);
    }
    return CallWindowProcA(old_proc, h, m, wp, lp);
}

static int CALLBACK sheet_cb(HWND h, UINT m, LPARAM lp)
{
    if (m == PSCB_PRECREATE) {
        const DWORD *t = (const DWORD *)lp;
        const WORD *w = (const WORD *)lp;
        if (t[0] == 0xFFFF0001)
            say("  callback PRECREATE DLGTEMPLATEEX style %lx ex %lx", t[3], t[2]);
        else
            say("  callback PRECREATE style %lx ex %lx items %u size %d %d", t[0], t[1], w[4], w[7], w[8]);
    } else if (m == PSCB_INITIALIZED) {
        sheet = h;
        say("  callback INITIALIZED lParam %ld, page %d, visible %d, focus %d", lp, idx(h), IsWindowVisible(h),
            GetFocus() ? GetDlgCtrlID(GetFocus()) : -1);
        if (subclass)
            old_proc = (WNDPROC)SetWindowLongA(h, GWL_WNDPROC, (LONG)spy);
        for (int i = 0; i < nposts; i++)
            PostMessageA(h, post[i][0], post[i][1], (LPARAM)post[i][2]);
    } else if (m == PSCB_BUTTONPRESSED) {
        say("  callback BUTTONPRESSED %ld", lp);
        return button_result;
    } else {
        say("  callback %u %ld", m, lp);
    }
    return 0;
}

/* the sheet's windows: what is there, shown, enabled and where */
static void layout(HWND s)
{
    RECT r, c;
    char t[128], k[64];
    GetClientRect(s, &c);
    GetWindowTextA(s, t, sizeof t);
    say("  sheet '%s' client %ld %ld style %lx ex %lx", t, c.right, c.bottom, GetWindowLongA(s, GWL_STYLE),
        GetWindowLongA(s, GWL_EXSTYLE));
    GetWindowRect(s, &r);
    say("  at %ld %ld", r.left, r.top);
    for (HWND w = GetWindow(s, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT)) {
        GetClassNameA(w, k, sizeof k);
        GetWindowTextA(w, t, sizeof t);
        GetWindowRect(w, &r);
        MapWindowPoints(NULL, s, (POINT *)&r, 2);
        LONG st = GetWindowLongA(w, GWL_STYLE);
        say("    %s id %d '%s' %ld,%ld %ldx%ld style %lx ex %lx%s%s", k, k[0] == '#' ? 0 : GetDlgCtrlID(w), t, r.left,
            r.top, r.right - r.left, r.bottom - r.top, st, GetWindowLongA(w, GWL_EXSTYLE),
            st & WS_VISIBLE ? "" : " hidden", st & WS_DISABLED ? " disabled" : "");
    }
}

static const int btn[] = { IDOK, IDCANCEL, 0x3021, IDHELP, 0x3023, 0x3024, 0x3025 };
static const char *const bname[] = { "ok", "cancel", "apply", "help", "back", "next", "finish" };

static void state(HWND s, const char *what)
{
    char t[400];
    int n = 0;
    for (int i = 0; i < 7; i++) {
        HWND b = GetDlgItem(s, btn[i]);
        if (!b)
            continue;
        LONG st = GetWindowLongA(b, GWL_STYLE);
        n += wsprintfA(t + n, " %s%s%s%s", bname[i], st & WS_VISIBLE ? "" : "-hid", st & WS_DISABLED ? "-dis" : "",
                       (st & 15) == BS_DEFPUSHBUTTON ? "-def" : "");
    }
    t[n] = 0;
    char cap[128];
    GetWindowTextA(s, cap, sizeof cap);
    LRESULT d = SendMessageA(s, DM_GETDEFID, 0, 0);
    HWND f = GetFocus();
    int real = -1;
    HWND p = (HWND)SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0);
    if (p)
        real = (int)SendMessageA(s, PSM_HWNDTOINDEX, (WPARAM)p, 0);
    say("  = %s: page %d (index %d) '%s' focus %d defid %d/%x%s", what, idx(s), real, cap, f ? GetDlgCtrlID(f) : -1,
        LOWORD(d), HIWORD(d), t);
}

static void pump(HWND s)
{
    MSG m;
    for (int i = 0; i < 20; i++) {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE))
            if (!IsWindow(s) || !SendMessageA(s, PSM_ISDIALOGMESSAGE, 0, (LPARAM)&m)) {
                TranslateMessage(&m);
                DispatchMessageA(&m);
            }
        Sleep(5);
    }
}

static PROPSHEETPAGEA pg[8];
static PROPSHEETHEADERA ph;

static void clear(void)
{
    zero(res, sizeof res);
    zero(has, sizeof has);
    zero(pg, sizeof pg);
    zero(&ph, sizeof ph);
    for (int i = 0; i < 8; i++)
        set_buttons[i] = -1;
    nposts = quiet = accel = which = subclass = focus_id = button_result = 0;
    create_result = 1;
    sheet = NULL;
}

static void page(int i, int id)
{
    pg[i].dwSize = sizeof pg[0];
    pg[i].hInstance = inst;
    pg[i].pszTemplate = MAKEINTRESOURCEA(id);
    pg[i].pfnDlgProc = page_proc;
    pg[i].lParam = i;
}

static HWND make(DWORD flags, int n)
{
    ph.dwSize = sizeof ph;
    ph.dwFlags = flags | PSH_PROPSHEETPAGE | PSH_USECALLBACK;
    ph.hInstance = inst;
    if (!ph.pszCaption)
        ph.pszCaption = "Caption";
    ph.nPages = (UINT)n;
    ph.ppsp = pg;
    ph.pfnCallback = sheet_cb;
    INT_PTR r = PropertySheetA(&ph);
    if (flags & PSH_MODELESS)
        return (HWND)r;
    say("  PropertySheet gave %ld", (long)r);
    return NULL;
}

static int begin(int n, const char *what)
{
    if (only && (n < only || n > last))
        return 0;
    clear();
    say("case %d: %s", n, what);
    return 1;
}

static void end(HWND s)
{
    DestroyWindow(s);
    pump(s);
}

static void press(HWND s, int b, const char *what)
{
    say("  > %s", what);
    SendMessageA(s, PSM_PRESSBUTTON, (WPARAM)b, 0);
    pump(s);
    state(s, what);
}

static void cmd(HWND s, int id, const char *what)
{
    say("  > %s", what);
    HWND b = GetDlgItem(s, id);
    SendMessageA(b, BM_CLICK, 0, 0);
    pump(s);
    if (IsWindow(s))
        state(s, what);
    else
        say("  sheet gone");
}

static void send(HWND s, UINT m, WPARAM wp, LPARAM lp, const char *what)
{
    say("  > %s", what);
    LRESULT r = SendMessageA(s, m, wp, lp);
    pump(s);
    say("  gave %ld", (long)r);
    state(s, what);
}

static void key(HWND s, UINT vk, int ctrl, int shift, const char *what)
{
    say("  > key %s", what);
    if (ctrl)
        keybd_event(VK_CONTROL, 0x1D, 0, 0);
    if (shift)
        keybd_event(VK_SHIFT, 0x2A, 0, 0);
    keybd_event((BYTE)vk, 0, 0, 0);
    pump(s);
    keybd_event((BYTE)vk, 0, KEYEVENTF_KEYUP, 0);
    if (shift)
        keybd_event(VK_SHIFT, 0x2A, KEYEVENTF_KEYUP, 0);
    if (ctrl)
        keybd_event(VK_CONTROL, 0x1D, KEYEVENTF_KEYUP, 0);
    pump(s);
    if (IsWindow(s))
        state(s, what);
    else
        say("  sheet gone");
}

static void give(int p, UINT code, LONG r)
{
    has[p][PSN_FIRST - code] = 1;
    res[p][PSN_FIRST - code] = r;
}

static void queue(UINT m, WPARAM wp, LPARAM lp)
{
    post[nposts][0] = m;
    post[nposts][1] = wp;
    post[nposts++][2] = (UINT)lp;
}

static void cases(void)
{
    HWND s;
    if (begin(1, "sheet, three pages")) {
        page(0, 101), page(1, 102), page(2, 104);
        pg[1].dwFlags = PSP_USECALLBACK;
        pg[1].pfnCallback = page_cb;
        s = make(PSH_MODELESS, 3);
        pump(s);
        state(s, "start"), layout(s);
        send(s, PSM_SETCURSEL, 1, 0, "to 1");
        layout(s);
        send(s, PSM_CHANGED, SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0), 0, "changed");
        send(s, PSM_SETCURSEL, 2, 0, "to 2");
        send(s, PSM_CHANGED, SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0), 0, "changed 2");
        send(s, PSM_UNCHANGED, SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0), 0, "unchanged 2");
        send(s, PSM_SETCURSEL, 0, 0, "to 0, first still changed");
        cmd(s, 0x3021, "apply");
        press(s, PSBTN_APPLYNOW, "press apply when disabled");
        send(s, PSM_APPLY, 0, 0, "PSM_APPLY");
        send(s, PSM_CANCELTOCLOSE, 0, 0, "cancel to close");
        cmd(s, IDCANCEL, "cancel");
        say("  current page hwnd %d", SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0) != 0);
        say("  result %ld", (long)SendMessageA(s, PSM_GETRESULT, 0, 0));
        end(s);
    }
    if (begin(2, "sheet, ok and refusals")) {
        page(0, 102), page(1, 103), page(2, 104);
        s = make(PSH_MODELESS, 3);
        pump(s);
        send(s, PSM_SETCURSEL, 1, 0, "to 1");
        send(s, PSM_SETCURSEL, 2, 0, "to 2");
        give(2, PSN_KILLACTIVE, 1);
        send(s, PSM_SETCURSEL, 0, 0, "to 0, KILLACTIVE refused");
        cmd(s, IDOK, "ok, KILLACTIVE refused");
        give(2, PSN_KILLACTIVE, 0);
        give(1, PSN_APPLY, PSNRET_INVALID);
        cmd(s, IDOK, "ok, page 1 PSNRET_INVALID");
        give(1, PSN_APPLY, PSNRET_INVALID_NOCHANGEPAGE);
        send(s, PSM_SETCURSEL, 0, 0, "to 0");
        cmd(s, IDOK, "ok, page 1 PSNRET_INVALID_NOCHANGEPAGE");
        give(1, PSN_APPLY, 0);
        give(0, PSN_QUERYCANCEL, 1);
        cmd(s, IDCANCEL, "cancel refused");
        send(s, WM_SYSCOMMAND, SC_CLOSE, 0, "SC_CLOSE refused");
        cmd(s, IDOK, "ok");
        say("  current page hwnd %d", SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0) != 0);
        say("  result %ld", (long)SendMessageA(s, PSM_GETRESULT, 0, 0));
        end(s);
    }
    if (begin(3, "SETACTIVE results and start page")) {
        page(0, 101), page(1, 102), page(2, 103), page(3, 104);
        ph.nStartPage = 1;
        give(1, PSN_SETACTIVE, -1);
        s = make(PSH_MODELESS, 4);
        pump(s);
        state(s, "start at 1, which gives -1");
        give(1, PSN_SETACTIVE, 104);
        send(s, PSM_SETCURSEL, 0, 0, "to 0");
        send(s, PSM_SETCURSEL, 1, 0, "to 1, which gives id 104");
        give(2, PSN_SETACTIVE, -1);
        give(3, PSN_SETACTIVE, -1);
        send(s, PSM_SETCURSEL, 0, 0, "to 0");
        send(s, PSM_SETCURSEL, 2, 0, "to 2, which gives -1, and 3 too");
        send(s, PSM_SETCURSEL, 9, 0, "to 9");
        send(s, PSM_SETCURSEL, 0, 1234, "to a bad handle");
        send(s, PSM_SETCURSELID, 0, 102, "to id 102");
        send(s, PSM_SETCURSELID, 0, 999, "to id 999");
        end(s);
    }
    if (begin(4, "QUERYINITIALFOCUS and keys in a sheet")) {
        page(0, 102), page(1, 102), page(2, 104);
        focus_id = 1002;
        s = make(PSH_MODELESS | PSH_HASHELP, 3);
        pump(s);
        state(s, "start"), layout(s);
        focus_id = 0;
        key(s, VK_TAB, 1, 0, "Ctrl+Tab");
        key(s, VK_NEXT, 1, 0, "Ctrl+PgDn");
        key(s, VK_NEXT, 1, 0, "Ctrl+PgDn");
        key(s, VK_PRIOR, 1, 0, "Ctrl+PgUp");
        key(s, VK_TAB, 1, 1, "Ctrl+Shift+Tab");
        key(s, VK_TAB, 0, 0, "Tab");
        key(s, VK_F1, 0, 0, "F1");
        cmd(s, IDHELP, "help");
        send(s, PSM_SETCURSEL, 2, 0, "to 2");
        key(s, VK_RETURN, 0, 0, "Enter on a page with a default button");
        HWND tab = (HWND)SendMessageA(s, PSM_GETTABCONTROL, 0, 0);
        RECT r;
        SendMessageA(tab, TCM_GETITEMRECT, 1, (LPARAM)&r);
        say("  > click tab 1");
        SendMessageA(tab, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
        SendMessageA(tab, WM_LBUTTONUP, 0, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
        pump(s);
        state(s, "click tab 1");
        SetFocus(tab);
        key(s, VK_RIGHT, 0, 0, "Right on the tabs");
        key(s, VK_ESCAPE, 0, 0, "Esc");
        end(s);
    }
    if (begin(5, "PSP_PREMATURE, HASHELP, callbacks, titles")) {
        page(0, 101), page(1, 102), page(2, 103), page(3, 104);
        pg[0].dwFlags = PSP_USETITLE | PSP_USECALLBACK;
        pg[0].pszTitle = "Own title";
        pg[2].dwFlags = PSP_PREMATURE | PSP_USECALLBACK | PSP_HASHELP;
        pg[3].dwFlags = PSP_PREMATURE;
        for (int i = 0; i < 4; i++)
            pg[i].pfnCallback = page_cb;
        s = make(PSH_MODELESS | PSH_PROPTITLE, 4);
        pump(s);
        state(s, "start");
        for (int i = 0; i < 4; i++)
            say("  page %d made %d", i, SendMessageA(s, PSM_INDEXTOHWND, (WPARAM)i, 0) != 0);
        send(s, PSM_SETCURSEL, 2, 0, "to 2, which has help");
        layout(s);
        send(s, PSM_SETTITLEA, 0, (LPARAM)"New", "title");
        send(s, PSM_SETTITLEA, PSH_PROPTITLE, (LPARAM)"New", "proptitle");
        HWND tab = (HWND)SendMessageA(s, PSM_GETTABCONTROL, 0, 0);
        for (int i = 0; i < 4; i++) {
            TCITEMA ti;
            char t[64] = "";
            ti.mask = TCIF_TEXT | TCIF_PARAM | TCIF_IMAGE;
            ti.pszText = t;
            ti.cchTextMax = sizeof t;
            SendMessageA(tab, TCM_GETITEMA, (WPARAM)i, (LPARAM)&ti);
            RECT r;
            SendMessageA(tab, TCM_GETITEMRECT, (WPARAM)i, (LPARAM)&r);
            say("  tab %d '%s' image %d at %ld,%ld %ldx%ld", i, t, ti.iImage, r.left, r.top, r.right - r.left,
                r.bottom - r.top);
        }
        end(s);
    }
    if (begin(6, "wizard")) {
        page(0, 101), page(1, 102), page(2, 103), page(3, 104);
        pg[3].dwFlags = PSP_USETITLE;
        pg[3].pszTitle = "Last";
        s = make(PSH_MODELESS | PSH_WIZARD, 4);
        pump(s);
        state(s, "start"), layout(s);
        press(s, PSBTN_NEXT, "next");
        layout(s);
        press(s, PSBTN_NEXT, "next");
        press(s, PSBTN_BACK, "back");
        press(s, PSBTN_NEXT, "next");
        press(s, PSBTN_NEXT, "next");
        press(s, PSBTN_NEXT, "next on the last page");
        press(s, PSBTN_BACK, "back");
        press(s, PSBTN_BACK, "back");
        press(s, PSBTN_BACK, "back");
        press(s, PSBTN_BACK, "back on the first page");
        press(s, PSBTN_OK, "ok");
        press(s, PSBTN_APPLYNOW, "apply");
        press(s, PSBTN_HELP, "help");
        press(s, PSBTN_FINISH, "finish");
        say("  current page hwnd %d", SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0) != 0);
        say("  result %ld", (long)SendMessageA(s, PSM_GETRESULT, 0, 0));
        end(s);
    }
    if (begin(7, "wizard buttons")) {
        static const int set[] = { 0, 1, 2, 3, 4, 5, 8, 9, 6, 3, 0, 3 };
        page(0, 101), page(1, 102), page(2, 103);
        s = make(PSH_MODELESS | PSH_WIZARD, 3);
        pump(s);
        for (int i = 0; i < 12; i++) {
            char t[32];
            wsprintfA(t, "buttons %x", set[i]);
            send(s, PSM_SETWIZBUTTONS, 0, set[i], t);
        }
        press(s, PSBTN_NEXT, "next");
        for (int i = 0; i < 12; i++) {
            char t[32];
            wsprintfA(t, "buttons %x", set[i]);
            send(s, PSM_SETWIZBUTTONS, 0, set[i], t);
        }
        send(s, PSM_SETFINISHTEXTA, 0, (LPARAM)"Do it", "finish text");
        layout(s);
        send(s, PSM_SETWIZBUTTONS, 0, 3, "buttons 3");
        send(s, PSM_SETTITLEA, 0, (LPARAM)"Other", "title");
        send(s, PSM_CHANGED, 0, 0, "changed");
        send(s, PSM_CANCELTOCLOSE, 0, 0, "cancel to close");
        layout(s);
        cmd(s, IDCANCEL, "cancel");
        end(s);
    }
    if (begin(8, "wizard: buttons set at SETACTIVE, results of WIZNEXT and WIZBACK")) {
        page(0, 101), page(1, 102), page(2, 103), page(3, 104);
        set_buttons[0] = PSWIZB_NEXT;
        set_buttons[1] = set_buttons[2] = PSWIZB_NEXT | PSWIZB_BACK;
        set_buttons[3] = PSWIZB_FINISH | PSWIZB_BACK;
        s = make(PSH_MODELESS | PSH_WIZARD | PSH_HASHELP, 4);
        pump(s);
        state(s, "start"), layout(s);
        give(0, PSN_WIZNEXT, -1);
        cmd(s, 0x3024, "next refused");
        give(0, PSN_WIZNEXT, 103);
        cmd(s, 0x3024, "next gives id 103");
        give(2, PSN_WIZBACK, -1);
        cmd(s, 0x3023, "back refused");
        give(2, PSN_WIZBACK, 101);
        cmd(s, 0x3023, "back gives id 101");
        give(0, PSN_WIZNEXT, 999);
        cmd(s, 0x3024, "next gives id 999");
        give(0, PSN_WIZNEXT, 0);
        give(1, PSN_SETACTIVE, -1);
        cmd(s, 0x3024, "next, SETACTIVE of 1 gives -1");
        cmd(s, 0x3023, "back, SETACTIVE of 1 gives -1");
        give(1, PSN_SETACTIVE, 0);
        give(1, PSN_WIZNEXT, 104);
        give(0, PSN_KILLACTIVE, 1);
        cmd(s, 0x3024, "next, KILLACTIVE refuses");
        give(0, PSN_KILLACTIVE, 0);
        cmd(s, 0x3024, "next");
        cmd(s, 0x3024, "next gives 104");
        layout(s);
        give(3, PSN_WIZFINISH, 1);
        cmd(s, 0x3025, "finish refused");
        give(3, PSN_WIZFINISH, 0);
        cmd(s, IDHELP, "help");
        cmd(s, 0x3025, "finish");
        say("  current page hwnd %d", SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0) != 0);
        end(s);
    }
    if (begin(9, "wizard: keys and initial focus")) {
        page(0, 102), page(1, 104), page(2, 101);
        focus_id = 1002;
        s = make(PSH_MODELESS | PSH_WIZARD, 3);
        pump(s);
        state(s, "start");
        focus_id = 0;
        key(s, VK_TAB, 0, 0, "Tab");
        key(s, VK_RETURN, 0, 0, "Enter");
        key(s, VK_RETURN, 0, 0, "Enter");
        key(s, VK_TAB, 1, 0, "Ctrl+Tab");
        key(s, VK_PRIOR, 1, 0, "Ctrl+PgUp");
        key(s, VK_NEXT, 1, 0, "Ctrl+PgDn");
        key(s, VK_NEXT, 1, 0, "Ctrl+PgDn");
        key(s, 'B', 0, 0, "B");
        key(s, VK_ESCAPE, 0, 0, "Esc");
        end(s);
    }
    if (begin(10, "wizard with PSH_WIZARDHASFINISH")) {
        page(0, 101), page(1, 102), page(2, 103);
        s = make(PSH_MODELESS | PSH_WIZARD | PSH_WIZARDHASFINISH | PSH_HASHELP, 3);
        pump(s);
        state(s, "start"), layout(s);
        send(s, PSM_SETWIZBUTTONS, 0, PSWIZB_NEXT, "buttons 2");
        send(s, PSM_SETWIZBUTTONS, 0, PSWIZB_NEXT | PSWIZB_FINISH, "buttons 6");
        send(s, PSM_SETWIZBUTTONS, 0, PSWIZB_BACK | PSWIZB_DISABLEDFINISH, "buttons 9");
        send(s, PSM_SETWIZBUTTONS, 0, PSWIZB_BACK | PSWIZB_NEXT, "buttons 3");
        press(s, PSBTN_NEXT, "next");
        end(s);
    }
    for (int k = 0; k < 4; k++) {
        static const DWORD f[4] = { 0x2000, 0x2000 | PSH_HEADER | PSH_WATERMARK, 0x1000000, 0x1000000 | PSH_HEADER | PSH_WATERMARK };
        char t[64];
        wsprintfA(t, "wizard 97, flags %lx", f[k]);
        if (!begin(11 + k, t))
            continue;
        page(0, 101), page(1, 108), page(2, 108);
        pg[0].dwFlags = PSP_HIDEHEADER;
        pg[1].dwFlags = PSP_USEHEADERTITLE | PSP_USEHEADERSUBTITLE;
        pg[1].pszHeaderTitle = "Header title";
        pg[1].pszHeaderSubTitle = "Header subtitle";
        s = make(PSH_MODELESS | f[k], 3);
        pump(s);
        state(s, "start"), layout(s);
        press(s, PSBTN_NEXT, "next");
        layout(s);
        press(s, PSBTN_NEXT, "next");
        end(s);
    }
    if (begin(15, "wizard sizes: large page")) {
        page(0, 101), page(1, 105);
        s = make(PSH_MODELESS | PSH_WIZARD, 2);
        pump(s);
        layout(s);
        press(s, PSBTN_NEXT, "next");
        layout(s);
        end(s);
    }
    if (begin(16, "sheet sizes: small page")) {
        page(0, 107);
        s = make(PSH_MODELESS, 1);
        pump(s);
        layout(s);
        end(s);
        clear();
        page(0, 107);
        s = make(PSH_MODELESS | PSH_WIZARD, 1);
        pump(s);
        state(s, "wizard of one page"), layout(s);
        end(s);
        clear();
        page(0, 105), page(1, 107);
        s = make(PSH_MODELESS | PSH_NOAPPLYNOW, 2);
        pump(s);
        layout(s);
        end(s);
        clear();
        page(0, 105);
        s = make(PSH_MODELESS | PSH_NOAPPLYNOW | PSH_HASHELP, 1);
        pump(s);
        layout(s);
        end(s);
    }
    if (begin(17, "pages added, inserted, removed")) {
        page(0, 101), page(1, 102), page(2, 103), page(3, 104), page(4, 105);
        s = make(PSH_MODELESS, 2);
        pump(s);
        HPROPSHEETPAGE a = CreatePropertySheetPageA(&pg[2]), b = CreatePropertySheetPageA(&pg[3]),
                       c = CreatePropertySheetPageA(&pg[4]);
        send(s, PSM_ADDPAGE, 0, (LPARAM)a, "add");
        send(s, PSM_INSERTPAGE, 0, (LPARAM)b, "insert at 0");
        send(s, PSM_INSERTPAGE, (WPARAM)a, (LPARAM)c, "insert at handle");
        layout(s);
        for (int i = 0; i < 6; i++) {
            HPROPSHEETPAGE h = (HPROPSHEETPAGE)SendMessageA(s, PSM_INDEXTOPAGE, (WPARAM)i, 0);
            say("  index %d: id %ld, page %s, hwnd %d", i, (long)SendMessageA(s, PSM_INDEXTOID, (WPARAM)i, 0),
                h == a ? "a" : h == b ? "b" : h == c ? "c" : h ? "other" : "none",
                SendMessageA(s, PSM_INDEXTOHWND, (WPARAM)i, 0) != 0);
        }
        say("  a %ld b %ld c %ld bad %ld, id 103 %ld id 999 %ld, hwnd %ld",
            (long)SendMessageA(s, PSM_PAGETOINDEX, 0, (LPARAM)a), (long)SendMessageA(s, PSM_PAGETOINDEX, 0, (LPARAM)b),
            (long)SendMessageA(s, PSM_PAGETOINDEX, 0, (LPARAM)c), (long)SendMessageA(s, PSM_PAGETOINDEX, 0, 0),
            (long)SendMessageA(s, PSM_IDTOINDEX, 0, 103), (long)SendMessageA(s, PSM_IDTOINDEX, 0, 999),
            (long)SendMessageA(s, PSM_HWNDTOINDEX, 0, 0));
        send(s, PSM_RECALCPAGESIZES, 0, 0, "recalc sizes");
        layout(s);
        send(s, PSM_SETCURSEL, 2, 0, "to 2");
        send(s, PSM_QUERYSIBLINGS, 1, 5, "siblings");
        send(s, PSM_QUERYSIBLINGS, 7, 5, "siblings, none answers");
        send(s, PSM_REMOVEPAGE, 2, 0, "remove the current");
        send(s, PSM_REMOVEPAGE, 0, (LPARAM)b, "remove b");
        send(s, PSM_REMOVEPAGE, 0, 0, "remove 0");
        send(s, PSM_REMOVEPAGE, 0, 0, "remove 0");
        send(s, PSM_REMOVEPAGE, 0, 0, "remove 0");
        end(s);
    }
    if (begin(18, "a page that cannot be made")) {
        page(0, 101), page(1, 106), page(2, 102);
        s = make(PSH_MODELESS, 3);
        pump(s);
        send(s, PSM_SETCURSEL, 1, 0, "to 1, which has a bad class");
        send(s, PSM_SETCURSEL, 0, 0, "to 0");
        pg[2].dwFlags = PSP_USECALLBACK;
        end(s);
        clear();
        page(0, 101), page(1, 102);
        pg[1].dwFlags = PSP_USECALLBACK;
        pg[1].pfnCallback = page_cb;
        create_result = 0;
        s = make(PSH_MODELESS, 2);
        pump(s);
        send(s, PSM_SETCURSEL, 1, 0, "to 1, PSPCB_CREATE gives 0");
        end(s);
        clear();
        page(0, 101), page(1, 106), page(2, 102);
        s = make(PSH_MODELESS | PSH_WIZARD, 3);
        pump(s);
        press(s, PSBTN_NEXT, "next, a bad class");
        end(s);
    }
    /* modal: what PropertySheet returns */
    for (int k = 0; k < 12; k++) {
        static const struct { DWORD f; const char *what; UINT m[3]; UINT b[3]; } q[12] = {
            { 0, "modal: ok, nothing changed", { PSM_PRESSBUTTON }, { PSBTN_OK } },
            { 0, "modal: ok, changed", { PSM_CHANGED, PSM_PRESSBUTTON }, { 0, PSBTN_OK } },
            { 0, "modal: cancel", { PSM_PRESSBUTTON }, { PSBTN_CANCEL } },
            { 0, "modal: apply, cancel", { PSM_CHANGED, PSM_PRESSBUTTON, PSM_PRESSBUTTON }, { 0, PSBTN_APPLYNOW, PSBTN_CANCEL } },
            { 0, "modal: restart, ok", { PSM_RESTARTWINDOWS, PSM_PRESSBUTTON }, { 0, PSBTN_OK } },
            { 0, "modal: reboot, cancel", { PSM_REBOOTSYSTEM, PSM_PRESSBUTTON }, { 0, PSBTN_CANCEL } },
            { 0, "modal: restart and reboot, ok", { PSM_RESTARTWINDOWS, PSM_REBOOTSYSTEM, PSM_PRESSBUTTON }, { 0, 0, PSBTN_OK } },
            { PSH_WIZARD, "modal wizard: finish", { PSM_PRESSBUTTON, PSM_PRESSBUTTON }, { PSBTN_NEXT, PSBTN_FINISH } },
            { PSH_WIZARD, "modal wizard: cancel", { PSM_PRESSBUTTON, PSM_PRESSBUTTON }, { PSBTN_NEXT, PSBTN_CANCEL } },
            { PSH_WIZARD, "modal wizard: WM_CLOSE", { WM_SYSCOMMAND }, { SC_CLOSE } },
            { PSH_WIZARD, "modal wizard: finish, reboot", { PSM_REBOOTSYSTEM, PSM_PRESSBUTTON }, { 0, PSBTN_FINISH } },
            { 0, "modal: cancel to close, close", { PSM_CANCELTOCLOSE, PSM_PRESSBUTTON }, { 0, PSBTN_CANCEL } } };
        if (!begin(20 + k, q[k].what))
            continue;
        page(0, 101), page(1, 102);
        for (int i = 0; i < 3 && q[k].m[i]; i++)
            queue(q[k].m[i], q[k].b[i], 0);
        make(q[k].f, 2);
    }
    if (begin(32, "modal: finish gives a result")) {
        page(0, 101), page(1, 102);
        give(0, PSN_WIZFINISH, 0);
        ph.nStartPage = 1;
        queue(PSM_PRESSBUTTON, PSBTN_FINISH, 0);
        make(PSH_WIZARD, 2);
    }
    if (begin(33, "modal: no page")) {
        make(0, 0);
        clear();
        page(0, 106);
        queue(PSM_PRESSBUTTON, PSBTN_CANCEL, 0);
        make(0, 1);
    }
}

static void pages(HWND s)
{
    for (int i = 0; i < 5; i++)
        say("  index %d: id %ld, hwnd %d", i, (long)SendMessageA(s, PSM_INDEXTOID, (WPARAM)i, 0),
            SendMessageA(s, PSM_INDEXTOHWND, (WPARAM)i, 0) != 0);
}

/* a picture for whoever watches the screen (QEMU's screendump) */
static void shot(HWND s, const char *what)
{
    SetWindowPos(s, NULL, 20, 20, 0, 0, SWP_NOSIZE | SWP_NOZORDER);
    pump(s);
    say("SHOT %s", what);
    Sleep(2500);
}

static HBITMAP picture(int w, int h, COLORREF c)
{
    HDC d = GetDC(NULL), m = CreateCompatibleDC(d);
    HBITMAP b = CreateCompatibleBitmap(d, w, h);
    HGDIOBJ o = SelectObject(m, b);
    RECT r = { 0, 0, w, h };
    HBRUSH k = CreateSolidBrush(c);
    FillRect(m, &r, k);
    DeleteObject(k);
    MoveToEx(m, 0, 0, NULL);
    LineTo(m, w, h);
    SelectObject(m, o);
    DeleteDC(m);
    ReleaseDC(NULL, d);
    return b;
}

static void more(void)
{
    HWND s;
    if (begin(40, "position over a parent")) {
        static const short at[6][5] = { { 100, 80, 300, 200, 0 }, { 0, 0, 100, 60, 0 }, { 500, 400, 100, 60, 0 },
            { 100, 80, 300, 200, 1 }, { 500, 400, 100, 60, 1 }, { 100, 80, 300, 200, 0 } };
        for (int i = 0; i < 6; i++) {
            clear();
            HWND p = CreateWindowExA(0, "Static", "Parent", WS_POPUP | WS_CAPTION | WS_VISIBLE, at[i][0], at[i][1],
                                     at[i][2], at[i][3], NULL, NULL, inst, NULL);
            HWND k = CreateWindowExA(0, "Static", "Child", WS_CHILD | WS_VISIBLE, 10, 20, 50, 20, p, NULL, inst, NULL);
            quiet = 1;
            page(0, 101);
            ph.hwndParent = i == 5 ? k : p;
            s = make(PSH_MODELESS | (at[i][4] ? PSH_WIZARD : 0), 1);
            pump(s);
            RECT r;
            GetWindowRect(s, &r);
            say("  parent %d %d: sheet %ld %ld size %ld %ld owner %s", at[i][0], at[i][1], r.left, r.top, r.right - r.left,
                r.bottom - r.top, GetWindow(s, GW_OWNER) == p ? "parent" : GetWindow(s, GW_OWNER) ? "other" : "none");
            end(s);
            DestroyWindow(p);
        }
    }
    if (begin(41, "wizard: which button is the default")) {
        page(0, 101), page(1, 102), page(2, 103), page(3, 104);
        s = make(PSH_MODELESS | PSH_WIZARD, 4);
        quiet = 1;
        pump(s);
        send(s, PSM_SETWIZBUTTONS, 0, 1, "buttons 1");
        send(s, PSM_SETWIZBUTTONS, 0, 3, "buttons 3");
        SetFocus(GetDlgItem(s, IDCANCEL));
        send(s, PSM_SETWIZBUTTONS, 0, 3, "buttons 3, focus on Cancel");
        for (int i = 0; i < 4; i++)
            set_buttons[i] = 3;
        press(s, PSBTN_NEXT, "next");
        press(s, PSBTN_NEXT, "next");
        press(s, PSBTN_NEXT, "next");
        press(s, PSBTN_BACK, "back, buttons 3 at SETACTIVE");
        for (int i = 0; i < 4; i++)
            set_buttons[i] = -1;
        give(2, PSN_WIZBACK, -1);
        send(s, PSM_SETWIZBUTTONS, 0, 3, "buttons 3");
        press(s, PSBTN_BACK, "back refused");
        give(2, PSN_WIZBACK, 0);
        key(s, VK_PRIOR, 1, 0, "Ctrl+PgUp");
        cmd(s, 0x3023, "click back");
        press(s, PSBTN_NEXT, "next");
        send(s, PSM_SETCURSEL, 3, 0, "SETCURSEL 3");
        send(s, PSM_SETCURSEL, 0, 0, "SETCURSEL 0");
        key(s, VK_TAB, 0, 0, "Tab");
        key(s, VK_TAB, 0, 0, "Tab");
        key(s, VK_NEXT, 1, 0, "Ctrl+PgDn with the focus on Cancel or Back");
        send(s, PSM_SETWIZBUTTONS, 0, 2, "buttons 2");
        press(s, PSBTN_BACK, "back, when disabled");
        key(s, VK_PRIOR, 1, 0, "Ctrl+PgUp, when Back is disabled");
        send(s, PSM_SETWIZBUTTONS, 0, 1, "buttons 1");
        key(s, VK_NEXT, 1, 0, "Ctrl+PgDn, when Next is disabled");
        send(s, PSM_SETWIZBUTTONS, 0, 4, "buttons 4");
        key(s, VK_NEXT, 1, 0, "Ctrl+PgDn, when Next is hidden");
        end(s);
    }
    if (begin(42, "SETACTIVE gives -1 on the way back")) {
        page(0, 101), page(1, 102), page(2, 103), page(3, 104);
        ph.nStartPage = 3;
        s = make(PSH_MODELESS, 4);
        pump(s);
        give(2, PSN_SETACTIVE, -1);
        send(s, PSM_SETCURSEL, 2, 0, "3 to 2, which gives -1");
        send(s, PSM_SETCURSEL, 0, 0, "to 0");
        send(s, PSM_SETCURSEL, 3, 0, "to 3");
        give(1, PSN_SETACTIVE, -1);
        send(s, PSM_SETCURSEL, 1, 0, "to 1; 1 and 2 give -1");
        end(s);
        clear();
        page(0, 101), page(1, 102), page(2, 103), page(3, 104);
        ph.nStartPage = 3;
        s = make(PSH_MODELESS | PSH_WIZARD, 4);
        pump(s);
        give(2, PSN_SETACTIVE, -1);
        send(s, PSM_SETCURSEL, 2, 0, "wizard: 3 to 2, which gives -1");
        send(s, PSM_SETCURSEL, 0, 0, "to 0");
        give(0, PSN_SETACTIVE, -1);
        send(s, PSM_SETCURSEL, 1, 0, "to 1");
        press(s, PSBTN_BACK, "back; 0 gives -1");
        end(s);
        clear();
        page(0, 101), page(1, 102);
        give(0, PSN_SETACTIVE, -1);
        give(1, PSN_SETACTIVE, -1);
        s = make(PSH_MODELESS, 2);
        say("  all give -1: made %d", s != NULL && IsWindow(s));
        if (IsWindow(s))
            state(s, "all give -1"), end(s);
    }
    if (begin(43, "pages after one could not be made")) {
        page(0, 101), page(1, 106), page(2, 102);
        s = make(PSH_MODELESS, 3);
        pump(s);
        send(s, PSM_SETCURSEL, 1, 0, "to 1, which has a bad class");
        pages(s);
        end(s);
        clear();
        page(0, 101), page(1, 102), page(2, 103);
        pg[1].dwFlags = PSP_USECALLBACK;
        pg[1].pfnCallback = page_cb;
        create_result = 0;
        s = make(PSH_MODELESS, 3);
        pump(s);
        send(s, PSM_SETCURSEL, 1, 0, "to 1, PSPCB_CREATE gives 0");
        pages(s);
        end(s);
        clear();
        page(0, 106), page(1, 102);
        s = make(PSH_MODELESS, 2);
        pump(s);
        state(s, "first page bad");
        pages(s);
        end(s);
    }
    if (begin(44, "messages of a sheet")) {
        page(0, 101), page(1, 102);
        subclass = 1;
        s = make(PSH_MODELESS, 2);
        say("  returned");
        pump(s);
        say("  > to 1");
        SendMessageA(s, PSM_SETCURSEL, 1, 0);
        pump(s);
        end(s);
        clear();
        page(0, 101), page(1, 102);
        subclass = 1;
        s = make(PSH_MODELESS | PSH_WIZARD, 2);
        say("  wizard returned");
        pump(s);
        say("  > next");
        SendMessageA(s, PSM_PRESSBUTTON, PSBTN_NEXT, 0);
        pump(s);
        say("  > buttons 1");
        SendMessageA(s, PSM_SETWIZBUTTONS, 0, 1);
        pump(s);
        end(s);
    }
    if (begin(45, "tabs with the focus, accelerators taken by the page")) {
        page(0, 102), page(1, 103), page(2, 104);
        s = make(PSH_MODELESS, 3);
        pump(s);
        HWND tab = (HWND)SendMessageA(s, PSM_GETTABCONTROL, 0, 0);
        SetFocus(tab);
        RECT r;
        SendMessageA(tab, TCM_GETITEMRECT, 1, (LPARAM)&r);
        say("  > click tab 1");
        SendMessageA(tab, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
        SendMessageA(tab, WM_LBUTTONUP, 0, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
        pump(s);
        state(s, "click tab 1, focus was on the tabs");
        give(1, PSN_KILLACTIVE, 1);
        SendMessageA(tab, TCM_GETITEMRECT, 0, (LPARAM)&r);
        say("  > click tab 0");
        SendMessageA(tab, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
        SendMessageA(tab, WM_LBUTTONUP, 0, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
        pump(s);
        state(s, "click tab 0, KILLACTIVE refused");
        say("  tab selection %ld", (long)SendMessageA(tab, TCM_GETCURSEL, 0, 0));
        give(1, PSN_KILLACTIVE, 0);
        send(s, PSM_SETCURSEL, 0, 0, "to 0");
        SetFocus(GetDlgItem((HWND)SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0), 1001));
        accel = 2;
        key(s, VK_TAB, 0, 0, "Tab, the page gives 2");
        accel = 0;
        SetFocus(GetDlgItem(s, IDOK));
        send(s, PSM_SETCURSEL, 1, 0, "to 1, focus was on OK");
        send(s, PSM_CHANGED, 0, 0, "changed");
        SetFocus(GetDlgItem(s, 0x3021));
        send(s, PSM_UNCHANGED, 0, 0, "unchanged, focus was on Apply");
        send(s, DM_SETDEFID, IDCANCEL, 0, "DM_SETDEFID cancel");
        send(s, PSM_SETCURSEL, 2, 0, "to 2");
        cmd(s, 0x3021, "apply");
        end(s);
    }
    if (begin(46, "wizard with help, lite, ids")) {
        page(0, 101), page(1, 102), page(2, 103);
        pg[0].dwFlags = PSP_HASHELP;
        s = make(PSH_MODELESS | PSH_WIZARD, 2);
        pump(s);
        state(s, "a page has help"), layout(s);
        press(s, PSBTN_NEXT, "next");
        end(s);
        clear();
        page(0, 101), page(1, 102);
        s = make(PSH_MODELESS | PSH_WIZARD_LITE, 2);
        pump(s);
        state(s, "lite"), layout(s);
        end(s);
        clear();
        page(0, 101), page(1, 102);
        ph.pszCaption = "Lite title";
        s = make(PSH_MODELESS | PSH_WIZARD | PSH_WIZARD_LITE, 2);
        pump(s);
        state(s, "wizard and lite"), layout(s);
        end(s);
        clear();
        page(0, 101), page(1, 102);
        ph.pStartPage = MAKEINTRESOURCEA(102);
        s = make(PSH_MODELESS | PSH_USEPSTARTPAGE, 2);
        pump(s);
        state(s, "pStartPage id 102");
        end(s);
        clear();
        page(0, 101), page(1, 102);
        pg[1].dwFlags = PSP_USETITLE;
        pg[1].pszTitle = "Second";
        ph.pStartPage = "Second";
        s = make(PSH_MODELESS | PSH_USEPSTARTPAGE, 2);
        pump(s);
        state(s, "pStartPage title");
        end(s);
        clear();
        page(0, 101), page(1, 102);
        ph.nStartPage = 7;
        s = make(PSH_MODELESS, 2);
        pump(s);
        state(s, "nStartPage 7 of 2");
        end(s);
    }
    if (begin(47, "wizard 97 sizes")) {
        static const short ids[4][3] = { { 101, 101, 0 }, { 105, 107, 0 }, { 108, 108, 0 }, { 107, 0, 0 } };
        for (int i = 0; i < 4; i++) {
            clear();
            quiet = 1;
            int n = 0;
            for (; n < 3 && ids[i][n]; n++)
                page(n, ids[i][n]);
            pg[0].dwFlags = PSP_HIDEHEADER;
            s = make(PSH_MODELESS | 0x2000, n);
            pump(s);
            layout(s);
            if (n > 1)
                press(s, PSBTN_NEXT, "next"), layout(s);
            end(s);
        }
        clear();
        page(0, 105), page(1, 107);
        quiet = 1;
        s = make(PSH_MODELESS | 0x2000, 2);
        pump(s);
        layout(s);
        end(s);
    }
    if (begin(49, "way back, results, sizes of outer pages")) {
        RECT r;
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &r, 0);
        say("  work area %ld %ld %ld %ld", r.left, r.top, r.right, r.bottom);
        page(0, 101), page(1, 102), page(2, 103), page(3, 104);
        ph.nStartPage = 2;
        quiet = 1;
        s = make(PSH_MODELESS | PSH_WIZARD, 4);
        pump(s);
        give(1, PSN_SETACTIVE, -1);
        press(s, PSBTN_BACK, "back; 1 gives -1");
        send(s, PSM_SETCURSEL, 2, 0, "to 2");
        give(0, PSN_SETACTIVE, -1);
        press(s, PSBTN_BACK, "back; 1 and 0 give -1");
        end(s);
        clear();
        page(0, 101), page(1, 102);
        quiet = 1;
        s = make(PSH_MODELESS, 2);
        pump(s);
        press(s, PSBTN_NEXT, "next in a sheet");
        press(s, PSBTN_FINISH, "finish in a sheet");
        send(s, PSM_CANCELTOCLOSE, 0, 0, "cancel to close");
        layout(s);
        send(s, PSM_CHANGED, 0, 0, "changed 0");
        send(s, PSM_REBOOTSYSTEM, 0, 0, "reboot");
        press(s, PSBTN_APPLYNOW, "apply");
        cmd(s, IDCANCEL, "cancel");
        say("  result %ld", (long)SendMessageA(s, PSM_GETRESULT, 0, 0));
        end(s);
        static const short id[4] = { 101, 105, 107, 108 };
        for (int i = 0; i < 8; i++) {
            clear();
            quiet = 1;
            page(0, id[i & 3]);
            pg[0].dwFlags = i < 4 ? PSP_HIDEHEADER : 0;
            s = make(PSH_MODELESS | 0x1000000, 1);
            pump(s);
            HWND p = (HWND)SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0);
            GetClientRect(s, &r);
            say("  wizard 97 %s page %d: client %ld %ld", i < 4 ? "outer" : "inner", id[i & 3], r.right, r.bottom);
            GetClientRect(p, &r);
            say("  page %ld %ld", r.right, r.bottom);
            end(s);
        }
    }
    if (begin(50, "keys taken by the page, what the focus selects")) {
        page(0, 102), page(1, 103);
        s = make(PSH_MODELESS, 2);
        pump(s);
        accel = PSNRET_MESSAGEHANDLED;
        key(s, VK_TAB, 0, 0, "Tab, the page gives PSNRET_MESSAGEHANDLED");
        accel = 0;
        HWND e = GetDlgItem((HWND)SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0), 1001);
        SetWindowTextA(e, "abcdef");
        SendMessageA(e, EM_SETSEL, 2, 2);
        send(s, PSM_SETCURSEL, 1, 0, "to 1");
        send(s, PSM_SETCURSEL, 0, 0, "to 0");
        say("  selection %lx", (long)SendMessageA(e, EM_GETSEL, 0, 0));
        end(s);
    }
    if (begin(51, "tab controls: rows and the display area")) {
        static const struct {
            DWORD style;
            int font, pad, il;
        } t[] = { { 0, 1, -1, 0 }, { TCS_MULTILINE, 1, -1, 0 }, { TCS_BUTTONS, 1, -1, 0 },
            { TCS_BUTTONS | TCS_MULTILINE, 1, -1, 0 }, { 0, 0, -1, 0 }, { 0, 1, 0, 0 }, { 0, 1, 5, 0 }, { 0, 1, -1, 16 },
            { 0, 1, -1, 32 }, { TCS_FIXEDWIDTH, 1, -1, 0 }, { TCS_BUTTONS | TCS_FLATBUTTONS, 1, -1, 0 } };
        for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
            HWND w = CreateWindowExA(0, WC_TABCONTROLA, "", WS_POPUP | t[i].style, 0, 0, 200, 150, NULL, NULL, inst, NULL);
            if (t[i].font)
                SendMessageA(w, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), 0);
            HIMAGELIST il = t[i].il ? ImageList_Create(t[i].il, t[i].il, ILC_MASK, 1, 1) : NULL;
            if (il)
                SendMessageA(w, TCM_SETIMAGELIST, 0, (LPARAM)il);
            if (t[i].pad >= 0)
                SendMessageA(w, TCM_SETPADDING, 0, MAKELPARAM(6, t[i].pad));
            RECT r = { 0, 0, 200, 150 }, e = r;
            SendMessageA(w, TCM_ADJUSTRECT, 0, (LPARAM)&r);
            say("  style %lx font %d pad %d icons %d: empty %ld,%ld %ld,%ld", t[i].style, t[i].font, t[i].pad, t[i].il,
                r.left, r.top, r.right, r.bottom);
            for (int k = 0; k < 5; k++) {
                TCITEMA it;
                it.mask = TCIF_TEXT | TCIF_IMAGE;
                it.pszText = k & 1 ? "Another tab" : "Tab";
                it.iImage = -1;
                SendMessageA(w, TCM_INSERTITEMA, k, (LPARAM)&it);
            }
            for (int k = 0; k < 5; k++) {
                SendMessageA(w, TCM_GETITEMRECT, k, (LPARAM)&r);
                say("    item %d %ld,%ld %ldx%ld", k, r.left, r.top, r.right - r.left, r.bottom - r.top);
            }
            r = e;
            SendMessageA(w, TCM_ADJUSTRECT, 0, (LPARAM)&r);
            say("    rows %ld, inside %ld,%ld %ld,%ld", (long)SendMessageA(w, TCM_GETROWCOUNT, 0, 0), r.left, r.top,
                r.right, r.bottom);
            r = e;
            SendMessageA(w, TCM_ADJUSTRECT, 1, (LPARAM)&r);
            say("    around %ld,%ld %ld,%ld", r.left, r.top, r.right, r.bottom);
            DestroyWindow(w);
        }
    }
    if (begin(52, "ids of pages from a template in memory and by name")) {
        static char name[] = "SHEETNAMED", same[] = "SHEETNAMED";
        const void *t2 = LockResource(LoadResource(inst, FindResourceA(inst, MAKEINTRESOURCEA(103), (LPCSTR)RT_DIALOG)));
        const void *t3 = LockResource(LoadResource(inst, FindResourceA(inst, MAKEINTRESOURCEA(104), (LPCSTR)RT_DIALOG)));
        page(0, 101), page(1, 102), page(2, 0), page(3, 0), page(4, 0);
        pg[2].dwFlags = pg[3].dwFlags = PSP_DLGINDIRECT;
        pg[2].pResource = t2;
        pg[3].pResource = t3;
        pg[4].pszTemplate = name;
        quiet = 1;
        s = make(PSH_MODELESS | PSH_WIZARD, 5);
        pump(s);
        for (int i = 0; i < 6; i++) {
            LONG id = SendMessageA(s, PSM_INDEXTOID, i, 0);
            const char *what = id == (LONG)t2 ? "template 2" : id == (LONG)t3 ? "template 3" : id == (LONG)name ? "name" :
                HIWORD(id) ? "another address" : "id";
            say("  index %d: %s %ld, its index %ld", i, what, HIWORD(id) ? 0 : id,
                (long)SendMessageA(s, PSM_IDTOINDEX, 0, id));
            if (HIWORD(id) && !IsBadStringPtrA((LPCSTR)id, 32))
                say("    text there: '%s'", !lstrcmpiA((LPCSTR)id, name) ? name : "other");
        }
        say("  indexes: 102 %ld, template 2 %ld, template 3 %ld, name %ld, the same name elsewhere %ld, 103 %ld, 0 %ld",
            (long)SendMessageA(s, PSM_IDTOINDEX, 0, 102), (long)SendMessageA(s, PSM_IDTOINDEX, 0, (LPARAM)t2),
            (long)SendMessageA(s, PSM_IDTOINDEX, 0, (LPARAM)t3), (long)SendMessageA(s, PSM_IDTOINDEX, 0, (LPARAM)name),
            (long)SendMessageA(s, PSM_IDTOINDEX, 0, (LPARAM)same), (long)SendMessageA(s, PSM_IDTOINDEX, 0, 103),
            (long)SendMessageA(s, PSM_IDTOINDEX, 0, 0));
        give(0, PSN_WIZNEXT, (LONG)t2);
        press(s, PSBTN_NEXT, "next, the answer is template 2");
        say("  index of 0: %ld", (long)SendMessageA(s, PSM_IDTOINDEX, 0, 0));
        give(2, PSN_WIZBACK, 102);
        press(s, PSBTN_BACK, "back, the answer is 102");
        give(1, PSN_WIZNEXT, (LONG)name);
        press(s, PSBTN_NEXT, "next, the answer is the name");
        give(4, PSN_WIZBACK, (LONG)t3);
        press(s, PSBTN_BACK, "back, the answer is template 3");
        give(3, PSN_WIZBACK, 555);
        press(s, PSBTN_BACK, "back, the answer is 555");
        give(3, PSN_WIZBACK, (LONG)&ph);
        press(s, PSBTN_BACK, "back, the answer is another address");
        give(3, PSN_WIZNEXT, (LONG)same);
        press(s, PSBTN_NEXT, "next, the answer is the same name elsewhere");
        send(s, PSM_SETCURSELID, 0, (LPARAM)t2, "PSM_SETCURSELID template 2");
        send(s, PSM_SETCURSELID, 0, (LPARAM)name, "PSM_SETCURSELID the name");
        send(s, PSM_SETCURSELID, 0, 101, "PSM_SETCURSELID 101");
        give(0, PSN_WIZNEXT, 0);
        give(1, PSN_SETACTIVE, (LONG)t3);
        press(s, PSBTN_NEXT, "next, page 1 sends on to template 3");
        end(s);
        clear();
        page(0, 0), page(1, 101), page(2, 0);
        pg[0].pszTemplate = name;
        pg[2].dwFlags = PSP_DLGINDIRECT;
        pg[2].pResource = t2;
        quiet = 1;
        s = make(PSH_MODELESS | PSH_WIZARD, 3);
        pump(s);
        say("  a name first: index of 0 %ld, of 1 %ld, of 102 %ld", (long)SendMessageA(s, PSM_IDTOINDEX, 0, 0),
            (long)SendMessageA(s, PSM_IDTOINDEX, 0, 1), (long)SendMessageA(s, PSM_IDTOINDEX, 0, 102));
        send(s, PSM_SETCURSELID, 0, 101, "PSM_SETCURSELID 101");
        send(s, PSM_SETCURSELID, 0, 0, "PSM_SETCURSELID 0");
        end(s);
    }
    if (begin(53, "what is selected when the pages are told")) {
        for (int wiz = 0; wiz < 2; wiz++) {
            clear();
            page(0, 101), page(1, 102), page(2, 103), page(3, 106), page(4, 104), page(5, 105);
            quiet = which = 1;
            ph.nStartPage = 1;
            s = make(wiz ? PSH_MODELESS | PSH_WIZARD : PSH_MODELESS, 6);
            pump(s);
            state(s, wiz ? "a wizard at page 1" : "a sheet at page 1");
            send(s, PSM_SETCURSEL, 2, 0, "to 2");
            give(2, PSN_KILLACTIVE, 1);
            send(s, PSM_SETCURSEL, 0, 0, "to 0, 2 refuses");
            give(2, PSN_KILLACTIVE, 0);
            give(0, PSN_SETACTIVE, -1);
            send(s, PSM_SETCURSEL, 0, 0, "to 0, which gives -1");
            give(0, PSN_SETACTIVE, 103);
            send(s, PSM_SETCURSEL, 0, 0, "to 0, which sends on to 103");
            give(0, PSN_SETACTIVE, 0);
            send(s, PSM_SETCURSEL, 3, 0, "to 3, which cannot be made");
            give(4, PSN_SETACTIVE, -1);
            send(s, PSM_SETCURSEL, 4, 0, "to the last, which gives -1");
            if (wiz) {
                press(s, PSBTN_BACK, "back");
                press(s, PSBTN_NEXT, "next");
            } else {
                HWND tab = (HWND)SendMessageA(s, PSM_GETTABCONTROL, 0, 0);
                RECT r;
                SendMessageA(tab, TCM_GETITEMRECT, 0, (LPARAM)&r);
                say("  > click tab 0");
                SendMessageA(tab, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
                SendMessageA(tab, WM_LBUTTONUP, 0, MAKELPARAM((r.left + r.right) / 2, (r.top + r.bottom) / 2));
                pump(s);
                state(s, "click tab 0");
                press(s, PSBTN_APPLYNOW, "apply");
            }
            send(s, PSM_REMOVEPAGE, SendMessageA(s, PSM_HWNDTOINDEX, SendMessageA(s, PSM_GETCURRENTPAGEHWND, 0, 0), 0), 0,
                "remove the current page");
            end(s);
        }
    }
    if (begin(48, "pictures")) {
        page(0, 102), page(1, 102);
        s = make(PSH_MODELESS, 2);
        shot(s, "sheet");
        end(s);
        clear();
        page(0, 102), page(1, 102);
        s = make(PSH_MODELESS | PSH_WIZARD, 2);
        shot(s, "wizard");
        end(s);
        for (int i = 0; i < 5; i++) {
            clear();
            page(0, 101), page(1, 108);
            pg[0].dwFlags = PSP_HIDEHEADER;
            pg[1].dwFlags = PSP_USEHEADERTITLE | PSP_USEHEADERSUBTITLE;
            pg[1].pszHeaderTitle = "Header title";
            pg[1].pszHeaderSubTitle = "Header subtitle that says what this page is for";
            if (i & 1) {
                ph.hbmWatermark = picture(164, 312, RGB(0, 0, 255));
                ph.hbmHeader = picture(49, 49, RGB(255, 0, 0));
            }
            static const DWORD f[5] = { 0x2000, 0x2000 | PSH_WATERMARK | PSH_USEHBMWATERMARK | PSH_HEADER | PSH_USEHBMHEADER,
                0x1000000, 0x1000000 | PSH_WATERMARK | PSH_USEHBMWATERMARK | PSH_HEADER | PSH_USEHBMHEADER,
                0x1000000 | PSH_WATERMARK | PSH_HEADER };
            s = make(PSH_MODELESS | f[i], 2);
            say("  flags %lx", f[i]);
            shot(s, "first page");
            press(s, PSBTN_NEXT, "next");
            shot(s, "inner page");
            say("  PSM_SETHEADERTITLE gave %ld", (long)SendMessageA(s, PSM_SETHEADERTITLEA, 1, (LPARAM)"Changed"));
            say("  PSM_SETHEADERSUBTITLE gave %ld",
                (long)SendMessageA(s, PSM_SETHEADERSUBTITLEA, 1, (LPARAM)"Changed too"));
            pump(s);
            if (i == 2)
                shot(s, "header changed");
            end(s);
        }
    }
}

void WINAPI start(void)
{
    char *c = GetCommandLineA();
    int q = 0;
    for (; *c && (q || *c != ' '); c++)
        q ^= *c == '"';
    int *n = &only;
    for (; *c; c++)
        if (*c >= '0' && *c <= '9')
            *n = *n * 10 + *c - '0';
        else if (*c == '-')
            n = &last;
    if (!last)
        last = n == &last ? 999 : only;
    inst = GetModuleHandleA(NULL);
    logf = CreateFileA("C:\\SHEETPRB.LOG", GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    INITCOMMONCONTROLSEX ic = { sizeof ic, 0xFF };
    InitCommonControlsEx(&ic);
    DLLVERSIONINFO v;
    v.cbSize = sizeof v;
    HRESULT(WINAPI *ver)(DLLVERSIONINFO *) = (void *)GetProcAddress(GetModuleHandleA("comctl32"), "DllGetVersion");
    if (ver && !ver(&v))
        say("SHEETPRB: COMCTL32 %lu.%lu.%lu, screen %d x %d", v.dwMajorVersion, v.dwMinorVersion, v.dwBuildNumber,
            GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    cases();
    more();
    say("SHEETPRB: done");
    ExitProcess(0);
}
