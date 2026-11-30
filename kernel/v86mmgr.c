/* SPDX-License-Identifier: GPL-2.0-or-later
 * V86MMGR (device 6), built into the kernel: its version and the API
 * translation buffer that VxDs use to pass data to DOS and the BIOS.
 *
 * Written from docs/cleanroom/vxd-services.md (sections 2 and 6.2) under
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

struct ddb v86mmgr_ddb = { .req_device = 6, .name = "V86MMGR " };

void v86mmgr_services(void)
{
    static u32 tab[0x19];
    static const struct builtin_svc s[] = {
        { 0x00, s_version },
        { 0x08, s_alloc_buf },
        { 0x09, s_free_buf },
        { 0x0A, s_get_xlat },
        { 0x0B, s_set_xlat },
    };
    vmm_builtin(&v86mmgr_ddb, tab, sizeof tab / sizeof tab[0], s, sizeof s / sizeof s[0]);
}
