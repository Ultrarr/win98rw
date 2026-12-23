/* COMCTL32.DLL for win98rw: the status bar (msctls_statusbar32).
 *
 * Up to 32 parts with right edges from SB_SETPARTS (-1: to the right
 * end), each with text (tabs: the first part left, the next centred, the
 * last right aligned, as documented), an icon and a border style; a
 * simple mode with one part (SB_SIMPLE, part 255). The bar puts itself at
 * the bottom of its parent (CCS_TOP: the top) on WM_SIZE, with a size
 * grip when SBARS_SIZEGRIP.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cc.h"

#define MAXP 32
struct part {
    char *text;
    UINT type;          /* SBT_* */
    HICON icon;
    int right;
    char *tip;          /* SB_SETTIPTEXT */
};
struct sb {
    int n, simple;
    struct part p[MAXP], sp;
    HFONT font;
    int minh;
    COLORREF bk;        /* SB_SETBKCOLOR, CLR_DEFAULT = button face */
    int placing;        /* inside our own MoveWindow */
    BOOL unicode;
};

/* The size grip shows (and is hit) only while the parent is not
 * maximized. */
static int grip(HWND h)
{
    if (!(GetWindowLongA(h, GWL_STYLE) & SBARS_SIZEGRIP))
        return 0;
    HWND p = GetParent(h);
    return !p || !(GetWindowLongA(p, GWL_STYLE) & WS_MAXIMIZE);
}

static int bar_height(HWND h, struct sb *s)
{
    HDC dc = GetDC(h);
    HGDIOBJ o = SelectObject(dc, s->font ? s->font : cc_font());
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(h, dc);
    return imax(tm.tmHeight + 8, s->minh);
}

static void place(HWND h, struct sb *s)
{
    DWORD st = GetWindowLongA(h, GWL_STYLE);
    if (st & CCS_NORESIZE)
        return;
    HWND p = GetParent(h);
    RECT r;
    if (!p || !GetClientRect(p, &r))
        return;
    int ht = bar_height(h, s);
    s->placing = 1;
    if (st & CCS_TOP)
        MoveWindow(h, 0, 0, r.right, ht, TRUE);
    else
        MoveWindow(h, 0, r.bottom - ht, r.right, ht, TRUE);
    s->placing = 0;
}

static void part_rect(HWND h, struct sb *s, int i, RECT *r)
{
    RECT c;
    GetClientRect(h, &c);
    if (s->simple) {
        SetRect(r, 0, 2, c.right, c.bottom);
        return;
    }
    int left = i ? s->p[i - 1].right + 2 : 0;
    int right = s->p[i].right < 0 || s->p[i].right > c.right ? c.right : s->p[i].right;
    if (i && s->p[i - 1].right < 0)
        left = c.right;
    SetRect(r, left, 2, right, c.bottom);
}

static void draw_part(HDC dc, struct part *p, RECT r)
{
    if (!(p->type & SBT_NOBORDERS))
        DrawEdge(dc, &r, (p->type & SBT_POPOUT) ? BDR_RAISEDINNER : BDR_SUNKENOUTER, BF_RECT | BF_ADJUST);
    InflateRect(&r, -2, 0);
    if (p->icon) {
        int sz = imin(r.bottom - r.top, 16);
        DrawIconEx(dc, r.left, r.top + (r.bottom - r.top - sz) / 2, p->icon, sz, sz, 0, NULL, DI_NORMAL);
        r.left += sz + 2;
    }
    if (!p->text)
        return;
    /* tab-separated pieces: left, centre, right */
    const char *t = p->text;
    UINT al[3] = { DT_LEFT, DT_CENTER, DT_RIGHT };
    for (int k = 0; k < 3 && t; k++) {
        const char *e = t;
        while (*e && *e != '\t')
            e++;
        char buf[256];
        unsigned n = (unsigned)(e - t);
        if (n >= sizeof buf)
            n = sizeof buf - 1;
        memcpy(buf, t, n);
        buf[n] = 0;
        cc_text(dc, buf, &r, al[k] | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, 0);
        t = *e ? e + 1 : NULL;
    }
}

static int p_owner_impl(struct sb *s, int i) { return (s->p[i].type & SBT_OWNERDRAW) != 0; }

static void paint(HWND h, struct sb *s)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT c;
    GetClientRect(h, &c);
    HBRUSH bk = s->bk == CLR_DEFAULT ? GetSysColorBrush(COLOR_3DFACE) : CreateSolidBrush(s->bk);
    FillRect(dc, &c, bk);
    if (s->bk != CLR_DEFAULT)
        DeleteObject(bk);
    HGDIOBJ o = SelectObject(dc, s->font ? s->font : cc_font());
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    if (s->simple) {
        RECT r;
        part_rect(h, s, 0, &r);
        draw_part(dc, &s->sp, r);
    } else {
        for (int i = 0; i < s->n; i++) {
            RECT r;
            part_rect(h, s, i, &r);
            if (p_owner_impl(s, i)) {
                DRAWITEMSTRUCT di;
                memset(&di, 0, sizeof di);
                di.CtlID = (UINT)GetDlgCtrlID(h);
                di.itemID = (UINT)i;
                di.hwndItem = h;
                di.hDC = dc;
                di.rcItem = r;
                di.itemData = (ULONG_PTR)s->p[i].text;
                DrawEdge(dc, &r, BDR_SUNKENOUTER, BF_RECT | BF_ADJUST);
                di.rcItem = r;
                SendMessageA(GetParent(h), WM_DRAWITEM, di.CtlID, (LPARAM)&di);
            } else {
                draw_part(dc, &s->p[i], r);
            }
        }
    }
    if (grip(h)) {
        int gw = GetSystemMetrics(SM_CXVSCROLL);
        RECT g = { c.right - gw, imax(0, c.bottom - gw), c.right, c.bottom };
        DrawFrameControl(dc, &g, DFC_SCROLL, DFCS_SCROLLSIZEGRIP);
    }
    SelectObject(dc, o);
    EndPaint(h, &ps);
}

/* Control characters other than tab show as spaces, so they are stored
 * that way. */
static void set_text(struct part *p, WPARAM wp, LPARAM lp)
{
    if (!(p->type & SBT_OWNERDRAW))
        mem_free(p->text);
    p->type = (UINT)(wp & 0xFF00);
    if (p->type & SBT_OWNERDRAW) {
        p->text = (char *)lp;
        return;
    }
    p->text = cc_strdup((const char *)lp);
    if (p->text)
        for (unsigned char *c = (unsigned char *)p->text; *c; c++)
            if (*c < 0x20 && *c != '\t')
                *c = ' ';
}

static struct part *part_of(struct sb *s, int i)
{
    return i == 255 ? &s->sp : (i >= 0 && i < s->n ? &s->p[i] : NULL);
}

LRESULT WINAPI status_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct sb *s = DATA(h);
    if (!s && m != WM_NCCREATE)
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        s = mem_alloc(sizeof *s);
        if (!s)
            return FALSE;
        SET_DATA(h, s);
        s->n = 1;
        s->p[0].right = -1;
        s->bk = CLR_DEFAULT;
        return DefWindowProcA(h, m, wp, lp);
    case WM_CREATE: {
        /* The bar moves to the parent's edge on the WM_SIZE that follows. */
        CREATESTRUCTA *cs = (CREATESTRUCTA *)lp;
        s->unicode = cc_notifyformat(h);
        if (cs->lpszName && *cs->lpszName)
            set_text(&s->p[0], 0, (LPARAM)cs->lpszName);
        return 0;
    }
    case WM_NCDESTROY:
        for (int i = 0; i < MAXP; i++)
            if (!p_owner_impl(s, i))
                mem_free(s->p[i].text);
        for (int i = 0; i < MAXP; i++)
            mem_free(s->p[i].tip);
        mem_free(s->sp.text);
        mem_free(s);
        SET_DATA(h, NULL);
        return DefWindowProcA(h, m, wp, lp);
    case WM_SIZE:
        if (!s->placing)
            place(h, s);
        return 0;
    case WM_PAINT:
        paint(h, s);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_SETFONT:
        s->font = (HFONT)wp;
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)s->font;
    case WM_SETTEXT:
        set_text(&s->p[0], 0, lp);
        InvalidateRect(h, NULL, TRUE);
        cc_event(EVENT_OBJECT_NAMECHANGE, h, 1);
        return TRUE;
    case WM_GETTEXT: {
        /* the first part's text; a zero size gives its length */
        const char *t = s->p[0].text && !(s->p[0].type & SBT_OWNERDRAW) ? s->p[0].text : "";
        int len = (int)strlen(t);
        if (!wp || !lp)
            return len;
        int n = imin(len, (int)wp - 1);
        memcpy((char *)lp, t, (unsigned)n);
        ((char *)lp)[n] = 0;
        return n;
    }
    case WM_GETTEXTLENGTH:
        return s->p[0].text && !(s->p[0].type & SBT_OWNERDRAW) ? (LRESULT)strlen(s->p[0].text) : 0;
    case WM_NCHITTEST:
        /* the grip column, whatever the height */
        if (grip(h)) {
            RECT c;
            GetClientRect(h, &c);
            POINT p = { c.right, 0 };
            ClientToScreen(h, &p);
            if (GET_X_LPARAM_(lp) >= p.x - GetSystemMetrics(SM_CXVSCROLL))
                return HTBOTTOMRIGHT;
        }
        return DefWindowProcA(h, m, wp, lp);
    case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_LBUTTONDBLCLK: case WM_RBUTTONDBLCLK: {
        UINT code = m == WM_LBUTTONUP ? NM_CLICK : m == WM_RBUTTONUP ? NM_RCLICK : m == WM_LBUTTONDBLCLK ? NM_DBLCLK : NM_RDBLCLK;
        cc_notify(h, code, NULL);
        return DefWindowProcA(h, m, wp, lp);
    }

    case SB_SETPARTS: {
        int n = imin((int)wp, MAXP);
        if (n < 1 || !lp)
            return FALSE;
        const int *e = (const int *)lp;
        for (int i = 0; i < n; i++)
            s->p[i].right = e[i];
        for (int i = n; i < s->n; i++)
            if (!p_owner_impl(s, i)) {
                mem_free(s->p[i].text);
                s->p[i].text = NULL;
            }
        s->n = n;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case SB_GETPARTS: {
        if (lp)
            for (int i = 0; i < imin((int)wp, s->n); i++)
                ((int *)lp)[i] = s->p[i].right;
        return s->n;
    }
    case SB_SETTEXTA: {
        /* the new text is drawn before the message returns */
        int i = (int)(wp & 0xFF);
        struct part *p = part_of(s, i);
        if (!p)
            return FALSE;
        set_text(p, wp, lp);
        RECT r;
        if (i == 255 || s->simple)
            InvalidateRect(h, NULL, TRUE);
        else {
            part_rect(h, s, i, &r);
            InvalidateRect(h, &r, TRUE);
        }
        UpdateWindow(h);
        cc_event(EVENT_OBJECT_NAMECHANGE, h, i == 255 ? 1 : i + 1);
        return TRUE;
    }
    case SB_GETTEXTA:
    case SB_GETTEXTLENGTHA: {
        int i = (int)wp;
        struct part *p = i == 255 ? &s->sp : (i >= 0 && i < s->n ? &s->p[i] : NULL);
        if (!p)
            return 0;
        if ((p->type & SBT_OWNERDRAW))
            return m == SB_GETTEXTA ? (LRESULT)p->text : MAKELONG(0, p->type);
        const char *t = p->text ? p->text : "";
        if (m == SB_GETTEXTA && lp)
            strncpy_((char *)lp, t, 0x7FFFFFFF);
        return MAKELONG(strlen(t), p->type);
    }
    case SB_GETRECT: {
        int i = (int)wp;
        if (i < 0 || i >= s->n || !lp)
            return FALSE;
        part_rect(h, s, i, (RECT *)lp);
        return TRUE;
    }
    case SB_GETBORDERS:
        if (lp) {
            ((int *)lp)[0] = 0;
            ((int *)lp)[1] = 2;
            ((int *)lp)[2] = 2;
        }
        return TRUE;
    case SB_SETMINHEIGHT:
        s->minh = (int)wp;
        place(h, s);
        return 0;
    case SB_SIMPLE:
        if (s->simple == (wp != 0))
            return 0;
        s->simple = wp != 0;
        InvalidateRect(h, NULL, TRUE);
        cc_notify(h, SBN_SIMPLEMODECHANGE, NULL);
        return 0;
    case SB_ISSIMPLE:
        return s->simple;
    case SB_SETICON: {
        int i = (int)wp;
        struct part *p = i == -1 ? &s->sp : (i >= 0 && i < s->n ? &s->p[i] : NULL);
        if (!p)
            return FALSE;
        p->icon = (HICON)lp;
        InvalidateRect(h, NULL, TRUE);
        return TRUE;
    }
    case SB_GETICON: {
        int i = (int)wp;
        return i == -1 ? (LRESULT)s->sp.icon : i >= 0 && i < s->n ? (LRESULT)s->p[i].icon : 0;
    }
    case SB_SETBKCOLOR: {
        COLORREF o = s->bk;
        s->bk = (COLORREF)lp;
        InvalidateRect(h, NULL, TRUE);
        return o;
    }
    case SB_SETTIPTEXTA: {
        int i = (int)wp;
        if (i < 0 || i >= MAXP)
            return 0;
        mem_free(s->p[i].tip);
        s->p[i].tip = lp ? cc_strdup((const char *)lp) : NULL;
        return 0;
    }
    case SB_GETTIPTEXTA: {
        int i = LOWORD(wp), n = HIWORD(wp);
        if (i < 0 || i >= MAXP || !lp || !n)
            return 0;
        strncpy_((char *)lp, s->p[i].tip ? s->p[i].tip : "", (unsigned)n);
        return 0;
    }
    case SB_SETUNICODEFORMAT: {
        BOOL o = s->unicode;
        s->unicode = wp != 0;
        return o;
    }
    case SB_GETUNICODEFORMAT:
        return s->unicode;
    }
    return DefWindowProcA(h, m, wp, lp);
}

EXPORT HWND WINAPI CreateStatusWindowA(LONG style, LPCSTR text, HWND parent, UINT id)
{
    return CreateWindowExA(0, STATUSCLASSNAMEA, text, (DWORD)style, 0, 0, 0, 0, parent, (HMENU)(UINT_PTR)id, cc_inst, NULL);
}

EXPORT void WINAPI DrawStatusTextA(HDC dc, LPCRECT r, LPCSTR text, UINT flags)
{
    struct part p = { (char *)text, flags, NULL, 0, NULL };
    RECT rr = *r;
    draw_part(dc, &p, rr);
}
