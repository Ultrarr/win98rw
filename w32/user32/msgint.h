/* USER32.DLL for win98rw: what msg.c, send.c, keys.c and mouse.c share.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef USER32_MSGINT_H
#define USER32_MSGINT_H
#include "user.h"
#include "../lib/vendor.h"
#include "../../common/vendor/drivers.h"

/* what USER32 calls in KERNEL32 and GDI32 beside the Windows functions,
 * found when the DLL is loaded (link_system) */
extern struct system_calls {
    /* A thread whose GetMessage has nothing to do waits without being run
     * until something happens for it, so it costs nothing while other
     * threads work. Whatever makes work for another thread wakes it: a
     * message posted or sent to it, its windows invalidated, a timer set. */
    void (WINAPI *wake)(DWORD);
    void (WINAPI *signal)(DWORD);           /* a message came for it, it need not wait for its turn */
    DWORD (WINAPI *wait)(DWORD ms, DWORD how, DWORD seen);
    DWORD (WINAPI *sendwait)(DWORD, DWORD); /* wake, switch to it, wait */
    void (WINAPI *reply)(DWORD);            /* wake and switch to it */
    void (WINAPI *yield)(void);
    DWORD (WINAPI *quiet)(DWORD);           /* on: waits take only what other processes send */
    DWORD (WINAPI *run_apcs)(void);
    void (WINAPI *turn)(void);
    const volatile u32 *(WINAPI *turn_addr)(void);
    void (WINAPI *cold)(DWORD);
    const volatile u32 *(WINAPI *cold_addr)(void);
    void (WINAPI *alive)(void);             /* we look for messages */
    BOOL (WINAPI *hung)(DWORD, DWORD);
    BOOL (WINAPI *startuse)(DWORD, DWORD *);
    DWORD (WINAPI *pid_of)(HANDLE);
    int (WINAPI *rm_int)(int, void *);
    const volatile u32 *(WINAPI *input_addr)(void);
    DWORD (WINAPI *display_events)(LPDWORD, LPDWORD);
    BOOL (WINAPI *vm_full)(DWORD, BOOL);
    DWORD (WINAPI *vm_screen)(DWORD, LPVOID, DWORD);
    void (WINAPI *front)(DWORD);            /* the thread with the active window */
    void (WINAPI *gdi_poll)(void), (WINAPI *gdi_away)(void);
} sys;

struct rm {
    u32 edi, esi, ebp, res, ebx, edx, ecx, eax;
    u16 flags, es, ds, fs, gs, ip, cs, sp, ss;
} __attribute__((packed));
static inline void bios(int vec, struct rm *r) { sys.rm_int(vec, r); }

/* msg.c: the queue */
extern int qlen;                        /* messages waiting */
int post_to(HWND h, DWORD pid, DWORD tid, UINT m, WPARAM wp, LPARAM lp);
void post_key(struct wnd *t, UINT m, int vk, LPARAM lp);
void last_to(int at);                   /* the message posted last goes before the one at place at */
void last_before_keys(void);
void yield(void);
void display_poll(void);
extern HWND shell_hook;
/* of process pid, or only of its thread tid */
#define ENDED(p, t) (tid ? (t) == tid : (p) == pid)

/* send.c */
/* HWND_BROADCAST, and HWND_TOPMOST (-1) as Windows 98 takes it: every
 * top-level window. Private messages (WM_USER to 0BFFFh) mean nothing
 * to other windows: a broadcast of one goes nowhere and succeeds. */
static inline int is_bcast(HWND h) { return h == HWND_BROADCAST || h == HWND_TOPMOST; }
static inline int bcast_private(UINT m) { return m >= WM_USER && m < 0xC000; }
void take_sent(void);                   /* messages of other threads for this one, now */
int sent_waiting(DWORD me);             /* thread me has not taken all yet */
int xsize(UINT m, WPARAM wp, LPARAM lp);        /* what lp points to; 0: it is no pointer */
void send_end(DWORD pid, DWORD tid);

/* keys.c */
u8 bios_flags(void);                    /* 1 right Shift, 2 left Shift, 4 Ctrl, 8 Alt, 10h-40h the locks */
struct wnd *key_target(void);           /* the window that gets the keys */
void user_input(DWORD pid);             /* the user's key or button went to pid: it may take the foreground */
void key_read(const MSG *m);
extern int kin_keys;                    /* the keys come from the kernel's queue: 1, the BIOS: 0, -1 not looked */
extern const volatile u32 *kin_next;    /* the kernel's next event number (hint page), or NULL */
void kin_init(void);
void kin_key(u8 d, int down);           /* DirectInput key d went down or up */
int kin_down(u8 d);
void kin_repeat(void);
void bios_kbd_flush(void);
void kbd_poll_bios(void);

/* hotkey.c */
int hotkey_down(int vk, u8 shifts, int win);

/* mouse.c */
extern int mouse_btn;                   /* the buttons down: 1 left, 2 right, 4 middle */
extern int mouse_kernel;                /* the kernel's PS/2 driver, not INT 33h */
extern u32 mouse_seq;                   /* the next of the kernel's events wanted (vendor API 411h) */
void show_cursor(void);

#endif
