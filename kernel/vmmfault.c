/* SPDX-License-Identifier: GPL-2.0-or-later
 * Fault handlers of VxDs: Hook/Unhook_V86_Fault, _PM_Fault and
 * _VMM_Fault, NMI handlers and events, Hook_Invalid_Page_Fault.
 * Specification: docs/cleanroom/vxd-services.md, section 24.
 *
 * One chain per mode and fault number, the handler installed last first.
 * It sees the faults that the kernel's own emulation has no answer for,
 * before the VM or its program does. The end of a chain is a thunk that
 * notes that nobody took the fault. */
#include "kernel.h"
#include "vmmint.h"

u32 vxd_call(u32 proc, struct cregs *c);    /* vxdcall.asm */

#define NFAULTS 0x50u
#define CPU_FAULTS 0x20u            /* the vectors the processor raises */

static u32 chain[FAULT_MODES][NFAULTS];     /* the handler called first, 0 none */
static u32 mask[FAULT_MODES];       /* bit n: CPU fault n has a handler */
static u32 chain_end;               /* the "previous handler" of the last one */
static int passed;                  /* a chain came to its end */

static void s_chain_end(struct sregs *f) { (void)f; passed = 1; }

static int there(u32 a) { return mm_lin_to_phys(a) != ~0u; }

/* The variable a hook procedure jumps through to the one before it.
 * BeginProc puts it in front of a HOOK_PROC: a short jump to the
 * procedure over "jmp [variable]" (the DDK's debug build adds a dword).
 * NULL: proc has no such header. */
static u32 *hook_var(u32 proc)
{
    for (u32 n = 8; n <= 12; n += 4) {
        if (proc < n || !there(proc - n) || !there(proc))
            return NULL;
        const u8 *h = (const u8 *)(proc - n);
        if (h[0] == 0xEB && h[1] == n - 2 && h[2] == 0xFF && h[3] == 0x25) {
            u32 var;
            memcpy(&var, h + 4, 4);
            return there(var) && there(var + 3) ? (u32 *)var : NULL;
        }
    }
    return NULL;
}

static void set_first(int mode, u32 n, u32 proc)
{
    chain[mode][n] = proc == chain_end ? 0 : proc;
    if (n < CPU_FAULTS)
        mask[mode] = (mask[mode] & ~(1u << n)) | (chain[mode][n] ? 1u << n : 0);
}

/* The handler a VxD hears of: the first of the chain, or the chain's end
 * for the faults that Windows 98 SE itself has handlers for (from
 * Device_Init on). 0: none. */
static u32 first_of(int mode, u32 n)
{
    static const u32 own[2][FAULT_MODES] = { { 0, 0xFFFFFFFB, 0x400 }, { 0x60C0, 0xFFFFFFFB, 0x4480 } };
    u32 p = chain[mode][n];
    return p ? p : n < CPU_FAULTS && own[vmm_init_stage() != 0][mode] >> n & 1 ? chain_end : 0;
}

/* EAX = fault, ESI = handler; ESI = the previous one, 0 if none. A hook
 * procedure's variable gets it too, or the end of the chain. */
static void hook_fault(struct sregs *f, int mode)
{
    u32 n = f->eax, proc = f->esi;
    if (n == 2 || n >= NFAULTS || !proc) {
        f->eflags |= EFL_CF;
        return;
    }
    u32 prev = first_of(mode, n), *var = hook_var(proc);
    if (var)
        *var = prev ? prev : chain_end;
    set_first(mode, n, proc);
    f->esi = prev;
    f->eflags &= ~EFL_CF;
}

/* EAX = fault, ESI = hook procedure. CF: a bad number, a procedure
 * without the header or not in a chain, or one without it before it. */
static void unhook_fault(struct sregs *f, int mode)
{
    u32 n = f->eax, proc = f->esi, *mine = n < NFAULTS && n != 2 && proc ? hook_var(proc) : NULL;
    f->eflags |= EFL_CF;
    if (!mine)
        return;
    if (chain[mode][n] == proc) {
        set_first(mode, n, *mine);
        f->eflags &= ~EFL_CF;
        return;
    }
    for (u32 p = chain[mode][n], guard = 0; p && p != chain_end && guard < 256; guard++) {
        u32 *var = hook_var(p);
        if (!var)
            return;
        if (*var == proc) {
            *var = *mine;
            f->eflags &= ~EFL_CF;
            return;
        }
        p = *var;
    }
}

static void s_hook_v86(struct sregs *f) { hook_fault(f, FAULT_V86); }
static void s_hook_pm(struct sregs *f) { hook_fault(f, FAULT_PM); }
static void s_hook_vmm(struct sregs *f) { hook_fault(f, FAULT_VMM); }
static void s_unhook_v86(struct sregs *f) { unhook_fault(f, FAULT_V86); }
static void s_unhook_pm(struct sregs *f) { unhook_fault(f, FAULT_PM); }
static void s_unhook_vmm(struct sregs *f) { unhook_fault(f, FAULT_VMM); }

/* Get_Fault_Hook_Addrs: EAX = fault; EDX, ESI, EDI = the V86, protected
 * mode and VMM handler, 0 for none */
static void s_get_hooks(struct sregs *f)
{
    u32 n = f->eax;
    if (n == 2 || n >= NFAULTS) {
        f->eflags |= EFL_CF;
        return;
    }
    f->edx = first_of(FAULT_V86, n);
    f->esi = first_of(FAULT_PM, n);
    f->edi = first_of(FAULT_VMM, n);
    f->eflags &= ~EFL_CF;
}

/* cpu.c and dpmi.c: 1 if a VxD handled the fault */
int vmm_fault(struct regs *r, int mode)
{
    if (r->vec >= CPU_FAULTS || !(mask[mode] >> r->vec & 1))
        return 0;
    /* EBP is the frame from EDI on, which is laid out as client registers
     * are, for a ring 0 fault too (without a stack pointer then) */
    struct cregs c = { 0, vmm_handle(vm_cur), 0, 0, 0, 0, (u32)&r->edi };
    int outer = passed;
    passed = 0;
    vmm_call(chain[mode][r->vec], &c);
    int taken = !passed;
    passed = outer;
    return taken;
}

/* --------------------------------------------------------------- NMI */

#define MAX_NMI_EVENTS 8
static const u8 ret_insn = 0xC3;
static u32 nmi_first = (u32)&ret_insn;
static u32 nmi_events[MAX_NMI_EVENTS];
static volatile u8 nmi_waits;       /* events to call */

static void s_get_nmi(struct sregs *f) { f->esi = nmi_first; }
static void s_set_nmi(struct sregs *f) { nmi_first = f->esi; }

static void s_hook_nmi_event(struct sregs *f)
{
    for (u32 i = 0; i < MAX_NMI_EVENTS; i++)
        if (!nmi_events[i]) {
            nmi_events[i] = f->esi;
            return;
        }
    kprintf("vmm: Hook_NMI_Event: too many\n");
}

static void s_unhook_nmi_event(struct sregs *f)
{
    for (u32 i = 0; i < MAX_NMI_EVENTS; i++)
        if (nmi_events[i] == f->esi) {
            for (; i + 1 < MAX_NMI_EVENTS; i++)
                nmi_events[i] = nmi_events[i + 1];
            nmi_events[i] = 0;
            return;
        }
}

/* The events, in the order they were installed, where services may be
 * called: at once when the NMI stopped a VM, else at the next timer tick */
void vmm_nmi_events(void)
{
    if (!nmi_waits)
        return;
    nmi_waits = 0;
    for (u32 i = 0; i < MAX_NMI_EVENTS && nmi_events[i]; i++) {
        struct cregs c = { 0, vmm_handle(vm_cur), 0, 0, 0, 0, vmm_client(vm_cur) };
        vmm_call(nmi_events[i], &c);
    }
}

/* An NMI: the handlers, each jumping to the one before it, at whatever
 * point the machine was. 0 with no VxD interested in it. */
int vmm_nmi(struct regs *r)
{
    if (nmi_first == (u32)&ret_insn && !nmi_events[0])
        return 0;
    struct cregs c = { 0 };
    vxd_call(nmi_first, &c);
    nmi_waits = 1;
    if ((r->eflags & EFL_VM) || (r->cs & 3))
        vmm_nmi_events();
    return 1;
}

/* ----------------------------------------------- invalid page faults */

#define MAX_IPF 8
#define IPF_PGDIR 0x001u
#define IPF_V86PG 0x002u
#define IPF_V86PGH 0x004u
#define IPF_VMM 0x040u
#define IPF_PM 0x080u
#define IPF_V86 0x100u
static u32 ipf_hooks[MAX_IPF], nipf;

static void s_hook_ipf(struct sregs *f)
{
    SETF(f, EFL_CF, nipf == MAX_IPF);
    if (nipf < MAX_IPF)
        ipf_hooks[nipf++] = f->esi;
}

static void s_unhook_ipf(struct sregs *f)
{
    for (u32 i = 0; i < nipf; i++)
        if (ipf_hooks[i] == f->esi) {
            for (nipf--; i < nipf; i++)
                ipf_hooks[i] = ipf_hooks[i + 1];
            f->eflags &= ~EFL_CF;
            return;
        }
    f->eflags |= EFL_CF;
}

/* A page fault at lin that the kernel's own paging did not resolve: the
 * procedures, the newest first, until one returns with CF clear. 1: the
 * instruction runs again. */
int vmm_invalid_page(struct regs *r, uptr lin)
{
    if (!nipf)
        return 0;
    u32 page = lin >> 12, *pte = mm_pte_ptr(lin);
    struct vm *v = vm_cur, *h = vmmv86_owner(lin, &page);
    struct { u32 lin, page, pte, vm, flags; } ipf = { lin, page, pte ? *pte : 0, vmm_handle(h ? h : v), 0 };
    ipf.flags = r->eflags & EFL_VM ? IPF_V86 : r->cs & 3 ? IPF_PM : IPF_VMM;
    if (!pte)
        ipf.flags |= IPF_PGDIR;
    if (h)
        ipf.flags |= lin < 0x110000u ? IPF_V86PG : IPF_V86PGH;
    for (u32 i = nipf; i--;) {
        struct cregs c = { 0, vmm_handle(v), 0, 0, 0, (u32)&ipf, vmm_client(v) };
        if (!(vmm_call(ipf_hooks[i], &c) & EFL_CF))
            return 1;
    }
    return 0;
}

void vmmfault_services(void (*reg)(u32, void (*)(struct sregs *)))
{
    chain_end = vmm_thunk(0x1007F, s_chain_end);
    reg(0x16, s_get_nmi);           /* Get_NMI_Handler_Addr */
    reg(0x17, s_set_nmi);           /* Set_NMI_Handler_Addr */
    reg(0x18, s_hook_nmi_event);    /* Hook_NMI_Event */
    reg(0x140, s_unhook_nmi_event); /* Unhook_NMI_Event */
    reg(0x7E, s_get_hooks);         /* Get_Fault_Hook_Addrs */
    reg(0x7F, s_hook_v86);          /* Hook_V86_Fault */
    reg(0x80, s_hook_pm);           /* Hook_PM_Fault */
    reg(0x81, s_hook_vmm);          /* Hook_VMM_Fault */
    reg(0x119, s_unhook_v86);       /* Unhook_V86_Fault */
    reg(0x11A, s_unhook_pm);        /* Unhook_PM_Fault */
    reg(0x11B, s_unhook_vmm);       /* Unhook_VMM_Fault */
    reg(0xE9, s_hook_ipf);          /* Hook_Invalid_Page_Fault */
    reg(0xEA, s_unhook_ipf);        /* Unhook_Invalid_Page_Fault */
}
