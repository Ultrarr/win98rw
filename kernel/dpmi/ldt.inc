/* SPDX-License-Identifier: GPL-2.0-or-later
 * Part of dpmi.c. */

/* ------------------------------------------------ the memory of an LDT */

/* An LDT has 64 KiB of kernel address space, room for every selector there
 * can be, and pages for the first ldt_n of them: one at the start, more
 * when they are all taken (ldt_grow). It never moves, so a driver may keep
 * its address (dpmi_video_ldt) and the kernel a pointer to a descriptor. */
#define LDT_PAGE (4096u / 8)        /* descriptors in a page */
#define LDT_WINDOWS 32              /* one for each host there is at a time */

static u32 ldt_windows[LDT_WINDOWS];    /* made when first needed, then used again */
static u32 ldt_windows_used;
static u16 ldt_alias;               /* VxDs' ring 0 selector for it, 0 none yet */

static u32 ldt_window(void)
{
    for (u32 i = 0; i < LDT_WINDOWS; i++) {
        if (ldt_windows_used >> i & 1)
            continue;
        if (!ldt_windows[i] && !(ldt_windows[i] = mm_reserve(LDT_MAX / LDT_PAGE)))
            return 0;
        ldt_windows_used |= 1u << i;
        return ldt_windows[i];
    }
    return 0;
}

/* The CPU and VxDs see the running host's LDT. */
void ldt_load(void)
{
    u32 base = (u32)H->ldt, limit = H->ldt_n * 8 - 1;
    gdt_set(SEL_LDT >> 3, seg_desc(base, limit, 0x82, 0));
    if (ldt_alias)
        gdt_set(ldt_alias >> 3, seg_desc(base, limit, 0x92, 0x4));
    __asm__ volatile("lldt %w0" :: "r"(SEL_LDT) : "memory");
}

/* h's LDT ends after n descriptors now (whole pages): what depends on it */
static void ldt_resize(struct dpmi_host *h, u32 n)
{
    h->ldt_n = n;
    if (h->ldt_sel) {               /* the client's own view (msdos_call) */
        u64 *d = &h->ldt[LDT_IDX(h->ldt_sel)];
        u32 limit = n * 8 - 1;
        *d = (*d & ~0x000F00000000FFFFull) | limit;
    }
    if (h == H)
        ldt_load();
}

/* Pages from descriptor n on go back. */
static void ldt_cut(struct dpmi_host *h, u32 n)
{
    u32 was = h->ldt_n;
    if (n >= was)
        return;
    ldt_resize(h, n);
    for (u32 i = n; i < was; i += LDT_PAGE)
        mm_page_out((u32)&h->ldt[i]);
}

/* one page more of h's LDT at descriptor i; 0: no memory */
static int ldt_page(struct dpmi_host *h, u32 i)
{
    u32 lin = (u32)&h->ldt[i];
    if (!mm_page_in(lin))
        return 0;
    if (h->ldt_shared)
        mm_user_share(lin, 4096);
    if (h == &host0 && video_ldt && !handed_over() && !mm_map_user(video_ldt + i * 8, mm_lin2phys(lin), 0)) {
        mm_page_out(lin);
        return 0;
    }
    return 1;
}

/* Room for n descriptors in h's LDT; 0, and nothing changed, if there can
 * be none */
static COLD int ldt_grow(struct dpmi_host *h, u32 n)
{
    if (n <= h->ldt_n)
        return 1;
    if (n > LDT_MAX)
        return 0;
    n = (n + LDT_PAGE - 1) & ~(LDT_PAGE - 1);
    u8 *used = heap_alloc(n, 1);
    if (!used)
        return 0;
    for (u32 i = h->ldt_n; i < n; i += LDT_PAGE)
        if (!ldt_page(h, i)) {
            while (i > h->ldt_n)
                mm_page_out((u32)&h->ldt[i -= LDT_PAGE]);
            heap_free(used);
            return 0;
        }
    if (h->ldt_used)
        memcpy(used, h->ldt_used, h->ldt_n);
    heap_free(h->ldt_used);
    h->ldt_used = used;
    ldt_resize(h, n);
    return 1;
}

static void ldt_drop(struct dpmi_host *h)
{
    for (u32 i = 0; i < h->ldt_n; i += LDT_PAGE)
        mm_page_out((u32)&h->ldt[i]);
    for (u32 i = 0; h->ldt && i < LDT_WINDOWS; i++)
        if (ldt_windows[i] == (u32)h->ldt)
            ldt_windows_used &= ~(1u << i);
    heap_free(h->ldt_used);
    h->ldt = NULL;
    h->ldt_used = NULL;
    h->ldt_n = 0;
}

/* An LDT of n free descriptors for h, which has none */
static int ldt_new(struct dpmi_host *h, u32 n)
{
    h->ldt = (u64 *)ldt_window();
    h->ldt_used = NULL;
    h->ldt_n = 0;
    h->ldt_sel = 0;
    h->ldt_shared = 0;
    h->ldt_low = LDT_SPECIFIC;
    if (!h->ldt)
        return 0;
    if (ldt_grow(h, n))
        return 1;
    ldt_drop(h);
    return 0;
}

/* h goes on with a copy of its LDT, as ring 3 cannot see it; 0: no memory,
 * and h's LDT is not to be used */
static int ldt_dup(struct dpmi_host *h)
{
    const u64 *d = h->ldt;
    const u8 *used = h->ldt_used;
    u32 n = h->ldt_n, low = h->ldt_low;
    if (!ldt_new(h, n))
        return 0;
    memcpy(h->ldt, d, n * 8);
    memcpy(h->ldt_used, used, n);
    h->ldt_low = low;
    return 1;
}
