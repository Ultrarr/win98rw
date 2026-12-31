/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of wnd.c. */

/* ------------------------------------------------------------- activation */

/* WM_ACTIVATEAPP when the active window moves to another thread: FALSE to
 * the top-level windows of the thread that had it (lParam: the new
 * thread), TRUE to those of the new one (lParam: the old thread). Windows
 * of the calling thread get it sent. FALSE to another thread is sent too,
 * as in Windows 98, with a time limit (a hung thread is skipped): a
 * full-screen DirectDraw program gives the display back in it, and the
 * new foreground must not draw or place a menu on the program's mode.
 * TRUE to another thread is posted (our choice: no round trip; that
 * thread sees it in order with its other messages). */
static DWORD app_tid;                   /* the thread that has the active window (0: none yet) */

/* The foreground lock of Windows 98 (SetForegroundWindow in the SDK): a
 * process may take the active window from another process only if it
 * is the foreground process, got the last user input, was started by
 * one of those two, the foreground's thread is hung or gone, or the
 * user has not touched the keyboard or mouse since the process started
 * or for the lock's timeout (Windows 98's ForegroundLockTimeout
 * default, 200 s). A new program thus comes to the front whoever
 * started it. While it has a window that already was in front, showing
 * another one does not bring it back, only SetForegroundWindow does
 * (both from Windows 98 SE, TASKPROBE). Otherwise its
 * window is shown where it is asked but stays inactive (an installer's
 * last dialog does not pause the video it has just started). The
 * user's own switches (a click, Alt+Tab, Close Program) always go. */
DWORD fg_input_pid, fg_input_ms;        /* the process that got the last key or button (msg.c) */

static DWORD parent_of(DWORD pid)
{
    static DWORD (WINAPI *get)(DWORD);
    if (!get)
        get = K32_PROC("ProcessParent");
    return get && pid ? get(pid) : 0;
}

/* no key or button since the calling process started */
static int no_input_since_start(void)
{
    static BOOL (WINAPI *get)(DWORD, DWORD *);
    DWORD ms;
    if (!get)
        get = K32_PROC("ProcessStart");
    return get && get(GetCurrentProcessId(), &ms) && (int)(ms - fg_input_ms) >= 0;
}

static int was_in_front(DWORD pid, struct wnd *but)
{
    for (struct wnd *s = desktop->child; s; s = s->next)
        if (s != but && s->pid == pid && s->was_active && ISVIS(s))
            return 1;
    return 0;
}

static int may_take_foreground(struct wnd *w, int how)
{
    struct wnd *a = active_w;
    if ((how & ACT_USER) || !w || !a || w->pid == a->pid || a->destroying || !ISVIS(a))
        return 1;
    DWORD me = GetCurrentProcessId(), up = parent_of(me);
    if (me == a->pid || me == fg_input_pid || (up && (up == a->pid || up == fg_input_pid)))
        return 1;
    if (!a->tid || thread_hung(a->tid))
        return 1;
    if (no_input_since_start() && ((how & ACT_ASK) || !was_in_front(me, w)))
        return 1;
    return GetTickCount() - fg_input_ms > fg_lock_ms();
}
static void activate_app(DWORD tid, BOOL on, DWORD other)
{
    HWND list[64];
    int n = 0;
    if (!tid)
        return;
    for (struct wnd *s = desktop->child; s && n < 64; s = s->next)
        if (s->tid == tid)
            list[n++] = s->h;
    for (int i = 0; i < n; i++) {
        if (!W(list[i]))
            continue;                   /* gone under an earlier call */
        if (tid == MET())
            SendMessageA(list[i], WM_ACTIVATEAPP, on, (LPARAM)other);
        else if (!on) {
            DWORD_PTR r;
            SendMessageTimeoutA(list[i], WM_ACTIVATEAPP, FALSE, (LPARAM)other, SMTO_ABORTIFHUNG, 2000, &r);
        } else
            post(list[i], WM_ACTIVATEAPP, on, (LPARAM)other);
    }
}

/* activation messages to a window of another thread go without waiting
 * for it (that thread handles them in its own loop, as in Windows 98):
 * one that sleeps or is hung does not hold up the thread that activates */
static void act_send(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    struct wnd *w = W(h);
    if (!w)
        return;
    if (!w->tid || w->tid == MET())
        SendMessageA(h, m, wp, lp);
    else
        SendNotifyMessageA(h, m, wp, lp);
}

/* GDI32: the window from put new colours into the hardware palette, or the
 * desktop has its own again. Every top-level window hears of it, hidden
 * ones and from itself too, as on Windows 98 SE (PALPROBE /W): they draw
 * themselves again with the entries that are there now. */
static void WINAPI palette_tell(HWND from)
{
    HWND list[128];
    int n = 0;
    for (struct wnd *s = desktop->child; s && n < 128; s = s->next)
        if (s->tid)
            list[n++] = s->h;
    for (int i = 0; i < n; i++)
        act_send(list[i], WM_PALETTECHANGED, (WPARAM)from, 0);
}

static int focus_within(struct wnd *w)
{
    struct wnd *f = focus_w;
    while (f && f != w)
        f = ISCHILD(f) ? f->parent : NULL;
    return f != NULL;
}

static void focus_to(HWND h);
static HWND focus_goal;                 /* SetFocus activates the window above this one */
static HWND goal_met;                   /* and this one got the focus there */
HWND prev_active;                       /* the window before it, for a dialog without an owner */

void activate(struct wnd *w, int how)
{
    int mouse = how & ACT_CLICK;
    HWND goal_h = focus_goal;
    focus_goal = NULL;                  /* not for one that a program activates meanwhile */
    w = root_of(w);
    if ((w == active_w && (w || !app_tid)) || w == desktop)
        return;
    if (!may_take_foreground(w, how))
        return;
    /* a CBT hook hears of it first and may forbid it */
    if (w) {
        CBTACTIVATESTRUCT ca = { mouse != 0, active_w ? active_w->h : NULL };
        HWND h = w->h;
        if (hooks_cbt(HCBT_ACTIVATE, (WPARAM)h, (LPARAM)&ca) || !(w = W(h)))
            return;
    }
    if (w && w->pid != fg_input_pid)
        fg_input_pid = w->pid;          /* the new foreground process has the input's right now */
    struct wnd *old = active_w;
    HWND old_h = old ? old->h : NULL;
    if (old && W(old->h)) {
        act_send(old->h, WM_NCACTIVATE, FALSE, (LPARAM)(w ? w->h : NULL));
        act_send(old->h, WM_ACTIVATE, WA_INACTIVE, (LPARAM)(w ? w->h : NULL));
    }
    if (w)
        prev_active = old ? old->h : NULL;
    active_w = w;
    tell_front(w ? w->tid : 0);
    if (old && W(old->h))
        old->flashed = 0;
    if (w && ev_hooks) {
        HWND h = w->h;
        ev(EVENT_SYSTEM_FOREGROUND, h, OBJID_WINDOW, 0);
        if (!(w = W(h)) || active_w != w)
            return;
        if (old && !W(old_h))
            old = NULL;
    }
    if (w)
        w->was_active = 1;
    for (struct wnd *o = w; o; o = o->owner)
        o->last_popup = w->h;
    DWORD ntid = w ? w->tid : 0, otid = app_tid;
    if (!w) {
        if (ntid != app_tid) {
            app_tid = ntid;
            activate_app(otid, FALSE, ntid);
        }
        if (focus_w) {
            struct wnd *f = focus_w;
            focus_w = NULL;
            if (W(f->h))
                act_send(f->h, WM_KILLFOCUS, 0, 0);
        }
        return;
    }
    /* the order of Windows: the palette (now in the foreground, it can go
     * into the hardware; GDI32 realizes the palettes of background windows
     * without changing it), to the top, WM_ACTIVATEAPP, WM_NCACTIVATE,
     * WM_ACTIVATE (whose default sets the focus) */
    HWND h = w->h;
    act_send(h, WM_QUERYNEWPALETTE, 0, 0);
    if (!(w = W(h)))
        return;
    /* to the top: with a window to be seen above it, be it the taskbar, it
     * hears of that each time; as the first one it stays below hidden ones */
    struct wnd *top = desktop->child;
    while (top && top != w && !ISVIS(top))
        top = top->next;
    if (top != w)
        SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
    if (ntid != app_tid) {
        app_tid = ntid;
        activate_app(otid, FALSE, ntid);
        activate_app(ntid, TRUE, otid);
    }
    if (!(w = W(h)))
        return;
    act_send(h, WM_NCACTIVATE, TRUE, (LPARAM)(old ? old->h : NULL));
    if (!(w = W(h)))
        return;
    act_send(h, WM_ACTIVATE, MAKEWPARAM(mouse ? WA_CLICKACTIVE : WA_ACTIVE, w->iconic), (LPARAM)(old ? old->h : NULL));
    /* its default sets the focus; without that it comes here, from another
     * window or with another thread's turn, and no hook hears of it. The
     * window that SetFocus named gets it here too. */
    struct wnd *goal = W(goal_h);
    if ((w = W(h)) != NULL && w == active_w && !w->iconic && w->tid == MET()) {
        if (goal && focus_w != goal) {
            focus_to(goal_h);
            goal_met = goal_h;
        } else if (!goal && (focus_w ? !focus_within(w) : ntid != otid))
            focus_to(h);
    }
    if ((w = W(h)) != NULL && w->iconic && focus_w && !focus_within(w))
        SetFocus(NULL);                 /* minimized, it has none */
    if ((w = W(h)) != NULL && w->shell)
        shell_notify(HSHELL_WINDOWACTIVATED, h);
}

/* EndDialog has hidden dlg, the active window, which has no owner: nothing
 * is active until it is destroyed, and no window hears of that */
void activate_none(HWND dlg)
{
    struct wnd *w = W(dlg);
    if (!w || active_w != w)
        return;
    w->ended = 1;
    active_w = NULL;
    focus_w = NULL;
    app_tid = 0;
}

EXPORT HWND WINAPI SetActiveWindow(HWND h)
{
    HWND o = active_w ? active_w->h : NULL;
    struct wnd *w = W(h);
    if ((h && !w) || w == desktop)
        return NULL;
    if (!w) {                           /* the next one of the thread, if there is one (Windows 98 SE) */
        for (w = desktop->child; w; w = w->next)
            if (w != active_w && w->tid == MET() && ISVIS(w) && !(w->style & WS_DISABLED) &&
                !(w->exstyle & WS_EX_TOOLWINDOW) && !w->destroying)
                break;
        if (!w)
            return o;
    }
    activate(w, 0);
    return o;
}
EXPORT HWND WINAPI GetActiveWindow(void) { return active_w ? active_w->h : NULL; }
EXPORT HWND WINAPI GetForegroundWindow(void) { return GetActiveWindow(); }
/* FALSE when the foreground lock refused */
EXPORT BOOL WINAPI SetForegroundWindow(HWND h)
{
    struct wnd *w = W(h);
    if (!w)
        return fail(ERROR_INVALID_WINDOW_HANDLE);
    if (w == desktop) {                 /* nothing is active then */
        activate(NULL, ACT_ASK);
        return !active_w;
    }
    activate(w, ACT_ASK);
    w = root_of(W(h));
    return w && w == active_w;
}
/* Another thread can own the foreground without owning our keyboard focus. */
EXPORT HWND WINAPI GetFocus(void)
{
    return focus_w && (focus_w->tid == MET() || focus_attached(focus_w->tid)) ? focus_w->h : NULL;
}

EXPORT HWND WINAPI SetFocus(HWND h)
{
    struct wnd *w = W(h), *o = focus_w;
    HWND oh = o ? o->h : NULL;
    if (h && !w)
        return NULL;
    if (w == o)
        return oh;
    if (w) {
        struct wnd *top = w;
        /* not to a disabled window, nor into one */
        for (;; top = top->parent) {
            if (top->style & WS_DISABLED)
                return NULL;
            if (!ISCHILD(top))
                break;
        }
        if (hooks_cbt(HCBT_SETFOCUS, (WPARAM)h, (LPARAM)oh) || !(w = W(h)))
            return NULL;                /* a CBT hook forbade it */
        top = root_of(w);
        if (top != active_w) {
            focus_goal = h;
            goal_met = NULL;
            activate(top, 0);
            if (!(w = W(h)) || top != active_w)     /* the foreground lock kept it inactive */
                return NULL;
            o = focus_w;                /* the activation gave it to the top window */
            oh = o ? o->h : NULL;
            if (o == w || goal_met == h)
                return oh;
        }
    } else if (hooks_cbt(HCBT_SETFOCUS, 0, (LPARAM)oh))
        return NULL;
    focus_to(h);
    return oh;
}

static void focus_to(HWND h)
{
    struct wnd *w = W(h), *o = focus_w;
    HWND oh = o ? o->h : NULL;
    focus_w = w;
    if (!w)                             /* to nobody: told before the window hears it */
        ev(EVENT_OBJECT_FOCUS, NULL, OBJID_CLIENT, 0);
    if (o && W(oh))
        SendMessageA(oh, WM_KILLFOCUS, (WPARAM)h, 0);
    if (w && focus_w == w)
        ev(EVENT_OBJECT_FOCUS, h, OBJID_CLIENT, 0);
    if (w && focus_w == w)
        SendMessageA(h, WM_SETFOCUS, (WPARAM)oh, 0);
}

EXPORT HWND WINAPI GetCapture(void) { return capture_w ? capture_w->h : NULL; }
void ev_capture(HWND from, HWND to)
{
    if (from)
        ev(EVENT_SYSTEM_CAPTUREEND, from, OBJID_WINDOW, 0);
    if (to)
        ev(EVENT_SYSTEM_CAPTURESTART, to, OBJID_WINDOW, 0);
}
EXPORT HWND WINAPI SetCapture(HWND h)
{
    HWND o = GetCapture();
    if (menu_has_capture())
        return NULL;
    capture_w = W(h);
    /* Reacquiring the same window ends and starts capture on SE. */
    ev_capture(o, GetCapture());
    if (o)                              /* also when it is the same window */
        SendMessageA(o, WM_CAPTURECHANGED, 0, (LPARAM)h);
    return o;
}
EXPORT BOOL WINAPI ReleaseCapture(void)
{
    struct wnd *o = capture_w;
    if (menu_has_capture())
        return FALSE;
    HWND oh = GetCapture();
    capture_w = NULL;
    if (oh)
        ev_capture(oh, NULL);
    if (o && W(oh))
        SendMessageA(oh, WM_CAPTURECHANGED, 0, 0);
    if (o)
        pointer_recheck();              /* the window under the pointer hears where it is */
    return TRUE;
}
