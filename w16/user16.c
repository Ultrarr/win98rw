/* The Win16 USER, GDI, MMSYSTEM, TOOLHELP and WIN87EM entry points that a
 * thunked 16-bit DLL of a Win32 program uses (SciTech WinDirect's
 * WDIR16.DLL): windows of 16-bit classes, messages, hooks, timers and
 * handles, all handed to our 32-bit USER32 and GDI32, which they share
 * with the program as on Windows 95. GDI's Death and Resurrection give
 * the screen to the program and take it back.
 * Specification: docs/cleanroom/win16-thunks.md.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "w16.h"

#define A(f, o) arg_w(f, o)
#define S(f, o) ((int)(s16)arg_w(f, o))
#define D(f, o) arg_d(f, o)
#define P(f, o) ((char *)w16_lin(arg_d(f, o)))

/* USER32, GDI32 and WINMM by name: W16HOST does not import them, as GDI32
 * itself loads W16HOST for display drivers */
static FARPROC fn_of(const char *dll, const char *name)
{
    HMODULE h = GetModuleHandleA(dll);
    if (!h)
        h = LoadLibraryA(dll);
    FARPROC p = h ? GetProcAddress(h, name) : NULL;
    if (!p)
        w16_log("%s!%s missing", dll, name);
    return p;
}
#define CALL(dll, ret, name, proto, ...)                                    \
    ({ static ret (WINAPI *p_) proto;                                       \
       if (!p_) p_ = (ret (WINAPI *) proto)(void *)fn_of(dll, #name);       \
       p_ ? p_(__VA_ARGS__) : (ret)0; })
#define U(ret, name, proto, ...) CALL("USER32.DLL", ret, name, proto, __VA_ARGS__)
#define G(ret, name, proto, ...) CALL("GDI32.DLL", ret, name, proto, __VA_ARGS__)

/* ------------------------------------------------------------- handles */

/* Windows are below 10000h in our USER32 and pass as they are. Other
 * handles (DCs, GDI objects, cursors) that do not fit in 16 bits get a
 * slot here: 16-bit handle = F000h | slot (our choice). */
#define NH 256
static u32 hmap[NH];

static u16 h16(u32 h)
{
    if (h < 0xF000)
        return (u16)h;
    for (int i = 0; i < NH; i++)
        if (hmap[i] == h)
            return (u16)(0xF000 | i);
    for (int i = 0; i < NH; i++)
        if (!hmap[i]) {
            hmap[i] = h;
            return (u16)(0xF000 | i);
        }
    w16_log("handle table full");
    return 0;
}

static u32 h32(u16 h)
{
    if (h < 0xF000)
        return h;
    return hmap[h & (NH - 1)];
}

#define HW(f, o) ((HWND)(u32)A(f, o))

/* ------------------------------------------------- 16-bit window procs */

/* window procedures of 16-bit classes, and of windows given one with
 * SetWindowLong(GWL_WNDPROC) */
#define NCLS 16
#define NWND 64
static struct { char name[64]; ATOM atom; segptr proc; } cls[NCLS];
static struct { HWND h; segptr proc; } wnds[NWND];

static segptr proc_of(HWND h)
{
    for (int i = 0; i < NWND; i++)
        if (wnds[i].h == h)
            return wnds[i].proc;
    char name[64];
    if (!U(int, GetClassNameA, (HWND, LPSTR, int), h, name, sizeof name))
        return 0;
    for (int i = 0; i < NCLS; i++)
        if (cls[i].name[0] && !stricmp_(cls[i].name, name))
            return cls[i].proc;
    return 0;
}

static void set_proc(HWND h, segptr p)
{
    int free_ = -1;
    for (int i = 0; i < NWND; i++) {
        if (wnds[i].h == h) {
            wnds[i].proc = p;
            return;
        }
        if (!wnds[i].h && free_ < 0)
            free_ = i;
    }
    if (free_ >= 0) {
        wnds[free_].h = h;
        wnds[free_].proc = p;
    }
}

static void forget_window(HWND h)
{
    for (int i = 0; i < NWND; i++)
        if (wnds[i].h == h)
            wnds[i].h = 0;
}

/* messages whose lParam points to a 32-bit structure: the 16-bit
 * procedure does not see them, DefWindowProc answers (our choice) */
static int pointer_msg(UINT m)
{
    switch (m) {
    case WM_CREATE: case WM_NCCREATE: case WM_NCCALCSIZE: case WM_GETMINMAXINFO:
    case WM_WINDOWPOSCHANGING: case WM_WINDOWPOSCHANGED: case WM_SETTEXT: case WM_GETTEXT:
    case WM_STYLECHANGING: case WM_STYLECHANGED: case WM_SETTINGCHANGE: case WM_COPYDATA:
    case WM_DRAWITEM: case WM_MEASUREITEM: case WM_DELETEITEM: case WM_COMPAREITEM:
    case WM_NOTIFY: case WM_HELP: case WM_DEVICECHANGE: case WM_MDICREATE: case WM_GETTEXTLENGTH:
        return 1;
    }
    return 0;
}

static u32 call16(segptr fn, const u16 *args, int n)
{
    return w16_call(fn, NULL, args, n);
}

static LRESULT CALLBACK wp_thunk(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    segptr p = proc_of(h);
    if (m == WM_NCDESTROY)
        forget_window(h);
    if (!p || pointer_msg(m) || m > 0xFFFF)
        return U(LRESULT, DefWindowProcA, (HWND, UINT, WPARAM, LPARAM), h, m, wp, lp);
    u32 l = (u32)lp;
    u16 w = (u16)wp;
    if (m == WM_ACTIVATE) {              /* 16-bit: wParam state, lParam other window | minimized << 16 */
        l = (u16)(u32)lp | (u32)(u16)(wp >> 16) << 16;
        w = (u16)wp;
    } else if (m == WM_ACTIVATEAPP) {
        l = 0;
    }
    u16 a[5] = { (u16)(u32)h, (u16)m, w, (u16)(l >> 16), (u16)l };
    return (LRESULT)(s32)call16(p, a, 5);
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
    w.lpfnWndProc = wp_thunk;
    ATOM a = U(ATOM, RegisterClassA, (const WNDCLASSA *), &w);
    if (w16_trace)
        w16_log("RegisterClass %s proc %x: %x", SELOF(nm) ? w.lpszClassName : "#", proc, a);
    if (!a)
        return 0;
    for (int i = 0; i < NCLS; i++)
        if (!cls[i].name[0]) {
            if (SELOF(nm))
                strncpy_(cls[i].name, w.lpszClassName, sizeof cls[i].name);
            else
                snprintf_(cls[i].name, sizeof cls[i].name, "#%u", OFFOF(nm));
            cls[i].atom = a;
            cls[i].proc = proc;
            break;
        }
    return a;
}

static int coord(int v) { return v == (s16)0x8000 ? (int)CW_USEDEFAULT : v; }

/* CreateWindow(class, name, style, x, y, cx, cy, parent, menu, inst, param) */
static u32 CreateWindow16(struct w16frame *f)
{
    segptr cn = D(f, 26);
    const char *cname = SELOF(cn) ? (const char *)w16_lin(cn) : (const char *)(u32)class_atom(cn);
    HWND h = U(HWND, CreateWindowExA, (DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID),
               0, cname, P(f, 22), D(f, 18), coord(S(f, 16)), coord(S(f, 14)), coord(S(f, 12)), coord(S(f, 10)),
               HW(f, 8), (HMENU)(u32)A(f, 6), GetModuleHandleA(NULL), NULL);
    if (w16_trace)
        w16_log("CreateWindow %s: %x", SELOF(cn) ? cname : "#", (u32)h);
    return (u16)(u32)h;
}

static u32 DefWindowProc16(struct w16frame *f)
{
    UINT m = A(f, 6);
    WPARAM wp = A(f, 4);
    LPARAM lp = (LPARAM)D(f, 0);
    if (m == WM_ACTIVATE) {
        wp |= (D(f, 0) >> 16) << 16;
        lp = (LPARAM)(u32)(u16)D(f, 0);
    }
    return (u32)U(LRESULT, DefWindowProcA, (HWND, UINT, WPARAM, LPARAM), HW(f, 8), m, wp, lp);
}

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
    BOOL r = U(BOOL, PeekMessageA, (LPMSG, HWND, UINT, UINT, UINT), &m, HW(f, 6), A(f, 4), A(f, 2), A(f, 0));
    if (r && o)
        msg_to16(&m, o);
    return (u32)r;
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
    return (u32)U(LRESULT, DispatchMessageA, (const MSG *), &m);
}

static u32 PostMessage16(struct w16frame *f)
{
    return (u32)U(BOOL, PostMessageA, (HWND, UINT, WPARAM, LPARAM), HW(f, 8), A(f, 6), A(f, 4), (LPARAM)D(f, 0));
}

static u32 SendMessage16(struct w16frame *f)
{
    return (u32)U(LRESULT, SendMessageA, (HWND, UINT, WPARAM, LPARAM), HW(f, 8), A(f, 6), A(f, 4), (LPARAM)D(f, 0));
}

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
        segptr old = proc_of(h);
        set_proc(h, D(f, 0));
        U(LONG, SetWindowLongA, (HWND, int, LONG), h, GWL_WNDPROC, (LONG)(u32)wp_thunk);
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

/* ---------------------------------------------------------- the rest */

static void rect_from16(const char *p, RECT *r)
{
    const s16 *s = (const s16 *)p;
    r->left = s[0]; r->top = s[1]; r->right = s[2]; r->bottom = s[3];
}

static void rect_to16(const RECT *r, char *p)
{
    s16 *s = (s16 *)p;
    s[0] = (s16)r->left; s[1] = (s16)r->top; s[2] = (s16)r->right; s[3] = (s16)r->bottom;
}

static u32 MessageBox16(struct w16frame *f)
{
    w16_log("MessageBox \"%s\": %s", P(f, 2) ? P(f, 2) : "", P(f, 6) ? P(f, 6) : "");
    if (w16_trace)              /* traced runs are headless test runs: answer OK */
        return 1;
    return (u32)U(int, MessageBoxA, (HWND, LPCSTR, LPCSTR, UINT), HW(f, 10), P(f, 6), P(f, 2), A(f, 0));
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
    return (u32)U(LRESULT, SendDlgItemMessageA, (HWND, int, UINT, WPARAM, LPARAM), HW(f, 10), S(f, 8), A(f, 6),
                  A(f, 4), (LPARAM)D(f, 0));
}

/* DialogBox(instance, template, parent, dialog procedure): the dialogs of
 * 16-bit drivers (configuration pages) are not run: -1, as when the
 * template is missing */
static u32 DialogBox16(struct w16frame *f)
{
    (void)f;
    w16_log("DialogBox of a 16-bit module: not supported");
    return 0xFFFF;
}

static u32 EndDialog16(struct w16frame *f) { return (u16)U(BOOL, EndDialog, (HWND, INT_PTR), HW(f, 2), S(f, 0)); }

static u32 GetWindowLong16(struct w16frame *f)
{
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

static const struct w16entry user_e[] = {
    { 7, 6, "ExitWindows", ExitWindows16, 0 },
    { 50, 8, "FindWindow", FindWindow16, 0 },
    { 92, 8, "SetDlgItemText", SetDlgItemText16, 0 },
    { 171, 10, "WinHelp", WinHelp16, 0 },
    { 430, 8, "lstrcmp", lstrcmp16, 0 },
    { 13, 0, "GetTickCount", GetTickCount16, 0 },
    { 87, 10, "DialogBox", DialogBox16, 0 },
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
};
const struct w16builtin w16_user = { "USER", user_e, sizeof user_e / sizeof user_e[0] };

/* ----------------------------------------------------------------- GDI */

static u32 GetDeviceCaps16(struct w16frame *f)
{
    return (u16)G(int, GetDeviceCaps, (HDC, int), (HDC)h32(A(f, 2)), S(f, 0));
}

static u32 GetStockObject16(struct w16frame *f) { return h16((u32)G(HGDIOBJ, GetStockObject, (int), S(f, 0))); }

/* Death(hdc): GDI stops drawing on the screen, which is the program's
 * until Resurrection(hdc, ...) gives it back: GDI32 sets the desktop's
 * mode and palette again and USER32 repaints everything */
static u32 Death16(struct w16frame *f)
{
    (void)f;
    if (w16_trace)
        w16_log("Death");
    return (u32)CALL("GDI32.DLL", BOOL, W98RW_GdiDeath, (BOOL), TRUE);
}

static u32 Resurrection16(struct w16frame *f)
{
    (void)f;
    if (w16_trace)
        w16_log("Resurrection");
    return (u32)CALL("GDI32.DLL", BOOL, W98RW_GdiDeath, (BOOL), FALSE);
}

static const struct w16entry gdi_e[] = {
    { 80, 4, "GetDeviceCaps", GetDeviceCaps16, 0 },
    { 87, 2, "GetStockObject", GetStockObject16, 0 },
    { 121, 2, "Death", Death16, 0 },
    { 122, 14, "Resurrection", Resurrection16, 0 },
};
const struct w16builtin w16_gdi = { "GDI", gdi_e, sizeof gdi_e / sizeof gdi_e[0] };

/* ------------------------------------------- MMSYSTEM, TOOLHELP, WIN87EM */

static u32 timeGetTime16(struct w16frame *f)
{
    (void)f;
    return CALL("WINMM.DLL", DWORD, timeGetTime, (void));
}

/* DriverCallback(dwCallback, uFlags, hDevice, uMessage, dwUser, dwParam1,
 * dwParam2): a driver tells its client that something happened, by the
 * kind of callback in the low bits of uFlags: none, a window message
 * (wParam the device, lParam dwParam1), a 16-bit function (hDevice,
 * uMessage, dwUser, dwParam1, dwParam2) or a Win32 event to set. TRUE if
 * the client was told. Task callbacks are not supported: no Win16 task
 * here opens a device. */
static u32 DriverCallback16(struct w16frame *f)
{
    u32 cb = D(f, 18), p1 = D(f, 4), p2 = D(f, 0), user = D(f, 8);
    u16 flags = A(f, 16), hdev = A(f, 14), msg = A(f, 12);
    if (w16_trace)
        w16_log("DriverCallback %x flags %x dev %x msg %x %x %x", cb, flags, hdev, msg, p1, p2);
    switch (flags & 7) {
    case 0:                                     /* DCB_NULL */
        return 1;
    case 1:                                     /* DCB_WINDOW */
        return (u32)U(BOOL, PostMessageA, (HWND, UINT, WPARAM, LPARAM), (HWND)(cb & 0xFFFF), msg, hdev, p1);
    case 3: {                                   /* DCB_FUNCTION */
        if (!cb)
            return 0;
        u16 a[8] = { hdev, msg, (u16)(user >> 16), (u16)user, (u16)(p1 >> 16), (u16)p1, (u16)(p2 >> 16), (u16)p2 };
        w16_call(cb, NULL, a, 8);
        return 1;
    }
    case 5:                                     /* DCB_EVENT */
        return SetEvent((HANDLE)cb) ? 1 : 0;
    }
    return 0;
}

/* mmio: the 16-bit calls on WINMM's buffered file I/O. A 16-bit HMMIO is
 * a slot of the handle table above; MMIOINFO is not passed on (drivers
 * read their own files with a name and flags), MMCKINFO has the same
 * layout in both worlds. */
#define M(ret, name, proto, ...) CALL("WINMM.DLL", ret, name, proto, __VA_ARGS__)
static u32 mmioOpen16(struct w16frame *f)  /* (name, info, flags) */
{
    char *name = P(f, 8);
    u32 fl = D(f, 0);
    u32 h = (u32)M(HMMIO, mmioOpenA, (LPSTR, LPMMIOINFO, DWORD), name, NULL, fl);
    if (w16_trace)
        w16_log("mmioOpen %s %x: %x", name ? name : "", fl, h);
    return h ? h16(h) : 0;
}

static u32 mmioClose16(struct w16frame *f) { return (u16)M(MMRESULT, mmioClose, (HMMIO, UINT), (HMMIO)h32(A(f, 2)), A(f, 0)); }

static u32 mmioRead16(struct w16frame *f)  /* (h, buffer, bytes) */
{
    return (u32)M(LONG, mmioRead, (HMMIO, HPSTR, LONG), (HMMIO)h32(A(f, 8)), P(f, 4), (LONG)D(f, 0));
}

static u32 mmioWrite16(struct w16frame *f)
{
    return (u32)M(LONG, mmioWrite, (HMMIO, const char *, LONG), (HMMIO)h32(A(f, 8)), P(f, 4), (LONG)D(f, 0));
}

static u32 mmioSeek16(struct w16frame *f)  /* (h, offset, origin) */
{
    return (u32)M(LONG, mmioSeek, (HMMIO, LONG, int), (HMMIO)h32(A(f, 6)), (LONG)D(f, 2), S(f, 0));
}

static u32 mmioDescend16(struct w16frame *f)   /* (h, ck, parent, flags) */
{
    return (u16)M(MMRESULT, mmioDescend, (HMMIO, LPMMCKINFO, const MMCKINFO *, UINT), (HMMIO)h32(A(f, 10)),
                  (LPMMCKINFO)P(f, 6), (const MMCKINFO *)P(f, 2), A(f, 0));
}

static u32 mmioAscend16(struct w16frame *f)    /* (h, ck, flags) */
{
    return (u16)M(MMRESULT, mmioAscend, (HMMIO, LPMMCKINFO, UINT), (HMMIO)h32(A(f, 6)), (LPMMCKINFO)P(f, 2), A(f, 0));
}

static u32 midiOutGetNumDevs16(struct w16frame *f)
{
    (void)f;
    return (u16)M(UINT, midiOutGetNumDevs, (void));
}

/* (device, MIDIOUTCAPS16 *, size): the 16-bit structure is the 32-bit
 * one with 16-bit UINTs (50 bytes) */
static u32 midiOutGetDevCaps16(struct w16frame *f)
{
    MIDIOUTCAPSA c;
    u8 *d = (u8 *)P(f, 2);
    u16 size = A(f, 0);
    u32 r = M(MMRESULT, midiOutGetDevCapsA, (UINT_PTR, LPMIDIOUTCAPSA, UINT), (s16)A(f, 6), &c, sizeof c);
    if (r || !d)
        return r ? r : MMSYSERR_INVALPARAM;
    u8 t[50];
    *(u16 *)t = c.wMid;
    *(u16 *)(t + 2) = c.wPid;
    *(u16 *)(t + 4) = (u16)c.vDriverVersion;
    memcpy(t + 6, c.szPname, 32);
    *(u16 *)(t + 38) = c.wTechnology;
    *(u16 *)(t + 40) = c.wVoices;
    *(u16 *)(t + 42) = c.wNotes;
    *(u16 *)(t + 44) = c.wChannelMask;
    *(u32 *)(t + 46) = c.dwSupport;
    memcpy(d, t, size < sizeof t ? size : sizeof t);
    return 0;
}

static const struct w16entry mmsystem_e[] = {
    { 201, 0, "midiOutGetNumDevs", midiOutGetNumDevs16, 0 },
    { 202, 8, "midiOutGetDevCaps", midiOutGetDevCaps16, 0 },
    { 1210, 10, "mmioOpen", mmioOpen16, 0 },
    { 1211, 4, "mmioClose", mmioClose16, 0 },
    { 1212, 10, "mmioRead", mmioRead16, 0 },
    { 1213, 10, "mmioWrite", mmioWrite16, 0 },
    { 1214, 8, "mmioSeek", mmioSeek16, 0 },
    { 1223, 12, "mmioDescend", mmioDescend16, 0 },
    { 1224, 8, "mmioAscend", mmioAscend16, 0 },
    { 31, 22, "DriverCallback", DriverCallback16, 0 },
    { 607, 0, "timeGetTime", timeGetTime16, 0 },
};
const struct w16builtin w16_mmsystem = { "MMSYSTEM", mmsystem_e, sizeof mmsystem_e / sizeof mmsystem_e[0] };

/* TimerCount(TIMERINFO FAR *): dwSize, ms since Windows started, ms of
 * this VM (the same here) */
static u32 TimerCount16(struct w16frame *f)
{
    u32 *t = (u32 *)P(f, 0);
    if (!t || t[0] < 12)
        return 0;
    t[1] = t[2] = GetTickCount();
    return 1;
}

static const struct w16entry toolhelp_e[] = {
    { 80, 4, "TimerCount", TimerCount16, 0 },
};
const struct w16builtin w16_toolhelp = { "TOOLHELP", toolhelp_e, sizeof toolhelp_e / sizeof toolhelp_e[0] };

/* __fpMath: the floating point emulator's register-based entry; every
 * CPU we run on has an FPU, so the requests (BX = function) are done */
static u32 fpMath16(struct w16frame *f)
{
    (void)f;
    return 0;
}

static const struct w16entry win87em_e[] = {
    { 1, 0, "__fpMath", fpMath16, 0 },
};
const struct w16builtin w16_win87em = { "WIN87EM", win87em_e, sizeof win87em_e / sizeof win87em_e[0] };
