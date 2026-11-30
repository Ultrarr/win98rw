/* KERNEL32.DLL for win98rw: processes.
 *
 * All Win32 processes live in one DPMI client, as in Windows 9x where they
 * share one system VM. Each process has its own address space for the
 * client range (from 400000h, so every program gets its image base) that
 * the DPMI host switches on request (vendor API 300h-304h, kernel/dpmi.c).
 * KERNEL32, USER32, GDI32 and the rest of the system DLLs sit in the
 * shared arena above it, so their code and data are the same for every
 * process; what one process owns is in its struct proc.
 *
 * Scheduling is cooperative, one thread per process: a process gives the
 * CPU away when it waits (GetMessage, WaitForSingleObject, Sleep) through
 * k32_yield, round robin. The switch runs on a small stack in KERNEL32's
 * image, since the processes' own stacks are private.
 *
 * A new process first runs child_boot on the kstack in its struct proc:
 * that maps a loader stack at the top of its address space, loads the
 * program there (its image base is still free) and starts it as
 * k32_run_exe does for the first one. A process that ends switches away;
 * whoever runs next frees its address space.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

struct proc procs[MAX_PROCS], *cur = &procs[0];
static u32 gen;

/* the DPMI host's vendor entry point (INT 2Fh AX=168Ah "W98RW") */
struct { u32 off; u16 sel; } __attribute__((packed)) k32_vendor;
static int have_vendor;
u32 k32_sw_stack[128];              /* k32_switch runs here */

#define LOADER_STACK 0xAFFE0000u    /* 64 KiB at the top of a new process */

/* k32_switch(&save_esp, esp, as): saves the callee-saved registers and ESP,
 * switches to address space as on the shared stack, then goes on at esp
 * (a stack saved the same way). */
__asm__(
    ".globl _k32_switch\n"
    "_k32_switch:\n"
    "  pushl %ebp\n  pushl %ebx\n  pushl %esi\n  pushl %edi\n"
    "  movl 20(%esp), %eax\n"
    "  movl 24(%esp), %ecx\n"
    "  movl 28(%esp), %ebx\n"
    "  movl %esp, (%eax)\n"
    "  leal _k32_sw_stack+508, %esp\n"
    "  pushl %ecx\n"
    "  movl $0x301, %eax\n"
    "  lcall *_k32_vendor\n"
    "  popl %ecx\n"
    "  movl %ecx, %esp\n"
    "  popl %edi\n  popl %esi\n  popl %ebx\n  popl %ebp\n"
    "  ret\n");

static u32 vcall(u32 fn, u32 *ebx, u32 *esi)
{
    u32 eax = fn, b = *ebx, s = 0;
    __asm__ volatile("lcall *%[ep]" : "+a"(eax), "+b"(b), "+S"(s)
                     : [ep] "m"(k32_vendor) : "memory", "cc", "ecx", "edx", "edi");
    *ebx = b;
    if (esi)
        *esi = s;
    return eax;
}

/* the kernel's registry (kernel/regapi.c), as ADVAPI32 calls it: fn with
 * the argument array; a Win32 error code */
u32 k32_kcall(u32 fn, const u32 *args)
{
    u32 b = (u32)args;
    if (!k32_vendor.sel)
        return ERROR_CALL_NOT_IMPLEMENTED;
    return vcall(fn, &b, NULL);
}

void proc_init(void)
{
    cur = &procs[0];
    procs[0].state = P_RUN;
    procs[0].pid = boot.psp;
    procs[0].refs = 1;              /* never freed */
    u32 eax = 0x168A, edi = 0;
    u16 es = 0;
    __asm__ volatile("push %%es\n\t"
                     "int $0x2f\n\t"
                     "movw %%es, %w1\n\t"
                     "pop %%es"
                     : "+a"(eax), "=r"(es), "+D"(edi)
                     : "S"("W98RW")
                     : "memory", "cc");
    if ((eax & 0xFF) || !es)
        return;
    k32_vendor.sel = es;
    k32_vendor.off = edi;
    u32 as = 0;
    if (vcall(0x303, &as, NULL) == 0) {
        procs[0].as = as;
        procs[0].as_live = 1;
        have_vendor = 1;
    }
}

/* The kernel's clock (vendor API 401h): ms and PIT counts since boot.
 * Without it, the BIOS tick count at 40:6C (55 ms steps). */
static u32 bios_ticks(void)
{
    u32 a = 0x46C, t;
    __asm__ volatile("" : "+r"(a));
    __asm__ volatile("movl (%1), %0" : "=r"(t) : "r"(a) : "memory");
    return t;
}

static int have_clock = -1;

static int kclock(u32 *ms, u64 *counts)
{
    if (have_clock == 0 || !have_vendor)
        return 0;
    u32 eax = 0x401, b = 0, c = 0, d = 0;
    __asm__ volatile("lcall *%[ep]" : "+a"(eax), "+b"(b), "+c"(c), "+d"(d)
                     : [ep] "m"(k32_vendor) : "memory", "cc", "esi", "edi");
    if (eax) {
        have_clock = 0;
        return 0;
    }
    have_clock = 1;
    *ms = b;
    if (counts)
        *counts = ((u64)d << 32) | c;
    return 1;
}

u32 k32_ms(void)
{
    u32 ms;
    if (kclock(&ms, NULL))
        return ms;
    return (u32)((u64)bios_ticks() * 54925 / 1000);
}

u64 k32_counts(void)
{
    u32 ms;
    u64 c;
    if (kclock(&ms, &c))
        return c;
    return (u64)bios_ticks() * 65536;
}

/* Idle hooks (W98RW_AddIdleHook): system DLLs that keep devices running
 * from the program's own waits (WINMM mixing ahead of the sound card)
 * until there are threads for it. Each runs in the waiting process, never
 * nested. */
#define MAX_HOOKS 8
static void (WINAPI *hooks[MAX_HOOKS])(void);

EXPORT BOOL WINAPI W98RW_AddIdleHook(void (WINAPI *fn)(void))
{
    for (u32 i = 0; i < MAX_HOOKS; i++)
        if (hooks[i] == fn)
            return TRUE;
    for (u32 i = 0; i < MAX_HOOKS; i++)
        if (!hooks[i]) {
            hooks[i] = fn;
            return TRUE;
        }
    return FALSE;
}

static void run_hooks(void)
{
    if (cur->in_hooks)
        return;
    cur->in_hooks = 1;
    for (u32 i = 0; i < MAX_HOOKS; i++)
        if (hooks[i])
            hooks[i]();
    cur->in_hooks = 0;
}

void *shared_alloc(u32 size, u32 *handle)
{
    u32 b = size, h = 0;
    if (!have_vendor || vcall(0x304, &b, &h))
        return NULL;
    if (handle)
        *handle = h;
    return (void *)b;
}

static void set_fs(u16 fs)
{
    __asm__ volatile("mov %0, %%fs" :: "r"((u32)fs));
}

/* address spaces of processes that have ended (not the running one) */
static void reap(void)
{
    for (u32 i = 1; i < MAX_PROCS; i++) {
        struct proc *p = &procs[i];
        if (p->state != P_DONE || p == cur)
            continue;
        if (p->as_live) {
            u32 as = p->as;
            vcall(0x302, &as, NULL);
            p->as_live = 0;
        }
        if (!p->refs)
            p->state = P_FREE;
    }
}

static void switch_to(struct proc *n)
{
    struct proc *me = cur;
    cur = n;
    k32_switch(&me->esp, n->esp, n->as);
    /* back: someone switched to us and set cur */
    set_fs(cur->fs);
    reap();
}

static void idle(void)
{
    __asm__ volatile("int $0x2f" :: "a"(0x1680) : "memory", "cc");
}

/* USER32's W98RW_UserTakeSent: messages other processes sent to this one */
static void take_sent(void)
{
    static void (WINAPI *fn)(void);
    if (!fn) {
        for (struct module *m = shared_mods; m && !fn; m = m->next)
            if (!stricmp_(m->name, "USER32.DLL"))
                fn = (void (WINAPI *)(void))pe_export(m, "W98RW_UserTakeSent", 0);
        if (!fn)
            return;
    }
    fn();
}

/* Gives the CPU to the next process that runs; once per round (and when
 * no other process runs) the CPU rests until the next interrupt. Then
 * the messages sent to this process meanwhile are taken. */
void k32_yield(void)
{
    u32 i = (u32)(cur - procs);
    for (u32 k = 1; k <= MAX_PROCS; k++) {
        u32 j = (i + k) % MAX_PROCS;
        if (procs[j].state != P_RUN)
            continue;
        if (j <= i)
            idle();
        if (j != i)
            switch_to(&procs[j]);
        take_sent();
        run_hooks();
        return;
    }
    idle();
    run_hooks();
}

/* win98rw: for USER32's message loop and other waits */
EXPORT VOID WINAPI W98RW_Yield(void) { k32_yield(); }

static u32 child_main(void)
{
    DWORD err = 0;
    struct module *m = pe_load(cur->path, &err);
    if (!m) {
        note("W32RUN: cannot load %s%s\r\n", cur->path,
             err == ERROR_BAD_EXE_FORMAT ? " (not a Win32 program)" :
             err == ERROR_NOT_ENOUGH_MEMORY ? " (no memory)" : " (a DLL or function is missing)");
        proc_exit(255);
    }
    if (m->is_dll)
        proc_exit(254);
    return k32_run_exe(m);
}

/* a new process starts here, in its own address space, on its kstack */
static void child_boot(void)
{
    reap();
    u32 h, st = dpmi_alloc(LOADER_STACK, 0x10000, &h);
    if (!st)
        proc_exit(252);
    k32_call_on_stack((u32)child_main, st + 0x10000 - 16);
    proc_exit(252);
}

struct proc *proc_spawn(const char *path, const char *cmd)
{
    if (!have_vendor) {
        SETERR(ERROR_NOT_SUPPORTED);
        return NULL;
    }
    struct proc *p = NULL;
    for (u32 i = 1; i < MAX_PROCS && !p; i++)
        if (procs[i].state == P_FREE)
            p = &procs[i];
    u32 as = 0;
    if (!p || strlen(path) >= sizeof p->path || vcall(0x300, &as, NULL)) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    memset(p, 0, sizeof *p);
    p->state = P_RUN;
    p->as = as;
    p->as_live = 1;
    p->pid = 0x10000 | (++gen & 0xFFF) << 4 | (u32)(p - procs);
    p->exit_code = STILL_ACTIVE;
    for (u32 i = 0; i < 3; i++)
        p->std_h[i] = cur->std_h[i];    /* inherited: the same handles */
    p->env = cur->env;
    strcpy_(p->path, path);
    u32 n = strlen(cmd);
    if (n >= sizeof p->cmdline)
        n = sizeof p->cmdline - 1;
    memcpy(p->cmdline, cmd, n);
    p->cmdline[n] = 0;
    u32 *sp = p->kstack + sizeof p->kstack / 4;
    *--sp = 0;                          /* child_boot's return address */
    *--sp = (u32)child_boot;
    *--sp = 0; *--sp = 0; *--sp = 0; *--sp = 0;   /* ebp ebx esi edi */
    p->esp = (u32)sp;
    dbg("k32: process %x for %s, address space %u\n", p->pid, path, as);
    return p;
}

static void proc_end(struct proc *p, u32 code)
{
    /* USER32 destroys its windows first, while the DLLs are attached */
    struct module *u = NULL;
    for (struct module *m = shared_mods; m; m = m->next)
        if (!stricmp_(m->name, "USER32.DLL"))
            u = m;
    u32 fn = u ? pe_export(u, "W98RW_UserProcessEnd", 0) : 0;
    if (fn)
        ((void (WINAPI *)(DWORD))fn)(p->pid);
    /* other shared DLLs that keep per-process state (WINMM's devices) */
    for (struct module *m = shared_mods; m; m = m->next) {
        u32 f = m->attached ? pe_export(m, "W98RW_ProcessEnd", 0) : 0;
        if (f)
            ((void (WINAPI *)(DWORD))f)(p->pid);
    }
    pe_release_shared(p);
    api_proc_end(p);
    if (p->fs)
        __asm__ volatile("int $0x31" :: "a"(1), "b"((u32)p->fs) : "memory", "cc");
    p->fs = 0;
    p->exit_code = code;
    p->state = P_DONE;
    dbg("k32: process %x ends with %u\n", p->pid, code);
}

/* The running process (not the first) ends: another one goes on. */
void proc_exit(u32 code)
{
    struct proc *me = cur;
    if (me == procs)
        k32_exit_to_dos(code & 0xFF);
    set_fs(0);
    proc_end(me, code);
    u32 i = (u32)(me - procs);
    for (u32 k = 1; k < MAX_PROCS; k++) {
        struct proc *n = &procs[(i + k) % MAX_PROCS];
        if (n->state == P_RUN)
            switch_to(n);
    }
    k32_exit_to_dos(code & 0xFF);       /* cannot happen: the first one runs */
}

/* TerminateProcess on another process: it never runs again */
void proc_kill(struct proc *p, u32 code)
{
    if (p == cur)
        proc_exit(code);
    if (p->state != P_RUN || p == procs)
        return;
    proc_end(p, code);
    reap();
}

void proc_release(struct proc *p)
{
    if (p->refs)
        p->refs--;
    if (!p->refs && p->state == P_DONE && !p->as_live)
        p->state = P_FREE;
}
