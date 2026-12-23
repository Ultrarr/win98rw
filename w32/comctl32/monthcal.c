/* COMCTL32.DLL for win98rw: the month calendar (SysMonthCal32).
 *
 * One or more months laid out in a grid that fills the window (up to 12),
 * each with a title band (month and year, the scroll buttons on the outer
 * calendars), a row of weekday letters and six rows of dates; below them
 * the "Today:" link unless MCS_NOTODAY. Every calendar shows six weeks
 * starting with the last days of the month before (a whole week of them
 * when the month starts on the first column); only the first and last
 * calendars show those trailing days.
 *
 * Geometry comes from the font in half-row units u: title 3u, weekday row
 * 2u, date rows 2u each, today link 2u. MCM_GETMINREQRECT gives the size of
 * one calendar plus the window frame.
 *
 * Dates use the proleptic Gregorian calendar; selectable dates run from
 * 14 September 1752 to 31 December 9999, the range Windows 98 accepts.
 * MCS_MULTISELECT and MCS_DAYSTATE are fixed when the control is created.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

/* ------------------------------------------------------- date helpers */

int cc_days_in_month(int m, int y)
{
    static const unsigned char len[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12)
        return 0;
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
        return 29;
    if (m == 9 && y == 1752)
        return 19;          /* the month the Gregorian calendar began (in Britain) */
    return len[m - 1];
}

/* days since 1 March of year 0 (proleptic Gregorian) */
static long dnum(int y, int m, int d)
{
    if (m < 3)
        y--, m += 12;
    return 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + d - 1;
}

static void dfrom(long n, int *y, int *m, int *d)
{
    /* whole 400 year eras first, so that nothing leaves 32 bits */
    long era = n / 146097, doe = n % 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long yy = era * 400 + yoe;
    long mi = (100 * doy + 52) / 3060;
    long mm = (mi + 2) % 12 + 1;
    yy += (mi + 2) / 12;
    *y = (int)yy;
    *m = (int)mm;
    *d = (int)(doy - (mi * 306 + 5) / 10 + 1);
}

/* 0 = Sunday, as SYSTEMTIME.wDayOfWeek */
int cc_day_of_week(int y, int m, int d)
{
    return (int)((dnum(y, m, d) + 3) % 7);    /* 1 March 0 was a Wednesday */
}

/* <0, 0, >0 comparing dates only, or dates and times */
int cc_cmp_date(const SYSTEMTIME *a, const SYSTEMTIME *b)
{
    if (a->wYear != b->wYear)
        return a->wYear < b->wYear ? -1 : 1;
    if (a->wMonth != b->wMonth)
        return a->wMonth < b->wMonth ? -1 : 1;
    if (a->wDay != b->wDay)
        return a->wDay < b->wDay ? -1 : 1;
    return 0;
}

int cc_cmp_time(const SYSTEMTIME *a, const SYSTEMTIME *b)
{
    int r = cc_cmp_date(a, b);
    if (r)
        return r;
    long x = ((a->wHour * 60L + a->wMinute) * 60 + a->wSecond) * 1000 + a->wMilliseconds;
    long y = ((b->wHour * 60L + b->wMinute) * 60 + b->wSecond) * 1000 + b->wMilliseconds;
    return x < y ? -1 : x > y;
}

BOOL cc_valid_date(const SYSTEMTIME *s)
{
    return s->wMonth >= 1 && s->wMonth <= 12 && s->wDay >= 1 &&
           s->wDay <= cc_days_in_month(s->wMonth, s->wYear);
}

BOOL cc_valid_time(const SYSTEMTIME *s)
{
    return s->wHour < 24 && s->wMinute < 60 && s->wSecond < 60;
}

int cc_atoi(const char *s)
{
    int n = 0, neg = 0;
    while (*s == ' ')
        s++;
    if (*s == '-')
        neg = 1, s++;
    while (*s >= '0' && *s <= '9')
        n = n * 10 + (*s++ - '0');
    return neg ? -n : n;
}

static void set_ymd(SYSTEMTIME *s, int y, int m, int d)
{
    s->wYear = (WORD)y;
    s->wMonth = (WORD)m;
    s->wDay = (WORD)d;
    s->wDayOfWeek = (WORD)cc_day_of_week(y, m, d);
}

static void add_days(SYSTEMTIME *s, long n)
{
    int y, m, d;
    dfrom(dnum(s->wYear, s->wMonth, s->wDay) + n, &y, &m, &d);
    set_ymd(s, y, m, d);
}

/* months counted from year 0, to step through them */
static int mindex(int y, int m) { return y * 12 + m - 1; }

/* ------------------------------------------------------------ control */

#define MC_MAXCAL 12

struct mc {
    SYSTEMTIME cur;             /* the selection (single) */
    SYSTEMTIME sel[2];          /* the selection (MCS_MULTISELECT) */
    SYSTEMTIME anchor;          /* where a drag started */
    SYSTEMTIME today;
    int today_set;
    SYSTEMTIME lim[2];
    DWORD limits;
    int first;                  /* mindex() of the first calendar */
    int firstday, firstday_set;
    int delta;
    int maxsel;
    COLORREF col[6];
    HFONT font, bold;
    int unicode;
    DWORD fixed;                /* MCS_MULTISELECT | MCS_DAYSTATE at create */
    MONTHDAYSTATE ds[MC_MAXCAL + 2];
    int nds;
    /* geometry */
    int u, cw, m, calw, calh, gapx, gapy, todayw;
    int cols, rows, x0, y0;
    /* mouse */
    int track;                  /* 0, 1 = dates, 2 = prev, 3 = next */
    int dropped;                /* made by a date and time picker */
    HWND spin;                  /* year up-down while it is shown */
};

#define MC_SEL(c) ((c)->fixed & MCS_MULTISELECT ? &(c)->sel[0] : &(c)->cur)

static int ncal(struct mc *c) { return c->cols * c->rows; }

static int fd_sunday(struct mc *c)
{
    /* MCM's first day counts from Monday = 0 */
    int f = ((c->firstday % 7) + 7) % 7;
    return (f + 1) % 7;
}

static int lead_days(struct mc *c, int y, int m)
{
    int l = (cc_day_of_week(y, m, 1) - fd_sunday(c) + 7) % 7;
    return l ? l : 7;
}

static void cal_month(struct mc *c, int i, int *y, int *m)
{
    int k = c->first + i;
    *y = k / 12;
    *m = k % 12 + 1;
}

static void first_shown(struct mc *c, int i, SYSTEMTIME *s)
{
    int y, m;
    cal_month(c, i, &y, &m);
    memset(s, 0, sizeof *s);
    set_ymd(s, y, m, 1);
    add_days(s, -lead_days(c, y, m));
}

static HFONT make_bold(HFONT f)
{
    LOGFONTA lf;
    if (!GetObjectA(f, sizeof lf, &lf))
        return NULL;
    lf.lfWeight = FW_BOLD;
    return CreateFontIndirectA(&lf);
}

static void today_text(struct mc *c, char *b, unsigned n)
{
    char d[64];
    SYSTEMTIME t = c->today;
    if (!GetDateFormatA(LOCALE_USER_DEFAULT, DATE_SHORTDATE, &t, NULL, d, sizeof d))
        snprintf_(d, sizeof d, "%u/%u/%u", t.wMonth, t.wDay, t.wYear);
    snprintf_(b, n, "Today: %s", d);
}

static void metrics(HWND h, struct mc *c)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, c->font);
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SIZE sz;
    GetTextExtentPoint32A(dc, "00", 2, &sz);
    c->u = imax((tm.tmHeight + 3) / 2, 6);
    c->cw = sz.cx + tm.tmHeight / 2 + 4;
    c->m = c->cw / 4;
    c->calw = 7 * c->cw + 2 * c->m;
    c->calh = 17 * c->u;
    c->gapx = 2 * c->m;
    c->gapy = c->u;
    SelectObject(dc, c->bold ? c->bold : c->font);
    char t[96];
    today_text(c, t, sizeof t);
    GetTextExtentPoint32A(dc, t, (int)strlen(t), &sz);
    c->todayw = sz.cx + 3 * c->u;
    SelectObject(dc, o);
    ReleaseDC(h, dc);
}

static void layout(HWND h, struct mc *c)
{
    RECT r;
    GetClientRect(h, &r);
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int th = st & MCS_NOTODAY ? 0 : 2 * c->u;
    c->cols = imax(1, (r.right + c->gapx) / (c->calw + c->gapx));
    c->rows = imax(1, (r.bottom - th + c->gapy) / (c->calh + c->gapy));
    while (c->cols * c->rows > MC_MAXCAL) {
        if (c->rows > 1)
            c->rows--;
        else
            c->cols--;
    }
    int w = c->cols * c->calw + (c->cols - 1) * c->gapx;
    int hh = c->rows * c->calh + (c->rows - 1) * c->gapy + th;
    c->x0 = imax(0, (r.right - w) / 2);
    c->y0 = imax(0, (r.bottom - hh) / 2);
}

static void cal_origin(struct mc *c, int i, int *x, int *y)
{
    *x = c->x0 + (i % c->cols) * (c->calw + c->gapx);
    *y = c->y0 + (i / c->cols) * (c->calh + c->gapy);
}

static int today_top(struct mc *c)
{
    return c->y0 + c->rows * c->calh + (c->rows - 1) * c->gapy;
}

/* the title's month and year texts, for drawing and hit testing */
static void title_parts(HWND h, struct mc *c, int i, RECT *rm, RECT *ry, char *mon, char *yr)
{
    int y, m, x, top;
    cal_month(c, i, &y, &m);
    cal_origin(c, i, &x, &top);
    if (!GetLocaleInfoA(LOCALE_USER_DEFAULT, LOCALE_SMONTHNAME1 + m - 1, mon, 32))
        snprintf_(mon, 32, "%d", m);
    snprintf_(yr, 16, "%d", y);
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, c->bold ? c->bold : c->font);
    SIZE a, b, sp;
    GetTextExtentPoint32A(dc, mon, (int)strlen(mon), &a);
    GetTextExtentPoint32A(dc, yr, (int)strlen(yr), &b);
    GetTextExtentPoint32A(dc, " ", 1, &sp);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    int tw = a.cx + sp.cx + b.cx;
    int tx = x + (c->calw - tw) / 2;
    int ty = top + (3 * c->u - a.cy) / 2;
    SetRect(rm, tx, ty, tx + a.cx, ty + a.cy);
    SetRect(ry, tx + a.cx + sp.cx, ty, tx + tw, ty + a.cy);
}

static void btn_rect(struct mc *c, int next, RECT *r)
{
    int x, y;
    cal_origin(c, next ? c->cols - 1 : 0, &x, &y);
    int bw = 2 * c->u;
    int bx = next ? x + c->calw - c->m - bw : x + c->m;
    SetRect(r, bx, y + c->u / 2, bx + bw, y + c->u / 2 + 2 * c->u);
}

static UINT hit(HWND h, struct mc *c, int px, int py, SYSTEMTIME *st)
{
    RECT cl;
    GetClientRect(h, &cl);
    memset(st, 0, sizeof *st);
    if (px < 0 || py < 0 || px >= cl.right || py >= cl.bottom)
        return MCHT_NOWHERE;
    if (!(GetWindowLongA(h, GWL_STYLE) & MCS_NOTODAY)) {
        int t = today_top(c);
        if (py >= t && py < t + 2 * c->u) {
            *st = c->today;
            return MCHT_TODAYLINK;
        }
    }
    for (int i = 0; i < ncal(c); i++) {
        int x, y, cy, cm;
        cal_origin(c, i, &x, &y);
        if (px < x || px >= x + c->calw || py < y || py >= y + c->calh)
            continue;
        cal_month(c, i, &cy, &cm);
        if (py < y + 3 * c->u) {
            RECT b;
            set_ymd(st, cy, cm, 1);
            if (i == 0) {
                btn_rect(c, 0, &b);
                if (px >= b.left && px < b.right)
                    return MCHT_TITLEBTNPREV;
            }
            if (i == c->cols - 1) {
                btn_rect(c, 1, &b);
                if (px >= b.left && px < b.right)
                    return MCHT_TITLEBTNNEXT;
            }
            RECT rm, ry;
            char mon[32], yr[16];
            title_parts(h, c, i, &rm, &ry, mon, yr);
            if (px >= rm.left && px < rm.right && py >= rm.top && py < rm.bottom)
                return MCHT_TITLEMONTH;
            if (px >= ry.left && px < ry.right && py >= ry.top && py < ry.bottom)
                return MCHT_TITLEYEAR;
            return MCHT_TITLE;
        }
        if (py < y + 5 * c->u) {
            if (px >= x + c->m && px < x + c->m + 7 * c->cw) {
                st->wDayOfWeek = (WORD)((fd_sunday(c) + (px - x - c->m) / c->cw) % 7);
                return MCHT_CALENDARDAY;
            }
            return MCHT_CALENDARBK;
        }
        if (px < x + c->m || px >= x + c->m + 7 * c->cw)
            return MCHT_CALENDARBK;
        int col = (px - x - c->m) / c->cw, row = (py - y - 5 * c->u) / (2 * c->u);
        SYSTEMTIME d;
        first_shown(c, i, &d);
        add_days(&d, row * 7 + col);
        int k = mindex(d.wYear, d.wMonth), me = c->first + i;
        if (k < me && i != 0)
            return MCHT_CALENDARBK;     /* trailing days show on the outer calendars only */
        if (k > me && i != ncal(c) - 1)
            return MCHT_CALENDARBK;
        *st = d;
        return k < me ? MCHT_CALENDARDATEPREV : k > me ? MCHT_CALENDARDATENEXT : MCHT_CALENDARDATE;
    }
    return MCHT_NOWHERE;
}

static int in_limits(struct mc *c, const SYSTEMTIME *s)
{
    if ((c->limits & GDTR_MIN) && cc_cmp_date(s, &c->lim[0]) < 0)
        return 0;
    if ((c->limits & GDTR_MAX) && cc_cmp_date(s, &c->lim[1]) > 0)
        return 0;
    return 1;
}

static int date_ok(const SYSTEMTIME *s)
{
    if (!cc_valid_date(s) || s->wYear > 9999)
        return 0;
    SYSTEMTIME lo = { 1752, 9, 0, 14, 0, 0, 0, 0 };
    return cc_cmp_date(s, &lo) >= 0;
}

static void notify_sel(HWND h, struct mc *c, UINT code)
{
    NMSELCHANGE n;
    memset(&n, 0, sizeof n);
    const SYSTEMTIME *s = MC_SEL(c);
    n.stSelStart.wYear = s[0].wYear;
    n.stSelStart.wMonth = s[0].wMonth;
    n.stSelStart.wDay = s[0].wDay;
    if (c->fixed & MCS_MULTISELECT) {
        n.stSelEnd.wYear = s[1].wYear;
        n.stSelEnd.wMonth = s[1].wMonth;
        n.stSelEnd.wDay = s[1].wDay;
    }
    cc_notify(h, code, &n.nmhdr);
}

/* MCS_DAYSTATE: ask the parent which days are bold */
static void get_daystate(HWND h, struct mc *c)
{
    c->nds = ncal(c) + 2;
    memset(c->ds, 0, sizeof c->ds);
    if (!(c->fixed & MCS_DAYSTATE))
        return;
    NMDAYSTATE n;
    memset(&n, 0, sizeof n);
    int k = c->first - 1;
    set_ymd(&n.stStart, k / 12, k % 12 + 1, 1);
    n.cDayState = c->nds;
    n.prgDayState = c->ds;
    cc_notify(h, MCN_GETDAYSTATE, &n.nmhdr);
    if (n.prgDayState && n.prgDayState != c->ds)
        memcpy(c->ds, n.prgDayState, c->nds * sizeof *c->ds);
}

static void set_first(HWND h, struct mc *c, int k)
{
    /* keep inside the limits where they are set */
    if ((c->limits & GDTR_MAX) && k + ncal(c) - 1 > mindex(c->lim[1].wYear, c->lim[1].wMonth))
        k = mindex(c->lim[1].wYear, c->lim[1].wMonth) - ncal(c) + 1;
    if ((c->limits & GDTR_MIN) && k < mindex(c->lim[0].wYear, c->lim[0].wMonth))
        k = mindex(c->lim[0].wYear, c->lim[0].wMonth);
    k = imax(k, mindex(1752, 9));
    k = imin(k, mindex(9999, 12));
    if (k == c->first)
        return;
    c->first = k;
    get_daystate(h, c);
    InvalidateRect(h, NULL, TRUE);
}

static void show_date(HWND h, struct mc *c, const SYSTEMTIME *s)
{
    int k = mindex(s->wYear, s->wMonth);
    if (k < c->first || k >= c->first + ncal(c))
        set_first(h, c, k < c->first ? k : k - ncal(c) + 1);
}

/* scroll by n months; the single selection moves along as in Windows 98 */
static void scroll(HWND h, struct mc *c, int n)
{
    int old = c->first;
    set_first(h, c, c->first + n);
    n = c->first - old;
    if (!n || (c->fixed & MCS_MULTISELECT))
        return;
    SYSTEMTIME s = c->cur;
    int k = mindex(s.wYear, s.wMonth) + n;
    int y = k / 12, m = k % 12 + 1;
    set_ymd(&s, y, m, imin(s.wDay, cc_days_in_month(m, y)));
    if (date_ok(&s) && in_limits(c, &s)) {
        c->cur = s;
        notify_sel(h, c, MCN_SELCHANGE);
    }
}

static int sel_days(const SYSTEMTIME *a, const SYSTEMTIME *b)
{
    return (int)(dnum(b->wYear, b->wMonth, b->wDay) - dnum(a->wYear, a->wMonth, a->wDay)) + 1;
}

/* select a date the user picked; multi-select extends from the anchor */
static int pick(HWND h, struct mc *c, const SYSTEMTIME *d, int extend)
{
    if (!date_ok(d) || !in_limits(c, d))
        return 0;
    if (c->fixed & MCS_MULTISELECT) {
        SYSTEMTIME a = extend ? c->anchor : *d, b = *d;
        if (cc_cmp_date(&a, &b) > 0) {
            SYSTEMTIME t = a;
            a = b, b = t;
        }
        if (sel_days(&a, &b) > c->maxsel) {
            /* clamp to the longest range from the anchor */
            if (cc_cmp_date(&c->anchor, d) <= 0) {
                a = c->anchor;
                b = a;
                add_days(&b, c->maxsel - 1);
            } else {
                b = c->anchor;
                a = b;
                add_days(&a, 1 - c->maxsel);
            }
        }
        if (!extend)
            c->anchor = *d;
        if (!cc_cmp_date(&a, &c->sel[0]) && !cc_cmp_date(&b, &c->sel[1]))
            return 0;
        c->sel[0].wYear = a.wYear, c->sel[0].wMonth = a.wMonth, c->sel[0].wDay = a.wDay;
        c->sel[0].wDayOfWeek = a.wDayOfWeek;
        c->sel[1].wYear = b.wYear, c->sel[1].wMonth = b.wMonth, c->sel[1].wDay = b.wDay;
        c->sel[1].wDayOfWeek = b.wDayOfWeek;
    } else {
        if (!cc_cmp_date(d, &c->cur))
            return 0;
        c->cur.wYear = d->wYear, c->cur.wMonth = d->wMonth, c->cur.wDay = d->wDay;
        c->cur.wDayOfWeek = d->wDayOfWeek;
    }
    InvalidateRect(h, NULL, FALSE);
    return 1;
}

/* ------------------------------------------------------------- paint */

static void draw_cal(HWND h, HDC dc, struct mc *c, int i)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int x, y, cy, cm;
    cal_origin(c, i, &x, &y);
    cal_month(c, i, &cy, &cm);
    RECT r;
    HBRUSH b;
    /* month background */
    SetRect(&r, x, y + 3 * c->u, x + c->calw, y + c->calh);
    b = CreateSolidBrush(c->col[MCSC_MONTHBK]);
    FillRect(dc, &r, b);
    DeleteObject(b);
    /* title band */
    SetRect(&r, x, y, x + c->calw, y + 3 * c->u);
    b = CreateSolidBrush(c->col[MCSC_TITLEBK]);
    FillRect(dc, &r, b);
    DeleteObject(b);
    SetBkMode(dc, TRANSPARENT);
    if (i == 0) {
        btn_rect(c, 0, &r);
        DrawFrameControl(dc, &r, DFC_SCROLL, DFCS_SCROLLLEFT | (c->track == 2 ? DFCS_PUSHED : 0));
    }
    if (i == c->cols - 1) {
        btn_rect(c, 1, &r);
        DrawFrameControl(dc, &r, DFC_SCROLL, DFCS_SCROLLRIGHT | (c->track == 3 ? DFCS_PUSHED : 0));
    }
    RECT rm, ry;
    char mon[32], yr[16];
    title_parts(h, c, i, &rm, &ry, mon, yr);
    HGDIOBJ of = SelectObject(dc, c->bold ? c->bold : c->font);
    SetTextColor(dc, c->col[MCSC_TITLETEXT]);
    TextOutA(dc, rm.left, rm.top, mon, (int)strlen(mon));
    TextOutA(dc, ry.left, ry.top, yr, (int)strlen(yr));
    SelectObject(dc, c->font);
    /* weekday letters and the line under them */
    SetTextColor(dc, c->col[MCSC_TITLEBK]);
    for (int k = 0; k < 7; k++) {
        char nm[32];
        int wd = (fd_sunday(c) + k) % 7;        /* LOCALE_SABBREVDAYNAME1 is Monday */
        if (!GetLocaleInfoA(LOCALE_USER_DEFAULT, LOCALE_SABBREVDAYNAME1 + (wd + 6) % 7, nm, sizeof nm))
            nm[0] = "SMTWTFS"[wd], nm[1] = 0;
        nm[1] = 0;
        SetRect(&r, x + c->m + k * c->cw, y + 3 * c->u, x + c->m + (k + 1) * c->cw, y + 5 * c->u - 1);
        DrawTextA(dc, nm, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    HPEN pen = CreatePen(PS_SOLID, 1, c->col[MCSC_TEXT]);
    HGDIOBJ op = SelectObject(dc, pen);
    MoveToEx(dc, x + c->m, y + 5 * c->u - 1, NULL);
    LineTo(dc, x + c->m + 7 * c->cw, y + 5 * c->u - 1);
    SelectObject(dc, op);
    DeleteObject(pen);
    /* dates */
    SYSTEMTIME d;
    first_shown(c, i, &d);
    int me = c->first + i;
    const SYSTEMTIME *sel = MC_SEL(c);
    for (int n = 0; n < 42; n++, add_days(&d, 1)) {
        int k = mindex(d.wYear, d.wMonth);
        if ((k < me && i != 0) || (k > me && i != ncal(c) - 1))
            continue;
        SetRect(&r, x + c->m + (n % 7) * c->cw, y + 5 * c->u + (n / 7) * 2 * c->u,
                x + c->m + (n % 7 + 1) * c->cw, y + 7 * c->u + (n / 7) * 2 * c->u);
        int on = k == me && ((c->fixed & MCS_MULTISELECT)
                             ? cc_cmp_date(&d, &sel[0]) >= 0 && cc_cmp_date(&d, &sel[1]) <= 0
                             : !cc_cmp_date(&d, sel));
        COLORREF tc = k != me ? c->col[MCSC_TRAILINGTEXT] : c->col[MCSC_TEXT];
        if (on) {
            RECT f = r;
            InflateRect(&f, -1, -1);
            b = CreateSolidBrush(c->col[MCSC_TITLEBK]);
            FillRect(dc, &f, b);
            DeleteObject(b);
            tc = c->col[MCSC_MONTHBK];
        }
        int boldday = 0;
        if (c->fixed & MCS_DAYSTATE) {
            int idx = k - (c->first - 1);
            if (idx >= 0 && idx < c->nds && (c->ds[idx] & (1u << (d.wDay - 1))))
                boldday = 1;
        }
        char t[4];
        snprintf_(t, sizeof t, "%d", d.wDay);
        SetTextColor(dc, tc);
        if (boldday && c->bold)
            SelectObject(dc, c->bold);
        DrawTextA(dc, t, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (boldday)
            SelectObject(dc, c->font);
        if (!(st & MCS_NOTODAYCIRCLE) && k == me && !cc_cmp_date(&d, &c->today)) {
            HPEN red = CreatePen(PS_SOLID, 1, RGB(255, 0, 0));
            op = SelectObject(dc, red);
            HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            RoundRect(dc, r.left, r.top, r.right, r.bottom, c->cw / 2, c->u);
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(red);
        }
    }
    SelectObject(dc, of);
}

static void paint(HWND h, struct mc *c, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    RECT r;
    GetClientRect(h, &r);
    HBRUSH b = CreateSolidBrush(c->col[MCSC_BACKGROUND]);
    FillRect(dc, &r, b);
    DeleteObject(b);
    HGDIOBJ of = SelectObject(dc, c->font);
    for (int i = 0; i < ncal(c); i++)
        draw_cal(h, dc, c, i);
    if (!(GetWindowLongA(h, GWL_STYLE) & MCS_NOTODAY)) {
        int t = today_top(c), x = c->x0 + c->m;
        if (!(GetWindowLongA(h, GWL_STYLE) & MCS_NOTODAYCIRCLE)) {
            HPEN red = CreatePen(PS_SOLID, 1, RGB(255, 0, 0));
            HGDIOBJ op = SelectObject(dc, red);
            HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
            RoundRect(dc, x, t + c->u / 2, x + 2 * c->u, t + 3 * c->u / 2 + 1, c->u, c->u / 2);
            SelectObject(dc, ob);
            SelectObject(dc, op);
            DeleteObject(red);
            x += 2 * c->u + c->u / 2;
        }
        char s[96];
        today_text(c, s, sizeof s);
        SelectObject(dc, c->bold ? c->bold : c->font);
        SetTextColor(dc, c->col[MCSC_TEXT]);
        SetBkMode(dc, TRANSPARENT);
        SetRect(&r, x, t, r.right, t + 2 * c->u);
        DrawTextA(dc, s, -1, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }
    SelectObject(dc, of);
    if (!given)
        EndPaint(h, &ps);
}

/* ------------------------------------------------------ title widgets */

static void close_spin(struct mc *c)
{
    if (c->spin) {
        DestroyWindow(c->spin);
        c->spin = NULL;
    }
}

static void month_menu(HWND h, struct mc *c, int i, const RECT *rm)
{
    HMENU m = CreatePopupMenu();
    int y, mo;
    cal_month(c, i, &y, &mo);
    for (int k = 1; k <= 12; k++) {
        char nm[32];
        if (!GetLocaleInfoA(LOCALE_USER_DEFAULT, LOCALE_SMONTHNAME1 + k - 1, nm, sizeof nm))
            snprintf_(nm, sizeof nm, "%d", k);
        AppendMenuA(m, MF_STRING | (k == mo ? MF_CHECKED : 0), k, nm);
    }
    POINT p = { rm->left, rm->bottom };
    ClientToScreen(h, &p);
    int k = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN, p.x, p.y, 0, h, NULL);
    DestroyMenu(m);
    if (k > 0)
        scroll(h, c, k - mo);
}

static void year_spin(HWND h, struct mc *c, const RECT *ry)
{
    close_spin(c);
    c->spin = CreateWindowA(UPDOWN_CLASSA, NULL, WS_CHILD | WS_VISIBLE | UDS_HORZ,
                            ry->right + 2, ry->top, 2 * (ry->bottom - ry->top), ry->bottom - ry->top,
                            h, (HMENU)1, cc_inst, NULL);
    if (c->spin)
        SendMessageA(c->spin, UDM_SETRANGE, 0, MAKELONG(9999, 1753));
}

/* ------------------------------------------------------------- range */

/* MCM_SETRANGE and DTM_SETRANGE: the given limits replace both; a bad
 * time of day is replaced by now (the caller's copy too), milliseconds
 * are kept; min > max swaps them. */
BOOL cc_set_range(DWORD flags, SYSTEMTIME *in, SYSTEMTIME *lim, DWORD *limits, int dtp)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    for (int k = 0; k < 2; k++) {
        if (!(flags & (k ? GDTR_MAX : GDTR_MIN)))
            continue;
        if (!cc_valid_date(&in[k]))
            return FALSE;
        if (dtp ? !cc_valid_time(&in[k]) || in[k].wMilliseconds > 999 : 0)
            return FALSE;
    }
    for (int k = 0; k < 2; k++) {
        if (!(flags & (k ? GDTR_MAX : GDTR_MIN))) {
            memset(&lim[k], 0, sizeof lim[k]);
            continue;
        }
        if (!cc_valid_time(&in[k])) {
            in[k].wHour = now.wHour;
            in[k].wMinute = now.wMinute;
            in[k].wSecond = now.wSecond;
        }
        lim[k] = in[k];
    }
    *limits = flags & (GDTR_MIN | GDTR_MAX);
    if (*limits == (GDTR_MIN | GDTR_MAX) && cc_cmp_time(&lim[0], &lim[1]) > 0) {
        SYSTEMTIME t = lim[0];
        lim[0] = lim[1];
        lim[1] = t;
    }
    return TRUE;
}

/* --------------------------------------------------------- the window */

LRESULT WINAPI monthcal_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    struct mc *c = DATA(h);
    if (!c && msg != WM_NCCREATE)
        return DefWindowProcA(h, msg, wp, lp);
    switch (msg) {
    case WM_NCCREATE: {
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
        c = mem_alloc(sizeof *c);
        if (!c)
            return FALSE;
        memset(c, 0, sizeof *c);
        SET_DATA(h, c);
        c->fixed = cs->style & (MCS_MULTISELECT | MCS_DAYSTATE);
        GetLocalTime(&c->today);
        c->cur = c->today;
        c->sel[0] = c->sel[1] = c->anchor = c->today;
        char b[8];
        c->firstday = GetLocaleInfoA(LOCALE_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK, b, sizeof b)
                      ? cc_atoi(b) : 6;
        c->maxsel = 7;
        c->col[MCSC_BACKGROUND] = GetSysColor(COLOR_WINDOW);
        c->col[MCSC_TEXT] = GetSysColor(COLOR_WINDOWTEXT);
        c->col[MCSC_TITLEBK] = GetSysColor(COLOR_ACTIVECAPTION);
        c->col[MCSC_TITLETEXT] = GetSysColor(COLOR_CAPTIONTEXT);
        c->col[MCSC_MONTHBK] = GetSysColor(COLOR_WINDOW);
        c->col[MCSC_TRAILINGTEXT] = GetSysColor(COLOR_GRAYTEXT);
        c->first = mindex(c->today.wYear, c->today.wMonth);
        c->cols = c->rows = 1;
        return DefWindowProcA(h, msg, wp, lp);
    }
    case WM_CREATE: {
        c->unicode = cc_notifyformat(h);
        HWND p = cc_parent(h);
        c->font = p ? (HFONT)SendMessageA(p, WM_GETFONT, 0, 0) : NULL;
        if (!c->font)
            c->font = cc_font();
        c->bold = make_bold(c->font);
        metrics(h, c);
        layout(h, c);
        get_daystate(h, c);
        return 0;
    }
    case WM_NCDESTROY:
        if (c->bold)
            DeleteObject(c->bold);
        mem_free(c);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, msg, wp, lp);
    case WM_STYLECHANGING:
        if ((int)wp == GWL_STYLE) {
            STYLESTRUCT *s = (STYLESTRUCT *)lp;
            s->styleNew = (s->styleNew & ~(MCS_MULTISELECT | MCS_DAYSTATE)) | c->fixed;
        }
        return 0;
    case WM_STYLECHANGED:
        layout(h, c);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_SIZE: {
        int n = ncal(c);
        layout(h, c);
        if (n != ncal(c))
            get_daystate(h, c);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    }
    case WM_SETFONT:
        c->font = wp ? (HFONT)wp : cc_font();
        if (c->bold)
            DeleteObject(c->bold);
        c->bold = make_bold(c->font);
        metrics(h, c);
        layout(h, c);
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)c->font;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: case WM_PRINTCLIENT:
        paint(h, c, (HDC)wp);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        if (msg == WM_KILLFOCUS && c->dropped && (HWND)wp != c->spin)
            PostMessageA(GetWindow(h, GW_OWNER), WM_USER + 400, 0, 0);    /* picker closes it */
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN: {
        SYSTEMTIME d;
        int x = GET_X_LPARAM_(lp), y = GET_Y_LPARAM_(lp);
        UINT ht = hit(h, c, x, y, &d);
        if (ht != MCHT_TITLEYEAR)
            close_spin(c);
        if (GetFocus() != h && !c->dropped)
            SetFocus(h);
        switch (ht) {
        case MCHT_TITLEBTNPREV: case MCHT_TITLEBTNNEXT: {
            int n = SendMessageA(h, MCM_GETMONTHDELTA, 0, 0);
            c->track = ht == MCHT_TITLEBTNPREV ? 2 : 3;
            scroll(h, c, c->track == 2 ? -n : n);
            SetCapture(h);
            SetTimer(h, 1, 350, NULL);
            InvalidateRect(h, NULL, FALSE);
            break;
        }
        case MCHT_TITLEMONTH: case MCHT_TITLEYEAR: {
            int i = mindex(d.wYear, d.wMonth) - c->first;
            RECT rm, ry;
            char mon[32], yr[16];
            title_parts(h, c, i, &rm, &ry, mon, yr);
            if (ht == MCHT_TITLEMONTH)
                month_menu(h, c, i, &rm);
            else
                year_spin(h, c, &ry);
            break;
        }
        case MCHT_TODAYLINK:
            c->anchor = c->today;
            pick(h, c, &c->today, 0);
            show_date(h, c, &c->today);
            notify_sel(h, c, MCN_SELCHANGE);
            notify_sel(h, c, MCN_SELECT);
            InvalidateRect(h, NULL, FALSE);
            break;
        case MCHT_CALENDARDATE: case MCHT_CALENDARDATEPREV: case MCHT_CALENDARDATENEXT:
            if (!date_ok(&d) || !in_limits(c, &d))
                break;
            c->track = 1;
            SetCapture(h);
            if (c->fixed & MCS_MULTISELECT) {
                pick(h, c, &d, 0);
                notify_sel(h, c, MCN_SELCHANGE);
            } else {
                c->anchor = d;  /* the selection moves when the button is let go */
            }
            break;
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (c->track == 1 && (c->fixed & MCS_MULTISELECT)) {
            SYSTEMTIME d;
            UINT ht = hit(h, c, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp), &d);
            if ((ht == MCHT_CALENDARDATE || ht == MCHT_CALENDARDATEPREV ||
                 ht == MCHT_CALENDARDATENEXT) && pick(h, c, &d, 1))
                notify_sel(h, c, MCN_SELCHANGE);
        }
        return 0;
    case WM_TIMER:
        if (wp == 1 && (c->track == 2 || c->track == 3)) {
            int n = SendMessageA(h, MCM_GETMONTHDELTA, 0, 0);
            scroll(h, c, c->track == 2 ? -n : n);
            SetTimer(h, 1, 100, NULL);
        }
        return 0;
    case WM_LBUTTONUP: {
        int t = c->track;
        c->track = 0;
        KillTimer(h, 1);
        if (GetCapture() == h)
            ReleaseCapture();
        if (t == 2 || t == 3)
            InvalidateRect(h, NULL, FALSE);
        if (t != 1)
            return 0;
        if (c->fixed & MCS_MULTISELECT) {
            notify_sel(h, c, MCN_SELECT);
        } else {
            SYSTEMTIME d;
            UINT ht = hit(h, c, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp), &d);
            if (ht != MCHT_CALENDARDATE && ht != MCHT_CALENDARDATEPREV && ht != MCHT_CALENDARDATENEXT)
                d = c->anchor;
            pick(h, c, &d, 0);
            show_date(h, c, &d);
            notify_sel(h, c, MCN_SELCHANGE);
            notify_sel(h, c, MCN_SELECT);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if ((HWND)lp != h)
            c->track = 0;
        return 0;
    case WM_KEYDOWN: {
        if (c->fixed & MCS_MULTISELECT)
            return 0;
        SYSTEMTIME d = c->cur;
        switch (wp) {
        case VK_LEFT: add_days(&d, -1); break;
        case VK_RIGHT: add_days(&d, 1); break;
        case VK_UP: add_days(&d, -7); break;
        case VK_DOWN: add_days(&d, 7); break;
        case VK_PRIOR: case VK_NEXT: {
            int k = mindex(d.wYear, d.wMonth) + (wp == VK_PRIOR ? -1 : 1);
            int y = k / 12, m = k % 12 + 1;
            set_ymd(&d, y, m, imin(d.wDay, cc_days_in_month(m, y)));
            break;
        }
        case VK_HOME: set_ymd(&d, d.wYear, d.wMonth, 1); break;
        case VK_END: set_ymd(&d, d.wYear, d.wMonth, cc_days_in_month(d.wMonth, d.wYear)); break;
        case VK_RETURN:
            notify_sel(h, c, MCN_SELECT);
            return 0;
        case VK_ESCAPE:
            if (c->dropped)
                PostMessageA(GetWindow(h, GW_OWNER), WM_USER + 400, 0, 0);
            return 0;
        default:
            return 0;
        }
        if (pick(h, c, &d, 0)) {
            show_date(h, c, &d);
            notify_sel(h, c, MCN_SELCHANGE);
        }
        return 0;
    }
    case WM_NOTIFY: {
        NMHDR *n = (NMHDR *)lp;
        if (c->spin && n->hwndFrom == c->spin && n->code == UDN_DELTAPOS) {
            scroll(h, c, 12 * ((NMUPDOWN *)lp)->iDelta);
            return 1;   /* the up-down keeps no position of its own */
        }
        return 0;
    }
    case WM_USER + 401:         /* from the date and time picker that made it */
        c->dropped = 1;
        return 0;

    case MCM_GETCURSEL: {
        SYSTEMTIME *s = (SYSTEMTIME *)lp;
        if (!s || (c->fixed & MCS_MULTISELECT))
            return FALSE;
        *s = c->cur;
        return TRUE;
    }
    case MCM_SETCURSEL: {
        if (!lp || (c->fixed & MCS_MULTISELECT))
            return FALSE;
        SYSTEMTIME s = *(const SYSTEMTIME *)lp;
        if (!date_ok(&s))
            return FALSE;
        if (!in_limits(c, &s) && cc_cmp_date(&s, &c->cur))
            return FALSE;
        s.wDayOfWeek = (WORD)cc_day_of_week(s.wYear, s.wMonth, s.wDay);
        c->cur = s;
        show_date(h, c, &s);
        InvalidateRect(h, NULL, FALSE);
        UpdateWindow(h);        /* the new day shows before the message returns */
        return TRUE;
    }
    case MCM_GETMAXSELCOUNT:
        return c->fixed & MCS_MULTISELECT ? c->maxsel : 1;
    case MCM_SETMAXSELCOUNT:
        if (!(c->fixed & MCS_MULTISELECT) || (int)wp <= 0)
            return FALSE;
        c->maxsel = (int)wp;
        return TRUE;
    case MCM_GETSELRANGE: {
        SYSTEMTIME *s = (SYSTEMTIME *)lp;
        if (!s || !(c->fixed & MCS_MULTISELECT))
            return FALSE;
        s[0] = c->sel[0];
        s[1] = c->sel[1];
        return TRUE;
    }
    case MCM_SETSELRANGE: {
        SYSTEMTIME *s = (SYSTEMTIME *)lp;
        if (!s || !(c->fixed & MCS_MULTISELECT) || !date_ok(&s[0]) || !date_ok(&s[1]))
            return FALSE;
        SYSTEMTIME a = s[0], b = s[1];
        if (cc_cmp_date(&a, &b) > 0) {
            SYSTEMTIME t = a;
            a = b, b = t;
        }
        if (sel_days(&a, &b) > c->maxsel)
            return FALSE;
        a.wDayOfWeek = (WORD)cc_day_of_week(a.wYear, a.wMonth, a.wDay);
        b.wDayOfWeek = (WORD)cc_day_of_week(b.wYear, b.wMonth, b.wDay);
        c->sel[0] = a;
        c->sel[1] = b;
        c->anchor = a;
        show_date(h, c, &a);
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    }
    case MCM_GETMONTHRANGE: {
        SYSTEMTIME *s = (SYSTEMTIME *)lp;
        int n = ncal(c);
        if (wp == GMR_DAYSTATE) {
            if (s) {
                memset(s, 0, 2 * sizeof *s);
                first_shown(c, 0, &s[0]);
                first_shown(c, n - 1, &s[1]);
                add_days(&s[1], 41);
            }
            return n + 2;
        }
        if (s) {
            int y, m;
            memset(s, 0, 2 * sizeof *s);
            cal_month(c, 0, &y, &m);
            set_ymd(&s[0], y, m, 1);
            cal_month(c, n - 1, &y, &m);
            set_ymd(&s[1], y, m, cc_days_in_month(m, y));
        }
        return n;
    }
    case MCM_SETDAYSTATE: {
        int n = (int)wp;
        if (!(c->fixed & MCS_DAYSTATE) || !lp || n != ncal(c) + 2)
            return FALSE;
        memcpy(c->ds, (const void *)lp, n * sizeof *c->ds);
        c->nds = n;
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    }
    case MCM_GETMINREQRECT: {
        RECT *r = (RECT *)lp, wr, cr;
        if (!r)
            return FALSE;
        GetWindowRect(h, &wr);
        GetClientRect(h, &cr);
        int fw = (wr.right - wr.left) - cr.right, fh = (wr.bottom - wr.top) - cr.bottom;
        int th = GetWindowLongA(h, GWL_STYLE) & MCS_NOTODAY ? 0 : 2 * c->u;
        SetRect(r, 0, 0, imax(c->calw, c->todayw) + fw, c->calh + th + fh);
        return TRUE;
    }
    case MCM_GETMAXTODAYWIDTH:
        return c->todayw;
    case MCM_SETCOLOR: {
        if (wp > MCSC_TRAILINGTEXT)
            return -1;
        COLORREF o = c->col[wp];
        c->col[wp] = (COLORREF)lp;
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case MCM_GETCOLOR:
        return wp > MCSC_TRAILINGTEXT ? -1 : (LRESULT)c->col[wp];
    case MCM_SETTODAY:
        if (lp) {
            c->today = *(const SYSTEMTIME *)lp;
            c->today_set = 1;
            metrics(h, c);
            InvalidateRect(h, NULL, FALSE);
            UpdateWindow(h);
        }
        return 0;
    case MCM_GETTODAY:
        if (!lp)
            return FALSE;
        *(SYSTEMTIME *)lp = c->today;
        return TRUE;
    case MCM_HITTEST: {
        MCHITTESTINFO *hi = (MCHITTESTINFO *)lp;
        if (!hi || hi->cbSize < MCHITTESTINFO_V1_SIZE)
            return -1;
        hi->uHit = hit(h, c, hi->pt.x, hi->pt.y, &hi->st);
        return hi->uHit;
    }
    case MCM_SETFIRSTDAYOFWEEK: {
        LRESULT o = MAKELONG(c->firstday, c->firstday_set);
        int d = (int)lp;
        if (d == -1) {
            char b[8];
            c->firstday = GetLocaleInfoA(LOCALE_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK, b, sizeof b)
                          ? cc_atoi(b) : 6;
            c->firstday_set = 0;
        } else {
            c->firstday = d > 6 ? 6 : d;
            c->firstday_set = 1;
        }
        get_daystate(h, c);
        InvalidateRect(h, NULL, FALSE);
        return o;
    }
    case MCM_GETFIRSTDAYOFWEEK:
        return MAKELONG(c->firstday, c->firstday_set);
    case MCM_GETRANGE: {
        SYSTEMTIME *s = (SYSTEMTIME *)lp;
        if (s) {
            s[0] = c->lim[0];
            s[1] = c->lim[1];
        }
        return c->limits;
    }
    case MCM_SETRANGE: {
        if (!lp)
            return FALSE;
        if (!cc_set_range((DWORD)wp, (SYSTEMTIME *)lp, c->lim, &c->limits, 0))
            return FALSE;
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    }
    case MCM_GETMONTHDELTA:
        return c->delta ? c->delta : ncal(c);
    case MCM_SETMONTHDELTA: {
        int o = c->delta;
        c->delta = (int)wp;
        return o;
    }
    case MCM_SETUNICODEFORMAT: {
        int o = c->unicode;
        c->unicode = wp != 0;
        return o;
    }
    case MCM_GETUNICODEFORMAT:
        return c->unicode;
    }
    return DefWindowProcA(h, msg, wp, lp);
}
