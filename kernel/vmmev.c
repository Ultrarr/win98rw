/* SPDX-License-Identifier: GPL-2.0-or-later
 * VMM events and time-outs for VxDs: global, VM, priority and restricted
 * events, global, VM and asynchronous time-outs.
 * Specification: docs/cleanroom/vxd-services.md, section 14.
 *
 * Our model (a choice): an event or time-out is a slot; the timer
 * interrupt (vm_irq0), the end of a hardware interrupt a VxD took while
 * a VM ran (cpu.c) and Time_Slice_Sleep run what is due, oldest first,
 * with interrupts off, as IOS's time-outs run (ios.c). A tick inside a
 * VxD's own code runs the asynchronous time-outs only (vmmev_run_async). Events never run
 * inside the service that schedules them, so the Call_* services always
 * return a handle, and the conditions of priority events (PEF_WAIT_*)
 * hold trivially: one CPU, no critical section is ever owned across a
 * tick, no VM is in a hardware interrupt at that point. */
#include "kernel.h"
#include "vmmint.h"

#define MAX_EV 64

enum { EV_GLOBAL = 1, EV_VM, EV_PRIO, EV_RESTR, EV_TO_GLOBAL, EV_TO_VM, EV_TO_ASYNC, EV_TO_THREAD };

static struct ev {
    u8 kind;
    u32 proc, ref, vm, due, seq;
} evs[MAX_EV];
static u32 seq;
static u32 nev;                     /* slots in use: the timer tick looks at none when 0 */
static int running;
u32 vxd_events;
static int waiting;                 /* one waits for its time: */
static u32 first_due;               /* the earliest, or one cancelled since */

static u32 add(int kind, u32 proc, u32 ref, u32 vm, u32 ms)
{
    if (!proc)
        return 0;
    for (u32 i = 0; i < MAX_EV; i++)
        if (!evs[i].kind) {
            struct ev *e = &evs[i];
            e->kind = (u8)kind;
            nev++;
            e->proc = proc;
            e->ref = ref;
            e->vm = vm;
            e->due = vtd_ms() + ms;
            e->seq = seq++;
            if (!waiting || (int)(e->due - first_due) < 0) {
                waiting = 1;
                first_due = e->due;
                vtd_arm();
            }
            return (u32)e;
        }
    kprintf("vmm: no room for an event or time-out\n");
    return 0;
}

static int is_to(int k) { return k >= EV_TO_GLOBAL; }

static void cancel(u32 h, int to)
{
    for (u32 i = 0; i < MAX_EV; i++)
        if (h == (u32)&evs[i] && evs[i].kind && is_to(evs[i].kind) == to) {
            evs[i].kind = 0;
            nev--;
        }
}

/* When the timer has to come for the first of them (vtd_ms); 0: never */
int vmmev_next(u32 *due)
{
    u32 d;
    int ios = ios_next_timeout(&d);
    if (!waiting && !ios)
        return 0;
    *due = !ios || (waiting && (int)(first_due - d) < 0) ? first_due : d;
    return 1;
}

/* Run what is due. Each runs once, in the order it was made; a callback
 * may make new ones (they wait for the next run). */
static void run(int async)
{
    if (!nev) {
        waiting = 0;                /* cancelled */
        return;
    }
    u32 now = vtd_ms(), limit = seq;
    for (;;) {
        struct ev *e = 0;
        waiting = 0;
        for (u32 i = 0; i < MAX_EV; i++) {
            struct ev *x = &evs[i];
            if (!x->kind)
                continue;
            if (!waiting || (int)(x->due - first_due) < 0) {
                waiting = 1;
                first_due = x->due;
            }
            if ((int)(x->seq - limit) >= 0 || (async && x->kind != EV_TO_ASYNC))
                continue;
            if (is_to(x->kind) && (int)(now - x->due) < 0)
                continue;
            if (!e || (int)(x->seq - e->seq) < 0)
                e = x;
        }
        if (!e)
            break;
        struct ev c = *e;
        e->kind = 0;
        nev--;
        u32 thread = 0;
        if (c.kind == EV_TO_THREAD) {
            thread = c.vm;
            c.vm = 0;
        }
        struct vm *v = c.vm ? vmm_vm_of(c.vm) : vm_cur;
        if (!v && c.kind != EV_RESTR)
            continue;               /* its VM is gone */
        struct cregs r = { 0, c.vm ? c.vm : vmm_handle(vm_cur), 0, c.ref, 0, thread,
                           vmm_client(v ? v : vm_cur) };
        if (is_to(c.kind))
            r.ecx = now - c.due;    /* how late */
        vxd_events++;
        vmm_call(c.proc, &r);
        vxd_events--;
    }
    vtd_arm();
}

void vmmev_run(void)
{
    if (running)
        return;
    running = 1;
    run(0);
    running = 0;
}

/* The timer came while a VxD's own code ran with interrupts on: only
 * asynchronous time-outs may interrupt that. The others would enter the
 * VxD again in the middle of its work (VFAT's lists were damaged so). */
void vmmev_run_async(void) { run(1); }

/* From code that blocks in ring 0 waiting for a driver (IOS's synchronous
 * requests): what is due runs even inside another event's callback, as
 * events are serviced while Windows 98 blocks a thread on a semaphore
 * (the callback may itself be what waits, VOLTRACK's are). */
void vmmev_run_blocked(void)
{
    int was = running;
    running = 0;
    vmmev_run();
    running = was;
}

/* For the kernel's own services: a VM time-out calling proc (VxD code or
 * a vmm_thunk) with EDX = ref; the handle, 0 if there is no room. */
u32 vmmev_vm_timeout(u32 proc, u32 ref, u32 vm, u32 ms) { return add(EV_TO_VM, proc, ref, vm, ms); }
/* A global event for the kernel's own services (SHELL_Message's
 * callback); the handle, 0 if there is no room. */
u32 vmmev_global_event(u32 proc, u32 ref) { return add(EV_GLOBAL, proc, ref, 0, 0); }
void vmmev_cancel_timeout(u32 h) { cancel(h, 1); }
void vmmev_cancel_event(u32 h) { cancel(h, 0); }

/* Schedule_Global_Event / Call_Global_Event: ESI = procedure, EDX =
 * reference data; ESI = handle */
static void s_global_event(struct sregs *f) { f->esi = add(EV_GLOBAL, f->esi, f->edx, 0, 0); }

/* Schedule_VM_Event / Call_VM_Event: EBX = VM */
static void s_vm_event(struct sregs *f) { f->esi = add(EV_VM, f->esi, f->edx, f->ebx, 0); }

/* Call_Priority_VM_Event: EAX = boost, EBX = VM, ECX = flags, EDX =
 * reference data, ESI = procedure, EDI = time-out (PEF_TIME_OUT); ESI =
 * handle. The callback sees CF clear: it never times out here. */
static void s_prio_event(struct sregs *f) { f->esi = add(EV_PRIO, f->esi, f->edx, f->ebx, 0); }

/* Call_Restricted_Event: the same registers; EBX is a thread with
 * PEF_THREAD_EVENT, run as given */
static void s_restr_event(struct sregs *f) { f->esi = add(EV_RESTR, f->esi, f->edx, f->ebx, 0); }

static void s_cancel_event(struct sregs *f) { cancel(f->esi, 0); }

static void set_to(struct sregs *f, int kind, u32 vm)
{
    f->esi = f->eax ? add(kind, f->esi, f->edx, vm, f->eax) : 0;    /* 0 ms: none (SE) */
}

/* Set_Global_Time_Out / Set_Async_Time_Out: EAX = ms, EDX = reference
 * data, ESI = procedure; ESI = handle, 0 on failure. Set_VM_Time_Out:
 * EBX = VM too. The callback gets ECX = how many ms late it is. */
static void s_global_to(struct sregs *f) { set_to(f, EV_TO_GLOBAL, 0); }
static void s_async_to(struct sregs *f) { set_to(f, EV_TO_ASYNC, 0); }
static void s_vm_to(struct sregs *f) { set_to(f, EV_TO_VM, f->ebx); }

/* Set_Thread_Time_Out: EDI = thread; the callback gets it back in EDI.
 * It runs in the VM the tick finds, as every time-out here. */
static void s_thread_to(struct sregs *f) { set_to(f, EV_TO_THREAD, f->edi); }

/* Cancel_Time_Out: ESI = handle (0 allowed) */
static void s_cancel_to(struct sregs *f) { cancel(f->esi, 1); }

/* Time_Slice_Sleep(EAX = ms): our ring 0 cannot give the processor away;
 * what is due runs and the call returns (our choice) */
static void s_sleep(struct sregs *f) { (void)f; vmmev_run(); }

INIT void vmmev_services(void (*reg)(u32, void (*)(struct sregs *)))
{
    reg(0x0E, s_global_event);      /* Schedule_Global_Event */
    reg(0x10, s_global_event);      /* Call_Global_Event */
    reg(0x0F, s_vm_event);          /* Schedule_VM_Event */
    reg(0x11, s_vm_event);          /* Call_VM_Event */
    reg(0x12, s_cancel_event);      /* Cancel_Global_Event */
    reg(0x13, s_cancel_event);      /* Cancel_VM_Event */
    reg(0x14, s_prio_event);        /* Call_Priority_VM_Event */
    reg(0x15, s_cancel_event);      /* Cancel_Priority_VM_Event */
    reg(0x15A, s_restr_event);      /* Call_Restricted_Event */
    reg(0x15B, s_cancel_event);     /* Cancel_Restricted_Event */
    reg(0x3C, s_global_to);         /* Set_Global_Time_Out */
    reg(0x3D, s_vm_to);             /* Set_VM_Time_Out */
    reg(0xFD, s_thread_to);         /* Set_Thread_Time_Out */
    reg(0xFE, s_async_to);          /* Set_Async_Time_Out */
    reg(0x3E, s_cancel_to);         /* Cancel_Time_Out */
    reg(0x161, s_sleep);            /* Time_Slice_Sleep */
}
