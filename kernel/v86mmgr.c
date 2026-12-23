/* SPDX-License-Identifier: GPL-2.0-or-later
 * V86MMGR (device 6), built into the kernel: its version, the API
 * translation buffer that VxDs use to pass data to DOS and the BIOS, and
 * a flat selector for a VM's V86 memory.
 *
 * Written from docs/cleanroom/vxd-services.md (sections 2, 6.2, 18) under
 * docs/CLEANROOM.md. Every VM starts with the same buffer, which W98RW.COM
 * keeps resident below the VMs' private memory (xlat_buf, 2 KiB). That is
 * enough because VxD code is never preempted here: a buffer is used and
 * given back within one service call and its nested V86 execution, and
 * VMs are not switched meanwhile. Each VM has its own buffer state, which
 * Set_Xlat_Buff_State may point elsewhere. The rest of V86MMGR (EMS/XMS
 * limits, page mapping, Xlat_API) is logged as not implemented until a
 * driver needs it. */
#include "kernel.h"
#include "bootinfo.h"
#include "vmmint.h"

struct xlat { u16 seg; u8 set; u32 free, size; };
static struct xlat xs[MAX_VMS];

static struct xlat *state(u32 vmh)
{
    struct vm *v = vmm_vm_of(vmh);
    if (!v)
        return NULL;
    struct xlat *x = &xs[v->id - 1];
    if (!x->set) {
        x->seg = (u16)(boot.xlat_seg + (boot.xlat_off >> 4));
        x->size = x->free = boot.xlat_seg ? boot.xlat_len : 0;
        x->set = 1;
    }
    return x;
}

/* The buffer's bytes in VM vmh's memory, wherever that VM is mapped. */
static u8 *xlat_mem(u32 vmh, const struct xlat *x, u32 off)
{
    return (u8 *)(vmm_high_linear(vmm_vm_of(vmh)) + ((u32)x->seg << 4) + off);
}

static void s_version(struct sregs *f)
{
    f->eax = 0x0400;                /* 4.0: our choice */
    f->eflags &= ~EFL_CF;
}

/* EBX = VM -> EAX = segment, ECX = free bytes, EDX = size */
static void s_get_xlat(struct sregs *f)
{
    struct xlat *x = state(f->ebx);
    if (!x) {
        f->eflags |= EFL_CF;
        return;
    }
    f->eax = x->seg;
    f->ecx = x->free;
    f->edx = x->size;
    f->eflags &= ~EFL_CF;
}

/* Set_Mapping_Info: how many pages of copy buffer (AL at least, AH at
 * most) and of global mapping (BL, BH, CL) a VxD would like to have, said
 * before the VMs are made. No answer. The buffer is W98RW.COM's and as
 * large as it is (our choice); the log tells who wanted more. */
static void s_mapping_info(struct sregs *f)
{
    u32 pages = f->eax & 0xFF;
    if (pages * 4096 > boot.xlat_len)
        kprintf("v86mmgr: a VxD asks for a copy buffer of %u pages, there are %u bytes\n", pages, boot.xlat_len);
}

/* EBX = VM, EAX = segment, ECX = free bytes, EDX = size: taken as given */
static void s_set_xlat(struct sregs *f)
{
    struct xlat *x = state(f->ebx);
    if (!x)
        return;
    x->seg = (u16)f->eax;
    x->free = f->ecx;
    x->size = f->edx;
}

/* Allocate_Buffer: EBX = VM, ECX = bytes, CF on entry = copy them from
 * FS:ESI -> ECX = bytes taken, EDI = segment:offset in the VM. The buffer
 * is a stack. The source is taken as a flat address (our choice: VxDs
 * here run with flat segments and Load_Client_Ptr is not provided). */
static void s_alloc_buf(struct sregs *f)
{
    struct xlat *x = state(f->ebx);
    int copy = f->eflags & EFL_CF;
    if (!x || f->ecx > x->free || x->free > x->size) {
        f->eflags |= EFL_CF;
        return;
    }
    u32 off = x->size - x->free;
    if (copy && f->ecx)
        memcpy(xlat_mem(f->ebx, x, off), (const void *)f->esi, f->ecx);
    x->free -= f->ecx;
    f->edi = (u32)x->seg << 16 | off;
    f->eflags &= ~EFL_CF;
}

/* Free_Buffer: EBX = VM, ECX = what Allocate_Buffer gave, CF on entry =
 * copy the buffer back to FS:ESI first. */
static void s_free_buf(struct sregs *f)
{
    struct xlat *x = state(f->ebx);
    if (!x)
        return;
    u32 n = f->ecx, used = x->size - x->free;
    if (n > used)
        n = used;
    if ((f->eflags & EFL_CF) && n)
        memcpy((void *)f->esi, xlat_mem(f->ebx, x, used - n), n);
    x->free += n;
}

/* Get_VM_Flat_Sel: EBX = VM -> EAX = a selector for its V86 memory (1 MiB
 * + 64 KiB at its high linear address, which stays put while other VMs
 * run). A ring-0 data selector in the GDT, one per VM, made on first use
 * and kept (our choice: Windows gives one in the VM's LDT). CF if EBX is
 * not a VM or the GDT is full. */
static u16 flat_sel[MAX_VMS];
static u32 flat_base[MAX_VMS];

static void s_flat_sel(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    if (!v) {
        f->eflags |= EFL_CF;
        return;
    }
    u32 i = v->id - 1, base = vmm_high_linear(v);
    if (flat_sel[i] && flat_base[i] != base) {
        gdt_free(flat_sel[i]);
        flat_sel[i] = 0;
    }
    if (!flat_sel[i]) {
        u32 lim = (0x110000u >> 12) - 1;    /* pages */
        u64 d = (lim & 0xFFFFu) | (u64)(base & 0xFFFFFFu) << 16 | (u64)0x92 << 40 |
                (u64)((lim >> 16) & 0xF) << 48 | (u64)0xC << 52 | (u64)(base >> 24) << 56;
        flat_sel[i] = gdt_alloc(d);
        flat_base[i] = base;
    }
    f->eax = flat_sel[i];
    SETF(f, EFL_CF, !flat_sel[i]);
}

struct ddb v86mmgr_ddb = { .req_device = 6, .name = "V86MMGR " };

void v86mmgr_services(void)
{
    static u32 tab[0x19];
    static const struct builtin_svc s[] = {
        { 0x00, s_version },
        { 0x04, s_mapping_info },
        { 0x08, s_alloc_buf },
        { 0x09, s_free_buf },
        { 0x0A, s_get_xlat },
        { 0x0B, s_set_xlat },
        { 0x0C, s_flat_sel },
    };
    vmm_builtin(&v86mmgr_ddb, tab, sizeof tab / sizeof tab[0], s, sizeof s / sizeof s[0]);
}
