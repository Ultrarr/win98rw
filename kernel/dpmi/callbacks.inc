/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

int dpmi_vm_client(struct vm *v)
{
    const struct dpmi_host *h = v->dh ? v->dh : v == dpmi_vm ? &host0 : NULL;
    return !h || !h->active ? 0 : h->cl.bits32 ? 3 : 1;
}

int dpmi_vif(const struct regs *r) { return cur_if(r); }

int dpmi_direct(const struct regs *r) { return !(r->eflags & EFL_VM) && !DOSHOST; }

/* The timer, in a DOS VM's client: a vif off for VIF_LOST_MS is taken as
 * an IF that POPF or IRET meant to set (our choice); the VM would get no
 * interrupt again. */
void dpmi_vif_watch(struct regs *r)
{
    if (!DOSHOST || !H->active || H->vif || (r->eflags & EFL_VM) ||
        vtd_ms_seen() - H->vif_off_ms < VIF_LOST_MS)
        return;
    if (!H->vif_lost)
        kprintf("dpmi: VM %u: interrupts off for %u ms in protected mode (at %x:%p), turned on\n",
                H->vm->id, vtd_ms_seen() - H->vif_off_ms, r->cs, r->eip);
    H->vif_lost = 1;
    H->vif = 1;
    if_steps_end(r);
}

/* Protected-mode code on the locked stack, for an interrupt or a callback
 * that came while the VM ran real-mode code (r, a V86 frame): r becomes
 * the call of sel:off with an IRET frame that leads to the host stub
 * `stub`, interrupts off. The real-mode registers wait in H->up. 0 if
 * the levels are used up. */
static int up_enter(struct regs *r, u16 sel, u32 off, u32 stub)
{
    if (!H->up_sel || H->nup >= MAX_UP)
        return 0;
    u32 sp = UP_STACK - 16;
    for (int d = H->depth; d-- > 0;)   /* below protected-mode code on it that went down */
        if ((H->ctxs[d].pm.ss | 3) == (H->up_sel | 3)) {
            sp = (H->ctxs[d].pm.esp & 0xFFFF & ~3u) - 0x40;
            break;
        }
    if (sp < 0x400 || sp > UP_STACK)
        return 0;
    H->up_vif[H->nup] = H->vif;
    H->up_mouse[H->nup] = 0;
    H->up[H->nup++] = *r;
    r->eflags = pm_fl(r->eflags & ~(EFL_VM | EFL_TF | EFL_NT)) | 2;
    r->ss = H->up_sel;
    r->esp = sp;
    r->ds = r->es = r->fs = r->gs = 0;
    r->cs = SEL_HOSTCODE;
    r->eip = stub;
    vif_set(1);                     /* the frame: as it was (interrupts on) */
    if (!pm_push_int(r, sel, off))
        return 1;                   /* cannot happen: the stack is the host's */
    vif_set(0);
    return 1;
}

/* the real-mode registers below up level H->nup - 1 again */
static void up_leave(struct regs *r)
{
    H->nup--;
    *r = H->up[H->nup];
    H->vif = H->up_vif[H->nup];
}

/* A hardware interrupt for a DOS VM whose client is down in real mode
 * (INT 21h on its behalf, a BIOS call): with a protected-mode handler of
 * its own, the handler gets it, as under the 9x VMM and DPMI 0.9 have it;
 * the real-mode vector otherwise. The system client's handler is a Win16
 * driver's (irq16_push). */
static int irq16_push(struct regs *r, u8 vec);

int dpmi_rm_irq(struct regs *r, u8 vec)
{
    if (!H->active || !(r->eflags & EFL_VM) || is_default(vec))
        return 0;
    if (!UPCALLS)
        return irq16_push(r, vec);
    return up_enter(r, (u16)H->pmvec_sel[vec], H->pmvec_off[vec], STUB_UPRET);
}

/* Real-mode callback stub i (0303h) reached from V86 code. */
static void rmcb_hit(struct regs *r)
{
    u32 i = (u32)((u16)r->eip - rmcb_off0) / 4;
    if (!UPCALLS || !H->active || i >= n_rmcb || !H->rmcb[i].sel) {
        v86_retf(r);                /* nobody's: a far return */
        return;
    }
    if (H->mouse_cb == i + 1) {     /* the mouse driver calls the client's handler */
        struct regs v = *r;
        if (!up_enter(r, H->mouse_sel, H->mouse_off, STUB_CBRET)) {
            v86_retf(r);
            return;
        }
        H->up_mouse[H->nup - 1] = 1;
        r->eax = LO16(v.eax); r->ebx = LO16(v.ebx); r->ecx = LO16(v.ecx);
        r->edx = LO16(v.edx); r->esi = LO16(v.esi); r->edi = LO16(v.edi);
        return;
    }
    uptr s = sel_ptr(H->rmcb[i].rmcs_sel, H->rmcb[i].rmcs_off);
    if (!client_mem(s, 50, 1)) {
        v86_retf(r);
        return;
    }
    rmcs_store(s, r);
    poke32(s + 12, 0);
    poke16(s + 42, (u16)r->eip); poke16(s + 44, (u16)r->cs);
    poke16(s + 46, (u16)r->esp); poke16(s + 48, (u16)r->ss);
    if (!H->rmcb_ss)
        H->rmcb_ss = host_sel(0, 0xFFFF, 0xF2, 0);
    u64 *d = H->rmcb_ss ? sel_desc(H->rmcb_ss) : NULL;
    u16 rss = (u16)r->ss, rsp = (u16)r->esp;
    if (!d || !up_enter(r, H->rmcb[i].sel, H->rmcb[i].off, STUB_CBRET)) {
        v86_retf(r);
        return;
    }
    *d = seg_desc((u32)rss << 4, 0xFFFF, 0xF2, 0);
    r->ds = H->rmcb_ss;
    r->esi = rsp;
    r->es = H->rmcb[i].rmcs_sel;
    r->edi = H->rmcb[i].rmcs_off;
}

/* The callback returned (IRET) with ES:(E)DI at the real-mode registers
 * to go on with. */
static void rmcb_back(struct regs *r)
{
    uptr s = sel_ptr((u16)r->es, rd(r, r->edi));
    up_leave(r);
    if (client_mem(s, 50, 0)) {
        u16 cs, ip;
        rmcs_load(r, s, &cs, &ip);
        r->cs = cs;
        r->eip = ip;
    }
}

static void rmcb_alloc(struct regs *r)
{
    for (u32 i = 0; i < n_rmcb; i++)
        if (!H->rmcb[i].sel) {
            H->rmcb[i].sel = LO16(r->ds) | 3;
            H->rmcb[i].off = rd(r, r->esi);
            H->rmcb[i].rmcs_sel = LO16(r->es) | 3;
            H->rmcb[i].rmcs_off = rd(r, r->edi);
            SET16(r->ecx, rmcb_seg);
            SET16(r->edx, rmcb_off0 + i * 4);
            return;
        }
    err(r, 0x8015);
}

static void rmcb_free(struct regs *r)
{
    u32 i = (u32)(LO16(r->edx) - rmcb_off0) / 4;
    if (LO16(r->ecx) != rmcb_seg || i >= n_rmcb || (LO16(r->edx) - rmcb_off0) % 4 || !H->rmcb[i].sel) {
        err(r, 0x8024);
        return;
    }
    H->rmcb[i].sel = 0;
}

/* A string instruction's element at sel:off (16- or 32-bit addressing) */
static int str_mem(struct regs *r, u16 sel, u32 *off, int asz, int size, int write, uptr *lin)
{
    *lin = sel_ptr(sel, seg_off(asz, *off));
    if (!client_mem(*lin, (u32)size, write)) {
        client_bad_mem(r, *lin, write);
        return 0;
    }
    return 1;
}

/* PUSHF, CLI, ..., POPF: how sound libraries and C runtimes turn
 * interrupts off for a few instructions. At IOPL 0 only the CLI faults:
 * POPF leaves IF alone without a word, and vif would stay off. So after a
 * CLI that follows a PUSHF (its flags maybe taken off the stack at once)
 * the client runs in single steps up to the POPF, done here with vif, as
 * the PUSHFs on the way are (nested pairs). At most IF_STEPS (Doom II's
 * sound code takes 5100): what takes longer has VIF_LOST_MS
 * (dpmi_vif_watch). */
#define IF_STEPS 20000

static int cli_after_pushf(uptr a)
{
    if (!readable(a - 2, 2))
        return 0;
    u8 b = peek8(a - 1);
    return b == 0x9C || ((b & 0xF8) == 0x58 && peek8(a - 2) == 0x9C);
}

/* PUSHF or POPF at the client's CS:EIP, n bytes long, with vif for IF */
static int flags_insn(struct regs *r, int push, int osz, u32 n)
{
    uptr base = sel_base((u16)r->ss);
    int big = sel_big((u16)r->ss);
    u32 w = osz ? 4 : 2, sp = seg_off(big, r->esp), at = push ? seg_off(big, sp - w) : sp;
    if (!client_mem(base + at, w, push))
        return 0;                   /* the instruction faults by itself */
    if (push) {
        u32 fl = cur_flags(r) & ~EFL_TF;
        if (osz)
            poke32(base + at, fl & 0x00FCFFFFu);
        else
            poke16(base + at, (u16)fl);
        set_off(&r->esp, big, at);
    } else {
        u32 fl = osz ? peek32(base + at) : peek16(base + at);
        u32 m = FLAG_MASK | (osz ? EFL_AC | EFL_ID : 0);
        r->eflags = (r->eflags & ~m) | (fl & m);
        set_off(&r->esp, big, sp + w);
        vif_set((fl & EFL_IF) != 0);
    }
    set_off(&r->eip, sel_big((u16)r->cs), r->eip + n);
    return 1;
}

/* The client is about to run the instruction at CS:EIP on its way to the
 * POPF: goes on in single steps, or ends them. */
static void if_step(struct regs *r)
{
    int big = sel_big((u16)r->cs);
    while (!H->vif && H->if_steps && --H->if_steps) {
        uptr a = sel_base((u16)r->cs) + seg_off(big, r->eip);
        int osz = big;
        u32 n = 1;
        if (!readable(a, 2))
            break;
        u8 op = peek8(a);
        if (op == 0x66) {
            osz ^= 1;
            op = peek8(a + 1);
            n = 2;
        }
        if ((op != 0x9C && op != 0x9D) || !flags_insn(r, op == 0x9C, osz, n)) {
            r->eflags |= EFL_TF;
            return;
        }
    }
    H->if_steps = 0;
    r->eflags &= ~EFL_TF;
    if (H->vif)
        vm_deliver_pending(r);
}

/* cpu.c: a debug trap of the client. 1: one of these single steps. */
int dpmi_if_step(struct regs *r)
{
    if (!DOSHOST || !H->if_steps)
        return 0;
    dpmi_debug_trap(r);             /* a watchpoint of the client's at the same time */
    u32 d6;                         /* B0-B3 may be left from an earlier trap; BS would be as well */
    __asm__ volatile("mov %%dr6, %0" : "=r"(d6));
    __asm__ volatile("mov %0, %%dr6" :: "r"(d6 & ~0x4000u));
    if_step(r);
    return 1;
}

/* #GP of a DOS VM's client at IOPL 0: CLI, STI, HLT, and port I/O on a
 * port the VM traps (IN, OUT, INS, OUTS, with REP), done as its V86 code
 * would have them. 0: not one of these, a fault of the client. */
static int dos_gp(struct regs *r)
{
    uptr cb = sel_base((u16)r->cs);
    int big = sel_big((u16)r->cs), osz = big, asz = big, rep = 0;
    u16 seg = (u16)r->ds;
    u32 n = 0;
    u8 op;
    for (;;) {
        uptr a = cb + seg_off(big, r->eip + n);
        if (n > 14 || !readable(a, 1))
            return 0;
        op = peek8(a);
        n++;
        if (op == 0x66) osz ^= 1;
        else if (op == 0x67) asz ^= 1;
        else if (op == 0xF3 || op == 0xF2) rep = 1;
        else if (op == 0xF0) ;
        else if (op == 0x26) seg = (u16)r->es;
        else if (op == 0x2E) seg = (u16)r->cs;
        else if (op == 0x36) seg = (u16)r->ss;
        else if (op == 0x3E) seg = (u16)r->ds;
        else if (op == 0x64) seg = (u16)r->fs;
        else if (op == 0x65) seg = (u16)r->gs;
        else break;
    }
    int size = (op & 1) ? (osz ? 4 : 2) : 1, port = -1;
    switch (op) {
    case 0xFA:                      /* CLI */
        if (H->vif && !(r->eflags & EFL_TF) && cli_after_pushf(cb + seg_off(big, r->eip)))
            H->if_steps = IF_STEPS;
        vif_set(0);
        break;
    case 0xFB:                      /* STI */
        vif_set(1);
        break;
    case 0xF4:                      /* HLT: idle */
        break;
    case 0xE4: case 0xE5: case 0xE6: case 0xE7: {
        uptr a = cb + seg_off(big, r->eip + n);
        if (!readable(a, 1))
            return 0;
        port = peek8(a);
        n++;
        break;
    }
    case 0xEC: case 0xED: case 0xEE: case 0xEF:
    case 0x6C: case 0x6D: case 0x6E: case 0x6F:
        port = LO16(r->edx);
        break;
    default:
        return 0;
    }
    if (port >= 0 && op >= 0xE4) {
        u32 v;
        if (op & 2) {
            if (!v86_port_out((u16)port, size, size == 4 ? r->eax : r->eax & (size == 2 ? 0xFFFF : 0xFF)))
                return 0;
        } else {
            if (!v86_port_in((u16)port, size, &v))
                return 0;
            set_acc(&r->eax, size, v);
        }
    } else if (port >= 0) {         /* INS (6Ch/6Dh), OUTS (6Eh/6Fh) */
        u32 cnt = rep ? seg_off(asz, r->ecx) : 1, v;
        int step = (r->eflags & 0x400) ? -size : size, out = op >= 0x6E;
        u32 *idx = out ? &r->esi : &r->edi;
        u16 sel = out ? seg : (u16)r->es;
        if (!v86_port_hooked((u16)port))
            return 0;
        while (cnt) {
            uptr lin;
            if (!str_mem(r, sel, idx, asz, size, !out, &lin))
                return 1;
            if (out) {
                v = size == 1 ? peek8(lin) : size == 2 ? peek16(lin) : peek32(lin);
                if (!v86_port_out((u16)port, size, v))
                    return 0;
            } else {
                if (!v86_port_in((u16)port, size, &v))
                    return 0;
                if (size == 1) poke8(lin, (u8)v);
                else if (size == 2) poke16(lin, (u16)v);
                else poke32(lin, v);
            }
            set_off(idx, asz, *idx + (u32)step);
            cnt--;
            if (rep)
                set_off(&r->ecx, asz, cnt);
        }
    }
    set_off(&r->eip, big, r->eip + n);
    if (H->if_steps)                /* the next one comes without a trap */
        if_step(r);
    else if (op == 0xFB)
        vm_deliver_pending(r);
    else if (op == 0xF4)
        vm_yield(r);
    return 1;
}
