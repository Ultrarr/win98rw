/* USER32.DLL for win98rw: internal declarations.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef USER_H
#define USER_H
#define _USER32_
#include "../lib/mini.h"
#include "../lib/w98text.h"

/* the DC of a window (CS_OWNDC) or a class (CS_CLASSDC) that keeps one */
struct own_dc {
    HDC dc;
    HWND h;                         /* the window it is for now */
    HRGN rgn;                       /* GetDCEx's region: until the next one */
    int outside;                    /* DCX_EXCLUDERGN */
};

/* window classes */
struct cls {
    struct cls *next;
    ATOM atom;
    char *name, *menu;              /* behind the structure (cls_alloc) */
    WNDCLASSEXA wc;
    int builtin;                    /* ours; OUTSIDE: it draws outside itself as Windows' does with CS_PARENTDC */
    DWORD pid;                      /* the process's own class; 0: everyone's */
    struct cls *of;                 /* a process's copy of this everyone's class (cls_mine) */
    struct own_dc own;
};
struct cls *cls_find(LPCSTR name);      /* name or MAKEINTATOM */

/* windows */
/* windows grow on demand (w32/lib/dyntab.h) up to MAX_WND: a window handle
 * stays a 16-bit value, as Windows 98's are (wnd.c) */
#define MAX_WND 12288
struct prop { ATOM a; HANDLE v; };
struct wnd {
    HWND h;
    struct cls *cls;
    DWORD style, exstyle;
    RECT wr, cr;                    /* window and client rectangles, screen coordinates */
    RECT normal;                    /* restore position (maximized or minimized), parent client coordinates */
    POINT minpos, maxpos;           /* where it was last minimized, or maximized to a place of its own: */
    unsigned char has_min, has_max; /* set (GetWindowPlacement) */
    unsigned char to_max;           /* it was maximized when it was last minimized */
    unsigned char owns;             /* it was made the owner of a window */
    struct wnd *parent, *owner, *child, *next;      /* child: topmost first */
    char *text;                     /* never NULL: wnd_set_text */
    WNDPROC proc;
    HINSTANCE inst;
    HMENU menu;                     /* or the control ID of a child */
    LONG user;
    u8 *extra;
    int nextra;
    struct {                        /* the update region, screen coordinates (wnd/update.inc) */
        RECT box;                       /* n is 1: the region itself */
        RECT *r;                        /* n is more: these */
        short n, cap;                   /* 0: nothing to paint; how many r has room for */
        unsigned char whole;            /* all of the window */
        unsigned char tight;            /* no use to look for fewer rectangles again */
        unsigned char internal;         /* WM_PAINT also without a region (RDW_INTERNALPAINT) */
    } upd;
    struct save *save;              /* the picture under it (CS_SAVEBITS, wnd/saves.inc) */
    int upd_erase, need_nc, painting, destroying, created;
    HDC paint_dc;                   /* BeginPaint without a PAINTSTRUCT */
    int activating;                 /* inside SetWindowPos, which erases it after that */
    HRGN nc_rgn;                    /* the one its WM_NCPAINT brings */
    struct rl *nc_only;             /* the part of its frame that is being drawn */
    int upd_kept;                   /* the last WM_ERASEBKGND was answered 0 (fErase) */
    struct own_dc own;
    struct prop *props;             /* SetProp: grows as needed (Storm's dialogs set many) */
    int nprops, cprops;
    void *ctl;                      /* built-in control data */
    int iconic;
    int need_size;                  /* overlapped: WM_SIZE, WM_MOVE wait for the first ShowWindow */
    int owner_hid;                  /* hidden by ShowOwnedPopups */
    int shell;                      /* announced to the shell hook (taskbar) */
    SCROLLINFO sbi[2];              /* SB_HORZ, SB_VERT (a SCROLLBAR control uses [0]) */
    unsigned char sbflags[2];       /* ESB_DISABLE_* of each bar */
    short sbthumb[2][2];            /* as last drawn: where the thumb starts and ends in the bar; */
    unsigned char sbseen[2];        /* 0: not known, else 1 + the disabled arrows, 80h: a thumb */
    unsigned char combo;            /* owns combo state, including a superclass */
    unsigned char sbctl;            /* SCROLLBAR handled WM_CREATE */
    unsigned char sbmade;           /* the window bars' info exists (the first Set*, as Windows 98) */
    HMENU sysmenu;                  /* its own copy (GetSystemMenu) */
    unsigned char mdi_bar;          /* a maximized MDI child: the frame's bar has its WS_SYSMENU */
    void *mdi;                      /* an MDI client's state (mdi.c), not in its extra bytes */
    DWORD pid;                      /* the process that made it (desktop: 0) */
    DWORD tid;                      /* its thread: gets its messages (desktop: 0) */
    HICON icon[2];                  /* WM_SETICON: ICON_SMALL, ICON_BIG */
    unsigned char was_active;       /* it has been the active window */
    unsigned char above;            /* a move in the Z order: it was above the window that moves */
    unsigned char quiet;            /* a text change is no WinEvent (STATIC) */
    unsigned char parts;            /* EVENT_OBJECT_REORDER in the next SetWindowPos: 1, 2 if the client area changes, 3 if a bar resizes it */
    unsigned char flashed;          /* FlashWindow: the caption shows the other state */
    unsigned char dialog;           /* made from a dialog template */
    unsigned char ended;            /* EndDialog hid it while it was active, and nothing is active since */
    unsigned char std_frame;        /* DefWindowProc measured its frame */
    unsigned char cap_on;           /* the title bar was drawn as the active window's */
    unsigned char gdone;            /* the same, of an owner's group (position.inc): already put, */
    unsigned char zmoved;           /* it changed its place in it, */
    int oz, nz;                     /* the places before and after, */
    struct wnd *gnext, *gord;       /* the next member, the next in the new order */
    HWND dlg_focus;                 /* a dialog's: the control with the focus when it was left */
    HWND last_popup;                /* the window of its owner chain active last (GetLastActivePopup) */
};
/* has a taskbar button while it is shown: a window without an owner that
 * is no tool window, or any with WS_EX_APPWINDOW (Windows 98 SE, TASKPROBE) */
#define SHELL_TOP(w) ((w)->parent == desktop && (((w)->exstyle & WS_EX_APPWINDOW) || \
                      (!(w)->owner && !((w)->exstyle & WS_EX_TOOLWINDOW))))
static inline int rc_w(const RECT *r) { return r->right - r->left; }
static inline int rc_h(const RECT *r) { return r->bottom - r->top; }
extern struct wnd *desktop;
struct wnd *W(HWND h);              /* NULL if not a window */
#define ISVIS(w) ((w)->style & WS_VISIBLE)
/* WS_CHILD | WS_POPUP is a pop-up: it has an owner, no parent (Windows 98 SE) */
#define IS_CHILD_STYLE(s) (((s) & (WS_CHILD | WS_POPUP)) == WS_CHILD)
#define TOPMOST(w) (((w)->exstyle & WS_EX_TOPMOST) != 0)
#define ISCHILD(w) IS_CHILD_STYLE((w)->style)
/* minimized out of sight: a main window lives on in its taskbar button; a
 * child, an owned or a tool window becomes a title at the bottom */
#define PARKED(w) ((w)->iconic && (w)->parent == desktop && !(w)->owner && !((w)->exstyle & WS_EX_TOOLWINDOW))
#define PARK_AT 3000
int visible_chain(struct wnd *w);
void wnd_set_text(struct wnd *w, const char *s);
void vis_region(struct wnd *w, int client, const RECT *clip, struct rl *out);   /* clip: screen, or NULL */
void saves_drop(void);              /* the pictures under windows are no use any more */
void saves_hush(int on);            /* drawing of USER32's own that leaves nothing on the screen */
void expose(const RECT *r);         /* screen area to repaint everywhere */
void invalidate(struct wnd *w, const RECT *client_rect, int erase, int children);
struct wnd *paint_pending(struct wnd *from);
extern int dos_screen;              /* msg.c: a DOS VM has the whole screen */
void nc_metrics(struct wnd *w, RECT *client);   /* from wr */
void activate_next(struct wnd *closing);
extern HWND prev_active;                /* what was active before active_w */
void minmax_default(struct wnd *w, MINMAXINFO *mm);      /* WM_GETMINMAXINFO starts from it */
DWORD fix_exstyle(DWORD style, DWORD ex);       /* WS_EX_WINDOWEDGE follows from the others */
void icon_slot(const RECT *area, int k, POINT *p);      /* arrange.c: the k-th place for a minimized window */
void icon_metrics(int *width, int *hgap, int *vgap, int *arrange);      /* params.c: SPI_GETMINIMIZEDMETRICS */
void calc_client(struct wnd *w);     /* w->cr by WM_NCCALCSIZE */
void nc_paint(struct wnd *w);         /* the whole frame, now */
void upd_window_gone(struct wnd *w);
int hit_test(struct wnd *w, int x, int y);
#define ACT_CLICK 1                     /* activate(): by a mouse click (WA_CLICKACTIVE) */
#define ACT_USER 2                      /* the user's own switch: past the foreground lock */
#define ACT_ASK 4                       /* SetForegroundWindow, not just a window shown */
void activate(struct wnd *w, int how);
void tell_front(DWORD tid);          /* the kernel: the active window is this thread's, 0: there is none (msg.c) */
extern DWORD fg_input_pid, fg_input_ms; /* who got the last key or button, when (wnd.c) */
void wnd_init(void);
LRESULT wsend(struct wnd *w, UINT m, WPARAM wp, LPARAM lp);   /* USER32's own: gives up on a hung thread */
/* with SendMessageTimeout's flags and time (INFINITE: none); 0 if it gave up */
int wsend_x(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, UINT f, UINT ms, LRESULT *r);
BOOL wsend_async(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d);
int xsend_async(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, SENDASYNCPROC cb, ULONG_PTR d);
#define HUNG_MS 5000                /* a thread that took no messages this long is "not responding" */
int thread_hung(DWORD tid);
/* USER32's own boxes (sysbox.c): a class of theirs, registered at first
 * use; a visible child window with a font; an icon in a static control */
void own_class(const char *name, WNDPROC p, HBRUSH bg);
HWND own_child(HWND parent, DWORD ex, const char *cls, const char *text, DWORD style, int x, int y, int cx, int cy,
               int id, HGDIOBJ font);
void own_icon(HWND parent, int x, int y, LPCSTR icon, int id);
enum { OUTSIDE = 2 };
ATOM register_builtin(const char *name, WNDPROC p, UINT style, int extra, HBRUSH bg);
struct wnd *window_at(int x, int y);
struct wnd *window_hit(int x, int y, int foreign, int *hit);
extern struct wnd *active_w, *focus_w, *capture_w;

/* SetLastError, and FALSE for the caller to return */
int fail(DWORD error);
LPCSTR res_name(LPCWSTR name, char *b, int size);       /* res.c: a resource's name in ANSI */
/* A string of our own, freed with mem_free */
char *str_dup(const char *s);
/* An array that grows: room for want entries of size bytes and for twice as
 * many as there were. array: where its address is; the first n entries stay,
 * the others are zero. 0: no memory, nothing changed. */
int more_room(void *array, int n, int *cap, int want, unsigned size);

/* a window with its frame and its children, all of it painted anew */
#define SWP_NOCLIENTSIZE 0x0800u
#define SWP_NOCLIENTMOVE 0x1000u
#define RDW_WHOLE (RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN)

/* this DLL's own module */
extern IMAGE_DOS_HEADER __ImageBase;
#define USER_INST ((HINSTANCE)&__ImageBase)

/* a function that another system DLL has beside the Windows ones; NULL: none */
void *sys_proc(const char *dll, const char *name);
#define GDI_PROC(name) sys_proc("GDI32.DLL", "W98RW_" name)
#define K32_PROC(name) sys_proc("KERNEL32.DLL", "W98RW_" name)

/* the registry (reg.c). The calls that read need ADVAPI32 loaded: between
 * reg_begin (NULL: there is none) and reg_end. */
HMODULE reg_begin(void);
void reg_end(HMODULE a);
int reg_get(HKEY root, const char *key, const char *name, DWORD *type, void *b, DWORD cb);  /* the value's size, -1: none */
int reg_str(HKEY root, const char *key, const char *name, char *b, DWORD cap);  /* a string's: 0 if there is none */
int reg_subkey(HKEY root, const char *key, DWORD i, char *b, DWORD cap);        /* the name of key's i-th key */
int reg_put(HKEY root, const char *key, const char *name, DWORD type, const void *b, DWORD cb);
int reg_put_str(HKEY root, const char *key, const char *name, const char *s);

/* GDI32's private calls (gdi32: GetProcAddress) */
extern HDC (WINAPI *gdi_screen_dc)(HWND);
extern void (WINAPI *gdi_set_vis)(HDC, int, int, const RECT *, int);
extern void (WINAPI *gdi_reset_dc)(HDC);
extern HWND (WINAPI *gdi_dc_window)(HDC);
extern BOOL (WINAPI *gdi_hold_dc)(HDC, int);
extern void (WINAPI *gdi_cursor)(int, int, int);
extern void (WINAPI *gdi_text_ahead)(HDC, LPCSTR, int);     /* the font's file ahead; others may run (GDI32's tt_ahead) */
extern BOOL (WINAPI *gdi_text_info)(HDC, LPCSTR, int, struct w98rw_text *);
extern void (WINAPI *gdi_text_line)(HDC, int, int, int);
#define USER_WAITS() ((u32)__builtin_return_address(0) < 0xB8000000u)    /* the program's own code called, as K32_WAITS */
extern void (WINAPI *gdi_cursor_shape)(const BYTE *, const BYTE *, int, int);   /* SetCursor */
DWORD cursor_tick(void);                /* res.c: the animated pointer's next step; ms to the one after */
int start_feedback(void);               /* msg.c: a program the shell started has not looked for input yet */
extern void (WINAPI *gdi_screen_size)(int *, int *);
extern int (WINAPI *gdi_rgn_rects)(HRGN, RECT *, int);
extern BOOL (WINAPI *gdi_fill)(HDC, const RECT *, HBRUSH);
extern BOOL (WINAPI *gdi_focus)(HDC, const RECT *);
HGDIOBJ gdi_share(HGDIOBJ h);           /* h, kept for all processes: it does not go with this one */
extern int scr_w, scr_h;
extern int scr_bpp;                      /* display.c: the depth WM_DISPLAYCHANGE last told (0: not yet) */
void gdi_link(void);
HDC dc_cache_for(struct wnd *w, int client);    /* the window's or its client area's; DeleteDC */

/* processes and threads: USER32 is one copy for all (shared arena). Each
 * thread gets the messages, paints and timers of its own windows; classes
 * belong to processes. A message sent to a window procedure in program
 * memory of another thread goes through that thread's queue (msg.c). */
#define ME() GetCurrentProcessId()
#define MET() GetCurrentThreadId()
#define IS_PRIVATE(a) ((u32)(a) >= 0x400000 && (u32)(a) < 0xB8000000)
int xsend(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, UINT f, UINT ms, LRESULT *r);
void msg_end(DWORD pid, DWORD tid);   /* a process (tid 0) or a thread ends */
int menu_has_capture(void);
HWND menu_owner(DWORD tid, DWORD *flags);
void menu_end(DWORD pid, DWORD tid);  /* menu.c: the same, the menu it had open */

/* messages and input (msg.c) */
void post_mouse(struct wnd *w, UINT m, WPARAM wp, LPARAM lp, int hit);
int post(HWND h, UINT m, WPARAM wp, LPARAM lp);   /* 0: the queue is full */
void qs_mark(DWORD tid, UINT bits);
int *hook_depth_of_thread(void);         /* msg.c: nesting of hook calls */      /* msg.c: GetQueueStatus' new bits */
LRESULT dispatch_program(const MSG *m);  /* msg.c: DispatchMessage that the program itself called */
void link_system(void);                 /* msg.c: at the first load */
void take_turn(void);                   /* msg.c: the program's call is over; others may run if they are due */
/* USER_TURN at the top of a function does that at its end, once its result
 * is there and nothing is left to do but return, if the program's own code
 * called it (GDI32's GDI_TURN). The function must be one of its own
 * (EXPORT_TURN): inlined into another it would take that one's caller for
 * its own. It is no tail call for what it calls either. */
extern const volatile u32 *user_owed;   /* msg.c: not 0 if others are due */
static inline __attribute__((always_inline)) void user_turn_end(const int *program)
{
    if (*program && *user_owed)
        take_turn();
}
#define USER_TURN const int turn_ __attribute__((cleanup(user_turn_end))) = USER_WAITS()
#define EXPORT_TURN __attribute__((noinline)) EXPORT
BOOL k32_start_use(DWORD flag, DWORD v[2]);  /* W98RW_StartUse: a part of the STARTUPINFO, for the first window that can use it */
void wake(DWORD tid);                   /* msg.c: thread tid (0: all) waits no more */
void wake_now(DWORD tid);               /* msg.c: a message came for it */
void input_poll(void);
void queue_window_gone(HWND h);          /* msg.c: forget what is posted to a window */
void pointer_recheck(void);                     /* mouse.c: windows under the pointer changed */
extern int mouse_x, mouse_y, mouse_ok, cursor_count;
/* the system's settings (params.c) */
extern int mouse_params[3];                 /* SPI_GETMOUSE / SPI_SETMOUSE */
extern DWORD keys_locked;                   /* keys.c: SPI_SETSCREENSAVERRUNNING */
int mouse_speed(void);                      /* SPI_SETMOUSESPEED: 1 to 20 */
int mouse_swapped(void);                    /* SwapMouseButton */
int menu_delay(void);                       /* ms before a submenu opens under the pointer */
int beep_wanted(void);
int drag_full_kept(void);
DWORD fg_lock_ms(void);
DWORD key_delay_ms(void);
DWORD key_repeat_ms(void);
HFONT caption_font(int small);
void title_font_ahead(void);
HFONT menu_font(void);
HFONT message_font(void);
void menu_font_changed(void);               /* menu.c */
int mouse_buttons_down(void);                   /* mouse.c */
void mouse_screen(int centre);                  /* mouse.c: the screen has a new size */
extern HCURSOR track_cursor;                    /* sizemove.c: the pointer while moving or sizing */
void size_move(struct wnd *w, WPARAM wp, LPARAM lp);    /* sizemove.c: SC_MOVE, SC_SIZE */
int drag_full_windows(void);                    /* sizemove.c: SPI_GETDRAGFULLWINDOWS */
void set_drag_full_windows(int on);
void kill_timers(HWND h);
void shell_notify(int code, HWND h);
/* our own shell hook codes: a top-level window grew to the whole screen, or
 * no longer covers it (shell/shell.c has them too) */
#define W98RW_HSHELL_FULLSCREEN 0x7F01
#define W98RW_HSHELL_WINDOWED 0x7F02
void process_paints(void);
#define WM_KEYF1 0x4D                   /* no name in the SDK: F1 went down */
void mouse_again(const MSG *m, POINT p);
void help_send(HWND h, int type, int id, HANDLE item);   /* wnd/titlebar.inc: WM_HELP */

/* drawing helpers (draw.c) */
COLORREF syscolor(int i);
HBRUSH sysbrush(int i);
void draw_edge(HDC dc, RECT *r, UINT edge, UINT flags);
HBRUSH chess_brush(int first);          /* every other pixel; first: is the top left one set. DeleteObject */
void draw_button_face(HDC dc, const RECT *r, int pressed, int focus);

/* rare98.c */
#define WM_SHOWASYNC 0x10018u           /* ShowWindowAsync: never given to a program */
extern DWORD input_blocker;             /* BlockInput: the thread that holds input back */
extern ULONG_PTR pointer_extra;
void pointer_place(int x, int y);       /* for GetMouseMovePoints */
void rare_end(DWORD pid, DWORD tid);
void hotkeys_gone(HWND h, DWORD pid, DWORD tid);     /* hotkey.c: of a window, or of a thread or process that ended */
void colours_end(DWORD pid);            /* draw.c: SetSysColorsTemp */

/* WinEvents (winevent.c): event of object obj (OBJID_*) of window h, or of
 * its element child. An in-context hook runs inside: look the window up
 * again after it. */
extern int ev_hooks, ev_quiet, cbt_quiet;
void ev_tell(DWORD event, HWND h, LONG obj, LONG child);
static inline void ev(DWORD event, HWND h, LONG obj, LONG child)
{
    if (ev_hooks)
        ev_tell(event, h, obj, child);
}
void ev_deliver(void);
void ev_capture(HWND from, HWND to);    /* the mouse capture went on */
void ev_end(DWORD pid, DWORD tid);
int focus_attached(DWORD tid);
int has_queue(int make);                /* msg.c: this thread has looked for messages (make: does now) */

/* hooks, window regions, mouse tracking (hook.c), accelerators (accel.c) */
int hooks_mouse(const MSG *m, int remove, int hit);
void mouse_skipped(const MSG *m, int hit);
int hooks_filter(MSG *m, int remove);   /* 0: a keyboard hook ate it */
void hooks_thread_end(DWORD pid, DWORD tid);
extern int callwnd_hooks;
void hooks_callwnd(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT hooks_cbt(int code, WPARAM wp, LPARAM lp);   /* WH_CBT; nonzero: forbidden */
int rgn_excludes(struct wnd *w, int x, int y);
void rgn_window_gone(HWND h);
#define MAX_QS 64
#ifndef WM_SYSTIMER
#define WM_SYSTIMER 0x0118
#endif
#define HOVER_TIMER 0xfffa
void hover_poll(void);
void hover_timer(HWND h);
int mouse_flags(void);
void track_gone(HWND h, DWORD pid, DWORD tid);
void track_mouse(struct wnd *w, int hit);

void title_sign(HDC dc, const RECT *r, int kind, HBRUSH ink);     /* frames.c; kind: DFCS_CAPTION* */
void title_button(HDC dc, const RECT *r, int kind, int works, int down);
HICON mdi_icon(struct wnd *w);
void menu_mdi_add(HMENU bar, struct wnd *kid);     /* menu.c: for mdi.c */
void menu_mdi_remove(HMENU bar);
void menu_swap_popup(HMENU bar, HMENU old, HMENU now);

/* menus (menu.c) */
void frame_metrics(struct wnd *w, int *border, int *caption);
int menu_bar_height(struct wnd *w, int width);
extern int alt_alone, alt_released;     /* keys.c: Alt is down, or was let go, with no other key between */
int post_first(HWND h, UINT m, WPARAM wp, LPARAM lp);
int key_waiting(void);
extern int f10_down;                    /* menu.c: DefWindowProc saw F10 go down; the menu bar opens as it goes up */
void menu_cancel(HWND h);               /* WM_CANCELMODE */
void menu_bar_draw(struct wnd *w, HDC dc, const RECT *r);
void menu_sys_command(struct wnd *w, WPARAM wp, LPARAM lp);
int sysmenu_no_close(HWND h);
void menu_window_gone(struct wnd *w);
void menu_register(void);
void mdi_register(void);                /* mdi.c: MDICLIENT */
WORD arrange_windows(HWND parent, UINT how, const RECT *r, UINT n, const HWND *kids, int tile);  /* arrange.c */
int arrange_step(void);
int mdi_create_ex(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int cx, int cy, HWND client,
                  HINSTANCE inst, LPVOID param, HWND *made);
HWND create_window(DWORD ex, LPCSTR cname, LPCSTR title, DWORD style, int x, int y, int cx, int cy, HWND hparent,
                   HMENU menu, HINSTANCE inst, LPVOID param);   /* CreateWindowExA past the MDI client */

/* scroll bars (scroll.c) */
void sb_paint(struct wnd *w, int bar);
void sb_print(struct wnd *w, int bar, HDC dc);
void sb_track(struct wnd *w, int bar, int x, int y);    /* screen coordinates */
void sb_cancel(struct wnd *w);          /* WM_CANCELMODE */
void sb_forget(struct wnd *w);          /* the window is destroyed */
void sb_arrow(HDC dc, const RECT *r, int dir, int enabled, int pressed);  /* 0 up 1 down 2 left 3 right */
void arrow_button(HDC dc, const RECT *r, int dir, int enabled, int pressed);  /* of a scroll bar or a combo box */
void fill_dither(HDC dc, const RECT *r);
void sb_set_both(HWND h, const SCROLLINFO *horz, const SCROLLINFO *vert);
LRESULT WINAPI scrollbar_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);

const char *box_word(int id, WORD lang);        /* a message box's button */
enum { END_TEXT, END_BUTTON, END_CANCEL };
const char *end_word(int k);            /* taskman.c: the words of EndTask's question */

/* caret.c */
int caret_away(struct wnd *w);          /* from the pixels of w; says if caret_back() has to follow */
void caret_back(void);
void caret_hide_for_paint(struct wnd *w);
void caret_show_after_paint(struct wnd *w);

/* built-in controls (ctl.c, edit.c, list.c) */
void ctl_register(void);
LRESULT WINAPI edit_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT WINAPI listbox_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT WINAPI static_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);
LRESULT WINAPI combo_proc(HWND h, UINT m, WPARAM wp, LPARAM lp);   /* combo.c */
/* what the controls share (ctl.c) */
struct wnd *root_of(struct wnd *w);             /* the top-level window it is in, or itself; NULL: NULL */
struct wnd *ctl_parent(struct wnd *w);          /* NULL: none but the desktop */
struct wnd *ctl_owner(struct wnd *w);           /* who hears of it: the parent, or a pop-up's owner */
LRESULT ctl_send(struct wnd *w, UINT m, WPARAM wp, LPARAM lp);  /* to that one; 0 if there is none */
void ctl_notify(struct wnd *w, int code);       /* WM_COMMAND to it */
HBRUSH ctl_colours(struct wnd *w, struct wnd *asked, HDC dc, UINT msg);     /* WM_CTLCOLOR* to asked (NULL: w itself) */
HFONT ctl_font(HFONT f);                        /* f or the system font */
extern const char letters[53];
int letter_width(HDC dc);                       /* the average of a letter, as Windows counts it (not tmAveCharWidth) */
int font_size(HFONT f, int *width);             /* its height; width (or NULL): of a letter */
void set_size(HWND h, int cx, int cy);          /* SetWindowPos, and nothing but its size */
void set_state(HWND h, UINT f);                 /* SetWindowPos for its flags alone: SWP_FRAMECHANGED, SWP_HIDEWINDOW */
#define BM_SETDONTCLICK_ 0x00F8         /* the name and number of later Windows */
char *narrow(LPCWSTR w);            /* wide.c: the ANSI copy of w, freed with mem_free */
/* dialogs (dlgproc.c): private words in the extra bytes after DWL_USER */
#define DWL_RESULT_ 12
#define DWL_FONT_ 16                /* DS_SETFONT template font, or NULL */
#define DWL_DEFID_ 20
#define DWL_BASE_ 24                /* the dialog's base units, MAKELONG(x, y); 0: the system font's */
#define DWL_ENDED_ 28               /* one WORD to fit in DLGWINDOWEXTRA: */
#define DLG_ENDED 1                 /* EndDialog was called */
#define DLG_MODAL 2                 /* DialogBox's loop runs */
static inline int dlg_ended(HWND d) { return GetWindowWord(d, DWL_ENDED_) & DLG_ENDED; }
int dlg_lock_owner(HWND owner);
int is_groupbox(struct wnd *w);     /* ctl.c */
INT_PTR modal_loop(HWND dlg, HWND owner, int idle);
void dlg_first_focus(HWND dlg);
void activate_none(HWND dlg);
HWND dlg_first_control(HWND dlg);
void dlg_go_to(HWND dlg, HWND c);        /* the focus, and the default button's border */
void mouse_restore(void);                       /* after a DOS program */
void input_process_end(DWORD pid);              /* mouse.c: release exclusive input and cursor balance */
void WINAPI W98RW_UserScreenRestored(void);
void display_change(int w, int h, int bpp, int send, int centre);
void cursors_back(void);              /* res.c: the system's own shapes again */
void icons_end(DWORD pid);           /* res.c: a process ended */
HICON icon_small_of(HICON big);     /* res.c: the 16x16 of a resource icon */
void icon_size(HICON h, int *cx, int *cy);
void draw_stock_icon(HDC dc, int x, int y, int id);   /* IDI_* at 32x32 */
/* USER's own words in the user's language (lang.c); lang 0: the user's */
enum { UI_OK, UI_CANCEL, UI_ABORT, UI_RETRY, UI_IGNORE, UI_YES, UI_NO, UI_ERROR, UI_CLOSE_BUTTON,
       UI_RESTORE, UI_MOVE, UI_SIZE, UI_MINIMIZE, UI_MAXIMIZE, UI_CLOSE,
       UI_UNDO, UI_CUT, UI_COPY, UI_PASTE, UI_DELETE, UI_SELECT_ALL,
       UI_MORE_WINDOWS, UI_SELECT_WINDOW, UI_N };
const char *ui_text(int id, WORD lang);
const char *ui_word(const char *eng, const char *rus_utf8, char *b, int size);  /* one of the two, by the user's language; b: room for the Russian */
const char *regmsg_name(UINT m);    /* msg.c: a registered message's name, NULL if none */
void clip_end(DWORD pid, DWORD tid);    /* clip.c: the clipboard is closed for a process or thread that ended */
void clip_window_gone(HWND w);      /* clip.c: the clipboard forgets a destroyed window */
/* list.c for the list of a combo box, and what combo.c does with its messages */
int combo_edit(struct wnd *e);
int combo_edit_quiet(struct wnd *e);
void combo_edit_blur(struct wnd *e);
int combo_list_message(struct wnd *l, UINT m, WPARAM wp, LPARAM lp, LRESULT *res);
int list_item_at(struct wnd *w, int x, int y);      /* client point; -1: none */
int list_rows(struct wnd *w);
void list_caret(struct wnd *w, int on);
void list_point(struct wnd *w, int i);
int list_dragged(struct wnd *w);
void list_drag(struct wnd *w, int down, int x, int y);
void list_drag_timer(struct wnd *w);
LRESULT dir_fill(HWND h, UINT attr, LPCSTR spec);     /* list.c: LB_DIR / CB_DIR */
LPARAM msg_extra_info(void);        /* rare98.c: SetMessageExtraInfo's value */
#endif
