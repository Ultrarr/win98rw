/* COMDLG32.DLL for win98rw: ChooseColor.
 *
 * The left half has the 48 basic colours and the program's 16 custom ones,
 * the right half, shown by CC_FULLOPEN or "Define Custom Colors", the field
 * of hues and saturations, the bar of luminosities, a sample and six numbers.
 * The controls carry the numbers of colordlg.h: a program's template may
 * move them or leave out any, and its hook procedure sees every message
 * before the dialog does. What Windows 98 SE does is in
 * docs/cleanroom/color-font-dialogs.md.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "cdlg.h"

static const COLORREF basic[48] = {
    RGB(255,128,128), RGB(255,255,128), RGB(128,255,128), RGB(0,255,128), RGB(128,255,255), RGB(0,128,255), RGB(255,128,192), RGB(255,128,255),
    RGB(255,0,0), RGB(255,255,0), RGB(128,255,0), RGB(0,255,64), RGB(0,255,255), RGB(0,128,192), RGB(128,128,192), RGB(255,0,255),
    RGB(128,64,64), RGB(255,128,64), RGB(0,255,0), RGB(0,128,128), RGB(0,64,128), RGB(128,128,255), RGB(128,0,64), RGB(255,0,128),
    RGB(128,0,0), RGB(255,128,0), RGB(0,128,0), RGB(0,128,64), RGB(0,0,255), RGB(0,0,160), RGB(128,0,128), RGB(128,0,255),
    RGB(64,0,0), RGB(128,64,0), RGB(0,64,0), RGB(0,64,64), RGB(0,0,128), RGB(0,0,64), RGB(64,0,64), RGB(64,0,128),
    RGB(0,0,0), RGB(128,128,0), RGB(128,128,64), RGB(128,128,128), RGB(64,128,128), RGB(192,192,192), RGB(64,0,64), RGB(255,255,255),
};

#define NBASIC 48
#define NCUSTOM 16
#define COLS 8
#define GAP 5               /* between two boxes */
#define EDGE 3              /* before the first one */
#define SCALE 240           /* hue, saturation and luminosity go to here */
#define MAXHUE 239
#define NOHUE 160           /* the hue of a grey */
#define ARROW 5             /* the mark beside the bar */

struct cc {
    CHOOSECOLORA c;         /* what the hook gets: a copy */
    COLORREF custom[NCUSTOM];
    COLORREF cur;
    int h, s, l;            /* of cur: kept, a colour alone does not give them back */
    int open;               /* the right half is shown */
    int full;               /* the width of the whole dialog */
    int mark;               /* the box chosen: a basic one, or NBASIC + a custom one */
    int at[2];              /* the box with the focus, basic and custom */
    int next;               /* the custom box "Add" fills */
    int drag;               /* COLOR_RAINBOW or COLOR_LUMSCROLL while the button is down */
    int busy;               /* the numbers are being set, not typed */
    WNDPROC was;            /* of the static controls painted here */
    HBITMAP rainbow;
};

/* ------------------------------------------------------------- colours */

static void to_hsl(struct cc *c)
{
    int r = GetRValue(c->cur), g = GetGValue(c->cur), b = GetBValue(c->cur);
    int hi = max(r, max(g, b)), lo = min(r, min(g, b)), d = hi - lo, sum = hi + lo;
    c->l = (sum * SCALE + 255) / 510;
    if (!d) {
        c->h = NOHUE;
        c->s = 0;
        return;
    }
    int of = c->l <= SCALE / 2 ? sum : 510 - sum;
    c->s = (d * SCALE + of / 2) / of;
#define PART(x) (((hi - (x)) * (SCALE / 6) + d / 2) / d)
    int h = r == hi ? PART(b) - PART(g) : g == hi ? SCALE / 3 + PART(r) - PART(b) : 2 * SCALE / 3 + PART(g) - PART(r);
#undef PART
    c->h = h < 0 ? h + SCALE : h >= SCALE ? h - SCALE : h;
}

static int part(int lo, int hi, int h)
{
    int v = lo;
    if (h < 0)
        h += SCALE;
    if (h > SCALE)
        h -= SCALE;
    if (h < SCALE / 6)
        v = lo + ((hi - lo) * h + SCALE / 12) / (SCALE / 6);
    else if (h < SCALE / 2)
        v = hi;
    else if (h < SCALE * 2 / 3)
        v = lo + ((hi - lo) * (SCALE * 2 / 3 - h) + SCALE / 12) / (SCALE / 6);
    return (v * 255 + SCALE / 2) / SCALE;
}

static COLORREF from_hsl(int h, int s, int l)
{
    if (!s) {
        int v = l * 255 / SCALE;
        return RGB(v, v, v);
    }
    int hi = l <= SCALE / 2 ? (l * (SCALE + s) + SCALE / 2) / SCALE : l + s - (l * s + SCALE / 2) / SCALE;
    int lo = 2 * l - hi;
    return RGB(part(lo, hi, h + SCALE / 3), part(lo, hi, h), part(lo, hi, h - SCALE / 3));
}

static COLORREF nearest(HWND d, COLORREF c)
{
    HDC dc = GetDC(d);
    c = GetNearestColor(dc, c) & 0xFFFFFF;
    ReleaseDC(d, dc);
    return c;
}

/* ------------------------------------------------------------ geometry */

/* a control's rectangle in the dialog; 0 without the control */
static int place(HWND d, int id, RECT *r)
{
    HWND w = GetDlgItem(d, id);
    if (!w)
        return 0;
    GetWindowRect(w, r);
    MapWindowPoints(NULL, d, (POINT *)r, 2);
    return 1;
}

/* from the start of one box to the next: that of the basic colours for
 * the custom ones too */
static void pitch(HWND d, int *w, int *h)
{
    RECT r;
    int rows = NBASIC / COLS;
    if (!place(d, COLOR_BOX1, &r)) {
        rows = NCUSTOM / COLS;
        if (!place(d, COLOR_CUSTOM1, &r))
            SetRectEmpty(&r);
    }
    *w = max((int)(r.right - r.left - GAP) / COLS, GAP + 1);
    *h = max((int)(r.bottom - r.top - GAP) / rows, GAP + 1);
}

static void box(HWND d, int i, RECT *r)
{
    int w, h;
    pitch(d, &w, &h);
    r->left = EDGE + i % COLS * w;
    r->top = EDGE + i / COLS * h;
    r->right = r->left + w - GAP;
    r->bottom = r->top + h - GAP;
}

/* the inside of the field or of the bar, in the dialog */
static int inside(HWND d, int id, RECT *r)
{
    HWND w = GetDlgItem(d, id);
    if (!w)
        return 0;
    GetClientRect(w, r);
    MapWindowPoints(w, d, (POINT *)r, 2);
    return r->right > r->left + 1 && r->bottom > r->top + 1;
}

/* n points hold the values 0 to top: the point of v, the value of a point */
static int point_of(int v, int n, int top) { return MulDiv(v, n - 1, top); }
static int value_of(int p, int n, int top) { return MulDiv(p, top, n - 1); }

/* ------------------------------------------------------------- showing */

static void again(HWND d, int id)
{
    HWND w = GetDlgItem(d, id);
    if (w)
        InvalidateRect(w, NULL, FALSE);
}

/* the arrow stands in the dialog, right of the bar */
static void arrow_rect(HWND d, struct cc *c, RECT *r, int *y)
{
    SetRectEmpty(r);
    if (!c->open || !inside(d, COLOR_LUMSCROLL, r))
        return;
    RECT o;
    place(d, COLOR_LUMSCROLL, &o);
    *y = r->bottom - 1 - point_of(c->l, r->bottom - r->top, SCALE);
    SetRect(r, o.right + 1, o.top - ARROW, o.right + 1 + ARROW, o.bottom + ARROW);
}

static void show_sample(HWND d, struct cc *c)
{
    RECT r;
    int y;
    again(d, COLOR_CURRENT);
    again(d, COLOR_RAINBOW);
    again(d, COLOR_LUMSCROLL);
    arrow_rect(d, c, &r, &y);
    if (!IsRectEmpty(&r))
        InvalidateRect(d, &r, TRUE);
}

static void number(HWND d, struct cc *c, int id, int v)
{
    c->busy++;
    SetDlgItemInt(d, id, (UINT)v, FALSE);
    c->busy--;
}

static void show_rgb(HWND d, struct cc *c)
{
    number(d, c, COLOR_RED, GetRValue(c->cur));
    number(d, c, COLOR_GREEN, GetGValue(c->cur));
    number(d, c, COLOR_BLUE, GetBValue(c->cur));
}

static void show_hsl(HWND d, struct cc *c)
{
    number(d, c, COLOR_HUE, c->h);
    number(d, c, COLOR_SAT, c->s);
    number(d, c, COLOR_LUM, c->l);
}

static void set_color(HWND d, struct cc *c, COLORREF v)
{
    c->cur = c->c.Flags & CC_SOLIDCOLOR ? nearest(d, v) : v & 0xFFFFFF;
    to_hsl(c);
    if (c->open) {
        show_rgb(d, c);
        show_hsl(d, c);
        show_sample(d, c);
    }
}

/* the hue, the saturation or the luminosity changed */
static void set_hsl(HWND d, struct cc *c)
{
    c->cur = from_hsl(c->h, c->s, c->l);
    show_rgb(d, c);
    show_sample(d, c);
}

/* choose box i: of the basic colours, or NBASIC + a custom one */
static void choose(HWND d, struct cc *c, int i)
{
    int own = i >= NBASIC;
    c->mark = i;
    c->at[own] = own ? i - NBASIC : i;
    if (own)
        c->next = i - NBASIC;
    set_color(d, c, own ? c->custom[i - NBASIC] : basic[i]);
    again(d, COLOR_BOX1);
    again(d, COLOR_CUSTOM1);
}

/* -------------------------------------------------------- the painting */

static void bar(HDC dc, int x, int y, int w, int h, COLORREF v)
{
    RECT r = { x, y, x + w, y + h };
    HBRUSH b = CreateSolidBrush(v);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

static void paint_boxes(HWND w, HWND d, struct cc *c, HDC dc, int own)
{
    for (int i = 0; i < (own ? NCUSTOM : NBASIC); i++) {
        RECT r, e;
        COLORREF v = own ? c->custom[i] : basic[i];
        box(d, i, &r);
        e = r;
        DrawEdge(dc, &e, EDGE_SUNKEN, BF_RECT);
        InflateRect(&e, -2, -2);
        if (c->c.Flags & CC_SOLIDCOLOR)
            v = GetNearestColor(dc, v);
        bar(dc, e.left, e.top, e.right - e.left, e.bottom - e.top, v);
        if (c->mark == (own ? NBASIC + i : i)) {
            e = r;
            InflateRect(&e, 1, 1);
            FrameRect(dc, &e, GetStockObject(BLACK_BRUSH));
        }
        if (c->at[own] == i && GetFocus() == w) {
            InflateRect(&r, EDGE, EDGE);
            DrawFocusRect(dc, &r);
        }
    }
}

/* The field is made once, of small blocks: a brush has the shades a
 * display of few colours shows by dots. */
static void paint_rainbow(struct cc *c, HDC dc, const RECT *r)
{
    enum { BW = 3, BH = 4 };
    int w = r->right, h = r->bottom;
    HDC m = CreateCompatibleDC(dc);
    if (!c->rainbow) {
        c->rainbow = CreateCompatibleBitmap(dc, w, h);
        HGDIOBJ o = SelectObject(m, c->rainbow);
        for (int y = 0; y < h; y += BH)
            for (int x = 0; x < w; x += BW)
                bar(m, x, y, BW, BH, from_hsl(value_of(x, w, MAXHUE), SCALE - value_of(y, h, SCALE), SCALE / 2));
        SelectObject(m, o);
    }
    HGDIOBJ o = SelectObject(m, c->rainbow);
    BitBlt(dc, 0, 0, w, h, m, 0, 0, SRCCOPY);
    SelectObject(m, o);
    DeleteDC(m);
    /* the cross, open in the middle */
    int x = point_of(c->h, w, MAXHUE), y = h - 1 - point_of(c->s, h, SCALE);
    bar(dc, x - 1, y - 10, 3, 5, 0);
    bar(dc, x - 1, y + 5, 3, 5, 0);
    bar(dc, x - 10, y - 1, 5, 3, 0);
    bar(dc, x + 5, y - 1, 5, 3, 0);
}

static void paint_bar(struct cc *c, HDC dc, const RECT *r)
{
    enum { BH = 4 };
    for (int y = 0; y < r->bottom; y += BH)
        bar(dc, 0, y, r->right, BH, from_hsl(c->h, c->s, SCALE - value_of(y, r->bottom, SCALE)));
}

/* the colour, and at the right the nearest one without dots */
static void paint_current(struct cc *c, HDC dc, const RECT *r)
{
    int half = c->c.Flags & CC_SOLIDCOLOR ? 0 : r->right / 2;
    bar(dc, 0, 0, half, r->bottom, c->cur);
    bar(dc, half, 0, r->right - half, r->bottom, GetNearestColor(dc, c->cur));
}

static void paint(HWND w, HWND d, struct cc *c, int id)
{
    PAINTSTRUCT ps;
    RECT r;
    HDC dc = BeginPaint(w, &ps);
    GetClientRect(w, &r);
    int own = id == COLOR_CUSTOM1;
    if (own || id == COLOR_BOX1) {
        FillRect(dc, &r, (HBRUSH)SendMessageA(d, WM_CTLCOLORSTATIC, (WPARAM)dc, (LPARAM)w));
        paint_boxes(w, d, c, dc, own);
    } else if (c->open && r.right > 1 && r.bottom > 1) {
        if (id == COLOR_RAINBOW)
            paint_rainbow(c, dc, &r);
        else if (id == COLOR_LUMSCROLL)
            paint_bar(c, dc, &r);
        else
            paint_current(c, dc, &r);
    }
    EndPaint(w, &ps);
}

static void paint_arrow(HWND d, struct cc *c)
{
    PAINTSTRUCT ps;
    RECT r;
    int y;
    HDC dc = BeginPaint(d, &ps);
    arrow_rect(d, c, &r, &y);
    if (!IsRectEmpty(&r))
        for (int i = 0; i < ARROW; i++)
            bar(dc, r.left + i, y - i, 1, 2 * i + 1, GetSysColor(COLOR_BTNTEXT));
    EndPaint(d, &ps);
}

/* ------------------------------------- the static controls of the dialog */

/* the arrows go from box to box, the space bar chooses one */
static int key(HWND w, HWND d, struct cc *c, int own, WPARAM vk)
{
    int i = c->at[own], n = own ? NCUSTOM : NBASIC;
    switch (vk) {
    case VK_LEFT:  if (i % COLS) i--; break;
    case VK_RIGHT: if (i % COLS < COLS - 1) i++; break;
    case VK_UP:    if (i >= COLS) i -= COLS; break;
    case VK_DOWN:  if (i + COLS < n) i += COLS; break;
    case VK_HOME:  i = 0; break;
    case VK_END:   i = n - 1; break;
    case VK_SPACE: choose(d, c, own ? NBASIC + i : i); return 1;
    default:       return 0;
    }
    c->at[own] = i;
    InvalidateRect(w, NULL, FALSE);
    return 1;
}

static LRESULT CALLBACK static_proc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
    HWND d = GetParent(w);
    struct cc *c = (struct cc *)GetWindowLongA(d, DWL_USER);
    int id = GetDlgCtrlID(w), boxes = id == COLOR_BOX1 || id == COLOR_CUSTOM1;
    if (!c)
        return DefWindowProcA(w, m, wp, lp);
    switch (m) {
    case WM_PAINT:
        paint(w, d, c, id);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_GETDLGCODE:
        if (boxes)
            return DLGC_WANTARROWS | DLGC_STATIC;
        break;
    case WM_KEYDOWN:
        if (boxes && key(w, d, c, id == COLOR_CUSTOM1, wp))
            return 0;
        break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
        InvalidateRect(w, NULL, FALSE);
        break;
    }
    return CallWindowProcA(c->was, w, m, wp, lp);
}

/* ----------------------------------------------------------- the mouse */

static int box_at(HWND d, int id, int n, POINT p)
{
    RECT r;
    if (!place(d, id, &r) || !PtInRect(&r, p))
        return -1;
    p.x -= r.left;
    p.y -= r.top;
    for (int i = 0; i < n; i++) {
        box(d, i, &r);
        if (PtInRect(&r, p))
            return i;
    }
    return -1;
}

/* a point of the field or of the bar; the arrow belongs to the bar */
static int pick(HWND d, struct cc *c, int id, POINT p)
{
    RECT r;
    if (!inside(d, id, &r))
        return 0;
    int w = r.right - r.left, h = r.bottom - r.top;
    if (id == COLOR_LUMSCROLL)
        r.right += 2 + ARROW + 2;
    if (!PtInRect(&r, p))
        return 0;
    if (id == COLOR_RAINBOW) {
        c->h = value_of(p.x - r.left, w, MAXHUE);
        c->s = SCALE - value_of(p.y - r.top, h, SCALE);
    } else {
        c->l = SCALE - value_of(p.y - r.top, h, SCALE);
    }
    show_hsl(d, c);
    set_hsl(d, c);
    return 1;
}

static void press(HWND d, struct cc *c, POINT p)
{
    static const int fields[2] = { COLOR_RAINBOW, COLOR_LUMSCROLL };
    int i;
    if ((i = box_at(d, COLOR_BOX1, NBASIC, p)) >= 0) {
        SetFocus(GetDlgItem(d, COLOR_BOX1));
        choose(d, c, i);
    } else if ((i = box_at(d, COLOR_CUSTOM1, NCUSTOM, p)) >= 0) {
        SetFocus(GetDlgItem(d, COLOR_CUSTOM1));
        choose(d, c, NBASIC + i);
    }
    for (int k = 0; c->open && k < 2; k++) {
        RECT r;
        if (!pick(d, c, fields[k], p))
            continue;
        c->drag = fields[k];
        SetCapture(d);
        inside(d, fields[k], &r);
        MapWindowPoints(d, NULL, (POINT *)&r, 2);
        ClipCursor(&r);
    }
}

static void let_go(struct cc *c)
{
    if (!c->drag)
        return;
    c->drag = 0;
    ClipCursor(NULL);
    ReleaseCapture();
}

/* ---------------------------------------------------------- the dialog */

static void enable_right(HWND d, BOOL on)
{
    static const short ids[] = {
        COLOR_HUE, COLOR_SAT, COLOR_LUM, COLOR_RED, COLOR_GREEN, COLOR_BLUE, COLOR_ADD, COLOR_SOLID,
        COLOR_HUEACCEL, COLOR_SATACCEL, COLOR_LUMACCEL, COLOR_REDACCEL, COLOR_GREENACCEL, COLOR_BLUEACCEL,
    };
    for (unsigned i = 0; i < sizeof ids / sizeof ids[0]; i++) {
        HWND w = GetDlgItem(d, ids[i]);
        if (w)
            EnableWindow(w, on);
    }
}

static void disable_mix(HWND d)
{
    HWND w = GetDlgItem(d, COLOR_MIX);
    if (w)
        EnableWindow(w, FALSE);
}

static void set_width(HWND d, int w)
{
    RECT r;
    GetWindowRect(d, &r);
    int x = max(0, min((int)r.left, GetSystemMetrics(SM_CXSCREEN) - w));
    SetWindowPos(d, NULL, x, r.top, w, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE | (x == r.left ? SWP_NOMOVE : 0));
}

static void open_right(HWND d, struct cc *c)
{
    c->open = 1;
    disable_mix(d);
    enable_right(d, TRUE);
    show_rgb(d, c);
    show_hsl(d, c);
    show_sample(d, c);
}

/* the dialog ends between the basic colours and the field */
static void close_right(HWND d)
{
    RECT b, f, r;
    enable_right(d, FALSE);
    if (!place(d, COLOR_BOX1, &b) || !place(d, COLOR_RAINBOW, &f) || f.left <= b.left)
        return;                         /* our choice: such a template stays whole */
    POINT p = { (b.right + f.left) / 2, 0 };
    ClientToScreen(d, &p);
    GetWindowRect(d, &r);
    set_width(d, p.x - r.left);
}

static INT_PTR init(HWND d, struct cc *c, WPARAM wp)
{
    static const short own[] = { COLOR_BOX1, COLOR_CUSTOM1, COLOR_RAINBOW, COLOR_LUMSCROLL, COLOR_CURRENT };
    RECT r;
    SetWindowLongA(d, DWL_USER, (LONG)c);
    for (unsigned i = 0; i < sizeof own / sizeof own[0]; i++) {
        HWND w = GetDlgItem(d, own[i]);
        if (w)
            c->was = (WNDPROC)SetWindowLongA(w, GWL_WNDPROC, (LONG)static_proc);
    }
    GetWindowRect(d, &r);
    c->full = r.right - r.left;
    if (!(c->c.Flags & CC_SHOWHELP))
        cd_drop(d, pshHelp);
    if (c->c.Flags & CC_SOLIDCOLOR)
        ShowWindow(GetDlgItem(d, COLOR_SOLID_RIGHT), SW_HIDE);
    for (int i = 0; i < NBASIC + NCUSTOM; i++)
        if (c->cur == (i < NBASIC ? basic[i] : c->custom[i - NBASIC])) {
            c->mark = i;
            c->at[i >= NBASIC] = i < NBASIC ? i : i - NBASIC;
            break;
        }
    set_color(d, c, c->cur);
    if (c->c.Flags & CC_FULLOPEN)
        open_right(d, c);
    else
        close_right(d);
    if (c->c.Flags & CC_PREVENTFULLOPEN)
        disable_mix(d);
    /* last, so that a hook finds the dialog filled */
    return c->c.Flags & CC_ENABLEHOOK ? (INT_PTR)c->c.lpfnHook(d, WM_INITDIALOG, wp, (LPARAM)&c->c) : TRUE;
}

static void typed(HWND d, struct cc *c, int id, int code)
{
    int rgb = id == COLOR_RED || id == COLOR_GREEN || id == COLOR_BLUE;
    int top = rgb ? 255 : id == COLOR_HUE ? MAXHUE : SCALE, r = GetRValue(c->cur), g = GetGValue(c->cur), b = GetBValue(c->cur);
    int *v = id == COLOR_RED ? &r : id == COLOR_GREEN ? &g : id == COLOR_BLUE ? &b : id == COLOR_HUE ? &c->h : id == COLOR_SAT ? &c->s : &c->l;
    BOOL ok;
    if (c->busy || !c->open)
        return;
    int n = (int)GetDlgItemInt(d, id, &ok, FALSE);
    if (code == EN_KILLFOCUS && !ok) {
        number(d, c, id, *v);           /* a field left empty */
        return;
    }
    if (code != EN_CHANGE || !ok)
        return;
    if (n > top || n < 0)
        number(d, c, id, n = top);
    *v = n;
    if (rgb) {
        c->cur = RGB(r, g, b);
        to_hsl(c);
        show_hsl(d, c);
        show_sample(d, c);
    } else {
        set_hsl(d, c);
    }
}

/* the program's array gets the custom colours with either button */
static void store_custom(struct cc *c)
{
    for (int i = 0; i < NCUSTOM; i++)
        c->c.lpCustColors[i] = c->custom[i];
}

static BOOL command(HWND d, struct cc *c, int id, int code)
{
    switch (id) {
    case COLOR_RED: case COLOR_GREEN: case COLOR_BLUE:
    case COLOR_HUE: case COLOR_SAT: case COLOR_LUM:
        typed(d, c, id, code);
        return TRUE;
    case COLOR_MIX:
        if (!c->open) {
            set_width(d, c->full);
            open_right(d, c);
            SetFocus(GetDlgItem(d, COLOR_HUE));
        }
        return TRUE;
    case COLOR_ADD:
        c->custom[c->next] = c->cur;
        /* down the columns */
        c->next = c->next < COLS ? c->next + COLS : (c->next - COLS + 1) % COLS;
        again(d, COLOR_CUSTOM1);
        return TRUE;
    case COLOR_SOLID:
        if (c->open)
            set_color(d, c, nearest(d, c->cur));
        return TRUE;
    case pshHelp:
        if (c->c.hwndOwner)
            SendMessageA(c->c.hwndOwner, cd_help, (WPARAM)d, (LPARAM)&c->c);
        return TRUE;
    case IDOK:
        c->c.rgbResult = c->c.Flags & CC_SOLIDCOLOR ? nearest(d, c->cur) : c->cur;
        store_custom(c);
        if (!(c->c.Flags & CC_ENABLEHOOK) || !c->c.lpfnHook(d, cd_colorok, 0, (LPARAM)&c->c))
            EndDialog(d, 1);
        return TRUE;
    case IDCANCEL:
        store_custom(c);
        EndDialog(d, 0);
        return TRUE;
    }
    return FALSE;
}

static INT_PTR CALLBACK cc_proc(HWND d, UINT m, WPARAM wp, LPARAM lp)
{
    struct cc *c = (struct cc *)GetWindowLongA(d, DWL_USER);
    if (m == WM_INITDIALOG)
        return init(d, (struct cc *)lp, wp);
    if (!c)
        return FALSE;
    if (c->c.Flags & CC_ENABLEHOOK) {
        INT_PTR r = (INT_PTR)c->c.lpfnHook(d, m, wp, lp);
        if (r)
            return r;
    }
    POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) };
    if (m == cd_setrgb) {
        if (c->open)                    /* as on Windows 98 SE */
            set_color(d, c, (COLORREF)lp);
        return TRUE;
    }
    switch (m) {
    case WM_COMMAND:
        return command(d, c, LOWORD(wp), HIWORD(wp));
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        press(d, c, p);
        return TRUE;
    case WM_MOUSEMOVE:
        if (c->drag)
            pick(d, c, c->drag, p);
        return c->drag != 0;
    case WM_LBUTTONUP:
        let_go(c);
        return TRUE;
    case WM_CAPTURECHANGED:
        if (c->drag && (HWND)lp != d)
            let_go(c);
        break;
    case WM_PAINT:
        paint_arrow(d, c);
        return TRUE;
    case WM_DESTROY:
        let_go(c);
        if (c->rainbow)
            DeleteObject(c->rainbow);
        c->rainbow = NULL;
        break;
    }
    return FALSE;
}

EXPORT BOOL WINAPI ChooseColorA(LPCHOOSECOLORA cc)
{
    cd_error(0);
    if (!cc) {
        cd_error(CDERR_INITIALIZATION);
        return FALSE;
    }
    if (cc->lStructSize != sizeof *cc || !cc->lpCustColors) {
        cd_error(CDERR_STRUCTSIZE);
        return FALSE;
    }
    const void *t;
    int how = cc->Flags & CC_ENABLETEMPLATEHANDLE ? CD_BYHANDLE : cc->Flags & CC_ENABLETEMPLATE ? CD_BYNAME : CD_NOTEMPLATE;
    DWORD e = cd_template(how, (HINSTANCE)cc->hInstance, cc->lpTemplateName, &t);
    if (e == CDERR_LOADRESFAILURE && how == CD_BYHANDLE)
        e = CDERR_INITIALIZATION;
    if (!e && (cc->Flags & CC_ENABLEHOOK) && !cc->lpfnHook)
        e = CDERR_NOHOOK;
    if (e) {
        cd_error(e);
        return FALSE;
    }
    cd_register();
    struct cc c;
    memset(&c, 0, sizeof c);
    c.c = *cc;
    c.cur = cc->Flags & CC_RGBINIT ? cc->rgbResult & 0xFFFFFF : RGB(0, 0, 0);
    memcpy(c.custom, cc->lpCustColors, sizeof c.custom);
    INT_PTR r = cd_dialog(how, (HINSTANCE)cc->hInstance, t, IDD_COLOR, cc->hwndOwner, cc_proc, (LPARAM)&c);
    if (r == -1) {
        cd_error(CDERR_DIALOGFAILURE);
        return FALSE;
    }
    cc->rgbResult = c.c.rgbResult;
    return (BOOL)r;
}
