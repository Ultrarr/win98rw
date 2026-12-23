/* USER32.DLL for win98rw: the LISTBOX control (single selection, or
 * LBS_MULTIPLESEL/LBS_EXTENDEDSEL), with sorting, item data, keyboard and
 * mouse selection, and the vertical scroll bar.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

struct item { char *s; DWORD data; int sel; };
struct lb {
    struct item *it;
    int n, cap;
    int cur, top, anchor;
    int lh, focus;
    int vs;                         /* made with WS_VSCROLL: the bar hides and comes back */
    HFONT font;
};

static struct lb *L(struct wnd *w) { return (struct lb *)w->ctl; }
/* who gets WM_DRAWITEM and WM_MEASUREITEM: the parent, or a popup's owner
 * (a COMBOBOX's drop-down list) */
static struct wnd *drawer(struct wnd *w) { return w->parent && w->parent != desktop ? w->parent : w->owner; }
static int multisel(struct wnd *w) { return (w->style & (LBS_MULTIPLESEL | LBS_EXTENDEDSEL)) != 0; }
static int has_strings(struct wnd *w) { return !(w->style & (LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE)) || (w->style & LBS_HASSTRINGS); }

static int page(struct wnd *w)
{
    RECT r;
    GetClientRect(w->h, &r);
    return imax((r.bottom - r.top) / L(w)->lh, 1);
}

static void bars(struct wnd *w)
{
    struct lb *l = L(w);
    if (!l->vs)
        return;
    UINT m = SIF_RANGE | SIF_PAGE | SIF_POS | (w->style & LBS_DISABLENOSCROLL ? SIF_DISABLENOSCROLL : 0);
    SCROLLINFO si = { sizeof si, m, 0, imax(l->n - 1, 0), (UINT)page(w), l->top, 0 };
    SetScrollInfo(w->h, SB_VERT, &si, TRUE);
}

static void set_top(struct wnd *w, int t)
{
    struct lb *l = L(w);
    t = imax(imin(t, l->n - page(w)), 0);
    if (t != l->top) {
        l->top = t;
        InvalidateRect(w->h, NULL, FALSE);
    }
    bars(w);
}

static void ensure_visible(struct wnd *w, int i)
{
    struct lb *l = L(w);
    if (i < 0)
        return;
    if (i < l->top) set_top(w, i);
    else if (i >= l->top + page(w)) set_top(w, i - page(w) + 1);
}

static void notify(struct wnd *w, int code)
{
    if (w->style & LBS_NOTIFY)
        notify_parent(w, code);
}

static int insert(struct wnd *w, int at, const char *s, DWORD data)
{
    struct lb *l = L(w);
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 16;
        struct item *n = mem_alloc((unsigned)cap * sizeof *n);
        if (!n)
            return LB_ERRSPACE;
        if (l->it)
            memcpy(n, l->it, (unsigned)l->n * sizeof *n);
        mem_free(l->it);
        l->it = n;
        l->cap = cap;
    }
    if (at < 0 || at > l->n)
        at = l->n;
    char *copy = NULL;
    if (has_strings(w)) {
        unsigned len = strlen(s ? s : "");
        copy = mem_alloc(len + 1);
        if (!copy)
            return LB_ERRSPACE;
        memcpy(copy, s ? s : "", len);
    } else
        data = (DWORD)s;
    memmove(&l->it[at + 1], &l->it[at], (unsigned)(l->n - at) * sizeof *l->it);
    l->it[at].s = copy;
    l->it[at].data = data;
    l->it[at].sel = 0;
    l->n++;
    if (l->cur >= at && l->cur >= 0 && l->n > 1)
        l->cur++;
    InvalidateRect(w->h, NULL, FALSE);
    bars(w);
    return at;
}

static int sorted_pos(struct wnd *w, const char *s)
{
    struct lb *l = L(w);
    int lo = 0, hi = l->n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (stricmp_(l->it[mid].s ? l->it[mid].s : "", s) <= 0) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static void drop_at(struct wnd *w, int i)
{
    struct lb *l = L(w);
    if (w->parent && w->parent != desktop && !has_strings(w)) {
        DELETEITEMSTRUCT d = { ODT_LISTBOX, (UINT)(u32)w->menu, (UINT)i, w->h, l->it[i].data };
        SendMessageA(w->parent->h, WM_DELETEITEM, d.CtlID, (LPARAM)&d);
    }
    mem_free(l->it[i].s);
    memmove(&l->it[i], &l->it[i + 1], (unsigned)(l->n - i - 1) * sizeof *l->it);
    l->n--;
    if (l->cur == i) l->cur = -1;
    else if (l->cur > i) l->cur--;
    if (l->top >= l->n) l->top = imax(l->n - 1, 0);
}
static void remove_at(struct wnd *w, int i)
{
    drop_at(w, i);
    InvalidateRect(w->h, NULL, FALSE);
    bars(w);
}

static int find(struct wnd *w, int after, const char *s, int exact)
{
    struct lb *l = L(w);
    if (!l->n || !s)
        return LB_ERR;
    unsigned n = strlen(s);
    for (int k = 1; k <= l->n; k++) {
        int i = (after + k) % l->n;
        if (after < 0) i = k - 1;
        const char *t = l->it[i].s;
        if (!t) {
            if (l->it[i].data == (DWORD)s) return i;
            continue;
        }
        if (exact) {
            if (!stricmp_(t, s))
                return i;
        } else {
            unsigned j = 0;
            while (j < n && t[j] && (t[j] | 32) == (s[j] | 32)) j++;
            if (j == n) return i;
        }
    }
    return LB_ERR;
}

static void select_one(struct wnd *w, int i, int notify_change)
{
    struct lb *l = L(w);
    if (i >= l->n) i = l->n - 1;
    int changed = i != l->cur;
    if (!multisel(w)) {
        for (int k = 0; k < l->n; k++)
            l->it[k].sel = k == i;
    }
    l->cur = i;
    ensure_visible(w, i);
    InvalidateRect(w->h, NULL, FALSE);
    if (changed && notify_change)
        notify(w, LBN_SELCHANGE);
}

static void paint(struct wnd *w, HDC dc)
{
    struct lb *l = L(w);
    RECT cr;
    GetClientRect(w->h, &cr);
    HFONT of = SelectObject(dc, ctl_font(l->font));
    HWND p = w->parent && w->parent != desktop ? w->parent->h : w->h;
    HBRUSH bg = (HBRUSH)SendMessageA(p, WM_CTLCOLORLISTBOX, (WPARAM)dc, (LPARAM)w->h);
    if (!bg)
        bg = (HBRUSH)DefWindowProcA(w->h, WM_CTLCOLORLISTBOX, (WPARAM)dc, (LPARAM)w->h);
    COLORREF fg = (w->style & WS_DISABLED) ? syscolor(COLOR_GRAYTEXT) : GetTextColor(dc);
    FillRect(dc, &cr, bg);
    SetBkMode(dc, TRANSPARENT);
    int ownerdraw = (w->style & (LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE)) != 0;
    for (int i = l->top; i < l->n; i++) {
        RECT r = cr;
        r.top = cr.top + (i - l->top) * l->lh;
        r.bottom = r.top + l->lh;
        if (r.top >= cr.bottom)
            break;
        int sel = multisel(w) ? l->it[i].sel : i == l->cur;
        if (ownerdraw && drawer(w)) {
            DRAWITEMSTRUCT di = { ODT_LISTBOX, (UINT)(u32)w->menu, (UINT)i, ODA_DRAWENTIRE,
                                  (sel ? ODS_SELECTED : 0) | (l->focus && i == l->cur ? ODS_FOCUS : 0), w->h, dc, r, l->it[i].data };
            SendMessageA(drawer(w)->h, WM_DRAWITEM, di.CtlID, (LPARAM)&di);
            continue;
        }
        if (sel)
            FillRect(dc, &r, sysbrush(COLOR_HIGHLIGHT));
        SetTextColor(dc, sel ? syscolor(COLOR_HIGHLIGHTTEXT) : fg);
        RECT t = r;
        t.left += 2;
        if (l->it[i].s) {
            if (w->style & LBS_USETABSTOPS)
                TabbedTextOutA(dc, t.left, t.top, l->it[i].s, (int)strlen(l->it[i].s), 0, NULL, t.left);
            else
                DrawTextA(dc, l->it[i].s, -1, &t, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX | DT_VCENTER);
        }
        if (l->focus && i == l->cur)
            DrawFocusRect(dc, &r);
    }
    if (l->focus && l->n == 0) {
        RECT r = cr;
        r.bottom = r.top + l->lh;
        DrawFocusRect(dc, &r);
    }
    SelectObject(dc, of);
}

static int item_at(struct wnd *w, int y)
{
    struct lb *l = L(w);
    int i = l->top + y / l->lh;
    return y < 0 ? l->top - 1 : i;
}

static void click(struct wnd *w, int i, WPARAM keys, int dbl)
{
    struct lb *l = L(w);
    if (i < 0 || i >= l->n)
        return;
    if (w->style & LBS_MULTIPLESEL) {
        l->it[i].sel = !l->it[i].sel;
        l->cur = i;
        InvalidateRect(w->h, NULL, FALSE);
        notify(w, LBN_SELCHANGE);
    } else if (w->style & LBS_EXTENDEDSEL) {
        if (!(keys & MK_CONTROL))
            for (int k = 0; k < l->n; k++) l->it[k].sel = 0;
        if (keys & MK_SHIFT) {
            for (int k = imin(l->anchor, i); k <= imax(l->anchor, i); k++) l->it[k].sel = 1;
        } else {
            l->it[i].sel = (keys & MK_CONTROL) ? !l->it[i].sel : 1;
            l->anchor = i;
        }
        l->cur = i;
        InvalidateRect(w->h, NULL, FALSE);
        notify(w, LBN_SELCHANGE);
    } else
        select_one(w, i, 1);
    if (dbl)
        notify(w, LBN_DBLCLK);
}

LRESULT WINAPI listbox_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    struct lb *l = L(w);
    if (!l && m != WM_NCCREATE)         /* after WM_NCDESTROY */
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE: {
        l = mem_alloc(sizeof *l);
        w->ctl = l;
        l->cur = -1;
        l->lh = 16;
        l->vs = (w->style & WS_VSCROLL) != 0;
        if ((w->style & (LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE)) && drawer(w)) {
            MEASUREITEMSTRUCT mi = { ODT_LISTBOX, (UINT)(u32)w->menu, 0, 0, 16, 0 };
            SendMessageA(drawer(w)->h, WM_MEASUREITEM, mi.CtlID, (LPARAM)&mi);
            l->lh = imax((int)mi.itemHeight, 1);
        }
        break;
    }
    case WM_NCDESTROY:
        if (l) {
            while (l->n)
                drop_at(w, l->n - 1);
            mem_free(l->it);
            mem_free(l);
        }
        w->ctl = NULL;
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        paint(w, dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SIZE:
        set_top(w, l->top);
        return 0;
    case WM_SETFOCUS: case WM_KILLFOCUS:
        l->focus = m == WM_SETFOCUS;
        InvalidateRect(h, NULL, FALSE);
        notify(w, l->focus ? LBN_SETFOCUS : LBN_KILLFOCUS);
        return 0;
    case WM_GETDLGCODE:
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    case WM_SETFONT:
        l->font = (HFONT)wp;
        if (lp) InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)l->font;
    case WM_ENABLE:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        SetFocus(h);
        click(w, item_at(w, (short)HIWORD(lp)), wp, m == WM_LBUTTONDBLCLK);
        if (m == WM_LBUTTONDOWN && !multisel(w))
            SetCapture(h);
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == h) {
            int i = imax(imin(item_at(w, (short)HIWORD(lp)), l->n - 1), 0);
            if (l->n && i != l->cur)
                select_one(w, i, 1);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h)
            ReleaseCapture();
        return 0;
    case WM_VSCROLL: {
        int t = l->top;
        switch (LOWORD(wp)) {
        case SB_LINEUP: t--; break;
        case SB_LINEDOWN: t++; break;
        case SB_PAGEUP: t -= page(w); break;
        case SB_PAGEDOWN: t += page(w); break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: t = (short)HIWORD(wp); break;
        case SB_TOP: t = 0; break;
        case SB_BOTTOM: t = l->n; break;
        }
        set_top(w, t);
        return 0;
    }
    case WM_KEYDOWN: {
        int i = l->cur, pg = page(w);
        switch (wp) {
        case VK_UP: i--; break;
        case VK_DOWN: i++; break;
        case VK_PRIOR: i -= pg - 1; break;
        case VK_NEXT: i += pg - 1; break;
        case VK_HOME: i = 0; break;
        case VK_END: i = l->n - 1; break;
        case VK_SPACE:
            if (multisel(w) && l->cur >= 0) click(w, l->cur, (w->style & LBS_EXTENDEDSEL) ? MK_CONTROL : 0, 0);
            return 0;
        case VK_RETURN:
            notify(w, LBN_DBLCLK);
            return 0;
        default:
            return 0;
        }
        if (!l->n)
            return 0;
        i = imax(imin(i, l->n - 1), 0);
        if (multisel(w)) {
            l->cur = i;
            if (w->style & LBS_EXTENDEDSEL)
                click(w, i, (GetKeyState(VK_SHIFT) & 0x80) ? MK_SHIFT : 0, 0);
            ensure_visible(w, i);
            InvalidateRect(h, NULL, FALSE);
        } else
            select_one(w, i, 1);
        return 0;
    }
    case WM_CHAR: {
        if ((u8)wp < 32 || !has_strings(w))
            return 0;
        char s[2] = { (char)wp, 0 };
        int i = find(w, l->cur, s, 0);
        if (i >= 0)
            select_one(w, i, 1);
        return 0;
    }

    case LB_ADDSTRING: case LB_INSERTSTRING: {
        int at = m == LB_INSERTSTRING ? (int)wp : -1;
        if (m == LB_ADDSTRING && (w->style & LBS_SORT) && has_strings(w))
            at = sorted_pos(w, (const char *)lp);
        return insert(w, at, (const char *)lp, 0);
    }
    case LB_DELETESTRING:
        if ((int)wp < 0 || (int)wp >= l->n)
            return LB_ERR;
        remove_at(w, (int)wp);
        return l->n;
    case LB_RESETCONTENT:
        while (l->n)                /* the window and its bar once, not for each string */
            drop_at(w, l->n - 1);
        l->cur = -1;
        l->top = 0;
        InvalidateRect(h, NULL, FALSE);
        bars(w);
        return 0;
    case LB_GETCOUNT:
        return l->n;
    case LB_GETCURSEL:
        return l->cur >= 0 && l->cur < l->n ? l->cur : LB_ERR;
    case LB_SETCURSEL:
        if ((int)wp < 0 || (int)wp >= l->n) {
            l->cur = -1;
            for (int k = 0; k < l->n; k++) l->it[k].sel = 0;
            InvalidateRect(h, NULL, FALSE);
            return (int)wp == -1 ? LB_ERR : LB_ERR;
        }
        select_one(w, (int)wp, 0);
        return (LRESULT)wp;
    case LB_GETTEXT:
        if ((int)wp < 0 || (int)wp >= l->n)
            return LB_ERR;
        if (!l->it[wp].s) {
            *(DWORD *)lp = l->it[wp].data;
            return 4;
        }
        strncpy_((char *)lp, l->it[wp].s, 0x7FFFFFFF);
        return (LRESULT)strlen(l->it[wp].s);
    case LB_GETTEXTLEN:
        if ((int)wp < 0 || (int)wp >= l->n)
            return LB_ERR;
        return l->it[wp].s ? (LRESULT)strlen(l->it[wp].s) : 4;
    case LB_GETITEMDATA:
        if ((int)wp < 0 || (int)wp >= l->n)
            return LB_ERR;
        return (LRESULT)l->it[wp].data;
    case LB_SETITEMDATA:
        if ((int)wp < 0 || (int)wp >= l->n)
            return LB_ERR;
        l->it[wp].data = (DWORD)lp;
        return TRUE;
    case LB_FINDSTRING: case LB_FINDSTRINGEXACT:
        return find(w, (int)wp, (const char *)lp, m == LB_FINDSTRINGEXACT);
    case LB_SELECTSTRING: {
        int i = find(w, (int)wp, (const char *)lp, 0);
        if (i >= 0)
            select_one(w, i, 0);
        return i;
    }
    case LB_GETTOPINDEX:
        return l->top;
    case LB_SETTOPINDEX:
        set_top(w, (int)wp);
        return 0;
    case LB_GETITEMHEIGHT:
        return l->lh;
    case LB_SETITEMHEIGHT:
        l->lh = imax(LOWORD(lp), 1);
        InvalidateRect(h, NULL, FALSE);
        bars(w);
        return 0;
    case LB_GETITEMRECT: {
        RECT *r = (RECT *)lp;
        GetClientRect(h, r);
        r->top += ((int)wp - l->top) * l->lh;
        r->bottom = r->top + l->lh;
        return 1;
    }
    case LB_ITEMFROMPOINT: {
        int i = item_at(w, (short)HIWORD(lp));
        return i >= 0 && i < l->n ? i : MAKELONG(imax(l->n - 1, 0), 1);
    }
    case LB_GETSEL:
        if ((int)wp < 0 || (int)wp >= l->n)
            return LB_ERR;
        return multisel(w) ? l->it[wp].sel : (int)wp == l->cur;
    case LB_SETSEL:
        if (!multisel(w))
            return LB_ERR;
        for (int k = 0; k < l->n; k++)
            if ((int)lp == -1 || k == (int)lp)
                l->it[k].sel = wp != 0;
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case LB_GETSELCOUNT: {
        if (!multisel(w))
            return LB_ERR;
        int c = 0;
        for (int k = 0; k < l->n; k++) c += l->it[k].sel;
        return c;
    }
    case LB_GETSELITEMS: {
        if (!multisel(w))
            return LB_ERR;
        int c = 0;
        for (int k = 0; k < l->n && c < (int)wp; k++)
            if (l->it[k].sel) ((int *)lp)[c++] = k;
        return c;
    }
    case LB_GETCARETINDEX:
        return l->cur;
    case LB_SETCARETINDEX:
        if ((int)wp < 0 || (int)wp >= l->n)
            return LB_ERR;
        l->cur = (int)wp;
        ensure_visible(w, l->cur);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case LB_GETANCHORINDEX:
        return l->anchor;
    case LB_SETANCHORINDEX:
        l->anchor = (int)wp;
        return 0;
    case LB_SETTABSTOPS: case LB_SETCOLUMNWIDTH: case LB_SETHORIZONTALEXTENT: case LB_INITSTORAGE:
        return m == LB_INITSTORAGE ? (LRESULT)l->cap : TRUE;
    case LB_GETHORIZONTALEXTENT:
        return 0;
    case LB_DIR:
        return dir_fill(h, LB_ADDSTRING, (UINT)wp, (LPCSTR)lp);
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* LB_DIR / CB_DIR: the files of spec (wildcards) whose attributes attr
 * allows, "[dir]" for directories with DDL_DIRECTORY, "[-c-]" for the
 * drives with DDL_DRIVES; DDL_EXCLUSIVE leaves out the plain files.
 * Returns the index of the last name added, LB_ERR if none could be. */
LRESULT dir_fill(HWND h, UINT add, UINT attr, LPCSTR spec)
{
    WIN32_FIND_DATAA fd;
    LRESULT last = LB_ERR;
    char t[MAX_PATH + 3];
    if (!spec || !*spec)
        spec = "*.*";
    HANDLE f = FindFirstFileA(spec, &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do {
            DWORD a = fd.dwFileAttributes;
            if (a & FILE_ATTRIBUTE_DIRECTORY) {
                if (!(attr & DDL_DIRECTORY) || !lstrcmpA(fd.cFileName, "."))
                    continue;
                snprintf_(t, sizeof t, "[%s]", fd.cFileName);
            } else {
                if (attr & DDL_EXCLUSIVE) {
                    if (!(a & attr & (DDL_READONLY | DDL_HIDDEN | DDL_SYSTEM | DDL_ARCHIVE)))
                        continue;
                } else if (a & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM) & ~attr)
                    continue;
                strncpy_(t, fd.cFileName, sizeof t);
            }
            CharLowerA(t);
            last = SendMessageA(h, add, 0, (LPARAM)t);
        } while (FindNextFileA(f, &fd));
        FindClose(f);
    }
    if (attr & DDL_DRIVES) {
        DWORD d = GetLogicalDrives();
        for (int i = 0; i < 26; i++)
            if (d & (1u << i)) {
                snprintf_(t, sizeof t, "[-%c-]", 'a' + i);
                last = SendMessageA(h, add, 0, (LPARAM)t);
            }
    }
    return last;
}
