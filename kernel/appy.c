/* SPDX-License-Identifier: GPL-2.0-or-later
 * The SHELL device's application time ("appy time") and posted messages.
 *
 * A VxD asks for a callback at a time when it may do what a program may
 * (_SHELL_CallAtAppyTime): load a 16-bit DLL and call it (_SHELL_CallDll
 * and the others), or posts a message to a window (_SHELL_PostMessage).
 * In Windows 98 MSGSRV32 does that work. Here it is a process of ours,
 * W16RUN /MSGSRV (w16/msgsrv16.c); USER32 starts it when the first
 * request comes (sched_hint.msgsrv_start), the shell when SYSTEM.INI's
 * drivers= has drivers for it.
 *
 * The server's thread waits (318h ECX bit 4) and calls MSGSRV_STEP. The
 * callback runs in that call on a ring-0 stack of its own. When it calls
 * _SHELL_CallDll, the kernel leaves that stack as it is and returns to
 * the server with the request; the server makes the call in ring 3 like
 * any program, other threads running meanwhile, and its next STEP goes
 * on with the callback. No nested execution: the 16-bit code may wait
 * for the disk or for another thread.
 *
 * Specification: docs/cleanroom/vxd-services.md, section 21. */
#include "kernel.h"
#include "vmmint.h"
#include "../common/vendor/msgsrv.h"

#define CAAFL_RING0 1u
#define CAAFL_TIMEOUT 2u
#define LMEM_STRING 0x00010000u
#define STACK_SIZE 8192u
#define STACK_MARK 0x59505041u          /* "APPY" at the stack's end */

#define E_ACCESS_DENIED 5
#define E_NOT_ENOUGH_MEMORY 8
#define E_PARAM 87

struct item {
    struct item *next;
    u32 proc, ref, flags, timer;        /* the callback */
    u32 hwnd, msg, wp, lp;              /* a message to post */
    u8 post;
};
static struct item *head;

static struct {
    u32 ct;                             /* the server's thread */
    u8 alive, dead;                     /* dead: it ended inside a callback; no appy time any more */
    u8 posting;                         /* cur's message is with the server */
    u8 inside;                          /* cur's callback has begun and not returned */
    u8 on;                              /* its stack is the one we run on */
    struct item cur;
    u32 arg[2];                         /* the callback's arguments */
    u32 op, res, res2;
    u32 *stack, esp, kesp;
} srv;
static struct msgsrv_req req;
static u32 ring0_proc, timeout_proc;

static void enqueue(struct item *it)
{
    struct item **p = &head;
    while (*p)
        p = &(*p)->next;
    it->next = NULL;
    *p = it;
}

static int unlink_item(const struct item *it)
{
    for (struct item **p = &head; *p; p = &(*p)->next)
        if (*p == it) {
            *p = it->next;
            return 1;
        }
    return 0;
}

/* there is work: the server wakes, or is started */
static void kick(void)
{
    sched_hint.msgsrv++;
    if (!srv.alive && !srv.dead)
        sched_hint.msgsrv_start |= HINT_MSGSRV;
}

/* ------------------------------------------------- the callback's stack */

static void run_cur(void)
{
    vmm_ccall5(srv.cur.proc, srv.arg[0], srv.arg[1], 0, 0, 0);
    srv.inside = 0;
    srv.op = MSGSRV_NONE;
    k_stack_switch(&srv.esp, srv.kesp);
    panic("shell: a finished callback went on");
}

/* begin the callback, or go on with it, until it asks for something or
 * returns */
static void go(void)
{
    if (!srv.inside) {
        u32 *sp = srv.stack + STACK_SIZE / 4;
        *--sp = 0;                      /* no return address */
        *--sp = (u32)run_cur;
        for (int i = 0; i < 4; i++)
            *--sp = 0;                  /* EBP, EBX, ESI, EDI */
        srv.esp = (u32)sp;
        srv.inside = 1;
    }
    srv.on = 1;
    k_stack_switch(&srv.kesp, srv.esp);
    srv.on = 0;
    if (srv.stack[0] != STACK_MARK)
        panic("shell: a VxD's callback at application time ran out of stack");
}

/* from the callback: have the server do op; its answer */
static u32 ask(u32 op)
{
    srv.op = op;
    k_stack_switch(&srv.esp, srv.kesp);
    return srv.res;
}

/* the services that work at application time only */
static int appy_now(const char *what)
{
    if (srv.on && !srv.cur.post && !vmm_nesting()) {
        memset(&req, 0, sizeof req);
        return 1;
    }
    kprintf("shell: %s outside application time\n", what);
    return 0;
}

static int copy_str(char *to, u32 from, u32 cap)
{
    for (u32 i = 0; i < cap; i++)
        if (!(to[i] = ((const char *)from)[i]))
            return 1;
    return 0;
}

static int put_proc(u32 proc)           /* a name or an ordinal */
{
    if (proc < 0x10000) {
        req.b = proc;
        return proc != 0;
    }
    return copy_str(req.proc, proc, sizeof req.proc);
}

/* ------------------------------------------------------------- services */

u32 appy_available(void)
{
    return !srv.dead && (srv.alive || input_cad_armed);
}

static void ring0_run(struct sregs *f)
{
    struct item *it = (struct item *)f->edx;
    if (!unlink_item(it))
        return;
    struct item c = *it;
    heap_free(it);
    vmm_ccall5(c.proc, c.ref, 0, 0, 0, 0);
}

static void timeout_run(struct sregs *f)
{
    struct item *it = (struct item *)f->edx;
    if (!unlink_item(it))
        return;
    struct item c = *it;
    heap_free(it);
    vmm_ccall5(c.proc, c.ref, CAAFL_TIMEOUT, 0, 0, 0);
}

u32 appy_call(u32 proc, u32 ref, u32 flags, u32 ms)
{
    struct item *it = proc ? heap_alloc(sizeof *it, 0) : NULL;
    if (!it)
        return 0;
    memset(it, 0, sizeof *it);
    it->proc = proc;
    it->ref = ref;
    it->flags = flags;
    u32 sys = vmm_handle(&vms[0]);
    if (flags & CAAFL_RING0) {
        if (!(it->timer = vmmev_global_event(ring0_proc, (u32)it))) {
            heap_free(it);
            return 0;
        }
    } else if (flags & CAAFL_TIMEOUT) {
        if (!(it->timer = vmmev_vm_timeout(timeout_proc, (u32)it, sys, ms))) {
            heap_free(it);
            return 0;
        }
    }
    enqueue(it);
    if (!(flags & CAAFL_RING0))
        kick();
    return (u32)it;
}

void appy_cancel(u32 h)
{
    struct item *it = (struct item *)h;
    if (!h || !unlink_item(it))
        return;                         /* dispatched already */
    if (it->timer && !(it->flags & CAAFL_RING0))
        vmmev_cancel_timeout(it->timer);
    else if (it->timer)
        vmmev_cancel_event(it->timer);
    heap_free(it);
}

u32 appy_post(u32 hwnd, u32 msg, u32 wp, u32 lp, u32 proc, u32 ref)
{
    if (!appy_available())
        return 0;
    struct item *it = heap_alloc(sizeof *it, 0);
    if (!it)
        return 0;
    memset(it, 0, sizeof *it);
    it->post = 1;
    it->hwnd = hwnd & 0xFFFF;
    it->msg = msg & 0xFFFF;             /* the high word says how to schedule it */
    it->wp = wp & 0xFFFF;
    it->lp = lp;
    it->proc = proc;
    it->ref = ref;
    enqueue(it);
    kick();
    return 1;
}

u32 appy_call_dll(u32 dll, u32 proc, u32 n, u32 args)
{
    if (!appy_now("_SHELL_CallDll") || n > MSGSRV_ARGS || (n && !args))
        return 0;
    if (dll) {
        if (!copy_str(req.dll, dll, sizeof req.dll) || !req.dll[0])
            return 2;                   /* file not found */
        if (!put_proc(proc))
            return 0;
    } else if (!(req.a = proc))
        return 0;
    req.n = n;
    memcpy(req.args, (const void *)args, n);
    return ask(MSGSRV_CALL);
}

u32 appy_load(u32 dll)
{
    if (!appy_now("_SHELL_LoadLibrary") || !dll)
        return 0;
    if (!copy_str(req.dll, dll, sizeof req.dll))
        return 2;
    return ask(MSGSRV_LOAD);
}

void appy_free(u32 h)
{
    if (!appy_now("_SHELL_FreeLibrary"))
        return;
    req.a = h;
    ask(MSGSRV_FREE);
}

u32 appy_proc(u32 h, u32 proc)
{
    if (!appy_now("_SHELL_GetProcAddress") || !put_proc(proc))
        return 0;
    req.a = h;
    return ask(MSGSRV_PROC);
}

/* EAX = 16:16 address, EDX = linear address */
u64 appy_local_alloc(u32 fl, u32 n, u32 buf)
{
    if (!appy_now("_SHELL_LocalAllocEx"))
        return 0;
    if (fl & LMEM_STRING) {
        if (!buf)
            return 0;
        for (n = 0; ((const char *)buf)[n]; n++)
            ;
        n++;
    }
    if (!n || n > 0xFFF0)
        return 0;
    req.a = n;
    u32 p = ask(MSGSRV_ALLOC), lin = srv.res2;
    if (!p || !mm_mapped_range(lin, n))
        return 0;
    if (buf)
        memcpy((void *)lin, (const void *)buf, n);
    return (u64)lin << 32 | p;
}

void appy_local_free(u32 p)
{
    if (!appy_now("_SHELL_LocalFree") || !p)
        return;
    req.a = p;
    ask(MSGSRV_UNALLOC);
}

void appy_init(void)
{
    ring0_proc = vmm_thunk(0x177FFD, ring0_run);
    timeout_proc = vmm_thunk(0x177FFC, timeout_run);
}

/* ----------------------------------------------------------- vendor API */

/* the server is gone. In the middle of a callback nothing can end it:
 * application time is over until the restart, as when the message server
 * faults in Windows 98 */
static void server_gone(void)
{
    if (srv.inside) {
        kprintf("shell: the message server ended inside a VxD's callback, no more application time\n");
        srv.dead = 1;
    }
    srv.alive = srv.inside = srv.posting = 0;
}

void appy_thread_gone(u32 ct)
{
    if (!srv.alive || ct != srv.ct)
        return;
    server_gone();
    if (head)
        kick();
}

void appy_client_gone(void)
{
    if (srv.alive)
        server_gone();
    sched_hint.msgsrv_start &= ~HINT_MSGSRV;
}

/* the first thing the server has to do, MSGSRV_NONE when it may wait */
static u32 next(void)
{
    for (;;) {
        if (srv.inside)
            go();                       /* with the answer in srv.res */
        else if (srv.posting) {
            srv.posting = 0;
            if (srv.cur.proc) {
                srv.arg[0] = srv.res;
                srv.arg[1] = srv.cur.ref;
                go();
            }
        } else {
            struct item *it = head;
            while (it && !it->post && (it->flags & CAAFL_RING0))
                it = it->next;          /* an event of the VMM's has it */
            if (!it)
                return MSGSRV_NONE;
            unlink_item(it);
            srv.cur = *it;
            heap_free(it);
            if (srv.cur.post) {
                srv.posting = 1;
                srv.res = 1;
                if (!srv.cur.msg)
                    continue;           /* WM_NULL: only the callback */
                memset(&req, 0, sizeof req);
                req.a = srv.cur.hwnd;
                req.b = srv.cur.msg;
                req.c = srv.cur.wp;
                req.d = srv.cur.lp;
                return MSGSRV_POST;
            }
            if (srv.cur.timer)
                vmmev_cancel_timeout(srv.cur.timer);
            srv.arg[0] = srv.cur.ref;
            srv.arg[1] = 0;
            go();
        }
        if (srv.op != MSGSRV_NONE)
            return srv.op;
    }
}

void appy_vendor_call(struct regs *r, u32 ct)
{
    u32 e = 0;
    switch (r->eax) {
    case W98RW_MSGSRV_REGISTER:
        if (srv.alive || srv.dead) {
            e = E_ACCESS_DENIED;
            break;
        }
        if (!srv.stack) {
            srv.stack = heap_alloc(STACK_SIZE, 0);
            if (!srv.stack) {
                e = E_NOT_ENOUGH_MEMORY;
                break;
            }
            srv.stack[0] = STACK_MARK;
        }
        srv.alive = 1;
        srv.ct = ct;
        sched_hint.msgsrv_start &= ~HINT_MSGSRV;
        break;
    case W98RW_MSGSRV_STEP: {
        u32 p = dpmi_sel_base((u16)r->ds) + r->esi;
        if (!srv.alive || ct != srv.ct || srv.on || !mm_mapped_range(p, sizeof req)) {
            e = E_PARAM;
            break;
        }
        srv.res = r->ebx;
        srv.res2 = r->ecx;
        r->ebx = next();
        if (r->ebx != MSGSRV_NONE)
            memcpy((void *)p, &req, sizeof req);
        break;
    }
    case W98RW_MSGSRV_CLAIM:
        r->ebx = sched_hint.msgsrv_start & HINT_MSGSRV;
        sched_hint.msgsrv_start &= ~HINT_MSGSRV;
        break;
    default:
        e = 1;
        break;
    }
    r->eax = e;
}
