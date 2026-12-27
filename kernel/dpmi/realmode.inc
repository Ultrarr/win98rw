/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* ------------------------------------------------- real-mode call struct */

static void rmcs_load(struct regs *r, uptr s, u16 *cs, u16 *ip)
{
    r->edi = peek32(s); r->esi = peek32(s + 4); r->ebp = peek32(s + 8);
    r->ebx = peek32(s + 16); r->edx = peek32(s + 20);
    r->ecx = peek32(s + 24); r->eax = peek32(s + 28);
    r->eflags = (r->eflags & ~FLAG_MASK) | (peek16(s + 32) & FLAG_MASK);
    r->v86_es = peek16(s + 34); r->v86_ds = peek16(s + 36);
    r->v86_fs = peek16(s + 38); r->v86_gs = peek16(s + 40);
    *ip = peek16(s + 42);
    *cs = peek16(s + 44);
    u16 sp = peek16(s + 46), ss = peek16(s + 48);
    if (ss || sp) {
        r->ss = ss;
        r->esp = sp;
    }
}

/* its registers written; CS:IP and SS:SP are the caller's to write */
static void rmcs_store(uptr s, const struct regs *v)
{
    poke32(s, v->edi); poke32(s + 4, v->esi); poke32(s + 8, v->ebp);
    poke32(s + 16, v->ebx); poke32(s + 20, v->edx);
    poke32(s + 24, v->ecx); poke32(s + 28, v->eax);
    poke16(s + 32, (u16)v->eflags);
    poke16(s + 34, (u16)v->v86_es); poke16(s + 36, (u16)v->v86_ds);
    poke16(s + 38, (u16)v->v86_fs); poke16(s + 40, (u16)v->v86_gs);
}

/* Our VBE table in global V86 data, which can only be had while the
 * system initialises (vmm.c): made then, whether a program asks or not */
void dpmi_v86_reserve(void)
{
    if (!vbe_pm_lin) {
        uptr a = vmm_global_v86(sizeof vbe_pm);
        if (a)
            for (u32 i = 0; i < sizeof vbe_pm; i++)
                poke8(a + i, vbe_pm[i]);
        vbe_pm_lin = a ? a : 1;
    }
}

/* INT 10h AX=4F0Ah BL=00h that the BIOS did not answer: ours, into the
 * real-mode call structure at s (ES:DI = table, CX = its length) */
static void vbe_pm_answer(uptr s)
{
    static int told;
    dpmi_v86_reserve();
    if (vbe_pm_lin == 1)
        return;
    if (!told++)
        kprintf("dpmi: VBE protected-mode interface from the kernel at %x\n", vbe_pm_lin);
    poke32(s + 28, 0x004F);         /* EAX */
    poke32(s + 24, sizeof vbe_pm);  /* ECX */
    poke32(s, vbe_pm_lin & 0xF);    /* EDI */
    poke16(s + 34, (u16)(vbe_pm_lin >> 4));
}

/* INT 10h AX=4F09h BL=00h/80h (set palette data) that the BIOS did not
 * answer, for the DOS program the desktop handed the machine to: the
 * entries (blue, green, red, alignment) at ES:DI go to the DAC from index
 * DL through the VGA ports, as our VBE table's SetPrimaryPalette does.
 * SeaVGABIOS 1.16 (QEMU 8) has no 4F09h, nor VBE 1.2 BIOSes; Duke
 * Nukem 3D's VESA modes set their colours with it alone. s: the real-mode
 * call structure as the caller filled it. */
static int vbe_dac_answer(uptr s)
{
    u32 dx = peek32(s + 20), n = (u16)peek32(s + 24), first = (u8)dx;
    uptr p = ((uptr)peek16(s + 34) << 4) + (u16)peek32(s);
    if ((dx & 0xFF00) || first + n > 256 || p + n * 4 > 0x110000)
        return 0;
    outb(0x3C8, (u8)first);
    for (u32 i = 0; i < n; i++, p += 4) {
        outb(0x3C9, peek8(p + 2));
        outb(0x3C9, peek8(p + 1));
        outb(0x3C9, peek8(p));
    }
    return 1;
}

static void done_rmcs(struct regs *r, const struct regs *v, struct ctx *c)
{
    uptr s = c->rmcs;
    if (!client_mem(s, 50, 1)) {    /* it was there when the call began */
        client_bad_mem(r, s, 1);
        return;
    }
    int dac = c->arg == 0x4F09 && (u16)v->eax != 0x004F && vbe_dac_answer(s);
    rmcs_store(s, v);
    if (c->arg == 0x4F0A && (u16)v->eax != 0x004F)
        vbe_pm_answer(s);
    if (dac)
        poke32(s + 28, (v->eax & 0xFFFF0000u) | 0x004F);
    set_cf(r, 0);
}

static void rm_call(struct regs *r, u32 fn)
{
    uptr s = sel_ptr((u16)r->es, rd(r, r->edi));
    u8 vec = (u8)r->ebx;
    /* CX words from the client's stack go onto the real-mode stack, above
     * the return frame (the host's own real-mode stack has room for 64) */
    u32 nw = LO16(r->ecx);
    uptr sw = sel_ptr((u16)r->ss, seg_off(dpmi_ss_big((u16)r->ss), r->esp));
    if (nw > 64 && !peek16(s + 46) && !peek16(s + 48)) {
        err(r, 0x8012);
        return;
    }
    if (nw && !client_mem(sw, nw * 2, 0)) {
        client_bad_mem(r, sw, 0);
        return;
    }
    /* the structure is read now and written when the call returns: a
     * bad pointer is the caller's fault here, while its frame is still
     * the protected-mode one */
    if (!client_mem(s, 50, 1)) {
        client_bad_mem(r, s, 1);
        return;
    }
    if (fn == 0x0300 && vec == 0x33 && !nw && DOSHOST) {
        struct regs t = *r;         /* the mouse of the VM, answered here */
        u16 c2, i2;
        rmcs_load(&t, s, &c2, &i2);
        if (vmouse_rm_int33(&t)) {
            struct ctx c = { .rmcs = s };
            done_rmcs(r, &t, &c);
            return;
        }
    }
    u16 cs = 0, ip = 0;
    u32 fl = cur_flags(r);
    if (fn == 0x0300) {
        cs = peek16(vec * 4u + 2);
        ip = peek16(vec * 4u);
    }
    if (!to_rm(r, done_rmcs, 0, 0, fn != 0x0301)) {     /* r as it was */
        err(r, 0x8016);
        return;
    }
    H->ctxs[H->depth - 1].rmcs = s;
    H->ctxs[H->depth - 1].arg = 0;
    u16 c2, i2;
    rmcs_load(r, s, &c2, &i2);
    if (fn != 0x0300) {
        cs = c2;
        ip = i2;
    }
    /* INT 10h, by number (0300h) or as a call of its vector (0302h, as
     * DOS/4GW passes the client's INT 10h on): through the stub */
    if (i10_seg && (DOSHOST || (vdd_ports_taken() && !(r->eax & 0xFF00))) && fn != 0x0301 &&
        (fn == 0x0300 ? vec == 0x10 : cs == peek16(0x42) && ip == peek16(0x40))) {
        cs = i10_seg;
        ip = i10_off;
        if ((u16)r->eax == 0x4F0A && !(u8)r->ebx)
            H->ctxs[H->depth - 1].arg = 0x4F0A;
    }
    if (handed_over() && fn != 0x0301 && (fn == 0x0300 ? vec == 0x10 : cs == peek16(0x42) && ip == peek16(0x40)) &&
        (u16)r->eax == 0x4F09 && !((u8)r->ebx & 0x7F))
        H->ctxs[H->depth - 1].arg = 0x4F09;
    int key = i16_seg && DOSHOST && fn != 0x0301 && (fn == 0x0300 ? vec == 0x16 : cs == peek16(0x5A) && ip == peek16(0x58));
    if (key) {                      /* INT 16h the same way (vm_int16) */
        cs = i16_seg;
        ip = i16_off;
    }
    r->cs = cs;
    r->eip = ip;
    r->eflags = (r->eflags & ~(EFL_IF | EFL_TF)) | (key ? EFL_IF : fn == 0x0300 ? 0 : (fl & EFL_IF));
    if (r->ss != H->cl.privseg || nw) {
        /* the caller's own stack gets the frame; on the host's, to_rm's
         * frame goes below the words */
        if (r->ss == H->cl.privseg)
            r->esp = LO16(r->esp + (fn != 0x0301 ? 6 : 4));
        for (u32 i = nw; i-- > 0;)
            v86_push16(r, peek16(sw + i * 2));
        if (fn != 0x0301)
            v86_push16(r, (u16)fl);
        v86_push16(r, ret_seg);
        v86_push16(r, ret_off);
    }
    /* a VxD's hook of the interrupt sees a simulated one as it sees a
     * program's (v86.c): the V86 client stands behind the INT */
    if (fn == 0x0300 && !key && !(cs == i10_seg && ip == i10_off)) {
        u32 sp = r->esp;
        r->cs = ret_seg;
        r->eip = ret_off;
        r->esp = LO16(sp + 6);
        if (vmm_v86_int(r, vec))
            return;
        /* where it returns to may be another place now (Call_When_VM_Returns) */
        poke16((r->ss << 4) + sp, (u16)r->eip);
        poke16((r->ss << 4) + LO16(sp + 2), (u16)r->cs);
        r->cs = cs;
        r->eip = ip;
        r->esp = sp;
    }
    /* long file names (DJGPP's transfer buffer), times of files: done by the kernel */
    if (fn == 0x0300 && vec == 0x21 && ((r->eax & 0xFF00) == 0x7100 || (r->eax & 0xFF00) == 0x5700))
        lfn_int21_entry(r);
    else if (fn == 0x0300 && vec == 0x21) {
        winx_int21_entry(r);        /* a Windows program from a DOS VM */
        dstd_int21_entry(r);        /* a standard handle of a Win32 process */
    }
}

/* ------------------------------------------------------- DOS memory */

/* DOS refused: its error in AX, with bx what it says of the free memory */
static int dos_failed(struct regs *r, const struct regs *v, int bx)
{
    set_cf(r, (v->eflags & EFL_CF) != 0);
    if (!(v->eflags & EFL_CF))
        return 0;
    SET16(r->eax, v->eax);
    if (bx)
        SET16(r->ebx, v->ebx);
    return 1;
}

static void done_dosalloc(struct regs *r, const struct regs *v, struct ctx *c)
{
    if (dos_failed(r, v, 1))
        return;
    u16 seg = (u16)v->eax;
    own_by(r);
    u16 sel = new_sel((u32)seg << 4, c->arg * 16 - 1, 0xF2, 0);
    SET16(r->eax, seg);
    SET16(r->edx, sel);
}

static void done_dosfree(struct regs *r, const struct regs *v, struct ctx *c)
{
    if (dos_failed(r, v, 0))
        return;
    free_client_sel(r, (u16)c->arg);
}

static void done_dosresize(struct regs *r, const struct regs *v, struct ctx *c)
{
    if (dos_failed(r, v, 1))
        return;
    u64 *d = sel_desc((u16)(c->arg >> 16));
    if (d)
        *d = seg_desc(desc_base(*d), (c->arg & 0xFFFF) * 16 - 1, 0xF2, 0);
}

static void dos_call(struct regs *r, u8 ah, done_fn done, u32 arg, u16 es)
{
    struct regs save = *r;
    if (!reflect_int(r, 0x21, done)) {
        *r = save;
        err(r, 0x8016);
        return;
    }
    H->ctxs[H->depth - 1].arg = arg;
    r->eax = (r->eax & 0xFFFF00FFu) | ((u32)ah << 8);
    r->v86_es = es;
}

/* INT 2Fh AX=168Ah, DS:ESI = "W98RW": our vendor API (DPMI 1.0 style),
 * AL = 0 and ES:EDI = its entry point. See regapi.c. */
static int vendor_entry(struct regs *r)
{
    static const char name[] = "W98RW", msdos[] = "MS-DOS";
    int c16 = !DOSHOST && !sel_big((u16)r->cs);    /* a 16-bit Windows driver */
    uptr p = sel_ptr((u16)r->ds, c16 ? LO16(r->esi) : r->esi);
    u32 k = 0;
    while (k < sizeof msdos && peek8(p + k) == (u8)msdos[k])
        k++;
    if (k == sizeof msdos && (DOSHOST || (c16 && sel_host16))) {
        /* Windows' "MS-DOS" extensions, which Borland's RTM.EXE (16-bit
         * DPMI programs), 32RTM and 16-bit display drivers look for: an
         * entry point whose function 0100h gives a selector for the LDT */
        r->eax &= ~0xFFu;
        r->es = (H->cl.bits32 && !c16) || !sel_host16 ? SEL_HOSTCODE : sel_host16;
        r->edi = STUB_MSDOS;
        return 1;
    }
    if (handed_over() || DOSHOST)
        return 0;                   /* a DOS program (the desktop out, or in a DOS VM): not for it */
    if (dpmi_trace > 0)
        kprintf("dpmi: vendor API %c%c%c%c%c%c\n", peek8(p), peek8(p + 1), peek8(p + 2), peek8(p + 3), peek8(p + 4), peek8(p + 5));
    for (u32 i = 0; i < sizeof name; i++)
        if (peek8(p + i) != (u8)name[i])
            return 0;
    r->eax &= ~0xFFu;
    r->es = SEL_HOSTCODE;
    r->edi = STUB_VENDOR;
    return 1;
}
