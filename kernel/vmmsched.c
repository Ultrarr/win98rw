/* SPDX-License-Identifier: GPL-2.0-or-later
 * Scheduling services for VxDs: time slices, idle callbacks,
 * must-complete sections.
 * Specification: docs/cleanroom/vxd-services.md, section 24.
 *
 * The scheduler (vm.c) goes round the VMs that can run, 20 ms each. */
#include "kernel.h"
#include "vmmint.h"

#define TS_EXCLUSIVE 0x001u         /* VMStat_* of CB_VM_Status */
#define TS_BACKGROUND 0x002u
#define TS_HIGH_PRI_BACK 0x200u
#define TS_SETTABLE (TS_BACKGROUND | TS_HIGH_PRI_BACK)

static struct vm *vm_arg(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    if (!v)
        kprintf("vmm: a time slice service for %x, which is not a VM\n", f->ebx);
    return v;
}

/* Get_Time_Slice_Priority: EBX = VM; EAX = flags, ECX and EDX = the
 * foreground and background priority, ESI = percent of the processor
 * (Windows 95 and later: always 100, 50, 100) */
static void s_get_prio(struct sregs *f)
{
    struct vm *v = vm_arg(f);
    f->eax = v ? *vmm_status(v) & (TS_EXCLUSIVE | TS_SETTABLE) : 0;
    f->ecx = 100;
    f->edx = 50;
    f->esi = 100;
}

/* Set_Time_Slice_Priority: EAX = flags, EBX = VM, ECX, EDX = priorities,
 * which do not matter. The Exclusive flag is not taken from here, as in
 * Windows 98 SE. */
static void s_set_prio(struct sregs *f)
{
    struct vm *v = vm_arg(f);
    SETF(f, EFL_CF, !v);
    if (!v)
        return;
    u32 *st = vmm_status(v);
    *st = (*st & ~TS_SETTABLE) | (f->eax & TS_SETTABLE);
    v->fg_only = v->id != 1 && !(f->eax & TS_BACKGROUND);
}

/* Get_Time_Slice_Info: EAX = VMs scheduled, EBX = the current one, ECX =
 * how many of them are idle */
static void s_slice_info(struct sregs *f)
{
    f->eax = f->ecx = 0;
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vm_alive(&vms[i]) && !vms[i].suspended) {
            f->eax++;
            f->ecx += vms[i].idled && &vms[i] != vm_cur;
        }
    f->ebx = vmm_handle(vm_cur);
}

/* Adjust_Execution_Time: EAX = ms more (or less) for VM EBX's slice, this
 * one if it runs, else its next */
static void s_adjust_time(struct sregs *f)
{
    struct vm *v = vm_arg(f);
    if (v)
        vm_adjust_slice(v, (s32)f->eax);
}

/* Release_Time_Slice: the current VM's slice is over: another one that can
 * run does so from the next timer tick on (our choice: it does not sleep
 * until Wake_Up_VM) */
static void s_release_slice(struct sregs *f) { (void)f; vm_end_slice(); }

/* Wake_Up_VM: EBX = VM, the next one to run */
static void s_wake_vm(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    if (v) {
        v->idled = 0;
        vm_wake_next = v;
    }
}

/* ------------------------------------------------------ idle callbacks */

#define MAX_IDLE 8
static u32 idle_procs[MAX_IDLE];
u32 vmm_idle_procs;                 /* how many; vm.c asks for vmm_idle only then */
static u32 idle_ms;

int vmm_list_add(u32 *list, u32 *n, u32 max, u32 proc)
{
    if (*n == max)
        return 0;
    list[(*n)++] = proc;
    return 1;
}

int vmm_list_del(u32 *list, u32 *n, u32 proc)
{
    for (u32 i = 0; i < *n; i++)
        if (list[i] == proc) {
            for (--*n; i < *n; i++)
                list[i] = list[i + 1];
            return 1;
        }
    return 0;
}

/* Call_When_Idle: ESI = callback; CF if there is no room */
static void s_when_idle(struct sregs *f)
{
    SETF(f, EFL_CF, !vmm_list_add(idle_procs, &vmm_idle_procs, MAX_IDLE, f->esi));
}

static void s_cancel_idle(struct sregs *f)
{
    SETF(f, EFL_CF, !vmm_list_del(idle_procs, &vmm_idle_procs, f->esi));
}

/* vm.c: the running VM has nothing to do. When that is so for every VM
 * that can run, the callbacks are called, the newest first, until one
 * returns with CF clear; at most once a millisecond (our choice). */
void vmm_idle(void)
{
    vm_cur->idled = 1;
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vm_alive(&vms[i]) && !vms[i].idled && !vms[i].suspended && !vms[i].fg_only)
            return;
    if (vmm_nesting() || idle_ms == vtd_ms())
        return;
    idle_ms = vtd_ms();
    for (u32 i = 0; i < MAX_VMS; i++)
        vms[i].idled = 0;
    for (u32 i = vmm_idle_procs; i--;) {
        struct cregs c = { 0, vmm_handle(&vms[0]), 0, 0, 0, 0, vmm_client(vm_cur) };
        if (!(vmm_call(idle_procs[i], &c) & EFL_CF))
            return;
    }
}

/* ----------------------------------------------- must-complete sections */

#define PEND_CLOSE 2u               /* THREADTERM_STATUS_NUKE_PEND */
#define PEND_SUSPEND 4u             /* THREADTERM_STATUS_SUSPEND_PEND */

/* Each VM has one thread here, so the section is the VM's. */
void vmm_enter_must(void) { vm_cur->must++; }

/* What was asked for meanwhile happens at the end of the outermost
 * section; the VM stops running when its time slice ends, now. */
void vmm_leave_must(void)
{
    struct vm *v = vm_cur;
    if (!v->must) {
        kprintf("vmm: _LeaveMustComplete without _EnterMustComplete\n");
        return;
    }
    if (--v->must)
        return;
    u32 pend = v->must_pend;
    v->must_pend = 0;
    if (pend & PEND_CLOSE)
        vm_close(v);
    else if (pend & PEND_SUSPEND)
        vmm_suspend(v);
    if (pend)
        vm_end_slice();
}

/* Suspend_VM and Close_VM (vmm.c) ask first: 1 if it has to wait */
int vmm_must_wait(struct vm *v, int close)
{
    if (!v->must)
        return 0;
    v->must_pend |= close ? PEND_CLOSE : PEND_SUSPEND;
    return 1;
}

/* Resume_VM: 1 if the suspension had not begun yet */
int vmm_must_resume(struct vm *v)
{
    if (!(v->must_pend & PEND_SUSPEND))
        return 0;
    v->must_pend &= ~PEND_SUSPEND;
    return 1;
}

static u32 c_term_status(u32 thread)
{
    struct vm *v = vmm_vm_of_thread(thread);
    return v ? v->must_pend : 0;
}

INIT void vmmsched_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)))
{
    reg(0x32, s_get_prio);          /* Get_Time_Slice_Priority */
    reg(0x33, s_set_prio);          /* Set_Time_Slice_Priority */
    reg(0x36, s_slice_info);        /* Get_Time_Slice_Info */
    reg(0x37, s_adjust_time);       /* Adjust_Execution_Time */
    reg(0x38, s_release_slice);     /* Release_Time_Slice */
    reg(0x39, s_wake_vm);           /* Wake_Up_VM */
    reg(0x3A, s_when_idle);         /* Call_When_Idle */
    reg(0x12B, s_cancel_idle);      /* Cancel_Call_When_Idle */
    creg(0x135, vmm_enter_must);    /* _EnterMustComplete */
    creg(0x136, vmm_leave_must);    /* _LeaveMustComplete */
    creg(0x138, c_term_status);     /* _GetThreadTerminationStatus */
}
