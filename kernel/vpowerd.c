/* SPDX-License-Identifier: GPL-2.0-or-later
 * VPOWERD (26h): power management for VxDs, on top of the kernel's APM
 * driver (apm.c). A VxD that must quiet its device before the machine
 * sleeps registers a power handler; the handlers are asked and told in
 * two phases, and once more with interrupts off, before the machine
 * sleeps, and in reverse after it woke.
 * Specification: docs/cleanroom/vxd-services.md, section 25. */
#include "vmmint.h"
#pragma GCC optimize("Os")

#define PR_SUCCESS 0u
#define PR_APM_NOT_PRESENT 0x86u
#define PR_DEFAULT 0x80000000u
#define PR_REQUEST_VETOED 0x80000002u
#define PR_INVALID_POINTER 0x80000003u
#define PR_INVALID_PMLEVEL 0x80000005u
#define PR_INVALID_POWER_STATE 0x80000007u
#define PR_INVALID_REQUEST_TYPE 0x80000008u
#define PR_OUT_OF_MEMORY 0x80000009u
#define PR_DUPLICATE_POWER_HANDLER 0x8000000Au
#define PR_POWER_HANDLER_NOT_FOUND 0x8000000Bu

#define PMLEVEL_ADVANCED 0u             /* the BIOS and we together */
#define PMLEVEL_STANDARD 1u             /* the BIOS alone */
#define PMLEVEL_OFF 2u

#define PF_SUSPEND_PHASE1 0u
#define PF_SUSPEND_PHASE2 1u
#define PF_SUSPEND_INTS_OFF 2u
#define PF_RESUME_INTS_OFF 3u
#define PF_RESUME_PHASE2 4u
#define PF_RESUME_PHASE1 5u

#define PFG_CANNOT_FAIL 0x02u
#define PFG_REVERSE 0x08u
#define PFG_STANDBY 0x10u
#define PFG_CRITICAL 0x20u

#define HANDLERS 16
static struct { u32 fn, prio; } hs[HANDLERS];   /* the highest priority first */
static u32 nhs;

static void tell(u32 pf, u32 fl, u32 from, u32 to)  /* handlers from..to-1, forward or back */
{
    if (pf < PF_RESUME_INTS_OFF)
        for (u32 i = from; i < to; i++)
            vmm_ccall5(hs[i].fn, pf, fl, 0, 0, 0);
    else
        for (u32 i = to; i-- > from;)
            vmm_ccall5(hs[i].fn, pf, fl | PFG_REVERSE, 0, 0, 0);
}

int vpower_handlers(void) { return nhs != 0; }

/* Before the machine sleeps: 0, or what the handler that refused said;
 * those asked before it know then that nothing happened. */
u32 vpower_suspend(int standby, int critical)
{
    u32 fl = (standby ? PFG_STANDBY : 0) | (critical ? PFG_CRITICAL | PFG_CANNOT_FAIL : 0);
    for (u32 pf = PF_SUSPEND_PHASE1; pf <= PF_SUSPEND_PHASE2; pf++)
        for (u32 i = 0; i < nhs; i++) {
            u32 e = vmm_ccall5(hs[i].fn, pf, fl, 0, 0, 0);
            if (e == PR_SUCCESS || e == PR_DEFAULT || critical)
                continue;
            if (pf == PF_SUSPEND_PHASE2)
                tell(PF_RESUME_PHASE2, fl, 0, i);
            tell(PF_RESUME_PHASE1, fl, 0, pf == PF_SUSPEND_PHASE2 ? nhs : i);
            kprintf("vpowerd: handler %x refuses: %x\n", hs[i].fn, e);
            return e;
        }
    return 0;
}

void vpower_ints_off(int standby, int resume)   /* interrupts are off */
{
    tell(resume ? PF_RESUME_INTS_OFF : PF_SUSPEND_INTS_OFF, standby ? PFG_STANDBY : 0, 0, nhs);
}

void vpower_resume(int standby, int critical)
{
    u32 fl = (standby ? PFG_STANDBY : 0) | (critical ? PFG_CRITICAL : 0);
    tell(PF_RESUME_PHASE2, fl, 0, nhs);
    tell(PF_RESUME_PHASE1, fl, 0, nhs);
}

/* ------------------------------------------------------------ services */

static void version(struct sregs *f)
{
    f->eax = 0x040A;
    f->eflags &= ~EFL_CF;
}

static u32 bios_version(void) { return apm_version(); }

static u32 level = PMLEVEL_ADVANCED;
static u32 get_level(void) { return apm_version() ? level : PMLEVEL_OFF; }

/* 0, or the BIOS's code (they are the PR_ values below 100h) */
static u32 call(u32 ax, u32 bx, u32 cx, struct apm_regs *a)
{
    return apm_version() ? apm_call(ax, bx, cx, a) & 0xFF : PR_APM_NOT_PRESENT;
}

static u32 set_level(u32 l)
{
    struct apm_regs a;
    if (l > PMLEVEL_OFF)
        return PR_INVALID_PMLEVEL;
    u32 v = apm_version(), all = v >= 0x0101 ? 0x0001 : 0xFFFF;
    u32 e = call(0x5308, all, l != PMLEVEL_OFF, &a);
    if (!e && v >= 0x0101)
        e = call(0x530F, 0x0001, l == PMLEVEL_ADVANCED, &a);
    if (!e)
        level = l;
    return e;
}

static u32 set_device(u32 id, u32 state)
{
    struct apm_regs a;
    return call(0x5307, id & 0xFFFF, state & 0xFFFF, &a);
}

static u32 get_state(u32 id, u32 *state)
{
    struct apm_regs a;
    if (!state)
        return PR_INVALID_POINTER;
    u32 e = call(0x530C, id & 0xFFFF, 0, &a);
    if (!e)
        *state = a.ecx & 0xFFFF;
    return e;
}

static u32 defaults(void)
{
    struct apm_regs a;
    return call(0x5309, apm_version() >= 0x0101 ? 0x0001 : 0xFFFF, 0, &a);
}

struct power_status { u8 ac, battery, flag, percent; u16 time; } __attribute__((packed));

static u32 get_status(u32 id, struct power_status *s)
{
    struct apm_regs a;
    if (!s)
        return PR_INVALID_POINTER;
    u32 e = call(0x530A, id & 0xFFFF, 0, &a);
    if (!e)
        *s = (struct power_status){ (u8)(a.ebx >> 8), (u8)a.ebx, (u8)(a.ecx >> 8), (u8)a.ecx, (u16)a.edx };
    return e;
}

/* standby 1 or suspend 2; it returns when the machine woke */
static u32 set_system(u32 state, u32 why)
{
    if (state != 1 && state != 2)
        return PR_INVALID_POWER_STATE;
    if (why > 3)
        return PR_INVALID_REQUEST_TYPE;
    if (!apm_version())
        return PR_APM_NOT_PRESENT;
    u32 e = apm_sleep(state, 1);        /* 100h | a BIOS code, or a handler's answer */
    return e >> 8 == 1 ? e & 0xFF : e;
}

static u32 register_handler(u32 fn, u32 prio)
{
    u32 i;
    if (!fn)
        return PR_INVALID_POINTER;
    for (i = 0; i < nhs; i++)
        if (hs[i].fn == fn)
            return PR_DUPLICATE_POWER_HANDLER;
    if (nhs == HANDLERS)
        return PR_OUT_OF_MEMORY;
    for (i = nhs++; i && hs[i - 1].prio < prio; i--)
        hs[i] = hs[i - 1];
    hs[i].fn = fn;
    hs[i].prio = prio;
    return PR_SUCCESS;
}

static u32 deregister_handler(u32 fn)
{
    for (u32 i = 0; i < nhs; i++)
        if (hs[i].fn == fn) {
            for (nhs--; i < nhs; i++)
                hs[i] = hs[i + 1];
            return PR_SUCCESS;
        }
    return PR_POWER_HANDLER_NOT_FOUND;
}

/* the Win32 calls' forms: SYSTEM_POWER_STATUS, and TRUE or FALSE */
struct w32_status { u8 ac, flag, percent, reserved; u32 time, full; };

static u32 w32_get_status(struct w32_status *w)
{
    struct power_status s = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFFFF };
    if (!w)
        return 0;
    if (apm_version() && get_status(1, &s))
        return 0;
    w->ac = s.ac;
    w->flag = s.flag;
    w->percent = s.percent;
    w->reserved = 0;
    w->time = s.time == 0xFFFF ? ~0u : s.time & 0x8000 ? (s.time & 0x7FFFu) * 60 : s.time;
    w->full = ~0u;
    return 1;
}

static u32 w32_set_state(u32 suspend, u32 force)
{
    return !set_system(suspend ? 2 : 1, force ? 2 : 0);
}

struct ddb vpowerd_ddb = { .req_device = 0x26, .name = "VPOWERD " };

void vpowerd_services(void)
{
    static u32 pow_tab[34];
    static const struct builtin_svc s[] = { { 0x00, version } };
    vmm_builtin(&vpowerd_ddb, pow_tab, sizeof pow_tab / 4, s, 1);
    pow_tab[0x01] = (u32)bios_version;
    pow_tab[0x02] = (u32)get_level;
    pow_tab[0x03] = (u32)set_level;
    pow_tab[0x04] = (u32)set_device;
    pow_tab[0x05] = (u32)set_system;
    pow_tab[0x06] = (u32)defaults;
    pow_tab[0x07] = (u32)get_status;
    pow_tab[0x08] = (u32)get_state;
    pow_tab[0x0A] = (u32)register_handler;
    pow_tab[0x0B] = (u32)deregister_handler;
    pow_tab[0x0C] = (u32)w32_get_status;
    pow_tab[0x0D] = (u32)w32_set_state;
}
