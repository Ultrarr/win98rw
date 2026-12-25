/* USER32.DLL for win98rw: DrawFrameControl, and the signs of title
 * buttons, scroll bars and menus, which are the same ones. What is drawn
 * was measured on Windows 98 SE: docs/cleanroom/frame-controls.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "signs.h"

/* a measure for a box of n pixels: in proportion for larger ones */
FRAME_CODE static int size_of(int what, int n)
{
    if (n < 0)
        n = 0;
    return n < SIZES ? measures[what][n] : (measures[what][SIZES - 1] * n + (SIZES - 1) / 2) / (SIZES - 1);
}

FRAME_CODE static void bar(HDC dc, int x, int y, int cx, int cy, HBRUSH b)
{
    RECT r;
    if (cx <= 0 || cy <= 0)
        return;
    rc_set(&r, x, y, x + cx, y + cy);
    FillRect(dc, &r, b);
}

/* a window's outline with its title */
FRAME_CODE static void window_sign(HDC dc, int x, int y, int cx, int cy, int title, int side, HBRUSH b)
{
    bar(dc, x, y, cx, title, b);
    bar(dc, x, y + title, side, cy - title, b);
    bar(dc, x + cx - side, y + title, side, cy - title, b);
    bar(dc, x + side, y + cy - side, cx - 2 * side, side, b);
}

static void close_sign(HDC dc, int x, int y, int n, HBRUSH b)
{
    int cx = size_of(CLOSE_W, n), cy = size_of(CLOSE_H, n), t = size_of(CLOSE_T, n), o = (t - 1) / 2;
    for (int i = 0; i < cy; i++) {
        int k = imin(i, cy - 1 - i), from = imax(k - o, 0), to = imin(k - o + t, cx);
        if (to >= cx - to)              /* the strokes meet */
            bar(dc, x + from, y + i, cx - 2 * from, 1, b);
        else {
            bar(dc, x + from, y + i, to - from, 1, b);
            bar(dc, x + cx - to, y + i, to - from, 1, b);
        }
    }
}

/* "?" up to 13 pixels: a letter for each row, with its bars in rows_of;
 * above that strokes of a third of the width */
static void help_sign(HDC dc, int x, int y, int n, HBRUSH b)
{
    static const char small[][12] = { "abde ee", "abcee ee", "abbdee ee", "abbdee ee", "abbfgee ee", "abbcdeee ee" };
    static const u8 rows_of[][2] = { { 1, 4 }, { 0, 2 }, { 4, 2 }, { 3, 2 }, { 2, 2 }, { 3, 3 }, { 2, 3 } };
    if (n < 7) {
        int cx = n < 3 ? 2 : 3, sides = n > 3;
        bar(dc, x, y, cx, 1, b);
        if (sides) {
            bar(dc, x, y + 1, 1, 1, b);
            bar(dc, x + 2, y + 1, 1, 1, b);
        }
        bar(dc, x + 1, y + 1 + sides, 1, n < 3 ? 1 : n < 6 ? n - 1 - sides : 2, b);
        if (n == 6)
            bar(dc, x + 1, y + 5, 1, 1, b);
        return;
    }
    if (n == 7) {
        bar(dc, x + 1, y, 2, 1, b);
        bar(dc, x, y + 1, 1, 1, b);
        bar(dc, x + 3, y + 1, 1, 1, b);
        bar(dc, x + 2, y + 2, 1, 2, b);
        bar(dc, x + 2, y + 5, 1, 1, b);
        return;
    }
    if (n < 14) {
        for (const char *s = small[n - 8]; *s; s++, y++) {
            if (*s == ' ')
                continue;
            const u8 *k = rows_of[*s - 'a'];
            bar(dc, x + k[0], y, k[1], 1, b);
            if (*s == 'b')
                bar(dc, x + 4, y, 2, 1, b);
        }
        return;
    }
    int t = n < 19 ? 3 : n < 24 ? 4 : imax(n / 5, 5), cx = 3 * t, cy = n - (n < 20 ? 2 : n < 33 ? 4 : 6), gap = n < 15 ? 1 : imax(t / 2, 2);
    int bend = 2 + n / 7, stem = bend + t - 1;
    bar(dc, x + t - 1, y, cx - 2 * (t - 1), 1, b);
    bar(dc, x + t / 2, y + 1, cx - 2 * (t / 2), 1, b);
    bar(dc, x, y + 2, t, bend - 2, b);
    bar(dc, x + 2 * t, y + 2, t, bend - 2, b);
    for (int i = bend; i < stem; i++)
        bar(dc, x + 2 * t - (i - bend + 1) * t / (t + 1), y + i, t, 1, b);
    bar(dc, x + t, y + stem, t, cy - t - gap - stem, b);
    bar(dc, x + t, y + cy - t, t, t, b);
}

/* the sign that a state of DFC_CAPTION and DFC_POPUPMENU asks for */
static int title_kind(UINT state)
{
    return state & 3 ? (int)(state & 3) : (int)(state & DFCS_CAPTIONHELP);
}

/* the sign of a title button of n pixels without its border, at x, y */
FRAME_CODE static void title_part(HDC dc, int x, int y, int n, int kind, HBRUSH b)
{
    int side = size_of(SIDE, n), cx, cy;
    switch (kind) {
    case DFCS_CAPTIONCLOSE:
        close_sign(dc, x + size_of(CLOSE_X, n), y + size_of(CLOSE_Y, n), n, b);
        break;
    case DFCS_CAPTIONMIN:
        bar(dc, x + size_of(MIN_X, n), y + size_of(MIN_Y, n), size_of(MIN_W, n), size_of(MIN_H, n), b);
        break;
    case DFCS_CAPTIONMAX:
        window_sign(dc, x + size_of(MAX_X, n), y + size_of(MAX_Y, n), size_of(MAX_W, n), size_of(MAX_H, n), size_of(MAX_T, n), side, b);
        break;
    case DFCS_CAPTIONRESTORE: {
        /* two windows of the same size, the one behind farther right and up */
        int dx = size_of(RES_BX, n), dy = size_of(RES_FY, n), title = size_of(RES_T, n);
        x += size_of(RES_X, n);
        y += size_of(RES_Y, n);
        cx = size_of(RES_W, n) - dx;
        cy = size_of(RES_H, n) - dy;
        bar(dc, x + dx, y, cx, title, b);
        bar(dc, x + dx, y + title, side, dy - title, b);
        bar(dc, x + dx + cx - side, y + title, side, cy - title, b);
        bar(dc, x + cx, y + cy - side, dx - side, side, b);
        window_sign(dc, x, y + dy, cx, cy, title, side, b);
        break;
    }
    default:
        help_sign(dc, x + (n < 8 ? n > 2 : n < 14 ? (n - 6) / 2 : (3 * n + 8) / 14), y + (n < 11 ? 0 : n < 20 ? 1 : n < 33 ? 2 : 3), n, b);
    }
}

/* dir: 0 up, 1 down, 2 left, 3 right, in a box of n pixels at x, y */
static void arrow_part(HDC dc, int x, int y, int n, int dir, HBRUSH b)
{
    int rows = size_of(ARROW, n), side = size_of(ARROW_S, n);
    int along = size_of(dir == 0 ? UP_Y : dir == 1 ? DOWN_Y : dir == 2 ? LEFT_X : RIGHT_X, n);
    for (int i = 0; i < rows; i++) {
        int k = dir & 1 ? rows - 1 - i : i, a = side + rows - 1 - k;
        if (dir < 2)
            bar(dc, x + a, y + along + i, 2 * k + 1, 1, b);
        else
            bar(dc, x + along + i, y + a, 1, 2 * k + 1, b);
    }
}

/* the square in the middle of *r: its size, its corner in *x and *y */
FRAME_CODE static int square(const RECT *r, int *x, int *y)
{
    int cx = rc_w(r), cy = rc_h(r), n = imin(cx, cy);
    *x = r->left + (cx - n) / 2;
    *y = r->top + (cy - n) / 2;
    return n;
}

/* the sign of a title button *r (kind: DFCS_CAPTION*), its border included */
FRAME_CODE void title_sign(HDC dc, const RECT *r, int kind, HBRUSH ink)
{
    int x, y, n = square(r, &x, &y);
    title_part(dc, x + 2, y + 2, n - 4, kind, ink);
}

/* the arrow on a button *r; one that is disabled is grey with a light edge */
void sb_arrow(HDC dc, const RECT *r, int dir, int enabled, int pressed)
{
    int x, y, n = square(r, &x, &y) - 4;
    x += 2 + pressed;
    y += 2 + pressed;
    if (!enabled)
        arrow_part(dc, x + 1, y + 1, n, dir, sysbrush(COLOR_BTNHIGHLIGHT));
    arrow_part(dc, x, y, n, dir, sysbrush(enabled ? COLOR_BTNTEXT : COLOR_BTNSHADOW));
}

static void check_mark(HDC dc, int x, int y, int n, HBRUSH b)
{
    int cx = size_of(CHECK_W, n), low = size_of(CHECK_A, n), t = size_of(CHECK_T, n);
    x += size_of(CHECK_X, n);
    y += size_of(CHECK_Y, n) + cx - 1 - low;
    for (int i = 0; i < cx; i++)
        bar(dc, x + i, y - (i < low ? low - i : i - low), 1, t, b);
}

/* how far from the left edge the row j of a disc of d pixels begins */
static int disc_row(int d, int j)
{
    int i = 0, v = 2 * j + 1 - d;
    while (2 * i + 1 < d && (2 * i + 1 - d) * (2 * i + 1 - d) + v * v >= d * d)
        i++;
    return i;
}
static void disc(HDC dc, int x, int y, int d, HBRUSH b)
{
    for (int j = 0, i; 2 * j < d; j++) {        /* each on the ones before it */
        i = disc_row(d, j);
        if (!j || i < disc_row(d, j - 1))
            bar(dc, x + i, y + j, d - 2 * i, d - 2 * j, b);
    }
}

/* the size of a radio button in a box of n pixels, and its place there */
static int radio_size(int n, int *x, int *y)
{
    int d = imin(size_of(DISC, n) & ~1, n);
    *x += (n - d + 1) / 2;
    *y += (n - d) / 2;
    return d;
}

/* A radio button of d pixels with rings of t: in the colours c[0] (upper
 * left) and c[1], c[2] and c[3], and c[4] inside. Rows that are the same
 * are drawn as one. */
static void radio(HDC dc, int x, int y, int d, int t, const u8 *c)
{
    int in[3], was[3] = { -1, -1, -1 }, from = 0, cuts = 0;
    int at[8], to[8];
    u8 col[8];
    for (int j = 0; j <= d; j++) {
        int same = j < d;
        for (int k = 0; k < 3; k++) {
            int dk = d - 2 * t * k, jk = j - t * k;
            in[k] = jk < 0 || jk >= dk ? d : t * k + disc_row(dk, jk);
        }
        /* the rows between are alike only where no ring changes its colour */
        for (int k = 0; k < 3; k++)
            same &= in[k] == was[k];
        same &= in[2] < d && in[1] - in[0] <= t && in[2] - in[1] <= t && j > in[2] && j < d - 1 - in[2];
        if (same)
            continue;
        for (int i = 0; i < cuts; i++)
            bar(dc, x + at[i], y + from, to[i] - at[i], j - from, sysbrush(col[i]));
        cuts = 0;
        from = j;
        for (int i = in[0]; j < d && i < d - in[0]; i++) {
            int e = imin(i, d - 1 - i), light = i + j > d - 1;
            u8 v = e >= in[2] ? c[4] : e >= in[1] ? c[2 + (light || (i + j == d - 1 && i < j))] : c[light];
            if (cuts && col[cuts - 1] == v)
                to[cuts - 1] = i + 1;
            else {
                at[cuts] = i;
                to[cuts] = i + 1;
                col[cuts++] = v;
            }
        }
        for (int k = 0; k < 3; k++)
            was[k] = in[k];
    }
}

/* the ground of a button that is on: the face with every other pixel light */
static void checked_ground(HDC dc, const RECT *r)
{
    if (syscolor(COLOR_BTNHIGHLIGHT) == RGB(255, 255, 255))
        fill_dither(dc, r);
    else
        FillRect(dc, r, sysbrush(COLOR_BTNHIGHLIGHT));
}

/* the size grip: three light and dark lines in the lower right corner, in
 * one picture, since a line drawn alone would be a call for each pixel */
static void size_grip(HDC dc, const RECT *r, UINT state)
{
    enum { MOST = 64 };
    int plain = (state & (DFCS_FLAT | DFCS_MONO)) != 0;
    int ground = plain ? COLOR_WINDOW : COLOR_BTNFACE, cx = rc_w(r), cy = rc_h(r), n = imin(imin(cx, cy), MOST);
    int edge = size_of(GRIP_E, n), dark = size_of(GRIP_D, n), light = size_of(GRIP_U, n), step = size_of(GRIP_P, n);
    struct { BITMAPINFOHEADER h; COLORREF c[3]; } bi;
    u8 bits[MOST * MOST / 2];
    if (cx > n)
        bar(dc, r->left, r->top, cx - n, cy, sysbrush(ground));
    if (cy > n)
        bar(dc, r->right - n, r->top, n, cy - n, sysbrush(ground));
    memset(&bi, 0, sizeof bi);
    memset(bits, 0, sizeof bits);
    bi.h.biSize = sizeof bi.h;
    bi.h.biWidth = n;
    bi.h.biHeight = n;                  /* the last row first */
    bi.h.biPlanes = 1;
    bi.h.biBitCount = 4;
    bi.h.biClrUsed = 3;
    for (int i = 0; i < 3; i++) {
        COLORREF c = syscolor(i == 0 ? ground : plain ? COLOR_WINDOWFRAME : i == 1 ? COLOR_BTNSHADOW : COLOR_BTNHIGHLIGHT);
        bi.c[i] = RGB(GetBValue(c), GetGValue(c), GetRValue(c));
    }
    int stride = (n * 4 + 31) / 32 * 4;
    for (int y = 0; y < n; y++)
        for (int k = 0; k < 3; k++)
            for (int i = 0; i < dark + light; i++) {
                int x = n - 1 - (edge + k * step + i - y);      /* the lines run from lower left to upper right */
                if (x >= 0 && x < n)
                    bits[y * stride + x / 2] |= (u8)((i < dark ? 1 : 2) << (x & 1 ? 0 : 4));
            }
    SetDIBitsToDevice(dc, r->right - n, r->bottom - n, (DWORD)n, (DWORD)n, 0, 0, 0, (UINT)n, bits, (BITMAPINFO *)&bi, DIB_RGB_COLORS);
}

/* check boxes, radio buttons and the two pictures of one for masks */
static void check_or_radio(HDC dc, const RECT *r, UINT state)
{
    int kind = (int)(state & 3), on = (state & DFCS_CHECKED) != 0, off = (state & DFCS_INACTIVE) != 0;
    int x, y, n = square(r, &x, &y), t = n < 24 ? 1 : n < 40 ? 2 : (n + 8) / 16;
    int line = state & DFCS_MONO ? COLOR_WINDOWFRAME : state & DFCS_FLAT ? COLOR_BTNSHADOW : -1;
    int check = !(state & 7), third = check && (state & 8) && on;
    int inside = state & (DFCS_INACTIVE | DFCS_PUSHED) ? COLOR_BTNFACE : COLOR_WINDOW;
    HBRUSH ink = sysbrush(off || third ? COLOR_BTNSHADOW : state & DFCS_HOT ? COLOR_HOTLIGHT : COLOR_WINDOWTEXT);
    u8 c[5] = { COLOR_BTNSHADOW, COLOR_BTNHIGHLIGHT, COLOR_3DDKSHADOW, COLOR_3DLIGHT, (u8)inside };
    if (line >= 0) {
        c[0] = c[1] = (u8)line;
        c[2] = c[3] = COLOR_WINDOW;
    }
    if (check) {
        RECT in;
        bar(dc, x, y, n, n, sysbrush(c[1]));
        bar(dc, x, y, n - t, n - t, sysbrush(c[0]));
        bar(dc, x + t, y + t, n - 2 * t, n - 2 * t, sysbrush(c[3]));
        bar(dc, x + t, y + t, n - 3 * t, n - 3 * t, sysbrush(c[2]));
        rc_set(&in, x + 2 * t, y + 2 * t, x + n - 2 * t, y + n - 2 * t);
        if (in.right > in.left) {
            if (third && inside == COLOR_WINDOW)
                checked_ground(dc, &in);
            else
                FillRect(dc, &in, sysbrush(inside));
        }
        if (on)
            check_mark(dc, x, y, n, ink);
        return;
    }
    int d;
    if (kind)
        FillRect(dc, r, GetStockObject(kind & 2 ? WHITE_BRUSH : BLACK_BRUSH));
    int bx = x, by = y;
    d = radio_size(n, &bx, &by);
    if (kind & 2)
        disc(dc, bx, by, d, GetStockObject(BLACK_BRUSH));
    else
        radio(dc, bx, by, d, t, c);
    if (on) {
        int dot = n < 9 ? 2 : imax((2 * n + 1) / 10 * 2, 4);
        disc(dc, x + (n - dot + 1) / 2, y + (n - dot) / 2, dot, ink);
    }
}

/* The sign of a button in the colour of its state: one that is not active
 * is grey with a light edge. dir: an arrow's, or -1 for a title button. */
static void state_sign(HDC dc, int x, int y, int n, int dir, UINT state)
{
    int off = (state & DFCS_INACTIVE) != 0;
    for (int lit = off; lit >= 0; lit--) {
        HBRUSH b = sysbrush(lit ? COLOR_BTNHIGHLIGHT : off ? COLOR_BTNSHADOW : state & DFCS_HOT ? COLOR_HOTLIGHT : COLOR_BTNTEXT);
        if (dir >= 0)
            arrow_part(dc, x + lit, y + lit, n, dir, b);
        else
            title_part(dc, x + lit, y + lit, n, title_kind(state), b);
    }
}

/* the signs of menus, black on white, and two arrows on the menu's ground */
static void menu_sign(HDC dc, const RECT *r, UINT type, UINT state)
{
    int x, y, n = square(r, &x, &y);
    if (state & 0x18) {
        if (!(state & DFCS_TRANSPARENT))
            FillRect(dc, r, sysbrush(COLOR_MENU));
        state_sign(dc, x, y, n, !(state & 8), state);
        return;
    }
    HBRUSH ink = GetStockObject(BLACK_BRUSH);
    FillRect(dc, r, GetStockObject(WHITE_BRUSH));
    if (rc_w(r) >= 12)
        x--;
    if (type == DFC_POPUPMENU)
        title_part(dc, x, y, n, title_kind(state), ink);
    else if (state & 1)
        check_mark(dc, x, y, n, ink);
    else if (state & 2)
        disc(dc, x + size_of(BUL_X, n), y + size_of(BUL_Y, n), size_of(BUL, n) & ~1, ink);
    else {
        int cx = size_of(SUB, n);
        for (int i = 0; i < cx; i++)
            bar(dc, x + size_of(SUB_X, n) + i, y + size_of(SUB_Y, n) + i, 1, 2 * (cx - i) - 1, ink);
    }
}

EXPORT_TURN BOOL WINAPI DrawFrameControl(HDC dc, RECT *r, UINT type, UINT state)
{
    USER_TURN;
    if (!r || r->right <= r->left || r->bottom <= r->top)
        return FALSE;
    if (type == DFC_MENU || type == DFC_POPUPMENU) {
        menu_sign(dc, r, type, state);
        return TRUE;
    }
    if (type == DFC_BUTTON && !(state & DFCS_BUTTONPUSH)) {
        check_or_radio(dc, r, state);
        return TRUE;
    }
    if (type == DFC_SCROLL && (state & DFCS_SCROLLSIZEGRIP)) {
        size_grip(dc, r, state);
        return TRUE;
    }
    /* the rest are buttons with or without a sign, and a type that does
     * not exist is drawn as a push button too, but fails */
    int sign = type == DFC_CAPTION || type == DFC_SCROLL;
    RECT in = *r;
    draw_edge(dc, &in, state & (DFCS_PUSHED | DFCS_CHECKED) ? EDGE_SUNKEN : EDGE_RAISED,
              BF_RECT | BF_ADJUST | (state & DFCS_MONO ? BF_MONO : state & DFCS_FLAT ? BF_FLAT : type == DFC_SCROLL ? 0 : BF_SOFT));
    if (in.right > in.left && in.bottom > in.top) {
        if (state & DFCS_CHECKED)
            checked_ground(dc, &in);
        else
            FillRect(dc, &in, sysbrush(COLOR_BTNFACE));
    }
    if (sign) {
        /* it moves with a button that is down, but not when it is grey */
        int x, y, n = square(r, &x, &y) - 4, moved = 2 + ((state & (DFCS_PUSHED | DFCS_INACTIVE)) == DFCS_PUSHED);
        state_sign(dc, x + moved, y + moved, n, type == DFC_SCROLL ? (int)(state & 3) : -1, state);
    }
    if (state & DFCS_ADJUSTRECT)
        *r = in;
    return sign || type == DFC_BUTTON;
}
