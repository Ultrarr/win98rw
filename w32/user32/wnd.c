/* USER32.DLL for win98rw: window classes, windows, z-order, visible
 * regions, painting and the default window procedure with Windows 98
 * style frames and captions.
 *
 * Windows live in screen coordinates (wr: whole window, cr: client area).
 * A window's visible region is its rectangle, cut to the client areas of
 * its ancestors, minus every visible sibling above it (and above each
 * ancestor); WS_CLIPCHILDREN also takes the children out. Moving, showing
 * or hiding a window "exposes" screen areas: everything under them gets
 * invalidated and repaints through WM_NCPAINT, WM_ERASEBKGND and WM_PAINT.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "user.h"
#include "ddepriv.h"
#include "../lib/ahead.h"

static struct dyntab wn_tab = DYNTAB_INIT(struct wnd *, MAX_WND);
#define wins ((struct wnd **)wn_tab.base)
static int wins_top = 1;        /* no slot from here on was ever used: scans stop here */
struct wnd *desktop;
struct wnd *active_w, *focus_w, *capture_w;
static struct cls *classes;
static DWORD first_pid;             /* the desktop's process: the first one */
static ATOM next_atom = 0xC100;

HDC (WINAPI *gdi_screen_dc)(HWND);
void (WINAPI *gdi_set_vis)(HDC, int, int, const RECT *, int);
static void (WINAPI *gdi_track_vis)(HDC, HWND, int, const RECT *);
static void (WINAPI *gdi_vis_part)(HDC, const RECT *, int);
/* counts the changes of where windows are and which show (places, sizes,
 * order, shown or hidden): a window DC whose visible part is older is
 * recomputed on its next use (GDI32 dc_get), so a DC taken before
 * ShowWindow or before a move draws where the window is now, as in
 * Windows. InstallShield 5 takes its wizard panel's DC before showing it. */
static volatile u32 vis_gen = 1;
void (WINAPI *gdi_reset_dc)(HDC);
HWND (WINAPI *gdi_dc_window)(HDC);
BOOL (WINAPI *gdi_hold_dc)(HDC, int);
void (WINAPI *gdi_cursor)(int, int, int);
void (WINAPI *gdi_text_ahead)(HDC, LPCSTR, int);
BOOL (WINAPI *gdi_text_info)(HDC, LPCSTR, int, struct w98rw_text *);
void (WINAPI *gdi_text_line)(HDC, int, int, int);
void (WINAPI *gdi_cursor_shape)(const BYTE *, const BYTE *, int, int);
void (WINAPI *gdi_screen_size)(int *, int *);
int (WINAPI *gdi_rgn_rects)(HRGN, RECT *, int);
BOOL (WINAPI *gdi_fill)(HDC, const RECT *, HBRUSH);
BOOL (WINAPI *gdi_focus)(HDC, const RECT *);
int scr_w = 640, scr_h = 480;

/* SetWindowPos flags that the SDK's header does not name */
#define SWP_STATECHANGED 0x8000u        /* minimized, maximized or restored */
#define SAME_CLIENT (SWP_NOCLIENTSIZE | SWP_NOCLIENTMOVE)

#define H2I(h) ((((u32)(h)) - 0x4000) >> 2)
#define I2H(i) ((HWND)(0x4000 + ((u32)(i) << 2)))

int fail(DWORD error)
{
    SetLastError(error);
    return FALSE;
}

struct wnd *W(HWND h)
{
    /* the most called function here: one comparison also catches h < 0x4000 */
    u32 i = (u32)h - 0x4000;
    struct wnd *w;
    if ((i & 3) || (i >>= 2) >= wn_tab.cap || !(w = wins[i]) || w->destroying > 1)
        return NULL;
    return w;
}

struct wnd *root_of(struct wnd *w)
{
    while (w && ISCHILD(w))
        w = w->parent;
    return w;
}

/* w's rectangle in the coordinates of its parent */
static RECT in_parent(const struct wnd *w)
{
    RECT r = w->wr;
    rc_off(&r, -w->parent->cr.left, -w->parent->cr.top);
    return r;
}

/* WM_SIZE and WM_MOVE, as w is now */
static void send_size(struct wnd *w)
{
    SendMessageA(w->h, WM_SIZE, w->iconic ? SIZE_MINIMIZED : (w->style & WS_MAXIMIZE) ? SIZE_MAXIMIZED : SIZE_RESTORED,
                 w->iconic ? 0 : MAKELPARAM(rc_w(&w->cr), rc_h(&w->cr)));
}
static void send_place(struct wnd *w)
{
    SendMessageA(w->h, WM_MOVE, 0, MAKELPARAM(w->cr.left - w->parent->cr.left, w->cr.top - w->parent->cr.top));
}

/* These operations share the private window table and visibility generation. */
#include "wnd/class.inc"
#include "wnd/geometry.inc"
static void saves_above_list(struct wnd *w, const struct rl *l);
static int saves_quiet;
static void saves_above(struct wnd *w, const RECT *r);
#include "wnd/update.inc"
static int nc_hears(struct wnd *w);
static void nc_send(struct wnd *w, HRGN part);
#include "wnd/paint.inc"
#include "wnd/saves.inc"
#include "wnd/frame.inc"
#include "wnd/position.inc"
#include "wnd/activate.inc"
#include "wnd/lifetime.inc"
#include "wnd/query.inc"
#include "wnd/titlebar.inc"
#include "wnd/defproc.inc"

/* the desktop: its background */
static LRESULT WINAPI desktop_proc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_ERASEBKGND) {
        RECT r;
        GetClientRect(h, &r);
        FillRect((HDC)wp, &r, sysbrush(COLOR_BACKGROUND));
        return 1;
    }
    LRESULT result = DefWindowProcA(h, m, wp, lp);
    /* SE stores the text but its desktop procedure returns zero. */
    return m == WM_SETTEXT ? 0 : result;
}

void *sys_proc(const char *dll, const char *name)
{
    HMODULE m = GetModuleHandleA(dll);
    return m ? (void *)GetProcAddress(m, name) : NULL;
}

/* also before wnd_init: GetSysColorBrush needs no window */
HGDIOBJ gdi_share(HGDIOBJ h)
{
    static HGDIOBJ (WINAPI *share)(HGDIOBJ);
    if (!share)
        share = GDI_PROC("GdiShare");
    return share && h ? share(h) : h;
}

void gdi_link(void)
{
    static const struct { void *to; const char *name; } calls[] = {
        { &gdi_screen_dc, "W98RW_GdiScreenDC" },
        { &gdi_set_vis, "W98RW_GdiSetVis" },
        { &gdi_reset_dc, "W98RW_GdiResetDC" },
        { &gdi_dc_window, "W98RW_GdiDCWindow" },
        { &gdi_hold_dc, "W98RW_GdiHoldDC" },
        { &gdi_cursor, "W98RW_GdiCursor" },
        { &gdi_text_ahead, "W98RW_GdiTextAhead" },
        { &gdi_text_info, "W98RW_GdiTextInfo" },
        { &gdi_text_line, "W98RW_GdiTextLine" },
        { &gdi_cursor_shape, "W98RW_GdiCursorShape" },
        { &gdi_screen_size, "W98RW_GdiScreenSize" },
        { &gdi_rgn_rects, "W98RW_GdiRgnRects" },
        { &gdi_fill, "W98RW_GdiFill" },
        { &gdi_focus, "W98RW_GdiFocus" },
        { &gdi_track_vis, "W98RW_GdiTrackVis" },
        { &gdi_vis_part, "W98RW_GdiVisPart" },
    };
    HMODULE g = GetModuleHandleA("GDI32.DLL");
    for (unsigned i = 0; i < sizeof calls / sizeof *calls; i++)
        *(FARPROC *)calls[i].to = GetProcAddress(g, calls[i].name);
    void (WINAPI *hook)(const volatile u32 *, void (WINAPI *)(HDC, HWND, int, const RECT *)) = GDI_PROC("GdiVisHook");
    if (hook)
        hook(&vis_gen, vis_refresh);
    void (WINAPI *over)(const volatile u32 *, int (WINAPI *)(HWND, const RECT *)) = GDI_PROC("GdiOverHook");
    if (over)
        over(&nsaves, saves_drawn);
    void (WINAPI *fg)(BOOL (WINAPI *)(HWND), void (WINAPI *)(HWND)) = GDI_PROC("GdiForegroundHook");
    if (fg)
        fg(in_foreground, palette_tell);
}

/* the screen, the desktop window and the built-in classes come on first use */
void wnd_init(void)
{
    if (desktop)
        return;
    gdi_link();
    gdi_screen_size(&scr_w, &scr_h);
    register_builtin("#32769", desktop_proc, CS_DBLCLKS, 0, NULL);
    ctl_register();
    struct wnd *w = mem_alloc(sizeof *w);
    wnd_set_text(w, NULL);
    dyntab_grow(&wn_tab, 1);
    wins[0] = w;
    w->h = I2H(0);
    w->cls = cls_find("#32769");
    w->style = WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
    w->proc = desktop_proc;
    first_pid = ME();
    rc_set(&w->wr, 0, 0, scr_w, scr_h);
    w->cr = w->wr;
    desktop = w;
    w->need_nc = 0;
    for (struct cls *c = classes; c; c = c->next)
        if (c->builtin && !c->wc.hCursor)
            c->wc.hCursor = LoadCursorA(NULL, strcmp_(c->name, "Edit") ? IDC_ARROW : IDC_IBEAM);  /* the text cursor over edits */
    invalidate(w, NULL, 1, 0);
    /* the desktop's depth, before DirectDraw changes it (GDI draws in
     * DirectDraw's mode then: WM_DISPLAYCHANGE compares with this) */
    HDC dc = GetDC(NULL);
    if (dc) {
        scr_bpp = GetDeviceCaps(dc, BITSPIXEL);
        ReleaseDC(NULL, dc);
    }
}

/* messages whose parameters are numbers, handles or what xsend copies:
 * safe to hand to a thread in another address space. The others (control
 * messages, WM_NOTIFY, owner draw, WM_USER to 0BFFFh) may point into the
 * sender's memory. Registered messages (0C000h up) are how programs talk
 * to each other: their parameters are passed on as numbers, as in Windows
 * (an InstallShield 3 setup broadcasts one to the dialog of its 32-bit
 * engine). */
static int xsend_ok(UINT m)
{
    switch (m) {
    case WM_CREATE: case WM_NCCREATE: case WM_DRAWITEM: case WM_MEASUREITEM: case WM_DELETEITEM:
    case WM_COMPAREITEM: case WM_NOTIFY: case WM_HELP: case WM_NEXTMENU: case WM_SIZING: case WM_MOVING:
    case WM_MDICREATE: case WM_GETDLGCODE: case WM_ASKCBFORMATNAME:
        return 0;
    }
    return m < 0xB0 || (m >= WM_KEYFIRST && m < 0x140) || (m >= WM_MOUSEFIRST && m < WM_USER) || m >= 0xC000;
}

/* USER32's own messages to windows (activation, focus, sizes, text,
 * broadcasts) do not wait for a thread that is not responding: they give
 * up at once and the answer is 0, so that one hung program does not stop
 * the desktop, the taskbar or the program that activates another window.
 * A program's own SendMessage waits as long as it takes, as in Windows. */
/* a shared procedure that is not its class's own: a subclass (COMCTL32's
 * tooltips subclass a program's window this way) that passes the message
 * on to the procedure it replaced, which may be the program's own code */
static int subclassed(struct wnd *w)
{
    return w->cls && w->proc != w->cls->wc.lpfnWndProc;
}

/* a dialog box: DefDlgProc calls the program's dialog procedure first,
 * with every message */
static int has_dlgproc(struct wnd *w)
{
    return w->proc == DefDlgProcA && w->nextra >= DWL_DLGPROC + 4 && IS_PRIVATE(*(DLGPROC *)(w->extra + DWL_DLGPROC));
}

LRESULT wsend(struct wnd *w, UINT m, WPARAM wp, LPARAM lp)
{
    LRESULT r = 0;
    wsend_x(w, m, wp, lp, SMTO_ABORTIFHUNG, INFINITE, &r);
    return r;
}

int wsend_x(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, UINT f, UINT ms, LRESULT *r)
{
    *r = 0;
    if (!w->proc)
        return 1;
    /* a window's procedure runs in the window's own thread, as in Windows.
     * One of ours for a window of another process does when the message
     * carries no pointer xsend could not copy (else it runs here): our
     * procedures may call that process's code (the dialog procedure from
     * DefDlgProc, the old procedure from a subclass), which is not in this
     * address space. */
    if (w->tid && w->tid != MET() &&
        (IS_PRIVATE(w->proc) || w->pid == ME() || xsend_ok(m) || subclassed(w) || has_dlgproc(w)))
        return xsend(w, m, wp, lp, f, ms, r);
    *r = w->proc(w->h, m, wp, lp);
    return 1;
}

/* SendNotifyMessage, SendMessageCallback: a window of another thread
 * gets the message in its own thread, as in Windows, and the sender does
 * not wait; whatever the procedure is, since the sender is not there to
 * lend it its address space. FALSE only when no message slot was free. */
BOOL wsend_async(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d)
{
    /* With a null callback SE reserves data == 1 for queued delivery
     * even within the sending thread. Other values are synchronous. */
    if (w->proc && w->tid && (w->tid != MET() || (!cb && d == 1))) {
        if (xsend_async(w, m, wp, lp, cb, d))
            return TRUE;
        return fail(ERROR_NOT_ENOUGH_QUOTA);
    }
    LRESULT r = 0;
    wsend_x(w, m, wp, lp, 0, INFINITE, &r);
    if (cb)
        cb(w->h, m, d, r);
    return TRUE;
}

/* the windows of a process (tid 0) or a thread that ended are destroyed,
 * here in the caller's thread. The program's procedures hear nothing of
 * it, however it ended, as on Windows 98 SE (EXITPROB): the memory of
 * another process is not ours, and in our own the program is past its
 * end, perhaps because its procedures used up the stack. */
#define GONE(w) (tid ? (w)->tid == tid : (w)->pid == pid)
PROCESS_END static void end_windows(DWORD pid, DWORD tid)
{
    menu_end(pid, tid);             /* first: destroying its windows looks at the menu */
    u8 few[256], *doomed = few;
    if (wins_top > (int)sizeof few && !(doomed = mem_alloc_raw((unsigned)wins_top)))
        doomed = few;               /* no memory: only the first ones go now */
    int top = doomed == few && wins_top > (int)sizeof few ? (int)sizeof few : wins_top;
    for (int i = 1; i < top; i++) {
        struct wnd *w = wins[i];
        doomed[i] = w && GONE(w);
        /* When a thread goes, the children under its windows go too. SE
         * does not run the application procedures of its descendants
         * in other threads of the same process. */
        if (!tid || !w || doomed[i])
            continue;
        for (struct wnd *p = w; ISCHILD(p) && p->parent && p->parent != desktop; ) {
            p = p->parent;
            if (p->tid == tid && p->pid == w->pid) {
                doomed[i] = 1;
                break;
            }
        }
    }
    for (int i = 1; i < top; i++) {
        if (!doomed[i])
            continue;
        struct wnd *w = wins[i];
        if (tid && ISCHILD(w)) {
            w->exstyle |= WS_EX_NOPARENTNOTIFY;
            if (focus_w == w)
                focus_w = NULL;
        }
        if (IS_PRIVATE(w->proc))
            w->proc = DefWindowProcA;
        if (w->proc == DefDlgProcA && w->nextra >= DWL_DLGPROC + 4)
            *(u32 *)(w->extra + DWL_DLGPROC) = 0;
        w->tid = MET();             /* nothing waits for the ended thread */
    }
    msg_end(pid, tid);
    for (int again = 1; again; ) {
        again = 0;
        for (int i = 1; i < top; i++) {
            struct wnd *w = wins[i];
            if (w && doomed[i] && !w->destroying &&
                (w->parent == desktop || (int)H2I(w->parent->h) >= top || !doomed[H2I(w->parent->h)])) {
                destroy_window(w->h);
                again = 1;
            }
        }
    }
    if (doomed != few)
        mem_free(doomed);
}

/* KERNEL32: process pid ends. Its windows are destroyed, its classes,
 * messages and timers go. */
PROCESS_END_ENTRY EXPORT void WINAPI W98RW_UserProcessEnd(DWORD pid)
{
    input_process_end(pid);         /* ShowCursor can precede the first window */
    if (keys_locked == pid)
        keys_locked = 0;
    clip_end(pid, 0);
    if (!desktop)
        return;
    wake(0);                        /* its senders and receivers go on */
    ddeml_end(pid, 0);              /* its DDE partners hear that it is gone */
    end_windows(pid, 0);
    batches_end(pid);
    dc_regions_end(pid);
    pointer_recheck();
    for (struct cls **pp = &classes; *pp; ) {
        struct cls *c = *pp;
        if (c->pid == pid) {
            *pp = c->next;
            mem_free(c);
        } else {
            pp = &c->next;
        }
    }
    icons_end(pid);                 /* the icons from its EXE and DLLs */
    /* its 256-colour palette goes out of the hardware with it */
    static const DWORD *pal_pid;    /* read here: GDI32's code is not touched for nothing */
    if (!pal_pid)
        pal_pid = GDI_PROC("GdiPalettePid");
    if (!pal_pid || *pal_pid != pid)
        return;
    int (WINAPI *pal_end)(DWORD) = GDI_PROC("GdiPaletteProcessEnd");
    if (pal_end && pal_end(pid))
        RedrawWindow(desktop->h, NULL, NULL, RDW_WHOLE), palette_tell(desktop->h);
}

/* KERNEL32: thread tid ends and its process goes on. Its windows are
 * destroyed and its messages and timers go, as in Windows. */
PROCESS_END EXPORT void WINAPI W98RW_UserThreadEnd(DWORD tid)
{
    wake(0);
    if (tid)
        clip_end(0, tid);
    if (desktop && tid) {
        ddeml_end(0, tid);
        end_windows(0, tid);
    }
}

/* the screen is ours again (a full-screen DOS program had it): set the
 * video mode and palette again and repaint every window */
EXPORT void WINAPI W98RW_UserScreenRestored(void)
{
    wnd_init();
    void (WINAPI *restore)(void) = GDI_PROC("GdiRestoreMode");
    if (restore)
        restore();
    mouse_restore();
    RedrawWindow(desktop->h, NULL, NULL, RDW_WHOLE);
}

/* ------------------------------------------- MFC 4.2's other imports */

EXPORT HWND WINAPI WindowFromDC(HDC dc)
{
    HWND h = gdi_dc_window(dc);
    return W(h) ? h : NULL;
}

/* help context ids: kept as a window property */
EXPORT BOOL WINAPI SetWindowContextHelpId(HWND h, DWORD id) { return SetPropA(h, "W98RW_HelpId", (HANDLE)(UINT_PTR)id); }
EXPORT DWORD WINAPI GetWindowContextHelpId(HWND h) { return (DWORD)(UINT_PTR)GetPropA(h, "W98RW_HelpId"); }
