/* USER32.DLL for win98rw: keyboard accelerators, hooks, window regions,
 * mouse-leave tracking, DrawState and a few small calls that programs of
 * the Windows 98 era (Winamp, IrfanView) import.
 *
 * Accelerator tables are the RT_ACCELERATOR resource format: 8-byte
 * entries (flags, key, command, padding), the last one flagged 80h.
 * TranslateAccelerator turns a matching WM_KEYDOWN/WM_SYSKEYDOWN (virtual
 * key entries) or WM_CHAR/WM_SYSCHAR (character entries) into WM_COMMAND
 * with HIWORD(wParam) = 1, unless the command is a disabled item of the
 * window's menu.
 *
 * Hooks are kept per thread: WH_KEYBOARD and WH_GETMESSAGE are called from
 * the message queue (msg.c), WH_CALLWNDPROC from SendMessage before the
 * window procedure runs in the sending thread, WH_MSGFILTER from
 * CallMsgFilter, WH_CBT when a window is created (HCBT_CREATEWND, before
 * its first message: MFC attaches its window objects there) and destroyed
 * (HCBT_DESTROYWND); the others are accepted and never called. A window
 * region (SetWindowRgn) is
 * kept for GetWindowRgn and hit testing.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* ------------------------------------------------------- accelerators */

struct accel {
    u32 magic;
    int n;
    ACCEL a[];
};
#define ACC_MAGIC 0x4C434341u   /* "ACCL" */

static struct accel *acc_of(HACCEL h)
{
    struct accel *t = (struct accel *)h;
    return t && t->magic == ACC_MAGIC ? t : NULL;
}

EXPORT HACCEL WINAPI CreateAcceleratorTableA(LPACCEL a, int n)
{
    if (!a || n <= 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    struct accel *t = mem_alloc(sizeof *t + (unsigned)n * sizeof(ACCEL));
    if (!t)
        return NULL;
    t->magic = ACC_MAGIC;
    t->n = n;
    for (int i = 0; i < n; i++) {
        t->a[i] = a[i];
        t->a[i].fVirt &= 0x7F;
    }
    return (HACCEL)t;
}
EXPORT HACCEL WINAPI CreateAcceleratorTableW(LPACCEL a, int n) { return CreateAcceleratorTableA(a, n); }

EXPORT HACCEL WINAPI LoadAcceleratorsA(HINSTANCE inst, LPCSTR name)
{
    HRSRC r = FindResourceA(inst, name, (LPCSTR)RT_ACCELERATOR);
    if (!r)
        return NULL;
    const u8 *p = LockResource(LoadResource(inst, r));
    DWORD size = SizeofResource(inst, r);
    if (!p || size < 8)
        return NULL;
    int n = 0;
    while ((u32)(n + 1) * 8 <= size) {
        n++;
        if (p[(n - 1) * 8] & 0x80)
            break;
    }
    struct accel *t = mem_alloc(sizeof *t + (unsigned)n * sizeof(ACCEL));
    if (!t)
        return NULL;
    t->magic = ACC_MAGIC;
    t->n = n;
    for (int i = 0; i < n; i++) {
        const u16 *e = (const u16 *)(p + i * 8);
        t->a[i].fVirt = (BYTE)(e[0] & 0x7F);
        t->a[i].key = e[1];
        t->a[i].cmd = e[2];
    }
    return (HACCEL)t;
}

EXPORT HACCEL WINAPI LoadAcceleratorsW(HINSTANCE inst, LPCWSTR name)
{
    if (IS_INTRESOURCE(name))
        return LoadAcceleratorsA(inst, (LPCSTR)name);
    char a[64];
    int i = 0;
    for (; name[i] && i < 63; i++)
        a[i] = (char)name[i];
    a[i] = 0;
    return LoadAcceleratorsA(inst, a);
}

EXPORT int WINAPI CopyAcceleratorTableA(HACCEL h, LPACCEL out, int n)
{
    struct accel *t = acc_of(h);
    if (!t)
        return 0;
    if (!out)
        return t->n;
    if (n > t->n)
        n = t->n;
    memcpy(out, t->a, (unsigned)n * sizeof(ACCEL));
    return n;
}
EXPORT int WINAPI CopyAcceleratorTableW(HACCEL h, LPACCEL out, int n) { return CopyAcceleratorTableA(h, out, n); }

EXPORT BOOL WINAPI DestroyAcceleratorTable(HACCEL h)
{
    struct accel *t = acc_of(h);
    if (!t)
        return FALSE;
    t->magic = 0;
    mem_free(t);
    return TRUE;
}

/* the menu item for cmd anywhere in m: its state, or -1 */
static int menu_state(HMENU m, UINT cmd, int depth)
{
    if (!m || depth > 4)
        return -1;
    int n = GetMenuItemCount(m);
    for (int i = 0; i < n; i++) {
        HMENU sub = GetSubMenu(m, i);
        if (sub) {
            int s = menu_state(sub, cmd, depth + 1);
            if (s >= 0)
                return s;
        } else if (GetMenuItemID(m, i) == cmd)
            return (int)GetMenuState(m, (UINT)i, MF_BYPOSITION);
    }
    return -1;
}

EXPORT int WINAPI TranslateAcceleratorA(HWND h, HACCEL ha, LPMSG msg)
{
    struct accel *t = acc_of(ha);
    if (!t || !msg || !h)
        return 0;
    UINT m = msg->message;
    int virt;
    if (m == WM_KEYDOWN || m == WM_SYSKEYDOWN)
        virt = 1;
    else if (m == WM_CHAR || m == WM_SYSCHAR)
        virt = 0;
    else
        return 0;
    int shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    int ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    int alt = (msg->lParam & 0x20000000) != 0 || (GetKeyState(VK_MENU) & 0x8000) != 0;
    for (int i = 0; i < t->n; i++) {
        ACCEL *a = &t->a[i];
        if (!!(a->fVirt & FVIRTKEY) != virt)
            continue;
        if (virt) {
            if (a->key != (WORD)msg->wParam || !!(a->fVirt & FSHIFT) != shift ||
                !!(a->fVirt & FCONTROL) != ctrl || !!(a->fVirt & FALT) != alt)
                continue;
        } else {
            if (a->key != (WORD)msg->wParam)
                continue;
            if ((a->fVirt & FALT) ? m != WM_SYSCHAR : m != WM_CHAR)
                continue;
        }
        int s = menu_state(GetMenu(h), a->cmd, 0);
        if (s >= 0 && (s & (MF_GRAYED | MF_DISABLED)))
            return 1;               /* eaten, as Windows does for a disabled item */
        if (IsIconic(h))
            return 1;
        SendMessageA(h, WM_COMMAND, MAKEWPARAM(a->cmd, 1), 0);
        return 1;
    }
    return 0;
}
EXPORT int WINAPI TranslateAcceleratorW(HWND h, HACCEL ha, LPMSG msg) { return TranslateAcceleratorA(h, ha, msg); }

EXPORT BOOL WINAPI TranslateMDISysAccel(HWND h, LPMSG m) { return FALSE; }

/* -------------------------------------------------------------- hooks */

#define MAX_HOOKS 32
static struct hook {
    int id;
    HOOKPROC fn;
    DWORD tid, pid;
    DWORD seq;                  /* when it was set: the newest is called first */
} hooks[MAX_HOOKS];
static DWORD hook_seq;

#define HOOK_H(i) ((HHOOK)(u32)(0x6800 + (i)))
int callwnd_hooks;              /* WH_CALLWNDPROC hooks set, for msg.c */
static int queue_hooks;         /* WH_KEYBOARD and WH_GETMESSAGE hooks set */
static int cbt_hooks;           /* WH_CBT hooks set */
#define QUEUE_HOOK(id) ((id) == WH_KEYBOARD || (id) == WH_GETMESSAGE)

EXPORT HHOOK WINAPI SetWindowsHookExA(int id, HOOKPROC fn, HINSTANCE mod, DWORD tid)
{
    if (!fn || id < WH_MIN || id > WH_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (tid && (id == WH_JOURNALRECORD || id == WH_JOURNALPLAYBACK || id == WH_SYSMSGFILTER ||
                id == WH_KEYBOARD_LL || id == WH_MOUSE_LL)) {
        SetLastError(ERROR_GLOBAL_ONLY_HOOK);   /* these act on the whole system only */
        return NULL;
    }
    for (int i = 0; i < MAX_HOOKS; i++)
        if (!hooks[i].fn) {
            hooks[i].id = id;
            hooks[i].fn = fn;
            hooks[i].tid = tid ? tid : MET();   /* a system-wide hook acts on the caller's thread */
            hooks[i].pid = ME();
            hooks[i].seq = ++hook_seq;
            callwnd_hooks += id == WH_CALLWNDPROC;
            queue_hooks += QUEUE_HOOK(id);
            cbt_hooks += id == WH_CBT;
            SetLastError(NO_ERROR);
            return HOOK_H(i);
        }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}
EXPORT HHOOK WINAPI SetWindowsHookExW(int id, HOOKPROC fn, HINSTANCE mod, DWORD tid) { return SetWindowsHookExA(id, fn, mod, tid); }
EXPORT HHOOK WINAPI SetWindowsHookA(int id, HOOKPROC fn) { return SetWindowsHookExA(id, fn, NULL, MET()); }

EXPORT BOOL WINAPI UnhookWindowsHookEx(HHOOK h)
{
    u32 i = (u32)h - 0x6800;
    if (i >= MAX_HOOKS || !hooks[i].fn) {
        SetLastError(ERROR_INVALID_HOOK_HANDLE);
        return FALSE;
    }
    callwnd_hooks -= hooks[i].id == WH_CALLWNDPROC;
    queue_hooks -= QUEUE_HOOK(hooks[i].id);
    cbt_hooks -= hooks[i].id == WH_CBT;
    hooks[i].fn = NULL;
    return TRUE;
}

EXPORT BOOL WINAPI UnhookWindowsHook(int id, HOOKPROC fn)
{
    for (int i = 0; i < MAX_HOOKS; i++)
        if (hooks[i].fn == fn && hooks[i].id == id && hooks[i].tid == MET()) {
            callwnd_hooks -= id == WH_CALLWNDPROC;
            queue_hooks -= QUEUE_HOOK(id);
            cbt_hooks -= id == WH_CBT;
            hooks[i].fn = NULL;
            return TRUE;
        }
    return FALSE;
}

/* the hook after `after` (index, -1: from the start) for id on this
 * thread: the chain runs from the newest hook to the oldest */
static int hook_next(int id, int after)
{
    DWORD me = MET(), below = after >= 0 ? hooks[after].seq : 0xFFFFFFFFu;
    int best = -1;
    for (int i = 0; i < MAX_HOOKS; i++)
        if (hooks[i].fn && hooks[i].id == id && hooks[i].tid == me && hooks[i].seq < below &&
            (best < 0 || hooks[i].seq > hooks[best].seq))
            best = i;
    return best;
}

static int hook_cur = -1;       /* the hook that runs (for CallNextHookEx) */

/* A hook that makes the call it hooks again (a WH_GETMESSAGE hook that
 * peeks) is not called deeper than this, as in Windows */
#define MAX_HOOK_DEPTH 25

static LRESULT hook_call(int i, int code, WPARAM wp, LPARAM lp)
{
    int *depth = hook_depth_of_thread();
    if (*depth >= MAX_HOOK_DEPTH)
        return 0;
    int save = hook_cur;
    hook_cur = i;
    ++*depth;
    LRESULT r = hooks[i].fn(code, wp, lp);
    --*depth;
    hook_cur = save;
    return r;
}

EXPORT LRESULT WINAPI CallNextHookEx(HHOOK h, int code, WPARAM wp, LPARAM lp)
{
    /* the hook that runs now: the handle the program passes may be one
     * it unhooked long ago (Windows ignores it) */
    u32 cur = (u32)hook_cur;
    if (cur >= MAX_HOOKS)
        cur = (u32)h - 0x6800;
    if (cur >= MAX_HOOKS)
        return 0;
    int n = hook_next(hooks[cur].id, (int)cur);
    return n >= 0 ? hook_call(n, code, wp, lp) : 0;
}
EXPORT BOOL WINAPI CallMsgFilterA(LPMSG m, int code)
{
    int i = hook_next(WH_MSGFILTER, -1);
    return i >= 0 && hook_call(i, code, 0, (LPARAM)m);
}

/* msg.c: a message leaves the queue; 0 if a keyboard hook ate it */
int hooks_filter(MSG *m, int remove)
{
    if (!queue_hooks)
        return 1;
    if (m->message >= WM_KEYFIRST && m->message <= WM_KEYLAST &&
        m->message != WM_CHAR && m->message != WM_SYSCHAR) {
        int i = hook_next(WH_KEYBOARD, -1);
        if (i >= 0 && hook_call(i, remove ? HC_ACTION : HC_NOREMOVE, m->wParam, m->lParam))
            return 0;
    }
    int i = hook_next(WH_GETMESSAGE, -1);
    if (i >= 0)
        hook_call(i, HC_ACTION, remove ? PM_REMOVE : PM_NOREMOVE, (LPARAM)m);
    return 1;
}

/* msg.c: SendMessage is about to call a window procedure in this thread */
void hooks_callwnd(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    int i = hook_next(WH_CALLWNDPROC, -1);
    if (i >= 0) {
        CWPSTRUCT c = { lp, wp, m, h };
        hook_call(i, HC_ACTION, 1, (LPARAM)&c);     /* 1: sent by this thread */
    }
}

PROCESS_END void hooks_thread_end(DWORD pid, DWORD tid)
{
    for (int i = 0; i < MAX_HOOKS; i++)
        if (hooks[i].fn && (tid ? hooks[i].tid == tid : hooks[i].pid == pid)) {
            callwnd_hooks -= hooks[i].id == WH_CALLWNDPROC;
            queue_hooks -= QUEUE_HOOK(hooks[i].id);
            cbt_hooks -= hooks[i].id == WH_CBT;
            hooks[i].fn = NULL;
        }
}

/* wnd.c: a CBT event; nonzero means the hook forbids it */
LRESULT hooks_cbt(int code, WPARAM wp, LPARAM lp)
{
    if (!cbt_hooks)
        return 0;
    int i = hook_next(WH_CBT, -1);
    return i >= 0 ? hook_call(i, code, wp, lp) : 0;
}

/* ---------------------------------------------------- window regions */

#define MAX_RGNS 32
static struct { HWND h; HRGN r; } rgns[MAX_RGNS];

EXPORT int WINAPI SetWindowRgn(HWND h, HRGN r, BOOL redraw)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    int free_i = -1;
    for (int i = 0; i < MAX_RGNS; i++) {
        if (rgns[i].h == h) {
            DeleteObject(rgns[i].r);
            rgns[i].h = NULL;
            rgns[i].r = NULL;
        }
        if (!rgns[i].h && free_i < 0)
            free_i = i;
    }
    if (r && free_i >= 0) {
        rgns[free_i].h = h;
        rgns[free_i].r = r;
    }
    if (redraw && ISVIS(w))
        expose(&w->wr);
    return 1;
}

EXPORT int WINAPI GetWindowRgn(HWND h, HRGN out)
{
    for (int i = 0; i < MAX_RGNS; i++)
        if (rgns[i].h == h && rgns[i].r)
            return CombineRgn(out, rgns[i].r, NULL, RGN_COPY);
    return ERROR;
}

/* is screen point x, y outside w's window region? */
int rgn_excludes(struct wnd *w, int x, int y)
{
    for (int i = 0; i < MAX_RGNS; i++)
        if (rgns[i].h == w->h && rgns[i].r)
            return !PtInRegion(rgns[i].r, x - w->wr.left, y - w->wr.top);
    return 0;
}

void rgn_window_gone(HWND h)
{
    for (int i = 0; i < MAX_RGNS; i++)
        if (rgns[i].h == h) {
            DeleteObject(rgns[i].r);
            rgns[i].h = NULL;
            rgns[i].r = NULL;
        }
}

/* ------------------------------------------------ mouse-leave tracking */

static struct { HWND h; DWORD flags; } track;

EXPORT BOOL WINAPI TrackMouseEvent(LPTRACKMOUSEEVENT t)
{
    if (!t || t->cbSize < sizeof *t)
        return FALSE;
    if (t->dwFlags & TME_QUERY) {
        t->hwndTrack = track.h;
        t->dwFlags = track.h ? track.flags : 0;
        return TRUE;
    }
    if (t->dwFlags & TME_CANCEL) {
        if (track.h == t->hwndTrack)
            track.h = NULL;
        return TRUE;
    }
    if (!W(t->hwndTrack))
        return FALSE;
    track.h = t->hwndTrack;
    track.flags = t->dwFlags & (TME_LEAVE | TME_HOVER | TME_NONCLIENT);
    return TRUE;
}

/* msg.c: the mouse moved over w (hit: its hit-test code) */
void track_mouse(struct wnd *w, int hit)
{
    if (!track.h)
        return;
    int in = w && w->h == track.h && ((track.flags & TME_NONCLIENT) ? hit != HTCLIENT : hit == HTCLIENT);
    if (!in && (track.flags & TME_LEAVE)) {
        HWND h = track.h;
        track.h = NULL;
        post(h, (track.flags & TME_NONCLIENT) ? 0x02A2 /* WM_NCMOUSELEAVE */ : WM_MOUSELEAVE, 0, 0);
    }
}

/* ---------------------------------------------------------- DrawState */

static void state_content(HDC dc, UINT kind, DRAWSTATEPROC fn, LPARAM lp, WPARAM wp, int x, int y, int cx, int cy)
{
    switch (kind) {
    case DST_TEXT:
    case DST_PREFIXTEXT: {
        RECT r = { x, y, x + cx, y + cy };
        DrawTextA(dc, (LPCSTR)lp, wp ? (int)wp : -1, &r,
                  DT_LEFT | DT_TOP | DT_SINGLELINE | (kind == DST_TEXT ? DT_NOPREFIX : 0));
        break;
    }
    case DST_ICON:
        DrawIconEx(dc, x, y, (HICON)lp, cx, cy, 0, NULL, DI_NORMAL);
        break;
    case DST_BITMAP: {
        HDC m = CreateCompatibleDC(dc);
        HGDIOBJ o = SelectObject(m, (HBITMAP)lp);
        BitBlt(dc, x, y, cx, cy, m, 0, 0, SRCCOPY);
        SelectObject(m, o);
        DeleteDC(m);
        break;
    }
    case DST_COMPLEX:
        if (fn) {
            POINT org;
            SetViewportOrgEx(dc, x, y, &org);
            fn(dc, lp, wp, cx, cy);
            SetViewportOrgEx(dc, org.x, org.y, NULL);
        }
        break;
    }
}

EXPORT BOOL WINAPI DrawStateA(HDC dc, HBRUSH br, DRAWSTATEPROC fn, LPARAM lp, WPARAM wp,
                              int x, int y, int cx, int cy, UINT flags)
{
    UINT kind = flags & 0x000F, st = flags & 0x7FF0;
    if (!cx || !cy) {
        if (kind == DST_TEXT || kind == DST_PREFIXTEXT) {
            SIZE s;
            GetTextExtentPoint32A(dc, (LPCSTR)lp, wp ? (int)wp : (int)strlen((LPCSTR)lp), &s);
            if (!cx) cx = s.cx;
            if (!cy) cy = s.cy;
        } else if (kind == DST_ICON) {
            if (!cx) cx = 32;
            if (!cy) cy = 32;
        } else if (kind == DST_BITMAP) {
            BITMAP b;
            if (GetObjectA((HBITMAP)lp, sizeof b, &b)) {
                if (!cx) cx = b.bmWidth;
                if (!cy) cy = b.bmHeight;
            }
        }
    }
    if (!(st & (DSS_DISABLED | DSS_UNION | DSS_MONO))) {
        state_content(dc, kind, fn, lp, wp, x, y, cx, cy);
        return TRUE;
    }
    if ((kind == DST_TEXT || kind == DST_PREFIXTEXT) && (st & DSS_DISABLED)) {
        int mode = SetBkMode(dc, TRANSPARENT);
        COLORREF c = SetTextColor(dc, syscolor(COLOR_3DHILIGHT));
        state_content(dc, kind, fn, lp, wp, x + 1, y + 1, cx, cy);
        SetTextColor(dc, syscolor(COLOR_3DSHADOW));
        state_content(dc, kind, fn, lp, wp, x, y, cx, cy);
        SetTextColor(dc, c);
        SetBkMode(dc, mode);
        return TRUE;
    }
    /* other images: draw into a monochrome mask, then paint the set
     * pixels (embossed when disabled, with the brush when DSS_MONO) */
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bm = CreateBitmap(cx, cy, 1, 1, NULL);
    HGDIOBJ ob = SelectObject(m, bm);
    PatBlt(m, 0, 0, cx, cy, WHITENESS);
    SetTextColor(m, RGB(0, 0, 0));
    SetBkMode(m, TRANSPARENT);
    state_content(m, kind, fn, lp, wp, 0, 0, cx, cy);
    COLORREF ot = SetTextColor(dc, RGB(0, 0, 0));
    COLORREF ok = SetBkColor(dc, RGB(255, 255, 255));
    HBRUSH b1 = st & DSS_DISABLED ? sysbrush(COLOR_3DHILIGHT) : br ? br : sysbrush(COLOR_WINDOWTEXT);
    HGDIOBJ obr = SelectObject(dc, b1);
    if (st & DSS_DISABLED) {
        BitBlt(dc, x + 1, y + 1, cx, cy, m, 0, 0, 0x00B8074A);   /* PSDPxax: brush where the mask is 0 */
        SelectObject(dc, sysbrush(COLOR_3DSHADOW));
    }
    BitBlt(dc, x, y, cx, cy, m, 0, 0, 0x00B8074A);
    SelectObject(dc, obr);
    SetTextColor(dc, ot);
    SetBkColor(dc, ok);
    SelectObject(m, ob);
    DeleteObject(bm);
    DeleteDC(m);
    return TRUE;
}

/* ------------------------------------------------------- small calls */

EXPORT BOOL WINAPI RegisterHotKey(HWND h, int id, UINT mods, UINT vk) { return TRUE; }
EXPORT BOOL WINAPI UnregisterHotKey(HWND h, int id) { return TRUE; }

/* one monitor: the screen */
#define THE_MONITOR ((HMONITOR)0x12340042)
/* One monitor, the screen: a point or rectangle off it has none unless
 * the flags ask for the nearest or the primary one (MONITOR_DEFAULTTONULL
 * is 0); an empty rectangle counts as its top left corner */
static HMONITOR monitor_or_default(int on, DWORD f)
{
    return on || f != MONITOR_DEFAULTTONULL ? THE_MONITOR : NULL;
}
EXPORT HMONITOR WINAPI MonitorFromPoint(POINT p, DWORD f)
{
    return monitor_or_default(p.x >= 0 && p.y >= 0 && p.x < GetSystemMetrics(SM_CXSCREEN) &&
                              p.y < GetSystemMetrics(SM_CYSCREEN), f);
}
EXPORT HMONITOR WINAPI MonitorFromRect(LPCRECT r, DWORD f)
{
    if (!r)
        return monitor_or_default(0, f);
    if (r->right <= r->left || r->bottom <= r->top) {
        POINT p = { r->left, r->top };
        return MonitorFromPoint(p, f);
    }
    RECT screen, both;
    SetRect(&screen, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    return monitor_or_default(IntersectRect(&both, &screen, r), f);
}
EXPORT HMONITOR WINAPI MonitorFromWindow(HWND h, DWORD f)
{
    RECT r;
    if (!IsWindow(h) || !GetWindowRect(h, &r))
        return monitor_or_default(0, f);
    if (IsIconic(h)) {
        WINDOWPLACEMENT wp;
        memset(&wp, 0, sizeof wp);
        wp.length = sizeof wp;
        if (GetWindowPlacement(h, &wp))
            r = wp.rcNormalPosition;
    }
    return MonitorFromRect(&r, f);
}
EXPORT BOOL WINAPI GetMonitorInfoA(HMONITOR m, LPMONITORINFO mi)
{
    if (m != THE_MONITOR || !mi || mi->cbSize < sizeof(MONITORINFO))
        return FALSE;
    SetRect(&mi->rcMonitor, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    SystemParametersInfoA(SPI_GETWORKAREA, 0, &mi->rcWork, 0);
    mi->dwFlags = MONITORINFOF_PRIMARY;
    if (mi->cbSize >= sizeof(MONITORINFOEXA))
        strncpy_(((MONITORINFOEXA *)mi)->szDevice, "\\\\.\\DISPLAY1", CCHDEVICENAME);
    return TRUE;
}
EXPORT BOOL WINAPI GetMonitorInfoW(HMONITOR m, LPMONITORINFO mi)
{
    if (!mi || mi->cbSize < sizeof(MONITORINFO))
        return FALSE;
    DWORD cb = mi->cbSize;
    MONITORINFOEXA a;
    a.cbSize = sizeof a;
    if (!GetMonitorInfoA(m, (LPMONITORINFO)&a))
        return FALSE;
    memcpy(mi, &a, sizeof(MONITORINFO));
    mi->cbSize = cb;
    if (cb >= sizeof(MONITORINFOEXW))
        for (int i = 0; i < CCHDEVICENAME; i++)
            ((MONITORINFOEXW *)mi)->szDevice[i] = (BYTE)a.szDevice[i];
    return TRUE;
}
EXPORT BOOL WINAPI EnumDisplayMonitors(HDC dc, LPCRECT clip, MONITORENUMPROC fn, LPARAM lp)
{
    RECT r = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    return fn ? fn(THE_MONITOR, dc, &r, lp) : FALSE;
}

EXPORT int WINAPI EnumPropsExA(HWND h, PROPENUMPROCEXA fn, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w || !fn)
        return -1;
    int r = -1;
    for (int i = w->nprops - 1; i >= 0; i--)    /* the callback may remove the one it is given */
        if (i < w->nprops) {
            r = fn(h, (LPSTR)(u32)w->props[i].a, w->props[i].v, lp);
            if (!r)
                break;
        }
    return r;
}
static BOOL CALLBACK enum_props_cb(HWND h, LPSTR s, HANDLE v, ULONG_PTR lp)
{
    return ((PROPENUMPROCA)lp)(h, s, v);
}
EXPORT int WINAPI EnumPropsA(HWND h, PROPENUMPROCA fn)
{
    return EnumPropsExA(h, enum_props_cb, (LPARAM)fn);
}



EXPORT BOOL WINAPI AnimateWindow(HWND h, DWORD t, DWORD f)
{
    ShowWindow(h, (f & AW_HIDE) ? SW_HIDE : (f & AW_ACTIVATE) ? SW_SHOW : SW_SHOWNA);
    return TRUE;
}

/* ------------------------------------------------- odds and ends */

EXPORT int WINAPI DrawTextW(HDC dc, LPCWSTR s, int n, LPRECT r, UINT fmt)
{
    if (!s)
        return 0;
    if (n < 0)
        for (n = 0; s[n]; n++)
            ;
    char b[1024];
    int k = n ? WideCharToMultiByte(CP_ACP, 0, s, n, b, sizeof b - 1, NULL, NULL) : 0;
    b[k > 0 ? k : 0] = 0;
    return DrawTextA(dc, b, -1, r, fmt & ~DT_MODIFYSTRING);
}

/* there is no help viewer */
EXPORT BOOL WINAPI WinHelpA(HWND h, LPCSTR file, UINT cmd, ULONG_PTR data) { return cmd == HELP_QUIT; }

/* every thread of a process shares one input state already */
EXPORT BOOL WINAPI AttachThreadInput(DWORD from, DWORD to, BOOL attach) { return TRUE; }
