/* USER32.DLL for win98rw: the calls of Windows 98's USER32 that few
 * programs know (tools/apigap.py): places of several monitors, dragging
 * an object from window to window, input held back, temporary system
 * colours, the pointer's last places, device notifications and the small
 * change. What each does is Windows 98 SE's (APIPROBE, group user;
 * docs/testing/win32.md, "Less common exports of USER32").
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"

/* ----------------------------------------------- monitors side by side */

#define ALIGN_NO_GRID 1
#define ALIGN_AS_IS 2                   /* they may overlap and have gaps */
#define ALIGN_GAPS 4                    /* they may have gaps */

/* to the nearest multiple of 8, down from the middle */
static LONG grid(LONG v) { return (v + 3) & ~7; }

/* r out of the way of o, on the side that takes the smaller part of it */
static int part(RECT *r, const RECT *o)
{
    LONG x = imin(r->right, o->right) - imax(r->left, o->left), y = imin(r->bottom, o->bottom) - imax(r->top, o->top);
    if (x <= 0 || y <= 0)
        return 0;
    LONG w = o->right - o->left, h = o->bottom - o->top;
    if ((double)x * h <= (double)y * w)
        rc_off(r, r->left + r->right >= o->left + o->right ? o->right - r->left : o->left - r->right, 0);
    else
        rc_off(r, 0, r->top + r->bottom >= o->top + o->bottom ? o->bottom - r->top : o->top - r->bottom);
    return 1;
}

/* The first rectangle goes to 0, 0 and the others keep their places to
 * it, on a grid of 8 (their sizes too); one after the other they are taken apart and
 * brought together. Which one is the primary (Windows 98 has a parameter
 * for it) changes nothing there. */
EXPORT BOOL WINAPI AlignRects(RECT *r, DWORD n, DWORD primary, DWORD f)
{
    (void)primary;
    if (!r || !n)
        return TRUE;
    LONG x = r[0].left, y = r[0].top;
    for (DWORD i = 0; i < n; i++) {
        rc_off(&r[i], -x, -y);
        if (!(f & ALIGN_NO_GRID)) {
            LONG gx = grid(r[i].left), gy = grid(r[i].top);
            rc_set(&r[i], gx, gy, gx + grid(r[i].right - r[i].left), gy + grid(r[i].bottom - r[i].top));
        }
    }
    if (f & ALIGN_AS_IS)
        return TRUE;
    for (DWORD i = 1; i < n; i++) {
        for (int guard = 0, again = 1; again && guard < 16; guard++) {
            again = 0;
            for (DWORD k = 0; k < i; k++)
                again |= part(&r[i], &r[k]);
        }
        if (f & ALIGN_GAPS)
            continue;
        LONG best = 0x7FFFFFFF, bx = 0, by = 0;
        for (DWORD k = 0; k < i; k++) {         /* to the nearest of those that have their place */
            LONG dx = r[k].left > r[i].right ? r[k].left - r[i].right : r[k].right < r[i].left ? r[k].right - r[i].left : 0;
            LONG dy = r[k].top > r[i].bottom ? r[k].top - r[i].bottom : r[k].bottom < r[i].top ? r[k].bottom - r[i].top : 0;
            LONG d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
            if (d < best)
                best = d, bx = dx, by = dy;
        }
        rc_off(&r[i], bx, by);
    }
    return TRUE;
}

/* -------------------------------------------------- dragging an object */

/* Windows 3's own drag and drop (File Manager): the messages have no
 * names in the present SDK */
enum { WM_DROPOBJECT = 0x22A, WM_QUERYDROPOBJECT, WM_BEGINDRAG, WM_DRAGLOOP, WM_DRAGSELECT, WM_DRAGMOVE };

struct drag { DROPSTRUCT d; HWND over; int ok, nc; };

/* the pointer is at p: who is there, and does it take the object? */
static void drag_look(struct drag *g, HWND parent, POINT p, HCURSOR cur)
{
    HWND from = g->d.hwndSource, was = g->over;
    DROPSTRUCT old = g->d;
    int hit = HTCLIENT;
    struct wnd *t = window_hit(p.x, p.y, 1, &hit);
    g->over = t && (parent == desktop->h || t->h == parent || IsChild(parent, t->h)) ? t->h : NULL;
    g->ok = 0;
    g->nc = hit != HTCLIENT;
    if (g->over) {
        g->d.hwndSink = g->over;
        g->d.ptDrop = p;
        ScreenToClient(g->over, &g->d.ptDrop);
        g->ok = SendMessageA(g->over, WM_QUERYDROPOBJECT, (WPARAM)g->nc, (LPARAM)&g->d) != 0 && W(g->over);
    }
    if (!g->ok) {
        g->over = NULL;
        g->d.hwndSink = NULL;
        g->d.ptDrop = p;
    }
    if (W(from))
        SendMessageA(from, WM_DRAGLOOP, (WPARAM)g->ok, (LPARAM)&g->d);
    SetCursor(g->ok ? cur : LoadCursorA(NULL, (LPCSTR)IDC_NO));
    if (was != g->over) {
        if (W(was))
            SendMessageA(was, WM_DRAGSELECT, FALSE, (LPARAM)&old);
        if (W(g->over))
            SendMessageA(g->over, WM_DRAGSELECT, TRUE, (LPARAM)&g->d);
    } else if (W(g->over))
        SendMessageA(g->over, WM_DRAGMOVE, 0, (LPARAM)&g->d);
}

/* until the button is let go: what the window there answers to
 * WM_DROPOBJECT, 0 when none takes it or after Esc */
EXPORT DWORD WINAPI DragObject(HWND parent, HWND from, UINT fmt, ULONG_PTR data, HCURSOR cur)
{
    struct drag g;
    DWORD r = 0;
    int done = 0;
    memset(&g, 0, sizeof g);
    if (!W(from))
        return 0;
    if (!W(parent))
        parent = desktop->h;
    g.d.hwndSource = from;
    g.d.wFmt = fmt;
    g.d.dwData = data;
    HCURSOR was = SetCursor(cur);
    SetCapture(from);
    while (!done && W(from) && GetCapture() == from) {
        MSG m;
        if (!PeekMessageA(&m, NULL, 0, 0, PM_NOREMOVE) && !(mouse_buttons_down() & 3)) {
            m.message = WM_LBUTTONUP;   /* let go while nobody looked */
            m.pt.x = mouse_x;
            m.pt.y = mouse_y;
        } else if (!GetMessageA(&m, NULL, 0, 0)) {
            PostQuitMessage((int)m.wParam);
            break;
        }
        switch (m.message) {
        case WM_LBUTTONUP: case WM_RBUTTONUP: case WM_NCLBUTTONUP: case WM_NCRBUTTONUP:
            done = 1;
            /* fall through */
        case WM_MOUSEMOVE: case WM_NCMOUSEMOVE:
            drag_look(&g, parent, m.pt, cur);
            break;
        case WM_KEYDOWN: case WM_SYSKEYDOWN:
            if (m.wParam == VK_ESCAPE)
                done = 2;
            break;
        case WM_KEYUP: case WM_SYSKEYUP: case WM_CHAR: case WM_SYSCHAR:
            break;
        default:
            DispatchMessageA(&m);
        }
    }
    if (GetCapture() == from)
        ReleaseCapture();
    SetCursor(was);
    if (done == 1 && g.ok && W(g.over))
        r = (DWORD)SendMessageA(g.over, WM_DROPOBJECT, (WPARAM)from, (LPARAM)&g.d);
    return r;
}

/* ----------------------------------------------------- input held back */

DWORD input_blocker;                    /* the thread that holds it back (msg.c looks); 0: nobody */

EXPORT BOOL WINAPI BlockInput(BOOL on)
{
    DWORD me = MET();
    if (input_blocker && input_blocker != me) {
        SetLastError(ERROR_SUCCESS);    /* Windows 98 sets 0, no error */
        return FALSE;
    }
    BOOL r = !on != !input_blocker;     /* FALSE: it was so already */
    input_blocker = on ? me : 0;
    return r;
}

/* ------------------------------------------------- the pointer's places */

static struct { int x, y; DWORD t; ULONG_PTR extra; } places[64];
static int last_place;                  /* all 64 count from the start, empty ones at 0, 0 */
ULONG_PTR pointer_extra;                /* mouse_event's own value, while it runs */

void pointer_place(int x, int y)
{
    if (places[last_place].x == x && places[last_place].y == y)
        return;
    last_place = (last_place + 1) & 63;
    places[last_place].x = x;
    places[last_place].y = y;
    places[last_place].t = GetTickCount();
    places[last_place].extra = pointer_extra;
}

/* The places up to the one asked about, the newest first. Windows 98
 * returns the error's number instead of -1 for bad arguments. */
EXPORT int WINAPI GetMouseMovePoints(UINT cb, LPMOUSEMOVEPOINT in, LPMOUSEMOVEPOINT out, int n, DWORD res)
{
    if (cb != sizeof *in || !in || !out || res != GMMP_USE_DISPLAY_POINTS)
        return ERROR_INVALID_PARAMETER;
    for (int i = 0; i < 64; i++) {
        int at = (last_place - i) & 63;
        if (places[at].x != in->x || places[at].y != in->y || (in->time && places[at].t != in->time))
            continue;
        int k = 0;
        for (; k < n && i < 64; k++, i++) {
            at = (last_place - i) & 63;
            out[k].x = places[at].x;
            out[k].y = places[at].y;
            out[k].time = places[at].t;
            out[k].dwExtraInfo = places[at].extra;
        }
        return k;
    }
    return -1;
}

/* ------------------------------------------------- device notifications */

#define DEVTYP_INTERFACE 5              /* DBT_DEVTYP_DEVICEINTERFACE */
static struct notify { struct notify *next; HWND h; DWORD pid; } *notifies;

/* Only for one class of device interfaces and a window. No driver of ours
 * tells of interfaces that come and go, so nothing is ever sent. */
EXPORT HANDLE WINAPI RegisterDeviceNotificationA(HANDLE h, LPVOID filter, DWORD flags)
{
    const DWORD *f = filter;
    if (!W(h) || !f || flags) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    if (f[0] != 32 || f[1] != DEVTYP_INTERFACE) {
        SetLastError(ERROR_INVALID_DATA);
        return NULL;
    }
    struct notify *n = mem_alloc(sizeof *n);
    if (!n)
        return NULL;
    n->h = h;
    n->pid = ME();
    n->next = notifies;
    notifies = n;
    SetLastError(ERROR_SUCCESS);
    return n;
}

EXPORT BOOL WINAPI UnregisterDeviceNotification(HANDLE h)
{
    for (struct notify **p = &notifies; *p; p = &(*p)->next)
        if (*p == h) {
            *p = (*p)->next;
            mem_free(h);
            SetLastError(ERROR_SUCCESS);    /* as Windows 98 */
            return TRUE;
        }
    SetLastError(ERROR_INVALID_DATA);
    return FALSE;
}

/* ------------------------------------------- names of old import libraries */
#undef IsDialogMessage
#undef TranslateAccelerator
#undef CallMsgFilter
EXPORT BOOL WINAPI IsDialogMessage(HWND d, LPMSG m) { return IsDialogMessageA(d, m); }
EXPORT int WINAPI TranslateAccelerator(HWND h, HACCEL a, LPMSG m) { return TranslateAcceleratorA(h, a, m); }
EXPORT BOOL WINAPI CallMsgFilter(LPMSG m, int code) { return CallMsgFilterA(m, code); }

/* Win32 queues grow as needed: the size a program asks for is enough */
EXPORT BOOL WINAPI SetMessageQueue(int n) { return n > 0; }

EXPORT VOID WINAPI SetLastErrorEx(DWORD e, DWORD type) { (void)type; SetLastError(e); }

/* the last value set for the thread's messages (GetMessageExtraInfo) */
static LPARAM extra_info;
EXPORT LPARAM WINAPI SetMessageExtraInfo(LPARAM v)
{
    LPARAM old = extra_info;
    extra_info = v;
    return old;
}
LPARAM msg_extra_info(void) { return extra_info; }

EXPORT DWORD WINAPI InSendMessageEx(LPVOID r)
{
    (void)r;
    return InSendMessage() ? ISMEX_SEND : ISMEX_NOSEND;
}

/* ------------------------------------------------------- small calls */

/* any thread's desktop is this one */
EXPORT HDESK WINAPI GetThreadDesktop(DWORD tid) { return (HDESK)0x12345678; }
EXPORT BOOL WINAPI SetThreadDesktop(HDESK d) { return TRUE; }

/* what GetWindowModuleFileNameA says, and with the 0 at its end counted */
EXPORT UINT WINAPI GetWindowModuleFileNameW(HWND h, LPWSTR out, UINT n)
{
    char a[MAX_PATH] = "";
    if (W(h))
        GetWindowModuleFileNameA(h, a, sizeof a);
    return (UINT)MultiByteToWideChar(CP_ACP, 0, a, -1, out, (int)n);
}

/* the next (0) or the previous (1) window beside h, on top of the first the last */
EXPORT HWND WINAPI GetNextQueueWindow(HWND h, int back)
{
    HWND n = GetWindow(h, back ? GW_HWNDPREV : GW_HWNDNEXT);
    return n ? n : GetWindow(h, back ? GW_HWNDLAST : GW_HWNDFIRST);
}

/* the window's thread does it when it looks for a message (msg.c) */
EXPORT BOOL WINAPI ShowWindowAsync(HWND h, int cmd) { return W(h) && post(h, WM_SHOWASYNC, (WPARAM)cmd, 0); }

/* Windows 98 SE never says so of a Win32 thread, however long it sleeps */
EXPORT BOOL WINAPI IsHungThread(DWORD tid) { return FALSE; }
/* no sleep has begun, and none ended by itself, while a program can ask */
EXPORT BOOL WINAPI HasSystemSleepStarted(void) { return FALSE; }
EXPORT BOOL WINAPI UserIsSystemResumeAutomatic(void) { return FALSE; }

/* there is no network whose capabilities could be known */
EXPORT DWORD WINAPI RegisterNetworkCapabilities(DWORD mask, DWORD bits)
{
    static DWORD can;                   /* mask says which bits change; TRUE: none is set now */
    can = (can & ~mask) | (bits & mask);
    if (can)
        SetLastError(ERROR_SUCCESS);
    return !can;
}

/* the debugging version of Windows alone looks at it */
EXPORT VOID WINAPI SetDebugErrorLevel(DWORD level) { }
/* the shell's sounds by number: without a sound for one (none is set here) it says 0 */
EXPORT BOOL WINAPI PlaySoundEvent(int i) { return i < 0; }
/* for Windows 98's own power driver and WINOLDAP, which we do not have */
EXPORT DWORD WINAPI UserSetDeviceHoldState(DWORD a, DWORD b) { return 0; }
EXPORT DWORD WINAPI UserTickleTimer(DWORD a) { return 0; }
EXPORT DWORD WINAPI WinOldAppHackoMatic(DWORD a) { return 0; }

/* a process (tid 0) or a thread ends */
PROCESS_END void rare_end(DWORD pid, DWORD tid)
{
    if (tid) {
        if (input_blocker == tid)
            input_blocker = 0;
        return;
    }
    for (struct notify **p = &notifies, *n; (n = *p) != NULL; )
        if (n->pid == pid) {
            *p = n->next;
            mem_free(n);
        } else
            p = &n->next;
}
