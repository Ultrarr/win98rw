/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* ------------------------------------------------------------ cleanup */

static void as_switch(u32 a);
static void as_drop(u32 a);
static void client_pop(void);

/* Is real-mode seg:off code that goes away with the client: in a DOS
 * memory block its PSP owns, or one of the host's real-mode callbacks?
 * A vector the client set with 0201h is put back at its end only then: a
 * DOS extender's real-mode part may hook a vector before it enters
 * protected mode and unhook it from protected mode with 0201h, and the
 * value seen at its first 0201h call is then its own hook. (A DOS VM's
 * client; the system VM's W32RUN gets all its vectors back.) */
static u16 rmcb_seg, rmcb_off0;     /* the real-mode callback stubs (0303h), 4 bytes apart */
static u32 n_rmcb;

static int rm_client_code(u16 seg, u16 off)
{
    u32 lin = ((u32)seg << 4) + off;
    if (rmcb_seg && seg == rmcb_seg && off >= rmcb_off0 && off < rmcb_off0 + n_rmcb * 4)
        return 1;
    if (!H->cl.psp || !boot.lol_seg)
        return 0;
    u16 m = peek16(((uptr)boot.lol_seg << 4) + boot.lol_off - 2);
    for (u32 guard = 0; guard < 4096; guard++) {
        uptr a = (uptr)m << 4;
        u8 sig = peek8(a);
        if (sig != 'M' && sig != 'Z')
            break;
        u32 start = ((u32)m + 1) << 4, end = start + ((u32)peek16(a + 3) << 4);
        if (lin >= start && lin < end)
            return peek16(a + 1) == H->cl.psp;
        if (sig == 'Z')
            break;
        m = (u16)(m + peek16(a + 3) + 1);
    }
    return 0;
}

/* The real-mode vectors the client set and its PSP's environment, as they
 * were before it. */
static void rm_state_back(void)
{
    for (u32 v = 0; v < 256; v++) {
        if (H->rmvec_saved[v] && (!DOSHOST || rm_client_code(peek16(v * 4 + 2), peek16(v * 4)))) {
            poke16(v * 4, H->rmvec_orig[v][1]);
            poke16(v * 4 + 2, H->rmvec_orig[v][0]);
            H->rmvec_saved[v] = 0;
        }
    }
    if (H->cl.psp)
        poke16(((uptr)H->cl.psp << 4) + 0x2C, H->cl.env_seg);
}

static COLD void cleanup(void)
{
    if (H->active)
        vmm_pm_app(0, H->cl.bits32);   /* End_PM_App */
    if (H->waiting) {               /* a nested client: only what is its own */
        rm_state_back();
        client_pop();
        return;
    }
    if (!handed_over() && !DOSHOST) {          /* not a DOS program (desktop out, DOS VM): these are the desktop's */
        registry_client_gone();
        klog_sync();                /* the log file, before the last flush */
        kfs_client_gone();
        kdrv_client_gone();
        gart_as_gone(-2);
        input_client_gone();
        vm_owner_gone();            /* before its frame buffer mapping goes */
        vflat_reset();
        dpmi_video_reset();
    }
    as_switch(0);
    H->as_tab[0].i21_sel = 0;
    ct_reset();
    for (u32 a = 1; a < H->as_cap; a++)
        if (H->as_tab[a].used)
            as_drop(a);
    for (int i = 0; i < H->blocks_top; i++) {
        if (!H->blocks[i].used)
            continue;
        mm_unmap_n(H->blocks[i].lin, H->blocks[i].npages, !H->blocks[i].phys_map);
        H->blocks[i].used = 0;
    }
    rm_state_back();
    /* The system host survives a client exit. A resident VxD may
     * return its own selectors to the next client of the same VM. */
    u32 kept = 0;
    for (u32 i = 0; i < H->ldt_n; i++) {
        if (H->ldt_used[i] == LDT_VXD) {
            kept = i;
            continue;
        }
        H->ldt_used[i] = 0;
        H->ldt[i] = 0;
    }
    H->nest_sel = H->irq16_sel = 0;
    H->ni16 = 0;
    H->nseg_cache = 0;
    H->depth = 0;
    LIN_NEXT = CLIENT_LIN_BASE;
    H->shared_next = SHARED_DYN_BASE;
    if (!DOSHOST)
        video_ldt = 0;
    H->nup = 0;
    H->nirqf = 0;
    H->up_sel = H->rmcb_ss = 0;
    H->exc_sel = H->ldt_sel = H->dta_sel = 0;
    H->ldt_low = LDT_SPECIFIC;
    ldt_cut(H, (kept / LDT_PAGE + 1) * LDT_PAGE);
    H->mouse_cb = 0;
    memset(H->rmcb, 0, sizeof H->rmcb);
    H->vif = 1;
    H->if_steps = 0;
    H->active = 0;
}

/* Ends the client: back to its real-mode context and DOS function 4Ch. */
void client_terminate(struct regs *r, u8 code)
{
    struct dpmi_client c = H->cl;   /* cleanup may bring back the one before it */
    kprintf("dpmi: client exits with code %u\n", code);
    cleanup();
    go_v86(r, c.rm_cs, c.rm_ip, c.rm_ss, c.rm_sp, c.psp, c.psp);
    r->eax = 0x4C00u | code;
    r->eflags |= EFL_IF;
    v86_reflect(r, 0x21);
    host_end();
}
