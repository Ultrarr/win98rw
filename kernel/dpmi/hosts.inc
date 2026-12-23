/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* ------------------------------------------- the DOS VMs' own hosts */

static int readable(uptr lin, u32 n);

#define UP_STACK 0x4000             /* the locked stack (DPMI 0.9 asks for 4 KiB at least) */
#define VIF_LOST_MS 250

static u32 *sys_pdes;               /* host0's client range while a DOS VM's is in the directory */

static u32 host_pages(void) { return (sizeof(struct dpmi_host) + 4095) / 4096; }

/* Client t's descriptors and client range in place of the running one's.
 * Below 4 MiB each VM has its page table anyway (vm.c); the client range
 * (CLIENT_LIN_BASE..CLIENT_LIN_END) is one page directory slice, saved
 * and loaded as KERNEL32's address spaces are (mm_swap_pdes). The shared
 * arena above it is the system client's alone and stays. */
static void host_map(struct dpmi_host *t)
{
    if (t == H)
        return;
    mm_swap_pdes(DOSHOST ? H->pdes : sys_pdes, t == &host0 ? sys_pdes : t->pdes,
                 AS_PDE_FIRST, AS_PDE_N);
    gdt_set(SEL_LDT >> 3, seg_desc((u32)t->ldt, sizeof t->ldt - 1, 0x82, 0));
    __asm__ volatile("lldt %w0" :: "r"(SEL_LDT));
    H = t;
    wp_load();
}

/* a host as it starts: no client, address space 0 at the client range */
static int host_reset(struct dpmi_host *h)
{
    memset(h, 0, sizeof *h);
    if (!GROW(h->as_tab, h->as_cap, 1, MAX_AS) || !GROW(h->cts, h->ct_cap, 1, MAX_CT)) {
        heap_free(h->as_tab);
        return 0;
    }
    h->as_tab[0].used = 1;
    h->as_tab[0].lin_next = CLIENT_LIN_BASE;
    h->shared_next = SHARED_DYN_BASE;
    h->ct_top = 1;
    h->exc_spare_ct = -1;
    h->own = LDT_CLIENT;
    if (h == H)
        wp_load();                  /* its watchpoints are gone */
    return 1;
}

/* its tables go (the host itself is the caller's) */
void host_tabs_free(struct dpmi_host *h)
{
    heap_free(h->blocks);
    heap_free(h->as_tab);
    vm_fpu_detach();
    heap_free(h->cts);
    h->blocks = NULL;
    h->as_tab = NULL;
    h->cts = NULL;
    h->blocks_cap = h->as_cap = h->ct_cap = 0;
}

/* h's tables become copies of their own (dosrun: the desktop's are kept
 * apart while a DOS program has the machine); 0 and nothing changed if
 * there is no memory */
int host_tabs_dup(struct dpmi_host *h)
{
    u32 nb = h->blocks_cap * sizeof *h->blocks, na = h->as_cap * sizeof *h->as_tab, nc = h->ct_cap * sizeof *h->cts;
    void *b = nb ? heap_alloc(nb, 0) : NULL, *a = heap_alloc(na, 0), *c = heap_alloc(nc, 0);
    if ((nb && !b) || !a || !c) {
        heap_free(b);
        heap_free(a);
        heap_free(c);
        return 0;
    }
    h->blocks = nb ? memcpy(b, h->blocks, nb) : NULL;
    h->as_tab = memcpy(a, h->as_tab, na);
    h->cts = memcpy(c, h->cts, nc);
    return 1;
}

/* How many pages of memory blocks a DOS VM's client may have: the
 * W98RW_VMDPMIMEM in KiB, rounded down to whole pages with a 1 MiB
 * minimum. Zero selects the automatic limit below (docs/DOSRUN.md). */
static u32 vm_dpmi_quota(void)
{
    u32 kb = vmm_memory_kb("W98RW_VMDPMIMEM");
    if (kb)
        return kb < 1024 ? 256 : kb / 4;
    /* half the machine, no more than what is free now less 4 MiB for
     * the desktop, and 64 MiB at most: late DOS games ask for 16-32 MiB,
     * and one that takes blocks until refused (System Shock) must not
     * push the rest of the machine into the swap file */
    u32 q = mm_total_frames() / 2;
    u32 free = mm_free_frames();
    if (q > 64u * 256)
        q = 64u * 256;
    if (free < 5u * 256)
        free = 5u * 256;
    if (q > free - 4u * 256)
        q = free - 4u * 256;
    return q;
}

/* A DPMI program that a client of the same size started (Fallout's DOS
 * installer starts SOUND.EXE, both under DOS/4GW) becomes a client of the
 * same host, as in a Windows 98 DOS box: one LDT, one set of protected-mode
 * interrupt vectors and exception handlers, one linear address range. So
 * the outer client's handlers take the interrupts, and real-mode callbacks
 * reach it, while the inner one runs, until that sets handlers of its own
 * (which may chain to the outer client's). What waits here is what belongs
 * to one client. */
struct dpmi_outer {
    struct dpmi_outer *waiting;
    struct dpmi_client cl;
    struct dpmi_xl xl;
    u16 dta_sel;
    u32 dta_off;
    u32 pmvec_sel[256], pmvec_off[256];
    u32 exc_hoff[N_EXC];
    u16 exc_hsel[N_EXC];
    u16 rmvec_orig[256][2];
    u8 rmvec_saved[256];
    u8 wp_used[4];
    u8 mouse_cb, vif;
    u16 mouse_sel;
    u32 mouse_off;
    int depth;
    u32 nup, nirqf, dos_quota;
};

/* The running client waits for the program that now enters protected
 * mode; 0 if there is no memory (nothing changed). */
static int client_push(void)
{
    struct dpmi_outer *o = H->nest < MAX_NEST ? heap_alloc(sizeof *o, 0) : NULL;
    if (!o) {
        kprintf("dpmi: no room for a nested client in VM %u\n", H->vm->id);
        return 0;
    }
    o->waiting = H->waiting;
    o->cl = H->cl;
    o->xl = H->xl;
    o->dta_sel = H->dta_sel;
    o->dta_off = H->dta_off;
    memcpy(o->pmvec_sel, H->pmvec_sel, sizeof o->pmvec_sel);
    memcpy(o->pmvec_off, H->pmvec_off, sizeof o->pmvec_off);
    memcpy(o->exc_hsel, H->exc_hsel, sizeof o->exc_hsel);
    memcpy(o->exc_hoff, H->exc_hoff, sizeof o->exc_hoff);
    memcpy(o->rmvec_orig, H->rmvec_orig, sizeof o->rmvec_orig);
    memcpy(o->rmvec_saved, H->rmvec_saved, sizeof o->rmvec_saved);
    memcpy(o->wp_used, H->wp_used, sizeof o->wp_used);
    o->mouse_cb = H->mouse_cb;
    o->mouse_sel = H->mouse_sel;
    o->mouse_off = H->mouse_off;
    o->vif = H->vif;
    o->depth = H->depth;
    o->nup = H->nup;
    o->nirqf = H->nirqf;
    o->dos_quota = H->dos_quota;
    memset(H->rmvec_saved, 0, sizeof H->rmvec_saved);
    H->dta_sel = 0;
    H->dos_quota = H->dos_pages + vm_dpmi_quota();
    H->waiting = o;
    H->nest++;
    return 1;
}

/* The innermost client has ended (cleanup): what it allocated goes, and
 * the client that started it is the running one again. A vector or
 * exception handler still in the ended client's code gets back what it
 * was when that client began. Windows 98 leaves such a vector, and the
 * descriptors, as they are; here they would name a freed selector. */
static void client_pop(void)
{
    struct dpmi_outer *o = H->waiting;
    u8 own = NEST_OWNER(H->nest);
    for (int i = 0; i < H->blocks_top; i++)
        if (H->blocks[i].used == own)
            mem_free(i);
    for (u32 v = 0; v < 256; v++)
        if (sel_owned(H->pmvec_sel[v], own)) {
            H->pmvec_sel[v] = o->pmvec_sel[v];
            H->pmvec_off[v] = o->pmvec_off[v];
        }
    for (u32 n = 0; n < N_EXC; n++)
        if (sel_owned(H->exc_hsel[n], own)) {
            H->exc_hsel[n] = o->exc_hsel[n];
            H->exc_hoff[n] = o->exc_hoff[n];
        }
    if (H->mouse_cb && !o->mouse_cb)
        H->rmcb[H->mouse_cb - 1].sel = 0;
    for (u32 i = 0; i < MAX_RMCB; i++)
        if (H->rmcb[i].sel != 0xFFFF && sel_owned(H->rmcb[i].sel, own))
            H->rmcb[i].sel = 0;     /* FFFFh: the mouse handler's */
    H->mouse_cb = o->mouse_cb;
    H->mouse_sel = o->mouse_sel;
    H->mouse_off = o->mouse_off;
    for (u32 i = 0; i < LDT_ENTRIES; i++)
        if (H->ldt_used[i] == own) {
            H->ldt_used[i] = 0;
            H->ldt[i] = 0;
        }
    memcpy(H->rmvec_orig, o->rmvec_orig, sizeof H->rmvec_orig);
    memcpy(H->rmvec_saved, o->rmvec_saved, sizeof H->rmvec_saved);
    for (u32 i = 0; i < 4; i++)
        H->wp_used[i] &= o->wp_used[i];
    wp_load();
    H->cl = o->cl;
    H->xl = o->xl;
    H->dta_sel = o->dta_sel;
    H->dta_off = o->dta_off;
    H->vif = o->vif;
    H->depth = o->depth;
    H->nup = o->nup;
    if (H->nirqf > o->nirqf)
        H->nirqf = o->nirqf;
    H->dos_quota = o->dos_quota > H->dos_pages ? o->dos_quota : H->dos_pages;
    H->waiting = o->waiting;
    H->nest--;
    H->own = NEST_OWNER(H->nest);
    heap_free(o);
    kprintf("dpmi: VM %u: the outer client is back\n", H->vm->id);
}

/* A host for DOS VM v (the running one), mapped; NULL if there is no
 * memory. With a client of the other size there already the new host is
 * nested: its client gets an LDT, vectors and a client range of its own,
 * and the outer client's come back when it ends. Windows 98 refuses such
 * a client; here it runs, but the outer client's protected-mode handlers
 * do not meanwhile (their frames have the other size). */
static struct dpmi_host *host_new(struct vm *v)
{
    if (!sys_pdes) {
        u32 f = frame_alloc();
        if (!f)
            return NULL;
        sys_pdes = P2V(f);
    }
    u32 n = host_pages(), f = frame_alloc_contig(n), pd = f ? frame_alloc() : 0;
    if (!pd) {
        if (f)
            frame_free_contig(f, n);
        return NULL;
    }
    struct dpmi_host *h = P2V(f);
    if (!host_reset(h)) {
        frame_free(pd);
        frame_free_contig(f, n);
        return NULL;
    }
    h->pdes = P2V(pd);
    h->vm = v;
    h->vif = 1;
    h->dos_quota = vm_dpmi_quota();
    h->outer = v->dh;
    if (h->outer)
        h->shared_next = h->outer->shared_next;     /* the outer client's shared blocks stay */
    v->dh = h;
    host_map(h);
    kprintf("dpmi: VM %u gets a host of its own (%u KiB)%s\n", v->id, n * 4, h->outer ? ", nested" : "");
    return h;
}

/* The running DOS VM's client has ended: its host goes, with the page
 * tables of its range; the VM goes on in V86 mode. */
static void host_end(void)
{
    if (!DOSHOST || H->active)
        return;
    struct dpmi_host *h = H;
    host_map(h->outer ? h->outer : &host0);
    mm_free_pdes(h->pdes, AS_PDE_N);
    frame_free(V2P(h->pdes));
    h->vm->dh = h->outer;
    kprintf("dpmi: VM %u's host is gone%s\n", h->vm->id, h->outer ? ", the outer client's is back" : "");
    if (!h->outer)
        sndarb_exit(h->vm, 0);      /* its program had the sound card: no more */
    host_tabs_free(h);
    if (h->ldt_shared)
        mm_user_unshare((u32)h->ldt, sizeof h->ldt);
    frame_free_contig(V2P(h), host_pages());
    for (u32 i = 0; i < MAX_VMS; i++)
        if (vms[i].dh)
            return;
    frame_free(V2P(sys_pdes));
    sys_pdes = NULL;
}

void dpmi_vm_switch(struct vm *next)
{
    host_map(next->dh ? next->dh : &host0);
}

/* ------------------------------------------------------------ paging */

/* The entry of page lin of block b of the system client (host0), wherever
 * its page table is now: in the page directory (the shared arena, and the
 * running address space while the desktop's client is mapped), in
 * sys_pdes (its running address space while a DOS VM's client is), or
 * with the address space's saved entries. */
static u32 *host0_pte(const struct blk *b, uptr lin, int *live)
{
    u32 *pdes;
    if (b->as == AS_SHARED || (b->as == host0.cur_as && H == &host0)) {
        *live = 1;
        return mm_pte_ptr(lin);
    }
    *live = 0;
    pdes = b->as == host0.cur_as ? sys_pdes : host0.as_tab[b->as].pdes;
    if (!pdes)
        return NULL;
    u32 pde = pdes[(lin >> 22) - AS_PDE_FIRST];
    if (!(pde & 1))
        return NULL;
    return &((u32 *)P2V(pde & ~0xFFFu))[(lin >> 12) & 1023];
}

/* _GetVMPgCount counts allocated client pages, including demand pages
 * not yet present. Only the system client can be paged out. Exclude
 * physical views and never bring a page in just to count it. */
u64 dpmi_vm_pages(const struct vm *v)
{
    u32 total = 0, absent = 0;
    if (v->id != 1) {
        for (const struct dpmi_host *h = v->dh; h; h = h->outer)
            total += h->dos_pages;
    } else if (dpmi_swap_possible()) {
        for (int i = 0; i < host0.blocks_top; i++) {
            const struct blk *b = &host0.blocks[i];
            if (!b->used || b->phys_map)
                continue;
            total += b->npages;
            for (u32 j = 0; j < b->npages; j++) {
                int live;
                const u32 *pte = host0_pte(b, b->lin + j * 4096, &live);
                if (!pte || !(*pte & 1))
                    absent++;
            }
        }
    }
    return (u64)absent << 32 | total;
}

/* The swap file's next victim (swap.c), by the clock: the pages of the
 * system client's blocks in turn; one used since the hand last passed
 * (the accessed bit) is passed over once, with the bit cleared. Never: a
 * physical map or a bus master's buffer (pinned block), a page a device
 * has the address of (PTE_PIN), one the kernel works on now (mm_pinned).
 * NULL if none is found in two turns, or while the desktop is out
 * (dosrun: its tables are copies). The memory of DOS VMs' clients and of
 * VM 1 never goes to the swap file. */
int dpmi_swap_possible(void) { return !handed_over() && host0.blocks; }

u32 *dpmi_swap_victim(uptr *lin, int *live)
{
    static int hb;
    static u32 hp;
    if (handed_over() || !host0.blocks)
        return NULL;
    u32 total = 0;
    for (int b = 0; b < host0.blocks_top; b++)
        if (host0.blocks[b].used)
            total += host0.blocks[b].npages;
    for (u32 steps = 2 * (total + (u32)host0.blocks_top) + 2; steps; steps--) {
        if (hb >= host0.blocks_top) {
            hb = 0;
            hp = 0;
        }
        struct blk *b = &host0.blocks[hb];
        if (!b->used || b->phys_map || b->pinned || hp >= b->npages) {
            hb++;
            hp = 0;
            continue;
        }
        uptr a = b->lin + hp * 4096;
        hp++;
        int lv;
        u32 *pte = host0_pte(b, a, &lv);
        if (!pte || (*pte & 5) != 5 || mm_pte_pinned(*pte) || mm_pinned(a))
            continue;
        if (*pte & 0x20) {          /* used lately: a second chance */
            *pte &= ~0x20u;
            if (lv)
                invlpg(a);
            continue;
        }
        *lin = a;
        *live = lv;
        return pte;
    }
    return NULL;
}
