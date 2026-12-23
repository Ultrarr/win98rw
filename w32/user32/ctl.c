/* USER32.DLL for win98rw: the caret, the BUTTON and STATIC controls, the
 * dialog class with its keyboard interface (IsDialogMessage), the dialog
 * item helpers, MessageBox, and the DLL entry point. COMBOBOX: combo.c.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

void notify_parent(struct wnd *w, int code)
{
    if (w->parent && w->parent != desktop)
        SendMessageA(w->parent->h, WM_COMMAND, MAKEWPARAM((u32)w->menu & 0xFFFF, code), (LPARAM)w->h);
}

HFONT ctl_font(HFONT f) { return f ? f : (HFONT)GetStockObject(SYSTEM_FONT); }

static HBRUSH ctl_color(struct wnd *w, HDC dc, UINT msg)
{
    HWND p = w->parent && w->parent != desktop ? w->parent->h : w->h;
    HBRUSH b = (HBRUSH)SendMessageA(p, msg, (WPARAM)dc, (LPARAM)w->h);
    if (!b)
        b = (HBRUSH)DefWindowProcA(w->h, msg, (WPARAM)dc, (LPARAM)w->h);
    return b;
}

/* ------------------------------------------------------------------ caret
 * One caret for the system, drawn by inverting a rectangle of its window.
 * It does not blink; painting the window hides it and shows it again. */

static struct {
    HWND h, last;
    int x, y, cx, cy;
    int hide;           /* ShowCaret/HideCaret count: shown at 0 */
    int drawn, paint_hidden;
} caret;

static void caret_flip(void)
{
    struct wnd *w = W(caret.h);
    if (!w || !visible_chain(w))
        return;
    saves_hush(1);                      /* pictures are taken without it */
    HDC dc = dc_cache_for(w, 1);
    gdi_cursor(mouse_x, mouse_y, 0);
    PatBlt(dc, caret.x, caret.y, caret.cx, caret.cy, DSTINVERT);
    DeleteDC(dc);
    saves_hush(0);
    caret.drawn ^= 1;
}
static void caret_off(void) { if (caret.drawn) caret_flip(); }
static void caret_on(void)
{
    struct wnd *w = W(caret.h);
    if (!caret.drawn && !caret.hide && w && !w->painting)
        caret_flip();
}

void caret_hide_for_paint(struct wnd *w)
{
    if (caret.h == w->h && caret.drawn) {
        caret_flip();
        caret.paint_hidden = 1;
    }
}
/* the pixels of a window that is w or in it are about to move: no caret
 * among them. Says if there was one to put back. */
int caret_away(struct wnd *w)
{
    struct wnd *c = W(caret.h);
    while (c && c != w)
        c = c->parent;
    if (!c || !caret.drawn)
        return 0;
    caret_flip();
    return 1;
}
void caret_back(void) { caret_on(); }
void caret_show_after_paint(struct wnd *w)
{
    if (caret.h == w->h && caret.paint_hidden && !w->painting) {
        caret.paint_hidden = 0;
        caret_on();
    }
}

EXPORT BOOL WINAPI CreateCaret(HWND h, HBITMAP bmp, int cx, int cy)
{
    if (!W(h))
        return FALSE;
    DestroyCaret();
    caret.h = h;
    caret.cx = cx > 0 ? cx : 1;
    caret.cy = cy > 0 ? cy : 16;
    if (caret.last != h)                /* else where its last one was (Windows 98 SE) */
        caret.x = caret.y = 0;
    caret.last = h;
    caret.hide = 1;
    ev(EVENT_OBJECT_CREATE, h, OBJID_CARET, 0);
    return TRUE;
}
EXPORT BOOL WINAPI DestroyCaret(void)
{
    HWND h = caret.h;
    int seen = h && !caret.hide;
    caret_off();
    caret.h = NULL;
    caret.drawn = caret.paint_hidden = 0;
    if (seen)
        ev(EVENT_OBJECT_HIDE, h, OBJID_CARET, 0);
    if (h)
        ev(EVENT_OBJECT_DESTROY, h, OBJID_CARET, 0);
    return TRUE;
}
EXPORT BOOL WINAPI ShowCaret(HWND h)
{
    if (!caret.h || (h && h != caret.h))
        return FALSE;
    if (caret.hide > 0 && !--caret.hide) {
        caret_on();
        ev(EVENT_OBJECT_SHOW, caret.h, OBJID_CARET, 0);
    }
    return TRUE;
}
EXPORT BOOL WINAPI HideCaret(HWND h)
{
    if (!caret.h || (h && h != caret.h))
        return FALSE;
    if (!caret.hide++) {
        caret_off();
        ev(EVENT_OBJECT_HIDE, caret.h, OBJID_CARET, 0);
    }
    return TRUE;
}
EXPORT BOOL WINAPI SetCaretPos(int x, int y)
{
    if (!caret.h)
        return FALSE;
    if (x == caret.x && y == caret.y)
        return TRUE;
    int was = caret.drawn;
    caret_off();
    caret.x = x; caret.y = y;
    if (was)
        caret_on();
    ev(EVENT_OBJECT_LOCATIONCHANGE, caret.h, OBJID_CARET, 0);
    return TRUE;
}
EXPORT BOOL WINAPI GetCaretPos(POINT *p)
{
    if (!p)
        return FALSE;
    p->x = caret.x; p->y = caret.y;
    return caret.h != NULL;
}
EXPORT UINT WINAPI GetCaretBlinkTime(void) { return 530; }
EXPORT BOOL WINAPI SetCaretBlinkTime(UINT ms) { return TRUE; }

/* ----------------------------------------------------------------- BUTTON */

struct btn {
    int check, pushed, focus, held;     /* held: what keeps it down */
    int quiet;                          /* the focus is no click (BM_SETDONTCLICK) */
    HFONT font;
};
enum { HELD_MOUSE = 1, HELD_KEY };
#define BM_SETDONTCLICK_ 0x00F8         /* the name and number of later Windows */

static struct btn *B(struct wnd *w) { return (struct btn *)w->ctl; }
static int btype(struct wnd *w) { return (int)(w->style & BS_TYPEMASK); }

static void btn_text(struct wnd *w, HDC dc, RECT *r, UINT f, int focus)
{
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
        int cw = c.right - c.left, ch = c.bottom - c.top;
        if (f & DT_CENTER) c.left = r->left + (r->right - r->left - cw) / 2;
        else c.left = r->left;
        c.top = (f & DT_SINGLELINE) ? r->top + (r->bottom - r->top - ch) / 2 : r->top;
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

static void radio_glyph(HDC dc, int x, int y, int checked, int disabled)
{
    /* a 12x12 circle: shadow upper-left, highlight lower-right, white inside */
    static const char *rows[12] = {
        "    SSSS    ", "  SSKKKKSS  ", " SKKWWWWKKH ", " SKWWWWWWLH ", "SKWWWWWWWWLH", "SKWWWWWWWWLH",
        "SKWWWWWWWWLH", "SKWWWWWWWWLH", " SKWWWWWWLH ", " SLLWWWWLLH ", "  HHLLLLHH  ", "    HHHH    ",
    };
    COLORREF s = syscolor(COLOR_BTNSHADOW), k = syscolor(COLOR_3DDKSHADOW), wcol = syscolor(disabled ? COLOR_BTNFACE : COLOR_WINDOW),
             l = syscolor(COLOR_3DLIGHT), hcol = syscolor(COLOR_BTNHIGHLIGHT);
    for (int j = 0; j < 12; j++)
        for (int i = 0; i < 12; i++) {
            char c = rows[j][i];
            if (c == ' ') continue;
            SetPixel(dc, x + i, y + j, c == 'S' ? s : c == 'K' ? k : c == 'W' ? wcol : c == 'L' ? l : hcol);
        }
    if (checked) {
        RECT d;
        rc_set(&d, x + 4, y + 4, x + 8, y + 8);
        FillRect(dc, &d, sysbrush(disabled ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
        rc_set(&d, x + 5, y + 3, x + 7, y + 9);
        FillRect(dc, &d, sysbrush(disabled ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
        rc_set(&d, x + 3, y + 5, x + 9, y + 7);
        FillRect(dc, &d, sysbrush(disabled ? COLOR_GRAYTEXT : COLOR_WINDOWTEXT));
    }
}

/* The parent is asked for the colours of every kind: check boxes, radio
 * buttons and groups by WM_CTLCOLORSTATIC, the others by WM_CTLCOLORBTN,
 * whose answer a push button does not use. A BS_USERBUTTON tells the
 * parent by code. */
static void btn_paint(struct wnd *w, HDC dc, int code)
{
    struct btn *b = B(w);
    RECT r;
    GetClientRect(w->h, &r);
    HFONT of = SelectObject(dc, ctl_font(b->font));
    int t = btype(w), dis = (w->style & WS_DISABLED) != 0;
    switch (t) {
    case BS_OWNERDRAW: {
        if (w->parent == desktop)
            break;                      /* nobody to draw it */
        ctl_color(w, dc, WM_CTLCOLORBTN);
        DRAWITEMSTRUCT di = { ODT_BUTTON, (UINT)(u32)w->menu, 0, ODA_DRAWENTIRE,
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
        int y = r.top + (r.bottom - r.top - 13) / 2;
        if (t == BS_RADIOBUTTON || t == BS_AUTORADIOBUTTON)
            radio_glyph(dc, r.left, y, b->check == 1, dis || b->pushed);
        else {
            RECT box;
            rc_set(&box, r.left, y, r.left + 13, y + 13);
            UINT st = DFCS_BUTTONCHECK | (b->check ? DFCS_CHECKED : 0) | (dis || b->pushed || b->check == 2 ? DFCS_INACTIVE : 0);
            DrawFrameControl(dc, &box, DFC_BUTTON, st);
        }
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
    SelectObject(dc, of);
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
    btn_paint(w, dc, code);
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
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        btn_paint(w, dc, BN_PAINT);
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
        btn_redraw(w);
        if (w->style & BS_NOTIFY)
            notify_parent(w, BN_SETFOCUS);
        /* a radio button that is not checked tells of a click, but stays
         * as it is */
        if (W(h) && B(w) && (btype(w) == BS_RADIOBUTTON || btype(w) == BS_AUTORADIOBUTTON) && !b->check &&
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
        btn_redraw(w);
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
        if (btype(w) == BS_RADIOBUTTON || btype(w) == BS_AUTORADIOBUTTON) {
            /* Tab goes to the checked one of a group */
            w->style = (w->style & ~WS_TABSTOP) | (wp ? WS_TABSTOP : 0);
        }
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
    case BM_GETIMAGE: case BM_SETIMAGE:
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* ----------------------------------------------------------------- STATIC */

struct stat { HFONT font; HANDLE image; };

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
        cx += w->wr.right - w->wr.left - (w->cr.right - w->cr.left);
        cy += w->wr.bottom - w->wr.top - (w->cr.bottom - w->cr.top);
    }
    SetWindowPos(w->h, NULL, 0, 0, cx, cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT WINAPI static_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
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
            SetWindowPos(h, NULL, 0, 0, t == SS_ETCHEDHORZ ? cr.right : 2, t == SS_ETCHEDHORZ ? 2 : cr.bottom,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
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
        int t = (int)(w->style & SS_TYPEMASK);
        UINT kind = m == STM_SETICON ? IMAGE_ICON : (UINT)wp;
        int fits = t == SS_ICON ? kind == IMAGE_ICON || kind == IMAGE_CURSOR :
                   t == SS_BITMAP ? kind == IMAGE_BITMAP : t == SS_ENHMETAFILE && kind == IMAGE_ENHMETAFILE;
        if (!fits)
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
    case STM_GETIMAGE: {
        int t = (int)(w->style & SS_TYPEMASK);
        int fits = t == SS_ICON ? wp == IMAGE_ICON || wp == IMAGE_CURSOR :
                   t == SS_BITMAP ? wp == IMAGE_BITMAP : t == SS_ENHMETAFILE && wp == IMAGE_ENHMETAFILE;
        return fits ? (LRESULT)s->image : 0;
    }
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* ---------------------------------------------------------------- dialogs
 * The dialog class keeps its DLGPROC, result and default button in the
 * window's extra bytes, after DWL_MSGRESULT, DWL_DLGPROC and DWL_USER. */

#define PUSH_BUTTON (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)
static void hide_default(HWND dlg, HWND at);
static void show_default(HWND dlg, HWND from, HWND to);
static void focus_on(HWND c);

EXPORT LRESULT WINAPI DefDlgProcA(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    DLGPROC p = (DLGPROC)GetWindowLongA(h, DWL_DLGPROC);
    if (p) {
        SetWindowLongA(h, DWL_MSGRESULT, 0);
        INT_PTR r = p(h, m, wp, lp);
        if (!W(h))
            return 0;
        if (r) {
            switch (m) {
            case WM_CTLCOLORMSGBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
            case WM_CTLCOLORDLG: case WM_CTLCOLORSCROLLBAR: case WM_CTLCOLORSTATIC:
            case WM_COMPAREITEM: case WM_VKEYTOITEM: case WM_CHARTOITEM: case WM_QUERYDRAGICON: case WM_INITDIALOG:
                return r;
            }
            return GetWindowLongA(h, DWL_MSGRESULT);
        }
    }
    switch (m) {
    case WM_ERASEBKGND: {
        RECT r;
        GetClientRect(h, &r);
        HBRUSH b = (HBRUSH)SendMessageA(h, WM_CTLCOLORDLG, wp, (LPARAM)h);
        FillRect((HDC)wp, &r, b ? b : sysbrush(COLOR_BTNFACE));
        return 1;
    }
    case WM_CLOSE: {
        HWND c = GetDlgItem(h, IDCANCEL);
        if (!c || IsWindowEnabled(c))
            PostMessageA(h, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), (LPARAM)c);
        return 0;
    }
    case WM_GETFONT:
        return GetWindowLongA(h, DWL_FONT_);
    case DM_GETDEFID: {
        int id = GetWindowLongA(h, DWL_DEFID_);
        return MAKELONG(id ? id : IDOK, DC_HASDEFID);
    }
    case DM_SETDEFID: {
        int was = GetWindowLongA(h, DWL_DEFID_);
        HWND to = GetDlgItem(h, (int)LOWORD(wp));
        if (to)
            show_default(h, GetDlgItem(h, was ? was : IDOK), to);
        if (!W(h))
            return TRUE;
        if (to)
            ev(EVENT_OBJECT_DEFACTIONCHANGE, h, OBJID_WINDOW, 0);
        SetWindowLongA(h, DWL_DEFID_, (LONG)wp);
        return TRUE;
    }
    case WM_NEXTDLGCTL: {
        HWND n = LOWORD(lp) ? (HWND)wp : GetNextDlgTabItem(h, GetFocus(), wp != 0);
        if (n)
            dlg_go_to(h, n);
        return 0;
    }
    case WM_ACTIVATE: {                 /* the focus comes back where it was; no button has the thick border meanwhile */
        HWND f = GetFocus();
        if (LOWORD(wp) == WA_INACTIVE) {
            if (!w->dlg_focus && f && IsChild(h, f)) {
                w->dlg_focus = f;
                hide_default(h, f);
            }
        } else {
            HWND c = w->dlg_focus;
            w->dlg_focus = NULL;
            if (c && IsWindowEnabled(c) && IsChild(h, c) && !w->iconic) {
                if (f != c)
                    show_default(h, f && W(f)->tid == MET() ? f : NULL, c);
                SetFocus(c);
            }
        }
        return 0;
    }
    case WM_SHOWWINDOW:                 /* a dialog about to go already looks inactive */
        if (!wp) {
            HWND f = GetFocus();
            if (f && IsChild(h, f)) {
                w->dlg_focus = f;
                hide_default(h, f);
            }
        }
        break;
    case WM_SETFOCUS:                   /* a dialog does not keep the focus */
        if (!(GetWindowWord(h, DWL_ENDED_) & DLG_ENDED))
            dlg_first_focus(h);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

EXPORT BOOL WINAPI EndDialog(HWND h, INT_PTR r)
{
    if (!W(h))
        return FALSE;
    struct wnd *w = W(h);
    HWND owner = ISCHILD(w) ? w->parent != desktop ? w->parent->h : NULL : GetWindow(h, GW_OWNER);
    SetWindowLongA(h, DWL_RESULT_, (LONG)r);
    SetWindowWord(h, DWL_ENDED_, DLG_ENDED);
    if (owner)                          /* also that of one that is not modal */
        EnableWindow(owner, TRUE);
    if (GetFocus() && IsChild(h, GetFocus()))
        SetFocus(h);
    /* without WM_SHOWWINDOW */
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_HIDEWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    if (GetActiveWindow() == h) {
        if (owner)
            SetActiveWindow(owner);
        else                            /* nothing is active until DestroyWindow, and nobody is told */
            activate_none(h);
    }
    PostMessageA(h, WM_NULL, 0, 0);     /* a loop that waits looks again */
    return TRUE;
}

static int tabbable(struct wnd *c)
{
    return (c->style & WS_TABSTOP) && ISVIS(c) && !(c->style & WS_DISABLED);
}

/* the controls in tab order; a visible child with WS_EX_CONTROLPARENT
 * (a property sheet page) stands for its own controls */
static int tab_list(struct wnd *d, struct wnd **list, int n)
{
    for (struct wnd *s = d->child; s && n < 256; s = s->next) {
        if ((s->exstyle & WS_EX_CONTROLPARENT) && ISVIS(s) && !(s->style & WS_DISABLED) && s->child)
            n = tab_list(s, list, n);
        else
            list[n++] = s;
    }
    return n;
}

/* The part of the dialog that ctl's keys go around in: the dialog, or,
 * for a control below a window without WS_EX_CONTROLPARENT, that window */
static struct wnd *key_root(struct wnd *d, struct wnd *c)
{
    struct wnd *p = c;
    while (p && p != d && p->parent && (p == c || (p->exstyle & WS_EX_CONTROLPARENT)))
        p = p->parent;
    return p ? p : d;
}

/* When Tab has nowhere to go: ctl itself. Without one, the first control in
 * any state, but not a window for other controls that is hidden or disabled;
 * the dialog, if it is empty. A window without a parent counts as none. */
EXPORT HWND WINAPI GetNextDlgTabItem(HWND dlg, HWND ctl, BOOL prev)
{
    struct wnd *d = W(dlg), *c = ctl == dlg ? NULL : W(ctl);
    if (c && (!c->parent || c->parent == desktop))
        c = NULL;
    if (!d || (c ? !IsChild(dlg, ctl) : prev))
        return NULL;
    struct wnd *list[256];
    int n = tab_list(c ? key_root(d, c) : d, list, 0), at = -1;
    for (int i = 0; i < n; i++)
        if (list[i] == c)
            at = i;
    for (int k = 1; k <= n; k++) {
        int i = at < 0 ? (prev ? n - k : k - 1) : ((at + (prev ? -k : k)) % n + n) % n;
        if (tabbable(list[i]))
            return list[i]->h;
    }
    if (c)
        return ctl;
    for (int i = 0; i < n; i++)
        if (!(list[i]->exstyle & WS_EX_CONTROLPARENT) || (ISVIS(list[i]) && !(list[i]->style & WS_DISABLED)))
            return list[i]->h;
    return n ? NULL : dlg;
}

/* A group ends before the next WS_GROUP. Past the dialog's last control the
 * search goes on with its first: only a control with WS_GROUP sends it
 * back to the start of the group. */
EXPORT HWND WINAPI GetNextDlgGroupItem(HWND dlg, HWND ctl, BOOL prev)
{
    struct wnd *d = W(dlg), *c = ctl == dlg ? NULL : W(ctl), *list[256];
    if (!d || (c ? !IsChild(dlg, ctl) : prev))
        return NULL;
    int n = tab_list(c ? key_root(d, c) : d, list, 0), at = -1;
    for (int i = 0; i < n; i++)
        if (list[i] == c)
            at = i;
    if (c && at < 0)
        return ctl;
    int first = imax(at, 0);
    while (first > 0 && !(list[first]->style & WS_GROUP))
        first--;
    int i = at, back = 0;
    for (int k = 0; k < 2 * n; k++) {
        if (!prev) {
            i = (i + 1) % n;
            if (c && (list[i]->style & WS_GROUP) && i != at) {
                if (back++)
                    break;
                i = first;
            }
        } else if (list[i]->style & WS_GROUP) {
            while (i + 1 < n && !(list[i + 1]->style & WS_GROUP))
                i++;
        } else
            i = i ? i - 1 : n - 1;
        if (i == at)
            break;
        if (ISVIS(list[i]) && !(list[i]->style & WS_DISABLED))
            return list[i]->h;
    }
    return ctl;
}

/* WM_INITDIALOG's TRUE and the dialog's own WM_SETFOCUS: the first control
 * for Tab, or the first of all (a disabled one does not get the focus), an
 * edit with its text selected */
static void focus_on(HWND c)
{
    if (SendMessageA(c, WM_GETDLGCODE, 0, 0) & DLGC_HASSETSEL)
        SendMessageA(c, EM_SETSEL, 0, -1);
    if (W(c))
        SetFocus(c);
}

HWND dlg_first_control(HWND dlg)
{
    HWND c = GetNextDlgTabItem(dlg, NULL, FALSE);
    return c ? c : GetWindow(dlg, GW_CHILD);
}

void dlg_first_focus(HWND dlg)
{
    HWND c = dlg_first_control(dlg);
    focus_on(c ? c : dlg);
}

static HWND default_button(HWND dlg, int *id)
{
    LRESULT d = SendMessageA(dlg, DM_GETDEFID, 0, 0);
    *id = HIWORD(d) == DC_HASDEFID ? LOWORD(d) : IDOK;
    return GetDlgItem(dlg, *id);
}


/* no push button has the thick border any more; the controls are asked
 * once around, from at on */
static void hide_default(HWND dlg, HWND at)
{
    struct wnd *d = W(dlg), *list[256];
    HWND h[256];
    int n = d ? tab_list(d, list, 0) : 0, from = 0;
    for (int i = 0; i < n; i++) {
        h[i] = list[i]->h;
        if (h[i] == at)
            from = i;
    }
    for (int k = 0; k < n; k++) {
        HWND c = h[(from + k) % n];
        if (W(c) && (SendMessageA(c, WM_GETDLGCODE, 0, 0) & DLGC_DEFPUSHBUTTON) && W(c))
            SendMessageA(c, BM_SETSTYLE, BS_PUSHBUTTON, TRUE);
    }
}

/* The thick border as the focus goes from one control to the other (either
 * may be NULL): to a push button that gets it, else to the dialog's default
 * button. The questions come in the order of Windows 98 SE. */
static void show_default(HWND dlg, HWND from, HWND to)
{
    LRESULT now = to ? SendMessageA(to, WM_GETDLGCODE, 0, 0) : 0;
    LRESULT was = from && W(from) ? SendMessageA(from, WM_GETDLGCODE, 0, 0) : 0;
    if ((now | was) & PUSH_BUTTON)
        hide_default(dlg, to);
    if (!(now & DLGC_UNDEFPUSHBUTTON)) {
        if (!W(dlg))
            return;
        LRESULT d = SendMessageA(dlg, DM_GETDEFID, 0, 0);
        to = HIWORD(d) == DC_HASDEFID ? GetDlgItem(dlg, LOWORD(d)) : NULL;
        if (!to || !(SendMessageA(to, WM_GETDLGCODE, 0, 0) & DLGC_UNDEFPUSHBUTTON))
            return;
    }
    if (W(to))
        SendMessageA(to, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
}

/* A key of the dialog moves the focus to c. (SetFocus alone does not move
 * the thick border.) */
void dlg_go_to(HWND dlg, HWND c)
{
    HWND from = GetFocus();
    focus_on(c);
    if (W(dlg))
        show_default(dlg, from && IsChild(dlg, from) ? from : NULL, c);
}

static HWND dlg_mnemonic(struct wnd *d, int ch)
{
    ch = (u8)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(u8)ch);
    for (struct wnd *c = d->child; c; c = c->next) {
        if (!ISVIS(c) || (c->style & WS_DISABLED))
            continue;
        if (c->exstyle & WS_EX_CONTROLPARENT) {
            HWND r = dlg_mnemonic(c, ch);
            if (r)
                return r;
            continue;
        }
        if (c->cls->wc.lpfnWndProc == edit_proc || c->cls->wc.lpfnWndProc == listbox_proc ||
            c->cls->wc.lpfnWndProc == combo_proc)
            continue;
        if ((c->style & SS_NOPREFIX) && c->cls->wc.lpfnWndProc == static_proc)
            continue;
        for (const char *s = c->text; *s; s++)
            if (s[0] == '&' && s[1] != '&') {
                int k = (u8)(UINT_PTR)CharLowerA((LPSTR)(UINT_PTR)(u8)s[1]);
                if (k == ch)
                    return c->h;
                break;
            } else if (s[0] == '&')
                s++;
    }
    return NULL;
}

EXPORT BOOL WINAPI IsDialogMessageA(HWND dlg, MSG *msg)
{
    struct wnd *d = W(dlg);
    if (!d || !msg || (msg->hwnd != dlg && !IsChild(dlg, msg->hwnd)))
        return FALSE;
    if ((msg->message == WM_CHAR || msg->message == WM_SYSCHAR) && msg->wParam > ' ' && msg->wParam != 127) {
        /* mnemonics: Alt+letter always, a plain letter when the focus does not take characters */
        LRESULT code = SendMessageA(msg->hwnd, WM_GETDLGCODE, msg->wParam, (LPARAM)msg);
        if (msg->message == WM_SYSCHAR || !(code & (DLGC_WANTCHARS | DLGC_WANTALLKEYS | DLGC_WANTMESSAGE))) {
            HWND c = dlg_mnemonic(d, (int)(u8)msg->wParam);
            if (c) {
                LRESULT cc = SendMessageA(c, WM_GETDLGCODE, 0, 0);
                if (cc & DLGC_STATIC) {             /* a label: the control after it */
                    HWND n = GetNextDlgTabItem(dlg, c, FALSE);
                    if (n)
                        dlg_go_to(dlg, n);
                } else if (cc & (DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON)) {
                    /* pressed without the focus */
                    SendMessageA(c, BM_SETSTATE, TRUE, 0);
                    SendMessageA(c, BM_SETSTATE, FALSE, 0);
                    if (W(c))
                        SendMessageA(GetParent(c), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(c), BN_CLICKED), (LPARAM)c);
                } else {
                    /* the click comes once, from BM_CLICK */
                    if (cc & DLGC_RADIOBUTTON)
                        SendMessageA(c, BM_SETDONTCLICK_, TRUE, 0);
                    dlg_go_to(dlg, c);
                    if (cc & DLGC_RADIOBUTTON)
                        SendMessageA(c, BM_SETDONTCLICK_, FALSE, 0);
                    if (cc & DLGC_BUTTON)
                        SendMessageA(c, BM_CLICK, TRUE, 0);
                }
                return TRUE;
            }
            if (msg->message == WM_SYSCHAR)
                return TRUE;
        }
    }
    if (msg->message == WM_KEYDOWN || msg->message == WM_CHAR) {
        LRESULT code = SendMessageA(msg->hwnd, WM_GETDLGCODE, msg->wParam, (LPARAM)msg);
        int want_all = (code & DLGC_WANTALLKEYS) || (code & DLGC_WANTMESSAGE);
        int shift = (GetKeyState(VK_SHIFT) & 0x80) != 0;
        switch (msg->wParam) {
        case VK_TAB:
            if (want_all || (code & DLGC_WANTTAB))
                break;
            if (msg->message == WM_KEYDOWN) {
                HWND n = GetNextDlgTabItem(dlg, GetFocus(), shift);
                if (n)
                    dlg_go_to(dlg, n);
            }
            return TRUE;
        case VK_RETURN:
            if (want_all)
                break;
            if (msg->message == WM_KEYDOWN) {
                int id;
                HWND b;
                if ((b = GetFocus()) != NULL && (SendMessageA(b, WM_GETDLGCODE, 0, 0) & DLGC_DEFPUSHBUTTON))
                    b = msg->hwnd, id = GetDlgCtrlID(b);
                else
                    b = default_button(dlg, &id);
                if (!b || IsWindowEnabled(b))
                    SendMessageA(dlg, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), (LPARAM)b);
            }
            return TRUE;
        case VK_ESCAPE:
            if (want_all)
                break;
            if (msg->message == WM_KEYDOWN) {
                HWND c = GetDlgItem(dlg, IDCANCEL);
                SendMessageA(dlg, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), (LPARAM)c);
            }
            return TRUE;
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
            if (msg->message != WM_KEYDOWN || want_all || (code & DLGC_WANTARROWS))
                break;
            {
                HWND n = GetNextDlgGroupItem(dlg, msg->hwnd, msg->wParam == VK_LEFT || msg->wParam == VK_UP);
                if (n && n != msg->hwnd) {
                    dlg_go_to(dlg, n);
                    if ((SendMessageA(n, WM_GETDLGCODE, 0, 0) & DLGC_RADIOBUTTON) &&
                        (GetWindowLongA(n, GWL_STYLE) & 0xF) == BS_AUTORADIOBUTTON && !SendMessageA(n, BM_GETCHECK, 0, 0))
                        SendMessageA(n, BM_CLICK, TRUE, 0);
                }
            }
            return TRUE;
        }
    }
    TranslateMessage(msg);
    DispatchMessageA(msg);
    return TRUE;
}

/* The owner of a modal dialog is disabled before the dialog is made; its
 * WM_INITDIALOG finds it so, and no window with the focus. FALSE: it was
 * disabled already (or there is none), and stays so. */
/* 0: no owner; 1: disabled now; 2: it was already. EndDialog enables it
 * in either case, a dialog that is not made only what it disabled. */
int dlg_lock_owner(HWND owner)
{
    if (!owner)
        return 0;
    if (!IsWindowEnabled(owner))
        return 2;
    EnableWindow(owner, FALSE);
    return 1;
}

/* The loop of a modal dialog. It is shown when the queue has nothing for the
 * thread, and with idle the owner hears then (WM_ENTERIDLE) that it waits.
 * EndDialog enables the owner; a dialog destroyed without it, or a
 * WM_QUIT, leaves it disabled, as in Windows 98. */
INT_PTR modal_loop(HWND dlg, HWND owner, int idle)
{
    MSG m;
    int quit = 0;
    if (GetCapture())
        ReleaseCapture();
    /* Windows 98 SE tells of the start only when there is something to do */
    if (ev_hooks && PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE))
        ev(EVENT_SYSTEM_DIALOGSTART, dlg, OBJID_WINDOW, 0);
    while (W(dlg) && !(GetWindowWord(dlg, DWL_ENDED_) & DLG_ENDED)) {
        if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE)) {
            if (!(W(dlg)->style & WS_VISIBLE)) {
                ShowWindow(dlg, SW_SHOW);
                UpdateWindow(dlg);
            }
            if (idle && owner && W(dlg))
                SendMessageA(owner, WM_ENTERIDLE, MSGF_DIALOGBOX, (LPARAM)dlg);
            if (!W(dlg) || (GetWindowWord(dlg, DWL_ENDED_) & DLG_ENDED))
                break;
        }
        if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            quit = 1;
            break;
        }
        if (!IsDialogMessageA(dlg, &m)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
    }
    if (!W(dlg))
        return 0;
    INT_PTR r = quit ? LOWORD(GetWindowLongA(dlg, DWL_DEFID_)) : GetWindowLongA(dlg, DWL_RESULT_);
    if (quit && !r)
        r = IDOK;                       /* Windows 98 has the default button's ID there */
    ev(EVENT_SYSTEM_DIALOGEND, dlg, OBJID_WINDOW, 0);
    DestroyWindow(dlg);
    return r;
}

/* ------------------------------------------------------ dialog item helpers */

EXPORT LRESULT WINAPI SendDlgItemMessageA(HWND h, int id, UINT m, WPARAM wp, LPARAM lp)
{
    HWND c = GetDlgItem(h, id);
    return c ? SendMessageA(c, m, wp, lp) : 0;
}
EXPORT BOOL WINAPI SetDlgItemTextA(HWND h, int id, LPCSTR s) { HWND c = GetDlgItem(h, id); return c && SetWindowTextA(c, s); }
EXPORT UINT WINAPI GetDlgItemTextA(HWND h, int id, LPSTR s, int n)
{
    HWND c = GetDlgItem(h, id);
    if (!c) {
        if (n > 0) s[0] = 0;
        return 0;
    }
    return (UINT)GetWindowTextA(c, s, n);
}
EXPORT BOOL WINAPI SetDlgItemInt(HWND h, int id, UINT v, BOOL sign)
{
    char b[16];
    snprintf_(b, sizeof b, sign ? "%d" : "%u", v);
    return SetDlgItemTextA(h, id, b);
}
EXPORT UINT WINAPI GetDlgItemInt(HWND h, int id, BOOL *ok, BOOL sign)
{
    char b[32], *p = b;
    GetDlgItemTextA(h, id, b, sizeof b);
    while (*p == ' ') p++;
    int neg = 0;
    if (*p == '-' && sign) neg = 1, p++;
    if (*p < '0' || *p > '9') {
        if (ok) *ok = FALSE;
        return 0;
    }
    UINT v = 0;
    while (*p >= '0' && *p <= '9') v = v * 10 + (UINT)(*p++ - '0');
    if (ok) *ok = TRUE;
    return neg ? (UINT)-(int)v : v;
}
EXPORT BOOL WINAPI CheckDlgButton(HWND h, int id, UINT c) { SendDlgItemMessageA(h, id, BM_SETCHECK, c, 0); return TRUE; }
EXPORT UINT WINAPI IsDlgButtonChecked(HWND h, int id) { return (UINT)SendDlgItemMessageA(h, id, BM_GETCHECK, 0, 0); }
EXPORT BOOL WINAPI CheckRadioButton(HWND h, int first, int last, int id)
{
    for (int i = first; i <= last; i++)
        SendDlgItemMessageA(h, i, BM_SETCHECK, i == id, 0);
    return TRUE;
}
EXPORT LONG WINAPI GetDialogBaseUnits(void) { return MAKELONG(8, 16); }
EXPORT BOOL WINAPI MapDialogRect(HWND h, RECT *r)
{
    /* the dialog's own base units (its template font), else the system font's */
    LONG b = W(h) && W(h)->nextra >= DWL_BASE_ + 4 ? GetWindowLongA(h, DWL_BASE_) : 0;
    int bx = LOWORD(b) ? LOWORD(b) : 8, by = HIWORD(b) ? HIWORD(b) : 16;
    r->left = (r->left * bx + 2) / 4; r->right = (r->right * bx + 2) / 4;    /* as dlg.c dlu_x */
    r->top = (r->top * by + 4) / 8; r->bottom = (r->bottom * by + 4) / 8;
    return TRUE;
}

/* ------------------------------------------------------------- MessageBox */

/* Laid out as Windows 98 does (measured there): the message font, text and
 * buttons 11 pixels from the edges and 15 apart, heights and the text's
 * top in whole dialog units (13 pixels are 8 units), a text line at most
 * 5/8 of the screen less the margins. Without a Cancel button (and with
 * more than one) there is no way out but the buttons: the system menu has
 * no Close and the close box is greyed; for a lone OK too, though Escape
 * still ends that one. */
#define MB_UNITS(px) (((px) * 8 + 6) / 13)      /* nearest */
#define MB_UNITS_UP(px) (((px) * 8 + 12) / 13)
#define MB_PIXELS(du) (((du) * 13 + 4) / 8)

struct mbox {
    LPCSTR text;
    UINT type;
    int ids[3], n;
    HWND *held;                         /* the windows an MB_TASKMODAL box disabled */
    int nheld;
};

/* MB_TASKMODAL without an owner takes the input from every top-level window
 * of the calling thread; one that was disabled before stays so afterwards. */
static void task_hold(struct mbox *b)
{
    int max = 0;
    for (struct wnd *w = desktop->child; w; w = w->next)
        max += w->tid == MET() && !(w->style & WS_DISABLED);
    if (!max || !(b->held = mem_alloc_raw((unsigned)max * sizeof *b->held)))
        return;
    for (struct wnd *w = desktop->child; w && b->nheld < max; w = w->next)
        if (w->tid == MET() && !(w->style & WS_DISABLED))
            b->held[b->nheld++] = w->h;
    for (int i = 0; i < b->nheld; i++)
        EnableWindow(b->held[i], FALSE);
}

static void task_release(struct mbox *b)
{
    HWND *held = b->held;
    int n = b->nheld;
    b->held = NULL;                     /* WM_ENABLE may end the box again */
    b->nheld = 0;
    for (int i = 0; i < n; i++)
        EnableWindow(held[i], TRUE);
    if (held)
        mem_free(held);
}

static INT_PTR CALLBACK mbox_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_COMMAND && HIWORD(wp) == BN_CLICKED) {
        int id = LOWORD(wp);
        struct mbox *b = (struct mbox *)GetWindowLongA(h, DWL_USER);
        int ok = 0;
        for (int i = 0; b && i < b->n; i++)
            ok |= b->ids[i] == id;
        if (id == IDCANCEL && !ok && b && b->n == 1 && b->ids[0] == IDOK)
            id = IDOK, ok = 1;          /* Esc closes an OK-only box */
        if (ok) {
            task_release(b);            /* first, so that one of them can be active next */
            EndDialog(h, id);
        }
        return TRUE;
    }
    return FALSE;
}

static const char *btn_name(int id, WORD lang);
const char *box_word(int id) { return btn_name(id, 0); }     /* sysbox.c */
static const char *btn_name(int id, WORD lang)
{
    switch (id) {
    case IDOK: return ui_text(UI_OK, lang);
    case IDCANCEL: return ui_text(UI_CANCEL, lang);
    case IDABORT: return ui_text(UI_ABORT, lang);
    case IDRETRY: return ui_text(UI_RETRY, lang);
    case IDIGNORE: return ui_text(UI_IGNORE, lang);
    case IDYES: return ui_text(UI_YES, lang);
    case IDNO: return ui_text(UI_NO, lang);
    case IDCLOSE: return ui_text(UI_CLOSE_BUTTON, lang);
    }
    return "";
}

static int box_run(HWND owner, struct mbox b, LPCSTR caption, int def, WORD lang);

EXPORT int WINAPI MessageBoxExA(HWND owner, LPCSTR text, LPCSTR caption, UINT type, WORD lang)
{
    wnd_init();
    struct mbox b = { text ? text : "", type, .n = 0 };
    /* on the debug console too: a box behind a full-screen game is
     * otherwise invisible */
    dbgout("user32: MessageBox \"%s\": %s\n", caption ? caption : "", b.text);
    switch (type & MB_TYPEMASK) {
    case MB_OKCANCEL: b.ids[0] = IDOK; b.ids[1] = IDCANCEL; b.n = 2; break;
    case MB_ABORTRETRYIGNORE: b.ids[0] = IDABORT; b.ids[1] = IDRETRY; b.ids[2] = IDIGNORE; b.n = 3; break;
    case MB_YESNOCANCEL: b.ids[0] = IDYES; b.ids[1] = IDNO; b.ids[2] = IDCANCEL; b.n = 3; break;
    case MB_YESNO: b.ids[0] = IDYES; b.ids[1] = IDNO; b.n = 2; break;
    case MB_RETRYCANCEL: b.ids[0] = IDRETRY; b.ids[1] = IDCANCEL; b.n = 2; break;
    default: b.ids[0] = IDOK; b.n = 1; break;
    }
    int def = (int)((type & MB_DEFMASK) >> 8);
    return box_run(owner, b, caption, def < b.n ? def : 0, lang);
}

/* The box itself: button def is the default one; returns the id pressed. */
static int box_run(HWND owner, struct mbox b, LPCSTR caption, int def, WORD lang)
{
    UINT type = b.type;
    /* measure the text */
    HDC dc = GetDC(NULL);
    HFONT font = message_font();
    HFONT of = SelectObject(dc, font);
    static const LPCSTR icon_ids[4] = { IDI_HAND, IDI_QUESTION, IDI_EXCLAMATION, IDI_ASTERISK };
    UINT ik = (type & MB_ICONMASK) >> 4;
    int iw = ik >= 1 && ik <= 4 ? 48 : 0;           /* the icon and its gap */
    RECT tr;
    rc_set(&tr, 0, 0, scr_w * 5 / 8 - 28 - iw, 0);
    DrawTextA(dc, b.text, -1, &tr, DT_CALCRECT | DT_WORDBREAK | DT_EXPANDTABS | DT_NOPREFIX);
    SelectObject(dc, of);
    ReleaseDC(NULL, dc);
    int bw = 75, bh = 23, gap = 6, mg = 11;
    int buttons_w = b.n * bw + (b.n - 1) * gap;
    int th = *b.text ? tr.bottom - tr.top : 0;
    int sh = MB_PIXELS(MB_UNITS_UP(th) + 1);        /* the text's window */
    int area = imax(sh, iw ? 34 : 0);
    int ty = iw && th < 32 ? MB_PIXELS(MB_UNITS(mg + (32 - th) / 2)) : mg;
    int cw = imax(iw + tr.right - tr.left, buttons_w) + 2 + 2 * mg - 1;
    int ch = mg + area + 15 + bh + mg;
    RECT wr;
    rc_set(&wr, 0, 0, cw, ch);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    int sysmodal = (type & MB_MODEMASK) == MB_SYSTEMMODAL;
    DWORD exstyle = WS_EX_CONTROLPARENT | WS_EX_WINDOWEDGE | (sysmodal ? 0 : WS_EX_DLGMODALFRAME) |
                    (sysmodal || (type & MB_TOPMOST) ? WS_EX_TOPMOST : 0);
    AdjustWindowRectEx(&wr, style, FALSE, exstyle);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    if (!caption)
        caption = ui_text(UI_ERROR, lang);
    int locked = dlg_lock_owner(owner);
    if (!owner && (type & MB_MODEMASK) == MB_TASKMODAL)
        task_hold(&b);
    HWND dlg = CreateWindowExA(exstyle, "#32770", caption, style,
                               (scr_w - cw) / 2, (scr_h - ch) / 2 - 4, ww, wh, owner, NULL, NULL, NULL);
    if (!dlg) {
        if (locked == 1)
            EnableWindow(owner, TRUE);
        task_release(&b);
        return 0;
    }
    SetWindowLongA(dlg, DWL_DLGPROC, (LONG)mbox_proc);
    SetWindowLongA(dlg, DWL_USER, (LONG)&b);
    int cancel = 0;
    for (int i = 0; i < b.n; i++)
        cancel |= b.ids[i] == IDCANCEL;
    if (!cancel)
        DeleteMenu(GetSystemMenu(dlg, FALSE), SC_CLOSE, MF_BYCOMMAND);
    if (iw) {
        HWND ic = CreateWindowExA(0, "Static", "", WS_CHILD | WS_VISIBLE | SS_ICON, mg, mg, 32, 32, dlg, (HMENU)20, NULL, NULL);
        SendMessageA(ic, STM_SETICON, (WPARAM)LoadIconA(NULL, icon_ids[ik - 1]), 0);
    }
    HWND st = CreateWindowExA(0, "Static", b.text, WS_CHILD | WS_VISIBLE | WS_GROUP | SS_LEFT | SS_NOPREFIX,
                              mg + iw, ty, cw - 2 * mg + 1 - iw, sh, dlg, (HMENU)0xFFFF, NULL, NULL);
    SendMessageA(st, WM_SETFONT, (WPARAM)font, FALSE);
    int x = (cw - buttons_w) / 2, y = ch - mg - bh;
    HWND defb = NULL;
    for (int i = 0; i < b.n; i++) {
        HWND c = CreateWindowExA(0, "Button", btn_name(b.ids[i], lang),
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | (i == 0 ? WS_GROUP : 0) | (i == def ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                                 x + i * (bw + gap), y, bw, bh, dlg, (HMENU)(u32)b.ids[i], NULL, NULL);
        SendMessageA(c, WM_SETFONT, (WPARAM)font, FALSE);
        if (i == def)
            defb = c;
    }
    SendMessageA(dlg, DM_SETDEFID, (WPARAM)b.ids[def], 0);
    ShowWindow(dlg, SW_SHOW);
    if (defb)
        SetFocus(defb);
    MessageBeep(type & MB_ICONMASK);
    int r = (int)modal_loop(dlg, owner, 0);
    task_release(&b);                   /* the box went without a button: WM_QUIT, DestroyWindow */
    return r;
}

EXPORT int WINAPI MessageBoxA(HWND owner, LPCSTR text, LPCSTR caption, UINT type)
{
    return MessageBoxExA(owner, text, caption, type, 0);
}

EXPORT int WINAPI MessageBoxIndirectA(const MSGBOXPARAMSA *p)
{
    return MessageBoxExA(p->hwndOwner, p->lpszText, p->lpszCaption, p->dwStyle, (WORD)p->dwLanguageId);
}

/* --------------------------------------------------------------- the DLL */

void ctl_register(void)
{
    register_builtin("Button", button_proc, CS_DBLCLKS | CS_PARENTDC | CS_HREDRAW | CS_VREDRAW, 0, NULL);
    register_builtin("Static", static_proc, CS_DBLCLKS | CS_PARENTDC, 0, NULL);
    register_builtin("Edit", edit_proc, CS_DBLCLKS | CS_PARENTDC, 0, NULL);
    register_builtin("ListBox", listbox_proc, CS_DBLCLKS | CS_PARENTDC, 2, NULL);
    register_builtin("ComboLBox", listbox_proc, CS_DBLCLKS | CS_SAVEBITS, 2, NULL);     /* a combo box's */
    register_builtin("ComboBox", combo_proc, CS_DBLCLKS | CS_PARENTDC | CS_HREDRAW | CS_VREDRAW, 2, NULL);
    register_builtin("ScrollBar", scrollbar_proc, CS_DBLCLKS | CS_PARENTDC | CS_HREDRAW | CS_VREDRAW, 0, NULL);
    menu_register();
    mdi_register();
    register_builtin("#32770", DefDlgProcA, CS_DBLCLKS | CS_SAVEBITS | CS_BYTEALIGNWINDOW, DLGWINDOWEXTRA, (HBRUSH)(COLOR_BTNFACE + 1));
}

EXPORT BOOL WINAPI DllMain(HINSTANCE h, DWORD why, LPVOID r)
{
    return TRUE;
}
