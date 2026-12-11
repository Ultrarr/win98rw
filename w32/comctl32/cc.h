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
HFONT cc_font(void);                    /* the dialog font */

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

/* drawing helpers */
void cc_text(HDC dc, const char *s, RECT *r, UINT fmt, int disabled);
/* text: a resource string id or a pointer (LPSTR_TEXTCALLBACK aside) */
char *cc_strdup(const char *s);
#endif
