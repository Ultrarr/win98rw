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

#define NSVC (sizeof vmm_svc_name / sizeof vmm_svc_name[0])
#define CB_SIZE 4096u
#define HIGH_LIN_BASE 0xB0000000u
#define VMCB_ID 0x62634D56u         /* 'VMcb' */

struct vmcb {
    u32 status, high_linear, client, vmid, signature;
};

struct ddb {
    u32 next;
    u16 sdk_version, req_device;
    u8 major, minor;
    u16 flags;
    char name[8];
    u32 init_order, control, v86_api, pm_api, v86_csip, pm_csip;
    u32 ref_data, svc_table, svc_size, win32_svc, prev, size, r1, r2, r3;
};

/* PUSHAD + PUSHFD frame of a register service (vxdcall.asm) */
struct sregs {
    u32 edi, esi, ebp, esp, ebx, edx, ecx, eax;
    u32 eflags, handler, id, ret;
};

struct cregs { u32 eax, ebx, ecx, edx, esi, edi, ebp; };
u32 vxd_call(u32 proc, struct cregs *c);
extern char regsvc_common[];

static u8 cbs[MAX_VMS][CB_SIZE] __attribute__((aligned(4096)));
static u32 cb_next = 0x100;         /* first free byte for device CB areas */
static struct regs *cur_frame;      /* the running VM's client registers */
static u32 svc_tab[NSVC];           /* VMM service entry points */
static u8 svc_seen[(NSVC + 7) / 8];

#define MAX_VXDS 32
static struct ddb *devs[MAX_VXDS];
static u32 ndevs;
int vmm_active;

static u32 handle(struct vm *v) { return (u32)cbs[v->id - 1]; }
static struct vmcb *cb(struct vm *v) { return (struct vmcb *)cbs[v->id - 1]; }

static int alive(struct vm *v) { return v->state != VM_FREE && v->state != VM_ZOMBIE; }

static struct vm *vm_of(u32 h)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if (h == (u32)cbs[i] && alive(&vms[i]))
            return &vms[i];
    return NULL;
}

static struct regs *client_of(struct vm *v)
{
    return v == vm_cur ? cur_frame : &v->regs;
}

/* Before control goes to VxD code: every Client_Pointer up to date. */
static void sync_cbs(void)
{
    for (u32 i = 0; i < MAX_VMS; i++)
        if (alive(&vms[i]))
            cb(&vms[i])->client = (u32)&client_of(&vms[i])->edi;
}

void vmm_client_enter(struct regs *r)
{
    cur_frame = r;
}

static u32 call(u32 proc, struct cregs *c)
{
    sync_cbs();
    return vxd_call(proc, c);
}

#define SETF(f, bit, on) ((f)->eflags = (on) ? (f)->eflags | (bit) : (f)->eflags & ~(u32)(bit))
#define EFL_ZF 0x40u

/* ------------------------------------------------------------ thunks */

static u8 *thunk_mem;
static u32 thunk_used, thunk_room;

/* push id ; push handler ; jmp regsvc_common */
static u32 thunk(u32 id, void (*h)(struct sregs *))
{
    if (thunk_used + 15 > thunk_room) {
        thunk_mem = heap_alloc(4096 - 16, 0);
        if (!thunk_mem)
            panic("vmm: out of memory for thunks");
        thunk_used = 0;
        thunk_room = 4096 - 16;
    }
    u8 *t = thunk_mem + thunk_used;
    thunk_used += 15;
    t[0] = 0x68;
    memcpy(t + 1, &id, 4);
    t[5] = 0x68;
    u32 a = (u32)h;
    memcpy(t + 6, &a, 4);
    t[10] = 0xE9;
    u32 rel = (u32)regsvc_common - (u32)(t + 15);
    memcpy(t + 11, &rel, 4);
    return (u32)t;
}

static void svc_unimpl(struct sregs *f)
{
    u32 dev = f->id >> 16, n = f->id & 0x7FFF;
    if (dev == 1 && n < NSVC) {
        if (!(svc_seen[n / 8] & (1u << (n % 8))))
            kprintf("vmm: %s (VMM %x) is not implemented\n", vmm_svc_name[n], n);
        svc_seen[n / 8] |= (u8)(1u << (n % 8));
        if (vmm_svc_name[n][0] == '_')
            f->eax = 0;
    } else {
        kprintf("vmm: device %x service %x is not available\n", dev, n);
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
static void s_cur_vm(struct sregs *f) { f->ebx = handle(vm_cur); }
static void s_test_cur(struct sregs *f) { SETF(f, EFL_ZF, f->ebx == handle(vm_cur)); }
static void s_sys_vm(struct sregs *f) { f->ebx = handle(&vms[0]); }
static void s_test_sys(struct sregs *f) { SETF(f, EFL_ZF, f->ebx == handle(&vms[0])); }
static void s_validate(struct sregs *f) { SETF(f, EFL_CF, !vm_of(f->ebx)); }
static void s_next_vm(struct sregs *f)
{
    struct vm *v = vm_of(f->ebx);
    u32 i = v ? v->id : 0;
    for (u32 k = 0; k < MAX_VMS; k++) {
        struct vm *w = &vms[(i + k) % MAX_VMS];
        if (alive(w)) {
            f->ebx = handle(w);
            return;
        }
    }
}
static void s_focus(struct sregs *f) { f->ebx = handle(vm_focus); }
static void s_reenter(struct sregs *f) { f->ecx = 0; f->eflags |= EFL_ZF; }
static void s_nop(struct sregs *f) { f->eflags &= ~EFL_CF; }
static void s_crit_status(struct sregs *f) { f->ecx = 0; f->eflags &= ~EFL_CF; f->eflags |= EFL_ZF; }

/* ---------------------------------------------- V86 interrupts, client */

struct hook { u32 proc; struct hook *next; };
static struct hook *int_hooks[256];

static void s_hook_v86_int(struct sregs *f)
{
    struct hook *h = heap_alloc(sizeof *h, 0);
    if (!h || f->eax > 255) {
        f->eflags |= EFL_CF;
        return;
    }
    h->proc = f->esi;
    h->next = int_hooks[f->eax];
    int_hooks[f->eax] = h;
    f->eflags &= ~EFL_CF;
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

static void push16(struct regs *r, u16 v)
{
    u16 sp = (u16)(r->esp - 2);
    poke16((r->ss << 4) + sp, v);
    r->esp = (r->esp & 0xFFFF0000u) | sp;
}

static u16 pop16(struct regs *r)
{
    u16 sp = (u16)r->esp;
    u16 v = peek16((r->ss << 4) + sp);
    r->esp = (r->esp & 0xFFFF0000u) | (u16)(sp + 2);
    return v;
}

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

static void s_far_call(struct sregs *f)
{
    struct regs *r = v86_client("Simulate_Far_Call");
    if (!r)
        return;
    push16(r, (u16)r->cs);
    push16(r, (u16)r->eip);
    r->cs = f->ecx & 0xFFFF;
    r->eip = f->edx & 0xFFFF;
}

static void s_far_jmp(struct sregs *f)
{
    struct regs *r = v86_client("Simulate_Far_Jmp");
    if (r) {
        r->cs = f->ecx & 0xFFFF;
        r->eip = f->edx & 0xFFFF;
    }
}

static void s_far_ret_n(struct sregs *f, u32 n)
{
    struct regs *r = v86_client("Simulate_Far_Ret");
    if (!r)
        return;
    r->eip = pop16(r);
    r->cs = pop16(r);
    r->esp = (r->esp & 0xFFFF0000u) | (u16)(r->esp + n);
    (void)f;
}
static void s_far_ret(struct sregs *f) { s_far_ret_n(f, 0); }
static void s_far_ret_nn(struct sregs *f) { s_far_ret_n(f, f->eax); }

static void s_push(struct sregs *f)
{
    struct regs *r = v86_client("Simulate_Push");
    if (r)
        push16(r, (u16)f->eax);
}

static void s_pop(struct sregs *f)
{
    struct regs *r = v86_client("Simulate_Pop");
    if (r)
        f->eax = pop16(r);
}

/* --------------------------------------------------------- I/O traps */

static u32 io_proc[0x400];

static u32 io_call(u16 port, u32 type, u32 val)
{
    struct cregs c = { val, handle(vm_cur), type, port, 0, 0, (u32)&cur_frame->edi };
    call(io_proc[port], &c);
    return c.eax;
}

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
    if (port >= 0x400 || io_proc[port] || v86_port_hooked((u16)port)) {
        kprintf("vmm: Install_IO_Handler: port %x is taken\n", port);
        f->eflags |= EFL_CF;
        return;
    }
    io_proc[port] = f->esi;
    v86_port_hook((u16)port, io_in, io_out);
    f->eflags &= ~EFL_CF;
}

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
    panic("VxD fatal error: %s", f->esi ? (const char *)f->esi : "(no message)");
}

static int control(struct ddb *d, u32 msg, u32 ebx, u32 edx, u32 esi, u32 edi);

/* System_Control: EAX message, EBX VM, ESI/EDI/EDX parameters */
static void s_system_control(struct sregs *f)
{
    int ok = 1;
    for (u32 i = 0; i < ndevs && ok; i++)
        ok = control(devs[i], f->eax, f->ebx, f->edx, f->esi, f->edi);
    SETF(f, EFL_CF, !ok);
}

/* --------------------------------------------- C-style (cdecl) services */

static u32 c_heap_alloc(u32 n, u32 flags) { return (u32)heap_alloc(n, flags & 1); }
static u32 c_heap_free(u32 p, u32 flags) { (void)flags; return (u32)heap_free((void *)p); }
static u32 c_heap_size(u32 p, u32 flags) { (void)flags; return heap_size((void *)p); }
static u32 c_heap_realloc(u32 p, u32 n, u32 flags) { return (u32)heap_realloc((void *)p, n, flags & 1); }

static u32 c_alloc_cb_area(u32 n, u32 flags)
{
    (void)flags;
    u32 off = (cb_next + 3) & ~3u;
    if (!n || off + n > CB_SIZE)
        return 0;
    cb_next = off + n;
    return off;
}

/* _PageAllocate(nPages, pType, VM, AlignMask, minPhys, maxPhys, PhysAddr,
 * flags): EAX = handle, EDX = linear address. All pages are locked and in
 * the shared arena; handle and address are the same. */
static u64 c_page_alloc(u32 n, u32 type, u32 vm, u32 align, u32 minp, u32 maxp, u32 *phys_out, u32 flags)
{
    (void)type; (void)vm;
    u32 phys;
    if (!n)
        return 0;
    if (flags & 6) {                /* PAGEUSEALIGN / PAGECONTIG */
        u32 a = (flags & 2) ? align + 1 : 1;
        u32 lim = (flags & 2) && maxp ? (maxp + 1) * 4096 : 0xFFFFFFFFu;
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
    if (phys_out && (flags & 2))
        *phys_out = phys;
    u32 lin = (u32)P2V(phys);
    u32 *h = heap_alloc(8, 0);
    if (!h) {
        frame_free_contig(phys, n);
        return 0;
    }
    h[0] = lin;
    h[1] = n;
    return (u64)lin << 32 | (u32)h;
}

static u32 c_page_free(u32 hmem, u32 flags)
{
    (void)flags;
    u32 *h = (u32 *)hmem;
    if (heap_size(h) != 8)
        return 0;
    frame_free_contig(V2P(h[0]), h[1]);
    heap_free(h);
    return 1;
}

static u32 c_map_phys(u32 phys, u32 n, u32 flags)
{
    (void)flags;
    if (phys + n > mm_total_frames() * 4096u || phys + n < phys)
        return mm_map_device(phys, n);
    return (u32)P2V(phys);
}

static u32 c_get_free_pages(u32 *lockable, u32 flags)
{
    (void)flags;
    if (lockable)
        *lockable = mm_free_frames();
    return mm_free_frames();
}

/* ------------------------------------------------------------- setup */

static void reg(u32 n, void (*h)(struct sregs *)) { svc_tab[n] = thunk(0x10000 | n, h); }
static void creg(u32 n, const void *fn) { svc_tab[n] = (u32)fn; }

static void build_services(void)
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
    reg(0x1F, s_nop);               /* Begin_Critical_Section: one CPU, ring 0 runs with IF=0 */
    reg(0x20, s_nop);               /* End_Critical_Section */
    reg(0x29, s_crit_status);
    reg(0x30, s_focus);
    reg(0x3B, s_next_vm);
    reg(0x41, s_hook_v86_int);
    reg(0x42, s_get_v86_vec);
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
    creg(0x6C, c_map_phys);
    creg(0xA7, c_alloc_cb_area);
    reg(0x93, s_system_control);
    reg(0x96, s_install_io);
    reg(0xBE, s_fatal);
    reg(0xC2, s_debug_str);
    reg(0xC3, s_debug_chr);
}

/* ------------------------------------------------------ dynamic links */

struct slot { u32 id, addr; struct slot *next; };
static struct slot *slots;

static struct ddb *dev_by_id(u32 id)
{
    for (u32 i = 0; i < ndevs; i++)
        if (devs[i]->req_device == id)
            return devs[i];
    return NULL;
}

/* Address of the dword holding device service `id`'s entry point. */
static u32 *service_slot(u32 id)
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

/* INT 20h from ring 0: patch it into CALL/JMP [slot] and run that. */
void vmm_int20(struct regs *r)
{
    uptr at = r->eip - 2;
    u32 id = peek32(r->eip);
    if (at < KBASE || peek8(at) != 0xCD || peek8(at + 1) != 0x20)
        panic("vmm: INT 20h at %p is not a dynalink", at);
    u32 *slot = service_slot(id);
    poke8(at, 0xFF);
    poke8(at + 1, (id & 0x8000) ? 0x25 : 0x15);
    poke32(at + 2, (u32)slot);
    r->eip = at;
}

/* ------------------------------------------------- control, V86 API */

static int control(struct ddb *d, u32 msg, u32 ebx, u32 edx, u32 esi, u32 edi)
{
    if (!d->control)
        return 1;
    struct cregs c = { msg, ebx, 0, edx, esi, edi, (u32)&client_of(vm_of(ebx) ? vm_of(ebx) : vm_cur)->edi };
    return !(call(d->control, &c) & EFL_CF);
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
        call(api[i].d->v86_api, &c);
        break;
    }
    v86_retf(r);
}

/* INT 2Fh AX=1684h, BX = device id: ES:DI = the device's V86 API entry
 * point, or 0:0. */
int vmm_int2f(struct regs *r)
{
    if ((u16)r->eax != 0x1684 || !vmm_active)
        return 0;
    struct ddb *d = dev_by_id(r->ebx & 0xFFFF);
    u16 seg = 0, off = 0;
    if (d && d->v86_api) {
        u32 i = 0;
        while (i < napi && api[i].d != d)
            i++;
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
    r->v86_es = seg;
    r->edi = (r->edi & 0xFFFF0000u) | off;
    v86_iret(r);
    return 1;
}

/* -------------------------------------------------------------- VMs */

static void vm_cb_init(struct vm *v)
{
    struct vmcb *c = cb(v);
    memset(c, 0, CB_SIZE);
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
    broadcast(7, v);                /* Create_VM */
    broadcast(8, v);                /* VM_Critical_Init */
    broadcast(9, v);                /* VM_Init */
}

void vmm_vm_destroyed(struct vm *v)
{
    if (!vmm_active)
        return;
    broadcast(11, v);               /* VM_Not_Executeable */
    broadcast(12, v);               /* Destroy_VM */
    mm_map_pt(cb(v)->high_linear, 0);
}

u32 vmm_high_linear(struct vm *v) { return cb(v)->high_linear; }

/* Load the VxDs the loader brought along and run their initialisation. */
void vmm_init(struct regs *init)
{
    static struct le_image img[MAX_VXDS];
    u32 n = boot.vxd_count;
    cur_frame = init;
    if (!n)
        return;
    build_services();
    vm_cb_init(&vms[0]);
    vmm_active = 1;
    for (u32 i = 0; i < n && ndevs < MAX_VXDS; i++) {
        struct bootvxd b = boot.vxd[i];
        b.name[12] = 0;
        if (!le_load(P2V(b.phys), b.size, b.name, &img[ndevs]))
            continue;
        struct ddb *d = (struct ddb *)img[ndevs].ddb;
        kprintf("vmm: %.8s version %u.%u, id %x, init order %x, sdk %x\n", d->name,
                d->major, d->minor, d->req_device, d->init_order, d->sdk_version);
        u32 k = ndevs++;
        while (k && devs[k - 1]->init_order > d->init_order) {
            devs[k] = devs[k - 1];
            k--;
        }
        devs[k] = d;
    }
    for (u32 i = 0; i < n; i++)     /* the file images are not needed now */
        for (u32 p = 0; p < (boot.vxd[i].size + 4095) / 4096; p++)
            frame_free(boot.vxd[i].phys + p * 4096);
    u32 sys = handle(&vms[0]);
    for (u32 msg = 0; msg < 3; msg++) {
        u32 k = 0;
        for (u32 i = 0; i < ndevs; i++) {
            if (control(devs[i], msg, sys, 0, (u32)"", 0))
                devs[k++] = devs[i];
            else
                kprintf("vmm: %.8s failed %s, not loaded\n", devs[i]->name,
                        msg == 0 ? "Sys_Critical_Init" : msg == 1 ? "Device_Init" : "Init_Complete");
        }
        ndevs = k;
    }
    broadcast(3, &vms[0]);          /* Sys_VM_Init */
    kprintf("vmm: %u VxD(s) running, heap %u bytes\n", ndevs, heap_used());
}
