/* COMCTL32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef CC_H
#define CC_H
#define _COMCTL32_
#define NOIMAGE
#include "../lib/mini.h"
#include <commctrl.h>

extern HINSTANCE cc_inst;
#define GET_X_LPARAM_(lp) ((int)(short)LOWORD(lp))
#define GET_Y_LPARAM_(lp) ((int)(short)HIWORD(lp))

/* each control keeps its data pointer in window extra bytes 0 */
#define DATA(h) ((void *)GetWindowLongA((h), 0))
#define SET_DATA(h, p) SetWindowLongA((h), 0, (LONG)(p))

/* WM_NOTIFY to the parent */
LRESULT cc_notify(HWND h, UINT code, NMHDR *nm);
HWND cc_parent(HWND h);                 /* parent, or owner when top-level */
BOOL cc_notifyformat(HWND h);           /* WM_NOTIFYFORMAT query at create */
BOOL cc_created(HWND h, HWND p);        /* the same of p, then WM_QUERYUISTATE */
void cc_key_used(HWND h);               /* a key was used: the parent shall show the focus (WM_CHANGEUISTATE) */
HFONT cc_font(void);                    /* the dialog font */
HGDIOBJ cc_share(HGDIOBJ h);            /* h, kept for all processes: it does not go with this one */
static inline HFONT cc_use(HFONT f) { return f ? f : cc_font(); }      /* WM_SETFONT's, or that one */
static inline DWORD cc_style(HWND h) { return (DWORD)GetWindowLongA(h, GWL_STYLE); }

/* v becomes n; the value is what it was, as the *_SET* messages answer */
#define cc_swap(v, n) ({ __typeof__(v) old_ = (v); (v) = (n); old_; })

/* A WinEvent of the control (item 0) or of one of its items (from 1 on; a
 * tree view's are their handles). While no program listens, USER32 only
 * looks at a number. A hook in this process runs inside: look up again
 * after it what it may have changed. Which events Windows 98 SE sends is in
 * docs/testing/win32.md, "WinEvents of the controls". */
static inline void cc_event(DWORD event, HWND h, LONG item) { NotifyWinEvent(event, h, OBJID_CLIENT, item); }

/* control window procedures (one file each) */
LRESULT WINAPI status_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI toolbar_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI trackbar_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI progress_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI updown_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI tab_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI tooltip_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI listview_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI treeview_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI header_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI hotkey_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI animate_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI monthcal_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI datetime_proc(HWND, UINT, WPARAM, LPARAM);
LRESULT WINAPI pager_proc(HWND, UINT, WPARAM, LPARAM);

/* dates (monthcal.c), shared with the date and time picker */
int cc_days_in_month(int m, int y);
int cc_day_of_week(int y, int m, int d);      /* 0 = Sunday */
int cc_cmp_date(const SYSTEMTIME *a, const SYSTEMTIME *b);
int cc_cmp_time(const SYSTEMTIME *a, const SYSTEMTIME *b);
BOOL cc_valid_date(const SYSTEMTIME *s);
BOOL cc_valid_time(const SYSTEMTIME *s);
BOOL cc_set_range(DWORD flags, SYSTEMTIME *in, SYSTEMTIME *lim, DWORD *limits, int dtp);
int cc_atoi(const char *s);

/* comctl32's own heap calls (dpa.c, exported by ordinal) */
LPVOID WINAPI Alloc(DWORD n);
LPVOID WINAPI ReAlloc(LPVOID p, DWORD n);
BOOL WINAPI Free(LPVOID p);

/* The two DCs a picture of an image list is copied from. Who draws many
 * keeps them (zeroed at first) and passes them to il_draw, which is
 * ImageList_DrawEx otherwise. The list may change or go in between. */
struct il_hold {
    LONG sheet;
    HDC img, mask;
};
BOOL il_draw(struct il_hold *from, HIMAGELIST h, int i, HDC dc, int x, int y, int w, int hh, COLORREF bk, COLORREF fg, UINT style);
void il_release(struct il_hold *from);

/* drawing helpers */
void cc_text(HDC dc, const char *s, RECT *r, UINT fmt, int disabled);
void cc_fill(HDC dc, const RECT *r, COLORREF c);
/* a control's own colour, or the system's where it was given none */
static inline COLORREF cc_color(COLORREF c, int sys) { return c == CLR_DEFAULT ? GetSysColor(sys) : c; }
/* WM_DRAWITEM to a window, for item i of h; a status bar has no type (0)
 * and says nothing of the action */
void cc_drawitem(HWND to, HWND h, UINT type, int i, UINT state, HDC dc, const RECT *r, ULONG_PTR data);

/* measuring in a control's font (NULL: the dialog font): a DC with it, which
 * cc_undc gives back, and what is asked for most */
HDC cc_dc(HWND h, HFONT f, HGDIOBJ *old);
void cc_undc(HWND h, HDC dc, HGDIOBJ old);
int cc_text_width(HWND h, HFONT f, const char *s);
int cc_font_height(HWND h, HFONT f, int *ave);  /* ave, if not NULL: the average width */

/* copies of a text: NULL for none and for LPSTR_TEXTCALLBACK */
char *cc_strdup(const char *s);
char *cc_ansi(const WCHAR *s);          /* never NULL but without memory */
/* An array of *cap elements, used of them in use, with room for need: p, or a
 * larger copy (zeroed past the used ones), p being freed. NULL: no memory,
 * and p is as it was. */
void *cc_grow(void *p, int *cap, int used, int need, unsigned size);

/* A tooltip for the control: ex and style are the window's; flags and text,
 * unless NULL, are of its one tool, all of h. */
HWND cc_make_tip(HWND h, DWORD ex, DWORD style, UINT flags, const char *text);
/* the tool that is all of h, for TTM_* messages */
void cc_tool(TOOLINFOA *ti, HWND h, UINT flags, const char *text);
/* A mouse button went down at (x, y): waits until it is up, 0, or the mouse
 * has moved far enough to drag, 1. The window may be gone after it. */
int cc_drags(HWND h, int right, int x, int y);
/* where WM_HSCROLL or WM_VSCROLL moves pos to; thumb: the place of the
 * dragged thumb, end: of SB_BOTTOM. SB_ENDSCROLL moves nothing. */
int cc_scroll(WPARAM wp, int pos, int line, int page, int thumb, int end);
#endif
