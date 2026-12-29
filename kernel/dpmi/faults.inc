/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* ----------------------------------------------------- traps from ring 3 */

/* Remembers the frame of the code a hardware interrupt stopped (eip..esp:
 * before the frames were pushed; at: esp with its copy on top). The
 * oldest go when the client never returns from that many. */
static void irqf_save(u32 eip, u32 cs, u32 fl, u32 ss, u32 esp, u32 at)
{
    if (H->nirqf == MAX_IRQF) {
        for (u32 i = 1; i < MAX_IRQF; i++)
            H->irqf[i - 1] = H->irqf[i];
        H->nirqf--;
    }
    H->irqf[H->nirqf++] = (struct irq_frame){ eip, cs, fl, ss, esp, at };
}

/* A client code selector the interrupted code could have run in. */
static int irq_cs_ok(u32 cs)
{
    return (cs & 3) == 3 && ((cs & 4) || cs == SEL_HOSTCODE || is_host16(cs));
}

/* STUB_IRQRET: back to the code the interrupt stopped. That frame is on
 * the client stack, where the handler's IRET leaves esp; a handler that
 * switched stacks and came back on another one (or wrote over the frame)
 * would send the client to a selector it never ran in, so the host's own
 * copy is used then. */
static void irq_return(struct regs *r)
{
    int k = (int)H->nirqf - 1;
    while (k >= 0 && !(H->irqf[k].ss == (r->ss & 0xFFFF) && H->irqf[k].at == r->esp))
        k--;
    if (k >= 0) {
        H->nirqf = (u32)k;          /* frames above it were abandoned */
        u32 eip0 = r->eip;
        pm_pop_iret(r, 1);
        if (r->eip != eip0 && irq_cs_ok(r->cs))
            return;
    } else if (!H->nirqf) {
        pm_pop_iret(r, 1);
        return;
    } else {
        k = (int)--H->nirqf;
    }
    const struct irq_frame *f = &H->irqf[k];
    if (!H->irqf_bad) {
        kprintf("dpmi: interrupt handler left a bad frame (%x:%x at %x:%x), back to %x:%x\n",
                r->cs, r->eip, r->ss, r->esp, f->cs, f->eip);
        H->irqf_bad = 1;
    }
    r->eip = f->eip;
    r->cs = f->cs;
    r->ss = f->ss;
    r->esp = f->esp;
    vif_set(f->eflags & EFL_IF);
    r->eflags = pm_fl((f->eflags & ~(EFL_VM | EFL_NT)) | 2);
}

/* A 16-bit handler (a Win16 driver's, set with 0205h) of the system
 * client takes a hardware interrupt. In Windows 98 the system VM's client
 * is 16-bit: the handler gets a 16-bit frame on a 16-bit stack and returns
 * with a 16-bit IRET. Here it runs on the 16-bit stack it interrupted, or
 * on a stack of its own when it stopped 32-bit code, and its IRET lands on
 * STUB_IRQ16 (in the 16-bit host stub segment), which puts back the
 * interrupted state. The handler's EOI goes to the real PIC (IOPL 3), not
 * to VPICD as in Windows, so the end of the handler counts as the virtual
 * EOI: a VxD that virtualizes the IRQ gets its EOI_Proc then.
 *
 * The client may be down in real mode (DOS works for it, r is a V86
 * frame): the handler gets the interrupt all the same (dpmi_rm_irq), on
 * the stack of its own, with the FS of the thread that made the call. */
#define IRQ16_STACK 0x2000
static u32 irq16_lin;               /* the stack: one, kept from client to client */
static int irq16_push(struct regs *r, u8 vec)
{
    int v86 = (r->eflags & EFL_VM) != 0;
    u16 hs = (u16)H->pmvec_sel[vec];
    /* A DOS extender in VM 1 can install USE16 code that still expects
     * a 32-bit DPMI frame (DOS/4GW returns with IRETD). Only the
     * Windows client, identified by KERNEL32's exception dispatcher,
     * runs Win16 interrupt handlers on behalf of 32-bit programs. */
    if (H->cl.bits32 && !H->exc_eip)
        return 0;
    if (DOSHOST || !sel_host16 || sel_big(hs) || H->ni16 == NELEM(H->i16))
        return 0;
    u16 ss;
    u32 sp;
    if (v86) {                      /* one level: the stack may be in use */
        for (u32 i = 0; i < H->ni16; i++)
            if (H->i16[i].own)
                return 0;
    }
    if (!v86 && !sel_big((u16)r->ss) && r->eip <= 0xFFFF) {
        ss = (u16)r->ss;
        sp = LO16(r->esp);
        if (sp < 64)
            return 0;
    } else {
        if (!H->irq16_sel) {
            if (!irq16_lin) {
                u32 f = frame_alloc_contig(IRQ16_STACK / 4096);
                if (!f)
                    return 0;
                irq16_lin = (u32)P2V(f);
                mm_user_range(irq16_lin, IRQ16_STACK);
            }
            /* host_sel: a program that a client started ends before it */
            H->irq16_sel = host_sel(irq16_lin, IRQ16_STACK - 1, 0xF2, 0);
            if (!H->irq16_sel)
                return 0;
        }
        ss = H->irq16_sel;
        sp = IRQ16_STACK - 16;
    }
    H->i16[H->ni16] = (struct irq16_frame){ r->eip, r->cs, r->eflags, r->ss, r->esp, irq_of(vec),
                                            ss == H->irq16_sel, (u8)v86 };
    u32 fl = cur_flags(r);
    if (v86) {
        H->irq16_rm = *r;
        r->ds = r->es = r->gs = 0;
        r->fs = H->depth ? H->ctxs[H->depth - 1].pm.fs : 0;
        r->eflags = pm_fl(fl & ~(EFL_VM | EFL_NT)) | 2;
        r->esp = 0;
    }
    H->ni16++;
    uptr base = sel_base(ss);
    sp -= 6;
    poke16(base + sp, STUB_IRQ16);
    poke16(base + sp + 2, sel_host16);
    poke16(base + sp + 4, (u16)fl);
    r->ss = ss;
    r->esp = sp;
    r->eflags &= ~(EFL_IF | EFL_TF);
    r->cs = hs;
    r->eip = H->pmvec_off[vec];
    return 1;
}

static void irq16_return(struct regs *r)
{
    if (!H->ni16) {
        client_terminate(r, 0xFF);
        return;
    }
    const struct irq16_frame *f = &H->i16[--H->ni16];
    if (f->v86) {
        *r = H->irq16_rm;
    } else {
        r->eip = f->eip;
        r->cs = f->cs;
        r->eflags = f->eflags;
        r->ss = f->ss;
        r->esp = f->esp;
    }
    if (f->irq < 16)
        vpicd_handler_done(f->irq);
}

int dpmi_irq(struct regs *r, u8 vec)
{
    if (!is_default(vec)) {
        if (irq16_push(r, vec))
            return 1;
        int ok;
        if (DOSHOST) {
            /* two frames: the interrupted code's, and one that returns to
             * STUB_IRQRET, which takes the first one off with its vif */
            u32 eip = r->eip, cs = r->cs, fl = cur_flags(r), ss = r->ss, esp = r->esp;
            ok = pm_push_int(r, SEL_HOSTCODE, STUB_IRQRET);
            if (ok) {
                irqf_save(eip, cs, fl, ss, esp, r->esp);
                vif_set(0);
                pm_push_int(r, H->pmvec_sel[vec], H->pmvec_off[vec]);
            }
        } else {
            ok = pm_push_int(r, H->pmvec_sel[vec], H->pmvec_off[vec]);
        }
        /* a client that ended on its bad stack leaves the interrupt to
         * the real-mode handler (its EOI); the keyboard's was answered
         * in vm.c */
        if (!ok && (r->eflags & EFL_VM) && vec != vpic_vector(1))
            v86_reflect(r, vec);
        return 1;
    }
    if (!reflect_int(r, vec, done_irq))
        panic("dpmi: cannot reflect IRQ");
    return 1;
}

/* mapped memory below the kernel, for the fault report */
static int readable(uptr lin, u32 n) { return mm_mapped_range(lin, n); }

static void client_fault_end(struct regs *r);

/* DPMI 0.9 exception handlers (0202h/0203h). The handler is called with
 * a frame on the client's stack: the return address (the host's
 * STUB_EXCRET, for a far return), the error code, then CS:EIP, EFLAGS and
 * SS:ESP of the fault, dwords for a 32-bit client and words for a 16-bit
 * one. It returns with RETF, and the host resumes at the frame's CS:EIP,
 * EFLAGS and SS:ESP, which it may have changed; or it chains to the
 * handler 0202h gave it (the host's). A DOS extender's handler so passes
 * a divide error on to the program's own INT 0 handler: System Shock's
 * 3D code divides by zero now and then and has one. */
static int dpmi_exc_push(struct regs *r)
{
    u32 n = r->vec;
    if (n >= N_EXC || !H->exc_hsel[n] || (r->eflags & EFL_VM) || (r->cs & 3) != 3)
        return 0;
    u16 ss = (u16)r->ss;
    u32 sp = r->esp;
    if (H->exc_sel && (ss | 3) != (H->exc_sel | 3)) {
        ss = H->exc_sel;            /* the locked stack; a nested fault stays on it */
        sp = UP_STACK - 16;
    }
    uptr base = sel_base(ss);
    int big = sel_big(ss), w = H->cl.bits32 ? 4 : 2;
    sp = seg_off(big, sp);
    u32 low = sp - 8 * (u32)w;
    if ((!big && (sp < 8u * (u32)w || low > 0x10000 - 8u * (u32)w)) || !client_mem(base + low, 8u * (u32)w, 1))
        return 0;
    u32 f[8] = { STUB_EXCRET, SEL_HOSTCODE, r->err, r->eip, r->cs, cur_flags(r), r->esp, r->ss };
    for (u32 i = 0; i < 8; i++) {
        if (w == 4)
            poke32(base + low + i * 4, f[i]);
        else
            poke16(base + LO16(low + i * 2), (u16)f[i]);
    }
    r->esp = big ? low : (ss == (u16)r->ss ? r->esp & 0xFFFF0000u : 0) | LO16(low);
    r->ss = ss;
    r->cs = H->exc_hsel[n];
    r->eip = H->exc_hoff[n];
    r->eflags &= ~EFL_TF;
    return 1;
}

/* Back from a client's exception handler (at STUB_EXCRET, the return
 * address popped: SS:ESP at the error code), or (host: the handler
 * chained to STUB_EXC + n * 4, SS:ESP at the return address) the host's
 * own handling of exception n: exceptions 0-5 and 7 go on to the
 * client's protected-mode interrupt handler if it set one, as an
 * interrupt at the faulting instruction; anything else ends the client. */
static void dpmi_exc_back(struct regs *r, int host, u32 n)
{
    uptr base = sel_base((u16)r->ss);
    int big = sel_big((u16)r->ss), w = H->cl.bits32 ? 4 : 2;
    u32 sp = seg_off(big, r->esp) + (host ? 2u * (u32)w : 0);
    if (!client_mem(base + seg_off(big, sp), 6u * (u32)w, 0)) {
        client_bad_mem(r, base + sp, 0);
        return;
    }
    u32 f[6];
    for (u32 i = 0; i < 6; i++)
        f[i] = w == 4 ? peek32(base + sp + i * 4) : peek16(base + LO16(sp + i * 2));
    r->err = f[0];
    r->eip = f[1];
    r->cs = f[2] & 0xFFFF;
    u32 fl = w == 4 ? f[3] : (r->eflags & 0xFFFF0000u) | f[3];
    r->esp = w == 4 ? f[4] : (r->esp & 0xFFFF0000u) | f[4];
    r->ss = f[5] & 0xFFFF;
    if ((r->cs & 3) != 3 || (r->ss & 3) != 3) {     /* the handler wrote nonsense */
        r->vec = 13;
        client_fault_end(r);
        return;
    }
    if (DOSHOST)
        vif_set(fl & EFL_IF);
    r->eflags = pm_fl((fl & 0x0CD5u) | 2) & ~(EFL_VM | EFL_NT);
    if (!host)
        return;
    r->vec = n;
    if ((n <= 5 || n == 7) && !is_default(n)) {
        pm_push_int(r, H->pmvec_sel[n], H->pmvec_off[n]);
        return;
    }
    client_fault_end(r);
}

/* A fault of the client that nothing above took: KERNEL32's exception
 * dispatcher gets it (a Win32 program: its process ends, or its handler
 * goes on), else the client's DPMI exception handler; with neither the
 * client ends with the usual report. */
static COLD void client_fault(struct regs *r)
{
    if (exc_deliver(r) || dpmi_exc_push(r))
        return;
    client_fault_end(r);
}

/* No handler of the client's takes the exception: the report, and the
 * client ends. */
static COLD void client_fault_end(struct regs *r)
{
    static const char *const names[] = { "divide error", "debug", "NMI", "breakpoint",
        "overflow", "bound", "invalid opcode", "no FPU", "double fault", "?",
        "invalid TSS", "segment not present", "stack fault", "general protection",
        "page fault" };
    kprintf("dpmi: client %s at %x:%p err %x\n", r->vec < 15 ? names[r->vec] : "exception",
            r->cs, r->eip, r->err);
    dump_regs(r);
    uptr ip = sel_ptr((u16)r->cs, r->eip);
    /* the usual fault report: selectors, the top of the stack and the
     * code bytes at the fault address (docs/CLEANROOM.md, "Fault reports") */
    kprintf("sregs: ds=%x es=%x fs=%x gs=%x ss:esp=%x:%p\n", r->ds, r->es, r->fs, r->gs, r->ss, r->esp);
    {
        u16 ss_[4] = { (u16)r->ds, (u16)r->es, (u16)r->fs, (u16)r->gs };
        for (int i = 0; i < 4; i++) {
            u64 *d = sel_desc(ss_[i]);
            if (d)
                kprintf("  %x: base %x limit %x attr %x\n", ss_[i], desc_base(*d),
                        (u32)((*d & 0xFFFF) | ((*d >> 32) & 0xF0000)), (u32)((*d >> 40) & 0xF0FF));
        }
    }
    uptr sp = sel_ptr((u16)r->ss, r->esp);
    for (u32 i = 0; i < (dpmi_trace > 0 ? 64u : 8u) && readable(sp + 2 * i, 16); i += 8)
        kprintf("stack: %x %x %x %x %x %x %x %x\n", peek16(sp + 2 * i), peek16(sp + 2 * i + 2),
                peek16(sp + 2 * i + 4), peek16(sp + 2 * i + 6), peek16(sp + 2 * i + 8),
                peek16(sp + 2 * i + 10), peek16(sp + 2 * i + 12), peek16(sp + 2 * i + 14));
    if (readable(ip, 8))
        kprintf("code: %x %x %x %x %x %x %x %x\n", peek8(ip), peek8(ip + 1), peek8(ip + 2), peek8(ip + 3),
                peek8(ip + 4), peek8(ip + 5), peek8(ip + 6), peek8(ip + 7));
    client_terminate(r, 0xFF);
}

/* The CPU will take the frame: IRET to a CS, EIP or SS that is not good
 * enough for ring 3 faults in the kernel. */
static int frame_ok(const struct regs *r)
{
    u32 cs, ss, lim;
    __asm__ ("xorl %0, %0\n larl %1, %0" : "=&r"(cs) : "rm"(r->cs) : "cc");
    __asm__ ("xorl %0, %0\n larl %1, %0" : "=&r"(ss) : "rm"(r->ss) : "cc");
    __asm__ ("xorl %0, %0\n lsll %1, %0" : "=&r"(lim) : "rm"(r->cs) : "cc");
    /* present, ring 3 (or conforming) code; present, ring 3, writable data */
    return (cs & 0x9800) == 0x9800 && ((cs & 0x6000) == 0x6000 || (cs & 0x0400)) &&
           (r->ss & 3) == 3 && (ss & 0xFA00) == 0xF200 && r->eip <= lim;
}

/* Before the return to the client (cpu.c). A program that lost its stack
 * can hand the host any frame (its IRET through a default handler, its
 * exception handler's answer). A DOS program ends, as on Windows 98 SE
 * ("illegal operation"); of a Win32 program its process. */
void dpmi_check_frame(struct regs *r)
{
    if (frame_ok(r))
        return;
    r->cs |= 3;
    r->vec = 13;
    r->err = r->cs & 0xFFFC;
    if (DOSHOST || !exc_deliver(r) || !frame_ok(r))
        client_fault_end(r);
}

/* The "MS-DOS" extensions' entry (INT 2Fh AX=168Ah): AX=0100h gives in AX
 * a ring-3 selector for the client's LDT, AX=0 the version 0100h; CF set
 * for anything else. RTM only reads its descriptors through it, so a DOS
 * VM's is read-only (our choice). A Win16 driver writes a flat code
 * descriptor of its own (3dfx, win16-display.md). The LDT's
 * pages are open to ring 3 until the host goes, and the selector's limit
 * follows its size (ldt.inc). */
static void msdos_call(struct regs *r)
{
    if (LO16(r->eax) == 0) {
        SET16(r->eax, 0x0100);
        set_cf(r, 0);
        return;
    }
    if (!DOSHOST)
        vmm_open_to_ring3();        /* its flat descriptor is for the VxDs' memory */
    if (LO16(r->eax) != 0x0100) {
        set_cf(r, 1);
        return;
    }
    if (!H->ldt_sel) {
        H->ldt_sel = host_sel((u32)H->ldt, H->ldt_n * 8 - 1, DOSHOST ? 0xF0 : 0xF2, 0);
        if (H->ldt_sel && !H->ldt_shared) {
            mm_user_share((u32)H->ldt, H->ldt_n * 8);
            H->ldt_shared = 1;
        }
    }
    if (H->ldt_sel)
        SET16(r->eax, H->ldt_sel | 3);
    set_cf(r, !H->ldt_sel);
}

/* INT 33h AX=000Ch of a 16-bit DOS client: its handler ES:DX is called
 * from protected mode, with the driver's registers, as under Windows (the
 * driver in real mode gets a callback stub instead; the handler's RETF
 * ends the driver's far call). 1: done or on its way to the driver. */
static void done_mouse(struct regs *r, const struct regs *v, struct ctx *c)
{
    u32 dx = r->edx;
    done_int(r, v, c);
    r->edx = dx;
    if (H->xl.stub)
        pm_pop_iret(r, 0);
}

static int mouse_call(struct regs *r, int stub)
{
    if (!DOSHOST || H->cl.bits32 || LO16(r->eax) != 0x000C)
        return 0;
    int set = LO16(r->ecx) && (LO16(r->es) & ~3);
    if (set && !H->mouse_cb)
        for (u32 i = 0; i < n_rmcb; i++)
            if (!H->rmcb[i].sel) {
                H->rmcb[i].sel = 0xFFFF;    /* taken: the mouse handler's */
                H->mouse_cb = (u8)(i + 1);
                break;
            }
    if (set && !H->mouse_cb)
        return 0;
    if (set) {
        H->mouse_sel = LO16(r->es) | 3;
        H->mouse_off = LO16(r->edx);
    }
    H->xl.stub = (u8)stub;
    if (!reflect_int(r, 0x33, done_mouse)) {
        client_terminate(r, 0xFF);
        return 1;
    }
    r->v86_es = set ? rmcb_seg : 0;
    SET16(r->edx, set ? rmcb_off0 + (H->mouse_cb - 1) * 4 : 0);
    return 1;
}
