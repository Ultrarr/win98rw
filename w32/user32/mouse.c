/* USER32.DLL for win98rw: the mouse and its pointer.
 *
 * It comes from a DOS mouse driver (INT 33h) when one is loaded, else from
 * the kernel's own PS/2 mouse driver (vendor API 411h-413h, kernel/input.c),
 * as Windows 98 has its own; USER32 draws the cursor. While a DOS VM has the
 * whole screen, the mouse is that VM's (the kernel feeds it) and makes no
 * messages here.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "msgint.h"
#include "../../common/vendor/input.h"

int mouse_x, mouse_y, mouse_ok, cursor_count;
int mouse_btn, mouse_kernel;
u32 mouse_seq;
static int mouse_inited;

/* the DOS driver, function ax */
static struct rm int33(u32 ax, int cx, int dx)
{
    struct rm r = { .eax = ax, .ecx = (u32)cx, .edx = (u32)dx };
    bios(0x33, &r);
    return r;
}

/* also after a DOS program ran: it may have reset the driver's ranges */
void mouse_restore(void)
{
    if (!mouse_inited || !mouse_ok || mouse_kernel)
        return;
    int33(7, 0, scr_w - 1);
    int33(8, 0, scr_h - 1);
    int33(4, mouse_x, mouse_y);
}

static void mouse_init(void)
{
    if (mouse_inited)
        return;
    mouse_inited = 1;
    wnd_init();
    mouse_ok = (int33(0, 0, 0).eax & 0xFFFF) == 0xFFFF;
    mouse_x = scr_w / 2;
    mouse_y = scr_h / 2;
    if (!mouse_ok) {
        /* no DOS driver: the kernel's, from its next event on */
        u32 on = 1, b = 0, c = 0;
        if (vendor(W98RW_INPUT_PS2_MOUSE, &on, NULL, NULL, 0) == 0 &&
            vendor(W98RW_INPUT_VERSION, &b, &c, NULL, 0) == 0) {
            mouse_ok = mouse_kernel = 1;
            mouse_seq = c;
        }
    }
    mouse_restore();
}

static int mouse_read(int *x, int *y)
{
    struct rm r = int33(3, 0, 0);
    *x = imin(imax((short)r.ecx, 0), scr_w - 1);
    *y = imin(imax((short)r.edx, 0), scr_h - 1);
    return (int)(r.ebx & 7);
}

static RECT clip_cur;
static int clip_on;
static struct click { HWND h; UINT msg; DWORD t; int x, y; } last_click, click_before;

static int mk_flags(int b)
{
    u8 f = mouse_modifiers();
    return (b & 1 ? MK_LBUTTON : 0) | (b & 2 ? MK_RBUTTON : 0) | (b & 4 ? MK_MBUTTON : 0) |
           (f & 3 ? MK_SHIFT : 0) | (f & 4 ? MK_CONTROL : 0);
}

int mouse_flags(void) { return mk_flags(mouse_btn); }

/* 1: hit-test again, 2: its thread has been woken, 3 and up: the
 * disabled window is processing a move and can peek at it again. */
enum { CURSOR_PENDING = 3, CURSOR_LIMIT = CURSOR_PENDING + 24 };
static volatile int pointer_stale;

/* one mouse event: a move, or a button going down (0, 2, 4) or up (1, 3, 5) */
static void mouse_event_at(int x, int y, int ev, int buttons)
{
    if (ev < 0)
        pointer_place(x, y);
    int hit = HTCLIENT;
    struct wnd *t = capture_w && W(capture_w->h) ? capture_w : window_hit(x, y, 1, &hit);
    if (!t)
        return;
    if (hit == HTTRANSPARENT)
        hit = HTNOWHERE;
    static const UINT downs[3] = { WM_LBUTTONDOWN, WM_RBUTTONDOWN, WM_MBUTTONDOWN };
    static const UINT ups[3] = { WM_LBUTTONUP, WM_RBUTTONUP, WM_MBUTTONUP };
    int b = ev / 2, up = ev & 1;
    UINT m = ev < 0 ? WM_MOUSEMOVE : up ? ups[b] : downs[b];
    if (hit == HTERROR) {
        /* A disabled top-level window (its child, too) hears only of the
         * cursor. A click there brings its modal dialog to the front. */
        HWND h = t->h;
        if (ev < 0)
            track_mouse(t, hit);
        /* A nested PeekMessage still sees the move over the disabled
         * window until WM_SETCURSOR returns. Keep a new recheck request. */
        if (ev < 0 && !pointer_stale)
            pointer_stale = CURSOR_PENDING;
        SendMessageA(h, WM_SETCURSOR, (WPARAM)h, MAKELPARAM(HTERROR, m));
        if (ev < 0 && pointer_stale == CURSOR_PENDING)
            pointer_stale = 0;
        if (ev >= 0 && !up) {
            struct wnd *p = W(GetLastActivePopup(h));
            if (p && p->h != h && p != active_w && ISVIS(p) && !(p->style & WS_DISABLED)) {
                user_input(p->pid);
                activate(p, ACT_CLICK | ACT_USER);
            }
        }
        return;
    }
    if (ev < 0) {
        track_mouse(t, hit);
        if (capture_w) {
            /* no WM_SETCURSOR while a window has the mouse: Age of Empires
             * gives it to a hidden static control as a match loads, whose
             * class's arrow then stayed over the game's own pointer */
            if (track_cursor)
                SetCursor(track_cursor);    /* moving or sizing: its pointer stays */
        } else
            SendMessageA(t->h, WM_SETCURSOR, (WPARAM)t->h, MAKELPARAM(hit, WM_MOUSEMOVE));
        if (hit == HTCLIENT)
            post_mouse(t, WM_MOUSEMOVE, (WPARAM)mk_flags(buttons), MAKELPARAM(x - t->cr.left, y - t->cr.top), hit);
        else
            post_mouse(t, WM_NCMOUSEMOVE, (WPARAM)hit, MAKELPARAM(x, y), hit);
        return;
    }
    UINT said = m;                      /* for WM_SETCURSOR: the button's message, also at a double click */
    HWND th = t->h;
    if (!up) {
        alt_alone = 0;
        struct wnd *top = root_of(t);
        user_input(top->pid);
        if (top != desktop && top != active_w && !capture_w) {
            LRESULT a = SendMessageA(t->h, WM_MOUSEACTIVATE, (WPARAM)top->h, MAKELPARAM(hit, m));
            if (a == MA_ACTIVATE || a == MA_ACTIVATEANDEAT)
                activate(top, ACT_CLICK | ACT_USER);
            if (a == MA_ACTIVATEANDEAT || a == MA_NOACTIVATEANDEAT)
                return;
        }
        DWORD now = GetTickCount();
        click_before = last_click;
        if (last_click.h == t->h && last_click.msg == m && now - last_click.t <= GetDoubleClickTime() &&
            iabs(last_click.x - x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
            iabs(last_click.y - y) <= GetSystemMetrics(SM_CYDOUBLECLK) &&
            (hit != HTCLIENT || (t->cls->wc.style & CS_DBLCLKS))) {
            m += WM_LBUTTONDBLCLK - WM_LBUTTONDOWN;
            last_click.h = NULL;
        } else {
            last_click = (struct click){ t->h, m, now, x, y };
        }
    }
    if (!capture_w) {
        SendMessageA(th, WM_SETCURSOR, (WPARAM)th, MAKELPARAM(hit, said));
        if (!(t = W(th)))
            return;
    }
    if (hit == HTCLIENT)
        post_mouse(t, m, (WPARAM)mk_flags(buttons), MAKELPARAM(x - t->cr.left, y - t->cr.top), hit);
    else
        post_mouse(t, m - WM_LBUTTONDOWN + WM_NCLBUTTONDOWN, (WPARAM)hit, MAKELPARAM(x, y), hit);
}

/* A button message a loop with the capture took, for the window that is
 * under p now that the capture is gone; it stays ahead of what came since.
 * It is one press, not a second one that makes a double click. */
void mouse_again(const MSG *m, POINT p)
{
    int ev;
    switch (m->message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK: ev = 0; break;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: case WM_NCRBUTTONDOWN: case WM_NCRBUTTONDBLCLK: ev = 2; break;
    default: ev = 4;
    }
    int had = qlen;
    last_click = click_before;
    mouse_event_at(p.x, p.y, ev, 1 << ev / 2);
    if (qlen == had + 1)
        last_to(0);
}

/* DirectInput (DINPUT.DLL) takes the keyboard (0) or the mouse (1) for one
 * process. While the mouse is taken the cursor is hidden and no mouse
 * messages are made; given back, the cursor is where it was. */
static DWORD excl_pid[2];

/* USER32 shares one display count. Keep each process's contribution
 * so unbalanced ShowCursor calls cannot outlive their caller. */
static struct cursor_user {
    struct cursor_user *next;
    DWORD pid;
    int balance;
} *cursor_users;
static LONG raw_x, raw_y;

/* dev is given back */
static void excl_end(int dev)
{
    excl_pid[dev] = 0;
    if (dev == 1) {
        mouse_restore();            /* the DOS driver's position back to ours */
        show_cursor();
    }
}

EXPORT BOOL WINAPI W98RW_InputExclusive(int dev, BOOL on)
{
    DWORD pid = GetCurrentProcessId();
    if (dev < 0 || dev > 1)
        return FALSE;
    if (on) {
        if (excl_pid[dev] && excl_pid[dev] != pid)
            return FALSE;
        excl_pid[dev] = pid;
        if (dev == 1)
            show_cursor();
    } else if (excl_pid[dev] == pid)
        excl_end(dev);
    return TRUE;
}

PROCESS_END void input_process_end(DWORD pid)
{
    for (struct cursor_user **p = &cursor_users; *p; p = &(*p)->next) {
        struct cursor_user *u = *p;
        if (u->pid == pid) {
            *p = u->next;
            cursor_count -= u->balance;
            mem_free(u);
            show_cursor();
            break;
        }
    }
    for (int i = 0; i < 2; i++)
        if (excl_pid[i] == pid)
            excl_end(i);
}

/* The DOS mouse driver's movement for DirectInput: running sums of its
 * motion counters (INT 33h AX=0Bh, mickeys) and the buttons. FALSE
 * without a DOS mouse driver (DINPUT then has the kernel's). */
EXPORT BOOL WINAPI W98RW_MouseRaw(LONG *sum, DWORD *buttons)
{
    mouse_init();
    if (!mouse_ok || mouse_kernel)
        return FALSE;               /* DINPUT reads the kernel's queue itself */
    struct rm r = int33(0x0B, 0, 0);
    raw_x += (short)r.ecx;
    raw_y += (short)r.edx;
    sum[0] = raw_x;
    sum[1] = raw_y;
    sum[2] = 0;
    *buttons = int33(3, 0, 0).ebx & 7;
    return TRUE;
}

/* Into ClipCursor's rectangle, or the screen without one: the right and
 * bottom edges win when it is empty, as on Windows 98 SE */
static void pointer_keep_in(int *x, int *y)
{
    RECT r = { 0, 0, scr_w, scr_h };
    if (clip_on)
        r = clip_cur;
    *x = imin(imax(*x, r.left), r.right - 1);
    *y = imin(imax(*y, r.top), r.bottom - 1);
}

static void mouse_moved(int x, int y, int b)
{
    pointer_keep_in(&x, &y);
    if (x != mouse_x || y != mouse_y) {
        mouse_x = x; mouse_y = y;
        mouse_event_at(x, y, -1, b);
    }
}

static void mouse_buttons(int b)
{
    for (int i = 0; i < 3; i++)
        if ((b ^ mouse_btn) & (1 << i))
            mouse_event_at(mouse_x, mouse_y, i * 2 + !(b & (1 << i)), b);
    mouse_btn = b;
}

/* Two thresholds and an acceleration level. The reference SE desktop
 * starts with all three zero. Absolute coordinates bypass this step. */
static void mouse_relative(int *x, int *y, int dx, int dy)
{
    unsigned scale = 1;
    if (mouse_params[2]) {              /* any level but 0 and 2 works as 1 */
        unsigned ax = dx < 0 ? 0u - dx : (unsigned)dx;
        unsigned ay = dy < 0 ? 0u - dy : (unsigned)dy;
        unsigned d = ax > ay ? ax : ay;
        if (d > (unsigned)mouse_params[0]) {
            scale = 2;
            if (mouse_params[2] == 2 && d > (unsigned)mouse_params[1])
                scale = 4;
        }
    }
    /* The speed: that many 32nds of the way (10: all of it), as measured on
     * Windows 98 SE. What is left over counts with the next move. */
    static const u8 speeds[20] = { 1, 2, 4, 8, 12, 16, 20, 24, 28, 32, 40, 48, 56, 64, 72, 80, 88, 96, 104, 112 };
    static int restx, resty, last = 10;
    int sp = mouse_speed();
    if (sp != last)
        restx = resty = 0;
    last = sp;
    restx += dx * (int)scale * speeds[sp - 1];
    resty += dy * (int)scale * speeds[sp - 1];
    *x += restx / 32;
    *y += resty / 32;
    restx %= 32;
    resty %= 32;
}

/* the buttons as the programs see them */
static int buttons_seen(int b) { return mouse_swapped() ? (b & ~3) | (b & 1) << 1 | (b >> 1 & 1) : b; }

static int mouse_away(void) { return dos_screen || excl_pid[1] || input_blocker; }  /* it is not ours now */

/* the moves gathered so far, before something else that comes after them */
struct gathered { int x, y, moved; };
static void moves_done(struct gathered *g)
{
    if (g->moved)
        mouse_moved(g->x, g->y, mouse_btn);
    *g = (struct gathered){ mouse_x, mouse_y, 0 };
}

/* The kernel's events since the last look, in order: the mouse's
 * (mouse_kernel: moves, buttons and the wheel, WM_MOUSEWHEEL to the window
 * with the focus) and, with kin_keys, the keys' */
static void mouse_poll_kernel(void)
{
    struct w98rw_input_event e[32];
    for (int round = 0; round < 8; round++) {
        u32 from = mouse_seq, n = 32, lost = 0;
        if (vendor(W98RW_INPUT_READ, &from, &n, &lost, (u32)e))
            return;
        mouse_seq = from;
        struct gathered g = { mouse_x, mouse_y, 0 };
        int keys = 0;
        for (u32 i = 0; i < n; i++) {
            if (e[i].type == 1 || e[i].type == 2) {
                /* A key pressed on the desktop (Alt+Enter in particular)
                 * can come up after DOS takes the screen. Finish that
                 * press, but leave keys first pressed in DOS to the VM. */
                if (kin_keys > 0 && ((!dos_screen && !input_blocker) || (e[i].type == 2 && kin_down(e[i].code)))) {
                    moves_done(&g);
                    kin_key(e[i].code, e[i].type == 1);
                    keys = 1;
                }
                continue;
            }
            if (e[i].type != 3 || !mouse_kernel)
                continue;
            int b = buttons_seen(e[i].code & 7);
            if (mouse_away()) {
                mouse_btn = b;
                continue;
            }
            mouse_relative(&g.x, &g.y, e[i].dx, e[i].dy);
            g.moved = 1;
            if (b != mouse_btn) {
                moves_done(&g);
                mouse_buttons(b);
            }
            if (e[i].dz) {
                moves_done(&g);
                struct wnd *t = key_target();
                if (t)
                    post_mouse(t, WM_MOUSEWHEEL, MAKEWPARAM(mk_flags(mouse_btn), (WORD)(short)e[i].dz),
                               MAKELPARAM(mouse_x, mouse_y), HTCLIENT);
            }
        }
        moves_done(&g);
        if (keys)
            bios_kbd_flush();
        if (n < 32)
            return;
    }
}

static void mouse_poll(void)
{
    mouse_init();
    if (kin_keys > 0 || mouse_kernel) {
        /* one look at the kernel's queue for both; none while nothing
         * came (the hint page's number), so an empty PeekMessage costs
         * no trip to the kernel */
        if (!kin_next || *kin_next != mouse_seq)
            mouse_poll_kernel();
        if (mouse_kernel)
            return;
    }
    if (!mouse_ok || mouse_away())
        return;
    int x, y, b = buttons_seen(mouse_read(&x, &y));
    mouse_moved(x, y, b);
    mouse_buttons(b);
}

/* A window was shown, hidden, moved, sized or went, or a process ended: the
 * next thread that looks for messages makes a move where the pointer is, so
 * the window now under it sets its shape (WM_SETCURSOR), as Windows does.
 * Else the hourglass of a program that ended stays until the mouse moves
 * (InstallShield's setup), and the arrow stays over a game's full-screen
 * window that takes it away in WM_SETCURSOR (Tomb Raider II). */
PROCESS_END void pointer_recheck(void) { pointer_stale = 1; }

void input_poll(void)
{
    mouse_init();
    kin_init();
    hover_poll();
    if (pointer_stale && desktop && mouse_ok && !excl_pid[1] && !dos_screen) {
        /* by the thread of the window there: another one would wait for it
         * in WM_NCHITTEST and WM_SETCURSOR (a film's thread while the
         * program sleeps) */
        struct wnd *t = capture_w && W(capture_w->h) ? capture_w : window_at(mouse_x, mouse_y);
        if (!t || !t->tid || t->tid == MET()) {
            int pending = pointer_stale;
            pointer_stale = pending >= CURSOR_PENDING ? pending + 1 : 0;
            if (pending < CURSOR_LIMIT)
                mouse_event_at(mouse_x, mouse_y, -1, mouse_btn);
            if (pointer_stale > CURSOR_PENDING)
                pointer_stale = 0;
        } else if (pointer_stale == 1) {
            pointer_stale = 2;
            wake(t->tid);
        }
    }
    if (kin_keys > 0) {
        mouse_poll();               /* the keys come with the mouse's events */
        if (!dos_screen)
            kin_repeat();
        return;
    }
    kbd_poll_bios();
    mouse_poll();
}

void show_cursor(void)
{
    if (desktop)
        gdi_cursor(mouse_x, mouse_y, mouse_ok && cursor_count >= 0 && !excl_pid[1] && !dos_screen);
}

EXPORT BOOL WINAPI GetCursorPos(POINT *p) { mouse_init(); p->x = mouse_x; p->y = mouse_y; return TRUE; }
EXPORT BOOL WINAPI SetCursorPos(int x, int y)
{
    mouse_init();
    pointer_keep_in(&x, &y);
    int moved = x != mouse_x || y != mouse_y;
    mouse_x = x; mouse_y = y;
    if (moved && desktop)
        mouse_event_at(x, y, -1, mouse_btn);    /* a move as any other: WM_SETCURSOR, WM_MOUSEMOVE */
    if (mouse_ok && !mouse_kernel)
        int33(4, x, y);
    show_cursor();
    return TRUE;
}
EXPORT BOOL WINAPI GetCursorInfo(PCURSORINFO ci)
{
    if (!ci || ci->cbSize != sizeof *ci)
        return FALSE;
    mouse_init();
    ci->flags = cursor_count >= 0 ? CURSOR_SHOWING : 0;
    ci->hCursor = GetCursor();
    ci->ptScreenPos = (POINT){ mouse_x, mouse_y };
    return TRUE;
}
EXPORT int WINAPI ShowCursor(BOOL on)
{
    DWORD pid = ME();
    struct cursor_user *u = cursor_users;
    while (u && u->pid != pid)
        u = u->next;
    if (!u) {
        u = mem_alloc(sizeof *u);
        if (!u)
            return cursor_count;
        *u = (struct cursor_user){ cursor_users, pid, 0 };
        cursor_users = u;
    }
    int delta = on ? 1 : -1;
    u->balance += delta;
    cursor_count += delta;
    show_cursor();
    if (cursor_count == (on ? 0 : -1))
        ev(on ? EVENT_OBJECT_SHOW : EVENT_OBJECT_HIDE, NULL, OBJID_CURSOR, 0);
    return cursor_count;
}
EXPORT BOOL WINAPI ClipCursor(const RECT *r)
{
    clip_on = r != NULL;
    if (r) clip_cur = *r;
    return SetCursorPos(mouse_x, mouse_y);  /* into the rectangle at once */
}
EXPORT BOOL WINAPI GetClipCursor(RECT *r)
{
    if (clip_on) *r = clip_cur;
    else rc_set(r, 0, 0, scr_w, scr_h);
    return TRUE;
}
EXPORT void WINAPI mouse_event(DWORD f, DWORD dx, DWORD dy, DWORD data, ULONG_PTR x)
{
    if (input_blocker)
        return;
    mouse_init();
    pointer_extra = x;
    if (f & MOUSEEVENTF_MOVE) {
        if (f & MOUSEEVENTF_ABSOLUTE) { mouse_x = (int)(dx * (DWORD)scr_w / 65536); mouse_y = (int)(dy * (DWORD)scr_h / 65536); }
        else mouse_relative(&mouse_x, &mouse_y, (int)dx, (int)dy);
        pointer_keep_in(&mouse_x, &mouse_y);
        mouse_event_at(mouse_x, mouse_y, -1, mouse_btn);
    }
    for (int ev = 0; ev < 6; ev++)      /* MOUSEEVENTF_LEFTDOWN, _LEFTUP, _RIGHTDOWN ... _MIDDLEUP */
        if (f & (MOUSEEVENTF_LEFTDOWN << ev)) {
            int bit = 1 << ev / 2;
            mouse_btn = ev & 1 ? mouse_btn & ~bit : mouse_btn | bit;
            mouse_event_at(mouse_x, mouse_y, ev, mouse_btn);
        }
    pointer_extra = 0;
}

/* the screen has a new mode: ClipCursor's rectangle is no more; centre: the
 * pointer goes to the middle. Either way the window under it sets its shape
 * again, also as the desktop's mode comes back (Tomb Raider II after a film). */
void mouse_screen(int centre)
{
    clip_on = 0;
    if (centre) {
        mouse_x = scr_w / 2;
        mouse_y = scr_h / 2;
    }
    pointer_recheck();
    pointer_keep_in(&mouse_x, &mouse_y);
    mouse_restore();
}

/* the buttons down now (size_move: let go while nobody looked) */
int mouse_buttons_down(void) { return mouse_btn; }
