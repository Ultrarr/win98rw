/* COMCTL32.DLL for win98rw: the toolbar (ToolbarWindow32).
 *
 * Buttons come from TB_ADDBUTTONS / TB_INSERTBUTTON (TBBUTTON). Their
 * images live in one image list: the toolbar's own, made by TB_ADDBITMAP
 * at the bitmap size, or one the program gives with TB_SETIMAGELIST.
 * TB_ADDBITMAP remembers each block it added (instance, id, count) so
 * that the own list can be made again at another size (TB_SETBITMAPSIZE,
 * the standard bitmaps' own sizes), and returns the block's first index
 * as the sum of the counts asked for before it.
 *
 * Sizes, as Windows 98 computes them: the button is the bitmap plus the
 * padding (7, 6), widened to the widest button text and made taller by
 * the text height + 1 when a button has text (TBSTYLE_LIST: text beside
 * the image). A "recalc" (adding text or a button while strings exist,
 * TB_ADDSTRING, TB_SETBITMAPSIZE, hiding through TB_SETSTATE, a change of
 * TBSTYLE_WRAPABLE or TBSTYLE_EX_MIXEDBUTTONS) resets the button size to
 * that and the top margin to 2 (0 for TBSTYLE_FLAT); TB_SETBUTTONSIZE
 * can grow the button but not shrink it below the bitmap + padding.
 * Other changes only lay the buttons out again. BTNS_AUTOSIZE buttons
 * are as wide as their own text, and TBSTYLE_WRAPABLE wraps rows on the
 * last separator of the row (TBSTATE_WRAP marks the row ends).
 *
 * Also: check buttons and check groups (neighbours with BTNS_GROUP,
 * separators included), the hot item of flat toolbars
 * (TBN_HOTITEMCHANGE, which the parent can refuse), a tooltips_class32
 * window with one tool per button for TBSTYLE_TOOLTIPS (TBN_GETINFOTIP,
 * then TTN_GETDISPINFO to the parent), TBN_GETDISPINFO for
 * I_IMAGECALLBACK images, custom draw, WM_NOTIFY passed on to the
 * parent, TBSTYLE_TRANSPARENT (the parent paints the background), and
 * TB_SETROWS. The keyboard moves the hot item (the arrows, a letter after
 * '&') and presses it (Enter, Space). The bar places itself at the top (CCS_TOP) or bottom of the
 * parent on TB_AUTOSIZE unless CCS_NORESIZE.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"
#include "res.h"

struct btn {
    int image, cmd;
    BYTE state, style;
    DWORD_PTR data;
    INT_PTR text;           /* string index or pointer */
    char *own;              /* our copy of the text (W strings, TBIF_TEXT) */
    int cx;                 /* width from TBIF_SIZE, 0 = computed */
    RECT r;
};

struct blk {                /* one TB_ADDBITMAP */
    HINSTANCE inst;
    UINT_PTR id;
    int n, std;
};

struct tb {
    struct btn *b;
    int n, cap;
    int bw, bh;             /* button size */
    int iw, ih;             /* bitmap size */
    int padx, pady, top, indent;
    int cxmin, cxmax;
    HIMAGELIST il, dis, hot;
    int il_own;
    struct blk *blk;
    int nblk;
    char **strings;
    int nstr;
    int pressed, hot_i;     /* indices or -1 */
    int dropped;            /* the pressed button has dropped down: it is not drawn pressed */
    int focus;              /* the bar has the keyboard */
    int anchor;             /* the hot item stays when the mouse leaves (TB_SETANCHORHIGHLIGHT) */
    HWND tip, notify;
    int tip_own;
    HFONT font;
    DWORD style, ex;
    int rows, maxrows;
    int bsize;              /* TB_BUTTONSTRUCTSIZE */
    int unicode;
    UINT dtmask, dtflags;
    char tipbuf[256];
    WCHAR tipbufw[256];
};

#define ARROW 11                /* the width of a drop-down arrow */

static int is_sep(const struct btn *b) { return (b->style & BTNS_SEP) != 0; }

static HWND parent_of(HWND h, struct tb *t)
{
    return t->notify ? t->notify : cc_parent(h);
}

static LRESULT notify(HWND h, struct tb *t, UINT code, NMHDR *nm)
{
    nm->hwndFrom = h;
    nm->idFrom = (UINT_PTR)GetDlgCtrlID(h);
    nm->code = code;
    HWND p = parent_of(h, t);
    return p ? SendMessageA(p, WM_NOTIFY, nm->idFrom, (LPARAM)nm) : 0;
}

static const char *btn_text(struct tb *t, const struct btn *b)
{
    if (b->own)
        return b->own;
    if (b->text >= 0 && b->text < t->nstr)
        return t->strings[b->text];
    if (b->text >= 0x10000)
        return (const char *)b->text;
    return NULL;
}

/* The text without the '&' before a letter, which takes no room. Such a
 * text is copied to buf. */
#define SEEN 260
static const char *seen_text(struct tb *t, const struct btn *b, char *buf)
{
    const char *s = btn_text(t, b);
    if (!s || (b->style & BTNS_NOPREFIX) || strlen(s) >= SEEN)
        return s;
    const char *a = s;
    while (*a && *a != '&')
        a++;
    if (!*a)
        return s;
    char *d = buf;
    for (a = s; *a; a++) {
        if (*a == '&' && !*++a)
            break;
        *d++ = *a;
    }
    *d = 0;
    return buf;
}

static HFONT font_of(struct tb *t) { return t->font ? t->font : cc_font(); }

static int text_w(HWND h, struct tb *t, const struct btn *b)
{
    char buf[SEEN];
    const char *s = seen_text(t, b, buf);
    if (!s || !*s || !t->maxrows)
        return 0;
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, font_of(t));
    SIZE sz = { 0, 0 };
    GetTextExtentPoint32A(dc, s, (int)strlen(s), &sz);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return sz.cx;
}

static int font_h(HWND h, struct tb *t)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, font_of(t));
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return tm.tmHeight;
}

static int has_text(struct tb *t, const struct btn *b)
{
    const char *s = btn_text(t, b);
    return t->maxrows && s && *s;
}

/* The width of button i (not hidden). */
static int btn_width(HWND h, struct tb *t, int i, int cw)
{
    struct btn *b = &t->b[i];
    if (is_sep(b))
        return (t->style & CCS_VERT) ? cw : b->image;
    if (b->cx)
        return b->cx;
    int w = t->bw;
    if (b->style & BTNS_AUTOSIZE) {
        int tw = has_text(t, b) ? text_w(h, t, b) : 0;
        if (t->style & TBSTYLE_LIST)
            w = t->iw + t->padx + 4 + (tw ? tw + 4 : 0);
        else
            w = (tw ? imax(t->iw, tw + 4) : t->iw) + t->padx;
    }
    if ((b->style & BTNS_DROPDOWN) && (t->ex & TBSTYLE_EX_DRAWDDARROWS))
        w += ARROW;
    return w;
}

/* Sets TBSTATE_WRAP where a TBSTYLE_WRAPABLE bar must start a new row. */
static void wrap(HWND h, struct tb *t, int cw)
{
    for (int i = 0; i < t->n; i++)
        t->b[i].state &= ~TBSTATE_WRAP;
    int vert = (t->style & CCS_VERT) != 0;
    int x = t->indent, start = 0, i = 0;
    while (i < t->n) {
        struct btn *b = &t->b[i];
        if (b->state & TBSTATE_HIDDEN) {
            i++;
            continue;
        }
        if (vert && is_sep(b)) {        /* a separator is a row of its own */
            b->state |= TBSTATE_WRAP;
            x = t->indent;
            start = ++i;
            continue;
        }
        int w = btn_width(h, t, i, cw);
        if (x + w > cw && x > t->indent) {
            if (is_sep(b)) {            /* the row ends on it */
                b->state |= TBSTATE_WRAP;
                x = t->indent;
                start = ++i;
                continue;
            }
            int s = -1;
            for (int k = i - 1; k >= start; k--)
                if (is_sep(&t->b[k]) && !(t->b[k].state & TBSTATE_HIDDEN)) {
                    s = k;
                    break;
                }
            if (s >= 0) {
                t->b[s].state |= TBSTATE_WRAP;
                i = start = s + 1;
            } else {
                int k = i - 1;
                while (k > start && (t->b[k].state & TBSTATE_HIDDEN))
                    k--;
                t->b[k].state |= TBSTATE_WRAP;
                start = i;
            }
            x = t->indent;
            continue;
        }
        x += w;
        i++;
    }
}

static void tip_rects(HWND h, struct tb *t);

static void layout(HWND h, struct tb *t)
{
    RECT c;
    GetClientRect(h, &c);
    int cw = c.right;
    if (t->style & TBSTYLE_WRAPABLE)
        wrap(h, t, cw);
    int vert = (t->style & CCS_VERT) != 0;
    int x = t->indent, y = t->top;
    t->rows = 1;
    for (int i = 0; i < t->n; i++) {
        struct btn *b = &t->b[i];
        if (b->state & TBSTATE_HIDDEN) {
            SetRectEmpty(&b->r);
            continue;
        }
        int w = btn_width(h, t, i, cw);
        SetRect(&b->r, x, y, x + w, y + t->bh);
        x += w;
        if (!(b->state & TBSTATE_WRAP) || i == t->n - 1)
            continue;
        if (is_sep(b) && vert) {        /* a row of the separator's height */
            SetRect(&b->r, 0, y + t->bh, cw, y + t->bh + b->image);
            y += t->bh + b->image;
        } else if (is_sep(b)) {         /* rows apart by 2/3 of its width */
            int gap = b->image * 2 / 3;
            SetRect(&b->r, 0, y, w, y + t->bh + gap);
            y += t->bh + gap;
        } else {
            y += t->bh;
        }
        x = t->indent;
        t->rows++;
    }
    tip_rects(h, t);
}

/* The button size from the bitmap, the padding and the texts. */
static void measure(HWND h, struct tb *t, int *w, int *ht)
{
    int tw = 0, any = 0;
    for (int i = 0; i < t->n; i++)
        if (has_text(t, &t->b[i])) {
            any = 1;
            tw = imax(tw, text_w(h, t, &t->b[i]));
        }
    if (!t->n && t->nstr && t->maxrows)
        any = 1;
    int fh = any ? font_h(h, t) : 0;
    if ((t->style & TBSTYLE_LIST) && any) {
        *w = t->iw + t->padx + 4 + tw + 4;
        *ht = imax(t->ih, fh) + t->pady;
    } else {
        *w = imax(t->iw, tw) + t->padx;
        *ht = t->ih + t->pady + (any ? fh + 1 : 0);
    }
    if (t->cxmin > 0 && *w < t->cxmin)
        *w = t->cxmin;
    if (t->cxmax > 0 && *w > t->cxmax)
        *w = t->cxmax;
}

static void margin(struct tb *t) { t->top = (t->style & TBSTYLE_FLAT) ? 0 : 2; }

static void recalc(HWND h, struct tb *t)
{
    measure(h, t, &t->bw, &t->bh);
    margin(t);
    layout(h, t);
    InvalidateRect(h, NULL, TRUE);
}

static void relayout(HWND h, struct tb *t)
{
    layout(h, t);
    InvalidateRect(h, NULL, TRUE);
}

static void autosize(HWND h, struct tb *t)
{
    DWORD st = t->style;
    HWND p = GetParent(h);
    RECT pr, wr, cr;
    if ((st & CCS_NORESIZE) || !p || !GetClientRect(p, &pr)) {
        layout(h, t);
        return;
    }
    GetWindowRect(h, &wr);
    GetClientRect(h, &cr);
    int nch = (wr.bottom - wr.top) - cr.bottom;
    POINT at = { wr.left, wr.top };
    ScreenToClient(p, &at);
    if (st & CCS_VERT) {
        layout(h, t);
        return;
    }
    int width = pr.right;
    /* lay out at the new width first: the height depends on the rows */
    SetWindowPos(h, NULL, 0, 0, width, (wr.bottom - wr.top), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOMOVE);
    layout(h, t);
    int bottom = 0;
    for (int i = 0; i < t->n; i++)
        bottom = imax(bottom, t->b[i].r.bottom);
    int ht = (bottom > t->top ? bottom - t->top : t->bh) + 4 + nch;
    int x = 0, y = 0;
    if (st & CCS_NOPARENTALIGN) {
        x = at.x;
        y = at.y;
    } else if ((st & CCS_BOTTOM) == CCS_BOTTOM) {
        y = pr.bottom - ht;
    }
    if ((st & CCS_NOMOVEY) && !(st & CCS_NOPARENTALIGN))
        y = at.y;
    SetWindowPos(h, NULL, x, y, width, ht, SWP_NOZORDER | SWP_NOACTIVATE);
    layout(h, t);
}

/* ------------------------------------------------------------- images */

static int std_count(UINT id)
{
    UINT k = id & ~2u;
    return k <= 1 ? 15 : (k == 4 || k == 5) ? 12 : (k == 8 || k == 9) ? 5 : 0;
}

static int add_images(struct tb *t, const struct blk *k)
{
    if (!t->il)
        return 0;
    int first = ImageList_GetImageCount(t->il);
    HBITMAP bm = NULL;
    int del = 0;
    if (k->std) {
        int cx, cy;
        ImageList_GetIconSize(t->il, &cx, &cy);
        UINT res = IDB_TB_BASE + (UINT)(k->id & ~2u);
        if (!(k->id & 1) && cy < 16)
            res += 16;          /* the 16x15 cut */
        bm = LoadBitmapA(cc_inst, MAKEINTRESOURCEA(res));
        del = 1;
    } else if (k->inst) {
        bm = LoadBitmapA(k->inst, (LPCSTR)k->id);
        del = 1;
    } else {
        bm = (HBITMAP)k->id;
    }
    if (bm)
        ImageList_AddMasked(t->il, bm, RGB(192, 192, 192));
    int got = ImageList_GetImageCount(t->il) - first, want;
    if (k->std)
        want = t->il_own ? std_count((UINT)k->id) : got;
    else
        want = k->n == 0 ? 1 : k->n > got ? k->n : got;
    ImageList_SetImageCount(t->il, (UINT)(first + want));
    if (del && bm)
        DeleteObject(bm);
    return want;
}

/* The own list again at the bitmap size, with every block. */
static void remake_list(struct tb *t)
{
    if (t->il && !t->il_own)
        return;
    if (t->il)
        ImageList_Destroy(t->il);
    t->il = ImageList_Create(t->iw, t->ih, ILC_COLORDDB | ILC_MASK, 16, 16);
    t->il_own = 1;
    for (int i = 0; i < t->nblk; i++)
        add_images(t, &t->blk[i]);
}

static int add_bitmap(HWND h, struct tb *t, int n, const TBADDBITMAP *ab)
{
    if (!ab)
        return -1;
    int start = 0;
    for (int i = 0; i < t->nblk; i++) {
        if (t->blk[i].inst == ab->hInst && t->blk[i].id == ab->nID)
            return start;
        start += t->blk[i].n;
    }
    int std = ab->hInst == HINST_COMMCTRL;
    if (std && !std_count((UINT)ab->nID))
        return -1;
    if (!std && ab->hInst == NULL && !ab->nID)
        return -1;
    struct blk *nb = mem_alloc((unsigned)(t->nblk + 1) * sizeof *nb);
    if (!nb)
        return -1;
    if (t->blk) {
        memcpy(nb, t->blk, (unsigned)t->nblk * sizeof *nb);
        mem_free(t->blk);
    }
    t->blk = nb;
    struct blk *k = &t->blk[t->nblk++];
    k->inst = ab->hInst;
    k->id = ab->nID;
    k->std = std;
    k->n = std ? std_count((UINT)ab->nID) : n;
    if (std) {
        int sz = (ab->nID & 1) ? 24 : 16;
        int remake = t->il_own && (t->iw != sz || t->ih != sz);
        t->iw = t->ih = sz;
        if (!t->il || remake)
            remake_list(t);
        else
            add_images(t, k);
        recalc(h, t);
        return start;
    }
    if (!t->il) {
        t->il = ImageList_Create(t->iw, t->ih, ILC_COLORDDB | ILC_MASK, 16, 16);
        t->il_own = 1;
    }
    add_images(t, k);
    InvalidateRect(h, NULL, TRUE);
    return start;
}

/* ------------------------------------------------------------ tooltips */

static void tip_tool(HWND h, struct tb *t, int i, UINT msg)
{
    if (!t->tip || !t->tip_own || is_sep(&t->b[i]))
        return;
    TOOLINFOA ti;
    memset(&ti, 0, sizeof ti);
    ti.cbSize = sizeof ti;
    ti.hwnd = h;
    ti.uId = (UINT_PTR)t->b[i].cmd;
    ti.hinst = cc_inst;
    ti.lpszText = LPSTR_TEXTCALLBACKA;
    ti.rect = t->b[i].r;
    SendMessageA(t->tip, msg, 0, (LPARAM)&ti);
}

static void tip_rects(HWND h, struct tb *t)
{
    for (int i = 0; t->tip && t->tip_own && i < t->n; i++)
        tip_tool(h, t, i, TTM_NEWTOOLRECTA);
}

static void make_tip(HWND h, struct tb *t)
{
    t->tip = CreateWindowExA(0, TOOLTIPS_CLASSA, NULL, WS_POPUP, CW_USEDEFAULT, CW_USEDEFAULT,
                             CW_USEDEFAULT, CW_USEDEFAULT, cc_parent(h), NULL, cc_inst, NULL);
    if (!t->tip)
        return;
    t->tip_own = 1;
    NMTOOLTIPSCREATED nm;
    memset(&nm, 0, sizeof nm);
    nm.hwndToolTips = t->tip;
    notify(h, t, NM_TOOLTIPSCREATED, &nm.hdr);
}

static void relay(struct tb *t, HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (!t->tip)
        return;
    MSG msg = { h, m, wp, lp, 0, { 0, 0 } };
    SendMessageA(t->tip, TTM_RELAYEVENT, 0, (LPARAM)&msg);
}

static int index_of(struct tb *t, int cmd)
{
    for (int i = 0; i < t->n; i++)
        if (t->b[i].cmd == cmd)
            return i;
    return -1;
}

/* A tooltip asks for a button's text: TBN_GETINFOTIP first, then the
 * request itself goes on to the parent. */
static LRESULT tip_text(HWND h, struct tb *t, WPARAM wp, NMHDR *hdr)
{
    int wide = hdr->code == TTN_GETDISPINFOW;
    int i = index_of(t, (int)hdr->idFrom);
    if (t->unicode) {
        NMTBGETINFOTIPW it;
        memset(&it, 0, sizeof it);
        t->tipbufw[0] = 0;
        it.pszText = t->tipbufw;
        it.cchTextMax = 256;
        it.iItem = (int)hdr->idFrom;
        it.lParam = i >= 0 ? (LPARAM)t->b[i].data : 0;
        notify(h, t, TBN_GETINFOTIPW, &it.hdr);
        if (it.pszText && it.pszText[0])
            WideCharToMultiByte(CP_ACP, 0, it.pszText, -1, t->tipbuf, sizeof t->tipbuf, NULL, NULL);
        else
            t->tipbuf[0] = 0;
    } else {
        NMTBGETINFOTIPA it;
        memset(&it, 0, sizeof it);
        t->tipbuf[0] = 0;
        it.pszText = t->tipbuf;
        it.cchTextMax = (int)sizeof t->tipbuf;
        it.iItem = (int)hdr->idFrom;
        it.lParam = i >= 0 ? (LPARAM)t->b[i].data : 0;
        notify(h, t, TBN_GETINFOTIPA, &it.hdr);
        if (it.pszText && it.pszText != t->tipbuf && it.pszText[0])
            strncpy_(t->tipbuf, it.pszText, sizeof t->tipbuf);
        else if (!it.pszText)
            t->tipbuf[0] = 0;
    }
    if (t->tipbuf[0]) {
        if (wide) {
            NMTTDISPINFOW *di = (NMTTDISPINFOW *)hdr;
            MultiByteToWideChar(CP_ACP, 0, t->tipbuf, -1, t->tipbufw, 256);
            di->lpszText = t->tipbufw;
        } else {
            ((NMTTDISPINFOA *)hdr)->lpszText = t->tipbuf;
        }
        return 0;
    }
    HWND p = parent_of(h, t);
    if (!p)
        return 0;
    if (!wide || t->unicode)
        return SendMessageA(p, WM_NOTIFY, wp, (LPARAM)hdr);
    /* an ANSI parent gets TTN_GETDISPINFOA */
    NMTTDISPINFOW *dw = (NMTTDISPINFOW *)hdr;
    NMTTDISPINFOA da;
    memset(&da, 0, sizeof da);
    da.hdr = dw->hdr;
    da.hdr.code = TTN_GETDISPINFOA;
    da.lpszText = da.szText;
    da.hinst = dw->hinst;
    da.uFlags = dw->uFlags;
    da.lParam = dw->lParam;
    LRESULT r = SendMessageA(p, WM_NOTIFY, wp, (LPARAM)&da);
    dw->hinst = da.hinst;
    dw->uFlags = da.uFlags;
    if (da.lpszText && IS_INTRESOURCE(da.lpszText)) {
        dw->lpszText = (LPWSTR)da.lpszText;
    } else if (da.lpszText) {
        MultiByteToWideChar(CP_ACP, 0, da.lpszText, -1, t->tipbufw, 256);
        dw->lpszText = t->tipbufw;
    }
    return r;
}

/* ------------------------------------------------------------ painting */

static int image_of(HWND h, struct tb *t, int i)
{
    struct btn *b = &t->b[i];
    if (b->image != I_IMAGECALLBACK)
        return b->image;
    NMTBDISPINFOW di;
    memset(&di, 0, sizeof di);
    di.dwMask = TBNF_IMAGE;
    di.idCommand = b->cmd;
    di.lParam = b->data;
    di.iImage = -1;
    notify(h, t, TBN_GETDISPINFOW, &di.hdr);
    if (di.dwMask & TBNF_DI_SETITEM)
        b->image = di.iImage;
    return di.iImage;
}

static void draw_btn(HWND h, HDC dc, struct tb *t, int i)
{
    struct btn *b = &t->b[i];
    RECT r = b->r;
    if (rc_empty(&r))
        return;
    int flat = (t->style & TBSTYLE_FLAT) != 0;
    if (is_sep(b)) {
        if (flat && !(b->state & TBSTATE_WRAP)) {
            int x = (r.left + r.right) / 2 - 1;
            RECT s = { x, r.top + 2, x + 2, r.bottom - 2 };
            DrawEdge(dc, &s, EDGE_ETCHED, BF_LEFT);
        }
        return;
    }
    int down = (b->state & TBSTATE_PRESSED) || (i == t->pressed && t->hot_i == i);
    int checked = (b->state & TBSTATE_CHECKED) != 0;
    int enabled = (b->state & TBSTATE_ENABLED) != 0;
    if (!(t->style & TBSTYLE_TRANSPARENT))
        FillRect(dc, &r, GetSysColorBrush(COLOR_3DFACE));
    if (checked && !down) {
        /* the dithered face of a checked button */
        static const WORD pat[8] = { 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA };
        HBITMAP pb = CreateBitmap(8, 8, 1, 1, pat);
        HBRUSH br = CreatePatternBrush(pb);
        COLORREF ot = SetTextColor(dc, GetSysColor(COLOR_3DHILIGHT)), ok = SetBkColor(dc, GetSysColor(COLOR_3DFACE));
        RECT in = r;
        InflateRect(&in, -2, -2);
        FillRect(dc, &in, br);
        SetTextColor(dc, ot);
        SetBkColor(dc, ok);
        DeleteObject(br);
        DeleteObject(pb);
    }
    if (down || checked)
        DrawEdge(dc, &r, flat ? BDR_SUNKENOUTER : EDGE_SUNKEN, BF_RECT);
    else if (!flat)
        DrawEdge(dc, &r, EDGE_RAISED, BF_RECT);
    else if (i == t->hot_i && enabled)
        DrawEdge(dc, &r, BDR_RAISEDINNER, BF_RECT);
    int off = (down || checked) ? 1 : 0;
    const char *txt = has_text(t, b) ? btn_text(t, b) : NULL;
    if ((t->ex & TBSTYLE_EX_MIXEDBUTTONS) && !(b->style & BTNS_SHOWTEXT))
        txt = NULL;
    int list = (t->style & TBSTYLE_LIST) != 0;
    int ix, iy;
    if (list) {
        ix = r.left + t->padx / 2 + off;
        iy = r.top + (r.bottom - r.top - t->ih) / 2 + off;
    } else {
        ix = r.left + (r.right - r.left - t->iw) / 2 + off;
        iy = txt ? r.top + t->pady / 2 + off : r.top + (r.bottom - r.top - t->ih) / 2 + off;
    }
    HIMAGELIST il = t->il;
    if (enabled && i == t->hot_i && t->hot)
        il = t->hot;
    int img = image_of(h, t, i);
    if (il && img >= 0 && img < ImageList_GetImageCount(il)) {
        if (enabled || (t->dis && img < ImageList_GetImageCount(t->dis))) {
            ImageList_Draw(enabled ? il : t->dis, img, dc, ix, iy, ILD_TRANSPARENT);
        } else {
            /* the disabled look: the image's shape embossed */
            HICON ic = ImageList_GetIcon(il, img, 0);
            if (ic) {
                DrawStateA(dc, NULL, NULL, (LPARAM)ic, 0, ix, iy, t->iw, t->ih, DST_ICON | DSS_DISABLED);
                DestroyIcon(ic);
            }
        }
    }
    if (txt) {
        RECT tr;
        UINT fmt = DT_SINGLELINE | DT_END_ELLIPSIS | ((b->style & BTNS_NOPREFIX) ? DT_NOPREFIX : 0);
        if (list) {
            SetRect(&tr, ix + t->iw + 2, r.top + 1 + off, r.right - 1 + off, r.bottom - 1 + off);
            fmt |= DT_LEFT | DT_VCENTER;
        } else {
            SetRect(&tr, r.left + 1 + off, iy + t->ih + 1, r.right - 1 + off, r.bottom - 1 + off);
            fmt |= DT_CENTER | DT_TOP;
        }
        fmt = (fmt & ~t->dtmask) | (t->dtflags & t->dtmask);
        HGDIOBJ o = SelectObject(dc, font_of(t));
        SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        cc_text(dc, txt, &tr, fmt, !enabled);
        SelectObject(dc, o);
    }
}

static void paint(HWND h, struct tb *t, HDC given)
{
    PAINTSTRUCT ps;
    HDC dc = given ? given : BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    if (!(t->style & CCS_NODIVIDER) && !(t->style & TBSTYLE_TRANSPARENT)) {
        RECT d = { 0, 0, c.right, 2 };
        DrawEdge(dc, &d, EDGE_ETCHED, BF_TOP);
    }
    NMTBCUSTOMDRAW cd;
    memset(&cd, 0, sizeof cd);
    cd.nmcd.dwDrawStage = CDDS_PREPAINT;
    cd.nmcd.hdc = dc;
    cd.nmcd.rc = c;
    LRESULT want = notify(h, t, NM_CUSTOMDRAW, &cd.nmcd.hdr);
    if (want & CDRF_SKIPDEFAULT)
        goto done;
    for (int i = 0; i < t->n; i++) {
        if (want & CDRF_NOTIFYITEMDRAW) {
            memset(&cd, 0, sizeof cd);
            cd.nmcd.dwDrawStage = CDDS_ITEMPREPAINT;
            cd.nmcd.hdc = dc;
            cd.nmcd.rc = t->b[i].r;
            cd.nmcd.dwItemSpec = (DWORD_PTR)t->b[i].cmd;
            cd.nmcd.lItemlParam = (LPARAM)t->b[i].data;
            LRESULT r = notify(h, t, NM_CUSTOMDRAW, &cd.nmcd.hdr);
            if (r & CDRF_SKIPDEFAULT)
                continue;
            draw_btn(h, dc, t, i);
            if (r & CDRF_NOTIFYPOSTPAINT) {
                cd.nmcd.dwDrawStage = CDDS_ITEMPOSTPAINT;
                notify(h, t, NM_CUSTOMDRAW, &cd.nmcd.hdr);
            }
        } else {
            draw_btn(h, dc, t, i);
        }
    }
    if (want & CDRF_NOTIFYPOSTPAINT) {
        memset(&cd, 0, sizeof cd);
        cd.nmcd.dwDrawStage = CDDS_POSTPAINT;
        cd.nmcd.hdc = dc;
        cd.nmcd.rc = c;
        notify(h, t, NM_CUSTOMDRAW, &cd.nmcd.hdr);
    }
done:
    if (!given)
        EndPaint(h, &ps);
}

static void erase(HWND h, struct tb *t, HDC dc)
{
    RECT c;
    GetClientRect(h, &c);
    HWND p = GetParent(h);
    if ((t->style & TBSTYLE_TRANSPARENT) && p) {
        /* the parent may paint what is behind the bar */
        POINT o = { 0, 0 }, old;
        MapWindowPoints(h, p, &o, 1);
        OffsetWindowOrgEx(dc, o.x, o.y, &old);
        LRESULT done = SendMessageA(p, WM_ERASEBKGND, (WPARAM)dc, 0);
        SetWindowOrgEx(dc, old.x, old.y, NULL);
        if (done)
            return;         /* a parent that answers 0 left it to the bar */
    }
    FillRect(dc, &c, GetSysColorBrush(COLOR_3DFACE));
}

static void redraw(HWND h, struct tb *t, int i)
{
    if (i >= 0 && i < t->n)
        InvalidateRect(h, &t->b[i].r, TRUE);
}

static int hit(struct tb *t, int x, int y)
{
    POINT p = { x, y };
    for (int i = 0; i < t->n; i++)
        if (!is_sep(&t->b[i]) && PtInRect(&t->b[i].r, p))
            return i;
    return -1;
}

/* ------------------------------------------------------------ buttons */

static void free_btn(struct btn *b)
{
    mem_free(b->own);
    b->own = NULL;
}

static char *wide_copy(const WCHAR *s)
{
    int n = WideCharToMultiByte(CP_ACP, 0, s, -1, NULL, 0, NULL, NULL);
    char *c = mem_alloc((unsigned)(n > 0 ? n : 1));
    if (c) {
        c[0] = 0;
        WideCharToMultiByte(CP_ACP, 0, s, -1, c, n, NULL, NULL);
    }
    return c;
}

static int insert(HWND h, struct tb *t, int at, const BYTE *src, int n, int wide)
{
    if (n <= 0 || !src)
        return FALSE;
    if (t->n + n > t->cap) {
        int cap = t->n + n + 8;
        struct btn *nb = mem_alloc((unsigned)cap * sizeof *nb);
        if (!nb)
            return FALSE;
        if (t->b) {
            memcpy(nb, t->b, (unsigned)t->n * sizeof *nb);
            mem_free(t->b);
        }
        t->b = nb;
        t->cap = cap;
    }
    if (at < 0 || at > t->n)
        at = t->n;
    memmove(&t->b[at + n], &t->b[at], (unsigned)(t->n - at) * sizeof *t->b);
    int size = t->bsize >= 16 ? t->bsize : (int)sizeof(TBBUTTON);
    int text = 0;
    for (int k = 0; k < n; k++) {
        const TBBUTTON *s = (const TBBUTTON *)(src + k * size);
        struct btn *b = &t->b[at + k];
        memset(b, 0, sizeof *b);
        b->image = s->iBitmap;
        b->cmd = s->idCommand;
        b->state = s->fsState;
        b->style = s->fsStyle;
        b->data = size >= 16 ? s->dwData : 0;
        b->text = size >= 20 ? s->iString : -1;
        if (is_sep(b) && b->image <= 0)
            b->image = 8;
        if (wide && b->text >= 0x10000)
            b->own = wide_copy((const WCHAR *)b->text);
        if (btn_text(t, b) || b->text >= 0x10000)
            text = 1;
    }
    t->n += n;
    t->hot_i = -1;
    if (t->pressed >= at)
        t->pressed = -1;
    if (text || t->nstr)
        recalc(h, t);
    else
        relayout(h, t);
    for (int k = 0; k < n; k++)
        tip_tool(h, t, at + k, TTM_ADDTOOLA);
    return TRUE;
}

static int delete(HWND h, struct tb *t, int i)
{
    if (i < 0 || i >= t->n)
        return FALSE;
    cc_event(EVENT_OBJECT_DESTROY, h, i + 1);
    if (DATA(h) != t || i >= t->n)
        return FALSE;
    NMTOOLBARA nm;
    memset(&nm, 0, sizeof nm);
    nm.iItem = t->b[i].cmd;
    notify(h, t, TBN_DELETINGBUTTON, &nm.hdr);
    if (DATA(h) != t || i >= t->n)
        return FALSE;
    tip_tool(h, t, i, TTM_DELTOOLA);
    free_btn(&t->b[i]);
    memmove(&t->b[i], &t->b[i + 1], (unsigned)(t->n - i - 1) * sizeof *t->b);
    t->n--;
    t->hot_i = -1;
    t->pressed = -1;
    relayout(h, t);
    return TRUE;
}

/* The neighbours of i that form its check group. */
static void uncheck_group(HWND h, struct tb *t, int i)
{
    for (int k = i - 1; k >= 0 && (t->b[k].style & BTNS_GROUP); k--)
        if (k != i && (t->b[k].state & TBSTATE_CHECKED)) {
            t->b[k].state &= ~TBSTATE_CHECKED;
            redraw(h, t, k);
        }
    for (int k = i + 1; k < t->n && (t->b[k].style & BTNS_GROUP); k++)
        if (t->b[k].state & TBSTATE_CHECKED) {
            t->b[k].state &= ~TBSTATE_CHECKED;
            redraw(h, t, k);
        }
}

/* WinEvent: button i looks different now */
static void changed(HWND h, int i) { cc_event(EVENT_OBJECT_STATECHANGE, h, i + 1); }

/* NM_LDOWN, NM_CLICK: the mouse button at button i, -1: at none */
static void mouse_notify(HWND h, struct tb *t, int code, int i, LPARAM lp)
{
    NMMOUSE nm;
    memset(&nm, 0, sizeof nm);
    nm.dwItemSpec = i >= 0 && i < t->n ? (DWORD_PTR)t->b[i].cmd : (DWORD_PTR)-1;
    nm.dwItemData = i >= 0 && i < t->n ? t->b[i].data : 0;
    nm.pt.x = GET_X_LPARAM_(lp);
    nm.pt.y = GET_Y_LPARAM_(lp);
    notify(h, t, code, &nm.hdr);
}

static int is_checkgroup(const struct btn *b)
{
    return (b->style & BTNS_CHECKGROUP) == BTNS_CHECKGROUP;
}

static void click(HWND h, struct tb *t, int i)
{
    struct btn *b = &t->b[i];
    if (b->style & BTNS_CHECK) {
        if (is_checkgroup(b)) {
            uncheck_group(h, t, i);
            b->state |= TBSTATE_CHECKED;
        } else {
            b->state ^= TBSTATE_CHECKED;
        }
    }
    redraw(h, t, i);
    changed(h, i);
    HWND p = DATA(h) == t ? parent_of(h, t) : NULL;
    if (p && i < t->n)
        SendMessageA(p, WM_COMMAND, MAKEWPARAM(t->b[i].cmd, BN_CLICKED), (LPARAM)h);
}

/* TB_SETHOTITEM, the mouse and the keyboard: TBN_HOTITEMCHANGE first, which
 * the parent may refuse; a disabled button is announced but does not become
 * hot. A letter chooses the hot button again. */
static int set_hot(HWND h, struct tb *t, int i, DWORD how)
{
    int old = t->hot_i;
    if (!(t->style & TBSTYLE_FLAT) || i >= t->n)
        return old;
    if (i < 0)
        i = -1;
    if (i == old) {
        if (i < 0 || !(how & HICF_ACCELERATOR))
            return old;
        how |= HICF_RESELECT;
    }
    NMTBHOTITEM nm;
    memset(&nm, 0, sizeof nm);
    nm.idOld = old >= 0 ? t->b[old].cmd : 0;
    nm.idNew = i >= 0 ? t->b[i].cmd : 0;
    nm.dwFlags = how | (old < 0 ? HICF_ENTERING : 0) | (i < 0 ? HICF_LEAVING : 0);
    if (notify(h, t, TBN_HOTITEMCHANGE, &nm.hdr) || DATA(h) != t || i >= t->n)
        return old;
    if (i >= 0 && !(t->b[i].state & TBSTATE_ENABLED))
        i = -1;
    t->hot_i = i;
    redraw(h, t, old);
    redraw(h, t, i);
    if (t->focus)
        cc_event(EVENT_OBJECT_FOCUS, h, i + 1);
    return old;
}

/* ------------------------------------------------------ the keyboard */

/* notifications that not every compiler's commctrl.h has */
struct wrap_hot { NMHDR hdr; int start, dir; UINT why; };           /* TBN_WRAPHOTITEM */
struct map_letter { NMHDR hdr; UINT ch; int from, found; };         /* TBN_MAPACCELERATOR */
struct wrap_letter { NMHDR hdr; UINT ch; int found; };              /* TBN_WRAPACCELERATOR */
struct twice_letter { NMHDR hdr; UINT ch; BOOL twice; };            /* TBN_DUPACCELERATOR */

static int can_press(const struct btn *b) { return !is_sep(b) && (b->state & TBSTATE_ENABLED); }

/* A drop-down button opens: the parent shows the menu inside
 * TBN_DROPDOWN. Returns its answer, -1 if the bar is gone. */
static int drop(HWND h, struct tb *t, int i)
{
    changed(h, i);
    if (DATA(h) != t || i >= t->n)
        return -1;
    NMTOOLBARA nm;
    memset(&nm, 0, sizeof nm);
    nm.iItem = t->b[i].cmd;
    nm.rcButton = t->b[i].r;
    int answer = (int)notify(h, t, TBN_DROPDOWN, &nm.hdr);
    if (DATA(h) != t || i >= t->n)
        return -1;
    if (answer != TBDDRET_NODEFAULT)
        changed(h, i);
    return DATA(h) == t && i < t->n ? answer : -1;
}

/* The next button that can be pressed becomes hot. Every step past an end
 * is told to the parent, which may stop there. */
static void step_hot(HWND h, struct tb *t, int dir)
{
    int i = t->hot_i, n = t->n;
    for (int k = 0; k < n; k++) {
        i += dir;
        if (i < 0 || i >= n) {
            i = dir > 0 ? 0 : n - 1;
            struct wrap_hot nm = { .start = i, .dir = dir, .why = HICF_ARROWKEYS };
            if (notify(h, t, TBN_WRAPHOTITEM, &nm.hdr) || DATA(h) != t || t->n != n)
                return;
        }
        if (can_press(&t->b[i]) && !(t->b[i].state & TBSTATE_HIDDEN)) {
            set_hot(h, t, i, HICF_ARROWKEYS);
            return;
        }
    }
}

static void key_down(HWND h, struct tb *t, WPARAM vk, LPARAM lp)
{
    NMKEY nm;
    memset(&nm, 0, sizeof nm);
    nm.nVKey = (UINT)vk;
    nm.uFlags = HIWORD(lp);
    if (notify(h, t, (UINT)NM_KEYDOWN, &nm.hdr) || DATA(h) != t)
        return;
    int i = t->hot_i;
    switch (vk) {
    case VK_UP: case VK_DOWN:
        if (i >= 0 && (t->b[i].style & BTNS_DROPDOWN)) {
            if (can_press(&t->b[i]))
                drop(h, t, i);
            return;
        }
        step_hot(h, t, vk == VK_UP ? -1 : 1);
        return;
    case VK_LEFT: case VK_RIGHT:
        step_hot(h, t, vk == VK_LEFT ? -1 : 1);
        return;
    case VK_RETURN: case VK_SPACE: {
        /* only the command: a check button does not change, and a button
         * that was disabled while hot is pressed too */
        HWND p = i >= 0 ? parent_of(h, t) : NULL;
        if (p)
            SendMessageA(p, WM_COMMAND, MAKEWPARAM(t->b[i].cmd, BN_CLICKED), (LPARAM)h);
        return;
    }
    }
}

static UINT upper(UINT c) { return (UINT)(UINT_PTR)CharUpperA((LPSTR)(UINT_PTR)(BYTE)c); }

/* is c the button's letter: the one after '&', or else the first one? */
static int has_letter(struct tb *t, const struct btn *b, UINT c)
{
    const char *s = is_sep(b) ? NULL : btn_text(t, b), *l = s;
    for (; s && *s; s++)
        if (*s == '&' && *++s != '&') {
            l = s;
            break;
        }
    return l && *l && upper((BYTE)*l) == upper(c);
}

static int map_letter(HWND h, struct tb *t, UINT c, int from)
{
    struct map_letter nm = { .ch = c, .from = from, .found = -1 };
    if (notify(h, t, (UINT)TBN_MAPACCELERATOR, &nm.hdr) && DATA(h) == t && nm.found > from && nm.found < t->n)
        return nm.found;
    for (int i = from + 1; DATA(h) == t && i < t->n; i++)
        if (can_press(&t->b[i]) && has_letter(t, &t->b[i], c))
            return i;
    return -1;
}

/* The button for a letter: the next one after the hot button, then from the
 * start. The parent may choose others. Returns its index (what the parent
 * gave may be none), -1 if there is none; *twice: more than one has it. */
static int find_letter(HWND h, struct tb *t, UINT c, int *twice)
{
    int i = map_letter(h, t, c, t->hot_i);
    *twice = 0;
    if (DATA(h) == t && i < 0 && t->hot_i >= 0) {
        struct wrap_letter nm = { .ch = c, .found = -1 };
        if (notify(h, t, (UINT)TBN_WRAPACCELERATOR, &nm.hdr)) {
            *twice = 1;
            return nm.found;
        }
        for (int k = 0; DATA(h) == t && i < 0 && k < t->n; k++)
            if (can_press(&t->b[k]) && has_letter(t, &t->b[k], c))
                i = k;
    }
    if (DATA(h) != t)
        return -1;
    struct twice_letter nm = { .ch = c };
    if (notify(h, t, (UINT)TBN_DUPACCELERATOR, &nm.hdr)) {
        *twice = nm.twice != 0;
    } else if (DATA(h) == t) {
        int n = 0;
        for (int k = 0; k < t->n; k++)
            n += has_letter(t, &t->b[k], c);
        *twice = n > 1;
        if (!n)
            map_letter(h, t, c, 0);         /* Windows 98 asks again and leaves the answer */
    }
    return i;
}

static void letter(HWND h, struct tb *t, UINT c)
{
    int twice, i = find_letter(h, t, c, &twice);
    if (DATA(h) != t)
        return;
    NMCHAR nm;
    memset(&nm, 0, sizeof nm);
    nm.ch = c;
    nm.dwItemPrev = t->hot_i >= 0 ? (DWORD)t->b[t->hot_i].cmd : (DWORD)-1;
    nm.dwItemNext = i < 0 ? (DWORD)-1 : i < t->n ? (DWORD)t->b[i].cmd : 0;
    if (notify(h, t, (UINT)NM_CHAR, &nm.hdr) || DATA(h) != t || i < 0 || i >= t->n)
        return;
    set_hot(h, t, i, HICF_ACCELERATOR | (twice ? HICF_DUPACCEL : 0));
    if (DATA(h) == t && i < t->n && (t->b[i].style & BTNS_DROPDOWN) && can_press(&t->b[i]))
        drop(h, t, i);
}

/* the first button is hot when the bar gets the keyboard */
static void got_focus(HWND h, struct tb *t)
{
    t->focus = 1;
    for (int i = 0; t->hot_i < 0 && i < t->n; i++)
        if (can_press(&t->b[i]) && !(t->b[i].state & TBSTATE_HIDDEN)) {
            set_hot(h, t, i, HICF_OTHER);
            break;
        }
}

static void set_rows(HWND h, struct tb *t, int rows, int larger, RECT *out)
{
    int n = 0;
    for (int i = 0; i < t->n; i++)
        if (!(t->b[i].state & TBSTATE_HIDDEN))
            n++;
    if (rows < 1)
        rows = 1;
    if (n) {
        int per = (n + rows - 1) / rows;
        if (larger)
            while (per > 1 && (n + per - 1) / per < rows)
                per--;
        int k = 0;
        for (int i = 0; i < t->n; i++) {
            struct btn *b = &t->b[i];
            b->state &= ~TBSTATE_WRAP;
            if (b->state & TBSTATE_HIDDEN)
                continue;
            if (++k % per == 0 && k < n)
                b->state |= TBSTATE_WRAP;
        }
    }
    DWORD st = t->style;
    t->style &= ~TBSTYLE_WRAPABLE;
    relayout(h, t);
    t->style = st;
    if (out) {
        SetRectEmpty(out);
        for (int i = 0; i < t->n; i++)
            UnionRect(out, out, &t->b[i].r);
    }
}

static LRESULT button_info(HWND h, struct tb *t, UINT m, WPARAM wp, TBBUTTONINFOA *bi, int wide)
{
    int get = m == TB_GETBUTTONINFOA || m == TB_GETBUTTONINFOW;
    if (!bi || bi->cbSize != sizeof(TBBUTTONINFOA))
        return get ? -1 : FALSE;
    int i = (bi->dwMask & TBIF_BYINDEX) ? (int)wp : index_of(t, (int)wp);
    if (i < 0 || i >= t->n)
        return get ? -1 : FALSE;
    struct btn *b = &t->b[i];
    if (get) {
        if (bi->dwMask & TBIF_IMAGE) bi->iImage = b->image;
        if (bi->dwMask & TBIF_COMMAND) bi->idCommand = b->cmd;
        if (bi->dwMask & TBIF_STATE) bi->fsState = b->state;
        if (bi->dwMask & TBIF_STYLE) bi->fsStyle = b->style;
        if (bi->dwMask & TBIF_LPARAM) bi->lParam = b->data;
        if (bi->dwMask & TBIF_SIZE) bi->cx = (WORD)(b->cx ? b->cx : b->r.right - b->r.left);
        if ((bi->dwMask & TBIF_TEXT) && bi->pszText && bi->cchText > 0) {
            const char *s = btn_text(t, b);
            if (wide)
                MultiByteToWideChar(CP_ACP, 0, s ? s : "", -1, (LPWSTR)bi->pszText, bi->cchText);
            else
                strncpy_(bi->pszText, s ? s : "", (unsigned)bi->cchText);
        }
        return i;
    }
    if (bi->dwMask & TBIF_COMMAND) {
        tip_tool(h, t, i, TTM_DELTOOLA);
        b->cmd = bi->idCommand;
        tip_tool(h, t, i, TTM_ADDTOOLA);
    }
    if (bi->dwMask & TBIF_IMAGE) b->image = bi->iImage;
    int other = (bi->dwMask & TBIF_STATE) && b->state != bi->fsState;
    if (bi->dwMask & TBIF_STATE) b->state = bi->fsState;
    if (bi->dwMask & TBIF_STYLE) b->style = bi->fsStyle;
    if (bi->dwMask & TBIF_LPARAM) b->data = bi->lParam;
    if (bi->dwMask & TBIF_SIZE) b->cx = bi->cx;
    if ((bi->dwMask & TBIF_TEXT) && bi->pszText) {
        free_btn(b);
        b->own = wide ? wide_copy((LPCWSTR)bi->pszText) : cc_strdup(bi->pszText);
    }
    relayout(h, t);
    if (other)
        changed(h, i);
    return TRUE;
}

static int add_string(HWND h, struct tb *t, WPARAM wp, LPARAM lp, int wide)
{
    char buf[512];
    char *conv = NULL;
    const char *s = (const char *)lp;
    int res = 0;
    if (wp) {
        if (!LoadStringA((HINSTANCE)wp, (UINT)lp, buf, sizeof buf))
            return -1;
        s = buf;
        res = 1;
    } else if (wide && lp) {
        /* a double-0 list of wide strings */
        const WCHAR *w = (const WCHAR *)lp;
        int len = 0;
        while (w[len])
            len += lstrlenW(w + len) + 1;
        int n = WideCharToMultiByte(CP_ACP, 0, w, len + 1, NULL, 0, NULL, NULL);
        conv = mem_alloc((unsigned)(n + 1));
        if (!conv)
            return -1;
        WideCharToMultiByte(CP_ACP, 0, w, len + 1, conv, n, NULL, NULL);
        conv[n] = 0;
        s = conv;
    }
    int first = t->nstr;
    for (; s && *s; s += strlen(s) + 1) {
        char **ns = mem_alloc((unsigned)(t->nstr + 1) * sizeof(char *));
        if (!ns)
            break;
        if (t->strings) {
            memcpy(ns, t->strings, (unsigned)t->nstr * sizeof(char *));
            mem_free(t->strings);
        }
        t->strings = ns;
        t->strings[t->nstr++] = cc_strdup(s);
        if (res)
            break;
    }
    mem_free(conv);
    recalc(h, t);
    return first;
}

static void set_bitmap_size(HWND h, struct tb *t, LPARAM lp)
{
    int w = (short)LOWORD(lp), ht = (short)HIWORD(lp);
    if (w != -1)
        t->iw = imax(w, 1);
    if (ht != -1)
        t->ih = imax(ht, 1);
    if (t->il && t->il_own)
        remake_list(t);
    recalc(h, t);
}

static int state_bit(UINT m)
{
    switch (m) {
    case TB_ENABLEBUTTON: case TB_ISBUTTONENABLED: return TBSTATE_ENABLED;
    case TB_CHECKBUTTON: case TB_ISBUTTONCHECKED: return TBSTATE_CHECKED;
    case TB_PRESSBUTTON: case TB_ISBUTTONPRESSED: return TBSTATE_PRESSED;
    case TB_HIDEBUTTON: case TB_ISBUTTONHIDDEN: return TBSTATE_HIDDEN;
    case TB_INDETERMINATE: case TB_ISBUTTONINDETERMINATE: return TBSTATE_INDETERMINATE;
    default: return TBSTATE_MARKED;
    }
}

static void destroy(HWND h, struct tb *t)
{
    if (t->il && t->il_own)
        ImageList_Destroy(t->il);
    for (int i = 0; i < t->nstr; i++)
        mem_free(t->strings[i]);
    for (int i = 0; i < t->n; i++)
        free_btn(&t->b[i]);
    mem_free(t->strings);
    mem_free(t->b);
    mem_free(t->blk);
    if (t->tip && t->tip_own)
        DestroyWindow(t->tip);
    mem_free(t);
    SET_DATA(h, NULL);
}

LRESULT WINAPI toolbar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tb *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE: {
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        memset(t, 0, sizeof *t);
        t->iw = t->ih = 16;
        t->padx = 7;
        t->pady = 6;
        t->bw = 23;
        t->bh = 22;
        t->maxrows = 1;
        t->bsize = sizeof(TBBUTTON);
        t->pressed = t->hot_i = -1;
        t->style = (DWORD)GetWindowLongA(h, GWL_STYLE);
        SET_DATA(h, t);
        LRESULT r = DefWindowProcA(h, m, wp, lp);
        DWORD st = t->style;
        if (!(st & (CCS_TOP | CCS_BOTTOM)))
            st |= CCS_TOP;
        if (st & TBSTYLE_FLAT)
            st |= TBSTYLE_TRANSPARENT;
        if (st != t->style)
            SetWindowLongA(h, GWL_STYLE, (LONG)st);
        t->style = (DWORD)GetWindowLongA(h, GWL_STYLE);
        margin(t);
        return r;
    }
    case WM_CREATE:
        t->unicode = cc_notifyformat(h);
        /* WS_VISIBLE is set only after WM_CREATE: keep the asked one */
        t->style = (DWORD)GetWindowLongA(h, GWL_STYLE) |
                   (((const CREATESTRUCTA *)lp)->style & WS_VISIBLE);
        if (t->style & TBSTYLE_TOOLTIPS)
            make_tip(h, t);
        autosize(h, t);
        return 0;
    case WM_NCDESTROY:
        destroy(h, t);
        return DefWindowProcA(h, m, wp, lp);
    case WM_STYLECHANGED:
        if ((int)wp == GWL_STYLE) {
            const STYLESTRUCT *ss = (const STYLESTRUCT *)lp;
            DWORD o = t->style;
            t->style = ss->styleNew;
            if ((o ^ t->style) & TBSTYLE_WRAPABLE) {
                for (int i = 0; i < t->n; i++)
                    t->b[i].state &= ~TBSTATE_WRAP;
                recalc(h, t);
            } else {
                relayout(h, t);
            }
        }
        return 0;
    case WM_SIZE:
        layout(h, t);
        return 0;
    case WM_PAINT:
    case WM_PRINTCLIENT:
        paint(h, t, (HDC)wp);
        return 0;
    case WM_ERASEBKGND:
        erase(h, t, (HDC)wp);
        return 1;
    case WM_SETFONT:
        t->font = (HFONT)wp;
        for (int i = 0; i < t->n; i++)
            if (has_text(t, &t->b[i])) {
                recalc(h, t);
                break;
            }
        if (LOWORD(lp))
            InvalidateRect(h, NULL, TRUE);
        return 1;
    case WM_GETFONT:
        return (LRESULT)t->font;
    case WM_NOTIFY: {
        NMHDR *hdr = (NMHDR *)lp;
        if (!hdr)
            return 0;
        if (hdr->code == TTN_GETDISPINFOA || hdr->code == TTN_GETDISPINFOW)
            return tip_text(h, t, wp, hdr);
        HWND p = parent_of(h, t);
        return p ? SendMessageA(p, WM_NOTIFY, wp, lp) : 0;
    }
    case WM_NOTIFYFORMAT:
        if (lp == NF_REQUERY)
            t->unicode = cc_notifyformat(h);
        return t->unicode ? NFR_UNICODE : NFR_ANSI;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        relay(t, h, m, wp, lp);
        int i = hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        if (i < 0) {
            mouse_notify(h, t, NM_LDOWN, i, lp);
            return 0;
        }
        t->dropped = 0;
        if ((t->b[i].style & BTNS_DROPDOWN) && (t->b[i].state & TBSTATE_ENABLED) &&
            (!(t->ex & TBSTYLE_EX_DRAWDDARROWS) || GET_X_LPARAM_(lp) >= t->b[i].r.right - ARROW)) {
            int answer = drop(h, t, i);
            if (answer == TBDDRET_DEFAULT)
                mouse_notify(h, t, NM_LDOWN, i, lp);
            if (answer == TBDDRET_DEFAULT || answer < 0)
                return 0;
            t->dropped = 1;                 /* any other answer: it is pressed as well */
        }
        t->pressed = i;
        SetCapture(h);
        if ((t->b[i].state & TBSTATE_ENABLED) && !t->dropped) {      /* a disabled one is only told of */
            t->b[i].state |= TBSTATE_PRESSED;
            redraw(h, t, i);
            changed(h, i);
        }
        if (DATA(h) != t || i >= t->n)
            return 0;
        NMTOOLBARA nm;
        memset(&nm, 0, sizeof nm);
        nm.iItem = t->b[i].cmd;
        notify(h, t, TBN_BEGINDRAG, &nm.hdr);
        if (DATA(h) == t)
            mouse_notify(h, t, NM_LDOWN, i, lp);
        return 0;
    }
    case WM_MOUSEMOVE: {
        relay(t, h, m, wp, lp);
        int i = hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        if (t->pressed >= 0 && t->dropped)
            return 0;
        if (t->pressed >= 0) {
            struct btn *b = &t->b[t->pressed];
            BYTE o = b->state;
            if (i == t->pressed && (b->state & TBSTATE_ENABLED))
                b->state |= TBSTATE_PRESSED;
            else
                b->state &= ~TBSTATE_PRESSED;
            if (o != b->state) {
                redraw(h, t, t->pressed);
                if (!(b->state & TBSTATE_PRESSED)) {
                    NMTOOLBARA nm;
                    memset(&nm, 0, sizeof nm);
                    nm.iItem = b->cmd;
                    notify(h, t, TBN_DRAGOUT, &nm.hdr);
                }
                if (DATA(h) == t && t->pressed >= 0)
                    changed(h, t->pressed);
            }
        } else if (i != t->hot_i && (i >= 0 || !t->anchor)) {
            set_hot(h, t, i, HICF_MOUSE);
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        if (t->pressed < 0 && !t->anchor)
            set_hot(h, t, -1, HICF_MOUSE);
        return 0;
    case WM_LBUTTONUP: {
        relay(t, h, m, wp, lp);
        int i = t->pressed, at = hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)), clicked = i < 0;
        t->pressed = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (i >= 0 && i < t->n) {
            BYTE was = t->b[i].state;
            t->b[i].state &= ~TBSTATE_PRESSED;
            redraw(h, t, i);
            NMTOOLBARA nm;
            memset(&nm, 0, sizeof nm);
            nm.iItem = t->b[i].cmd;
            notify(h, t, TBN_ENDDRAG, &nm.hdr);
            clicked = DATA(h) == t && i < t->n && at == i && ((was & TBSTATE_PRESSED) || t->dropped);
            if (clicked)
                click(h, t, i);
        }
        if (clicked && DATA(h) == t)
            mouse_notify(h, t, NM_CLICK, at, lp);
        return 0;
    }
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_KEYDOWN:
        key_down(h, t, wp, lp);
        return 0;
    case WM_CHAR: case WM_SYSCHAR:
        letter(h, t, (UINT)wp);
        return 0;
    case WM_SETFOCUS:
        got_focus(h, t);
        return 0;
    case WM_KILLFOCUS:
        t->focus = 0;
        set_hot(h, t, -1, HICF_OTHER);
        return 0;
    case WM_CAPTURECHANGED:
        if (t->pressed >= 0 && t->pressed < t->n && (HWND)lp != h) {
            t->b[t->pressed].state &= ~TBSTATE_PRESSED;
            redraw(h, t, t->pressed);
            t->pressed = -1;
        }
        return 0;
    case WM_RBUTTONUP: {
        NMHDR nm;
        cc_notify(h, NM_RCLICK, &nm);
        return 0;
    }

    case TB_BUTTONSTRUCTSIZE:
        t->bsize = (int)wp;
        return 0;
    case TB_ADDBITMAP:
        return add_bitmap(h, t, (int)wp, (const TBADDBITMAP *)lp);
    case TB_LOADIMAGES: {
        TBADDBITMAP ab = { (HINSTANCE)lp, (UINT_PTR)wp };
        return add_bitmap(h, t, 0, &ab);
    }
    case TB_REPLACEBITMAP: {
        TBREPLACEBITMAP *rb = (TBREPLACEBITMAP *)lp;
        if (!rb)
            return FALSE;
        for (int i = 0; i < t->nblk; i++) {
            struct blk *k = &t->blk[i];
            if (k->inst == rb->hInstOld && k->id == rb->nIDOld) {
                k->inst = rb->hInstNew;
                k->id = rb->nIDNew;
                if (rb->nButtons > 0)
                    k->n = rb->nButtons;
                if (t->il_own)
                    remake_list(t);
                InvalidateRect(h, NULL, TRUE);
                return TRUE;
            }
        }
        return FALSE;
    }
    case TB_ADDBUTTONSA:
    case TB_ADDBUTTONSW: {
        int ok = insert(h, t, -1, (const BYTE *)lp, (int)wp, m == TB_ADDBUTTONSW);
        if (ok && wp == 1)
            cc_event(EVENT_OBJECT_CREATE, h, 1);
        else if (ok)
            cc_event(EVENT_OBJECT_REORDER, h, 0);
        return ok;
    }
    case TB_INSERTBUTTONA:
    case TB_INSERTBUTTONW: {
        int ok = insert(h, t, (int)wp, (const BYTE *)lp, 1, m == TB_INSERTBUTTONW);
        if (ok)
            cc_event(EVENT_OBJECT_CREATE, h, 1);    /* Windows 98 says 1 for any place */
        return ok;
    }
    case TB_DELETEBUTTON:
        return delete(h, t, (int)wp);
    case TB_MOVEBUTTON: {
        int from = (int)wp, to = (int)lp;
        if (from < 0 || from >= t->n || to < 0)
            return FALSE;
        if (to >= t->n)
            to = t->n - 1;
        struct btn b = t->b[from];
        if (from < to)
            memmove(&t->b[from], &t->b[from + 1], (unsigned)(to - from) * sizeof b);
        else
            memmove(&t->b[to + 1], &t->b[to], (unsigned)(from - to) * sizeof b);
        t->b[to] = b;
        t->hot_i = -1;
        relayout(h, t);
        return TRUE;
    }
    case TB_BUTTONCOUNT:
        return t->n;
    case TB_GETBUTTON: {
        int i = (int)wp;
        TBBUTTON *o = (TBBUTTON *)lp;
        if (i < 0 || i >= t->n || !o)
            return FALSE;
        o->iBitmap = t->b[i].image;
        o->idCommand = t->b[i].cmd;
        o->fsState = t->b[i].state;
        o->fsStyle = t->b[i].style;
        o->dwData = t->b[i].data;
        o->iString = t->b[i].own ? (INT_PTR)t->b[i].own : t->b[i].text;
        return TRUE;
    }
    case TB_COMMANDTOINDEX:
        return index_of(t, (int)wp);
    case TB_ENABLEBUTTON: case TB_CHECKBUTTON: case TB_PRESSBUTTON: case TB_HIDEBUTTON:
    case TB_INDETERMINATE: case TB_MARKBUTTON: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return FALSE;
        BYTE bit = (BYTE)state_bit(m), old = t->b[i].state;
        if (LOWORD(lp))
            t->b[i].state |= bit;
        else
            t->b[i].state &= ~bit;
        if (m == TB_CHECKBUTTON && LOWORD(lp) && is_checkgroup(&t->b[i]))
            uncheck_group(h, t, i);
        if (m == TB_ENABLEBUTTON && !LOWORD(lp))
            t->b[i].state &= ~TBSTATE_PRESSED;
        if (old != t->b[i].state) {
            if (m == TB_HIDEBUTTON)
                relayout(h, t);
            else
                redraw(h, t, i);
            changed(h, i);
        }
        return TRUE;
    }
    case TB_ISBUTTONENABLED: case TB_ISBUTTONCHECKED: case TB_ISBUTTONPRESSED: case TB_ISBUTTONHIDDEN:
    case TB_ISBUTTONINDETERMINATE: case TB_ISBUTTONHIGHLIGHTED: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return -1;
        return (t->b[i].state & state_bit(m)) != 0;
    }
    case TB_SETSTATE: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return FALSE;
        int hide = (t->b[i].state ^ LOWORD(lp)) & TBSTATE_HIDDEN, other = t->b[i].state != (BYTE)LOWORD(lp);
        t->b[i].state = (BYTE)LOWORD(lp);
        if (hide)
            recalc(h, t);
        else
            redraw(h, t, i);
        if (other)
            changed(h, i);
        return TRUE;
    }
    case TB_GETSTATE: {
        int i = index_of(t, (int)wp);
        return i < 0 ? -1 : t->b[i].state;
    }
    case TB_SETCMDID:
        if ((int)wp < 0 || (int)wp >= t->n)
            return FALSE;
        tip_tool(h, t, (int)wp, TTM_DELTOOLA);
        t->b[wp].cmd = (int)lp;
        tip_tool(h, t, (int)wp, TTM_ADDTOOLA);
        return TRUE;
    case TB_CHANGEBITMAP: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return FALSE;
        t->b[i].image = (int)(short)LOWORD(lp);
        redraw(h, t, i);
        return TRUE;
    }
    case TB_GETBITMAP: {
        int i = index_of(t, (int)wp);
        return i < 0 ? -1 : t->b[i].image;
    }
    case TB_GETBITMAPFLAGS:
        return 0;
    case TB_SETBUTTONSIZE: {
        int w = LOWORD(lp), ht = HIWORD(lp);
        t->bw = imax(w, t->iw + t->padx);
        t->bh = imax(ht, t->ih + t->pady);
        margin(t);
        relayout(h, t);
        return TRUE;
    }
    case TB_GETBUTTONSIZE:
        return MAKELONG(t->bw, t->bh);
    case TB_SETBUTTONWIDTH:
        t->cxmin = LOWORD(lp);
        t->cxmax = HIWORD(lp);
        recalc(h, t);
        return TRUE;
    case TB_SETBITMAPSIZE:
        set_bitmap_size(h, t, lp);
        return TRUE;
    case TB_SETPADDING: {
        LRESULT o = MAKELONG(t->padx, t->pady);
        t->padx = (short)LOWORD(lp);
        t->pady = (short)HIWORD(lp);
        return o;
    }
    case TB_GETPADDING:
        return MAKELONG(t->padx, t->pady);
    case TB_SETINDENT:
        t->indent = (int)wp;
        relayout(h, t);
        return TRUE;
    case TB_SETMAXTEXTROWS:
        t->maxrows = (int)wp;
        recalc(h, t);
        return TRUE;
    case TB_GETTEXTROWS:
        return t->maxrows;
    case TB_SETDRAWTEXTFLAGS: {
        UINT o = t->dtflags;
        t->dtflags = (t->dtflags & ~(UINT)wp) | ((UINT)lp & (UINT)wp);
        t->dtmask |= (UINT)wp;
        return o;
    }
    case TB_AUTOSIZE:
        autosize(h, t);
        InvalidateRect(h, NULL, TRUE);
        return 0;
    case TB_GETITEMRECT: {
        int i = (int)wp;
        if (i < 0 || i >= t->n || !lp)
            return FALSE;
        *(RECT *)lp = t->b[i].r;
        return TRUE;
    }
    case TB_GETRECT: {
        int i = index_of(t, (int)wp);
        if (i < 0 || !lp)
            return FALSE;
        *(RECT *)lp = t->b[i].r;
        return TRUE;
    }
    case TB_GETMAXSIZE: {
        SIZE *s = (SIZE *)lp;
        if (!s)
            return FALSE;
        s->cx = s->cy = 0;
        for (int i = 0; i < t->n; i++) {
            if (t->b[i].state & TBSTATE_HIDDEN)
                continue;
            s->cx = imax(s->cx, t->b[i].r.right);
            s->cy = imax(s->cy, t->b[i].r.bottom);
        }
        return TRUE;
    }
    case TB_HITTEST: {
        POINT *p = (POINT *)lp;
        if (!p)
            return -1;
        for (int i = 0; i < t->n; i++)
            if (PtInRect(&t->b[i].r, *p))
                return is_sep(&t->b[i]) ? -i - 1 : i;
        return -t->n - 1;
    }
    case TB_GETROWS:
        return t->rows;
    case TB_SETROWS:
        set_rows(h, t, LOWORD(wp), HIWORD(wp), (RECT *)lp);
        return 0;
    case TB_SETIMAGELIST: {
        HIMAGELIST o = t->il, n = (HIMAGELIST)lp;
        t->il = n;
        t->il_own = 0;
        int cx = 1, cy = 1;
        if (n)
            ImageList_GetIconSize(n, &cx, &cy);
        if (cx != t->iw || cy != t->ih) {
            /* the height always follows, the width only grows */
            t->iw = cx;
            t->ih = cy;
            int w, ht;
            measure(h, t, &w, &ht);
            t->bh = ht;
            t->bw = imax(t->bw, w);
            margin(t);
        }
        relayout(h, t);
        return (LRESULT)o;
    }
    case TB_GETIMAGELIST:
        return (LRESULT)t->il;
    case TB_SETDISABLEDIMAGELIST: {
        HIMAGELIST o = t->dis;
        t->dis = (HIMAGELIST)lp;
        return (LRESULT)o;
    }
    case TB_GETDISABLEDIMAGELIST:
        return (LRESULT)t->dis;
    case TB_SETHOTIMAGELIST: {
        HIMAGELIST o = t->hot;
        t->hot = (HIMAGELIST)lp;
        return (LRESULT)o;
    }
    case TB_GETHOTIMAGELIST:
        return (LRESULT)t->hot;
    case TB_ADDSTRINGA:
    case TB_ADDSTRINGW:
        return add_string(h, t, wp, lp, m == TB_ADDSTRINGW);
    case TB_GETBUTTONTEXTA:
    case TB_GETBUTTONTEXTW: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return -1;
        const char *s = btn_text(t, &t->b[i]);
        if (!s)
            s = "";
        if (m == TB_GETBUTTONTEXTW) {
            int n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0) - 1;
            if (lp)
                MultiByteToWideChar(CP_ACP, 0, s, -1, (LPWSTR)lp, n + 1);
            return n;
        }
        if (lp)
            lstrcpyA((char *)lp, s);
        return (LRESULT)strlen(s);
    }
    case TB_SETTOOLTIPS:
        t->tip = (HWND)wp;
        t->tip_own = 0;
        return 0;
    case TB_GETTOOLTIPS:
        return (LRESULT)t->tip;
    case TB_SETPARENT: {
        HWND o = parent_of(h, t);
        t->notify = (HWND)wp;
        return (LRESULT)o;
    }
    case TB_SETEXTENDEDSTYLE: {
        DWORD o = t->ex;
        t->ex = (DWORD)lp;
        if ((o ^ t->ex) & TBSTYLE_EX_MIXEDBUTTONS)
            recalc(h, t);
        else
            relayout(h, t);
        return o;
    }
    case TB_GETEXTENDEDSTYLE:
        return t->ex;
    case TB_SETSTYLE: {
        DWORD o = t->style;
        t->style = (DWORD)lp;
        if ((o ^ t->style) & TBSTYLE_WRAPABLE) {
            for (int i = 0; i < t->n; i++)
                t->b[i].state &= ~TBSTATE_WRAP;
            recalc(h, t);
        } else {
            relayout(h, t);
        }
        return 0;
    }
    case TB_GETSTYLE:
        return t->style;
    case TB_GETHOTITEM:
        return t->hot_i;
    case TB_SETHOTITEM:
        return set_hot(h, t, (int)wp, HICF_OTHER);
    case TB_SETANCHORHIGHLIGHT: {
        int o = t->anchor;
        t->anchor = wp != 0;
        return o;
    }
    case TB_GETANCHORHIGHLIGHT:
        return t->anchor;
    case TB_MAPACCELERATORA: case TB_MAPACCELERATORW: {
        int twice, i = find_letter(h, t, (UINT)wp, &twice);
        if (DATA(h) != t || i < 0 || i >= t->n)
            return FALSE;
        if (lp)
            *(UINT *)lp = (UINT)t->b[i].cmd;
        return TRUE;
    }
    case TB_GETBUTTONINFOA: case TB_SETBUTTONINFOA:
        return button_info(h, t, m, wp, (TBBUTTONINFOA *)lp, 0);
    case TB_GETBUTTONINFOW: case TB_SETBUTTONINFOW:
        return button_info(h, t, m, wp, (TBBUTTONINFOA *)lp, 1);
    case CCM_SETUNICODEFORMAT: {
        int o = t->unicode;
        t->unicode = wp != 0;
        return o;
    }
    case CCM_GETUNICODEFORMAT:
        return t->unicode;
    case CCM_SETVERSION:
    case CCM_GETVERSION:
        return 0;
    case TB_CUSTOMIZE: case TB_SAVERESTOREA: case TB_SAVERESTOREW:
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

EXPORT HWND WINAPI CreateToolbarEx(HWND parent, DWORD style, UINT id, int nbitmaps, HINSTANCE binst, UINT_PTR bid,
                                   LPCTBBUTTON buttons, int n, int bw, int bh, int iw, int ih, UINT size)
{
    HWND h = CreateWindowExA(0, TOOLBARCLASSNAMEA, NULL, style | WS_CHILD, 0, 0, 100, 30, parent,
                             (HMENU)(UINT_PTR)id, cc_inst, NULL);
    if (!h)
        return NULL;
    SendMessageA(h, TB_BUTTONSTRUCTSIZE, size, 0);
    /* 0 or -1 picks the default bitmap size; a button size given makes
     * the bitmap that size (as in Windows) */
    if (iw < 0)
        iw = 16;
    if (ih < 0)
        ih = 16;
    if (!iw || !ih)
        iw = ih = 16;
    SendMessageA(h, TB_SETBITMAPSIZE, 0, MAKELONG(iw, ih));
    if (bw < 0)
        bw = iw;
    if (bh < 0)
        bh = ih;
    if (bw && bh)
        SendMessageA(h, TB_SETBITMAPSIZE, 0, MAKELONG(bw, bh));
    if (nbitmaps > 0) {
        TBADDBITMAP ab = { binst, bid };
        SendMessageA(h, TB_ADDBITMAP, (WPARAM)nbitmaps, (LPARAM)&ab);
    }
    if (buttons && n > 0)
        SendMessageA(h, TB_ADDBUTTONSA, (WPARAM)n, (LPARAM)buttons);
    SendMessageA(h, TB_AUTOSIZE, 0, 0);
    return h;
}

EXPORT HWND WINAPI CreateToolbar(HWND parent, DWORD style, UINT id, int nbitmaps, HINSTANCE binst, UINT_PTR bid,
                                 LPCTBBUTTON buttons, int n)
{
    return CreateToolbarEx(parent, style, id, nbitmaps, binst, bid, buttons, n, 0, 0, 0, 0, 16);
}
