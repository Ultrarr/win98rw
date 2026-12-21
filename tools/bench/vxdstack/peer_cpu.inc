/* SPDX-License-Identifier: GPL-2.0-or-later
 * Appended to the peer lab's cpu.c. Each protected client trap reuses
 * client_jb, even when dispatch handles the trap without a fault. */
#include <stddef.h>

extern u32 boot_stack_top[];
static struct {
    struct regs *armed;
    struct jbuf jb;
    u32 cr2, err, keip;
} v15_client;

static void v15_check_owner(struct regs *owner, const struct jbuf *jb)
{
    u32 flags, top = (u32)boot_stack_top;
    __asm__ volatile("pushfl; popl %0" : "=r"(flags) :: "memory");
    if ((flags & (EFL_IF | 0x400u)) ||
        (u32)owner != top - 16 - offsetof(struct regs, v86_es) ||
        (owner->eflags & EFL_VM) || (owner->cs & 3) != 3 ||
        (jb->esp & 3) || jb->esp < top - 32768 || jb->esp >= (u32)owner ||
        jb->eip < KBASE || jb->eip >= (u32)_kernel_end)
        panic("V15 invalid client return frame");
}

void v15_cpu_save(struct regs *owner)
{
    if (!owner || client_armed != owner || v15_client.armed)
        panic("V15 unexpected client save");
    v15_check_owner(owner, &client_jb);
    v15_client.armed = client_armed;
    v15_client.jb = client_jb;
    v15_client.cr2 = client_cr2;
    v15_client.err = client_err;
    v15_client.keip = client_keip;
    client_armed = NULL;
    __asm__ volatile("" ::: "memory");
    client_jb = (struct jbuf){0};
    client_cr2 = client_err = client_keip = 0;
}

void v15_cpu_restore(struct regs *owner)
{
    if (!owner || client_armed || v15_client.armed != owner)
        panic("V15 unexpected client restore");
    v15_check_owner(owner, &v15_client.jb);
    /* Require a completed protected client dispatch on the peer stack.
     * Both traps have the same return PC at isr_dispatch's k_setjmp. */
    u32 top = (u32)boot_stack_top;
    if (client_jb.eip != v15_client.jb.eip || client_jb.esp < KBASE ||
        (client_jb.esp & 3) ||
        (client_jb.esp < top && client_jb.esp >= top - 32768) ||
        client_cr2 || client_err || client_keip)
        panic("V15 invalid peer return frame");
    client_jb = v15_client.jb;
    client_cr2 = v15_client.cr2;
    client_err = v15_client.err;
    client_keip = v15_client.keip;
    __asm__ volatile("" ::: "memory");
    client_armed = v15_client.armed;
    v15_client.armed = NULL;
}
