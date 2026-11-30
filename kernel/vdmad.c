/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual DMA (VDMAD) for VMs whose conventional memory is not identity
 * mapped (every VM but VM 1).
 *
 * vm.c gives such a VM a physically contiguous run of frames whose offset
 * from the VM's linear address is a multiple of 128 KiB. A buffer the VM
 * programs into the DMA controller therefore keeps its low 17 address bits
 * and its 64/128 KiB boundaries; only the page register has to change. We
 * watch the address registers (and the flip-flop they share) so we know
 * which page of the VM a transfer starts in, and translate the page
 * register through the VM's page table. Address, count, mode and mask
 * writes go to the hardware unchanged, so transfers keep running while
 * other VMs are scheduled (a Sound Blaster playing in the background). */
#include "kernel.h"

static u8 ff[2];                    /* flip-flop: 1 = high byte next */
static u16 addr[8];
static u8 page[8];
static const u16 page_port[8] = { 0x87, 0x83, 0x81, 0x82, 0x8F, 0x8B, 0x89, 0x8A };
static int trapped;

static u32 xlat(u32 lin)
{
    if (lin >= 0x110000)
        return lin;
    u32 e = ((u32 *)P2V(vm_cur->pt))[lin >> 12];
    return (e & 1) ? (e & ~0xFFFu) | (lin & 0xFFF) : lin;
}

static void update_page(int ch)
{
    u32 lin, phys;
    u8 hw;
    if (ch < 4) {
        lin = ((u32)page[ch] << 16) | addr[ch];
        phys = xlat(lin);
        hw = (u8)(phys >> 16);
    } else {
        lin = ((u32)(page[ch] & 0xFE) << 16) | ((u32)addr[ch] << 1);
        phys = xlat(lin);
        hw = (u8)(((phys >> 16) & 0xFE) | (page[ch] & 1));
    }
    outb(page_port[ch], hw);
}

static int page_ch(u16 port)
{
    for (int i = 0; i < 8; i++)
        if (page_port[i] == port)
            return i;
    return -1;
}

/* address or count register: controller, channel, is-address */
static int reg_of(u16 port, int *c, int *ch, int *is_addr)
{
    if (port < 8) {
        *c = 0;
        *ch = port >> 1;
        *is_addr = !(port & 1);
        return 1;
    }
    if (port >= 0xC0 && port < 0xD0 && !(port & 1)) {
        *c = 1;
        *ch = 4 + ((port - 0xC0) >> 2);
        *is_addr = !((port - 0xC0) & 2);
        return 1;
    }
    return 0;
}

static u32 dma_in(u16 port, int size)
{
    int c, ch, is_addr;
    (void)size;
    int p = page_ch(port);
    if (p >= 0)
        return page[p];
    u8 v = inb(port);
    if (reg_of(port, &c, &ch, &is_addr))
        ff[c] ^= 1;
    return v;
}

static void dma_out(u16 port, u32 val, int size)
{
    int c, ch, is_addr;
    u8 v = (u8)val;
    (void)size;
    int p = page_ch(port);
    if (p >= 0) {
        page[p] = v;
        update_page(p);
        return;
    }
    outb(port, v);
    if (reg_of(port, &c, &ch, &is_addr)) {
        if (is_addr)
            addr[ch] = ff[c] ? (u16)((addr[ch] & 0xFF) | (v << 8)) : (u16)((addr[ch] & 0xFF00) | v);
        ff[c] ^= 1;
        if (is_addr && !ff[c])
            update_page(ch);
    } else if (port == 0x0C || port == 0x0D) {
        ff[0] = 0;
    } else if (port == 0xD8 || port == 0xDA) {
        ff[1] = 0;
    }
}

static const u16 ports[] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x0C, 0x0D,
    0x81, 0x82, 0x83, 0x87, 0x89, 0x8A, 0x8B, 0x8F,
    0xC0, 0xC2, 0xC4, 0xC6, 0xC8, 0xCA, 0xCC, 0xCE, 0xD8, 0xDA,
};

void vdmad_trap(int on)
{
    if (on == trapped)
        return;
    trapped = on;
    for (u32 i = 0; i < sizeof ports / sizeof ports[0]; i++)
        io_trap(ports[i], on);
    if (on) {                       /* we did not see VM 1 use the flip-flops */
        outb(0x0C, 0);
        outb(0xD8, 0);
        ff[0] = ff[1] = 0;
    }
}

void vdmad_init(void)
{
    for (u32 i = 0; i < sizeof ports / sizeof ports[0]; i++)
        v86_port_hook_off(ports[i], dma_in, dma_out);
}
