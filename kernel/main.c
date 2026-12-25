/* SPDX-License-Identifier: GPL-2.0-or-later
 * win98rw kernel entry point (the part of VMM32 that boots). */
#include "kernel.h"
#include "bootinfo.h"

struct bootinfo boot;
struct bootinfo *boot_src;

INIT void kmain(struct bootinfo *bi, u32 magic)
{
    if (magic != BOOTINFO_MAGIC || bi->magic != BOOTINFO_MAGIC)
        for (;;)
            hlt();
    boot = *bi;                     /* the loader's memory goes back to DOS */
    boot_src = bi;                  /* vmm_gv86_close writes back to it */
    con_init(boot.testmode);
    kprintf("win98rw kernel: ext %u KiB, conv %u KiB, image %u bytes, cpu %x\n",
            boot.ext_kb, boot.conv_kb, boot.kernel_size, boot.cpu_sig);
    gdt_init();
    idt_init();
    pic_init();
    outb(0x70, inb(0x70) & 0x7F);   /* NMI back on, now that we have an IDT */
    mm_init();
    if (boot.testmode && !mm_selftest())
        panic("memory selftest failed");
    v86_enter_dos();
}
