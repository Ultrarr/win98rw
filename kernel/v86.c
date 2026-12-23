/* SPDX-License-Identifier: GPL-2.0-or-later
 * Virtual 8086 monitor for VM 1 (DOS), in the spirit of the 9x VMM.
 *
 * V86 code runs with IOPL 3, so CLI/STI/PUSHF/POPF/IRET and port I/O run
 * natively. All IDT gates have DPL 0, so INT n raises #GP; we then do what
 * a real-mode CPU would: push FLAGS/CS/IP on the V86 stack and jump through
 * the real-mode IVT. Hardware IRQs are reflected the same way. */
#include "kernel.h"
#include "bootinfo.h"
#include "kfs.h"

u32 v86_stats_int, v86_stats_irq, v86_stats_gp;
extern u32 boot_stack_top[];

static uptr lin(u32 seg, u32 off) { return (seg << 4) + (off & 0xFFFF); }
static int port_io(struct regs *r, u16 port, int size, int out);
static int string_io(struct regs *r, uptr ip);

void v86_reflect(struct regs *r, u8 vec)
{
    u16 sp = (u16)(r->esp - 6);
    uptr st = r->ss << 4;
    poke16(st + (u16)(sp + 4), (u16)r->eflags);
    poke16(st + (u16)(sp + 2), (u16)r->cs);
    poke16(st + sp, (u16)r->eip);
    r->esp = (r->esp & 0xFFFF0000u) | sp;
    r->eflags &= ~(EFL_IF | EFL_TF | EFL_AC);
    r->eip = peek16(vec * 4u);
    r->cs = peek16(vec * 4u + 2);
}

/* INT 15h AH=87h, the BIOS's block move: CX words between the source and
 * destination descriptors of the table at ES:SI (bases at 12h and 1Ah,
 * high bytes at 17h and 1Fh). The BIOS would switch to protected mode,
 * which V86 code cannot; SeaBIOS's VGA BIOS for QEMU's ATI card clears the
 * frame buffer with it. */
static void block_move(struct regs *r)
{
    uptr g = lin(r->es, r->esi);
    u32 src = peek16(g + 0x12) | (u32)peek8(g + 0x14) << 16 | (u32)peek8(g + 0x17) << 24;
    u32 dst = peek16(g + 0x1A) | (u32)peek8(g + 0x1C) << 16 | (u32)peek8(g + 0x1F) << 24;
    u32 n = (r->ecx & 0xFFFF) * 2;
    int ok = n <= 0x10000 && mm_block_move(dst, src, n);
    r->eax = (r->eax & ~0xFF00u) | (ok ? 0 : 0x0200u);  /* AH: 0, or 2 (exception) */
    r->eflags = ok ? (r->eflags & ~EFL_CF) | 0x40u : (r->eflags | EFL_CF) & ~0x40u;   /* CF, ZF */
    r->eip = (u16)(r->eip + 2);
}

/* #GP from V86 mode. Returns 1 if handled. */
int v86_trap(struct regs *r)
{
    uptr ip = lin(r->cs, r->eip);
    u8 op = peek8(ip);

    v86_stats_gp++;
    switch (op) {
    case 0xCD: {                        /* INT imm8 */
        u8 vec = peek8(ip + 1);
        v86_stats_int++;
        /* Only one VM at a time may be inside DOS (see vm.c). */
        if (vec == 0x21 && winx_int21(r))
            return 1;               /* a Windows program (winexec.c) */
        if (vec == 0x21 && kfs_int21(r))
            return 1;               /* a drive query about one of the kernel's disks */
        if (vec == 0x21 && vm_dos_gate(r, (u8)(r->eax >> 8), 0))
            return 1;
        if ((vec == 0x20 || (vec >= 0x25 && vec <= 0x27)) && vm_dos_gate(r, 0x80, 0))
            return 1;
        if (vec == 0x28 && vm_int28(r))
            return 1;
        if (vec == 0x16 && vm_int16(r))
            return 1;
        if (vec == 0x10 && !(r->eax & 0xFF00))
            vmouse_mode_set(vm_cur);    /* remove the text cursor before the mode changes */
        if ((vec == 0x21 && (r->eax & 0xFF00) == 0x4C00) || vec == 0x20)
        {
            vmouse_exit(vm_cur, vm_psp());  /* once past the DOS gate */
            vm_vcpi_end(vm_psp());          /* it may have ended for want of VCPI */
            vm_prog_end(vm_psp());
            lfn_exit(vm_psp());
            kfs_prog_end(vm_psp());
            sndarb_exit(vm_cur, vm_psp());
        }
        if (vec == 0x10 && vbe_int10(r))
            return 1;
        if (vec == 0x10 && vm_int10(r))
            return 1;
        if (vec == 0x10 && vga_mode_int10(r))
            return 1;
        if (vec == 0x15 && (u8)(r->eax >> 8) == 0x87) {
            block_move(r);
            return 1;
        }
        dpmi_v86_int(r, vec);
        r->eip = (u16)(r->eip + 2);
        if (vmm_v86_int(r, vec))    /* a VxD's Hook_V86_Int_Chain took it */
            return 1;
        /* A handler that is a bare IRET does nothing: no need to enter it
         * and to trap again on its IRET. DOS calls INT 2Ah (critical
         * sections, which nobody hooks here) several times in every
         * INT 21h call. */
        if (peek8(lin(peek16(vec * 4u + 2), peek16(vec * 4u))) == 0xCF)
            return 1;
        v86_reflect(r, vec);
        return 1;
    }
    case 0xCC:                          /* INT3 */
        r->eip = (u16)(r->eip + 1);
        v86_reflect(r, 3);
        return 1;
    case 0xCE:                          /* INTO */
        r->eip = (u16)(r->eip + 1);
        if (r->eflags & EFL_OF)
            v86_reflect(r, 4);
        return 1;
    case 0xF4:                          /* HLT: idle, let another VM run */
        r->eip = (u16)(r->eip + 1);
        vm_yield(r);
        return 1;
    }
    /* MOV r32,CRn (0F 20 /r): DOS extenders read CR0 to see whether they
     * run in V86 mode (PMODE/W after VCPI said no), as EMM386 lets them.
     * They see the real CR0 (PE set: V86 mode) and CR2, 0 for the rest.
     * Writes to control registers and other privileged instructions stay
     * unhandled. */
    if (op == 0x0F && peek8(ip + 1) == 0x20 && (peek8(ip + 2) & 0xC0) == 0xC0) {
        u8 m = peek8(ip + 2);
        u32 cr = (m >> 3) & 7, val = cr == 0 ? read_cr0() : cr == 2 ? read_cr2() : 0;
        u32 *gpr[8] = { &r->eax, &r->ecx, &r->edx, &r->ebx, &r->esp, &r->ebp, &r->esi, &r->edi };
        *gpr[m & 7] = val;
        r->eip = (u16)(r->eip + 3);
        return 1;
    }
    /* LMSW AX.. (0F 01 /6), CLTS (0F 06) and MOV CR0,r32 in a VxD's
     * real-mode initialisation, which Windows runs in real mode: a check
     * for a coprocessor (VMCPD). The kernel keeps its own CR0. */
    if (op == 0x0F && vmm_in_real_init) {
        u8 b = peek8(ip + 1), m = peek8(ip + 2);
        if (b == 0x06 || (b == 0x01 && (m & 0xF8) == 0xF0) || (b == 0x22 && (m & 0xF8) == 0xC0)) {
            r->eip = (u16)(r->eip + (b == 0x06 ? 2 : 3));
            return 1;
        }
    }
    /* IN/OUT on a trapped port, with an optional operand-size prefix */
    {
        u32 len = 0;
        int size16 = 2;
        if (op == 0x66) {
            size16 = 4;
            len = 1;
            op = peek8(ip + 1);
        }
        int size = (op & 1) ? size16 : 1, ok = 0;
        switch (op) {
        case 0xE4: case 0xE5:
            ok = port_io(r, peek8(ip + len + 1), size, 0); len += 2; break;
        case 0xE6: case 0xE7:
            ok = port_io(r, peek8(ip + len + 1), size, 1); len += 2; break;
        case 0xEC: case 0xED:
            ok = port_io(r, (u16)r->edx, size, 0); len += 1; break;
        case 0xEE: case 0xEF:
            ok = port_io(r, (u16)r->edx, size, 1); len += 1; break;
        }
        if (ok) {
            r->eip = (u16)(r->eip + len);
            return 1;
        }
    }
    if (string_io(r, ip))
        return 1;
    kprintf("v86: VM %u: unhandled instruction %x %x %x at %x:%x\n", vm_cur ? vm_cur->id : 0,
            op, peek8(ip + 1), peek8(ip + 2), r->cs, r->eip);
    if (vmm_nesting())
        return 0;                   /* the kernel's own call into V86 code: a bug of ours */
    /* A DOS program did what V86 mode does not allow (a privileged
     * instruction such as LGDT: a DOS extender switching to protected
     * mode by itself, with no DPMI or VCPI it would take). As Windows 98
     * does, the program ends, not the machine: DOS function 4Ch, code
     * FFh. */
    kprintf("v86: VM %u: the program ends\n", vm_cur ? vm_cur->id : 0);
    vmouse_exit(vm_cur, vm_psp());
    vm_vcpi_end(vm_psp());
    vm_prog_end(vm_psp());
    lfn_exit(vm_psp());
    kfs_prog_end(vm_psp());
    sndarb_exit(vm_cur, vm_psp());
    r->eax = 0x4CFFu;
    r->eflags |= EFL_IF;
    v86_reflect(r, 0x21);
    return 1;
}

/* ---- calls from V86 code into the kernel ----
 * Each stub in the loader's resident area is ARPL AX,AX (63 C0), which is
 * invalid in V86 mode and raises #UD, followed by RETF (CB). */
#define MAX_CALLBACKS 80
static v86_callback callbacks[MAX_CALLBACKS];
static u32 ncallbacks;

static uptr stub_base(void) { return lin(boot.stub_seg, boot.stub_off); }

void v86_callback_alloc(v86_callback fn, u16 *seg, u16 *off)
{
    if (!v86_callback_try(fn, seg, off))
        panic("out of V86 callback stubs");
}

int v86_callback_try(v86_callback fn, u16 *seg, u16 *off)
{
    if (ncallbacks >= MAX_CALLBACKS || (ncallbacks + 1) * 4 > boot.stub_len)
        return 0;
    uptr a = stub_base() + ncallbacks * 4;
    poke8(a, 0x63);
    poke8(a + 1, 0xC0);
    poke8(a + 2, 0xCB);
    poke8(a + 3, 0x90);
    callbacks[ncallbacks] = fn;
    *seg = boot.stub_seg;
    *off = (u16)(boot.stub_off + ncallbacks * 4);
    ncallbacks++;
    return 1;
}

/* Two stubs in a row: INT vec (CD vec 90 90), then a callback stub that
 * fn takes when the interrupt's handler returns there with IRET. A V86
 * program that jumps to seg:off with an IRET frame of its own on the
 * stack makes the call and reaches fn once it is done. */
int v86_int_stub(u8 vec, v86_callback fn, u16 *seg, u16 *off)
{
    if (ncallbacks + 2 > MAX_CALLBACKS || (ncallbacks + 2) * 4 > boot.stub_len)
        return 0;
    uptr a = stub_base() + ncallbacks * 4;
    poke8(a, 0xCD);                 /* not a callback: v86_ud looks for 63h */
    poke8(a + 1, vec);
    poke8(a + 2, 0x90);
    poke8(a + 3, 0x90);
    callbacks[ncallbacks] = NULL;
    *seg = boot.stub_seg;
    *off = (u16)(boot.stub_off + ncallbacks * 4);
    ncallbacks++;
    u16 s2, o2;
    return v86_callback_try(fn, &s2, &o2);
}

int v86_ud(struct regs *r)
{
    uptr ip = lin(r->cs, r->eip), base = stub_base();
    if (ip < base || ip >= base + ncallbacks * 4 || (ip - base) % 4 || peek8(ip) != 0x63)
        return vmm_active && vmm_v86_break(r);
    callbacks[(ip - base) / 4](r);
    return 1;
}

void v86_retf(struct regs *r)
{
    r->eip = (u16)(r->eip + 2);
}

void v86_iret(struct regs *r)
{
    uptr st = r->ss << 4;
    u16 sp = (u16)r->esp;
    r->eip = peek16(st + sp);
    r->cs = peek16(st + (u16)(sp + 2));
    u16 f = peek16(st + (u16)(sp + 4));
    r->esp = (r->esp & 0xFFFF0000u) | (u16)(sp + 6);
    r->eflags = (r->eflags & 0xFFFF0000u) | (f & 0x0FD5u) | EFL_IOPL3 | 2;
}

/* ---- trapped I/O ports (see io_trap) ---- */
/* port -> hook index + 1, in pages of 256 ports: the ISA page 0-3FFh is
 * static, the others (PCI chips' I/O blocks a mini-VDD traps, often a
 * whole block of 256 ports) come from the heap when first used. Equal
 * handler pairs share one hook. */
#define MAX_PORT_HOOKS 255
static struct { port_in_fn in; port_out_fn out; } hooks[MAX_PORT_HOOKS];
static u8 low_hooks[0x400];
static u8 *hook_page[256];
static u32 nhooks;

static u32 hook_index(u16 port)     /* hook index + 1, 0 none */
{
    const u8 *pg = port < 0x400 ? low_hooks + (port & 0x300) : hook_page[port >> 8];
    return pg ? pg[port & 0xFF] : 0;
}

int v86_port_hooked(u16 port)
{
    return hook_index(port) != 0;
}

int v86_port_is(u32 port, port_in_fn in)
{
    u32 i = port < 0x10000 ? hook_index((u16)port) : 0;
    return i && hooks[i - 1].in == in;
}

void v86_port_hook_off(u16 port, port_in_fn in, port_out_fn out)
{
    u32 i;
    for (i = 0; i < nhooks; i++)
        if (hooks[i].in == in && hooks[i].out == out)
            break;
    if (i == nhooks) {
        if (nhooks >= MAX_PORT_HOOKS)
            panic("too many port hooks (port %x)", port);
        hooks[nhooks].in = in;
        hooks[nhooks++].out = out;
    }
    u8 *pg = port < 0x400 ? low_hooks + (port & 0x300) : hook_page[port >> 8];
    if (!pg) {
        pg = hook_page[port >> 8] = heap_alloc(256, 1);
        if (!pg)
            panic("no memory for port hooks");
    }
    pg[port & 0xFF] = (u8)(i + 1);
}

void v86_port_hook(u16 port, port_in_fn in, port_out_fn out)
{
    v86_port_hook_off(port, in, out);
    io_trap(port, 1);
}

/* the port is the hardware's again (Remove_IO_Handler) */
void v86_port_unhook(u16 port)
{
    u8 *pg = port < 0x400 ? low_hooks + (port & 0x300) : hook_page[port >> 8];
    if (pg)
        pg[port & 0xFF] = 0;
    io_trap(port, 0);
}

/* a trapped port's handler, for protected-mode code of a DOS VM (dpmi.c):
 * 0 if nobody hooked the port */
int v86_port_in(u16 port, int size, u32 *v)
{
    u32 i = hook_index(port);
    if (!i)
        return 0;
    *v = hooks[i - 1].in(port, size);
    return 1;
}

int v86_port_out(u16 port, int size, u32 v)
{
    u32 i = hook_index(port);
    if (!i)
        return 0;
    hooks[i - 1].out(port, v, size);
    return 1;
}

static int port_io(struct regs *r, u16 port, int size, int out)
{
    u32 i = hook_index(port);
    if (!i)
        return 0;
    i--;
    if (out) {
        u32 v = size == 1 ? (r->eax & 0xFF) : size == 2 ? (r->eax & 0xFFFF) : r->eax;
        hooks[i].out(port, v, size);
    } else {
        u32 v = hooks[i].in(port, size);
        if (size == 1)
            r->eax = (r->eax & ~0xFFu) | (v & 0xFF);
        else if (size == 2)
            r->eax = (r->eax & ~0xFFFFu) | (v & 0xFFFF);
        else
            r->eax = v;
    }
    return 1;
}

/* INS and OUTS, with REP, on a trapped port: element by element. Games
 * load the palette with REP OUTSB. */
static int string_io(struct regs *r, uptr ip)
{
    int osz = 0, asz = 0, rep = 0;
    u32 seg = r->v86_ds, n = 0;
    u8 op;
    for (;;) {
        if (n > 14)
            return 0;
        op = peek8(ip + n++);
        if (op == 0x66) osz = 1;
        else if (op == 0x67) asz = 1;
        else if (op == 0xF2 || op == 0xF3) rep = 1;
        else if (op == 0x26) seg = r->v86_es;
        else if (op == 0x2E) seg = r->cs;
        else if (op == 0x36) seg = r->ss;
        else if (op == 0x3E) seg = r->v86_ds;
        else if (op == 0x64) seg = r->v86_fs;
        else if (op == 0x65) seg = r->v86_gs;
        else break;
    }
    u32 h = hook_index((u16)r->edx);
    if (op < 0x6C || op > 0x6F || !h)
        return 0;
    h--;
    u32 size = !(op & 1) ? 1 : osz ? 4 : 2, mask = asz ? ~0u : 0xFFFF;
    u32 cnt = rep ? r->ecx & mask : 1, step = r->eflags & 0x400 ? 0u - size : size;
    int out = op >= 0x6E;
    u32 *idx = out ? &r->esi : &r->edi;
    if (!out)
        seg = r->v86_es;
    for (; cnt; cnt--) {
        u32 off = *idx & mask, v = 0;
        if (off > 0x10000 - size)
            return 0;               /* past the segment: a fault of the program */
        uptr a = (seg << 4) + off;
        if (out) {
            for (u32 i = 0; i < size; i++)
                v |= (u32)peek8(a + i) << (8 * i);
            hooks[h].out((u16)r->edx, v, (int)size);
        } else {
            v = hooks[h].in((u16)r->edx, (int)size);
            for (u32 i = 0; i < size; i++)
                poke8(a + i, (u8)(v >> (8 * i)));
        }
        *idx = (*idx & ~mask) | ((*idx + step) & mask);
        if (rep)
            r->ecx = (r->ecx & ~mask) | ((cnt - 1) & mask);
    }
    r->eip = (u16)(r->eip + n);
    return 1;
}

NORETURN void v86_enter_dos(void)
{
    static struct regs init;        /* VM 1's first client registers */
    init.eip = boot.rm_ip;
    init.cs = boot.rm_cs;
    init.eflags = EFL_VM | EFL_IOPL3 | EFL_IF | 2;
    init.esp = boot.rm_sp;
    init.ss = boot.rm_ss;
    init.v86_es = boot.rm_ds;
    init.v86_ds = boot.rm_ds;
    /* 16 spare bytes above a ring-3 frame hold the V86 segment fields, so a
     * frame from a DPMI client can be turned into a V86 frame in place. */
    tss_set_esp0((u32)boot_stack_top - 16);
    vm_init();
    vpic_init();
    vtd_init();
    vdmad_init();
    xms_init();
    dpmi_init();
    registry_boot();                /* where SYSTEM.DAT, USER.DAT are */
    registry_hives_early();         /* the settings (vmm_getenv) for what follows */
    con_settings();                 /* a panic restarts the machine (console.c) */
    com_init();                     /* the serial port (com.c) */
    kfs_init();                     /* the disks the kernel serves itself */
    swap_init();                    /* the swap file's settings (made when first needed) */
    klog_init();                    /* C:\W98RW.LOG (klog.c) */
    ems_init();                     /* EMS and upper memory blocks (settings: registry) */
    sndarb_init();                  /* the sound card between WINMM and DOS VMs */
    apm_init();                     /* the APM BIOS (settings: registry) */
    vmm_init(&init);                /* VxDs, if the loader brought any */
    kfs_v86_reserve();              /* the kernel's own global V86 data, */
    dpmi_v86_reserve();
    vmm_gv86_close();               /* then the loader keeps what was used */
    registry_hives();               /* SYSTEM.DAT, USER.DAT from the loader */
    kfs_codepage();                 /* upper case of file names by the code page set there */
    kprintf("v86: entering VM 1 at %x:%x\n", init.cs, init.eip);
    enter_v86_frame(&init.eip);
}
