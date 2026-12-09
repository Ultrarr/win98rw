/* COMCTL32.DLL for win98rw: the toolbar (ToolbarWindow32).
 *
 * Buttons come from TB_ADDBUTTONS / TB_INSERTBUTTON (TBBUTTON), their
 * images from TB_ADDBITMAP (kept in an image list of its own, masked on
 * the button face colour) or from TB_SETIMAGELIST. Separators, check
 * buttons and check groups, enabled/checked/pressed/hidden states, text
 * from TB_ADDSTRING, TBSTYLE_FLAT (no frame until pressed or checked),
 * WM_COMMAND to the parent on a click, and tooltips through
 * TTN_NEEDTEXT (TBSTYLE_TOOLTIPS): the toolbar asks its parent for the
 * text after the mouse rests on a button and shows it in a
 * tooltips_class32 window. The bar places itself at the top (CCS_TOP) or
 * bottom of the parent on TB_AUTOSIZE and WM_SIZE unless CCS_NORESIZE.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"
#include "res.h"

struct btn {
    int image, cmd;
    BYTE state, style;
    DWORD_PTR data;
    INT_PTR text;           /* string index or pointer */
    RECT r;
};

struct tb {
    struct btn *b;
    int n, cap;
    int bw, bh;             /* button size */
    int iw, ih;             /* bitmap size */
    HIMAGELIST own, il, dis, hot;
    char **strings;
    int nstr;
    int pressed, hot_i;     /* indices or -1 */
    int tip_i;
    HWND tip, notify;
    HFONT font;
    DWORD ex;
    int rows;
};

#define TIMER_TIP 1

static int is_sep(struct btn *b) { return (b->style & TBSTYLE_SEP) != 0; }

static const char *btn_text(struct tb *t, struct btn *b)
{
    if (b->text >= 0 && b->text < t->nstr)
        return t->strings[b->text];
    if (b->text >= 0x10000)
        return (const char *)b->text;
    return NULL;
}

static int text_h(HWND h, struct tb *t)
{
    int any = 0;
    for (int i = 0; i < t->n; i++)
        if (btn_text(t, &t->b[i]))
            any = 1;
    if (!any)
        return 0;
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return tm.tmHeight + 2;
}

static void layout(HWND h, struct tb *t)
{
    int th = text_h(h, t);
    int bh = imax(t->bh, t->ih + 7 + th), bw = t->bw;
    if (th)
        bw = imax(bw, t->iw + 16);
    RECT c;
    GetClientRect(h, &c);
    int wrap = (GetWindowLongA(h, GWL_STYLE) & TBSTYLE_WRAPABLE) != 0;
    int x = 0, y = 2;
    t->rows = 1;
    for (int i = 0; i < t->n; i++) {
        struct btn *b = &t->b[i];
        if (b->state & TBSTATE_HIDDEN) {
            SetRectEmpty(&b->r);
            continue;
        }
        int w = is_sep(b) ? (b->image > 0 ? b->image : 8) : bw;
        if (wrap && x + w > c.right && x > 0) {
            x = 0;
            y += bh;
            t->rows++;
        }
        SetRect(&b->r, x, y, x + w, y + bh);
        x += w;
        if (b->state & TBSTATE_WRAP) {
            x = 0;
            y += bh + (is_sep(b) ? 6 : 0);
            t->rows++;
        }
    }
}

static int bar_height(HWND h, struct tb *t)
{
    layout(h, t);
    int bottom = 0;
    for (int i = 0; i < t->n; i++)
        bottom = imax(bottom, t->b[i].r.bottom);
    if (!bottom)
        bottom = imax(t->bh, t->ih + 7) + 2;
    return bottom + 2;
}

static void autosize(HWND h, struct tb *t)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if (st & CCS_NORESIZE) {
        layout(h, t);
        return;
    }
    HWND p = GetParent(h);
    RECT r;
    if (!p || !GetClientRect(p, &r))
        return;
    int ht = bar_height(h, t);
    if ((st & CCS_BOTTOM) == CCS_BOTTOM)
        SetWindowPos(h, NULL, 0, r.bottom - ht, r.right, ht, SWP_NOZORDER | SWP_NOACTIVATE);
    else
        SetWindowPos(h, NULL, 0, 0, r.right, ht, SWP_NOZORDER | SWP_NOACTIVATE);
    layout(h, t);
}

static void draw_btn(HWND h, HDC dc, struct tb *t, int i)
{
    struct btn *b = &t->b[i];
    RECT r = b->r;
    if (rc_empty(&r))
        return;
    int flat = (GetWindowLongA(h, GWL_STYLE) & TBSTYLE_FLAT) != 0;
    if (is_sep(b)) {
        if (flat) {
            int x = (r.left + r.right) / 2 - 1;
            RECT s = { x, r.top + 2, x + 2, r.bottom - 2 };
            DrawEdge(dc, &s, EDGE_ETCHED, BF_LEFT);
        }
        return;
    }
    int down = (b->state & TBSTATE_PRESSED) || (i == t->pressed && t->hot_i == i);
    int checked = (b->state & TBSTATE_CHECKED) != 0;
    int enabled = (b->state & TBSTATE_ENABLED) != 0;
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
    const char *txt = btn_text(t, b);
    int ix = r.left + (r.right - r.left - t->iw) / 2 + off, iy = r.top + 3 + off;
    if (!txt)
        iy = r.top + (r.bottom - r.top - t->ih) / 2 + off;
    HIMAGELIST il = t->il ? t->il : t->own;
    if (il && b->image >= 0 && b->image < ImageList_GetImageCount(il)) {
        if (enabled || (t->dis && b->image < ImageList_GetImageCount(t->dis))) {
            ImageList_Draw(enabled ? il : t->dis, b->image, dc, ix, iy, ILD_TRANSPARENT);
        } else {
            /* the disabled look: the image's shape embossed */
            HICON ic = ImageList_GetIcon(il, b->image, 0);
            if (ic) {
                DrawStateA(dc, NULL, NULL, (LPARAM)ic, 0, ix, iy, t->iw, t->ih, DST_ICON | DSS_DISABLED);
                DestroyIcon(ic);
            }
        }
    }
    if (txt) {
        RECT tr = { r.left + 1 + off, iy + t->ih + 1, r.right - 1 + off, r.bottom - 1 + off };
        HGDIOBJ o = SelectObject(dc, t->font ? t->font : cc_font());
        SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
        cc_text(dc, txt, &tr, DT_CENTER | DT_TOP | DT_SINGLELINE | DT_NOPREFIX, !enabled);
        SelectObject(dc, o);
    }
}

static void paint(HWND h, struct tb *t)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    FillRect(dc, &c, GetSysColorBrush(COLOR_3DFACE));
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if (!(st & CCS_NODIVIDER)) {
        RECT d = { 0, 0, c.right, 2 };
        DrawEdge(dc, &d, EDGE_ETCHED, BF_TOP);
    }
    for (int i = 0; i < t->n; i++)
        draw_btn(h, dc, t, i);
    EndPaint(h, &ps);
}

static void redraw(HWND h, struct tb *t, int i)
{
    if (i >= 0 && i < t->n)
        InvalidateRect(h, &t->b[i].r, TRUE);
}

static int index_of(struct tb *t, int cmd)
{
    for (int i = 0; i < t->n; i++)
        if (t->b[i].cmd == cmd && !is_sep(&t->b[i]))
            return i;
    return -1;
}

static int hit(struct tb *t, int x, int y)
{
    POINT p = { x, y };
    for (int i = 0; i < t->n; i++)
        if (!is_sep(&t->b[i]) && PtInRect(&t->b[i].r, p))
            return i;
    return -1;
}

static int insert(HWND h, struct tb *t, int at, const TBBUTTON *src, int n)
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
    for (int k = 0; k < n; k++) {
        struct btn *b = &t->b[at + k];
        memset(b, 0, sizeof *b);
        b->image = src[k].iBitmap;
        b->cmd = src[k].idCommand;
        b->state = src[k].fsState;
        b->style = src[k].fsStyle;
        b->data = src[k].dwData;
        b->text = src[k].iString;
    }
    t->n += n;
    layout(h, t);
    InvalidateRect(h, NULL, TRUE);
    return TRUE;
}

static int add_bitmap(struct tb *t, int n, const TBADDBITMAP *ab)
{
    if (!ab)
        return -1;
    if (!t->own)
        t->own = ImageList_Create(t->iw, t->ih, ILC_COLOR | ILC_MASK, 16, 16);
    int first = ImageList_GetImageCount(t->own);
    HBITMAP bm = NULL;
    int del = 0;
    if (ab->hInst == HINST_COMMCTRL) {
        /* the standard images (comctl32.rc): the strip of the list's
         * height, all its images whatever n says, as in Windows */
        UINT id = (UINT)ab->nID;
        static const int count[10] = { 15, 15, 0, 0, 13, 13, 0, 0, 5, 5 };
        if (id > 9 || !count[id]) {
            ImageList_SetImageCount(t->own, (UINT)(first + (n > 0 ? n : 15)));
            return first;       /* unknown: blank slots keep the program's numbering */
        }
        int cx, cy;
        ImageList_GetIconSize(t->own, &cx, &cy);
        UINT res = IDB_TB_BASE + id + (!(id & 1) && cy < 16 ? 16 : 0);
        bm = LoadBitmapA(cc_inst, MAKEINTRESOURCEA(res));
        if (!bm) {
            ImageList_SetImageCount(t->own, (UINT)(first + count[id]));
            return first;
        }
        ImageList_AddMasked(t->own, bm, RGB(192, 192, 192));
        DeleteObject(bm);
        ImageList_SetImageCount(t->own, (UINT)(first + count[id]));
        return first;
    }
    if (ab->hInst) {
        bm = LoadBitmapA(ab->hInst, (LPCSTR)ab->nID);
        del = 1;
    } else {
        bm = (HBITMAP)ab->nID;
    }
    if (!bm)
        return -1;
    BITMAP b;
    GetObjectA(bm, sizeof b, &b);
    if (n <= 0)
        n = b.bmWidth / t->iw;
    /* the button face colour (light gray) is transparent */
    ImageList_AddMasked(t->own, bm, RGB(192, 192, 192));
    int got = ImageList_GetImageCount(t->own) - first;
    if (got > n)
        ImageList_SetImageCount(t->own, (UINT)(first + n));
    if (del)
        DeleteObject(bm);
    return first;
}

static void show_tip(HWND h, struct tb *t, int i)
{
    if (!(GetWindowLongA(h, GWL_STYLE) & TBSTYLE_TOOLTIPS) || i < 0)
        return;
    NMTTDISPINFOA di;
    memset(&di, 0, sizeof di);
    di.hdr.hwndFrom = t->tip ? t->tip : h;
    di.hdr.idFrom = (UINT_PTR)t->b[i].cmd;
    di.hdr.code = TTN_NEEDTEXTA;
    di.lpszText = di.szText;
    SendMessageA(t->notify ? t->notify : GetParent(h), WM_NOTIFY, (WPARAM)t->b[i].cmd, (LPARAM)&di);
    char buf[256];
    const char *s = di.lpszText;
    if (IS_INTRESOURCE(s) && s) {
        if (!LoadStringA(di.hinst, (UINT)(UINT_PTR)s, buf, sizeof buf))
            return;
        s = buf;
    }
    if (!s || !*s)
        return;
    if (!t->tip)
        t->tip = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOOLTIPS_CLASSA, NULL, WS_POPUP, 0, 0, 0, 0, h, NULL, cc_inst, NULL);
    if (!t->tip)
        return;
    POINT p;
    GetCursorPos(&p);
    SendMessageA(t->tip, WM_SETTEXT, 0, (LPARAM)s);
    SendMessageA(t->tip, WM_USER + 200, 0, MAKELPARAM(p.x, p.y + 20));   /* ours: show at */
}

static void hide_tip(struct tb *t)
{
    if (t->tip)
        ShowWindow(t->tip, SW_HIDE);
}

static void click(HWND h, struct tb *t, int i)
{
    struct btn *b = &t->b[i];
    if (b->style & TBSTYLE_CHECK) {
        if ((b->style & TBSTYLE_GROUP) == TBSTYLE_GROUP && (b->style & TBSTYLE_CHECKGROUP) == TBSTYLE_CHECKGROUP) {
            /* a group: the neighbours with the group style */
            for (int k = i - 1; k >= 0 && !is_sep(&t->b[k]) && (t->b[k].style & TBSTYLE_GROUP); k--)
                if (t->b[k].state & TBSTATE_CHECKED) { t->b[k].state &= ~TBSTATE_CHECKED; redraw(h, t, k); }
            for (int k = i + 1; k < t->n && !is_sep(&t->b[k]) && (t->b[k].style & TBSTYLE_GROUP); k++)
                if (t->b[k].state & TBSTATE_CHECKED) { t->b[k].state &= ~TBSTATE_CHECKED; redraw(h, t, k); }
            b->state |= TBSTATE_CHECKED;
        } else {
            b->state ^= TBSTATE_CHECKED;
        }
    }
    redraw(h, t, i);
    HWND p = t->notify ? t->notify : GetParent(h);
    SendMessageA(p, WM_COMMAND, MAKEWPARAM(b->cmd, BN_CLICKED), (LPARAM)h);
}

LRESULT WINAPI toolbar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct tb *t = DATA(h);
    if (!t && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        t = mem_alloc(sizeof *t);
        if (!t)
            return FALSE;
        SET_DATA(h, t);
        t->bw = 24; t->bh = 22; t->iw = 16; t->ih = 15;
        t->pressed = t->hot_i = t->tip_i = -1;
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE:
        autosize(h, t);
        return 0;
    case WM_NCDESTROY:
        if (t->own)
            ImageList_Destroy(t->own);
        for (int i = 0; i < t->nstr; i++)
            mem_free(t->strings[i]);
        mem_free(t->strings);
        mem_free(t->b);
        if (t->tip)
            DestroyWindow(t->tip);
        mem_free(t);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_SIZE:
        layout(h, t);
        return 0;
    case WM_PAINT:
        paint(h, t);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFONT:
        t->font = (HFONT)wp;
        return 0;
    case WM_GETFONT:
        return (LRESULT)t->font;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK: {
        hide_tip(t);
        KillTimer(h, TIMER_TIP);
        int i = hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        if (i >= 0 && (t->b[i].state & TBSTATE_ENABLED)) {
            t->pressed = t->hot_i = i;
            SetCapture(h);
            redraw(h, t, i);
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        int i = hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp));
        if (i != t->hot_i) {
            int o = t->hot_i;
            t->hot_i = i;
            redraw(h, t, o);
            redraw(h, t, i);
            hide_tip(t);
            KillTimer(h, TIMER_TIP);
            if (i >= 0 && t->pressed < 0)
                SetTimer(h, TIMER_TIP, 600, NULL);
            if (t->pressed < 0) {
                TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
                TrackMouseEvent(&tme);
            }
        }
        t->tip_i = i;
        return 0;
    }
    case WM_MOUSELEAVE: {
        int o = t->hot_i;
        t->hot_i = -1;
        redraw(h, t, o);
        hide_tip(t);
        KillTimer(h, TIMER_TIP);
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_TIP) {
            KillTimer(h, TIMER_TIP);
            if (t->tip_i >= 0 && t->tip_i == t->hot_i)
                show_tip(h, t, t->tip_i);
        }
        return 0;
    case WM_LBUTTONUP: {
        int i = t->pressed;
        t->pressed = -1;
        if (GetCapture() == h)
            ReleaseCapture();
        if (i >= 0) {
            redraw(h, t, i);
            if (hit(t, GET_X_LPARAM_(lp), GET_Y_LPARAM_(lp)) == i)
                click(h, t, i);
        }
        return 0;
    }
    case WM_RBUTTONUP:
        cc_notify(h, NM_RCLICK, NULL);
        return 0;

    case TB_BUTTONSTRUCTSIZE:
        return 0;
    case TB_ADDBITMAP:
        return add_bitmap(t, (int)wp, (const TBADDBITMAP *)lp);
    case TB_ADDBUTTONSA:
        return insert(h, t, -1, (const TBBUTTON *)lp, (int)wp);
    case TB_INSERTBUTTONA:
        return insert(h, t, (int)wp, (const TBBUTTON *)lp, 1);
    case TB_DELETEBUTTON: {
        int i = (int)wp;
        if (i < 0 || i >= t->n)
            return FALSE;
        memmove(&t->b[i], &t->b[i + 1], (unsigned)(t->n - i - 1) * sizeof *t->b);
        t->n--;
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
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
        o->iString = t->b[i].text;
        return TRUE;
    }
    case TB_COMMANDTOINDEX:
        return index_of(t, (int)wp);
    case TB_ENABLEBUTTON: case TB_CHECKBUTTON: case TB_PRESSBUTTON: case TB_HIDEBUTTON: case TB_INDETERMINATE: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return FALSE;
        BYTE bit = m == TB_ENABLEBUTTON ? TBSTATE_ENABLED : m == TB_CHECKBUTTON ? TBSTATE_CHECKED :
                   m == TB_PRESSBUTTON ? TBSTATE_PRESSED : m == TB_HIDEBUTTON ? TBSTATE_HIDDEN : TBSTATE_INDETERMINATE;
        BYTE old = t->b[i].state;
        if (LOWORD(lp))
            t->b[i].state |= bit;
        else
            t->b[i].state &= ~bit;
        if (old != t->b[i].state) {
            if (m == TB_HIDEBUTTON) {
                layout(h, t);
                InvalidateRect(h, NULL, TRUE);
            } else
                redraw(h, t, i);
        }
        return TRUE;
    }
    case TB_ISBUTTONENABLED: case TB_ISBUTTONCHECKED: case TB_ISBUTTONPRESSED: case TB_ISBUTTONHIDDEN: case TB_ISBUTTONINDETERMINATE: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return -1;
        BYTE bit = m == TB_ISBUTTONENABLED ? TBSTATE_ENABLED : m == TB_ISBUTTONCHECKED ? TBSTATE_CHECKED :
                   m == TB_ISBUTTONPRESSED ? TBSTATE_PRESSED : m == TB_ISBUTTONHIDDEN ? TBSTATE_HIDDEN : TBSTATE_INDETERMINATE;
        return (t->b[i].state & bit) != 0;
    }
    case TB_SETSTATE: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return FALSE;
        int relay = (t->b[i].state ^ LOWORD(lp)) & TBSTATE_HIDDEN;
        t->b[i].state = (BYTE)LOWORD(lp);
        if (relay) {
            layout(h, t);
            InvalidateRect(h, NULL, TRUE);
        } else
            redraw(h, t, i);
        return TRUE;
    }
    case TB_GETSTATE: {
        int i = index_of(t, (int)wp);
        return i < 0 ? -1 : t->b[i].state;
    }
    case TB_SETCMDID:
        if ((int)wp < 0 || (int)wp >= t->n)
            return FALSE;
        t->b[wp].cmd = (int)lp;
        return TRUE;
    case TB_CHANGEBITMAP: {
        int i = index_of(t, (int)wp);
        if (i < 0)
            return FALSE;
        t->b[i].image = (int)LOWORD(lp);
        redraw(h, t, i);
        return TRUE;
    }
    case TB_GETBITMAP: {
        int i = index_of(t, (int)wp);
        return i < 0 ? 0 : t->b[i].image;
    }
    case TB_SETBUTTONSIZE:
        t->bw = imax(LOWORD(lp), 8);
        t->bh = imax(HIWORD(lp), 8);
        layout(h, t);
        return TRUE;
    case TB_GETBUTTONSIZE:
        return MAKELONG(t->bw, t->bh);
    case TB_LOADIMAGES: {           /* the standard images, at their own size if none are there yet */
        if ((HINSTANCE)lp != HINST_COMMCTRL)
            return 0;
        int sz = (wp & 1) ? 24 : 16;
        if ((!t->own || !ImageList_GetImageCount(t->own)) && t->iw != sz) {
            SendMessageA(h, TB_SETBITMAPSIZE, 0, MAKELONG(sz, sz == 16 ? 15 : 24));
            if (t->own) {
                ImageList_Destroy(t->own);
                t->own = NULL;
            }
        }
        TBADDBITMAP ab = { HINST_COMMCTRL, (UINT_PTR)wp };
        return add_bitmap(t, 0, &ab);
    }
    case TB_SETBITMAPSIZE:
        t->iw = imax(LOWORD(lp), 1);
        t->ih = imax(HIWORD(lp), 1);
        t->bw = imax(t->bw, t->iw + 7);
        t->bh = imax(t->bh, t->ih + 7);
        if (t->own && !ImageList_GetImageCount(t->own))
            ImageList_SetIconSize(t->own, t->iw, t->ih);
        layout(h, t);
        return TRUE;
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
    case TB_GETROWS:
        return t->rows;
    case TB_SETROWS:
        return 0;
    case TB_SETIMAGELIST: {
        HIMAGELIST o = t->il;
        t->il = (HIMAGELIST)lp;
        if (t->il)
            ImageList_GetIconSize(t->il, &t->iw, &t->ih);
        t->bw = imax(t->bw, t->iw + 7);
        t->bh = imax(t->bh, t->ih + 7);
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return (LRESULT)o;
    }
    case TB_GETIMAGELIST:
        return (LRESULT)(t->il ? t->il : t->own);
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
    case TB_ADDSTRINGA: {
        /* a resource string (wp = instance) or a double-0 list */
        char buf[512];
        const char *s = (const char *)lp;
        if (wp) {
            if (!LoadStringA((HINSTANCE)wp, (UINT)lp, buf, sizeof buf))
                return -1;
            s = buf;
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
            if (wp)
                break;
        }
        layout(h, t);
        return first;
    }
    case TB_SETTOOLTIPS:
        t->tip = (HWND)wp;
        return 0;
    case TB_GETTOOLTIPS:
        return (LRESULT)t->tip;
    case TB_SETPARENT: {
        HWND o = t->notify ? t->notify : GetParent(h);
        t->notify = (HWND)wp;
        return (LRESULT)o;
    }
    case TB_SETEXTENDEDSTYLE: {
        DWORD o = t->ex;
        t->ex = (DWORD)lp;
        return o;
    }
    case TB_GETEXTENDEDSTYLE:
        return t->ex;
    case TB_SETINDENT: case TB_SETMAXTEXTROWS: case TB_SETDRAWTEXTFLAGS: case TB_SETPADDING:
        return TRUE;
    case TB_GETHOTITEM:
        return t->hot_i;
    case TB_SETHOTITEM: {
        int o = t->hot_i;
        t->hot_i = (int)wp;
        redraw(h, t, o);
        redraw(h, t, t->hot_i);
        return o;
    }
    case TB_GETBUTTONINFOA: case TB_SETBUTTONINFOA: {
        TBBUTTONINFOA *bi = (TBBUTTONINFOA *)lp;
        int i = (bi && (bi->dwMask & TBIF_BYINDEX)) ? (int)wp : index_of(t, (int)wp);
        if (i < 0 || i >= t->n || !bi)
            return -1;
        struct btn *b = &t->b[i];
        if (m == TB_GETBUTTONINFOA) {
            if (bi->dwMask & TBIF_IMAGE) bi->iImage = b->image;
            if (bi->dwMask & TBIF_COMMAND) bi->idCommand = b->cmd;
            if (bi->dwMask & TBIF_STATE) bi->fsState = b->state;
            if (bi->dwMask & TBIF_STYLE) bi->fsStyle = b->style;
            if (bi->dwMask & TBIF_LPARAM) bi->lParam = b->data;
            if (bi->dwMask & TBIF_SIZE) bi->cx = (WORD)(b->r.right - b->r.left);
            if ((bi->dwMask & TBIF_TEXT) && bi->pszText && bi->cchText > 0) {
                const char *s = btn_text(t, b);
                strncpy_(bi->pszText, s ? s : "", (unsigned)bi->cchText);
            }
            return i;
        }
        if (bi->dwMask & TBIF_IMAGE) b->image = bi->iImage;
        if (bi->dwMask & TBIF_COMMAND) b->cmd = bi->idCommand;
        if (bi->dwMask & TBIF_STATE) b->state = bi->fsState;
        if (bi->dwMask & TBIF_STYLE) b->style = bi->fsStyle;
        if (bi->dwMask & TBIF_LPARAM) b->data = bi->lParam;
        layout(h, t);
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case TB_CUSTOMIZE: case TB_SAVERESTOREA:
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

EXPORT HWND WINAPI CreateToolbarEx(HWND parent, DWORD style, UINT id, int nbitmaps, HINSTANCE binst, UINT_PTR bid,
                                   LPCTBBUTTON buttons, int n, int bw, int bh, int iw, int ih, UINT size)
{
    HWND h = CreateWindowExA(0, TOOLBARCLASSNAMEA, NULL, style, 0, 0, 100, 30, parent,
                             (HMENU)(UINT_PTR)id, cc_inst, NULL);
    if (!h)
        return NULL;
    SendMessageA(h, TB_BUTTONSTRUCTSIZE, size, 0);
    if (iw && ih)
        SendMessageA(h, TB_SETBITMAPSIZE, 0, MAKELONG(iw, ih));
    if (bw && bh)
        SendMessageA(h, TB_SETBUTTONSIZE, 0, MAKELONG(bw, bh));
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
    return CreateToolbarEx(parent, style, id, nbitmaps, binst, bid, buttons, n, 0, 0, 0, 0, sizeof(TBBUTTON) - 4);
}
