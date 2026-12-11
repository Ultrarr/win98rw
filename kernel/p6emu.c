/* SPDX-License-Identifier: GPL-2.0-or-later
 * Pentium Pro instructions for older CPUs, part of the DPMI host (dpmi.h):
 * CMOVcc (0F 40-4F), FCMOVcc and FCOMI for clients built for the Pentium
 * Pro and later (MinGW's runtime, some patched games) on a 486, Pentium
 * or K6, decoded on #UD (dpmi_trap). 32-bit code segments and addresses
 * only. */
#include "dpmi.h"

static u32 *gpr(struct regs *r, u32 n)
{
    switch (n & 7) {
    case 0: return &r->eax;
    case 1: return &r->ecx;
    case 2: return &r->edx;
    case 3: return &r->ebx;
    case 4: return &r->esp;
    case 5: return &r->ebp;
    case 6: return &r->esi;
    default: return &r->edi;
    }
}

static int cond_true(u32 f, u32 cc)
{
    int cf = f & 1, pf = (f >> 2) & 1, zf = (f >> 6) & 1, sf = (f >> 7) & 1, of = (f >> 11) & 1, t;
    switch (cc >> 1) {
    case 0: t = of; break;
    case 1: t = cf; break;
    case 2: t = zf; break;
    case 3: t = cf || zf; break;
    case 4: t = sf; break;
    case 5: t = pf; break;
    case 6: t = sf != of; break;
    default: t = zf || sf != of; break;
    }
    return (cc & 1) ? !t : t;
}

/* FCOMI/FCOMIP/FUCOMI/FUCOMIP (DB/DF F0+i, E8+i): FCOM/FUCOM, then the
 * condition codes C0/C2/C3 go to CF/PF/ZF as on the Pentium Pro. */
#define FCOM_CASE(i) case i: { \
    if (unord) \
        __asm__ volatile("fucom %%st(" #i ")\n fnstsw %w0" : "=a"(sw)); \
    else \
        __asm__ volatile("fcom %%st(" #i ")\n fnstsw %w0" : "=a"(sw)); \
    break; }
#define FCMOV_CASE(i) case i: __asm__ volatile("fld %st(" #i ")\n fstp %st(1)"); break;
static int emulate_fcmov(struct regs *r, uptr ip)
{
    u8 a = peek8(ip), b = peek8(ip + 1);
    if ((a != 0xDA && a != 0xDB) || b < 0xC0 || b > 0xDF)
        return 0;
    if (read_cr0() & 8)
        vm_nm(r);
    u32 f = r->eflags;
    int t;
    switch ((b >> 3) & 3) {
    case 0: t = f & EFL_CF; break;              /* B */
    case 1: t = f & 0x40; break;                /* E */
    case 2: t = f & (EFL_CF | 0x40); break;     /* BE */
    default: t = f & 0x4; break;                /* U */
    }
    if (a == 0xDB)
        t = !t;
    if (t) {
        switch (b & 7) {
        FCMOV_CASE(0) FCMOV_CASE(1) FCMOV_CASE(2) FCMOV_CASE(3)
        FCMOV_CASE(4) FCMOV_CASE(5) FCMOV_CASE(6) FCMOV_CASE(7)
        }
    }
    r->eip += 2;
    return 1;
}

static int emulate_fcomi(struct regs *r, uptr ip)
{
    u8 a = peek8(ip), b = peek8(ip + 1);
    if (emulate_fcmov(r, ip))
        return 1;
    if ((a != 0xDB && a != 0xDF) || (b & 0xF0) < 0xE0 || ((b & 0xF8) != 0xE8 && (b & 0xF8) != 0xF0))
        return 0;
    if (read_cr0() & 8)
        vm_nm(r);                   /* the FPU state of this VM, now */
    int unord = (b & 0xF8) == 0xE8;
    u32 sw = 0;
    switch (b & 7) {
    FCOM_CASE(0) FCOM_CASE(1) FCOM_CASE(2) FCOM_CASE(3)
    FCOM_CASE(4) FCOM_CASE(5) FCOM_CASE(6) FCOM_CASE(7)
    }
    if (a == 0xDF)
        __asm__ volatile("fstp %st(0)");
    u32 f = r->eflags & ~(u32)(EFL_CF | 0x4 | 0x10 | 0x40 | 0x80 | EFL_OF);
    if (sw & 0x0100) f |= EFL_CF;   /* C0 */
    if (sw & 0x0400) f |= 0x4;      /* C2 -> PF */
    if (sw & 0x4000) f |= 0x40;     /* C3 -> ZF */
    r->eflags = f;
    r->eip += 2;
    return 1;
}

/* off with SET W98RW_P6EMU=0 (before W98RW) */
int p6_emulation(void)
{
    static int env = -1;
    if (env < 0) {
        const char *v = vmm_getenv("W98RW_P6EMU");
        env = !(v && v[0] == '0');
    }
    return env;
}

int emulate_cmov(struct regs *r)
{
    u64 *cd = sel_desc((u16)r->cs);
    if (!cd || !((*cd >> 54) & 1))
        return 0;
    uptr ip = sel_ptr((u16)r->cs, r->eip);
    u32 n = 0, seg = 0, opsize16 = 0;
    for (;; n++) {
        u8 p = peek8(ip + n);
        if (p == 0x66) opsize16 = 1;
        else if (p == 0x26) seg = r->es;
        else if (p == 0x2E) seg = r->cs;
        else if (p == 0x36) seg = r->ss;
        else if (p == 0x3E) seg = r->ds;
        else if (p == 0x64) seg = r->fs;
        else if (p == 0x65) seg = r->gs;
        else break;
        if (n > 4)
            return 0;
    }
    if (!n && emulate_fcomi(r, ip))
        return 1;
    if (peek8(ip + n) != 0x0F || (peek8(ip + n + 1) & 0xF0) != 0x40)
        return 0;
    u32 cc = peek8(ip + n + 1) & 15;
    u8 modrm = peek8(ip + n + 2);
    n += 3;
    u32 mod = modrm >> 6, reg = (modrm >> 3) & 7, rm = modrm & 7, val;
    if (mod == 3) {
        val = *gpr(r, rm);
    } else {
        u32 ea = 0, base_ss = 0;
        if (rm == 4) {                  /* SIB */
            u8 sib = peek8(ip + n++);
            u32 sc = sib >> 6, idx = (sib >> 3) & 7, b = sib & 7;
            if (idx != 4)
                ea = *gpr(r, idx) << sc;
            if (b == 5 && mod == 0) {
                ea += peek32(ip + n);
                n += 4;
            } else {
                ea += *gpr(r, b);
                base_ss = b == 4 || b == 5;
            }
        } else if (rm == 5 && mod == 0) {
            ea = peek32(ip + n);
            n += 4;
        } else {
            ea = *gpr(r, rm);
            base_ss = rm == 5;
        }
        if (mod == 1) {
            ea += (u32)(s32)(signed char)peek8(ip + n);
            n += 1;
        } else if (mod == 2) {
            ea += peek32(ip + n);
            n += 4;
        }
        if (!seg)
            seg = base_ss ? r->ss : r->ds;
        uptr lin = sel_ptr((u16)seg, ea);
        if (lin >= KBASE)
            return 0;
        val = opsize16 ? peek16(lin) : peek32(lin);
    }
    if (cond_true(r->eflags, cc)) {
        u32 *d = gpr(r, reg);
        *d = opsize16 ? (*d & 0xFFFF0000u) | (val & 0xFFFF) : val;
    }
    r->eip += n;
    return 1;
}

