/* USER32.DLL for win98rw: the EDIT control, single-line and multi-line.
 * Lines end at '\n' ("\r\n" is kept in the text, as Windows does). A
 * multi-line control without ES_AUTOHSCROLL and WS_HSCROLL breaks long
 * lines after a blank, or inside a word wider than the control; with
 * either style they scroll sideways. Positions across a
 * line are in pixels, from the font's character widths (proportional faces
 * too); tabs stop every 8 average characters.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

struct lines { int *p, n, cap; };

struct edit {
    char *buf;
    int len, cap, limit;
    int caret, anchor;              /* selection: between anchor and caret */
    int top, left;                  /* first visible line, pixels scrolled sideways */
    HFONT font;
    int cw, lh;                     /* average character width, line height */
    u8 wid[256];                    /* the width of each character */
    int modified, focus;
    int given;                      /* the program knows the buffer (EM_GETHANDLE) */
    char pass;
    int wrap, width;                /* breaks long lines; the text's width in pixels */
    struct lines ls;                /* where the lines start; n 0: to be found again */
    struct lines fresh;             /* lines_changed: the lines found again */
};

static struct edit *E(struct wnd *w) { return (struct edit *)w->ctl; }
static int multi(struct wnd *w) { return (w->style & ES_MULTILINE) != 0; }
static int sel_lo(struct edit *e) { return imin(e->caret, e->anchor); }
static int sel_hi(struct edit *e) { return imax(e->caret, e->anchor); }

/* ------------------------------------------------------------------ lines */

/* x of the next character, in pixels, with tabs expanded */
static int ch_w(struct edit *e, char c) { return e->wid[(u8)(e->pass ? e->pass : c)]; }
static int next_x(struct edit *e, int x, char c)
{
    int tw = 8 * e->cw;
    return c == '\t' && !e->pass ? (x / tw + 1) * tw : x + ch_w(e, c);
}

static int no_lines[1];             /* one line: no memory for the table */

static int add_line(struct lines *t, int start)
{
    if (t->n == t->cap) {
        int cap = t->cap ? t->cap * 2 : 16;
        int *n = mem_alloc((unsigned)cap * sizeof *n);
        if (!n)
            return 0;
        if (t->p)
            memcpy(n, t->p, (unsigned)t->n * sizeof *n);
        mem_free(t->p);
        t->p = n;
        t->cap = cap;
    }
    t->p[t->n++] = start;
    return 1;
}

/* where the line after the one at start begins, -1 if that is the last.
 * Only the text from start on counts, so a line that starts at the same
 * character as before an edit further up is followed by the same lines. */
static int next_line(struct edit *e, int start)
{
    const char *s = e->buf;
    int len = e->len, width = e->width, brk = start, x = 0;
    if (!e->wrap || width <= 0) {
        for (int i = start; i < len; i++)
            if (s[i] == '\n')
                return i + 1;
        return -1;
    }
    for (int i = start; i < len; i++) {
        u8 c = (u8)s[i];
        if (c > ' ') {
            x += ch_w(e, (char)c);
        } else if (c == '\n') {
            return i + 1;
        } else if (c == '\r') {
            continue;
        } else {
            x = next_x(e, x, (char)c);
            if (c == ' ' || c == '\t') {
                /* one blank may hang over the edge after a word, and then
                 * the line ends, unless the text or the paragraph does */
                if (x > width && i > start) {
                    if (s[i - 1] == ' ' || s[i - 1] == '\t')
                        return i;
                    if (i + 1 < len && s[i + 1] != '\r')
                        return i + 1;
                }
                brk = i + 1;
                continue;
            }
        }
        if (x > width && i > start)
            return brk > start ? brk : i;       /* a word wider than the control breaks inside */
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
    for (int k = 0; k < 2 && first && e->buf[t->p[first] - 1] != '\n'; k++)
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
    if (end < 0)
        end = e->len;
    else if (e->buf[end - 1] == '\n')
        end--;
    else
        return end;
    if (end > 0 && e->buf[end - 1] == '\r')
        end--;
    return end;
}
/* the last place of the caret in the line holding pos: the end of a
 * broken line is the start of the next one, so it stays before the blank */
static int line_last_at(struct edit *e, int pos)
{
    int start = line_start_at(e, pos), end = line_end_at(e, pos);
    return end > start && end == line_index(e, line_of(e, pos) + 1) ? end - 1 : end;
}

/* x of a position in its line, in pixels */
static int col_of(struct edit *e, int pos)
{
    int x = 0;
    for (int i = line_start_at(e, pos); i < pos; i++)
        x = next_x(e, x, e->buf[i]);
    return x;
}
/* the position in the line at start that holds pixel x; with half, x past
 * the middle of a character gives the position after it */
static int pos_of_col(struct edit *e, int start, int x, int half)
{
    int end = line_last_at(e, start), c = 0, i = start;
    for (; i < end; i++) {
        int n = next_x(e, c, e->buf[i]);
        if (x < (half ? (c + n) / 2 : n))
            break;
        c = n;
    }
    return i;
}

/* ---------------------------------------------------------------- display */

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
    e->ls.n = 0;
}

static void text_rect(struct wnd *w, RECT *r)
{
    GetClientRect(w->h, r);
    r->left += 1;
    if (!multi(w)) {
        struct edit *e = E(w);
        int h = r->bottom - r->top;
        if (h > e->lh)
            r->top += (h - e->lh) / 2;
        r->bottom = r->top + e->lh;
    }
}

static int visible_lines(struct wnd *w)
{
    RECT r;
    text_rect(w, &r);
    return imax((r.bottom - r.top) / E(w)->lh, 1);
}
static int visible_cols(struct wnd *w)
{
    RECT r;
    text_rect(w, &r);
    return imax(r.right - r.left, 1);
}

/* the width the lines are broken at */
static void set_width(struct wnd *w)
{
    struct edit *e = E(w);
    RECT r;
    GetClientRect(w->h, &r);
    int n = imax(r.right - r.left - 2, 0);
    if (n != e->width) {
        e->width = n;
        if (e->wrap)
            e->ls.n = 0;
    }
}

static void update_bars(struct wnd *w)
{
    struct edit *e = E(w);
    if (w->style & WS_VSCROLL) {
        SCROLLINFO si = { sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0, line_count(e) - 1, (UINT)visible_lines(w), e->top, 0 };
        SetScrollInfo(w->h, SB_VERT, &si, TRUE);
    }
    if (w->style & WS_HSCROLL) {
        SCROLLINFO si = { sizeof si, SIF_RANGE | SIF_PAGE | SIF_POS | SIF_DISABLENOSCROLL, 0, 1023, (UINT)(visible_cols(w) / e->cw), e->left / e->cw, 0 };
        SetScrollInfo(w->h, SB_HORZ, &si, TRUE);
    }
}

static void place_caret(struct wnd *w)
{
    struct edit *e = E(w);
    if (!e->focus)
        return;
    RECT r;
    text_rect(w, &r);
    int line = multi(w) ? line_of(e, e->caret) : 0;
    SetCaretPos(r.left + col_of(e, e->caret) - e->left, r.top + (line - e->top) * e->lh);
}

/* scroll so the caret is visible; 1 if anything moved */
static int show_caret_pos(struct wnd *w)
{
    struct edit *e = E(w);
    int ot = e->top, ol = e->left;
    int col = col_of(e, e->caret), vc = visible_cols(w);
    if (e->wrap)
        e->left = 0;
    else if (col < e->left)
        e->left = imax(col - (multi(w) ? 0 : vc / 4), 0);
    else if (col >= e->left + vc)
        e->left = col - vc + 1 + (multi(w) ? 0 : vc / 4);
    if (multi(w)) {
        int line = line_of(e, e->caret), vl = visible_lines(w);
        if (line < e->top) e->top = line;
        else if (line >= e->top + vl) e->top = line - vl + 1;
    } else
        e->top = 0;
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
        int bottom = r.bottom, vl = bottom / e->lh + 1;
        if (last >= 0 && last - e->top < vl)
            r.bottom = imin(bottom, imax(last - e->top, 0) * e->lh);
        r.top = imin(bottom, imin(imax(first - e->top, 0), vl) * e->lh);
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

static void edit_paint(struct wnd *w, HDC dc)
{
    struct edit *e = E(w);
    RECT cr, tr, box;
    GetClientRect(w->h, &cr);
    if (GetClipBox(dc, &box) == ERROR)
        box = cr;
    HFONT of = SelectObject(dc, ctl_font(e->font));
    int ro = (w->style & (ES_READONLY | WS_DISABLED)) != 0;
    HWND p = w->parent && w->parent != desktop ? w->parent->h : w->h;
    UINT cm = ro ? WM_CTLCOLORSTATIC : WM_CTLCOLOREDIT;
    HBRUSH bg = (HBRUSH)SendMessageA(p, cm, (WPARAM)dc, (LPARAM)w->h);
    if (!bg)
        bg = (HBRUSH)DefWindowProcA(w->h, cm, (WPARAM)dc, (LPARAM)w->h);
    if (w->style & WS_DISABLED)
        SetTextColor(dc, syscolor(COLOR_GRAYTEXT));
    COLORREF fg = GetTextColor(dc), bk = GetBkColor(dc);
    FillRect(dc, &cr, bg);
    text_rect(w, &tr);
    IntersectClipRect(dc, tr.left, cr.top, tr.right, cr.bottom);
    SetBkMode(dc, OPAQUE);
    int lo = sel_lo(e), hi = sel_hi(e);
    int show_sel = lo != hi && (e->focus || (w->style & ES_NOHIDESEL));
    int nl = multi(w) ? visible_lines(w) : 1;     /* a line cut by the bottom edge is not drawn */
    for (int l = 0; l < nl; l++) {
        int y = tr.top + l * e->lh;
        if (y >= box.bottom || y + e->lh <= box.top)
            continue;
        int start = multi(w) ? line_index(e, e->top + l) : 0;
        if (start < 0)
            break;
        int end = line_end_at(e, start);
        int x0 = tr.left - e->left;
        /* three runs: before, inside and after the selection */
        int cuts[4] = { start, imax(imin(lo, end), start), imax(imin(hi, end), start), end };
        for (int k = 0; k < 3; k++) {
            int a = cuts[k], b = cuts[k + 1];
            if (b <= a)
                continue;
            int sel = k == 1 && show_sel;
            SetTextColor(dc, sel ? syscolor(COLOR_HIGHLIGHTTEXT) : fg);
            SetBkColor(dc, sel ? syscolor(COLOR_HIGHLIGHT) : bk);
            paint_run(dc, e, x0, x0 + col_of(e, a), y, e->buf + a, b - a);
        }
    }
    SelectObject(dc, of);
}

/* ---------------------------------------------------------------- editing */

static void changed(struct wnd *w)
{
    struct edit *e = E(w);
    e->modified = 1;
    HWND h = w->h;
    notify_parent(w, EN_UPDATE);
    if (W(h))
        notify_parent(w, EN_CHANGE);
}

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
    e->ls.n = 0;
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
    e->caret = e->anchor = e->top = e->left = e->modified = 0;
    refresh(w);
}

static void cut_range(struct edit *e, int a, int b)
{
    if (b <= a)
        return;
    memmove(e->buf + a, e->buf + b, (unsigned)(e->len - b + 1));
    e->len -= b - a;
}

/* replace the selection with s; returns 0 when the limit stops it */
static int replace_sel(struct wnd *w, const char *s, int n, int notify)
{
    struct edit *e = E(w);
    if (n < 0)
        n = (int)strlen(s);
    if (!multi(w))
        for (int i = 0; i < n; i++)
            if (s[i] == '\r' || s[i] == '\n') { n = i; break; }
    int lo = sel_lo(e), hi = sel_hi(e);
    int room = e->limit - (e->len - (hi - lo));
    int full = n > room;
    if (full)
        n = imax(room, 0);
    if (!n && lo == hi) {
        if (full && notify)
            notify_parent(w, EN_MAXTEXT);
        return 0;
    }
    if (!grow(e, e->len - (hi - lo) + n))
        return 0;
    cut_range(e, lo, hi);
    memmove(e->buf + lo + n, e->buf + lo, (unsigned)(e->len - lo + 1));
    memcpy(e->buf + lo, s, (unsigned)n);
    if (w->style & (ES_UPPERCASE | ES_LOWERCASE))
        for (int i = lo; i < lo + n; i++) {
            char c = e->buf[i];
            if ((w->style & ES_UPPERCASE) && c >= 'a' && c <= 'z') e->buf[i] = (char)(c - 32);
            if ((w->style & ES_LOWERCASE) && c >= 'A' && c <= 'Z') e->buf[i] = (char)(c + 32);
        }
    e->len += n;
    int from, to;
    lines_changed(e, lo, hi, n, &from, &to);
    e->caret = e->anchor = lo + n;
    refresh_lines(w, from, to);
    if (notify)
        changed(w);
    if (full && notify && W(w->h))
        notify_parent(w, EN_MAXTEXT);
    return 1;
}

static void set_text(struct wnd *w, const char *s)
{
    struct edit *e = E(w);
    e->len = e->ls.n = 0;
    if (e->buf) e->buf[0] = 0;
    e->caret = e->anchor = 0;
    e->top = e->left = 0;
    int limit = e->limit;           /* EM_LIMITTEXT is for what the user types */
    e->limit = 0x7FFFFFFE;
    if (s && *s)
        replace_sel(w, s, -1, 0);
    e->limit = limit;
    e->caret = e->anchor = 0;
    e->modified = 0;
    refresh(w);
}

static void copy_sel(struct wnd *w)
{
    struct edit *e = E(w);
    int lo = sel_lo(e), hi = sel_hi(e);
    if (lo == hi || e->pass)
        return;
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)(hi - lo + 1));
    if (!g)
        return;
    char *p = GlobalLock(g);
    memcpy(p, e->buf + lo, (unsigned)(hi - lo));
    p[hi - lo] = 0;
    GlobalUnlock(g);
    if (OpenClipboard(w->h)) {
        EmptyClipboard();
        SetClipboardData(CF_TEXT, g);
        CloseClipboard();
    } else
        GlobalFree(g);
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
        replace_sel(w, p, -1, 1);
        GlobalUnlock(g);
    }
    CloseClipboard();
}

static void clear_sel(struct wnd *w)
{
    struct edit *e = E(w);
    if (sel_lo(e) != sel_hi(e) && !(w->style & ES_READONLY))
        replace_sel(w, "", 0, 1);
}

static void move_to(struct wnd *w, int pos, int extend)
{
    struct edit *e = E(w);
    int olo = sel_lo(e), ohi = sel_hi(e);
    e->caret = imax(imin(pos, e->len), 0);
    /* never leave the caret between '\r' and '\n' */
    if (e->caret > 0 && e->caret < e->len && e->buf[e->caret - 1] == '\r' && e->buf[e->caret] == '\n')
        e->caret += pos < olo ? -1 : 1;
    if (!extend)
        e->anchor = e->caret;
    if (show_caret_pos(w) || olo != ohi || sel_lo(e) != sel_hi(e)) {
        InvalidateRect(w->h, NULL, FALSE);
        update_bars(w);
    }
    place_caret(w);
}

static int is_word(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || (u8)c >= 0xC0; }

static int word_left(struct edit *e, int p)
{
    while (p > 0 && !is_word(e->buf[p - 1])) p--;
    while (p > 0 && is_word(e->buf[p - 1])) p--;
    return p;
}
static int word_right(struct edit *e, int p)
{
    while (p < e->len && is_word(e->buf[p])) p++;
    while (p < e->len && !is_word(e->buf[p]) && e->buf[p] != '\r' && e->buf[p] != '\n') p++;
    return p;
}

static int line_move(struct wnd *w, int pos, int lines)
{
    struct edit *e = E(w);
    int col = col_of(e, pos);
    int target = imax(imin(line_of(e, pos) + lines, line_count(e) - 1), 0);
    return pos_of_col(e, line_index(e, target), col, 0);
}

static void key_down(struct wnd *w, int vk)
{
    struct edit *e = E(w);
    int shift = (GetKeyState(VK_SHIFT) & 0x80) != 0, ctrl = (GetKeyState(VK_CONTROL) & 0x80) != 0;
    int p = e->caret;
    switch (vk) {
    case VK_LEFT:
        if (!shift && sel_lo(e) != sel_hi(e) && !ctrl) { move_to(w, sel_lo(e), 0); return; }
        p = ctrl ? word_left(e, p) : p - 1;
        if (p > 0 && e->buf[p] == '\n' && e->buf[p - 1] == '\r') p--;
        move_to(w, p, shift);
        return;
    case VK_RIGHT:
        if (!shift && sel_lo(e) != sel_hi(e) && !ctrl) { move_to(w, sel_hi(e), 0); return; }
        if (ctrl) p = word_right(e, p);
        else if (p < e->len && e->buf[p] == '\r' && p + 1 < e->len && e->buf[p + 1] == '\n') p += 2;
        else p++;
        move_to(w, p, shift);
        return;
    case VK_UP: case VK_DOWN:
        if (!multi(w))
            return;
        move_to(w, line_move(w, p, vk == VK_UP ? -1 : 1), shift);
        return;
    case VK_PRIOR: case VK_NEXT:
        if (!multi(w))
            return;
        {
            int n = imax(visible_lines(w) - 1, 1) * (vk == VK_PRIOR ? -1 : 1);
            e->top = imax(imin(e->top + n, line_count(e) - 1), 0);
            move_to(w, line_move(w, p, n), shift);
            InvalidateRect(w->h, NULL, FALSE);
            update_bars(w);
        }
        return;
    case VK_HOME:
        move_to(w, ctrl ? 0 : line_start_at(e, p), shift);
        return;
    case VK_END:
        move_to(w, ctrl ? e->len : line_last_at(e, p), shift);
        return;
    case VK_DELETE:
        if (w->style & ES_READONLY)
            return;
        if (shift) {
            copy_sel(w);
            clear_sel(w);
            return;
        }
        if (sel_lo(e) == sel_hi(e)) {
            int q = p < e->len && e->buf[p] == '\r' && p + 1 < e->len && e->buf[p + 1] == '\n' ? p + 2 : p + 1;
            if (p >= e->len)
                return;
            e->anchor = imin(q, e->len);
        }
        clear_sel(w);
        return;
    case VK_INSERT:
        if (ctrl) copy_sel(w);
        else if (shift) paste(w);
        return;
    }
}

static void key_char(struct wnd *w, int c)
{
    struct edit *e = E(w);
    if (c == 3) { copy_sel(w); return; }                        /* Ctrl+C */
    if (c == 1) { e->anchor = 0; move_to(w, e->len, 1); return; }   /* Ctrl+A */
    if (w->style & ES_READONLY)
        return;
    switch (c) {
    case 24: copy_sel(w); clear_sel(w); return;                  /* Ctrl+X */
    case 22: paste(w); return;                                   /* Ctrl+V */
    case 8:
        if (sel_lo(e) == sel_hi(e)) {
            int p = e->caret;
            if (!p)
                return;
            e->anchor = p > 1 && e->buf[p - 1] == '\n' && e->buf[p - 2] == '\r' ? p - 2 : p - 1;
        }
        clear_sel(w);
        return;
    case '\r':
        if (multi(w))
            replace_sel(w, "\r\n", 2, 1);
        return;
    case '\t':
        if (multi(w))
            replace_sel(w, "\t", 1, 1);
        return;
    }
    if ((u8)c < 32)
        return;
    if ((w->style & ES_NUMBER) && (c < '0' || c > '9')) {
        MessageBeep(0);
        return;
    }
    char s = (char)c;
    replace_sel(w, &s, 1, 1);
}

static int pos_at(struct wnd *w, int x, int y)
{
    struct edit *e = E(w);
    RECT r;
    text_rect(w, &r);
    int line = multi(w) ? e->top + (y < r.top ? -1 : (y - r.top) / e->lh) : 0;
    line = imax(imin(line, line_count(e) - 1), 0);
    int start = line_index(e, line);
    return pos_of_col(e, start, imax(e->left + x - r.left, 0), 1);
}

static void scroll(struct wnd *w, int bar, int code, int pos)
{
    struct edit *e = E(w);
    if (bar == SB_VERT) {
        int vl = visible_lines(w), t = e->top;
        switch (code) {
        case SB_LINEUP: t--; break;
        case SB_LINEDOWN: t++; break;
        case SB_PAGEUP: t -= vl; break;
        case SB_PAGEDOWN: t += vl; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: t = pos; break;
        case SB_TOP: t = 0; break;
        case SB_BOTTOM: t = line_count(e); break;
        default: return;
        }
        t = imax(imin(t, line_count(e) - vl), 0);
        if (t == e->top)
            return;
        e->top = t;
    } else {
        if (e->wrap)
            return;
        int vc = visible_cols(w), l = e->left;
        switch (code) {
        case SB_LINEUP: l -= e->cw; break;
        case SB_LINEDOWN: l += e->cw; break;
        case SB_PAGEUP: l -= vc; break;
        case SB_PAGEDOWN: l += vc; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: l = pos * e->cw; break;
        default: return;
        }
        l = imax(imin(l, 1023 * e->cw), 0);
        if (l == e->left)
            return;
        e->left = l;
    }
    InvalidateRect(w->h, NULL, FALSE);
    update_bars(w);
    place_caret(w);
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
        e->limit = multi(w) ? 0x7FFFFFFE : 30000;
        e->pass = (w->style & ES_PASSWORD) ? '*' : 0;
        e->wrap = multi(w) && !(w->style & (ES_AUTOHSCROLL | WS_HSCROLL));
        set_width(w);
        grow(e, 64);
        metrics(w);
        const CREATESTRUCTA *cs = (const CREATESTRUCTA *)lp;
        if (cs && cs->lpszName && !IS_INTRESOURCE(cs->lpszName))
            set_text(w, cs->lpszName);
        return TRUE;
    }
    case WM_CREATE:                     /* the text it is made with is a change too, before WM_INITDIALOG */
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
            mem_free(e);
        }
        w->ctl = NULL;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        edit_paint(w, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        set_width(w);
        e->top = imin(e->top, line_count(e) - 1);
        show_caret_pos(w);
        update_bars(w);
        InvalidateRect(h, NULL, FALSE);
        place_caret(w);
        return 0;
    case WM_SETFOCUS:
        e->focus = 1;
        CreateCaret(h, NULL, 1, e->lh);
        place_caret(w);
        ShowCaret(h);
        if (sel_lo(e) != sel_hi(e))
            InvalidateRect(h, NULL, FALSE);
        notify_parent(w, EN_SETFOCUS);
        return 0;
    case WM_KILLFOCUS:
        e->focus = 0;
        DestroyCaret();
        if (sel_lo(e) != sel_hi(e) && !(w->style & ES_NOHIDESEL))
            InvalidateRect(h, NULL, FALSE);
        notify_parent(w, EN_KILLFOCUS);
        return 0;
    case WM_GETDLGCODE: {
        LRESULT r = DLGC_WANTCHARS | DLGC_HASSETSEL | DLGC_WANTARROWS;
        if (multi(w))
            r |= DLGC_WANTALLKEYS;
        return r;
    }
    case WM_KEYDOWN:
        key_down(w, (int)wp);
        return 0;
    case WM_CHAR:
        key_char(w, (int)(u8)wp);
        return 0;
    case WM_LBUTTONDOWN: {
        if (!e->focus)
            SetFocus(h);
        int p = pos_at(w, (short)LOWORD(lp), (short)HIWORD(lp));
        move_to(w, p, (wp & MK_SHIFT) != 0);
        SetCapture(h);
        return 0;
    }
    case WM_LBUTTONDBLCLK: {
        int p = pos_at(w, (short)LOWORD(lp), (short)HIWORD(lp));
        int a = p, b = p;
        while (a > 0 && is_word(e->buf[a - 1])) a--;
        while (b < e->len && is_word(e->buf[b])) b++;
        e->anchor = a;
        move_to(w, b, 1);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (GetCapture() == h)
            move_to(w, pos_at(w, (short)LOWORD(lp), (short)HIWORD(lp)), 1);
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_VSCROLL: case WM_HSCROLL:
        scroll(w, m == WM_VSCROLL ? SB_VERT : SB_HORZ, LOWORD(wp), (short)HIWORD(wp));
        return 0;
    case WM_SETTEXT:
        set_text(w, (const char *)lp);
        /* A single-line edit reports the new text like typing does; a
         * multiline one stays quiet. */
        if (!multi(w)) {
            changed(w);
            if (W(h))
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
        if (e->focus) {
            CreateCaret(h, NULL, 1, e->lh);
            ShowCaret(h);
        }
        if (lp)
            refresh(w);
        return 0;
    case WM_GETFONT:
        return (LRESULT)e->font;
    case WM_ENABLE:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_CUT: copy_sel(w); clear_sel(w); return 0;
    case WM_COPY: copy_sel(w); return 0;
    case WM_PASTE: paste(w); return 0;
    case WM_CLEAR: clear_sel(w); return 0;
    case EM_GETSEL:
        if (wp) *(DWORD *)wp = (DWORD)sel_lo(e);
        if (lp) *(DWORD *)lp = (DWORD)sel_hi(e);
        return MAKELONG(sel_lo(e), sel_hi(e));
    case EM_SETSEL: {
        int a = (int)wp, b = (int)lp;
        if (a < 0) { a = b = e->caret; }
        if (b < 0 || b > e->len) b = e->len;
        if (a > e->len) a = e->len;
        e->anchor = a;
        move_to(w, b, 1);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    }
    case EM_REPLACESEL:
        replace_sel(w, lp ? (const char *)lp : "", -1, 1);
        return 0;
    case EM_GETLINECOUNT:
        return multi(w) ? line_count(e) : 1;
    case EM_LINEINDEX:
        if ((int)wp < 0) return line_start_at(e, e->caret);
        return multi(w) ? line_index(e, (int)wp) : (wp ? -1 : 0);
    case EM_LINELENGTH: {
        int p = (int)wp < 0 ? e->caret : imin((int)wp, e->len);
        int s = line_start_at(e, p);
        return line_end_at(e, s) - s;
    }
    case EM_LINEFROMCHAR:
        return line_of(e, (int)wp < 0 ? e->caret : (int)wp);
    case EM_GETLINE: {
        int s = multi(w) ? line_index(e, (int)wp) : 0;
        if (s < 0 || !lp) return 0;
        int n = imin(line_end_at(e, s) - s, *(WORD *)lp);
        memcpy((char *)lp, e->buf + s, (unsigned)n);
        return n;
    }
    case EM_LIMITTEXT:
        e->limit = wp ? (int)wp : (multi(w) ? 0x7FFFFFFE : 0x7FFFFFFE);
        return 0;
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
        refresh(w);
        return TRUE;
    case EM_GETFIRSTVISIBLELINE:
        return multi(w) ? e->top : pos_of_col(e, 0, e->left, 0);
    case EM_LINESCROLL:
        if (!multi(w)) return FALSE;
        if (!e->wrap)
            e->left = imax(e->left + (int)wp * e->cw, 0);
        e->top = imax(imin(e->top + (int)lp, line_count(e) - 1), 0);
        InvalidateRect(h, NULL, FALSE);
        update_bars(w);
        place_caret(w);
        return TRUE;
    case EM_GETHANDLE:                  /* multiline only, as Windows */
        if (!multi(w) || (!e->given && !buf_new(e, e->cap, 1)))
            return 0;
        return (LRESULT)e->buf;
    case EM_SETHANDLE:
        if (multi(w))
            set_handle(w, (HLOCAL)wp);
        return 0;
    case EM_SETPASSWORDCHAR:
        e->pass = (char)wp;
        e->ls.n = 0;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case EM_GETPASSWORDCHAR:
        return (u8)e->pass;
    case EM_GETRECT: {
        text_rect(w, (RECT *)lp);
        return 0;
    }
    case EM_CANUNDO: case EM_UNDO:
        return 0;
    case EM_EMPTYUNDOBUFFER: case EM_SETMARGINS: case EM_SETRECT: case EM_SETRECTNP: case EM_FMTLINES:
        return 0;
    case EM_GETMARGINS:
        return MAKELONG(1, 1);
    case EM_POSFROMCHAR: {
        RECT r;
        text_rect(w, &r);
        int p = imin((int)wp, e->len);
        int line = multi(w) ? line_of(e, p) : 0;
        return MAKELONG(r.left + col_of(e, p) - e->left, r.top + (line - e->top) * e->lh);
    }
    case EM_CHARFROMPOS: {
        int p = pos_at(w, (short)LOWORD(lp), (short)HIWORD(lp));
        return MAKELONG(p, line_of(e, p));
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}
