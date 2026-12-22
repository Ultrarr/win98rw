/* Messages between 16-bit window and dialog procedures and our 32-bit
 * USER32, and dialog boxes from 16-bit templates. A message keeps its
 * meaning and changes its packing: WM_COMMAND, WM_CTLCOLOR, the scroll
 * and menu messages pack their fields differently in 16 bits, handles of
 * DCs, fonts and brushes go through the 16-bit handle table, pointers
 * become 16:16 pointers to the same memory, and the control messages of
 * the standard controls (EM_, BM_, LB_, CB_, STM_) have other numbers in
 * Win16. Specification: docs/cleanroom/win16-thunks.md, section 7.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"
#include <prsht.h>

/* ------------------------------------------------- 16:16 temporaries */

/* a 16:16 pointer to n bytes of flat memory, for one call */
static segptr tmp_ptr(const void *p, u32 n)
{
    if (!p)
        return 0;
    u16 s = w16_sel_new((u32)p, (n ? n : 1) - 1, 0);
    return s ? SEGPTR(s, 0) : 0;
}

static void tmp_free(segptr p)
{
    if (SELOF(p))
        w16_sel_free(SELOF(p));
}

/* --------------------------------------------- the standard controls */

/* Win16's control messages count from WM_USER (Windows 3.1 SDK,
 * windows.h); Win32 moved them (EM_GETSEL B0h, BM_GETCHECK F0h,
 * STM_SETICON 170h, CB_GETEDITSEL 140h, LB_ADDSTRING 180h), in the same
 * order */
enum { C_NONE, C_EDIT, C_BUTTON, C_STATIC, C_LISTBOX, C_COMBO };

static int ctl_kind(HWND h)
{
    char n[16];
    if (!U(int, GetClassNameA, (HWND, LPSTR, int), h, n, sizeof n))
        return C_NONE;
    if (!stricmp_(n, "Edit")) return C_EDIT;
    if (!stricmp_(n, "Button")) return C_BUTTON;
    if (!stricmp_(n, "Static")) return C_STATIC;
    if (!stricmp_(n, "ListBox") || !stricmp_(n, "ComboLBox")) return C_LISTBOX;
    if (!stricmp_(n, "ComboBox")) return C_COMBO;
    return C_NONE;
}

static UINT ctl_msg32(int kind, u16 m)
{
    if (m < WM_USER || m >= WM_USER + 0x40)
        return m;
    u16 n = m - WM_USER;
    switch (kind) {
    case C_EDIT: return 0xB0 + n;
    case C_BUTTON: return 0xF0 + n;
    case C_STATIC: return 0x170 + n;
    case C_COMBO: return 0x140 + n;
    case C_LISTBOX: return n ? 0x180 + n - 1 : m;   /* LB_ADDSTRING is WM_USER+1 */
    }
    return m;
}

/* does a list or combo box keep strings (else lParam is item data)? */
static int has_strings(HWND h, int kind)
{
    LONG st = U(LONG, GetWindowLongA, (HWND, int), h, GWL_STYLE);
    if (kind == C_LISTBOX)
        return (st & LBS_HASSTRINGS) || !(st & (LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE));
    return (st & CBS_HASSTRINGS) || !(st & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE));
}

/* ---------------------------------------------------------- 16 -> 32 */

/* A message from 16-bit code to a window of USER32 (SendMessage,
 * PostMessage, SendDlgItemMessage, DefWindowProc, a 32-bit procedure
 * through CallWindowProc): what = 0 send, 1 post, 2 DefWindowProc, 3
 * DefDlgProc, 4 the 32-bit procedure proc32. Returns the 16-bit result. */
/* Messages w16_call_wndproc is handing to a 16-bit procedure with a
 * 16-bit copy of their structure: when the procedure passes the same
 * message on (DefWindowProc, DefDlgProc, CallWindowProc), the original
 * 32-bit structure goes with it (under the Win16 lock, newest last) */
#define NPASS 16
static struct { u16 m; u32 lp16; LPARAM lp32; } pass[NPASS];
static int npass;

static void pass_push(u16 m, u32 lp16, LPARAM lp32)
{
    if (npass < NPASS) {
        pass[npass].m = m;
        pass[npass].lp16 = lp16;
        pass[npass].lp32 = lp32;
    }
    npass++;
}

static void pass_pop(void) { if (npass) npass--; }

static int pass_find(u16 m, u32 lp16, LPARAM *lp32)
{
    for (int i = (npass < NPASS ? npass : NPASS) - 1; i >= 0; i--)
        if (pass[i].m == m && pass[i].lp16 == lp16 && lp16) {
            *lp32 = pass[i].lp32;
            return 1;
        }
    return 0;
}

static void mmi_to16(const MINMAXINFO *mi, void *t)
{
    const LONG *src = (const LONG *)mi;
    for (int i = 0; i < 10; i++)
        ((s16 *)t)[i] = (s16)src[i];
}

static u32 msg16to32(HWND h, u16 m16, u16 wp16, u32 lp16, int what, WNDPROC proc32)
{
    UINT m = m16;
    WPARAM wp = wp16;
    LPARAM lp = (LPARAM)lp16;
    int kind = m16 >= WM_USER && m16 < WM_USER + 0x40 ? ctl_kind(h) : C_NONE;
    if (kind)
        m = ctl_msg32(kind, m16);
    void *flat = what != 1 ? w16_lin(lp16) : 0;
    LPARAM orig;
    if (what >= 2 && pass_find(m16, lp16, &orig)) {
        LRESULT res;
        switch (what) {
        case 2: res = U(LRESULT, DefWindowProcA, (HWND, UINT, WPARAM, LPARAM), h, m16, wp, orig); break;
        case 3: res = U(LRESULT, DefDlgProcA, (HWND, UINT, WPARAM, LPARAM), h, m16, wp, orig); break;
        default: res = U(LRESULT, CallWindowProcA, (WNDPROC, HWND, UINT, WPARAM, LPARAM), proc32, h, m16, wp, orig);
        }
        if (m16 == WM_GETMINMAXINFO && flat)
            mmi_to16((const MINMAXINFO *)orig, flat);   /* what the system filled in */
        return (u32)res;
    }
    RECT r;
    int tabs[32];
    int ret_h16 = 0, rect_back = 0, ints_back = 0;
    if (w16_is_dde(m) && what < 2)
        lp = (LPARAM)w16_dde_to32(h, m16, wp16, lp16, what == 1);
    switch (m) {
    case WM_COMMAND:
        wp = MAKELONG(wp16, HIWORD(lp16));
        lp = (LPARAM)(u32)LOWORD(lp16);
        break;
    case 0x19:                                  /* WM_CTLCOLOR: type in HIWORD(lParam) */
        m = WM_CTLCOLORMSGBOX + HIWORD(lp16);
        wp = (WPARAM)h32(wp16);
        lp = (LPARAM)(u32)LOWORD(lp16);
        ret_h16 = 1;
        break;
    case WM_HSCROLL: case WM_VSCROLL:
        wp = MAKELONG(wp16, LOWORD(lp16));
        lp = (LPARAM)(u32)HIWORD(lp16);
        break;
    case WM_SETFONT: case WM_ERASEBKGND: case WM_ICONERASEBKGND: case WM_PRINT: case WM_PRINTCLIENT:
        wp = (WPARAM)h32(wp16);
        break;
    case WM_GETFONT: case WM_QUERYDRAGICON:
        ret_h16 = 1;
        break;
    case WM_ACTIVATE:
        wp = MAKELONG(wp16, HIWORD(lp16));
        lp = (LPARAM)(u32)LOWORD(lp16);
        break;
    case WM_SETTEXT: case WM_GETTEXT: case EM_GETLINE: case EM_REPLACESEL:
        if (what != 1)
            lp = (LPARAM)flat;
        break;
    case EM_SETSEL:                             /* 16: lParam = start | end << 16, end FFFFh = to the end */
        wp = (WPARAM)(s32)(s16)LOWORD(lp16);
        lp = (LPARAM)(s32)(s16)HIWORD(lp16);
        break;
    case EM_GETRECT: case EM_SETRECT: case EM_SETRECTNP: case LB_GETITEMRECT: case CB_GETDROPPEDCONTROLRECT:
        if (what == 1)
            break;
        if (flat && m != EM_GETRECT && m != LB_GETITEMRECT && m != CB_GETDROPPEDCONTROLRECT)
            rect_from16(flat, &r);
        lp = (LPARAM)&r;
        rect_back = m == EM_GETRECT || m == LB_GETITEMRECT || m == CB_GETDROPPEDCONTROLRECT;
        break;
    case EM_SETTABSTOPS: case LB_SETTABSTOPS:
        if (what == 1 || !flat)
            break;
        for (u32 i = 0; i < wp16 && i < 32; i++)
            tabs[i] = ((s16 *)flat)[i];
        if (wp > 32)
            wp = 32;
        lp = (LPARAM)tabs;
        break;
    case LB_GETSELITEMS:
        if (what == 1)
            break;
        if (wp > 32)
            wp = 32;
        lp = (LPARAM)tabs;
        ints_back = 1;
        break;
    case LB_ADDSTRING: case LB_INSERTSTRING: case LB_FINDSTRING: case LB_FINDSTRINGEXACT: case LB_SELECTSTRING:
    case CB_ADDSTRING: case CB_INSERTSTRING: case CB_FINDSTRING: case CB_FINDSTRINGEXACT: case CB_SELECTSTRING:
        if (what != 1 && has_strings(h, kind))
            lp = (LPARAM)flat;
        break;
    case LB_GETTEXT: case CB_GETLBTEXT: case LB_DIR: case CB_DIR:
        if (what != 1)
            lp = (LPARAM)flat;
        break;
    }
    LRESULT res;
    switch (what) {
    case 1: res = U(BOOL, PostMessageA, (HWND, UINT, WPARAM, LPARAM), h, m, wp, lp); break;
    case 2: res = U(LRESULT, DefWindowProcA, (HWND, UINT, WPARAM, LPARAM), h, m, wp, lp); break;
    case 3: res = U(LRESULT, DefDlgProcA, (HWND, UINT, WPARAM, LPARAM), h, m, wp, lp); break;
    case 4: res = U(LRESULT, CallWindowProcA, (WNDPROC, HWND, UINT, WPARAM, LPARAM), proc32, h, m, wp, lp); break;
    default: {
        /* to another thread (another task, a 32-bit program, a broadcast):
         * it waits for that thread, which may need the Win16 lock first
         * to answer (Windows 98 lets go of the Win16Mutex in such a wait) */
        int l = U(DWORD, GetWindowThreadProcessId, (HWND, LPDWORD), h, NULL) != GetCurrentThreadId() ? w16_lock_drop() : 0;
        res = U(LRESULT, SendMessageA, (HWND, UINT, WPARAM, LPARAM), h, m, wp, lp);
        w16_lock_take(l);
        break;
    }
    }
    if (rect_back && flat)
        rect_to16(&r, flat);
    if (ints_back && flat && res != LB_ERR)
        for (LRESULT i = 0; i < res && i < 32; i++)
            ((s16 *)flat)[i] = (s16)tabs[i];
    if (ret_h16)
        return h16((u32)res);
    return (u32)res;
}

LRESULT w16_send16(HWND h, u16 m, u16 wp, u32 lp, int post) { return (LRESULT)msg16to32(h, m, wp, lp, post, 0); }

/* (msg, wParam, lParam) in the frame at offset o, from the last */
u32 w16_send_from16(struct w16frame *f, HWND h, int o)
{
    return msg16to32(h, A(f, o + 6), A(f, o + 4), D(f, o), 0, 0);
}

/* ---------------------------------------------------------- 32 -> 16 */

static u32 call5(segptr proc, HWND h, u16 m, u16 w, u32 l)
{
    u16 a[5] = { (u16)(u32)h, m, w, (u16)(l >> 16), (u16)l };
    return w16_call(proc, NULL, a, 5);
}

/* CREATESTRUCT16 (Windows 3.1 SDK): lpCreateParams, hInstance, hMenu,
 * hwndParent, cy, cx, y, x, style, lpszName, lpszClass, dwExStyle */
static void cs_to16(const CREATESTRUCTA *c, u8 *o, segptr name, segptr cls)
{
    *(u32 *)o = (u32)c->lpCreateParams;
    *(u16 *)(o + 4) = 0;
    *(u16 *)(o + 6) = (u16)(u32)c->hMenu;
    *(u16 *)(o + 8) = (u16)(u32)c->hwndParent;
    *(s16 *)(o + 10) = (s16)c->cy;
    *(s16 *)(o + 12) = (s16)c->cx;
    *(s16 *)(o + 14) = (s16)c->y;
    *(s16 *)(o + 16) = (s16)c->x;
    *(u32 *)(o + 18) = (u32)c->style;
    *(u32 *)(o + 22) = name;
    *(u32 *)(o + 26) = cls;
    *(u32 *)(o + 30) = c->dwExStyle;
}

/* A USER32 message for a 16-bit procedure: translated, called, and the
 * result translated back. *handled = 0 when the message has no 16-bit
 * form; the caller then answers it itself. */
u32 w16_call_wndproc(segptr proc, HWND h, UINT m, WPARAM wp, LPARAM lp, int *handled)
{
    *handled = 1;
    u32 l = (u32)lp;
    u16 w = (u16)wp, m16 = (u16)m;
    if (w16_is_dde(m))
        return (u32)(s32)(s16)call5(proc, h, m16, w, w16_dde_to16(h, m, (u32)wp, l));
    switch (m) {
    case WM_COMMAND:
        l = MAKELONG((u16)(u32)lp, HIWORD(wp));
        break;
    case WM_CTLCOLORMSGBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG: case WM_CTLCOLORSCROLLBAR: case WM_CTLCOLORSTATIC:
        m16 = 0x19;
        w = h16((u32)wp);
        l = MAKELONG((u16)(u32)lp, (u16)(m - WM_CTLCOLORMSGBOX));
        return h32((u16)call5(proc, h, m16, w, l));
    case WM_HSCROLL: case WM_VSCROLL:
        l = MAKELONG(HIWORD(wp), (u16)(u32)lp);
        break;
    case WM_SETFONT: case WM_ERASEBKGND: case WM_ICONERASEBKGND: case WM_PRINT: case WM_PRINTCLIENT:
        w = h16((u32)wp);
        break;
    case WM_GETFONT: case WM_QUERYDRAGICON:
        return h32((u16)call5(proc, h, m16, w, l));
    case WM_ACTIVATE:                   /* 16-bit: wParam state, lParam other window | minimized << 16 */
        l = MAKELONG((u16)(u32)lp, HIWORD(wp));
        break;
    case WM_ACTIVATEAPP:
        l = 0;
        break;
    case WM_INITDIALOG:
        w = (u16)wp;
        break;
    case WM_MENUSELECT: case WM_MENUCHAR:
        l = MAKELONG(HIWORD(wp), h16((u32)lp));
        break;
    case WM_PARENTNOTIFY:
        if (LOWORD(wp) == WM_CREATE || LOWORD(wp) == WM_DESTROY)
            l = MAKELONG((u16)(u32)lp, HIWORD(wp));
        break;
    case WM_SETTEXT: {
        const char *s = (const char *)lp;
        segptr p = tmp_ptr(s, s ? strlen(s) + 1 : 0);
        u32 r = call5(proc, h, m16, w, p);
        tmp_free(p);
        return (u32)(s32)(s16)r;
    }
    case WM_GETTEXT: {
        segptr p = tmp_ptr((void *)lp, (u32)wp);
        u32 r = call5(proc, h, m16, w, p);
        tmp_free(p);
        return (u16)r;
    }
    case WM_GETTEXTLENGTH:
        return (u16)call5(proc, h, m16, w, 0);
    case WM_CREATE: case WM_NCCREATE: {
        const CREATESTRUCTA *c = (const CREATESTRUCTA *)lp;
        u8 cs[34];
        segptr name = c && c->lpszName ? tmp_ptr(c->lpszName, strlen(c->lpszName) + 1) : 0;
        segptr cls = c && (u32)c->lpszClass >= 0x10000 ? tmp_ptr(c->lpszClass, strlen(c->lpszClass) + 1)
                                                        : (u32)(c ? c->lpszClass : 0);
        if (c)
            cs_to16(c, cs, name, cls);
        segptr p = c ? tmp_ptr(cs, sizeof cs) : 0;
        pass_push(m16, p, lp);
        u32 r = call5(proc, h, m16, w, p);
        pass_pop();
        tmp_free(p);
        tmp_free(name);
        if ((u32)c->lpszClass >= 0x10000)
            tmp_free(cls);
        return (u32)(s32)(s16)r;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mi = (MINMAXINFO *)lp;
        s16 t[10];
        mmi_to16(mi, t);
        segptr p = tmp_ptr(t, sizeof t);
        pass_push(m16, p, lp);
        call5(proc, h, m16, w, p);
        pass_pop();
        tmp_free(p);
        LONG *dst = (LONG *)mi;
        for (int i = 0; i < 10; i++)
            dst[i] = t[i];
        return 0;
    }
    case WM_DRAWITEM: {                 /* DRAWITEMSTRUCT16: five words, hwnd, hdc, RECT16, data */
        const DRAWITEMSTRUCT *d = (const DRAWITEMSTRUCT *)lp;
        u8 t[26];
        *(u16 *)t = (u16)d->CtlType;
        *(u16 *)(t + 2) = (u16)d->CtlID;
        *(u16 *)(t + 4) = (u16)d->itemID;
        *(u16 *)(t + 6) = (u16)d->itemAction;
        *(u16 *)(t + 8) = (u16)d->itemState;
        *(u16 *)(t + 10) = (u16)(u32)d->hwndItem;
        *(u16 *)(t + 12) = h16((u32)d->hDC);
        rect_to16(&d->rcItem, t + 14);
        *(u32 *)(t + 22) = (u32)d->itemData;
        segptr p = tmp_ptr(t, sizeof t);
        pass_push(m16, p, lp);
        u32 r = call5(proc, h, m16, w, p);
        pass_pop();
        tmp_free(p);
        return (u16)r;
    }
    case WM_MEASUREITEM: {              /* MEASUREITEMSTRUCT16: five words, data */
        MEASUREITEMSTRUCT *mi = (MEASUREITEMSTRUCT *)lp;
        u8 t[14];
        *(u16 *)t = (u16)mi->CtlType;
        *(u16 *)(t + 2) = (u16)mi->CtlID;
        *(u16 *)(t + 4) = (u16)mi->itemID;
        *(u16 *)(t + 6) = (u16)mi->itemWidth;
        *(u16 *)(t + 8) = (u16)mi->itemHeight;
        *(u32 *)(t + 10) = (u32)mi->itemData;
        segptr p = tmp_ptr(t, sizeof t);
        pass_push(m16, p, lp);
        u32 r = call5(proc, h, m16, w, p);
        pass_pop();
        tmp_free(p);
        mi->itemWidth = *(u16 *)(t + 6);
        mi->itemHeight = *(u16 *)(t + 8);
        return (u16)r;
    }
    case WM_NOTIFY: {
        /* the property sheet's notifications (PSN_*, -200 to -299) to a
         * 16-bit page: NMHDR16 { HWND hwndFrom; UINT idFrom; UINT code }
         * and PSHNOTIFY's lParam after it; others are not passed on */
        const NMHDR *nh = (const NMHDR *)lp;
        if (!nh || (int)nh->code > -200 || (int)nh->code < -299) {
            *handled = 0;
            return 0;
        }
        u8 t[10];
        *(u16 *)t = (u16)(u32)nh->hwndFrom;
        *(u16 *)(t + 2) = (u16)nh->idFrom;
        *(u16 *)(t + 4) = (u16)nh->code;
        *(u32 *)(t + 6) = (u32)((const PSHNOTIFY *)lp)->lParam;
        segptr p = tmp_ptr(t, sizeof t);
        u32 r = call5(proc, h, m16, w, p);
        tmp_free(p);
        return (u32)(s32)(s16)r;
    }
    case WM_NCCALCSIZE: case WM_WINDOWPOSCHANGING: case WM_WINDOWPOSCHANGED: case WM_STYLECHANGING:
    case WM_STYLECHANGED: case WM_SETTINGCHANGE: case WM_COPYDATA: case WM_DELETEITEM: case WM_COMPAREITEM:
    case WM_HELP: case WM_DEVICECHANGE: case WM_MDICREATE: case WM_NEXTMENU:
    case WM_SIZING: case WM_MOVING: case WM_CAPTURECHANGED: case WM_CONTEXTMENU: case WM_DISPLAYCHANGE:
        *handled = 0;           /* no 16-bit form we pass on (our choice) */
        return 0;
    }
    if (m > 0xFFFF) {
        *handled = 0;
        return 0;
    }
    return (u32)(s32)(s16)call5(proc, h, m16, w, l) & 0xFFFFFFFFu;
}

/* ---------------------------------------- 16-bit window procedures */

/* window procedures of 16-bit classes, and of windows given one with
 * SetWindowLong(GWL_WNDPROC) or created as dialogs of 16-bit templates */
#define NCLS 32
#define NWND 256
static struct { char name[64]; DWORD pid; ATOM atom; segptr proc; } cls[NCLS];
static struct { HWND h; segptr proc; u8 dialog; } wnds[NWND];

/* the class of that name the calling process registered, else (any)
 * another process's, else -1: two programs may use one name */
static int cls_slot(const char *name, int any)
{
    DWORD pid = GetCurrentProcessId();
    int other = -1;
    for (int i = 0; i < NCLS; i++)
        if (cls[i].name[0] && !stricmp_(cls[i].name, name)) {
            if (cls[i].pid == pid)
                return i;
            other = i;
        }
    return any ? other : -1;
}

void w16_class_proc(const char *name, ATOM a, segptr proc)
{
    int i = cls_slot(name, 0);
    for (int k = 0; i < 0 && k < NCLS; k++)
        if (!cls[k].name[0])
            i = k;
    if (i < 0) {
        w16_log("too many 16-bit window classes");
        return;
    }
    strncpy_(cls[i].name, name, sizeof cls[i].name);
    cls[i].pid = GetCurrentProcessId();
    cls[i].atom = a;
    cls[i].proc = proc;
}

void w16_class_forget(const char *name)
{
    int i = cls_slot(name, 0);
    if (i >= 0)
        cls[i].name[0] = 0;
}

void w16_class_drop(u16 sel)
{
    for (int i = 0; i < NCLS; i++)
        if (cls[i].name[0] && SELOF(cls[i].proc) == sel)
            cls[i].name[0] = 0;
}

segptr w16_class_proc_of(const char *name)
{
    int i = cls_slot(name, 1);
    return i >= 0 ? cls[i].proc : 0;
}

static int wnd_slot(HWND h)
{
    for (int i = 0; i < NWND; i++)
        if (wnds[i].h == h)
            return i;
    return -1;
}

segptr w16_proc_of(HWND h)
{
    int i = wnd_slot(h);
    if (i >= 0)
        return wnds[i].proc;
    char name[64];
    if (!U(int, GetClassNameA, (HWND, LPSTR, int), h, name, sizeof name))
        return 0;
    return w16_class_proc_of(name);
}

static void set_wnd(HWND h, segptr p, int dialog)
{
    int i = wnd_slot(h);
    if (i < 0)
        i = wnd_slot(0);
    if (i < 0) {
        w16_log("too many windows with 16-bit procedures");
        return;
    }
    wnds[i].h = h;
    wnds[i].proc = p;
    wnds[i].dialog = (u8)dialog;
}

void w16_set_proc(HWND h, segptr p) { set_wnd(h, p, 0); }

static void forget_window(HWND h)
{
    int i = wnd_slot(h);
    if (i >= 0)
        wnds[i].h = 0;
}

LRESULT CALLBACK w16_wp_thunk(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    segptr p = w16_proc_of(h);
    if (m == WM_NCDESTROY)
        forget_window(h);
    int handled = 0;
    u32 r = p ? w16_call_wndproc(p, h, m, wp, lp, &handled) : 0;
    if (!handled)
        return U(LRESULT, DefWindowProcA, (HWND, UINT, WPARAM, LPARAM), h, m, wp, lp);
    return (LRESULT)r;
}

/* ------------------------------------------------- 32-bit procedures */

/* GetWindowLong(GWL_WNDPROC) of a window without a 16-bit procedure
 * gives 16-bit code a value it can hand to CallWindowProc and
 * SetWindowLong: FFFFh:slot, slot of this table (our choice; Windows 98
 * makes a 16-bit thunk) */
#define NP32 64
static WNDPROC p32[NP32];

segptr w16_proc32_handle(WNDPROC p)
{
    if (!p)
        return 0;
    for (int i = 0; i < NP32; i++)
        if (p32[i] == p)
            return SEGPTR(0xFFFF, i);
    for (int i = 0; i < NP32; i++)
        if (!p32[i]) {
            p32[i] = p;
            return SEGPTR(0xFFFF, i);
        }
    return 0;
}

WNDPROC w16_proc32_of(segptr p)
{
    return SELOF(p) == 0xFFFF && OFFOF(p) < NP32 ? p32[OFFOF(p)] : 0;
}

/* CallWindowProc(proc, hwnd, msg, wParam, lParam) */
u32 CallWindowProc16(struct w16frame *f)
{
    segptr p = D(f, 10);
    HWND h = HW(f, 8);
    WNDPROC p32_ = w16_proc32_of(p);
    if (p32_)
        return msg16to32(h, A(f, 6), A(f, 4), D(f, 0), 4, p32_);
    if (!p)
        return 0;
    return call5(p, h, A(f, 6), A(f, 4), D(f, 0));
}

u32 DefDlgProc16(struct w16frame *f) { return msg16to32(HW(f, 8), A(f, 6), A(f, 4), D(f, 0), 3, 0); }

/* -------------------------------------------------------------- dialogs */

/* A 16-bit dialog template (Windows 3.1 SDK, "Dialog Box Resource"):
 * DWORD style, BYTE count, WORD x, y, cx, cy, menu, class and caption as
 * strings (a menu may be FFh + ordinal), with DS_SETFONT a WORD point
 * size and a face name; each item WORD x, y, cx, cy, id, DWORD style, a
 * class (a byte of 80h and up for the predefined ones, else a string),
 * a text (a string, or FFh + ordinal), and BYTE n of creation data.
 * Made into a 32-bit DLGTEMPLATE (Win32 SDK) in a buffer from mem_alloc. */
static u32 wstr(u8 *o, u32 at, const char *s, u32 n)
{
    u16 *w = (u16 *)(o + at);
    for (u32 i = 0; i < n; i++)
        w[i] = (u8)s[i];        /* ANSI as Latin-1; our USER32 does the same */
    w[n] = 0;
    return at + 2 * n + 2;
}

static u32 rd_sz(const u8 *t, u32 at, u32 end, const char **s, u32 *n)
{
    *s = (const char *)t + at;
    u32 i = at;
    while (i < end && t[i])
        i++;
    *n = i - at;
    return i < end ? i + 1 : end;
}

static u8 *template32(const u8 *t, u32 len)
{
    if (len < 13)
        return 0;
    u32 style = *(const u32 *)t;
    u8 cnt = t[4];
    u8 *o = mem_alloc(64 + len * 3 + cnt * 32);
    if (!o)
        return 0;
    memset(o, 0, 64 + len * 3 + cnt * 32);
    *(u32 *)o = style;
    *(u16 *)(o + 8) = cnt;
    memcpy(o + 10, t + 5, 8);   /* x, y, cx, cy */
    u32 at = 18, i = 13;
    const char *s;
    u32 n;
    /* menu: a 16-bit menu is not loaded (none of the dialogs seen has one) */
    if (t[i] == 0xFF) {
        i += 3;
        w16_log("dialog template with a menu: left out");
    } else {
        i = rd_sz(t, i, len, &s, &n);
    }
    *(u16 *)(o + at) = 0;
    at += 2;
    i = rd_sz(t, i, len, &s, &n);           /* class */
    at = wstr(o, at, s, n);
    i = rd_sz(t, i, len, &s, &n);           /* caption */
    at = wstr(o, at, s, n);
    if (style & DS_SETFONT) {
        *(u16 *)(o + at) = i + 2 <= len ? *(const u16 *)(t + i) : 8;
        at += 2;
        i = rd_sz(t, i + 2, len, &s, &n);
        at = wstr(o, at, s, n);
    }
    for (u8 k = 0; k < cnt && i + 14 <= len; k++) {
        at = (at + 3) & ~3u;
        *(u32 *)(o + at) = *(const u32 *)(t + i + 10);  /* style */
        *(u32 *)(o + at + 4) = 0;
        memcpy(o + at + 8, t + i, 8);                   /* x, y, cx, cy */
        *(u16 *)(o + at + 16) = *(const u16 *)(t + i + 8);
        at += 18;
        i += 14;
        if (i < len && t[i] & 0x80) {                   /* a predefined class */
            *(u16 *)(o + at) = 0xFFFF;
            *(u16 *)(o + at + 2) = t[i];
            at += 4;
            i++;
        } else {
            i = rd_sz(t, i, len, &s, &n);
            at = wstr(o, at, s, n);
        }
        if (i < len && t[i] == 0xFF) {                  /* text: an ordinal */
            *(u16 *)(o + at) = 0xFFFF;
            *(u16 *)(o + at + 2) = i + 3 <= len ? *(const u16 *)(t + i + 1) : 0;
            at += 4;
            i += 3;
        } else {
            i = rd_sz(t, i, len, &s, &n);
            at = wstr(o, at, s, n);
        }
        u8 extra = i < len ? t[i] : 0;
        i++;
        *(u16 *)(o + at) = 0;           /* creation data is not passed on */
        at += 2;
        i += extra;
    }
    return o;
}

/* a 16-bit dialog procedure's answer to a message, as a 32-bit one */
static INT_PTR dlg_call(segptr p, HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int handled = 0;
    u32 r = w16_call_wndproc(p, h, m, wp, lp, &handled);
    if (!handled)
        return FALSE;
    switch (m) {
    case WM_CTLCOLORMSGBOX: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG: case WM_CTLCOLORSCROLLBAR: case WM_CTLCOLORSTATIC:
        return (INT_PTR)r;
    }
    return (INT_PTR)(u16)r;
}

/* the dialog being created, until its first message names its window */
static segptr pending_proc;
static u32 pending_param;

static INT_PTR CALLBACK dlg_thunk(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int i = wnd_slot(h);
    if (i < 0 && pending_proc) {
        set_wnd(h, pending_proc, 1);
        pending_proc = 0;
        i = wnd_slot(h);
    }
    if (i < 0)
        return FALSE;
    segptr p = wnds[i].proc;
    if (m == WM_NCDESTROY)
        forget_window(h);
    if (m == WM_INITDIALOG)
        lp = (LPARAM)pending_param;
    return dlg_call(p, h, m, wp, lp);
}

static struct w16mod *inst_mod(u16 inst)
{
    struct w16mod *m = w16_by_handle(inst);
    return m ? m : w16_by_sel(inst);
}

/* the template of a module's dialog resource, as a 32-bit one */
static u8 *find_template(u16 inst, segptr name)
{
    struct w16mod *m = inst_mod(inst);
    u32 off, len;
    if (!m || !w16_resource(m, 5, name, &off, &len)) {   /* RT_DIALOG */
        w16_log("dialog %x of instance %x not found", name, inst);
        return 0;
    }
    return template32(m->image + off, len);
}

static u32 run_dialog(u8 *t32, HWND parent, segptr proc, u32 param, int modal)
{
    if (!t32)
        return modal ? 0xFFFF : 0;
    pending_proc = proc;
    pending_param = param;
    u32 r;
    int l = modal ? w16_lock_drop() : 0;
    if (modal)
        r = (u16)U(INT_PTR, DialogBoxIndirectParamA, (HINSTANCE, LPCDLGTEMPLATEA, HWND, DLGPROC, LPARAM),
                   GetModuleHandleA(NULL), (LPCDLGTEMPLATEA)t32, parent, dlg_thunk, 0);
    else
        r = (u16)(u32)U(HWND, CreateDialogIndirectParamA, (HINSTANCE, LPCDLGTEMPLATEA, HWND, DLGPROC, LPARAM),
                        GetModuleHandleA(NULL), (LPCDLGTEMPLATEA)t32, parent, dlg_thunk, 0);
    w16_lock_take(l);
    pending_proc = 0;
    mem_free(t32);
    return r;
}

/* DialogBox(inst, template, parent, proc), DialogBoxParam(+ param) */
u32 DialogBox16(struct w16frame *f)
{
    return run_dialog(find_template(A(f, 10), D(f, 6)), HW(f, 4), D(f, 0), 0, 1);
}

u32 DialogBoxParam16(struct w16frame *f)
{
    return run_dialog(find_template(A(f, 14), D(f, 10)), HW(f, 8), D(f, 4), D(f, 0), 1);
}

u32 CreateDialog16(struct w16frame *f)
{
    return run_dialog(find_template(A(f, 10), D(f, 6)), HW(f, 4), D(f, 0), 0, 0);
}

u32 CreateDialogParam16(struct w16frame *f)
{
    return run_dialog(find_template(A(f, 14), D(f, 10)), HW(f, 8), D(f, 4), D(f, 0), 0);
}

/* the ...Indirect forms: a global block (handle) or a far pointer */
static u8 *template_at(segptr p)
{
    u8 *t = (u8 *)w16_lin(p);
    if (!t)
        return 0;
    u32 lim = w16_sel_limit(SELOF(p));
    return template32(t, lim + 1 - OFFOF(p));
}

u32 DialogBoxIndirect16(struct w16frame *f)     /* (inst, hTemplate, parent, proc) */
{
    return run_dialog(template_at(SEGPTR(A(f, 6), 0)), HW(f, 4), D(f, 0), 0, 1);
}

u32 DialogBoxIndirectParam16(struct w16frame *f)
{
    return run_dialog(template_at(SEGPTR(A(f, 10), 0)), HW(f, 8), D(f, 4), D(f, 0), 1);
}

u32 CreateDialogIndirect16(struct w16frame *f)  /* (inst, lpTemplate, parent, proc) */
{
    return run_dialog(template_at(D(f, 6)), HW(f, 4), D(f, 0), 0, 0);
}

u32 CreateDialogIndirectParam16(struct w16frame *f)
{
    return run_dialog(template_at(D(f, 10)), HW(f, 8), D(f, 4), D(f, 0), 0);
}

/* IsDialogMessage(hwnd, MSG16 FAR *) */
u32 IsDialogMessage16(struct w16frame *f)
{
    const u8 *o = (const u8 *)P(f, 0);
    if (!o)
        return 0;
    MSG m;
    memset(&m, 0, sizeof m);
    m.hwnd = (HWND)(u32) * (const u16 *)o;
    m.message = *(const u16 *)(o + 2);
    m.wParam = *(const u16 *)(o + 4);
    m.lParam = (LPARAM) * (const u32 *)(o + 6);
    m.time = *(const u32 *)(o + 10);
    m.pt.x = *(const s16 *)(o + 14);
    m.pt.y = *(const s16 *)(o + 16);
    return (u16)U(BOOL, IsDialogMessageA, (HWND, LPMSG), HW(f, 4), &m);
}

/* ------------------------------------------ 16-bit property sheet pages */

/* A 16-bit page (COMMCTRL's CreatePropertySheetPage, sys16.c) shown in a
 * 32-bit sheet: a page of our COMCTL32 made from the 16-bit template, whose
 * dialog procedure passes the messages to the 16-bit one. WM_INITDIALOG's
 * lParam is the 16-bit PROPSHEETPAGE, as a 16-bit sheet gives it.
 * Specification: docs/cleanroom/win16-thunks.md, section 9. */

struct page32 {
    segptr psp;                 /* the 16-bit page (its HPROPSHEETPAGE) */
    u8 *t32;                    /* its template, made 32-bit */
    char title[80];
};

static INT_PTR CALLBACK page_thunk(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int i = wnd_slot(h);
    if (i < 0) {                /* messages before WM_INITDIALOG are not passed on */
        if (m != WM_INITDIALOG || !lp)
            return FALSE;
        const struct page32 *pg = (const struct page32 *)((const PROPSHEETPAGEA *)lp)->lParam;
        const u8 *ps = w16_lin(pg->psp);
        if (!ps)
            return FALSE;
        set_wnd(h, *(const u32 *)(ps + PSP16_PROC), 1);
        if ((i = wnd_slot(h)) < 0)
            return FALSE;
        lp = (LPARAM)pg->psp;
    }
    segptr p = wnds[i].proc;
    if (m == WM_NCDESTROY)
        forget_window(h);
    return dlg_call(p, h, m, wp, lp);
}

/* PSPCB_CREATE goes to the 16-bit page's callback; PSPCB_RELEASE (the
 * sheet is done with the page) destroys the 16-bit page too */
static UINT CALLBACK page_cb(HWND h, UINT msg, PROPSHEETPAGEA *p)
{
    struct page32 *pg = (struct page32 *)p->lParam;
    const u8 *ps = pg ? w16_lin(pg->psp) : 0;
    if (!ps)
        return 1;
    u32 fl = *(const u32 *)(ps + PSP16_FLAGS), cb = *(const u32 *)(ps + PSP16_CALLBACK);
    if (msg == PSPCB_CREATE && (fl & PSP_USECALLBACK) && cb) {
        u16 a[4] = { (u16)(u32)h, PSPCB_CREATE, (u16)(pg->psp >> 16), (u16)pg->psp };
        return (u16)w16_call(cb, 0, a, 4);
    }
    if (msg == PSPCB_RELEASE) {
        w16_psp_destroy(pg->psp);
        mem_free(pg->t32);
        mem_free(pg);
        p->lParam = 0;
    }
    return 1;
}

/* a 32-bit page (HPROPSHEETPAGE of COMCTL32) for a 16-bit one, 0 if its
 * template is not there */
void *w16_page32(segptr psp)
{
    const u8 *ps = w16_lin(psp);
    if (!ps)
        return 0;
    u32 fl = *(const u32 *)(ps + PSP16_FLAGS);
    segptr tmpl = *(const u32 *)(ps + PSP16_TEMPLATE);
    u8 *t32 = fl & PSP_DLGINDIRECT ? template_at(tmpl) : find_template(*(const u16 *)(ps + PSP16_INST), tmpl);
    if (!t32)
        return 0;
    struct page32 *pg = mem_alloc(sizeof *pg);
    if (!pg) {
        mem_free(t32);
        return 0;
    }
    pg->psp = psp;
    pg->t32 = t32;
    PROPSHEETPAGEA p;
    memset(&p, 0, sizeof p);
    p.dwSize = sizeof p;
    p.dwFlags = PSP_DLGINDIRECT | PSP_USECALLBACK;
    p.hInstance = GetModuleHandleA(NULL);
    p.pResource = (LPCDLGTEMPLATEA)t32;
    p.pfnDlgProc = page_thunk;
    p.lParam = (LPARAM)pg;
    p.pfnCallback = page_cb;
    segptr title = *(const u32 *)(ps + PSP16_TITLE);
    if ((fl & PSP_USETITLE) && (title >> 16) && w16_lin(title)) {   /* a resource id: the template's caption */
        strncpy_(pg->title, (const char *)w16_lin(title), sizeof pg->title);
        p.pszTitle = pg->title;
        p.dwFlags |= PSP_USETITLE;
    }
    void *hp = CALL("COMCTL32.DLL", HPROPSHEETPAGE, CreatePropertySheetPageA, (LPCPROPSHEETPAGEA), &p);
    if (!hp) {
        mem_free(t32);
        mem_free(pg);
    }
    return hp;
}
