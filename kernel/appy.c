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
    void *guard;                        /* its call into the mini-VDD (vmm_guard_swap) */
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
        srv.guard = NULL;
    }
    srv.on = 1;
    void *g = vmm_guard_swap(srv.guard);
    k_stack_switch(&srv.kesp, srv.esp);
    srv.guard = vmm_guard_swap(g);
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

/* 1 when the server can be asked: we are in a callback at application time */
static int in_callback(void)
{
    if (!srv.on || srv.cur.post || vmm_nesting())
        return 0;
    memset(&req, 0, sizeof req);
    return 1;
}

/* the services that work at application time only */
static int appy_now(const char *what)
{
    if (in_callback())
        return 1;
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

/* a callback at application time waits ms while others run; 0 anywhere else */
int appy_sleep(u32 ms)
{
    if (!in_callback())
        return 0;
    req.a = ms;
    ask(MSGSRV_SLEEP);
    return 1;
}

/* WM_DEVICECHANGE to every top-level window at application time. data: a
 * DEV_BROADCAST_ structure, which begins with its size, or NULL. The
 * windows get a copy a program can read. 0: no memory or no desktop. */
#define WM_DEVICECHANGE 0x219
struct devchange { u32 event, n; u8 data[]; };

static void tell_devchange(u32 p, u32 fl)
{
    struct devchange *c = (struct devchange *)p;
    u32 sel = 0, lin = 0;
    (void)fl;
    if (c->n) {
        u64 a = appy_local_alloc(0, c->n, (u32)c->data);
        sel = (u32)a;
        lin = (u32)(a >> 32);
    }
    if ((sel || !c->n) && in_callback()) {
        req.b = WM_DEVICECHANGE;
        req.c = c->event;
        req.d = lin;
        ask(MSGSRV_TELL);
    }
    if (sel)
        appy_local_free(sel);
    heap_free(c);
}

int appy_devchange(u32 event, const u32 *data)
{
    u32 n = data ? *data : 0;
    if (n > 0xFFF0)
        return 0;
    struct devchange *c = heap_alloc(sizeof *c + n, 0);
    if (!c)
        return 0;
    c->event = event;
    c->n = n;
    memcpy(c->data, data, n);
    if (!srv.dead && appy_call((u32)tell_devchange, (u32)c, 0, 0))
        return 1;
    heap_free(c);
    return 0;
}

/* A call of a 16-bit function with strings: arguments are put as Pascal
 * code finds them, the last one first. */
struct args16 { u32 n, nstr, str[4]; u8 b[24]; };

static void put16(struct args16 *a, u32 v)
{
    *(u16 *)(a->b + a->n) = (u16)v;
    a->n += 2;
}

static int put_str(struct args16 *a, const char *s)     /* 0: a NULL pointer */
{
    u32 p = 0;
    if (s && !(p = (u32)appy_local_alloc(LMEM_STRING, 0, (u32)s)))
        return 0;
    if (p)
        a->str[a->nstr++] = p;
    *(u32 *)(a->b + a->n) = p;
    a->n += 4;
    return 1;
}

static u32 call_free(struct args16 *a, const char *dll, u32 ord, int ok)
{
    u32 r = ok ? appy_call_dll((u32)dll, ord, a->n, (u32)a->b) & 0xFFFF : 0;
    while (a->nstr)
        appy_local_free(a->str[--a->nstr]);
    return r;
}

/* _SHELL_ShellExecute: a SHEXPACKET, whose strings are at offsets from its
 * start. What ShellExecute returns: above 32 when it started. */
struct shexpacket { u32 total, size, op, file, params, dir, env, show; };

u32 appy_execute(const struct shexpacket *p)
{
    struct args16 a = { 0 };
    if (!appy_now("_SHELL_ShellExecute") || !p || p->size < sizeof *p || !p->file)
        return 0;
    const char *base = (const char *)p;
    put16(&a, p->show);
    int ok = put_str(&a, p->dir ? base + p->dir : vmm_windir()) &&
             put_str(&a, p->params ? base + p->params : NULL) && put_str(&a, base + p->file) &&
             put_str(&a, p->op ? base + p->op : NULL);
    put16(&a, 0);                       /* no owner */
    return call_free(&a, "SHELL.DLL", 20, ok);
}

/* USER's SysErrorBox: the button pressed, 1 to 3, or 0. Outside
 * application time the box is shown when that comes. */
struct errbox { u16 b[3]; char caption[80], text[512]; };

static u32 error_box(const struct errbox *e)
{
    struct args16 a = { 0 };
    for (int i = 0; i < 3; i++)
        put16(&a, e->b[i]);
    int ok = put_str(&a, e->caption) && put_str(&a, e->text);
    return call_free(&a, "USER.EXE", 320, ok);
}

static void box_later(u32 e, u32 fl)
{
    (void)fl;
    error_box((const struct errbox *)e);
    heap_free((void *)e);
}

/* b: the styles of buttons 3, 2 and 1. The answer; -1: the box is shown
 * later, and nobody waits for one; 0: it cannot be shown. */
int appy_error_box(const u16 *b, const char *caption, const char *text)
{
    struct errbox *e = heap_alloc(sizeof *e, 1);
    if (!e)
        return 0;
    memcpy(e->b, b, sizeof e->b);
    if (caption && !copy_str(e->caption, (u32)caption, sizeof e->caption))
        e->caption[sizeof e->caption - 1] = 0;
    if (text && !copy_str(e->text, (u32)text, sizeof e->text))
        e->text[sizeof e->text - 1] = 0;
    if (in_callback()) {
        int r = (int)error_box(e);
        heap_free(e);
        return r;
    }
    if (!srv.dead && appy_call((u32)box_later, (u32)e, 0, 0))
        return -1;
    heap_free(e);
    return 0;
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
