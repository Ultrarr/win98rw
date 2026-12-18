/* COMCTL32.DLL for win98rw: the date and time picker (SysDateTimePick32).
 *
 * The control shows its date/time through a format string: the locale's
 * short or long date or time format (DTS_* styles) or one set with
 * DTM_SETFORMAT. Format letters (d M y h H m s t, repeated for longer
 * forms), quoted literals and X callback fields (DTN_FORMATQUERY,
 * DTN_FORMAT, DTN_WMKEYDOWN) are split into fields; each number field is
 * edited with the arrow keys or by typing digits. DTS_SHOWNONE adds a
 * check box (unchecked = GDT_NONE). The drop-down button opens a month
 * calendar as a pop-up owned by the control (DTM_GETMONTHCAL while it is
 * open); DTS_UPDOWN shows an up-down control instead.
 *
 * Values outside the DTM_SETRANGE limits (or before 1601) are refused
 * without an error, as Windows does.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

/* MinGW hides this message when targeting older Windows versions. */
#ifndef DTM_GETIDEALSIZE
#define DTM_GETIDEALSIZE (DTM_FIRST + 15)
#endif

#define DT_MAXF 48
#define DT_CLOSE (WM_USER + 400)        /* from the drop-down calendar */
#define DT_DROPPED (WM_USER + 401)      /* to it: you belong to a picker */

struct fld {
    char kind;          /* d M y h H m s t X, or 0 for literal text */
    char n;             /* how many letters */
    short off, len;     /* literal / X: where its text is in fmt */
    int x0, x1;         /* laid out */
};

struct dt {
    SYSTEMTIME st;
    int valid;                  /* DTS_SHOWNONE check box */
    char fmt[128];
    int custom;
    struct fld f[DT_MAXF];
    int nf;
    int focus;                  /* field index or -1 */
    int typed, ndigits;
    SYSTEMTIME lim[2];
    DWORD limits;
    HFONT font, mcfont;
    COLORREF mccol[6];
    int mccol_set[6];
    HWND mc, ud;
    int unicode, pushed;
    DWORD fixed;                /* DTS_SHOWNONE at create */
};

static void default_format(HWND h, struct dt *d)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    LCTYPE t = (st & DTS_TIMEFORMAT) == DTS_TIMEFORMAT ? LOCALE_STIMEFORMAT
             : (st & DTS_LONGDATEFORMAT) ? LOCALE_SLONGDATE : LOCALE_SSHORTDATE;
    if (!GetLocaleInfoA(LOCALE_USER_DEFAULT, t, d->fmt, sizeof d->fmt))
        strncpy_(d->fmt, t == LOCALE_STIMEFORMAT ? "h:mm:ss tt" : "M/d/yyyy", sizeof d->fmt);
    d->custom = 0;
}

static int is_fmt_letter(char ch)
{
    return ch == 'd' || ch == 'M' || ch == 'y' || ch == 'h' || ch == 'H' ||
           ch == 'm' || ch == 's' || ch == 't' || ch == 'X';
}

static void parse(struct dt *d)
{
    const char *s = d->fmt;
    d->nf = 0;
    for (int i = 0; s[i] && d->nf < DT_MAXF;) {
        struct fld *f = &d->f[d->nf++];
        memset(f, 0, sizeof *f);
        if (is_fmt_letter(s[i])) {
            int j = i;
            while (s[j] == s[i])
                j++;
            f->kind = s[i];
            f->n = (char)imin(j - i, 5);
            f->off = (short)i;
            f->len = (short)(j - i);
            i = j;
        } else {
            /* literal text up to the next format letter; '' is a quote */
            f->off = (short)i;
            int j = i;
            if (s[j] == '\'') {
                j++;
                while (s[j] && !(s[j] == '\'' && s[j + 1] != '\''))
                    j += s[j] == '\'' ? 2 : 1;
                if (s[j])
                    j++;
            } else {
                while (s[j] && !is_fmt_letter(s[j]) && s[j] != '\'')
                    j++;
            }
            f->len = (short)(j - i);
            i = j;
        }
    }
}

static void literal(const char *s, int len, char *out, unsigned n)
{
    unsigned k = 0;
    for (int i = 0; i < len && k + 1 < n; i++) {
        if (s[i] == '\'') {
            if (i + 1 < len && s[i + 1] == '\'')
                out[k++] = '\'', i++;
            continue;
        }
        out[k++] = s[i];
    }
    out[k] = 0;
}

static void field_text(HWND h, struct dt *d, const struct fld *f, char *b, unsigned n)
{
    const SYSTEMTIME *t = &d->st;
    char nm[64];
    int hr12 = t->wHour % 12 ? t->wHour % 12 : 12;
    b[0] = 0;
    switch (f->kind) {
    case 0:
        literal(d->fmt + f->off, f->len, b, n);
        return;
    case 'd':
        if (f->n <= 2)
            snprintf_(b, n, f->n == 1 ? "%d" : "%02d", t->wDay);
        else if (GetLocaleInfoA(LOCALE_USER_DEFAULT, (f->n == 3 ? LOCALE_SABBREVDAYNAME1 : LOCALE_SDAYNAME1)
                                + (t->wDayOfWeek + 6) % 7, nm, sizeof nm))
            strncpy_(b, nm, n);
        return;
    case 'M':
        if (f->n <= 2)
            snprintf_(b, n, f->n == 1 ? "%d" : "%02d", t->wMonth);
        else if (GetLocaleInfoA(LOCALE_USER_DEFAULT, (f->n == 3 ? LOCALE_SABBREVMONTHNAME1 : LOCALE_SMONTHNAME1)
                                + t->wMonth - 1, nm, sizeof nm))
            strncpy_(b, nm, n);
        return;
    case 'y':
        if (f->n == 1)
            snprintf_(b, n, "%d", t->wYear % 10);
        else if (f->n == 2)
            snprintf_(b, n, "%02d", t->wYear % 100);
        else
            snprintf_(b, n, "%d", t->wYear);
        return;
    case 'h': snprintf_(b, n, f->n == 1 ? "%d" : "%02d", hr12); return;
    case 'H': snprintf_(b, n, f->n == 1 ? "%d" : "%02d", t->wHour); return;
    case 'm': snprintf_(b, n, f->n == 1 ? "%d" : "%02d", t->wMinute); return;
    case 's': snprintf_(b, n, f->n == 1 ? "%d" : "%02d", t->wSecond); return;
    case 't':
        if (!GetLocaleInfoA(LOCALE_USER_DEFAULT, t->wHour < 12 ? LOCALE_S1159 : LOCALE_S2359, nm, sizeof nm))
            strncpy_(nm, t->wHour < 12 ? "AM" : "PM", sizeof nm);
        if (f->n == 1)
            nm[1] = 0;
        strncpy_(b, nm, n);
        return;
    case 'X': {
        char x[32];
        NMDATETIMEFORMATA nf;
        memset(&nf, 0, sizeof nf);
        literal(d->fmt + f->off, f->len, x, sizeof x);
        nf.pszFormat = x;
        nf.st = *t;
        nf.pszDisplay = nf.szDisplay;
        cc_notify(h, DTN_FORMATA, &nf.nmhdr);
        strncpy_(b, nf.pszDisplay ? nf.pszDisplay : "", n);
        return;
    }
    }
}

static int text_of(HWND h, struct dt *d, char *b, unsigned n)
{
    unsigned k = 0;
    b[0] = 0;
    for (int i = 0; i < d->nf && k + 1 < n; i++) {
        field_text(h, d, &d->f[i], b + k, n - k);
        k += strlen(b + k);
    }
    return (int)k;
}

static int editable(const struct fld *f) { return f->kind != 0; }

/* -------------------------------------------------------------- layout */

static int btn_w(HWND h)
{
    return GetSystemMetrics(SM_CXVSCROLL);
}

static void check_rect(HWND h, RECT *r)
{
    RECT c;
    GetClientRect(h, &c);
    int s = imin(c.bottom - 4, 13);
    SetRect(r, 2, (c.bottom - s) / 2, 2 + s, (c.bottom - s) / 2 + s);
}

static int text_left(HWND h, struct dt *d)
{
    if (!(d->fixed & DTS_SHOWNONE))
        return 2;
    RECT r;
    check_rect(h, &r);
    return r.right + 4;
}

static void btn_rect(HWND h, RECT *r)
{
    GetClientRect(h, r);
    r->left = r->right - btn_w(h);
}

static void layout_fields(HWND h, struct dt *d, HDC dc)
{
    int x = text_left(h, d);
    for (int i = 0; i < d->nf; i++) {
        char b[96];
        SIZE sz;
        field_text(h, d, &d->f[i], b, sizeof b);
        GetTextExtentPoint32A(dc, b, (int)strlen(b), &sz);
        d->f[i].x0 = x;
        x += sz.cx;
        d->f[i].x1 = x;
    }
}

static void place_updown(HWND h, struct dt *d)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    RECT r;
    GetClientRect(h, &r);
    if (st & DTS_UPDOWN) {
        if (!d->ud)
            d->ud = CreateWindowA(UPDOWN_CLASSA, NULL, WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
                                  h, (HMENU)1, cc_inst, NULL);
        if (d->ud)
            MoveWindow(d->ud, r.right - btn_w(h), 0, btn_w(h), r.bottom, TRUE);
    } else if (d->ud) {
        DestroyWindow(d->ud);
        d->ud = NULL;
    }
}

/* ------------------------------------------------------------- values */

static int in_range(struct dt *d, const SYSTEMTIME *s)
{
    if (s->wYear < 1601 || s->wYear > 30827)
        return 0;
    if ((d->limits & GDTR_MIN) && cc_cmp_time(s, &d->lim[0]) < 0)
        return 0;
    if ((d->limits & GDTR_MAX) && cc_cmp_time(s, &d->lim[1]) > 0)
        return 0;
    return 1;
}

static void notify_change(HWND h, struct dt *d)
{
    NMDATETIMECHANGE n;
    memset(&n, 0, sizeof n);
    n.dwFlags = d->valid ? GDT_VALID : GDT_NONE;
    if (d->valid)
        n.st = d->st;
    cc_notify(h, DTN_DATETIMECHANGE, &n.nmhdr);
}

/* a value the user made: keep inside the limits, then tell the parent */
static void user_set(HWND h, struct dt *d, SYSTEMTIME s)
{
    s.wDayOfWeek = (WORD)cc_day_of_week(s.wYear, s.wMonth, s.wDay);
    if ((d->limits & GDTR_MIN) && cc_cmp_time(&s, &d->lim[0]) < 0)
        s = d->lim[0];
    if ((d->limits & GDTR_MAX) && cc_cmp_time(&s, &d->lim[1]) > 0)
        s = d->lim[1];
    if (!cc_cmp_time(&s, &d->st) && d->valid)
        return;
    d->st = s;
    d->valid = 1;
    InvalidateRect(h, NULL, FALSE);
    notify_change(h, d);
}

static int wrap(int v, int lo, int hi)
{
    int n = hi - lo + 1;
    return ((v - lo) % n + n) % n + lo;
}

static void step(HWND h, struct dt *d, int i, int delta)
{
    if (i < 0 || i >= d->nf)
        return;
    struct fld *f = &d->f[i];
    SYSTEMTIME s = d->st;
    switch (f->kind) {
    case 'd': s.wDay = (WORD)wrap(s.wDay + delta, 1, cc_days_in_month(s.wMonth, s.wYear)); break;
    case 'M':
        s.wMonth = (WORD)wrap(s.wMonth + delta, 1, 12);
        s.wDay = (WORD)imin(s.wDay, cc_days_in_month(s.wMonth, s.wYear));
        break;
    case 'y':
        s.wYear = (WORD)imax(1601, imin(9999, s.wYear + delta));
        s.wDay = (WORD)imin(s.wDay, cc_days_in_month(s.wMonth, s.wYear));
        break;
    case 'h': case 'H': s.wHour = (WORD)wrap(s.wHour + delta, 0, 23); break;
    case 'm': s.wMinute = (WORD)wrap(s.wMinute + delta, 0, 59); break;
    case 's': s.wSecond = (WORD)wrap(s.wSecond + delta, 0, 59); break;
    case 't': s.wHour = (WORD)((s.wHour + 12) % 24); break;
    case 'X': {
        char x[32];
        NMDATETIMEWMKEYDOWNA k;
        memset(&k, 0, sizeof k);
        literal(d->fmt + f->off, f->len, x, sizeof x);
        k.nVirtKey = delta > 0 ? VK_UP : VK_DOWN;
        k.pszFormat = x;
        k.st = s;
        cc_notify(h, DTN_WMKEYDOWNA, &k.nmhdr);
        s = k.st;
        break;
    }
    default:
        return;
    }
    user_set(h, d, s);
}

/* a typed digit: the field takes the number made so far when it fits */
static void type_digit(HWND h, struct dt *d, int digit)
{
    if (d->focus < 0)
        return;
    struct fld *f = &d->f[d->focus];
    int hi;
    switch (f->kind) {
    case 'd': hi = cc_days_in_month(d->st.wMonth, d->st.wYear); break;
    case 'M': hi = 12; break;
    case 'y': hi = 9999; break;
    case 'h': hi = 12; break;
    case 'H': hi = 23; break;
    case 'm': case 's': hi = 59; break;
    default: return;
    }
    int v = d->typed * 10 + digit;
    if (v > hi || d->ndigits >= (f->kind == 'y' ? 4 : 2))
        v = digit, d->ndigits = 0;
    d->typed = v;
    d->ndigits++;
    SYSTEMTIME s = d->st;
    switch (f->kind) {
    case 'd': if (v >= 1) s.wDay = (WORD)v; break;
    case 'M':
        if (v >= 1)
            s.wMonth = (WORD)v, s.wDay = (WORD)imin(s.wDay, cc_days_in_month(v, s.wYear));
        break;
    case 'y':
        if (d->ndigits < 4)
            return;     /* the year is taken when complete or when leaving it */
        s.wYear = (WORD)imax(1601, v);
        s.wDay = (WORD)imin(s.wDay, cc_days_in_month(s.wMonth, s.wYear));
        break;
    case 'h': if (v >= 1) s.wHour = (WORD)(v % 12 + (s.wHour >= 12 ? 12 : 0)); break;
    case 'H': s.wHour = (WORD)v; break;
    case 'm': s.wMinute = (WORD)v; break;
    case 's': s.wSecond = (WORD)v; break;
    }
    user_set(h, d, s);
}

static void leave_field(HWND h, struct dt *d)
{
    if (d->focus >= 0 && d->f[d->focus].kind == 'y' && d->ndigits && d->ndigits < 4) {
        SYSTEMTIME s = d->st;
        int v = d->typed;
        s.wYear = (WORD)(d->ndigits <= 2 ? (v < 30 ? 2000 + v : 1900 + v) : imax(1601, v));
        s.wDay = (WORD)imin(s.wDay, cc_days_in_month(s.wMonth, s.wYear));
        user_set(h, d, s);
    }
    d->typed = d->ndigits = 0;
}

static void move_focus(HWND h, struct dt *d, int dir)
{
    leave_field(h, d);
    int i = d->focus;
    for (int k = 0; k < d->nf; k++) {
        i = i < 0 ? (dir > 0 ? 0 : d->nf - 1) : i + dir;
        if (i < 0 || i >= d->nf)
            return;
        if (editable(&d->f[i])) {
            d->focus = i;
            InvalidateRect(h, NULL, FALSE);
            return;
        }
    }
}

static void first_focus(struct dt *d)
{
    if (d->focus >= 0 && d->focus < d->nf && editable(&d->f[d->focus]))
        return;
    d->focus = -1;
    for (int i = 0; i < d->nf; i++)
        if (editable(&d->f[i])) {
            d->focus = i;
            return;
        }
}

/* ------------------------------------------------------------ drop-down */

static void close_up(HWND h, struct dt *d)
{
    if (!d->mc)
        return;
    HWND mc = d->mc;
    d->mc = NULL;
    DestroyWindow(mc);
    cc_notify(h, DTN_CLOSEUP, NULL);
    if (IsWindow(h))
        SetFocus(h);
    InvalidateRect(h, NULL, FALSE);
}

static void drop_down(HWND h, struct dt *d)
{
    if (d->mc || (GetWindowLongA(h, GWL_STYLE) & DTS_UPDOWN))
        return;
    leave_field(h, d);
    d->mc = CreateWindowExA(WS_EX_TOOLWINDOW, MONTHCAL_CLASSA, NULL, WS_POPUP | WS_BORDER,
                            0, 0, 10, 10, h, NULL, cc_inst, NULL);
    if (!d->mc)
        return;
    SendMessageA(d->mc, DT_DROPPED, 0, 0);
    if (d->mcfont)
        SendMessageA(d->mc, WM_SETFONT, (WPARAM)d->mcfont, 0);
    for (int i = 0; i < 6; i++)
        if (d->mccol_set[i])
            SendMessageA(d->mc, MCM_SETCOLOR, i, d->mccol[i]);
    if (d->limits) {
        SYSTEMTIME l[2] = { d->lim[0], d->lim[1] };
        SendMessageA(d->mc, MCM_SETRANGE, d->limits, (LPARAM)l);
    }
    if (d->valid)
        SendMessageA(d->mc, MCM_SETCURSEL, 0, (LPARAM)&d->st);
    RECT r, w;
    SendMessageA(d->mc, MCM_GETMINREQRECT, 0, (LPARAM)&r);
    GetWindowRect(h, &w);
    int x = GetWindowLongA(h, GWL_STYLE) & DTS_RIGHTALIGN ? w.right - r.right : w.left;
    int y = w.bottom;
    if (y + r.bottom > GetSystemMetrics(SM_CYSCREEN))
        y = w.top - r.bottom;
    SetWindowPos(d->mc, HWND_TOP, imax(0, x), imax(0, y), r.right, r.bottom, SWP_NOACTIVATE);
    cc_notify(h, DTN_DROPDOWN, NULL);
    if (!d->mc)
        return;
    ShowWindow(d->mc, SW_SHOW);
    SetFocus(d->mc);
}

/* ---------------------------------------------------------------- paint */

static void paint(HWND h, struct dt *d, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int en = IsWindowEnabled(h);
    RECT c;
    GetClientRect(h, &c);
    FillRect(dc, &c, GetSysColorBrush(en ? COLOR_WINDOW : COLOR_3DFACE));
    HGDIOBJ of = SelectObject(dc, d->font);
    layout_fields(h, d, dc);
    if (d->fixed & DTS_SHOWNONE) {
        RECT r;
        check_rect(h, &r);
        DrawFrameControl(dc, &r, DFC_BUTTON, DFCS_BUTTONCHECK | DFCS_FLAT |
                         (d->valid ? DFCS_CHECKED : 0) | (en ? 0 : DFCS_INACTIVE));
    }
    SetBkMode(dc, TRANSPARENT);
    int focus = GetFocus() == h && !d->mc;
    for (int i = 0; i < d->nf; i++) {
        char b[96];
        field_text(h, d, &d->f[i], b, sizeof b);
        RECT r = { d->f[i].x0, 0, d->f[i].x1, c.bottom };
        COLORREF tc = GetSysColor(en && d->valid ? COLOR_WINDOWTEXT : COLOR_GRAYTEXT);
        if (focus && i == d->focus && d->valid) {
            RECT hr = r;
            InflateRect(&hr, 0, -2);
            FillRect(dc, &hr, GetSysColorBrush(COLOR_HIGHLIGHT));
            tc = GetSysColor(COLOR_HIGHLIGHTTEXT);
        }
        SetTextColor(dc, tc);
        DrawTextA(dc, b, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    if (!(st & DTS_UPDOWN)) {
        RECT r;
        btn_rect(h, &r);
        DrawFrameControl(dc, &r, DFC_SCROLL, DFCS_SCROLLCOMBOBOX |
                         (d->pushed ? DFCS_PUSHED | DFCS_FLAT : 0) | (en ? 0 : DFCS_INACTIVE));
    }
    SelectObject(dc, of);
    if (!given)
        EndPaint(h, &ps);
}

/* ----------------------------------------------------------- the window */

static void set_format(HWND h, struct dt *d, const char *f)
{
    if (f) {
        strncpy_(d->fmt, f, sizeof d->fmt);
        d->custom = 1;
    } else {
        default_format(h, d);
    }
    parse(d);
    d->focus = -1;
    d->typed = d->ndigits = 0;
    InvalidateRect(h, NULL, TRUE);
}

LRESULT WINAPI datetime_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    struct dt *d = DATA(h);
    if (!d && msg != WM_NCCREATE)
        return DefWindowProcA(h, msg, wp, lp);
    switch (msg) {
    case WM_NCCREATE: {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
        d = mem_alloc(sizeof *d);
        if (!d)
            return FALSE;
        memset(d, 0, sizeof *d);
        SET_DATA(h, d);
        d->fixed = cs->style & DTS_SHOWNONE;
        GetLocalTime(&d->st);
        d->valid = 1;
        d->focus = -1;
        d->font = cc_font();
        /* the window text is not kept: the control shows its date */
        CREATESTRUCTA c2 = *cs;
        c2.lpszName = NULL;
        return DefWindowProcA(h, msg, wp, (LPARAM)&c2);
    }
    case WM_CREATE:
        d->unicode = cc_notifyformat(h);
        default_format(h, d);
        parse(d);
        place_updown(h, d);
        return 0;
    case WM_NCDESTROY:
        if (d->mc)
            DestroyWindow(d->mc);
        mem_free(d);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, msg, wp, lp);
    case WM_STYLECHANGING:
        if ((int)wp == GWL_STYLE) {
            STYLESTRUCT *s = (STYLESTRUCT *)lp;
            s->styleNew = (s->styleNew & ~DTS_SHOWNONE) | d->fixed;
        }
        return 0;
    case WM_STYLECHANGED:
        if ((int)wp == GWL_STYLE) {
            if (!d->custom)
                set_format(h, d, NULL);
            place_updown(h, d);
            InvalidateRect(h, NULL, TRUE);
        }
        return 0;
    case WM_SIZE:
        place_updown(h, d);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_SETFONT:
        d->font = wp ? (HFONT)wp : cc_font();
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)d->font;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: case WM_PRINTCLIENT:
        paint(h, d, (HDC)wp);
        return 0;
    case WM_ENABLE:
        if (d->ud)
            EnableWindow(d->ud, (BOOL)wp);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_SETFOCUS:
        first_focus(d);
        InvalidateRect(h, NULL, FALSE);
        cc_notify(h, NM_SETFOCUS, NULL);
        return 0;
    case WM_KILLFOCUS:
        leave_field(h, d);
        InvalidateRect(h, NULL, FALSE);
        cc_notify(h, NM_KILLFOCUS, NULL);
        return 0;
    case WM_GETTEXT: {
        char b[256];
        int n = text_of(h, d, b, sizeof b);
        if (!wp || !lp)
            return 0;
        n = imin(n, (int)wp - 1);
        memcpy((char *)lp, b, n);
        ((char *)lp)[n] = 0;
        return n;
    }
    case WM_GETTEXTLENGTH: {
        char b[256];
        return text_of(h, d, b, sizeof b);
    }
    case WM_SETTEXT:
        return 0;       /* the text comes from the date (comctl32 4.72 answers 0) */
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM_(lp), y = GET_Y_LPARAM_(lp);
        DWORD st = GetWindowLongA(h, GWL_STYLE);
        SetFocus(h);
        if (d->fixed & DTS_SHOWNONE) {
            RECT r;
            check_rect(h, &r);
            if (x < r.right + 2) {
                d->valid = !d->valid;
                InvalidateRect(h, NULL, FALSE);
                notify_change(h, d);
                return 0;
            }
        }
        if (!(st & DTS_UPDOWN)) {
            RECT r;
            btn_rect(h, &r);
            if (x >= r.left) {
                if (d->mc) {
                    close_up(h, d);
                } else {
                    d->pushed = 1;
                    InvalidateRect(h, NULL, FALSE);
                    UpdateWindow(h);
                    drop_down(h, d);
                    d->pushed = 0;
                    InvalidateRect(h, NULL, FALSE);
                }
                return 0;
            }
        }
        (void)y;
        for (int i = 0; i < d->nf; i++)
            if (editable(&d->f[i]) && x >= d->f[i].x0 && x < d->f[i].x1 && i != d->focus) {
                leave_field(h, d);
                d->focus = i;
                InvalidateRect(h, NULL, FALSE);
                break;
            }
        return 0;
    }
    case WM_KEYDOWN:
        switch (wp) {
        case VK_LEFT: move_focus(h, d, -1); return 0;
        case VK_RIGHT: move_focus(h, d, 1); return 0;
        case VK_HOME: leave_field(h, d); d->focus = -1; move_focus(h, d, 1); return 0;
        case VK_END: leave_field(h, d); d->focus = -1; move_focus(h, d, -1); return 0;
        case VK_UP: case VK_DOWN: case VK_ADD: case VK_SUBTRACT:
            leave_field(h, d);
            step(h, d, d->focus, wp == VK_UP || wp == VK_ADD ? 1 : -1);
            return 0;
        case VK_F4:
            drop_down(h, d);
            return 0;
        case VK_SPACE:
            if (d->fixed & DTS_SHOWNONE) {
                d->valid = !d->valid;
                InvalidateRect(h, NULL, FALSE);
                notify_change(h, d);
            }
            return 0;
        }
        if (d->focus >= 0 && d->f[d->focus].kind == 'X') {
            char x[32];
            NMDATETIMEWMKEYDOWNA k;
            memset(&k, 0, sizeof k);
            literal(d->fmt + d->f[d->focus].off, d->f[d->focus].len, x, sizeof x);
            k.nVirtKey = (int)wp;
            k.pszFormat = x;
            k.st = d->st;
            cc_notify(h, DTN_WMKEYDOWNA, &k.nmhdr);
            user_set(h, d, k.st);
        }
        return 0;
    case WM_SYSKEYDOWN:
        if (wp == VK_DOWN) {
            drop_down(h, d);
            return 0;
        }
        break;
    case WM_CHAR:
        if (wp >= '0' && wp <= '9' && d->valid)
            type_digit(h, d, (int)(wp - '0'));
        return 0;
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)lp;
        if (d->mc && n->hwndFrom == d->mc && n->code == MCN_SELECT) {
            NMSELCHANGE *sc = (NMSELCHANGE *)lp;
            SYSTEMTIME s = d->st;
            s.wYear = sc->stSelStart.wYear;
            s.wMonth = sc->stSelStart.wMonth;
            s.wDay = sc->stSelStart.wDay;
            close_up(h, d);
            user_set(h, d, s);
            return 0;
        }
        if (d->ud && n->hwndFrom == d->ud && n->code == UDN_DELTAPOS) {
            first_focus(d);
            leave_field(h, d);
            step(h, d, d->focus, ((NMUPDOWN *)lp)->iDelta > 0 ? 1 : -1);
            return 1;   /* the up-down keeps no position */
        }
        return 0;
    }
    case DT_CLOSE:
        close_up(h, d);
        return 0;

    case DTM_GETSYSTEMTIME:
        if (!lp)
            return GDT_ERROR;
        if ((d->fixed & DTS_SHOWNONE) && !d->valid)
            return GDT_NONE;
        *(SYSTEMTIME *)lp = d->st;
        return GDT_VALID;
    case DTM_SETSYSTEMTIME: {
        if (wp == GDT_NONE) {
            if (!(d->fixed & DTS_SHOWNONE))
                return FALSE;
            d->valid = 0;
            InvalidateRect(h, NULL, FALSE);
            return TRUE;
        }
        if (wp != GDT_VALID || !lp)
            return FALSE;
        SYSTEMTIME s = *(const SYSTEMTIME *)lp;
        if (!cc_valid_date(&s) || !cc_valid_time(&s) || s.wMilliseconds > 999)
            return FALSE;
        if (!in_range(d, &s))
            return TRUE;        /* refused, without an error */
        s.wDayOfWeek = (WORD)cc_day_of_week(s.wYear, s.wMonth, s.wDay);
        d->st = s;
        d->valid = 1;
        if (d->mc)
            SendMessageA(d->mc, MCM_SETCURSEL, 0, (LPARAM)&s);
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    }
    case DTM_GETRANGE: {
        SYSTEMTIME *s = (SYSTEMTIME *)lp;
        if (s) {
            s[0] = d->lim[0];
            s[1] = d->lim[1];
        }
        return d->limits;
    }
    case DTM_SETRANGE: {
        if (!lp || !cc_set_range((DWORD)wp, (SYSTEMTIME *)lp, d->lim, &d->limits, 1))
            return FALSE;
        /* the value moves inside the new limits */
        if ((d->limits & GDTR_MIN) && cc_cmp_time(&d->st, &d->lim[0]) < 0)
            d->st = d->lim[0];
        if ((d->limits & GDTR_MAX) && cc_cmp_time(&d->st, &d->lim[1]) > 0)
            d->st = d->lim[1];
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    }
    case DTM_SETFORMATA:
        set_format(h, d, (const char *)lp);
        return TRUE;
    case DTM_SETFORMATW: {
        char b[128];
        if (!lp) {
            set_format(h, d, NULL);
            return TRUE;
        }
        if (!WideCharToMultiByte(CP_ACP, 0, (LPCWSTR)lp, -1, b, sizeof b, NULL, NULL))
            b[0] = 0;
        set_format(h, d, b);
        return TRUE;
    }
    case DTM_SETMCCOLOR: {
        if (wp > MCSC_TRAILINGTEXT)
            return -1;
        COLORREF o = d->mccol_set[wp] ? d->mccol[wp] : 0;
        if (!d->mccol_set[wp]) {
            /* the calendar's own default until one is set */
            static const int sys[6] = { COLOR_WINDOW, COLOR_WINDOWTEXT, COLOR_ACTIVECAPTION,
                                        COLOR_CAPTIONTEXT, COLOR_WINDOW, COLOR_GRAYTEXT };
            o = GetSysColor(sys[wp]);
        }
        d->mccol[wp] = (COLORREF)lp;
        d->mccol_set[wp] = 1;
        if (d->mc)
            SendMessageA(d->mc, MCM_SETCOLOR, wp, lp);
        return o;
    }
    case DTM_GETMCCOLOR: {
        if (wp > MCSC_TRAILINGTEXT)
            return -1;
        static const int sys[6] = { COLOR_WINDOW, COLOR_WINDOWTEXT, COLOR_ACTIVECAPTION,
                                    COLOR_CAPTIONTEXT, COLOR_WINDOW, COLOR_GRAYTEXT };
        return d->mccol_set[wp] ? d->mccol[wp] : GetSysColor(sys[wp]);
    }
    case DTM_SETMCFONT:
        d->mcfont = (HFONT)wp;
        if (d->mc)
            SendMessageA(d->mc, WM_SETFONT, wp, lp);
        return 0;
    case DTM_GETMCFONT:
        return (LRESULT)d->mcfont;
    case DTM_GETMONTHCAL:
        return (LRESULT)d->mc;
    case DTM_GETIDEALSIZE: {
        SIZE *sz = (SIZE *)lp;
        if (!sz)
            return FALSE;
        char b[256];
        int n = text_of(h, d, b, sizeof b);
        HDC dc = GetDC(h);
        HGDIOBJ o = SelectObject(dc, d->font);
        SIZE t;
        TEXTMETRICA tm;
        GetTextExtentPoint32A(dc, b, n, &t);
        GetTextMetricsA(dc, &tm);
        SelectObject(dc, o);
        ReleaseDC(h, dc);
        sz->cx = text_left(h, d) + t.cx + btn_w(h) + 6;
        sz->cy = tm.tmHeight + 6;
        return TRUE;
    }
    }
    return DefWindowProcA(h, msg, wp, lp);
}
