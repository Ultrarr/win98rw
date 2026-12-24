/* USER32.DLL for win98rw: tiling, cascading and minimized windows in line.
 * Tile and cascade the visible, not minimized children of parent (the
 * top-level windows when it is NULL) in rect (its client area by
 * default), as the MDI Window menu does.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

static int arrange_list(HWND parent, UINT how, UINT n, const HWND *kids, HWND *out, int max)
{
    int k = 0;
    struct wnd *p = parent ? W(parent) : desktop, *w = p && !kids ? p->child : NULL;
    for (UINT i = 0; p && k < max; i++) {
        if (kids) {
            if (i >= n)
                break;
            if (!(w = W(kids[i])) || w->parent != p)
                continue;
        } else if (i && !(w = w->next))
            break;
        if (!w)
            break;
        /* only those with a caption */
        if (ISVIS(w) && !w->iconic && (w->style & WS_CAPTION) == WS_CAPTION && !((how & MDITILE_SKIPDISABLED) && (w->style & WS_DISABLED)) &&
            (kids || (!w->owner && !(w->exstyle & WS_EX_TOPMOST))) && w->tid)
            out[k++] = w->h;
    }
    return k;
}

static void arrange_area(HWND parent, const RECT *r, RECT *a)
{
    if (r)
        *a = *r;
    else if (parent)
        GetClientRect(parent, a);
    else
        SystemParametersInfoA(SPI_GETWORKAREA, 0, a, 0);
}

/* from one title bar to the next */
int arrange_step(void) { return GetSystemMetrics(SM_CYSIZE) + GetSystemMetrics(SM_CYFRAME); }

#define ARRANGED (SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOCOPYBITS)

/* The k-th place for a minimized window in area: from the corner ARW_*
 * names, along the row or up the column, then the next one */
void icon_slot(const RECT *area, int k, POINT *p)
{
    int width, hgap, vgap, how;
    icon_metrics(&width, &hgap, &vgap, &how);
    int w = GetSystemMetrics(SM_CXMINIMIZED), h = GetSystemMetrics(SM_CYMINIMIZED);
    int cols = (area->right - area->left) / (w + hgap), rows = (area->bottom - area->top) / (h + vgap);
    int col, row;
    if (how & ARW_UP) {                 /* ARW_DOWN: the same bit */
        rows = imax(rows, 1);
        col = k / rows, row = k % rows;
    } else {
        cols = imax(cols, 1);
        col = k % cols, row = k / cols;
    }
    p->x = how & ARW_STARTRIGHT ? area->right - (col + 1) * (w + hgap) : area->left + hgap + col * (w + hgap);
    p->y = how & ARW_STARTTOP ? area->top + vgap + row * (h + vgap) : area->bottom - (row + 1) * (h + vgap);
}

/* The minimized children back in line, in the order they lie in: the rows
 * from the bottom up, each from the left; how many there are */
static UINT arrange_icons(struct wnd *p, HDWP *d)
{
    struct wnd *in[64];
    int n = 0;
    RECT a;
    if (p == desktop)
        SystemParametersInfoA(SPI_GETWORKAREA, 0, &a, 0);
    else
        GetClientRect(p->h, &a);
    for (struct wnd *w = p->child; w && n < 64; w = w->next)
        if (w->iconic && ISVIS(w) && !PARKED(w)) {
            int i = n++;
            for (; i > 0 && (w->wr.top > in[i - 1]->wr.top || (w->wr.top == in[i - 1]->wr.top && w->wr.left < in[i - 1]->wr.left)); i--)
                in[i] = in[i - 1];
            in[i] = w;
        }
    for (int i = 0; i < n; i++) {
        POINT at;
        icon_slot(&a, i, &at);
        *d = DeferWindowPos(*d, in[i]->h, NULL, at.x, at.y, GetSystemMetrics(SM_CXMINIMIZED), GetSystemMetrics(SM_CYMINIMIZED), ARRANGED);
    }
    return (UINT)n;
}

EXPORT UINT WINAPI ArrangeIconicWindows(HWND parent)
{
    struct wnd *p = W(parent);
    if (!p)
        return 0;
    HDWP d = BeginDeferWindowPos(8);
    UINT n = arrange_icons(p, &d);
    EndDeferWindowPos(d);
    return n;
}

/* Cascade or tile, as Windows 98 SE does (docs/testing/win32.md, "MDI
 * windows"). Without a rectangle the minimized ones are put in line first
 * and their row stays free. A maximized one is restored; one without a
 * sizing border keeps its size. */
WORD arrange_windows(HWND parent, UINT how, const RECT *r, UINT n, const HWND *kids, int tile)
{
    HWND list[64];
    RECT a, at;
    int k = arrange_list(parent, how, n, kids, list, 64);
    if (!k)
        return 0;
    for (int i = 0; i < k; i++)
        if (IsZoomed(list[i]))
            ShowWindow(list[i], SW_RESTORE);
    arrange_area(parent, r, &a);
    HDWP d = BeginDeferWindowPos(k);
    if (!r && parent && arrange_icons(W(parent), &d))
        a.bottom -= GetSystemMetrics(SM_CYMINIMIZED);
    /* columns, filled from the top; the last ones have one more. The square
     * root of the number, cut, is the number of columns, or without
     * MDITILE_HORIZONTAL of the rows. */
    int root = 1, w = a.right - a.left, h = a.bottom - a.top;
    while ((root + 1) * (root + 1) <= k)
        root++;
    int cols = how & MDITILE_HORIZONTAL ? root : k / root;
    /* as many steps as three times their height fits into the area */
    int step = arrange_step(), steps = imax(h / (3 * step), 0);
    for (int i = 0, c = 0, row = 0; i < k; i++) {
        HWND x = list[tile ? i : k - 1 - i];    /* the cascade begins with the lowest */
        if (tile) {
            int rows = k / cols + (c >= cols - k % cols);
            rc_set(&at, c * (w / cols), row * (h / rows), w / cols, h / rows);
            if (++row == rows)
                row = 0, c++;
        } else
            rc_set(&at, i % (steps + 1) * step, i % (steps + 1) * step, w - steps * step, h - steps * step);
        d = DeferWindowPos(d, x, NULL, a.left + at.left, a.top + at.top, at.right, at.bottom,
                           ARRANGED | (GetWindowLongA(x, GWL_STYLE) & WS_THICKFRAME ? 0 : SWP_NOSIZE));
    }
    EndDeferWindowPos(d);
    return (WORD)k;
}

EXPORT WORD WINAPI CascadeWindows(HWND parent, UINT how, const RECT *r, UINT n, const HWND *kids)
{
    return arrange_windows(parent, how, r, n, kids, 0);
}

EXPORT WORD WINAPI TileWindows(HWND parent, UINT how, const RECT *r, UINT n, const HWND *kids)
{
    return arrange_windows(parent, how, r, n, kids, 1);
}

EXPORT WORD WINAPI CascadeChildWindows(HWND parent, UINT how) { return CascadeWindows(parent, how, NULL, 0, NULL); }
EXPORT WORD WINAPI TileChildWindows(HWND parent, UINT how) { return TileWindows(parent, how, NULL, 0, NULL); }
