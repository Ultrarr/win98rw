/* SPDX-License-Identifier: GPL-2.0-or-later
 * Expanded memory (LIM EMS 4.0, INT 67h) and upper memory blocks for every
 * DOS VM, as Windows 98 gives its DOS boxes (docs/cleanroom/ems.md).
 *
 * Upper memory: 4 KiB pages of C0000h-EFFFFh that hold nothing (no option
 * ROM, every byte reads FFh or 00h) or that W98RW_UMB names get frames of our
 * own in each VM's page table. One 64 KiB window of them, on a 16 KiB
 * boundary, is the EMS page frame; the rest is linked into DOS's memory
 * chain at start, as DOS=UMB would have done, so LOADHIGH and INT 21h
 * AX=5801h/5803h find them. A new VM gets a copy of its parent's upper
 * memory in frames of its own, so each VM has its own blocks.
 *
 * EMS: every VM has its own handles and its own mapping of the page frame.
 * A logical page is four frames, taken when the page is allocated (not
 * necessarily contiguous: the page frame is mapped through the VM's page
 * table). Everything a VM has is freed when it ends. The INT 67h vector
 * points at a segment in the loader's resident area that starts with an
 * "EMMXXXX0" character device header, also linked into DOS's device chain,
 * so both ways programs look for an expanded memory manager find it. */
#include "kernel.h"
#include "bootinfo.h"

#define UPPER_FIRST 0xC0                    /* pages C0000h .. EFFFFh */
#define UPPER_END   EMS_UPPER_END
#define EMS_HANDLES 64                      /* handle 0 (the system's) included */
#define EMS_MAX_PAGES 2048                  /* 32 MiB per VM */
#define RESERVE_KB 512                      /* left for the kernel, as xms.c */

static u8 page_kind[UPPER_END];             /* by page number: */
enum { PG_NONE, PG_UMB, PG_FRAME };
static u32 frame_seg;                       /* EMS page frame segment, 0: no EMS */
static u32 umb_pages;
static u16 emm_seg;                         /* the device header's segment */
u32 ems_stats_calls;

struct ems_handle {
    u8 used, saved;
    u16 npages;
    u32 *frames;                            /* 4 per logical page */
    char name[8];
    u16 save[4][2];                         /* 47h: handle, page per physical page */
};
struct ems_vm {
    u16 map[4][2];                          /* physical page -> handle, logical page (FFFFh none) */
    u32 pages;                              /* logical pages allocated */
    struct ems_handle h[EMS_HANDLES];
    u32 call_sp;                            /* 56h calls in progress */
    struct { u16 type, n; u32 ptr; } calls[8];
};
static struct ems_vm *evs[MAX_VMS];
static u16 ret_seg, ret_off;                /* 56h's return stub */

int ems_ram_page(uptr a)
{
    u32 p = a >> 12;
    return p >= UPPER_FIRST && p < UPPER_END && page_kind[p] != PG_NONE;
}

static void find_auto(int *mark);

/* ... or one with nothing in it at all: no ROM, nothing of ours. Only
 * with W98RW_UMB set are such pages left. */
void ems_pages_unused(int mark[UPPER_END])
{
    find_auto(mark);                /* reads all of it, on a real adapter bus slowly: once for all pages */
    for (u32 p = 0; p < UPPER_END; p++)
        if (p < UPPER_FIRST || page_kind[p] != PG_NONE)
            mark[p] = 0;
}

/* ------------------------------------------------------- upper memory */

static void set_pte(struct vm *v, uptr a, u32 phys)
{
    ((u32 *)P2V(v->pt))[a >> 12] = (phys & ~0xFFFu) | 7;
    if (v == vm_cur)
        invlpg(a);
}

static u32 pte_frame(struct vm *v, uptr a)
{
    return ((u32 *)P2V(v->pt))[a >> 12] & ~0xFFFu;
}

static u32 hexnum(const char **s)
{
    u32 n = 0;
    for (;;) {
        char c = **s;
        u32 d = c >= '0' && c <= '9' ? (u32)(c - '0') : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (u32)((c | 0x20) - 'a' + 10) : 99;
        if (d > 15)
            return n;
        n = n * 16 + d;
        (*s)++;
    }
}

/* Which pages are free: W98RW_UMB=OFF none, a list of segment ranges
 * ("D000-E6FF,C800-CBFF") exactly those, otherwise (AUTO) the pages no
 * option ROM covers whose bytes all read FFh (nothing answers there) or
 * all read 00h (unused RAM the chipset maps there, as QEMU and boards
 * with shadow RAM left on do). */
static void find_free(int *mark)
{
    const char *e = vmm_getenv("W98RW_UMB");
    if (setting_is_off(e))
        return;
    /* AUTO begins with a valid hex digit, unlike OFF. */
    if (e && (e[0] | 0x20) == 'a' && (e[1] | 0x20) == 'u' &&
        (e[2] | 0x20) == 't' && (e[3] | 0x20) == 'o' && !e[4])
        e = NULL;
    if (e && ((e[0] >= '0' && e[0] <= '9') || ((e[0] | 0x20) >= 'a' && (e[0] | 0x20) <= 'f'))) {
        while (*e) {
            u32 s = hexnum(&e), t = s;
            if (*e == '-') {
                e++;
                t = hexnum(&e);
            }
            for (u32 p = (s + 0xFF) >> 8; p <= t >> 8; p++)
                if (p >= UPPER_FIRST && p < UPPER_END && ((p + 1) << 8) - 1 <= t)
                    mark[p] = 1;
            while (*e == ',' || *e == ' ' || *e == ';')
                e++;
            if (*e && !((*e >= '0' && *e <= '9') || ((*e | 0x20) >= 'a' && (*e | 0x20) <= 'f')))
                break;
        }
        return;
    }
    find_auto(mark);
}

static void find_auto(int *mark)
{
    for (u32 p = UPPER_FIRST; p < UPPER_END; p++) {
        u32 first = peek32(p << 12);
        mark[p] = first == 0xFFFFFFFFu || first == 0;
        for (u32 i = 4; i < 4096 && mark[p]; i += 4)
            if (peek32((p << 12) + i) != first)
                mark[p] = 0;
    }
    for (u32 a = UPPER_FIRST << 12; a < UPPER_END << 12; a += 2048)
        if (peek16(a) == 0xAA55) {
            u32 len = peek8(a + 2) * 512u;
            for (u32 p = a >> 12; p <= (a + (len ? len - 1 : 0)) >> 12 && p < UPPER_END; p++)
                mark[p] = 0;
        }
}

/* The DOS memory chain gets the upper memory blocks as FreeDOS does with
 * DOS=UMB: the last conventional block gives up its last paragraph to a
 * link block (owner 8, "SC") that spans the hole up to the first UMB, a
 * link block spans each hole between UMBs, and the chain stays unlinked
 * (INT 21h AX=5803h links it). LoL+63h is the link flag, LoL+66h the link
 * block's segment. */
static int mcb_write(u32 seg, u8 type, u16 owner, u32 size, const char *name)
{
    uptr a = seg << 4;
    poke8(a, type);
    poke16(a + 1, owner);
    poke16(a + 3, (u16)size);
    for (u32 i = 5; i < 16; i++)
        poke8(a + i, 0);
    for (u32 i = 0; name && name[i]; i++)
        poke8(a + 8 + i, (u8)name[i]);
    return 1;
}

static int link_dos(void)
{
    if (!boot.lol_seg)
        return 0;
    uptr lol = ((uptr)boot.lol_seg << 4) + boot.lol_off;
    if (peek16(lol + 0x66) != 0xFFFF) {
        kprintf("ems: DOS has upper memory already, ours is not linked\n");
        return 0;
    }
    u32 top = boot.conv_kb * 64, m = peek16(lol - 2), last = 0;
    for (u32 guard = 0; guard < 4096; guard++) {
        u8 sig = peek8(m << 4);
        if (sig != 'M' && sig != 'Z')
            return 0;
        if (sig == 'Z') {
            last = m;
            break;
        }
        m += peek16((m << 4) + 3) + 1u;
    }
    u32 size = last ? peek16((last << 4) + 3) : 0;
    if (!last || last + size + 1 != top || size < 2) {
        kprintf("ems: the DOS memory chain does not end at %x, no UMBs\n", top);
        return 0;
    }
    poke16((last << 4) + 3, (u16)(size - 1));
    u32 root = top - 1, prev = root;
    u32 p = UPPER_FIRST;
    int first = 1;
    while (p < UPPER_END) {
        if (page_kind[p] != PG_UMB) {
            p++;
            continue;
        }
        u32 q = p;
        while (q < UPPER_END && page_kind[q] == PG_UMB)
            q++;
        u32 s = p << 8, n = (q - p) << 8;   /* paragraphs */
        /* the link block before it: from the root or from the last
         * paragraph of the previous run */
        mcb_write(prev, 'M', 8, s - prev - 1, "SC");
        int more = 0;
        for (u32 r = q; r < UPPER_END; r++)
            more |= page_kind[r] == PG_UMB;
        if (more) {
            mcb_write(s, 'M', 0, n - 2, NULL);
            prev = s + n - 1;
        } else {
            mcb_write(s, 'Z', 0, n - 1, NULL);
        }
        first = 0;
        p = q;
    }
    if (first)
        return 0;
    poke8(lol + 0x63, 0);
    poke16(lol + 0x66, (u16)root);
    return 1;
}

/* ------------------------------------------------------- EMS state */

static struct ems_vm *state(struct vm *v)
{
    struct ems_vm **pp = &evs[v->id - 1];
    if (!*pp) {
        struct ems_vm *e = heap_alloc(sizeof *e, 1);
        if (!e)
            return NULL;
        for (u32 i = 0; i < 4; i++)
            e->map[i][0] = e->map[i][1] = 0xFFFF;
        e->h[0].used = 1;                   /* the system handle, 0 pages */
        *pp = e;
    }
    return *pp;
}

static u32 free_kb(void)
{
    u32 kb = mm_free_frames() * 4;
    return kb > RESERVE_KB ? kb - RESERVE_KB : 0;
}

static u32 avail_pages(const struct ems_vm *e)
{
    u32 n = free_kb() / 16, room = EMS_MAX_PAGES - e->pages;
    return n < room ? n : room;
}

static void map_phys(struct ems_vm *e, u32 i, u16 h, u16 lp)
{
    uptr a = frame_seg * 16 + i * 0x4000;
    e->map[i][0] = h;
    e->map[i][1] = lp;
    for (u32 k = 0; k < 4; k++)
        set_pte(vm_cur, a + k * 4096, h == 0xFFFF ? a + k * 4096 : e->h[h].frames[lp * 4 + k]);
}

/* Grows or shrinks handle h to n pages: 0 or an EMS error code. */
static u8 resize(struct ems_vm *e, struct ems_handle *h, u32 n)
{
    if (n > h->npages) {
        u32 add = n - h->npages;
        if (add > avail_pages(e))
            return add > EMS_MAX_PAGES - e->pages ? 0x87 : 0x88;
        u32 *f = heap_alloc(n * 16, 1);
        if (!f)
            return 0x88;
        if (h->frames)
            memcpy(f, h->frames, h->npages * 16);
        for (u32 i = h->npages * 4; i < n * 4; i++)
            if (!(f[i] = frame_alloc())) {
                while (i-- > h->npages * 4)
                    frame_free(f[i]);
                heap_free(f);
                return 0x88;
            }
        if (h->frames)
            heap_free(h->frames);
        h->frames = f;
    } else {
        for (u32 i = n * 4; i < h->npages * 4u; i++)
            frame_free(h->frames[i]);
        if (!n && h->frames) {
            heap_free(h->frames);
            h->frames = NULL;
        }
    }
    u32 hi = (u32)(h - e->h);
    for (u32 i = 0; i < 4; i++)             /* pages that went away are unmapped */
        if (e->map[i][0] == hi && e->map[i][1] >= n)
            map_phys(e, i, 0xFFFF, 0);
    e->pages = e->pages - h->npages + n;
    h->npages = (u16)n;
    return 0;
}

static struct ems_handle *handle(struct ems_vm *e, u32 dx)
{
    dx &= 0xFFFF;
    return dx < EMS_HANDLES && e->h[dx].used ? &e->h[dx] : NULL;
}

/* Maps logical page lp (FFFFh: unmap) of handle h at physical page i:
 * 0 or an error code. */
static u8 map_one(struct ems_vm *e, u32 hn, u32 lp, u32 i)
{
    if (i >= 4)
        return 0x8B;
    lp &= 0xFFFF;
    if (lp == 0xFFFF) {
        map_phys(e, i, 0xFFFF, 0);
        return 0;
    }
    if (lp >= e->h[hn].npages)
        return 0x8A;
    map_phys(e, i, (u16)hn, (u16)lp);
    return 0;
}

/* A segment of the page frame -> physical page number, or 4. */
static u32 seg_page(u32 seg)
{
    seg &= 0xFFFF;
    if (seg < frame_seg || seg >= frame_seg + 0x1000 || (seg - frame_seg) & 0x3FF)
        return 4;
    return (seg - frame_seg) >> 10;
}

static uptr lin(u32 seg, u32 off) { return ((seg & 0xFFFF) << 4) + (off & 0xFFFF); }

/* 50h, 55h, 56h: CX pairs at a (logical page, physical page or segment) */
static u8 map_list(struct ems_vm *e, u32 hn, uptr a, u32 n, int by_seg)
{
    for (u32 k = 0; k < n; k++) {
        u32 lp = peek16(a + k * 4), pp = peek16(a + k * 4 + 2);
        u8 err = map_one(e, hn, lp, by_seg ? seg_page(pp) : pp);
        if (err)
            return err;
    }
    return 0;
}

/* 57h: one side of a move */
struct region { u8 type; u16 h, off, page; uptr lin; };

static u8 *region_ptr(struct ems_vm *e, const struct region *r, u32 pos)
{
    if (!r->type)
        return (u8 *)(r->lin + pos);
    u32 o = r->off + pos;
    u32 lp = r->page + (o >> 14);
    return (u8 *)P2V(e->h[r->h].frames[lp * 4 + ((o >> 12) & 3)]) + (o & 0xFFF);
}

static u32 region_run(const struct region *r, u32 pos)
{
    if (!r->type)
        return 0x100000;                    /* conventional memory is linear */
    return 4096 - ((r->off + pos) & 0xFFF);
}

static u8 region_get(struct ems_vm *e, uptr a, struct region *r, u32 len)
{
    r->type = peek8(a);
    r->h = peek16(a + 1);
    r->off = peek16(a + 3);
    r->page = peek16(a + 5);
    if (r->type > 1)
        return 0x98;
    if (!r->type) {
        r->lin = lin(r->page, r->off);
        return r->lin + len > 0x100000 ? 0xA2 : 0;
    }
    if (!handle(e, r->h))
        return 0x83;
    if (r->off >= 0x4000)
        return 0x95;
    if (r->page >= e->h[r->h].npages)
        return 0x8A;
    if (((u32)r->page << 14) + r->off + len > (u32)e->h[r->h].npages << 14)
        return 0x93;
    return 0;
}

static u8 move(struct ems_vm *e, uptr a, int xchg)
{
    u32 len = peek32(a);
    struct region s, d;
    u8 err;
    if (len > 0x100000)
        return 0x96;
    if ((err = region_get(e, a + 4, &s, len)) || (err = region_get(e, a + 11, &d, len)))
        return err;
    if (!len)
        return 0;
    /* both in one address space: positions comparable */
    int same = s.type == d.type && (!s.type || s.h == d.h);
    u32 sp = s.type ? ((u32)s.page << 14) + s.off : s.lin;
    u32 dp = d.type ? ((u32)d.page << 14) + d.off : d.lin;
    int overlap = same && sp < dp + len && dp < sp + len;
    if (overlap && xchg)
        return 0x97;
    int back = overlap && dp > sp;
    u32 done = 0;
    while (done < len) {
        u32 n = len - done, rs, rd;
        if (back) {                         /* from the end, a byte at a time per piece */
            u32 pos = len - done - 1;
            *region_ptr(e, &d, pos) = *region_ptr(e, &s, pos);
            done++;
            continue;
        }
        rs = region_run(&s, done);
        rd = region_run(&d, done);
        if (n > rs) n = rs;
        if (n > rd) n = rd;
        u8 *ps = region_ptr(e, &s, done), *pd = region_ptr(e, &d, done);
        if (xchg) {
            for (u32 i = 0; i < n; i++) {
                u8 t = ps[i];
                ps[i] = pd[i];
                pd[i] = t;
            }
        } else if (overlap) {
            for (u32 i = 0; i < n; i++)
                pd[i] = ps[i];
        } else {
            memcpy(pd, ps, n);
        }
        done += n;
    }
    return overlap ? 0x92 : 0;
}

static int name_eq(const char *a, uptr b)
{
    for (u32 i = 0; i < 8; i++)
        if ((u8)a[i] != peek8(b + i))
            return 0;
    return 1;
}

static int name_null(uptr b)
{
    for (u32 i = 0; i < 8; i++)
        if (peek8(b + i))
            return 0;
    return 1;
}

static u8 set_map(struct ems_vm *e, uptr a)
{
    for (u32 i = 0; i < 4; i++) {           /* checked first: all or nothing */
        u16 h = peek16(a + i * 4), lp = peek16(a + i * 4 + 2);
        if (h != 0xFFFF && (h >= EMS_HANDLES || !e->h[h].used || lp >= e->h[h].npages))
            return 0xA3;
    }
    for (u32 i = 0; i < 4; i++) {
        u16 h = peek16(a + i * 4), lp = peek16(a + i * 4 + 2);
        map_phys(e, i, h, lp);
    }
    return 0;
}

static void get_map(struct ems_vm *e, uptr a)
{
    for (u32 i = 0; i < 4; i++) {
        poke16(a + i * 4, e->map[i][0]);
        poke16(a + i * 4 + 2, e->map[i][1]);
    }
}

#define AH(r, v) ((r)->eax = ((r)->eax & ~0xFF00u) | ((u32)(u8)(v) << 8))
#define AL(r, v) ((r)->eax = ((r)->eax & ~0xFFu) | (u8)(v))

static u8 alloc_handle(struct ems_vm *e, struct regs *r, u32 n, int zero_ok)
{
    if (!n && !zero_ok)
        return 0x89;
    if (n > EMS_MAX_PAGES)
        return 0x87;
    for (u32 i = 1; i < EMS_HANDLES; i++)
        if (!e->h[i].used) {
            struct ems_handle *h = &e->h[i];
            memset(h, 0, sizeof *h);
            h->used = 1;
            u8 err = resize(e, h, n);
            if (err) {
                h->used = 0;
                return err;
            }
            SET16(r->edx, i);
            return 0;
        }
    return 0x85;
}

static void ems_ret(struct regs *r);

static u8 ems_call(struct regs *r, struct ems_vm *e)
{
    u8 ah = (u8)(r->eax >> 8), al = (u8)r->eax;
    uptr dssi = lin(r->v86_ds, r->esi), esdi = lin(r->v86_es, r->edi);
    struct ems_handle *h = NULL;
    u8 err;

    switch (ah) {
    case 0x40:                              /* status */
        return 0;
    case 0x41:                              /* page frame segment */
        SET16(r->ebx, frame_seg);
        return 0;
    case 0x42:                              /* free pages, all pages */
        SET16(r->ebx, avail_pages(e));
        SET16(r->edx, e->pages + avail_pages(e));
        return 0;
    case 0x43:                              /* allocate BX pages */
        return alloc_handle(e, r, r->ebx & 0xFFFF, 0);
    case 0x44:                              /* map BX at AL, handle DX */
        if (!handle(e, r->edx))
            return 0x83;
        return map_one(e, r->edx & 0xFFFF, r->ebx, al);
    case 0x45:                              /* release DX */
        if (!(h = handle(e, r->edx)))
            return 0x83;
        if (h->saved)
            return 0x86;
        resize(e, h, 0);
        if ((r->edx & 0xFFFF) != 0) {
            memset(h, 0, sizeof *h);
        } else {
            memset(h->name, 0, 8);
        }
        return 0;
    case 0x46:                              /* version 4.0 */
        AL(r, 0x40);
        return 0;
    case 0x47:                              /* save the mapping for DX */
        if (!(h = handle(e, r->edx)))
            return 0x83;
        if (h->saved)
            return 0x8D;
        memcpy(h->save, e->map, sizeof h->save);
        h->saved = 1;
        return 0;
    case 0x48:                              /* restore it */
        if (!(h = handle(e, r->edx)))
            return 0x83;
        if (!h->saved)
            return 0x8E;
        for (u32 i = 0; i < 4; i++) {
            u16 hn = h->save[i][0], lp = h->save[i][1];
            if (hn != 0xFFFF && (!e->h[hn].used || lp >= e->h[hn].npages))
                hn = 0xFFFF;
            map_phys(e, i, hn, lp);
        }
        h->saved = 0;
        return 0;
    case 0x4B: {                            /* handles in use */
        u32 n = 0;
        for (u32 i = 0; i < EMS_HANDLES; i++)
            n += e->h[i].used;
        SET16(r->ebx, n);
        return 0;
    }
    case 0x4C:                              /* pages of DX */
        if (!(h = handle(e, r->edx)))
            return 0x83;
        SET16(r->ebx, h->npages);
        return 0;
    case 0x4D: {                            /* every handle's pages at ES:DI */
        u32 n = 0;
        for (u32 i = 0; i < EMS_HANDLES; i++)
            if (e->h[i].used) {
                poke16(esdi + n * 4, (u16)i);
                poke16(esdi + n * 4 + 2, e->h[i].npages);
                n++;
            }
        SET16(r->ebx, n);
        return 0;
    }
    case 0x4E:                              /* the whole mapping */
        if (al == 0 || al == 2)
            get_map(e, esdi);
        if (al == 1 || al == 2)
            return set_map(e, dssi);
        if (al == 3) {
            AL(r, 16);
            return 0;
        }
        return al <= 2 ? 0 : 0x8F;
    case 0x4F:                              /* part of the mapping */
        if (al == 0) {
            u32 n = peek16(dssi);
            if (n > 4)
                return 0x8B;
            poke16(esdi, (u16)n);
            for (u32 k = 0; k < n; k++) {
                u32 i = seg_page(peek16(dssi + 2 + k * 2));
                if (i >= 4)
                    return 0x8B;
                poke16(esdi + 2 + k * 6, peek16(dssi + 2 + k * 2));
                poke16(esdi + 4 + k * 6, e->map[i][0]);
                poke16(esdi + 6 + k * 6, e->map[i][1]);
            }
            return 0;
        }
        if (al == 1) {
            u32 n = peek16(dssi);
            if (n > 4)
                return 0xA3;
            for (u32 k = 0; k < n; k++) {
                u32 i = seg_page(peek16(dssi + 2 + k * 6));
                u16 hn = peek16(dssi + 4 + k * 6), lp = peek16(dssi + 6 + k * 6);
                if (i >= 4 || (hn != 0xFFFF && (hn >= EMS_HANDLES || !e->h[hn].used || lp >= e->h[hn].npages)))
                    return 0xA3;
            }
            for (u32 k = 0; k < n; k++)
                map_phys(e, seg_page(peek16(dssi + 2 + k * 6)), peek16(dssi + 4 + k * 6), peek16(dssi + 6 + k * 6));
            return 0;
        }
        if (al == 2) {
            if ((r->ebx & 0xFFFF) > 4)
                return 0x8B;
            AL(r, 2 + 6 * (r->ebx & 0xFFFF));
            return 0;
        }
        return 0x8F;
    case 0x50:                              /* map several */
        if (al > 1)
            return 0x8F;
        if (!handle(e, r->edx))
            return 0x83;
        return map_list(e, r->edx & 0xFFFF, dssi, r->ecx & 0xFFFF, al);
    case 0x51:                              /* reallocate DX to BX pages */
        if (!(h = handle(e, r->edx)))
            return 0x83;
        err = resize(e, h, r->ebx & 0xFFFF);
        SET16(r->ebx, h->npages);
        return err;
    case 0x52:                              /* attributes: volatile only */
        if (al == 0 || al == 1) {
            if (!handle(e, r->edx))
                return 0x83;
            if (al == 0) {
                AL(r, 0);
                return 0;
            }
            return (r->ebx & 0xFF) == 0 ? 0 : (r->ebx & 0xFF) == 1 ? 0x91 : 0x90;
        }
        if (al == 2) {
            AL(r, 0);
            return 0;
        }
        return 0x8F;
    case 0x53:                              /* handle name */
        if (al > 1)
            return 0x8F;
        if (!(h = handle(e, r->edx)))
            return 0x83;
        if (al == 0) {
            for (u32 i = 0; i < 8; i++)
                poke8(esdi + i, (u8)h->name[i]);
            return 0;
        }
        if (!name_null(dssi))
            for (u32 i = 0; i < EMS_HANDLES; i++)
                if (e->h[i].used && &e->h[i] != h && name_eq(e->h[i].name, dssi))
                    return 0xA1;
        for (u32 i = 0; i < 8; i++)
            h->name[i] = (char)peek8(dssi + i);
        return 0;
    case 0x54:                              /* handle directory */
        if (al == 0) {
            u32 n = 0;
            for (u32 i = 0; i < EMS_HANDLES; i++)
                if (e->h[i].used) {
                    poke16(esdi + n * 10, (u16)i);
                    for (u32 k = 0; k < 8; k++)
                        poke8(esdi + n * 10 + 2 + k, (u8)e->h[i].name[k]);
                    n++;
                }
            AL(r, n);
            return 0;
        }
        if (al == 1) {
            if (name_null(dssi))
                return 0xA1;
            for (u32 i = 0; i < EMS_HANDLES; i++)
                if (e->h[i].used && name_eq(e->h[i].name, dssi)) {
                    SET16(r->edx, i);
                    return 0;
                }
            return 0xA0;
        }
        if (al == 2) {
            SET16(r->ebx, EMS_HANDLES);
            return 0;
        }
        return 0x8F;
    case 0x55:                              /* map and jump */
    case 0x56: {                            /* map and call */
        if (ah == 0x56 && al == 2) {
            SET16(r->ebx, 4);               /* the return address we push */
            return 0;
        }
        if (al > 1)
            return 0x8F;
        if (!handle(e, r->edx))
            return 0x83;
        u32 target = peek32(dssi);
        u32 nn = peek8(dssi + 4), np = peek32(dssi + 5);
        if (nn > 4)
            return 0x8B;
        u32 hn = r->edx & 0xFFFF;
        if ((err = map_list(e, hn, lin(np >> 16, np), nn, al)))
            return err;
        if (ah == 0x56) {
            if (e->call_sp >= 8)
                return 0x80;
            e->calls[e->call_sp].type = (u16)(al | hn << 1);
            e->calls[e->call_sp].n = (u16)peek8(dssi + 9);
            e->calls[e->call_sp].ptr = peek32(dssi + 10);
            if (e->calls[e->call_sp].n > 4)
                return 0x8B;
            e->call_sp++;
            /* the INT frame stays below: the target's RETF comes to
             * ems_ret, which maps the old pages and returns from INT 67h */
            r->esp = (r->esp & 0xFFFF0000u) | ((r->esp - 4) & 0xFFFF);
            poke16(lin(r->ss, r->esp), ret_off);
            poke16(lin(r->ss, r->esp + 2), ret_seg);
        } else {
            v86_iret(r);
        }
        AH(r, 0);
        r->cs = target >> 16;
        r->eip = target & 0xFFFF;
        return 0xFF;                        /* registers are set */
    }
    case 0x57:                              /* move or exchange */
        if (al > 1)
            return 0x8F;
        return move(e, dssi, al);
    case 0x58:                              /* the mappable pages */
        if (al == 0)
            for (u32 i = 0; i < 4; i++) {
                poke16(esdi + i * 4, (u16)(frame_seg + i * 0x400));
                poke16(esdi + i * 4 + 2, (u16)i);
            }
        else if (al != 1)
            return 0x8F;
        SET16(r->ecx, 4);
        return 0;
    case 0x5A:                              /* allocate, 0 pages allowed */
        if (al > 1)
            return 0x8F;
        return alloc_handle(e, r, r->ebx & 0xFFFF, 1);
    case 0x5C:                              /* prepare for a warm boot */
        return 0;
    case 0x59:                              /* the operating system's functions: */
    case 0x5B:                              /* Windows keeps them for itself */
    case 0x5D:
        return 0xA4;
    case 0xDE:                              /* VCPI (vcpi.c) */
        return vcpi_call(r);
    default:
        return 0x84;
    }
}

static void ems_entry(struct regs *r)
{
    struct ems_vm *e = state(vm_cur);
    ems_stats_calls++;
    u8 err = e ? ems_call(r, e) : 0x80;
    if (err == 0xFF)
        return;
    v86_iret(r);
    AH(r, err);
}

/* 56h's target returned: the old pages back, then out of INT 67h */
static void ems_ret(struct regs *r)
{
    struct ems_vm *e = state(vm_cur);
    if (e && e->call_sp) {
        e->call_sp--;
        u32 t = e->calls[e->call_sp].type, p = e->calls[e->call_sp].ptr;
        map_list(e, t >> 1, lin(p >> 16, p), e->calls[e->call_sp].n, t & 1);
    }
    v86_iret(r);
    AH(r, 0);
}

/* ------------------------------------------------------- VMs */

/* A new VM: its own copy of the upper memory blocks, the page frame
 * unmapped, no handles. 0 when there are not frames enough. */
int ems_vm_fork(struct vm *p, struct vm *c)
{
    (void)p;
    for (u32 pg = UPPER_FIRST; pg < UPPER_END; pg++) {
        uptr a = pg << 12;
        if (page_kind[pg] == PG_FRAME) {
            ((u32 *)P2V(c->pt))[pg] = a | 7;
        } else if (page_kind[pg] == PG_UMB) {
            u32 f = frame_alloc();
            if (!f) {
                while (pg-- > UPPER_FIRST)
                    if (page_kind[pg] == PG_UMB)
                        frame_free(pte_frame(c, pg << 12));
                return 0;
            }
            memcpy(P2V(f), (void *)a, 4096);   /* the parent runs: its view */
            ((u32 *)P2V(c->pt))[pg] = f | 7;
        }
    }
    evs[c->id - 1] = NULL;
    return 1;
}

void ems_vm_gone(struct vm *v)
{
    for (u32 pg = UPPER_FIRST; pg < UPPER_END; pg++)
        if (page_kind[pg] == PG_UMB)
            frame_free(pte_frame(v, pg << 12));
    struct ems_vm *e = evs[v->id - 1];
    if (!e)
        return;
    u32 kb = e->pages * 16;
    for (u32 i = 0; i < EMS_HANDLES; i++)
        if (e->h[i].used && e->h[i].npages) {
            for (u32 k = 0; k < e->h[i].npages * 4u; k++)
                frame_free(e->h[i].frames[k]);
            heap_free(e->h[i].frames);
        }
    heap_free(e);
    evs[v->id - 1] = NULL;
    if (kb)
        kprintf("ems: VM %u ended, %u KiB of EMS freed\n", v->id, kb);
}

/* ------------------------------------------------------- start */

static void device(void)
{
    static const u8 code[] = {
        /* 12h strategy: keep ES:BX */
        0x2E, 0x89, 0x1E, 0x3C, 0x00, 0x2E, 0x8C, 0x06, 0x3E, 0x00, 0xCB,
        0x90, 0x90, 0x90,
        /* 20h interrupt: status "done" */
        0x1E, 0x53, 0x2E, 0xC5, 0x1E, 0x3C, 0x00, 0xC7, 0x47, 0x03, 0x00, 0x01,
        0x5B, 0x1F, 0xCB,
    };
    uptr d = (uptr)emm_seg << 4;
    poke32(d, 0xFFFFFFFFu);
    poke16(d + 4, 0x8000);                  /* character device */
    poke16(d + 6, 0x12);
    poke16(d + 8, 0x20);
    memcpy((void *)(d + 0x0A), "EMMXXXX0", 8);
    memcpy((void *)(d + 0x12), code, sizeof code);
    u16 s, o;
    v86_callback_alloc(ems_entry, &s, &o);
    poke8(d + 0x30, 0xEA);                  /* 30h INT 67h: JMP FAR to the kernel */
    poke16(d + 0x31, o);
    poke16(d + 0x33, s);
    v86_callback_alloc(ems_ret, &ret_seg, &ret_off);
    /* after NUL in DOS's device chain */
    if (boot.lol_seg) {
        uptr nul = ((uptr)boot.lol_seg << 4) + boot.lol_off + 0x22;
        poke32(d, peek32(nul));
        poke32(nul, (u32)emm_seg << 16);
    }
    poke16(0x67 * 4, 0x30);
    poke16(0x67 * 4 + 2, emm_seg);
}

void ems_init(void)
{
    int mark[UPPER_END] = {0};
    find_free(mark);
    int ems_off = setting_is_off(vmm_getenv("W98RW_EMS"));
    /* the page frame: the highest free 64 KiB on a 64 KiB boundary, else
     * on a 16 KiB one */
    for (u32 step = 16; step && !ems_off && boot.emm_seg; step = step == 16 ? 4 : 0)
        for (u32 p = UPPER_END - 16; p >= UPPER_FIRST && !frame_seg; p -= step) {
            int ok = 1;
            for (u32 k = 0; k < 16; k++)
                ok &= mark[p + k];
            if (ok) {
                frame_seg = p << 8;
                for (u32 k = 0; k < 16; k++) {
                    page_kind[p + k] = PG_FRAME;
                    mark[p + k] = 0;
                }
            }
        }
    for (u32 p = UPPER_FIRST; p < UPPER_END; p++)
        if (mark[p]) {
            u32 f = frame_alloc();
            if (!f)
                break;
            memset(P2V(f), 0, 4096);
            vm_map_low_all(p << 12, f);
            page_kind[p] = PG_UMB;
            umb_pages++;
        }
    if (umb_pages && !link_dos()) {
        for (u32 p = UPPER_FIRST; p < UPPER_END; p++)
            if (page_kind[p] == PG_UMB) {
                frame_free(pte_frame(vm_cur, p << 12));
                vm_map_low_all(p << 12, p << 12);
                page_kind[p] = PG_NONE;
            }
        umb_pages = 0;
    }
    if (frame_seg) {
        emm_seg = boot.emm_seg;
        device();
        kprintf("ems: EMS 4.0, page frame at %x, %u KiB free\n", frame_seg, free_kb());
    } else {
        kprintf("ems: no EMS (%s)\n", ems_off ? "W98RW_EMS=OFF" : "no free 64 KiB of upper memory");
    }
    kprintf("ems: %u KiB of upper memory blocks\n", umb_pages * 4);
}
