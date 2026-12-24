/* USER32.DLL for win98rw: the caret.
 * One caret for the system, drawn by inverting a rectangle of its window.
 * It does not blink; painting the window hides it and shows it again.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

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
