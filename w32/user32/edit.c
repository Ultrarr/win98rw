/* USER32.DLL for win98rw: the EDIT control, single-line and multi-line.
 * The rules are those measured on Windows 98 SE (docs/testing/win32.md,
 * "Messages of an EDIT control").
 * Lines end at "\r\n", which is kept in the text, and at "\r\r\n", which
 * EM_FMTLINES puts where a line is broken. A multi-line control without
 * ES_AUTOHSCROLL and WS_HSCROLL breaks long lines after a blank, or inside
 * a word wider than the control; with either style they scroll sideways.
 * Positions across a line are in pixels, from the font's character widths
 * (proportional faces too).
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

struct lines { int *p, n, cap; };

/* What EM_UNDO takes back: the text from lo to hi was put in, and the
 * n characters in del were taken out at at. Without any, at is where a
 * single-line control has its caret afterwards. */
struct undo { int lo, hi, at, n; char *del; };

struct edit {
    char *buf;
    int len, cap, limit;
    int caret, anchor;              /* selection: between anchor and caret */
    int tail;                       /* a caret where a line is broken stands at the end of the first part */
    int top, left;                  /* first visible line, pixels scrolled sideways */
    RECT fmt;                       /* where the text goes (EM_GETRECT), without the margins */
    int ml, mr;                     /* margins */
    int side;                       /* ES_CENTER, ES_RIGHT or 0 */
    int border;                     /* we draw the WS_BORDER frame inside the client area */
    HFONT font;
    int cw, lh;                     /* average character width, line height */
    u8 wid[256];                    /* the width of each character */
    int *tabs, ntabs;               /* tab stops in pixels; one: the distance between them */
    int modified, focus;
    int given;                      /* the program knows the buffer (EM_GETHANDLE) */
    char pass;
    int one;                        /* one line, where a line end is characters like others */
    int wrap, width;                /* breaks long lines; the text's width in pixels */
    int widest;                     /* the widest line in pixels, -1: to be found */
    struct lines ls;                /* where the lines start; n 0: to be found again */
    struct lines fresh;             /* lines_changed: the lines found again */
    struct undo un;
    int late;                       /* the caret moves after the next WM_PAINT */
    int still;                      /* the text changes: 1, the caret waits; 2, and has to move */
    EDITWORDBREAKPROCA word_proc;   /* the program's own words (EM_SETWORDBREAKPROC), or NULL */
    int words, wa, wb;              /* the mouse selects by words after a double click on wa..wb */
    int in_dlg;                     /* a dialog asked with a message (WM_GETDLGCODE): its keys are for us */
};

static struct edit *E(struct wnd *w) { return (struct edit *)w->ctl; }
static int multi(struct wnd *w) { return (w->style & ES_MULTILINE) != 0; }
static int sel_lo(struct edit *e) { return imin(e->caret, e->anchor); }
static int sel_hi(struct edit *e) { return imax(e->caret, e->anchor); }
static int has_sel(struct edit *e) { return sel_lo(e) != sel_hi(e); }
/* may the text move to show the caret? A multi-line control does that only
 * while it is shown. */
static int may_scroll_x(struct wnd *w)
{
    return !E(w)->wrap && (multi(w) ? (w->style & WS_VISIBLE) != 0 : (w->style & ES_AUTOHSCROLL) != 0);
}
static int may_scroll_y(struct wnd *w)
{
    return multi(w) && (w->style & WS_VISIBLE) && (w->style & (ES_AUTOVSCROLL | WS_VSCROLL));
}

/* ------------------------------------------------------------------ lines */

/* x of the next character, in pixels, with tabs expanded */
static int ch_w(struct edit *e, char c) { return e->wid[(u8)(e->pass ? e->pass : c)]; }
static int next_tab(struct edit *e, int x)
{
    int tw = 8 * e->cw;
    if (e->ntabs == 1)
        tw = e->tabs[0];
    else
        for (int i = 0; i < e->ntabs; i++)
            if (e->tabs[i] > x)
                return e->tabs[i];
    return (x / tw + 1) * tw;
}
static int next_x(struct edit *e, int x, char c)
{
    return c == '\t' && !e->pass ? next_tab(e, x) : x + ch_w(e, c);
}

/* the length of the line end at p, 0 if there is none */
static int line_end(const char *s, int len, int p)
{
    if (p + 1 >= len || s[p] != '\r')
        return 0;
    if (s[p + 1] == '\n')
        return 2;
    return p + 2 < len && s[p + 1] == '\r' && s[p + 2] == '\n' ? 3 : 0;
}
/* the length of the line end before p */
static int end_before(const char *s, int p)
{
    if (p < 2 || s[p - 1] != '\n' || s[p - 2] != '\r')
        return 0;
    return p > 2 && s[p - 3] == '\r' ? 3 : 2;
}

static int no_lines[1];             /* one line: no memory for the table */

/* the text, its width or its font changed: the lines are found and measured again */
static void forget_lines(struct edit *e)
{
    e->ls.n = 0;
    e->widest = -1;
}

static int add_line(struct lines *t, int start)
{
    if (t->n == t->cap && !more_room(&t->p, t->n, &t->cap, 16, sizeof *t->p))
        return 0;
    t->p[t->n++] = start;
    return 1;
}

/* where a line breaks whose character at i is over the edge, by the words of the program */
static int own_break(struct edit *e, int start, int i)
{
    if (e->word_proc(e->buf, i, e->len, WB_ISDELIMITER))
        return i + 1;
    if (e->word_proc(e->buf, i - 1, e->len, WB_ISDELIMITER))
        return i;
    int p = e->word_proc(e->buf, i, e->len, WB_LEFT);
    if (p <= start || p > i)
        return i;                           /* the word breaks inside */
    return p < e->len && e->buf[p] == ' ' ? p + 1 : p;
}

/* where the line after the one at start begins, -1 if that is the last.
 * Only the text from start on counts, so a line that starts at the same
 * character as before an edit further up is followed by the same lines. */
static int next_line(struct edit *e, int start)
{
    const char *s = e->buf;
    int len = e->len, width = e->width, brk = start, x = 0, n;
    if (e->one)
        return -1;
    if (!e->wrap || width <= 0) {
        for (int i = start; i < len; i++)
            if (s[i] == '\n' && (i + 1 == len || (i > start && s[i - 1] == '\r')))
                return i + 1;
        return -1;
    }
    for (int i = start; e->word_proc && i < len; i++) {
        if ((n = line_end(s, len, i)) != 0)
            return i + n;
        if ((x = next_x(e, x, s[i])) > width && i > start)
            return own_break(e, start, i);
    }
    if (e->word_proc)
        return -1;
    for (int i = start; i < len; i++) {
        u8 c = (u8)s[i];
        if (c > ' ') {                      /* most of a text: the other tests are not for it */
            if ((x += ch_w(e, (char)c)) > width && i > start)
                return brk > start ? brk : i;       /* a word wider than the control breaks inside */
            continue;
        }
        if (c == ' ' && (x += ch_w(e, ' ')) <= width) {
            brk = i + 1;
            continue;
        }
        if (c == '\r' && (n = line_end(s, len, i)) != 0)
            return i + n;
        if (c == '\n' && i + 1 == len)
            return len;                     /* alone it ends a line only at the end of the text */
        if (c != ' ')
            x = next_x(e, x, (char)c);
        if (x > width && i > start) {
            if (c != ' ' && c != '\t')
                return brk > start ? brk : i;
            /* one blank may hang over the edge after a word, and then the
             * line ends, unless the text or the paragraph does */
            if (s[i - 1] == ' ' || s[i - 1] == '\t')
                return i;
            if (i + 1 < len && !line_end(s, len, i + 1))
                return i + 1;
        }
        if (c == ' ' || c == '\t' || c == '\n')
            brk = i + 1;
    }
    return -1;
}

/* the start of every line, found again after a change of the whole text,
 * the font or the width */
static const int *line_table(struct edit *e, int *count)
{
    if (!e->ls.n)
        for (int p = 0; p >= 0 && add_line(&e->ls, p); p = next_line(e, p))
            ;
    *count = e->ls.n ? e->ls.n : 1;
    return e->ls.n ? e->ls.p : no_lines;
}

static int line_of(struct edit *e, int pos)
{
    int n;
    const int *ls = line_table(e, &n);
    int lo = 0, hi = n - 1;                 /* the last line that starts at or before pos */
    while (lo < hi) {
        int mid = (lo + hi + 1) / 2;
        if (ls[mid] <= pos) lo = mid;
        else hi = mid - 1;
    }
    return lo;
}

/* the text from lo to hi has become n characters: finds the lines around
 * them again, up to the first one that starts where it did, and moves the
 * ones after it. A line can end elsewhere because of a change in the next
 * one, whose first word may fit now, or at the start of the one after
 * that, when the character there did not fit in either.
 * Gives the lines that may look different, as refresh_lines wants them. */
static void lines_changed(struct edit *e, int lo, int hi, int n, int *from, int *to)
{
    struct lines *t = &e->ls, *f = &e->fresh;
    int by = n - (hi - lo);
    *from = 0;
    *to = -1;
    if (!t->n)
        return;
    int first = line_of(e, lo), old, p;
    for (int k = 0; k < 3 && first && !end_before(e->buf, t->p[first]); k++)
        first--;
    f->n = 0;
    old = first + 1;
    for (p = next_line(e, t->p[first]); p >= 0; p = next_line(e, p)) {
        while (old < t->n && (t->p[old] < hi || t->p[old] + by < p))
            old++;
        if (p >= lo + n && old < t->n && t->p[old] + by == p)
            break;
        if (!add_line(f, p)) {
            t->n = 0;               /* no memory: from the start when next asked */
            return;
        }
    }
    if (p < 0)
        old = t->n;                 /* the text ended first */
    int keep = t->n - old, at = first + 1 + f->n;
    *from = first;
    if (at == old)
        *to = at;
    while (t->cap < at + keep) {    /* grows the table; what is added is written over below */
        t->n = t->cap;
        if (!add_line(t, 0)) {
            t->n = 0;
            return;
        }
    }
    int *d = t->p + at;
    memmove(d, t->p + old, (unsigned)keep * sizeof *d);
    if (by)
        for (int k = 0; k < keep; k++)
            d[k] += by;
    if (f->n)
        memcpy(t->p + first + 1, f->p, (unsigned)f->n * sizeof *d);
    t->n = at + keep;
}

static int line_count(struct edit *e)
{
    int n;
    line_table(e, &n);
    return n;
}
static int line_index(struct edit *e, int line)           /* -1 if there is no such line */
{
    int n;
    const int *ls = line_table(e, &n);
    return line >= 0 && line < n ? ls[line] : -1;
}
static int line_start_at(struct edit *e, int pos)        /* start of the line holding pos */
{
    return line_index(e, line_of(e, pos));
}
static int line_end_at(struct edit *e, int pos)          /* before its "\r\n", or where the next one starts */
{
    int end = line_index(e, line_of(e, pos) + 1);
    return end < 0 ? e->len : end - end_before(e->buf, end);
}
/* The line the caret is seen in. Where a line is broken, one position is the
 * end of the first part and the start of the second. The caret stands at the
 * end after an edit, the keys End, Up and Down or a click there, and at the
 * start after EM_SETSEL and the other keys. */
static int caret_line(struct edit *e)
{
    int line = line_of(e, e->caret);
    return e->tail && line > 0 && line_index(e, line) == e->caret && !end_before(e->buf, e->caret) ? line - 1 : line;
}

/* the width of the text from a to b, which is in one line, a at x0 */
static int text_w(struct edit *e, int a, int b, int x0)
{
    for (; a < b; a++)
        x0 = next_x(e, x0, e->buf[a]);
    return x0;
}
/* x where the line at start begins, before scrolling: a centred or a right
 * one that fits is moved */
static int line_x(struct edit *e, int start, int end)
{
    if (!e->side)
        return 0;
    int room = rc_w(&e->fmt) - text_w(e, start, end, 0);
    return imax(e->side == ES_RIGHT ? room - 1 : room / 2, 0);
}
/* x of a position in its line, in pixels; at the '\n' of a line end that
 * is the end of the line */
static int col_of(struct edit *e, int pos)
{
    int start = line_start_at(e, pos), end = e->side ? line_end_at(e, pos) : 0;
    if (!e->one && pos < e->len && e->buf[pos] == '\n' && end_before(e->buf, pos + 1))
        pos = pos + 1 - end_before(e->buf, pos + 1);
    return text_w(e, start, imax(pos, start), 0) + line_x(e, start, end);
}
/* x of the caret in the line it is seen in */
static int caret_col(struct edit *e)
{
    int line = caret_line(e), start = line_index(e, line);
    if (line == line_of(e, e->caret))
        return col_of(e, e->caret);
    return text_w(e, start, e->caret, 0) + line_x(e, start, e->caret);
}
/* the position in the line at start, up to end, that holds pixel x; with
 * half, x past the middle of a character gives the position after it */
static int pos_of_col(struct edit *e, int start, int end, int x, int half)
{
    int c = 0, i = start;
    x -= line_x(e, start, line_end_at(e, start));
    for (; i < end; i++) {
        int n = next_x(e, c, e->buf[i]);
        if (x < (half ? (c + n + 1) / 2 : n))
            break;
        c = n;
    }
    return i;
}

/* the width of the widest line */
static int widest(struct edit *e)
{
    if (e->widest < 0) {
        int m = 0, x = 0;
        for (int i = 0; i < e->len; i++) {
            char c = e->buf[i];
            if (!e->one && c == '\r' && line_end(e->buf, e->len, i)) {
                i += line_end(e->buf, e->len, i) - 1;
                x = 0;
            } else
                m = imax(m, x = next_x(e, x, c));
        }
        e->widest = m;
    }
    return e->widest;
}

/* -------------------------------------------- the font and the rectangle */

/* the lines are broken at the width of the rectangle */
static void set_width(struct edit *e)
{
    int n = rc_w(&e->fmt);
    if (n > 0 && n != e->width) {
        e->width = n;
        if (e->wrap)
            e->ls.n = 0;
    }
}

/* The text's rectangle in r, which is the client area (from_client: the
 * margins count) or the program's. A multi-line control keeps the one it
 * has if r is smaller than a character, and shows whole lines only. */
static void set_format(struct wnd *w, RECT r, int from_client)
{
    struct edit *e = E(w);
    int b = e->border ? 2 : (w->exstyle & WS_EX_CLIENTEDGE) ? 1 : 0;
    int cy = rc_h(&r), high = cy >= e->lh + 2 * b;
    if (r.right <= r.left || cy <= 0)
        return;
    if (from_client && rc_w(&r) > e->ml + e->mr) {
        r.left += e->ml;
        r.right -= e->mr;
    }
    r.left += b;
    r.right -= b;
    if (high)
        r.top += b;
    if (!multi(w)) {
        r.bottom = r.top + imin(e->lh, cy);
    } else {
        if (cy < e->lh || rc_w(&r) < e->cw)
            return;
        r.bottom = r.top + (cy - (high ? 2 * b : 0)) / e->lh * e->lh;
    }
    e->fmt = r;
    set_width(e);
}
static void format_client(struct wnd *w)
{
    RECT r;
    GetClientRect(w->h, &r);
    set_format(w, r, 1);
}

static int visible_lines(struct edit *e) { return imax(rc_h(&e->fmt) / e->lh, 1); }
static int visible_cols(struct edit *e) { return imax(rc_w(&e->fmt), 1); }

/* EM_SETMARGINS, and WM_SETFONT with the margins of the font: what the
 * characters of an outline font reach out of their cells. Those are only
 * taken when two average letters fit between them. */
static void set_margins(struct wnd *w, int what, int l, int r)
{
    struct edit *e = E(w);
    if (!(what & EC_LEFTMARGIN)) l = e->ml;
    if (!(what & EC_RIGHTMARGIN)) r = e->mr;
    if (((what & EC_LEFTMARGIN) && l == EC_USEFONTINFO) || ((what & EC_RIGHTMARGIN) && r == EC_USEFONTINFO)) {
        ABC abc[256];
        int fl = 0, fr = 0, letters = 0;
        TEXTMETRICA tm;
        HDC dc = GetDC(w->h);
        HFONT of = SelectObject(dc, ctl_font(e->font));
        if (GetTextMetricsA(dc, &tm) && (tm.tmPitchAndFamily & (TMPF_TRUETYPE | TMPF_VECTOR)) &&
            GetCharABCWidthsA(dc, 0, 255, abc))
            for (int i = 0; i < 256; i++) {
                fl = imax(fl, -abc[i].abcA);
                fr = imax(fr, -abc[i].abcC);
            }
        SelectObject(dc, of);
        ReleaseDC(w->h, dc);
        if (l == EC_USEFONTINFO) l = fl;
        if (r == EC_USEFONTINFO) r = fr;
        for (int i = 0; i < 26; i++)
            letters += e->wid['a' + i] + e->wid['A' + i];
        if (rc_w(&e->fmt) + e->ml + e->mr - l - r < 2 * ((letters / 26 + 1) / 2))
            return;
    }
    e->fmt.left += l - e->ml;
    e->fmt.right -= r - e->mr;
    e->ml = l;
    e->mr = r;
    set_width(e);
}

static void metrics(struct wnd *w)
{
    struct edit *e = E(w);
    HDC dc = GetDC(w->h);
    HFONT of = SelectObject(dc, ctl_font(e->font));
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    INT cw[256];
    if (!GetCharWidthA(dc, 0, 255, cw))
        for (int i = 0; i < 256; i++)
            cw[i] = tm.tmAveCharWidth;
    SelectObject(dc, of);
    ReleaseDC(w->h, dc);
    e->cw = imax(tm.tmAveCharWidth, 1);
    for (int i = 0; i < 256; i++)
        e->wid[i] = (u8)imax(imin(cw[i], 255), 0);
    e->lh = imax(tm.tmHeight, 1);
    forget_lines(e);
}

/* EM_SETTABSTOPS: n distances in quarters of an average character */
static int set_tabs(struct edit *e, int n, const int *units)
{
    int *t = NULL;
    if (n < 0 || (n && !units))
        return 0;
    if (n && !(t = mem_alloc((unsigned)n * sizeof *t)))
        return 0;
    for (int i = 0; i < n; i++)
        t[i] = imax(units[i] * e->cw / 4, 1);
    mem_free(e->tabs);
    e->tabs = t;
    e->ntabs = n;
    forget_lines(e);
    return 1;
}

/* ---------------------------------------------------------------- display */

static void set_bar(struct wnd *w, int bar, int max, int page, int pos)
{
    SCROLLINFO si = { sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0, max, (UINT)page, pos, 0 };
    SetScrollInfo(w->h, bar, &si, TRUE);
}
static void update_bars(struct wnd *w)
{
    struct edit *e = E(w);
    if (w->style & WS_VSCROLL)
        set_bar(w, SB_VERT, line_count(e) - 1, visible_lines(e), e->top);
    if ((w->style & WS_HSCROLL) && !e->wrap)
        set_bar(w, SB_HORZ, widest(e), visible_cols(e), e->left);
}

static void set_caret(struct wnd *w)
{
    struct edit *e = E(w);
    int line = multi(w) ? caret_line(e) - e->top : 0, x = e->fmt.left + caret_col(e) - e->left;
    if (x < e->fmt.left || (x > e->fmt.right && !e->wrap) || line < 0 || line >= visible_lines(e))
        SetCaretPos(-20000, -20000);                    /* scrolled away */
    else
        SetCaretPos(imax(imin(x, e->fmt.right - 2), e->fmt.left), e->fmt.top + line * e->lh);
}
/* Windows hides it while it does something: the WinEvents tell of that */
static void caret_hush(struct wnd *w, int away)
{
    if (ev_hooks && E(w)->focus)
        (away ? HideCaret : ShowCaret)(w->h);
}
static void place_caret(struct wnd *w)
{
    struct edit *e = E(w);
    if (!e->focus)
        return;
    if (e->still) {
        e->still = 2;
        return;
    }
    e->late = 0;
    caret_hush(w, 1);
    set_caret(w);
    caret_hush(w, 0);
}
/* the caret that waited goes where it belongs */
static void caret_moves(struct wnd *w)
{
    int was = E(w)->still;
    E(w)->still = 0;
    if (was == 2)
        place_caret(w);
}

/* where the character starts that is at x, or the one after it with up */
static int char_edge(struct edit *e, int x, int up)
{
    int c = 0;
    for (int i = 0; i < e->len; i++) {
        int n = next_x(e, c, e->buf[i]);
        if (up ? c >= x : n > x)
            break;
        c = n;
    }
    return c;
}

/* scroll so the caret is visible; 1 if anything moved */
static int show_caret_pos(struct wnd *w)
{
    struct edit *e = E(w);
    int ot = e->top, ol = e->left, width = visible_cols(e);
    if (e->wrap)
        e->left = 0;
    else if (may_scroll_x(w)) {
        int x = caret_col(e), over = x - e->left - width;
        if (multi(w)) {
            /* a quarter of the width further than needed, in characters */
            if (over > 0)
                e->left = imin(e->left + (over + width / 4) / e->cw * e->cw, imax(widest(e) + 1 - width, 0));
            else if (x < e->left)
                e->left = imax(e->left - (e->left - x + width / 4) / e->cw * e->cw, 0);
        } else {
            int fit = width / e->cw;
            if (over > 0)
                e->left = char_edge(e, imin(x - 3 * fit / 4 * e->cw, text_w(e, 0, e->len, 0) - width), 1);
            else if (e->left && x <= e->left)
                e->left = char_edge(e, imax(x - fit / 4 * e->cw, 0), 0);
        }
    }
    if (may_scroll_y(w)) {
        int line = caret_line(e), vl = visible_lines(e);
        if (line < e->top) e->top = line;
        else if (line >= e->top + vl) e->top = line - vl + 1;
    }
    e->top = multi(w) ? imax(imin(e->top, line_count(e) - 1), 0) : 0;
    return ot != e->top || ol != e->left;
}

/* shows the caret and draws the lines from first to before last again (all
 * of them after a scroll), the ones below too if last is negative */
static void refresh_lines(struct wnd *w, int first, int last)
{
    struct edit *e = E(w);
    if (show_caret_pos(w) || !multi(w))
        InvalidateRect(w->h, NULL, FALSE);
    else {
        RECT r;
        GetClientRect(w->h, &r);
        int bottom = r.bottom, y = e->fmt.top, vl = visible_lines(e);
        if (last >= 0 && last - e->top < vl)
            r.bottom = imin(bottom, y + imax(last - e->top, 0) * e->lh);
        r.top = imax(imin(bottom, y + imin(imax(first - e->top, 0), vl) * e->lh), 0);
        if (r.top < r.bottom)
            InvalidateRect(w->h, &r, FALSE);
    }
    update_bars(w);
    place_caret(w);
}

static void refresh(struct wnd *w)
{
    refresh_lines(w, 0, -1);
}

/* A multi-line control shows what these messages change at once: Unreal's
 * log window fills while the program loads and takes no messages. */
static LRESULT drawn(struct wnd *w, LRESULT r)
{
    if (multi(w))
        UpdateWindow(w->h);
    return r;
}

/* draws s[0..n) from pixel x (x0: where the line starts), tabs as gaps in
 * the background colour */
static void paint_run(HDC dc, struct edit *e, int x0, int x, int y, const char *s, int n)
{
    char tmp[256];
    int k = 0, kx = x;
    for (int i = 0; i <= n; i++) {
        int tab = i < n && s[i] == '\t' && !e->pass;
        if (i == n || tab || k == (int)sizeof tmp) {
            if (k)
                TextOutA(dc, kx, y, tmp, k);
            k = 0;
            kx = x;
        }
        if (i == n)
            break;
        int nx = x0 + next_x(e, x - x0, s[i]);
        if (tab) {
            RECT g = { x, y, nx, y + e->lh };
            HBRUSH b = CreateSolidBrush(GetBkColor(dc));
            FillRect(dc, &g, b);
            DeleteObject(b);
            kx = nx;
        } else
            tmp[k++] = e->pass ? e->pass : s[i];
        x = nx;
    }
}

/* the end of what a single-line control draws: a character that does not
 * fit in the width is left out, unless it is the first one */
static int fits_to(struct edit *e, int x0)
{
    int i = 0;
    for (int x = x0; i < e->len; i++) {
        int n = next_x(e, x - x0, e->buf[i]) + x0;
        if (n > e->fmt.right && x > e->fmt.left)
            break;
        x = n;
    }
    return i;
}

static HBRUSH edit_colours(struct wnd *w, HDC dc)
{
    int ro = (w->style & (ES_READONLY | WS_DISABLED)) != 0;
    return ctl_colours(w, ctl_parent(w), dc, ro ? WM_CTLCOLORSTATIC : WM_CTLCOLOREDIT);
}

static void edit_paint(struct wnd *w, HDC dc)
{
    struct edit *e = E(w);
    RECT cr, box;
    GetClientRect(w->h, &cr);
    if (GetClipBox(dc, &box) == ERROR)
        box = cr;
    HFONT of = SelectObject(dc, ctl_font(e->font));
    HWND h = w->h;
    HBRUSH bg = edit_colours(w, dc);
    if (!W(h))
        return;
    if (w->style & WS_DISABLED)
        SetTextColor(dc, syscolor(COLOR_GRAYTEXT));
    COLORREF fg = GetTextColor(dc), bk = GetBkColor(dc);
    int mode = GetBkMode(dc);           /* the parent may leave it TRANSPARENT: its brush shows */
    if (e->border) {
        FrameRect(dc, &cr, sysbrush(COLOR_WINDOWFRAME));
        InflateRect(&cr, -1, -1);
    }
    FillRect(dc, &cr, bg);
    int nl = multi(w) ? imin(visible_lines(e), line_count(e) - e->top) : 1;     /* whole lines only */
    /* the lines of a multi-line control have the text's background, unless
     * it is transparent, over their whole width */
    LOGBRUSH lb;
    if (multi(w) && nl > 0 && mode != TRANSPARENT &&
        (!GetObjectA(bg, sizeof lb, &lb) || lb.lbStyle != BS_SOLID || lb.lbColor != bk)) {
        RECT r = { e->fmt.left - e->ml, e->fmt.top, e->fmt.right + e->mr, e->fmt.top + nl * e->lh };
        HBRUSH b = CreateSolidBrush(bk);
        FillRect(dc, &r, b);
        DeleteObject(b);
    }
    /* what a letter reaches out of its cell shows in the margin */
    IntersectClipRect(dc, e->fmt.left - (e->left ? 0 : e->ml), cr.top, e->fmt.right, cr.bottom);
    int lo = sel_lo(e), hi = sel_hi(e);
    int show_sel = lo != hi && (e->focus || (w->style & ES_NOHIDESEL));
    for (int l = 0; l < nl; l++) {
        int y = e->fmt.top + l * e->lh;
        if (y >= box.bottom || y + e->lh <= box.top)
            continue;
        int start = multi(w) ? line_index(e, e->top + l) : 0;
        int end = multi(w) ? line_end_at(e, start) : e->len;
        int x0 = e->fmt.left - e->left + line_x(e, start, end);
        if (!multi(w))
            end = fits_to(e, x0);
        /* three runs: before, inside and after the selection */
        int cuts[4] = { start, imax(imin(lo, end), start), imax(imin(hi, end), start), end };
        int x = 0;
        for (int k = 0; k < 3; k++) {
            int a = cuts[k], b = cuts[k + 1];
            if (b <= a)
                continue;
            int sel = k == 1 && show_sel;
            SetTextColor(dc, sel ? syscolor(COLOR_HIGHLIGHTTEXT) : fg);
            SetBkColor(dc, sel ? syscolor(COLOR_HIGHLIGHT) : bk);
            SetBkMode(dc, sel ? OPAQUE : mode);
            paint_run(dc, e, x0, x0 + x, y, e->buf + a, b - a);
            x = text_w(e, a, b, x);
        }
    }
    SelectObject(dc, of);
}

/* ---------------------------------------------------------------- editing */

/* 0 when the control is gone after that */
static int tell(struct wnd *w, int code)
{
    HWND h = w->h;
    ctl_notify(w, code);
    return W(h) && E(w);
}
/* the order of Windows: EN_UPDATE, the caret, EN_CHANGE, the WinEvent */
static int tell_changed(struct wnd *w)
{
    HWND h = w->h;
    if (!tell(w, EN_UPDATE))
        return 0;
    int was = E(w)->still;
    caret_moves(w);
    if (!tell(w, EN_CHANGE))
        return 0;
    ev(EVENT_OBJECT_VALUECHANGE, h, OBJID_CLIENT, 0);
    if (!W(h) || !E(w))
        return 0;
    if (was)                            /* there may be more to change */
        E(w)->still = 1;
    return 1;
}
static int changed(struct wnd *w)
{
    E(w)->modified = 1;
    return tell_changed(w);
}

static void no_undo(struct edit *e)
{
    mem_free(e->un.del);
    memset(&e->un, 0, sizeof e->un);
}
static int can_undo(struct edit *e) { return e->un.lo < e->un.hi || e->un.n; }

/* The text of a multiline edit whose buffer the program has seen is local
 * memory of that program, as Windows documents it: the handle can go to
 * LocalLock and LocalFree. Any other text is on USER32's heap. */
static void buf_free(struct edit *e)
{
    if (e->given)
        LocalFree(e->buf);
    else
        mem_free(e->buf);
}

static int buf_new(struct edit *e, int cap, int given)
{
    char *n = given ? LocalAlloc(LMEM_FIXED, (unsigned)cap) : mem_alloc((unsigned)cap);
    if (!n)
        return 0;
    if (e->buf)
        memcpy(n, e->buf, (unsigned)e->len + 1);
    else
        n[0] = 0;
    buf_free(e);
    e->buf = n;
    e->cap = cap;
    e->given = given;
    return 1;
}

static int grow(struct edit *e, int need)
{
    return need + 1 <= e->cap || buf_new(e, imax(need + 1, e->cap * 2), e->given);
}

/* the text may have changed in the program's hands: its length again */
static void buf_look(struct edit *e)
{
    int n = 0;
    SIZE_T cap = LocalSize(e->buf);
    if (cap && cap < (SIZE_T)e->cap)    /* the program put a smaller block there */
        e->cap = (int)cap;
    while (n < e->cap - 1 && e->buf[n])
        n++;
    e->buf[n] = 0;
    if (n == e->len)
        return;
    e->len = n;
    e->caret = imin(e->caret, n);
    e->anchor = imin(e->anchor, n);
    forget_lines(e);
}

/* EM_SETHANDLE: the text is the one in h from now on. The old buffer is
 * the program's to free when it has asked for it. */
static void set_handle(struct wnd *w, HLOCAL h)
{
    struct edit *e = E(w);
    SIZE_T cap = h ? LocalSize(h) : 0;
    if (!cap || cap > 0x7FFFFFFF)
        return;
    if (!e->given)
        mem_free(e->buf);
    e->buf = (char *)h;
    e->cap = (int)cap;
    e->given = 1;
    e->len = -1;
    buf_look(e);
    e->caret = e->anchor = e->tail = e->top = e->left = e->modified = 0;
    forget_lines(e);
    no_undo(e);
    refresh(w);
}

/* the n characters at a have become m others that hold ends line ends:
 * the lines, the widest one and the picture */
static void text_changed(struct wnd *w, int a, int n, int m, int old)
{
    struct edit *e = E(w);
    int from, to;
    lines_changed(e, a, a + n, m, &from, &to);
    if (e->widest >= 0) {
        int now = old < 0 ? -1 : text_w(e, line_start_at(e, a), line_end_at(e, a), 0);
        if (now >= e->widest)
            e->widest = now;
        else if (old < 0 || old >= e->widest)
            e->widest = -1;                 /* the widest line may be another one now */
    }
    refresh_lines(w, from, to);
}
/* the width of the line that a change from a to b in it is about to touch,
 * -1 if there is more than one line in it (or nobody asks for the width) */
static int old_width(struct edit *e, int a, int b)
{
    if (e->widest < 0 || line_of(e, a) != line_of(e, b))
        return -1;
    return text_w(e, line_start_at(e, a), line_end_at(e, a), 0);
}

/* Takes the text from a to b out. record: EM_UNDO can put it back, along
 * with what was taken out right before or after it just before. */
static void take_out(struct wnd *w, int a, int b, int record)
{
    struct edit *e = E(w);
    struct undo *u = &e->un;
    int n = b - a, old = old_width(e, a, b);
    if (record) {
        int before = 0, keep = 0;           /* what is there already, and where the new text goes */
        if (u->lo == u->hi && u->n) {
            if (b == u->at) keep = u->n;
            else if (a == u->at) keep = before = u->n;
        }
        char *d = mem_alloc((unsigned)(keep + n));
        if (d) {
            if (keep)
                memcpy(d + (before ? 0 : n), u->del, (unsigned)keep);
            memcpy(d + before, e->buf + a, (unsigned)n);
        }
        no_undo(e);
        if (d) {
            u->del = d;
            u->n = keep + n;
            u->at = a;
        }
    }
    memmove(e->buf + a, e->buf + b, (unsigned)(e->len - b + 1));
    e->len -= n;
    e->caret = e->anchor = a;
    e->tail = 1;
    text_changed(w, a, n, 0, old);
}

/* Puts n characters in at a. Returns 0 if there is no memory, or no room
 * in a control that does not scroll (then it is all as it was). */
static int put_in(struct wnd *w, int a, const char *s, int n, int record, int fits)
{
    struct edit *e = E(w);
    struct undo *u = &e->un;
    int old = old_width(e, a, a);
    if (n > 0x7FFFFFFE - e->len || !grow(e, e->len + n)) {
        tell(w, EN_ERRSPACE);
        return 0;
    }
    for (int i = 0; i < n && old >= 0; i++)
        if (s[i] == '\n' || s[i] == '\r')
            old = -1;
    memmove(e->buf + a + n, e->buf + a, (unsigned)(e->len - a + 1));
    memcpy(e->buf + a, s, (unsigned)n);
    if (w->style & (ES_UPPERCASE | ES_LOWERCASE))
        for (int i = a; i < a + n; i++) {
            char c = e->buf[i];
            if ((w->style & ES_UPPERCASE) && c >= 'a' && c <= 'z') e->buf[i] = (char)(c - 32);
            if ((w->style & ES_LOWERCASE) && c >= 'A' && c <= 'Z') e->buf[i] = (char)(c + 32);
        }
    e->len += n;
    e->caret = e->anchor = a + n;
    e->tail = 1;
    text_changed(w, a, 0, n, old);
    if (!fits && line_count(e) > visible_lines(e)) {
        take_out(w, a, a + n, 0);
        return 0;
    }
    if (record) {
        if (u->lo < u->hi ? a != u->hi : u->n && a != u->at) {
            int at = u->n ? a : u->at;
            no_undo(e);
            u->at = at;
        }
        if (u->lo == u->hi)
            u->lo = a;
        u->hi = a + n;
    }
    return 1;
}

/* EM_UNDO: takes out what was put in and puts back what was taken out.
 * Doing it again brings the other text back. */
static LRESULT undo_now(struct wnd *w)
{
    struct edit *e = E(w);
    struct undo u = e->un;
    int m = multi(w), ok = 1;
    if (!can_undo(e))
        return !m;
    memset(&e->un, 0, sizeof e->un);
    /* EM_FMTLINES may have moved the text since */
    u.hi = imin(u.hi, e->len);
    u.lo = imin(u.lo, u.hi);
    if (u.lo < u.hi) {
        if (m && (w->style & ES_READONLY)) {            /* only selects it */
            e->anchor = u.lo;
            e->caret = u.hi;
            InvalidateRect(w->h, NULL, FALSE);
        } else {
            take_out(w, u.lo, u.hi, 1);
            if (m)
                ok = changed(w);
        }
    }
    if (ok && u.n) {
        int at = imin(u.at, e->len);
        if (put_in(w, at, u.del, u.n, 1, 1)) {
            if (!e->un.n)
                e->un.at = at;
            e->anchor = at;
            e->tail = 0;
            place_caret(w);
            InvalidateRect(w->h, NULL, FALSE);
        }
        if (m)
            ok = changed(w);
    } else if (ok && !m)
        e->caret = e->anchor = imin(u.at, e->len);
    if (ok && !m) {
        refresh(w);
        changed(w);
    }
    mem_free(u.del);
    return 1;
}

static LRESULT undo(struct wnd *w)
{
    HWND h = w->h;
    int in = E(w)->still;
    if (!in)
        E(w)->still = 1;
    LRESULT r = undo_now(w);
    if (!in && W(h) && E(w))
        caret_moves(w);
    return r;
}

enum { TYPED, BLOCK, BLOCK_NO_UNDO };       /* a key; a text from the program or the clipboard */

/* puts s in the place of the selection, as far as the limit and the size
 * of the control let it */
static void replace_now(struct wnd *w, const char *s, int n, int how)
{
    struct edit *e = E(w);
    int lo = sel_lo(e), hi = sel_hi(e), cut = lo < hi, record = how != BLOCK_NO_UNDO;
    int room = imax(e->limit - (e->len - (hi - lo)), 0), full = n > room;
    if (full)
        n = room;
    if (how == BLOCK_NO_UNDO)
        no_undo(e);
    if (!multi(w)) {
        if (!(w->style & ES_AUTOHSCROLL)) {             /* what fits the width */
            int x = text_w(e, 0, lo, text_w(e, hi, e->len, 0)), k = 0;
            while (k < n && (x = next_x(e, x, s[k])) <= visible_cols(e))
                k++;
            full |= k < n;
            n = k;
        }
        if (cut)
            take_out(w, lo, hi, record);
        if (n && !put_in(w, lo, s, n, record, 1))
            return;
        if (full && !tell(w, EN_MAXTEXT))
            return;
        if (cut || n)
            changed(w);
        else if (how != TYPED)
            tell_changed(w);
        return;
    }
    if (cut) {
        take_out(w, lo, hi, record);
        if (!changed(w))
            return;
        lo = imin(e->caret, e->len);        /* the parent may have changed the text */
        n = imin(n, imax(e->limit - e->len, 0));
    }
    if (n) {
        int fits = (w->style & (ES_AUTOVSCROLL | WS_VSCROLL)) || put_in(w, lo, s, n, record, 0);
        if ((w->style & (ES_AUTOVSCROLL | WS_VSCROLL)) && !put_in(w, lo, s, n, record, 1))
            return;
        if (!changed(w))
            return;
        if (!fits) {
            if (tell(w, EN_MAXTEXT) && cut && how == BLOCK)
                undo(w);
            return;
        }
    }
    if (full)
        tell(w, EN_MAXTEXT);
}

static void replace_sel(struct wnd *w, const char *s, int n, int how)
{
    HWND h = w->h;
    int in = E(w)->still;               /* the program does it while it hears EN_UPDATE */
    if (!in)
        E(w)->still = 1;
    replace_now(w, s, n, how);
    if (!in && W(h) && E(w))
        caret_moves(w);
}

static void set_text(struct wnd *w, const char *s)
{
    struct edit *e = E(w);
    int in = e->still;
    int n = s ? (int)strlen(s) : 0;
    e->len = 0;
    forget_lines(e);
    if (e->buf) e->buf[0] = 0;
    e->caret = e->anchor = 0;
    e->top = e->left = 0;
    no_undo(e);
    e->still = 1;
    ev_quiet++;
    if (n)
        put_in(w, 0, s, n, 0, 1);
    ev_quiet--;
    e->caret = e->anchor = e->tail = 0;
    e->top = e->left = 0;
    e->modified = 0;
    refresh(w);
    e->still = in;
    e->late = e->focus;                 /* the caret moves when the text is drawn */
    if (w->created && multi(w))
        ev(EVENT_OBJECT_VALUECHANGE, w->h, OBJID_CLIENT, 0);
}

/* EM_FMTLINES: puts "\r\r\n" where a line is broken, or takes every one
 * out. The selection and the undo stay at the same numbers. */
static void format_lines(struct wnd *w, int on)
{
    struct edit *e = E(w);
    int n;
    if (on) {
        const int *ls = line_table(e, &n);
        int soft = 0;
        for (int i = 1; i < n; i++)
            soft += e->buf[ls[i] - 1] != '\n';
        if (!soft || !grow(e, e->len + soft * 3))
            return;
        int end = e->len, to = e->len + soft * 3;
        e->buf[to] = 0;
        e->len = to;
        for (int i = n - 1; i > 0 && soft; i--) {       /* from the back, each piece once */
            int at = ls[i];
            if (e->buf[at - 1] == '\n')
                continue;
            memmove(e->buf + to - (end - at), e->buf + at, (unsigned)(end - at));
            to -= end - at + 3;
            memcpy(e->buf + to, "\r\r\n", 3);
            end = at;
            soft--;
        }
    } else {
        n = 0;
        for (int i = 0; i < e->len; i++)
            if (line_end(e->buf, e->len, i) == 3)
                i += 2;
            else
                e->buf[n++] = e->buf[i];
        if (n == e->len)
            return;
        e->buf[n] = 0;
        e->len = n;
        e->caret = imin(e->caret, n);
        e->anchor = imin(e->anchor, n);
    }
    forget_lines(e);
    refresh(w);
}

static int copy_sel(struct wnd *w)                      /* the number of characters copied */
{
    struct edit *e = E(w);
    int lo = sel_lo(e), hi = sel_hi(e);
    if (lo == hi || e->pass)
        return 0;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)(hi - lo + 1));
    if (!g)
        return 0;
    char *p = GlobalLock(g);
    memcpy(p, e->buf + lo, (unsigned)(hi - lo));
    p[hi - lo] = 0;
    GlobalUnlock(g);
    if (OpenClipboard(w->h)) {
        EmptyClipboard();
        SetClipboardData(CF_TEXT, g);       /* which copies it */
        CloseClipboard();
        GlobalFree(g);
        return hi - lo;
    }
    GlobalFree(g);
    return 0;
}

static void paste(struct wnd *w)
{
    if (w->style & ES_READONLY)
        return;
    if (!OpenClipboard(w->h))
        return;
    HGLOBAL g = GetClipboardData(CF_TEXT);
    const char *p = g ? GlobalLock(g) : NULL;
    if (p) {
        int n = (int)strlen(p);
        if (!multi(w))                      /* the first line of it */
            for (int i = 0; i < n; i++)
                if (p[i] == '\r' || p[i] == '\n')
                    n = i;
        replace_sel(w, p, n, BLOCK);
        GlobalUnlock(g);
    } else if (!multi(w))
        replace_sel(w, "", 0, BLOCK);       /* no text there: takes out the selection too */
    CloseClipboard();
}

static void clear_sel(struct wnd *w)
{
    struct edit *e = E(w);
    if (has_sel(e) && !(w->style & ES_READONLY)) {
        HWND h = w->h;
        e->still = 1;
        take_out(w, sel_lo(e), sel_hi(e), 1);
        changed(w);
        if (W(h) && E(w))
            caret_moves(w);
    }
}
static void cut_sel(struct wnd *w)
{
    HWND h = w->h;
    if (!(w->style & ES_READONLY) && SendMessageA(h, WM_COPY, 0, 0) && W(h) && E(w))
        clear_sel(w);
}

/* The menu of the right button and of the menu keys (at is -1: in the
 * middle). Its numbers are the messages that do the work, so a program
 * that watches the control hears those and nothing about the menu. */
#define ID_SELECT_ALL 0x401
static void edit_menu(struct wnd *w, LPARAM at)
{
    HWND h = w->h;
    if (!E(w)->focus)
        SetFocus(h);
    if (!W(h) || !E(w))
        return;
    struct edit *e = E(w);
    int sel = has_sel(e), hidden = e->pass != 0, change = !(w->style & ES_READONLY) && !hidden;
    const struct { WORD id, text; int can; } items[] = {
        { WM_UNDO, UI_UNDO, can_undo(e) },
        { 0, 0, 0 },
        { WM_CUT, UI_CUT, sel && change },
        { WM_COPY, UI_COPY, sel && !hidden },
        { WM_PASTE, UI_PASTE, change && IsClipboardFormatAvailable(CF_TEXT) },
        { WM_CLEAR, UI_DELETE, sel && change },
        { 0, 0, 0 },
        { ID_SELECT_ALL, UI_SELECT_ALL, sel_hi(e) - sel_lo(e) < e->len },
    };
    POINT p = { (short)LOWORD(at), (short)HIWORD(at) };
    if (at == -1) {
        RECT r;
        GetWindowRect(h, &r);
        p.x = (r.left + r.right) / 2;
        p.y = (r.top + r.bottom) / 2;
    }
    HMENU m = CreatePopupMenu();
    if (!m)
        return;
    for (unsigned i = 0; i < sizeof items / sizeof *items; i++)
        if (items[i].id)
            AppendMenuA(m, items[i].can ? MF_STRING : MF_STRING | MF_GRAYED | MF_DISABLED, items[i].id, ui_text(items[i].text, 0));
        else
            AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    UINT id = (UINT)TrackPopupMenu(m, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, p.x, p.y, 0, h, NULL);
    DestroyMenu(m);
    if (!id || !W(h))
        return;
    if (id == ID_SELECT_ALL)
        SendMessageA(h, EM_SETSEL, 0, -1);
    else
        SendMessageA(h, id, 0, 0);
}

static void show_sel_moved(struct wnd *w, int had_sel)
{
    struct edit *e = E(w);
    int scrolled = show_caret_pos(w);
    if (scrolled || had_sel || has_sel(e))
        InvalidateRect(w->h, NULL, FALSE);
    if (scrolled)
        update_bars(w);
    place_caret(w);
}

/* tail: to the end of a broken line, not to the start of the next one */
static void move_caret(struct wnd *w, int pos, int extend, int tail)
{
    struct edit *e = E(w);
    int back = pos < e->caret, had_sel = has_sel(e);
    pos = imax(imin(pos, e->len), 0);
    /* never leave the caret inside a line end */
    for (int k = 1; k < 3 && multi(w); k++)
        if (pos >= k && line_end(e->buf, e->len, pos - k) > k) {
            pos += back ? -k : line_end(e->buf, e->len, pos - k) - k;
            k = 0;
            if (back)
                continue;
            break;
        }
    e->caret = pos;
    e->tail = tail;
    if (!extend)
        e->anchor = pos;
    show_sel_moved(w, had_sel);
}
static void move_to(struct wnd *w, int pos, int extend) { move_caret(w, pos, extend, 0); }

/* ------------------------------------------------------------------ words
 *
 * A word is what stands between blanks (spaces and tabs), punctuation
 * included, with the blanks after it. A line end is a word of its own, a
 * single \r (or several) starts one and a single \n ends it. EM_SETWORDBREAKPROC
 * replaces these rules. */

static int blank(char c) { return c == ' ' || c == '\t'; }
/* the start of the line end that p is in or, with after, behind; -1: none */
static int line_end_around(struct edit *e, int p, int after)
{
    for (int q = imax(p - 3, 0); q < p + !after; q++)
        if (line_end(e->buf, e->len, q) + after > p - q)
            return q;
    return -1;
}
/* the program's function, whose answer has to be in the text */
static int ask_word(struct edit *e, int p, int what)
{
    return imax(imin(e->word_proc(e->buf, p, e->len, what), e->len), 0);
}
static int cr_starts(const char *s, int p) { return s[p] == '\r' && (!p || s[p - 1] != '\r'); }
/* the start of the word that p is behind or in */
static int word_before(struct edit *e, int p)
{
    const char *s = e->buf;
    if (e->word_proc)
        return ask_word(e, p, WB_LEFT);
    while (p > 0 && blank(s[p - 1]))
        p--;
    int q = line_end_around(e, p, 1);
    if (q >= 0)
        return q;
    for (q = p; p > 0 && !blank(s[p - 1]) && (p == q || s[p - 1] != '\n');)
        if (cr_starts(s, --p))
            break;
    return p;
}
/* the end of the word that p is in or behind, after its blanks */
static int word_after(struct edit *e, int p)
{
    const char *s = e->buf;
    p = imin(p, e->len);
    if (e->word_proc)
        return ask_word(e, p, WB_RIGHT);
    int q = line_end_around(e, p, 0);
    if (q >= 0)
        return q < p ? q + line_end(s, e->len, q) : p;
    while (p < e->len && !blank(s[p]) && !cr_starts(s, p) && !(p && s[p - 1] == '\n'))
        p++;
    while (p < e->len && blank(s[p]))
        p++;
    return p;
}
/* the start of the word of the character at p, of the next one if that is a blank */
static int word_at(struct edit *e, int p)
{
    const char *s = e->buf;
    if (p >= e->len)
        return e->len;
    if (e->word_proc ? e->word_proc(e->buf, p, e->len, WB_ISDELIMITER) : blank(s[p]))
        return word_after(e, p);
    if (e->word_proc)
        return word_before(e, p);
    int q = line_end_around(e, p, 0);
    if (q >= 0)
        return q;
    if (!p || blank(s[p - 1]) || s[p - 1] == '\n' || cr_starts(s, p))
        return p;
    return word_before(e, p);
}
/* the word at a point of the text that the mouse takes: the one before a
 * place between two, but at the start of a line the first one there */
static int word_clicked(struct wnd *w, int p, int line)
{
    struct edit *e = E(w);
    return p == line_index(e, line) ? word_at(e, p) : word_before(e, p);
}

/* The keys up and down, and a page of them. A caret that is out of sight comes
 * no further than the line next to those shown. A page counts from the
 * start of the line after a break, as on Windows 98. */
static void line_move(struct wnd *w, int lines, int extend, int page)
{
    struct edit *e = E(w);
    if (page)
        e->tail = 0;
    int target = imax(imin(caret_line(e) + lines, e->top + visible_lines(e)), e->top - 1);
    int start = line_index(e, imax(imin(target, line_count(e) - 1), 0));
    int end = line_end_at(e, start), pos = pos_of_col(e, start, end, caret_col(e), 1);
    move_caret(w, pos, extend, pos == end);
}

static void key_down(struct wnd *w, int vk)
{
    struct edit *e = E(w);
    int shift = (GetKeyState(VK_SHIFT) & 0x80) != 0, ctrl = (GetKeyState(VK_CONTROL) & 0x80) != 0;
    int p = e->caret;
    if (!multi(w))                          /* one line: up is left, down is right */
        vk = vk == VK_UP ? VK_LEFT : vk == VK_DOWN ? VK_RIGHT : vk;
    switch (vk) {
    case VK_LEFT:
        p = !ctrl ? p - 1 : p ? word_before(e, p) : 0;
        if (ctrl && e->word_proc && e->caret)
            word_after(e, p + 1);           /* Windows 98 asks for the whole word */
        move_to(w, p, shift);
        return;
    case VK_RIGHT:
        if (ctrl) p = p < e->len ? word_after(e, word_at(e, p) + 1) : p;
        else p += imax(e->one ? 0 : line_end(e->buf, e->len, p), 1);
        move_to(w, p, shift);
        return;
    case VK_UP: case VK_DOWN:
        if (ctrl)
            return;
        line_move(w, vk == VK_UP ? -1 : 1, shift, 0);
        return;
    case VK_PRIOR: case VK_NEXT:
        if (!multi(w))
            return;
        {
            int n = imax(visible_lines(e) - 1, 1) * (vk == VK_PRIOR ? -1 : 1);
            e->top = imax(imin(e->top + n, line_count(e) - visible_lines(e)), 0);
            line_move(w, n, shift, 1);
            InvalidateRect(w->h, NULL, FALSE);
            update_bars(w);
        }
        return;
    case VK_HOME:
        move_to(w, ctrl ? 0 : line_index(e, caret_line(e)), shift);
        return;
    case VK_END:
        move_caret(w, ctrl ? e->len : line_end_at(e, line_index(e, caret_line(e))), shift, 1);
        return;
    case VK_DELETE:
        if (w->style & ES_READONLY)
            return;
        if (shift) {
            SendMessageA(w->h, WM_CUT, 0, 0);
            return;
        }
        if (!has_sel(e)) {
            int q = p + imax(multi(w) ? line_end(e->buf, e->len, p) : 0, 1);
            if (p >= e->len)
                return;
            e->anchor = imin(q, e->len);
        }
        clear_sel(w);
        return;
    case VK_INSERT:
        if (ctrl || shift)
            SendMessageA(w->h, ctrl ? WM_COPY : WM_PASTE, 0, 0);
        return;
    }
}

static void key_char(struct wnd *w, int c)
{
    struct edit *e = E(w);
    /* a program that watches the control sees these as messages */
    if (c == 3) { SendMessageA(w->h, WM_COPY, 0, 0); return; }   /* Ctrl+C */
    if (c == 1) { e->anchor = 0; move_to(w, e->len, 1); return; }   /* Ctrl+A */
    if (w->style & ES_READONLY)
        return;
    switch (c) {
    case 24: SendMessageA(w->h, WM_CUT, 0, 0); return;           /* Ctrl+X */
    case 22: SendMessageA(w->h, WM_PASTE, 0, 0); return;         /* Ctrl+V */
    case 26: SendMessageA(w->h, WM_UNDO, 0, 0); return;          /* Ctrl+Z */
    case 8:
        if (!has_sel(e)) {
            int p = e->caret;
            if (!p)
                return;
            e->anchor = p - imax(multi(w) ? end_before(e->buf, p) : 0, 1);
        }
        clear_sel(w);
        return;
    case '\r': case '\n':
        if (multi(w))
            replace_sel(w, "\r\n", 2, TYPED);
        return;
    case '\t':
        if (multi(w))
            replace_sel(w, "\t", 1, TYPED);
        return;
    }
    if ((u8)c < 32)
        return;
    if ((w->style & ES_NUMBER) && (c < '0' || c > '9')) {
        MessageBeep(0);
        return;
    }
    char s = (char)c;
    replace_sel(w, &s, 1, TYPED);
}

/* A multi-line control takes every key of a dialog, so it does itself what
 * the dialog does with Tab, Enter and Esc for others. With Ctrl, or with
 * ES_WANTRETURN for Enter, they are text. */
static int dialog_char(struct wnd *w, int c)
{
    return (c == '\t' && !(GetKeyState(VK_CONTROL) & 0x8000)) || (c == '\r' && !(w->style & ES_WANTRETURN));
}
static int dialog_key(struct wnd *w, int vk)
{
    struct wnd *d = w->parent;
    while (d && d != desktop && (d->exstyle & WS_EX_CONTROLPARENT) && d->parent && d->parent != desktop)
        d = d->parent;                      /* a page: the dialog it is in */
    if (!d || d == desktop || (vk != VK_ESCAPE && (GetKeyState(VK_CONTROL) & 0x8000)))
        return 0;
    HWND h = d->h;
    switch (vk) {
    case VK_ESCAPE:
        PostMessageA(h, WM_CLOSE, 0, 0);
        return 1;
    case VK_TAB:
        SendMessageA(h, WM_NEXTDLGCTL, (GetKeyState(VK_SHIFT) & 0x8000) != 0, FALSE);
        return 1;
    case VK_RETURN: {
        if (w->style & ES_WANTRETURN)
            return 1;
        DWORD id = (DWORD)SendMessageA(h, DM_GETDEFID, 0, 0);
        HWND b = HIWORD(id) == DC_HASDEFID ? GetDlgItem(h, LOWORD(id)) : NULL;
        if (b && IsWindowEnabled(b)) {
            SendMessageA(h, WM_NEXTDLGCTL, (WPARAM)b, TRUE);
            PostMessageA(b, WM_KEYDOWN, VK_RETURN, 0);
        }
        return 1;
    }
    }
    return 0;
}

/* the position at a point, and its line */
static int pos_at(struct wnd *w, int x, int y, int *at)
{
    struct edit *e = E(w);
    int line = 0, end = e->len;
    x -= e->fmt.left - e->left;
    if (multi(w)) {
        int row = y < e->fmt.top ? -1 : imin((y - e->fmt.top) / e->lh, visible_lines(e));
        line = imax(imin(e->top + row, line_count(e) - 1), 0);
        end = line_end_at(e, line_index(e, line));
    }
    if (at)
        *at = line;
    /* the middle of a character belongs to it here, to the next one there */
    return pos_of_col(e, line_index(e, line), end, imax(x, 0) - (multi(w) ? 1 : 0), 1);
}

/* the mouse takes the caret to a point */
static void point_at(struct wnd *w, LPARAM lp, int extend)
{
    int line, p = pos_at(w, (short)LOWORD(lp), (short)HIWORD(lp), &line);
    struct edit *e = E(w);
    if (e->words) {                         /* whole words, and always the first one */
        int back = p <= e->wa;
        p = back ? imin(word_at(e, p), e->wa) : imax(word_after(e, word_before(e, p) + 1), e->wb);
        e->anchor = back ? e->wb : e->wa;
    }
    move_caret(w, p, extend, line_of(e, p) == line + 1);
}

/* WM_VSCROLL, WM_HSCROLL and EM_SCROLL: how far the text moved, in lines or
 * pixels, with 1 in the high word; 0 if it did not */
static LRESULT scroll(struct wnd *w, int bar, int code, int pos)
{
    struct edit *e = E(w);
    int *at, max, step, page, to;
    if (!multi(w) || (bar == SB_HORZ && e->wrap))
        return 0;
    if (bar == SB_VERT) {
        at = &e->top;
        max = line_count(e) - visible_lines(e);
        step = 1;
        page = imax(visible_lines(e) - 1, 1);
    } else {
        at = &e->left;
        max = widest(e) + 1 - visible_cols(e);
        step = e->cw;
        page = imax(visible_cols(e) - e->cw, e->cw);
    }
    switch (code) {
    case SB_LINEUP: to = *at - step; break;
    case SB_LINEDOWN: to = *at + step; break;
    case SB_PAGEUP: to = *at - page; break;
    case SB_PAGEDOWN: to = *at + page; break;
    case SB_THUMBTRACK: case SB_THUMBPOSITION: to = pos; break;
    default: return 0;
    }
    int by = imax(imin(to, max), 0) - *at;
    if (!by)
        return 0;
    *at += by;
    InvalidateRect(w->h, NULL, FALSE);
    update_bars(w);
    place_caret(w);
    if (code != SB_THUMBTRACK)
        tell(w, bar == SB_VERT ? EN_VSCROLL : EN_HSCROLL);
    return MAKELONG(by, 1);
}

/* EM_LINESCROLL: characters sideways, lines down */
static void line_scroll(struct wnd *w, int cols, int lines)
{
    struct edit *e = E(w);
    HWND h = w->h;
    int lim = 0x1000000;                    /* no overflow on the way */
    if (lines)
        scroll(w, SB_VERT, SB_THUMBPOSITION, e->top + imax(imin(lines, lim), -lim));
    if (cols && W(h) && E(w))
        scroll(w, SB_HORZ, SB_THUMBPOSITION, e->left + imax(imin(cols, lim / e->cw), -lim / e->cw) * e->cw);
}

static int is_outline(struct wnd *w)                    /* is the font TrueType or a vector one? */
{
    TEXTMETRICA tm;
    HDC dc = GetDC(w->h);
    HFONT of = SelectObject(dc, ctl_font(E(w)->font));
    int r = GetTextMetricsA(dc, &tm) && (tm.tmPitchAndFamily & (TMPF_TRUETYPE | TMPF_VECTOR));
    SelectObject(dc, of);
    ReleaseDC(w->h, dc);
    return r;
}

LRESULT WINAPI edit_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    struct edit *e = E(w);
    if (!e && m != WM_NCCREATE)         /* after WM_NCDESTROY */
        return DefWindowProcA(h, m, wp, lp);
    if (e && e->given && m != WM_NCDESTROY && m != EM_SETHANDLE)   /* the old buffer may be gone at EM_SETHANDLE */
        buf_look(e);
    switch (m) {
    case WM_NCCREATE: {
        e = mem_alloc(sizeof *e);
        if (!e)
            return FALSE;
        w->ctl = e;
        e->limit = 30000;
        /* a multi-line one hides its text only after EM_SETPASSWORDCHAR */
        e->pass = (w->style & ES_PASSWORD) && !multi(w) ? '*' : 0;
        e->side = (int)(w->style & (ES_CENTER | ES_RIGHT));
        if (e->side == (ES_CENTER | ES_RIGHT))
            e->side = ES_CENTER;
        e->one = !multi(w);
        e->wrap = multi(w) && (e->side || !(w->style & (ES_AUTOHSCROLL | WS_HSCROLL)));
        /* without the sunken edge the frame is part of the client area */
        if ((w->style & WS_BORDER) && !(w->exstyle & WS_EX_CLIENTEDGE)) {
            e->border = 1;
            w->style &= ~WS_BORDER;
        }
        grow(e, 64);
        metrics(w);
        const CREATESTRUCTA *cs = (const CREATESTRUCTA *)lp;
        if (cs && cs->lpszName && !IS_INTRESOURCE(cs->lpszName))
            set_text(w, cs->lpszName);
        return TRUE;
    }
    case WM_CREATE:
        format_client(w);               /* an overlapped one hears WM_SIZE only when shown */
        /* the text it is made with is a change too, before WM_INITDIALOG */
        if (e->len && !multi(w)) {
            changed(w);
            if (W(h))
                E(w)->modified = 0;
        }
        return 0;
    case WM_NCDESTROY:
        if (e) {
            buf_free(e);
            mem_free(e->ls.p);
            mem_free(e->fresh.p);
            mem_free(e->tabs);
            no_undo(e);
            mem_free(e);
        }
        w->ctl = NULL;
        DefWindowProcA(h, WM_SETTEXT, 0, (LPARAM)"");   /* its name is not its text any more */
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        edit_paint(w, dc);
        EndPaint(h, &ps);
        if (e->late)
            place_caret(w);
        return 0;
    }
    case WM_SIZE:
        format_client(w);
        refresh(w);
        return multi(w);
    case WM_SETFOCUS:
        e->focus = 1;
        /* The parent sets the single-line edit's colours before the
         * caret is created. It can also move the focus or close us. */
        if (!multi(w) && !combo_edit(w) && IsWindowVisible(h)) {
            HDC dc = GetDC(h);
            HFONT old = SelectObject(dc, ctl_font(e->font));
            edit_colours(w, dc);
            SelectObject(dc, old);
            ReleaseDC(h, dc);
            if (W(h) != w || !e->focus)
                return 0;
        }
        CreateCaret(h, NULL, 1, e->lh);
        if (multi(w))
            ShowCaret(h);
        set_caret(w);
        if (!multi(w))
            ShowCaret(h);
        if (has_sel(e))
            InvalidateRect(h, NULL, FALSE);
        tell(w, EN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        e->focus = 0;
        DestroyCaret();
        if (has_sel(e) && !(w->style & ES_NOHIDESEL))
            InvalidateRect(h, NULL, FALSE);
        if (combo_edit(w))
            combo_edit_blur(w);
        else
            tell(w, EN_KILLFOCUS);
        return 0;
    case WM_GETDLGCODE: {
        LRESULT r = DLGC_WANTCHARS | DLGC_HASSETSEL | DLGC_WANTARROWS;
        if (multi(w)) {
            r |= DLGC_WANTALLKEYS;
            e->in_dlg |= lp != 0;
        }
        return r;
    }
    case WM_KEYDOWN:
        if (e->in_dlg && dialog_key(w, (int)wp))
            return 1;
        key_down(w, (int)wp);
        return 1;
    case WM_SYSKEYDOWN:                     /* Alt+Backspace: undo */
        if (wp != VK_BACK || !(lp & 0x20000000))
            break;
        if (!(w->style & ES_READONLY))
            SendMessageA(h, WM_UNDO, 0, 0);
        return 1;
    case WM_SYSCHAR:
        if (wp != VK_BACK)
            break;
        return 1;
    case WM_CHAR:
        if (!e->in_dlg || !dialog_char(w, (int)(u8)wp))
            key_char(w, (int)(u8)wp);
        return 1;
    case WM_LBUTTONDOWN: {
        e->words = 0;
        int line, p = pos_at(w, (short)LOWORD(lp), (short)HIWORD(lp), &line), had = e->focus;
        if (multi(w)) {                 /* the order of Windows 98 */
            SetCapture(h);
            move_caret(w, p, (wp & MK_SHIFT) != 0, line_of(e, p) > line);
            if (!had)
                SetFocus(h);
            return 0;
        }
        if (!had)
            SetFocus(h);
        if (!W(h) || !E(w))
            return 0;
        if (had)
            caret_hush(w, 1);
        SetCapture(h);
        move_to(w, p, (wp & MK_SHIFT) != 0);
        if (had)
            caret_hush(w, 0);
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        if (!multi(w))
            caret_hush(w, 1);
        SetCapture(h);
        int line, p = pos_at(w, (short)LOWORD(lp), (short)HIWORD(lp), &line);
        if (p == e->len && multi(w) && p == line_index(e, line))
            return 0;                       /* an empty last line: the selection stays */
        e->wa = word_clicked(w, p, line);
        e->wb = word_after(e, e->wa + 1);
        e->words = 1;
        e->anchor = e->wa;
        move_caret(w, e->wb, 1, line_of(e, e->wb) == line + 1);
        if (!multi(w))
            caret_hush(w, 0);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (GetCapture() == h)
            point_at(w, lp, 1);
        return 0;
    case WM_LBUTTONUP:
        e->words = 0;
        if (GetCapture() == h) {
            if (!multi(w))
                caret_hush(w, 1);
            ReleaseCapture();
            if (W(h) && E(w) && !multi(w))
                caret_hush(w, 0);
        }
        return 0;
    case WM_CONTEXTMENU:
        edit_menu(w, lp);
        return 0;
    case WM_VSCROLL: case WM_HSCROLL:
        return drawn(w, scroll(w, m == WM_VSCROLL ? SB_VERT : SB_HORZ, LOWORD(wp), HIWORD(wp)));
    case EM_SCROLL:
        return wp <= SB_PAGEDOWN ? drawn(w, scroll(w, SB_VERT, (int)wp, 0)) : 0;
    case EM_GETTHUMB:
        return (w->style & WS_VSCROLL) ? e->top : 0;
    case WM_SETTEXT:
        set_text(w, (const char *)lp);
        /* A single-line edit reports the new text like typing does; a
         * multiline one stays quiet. */
        if (W(h) == w && E(w) && !multi(w) && !combo_edit_quiet(w)) {
            E(w)->modified = 1;
            if (tell_changed(w))
                E(w)->modified = 0;
        }
        return TRUE;
    case WM_GETTEXT: {
        if (!wp || !lp)
            return 0;
        int n = imin(e->len, (int)wp - 1);
        memcpy((char *)lp, e->buf, (unsigned)n);
        ((char *)lp)[n] = 0;
        return n;
    }
    case WM_GETTEXTLENGTH:
        return e->len;
    case WM_SETFONT:
        e->font = (HFONT)wp;
        metrics(w);
        format_client(w);
        if (is_outline(w))
            set_margins(w, EC_LEFTMARGIN | EC_RIGHTMARGIN, EC_USEFONTINFO, EC_USEFONTINFO);
        if (e->focus) {
            CreateCaret(h, NULL, 1, e->lh);
            ShowCaret(h);
        }
        refresh_lines(w, 0, lp ? -1 : 0);
        return 0;
    case WM_GETFONT:
        return (LRESULT)e->font;
    case WM_ENABLE:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_CUT: cut_sel(w); return 0;
    case WM_COPY: return copy_sel(w);
    case WM_PASTE: paste(w); return 1;
    case WM_CLEAR: clear_sel(w); return 0;
    case EM_GETSEL:
        if (wp) *(DWORD *)wp = (DWORD)sel_lo(e);
        if (lp) *(DWORD *)lp = (DWORD)sel_hi(e);
        return MAKELONG(sel_lo(e), sel_hi(e));
    case EM_SETSEL: {
        int a = (int)wp, b = (int)lp, had_sel = has_sel(e);
        if (a < 0) a = b = sel_hi(e);
        if (b < 0 || b > e->len) b = e->len;
        if (a > e->len) a = e->len;
        e->anchor = a;
        e->caret = b;
        e->tail = 0;
        if (!multi(w))                      /* a multi-line one waits for EM_SCROLLCARET */
            show_sel_moved(w, had_sel);
        else {
            if (had_sel || a != b)
                InvalidateRect(h, NULL, FALSE);
            place_caret(w);
        }
        if (had_sel && !a && !b && !e->focus && combo_edit(w))
            UpdateWindow(h);
        return 1;
    }
    case EM_REPLACESEL: {
        const char *s = lp ? (const char *)lp : "";
        no_undo(e);
        replace_sel(w, s, (int)strlen(s), wp ? BLOCK : BLOCK_NO_UNDO);
        return IsWindow(h) ? drawn(w, 1) : 1;
    }
    case EM_GETLINECOUNT:
        return multi(w) ? line_count(e) : 1;
    case EM_LINEINDEX:
        if (!multi(w)) return 0;
        return (int)wp < 0 ? line_index(e, caret_line(e)) : line_index(e, (int)wp);
    case EM_LINELENGTH: {
        if (!multi(w))
            return e->len;
        if ((int)wp < 0)                    /* what is not selected in the lines of the selection */
            return sel_lo(e) - line_start_at(e, sel_lo(e)) + line_end_at(e, sel_hi(e)) - sel_hi(e);
        int s = line_start_at(e, imin((int)wp, e->len));
        return line_end_at(e, s) - s;
    }
    case EM_LINEFROMCHAR:
        return multi(w) ? line_of(e, (int)wp < 0 ? sel_lo(e) : (int)wp) : 0;
    case EM_GETLINE: {
        int s = multi(w) ? line_index(e, (int)wp) : 0;
        if (s < 0 || !lp) return 0;
        int n = imin(multi(w) ? line_end_at(e, s) - s : e->len, *(WORD *)lp);
        memcpy((char *)lp, e->buf + s, (unsigned)n);
        return n;
    }
    case EM_LIMITTEXT:
        /* a limit past 64K is SE's no more, but a program that asks for one gets it */
        if (multi(w))
            e->limit = !wp ? 65535 : wp > 0x7FFFFFFE ? 0x7FFFFFFE : (int)wp;
        else
            e->limit = !wp || wp > 32766 ? 32766 : (int)wp;
        return 1;
    case EM_GETLIMITTEXT:
        return e->limit;
    case EM_GETMODIFY:
        return e->modified;
    case EM_SETMODIFY:
        e->modified = wp != 0;
        return 0;
    case EM_SETREADONLY:
        if (wp) w->style |= ES_READONLY;
        else w->style &= ~ES_READONLY;
        InvalidateRect(h, NULL, FALSE);
        return TRUE;
    case EM_SCROLLCARET:
        if (show_caret_pos(w)) {
            InvalidateRect(h, NULL, FALSE);
            update_bars(w);
        }
        place_caret(w);
        return drawn(w, multi(w));
    case EM_GETFIRSTVISIBLELINE: {
        if (multi(w))
            return e->top;
        int p = 0;
        for (int x = 0; p < e->len && x < e->left; p++)
            x = next_x(e, x, e->buf[p]);
        return p;
    }
    case EM_LINESCROLL:
        if (!multi(w)) return FALSE;
        line_scroll(w, (int)wp, (int)lp);
        return drawn(w, TRUE);
    case EM_GETHANDLE:                  /* multiline only, as Windows */
        if (!multi(w) || (!e->given && !buf_new(e, e->cap, 1)))
            return 0;
        return (LRESULT)e->buf;
    case EM_SETHANDLE:
        if (multi(w))
            set_handle(w, (HLOCAL)wp);
        return multi(w);
    case EM_SETPASSWORDCHAR:
        e->pass = (char)wp;
        if (e->pass) w->style |= ES_PASSWORD;
        else w->style &= ~ES_PASSWORD;
        forget_lines(e);
        InvalidateRect(h, NULL, FALSE);
        place_caret(w);
        return 0;
    case EM_GETPASSWORDCHAR:
        return (u8)e->pass;
    case EM_GETRECT:
        *(RECT *)lp = e->fmt;
        return 0;
    case EM_SETRECT: case EM_SETRECTNP:
        if (!multi(w))
            return 0;
        if (lp)
            set_format(w, *(const RECT *)lp, 0);
        else
            format_client(w);
        refresh_lines(w, 0, m == EM_SETRECT ? -1 : 0);
        return 1;
    case EM_SETMARGINS:
        set_margins(w, (int)wp, LOWORD(lp), HIWORD(lp));
        refresh(w);
        return 0;
    case EM_GETMARGINS:
        return MAKELONG(e->ml, e->mr);
    case EM_SETWORDBREAKPROC:               /* the lines are broken again after the next change */
        e->word_proc = (EDITWORDBREAKPROCA)lp;
        return 0;
    case EM_GETWORDBREAKPROC:
        return (LRESULT)e->word_proc;
    case EM_SETTABSTOPS:
        if (!multi(w) || !set_tabs(e, (int)wp, (const int *)lp))
            return 0;
        place_caret(w);                     /* the program has it drawn again */
        return 1;
    case EM_FMTLINES:
        if (!multi(w))
            return 0;
        format_lines(w, wp != 0);
        return wp != 0;
    case EM_CANUNDO:
        return can_undo(e);
    case EM_UNDO: case WM_UNDO:
        return undo(w);
    case EM_EMPTYUNDOBUFFER:
        no_undo(e);
        return 0;
    case EM_POSFROMCHAR: {
        int p = (int)wp;
        if (p < 0 || p >= e->len)
            return -1;
        int x = e->fmt.left + col_of(e, p) - e->left;
        return MAKELONG(x, multi(w) ? e->fmt.top + (line_of(e, p) - e->top) * e->lh : 0);
    }
    case EM_CHARFROMPOS: {
        RECT r;
        POINT pt = { (short)LOWORD(lp), (short)HIWORD(lp) };
        int line;
        GetClientRect(h, &r);
        if (!PtInRect(&r, pt))
            return -1;
        int p = pos_at(w, pt.x, pt.y, &line);
        return MAKELONG(p, line);
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}
