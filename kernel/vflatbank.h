/* SPDX-License-Identifier: GPL-2.0-or-later */
/* VFlatD for a card with one window, switched by code of its display
 * driver (docs/cleanroom/vdd.md 6, "A window switched by the driver").
 * It has nothing in common with the GD5429's two windows (vflat.h) but the
 * device; only one of them has a range at a time.
 *
 * One window cannot serve an instruction that needs two banks (a MOVS
 * within the screen, an operand across the end of a bank): it faults at
 * the same places for ever. An address that comes back within four faults
 * is served without the window: a MOVS is done here through a buffer; for
 * any other instruction the page is replaced by a copy in RAM for the
 * length of that instruction (EFLAGS.TF), and what it wrote goes back. */
#define VBANK_CODE 100u                 /* the DDK's limit */
#define VBANK_COPIES 4u
static struct {
    u32 base, size;                     /* the range; base 0: none */
    u32 mapped;                         /* the part of it that shows the window, or 0 */
    u32 away;                           /* the page that stands in for it, or 0 */
    u32 last[4], nlast;                 /* the last faults: offsets + 1 */
    u32 bytes;                          /* of the window */
    u32 phys;                           /* where it is */
    u32 ram;                            /* VBANK_COPIES pages of the kernel's */
    u32 copy[VBANK_COPIES], ncopies;    /* pages of the range that are copies now */
    u32 steps;                          /* instructions that run with our TF */
    u16 sel;
    u8 code[VBANK_CODE + 1];            /* the driver's: EAX = bank; then a RET */
} vbank;

/* pages of the range from lin on show phys and what follows in steps; phys 0: nothing */
static void vbank_put(u32 lin, u32 phys, u32 step, u32 n)
{
    for (; n--; lin += 4096, phys += step) {
        u32 *pt = mm_ptes(lin);
        if (pt)
            pt[(lin >> 12) & 1023] = phys ? phys | 7 : 0;
        invlpg(lin);
    }
}

static void vbank_unmap(void)
{
    if (vbank.mapped)
        vbank_put(vbank.mapped, 0, 0, vbank.bytes >> 12);
    vbank.mapped = 0;
}

/* the window at the bank with off: the range's own pages show it */
static void vbank_window(u32 off)
{
    u32 bank = off / vbank.bytes, at = vbank.base + bank * vbank.bytes;
    vbank_unmap();
    vbank_call(vbank.code, bank);
    vbank_put(at, vbank.phys, 4096, vbank.bytes >> 12);
    vbank.mapped = at;
}

/* the copies stay where they are when the window moves over them or away */
static void vbank_keep_copies(void)
{
    for (u32 i = 0; i < vbank.ncopies; i++)
        vbank_put(vbank.copy[i], mm_lin2phys(vbank.ram + i * 4096), 0, 1);
}

/* the instruction is done: what it wrote into copies goes to the card */
static void vbank_copies_back(void)
{
    u32 wrote = 0, n = vbank.ncopies;
    for (u32 i = 0; i < n; i++) {
        const u32 *pt = mm_ptes(vbank.copy[i]);
        if (pt && pt[(vbank.copy[i] >> 12) & 1023] & 0x40)      /* dirty */
            wrote |= 1u << i;
        vbank_put(vbank.copy[i], 0, 0, 1);
    }
    vbank.ncopies = 0;
    for (u32 i = 0; i < n; i++)
        if (wrote >> i & 1) {
            vbank_window(vbank.copy[i] - vbank.base);
            memcpy((void *)vbank.copy[i], (void *)(vbank.ram + i * 4096), 4096);
        }
    if (n)
        vbank_unmap();              /* it has holes where copies were */
}

/* 32-bit code with flat DS and ES */
static int vbank_flat_code(struct regs *r)
{
    return (r->cs & 3) == 3 && dpmi_ss_big((u16)r->cs) && !dpmi_sel_base((u16)r->cs) &&
           !dpmi_sel_base((u16)r->ds) && !dpmi_sel_base((u16)r->es);
}

static int vbank_fetch(u32 ip, u8 *op)
{
    if (mm_lin2phys(ip) == 0xFFFFFFFFu || mm_lin2phys(ip + 3) == 0xFFFFFFFFu)
        return 0;
    memcpy(op, (const void *)ip, 4);
    return 1;
}

/* MOVSB/W/D [REP] of flat 32-bit code within the range: done here, up to
 * the end of a page of either side. 0: not one, or not for this. */
static int vbank_movs(struct regs *r)
{
    if (!vbank_flat_code(r))
        return 0;
    u32 ip = r->eip, rep = 0, size = 4;
    u8 op[4];
    if (!vbank_fetch(ip, op))
        return 0;
    u32 k = 0;
    for (; k < 3; k++) {
        if (op[k] == 0xF3)
            rep = 1;
        else if (op[k] == 0x66)
            size = 2;
        else
            break;
    }
    if (op[k] == 0xA4)
        size = 1;
    else if (op[k] != 0xA5)
        return 0;
    u32 s = r->esi - vbank.base, d = r->edi - vbank.base, n = rep ? r->ecx : 1;
    if (s >= vbank.size || d >= vbank.size || !n)
        return 0;
    int down = (r->eflags & 0x400) != 0;
    u32 so = s & 4095, dof = d & 4095, gap = down ? s - d : d - s;
    if (so + size > 4096 || dof + size > 4096)
        return 0;                   /* one operand in two pages */
    u32 room = down ? (so < dof ? so : dof) / size + 1 : (4096 - (so > dof ? so : dof)) / size;
    if (gap < 4096 && gap / size < room)
        room = gap / size;          /* the copy would read what it wrote */
    if (n > room)
        n = room;
    if (!n)
        return 0;
    u32 bytes = n * size, back = down ? bytes - size : 0;
    vbank_window(s - back);
    memcpy((void *)vbank.ram, (void *)(vbank.base + s - back), bytes);
    vbank_window(d - back);
    memcpy((void *)(vbank.base + d - back), (void *)vbank.ram, bytes);
    r->esi += down ? 0u - bytes : bytes;
    r->edi += down ? 0u - bytes : bytes;
    if (rep)
        r->ecx -= n;
    if (!rep || !r->ecx)
        r->eip += k + 1;
    return 1;
}

static int vbank_map(uptr lin, struct regs *r)
{
    u32 off = lin - vbank.base;
    if (off >= vbank.size || vbank.away)
        return 0;
    int again = 0;
    for (u32 i = 0; i < 4; i++)
        again |= vbank.last[i] == off + 1;
    if (again && !vbank.ncopies && vbank_movs(r)) {
        vbank.last[0] = vbank.last[1] = vbank.last[2] = vbank.last[3] = 0;
        return 1;
    }
    vbank.last[vbank.nlast++ & 3] = off + 1;
    vbank_window(off);
    vbank_keep_copies();
    if (!again)
        return 1;
    if (vbank.ncopies == VBANK_COPIES)
        return 0;
    u32 page = lin & ~4095u, i = vbank.ncopies++;
    vbank.copy[i] = page;
    memcpy((void *)(vbank.ram + i * 4096), (void *)page, 4096);
    vbank_put(page, mm_lin2phys(vbank.ram + i * 4096), 0, 1);
    if (!(r->eflags & EFL_TF)) {
        r->eflags |= EFL_TF;
        vbank.steps++;
    }
    return 1;
}

/* A single step: 1 if it was ours. A program that steps itself gets its own. */
static int vbank_step(struct regs *r)
{
    if (vbank.ncopies)
        vbank_copies_back();
    vbank.last[0] = vbank.last[1] = vbank.last[2] = vbank.last[3] = 0;
    if (!vbank.steps)
        return 0;
    vbank.steps--;
    r->eflags &= ~EFL_TF;
    return 1;
}

/* nothing is known of the banks: the mode changes, or a full-screen DOS
 * program has the chip. Until page is 0 again the range is that page. */
static void vbank_stand_in(u32 page)
{
    if (!vbank.base)
        return;
    vbank.ncopies = 0;
    vbank.mapped = 0;
    vbank.last[0] = vbank.last[1] = vbank.last[2] = vbank.last[3] = 0;
    vbank_put(vbank.base, page, 0, vbank.size >> 12);
    vbank.away = page;
}
