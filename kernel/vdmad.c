/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual DMA (VDMAD), for VMs and for VxDs.
 *
 * For VMs whose conventional memory is not identity mapped (every VM but
 * VM 1): vm.c gives each 128 KiB of such a VM's addresses a physically
 * contiguous run of frames whose offset from the VM's linear address is a
 * multiple of 128 KiB (each 64 KiB, when memory is too broken up). A buffer
 * the VM programs into the DMA controller therefore keeps its low 17
 * address bits and its 64/128 KiB boundaries; only the page register has
 * to change. We watch the address registers (and the flip-flop they share)
 * so we know which page of the VM a transfer starts in, and translate the
 * page register through the VM's page table. Address, count, mode and mask
 * writes go to the hardware unchanged, so transfers keep running while
 * other VMs are scheduled (a Sound Blaster playing in the background).
 *
 * For VxDs (device id 4): a VxD can virtualize a channel. Mode and mask
 * writes of the VMs to that channel then stop at the virtual state, and the
 * VxD's callback runs when a VM masks or unmasks it; the VxD reads the
 * virtual state, locks the buffer and programs the hardware itself (or
 * calls VDMAD_Default_Handler). Address, count and page writes still reach
 * the hardware, translated as above.
 *
 * There is one virtual state for all VMs, as there is one controller. */
#include "kernel.h"
#include "vmmint.h"
#include "settings.h"

static u8 ff[2];                    /* flip-flop: 1 = high byte next */
static u16 addr[8], count[8];
static u8 page[8], mode[8];
static u8 vmasked = 0xFF, hwmasked = 0xFF;  /* bit per channel */
static const u16 page_port[8] = { 0x87, 0x83, 0x81, 0x82, 0x8F, 0x8B, 0x89, 0x8A };
static int trapped;

struct vch {                        /* a channel a VxD virtualized */
    u8 on, buf_id, locked;
    u32 callback, lin, size, phys;
};
static struct vch vch[8];
static u32 nvirt;

static u32 xlat(u32 lin)
{
    if (lin >= 0x110000)
        return lin;
    u32 e = ((u32 *)P2V(vm_cur->pt))[lin >> 12];
    return (e & 1) ? (e & ~0xFFFu) | (lin & 0xFFF) : lin;
}

static u32 vm_lin(int ch)           /* the VM's address of a transfer */
{
    if (ch < 4)
        return ((u32)page[ch] << 16) | addr[ch];
    return ((u32)(page[ch] & 0xFE) << 16) | ((u32)addr[ch] << 1);
}

static void update_page(int ch)
{
    u32 phys = xlat(vm_lin(ch));
    u8 hw = ch < 4 ? (u8)(phys >> 16) : (u8)(((phys >> 16) & 0xFE) | (page[ch] & 1));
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

static void hw_mask(int ch, int masked)
{
    outb(ch < 4 ? 0x0A : 0xD4, (u8)((ch & 3) | (masked ? 4 : 0)));
    hwmasked = masked ? hwmasked | (u8)(1u << ch) : hwmasked & (u8)~(1u << ch);
}

static void notify(int ch)
{
    if (vch[ch].callback) {
        struct cregs c = { (u32)&vch[ch], vmm_handle(vm_cur), 0, 0, 0, 0, 0 };
        vmm_call(vch[ch].callback, &c);
    }
}

/* A 16-bit transfer runs over a 64 KiB line of a VM whose memory is in two
 * pieces there (conv_alloc in vm.c): it would go on in memory of others. */
static int split(int ch)
{
    if (ch < 4)
        return 0;
    u32 lin = vm_lin(ch), last = lin + ((u32)count[ch] + 1) * 2 - 1, line = (lin | 0xFFFF) + 1;
    return (line & 0x10000) && last >= line && xlat(line) != xlat(lin) + (line - lin);
}

/* A VM wrote a channel's mask bit. */
static void vm_mask(int ch, int masked)
{
    u8 bit = (u8)(1u << ch), was = vmasked & bit;
    vmasked = masked ? vmasked | bit : vmasked & ~bit;
    if (!vch[ch].on) {
        if (!masked && split(ch)) {
            kprintf("vdmad: channel %u: a transfer over 64 KiB at %x kept back\n", ch, vm_lin(ch));
            return;
        }
        hw_mask(ch, masked);
        return;
    }
    if (was != (vmasked & bit))
        notify(ch);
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
    switch (port) {
    case 0x0A: case 0xD4:           /* single mask */
        vm_mask((port == 0xD4 ? 4 : 0) + (v & 3), v & 4);
        return;
    case 0x0F: case 0xDE:           /* all four masks */
        for (int i = 0; i < 4; i++)
            vm_mask((port == 0xDE ? 4 : 0) + i, v >> i & 1);
        return;
    case 0x0B: case 0xD6:           /* mode */
        ch = (port == 0xD6 ? 4 : 0) + (v & 3);
        mode[ch] = v;
        if (!vch[ch].on)
            outb(port, v);
        return;
    }
    outb(port, v);
    if (reg_of(port, &c, &ch, &is_addr)) {
        u16 *r = is_addr ? &addr[ch] : &count[ch];
        *r = ff[c] ? (u16)((*r & 0xFF) | (v << 8)) : (u16)((*r & 0xFF00) | v);
        ff[c] ^= 1;
        if (is_addr && !ff[c])
            update_page(ch);
    } else if (port == 0x0C || port == 0x0D) {
        ff[0] = 0;
        if (port == 0x0D)
            vmasked |= 0x0F, hwmasked |= 0x0F;
    } else if (port == 0xD8 || port == 0xDA) {
        ff[1] = 0;
        if (port == 0xDA)
            vmasked |= 0xF0, hwmasked |= 0xF0;
    }
}

static const u16 ports[] = {
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x0A, 0x0B, 0x0C, 0x0D, 0x0F,
    0x81, 0x82, 0x83, 0x87, 0x89, 0x8A, 0x8B, 0x8F,
    0xC0, 0xC2, 0xC4, 0xC6, 0xC8, 0xCA, 0xCC, 0xCE, 0xD4, 0xD6, 0xD8, 0xDA, 0xDE,
};

void vdmad_trap(int on)
{
    if (nvirt)
        on = 1;
    if (on == trapped)
        return;
    trapped = on;
    for (u32 i = 0; i < NELEM(ports); i++)
        io_trap(ports[i], on);
    if (on) {                       /* we did not see VM 1 use the flip-flops */
        outb(0x0C, 0);
        outb(0xD8, 0);
        ff[0] = ff[1] = 0;
    }
}

/* fdc.c: a transfer of the kernel's own on 8-bit channel ch, n bytes at
 * phys (inside 64 KiB). A VM that is halfway through a register pair goes
 * on where it was (only known while the ports are watched). */
void vdmad_kernel(u32 ch, u32 phys, u32 n, int to_device)
{
    outb(0x0A, (u8)(4 | ch));
    outb(0x0C, 0);
    outb(0x0B, (u8)((to_device ? 0x48 : 0x44) | ch));   /* single transfers */
    outb((u16)(ch * 2), (u8)phys);
    outb((u16)(ch * 2), (u8)(phys >> 8));
    outb(page_port[ch], (u8)(phys >> 16));
    outb((u16)(ch * 2 + 1), (u8)(n - 1));
    outb((u16)(ch * 2 + 1), (u8)((n - 1) >> 8));
    if (trapped && ff[0])
        inb((u16)(ch * 2));
    hwmasked &= (u8)~(1u << ch);
    outb(0x0A, (u8)ch);
}

INIT void vdmad_init(void)
{
    for (u32 i = 0; i < NELEM(ports); i++)
        v86_port_hook_off(ports[i], dma_in, dma_out);
}

/* ---------------------------------------------------------- services */

#define ERR_NOT_CONTIGUOUS 1
#define ERR_NOT_ALIGNED    2
#define ERR_LOCK_FAILED    3
#define ERR_NO_BUFFER      4
#define ERR_TOO_SMALL      5
#define ERR_IN_USE         6
#define ERR_INVALID_BUFFER 0xA
#define ERR_COPY_RANGE     0xB
#define ERR_BAD_CHANNEL    0xC

#define BUF_SIZE 0x20000u          /* 128 KiB below 16 MiB, aligned */
#define VDS_MAX  0x1FE00u          /* the largest buffer VDS reports (SE) */
/* The DMA buffer below 16 MiB: made with the first use of a service that
 * a driver's setup makes (a channel virtualized, the version, VDS), so
 * while memory still has such a run, and not at all without such drivers. */
static u32 buf_phys, buf_user;

static void ok(struct sregs *f) { f->eflags &= ~EFL_CF; }

/* the channel, and CF clear; or -1 and CF set */
static int ch_of_h(struct sregs *f, u32 h)
{
    if (h < (u32)vch || h >= (u32)(vch + 8) || (h - (u32)vch) % sizeof vch[0] || !((struct vch *)h)->on) {
        kprintf("vdmad: bad DMA handle %p\n", h);
        f->eflags |= EFL_CF;
        return -1;
    }
    ok(f);
    return (int)((struct vch *)h - vch);
}

/* the DMA handle is in EAX, but for VDMAD_Phys_Unmask_Channel in EDX */
static int ch_of(struct sregs *f) { return ch_of_h(f, f->eax); }

static void fail(struct sregs *f, u32 err) { f->eax = (f->eax & ~0xFFu) | err; f->eflags |= EFL_CF; }

static void buf_make(void)
{
    if (!buf_phys)
        buf_phys = frame_alloc_aligned(BUF_SIZE / 4096, BUF_SIZE / 4096, 0, 0x1000000);
}

static void s_version(struct sregs *f)
{
    buf_make();
    f->eax = 0x0400;
    f->ecx = buf_phys ? BUF_SIZE : 0;
    ok(f);
}

static void s_virtualize(struct sregs *f)
{
    u32 ch = f->eax;
    if (ch > 7 || ch == 4 || vch[ch].on) {
        kprintf("vdmad: channel %u cannot be virtualized\n", ch);
        fail(f, ERR_BAD_CHANNEL);
        return;
    }
    memset(&vch[ch], 0, sizeof vch[ch]);
    vch[ch].on = 1;
    vch[ch].callback = f->esi;
    nvirt++;
    buf_make();
    vdmad_trap(1);
    kprintf("vdmad: channel %u virtualized\n", ch);
    f->eax = (u32)&vch[ch];
    ok(f);
}

static void s_unvirtualize(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch < 0)
        return;
    vch[ch].on = 0;
    nvirt--;
    vdmad_trap(vm_cur->id != 1);
}

static void s_get_region(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch < 0)
        return;
    SET16(f->ebx, vch[ch].buf_id | (u32)vch[ch].locked << 8);
    f->esi = vch[ch].lin;
    f->ecx = vch[ch].size;
    f->edx = vch[ch].phys;
}

static void s_set_region(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch < 0)
        return;
    vch[ch].buf_id = (u8)f->ebx;
    vch[ch].locked = (u8)(f->ebx >> 8);
    vch[ch].lin = f->esi;
    vch[ch].size = f->ecx;
    vch[ch].phys = f->edx;
}

static u32 unit(int ch) { return ch < 4 ? 1 : 2; }

static void s_get_virt_state(struct sregs *f)
{
    int ch = ch_of(f);
    struct vm *v = vmm_vm_of(f->ebx);
    if (ch < 0)
        return;
    f->esi = (v ? vmm_high_linear(v) : 0) + vm_lin(ch);
    f->ecx = ((u32)count[ch] + 1) * unit(ch);
    u8 st = (vmasked >> ch & 1) ? 1 : 0;
    SET16(f->edx, (mode[ch] & 0xFC) | st | (ch >= 4 ? 0x4000u : 0));
}

static void set_virt_addr(struct vm *v, int ch, u32 lin)
{
    u32 hl = v ? vmm_high_linear(v) : 0;
    if (hl && lin >= hl && lin < hl + 0x400000)
        lin -= hl;
    if (ch < 4) {
        page[ch] = (u8)(lin >> 16);
        addr[ch] = (u16)lin;
    } else {
        page[ch] = (u8)((lin >> 16) & 0xFE);
        addr[ch] = (u16)(lin >> 1);
    }
}

static void s_set_virt_state(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch < 0)
        return;
    set_virt_addr(vmm_vm_of(f->ebx), ch, f->esi);
    count[ch] = (u16)(f->ecx / unit(ch) - 1);
    mode[ch] = (u8)((f->edx & 0xFC) | (ch & 3));
    vmasked = (f->edx & 1) ? vmasked | (u8)(1u << ch) : vmasked & (u8)~(1u << ch);
}

/* Program the controller: address and count from the region, and mode. */
static void s_set_phys_state(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch < 0)
        return;
    int c = ch >= 4;
    u16 base = c ? (u16)(0xC0 + (ch - 4) * 4) : (u16)(ch * 2);
    u16 step = c ? 2 : 1;
    if (vch[ch].size) {
        u32 phys = vch[ch].phys, a = c ? (phys >> 1) & 0xFFFF : phys & 0xFFFF;
        u32 n = vch[ch].size / unit(ch) - 1;
        outb(c ? 0xD8 : 0x0C, 0);
        outb(base, (u8)a);
        outb(base, (u8)(a >> 8));
        outb((u16)(base + step), (u8)n);
        outb((u16)(base + step), (u8)(n >> 8));
        outb(page_port[ch], (u8)(phys >> 16));
        ff[c] = 0;
    }
    outb(c ? 0xD6 : 0x0B, (u8)((f->edx & 0xFC) | (ch & 3)));
}

static void s_mask(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch >= 0)
        vmasked |= (u8)(1u << ch);
}

static void s_unmask(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch >= 0)
        vmasked &= (u8)~(1u << ch);
}

static void s_phys_mask(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch >= 0)
        hw_mask(ch, 1);
}

static void s_phys_unmask(struct sregs *f)
{
    int ch = ch_of_h(f, f->edx);
    if (ch >= 0)
        hw_mask(ch, 0);
}

/* What a VM's own programming would have done. */
static void s_default(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch < 0)
        return;
    outb(ch < 4 ? 0x0B : 0xD6, (u8)((mode[ch] & 0xFC) | (ch & 3)));
    hw_mask(ch, vmasked >> ch & 1);
}

/* Physical address of a linear range, if it is contiguous below 16 MiB
 * and does not cross the boundary given in DL (bit 4: 64K, bit 5: 128K). */
static void s_lock(struct sregs *f)
{
    u32 lin = f->esi, n = f->ecx, p0 = mm_lin2phys(lin);
    u32 bound = (f->edx & 0x20) ? 0x20000 : (f->edx & 0x10) ? 0x10000 : 0;
    if (p0 == 0xFFFFFFFFu) {
        f->ecx = 0;
        fail(f, ERR_LOCK_FAILED);
        return;
    }
    u32 done = 0;
    while (done < n) {
        u32 step = 4096 - ((lin + done) & 0xFFF);
        if (step > n - done)
            step = n - done;
        if (mm_lin2phys(lin + done) != p0 + done)
            break;
        done += step;
    }
    u32 err = 0, good = done;
    if (done < n)
        err = ERR_NOT_CONTIGUOUS;
    if (bound && (p0 & ~(bound - 1)) != ((p0 + good - 1) & ~(bound - 1))) {
        good = bound - (p0 & (bound - 1));
        err = ERR_NOT_ALIGNED;
    }
    if (p0 + good > 0x1000000) {
        good = p0 < 0x1000000 ? 0x1000000 - p0 : 0;
        err = ERR_NOT_CONTIGUOUS;
    }
    f->edx = p0;
    if (err) {
        f->ecx = good;
        fail(f, err);
        return;
    }
    ok(f);
}

/* Scatter_Lock (EBX = VM, AL = flags, EDI = an extended DDS): the physical
 * regions of a buffer. AL bit 0: the page table entries instead, and ESI =
 * the offset into the first page; bit 1: pages that are not present are not
 * brought in, the table ends before the first of them. The DDS: size, linear offset, segment or
 * selector (0: the offset is flat), reserved, entries there is room for,
 * entries used, entries. ZF set: all is in the table. EDX = the entries it
 * takes. With too small a table ZF is clear and size is what those there
 * cover. CF: a page could not be locked. */
static void s_scatter_lock(struct sregs *f)
{
    u32 *d = (u32 *)f->edi, *e = d + 4, n = d[0], lin = d[1], need = 0, done = 0, fits = 0;
    u32 avail = *(u16 *)(d + 3), last = 0;
    u16 seg = (u16)d[2];
    int ptes = f->eax & 1, whole = 1;
    if (seg)                        /* of the VM: a V86 segment, or a selector of its program */
        lin += vmm_seg_base(vmm_vm_of(f->ebx), seg);
    if (ptes)
        f->esi = lin & 0xFFF;
    f->eflags &= ~(EFL_CF | EFL_ZF);
    while (done < n) {
        u32 at = lin + done, step = 4096 - (at & 0xFFF), p;
        if (step > n - done)
            step = n - done;
        if ((f->eax & 2) && !(mm_pte_get(at & ~0xFFFu) & 1)) {
            break;                  /* the table ends before it */
        } else if ((p = mm_lin2phys(at)) == 0xFFFFFFFFu) {
            f->eflags |= EFL_CF;
            break;
        }
        if (ptes) {
            if (need < avail)
                e[need] = mm_pte_get(at & ~0xFFFu);
            need++;
        } else if (need && last == p) {
            if (need <= avail)
                e[2 * need - 1] += step;
        } else {
            if (need < avail) {
                e[2 * need] = p;
                e[2 * need + 1] = step;
            }
            need++;
        }
        last = p + step;
        if (need > avail)
            whole = 0;
        else
            fits = done + step;
        done += step;
    }
    *(u16 *)((u8 *)d + 0x0E) = (u16)need;
    d[0] = fits;
    f->edx = need;
    if (whole && done == n)
        f->eflags |= EFL_ZF;
}

/* Get/Set_EISA_Adr_Mode: EAX = channel (or a handle), CL = 0 bytes, 1
 * words. An ISA machine's channels have the mode their controller has. */
static void s_get_eisa(struct sregs *f)
{
    int ch = f->eax < 8 ? (int)f->eax : ch_of(f);
    f->ecx = (f->ecx & ~0xFFu) | (ch >= 4);
}

static void s_set_eisa(struct sregs *f) { f->eflags |= EFL_CF; }

static void s_request_buffer(struct sregs *f)
{
    buf_make();
    if (!buf_phys) {
        fail(f, ERR_NO_BUFFER);
        return;
    }
    if (f->ecx > BUF_SIZE) {
        fail(f, ERR_TOO_SMALL);
        return;
    }
    if (buf_user) {
        fail(f, ERR_IN_USE);
        return;
    }
    buf_user = 1;
    f->ebx = 1;
    f->edx = buf_phys;
    ok(f);
}

static void s_release_buffer(struct sregs *f)
{
    if ((f->ebx & 0xFF) != 1 || !buf_user) {
        fail(f, ERR_INVALID_BUFFER);
        return;
    }
    buf_user = 0;
    ok(f);
}

/* EBX = buffer, ESI = region, EDI = offset in the buffer, ECX = bytes */
static void copy_buf(struct sregs *f, int to)
{
    if ((f->ebx & 0xFF) != 1 || !buf_user) {
        fail(f, ERR_INVALID_BUFFER);
        return;
    }
    if (f->edi > BUF_SIZE || f->ecx > BUF_SIZE - f->edi) {
        fail(f, ERR_COPY_RANGE);
        return;
    }
    u8 *b = (u8 *)P2V(buf_phys) + f->edi;
    if (to)
        memcpy(b, (void *)f->esi, f->ecx);
    else
        memcpy((void *)f->esi, b, f->ecx);
    ok(f);
}
static void s_copy_to(struct sregs *f) { copy_buf(f, 1); }
static void s_copy_from(struct sregs *f) { copy_buf(f, 0); }

static void s_max_phys(struct sregs *f) { f->eax = 0xFFF; ok(f); }

static void s_phys_count(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch < 0)
        return;
    int c = ch >= 4;
    u16 port = c ? (u16)(0xC2 + (ch - 4) * 4) : (u16)(ch * 2 + 1);
    outb(c ? 0xD8 : 0x0C, 0);
    u32 n = inb(port);
    n |= (u32)inb(port) << 8;
    ff[c] = 0;
    /* Get_Phys_Count exposes the controller's zero-based count. The
     * VxD adds one and converts words to bytes on a 16-bit channel. */
    f->ecx = n;
}

static void s_phys_status(struct sregs *f)
{
    f->eax = inb(0x08) | (u32)inb(0xD0) << 8;
    ok(f);
}

static void s_get_virt_count(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch >= 0)
        f->ecx = ((u32)count[ch] + 1) * unit(ch);
}

static void s_set_virt_count(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch >= 0)
        count[ch] = (u16)(f->ecx / unit(ch) - 1);
}

static void s_get_virt_addr(struct sregs *f)
{
    int ch = ch_of(f);
    struct vm *v = vmm_vm_of(f->ebx);
    if (ch >= 0)
        f->edx = (v ? vmm_high_linear(v) : 0) + vm_lin(ch);
}

static void s_set_virt_addr(struct sregs *f)
{
    int ch = ch_of(f);
    if (ch >= 0)
        set_virt_addr(vmm_vm_of(f->ebx), ch, f->edx);
}


struct ddb vdmad_ddb = { .req_device = 4, .name = "VDMAD   " };
static u32 vdmad_tab[40];

INIT void vdmad_services(void)
{
    static const struct builtin_svc s[] = {
        { 0x00, s_version },
        { 0x01, s_virtualize },
        { 0x02, s_get_region },
        { 0x03, s_set_region },
        { 0x04, s_get_virt_state },
        { 0x05, s_set_virt_state },
        { 0x06, s_set_phys_state },
        { 0x07, s_mask },
        { 0x08, s_unmask },
        { 0x09, s_lock },
        { 0x0A, svc_ok },             /* Unlock_DMA_Region: memory stays locked */
        { 0x0B, s_scatter_lock },
        { 0x0C, svc_ok },             /* Scatter_Unlock: likewise */
        { 0x0D, svc_ok },             /* Reserve_Buffer_Space */
        { 0x0E, s_request_buffer },
        { 0x0F, s_release_buffer },
        { 0x10, s_copy_to },
        { 0x11, s_copy_from },
        { 0x12, s_default },
        { 0x13, svc_ok },             /* Disable_Translation */
        { 0x14, svc_ok },             /* Enable_Translation */
        { 0x15, s_get_eisa },
        { 0x16, s_set_eisa },
        { 0x17, svc_ok },             /* Unlock_DMA_Region_No_Dirty */
        { 0x18, s_phys_mask },
        { 0x19, s_phys_unmask },
        { 0x1A, s_unvirtualize },
        { 0x1C, s_phys_count },
        { 0x1D, s_phys_status },
        { 0x1E, s_max_phys },
        { 0x1F, svc_ok },             /* Set_Channel_Callbacks */
        { 0x20, s_get_virt_count },
        { 0x21, s_set_virt_count },
        { 0x22, s_get_virt_addr },
        { 0x23, s_set_virt_addr },
    };
    VMM_BUILTIN(&vdmad_ddb, vdmad_tab, s);
    /* W98RW_VDSBDA (experiment, G09b): the BIOS data byte 40:7Bh as on
     * Windows 98 SE (bits 3 and 5, VDS present). Off by default: DOS
     * programs would then call VDS in V86 mode, which is not answered. */
    if (vmm_flag("W98RW_VDSBDA"))
        *(volatile u8 *)P2V(0x47B) |= 0x28;
}

/* ------------------------------------------- Virtual DMA Services (VDS) */

/* INT 4Bh AX=81xxh from the system VM's protected-mode code (16-bit
 * drivers such as ES1688.DRV, which gives up when Get Version is not
 * answered). The system VM's memory is not translated by the port traps
 * (its clients program the controller directly), so a locked region's
 * physical address is the real one. dds is the linear address of the DMA
 * descriptor at ES:DI (size 0, offset 4, selector 8, buffer id 0Ah,
 * physical address 0Ch; the extended one adds available 10h, used 12h
 * and the region or page table entries from 14h), sel_base a selector's
 * base. Spec: docs/cleanroom/vds.md. Returns 0 for a function it does
 * not know (the caller then reflects the interrupt as before). */
static u32 dds_region(const u8 *d, u32 (*sel_base)(u16))
{
    return sel_base(*(const u16 *)(d + 8)) + *(const u32 *)(d + 4);
}

int vds_call(struct regs *r, u32 dds, u32 (*sel_base)(u16))
{
    u8 *d = (u8 *)dds;
    u32 fn = r->eax & 0xFF, fl = r->edx & 0xFFFF, err = 0;
    struct sregs f = { 0 };
    buf_make();
    switch (fn) {
    case 0x02:                      /* Get Version */
        SET16(r->eax, 0x0100);
        SET16(r->ebx, 3);        /* product and revision as on */
        SET16(r->ecx, 0x0200);   /* Windows 98 SE */
        SET16(r->esi, VDS_MAX >> 16);
        SET16(r->edi, VDS_MAX);
        r->edx = (r->edx & 0xFFFF0000u);
        break;
    case 0x03: {                    /* Lock DMA Region */
        u32 lin = dds_region(d, sel_base), n = *(u32 *)d;
        f.esi = lin; f.ecx = n; f.edx = fl;
        s_lock(&f);
        *(u16 *)(d + 0x0A) = 0;
        if (!(f.eflags & EFL_CF)) {
            *(u32 *)(d + 0x0C) = f.edx;
            break;
        }
        err = f.eax & 0xFF;
        if (!(fl & 0x04) && (err == ERR_NOT_CONTIGUOUS || err == ERR_NOT_ALIGNED)) {
            f.ecx = n;              /* the region through the buffer */
            f.eflags = 0;
            s_request_buffer(&f);
            if (!(f.eflags & EFL_CF)) {
                *(u16 *)(d + 0x0A) = (u16)f.ebx;
                *(u32 *)(d + 0x0C) = f.edx;
                if (fl & 0x02)
                    memcpy(P2V(buf_phys), (void *)lin, n);
                err = 0;
                break;
            }
            err = f.eax & 0xFF;
        } else
            *(u32 *)d = f.ecx;      /* how much would do */
        break;
    }
    case 0x04:                      /* Unlock DMA Region */
    case 0x08:                      /* Release DMA Buffer */
        if (*(u16 *)(d + 0x0A)) {
            if (*(u16 *)(d + 0x0A) != 1 || !buf_user) {
                err = ERR_INVALID_BUFFER;
                break;
            }
            if (fl & 0x02)
                memcpy((void *)dds_region(d, sel_base), P2V(buf_phys), *(u32 *)d);
            buf_user = 0;
        } else if (fn == 0x08)
            err = ERR_INVALID_BUFFER;
        break;
    case 0x05: {                    /* Scatter/Gather Lock Region */
        u32 lin = dds_region(d, sel_base), n = *(u32 *)d, done = 0;
        u16 avail = *(u16 *)(d + 0x0C), used = 0;
        u32 *e = (u32 *)(d + 0x10);
        int ptes = fl & 0x40;
        while (done < n) {
            u32 step = 4096 - ((lin + done) & 0xFFF), p = mm_lin2phys(lin + done);
            if (step > n - done)
                step = n - done;
            if (p == 0xFFFFFFFFu) {
                err = ERR_LOCK_FAILED;
                break;
            }
            if (ptes) {             /* page table entries, offset in BX */
                if (!done)
                    SET16(r->ebx, (lin + done) & 0xFFF);
                if (used < avail)
                    e[used] = (p & ~0xFFFu) | 1;
                used++;
            } else if (used && used <= avail && e[2 * (used - 1)] + e[2 * (used - 1) + 1] == p)
                e[2 * (used - 1) + 1] += step;
            else {
                if (used < avail) {
                    e[2 * used] = p;
                    e[2 * used + 1] = step;
                }
                used++;
            }
            done += step;
        }
        *(u16 *)(d + 0x0E) = used;
        if (!err && used > avail)
            err = 9;                /* more regions than the table holds */
        break;
    }
    case 0x06:                      /* Scatter/Gather Unlock Region */
        break;
    case 0x07: {                    /* Request DMA Buffer */
        f.ecx = *(u32 *)d;
        s_request_buffer(&f);
        if (f.eflags & EFL_CF) {
            err = f.eax & 0xFF;
            break;
        }
        *(u16 *)(d + 0x0A) = (u16)f.ebx;
        *(u32 *)(d + 0x0C) = f.edx;
        if (fl & 0x02)
            memcpy(P2V(buf_phys), (void *)dds_region(d, sel_base), *(u32 *)d);
        break;
    }
    case 0x09:                      /* Copy Into DMA Buffer, BX:CX = offset */
    case 0x0A: {                    /* Copy Out Of DMA Buffer */
        f.ebx = *(u16 *)(d + 0x0A);
        f.esi = dds_region(d, sel_base);
        f.edi = ((r->ebx & 0xFFFF) << 16) | (r->ecx & 0xFFFF);
        f.ecx = *(u32 *)d;
        copy_buf(&f, fn == 0x09);
        if (f.eflags & EFL_CF)
            err = f.eax & 0xFF;
        break;
    }
    case 0x0B:                      /* Disable DMA Translation, BX = channel */
    case 0x0C:                      /* Enable: nothing is translated here */
        if ((r->ebx & 0xFFFF) > 7)
            err = ERR_BAD_CHANNEL;
        break;
    default:
        return 0;
    }
    if (err) {
        r->eax = (r->eax & ~0xFFu) | err;
        r->eflags |= EFL_CF;
    } else
        r->eflags &= ~EFL_CF;
    return 1;
}
