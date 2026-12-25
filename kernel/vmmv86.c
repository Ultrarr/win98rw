/* SPDX-License-Identifier: GPL-2.0-or-later
 * V86 address space for VxDs: which pages of the first 1088 KiB belong to
 * a device (_Assign_Device_V86_Pages), memory mapped into a VM there
 * (_MapIntoV86, _PhysIntoV86), and pages a VxD fills in when they are
 * touched (Hook_V86_Page, _ModifyPageBits).
 * Specification: docs/cleanroom/vxd-services.md, section 24.
 *
 * A VM's page table for 0-4 MiB (struct vm, pt) serves its V86 addresses
 * and its High_Linear alias alike. Video memory (A0h-BFh) is the kernel's
 * (vm.c, vvga.c): it is hooked and assigned from the start, and mapping
 * or trapping it here changes nothing. */
#include "kernel.h"
#include "vmmint.h"

#define NPAGES 0x110u
#define PG_HOOKED 7u
#define P_PRES 1u
#define P_WRITE 2u
#define P_USER 4u

typedef u32 pagebits[(NPAGES + 31) / 32];

static u32 hooks[NPAGES];           /* Hook_V86_Page procedures */
static u32 nhooks;
static pagebits global, local[MAX_VMS];     /* assigned pages */
static pagebits ours[MAX_VMS];      /* page table entries changed here */
static u32 nul_frame;               /* the system nul page, once asked for */
static const u32 nul_handle;        /* its address is _GetNulPageHandle's answer */

static int bit(const pagebits b, u32 p) { return (int)(b[p / 32] >> (p % 32) & 1); }
static void set_bit(pagebits b, u32 p, int on)
{
    b[p / 32] = (b[p / 32] & ~(1u << (p % 32))) | (u32)on << (p % 32);
}

static int is_video(u32 p) { return p >= 0xA0 && p < 0xC0; }

static void set_pte(struct vm *v, u32 page, u32 pte)
{
    ((u32 *)P2V(v->pt))[page] = pte;
    set_bit(ours[v->id - 1], page, 1);
    if (v == vm_cur)
        invlpg(page << 12);
    invlpg(vmm_high_linear(v) + (page << 12));
}

static u32 nul_page(void)
{
    if (!nul_frame)
        nul_frame = frame_alloc();
    return nul_frame;
}

u32 vmmv86_nul_frame(u32 handle) { return handle == (u32)&nul_handle ? nul_page() : 0; }

/* The VM whose V86 address space lin is in, itself or through High_Linear,
 * and the page there; NULL for any other address */
struct vm *vmmv86_owner(uptr lin, u32 *page)
{
    u32 k = (lin - vmm_high_linear(&vms[0])) >> 22;
    struct vm *v = lin < NPAGES << 12 ? vm_cur : k < MAX_VMS && vm_alive(&vms[k]) ? &vms[k] : NULL;
    u32 p = (lin & 0x3FFFFFu) >> 12;
    if (!v || p >= NPAGES)
        return NULL;
    *page = p;
    return v;
}

/* cpu.c: a page fault at lin, from any mode. 1 if a hook procedure of the
 * page mapped something there. */
int vmmv86_fault(uptr lin)
{
    u32 page;
    struct vm *v = nhooks ? vmmv86_owner(lin, &page) : NULL;
    if (!v || !hooks[page] || (((u32 *)P2V(v->pt))[page] & P_PRES))
        return 0;
    struct cregs c = { page, vmm_handle(v), 0, 0, 0, 0, 0 };
    vmm_call(hooks[page], &c);
    if (!(((u32 *)P2V(v->pt))[page] & P_PRES)) {
        /* it must map the page (our choice for one that does not) */
        u32 f = nul_page();
        kprintf("vmm: the hook of V86 page %x left it empty: the nul page goes there\n", page);
        if (!f)
            return 0;
        set_pte(v, page, f | P_PRES | P_WRITE | P_USER);
    }
    return 1;
}

/* Hook_V86_Page: EAX = page, ESI = procedure */
static void s_hook_page(struct sregs *f)
{
    u32 p = f->eax;
    if (p < 0xA0 || p > 0xFF || is_video(p) || hooks[p] || !f->esi) {
        f->eflags |= EFL_CF;
        return;
    }
    hooks[p] = f->esi;
    nhooks++;
    f->eflags &= ~EFL_CF;
}

/* Unhook_V86_Page: the same registers; the page gets the nul page in
 * every VM */
static void s_unhook_page(struct sregs *f)
{
    u32 p = f->eax;
    if (p >= NPAGES || !hooks[p] || hooks[p] != f->esi) {
        f->eflags |= EFL_CF;
        return;
    }
    hooks[p] = 0;
    nhooks--;
    u32 nul = nul_page();
    for (u32 i = 0; i < MAX_VMS && nul; i++)
        if (vm_alive(&vms[i]))
            set_pte(&vms[i], p, nul | P_PRES | P_WRITE | P_USER);
    f->eflags &= ~EFL_CF;
}

static int range_ok(u32 page, u32 n, u32 first)
{
    return n && page >= first && page < NPAGES && n <= NPAGES - page;
}

/* _MapIntoV86(hMem, VM, page, nPages, PageOff, flags) */
static u32 c_map_into(u32 h, u32 vm, u32 page, u32 n, u32 off, u32 flags)
{
    struct vm *v = vmm_vm_of(vm);
    u32 nul = vmmv86_nul_frame(h), size = nul ? 0 : vmm_page_count(h);
    (void)flags;
    if (!v || !range_ok(page, n, 0x10) || (!nul && (off > size || n > size - off)))
        return 0;
    for (u32 i = 0; i < n && !nul; i++)     /* all or nothing */
        if (mm_lin_to_phys(h + (off + i) * 4096) == ~0u)
            return 0;
    for (u32 i = 0; i < n; i++)
        if (!is_video(page + i))
            set_pte(v, page + i, (nul ? nul : mm_lin_to_phys(h + (off + i) * 4096) & ~0xFFFu) | P_PRES | P_WRITE | P_USER);
    if (vmm_trace)
        kprintf("vmm: _MapIntoV86(%x + %x, VM %u, page %x, %u)\n", h, off, v->id, page, n);
    return 1;
}

/* _PhysIntoV86(PhysPage, VM, page, nPages, flags) */
static u32 c_phys_into(u32 phys, u32 vm, u32 page, u32 n, u32 flags)
{
    struct vm *v = vmm_vm_of(vm);
    (void)flags;
    if (!v || !range_ok(page, n, 0x10) || phys + n > 0x100000u)
        return 0;
    for (u32 i = 0; i < n; i++)
        if (!is_video(page + i))
            set_pte(v, page + i, (phys + i) << 12 | P_PRES | P_WRITE | P_USER);
    return 1;
}

/* _ModifyPageBits(VM, page, nPages, AND, OR, type, flags) */
static u32 c_modify_bits(u32 vm, u32 page, u32 n, u32 and, u32 or, u32 type, u32 flags)
{
    struct vm *v = vmm_vm_of(vm);
    (void)flags;
    if (!v || !range_ok(page, n, 0) || ~and & ~(P_PRES | P_WRITE | P_USER) || or & ~(P_PRES | P_WRITE | P_USER))
        return 0;
    if (!(and & P_PRES))
        for (u32 i = 0; i < n; i++)
            if (type != PG_HOOKED || (!hooks[page + i] && !is_video(page + i)))
                return 0;
    for (u32 i = 0; i < n; i++) {
        u32 pte = ((u32 *)P2V(v->pt))[page + i];
        if (is_video(page + i))
            continue;
        if (!(and & P_PRES))
            set_pte(v, page + i, 0);
        else if (pte & P_PRES)
            set_pte(v, page + i, (pte & and) | (or & P_WRITE));
    }
    return 1;
}

static u32 c_nul_handle(void) { return nul_page() ? (u32)&nul_handle : 0; }

/* _Assign_Device_V86_Pages / _DeAssign_Device_V86_Pages(page, nPages, VM
 * or 0, flags) */
static u32 c_assign(u32 page, u32 n, u32 vm, u32 flags)
{
    struct vm *v = vm ? vmm_vm_of(vm) : NULL;
    if ((vm && !v) || flags || !range_ok(page, n, 0))
        return 0;
    for (u32 i = page; i < page + n; i++) {
        if (bit(global, i))
            return 0;
        for (u32 k = 0; k < MAX_VMS; k++)
            if ((!v || v == &vms[k]) && bit(local[k], i))
                return 0;
    }
    for (u32 i = page; i < page + n; i++)
        set_bit(v ? local[v->id - 1] : global, i, 1);
    return 1;
}

static u32 c_deassign(u32 page, u32 n, u32 vm, u32 flags)
{
    struct vm *v = vm ? vmm_vm_of(vm) : NULL;
    if ((vm && !v) || flags || !range_ok(page, n, 0))
        return 0;
    u32 *b = v ? local[v->id - 1] : global;
    for (u32 i = page; i < page + n; i++)
        if (!bit(b, i))
            return 0;
    for (u32 i = page; i < page + n; i++)
        set_bit(b, i, 0);
    return 1;
}

static u32 c_get_array(u32 vm, void *buf, u32 flags)
{
    struct vm *v = vm ? vmm_vm_of(vm) : NULL;
    if ((vm && !v) || flags || !buf)
        return 0;
    memcpy(buf, v ? local[v->id - 1] : global, sizeof(pagebits));
    return 1;
}

/* A new VM's page table is a copy of its parent's (vm.c): what VxDs
 * mapped for the parent does not go along, but hooked pages stay empty
 * until they are touched. */
void vmmv86_vm_created(struct vm *v, const struct vm *parent)
{
    memset(local[v->id - 1], 0, sizeof(pagebits));
    memset(local[v->id - 1], 0xFF, 0xA0 / 8);   /* its own memory */
    memset(ours[v->id - 1], 0, sizeof(pagebits));
    for (u32 p = 0; p < NPAGES; p++)
        if (bit(ours[parent->id - 1], p))
            set_pte(v, p, hooks[p] ? 0 : p << 12 | P_PRES | P_WRITE | P_USER);
}

INIT void vmmv86_services(void (*creg)(u32, const void *), void (*reg)(u32, void (*)(struct sregs *)))
{
    /* What is taken in every VM: video memory, ROMs, the kernel's upper
     * memory and EMS page frame, and the HMA */
    int unused[EMS_UPPER_END];
    ems_pages_unused(unused);
    for (u32 p = 0; p < NPAGES; p++)
        if (is_video(p) || p >= 0x100 || (p >= 0xC0 && !(p < EMS_UPPER_END && unused[p])))
            set_bit(global, p, 1);
    creg(0x5D, c_map_into);         /* _MapIntoV86 */
    creg(0x5E, c_phys_into);        /* _PhysIntoV86 */
    creg(0x60, c_modify_bits);      /* _ModifyPageBits */
    creg(0x6A, c_nul_handle);       /* _GetNulPageHandle */
    creg(0x72, c_assign);           /* _Assign_Device_V86_Pages */
    creg(0x73, c_deassign);         /* _DeAssign_Device_V86_Pages */
    creg(0x74, c_get_array);        /* _Get_Device_V86_Pages_Array */
    reg(0x71, s_hook_page);         /* Hook_V86_Page */
    reg(0x13D, s_unhook_page);      /* Unhook_V86_Page */
}
