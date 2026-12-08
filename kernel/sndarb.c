/* SPDX-License-Identifier: GPL-2.0-or-later
 * Who has the sound card: WINMM or one DOS VM (docs/SOUNDARB.md).
 *
 * The card's I/O ports (the Sound Blaster's from BLASTER at start, and
 * whatever WINMM's driver found: vendor API 418h) are trapped in every VM.
 * The first VM that touches one while nobody has the card takes it: the
 * ports are no longer trapped while that VM runs, so its program drives
 * the card at full speed. For any other VM the card is not there: its
 * reads give FFh, its writes go nowhere. WINMM takes the card for as long
 * as it plays, records or has the FM synthesizer open (419h/41Ah); while
 * a VM has the card it is told "busy". A VM gives the card back when the
 * program that took it ends (INT 21h AH=4Ch, INT 20h) or when the VM ends.
 * The card's IRQ follows the VM that unmasks it (vpicd.c), its ISA DMA is
 * virtual in DOS VMs (vdmad.c). A port a VxD already handles (a Windows 98
 * sound VxD, which arbitrates itself) is left alone.
 *
 * Vendor API (INT 2Fh AX=168Ah "W98RW", kernel/dpmi.c):
 *   418h  EBX = first port, ECX = ports (1-64): the card's, trapped from now on
 *   419h  WINMM takes the card: EAX = 0, or 170 (busy) and EBX = the VM
 *         that has it. Counted: each 419h wants its 41Ah
 *   41Ah  WINMM gives it back
 *   41Bh  EBX = who has it: 0 nobody, FFFFh WINMM, else the VM's id;
 *         ECX = WINMM's count
 * (Our design: Windows 98's sound VxDs either virtualise the card or ask
 * the user about the contention.) */
#include "kernel.h"
#pragma GCC optimize("Os")

#define MAX_RANGES 8
#define WINMM 0xFFFFu

const char *vmm_getenv(const char *name);   /* vmm.c */

static struct { u16 base, n; } rg[MAX_RANGES];
static u32 nrg;
static u32 holder;                          /* 0, WINMM or a VM id */
static u16 holder_psp;                      /* the program that took it */
static u32 winmm_refs;
static u32 refused;                         /* VMs told once (bit per VM) */
static int off;                             /* W98RW_SNDARB=OFF */

static int ours(u16 port)
{
    for (u32 i = 0; i < nrg; i++)
        if (port >= rg[i].base && port < rg[i].base + rg[i].n)
            return 1;
    return 0;
}

/* the ports' trapping for the VM that runs now */
void sndarb_traps(struct vm *v)
{
    int direct = holder == v->id;
    for (u32 i = 0; i < nrg; i++)
        for (u32 p = rg[i].base; p < (u32)rg[i].base + rg[i].n; p++)
            if (v86_port_is(p, sndarb_in))
                io_trap((u16)p, !direct);
}

static void set_holder(u32 h, u16 psp)
{
    if (h == holder)
        return;
    if (h && h != WINMM)
        kprintf("sndarb: VM %u takes the sound card\n", h);
    else if (holder && holder != WINMM)
        kprintf("sndarb: VM %u gives the sound card back\n", holder);
    holder = h;
    holder_psp = psp;
    refused = 0;
    sndarb_traps(vm_cur);
}

/* may the running VM use the card? It takes it if nobody has it */
static int may(u16 port)
{
    u32 id = vm_cur->id;
    if (holder == id)
        return 1;
    if (!holder) {
        set_holder(id, vm_psp());
        return 1;
    }
    if (!(refused >> id & 1)) {
        refused |= 1u << id;
        if (holder == WINMM)
            kprintf("sndarb: VM %u touched the sound card (port %x) while Windows programs play: it does not see it\n", id, port);
        else
            kprintf("sndarb: VM %u touched the sound card (port %x), VM %u has it: it does not see it\n", id, port, holder);
    }
    return 0;
}

u32 sndarb_in(u16 port, int size)
{
    if (!may(port))
        return size == 1 ? 0xFF : size == 2 ? 0xFFFF : 0xFFFFFFFFu;
    return size == 1 ? inb(port) : size == 2 ? inw(port) : inl(port);
}

static void sndarb_out(u16 port, u32 val, int size)
{
    if (!may(port))
        return;
    if (size == 1)
        outb(port, (u8)val);
    else if (size == 2)
        outw(port, (u16)val);
    else
        outl(port, val);
}

static void add_range(u32 base, u32 n)
{
    if (!base || !n || n > 64 || base + n > 0x10000)
        return;
    for (u32 i = 0; i < nrg; i++)
        if (rg[i].base == base && rg[i].n >= n)
            return;
    if (nrg >= MAX_RANGES)
        return;
    u32 hooked = 0;
    for (u32 p = base; p < base + n; p++)
        if (!v86_port_hooked((u16)p) && !ours((u16)p)) {
            v86_port_hook((u16)p, sndarb_in, sndarb_out);
            hooked++;
        }
    rg[nrg].base = (u16)base;
    rg[nrg++].n = (u16)n;
    if (hooked)
        kprintf("sndarb: ports %x-%x are the sound card's\n", base, base + n - 1);
    sndarb_traps(vm_cur);
}

/* A VxD installs its own handler on one of the ports: the port is its. */
void sndarb_yield(u16 port)
{
    static u32 told;
    v86_port_unhook(port);
    if (!told++)
        kprintf("sndarb: a VxD takes over port %x and the card's other ports it traps\n", port);
}

/* The program that took the card ends, or its VM does. */
void sndarb_exit(struct vm *v, u16 psp)
{
    if (holder == v->id && (!psp || psp == holder_psp))
        set_holder(0, 0);
}

void sndarb_vendor_call(struct regs *r)
{
    switch (r->eax) {
    case 0x418:
        if (!off)
            add_range(r->ebx, r->ecx);
        r->eax = 0;
        return;
    case 0x419:
        if (holder && holder != WINMM) {
            if (!vm_alive(&vms[holder - 1])) {
                set_holder(0, 0);   /* (a VM that ended without telling) */
            } else {
                r->ebx = holder;
                r->eax = 170;
                return;
            }
        }
        winmm_refs++;
        set_holder(WINMM, 0);
        r->eax = 0;
        return;
    case 0x41A:
        if (winmm_refs && !--winmm_refs && holder == WINMM)
            set_holder(0, 0);
        r->eax = 0;
        return;
    case 0x41B:
        r->ebx = holder;
        r->ecx = winmm_refs;
        r->eax = 0;
        return;
    }
    r->eax = 87;
}

static u32 hexf(const char *s, char key, u32 def)
{
    for (const char *p = s; *p; p++) {
        if ((*p | 0x20) != (key | 0x20) || (p != s && p[-1] != ' '))
            continue;
        u32 v = 0;
        int any = 0;
        for (p++; *p; p++, any = 1) {
            char c = (char)(*p | 0x20);
            u32 d = c >= '0' && c <= '9' ? (u32)(c - '0') : c >= 'a' && c <= 'f' ? (u32)(c - 'a' + 10) : 99;
            if (d > 15)
                break;
            v = v * 16 + d;
        }
        return any ? v : def;
    }
    return def;
}

/* A Sound Blaster named by BLASTER is the card from the start, so two DOS
 * VMs share it too before any Windows program asks for it. */
void sndarb_init(void)
{
    const char *e = vmm_getenv("W98RW_SNDARB");
    if (e && ((e[0] | 0x20) == 'o' && (e[1] | 0x20) == 'f')) {
        off = 1;
        kprintf("sndarb: off (W98RW_SNDARB=OFF)\n");
        return;
    }
    const char *b = vmm_getenv("BLASTER");
    if (b) {
        add_range(hexf(b, 'A', 0x220), 16);
        add_range(0x388, 4);
        u32 p = hexf(b, 'P', 0);
        if (p)
            add_range(p, 2);
    }
}

