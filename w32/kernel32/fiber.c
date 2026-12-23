/* KERNEL32.DLL for win98rw: fibers, stacks that a thread changes between by
 * itself. Measured on Windows 98 SE (tools/apiprobe, group "fibers"):
 *
 * - A fiber's address points to its parameter (GetFiberData); FS:[10h] is
 *   the running fiber (GetCurrentFiber).
 * - A fiber has its stack, its exception handlers and its registers. The
 *   last error and the TLS slots stay the thread's.
 * - A fiber's function that returns ends the thread with what it returned,
 *   DeleteFiber of the running fiber ends it with 1.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "k32.h"

#define FIBER_DATA r0[1]            /* of the TIB: FS:[10h] */

struct fiber {
    LPVOID param;                   /* first: what programs read through the address */
    LPFIBER_START_ROUTINE fn;
    u32 esp;                        /* while it does not run: its registers are there */
    void *seh;
    u32 stack_top, stack_low, stack_end, stack_guard;   /* as in struct teb and struct thread */
    u32 stack_h;                    /* its own stack, which this structure is at the top of; 0: a thread's */
};

/* the running fiber f, as far as the thread has it, and back */
static void keep(const struct thread *me, struct fiber *f)
{
    f->seh = me->teb.seh;
    f->stack_top = me->teb.stack_top;
    f->stack_low = me->teb.stack_low;
    f->stack_end = me->stack_end;
    f->stack_guard = me->stack_guard;
}

static void take(struct thread *me, struct fiber *f)
{
    me->teb.seh = f->seh;
    me->teb.stack_top = f->stack_top;
    me->teb.stack_low = f->stack_low;
    me->stack_end = f->stack_end;
    me->stack_guard = f->stack_guard;
    me->fiber_h = f->stack_h;
    me->teb.FIBER_DATA = (u32)f;
}

EXPORT LPVOID WINAPI ConvertThreadToFiber(LPVOID param)
{
    struct fiber *f = alloc(sizeof *f);
    if (!f) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    f->param = param;
    k32_self()->teb.FIBER_DATA = (u32)f;
    return f;
}

static void __attribute__((noreturn, used)) fiber_entry(void)
{
    struct fiber *f = (struct fiber *)k32_self()->teb.FIBER_DATA;
    /* the function is a thread's: what it leaves in EAX is the exit code */
    ExitThread(((LPTHREAD_START_ROUTINE)(void *)f->fn)(f->param));
}

/* the registers a function keeps, then the other stack; the system DLLs'
 * code is not interrupted, so the TIB and ESP change together */
void __attribute__((regparm(2))) fiber_jump(u32 *from, u32 to);
__asm__(".globl _fiber_jump\n"
        "_fiber_jump:\n"
        "    pushl %ebp\n"
        "    pushl %ebx\n"
        "    pushl %esi\n"
        "    pushl %edi\n"
        "    movl %esp, (%eax)\n"
        "    movl %edx, %esp\n"
        "    popl %edi\n"
        "    popl %esi\n"
        "    popl %ebx\n"
        "    popl %ebp\n"
        "    ret\n");

EXPORT LPVOID WINAPI CreateFiber(SIZE_T size, LPFIBER_START_ROUTINE fn, LPVOID param)
{
    /* like CreateThread's stack: at least what the program's header says */
    u32 least = exe_stack(cur->exe), h;
    if (size < least)
        size = least;
    u32 st = size > 0x7FFE0000u ? 0 : fiber_stack(size = (size + 0xFFFF) & ~0xFFFFu, &h);
    if (!st) {
        SETERR(ERROR_NOT_ENOUGH_MEMORY);
        return NULL;
    }
    struct fiber *f = (struct fiber *)(st + size - 64);
    _Static_assert(sizeof *f <= 64, "the fiber at the top of its stack");
    memset(f, 0, sizeof *f);
    f->param = param;
    f->fn = fn;
    f->seh = (void *)-1;
    f->stack_top = (u32)f;
    f->stack_low = st;
    f->stack_end = st - STACK_SPARE;
    f->stack_guard = stack_close_at(f->stack_end);
    f->stack_h = h;
    u32 *sp = (u32 *)f - 1;             /* fiber_entry starts with ESP as after a CALL */
    *--sp = (u32)fiber_entry;
    f->esp = (u32)(sp - 4);             /* EBP, EBX, ESI, EDI: 0 */
    return f;
}

EXPORT VOID WINAPI SwitchToFiber(LPVOID to)
{
    struct thread *me = k32_self();
    struct fiber *f = (struct fiber *)me->teb.FIBER_DATA, *g = to, none;
    if (g == f)
        return;
    keep(me, f ? f : &none);            /* a thread that is no fiber does not come back */
    take(me, g);
    fiber_jump(f ? &f->esp : &none.esp, g->esp);
}

EXPORT VOID WINAPI DeleteFiber(LPVOID p)
{
    struct fiber *f = p;
    if (f == (struct fiber *)k32_self()->teb.FIBER_DATA)
        ExitThread(1);                  /* the stack goes with the thread */
    if (f->stack_h)
        dpmi_free(f->stack_h);
    else
        release(f);
}
