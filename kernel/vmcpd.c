/* SPDX-License-Identifier: GPL-2.0-or-later
 * VMCPD (11h): the coprocessor device. A sound VxD that computes with the
 * FPU at an event or an interrupt saves the state of the thread it runs in
 * and puts it back (Get_Thread_State, Set_Thread_State). The states
 * themselves are vm.c's; threads are one per VM, as VMM's thread handles
 * (vmm.c) are. Specification: docs/cleanroom/vxd-services.md, section 25. */
#include "vmmint.h"
#pragma GCC optimize("Os")

static void version(struct sregs *f)
{
    f->eax = 0x0405;
    f->ecx = vm_fpu_present() ? 3 : 0;  /* a 387 or better */
    f->eflags &= ~EFL_CF;
}

/* EBX = VM: AL = what the VM thinks CR0 has: bit 0 MP, bit 1 EM. Kept for
 * the VxDs that ask; VMs here always run with the real coprocessor. */
static u8 virt[MAX_VMS];
static void get_virt(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    f->eax = v ? virt[v->id - 1] : 0;
}

static void set_virt(struct sregs *f)
{
    struct vm *v = vmm_vm_of(f->ebx);
    if (v)
        virt[v->id - 1] = f->eax & 3;
}

/* EDI = thread: EAX = its EM and MP flags as they are in CR0 */
static u32 cr0[MAX_VMS];
static void get_cr0(struct sregs *f)
{
    struct vm *v = vmm_thread_vm(f->edi);
    f->eax = v ? cr0[v->id - 1] : 0;
}

static void set_cr0(struct sregs *f)
{
    struct vm *v = vmm_thread_vm(f->edi);
    if (v)
        cr0[v->id - 1] = f->eax & 6;
}

/* EDI = thread, ESI = 108 bytes as FNSAVE writes them (32-bit) */
static void get_state(struct sregs *f)
{
    struct vm *v = vmm_thread_vm(f->edi);
    if (v && f->esi)
        vm_fpu_copy(v, (void *)f->esi, 0);
}

static void set_state(struct sregs *f)
{
    struct vm *v = vmm_thread_vm(f->edi);
    if (v && f->esi)
        vm_fpu_copy(v, (void *)f->esi, 1);
}

struct ddb vmcpd_ddb = { .req_device = 0x11, .name = "VMCPD   " };

void vmcpd_services(void)
{
    static u32 vmcpd_tab[13];
    static const struct builtin_svc s[] = {
        { 0x00, version }, { 0x01, get_virt }, { 0x02, set_virt }, { 0x03, get_cr0 },
        { 0x04, set_cr0 }, { 0x05, get_state }, { 0x06, set_state },
    };
    vmm_builtin(&vmcpd_ddb, vmcpd_tab, sizeof vmcpd_tab / 4, s, sizeof s / sizeof s[0]);
}
