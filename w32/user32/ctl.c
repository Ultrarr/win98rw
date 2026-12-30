/* USER32.DLL for win98rw: what the controls share, the BUTTON and STATIC
 * controls, the window classes of the system, and the DLL entry point.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* ------------------------------------------- what the controls share (user.h) */

char *str_dup(const char *s)
{
    unsigned n = strlen(s) + 1;
    char *d = mem_alloc_raw(n);
    return d ? memcpy(d, s, n) : NULL;
}

int more_room(void *array, int n, int *cap, int want, unsigned size)
{
    void *__attribute__((may_alias)) *p = array;
    want = imax(want, *cap * 2);
    void *now = mem_alloc((unsigned)want * size);
    if (!now)
        return 0;
    if (*p)
        memcpy(now, *p, (unsigned)n * size);
    mem_free(*p);
    *p = now;
    *cap = want;
    return 1;
}

struct wnd *ctl_parent(struct wnd *w) { return w->parent != desktop ? w->parent : NULL; }
struct wnd *ctl_owner(struct wnd *w) { return ctl_parent(w) ? w->parent : w->owner; }

LRESULT ctl_send(struct wnd *w, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *p = ctl_owner(w);
    return p ? SendMessageA(p->h, m, wp, lp) : 0;
}
void ctl_notify(struct wnd *w, int code) { ctl_send(w, WM_COMMAND, MAKEWPARAM((u32)w->menu, code), (LPARAM)w->h); }

HBRUSH ctl_colours(struct wnd *w, struct wnd *asked, HDC dc, UINT msg)
{
    HWND h = w->h;
    HBRUSH b = (HBRUSH)SendMessageA(asked ? asked->h : h, msg, (WPARAM)dc, (LPARAM)h);
    return b ? b : (HBRUSH)DefWindowProcA(h, msg, (WPARAM)dc, (LPARAM)h);
}

HFONT ctl_font(HFONT f) { return f ? f : (HFONT)GetStockObject(SYSTEM_FONT); }

const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
FRAME_CODE int letter_width(HDC dc)
{
    SIZE z;
    return GetTextExtentPoint32A(dc, letters, sizeof letters - 1, &z) ? (z.cx / 26 + 1) / 2 : 0;
}

int font_size(HFONT f, int *width)
{
    TEXTMETRICA tm;
    HDC dc = GetDC(NULL);
    HGDIOBJ o = SelectObject(dc, ctl_font(f));
    GetTextMetricsA(dc, &tm);
    if (width)
        *width = imax(letter_width(dc), 1);
    SelectObject(dc, o);
    ReleaseDC(NULL, dc);
    return tm.tmHeight;
}

void set_size(HWND h, int cx, int cy) { SetWindowPos(h, NULL, 0, 0, cx, cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE); }
void set_state(HWND h, UINT f) { SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | f); }

static void notify_parent(struct wnd *w, int code)
{
    if (ctl_parent(w))
        ctl_notify(w, code);
}
static HBRUSH ctl_color(struct wnd *w, HDC dc, UINT msg) { return ctl_colours(w, ctl_parent(w), dc, msg); }

/* ----------------------------------------------------------------- BUTTON */

struct btn {
    int check, pushed, focus, held;     /* held: what keeps it down */
    int quiet;                          /* the focus is no click (BM_SETDONTCLICK) */
    HANDLE image;                       /* owned by the caller */
    HFONT font;
};
enum { HELD_MOUSE = 1, HELD_KEY };

static struct btn *B(struct wnd *w) { return (struct btn *)w->ctl; }
static int btype(struct wnd *w) { return (int)(w->style & BS_TYPEMASK); }
static int is_radio(struct wnd *w) { return btype(w) == BS_RADIOBUTTON || btype(w) == BS_AUTORADIOBUTTON; }

static void btn_text(struct wnd *w, HDC dc, RECT *r, UINT f, int focus)
{
    if (w->style & (BS_BITMAP | BS_ICON)) {
        HANDLE image = B(w)->image;
        int cx, cy;
        UINT kind;
        if (!image)
            return;
        if (w->style & BS_BITMAP) {
            BITMAP bm;
            if (!GetObjectA(image, sizeof bm, &bm))
                return;
            cx = bm.bmWidth;
            cy = bm.bmHeight;
            kind = DST_BITMAP;
        } else {
            icon_size(image, &cx, &cy);
            kind = DST_ICON;
        }
        int x = r->left + (rc_w(r) - cx) / 2, y = r->top + (rc_h(r) - cy) / 2;
        if ((w->style & BS_CENTER) == BS_LEFT)
            x = r->left;
        else if ((w->style & BS_CENTER) == BS_RIGHT)
            x = r->right - cx;
        if ((w->style & BS_VCENTER) == BS_TOP)
            y = r->top;
        else if ((w->style & BS_VCENTER) == BS_BOTTOM)
            y = r->bottom - cy;
        DrawStateA(dc, NULL, NULL, (LPARAM)image, 0, x, y, cx, cy, kind | (w->style & WS_DISABLED ? DSS_DISABLED : 0));
        return;
    }
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, syscolor((w->style & WS_DISABLED) ? COLOR_GRAYTEXT : COLOR_BTNTEXT));
    RECT t = *r;
    if (!(w->style & BS_MULTILINE))
        f |= DT_SINGLELINE | DT_VCENTER;
    else
        f |= DT_WORDBREAK;
    DrawTextA(dc, w->text, -1, &t, f);
    if (focus && w->text[0]) {
        RECT c = *r;
        DrawTextA(dc, w->text, -1, &c, (f & ~(DT_VCENTER)) | DT_CALCRECT);
        int cw = rc_w(&c), ch = rc_h(&c);
        if (f & DT_CENTER) c.left = r->left + (rc_w(r) - cw) / 2;
        else c.left = r->left;
        c.top = (f & DT_SINGLELINE) ? r->top + (rc_h(r) - ch) / 2 : r->top;
        c.right = c.left + cw; c.bottom = c.top + ch;
        InflateRect(&c, 1, 1);
        DrawFocusRect(dc, &c);
    }
}

/* where the title of a group is, in the font of dc */
static void group_title(struct wnd *w, HDC dc, RECT *t)
{
    SIZE s;
    TEXTMETRICA tm;
    GetTextMetricsA(dc, &tm);
    GetTextExtentPoint32A(dc, w->text, (int)strlen(w->text), &s);
    rc_set(t, 8, 0, 8 + s.cx + 4, tm.tmHeight);
}

/* The parent is asked for the colours of every kind: check boxes, radio
 * buttons and groups by WM_CTLCOLORSTATIC, the others by WM_CTLCOLORBTN,
 * whose answer a push button does not use. A BS_USERBUTTON tells the
 * parent by code. */
static void btn_paint(struct wnd *w, HDC dc, int code, int supplied)
{
    struct btn *b = B(w);
    RECT r;
    GetClientRect(w->h, &r);
    HFONT of = SelectObject(dc, ctl_font(b->font));
    int t = btype(w), dis = (w->style & WS_DISABLED) != 0;
    switch (t) {
    case BS_OWNERDRAW: {
        if (w->parent == desktop && code == BN_PAINT)
            break;                      /* WM_ERASEBKGND already asked */
        HWND h = w->h;
        ctl_color(w, dc, WM_CTLCOLORBTN);
        if (W(h) != w || !B(w) || w->parent == desktop)
            break;                      /* nobody to draw it */
        UINT action = code == BN_SETFOCUS || code == BN_KILLFOCUS ? ODA_FOCUS :
                      code == BN_HILITE || code == BN_UNHILITE ? ODA_SELECT : ODA_DRAWENTIRE;
        DRAWITEMSTRUCT di = { ODT_BUTTON, (UINT)(u32)w->menu, 0, action,
                              (b->pushed ? ODS_SELECTED : 0) | (b->focus ? ODS_FOCUS : 0) | (dis ? ODS_DISABLED : 0),
                              w->h, dc, r, 0 };
        SendMessageA(w->parent->h, WM_DRAWITEM, di.CtlID, (LPARAM)&di);
        break;
    }
    case BS_GROUPBOX: {         /* only the frame and the title: the inside belongs to the buttons */
        HBRUSH bg = ctl_color(w, dc, WM_CTLCOLORSTATIC);
        TEXTMETRICA tm;
        GetTextMetricsA(dc, &tm);
        RECT f = r;
        f.top += tm.tmHeight / 2;
        draw_edge(dc, &f, EDGE_ETCHED, BF_RECT);
        if (w->text[0]) {
            RECT tr;
            group_title(w, dc, &tr);
            FillRect(dc, &tr, bg);
            tr.left += 2;
            btn_text(w, dc, &tr, DT_LEFT | DT_NOCLIP, 0);
        }
        break;
    }
    case BS_CHECKBOX: case BS_AUTOCHECKBOX: case BS_3STATE: case BS_AUTO3STATE:
    case BS_RADIOBUTTON: case BS_AUTORADIOBUTTON: {
        FillRect(dc, &r, ctl_color(w, dc, WM_CTLCOLORSTATIC));
        int y = r.top + (rc_h(&r) - 13) / 2;
        RECT box;
        rc_set(&box, r.left, y, r.left + 13, y + 13);
        DrawFrameControl(dc, &box, DFC_BUTTON,
                         (is_radio(w) ? DFCS_BUTTONRADIO : b->check == 2 ? DFCS_BUTTON3STATE : DFCS_BUTTONCHECK)
                         | (b->check ? DFCS_CHECKED : 0) | (dis ? DFCS_INACTIVE : 0) | (b->pushed ? DFCS_PUSHED : 0));
        RECT tr = r;
        tr.left += 17;
        UINT al = (w->style & BS_CENTER) == BS_CENTER ? DT_CENTER : (w->style & BS_RIGHT) ? DT_RIGHT : DT_LEFT;
        btn_text(w, dc, &tr, al, b->focus);
        break;
    }
    default: {          /* push buttons */
        int def = t == BS_DEFPUSHBUTTON;
        ctl_color(w, dc, WM_CTLCOLORBTN);
        draw_button_face(dc, &r, b->pushed, def);
        RECT tr = r;
        InflateRect(&tr, -4, -3);
        if (b->pushed)
            rc_off(&tr, 1, 1);
        btn_text(w, dc, &tr, DT_CENTER, 0);
        if (b->focus) {
            RECT fr = r;
            InflateRect(&fr, def || b->pushed ? -4 : -3, def || b->pushed ? -4 : -3);
            SetTextColor(dc, syscolor(COLOR_BTNTEXT));      /* the dots are in the DC's colours */
            SetBkColor(dc, syscolor(COLOR_BTNFACE));
            DrawFocusRect(dc, &fr);
        }
    }
    }
    /* SE leaves SYSTEM_FONT in the DC passed to WM_PAINT or WM_PRINTCLIENT. */
    SelectObject(dc, supplied ? GetStockObject(SYSTEM_FONT) : of);
    if (t == BS_USERBUTTON)
        notify_parent(w, code);
}

/* A button that changes draws itself there and then, without WM_PAINT and
 * without looking at what else waits to be painted (Windows 98 SE) */
static void btn_draw(struct wnd *w, int code)
{
    if (!visible_chain(w))
        return;
    HWND h = w->h;
    HDC dc = GetDC(h);
    btn_paint(w, dc, code, 0);
    ReleaseDC(h, dc);
}
static void btn_redraw(struct wnd *w) { btn_draw(w, BN_PAINT); }

static void btn_click(struct wnd *w)
{
    struct btn *b = B(w);
    HWND h = w->h;
    int check = -1;
    switch (btype(w)) {
    case BS_AUTOCHECKBOX: check = !b->check; break;
    case BS_AUTO3STATE: check = (b->check + 1) % 3; break;
    case BS_AUTORADIOBUTTON: {
        /* this one is checked, then the others of the group are not: every
         * window of it is asked if it is a radio button, automatic or not */
        HWND p = w->parent->h, c = h;
        for (int n = 0; n < 256; n++) {
            if (SendMessageA(c, WM_GETDLGCODE, 0, 0) & DLGC_RADIOBUTTON)
                SendMessageA(c, BM_SETCHECK, c == h, 0);
            if (!W(h))
                return;
            if (!W(c) || !W(p) || (c = GetNextDlgGroupItem(p, c, FALSE)) == NULL || c == h)
                break;
        }
        break;
    }
    }
    if (check >= 0) {
        SendMessageA(h, BM_SETCHECK, (WPARAM)check, 0);
        if (!W(h))
            return;
    }
    if (GetCapture() == h)
        ReleaseCapture();
    if (W(h))
        notify_parent(w, BN_CLICKED);
}

/* The mouse button or the space bar goes down, and up again. The program
 * hears of the look as BM_SETSTATE, and BM_CLICK is both of the mouse. */
static void btn_press(struct wnd *w, int by)
{
    HWND h = w->h;
    SetCapture(h);
    if (!W(h) || !B(w))
        return;
    B(w)->held = by;                    /* the focus alone is no click now */
    if (by == HELD_MOUSE && !(w->style & WS_DISABLED))
        SetFocus(h);
    if (!W(h) || !B(w))
        return;
    SendMessageA(h, BM_SETSTATE, TRUE, 0);
}
static void btn_let_go(struct wnd *w)
{
    HWND h = w->h;
    int was = B(w)->pushed;
    B(w)->held = 0;
    if (was)
        SendMessageA(h, BM_SETSTATE, FALSE, 0);
    if (!W(h) || !B(w))
        return;
    if (was)
        btn_click(w);
    else
        ReleaseCapture();
}

int is_groupbox(struct wnd *w)
{
    return B(w) && btype(w) == BS_GROUPBOX && (SendMessageA(w->h, WM_GETDLGCODE, 0, 0) & DLGC_STATIC);
}

static LRESULT WINAPI button_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    struct btn *b = B(w);
    if (!b && m != WM_NCCREATE)         /* after WM_NCDESTROY */
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        w->ctl = mem_alloc(sizeof(struct btn));
        if (btype(w) == BS_USERBUTTON)  /* only BM_SETSTYLE makes one */
            w->style &= ~(DWORD)BS_TYPEMASK;
        break;
    case WM_NCDESTROY:
        mem_free(w->ctl);
        w->ctl = NULL;
        break;
    case WM_ERASEBKGND:
        if (btype(w) == BS_OWNERDRAW) {
            RECT r;
            GetClientRect(h, &r);
            FillRect((HDC)wp, &r, ctl_color(w, (HDC)wp, WM_CTLCOLORBTN));
        }
        return 1;
    case WM_PRINTCLIENT:
    case WM_PAINT: {
        if (wp) {
            btn_paint(w, (HDC)wp, BN_PAINT, 1);
            return 0;
        }
        if (m == WM_PRINTCLIENT)
            return 0;
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        btn_paint(w, dc, BN_PAINT, 0);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_GETDLGCODE:
        switch (btype(w)) {
        case BS_DEFPUSHBUTTON: return DLGC_BUTTON | DLGC_DEFPUSHBUTTON;
        case BS_PUSHBUTTON: return DLGC_BUTTON | DLGC_UNDEFPUSHBUTTON;
        case BS_RADIOBUTTON: case BS_AUTORADIOBUTTON: return DLGC_BUTTON | DLGC_RADIOBUTTON;
        case BS_GROUPBOX: return DLGC_STATIC;
        default: return DLGC_BUTTON;    /* an owner-draw button too: the default border is not for it */
        }
    case WM_NCHITTEST:                  /* the inside of a group belongs to its buttons */
        if (btype(w) == BS_GROUPBOX)
            return HTTRANSPARENT;
        break;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        btn_press(w, HELD_MOUSE);
        return 0;
    case WM_MOUSEMOVE:
        if (GetCapture() == h && b->held == HELD_MOUSE) {
            RECT r;
            GetClientRect(h, &r);
            POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
            int in = PtInRect(&r, p);
            if (in || b->pushed)
                SendMessageA(h, BM_SETSTATE, (WPARAM)in, 0);
        }
        return 0;
    case WM_LBUTTONUP:
        if (GetCapture() == h && b->held == HELD_MOUSE)
            btn_let_go(w);
        return 0;
    case WM_CAPTURECHANGED:
        b->held = 0;
        if (b->pushed) {
            b->pushed = 0;
            btn_redraw(w);
        }
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_SPACE && !b->held)
            btn_press(w, HELD_KEY);
        return 0;
    case WM_KEYUP:
        if (wp == VK_SPACE && b->held == HELD_KEY)
            btn_let_go(w);
        return 0;
    case WM_SETFOCUS:
        b->focus = 1;
        btn_draw(w, btype(w) == BS_OWNERDRAW ? BN_SETFOCUS : BN_PAINT);
        if (w->style & BS_NOTIFY)
            notify_parent(w, BN_SETFOCUS);
        /* a radio button that is not checked tells of a click, but stays
         * as it is */
        if (W(h) && B(w) && is_radio(w) && !b->check &&
            b->held != HELD_MOUSE && !b->quiet)
            notify_parent(w, BN_CLICKED);
        return 0;
    case BM_SETDONTCLICK_:
        b->quiet = wp != 0;
        return 0;
    case WM_KILLFOCUS:
        b->focus = 0;
        if (b->pushed)
            SendMessageA(h, BM_SETSTATE, FALSE, 0);
        if (W(h) && B(w) && b->held == HELD_MOUSE && GetCapture() == h)
            ReleaseCapture();
        if (!W(h) || !B(w))
            return 0;
        btn_draw(w, btype(w) == BS_OWNERDRAW ? BN_KILLFOCUS : BN_PAINT);
        if (W(h) && (w->style & BS_NOTIFY))
            notify_parent(w, BN_KILLFOCUS);
        InvalidateRect(h, NULL, FALSE); /* and once more later, as on Windows 98 SE */
        return 0;
    case WM_ENABLE:
        btn_redraw(w);
        return 0;
    case WM_SETTEXT: {
        if (btype(w) == BS_GROUPBOX && visible_chain(w)) {      /* the old title goes */
            HDC dc = GetDC(h);
            HFONT of = SelectObject(dc, ctl_font(b->font));
            HBRUSH bg = ctl_color(w, dc, WM_CTLCOLORSTATIC);
            RECT r;
            group_title(w, dc, &r);
            if (w->text[0])
                FillRect(dc, &r, bg);
            SelectObject(dc, of);
            ReleaseDC(h, dc);
        }
        LRESULT r = DefWindowProcA(h, m, wp, lp);
        if (W(h) && B(w))
            btn_redraw(w);
        return r;
    }
    case WM_SETFONT:
        b->font = (HFONT)wp;
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)b->font;
    case BM_GETCHECK:
        return b->check;
    case BM_SETCHECK:
        switch (btype(w)) {
        case BS_3STATE: case BS_AUTO3STATE: wp = wp > 2 ? 2 : wp; break;
        case BS_CHECKBOX: case BS_AUTOCHECKBOX: case BS_RADIOBUTTON: case BS_AUTORADIOBUTTON: wp = wp != 0; break;
        default: return 0;              /* nothing to check */
        }
        if (is_radio(w))                /* Tab goes to the checked one of a group */
            w->style = (w->style & ~WS_TABSTOP) | (wp ? WS_TABSTOP : 0);
        if (b->check != (int)wp) {
            b->check = (int)wp;
            btn_redraw(w);
            ev(EVENT_OBJECT_STATECHANGE, h, OBJID_CLIENT, 0);
        }
        return 0;
    case BM_GETSTATE:
        return b->check | (b->pushed ? BST_PUSHED : 0) | (b->focus ? BST_FOCUS : 0);
    case BM_SETSTATE:
        if (b->pushed != (wp != 0)) {
            b->pushed = wp != 0;
            btn_draw(w, wp ? BN_HILITE : BN_UNHILITE);
            ev(EVENT_OBJECT_STATECHANGE, h, OBJID_CLIENT, 0);
        }
        return 0;
    case BM_SETSTYLE:
        w->style = (w->style & ~0xFu) | (wp & 0xF);   /* the kind alone */
        if (lp)
            InvalidateRect(h, NULL, TRUE);
        ev(EVENT_OBJECT_STATECHANGE, h, OBJID_CLIENT, 0);
        return 0;
    case BM_CLICK:
        SendMessageA(h, WM_LBUTTONDOWN, 0, 0);
        SendMessageA(h, WM_LBUTTONUP, 0, 0);
        return 0;
    case BM_GETIMAGE: case BM_SETIMAGE: {
        DWORD kind = w->style & (BS_BITMAP | BS_ICON);
        if (wp == IMAGE_BITMAP ? kind != BS_BITMAP : (wp != IMAGE_ICON && wp != IMAGE_CURSOR) || kind != BS_ICON)
            return 0;
        HANDLE old = b->image;
        if (m == BM_SETIMAGE) {
            b->image = (HANDLE)lp;
            InvalidateRect(h, NULL, TRUE);
        }
        return (LRESULT)old;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* ----------------------------------------------------------------- STATIC */

struct stat { HFONT font; HANDLE image; };

/* does a control of w's kind show such an image (IMAGE_*) */
static int stat_shows(struct wnd *w, UINT kind)
{
    switch (w->style & SS_TYPEMASK) {
    case SS_ICON: return kind == IMAGE_ICON || kind == IMAGE_CURSOR;
    case SS_BITMAP: return kind == IMAGE_BITMAP;
    case SS_ENHMETAFILE: return kind == IMAGE_ENHMETAFILE;
    }
    return 0;
}

/* The control takes the size of its picture, with its frame around it, and
 * no size without one (Windows 98 SE, SS_REALSIZEIMAGE or not); only a
 * centred picture lies in the size the control has. */
static void stat_fit(struct wnd *w, struct stat *s)
{
    int cx = 0, cy = 0, t = (int)(w->style & SS_TYPEMASK);
    BITMAP bm;
    if ((w->style & SS_CENTERIMAGE) || (t != SS_ICON && t != SS_BITMAP))
        return;
    if (s->image && t == SS_ICON)
        cx = GetSystemMetrics(SM_CXICON), cy = GetSystemMetrics(SM_CYICON);
    else if (s->image && GetObjectA(s->image, sizeof bm, &bm))
        cx = bm.bmWidth, cy = bm.bmHeight;
    if (s->image) {
        cx += rc_w(&w->wr) - rc_w(&w->cr);
        cy += rc_h(&w->wr) - rc_h(&w->cr);
    }
    set_size(w->h, cx, cy);
}

LRESULT WINAPI static_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    struct stat *s = w->ctl;
    if (!s && m != WM_NCCREATE)         /* after WM_NCDESTROY */
        return DefWindowProcA(h, m, wp, lp);
    switch (m) {
    case WM_NCCREATE:
        w->ctl = mem_alloc(sizeof(struct stat));
        w->quiet = 1;
        /* the sunken border and the etched lines are a static edge */
        if ((w->style & SS_SUNKEN) || (w->style & SS_TYPEMASK) == SS_ETCHEDHORZ ||
            (w->style & SS_TYPEMASK) == SS_ETCHEDVERT)
            w->exstyle |= WS_EX_STATICEDGE;
        break;
    case WM_CREATE: {
        /* an icon or bitmap named by the window text, from the creating module */
        const CREATESTRUCTA *cs = (const CREATESTRUCTA *)lp;
        int t = (int)(w->style & SS_TYPEMASK);
        LPCSTR name = cs->lpszName;
        if ((t == SS_ICON || t == SS_BITMAP) && name && (IS_INTRESOURCE(name) || *name)) {
            HINSTANCE inst = cs->hInstance;
            if (t == SS_ICON) {
                s->image = LoadIconA(inst, name);
                if (!s->image && IS_INTRESOURCE(name))
                    s->image = LoadIconA(NULL, name);
            } else
                s->image = LoadBitmapA(inst, name);
            if (s->image)
                stat_fit(w, s);
        }
        /* an etched line is the two sides of its edge, as long as the client area was */
        if (t == SS_ETCHEDHORZ || t == SS_ETCHEDVERT) {
            RECT cr;
            GetClientRect(h, &cr);
            set_size(h, t == SS_ETCHEDHORZ ? cr.right : 2, t == SS_ETCHEDHORZ ? 2 : cr.bottom);
        }
        return 0;
    }
    case WM_NCDESTROY:
        mem_free(w->ctl);
        w->ctl = NULL;
        break;
    case WM_NCHITTEST:
        return (w->style & SS_NOTIFY) ? HTCLIENT : HTTRANSPARENT;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        int t = (int)(w->style & SS_TYPEMASK);
        /* the parent's WM_CTLCOLORSTATIC sees the control clipped to itself */
        IntersectClipRect(dc, r.left, r.top, r.right, r.bottom);
        HFONT of = SelectObject(dc, ctl_font(s->font));
        switch (t) {
        case SS_BLACKRECT: FillRect(dc, &r, sysbrush(COLOR_3DDKSHADOW)); break;
        case SS_GRAYRECT: FillRect(dc, &r, sysbrush(COLOR_BTNSHADOW)); break;
        case SS_WHITERECT: FillRect(dc, &r, sysbrush(COLOR_BTNHIGHLIGHT)); break;
        case SS_BLACKFRAME: FrameRect(dc, &r, sysbrush(COLOR_3DDKSHADOW)); break;
        case SS_GRAYFRAME: FrameRect(dc, &r, sysbrush(COLOR_BTNSHADOW)); break;
        case SS_WHITEFRAME: FrameRect(dc, &r, sysbrush(COLOR_BTNHIGHLIGHT)); break;
        case SS_ETCHEDHORZ: case SS_ETCHEDVERT: break;      /* the edge around no client area */
        case SS_ETCHEDFRAME: draw_edge(dc, &r, EDGE_ETCHED, BF_RECT); break;
        case SS_ICON: case SS_BITMAP: case SS_ENHMETAFILE: {
            /* a bitmap covers its place: the brush only around a centred one */
            HBRUSH bg = ctl_color(w, dc, WM_CTLCOLORSTATIC);
            if (t != SS_BITMAP || !s->image || (w->style & SS_CENTERIMAGE))
                FillRect(dc, &r, bg);
            if (t == SS_ENHMETAFILE && s->image)
                PlayEnhMetaFile(dc, s->image, &r);
            BITMAP bm;
            int mid = (w->style & SS_CENTERIMAGE) != 0;
            if (t == SS_ICON && s->image)
                DrawIconEx(dc, mid ? (r.right - GetSystemMetrics(SM_CXICON)) / 2 : 0,
                           mid ? (r.bottom - GetSystemMetrics(SM_CYICON)) / 2 : 0, s->image, 0, 0, 0, NULL,
                           DI_NORMAL | DI_DEFAULTSIZE);
            else if (t == SS_BITMAP && s->image && GetObjectA(s->image, sizeof bm, &bm)) {
                HDC m = CreateCompatibleDC(dc);
                HGDIOBJ o = SelectObject(m, s->image);
                int x = mid ? (r.right - bm.bmWidth) / 2 : 0;
                int y = mid ? (r.bottom - bm.bmHeight) / 2 : 0;
                BitBlt(dc, x, y, bm.bmWidth, bm.bmHeight, m, 0, 0, SRCCOPY);
                SelectObject(m, o);
                DeleteDC(m);
            }
            break;
        }
        case SS_OWNERDRAW: {
            DRAWITEMSTRUCT di = { ODT_STATIC, (UINT)(u32)w->menu, 0, ODA_DRAWENTIRE, 0, h, dc, r, 0 };
            if (w->parent != desktop)
                SendMessageA(w->parent->h, WM_DRAWITEM, di.CtlID, (LPARAM)&di);
            break;
        }
        default: {
            HBRUSH bg = ctl_color(w, dc, WM_CTLCOLORSTATIC);
            FillRect(dc, &r, bg);
            if (w->style & WS_DISABLED)
                SetTextColor(dc, syscolor(COLOR_GRAYTEXT));
            SetBkMode(dc, TRANSPARENT);
            UINT f = t == SS_CENTER ? DT_CENTER | DT_WORDBREAK : t == SS_RIGHT ? DT_RIGHT | DT_WORDBREAK :
                     t == SS_SIMPLE || t == SS_LEFTNOWORDWRAP ? DT_LEFT | DT_SINGLELINE : DT_LEFT | DT_WORDBREAK;
            if (t != SS_SIMPLE)
                f |= DT_EXPANDTABS;
            if (w->style & SS_NOPREFIX)
                f |= DT_NOPREFIX;
            if ((w->style & SS_CENTERIMAGE) && !(f & DT_WORDBREAK))
                f |= DT_VCENTER | DT_SINGLELINE;
            DrawTextA(dc, w->text, -1, &r, f);
        }
        }
        SelectObject(dc, of);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_SETTEXT: {
        LRESULT r = DefWindowProcA(h, m, wp, lp);
        InvalidateRect(h, NULL, FALSE);
        return r;
    }
    case WM_ENABLE:
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_SETFONT:
        s->font = (HFONT)wp;
        if (lp)
            InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_GETFONT:
        return (LRESULT)s->font;
    case WM_GETDLGCODE:
        return DLGC_STATIC;
    case WM_LBUTTONDOWN:
        if (w->style & SS_NOTIFY)
            notify_parent(w, STN_CLICKED);
        return 0;
    case WM_LBUTTONDBLCLK:
        if (w->style & SS_NOTIFY)
            notify_parent(w, STN_DBLCLK);
        return 0;
    case STM_SETICON: case STM_SETIMAGE: {
        /* only an image of the control's own kind, drawn at once */
        if (!stat_shows(w, m == STM_SETICON ? IMAGE_ICON : (UINT)wp))
            return 0;
        HANDLE o = s->image;
        s->image = m == STM_SETICON ? (HANDLE)wp : (HANDLE)lp;
        stat_fit(w, s);
        if (!W(h))
            return (LRESULT)o;
        InvalidateRect(h, NULL, TRUE);
        UpdateWindow(h);
        return (LRESULT)o;
    }
    case STM_GETICON:
        return (w->style & SS_TYPEMASK) == SS_ICON ? (LRESULT)s->image : 0;
    case STM_GETIMAGE:
        return stat_shows(w, (UINT)wp) ? (LRESULT)s->image : 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* --------------------------------------------------------------- the DLL */

void ctl_register(void)
{
    register_builtin("Button", button_proc, CS_DBLCLKS | CS_PARENTDC | CS_HREDRAW | CS_VREDRAW, 8, NULL);
    register_builtin("Static", static_proc, CS_DBLCLKS | CS_PARENTDC, 6, NULL);
    register_builtin("Edit", edit_proc, CS_DBLCLKS | CS_PARENTDC, 6, NULL);
    register_builtin("ListBox", listbox_proc, CS_DBLCLKS | CS_PARENTDC, 2, NULL);
    register_builtin("ComboLBox", listbox_proc, CS_DBLCLKS | CS_SAVEBITS, 2, NULL);     /* a combo box's */
    register_builtin("ComboBox", combo_proc, CS_DBLCLKS | CS_PARENTDC | CS_HREDRAW | CS_VREDRAW, 2, NULL);
    register_builtin("ScrollBar", scrollbar_proc, CS_DBLCLKS | CS_PARENTDC | CS_HREDRAW | CS_VREDRAW, 20, NULL);
    menu_register();
    mdi_register();
    register_builtin("#32770", DefDlgProcA, CS_DBLCLKS | CS_SAVEBITS | CS_BYTEALIGNWINDOW, DLGWINDOWEXTRA, (HBRUSH)(COLOR_BTNFACE + 1));
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    if (why == DLL_PROCESS_ATTACH)
        link_system();
    return TRUE;
}
