/* USER32.DLL for win98rw: hooks, window regions, mouse-leave tracking and
 * calls that have nothing to do here.
 *
 * Hooks are kept per thread; one for every thread acts on all threads of
 * its process. WH_MOUSE, WH_KEYBOARD and WH_GETMESSAGE are called from
 * the message queue (msg.c), WH_CALLWNDPROC from SendMessage before the
 * window procedure runs in the sending thread, WH_MSGFILTER from
 * CallMsgFilter, WH_CBT when a window is created (HCBT_CREATEWND, before
 * its first message: MFC attaches its window objects there) and destroyed
 * (HCBT_DESTROYWND); the others are accepted and never called. A window
 * region (SetWindowRgn) is kept for GetWindowRgn and hit testing.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* -------------------------------------------------------------- hooks */

#define MAX_HOOKS 32
static struct hook {
    int id;
    HOOKPROC fn;
    DWORD tid, pid;
    int all;                    /* for every thread (tid 0), here of its process */
    DWORD seq;                  /* when it was set: the newest is called first */
} hooks[MAX_HOOKS];
static DWORD hook_seq;

#define HOOK_H(i) ((HHOOK)(u32)(0x6800 + (i)))
int callwnd_hooks;              /* WH_CALLWNDPROC hooks set, for msg.c */
static int mouse_hooks;
static int queue_hooks;         /* WH_KEYBOARD and WH_GETMESSAGE hooks set */
static int cbt_hooks;           /* WH_CBT hooks set */
#define QUEUE_HOOK(id) ((id) == WH_KEYBOARD || (id) == WH_GETMESSAGE)

static inline __attribute__((always_inline)) void hook_off(u32 i)
{
    callwnd_hooks -= hooks[i].id == WH_CALLWNDPROC;
    queue_hooks -= QUEUE_HOOK(hooks[i].id);
    mouse_hooks -= hooks[i].id == WH_MOUSE;
    cbt_hooks -= hooks[i].id == WH_CBT;
    hooks[i].fn = NULL;
}

EXPORT HHOOK WINAPI SetWindowsHookExA(int id, HOOKPROC fn, HINSTANCE mod, DWORD tid)
{
    /* SE leaves last error alone on success, for a missing procedure,
     * for thread-local requests for global hooks and for both LL hooks. */
    if (!fn || id == WH_KEYBOARD_LL || id == WH_MOUSE_LL)
        return NULL;
    if (id < WH_MIN || id > WH_MAX) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (tid && (id == WH_JOURNALRECORD || id == WH_JOURNALPLAYBACK || id == WH_SYSMSGFILTER))
        return NULL;
    for (int i = 0; i < MAX_HOOKS; i++)
        if (!hooks[i].fn) {
            hooks[i].id = id;
            hooks[i].fn = fn;
            hooks[i].tid = tid ? tid : MET();   /* a hook for every thread goes with the one that set it */
            hooks[i].all = !tid;
            hooks[i].pid = ME();
            hooks[i].seq = ++hook_seq;
            callwnd_hooks += id == WH_CALLWNDPROC;
            queue_hooks += QUEUE_HOOK(id);
            mouse_hooks += id == WH_MOUSE;
            cbt_hooks += id == WH_CBT;
            return HOOK_H(i);
        }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}
EXPORT HHOOK WINAPI SetWindowsHookExW(int id, HOOKPROC fn, HINSTANCE mod, DWORD tid)
{
    if (!tid && id == WH_KEYBOARD_LL) {
        SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
        return NULL;
    }
    return SetWindowsHookExA(id, fn, mod, tid);
}
EXPORT HHOOK WINAPI SetWindowsHookA(int id, HOOKPROC fn) { return SetWindowsHookExA(id, fn, NULL, MET()); }

EXPORT BOOL WINAPI UnhookWindowsHookEx(HHOOK h)
{
    u32 i = (u32)h - 0x6800;
    if (i >= MAX_HOOKS || !hooks[i].fn)
        return FALSE;
    hook_off(i);
    return TRUE;
}

EXPORT BOOL WINAPI UnhookWindowsHook(int id, HOOKPROC fn)
{
    for (int i = 0; i < MAX_HOOKS; i++)
        if (hooks[i].fn == fn && hooks[i].id == id && hooks[i].tid == MET()) {
            hook_off(i);
            return TRUE;
        }
    return FALSE;
}

/* the hook after `after` (index, -1: from the start) for id on this
 * thread first, then for all threads. Newest first within each group */
static int hook_next(int id, int after)
{
    DWORD me = MET(), pid = ME(), below = after >= 0 ? hooks[after].seq : 0xFFFFFFFFu;
    int best = -1;
    for (int i = 0; i < MAX_HOOKS; i++)
        if (hooks[i].fn && hooks[i].id == id && (hooks[i].tid == me || (hooks[i].all && hooks[i].pid == pid)) &&
            (after < 0 || hooks[i].all > hooks[after].all ||
             (hooks[i].all == hooks[after].all && hooks[i].seq < below)) &&
            (best < 0 || hooks[i].all < hooks[best].all ||
             (hooks[i].all == hooks[best].all && hooks[i].seq > hooks[best].seq)))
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

/* A mouse hook can inspect the input before it leaves the queue. */
int hooks_mouse(const MSG *m, int remove, int hit)
{
    if (!mouse_hooks)
        return 0;
    int i = hook_next(WH_MOUSE, -1);
    if (i < 0)
        return 0;
    MOUSEHOOKSTRUCT mouse = { m->pt, m->hwnd, (UINT)hit, 0 };
    return hook_call(i, remove ? HC_ACTION : HC_NOREMOVE, m->message, (LPARAM)&mouse) != 0;
}

void mouse_skipped(const MSG *m, int hit)
{
    MOUSEHOOKSTRUCT mouse = { m->pt, m->hwnd, (UINT)hit, 0 };
    hooks_cbt(HCBT_CLICKSKIPPED, m->message, (LPARAM)&mouse);
}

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
    for (u32 i = 0; i < MAX_HOOKS; i++)
        if (hooks[i].fn && (tid ? hooks[i].tid == tid : hooks[i].pid == pid)) {
            hook_off(i);
        }
}

int cbt_quiet;                          /* menu.c makes a window that Windows 98 has all the time */

/* wnd.c: a CBT event; nonzero means the hook forbids it */
LRESULT hooks_cbt(int code, WPARAM wp, LPARAM lp)
{
    if (!cbt_hooks || cbt_quiet)
        return 0;
    int i = hook_next(WH_CBT, -1);
    return i >= 0 ? hook_call(i, code, wp, lp) : 0;
}

/* ---------------------------------------------------- window regions */

#define MAX_RGNS 32
static struct { HWND h; HRGN r; } rgns[MAX_RGNS];

/* the slot of window h's region (NULL: a free one), -1: none */
static int rgn_slot(HWND h)
{
    for (int i = 0; i < MAX_RGNS; i++)
        if (rgns[i].h == h)
            return i;
    return -1;
}

PROCESS_END void rgn_window_gone(HWND h)
{
    int i = rgn_slot(h);
    if (i >= 0) {
        DeleteObject(rgns[i].r);
        rgns[i].h = NULL;
    }
}

EXPORT int WINAPI SetWindowRgn(HWND h, HRGN r, BOOL redraw)
{
    struct wnd *w = W(h);
    if (!w)
        return 0;
    rgn_window_gone(h);
    int i = r ? rgn_slot(NULL) : -1;
    if (i >= 0) {
        rgns[i].h = h;
        rgns[i].r = gdi_share(r);       /* the system's from now on, as in Windows */
    }
    if (redraw && ISVIS(w))
        expose(&w->wr);
    /* Both setting and clearing a region recalculate the frame on SE,
     * even with redraw off. WINDOWPOS already reports an unchanged client. */
    SetWindowPos(h, NULL, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOZORDER |
                 SWP_FRAMECHANGED | SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE | (redraw ? 0 : SWP_NOREDRAW));
    return 1;
}

EXPORT int WINAPI GetWindowRgn(HWND h, HRGN out)
{
    int i = h ? rgn_slot(h) : -1;
    return i >= 0 ? CombineRgn(out, rgns[i].r, NULL, RGN_COPY) : ERROR;
}

/* is screen point x, y outside w's window region? */
int rgn_excludes(struct wnd *w, int x, int y)
{
    int i = rgn_slot(w->h);
    return i >= 0 && !PtInRegion(rgns[i].r, x - w->wr.left, y - w->wr.top);
}

/* ------------------------------------------------ mouse-leave tracking */

/* One request per input thread. A zero delay is the default, also when
 * the caller passed HOVER_DEFAULT. This is what TME_QUERY reports. */
struct tracking {
    HWND h;
    DWORD pid, tid, flags, delay, due;
    int x, y, hit, pending;
};
static struct tracking tracks[MAX_QS];
static int ntracks;

static void arm(struct tracking *t)
{
    t->x = mouse_x;
    t->y = mouse_y;
    t->pending = 0;
    t->due = GetTickCount() + (t->delay ? t->delay : 400);
}

static void forget_track(int i)
{
    tracks[i] = tracks[--ntracks];
}

static void leave(HWND h, DWORD flags)
{
    if (flags & TME_LEAVE)
        post(h, flags & TME_NONCLIENT ? 0x02a2 /* WM_NCMOUSELEAVE */ : WM_MOUSELEAVE, 0, 0);
}

EXPORT BOOL WINAPI TrackMouseEvent(LPTRACKMOUSEEVENT t)
{
    if (!t || t->cbSize != sizeof *t)
        return FALSE;
    DWORD tid = MET();
    int i = 0;
    while (i < ntracks && tracks[i].tid != tid)
        i++;
    struct tracking *old = i < ntracks ? &tracks[i] : NULL;
    if (t->dwFlags & TME_QUERY) {
        t->hwndTrack = old ? old->h : NULL;
        t->dwFlags = old ? old->flags : 0;
        t->dwHoverTime = old ? old->delay : 0;
        return TRUE;
    }
    struct wnd *w = W(t->hwndTrack);
    if (!w || !desktop)
        return FALSE;
    DWORD flags = t->dwFlags & (TME_HOVER | TME_LEAVE | TME_NONCLIENT);
    if (t->dwFlags & TME_CANCEL) {
        if (old && old->h == w->h) {
            if (flags & TME_HOVER)
                old->pending = 0;
            old->flags &= ~(flags & (TME_LEAVE | TME_HOVER));
            if (!(old->flags & (TME_LEAVE | TME_HOVER)))
                forget_track(i);
        }
        return TRUE;
    }
    /* Asking about another window must neither produce WM_NCHITTEST nor
     * cancel the original request if the pointer isn't there. */
    POINT pt = { mouse_x, mouse_y };
    if ((capture_w ? capture_w : window_at(pt.x, pt.y)) != w ||
        !!(flags & TME_NONCLIENT) == !!PtInRect(&w->cr, pt)) {
        leave(w->h, flags);
        return TRUE;
    }
    if (!(flags & (TME_HOVER | TME_LEAVE)))
        return TRUE;
    if (!old) {
        if (ntracks == MAX_QS)
            return FALSE;
        old = &tracks[ntracks++];
    } else if (old->h == w->h && !((flags ^ old->flags) & TME_NONCLIENT)) {
        if (!(flags & TME_HOVER)) {
            old->flags |= flags;
            return TRUE;
        }
        flags |= old->flags;
    }
    old->h = w->h;
    old->tid = tid;
    old->pid = ME();
    old->hit = HTNOWHERE;
    old->flags = flags;
    old->delay = (flags & TME_HOVER) && t->dwHoverTime != HOVER_DEFAULT ? t->dwHoverTime : 0;
    arm(old);
    return TRUE;
}

/* Leave on the first move outside. Small movements inside the hover
 * rectangle do not restart the timer. */
void track_mouse(struct wnd *w, int hit)
{
    for (int i = ntracks - 1; i >= 0; i--) {
        struct tracking *t = &tracks[i];
        t->hit = hit;
        if (!w || w->h != t->h || !!(t->flags & TME_NONCLIENT) == (hit == HTCLIENT)) {
            leave(t->h, t->flags);
            forget_track(i);
        } else if ((t->flags & TME_HOVER) &&
                   (mouse_x < t->x - 2 || mouse_x >= t->x + 2 || mouse_y < t->y - 2 || mouse_y >= t->y + 2))
            arm(t);
    }
}

void hover_poll(void)
{
    if (!ntracks)
        return;
    DWORD now = GetTickCount();
    for (int i = ntracks - 1; i >= 0; i--) {
        struct tracking *t = &tracks[i];
        if (!t->pending && (t->flags & TME_HOVER) && (int)(now - t->due) >= 0) {
            t->pending = post(t->h, WM_SYSTIMER, HOVER_TIMER, 0);
        }
    }
}

void hover_timer(HWND h)
{
    for (int i = ntracks - 1; i >= 0; i--) {
        struct tracking *t = &tracks[i];
        struct wnd *w = W(h);
        if (t->h != h || !w || !t->pending)
            continue;
        if (t->flags & TME_NONCLIENT)
            post(h, 0x02a0 /* WM_NCMOUSEHOVER */, t->hit, MAKELPARAM(mouse_x, mouse_y));
        else
            post(h, WM_MOUSEHOVER, mouse_flags(), MAKELPARAM(mouse_x - w->cr.left, mouse_y - w->cr.top));
        t->pending = 0;
        t->flags &= ~TME_HOVER;
        if (!(t->flags & TME_LEAVE))
            forget_track(i);
    }
}

PROCESS_END void track_gone(HWND h, DWORD pid, DWORD tid)
{
    for (int i = ntracks - 1; i >= 0; i--)
        if (h ? tracks[i].h == h : tid ? tracks[i].tid == tid : tracks[i].pid == pid)
            forget_track(i);
}

/* ------------------------------------------------------- small calls */

/* there is no help viewer */
EXPORT BOOL WINAPI WinHelpA(HWND h, LPCSTR file, UINT cmd, ULONG_PTR data) { return cmd == HELP_QUIT; }

/* every thread of a process shares one input state already */
EXPORT BOOL WINAPI AttachThreadInput(DWORD from, DWORD to, BOOL attach) { return TRUE; }
