/* COMCTL32.DLL for win98rw: the tab control (SysTabControl32).
 *
 * Items with text, an image and an lParam (plus TCM_SETITEMEXTRA bytes
 * we keep in the lParam slot). Tabs sit in one row along the top, or with
 * TCS_BOTTOM along the bottom; when they do not fit, an up-down control
 * scrolls them. With TCS_MULTILINE they wrap into rows, with TCS_VERTICAL
 * into columns at the left or right, and the row with the selection moves
 * next to the display area. TCS_BUTTONS draws push buttons instead of tabs.
 * Sizes, rows and scrolling follow Windows 98 SE, whose rules are in
 * docs/cleanroom/tabs.md.
 * Selecting sends TCN_SELCHANGING (non-zero refuses) then TCN_SELCHANGE:
 * a tab is selected as the mouse button goes down, a button as it comes up
 * over it. The arrow keys, Home and End move a tab control's selection, and
 * with TCS_BUTTONS the focus, which the space bar then selects.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

struct item {
    char *text;
    int image;
    int w;              /* its length: the width of a tab at the top */
    int extra;          /* the part of it that only fills the row */
    int slot;           /* the place of its row, 0 the farthest from the page */
    LPARAM lp;          /* the TCM_SETITEMEXTRA bytes when they fit */
    unsigned char *ext; /* ... or here when there are more */
    DWORD state;
    RECT r;             /* laid out, in client coordinates */
    int row;
};
/* Windows 98 makes rows when they are asked for. A padding set before that
 * still counts: after tabs were added for their widths, after a new image
 * list for their height as well. */
#define FRESH_TABS 1
#define FRESH_LIST 2
struct tab {
    struct item *it;
    int n, cap;
    int sel, focus, first;      /* first: leftmost tab of a single row */
    int own;                    /* TCS_BUTTONS: the focus was put somewhere; otherwise it is where the selection is */
    int press, over;            /* TCS_BUTTONS: held down with the mouse, which is over it */
    int rows, rowh;
    int autoh, autow;           /* the height without TCM_SETITEMSIZE, the least width without TCM_SETMINTABWIDTH */
    int fixw, fixh, padx, pady;
    int usedx;                  /* the padding the widths were made with */
    int fresh;                  /* rows made and not asked for yet: FRESH_* */
    HWND arrows;                /* the up-down control, made when first needed */
    HBRUSH dither;              /* behind the selected button, while it is painted */
    int minw;                   /* TCM_SETMINTABWIDTH, -1: 6 average letters */
    int gap;                    /* between buttons */
    HIMAGELIST il;
    HFONT font;
    HWND tips;
    HWND owner;         /* WM_DRAWITEM goes to the window named at create */
    int cbx;            /* item data bytes (TCM_SETITEMEXTRA) */
    DWORD exstyle;
    int unicode;
};

/* Notifications go to the parent only: an owned top-level tab sends its
 * owner none but TCN_FOCUSCHANGE. */
static LRESULT tnotify(HWND h, UINT code, NMHDR *nm)
{
    return GetParent(h) ? cc_notify(h, code, nm) : 0;
}

/* the width of a label as it is drawn: without the ampersands along the top
 * and the bottom, with them at the sides */
static int text_w(HWND h, struct tab *t, const char *s)
{
    if (!s || !*s)
        return 0;
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    RECT sz = { 0, 0, 0, 0 };
    DrawTextA(dc, s, -1, &sz, DT_CALCRECT | DT_SINGLELINE | (GetWindowLongA(h, GWL_STYLE) & TCS_VERTICAL ? DT_NOPREFIX : 0));
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return sz.right;
}

/* the height of the font; ave: its average width */
static int font_h(HWND h, struct tab *t, int *ave)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    *ave = tm.tmAveCharWidth;
    return tm.tmHeight;
}

#define SIDE_TOP 0
#define SIDE_BOTTOM 1
#define SIDE_LEFT 2
#define SIDE_RIGHT 3
/* where the tabs are */
static int side(DWORD st)
{
    return (st & TCS_VERTICAL ? SIDE_LEFT : SIDE_TOP) + (st & TCS_BOTTOM ? 1 : 0);
}
#define UPRIGHT(s) ((s) >= SIDE_LEFT)

static int tab_gap(DWORD st)
{
    return st & TCS_BUTTONS ? st & TCS_FLATBUTTONS ? 10 : 3 : 0;
}

/* The height and the least width of a tab, which are not made again for
 * every new padding, only where Windows 98 does. */
static void measure(HWND h, struct tab *t)
{
    int icx = 0, icy = 0, ave, high = font_h(h, t, &ave) + 2;
    if (t->il && ImageList_GetIconSize(t->il, &icx, &icy))
        high = imax(high, icy);
    t->autoh = high + imax(1, 2 * t->pady - 3);
    t->autow = 6 * ave + 2 * t->padx;
}

/* moves the row of the selected tab next to the page */
static void front_row(HWND h, struct tab *t)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if (t->sel < 0 || t->sel >= t->n || (st & (TCS_BUTTONS | TCS_SCROLLOPPOSITE)))
        return;
    int was = t->it[t->sel].slot;
    for (int i = 0; i < t->n; i++) {
        int *v = &t->it[i].slot;
        *v = *v == was ? t->rows - 1 : *v > was ? *v - 1 : *v;
    }
}

static int sel_row(struct tab *t)
{
    return t->sel >= 0 && t->sel < t->n ? t->it[t->sel].row : 0;
}

/* The rectangles across the rows, from the rows' slots. */
static void place(HWND h, struct tab *t)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int s = side(st), front = sel_row(t);
    RECT c;
    GetClientRect(h, &c);
    int depth = UPRIGHT(s) ? c.right : c.bottom;
    for (int i = 0; i < t->n; i++) {
        struct item *it = &t->it[i];
        int far_side = s & 1, off;
        if (st & TCS_BUTTONS)
            off = it->row * (t->rowh + 3);
        else if (!(st & TCS_SCROLLOPPOSITE))
            off = 2 + it->slot * t->rowh;
        else if (it->row >= front)
            off = 2 + (t->rows - 1 - it->row) * t->rowh;
        else    /* the rows before the selected one are on the other side */
            off = it->row * t->rowh, far_side = !far_side;
        int a = far_side ? depth - off - t->rowh : off;
        if (UPRIGHT(s))
            it->r.left = a, it->r.right = a + t->rowh;
        else
            it->r.top = a, it->r.bottom = a + t->rowh;
    }
}

/* Shares the tabs out more evenly: the last row, much shorter than the one
 * before, takes its last tab, which may then take one from the row before
 * that, a row further up each time. from[r] is the first tab of row r,
 * len[r] its length. A tab that moved has no gap after it. */
static void balance(struct tab *t, int *from, int *len, int lim, int gap)
{
    int n = t->rows;
    for (int pass = 0; pass < n; pass++)
        for (int r = n - 1; r >= imax(1, n - 1 - pass); r--) {
            int last = from[r] - 1, w = last >= 0 ? t->it[last].w : 0;
            if (last <= from[r - 1] || len[r] + w + gap > lim || (r == n - 1 && len[r - 1] - len[r] <= lim / 8))
                return;
            from[r] = last;
            len[r] += w;
            len[r - 1] -= w + gap;
            int x = t->it[last + 1].r.left;     /* the start of the row */
            t->it[last].row = t->it[last].slot = r;
            t->it[last].r.left = x;
            for (int i = last + 1; i < (r + 1 < n ? from[r + 1] : t->n); i++)
                t->it[i].r.left += w;
        }
}

/* where the tabs of a single row are, the first ones out of sight */
static void scrolled(struct tab *t)
{
    int x = 2;
    for (int i = t->first; i > 0; i--)
        x -= t->it[i - 1].w + t->gap;
    for (int i = 0; i < t->n; i++) {
        struct item *it = &t->it[i];
        it->r.left = x;
        it->r.right = x + it->w;
        x += it->w + t->gap;
    }
}

/* Lengths, rows and rectangles of all tabs. Along the row the positions are
 * made in r.left; for tabs at the side they are vertical. */
static void layout(HWND h, struct tab *t)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int s = side(st), many = st & TCS_MULTILINE ? 1 : 0, icx = 0, icy = 0;
    RECT c;
    GetClientRect(h, &c);
    int end = UPRIGHT(s) ? c.bottom : c.right;
    if (t->il)
        ImageList_GetIconSize(t->il, &icx, &icy);
    t->rowh = t->fixh ? t->fixh : t->autoh + (st & TCS_BUTTONS ? 3 : 0);
    t->gap = tab_gap(st);
    t->usedx = t->padx;
    int x0 = (st & TCS_BUTTONS) && many ? 0 : 2, minw = t->minw >= 0 ? t->minw : t->autow;
    int x = x0, row = 0;
    for (int i = 0; i < t->n; i++) {
        struct item *it = &t->it[i];
        it->w = st & TCS_FIXEDWIDTH ? t->fixw
            : imax(minw, text_w(h, t, it->text) + 2 * t->padx + (it->image >= 0 && t->il ? icx + t->padx : 0));
        /* a tab longer than a row stays where it is */
        if (many && x > x0 && x + it->w > end - 3 && x0 + it->w <= end - 2)
            row++, x = x0;
        it->row = it->slot = row;
        it->extra = 0;
        it->r.left = x;
        x += it->w + t->gap;
    }
    t->rows = t->n ? row + 1 : 0;
    int *from = t->rows > 1 && !(st & (TCS_FIXEDWIDTH | TCS_RAGGEDRIGHT)) ? mem_alloc(2 * t->rows * sizeof *from) : NULL;
    if (from) {
        int *len = from + t->rows;
        for (int i = t->n - 1; i >= 0; i--) {
            int r = t->it[i].row;
            if (i == t->n - 1 || t->it[i + 1].row != r)
                len[r] = t->it[i].r.left + t->it[i].w - x0;
            from[r] = i;
        }
        balance(t, from, len, end - 3 - x0, t->gap);
        /* and every row is filled */
        for (int r = 0; r < t->rows; r++) {
            int a = from[r], b = r + 1 < t->rows ? from[r + 1] : t->n, cnt = b - a, acc = 0;
            int extra = end - 2 - (t->it[b - 1].r.left + t->it[b - 1].w);
            for (int i = a; i < b; i++) {
                int add = extra / cnt + (i - a < extra % cnt);
                t->it[i].r.left += acc;
                t->it[i].w += add;
                t->it[i].extra = extra / cnt;
                acc += add;
            }
        }
        mem_free(from);
    }
    for (int i = 0; i < t->n; i++) {
        struct item *it = &t->it[i];
        it->r.right = it->r.left + it->w;
        if (UPRIGHT(s))
            it->r.top = it->r.left, it->r.bottom = it->r.right;
    }
    if (!many)
        scrolled(t);
    front_row(h, t);
    place(h, t);
}

/* How far the tabs reach into the window at their side, and with
 * TCS_SCROLLOPPOSITE at the other one. */
static int tabs_depth(HWND h, struct tab *t, int *other)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    int front = st & TCS_SCROLLOPPOSITE ? sel_row(t) : 0;
    *other = front * t->rowh;
    if (st & TCS_BUTTONS)
        return t->rows * (t->rowh + 3) - 3;
    return 2 + (t->rows - front) * t->rowh;
}

/* takes a, on the tabs' side, and b, on the other one, off a rectangle */
static void inset(int s, RECT *r, int a, int b)
{
    switch (s) {
    case SIDE_TOP: r->top += a, r->bottom -= b; break;
    case SIDE_BOTTOM: r->bottom -= a, r->top += b; break;
    case SIDE_LEFT: r->left += a, r->right -= b; break;
    default: r->right -= a, r->left += b; break;
    }
}

static void page_rect(HWND h, struct tab *t, RECT *r)
{
    /* the display area beside the tabs, inside the raised frame */
    int other, d = tabs_depth(h, t, &other);
    GetClientRect(h, r);
    inset(side(GetWindowLongA(h, GWL_STYLE)), r, t->n ? d : 0, other);
}

/* The arrows: there while a single row does not fit. They get their place
 * when they come up and when the window changes its size. */
static int arrows_shown(struct tab *t)
{
    return t->arrows && (GetWindowLongA(t->arrows, GWL_STYLE) & WS_VISIBLE);
}

static void arrows(HWND h, struct tab *t, int moved)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    RECT c, u;
    if (st & TCS_MULTILINE)
        return;
    GetClientRect(h, &c);
    int shown = arrows_shown(t);
    if (!t->n || t->it[t->n - 1].r.right - t->it[0].r.left + 2 <= c.right - 2) {
        if (t->first) {
            t->first = 0;
            scrolled(t);
        }
        if (shown)
            ShowWindow(t->arrows, SW_HIDE);
        return;
    }
    int ave, high = font_h(h, t, &ave) + 4;
    int y = side(st) == SIDE_BOTTOM ? c.bottom - t->rowh : t->rowh - high;
    if (!t->arrows)
        t->arrows = CreateWindowExA(0, UPDOWN_CLASSA, "", WS_CHILD | WS_VISIBLE | UDS_HORZ, c.right - 2 * high, y, 2 * high, high,
            h, (HMENU)1, cc_inst, NULL);
    /* also after making it: by itself it would be no taller than it is wide */
    if (t->arrows && (!shown || moved))
        SetWindowPos(t->arrows, HWND_TOP, c.right - 2 * high, y, 2 * high, high, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (!t->arrows)
        return;
    /* as far as the last tab comes into sight */
    GetWindowRect(t->arrows, &u);
    int room = c.right - (u.right - u.left) - 2, most = t->n - 1, w = t->it[most].w;
    while (most > 0 && w + t->gap + t->it[most - 1].w <= room)
        w += t->gap + t->it[--most].w;
    SendMessageA(t->arrows, UDM_SETRANGE, 0, MAKELONG(most, 0));
    SendMessageA(t->arrows, UDM_SETPOS, 0, t->first);
}

/* everything again, after what changes the tabs' height too */
static void relayout(HWND h, struct tab *t)
{
    measure(h, t);
    layout(h, t);
    arrows(h, t, 0);
}

/* A picture's and the text's start in a tab, from its left end. They are in
 * the middle where the tab's length was given, and move by half of what was
 * added to fill a row. */
static void parts(HWND h, struct tab *t, struct item *it, DWORD st, int *pic, int *text, int *tw)
{
    int icx = 0, icy = 0, pad = t->usedx, x = pad;
    int len = it->w, shown = t->il && it->image >= 0;
    if (shown)
        ImageList_GetIconSize(t->il, &icx, &icy);
    *tw = text_w(h, t, it->text);
    int own = (shown ? icx + pad : 0) + *tw;
    int icon_left = (st & TCS_FIXEDWIDTH) && (st & TCS_FORCEICONLEFT);
    int middle = (st & TCS_FIXEDWIDTH) && !(st & TCS_FORCELABELLEFT);
    if (middle && !icon_left)
        x = imax(2, (len - own) / 2);
    x += it->extra / 2;
    *pic = shown ? x : -1;
    x += shown ? icx + pad : 0;
    if (middle && icon_left)
        x += (len - x - *tw) / 2;
    *text = x;
}

static int hit(HWND h, struct tab *t, int x, int y)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    /* at the bottom and the right a tab is hit one pixel further out */
    if (st & TCS_BOTTOM) {
        if (st & TCS_VERTICAL)
            x--;
        else
            y--;
    }
    for (int i = 0; i < t->n; i++)
        if (rc_in(&t->it[i].r, x, y))
            return i;
    return -1;
}

static void line(HDC dc, int x0, int y0, int x1, int y1, int color)
{
    RECT r = { x0, y0, x1, y1 };
    FillRect(dc, &r, GetSysColorBrush(color));
}

/* the edges of a tab, open towards the page */
static void tab_edges(HDC dc, const RECT *r, int s)
{
    int l = s != SIDE_RIGHT, t = s != SIDE_BOTTOM, rt = s != SIDE_LEFT, b = s != SIDE_TOP;
    int x0 = r->left + 2 * l, x1 = r->right - 2 * rt, y0 = r->top + 2 * t, y1 = r->bottom - 2 * b;
    if (rt) {
        line(dc, r->right - 2, y0, r->right - 1, y1, COLOR_3DSHADOW);
        line(dc, r->right - 1, y0, r->right, y1, COLOR_3DDKSHADOW);
    }
    if (b) {
        line(dc, x0, r->bottom - 2, x1, r->bottom - 1, COLOR_3DSHADOW);
        line(dc, x0, r->bottom - 1, x1, r->bottom, COLOR_3DDKSHADOW);
    }
    if (l)
        line(dc, r->left, y0, r->left + 1, y1, COLOR_3DHILIGHT);
    if (t)
        line(dc, x0, r->top, x1, r->top + 1, COLOR_3DHILIGHT);
    if (l && t)
        line(dc, r->left + 1, r->top + 1, r->left + 2, r->top + 2, COLOR_3DHILIGHT);
    if (rt && t)
        line(dc, r->right - 2, r->top + 1, r->right - 1, r->top + 2, COLOR_3DDKSHADOW);
    if (l && b)
        line(dc, r->left + 1, r->bottom - 2, r->left + 2, r->bottom - 1, COLOR_3DDKSHADOW);
    if (rt && b)
        line(dc, r->right - 2, r->bottom - 2, r->right - 1, r->bottom - 1, COLOR_3DDKSHADOW);
}

/* the font of dc turned to run upwards at the left and downwards at the
 * right, or NULL: one that has only bitmaps stays upright */
static HFONT turned_font(HDC dc, int s)
{
    LOGFONTA lf;
    if (!GetObjectA(GetCurrentObject(dc, OBJ_FONT), sizeof lf, &lf))
        return NULL;
    lf.lfEscapement = lf.lfOrientation = s == SIDE_LEFT ? 900 : 2700;
    HFONT f = CreateFontIndirectA(&lf);
    if (!f)
        return NULL;
    static const MAT2 one = { { 0, 1 }, { 0, 0 }, { 0, 0 }, { 0, 1 } };
    GLYPHMETRICS g;
    HGDIOBJ o = SelectObject(dc, f);
    int turns = GetGlyphOutlineA(dc, 'x', GGO_METRICS, &g, 0, NULL, &one) != GDI_ERROR && g.gmCellIncY;
    SelectObject(dc, o);
    if (turns)
        return f;
    DeleteObject(f);
    return NULL;
}

/* The same with a font that does not turn: the text is drawn upright on a
 * small bitmap first. (x, y) is where its start goes, and the window's font
 * is in dc. */
static void turned_picture(HDC dc, int s, int x, int y, int w, int high, const char *text, const RECT *clip)
{
    struct { BITMAPINFOHEADER h; RGBQUAD c[2]; } bi;
    unsigned char *bits = NULL;
    HDC mem = CreateCompatibleDC(dc);
    memset(&bi, 0, sizeof bi);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = w;
    bi.h.biHeight = -high;
    bi.h.biPlanes = bi.h.biBitCount = 1;
    bi.c[1].rgbRed = bi.c[1].rgbGreen = bi.c[1].rgbBlue = 255;
    HBITMAP bm = mem && w > 0 ? CreateDIBSection(mem, (BITMAPINFO *)&bi, DIB_RGB_COLORS, (void **)&bits, NULL, 0) : NULL;
    if (bm) {
        HGDIOBJ old = SelectObject(mem, bm), of = SelectObject(mem, GetCurrentObject(dc, OBJ_FONT));
        RECT r = { 0, 0, w, high };
        int line = (w + 31) / 32 * 4;
        COLORREF color = GetTextColor(dc);
        PatBlt(mem, 0, 0, w, high, WHITENESS);
        SetTextColor(mem, RGB(0, 0, 0));
        SetBkMode(mem, TRANSPARENT);
        ExtTextOutA(mem, 0, 0, ETO_CLIPPED, &r, text, lstrlenA(text), NULL);
        GdiFlush();
        for (int j = 0; j < high; j++)
            for (int i = 0; i < w; i++) {
                if (bits[j * line + i / 8] & (0x80 >> (i & 7)))
                    continue;
                int px = s == SIDE_LEFT ? x + j : x - 1 - j, py = s == SIDE_LEFT ? y - 1 - i : y + i;
                if (rc_in(clip, px, py))
                    SetPixelV(dc, px, py, color);
            }
        SelectObject(mem, of);
        SelectObject(mem, old);
        DeleteObject(bm);
    }
    if (mem)
        DeleteDC(mem);
}

/* How far from the outer edge r of a tab at the side something of this size
 * goes. Not quite in the middle: one pixel nearer to the page in a tab,
 * nearer to the edge in a button if the room left is even, and a pressed
 * button moves it away from the edge at either side (r has moved to the
 * right by one). */
static int side_off(const RECT *r, int size, DWORD st, int sel)
{
    int room = r->right - r->left - size;
    if (!(st & TCS_BUTTONS))
        return room / 2 + 1;
    return (room >= 6 ? (room - 1) / 2 : room >> 1) + (sel && side(st) == SIDE_RIGHT ? 2 : 0);
}

static void draw_item(HWND h, HDC dc, struct tab *t, int i, DWORD st)
{
    struct item *it = &t->it[i];
    RECT r = it->r;
    int s = side(st), sel = i == t->sel || (i == t->press && t->over);
    if (st & TCS_OWNERDRAWFIXED) {
        DRAWITEMSTRUCT d;
        memset(&d, 0, sizeof d);
        d.CtlType = ODT_TAB;
        d.CtlID = GetWindowLongA(h, GWL_ID);
        d.itemID = i;
        d.itemAction = ODA_DRAWENTIRE;
        d.itemState = sel ? ODS_SELECTED : 0;
        d.hwndItem = h;
        d.hDC = dc;
        d.rcItem = r;
        d.itemData = t->cbx > (int)sizeof(LPARAM) ? (ULONG_PTR)it->ext : (ULONG_PTR)it->lp;
        if (!(st & TCS_BUTTONS))
            tab_edges(dc, &r, s);
        HWND o = t->owner ? t->owner : cc_parent(h);
        if (o)
            SendMessageA(o, WM_DRAWITEM, d.CtlID, (LPARAM)&d);
        return;
    }
    int pic, text, tw;
    parts(h, t, it, st, &pic, &text, &tw);
    if (st & TCS_BUTTONS) {
        int flat = st & TCS_FLATBUTTONS;
        if (sel) {
            COLORREF fg = SetTextColor(dc, GetSysColor(COLOR_3DFACE));
            FillRect(dc, &r, t->dither ? t->dither : GetSysColorBrush(COLOR_3DFACE));
            SetTextColor(dc, fg);
            DrawEdge(dc, &r, EDGE_SUNKEN, flat ? BF_RECT : BF_RECT | BF_SOFT);
        } else if (!flat)
            DrawEdge(dc, &r, EDGE_RAISED, BF_RECT | BF_SOFT);
        if (flat && (t->exstyle & TCS_EX_FLATSEPARATORS)) {
            /* halfway to the next button */
            RECT e = r;
            if (UPRIGHT(s)) {
                e.top = r.bottom + 5;
                e.bottom = e.top + 2;
                DrawEdge(dc, &e, EDGE_ETCHED, BF_TOP);
            } else {
                e.left = r.right + 5;
                e.right = e.left + 2;
                DrawEdge(dc, &e, EDGE_ETCHED, BF_LEFT);
            }
        }
        if (sel)
            OffsetRect(&r, 1, 1);
    } else {
        if (sel) {
            /* larger than the others, and over the page's edge */
            if (UPRIGHT(s))
                InflateRect(&r, 0, 2);
            else
                InflateRect(&r, 2, 0);
            inset(s, &r, -2, -2);
        }
        FillRect(dc, &r, GetSysColorBrush(COLOR_3DFACE));
        tab_edges(dc, &r, s);
        r = it->r;
        if (sel)
            inset(s, &r, -2, 2);
    }
    /* At the left the label runs upwards, but in the same stretch of the tab
     * as if it did not: base is where it turns. */
    int base = r.top + (pic >= 0 ? pic : text) + text + tw;
    if ((st & TCS_FIXEDWIDTH) && (st & TCS_FORCEICONLEFT))
        base = r.bottom;
    if (pic >= 0) {
        int cx, cy, x, y;
        ImageList_GetIconSize(t->il, &cx, &cy);
        if (UPRIGHT(s)) {
            x = side_off(&r, cx, st, sel);
            x = s == SIDE_LEFT ? r.left + x : r.right - x - cx;
            y = s == SIDE_LEFT ? base - pic - cy : r.top + pic;
        } else
            x = r.left + pic, y = (r.top + r.bottom - cy) / 2;
        ImageList_Draw(t->il, it->image, dc, x, y, ILD_TRANSPARENT);
    }
    if (it->text && UPRIGHT(s)) {
        int ave, high = font_h(h, t, &ave), off = side_off(&r, high, st, sel);
        int x = s == SIDE_LEFT ? r.left + off : r.right - off, y = s == SIDE_LEFT ? base - text : r.top + text;
        HFONT f = turned_font(dc, s);
        if (f) {
            HGDIOBJ o = SelectObject(dc, f);
            int bk = SetBkMode(dc, TRANSPARENT);
            ExtTextOutA(dc, x, y, ETO_CLIPPED, &r, it->text, lstrlenA(it->text), NULL);
            SetBkMode(dc, bk);
            SelectObject(dc, o);
            DeleteObject(f);
        } else
            turned_picture(dc, s, x, y, tw, high, it->text, &r);
    } else if (it->text) {
        r.left += text;
        cc_text(dc, it->text, &r, DT_LEFT | DT_VCENTER | DT_SINGLELINE, !IsWindowEnabled(h));
    }
    if (sel && i == t->focus && GetFocus() == h) {
        RECT fr = it->r;
        InflateRect(&fr, -3, -3);
        COLORREF fg = SetTextColor(dc, GetSysColor(COLOR_BTNTEXT)), bk = SetBkColor(dc, GetSysColor(COLOR_BTNFACE));
        DrawFocusRect(dc, &fr);
        SetTextColor(dc, fg);
        SetBkColor(dc, bk);
    }
}

static void paint(HWND h, struct tab *t, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    RECT c, page;
    GetClientRect(h, &c);
    page_rect(h, t, &page);
    HFONT f = t->font ? t->font : cc_font();
    int saved = SaveDC(dc);
    if (arrows_shown(t)) {
        RECT u;
        GetWindowRect(t->arrows, &u);
        MapWindowPoints(NULL, h, (POINT *)&u, 2);
        ExcludeClipRect(dc, u.left, u.top, u.right, u.bottom);
    }
    SelectObject(dc, f);
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    /* the strips beside the page */
    line(dc, c.left, c.top, c.right, page.top, COLOR_3DFACE);
    line(dc, c.left, page.bottom, c.right, c.bottom, COLOR_3DFACE);
    line(dc, c.left, page.top, page.left, page.bottom, COLOR_3DFACE);
    line(dc, page.right, page.top, c.right, page.bottom, COLOR_3DFACE);
    if (!(st & TCS_BUTTONS))
        DrawEdge(dc, &page, EDGE_RAISED, BF_RECT | BF_SOFT);
    /* every other pixel lit, in the DC's colours */
    static const WORD chess[8] = { 0x5555, 0xAAAA, 0x5555, 0xAAAA, 0x5555, 0xAAAA, 0x5555, 0xAAAA };
    HBITMAP bm = st & TCS_BUTTONS ? CreateBitmap(8, 8, 1, 1, chess) : NULL;
    t->dither = bm ? CreatePatternBrush(bm) : NULL;
    SetBkColor(dc, GetSysColor(COLOR_3DHILIGHT));
    for (int i = 0; i < t->n; i++)
        if (i != t->sel) {
            /* the rows on the other side open to the page as well */
            DWORD its = (st & TCS_SCROLLOPPOSITE) && t->it[i].row < sel_row(t) ? st ^ TCS_BOTTOM : st;
            draw_item(h, dc, t, i, its);
        }
    if (t->sel >= 0 && t->sel < t->n)
        draw_item(h, dc, t, t->sel, st);    /* last: it overlaps its neighbours */
    RestoreDC(dc, saved);
    if (bm) {
        DeleteObject(t->dither);
        DeleteObject(bm);
        t->dither = NULL;
    }
    if (!given)
        EndPaint(h, &ps);
}

/* Scrolls a single row until tab i is in sight. As on Windows 98 the gaps
 * between buttons are not counted on the way to the right. */
static void make_visible(HWND h, struct tab *t, int i)
{
    if (i < 0 || i >= t->n || !arrows_shown(t))
        return;
    int was = t->first;
    if (i < t->first)
        t->first = i;
    else {
        RECT u;
        GetWindowRect(t->arrows, &u);
        MapWindowPoints(NULL, h, (POINT *)&u, 2);
        while (t->first < i && t->it[i].r.right > u.left) {
            int w = t->it[t->first++].w;
            for (int k = 0; k < t->n; k++)
                OffsetRect(&t->it[k].r, -w, 0);
        }
    }
    if (t->first == was)
        return;
    if (t->first == i)
        scrolled(t);
    SendMessageA(t->arrows, UDM_SETPOS, 0, t->first);
}

/* the selected tab changed: its row comes to the page, or it into sight */
static void show_sel(HWND h, struct tab *t)
{
    if (GetWindowLongA(h, GWL_STYLE) & TCS_MULTILINE) {
        front_row(h, t);
        place(h, t);
    } else
        make_visible(h, t, t->sel);
}

/* WinEvents: another tab is selected; the focus is at one */
static void sel_event(HWND h, struct tab *t)
{
    int i = t->sel + 1;
    cc_event(EVENT_OBJECT_SELECTION, h, i);
    if (GetFocus() == h)
        cc_event(EVENT_OBJECT_FOCUS, h, i);
}
#define ALIVE() (DATA(h) == t)

/* The focus goes where the selection is, until a button gets it by itself:
 * then it stays at that number whatever happens to the tabs. */
static void follow(struct tab *t)
{
    if (!t->own || t->focus < 0 || t->focus >= t->n) {
        t->focus = t->sel;
        t->own = 0;
    }
}

static int select_item(HWND h, struct tab *t, int i)
{
    if (i < 0 || i >= t->n || i == t->sel)
        return 0;
    if (tnotify(h, TCN_SELCHANGING, NULL) || !ALIVE())
        return 0;
    t->sel = t->focus = i;
    show_sel(h, t);
    InvalidateRect(h, NULL, TRUE);
    tnotify(h, TCN_SELCHANGE, NULL);
    if (ALIVE())
        sel_event(h, t);
    return ALIVE();
}

/* TCM_SETCURFOCUS and the keys: selects a tab, but only gives a button the
 * focus. */
static void set_focus(HWND h, struct tab *t, int i)
{
    int buttons = GetWindowLongA(h, GWL_STYLE) & TCS_BUTTONS;
    if (buttons && i >= 0 && i < t->n)
        t->own = 1;
    if (i >= t->n || i == t->focus)
        return;
    if (buttons) {
        if (i < 0)
            return;
        t->focus = i;
        make_visible(h, t, i);
        InvalidateRect(h, NULL, FALSE);
        cc_notify(h, TCN_FOCUSCHANGE, NULL);
        if (ALIVE())
            cc_event(EVENT_OBJECT_FOCUS, h, t->focus + 1);
        return;
    }
    if (i < 0) {
        /* no focus, no selection: only TCN_SELCHANGE is sent */
        t->sel = t->focus = -1;
        InvalidateRect(h, NULL, TRUE);
        tnotify(h, TCN_SELCHANGE, NULL);
        if (ALIVE())
            sel_event(h, t);
    } else if (i == t->sel)
        t->focus = i;
    else if (!select_item(h, t, i))
        return;
    if (ALIVE() && GetFocus() == h)
        cc_event(EVENT_OBJECT_FOCUS, h, t->focus + 1);
}

/* item data: TCM_SETITEMEXTRA bytes starting at the lParam member */
static void put_data(struct tab *t, struct item *it, const TCITEMA *ti)
{
    const unsigned char *src = (const unsigned char *)&ti->lParam;
    if (t->cbx > (int)sizeof(LPARAM)) {
        if (!it->ext)
            it->ext = mem_alloc(t->cbx);
        if (it->ext)
            memcpy(it->ext, src, t->cbx);
    } else {
        memcpy(&it->lp, src, t->cbx);
    }
}

static void get_data(struct tab *t, struct item *it, TCITEMA *ti)
{
    unsigned char *dst = (unsigned char *)&ti->lParam;
    if (t->cbx > (int)sizeof(LPARAM)) {
        if (it->ext)
            memcpy(dst, it->ext, t->cbx);
        else
            memset(dst, 0, t->cbx);
    } else {
        memcpy(dst, &it->lp, t->cbx);
    }
}

static void set_item(struct tab *t, struct item *it, const TCITEMA *ti)
{
    if (ti->mask & TCIF_TEXT) {
        mem_free(it->text);
        it->text = cc_strdup(ti->pszText);
    }
    if (ti->mask & TCIF_IMAGE)
        it->image = ti->iImage;
    if (ti->mask & TCIF_PARAM)
        put_data(t, it, ti);
    if (ti->mask & TCIF_STATE)
        it->state = (it->state & ~ti->dwStateMask) | (ti->dwState & ti->dwStateMask);
}

LRESULT WINAPI tab_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tab *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    if (t && t->fresh && m != TCM_SETPADDING)
        t->fresh = 0;
    switch (m) {
    case WM_NCCREATE:
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        t->sel = t->focus = t->press = -1;
        t->padx = 6;
        t->pady = 3;
        t->fixw = 96;
        t->minw = -1;
        t->cbx = sizeof(LPARAM);
        t->owner = ((CREATESTRUCTA *)lp)->hwndParent;
        SET_DATA(h, t);
        {
            /* vertical tabs are always multi-line */
            DWORD st = GetWindowLongA(h, GWL_STYLE) | WS_CLIPSIBLINGS;
            if (st & TCS_VERTICAL)
                st |= TCS_MULTILINE;
            /* and so are those on both sides, which are never buttons */
            if (st & TCS_SCROLLOPPOSITE)
                st = (st | TCS_MULTILINE) & ~TCS_BUTTONS;
            SetWindowLongA(h, GWL_STYLE, st);
            if (st & TCS_FLATBUTTONS)
                t->exstyle = TCS_EX_FLATSEPARATORS;
        }
        return DefWindowProcA(h, m, wp, lp);
    case WM_NCDESTROY:
        for (int i = 0; i < t->n; i++)
            mem_free(t->it[i].text), mem_free(t->it[i].ext);
        mem_free(t->it);
        mem_free(t);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        t->unicode = cc_notifyformat(h);
        measure(h, t);
        layout(h, t);
        return 0;
    case WM_SIZE:
        layout(h, t);
        arrows(h, t, 1);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_PAINT:
        paint(h, t, (HDC)wp);
        return 0;
    case WM_PRINTCLIENT:
        paint(h, t, (HDC)wp);
        return 0;
    case WM_ERASEBKGND: {
        /* only the page; the tab strip is painted whole in WM_PAINT */
        RECT p;
        page_rect(h, t, &p);
        FillRect((HDC)wp, &p, GetSysColorBrush(COLOR_3DFACE));
        return 1;
    }
    case WM_SETFONT:
        if (t->font != (HFONT)wp) {
            t->font = (HFONT)wp;
            relayout(h, t);
        }
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)t->font;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        InvalidateRect(h, NULL, FALSE);
        t->focus = t->sel;
        if (m == WM_KILLFOCUS)
            t->own = 0;
        if (m == WM_SETFOCUS && t->focus >= 0)
            cc_event(EVENT_OBJECT_FOCUS, h, t->focus + 1);
        return 0;
    case WM_ENABLE:
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_LBUTTONDOWN: {
        int i = hit(h, t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        DWORD st = GetWindowLongA(h, GWL_STYLE);
        /* as on Windows 98 a tab that gets selected does not take the focus */
        if (!(st & TCS_FOCUSNEVER) && (i == t->sel || (st & TCS_FOCUSONBUTTONDOWN)))
            SetFocus(h);
        if (!ALIVE() || i < 0 || i >= t->n)
            return 0;
        if (st & TCS_BUTTONS) {
            t->press = t->focus = i;
            t->over = 1;
            SetCapture(h);
            InvalidateRect(h, NULL, FALSE);
        } else
            select_item(h, t, i);
        return 0;
    }
    case WM_MOUSEMOVE:
        if (t->press >= 0) {
            int over = hit(h, t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)) == t->press;
            if (over != t->over) {
                t->over = over;
                InvalidateRect(h, NULL, FALSE);
            }
        }
        return 0;
    case WM_LBUTTONUP: {
        int i = t->press;
        if (i >= 0) {
            t->press = -1;
            ReleaseCapture();
            InvalidateRect(h, NULL, FALSE);
        }
        tnotify(h, NM_CLICK, NULL);
        if (!ALIVE() || i < 0)
            return 0;
        if (hit(h, t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)) == i)
            select_item(h, t, i);
        else
            t->focus = t->sel;
        return 0;
    }
    case WM_HSCROLL:
        /* the arrows */
        if (LOWORD(wp) == SB_THUMBPOSITION && arrows_shown(t)) {
            int most = LOWORD(SendMessageA(t->arrows, UDM_GETRANGE, 0, 0)), to = (short)HIWORD(wp);
            if (to >= 0 && to <= most && to != t->first) {
                t->first = to;
                scrolled(t);
                InvalidateRect(h, NULL, TRUE);
            }
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (t->press >= 0 && (HWND)lp != h) {
            t->press = -1;
            InvalidateRect(h, NULL, FALSE);
        }
        return 0;
    case WM_RBUTTONUP:
        tnotify(h, NM_RCLICK, NULL);
        break;      /* DefWindowProc then offers WM_CONTEXTMENU */
    case WM_KEYDOWN: {
        NMTCKEYDOWN k;
        memset(&k, 0, sizeof k);
        k.wVKey = (WORD)wp;
        k.flags = (UINT)lp;
        tnotify(h, TCN_KEYDOWN, &k.hdr);
        if (!ALIVE())
            return 0;
        switch (wp) {
        case VK_LEFT:
            if (t->focus > 0)
                set_focus(h, t, t->focus - 1);
            break;
        case VK_RIGHT: set_focus(h, t, t->focus + 1); break;
        case VK_HOME: set_focus(h, t, t->n ? 0 : -1); break;
        case VK_END: set_focus(h, t, t->n - 1); break;
        case VK_SPACE:
            if (GetWindowLongA(h, GWL_STYLE) & TCS_BUTTONS)
                select_item(h, t, t->focus);
            break;
        }
        return 0;
    }

    case TCM_GETIMAGELIST:
        return (LRESULT)t->il;
    case TCM_SETIMAGELIST: {
        HIMAGELIST o = t->il;
        t->il = (HIMAGELIST)lp;
        relayout(h, t);
        t->fresh = GetWindowLongA(h, GWL_STYLE) & TCS_MULTILINE ? FRESH_LIST : 0;
        InvalidateRect(h, NULL, TRUE);
        return (LRESULT)o;
    }
    case TCM_GETITEMCOUNT:
        return t->n;
    case TCM_INSERTITEMA: {
        const TCITEMA *ti = (const TCITEMA *)lp;
        if (!ti)
            return -1;
        if (t->n == t->cap) {
            int nc = t->cap ? t->cap * 2 : 8;
            struct item *ni = mem_alloc(nc * sizeof *ni);
            if (!ni)
                return -1;
            if (t->it)
                memcpy(ni, t->it, t->n * sizeof *ni);
            mem_free(t->it);
            t->it = ni;
            t->cap = nc;
        }
        int i = (int)wp;
        if (i < 0 || i > t->n)
            i = t->n;
        memmove(&t->it[i + 1], &t->it[i], (t->n - i) * sizeof *t->it);
        memset(&t->it[i], 0, sizeof *t->it);
        t->it[i].image = -1;
        set_item(t, &t->it[i], ti);
        t->n++;
        if (t->sel < 0)
            t->sel = i;                 /* with nothing selected, as at first, the new tab is */
        else if (t->sel >= i)
            t->sel++;
        follow(t);
        if (i < t->first)
            t->first++;                 /* what is in sight stays */
        layout(h, t);
        arrows(h, t, 0);
        t->fresh = GetWindowLongA(h, GWL_STYLE) & TCS_MULTILINE ? FRESH_TABS : 0;
        InvalidateRect(h, NULL, TRUE);
        cc_event(EVENT_OBJECT_CREATE, h, i + 1);
        return i;
    }
    case TCM_GETITEMA: {
        TCITEMA *ti = (TCITEMA *)lp;
        if (!ti)
            return FALSE;
        if ((int)wp < 0 || (int)wp >= t->n) {
            /* the members asked for are cleared; the text is left alone */
            if (ti->mask & TCIF_PARAM)
                memset(&ti->lParam, 0, t->cbx);
            if (ti->mask & TCIF_IMAGE)
                ti->iImage = 0;
            if (ti->mask & TCIF_STATE)
                ti->dwState = 0;
            return FALSE;
        }
        struct item *it = &t->it[wp];
        if ((ti->mask & TCIF_TEXT) && ti->pszText && ti->cchTextMax > 0)
            strncpy_(ti->pszText, it->text ? it->text : "", (unsigned)ti->cchTextMax);
        if (ti->mask & TCIF_IMAGE)
            ti->iImage = it->image;
        if (ti->mask & TCIF_PARAM)
            get_data(t, it, ti);
        if (ti->mask & TCIF_STATE)
            ti->dwState = (it->state | ((int)wp == t->sel ? TCIS_BUTTONPRESSED : 0)) & ti->dwStateMask;
        return TRUE;
    }
    case TCM_SETITEMA:
        if (!lp || (int)wp < 0 || (int)wp >= t->n)
            return FALSE;
        set_item(t, &t->it[wp], (const TCITEMA *)lp);
        if (!(GetWindowLongA(h, GWL_STYLE) & TCS_FIXEDWIDTH) &&
            ((((const TCITEMA *)lp)->mask & TCIF_TEXT) || (t->il && (((const TCITEMA *)lp)->mask & TCIF_IMAGE))))
            relayout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TCM_DELETEITEM: {
        int i = (int)wp;
        if (i < 0 || i >= t->n)
            return FALSE;
        cc_event(EVENT_OBJECT_DESTROY, h, i + 1);
        if (!ALIVE() || i >= t->n)
            return FALSE;
        t->press = -1;
        mem_free(t->it[i].text);
        mem_free(t->it[i].ext);
        memmove(&t->it[i], &t->it[i + 1], (t->n - i - 1) * sizeof *t->it);
        t->n--;
        if (t->sel == i)
            t->sel = -1;                /* nothing is selected after that */
        else if (t->sel > i)
            t->sel--;
        follow(t);
        if (t->first > i || t->first >= t->n)
            t->first = imax(t->first - 1, 0);
        layout(h, t);
        arrows(h, t, 0);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case TCM_DELETEALLITEMS:
        for (int i = 0; i < t->n; i++)
            mem_free(t->it[i].text), mem_free(t->it[i].ext);
        t->n = t->own = 0;
        t->sel = t->focus = t->press = -1;
        t->first = 0;
        layout(h, t);
        arrows(h, t, 0);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    case TCM_GETITEMRECT:
        if ((int)wp < 0 || (int)wp >= t->n || !lp)
            return FALSE;
        *(RECT *)lp = t->it[wp].r;
        return TRUE;
    case TCM_GETCURSEL:
        return t->sel;
    case TCM_SETCURSEL: {
        int o = t->sel, i = (int)wp;
        if (i >= t->n)
            return -1;
        if (i < 0) {
            t->sel = -1;
            follow(t);
            InvalidateRect(h, NULL, TRUE);
            if (o >= 0)
                sel_event(h, t);
            return o;
        }
        t->sel = i;
        follow(t);
        show_sel(h, t);
        InvalidateRect(h, NULL, TRUE);
        if (i != o)
            sel_event(h, t);
        return o;
    }
    case TCM_GETCURFOCUS:
        return t->focus;
    case TCM_SETCURFOCUS:
        set_focus(h, t, (int)wp);
        return 0;
    case TCM_HITTEST: {
        TCHITTESTINFO *hi = (TCHITTESTINFO *)lp;
        if (!hi)
            return -1;
        int i = hit(h, t, hi->pt.x, hi->pt.y);
        hi->flags = i < 0 ? TCHT_NOWHERE : TCHT_ONITEM;
        DWORD st = GetWindowLongA(h, GWL_STYLE);
        if (i >= 0 && !(st & TCS_OWNERDRAWFIXED)) {
            /* only x is looked at, also for tabs at the side, as on Windows 98 */
            struct item *it = &t->it[i];
            int pic, text, tw, icx = 0, icy = 0, x = hi->pt.x - (UPRIGHT(side(st)) ? it->r.top : it->r.left);
            parts(h, t, it, st, &pic, &text, &tw);
            if (pic >= 0)
                ImageList_GetIconSize(t->il, &icx, &icy);
            if (x > text && x < text + tw)
                hi->flags = TCHT_ONITEMLABEL;
            else if (pic >= 0 && x > pic && x < pic + icx)
                hi->flags = TCHT_ONITEMICON;
        }
        return i;
    }
    case TCM_ADJUSTRECT: {
        RECT *r = (RECT *)lp;
        if (!r)
            return -1;
        /* the display area: 2 pixels inside the page's 2-pixel frame, beside the tabs */
        DWORD st = GetWindowLongA(h, GWL_STYLE);
        int s = side(st), a = 4, b = 4, d = wp ? -1 : 1;
        if (t->n && (st & TCS_BUTTONS))
            a = t->it[t->n - 1].r.bottom + 4;   /* wherever the buttons are, as on Windows 98 */
        else if (t->n) {
            a = tabs_depth(h, t, &b) + 2;
            b += 4;
        }
        if (UPRIGHT(s))
            r->top += 4 * d, r->bottom -= 4 * d;
        else
            r->left += 4 * d, r->right -= 4 * d;
        inset(s, r, a * d, b * d);
        return 0;
    }
    case TCM_SETITEMSIZE: {
        LRESULT o = MAKELONG(t->fixw, t->fixh);
        int w = LOWORD(lp), high = HIWORD(lp), icx, icy;
        if (t->il && ImageList_GetIconSize(t->il, &icx, &icy))
            w = imax(w, icx + 4);       /* room for the picture at least */
        if (w != t->fixw || high != t->fixh) {
            t->fixw = w;
            t->fixh = high;
            relayout(h, t);
            InvalidateRect(h, NULL, TRUE);
        }
        return o;
    }
    case TCM_SETPADDING:
        /* for tabs that are measured from now on */
        t->padx = LOWORD(lp);
        t->pady = HIWORD(lp);
        if (t->fresh == FRESH_LIST)
            relayout(h, t);
        else if (t->fresh)
            layout(h, t);
        return 0;
    case TCM_GETROWCOUNT:
        return t->rows;
    case TCM_GETTOOLTIPS:
        return (LRESULT)t->tips;
    case TCM_SETTOOLTIPS:
        t->tips = (HWND)wp;
        return 0;
    case TCM_SETITEMEXTRA:
        /* only before the first item */
        if ((int)wp < 0 || t->n)
            return FALSE;
        t->cbx = (int)wp;
        return TRUE;
    case TCM_REMOVEIMAGE: {
        int img = (int)wp;
        if (t->il)
            ImageList_Remove(t->il, img);
        for (int i = 0; i < t->n; i++) {
            if (t->it[i].image == img)
                t->it[i].image = -1;
            else if (t->it[i].image > img)
                t->it[i].image--;
        }
        relayout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    }
    case TCM_SETEXTENDEDSTYLE: {
        DWORD o = t->exstyle, mask = wp ? (DWORD)wp : ~0u;
        t->exstyle = (t->exstyle & ~mask) | ((DWORD)lp & mask);
        return o;
    }
    case TCM_GETEXTENDEDSTYLE:
        return t->exstyle;
    case CCM_SETUNICODEFORMAT: {
        int o = t->unicode;
        t->unicode = wp != 0;
        return o;
    }
    case CCM_GETUNICODEFORMAT:
        return t->unicode;
    case TCM_DESELECTALL:       /* wParam: all but the selected one */
        if (!wp && t->sel >= 0 && (GetWindowLongA(h, GWL_STYLE) & TCS_BUTTONS)) {
            t->sel = t->focus = -1;
            InvalidateRect(h, NULL, TRUE);
            tnotify(h, TCN_SELCHANGE, NULL);
            if (ALIVE())
                sel_event(h, t);
        }
        return 0;
    case TCM_HIGHLIGHTITEM:
        return 0;
    case TCM_SETMINTABWIDTH: {
        int o = t->minw >= 0 ? t->minw : t->autow;
        t->minw = (int)lp;
        measure(h, t);
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}
