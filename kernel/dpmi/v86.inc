/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* --------------------------------------------- client <-> V86 switching */

static void go_v86(struct regs *r, u16 cs, u16 ip, u16 ss, u16 sp, u16 ds, u16 es)
{
    r->eflags = (r->eflags & 0x0CD5u) | EFL_VM | EFL_IOPL3 | 2;
    r->cs = cs;
    r->eip = ip;
    r->ss = ss;
    r->esp = sp;
    r->v86_ds = ds;
    r->v86_es = es;
    r->v86_fs = 0;
    r->v86_gs = 0;
    r->ds = r->es = r->fs = r->gs = 0;
}

static void v86_push16(struct regs *r, u16 v)
{
    u16 sp = (u16)(r->esp - 2);
    poke16(((uptr)r->ss << 4) + sp, v);
    SET16(r->esp, sp);
}

/* A V86 frame for running real mode code on behalf of the protected mode
 * client (a VxD's Exec_Int while the client is in protected mode): the
 * client's private stack below the levels in use. 0 if there is none. */
int dpmi_v86_frame(struct regs *v)
{
    if (!H->cl.privseg || H->depth >= MAX_DEPTH)
        return 0;
    memset(v, 0, sizeof *v);
    v->eflags = EFL_IF;
    go_v86(v, 0, 0, H->cl.privseg, (u16)(PRIV_PARAS * 16 - H->depth * 0x100), H->cl.privseg, H->cl.privseg);
    return 1;
}

/* Saves the client state and continues in V86 at cs:ip with an IRET (or,
 * if far, RETF) frame that leads back to our return stub. */
int to_rm(struct regs *r, done_fn done, u16 cs, u16 ip, int iret)
{
    if (H->depth >= MAX_DEPTH) {
        kprintf("dpmi: real-mode nesting too deep\n");
        return 0;
    }
    struct ctx *c = &H->ctxs[H->depth++];
    c->pm = *r;
    c->done = done;
    u16 flags = (u16)cur_flags(r);
    go_v86(r, cs, ip, H->cl.privseg, (u16)(PRIV_PARAS * 16 - (H->depth - 1) * 0x100),
           H->cl.privseg, H->cl.privseg);
    if (iret)
        v86_push16(r, flags);
    v86_push16(r, ret_seg);
    v86_push16(r, ret_off);
    r->eflags &= ~(EFL_IF | EFL_TF);
    if (flags & EFL_IF)
        r->eflags |= iret ? 0 : EFL_IF;
    return 1;
}

int reflect_int(struct regs *r, u8 vec, done_fn done)
{
    if (vec == 0x10 && i10_seg && (DOSHOST || (vdd_ports_taken() && !(r->eax & 0xFF00))))
        return to_rm(r, done, i10_seg, i10_off, 1);
    if (vec == 0x16 && i16_seg && DOSHOST) {
        if (!to_rm(r, done, i16_seg, i16_off, 1))
            return 0;
        r->eflags |= EFL_IF;        /* as the BIOS sets it: the key comes by an IRQ */
        return 1;
    }
    return to_rm(r, done, peek16(vec * 4u + 2), peek16(vec * 4u), 1);
}

/* the same for an INT 21h the client makes itself: long file names
 * (AH=71h) and the times of files (AH=57h), which the kernel does at V86
 * code's INT 21h, are done here as at INT 31h AX=0300h */
static int reflect21(struct regs *r, done_fn done)
{
    if (!reflect_int(r, 0x21, done))
        return 0;
    if ((r->eax & 0xFF00) == 0x7100 || (r->eax & 0xFF00) == 0x5700)
        lfn_int21_entry(r);
    else {
        winx_int21_entry(r);        /* a Windows program from a DOS VM */
        dstd_int21_entry(r);        /* a standard handle of a Win32 process */
    }
    return 1;
}

/* Return stub hit in V86: restore the client and post-process. */
static void host_end(void);
static void rmcb_alloc(struct regs *r);
static void rmcb_free(struct regs *r);
/* Interrupts and callbacks from real mode go up to the client (0303h,
 * an IRQ in V86 mode to its protected-mode handler): a DOS VM's client,
 * and the DOS program the desktop handed the machine to (dosrun_out),
 * which runs in the system VM's host. DOS/4GW without 0303h passes
 * real-mode interrupts up by switching modes itself (LGDT in V86 mode:
 * Duke Nukem 3D's sound IRQ). The desktop's own client needs neither.
 */
#define UPCALLS (DOSHOST || handed_over())

static void rm_return(struct regs *r)
{
    if (handed_over() && !H->active && !H->depth)
        dosrun_back();              /* the program that had the machine has ended */
    if (!H->depth)
        panic("dpmi: return stub without a pending call");
    struct ctx *c = &H->ctxs[--H->depth];
    struct regs v = *r;
    *r = c->pm;
    if (c->done)
        c->done(r, &v, c);
    ct_trap_over(r);
}


static void done_int(struct regs *r, const struct regs *v, struct ctx *c)
{
    (void)c;
    int idle = LO16(r->eax) == 0x1680;  /* the call's AX: no trace for the idle call */
    r->eax = v->eax; r->ebx = v->ebx; r->ecx = v->ecx; r->edx = v->edx;
    r->esi = v->esi; r->edi = v->edi; r->ebp = v->ebp;
    r->eflags = (r->eflags & ~FLAG_MASK) | (v->eflags & FLAG_MASK);
    if (dpmi_trace > 0 && !idle)
        kprintf("dpmi:  -> ax=%x bx=%x cx=%x dx=%x si=%x di=%x es=%x cf=%u\n", v->eax, v->ebx, v->ecx, v->edx, v->esi, v->edi, v->v86_es, v->eflags & 1);
}

/* INT 21h AH=51h/62h of a 16-bit client: the PSP as a selector, as
 * Windows gives it (Borland's RTM keeps it in a segment register) */
static void done_psp(struct regs *r, const struct regs *v, struct ctx *c)
{
    done_int(r, v, c);
    u16 sel = seg_sel(LO16(v->ebx));
    if (sel)
        SET16(r->ebx, sel | 3);
}

/* INT 21h AH=50h/51h/62h of a 16-bit DOS client: the PSP is a selector
 * in protected mode, as in Windows (Borland's RTM sets the PSP of the
 * program it loads and keeps it in a segment register). 50h: BX becomes
 * the segment; 1 for 51h/62h, whose result becomes a selector. */
static int psp_call(struct regs *r)
{
    u8 ah = (u8)(r->eax >> 8);
    if (!DOSHOST || H->cl.bits32)
        return 0;
    if (ah == 0x51 || ah == 0x62)
        return 1;
    if (ah == 0x50) {
        u64 *d = sel_desc((u16)r->ebx);
        if (d && desc_base(*d) < 0x100000 && !(desc_base(*d) & 15))
            SET16(r->ebx, desc_base(*d) >> 4);
    }
    return 0;
}

static void done_irq(struct regs *r, const struct regs *v, struct ctx *c)
{
    (void)r; (void)v; (void)c;
}

static void client_fault(struct regs *r);
static u32 fault_addr;              /* CR2 of the page fault being delivered */

/* n bytes at lin are the client's to read (or write): below the kernel,
 * not the VxDs' views of the VMs, and mapped for ring 3. Checked before
 * the host touches a client stack or structure on paths where a fault of
 * the host itself could not be turned into the client's (an interrupt
 * delivered at a VM switch, the return from a real-mode call). */
int client_mem(uptr lin, u32 n, int write)
{
    if (lin + n < lin || lin + n > KBASE - 0x100 ||
        (lin + n > CLIENT_LIN_END && lin < SHARED_LIN_BASE))
        return 0;
    for (uptr p = lin & ~0xFFFu; p < lin + n; p += 0x1000)
        if (!mm_user_access(p, write))
            return 0;
    return 1;
}

/* A 16-bit VxD API can return data below the caller's SP. If the buffer
 * includes part of the far call frame, finish the return before copying
 * (see the Windows 98 VDD test in docs/cleanroom/vdd.md). Otherwise the
 * PM stub's ordinary RETF does the return. */
COLD void *dpmi_pm_output(struct regs *r, u32 bytes)
{
    u64 *data = sel_desc((u16)r->es);
    u32 off = LO16(r->edi);
    if (!data || ((*data >> 40) & 0xFE) != 0xF2 || !bytes ||
        bytes > 0x10000 - off || off + bytes - 1 > desc_limit(*data))
        return NULL;
    uptr p = desc_base(*data) + off;
    if (!client_mem(p, bytes, 1))
        return NULL;
    int big = sel_big((u16)r->ss);
    u32 sp = seg_off(big, r->esp);
    uptr frame = sel_base((u16)r->ss) + sp;
    if (p < frame + 4 && frame < p + bytes) {
        if ((!big && sp > 0xFFFC) || !client_mem(frame, 4, 0))
            return NULL;
        u16 ip = peek16(frame), cs = peek16(frame + 2);
        u64 *code = sel_desc(cs);
        if ((cs & 3) != 3 || !code || ((*code >> 40) & 0xFC) != 0xF8 || ip > desc_limit(*code))
            return NULL;
        r->cs = cs;
        r->eip = ip;
        set_off(&r->esp, big, sp + 4);
    }
    return (void *)p;
}

/* The client's stack or structure at lin cannot be used: its page fault */
static void client_bad_mem(struct regs *r, uptr lin, int write)
{
    kprintf("dpmi: bad client memory at %p (to be %s by the host, for the client at %x:%p)\n",
            lin, write ? "written" : "read", r->cs, r->eip);
    r->vec = 14;
    r->err = write ? 6 : 4;
    fault_addr = lin;
    client_fault(r);
}

/* Pushes an interrupt frame on the client stack and enters sel:off.
 * 0: the stack cannot take it, and the client got a page fault instead. */
static int pm_push_frame(struct regs *r, u32 sel, u32 off, int bits32)
{
    uptr base = sel_base((u16)r->ss);
    int big = sel_big((u16)r->ss);
    u32 sp = seg_off(big, r->esp);
    u32 n = bits32 ? 12 : 6, low = seg_off(big, sp - n);
    if ((!big && low > 0x10000 - n) || !client_mem(base + low, n, 1)) {
        client_bad_mem(r, base + low, 1);
        return 0;
    }
    u32 fl = cur_flags(r);
    if (bits32) {
        sp -= 12;
        poke32(base + sp, r->eip);
        poke32(base + sp + 4, r->cs);
        poke32(base + sp + 8, fl);
    } else {
        sp -= 6;
        poke16(base + LO16(sp), (u16)r->eip);
        poke16(base + LO16(sp + 2), (u16)r->cs);
        poke16(base + LO16(sp + 4), (u16)fl);
    }
    set_off(&r->esp, big, sp);
    /* a DOS VM's client: a software interrupt leaves vif as it is (the
     * handler's IRET could not set it again) */
    r->eflags &= DOSHOST ? ~EFL_TF : ~(EFL_IF | EFL_TF);
    r->cs = sel;
    r->eip = off;
    return 1;
}

static int pm_push_int(struct regs *r, u32 sel, u32 off)
{
    return pm_push_frame(r, sel, off, H->cl.bits32);
}

/* The software interrupts Win16 display drivers hook: 2Fh (screen
 * switches) and 10h (TGIUL95.DRV: a mode set by others) */
static int win16_vec(u32 vec) { return vec == 0x2F || vec == 0x10; }

/* A hook in a Win16 driver executes IRET even though its enclosing DPMI
 * client (W16HOST) is 32-bit. The host's INT 21h thunk has its own IRETD
 * convention. */
static int win16_mux(const struct regs *r, u32 vec)
{
    return win16_vec(vec) && !DOSHOST && H->as_tab[H->cur_as].i21_sel &&
           !sel_big((u16)r->ss) && !sel_big((u16)H->pmvec_sel[vec]);
}

/* IRET from the client stack (used after a default host vector stub).
 * hw: the vector is a hardware interrupt's, so the interrupted code gets
 * its own flags back from the frame; else the arithmetic flags are the
 * handler's result (CF of INT 21h and so on). */
static void pm_pop_frame(struct regs *r, int hw, int bits32)
{
    uptr base = sel_base((u16)r->ss);
    int big = sel_big((u16)r->ss);
    u32 sp = seg_off(big, r->esp);
    u32 keep = r->eflags & FLAG_MASK;
    u32 n = bits32 ? 12 : 6;
    if ((!big && sp > 0x10000 - n) || !client_mem(base + sp, n, 0)) {
        client_bad_mem(r, base + sp, 0);
        return;
    }
    if (bits32) {
        r->eip = peek32(base + sp);
        r->cs = peek32(base + sp + 4) & 0xFFFF;
        r->eflags = peek32(base + sp + 8);
        sp += 12;
    } else {
        r->eip = peek16(base + LO16(sp));
        r->cs = peek16(base + LO16(sp + 2));
        SET16(r->eflags, peek16(base + LO16(sp + 4)));
        sp += 6;
    }
    if (DOSHOST)
        vif_set(r->eflags & EFL_IF);
    if (hw)
        keep = r->eflags & FLAG_MASK;
    r->eflags = pm_fl((r->eflags & ~FLAG_MASK) | keep | 2) & ~(EFL_VM | EFL_NT);
    set_off(&r->esp, big, sp);
}

void pm_pop_iret(struct regs *r, int hw)
{
    pm_pop_frame(r, hw, H->cl.bits32);
}

/* The hardware interrupt the client sees at vec, 16 for none */
static u32 irq_of(u32 vec)
{
    u32 i = 0;
    while (i < 16 && vpic_vector(i) != vec)
        i++;
    return i;
}

/* The client chained to the host's default handler of a vector (r: at
 * the stub, whose offset is the vector times 4). For a software interrupt
 * the real-mode handler's registers and arithmetic flags are its result.
 * A hardware interrupt has no result: the code it interrupted gets its
 * registers and flags back as they were, whatever the real-mode handler
 * (the BIOS's 32-bit code among them) left in them. Else a failed 0501h
 * (CF set) looked as if it had worked, and System Shock, whose timer
 * handler chains down, divided by a register the BIOS had cleared. */
static void done_stub(struct regs *r, const struct regs *v, struct ctx *c)
{
    u32 vec = r->eip / 4;
    int hw = irq_of(vec) < 16;
    if (!hw)
        done_int(r, v, c);
    /* A Win16 hook may jump to the old vector with its frame intact. */
    pm_pop_frame(r, hw, H->cl.bits32 && !win16_mux(r, vec));
}

/* the same through the default handler the client chained to */
static void done_stub_psp(struct regs *r, const struct regs *v, struct ctx *c)
{
    done_psp(r, v, c);
    pm_pop_iret(r, 0);
}

static int default_in(const struct dpmi_host *h, u32 vec)
{
    return h->pmvec_sel[vec] == SEL_HOSTCODE && h->pmvec_off[vec] == vec * 4;
}

static int is_default(u32 vec) { return default_in(H, vec); }

/* the system client hooked the vector in protected mode */
int dpmi_sys_handler(u8 vec)
{
    return host0.active && !default_in(&host0, vec);
}
