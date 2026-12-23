/* The message server: W16RUN /MSGSRV, the process that does what VxDs ask
 * of the SHELL device at application time (kernel/appy.c): it posts
 * messages, loads 16-bit DLLs and calls them, the work of Windows 98's
 * MSGSRV32. It also loads the installable drivers of SYSTEM.INI's
 * [boot] drivers= line, as Windows does when it starts, so that their
 * code stays loaded for the 16-bit programs and VxDs that use it.
 *
 * All requests come to one thread. The kernel runs the VxD's callback in
 * the MSGSRV_STEP call and hands out what the callback asks for; the
 * answer goes in with the next step.
 * Specification: docs/cleanroom/vxd-services.md section 21,
 * docs/cleanroom/win16-thunks.md section 10.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "api16.h"
#include "../w32/lib/vendor.h"
#include "../common/vendor/msgsrv.h"

/* the shell waits for it before it starts the user's programs */
#define READY_EVENT "W98RW_MsgSrvReady"

/* the parts of Windows itself that drivers= names in every Windows 98:
 * MMSYSTEM is built in and the kernel does the power management */
static int built_in(const char *file)
{
    const char *base = file;
    for (const char *p = file; *p; p++)
        if (*p == '\\' || *p == '/' || *p == ':')
            base = p + 1;
    return !lstrcmpiA(base, "mmsystem.dll") || !lstrcmpiA(base, "power.drv");
}

/* [boot] drivers=: names or paths with blanks between them; each may be a
 * key of [drivers], as OpenDriver takes it */
static void boot_drivers(void)
{
    static char line[1024];
    GetPrivateProfileStringA("boot", "drivers", "", line, sizeof line, "system.ini");
    for (char *p = line; *p;) {
        char *name = p;
        while (*p && *p != ' ' && *p != '\t' && *p != ',')
            p++;
        if (*p)
            *p++ = 0;
        if (*name && !built_in(name) && !w16_boot_driver(name))
            w16_log("drivers=: %s did not load", name);
    }
}

/* the address of an export by name, or by ordinal if there is no name */
static segptr proc_of(struct w16mod *m, const struct msgsrv_req *q)
{
    return !m ? 0 : q->proc[0] ? w16_proc_name(m, q->proc) : w16_proc(m, (u16)q->b);
}

static struct w16mod *load(const char *name)
{
    w16_lock();
    struct w16mod *m = w16_load_lib(name, 0);
    w16_unlock();
    if (!m)
        w16_log("message server: %s did not load", name);
    return m;
}

static u32 serve(u32 op, struct msgsrv_req *q, u32 *lin)
{
    *lin = 0;
    switch (op) {
    case MSGSRV_POST:
        /* TRUE also when the window is gone, as Windows 98 SE tells VxDs */
        U(BOOL, PostMessageA, (HWND, UINT, WPARAM, LPARAM), (HWND)q->a, q->b, q->c, (LPARAM)q->d);
        return 1;
    case MSGSRV_CALL: {
        segptr fn = q->a;
        if (q->dll[0]) {
            struct w16mod *m = load(q->dll);
            if (!m)
                return 2;                       /* file not found, as LoadLibrary */
            fn = proc_of(m, q);
        }
        struct w16regs r = {0};
        return fn ? W16_CallBytes(fn, q->args, q->n, 0, &r) : 0;
    }
    case MSGSRV_LOAD: {
        struct w16mod *m = load(q->dll);
        return m ? w16_mod_handle(m) : 2;
    }
    case MSGSRV_PROC:
        return proc_of(w16_by_handle((u16)q->a), q);
    case MSGSRV_ALLOC: {
        w16_lock();
        u16 h = w16_gcopy(NULL, q->a);
        u8 *p = h ? w16_gmem(h, NULL) : NULL;
        w16_unlock();
        if (!p)
            return 0;
        memset(p, 0, q->a);
        *lin = (u32)p;
        return SEGPTR(h | 7, 0);                /* the handle's selector (LDT, ring 3) */
    }
    case MSGSRV_UNALLOC:
        w16_lock();
        w16_gfree(SELOF(q->a));
        w16_unlock();
        return 0;
    case MSGSRV_SLEEP:
        Sleep(q->a);
        return 0;
    case MSGSRV_TELL: {
        DWORD r;
        U(LRESULT, SendMessageTimeoutA, (HWND, UINT, WPARAM, LPARAM, UINT, UINT, LPDWORD), HWND_BROADCAST, q->b,
          q->c, (LPARAM)q->d, SMTO_ABORTIFHUNG, 5000, &r);
        return 0;
    }
    }
    return 0;                                   /* MSGSRV_FREE: modules stay loaded (section 8) */
}

/* serves until the desktop ends; 1 if it cannot (another one does) */
EXPORT int WINAPI W16_MessageServer(void)
{
    extern int w16_host_init(void);
    static struct msgsrv_req q;
    HMODULE k32 = GetModuleHandleA("KERNEL32.DLL");
    DWORD (WINAPI *wait)(DWORD) = (DWORD (WINAPI *)(DWORD))(void *)GetProcAddress(k32, "W98RW_WaitMsgSrv");
    if (!wait || w16_host_init() || vendor(W98RW_MSGSRV_REGISTER, NULL, NULL, NULL, 0))
        return 1;
    boot_drivers();
    HANDLE ready = CreateEventA(NULL, TRUE, FALSE, READY_EVENT);
    SetEvent(ready);                            /* the handle stays open with the server */
    unsigned ans = 0, lin = 0;
    for (DWORD seen = 0;; seen = wait(seen)) {
        for (;;) {
            memset(&q, 0, sizeof q);            /* its pages are there for the kernel */
            if (vendor(W98RW_MSGSRV_STEP, &ans, &lin, NULL, (unsigned)&q) || ans == MSGSRV_NONE)
                break;
            ans = serve(ans, &q, &lin);
        }
        MSG m;                                  /* windows of the DLLs that were called */
        while (U(BOOL, PeekMessageA, (LPMSG, HWND, UINT, UINT, UINT), &m, NULL, 0, 0, PM_REMOVE))
            U(LRESULT, DispatchMessageA, (const MSG *), &m);
    }
}
