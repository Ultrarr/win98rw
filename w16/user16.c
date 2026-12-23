/* The Win16 USER, GDI, MMSYSTEM, TOOLHELP and WIN87EM entry points that a
 * thunked 16-bit DLL of a Win32 program uses (SciTech WinDirect's
 * WDIR16.DLL): windows of 16-bit classes, messages, hooks, timers and
 * handles, all handed to our 32-bit USER32 and GDI32, which they share
 * with the program as on Windows 95. GDI's Death and Resurrection give
 * the screen to the program and take it back.
 * Specification: docs/cleanroom/win16-thunks.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"

FARPROC w16_fn_of(const char *dll, const char *name)
{
    HMODULE h = GetModuleHandleA(dll);
    if (!h)
        h = LoadLibraryA(dll);
    FARPROC p = h ? GetProcAddress(h, name) : NULL;
    if (!p)
        w16_log("%s!%s missing", dll, name);
    return p;
}

/* ------------------------------------------------------------- handles */

#define NH 4096
static u32 hmap[NH];
static u32 hnext;

u16 h16(u32 h)
{
    if (h < 0xF000)
        return (u16)h;
    for (int i = 0; i < NH; i++)
        if (hmap[i] == h)
            return (u16)(0xF000 | i);
    for (int n = 0; n < NH; n++, hnext = (hnext + 1) % NH)
        if (!hmap[hnext] && hnext) {          /* slot 0 would be F000h, kept free */
            hmap[hnext] = h;
            return (u16)(0xF000 | hnext);
        }
    w16_log("handle table full");
    return 0;
}

u32 h32(u16 h)
{
    if (h < 0xF000)
        return h;
    return hmap[h & (NH - 1)];
}

void h16_drop(u32 h)
{
    if (h < 0xF000)
        return;
    for (int i = 0; i < NH; i++)
        if (hmap[i] == h)
            hmap[i] = 0;
}

/* ------------------------------------------------- 16-bit window procs */

static u32 call16(segptr fn, const u16 *args, int n)
{
    return w16_call(fn, NULL, args, n);
}

static ATOM class_atom(segptr name)
{
    if (!SELOF(name))
        return (ATOM)OFFOF(name);
    return 0;
}

/* RegisterClass(WNDCLASS16 FAR *) */
static u32 RegisterClass16(struct w16frame *f)
{
    const u8 *c = (const u8 *)P(f, 0);
    if (!c)
        return 0;
    WNDCLASSA w;
    memset(&w, 0, sizeof w);
    w.style = *(const u16 *)c;
    segptr proc = *(const u32 *)(c + 2);
    w.cbClsExtra = *(const s16 *)(c + 6);
    w.cbWndExtra = *(const s16 *)(c + 8);
    w.hInstance = GetModuleHandleA(NULL);
    w.hIcon = (HICON)h32(*(const u16 *)(c + 12));
    w.hCursor = (HCURSOR)h32(*(const u16 *)(c + 14));
    w.hbrBackground = (HBRUSH)h32(*(const u16 *)(c + 16));
    w.lpszMenuName = NULL;
    segptr nm = *(const u32 *)(c + 22);
    w.lpszClassName = SELOF(nm) ? (const char *)w16_lin(nm) : (const char *)(u32)OFFOF(nm);
    /* a 32-bit class's procedure that GetClassInfo gave (a superclass):
     * the class keeps it, no 16-bit code in between */
    WNDPROC p32 = w16_proc32_of(proc);
    w.lpfnWndProc = p32 ? p32 : w16_wp_thunk;
    ATOM a = U(ATOM, RegisterClassA, (const WNDCLASSA *), &w);
    if (w16_trace)
        w16_log("RegisterClass %s proc %x: %x", SELOF(nm) ? w.lpszClassName : "#", proc, a);
    if (!a || p32)
        return a;
    char cn[64];
    if (SELOF(nm))
        strncpy_(cn, w.lpszClassName, sizeof cn);
    else
        snprintf_(cn, sizeof cn, "#%u", OFFOF(nm));
    w16_class_proc(cn, a, proc);
    return a;
}

/* GetClassInfo(inst, name, WNDCLASS16 FAR *): a class of the program or
 * a system one; a 32-bit procedure as GetWindowLong(GWL_WNDPROC) gives it */
static u32 GetClassInfo16(struct w16frame *f)
{
    segptr nm = D(f, 4);
    u8 *o = (u8 *)P(f, 0);
    const char *name = SELOF(nm) ? (const char *)w16_lin(nm) : (const char *)(u32)OFFOF(nm);
    if (!o || !name)
        return 0;
    WNDCLASSA w;
    if (!U(BOOL, GetClassInfoA, (HINSTANCE, LPCSTR, LPWNDCLASSA), GetModuleHandleA(NULL), name, &w) &&
        !U(BOOL, GetClassInfoA, (HINSTANCE, LPCSTR, LPWNDCLASSA), NULL, name, &w))
        return 0;
    char cn[64];
    if (SELOF(nm))
        strncpy_(cn, name, sizeof cn);
    else
        snprintf_(cn, sizeof cn, "#%u", OFFOF(nm));
    segptr p = w.lpfnWndProc == w16_wp_thunk ? w16_class_proc_of(cn) : 0;
    if (!p)
        p = w16_proc32_handle(w.lpfnWndProc);
    *(u16 *)o = (u16)w.style;
    *(u32 *)(o + 2) = p;
    *(u16 *)(o + 6) = (u16)w.cbClsExtra;
    *(u16 *)(o + 8) = (u16)w.cbWndExtra;
    *(u16 *)(o + 10) = A(f, 8);
    *(u16 *)(o + 12) = h16((u32)w.hIcon);
    *(u16 *)(o + 14) = h16((u32)w.hCursor);
    *(u16 *)(o + 16) = h16((u32)w.hbrBackground);
    *(u32 *)(o + 18) = 0;
    *(u32 *)(o + 22) = nm;
    return 1;
}

static int coord(int v) { return v == (s16)0x8000 ? (int)CW_USEDEFAULT : v; }

/* CreateWindow(class, name, style, x, y, cx, cy, parent, menu, inst,
 * param) and CreateWindowEx(exstyle, ...): the same frame with the
 * extended style before it */
static u32 create_window(struct w16frame *f, u32 ex)
{
    segptr cn = D(f, 26);
    const char *cname = SELOF(cn) ? (const char *)w16_lin(cn) : (const char *)(u32)class_atom(cn);
    u16 menu = A(f, 6);
    LONG style = (LONG)D(f, 18);
    HWND h = U(HWND, CreateWindowExA, (DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID),
               ex, cname, P(f, 22), style, coord(S(f, 16)), coord(S(f, 14)), coord(S(f, 12)), coord(S(f, 10)),
               HW(f, 8), (HMENU)(style & WS_CHILD ? (u32)menu : h32(menu)), GetModuleHandleA(NULL), (LPVOID)D(f, 0));
    if (w16_trace)
        w16_log("CreateWindow %s: %x", SELOF(cn) ? cname : "#", (u32)h);
    return (u16)(u32)h;
}
static u32 CreateWindow16(struct w16frame *f) { return create_window(f, 0); }
static u32 CreateWindowEx16(struct w16frame *f) { return create_window(f, D(f, 30)); }

static u32 DefWindowProc16(struct w16frame *f) { return (u32)w16_send16(HW(f, 8), A(f, 6), A(f, 4), D(f, 0), 2); }

static void msg_to16(const MSG *m, u8 *o)
{
    *(u16 *)o = (u16)(u32)m->hwnd;
    *(u16 *)(o + 2) = (u16)m->message;
    *(u16 *)(o + 4) = (u16)m->wParam;
    *(u32 *)(o + 6) = (u32)m->lParam;
    *(u32 *)(o + 10) = m->time;
    *(u16 *)(o + 14) = (u16)m->pt.x;
    *(u16 *)(o + 16) = (u16)m->pt.y;
}

static void msg_from16(const u8 *o, MSG *m)
{
    memset(m, 0, sizeof *m);
    m->hwnd = (HWND)(u32) * (const u16 *)o;
    m->message = *(const u16 *)(o + 2);
    m->wParam = *(const u16 *)(o + 4);
    m->lParam = (LPARAM) * (const u32 *)(o + 6);
    m->time = *(const u32 *)(o + 10);
    m->pt.x = *(const s16 *)(o + 14);
    m->pt.y = *(const s16 *)(o + 16);
}

/* PeekMessage(lpMsg, hwnd, min, max, remove) */
static u32 PeekMessage16(struct w16frame *f)
{
    MSG m;
    u8 *o = (u8 *)P(f, 8);
    int l = w16_lock_drop();
    BOOL r = U(BOOL, PeekMessageA, (LPMSG, HWND, UINT, UINT, UINT), &m, HW(f, 6), A(f, 4), A(f, 2), A(f, 0));
    w16_lock_take(l);
    if (r && o)
        msg_to16(&m, o);
    return (u32)r;
}

/* GetMessage(lpMsg, hwnd, min, max) */
static u32 GetMessage16(struct w16frame *f)
{
    MSG m;
    u8 *o = (u8 *)P(f, 6);
    int l = w16_lock_drop();
    BOOL r = U(BOOL, GetMessageA, (LPMSG, HWND, UINT, UINT), &m, HW(f, 4), A(f, 2), A(f, 0));
    w16_lock_take(l);
    if (r != -1 && o)
        msg_to16(&m, o);
    return (u16)r;
}

static u32 TranslateMessage16(struct w16frame *f)
{
    MSG m;
    if (!P(f, 0))
        return 0;
    msg_from16((const u8 *)P(f, 0), &m);
    return (u32)U(BOOL, TranslateMessage, (const MSG *), &m);
}

static u32 DispatchMessage16(struct w16frame *f)
{
    MSG m;
    if (!P(f, 0))
        return 0;
    msg_from16((const u8 *)P(f, 0), &m);
    /* a 16-bit window procedure takes the lock again (w16_call); a 32-bit
     * one may wait for another thread that needs it */
    int l = w16_lock_drop();
    LRESULT r = U(LRESULT, DispatchMessageA, (const MSG *), &m);
    w16_lock_take(l);
    return (u32)r;
}

static u32 PostMessage16(struct w16frame *f) { return (u32)w16_send16(HW(f, 8), A(f, 6), A(f, 4), D(f, 0), 1); }
static u32 SendMessage16(struct w16frame *f) { return w16_send_from16(f, HW(f, 8), 0); }

static u32 RegisterWindowMessage16(struct w16frame *f)
{
    return (u16)U(UINT, RegisterWindowMessageA, (LPCSTR), P(f, 0));
}

/* SetWindowLong(hwnd, index, value): GWL_WNDPROC takes a 16-bit procedure */
static u32 SetWindowLong16(struct w16frame *f)
{
    HWND h = HW(f, 6);
    int idx = S(f, 4);
    if (idx == GWL_WNDPROC) {
        segptr old = w16_proc_of(h);
        WNDPROC back = w16_proc32_of(D(f, 0));
        if (back) {                     /* the 32-bit procedure it had before */
            WNDPROC was = (WNDPROC)U(LONG, SetWindowLongA, (HWND, int, LONG), h, GWL_WNDPROC, (LONG)(u32)back);
            w16_set_proc(h, 0);
            return old ? old : w16_proc32_handle(was);
        }
        WNDPROC was = (WNDPROC)U(LONG, SetWindowLongA, (HWND, int, LONG), h, GWL_WNDPROC, (LONG)(u32)w16_wp_thunk);
        w16_set_proc(h, D(f, 0));
        if (!old && was != w16_wp_thunk)
            old = w16_proc32_handle(was);
        return old;
    }
    return (u32)U(LONG, SetWindowLongA, (HWND, int, LONG), h, idx, (LONG)D(f, 0));
}

/* ------------------------------------------------------ hooks, timers */

#define NHOOK 4
static struct { HHOOK h; int id; segptr proc; } hooks[NHOOK];

static LRESULT hook_call(int id, int code, WPARAM wp, LPARAM lp)
{
    for (int i = 0; i < NHOOK; i++)
        if (hooks[i].h && hooks[i].id == id) {
            u16 a[4] = { (u16)code, (u16)wp, (u16)((u32)lp >> 16), (u16)lp };
            return (LRESULT)(s32)call16(hooks[i].proc, a, 4);
        }
    return 0;
}

static LRESULT CALLBACK kbd_thunk(int code, WPARAM wp, LPARAM lp) { return hook_call(WH_KEYBOARD, code, wp, lp); }

/* SetWindowsHookEx(id, proc, inst, task): the keyboard hook of the
 * program's thread; other kinds are refused (none seen yet) */
static u32 SetWindowsHookEx16(struct w16frame *f)
{
    int id = S(f, 8);
    if (id != WH_KEYBOARD) {
        w16_log("SetWindowsHookEx %d not supported", id);
        return 0;
    }
    for (int i = 0; i < NHOOK; i++)
        if (!hooks[i].h) {
            HHOOK h = U(HHOOK, SetWindowsHookExA, (int, HOOKPROC, HINSTANCE, DWORD), id, kbd_thunk, NULL,
                        GetCurrentThreadId());
            if (!h)
                return 0;
            hooks[i].h = h;
            hooks[i].id = id;
            hooks[i].proc = D(f, 4);
            return (u32)h;
        }
    return 0;
}

static u32 UnhookWindowsHookEx16(struct w16frame *f)
{
    HHOOK h = (HHOOK)D(f, 0);
    for (int i = 0; i < NHOOK; i++)
        if (hooks[i].h == h)
            hooks[i].h = NULL;
    return (u32)U(BOOL, UnhookWindowsHookEx, (HHOOK), h);
}

static u32 CallNextHookEx16(struct w16frame *f)
{
    return (u32)U(LRESULT, CallNextHookEx, (HHOOK, int, WPARAM, LPARAM), (HHOOK)D(f, 8), S(f, 6), A(f, 4),
                  (LPARAM)D(f, 0));
}

#define NTIMER 8
static struct { HWND h; UINT_PTR id; segptr proc; } timers[NTIMER];

static void CALLBACK timer_thunk(HWND h, UINT m, UINT_PTR id, DWORD t)
{
    for (int i = 0; i < NTIMER; i++)
        if (timers[i].proc && timers[i].h == h && timers[i].id == id) {
            u16 a[5] = { (u16)(u32)h, (u16)m, (u16)id, (u16)(t >> 16), (u16)t };
            call16(timers[i].proc, a, 5);
            return;
        }
}

/* SetTimer(hwnd, id, elapse, proc) */
static u32 SetTimer16(struct w16frame *f)
{
    HWND h = HW(f, 8);
    segptr proc = D(f, 0);
    UINT_PTR r = U(UINT_PTR, SetTimer, (HWND, UINT_PTR, UINT, TIMERPROC), h, A(f, 6), A(f, 4),
                   proc ? timer_thunk : NULL);
    if (r && proc)
        for (int i = 0; i < NTIMER; i++)
            if (!timers[i].proc) {
                timers[i].h = h;
                timers[i].id = h ? A(f, 6) : r;
                timers[i].proc = proc;
                break;
            }
    return (u16)r;
}

static u32 KillTimer16(struct w16frame *f)
{
    HWND h = HW(f, 2);
    for (int i = 0; i < NTIMER; i++)
        if (timers[i].proc && timers[i].h == h && timers[i].id == A(f, 0))
            timers[i].proc = 0;
    return (u32)U(BOOL, KillTimer, (HWND, UINT_PTR), h, A(f, 0));
}

/* EnumTaskWindows(task, proc, lParam): the program's top-level windows */
struct enum16 { segptr proc; u32 lp; };
static BOOL CALLBACK enum_thunk(HWND h, LPARAM lp)
{
    struct enum16 *e = (struct enum16 *)lp;
    u16 a[3] = { (u16)(u32)h, (u16)(e->lp >> 16), (u16)e->lp };
    return (BOOL)(u16)call16(e->proc, a, 3);
}

static u32 EnumTaskWindows16(struct w16frame *f)
{
    struct enum16 e = { D(f, 4), D(f, 0) };
    return (u32)U(BOOL, EnumThreadWindows, (DWORD, WNDENUMPROC, LPARAM), GetCurrentThreadId(), enum_thunk,
                  (LPARAM)&e);
}

static u32 EnumWindows16(struct w16frame *f)      /* (proc, lParam) */
{
    struct enum16 e = { D(f, 4), D(f, 0) };
    return (u32)U(BOOL, EnumWindows, (WNDENUMPROC, LPARAM), enum_thunk, (LPARAM)&e);
}

/* ---------------------------------------------------------- the rest */

/* SysErrorBox(text, caption, button 1, 2, 3): the button pressed, 1 to 3 */
static u32 SysErrorBox16(struct w16frame *f)
{
    w16_log("SysErrorBox \"%s\": %s", P(f, 6) ? P(f, 6) : "", P(f, 10) ? P(f, 10) : "");
    if (w16_trace)              /* traced runs are headless test runs */
        return 1;
    int l = w16_lock_drop();
    u32 r = (u32)U(int, W98RW_SysErrorBox, (LPCSTR, LPCSTR, UINT, UINT, UINT), P(f, 10), P(f, 6), A(f, 4), A(f, 2), A(f, 0));
    w16_lock_take(l);
    return r;
}

static u32 MessageBox16(struct w16frame *f)
{
    w16_log("MessageBox \"%s\": %s", P(f, 2) ? P(f, 2) : "", P(f, 6) ? P(f, 6) : "");
    if (w16_trace)              /* traced runs are headless test runs: answer OK */
        return 1;
    int l = w16_lock_drop();
    u32 r = (u32)U(int, MessageBoxA, (HWND, LPCSTR, LPCSTR, UINT), HW(f, 10), P(f, 6), P(f, 2), A(f, 0));
    w16_lock_take(l);
    return r;
}

static u32 SetFocus16(struct w16frame *f) { return (u16)(u32)U(HWND, SetFocus, (HWND), HW(f, 0)); }
static u32 EnableWindow16(struct w16frame *f) { return (u32)U(BOOL, EnableWindow, (HWND, BOOL), HW(f, 2), A(f, 0)); }
static u32 ShowWindow16(struct w16frame *f) { return (u32)U(BOOL, ShowWindow, (HWND, int), HW(f, 2), S(f, 0)); }
static u32 DestroyWindow16(struct w16frame *f) { return (u32)U(BOOL, DestroyWindow, (HWND), HW(f, 0)); }
static u32 SetActiveWindow16(struct w16frame *f) { return (u16)(u32)U(HWND, SetActiveWindow, (HWND), HW(f, 0)); }
static u32 GetDC16(struct w16frame *f) { return h16((u32)U(HDC, GetDC, (HWND), HW(f, 0))); }
static u32 ReleaseDC16(struct w16frame *f)
{
    return (u32)U(int, ReleaseDC, (HWND, HDC), HW(f, 2), (HDC)h32(A(f, 0)));
}
static u32 SetCursor16(struct w16frame *f) { return h16((u32)U(HCURSOR, SetCursor, (HCURSOR), (HCURSOR)h32(A(f, 0)))); }
/* Display drivers pass a WORD interval. Acknowledge the call without
 * starting a periodic cursor check. The Pascal entry must pop the word. */
static u32 SetCheckCursorTimer16(struct w16frame *f) { (void)f; return 0; }
static u32 SetCursorPos16(struct w16frame *f) { U(BOOL, SetCursorPos, (int, int), S(f, 2), S(f, 0)); return 0; }
static u32 ShowCursor16(struct w16frame *f) { return (u16)U(int, ShowCursor, (BOOL), A(f, 0)); }
static u32 GetKeyState16(struct w16frame *f) { return (u16)U(SHORT, GetKeyState, (int), A(f, 0)); }
static u32 GetDesktopWindow16(struct w16frame *f) { (void)f; return (u16)(u32)U(HWND, GetDesktopWindow, (void)); }

static u32 InvalidateRect16(struct w16frame *f)
{
    RECT r;
    const char *p = P(f, 2);
    if (p)
        rect_from16(p, &r);
    return (u32)U(BOOL, InvalidateRect, (HWND, const RECT *, BOOL), HW(f, 6), p ? &r : NULL, A(f, 0));
}

static u32 RedrawWindow16(struct w16frame *f)
{
    RECT r;
    const char *p = P(f, 4);
    if (p)
        rect_from16(p, &r);
    return (u32)U(BOOL, RedrawWindow, (HWND, const RECT *, HRGN, UINT), HW(f, 8), p ? &r : NULL,
                  (HRGN)h32(A(f, 2)), A(f, 0));
}

static u32 SetWindowPos16(struct w16frame *f)
{
    HWND after = (HWND)(u32)A(f, 10);
    if ((u16)(u32)after == 0xFFFF)
        after = HWND_TOPMOST;
    else if ((u16)(u32)after == 0xFFFE)
        after = HWND_NOTOPMOST;
    return (u32)U(BOOL, SetWindowPos, (HWND, HWND, int, int, int, int, UINT), HW(f, 12), after, S(f, 8), S(f, 6),
                  S(f, 4), S(f, 2), A(f, 0));
}

/* WINDOWPLACEMENT16: length, flags, showCmd, ptMin, ptMax, rcNormal (words) */
static u32 GetWindowPlacement16(struct w16frame *f)
{
    s16 *o = (s16 *)P(f, 0);
    WINDOWPLACEMENT w;
    w.length = sizeof w;
    if (!o || !U(BOOL, GetWindowPlacement, (HWND, WINDOWPLACEMENT *), HW(f, 4), &w))
        return 0;
    o[0] = 22; o[1] = (s16)w.flags; o[2] = (s16)w.showCmd;
    o[3] = (s16)w.ptMinPosition.x; o[4] = (s16)w.ptMinPosition.y;
    o[5] = (s16)w.ptMaxPosition.x; o[6] = (s16)w.ptMaxPosition.y;
    rect_to16(&w.rcNormalPosition, (char *)(o + 7));
    return 1;
}

static u32 SetWindowPlacement16(struct w16frame *f)
{
    const s16 *o = (const s16 *)P(f, 0);
    if (!o)
        return 0;
    WINDOWPLACEMENT w;
    w.length = sizeof w;
    w.flags = (u16)o[1]; w.showCmd = (u16)o[2];
    w.ptMinPosition.x = o[3]; w.ptMinPosition.y = o[4];
    w.ptMaxPosition.x = o[5]; w.ptMaxPosition.y = o[6];
    rect_from16((const char *)(o + 7), &w.rcNormalPosition);
    return (u32)U(BOOL, SetWindowPlacement, (HWND, const WINDOWPLACEMENT *), HW(f, 4), &w);
}

/* LoadCursor / LoadIcon(inst, name): the system's (inst 0); a 16-bit
 * module's own cursors and icons are not loaded (our choice: the arrow
 * and the default icon) */
static u32 LoadCursor16(struct w16frame *f)
{
    segptr n = D(f, 0);
    LPCSTR name = A(f, 4) || SELOF(n) ? IDC_ARROW : (LPCSTR)(u32)OFFOF(n);
    return h16((u32)U(HCURSOR, LoadCursorA, (HINSTANCE, LPCSTR), NULL, name));
}

static u32 LoadIcon16(struct w16frame *f)
{
    segptr n = D(f, 0);
    LPCSTR name = A(f, 4) || SELOF(n) ? IDI_APPLICATION : (LPCSTR)(u32)OFFOF(n);
    return h16((u32)U(HICON, LoadIconA, (HINSTANCE, LPCSTR), NULL, name));
}

/* SystemParametersInfo(action, uParam, lpvParam, fWinIni): the actions
 * whose lpvParam is a number or a BOOL/int pointer pass through */
static u32 SystemParametersInfo16(struct w16frame *f)
{
    UINT act = A(f, 8), up = A(f, 6), wini = A(f, 0);
    char *pv = P(f, 2);
    if (w16_trace)
        w16_log("SystemParametersInfo %u %u %x", act, up, D(f, 2));
    switch (act) {
    case SPI_SCREENSAVERRUNNING: case SPI_GETSCREENSAVEACTIVE: case SPI_SETSCREENSAVEACTIVE: {
        BOOL b = 0;
        BOOL r = U(BOOL, SystemParametersInfoA, (UINT, UINT, PVOID, UINT), act, up, pv ? &b : NULL, wini);
        if (pv)
            *(u16 *)pv = (u16)b;
        return (u32)r;
    }
    }
    return 1;
}

u32 LoadString16(struct w16frame *f);       /* kernel16.c */

/* ------------------------------------------------------------ strings */

/* wsprintf's formatting with 16-bit arguments read from ap: %[-][#][0]
 * [width][.precision][l]type, types c d i u x X s (s: a far pointer),
 * l for 32-bit numbers; at most 1024 characters (Windows 3.1 SDK) */
static int fmt16(char *out, const char *f, const u8 *ap)
{
    char *o = out, *end = out + 1024;
    while (*f && o < end) {
        if (*f != '%') {
            *o++ = *f++;
            continue;
        }
        f++;
        int left = 0, alt = 0, zero = 0, width = 0, prec = -1, lng = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '#') alt = 1;
            else if (*f == '0') zero = 1;
            else break;
        }
        while (*f >= '0' && *f <= '9')
            width = width * 10 + *f++ - '0';
        if (*f == '.') {
            prec = 0;
            for (f++; *f >= '0' && *f <= '9'; f++)
                prec = prec * 10 + *f - '0';
        }
        if (*f == 'l' || *f == 'L') {
            lng = 1;
            f++;
        }
        char buf[16], *b = buf + sizeof buf;
        const char *str = 0;
        int n = 0, neg = 0;
        char t = *f ? *f++ : 0;
        switch (t) {
        case 'c':
            buf[0] = (char)*(const u16 *)ap;
            ap += 2;
            str = buf;
            n = 1;
            break;
        case 's': {
            const char *q = w16_lin(*(const u32 *)ap);
            ap += 4;
            str = q ? q : "(null)";
            while (str[n] && (prec < 0 || n < prec))
                n++;
            break;
        }
        case 'd': case 'i': case 'u': case 'x': case 'X': {
            u32 v;
            if (lng) {
                v = *(const u32 *)ap;
                ap += 4;
            } else {
                v = *(const u16 *)ap;
                ap += 2;
                if (t == 'd' || t == 'i')
                    v = (u32)(s32)(s16)v;
            }
            if ((t == 'd' || t == 'i') && (s32)v < 0) {
                neg = 1;
                v = (u32)-(s32)v;
            }
            u32 base = t == 'x' || t == 'X' ? 16 : 10;
            const char *dig = t == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            do {
                *--b = dig[v % base];
                v /= base;
            } while (v);
            while (prec > 0 && buf + sizeof buf - b < prec)
                *--b = '0';
            if (alt && base == 16) {
                *--b = t;
                *--b = '0';
            }
            if (neg)
                *--b = '-';
            str = b;
            n = (int)(buf + sizeof buf - b);
            break;
        }
        default:            /* "%%" and anything unknown: the character */
            if (t)
                *o++ = t;
            continue;
        }
        int pad = width > n ? width - n : 0;
        if (!left && zero && (t != 's' && t != 'c')) {
            if (neg && o < end) {
                *o++ = '-';
                str++;
                n--;
            }
            while (pad-- > 0 && o < end)
                *o++ = '0';
        } else if (!left)
            while (pad-- > 0 && o < end)
                *o++ = ' ';
        for (int i = 0; i < n && o < end; i++)
            *o++ = str[i];
        while (left && pad-- > 0 && o < end)
            *o++ = ' ';
    }
    *o = 0;
    return (int)(o - out);
}

static int out16(segptr dst, const char *fmt, const u8 *ap)
{
    char *d = w16_lin(dst), tmp[1028];
    if (!d || !fmt)
        return 0;
    int n = fmt16(tmp, fmt, ap);
    memcpy(d, tmp, (u32)n + 1);
    return n;
}

/* wsprintf(buffer, format, ...): C calling convention, the caller pops */
static u32 wsprintf16(struct w16frame *f) { return (u16)out16(D(f, 0), P(f, 4), f->args + 8); }

/* wvsprintf(buffer, format, arguments) */
static u32 wvsprintf16(struct w16frame *f)
{
    const u8 *ap = w16_lin(D(f, 0));
    return (u16)out16(D(f, 8), P(f, 4), ap ? ap : (const u8 *)"");
}

static u32 lstrcmpi16(struct w16frame *f)
{
    const char *a = P(f, 4), *b = P(f, 0);
    return (u16)(s16)stricmp_(a ? a : "", b ? b : "");
}

/* AnsiNext / AnsiPrev: single-byte character sets only */
static u32 AnsiNext16(struct w16frame *f)
{
    segptr p = D(f, 0);
    const char *s = w16_lin(p);
    return s && *s ? p + 1 : p;
}

static u32 AnsiPrev16(struct w16frame *f)      /* (start, current) */
{
    segptr st = D(f, 4), cur = D(f, 0);
    return OFFOF(cur) > OFFOF(st) ? cur - 1 : cur;
}

/* DefDriverProc(dwDriverId, hDriver, msg, lParam1, lParam2): what an
 * installable driver does not handle itself. DRV_LOAD, DRV_FREE,
 * DRV_ENABLE, DRV_DISABLE, DRV_OPEN and DRV_CLOSE succeed (1),
 * DRV_INSTALL and DRV_REMOVE ask for a restart (DRVCNF_RESTART, 2), the
 * rest answer 0 (docs/cleanroom/mmsystem-drivers.md) */
static u32 DefDriverProc16(struct w16frame *f)
{
    u16 msg = A(f, 8);
    if (w16_trace)
        w16_log("DefDriverProc %x", msg);
    if (msg >= 1 && msg <= 6)
        return 1;
    if (msg == 9 || msg == 10)
        return 2;
    return 0;
}

static u32 GetTickCount16(struct w16frame *f)
{
    (void)f;
    return GetTickCount();
}

static u32 GetDlgItem16(struct w16frame *f)
{
    return h16((u32)U(HWND, GetDlgItem, (HWND, int), HW(f, 2), S(f, 0)));
}

/* (hwnd, id, msg, wParam, lParam) */
static u32 SendDlgItemMessage16(struct w16frame *f)
{
    HWND c = U(HWND, GetDlgItem, (HWND, int), HW(f, 10), S(f, 8));
    return c ? w16_send_from16(f, c, 0) : 0;
}

static u32 EndDialog16(struct w16frame *f) { return (u16)U(BOOL, EndDialog, (HWND, INT_PTR), HW(f, 2), S(f, 0)); }

static u32 GetWindowLong16(struct w16frame *f)
{
    if (S(f, 0) == GWL_WNDPROC) {
        segptr p = w16_proc_of(HW(f, 2));
        return p ? p : w16_proc32_handle((WNDPROC)U(LONG, GetWindowLongA, (HWND, int), HW(f, 2), GWL_WNDPROC));
    }
    return (u32)U(LONG, GetWindowLongA, (HWND, int), HW(f, 2), S(f, 0));
}

static u32 ExitWindows16(struct w16frame *f)
{
    (void)f;
    w16_log("ExitWindows from a 16-bit module: refused");
    return 0;
}

static u32 FindWindow16(struct w16frame *f)    /* (class, title) */
{
    return h16((u32)U(HWND, FindWindowA, (LPCSTR, LPCSTR), P(f, 4), P(f, 0)));
}

static u32 SetDlgItemText16(struct w16frame *f) /* (hwnd, id, text) */
{
    return (u16)U(BOOL, SetDlgItemTextA, (HWND, int, LPCSTR), HW(f, 6), S(f, 4), P(f, 0));
}

/* WinHelp(hwnd, file, command, data): there is no help viewer */
static u32 WinHelp16(struct w16frame *f)
{
    (void)f;
    return 0;
}

static u32 lstrcmp16(struct w16frame *f)
{
    const char *a = P(f, 4), *b = P(f, 0);
    return (u16)(s16)strcmp_(a ? a : "", b ? b : "");
}

/* ------------------------------------------- windows, dialogs, menus */

static u32 InitApp16(struct w16frame *f) { (void)f; return 1; }
static u32 PostQuitMessage16(struct w16frame *f) { U(void *, PostQuitMessage, (int), S(f, 0)); return 0; }
static u32 GetFocus16(struct w16frame *f) { (void)f; return (u16)(u32)U(HWND, GetFocus, (void)); }
static u32 GetActiveWindow16(struct w16frame *f) { (void)f; return (u16)(u32)U(HWND, GetActiveWindow, (void)); }
static u32 GetCapture16(struct w16frame *f) { (void)f; return (u16)(u32)U(HWND, GetCapture, (void)); }
static u32 IsIconic16(struct w16frame *f) { return (u16)U(BOOL, IsIconic, (HWND), HW(f, 0)); }
static u32 IsZoomed16(struct w16frame *f) { return (u16)U(BOOL, IsZoomed, (HWND), HW(f, 0)); }
static u32 IsWindow16(struct w16frame *f) { return A(f, 0) && U(BOOL, IsWindow, (HWND), HW(f, 0)); }
static u32 IsWindowEnabled16(struct w16frame *f) { return (u16)U(BOOL, IsWindowEnabled, (HWND), HW(f, 0)); }
static u32 IsWindowVisible16(struct w16frame *f) { return (u16)U(BOOL, IsWindowVisible, (HWND), HW(f, 0)); }
static u32 BringWindowToTop16(struct w16frame *f) { return (u16)U(BOOL, BringWindowToTop, (HWND), HW(f, 0)); }
static u32 GetParent16(struct w16frame *f) { return (u16)(u32)U(HWND, GetParent, (HWND), HW(f, 0)); }
static u32 UpdateWindow16(struct w16frame *f) { return (u16)U(BOOL, UpdateWindow, (HWND), HW(f, 0)); }
static u32 GetDlgCtrlID16(struct w16frame *f) { return (u16)U(int, GetDlgCtrlID, (HWND), HW(f, 0)); }
static u32 GetLastActivePopup16(struct w16frame *f) { return (u16)(u32)U(HWND, GetLastActivePopup, (HWND), HW(f, 0)); }
static u32 GetTopWindow16(struct w16frame *f) { return (u16)(u32)U(HWND, GetTopWindow, (HWND), HW(f, 0)); }
static u32 GetWindow16(struct w16frame *f) { return (u16)(u32)U(HWND, GetWindow, (HWND, UINT), HW(f, 2), A(f, 0)); }
static u32 FlashWindow16(struct w16frame *f) { return (u16)U(BOOL, FlashWindow, (HWND, BOOL), HW(f, 2), A(f, 0)); }
static u32 MessageBeep16(struct w16frame *f) { return (u16)U(BOOL, MessageBeep, (UINT), A(f, 0)); }
static u32 WaitMessage16(struct w16frame *f)
{
    (void)f;
    int l = w16_lock_drop();
    u32 r = (u16)U(BOOL, WaitMessage, (void));
    w16_lock_take(l);
    return r;
}
static u32 GetSystemMetrics16(struct w16frame *f) { return (u16)U(int, GetSystemMetrics, (int), S(f, 0)); }
static u32 GetSysColor16(struct w16frame *f) { return U(DWORD, GetSysColor, (int), A(f, 0)); }
static u32 GetSysColorBrush16(struct w16frame *f) { return h16((u32)U(HBRUSH, GetSysColorBrush, (int), A(f, 0))); }
static u32 GetDialogBaseUnits16(struct w16frame *f) { (void)f; return (u32)U(LONG, GetDialogBaseUnits, (void)); }
static u32 GetMenuCheckMarkDimensions16(struct w16frame *f) { (void)f; return (u32)U(LONG, GetMenuCheckMarkDimensions, (void)); }
static u32 SetMessageQueue16(struct w16frame *f) { (void)f; return 1; }
static u32 EnableHardwareInput16(struct w16frame *f) { (void)f; return 1; }

/* (hwnd, nCmdShow / flag) */
static u32 GetNextWindow16(struct w16frame *f) { return (u16)(u32)U(HWND, GetWindow, (HWND, UINT), HW(f, 2), A(f, 0)); }

static u32 GetNextDlgTabItem16(struct w16frame *f)     /* (dlg, ctl, previous) */
{
    return (u16)(u32)U(HWND, GetNextDlgTabItem, (HWND, HWND, BOOL), HW(f, 4), HW(f, 2), A(f, 0));
}

static u32 MoveWindow16(struct w16frame *f)   /* (hwnd, x, y, cx, cy, repaint) */
{
    return (u16)U(BOOL, MoveWindow, (HWND, int, int, int, int, BOOL), HW(f, 10), S(f, 8), S(f, 6), S(f, 4), S(f, 2),
                  A(f, 0));
}

static void pt_from16(const void *p, POINT *pt) { pt->x = ((const s16 *)p)[0]; pt->y = ((const s16 *)p)[1]; }
static void pt_to16(const POINT *pt, void *p) { ((s16 *)p)[0] = (s16)pt->x; ((s16 *)p)[1] = (s16)pt->y; }

static u32 GetCursorPos16(struct w16frame *f)
{
    POINT pt;
    void *o = P(f, 0);
    if (!o || !U(BOOL, GetCursorPos, (LPPOINT), &pt))
        return 0;
    pt_to16(&pt, o);
    return 1;
}

static u32 map_point(struct w16frame *f, int to_screen)  /* (hwnd, POINT16 FAR *) */
{
    void *o = P(f, 0);
    POINT pt;
    if (!o)
        return 0;
    pt_from16(o, &pt);
    if (to_screen)
        U(BOOL, ClientToScreen, (HWND, LPPOINT), HW(f, 4), &pt);
    else
        U(BOOL, ScreenToClient, (HWND, LPPOINT), HW(f, 4), &pt);
    pt_to16(&pt, o);
    return 1;
}
static u32 ClientToScreen16(struct w16frame *f) { return map_point(f, 1); }
static u32 ScreenToClient16(struct w16frame *f) { return map_point(f, 0); }

static u32 get_rect(struct w16frame *f, int client)     /* (hwnd, RECT16 FAR *) */
{
    RECT r = { 0, 0, 0, 0 };
    void *o = P(f, 0);
    BOOL ok = client ? U(BOOL, GetClientRect, (HWND, LPRECT), HW(f, 4), &r)
                     : U(BOOL, GetWindowRect, (HWND, LPRECT), HW(f, 4), &r);
    if (o)
        rect_to16(&r, o);
    return (u16)ok;
}
static u32 GetWindowRect16(struct w16frame *f) { return get_rect(f, 0); }
static u32 GetClientRect16(struct w16frame *f) { return get_rect(f, 1); }

static u32 ValidateRect16(struct w16frame *f)
{
    RECT r;
    void *o = P(f, 0);
    if (o)
        rect_from16(o, &r);
    return (u16)U(BOOL, ValidateRect, (HWND, const RECT *), HW(f, 4), o ? &r : NULL);
}

static u32 AdjustWindowRect16(struct w16frame *f)      /* (rect, style, menu) */
{
    RECT r;
    void *o = P(f, 6);
    if (!o)
        return 0;
    rect_from16(o, &r);
    BOOL ok = U(BOOL, AdjustWindowRect, (LPRECT, DWORD, BOOL), &r, D(f, 2), A(f, 0));
    rect_to16(&r, o);
    return (u16)ok;
}

static u32 SetRect16(struct w16frame *f)       /* (rect, l, t, r, b) */
{
    s16 *o = (s16 *)P(f, 8);
    if (!o)
        return 0;
    o[0] = (s16)S(f, 6); o[1] = (s16)S(f, 4); o[2] = (s16)S(f, 2); o[3] = (s16)S(f, 0);
    return 1;
}

static u32 PtInRect16(struct w16frame *f)      /* (rect, POINT16 as a long) */
{
    const s16 *r = (const s16 *)P(f, 4);
    s16 x = (s16)A(f, 0), y = (s16)A(f, 2);
    return r && x >= r[0] && x < r[2] && y >= r[1] && y < r[3];
}

static u32 EqualRect16(struct w16frame *f)
{
    const u16 *a = (const u16 *)P(f, 4), *b = (const u16 *)P(f, 0);
    return a && b && a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

static u32 GetWindowText16(struct w16frame *f) /* (hwnd, buffer, size) */
{
    char *b = P(f, 2);
    return b ? (u16)U(int, GetWindowTextA, (HWND, LPSTR, int), HW(f, 6), b, A(f, 0)) : 0;
}

static u32 SetWindowText16(struct w16frame *f) { return (u16)U(BOOL, SetWindowTextA, (HWND, LPCSTR), HW(f, 4), P(f, 0)); }

static u32 GetClassName16(struct w16frame *f)  /* (hwnd, buffer, size) */
{
    char *b = P(f, 2);
    return b ? (u16)U(int, GetClassNameA, (HWND, LPSTR, int), HW(f, 6), b, A(f, 0)) : 0;
}

/* GetWindowWord(hwnd, index): GWW_HINSTANCE gives the calling module's
 * instance (its data segment), as our windows belong to the process */
static u32 GetWindowWord16(struct w16frame *f)
{
    int idx = S(f, 0);
    switch (idx) {
    case -6: return (u16)f->ds;                                   /* GWW_HINSTANCE */
    case -8: return (u16)(u32)U(HWND, GetParent, (HWND), HW(f, 2)); /* GWW_HWNDPARENT */
    case -12: return (u16)U(int, GetDlgCtrlID, (HWND), HW(f, 2));    /* GWW_ID */
    }
    return (u16)U(WORD, GetWindowWord, (HWND, int), HW(f, 2), idx);
}

/* SetClassWord(hwnd, index, value): the GCW_ indexes are GCL_'s; the
 * handles (brush, cursor, icon) are 16-bit ones */
static u32 SetClassWord16(struct w16frame *f)
{
    int idx = S(f, 2);
    u32 v = A(f, 0);
    if (idx == -10 || idx == -12 || idx == -14)     /* background, cursor, icon */
        v = h32((u16)v);
    return (u16)U(DWORD, SetClassLongA, (HWND, int, LONG), HW(f, 4), idx, (LONG)v);
}

/* PostAppMessage(task, msg, wParam, lParam): our tasks are threads of
 * this process; the message goes to the current thread's queue */
static u32 PostAppMessage16(struct w16frame *f)
{
    return (u16)U(BOOL, PostThreadMessageA, (DWORD, UINT, WPARAM, LPARAM), GetCurrentThreadId(), A(f, 6), A(f, 4),
                  (LPARAM)D(f, 0));
}

/* BeginPaint(hwnd, PAINTSTRUCT16 FAR *): hdc, fErase, rcPaint, fRestore,
 * fIncUpdate, 16 reserved bytes; the 32-bit one waits for EndPaint */
#define NPAINT 8
static struct { HWND h; PAINTSTRUCT ps; } paints[NPAINT];

static u32 BeginPaint16(struct w16frame *f)
{
    HWND h = HW(f, 4);
    u8 *o = (u8 *)P(f, 0);
    int i = 0;
    while (i < NPAINT && paints[i].h && paints[i].h != h)
        i++;
    if (i == NPAINT) {
        w16_log("BeginPaint: too many at once");
        return 0;
    }
    paints[i].h = h;
    HDC dc = U(HDC, BeginPaint, (HWND, LPPAINTSTRUCT), h, &paints[i].ps);
    u16 d = h16((u32)dc);
    if (o) {
        memset(o, 0, 32);
        *(u16 *)o = d;
        *(u16 *)(o + 2) = (u16)paints[i].ps.fErase;
        rect_to16(&paints[i].ps.rcPaint, o + 4);
    }
    return d;
}

static u32 EndPaint16(struct w16frame *f)
{
    HWND h = HW(f, 4);
    for (int i = 0; i < NPAINT; i++)
        if (paints[i].h == h) {
            h16_drop((u32)paints[i].ps.hdc);
            U(BOOL, EndPaint, (HWND, const PAINTSTRUCT *), h, &paints[i].ps);
            paints[i].h = 0;
        }
    return 1;
}

static u32 FillRect16(struct w16frame *f)      /* (hdc, rect, brush or COLOR_ + 1) */
{
    RECT r;
    void *o = P(f, 2);
    if (!o)
        return 0;
    rect_from16(o, &r);
    return (u16)U(int, FillRect, (HDC, const RECT *, HBRUSH), (HDC)h32(A(f, 6)), &r, (HBRUSH)h32(A(f, 0)));
}

static u32 DrawText16(struct w16frame *f)      /* (hdc, text, count, rect, format) */
{
    RECT r;
    void *o = P(f, 2);
    if (!o)
        return 0;
    rect_from16(o, &r);
    int n = U(int, DrawTextA, (HDC, LPCSTR, int, LPRECT, UINT), (HDC)h32(A(f, 12)), P(f, 8), S(f, 6), &r, A(f, 0));
    rect_to16(&r, o);
    return (u16)n;
}

static u32 DrawIcon16(struct w16frame *f)      /* (hdc, x, y, icon) */
{
    return (u16)U(BOOL, DrawIcon, (HDC, int, int, HICON), (HDC)h32(A(f, 6)), S(f, 4), S(f, 2), (HICON)h32(A(f, 0)));
}

/* dialog items */
static u32 GetDlgItemText16(struct w16frame *f)    /* (dlg, id, buffer, size) */
{
    char *b = P(f, 2);
    return b ? (u16)U(UINT, GetDlgItemTextA, (HWND, int, LPSTR, int), HW(f, 8), S(f, 6), b, A(f, 0)) : 0;
}

static u32 SetDlgItemInt16(struct w16frame *f)     /* (dlg, id, value, signed) */
{
    int v = A(f, 0) ? (int)(s16)A(f, 2) : (int)A(f, 2);
    return (u16)U(BOOL, SetDlgItemInt, (HWND, int, UINT, BOOL), HW(f, 6), S(f, 4), (UINT)v, A(f, 0));
}

static u32 GetDlgItemInt16(struct w16frame *f)     /* (dlg, id, BOOL16 FAR *ok, signed) */
{
    BOOL ok = FALSE;
    UINT v = U(UINT, GetDlgItemInt, (HWND, int, BOOL *, BOOL), HW(f, 8), S(f, 6), &ok, A(f, 0));
    /* Win16: the value must fit in 16 bits */
    if (ok && (A(f, 0) ? ((int)v < -32768 || (int)v > 32767) : v > 0xFFFF))
        ok = FALSE;
    u16 *o = (u16 *)P(f, 2);
    if (o)
        *o = (u16)ok;
    return ok ? (u16)v : 0;
}

static u32 CheckDlgButton16(struct w16frame *f)    /* (dlg, id, state) */
{
    return (u16)U(BOOL, CheckDlgButton, (HWND, int, UINT), HW(f, 4), S(f, 2), A(f, 0));
}

static u32 IsDlgButtonChecked16(struct w16frame *f)
{
    return (u16)U(UINT, IsDlgButtonChecked, (HWND, int), HW(f, 2), S(f, 0));
}

static u32 CheckRadioButton16(struct w16frame *f)  /* (dlg, first, last, check) */
{
    return (u16)U(BOOL, CheckRadioButton, (HWND, int, int, int), HW(f, 6), S(f, 4), S(f, 2), S(f, 0));
}

/* scroll bars */
static u32 SetScrollPos16(struct w16frame *f)      /* (hwnd, bar, pos, redraw) */
{
    return (u16)U(int, SetScrollPos, (HWND, int, int, BOOL), HW(f, 6), S(f, 4), S(f, 2), A(f, 0));
}

static u32 GetScrollPos16(struct w16frame *f) { return (u16)U(int, GetScrollPos, (HWND, int), HW(f, 2), S(f, 0)); }

static u32 SetScrollRange16(struct w16frame *f)    /* (hwnd, bar, min, max, redraw) */
{
    U(BOOL, SetScrollRange, (HWND, int, int, int, BOOL), HW(f, 8), S(f, 6), S(f, 4), S(f, 2), A(f, 0));
    return 0;
}

static u32 ShowScrollBar16(struct w16frame *f)     /* (hwnd, bar, show) */
{
    U(BOOL, ShowScrollBar, (HWND, int, BOOL), HW(f, 4), S(f, 2), A(f, 0));
    return 0;
}

/* menus: our HMENUs may not fit in 16 bits, so they use the handle table */
#define HM(f, o) ((HMENU)h32(A(f, o)))
static u32 GetMenu16(struct w16frame *f) { return h16((u32)U(HMENU, GetMenu, (HWND), HW(f, 0))); }
static u32 GetSystemMenu16(struct w16frame *f) { return h16((u32)U(HMENU, GetSystemMenu, (HWND, BOOL), HW(f, 2), A(f, 0))); }
static u32 GetSubMenu16(struct w16frame *f) { return h16((u32)U(HMENU, GetSubMenu, (HMENU, int), HM(f, 2), S(f, 0))); }
static u32 GetMenuItemCount16(struct w16frame *f) { return (u16)U(int, GetMenuItemCount, (HMENU), HM(f, 0)); }
static u32 GetMenuItemID16(struct w16frame *f) { return (u16)U(UINT, GetMenuItemID, (HMENU, int), HM(f, 2), S(f, 0)); }

static u32 DestroyMenu16(struct w16frame *f)
{
    HMENU m = HM(f, 0);
    h16_drop((u32)m);
    return (u16)U(BOOL, DestroyMenu, (HMENU), m);
}

static u32 CheckMenuItem16(struct w16frame *f)     /* (menu, item, flags) */
{
    return (u16)U(DWORD, CheckMenuItem, (HMENU, UINT, UINT), HM(f, 4), A(f, 2), A(f, 0));
}

static u32 EnableMenuItem16(struct w16frame *f)
{
    return (u16)U(BOOL, EnableMenuItem, (HMENU, UINT, UINT), HM(f, 4), A(f, 2), A(f, 0));
}

static u32 DeleteMenu16(struct w16frame *f)
{
    return (u16)U(BOOL, DeleteMenu, (HMENU, UINT, UINT), HM(f, 4), A(f, 2), A(f, 0));
}

/* the item of InsertMenu, AppendMenu, ModifyMenu: a string unless
 * MF_BITMAP (4) or MF_OWNERDRAW (100h); MF_POPUP (10h) items name a menu */
static void menu_item(u16 flags, u16 id16, segptr item, UINT_PTR *id, LPCSTR *s)
{
    *id = flags & MF_POPUP ? (UINT_PTR)h32(id16) : id16;
    if (flags & MF_BITMAP)
        *s = (LPCSTR)h32((u16)item);
    else if (flags & MF_OWNERDRAW)
        *s = (LPCSTR)item;
    else
        *s = (LPCSTR)w16_lin(item);
}

static u32 AppendMenu16(struct w16frame *f)        /* (menu, flags, id, item) */
{
    UINT_PTR id;
    LPCSTR s;
    menu_item(A(f, 6), A(f, 4), D(f, 0), &id, &s);
    return (u16)U(BOOL, AppendMenuA, (HMENU, UINT, UINT_PTR, LPCSTR), HM(f, 8), A(f, 6), id, s);
}

static u32 InsertMenu16(struct w16frame *f)        /* (menu, position, flags, id, item) */
{
    UINT_PTR id;
    LPCSTR s;
    menu_item(A(f, 6), A(f, 4), D(f, 0), &id, &s);
    return (u16)U(BOOL, InsertMenuA, (HMENU, UINT, UINT, UINT_PTR, LPCSTR), HM(f, 10), A(f, 8), A(f, 6), id, s);
}

static u32 ModifyMenu16(struct w16frame *f)
{
    UINT_PTR id;
    LPCSTR s;
    menu_item(A(f, 6), A(f, 4), D(f, 0), &id, &s);
    return (u16)U(BOOL, ModifyMenuA, (HMENU, UINT, UINT, UINT_PTR, LPCSTR), HM(f, 10), A(f, 8), A(f, 6), id, s);
}

static u32 SetMenuItemBitmaps16(struct w16frame *f)    /* (menu, position, flags, unchecked, checked) */
{
    return (u16)U(BOOL, SetMenuItemBitmaps, (HMENU, UINT, UINT, HBITMAP, HBITMAP), HM(f, 8), A(f, 6), A(f, 4),
                  (HBITMAP)h32(A(f, 2)), (HBITMAP)h32(A(f, 0)));
}

/* atoms */
static u32 GlobalAddAtom16(struct w16frame *f) { return (u16)GlobalAddAtomA(P(f, 0)); }
static u32 GlobalDeleteAtom16(struct w16frame *f) { return (u16)GlobalDeleteAtom(A(f, 0)); }
static u32 GlobalGetAtomName16(struct w16frame *f) /* (atom, buffer, size) */
{
    char *b = P(f, 2);
    return b ? (u16)GlobalGetAtomNameA(A(f, 6), b, S(f, 0)) : 0;
}

static u32 UnregisterClass16(struct w16frame *f)   /* (name, instance) */
{
    segptr n = D(f, 2);
    char cn[64];
    const char *name = SELOF(n) ? (const char *)w16_lin(n) : (const char *)(u32)OFFOF(n);
    if (SELOF(n))
        strncpy_(cn, name, sizeof cn);
    else
        snprintf_(cn, sizeof cn, "#%u", OFFOF(n));
    w16_class_forget(cn);
    return (u16)U(BOOL, UnregisterClassA, (LPCSTR, HINSTANCE), name, GetModuleHandleA(NULL));
}

/* AnsiUpper / AnsiLower(string or character): a string is changed in
 * place and returned, a character (selector 0) comes back changed */
static u32 ansi_case(struct w16frame *f, int upper)
{
    segptr p = D(f, 0);
    if (!SELOF(p)) {
        char c[2] = { (char)OFFOF(p), 0 };
        if (upper)
            U(LPSTR, CharUpperA, (LPSTR), c);
        else
            U(LPSTR, CharLowerA, (LPSTR), c);
        return (u8)c[0];
    }
    char *s = (char *)w16_lin(p);
    if (s) {
        if (upper)
            U(LPSTR, CharUpperA, (LPSTR), s);
        else
            U(LPSTR, CharLowerA, (LPSTR), s);
    }
    return p;
}
static u32 AnsiUpper16(struct w16frame *f) { return ansi_case(f, 1); }
static u32 AnsiLower16(struct w16frame *f) { return ansi_case(f, 0); }

/* LoadBitmap(instance, name): instance 0 asks for a system bitmap (OBM_);
 * else the module's RT_BITMAP resource, a packed DIB as in Win32 */
static u32 LoadBitmap16(struct w16frame *f)
{
    u16 inst = A(f, 4);
    segptr nm = D(f, 0);
    if (!inst)
        return h16((u32)U(HBITMAP, LoadBitmapA, (HINSTANCE, LPCSTR), NULL,
                          SELOF(nm) ? (LPCSTR)w16_lin(nm) : (LPCSTR)(u32)OFFOF(nm)));
    struct w16mod *m = w16_by_handle(inst);
    if (!m)
        m = w16_by_sel(inst);
    u32 off, len;
    if (!m || !w16_resource(m, 2, nm, &off, &len) || len < sizeof(BITMAPINFOHEADER))
        return 0;
    const BITMAPINFO *bi = (const BITMAPINFO *)(m->image + off);
    u32 ncol = bi->bmiHeader.biClrUsed ? bi->bmiHeader.biClrUsed
               : bi->bmiHeader.biBitCount <= 8 ? 1u << bi->bmiHeader.biBitCount : 0;
    const u8 *bits = (const u8 *)bi + bi->bmiHeader.biSize + ncol * 4;
    HDC dc = U(HDC, GetDC, (HWND), NULL);
    HBITMAP b = G(HBITMAP, CreateDIBitmap, (HDC, const BITMAPINFOHEADER *, DWORD, const void *, const BITMAPINFO *, UINT),
                  dc, &bi->bmiHeader, CBM_INIT, bits, bi, DIB_RGB_COLORS);
    U(int, ReleaseDC, (HWND, HDC), NULL, dc);
    return h16((u32)b);
}

static u32 SelectPalette16(struct w16frame *f)     /* (hdc, palette, background) */
{
    return h16((u32)G(HPALETTE, SelectPalette, (HDC, HPALETTE, BOOL), (HDC)h32(A(f, 4)), (HPALETTE)h32(A(f, 2)),
                      A(f, 0)));
}

static u32 RealizePalette16(struct w16frame *f) { return (u16)G(UINT, RealizePalette, (HDC), (HDC)h32(A(f, 0))); }


/* ------------------------------------------------------ rectangles (RECT16) */

/* the rectangle functions on RECT16s, through USER32's on RECTs */
static u32 SetRectEmpty16(struct w16frame *f)
{
    s16 *o = (s16 *)P(f, 0);
    if (o)
        o[0] = o[1] = o[2] = o[3] = 0;
    return 1;
}

static u32 CopyRect16(struct w16frame *f)       /* (dst, src) */
{
    s16 *d = (s16 *)P(f, 4);
    const s16 *r = (const s16 *)P(f, 0);
    if (!d || !r)
        return 0;
    memcpy(d, r, 8);
    return 1;
}

static u32 IsRectEmpty16(struct w16frame *f)
{
    const s16 *r = (const s16 *)P(f, 0);
    return !r || r[2] <= r[0] || r[3] <= r[1];
}

static u32 OffsetRect16(struct w16frame *f)     /* (rect, dx, dy) */
{
    s16 *r = (s16 *)P(f, 4);
    if (!r)
        return 0;
    r[0] = (s16)(r[0] + S(f, 2)); r[2] = (s16)(r[2] + S(f, 2));
    r[1] = (s16)(r[1] + S(f, 0)); r[3] = (s16)(r[3] + S(f, 0));
    return 1;
}

static u32 InflateRect16(struct w16frame *f)    /* (rect, dx, dy) */
{
    s16 *r = (s16 *)P(f, 4);
    if (!r)
        return 0;
    r[0] = (s16)(r[0] - S(f, 2)); r[2] = (s16)(r[2] + S(f, 2));
    r[1] = (s16)(r[1] - S(f, 0)); r[3] = (s16)(r[3] + S(f, 0));
    return 1;
}

/* IntersectRect, UnionRect, SubtractRect: (dst, a, b) */
static u32 rect_op(struct w16frame *f, int op)
{
    void *d = P(f, 8), *pa = P(f, 4), *pb = P(f, 0);
    RECT a, b, o;
    if (!d || !pa || !pb)
        return 0;
    rect_from16(pa, &a);
    rect_from16(pb, &b);
    BOOL r = op == 0 ? U(BOOL, IntersectRect, (LPRECT, const RECT *, const RECT *), &o, &a, &b)
           : op == 1 ? U(BOOL, UnionRect, (LPRECT, const RECT *, const RECT *), &o, &a, &b)
                     : U(BOOL, SubtractRect, (LPRECT, const RECT *, const RECT *), &o, &a, &b);
    rect_to16(&o, d);
    return (u16)r;
}
static u32 IntersectRect16(struct w16frame *f) { return rect_op(f, 0); }
static u32 UnionRect16(struct w16frame *f) { return rect_op(f, 1); }
static u32 SubtractRect16(struct w16frame *f) { return rect_op(f, 2); }

static u32 FrameRect16(struct w16frame *f)      /* (hdc, rect, brush) */
{
    RECT r;
    void *o = P(f, 2);
    if (!o)
        return 0;
    rect_from16(o, &r);
    return (u16)U(int, FrameRect, (HDC, const RECT *, HBRUSH), (HDC)h32(A(f, 6)), &r, (HBRUSH)h32(A(f, 0)));
}

static u32 InvertRect16(struct w16frame *f)     /* (hdc, rect) */
{
    RECT r;
    void *o = P(f, 0);
    if (!o)
        return 0;
    rect_from16(o, &r);
    U(BOOL, InvertRect, (HDC, const RECT *), (HDC)h32(A(f, 4)), &r);
    return 0;
}

static u32 DrawFocusRect16(struct w16frame *f)  /* (hdc, rect) */
{
    RECT r;
    void *o = P(f, 0);
    if (!o)
        return 0;
    rect_from16(o, &r);
    U(BOOL, DrawFocusRect, (HDC, const RECT *), (HDC)h32(A(f, 4)), &r);
    return 0;
}

/* MapWindowPoints(from, to, POINT16 *, count) */
static u32 MapWindowPoints16(struct w16frame *f)
{
    s16 *p = (s16 *)P(f, 2);
    int n = S(f, 0);
    POINT q;
    q.x = q.y = 0;
    U(int, MapWindowPoints, (HWND, HWND, LPPOINT, UINT), HW(f, 8), HW(f, 6), &q, 1);
    for (int i = 0; p && i < n; i++) {
        p[2 * i] = (s16)(p[2 * i] + q.x);
        p[2 * i + 1] = (s16)(p[2 * i + 1] + q.y);
    }
    return (u16)q.x | (u32)(u16)q.y << 16;
}

/* -------------------------------------------------- windows, misc */

static u32 GetWindowTextLength16(struct w16frame *f)
{
    return (u16)U(int, GetWindowTextLengthA, (HWND), HW(f, 0));
}

static u32 SetWindowWord16(struct w16frame *f)  /* (hwnd, index, value) */
{
    int idx = S(f, 2);
    u16 v = A(f, 0);
    if (idx == -8)                  /* GWW_HWNDPARENT: the owner */
        return (u16)U(LONG, SetWindowLongA, (HWND, int, LONG), HW(f, 4), GWL_HWNDPARENT, v);
    if (idx == -12)                 /* GWW_ID */
        return (u16)U(LONG, SetWindowLongA, (HWND, int, LONG), HW(f, 4), GWL_ID, v);
    if (idx == -6)                  /* GWW_HINSTANCE: a 16-bit instance means nothing to USER32 */
        return (u16)f->ds;
    return (u16)U(WORD, SetWindowWord, (HWND, int, WORD), HW(f, 4), idx, v);
}

static u32 DestroyIcon16(struct w16frame *f)
{
    HICON h = (HICON)h32(A(f, 0));
    BOOL r = U(BOOL, DestroyIcon, (HICON), h);
    if (r)
        h16_drop((u32)h);
    return (u16)r;
}

static u32 DestroyCursor16(struct w16frame *f)
{
    HCURSOR h = (HCURSOR)h32(A(f, 0));
    BOOL r = U(BOOL, DestroyCursor, (HCURSOR), h);
    if (r)
        h16_drop((u32)h);
    return (u16)r;
}

static u32 SetCapture16(struct w16frame *f) { return (u16)(u32)U(HWND, SetCapture, (HWND), HW(f, 0)); }
static u32 ReleaseCapture16(struct w16frame *f) { (void)f; U(BOOL, ReleaseCapture, (void)); return 0; }
static u32 GetWindowDC16(struct w16frame *f) { return h16((u32)U(HDC, GetWindowDC, (HWND), HW(f, 0))); }

/* properties: the name is a string or an atom (selector 0) */
static LPCSTR prop_name(segptr p) { return SELOF(p) ? (LPCSTR)w16_lin(p) : (LPCSTR)(u32)OFFOF(p); }
static u32 GetProp16(struct w16frame *f)        /* (hwnd, name) */
{
    return (u16)(u32)U(HANDLE, GetPropA, (HWND, LPCSTR), HW(f, 4), prop_name(D(f, 0)));
}
static u32 SetProp16(struct w16frame *f)        /* (hwnd, name, handle) */
{
    return (u16)U(BOOL, SetPropA, (HWND, LPCSTR, HANDLE), HW(f, 6), prop_name(D(f, 2)), (HANDLE)(u32)A(f, 0));
}
static u32 RemoveProp16(struct w16frame *f)     /* (hwnd, name) */
{
    return (u16)(u32)U(HANDLE, RemovePropA, (HWND, LPCSTR), HW(f, 4), prop_name(D(f, 0)));
}

/* IsCharAlpha and the like: a character of the ANSI code page */
static u32 IsCharAlpha16(struct w16frame *f) { return (u16)U(BOOL, IsCharAlphaA, (CHAR), (CHAR)A(f, 0)); }
static u32 IsCharAlphaNumeric16(struct w16frame *f)
{
    return (u16)U(BOOL, IsCharAlphaNumericA, (CHAR), (CHAR)A(f, 0));
}
static u32 IsCharUpper16(struct w16frame *f) { return (u16)U(BOOL, IsCharUpperA, (CHAR), (CHAR)A(f, 0)); }
static u32 IsCharLower16(struct w16frame *f) { return (u16)U(BOOL, IsCharLowerA, (CHAR), (CHAR)A(f, 0)); }

/* DefHookProc(code, wParam, lParam, HHOOK FAR *): the Windows 3.0 way of
 * passing a hook on */
static u32 DefHookProc16(struct w16frame *f)
{
    return (u32)U(LRESULT, CallNextHookEx, (HHOOK, int, WPARAM, LPARAM), NULL, S(f, 10), A(f, 8), (LPARAM)D(f, 4));
}

/* ExitWindowsExec(program, parameters): Windows 98 leaves Windows, runs
 * the (DOS) program and starts Windows again, so the caller is gone. Here
 * the program runs in a DOS window while the caller waits, then the
 * caller's process ends as it would have; FALSE if it cannot start. */
static u32 ExitWindowsExec16(struct w16frame *f)
{
    const char *exe = P(f, 4), *par = P(f, 0);
    char cmd[300];
    if (!exe || !*exe)
        return 0;
    int n = 0;
    for (const char *s = exe; *s && n < 200; s++)
        cmd[n++] = *s;
    if (par && *par) {
        cmd[n++] = ' ';
        for (const char *s = par; *s && n < (int)sizeof cmd - 1; s++)
            cmd[n++] = *s;
    }
    cmd[n] = 0;
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    w16_log("ExitWindowsExec(%s): runs it, then the caller ends", cmd);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return 0;
    int k = w16_lock_drop();
    WaitForSingleObject(pi.hProcess, INFINITE);
    w16_lock_take(k);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    ExitProcess(0);
}

/* ------------------------------------------------ installable drivers */

/* OpenDriver, SendDriverMessage, CloseDriver: 16-bit installable drivers
 * (.DRV with a DriverProc) that a 16-bit module opens, as Windows 98's
 * USER does: the name is a key of SYSTEM.INI's section (default
 * [drivers]) or a file; the first open of a module sends DRV_LOAD and
 * DRV_ENABLE, every open DRV_OPEN (its answer is the instance's id), the
 * last close DRV_DISABLE and DRV_FREE.
 * Specification: docs/cleanroom/mmsystem-drivers.md. */
#define NDRV 32
static struct { struct w16mod *m; segptr proc; u32 id; } drvs[NDRV];
#define HDRV16(i) ((u16)(0x4000 + (i)))     /* our choice */

static u32 drv_call(int i, u16 msg, u32 l1, u32 l2)
{
    u16 a[8] = { (u16)(drvs[i].id >> 16), (u16)drvs[i].id, HDRV16(i), msg, (u16)(l1 >> 16), (u16)l1,
                 (u16)(l2 >> 16), (u16)l2 };
    return call16(drvs[i].proc, a, 8);
}

static int drv_of(u16 h)
{
    int i = h - 0x4000;
    return i >= 0 && i < NDRV && drvs[i].m ? i : -1;
}

static int drv_users(struct w16mod *m)
{
    int n = 0;
    for (int i = 0; i < NDRV; i++)
        n += drvs[i].m == m;
    return n;
}

/* the driver in file, sent DRV_LOAD and DRV_ENABLE if it is new: its place
 * in drvs or -1 */
static int drv_load(const char *file, u16 cs, int *first)
{
    int i;
    for (i = 0; i < NDRV && drvs[i].m; i++)
        ;
    if (i == NDRV)
        return -1;
    u32 loads = w16_loads;
    struct w16mod *m = w16_load_lib(file, cs);
    int fresh = w16_loads != loads;             /* not one loaded before */
    segptr proc = m ? w16_proc_name(m, "DriverProc") : 0;
    if (w16_trace)
        w16_log("driver %s %s", file, proc ? "" : "(no DriverProc)");
    if (!proc)
        return -1;
    *first = !drv_users(m);
    drvs[i].m = m;
    drvs[i].proc = proc;
    drvs[i].id = 0;
    if (*first) {
        if (!drv_call(i, 1, 0, 0)) {            /* DRV_LOAD */
            drvs[i].m = 0;
            if (fresh)          /* GetModuleHandle must not find it */
                w16_unload_dll(m);
            return -1;
        }
        drv_call(i, 2, 0, 0);                   /* DRV_ENABLE */
    }
    return i;
}

/* open the driver in file: its HDRVR or 0 */
static u16 drv_open(const char *file, const char *args, u32 l2, u16 cs)
{
    int first, i = drv_load(file, cs, &first);
    if (i < 0)
        return 0;
    u16 asel = args && *args ? w16_sel_new((u32)args, (u32)strlen(args), 0) : 0;
    u32 id = drv_call(i, 3, asel ? SEGPTR(asel, 0) : 0, l2);    /* DRV_OPEN */
    if (asel)
        w16_sel_free(asel);
    if (!id) {
        if (first) {
            drv_call(i, 5, 0, 0);
            drv_call(i, 6, 0, 0);
        }
        drvs[i].m = 0;
        return 0;
    }
    drvs[i].id = id;
    return HDRV16(i);
}

static u32 OpenDriver16(struct w16frame *f)     /* (name, section, lParam) */
{
    const char *name = P(f, 8), *sect = P(f, 4);
    char file[128], *args = 0;
    if (!name)
        return 0;
    if (!GetPrivateProfileStringA(sect && *sect ? sect : "drivers", name, "", file, sizeof file, "system.ini"))
        lstrcpynA(file, name, sizeof file);
    for (char *p = file; *p; p++)
        if (*p == ' ') {
            *p = 0;
            args = p + 1;
            break;
        }
    return drv_open(file, args, D(f, 0), f->cs);
}

/* a driver of [boot] drivers=: loaded and enabled, not opened, as in
 * Windows 98 SE; who opens it later sends it DRV_OPEN only */
int w16_boot_driver(const char *name)
{
    char file[128];
    if (!GetPrivateProfileStringA("drivers", name, "", file, sizeof file, "system.ini"))
        lstrcpynA(file, name, sizeof file);
    w16_lock();
    int first, i = drv_load(file, 0, &first);
    w16_unlock();
    return i >= 0;
}

static u32 SendDriverMessage16(struct w16frame *f)  /* (hdrv, msg, l1, l2) */
{
    int i = drv_of(A(f, 10));
    return i < 0 ? 0 : drv_call(i, A(f, 8), D(f, 4), D(f, 0));
}

static u32 CloseDriver16(struct w16frame *f)    /* (hdrv, l1, l2) */
{
    int i = drv_of(A(f, 8));
    if (i < 0)
        return 0;
    u32 r = drv_call(i, 4, D(f, 4), D(f, 0));   /* DRV_CLOSE */
    struct w16mod *m = drvs[i].m;
    if (drv_users(m) == 1) {
        drv_call(i, 5, 0, 0);                   /* DRV_DISABLE */
        drv_call(i, 6, 0, 0);                   /* DRV_FREE */
    }
    drvs[i].m = 0;
    return (u16)r;
}

static u32 GetDriverModuleHandle16(struct w16frame *f)
{
    int i = drv_of(A(f, 0));
    return i < 0 ? 0 : w16_mod_handle(drvs[i].m);
}

static const struct w16entry user_e[] = {
    { 73, 4, "SetRectEmpty", SetRectEmpty16, 0 },
    { 74, 8, "CopyRect", CopyRect16, 0 },
    { 75, 4, "IsRectEmpty", IsRectEmpty16, 0 },
    { 77, 8, "OffsetRect", OffsetRect16, 0 },
    { 78, 8, "InflateRect", InflateRect16, 0 },
    { 79, 12, "IntersectRect", IntersectRect16, 0 },
    { 80, 12, "UnionRect", UnionRect16, 0 },
    { 272, 2, "IsZoomed", IsZoomed16, 0 },
    { 373, 12, "SubtractRect", SubtractRect16, 0 },
    { 82, 6, "InvertRect", InvertRect16, 0 },
    { 83, 8, "FrameRect", FrameRect16, 0 },
    { 466, 6, "DrawFocusRect", DrawFocusRect16, 0 },
    { 258, 10, "MapWindowPoints", MapWindowPoints16, 0 },
    { 38, 2, "GetWindowTextLength", GetWindowTextLength16, 0 },
    { 134, 6, "SetWindowWord", SetWindowWord16, 0 },
    { 457, 2, "DestroyIcon", DestroyIcon16, 0 },
    { 458, 2, "DestroyCursor", DestroyCursor16, 0 },
    { 18, 2, "SetCapture", SetCapture16, 0 },
    { 19, 0, "ReleaseCapture", ReleaseCapture16, 0 },
    { 67, 2, "GetWindowDC", GetWindowDC16, 0 },
    { 24, 6, "RemoveProp", RemoveProp16, 0 },
    { 25, 6, "GetProp", GetProp16, 0 },
    { 26, 8, "SetProp", SetProp16, 0 },
    { 433, 2, "IsCharAlpha", IsCharAlpha16, 0 },
    { 434, 2, "IsCharAlphaNumeric", IsCharAlphaNumeric16, 0 },
    { 435, 2, "IsCharUpper", IsCharUpper16, 0 },
    { 436, 2, "IsCharLower", IsCharLower16, 0 },
    { 235, 12, "DefHookProc", DefHookProc16, 0 },
    { 246, 8, "ExitWindowsExec", ExitWindowsExec16, 0 },
    { 251, 12, "SendDriverMessage", SendDriverMessage16, 0 },
    { 252, 12, "OpenDriver", OpenDriver16, 0 },
    { 253, 10, "CloseDriver", CloseDriver16, 0 },
    { 254, 2, "GetDriverModuleHandle", GetDriverModuleHandle16, 0 },
    { 5, 2, "InitApp", InitApp16, 0 },
    { 6, 2, "PostQuitMessage", PostQuitMessage16, 0 },
    { 15, 0, "GetCurrentTime", GetTickCount16, 0 },
    { 17, 4, "GetCursorPos", GetCursorPos16, 0 },
    { 23, 0, "GetFocus", GetFocus16, 0 },
    { 28, 6, "ClientToScreen", ClientToScreen16, 0 },
    { 29, 6, "ScreenToClient", ScreenToClient16, 0 },
    { 31, 2, "IsIconic", IsIconic16, 0 },
    { 32, 6, "GetWindowRect", GetWindowRect16, 0 },
    { 33, 6, "GetClientRect", GetClientRect16, 0 },
    { 35, 2, "IsWindowEnabled", IsWindowEnabled16, 0 },
    { 36, 8, "GetWindowText", GetWindowText16, 0 },
    { 37, 6, "SetWindowText", SetWindowText16, 0 },
    { 39, 6, "BeginPaint", BeginPaint16, 0 },
    { 40, 6, "EndPaint", EndPaint16, 0 },
    { 45, 2, "BringWindowToTop", BringWindowToTop16, 0 },
    { 46, 2, "GetParent", GetParent16, 0 },
    { 47, 2, "IsWindow", IsWindow16, 0 },
    { 49, 2, "IsWindowVisible", IsWindowVisible16, 0 },
    { 56, 12, "MoveWindow", MoveWindow16, 0 },
    { 58, 8, "GetClassName", GetClassName16, 0 },
    { 60, 0, "GetActiveWindow", GetActiveWindow16, 0 },
    { 62, 8, "SetScrollPos", SetScrollPos16, 0 },
    { 63, 4, "GetScrollPos", GetScrollPos16, 0 },
    { 64, 10, "SetScrollRange", SetScrollRange16, 0 },
    { 72, 12, "SetRect", SetRect16, 0 },
    { 76, 8, "PtInRect", PtInRect16, 0 },
    { 81, 8, "FillRect", FillRect16, 0 },
    { 84, 8, "DrawIcon", DrawIcon16, 0 },
    { 85, 14, "DrawText", DrawText16, 0 },
    { 93, 10, "GetDlgItemText", GetDlgItemText16, 0 },
    { 94, 8, "SetDlgItemInt", SetDlgItemInt16, 0 },
    { 95, 10, "GetDlgItemInt", GetDlgItemInt16, 0 },
    { 96, 8, "CheckRadioButton", CheckRadioButton16, 0 },
    { 97, 6, "CheckDlgButton", CheckDlgButton16, 0 },
    { 98, 4, "IsDlgButtonChecked", IsDlgButtonChecked16, 0 },
    { 102, 10, "AdjustWindowRect", AdjustWindowRect16, 0 },
    { 104, 2, "MessageBeep", MessageBeep16, 0 },
    { 105, 4, "FlashWindow", FlashWindow16, 0 },
    { 108, 10, "GetMessage", GetMessage16, 0 },
    { 112, 0, "WaitMessage", WaitMessage16, 0 },
    { 116, 10, "PostAppMessage", PostAppMessage16, 0 },
    { 124, 2, "UpdateWindow", UpdateWindow16, 0 },
    { 127, 6, "ValidateRect", ValidateRect16, 0 },
    { 130, 6, "SetClassWord", SetClassWord16, 0 },
    { 133, 4, "GetWindowWord", GetWindowWord16, 0 },
    { 152, 2, "DestroyMenu", DestroyMenu16, 0 },
    { 154, 6, "CheckMenuItem", CheckMenuItem16, 0 },
    { 155, 6, "EnableMenuItem", EnableMenuItem16, 0 },
    { 156, 4, "GetSystemMenu", GetSystemMenu16, 0 },
    { 157, 2, "GetMenu", GetMenu16, 0 },
    { 159, 4, "GetSubMenu", GetSubMenu16, 0 },
    { 175, 6, "LoadBitmap", LoadBitmap16, 0 },
    { 179, 2, "GetSystemMetrics", GetSystemMetrics16, 0 },
    { 180, 2, "GetSysColor", GetSysColor16, 0 },
    { 228, 6, "GetNextDlgTabItem", GetNextDlgTabItem16, 0 },
    { 229, 2, "GetTopWindow", GetTopWindow16, 0 },
    { 230, 4, "GetNextWindow", GetNextWindow16, 0 },
    { 236, 0, "GetCapture", GetCapture16, 0 },
    { 243, 0, "GetDialogBaseUnits", GetDialogBaseUnits16, 0 },
    { 244, 8, "EqualRect", EqualRect16, 0 },
    { 262, 4, "GetWindow", GetWindow16, 0 },
    { 263, 2, "GetMenuItemCount", GetMenuItemCount16, 0 },
    { 264, 4, "GetMenuItemID", GetMenuItemID16, 0 },
    { 266, 2, "SetMessageQueue", SetMessageQueue16, 0 },
    { 267, 6, "ShowScrollBar", ShowScrollBar16, 0 },
    { 268, 4, "GlobalAddAtom", GlobalAddAtom16, 0 },
    { 269, 2, "GlobalDeleteAtom", GlobalDeleteAtom16, 0 },
    { 271, 8, "GlobalGetAtomName", GlobalGetAtomName16, 0 },
    { 277, 2, "GetDlgCtrlID", GetDlgCtrlID16, 0 },
    { 281, 2, "GetSysColorBrush", GetSysColorBrush16, 0 },
    { 282, 6, "SelectPalette", SelectPalette16, 0 },
    { 283, 2, "RealizePalette", RealizePalette16, 0 },
    { 287, 2, "GetLastActivePopup", GetLastActivePopup16, 0 },
    { 331, 2, "EnableHardwareInput", EnableHardwareInput16, 0 },
    { 403, 6, "UnregisterClass", UnregisterClass16, 0 },
    { 410, 12, "InsertMenu", InsertMenu16, 0 },
    { 411, 10, "AppendMenu", AppendMenu16, 0 },
    { 413, 6, "DeleteMenu", DeleteMenu16, 0 },
    { 414, 12, "ModifyMenu", ModifyMenu16, 0 },
    { 417, 0, "GetMenuCheckMarkDimensions", GetMenuCheckMarkDimensions16, 0 },
    { 418, 10, "SetMenuItemBitmaps", SetMenuItemBitmaps16, 0 },
    { 431, 4, "AnsiUpper", AnsiUpper16, 0 },
    { 432, 4, "AnsiLower", AnsiLower16, 0 },
    { 452, 34, "CreateWindowEx", CreateWindowEx16, 0 },
    { 7, 6, "ExitWindows", ExitWindows16, 0 },
    { 50, 8, "FindWindow", FindWindow16, 0 },
    { 92, 8, "SetDlgItemText", SetDlgItemText16, 0 },
    { 171, 12, "WinHelp", WinHelp16, 0 },
    { 430, 8, "lstrcmp", lstrcmp16, 0 },
    { 13, 0, "GetTickCount", GetTickCount16, 0 },
    { 87, 12, "DialogBox", DialogBox16, 0 },
    { 239, 16, "DialogBoxParam", DialogBoxParam16, 0 },
    { 89, 12, "CreateDialog", CreateDialog16, 0 },
    { 241, 16, "CreateDialogParam", CreateDialogParam16, 0 },
    { 218, 10, "DialogBoxIndirect", DialogBoxIndirect16, 0 },
    { 240, 14, "DialogBoxIndirectParam", DialogBoxIndirectParam16, 0 },
    { 219, 12, "CreateDialogIndirect", CreateDialogIndirect16, 0 },
    { 242, 16, "CreateDialogIndirectParam", CreateDialogIndirectParam16, 0 },
    { 90, 6, "IsDialogMessage", IsDialogMessage16, 0 },
    { 122, 14, "CallWindowProc", CallWindowProc16, 0 },
    { 308, 10, "DefDlgProc", DefDlgProc16, 0 },
    { 88, 4, "EndDialog", EndDialog16, 0 },
    { 91, 4, "GetDlgItem", GetDlgItem16, 0 },
    { 101, 12, "SendDlgItemMessage", SendDlgItemMessage16, 0 },
    { 135, 4, "GetWindowLong", GetWindowLong16, 0 },
    { 255, 16, "DefDriverProc", DefDriverProc16, 0 },
    { 1, 12, "MessageBox", MessageBox16, 0 },
    { 10, 10, "SetTimer", SetTimer16, 0 },
    { 12, 4, "KillTimer", KillTimer16, 0 },
    { 22, 2, "SetFocus", SetFocus16, 0 },
    { 34, 4, "EnableWindow", EnableWindow16, 0 },
    { 41, 30, "CreateWindow", CreateWindow16, 0 },
    { 42, 4, "ShowWindow", ShowWindow16, 0 },
    { 53, 2, "DestroyWindow", DestroyWindow16, 0 },
    { 57, 4, "RegisterClass", RegisterClass16, 0 },
    { 320, 14, "SysErrorBox", SysErrorBox16, 0 },
    { 404, 10, "GetClassInfo", GetClassInfo16, 0 },
    { 59, 2, "SetActiveWindow", SetActiveWindow16, 0 },
    { 66, 2, "GetDC", GetDC16, 0 },
    { 68, 4, "ReleaseDC", ReleaseDC16, 0 },
    { 69, 2, "SetCursor", SetCursor16, 0 },
    { 70, 4, "SetCursorPos", SetCursorPos16, 0 },
    { 71, 2, "ShowCursor", ShowCursor16, 0 },
    { 106, 2, "GetKeyState", GetKeyState16, 0 },
    { 107, 10, "DefWindowProc", DefWindowProc16, 0 },
    { 109, 12, "PeekMessage", PeekMessage16, 0 },
    { 110, 10, "PostMessage", PostMessage16, 0 },
    { 111, 10, "SendMessage", SendMessage16, 0 },
    { 118, 4, "RegisterWindowMessage", RegisterWindowMessage16, 0 },
    { 113, 4, "TranslateMessage", TranslateMessage16, 0 },
    { 114, 4, "DispatchMessage", DispatchMessage16, 0 },
    { 125, 8, "InvalidateRect", InvalidateRect16, 0 },
    { 136, 8, "SetWindowLong", SetWindowLong16, 0 },
    { 173, 6, "LoadCursor", LoadCursor16, 0 },
    { 174, 6, "LoadIcon", LoadIcon16, 0 },
    { 176, 10, "LoadString", LoadString16, 0 },
    { 54, 8, "EnumWindows", EnumWindows16, 0 },
    { 225, 10, "EnumTaskWindows", EnumTaskWindows16, 0 },
    { 232, 14, "SetWindowPos", SetWindowPos16, 0 },
    { 286, 0, "GetDesktopWindow", GetDesktopWindow16, 0 },
    { 290, 10, "RedrawWindow", RedrawWindow16, 0 },
    { 291, 10, "SetWindowsHookEx", SetWindowsHookEx16, 0 },
    { 292, 4, "UnhookWindowsHookEx", UnhookWindowsHookEx16, 0 },
    { 293, 12, "CallNextHookEx", CallNextHookEx16, 0 },
    { 370, 6, "GetWindowPlacement", GetWindowPlacement16, 0 },
    { 371, 6, "SetWindowPlacement", SetWindowPlacement16, 0 },
    { 420, 0, "_wsprintf", wsprintf16, 0 },
    { 421, 12, "wvsprintf", wvsprintf16, 0 },
    { 471, 8, "lstrcmpi", lstrcmpi16, 0 },
    { 472, 4, "AnsiNext", AnsiNext16, 0 },
    { 473, 8, "AnsiPrev", AnsiPrev16, 0 },
    { 483, 10, "SystemParametersInfo", SystemParametersInfo16, 0 },
    { 602, 2, "SetCheckCursorTimer", SetCheckCursorTimer16, 0 },
};
const struct w16builtin w16_user = { "USER", user_e, sizeof user_e / sizeof user_e[0] };
