/* SPDX-License-Identifier: GPL-2.0-or-later
 * VMM services for VxDs (virtual device drivers of Windows 3.x/9x).
 *
 * VxDs run in ring 0 in the kernel's address space. They call the VMM and
 * each other with INT 20h followed by a dword (device id << 16 | service);
 * the first call patches those six bytes into CALL [slot] (or JMP [slot]
 * for VxDJmp, service bit 15), as the Windows 9x VMM does, so later calls
 * go straight to the service.
 *
 * A VM handle is the address of the VM's control block (cb_s): status,
 * High_Linear (an alias of the VM's first 4 MiB at 0xB0000000 + 4 MiB per
 * VM, supervisor only), Client_Pointer (the VM's Client_Reg_Struc, which is
 * our struct regs from EDI on) and the VM id. Devices may claim space in
 * every control block (_Allocate_Device_CB_Area).
 *
 * Services we do not have yet are logged by name and return with CF set
 * (C-style ones also with EAX = 0); for the Get_Profile_* family that is
 * "not in SYSTEM.INI", which makes a VxD use its defaults. */
#include "kernel.h"
#include "bootinfo.h"
#include "vmmsvc.h"
#include "vmmint.h"
#include "cmint.h"
#include "settings.h"
#include "ifs.h"
#include "../common/reg.h"
#include <stddef.h>

#define NSVC (NELEM(vmm_svc_name))
#define CB_SIZE 4096u
#define HIGH_LIN_BASE 0xB0000000u
#define VMCB_ID 0x62634D56u         /* 'VMcb' */

struct vmcb {
    u32 status, high_linear, client, vmid, signature;
};

u32 vxd_call(u32 proc, struct cregs *c);
extern char regsvc_common[], regsvc_common4[], csvc_common[];
void k_localize_stack(void);

/* A VM handle is the linear address of the VM's control block. On Windows
 * 98 SE it is 74h into a page, and EAPCI.VXD's interrupt handler relies on
 * it (docs/cleanroom/vxd-services.md, section 19). */
#define CB_OFS 0x74u
#define CB_ROOM (CB_SIZE - CB_OFS)
static u32 cb_page[MAX_VMS];        /* a VM's page: its own from the first time the VM exists on */
static u8 thcbs[MAX_VMS][256] __attribute__((aligned(16)));    /* thread handles */
static u32 cb_next = 0x100;         /* first free byte for device CB areas */
static struct regs *cur_frame;      /* the running VM's client registers */
static u32 svc_tab[NSVC];           /* VMM service entry points */
static u8 svc_seen[(NSVC + 7) / 8];

#define MAX_VXDS 64
#define MAX_PORT_HANDLERS 512
static struct ddb *devs[MAX_VXDS];
static u32 ndevs;
int vmm_active;
int vmm_trace;                  /* log VxD calls into DOS (test mode) */
static int boot_io;                 /* the loader's buffer is there: DOS file I/O works */
static int in_dyn_init;             /* Sys_Dynamic_Device_Init is being sent */
static int ios_init;                /* IOS initialises its drivers (in Device_Init's time) */

static u32 handle(struct vm *v) { return cb_page[v->id - 1] + CB_OFS; }
static struct vmcb *cb(struct vm *v) { return (struct vmcb *)handle(v); }


static struct vm *vm_of(u32 h)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if (h == handle(&vms[i]) && vm_alive(&vms[i]))
            return &vms[i];
    return NULL;
}

static struct regs *client_of(struct vm *v)
{
    return v == vm_cur ? cur_frame : &v->regs;
}

/* Before control goes to VxD code: every Client_Pointer up to date, and
 * what CB_VM_Status says about the client's mode: VxDs decide by it
 * whether a client's pointer is a segment or a selector (VIWD.VXD). */
#define VMSTAT_PM_EXEC 0x20u
#define VMSTAT_PM_APP 0x40u
#define VMSTAT_PM_USE32 0x80u

static void sync_cbs(void)
{
    for (u32 i = 0; i < MAX_VMS; i++) {
        struct vm *v = &vms[i];
        if (!vm_alive(v))
            continue;
        struct vmcb *c = cb(v);
        const struct regs *r = client_of(v);
        int app = dpmi_vm_client(v);
        c->client = (u32)&r->edi;
        c->status = (c->status & ~(VMSTAT_PM_EXEC | VMSTAT_PM_APP | VMSTAT_PM_USE32)) |
                    (app && !(r->eflags & EFL_VM) ? VMSTAT_PM_EXEC : 0) | (app ? VMSTAT_PM_APP : 0) |
                    (app & 2 ? VMSTAT_PM_USE32 : 0);
    }
}

void vmm_client_enter(struct regs *r)
{
    cur_frame = r;
}

/* The mini-VDD of the installed display driver. Without it there is still
 * VBE, so its failure must not stop the machine (docs/cleanroom/vdd.md,
 * "When the mini-VDD fails"): a call into its code goes through a guard,
 * and a ring 0 fault or a fatal error in there ends the call. From then on
 * its code is not called any more. */
struct guard {
    struct jbuf jb;
    struct guard *outer;
    struct vm *vm;
    struct regs *cur, *frame, client;
    u32 nest, begin, esp0;
};
static struct guard *guard;
static u32 nest_depth, begin_depth;
static const struct le_image *mini_img;
static int mini_dead;
INIT int vmm_mini_failed(void) { return mini_dead; }

void *vmm_guard_swap(void *g)
{
    void *old = guard;
    guard = g;
    return old;
}

static int in_mini(u32 a)
{
    for (u32 i = 0; mini_img && i < mini_img->nobj; i++)
        if (a - mini_img->base[i] < mini_img->size[i])
            return 1;
    return 0;
}

int vmm_in_failed(u32 addr) { return mini_dead && in_mini(addr); }

static void guard_enter(struct guard *g);
static void guard_failed(void);

/* The machine would stop here: at = the frame of the fault. Does not return
 * if the mini-VDD's call can be given up instead. That is not so for a
 * fault of the kernel's own under code the VxD runs nested, or for another
 * VM's. */
void vmm_guard_fault(const struct regs *at, const char *why)
{
    u32 room = (u32)guard - (u32)at;    /* on the stack of the call */
    if (!guard || vm_cur != guard->vm || room > 0x10000 ||
        (nest_depth != guard->nest && !in_mini(at->eip)))
        return;
    kprintf("vmm: the mini-VDD %s failed: %s at %p (address %p): it is not called any more\n",
            mini_img->name, why, at->eip, read_cr2());
    mini_dead = 1;
    k_longjmp(&guard->jb, 1);
}

static u32 call(u32 proc, struct cregs *c)
{
    sync_cbs();
    if (!in_mini(proc))
        return vxd_call(proc, c);
    if (mini_dead) {
        c->eax = 0;
        return EFL_CF;
    }
    struct guard g;
    guard_enter(&g);
    if (k_setjmp(&g.jb)) {
        guard_failed();
        c->eax = 0;
        return EFL_CF;
    }
    u32 fl = vxd_call(proc, c);
    guard = g.outer;
    return fl;
}

u32 vmm_call(u32 proc, struct cregs *c) { return call(proc, c); }
u32 vmm_handle(struct vm *v) { return handle(v); }
u32 vmm_client(struct vm *v) { sync_cbs(); return (u32)&client_of(v)->edi; }
struct vm *vmm_vm_of(u32 h) { return vm_of(h); }


/* ------------------------------------------------------------ thunks */

static u8 *thunk_mem;
static u32 thunk_used, thunk_room;

/* push id ; push handler ; jmp common */
static u8 *thunk_room_for(u32 n)
{
    if (thunk_used + n > thunk_room) {
        thunk_mem = heap_alloc(4096 - 16, 0);
        if (!thunk_mem)
            panic("vmm: out of memory for thunks");
        thunk_used = 0;
        thunk_room = 4096 - 16;
    }
    u8 *t = thunk_mem + thunk_used;
    thunk_used += n;
    return t;
}

/* push v at t; jmp to at t: what follows it */
static u8 *put_push(u8 *t, u32 v)
{
    t[0] = 0x68;
    memcpy(t + 1, &v, 4);
    return t + 5;
}

static void put_jmp(u8 *t, const char *to)
{
    u32 rel = (u32)to - (u32)(t + 5);
    t[0] = 0xE9;
    memcpy(t + 1, &rel, 4);
}

static u32 thunk_to(u32 id, void (*h)(struct sregs *), const char *common)
{
    u8 *t = thunk_room_for(15);
    put_jmp(put_push(put_push(t, id), (u32)h), common);
    return (u32)t;
}

/* A C function of the kernel's as VxDs may call it: with interrupts on
 * (csvc_common in vxdcall.asm) */
u32 vmm_centry(u32 fn)
{
    u8 *t = thunk_room_for(10);
    put_jmp(put_push(t, fn), csvc_common);
    return (u32)t;
}

static u32 thunk(u32 id, void (*h)(struct sregs *)) { return thunk_to(id, h, regsvc_common); }
u32 vmm_thunk(u32 id, void (*h)(struct sregs *)) { return thunk(id, h); }

static int builtin_id(u32 id);

static void svc_unimpl(struct sregs *f)
{
    u32 dev = f->id >> 16, n = f->id & 0x7FFF;
    if (dev == 1 && n < NSVC) {
        if (!(svc_seen[n / 8] & (1u << (n % 8))))
            kprintf("vmm: %s (VMM %x) is not implemented\n", vmm_svc_name[n], n);
        svc_seen[n / 8] |= (u8)(1u << (n % 8));
        if (vmm_svc_name[n][0] == '_')
            f->eax = 0;
    } else if ((dev == 3 || dev == 4) && n < 64) {
        static u64 seen[2];
        if (!(seen[dev - 3] >> n & 1))
            kprintf("vmm: %s service %x is not implemented\n", dev == 3 ? "VPICD" : "VDMAD", n);
        seen[dev - 3] |= 1ull << n;
        f->eax = 0;
    } else {
        kprintf("vmm: device %x service %x is %s\n", dev, n, builtin_id(dev) ? "not implemented" : "not available");
        f->eax = 0;
    }
    f->eflags |= EFL_CF;
}


/* ------------------------------------------------- VM handle services */

static void s_version(struct sregs *f)
{
    f->eax = 0x040A;                /* Windows 98 */
    f->ecx = 0;
    f->eflags &= ~EFL_CF;
}
/* the VM that VxD code runs for: a file system driver's call that goes on
 * after a wait may do so while another VM is the running one (fsdcall.c) */
static struct vm *for_vm(void)
{
    struct vm *v = fsd_vm();
    return v ? v : vm_cur;
}
static void s_cur_vm(struct sregs *f) { f->ebx = handle(for_vm()); }
static void s_test_cur(struct sregs *f) { SETF(f, EFL_ZF, f->ebx == handle(for_vm())); }
static void s_sys_vm(struct sregs *f) { f->ebx = handle(&vms[0]); }
static void s_test_sys(struct sregs *f) { SETF(f, EFL_ZF, f->ebx == handle(&vms[0])); }
static void s_validate(struct sregs *f) { SETF(f, EFL_CF, !vm_of(f->ebx)); }
static void s_next_vm(struct sregs *f)
{
    struct vm *v = vm_of(f->ebx);
    u32 i = v ? v->id : 0;
    for (u32 k = 0; k < MAX_VMS; k++) {
        struct vm *w = &vms[(i + k) % MAX_VMS];
        if (vm_alive(w)) {
            f->ebx = handle(w);
            return;
        }
    }
}
static void s_focus(struct sregs *f) { f->ebx = handle(vm_focus); }
static void s_reenter(struct sregs *f) { f->ecx = 0; f->eflags |= EFL_ZF; }
void svc_ok(struct sregs *f) { f->eflags &= ~EFL_CF; }
/* _Debug_Flags_Service, for the debugging VMM: only takes its argument off */
static void s_debug_flags(struct sregs *f) { (void)f; }
static void s_crit_status(struct sregs *f) { f->ecx = 0; f->eflags &= ~EFL_CF; f->eflags |= EFL_ZF; }

/* ---------------------------------------------- V86 interrupts, client */

struct hook { u32 proc; struct hook *next; };
static struct hook *int_hooks[256];

int vmm_hook_v86_int(u32 vec, u32 proc)
{
    struct hook *h = vec > 255 ? NULL : heap_alloc(sizeof *h, 0);
    if (!h)
        return 0;
    h->proc = proc;
    h->next = int_hooks[vec];
    int_hooks[vec] = h;
    return 1;
}

static void s_hook_v86_int(struct sregs *f)
{
    SETF(f, EFL_CF, !vmm_hook_v86_int(f->eax, f->esi));
}

/* Unhook_V86_Int_Chain: EAX = interrupt, ESI = the hook; CF if it is not
 * hooked */
static void s_unhook_v86_int(struct sregs *f)
{
    if (f->eax > 255) {
        f->eflags |= EFL_CF;
        return;
    }
    for (struct hook **p = &int_hooks[f->eax]; *p; p = &(*p)->next)
        if ((*p)->proc == f->esi) {
            struct hook *h = *p;
            *p = h->next;
            heap_free(h);
            f->eflags &= ~EFL_CF;
            return;
        }
    f->eflags |= EFL_CF;
}

/* A software INT from V86 code, CS:IP already past it. 1 if a VxD hook
 * took it. */
int vmm_v86_int(struct regs *r, u8 vec)
{
    for (struct hook *h = int_hooks[vec]; h; h = h->next) {
        struct cregs c = { vec, handle(vm_cur), 0, 0, 0, 0, (u32)&r->edi };
        if (!(call(h->proc, &c) & EFL_CF))
            return 1;
    }
    return 0;
}

/* A protected-mode client's selectors in its client register structure:
 * on Windows 98 Client_ES..GS (38h-44h) hold them, and a VxD called by the
 * client (PM API, PM callback) may read and change them there, for itself
 * (Map_Flat on a selector it put in Client_ES) or for the client. struct
 * regs keeps them in es..gs, so for the length of such a call they are
 * copied into the V86 segment slots and back. pm_slots counts the calls
 * that are in it. */
static u32 pm_slots;

struct pm_save { u32 v86[4]; int pm; };

static void pm_slots_in(struct regs *r, struct pm_save *s)
{
    s->pm = !(r->eflags & EFL_VM);
    if (!s->pm)
        return;
    s->v86[0] = r->v86_es; s->v86[1] = r->v86_ds; s->v86[2] = r->v86_fs; s->v86[3] = r->v86_gs;
    pm_sels_to_v86(r);
    pm_slots++;
}

static void pm_slots_out(struct regs *r, const struct pm_save *s)
{
    if (!s->pm)
        return;
    r->es = r->v86_es & 0xFFFF;
    r->ds = r->v86_ds & 0xFFFF;
    r->fs = r->v86_fs & 0xFFFF;
    r->gs = r->v86_gs & 0xFFFF;
    r->v86_es = s->v86[0]; r->v86_ds = s->v86[1]; r->v86_fs = s->v86[2]; r->v86_gs = s->v86[3];
    pm_slots--;
}

/* Map_Flat: AH, AL = offsets in the client register structure of a
 * selector and an offset (AL = -1: offset 0). EAX = the
 * linear address, -1 if the selector is not valid. */
static u32 map_flat(const struct regs *r, u32 ax)
{
    const u8 *cr = (const u8 *)&r->edi;
    u8 so = (u8)(ax >> 8), oo = (u8)ax;
    if ((oo != 0xFF && oo > 0x44) || so > 0x46)
        return (u32)-1;
    u32 off = oo == 0xFF ? 0 : *(const u32 *)(cr + oo);
    u16 seg;
    if (r->eflags & EFL_VM) {
        seg = *(const u16 *)(cr + so);
        return ((u32)seg << 4) + (off & 0xFFFF);
    }
    /* protected mode: Client_ES..GS (38h-44h) are the frame's selectors,
     * in those slots while a VxD call of the client is in progress (the
     * VxD may have put another selector there: the Yamaha DS-XG VxD maps
     * a wave header's data so) */
    switch (so) {
    case 0x28: seg = (u16)r->cs; break;
    case 0x34: seg = (u16)r->ss; break;
    case 0x38: seg = (u16)(pm_slots ? r->v86_es : r->es); break;
    case 0x3C: seg = (u16)(pm_slots ? r->v86_ds : r->ds); break;
    case 0x40: seg = (u16)(pm_slots ? r->v86_fs : r->fs); break;
    case 0x44: seg = (u16)(pm_slots ? r->v86_gs : r->gs); break;
    default:
        /* A packed 16:16 pointer in one client register (EAPCI.VXD
         * uses Client_EBP). Skip the reserved PUSHAD slot at 0Ch. */
        if (oo > 0x1C || (oo & 3) || oo == 0x0C || so != oo + 2)
            return (u32)-1;
        seg = (u16)(off >> 16);
        off &= 0xFFFF;
        break;
    }
    u32 base = dpmi_sel_base(seg);
    if (!base && seg < 4)
        return (u32)-1;
    u32 lin = base + (dpmi_ss_big(seg) ? off : off & 0xFFFF);
    static u32 logged;              /* drivers poll their VxD through it: the first few */
    if (vmm_trace && logged < 16) {
        logged++;
        kprintf("vmm: Map_Flat %x/%x: %x:%x -> %x\n", so, oo, seg, off, lin);
    }
    return lin;
}

/* a segment of V86 code or a selector, by what VM v (NULL: the running
 * one) executes now */
u32 vmm_seg_base(struct vm *v, u16 seg)
{
    return client_of(v ? v : vm_cur)->eflags & EFL_VM ? (u32)seg << 4 : dpmi_sel_base(seg);
}

static void s_map_flat(struct sregs *f) { f->eax = map_flat(client_of(vm_cur), f->eax); }

/* test mode: a selector a VxD put in Client_ES during a protected-mode
 * client's call is the one Map_Flat maps, and the client gets it back
 * in ES (the Yamaha DS-XG VxD's wave headers) */
static INIT int map_flat_selftest(void)
{
    struct regs r;
    memset(&r, 0, sizeof r);
    r.es = 0x0F;                    /* an LDT selector nobody has: base 0 */
    r.ebx = 0x10;
    struct pm_save sv = { 0 };
    pm_slots_in(&r, &sv);
    int ok = r.v86_es == 0x0F && dpmi_sel_base(SEL_HOSTCODE);
    r.v86_es = SEL_HOSTCODE;        /* the VxD's Client_ES */
    ok = ok && map_flat(&r, 0x3810) == dpmi_sel_base(SEL_HOSTCODE) + 0x10;
    /* AudioPCI passes the selector in the top half of Client_EBP.
     * Even with a 32-bit segment it must not be added to the offset. */
    r.ebp = ((u32)SEL_HOSTCODE << 16) | 0x7D16;
    ok = ok && map_flat(&r, 0x0A08) == dpmi_sel_base(SEL_HOSTCODE) + 0x7D16;
    ok = ok && map_flat(&r, 0x0A10) == (u32)-1 && map_flat(&r, 0x0E0C) == (u32)-1;
    pm_slots_out(&r, &sv);
    ok = ok && r.es == SEL_HOSTCODE && !r.v86_es && map_flat(&r, 0x3810) == dpmi_sel_base(SEL_HOSTCODE) + 0x10;
    return ok;
}


static void s_get_v86_vec(struct sregs *f)
{
    u32 v = f->eax & 0xFF;
    f->ecx = peek16(v * 4 + 2);
    f->edx = peek16(v * 4);
}

static void s_set_v86_vec(struct sregs *f)
{
    u32 v = f->eax & 0xFF;
    poke16(v * 4, (u16)f->edx);
    poke16(v * 4 + 2, (u16)f->ecx);
}

static struct regs *v86_client(const char *what)
{
    struct regs *r = client_of(vm_cur);
    if (!(r->eflags & EFL_VM)) {
        kprintf("vmm: %s for a protected-mode client is not supported\n", what);
        return NULL;
    }
    return r;
}

/* The client's stack: a V86 segment, or a protected-mode selector whose
 * descriptor says whether SP or ESP is the stack pointer. */
static uptr stk_base(const struct regs *r, int *big)
{
    *big = 0;
    if (r->eflags & EFL_VM)
        return (uptr)(r->ss & 0xFFFF) << 4;
    u64 d = 0;
    if (dpmi_vxd_desc((u16)r->ss, &d, 0))
        *big = (int)((d >> 54) & 1);
    return dpmi_sel_base((u16)r->ss);
}

static void push16(struct regs *r, u16 v)
{
    int big;
    uptr b = stk_base(r, &big);
    if (big) {
        r->esp -= 2;
        poke16(b + r->esp, v);
        return;
    }
    u16 sp = (u16)(r->esp - 2);
    poke16(b + sp, v);
    SET16(r->esp, sp);
}

static u16 pop16(struct regs *r)
{
    int big;
    uptr b = stk_base(r, &big);
    if (big) {
        u16 v = peek16(b + r->esp);
        r->esp += 2;
        return v;
    }
    u16 sp = (u16)r->esp;
    u16 v = peek16(b + sp);
    SET16(r->esp, sp + 2);
    return v;
}

/* Simulate_Far_Call/Jmp/Ret, Simulate_Push/Pop: V86 or protected mode
 * (16-bit far frames in both: the protected-mode code VxDs call this way
 * is a 16-bit driver's) */
static void s_simulate_int(struct sregs *f)
{
    struct regs *r = v86_client("Simulate_Int");
    if (r)
        v86_reflect(r, (u8)f->eax);
}

static void s_simulate_iret(struct sregs *f)
{
    (void)f;
    struct regs *r = v86_client("Simulate_Iret");
    if (r)
        v86_iret(r);
}

/* Protected-mode code segments VxDs called back nested (a 16-bit
 * driver's): when the client they belong to ends, a VxD may still call
 * one from an event it scheduled before; then the VM is in V86 and the
 * call is skipped (Resume_Exec reaches the nesting's end at once). */
#define MAX_PM_TARGETS 8
static u16 pm_targets[MAX_PM_TARGETS];
static u32 n_pm_targets;
static int pm_targets_dead;

static void s_far_call(struct sregs *f)
{
    struct regs *r = client_of(vm_cur);
    u16 seg = (u16)f->ecx;
    if (!(r->eflags & EFL_VM)) {
        u32 i = 0;
        while (i < n_pm_targets && pm_targets[i] != seg)
            i++;
        if (i == n_pm_targets && n_pm_targets < MAX_PM_TARGETS)
            pm_targets[n_pm_targets++] = seg;
    } else if (pm_targets_dead) {
        for (u32 i = 0; i < n_pm_targets; i++)
            if (pm_targets[i] == seg) {
                kprintf("vmm: a VxD called back %x:%x of a protected-mode client that ended: skipped\n",
                        seg, f->edx & 0xFFFF);
                return;
            }
    }
    push16(r, (u16)r->cs);
    push16(r, (u16)r->eip);
    r->cs = f->ecx & 0xFFFF;
    r->eip = f->edx & 0xFFFF;
}

static void s_far_jmp(struct sregs *f)
{
    struct regs *r = client_of(vm_cur);
    r->cs = f->ecx & 0xFFFF;
    r->eip = f->edx & 0xFFFF;
}

static void far_ret(u32 n)
{
    struct regs *r = client_of(vm_cur);
    r->eip = pop16(r);
    r->cs = pop16(r);
    int big;
    stk_base(r, &big);
    r->esp = big ? r->esp + n : (r->esp & 0xFFFF0000u) | (u16)(r->esp + n);
}
static void s_far_ret(struct sregs *f) { (void)f; far_ret(0); }
static void s_far_ret_nn(struct sregs *f) { far_ret(f->eax); }

static void s_push(struct sregs *f) { push16(client_of(vm_cur), (u16)f->eax); }
static void s_pop(struct sregs *f) { f->eax = pop16(client_of(vm_cur)); }

/* --------------------------------------------------------- I/O traps */

/* One slot per port a VxD installed a handler for (any port, 0-FFFFh). */
static u32 io_proc[MAX_PORT_HANDLERS];
static u16 io_ports[MAX_PORT_HANDLERS];
static u32 nio_ports;

/* Trapping state per VM and slot (Enable/Disable_Global/Local_Trapping):
 * a set bit means "not trapped", so the zeroed default is trapped, as for
 * a port that just got a handler. The calls are plain switches, not
 * counts, and a global call sets every existing VM (our choice; neither
 * is documented). The VM that runs gets its bits in the TSS I/O
 * permission map on every switch to it (vmm_io_traps). */
#define IO_BITS ((MAX_PORT_HANDLERS + 7) / 8)
#define IO_NEW MAX_VMS              /* the last row: what a new VM starts with */
static u8 io_off[MAX_VMS + 1][IO_BITS];

static u16 *slot_page[256];         /* port -> slot + 1, 256 ports a page */

static int io_slot(u32 port)        /* slot of a port with a handler, or -1 */
{
    const u16 *pg = slot_page[port >> 8 & 0xFF];
    return pg ? (int)pg[port & 0xFF] - 1 : -1;
}

static int io_is_off(const u8 *b, u32 slot) { return b[slot / 8] >> (slot % 8) & 1; }
static void io_set_off(u8 *b, u32 slot, int off)
{
    b[slot / 8] = off ? (u8)(b[slot / 8] | 1u << (slot % 8)) : (u8)(b[slot / 8] & ~(1u << (slot % 8)));
}

void vmm_io_traps(struct vm *v)
{
    for (u32 i = 0; i < nio_ports; i++)
        io_trap(io_ports[i], !io_is_off(io_off[v->id - 1], i));
}

static u32 io_call(u16 port, u32 type, u32 val)
{
    struct cregs c = { val, handle(vm_cur), type, port, 0, 0, (u32)&cur_frame->edi };
    int i = io_slot(port);
    if (i >= 0)
        call(io_proc[i], &c);
    return c.eax;
}

/* Simulate_IO / Simulate_VM_IO: one byte, word or dword access by VM v,
 * cut into byte accesses. A byte goes to the port's handler if the port
 * has one and it is trapped in v, else to the hardware. String I/O is
 * not done (no driver we know asks for it); it is logged once and reads
 * as FFh bytes (our choice). */
#define IO_OUT 4
#define IO_STRING 0x20

static u8 io_byte(struct vm *v, u16 port, int out, u8 val)
{
    int i = io_slot(port);
    if (i >= 0 && !io_is_off(io_off[v->id - 1], (u32)i)) {
        struct cregs c = { val, handle(v), out ? IO_OUT : 0, port, 0, 0, (u32)&client_of(v)->edi };
        call(io_proc[i], &c);
        return (u8)c.eax;
    }
    if (out) {
        outb(port, val);
        return val;
    }
    return inb(port);
}

static void s_sim_io_vm(struct sregs *f, struct vm *v)
{
    u32 type = f->ecx, n = type & 0x10 ? 4 : type & 8 ? 2 : 1, in = 0;
    if (!v)
        return;
    if (type & IO_STRING) {
        static int said;
        if (!said++)
            kprintf("vmm: Simulate_IO of string I/O (type %x, port %x) is not supported\n", type, f->edx);
        if (!(type & IO_OUT))
            f->eax = ~0u;
        return;
    }
    for (u32 k = 0; k < n; k++) {
        u8 b = io_byte(v, (u16)(f->edx + k), type & IO_OUT, (u8)(f->eax >> (8 * k)));
        in |= (u32)b << (8 * k);
    }
    if (!(type & IO_OUT))
        f->eax = n == 4 ? in : (f->eax & ~((1u << (8 * n)) - 1)) | in;
}
static void s_sim_io(struct sregs *f) { struct vm *v = vm_of(f->ebx); s_sim_io_vm(f, v ? v : vm_cur); }
static void s_sim_vm_io(struct sregs *f) { s_sim_io_vm(f, vm_of(f->ebx)); }

static u32 io_in(u16 port, int size)
{
    return io_call(port, size == 1 ? 0x00 : size == 2 ? 0x08 : 0x10, 0);
}

static void io_out(u16 port, u32 val, int size)
{
    io_call(port, size == 1 ? 0x04 : size == 2 ? 0x0C : 0x14, val);
}

static void s_install_io(struct sregs *f)
{
    u32 port = f->edx & 0xFFFF;
    if (v86_port_is(port, sndarb_in))
        sndarb_yield((u16)port);    /* a sound VxD arbitrates its card itself */
    if (io_slot(port) >= 0 || v86_port_hooked((u16)port)) {
        kprintf("vmm: Install_IO_Handler: port %x is taken\n", port);
        f->eflags |= EFL_CF;
        return;
    }
    if (nio_ports >= MAX_PORT_HANDLERS) {
        kprintf("vmm: Install_IO_Handler: too many ports\n");
        f->eflags |= EFL_CF;
        return;
    }
    u16 *pg = slot_page[port >> 8];
    if (!pg && !(pg = slot_page[port >> 8] = heap_alloc(512, 1))) {
        f->eflags |= EFL_CF;
        return;
    }
    u32 i = nio_ports++;
    io_proc[i] = f->esi;
    io_ports[i] = (u16)port;
    pg[port & 0xFF] = (u16)(i + 1);
    for (u32 v = 0; v <= IO_NEW; v++)
        io_set_off(io_off[v], i, 0);
    v86_port_hook((u16)port, io_in, io_out);
    f->eflags &= ~EFL_CF;
}

/* EDX = port. The last slot moves into the freed one, with its trapping
 * bits, so the slots stay packed. */
static void s_remove_io(struct sregs *f)
{
    u32 port = f->edx & 0xFFFF;
    int i = io_slot(port);
    if (i < 0) {
        f->eflags |= EFL_CF;
        return;
    }
    u32 last = --nio_ports;
    slot_page[port >> 8][port & 0xFF] = 0;
    if ((u32)i != last) {
        io_proc[i] = io_proc[last];
        io_ports[i] = io_ports[last];
        slot_page[io_ports[i] >> 8][io_ports[i] & 0xFF] = (u16)(i + 1);
        for (u32 v = 0; v <= IO_NEW; v++)
            io_set_off(io_off[v], (u32)i, io_is_off(io_off[v], last));
    }
    v86_port_unhook((u16)port);
    f->eflags &= ~EFL_CF;
}

/* Install/Remove_Mult_IO_Handlers: EDI = a table: a word with the number of
 * entries, then for each a word, the port, and a dword, the procedure. All
 * or none are installed; CF and EDX = the port that was taken. */
#pragma pack(push, 1)
struct io_table { u16 n; struct { u16 port; u32 proc; } e[]; };
#pragma pack(pop)

static u32 mult_io(const struct io_table *t, u32 n, void (*one)(struct sregs *))
{
    for (u32 i = 0; i < n; i++) {
        struct sregs s = { .edx = t->e[i].port, .esi = t->e[i].proc };
        one(&s);
        if (s.eflags & EFL_CF)
            return i;
    }
    return n;
}

static void s_install_mult_io(struct sregs *f)
{
    const struct io_table *t = (const struct io_table *)f->edi;
    u32 done = mult_io(t, t->n, s_install_io);
    SETF(f, EFL_CF, done < t->n);
    if (done < t->n) {
        mult_io(t, done, s_remove_io);
        f->edx = t->e[done].port;
    }
}

static void s_remove_mult_io(struct sregs *f)
{
    const struct io_table *t = (const struct io_table *)f->edi;
    u32 done = mult_io(t, t->n, s_remove_io);
    SETF(f, EFL_CF, done < t->n);
    if (done < t->n)
        f->edx = t->e[done].port;
}

/* EDX = port (and EBX = VM for the local ones). Only for a port with a
 * handler: anything else is ignored, so a driver cannot untrap a port the
 * kernel itself virtualises (our choice). Returns the slot. */
static int trap_port(struct sregs *f, const char *what)
{
    u32 port = f->edx & 0xFFFF;
    int i = io_slot(port);
    if (i >= 0)
        return i;
    kprintf("vmm: %s: port %x has no I/O handler, ignored\n", what, port);
    return -1;
}

static void set_trapping(struct vm *v, u32 slot, int on)
{
    io_set_off(io_off[v->id - 1], slot, !on);
    if (v == vm_cur)
        io_trap(io_ports[slot], on); /* the running VM: at once */
}

static void global_trapping(struct sregs *f, int on)
{
    int slot = trap_port(f, on ? "Enable_Global_Trapping" : "Disable_Global_Trapping");
    if (slot < 0)
        return;
    io_set_off(io_off[IO_NEW], (u32)slot, !on);
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vm_alive(&vms[i]))
            set_trapping(&vms[i], (u32)slot, on);
}

static void local_trapping(struct sregs *f, int on)
{
    int slot = trap_port(f, on ? "Enable_Local_Trapping" : "Disable_Local_Trapping");
    struct vm *v = vm_of(f->ebx);
    if (slot < 0)
        return;
    if (!v) {
        kprintf("vmm: %s_Local_Trapping: bad VM handle %p\n", on ? "Enable" : "Disable", f->ebx);
        return;
    }
    set_trapping(v, (u32)slot, on);
}

static void s_enable_global_trap(struct sregs *f) { global_trapping(f, 1); }
static void s_disable_global_trap(struct sregs *f) { global_trapping(f, 0); }
static void s_enable_local_trap(struct sregs *f) { local_trapping(f, 1); }
static void s_disable_local_trap(struct sregs *f) { local_trapping(f, 0); }

/* ------------------------------------------------- debug, errors, misc */

static void s_debug_str(struct sregs *f)
{
    const char *s = (const char *)f->esi;
    char buf[160];
    u32 n = 0;
    while (*s && n < sizeof buf - 1)
        buf[n++] = *s++;
    buf[n] = 0;
    while (n && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = 0;
    kprintf("vxd: %s\n", buf);
}

static void s_debug_chr(struct sregs *f)
{
    kprintf("%c", (int)(f->eax & 0xFF));
}

static void s_fatal(struct sregs *f)
{
    struct regs at = { .eip = f->ret };
    vmm_guard_fault(&at, f->esi ? (const char *)f->esi : "a fatal error");
    panic("VxD fatal error: %s", f->esi ? (const char *)f->esi : "(no message)");
}

static int control(struct ddb *d, u32 msg, u32 ebx, u32 edx, u32 esi, u32 edi)
{
    return vmm_control_ecx(d, msg, ebx, 0, edx, esi, edi, NULL);
}

/* System_Control: EAX message, EBX VM, ESI/EDI/EDX parameters */
static void s_system_control(struct sregs *f)
{
    int ok = 1;
    for (u32 i = 0; i < ndevs && ok; i++)
        ok = control(devs[i], f->eax, f->ebx, f->edx, f->esi, f->edi);
    SETF(f, EFL_CF, !ok);
}

/* Directed_Sys_Control: the same to one device, ECX = its DDB; EAX and CF
 * as it returns them (a VxD calls another's W32_DEVICEIOCONTROL this way,
 * with the DIOCParams in ESI), CF if it is not a loaded device */
static void s_directed_control(struct sregs *f)
{
    for (u32 i = 0; i < ndevs; i++)
        if ((u32)devs[i] == f->ecx) {
            SETF(f, EFL_CF, !vmm_control_ecx(devs[i], f->eax, f->ebx, 0, f->edx, f->esi, f->edi, &f->eax));
            return;
        }
    f->eflags |= EFL_CF;
}

/* --------------------------------------------- C-style (cdecl) services */

/* Always cleared, not only with HeapZeroInit: Windows 98's heap is fresh
 * at boot and some VxDs rely on it, ours has held the images of files by
 * then (vxd-services.md, 22.5). */
static u32 c_heap_alloc(u32 n, u32 flags) { (void)flags; return (u32)heap_alloc(n, 1); }
static u32 c_heap_free(u32 p, u32 flags) { (void)flags; return (u32)heap_free((void *)p); }
static u32 c_heap_size(u32 p, u32 flags) { (void)flags; return heap_size((void *)p); }
static u32 c_heap_realloc(u32 p, u32 n, u32 flags) { return (u32)heap_realloc((void *)p, n, flags & 1); }

static u32 c_alloc_cb_area(u32 n, u32 flags)
{
    (void)flags;
    u32 off = (cb_next + 3) & ~3u;
    if (!n || off + n > CB_ROOM)
        return 0;
    cb_next = off + n;
    return off;
}

/* Keep bookkeeping outside the caller's buffer. Some VxDs also use
 * the allocation handle as a writable pointer (see vxd-services.md). */
struct page_block {
    struct page_block *next;
    u32 lin, pages;
};
static struct page_block *page_blocks;

static struct page_block **find_page_block(u32 lin)
{
    struct page_block **p = &page_blocks;
    while (*p && (*p)->lin != lin)
        p = &(*p)->next;
    return p;
}

u32 vmm_page_count(u32 h)
{
    struct page_block *b = *find_page_block(h);
    return b ? b->pages : vmmpage_alloc_count(h);
}

#define PG_VM 0
#define PG_SYS 1
#define PAGEUSEALIGN 2
#define PAGECONTIG 4

/* _PageAllocate(nPages, pType, VM, AlignMask, minPhys, maxPhys, PhysAddr,
 * flags): EAX = handle, EDX = linear address. All pages are locked and in
 * the shared arena; handle and address are the same. */
static u64 c_page_alloc1(u32 n, u32 type, u32 vm, u32 align, u32 minp, u32 maxp, u32 *phys_out, u32 flags);
static u64 c_page_alloc(u32 n, u32 type, u32 vm, u32 align, u32 minp, u32 maxp, u32 *phys_out, u32 flags)
{
    u64 r = c_page_alloc1(n, type, vm, align, minp, maxp, phys_out, flags);
    if (vmm_trace && (type != PG_VM || (flags & (PAGEUSEALIGN | PAGECONTIG))))
        kprintf("vmm: _PageAllocate(%u, %u, align %x, phys %x-%x, flags %x) -> %x phys %x\n", n, type, align, minp, maxp,
                flags, (u32)r, r && phys_out && (flags & PAGEUSEALIGN) ? *phys_out : 0);
    return r;
}

/* Once an installed display driver is up, a VxD has given ring 3 a flat
 * DPL 3 selector, or a Win16 driver has taken the LDT to make one
 * (dpmi/faults.inc), the memory VxDs own is user accessible, as Windows 98's system arena is: their objects
 * (le.c) and what _PageAllocate gives them. ATI's Radeon mini-VDD hands
 * such selectors to its ATI2CQAG.DLL, which reads the VxD's data and
 * writes pages the VxD allocated. Our own kernel memory stays closed. */
static int sys_open;

void vmm_open_to_ring3(void)
{
    if (sys_open)
        return;
    sys_open = 1;
    kprintf("vmm: VxD memory is user accessible\n");
    le_open_to_ring3();
    for (struct page_block *b = page_blocks; b; b = b->next)
        mm_user_range(b->lin, b->pages * 4096);
    vmmpage_open_to_ring3();
    vmm_view_replay();
}

/* A display driver may write to such a block and give its physical
 * address to the card: BASE for the Rage Pro builds its bus master's
 * descriptors in one (dpmivideo.c). */
void vmm_view_replay(void)
{
    for (struct page_block *b = page_blocks; sys_open && b; b = b->next)
        dpmi_video_publish(b->lin, b->pages, V2P(b->lin));
}

static u64 c_page_alloc1(u32 n, u32 type, u32 vm, u32 align, u32 minp, u32 maxp, u32 *phys_out, u32 flags)
{
    (void)vm;
    u32 phys;
    if (!n)
        return 0;
    /* A mini-VDD may replace individual PG_VM pages with device pages
     * using _PageCommitPhys. Never change the kernel's direct RAM map. */
    if (type == PG_VM && !(flags & (PAGEUSEALIGN | PAGECONTIG))) {
        u32 lin = vmmpage_alloc(n);
        if (lin && sys_open)
            mm_user_range(lin, n * 4096);
        return (u64)lin << 32 | lin;
    }
    if (flags & (PAGEUSEALIGN | PAGECONTIG)) {
        u32 a = (flags & PAGEUSEALIGN) ? align + 1 : 1;
        u32 lim = (flags & PAGEUSEALIGN) && maxp && maxp < 0xFFFFFu ? (maxp + 1) * 4096 : 0xFFFFFFFFu;
        /* The memory below 1 MB is DOS's: a VxD that wants its DMA buffer
         * there (VIWD.VXD) gets one that the ISA DMA controller reaches. */
        if (lim <= 0x100000)
            lim = 0x1000000;
        phys = frame_alloc_aligned(n, a ? a : 1, 0, lim);
        if (phys && phys / 4096 < minp) {
            frame_free_contig(phys, n);
            phys = 0;
        }
    } else {
        phys = frame_alloc_contig(n);
    }
    if (!phys)
        return 0;
    if (flags & 1)
        memset(P2V(phys), 0, n * 4096);
    struct page_block *b = heap_alloc(sizeof *b, 0);
    if (!b) {
        frame_free_contig(phys, n);
        return 0;
    }
    if (phys_out && (flags & PAGEUSEALIGN))
        *phys_out = phys;
    b->lin = (u32)P2V(phys);
    b->pages = n;
    b->next = page_blocks;
    page_blocks = b;
    if (sys_open) {
        mm_user_range(b->lin, n * 4096);
        dpmi_video_publish(b->lin, n, phys);
    }
    return (u64)b->lin << 32 | b->lin;
}

static u32 c_page_free(u32 hmem, u32 flags)
{
    (void)flags;
    if (vmmpage_free(hmem))         /* a _PageReserve region */
        return 1;
    struct page_block **p = find_page_block(hmem);
    struct page_block *b = *p;
    if (!b)
        return 0;
    *p = b->next;
    mm_kernel_range(b->lin, b->pages * 4096);
    dpmi_video_publish(b->lin, b->pages, 0);
    frame_free_contig(V2P(b->lin), b->pages);
    heap_free(b);
    return 1;
}

/* _PageReAllocate(hMem, nPages, flags): EDX:EAX = new address and
 * handle (a new block, contents copied, the old one freed; PAGEZEROINIT
 * zeroes what was added); hMem 0 allocates. 0 on failure. */
static u64 c_page_realloc(u32 hmem, u32 n, u32 flags)
{
    u32 old = vmm_page_count(hmem);
    if (hmem && !old)
        return 0;
    if (!n) {
        if (hmem)
            c_page_free(hmem, 0);
        return 0;
    }
    u32 type = vmmpage_alloc_count(hmem) ? PG_VM : PG_SYS;
    u32 keep = old < n ? old : n;
    /* Don't read device registers or decommitted holes as ordinary RAM. */
    if (type == PG_VM)
        for (u32 i = 0; i < keep; i++)
            if (!vmmpage_owned(hmem + i * 4096))
                return 0;
    u64 r = c_page_alloc(n, type, 0, 0, 0, 0, 0, flags & 1);
    if (!r || !hmem)
        return r;
    u32 lin = (u32)(r >> 32);
    memcpy((void *)lin, (void *)hmem, keep * 4096);
    c_page_free(hmem, 0);
    return r;
}

/* _PageGetSizeAddr(hMem, flags): EAX = pages, EDX = linear address */
static u64 c_page_size_addr(u32 hmem, u32 flags)
{
    (void)flags;
    u32 n = vmm_page_count(hmem);
    return n ? (u64)hmem << 32 | n : 0;
}

/* _PageGetAllocInfo(flags): EAX = pages that can be allocated, EDX = the
 * largest physically contiguous run */
static u64 c_page_alloc_info(u32 flags)
{
    (void)flags;
    return (u64)mm_largest_free_run() << 32 | mm_free_frames();
}

/* _GetVMPgCount(hVM, flags). Conventional memory is resident. */
static u64 c_vm_pg_count(u32 h, u32 flags)
{
    (void)flags;
    struct vm *v = vm_of(h);
    if (!v)
        return 0;
    return dpmi_vm_pages(v) + (v->id == 1 ? (boot.conv_kb + 3u) / 4 : v->priv_pages);
}

static u32 c_dealloc_cb_area(u32 off, u32 flags) { (void)off; (void)flags; return 1; }

/* _MapPhysToLinear mappings live for the lifetime of the VMM. Keep
 * these separate from private kernel windows that can be retargeted.
 * Search in creation order so a later overlap does not move a selector
 * that already has a mapping for its entire range. */
struct device_mapping {
    u32 first, last, lin;
    struct device_mapping *next;
};

static struct device_mapping *mappings;

static u32 c_map_phys(u32 phys, u32 n, u32 flags)
{
    (void)flags;
    if (vmm_trace)
        kprintf("vmm: _MapPhysToLinear(%x, %x)\n", phys, n);
    if (!n)                         /* Windows 98 SE maps no bytes as one */
        n = 1;
    if (n - 1 > ~phys)
        return 0;
    u32 end = phys + (n - 1);
    /* ring 3 may use them, as on Windows 98 SE (SVCTEST): a mini-VDD hands
     * the addresses of the chip's registers to its 16-bit display driver,
     * those of a Matrox Impression at AC000h too */
    if (end < mm_top_frame() * 4096u) {
        mm_user_range((uptr)P2V(phys), n);
        return (u32)P2V(phys);
    }

    struct device_mapping **p = &mappings;
    for (; *p; p = &(*p)->next) {
        struct device_mapping *m = *p;
        if (phys >= m->first && end <= m->last)
            return m->lin + (phys - m->first);
    }
    struct device_mapping *m = heap_alloc(sizeof *m, 0);
    if (!m)
        return 0;
    u32 lin = mm_map_device(phys, n);
    if (!lin) {
        heap_free(m);
        return 0;
    }
    m->first = phys & ~0xFFFu;
    m->last = end | 0xFFFu;
    m->lin = lin & ~0xFFFu;
    m->next = NULL;
    *p = m;
    mm_user_range(m->lin, m->last - m->first + 1);
    return lin;
}

/* the same mapping for ring 3 (INT 31h 0800h of the system client); 0: none */
u32 vmm_map_phys_user(u32 phys, u32 n)
{
    if (!n || phys + (n - 1) < phys || phys < mm_top_frame() * 4096u)
        return 0;
    return c_map_phys(phys, n, 0);
}

/* the last byte of the VxDs' mapping that holds phys..last, or last itself */
u32 vmm_mapped_to(u32 phys, u32 last)
{
    for (struct device_mapping *m = mappings; m; m = m->next)
        if (phys >= m->first && last <= m->last)
            return m->last;
    return last;
}

/* _GetFreePageCount(flags): EAX = free pages, EDX = those that can be
 * locked (all: a locked page only takes a frame) */
static u64 c_get_free_pages(u32 flags)
{
    (void)flags;
    u32 n = mm_free_frames();
    return (u64)n << 32 | n;
}

/* ------------------------------------------------------------- setup */

static void reg(u32 n, void (*h)(struct sregs *)) { svc_tab[n] = thunk(0x10000 | n, h); }
static void creg(u32 n, const void *fn) { svc_tab[n] = (u32)fn; }

static INIT void build_services(void)
{
    for (u32 n = 0; n < NSVC; n++)
        svc_tab[n] = thunk(0x10000 | n, svc_unimpl);
    reg(0x00, s_version);
    reg(0x01, s_cur_vm);
    reg(0x02, s_test_cur);
    reg(0x03, s_sys_vm);
    reg(0x04, s_test_sys);
    reg(0x05, s_validate);
    reg(0x06, s_reenter);
    reg(0x1F, svc_ok);               /* Begin_Critical_Section: one CPU, ring 0 runs with IF=0 */
    reg(0x20, svc_ok);               /* End_Critical_Section */
    reg(0x29, s_crit_status);
    reg(0x30, s_focus);
    reg(0x3B, s_next_vm);
    reg(0x41, s_hook_v86_int);
    reg(0x42, s_get_v86_vec);
    reg(0x1C, s_map_flat);
    reg(0x43, s_set_v86_vec);
    reg(0x46, s_simulate_int);
    reg(0x47, s_simulate_iret);
    reg(0x48, s_far_call);
    reg(0x49, s_far_jmp);
    reg(0x4A, s_far_ret);
    reg(0x4B, s_far_ret_nn);
    reg(0x4D, s_push);
    reg(0x4E, s_pop);
    creg(0x4F, c_heap_alloc);
    creg(0x50, c_heap_realloc);
    creg(0x51, c_heap_free);
    creg(0x52, c_heap_size);
    creg(0x53, c_page_alloc);
    creg(0x55, c_page_free);
    creg(0x5A, c_get_free_pages);
    creg(0x5C, c_vm_pg_count);
    creg(0x6C, c_map_phys);
    creg(0x54, c_page_realloc);
    creg(0x58, c_page_size_addr);
    creg(0x59, c_page_alloc_info);
    creg(0xA7, c_alloc_cb_area);
    creg(0x115, c_dealloc_cb_area);     /* the area stays, unused (our choice) */
    reg(0x147, s_directed_control);
    reg(0xF1, s_crit_status);           /* Get_Crit_Status_No_Block */
    reg(0x93, s_system_control);
    reg(0x96, s_install_io);
    reg(0x116, s_remove_io);        /* Remove_IO_Handler */
    reg(0x97, s_enable_global_trap);
    reg(0x98, s_enable_local_trap);
    reg(0x99, s_disable_global_trap);
    reg(0x9A, s_disable_local_trap);
    reg(0xBE, s_fatal);
    reg(0xC2, s_debug_str);
    reg(0xC3, s_debug_chr);
}

/* ------------------------------------------------------ dynamic links */

struct slot { u32 id, addr; struct slot *next; };
static struct slot *slots;

/* The VMM's own DDB, for Get_DDB with device 1 or the name VMM. On
 * Windows 98 SE it covers all 1BEh services; a mini-VDD checks
 * Service_Size before it uses a newer one (vxd-services.md, "Get_DDB"). */
static struct ddb vmm_ddb = {
    .sdk_version = 0x040A, .req_device = 1, .major = 4, .minor = 0x0A, .name = "VMM     ",
    .svc_table = (u32)svc_tab, .svc_size = NSVC,
};

/* VFAT queries the version of both devices. Paging itself
 * belongs to swap.c. */
static struct ddb pageswap_ddb = { .req_device = 7, .name = "PAGESWAP" };

static struct ddb *const builtins[] = {
    &pageswap_ddb, &perf_ddb, &vmcpd_ddb, &vpowerd_ddb,
    &vmm_ddb, &vpicd_ddb, &vdmad_ddb, &configmg_ddb, &mmdevldr_ddb, &v86mmgr_ddb, &vxdldr_ddb, &vdd_ddb,
    &ios_ddb, &ifs_ddb, &vcache_ddb, &vcdfsd_ddb, &shell_ddb, &vwin32_ddb, &vtd_ddb, &vkd_ddb, &vmd_ddb, &ddraw_ddb, &dsound_ddb,
    &pci_ddb,
};

int vmm_is_builtin(const struct ddb *d)
{
    for (u32 i = 0; i < NELEM(builtins); i++)
        if (builtins[i] == d)
            return 1;
    return 0;
}

static int builtin_id(u32 id)
{
    for (u32 i = 0; i < NELEM(builtins); i++)
        if (builtins[i]->req_device == id)
            return 1;
    return 0;
}

void svc_version_4(struct sregs *f)
{
    f->eax = 0x0400;
    f->eflags &= ~EFL_CF;
}

INIT void vmm_builtin(struct ddb *d, u32 *tab, u32 n, const struct builtin_svc *s, u32 ns)
{
    for (u32 i = 0; i < n; i++)
        tab[i] = thunk(((u32)d->req_device << 16) | i, svc_unimpl);
    for (u32 i = 0; i < ns; i++)
        tab[s[i].n] = thunk(((u32)d->req_device << 16) | s[i].n, s[i].h);
    d->svc_table = (u32)tab;
    d->svc_size = n;
    d->sdk_version = 0x400;
    d->major = 4;
    d->minor = 0;
    d->init_order = 0;
}

static struct ddb *dev_by_id(u32 id)
{
    for (u32 i = 0; i < ndevs; i++)
        if (devs[i]->req_device == id)
            return devs[i];
    for (u32 i = 0; i < NELEM(builtins); i++)
        if (builtins[i]->req_device == id && builtins[i]->svc_table)
            return builtins[i];
    return NULL;
}

struct ddb *vmm_dev_by_id(u32 id) { return dev_by_id(id); }

/* By the DDB's name (blank-padded to 8, compared without case): a device
 * that was loaded, else a built-in one. */
static char upper(char c) { return c >= 'a' && c <= 'z' ? (char)(c - 32) : c; }

static struct ddb *find_named(struct ddb *const *list, u32 cnt, const char *n)
{
    for (u32 i = 0; i < cnt; i++) {
        u32 k = 0;
        while (k < 8 && upper(list[i]->name[k]) == n[k])
            k++;
        if (k == 8)
            return list[i];
    }
    return NULL;
}

struct ddb *vmm_dev_by_name(const char *name)
{
    char n[8];
    u32 k = 0;
    for (; k < 8 && name[k]; k++)
        n[k] = upper(name[k]);
    if (name[k])
        return NULL;
    for (; k < 8; k++)
        n[k] = ' ';
    struct ddb *d = find_named(devs, ndevs, n);
    return d ? d : find_named(builtins, NELEM(builtins), n);
}

static u32 *slot_of(u32 id)
{
    u32 dev = id >> 16, n = id & 0x7FFF;
    if (dev == 1 && n < NSVC)
        return &svc_tab[n];
    struct ddb *d = dev_by_id(dev);
    if (d && d->svc_table && n < d->svc_size)
        return (u32 *)d->svc_table + n;
    for (struct slot *s = slots; s; s = s->next)
        if (s->id == (id & 0xFFFF7FFFu))
            return &s->addr;
    struct slot *s = heap_alloc(sizeof *s, 0);
    if (!s)
        panic("vmm: out of memory");
    s->id = id & 0xFFFF7FFFu;
    s->addr = thunk(s->id, svc_unimpl);
    s->next = slots;
    slots = s;
    return &s->addr;
}

/* Address of the dword holding device service `id`'s entry point, for a
 * VxD: a C function of the kernel's there gets its thunk now. The one
 * that leaves its text on the caller's stack stays as it is. */
static u32 *service_slot(u32 id)
{
    u32 *slot = slot_of(id);
    if (in_kernel_text(*slot) && *slot != (u32)k_localize_stack)
        *slot = vmm_centry(*slot);
    return slot;
}

/* INT 20h from ring 0: patch it into CALL/JMP [slot] and run that. */
void vmm_int20(struct regs *r)
{
    uptr at = r->eip - 2;
    u32 id = peek32(r->eip);
    if (at < KBASE || peek8(at) != 0xCD || peek8(at + 1) != 0x20) {
        vmm_guard_fault(r, "INT 20h that is no dynalink");
        panic("vmm: INT 20h at %p is not a dynalink", at);
    }
    u32 *slot = service_slot(id);
    static int links = -1;
    if (links < 0)
        links = vmm_flag("W98RW_LINKS");
    if (links) {                    /* which services a VxD asks for, in order */
        u32 dev = id >> 16, n = id & 0x7FFF;
        if (dev == 1 && n < NSVC)
            kprintf("vmm: link %s from %p\n", vmm_svc_name[n], at);
        else
            kprintf("vmm: link %x:%x from %p\n", dev, n, at);
    }
    poke8(at, 0xFF);
    poke8(at + 1, (id & 0x8000) ? 0x25 : 0x15);
    poke32(at + 2, (u32)slot);
    r->eip = at;
}

/* INT 2Eh from ring 0: a VxD calls a Windows NT kernel function by
 * number (docs/cleanroom/vxd-services.md, "Kernel functions by number").
 * EAX = the number; bit 31 may be set. The caller came through a stub, so
 * the stub's return address is on the stack right after the interrupt
 * frame and the function's arguments follow it. The function runs here
 * and the interrupt returns through nt_ret_tab, which returns to the
 * stub's caller and removes the arguments, as a direct stdcall would. */
extern char nt_ret_tab[];

static u64 nt_query_performance_counter(const u32 *a)
{
    if (a[0]) {                     /* LARGE_INTEGER *Frequency, may be NULL */
        poke32(a[0], 1193182);
        poke32(a[0] + 4, 0);
    }
    return vtd_counts();
}

static const struct nt_fn {
    u32 n;
    u8 nargs;
    const char *name;
    u64 (*fn)(const u32 *args);
} nt_fns[] = {
    { 0xEC, 1, "KeQueryPerformanceCounter", nt_query_performance_counter },
};

void vmm_int2e(struct regs *r)
{
    u32 n = r->eax & 0x7FFFFFFFu;
    const u32 *sp = &r->esp;        /* ring 0: the stack goes on where the frame ends */
    const struct nt_fn *f = NULL;
    for (u32 i = 0; i < NELEM(nt_fns) && !f; i++)
        if (nt_fns[i].n == n)
            f = &nt_fns[i];
    if (!f) {
        dump_regs(r);
        panic("vmm: kernel function %x by INT 2Eh at %p (from %p) is not implemented", r->eax, r->eip - 2,
              sp[0]);
    }
    static u32 logged;
    if (vmm_trace && logged < 16) {
        logged++;
        kprintf("vmm: INT 2Eh %x %s from %p\n", r->eax, f->name, sp[0]);
    }
    u64 v = f->fn(sp + 1);
    r->eax = (u32)v;
    r->edx = (u32)(v >> 32);
    r->ecx = r->eax;                /* not preserved: Windows 98 SE leaves the low half there */
    r->eip = (u32)nt_ret_tab + 4u * f->nargs;
}

/* ------------------------------------------------- control, V86 API */

int vmm_control_ecx(struct ddb *d, u32 msg, u32 ebx, u32 ecx, u32 edx, u32 esi, u32 edi, u32 *eax)
{
    if (!d->control)
        return 1;
    struct cregs c = { msg, ebx, ecx, edx, esi, edi, (u32)&client_of(vm_of(ebx) ? vm_of(ebx) : vm_cur)->edi };
    int ok = !(call(d->control, &c) & EFL_CF);
    if (eax)
        *eax = c.eax;
    return ok;
}

int vmm_control(struct ddb *d, u32 msg, u32 ebx, u32 edx, u32 esi, u32 edi, u32 *eax)
{
    return vmm_control_ecx(d, msg, ebx, 0, edx, esi, edi, eax);
}

u32 vmm_ccall6(u32 proc, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f)
{
    const volatile int mini = in_mini(proc);    /* kept across the longjmp */
    struct guard g;
    sync_cbs();
    if (mini) {
        if (mini_dead)
            return CR_FAILURE;
        guard_enter(&g);
        if (k_setjmp(&g.jb)) {
            guard_failed();
            return CR_FAILURE;
        }
    }
    u32 r = ((u32 (*)(u32, u32, u32, u32, u32, u32))proc)(a, b, c, d, e, f);
    __asm__ volatile("cli; cld" ::: "memory");
    if (mini)
        guard = g.outer;
    return r;
}

/* cdecl: one argument more does no harm */
u32 vmm_ccall5(u32 proc, u32 a, u32 b, u32 c, u32 d, u32 e)
{
    return vmm_ccall6(proc, a, b, c, d, e, 0);
}

static void broadcast(u32 msg, struct vm *v)
{
    static const char *const names[] = {
        "Sys_Critical_Init", "Device_Init", "Init_Complete", "Sys_VM_Init",
        "Sys_VM_Terminate", "System_Exit", "Sys_Critical_Exit", "Create_VM",
        "VM_Critical_Init", "VM_Init", "VM_Terminate", "VM_Not_Executeable",
        "Destroy_VM",
    };
    for (u32 i = 0; i < ndevs; i++) {
        if (!control(devs[i], msg, handle(v), 0, (u32)"", 0))
            kprintf("vmm: %.8s failed %s\n", devs[i]->name, msg < 13 ? names[msg] : "a message");
    }
}

/* Begin_PM_App (15h, EDX = BPA_32_BIT for a 32-bit client, EDI = the
 * application's control block) when a DPMI client enters protected mode
 * in the current VM, End_PM_App (16h) when it ends */
void vmm_pm_app(int begin, int bits32)
{
    static u32 acb[16];             /* the PM application control block: ours, empty */
    if (begin)
        n_pm_targets = 0;
    pm_targets_dead = !begin;
    if (!vmm_active)
        return;
    for (u32 i = 0; i < ndevs; i++)
        control(devs[i], begin ? 0x15 : 0x16, handle(vm_cur), begin && bits32 ? 1 : 0, 0, (u32)acb);
}

#define MAX_API 8
static struct { struct ddb *d; uptr lin; u16 seg, off; } api[MAX_API];
static u32 napi;

static void v86_api_entry(struct regs *r)
{
    uptr ip = (r->cs << 4) + (r->eip & 0xFFFF);
    for (u32 i = 0; i < napi; i++) {
        if (api[i].lin != ip)
            continue;
        struct cregs c = { r->eax, handle(vm_cur), r->ecx, r->edx, r->esi, r->edi, (u32)&r->edi };
        if (api[i].d)               /* NULL: its device was unloaded */
            call(api[i].d->v86_api, &c);
        break;
    }
    v86_retf(r);
}

/* The V86 API entry point of a device (a V86 stub), 0:0 if it has none. */
void vmm_v86_api_addr(struct ddb *d, u16 *seg_out, u16 *off_out)
{
    u16 seg = 0, off = 0;
    if (d && d->v86_api) {
        u32 i = 0;
        while (i < napi && api[i].d != d)
            i++;
        if (i == napi) {            /* the stub of an unloaded device is free again */
            for (i = 0; i < napi && api[i].d; i++)
                ;
            if (i < napi)
                api[i].d = d;
        }
        if (i == napi && napi < MAX_API && v86_callback_try(v86_api_entry, &api[i].seg, &api[i].off)) {
            api[i].d = d;
            api[i].lin = ((uptr)api[i].seg << 4) + api[i].off;
            napi++;
        }
        if (i < napi) {
            seg = api[i].seg;
            off = api[i].off;
        }
    }
    *seg_out = seg;
    *off_out = off;
}

/* Protected mode API entries (INT 2Fh AX=1684h from a DPMI client): stub
 * i of the DPMI host's 16-bit stubs belongs to pmapi[i]. */
#define MAX_PMAPI 8
static struct ddb *pmapi[MAX_PMAPI];
static int pmapi_log = -1;          /* W98RW_PMAPILOG: entries asked for and calls of loaded VxDs */

static int pmapi_logging(void)
{
    if (pmapi_log < 0)
        pmapi_log = vmm_flag("W98RW_PMAPILOG");
    return pmapi_log;
}
static struct ddb vflat_ddb = { .req_device = 0x11f, .name = "VFLATD  ", .pm_api = 1 };

/* VTDAPI, device 0442h: Windows 98's multimedia timer. AX = 0: version 1,
 * 4: milliseconds in DX:AX. An ATI Rage 128 driver waits with it. The other
 * functions answer AX = 0 (docs/cleanroom/vxd-services.md 24.9). */
static struct ddb vtdapi_ddb = { .req_device = 0x442, .name = "VTDAPI  ", .pm_api = 1 };

static void vtdapi_api(struct regs *r)
{
    u32 fn = (u16)r->eax, ms = vtd_ms();
    SET16(r->eax, fn == 4 ? (u16)ms : fn == 0 ? 1 : 0);
    if (fn == 4)
        SET16(r->edx, ms >> 16);
}

/* A device without an id is asked for by its name: BX = 0, ES:DI = the
 * eight characters of its DDB (AU30WAVE.DRV for AU30WAVE.VXD). */
static struct ddb *dev_named(const char *name)
{
    char n[9] = { 0 };
    if (!name)
        return NULL;
    memcpy(n, name, 8);
    for (u32 i = 8; i-- > 0 && (n[i] == ' ' || !n[i]);)
        n[i] = 0;
    return n[0] ? vmm_dev_by_name(n) : NULL;
}

int vmm_pm_api_slot(u32 id, const char *name)
{
    struct ddb *d = id ? dev_by_id(id) : dev_named(name);
    if (!d && id == vflat_ddb.req_device && vflat_available())
        d = &vflat_ddb;
    if (!d && id == vtdapi_ddb.req_device)
        d = &vtdapi_ddb;
    if (pmapi_logging())
        kprintf("vmm: PM API entry of device %x asked for: %s\n", id,
                !d ? "no such device" : d->pm_api ? "given" : "the device has none");
    if (!d || !d->pm_api)
        return -1;
    for (u32 i = 0; i < MAX_PMAPI; i++)
        if (pmapi[i] == d)
            return (int)i;
    for (u32 i = 0; i < MAX_PMAPI; i++)
        if (!pmapi[i]) {
            pmapi[i] = d;
            return (int)i;
        }
    return -1;
}

int vmm_pm_api(struct regs *r, u32 i)
{
    if (i >= MAX_PMAPI || !pmapi[i])
        return 0;
    static const struct { struct ddb *d; void (*api)(struct regs *); } own[] = {
        { &vflat_ddb, vflat_api }, { &vtdapi_ddb, vtdapi_api },
        { &vdd_ddb, vdd_pm_api }, { &configmg_ddb, configmg_pm_api },
    };
    for (u32 k = 0; k < NELEM(own); k++)
        if (pmapi[i] == own[k].d) {
            own[k].api(r);
            return 1;
        }
    struct cregs c = { r->eax, handle(vm_cur), r->ecx, r->edx, r->esi, r->edi, (u32)&r->edi };
    /* a protected-mode caller's selectors are its Client_ES..GS, as for
     * a V86 caller its segments: the VxD may read and change them there */
    struct pm_save sv;
    pm_slots_in(r, &sv);
    u32 ax_in = r->eax, bx_in = r->ebx, cx_in = r->ecx, dx_in = r->edx, si_in = r->esi, di_in = r->edi;
    u32 v86_in[2] = { r->v86_es, r->v86_ds };
    /* the 16 bytes at ES:BX, before and after (a caller's structure) */
    const u8 *esbx = pmapi_logging() && !(r->eflags & EFL_VM) && (r->es & 0xFFFC) ?
                     (const u8 *)(dpmi_sel_base((u16)r->es) + (r->ebx & 0xFFFF)) : NULL;
    u8 before[32];
    if (esbx)
        memcpy(before, esbx, 32);
    call(pmapi[i]->pm_api, &c);
    if (pmapi_logging()) {
        kprintf("vmm: PM API of %.8s: EAX %x EBX %x ECX %x EDX %x ESI %x EDI %x DS %x ES %x -> EAX %x EBX %x ECX %x EDX %x ESI %x EDI %x DS %x ES %x CF %u\n", pmapi[i]->name,
                ax_in, bx_in, cx_in, dx_in, si_in, di_in, v86_in[1] & 0xFFFF, v86_in[0] & 0xFFFF, r->eax, r->ebx, r->ecx, r->edx,
                r->esi, r->edi, r->v86_ds & 0xFFFF, r->v86_es & 0xFFFF, r->eflags & EFL_CF ? 1 : 0);
        if (esbx) {
            const u32 *b = (const u32 *)before, *a = (const u32 *)esbx;
            kprintf("vmm:   ES:BX %x %x %x %x %x %x %x %x\n", b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
            kprintf("vmm:      -> %x %x %x %x %x %x %x %x\n", a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7]);
        }
    }
    pm_slots_out(r, &sv);
    return 1;
}

/* INT 2Fh AX=1684h, BX = device id: ES:DI = the device's V86 API entry
 * point, or 0:0. */
int vmm_int2f(struct regs *r)
{
    if ((u16)r->eax != 0x1684 || !vmm_active)
        return 0;
    u16 seg, off;
    vmm_v86_api_addr(dev_by_id(r->ebx & 0xFFFF), &seg, &off);
    r->v86_es = seg;
    SET16(r->edi, off);
    v86_iret(r);
    return 1;
}

/* -------------------------------------------------------------- VMs */

/* the page for a new VM's control block; 0: no memory for one */
int vmm_vm_room(struct vm *v)
{
    u32 *at = &cb_page[v->id - 1];
    if (!*at) {
        u32 f = frame_alloc();
        if (!f)
            return 0;
        *at = (u32)P2V(f);
    }
    return 1;
}

static void vm_cb_init(struct vm *v)
{
    struct vmcb *c = cb(v);
    memset(c, 0, CB_ROOM);
    c->high_linear = HIGH_LIN_BASE + (v->id - 1) * 0x400000u;
    c->vmid = v->id;
    c->signature = VMCB_ID;
    c->status = v->id == 1 ? 0 : 2;     /* VMSTAT_BACKGROUND until focused */
    mm_map_pt(c->high_linear, v->pt);
}

void vmm_vm_created(struct vm *v)
{
    if (!vmm_active)
        return;
    vm_cb_init(v);
    memcpy(io_off[v->id - 1], io_off[IO_NEW], IO_BITS);
    broadcast(7, v);                /* Create_VM */
    broadcast(8, v);                /* VM_Critical_Init */
    broadcast(9, v);                /* VM_Init */
}

static void rets_gone(struct vm *v);

void vmm_vm_destroyed(struct vm *v)
{
    if (!vmm_active)
        return;
    rets_gone(v);                   /* Call_When_VM_Returns waits */
    broadcast(11, v);               /* VM_Not_Executeable */
    broadcast(12, v);               /* Destroy_VM */
    mm_map_pt(cb(v)->high_linear, 0);
}

/* ------------------------------------------ nested V86 execution
 * Exec_Int and Resume_Exec run the VM's V86 code from inside a VxD call:
 * the kernel stack below the VxD's frames becomes the stack for traps from
 * that code (TSS esp0 moves down), and a return stub (an ARPL callback)
 * jumps back to the VxD. VMs are not switched meanwhile. */
NORETURN void isr_resume(struct regs *r);

#define MAX_NEST 8
static struct { struct jbuf jb; struct regs *client; } nest[MAX_NEST];
static u16 nest_seg, nest_off;
static struct regs begun[MAX_NEST];  /* the client at each Begin_Nest_Exec */

/* Begin_Nest_*: End_Nest_Exec brings mode and stack back */
static struct regs *begin(void)
{
    struct regs *r = client_of(vm_cur);
    if (begin_depth < MAX_NEST)
        begun[begin_depth] = *r;
    begin_depth++;
    return r;
}

static void copy_client(struct regs *to, const struct regs *from)
{
    memcpy(&to->edi, &from->edi, sizeof *to - offsetof(struct regs, edi));
}

static void guard_enter(struct guard *g)
{
    g->outer = guard;
    g->vm = vm_cur;
    g->cur = cur_frame;
    g->frame = vm_frame;
    g->client = *client_of(vm_cur);
    g->nest = nest_depth;
    g->begin = begin_depth;
    g->esp0 = tss_get_esp0();
    guard = g;
}

/* the call is given up: its nested executions with it */
static void guard_failed(void)
{
    struct guard *g = guard;
    __asm__ volatile("cld");
    guard = g->outer;
    nest_depth = g->nest;
    begin_depth = g->begin;
    cur_frame = g->cur;
    vm_frame = g->frame;
    tss_set_esp0(g->esp0);
    copy_client(client_of(vm_cur), &g->client);
    sync_cbs();
}

int vmm_nesting(void) { return nest_depth != 0; }

static void nest_return(struct regs *r)
{
    struct regs *c = nest[nest_depth - 1].client;
    copy_client(c, r);
    k_longjmp(&nest[nest_depth - 1].jb, 1);
}

static void resume_exec_on(struct regs *c)
{
    if (nest_depth >= MAX_NEST)
        panic("vmm: nested execution too deep");
    struct regs *save_cur = cur_frame, *save_vmf = vm_frame;
    u32 esp0 = tss_get_esp0();
    nest[nest_depth].client = c;
    if (!k_setjmp(&nest[nest_depth].jb)) {
        u32 sp;
        __asm__ volatile("mov %%esp, %0" : "=r"(sp));
        u32 top = ((sp - 512) & ~15u) - 16;     /* 16 spare bytes, as v86.c */
        struct regs *f = (struct regs *)(top - sizeof(struct regs));
        *f = *c;
        if (c->eflags & EFL_VM)     /* V86 segments are the v86_* fields */
            f->gs = f->fs = f->es = f->ds = 0;
        nest_depth++;
        tss_set_esp0(top);
        cur_frame = vm_frame = f;
        isr_resume(f);
    }
    nest_depth--;
    tss_set_esp0(esp0);
    cur_frame = save_cur;
    vm_frame = save_vmf;
    sync_cbs();                     /* a VxD called meanwhile (an event, a callback) left the inner frame there */
}

static void resume_exec(void) { resume_exec_on(client_of(vm_cur)); }

/* For rminit.c: V86 code of the current VM runs from r, on its own stack,
 * until it reaches the stub that ends nested execution; r is then what it
 * left in the registers. */
INIT void vmm_run_v86(struct regs *r) { resume_exec_on(r); }
INIT void vmm_nest_stub(u16 *seg, u16 *off) { *seg = nest_seg; *off = nest_off; }

/* The V86 frame Exec_Int runs for a protected-mode client (pm_v86_frame),
 * while it runs: what Call_When_VM_Returns changes then. */
static struct regs *pm_v86_now;

/* A protected-mode client (the system VM's: a 16-bit driver a VxD calls
 * back) runs nested on a 16-bit stack of the DPMI host's, below the
 * frames of an outer nesting on it; its far return reaches a host stub
 * that ends the nesting (vmm_nest_pm_return). */
static void begin_nest(void)
{
    struct regs *r = begin();
    /* a VM with a protected-mode application runs the nesting in
     * protected mode, even while the application is down in V86 */
    int pm_app = dpmi_vm_client(vm_cur);
    if (!(r->eflags & EFL_VM) || pm_app) {
        u32 top, off;
        u16 ss = dpmi_nest_stack(&top), cs = dpmi_nest_ret(&off);
        if (!ss || !cs) {
            kprintf("vmm: Begin_Nest_Exec: no stack for the protected-mode client\n");
            return;
        }
        if (r->eflags & EFL_VM) {
            r->eflags &= ~EFL_VM;
            r->ds = r->es = r->fs = r->gs = 0;
        } else if ((r->ss & 0xFFFF) == ss && (r->esp & 0xFFFF) > 0x200) {
            top = (r->esp & 0xFFFF) - 0x40;
        }
        r->ss = ss;
        r->esp = top;
        r->cs = cs;
        r->eip = off;
        return;
    }
    r->cs = nest_seg;               /* far returns and IRETs end the nesting */
    r->eip = nest_off;
}

/* The nested protected-mode code returned to the host stub */
void vmm_nest_pm_return(struct regs *r)
{
    if (!nest_depth) {
        kprintf("vmm: nested return without a nesting\n");
        return;
    }
    nest_return(r);
}

/* the general registers, and the flags an interrupt gives back */
#define COPY_GP(to, from) \
    ((to)->eax = (from)->eax, (to)->ebx = (from)->ebx, (to)->ecx = (from)->ecx, (to)->edx = (from)->edx, \
     (to)->esi = (from)->esi, (to)->edi = (from)->edi, (to)->ebp = (from)->ebp)
#define COPY_FLAGS(to, from) ((to)->eflags = ((to)->eflags & ~0x8D5u) | ((from)->eflags & 0x8D5u))

/* A V86 frame for an interrupt the VxD runs while the VM's client is in
 * protected mode (the display driver calling the VDD, which calls the
 * mini-VDD, which sets a mode with INT 10h): the client registers go to
 * the V86 code and back, segment registers excepted. */
static int pm_v86_frame(struct regs *v, const struct regs *c)
{
    if (!dpmi_v86_frame(v))
        return 0;
    COPY_GP(v, c);
    v->cs = nest_seg;
    v->eip = nest_off;
    return 1;
}

static void s_begin_nest(struct sregs *f)
{
    (void)f;
    begin_nest();
    sync_cbs();                     /* the client's mode may be another now */
}

/* Begin_Nest_V86_Exec: the nesting runs in V86 mode whatever the client
 * is in; one in protected mode gets a V86 stack of the DPMI host's */
static void s_begin_nest_v86(struct sregs *f)
{
    (void)f;
    struct regs *r = begin(), v;
    if (r->eflags & EFL_VM) {
        r->cs = nest_seg;
        r->eip = nest_off;
    } else if (pm_v86_frame(&v, r)) {
        *r = v;
    } else {
        kprintf("vmm: Begin_Nest_V86_Exec: no V86 stack for the protected-mode client\n");
    }
    sync_cbs();
}

static void s_end_nest(struct sregs *f)
{
    (void)f;
    if (!begin_depth)
        return;
    if (--begin_depth < MAX_NEST) {
        struct regs *r = client_of(vm_cur);
        const struct regs *b = &begun[begin_depth];
        if ((r->eflags ^ b->eflags) & EFL_VM) {
            if (b->eflags & EFL_VM)
                r->eflags |= EFL_VM;
            else
                r->eflags = b->eflags;
            r->ds = b->ds; r->es = b->es; r->fs = b->fs; r->gs = b->gs;
            r->v86_ds = b->v86_ds; r->v86_es = b->v86_es; r->v86_fs = b->v86_fs; r->v86_gs = b->v86_gs;
        }
        r->cs = b->cs; r->eip = b->eip;
        r->ss = b->ss; r->esp = b->esp;
        sync_cbs();
    }
}

/* INT vec as the V86 client c would make it, run to its end */
static void exec_int_on(struct regs *c, u8 vec)
{
    int mode = vm_mode_set_begin(vec, c->eax);
    if (!vmm_v86_int(c, vec)) {
        v86_reflect(c, vec);
        resume_exec_on(c);
    }
    if (mode)
        vm_mode_set_end();
}

static void s_exec_int(struct sregs *f)
{
    struct regs *c = client_of(vm_cur), v;
    if (!(c->eflags & EFL_VM)) {
        if (!pm_v86_frame(&v, c)) {
            kprintf("vmm: Exec_Int %x: no V86 stack for the protected-mode client\n", f->eax & 0xFF);
            return;
        }
        struct regs *outer = pm_v86_now;
        pm_v86_now = &v;            /* the V86 client while it runs */
        exec_int_on(&v, (u8)f->eax);
        pm_v86_now = outer;
        COPY_GP(c, &v);
        COPY_FLAGS(c, &v);
        return;
    }
    exec_int_on(c, (u8)f->eax);
}

static void s_resume_exec(struct sregs *f) { (void)f; resume_exec(); }

/* _ExecIntMustComplete, _ResumeExecMustComplete: the same in a
 * must-complete section */
static void s_exec_int_must(struct sregs *f)
{
    vmm_enter_must();
    s_exec_int(f);
    vmm_leave_must();
}

static void s_resume_exec_must(struct sregs *f)
{
    (void)f;
    vmm_enter_must();
    resume_exec();
    vmm_leave_must();
}

/* Build_Int_Stack_Frame: ECX = segment, EDX = offset of the VM's interrupt
 * routine: flags, CS and IP on its stack, interrupts and tracing off, and
 * it goes on there (16-bit frames in protected mode too, as
 * Simulate_Far_Call) */
static void s_build_int_frame(struct sregs *f)
{
    struct regs *r = client_of(vm_cur);
    push16(r, (u16)r->eflags);
    push16(r, (u16)r->cs);
    push16(r, (u16)r->eip);
    r->eflags &= ~(u32)(EFL_IF | EFL_TF);
    r->cs = f->ecx & 0xFFFF;
    r->eip = f->edx & 0xFFFF;
}

#define CLIENT_BYTES (sizeof(struct regs) - offsetof(struct regs, edi))

static void s_save_client(struct sregs *f)
{
    memcpy((void *)f->edi, &client_of(vm_cur)->edi, CLIENT_BYTES);
}

static void s_restore_client(struct sregs *f)
{
    memcpy(&client_of(vm_cur)->edi, (const void *)f->esi, CLIENT_BYTES);
}

static void s_enable_ints(struct sregs *f) { (void)f; client_of(vm_cur)->eflags |= EFL_IF; }
static void s_disable_ints(struct sregs *f) { (void)f; client_of(vm_cur)->eflags &= ~EFL_IF; }

/* ------------------------------------------------- V86 callbacks */

#define MAX_V86CB 24
static struct { uptr lin; u32 proc, ref; } v86cb[MAX_V86CB];
static u32 nv86cb;

static void v86cb_entry(struct regs *r)
{
    uptr ip = (r->cs << 4) + (r->eip & 0xFFFF);
    for (u32 i = 0; i < nv86cb; i++) {
        if (v86cb[i].lin != ip)
            continue;
        u32 cs = r->cs, eip = r->eip;
        struct cregs c = { r->eax, handle(vm_cur), r->ecx, v86cb[i].ref, r->esi, r->edi, (u32)&r->edi };
        call(v86cb[i].proc, &c);
        if (r->cs == cs && r->eip == eip)
            v86_retf(r);            /* the VxD did not return itself */
        return;
    }
}

/* Allocate_PM_Call_Back: EDX = reference data, ESI = callback;
 * EAX = selector:offset for protected-mode code to call. */
#define MAX_PMCB 64
static struct { u32 proc, ref; } pmcb[MAX_PMCB];
static u32 npmcb;

void vmm_pm_callback(struct regs *r, u32 i)
{
    if (i >= npmcb)
        return;
    struct cregs c = { r->eax, handle(vm_cur), r->ecx, pmcb[i].ref, r->esi, r->edi, (u32)&r->edi };
    struct pm_save sv;
    pm_slots_in(r, &sv);            /* Client_ES..GS, as for a PM API call */
    call(pmcb[i].proc, &c);
    pm_slots_out(r, &sv);
}

static void s_alloc_pm_cb(struct sregs *f)
{
    u16 sel;
    u32 off;
    if (npmcb >= MAX_PMCB || !dpmi_pm_callback_addr(npmcb, &sel, &off)) {
        f->eflags |= EFL_CF;
        return;
    }
    pmcb[npmcb].proc = f->esi;
    pmcb[npmcb].ref = f->edx;
    npmcb++;
    f->eax = (u32)sel << 16 | off;
    f->eflags &= ~EFL_CF;
}

/* Install_V86_Break_Point: EAX = segment:offset, EDX = reference data,
 * ESI = callback. The byte there becomes ARPL (63h), invalid in V86 mode;
 * the callback runs with EAX = the address and must move the client on. */
#define MAX_V86BP 16
static struct { u32 addr, proc, ref; u8 orig, used; } v86bp[MAX_V86BP];

static uptr bp_lin(u32 a) { return ((a >> 16) << 4) + (a & 0xFFFF); }

static void s_install_bp(struct sregs *f)
{
    u32 i = 0;
    while (i < MAX_V86BP && v86bp[i].used)
        i++;
    uptr lin = bp_lin(f->eax);
    if (i == MAX_V86BP || lin >= 0x110000) {
        f->eflags |= EFL_CF;
        return;
    }
    v86bp[i].addr = f->eax;
    v86bp[i].proc = f->esi;
    v86bp[i].ref = f->edx;
    v86bp[i].orig = peek8(lin);
    v86bp[i].used = 1;
    poke8(lin, 0x63);
    f->eflags &= ~EFL_CF;
}

static void s_remove_bp(struct sregs *f)
{
    for (u32 i = 0; i < MAX_V86BP; i++)
        if (v86bp[i].used && v86bp[i].addr == f->eax) {
            poke8(bp_lin(f->eax), v86bp[i].orig);
            v86bp[i].used = 0;
            f->eflags &= ~EFL_CF;
            return;
        }
    f->eflags |= EFL_CF;
}

int vmm_v86_break(struct regs *r)
{
    uptr ip = (r->cs << 4) + (r->eip & 0xFFFF);
    for (u32 i = 0; i < MAX_V86BP; i++) {
        if (!v86bp[i].used || bp_lin(v86bp[i].addr) != ip)
            continue;
        struct cregs c = { v86bp[i].addr, handle(vm_cur), r->ecx, v86bp[i].ref, r->esi, r->edi, (u32)&r->edi };
        call(v86bp[i].proc, &c);
        return 1;
    }
    return 0;
}

/* Get/Set_PM_Int_Vector: EAX = vector, CX:EDX = selector:offset */
static void s_get_pm_vec(struct sregs *f)
{
    u16 sel;
    u32 off;
    dpmi_get_pm_vec((u8)f->eax, &sel, &off);
    SET16(f->ecx, sel);
    f->edx = off;
    f->eflags &= ~EFL_CF;
}

static void s_set_pm_vec(struct sregs *f)
{
    dpmi_set_pm_vec((u8)f->eax, (u16)f->ecx, f->edx);
    f->eflags &= ~EFL_CF;
}

static u32 *service_slot(u32 id);

/* Hook_Device_Service: EAX = service, ESI = hook; ESI = the previous
 * entry point, which the hook calls to chain. */
static void s_hook_service(struct sregs *f)
{
    u32 *slot = service_slot(f->eax & 0xFFFF7FFFu);
    u32 prev = *slot;
    *slot = f->esi;
    f->esi = prev;
    f->eflags &= ~EFL_CF;
}

static void s_unhook_service(struct sregs *f)
{
    (void)f;
    f->eflags |= EFL_CF;            /* only the last hook could be undone */
    kprintf("vmm: Unhook_Device_Service %x is not supported\n", f->eax);
}

/* Run_Preemptable_Events: the events a VxD scheduled run where it allows
 * them (VFAT asks before it waits for a request). Our events run from
 * the timer and on the way back to a VM, so none is waiting here. */
static u32 c_preemptable(void) { return 0; }

/* Thread data slots: dword offsets into every thread control block. */
static u32 tds_next = 0x80;
static u32 c_alloc_tds(void)
{
    if (tds_next + 4 > sizeof thcbs[0])
        return 0;
    u32 o = tds_next;
    tds_next += 4;
    for (u32 i = 0; i < MAX_VMS; i++)
        *(u32 *)(thcbs[i] + o) = 0;
    return o;
}
static void c_free_tds(u32 o) { (void)o; }

int vmm_v86_callback(u32 proc, u32 ref, u32 *addr)
{
    u16 seg, off;
    if (nv86cb >= MAX_V86CB || !v86_callback_try(v86cb_entry, &seg, &off))
        return 0;
    v86cb[nv86cb].lin = ((uptr)seg << 4) + off;
    v86cb[nv86cb].proc = proc;
    v86cb[nv86cb].ref = ref;
    nv86cb++;
    *addr = (u32)seg << 16 | off;
    return 1;
}

/* Allocate_V86_Call_Back: ESI = procedure, EDX = reference data ->
 * EAX = segment:offset */
static void s_alloc_v86_cb(struct sregs *f)
{
    SETF(f, EFL_CF, !vmm_v86_callback(f->esi, f->edx, &f->eax));
}

/* ------------------------------------------- Call_When_VM_Returns */

/* EAX = time-out in ms (0 none; negative: also call on the return after
 * a time-out), EDX = reference data, ESI = callback. The client's CS:IP,
 * where the interrupt being reflected (or the far call being simulated)
 * comes back to, becomes a V86 stub (in the V86 frame Exec_Int runs for a
 * protected-mode client, if that is running); when the VM gets there the callback
 * runs (EBX = VM, EDX = reference data, EBP = client registers; CF set
 * for a time-out, ZF set for the call on the return after one) with the
 * client's CS:IP back where it was. One stub serves all: a VM's returns
 * come back in the reverse order they were set up, so each VM has a stack
 * of them. V86 clients only (our choice; the drivers we know hook V86
 * interrupts). */
#define MAX_RET 16
#define U32_CFZF(cf, zf) ((cf) | ((zf) ? EFL_ZF : 0))
static struct vmret {
    u32 vm, proc, ref, to, seq;
    u16 cs, ip;
    u8 used, neg, timed_out;
} rets[MAX_RET];
static u32 ret_seq;
static u16 ret_seg, ret_off;
static u32 ret_to_thunk;

u32 vxd_call_f(u32 proc, struct cregs *c, u32 eflags);
static u32 kflags(void)
{
    u32 fl;
    __asm__ volatile("pushfl; popl %0" : "=r"(fl));
    return fl & ~(EFL_CF | EFL_ZF);
}

static void ret_run(struct vmret *e, struct vm *v, struct regs *r, u32 fl)
{
    struct cregs c = { 0, handle(v), 0, e->ref, 0, 0, (u32)&r->edi };
    sync_cbs();
    vxd_call_f(e->proc, &c, kflags() | fl);
}

static void ret_landed(struct regs *r)
{
    struct vmret *e = NULL;
    u32 h = handle(vm_cur);
    for (u32 i = 0; i < MAX_RET; i++)
        if (rets[i].used && rets[i].vm == h && (!e || (int)(rets[i].seq - e->seq) > 0))
            e = &rets[i];
    if (!e) {
        kprintf("vmm: a VM came to the Call_When_VM_Returns stub with nothing set up\n");
        return;
    }
    r->cs = e->cs;
    r->eip = e->ip;
    struct vmret c = *e;
    e->used = 0;
    if (c.to)
        vmmev_cancel_timeout(c.to);
    if (!c.timed_out)
        ret_run(&c, vm_cur, r, 0);
    else if (c.neg)
        ret_run(&c, vm_cur, r, EFL_ZF);
}

static void ret_timeout(struct sregs *f)
{
    struct vmret *e = (struct vmret *)f->edx;
    struct vm *v = e->used ? vm_of(e->vm) : NULL;
    e->to = 0;
    if (!v || e->timed_out)
        return;
    e->timed_out = 1;
    ret_run(e, v, client_of(v), EFL_CF);
}

static void s_when_returns(struct sregs *f)
{
    struct regs *r = pm_v86_now ? pm_v86_now : v86_client("Call_When_VM_Returns");
    if (!r || !f->esi)
        return;
    if (!ret_seg && !v86_callback_try(ret_landed, &ret_seg, &ret_off)) {
        kprintf("vmm: Call_When_VM_Returns: no V86 stub left\n");
        return;
    }
    struct vmret *e = NULL;
    for (u32 i = 0; i < MAX_RET && !e; i++)
        if (!rets[i].used)
            e = &rets[i];
    if (!e) {
        kprintf("vmm: Call_When_VM_Returns: too many waiting\n");
        return;
    }
    *e = (struct vmret){ handle(vm_cur), f->esi, f->edx, 0, ret_seq++, (u16)r->cs, (u16)r->eip, 1,
                         (s32)f->eax < 0, 0 };
    s32 ms = (s32)f->eax < 0 ? -(s32)f->eax : (s32)f->eax;
    if (ms) {
        if (!ret_to_thunk)
            ret_to_thunk = thunk(0x1000D, ret_timeout);
        e->to = vmmev_vm_timeout(ret_to_thunk, (u32)e, e->vm, (u32)ms);
    }
    r->cs = ret_seg;
    r->eip = ret_off;
}

/* a VM that is gone takes its returns along */
static void rets_gone(struct vm *v)
{
    for (u32 i = 0; i < MAX_RET; i++)
        if (rets[i].used && rets[i].vm == handle(v)) {
            if (rets[i].to)
                vmmev_cancel_timeout(rets[i].to);
            rets[i].used = 0;
        }
}

/* --------------------------------------- VMs: suspend, resume, close */

/* Suspend_VM / Resume_VM / No_Fail_Resume_VM: EBX = VM; CF on failure.
 * The devices hear VM_Suspend / VM_Resume on the first suspension and
 * the last resume. */
#define VM_SUSPEND 0x0E
#define VM_RESUME 0x0F
int vmm_suspend(struct vm *v)
{
    if (!vm_suspend(v, 1))
        return 0;
    if (v->suspended == 1)
        broadcast(VM_SUSPEND, v);
    return 1;
}

/* In a must-complete section it waits for the section's end (vmmsched.c). */
static void s_suspend(struct sregs *f)
{
    struct vm *v = vm_of(f->ebx);
    SETF(f, EFL_CF, !v || v->id == 1 || !(vmm_must_wait(v, 0) || vmm_suspend(v)));
}

static void s_resume(struct sregs *f)
{
    struct vm *v = vm_of(f->ebx);
    if (v && vmm_must_resume(v)) {
        f->eflags &= ~EFL_CF;
        return;
    }
    if (!v || !v->suspended) {
        f->eflags |= EFL_CF;
        return;
    }
    if (v->suspended == 1)
        broadcast(VM_RESUME, v);
    vm_suspend(v, 0);
    f->eflags &= ~EFL_CF;
}

/* Close_VM: EAX = time-out (not used), EBX = VM, ECX = flags. The VM ends
 * the way it ends by itself, at its next timer tick (vm_close). CF if it
 * is the system VM or not a VM. */
static void s_close_vm(struct sregs *f)
{
    struct vm *v = vm_of(f->ebx);
    SETF(f, EFL_CF, !v || v->id == 1 || !(vmm_must_wait(v, 1) || vm_close(v)));
}

/* Adjust_Exec_Priority: EAX = change, EBX = VM. The scheduler has no
 * priorities (round robin), so nothing changes (our choice). */
static void s_nothing(struct sregs *f) { (void)f; }

/* -------------------------------------------- memory contexts, IDs */

/* One address space for everything (KERNEL32's processes share it), so
 * one memory context: _GetCurrentContext() gives its handle and
 * _ContextSwitch(new) returns it and changes nothing (our choice). */
static u32 the_context;
static u32 c_get_context(void) { return (u32)&the_context; }

/* _BlockOnID(id, flags) / _SignalID(id). There are no ring-0 threads to
 * switch to, so whatever wakes a blocked thread runs at interrupt time:
 * _BlockOnID waits for the next interrupt and returns, and the caller
 * checks its condition again, as callers of _BlockOnID must anyway
 * (our choice). */
void vmm_wait_irq(void)
{
    u32 fl;
    vm_tick_waits();
    __asm__ volatile("pushfl; popl %0; sti; hlt; cli" : "=r"(fl) :: "memory");
    vmmev_run_blocked();            /* what is waited for may be done by an event */
    if (fl & EFL_IF)
        sti();
}

static u32 c_block_on_id(u32 id, u32 flags)
{
    (void)id; (void)flags;
    if (!fsd_wait())
        vmm_wait_irq();
    return 0;
}
static u32 c_signal_id(u32 id) { (void)id; fsd_happened(); return 0; }

/* ------------------------------------------ where VxDs are in memory */

static u32 c_sprintf(char *buf, const char *fmt, ...);

struct vxdmod { u32 ddb, nobj, base[LE_MAX_OBJ], size[LE_MAX_OBJ]; char name[9]; };
static const struct le_image *st_img[MAX_VXDS];
static u32 nst_img;

static void mod_name(struct vxdmod *m)
{
    const struct ddb *d = (const struct ddb *)m->ddb;
    u32 n = 0;
    while (n < 8 && d->name[n] && d->name[n] != ' ')
        m->name[n] = d->name[n], n++;
    m->name[n] = 0;
}

/* The i-th VxD (static ones, then dynamic ones); 0 after the last. */
static int vxd_mod(u32 i, struct vxdmod *m)
{
    memset(m, 0, sizeof *m);
    if (i < nst_img) {
        const struct le_image *g = st_img[i];
        m->ddb = g->ddb;
        m->nobj = g->nobj;
        for (u32 k = 0; k < g->nobj; k++)
            m->base[k] = g->base[k], m->size[k] = g->size[k];
    } else if (!vxdldr_module(i - nst_img, &m->ddb, &m->nobj, m->base, m->size)) {
        return 0;
    }
    mod_name(m);
    return 1;
}

/* _GetVxDName(address, buffer): "NAME(nn)+oooooooo" for the object nn
 * (from 01) and offset of a VxD the address is in; returns the buffer,
 * or 0 (and an empty string) if no VxD has it. */
#define KBASE_LIN 0xC0000000u
static u32 c_get_vxd_name(u32 lin, u32 buf)
{
    struct vxdmod m;
    char *b = (char *)buf;
    for (u32 i = 0; vxd_mod(i, &m); i++)
        for (u32 k = 0; k < m.nobj; k++)
            if (lin - m.base[k] < m.size[k]) {
                if (b)
                    c_sprintf(b, "%s(%02X)+%08X", m.name, k + 1, lin - m.base[k]);
                if (vmm_trace)
                    kprintf("vmm: _GetVxDName(%x) -> %s\n", lin, b ? b : m.name);
                return buf;
            }
    /* The built-in devices, their DDBs and service entry points are in
     * the kernel, which plays VMM32.VXD: Windows 98 names an address
     * there after the VMM module (vxd-services.md, "_GetVxDName"). */
    if (lin >= KBASE_LIN && lin - KBASE_LIN < mm_total_frames() * 4096u) {
        if (b)
            c_sprintf(b, "VMM(01)+%08X", lin - KBASE_LIN);
        if (vmm_trace)
            kprintf("vmm: _GetVxDName(%x) -> VMM(01)+%08X\n", lin, lin - KBASE_LIN);
        return buf;
    }
    if (vmm_trace)
        kprintf("vmm: _GetVxDName(%x) -> none\n", lin);
    if (b)
        b[0] = 0;
    return 0;
}

/* VMM_GetVxDLocationList: EAX = the list, ECX = number of VxDs in it,
 * EDX = its size. Each entry: DDB address (4), number of objects (1),
 * then per object its address (4), size (4) and type (1: 0 code, 1
 * data; our choice). Built-in devices have no objects. The list is made
 * again on each call. */
static u8 *loc_list;
static void s_vxd_locations(struct sregs *f)
{
    struct vxdmod m;
    u32 size = 0, n = 0;
    for (u32 i = 0; vxd_mod(i, &m); i++)
        size += 5 + 9 * m.nobj, n++;
    for (u32 i = 0; i < ndevs; i++)
        if (builtin_id(devs[i]->req_device))
            size += 5, n++;
    if (loc_list)
        heap_free(loc_list);
    u8 *p = loc_list = heap_alloc(size ? size : 1, 1);
    if (!p) {
        f->eax = f->ecx = f->edx = 0;
        f->eflags |= EFL_CF;
        return;
    }
    for (u32 i = 0; vxd_mod(i, &m); i++) {
        memcpy(p, &m.ddb, 4);
        p[4] = (u8)m.nobj;
        p += 5;
        for (u32 k = 0; k < m.nobj; k++, p += 9) {
            memcpy(p, &m.base[k], 4);
            memcpy(p + 4, &m.size[k], 4);
            p[8] = k ? 1 : 0;
        }
    }
    for (u32 i = 0; i < ndevs; i++)
        if (builtin_id(devs[i]->req_device)) {
            u32 d = (u32)devs[i];
            memcpy(p, &d, 4);
            p[4] = 0;
            p += 5;
        }
    f->eax = (u32)loc_list;
    f->ecx = n;
    f->edx = size;
    f->eflags &= ~EFL_CF;
}

/* ------------------------------------------------- lists (List_*) */

struct lnode { struct lnode *next, *prev; };
struct list { struct lnode *head, *tail; u32 size; };
#define NODE(n) ((u32)((struct lnode *)(n) + 1))
#define HDR(a) ((struct lnode *)(a) - 1)

static void s_list_create(struct sregs *f)
{
    struct list *l = heap_alloc(sizeof *l, 1);
    if (!l) {
        f->eflags |= EFL_CF;
        return;
    }
    l->size = f->ecx;
    f->esi = (u32)l;
    f->eflags &= ~EFL_CF;
}

static void s_list_destroy(struct sregs *f)
{
    struct list *l = (struct list *)f->esi;
    for (struct lnode *n = l->head, *x; n; n = x) {
        x = n->next;
        heap_free(n);
    }
    heap_free(l);
}

static void s_list_alloc(struct sregs *f)
{
    struct list *l = (struct list *)f->esi;
    struct lnode *n = heap_alloc(sizeof *n + l->size, 0);
    if (!n)
        panic("vmm: List_Allocate out of memory");
    n->next = n->prev = NULL;
    f->eax = NODE(n);
    f->eflags &= ~EFL_CF;
}

static void unlink_node(struct list *l, struct lnode *n)
{
    if (n->prev) n->prev->next = n->next; else l->head = n->next;
    if (n->next) n->next->prev = n->prev; else l->tail = n->prev;
    n->next = n->prev = NULL;
}

static void insert_after(struct list *l, struct lnode *at, struct lnode *n)
{
    n->prev = at;
    n->next = at ? at->next : l->head;
    if (n->next) n->next->prev = n; else l->tail = n;
    if (at) at->next = n; else l->head = n;
}

static void s_list_attach(struct sregs *f)
{
    insert_after((struct list *)f->esi, NULL, HDR(f->eax));
}

static void s_list_attach_tail(struct sregs *f)
{
    struct list *l = (struct list *)f->esi;
    insert_after(l, l->tail, HDR(f->eax));
}

static void s_list_insert(struct sregs *f)
{
    insert_after((struct list *)f->esi, f->ecx ? HDR(f->ecx) : NULL, HDR(f->eax));
}

static int on_list(struct list *l, struct lnode *n)
{
    for (struct lnode *x = l->head; x; x = x->next)
        if (x == n)
            return 1;
    return 0;
}

static void s_list_remove(struct sregs *f)
{
    struct list *l = (struct list *)f->esi;
    struct lnode *n = HDR(f->eax);
    if (!on_list(l, n)) {
        f->eflags |= EFL_CF;
        return;
    }
    unlink_node(l, n);
    f->eflags &= ~EFL_CF;
}

static void s_list_dealloc(struct sregs *f) { heap_free(HDR(f->eax)); }

static void list_trace(const char *what, struct sregs *f)
{
    static u32 n;
    if (!vmm_trace || ++n > 32)         /* a driver may walk its list for every call */
        return;
    if (f->eax) {
        const u32 *d = (const u32 *)f->eax;
        kprintf("vmm: %s(%x) -> %x: %x %x %x %x %x %x\n", what, f->esi, f->eax, d[0], d[1], d[2], d[3], d[4], d[5]);
        if (d[0] >= 0xC0000000u && d[0] < 0xC1000000u)     /* a node that points at a heap block */
            for (u32 i = 0; i < 32; i += 8) {
                const u32 *b = (const u32 *)d[0] + i;
                kprintf("vmm:   [%x+%x] %x %x %x %x %x %x %x %x\n", d[0], i * 4, b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
            }
    } else
        kprintf("vmm: %s(%x) -> 0\n", what, f->esi);
}

static void s_list_first(struct sregs *f)
{
    struct lnode *n = ((struct list *)f->esi)->head;
    f->eax = n ? NODE(n) : 0;
    SETF(f, EFL_ZF, !n);
    list_trace("List_Get_First", f);
}

static void s_list_next(struct sregs *f)
{
    struct lnode *n = HDR(f->eax)->next;
    f->eax = n ? NODE(n) : 0;
    SETF(f, EFL_ZF, !n);
    list_trace("List_Get_Next", f);
}

static void s_list_remove_first(struct sregs *f)
{
    struct list *l = (struct list *)f->esi;
    struct lnode *n = l->head;
    if (n)
        unlink_node(l, n);
    f->eax = n ? NODE(n) : 0;
    SETF(f, EFL_ZF, !n);
}

/* -------------------------------------- mutexes, threads, system info */

/* One CPU and ring 0 runs with interrupts off: a mutex only counts. */
struct mutex { u32 count, owner; };
static u32 c_create_mutex(u32 boost, u32 flags) { (void)boost; (void)flags; return (u32)heap_alloc(sizeof(struct mutex), 1); }
static u32 c_destroy_mutex(u32 m) { return (u32)heap_free((void *)m); }
static void c_enter_mutex(u32 m, u32 flags) { (void)flags; ((struct mutex *)m)->count++; }
static void c_leave_mutex(u32 m) { if (((struct mutex *)m)->count) ((struct mutex *)m)->count--; }
static u32 c_mutex_owner(u32 m) { return ((struct mutex *)m)->count ? (u32)thcbs : 0; }

/* Semaphores (Create/Destroy/Wait/Signal_Semaphore). A VxD service runs
 * to its end here: there are no ring-0 threads to block. So a wait on a
 * semaphore without tokens polls instead: with interrupts on it lets the
 * hardware interrupts run (a VxD's interrupt handler is what signals a
 * completion) until a token is there. It never returns early, since a
 * driver would then take an unfinished request for done. Events and
 * simulated interrupts into the VM are not serviced meanwhile (we have no
 * event queue, and the VM cannot run under a ring-0 wait). */
#define SEM_MAGIC 0x6D655373u       /* 'sSem' */
#define BLOCK_SVC_INTS 0x01
#define BLOCK_SVC_IF_INTS_LOCKED 0x02
#define BLOCK_ENABLE_INTS 0x04
#define BLOCK_FORCE_SVC_INTS 0x20
#define SEM_DEADLOCK_MS 30000       /* our choice: nothing signalled for 30 s */
struct sem { u32 magic; s32 tokens; };

static struct sem *sem_of(u32 h)
{
    struct sem *s = (struct sem *)h;
    if (h < KBASE + 16 || h >= KBASE + mm_top_frame() * 4096u || heap_size(s) < sizeof *s ||
        s->magic != SEM_MAGIC)
        return NULL;
    return s;
}

/* ECX = initial tokens -> EAX = handle; CF if no memory */
static void s_create_sem(struct sregs *f)
{
    struct sem *s = heap_alloc(sizeof *s, 0);
    if (!s) {
        f->eflags |= EFL_CF;
        return;
    }
    s->magic = SEM_MAGIC;
    s->tokens = (s32)f->ecx;
    f->eax = (u32)s;
    f->eflags &= ~EFL_CF;
}

/* EAX = handle; an unknown one is ignored (our choice) */
static void s_destroy_sem(struct sregs *f)
{
    struct sem *s = sem_of(f->eax);
    if (!s)
        return;
    s->magic = 0;
    heap_free(s);
}

static NORETURN void sem_deadlock(struct sregs *f, const char *why)
{
    panic("Wait_Semaphore %p (flags %x) from %p: %s", f->eax, f->ecx, f->ret, why);
}

/* EAX = handle, ECX = BLOCK_* flags */
static void s_wait_sem(struct sregs *f)
{
    struct sem *s = sem_of(f->eax);
    if (!s) {
        kprintf("vmm: Wait_Semaphore: bad handle %p\n", f->eax);
        return;
    }
    if (s->tokens <= 0) {
        if (!(f->eflags & EFL_IF) &&
            !(f->ecx & (BLOCK_SVC_INTS | BLOCK_SVC_IF_INTS_LOCKED | BLOCK_ENABLE_INTS | BLOCK_FORCE_SVC_INTS)))
            sem_deadlock(f, "no token, and interrupts are off");
        u32 start = vtd_ms();
        vm_tick_waits();
        while (s->tokens <= 0) {
            if (!fsd_wait())
                __asm__ volatile("sti\n hlt\n cli" ::: "memory");
            vmmev_run_blocked();    /* what would signal it may be an event */
            if (vtd_ms() - start > SEM_DEADLOCK_MS)
                sem_deadlock(f, "nothing signalled it");
        }
    }
    s->tokens--;
}

/* EAX = handle. Signal_Semaphore may switch to a waiter in Windows; with
 * no ring-0 threads neither ever does here, and both keep the interrupt
 * flag as it was (popfd in regsvc_common). */
static void s_signal_sem(struct sregs *f)
{
    struct sem *s = sem_of(f->eax);
    if (s) {
        s->tokens++;
        fsd_happened();
    } else
        kprintf("vmm: Signal_Semaphore: bad handle %p\n", f->eax);
}

void vmm_signal_semaphore(u32 h)
{
    struct sem *s = sem_of(h);
    if (s) {
        s->tokens++;
        fsd_happened();
    }
}

/* Get/Set_Time_Slice_Granularity: EAX = ms */
static void s_get_slice(struct sregs *f) { f->eax = vm_slice_ms(); }
static void s_set_slice(struct sregs *f) { vm_set_slice_ms(f->eax); }

/* A thread control block per VM (each VM has one thread here). */
struct vm *vmm_thread_vm(u32 h)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if ((u32)thcbs[i] == h)
            return &vms[i];
    return NULL;
}

static void s_cur_thread(struct sregs *f) { f->edi = (u32)thcbs[for_vm()->id - 1]; }
static void s_sys_thread(struct sregs *f) { f->edi = (u32)thcbs[0]; }
static void s_test_sys_thread(struct sregs *f) { SETF(f, EFL_ZF, f->edi == (u32)thcbs[0]); }
static void s_test_cur_thread(struct sregs *f) { SETF(f, EFL_ZF, f->edi == (u32)thcbs[for_vm()->id - 1]); }
struct vm *vmm_vm_of_thread(u32 thread)
{
    struct vm *v = vmm_thread_vm(thread);
    return v && vm_alive(v) ? v : NULL;
}
static void s_initial_thread(struct sregs *f)
{
    struct vm *v = vm_of(f->ebx);
    f->edi = (u32)thcbs[(v ? v : vm_cur)->id - 1];
}
static void s_next_thread(struct sregs *f)
{
    u32 i = 0;
    while (i < MAX_VMS && f->edi != (u32)thcbs[i])
        i++;
    for (u32 k = 1; k <= MAX_VMS; k++) {
        struct vm *w = &vms[(i + k) % MAX_VMS];
        if (vm_alive(w)) {
            f->edi = (u32)thcbs[w->id - 1];
            return;
        }
    }
}

static u32 init_state;              /* SYSSTATE_* */
static void s_init_state(struct sregs *f) { f->eax = init_state; }
u32 vmm_init_stage(void) { return init_state; }
static void s_boot_flags(struct sregs *f) { f->eax = 0; }

/* Get_System_Time_Address: the dword the clock tick keeps at the system
 * time in ms (vtd.c keeps it in the scheduler's hint page) */
static void s_system_time_addr(struct sregs *f) { f->eax = (u32)&sched_hint.ms; }

/* VMM_GetDDBList: EAX = the first DDB; DDB_Next leads through the devices
 * built into the kernel, then the loaded ones. The links are made when a
 * VxD first asks, and kept from then on. */
static int ddb_listed;
static void link_ddbs(void)
{
    struct ddb *last = &vmm_ddb;
    for (u32 i = 0; i < NELEM(builtins); i++)
        if (builtins[i] != &vmm_ddb && builtins[i]->svc_table) {
            last->next = (u32)builtins[i];
            last = builtins[i];
        }
    for (u32 i = 0; i < ndevs; i++)
        if (!vmm_is_builtin(devs[i])) {
            last->next = (u32)devs[i];
            last = devs[i];
        }
    last->next = 0;
}
static void s_ddb_list(struct sregs *f)
{
    ddb_listed = 1;
    link_ddbs();
    f->eax = (u32)&vmm_ddb;
}

static void s_get_ddb(struct sregs *f)
{
    f->ecx = 0;
    for (u32 i = 0; i < ndevs; i++) {
        struct ddb *d = devs[i];
        int match = f->eax & 0xFFFF ? d->req_device == (f->eax & 0xFFFF) : 0;
        if (!match && f->edi) {
            const char *n = (const char *)f->edi;
            match = 1;
            for (u32 k = 0; k < 8; k++)
                if (d->name[k] != (n[k] ? n[k] : ' ')) {
                    match = 0;
                    break;
                }
        }
        if (match) {
            f->ecx = (u32)d;
            break;
        }
    }
    if (!f->ecx && (f->eax & 0xFFFF)) {
        struct ddb *d = dev_by_id(f->eax & 0xFFFF);
        if (d)
            f->ecx = (u32)d;
    }
    if (vmm_trace)
        kprintf("vmm: Get_DDB(%x, %.8s) -> %x\n", f->eax & 0xFFFF,
                f->edi ? (const char *)f->edi : "", f->ecx);
}

/* Get_Machine_Info: AX = DOS version, EBX = GMIF_* flags | model,
 * ECX = BIOS revision, EDX = BIOS configuration table (0) */
static void s_machine_info(struct sregs *f)
{
    u32 fl = 0;
    if (boot.cpu_sig || (boot.cpu_features & 1) || boot.has_cpuid)
        fl |= 1u << 16 | 1u << 20;              /* 486, CPUID */
    if (boot.has_cpuid && ((boot.cpu_sig >> 8) & 0xF) >= 5)
        fl |= 1u << 21;                         /* Pentium class */
    if (boot.cpu_features & 0x10)
        fl |= 1u << 23;                         /* RDTSC */
    if (boot.cpu_features & 0x08)
        fl |= 1u << 22;                         /* 4 MiB pages */
    SET16(f->eax, 0x0710);   /* DOS 7.10, as 98 reports */
    f->ebx = fl | 0xFC00;                       /* AT class model byte */
    f->ecx = 0;
    f->edx = 0;
}

static void s_psp_segment(struct sregs *f) { f->eax = (u32)boot.rm_cs; }

static void s_fatal_memory(struct sregs *f) { (void)f; panic("VxD: out of memory (Fatal_Memory_Error)"); }

/* Global V86 data (docs/cleanroom/vxd-services.md section 4.5): the
 * last part of the loader's resident area, up to boot.gv86_len bytes.
 * What the VxDs and the kernel took by the end of initialisation stays
 * resident (vmm_gv86_close writes the length back to the loader); the
 * rest goes back to DOS with the loader's transient part, so the area
 * costs conventional memory only as far as it is used, as Windows 98
 * moves its first V86 page up for each block. Temporary V86 data: the
 * top of the loader's 32 KiB buffer (temp_seg), which DOS gets back once
 * VM 1 runs; the bottom of the same buffer carries the DOS calls of
 * Exec_VxD_Int, so those get less room while a temporary block exists. */
#define TEMP_BUF 0x8000u
#define TEMP_MAX 0x7000u            /* leaves 4 KiB for Exec_VxD_Int */
#define GVDA_WORD 0x01u
#define GVDA_DWORD 0x02u
#define GVDA_PARA 0x04u
#define GVDA_PAGE 0x08u
#define GVDA_INSTANCE 0x100u
#define GVDA_ZERO 0x200u
#define GVDA_RECLAIM 0x400u
#define GVDA_INQUIRE 0x800u
static uptr gv86_base, gv86_next, gv86_end;
static int gv86_closed;             /* initialisation is over: no more blocks */
static u32 temp_off;                /* offset of the temporary block, 0 if none */

static u32 gv86_align(u32 flags)
{
    if (flags & GVDA_PAGE)
        return 4096;
    if (flags & GVDA_PARA)
        return 16;
    if (flags & GVDA_DWORD)
        return 4;
    if (flags & GVDA_WORD)
        return 2;
    return 16;                      /* none asked: a paragraph (our choice) */
}

static u32 c_alloc_global_v86(u32 n, u32 flags)
{
    u32 al = gv86_align(flags);
    uptr a = (gv86_next + al - 1) & ~(uptr)(al - 1);
    if (flags & GVDA_INQUIRE)       /* the largest block now; nothing taken */
        return gv86_closed || temp_off || !gv86_end || a >= gv86_end ? 0 : gv86_end - a;
    if (gv86_closed) {              /* only during initialisation */
        kprintf("vmm: _Allocate_Global_V86_Data_Area after initialisation\n");
        return 0;
    }
    if (temp_off) {                 /* documented: not while a temporary block exists */
        kprintf("vmm: _Allocate_Global_V86_Data_Area while a temporary block is allocated\n");
        return 0;
    }
    if (!n || !gv86_end || a + n > gv86_end || a + n < a) {
        kprintf("vmm: _Allocate_Global_V86_Data_Area: %u bytes (flags %x) not available, %u left\n",
                n, flags, gv86_end > a ? (u32)(gv86_end - a) : 0);
        return 0;
    }
    for (uptr z = gv86_next; z < a; z++)    /* the alignment gap stays zero */
        poke8(z, 0);
    gv86_next = a + n;
    if (flags & GVDA_ZERO)
        for (u32 i = 0; i < n; i++)
            poke8(a + i, 0);
    if (flags & GVDA_INSTANCE)      /* each VM its own copy (_AddInstanceItem) */
        vm_add_instance(a, n);
    /* GVDAReclaim (page aligned blocks: unmap their pages) is not done:
     * the pages stay mapped; HighSysCritOK and ForceLow change nothing,
     * as there is only low memory here */
    if (vmm_trace)
        kprintf("vmm: global V86 data %u bytes (flags %x) at %x:%x, %u used\n", n, flags,
                (u32)(a >> 4), (u32)(a & 15), (u32)(gv86_next - gv86_base));
    return a;
}

/* For the kernel: n bytes of global V86 data (0 if there is no room) */
uptr vmm_global_v86(u32 n) { return c_alloc_global_v86(n, 0); }

/* The end of initialisation: what was taken stays resident; the loader
 * reads the length back from its boot information (v86_entry). */
INIT void vmm_gv86_close(void)
{
    u32 used = gv86_end ? (u32)(gv86_next - gv86_base) : 0;
    gv86_closed = 1;
    if (boot_src && boot.gv86_len) {
        poke16((uptr)&boot_src->gv86_len, (u16)used);
        kprintf("vmm: global V86 data: %u of %u bytes used\n", used, boot.gv86_len);
    }
}

/* _Allocate_Temp_V86_Data_Area(bytes, flags): one block at a time, from
 * Sys_Critical_Init until Init_Complete has gone to every device and only
 * for static VxDs (our choice of window). Flag 1 (TVDANeedTilInitComplete)
 * changes nothing here, since every block is gone after init anyway. The
 * address is linear in VM 1, which is current during init. */
static u32 c_alloc_temp_v86(u32 n, u32 flags)
{
    (void)flags;
    if (temp_off || !n || n > TEMP_MAX || !boot.temp_seg || !boot_io ||
        init_state >= 0x40000000u || (in_dyn_init && !ios_init)) {
        kprintf("vmm: _Allocate_Temp_V86_Data_Area(%u) refused\n", n);
        return 0;
    }
    temp_off = (TEMP_BUF - n) & ~15u;
    uptr a = ((uptr)boot.temp_seg << 4) + temp_off;
    for (u32 i = 0; i < n; i++)
        poke8(a + i, 0);
    return a;
}

static u32 c_free_temp_v86(void)
{
    if (!temp_off)
        return 0;
    temp_off = 0;
    return 1;
}

/* _GetPhysPageInfo(page, count, flags): 2 if every page is RAM that the
 * frame allocator knows (conventional memory or above 1 MiB), 0 if none
 * is, 1 otherwise. ROM, adapter and device ranges do not count (our
 * choice). The flags must be 0; others are treated as 0. */
static u32 c_phys_info(u32 page, u32 n, u32 flags)
{
    (void)flags;
    u32 conv = boot.conv_kb / 4, top = mm_top_frame(), have = 0;
    for (u32 i = 0; i < n; i++) {
        u32 p = page + i;
        if (p < page)
            break;                  /* past 4 GiB */
        have += p < conv || (p >= 0x100 && p < top && mm_frame_is_ram(p));
    }
    return !n || have == n ? 2 : have ? 1 : 0;
}

/* Paths: W98RW.COM's directory stands in for the Windows directory. */
static char exec_path[128], config_dir[128];
static u32 exec_dir_len;

static INIT void init_paths(void)
{
    u32 dir = exec_dir_len = boot_path(exec_path, sizeof exec_path);
    memcpy(config_dir, exec_path, dir);
    config_dir[dir] = 0;
}

/* Get_Exec_Path: EDX = full path of the VMM file, ECX = length of its directory part */
static void s_exec_path(struct sregs *f) { f->edx = (u32)exec_path; f->ecx = exec_dir_len; }
static void s_config_dir(struct sregs *f) { f->edx = (u32)config_dir; }
static void s_system_time(struct sregs *f) { f->eax = vtd_ms(); }

/* Get_Environment_String: ESI = name -> EDX = value (CF if none); the
 * loader's DOS environment. A W98RW_ name that is not there is looked up
 * in the registry's win98rw settings (registry_setting, docs/SETTINGS.md). */
const char *vmm_getenv(const char *name)
{
    static char val[256];
    uptr env = (uptr)peek16(((uptr)boot.rm_cs << 4) + 0x2C) << 4;
    if (!name)
        return NULL;
    int setting = (name[0] | 0x20) == 'w' && name[1] == '9' && name[2] == '8' && (name[3] | 0x20) == 'r' &&
                  (name[4] | 0x20) == 'w' && name[5] == '_';
    for (uptr e = env; env && peek8(e) && e < env + 0x8000;) {
        u32 k = 0;
        while (name[k] && (peek8(e + k) & 0xDF) == ((u8)name[k] & 0xDF))
            k++;
        if (!name[k] && peek8(e + k) == '=') {
            u32 n = 0;
            for (uptr v = e + k + 1; peek8(v) && n < sizeof val - 1; v++)
                val[n++] = (char)peek8(v);
            val[n] = 0;
            return val;
        }
        while (peek8(e))
            e++;
        e++;
    }
    return setting ? registry_setting(name + 6, val, sizeof val) : NULL;
}

static void s_env_string(struct sregs *f)
{
    const char *v = vmm_getenv((const char *)f->esi);
    SETF(f, EFL_CF, !v);
    if (v)
        f->edx = (u32)v;
}

/* Exec_VxD_Int: push int number ; VMMCall Exec_VxD_Int. Runs a software
 * interrupt in the current VM with the VxD's registers; for INT 21h the
 * flat pointers of the usual file functions are copied through a buffer
 * in V86 memory: the loader's while VxDs initialise, later that of the
 * DPMI host for the protected-mode client the VxD runs for (VIWD.VXD
 * reads its message file when its Win16 driver asks for the names of the
 * devices). Later in a V86 client there is none. */
#define XB_STR1 0x0000
#define XB_STR2 0x0100
#define XB_DATA 0x0200
#define XB_PRIV 0x1000u             /* the DPMI host's buffer (dpmi21.c XB) */

static void copy_in(uptr dst, const u8 *src, u32 n) { for (u32 i = 0; i < n; i++) poke8(dst + i, src[i]); }
static void copy_out(u8 *dst, uptr src, u32 n) { for (u32 i = 0; i < n; i++) dst[i] = peek8(src + i); }
static void str_in(uptr dst, const char *s)
{
    u32 i = 0;
    for (; s[i] && i < 255; i++)
        poke8(dst + i, (u8)s[i]);
    poke8(dst + i, 0);
}

static void s_exec_vxd_int(struct sregs *f)
{
    u32 vec = *(&f->ret + 1) & 0xFF;
    struct regs *c = client_of(vm_cur), v;
    if (!(c->eflags & EFL_VM) && vec != 0x21) {
        /* no pointers to copy: the registers only */
        if (!pm_v86_frame(&v, c)) {
            kprintf("vmm: Exec_VxD_Int %x: no V86 stack for the protected-mode client\n", vec);
            f->eflags |= EFL_CF;
            return;
        }
        COPY_GP(&v, f);
        if (vmm_trace)
            kprintf("vmm: Exec_VxD_Int %x in: ax=%x bx=%x cx=%x dx=%x si=%x di=%x bp=%x\n",
                    vec, f->eax, f->ebx, f->ecx, f->edx, f->esi, f->edi, f->ebp);
        exec_int_on(&v, (u8)vec);
        f->eax = v.eax; f->ebx = v.ebx; f->ecx = v.ecx; f->edx = v.edx;
        f->esi = v.esi; f->edi = v.edi;
        COPY_FLAGS(f, &v);
        if (vmm_trace)
            kprintf("vmm: Exec_VxD_Int %x (protected-mode client) ax=%x bx=%x cx=%x dx=%x si=%x di=%x -> ax=%x\n",
                    vec, v.eax, f->ebx, f->ecx, f->edx, f->esi, f->edi, f->eax);
        return;
    }
    struct regs *r = c;
    u32 max = (temp_off ? temp_off : TEMP_BUF) - XB_DATA;
    u16 seg = boot.temp_seg;
    int ok = seg && boot_io;
    if (!(c->eflags & EFL_VM)) {
        r = &v;
        ok = pm_v86_frame(&v, c);
        if (ok)
            seg = (u16)v.ss;        /* the buffer is below the stacks */
        max = XB_PRIV - XB_DATA;
    }
    if (!ok) {
        kprintf("vmm: Exec_VxD_Int %x not possible now\n", vec);
        f->eflags |= EFL_CF;
        SET16(f->eax, 1);
        return;
    }
    uptr xb = (uptr)seg << 4;
    u8 fn = (u8)(f->eax >> 8), sub_ = (u8)f->eax;
    if (vec == 0x21 && fn == 0x71)
        fn = sub_;                  /* LFN functions use the same registers */
    u32 rd_len = 0;
    u8 *rd_buf = NULL;
    int x_edx = 0, x_esi = 0, x_edi = 0;
    struct regs save = *r;
    u32 save_ax = f->eax, moved = 0;
    if (vmm_trace && vec == 0x21 && (fn == 0x3D || fn == 0x6C || fn == 0x4E || fn == 0x43))
        kprintf("vmm: Exec_VxD_Int 21/%x '%s'\n", fn, fn == 0x6C ? (const char *)f->esi : (const char *)f->edx);

more:                               /* the next part of a long read or write */
    COPY_GP(r, f);
    r->v86_ds = r->v86_es = seg;
    if (vec == 0x21) {
        switch (fn) {
        case 0x39: case 0x3A: case 0x3B: case 0x3C: case 0x3D: case 0x41:
        case 0x43: case 0x4E: case 0x5A: case 0x5B:
            str_in(xb + XB_STR1, (const char *)f->edx);
            r->edx = XB_STR1; x_edx = 1;
            break;
        case 0x56:                  /* rename DS:DX -> ES:DI */
            str_in(xb + XB_STR1, (const char *)f->edx);
            str_in(xb + XB_STR2, (const char *)f->edi);
            r->edx = XB_STR1; r->edi = XB_STR2; x_edx = x_edi = 1;
            break;
        case 0x6C:                  /* extended open DS:SI */
            str_in(xb + XB_STR1, (const char *)f->esi);
            r->esi = XB_STR1; x_esi = 1;
            break;
        case 0x47:                  /* current directory -> DS:SI */
            r->esi = XB_STR1; x_esi = 1;
            rd_buf = (u8 *)f->esi; rd_len = 64;
            break;
        case 0x3F:                  /* read CX bytes to DS:DX */
        case 0x40:                  /* write CX bytes from DS:DX */
            r->ecx = (f->ecx & 0xFFFF) - moved;
            if (r->ecx > max)
                r->ecx = max;
            r->edx = XB_DATA; x_edx = 1;
            if (fn == 0x3F)
                rd_buf = (u8 *)f->edx + moved;
            else
                copy_in(xb + XB_DATA, (const u8 *)f->edx + moved, r->ecx);
            break;
        }
    }
    r->cs = nest_seg;
    r->eip = nest_off;
    exec_int_on(r, (u8)vec);
    if (vec == 0x21 && fn == 0x3F && !(r->eflags & EFL_CF))
        rd_len = r->eax & 0xFFFF;
    if (rd_buf && rd_len && !(r->eflags & EFL_CF))
        copy_out(rd_buf, xb + (fn == 0x47 ? XB_STR1 : XB_DATA), rd_len);
    if (vec == 0x21 && (fn == 0x3F || fn == 0x40)) {
        u32 n = r->eax & 0xFFFF;
        if (!(r->eflags & EFL_CF)) {
            moved += n;
            if (n == max && moved < (f->ecx & 0xFFFF))
                goto more;
            SET16(r->eax, moved);
        }
        r->ecx = f->ecx;
    }
    f->eax = r->eax; f->ebx = r->ebx; f->ecx = r->ecx;
    if (!x_edx) f->edx = r->edx;
    if (!x_esi) f->esi = r->esi;
    if (!x_edi) f->edi = r->edi;
    COPY_FLAGS(f, r);
    if (vmm_trace)
        kprintf("vmm: Exec_VxD_Int %x ax=%x -> ax=%x cf=%u\n", vec, save_ax, f->eax, f->eflags & 1);
    *r = save;
}

/* _ExecVxDIntMustComplete: the same in a must-complete section */
static void s_exec_vxd_int_must(struct sregs *f)
{
    vmm_enter_must();
    s_exec_vxd_int(f);
    vmm_leave_must();
}

/* The monitor's EDID from the video BIOS (VBE/DDC, INT 10h AX=4F15h) at
 * boot, through the loader's buffer. The BIOS is asked for the block only
 * when it says that it has the service. 1 if it gave one. */
INIT int vmm_bios_edid(u8 *edid)
{
    struct regs *r = v86_client("INT 10h");
    if (!r || !boot.temp_seg || !boot_io)
        return 0;
    struct regs save = *r;
    u8 *xb = (u8 *)((uptr)boot.temp_seg << 4);
    int ok = 1;
    memset(xb, 0, 128);
    for (u32 bl = 0; bl < 2 && ok; bl++) {
        r->eax = 0x4F15;
        r->ebx = bl;                /* 0 capabilities, 1 read the block */
        r->ecx = r->edx = 0;        /* the first controller, block 0 */
        r->edi = 0;
        r->v86_es = bl ? boot.temp_seg : 0;
        r->v86_ds = boot.temp_seg;
        r->cs = nest_seg;
        r->eip = nest_off;
        if (!vmm_v86_int(r, 0x10)) {
            v86_reflect(r, 0x10);
            resume_exec();
        }
        ok = (r->eax & 0xFFFF) == 0x004F;
    }
    *r = save;
    if (ok)
        memcpy(edid, xb, 128);
    return ok;
}

/* INT 21h in VM 1 with the given registers, DS = ds and ES = the
 * loader's buffer; the registers back (ES in *es). CF -> 1, -1 if DOS
 * cannot be called now. */
static INIT int dos_raw(u32 *eax, u32 *ebx, u32 *ecx, u32 *edx, u16 ds, u16 *es)
{
    struct regs *r = v86_client("INT 21h");
    if (!r || !boot.temp_seg || !boot_io)
        return -1;
    struct regs save = *r;
    r->eax = *eax; r->ebx = *ebx; r->ecx = *ecx; r->edx = *edx;
    r->v86_ds = ds;
    r->v86_es = boot.temp_seg;
    r->cs = nest_seg;
    r->eip = nest_off;
    if (!vmm_v86_int(r, 0x21)) {
        v86_reflect(r, 0x21);
        resume_exec();
    }
    *eax = r->eax; *ebx = r->ebx; *ecx = r->ecx; *edx = r->edx;
    if (es)
        *es = (u16)r->v86_es;
    int cf = (r->eflags & EFL_CF) != 0;
    *r = save;
    return cf;
}

/* DOS find first/next with the DTA in the loader's buffer for the time
 * of the search (the loader's own DTA is put back). */
INIT u32 vmm_list_files(const char *pattern, char (*names)[13], u32 max)
{
    u16 seg = boot.temp_seg, old_seg = 0;
    uptr xb = (uptr)seg << 4;
    u32 ax = 0x2F00, bx = 0, cx = 0, dx = 0, n = 0;
    if (!boot_io || !seg || dos_raw(&ax, &bx, &cx, &dx, seg, &old_seg) < 0)
        return 0;
    u32 old_off = bx & 0xFFFF;
    ax = 0x1A00; dx = XB_DATA;
    dos_raw(&ax, &bx, &cx, &dx, seg, NULL);
    str_in(xb + XB_STR1, pattern);
    ax = 0x4E00; cx = 0; dx = XB_STR1;
    int e = dos_raw(&ax, &bx, &cx, &dx, seg, NULL);
    while (!e && n < max) {
        const char *nm = (const char *)P2V(xb + XB_DATA + 0x1E);
        u32 k = 0;
        for (; k < 12 && nm[k]; k++)
            names[n][k] = nm[k];
        names[n++][k] = 0;
        ax = 0x4F00;
        e = dos_raw(&ax, &bx, &cx, &dx, seg, NULL);
    }
    ax = 0x1A00; dx = old_off;
    dos_raw(&ax, &bx, &cx, &dx, old_seg, NULL);
    return n;
}

/* _BuildDescriptorDWORDs(base, limit, type, size, flags) -> EDX:EAX.
 * Without BDDExplicitDPL the DPL is the protected-mode applications'
 * privilege level (ring 3 here), whatever the type byte says. */
#define BDDExplicitDPL 1
static u64 c_build_desc(u32 base, u32 limit, u32 type, u32 size, u32 flags)
{
    if (!(flags & BDDExplicitDPL))
        type |= 0x60;
    return seg_desc(base, limit, (u8)type, (u8)((size >> 4) & 0xF));
}

/* A present DPL 3 code/data descriptor onto the system arena: its pages
 * are opened to ring 3 (mm_user_range) */
static void desc_user(u64 d)
{
    u32 hi = (u32)(d >> 32), lo = (u32)d;
    if ((hi & 0xF000) != 0xF000)    /* present, DPL 3, code/data */
        return;
    u32 base = (lo >> 16) | (hi & 0xFF) << 16 | (hi & 0xFF000000u);
    u32 limit = (lo & 0xFFFF) | (hi & 0xF0000);
    if (hi & 0x800000)
        limit = limit << 12 | 0xFFF;
    if ((hi & 0xC00) == 0x400)      /* expand-down data: skip */
        return;
    if (base < KBASE && (u64)base + limit >= KBASE) {
        vmm_open_to_ring3();        /* a flat selector: the VxDs' memory, as on Windows 98 */
        return;
    }
    mm_user_range(base, limit + 1 ? limit + 1 : 0xFFFFFFFFu);
}

/* _Allocate_GDT_Selector(high dword, low dword, flags) -> EAX selector,
 * EDX = GDT limit << 16 (no GDT alias selector); 0 if none left. */
static u64 c_alloc_gdt(u32 hi, u32 lo, u32 flags)
{
    (void)flags;
    u16 sel = gdt_alloc((u64)hi << 32 | lo);
    if (sel)
        desc_user((u64)hi << 32 | lo);
    if (vmm_trace)
        kprintf("vmm: _Allocate_GDT_Selector(%x:%x, %x) -> %x\n", hi, lo, flags, sel);
    return sel ? ((u64)(64 * 8 - 1) << 48) | sel : 0;
}

static u32 c_free_gdt(u32 sel, u32 flags) { (void)flags; return (u32)gdt_free((u16)sel); }

/* _Allocate_LDT_Selector(VM, high dword, low dword, count, flags) -> EAX
 * first selector, EDX = LDT selector | LDT size in selectors << 16 */
#define ALDTSpecSel 1
static u64 c_alloc_ldt(u32 vm, u32 hi, u32 lo, u32 count, u32 flags)
{
    (void)vm;
    u16 sel = dpmi_vxd_ldt_alloc((u64)hi << 32 | lo, count, flags & ALDTSpecSel);
    if (sel)
        desc_user((u64)hi << 32 | lo);
    u32 n = 0;
    u16 alias = sel ? dpmi_ldt_alias(&n) : 0;
    if (vmm_trace)
        kprintf("vmm: _Allocate_LDT_Selector(%x:%x, %u, %x) -> %x\n", hi, lo, count, flags, sel);
    return sel ? ((u64)(n << 16 | alias) << 32) | sel : 0;
}

static u32 c_free_ldt(u32 vm, u32 sel, u32 flags) { (void)vm; (void)flags; return (u32)dpmi_ldt_free((u16)sel); }

/* _GetDescriptor(sel, VM, flags) -> EDX:EAX, 0 if invalid */
static u64 c_get_desc(u32 sel, u32 vm, u32 flags)
{
    (void)vm; (void)flags;
    u64 d = 0;
    return dpmi_vxd_desc((u16)sel, &d, 0) ? d : 0;
}

/* _SetDescriptor(sel, VM, high dword, low dword, flags) -> nonzero */
static u32 c_set_desc(u32 sel, u32 vm, u32 hi, u32 lo, u32 flags)
{
    (void)vm; (void)flags;
    u64 d = (u64)hi << 32 | lo;
    if (vmm_trace)
        kprintf("vmm: _SetDescriptor(%x, %x:%x)\n", sel, hi, lo);
    int ok = dpmi_vxd_desc((u16)sel, &d, 1);
    if (ok)
        desc_user((u64)hi << 32 | lo);
    return (u32)ok;
}

static u32 c_lstrlen(const char *s) { return s ? strlen(s) : 0; }

/* _lstrcpyn(dst, src, n): at most n - 1 characters and a zero */
static char *c_lstrcpyn(char *d, const char *s, u32 n)
{
    if (!d || !n)
        return d;
    u32 i = 0;
    for (; s && s[i] && i + 1 < n; i++)
        d[i] = s[i];
    d[i] = 0;
    return d;
}

static u32 c_sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, 0x10000, fmt, ap);
    va_end(ap);
    return (u32)n;
}

static u32 c_vsprintf(char *buf, const char *fmt, va_list ap) { return (u32)vsnprintf(buf, 0x10000, fmt, ap); }

/* _LocalizeSprintf(buf, table, number, ...): a message of the driver's own
 * table (msgmacro.inc of the DDK: the count, the texts, a version, then
 * the offset of each text; the first message is 1), formatted */
struct msg_table { u32 count, texts, version; u16 ofs[]; };
static u32 c_localize_sprintf(char *buf, const struct msg_table *t, u32 n, ...)
{
    buf[0] = 0;
    if (!n || n > t->count)
        return 0;
    va_list ap;
    va_start(ap, n);
    int len = vsnprintf(buf, 0x10000, (const char *)t->texts + t->ofs[n - 1], ap);
    va_end(ap);
    return (u32)len;
}

/* _LocalizeStackSprintf's text (k_localize_stack in vxdcall.asm puts it on
 * the caller's stack) */
char localize_buf[512];
u32 localize_text(const struct msg_table *t, u32 n, va_list ap);
u32 __attribute__((used)) localize_text(const struct msg_table *t, u32 n, va_list ap)
{
    memset(localize_buf, 0, sizeof localize_buf);
    if (n && n <= t->count)
        vsnprintf(localize_buf, sizeof localize_buf, (const char *)t->texts + t->ofs[n - 1], ap);
    return strlen(localize_buf);
}

/* ----------------------------------------- loading VxDs at run time */

/* INT 21h in VM 1 through Exec_VxD_Int; CF -> nonzero */
static int dos21(u32 *eax, u32 *ebx, u32 *ecx, u32 *edx)
{
    struct { struct sregs s; u32 vec; } x;
    memset(&x, 0, sizeof x);
    x.s.eax = *eax; x.s.ebx = *ebx; x.s.ecx = *ecx; x.s.edx = *edx;
    x.vec = 0x21;
    s_exec_vxd_int(&x.s);
    *eax = x.s.eax; *ebx = x.s.ebx; *ecx = x.s.ecx; *edx = x.s.edx;
    return (x.s.eflags & EFL_CF) != 0;
}

/* Reads a whole file through DOS into frames; *len = its size. On
 * failure 0, and *err (if given) says why: 1 not opened, 2 read error,
 * 3 no memory. */
u32 vmm_load_file(const char *path, u32 *len, u32 *err)
{
    u32 ax = 0x3D00, bx = 0, cx = 0, dx = (u32)path, e = 0;
    *len = 0;
    if (dos21(&ax, &bx, &cx, &dx)) {
        if (err)
            *err = 1;
        return 0;
    }
    u32 h = ax & 0xFFFF;
    ax = 0x4202; bx = h; cx = 0; dx = 0;
    u32 size = dos21(&ax, &bx, &cx, &dx) ? 0 : (dx & 0xFFFF) << 16 | (ax & 0xFFFF);
    u32 phys = size && size < (4u << 20) ? frame_alloc_contig(PAGES(size)) : 0;
    u32 got = 0;
    if (!phys)
        e = size && size < (4u << 20) ? 3 : 2;
    if (phys) {
        ax = 0x4200; bx = h; cx = 0; dx = 0;
        dos21(&ax, &bx, &cx, &dx);
        while (got < size) {
            u32 want = size - got > 0x7000 ? 0x7000 : size - got;
            ax = 0x3F00; bx = h; cx = want; dx = (u32)P2V(phys) + got;
            if (dos21(&ax, &bx, &cx, &dx) || !(ax & 0xFFFF))
                break;
            got += ax & 0xFFFF;
        }
    }
    ax = 0x3E00; bx = h; cx = 0; dx = 0;
    dos21(&ax, &bx, &cx, &dx);
    if (phys && got != size) {
        frame_free_contig(phys, PAGES(size));
        phys = 0;
        e = 2;
    }
    if (err)
        *err = e;
    *len = size;
    return phys;
}

/* Small files at boot, through DOS: the display driver's marker
 * (dispdrv.c). 1 if all of it was written. */
INIT int vmm_write_file(const char *path, const char *data, u32 len)
{
    u32 ax = 0x3C00, bx = 0, cx = 0, dx = (u32)path;
    if (dos21(&ax, &bx, &cx, &dx))
        return 0;
    u32 h = ax & 0xFFFF;
    ax = 0x4000; bx = h; cx = len; dx = (u32)data;
    int ok = !dos21(&ax, &bx, &cx, &dx) && (ax & 0xFFFF) == len;
    ax = 0x3E00; bx = h; cx = 0; dx = 0;
    return !dos21(&ax, &bx, &cx, &dx) && ok;
}

INIT void vmm_delete_file(const char *path)
{
    u32 ax = 0x4100, bx = 0, cx = 0, dx = (u32)path;
    dos21(&ax, &bx, &cx, &dx);
}

INIT u32 vmm_read_file(const char *path, u32 *len) { return vmm_load_file(path, len, NULL); }

static const char *dev_file[MAX_VXDS];
static u8 dev_dyn[MAX_VXDS];        /* 1: dynamic (Sys_Dynamic_Device_Init), 2: VXDLDR's */

static void dev_move(u32 to, u32 from)
{
    devs[to] = devs[from];
    dev_file[to] = dev_file[from];
    dev_dyn[to] = dev_dyn[from];
}

/* A device VXDLDR loaded: reachable for dynalinks, Get_DDB and the
 * System_Control broadcasts from now on. Dynalinks that were made to its
 * id before it was there go to its services now. */
int vmm_add_device(struct ddb *d, const char *file)
{
    if (ndevs >= MAX_VXDS)
        return 0;
    devs[ndevs] = d;
    dev_file[ndevs] = file;
    dev_dyn[ndevs++] = 2;
    for (struct slot *sl = slots; sl; sl = sl->next)
        if (sl->id >> 16 == d->req_device && d->svc_table && (sl->id & 0x7FFF) < d->svc_size)
            sl->addr = ((u32 *)d->svc_table)[sl->id & 0x7FFF];
    if (ddb_listed)
        link_ddbs();
    return 1;
}

void vmm_remove_device(struct ddb *d)
{
    u32 k = 0;
    for (u32 i = 0; i < napi; i++)
        if (api[i].d == d)
            api[i].d = NULL;
    for (u32 i = 0; i < ndevs; i++)
        if (devs[i] != d)
            dev_move(k++, i);
    ndevs = k;
    if (ddb_listed)
        link_ddbs();
}

int vmm_dyn_control(struct ddb *d, u32 msg)
{
    in_dyn_init = msg == 0x1B;
    int ok = control(d, msg, handle(&vms[0]), 0, (u32)"", 0);
    in_dyn_init = 0;
    return ok;
}

int vmm_boot_io(void) { return boot_io; }
const char *vmm_windir(void) { return config_dir; }

/* Reads a VxD file: as given, then in the kernel's directory and its
 * SYSTEM, IOSUBSYS and SYSTEM\IOSUBSYS subdirectories. */
static INIT u32 find_file(const char *name, char *path, u32 cap, u32 *len)
{
    static const char *const sub[] = { "", "SYSTEM\\", "IOSUBSYS\\", "SYSTEM\\IOSUBSYS\\" };
    str_add(path, 0, cap, name);
    u32 phys = vmm_read_file(path, len);
    for (u32 k = 0; k < NELEM(sub) && !phys; k++) {
        u32 n = str_add(path, 0, cap, config_dir);
        n = str_add(path, n, cap, sub[k]);
        str_add(path, n, cap, file_base(name));
        phys = vmm_read_file(path, len);
    }
    return phys;
}

/* OpenFile: EDX = a file name without a path, EDI = room for 260 bytes:
 * looked for in the Windows directory, the current one, then those of
 * PATH, and opened for reading: EAX = the DOS handle, the path at EDI.
 * CF: not found, or no DOS to call any more (after Init_Complete). */
static void s_open_file(struct sregs *f)
{
    const char *name = (const char *)f->edx, *path = vmm_getenv("PATH");
    char *to = (char *)f->edi;
    f->eflags |= EFL_CF;
    for (u32 k = 0; boot_io && (k < 2 || (path && *path)); k++) {
        const char *dir = k == 0 ? config_dir : k == 1 ? "" : path;
        u32 n = 0;
        while (dir[n] && (k < 2 || dir[n] != ';') && n < 240) {
            to[n] = dir[n];
            n++;
        }
        if (k > 1)
            path += n + (path[n] == ';');
        if (n && to[n - 1] != '\\' && to[n - 1] != ':')
            to[n++] = '\\';
        for (u32 i = 0; name[i] && n < 259; i++)
            to[n++] = name[i];
        to[n] = 0;
        u32 ax = 0x3D00, bx = 0, cx = 0, dx = f->edi;
        if (!dos21(&ax, &bx, &cx, &dx)) {
            f->eax = ax & 0xFFFF;
            f->eflags &= ~EFL_CF;
            return;
        }
    }
}

static INIT void register_more(void)
{
    static u32 pageswap_tab[7];
    static const struct builtin_svc pageswap[] = {
        { 0, svc_version_4 },
        { 6, svc_ok },               /* PageSwap_Test_IO_Valid: no VxD runs in the middle of our paging */
    };
    VMM_BUILTIN(&pageswap_ddb, pageswap_tab, pageswap);
    perf_services();
    vmcpd_services();
    vpowerd_services();
    config_services(creg, reg);     /* profile and registry */
    vmmpage_services(creg, reg);    /* pages, GART, strings, debug (vmmpage.c) */
    if (boot.testmode && !vmmpage_selftest())
        panic("VMM page ownership selftest failed");
    if (boot.testmode && !map_flat_selftest())
        panic("Map_Flat selftest failed");
    vmmev_services(reg);            /* events and time-outs (vmmev.c) */
    vmmfault_services(reg);         /* fault, NMI and page fault handlers */
    vmmv86_services(creg, reg);     /* the V86 address space */
    vmmsched_services(creg, reg);   /* time slices, must-complete sections */
    creg(0x7A, c_build_desc);
    creg(0x76, c_alloc_gdt);
    creg(0x77, c_free_gdt);
    creg(0x78, c_alloc_ldt);
    creg(0x79, c_free_ldt);
    creg(0x7B, c_get_desc);
    creg(0x7C, c_set_desc);
    creg(0x17C, c_lstrlen);
    creg(0x17B, c_lstrcpyn);
    creg(0x158, c_localize_sprintf);
    creg(0x159, k_localize_stack);
    creg(0x174, c_sprintf);
    creg(0x197, c_vsprintf);
    svc_tab[0x8F] = thunk_to(0x1008F, s_exec_vxd_int, regsvc_common4);
    init_paths();
    reg(0x3F, s_system_time);
    reg(0x40, s_system_time);       /* Get_VM_Exec_Time */
    reg(0xCF, s_system_time);       /* Get_Last_Updated_System_Time */
    reg(0xD0, s_system_time);       /* Get_Last_Updated_VM_Exec_Time */
    /* No preemption of a VxD by another thread in this kernel. */
    creg(0x1A1, c_preemptable);    /* _Begin_Preemptable_Code */
    creg(0x1A2, c_preemptable);    /* _End_Preemptable_Code */
    creg(0x1B9, c_preemptable); /* Run_Preemptable_Events */
    creg(0x1A7, c_heap_alloc);      /* HeapAllocateEx (like _HeapAllocate) */
    creg(0x1A8, c_heap_realloc);
    creg(0x1A9, c_heap_size);
    creg(0x1AA, c_heap_free);
    reg(0xB5, s_env_string);
    reg(0xB6, s_exec_path);
    reg(0xB7, s_config_dir);
    reg(0x0B, s_alloc_v86_cb);
    reg(0x09, s_install_bp);
    reg(0x0A, s_remove_bp);
    reg(0x0C, s_alloc_pm_cb);
    reg(0x44, s_get_pm_vec);
    reg(0x45, s_set_pm_vec);
    reg(0x90, s_hook_service);
    reg(0x11C, s_unhook_service);
    reg(0xEF, svc_ok);               /* Install_Exception_Handler */
    reg(0x104, svc_ok);              /* Call_When_Thread_Switched: one thread per VM */
    creg(0xFF, c_alloc_tds);        /* _AllocateThreadDataSlot */
    creg(0x100, c_free_tds);
    reg(0x1A, s_enable_ints);
    reg(0x1B, s_disable_ints);
    reg(0x82, s_begin_nest_v86);    /* Begin_Nest_V86_Exec */
    reg(0x83, s_begin_nest);        /* Begin_Nest_Exec */
    reg(0x84, s_exec_int);
    reg(0x85, s_resume_exec);
    reg(0x137, s_resume_exec_must);
    reg(0x13A, s_exec_int_must);
    svc_tab[0x13B] = thunk_to(0x1013B, s_exec_vxd_int_must, regsvc_common4);
    svc_tab[0xF5] = thunk_to(0x100F5, s_debug_flags, regsvc_common4);
    reg(0x4C, s_build_int_frame);
    reg(0xB8, s_open_file);
    reg(0xC7, s_nothing);           /* Debug_Test_Valid_Handle: checks in the debug version only */
    reg(0x95, s_install_mult_io);
    reg(0x117, s_remove_mult_io);
    reg(0x86, s_end_nest);
    reg(0x8D, s_save_client);
    reg(0x8E, s_restore_client);
    reg(0x9B, s_list_create);
    reg(0x9C, s_list_destroy);
    reg(0x9D, s_list_alloc);
    reg(0x9E, s_list_attach);
    reg(0x9F, s_list_attach_tail);
    reg(0xA0, s_list_insert);
    reg(0xA1, s_list_remove);
    reg(0xA2, s_list_dealloc);
    reg(0xA3, s_list_first);
    reg(0xA4, s_list_next);
    reg(0xA5, s_list_remove_first);
    creg(0xA8, c_alloc_global_v86);
    creg(0xA9, c_alloc_temp_v86);
    creg(0xAA, c_free_temp_v86);
    creg(0x15D, c_phys_info);
    reg(0xB9, s_psp_segment);
    reg(0xBB, s_machine_info);
    reg(0xBF, s_fatal_memory);
    reg(0x25, s_create_sem);
    reg(0x26, s_destroy_sem);
    reg(0x27, s_wait_sem);
    reg(0x28, s_signal_sem);
    reg(0x131, s_signal_sem);       /* Signal_Semaphore_No_Switch */
    creg(0x101, c_create_mutex);
    creg(0x102, c_destroy_mutex);
    creg(0x103, c_mutex_owner);
    creg(0x12E, c_enter_mutex);
    creg(0x12F, c_leave_mutex);
    reg(0x34, s_get_slice);
    reg(0x35, s_set_slice);
    reg(0x13F, s_ddb_list);
    reg(0x108, s_cur_thread);
    reg(0x109, s_test_cur_thread);
    reg(0x10A, s_sys_thread);
    reg(0x10B, s_test_sys_thread);
    reg(0x10D, s_initial_thread);
    reg(0x111, s_init_state);
    reg(0x113, s_next_thread);
    reg(0x144, s_system_time_addr);
    reg(0x146, s_get_ddb);
    reg(0x179, s_boot_flags);
    reg(0x0D, s_when_returns);
    reg(0x1E, s_nothing);           /* Adjust_Exec_Priority */
    reg(0x2B, s_suspend);
    reg(0x2C, s_resume);
    reg(0x2D, s_resume);            /* No_Fail_Resume_VM */
    reg(0xEC, s_close_vm);
    reg(0x94, s_sim_io);
    reg(0x130, s_sim_vm_io);
    reg(0x118, s_unhook_v86_int);
    creg(0x157, c_get_context);
    creg(0x132, c_get_context);     /* _ContextSwitch */
    creg(0xFA, c_block_on_id);
    creg(0x127, c_signal_id);
    creg(0x17E, c_get_vxd_name);
    reg(0x13E, s_vxd_locations);
    if (!v86_callback_try(nest_return, &nest_seg, &nest_off))
        panic("vmm: no V86 stub for nested execution");
}

u32 *vmm_status(struct vm *v) { return &cb(v)->status; }
u32 vmm_high_linear(struct vm *v) { return cb(v)->high_linear; }

/* Load the VxDs the loader brought along and run their initialisation. */
/* The static VxDs: those named on the command line (loaded by W98RW.COM)
 * and the device= lines of SYSTEM.INI [386Enh] ("*name" is a device built
 * into VMM32 in Windows, so here into the kernel or not needed). */
struct vxdsrc { u32 phys, size; char name[13]; u8 is_static; };

static INIT u32 add_vxd(struct vxdsrc *src, u32 n, const char *v, const char *from)
{
    const char *bn = file_base(v);
    if (n >= MAX_VXDS)
        return n;
    for (u32 i = 0; i < n; i++)
        if (!cfg_stricmp(src[i].name, bn))
            return n;
    char path[160];
    u32 len = 0, phys = find_file(v, path, sizeof path, &len);
    if (!phys) {
        kprintf("vmm: %s%s not found\n", from, v);
        return n;
    }
    src[n].phys = phys;
    src[n].size = len;
    u32 k = 0;
    for (; k < 12 && bn[k]; k++)
        src[n].name[k] = bn[k];
    src[n].name[k] = 0;
    src[n].is_static = 0;
    kprintf("vmm: %s%s from %s\n", from, v, path);
    return n + 1;
}

/* Windows 98 loads what SYSTEM.INI and the registry's StaticVxD name as
 * static VxDs, also those marked as dynamically loadable. The command
 * line and the mini-VDD stand in for VXDLDR, so their mark counts. */
static INIT u32 add_static(struct vxdsrc *src, u32 n, const char *v, const char *from)
{
    u32 m = add_vxd(src, n, v, from);
    if (m > n)
        src[n].is_static = 1;
    return m;
}

static INIT u32 ini_vxds(struct vxdsrc *src, u32 n)
{
    for (const char *v = config_profile(NULL, "device", NULL); v && n < MAX_VXDS;
         v = config_profile(NULL, "device", v))
        if (*v != '*')
            n = add_static(src, n, v, "device=");
    return n;
}

/* The registry's: StaticVxD of each key under Services\VxD. */
static INIT u32 reg_vxds(struct vxdsrc *src, u32 n)
{
    struct rkey *k = reg_open(reg_predef(HKEY_LOCAL_MACHINE), "System\\CurrentControlSet\\Services\\VxD", 0);
    for (k = k ? k->child : NULL; k && n < MAX_VXDS; k = k->next) {
        const char *v = reg_str(k, "StaticVxD");
        if (v && *v && *v != '*')
            n = add_static(src, n, v, "StaticVxD ");
    }
    return n;
}

INIT void vmm_init(struct regs *init)
{
    static char files[MAX_VXDS][13] INITBSS;
    static struct vxdsrc src[MAX_VXDS] INITBSS;
    u32 n = boot.vxd_count;
    cur_frame = init;
    vmm_trace = boot.testmode || vmm_flag("W98RW_VMMTRACE");
    boot_io = 1;
    build_services();
    register_more();
    vpicd_services();
    vdmad_services();
    configmg_services();
    v86mmgr_services();
    vxdldr_services();
    vdd_services();
    pcivxd_services();
    ios_services();                 /* the kernel's disks as IOS devices */
    ifs_services();                 /* IFSMgr: file system drivers */
    vcache_services();
    vcdfsd_services();
    fatfsd_init();
    isofs_init();
    vxdsys_services();              /* SHELL, VWIN32, VTD, VKD, DDRAW */
    if (boot.gv86_len) {
        gv86_base = gv86_next = ((uptr)boot.gv86_seg << 4) + boot.gv86_off;
        gv86_end = gv86_next + boot.gv86_len;
    }
    if (!vmm_vm_room(&vms[0]))
        panic("not enough memory to start");
    vm_cb_init(&vms[0]);
    vmm_active = 1;
    config_load(config_dir);
    configmg_pci();
    configmg_root_display();
    isapnp_scan();
    for (u32 i = 0; i < n && i < MAX_VXDS; i++) {
        src[i].phys = boot.vxd[i].phys;
        src[i].size = boot.vxd[i].size;
        memcpy(src[i].name, boot.vxd[i].name, 12);
        src[i].name[12] = 0;
    }
    if (n > MAX_VXDS)
        n = MAX_VXDS;
    if (vmm_flag("W98RW_NOVXD"))    /* a start without them, as 98's Safe Mode: one of them may stop it */
        kprintf("vmm: StaticVxD and device= not loaded (W98RW_NOVXD)\n");
    else
        n = ini_vxds(src, reg_vxds(src, n));
    const char *minivdd = dispdrv_begin();  /* the installed display driver's */
    if (minivdd)
        n = add_vxd(src, n, minivdd, "mini-VDD ");
    int want_ntkern = 0;            /* a VxD links to NTKERN's services (ntk.c) */
    for (u32 i = 0; i < n && ndevs < MAX_VXDS; i++) {
        struct vxdsrc b = src[i];
        struct le_image *img = heap_alloc(sizeof *img, 1);
        if (!img || !le_load(P2V(b.phys), b.size, b.name, img)) {
            heap_free(img);
            continue;
        }
        struct ddb *d = (struct ddb *)img->ddb;
        u32 id = d->req_device;
        if (builtin_id(id)) {
            kprintf("vmm: %.8s is built into the kernel, not loaded\n", d->name);
            le_unload(img);
            heap_free(img);
            continue;
        }
        int dynamic = !b.is_static && (img->mflags & 0x38000u) == 0x38000u;
        kprintf("vmm: %.8s version %u.%u, id %x, init order %x, sdk %x%s\n", d->name,
                d->major, d->minor, d->req_device, d->init_order, d->sdk_version,
                dynamic ? ", dynamic" : "");
        if (!dynamic && !vmm_real_init(img, d)) {
            le_unload(img);
            heap_free(img);
            continue;
        }
        if (minivdd && !cfg_stricmp(b.name, file_base(minivdd)))
            mini_img = img;
        want_ntkern |= ntk_links(img);
        st_img[nst_img++] = img;
        u32 k = ndevs++;
        while (k && devs[k - 1]->init_order > d->init_order) {
            dev_move(k, k - 1);
            k--;
        }
        memcpy(files[i], b.name, 13);
        devs[k] = d;
        dev_file[k] = files[i];
        dev_dyn[k] = (u8)dynamic;
    }
    if (want_ntkern)
        ntk_services();
    for (u32 i = 0; i < n; i++)     /* the file images are not needed now */
        for (u32 p = 0; p < PAGES(src[i].size); p++)
            frame_free(src[i].phys + p * 4096);
    u32 sys = handle(&vms[0]);
    static const u32 states[3] = { 0, 0x10000000, 0x20000000 };
    /* Static VxDs get Sys_Critical_Init, Device_Init and Init_Complete,
     * each with the reference data in EDX;
     * dynamic ones (loaded by VXDLDR in Windows) Sys_Dynamic_Device_Init
     * in place of Device_Init. */
    for (u32 msg = 0; msg < 3; msg++) {
        init_state = states[msg];
        u32 k = 0;
        for (u32 i = 0; i < ndevs; i++) {
            /* VCDFSD joins while IOS loads its drivers (vcdfsd.c) */
            u32 m = vmm_is_builtin(devs[i]) ? msg : dev_dyn[i] == 2 ? ~0u : dev_dyn[i] ? (msg == 1 ? 0x1B : ~0u) : msg;
            in_dyn_init = m == 0x1B;
            int ok = m == ~0u || control(devs[i], m, sys, m == 0x1B ? 0 : devs[i]->ref_data, (u32)"", 0);
            in_dyn_init = 0;
            if (ok)
                dev_move(k++, i);
            else
                kprintf("vmm: %.8s failed %s, not loaded\n", devs[i]->name,
                        m == 0 ? "Sys_Critical_Init" : m == 1 ? "Device_Init" :
                        m == 2 ? "Init_Complete" : "Sys_Dynamic_Device_Init");
        }
        ndevs = k;
        if (msg == 1) {
            /* IOS loads its port and value-added drivers (SYSTEM\IOSUBSYS)
             * at its own Device_Init in Windows 98: here once every static
             * device has had its Device_Init */
            ios_init = 1;
            ios_boot();
            ios_init = 0;
        }
    }
    init_state = 0x40000000;        /* SYSSTATE_VXDINITCOMPLETED */
    ifs_boot();                     /* the FSDs mount what IOS found */
    configmg_boot(devs, dev_file, ndevs);
    dispdrv_end(dev_file, ndevs);
    broadcast(3, &vms[0]);          /* Sys_VM_Init */
    temp_off = 0;                   /* the loader's buffer goes back to DOS */
    boot_io = 0;
    kprintf("vmm: %u VxD(s) running, heap %u bytes\n", ndevs, heap_used());
}
