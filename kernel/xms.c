/* SPDX-License-Identifier: GPL-2.0-or-later
 * XMS 3.0 driver built into the kernel (what HIMEM.SYS does under DOS).
 * DOS finds it through INT 2Fh AX=4300h/4310h; the entry point is a V86
 * call stub, so every XMS call runs here in the kernel.
 *
 * Extended memory blocks are physically contiguous runs of frames, so a
 * locked block has a real physical address. The HMA is 64 KiB of our own
 * frames mapped at 1 MiB in VM 1 while A20 is "enabled"; otherwise that
 * range wraps to 0 as on a real PC with A20 off. A20 starts enabled, as
 * under Windows 98 (HIMEM.SYS, DOS in the HMA): Sony's SXBIOS.VXD reads
 * across 1 MiB in the VM and took the vectors at 0 for a BIOS table. */
#include "kernel.h"
#include "kfs.h"

#define XMS_HANDLES 32
#define XMS_RESERVE_KB 512  /* kept back for the kernel's own needs */

struct emb { u32 phys, kb; u8 used, locks, vm; };    /* vm: the id of the VM that took it */
static struct emb embs[XMS_HANDLES];
static u32 hma_frames[16];
static int hma_used, a20_global, a20_local;
static u16 xms_seg, xms_off, old2f_seg, old2f_off;
u32 xms_stats_calls;

static void set_a20(void)
{
    static int mapped = -1;
    int on = a20_global || a20_local > 0;
    if (on == mapped)
        return;
    for (u32 i = 0; i < 16; i++)
        vm_map_low_all(0x100000 + i * 4096, on ? hma_frames[i] : i * 4096);
    mapped = on;
}

u8 *xms_hma_ptr(uptr a)
{
    if (a < 0x100000 || a >= 0x110000 || !hma_frames[(a - 0x100000) >> 12])
        return NULL;
    return (u8 *)P2V(hma_frames[(a - 0x100000) >> 12]) + (a & 0xFFF);
}

/* what programs may still get, for EMS too */
u32 xms_free_kb(void)
{
    u32 kb = mm_free_frames() * 4;
    return kb > XMS_RESERVE_KB ? kb - XMS_RESERVE_KB : 0;
}

static u32 largest_kb(void)
{
    u32 kb = mm_largest_free_run() * 4, f = xms_free_kb();
    return kb < f ? kb : f;
}

/* How much free memory the size queries report (W98RW_VMXMS, KiB, as
 * the "XMS memory" of a Windows 98 DOS box). By default the XMS 2.0 query
 * (08h) says at most 32767 KiB: games that read it as a signed number
 * (Aladdin: "XMS allocation error") fail with more, as on a DOS machine
 * with over 32 MiB under HIMEM.SYS; the XMS 3.0 query (88h) says it all. */
static u32 report_cap(int xms3)
{
    u32 kb = vmm_memory_kb("W98RW_VMXMS");
    if (kb)
        return kb;
    return xms3 ? ~0u : 0x7FFF;
}

static u32 capped(u32 kb, int xms3)
{
    u32 c = report_cap(xms3);
    return kb < c ? kb : c;
}

static struct emb *handle(u32 h)
{
    if (h < 1 || h > XMS_HANDLES || !embs[h - 1].used)
        return NULL;
    return &embs[h - 1];
}

/* The handles in use (bit i: handle i + 1) when a DOS program took the
 * machine (dpmi.c), and when it gave it back: what it left allocated is
 * freed, so the desktop finds its memory again (our choice; a resident
 * program that keeps XMS memory is not expected there). */
u32 xms_handles_used(void)
{
    u32 m = 0;
    for (u32 i = 0; i < XMS_HANDLES; i++)
        if (embs[i].used)
            m |= 1u << i;
    return m;
}

static void release(struct emb *e);

u32 xms_free_since(u32 used)
{
    u32 kb = 0;
    for (u32 i = 0; i < XMS_HANDLES; i++)
        if (embs[i].used && !(used >> i & 1)) {
            kb += embs[i].kb;
            embs[i].locks = 0;
            release(&embs[i]);
        }
    return kb;
}

void xms_vm_gone(const struct vm *v)
{
    for (u32 i = 0; i < XMS_HANDLES; i++)
        if (embs[i].used && embs[i].vm == v->id) {
            embs[i].locks = 0;
            release(&embs[i]);
        }
}

static u32 free_handles(void)
{
    u32 n = 0;
    for (u32 i = 0; i < XMS_HANDLES; i++)
        n += !embs[i].used;
    return n;
}

#define OK(r) ((r)->eax = ((r)->eax & 0xFFFF0000u) | 1)
static void fail(struct regs *r, u8 code)
{
    r->eax &= 0xFFFF0000u;
    r->ebx = (r->ebx & ~0xFFu) | code;
}

static int alloc(struct regs *r, u32 kb)
{
    for (u32 i = 0; i < XMS_HANDLES; i++) {
        if (embs[i].used)
            continue;
        u32 phys = 0;
        if (kb && (kb > xms_free_kb() || !(phys = frame_alloc_xms((kb + 3) / 4)))) {
            fail(r, 0xA0);
            return 0;
        }
        embs[i].phys = phys;
        embs[i].kb = kb;
        embs[i].used = 1;
        embs[i].locks = 0;
        embs[i].vm = (u8)vm_cur->id;
        return (int)i + 1;
    }
    fail(r, 0xA1);
    return 0;
}

static void release(struct emb *e)
{
    if (e->kb)
        frame_free_contig(e->phys, (e->kb + 3) / 4);
    e->used = 0;
}

static int resize(struct regs *r, struct emb *e, u32 kb)
{
    if (e->locks) {
        fail(r, 0xAB);
        return 0;
    }
    u32 old = (e->kb + 3) / 4, want = (kb + 3) / 4;
    if (want == old) {
        e->kb = kb;
        return 1;
    }
    /* the old run is held until the copy is done: the new one must fit
     * beside it, and leave the kernel its reserve as a new block does */
    u32 phys = want && want * 4 <= xms_free_kb() ? frame_alloc_xms(want) : 0;
    if (want && !phys) {
        fail(r, 0xA0);
        return 0;
    }
    u32 copy = (want < old ? want : old) * 4096;
    if (copy)
        memcpy(P2V(phys), P2V(e->phys), copy);
    if (old)
        frame_free_contig(e->phys, old);
    e->phys = phys;
    e->kb = kb;
    return 1;
}

/* Resolves one side of an XMS move: handle 0 = real-mode seg:off. */
static u8 *move_ptr(u16 h, u32 off, u32 len, u8 bad_handle, u8 bad_off)
{
    if (!h) {
        uptr a = ((off >> 16) << 4) + (off & 0xFFFF);
        if (a + len > 0x110000)
            return (u8 *)(uptr)bad_off;
        return (u8 *)a;             /* VM 1 linear: honours the A20 state */
    }
    struct emb *e = handle(h);
    if (!e)
        return (u8 *)(uptr)bad_handle;
    if (off > e->kb * 1024 || len > e->kb * 1024 - off)
        return (u8 *)(uptr)bad_off;
    return (u8 *)P2V(e->phys + off);
}

static void move(struct regs *r)
{
    uptr p = ((r->v86_ds & 0xFFFF) << 4) + (r->esi & 0xFFFF);
    u32 len = peek32(p);
    u16 sh = peek16(p + 4);
    u32 so = peek32(p + 6);
    u16 dh = peek16(p + 10);
    u32 dof = peek32(p + 12);
    if (len & 1) {
        fail(r, 0xA7);
        return;
    }
    u8 *s = move_ptr(sh, so, len, 0xA3, 0xA4);
    u8 *d = move_ptr(dh, dof, len, 0xA5, 0xA6);
    if ((uptr)s < 0x100) {
        fail(r, (u8)(uptr)s);
        return;
    }
    if ((uptr)d < 0x100) {
        fail(r, (u8)(uptr)d);
        return;
    }
    if (d > s && d < s + len)
        for (u32 i = len; i-- > 0;)
            d[i] = s[i];
    else
        memcpy(d, s, len);
    OK(r);
}

static void xms_entry(struct regs *r)
{
    u8 fn = (u8)(r->eax >> 8);
    struct emb *e;
    xms_stats_calls++;
    r->ebx &= ~0xFFu;               /* BL = 0: no error */
    switch (fn) {
    case 0x00:                      /* version */
        SET16(r->eax, 0x0300);
        SET16(r->ebx, 0x0100);
        SET16(r->edx, 1);           /* HMA exists */
        break;
    case 0x01:                      /* request HMA */
        if (hma_used) fail(r, 0x91); else { hma_used = 1; OK(r); }
        break;
    case 0x02:                      /* release HMA */
        if (!hma_used) fail(r, 0x93); else { hma_used = 0; OK(r); }
        break;
    case 0x03: a20_global = 1; set_a20(); OK(r); break;
    case 0x04: a20_global = 0; set_a20(); OK(r); break;
    case 0x05: a20_local++; set_a20(); OK(r); break;
    case 0x06: if (a20_local) a20_local--; set_a20(); OK(r); break;
    case 0x07:                      /* query A20 */
        SET16(r->eax, (a20_global || a20_local > 0) ? 1 : 0);
        break;
    case 0x08:                      /* query free memory, KiB */
        SET16(r->eax, capped(largest_kb(), 0) > 0xFFFF ? 0xFFFF : capped(largest_kb(), 0));
        SET16(r->edx, capped(xms_free_kb(), 0) > 0xFFFF ? 0xFFFF : capped(xms_free_kb(), 0));
        break;
    case 0x88:
        r->eax = capped(largest_kb(), 1);
        r->edx = capped(xms_free_kb(), 1);
        r->ecx = mm_top_frame() * 4096 - 1;
        break;
    case 0x09:                      /* allocate DX KiB */
    case 0x89: {                    /* allocate EDX KiB */
        int h = alloc(r, fn == 0x09 ? (r->edx & 0xFFFF) : r->edx);
        if (h) { OK(r); SET16(r->edx, (u32)h); }
        break;
    }
    case 0x0A:                      /* free */
        if (!(e = handle(r->edx & 0xFFFF))) fail(r, 0xA2);
        else if (e->locks) fail(r, 0xAB);
        else { release(e); OK(r); }
        break;
    case 0x0B: move(r); break;
    case 0x0C:                      /* lock: DX:BX = physical address */
        if (!(e = handle(r->edx & 0xFFFF))) { fail(r, 0xA2); break; }
        if (e->locks == 0xFF) { fail(r, 0xAC); break; }
        e->locks++;
        OK(r);
        SET16(r->edx, e->phys >> 16);
        SET16(r->ebx, e->phys);
        break;
    case 0x0D:                      /* unlock */
        if (!(e = handle(r->edx & 0xFFFF))) fail(r, 0xA2);
        else if (!e->locks) fail(r, 0xAA);
        else { e->locks--; OK(r); }
        break;
    case 0x0E:                      /* handle info */
    case 0x8E:
        if (!(e = handle(r->edx & 0xFFFF))) { fail(r, 0xA2); break; }
        OK(r);
        r->ebx = (r->ebx & ~0xFF00u) | ((u32)e->locks << 8);
        if (fn == 0x0E) {
            r->ebx = (r->ebx & ~0xFFu) | (free_handles() > 0xFF ? 0xFF : free_handles());
            SET16(r->edx, e->kb > 0xFFFF ? 0xFFFF : e->kb);
        } else {
            SET16(r->ecx, free_handles());
            r->edx = e->kb;
        }
        break;
    case 0x0F:                      /* reallocate to BX KiB */
    case 0x8F:                      /* reallocate to EBX KiB */
        if (!(e = handle(r->edx & 0xFFFF))) fail(r, 0xA2);
        else if (resize(r, e, fn == 0x0F ? (r->ebx & 0xFFFF) : r->ebx)) OK(r);
        break;
    case 0x10:                      /* UMBs: not provided (yet) */
        SET16(r->edx, 0);
        fail(r, 0xB1);
        break;
    case 0x11:
    case 0x12:
        fail(r, 0xB2);
        break;
    default:
        fail(r, 0x80);
        break;
    }
    v86_retf(r);
}

static void int2f_hook(struct regs *r)
{
    u16 ax = (u16)r->eax;
    if (kfs_int2f(r) || dpmi_int2f(r) || vm_int2f(r) || vmm_int2f(r))
        return;
    if (ax == 0x4300) {
        r->eax = (r->eax & ~0xFFu) | 0x80;
        v86_iret(r);
    } else if (ax == 0x4310) {
        r->v86_es = xms_seg;
        SET16(r->ebx, xms_off);
        v86_iret(r);
    } else {
        r->cs = old2f_seg;          /* chain; the INT frame stays on the stack */
        r->eip = old2f_off;
    }
}

INIT void xms_init(void)
{
    u16 s, o;
    for (u32 i = 0; i < 16; i++)
        memset(P2V(hma_frames[i] = frame_must()), 0, 4096);
    a20_global = 1;
    set_a20();
    v86_callback_alloc(xms_entry, &xms_seg, &xms_off);
    v86_callback_alloc(int2f_hook, &s, &o);
    old2f_off = peek16(0x2F * 4);
    old2f_seg = peek16(0x2F * 4 + 2);
    poke16(0x2F * 4, o);
    poke16(0x2F * 4 + 2, s);
    kprintf("xms: XMS 3.0 at %x:%x, %u KiB free, HMA ready\n", xms_seg, xms_off, xms_free_kb());
}
